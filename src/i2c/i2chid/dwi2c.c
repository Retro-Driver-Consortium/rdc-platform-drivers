/* dwi2c.c - I2C master on the Synopsys DesignWare controllers of the Intel LPSS (PCI class
   0C/80) and of the AMD FCH: the audio codecs and amplifiers of the DSP machines and the HID
   over I2C touchpads. The controller is found by the _ADR of its ACPI device (the
   I2cSerialBus resource of the device names it), else by the usual device numbers of the
   Intel chipsets. Bay Trail, Cherry Trail, Haswell and Broadwell machines mostly run the LPSS
   in ACPI mode: the controller is then no PCI function but an ACPI device (80860F41,
   808622C1, INT33C2/3, INT3432/3; Sunrise Point INT3446/7, Broxton 80865AAC...) whose
   registers the _CRS template gives, powered up through the PSAT field as its _PS0 does. The
   AMD controllers (AMD0010, AMDI0010, AMDI0510) are always ACPI devices with fixed registers
   and no private space. Polled transfers at standard or fast timing (400 kHz at most). */
#include "i2cbus.h"
#include "i2cif_private.h"
#include "pciraw.h"

#define IC_CON          0x00
#define IC_TAR          0x04
#define IC_DATA_CMD     0x10
#define IC_SS_HCNT      0x14
#define IC_SS_LCNT      0x18
#define IC_FS_HCNT      0x1C
#define IC_FS_LCNT      0x20
#define IC_INTR_MASK    0x30
#define IC_RAW_INTR     0x34
#define IC_RX_TL        0x38
#define IC_TX_TL        0x3C
#define IC_CLR_INTR     0x40
#define IC_CLR_TX_ABRT  0x54
#define IC_ENABLE       0x6C
#define IC_STATUS       0x70
#define IC_TXFLR        0x74
#define IC_RXFLR        0x78
#define IC_SDA_HOLD     0x7C
#define IC_TX_ABRT_SOURCE 0x80
#define IC_EN_STATUS    0x9C
#define IC_COMP_PARAM1  0xF4
#define IC_COMP_VERSION 0xF8
#define IC_COMP_TYPE    0xFC
#define DW_TYPE         0x44570140UL
#define CMD_READ        0x100
#define CMD_STOP        0x200
#define CMD_RESTART     0x400
#define INTR_TX_ABRT    0x40
#define INTR_STOP_DET   0x200
#define INTR_MST_ON_HOLD 0x2000
#define ENABLE_CONTROLLER 1
#define ENABLE_ABORT    2
#define STATUS_ACTIVITY 0x21
#define ABRT_7B_ADDR_NOACK 0x01
#define ABRT_TXDATA_NOACK  0x08
#define ABRT_REASON_MASK   0x7FFFFFUL  /* Bits 31:23 count flushed TX commands. */
#define CON_MASTER      0x61
#define CON_STANDARD    (1 << 1)
#define CON_FAST        (2 << 1)
#define LPSS_RESETS     0x204           /* Sunrise Point and later (private space at 200) */
#define LPSS_REMAP      0x240
#define LPSS8_CLK       0x800           /* Atom, Haswell / Broadwell (private space at 800) */
#define LPSS8_RESETS    0x804

#define MAXBUS 8
#define MAX_REMAPS 4

struct i2cbus {
    u8 *r, *psat;
    u32 phys, psat_phys;
    u16 fallback_ack;
    u16 bdf;                            /* PCI function, FFFFh: ACPI device */
    int txdepth, rxdepth, tar;
    u32 owner, len;
    u8 live, remaps, psat_remaps, transferring, revoked, fallback_complete;
    u8 timing, unavailable;
    u32 counts[2];                      /* what the SCL registers held after bus_init() */
};

static struct i2cbus buses[MAXBUS];
static struct i2cbus owned[MAXBUS];
static int owner_mode;
#ifndef WIN9X
/* 1 while the DOS core starts, before DOS drivers and programs run: only then may a BAR be
   sized and moved (corent.c). PLAT.386 and the return from Windows never set it. */
int i2c_may_move;
/* the BAR each controller was last started with: after the DOS start it is used again only
   while it stands there */
static struct { u16 bdf; u32 lo, hi; } left[MAXBUS];
static int nleft;

/* the physical address of p's registers in DOS and Windows 3.x, 0 when the controller is
   left alone, which is logged */
static u32 dos_window(struct pcidev *p)
{
    u16 bdf = (u16)PCI_BDF(p);
    u32 phys, hi;
    int i;
    /* the caller's copy may date from the start: read the function again, before the
       compare and before any write to it */
    if (pci_fill(p, p->bus, p->dev, p->fn)) return 0;
    hi = (p->bar[0] & 7) == 4 ? p->bar[1] : 0;
    for (i = 0; i < nleft && left[i].bdf != bdf; i++) ;
    if (!i2c_may_move && i < nleft && (left[i].lo != p->bar[0] || left[i].hi != hi)) {
        kprintf("i2c: %02x:%02x.%u: registers moved since the start, controller left alone\n",
                p->bus, p->dev, p->fn);
        return 0;
    }
    /* with the list full this one could not be noted: after the start it is not used */
    if (!i2c_may_move && i == MAXBUS) {
        kprintf("i2c: %02x:%02x.%u: no room to note its registers, controller left alone\n",
                p->bus, p->dev, p->fn);
        return 0;
    }
    if (hi) {
        phys = i2c_may_move && !(cb->opts2 & OPT2_NORELOC) ? pci_bar_mem(p, 0, NULL) : 0;
        if (!phys)
            kprintf("i2c: %02x:%02x.%u: registers above 4 GB, controller left alone\n",
                    p->bus, p->dev, p->fn);
    } else {
        phys = pci_bar_mem(p, 0, NULL);
    }
    /* at the start also a controller left alone is noted, so that a later move shows */
    if ((phys || i2c_may_move) && i < MAXBUS) {
        left[i].bdf = bdf;
        left[i].lo = p->bar[0];             /* where a move has put it */
        left[i].hi = (p->bar[0] & 7) == 4 ? p->bar[1] : 0;
        if (i == nleft) nleft++;
    }
    return phys;
}
#endif
static struct pcidev inventory[256];
static int ninventory = -1;
static u16 fmcn[3], sscn[3];
static int timing_read;

static u32 rd(struct i2cbus *c, u32 o) { return RD32(c->r + o); }
static void wr(struct i2cbus *c, u32 o, u32 v) { WR32(c->r + o, v); }

struct dw_request {
    const struct i2c_dw_grant *grant;
    struct i2c_dw_outcome *out;
    u32 start, budget;
};

static const I2C_TYPED_OUTCOME dw_timeout = {PLAT_I2C_TIMEOUT, 0};

/* Call with the IRQ gate held, including at reservation and completion. */
static int grant_lost(struct i2cbus *c, const struct dw_request *req)
{
    return c->revoked || (req && !req->grant->live(req->grant->ctx));
}

/* Keep request MMIO and its grant check atomic with respect to revocation.
   Controller setup at discovery and recovery use only the controller grant. */
static int bus_read(struct i2cbus *c, u32 reg, u32 *value, const struct dw_request *req)
{
    u32 f = irq_save();
    int revoked = grant_lost(c, req);
    if (!revoked) *value = rd(c, reg);
    irq_restore(f);
    return revoked;
}

static int bus_write(struct i2cbus *c, u32 reg, u32 value, const struct dw_request *req)
{
    u32 f = irq_save();
    int refused = grant_lost(c, req);
    if (!refused && req && reg == IC_DATA_CMD) {
        if (plat_ms() - req->start >= req->budget) {
            req->out->typed = &dw_timeout;
            refused = 1;
        } else if (req->out->issue == I2C_ISSUE_ISSUED &&
                   (rd(c, IC_RAW_INTR) & INTR_STOP_DET)) {
            refused = 1;
        } else {
            req->out->issue = I2C_ISSUE_ISSUED;
        }
    }
    if (!refused) wr(c, reg, value);
    irq_restore(f);
    return refused;
}

enum { DW_ACCESS_LOST = -1, DW_SETUP_EXPIRED = -2 };

static int enable(struct i2cbus *c, int on, const struct dw_request *req)
{
    int i;
    u32 status;
    if (bus_write(c, IC_ENABLE, on ? ENABLE_CONTROLLER : 0, req)) return DW_ACCESS_LOST;
    for (i = 0; i < 100; i++) {
        if (bus_read(c, IC_EN_STATUS, &status, req)) return DW_ACCESS_LOST;
        if ((status & 1) == (u32)(on ? 1 : 0)) return 0;
        udelay(25);
    }
    return DW_SETUP_EXPIRED;
}

/* Intel LPSS I2C functions are class 0Ch/80h on Bay Trail and Braswell and class 11h/80h (signal
   processing controller) from Broxton and Sunrise Point on. Class 11h also covers thermal, UART and
   SPI functions of the same chipsets, so there the device id must be one of the I2C controllers
   listed here, and no register is touched before that test. The list is the one of the NT driver
   (`lpssids.h`, from Linux intel-lpss-pci) and is kept in step with it. */
static const struct { u16 id; u16 mhz; } lpss_i2c_ids[] = {
    {0x02C5,216}, {0x02C6,216}, {0x02E8,216}, {0x02E9,216}, {0x02EA,216}, {0x02EB,216},
    {0x06E8,216}, {0x06E9,216}, {0x06EA,216}, {0x06EB,216}, {0x0AAC,133}, {0x0AAE,133},
    {0x0AB0,133}, {0x0AB2,133}, {0x0AB4,133}, {0x0AB6,133}, {0x0AB8,133}, {0x0ABA,133},
    {0x1AAC,133}, {0x1AAE,133}, {0x1AB0,133}, {0x1AB2,133}, {0x1AB4,133}, {0x1AB6,133},
    {0x1AB8,133}, {0x1ABA,133}, {0x31AC,133}, {0x31AE,133}, {0x31B0,133}, {0x31B2,133},
    {0x31B4,133}, {0x31B6,133}, {0x31B8,133}, {0x31BA,133}, {0x34C5,133}, {0x34C6,133},
    {0x34E8,133}, {0x34E9,133}, {0x34EA,133}, {0x34EB,133}, {0x43AD,133}, {0x43AE,133},
    {0x43D8,133}, {0x43E8,133}, {0x43E9,133}, {0x43EA,133}, {0x43EB,133}, {0x4B44,100},
    {0x4B45,100}, {0x4B4B,100}, {0x4B4C,100}, {0x4B78,100}, {0x4B79,100}, {0x4B7A,100},
    {0x4B7B,100}, {0x4DC5,133}, {0x4DC6,133}, {0x4DE8,133}, {0x4DE9,133}, {0x4DEA,133},
    {0x4DEB,133}, {0x51C5,133}, {0x51C6,133}, {0x51D8,133}, {0x51D9,133}, {0x51E8,133},
    {0x51E9,133}, {0x51EA,133}, {0x51EB,133}, {0x54C5,133}, {0x54C6,133}, {0x54E8,133},
    {0x54E9,133}, {0x54EA,133}, {0x54EB,133}, {0x5AAC,133}, {0x5AAE,133}, {0x5AB0,133},
    {0x5AB2,133}, {0x5AB4,133}, {0x5AB6,133}, {0x5AB8,133}, {0x5ABA,133}, {0x7750,133},
    {0x7751,133}, {0x7778,133}, {0x7779,133}, {0x777A,133}, {0x777B,133}, {0x7A4C,133},
    {0x7A4D,133}, {0x7A4E,133}, {0x7A4F,133}, {0x7A7C,133}, {0x7A7D,133}, {0x7ACC,133},
    {0x7ACD,133}, {0x7ACE,133}, {0x7ACF,133}, {0x7AFC,133}, {0x7AFD,133}, {0x7E50,133},
    {0x7E51,133}, {0x7E78,133}, {0x7E79,133}, {0x7E7A,133}, {0x7E7B,133}, {0x7F4C,133},
    {0x7F4D,133}, {0x7F4E,133}, {0x7F4F,133}, {0x7F7A,133}, {0x7F7B,133}, {0x98C5,133},
    {0x98C6,133}, {0x98E8,133}, {0x98E9,133}, {0x98EA,133}, {0x98EB,133}, {0x9D60,120},
    {0x9D61,120}, {0x9D62,120}, {0x9D63,120}, {0x9D64,120}, {0x9D65,120}, {0x9DC5,216},
    {0x9DC6,216}, {0x9DE8,216}, {0x9DE9,216}, {0x9DEA,216}, {0x9DEB,216}, {0xA0C5,120},
    {0xA0C6,120}, {0xA0D8,120}, {0xA0D9,120}, {0xA0E8,120}, {0xA0E9,120}, {0xA0EA,120},
    {0xA0EB,120}, {0xA160,120}, {0xA161,120}, {0xA162,120}, {0xA2E0,120}, {0xA2E1,120},
    {0xA2E2,120}, {0xA2E3,120}, {0xA368,216}, {0xA369,216}, {0xA36A,216}, {0xA36B,216},
    {0xA3E0,120}, {0xA3E1,120}, {0xA3E2,120}, {0xA3E3,120}, {0xA850,100}, {0xA851,100},
    {0xA878,100}, {0xA879,100}, {0xA87A,100}, {0xA87B,100}, {0xE350,100}, {0xE351,100},
    {0xE378,100}, {0xE379,100}, {0xE37A,100}, {0xE37B,100}, {0xE450,100}, {0xE451,100},
    {0xE478,100}, {0xE479,100}, {0xE47A,100}, {0xE47B,100},
};

/* the input clock of a listed controller in MHz, 0 when the id is not on the list */
static u32 lpss_mhz(u16 did)
{
    int i;
    for (i = 0; i < (int)ARRAY_SIZE(lpss_i2c_ids); i++)
        if (lpss_i2c_ids[i].id == did) return lpss_i2c_ids[i].mhz;
    return 0;
}

/* the LPSS generation of a controller: 0 private space at 200, 1 Atom (private space at 800),
   2 Haswell / Broadwell (800, with a clock gate), 3 no private space (AMD) */
static int lpss_gen(u16 did)
{
    if ((did >= 0x0F41 && did <= 0x0F47) || (did >= 0x22C1 && did <= 0x22C7)) return 1;
    if (did == 0x9C61 || did == 0x9C62 || did == 0x9CE1 || did == 0x9CE2) return 2;
    return 0;
}

/* SCL count of a time in ns at an input clock in MHz, minus the part the controller adds (NT i2cctrl.c Count) */
static u32 scl_count(u32 mhz, u32 ns, u32 sub)
{
    u32 v = (mhz * ns + 500) / 1000;
    return v > sub + 8 ? v - sub : 8;
}

/* controller registers at phys: out of reset, clocked, timing for fast mode */
static int bus_init(struct i2cbus *c, u32 phys, int gen, u32 mhz)
{
    u32 p1;
    if (!owner_mode && (!c->r || c->phys != phys)) {
        u8 *r;
        if (c->remaps >= MAX_REMAPS) return -1;
        r = plat_mmio(phys, 0x1000);
        if (!r) return -1;
        if (c->r) c->remaps++;
        c->r = r;
        c->phys = phys;
    }
    c->revoked = c->unavailable = c->timing = 0;
    c->fallback_ack = c->fallback_complete = 0;
    if (gen == 3) {
        /* AMD: nothing in front of the DesignWare block */
    } else if (gen) {
        if (gen == 2) WR32(c->r + LPSS8_CLK, RD32(c->r + LPSS8_CLK) | 1);
        WR32(c->r + LPSS8_RESETS, RD32(c->r + LPSS8_RESETS) | 3);   /* functional and APB reset off */
    } else {
        WR32(c->r + LPSS_RESETS, 0);
        WR32(c->r + LPSS_RESETS, 7);
        WR32(c->r + LPSS_REMAP, phys);
        WR32(c->r + LPSS_REMAP + 4, 0);
    }
    if (rd(c, IC_COMP_TYPE) != DW_TYPE) {
        DBG("i2c: %08lx: component type %08lx, not a DesignWare I2C\n", phys, rd(c, IC_COMP_TYPE));
        return -1;
    }
    if (enable(c, 0, NULL) && owner_mode) return -1;
    p1 = rd(c, IC_COMP_PARAM1);
    c->txdepth = (int)((p1 >> 16) & 0xFF) + 1;
    c->rxdepth = (int)((p1 >> 8) & 0xFF) + 1;
    if (c->txdepth < 2 || c->txdepth > 256) c->txdepth = 32;
    if (c->rxdepth < 2 || c->rxdepth > 256) c->rxdepth = 32;
    if (!timing_read) {
        struct acpi_i2c tmp[1];
        acpi_i2c_devices(tmp, 0, fmcn, sscn);
        timing_read = 1;
    }
    /* use complete firmware pairs, otherwise use the input clock of a listed
       controller or the fixed counts for controllers with an unknown clock */
    if (sscn[0] && sscn[1]) {
        wr(c, IC_SS_HCNT, sscn[0]);
        wr(c, IC_SS_LCNT, sscn[1]);
    } else {
        wr(c, IC_SS_HCNT, mhz ? scl_count(mhz, 4300, 3) : 540);
        wr(c, IC_SS_LCNT, mhz ? scl_count(mhz, 5000, 1) : 640);
    }
    if (fmcn[0] && fmcn[1]) {
        wr(c, IC_FS_HCNT, fmcn[0]);
        wr(c, IC_FS_LCNT, fmcn[1]);
    } else {
        wr(c, IC_FS_HCNT, mhz ? scl_count(mhz, 900, 3) : 140);
        wr(c, IC_FS_LCNT, mhz ? scl_count(mhz, 1600, 1) : 300);
    }
    /* SDA hold exists from component version 1.11a (NT i2cctrl.c DwInit) */
    if (rd(c, IC_COMP_VERSION) >= 0x3131312AUL) {
        if (fmcn[2]) wr(c, IC_SDA_HOLD, fmcn[2]);
        else if (mhz && !(rd(c, IC_SDA_HOLD) & 0xFFFF)) wr(c, IC_SDA_HOLD, scl_count(mhz, 300, 0));
    }
    wr(c, IC_CON, CON_MASTER | CON_FAST);
    c->timing = CON_FAST;
    wr(c, IC_INTR_MASK, 0);
    wr(c, IC_RX_TL, 0);
    wr(c, IC_TX_TL, 0);
    c->counts[0] = rd(c, IC_SS_HCNT);
    c->counts[1] = rd(c, IC_FS_HCNT);
    c->tar = -1;
    return 0;
}

static int bus_start(struct pcidev *p, struct i2cbus *c)
{
    u32 phys;
    int pm;
    if (p->vendor != 0x8086) return -1;
#ifndef WIN9X
    phys = owner_mode ? c->phys : dos_window(p);
#else
    phys = owner_mode ? c->phys : pci_bar_mem(p, 0, NULL);
#endif
    if (!phys) return -1;
    pci_enable(p, 1, 0, 1);
    pci_intx(p, 0);
    pm = pci_find_cap(p, 1);
    if (pm && (pci_rd16(p->bus, p->dev, p->fn, pm + 4) & 3)) {
        pci_wr16(p->bus, p->dev, p->fn, pm + 4, (u16)(pci_rd16(p->bus, p->dev, p->fn, pm + 4) & ~3));
        mdelay(10);
    }
    c->bdf = (u16)PCI_BDF(p);
    return bus_init(c, phys, lpss_gen(p->device), lpss_mhz(p->device));
}

/* a controller in ACPI mode: the LPSS generation of its _HID, -1 when it is none */
static int acpi_lpss(const char *hid)
{
    static const char *const ids[] = {
        "80860F41", "808622C1",                                         /* Atom */
        "INT33C2", "INT33C3", "INT3432", "INT3433",                     /* Haswell, Broadwell */
        "INT3446", "INT3447", "80865AAC", "80865AAE", "80865AB0",       /* Sunrise Point, Broxton */
        "80865AB2", "80865AB4", "80865AB6", "80863196", "80863198",
        "AMD0010", "AMDI0010", "AMDI0510"                               /* AMD FCH */
    };
    int i;
    for (i = 0; i < (int)ARRAY_SIZE(ids); i++)
        if (!strncmp(hid, ids[i], 9)) return i < 2 ? 1 : i < 6 ? 2 : i < 16 ? 0 : 3;
    return -1;
}

/* Keep live slots at stable addresses because HID devices keep their pointers. */
static struct i2cbus *legacy_slot(u32 owner, u32 phys)
{
    struct i2cbus *free_slot = NULL, *retired = NULL;
    int i;
    for (i = 0; i < MAXBUS; i++) {
        struct i2cbus *c = &buses[i];
        int match = phys ? c->phys == phys : c->owner == owner;
        if (c->live) {
            if (match) return c;
        } else if (c->r && match) {
            retired = c;
        } else if ((!free_slot || (free_slot->r && !c->r)) &&
                   c->remaps < MAX_REMAPS) {
            free_slot = c;
        }
    }
    return retired ? retired : free_slot;
}

/* Physical mappings can outlive a grant and cannot always be unmapped. */
static u8 *legacy_psat(struct i2cbus *c, u32 phys)
{
    u8 *p;
    if (c->psat && c->psat_phys == phys) return c->psat;
    if (c->psat_remaps >= MAX_REMAPS) return NULL;
    p = plat_mmio(phys, 4);
    if (!p) return NULL;
    if (c->psat) c->psat_remaps++;
    c->psat = p;
    c->psat_phys = phys;
    return p;
}

static struct i2cbus *acpi_bus(const char *acpipath, int gen)
{
    u32 base[4], len[4], psat;
    int n = acpi_dev_mem(acpipath, base, len, 4);
    struct i2cbus *c;
    u8 *p;
    if (n < 1 || !base[0] || (base[0] & 0xFFF) || base[0] == 0xFFFFFFFFUL) {
        DBG("i2c: %s: no register address in ACPI\n", acpipath);
        return NULL;
    }
    c = legacy_slot(I2C_OWN_NONE, base[0]);
    if (!c || c->live) return c;
    /* D0 as _PS0 does it: the power state bits of the PCI configuration mirror */
    if (!acpi_dev_field(acpipath, "PSAT", &psat) && (p = legacy_psat(c, psat)) != NULL && (RD32(p) & 3)) {
        WR32(p, RD32(p) & ~3UL);
        mdelay(10);
    }
    c->bdf = 0xFFFF;
    c->owner = I2C_OWN_NONE;
    if (bus_init(c, base[0], gen, 0)) {
        kprintf("i2c: %s (%08lx): controller does not start\n", acpipath, base[0]);
        return NULL;
    }
    DBG("i2c: %s at %08lx (ACPI mode)\n", acpipath, base[0]);
    c->live = 1;
    return c;
}

/* the PCH of the LPC bridge at 1F.0: 1 Sunrise Point / Kaby Lake, 2 Apollo Lake / Gemini Lake, 0 others
   (Cannon Lake 9D80.., Ice Lake, Tiger Lake and later keep the plain map) */
static int pch_kind(u16 lpc)
{
    if ((lpc >= 0x9D40 && lpc <= 0x9D5F) || (lpc >= 0xA140 && lpc <= 0xA15F) ||
        (lpc >= 0xA2C0 && lpc <= 0xA2DF)) return 1;
    if ((lpc & 0xFFF0) == 0x5AE0 || (lpc & 0xFFF0) == 0x31E0) return 2;
    return 0;
}

/* the usual LPSS I2C functions: I2C0-3 at 15.0-15.3, I2C4/5 at 19.0/19.1 (19.2/19.1 on
   Skylake / Kaby Lake), I2C6/7 at 10.0/10.1 (Tiger Lake and later); Apollo Lake and Gemini Lake:
   I2C0-3 at 16.0-3 and I2C4-7 at 17.0-3 */
static int usual_devfn(int n, int kind)
{
    static const u8 df[8] = { 0xA8, 0xA9, 0xAA, 0xAB, 0xC8, 0xC9, 0x80, 0x81 };
    if (n < 0 || n > 7) return -1;
    if (kind == 2) return (n < 4 ? 0xB0 : 0xB8) + (n & 3);
    if (kind == 1 && n == 4) return 0xCA;
    return df[n];
}

void i2c_bus_mode(u32 owner)
{
    owner_mode = owner != I2C_OWN_ALL;
    ninventory = -1;
}

int i2c_pci_class(const struct pcidev *p)
{
    if (p->sub != 0x80) return 0;
    if (p->cls == 0x0C) return 1;
    return p->cls == 0x11 && p->vendor == 0x8086 && lpss_mhz(p->device) != 0;
}

static int overlap(u32 a, u32 an, u32 b, u32 bn)
{
    return a <= b ? b - a < an : a - b < bn;
}

static u32 bar_raw(const struct pcidev *p, int bar)
{
    return (pci_rd32(p->bus, p->dev, p->fn, 0x0C) >> 16) & 0x7F ?
           pci_rd32(p->bus, p->dev, p->fn, 0x10 + bar * 4) : p->bar[bar];
}

/* BARs that were seen in a page of a controller of the firmware. After a wake a BAR can be
   unset for a time: the page is free again only when this BAR is seen elsewhere. */
static struct { u32 page, bdf; int bar; } over[MAXBUS];
static int nover;                               /* more than it holds: every page counts as taken */

static void note_over(u32 page, const struct pcidev *p, int bar)
{
    int i;
    for (i = 0; i < nover && i < (int)ARRAY_SIZE(over); i++)
        if (over[i].page == page && over[i].bdf == PCI_BDF(p) && over[i].bar == bar) return;
    if (i < (int)ARRAY_SIZE(over)) {
        over[i].page = page;
        over[i].bdf = PCI_BDF(p);
        over[i].bar = bar;
    }
    nover = i + 1;
}

/* Follows a scan into the inventory. */
static int held_over(u32 page)
{
    int i = 0, j;
    if (nover > (int)ARRAY_SIZE(over)) return 1;
    while (i < nover) {
        u32 raw;
        if (over[i].page != page) {
            i++;
            continue;
        }
        for (j = 0; j < ninventory && PCI_BDF(&inventory[j]) != over[i].bdf; j++) ;
        if (j == ninventory) return 1;
        raw = bar_raw(&inventory[j], over[i].bar);
        if (raw == 0xFFFFFFFFUL || (!(raw & ~15UL) &&
            ((raw & 6) != 4 || !bar_raw(&inventory[j], over[i].bar + 1)))) return 1;
        over[i] = over[--nover];
    }
    return 0;
}

/* BAR sizing requires writing PCI configuration. With decode left alone,
   the address alignment gives an upper bound on the size of an assigned
   BAR. Treat a possibly intersecting window as conflicting. */
static int independent(u32 base, u32 len, u32 owner)
{
    int i, j, bar;
    if (ninventory < 0) ninventory = pci_scan(inventory, ARRAY_SIZE(inventory));
    if (ninventory <= 0 || ninventory >= (int)ARRAY_SIZE(inventory)) return 0;
    if (owner == I2C_OWN_NONE && held_over(base)) return 0;
    for (i = 0; i < ninventory; i++) {
        const struct pcidev *p = &inventory[i];
        if (!i2c_pci_class(p) || PCI_BDF(p) == owner) continue;
        for (j = 0; j < 6; j++) {
            u32 raw = p->bar[j], lo = raw & ~15UL, hi = 0;
            int primary = j == 0;
            bar = j;
            if (!raw && !primary) continue; /* optional BAR, absent or unprogrammed */
            if (raw & 1) {
                if (primary || raw == 0xFFFFFFFFUL) return 0;
                continue;
            }
            if ((raw & 6) == 6) return 0;
            if ((raw & 6) == 4) {
                if (++j == 6) return 0;
                hi = p->bar[j];
            }
            if (!lo && !hi) {
                if (owner == I2C_OWN_NONE) return 0;
                continue;
            }
            if (!hi && overlap(base, len, lo, lo & (0UL - lo))) {
                if (owner == I2C_OWN_NONE) note_over(base, p, bar);
                return 0;
            }
        }
    }
    return 1;
}

#if defined(WIN9X) || defined(I2C_BOOT_WINDOW)  /* the second: a host test */
#undef I2C_BOOT_WINDOW
#define I2C_BOOT_WINDOW
int plat_i2c_off(const char *hid, u32 uid);
int plat_i2c_window(u32 base, u32 len, int power);         /* pnpboot.c */

/* No function has a memory BAR that begins in this page. The inventory has the BARs of header
   type 0 alone. */
static int page_free(u32 page)
{
    int i, j, bar;
    if (held_over(page)) return 0;
    for (i = 0; i < ninventory; i++) {
        const struct pcidev *p = &inventory[i];
        int type = (int)(pci_rd32(p->bus, p->dev, p->fn, 0x0C) >> 16) & 0x7F, n = type ? type == 1 ? 2 : 1 : 6;
        for (j = 0; j < n; j++) {
            u32 raw = type ? pci_rd32(p->bus, p->dev, p->fn, 0x10 + j * 4) : p->bar[j];
            u32 lo = raw & ~15UL, hi = 0;
            bar = j;
            if (raw & 1) continue;
            if ((raw & 6) == 4) {
                if (++j == n) return 0;
                hi = type ? pci_rd32(p->bus, p->dev, p->fn, 0x10 + j * 4) : p->bar[j];
            }
            if (!hi && lo >= page && lo - page < 0x1000) {
                note_over(page, p, bar);
                return 0;
            }
        }
    }
    return 1;
}

/* A controller of record 0011 in a VxD loaded at the start of Windows. One that Windows
   started is used as in any other load; else its registers and the page of its power
   register have to be nobody else's. */
static int window_free(const char *path, u32 base, u32 len, u32 power)
{
    char hid[9] = "";
    u32 at, uid = 0, none;
    int answer = plat_i2c_window(base, len, 0);
    if (answer < 2) return answer;
    acpi_dev_info(path, hid, &uid, &none, 0);
    if (plat_i2c_off(hid, uid)) return 0;
    if (len > 0x10000) return 0;                                /* no controller has as much */
    ninventory = pci_scan(inventory, ARRAY_SIZE(inventory));    /* the BARs as they are now */
    if (ninventory <= 0 || ninventory >= (int)ARRAY_SIZE(inventory)) return 0;
    for (at = 0; at < len; at += 0x1000) if (!page_free(base + at)) return 0;
    return !power || (plat_i2c_window(power & ~0xFFFUL, 0x1000, 1) == 2 && page_free(power & ~0xFFFUL));
}
#endif

static u32 owner_bar(const struct pcidev *p)
{
    u32 raw = p->bar[0], base = raw & ~15UL;
    if (!base || (base & 0xFFF) || raw == 0xFFFFFFFFUL || (raw & 3) ||
        ((raw & 4) && p->bar[1])) return 0;
    return base;
}

/* Intel controllers in ACPI mode whose address _CRS fills in (record 0011).
   Each path is answered once, a refusal too, so that the firmware's memory is
   mapped once. */
#define I2C_OWN_PATH 0xFFFFFFFBUL               /* inside resolve alone: the path cannot be read */
static struct runtime_window {
    char path[64];
    u32 base, len, power;                       /* base 0: refused, by a check or by the hardware */
    s8 gen;
    u8 started;
} runtimes[MAXBUS];
static int nruntimes;

static int intel_acpi_id(const char *hid)
{
    /* named as ACPI ids by a public source; the other numbers of acpi_lpss are PCI ids */
    static const char *const ids[] = {
        "80860F41", "808622C1", "INT33C2", "INT33C3", "INT3432", "INT3433", "INT3446", "INT3447", "80865AAC"
    };
    int i;
    for (i = 0; i < (int)ARRAY_SIZE(ids); i++) if (!strncmp(hid, ids[i], 9)) return 1;
    return 0;
}

/* The end of memory below 4 GB: TOLUD of a Core-family host bridge (Sandy
   Bridge and later, recognized as in pci.c), else the lowest memory BAR in
   use. 0 when nothing tells. Follows a scan into the inventory. */
static u32 memory_end_now(void)
{
    u32 mch = pci_rd32(0, 0, 0, 0x48), end;
    int i, j;
    if ((pci_rd32(0, 0, 0, 0) & 0xFFFF) == 0x8086 && (pci_rd32(0, 0, 0, 8) >> 24) == 6 && (mch & 1) &&
        (mch & 0xFFFF8000UL) >= 0xFE000000UL && !pci_rd32(0, 0, 0, 0x4C)) {
        end = pci_rd32(0, 0, 0, 0xBC) & 0xFFF00000UL;
        if (end >= 0x10000000UL && end < 0xF0000000UL) return end;
    }
    end = 0;
    for (i = 0; i < ninventory; i++) {
        const struct pcidev *p = &inventory[i];
        if (!(pci_rd16(p->bus, p->dev, p->fn, 4) & 2)) continue;
        for (j = 0; j < 6; j++) {
            u32 raw = p->bar[j], lo = raw & ~15UL, hi = 0;
            if (raw & 1) continue;
            if ((raw & 6) == 4) hi = ++j < 6 ? p->bar[j] : 1;
            if (!hi && lo >= 0x10000000UL && (!end || lo < end)) end = lo;
        }
    }
    return end;
}

/* Memory stays as it is, but after a wake the BARs can be away: the lowest answer so far. */
static u32 ram_end;

static u32 memory_end(void)
{
    u32 end = memory_end_now();
    if (end && (!ram_end || end < ram_end)) ram_end = end;
    return ram_end;
}

static int runtime_page(u32 base, u32 len)
{
    u32 end;
    if ((base & 0xFFF) || len < 0x1000 || len > 0x10000UL || base > 0xFFFFFFFFUL - (len - 1) ||
        !independent(base, len, I2C_OWN_NONE)) return 0;
    end = memory_end();
    return end && base >= end;
}

static struct runtime_window *runtime_window(const char *path, char *hid)
{
    struct runtime_window *w;
    int i, r, taken = 0;
    char name[64], *parent;
    if (acpi_canonical_path(path, name, &parent)) return NULL;
    for (i = 0; i < nruntimes; i++) if (!strncmp(runtimes[i].path, name, sizeof(name))) return &runtimes[i];
    if (nruntimes == MAXBUS || (hid[0] && !intel_acpi_id(hid))) return NULL;
    w = &runtimes[nruntimes];
    memset(w, 0, sizeof(*w));
    r = acpi_i2c_runtime(path, hid, intel_acpi_id, &w->base, &w->len, &w->power);
    if (r == -2 || (r && !intel_acpi_id(hid))) return NULL; /* no place for what is not one of them */
    nruntimes++;
    strcpy(w->path, name);
    if (r) w->base = 0;
    /* two devices at one address: the second is not believed */
    for (i = 0; w->base && i < nruntimes - 1; i++)
        taken |= runtimes[i].base && overlap(w->base, w->len, runtimes[i].base, runtimes[i].len);
    if (!w->base || taken || !runtime_page(w->base, w->len)) {
        DBG("i2c: %s: no usable register address from _CRS\n", path);
        w->base = 0;
        return w;
    }
    w->gen = (s8)acpi_lpss(hid);
    /* the power control register in the mirror of the PCI configuration, and nothing else */
    if ((w->power & 0xFFF) != 0x84 || overlap(w->base, w->len, w->power & ~0xFFFUL, 0x1000)) w->power = 0;
    return w;
}

/* D0 as _PS0 does it. Left alone unless it reads as a PCI power control
   register: bits 2, 4 to 7 and 16 to 31 are 0. Bit 15 is cleared by writing 1:
   it is written as 0. The page is checked again, as a BAR may have moved. */
static void runtime_power(struct i2cbus *c, u32 phys)
{
    u8 *p;
    u32 v;
    int i;
    ninventory = -1;                            /* the BARs as they are now */
    if (!phys || !runtime_page(phys & ~0xFFFUL, 0x1000)) return;
    for (i = 0; i < MAXBUS; i++)                /* nor a page with another controller in it */
        if ((owned[i].r && overlap(phys & ~0xFFFUL, 0x1000, owned[i].phys, owned[i].len)) ||
            (runtimes[i].base && overlap(phys & ~0xFFFUL, 0x1000, runtimes[i].base, runtimes[i].len))) return;
    if ((p = legacy_psat(c, phys)) == NULL) return;
    v = RD32(p);
    if ((v & 0xFFFF00F4UL) || !(v & 3)) return;
    WR32(p, v & ~0x8003UL);
    mdelay(10);
}

/* A DesignWare I2C controller, once the private reset that holds it is
   released. Nothing else is written before it has shown its component type. */
static int runtime_controller(struct i2cbus *c, int gen)
{
    u32 type = rd(c, IC_COMP_TYPE), at = gen ? LPSS8_RESETS : LPSS_RESETS, off = gen ? 3 : 7;
    if (type == DW_TYPE) return 1;
    if (type || rd(c, IC_COMP_VERSION) || rd(c, IC_COMP_PARAM1)) return 0;
    WR32(c->r + at, off);
    udelay(100);
    return rd(c, IC_COMP_TYPE) == DW_TYPE;
}

static int runtime_open(const struct runtime_window *w)
{
    int i;
    for (i = 0; i < MAXBUS; i++) if (w->started && owned[i].live && owned[i].phys == w->base) return 1;
    return 0;
}

static int resolved_intel;                      /* the last path was of record 0011 */
static u32 resolve_path(const char *path, u32 *base, u32 *len, int *gen, struct runtime_window **late, int sums)
{
    char hid[9];
    const char *seg;
    struct pcidev p;
    u32 adr, phys;
    int bus0, devfn = -1;
    *late = NULL;
    resolved_intel = 0;
    if (!i2c_busy) ninventory = -1;
    if (acpi_i2c_path(path, hid, &adr, &bus0, base, len)) return I2C_OWN_PATH;
    if (sums && (adr != 0xFFFFFFFFUL || *base)) return I2C_OWN_UNKNOWN;     /* as without the sum */
    if (adr != 0xFFFFFFFFUL) {
        if (!bus0 || (adr >> 16) >= 32 || (adr & 0xFFFF) >= 8) return I2C_OWN_UNKNOWN;
        devfn = (int)(((adr >> 16) << 3) | (adr & 7));
    } else if (bus0) {
        seg = path + strlen(path);
        while (seg > path && seg[-1] != '.') seg--;
        if (strlen(seg) == 4 && !strncmp(seg, "I2C", 3) && seg[3] >= '0' && seg[3] <= '7') {
            u16 hostdev = pci_rd16(0, 0x1F, 0, 2);
            devfn = usual_devfn(seg[3] - '0', pch_kind(hostdev));
        }
    }
    if (devfn >= 0 && !pci_fill(&p, 0, devfn >> 3, devfn & 7)) {
        if (i2c_pci_class(&p) && p.vendor == 0x8086) {
            phys = owner_bar(&p);
            if (phys && (!*base || *base == phys) && independent(phys, 0x1000, PCI_BDF(&p)))
                return PCI_BDF(&p);
            return I2C_OWN_UNKNOWN;
        }
        /* an unlisted Intel signal processing function in the usual slot may
           be the controller itself: do not fall back to its ACPI window */
        if (p.vendor == 0x8086 && p.cls == 0x11 && p.sub == 0x80) return I2C_OWN_UNKNOWN;
    }
    if (adr == 0xFFFFFFFFUL && !*base && (*late = runtime_window(path, hid)) != NULL) {
        resolved_intel = 1;
        *base = (*late)->base;
        *len = (*late)->len;
        *gen = (*late)->gen;
        if (!*base || runtime_page(*base, *len)) return *base ? I2C_OWN_NONE : I2C_OWN_UNKNOWN;
        if (!runtime_open(*late)) (*late)->base = 0;
        return I2C_OWN_UNKNOWN;
    }
    if (sums) return I2C_OWN_UNKNOWN;
    resolved_intel = intel_acpi_id(hid);
    *gen = acpi_lpss(hid);
    if (adr != 0xFFFFFFFFUL || *gen < 0 || !*base || (*base & 0xFFF) ||
        *len < 0x1000 || *base > 0xFFFFFFFFUL - (*len - 1)) return I2C_OWN_UNKNOWN;
    return independent(*base, *len, I2C_OWN_NONE) ? I2C_OWN_NONE : I2C_OWN_UNKNOWN;
}

static u32 resolve(const char *path, u32 *base, u32 *len, int *gen, struct runtime_window **late)
{
    u32 owner = resolve_path(path, base, len, gen, late, 0);
    if (owner != I2C_OWN_PATH) return owner;
    /* the device cannot be read: Haswell firmware has a region whose base is a sum */
    acpi_region_sums(1);
    owner = resolve_path(path, base, len, gen, late, 1);
    acpi_region_sums(0);
    return owner == I2C_OWN_NONE ? owner : I2C_OWN_UNKNOWN;
}

void i2c_resolve(const char *path, u32 *owner)
{
    struct runtime_window *late;
    u32 base, len;
    int gen;
    *owner = resolve(path, &base, &len, &gen, &late);
}

/* Reserve a stable slot and cache its mapping even if init fails. Prefer
   the previous slot for an owner whose window moved. */
static struct i2cbus *owner_slot(u32 owner, u32 phys, u32 len)
{
    struct i2cbus *free_slot = NULL, *same_owner = NULL, *c;
    int i;
    for (i = 0; i < MAXBUS; i++) {
        c = &owned[i];
        if (c->live) {
            if (c->owner == owner && c->phys == phys) return c;
            if (overlap(phys, len, c->phys, c->len) ||
                (owner != I2C_OWN_NONE && c->owner == owner)) return NULL;
        } else if (c->r && c->owner == owner && c->phys == phys) {
            same_owner = c;
        } else if (c->r && c->owner == owner && owner != I2C_OWN_NONE &&
                   (!same_owner || same_owner->phys != phys)) {
            same_owner = c;
        } else if (!free_slot || !c->r) {
            if (!c->r || c->remaps < MAX_REMAPS) free_slot = c;
        }
    }
    c = same_owner ? same_owner : free_slot;
    if (!c) return NULL;
    if (!c->r || c->phys != phys || c->owner != owner) {
        u8 *r;
        if (c->remaps >= MAX_REMAPS) return NULL;
        r = plat_mmio(phys, 0x1000);
        if (!r) return NULL;
        if (c->r) c->remaps++;
        c->r = r;
        c->phys = phys;
        c->owner = owner;
    }
    c->len = len;
    return c;
}

static struct i2cbus *owner_pci(struct pcidev *p)
{
    u32 phys = owner_bar(p), owner = PCI_BDF(p);
    struct i2cbus *c;
    if (!phys || p->vendor != 0x8086 || !independent(phys, 0x1000, owner)) return NULL;
    c = owner_slot(owner, phys, 0x1000);
    if (!c) return NULL;
    if (!c->live && bus_start(p, c)) return NULL;
    c->live = 1;
    return c;
}

struct i2cbus *i2c_bus_pci(struct pcidev *p)
{
    struct i2cbus *c;
    u32 owner = PCI_BDF(p);
    if (owner_mode) {
        if (!i2c_busy) ninventory = -1;
        return i2c_pci_class(p) ? owner_pci(p) : NULL;
    }
    if (!i2c_pci_class(p)) return NULL;
    c = legacy_slot(owner, 0);
    if (!c || c->live) return c;
    c->owner = owner;
    if (bus_start(p, c)) return NULL;
    c->live = 1;
    return c;
}

u32 i2c_bus_id(struct i2cbus *b)
{
    if (owner_mode) return b->owner == I2C_OWN_NONE ? 0x10000UL | (u32)(b - owned) : b->owner;
    return b->bdf != 0xFFFF ? b->bdf : 0x10000UL | (u32)(b - buses);
}

u32 i2c_bus_owner(struct i2cbus *b)
{
    return b->owner;
}

static void retire_buses(struct i2cbus *list, u32 owner, int hw)
{
    int i;
    for (i = 0; i < MAXBUS; i++) {
        struct i2cbus *c = &list[i];
        if (!c->live || (owner != I2C_OWN_ALL && owner != c->owner)) continue;
        if (hw) enable(c, 0, NULL);
        c->live = 0;
    }
}

void i2c_bus_off_one(u32 owner, int hw)
{
    retire_buses(buses, owner, hw);
    retire_buses(owned, owner, hw);
}

/* Forget every controller when Windows' drivers or the BIOS take over. */
void i2c_bus_off(int hw) { i2c_bus_off_one(I2C_OWN_ALL, hw); }

void i2c_bus_revoke(u32 owner)
{
    int i;
    for (i = 0; i < MAXBUS; i++) {
        if (owned[i].live && (owner == I2C_OWN_ALL || owner == owned[i].owner))
            owned[i].revoked = 1;
        if (buses[i].live && (owner == I2C_OWN_ALL || owner == buses[i].owner))
            buses[i].revoked = 1;
    }
}

static struct i2cbus *legacy_bus_get(const char *acpipath, int open)
{
    u32 adr, uid, mem[2], len;
    int devfn = -1, i, n, gen;
    struct pcidev p;
    struct i2cbus *c;
    char hid[9];
    if (acpi_dev_info(acpipath, hid, &uid, mem, 2) >= 0 && (gen = acpi_lpss(hid)) >= 0) {
        struct i2cbus *b = NULL;
        if (open) b = acpi_bus(acpipath, gen);
        else if (acpi_dev_mem(acpipath, mem, &len, 1) > 0) {
            for (i = 0; i < MAXBUS; i++)
                if (buses[i].live && buses[i].owner == I2C_OWN_NONE && buses[i].phys == mem[0])
                    b = &buses[i];
        }
        if (b) return b;
    }
    if (acpi_path_adr(acpipath, &adr) == 0 && (adr >> 16) < 32 && (adr & 0xFFFF) < 8)
        devfn = (int)(((adr >> 16) << 3) | (adr & 7));
    if (devfn < 0) {
        /* \_SB.PCI0.I2Cn */
        const char *s = acpipath + strlen(acpipath);
        u16 hostdev;
        while (s > acpipath && s[-1] != '.') s--;
        if (strncmp(s, "I2C", 3) || s[3] < '0' || s[3] > '7') return NULL;
        n = s[3] - '0';
        hostdev = pci_rd16(0, 0x1F, 0, 2);
        devfn = usual_devfn(n, pch_kind(hostdev));
    }
    c = legacy_slot((u32)devfn, 0);
    if (!c || c->live) return c;
    if (!open) return NULL;
    if (pci_fill(&p, 0, devfn >> 3, devfn & 7) || !i2c_pci_class(&p)) {
        kprintf("i2c: %s (00:%02x.%u) is not an LPSS I2C controller\n", acpipath, devfn >> 3, devfn & 7);
        return NULL;
    }
    c->owner = (u32)devfn;
    if (bus_start(&p, c)) {
        kprintf("i2c: %s: controller does not start\n", acpipath);
        return NULL;
    }
    DBG("i2c: %s = 00:%02x.%u\n", acpipath, devfn >> 3, devfn & 7);
    c->live = 1;
    return c;
}

struct i2cbus *i2c_bus_get(const char *path)
{
    struct runtime_window *late;
    struct i2cbus *c;
    u32 base, len, psat;
    int gen, i;
    u8 *p;
    if (!owner_mode) return legacy_bus_get(path, 1);
    /* PCI opens require the refreshed function supplied by the caller. */
    if (resolve(path, &base, &len, &gen, &late) != I2C_OWN_NONE) return NULL;
#ifdef I2C_BOOT_WINDOW
    /* without the page of its power register a controller is not used either */
    if (resolved_intel && !window_free(path, base, len, late ? late->power : 0)) return NULL;
#endif
    c = owner_slot(I2C_OWN_NONE, base, len);
    /* a live bus there that this path did not start is another device's */
    if (late && (!c || (c->live && !late->started))) {
        late->base = 0;
        return NULL;
    }
    for (i = 0; c && !late && i < nruntimes; i++) {
        if (!runtimes[i].started || runtimes[i].base != base) continue;
        if (c->live) return NULL;               /* and the other way round */
        runtimes[i].started = 0;
    }
    if (!c || c->live) return c;
    if (late) {
        runtime_power(c, late->power);
        if (!runtime_controller(c, gen)) {
            kprintf("i2c: %s (%08lx): no controller answers\n", path, base);
            late->base = 0;
            return NULL;
        }
    }
    /* The legacy AML field lookup can bind a region outside this device. */
    if (!late && gen != 3 && !acpi_dev_field(path, "PSAT", &psat) && !(psat & 3) &&
        psat >= base && psat - base <= len - 4) {
        u32 offset = psat - base;
        p = offset <= 0x1000 - 4 ? c->r + offset : plat_mmio(psat, 4);
        if (p && (RD32(p) & 3)) {
            WR32(p, RD32(p) & ~3UL);
            mdelay(10);
        }
    }
    c->bdf = 0xFFFF;
    if (bus_init(c, base, gen, 0)) {
        if (late) late->base = 0;
        return NULL;
    }
    if (late) late->started = 1;
    c->live = 1;
    return c;
}

/* After a wake: does each open controller of the firmware still answer, with its settings? */
int i2c_firmware_intact(void)
{
    int i;
    for (i = 0; i < MAXBUS; i++) {
        struct i2cbus *c = &owned[i];
        if (c->live && c->owner == I2C_OWN_NONE &&
            (rd(c, IC_COMP_TYPE) != DW_TYPE || rd(c, IC_SS_HCNT) != c->counts[0] ||
             rd(c, IC_FS_HCNT) != c->counts[1])) return 0;
    }
    return 1;
}

/* A controller that was given up is looked for again, from its tables on. */
void i2c_firmware_fresh(void)
{
    int i, n = 0;
    for (i = 0; i < nruntimes; i++) if (runtimes[i].base) runtimes[n++] = runtimes[i];
    nruntimes = n;
    ninventory = -1;                            /* and the BARs are read again */
}

/* The host publishes these controllers after its normal start path. */
static struct i2cbus *next_bus(int *slot, u32 *owner, u32 *key)
{
    while (*slot < MAXBUS) {
        int i = (*slot)++;
        struct i2cbus *bus = owner_mode ? &owned[i] : &buses[i];
        if (!bus->live) continue;
        *owner = bus->owner;
        *key = *owner == I2C_OWN_NONE ? bus->phys : *owner;
        return bus;
    }
    return NULL;
}

int i2c_bus_next(int *slot, u32 *owner, u32 *key)
{
    return next_bus(slot, owner, key) != NULL;
}

struct i2cbus *i2c_bus_live(u32 owner, u32 key)
{
    int slot = 0;
    u32 id, bus_key;
    struct i2cbus *bus;
    while ((bus = next_bus(&slot, &id, &bus_key)) != NULL)
        if (owner == id && key == bus_key) return bus;
    return NULL;
}

int i2c_bus_lookup(const char *path, u32 bdf, u32 *owner, u32 *key)
{
    struct runtime_window *late;
    u32 base, len;
    int gen, i;
    if (!path) {
        if (bdf > 0xFFFFUL) return 0;
        *owner = *key = bdf;
    } else if (owner_mode) {
        *owner = resolve(path, &base, &len, &gen, &late);
        if (*owner == I2C_OWN_UNKNOWN) return 0;
        *key = *owner == I2C_OWN_NONE ? base : *owner;
        /* the bus of the path that started it, not of another path with that address */
        if (late && !late->started) return 0;
        for (i = 0; *owner == I2C_OWN_NONE && !late && i < nruntimes; i++)
            if (runtimes[i].started && runtimes[i].base == base) return 0;
    } else {
        struct i2cbus *bus = legacy_bus_get(path, 0);
        if (!bus) return 0;
        *owner = bus->owner;
        *key = *owner == I2C_OWN_NONE ? bus->phys : *owner;
    }
    return i2c_bus_live(*owner, *key) != NULL;
}

static const I2C_TYPED_OUTCOME dw_nack = {PLAT_I2C_NACK, 0};

static int idle_status(struct i2cbus *c, const struct dw_request *req)
{
    u32 status, level;
    if (bus_read(c, IC_STATUS, &status, req) || bus_read(c, IC_TXFLR, &level, req)) return -1;
    return !(status & STATUS_ACTIVITY) && !level;
}

/* Wait for idle before disabling to change the target or timing. */
static int wait_idle(struct i2cbus *c, const struct dw_request *req)
{
    int i;
    for (i = 0; i < 100; i++) {
        int idle = idle_status(c, req);
        if (idle) return idle > 0 ? 0 : DW_ACCESS_LOST;
        udelay(25);
    }
    return DW_SETUP_EXPIRED;
}

static int abort_transfer(struct i2cbus *c, int *address_nack, const struct dw_request *req)
{
    struct i2c_dw_outcome *out = req ? req->out : NULL;
    u32 source;
    if ((address_nack || out) && !bus_read(c, IC_TX_ABRT_SOURCE, &source, req)) {
        if (address_nack) *address_nack = (source & 0x007FFFFFUL) == ABRT_7B_ADDR_NOACK;
        if (out) {
            source &= ABRT_REASON_MASK;
            if (source == ABRT_7B_ADDR_NOACK || source == ABRT_TXDATA_NOACK)
                out->typed = &dw_nack;
        }
    }
    (void)bus_read(c, IC_CLR_TX_ABRT, &source, req);
    return -1;
}

/* Failed requests can leave SCL held while waiting for another command.
   Abort under the controller grant, then confirm disable even if ABORT stalls. */
static int recover_transfer(struct i2cbus *c, int pending)
{
    u32 raw, value;
    int i;
    if (bus_read(c, IC_RAW_INTR, &raw, NULL)) return DW_ACCESS_LOST;
    if (pending || (raw & INTR_MST_ON_HOLD)) {
        if (bus_write(c, IC_ENABLE, ENABLE_CONTROLLER | ENABLE_ABORT, NULL))
            return DW_ACCESS_LOST;
        for (i = 0; i < 100; i++) {
            if (bus_read(c, IC_ENABLE, &value, NULL)) return DW_ACCESS_LOST;
            if (!(value & ENABLE_ABORT)) break;
            udelay(25);
        }
        if (bus_read(c, IC_CLR_TX_ABRT, &value, NULL)) return DW_ACCESS_LOST;
    }
    return enable(c, 0, NULL);
}

/* Write 'wn' bytes, then read 'rn' bytes with a repeated start.
   Return -1 if there is no answer or the grant has been revoked. */
static int bus_xfer(struct i2cbus *c, int addr, const u8 *w, int wn, u8 *rbuf, int rn,
                    int *address_nack, int timing, struct dw_request *req, int *pending)
{
    struct i2c_dw_outcome *out = req ? req->out : NULL;
    int sent = 0, issued = 0, got = 0, total = wn + rn;
    int setup;
    u32 t0, raw, level, value;
    unsigned probe_steps = 100000;
    if (!total) return -1;
    if (out || timing != c->timing) {
        setup = wait_idle(c, req);
        if (setup) goto setup_failed;
    }
    if (addr != c->tar || timing != c->timing) {
        setup = enable(c, 0, req);
        if (setup) goto setup_failed;
        if (timing != c->timing) {
            if (bus_write(c, IC_CON, CON_MASTER | timing, req)) return -1;
            c->timing = (u8)timing;
        }
        if (bus_write(c, IC_TAR, (u32)addr, req)) return -1;
        c->tar = addr;
    }
    if (enable(c, 1, req)) return -1;
    if (bus_read(c, IC_CLR_INTR, &value, req)) return -1;
    t0 = plat_ms();
    if (req) {
        req->start = t0;
        probe_steps *= (req->budget + 19) / 20;
    }
    while (out || got < rn || sent < total) {
        int batch = c->txdepth;
        while (sent < total && (!out || batch-- > 0)) {
            u32 cmd;
            if (bus_read(c, IC_TXFLR, &level, req)) return -1;
            if ((int)level >= c->txdepth) break;
            if (sent < wn) {
                cmd = w[sent];
            } else {
                if (issued - got >= c->rxdepth) break;
                cmd = CMD_READ;
                if (sent == wn && wn) cmd |= CMD_RESTART;
                issued++;
            }
            if (sent == total - 1) cmd |= CMD_STOP;
            if (bus_write(c, IC_DATA_CMD, cmd, req)) return -1;
            sent++;
            *pending = sent < total;
        }
        batch = c->rxdepth;
        while (got < rn && (!out || batch-- > 0)) {
            if (bus_read(c, IC_RXFLR, &level, req)) return -1;
            if (!level) break;
            if (bus_read(c, IC_DATA_CMD, &value, req)) return -1;
            rbuf[got++] = (u8)value;
        }
        if (bus_read(c, IC_RAW_INTR, &raw, req)) return -1;
        if (raw & INTR_TX_ABRT) return abort_transfer(c, address_nack, req);
        if (out && sent == total && (raw & INTR_STOP_DET)) {
            int idle = idle_status(c, req);
            if (idle < 0) return -1;
            if (idle) {
                /* Check again after STOP and idle so a final RX byte or abort
                   arriving during the earlier drain cannot be missed. */
                if (bus_read(c, IC_RAW_INTR, &raw, req)) return -1;
                if (raw & INTR_TX_ABRT) return abort_transfer(c, address_nack, req);
                if (bus_read(c, IC_RXFLR, &level, req)) return -1;
                if (!level) {
                    /* DesignWare yields a byte for every read command on success. */
                    if (got != rn) return -1;
                    if (plat_ms() - t0 >= req->budget) goto timeout;
                    out->used = (u16)got;
                    return 0;
                }
            }
        }
        if (out && sent < total && (raw & INTR_STOP_DET)) return -1;
        if (((address_nack || out) && !--probe_steps) ||
            plat_ms() - t0 > (out ? req->budget - 1 : I2C_XFER_TIMEOUT_MS))
            goto timeout;
    }
    for (;;) {
        if (bus_read(c, IC_RAW_INTR, &raw, req)) return -1;
        if (raw & INTR_STOP_DET) break;
        if ((address_nack && !--probe_steps) || plat_ms() - t0 > I2C_XFER_TIMEOUT_MS) return -1;
    }
    if (bus_read(c, IC_RAW_INTR, &raw, req)) return -1;
    if (raw & INTR_TX_ABRT) return abort_transfer(c, address_nack, req);
    return 0;

timeout:
    if (out) out->typed = &dw_timeout;
    return -1;

setup_failed:
    if (setup == DW_SETUP_EXPIRED) c->unavailable = 1;
    return -1;
}

int i2c_dw_claim(struct i2cbus *c)
{
    if (!c->live || c->revoked || c->unavailable || c->transferring) return 0;
    c->transferring = 1;
    return 1;
}

void i2c_dw_release(struct i2cbus *c)
{
    c->transferring = 0;
}

/* Serialize the shared controller registers for both callers. */
static int controller_xfer(struct i2cbus *c, int addr, const u8 *w, int wn, u8 *rbuf, int rn,
                           int *address_nack, int timing, struct dw_request *req)
{
    struct i2c_dw_outcome *out = req ? req->out : NULL;
    u32 f = irq_save();
    int result, transition, pending = 0;
    int lost = c && grant_lost(c, req);
    int reserved = req && req->grant->reserved;
    if (!c || !c->live || lost || c->unavailable ||
        (reserved ? !c->transferring : !i2c_dw_claim(c))) {
        result = out ? I2C_IF_NOT_READY : -1;
        if (out && lost) out->revoked = I2C_REVOKE_BEFORE_COMMAND;
        if (c && c->live && !lost && !c->unavailable) result = I2C_XFER_BUSY;
        irq_restore(f);
        return result;
    }
    transition = c->timing != timing;
    irq_restore(f);
    result = bus_xfer(c, addr, w, wn, rbuf, rn, address_nack, timing, req, &pending);
    if (result && (out || transition)) {
        c->timing = 0;
        c->tar = -1;
        if (!c->unavailable && recover_transfer(c, pending) == DW_SETUP_EXPIRED)
            c->unavailable = 1;
    }
    f = irq_save();
    if (grant_lost(c, req)) {
        if (address_nack) *address_nack = 0;
        if (out) {
            out->revoked = I2C_TRANSFER_LOSS(out->issue);
            out->used = 0;
        }
        result = -1;
    }
    if (!reserved) i2c_dw_release(c);
    irq_restore(f);
    return result;
}

void i2c_dw_target_xfer(struct i2cbus *c, u8 addr, u8 speed, const u8 *w, u16 wn,
                        u8 *rbuf, u16 rn, const struct i2c_dw_grant *grant,
                        struct i2c_dw_outcome *out)
{
    int timing = speed == PLAT_I2C_SPEED_STANDARD ? CON_STANDARD : CON_FAST;
    struct dw_request req;
    u32 budget = DW_TARGET_WIRE_BUDGET_MS(speed, wn, rn);
    if (budget < I2C_XFER_TIMEOUT_MS) budget = I2C_XFER_TIMEOUT_MS;
    req.budget = budget;
    req.grant = grant;
    req.out = out;
    out->issue = I2C_ISSUE_NONE;
    out->revoked = I2C_REVOKE_NONE;
    out->typed = NULL;
    out->used = 0;
    out->native = budget > DW_TARGET_MAX_MS ? -1 :
                  controller_xfer(c, addr, w, wn, rbuf, rn, NULL, timing, &req);
}

int i2c_xfer(struct i2cbus *c, int addr, const u8 *w, int wn, u8 *rbuf, int rn)
{
    return controller_xfer(c, addr, w, wn, rbuf, rn, NULL, CON_FAST, NULL);
}

int i2c_discovery_probe(struct i2cbus *bus, u8 address)
{
    u8 byte;
    int address_nack = 0;
    int result = controller_xfer(bus, address, NULL, 0, &byte, 1, &address_nack, CON_FAST, NULL);
    if (address_nack) return 1;
    return result;
}

void i2c_store_fallback(struct i2cbus *bus, unsigned ack, int complete)
{
    u32 f = irq_save();
    if (bus->live && !bus->revoked) {
        bus->fallback_ack = ack;
        bus->fallback_complete = complete;
    }
    irq_restore(f);
}

int i2c_cached_fallback(u32 owner, u32 key, unsigned *ack)
{
    struct i2cbus *bus;
    u32 f = irq_save();
    int complete;
    bus = i2c_bus_live(owner, key);
    complete = bus && !bus->revoked && bus->fallback_complete;
    *ack = complete ? bus->fallback_ack : 0;
    irq_restore(f);
    return complete;
}
