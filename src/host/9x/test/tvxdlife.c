/* Host tests for the VxD lifecycle against mocked VMM, Configuration Manager
   and file services. Check startup, polling, bus services, owner teardown,
   coexistence and legacy 9x backup recovery. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
int strcmp(const char *a, const char *b);
char *strstr(const char *, const char *);
int memcmp(const void *a, const void *b, size_t n);
#include "tvxdstub.h"
#include "usb.h"
#include "vxd.h"
#include "pnpint.h"
#include "i2cbus.h"
#include "i2cif_private.h"
#include "../inc/platid.h"

/* DDB fields shared by the public 3.1 and 98 DDK layouts, in dwords. */
enum { DDB_NAME = 3, DDB_CONTROL = 6, DDB_V86 = 7, DDB_PM = 8,
       DDB_SERVICES = 12, DDB_SERVICE_COUNT = 13 };
extern u32 WINCORE_DDB[];
#pragma aux WINCORE_DDB "*"
static u32 mock_winhid_ddb[DDB_SERVICE_COUNT + 1];
static int mock_winhid, n_winhid_lookups, n_plat_arrivals;
#ifdef WIN9X
static void (*poll_hook)(void);
#endif
static u32 mock_plat_ddb;       /* zero until the VMM links PLAT, or a duplicate DDB */
extern void __cdecl mock_winhid_arrival(void);

/* corent.c is included below under test-specific names. */
struct wincb *cb;

/* ---- a fake system VM: offset +4 is the high linear base, +8 the client registers ---- */
struct fakevm { u32 pad; u32 high; u32 client; };
static struct fakevm fakevm;
static struct crs fakecrs;
#define VMH ((u32)&fakevm)
#ifndef WIN9X
static struct fakevm dos_vm;
static struct crs dos_crs;
#define DOS_VMH ((u32)&dos_vm)

struct vm_callback {
    void *entry;
    u32 ref;
};
static struct vm_callback win31_event, win31_timeout, win31_v86;
static u32 win31_event_flags;
static void *win31_idle;
extern void __cdecl thk_idle(void);
static int win31_event_cancels, win31_far_returns;
static u32 win31_stop_vm;
extern void __cdecl thk_event(void);
#endif

/* Model the VMM callback registers while executing the linked image thunk. */
static void call_vm_callback(void *entry, u32 vm, struct crs *crs, u32 ref);
#pragma aux call_vm_callback = "push ebp" "mov ebp, ecx" "call eax" "pop ebp" \
    parm [eax] [ebx] [ecx] [edx]

/* ---- scripted service state ---- */
static int verbose;
static u32 mock_systime, mock_rdtsc;
static u32 mock_systime_step = 100;
static int mock_tsc = 1, mock_context, n_bad_context;
#ifdef WIN9X
static unsigned n_poll_priority_cancel, n_timeout_priority_cancel;
static unsigned n_appy_cancel, n_timeout_appy_cancel, n_timeout_appy_submit;
/* System VM boost ledger: raised when an event is scheduled, lowered when
   its callback returns. The DDK says a valid cancel removes the boost; the
   ledger keeps it, the pessimistic case, so any cancel shows as a leak. */
static long boost_ledger;
static int poll_reservations, poll_reservations_max;
/* The control message being handled (mock_context 5), and a fake SHELL
   that accepts but never dispatches Appy requests after Kernel32_Shutdown. */
static u32 control_esi;
static int appy_closed;
#endif
static int poll_priority, batch_priority;
#ifdef WIN9X
static u32 poll_priority_ref, poll_appy_ref;
#endif
static void (__cdecl *poll_appy)(u32), (__cdecl *batch_appy)(u32);
extern void __cdecl thk_dispatch_poll(void);
extern void __cdecl thk_dispatch_batch(void);
extern void __cdecl thk_poll_appy(u32);
extern void __cdecl thk_batch_appy(u32);
extern void __cdecl thk_restore_appy(u32);
static void (__cdecl *restore_appy)(u32);
static void (__cdecl *fail_appy)(u32);
enum { APPY_POLL = 1, APPY_BATCH, APPY_RESTORE };
static u32 batch_appy_handle = APPY_BATCH;

/* Raw CONFIGMG.H values from the Win95 and Win98/ME DDKs. */
#define DDK_CONFIG_START        1
#define DDK_CONFIG_STOP         2
#define DDK_CONFIG_TEST         3
#define DDK_CONFIG_REMOVE       4
#define DDK_CONFIG_PREREMOVE    0x0C
#define DDK_CONFIG_PREREMOVE2   0x0E
#define DDK_TEST_CAN_STOP       0
#define DDK_DN_STARTED          8
#define DDK_CR_SUCCESS          0
#define DDK_CR_INVALID_DEVNODE  5
#define DDK_CR_NO_SUCH_DEVNODE  0x0D
#define DDK_CONFIG_APM          8
#define DDK_CM_SETUP_PROP_CHANGE 3
#define DDK_CM_REGISTRY_HARDWARE 0
#define DDK_CM_REGISTRY_SOFTWARE 1
#define DDK_CR_BUFFER_SMALL    0x1A
#define DDK_CR_NO_SUCH_VALUE    0x25
#define DDK_CR_WRONG_TYPE       0x26
#define DDK95_TEST_SUSPEND      1
#define DDK95_SUSPEND_OK        5
#define DDK95_RESUME_STANDBY    6
#define DDK95_RESUME_SUSPEND    7
#define DDK95_RESUME_CRITICAL   8
#define DDK95_APM_UI            0x80000000UL
/* CONFIG_APM_FLAGS_MASK and D-state subfunctions are shared by 98 and ME. */
#define DDK98_QUERY_D3          2
#define DDK98_SET_D1            7
#define DDK98_SET_D2            8
#define DDK98_RESUME_D0         0x0A
#define DDK98_SUSPEND_LOCKED    0x20000000UL
#define DDK98_ARM_WAKEUP        0x10000000UL
#define DDK98_APM_CRITICAL      0x08000000UL

static u32 mock_version = 0x400;
static u32 mock_init_state, mock_last_timeout_ms;
static int n_init_state_calls, mock_irq_mask;
static int n_wait_limit_logs, wait_limit_tries;
static u32 wait_limit_state;
static int mock_other_vm, mock_v86_nest, n_dos_probes;
static u32 mock_event_vm;
static int mock_winsys;          /* WINUSB.SYS answers the D4h install check */
static u16 mock_d4_cx, mock_d4_es, mock_d4_di;  /* what that answer has in CX and ES:DI */
static int mock_winusb;          /* WINUSB.386 / WINUSB.VXD is loaded */
static const char *mock_mouse_selection, *mock_boot_options;
static int mock_winmouse;        /* mouse.drv is winmouse.drv */
static int mock_heap_fail, n_heap_free, n_page_free;
static int crit_depth, n_hw_under_crit;
static int mock_page_fail;
static int mock_timeout_fail, mock_poll_fail, mock_priority_fail, n_v86_alloc, n_timeout_cancel;
static int n_pci_started, n_core_init, n_8042_io;
static int n_priority_event, n_set_timeout;
static const char *mock_system_root;
static const char *mock_exec_dir;
static int n_late_icode;
static char mock_open_path[280];
static char mock_config_dir[64];  /* vmm_config_dir's answer, ends with a backslash */
static char mock_sysini[8192];   /* SYSTEM.INI content for the late-load coexistence check */
static int n_sysini, n_sysini_outside_reads;
static u32 mock_read_fail_at = (u32)-1, mock_sysini_zero_at = (u32)-1;
static int mock_open_fail, mock_close_fail, n_file_reads, mock_overread_count;
static int mock_ps2_overread_count, mock_ps2_short_read;
static u32 mock_ps2_read_chunk;
static const char *mock_bad_open_path;
static int mock_write_fail, mock_reenter_restore, mock_nested_restore;
u32 __cdecl vxd_control(u32 msg, u32 vm, u32 edx, u32 esi, u32 *out_esi);
u32 __cdecl vxd_cmconfig(u32 func, u32 sub, u32 dn, u32 ref, u32 flags);

/* ---- VMM services ---- */
u32 __cdecl vmm_sys_vm(void) { return VMH; }
u32 __cdecl vmm_cur_vm(void)
{
#ifdef WIN9X
    return mock_other_vm ? VMH + 0x1000 : VMH;
#else
    return mock_other_vm ? DOS_VMH : VMH;
#endif
}
u32 __cdecl vmm_system_time(void) { mock_systime += mock_systime_step; return mock_systime; }
u32 __cdecl vmm_version(void) { return mock_version; }
u32 __cdecl vmm_set_timeout(u32 ms, void *func, u32 ref)
{
    (void)func; (void)ref;
    n_set_timeout++;
    mock_last_timeout_ms = ms;
    if (mock_timeout_fail || (mock_poll_fail && ms != 250 && ms != 1000)) return 0;
#ifndef WIN9X
    win31_timeout.entry = func;
    win31_timeout.ref = ref;
#endif
    return 1;
}
void __cdecl vmm_cancel_timeout(u32 h)
{
    if (h) n_timeout_cancel++;
}
void __cdecl vmm_begin_crit(void) { crit_depth++; }
void __cdecl vmm_end_crit(void) { crit_depth--; }
void * __cdecl vmm_heap_alloc(u32 size) { return mock_heap_fail ? NULL : calloc(1, size); }
void __cdecl vmm_heap_free(void *p) { n_heap_free++; free(p); }
u32 __cdecl vmm_init_state(void)
{
    if (mock_context == 1 || mock_context == 2 || crit_depth) n_bad_context++;
    n_init_state_calls++;
    return mock_init_state;
}
#ifdef WIN9X
u32 __cdecl vmm_get_system_init_state(void)
{
    return mock_irq_mask ? SYSSTATE_IF_CLEAR : vmm_init_state();
}
#endif
u32 __cdecl vmm_get_ddb(u32 id)
{
    if (id == PLAT_WINHID_VXD_ID) {
        n_winhid_lookups++;
        return mock_winhid ? (u32)mock_winhid_ddb : 0;
    }
    if (id == PLAT_VXD_ID) return mock_plat_ddb;
    return (id == WINUSB_VXD_ID && mock_winusb) ? 1 : 0;
}
const char * __cdecl vmm_profile_string(const char *section, const char *key, const char *def)
{
    if (mock_boot_options && !strcmp(section, "PLATDRV") && !strcmp(key, "Options"))
        return mock_boot_options;
    if (!strncmp(key, "mouse.drv", sizeof("mouse.drv"))) {
        if (mock_mouse_selection) return mock_mouse_selection;
        if (mock_winmouse) return "winmouse.drv";
    }
    return def;
}
u32 __cdecl vmm_page_alloc(u32 npages, u32 align, u32 maxphys, u32 flags, u32 *phys, u32 *lin)
{
    (void)npages; (void)align; (void)maxphys; (void)flags;
    if (mock_page_fail) return 0;       /* the DMA pool cannot be allocated */
    *phys = 0x1000; *lin = 0x80000000UL;
    return 1;
}
void __cdecl vmm_page_free(u32 h) { if (h == 1) n_page_free++; }
static u32 mock_page_base, mock_absent_page = ~0UL;     /* counted from the VM's page 0 */
static int mock_entry_fail;
u32 __cdecl vmm_page_entry(u32 page, u32 *entry)
{
    *entry = page - mock_page_base == mock_absent_page ? 0x66 : 0x67;
    return !mock_entry_fail;
}
u32 __cdecl vmm_map_phys(u32 phys, u32 len) { (void)phys; (void)len; return 0x90000000UL; }
u32 __cdecl vmm_alloc_v86_cb(void *func, u32 ref)
{
#ifdef WIN9X
    (void)func;
    (void)ref;
#else
    win31_v86.entry = func;
    win31_v86.ref = ref;
#endif
    n_v86_alloc++;
    return 0x4321;
}

#ifndef WIN9X
void __cdecl vmm_install_idle(void) { win31_idle = (void *)thk_idle; }
int __cdecl vmm_crit_owned(void) { return crit_depth != 0; }

void __cdecl mock_simulate_far_ret(u32 vm, struct crs *c)
{
    if (vm != DOS_VMH || c != &dos_crs) n_bad_context++;
    win31_far_returns++;
}
#endif
u32 __cdecl vmm_priority_event(u32 boost, u32 vm, u32 flags, u32 ref, void *func, u32 timeout)
{
    (void)boost; (void)ref; (void)timeout;
    if (func == (void *)thk_dispatch_poll || func == (void *)thk_dispatch_batch) {
        if (vm != VMH || flags != 0x6B) n_bad_context++;
        if (!mock_priority_fail) {
            if (func == (void *)thk_dispatch_poll) {
                poll_priority = 1;
#ifdef WIN9X
                poll_priority_ref = ref;
                boost_ledger += (long)boost;
                if (++poll_reservations > poll_reservations_max)
                    poll_reservations_max = poll_reservations;
#endif
            } else batch_priority = 1;
        }
    }
#ifndef WIN9X
    if (func != (void *)thk_event || vm != VMH || flags != 0x0B ||
        boost != 0x1000 || timeout || win31_event.entry) n_bad_context++;
    if (!mock_priority_fail) {
        win31_event.entry = func;
        win31_event.ref = ref;
        win31_event_flags = flags;
    }
#endif
    mock_event_vm = vm;
    n_priority_event++;
    return mock_priority_fail ? 0 : func == (void *)thk_dispatch_poll ? 3 : 1;
}
#ifdef WIN9X
u32 __cdecl shell_appy_event(void (__cdecl *func)(u32), u32 ref)
{
    if (mock_context == 1) n_timeout_appy_submit++;
    if (mock_context == 1 || crit_depth || mock_other_vm) n_bad_context++;
    if (func == fail_appy) return 0;
    if (func == thk_poll_appy) {
        poll_appy = func;
        poll_appy_ref = ref;
        if (++poll_reservations > poll_reservations_max)
            poll_reservations_max = poll_reservations;
        return APPY_POLL;
    }
    if (func == thk_batch_appy) { batch_appy = func; return batch_appy_handle; }
    if (func == thk_restore_appy) { restore_appy = func; return APPY_RESTORE; }
    n_bad_context++;
    return 0;
}
#endif

void __cdecl shell_cancel_appy_event(u32 h)
{
#ifdef WIN9X
    n_appy_cancel++;
    if (mock_context == 1) n_timeout_appy_cancel++;
#endif
    if (h == batch_appy_handle && batch_appy) batch_appy = NULL;
    else if (h == APPY_BATCH) batch_appy = NULL;
    else if (h == APPY_POLL) {
#ifdef WIN9X
        if (poll_appy) poll_reservations--;
#endif
        poll_appy = NULL;
    }
    else if (h == APPY_RESTORE) restore_appy = NULL;
    else n_bad_context++;
}

void __cdecl vmm_cancel_priority_event(u32 h, u32 vm)
{
#ifdef WIN9X
    if (mock_context == 1) n_timeout_priority_cancel++;
    if (h == 3 && vm == VMH) {
        n_poll_priority_cancel++;
        if (poll_priority) poll_reservations--;
        poll_priority = 0;
        return;
    }
    if (h != 1 || vm != VMH || !batch_priority) n_bad_context++;
    batch_priority = 0;
#else
    if (h != 1 || vm != VMH || !win31_event.entry) n_bad_context++;
    win31_event.entry = NULL;
    win31_event_cancels++;
#endif
}
void __cdecl vmm_begin_nest_v86(struct crs *c) { (void)c; mock_v86_nest = 1; }
void __cdecl vmm_end_nest(struct crs *c) { (void)c; mock_v86_nest = 0; }
void __cdecl vmm_exec_int(u32 n, struct crs *c)
{
    if (n != 0x2F) n_bad_context++;
    if (c->eax == (u32)(WINUSB_MPLEX << 8)) n_dos_probes++;
    if (mock_winsys && !mock_other_vm && mock_v86_nest && c == &fakecrs &&
        c->eax == (u32)(WINUSB_MPLEX << 8)) {
        c->eax = 0xFF;
        c->ebx = WINUSB_MX_BX;
        c->ecx |= mock_d4_cx;
        if (mock_d4_es) {
            c->es = mock_d4_es;
            c->edi = mock_d4_di;
        }
    } else {
        c->eax = 0;
        c->ebx = 0;
#ifndef WIN9X
        c->es = 0;
        c->edi = 0;
#endif
    }
}
void __cdecl vmm_save_client(void *buf, struct crs *c) { (void)buf; (void)c; }
void __cdecl vmm_restore_client(void *buf, struct crs *c) { (void)buf; (void)c; }
static const char *mock_mouse_driver_key;

u32 __cdecl vmm_reg_open(u32 key, const char *sub, u32 *out)
{
    if (key != 0x80000002UL) return 1;
    if (strcmp(sub, "Software\\Microsoft\\Windows\\CurrentVersion") &&
        strncmp(sub, "System\\CurrentControlSet\\Services\\Class\\Mouse\\", sizeof("System\\CurrentControlSet\\Services\\Class\\Mouse\\") - 1) &&
        strncmp(sub, "Enum\\", 5)) return 1;
    if ((!mock_mouse_driver_key && !strcmp(sub, "System\\CurrentControlSet\\Services\\Class\\Mouse\\0001")) ||
        !strcmp(sub, "Enum\\ACPI\\PNP0F13")) {
        *out = 2;
        return 0;
    }
    *out = 1;
    return 0;
}
u32 __cdecl vmm_reg_close(u32 key) { (void)key; return 0; }
u32 __cdecl vmm_reg_enum(u32 key, u32 i, char *name, u32 len) { (void)key; (void)i; (void)name; (void)len; return 1; }
u32 __cdecl vmm_reg_query(u32 key, const char *name, u32 *rsv, u32 *type, void *data, u32 *len)
{
    (void)key; (void)rsv; (void)type;
    if (strncmp(name, "SystemRoot", sizeof("SystemRoot")) || !mock_system_root || strlen(mock_system_root) >= *len) return 1;
    strcpy(data, mock_system_root);
    *len = strlen(data) + 1;
    return 0;
}

/* ---- Configuration Manager ---- */
static int n_pnp_init, mock_init_reenter, n_cm_setup, mock_cm_setup_fail, mock_cm_started;
static int mock_irq = 12, mock_irqattr, mock_log_conf_fail;
static u32 mock_had_options_status;
u32 __cdecl cm_get_version(void)
{
    n_pnp_init++;
    if (mock_init_reenter) {
        mock_init_reenter = 0;
        vxd_control(0x01, VMH, 0, 0, 0);
    }
    return 0x400;
}
static char mock_mouse_loader[32], mock_second_loader[32];
static int mock_no_mouse_node, mock_no_root, mock_second_mouse, mock_backup_fail, n_private_problem;
static u32 last_problem_dn;
#include "../inc/ps2reg.h"
static char mock_options[128], mock_old_options[128], mock_regfile[PS2_REG_MAX];
static char mock_regtemp[PS2_REG_MAX], mock_regprevious[PS2_REG_MAX], mock_regpre[PS2_REG_MAX];
static u32 mock_regpre_bytes;
static struct {
    char kind[16], written[2], missing[PS2_VALUE_COUNT + 2], old[4][128], current[3][128];
} mock_mou_backup[2];
static const char *const mock_mouse_names[] = { "DevLoader", "DriverDesc", "InfPath", "InfSection" };
static int n_bad_ps2_file_regs;
static u32 mock_com_info_error;
static char mock_extra[PS2_VALUE_COUNT][128], mock_extra_old[PS2_VALUE_COUNT][128];
static const char *mock_delete_fail;
static int mock_deleted_options;
static int mock_restore_fail, mock_second_restore_fail, mock_old_options_saved;
static u32 mock_gone_mouse, mock_empty_id, mock_driver_missing, mock_driver_error;
static int mock_gone_mouse_after;
static char mock_had_options[2], mock_adopt_pending[2];
static int mock_adopt_pending_present;
static char mock_desc[128], mock_old_desc[128];
static int mock_old_desc_saved, mock_driver_read_fail;
static const char *mock_options_read_fail;
static int mock_restore_marker_fail_after_loader;
static const char *mock_adopt_fail_value;
static u32 mock_drop_problem_node, mock_gone_pci, mock_pci_window[4];
static plat_u32 mock_pci_bar[4], mock_pci_bar_hi[4], mock_move_hi;
static unsigned mock_pci_device;
static int n_cm_status, n_cm_alloc;
static int mock_pci_refresh_fail;
static u32 mock_config_during_status, mock_gone_pci_status = DDK_CR_INVALID_DEVNODE;
static const char *mock_new_id;

u32 __cdecl cm_locate_devnode(u32 *pdn, const char *id, u32 flags)
{
    (void)flags;
    if (id || mock_no_root || !mock_mouse_loader[0]) return CR_FAILURE;
    *pdn = 1;
    return CR_SUCCESS;
}
u32 __cdecl cm_get_parent(u32 *pdn, u32 dn, u32 flags) { (void)pdn; (void)dn; (void)flags; return CR_FAILURE; }
u32 __cdecl cm_get_child(u32 *pdn, u32 dn, u32 flags)
{
    (void)flags;
    if (dn != 1 || !mock_second_mouse) return DDK_CR_NO_SUCH_DEVNODE;
    *pdn = 2;
    return CR_SUCCESS;
}
u32 __cdecl cm_get_sibling(u32 *pdn, u32 dn, u32 flags)
{
    (void)pdn; (void)dn; (void)flags;
    return DDK_CR_NO_SUCH_DEVNODE;
}
u32 __cdecl cm_get_device_id(u32 dn, char *buf, u32 len, u32 flags)
{
    (void)flags;
    if (mock_new_id) {
        strlcpy(buf, mock_new_id, len);
        return CR_SUCCESS;
    }
    if (dn == 99) return DDK_CR_INVALID_DEVNODE;
    if (dn == mock_gone_mouse && !mock_gone_mouse_after) return DDK_CR_NO_SUCH_DEVNODE;
    if (dn == mock_gone_mouse) mock_gone_mouse_after--;
    if (dn == mock_empty_id) {
        if (len) buf[0] = 0;
        return DDK_CR_SUCCESS;
    }
    if (dn != 1 && dn != 2) return DDK_CR_INVALID_DEVNODE;
    if (mock_no_mouse_node) {
        strlcpy(buf, "HTREE\\ROOT\\0", len);
        return CR_SUCCESS;
    }
    if (dn == 2) {
        strlcpy(buf, "ACPI\\PNP0F0B", len);
        return CR_SUCCESS;
    }
    strlcpy(buf, "ACPI\\PNP0F03", len);
    return CR_SUCCESS;
}
u32 __cdecl cm_create_devnode(u32 *pdn, const char *id, u32 parent, u32 flags) { (void)pdn; (void)id; (void)parent; (void)flags; return CR_FAILURE; }
u32 __cdecl cm_remove_subtree(u32 dn, u32 flags) { (void)dn; (void)flags; return CR_SUCCESS; }
u32 __cdecl cm_register_device_driver(u32 dn, void *handler, u32 ref, u32 flags) { (void)dn; (void)handler; (void)ref; (void)flags; return CR_SUCCESS; }
void __cdecl mmdevldr_register(u32 dn, void *handler, u32 ref) { (void)dn; (void)handler; (void)ref; }
u32 __cdecl cm_register_enumerator(u32 dn, void *handler, u32 flags) { (void)dn; (void)handler; (void)flags; return CR_SUCCESS; }
u32 __cdecl cm_call_at_appy_time(void *handler, u32 ref, u32 flags) { (void)handler; (void)ref; (void)flags; return CR_SUCCESS; }
#ifdef WIN9X
u32 __cdecl cm_get_devnode_status(u32 *status, u32 *problem, u32 dn, u32 flags)
{
    (void)flags;
    if (mock_context == 1 || mock_context == 2 || crit_depth) n_bad_context++;
    n_cm_status++;
    *problem = 0;
    *status = DDK_DN_STARTED;
    if (dn == mock_config_during_status) {
        mock_config_during_status = 0;
        vxd_cmconfig(DDK_CONFIG_TEST, DDK_TEST_CAN_STOP, dn, 0, 0);
    }
    return dn == mock_gone_pci ? mock_gone_pci_status : DDK_CR_SUCCESS;
}
u32 __cdecl cm_get_alloc_log_conf(struct cmconfig *c, u32 dn, u32 flags)
{
    struct pnode *p = pnp_node_by_dn(dn);
    (void)flags;
    if (mock_context == 1 || mock_context == 2 || crit_depth) n_bad_context++;
    n_cm_alloc++;
    if (mock_move_hi) {                 /* the BAR moves while the allocation is asked for */
        mock_pci_bar_hi[0] = mock_move_hi;
        mock_move_hi = 0;
    }
    if (mock_log_conf_fail) return CR_FAILURE;
    if (p && p->kind == PK_PCI && p->bdf >= 0xA8 && p->bdf <= 0xAB) {
        u32 window = mock_pci_window[p->bdf - 0xA8];
        if (window) {
            c->nmem = 1;
            c->membase[0] = window;
            c->memlen[0] = 0x1000;
            return CR_SUCCESS;
        }
    }
    c->nirq = mock_irq != 0;
    c->irq[0] = mock_irq;
    c->irqattr[0] = mock_irqattr;
    return CR_SUCCESS;
}
u32 __cdecl cm_setup_devnode(u32 dn, u32 flags)
{
    n_cm_setup++;
    if (crit_depth) n_hw_under_crit++;
    if (mock_cm_setup_fail || flags != DDK_CM_SETUP_PROP_CHANGE) return CR_FAILURE;
    mock_cm_started = vxd_cmconfig(DDK_CONFIG_START, 0, dn, 0, 0) == CR_SUCCESS;
    return mock_cm_started ? CR_SUCCESS : CR_FAILURE;
}
#endif
u32 __cdecl cm_read_registry_value(u32 dn, const char *subkey, const char *name, u32 type, void *buf, u32 *len, u32 flags)
{
    (void)subkey; (void)type;
    if (dn == 1) {
        unsigned i;
        for (i = PS2_MOUSE_DRIVER; i < PS2_VALUE_COUNT; i++) {
            if (flags == DDK_CM_REGISTRY_SOFTWARE && !strncmp(name, "PlatOld", 7) &&
                !strcmp(name + 7, ps2_value_names[i])) {
                if (!mock_extra_old[i][0]) return DDK_CR_NO_SUCH_VALUE;
                strlcpy(buf, mock_extra_old[i], *len);
                *len = strlen(buf) + 1;
                return CR_SUCCESS;
            }
            if (flags == (ps2_enum_value(i) ? DDK_CM_REGISTRY_HARDWARE : DDK_CM_REGISTRY_SOFTWARE) &&
                !strcmp(name, ps2_value_names[i])) {
                if (i == PS2_COM_INFO && mock_com_info_error) return mock_com_info_error;
                if (!mock_extra[i][0]) return DDK_CR_NO_SUCH_VALUE;
                strlcpy(buf, mock_extra[i], *len);
                *len = strlen(buf) + 1;
                return CR_SUCCESS;
            }
        }
    }
    if (dn == 1 && flags == DDK_CM_REGISTRY_SOFTWARE &&
        mock_options_read_fail && !strcmp(name, mock_options_read_fail)) return CR_FAILURE;
    if ((dn == 1 || dn == 2) && flags == DDK_CM_REGISTRY_SOFTWARE) {
        const char *saved = NULL;
        unsigned i, k = dn - 1;
        if (!strcmp(name, "PlatBackup")) saved = mock_mou_backup[k].kind;
        if (!strcmp(name, "PlatBackupWritten")) saved = mock_mou_backup[k].written;
        if (!strcmp(name, "PlatOldMissing")) saved = mock_mou_backup[k].missing;
        for (i = 0; i < 4; i++) {
            if (!strncmp(name, "PlatOld", 7) && !strcmp(name + 7, mock_mouse_names[i]))
                saved = mock_mou_backup[k].old[i];
            if (i && !strcmp(name, mock_mouse_names[i])) saved = mock_mou_backup[k].current[i - 1];
        }
        if (saved && *saved) {
            strlcpy(buf, saved, *len);
            *len = strlen(buf) + 1;
            return CR_SUCCESS;
        }
    }
    if (dn == 2 && mock_second_mouse && flags == DDK_CM_REGISTRY_SOFTWARE && !strcmp(name, "DevLoader")) {
        strlcpy(buf, mock_second_loader[0] ? mock_second_loader : "PLAT.VXD", *len);
        *len = strlen(buf) + 1;
        return CR_SUCCESS;
    }
    if (dn == 1 && mock_mouse_loader[0] && flags == DDK_CM_REGISTRY_SOFTWARE &&
        !strncmp(name, "DevLoader", sizeof("DevLoader"))) {
        strlcpy(buf, mock_mouse_loader, *len);
        *len = strlen(buf) + 1;
        return CR_SUCCESS;
    }
    if (dn == 1 && flags == DDK_CM_REGISTRY_SOFTWARE) {
        const char *value = NULL;
        if (!strcmp(name, "Options") && mock_options[0]) value = mock_options;
        if (!strcmp(name, "PlatOldOptions") && mock_old_options_saved) value = mock_old_options;
        if (!strcmp(name, "PlatHadOptions")) {
            if (mock_had_options_status) return mock_had_options_status;
            if (mock_had_options[0]) value = mock_had_options;
        }
        if (!strcmp(name, "PlatAdoptPending") && mock_adopt_pending_present) value = mock_adopt_pending;
        if (!strcmp(name, "PlatOldDeviceDesc") && mock_old_desc_saved) value = mock_old_desc;
        if (value) {
            strlcpy(buf, value, *len);
            *len = strlen(buf) + 1;
            return CR_SUCCESS;
        }
    }
    if (dn == 1 && flags == DDK_CM_REGISTRY_HARDWARE && !strcmp(name, "DeviceDesc")) {
        strlcpy(buf, mock_desc, *len);
        *len = strlen(buf) + 1;
        return CR_SUCCESS;
    }
    if ((dn == 1 || dn == 2) && flags == DDK_CM_REGISTRY_HARDWARE && !strcmp(name, "Driver")) {
        if (dn == mock_driver_read_fail) return CR_FAILURE;
        if (dn == mock_driver_missing) return mock_driver_error;
        strlcpy(buf, dn == 1 && mock_mouse_driver_key ? mock_mouse_driver_key :
                     dn == 1 ? "Mouse\\0000" : "Mouse\\0001", *len);
        return CR_SUCCESS;
    }
    return DDK_CR_NO_SUCH_VALUE;
}
u32 __cdecl cm_write_registry_value(u32 dn, const char *subkey, const char *name, u32 type, const void *buf, u32 len, u32 flags)
{
    (void)subkey; (void)type; (void)len;
    if (mock_adopt_fail_value && !strcmp(name, mock_adopt_fail_value)) return CR_FAILURE;
    if (dn == 1) {
        unsigned i;
        for (i = PS2_MOUSE_DRIVER; i < PS2_VALUE_COUNT; i++) {
            if (flags == DDK_CM_REGISTRY_SOFTWARE && !strncmp(name, "PlatOld", 7) &&
                !strcmp(name + 7, ps2_value_names[i])) {
                strlcpy(mock_extra_old[i], buf, sizeof(mock_extra_old[i]));
                return CR_SUCCESS;
            }
            if (flags == (ps2_enum_value(i) ? DDK_CM_REGISTRY_HARDWARE : DDK_CM_REGISTRY_SOFTWARE) &&
                !strcmp(name, ps2_value_names[i])) {
                strlcpy(mock_extra[i], buf, sizeof(mock_extra[i]));
                return CR_SUCCESS;
            }
        }
    }
    if ((dn == 1 || dn == 2) && flags == DDK_CM_REGISTRY_SOFTWARE) {
        unsigned i, k = dn - 1;
        if (!strcmp(name, "PlatBackup")) strlcpy(mock_mou_backup[k].kind, buf, sizeof(mock_mou_backup[k].kind));
        if (!strcmp(name, "PlatBackupWritten")) strcpy(mock_mou_backup[k].written, buf);
        if (!strcmp(name, "PlatOldMissing")) strcpy(mock_mou_backup[k].missing, buf);
        for (i = 0; i < 4; i++) {
            if (!strncmp(name, "PlatOld", 7) && !strcmp(name + 7, mock_mouse_names[i]))
                strlcpy(mock_mou_backup[k].old[i], buf, sizeof(mock_mou_backup[k].old[i]));
            if (i && !strcmp(name, mock_mouse_names[i]))
                strlcpy(mock_mou_backup[k].current[i - 1], buf, sizeof(mock_mou_backup[k].current[i - 1]));
        }
    }
    if (dn == 2 && mock_second_mouse && flags == DDK_CM_REGISTRY_SOFTWARE && !strcmp(name, "DevLoader")) {
        if (mock_second_restore_fail) return CR_FAILURE;
        strlcpy(mock_second_loader, buf, sizeof(mock_second_loader));
    }
    if (dn == 1 && flags == DDK_CM_REGISTRY_HARDWARE && !strcmp(name, "DeviceDesc"))
        strlcpy(mock_desc, buf, sizeof(mock_desc));
    if (dn == 1 && mock_mouse_loader[0] && flags == DDK_CM_REGISTRY_SOFTWARE &&
        !strncmp(name, "DevLoader", sizeof("DevLoader")))
        strlcpy(mock_mouse_loader, buf, sizeof(mock_mouse_loader));
    if (dn == 1 && flags == DDK_CM_REGISTRY_SOFTWARE) {
        if (!strcmp(name, "PlatOldOptions")) {
            if (mock_backup_fail) return CR_FAILURE;
            strlcpy(mock_old_options, buf, sizeof(mock_old_options));
            mock_old_options_saved = 1;
        }
        if (!strcmp(name, "PlatHadOptions")) strlcpy(mock_had_options, buf, sizeof(mock_had_options));
        if (!strcmp(name, "PlatAdoptPending")) {
            if (mock_restore_marker_fail_after_loader && strcmp(mock_mouse_loader, "PLAT.VXD"))
                return CR_FAILURE;
            strlcpy(mock_adopt_pending, buf, sizeof(mock_adopt_pending));
            mock_adopt_pending_present = 1;
        }
        if (!strcmp(name, "PlatOldDeviceDesc")) {
            strlcpy(mock_old_desc, buf, sizeof(mock_old_desc));
            mock_old_desc_saved = 1;
        }
        if (!strcmp(name, "Options")) {
            if (mock_restore_fail) return CR_FAILURE;
            strlcpy(mock_options, buf, sizeof(mock_options));
        }
    }
    return CR_SUCCESS;
}
u32 __cdecl cm_set_private_problem(u32 dn, u32 ref, u32 flags)
{
    (void)ref; (void)flags;
    if (crit_depth) n_hw_under_crit++;
    last_problem_dn = dn;
    n_private_problem++;
#ifdef WIN9X
    if (mock_drop_problem_node) {
        u32 removed = mock_drop_problem_node;
        mock_drop_problem_node = 0;
        vxd_cmconfig(DDK_CONFIG_REMOVE, 0, removed, 0, 0);
    }
#endif
    return CR_SUCCESS;
}

u32 __cdecl vmm_reg_delete_value(u32 key, const char *name)
{
    unsigned i, k = key - 1;
    if (mock_delete_fail && !strcmp(name, mock_delete_fail)) return 5;
    if (!strcmp(name, "PlatBackup")) mock_mou_backup[k].kind[0] = 0;
    if (!strcmp(name, "PlatBackupWritten")) mock_mou_backup[k].written[0] = 0;
    if (!strcmp(name, "PlatOldMissing")) mock_mou_backup[k].missing[0] = 0;
    for (i = 0; i < 4; i++)
        if (!strncmp(name, "PlatOld", 7) && !strcmp(name + 7, mock_mouse_names[i]))
            mock_mou_backup[k].old[i][0] = 0;
    if (k == 0) {
        if (!strcmp(name, "Options")) {
            mock_options[0] = 0;
            mock_deleted_options++;
        }
        if (!strcmp(name, "PlatHadOptions")) mock_had_options[0] = 0;
        if (!strcmp(name, "PlatAdoptPending")) {
            mock_adopt_pending[0] = 0;
            mock_adopt_pending_present = 0;
        }
        if (!strcmp(name, "PlatOldOptions")) mock_old_options_saved = 0;
        if (!strcmp(name, "PlatOldDeviceDesc")) mock_old_desc_saved = 0;
        for (i = PS2_MOUSE_DRIVER; i < PS2_VALUE_COUNT; i++) {
            if (!strcmp(name, ps2_value_names[i])) mock_extra[i][0] = 0;
            if (!strncmp(name, "PlatOld", 7) && !strcmp(name + 7, ps2_value_names[i]))
                mock_extra_old[i][0] = 0;
        }
    }
    return 0;
}

/* ---- nested execution helpers and IFS manager ---- */
const char * __cdecl vmm_exec_path(u32 *dirlen)
{
    *dirlen = 0;
    if (mock_init_state >= 0x30000000UL) {
        n_late_icode++;
        return NULL;
    }
    if (mock_exec_dir) *dirlen = strlen(mock_exec_dir);
    return mock_exec_dir;
}
const char * __cdecl vmm_config_dir(void)
{
    if (mock_init_state >= 0x30000000UL) {
        n_late_icode++;
        return NULL;
    }
    return mock_config_dir;
}
static char *mock_reg_path(const char *path)
{
    const char *ext = path + strlen(path) - 3;
    if (!strcmp(ext, "TMP")) return mock_regtemp;
    if (!strcmp(ext, "BAK")) return mock_regprevious;
    if (!strcmp(ext, "REG")) return mock_regfile;
    if (!strcmp(ext, "PRE")) return mock_regpre;
    return NULL;
}
static u32 mock_reg_size(const char *file)
{
    return file == mock_regpre && mock_regpre_bytes ? mock_regpre_bytes : (u32)strlen(file);
}

/* The test runs the production thunk. Model the service's register outputs here. */
struct mock_ifs_regs { u32 eax, ecx, carry; };
void __cdecl mock_ifs_r0io(u32 rbx, u32 rdx, const void *rsi, const void *rdi,
                          struct mock_ifs_regs *regs)
{
    u32 func = regs->eax, rcx = regs->ecx;
    u32 *err = &regs->carry;
    regs->ecx = 0;
    if (mock_context == 1 || mock_context == 2 || mock_context == 4 || crit_depth)
        n_bad_context++;
    *err = 0;
    if (func == 0xD500) {
#ifdef WIN9X
        if (mock_reenter_restore) {
            mock_reenter_restore = 0;
            mock_nested_restore = pnp_ps2_restore();
        }
#endif
        strlcpy(mock_open_path, rsi, sizeof(mock_open_path));
        if (mock_reg_path(rsi) == mock_regtemp && (rbx != 0x22 || rcx || rdx != 0x12 || rdi))
            n_bad_ps2_file_regs++;
        *err = mock_open_fail || (mock_bad_open_path && !strcmp(mock_open_path, mock_bad_open_path));
        if (!*err && rdx == 0x12) {
            char *file = mock_reg_path(rsi);
            if (file) file[0] = 0;
        }
        regs->eax = *err ? 5 : 0x0F00;
        regs->ecx = rdx == 0x12 ? 2 : 1;
        return;
    }
    if (func == 0xD700) {
        if (rbx != 0x0F00 || rcx || rdx || rsi || rdi) n_bad_ps2_file_regs++;
        *err = mock_close_fail;
    }
    if (func == 0xD601 || func == 0xD603) {
        char *file = mock_reg_path(mock_open_path);
        u32 len = rcx;
        if (rbx != 0x0F00 || !rcx || rdx || !rsi || rdi) n_bad_ps2_file_regs++;
        if (file) {
            memcpy(file, rsi, MIN(len, sizeof(mock_regtemp) - 1));
            file[MIN(len, sizeof(mock_regtemp) - 1)] = 0;
        }
        *err = mock_write_fail;
        regs->eax = *err ? 5 : func;
        regs->ecx = len;
        return;
    }
    if (func == 0x4300) {
        const char *file = mock_reg_path(rsi);
        if (!file || !file[0]) {
            *err = 1;
            regs->eax = 2;                  /* file not found */
        } else regs->eax = 0;
        return;
    }
    if (func == DDK_R0_GETFILESIZE) {
        const char *file = mock_reg_path(mock_open_path);
        const char *name = "SYSTEM.INI";
        size_t len = strlen(mock_open_path), name_len = strlen(name);
        if (rbx != 0x0F00 || rcx || rdx || rsi || rdi) n_bad_ps2_file_regs++;
        if (file) regs->eax = mock_reg_size(file);
        else if (len > name_len && mock_open_path[len - name_len - 1] == '\\' &&
                 !strcmp(mock_open_path + len - name_len, name))
            regs->eax = (u32)n_sysini;
        else {
            *err = 1;
            regs->eax = 6;   /* invalid handle */
        }
        return;
    }
    if (func == DDK_R0_READFILE || func == 0xD602) {
        const char *file = mock_reg_path(mock_open_path);
        regs->eax = func;
        if (file) {
            u32 len = mock_reg_size(file);
            if (mock_ps2_short_read && rdx) {
                regs->ecx = 0;
            } else if (rdx < len) {
                u32 count = MIN(rcx, len - rdx);
                if (mock_ps2_read_chunk) count = MIN(count, mock_ps2_read_chunk);
                memcpy((void *)rsi, file + rdx, count);
                regs->ecx = count;
            } else {
                /* Win98 SE can leave ECX at the requested count at EOF. */
                regs->ecx = rcx;
            }
            if ((mock_ps2_overread_count == 1 && !rdx) ||
                (mock_ps2_overread_count == 2 && rdx)) {
                regs->ecx = rdx ? (u32)-1 : rcx + 1;
                mock_ps2_overread_count = 0;
            }
        } else {                            /* read mock_sysini */
            u32 len = (u32)n_sysini;
            n_file_reads++;
            if (rdx >= len || rcx > len - rdx) n_sysini_outside_reads++;
            if (rdx >= mock_read_fail_at) {
                *err = 1;
                regs->eax = 5;
            } else if (rdx >= mock_sysini_zero_at) {
                regs->ecx = 0;
            } else if (rdx < len) {
                regs->ecx = MIN(rcx, len - rdx);
                memcpy((void *)rsi, mock_sysini + rdx, regs->ecx);
                if (!rdx && mock_overread_count) regs->ecx++;
            } else {
                /* At EOF the service can leave ECX unchanged and copy nothing. */
                regs->ecx = rcx;
            }
        }
        return;
    }
    regs->eax = *err ? 5 : 0;                /* close */
}

/* ---- CPU / port I/O helpers (core.h's #pragma aux bodies, replaced for the host) ---- */
int __cdecl cpu_has_tsc(void) { return mock_tsc; }
u32 __cdecl cpu_rdtsc_lo(void) { mock_rdtsc += 1000; return mock_rdtsc; }
u64 __cdecl cpu_rdtsc64(void) { mock_rdtsc += 1000; return mock_rdtsc; }
u32 irq_save(void) { return mock_irq_mask++; }
void irq_restore(u32 f) { mock_irq_mask = (int)f; }
void cpu_pause(void) { }
u8 inb(u16 port)
{
    if (port == 0x60 || port == 0x64) n_8042_io++;
    return 0;
}
u16 inw(u16 port) { (void)port; return 0; }
u32 inl(u16 port) { (void)port; return 0; }
void outb(u16 port, u8 v)
{
    (void)v;
    if (port == 0x60 || port == 0x64) n_8042_io++;
}
void outw(u16 port, u16 v) { (void)port; (void)v; }
void outl(u16 port, u32 v) { (void)port; (void)v; }

/* ---- library ---- */
static const char *const ps2_pre_log_formats[] = {
    "pnp: PLATPS %s attr got=%lx err=%lx\n",
    "pnp: PLATPS %s keys n=%d id=%s driver=%s\n",
    "pnp: PLATPS %s open err=%lx\n",
    "pnp: PLATPS %s size=%lu read n=%lu err=%lx close=%lx\n",
    "pnp: PLATPS %s parse exact=%d null=%d\n",
    "pnp: PLATPS %s return=%d stand_in=%d plat_loader=%d\n"
};
static unsigned n_ps2_pre_logs[ARRAY_SIZE(ps2_pre_log_formats)], n_ps2_read_return_logs;
void kprintf(const char *fmt, ...)
{
    va_list ap;
    unsigned i;
    va_start(ap, fmt);
    if (!strcmp(fmt, "vxd: state %lx after %d tries, starting\n")) {
        n_wait_limit_logs++;
        wait_limit_state = va_arg(ap, u32);
        wait_limit_tries = va_arg(ap, int);
    }
    if (!strcmp(fmt, "pnp: PLATPS %s read off=%lu want=%lu got=%lu err=%lx\n") &&
        !strcmp(va_arg(ap, const char *), "PRE"))
        n_ps2_read_return_logs++;
    for (i = 0; i < ARRAY_SIZE(ps2_pre_log_formats); i++) {
        if (strcmp(fmt, ps2_pre_log_formats[i])) continue;
        if (!strcmp(va_arg(ap, const char *), "PRE")) n_ps2_pre_logs[i]++;
        break;
    }
    va_end(ap);
    if (!verbose) return;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}
int ksnprintf(char *buf, u32 n, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vsnprintf(buf, (size_t)n, fmt, ap);
    va_end(ap);
    return r;
}
void strlcpy(char *d, const char *s, u32 n)
{
    if (n) { while (--n && *s) *d++ = *s++; *d = 0; }
}
void strlcat(char *d, const char *s, u32 n)
{
    while (*d && n) { d++; n--; }
    while (--n && *s) *d++ = *s++;
    *d = 0;
}

/* The existing VxD tests script core results. The I2C interface cases
   switch to the real core, with the same mock VMM and CONFIGMG. */
static int real_i2c;
static int real_core_init(struct core_params *p);
static int real_core_api(struct winapireq *r);
#ifdef WIN9X
static int real_core_pnp_start(struct pcidev *d);
static int real_core_pnp_stop(u32 bdf, int hw);
static void real_core_pnp_suspend(u32 bdf);
#endif
static void real_core_poll(void);
static void real_core_shutdown(int how);
static void real_core_suspend(void);
static void real_core_resume(void);

int core_init(struct core_params *p)
{
    if (real_i2c) return real_core_init(p);
    n_core_init++;
    return 0;
}
static int mock_pci_reject, mock_i2c;
static u32 mock_start_cm_func, mock_start_cm_dn;
static int mock_start_cm_restart;
static int pci_result[4], pci_starts[4], pci_hw_stops[4], pci_sw_stops[4], pci_live[4];
int i2c_pci_class(const struct pcidev *p)
{
    /* the rule of dwi2c.c: class 0C80h, or Intel 1180h with a listed id (here 31AC) */
    if (p->sub != 0x80) return 0;
    return p->cls == 0x0C || (p->cls == 0x11 && p->vendor == 0x8086 && p->device == 0x31AC);
}
#ifdef WIN9X
int core_pnp_start(struct pcidev *d)
{
    int i = (int)PCI_BDF(d) - 0xA8;
    if (real_i2c) return real_core_pnp_start(d);
    if (mock_pci_reject) return -2;
    if (mock_i2c && i >= 0 && i < 4) {
        pci_starts[i]++;
        if (mock_start_cm_func) {
            u32 func = mock_start_cm_func;
            mock_start_cm_func = 0;
            vxd_cmconfig(func, 0, mock_start_cm_dn, 0, 0);
            if (mock_start_cm_restart)
                vxd_cmconfig(DDK_CONFIG_START, 0, mock_start_cm_dn, 0, 0);
        }
        if (pci_result[i] < 0) return -1;
        pci_live[i] = 1;
        return pci_result[i];
    }
    n_pci_started++;
    return 0;
}
#endif
static int mock_stop_owner(u32 bdf, int hw)
{
    int i = (int)bdf - 0xA8;
    if (!mock_i2c || i < 0 || i >= 4) return 1;
#ifndef WIN9X
    if (hw && i == 0) {
        win31_stop_vm = vmm_cur_vm();
        if (crit_depth) n_hw_under_crit++;
    }
#endif
    if (hw) pci_hw_stops[i]++;
    else pci_sw_stops[i]++;
    pci_live[i] = 0;
    return 1;
}
#ifdef WIN9X
static int n_firmware_wakes;
static int wake_recheck, n_firmware_late;
void core_pnp_firmware_wake(int recheck) { n_firmware_wakes++; wake_recheck = recheck; }
void core_pnp_firmware_late(void) { n_firmware_late++; }
int core_pnp_stop(u32 bdf, int hw)
{
    return real_i2c ? real_core_pnp_stop(bdf, hw) : mock_stop_owner(bdf, hw);
}
void core_pnp_suspend(u32 bdf)
{
    if (real_i2c) real_core_pnp_suspend(bdf);
    else mock_stop_owner(bdf, 0);
}
#endif
static int n_core_poll, n_core_shutdown, n_core_resume;
#ifndef WIN9X
static void (*during_core_poll)(void);
#endif
static int expect_pci_retired, polled_stale_pci;
void core_poll(void)
{
#ifndef WIN9X
    if (crit_depth || mock_other_vm) n_bad_context++;
    n_core_poll++;
#endif
    if (real_i2c) {
        real_core_poll();
        return;
    }
    if (expect_pci_retired && pci_live[0]) polled_stale_pci++;
#ifdef WIN9X
    n_core_poll++;
    if (poll_hook) poll_hook();
#else
    if (during_core_poll) during_core_poll();
#endif
}
int core_irq(int irq) { (void)irq; return 0; }
int core_api(struct winapireq *r) { return real_i2c ? real_core_api(r) : 0; }
void core_shutdown(int how)
{
    int i;
    (void)how;
    if (real_i2c) {
        real_core_shutdown(how);
        return;
    }
    if (crit_depth) n_hw_under_crit++;
    n_core_shutdown++;
    if (mock_i2c)
        for (i = 0; i < 4; i++)
            if (pci_live[i]) mock_stop_owner(0xA8 + i, 1);
}
void core_suspend(void)
{
    if (real_i2c) real_core_suspend();
    else core_shutdown(0);
}
static int mock_lose_timer_on_resume;
void __cdecl vxd_timer(u32 vm, struct crs *c);
void core_resume(void)
{
    if (crit_depth) n_hw_under_crit++;
    if (real_i2c) {
        real_core_resume();
        return;
    }
    n_core_resume++;
    if (mock_lose_timer_on_resume) {
        mock_timeout_fail = 1;
        vxd_timer(VMH, &fakecrs);
    }
}

/* ---- PCI / options ---- */
int PLAT_CALL pci_fill(struct pcidev *d, int bus, int dev, int fn)
{
    if (mock_pci_refresh_fail) return -1;
    memset(d, 0, sizeof(*d));
    d->bus = (u8)bus;
    d->dev = (u8)dev;
    d->fn = (u8)fn;
    d->vendor = 0x8086;
    d->device = mock_pci_device ? mock_pci_device : 0x1234;
    if (mock_i2c && !bus && dev == 0x15 && fn < 4) {
        d->cls = 0x0C;
        d->sub = 0x80;
        d->bar[0] = mock_pci_bar[fn];
        d->bar[1] = mock_pci_bar_hi[fn];
    }
    return 0;
}

plat_u32 PLAT_CALL pci_rd32(int bus, int dev, int fn, int off)
{
    return 0;
}
#define hostopt_parse parse_real_options
#include "../core/hostopt.c"
#undef hostopt_parse
static char mock_parsed_options[1024];

void hostopt_parse(const char *s)
{
    strlcpy(mock_parsed_options, s, sizeof(mock_parsed_options));
    parse_real_options(s);
}

/* ---- the callback thunks of vxdent.asm ---- */
#ifdef WIN9X
void __cdecl thk_timer(void) { }
void __cdecl thk_v86api(void) { }
#endif
void __cdecl thk_pnpbatch(void) { }
void __cdecl thk_dispatch_poll(void) { }
void __cdecl thk_dispatch_batch(void) { }
void __cdecl thk_cmconfig(void) { }
void __cdecl thk_cmenum(void) { }
void __cdecl thk_appy(void) { }

/* ---- the drivers under test ---- */
static void (*after_image_check)(void), (*after_exit_reservation)(void);

static int checked_image_busy(void)
{
    int busy = i2cif_image_busy();
    if (!busy && after_image_check) {
        void (*hook)(void) = after_image_check;
        after_image_check = NULL;
        hook();
    }
    return busy;
}

static int reserved_image_exit(void)
{
    int reserved = i2cif_reserve_exit();
    if (reserved && after_exit_reservation) {
        void (*hook)(void) = after_exit_reservation;
        after_exit_reservation = NULL;
        hook();
    }
    return reserved;
}

#define i2cif_image_busy checked_image_busy
#define i2cif_reserve_exit reserved_image_exit
#include "../vxd/platvxd.c"
#undef i2cif_reserve_exit
#undef i2cif_image_busy
#ifdef WIN9X
static int mock_cannot_stop;
static int checked_can_stop(u32 id) { return (!mock_cannot_stop || id != 0x10000UL) && i2cif_can_stop(id); }
#define i2cif_can_stop checked_can_stop
#include "../vxd/pnp.c"
#undef i2cif_can_stop
#include "../vxd/pnpin.c"
/* pnpboot.c has its own test, tpnpboot.c */
static int mock_boot_wanted = 1, n_boot_asked, n_boot_started, n_boot_stopped, mock_boot_holds;
int pkg_boot_named(void) { return mock_boot_wanted; }
int pkg_boot_wanted(void) { n_boot_asked++; return mock_boot_wanted; }
void pkg_boot_started(u32 dn, const char *id) { (void)dn; (void)id; n_boot_started++; }
void pkg_boot_stopped(u32 dn) { (void)dn; n_boot_stopped++; }
int pkg_boot_holds(u32 dn) { (void)dn; return mock_boot_holds; }
int plat_i2c_off(const char *hid, u32 uid) { (void)hid; (void)uid; return 0; }
int plat_i2c_window(u32 base, u32 len, int power) { (void)power; (void)base; (void)len; return 1; }
#endif

#ifdef WIN9X
void __cdecl thk_poll_appy(u32 ref) { vxd_poll_appy(ref); }
void __cdecl thk_batch_appy(u32 ref) { vxd_batch_appy(ref); }
void __cdecl thk_restore_appy(u32 ref) { vxd_restore_appy(ref); }
#endif

static void fire_timer(void)
{
    mock_context = 1;
#ifdef WIN9X
    vxd_timer(vmm_cur_vm(), &fakecrs);
#else
    call_vm_callback(win31_timeout.entry, vmm_cur_vm(),
                     mock_other_vm ? &dos_crs : &fakecrs, win31_timeout.ref);
#endif
    mock_context = 0;
}

static int fails, checks;

static void check(int ok, const char *what)
{
    checks++;
    if (ok) return;
    printf("FAIL: %s\n", what);
    fails++;
}

#ifdef WIN9X
static void fire_batch_timeout(void)
{
    mock_context = 1;
    vxd_pnpbatch(vmm_cur_vm(), &fakecrs);
    mock_context = 0;
}

static void dispatch_batch(void)
{
    if (batch_priority) {
        batch_priority = 0;
        mock_context = 2;
        vxd_dispatch_batch();
    }
    if (batch_appy) {
        void (__cdecl *fn)(u32) = batch_appy;
        batch_appy = NULL;
        mock_context = 3;
        fn(0);
    }
    mock_context = 0;
}

static void fire_batch(void)
{
    fire_batch_timeout();
    dispatch_batch();
}

static void dispatch_poll_priority(void)
{
    if (!poll_priority) return;
    poll_priority = 0;
    poll_reservations--;
    mock_context = 2;
    vxd_dispatch_poll(poll_priority_ref);
    mock_context = 0;
    boost_ledger -= 0x1000;
}

static void dispatch_events(void)
{
    dispatch_poll_priority();
    if (poll_appy && !appy_closed) {
        void (__cdecl *fn)(u32) = poll_appy;
        poll_appy = NULL;
        poll_reservations--;
        mock_context = 4;
        fn(poll_appy_ref);
        mock_context = 0;
    }
}

static struct wincb cb_storage;

static void reset_mocks(void)
{
    fakevm.high = 0;
    fakevm.client = (u32)&fakecrs;
    memset(&fakecrs, 0, sizeof(fakecrs));
    mock_systime = 0;
    mock_rdtsc = 0;
    mock_version = 0x400;
    mock_init_state = 0;
    mock_winsys = 0;
    mock_winusb = 0;
    mock_winmouse = 0;
    mock_heap_fail = 0;
    mock_page_fail = 0;
    n_priority_event = 0;
    n_set_timeout = 0;
    mock_config_dir[0] = 0;
    mock_sysini[0] = 0;
    n_sysini = 0;
}

/* A control message can arrive with cb still pointing into the previous session. */
static void test_control_before_bss_clear(void)
{
    cb = (struct wincb *)1;
    check(vxd_control(0x07, 0, 0, 0, 0) == 0, "early VM message ignores stale cb");
    check(vxd_control(0x03, 0, 0, 0, 0) == 0, "early non-VM message ignores stale cb");
    cb = NULL;
}

/* each WINUSB indicator alone turns the pointer, I2C and SMBus parts off */
static void test_coexistence(void)
{
    cb = &cb_storage;
    memset(&cb_storage, 0, sizeof(cb_storage));
    mock_winsys = 1;
    vxd_coexist_check();
    check((cb->opts & OPT_NOI2C) != 0, "WINUSB.SYS: OPT_NOI2C set");
    check((cb->opts2 & OPT2_NOPS2) != 0, "WINUSB.SYS: OPT2_NOPS2 set");
    check((cb->opts2 & OPT2_NOTP) != 0, "WINUSB.SYS: OPT2_NOTP set");
    check((cb->opts2 & OPT2_NOSMB) != 0, "WINUSB.SYS: OPT2_NOSMB set");
    mock_winsys = 0;

    memset(&cb_storage, 0, sizeof(cb_storage));
    mock_winusb = 1;
    vxd_coexist_check();
    check((cb->opts & OPT_NOI2C) != 0, "WINUSB VxD: OPT_NOI2C set");
    check((cb->opts2 & OPT2_NOPS2) != 0, "WINUSB VxD: OPT2_NOPS2 set");
    check((cb->opts2 & OPT2_NOTP) != 0, "WINUSB VxD: OPT2_NOTP set");
    check((cb->opts2 & OPT2_NOSMB) != 0, "WINUSB VxD: OPT2_NOSMB set");
    mock_winusb = 0;

    memset(&cb_storage, 0, sizeof(cb_storage));
    mock_winmouse = 1;
    vxd_coexist_check();
    check((cb->opts & OPT_NOI2C) != 0, "WINMOUSE.DRV: OPT_NOI2C set");
    check((cb->opts2 & OPT2_NOPS2) != 0, "WINMOUSE.DRV: OPT2_NOPS2 set");
    check((cb->opts2 & OPT2_NOTP) != 0, "WINMOUSE.DRV: OPT2_NOTP set");
    check((cb->opts2 & OPT2_NOSMB) != 0, "WINMOUSE.DRV: OPT2_NOSMB set");
    mock_winmouse = 0;

    memset(&cb_storage, 0, sizeof(cb_storage));
    vxd_coexist_check();
    check((cb->opts & OPT_NOI2C) == 0, "none: OPT_NOI2C stays clear");
    check((cb->opts2 & (OPT2_NOPS2 | OPT2_NOTP | OPT2_NOSMB)) == 0, "none: opts2 stays clear");
}

/* A late dynamic load reads WINMOUSE.DRV selection from SYSTEM.INI. */
static void test_coexistence_late(void)
{
    cb = &cb_storage;
    memset(&cb_storage, 0, sizeof(cb_storage));
    mock_init_state = 0x30000000UL;              /* VxD init completed: profile services gone */
    mock_system_root = "C:\\WINDOWS";
    strcpy(mock_sysini, "[boot]\r\nmouse.drv=winmouse.drv\r\n[386Enh]\r\n");
    n_sysini = (int)strlen(mock_sysini);
    coexist_check(&fakecrs, 1);
    check((cb->opts & OPT_NOI2C) != 0, "late load: WINMOUSE.DRV in SYSTEM.INI sets OPT_NOI2C");
    check((cb->opts2 & OPT2_NOPS2) != 0, "late load: WINMOUSE.DRV sets OPT2_NOPS2");
    check((cb->opts2 & OPT2_NOTP) != 0, "late load: WINMOUSE.DRV sets OPT2_NOTP");
    check((cb->opts2 & OPT2_NOSMB) != 0, "late load: WINMOUSE.DRV sets OPT2_NOSMB");
    check(!strncmp(mock_open_path, "C:\\WINDOWS\\SYSTEM.INI", sizeof("C:\\WINDOWS\\SYSTEM.INI")), "late load: uses SystemRoot");
    mock_system_root = NULL;
    mock_open_path[0] = 0;
    check(mouse_is_winmouse() == -1 && !mock_open_path[0], "late load without SystemRoot skips file I/O");
    memset(cb, 0, sizeof(*cb));
    cb->magic = WIN_MAGIC;
    n_core_init = 0;
    winmouse_checked = 0;
    check(device_init(VMH, &fakecrs) == 1 && !n_core_init && !poll_timer,
          "late device init: an unknown WINMOUSE state keeps hardware stopped");
    check(vxd_coexist_check() == -1 && vxd_core_start_pnp() == -1 && !n_core_init && !poll_timer,
          "late load: unknown mouse driver defers core startup");
    mock_winusb = 1;
    check(vxd_coexist_check() == -1 && vxd_core_start_pnp() == -1 && !n_core_init && !poll_timer,
          "late load: known WINUSB VxD does not bypass an unknown mouse driver");
    mock_winusb = 0;
    memset(cb, 0, sizeof(*cb));
    cb->magic = WIN_MAGIC;
    mock_system_root = "C:\\WINDOWS";
    strcpy(mock_sysini, "[boot]\r\nmouse.drv=other.drv");
    n_sysini = strlen(mock_sysini);
    mock_sysini_zero_at = 0;
    check(coexist_check(&fakecrs, 1) == -1 && vxd_core_start_pnp_appy() == -1 &&
          !n_core_init && !core_up && !poll_timer,
          "late load: zero read defers hardware");
    mock_sysini_zero_at = (u32)-1;
    check(vxd_core_start_pnp_appy() == 0 && n_core_init == 1 && !(cb->opts & OPT_NOI2C),
          "late load: core starts when the check can be completed");
    vxd_control(0x06, VMH, 0, 0, 0);
    pnp_init();                  /* the following cases use a fresh mock image */
    strcpy(mock_sysini, "[boot]\r\nmouse.drv=winmouse.drv\r\n");
    n_sysini = strlen(mock_sysini);

    mock_system_root = NULL;

    mock_init_state = 0;
    strcpy(mock_config_dir, "D:\\WIN\\");
    mock_exec_dir = "D:\\WIN\\SYSTEM\\";
    vxd_coexist_check();
    mock_init_state = 0x30000000UL;
    mock_config_dir[0] = 0;
    mock_exec_dir = NULL;
    check(mouse_is_winmouse(), "late load: cached config directory finds WINMOUSE.DRV");
    check(!strncmp(mock_open_path, "D:\\WIN\\SYSTEM.INI", sizeof("D:\\WIN\\SYSTEM.INI")), "late load: uses cached config directory");
    check(vxd_ps2_reg_path(mock_open_path, sizeof(mock_open_path)) &&
          !strncmp(mock_open_path, "D:\\WIN\\SYSTEM\\PLATPS.REG", sizeof("D:\\WIN\\SYSTEM\\PLATPS.REG")), "regfile: uses cached exec directory");
    exec_dir[0] = 0;
    mock_init_state = 0;
    mock_exec_dir = "D:\\WIN\\SYSTEM";
    check(vxd_ps2_reg_path(mock_open_path, sizeof(mock_open_path)) &&
          !strcmp(mock_open_path, "D:\\WIN\\SYSTEM\\PLATPS.REG"), "regfile: adds missing cached separator");
    check(!vxd_ps2_reg_path(mock_open_path, 4), "regfile: refuses a truncated path");
    mock_exec_dir = NULL;
    mock_init_state = 0x30000000UL;
    mock_bad_open_path = "D:\\WIN\\SYSTEM.INI";
    mock_system_root = "C:\\WINDOWS";
    check(mouse_is_winmouse() && !strcmp(mock_open_path, "C:\\WINDOWS\\SYSTEM.INI"),
          "late load: failed cached open falls back to SystemRoot");
    mock_system_root = "";
    check(mouse_is_winmouse() < 0, "late load: empty SystemRoot is unavailable");
    mock_system_root = NULL;
    mock_bad_open_path = NULL;
    check(n_late_icode == 0, "late load: never calls init-only path services");
    mock_init_state = 0;
    n_sysini = 0;
}

static void test_ifs_r0io(void)
{
    char bytes[3];
    struct ifs_r0_regs regs;
    u32 h, err, result;
    h = ifs_r0io(0xD500, 0x22, 0, 0x12, "PLATPS.TMP", NULL, &err, NULL);
    result = ifs_r0io(0xD603, h, 3, 0, "ABC", NULL, &err, &regs);
    check(!err && result == 3 && regs.eax == 0xD603 && regs.ecx == 3,
          "IFSMgr: D603 succeeds with the byte count in ECX");
    result = ifs_r0io(0xD602, h, 3, 0, bytes, NULL, &err, &regs);
    check(!err && result == 3 && regs.eax == 0xD602 && regs.ecx == 3 && !strncmp(bytes, "ABC", 3),
          "IFSMgr: D602 succeeds with the byte count in ECX");
    mock_write_fail = 1;
    result = ifs_r0io(0xD601, h, 3, 0, "ABC", NULL, &err, &regs);
    check(err == 1 && result == 5 && regs.eax == 5 && regs.ecx == 3,
          "IFSMgr: a failed write returns the EAX error even when ECX is nonzero");
    mock_write_fail = 0;
    ifs_r0io(0xD700, h, 0, 0, NULL, NULL, &err, NULL);
    mock_regtemp[0] = 0;
}

static void test_sysini_parser(void)
{
    mock_init_state = 0x30000000UL;
    strcpy(mock_sysini, "[boot]\r\n \tmouse.drv \t= \tWinMouse.Drv \t");
    n_sysini = (int)strlen(mock_sysini);
    mock_system_root = "C:\\WINDOWS";
    check(mouse_is_winmouse() == 1 && mouse_driver_is("platmou.drv") == 0,
          "SYSTEM.INI: a complete read finishes the last line and keeps match and nonmatch");
    mock_sysini_zero_at = 0;
    check(mouse_is_winmouse() == -1, "SYSTEM.INI: zero read before the reported size is unknown");
    mock_sysini_zero_at = (u32)-1;

    /* The section name and the key cross separate read boundaries. */
    memset(mock_sysini, 'x', 4605);
    strcpy(mock_sysini + 4605, "\n[boot]\r\n;");
    memset(mock_sysini + 4615, 'x', 498);
    strcpy(mock_sysini + 5113, "\r\nmouse.drv=winmouse.drv\r\n");
    n_sysini = (int)strlen(mock_sysini);
    check(mouse_is_winmouse() == 1, "SYSTEM.INI: finds late boot section and split mouse.drv line");
    memset(mock_sysini, 'x', 512);
    strcpy(mock_sysini + 512, "\n[boot]\nmouse.drv=winmouse.drv\n");
    n_sysini = (int)strlen(mock_sysini);
    mock_overread_count = 1;
    check(mouse_is_winmouse() == -1, "SYSTEM.INI: oversized count is unknown");
    mock_overread_count = 0;
    strcpy(mock_sysini, "[boot]\nmouse.drv=winmouse.drv");
    n_sysini = (int)strlen(mock_sysini);
    memset(mock_sysini + n_sysini, ' ', 4600);
    strcpy(mock_sysini + n_sysini + 4600, "\nmouse.drv=other.drv\n");
    n_sysini = (int)strlen(mock_sysini);
    check(mouse_is_winmouse() == 1, "SYSTEM.INI: trailing blanks preserve the first assignment");
    check(mouse_driver_is("other.drv") == 0, "SYSTEM.INI: a later duplicate cannot replace it");

    strcpy(mock_sysini, "[boot]\nmouse.drv=");
    n_sysini = (int)strlen(mock_sysini);
    memset(mock_sysini + n_sysini, 'x', 4600);
    strcpy(mock_sysini + n_sysini + 4600, "\nmouse.drv=platmou.drv\n");
    n_sysini = (int)strlen(mock_sysini);
    check(mouse_is_winmouse() < 0, "SYSTEM.INI: an unrepresentable first value is unknown");

    strcpy(mock_sysini, "[boot]\r\nmouse.drv=winmouse.drv\r\n");
    memset(mock_sysini + strlen(mock_sysini), 'x', 512);
    n_sysini = 540;
    mock_read_fail_at = 512;
    n_file_reads = 0;
    check(mouse_is_winmouse() == 1 && n_file_reads == 1, "SYSTEM.INI: stops reading after a match");
    mock_close_fail = 1;
    check(mouse_is_winmouse() == 1, "SYSTEM.INI: close failure preserves a known result");
    mock_read_fail_at = 0;
    check(mouse_is_winmouse() < 0, "SYSTEM.INI: read failure before answer is unknown");
    mock_read_fail_at = (u32)-1;

    strcpy(mock_sysini, "[boot]\n");
    n_sysini = (int)strlen(mock_sysini);
    check(mouse_is_winmouse() < 0, "SYSTEM.INI: close failure without an answer is unknown");
    mock_close_fail = 0;
    mock_open_fail = 1;
    check(mouse_is_winmouse() < 0, "SYSTEM.INI: open failure is unknown");
    mock_open_fail = 0;
    strcpy(mock_sysini, "[boot]\nmouse.drv=other.drv\nmouse.drv=platmou.drv\n");
    n_sysini = (int)strlen(mock_sysini);
    check(mouse_is_winmouse() == 0, "SYSTEM.INI: first mouse.drv determines a nonmatch");

    strcpy(mock_sysini, "[boot]\n;");
    n_sysini = (int)strlen(mock_sysini);
    memset(mock_sysini + n_sysini, 'x', 512);
    strcpy(mock_sysini + n_sysini + 512, "\n[other]\nmouse.drv=platmou.drv");
    n_sysini = (int)strlen(mock_sysini);
    n_file_reads = n_sysini_outside_reads = 0;
    /* Let the first read at EOF report success, but bound a broken loop. */
    mock_read_fail_at = (u32)n_sysini + 512;
    check(mouse_is_winmouse() == 0, "SYSTEM.INI: no mouse.drv in [boot] returns a nonmatch");
    check(n_file_reads == 2 && !n_sysini_outside_reads,
          "SYSTEM.INI: reads stay within the file including the last chunk");
    mock_read_fail_at = (u32)-1;
    mock_system_root = NULL;
    mock_init_state = 0;
    n_sysini = 0;
}

/* a failed control-block allocation stops the start before the coexistence check */
static void test_cb_alloc_failure(void)
{
    cb = NULL;
    mock_heap_fail = 1;
    mock_winusb = 1;
    check(vxd_core_start_pnp() == -1, "cb alloc failure: core start fails");
    mock_heap_fail = 0;
    mock_winusb = 0;
}

/* a failed ps2_start releases the IRQ 12 handle and the INT 15h hook */
/* A core start failure must leave polling down and allow a retry. */
static void test_core_start_failure(void)
{
    mock_page_fail = 1;
    check(vxd_core_start_pnp() == -1, "core failure: DMA allocation blocks start");
    check(!vxd_core_up(), "core failure: the core is not up");
    mock_page_fail = 0;
    check(vxd_core_start_pnp() == 0, "core failure: subsequent start works");
    vxd_control(0x06, VMH, 0, 0, 0);
}


/* the unload refuses while an event or the timer is outstanding, allows when clean */
/* The host links the C sources once. Reopen the state a new VxD image owns. */
static void reopen_test_image(void)
{
    poll_closed = 0;
    i2cif_image_ready();
}

static void test_unload(void)
{
    u32 r;
    cb = &cb_storage;
    memset(&cb_storage, 0, sizeof(cb_storage));
    cb_storage.magic = WIN_MAGIC;
    r = vxd_control(0x1C, VMH, 0, 0, 0);
    check(r == 0, "unload allowed when nothing is held");
    reopen_test_image();
    pnp_init();

    n_priority_event = 0;
    plat_kick();
    check(n_priority_event == 1, "unload: a poll event is scheduled");
    r = vxd_control(0x1C, VMH, 0, 0, 0);
    check(r == 1, "unload refused with a queued poll event");
    dispatch_events();    /* drain */

    pnp_init();                  /* simulate a new image after the successful unload */
    vxd_core_start_pnp();
    r = vxd_control(0x1C, VMH, 0, 0, 0);
    check(r == 1, "unload refused while the poll timer runs");
    vxd_control(0x06, VMH, 0, 0, 0);
    reopen_test_image();
}

/* Re-entering startup must reuse the running poll loop. */
static void test_repeated_start(void)
{
    pnp_init();
    n_set_timeout = 0;
    check(vxd_core_start_pnp() == 0, "repeat start: first core start succeeds");
    check(vxd_core_up(), "repeat start: core is up");
    check(n_set_timeout == 1, "repeat start: one poll timer armed");
    check(vxd_core_start_pnp() == 0, "repeat start: second core start succeeds");
    check(n_set_timeout == 1, "repeat start: no second poll timer");
    vxd_control(0x06, VMH, 0, 0, 0);
    reopen_test_image();
}

static void test_poll_timeout_failure(void)
{
    struct pnode *pci;
    int polls;

    pnp_init();
    mock_timeout_fail = 1;
    check(vxd_core_start_pnp() == -1, "timeout: first start fails");
    check(!vxd_core_up() && !poll_timer, "timeout: start leaves no poll loop");
    mock_timeout_fail = 0;
    check(vxd_core_start_pnp() == 0 && vxd_core_up(), "timeout: next start retries");

    polls = n_core_poll;
    n_core_shutdown = 0;
    mock_timeout_fail = 1;
    fire_timer();
    check(!poll_timer && !vxd_core_up(), "timeout: failed rearm marks poll loop down");
    mock_timeout_fail = 0;
    dispatch_events();
    check(vxd_core_up() && n_core_poll == polls + 1 && !n_core_shutdown,
          "timeout: event recovers polling without shutting down the core");

    pci = pnp_node_alloc();
    pci->dn = 0x3333;
    pci->kind = PK_PCI;
    pci->bdf = 0xA8;
    pci->started = 2;
    pnp_active = 1;
    mock_i2c = pci_result[0] = 1;
    mock_pci_window[0] = pci->window = 0xF1201000UL;
    mock_pci_bar[0] = 0xF1201000UL;
    strcpy(pci->id, "PCI\\VEN_8086&DEV_1234");
    mock_timeout_fail = mock_priority_fail = 1;
    fire_timer();
    check(poll_deferred && !ev_pending && !poll_timer,
          "timeout: failed timer and event allocations leave no phantom callback");
    check(vxd_control(0x1C, VMH, 0, 0, 0) == 1 && pci->started == 2 && started,
          "timeout: idle live PCI owner vetoes unload with both allocations lost");
    fakecrs.eax = 2;
    fakecrs.ecx = 0x87654321;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 0xFFFF && poll_deferred && fakecrs.ecx == 0x87654321,
          "timeout: V86 poll reports a priority allocation failure and preserves ECX");
    mock_priority_fail = 0;
    vxd_retry_poll();
    dispatch_events();
    check(!started && n_core_shutdown == 1 && pci->started == 1,
          "timeout: sustained failure retires the core and queues PCI recovery");
    fakecrs.eax = 0;
    vxd_pmapi(VMH, &fakecrs);
    check(!fakecrs.ebx, "timeout: version call reports polling stopped");
    mock_timeout_fail = 0;
    n_set_timeout = n_core_resume = pci_starts[0] = 0;
    check(vxd_core_start_pnp_appy() == 0 && vxd_core_up(), "timeout: core starts again");
    check(n_set_timeout == 1 && n_core_resume == 1, "timeout: recovery resumes the core and arms one timer");
    ms_base += 500;
    plat_kick();
    dispatch_events();
    check(pci_starts[0] == 1 && pci->started == 2, "timeout: polling resumes enabled PCI controllers");
    mock_i2c = pci_result[0] = 0;
    vxd_control(0x06, VMH, 0, 0, 0);
    reopen_test_image();
    pnp_init();

    cb = NULL;
    check(vxd_core_start_pnp() == 0 && owned_cb && dma_pool, "timeout: standalone core starts without devnodes");
    mock_timeout_fail = 1;
    fire_timer();
    dispatch_events();
    mock_timeout_fail = 0;
    n_core_shutdown = n_page_free = n_heap_free = 0;
    check(poll_suspended && vxd_control(0x1C, VMH, 0, 0, 0) == 0 &&
          !poll_suspended && !n_core_shutdown, "unload: suspended hardware was already shut down");
    check(n_page_free == 1 && n_heap_free == 1 && !dma_pool && !owned_cb,
          "unload: frees the DMA pool and standalone control block");
    reopen_test_image();
    pnp_init();
    check(vxd_core_start_pnp() == 0 && vxd_core_up(), "timeout: startup recovers a standalone 9x core");
    vxd_control(0x06, VMH, 0, 0, 0);
    reopen_test_image();
}

static void test_batch_timeout_failure(void)
{
    struct pnode *p, *q;

    pnp_init();
    pnp_active = 1;
    p = pnp_node_alloc();
    p->kind = PK_PCI;
    strcpy(p->id, "PCI\\VEN_8086&DEV_1234");
    p->dn = 0x5555;
    q = pnp_node_alloc();
    q->kind = PK_PCI;
    strcpy(q->id, "PCI\\VEN_8086&DEV_1234");
    q->dn = 0x5556;
    q->bdf = 1;
    mock_timeout_fail = 1;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, p->dn, 0, 0) == CR_FAILURE &&
          !p->started && !batch_timer, "PCI batch: timeout failure rejects first start");
    mock_timeout_fail = 0;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, p->dn, 0, 0) == CR_SUCCESS && batch_timer,
          "PCI batch: next start schedules a batch");
    mock_timeout_fail = 1;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, q->dn, 0, 0) == CR_SUCCESS && batch_timer,
          "PCI batch: failed replacement leaves existing timeout armed");
    mock_timeout_fail = 0;
    core_up = started = poll_timer = 0;
    n_pci_started = 0;
    mock_poll_fail = 1;
    n_private_problem = 0;
    fire_batch();
    check(!batch_timer && !p->started && !q->started && !n_pci_started && n_private_problem == 2,
          "PCI batch: poll allocation failure reports rejected starts without retrying forever");
    mock_poll_fail = 0;
    mock_page_fail = 1;
    vxd_cmconfig(DDK_CONFIG_START, 0, p->dn, 0, 0);
    fire_batch();
    check(!batch_timer && !p->started && n_private_problem == 3,
          "PCI batch: DMA allocation failure reports the rejected start");
    mock_page_fail = 0;
    vxd_cmconfig(DDK_CONFIG_START, 0, p->dn, 0, 0);
    vxd_cmconfig(DDK_CONFIG_START, 0, q->dn, 0, 0);
    mock_pci_reject = 1;
    fire_batch();
    mock_pci_reject = 0;
    check(!p->started && !q->started && n_private_problem == 5,
          "PCI batch: core rejection clears accepted starts and reports both failures");
    vxd_cmconfig(DDK_CONFIG_START, 0, p->dn, 0, 0);
    vxd_cmconfig(DDK_CONFIG_START, 0, q->dn, 0, 0);
    fire_batch();
    check(n_pci_started == 2 && p->started == 2 && q->started == 2 && !batch_timer,
          "PCI batch: new starts can succeed after the failures");
    mock_timeout_fail = 1;
    check(vxd_cmconfig(DDK_CONFIG_APM, DDK95_RESUME_SUSPEND, p->dn, 0, 0) == CR_FAILURE &&
          !p->started && !batch_timer, "PCI batch: resume reports failed scheduling");
    mock_timeout_fail = 0;
    core_up = started = poll_timer = 0;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, p->dn, 0, 0) == CR_SUCCESS, "PCI batch: queues start again");
    mock_other_vm = mock_priority_fail = 1;
    fire_batch_timeout();
    check(batch_timer && !batch_vm_event && p->started == 1, "PCI batch: priority failure falls back to timer");
    mock_timeout_fail = 1;
    n_private_problem = 0;
    fire_batch_timeout();
    check(!batch_timer && !batch_vm_event && p->started == 1 && !n_private_problem && restart_pci,
          "PCI batch: an exhausted timeout leaves a retry without calling CONFIGMG");
    mock_other_vm = mock_priority_fail = mock_timeout_fail = 0;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, p->dn, 0, 0) == CR_SUCCESS, "PCI batch: another start is accepted");
    vxd_cmconfig(DDK_CONFIG_STOP, 0, p->dn, 0, 0);
    n_pci_started = 0;
    fire_batch();
    check(!p->started && !n_pci_started, "PCI batch: stopping a pending node prevents startup");
    pnp_init();
}

/* A controller whose 64-bit BAR stands above 4 GB gets a problem and no retry. */
static void test_i2c_above_4g(void)
{
    struct pnode *p[2];
    int i;
    pnp_init();
    pnp_active = mock_i2c = 1;
    memset(pci_starts, 0, sizeof(pci_starts));
    core_up = started = poll_timer = 1;
    for (i = 0; i < 2; i++) {
        p[i] = pnp_node_alloc();
        p[i]->dn = 0x7300 + i;
        p[i]->kind = PK_PCI;
        strcpy(p[i]->id, "PCI\\VEN_8086&DEV_1234");
        p[i]->bdf = 0xA8 + i;
        mock_pci_bar[i] = 0xF1201004UL + i * 0x2000UL;
        pci_result[i] = 1;
    }
    mock_pci_bar_hi[0] = 0x40;
    mock_pci_window[0] = 0;
    mock_pci_window[1] = 0xF1203000UL;
    n_private_problem = 0;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, p[0]->dn, 0, 0) == CR_FAILURE && !p[0]->started && !p[0]->retry_pci,
          "I2C: a start with the registers above 4 GB fails");
    vxd_cmconfig(DDK_CONFIG_START, 0, p[1]->dn, 0, 0);
    fire_batch();
    check(!pci_starts[0] && !p[0]->started && !n_private_problem, "I2C: and nothing is tried");
    check(p[1]->started == 2 && pci_starts[1] == 1 && !restart_pci,
          "I2C: the other controller starts and nothing is left to retry");
    for (i = 0; i < 4; i++) {
        ms_base += 500;
        pnp_tick();
    }
    check(!n_private_problem && !pci_starts[0], "I2C: a controller above 4 GB is not tried again");
    mock_pci_window[0] = 0xF1201000UL;      /* an entry that lost its upper half */
    check(vxd_cmconfig(DDK_CONFIG_START, 0, p[0]->dn, 0, 0) == CR_FAILURE, "I2C: its start fails alike");
    mock_pci_bar_hi[0] = 0;                 /* moved up only after the start was taken */
    vxd_cmconfig(DDK_CONFIG_START, 0, p[0]->dn, 0, 0);
    mock_pci_bar_hi[0] = 0x40;
    fire_batch();
    check(n_private_problem == 1 && !pci_starts[0], "I2C: the low half of an allocation does not hide the upper");
    mock_pci_bar_hi[0] = 0;                 /* moved below, as WIN4G.VXD does */
    vxd_cmconfig(DDK_CONFIG_START, 0, p[0]->dn, 0, 0);
    fire_batch();
    check(n_private_problem == 1 && p[0]->started == 2 && pci_starts[0] == 1,
          "I2C: a controller moved below 4 GB starts");
    mock_pci_bar_hi[0] = 0x40;              /* moved up while it is open, without a stop */
    i = pci_sw_stops[0];
    check(vxd_cmconfig(DDK_CONFIG_START, 0, p[0]->dn, 0, 0) == CR_FAILURE && pci_sw_stops[0] == i + 1 && !p[0]->started,
          "I2C: a failed start closes the controller an earlier start opened");
    mock_pci_bar_hi[0] = 0;
    vxd_cmconfig(DDK_CONFIG_START, 0, p[0]->dn, 0, 0);
    fire_batch();
    pci_starts[0] = 1;
    vxd_cmconfig(DDK_CONFIG_STOP, 0, p[0]->dn, 0, 0);
    vxd_cmconfig(DDK_CONFIG_START, 0, p[0]->dn, 0, 0);
    mock_move_hi = 0x40;
    fire_batch();
    check(pci_starts[0] == 1 && p[0]->started == 1 && restart_pci,
          "I2C: a BAR that moves during the allocation query is read again");
    mock_pci_window[0] = 0;
    ms_base += 500;
    pnp_tick();
    check(pci_starts[0] == 1 && !p[0]->started && n_private_problem == 2,
          "I2C: and above 4 GB it gives the devnode its problem");
    mock_pci_bar_hi[0] = 0;
    mock_i2c = 0;
    memset(mock_pci_bar, 0, sizeof(mock_pci_bar));
    memset(mock_pci_window, 0, sizeof(mock_pci_window));
    memset(pci_result, 0, sizeof(pci_result));
    pnp_init();
}

static void test_large_batch(void)
{
    int i;
    pnp_init();
    pnp_active = 1;
    n_pci_started = 0;
    for (i = 0; i < 33; i++) {
        struct pnode *p = pnp_node_alloc();
        p->dn = 0x6000 + i;
        p->kind = PK_PCI;
        strcpy(p->id, "PCI\\VEN_8086&DEV_1234");
        p->bdf = i;
        p->started = 1;
    }
    fire_batch();
    check(n_pci_started == 32 && restart_pci && pnp_nodes[32].started == 1,
          "PCI batch: the first pass leaves the 33rd controller pending");
    ms_base += 500;
    pnp_tick();
    check(n_pci_started == 33 && !restart_pci && pnp_nodes[32].started == 2,
          "PCI batch: polling drains the rest of a full batch");

    pnp_nodes[0].started = pnp_nodes[1].started = 1;
    n_private_problem = 0;
    mock_drop_problem_node = pnp_nodes[1].dn;
    mock_pci_reject = 1;
    fire_batch();
    mock_pci_reject = 0;
    check(n_private_problem == 1 && !pnp_nodes[1].dn && !n_hw_under_crit,
          "PCI batch: CM reentry can remove a node before its notification");
    pnp_init();
}

static void test_i2c_owners(void)
{
    static const char *const amd[] = { "ACPI\\AMD0010\\0", "ACPI\\AMDI0010\\0", "ACPI\\AMDI0510\\0" };
    struct pnode *p[3], *replacement;
    int i, polls, shutdowns;
    pnp_init();
    pnp_active = mock_i2c = 1;
    memset(pci_starts, 0, sizeof(pci_starts));
    memset(pci_hw_stops, 0, sizeof(pci_hw_stops));
    memset(pci_sw_stops, 0, sizeof(pci_sw_stops));
    memset(pci_live, 0, sizeof(pci_live));
    core_up = started = poll_timer = 1;
    poll_suspended = poll_transition = poll_deferred = 0;
    for (i = 0; i < 3; i++) {
        p[i] = pnp_node_alloc();
        p[i]->dn = 0x7200 + i;
        p[i]->kind = PK_PCI;
        strcpy(p[i]->id, "PCI\\VEN_8086&DEV_1234");
        p[i]->bdf = 0xA8 + i;
        mock_pci_window[i] = mock_pci_bar[i] = 0xF1201000U + i * 0x2000U;
        pci_result[i] = 1 - i;
        check(vxd_cmconfig(DDK_CONFIG_START, 0, p[i]->dn, 0, 0) == CR_SUCCESS, "I2C: queues CONFIG_START");
    }
    i2c_busy = 1;
    polls = n_core_poll;
    fire_batch();
    plat_kick();
    dispatch_events();
    check(!pci_starts[0] && n_core_poll == polls && batch_timer, "I2C: busy defers batch and suppresses poll");
    i2c_busy = 0;
    mock_pci_refresh_fail = 1;
    fire_batch();
    mock_pci_refresh_fail = 0;
    check(!pci_starts[0] && p[0]->retry_pci, "I2C: failed PCI refresh leaves the owner retryable");
    mock_pci_device = 0x4321;
    fire_batch();
    mock_pci_device = 0;
    check(!pci_starts[0] && p[0]->retry_pci, "I2C: a different Intel function at the same BDF cannot start");
    for (i = 0; i < 3; i++) mock_pci_window[i] = mock_pci_bar[i] + 0x4000;
    fire_batch();
    for (i = 0; i < 3; i++) mock_pci_window[i] = mock_pci_bar[i];
    check(!pci_starts[0] && p[0]->retry_pci, "I2C: unallocated live BAR cannot start");
    fire_batch();
    check(p[0]->started == 2 && p[1]->started == 2 && p[2]->retry_pci && !p[2]->started &&
          restart_pci && !pci_starts[3], "I2C: results 1 and 0 start, -1 retries, unhanded stays off");
    vxd_cmconfig(DDK_CONFIG_STOP, 0, p[2]->dn, 0, 0);
    ms_base += 500;
    pnp_tick();
    check(!p[2]->retry_pci && pci_starts[2] == 1 && !pci_hw_stops[2], "I2C: STOP cancels the failed start");
    vxd_cmconfig(DDK_CONFIG_START, 0, p[2]->dn, 0, 0);
    fire_batch();
    pci_result[2] = 1;
    ms_base += 500;
    pnp_tick();
    check(p[2]->started == 2 && !p[2]->retry_pci && pci_starts[2] == 3, "I2C: next batch retries a failed function");

    vxd_cmconfig(DDK_CONFIG_APM, DDK95_RESUME_SUSPEND, p[0]->dn, 0, 0);
    check(pci_sw_stops[0] == 1 && !pci_hw_stops[0] && p[0]->started == 1, "I2C: APM retires the old window in software before restart");
    fire_batch();
    mock_pci_bar[0] += 0x4000;
    mock_timeout_fail = 1;
    check(vxd_cmconfig(DDK_CONFIG_APM, DDK95_RESUME_CRITICAL, p[0]->dn, 0, 0) == CR_FAILURE &&
          !pci_hw_stops[0] && pci_sw_stops[0] == 2 && p[0]->retry_pci && (ev_pending & EV_POLL),
          "I2C: a lost APM batch timeout kicks polling for the software-retired owner");
    mock_timeout_fail = 0;
    mock_pci_window[0] = mock_pci_bar[0];
    vxd_cmconfig(DDK_CONFIG_STOP, 0, p[1]->dn, 0, 0);
    vxd_cmconfig(DDK_CONFIG_APM, DDK95_RESUME_SUSPEND, p[1]->dn, 0, 0);
    check(pci_hw_stops[1] == 1 && !p[1]->started && !p[1]->retry_pci, "I2C: APM leaves a stopped owner off");
    ms_base += 500;
    pnp_tick();
    check(p[0]->started == 2 && pci_starts[0] == 3, "I2C: polling runs the failed APM retry");

    mock_gone_pci = p[2]->dn;
    mock_pci_bar[0] += 0x4000;       /* firmware moved BAR before APM or CM updated */
    mock_timeout_fail = mock_priority_fail = 1;
    i2c_busy = 1;
    ev_pending = 0;
    shutdowns = n_core_shutdown;
    fire_timer();
    check(poll_deferred && started && !ev_pending && n_core_shutdown == shutdowns && !pci_sw_stops[2],
          "I2C: failure of both allocations cannot suspend inside an owner operation");
    mock_priority_fail = 0;
    fire_timer();
    dispatch_events();
    check(poll_deferred && n_core_shutdown == shutdowns && !pci_sw_stops[2],
          "I2C: the event also defers shutdown and sweep while busy");
    i2c_busy = 0;
    mock_other_vm = mock_priority_fail = 1;
    fakecrs.eax = 2;
    vxd_v86api(VMH, &fakecrs);
    check(poll_deferred && started && !ev_pending && n_core_shutdown == shutdowns && !pci_sw_stops[2],
          "I2C: a DOS-box poll cannot suspend or query PnP when scheduling fails");
    mock_priority_fail = 0;
    fakecrs.eax = 2;
    vxd_v86api(VMH, &fakecrs);
    check(ev_pending == EV_POLL && mock_event_vm == VMH && n_core_shutdown == shutdowns,
          "I2C: a DOS-box poll schedules recovery in the system VM");
    mock_other_vm = 0;
    dispatch_events();
    check(poll_suspended && p[0]->started == 1 && !p[2]->dn && pci_sw_stops[2] == 1 &&
          !pci_hw_stops[2] && !p[1]->started && !pci_starts[3],
          "I2C: suspend retires vanished owner before hardware shutdown");
    check(pci_sw_stops[0] == 3 && !pci_hw_stops[0] && !pci_live[0],
          "I2C: suspend retires a live devnode with a stale BAR without hardware access");
    polls = n_priority_event;
    vxd_retry_poll();
    check(!poll_deferred && n_priority_event == polls, "I2C: a suspended core has no deferred poll");
    mock_timeout_fail = 0;
    check(vxd_core_start_pnp() == 0, "I2C: poll timer recovers");
    ms_base += 500;
    pnp_tick();
    check(!p[0]->started && p[0]->retry_pci && !pci_live[0],
          "I2C: recovery waits for CM to allocate the moved BAR");
    mock_pci_window[0] = mock_pci_bar[0];
    ms_base += 500;
    pnp_tick();
    check(p[0]->started == 2 && p[0]->window == mock_pci_bar[0] && pci_starts[0] == 4 && pci_starts[1] == 1 && pci_starts[2] == 3 &&
          !pci_starts[3], "I2C: recovery restarts only the enabled, present devnode");
    vxd_cmconfig(DDK_CONFIG_START, 0, p[1]->dn, 0, 0);
    fire_batch();
    check(p[1]->started == 2 && pci_starts[1] == 2, "I2C: CONFIG_START reopens a stopped devnode");

    mock_gone_pci = p[0]->dn;
    mock_new_id = "PCI\\VEN_8086&DEV_1234\\BUS_00&DEV_15&FUNC_00";
    check(pnp_new_devnode(0x7210, 0) == CR_SUCCESS && pci_sw_stops[0] == 4,
          "I2C: replacement retires vanished owner at the same BDF");
    replacement = pnp_node_by_dn(0x7210);
    vxd_cmconfig(DDK_CONFIG_START, 0, 0x7210, 0, 0);
    fire_batch();
    check(replacement && replacement->started == 2 &&
          vxd_cmconfig(DDK_CONFIG_REMOVE, 0, mock_gone_pci, 0, 0) == CR_DEFAULT && pci_live[0],
          "I2C: late removal cannot stop the replacement");
    shutdowns = pci_hw_stops[0];
    vxd_cmconfig(DDK_CONFIG_PREREMOVE, 0, 0x7210, 0, 0);
    vxd_cmconfig(DDK_CONFIG_STOP, 0, 0x7210, 0, 0);
    check(pci_hw_stops[0] == shutdowns + 1 && !pci_live[0] && replacement->dn,
          "I2C: verified PREREMOVE stops hardware once even when STOP follows");
    vxd_cmconfig(DDK_CONFIG_START, 0, 0x7210, 0, 0);
    fire_batch();
    vxd_cmconfig(DDK_CONFIG_REMOVE, 0, 0x7210, 0, 0);
    check(pci_hw_stops[0] == shutdowns + 2 && !pci_live[0], "I2C: verified REMOVE stops live hardware");
    replacement = pnp_node_alloc();
    replacement->dn = 0x7211;
    replacement->kind = PK_PCI;
    strcpy(replacement->id, "PCI\\VEN_8086&DEV_1234");
    replacement->bdf = 0xA8;
    vxd_cmconfig(DDK_CONFIG_START, 0, replacement->dn, 0, 0);
    fire_batch();
    mock_pci_window[0] = 0;
    vxd_cmconfig(DDK_CONFIG_REMOVE, 0, replacement->dn, 0, 0);
    check(pci_hw_stops[0] == shutdowns + 2 && pci_sw_stops[0] == 5 && !pci_live[0],
          "I2C: REMOVE without verified resources retires in software");
    replacement = pnp_node_alloc();
    replacement->dn = 0x7212;
    replacement->kind = PK_PCI;
    strcpy(replacement->id, "PCI\\VEN_8086&DEV_1234");
    replacement->bdf = 0xA8;
    mock_pci_window[0] = mock_pci_bar[0];
    vxd_cmconfig(DDK_CONFIG_START, 0, replacement->dn, 0, 0);
    fire_batch();
    mock_pci_bar[0] += 0x4000;
    vxd_cmconfig(DDK_CONFIG_STOP, 0, replacement->dn, 0, 0);
    check(pci_hw_stops[0] == shutdowns + 2 && pci_sw_stops[0] == 6 &&
          !pci_live[0] && !replacement->window && !replacement->started,
          "I2C: STOP with a stale window retires in software");
    for (i = 0; i < 3; i++) {
        struct pnode *a;
        mock_new_id = amd[i];
        check(pnp_new_devnode(0x7220 + i, 0) == CR_SUCCESS, "I2C: accepts AMD ACPI ID");
        a = pnp_node_by_dn(0x7220 + i);
        check(a && a->kind == PK_ACPI_I2C &&
              vxd_cmconfig(DDK_CONFIG_START, 0, a->dn, 0, 0) == CR_SUCCESS &&
              vxd_cmconfig(DDK_CONFIG_STOP, 0, a->dn, 0, 0) == CR_SUCCESS &&
              !a->started && !batch_timer, "I2C: AMD devnode claims no controller");
    }
    mock_gone_pci = p[1]->dn;
    ms_base += 500;
    pnp_tick();
    check(!p[1]->dn && pci_sw_stops[1] == 1 && pci_hw_stops[1] == 1,
          "I2C: periodic sweep retires an invalid devnode without hardware I/O");
    mock_gone_pci = 0;
    mock_i2c = 0;
    mock_new_id = NULL;
    pnp_init();
}

static void test_poll_event_failure(void)
{
    n_core_poll = 0;
    started = core_up = poll_timer = 1;

    mock_priority_fail = 1;
    fire_timer();
    check(!ev_pending && poll_timer,
          "poll: failed event allocation leaves the timer available for retry");
    mock_priority_fail = 0;
    n_core_poll = 0;
    fire_timer();
    dispatch_events();
    check(n_core_poll == 1 && !ev_pending, "poll: next timer callback queues a real event");
    mock_init_state = 0;
}

static void ps2_test_new_mouse(const char *loader)
{
    memset(mock_mou_backup, 0, sizeof(mock_mou_backup));
    mock_old_options_saved = mock_old_desc_saved = 0;
    mock_had_options[0] = mock_adopt_pending[0] = 0;
    mock_adopt_pending_present = 0;
    mock_regfile[0] = mock_regprevious[0] = mock_regpre[0] = 0;
    mock_desc[0] = mock_options[0] = 0;
    mock_deleted_options = 0;
    memset(mock_extra, 0, sizeof(mock_extra));
    memset(mock_extra_old, 0, sizeof(mock_extra_old));
    strcpy(mock_mouse_loader, loader);
    mock_mouse_selection = "PLATMOU.DRV";
}

static void test_ps2_backup_read_count(void)
{
    static struct ps2_pre_values values;
    unsigned i;

    exec_dir[0] = 0;
    mock_system_root = "C:\\WINDOWS";
    ps2_test_new_mouse("PLAT.VXD");
    strcpy(mock_regpre, "REGEDIT4\r\n"
           "[" PS2_CLASS_KEY "Mouse\\0000]\r\n"
           "\"DevLoader\"=\"*vendor\"\r\n"
           "\"DriverDesc\"=\"Vendor mouse driver\"\r\n"
           "[" PS2_ENUM_KEY "ACPI\\PNP0F03]\r\n"
           "\"DeviceDesc\"=\"Vendor mouse\"\r\n");
    memset(&ps2_read_logs, 0, sizeof(ps2_read_logs));
    memset(n_ps2_pre_logs, 0, sizeof(n_ps2_pre_logs));
    n_ps2_read_return_logs = 0;
    mock_ps2_read_chunk = 32;
    for (i = 0; i < 6; i++)
        check(ps2_read_backup(1, "PRE", 0, &values) == 1 &&
              !strcmp(values.value[PS2_LOADER], "*vendor"),
              "backup read: the fixture is accepted over multiple short reads");
    mock_ps2_read_chunk = 0;
    check(!strcmp(mock_open_path, "C:\\WINDOWS\\SYSTEM\\PLATPS.PRE"),
          "backup read: opens PRE in the SystemRoot SYSTEM directory");
    check(n_ps2_read_return_logs == 8, "backup read: logs two read returns on each of four attempts");
    for (i = 0; i < ARRAY_SIZE(n_ps2_pre_logs); i++)
        check(n_ps2_pre_logs[i] == 4, ps2_pre_log_formats[i]);

    strcpy(values.value[PS2_LOADER], "untouched");
    mock_ps2_overread_count = 1;
    check(ps2_read_backup(1, "PRE", 0, &values) == -1 &&
          !mock_ps2_overread_count && !strcmp(values.value[PS2_LOADER], "untouched"),
          "backup read: a count above the first request skips parsing");

    /* After a partial read, an unchecked count can wrap back into the buffer. */
    mock_ps2_read_chunk = 32;
    mock_ps2_overread_count = 2;
    check(ps2_read_backup(1, "PRE", 0, &values) == -1 &&
          !mock_ps2_overread_count && !strcmp(values.value[PS2_LOADER], "untouched"),
          "backup read: a later oversized count skips parsing without wrapping");
    mock_ps2_short_read = 1;
    check(ps2_read_backup(1, "PRE", 0, &values) == -1 &&
          !strcmp(values.value[PS2_LOADER], "untouched"),
          "backup read: a short read followed by zero is retryable");
    check(!ps2_backup_have_disk(1) && !mock_mou_backup[0].kind[0],
          "backup read: a short PRE read leaves PlatBackup unset");
    mock_ps2_short_read = 0;
    mock_ps2_read_chunk = 0;
    check(ps2_backup_have_disk(1) == 1 && !strcmp(mock_mou_backup[0].kind, "real") &&
          !strcmp(mock_mou_backup[0].old[PS2_LOADER], "*vendor"),
          "backup read: a complete retry saves the real backup");
    check(!ps2_backup_path(mock_open_path, sizeof(mock_open_path), "R", "BAK") &&
          !ps2_backup_path(mock_open_path, sizeof(mock_open_path), "PLATPS.BAK", "TMP"),
          "regfile: suffix replacement rejects a short path and a wrong extension");
    mock_regpre[0] = 0;
}

extern unsigned have_disk_make_pre(const char *enum_path, const char *class_path,
                                   char *text, unsigned capacity);

static void check_have_disk_values(const struct ps2_pre_values *values)
{
    static const char *const expected[PS2_VALUE_COUNT] = {
        "*vmouse", "Standard PS/2 Port Mouse", "MSMOUSE.INF", "StdPS2",
        NULL, "Standard PS/2 Port Mouse", NULL, "PS2", NULL,
        "(Standard mouse types)", "Microsoft", " 4-23-1999", "*PNP0F0E"
    };
    unsigned i;
    char message[80];
    check(!values->missing && !values->skipped && !values->stand_in,
          "Have Disk: PRE contains real values without restore metadata");
    for (i = 0; i < PS2_VALUE_COUNT; i++) {
        int present = (values->present & (1U << i)) != 0;
        sprintf(message, "Have Disk: original %s", ps2_value_names[i]);
        check(expected[i] ? present && !strcmp(values->value[i], expected[i]) :
                           !present, message);
    }
}

static void test_ps2_have_disk(const char *enum_path, const char *class_path)
{
    static const char *const ids[] = { "Root\\*PNP0F0E\\0000", "ROOT\\*PNP0F0E\\0000" };
    static const char *const drivers[] = { "Mouse\\0000", "Mouse\\0001" };
    static struct ps2_pre_values values;
    char id[200], driver[64];
    unsigned i, j, len;
    int exact, fallback, result;

    mock_system_root = "C:\\WINDOWS";
    ps2_test_new_mouse("PLAT.VXD");
    len = have_disk_make_pre(enum_path, class_path, mock_regpre, sizeof(mock_regpre));
    printf("Have Disk: generated PRE %u bytes, limit %u\n", len, (unsigned)PS2_REG_MAX);
    check(len == 421, "Have Disk: writer publishes the 421-byte PRE fixture");
    if (!len || len >= PS2_REG_MAX - 1) return;
    mock_regpre[len] = 0;
    check(strlen(mock_regpre) == len, "Have Disk: generated PRE has no embedded NUL");
    mock_regpre_bytes = len;

    /* After Have Disk, the hardware Driver value may name a new class key. */
    for (i = 0; i < ARRAY_SIZE(ids); i++) {
        mock_new_id = ids[i];
        for (j = 0; j < ARRAY_SIZE(drivers); j++) {
            mock_mouse_driver_key = drivers[j];
            result = ps2_export_keys(1, id, sizeof(id), driver, sizeof(driver));
            check(result == 1 && !strcmp(id, ids[i]) && !strcmp(driver, drivers[j]),
                  "Have Disk: VxD gets the device ID and class key from CM");
            if (result != 1) continue;
            exact = ps2_parse(mock_regpre, driver, id, 0, &values);
            check(exact == (j == 0), "Have Disk: exact parse matches the original class key");
            if (exact) check_have_disk_values(&values);
            fallback = ps2_parse(mock_regpre, NULL, id, 0, &values);
            check(fallback, "Have Disk: NULL-driver parse matches on the device ID");
            if (fallback) check_have_disk_values(&values);
            result = ps2_read_backup(1, "PRE", 0, &values);
            printf("Have Disk: %s / %s: exact=%d fallback=%d read=%d\n",
                   id, driver, exact, fallback, result);
            check(result == 1, "Have Disk: VxD accepts the generated PRE");
            if (result == 1) check_have_disk_values(&values);
        }
    }
    /* The old loop read again at offset 421, took the mock's requested count
       for bytes read, and rejected the PRE at PS2_REG_MAX. */
    mock_mouse_driver_key = drivers[0];
    check(ps2_backup_have_disk(1) == 1 && !strcmp(mock_mou_backup[0].kind, "real") &&
          !strcmp(mock_mou_backup[0].old[0], "*vmouse") &&
          !strcmp(mock_mou_backup[0].old[2], "MSMOUSE.INF"),
          "Have Disk: Mouse\\0000 on ROOT\\*PNP0F0E\\0000 chooses the real backup");
    mock_mouse_driver_key = NULL;

    /* Append harmless blank lines so length is the only reason to reject it. */
    memset(mock_regpre + len, '\n', PS2_REG_MAX - len);
    mock_regpre_bytes = PS2_REG_MAX - 1;
    check(ps2_read_backup(1, "PRE", 0, &values) == 1,
          "Have Disk: PRE one byte below the size limit still parses");
    mock_regpre_bytes++;
    values.present = ~0U;
    check(ps2_read_backup(1, "PRE", 0, &values) == 0 && values.present == ~0U,
          "Have Disk: PRE at the size limit is rejected before parsing");

    /* The C-string prefix is the complete valid PRE, with bytes beyond its NUL. */
    mock_regpre[len] = 0;
    mock_regpre_bytes = len + 2;
    values.present = ~0U;
    check(ps2_read_backup(1, "PRE", 0, &values) == 0 && values.present == ~0U,
          "Have Disk: strlen shorter than the byte count is rejected before parsing");
    mock_regpre_bytes = 0;
    mock_regpre[0] = 0;
    mock_new_id = NULL;
}

static void test_ps2_persistent_backup(void)
{
    static const char pre[] =
        "REGEDIT4\r\n\r\n"
        "[HKEY_LOCAL_MACHINE\\System\\CurrentControlSet\\Services\\Class\\Mouse\\0000]\r\n"
        "\"DevLoader\"=\"*vendor\"\r\n"
        "\"DriverDesc\"=\"Vendor mouse driver\"\r\n"
        "\"InfPath\"=\"VENDOR.INF\"\r\n"
        "\"InfSection\"=\"PS2.Vendor\"\r\n"
        "\"MouseDriver\"=\"vendor.drv\"\r\n"
        "\"MouseType\"=\"PS2\"\r\n"
        "\"ComInfo\"=\"serial disabled\"\r\n"
        "\"ProviderName\"=\"Vendor provider\"\r\n"
        "\"DriverDate\"=\"Original date\"\r\n"
        "\"MatchingDeviceId\"=\"*PNP0F03\"\r\n"
        "\"Unrelated\"=\"ignore this\"\r\n"
        "[HKEY_LOCAL_MACHINE\\Enum\\ACPI\\PNP0F03]\r\n"
        "\"DeviceDesc\"=\"Vendor \\\"wheel\\\" mouse\"\r\n"
        "\"Mfg\"=\"Vendor manufacturer\"\r\n"
        "\"DriverDesc\"=\"wrong section\"\r\n";

    static const char legacy_reg[] =
        "REGEDIT4\n[" PS2_CLASS_KEY "Mouse\\0000]\n"
        "\"DevLoader\"=\"*vendor\"\n\"DriverDesc\"=\"Vendor driver\"\n"
        "[" PS2_ENUM_KEY "ACPI\\PNP0F03]\n";
    int i;

    mock_system_root = "C:\\WINDOWS";
    ps2_test_new_mouse("PLAT.VXD");
    strcpy(mock_mou_backup[0].old[0], "*live");
    strcpy(mock_mou_backup[0].old[1], "Live driver");
    strcpy(mock_old_desc, "Live mouse");
    mock_old_desc_saved = 1;
    check(pnp_ps2_restore() == 1 && !strcmp(mock_mouse_loader, "*live") &&
          !strcmp(mock_mou_backup[0].current[0], "Live driver") && !strcmp(mock_desc, "Live mouse"),
          "backup: restore reinstates saved live values");

    for (i = 0; i < 2; i++) {
        ps2_test_new_mouse("PLAT.VXD");
        strcpy(mock_regpre, pre);
        strcpy(mock_options, "PLAT options");
        if (i) mock_mouse_driver_key = "Mouse\\0001";
        mock_reenter_restore = 1;
        check(pnp_ps2_restore() == 1 && !strcmp(mock_mouse_loader, "*vendor") &&
              !strcmp(mock_mou_backup[0].current[2], "PS2.Vendor") &&
              !strcmp(mock_desc, "Vendor \"wheel\" mouse") && mock_deleted_options,
              "Have Disk: DOS-box restore puts back real values and removes Options if it was absent");
        check(!strcmp(mock_extra[PS2_MOUSE_DRIVER], "vendor.drv") &&
              !strcmp(mock_extra[PS2_MOUSE_TYPE], "PS2") &&
              !strcmp(mock_extra[PS2_COM_INFO], "serial disabled") &&
              !strcmp(mock_extra[PS2_MFG], "Vendor manufacturer") &&
              !strcmp(mock_extra[PS2_PROVIDER], "Vendor provider") &&
              !strcmp(mock_extra[PS2_DRIVER_DATE], "Original date") &&
              !strcmp(mock_extra[PS2_MATCHING_ID], "*PNP0F03"),
              "Have Disk: restore preserves the mouse data and device identity");
        check(!mock_mou_backup[0].kind[0] && !mock_mou_backup[0].written[0] &&
              !mock_mou_backup[0].old[0][0] && !mock_mou_backup[0].missing[0] &&
              !mock_had_options[0] && !mock_old_options_saved && !mock_old_desc_saved &&
              !mock_adopt_pending[0],
              "Have Disk: restore clears backup bookkeeping");

        check(!mock_reenter_restore && mock_nested_restore < 0,
              "uninstall: a restore during backup I/O returns a retryable failure");
        mock_mouse_driver_key = NULL;
    }

    ps2_test_new_mouse("PLAT.VXD");
    strcpy(mock_regpre, pre);
    ((char *)pnp_findstr(mock_regpre, "Enum\\ACPI\\PNP0F03"))[-1] = 'X';
    mock_restore_marker_fail_after_loader = 1;
    mock_delete_fail = "PlatAdoptPending";
    check(pnp_ps2_restore() < 0 && mock_adopt_pending[0] == '3' &&
          !strcmp(mock_mouse_loader, "*vmouse") && !strcmp(mock_desc, "Standard PS/2 Port Mouse"),
          "restore: cleanup phase is durable before the loader switch");
    mock_restore_marker_fail_after_loader = 0;
    mock_delete_fail = NULL;
    check(pnp_ps2_restore() == PS2_RESTORE_STAND_IN + 1 && !mock_adopt_pending_present,
          "Have Disk: successful cleanup reports the stand-ins and removes the marker");


    for (i = 0; i < 2; i++) {
        ps2_test_new_mouse("PLAT.VXD");
        strcpy(i ? mock_regprevious : mock_regfile, legacy_reg);
        check(pnp_ps2_restore() == 1 && !strcmp(mock_mouse_loader, "*vendor"),
              i ? "backup: restore recovers a wiped class key from BAK" :
                  "backup: restore recovers a wiped class key from REG");
    }
    ps2_test_new_mouse("PLAT.VXD");
    strcpy(mock_regprevious, legacy_reg);
    mock_delete_fail = "PlatOldMissing";
    check(pnp_ps2_restore() < 0 && !strcmp(mock_mouse_loader, "*vendor") &&
          mock_adopt_pending[0] == '2', "restore: interrupted cleanup records its progress");
    mock_delete_fail = NULL;
    mock_options_read_fail = "PlatOldDevLoader";
    check(pnp_ps2_restore() < 0 && !strcmp(mock_mouse_loader, "*vendor") &&
          mock_adopt_pending[0] == '2' && mock_mou_backup[0].old[0][0],
          "restore: a saved-loader read failure keeps cleanup and recovery data pending");
    mock_options_read_fail = NULL;
    mock_delete_fail = NULL;
    strcpy(mock_mouse_loader, "RDCHID.VXD");
    check(pnp_ps2_restore() == PS2_RESTORE_LEFT && !strcmp(mock_mouse_loader, "RDCHID.VXD") &&
          mock_adopt_pending[0] == '2' && !strcmp(mock_mou_backup[0].old[PS2_LOADER], "*vendor"),
          "restore: pending cleanup also leaves a newly assigned driver in place");
    mock_mouse_loader[0] = 0;
    check(pnp_ps2_restore() < 0 && mock_adopt_pending[0] == '2',
          "restore: a pending cleanup cannot report success with a missing loader");
    strcpy(mock_mouse_loader, "PLAT.VXD");
    mock_delete_fail = "PlatAdoptPending";
    check(pnp_ps2_restore() < 0 && !strcmp(mock_mouse_loader, "*vendor"),
          "restore: a pending cleanup restores a re-adopted loader before retrying deletion");
    check(mock_adopt_pending[0] == '2' && !mock_mou_backup[0].missing[0],
          "restore: failure to delete the marker leaves it after clearing the backup");
    mock_delete_fail = NULL;
    check(pnp_ps2_restore() == 1 && !mock_adopt_pending_present,
          "restore: retry deletes the remaining marker");
    check(pnp_ps2_restore() == PS2_RESTORE_LEFT && !mock_adopt_pending[0] && !mock_mou_backup[0].missing[0],
          "restore: retry clears the backup and a further uninstall leaves the vendor driver in place");
    strcpy(mock_mouse_loader, "PLAT.VXD");
    strcpy(mock_regpre, pre);
    ((char *)pnp_findstr(mock_regpre, "*vendor"))[-6] = 'V';
    check(pnp_ps2_restore() == 1 && !strcmp(mock_mouse_loader, "*Vendor"),
          "Have Disk: a later restore reads the fresh PRE");

    ps2_test_new_mouse("PLAT.VXD");
    strcpy(mock_mou_backup[0].kind, "stand-in");
    strcpy(mock_regfile, "\"DevLoader\"=\"*vmouse\"");
    strcpy(mock_regprevious, mock_regfile);
    strcpy(mock_regpre, pre);
    mock_delete_fail = "PlatAdoptPending";
    check(pnp_ps2_restore() < 0 && mock_adopt_pending[0] == '2' &&
          !strcmp(mock_mouse_loader, "*vendor") && !strcmp(mock_mou_backup[0].old[0], "*vendor") &&
          pnp_findstr(mock_regfile, "\"DevLoader\"=\"*vmouse\"") && !strcmp(mock_regprevious, mock_regfile),
          "restore: failed marker deletion keeps the PRE loader identity and stale disk backups");
    mock_delete_fail = NULL;
    check(pnp_ps2_restore() == 1 && !mock_adopt_pending_present && !mock_mou_backup[0].old[0][0] &&
          mock_regpre[0] && mock_regfile[0] && mock_regprevious[0],
          "restore: retry with a stale disk backup completes cleanup and leaves files for setup");

    ps2_test_new_mouse("PLAT.VXD");
    strcpy(mock_mou_backup[0].old[0], "*legacy");
    mock_delete_fail = "PlatAdoptPending";
    check(pnp_ps2_restore() < 0 && mock_adopt_pending[0] == '2' &&
          !strcmp(mock_mouse_loader, "*legacy") && !strcmp(mock_mou_backup[0].old[0], "*legacy") &&
          !mock_regfile[0] && !mock_regprevious[0],
          "restore: failed marker deletion keeps the registry-only loader identity");
    mock_delete_fail = NULL;
    check(pnp_ps2_restore() == 1 && !mock_adopt_pending_present && !mock_mou_backup[0].old[0][0],
          "restore: retry completes cleanup with only the saved loader and pending marker");


    check(!pkg_devnode_kind("MOUSE\\SERIAL\\0000") && !pkg_devnode_kind("MOUSE\\PS2\\0000"),
          "the Mouse enumerator alone does not identify a supported device");
    ps2_test_new_mouse("*vmouse");
    mock_system_root = NULL;
}

static void test_ps2_optional_values(void)
{
    const char *loader = "*vmouse";
    int i;
    mock_system_root = "C:\\WINDOWS";
    strcpy(mock_sysini, "[boot]\r\nmouse.drv=platmou.drv\r\n");
    n_sysini = strlen(mock_sysini);

    for (i = 0; i < 2; i++) {
        ps2_test_new_mouse("PLAT.VXD");
        strcpy(mock_mou_backup[0].old[0], loader);
        if (i) strcpy(mock_mou_backup[0].missing, "000000");
        strcpy(mock_extra[PS2_MOUSE_DRIVER], "existing.drv");
        strcpy(mock_extra[PS2_MFG], "Existing vendor");
        check(pnp_ps2_restore() == 1 && !strcmp(mock_extra[PS2_MOUSE_DRIVER], "existing.drv") &&
              !strcmp(mock_extra[PS2_MFG], "Existing vendor"),
              "legacy PS/2 backup: live restore also leaves those values alone");
    }


    ps2_test_new_mouse("PLAT.VXD");
    strcpy(mock_regfile, "REGEDIT4\n[" PS2_CLASS_KEY "Mouse\\0000]\n"
           "\"DevLoader\"=\"*vmouse\"\n\"DriverDesc\"=\"Vendor driver\"\n"
           "[" PS2_ENUM_KEY "ACPI\\PNP0F03]\n");
    strcpy(mock_extra[PS2_COM_INFO], "opaque data");
    check(pnp_ps2_restore() == 1 && !strcmp(mock_extra[PS2_COM_INFO], "opaque data"),
          "recovery from REG preserves omitted optional values on live restore");

    ps2_test_new_mouse("PLAT.VXD");
    strcpy(mock_regpre, "REGEDIT4\n[" PS2_CLASS_KEY "Mouse\\0000]\n"
           "\"DevLoader\"=\"*vmouse\"\n\"DriverDesc\"=\"Vendor driver\"\n"
           "\"ComInfo\"=hex:01,02\n[" PS2_ENUM_KEY "ACPI\\PNP0F03]\n");
    strcpy(mock_extra[PS2_COM_INFO], "opaque data");
    check(pnp_ps2_restore() == 1 &&
          !strcmp(mock_extra[PS2_COM_INFO], "opaque data"),
          "Have Disk: skipped optional PRE values stay untouched on either restore route");

    ps2_test_new_mouse("*vmouse");
    mock_system_root = NULL;
}

static void test_ps2_restore_api(void)
{
    mock_system_root = "C:\\WINDOWS";
    ps2_test_new_mouse("RDCHID.VXD");
    strcpy(mock_regfile, "legacy backup");
    strcpy(mock_regprevious, mock_regfile);
    strcpy(mock_mou_backup[0].old[0], "*vmouse");
    strcpy(mock_old_options, "original options");
    mock_old_options_saved = 1;
    strcpy(mock_had_options, "1");
    strcpy(mock_adopt_pending, "1");
    mock_adopt_pending_present = 1;
    check(pnp_ps2_restore() == PS2_RESTORE_LEFT && !strcmp(mock_mouse_loader, "RDCHID.VXD") &&
          mock_adopt_pending[0] == '1',
          "uninstall: a staged RDCHID.VXD instance is left to its current driver");
    mock_options_read_fail = "PlatAdoptPending";
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    if (restore_appy) {
        restore_appy(0);
        restore_appy = NULL;
    }
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 0xFFFD && !strcmp(mock_mouse_loader, "RDCHID.VXD") &&
          mock_adopt_pending[0] == '1' && mock_regfile[0],
          "uninstall: fn 4 preserves recovery when the ownership marker read fails");
    mock_options_read_fail = NULL;
    fakecrs.eax = PLAT_API_PS2_RESTORE_RULE;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == PLAT_PS2_RESTORE_RULE && !restore_appy,
          "uninstall: ownership-rule query does not queue restore work");
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    if (restore_appy) {
        restore_appy(0);
        restore_appy = NULL;
    }
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == PLAT_PS2_LEFT && !strcmp(mock_mouse_loader, "RDCHID.VXD"),
          "uninstall: fn 4 reports success when RDCHID.VXD owns the only instance");
    strcpy(mock_mouse_loader, "PLAT.VXD");

    mock_options_read_fail = "PlatOldOptions";
    check(pnp_ps2_restore() < 0 && name_is(mock_mouse_loader, "plat.vxd") && mock_adopt_pending[0] == '1',
          "uninstall: a saved Options read failure preserves the loader and pending marker");
    mock_options_read_fail = NULL;
    mock_restore_fail = 1;
    check(pnp_ps2_restore() < 0 && name_is(mock_mouse_loader, "plat.vxd"),
          "uninstall: a failed Options restore leaves the loader available for retry");
    mock_restore_fail = 0;
    mock_version = 0x030A;
    fakecrs.eax = 3;
    fakecrs.ecx = 0x87654321;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 0xFFFF && !restore_appy && fakecrs.ecx == 0x87654321,
          "uninstall: legacy fn 3 fails on a pre-4.0 VMM and preserves ECX");
    fakecrs.eax = 4;
    fakecrs.ecx = 0x87654321;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 0xFFFD && !restore_appy && fakecrs.ecx == 0x87654321,
          "uninstall: fn 4 reports failure on a pre-4.0 VMM and preserves ECX");
    mock_version = 0x0400;
    fail_appy = thk_restore_appy;
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 0xFFFD && !restore_appy, "uninstall: failed Appy allocation reports failure");
    fail_appy = NULL;
    mock_no_root = 1;
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    if (restore_appy) {
        restore_appy(0);
        restore_appy = NULL;
    }
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 0xFFFD && !restore_complete && !restore_appy,
          "uninstall: failure has its own result and consuming it queues nothing");
    fakecrs.eax = 3;
    vxd_v86api(VMH, &fakecrs);
    if (restore_appy) {
        restore_appy(0);
        restore_appy = NULL;
    }
    fakecrs.eax = 3;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 0xFFFF && restore_complete && !restore_appy,
          "uninstall: fn 3 observes a failure using the legacy error code");
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 0xFFFD && !restore_complete && !restore_appy,
          "uninstall: fn 4 consumes the same failure without queuing work");
    mock_no_root = 0;
    mock_second_mouse = mock_second_restore_fail = 1;
    strcpy(mock_second_loader, "PLAT.VXD");
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    restore_appy(0);
    restore_appy = NULL;
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 0xFFFD && name_is(mock_mouse_loader, "*vmouse") &&
          name_is(mock_second_loader, "plat.vxd") && mock_regfile[0] && mock_regprevious[0],
          "uninstall: a failed second restore overrides the first success and preserves recovery data");
    mock_second_restore_fail = 0;
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    restore_appy(0);
    restore_appy = NULL;
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == PLAT_PS2_STAND_IN && !name_is(mock_second_loader, "plat.vxd"),
          "uninstall: a retry restores the one remaining adopted node");
    strcpy(mock_mouse_loader, "pLaT.vXd");
    strcpy(mock_mou_backup[0].old[PS2_LOADER], "*vmouse");
    strcpy(mock_second_loader, "RDCHID.VXD");
    check(pnp_ps2_restore() == 1 && !strcmp(mock_mouse_loader, "*vmouse") &&
          !strcmp(mock_second_loader, "RDCHID.VXD"),
          "uninstall: a mixed pair restores only the case-insensitive PLAT.VXD owner");
    mock_second_mouse = 0;
    strcpy(mock_mouse_loader, "PLAT.VXD");
    strcpy(mock_mou_backup[0].old[PS2_LOADER], "*vmouse");
    strcpy(mock_old_options, "Vendor settings");
    mock_old_options_saved = 1;
    strcpy(mock_had_options, "1");
    fakecrs.eax = 3;
    vxd_v86api(VMH, &fakecrs);
    check(!fakecrs.eax && restore_appy, "uninstall: Windows 95 fn 3 accepts the restore");
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 0xFFFE && restore_appy && name_is(mock_mouse_loader, "plat.vxd"),
          "uninstall: the V86 API queues registry work instead of running CONFIGMG");
    if (restore_appy) {
        restore_appy(0);
        restore_appy = NULL;
    }
    fakecrs.eax = 3;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 1 && restore_complete && !restore_appy &&
          name_is(mock_mouse_loader, "*vmouse") && !strcmp(mock_options, "Vendor settings"),
          "uninstall: fn 3 observes the count without consuming it");
    fakecrs.eax = 3;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 1 && restore_complete && !restore_appy,
          "uninstall: a legacy function-3-only repeat reads the previous result");
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 1 && !restore_complete && !restore_appy && !mock_adopt_pending[0],
          "uninstall: fn 4 receives the completed count after the marker is removed");
    fakecrs.eax = 3;
    vxd_v86api(VMH, &fakecrs);
    check(!fakecrs.eax && restore_appy, "uninstall: a later fn 3 starts a new restore");
    if (restore_appy) {
        restore_appy(0);
        restore_appy = NULL;
    }
    fakecrs.eax = 4;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == PLAT_PS2_LEFT && !restore_complete && !restore_appy,
          "uninstall: fn 4 reports that the already-restored driver was left in place");

    mock_system_root = NULL;
}

static void init_static_test(u32 version)
{
    reopen_test_image();
    bss_pending = 0; /* Sys_Critical_Init has completed before Device_Init. */
    mock_version = version;
    winmouse_checked = winmouse_present = 0;
    com_port = 0;
    core_up = started = poll_timer = poll_suspended = poll_transition = 0;
    static_boot = deferred_boot = vxd_refdata = 0;
    boot_options_pending = ini_read = 0;
    cb = &cb_storage;
    memset(cb, 0, sizeof(*cb));
    cb->magic = WIN_MAGIC;
    mock_init_state = 0x20000000UL;
    mock_mouse_selection = "platmou.drv";
    mock_system_root = "C:\\WINDOWS";
    strcpy(mock_sysini, "[boot]\r\nmouse.drv=platmou.drv\r\n");
    n_sysini = strlen(mock_sysini);
    n_core_init = n_timeout_cancel = n_pnp_init = n_private_problem = 0;
}

static void test_win95_static_boot(void)
{
    init_static_test(0x400);
    cb = NULL;
    owned_cb = NULL;
    mock_boot_options = "/D";
    check(vxd_control(0x01, VMH, 0, 0, 0) == 0 && n_pnp_init == 1 &&
          vxd_core_up() && n_core_init == 1 && poll_timer && mock_last_timeout_ms == 16 &&
          !batch_timer && !batch_vm_event && cb && (cb->opts & OPT_DEBUG),
          "Windows 95: Device_Init starts the core and its 16 ms poll with profile options");
    vxd_control(0x05, VMH, 0, 0, 0);
    check(core_up && started && !poll_timer && !pnp_shutting_down(),
          "Windows 95: System_Exit cancels polling and keeps legacy start admission until critical exit");
    mock_boot_options = NULL;
    vxd_control(0x06, VMH, 0, 0, 0);
    vmm_heap_free(owned_cb);
    init_static_test(0x400);
    cb = NULL;
    owned_cb = NULL;
    mock_boot_wanted = 0;
    mock_boot_options = "/D";
    check(vxd_control(0x01, VMH, 0, 0, 0) == 0 && n_pnp_init == 1 && !vxd_core_up() && !n_core_init && !poll_timer &&
          vxd_boot_load() && !vxd_deferred_boot(),
          "Windows 95: without a controller for it the core stays away");
    mock_boot_options = NULL;                   /* the profile services are gone by then */
    check(!vxd_core_start_pnp() && vxd_core_up() && cb && (cb->opts & OPT_DEBUG),
          "Windows 95: a later start of it has the options of SYSTEM.INI");
    mock_boot_wanted = 1;
    vxd_control(0x05, VMH, 0, 0, 0);
    vxd_control(0x06, VMH, 0, 0, 0);
    vmm_heap_free(owned_cb);
    cb = &cb_storage;
    owned_cb = NULL;
}

static void test_win32_call(void)
{
    u32 p[12];
    init_static_test(0x400);
    memset(p, 0, sizeof(p));
    check(!vxd_control(0x23, 0, 0, (u32)p, NULL), "Win32: open");
    p[3] = PLAT_IOCTL_NAMED;
    check(!vxd_control(0x23, 0, 0, (u32)p, NULL) && !vxd_core_up(), "Win32: named, and nothing starts");
    mock_boot_wanted = 0;
    check(vxd_control(0x23, 0, 0, (u32)p, NULL) == 1168, "Win32: not named");
    mock_boot_wanted = 1;
    p[3]++;
    check(vxd_control(0x23, 0, 0, (u32)p, NULL) == 50, "Win32: another code");
    p[3] = 0xFFFFFFFFUL;
    check(!vxd_control(0x23, 0, 0, (u32)p, NULL), "Win32: close");
    vxd_control(0x06, VMH, 0, 0, 0);
}

/* A PC without such a controller: nothing of the core comes up. */
static void test_static_boot_idle(u32 version)
{
    int asked = n_boot_asked;
    init_static_test(version);
    cb = NULL;
    owned_cb = NULL;
    mock_boot_wanted = 0;
    vxd_control(0x01, VMH, 0, 0, 0);
    mock_init_state = SYSSTATE_KERNEL32INITED;
    fire_batch();
    check(n_boot_asked == asked + 1 && !n_core_init && !vxd_core_up() && !poll_timer && !batch_timer && !batch_vm_event &&
          !batch_pending() && !n_private_problem,
          "static Appy: without a controller for it the core, its memory and its poll stay away");
    vxd_control(0x31, VMH, 0, 0, 0);
    vxd_control(0x07, VMH, 0, 0, 0);
    check(!batch_timer && !batch_pending() && !n_core_init, "static: nor does a later message start it");
    {
        struct pnode *p = pnp_node_alloc();
        p->dn = 0x5558;
        p->kind = PK_ACPI_I2C;
        check(vxd_cmconfig(DDK_CONFIG_START, 0, p->dn, 0, 0) == CR_SUCCESS, "static: a device that Windows starts");
        fire_batch();
        check(vxd_core_up() && n_core_init == 1, "static: brings the core up all the same");
    }
    mock_boot_wanted = 1;
    vxd_control(0x05, VMH, 0, 0, 0);
    vxd_control(0x06, VMH, 0, 0, 0);
    vmm_heap_free(owned_cb);
    cb = &cb_storage;
    owned_cb = NULL;
}

static void test_static_boot(u32 version)
{
    char options[1024];
    int timeouts, state_calls, reads, hw = n_8042_io;
    u32 arrival[] = { (u32)mock_winhid_arrival };
    init_static_test(version);
    cb = NULL;
    owned_cb = NULL;
    memcpy(&mock_winhid_ddb[DDB_NAME], PLAT_WINHID_DDB_NAME, 8);
    mock_winhid = 1;
    mock_winhid_ddb[DDB_SERVICES] = (u32)arrival;
    mock_winhid_ddb[DDB_SERVICE_COUNT] = 1;
    memset(options, ' ', sizeof(options) - sizeof("/NOPS2"));
    memcpy(options, "/D /COM1", sizeof("/D /COM1") - 1);
    strcpy(options + sizeof(options) - sizeof("/NOPS2"), "/NOPS2");
    mock_boot_options = options;
    mock_init_reenter = 1;
    timeouts = n_set_timeout;
    state_calls = n_init_state_calls;
    check(vxd_control(0x01, VMH, 0, 0, 0) == 0 && n_pnp_init == 1 &&
          !pnp_nnodes && !n_core_init && !poll_timer && batch_timer &&
          n_set_timeout == timeouts + 1 && mock_last_timeout_ms == 1000 &&
          n_init_state_calls == state_calls,
          "static Device_Init: queues one slow timeout without devnodes, polling or a state query");
    check(cb && owned_cb == cb && com_port == 0x3F8 && (cb->opts & OPT_DEBUG) &&
          !strcmp(mock_parsed_options, options) && (cb->opts2 & OPT2_NOPS2),
          "static Device_Init: allocates the control block and parses all boot options");
    mock_boot_options = NULL;
    strcpy(mock_sysini, "[boot]\r\nmouse.drv=winmouse.drv\r\n");
    n_sysini = strlen(mock_sysini);
    reads = n_file_reads;
    fire_batch_timeout();
    check(n_init_state_calls == state_calls && batch_priority && !n_core_init,
          "static timeout: queues the priority event without querying state or starting the core");
    dispatch_batch();
    check(!n_core_init && !poll_timer && batch_timer && mock_last_timeout_ms == 1000,
          "static Appy: early VMM state keeps the core cold and rearms at one second");
    mock_init_state = SYSSTATE_KERNEL32INITED - 1;
    fire_batch();
    check(!n_core_init && !poll_timer && batch_timer && mock_last_timeout_ms == 1000 &&
          n_8042_io == hw, "static Appy: later bootstrap states keep the quiet wait");
    mock_init_state = SYSSTATE_KERNEL32INITED;
    mock_irq_mask = 1;
    state_calls = n_init_state_calls;
    fire_batch();
    mock_irq_mask = 0;
    check(n_init_state_calls == state_calls && !n_core_init && mock_last_timeout_ms == 1000,
          "static Appy: IF clear prevents the init-state dynalink and defers startup");
    fire_batch();
    check(vxd_core_up() && n_core_init == 1 && !batch_timer && !pnp_nnodes,
          "static Appy: starts at KERNEL32INITED without any device request");
    check(!(cb->opts & OPT_NOI2C) && n_file_reads == reads,
          "static Appy: the cached boot selection wins over a conflicting SYSTEM.INI");
    check(vxd_control(0x01, VMH, 0, 0, 0) == 0 && n_pnp_init == 1 && !batch_timer &&
          n_core_init == 1, "static Device_Init: duplicate preserves the running core");
    check(!n_winhid_lookups && !n_plat_arrivals, "static Device_Init: does not notify winhid");
    mock_winhid = 0;
    mock_winhid_ddb[DDB_SERVICES] = 0;
    n_core_shutdown = 0;
    vxd_control(0x05, VMH, 0, 0, 0);
    check(core_up && started && !poll_timer && pnp_shutting_down() && !n_core_shutdown,
          "static System_Exit: closes admission, cancels polling and leaves core cleanup for critical exit");
    vxd_control(0x06, VMH, 0, 0, 0);
    check(!vxd_core_up() && pnp_shutting_down() && n_core_shutdown == 1 && n_timeout_cancel == 1,
          "static critical exit: shuts down the core and PnP once");

    vmm_heap_free(owned_cb);
    cb = &cb_storage;
    owned_cb = NULL;
}

static void test_static_wait_limit(int if_clear)
{
    int i, paced = 1, times = n_set_timeout, state_calls = n_init_state_calls;
    init_static_test(0x45A);
    mock_init_state = 0;
    n_wait_limit_logs = 0;
    vxd_control(0x01, VMH, 0, 0, 0);
    mock_irq_mask = if_clear;
    for (i = 0; i < 119 && batch_timer; i++) {
        fire_batch();
        paced &= batch_timer && !n_core_init && !poll_timer && mock_last_timeout_ms == 1000;
    }
    check(paced && i == 119 && n_set_timeout == times + 120 && !n_wait_limit_logs,
          "static wait limit: stays cold and rearms at one second through try 119");
    fire_batch();
    mock_irq_mask = 0;
    check(vxd_core_up() && n_core_init == 1 && poll_timer && mock_last_timeout_ms == 16 &&
          !batch_timer && n_init_state_calls == state_calls + (if_clear ? 0 : 120),
          "static wait limit: starts through Appy on try 120 with zero state or IF clear");
    fire_batch();
    check(n_wait_limit_logs == 1 && wait_limit_tries == 120 &&
          wait_limit_state == (if_clear ? SYSSTATE_IF_CLEAR : 0),
          "static wait limit: logs the fallback once with its state and try count");
    vxd_control(0x06, VMH, 0, 0, 0);
}

static void test_static_queue_recovery(void)
{
    struct pnode *firmware;
    int i, k, timeouts;
    u32 clock_step = mock_systime_step;
    init_static_test(0x40A);
    mock_boot_options = "/NOPS2";
    mock_timeout_fail = 1;
    vxd_control(0x01, VMH, 0, 0, 0);
    mock_boot_options = NULL;
    check(!batch_timer && batch_core_start == BATCH_BOOT && !pnp_nnodes,
          "static recovery: initial timeout failure retains the independent boot request");
    mock_timeout_fail = 0;
    vxd_control(0x02, VMH, 0, 0, 0); /* Init_Complete */
    check(batch_timer && mock_last_timeout_ms == 1000,
          "static recovery: Init_Complete retries the failed allocation");

    mock_priority_fail = mock_timeout_fail = 1;
    fire_batch_timeout();
    check(!batch_timer && !batch_vm_event && batch_core_start == BATCH_BOOT && batch_queue_failures == 1,
          "static recovery: priority event and replacement timeout failure retain the request");
    mock_priority_fail = mock_timeout_fail = 0;
    vxd_control(0x31, VMH, 0, 0, 0); /* Kernel32_Initialized */
    check(batch_timer && mock_last_timeout_ms == 1000 && !batch_queue_failures,
          "static recovery: Kernel32_Initialized rearms the cold batch");

    fail_appy = thk_batch_appy;
    mock_timeout_fail = 1;
    fire_batch();
    check(!batch_timer && !batch_vm_event && batch_core_start == BATCH_BOOT && batch_queue_failures == 1,
          "static recovery: failed Appy allocation and replacement timeout retain the request");
    fail_appy = NULL;
    mock_timeout_fail = 0;
    vxd_cmenum(CONFIG_ENUMERATE, 0, 0, 0, 0);
    check(batch_timer && mock_last_timeout_ms == 1000,
          "static recovery: a later PnP callback rearms the cold batch");

    mock_timeout_fail = 1;
    fire_batch();
    mock_timeout_fail = 0;
    vxd_control(0x03, VMH, 0, 0, 0); /* ordinary Control message */
    mock_init_state = SYSSTATE_KERNEL32INITED;
    fire_batch();
    check(vxd_core_up() && n_core_init == 1 && !pnp_nnodes && !batch_queue_failures,
          "static recovery: an ordinary Control message recovers the quiet rearm and starts without devnodes");
    vxd_control(0x06, VMH, 0, 0, 0);

    init_static_test(0x40A);
    mock_systime_step = 0;
    mock_timeout_fail = 1;
    timeouts = n_set_timeout;
    vxd_control(0x01, VMH, 0, 0, 0);
    for (i = 0; i < 125; i++) {
        mock_systime++;
        vxd_control(0x02, VMH, 0, 0, 0);
    }
    check(n_set_timeout == timeouts + 126 && !batch_timer && !batch_vm_event && !vxd_core_up(),
          "static recovery: a burst of 126 failures in 125 ms does not exhaust the time limit");
    mock_timeout_fail = 0;
    mock_systime_step = clock_step;
    vxd_control(0x02, VMH, 0, 0, 0);
    mock_init_state = SYSSTATE_KERNEL32INITED;
    fire_batch();
    check(vxd_core_up() && n_core_init == 1 && !batch_queue_failures,
          "static recovery: allocation after the burst reaches Appy and starts the core");
    vxd_control(0x06, VMH, 0, 0, 0);

    init_static_test(0x40A);
    mock_systime_step = 0;
    mock_systime = 0xFFFFFF00UL;
    vxd_control(0x01, VMH, 0, 0, 0);
    firmware = pnp_node_alloc();
    firmware->dn = 0x5556;
    firmware->kind = PK_ACPI_I2C;
    i = n_boot_started;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, firmware->dn, 0, 0) == CR_SUCCESS &&
          firmware->started == 1 && n_boot_started == i + 1,
          "static recovery: firmware I2C has accepted starts before expiry");
    i = n_boot_stopped;
    vxd_cmconfig(DDK_CONFIG_STOP, 0, firmware->dn, 0, 0);
    check(n_boot_stopped == i + 1 && !firmware->started, "firmware I2C: a stop closes its controller");
    vxd_cmconfig(DDK_CONFIG_PREREMOVE, 0, firmware->dn, 0, 0);
    check(n_boot_stopped == i + 2, "firmware I2C: a removal too");
    pnp_nodes[MAXNODE - 1] = *firmware;
    forget_node(&pnp_nodes[MAXNODE - 1], 0);
    memset(&pnp_nodes[MAXNODE - 1], 0, sizeof(pnp_nodes[0]));
    check(n_boot_stopped == i + 3, "firmware I2C: and a node that Windows has forgotten");
    for (k = 0; k < 4; k++) {
        mock_boot_holds = k & 1;
        mock_cannot_stop = k & 2;
        check((vxd_cmconfig(DDK_CONFIG_TEST, 0, firmware->dn, 0, 0) == CR_SUCCESS) == (k != 3),
              "firmware I2C: a client can refuse a stop of one that Windows started");
    }
    mock_boot_holds = mock_cannot_stop = 0;
    vxd_cmconfig(DDK_CONFIG_START, 0, firmware->dn, 0, 0);
    fail_appy = thk_batch_appy;
    mock_timeout_fail = 1;
    fire_batch();
    timeouts = n_set_timeout;
    mock_systime += 119999UL;
    vxd_control(0x02, VMH, 0, 0, 0);
    check(n_set_timeout == timeouts + 1 && !batch_timer && !vxd_core_up() &&
          firmware->started && !n_private_problem,
          "static recovery: accepted starts are still pending just before expiry across clock wrap");
    mock_systime++;
    i = n_boot_stopped;
    vxd_control(0x02, VMH, 0, 0, 0);
    check(n_set_timeout == timeouts + 1 && !batch_timer && !batch_vm_event && !vxd_core_up() &&
          !firmware->started && !firmware->retry_pci && n_boot_stopped == i + 1 &&
          n_private_problem == 1 && last_problem_dn == firmware->dn,
          "static recovery: expiry completes the firmware I2C start with failure");
    mock_timeout_fail = 0;
    fail_appy = NULL;
    mock_systime_step = clock_step;
    vxd_cmenum(CONFIG_ENUMERATE, 0, 0, 0, 0);
    mock_init_state = SYSSTATE_KERNEL32INITED;
    fire_batch();
    check(vxd_core_up() && n_core_init == 1 && !firmware->started && n_private_problem == 1,
          "static recovery: a later PnP retry starts the core without replaying failed requests");
    i = n_boot_started;
    vxd_cmconfig(DDK_CONFIG_START, 0, firmware->dn, 0, 0);
    check(n_boot_started == i + 1, "firmware I2C: a start with the core up is noted as well");
    vxd_control(0x06, VMH, 0, 0, 0);

    init_static_test(0x40A);
    mock_systime_step = 0;
    mock_timeout_fail = 1;
    vxd_control(0x01, VMH, 0, 0, 0);
    mock_systime += 119999UL;
    mock_timeout_fail = 0;
    vxd_control(0x02, VMH, 0, 0, 0);
    check(batch_timer && !batch_queue_failures,
          "static recovery: a successful timeout ends the allocation failure window");
    mock_timeout_fail = mock_priority_fail = 1;
    fire_batch_timeout();
    mock_systime++;
    timeouts = n_set_timeout;
    vxd_control(0x02, VMH, 0, 0, 0);
    check(n_set_timeout == timeouts + 1 && batch_queue_failures == 2,
          "static recovery: a failure after timeout success can retry past the old deadline");
    mock_timeout_fail = mock_priority_fail = 0;
    vxd_control(0x06, VMH, 0, 0, 0);

    /* The timer allocation keeps succeeding while the event allocation fails:
       the window still expires and every accepted start completes once. */
    init_static_test(0x40A);
    mock_systime_step = 0;
    vxd_control(0x01, VMH, 0, 0, 0);
    firmware = pnp_node_alloc();
    firmware->dn = 0x5557;
    firmware->kind = PK_ACPI_I2C;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, firmware->dn, 0, 0) == CR_SUCCESS &&
          firmware->started == 1,
          "static recovery: starts accepted before an event-only allocation failure");
    n_firmware_wakes = 0;
    vxd_control(0x1A, VMH, 0, 1, 0);
    check(!n_firmware_wakes, "power: the way into standby is no wake");
    vxd_control(0x1A, VMH, 0, 2, 0);
    check(n_firmware_wakes == 1 && wake_recheck, "power: a wake reaches the firmware's controllers, which are checked again");
    vxd_cmconfig(CONFIG_APM, 7, firmware->dn, 0, 0);
    check(!n_firmware_late, "power: the way into standby of a device is no wake");
    vxd_cmconfig(CONFIG_APM, 0x0A, firmware->dn, 0, 0);
    check(n_firmware_late == 1, "power: its wake starts new tries");
    n_firmware_wakes = 0;
    fail_appy = thk_batch_appy;
    for (i = 0; i < 125 && batch_timer; i++) {
        mock_systime += 1000;
        fire_batch();
    }
    check(i > 100 && i < 125 && !batch_timer && !batch_vm_event && !vxd_core_up() &&
          firmware->started && !n_private_problem,
          "static recovery: timer successes do not hold the event failure window open");
    timeouts = n_set_timeout;
    vxd_control(0x02, VMH, 0, 0, 0);
    check(!firmware->started && n_private_problem == 1 && last_problem_dn == firmware->dn && !batch_queue_failures,
          "static recovery: event-only failure expiry completes each accepted start once");
    vxd_control(0x02, VMH, 0, 0, 0);
    check(n_private_problem == 1, "static recovery: expiry completes only once");
    fail_appy = NULL;
    vxd_cmenum(CONFIG_ENUMERATE, 0, 0, 0, 0);
    check(batch_timer, "static recovery: a later PnP callback re-arms the core start after expiry");
    vxd_control(0x06, VMH, 0, 0, 0);

    /* A lifecycle rearm between failed events
       must not restart or erase the window. */
    init_static_test(0x40A);
    mock_systime_step = 0;
    vxd_control(0x01, VMH, 0, 0, 0);
    firmware = pnp_node_alloc();
    firmware->dn = 0x5558;
    firmware->kind = PK_ACPI_I2C;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, firmware->dn, 0, 0) == CR_SUCCESS && firmware->started,
          "static recovery: firmware start accepted before interleaved rearms");
    fail_appy = thk_batch_appy;
    mock_systime += 1000;
    fire_batch();
    mock_timeout_fail = 1;
    mock_systime += 1000;
    fire_batch();
    mock_timeout_fail = 0;
    for (i = 0; i < 100; i++) {
        mock_systime += 1000;
        vxd_cmenum(CONFIG_ENUMERATE, 0, 0, 0, 0);
        if (batch_timer) fire_batch();
        else { mock_timeout_fail = 1; fire_batch(); mock_timeout_fail = 0; }
    }
    check(batch_queue_failures && firmware->started && !n_private_problem,
          "static recovery: lifecycle rearms keep the window running");
    mock_systime += 21000;
    fire_batch();
    vxd_control(0x02, VMH, 0, 0, 0);
    check(!firmware->started && n_private_problem == 1 && last_problem_dn == firmware->dn,
          "static recovery: expiry after interleaved rearms completes every accepted start once");
    fail_appy = NULL;
    vxd_control(0x06, VMH, 0, 0, 0);

    /* Expiry observed by a callback while a timer or a priority event is
       outstanding, with no earlier timer failure. */
    init_static_test(0x40A);
    mock_systime_step = 0;
    vxd_control(0x01, VMH, 0, 0, 0);
    firmware = pnp_node_alloc();
    firmware->dn = 0x5559;
    firmware->kind = PK_ACPI_I2C;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, firmware->dn, 0, 0) == CR_SUCCESS && firmware->started,
          "static recovery: starts accepted before timer-only rearms");
    fail_appy = thk_batch_appy;
    for (i = 0; i < 119; i++) {
        mock_systime += 1000;
        fire_batch();
    }
    check(batch_timer && batch_queue_failures && !restart_pci && firmware->started,
          "static recovery: successful timer rearms leave the window running");
    mock_systime += 2000;
    n_timeout_cancel = 0;
    n_bad_context = 0;
    vxd_control(0x02, VMH, 0, 0, 0);
    check(!batch_timer && !batch_vm_event && !firmware->started && n_private_problem == 1 &&
          n_timeout_cancel == 1 && !n_bad_context,
          "static recovery: a callback at the deadline cancels the live timer and completes once");
    vxd_control(0x02, VMH, 0, 0, 0);
    check(n_private_problem == 1 && n_timeout_cancel == 1,
          "static recovery: a second callback after the timer expiry replays nothing");
    vxd_control(0x06, VMH, 0, 0, 0);

    init_static_test(0x40A);
    mock_systime_step = 0;
    vxd_control(0x01, VMH, 0, 0, 0);
    firmware = pnp_node_alloc();
    firmware->dn = 0x555A;
    firmware->kind = PK_ACPI_I2C;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, firmware->dn, 0, 0) == CR_SUCCESS && firmware->started,
          "static recovery: firmware start accepted before the priority-event order");
    fail_appy = thk_batch_appy;
    for (i = 0; i < 125 && batch_timer; i++) {
        mock_systime += 1000;
        fire_batch();
    }
    check(batch_schedule(NULL) && batch_timer,
          "static recovery: a queued wakeup can race the expiry callback");
    fire_batch_timeout();
    check(batch_vm_event && firmware->started,
          "static recovery: the rearmed timer queued a priority event");
    n_bad_context = 0;
    vxd_control(0x02, VMH, 0, 0, 0);
    check(!batch_vm_event && !batch_timer && !batch_priority &&
          !firmware->started && n_private_problem == 1 && !n_bad_context,
          "static recovery: expiry cancels the priority event and completes the firmware start once");
    dispatch_batch();
    vxd_control(0x02, VMH, 0, 0, 0);
    check(n_private_problem == 1 && !firmware->started,
          "static recovery: a late dispatch and a second callback replay nothing");
    fail_appy = NULL;
    mock_systime_step = clock_step;
    vxd_control(0x06, VMH, 0, 0, 0);
}

static void test_static_shutdown_gate(void)
{
    int i;
    const u32 messages[] = {0x04, 0x05, 0x24, 0x32};
    const u32 state[] = {SYSSTATE_KERNEL32TERMINATED, 0xE0000000UL};
    int nmsg = sizeof(messages) / sizeof(messages[0]);
    struct pnode *firmware;
    u32 timer, event;

    init_static_test(0x45A);
    vxd_control(0x01, VMH, 0, 0, 0);
    timer = batch_timer;
    mock_other_vm = 1;
    vxd_control(0x0A, vmm_cur_vm(), 0, 0, 0); /* VM_TERMINATE */
    check(!pnp_shutting_down() && timer && batch_timer == timer && batch_pending(),
          "DOS box: VM_TERMINATE preserves the queued boot timeout and start admission");
    mock_other_vm = 0;
    fire_batch_timeout();
    event = batch_vm_event;
    mock_other_vm = 1;
    vxd_control(0x27, vmm_cur_vm(), 0, 0, 0); /* VM_TERMINATE2 */
    mock_other_vm = 0;
    firmware = pnp_node_alloc();
    firmware->dn = 0x555B;
    firmware->kind = PK_ACPI_I2C;
    check(!pnp_shutting_down() && event && batch_vm_event == event && batch_priority &&
          vxd_cmconfig(DDK_CONFIG_START, 0, firmware->dn, 0, 0) == CR_SUCCESS,
          "DOS box: VM_TERMINATE2 preserves the queued event and accepts a new start");
    mock_init_state = SYSSTATE_KERNEL32INITED;
    dispatch_batch();
    check(vxd_core_up(),
          "DOS box: the preserved batch starts the core");
    vxd_control(0x06, VMH, 0, 0, 0);

    for (i = 0; i < nmsg + sizeof(state) / sizeof(state[0]); i++) {
        init_static_test(0x45A);
        vxd_control(0x01, VMH, 0, 0, 0);
            mock_init_state = i < nmsg ? SYSSTATE_KERNEL32INITED : state[i - nmsg];
        if (i < nmsg) vxd_control(messages[i], VMH, 0, 0, 0);
        fire_batch();   /* also exercise a stale timeout after cancellation */
            check(pnp_shutting_down() && !batch_timer && !batch_vm_event && !batch_pending() &&
          !n_core_init,
              "static shutdown: Control or the Appy state gate cancels a cold boot without a PLAT devnode");
        vxd_control(0x06, VMH, 0, 0, 0);
    }
}

static void test_static_start_requests(void)
{
    struct pnode *amd;
    int timeouts, state_calls;

    init_static_test(0x40A);
    vxd_control(0x01, VMH, 0, 0, 0);
    amd = pnp_node_alloc();
    amd->dn = 0x5558;
    amd->kind = PK_ACPI_I2C;
    mock_init_state = SYSSTATE_KERNEL32INITED - 1;
    state_calls = n_init_state_calls;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, amd->dn, 0, 0) == CR_SUCCESS && amd->started == 1 &&
          !poll_timer && !n_core_init && n_init_state_calls == state_calls,
          "static entry points: CONFIG_START defers below the gate without hardware or a state query");
    fire_batch();
    timeouts = n_set_timeout;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, amd->dn, 0, 0) == CR_SUCCESS && n_set_timeout == timeouts,
          "static wait: a new request shares the existing one-second timeout");
    mock_init_state = SYSSTATE_KERNEL32INITED;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, amd->dn, 0, 0) == CR_SUCCESS &&
          !n_core_init && !poll_timer, "static entry points: Appy-only even after the threshold is reached");
    vxd_cmconfig(DDK_CONFIG_STOP, 0, amd->dn, 0, 0);
    check(!amd->started && batch_timer && batch_core_start == BATCH_BOOT,
          "static cancellation: STOP leaves the independent boot request");
    mock_page_fail = 1;
    fire_batch();
    check(!n_core_init && !batch_pending() && !batch_timer,
          "static core failure: failed boot completes its request");

    mock_init_state = SYSSTATE_KERNEL32INITED - 1;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, amd->dn, 0, 0) == CR_SUCCESS && amd->started == 1,
          "static firmware: CM accepts a deferred start");
    vxd_cmconfig(DDK_CONFIG_STOP, 0, amd->dn, 0, 0);
    timeouts = n_set_timeout;
    fire_batch();
    check(!batch_timer && !batch_pending() && !n_core_init && !amd->started &&
          n_set_timeout == timeouts, "static firmware: stopping the sole requester cancels the wait");

    vxd_cmconfig(DDK_CONFIG_START, 0, amd->dn, 0, 0);
    mock_init_state = SYSSTATE_KERNEL32INITED;
    fire_batch();
    mock_page_fail = 0;
    check(!amd->started && !batch_timer && !vxd_core_up() &&
          n_private_problem == 1 && last_problem_dn == amd->dn,
          "static firmware: failed core startup clears the start and signals CM");

    check(vxd_cmconfig(DDK_CONFIG_START, 0, amd->dn, 0, 0) == CR_SUCCESS && batch_timer,
          "static shutdown: a firmware start is pending before PRESHUTDOWN");
    vxd_cmconfig(CONFIG_PRESHUTDOWN, 0, amd->dn, 0, 0);
    fire_batch();
    check(vxd_cmconfig(DDK_CONFIG_START, 0, amd->dn, 0, 0) == CR_FAILURE &&
          vxd_core_start_pnp() == -1 && !batch_timer && !n_core_init,
          "static shutdown: firmware starts refuse to queue or start the core");
    vxd_control(0x06, VMH, 0, 0, 0);
}


static void test_probe_system_vm(void)
{
    struct pnode *p;

    pnp_init();
    reopen_test_image();
    core_up = started = poll_timer = 0;
    winsys_checked = 0;
    cb = &cb_storage;
    memset(cb, 0, sizeof(*cb));
    cb->magic = WIN_MAGIC;
    mock_init_state = 0;
    mock_mouse_selection = "platmou.drv";
    mock_other_vm = mock_winsys = 1;
    n_dos_probes = 0;
    check(vxd_coexist_check() == -1 && !n_dos_probes,
          "coexistence: defers an unverified DOS probe from another VM");
    mock_winusb = 1;
    check(vxd_coexist_check() == 0 && !n_dos_probes && (cb->opts & OPT_NOI2C),
          "coexistence: finds a WINUSB VxD even when the DOS probe cannot run");
    mock_winusb = 0;
    cb->opts = cb->opts2 = 0;
    p = pnp_node_alloc();
    p->kind = PK_PCI;
    strcpy(p->id, "PCI\\VEN_8086&DEV_1234");
    p->dn = 0x5656;
    check(vxd_cmconfig(DDK_CONFIG_START, 0, p->dn, 0, 0) == CR_SUCCESS, "coexistence: PCI start queues a batch");
    fire_batch_timeout();
    check(batch_vm_event && mock_event_vm == VMH && !core_up && !n_dos_probes,
          "coexistence: PCI batch defers hardware until it runs in the system VM");
    check(vxd_control(0x1C, VMH, 0, 0, 0) == 1, "unload: preserves the queued system VM batch");
    mock_other_vm = 0;
    dispatch_batch();
    check(core_up && !batch_vm_event && n_dos_probes == 1 && !mock_v86_nest && (cb->opts2 & OPT2_NOPS2) &&
          (cb->opts & OPT_NOI2C), "coexistence: system VM batch finds the V86 WINUSB responder and unwinds");
    mock_winsys = 0;
    memset(cb, 0, sizeof(*cb));
    check(vxd_coexist_check() == 0 && n_dos_probes == 2 && !(cb->opts & OPT_NOI2C),
          "coexistence: a new system VM probe refreshes the cached result");
    mock_winsys = 1;
    mock_other_vm = 1;
    check(vxd_coexist_check() == 0 && n_dos_probes == 2 && !(cb->opts & OPT_NOI2C),
          "coexistence: a non-system VM uses the last checked DOS result");
}

static void test_amd_dynamic_start(void)
{
    u32 dn = 0x7220;
    int init = n_core_init, pci = n_pci_started;
    bss_pending = 0;                /* the dynamic loader has initialized the VxD */
    pnp_init();
    reopen_test_image();
    core_up = started = poll_timer = poll_suspended = poll_transition = 0;
    cb = &cb_storage;
    memset(cb, 0, sizeof(*cb));
    cb->magic = WIN_MAGIC;
    mock_winsys = winsys_checked = 0;
    check(pkg_devnode_kind("ACPI\\80860F41\\1") == PK_ACPI_I2C && pkg_devnode_kind("ACPI\\INT33C2\\0") == PK_ACPI_I2C &&
          pkg_devnode_kind("ACPI\\80865AAC\\1") == PK_ACPI_I2C && !pkg_devnode_kind("ACPI\\80865AAE\\1") &&
          !pkg_devnode_kind("ACPI\\INT33C21\\0") && !pkg_devnode_kind("PCI\\INT33C2\\0"),
          "I2C: the Intel controllers that public sources name by an ACPI id, and no other");
    mock_new_id = "ACPI\\AMDI0010\\0";
    mock_other_vm = 1;
    check(pnp_new_devnode(dn, 0) == CR_SUCCESS && vxd_cmconfig(DDK_CONFIG_START, 0, dn, 0, 0) == CR_SUCCESS &&
          batch_timer && n_core_init == init, "I2C: AMD-only dynamic start queues core initialization");
    fire_batch_timeout();
    check(batch_vm_event && mock_event_vm == VMH && n_core_init == init,
          "I2C: AMD-only dynamic start waits for the system VM");
    mock_other_vm = 0;
    fail_appy = thk_batch_appy;
    mock_timeout_fail = 1;
    dispatch_batch();
    check(!vxd_core_up() && !batch_timer && !batch_vm_event && pnp_node_by_dn(dn)->started == 1,
          "cold start: Appy and replacement timeout failure leave AMD start pending");
    fail_appy = NULL;
    mock_timeout_fail = 0;
    vxd_control(0x09, VMH, 0, 0, 0);
    check(batch_timer, "cold start: the next VM callback rearms the accepted start");

    mock_priority_fail = mock_timeout_fail = 1;
    fire_batch_timeout();
    check(!vxd_core_up() && !batch_timer && !batch_vm_event && pnp_node_by_dn(dn)->started == 1,
          "cold start: losing the priority event and its timeout also leaves AMD pending");
    mock_priority_fail = mock_timeout_fail = 0;
    vxd_cmconfig(DDK_CONFIG_TEST, DDK_TEST_CAN_STOP, dn, 0, 0);
    check(batch_timer, "cold start: a CM callback also rearms the accepted start");
    mock_init_state = SYSSTATE_KERNEL32INITED - 1;
    mock_system_root = "C:\\WINDOWS";
    strcpy(mock_sysini, "[boot]\r\nmouse.drv=platmou.drv\r\n");
    n_sysini = strlen(mock_sysini);
    fire_batch();
    mock_init_state = 0;
    mock_system_root = NULL;
    check(vxd_core_up() && n_core_init == init + 1 && n_pci_started == pci && !pnp_node_by_dn(dn)->started,
          "I2C: AMD dynamic start ignores the bootstrap gate and hands over no PCI function");
    vxd_cmconfig(DDK_CONFIG_REMOVE, 0, dn, 0, 0);
    check(vxd_core_up() && !pnp_node_by_dn(dn), "I2C: removing an AMD devnode leaves the core up");

    cancel_poll_timer();
    core_up = started = 0;
    pnp_new_devnode(dn, 0);
    vxd_cmconfig(DDK_CONFIG_START, 0, dn, 0, 0);
    vxd_cmconfig(DDK_CONFIG_STOP, 0, dn, 0, 0);
    fire_batch();
    check(!core_up && !pnp_node_by_dn(dn)->started,
          "I2C: stopping a queued AMD devnode cancels core startup");

    vxd_cmconfig(DDK_CONFIG_START, 0, dn, 0, 0);
    mock_gone_pci = dn;
    fire_batch();
    check(!core_up && !pnp_node_by_dn(dn), "I2C: a vanished AMD trigger cannot start the core");
    mock_gone_pci = 0;

    pnp_new_devnode(dn, 0);
    vxd_cmconfig(DDK_CONFIG_START, 0, dn, 0, 0);
    mock_poll_fail = 1;
    n_private_problem = 0;
    fire_batch();
    check(!core_up && n_private_problem == 1 && last_problem_dn == dn && !pnp_node_by_dn(dn)->started,
          "I2C: an AMD trigger reports core startup failure to CM");
    mock_poll_fail = 0;

    vxd_cmconfig(DDK_CONFIG_START, 0, dn, 0, 0);
    mock_new_id = "PCI\\VEN_8086&DEV_1234\\BUS_00&DEV_15&FUNC_00";
    pnp_new_devnode(dn + 1, 0);
    vxd_cmconfig(DDK_CONFIG_START, 0, dn + 1, 0, 0);
    mock_pci_reject = 1;
    n_private_problem = 0;
    fire_batch();
    check(vxd_core_up() && n_private_problem == 1 && last_problem_dn == dn + 1 && !pnp_node_by_dn(dn)->started,
          "I2C: unrelated PCI rejection leaves the AMD core start satisfied");
    mock_pci_reject = 0;
    mock_new_id = NULL;
}

static void test_pci_start_revoked(void)
{
    struct pnode *p;
    int sw_stops = pci_sw_stops[0], hw_stops = pci_hw_stops[0];
    int starts = pci_starts[0];

    pnp_init();
    reopen_test_image();
    core_up = started = poll_timer = 1;
    mock_i2c = 1;
    pci_result[0] = 0;  /* success with no HID child still attaches a controller */
    p = pnp_node_alloc();
    p->kind = PK_PCI;
    p->bdf = 0xA8;
    p->dn = mock_start_cm_dn = 0x7574;
    strcpy(p->id, "PCI\\VEN_8086&DEV_1234");
    mock_pci_window[0] = mock_pci_bar[0] = 0xF1201000UL;
    mock_start_cm_func = DDK_CONFIG_STOP;
    mock_start_cm_restart = 1;
    vxd_cmconfig(DDK_CONFIG_START, 0, p->dn, 0, 0);
    fire_batch();
    /* The notification stops the unpublished owner. The mock still reports
       success, so the batch also runs its software-stop safety net. */
    check(p->started == 1 && !p->window && !pci_live[0] && batch_timer &&
          pci_starts[0] == starts + 1 && pci_sw_stops[0] == sw_stops + 2,
          "PCI batch: STOP inside start retires the attachment and preserves a new START");
    mock_start_cm_restart = 0;
    fire_batch();
    check(p->started == 2 && pci_live[0] && pci_starts[0] == starts + 2,
          "PCI batch: fresh START gets its own handover");
    vxd_cmconfig(DDK_CONFIG_STOP, 0, p->dn, 0, 0);

    pci_result[0] = 1;
    mock_start_cm_func = DDK_CONFIG_REMOVE;
    vxd_cmconfig(DDK_CONFIG_START, 0, p->dn, 0, 0);
    fire_batch();
    check(!p->dn && !p->started && !pci_live[0] &&
          pci_sw_stops[0] == sw_stops + 4 && pci_hw_stops[0] == hw_stops + 1,
          "PCI batch: REMOVE inside start retires the original BDF in software");
    mock_i2c = 0;
    pnp_init();
    reopen_test_image();
}

static void test_apm_abi_and_poll_validation(void)
{
    struct pnode *p;
    int gone_stops, polls;
    pnp_init();
    reopen_test_image();
    pnp_active = core_up = started = poll_timer = 1;
    ev_pending = 0;
    mock_other_vm = i2c_busy = 0;
    mock_i2c = pci_result[0] = 1;
    p = pnp_node_alloc();
    p->dn = 0x7575;
    p->kind = PK_PCI;
    p->bdf = 0xA8;
    strcpy(p->id, "PCI\\VEN_8086&DEV_1234");
    mock_pci_window[0] = p->window = 0xF1201000UL;
    mock_pci_bar[0] = 0xF1201000UL;

    mock_version = 0x0400;
    p->started = 2;
    vxd_cmconfig(DDK_CONFIG_APM, DDK95_TEST_SUSPEND | DDK95_APM_UI, p->dn, 0, 0);
    check(p->started == 2 && !p->apm_parked && !batch_timer, "APM 95: a suspend query leaves the owner active");
    vxd_cmconfig(DDK_CONFIG_APM, DDK95_SUSPEND_OK | DDK95_APM_UI, p->dn, 0, 0);
    check(p->apm_parked && !p->started && !batch_timer, "APM 95: suspend-success parks without queuing hardware");
    vxd_cmconfig(DDK_CONFIG_APM, DDK95_RESUME_STANDBY | DDK95_APM_UI, p->dn, 0, 0);
    check(!p->apm_parked && p->started == 1 && batch_timer, "APM 95: flagged standby resume schedules restart");

    mock_version = 0x040A;
    p->started = 2;
    batch_timer = 0;
    vxd_cmconfig(DDK_CONFIG_APM, DDK98_QUERY_D3 | DDK98_ARM_WAKEUP, p->dn, 0, 0);
    check(p->started == 2 && !p->apm_parked && !batch_timer, "APM 98: a wake-enabled D3 query leaves the owner active");
    vxd_cmconfig(DDK_CONFIG_APM, DDK98_SET_D1 | DDK98_SUSPEND_LOCKED, p->dn, 0, 0);
    check(p->apm_parked && !p->started && !batch_timer, "APM 98: flagged SET_D1 parks the owner");
    mock_version = 0x045A;
    p->started = 2;
    vxd_cmconfig(DDK_CONFIG_APM, DDK98_SET_D2, p->dn, 0, 0);
    check(p->apm_parked && !p->started && !batch_timer, "APM ME: bare SET_D2 cannot start the owner");
    vxd_cmconfig(DDK_CONFIG_APM, DDK98_RESUME_D0 | DDK98_APM_CRITICAL, p->dn, 0, 0);
    check(p->started == 1 && batch_timer, "APM ME: flagged RESUME_D0 queues a fresh handover");
    fire_batch_timeout();
    check(p->started == 1 && batch_priority && !batch_appy, "APM: the timeout queues the priority event alone");
    dispatch_batch();
    check(p->started == 2 && p->window == mock_pci_bar[0], "APM: the callable event opens the new owner");

    plat_kick();
    dispatch_events();
    {
        int i, allocs = n_cm_alloc, core_polls = n_core_poll;
        for (i = 0; i < 15; i++) {
            plat_kick();
            dispatch_events();
        }
        check(n_cm_alloc == allocs && n_core_poll == core_polls + 15 && !owner_polls,
              "I2C poll: natural counter expiry keeps every core poll");
        plat_kick();
        dispatch_events();
        check(n_cm_alloc == allocs + 1, "I2C poll: the sixteenth poll checks mapped resources");
    }

    polls = n_core_poll;
    mock_config_during_status = p->dn;
    vxd_cmconfig(DDK_CONFIG_TEST, DDK_TEST_CAN_STOP, p->dn, 0, 0);
    plat_kick();
    dispatch_events();
    check(n_core_poll == polls && !owner_polls,
          "I2C poll: a CONFIG callback during validation defers the core poll");
    plat_kick();
    dispatch_events();
    check(n_core_poll == polls + 1 && owner_polls,
          "I2C poll: the next full validation resumes core polling");

    gone_stops = pci_sw_stops[0];
    polls = n_core_poll;
    mock_pci_window[0] += 0x1000;
    vxd_cmconfig(DDK_CONFIG_TEST, DDK_TEST_CAN_STOP, p->dn, 0, 0);
    expect_pci_retired = 1;
    plat_kick();
    dispatch_events();
    check(pci_sw_stops[0] == gone_stops + 1 && !p->window && n_core_poll == polls + 1,
          "I2C poll: a CONFIG callback forces validation of a changed allocation before the next poll");
    p->started = 2;
    p->window = mock_pci_bar[0];
    pci_live[0] = 1;
    mock_gone_pci = p->dn;
    vxd_cmconfig(DDK_CONFIG_TEST, DDK_TEST_CAN_STOP, p->dn, 0, 0);
    plat_kick();
    dispatch_events();
    check(!p->dn && pci_sw_stops[0] == gone_stops + 2,
          "I2C poll: a vanished mapped devnode is retired at validation");
    check(!polled_stale_pci, "I2C poll: the core never receives a stale PCI owner after CONFIG");

    expect_pci_retired = 0;
    mock_gone_pci = mock_i2c = 0;
    mock_version = 0x0400;
    pnp_init();
    reopen_test_image();
}

static void test_deferred_event_failures(void)
{
    struct pnode *p;
    int polls = n_core_poll;
    pnp_init();
    reopen_test_image();
    mock_version = 0x045A;
    started = core_up = poll_timer = 1;
    poll_transition = 0;
    ev_pending = 0;
    mock_priority_fail = 1;
    check(!queue_poll() && !ev_pending,
          "event: a failed priority allocation does not leave a pending poll");
    mock_priority_fail = 0;
    fail_appy = thk_poll_appy;
    mock_timeout_fail = 1;
    fire_timer();
    dispatch_events();
    check(poll_deferred && !poll_timer && !ev_pending && n_core_poll == polls,
          "event: ME Appy and timer failures leave a deferred poll");
    fail_appy = NULL;
    mock_timeout_fail = 0;
    vxd_retry_poll();
    dispatch_events();
    check(!poll_deferred && poll_timer && n_core_poll == polls + 1,
          "event: a deferred Appy poll can be retried");
    started = poll_timer = 0;
    polls = n_set_timeout;
    run_poll();
    check(n_set_timeout == polls, "event: stale Appy work cannot rearm a stopped core");

    p = pnp_node_alloc();
    p->dn = 0x7578;
    p->kind = PK_PCI;
    p->started = 1;
    check(batch_schedule(p), "exit: batch timer queues");
    fire_batch_timeout();
    check(batch_priority && batch_vm_event, "exit: batch owns a priority event");
    pnp_exit();
    check(!batch_priority && !pnp_batch_vm_pending(), "exit: cancels the pending priority event");

    pnp_init();
    reopen_test_image();
    p = pnp_node_alloc();
    p->dn = 0x7579;
    p->kind = PK_PCI;
    p->started = 1;
    batch_schedule(p);
    fire_batch_timeout();
    batch_priority = 0;
    vxd_dispatch_batch();
    fire_batch_timeout();       /* stale timeout cannot replace an outstanding Appy handle */
    check(batch_appy && !batch_priority && batch_is_appy, "event: timeout preserves a live batch Appy handle");
    pnp_exit();
    check(!batch_appy && !pnp_batch_vm_pending(), "exit: cancels the PnP batch Appy event");
    mock_version = 0x0400;
    pnp_init();
    reopen_test_image();
}

static void test_no_tsc(void)
{
    core_up = started = poll_timer = poll_transition = poll_suspended = 0;
    cb = &cb_storage;
    memset(cb, 0, sizeof(*cb));
    cb->magic = WIN_MAGIC;
    cb->tsc_khz = 1000000;           /* a handover value cannot override CPUID */
    mock_rdtsc = 0;
    tsc_per_us = tsc_per_ms = 0;
    mock_tsc = 0;
    check(vxd_core_start_pnp() == 0 && !tsc_per_ms && !mock_rdtsc,
          "486: startup skips RDTSC even with a DOS calibration value");
    plat_ms();
    plat_udelay(1);
    check(!mock_rdtsc, "486: time and delays use the fallbacks");
    mock_tsc = 1;
}

#endif

/* Invoke the register ABI through addresses taken from the assembled DDB. */
extern const struct i2c_bus_if *call_plat_bus(u32 entry);
#pragma aux call_plat_bus = "call eax" parm [eax] value [eax]

/* Capture the real register and flag state on both sides of a service call.
   The stack argument is for the cdecl arrival thunk; the PLAT service ignores it. */
struct service_frame { u32 edi, esi, ebp, esp, ebx, edx, ecx, eax, flags; };
extern void capture_service(u32 entry, u32 arg, struct service_frame *frames);
#pragma aux capture_service = "stc" "pushfd" "pushad" "push edx" "call eax" \
    "lea esp, [esp+4]" "pushfd" "pushad" \
    "mov edi, [esp+36]" "mov esi, esp" "mov ecx, 18" "cld" "rep movsd" \
    "add esp, 36" "popad" "popfd" \
    parm [eax] [edx] [edi]

static int service_state_preserved(const struct service_frame *frames, u32 eax)
{
    struct service_frame before = frames[1];
    before.esp -= sizeof(before);
    before.eax = eax;
    return !memcmp(&frames[0], &before, sizeof(before));
}

#ifdef WIN9X
void __cdecl mock_plat_arrived(const u32 *ddb)
{
    const u32 *services;
    struct service_frame frames[2];
    const struct i2c_bus_if *bus;
    int total = -1, complete = -1;
    n_plat_arrivals++;
    check(ddb == WINCORE_DDB, "PLAT arrival: EAX supplies the PLAT DDB");
    if (ddb != WINCORE_DDB) return;
    services = (const u32 *)ddb[DDB_SERVICES];
    capture_service(services[PLAT_GET_BUS_INTERFACE], 0, frames);
    bus = (const struct i2c_bus_if *)frames[0].eax;
    check(bus == i2cif_get() && !vxd_core_up(),
          "PLAT arrival: winhid obtains the bus table before the core starts");
    check(service_state_preserved(frames, (u32)i2cif_get()),
          "PLAT arrival: bus service preserves registers except EAX and preserves flags");
    if (bus == i2cif_get()) {
        bus->inventory(NULL, 0, I2C_OWN_ALL, &total, &complete);
        check(total == 0 && complete == 0, "PLAT arrival: inventory is empty and incomplete");
    }
}

#endif

extern int call_plat_control(u32 entry, u32 msg, u32 vm, u32 signature,
                             u32 initial_esi, struct service_frame *frames);
#pragma aux call_plat_control = "stc" "pushfd" "pushad" "call edi" "pushfd" "pushad" \
    "mov edi, [esp+60]" "mov esi, esp" "mov ecx, 18" "cld" "rep movsd" \
    "popad" "popfd" "lea esp, [esp+36]" "setc al" "movzx eax, al" \
    parm [edi] [eax] [ebx] [edx] [esi] [ecx] value [eax]

static int control_ignored(u32 control, u32 message, u32 signature, u32 esi)
{
    struct service_frame frames[2];
    if (call_plat_control(control, message, VMH, signature, esi, frames)) return 0;
    frames[0].flags = frames[1].flags;  /* The control ABI specifies carry only. */
    return service_state_preserved(frames, message);
}

static void check_discovered_bus(const struct i2c_bus_if *bus)
{
    const struct i2c_bus_if_v2 *v2 = (const struct i2c_bus_if_v2 *)bus;
    static const struct i2c_client unregistered;
    PLAT_I2C_FLAT_ACQUIRE_REPLY reply;

    check(bus && bus->size == 84 + 8 * PLAT_ACPI_IDENT_ENABLED && bus->version == I2C_IF_VERSION,
          "I discovered flat object has the complete extent");
    if (!bus || bus->size != 84 + 8 * PLAT_ACPI_IDENT_ENABLED) return;
    check(v2->logical_acquire && v2->target_inventory && v2->target_open &&
          v2->target_close && v2->target_xfer && v2->target_gpio &&
          v2->target_evaluate && v2->target_poll && v2->target_state &&
          v2->target_attached, "I discovery publishes all ten suffix slots");
    if (!v2->logical_acquire) return;
    memset(&reply, 0xff, sizeof(reply));
    check(v2->logical_acquire(&unregistered, &reply) == PLAT_I2C_NOT_READY &&
          !reply.Size && !reply.Version && !reply.Bus && !reply.Drop,
          "I discovered acquisition slot clears an unregistered reply");
}

static void call_ddb_api(unsigned slot, u32 vm, struct crs *c)
{
    call_vm_callback((void *)WINCORE_DDB[slot], vm, c, 0x12345678);
}

static void test_plat_services(void)
{
    const u32 *services = (const u32 *)WINCORE_DDB[DDB_SERVICES];
    u32 control = WINCORE_DDB[DDB_CONTROL];
    struct service_frame frames[2];
    unsigned fn;
    check(services && WINCORE_DDB[DDB_SERVICE_COUNT] == 2, "PLAT DDB: two entries");
    if (!services || WINCORE_DDB[DDB_SERVICE_COUNT] != 2) return;
    fakecrs.eax = 0xCAFE0000;
    fakecrs.ebx = 0x89ABCDEF;
    fakecrs.ecx = 0xFEDCBA98;
    fakecrs.eflags = 0x203;
    call_ddb_api(DDB_PM, VMH, &fakecrs);
    check(fakecrs.eax == PLAT_IMAGE_VERSION && fakecrs.ebx == (u32)vxd_core_up() &&
          fakecrs.ecx == PLAT_BUILD_CAPS && !(fakecrs.eflags & 1),
          "PLAT PM version: returns version, core state and per-image capabilities");
    for (fn = 1; fn <= 4; fn++) {
        fakecrs.eax = fn;
        fakecrs.eflags = 0x202;
        call_ddb_api(DDB_PM, VMH, &fakecrs);
        check(fakecrs.eax == 0xFFFF && fakecrs.eflags == 0x203,
              "client-free PM functions 1 through 4: FFFFh with carry");
    }
    capture_service(services[PLAT_GET_VERSION], 0, frames);
    check(frames[0].eax == PLAT_IMAGE_VERSION && frames[0].ecx == PLAT_BUILD_CAPS &&
          (frames[0].ecx & PLAT_CAP_BUS) && !(frames[0].flags & 1),
          "PLAT version: version and capability flags with carry clear");
#ifdef WIN9X
    check(frames[0].eax == 0x0122, "PLAT.VXD service 0 returns 0122h");
#else
    check(frames[0].eax == 0x0123, "PLAT.386 service 0 returns 0123h");
#endif
    check(frames[0].ecx == (0x80000002UL | PLAT_SUFFIX_CAP | PLAT_IDENT_CAP),
          "PLAT_Get_Version clears bit 4 and keeps VALID and BUS");
    {
        struct wincb dos_cb, *saved = cb;
        cb = NULL;
        check(!vxd_standalone_cb("") && cb && cb->version == PLAT_IMAGE_VERSION &&
              cb->caps == (0x80000002UL | PLAT_SUFFIX_CAP | PLAT_IDENT_CAP),
              "client-free standalone block: per-image version and word");
        vmm_heap_free(owned_cb);
        owned_cb = NULL;
        standalone = 0;
        memset(&dos_cb, 0, sizeof(dos_cb));
        dos_cb.version = 0x0456;
        dos_cb.caps = 0x8000001FUL;
        cb = &dos_cb;
        check(!vxd_standalone_cb("") && cb == &dos_cb &&
              cb->version == 0x0456 && cb->caps == 0x8000001FUL,
              "VxD preserves both DOS-backed control block markers");
        cb = saved;
    }
    sysvm = 0;
    bss_pending = 1;
    check(!call_plat_bus(services[PLAT_GET_BUS_INTERFACE]), "PLAT bus: unavailable before image init");
    fakecrs.eax = PLAT_API_GET_BUS_TABLE;
    fakecrs.edx = 0x12345678;
    fakecrs.ecx = 0x87654321;
    call_ddb_api(DDB_V86, VMH, &fakecrs);
    check(fakecrs.eax == 0xFFFF && !fakecrs.edx && fakecrs.ecx == 0x87654321,
          "PLAT V86 bus: unavailable before image init");
    mock_version = 0x030A;
    check(control_ignored(control, PLAT_QUERY_MSG, PLAT_QUERY_SIG, 1),
          "PLAT query: uninitialized image ignores the message");

    check(!call_plat_control(control, 0x00, VMH, 0, 0, frames) && !vxd_core_up(),
          "PLAT bus: critical init initializes the image with a cold core");
    check_discovered_bus(call_plat_bus(services[PLAT_GET_BUS_INTERFACE]));
    check(call_plat_bus(services[PLAT_GET_BUS_INTERFACE]) == i2cif_get() &&
          i2cif_get()->size == (84 + 8 * PLAT_ACPI_IDENT_ENABLED) && i2cif_get()->version == I2C_IF_VERSION,
          "PLAT bus: returns the versioned table");
    fakecrs.eax = PLAT_API_GET_BUS_TABLE;
    call_ddb_api(DDB_V86, VMH, &fakecrs);
    check(!fakecrs.eax && fakecrs.edx == (u32)i2cif_get() && fakecrs.ecx == PLAT_QUERY_SIG,
          "PLAT V86 bus: returns the table and signature with a cold core");
    if (!fakecrs.eax && fakecrs.ecx == PLAT_QUERY_SIG)
        check_discovered_bus((const struct i2c_bus_if *)fakecrs.edx);
    fakecrs.eax = PLAT_API_GET_BUS_TABLE;
    fakecrs.edx = 0x12345678;
    fakecrs.ecx = 0x87654321;
    call_ddb_api(DDB_V86, VMH + 0x1000, &fakecrs);
    check(fakecrs.eax == 0xFFFF && !fakecrs.edx && fakecrs.ecx == 0x87654321,
          "PLAT V86 bus: rejects a DOS box VM and preserves ECX");
    fakecrs.eax = PLAT_API_GET_BUS_TABLE + 1;
    fakecrs.edx = 0x12345678;
    call_ddb_api(DDB_V86, VMH, &fakecrs);
    check(fakecrs.eax == 0xFFFF && fakecrs.edx == 0x12345678 && fakecrs.ecx == 0x87654321,
          "PLAT V86 bus: unknown function preserves EDX and ECX");
    mock_version = 0x0300;
    check(control_ignored(control, PLAT_QUERY_MSG, PLAT_QUERY_SIG, 0),
          "PLAT query: 3.0 clears carry and preserves registers");
    mock_version = 0x030A;
    check(control_ignored(control, PLAT_QUERY_MSG, PLAT_QUERY_SIG, 0),
          "PLAT query: 3.1 clears carry and preserves registers");
    check(control_ignored(control, PLAT_QUERY_MSG, 0, 0),
          "PLAT query: ignores the message with zero signature");
    check(control_ignored(control, PLAT_QUERY_MSG, PLAT_QUERY_SIG ^ 1, 1),
          "PLAT query: ignores the message with alternate signature");
    check(control_ignored(control, PLAT_QUERY_MSG + 1, PLAT_QUERY_SIG, 1),
          "PLAT query: ignores the adjacent control number");
    mock_version = 0x0400;
    check(control_ignored(control, PLAT_QUERY_MSG, PLAT_QUERY_SIG, 0),
          "PLAT query: 9x clears carry and preserves registers");
}

/* WINUSB.SYS is told from RDCUDOS.SYS and RDCUWAPI.COM, which give its answer. */
static u16 rdcusb_drvseg = 0x10;
static void rdcusb_case(const char *name, u32 magic, u16 es, u16 di, u16 cx, int stand_down,
                        const char *what)
{
    static unsigned char memory[0x112000];      /* 1 MB, the HMA and the start of a page */
    static struct wincb own;
    unsigned char *low = (unsigned char *)(((u32)memory + 0xFFF) & ~0xFFFUL);
    struct wincb *b = (struct wincb *)(low + ((u32)es << 4) + di), *saved = cb;
    u32 saved_high = cur_high;
    struct crs before;

    memset(memory, 0, sizeof(memory));
    b->magic = magic;
    b->drvseg = rdcusb_drvseg;
    memcpy(low + (rdcusb_drvseg << 4), "\xFF\xFF\xFF\xFF\xC2\x08\0\0\0\0\x01", 11);
    memcpy(low + (rdcusb_drvseg << 4) + RDCU_HDR_NAME, name, 7);
    /* the client's own ES:DI: a block that a program without ES:DI must not be judged by */
    ((struct wincb *)(low + 0x3000))->magic = WIN_MAGIC;
    ((struct wincb *)(low + 0x3000))->drvseg = rdcusb_drvseg;
    cur_high = (u32)low;
    mock_page_base = (u32)low >> 12;
    mock_d4_es = es;
    mock_d4_di = di;
    fakecrs.es = 0x300;                 /* an answer without ES:DI leaves the caller's */
    fakecrs.edi = 0;
    mock_d4_cx = cx;
    cb = &own;
    memset(cb, 0, sizeof(*cb));
    mock_winsys = 1;
    before = fakecrs;
    check(coexist_check(&fakecrs, 1) == 0 && !mock_v86_nest &&
          ((cb->opts & OPT_NOI2C) != 0) == stand_down &&
          (cb->opts2 & (OPT2_NOPS2 | OPT2_NOTP | OPT2_NOSMB)) ==
          (stand_down ? (OPT2_NOPS2 | OPT2_NOTP | OPT2_NOSMB) : 0), what);
    fakecrs = before;
    mock_winsys = 0;
    mock_d4_es = mock_d4_di = mock_d4_cx = 0;
    mock_page_base = 0;
    mock_absent_page = ~0UL;
    mock_entry_fail = 0;
    cur_high = saved_high;
    cb = saved;
}

static void test_rdcusb_answer(void)
{
    const char *mouse = mock_mouse_selection;

#ifndef WIN9X
    mock_version = 0x30A;
#endif
    mock_mouse_selection = "platmou.drv";
    rdcusb_case("RDCUSB ", WIN_MAGIC, 0x140, 0, 0, 0, "D4h answer: RDCUDOS.SYS leaves I2C on");
    rdcusb_case("RDCUSB ", WIN_MAGIC, 0x1FF, 0x24, 0, 0, "D4h answer: RDCUDOS.SYS, block at an offset");
    rdcusb_case("WINUSB ", WIN_MAGIC, 0x140, 0, 0, 1, "D4h answer: WINUSB.SYS turns I2C off");
    rdcusb_case("RDCUDX ", WIN_MAGIC, 0x140, 0, 0, 1, "D4h answer: only the whole name counts");
    rdcusb_case("RDCUSB ", 0, 0x140, 0, 0, 1, "D4h answer: not a block, taken for WINUSB.SYS");
    rdcusb_case("RDCUSB ", WIN_MAGIC, 0, 0, 0, 1, "D4h answer: no ES:DI, taken for WINUSB.SYS");
    rdcusb_case("RDCUSB ", WIN_MAGIC, 0xFFFF, 0xFFDD, 0, 1,
                "D4h answer: a block over its segment's end is not read");
    rdcusb_case("WINUSB ", 0, 0, 0, RDCU_WAPI_CX, 0, "D4h answer: RDCUWAPI.COM leaves I2C on");
    /* the last block that ends with its segment, in the HMA */
    rdcusb_case("RDCUSB ", WIN_MAGIC, 0xFFFF, 0xFFDC, 0, 0, "D4h answer: a block up to its segment's end");
    mock_absent_page = 1;
    rdcusb_case("RDCUSB ", WIN_MAGIC, 0x140, 0, 0, 1, "D4h answer: the block's page not present");
    mock_absent_page = 2;
    rdcusb_case("RDCUSB ", WIN_MAGIC, 0x1FF, 0, 0, 1, "D4h answer: the block's second page not present");
    mock_absent_page = 2;
    rdcusb_case("RDCUSB ", WIN_MAGIC, 0x1FD, 0xC, 0, 0, "D4h answer: the page after the block does not matter");
    mock_absent_page = 0;
    rdcusb_case("RDCUSB ", WIN_MAGIC, 0x140, 0, 0, 1, "D4h answer: the driver's page not present");
    rdcusb_drvseg = 0xFF;               /* its name from 0FFBh to 1000h */
    rdcusb_case("RDCUSB ", WIN_MAGIC, 0x240, 0, 0, 0, "D4h answer: the driver's name over a page's end");
    mock_absent_page = 1;
    rdcusb_case("RDCUSB ", WIN_MAGIC, 0x240, 0, 0, 1, "D4h answer: the name's last page not present");
    rdcusb_drvseg = 0x10;
    mock_entry_fail = 1;
    rdcusb_case("RDCUSB ", WIN_MAGIC, 0x140, 0, 0, 1, "D4h answer: the page table cannot be read");
    winsys_checked = winsys = 0;
    mock_mouse_selection = mouse;
}

#ifdef WIN9X
static void test_plat_arrival(void)
{
    u32 arrival[] = { (u32)mock_winhid_arrival };
    struct service_frame frames[2];
    unsigned char *name = (unsigned char *)&mock_winhid_ddb[DDB_NAME];
    memcpy(name, PLAT_WINHID_DDB_NAME, 8);
    mock_winhid_ddb[DDB_SERVICES] = (u32)arrival;
    mock_winhid_ddb[DDB_SERVICE_COUNT] = 1;
    mock_winhid = 1;
    dyn_state = DYN_NEW;
    bss_pending = 1;
    mock_plat_ddb = (u32)mock_winhid_ddb;   /* Another VxD owns the PLAT id. */
    check(vxd_control(0x1B, VMH, 0, 0, 0) == 1 && !n_winhid_lookups && !n_plat_arrivals,
          "PLAT arrival: duplicate PLAT id aborts init before notifying winhid");
    mock_plat_ddb = 0;                  /* PLAT is still absent from the VMM lookup. */
    check(!vxd_control(0x1B, VMH, 0, 0, 0) && n_winhid_lookups == 1 && n_plat_arrivals == 1,
          "PLAT arrival: first successful dynamic init calls winhid once");
    check(!vxd_control(0x1B, VMH, 0, 0, 0) && n_winhid_lookups == 1 && n_plat_arrivals == 1,
          "PLAT arrival: repeat dynamic init leaves winhid alone");
    name[7] = 'X';
    dyn_state = DYN_NEW;
    check(!vxd_control(0x1B, VMH, 0, 0, 0) && n_winhid_lookups == 2 && n_plat_arrivals == 1,
          "PLAT arrival: wrong DDB name makes no call");
    memcpy(name, PLAT_WINHID_DDB_NAME, 8);
    mock_winhid_ddb[DDB_SERVICE_COUNT] = 0;
    dyn_state = DYN_NEW;
    check(!vxd_control(0x1B, VMH, 0, 0, 0) && n_winhid_lookups == 3 && n_plat_arrivals == 1,
          "PLAT arrival: zero service count makes no call");
    mock_winhid_ddb[DDB_SERVICE_COUNT] = 1;
    arrival[0] = 0;
    dyn_state = DYN_NEW;
    check(!vxd_control(0x1B, VMH, 0, 0, 0) && n_winhid_lookups == 4 && n_plat_arrivals == 1,
          "PLAT arrival: null service entry makes no call");
    mock_winhid_ddb[DDB_SERVICES] = 0;
    dyn_state = DYN_NEW;
    check(!vxd_control(0x1B, VMH, 0, 0, 0) && n_winhid_lookups == 5 && n_plat_arrivals == 1,
          "PLAT arrival: null service table makes no call");
    mock_winhid = 0;
    dyn_state = DYN_NEW;
    check(!vxd_control(0x1B, VMH, 0, 0, 0) && n_winhid_lookups == 6 && n_plat_arrivals == 1,
          "PLAT arrival: absent winhid makes no call");

    arrival[0] = (u32)mock_winhid_arrival;
    mock_winhid_ddb[DDB_SERVICES] = (u32)arrival;
    capture_service((u32)vxd_call_plat_arrived, (u32)mock_winhid_ddb, frames);
    check(n_plat_arrivals == 2 && service_state_preserved(frames, frames[1].eax),
          "PLAT arrival: thunk restores registers and flags after winhid returns");
    mock_winhid_ddb[DDB_SERVICES] = 0;
}


static int lost_timer_injected;

/* A timeout during the Appy poll cannot rearm the timer. */
static void lose_timer_during_appy(void)
{
    int context = mock_context;

    lost_timer_injected++;
    mock_timeout_fail = 1;
    fire_timer();
    mock_timeout_fail = 0;
    mock_context = context;
    check(!poll_timer && (ev_pending & EV_POLL) && poll_appy_running,
          "lost timer: the timeout found the running reservation and lost the timer");
}

/* The system VM is too busy to dispatch either poll stage for 10 s, as
   behind a busy MS-DOS box on Windows 98 SE. The one poll reservation is
   waited for: never canceled or replaced, with no boost left behind under
   a VMM whose cancel would keep the boost. */
static void test_poll_stall(int appy_stage)
{
    unsigned tick, polls, priority_cancels, appy_cancels;
    int priorities;

    mock_systime_step = 0;
    fire_timer();
    check(poll_priority && poll_reservations == 1 && boost_ledger == 0x1000,
          "stall: one poll reservation is outstanding");
    if (appy_stage) {
        dispatch_poll_priority();
        check(poll_appy && poll_reservations == 1 && !boost_ledger,
              "stall: the priority stage ran and the Appy stage is outstanding");
    }
    priority_cancels = n_poll_priority_cancel;
    appy_cancels = n_appy_cancel;
    priorities = n_priority_event;
    polls = n_core_poll;
    for (tick = 0; tick < 10000 / timer_ms; tick++) {
        mock_systime += timer_ms;
        if (poll_timer) fire_timer();
    }
    check(n_poll_priority_cancel == priority_cancels && n_appy_cancel == appy_cancels,
          "stall: no priority event or Appy request is canceled while dispatch is stalled");
    check(n_priority_event == priorities && poll_reservations == 1 &&
          poll_reservations_max <= 1,
          "stall: the same single poll reservation stays outstanding");
    check(boost_ledger == (poll_priority ? 0x1000 : 0),
          "stall: no system VM boost is left behind");
    check(n_core_poll == polls, "stall: nothing runs while dispatch is stalled");

    /* Dispatch resumes: the waiting reservation runs at once. */
    dispatch_events();
    check(n_core_poll == polls + 1, "stall: the waiting reservation polls when dispatch resumes");
    for (tick = 0; tick < 5000 / timer_ms; tick++) {
        mock_systime += timer_ms;
        if (poll_timer) fire_timer();
        dispatch_events();
    }
    check(n_core_poll == polls + 1 + 5000 / timer_ms,
          "stall: polling continues at the timer rate after the stall");
    check(n_poll_priority_cancel == priority_cancels && n_appy_cancel == appy_cancels &&
          poll_reservations_max <= 1 && boost_ledger == (poll_priority ? 0x1000 : 0),
          "stall: no cancel, one reservation at a time and no boost leak after the stall");
    close_poll_work();
    check(!poll_appy && !poll_priority && !poll_reservations,
          "stall: close leaves no live poll work");
}

/* The VMM has taken the priority event off its queue, but the callback
   has not yet run, when timeouts fire. No cancel may reach that handle. */
static void test_poll_dequeue_race(void)
{
    unsigned tick, polls, priority_cancels;
    u32 ref;

    mock_systime_step = 0;
    fire_timer();
    check(poll_priority && poll_vm_event, "dequeue race: a priority event is outstanding");
    ref = poll_priority_ref;
    priority_cancels = n_poll_priority_cancel;
    polls = n_core_poll;
    /* Dequeued by the VMM; the callback has not been entered. */
    poll_priority = 0;
    poll_reservations--;
    poll_reservations_max = 0;
    for (tick = 0; tick < 10000 / timer_ms; tick++) {
        mock_systime += timer_ms;
        if (poll_timer) fire_timer();
    }
    check(n_poll_priority_cancel == priority_cancels && !n_timeout_priority_cancel &&
          !poll_priority && poll_generation == ref && !poll_reservations,
          "dequeue race: no cancel and no replacement for a dequeued priority event");
    mock_context = 2;
    vxd_dispatch_poll(ref);
    mock_context = 0;
    boost_ledger -= 0x1000;    /* the boost ends when the callback returns */
    check(poll_appy && poll_appy_ref == ref && poll_reservations == 1 && !boost_ledger,
          "dequeue race: the late callback submits its Appy stage");
    dispatch_events();
    check(n_core_poll == polls + 1 && poll_reservations_max <= 1 &&
          boost_ledger == (poll_priority ? 0x1000 : 0),
          "dequeue race: the late reservation polls with one reservation and no boost left");
    close_poll_work();
    check(!poll_reservations && !boost_ledger, "dequeue race: close leaves no reservation or boost");
}

static u32 control(u32 msg)
{
    int context = mock_context;
    u32 result;

    mock_context = 5;
    if (msg == 0x32) appy_closed = 1;
    result = vxd_control(msg, VMH, 0, control_esi, 0);
    mock_context = context;
    return result;
}

static void test_client_free_poll(const char *scenario)
{
    unsigned calls;

    dyn_state = DYN_NEW;
    bss_pending = 1;
    check(!vxd_control(0x1B, VMH, 0, 0, 0), "poll fixture: dynamic init");
    check(!vxd_core_start_pnp() && poll_timer, "poll fixture: core startup arms timer");
    if (!strncmp(scenario, "poll-deferred-", 14)) {
        /* The timer cannot be armed and SHELL refuses the Appy request with
           no level pending: polling waits in poll_deferred until a control
           message brings it back. */
        int critical = !strcmp(scenario + 14, "critical");
        int power = critical || !strcmp(scenario + 14, "power");
        mock_systime_step = 0;
        cancel_poll_timer();
        fire_timer();
        cancel_poll_timer();
        mock_timeout_fail = 1;
        fail_appy = thk_poll_appy;
        dispatch_poll_priority();
        mock_timeout_fail = 0;
        fail_appy = NULL;
        check(started && !poll_timer && !ev_pending && poll_deferred,
              "deferred: polling waits with no timer and no reservation");
        calls = n_core_poll;
        if (power) {
            control_esi = 1;    /* PWR_SUSPENDREQUEST */
            control(0x1A);
            check(!ev_pending, "deferred: a suspend request does not restart polling");
            control_esi = critical ? 3 : 2;    /* PWR_CRITICALRESUME, PWR_SUSPENDRESUME */
            control(0x1A);
            control_esi = 0;
        } else control(0x31);
        check(poll_priority && (ev_pending & EV_POLL),
              power ? "deferred: Power_Event resume queues a poll" :
                      "deferred: Kernel32_Initialized queues a poll");
        dispatch_events();
        check(n_core_poll == calls + 1 && poll_timer && !poll_deferred,
              "deferred: the poll runs and rearms the timer");
    } else if (!strncmp(scenario, "poll-close-", 11)) {
        int appy_stage = !strcmp(scenario + 11, "appy");
        unsigned priority_cancels, appy_cancels;
        fire_timer();
        if (appy_stage) dispatch_poll_priority();
        check(appy_stage ? poll_appy && !poll_priority : poll_priority && !poll_appy,
              "close: a poll reservation is outstanding at System_Exit");
        priority_cancels = n_poll_priority_cancel;
        appy_cancels = n_appy_cancel;
        control(0x05);
        check(n_poll_priority_cancel == priority_cancels + !appy_stage &&
              n_appy_cancel == appy_cancels + appy_stage && !poll_appy && !poll_priority &&
              !poll_reservations && !n_timeout_priority_cancel,
              "close: System_Exit cancels the outstanding poll stage once");
        calls = n_core_poll;
        dispatch_events();
        check(n_core_poll == calls, "close: no poll callback runs after System_Exit");
        control(0x06);
    } else if (!strcmp(scenario, "exit-stalled-appy")) {
        static const struct i2c_client client = { NULL, NULL, NULL, NULL, NULL };
        const struct i2c_bus_if *bus = i2cif_get();
        unsigned cancels = n_appy_cancel;
        u32 timer, event;

        fire_timer();
        dispatch_poll_priority();
        started = 0;
        timer = poll_timer;
        event = poll_appy_event;
        check(timer && event && poll_appy && (ev_pending & EV_POLL),
              "dynamic exit: stopped polling has a timer and a queued Appy request");
        restore_event = shell_appy_event(thk_restore_appy, 0);
        check(restore_event == APPY_RESTORE && control(0x1C) == 1 &&
              poll_appy_event == event && poll_appy && poll_timer == timer &&
              (ev_pending & EV_POLL) && core_up && n_appy_cancel == cancels,
              "dynamic exit: pending registry restore veto preserves polling");
        if (restore_appy) {
            restore_appy(0);
            restore_appy = NULL;
        }
        check(restore_complete && !restore_event, "dynamic exit: restore Appy drains");
        check(bus && !bus->addref(I2C_IF_IMAGE, &client),
              "dynamic exit: client holds an image reference");
        check(control(0x1C) == 1 && poll_appy_event == event && poll_appy &&
              poll_timer == timer && (ev_pending & EV_POLL) &&
              core_up && n_appy_cancel == cancels,
              "dynamic exit: held image reference veto preserves polling");
        if (bus) bus->release(I2C_IF_IMAGE, &client);
        check(!control(0x1C) && dyn_state == DYN_NEW && !core_up && !poll_timer &&
              !ev_pending && !poll_appy && !poll_appy_event && !poll_reservations &&
              n_appy_cancel == cancels + 1,
              "dynamic exit: retry cancels stalled polling and unloads");
    } else if (!strncmp(scenario, "poll-stall-", 11)) {
        if (!strcmp(scenario + 11, "race")) test_poll_dequeue_race();
        else test_poll_stall(strstr(scenario, "-appy") != NULL);
    } else if (!strcmp(scenario, "poll-lost-timer")) {
        fire_timer();
        dispatch_poll_priority();
        check(poll_appy && poll_timer, "lost timer: an Appy poll and timer are live");
        calls = n_core_poll;
        poll_hook = lose_timer_during_appy;
        dispatch_events();
        poll_hook = NULL;
        dispatch_events();
        check(lost_timer_injected == 1 && n_core_poll == calls + 1 && poll_timer,
              "lost timer: injection runs and Appy completion recovers the timer");
        mock_systime += timer_ms;
        if (poll_timer) fire_timer();
        check(poll_priority && (ev_pending & EV_POLL),
              "lost timer: the recovered timer queues poll work");
        dispatch_events();
        check(n_core_poll == calls + 2, "lost timer: the recovered timer starts a second poll");
    } else if (!strcmp(scenario, "poll-dos-vm")) {
        calls = n_core_poll;
        mock_other_vm = 1;
        fire_timer();
        check(poll_priority && n_core_poll == calls, "DOS VM timer queues work for the system VM");
        mock_other_vm = 0;
        dispatch_events();
        check(n_core_poll == calls + 1, "the system VM Appy callback runs the poll");
    } else if (!strcmp(scenario, "poll-shutdown")) {
        calls = n_core_poll;
        fire_timer();
        control(0x32);
        check(poll_closed && !poll_timer, "Kernel32_Shutdown closes polling and cancels its timer");
        dispatch_events();
        check(!poll_priority && !poll_appy && n_core_poll == calls,
              "shutdown prevents a queued priority event from polling");
        control(0x04);
        control(0x06);
    } else if (!strcmp(scenario, "poll-vm-terminate")) {
        calls = n_core_poll;
        fire_timer();
        check(started && poll_timer && poll_priority && !poll_closed,
              "System_VM_Terminate: polling is live with a queued callback");
        control(0x04);
        check(poll_closed && !poll_timer && pnp_shutting_down(),
              "System_VM_Terminate closes live polling and start admission");
        dispatch_events();
        check(!poll_priority && !poll_appy && !poll_reservations && n_core_poll == calls,
              "System_VM_Terminate drains queued work without polling");
        control(0x32);
        control(0x06);
        dispatch_events();
        check(poll_closed && !poll_timer && !poll_priority && !poll_appy &&
              !poll_reservations && n_core_poll == calls,
              "later shutdown messages leave polling closed");
    } else {
        check(0, "unknown poll scenario");
    }
}

#include "tvxdi2c.inc"

static void test_firmware_owner_exit(int live)
{
    dyn_state = DYN_NEW;
    bss_pending = 1;
    check(!vxd_control(0x1B, VMH, 0, 0, 0), "firmware owner fixture: dynamic init");
    expose_firmware_bus = live;
    i2cif_owner_started(I2C_OWN_NONE);
    check(vxd_control(0x1C, VMH, 0, 0, 0) == (u32)live,
          "dynamic exit distinguishes a live firmware controller from an empty publication");
}

int main(int argc, char **argv)
{
    reset_mocks();
    if (argc == 2 && (!strcmp(argv[1], "--firmware-live") ||
                      !strcmp(argv[1], "--firmware-empty"))) {
        test_firmware_owner_exit(!strcmp(argv[1], "--firmware-live"));
        printf("Firmware owner %s: %d checks, %d failed\n", argv[1] + 11, checks, fails);
        return fails != 0;
    }
    if (argc == 3 && !strcmp(argv[1], "--client-free-poll")) {
        test_client_free_poll(argv[2]);
        check(!n_timeout_appy_cancel, "SHELL Appy cancellation has no time-out callers");
        check(!n_timeout_appy_submit, "SHELL Appy submission has no time-out callers");
        check(!n_timeout_priority_cancel, "no priority event is canceled from time-out context");
        check(!n_bad_context, "events target the system VM with the expected flags");
        if (!strcmp(argv[2], "poll-stall-active-appy")) {
            unsigned submits = n_timeout_appy_submit;
            fail_appy = thk_batch_appy;
            mock_context = 1;
            shell_appy_event(thk_batch_appy, 0);
            mock_context = 0;
            fail_appy = NULL;
            check(n_timeout_appy_submit == submits + 1,
                  "mock detects SHELL Appy submission from time-out context");
        }
        printf("Client-free %s: %d checks, %d failed\n", argv[2], checks, fails);
        return fails != 0;
    }
    if (argc == 3) {
        test_ps2_have_disk(argv[1], argv[2]);
        printf("Have Disk: %d checks, %d failed\n", checks, fails);
        return fails != 0;
    }
    if (argc > 1) verbose = 1;
    test_control_before_bss_clear();
    test_coexistence();
    test_coexistence_late();
    test_ifs_r0io();
    test_sysini_parser();
    mock_mouse_selection = "platmou.drv";
    test_cb_alloc_failure();
    test_core_start_failure();
    test_unload();
    test_repeated_start();
    test_poll_timeout_failure();
    test_batch_timeout_failure();
    test_large_batch();
    test_i2c_above_4g();
    test_i2c_owners();
    test_i2c_interface();
    test_i2c_start_cancelled();
    test_target_exit();
    test_poll_event_failure();
    test_ps2_restore_api();
    test_ps2_backup_read_count();
    test_ps2_persistent_backup();
    test_ps2_optional_values();
    test_win95_static_boot();
    test_win32_call();
    test_static_boot(0x40A);
    test_static_boot(0x45A);
    test_static_boot_idle(0x40A);
    test_static_boot_idle(0x45A);
    test_static_wait_limit(0);
    test_static_wait_limit(1);
    test_static_queue_recovery();
    test_static_shutdown_gate();
    test_static_start_requests();
    test_static_firmware_i2c();
    mock_version = 0x400;
    test_plat_services();
    test_plat_arrival();
    test_rdcusb_answer();
    test_probe_system_vm();
    test_amd_dynamic_start();
    test_pci_start_revoked();
    test_apm_abi_and_poll_validation();
    test_deferred_event_failures();
    test_no_tsc();
    test_plat_bus_exit();
    check(!n_bad_context, "CONFIGMG and IFSMgr never run from a timer or restricted priority event");
    check(!n_bad_ps2_file_regs, "IFSMgr: open, read size, write and close use the expected registers");
    test_live_logical_route();
    if (fails) {
        printf("tvxdlife: %d of %d check(s) failed\n", fails, checks);
        return 1;
    }
    printf("tvxdlife: all %d checks passed\n", checks);
    return 0;
}
#else
#include "tvxdi2c.inc"

static struct {
    struct wincb control;
    struct winapireq request;
    struct wininfo info;
} dos_session;

static u16 dos_offset(const void *p)
{
    return (u16)((const char *)p - (const char *)&dos_session + 0x100);
}

static void dispatch_win31_event(void)
{
    struct vm_callback callback = win31_event;
    u32 vm = mock_event_vm;
    if (crit_depth && (win31_event_flags & PEF_WAIT_NOT_CRIT)) return;
    win31_event.entry = NULL;
    mock_other_vm = vm != VMH;
    if (callback.entry)
        call_vm_callback(callback.entry, vm, mock_other_vm ? &dos_crs : &fakecrs, callback.ref);
}

static int keep_timer_lost;

static void lose_timer_in_poll(void)
{
    i2c_busy = mock_timeout_fail = 1;
    fire_timer();
    check(started && !poll_timer && ev_pending && !win31_event.entry && !poll_transition &&
          !poll_suspended && !n_core_shutdown,
          "3.x timer failure inside I2C work leaves recovery to the running poll");
    i2c_busy = 0;
    mock_timeout_fail = keep_timer_lost;
}

static void start_win31_poll_fixture(void)
{
    started = core_up = 1;
    poll_suspended = poll_transition = 0;
    mock_timeout_fail = mock_priority_fail = 0;
    n_core_poll = n_core_shutdown = 0;
    arm_poll_timer();
}

static void test_win31_post_poll_recovery(int suspend)
{
    start_win31_poll_fixture();
    keep_timer_lost = suspend;
    during_core_poll = lose_timer_in_poll;
    mock_other_vm = 1;
    fire_timer();
    check(win31_event.entry && mock_event_vm == VMH && !n_core_poll,
          "3.x DOS-box timeout queues a system-VM event");
    dispatch_win31_event();
    during_core_poll = NULL;
    check(n_core_poll == 1 && !ev_pending && !poll_transition && !n_hw_under_crit,
          "3.x recovery completes after one poll outside VMM critical");
    check(suspend ? !poll_timer && !started && poll_suspended && n_core_shutdown == 1 :
                    poll_timer && started && !poll_suspended && !n_core_shutdown,
          "3.x poll epilogue rearms the lost timer or suspends on persistent failure");
}

static void test_win31_event_allocation(void)
{
    int attempts;
    start_win31_poll_fixture();
    mock_other_vm = mock_priority_fail = 1;
    dos_crs.eax = 2;
    vxd_v86api(DOS_VMH, &dos_crs);
    check(dos_crs.eax == 0xFFFF && poll_timer && started && !ev_pending && !crit_depth,
          "3.x DOS-box function 2 refuses a failed event allocation and keeps the timer");

    attempts = n_priority_event;
    mock_timeout_fail = 1;
    fire_timer();
    check(n_priority_event == attempts + 1 && !win31_event.entry && !ev_pending && !poll_timer &&
          !started && poll_suspend_pending && poll_transition && !poll_suspended &&
          !n_core_shutdown && !n_core_poll,
          "3.x DOS-box timer and event allocation failures close poll admission");
    poll_suspend_pending = 0;

    start_win31_poll_fixture();
    mock_other_vm = mock_timeout_fail = 1;
    fire_timer();
    check(started && !poll_timer && ev_pending && win31_event.entry && !n_core_poll,
          "3.x DOS-box timer failure leaves a pending system-VM event");
    dispatch_win31_event();
    check(!poll_timer && !win31_event.entry && !ev_pending && !started && !poll_transition &&
          poll_suspended && n_core_shutdown == 1 && !n_core_poll,
          "3.x queued recovery suspends when the system VM cannot rearm the timer");
    mock_timeout_fail = 0;
}

static int win31_attaches, win31_detaches, win31_shutdowns, win31_suspends;
static u32 win31_suspend_vm;

static void PLAT_CALL win31_suspend(u32 owner)
{
    if (owner != test_bus.bdf || crit_depth) n_bad_context++;
    win31_suspend_vm = vmm_cur_vm();
    win31_suspends++;
}

static void PLAT_CALL win31_attach(u32 owner)
{
    if (owner == test_bus.bdf) win31_attaches++;
}

static void PLAT_CALL win31_detach(u32 owner, int hw)
{
    (void)hw;
    if (owner == test_bus.bdf) win31_detaches++;
}

static void PLAT_CALL win31_shutdown(void)
{
    win31_shutdowns++;
}

static void check_win31_pm_state(u32 active, const char *label)
{
    fakecrs.eax = 0xCAFE0000;
    fakecrs.ebx = 0x89ABCDEF;
    fakecrs.ecx = 0xFEDCBA98;
    fakecrs.eflags = 0x203;
    call_ddb_api(DDB_PM, VMH, &fakecrs);
    check(fakecrs.eax == WIN_386_VERSION && fakecrs.ebx == active &&
          fakecrs.ecx == PLAT_BUILD_CAPS && fakecrs.eflags == 0x202, label);
}

static void test_win31_owner_suspend(int dos_box, int hold_crit)
{
    int stops = pci_hw_stops[0], suspends = win31_suspends, polls = n_core_poll;
    int events, timeouts;
    mock_other_vm = dos_box;
    mock_priority_fail = mock_timeout_fail = 1;
    win31_stop_vm = win31_suspend_vm = 0;
    if (hold_crit) vmm_begin_crit();
    fire_timer();
    check(core_up && !started && !poll_timer && poll_suspend_pending && !poll_suspended &&
          !win31_event.entry && pci_live[0] && pci_hw_stops[0] == stops &&
          win31_suspends == suspends && n_core_poll == polls,
          "3.x joint allocation failure reserves suspension without touching the live owner");

    /* Allocation is available again. Neither the return from the DOS box nor
       idle dispatch needs a timer, event, initialization message or API call. */
    mock_priority_fail = mock_timeout_fail = 0;
    events = n_priority_event;
    timeouts = n_set_timeout;
    mock_other_vm = 0;
    if (hold_crit) {
        fakecrs.eax = 1;
        fakecrs.eflags = 0x202;
        call_ddb_api(DDB_PM, VMH, &fakecrs);
        check(fakecrs.eax == 0xFFFF && (fakecrs.eflags & 1) &&
              poll_suspend_pending && pci_live[0] && win31_suspends == suspends,
              "3.x refused PM function leaves the owner and reservation alone under critical");
        check_win31_pm_state(0, "3.x PM query reports inactive while suspension is pending");
        fakecrs.eax = 2;
        call_ddb_api(DDB_V86, VMH, &fakecrs);
        vxd_control(3, VMH, 0, 0, 0);
        check(fakecrs.eax == 0xFFFF && poll_suspend_pending && pci_live[0] &&
              win31_suspends == suspends && pci_hw_stops[0] == stops,
              "3.x PM, V86 and control entries leave the pending suspension alone");
        if (win31_idle) call_vm_callback(win31_idle, VMH, &fakecrs, 0);
        check(poll_suspend_pending && pci_live[0] && win31_suspends == suspends &&
              pci_hw_stops[0] == stops,
              "3.x idle leaves the live owner alone while VMM critical is held");
        vmm_end_crit();
    }
    if (win31_idle) call_vm_callback(win31_idle, VMH, &fakecrs, 0);
    check(n_priority_event == events && n_set_timeout == timeouts,
          "3.x idle completes the reservation without allocating an event or timer");
    check(!poll_suspend_pending && !poll_transition && poll_suspended && !pci_live[0] &&
          !ev_pending && !win31_event.entry && n_core_poll == polls,
          "3.x system-VM idle completes suspension without polling");
    check(win31_suspends == suspends + 1 && win31_suspend_vm == VMH &&
          pci_hw_stops[0] == stops + 1 && win31_stop_vm == VMH && !n_hw_under_crit,
          "3.x client suspend and hardware stop both run in the system VM outside VMM critical");
    check_win31_pm_state(0, "3.x PM function 0 reports EBX=0 after timer-loss suspension");
    mock_timeout_fail = 0;
    check(!vxd_control(1, VMH, 0, 0, 0) && poll_timer && pci_live[0] && !poll_suspended,
          "3.x Device_Init rearms the timer and resumes the owner after suspension");
    check_win31_pm_state(1, "3.x PM function 0 reports EBX=1 after resume");
}

static void test_win31_owner(u32 exit_msg)
{
    static const struct i2c_client client =
        { win31_attach, win31_detach, win31_suspend, win31_attach, win31_shutdown };
    struct wincb *resident = &dos_session.control;
    const struct i2c_bus_if_v2 *bus;
    struct i2c_inventory_entry row;
    struct vm_callback stale_event, stale_timer;
    u32 cookie = 0, evidence;
    u16 total;
    u8 complete, fallback;
    int polls, timeouts, events, suspended_at_exit;
    int probes = discovery_probes, starts = pci_starts[0], cancelled = n_timeout_cancel;
    int event_cancels;

    idle_installed = 0;  /* A fresh fixture image has a fresh BSS. */
    win31_idle = NULL;
    memset(resident, 0, sizeof(*resident));
    started = core_up = poll_suspended = poll_transition = poll_closed = 0;
    poll_timer = ev_pending = poll_vm_event = 0;
    mock_timeout_fail = mock_priority_fail = mock_other_vm = 0;
    win31_attaches = win31_detaches = win31_shutdowns = 0;
    mock_version = 0x30A;
    fakevm.high = (u32)&dos_session - 0x100;
    fakevm.client = (u32)&fakecrs;
    cb_far = 0;
    resident->magic = WIN_MAGIC;
    resident->version = WIN_DOS_VERSION;
    resident->caps = PLAT_CAPS_DOS;
    resident->size = sizeof(*resident);
    real_i2c = 1;
    mock_i2c = 1;
    discovery_errors = 1;
    intree_hold = 1;
    nacpi = -1;
    check(!vxd_control(0, VMH, 0x100, 0, 0), "3.x critical init receives the DOS startup reference");
    check(!vxd_control(1, VMH, 0, 0, 0) && cb == resident && vxd_core_up() && dma_pool &&
          resident->vxd_entry == 0x4321 && (resident->flags & CBF_VXD),
          "3.x Device_Init takes the DOS control block and publishes a V86 entry");
    check(resident->version == WIN_DOS_VERSION && resident->caps == PLAT_CAPS_DOS,
          "3.x preserves the DOS resident markers");
    intree_hold = 0;
    check(legacy_i2c_retry && pci_starts[0] == starts && !pci_live[0],
          "3.x legacy start retries after controller admission is busy");
    check_win31_pm_state(1, "3.x PM function 0 reports EBX=1 with the timer and core live");
    check(win31_v86.entry && !win31_v86.ref &&
          win31_v86.entry != (void *)WINCORE_DDB[DDB_V86],
          "3.x Device_Init allocates the resident V86 callback with zero reference");

    bus = (const struct i2c_bus_if_v2 *)vxd_get_bus_interface();
    check(bus && bus->v1.size >= sizeof(*bus), "3.x exposes the bus table suffix");
    if (!bus || bus->v1.size < sizeof(*bus)) return;
    check(!bus->v1.addref(I2C_IF_IMAGE, &client) && !bus->v1.register_client(&client),
          "3.x client can register while the controller start is pending");

    polls = n_core_poll;
    events = n_priority_event;
    mock_other_vm = 1;
    dos_crs.eax = 0xCAFE0002;
    dos_crs.ebx = 0xABCD1234;
    dos_crs.eflags = 0x202;
    win31_far_returns = 0;
    if (win31_v86.entry)
        call_vm_callback(win31_v86.entry, DOS_VMH, &dos_crs, win31_v86.ref);
    check(win31_far_returns == 1 && dos_crs.ebx == 0xABCD1234 && dos_crs.eflags == 0x202,
          "3.x resident callback preserves the seeded frame and simulates a far return");
    check(!dos_crs.eax && !crit_depth && win31_event.entry && mock_event_vm == VMH &&
          n_priority_event == events + 1 && n_core_poll == polls &&
          pci_starts[0] == starts && !win31_attaches,
          "3.x DOS-box function 2 queues without polling, starting owners or notifying clients");

    if (win31_event.entry) {
        mock_other_vm = 0;
        call_vm_callback(win31_event.entry, DOS_VMH, &dos_crs, win31_event.ref);
        check(poll_vm_event && ev_pending == EV_POLL && n_core_poll == polls,
              "3.x rejects a wrong callback VM with the system VM current and a valid reference");

        mock_other_vm = 1;
        call_vm_callback(win31_event.entry, VMH, &fakecrs, win31_event.ref);
        check(poll_vm_event && ev_pending == EV_POLL && n_core_poll == polls,
              "3.x rejects a wrong current VM with the system VM callback and a valid reference");

        mock_other_vm = 0;
        call_vm_callback(win31_event.entry, VMH, &fakecrs, win31_event.ref + 1);
    }
    check(poll_vm_event && ev_pending == EV_POLL && n_priority_event == events + 1 &&
          n_core_poll == polls && pci_starts[0] == starts && !win31_attaches,
          "3.x rejects a stale reference with both VM checks satisfied");
    vmm_begin_crit();
    dispatch_win31_event();
    check(win31_event.entry && n_core_poll == polls && pci_starts[0] == starts && !win31_attaches,
          "3.x VMM holds a system-VM event while the critical section is owned");
    vmm_end_crit();
    dispatch_win31_event();
    check(!ev_pending && n_core_poll == polls + 1 && pci_starts[0] == starts + 1 &&
          pci_live[0] && win31_attaches == 1,
          "3.x the system-VM event bridge runs the legacy owner retry and client attach");
    check(discovery_probes == probes + ARRAY_SIZE(usual) + 1 &&
          discovery_complete && discovery_ack == 1 && !i2c_write_attempts && !i2c_hardware_transfers,
          "3.x stores completed fallback evidence for the ACK at 15h");
    check(!bus->target_inventory(&client, &cookie, 0, &row, &evidence, &total, &complete, &fallback) &&
          cookie && evidence && complete && fallback && total == 1 &&
          row.owner == test_bus.bdf && row.device.addr[0] == 0x15,
          "3.x the bus table exposes the completed fallback candidate at 15h");
    if (cookie) bus->target_inventory(&client, &cookie, 0, NULL, NULL, NULL, NULL, NULL);

    fakecrs.eax = 0;
    vxd_v86api(VMH, &fakecrs);
    check(fakecrs.eax == 0xFFFF && !crit_depth, "3.x V86 function 0 keeps its reserved answer");
    dos_session.request.fn = WINF_INFO;
    dos_session.request.buflen = sizeof(dos_session.info);
    dos_session.request.buf = dos_offset(&dos_session.info);
    fakecrs.eax = 1;
    fakecrs.es = 0;
    fakecrs.ebx = dos_offset(&dos_session.request);
    vxd_v86api(VMH, &fakecrs);
    check(!fakecrs.eax && !crit_depth && dos_session.info.version == WIN_386_VERSION &&
          dos_session.info.mode == PM_VXD && dos_session.request.retlen == sizeof(dos_session.info),
          "3.x V86 function 1 serves a DOS API request");
    check(win31_idle != NULL, "3.x Device_Init registers a recurring VMM idle callback");
    if (exit_msg == 5) {
        test_win31_owner_suspend(1, 0);
        test_win31_owner_suspend(0, 1);
    }
    event_cancels = win31_event_cancels;
    suspended_at_exit = win31_suspends;
    mock_other_vm = 1;
    if (exit_msg == 5) {
        fire_timer();
        stale_event = win31_event;
        stale_timer = win31_timeout;
        check(stale_event.entry && stale_timer.entry && ev_pending && poll_timer,
              "3.x DOS-box timer leaves a queued event and timer at exit");
        event_cancels++;
        cancelled++;
    } else {
        stale_event.entry = NULL;
        stale_timer = win31_timeout;
        mock_priority_fail = mock_timeout_fail = 1;
        fire_timer();
        mock_priority_fail = mock_timeout_fail = 0;
        check(poll_suspend_pending && pci_live[0] && !poll_timer && !win31_event.entry,
              "3.x DOS-box timer loss leaves a live owner and pending suspension at exit");
    }
    mock_other_vm = 0;
    check(!vxd_control(exit_msg, VMH, 0, 0, 0) && !vxd_core_up() && !poll_timer && !ev_pending &&
          !poll_suspend_pending && !win31_event.entry && win31_event_cancels == event_cancels &&
          n_timeout_cancel == cancelled && !pci_live[0] && win31_suspends == suspended_at_exit &&
          win31_shutdowns == 1 && win31_detaches == 1 && !resident->vxd_entry &&
          !(resident->flags & CBF_VXD) && (resident->flags & CBF_REINIT),
          exit_msg == 5 ? "3.x System_Exit cancels pending work and hands back to DOS" :
                          "3.x Sys_Critical_Exit cancels pending work and hands back to DOS");
    polls = n_core_poll;
    timeouts = n_set_timeout;
    events = n_priority_event;
    if (stale_event.entry) call_vm_callback(stale_event.entry, VMH, &fakecrs, stale_event.ref);
    if (win31_idle) call_vm_callback(win31_idle, VMH, &fakecrs, 0);
    mock_other_vm = 1;
    if (stale_timer.entry) call_vm_callback(stale_timer.entry, DOS_VMH, &dos_crs, stale_timer.ref);
    check(n_core_poll == polls && n_set_timeout == timeouts && n_priority_event == events &&
          !ev_pending && !poll_timer && !pci_live[0] && !resident->vxd_entry,
          "3.x stale event and timer callbacks cannot poll or rearm after handback");
    mock_other_vm = 0;
    kfree(bindings);
#if PLAT_ACPI_IDENT_ENABLED
    kfree(identities);
#endif
    i2cif_pool_stop();
    cb = NULL;
    vxd_refdata = fakevm.high = 0;
}

int main(void)
{
    mock_version = 0x30A;
    fakevm.client = (u32)&fakecrs;
    test_plat_services();
    cb = &dos_session.control;
    dos_vm.client = (u32)&dos_crs;
    test_rdcusb_answer();
    test_win31_event_allocation();
    test_win31_post_poll_recovery(0);
    test_win31_post_poll_recovery(1);
    test_target_exit();
    test_win31_owner(5);
    test_win31_owner(6);
    check(!n_bad_context, "3.x poll allocations and callbacks use the system-VM event ABI");
    test_live_logical_route();
    printf("Windows 3.x lifecycle: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
#endif
