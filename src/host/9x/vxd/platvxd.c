/* platvxd.c - driver core platform layer for the Windows 3.1 enhanced mode VxD and the
   Windows 95/98/ME Plug and Play VxD (pnp.c) */
#include "vxd.h"
#include "i2cbus.h"
#include "i2cif_private.h"
#include "../inc/platid.h"
#include "hostopt.h"
#ifndef WIN9X
#include "tscdiv.h"
#endif
#ifdef WIN9X
#include "pnpint.h"
#ifdef __WATCOMC__
#include "vxd9x_layout.h"
#endif
#endif

u32 plat_mode = PM_VXD;

extern void core_resume(void);
extern void core_pnp_firmware_wake(int recheck);

extern void __cdecl vmm_page_free(u32 handle);
extern u32 __cdecl vmm_page_alloc(u32 npages, u32 align, u32 maxphys, u32 flags, u32 *phys, u32 *lin);
u32 __cdecl vmm_page_entry(u32 page, u32 *entry);
extern u32 __cdecl vmm_map_phys(u32 phys, u32 len);
extern u32 __cdecl vmm_alloc_v86_cb(void *func, u32 ref);
#ifdef WIN9X
extern void __cdecl vmm_begin_nest(struct crs *c);
#endif
extern void __cdecl vmm_begin_nest_v86(struct crs *c);
extern void __cdecl vmm_end_nest(struct crs *c);
#ifdef WIN9X
extern void __cdecl vmm_resume_exec(struct crs *c);
extern void __cdecl vmm_far_call(u32 seg, u32 off, struct crs *c);
#endif
extern void __cdecl vmm_exec_int(u32 n, struct crs *c);
extern void __cdecl vmm_save_client(void *buf, struct crs *c);
extern void __cdecl vmm_restore_client(void *buf, struct crs *c);
extern int __cdecl cpu_has_tsc(void);
extern u32 __cdecl cpu_rdtsc_lo(void);
extern u64 __cdecl cpu_rdtsc64(void);
extern const char * __cdecl vmm_profile_string(const char *section, const char *key, const char *def);
#ifdef WIN9X
extern u32 __cdecl vmm_init_state(void); /* VMM 4.0+ */
/* Windows 95 uses the direct call. Later VMMs check IF first. */
static u32 query_init_state(u32 version)
{
    return version > 0x400 ? vmm_get_system_init_state() : vmm_init_state();
}
#endif
extern u32 __cdecl vmm_get_ddb(u32 id);
extern const char * __cdecl vmm_config_dir(void);
extern const char * __cdecl vmm_exec_path(u32 *dirlen);
extern void __cdecl thk_timer(void);
#ifndef WIN9X
extern void __cdecl thk_event(void);
extern void __cdecl vmm_install_idle(void);
extern int __cdecl vmm_crit_owned(void);
static int idle_installed;
#endif
extern void __cdecl thk_v86api(void);
extern u32 vxd_refdata;
static int profile_ok(void);
#ifdef WIN9X
static int reg_string(const char *path, const char *name, char *out, u32 max);
#endif

static char config_dir[260], exec_dir[260];

static void cache_init_dirs(void);
static int mouse_is_winmouse(void);

#ifdef WIN9X
extern void __cdecl vxd_call_plat_arrived(u32 ddb);
extern void __cdecl thk_dispatch_poll(void);
extern void __cdecl thk_poll_appy(u32 ref);
extern void __cdecl thk_restore_appy(u32 ref);
static u32 restore_event;
static int restore_complete, restore_result;

void __cdecl vxd_restore_appy(u32 ref)
{
    (void)ref;
    restore_result = pnp_shutting_down() ? -1 : pnp_ps2_restore();
    restore_complete = 1;
    restore_event = 0;
}
#endif

static u32 cb_far;              /* real-mode seg:off of the control block */
static u32 sysvm, cur_high;
static u32 tsc_per_us;
static int started, poll_suspended, poll_transition;
#ifdef WIN9X
static int poll_deferred, poll_closed;
#else
static int poll_closed, poll_suspend_pending;
static int bss_pending;
#endif
#ifdef WIN9X
static int static_boot;         /* Windows 95/98/ME: loaded by SYSTEM.INI at boot */
static int deferred_boot;       /* Windows 98/Me static start waits for Appy */
static int start_pnp_polling(int allow_file);
#endif
static int profile_ok(void);
static u32 dma_pool;
static struct wincb *owned_cb;
static int core_up;             /* initialized, including while polling is suspended */
static u32 poll_timer;          /* the poll timer handle keeps the VxD loaded */
static volatile u32 ev_pending;
#ifdef WIN9X
#define PLAT_IMAGE_CAPS PLAT_CAPS_VXD
#define PLAT_IMAGE_VERSION WIN_VERSION
#else
#define PLAT_IMAGE_CAPS PLAT_CAPS_386
#define PLAT_IMAGE_VERSION WIN_386_VERSION
#endif
#ifdef PLAT_NO_INTREE_I2C
#define PLAT_BUILD_CAPS (PLAT_IMAGE_CAPS & ~PLAT_CAP_INTREE_I2C)
#else
#define PLAT_BUILD_CAPS PLAT_IMAGE_CAPS
#endif
#define EV_POLL  1
static u16 com_port;

void plat_screen(int on)
{
    (void)on;
}

void plat_putc(char c)
{
    if (c == '\n') plat_putc('\r');
    outb(0xE9, (u8)c);
    if (com_port) {
        int i;
        for (i = 0; i < 10000 && !(inb((u16)(com_port + 5)) & 0x20); i++) ;
        outb(com_port, (u8)c);
    }
}

static u64 tsc_base;
static u32 ms_base, tsc_per_ms;
static int have_tsc;

/* TSC once calibrated: VMM system time does not advance while interrupts are disabled
   (BlockDev commands run that way) */
u32 plat_ms(void)
{
    if (!tsc_per_ms) return vmm_system_time();
#ifdef WIN9X
    return ms_base + (u32)((cpu_rdtsc64() - tsc_base) / tsc_per_ms);
#else
    return ms_base + tsc_ms(cpu_rdtsc64() - tsc_base, tsc_per_ms);
#endif
}

void plat_udelay(u32 us)
{
    if (tsc_per_us) {
        u32 t0 = cpu_rdtsc_lo(), want = us * tsc_per_us;
        while (cpu_rdtsc_lo() - t0 < want) cpu_pause();
    } else {
        while (us--) inb(0x80);
    }
}

void *plat_mmio(u32 phys, u32 len)
{
    u32 lin = vmm_map_phys(phys, len);
    if (lin == 0xFFFFFFFFUL) {
        kprintf("vxd: cannot map %08lx\n", phys);
        return NULL;
    }
    return (void *)lin;
}

void *plat_rm(u32 segoff)
{
    return (void *)(cur_high + ((segoff >> 16) << 4) + (segoff & 0xFFFF));
}

#ifdef WIN9X
static u32 poll_vm_event, poll_appy_event;
static int poll_appy_running;
static u32 poll_generation;
static void arm_poll_timer(void);
static void cancel_poll_timer(void);
#else
static u32 poll_vm_event, poll_generation;
#endif

static u32 timer_ms = 16;

/* Called with interrupts disabled. A pending event can pick up other work. */
#ifdef WIN9X
static int queue_poll(void)
{
    if (poll_closed) return 0;
    if (!ev_pending) {
        poll_vm_event = vmm_priority_event(0x1000, vmm_sys_vm(), PEF_SYSTEM_WORK,
                                          ++poll_generation, (void *)thk_dispatch_poll, 0);
        if (!poll_vm_event) return 0;
    }
    ev_pending |= EV_POLL;
    return 1;
}
#else
static int queue_poll(void)
{
    if (poll_closed || (!started && !poll_suspend_pending)) return 0;
    if (!ev_pending) {
        /* VMM must dispatch in the system VM, outside its critical section. */
        poll_vm_event = vmm_priority_event(0x1000, sysvm,
                                          PEF_WAIT_FOR_STI | PEF_WAIT_NOT_CRIT | PEF_ALWAYS_SCHED,
                                          ++poll_generation, (void *)thk_event, 0);
        if (!poll_vm_event) return 0;
    }
    ev_pending = EV_POLL;
    return 1;
}
#endif

static int recover_poll_timer(int can_suspend);
static void arm_poll_timer(void);
#ifdef WIN9X
void plat_kick(void)
{
    u32 f = irq_save();
    if (!queue_poll()) recover_poll_timer(0);
    irq_restore(f);
}
#endif

/* Polling has been marked inactive and the transition is reserved. */
static void suspend_polling(void)
{
    kprintf("vxd: poll timer unavailable, suspending hardware\n");
#ifdef WIN9X
    poll_deferred = 0;
    pnp_park_owners(1);
#endif
    core_suspend();
#ifdef WIN9X
    pnp_poll_suspended();
#endif
    poll_transition = 0;
}

#ifndef WIN9X
static int finish_poll_suspension(void)
{
    u32 f = irq_save();
    int suspend = poll_suspend_pending && !poll_closed;
    if (suspend) {
        poll_suspend_pending = 0;
        if (poll_vm_event) vmm_cancel_priority_event(poll_vm_event, sysvm);
        poll_vm_event = ev_pending = 0;
        poll_suspended = 1;
    }
    irq_restore(f);
    if (suspend) suspend_polling();
    return suspend;
}

/* Windows 3.1 DDK VMM.INC and PAGESWAP.ASM (PageSwap_Device_Init /
   PageSwap_Idle): Call_When_Idle installs a recurring time-slicer callback
   for the all-VMs-idle case, with EBX holding the system VM handle.
   The thunk checks IF before entering C. Check critical ownership explicitly
   (VDDV7VGA/VDDPROC.ASM uses Get_Crit_Section_Status for the same gate). */
int __cdecl vxd_idle(u32 vm)
{
    if (!poll_suspend_pending || vm != sysvm || vmm_cur_vm() != sysvm ||
        vmm_crit_owned()) return 0;
    return finish_poll_suspension();
}
#endif

/* Retry a lost timer and reserve suspension if it still cannot be armed.
   Called with interrupts disabled. */
static int recover_poll_timer(int can_suspend)
{
    if (!started || poll_timer || poll_transition) return 0;
    arm_poll_timer();
    if (poll_timer) {
#ifdef WIN9X
        poll_deferred = 0;
#endif
        return 0;
    }
#ifdef WIN9X
    if (!can_suspend || i2c_busy || vmm_cur_vm() != vmm_sys_vm()) {
        poll_deferred = 1;
        return 0;
    }
    started = 0;
    poll_suspended = poll_transition = 1;
    return 1;
#else
    if (can_suspend) {
        /* Close poll admission. Only a priority event or idle may stop hardware. */
        started = 0;
        poll_suspend_pending = poll_transition = 1;
    }
    return poll_suspend_pending;
#endif
}

#ifdef WIN9X
/* A poll reservation is never canceled or replaced while the image is
   live: on Windows 98 SE, SHELL Appy dispatch takes about half a second,
   and the system VM priority event waits behind a busy MS-DOS box, so a
   slow stage is waited for. Only the close path cancels, in control-message
   context, where no priority callback of ours can be in progress; an Appy
   callback that is running finishes on its own. The generation lets a
   callback that was already dispatched see it is obsolete. */
static void cancel_poll_work(void)
{
    poll_generation++;
    if (poll_vm_event) vmm_cancel_priority_event(poll_vm_event, sysvm);
    if (poll_appy_event && !poll_appy_running) shell_cancel_appy_event(poll_appy_event);
    poll_vm_event = poll_appy_event = 0;
    ev_pending &= ~EV_POLL;
}

void vxd_retry_poll(void)
{
    u32 f = irq_save();
    if (!poll_closed && !poll_transition && !i2c_busy && !pnp_shutting_down()) {
        if (!started) poll_deferred = 0;
        else if (poll_deferred && !poll_appy_event) {
            if (queue_poll()) poll_deferred = 0;
            else recover_poll_timer(0);
        }
    }
    irq_restore(f);
}

static void close_poll_work(void)
{
    u32 f = irq_save();
    poll_closed = 1;
    cancel_poll_timer();
    cancel_poll_work();
    if (restore_event) shell_cancel_appy_event(restore_event);
    restore_event = 0;
    irq_restore(f);
}

static int dynamic_exit_veto(int poll_work)
{
    return static_boot || restore_event || poll_transition ||
           (poll_work && (poll_timer || ev_pending)) || pnp_batch_vm_pending() || pnp_live_owner();
}

static int reserve_dynamic_exit(void)
{
    u32 f = irq_save();
    int busy;

    /* Once stopped, an undispatched Appy request and its wakeup timer
       can be canceled in the control message if nothing else vetoes exit. */
    if (!started && !poll_transition && (ev_pending & EV_POLL) && poll_appy_event &&
        !poll_vm_event && !poll_appy_running && !dynamic_exit_veto(0) &&
        !i2cif_image_busy()) {
        cancel_poll_work();
        cancel_poll_timer();
    }
    busy = dynamic_exit_veto(1) || i2cif_image_busy() || !i2cif_reserve_exit();
    if (busy) vxd_retry_poll();
    else close_poll_work();
    irq_restore(f);
    return busy;
}

static void run_poll(void)
{
    u32 f = irq_save();
    int suspend, validated;
    if (poll_closed || !started) {
        irq_restore(f);
        return;
    }
    if (i2c_busy) {
        poll_deferred = !poll_timer;
        irq_restore(f);
        return;
    }
    suspend = recover_poll_timer(1);
    irq_restore(f);
    if (suspend) {
        pnp_validate_owners(1);
        suspend_polling();
        return;
    }
    if (poll_closed) return;
    validated = pnp_validate_owners(0);
    if (poll_closed) return;
    if (started && validated) core_poll();
    if (started && !poll_closed) pnp_tick();
}

void __cdecl vxd_poll_appy(u32 ref)
{
    u32 f = irq_save();
    if (ref != poll_generation || !(ev_pending & EV_POLL)) {
        irq_restore(f);
        return;
    }
    poll_appy_running = 1;
    irq_restore(f);
    if (!pnp_shutting_down()) run_poll();
    f = irq_save();
    poll_appy_running = 0;
    poll_appy_event = 0;
    ev_pending &= ~EV_POLL;
    if (!started) cancel_poll_timer();
    /* A timeout during this callback found the reservation live and could
       not rearm the timer: recover now, through a deferred poll if needed. */
    if (!poll_closed && !pnp_shutting_down()) recover_poll_timer(0);
    irq_restore(f);
    vxd_retry_poll();
}

/* VMM.H identifies Appy time as CONFIGMG_QUICK on 98/ME. SHELL.H
   describes CAAFL_RING0 as dispatch without GUI services. */
void __cdecl vxd_dispatch_poll(u32 ref)
{
    u32 f = irq_save();
    if (ref != poll_generation || !(ev_pending & EV_POLL)) {
        irq_restore(f);
        return;
    }
    poll_vm_event = 0;
    if (!poll_closed && !pnp_shutting_down()) poll_appy_event = shell_appy_event(thk_poll_appy, ref);
    if (!poll_appy_event) {
        ev_pending &= ~EV_POLL;
        if (!poll_closed && !pnp_shutting_down()) recover_poll_timer(0);
    }
    irq_restore(f);
}
#endif

#ifndef WIN9X
void __cdecl vxd_event(u32 vm, struct crs *c, u32 ref)
{
    u32 f = irq_save();
    int suspend;
    (void)c;
    if (vm != sysvm || vmm_cur_vm() != sysvm || ref != poll_generation ||
        !poll_vm_event || poll_closed || (!started && !poll_suspend_pending)) {
        irq_restore(f);
        return;
    }
    poll_vm_event = 0;
    if (poll_suspend_pending || recover_poll_timer(1)) {
        irq_restore(f);
        finish_poll_suspension();
        return;
    }
    /* Keep the reservation through core_poll so a timeout inside I2C work
       can leave recovery to this callback. */
    irq_restore(f);
    core_poll();
    f = irq_save();
    ev_pending = 0;
    suspend = !poll_closed && recover_poll_timer(1);
    irq_restore(f);
    if (suspend) finish_poll_suspension();
}
#endif

static void cancel_poll_timer(void)
{
    u32 f = irq_save();
    if (poll_timer) vmm_cancel_timeout(poll_timer);
    poll_timer = 0;
    irq_restore(f);
}

static void arm_poll_timer(void)
{
    poll_timer = vmm_set_timeout(timer_ms, (void *)thk_timer, 0);
}

/* The timeout leaves polling to the event. */
void __cdecl vxd_timer(u32 vm, struct crs *c)
{
    u32 f = irq_save();
#ifdef WIN9X
    int suspend = 0;
#endif
    (void)vm; (void)c;
    poll_timer = 0;    /* the timeout has fired */
#ifdef WIN9X
    if (poll_closed || (!started && !poll_transition)) goto done;
#else
    if (poll_closed || poll_suspend_pending || (!started && !poll_transition)) {
        irq_restore(f);
        return;
    }
#endif
    arm_poll_timer();
#ifdef WIN9X
    /* An outstanding reservation is waited for, however long it takes. */
    if (started && (ev_pending & EV_POLL) && !poll_appy_running) {
        if (!poll_timer) recover_poll_timer(0);
        goto done;
    }
    if (started && !queue_poll())
        suspend = recover_poll_timer(vmm_version() < 0x400);
done:
#else
    if (started && !queue_poll())
        recover_poll_timer(1);
#endif
    irq_restore(f);
#ifdef WIN9X
    if (suspend) suspend_polling();
#endif
}

const struct i2c_bus_if * __cdecl vxd_get_bus_interface(void);

/* V86 API: called by PLATDRV.SYS. AX = 0 DOS request (ES:BX), 1 API request (ES:BX), 2 poll,
   3 and 4 queue or consume the uninstaller's PS/2 restore. While pending,
   3 returns zero and 4 returns FFFEh. Function 3 keeps the legacy FFFFh
   failure code. Function 4 uses FFFDh for failure, FFFCh for stand-ins
   and FFFBh when ownership moved and nothing was restored.
   Function 20h returns the ring-0 bus table and RDCP signature to the system VM. */
void __cdecl vxd_v86api(u32 vm, struct crs *c)
{
    u32 fn = c->eax & 0xFFFF;
    u32 ptr = ((u32)c->es << 16) | (c->ebx & 0xFFFF);
    if (fn == PLAT_API_GET_BUS_TABLE) {
        /* The ring-0 table and its locking assume the system VM. */
        c->edx = 0;
        if (vm && vm == sysvm) {
            c->edx = (u32)vxd_get_bus_interface();
            c->ecx = PLAT_QUERY_SIG;
        }
        c->eax = c->edx ? 0 : 0xFFFF;
        return;
    }
#ifdef WIN9X
    if (fn == PLAT_API_PS2_RESTORE_RULE) {
        c->eax = vmm_version() >= 0x400 ? PLAT_PS2_RESTORE_RULE : 0xFFFF;
        return;
    }
    if (fn == 3 || fn == 4) {
        u32 failure = fn == 3 ? 0xFFFF : 0xFFFD;
        if (vmm_version() < 0x400) {
            c->eax = failure;
            return;
        }
        if (pnp_shutting_down()) {
            c->eax = failure;
            return;
        }
        if (!restore_event && !restore_complete)
            restore_event = shell_appy_event(thk_restore_appy, 0);
        if (restore_complete) {
            if (restore_result < 0) c->eax = failure;
            else if (fn == 4 && restore_result == PS2_RESTORE_LEFT) c->eax = PLAT_PS2_LEFT;
            else if (fn == 4 && (restore_result & PS2_RESTORE_STAND_IN)) c->eax = PLAT_PS2_STAND_IN;
            else c->eax = (u32)restore_result & 0xFFFF;
            if (fn == 4) restore_complete = 0;
        } else {
            c->eax = !restore_event ? failure : fn == 4 ? 0xFFFE : 0;
        }
        return;
    }
#endif
#ifndef WIN9X
    if (bss_pending || poll_closed) {
        c->eax = 0xFFFF;
        return;
    }
#endif
    if (!started) {
        c->eax = 0xFFFF;
        return;
    }
    cur_high = *(u32 *)(vm + 4);
    vmm_begin_crit();
    switch (fn) {
    case 1:
    {
        struct winapireq *r = plat_rm(ptr);
        r->status = (u16)core_api(r);
        c->eax = r->status;
        break;
    }
    case 2:
        c->eax = 0;
        {
            u32 f = irq_save();
            if (!queue_poll()) c->eax = 0xFFFF;
            irq_restore(f);
        }
        break;
    default:
        c->eax = 0xFFFF;
    }
    vmm_end_crit();
#ifdef WIN9X
    vxd_retry_poll();
#else
    if (fn == 2 && c->eax) {
        u32 f = irq_save();
        recover_poll_timer(1);
        irq_restore(f);
    }
#endif
}

/* The reduced image supports the PM version query only. */
void __cdecl vxd_pmapi(u32 vm, struct crs *c)
{
    (void)vm;
    if (c->eax & 0xFFFF) {
        c->eax = 0xFFFF;
        c->eflags |= 1;
        return;
    }
    c->eax = PLAT_IMAGE_VERSION;
    c->ebx = vxd_core_up();
    c->ecx = PLAT_BUILD_CAPS;
    c->eflags &= ~1UL;
}
static void calibrate_tsc(void)
{
    u32 t0, t1, c0, c1;
    t0 = vmm_system_time();
    while ((t1 = vmm_system_time()) == t0) ;
    if (!have_tsc) return;
    c0 = cpu_rdtsc_lo();
    while (vmm_system_time() - t1 < 50) ;
    c1 = cpu_rdtsc_lo();
#ifdef WIN9X
    tsc_per_us = (c1 - c0) / 50000UL;
#else
    tsc_per_us = (c1 - c0 + 49999UL) / 50000UL;     /* upwards: a delay is never short */
#endif
    if (!tsc_per_us) tsc_per_us = 1;
    ms_base = vmm_system_time();
    tsc_base = cpu_rdtsc64();
    tsc_per_ms = (c1 - c0) / 50UL;
    if (!tsc_per_ms) tsc_per_ms = 1;
}

static int find_cb(struct crs *c)
{
    u32 sv[0x6C / 4];
    int id;
    if (vxd_refdata) {
        cb_far = vxd_refdata;
        return 0;
    }
    if (!c || vmm_cur_vm() != vmm_sys_vm()) return -1;
    /* loaded from SYSTEM.INI: ask PLATDRV.SYS through INT 2Fh. Its multiplex id is not fixed,
       so every id from C0h to FFh is tried for the answer AL FFh, BX 'PL', CX 'AT' */
    vmm_save_client(sv, c);
    vmm_begin_nest_v86(c);
    for (id = PLAT_MX_FIRST; id <= PLAT_MX_LAST && !cb_far; id++) {
        c->eax = (u32)((id << 8) | 0x00);
        c->ebx = 0;
        c->ecx = 0;
        vmm_exec_int(0x2F, c);
        if ((c->eax & 0xFF) == 0xFF && (c->ebx & 0xFFFF) == PLAT_MX_BX &&
            (c->ecx & 0xFFFF) == PLAT_MX_CX)
            cb_far = ((u32)c->es << 16) | (c->edi & 0xFFFF);
    }
    vmm_end_nest(c);
    vmm_restore_client(sv, c);
    return cb_far ? 0 : -1;
}

static int name_is(const char *b, const char *name)
{
    while (*name) {
        if ((*b | 0x20) != *name) return 0;
        b++;
        name++;
    }
    return !*b;
}

/* Compare the file name part of mouse.drv case-insensitively. */
static int mouse_name_is(const char *m, const char *name)
{
    const char *b = m;
    while (*m) {
        if (*m == '\\' || *m == '/') b = m + 1;
        m++;
    }
    return name_is(b, name);
}

/* record 0001, section 6: one driver owns the 8042 aux port, the mouse driver slot and each
   PCI function. WINUSB 1.4 carries the same modules, so when its DOS driver, its VxD or its
   mouse driver is already there the host does not start its pointer, I2C or SMBus parts and
   logs why. */
/* Cleared with the rest of the BSS on initial static or dynamic load.
   Refresh when executing in the system VM; use the last result elsewhere. */
static int winsys_checked, winsys;
static int winmouse_checked, winmouse_present;

/* len bytes at an address a program answered with, or NULL. Up to the segment's end every
   address lies below 1 MB or in the HMA. A page that is not present here is not read, as the
   read could fault. That can be a DOS driver's own page only where it holds instance data of
   DOS as well and another virtual machine had it last. */
static const void *answered_mem(u32 segoff, u32 len)
{
    u32 lin = (u32)plat_rm(segoff), page, entry;
    if ((segoff & 0xFFFF) + len > 0x10000UL) return NULL;
    for (page = lin >> 12; page <= (lin + len - 1) >> 12; page++) {
        entry = 0;
        if (!vmm_page_entry(page, &entry) || !(entry & 1)) return NULL;
    }
    return (const void *)lin;
}

/* RDCUDOS.SYS and RDCUWAPI.COM of rdc-usb-dos give WINUSB.SYS's answer for programs written
   for it, and own none of the parts above. RDCUWAPI.COM says so in CX. RDCUDOS.SYS is known
   by the device name in the segment its block names. c holds the answer to INT 2Fh D400h.
   An answer that cannot be read counts as WINUSB.SYS's. */
static int answer_is_rdcusb(const struct crs *c)
{
    const struct wincb *b;
    const unsigned char *n;
    if ((c->ecx & 0xFFFF) == RDCU_WAPI_CX) return 1;
    if (!c->es) return 0;
    b = answered_mem(((u32)c->es << 16) | (c->edi & 0xFFFF), 36);   /* up to drvseg */
    if (!b || b->magic != WIN_MAGIC) return 0;
    n = answered_mem(((u32)b->drvseg << 16) | RDCU_HDR_NAME, 6);
    return n && *(const u32 *)n == RDCU_NAME_LO && *(const u16 *)(n + 4) == RDCU_NAME_HI;
}

static int coexist_check(struct crs *c, int allow_file)
{
    int winusb = 0, winmouse;
    /* WINUSB.SYS (the DOS driver): INT 2Fh D4h install check, answer AL FFh, BX 3357h */
    if (c && vmm_cur_vm() == vmm_sys_vm()) {
        u32 sv[0x6C / 4];
        vmm_save_client(sv, c);
        vmm_begin_nest_v86(c);
        c->eax = (WINUSB_MPLEX << 8) | 0x00;
        c->ebx = 0;
        c->ecx = 0;
        c->es = 0;                      /* for an answer without ES:DI */
        c->edi = 0;
        vmm_exec_int(0x2F, c);
        winsys = (c->eax & 0xFF) == 0xFF && (c->ebx & 0xFFFF) == WINUSB_MX_BX;
        if (winsys && answer_is_rdcusb(c)) winsys = 0;
        vmm_end_nest(c);
        vmm_restore_client(sv, c);
        winsys_checked = 1;
    }
    if (vmm_version() >= 0x400) {
        winusb = vmm_get_ddb(WINUSB_VXD_ID) != 0;
    } else if (c && vmm_cur_vm() == vmm_sys_vm()) {
        /* Windows 3.x has no Get_DDB: INT 2Fh 1684h with the device id answers ES:DI */
        u32 sv[0x6C / 4];
        vmm_save_client(sv, c);
        vmm_begin_nest_v86(c);
        c->eax = 0x1684;
        c->ebx = WINUSB_VXD_ID;
        vmm_exec_int(0x2F, c);
        if (c->es || (c->edi & 0xFFFF)) winusb = 1;
        vmm_end_nest(c);
        vmm_restore_client(sv, c);
    }
#ifdef WIN9X
    /* SYSTEM.INI on disk can already contain the next boot's mouse driver. */
    if (!(static_boot && deferred_boot && winmouse_checked))
#endif
    if (profile_ok() || allow_file) {
        winmouse = mouse_is_winmouse();
        winmouse_present = winmouse;
        winmouse_checked = winmouse >= 0;
    }
    winmouse = winmouse_checked ? winmouse_present : -1;
    if (winmouse >= 0 && (winsys || winusb || winmouse == 1)) {
        kprintf("vxd: %s is present, pointer, I2C and SMBus stay off\n",
                winmouse == 1 ? "WINMOUSE.DRV as mouse.drv" :
                winsys ? "WINUSB.SYS" : "WINUSB.386/WINUSB.VXD");
        cb->opts |= OPT_NOI2C;
        cb->opts2 |= OPT2_NOPS2 | OPT2_NOTP | OPT2_NOSMB;
    } else if (!winsys_checked || winmouse < 0) {
        kprintf("vxd: coexistence check incomplete, deferring hardware start\n");
        return -1;
    }
    return 0;
}

#ifdef WIN9X
/* the same section 6 check as core_start, for the PS/2 devnode that starts without
   going through core_start */
int vxd_coexist_check(void)
{
    u32 vm = vmm_sys_vm();
    cur_high = *(u32 *)(vm + 4);        /* an answer is read through it */
    return coexist_check((struct crs *)*(u32 *)(vm + 8), 0);
}

/* initialized data (a zero would land in the BSS, which the loader does not clear) */
#define DYN_NEW  0x4E455731UL
#define DYN_INIT 0x494E4931UL
static u32 dyn_state = DYN_NEW;
#endif

/* Starts the core. Without a DOS driver the control block lives in the VxD and the options
   come from SYSTEM.INI [PLATDRV] Options=; with one, the control block is PLATDRV.SYS's.
   SYSTEM.INI is readable (VMM profile services) only while Windows initializes the
   VxDs: always for the static VxDs of 3.x, for a Plug and Play driver of 95/98/ME only when
   Configuration Manager loads it at the start (VMM_GetSystemInitState before
   SYSSTATE_VXDINITCOMPLETED). Later the services are gone and calling them stops Windows. */
static int profile_ok(void)
{
#ifdef WIN9X
    u32 version = vmm_version();
    /* Windows 98/Me static boot cached its profile before deferring the core. */
    if (static_boot && deferred_boot) return 0;
    /* A dynamic 98/Me restart with IF clear skips the init-state call
       and profile services. Use the cached selection or SYSTEM.INI when
       readable, and defer if the coexistence check still needs data. */
    return version < 0x400 || query_init_state(version) < 0x30000000UL;
#else
    return vmm_version() < 0x400;
#endif
}

/* These services are discarded after VxD initialization. Keep only the directory bytes. */
#ifdef WIN9X
static void read_init_dirs(void)
#else
static void cache_init_dirs(void)
#endif
{
    const char *dir;
    u32 len = 0;

#ifndef WIN9X
    if (!profile_ok()) return;
#endif
    if (!config_dir[0]) {
        dir = vmm_config_dir();
        if (dir && strlen(dir) < sizeof(config_dir)) strlcpy(config_dir, dir, sizeof(config_dir));
    }
    if (!exec_dir[0]) {
        dir = vmm_exec_path(&len);
        if (dir && len && len < sizeof(exec_dir)) {
            memcpy(exec_dir, dir, len);
            exec_dir[len] = 0;
        }
    }
}

#ifdef WIN9X
static void cache_init_dirs(void)
{
    if (profile_ok()) read_init_dirs();
}
#endif

#ifdef WIN9X
static int system_root(char *path, u32 max)
{
    u32 len;
    if (max < 2) return 0;
    if (reg_string("Software\\Microsoft\\Windows\\CurrentVersion", "SystemRoot", path, max))
        return 0;
    len = strlen(path);
    if (path[len - 1] == '\\') return 1;
    if (len + 1 >= max) return 0;
    strlcat(path, "\\", max);
    return 1;
}

/* The uninstaller imports PLATPS.REG from the Windows SYSTEM directory. */
int vxd_ps2_reg_path(char *path, u32 max)
{
    const char *file = "PLATPS.REG";
    cache_init_dirs();
    if (exec_dir[0]) {
        u32 len = (u32)strlen(exec_dir);
        int separator = exec_dir[len - 1] != '\\';
        if (len + separator + strlen(file) >= max) return 0;
        strlcpy(path, exec_dir, max);
        if (separator) strlcat(path, "\\", max);
    } else {
        if (!system_root(path, max)) return 0;
        file = "SYSTEM\\PLATPS.REG";
    }
    if (strlen(path) + strlen(file) >= max) return 0;
    strlcat(path, file, max);
    return 1;
}
#endif

#ifdef WIN9X
static void ini_trim_end(char *start, char *end)
{
    while (end > start && (end[-1] == ' ' || end[-1] == '\t')) end--;
    *end = 0;
}

/* Parse one complete line. The first mouse.drv in [boot] supplies the answer. */
static const char *ini_mouse_value(char *line, int *boot)
{
    char *s;
    while (*line == ' ' || *line == '\t') line++;
    if (*line == '[') {
        s = line + 1;
        while (*s && *s != ']') s++;
        if (*s == ']') {
            ini_trim_end(line + 1, s);
            *boot = name_is(line + 1, "boot");
        }
    } else if (*boot) {
        s = line;
        while (*s && *s != '=') s++;
        if (*s == '=') {
            ini_trim_end(line, s);
            s++;
            while (*s == ' ' || *s == '\t') s++;
            ini_trim_end(s, s + strlen(s));
            if (name_is(line, "mouse.drv")) return s;
        }
    }
    return NULL;
}

/* Use the profile services while they last, then read SYSTEM.INI directly. */
static int mouse_driver_is(const char *name)
{
    static char line[4096];
    static int read_logged;
    struct ifs_r0_regs regs;
    char path[sizeof(config_dir) + sizeof("SYSTEM.INI")], chunk[512];
    const char *value = NULL;
    u32 read_err, close_err, h = 0, size, n, i, pos = 0, used = 0;
    int boot = 0, answer = -1, eof = 0, space = 0, overflow = 0;

    if (profile_ok()) {
        cache_init_dirs();
        return mouse_name_is(vmm_profile_string("boot", "mouse.drv", ""), name);
    }
    /* Open read-only and shared. The cached directory can come from WINDIR. */
    read_err = 1;
    if (config_dir[0]) {
        strlcpy(path, config_dir, sizeof(path));
        strlcat(path, "SYSTEM.INI", sizeof(path));
        h = ifs_r0io(0xD500, 0x0140, 0, 0x01, path, NULL, &read_err, NULL);
    }
    if (read_err) {
        if (!system_root(path, sizeof(path) - sizeof("SYSTEM.INI"))) return -1;
        strlcat(path, "SYSTEM.INI", sizeof(path));
        h = ifs_r0io(0xD500, 0x0140, 0, 0x01, path, NULL, &read_err, NULL);
    }
    if (read_err) return -1;
    /* Win98 SE can report the requested count when a read starts at EOF. */
    size = ifs_r0io(0xD800, h, 0, 0, NULL, NULL, &read_err, NULL);
    while (!read_err && !eof) {
        if (pos < size) {
            u32 want = MIN(sizeof(chunk), size - pos);
            n = ifs_r0io(0xD600, h, want, pos, chunk, NULL, &read_err, &regs);
            if (!read_logged) {
                read_logged = 1;
                kprintf("vxd: SYSTEM.INI D600 cf=%lu eax=%lx ecx=%lx\n", read_err, regs.eax, regs.ecx);
            }
            if (read_err || !n || n > want) goto close;
            pos += n;
        } else {
            eof = 1;
            chunk[0] = '\n';      /* finish a final line without a newline */
            n = 1;
        }
        for (i = 0; i < n; i++) {
            char ch = chunk[i];
            if (ch == '\r' || ch == '\n') {
                line[used] = 0;
                value = ini_mouse_value(line, &boot);
                if (value) {
                    /* A truncated assignment still takes precedence. */
                    if (!overflow) answer = mouse_name_is(value, name);
                    goto close;
                }
                used = space = overflow = 0;
            } else if (ch == ' ' || ch == '\t') {
                /* Trim outer whitespace and keep one space between tokens. */
                space = used != 0;
            } else if (used + space + 1 < sizeof(line)) {
                if (space) line[used++] = ' ';
                line[used++] = ch;
                space = 0;
            } else {
                overflow = 1;
            }
        }
    }
    if (!read_err) answer = 0;
close:
    ifs_r0io(0xD700, h, 0, 0, NULL, NULL, &close_err, NULL);
    return value || !close_err ? answer : -1;
}

#endif

static int mouse_is_winmouse(void)
{
#ifdef WIN9X
    return mouse_driver_is("winmouse.drv");
#else
    return profile_ok() ? mouse_name_is(vmm_profile_string("boot", "mouse.drv", ""), "winmouse.drv") : -1;
#endif
}

/* options: given (registry, Plug and Play) or from SYSTEM.INI [PLATDRV] Options= */
static int ini_read;            /* SYSTEM.INI options read (static load at the start) */
#ifdef WIN9X
static char boot_options[1024];     /* setupini.h VMAX, including the terminator */
static int boot_options_pending;
#endif
static int standalone;          /* no DOS driver: the control block lives in the VxD */

int vxd_standalone_cb(const char *o)
{
    if (!cb) {
        cb = vmm_heap_alloc(WIN_DOSOFF + sizeof(struct windos));
        if (!cb) return -1;
        owned_cb = cb;
        standalone = 1;
        memset(cb, 0, WIN_DOSOFF + sizeof(struct windos));
        cb->magic = WIN_MAGIC;
        cb->version = PLAT_IMAGE_VERSION;
        cb->caps = PLAT_BUILD_CAPS;
        kprintf("vxd: marker version %04x caps %08lx\n", PLAT_IMAGE_VERSION, (unsigned long)PLAT_BUILD_CAPS);
        cb->size = sizeof(struct wincb);
    }
#ifdef WIN9X
    if (boot_options_pending) {
        boot_options_pending = 0;
        ini_read = 1;
        if (boot_options[0]) hostopt_parse(boot_options);
        if (!o) o = "";
    }
#endif
    if (!o && ini_read) return 0;
    if (!o && !profile_ok()) {
        /* loaded after the start of Windows (new hardware, driver update): SYSTEM.INI is
           read at the next start */
        kprintf("vxd: loaded after the start of Windows, SYSTEM.INI options not read\n");
        o = "";
    }
    if (!o) {
        o = vmm_profile_string("PLATDRV", "Options", "");
        ini_read = 1;
    }
    if (o && *o) hostopt_parse(o);
    if (cb->opts & OPT_COM1) com_port = 0x3F8;
    return 0;
}

#ifdef WIN9X
/* ---- Windows 95/98/ME registry (VMM): the driver installed for a PCI function ---- */
extern u32 __cdecl vmm_reg_open(u32 key, const char *sub, u32 *out);
extern u32 __cdecl vmm_reg_close(u32 key);
extern u32 __cdecl vmm_reg_query(u32 key, const char *name, u32 *rsv, u32 *type, void *data, u32 *len);
#define HKLM 0x80000002UL

static int reg_string(const char *path, const char *name, char *out, u32 max)
{
    u32 k, len = max - 1;
    if (vmm_reg_open(HKLM, path, &k)) return -1;
    memset(out, 0, max);
    if (vmm_reg_query(k, name, NULL, NULL, out, &len)) out[0] = 0;
    vmm_reg_close(k);
    return out[0] ? 0 : -1;
}

extern u32 __cdecl vmm_reg_enum(u32 key, u32 i, char *name, u32 len);

/* 1 when the PCI function's devnode has this VxD as its device loader, or when that cannot
   be told (no registry yet, no devnode yet: Windows installs the driver later) */
int plat_pnp_ours(u32 bdf)
{
    static char path[160], name[96], drv[64], loader[32];
    u32 k, i;
    u16 ven = (u16)pci_rd32((int)(bdf >> 8), (int)((bdf >> 3) & 0x1F), (int)(bdf & 7), 0),
        dev = (u16)(pci_rd32((int)(bdf >> 8), (int)((bdf >> 3) & 0x1F), (int)(bdf & 7), 0) >> 16);
    char pre[24], inst[32];
    int found = 0;
    if (vmm_version() < 0x400) return 1;
    ksnprintf(pre, sizeof(pre), "VEN_%04X&DEV_%04X", ven, dev);
    ksnprintf(inst, sizeof(inst), "BUS_%02lX&DEV_%02lX&FUNC_%02lX", bdf >> 8, (bdf >> 3) & 0x1F, bdf & 7);
    if (vmm_reg_open(HKLM, "Enum\\PCI", &k)) return 1;
    for (i = 0; i < 256 && !found; i++) {
        memset(name, 0, sizeof(name));
        if (vmm_reg_enum(k, i, name, sizeof(name) - 1)) break;
        if (strncmp(name, pre, 17)) continue;
        ksnprintf(path, sizeof(path), "Enum\\PCI\\%s\\%s", name, inst);
        if (reg_string(path, "Driver", drv, sizeof(drv)) == 0) found = 1;
    }
    vmm_reg_close(k);
    if (!found) return 1;
    ksnprintf(path, sizeof(path), "System\\CurrentControlSet\\Services\\Class\\%s", drv);
    if (reg_string(path, "DevLoader", loader, sizeof(loader))) return 1;
    for (i = 0; loader[i]; i++)
        if (loader[i] >= 'a' && loader[i] <= 'z') loader[i] = (char)(loader[i] - 32);
    return !strncmp(loader, "PLAT.VXD", 9);
}

#endif

static int standalone_cb(void)
{
    return vxd_standalone_cb(NULL);
}

#ifdef WIN9X
static void core_start(u32 vm, struct crs *c, int pnp, int allow_file)
#else
static void core_start(u32 vm, struct crs *c, int allow_file)
#endif
{
    struct core_params p;
    u32 phys = 0, lin = 0, h, pages;
    sysvm = vm;
    cur_high = *(u32 *)(vm + 4);
#ifdef WIN9X
    if (pnp) {
        /* Windows 95/98/ME Plug and Play: our own control block, options from the registry */
        if ((!cb || boot_options_pending) && standalone_cb()) return;
        kprintf("vxd: Plug and Play start (options %08lx/%04x)\n", cb->opts, cb->opts2);
    } else
#endif
    if (find_cb(c)) {
        /* no PLATDRV.SYS loaded (Windows ME has no CONFIG.SYS): run on our own */
        if (standalone_cb()) return;
        kprintf("vxd: no DOS driver, standalone start (SYSTEM.INI options %08lx/%04x)\n", cb->opts, cb->opts2);
    } else {
        cb = (struct wincb *)(cur_high + ((cb_far >> 16) << 4) + (cb_far & 0xFFFF));
    }
    if (cb->magic != WIN_MAGIC) return;
    if (cb->opts & OPT_COM1) com_port = 0x3F8;
    if (coexist_check(c, allow_file)) return;
    have_tsc = cpu_has_tsc();
    if (have_tsc && cb->tsc_khz) {
        tsc_per_ms = cb->tsc_khz;
#ifdef WIN9X
        tsc_per_us = tsc_per_ms / 1000;
#else
        tsc_per_us = (tsc_per_ms + 999) / 1000;
#endif
        if (!tsc_per_us) tsc_per_us = 1;
        ms_base = vmm_system_time();
        tsc_base = cpu_rdtsc64();
    } else {
        calibrate_tsc();
    }
    /* 2 MB physically contiguous, fixed, below 4 GB, 64K aligned */
    for (pages = 512; pages >= 128; pages /= 2) {
        /* PageUseAlign | PageContig | PageFixed */
        lin = 0;
        h = vmm_page_alloc(pages, 0x0F, 0xFFFFF, 0x02 | 0x04 | 0x08, &phys, &lin);
        if (h && lin) {
            dma_pool = h;
            break;
        }
        if (h) vmm_page_free(h);
    }
    if (pages < 128) {
        kprintf("vxd: cannot allocate DMA pool\n");
        return;
    }
    memset(&p, 0, sizeof(p));
    p.pool_lin = lin;
    p.pool_phys = phys;
    p.pool_size = pages * 4096UL;
    p.cb_lin = (u32)cb;
    p.mode = PM_VXD;
#ifdef WIN9X
    if (pnp) p.flags = CPF_PNP;
#endif
    core_init(&p);
    core_up = 1;
}

int vxd_core_up(void)
{
    return core_up && started && poll_timer;
}

/* Reserve the transition across initialization or shutdown without holding
   the VMM critical section across hardware or Configuration Manager calls. */
#ifdef WIN9X
static int start_polling(u32 vm, struct crs *c, int pnp, int allow_file)
#else
static int start_polling(u32 vm, struct crs *c, int allow_file)
#endif
{
    u32 f = irq_save();
    if (poll_transition) {
        irq_restore(f);
        return -1;
    }
    poll_transition = 1;
    if (!poll_timer) arm_poll_timer();
    if (!poll_timer) {
        poll_transition = 0;
        irq_restore(f);
        return -1;
    }
    irq_restore(f);
#ifdef WIN9X
    if (!core_up) core_start(vm, c, pnp, allow_file);
#else
    if (!core_up) core_start(vm, c, allow_file);
#endif
    if (!core_up) {
        cancel_poll_timer();
        poll_transition = 0;
        return -1;
    }
    if (!tsc_per_us || !cb->tsc_khz) calibrate_tsc();
    if (poll_suspended) {
        core_resume();
    }

    /* A timeout can run during initialization. Publish the active state
       only once the timer has been checked with interrupts disabled. */
    f = irq_save();
    if (!poll_timer) arm_poll_timer();
    if (!poll_timer) {
        started = 0;
#ifdef WIN9X
        poll_suspended = 1;
        irq_restore(f);
        suspend_polling();
#else
        poll_suspend_pending = 1;
        irq_restore(f);
#endif
        return -1;
    }
    poll_suspended = 0;
#ifdef WIN9X
    poll_deferred = 0;
#endif
    started = 1;
    poll_transition = 0;
    irq_restore(f);
    return 0;
}

#ifdef WIN9X
static int start_pnp_polling(int allow_file)
{
    u32 vm = vmm_sys_vm();
    if (vxd_deferred_boot() && pnp_shutting_down()) return -1;
    return start_polling(vm, (struct crs *)*(u32 *)(vm + 8), 1, allow_file);
}

int vxd_boot_load(void)
{
    return static_boot;
}

int vxd_deferred_boot(void)
{
    return static_boot && deferred_boot;
}

int vxd_static_start_pending(void)
{
    return vxd_deferred_boot() && !vxd_core_up();
}

#define BOOT_WAIT_TRIES 120
/* Called only by the Appy batch after its one-second wakeup. */
int vxd_pnp_start_gate(int *tries)
{
    static int state_logged;
    u32 state;
    if (!vxd_static_start_pending()) return 0;
    state = vmm_get_system_init_state();
    if (state != SYSSTATE_IF_CLEAR) {
        if (state >= SYSSTATE_KERNEL32TERMINATED) return -1;
        if (!state_logged) {
            state_logged = 1;
            kprintf("vxd: first Appy init state %08lx\n", state);
        }
        if (state >= SYSSTATE_KERNEL32INITED) return 0;
    }
    if (*tries < BOOT_WAIT_TRIES) {
        if (++*tries < BOOT_WAIT_TRIES) return 1;
        kprintf("vxd: state %lx after %d tries, starting\n", state, *tries);
    }
    return 0;
}

int vxd_core_start_pnp(void)
{
    if (vxd_deferred_boot() && pnp_shutting_down()) return -1;
    if (vxd_static_start_pending()) return PNP_START_RETRY;
    if (vxd_core_up()) return 0;
    return start_pnp_polling(0);
}

int vxd_core_start_pnp_appy(void)
{
    if (vxd_deferred_boot() && pnp_shutting_down()) return -1;
    if (vxd_core_up()) return 0;
    return start_pnp_polling(1);
}
#endif

static int device_init(u32 vm, struct crs *c)
{
    if (vxd_core_up()) return 0;
#ifdef WIN9X
    if (start_polling(vm, c, vmm_version() >= 0x400, 0)) return 1;
#else
    if (!idle_installed) {
        vmm_install_idle();
        idle_installed = 1;
    }
    if (start_polling(vm, c, 0)) return 1;
#endif
    if (!standalone && !cb->vxd_entry) {
        cb->vxd_entry = vmm_alloc_v86_cb((void *)thk_v86api, 0);
        if (cb->vxd_entry) cb->flags |= CBF_VXD;
        kprintf("vxd: V86 entry %08lx\n", cb->vxd_entry);
    }
    return 0;
}

extern char bss_begin[], bss_end[];
extern u32 WINCORE_DDB[];
#pragma aux WINCORE_DDB "*"

/* a self-chosen, unregistered device id (inc/platid.h): another VxD could have taken it.
   The DDK documents that a VxD whose device id is already there refuses to load; Get_DDB
   says whether that is so (Windows 3.x has no Get_DDB). */
static int duplicate_id(void)
{
    u32 ddb;
    if (vmm_version() < 0x400) return 0;
    ddb = vmm_get_ddb(PLAT_VXD_ID);
    if (ddb && ddb != (u32)WINCORE_DDB) {
        kprintf("vxd: device id %04x is taken by %08lx, not loaded\n", PLAT_VXD_ID, ddb);
        return 1;
    }
    return 0;
}

/* Nonzero initializer keeps this guard outside the BSS. */
static int bss_pending = 1;

const struct i2c_bus_if * __cdecl vxd_get_bus_interface(void)
{
    const struct i2c_bus_if *bus;
    if (bss_pending) return NULL;
    bus = i2cif_get();
    if (!bus || bus->size < sizeof(*bus) || bus->version != I2C_IF_VERSION) return NULL;
    return bus;
}

#ifdef WIN9X
/* DeviceIoControl, with DIOCParams of VWIN32.H: the code is its fourth DWORD. A setup program
   asks before it installs, when Windows lists no node: does the firmware name a controller
   that the static load serves? The result is the answer, no buffer is used, and nothing starts. */
static u32 vxd_win32_call(const u32 *p)
{
    if (p[3] == 0 || p[3] == 0xFFFFFFFFUL) return 0;           /* open and close */
    if (p[3] != PLAT_IOCTL_NAMED) return 50;                   /* ERROR_NOT_SUPPORTED */
    return pkg_boot_named() ? 0 : 1168;                        /* ERROR_NOT_FOUND */
}
#endif

u32 __cdecl vxd_control(u32 msg, u32 vm, u32 edx, u32 esi, u32 *out_esi)
{
    (void)esi;
    (void)out_esi;
    /* /D: the life of the MS-DOS boxes (VM_Not_Executeable: EDX = the reason) */
    if (msg >= 0x07 && msg <= 0x0C && !bss_pending && cb && (cb->opts & OPT_DEBUG) && vm != sysvm)
        kprintf("vxd: VM %08lx %s %08lx\n", vm, msg == 0x07 ? "create" : msg == 0x08 ? "critical init" :
                msg == 0x09 ? "init" : msg == 0x0A ? "terminate" : msg == 0x0B ? "not executeable" : "destroy", edx);
#ifdef WIN9X
    if (!bss_pending && cb && (cb->opts & OPT_DEBUG)) {
        const char *name = NULL;

        switch (msg) {
        case 0x04: name = "SystemVMTerminate"; break;
        case 0x05: name = "SystemExit"; break;
        case 0x06: name = "SysCriticalExit"; break;
        case 0x32: name = "Kernel32Shutdown"; break;
        }
        if (name)
            kprintf("vxd: message %s vm=%08lx\n", name, vm);
    }
    if (!bss_pending) {
        if (vxd_deferred_boot()) {
            /* PNP_New_DevNode retries in its PnP handler. */
            if ((msg >= 0x05 && msg <= 0x06) || (msg >= 0x24 && msg <= 0x26) ||
                msg == 0x32) pnp_close_start_admission(); /* terminate / exit / Kernel32_Shutdown */
            else if (msg != 0x00 && msg != 0x04 && msg != 0x1B && msg != 0x22) {
                /* Kernel32_Initialized restarts the failure window, so a window
                   that ran out before it is restarted, not completed: accepted
                   starts can wait up to another 120 s. */
                if (msg == 0x31) pnp_new_lifecycle_state();
                pnp_retry_cold_batch();
            }
        } else if (msg >= 0x07 && msg <= 0x0C) pnp_retry_cold_batch();
        /* A poll left in poll_deferred (no timer, no reservation) comes
           back on a VM lifecycle message, Kernel32_Initialized, or a
           Power_Event resume (VMM.H 1Ah; ESI PWR_SUSPENDRESUME 2 or
           PWR_CRITICALRESUME 3). */
        if ((msg >= 0x07 && msg <= 0x0C) || msg == 0x31 ||
            (msg == 0x1A && (esi == 2 || esi == 3))) {
            if (msg == 0x1A) core_pnp_firmware_wake(static_boot);
            vxd_retry_poll();
        }
    }
#endif
    switch (msg) {
#ifdef WIN9X
    case 0x23:                  /* W32_DeviceIoControl */
        return bss_pending ? 50 : vxd_win32_call((const u32 *)esi);
    case 0x04:                  /* System_VM_Terminate */
    case 0x32:                  /* Kernel32_Shutdown */
        if (!bss_pending) {
            u32 f = irq_save();
            poll_closed = 1;
            cancel_poll_timer();
            if (msg == 0x04) pnp_close_start_admission();
            irq_restore(f);
        }
        return 0;
#endif
    case 0x00:                  /* Sys_Critical_Init */
        memset(bss_begin, 0, (u32)(bss_end - bss_begin));
        vxd_refdata = edx;
        if (duplicate_id()) return 1;
        sysvm = vmm_sys_vm();
        bss_pending = 0;
        return 0;
    case 0x01:                  /* Device_Init */
#ifdef WIN9X
    {
        u32 version = vmm_version();
        if (version >= 0x400 && !vxd_refdata) {
            /* Loaded by SYSTEM.INI before the I/O Supervisor. */
            if (version == 0x400) cache_init_dirs();
            dyn_state = DYN_INIT;
            if (!static_boot) {
                /* These boot profile services are discarded before a later start of the core. */
                strlcpy(boot_options, vmm_profile_string("PLATDRV", "Options", ""), sizeof(boot_options));
                boot_options_pending = 1;
            }
            if (!static_boot && version > 0x400) {
                deferred_boot = 1;
                read_init_dirs();
                standalone_cb();    /* keep the cache for Appy if allocation fails */
                winmouse_present = mouse_name_is(vmm_profile_string("boot", "mouse.drv", ""), "winmouse.drv");
                winmouse_checked = winmouse_present >= 0;
            }
            kprintf("vxd: loaded at the start of Windows, VMM %lx\n", version);
            if (!static_boot) {
                static_boot = 1;
                pnp_init();
                if (deferred_boot) pnp_queue_boot_start();
            }
            /* else a PCI controller that Windows starts brings the core up */
            if (!deferred_boot && pkg_boot_named()) vxd_core_start_pnp();
            return 0;
        }
    }
#endif
        cache_init_dirs();
        return device_init(vm, (struct crs *)*(u32 *)(vm + 8));
    case 0x05:                  /* System_Exit */
#ifdef WIN9X
        if (static_boot) {
            close_poll_work();
            return 0;
        }
#endif
        /* fall through */
    case 0x06: {                /* Sys_Critical_Exit */
#ifdef WIN9X
        close_poll_work();
#else
        u32 f = irq_save();
        /* Close admission before notifying clients, which can call back in. */
        poll_closed = 1;
        cancel_poll_timer();
        if (poll_vm_event) vmm_cancel_priority_event(poll_vm_event, sysvm);
        poll_vm_event = ev_pending = 0;
        if (poll_suspend_pending) poll_suspend_pending = poll_transition = 0;
        irq_restore(f);
#endif
        i2cif_notify_shutdown();
#ifdef WIN9X
        pnp_exit();
#endif
        cancel_poll_timer();
        if (core_up) {
            started = 0;
            core_up = 0;
            if (!poll_suspended) core_shutdown(0);
            poll_suspended = 0;
            cb->vxd_entry = 0;
            cb->flags &= ~CBF_VXD;
            cb->flags |= CBF_REINIT;
        }
        i2cif_force_exit();
        return 0;
    }
    case 0x1B:                  /* Sys_Dynamic_Device_Init: loaded by the Configuration Manager */
#ifdef WIN9X
        if (dyn_state == DYN_INIT) {
            /* loaded again for another devnode: everything stays as it is */
            kprintf("vxd: dynamic init again\n");
            return 0;
        }
        memset(bss_begin, 0, (u32)(bss_end - bss_begin));
        cache_init_dirs();
        kprintf("vxd: dynamic load, VMM %lx\n", vmm_version());
        if (duplicate_id()) return 1;
        dyn_state = DYN_INIT;
        pnp_init();
        sysvm = vmm_sys_vm();
        bss_pending = 0;
        i2cif_image_ready();
        if (vmm_version() >= 0x400)
            vxd_call_plat_arrived(vmm_get_ddb(PLAT_WINHID_VXD_ID));
#endif
        return 0;
    case 0x1C:                  /* Sys_Dynamic_Device_Exit */
#ifdef WIN9X
        if (reserve_dynamic_exit()) return 1;
        i2cif_notify_shutdown();
        pnp_exit();
        if (core_up) {
            started = 0;
            core_up = 0;
            if (!poll_suspended) core_shutdown(0);
            poll_suspended = 0;
        }
        i2cif_force_exit();
        i2cif_pool_stop();
        if (dma_pool) vmm_page_free(dma_pool);
        dma_pool = 0;
        if (owned_cb) {
            if (cb == owned_cb) cb = NULL;
            vmm_heap_free(owned_cb);
            owned_cb = NULL;
            standalone = 0;
        }
        dyn_state = DYN_NEW;
#endif
        return 0;
    case 0x22:                  /* PNP_New_DevNode: EBX = devnode, EDX = load type */
#ifdef WIN9X
        return pnp_new_devnode(vm, edx);
#else
        return 0;
#endif
    }
    return 0;
}
