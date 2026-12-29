/* corent.c - core entry points shared by the DOS and VxD platforms */
#include "core.h"
#include "usb.h"
#include "i2cbus.h"
#include "i2cif_private.h"
#ifdef PLAT_DOS_CORE
#include "evring.h"
#include "modload.h"
#endif

#define CORENAME "PLAT"

struct wincb *cb;
u32 core_flags;
static int pnp_mode, firmware_i2c_retry, legacy_i2c_retry;
#ifdef PLAT_DOS_CORE
static int module_poll_busy, module_resume_pending;
extern int i2c_may_move;                    /* dwi2c.c */
#endif
static u32 firmware_i2c_attempt;
static struct pcidev pcis[256];
static int npci;
static u32 start_ms;

static void start_legacy_i2c(void)
{
    legacy_i2c_retry = i2c_start_owner(pcis, npci, I2C_OWN_ALL) < 0;
}

static void start_firmware_i2c(void)
{
    firmware_i2c_retry = i2c_start_owner(pcis, 0, I2C_OWN_NONE) < 0;
    firmware_i2c_attempt = plat_ms();
}

int core_init(struct core_params *p)
{
    cb = (struct wincb *)p->cb_lin;
#ifdef PLAT_DOS_CORE
    i2cif_dos_mode();
    if (cb->version >= WIN_RING_MIN_VERSION && cb->size >= 20 &&
        (cb->caps & (PLAT_CAP_VALID | PLAT_CAP_RING)) == (PLAT_CAP_VALID | PLAT_CAP_RING))
        ring_init((volatile struct win_event_ring *)p->reserved[0], WIN_RING_COUNT);
#endif
    pool_init(p->pool_lin, p->pool_phys, p->pool_size);
    i2cif_pool_start();
    log_init();
    dbg_level = (cb->opts & OPT_DEBUG) ? 2 : 1;
    start_ms = plat_ms();
    kprintf(CORENAME " %s mode, pool %luK at %08lx\n", plat_mode == PM_VXD ? "VxD" : "DOS",
            p->pool_size >> 10, p->pool_phys);
    /* DOS start, before Windows and its drivers see the machine: the PCI resources of the
       devices this driver drives that the firmware put above 4G are moved below 4G (the first
       driver loaded does it; /ALL4G: of every device) */
    if (plat_mode == PM_DOS && !(cb->opts2 & OPT2_NORELOC)) pci_relocate_all((cb->opts2 & OPT2_ALL4G) != 0);
    npci = pci_scan(pcis, ARRAY_SIZE(pcis));
    kprintf("pci: %d functions\n", npci);
    pnp_mode = (p->flags & CPF_PNP) != 0;
    if (pnp_mode) {
        /* Windows 95/98/ME: PCI controllers come from the Configuration Manager. */
        core_flags |= CF_I2C | CF_PNP;
        start_firmware_i2c();
    } else {
        core_flags |= CF_I2C;
#ifdef PLAT_DOS_CORE
        i2c_may_move = plat_mode == PM_DOS;     /* this start only: nothing else runs yet */
#endif
        start_legacy_i2c();
#ifdef PLAT_DOS_CORE
        i2c_may_move = 0;
#endif
    }
    core_flags |= CF_STARTED;
    kprintf(CORENAME " ready\n");
    return 0;
}

#if defined(WIN9X) || defined(PLAT_DOS_CORE)
/* ---- Plug and Play (Windows 95/98/ME): the Configuration Manager hands the PCI functions
   over one by one ---- */
int core_pnp_start(struct pcidev *d)
{
    if (!pnp_mode) return -2;
    if (d->vendor == 0x8086 && i2c_pci_class(d)) {
        int n = i2c_start_owner(d, 1, PCI_BDF(d));
        if (n < 0) return -1;
        kprintf("pnp: %02x:%02x.%u attached %d I2C device(s)\n", d->bus, d->dev, d->fn, n);
        return n != 0;
    }
    return 0;
}

int core_pnp_stop(u32 bdf, int hw)
{
    return !pnp_mode || i2c_stop_owner(bdf, hw);
}

void core_pnp_suspend(u32 bdf)
{
    if (pnp_mode) i2c_suspend_owner(bdf);
}
#endif

void core_poll(void)
{
    u32 f;
    int poll_i2c;
#ifdef PLAT_DOS_CORE
    int poll_modules;
#endif
    if (!(core_flags & CF_STARTED)) return;
#ifdef PLAT_DOS_CORE
    ring_tick();
#endif
    f = irq_save();
    poll_i2c = !i2c_busy;
    if (poll_i2c) i2c_busy = 1;
#ifdef PLAT_DOS_CORE
    poll_modules = poll_i2c && !module_poll_busy;
    if (poll_modules) module_poll_busy = 1;
#endif
    irq_restore(f);
#ifdef PLAT_DOS_CORE
    if (poll_modules) i2cif_poll_context(1);
#endif
    if (poll_i2c && (core_flags & CF_I2C)) {
        i2cif_pump();
        if (pnp_mode && firmware_i2c_retry && plat_ms() - firmware_i2c_attempt >= 500)
            start_firmware_i2c();
        if (!pnp_mode && legacy_i2c_retry) start_legacy_i2c();
        i2c_poll();
    }
    if (poll_i2c) {
        if (core_flags & CF_I2C) i2cif_pump();
        i2c_busy = 0;
    }
#ifdef PLAT_DOS_CORE
    if (poll_modules) {
        if (module_resume_pending) {
            module_resume_pending = 0;
            mod_resume();
        }
        mod_poll();
        i2cif_poll_context(0);
        f = irq_save();
        module_poll_busy = 0;
        irq_restore(f);
    }
#endif
}

#if defined(PLAT_DOS_CORE) || defined(WIN9X)
int core_irq(int irq)
{
    (void)irq;
    return 0;
}
#endif

static void core_stop_i2c(int suspend)
{
#ifdef PLAT_DOS_CORE
    /* Loader lifecycle entries serialize like poll. A nested entry must
       defer even if it interrupted a poll that could deliver its own work. */
    int previous = i2cif_poll_context(!i2c_busy && !module_poll_busy);
#endif
    if (suspend) i2c_suspend();
    else i2c_shutdown();
#ifdef PLAT_DOS_CORE
    i2cif_poll_context(previous);
#endif
}

/* hand hardware over to another owner (DOS core -> VxD, VxD -> DOS core) */
void core_shutdown(int how)
{
    (void)how;
    if (!(core_flags & CF_STARTED)) return;
    kprintf(CORENAME " shutdown\n");
    firmware_i2c_retry = legacy_i2c_retry = 0;
#ifdef PLAT_DOS_CORE
    module_resume_pending = 0;
    mod_shutdown();
#endif
    if (core_flags & CF_I2C) core_stop_i2c(0);
}

void core_suspend(void)
{
    if (!(core_flags & CF_STARTED)) return;
    kprintf(CORENAME " shutdown\n");
    firmware_i2c_retry = legacy_i2c_retry = 0;
#ifdef PLAT_DOS_CORE
    module_resume_pending = 0;
    mod_shutdown();
#endif
    if (core_flags & CF_I2C) core_stop_i2c(1);
}

/* Resume the devices owned by this core. PnP PCI controllers restart by devnode. */
void core_resume(void)
{
    kprintf(CORENAME " resume\n");
#ifdef PLAT_DOS_CORE
    ring_resume();
#endif
    i2cif_pump();
#ifdef PLAT_DOS_CORE
    /* Windows or the firmware may have moved a BAR since the start: read them all again.
       Not in PLAT.386, whose resume runs beside Windows, which owns the PCI devices. */
    npci = pci_scan(pcis, ARRAY_SIZE(pcis));
#endif
    if (core_flags & CF_I2C) {
        if (pnp_mode) start_firmware_i2c();
        else start_legacy_i2c();
    }
#ifdef PLAT_DOS_CORE
    module_resume_pending = 1;
#endif
}

int core_api(struct winapireq *r)
{
    u8 *buf = r->buf ? plat_rm(r->buf) : NULL;
    r->retlen = 0;
    switch (r->fn) {
    case WINF_INFO:
    {
        struct wininfo *in = (struct wininfo *)buf;
        if (r->buflen < sizeof(*in)) return WINE_SMALL;
        memset(in, 0, sizeof(*in));
#ifdef PLAT_DOS_CORE
        in->version = WIN_DOS_VERSION;
#elif !defined(WIN9X) && defined(PLAT_NO_INTREE_I2C)
        in->version = WIN_386_VERSION;
#else
        in->version = WIN_VERSION;
#endif
        in->mode = (u16)plat_mode;
        in->flags = core_flags;
        in->poolfree = pool_free_bytes();
        in->uptime_ms = plat_ms() - start_ms;
        strlcpy(in->build, "PLATDRV 1.0", sizeof(in->build));
        r->retlen = sizeof(*in);
        return WINE_OK;
    }
    /* These application API numbers remain reserved for the former disk calls. */
    case WINF_DISKS:
        return WINE_OK;
    case WINF_UNITS:
        return buf ? WINE_OK : WINE_SMALL;
    case WINF_RAWREAD:
    case WINF_RAWIO:
        return WINE_NODEV;
    case WINF_LOG:
        if (!buf) return WINE_SMALL;
        log_copy((char *)buf, r->buflen, &r->retlen);
        return WINE_OK;
    case WINF_FLUSH:
        return WINE_OK;
    }
    return WINE_BADFN;
}
