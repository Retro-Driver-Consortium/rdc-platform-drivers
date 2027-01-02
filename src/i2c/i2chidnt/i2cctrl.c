/*
 * i2cctrl.c - DesignWare I2C master, controller ownership and ACPI discovery.
 * Split from i2chid.c, adapted from WINUSB 1.4.
 */
#ifndef USB_HARNESS
#include "ntdrv.h"
#endif
#include "usbinput.h"
#include "acpi.h"
#include "aml.h"
#include "gpio.h"
#include "platpm.h"
#include "pcibar.h"
#include "i2cctrl.h"
#ifdef PLAT_THC
#include "thc.h"
#endif

#if !defined(USB_HARNESS) && !defined(PLAT_I2C_WDM)
#include "i2cif_query.h"
#define LEGACY_LOGICAL_INVENTORY
#endif

#if defined(LEGACY_LOGICAL_INVENTORY) || defined(PLAT_NT_ACPI_IDENTITY)
static BOOLEAN DiscoveryIncomplete;
#define OMIT_CANDIDATE() (DiscoveryIncomplete = TRUE)
#else
#define OMIT_CANDIDATE() ((void)0)
#endif

#ifdef PLAT_NT_ACPI_IDENTITY
#include "nt_ident.h"
#include "i2c/9x/acpi_ident.h"
#endif

/* The legacy and the WDM images both collect the identity table. */
#ifdef PLAT_NT_ACPI_IDENTITY
#define IDENTITY_STORE
#endif

#ifndef USB_HARNESS
#define I2C_MUTEX KEVENT
#define LOCK_INIT(lock) KeInitializeEvent(&(lock), SynchronizationEvent, TRUE)
#define ACQUIRE(lock) KeWaitForSingleObject(&(lock), Executive, KernelMode, FALSE, NULL)
#define RELEASE(lock) KeSetEvent(&(lock), 0, FALSE)
#elif !defined(I2C_MUTEX)
#define LOCK_INIT(lock) ((void)0)
#define ACQUIRE(lock) ((void)0)
#define RELEASE(lock) ((void)0)
#endif

/* DesignWare registers */
#define DW_CON              0x00
#define DW_TAR              0x04
#define DW_DATA_CMD         0x10
#define DW_SS_HCNT          0x14
#define DW_SS_LCNT          0x18
#define DW_FS_HCNT          0x1C
#define DW_FS_LCNT          0x20
#define DW_INTR_MASK        0x30
#define DW_RAW_INTR         0x34
#define DW_CLR_INTR         0x40
#define DW_CLR_TX_ABRT      0x54
#define DW_CLR_STOP_DET     0x60
#define DW_ENABLE           0x6C
#define DW_STATUS           0x70
#define DW_TXFLR            0x74
#define DW_RXFLR            0x78
#define DW_SDA_HOLD         0x7C
#define DW_ABRT_SOURCE      0x80
#define DW_ENABLE_STATUS    0x9C
#define DW_COMP_PARAM1      0xF4
#define DW_COMP_VERSION     0xF8
#define DW_COMP_TYPE        0xFC
#define DW_TYPE_VALUE       0x44570140UL

#define CON_MASTER          0x0001
#define CON_STD             0x0002
#define CON_FAST            0x0004
#define CON_RESTART_EN      0x0020
#define CON_SLAVE_DISABLE   0x0040

#define CMD_READ            0x0100
#define CMD_STOP            0x0200
#define CMD_RESTART         0x0400

#define INT_TX_ABRT         0x0040
#define INT_STOP_DET        0x0200

#define ST_ACTIVITY         0x0001
#define ST_TFE              0x0004
#define ST_RFNE             0x0008


#define MAX_CTRL            12
#define MAX_CAND            24
#ifdef LEGACY_LOGICAL_INVENTORY
typedef char NT_I2C_INVENTORY_CAP_CHECK[MAX_CAND <= NT_I2C_INVENTORY_MAX ? 1 : -1];
#endif
#define WAKE_RETRY_MS       250
#define WAKE_RETRIES        8
#define LINE_CHECK_MS       100
#define LINE_MISSES         3

typedef struct _DW_CTRL {
#ifdef I2C_MUTEX
    I2C_MUTEX Lock;
#endif
    volatile BOOLEAN Ready;
    ULONG       Bar;                /* PCI BAR backing Regs */
    BOOLEAN     Gone;
    volatile BOOLEAN WakeFailed;
    UCHAR       WakeRetries;
    ULONG       WakeFailedAt;
    UCHAR      *Regs;
#ifdef PLAT_I2C_WDM
    ULONGLONG   AssignedBase;
    ULONG       AssignedLength;
#else
    ULONG       Window;             /* length from an evaluated _CRS, else 0 */
#endif
    ULONG       Phys;
    UCHAR       Bus, Dev, Fn;
    UCHAR       Pci;
    USHORT      Vendor, Device;
    ULONG       ClkMhz;
    UCHAR       Kind;               /* dwi2cids.h: 1 Bay Trail, 2 Haswell, else by the clock */
    ULONG       Priv;               /* LPSS private reset register offset, 0 = none */
    ULONG       Rst;                /* the reset value written there (3 or 7) */
    ULONG       TxDepth, RxDepth;
    UCHAR       BiosFast;
#ifdef PLAT_THC
    THC        *Thc;                /* a Touch Host Controller: no register of the above is its */
#endif
    UCHAR       Busy;               /* an asynchronous read is in the FIFO */
    UCHAR       BusyLen;
    void       *Owner;
    UCHAR       Errors;
    ULONG       BusySince;
    char        AcpiName[5];
    char        ControllerPath[AML_PATH];
    char        WakePath[AML_PATH];
    char        Name[40];
} DW_CTRL;

typedef struct _I2C_CAND {
    UCHAR       Addr;
    UCHAR       Fast;
    UCHAR       NRegs;
    UCHAR       FromAcpi;
    USHORT      Regs[4];
    char        Ctrl[5];
    char        Hid[10];
    /* from the AML interpreter (conditional _CRS / _DSM / _PS0 / GPIO) */
    UCHAR       FromAml;
    char        Path[AML_PATH];     /* device path, for _PS0 / _PS3 */
    char        CtrlPath[AML_PATH]; /* I2C controller path, for its _PS0 */
    UCHAR       HasInt, IntActiveLow, IntLevel;
    char        IntCtrl[5];
    USHORT      IntPin;
    UCHAR       HasRst, RstActiveLow;
    char        RstCtrl[5];
    USHORT      RstPin;
#ifdef PLAT_NT_ACPI_IDENTITY
    struct acpi_ident_node Node;
    UCHAR IdentityIndex;
    /* The controller the candidate's descriptors name, from the evaluated
       _CRS or else the table bytes; "" when they differ or one is no
       absolute path. */
    UCHAR       Routed;
    char        Route[AML_PATH];
#endif
} I2C_CAND;
static DW_CTRL *Ctrls[MAX_CTRL];
static int NCtrl;
#ifdef PLAT_I2C_WDM
static DW_CTRL Assigned[MAX_CTRL];       /* target handles can outlive REMOVE */
#endif
static I2C_CAND Cands[MAX_CAND];
static int NCand;
/* protocol nodes (i2cbus.h, I2C_PROTOCOL), kept apart from the HID candidates */
static I2C_CAND Protos[I2C_PROTOCOL_MAX];
static UCHAR ProtoFamily[I2C_PROTOCOL_MAX];
static int NProto;
static ULONG Mode;
static BOOLEAN ModeRead;

static ULONG GetMode(void)
{
    if (!ModeRead) {
        ModeRead = TRUE;
        Mode = OsGetConfig("I2cHid", 1);
    }
    return Mode;
}

void I2cControllerSetMode(ULONG Value)
{
    Mode = Value;
    ModeRead = TRUE;
}

/* Plug and Play ownership (record 0002, section 5): I2cOwnedCount names how
   many of I2cOwned0 .. I2cOwned7 hold the physical MMIO base (low 32 bits) of
   an I2C controller the host owns. A controller is owned when the base the
   module maps (AcpiScan's Memory32Fixed, or a fixed AMD FCH address) is one of
   them. An absent count permits all addresses and an explicitly empty list
   permits none. The host probes its owned PCI functions through I2cPciProbe
   independently of the address list. */
#define OWNED_MAX           8

static ULONG OwnedCount;
static ULONG OwnedList[OWNED_MAX];
static BOOLEAN OwnedRead;

static BOOLEAN FilterAddresses(void)
{
#ifdef PLAT_I2C_WDM
    return TRUE;
#else
    ULONG i;

    if (!OwnedRead) {
        OwnedRead = TRUE;
        OwnedCount = OsGetConfig("I2cOwnedCount", 0xFFFFFFFFUL);
        for (i = 0; i < OWNED_MAX; i++) {
            char name[16];
            UsbFormat(name, sizeof(name), "I2cOwned%u", i);
            OwnedList[i] = OsGetConfig(name, 0);
        }
    }
    return (BOOLEAN)(OwnedCount != 0xFFFFFFFFUL);
#endif
}

#define MAX_CONTROLLER_RANGES 64
#define NO_PCI_ADDRESS (~0UL)
typedef struct {
    ULONG Base, Length, PciAddress;
    char Path[AML_PATH];
    BOOLEAN Fixed;                    /* AMD FCH page without a namespace path */
} CONTROLLER_RANGE;
typedef struct {
    CONTROLLER_RANGE Ranges[MAX_CONTROLLER_RANGES];
    int Count;
    BOOLEAN Full;
    ULONGLONG OverflowStart, OverflowEnd;
} CONTROLLER_RANGES;

static CONTROLLER_RANGES PciRanges, AcpiRanges;

static BOOLEAN SamePath(const char *a, const char *b);
static BOOLEAN CopyAcpiPath(char *d, ULONG capacity, const char *s);

static ULONG PciKey(UCHAR Bus, UCHAR Dev, UCHAR Fn)
{
    return ((ULONG)Bus << 8) | ((ULONG)Dev << 3) | Fn;
}

static void RememberRange(CONTROLLER_RANGES *Set, ULONG Base, ULONG Length,
                          ULONG Address, const char *Path)
{
    int i;
    CONTROLLER_RANGE *range;
    char path[AML_PATH] = {0};
    BOOLEAN fixed = (BOOLEAN)(Address == NO_PCI_ADDRESS && Path == NULL);

    if (Path != NULL && !CopyAcpiPath(path, sizeof(path), Path)) path[0] = 0;
    for (i = 0; i < Set->Count; i++) {
        range = &Set->Ranges[i];
        if (range->Base == Base && range->PciAddress == Address &&
            range->Fixed == fixed && SamePath(range->Path, path)) {
            if (range->Length < Length) range->Length = Length;
            return;
        }
    }
    if (Set->Count == MAX_CONTROLLER_RANGES) {
        ULONGLONG end = (ULONGLONG)Base + Length;

        if (!Set->Full) UsbLog(LOG_INFO, "i2c: grouping excess controller ranges for AML\n");
        if (!Set->Full || Base < Set->OverflowStart) Set->OverflowStart = Base;
        if (!Set->Full || end > Set->OverflowEnd) Set->OverflowEnd = end;
        Set->Full = TRUE;
        return;
    }
    range = &Set->Ranges[Set->Count++];
    range->Base = Base;
    range->Length = Length;
    range->PciAddress = Address;
    UsbMemCpy(range->Path, path, sizeof(path));
    range->Fixed = fixed;
}

static BOOLEAN CheckControllerRanges(const CONTROLLER_RANGES *Set, const DW_CTRL *Ctrl,
                                     ULONGLONG Base, ULONGLONG End)
{
    int i;

    if (Set->Full && Base < Set->OverflowEnd && Set->OverflowStart < End)
        return FALSE;
    for (i = 0; i < Set->Count; i++) {
        const CONTROLLER_RANGE *r = &Set->Ranges[i];

        if (Base >= (ULONGLONG)r->Base + r->Length || r->Base >= End) continue;
        if (Ctrl != NULL) {
            if (r->PciAddress != NO_PCI_ADDRESS) {
                if (Ctrl->Pci && r->PciAddress == PciKey(Ctrl->Bus, Ctrl->Dev, Ctrl->Fn)) continue;
            } else if (r->Path[0]) {
                if (SamePath(r->Path, Ctrl->ControllerPath)) continue;
            } else if (r->Fixed && !Ctrl->Pci && r->Base == Ctrl->Phys) {
                continue;              /* fixed FCH page */
            }
        }
        return FALSE;
    }
    return TRUE;
}

BOOLEAN I2cAllowAmlMemory(const void *Context, ULONGLONG Base, ULONGLONG Length)
{
    const DW_CTRL *ctrl = (const DW_CTRL *)Context;
    const ULONGLONG limit = (ULONGLONG)0xFFFFFFFFUL + 1;
    ULONGLONG end;
    int i;

    if (Base >= limit || Length == 0 || Length > limit - Base) return FALSE;
    end = Base + Length;
    if (!CheckControllerRanges(&AcpiRanges, ctrl, Base, end) ||
        !CheckControllerRanges(&PciRanges, ctrl, Base, end)) return FALSE;
    for (i = 0; i < NCtrl; i++) {
#ifdef PLAT_I2C_WDM
        ULONGLONG start = Ctrls[i]->AssignedBase;
#else
        ULONGLONG start = Ctrls[i]->Phys;
#endif

#ifdef PLAT_I2C_WDM
        ULONG length = Ctrls[i]->AssignedLength;
#else
        ULONG length = 0x1000;
#endif
        if (Ctrls[i] != ctrl && Base < start + length && start < end) return FALSE;
    }
    return TRUE;
}

/* A power method writes to the registers of its own controller and to the
   GPIO controllers its device names, and to nothing else. Firmware computes
   some of these addresses from tables that are empty without an ACPI system,
   and would then write to low memory. */
static BOOLEAN AllowAmlWrite(const void *Context, ULONGLONG Base, ULONGLONG Length)
{
    const DW_CTRL *ctrl = (const DW_CTRL *)Context;
#ifdef PLAT_I2C_WDM
    ULONGLONG start = ctrl->AssignedBase, size = ctrl->AssignedLength;
#else
    ULONGLONG start = ctrl->Phys, size = 0x1000;
#endif
    int i;

    if (Base >= start && Length <= size && Base - start <= size - Length) return TRUE;
    for (i = 0; ctrl->Pci && i < PciRanges.Count; i++) {
        const CONTROLLER_RANGE *r = &PciRanges.Ranges[i];

        if (r->PciAddress == PciKey(ctrl->Bus, ctrl->Dev, ctrl->Fn) && Base >= r->Base &&
            Length <= r->Length && Base - r->Base <= r->Length - Length) return TRUE;
    }
    return GpioOwnsRange((ULONG)Base, (ULONG)Length);
}

void I2cPciInventoryBegin(void)
{
    UsbMemSet(&PciRanges, 0, sizeof(PciRanges));
}

/* Inventory memory BARs without sizing them or enabling decode. The AML
   mapper addresses the low 4 GiB. SystemIO is always denied by its policy. */
static void RememberPciBars(CONTROLLER_RANGES *Set, UCHAR Bus, UCHAR Dev, UCHAR Fn)
{
    ULONG off, last, type, address = PciKey(Bus, Dev, Fn);
    int i, kept = 0;

    /* Refresh the function as a unit, including BARs that became unusable. */
    for (i = 0; i < Set->Count; i++) {
        if (Set->Ranges[i].PciAddress != address)
            Set->Ranges[kept++] = Set->Ranges[i];
    }
    Set->Count = kept;
    type = OsPciRead(Bus, Dev, Fn, 0x0E, 1) & 0x7F;
    if (type > 1) return;
    last = type == 1 ? 0x14 : 0x24;
    for (off = 0x10; off <= last; off += 4) {
        ULONG bar = OsPciRead(Bus, Dev, Fn, off, 4);
        ULONG base = bar & ~0xFUL;

        if (bar & 1) continue;
        if ((bar & 6) == 4) {
            if (off == last) break;
            off += 4;
            if (OsPciRead(Bus, Dev, Fn, off, 4)) continue;
        } else if ((bar & 6) != 0) {
            continue;
        }
        if (base) RememberRange(Set, base, 0x1000, address, NULL);
    }
}

void I2cPciRemember(UCHAR Bus, UCHAR Dev, UCHAR Fn)
{
    RememberPciBars(&PciRanges, Bus, Dev, Fn);
}

static BOOLEAN Owned(ULONG Base)
{
    ULONG i;

#ifdef PLAT_I2C_WDM
    for (i = 0; i < (ULONG)NCtrl; i++)
        if (Ctrls[i]->AssignedBase == Base) return TRUE;
    return FALSE;
#else

    if (!FilterAddresses()) {
        return TRUE;
    }
    for (i = 0; i < OWNED_MAX && i < OwnedCount; i++) {
        if (OwnedList[i] == Base) {
            return TRUE;
        }
    }
    return FALSE;
#endif
}

#define RD(c, r)        MmioRd32((c)->Regs + (r))
#define WR(c, r, v)     MmioWr32((c)->Regs + (r), (v))

/* ------------------------------------------------------------------ */
/* Controller tables                                                    */
/* ------------------------------------------------------------------ */

/* Intel LPSS I2C functions (Sunrise Point and later) and their input clock
   in MHz, from the Linux intel-lpss-pci driver */
static const struct { USHORT Id; USHORT Mhz; } LpssIds[] = {
#define DW_PCI(Id, Mhz) { 0x##Id, Mhz },
#define DW_OLD(Id)
#define DW_ACPI(Id, Kind, Mhz)
#include "dwi2cids.h"
#undef DW_ACPI
#undef DW_OLD
#undef DW_PCI
};

/* Bay Trail, Cherry Trail / Braswell, Haswell / Broadwell LPSS: private
   registers at 0x800, fixed SCL counts */
static const USHORT OldLpss[] = {
#define DW_PCI(Id, Mhz)
#define DW_OLD(Id) 0x##Id,
#define DW_ACPI(Id, Kind, Mhz)
#include "dwi2cids.h"
#undef DW_ACPI
#undef DW_OLD
#undef DW_PCI
};

static ULONG LpssClock(USHORT Id)
{
    ULONG i;

    for (i = 0; i < sizeof(LpssIds) / sizeof(LpssIds[0]); i++) {
        if (LpssIds[i].Id == Id) {
            return LpssIds[i].Mhz;
        }
    }
    return 0;
}

static BOOLEAN IsOldLpss(USHORT Id)
{
    ULONG i;

    for (i = 0; i < sizeof(OldLpss) / sizeof(OldLpss[0]); i++) {
        if (OldLpss[i] == Id) {
            return TRUE;
        }
    }
    return FALSE;
}

BOOLEAN I2cPciMatch(ULONG Id, ULONG Class)
{
    USHORT did = (USHORT)(Id >> 16);

    return (BOOLEAN)((Id & 0xFFFF) == 0x8086 &&
                     ((Class >> 8) == 0x0C80 || LpssClock(did) != 0 || IsOldLpss(did)));
}

/* ------------------------------------------------------------------ */
/* DesignWare master                                                    */
/* ------------------------------------------------------------------ */

static int DwDisable(DW_CTRL *c)
{
    int t;

    for (t = 0; t < 200; t++) {
        WR(c, DW_ENABLE, t < 100 ? 0 : 2);
        if (!(RD(c, DW_ENABLE_STATUS) & 1)) {
            return I2C_OK;
        }
        OsStallUs(25);
    }
    return I2C_TIMEOUT;
}

static int DwSetup(DW_CTRL *c, UCHAR Addr, UCHAR Fast)
{
    if (DwDisable(c) != I2C_OK) {
        return I2C_TIMEOUT;
    }
    WR(c, DW_CON, CON_MASTER | (Fast ? CON_FAST : CON_STD) | CON_RESTART_EN | CON_SLAVE_DISABLE);
    WR(c, DW_TAR, Addr);
    WR(c, DW_INTR_MASK, 0);
    (void)RD(c, DW_CLR_INTR);
    WR(c, DW_ENABLE, 1);
    return I2C_OK;
}

static int DwAbort(DW_CTRL *c)
{
    ULONG src = RD(c, DW_ABRT_SOURCE);

    (void)RD(c, DW_CLR_TX_ABRT);
    (void)RD(c, DW_CLR_INTR);
    return (src & 0x0F) ? I2C_NACK : I2C_ERR;
}

/* finishes a read that was put into the FIFO */
static int DwCollect(DW_CTRL *c, UCHAR *Buf, ULONG Len, BOOLEAN Wait)
{
    ULONG start = OsTimeMs();

    for (;;) {
        ULONG raw = RD(c, DW_RAW_INTR);
        if (raw & INT_TX_ABRT) {
            c->Busy = 0;
            return DwAbort(c);
        }
        if (RD(c, DW_RXFLR) >= Len) {
            ULONG i;
            for (i = 0; i < Len; i++) {
                Buf[i] = (UCHAR)RD(c, DW_DATA_CMD);
            }
            c->Busy = 0;
            (void)RD(c, DW_CLR_STOP_DET);
            return I2C_OK;
        }
        if (OsTimeMs() - start > 100 || OsTimeMs() - c->BusySince > 100) {
            c->Busy = 0;
            DwDisable(c);
            return I2C_TIMEOUT;
        }
        if (!Wait) {
            return I2C_PENDING;
        }
        OsStallUs(20);
    }
}

/* any write and / or read, waiting for the end; the FIFO is kept filled so
   that the controller does not end the transfer early */
static int DwXfer(DW_CTRL *c, UCHAR Addr, UCHAR Fast, const UCHAR *W, ULONG Wl, UCHAR *R, ULONG Rl)
{
    ULONG total = Wl + Rl;
    ULONG pushed = 0, got = 0;
    ULONG budget = 20000 + total * (Fast ? 60 : 200);
    ULONG waited = 0;
    OS_IRQL irql;
    int r = I2C_OK;

    if (total == 0) {
        return I2C_OK;
    }
    if (DwSetup(c, Addr, Fast) != I2C_OK) {
        return I2C_TIMEOUT;
    }
    irql = OsRaise();
    for (;;) {
        ULONG raw = RD(c, DW_RAW_INTR);
        if (raw & INT_TX_ABRT) {
            r = DwAbort(c);
            break;
        }
        while (pushed < total && RD(c, DW_TXFLR) < c->TxDepth &&
               (pushed < Wl || pushed - Wl - got < c->RxDepth - 1)) {
            ULONG cmd;
            if (pushed < Wl) {
                cmd = W[pushed];
            } else {
                cmd = CMD_READ;
                if (pushed == Wl && Wl != 0) {
                    cmd |= CMD_RESTART;
                }
            }
            if (pushed == total - 1) {
                cmd |= CMD_STOP;
            }
            WR(c, DW_DATA_CMD, cmd);
            pushed++;
        }
        while (got < Rl && (RD(c, DW_STATUS) & ST_RFNE)) {
            R[got++] = (UCHAR)RD(c, DW_DATA_CMD);
        }
        if (pushed == total && got == Rl && (raw & INT_STOP_DET)) {
            break;
        }
        if (pushed == total && got == Rl && (RD(c, DW_STATUS) & (ST_ACTIVITY | ST_TFE)) == ST_TFE) {
            if (RD(c, DW_RAW_INTR) & INT_TX_ABRT) {
                r = DwAbort(c);
            }
            break;
        }
        if (waited > budget) {
            r = I2C_TIMEOUT;
            break;
        }
        OsStallUs(10);
        waited += 10;
    }
    OsLower(irql);
    (void)RD(c, DW_CLR_STOP_DET);
    if (r == I2C_TIMEOUT) {
        DwDisable(c);
    }
    return r;
}

/* puts a plain read into the FIFO; DwCollect picks the data up later */
static int DwStartRead(DW_CTRL *c, UCHAR Addr, UCHAR Fast, ULONG Len, void *Owner)
{
    ULONG i;

    if (Len == 0 || Len > c->TxDepth || Len > c->RxDepth || Len > 64) {
        return I2C_ERR;
    }
    if (DwSetup(c, Addr, Fast) != I2C_OK) {
        return I2C_TIMEOUT;
    }
    for (i = 0; i < Len; i++) {
        WR(c, DW_DATA_CMD, CMD_READ | (i == Len - 1 ? CMD_STOP : 0));
    }
    c->Busy = 1;
    c->Owner = Owner;
    c->BusyLen = (UCHAR)Len;
    c->BusySince = OsTimeMs();
    return I2C_OK;
}

static ULONG Count(ULONG Mhz, ULONG Ns, ULONG Sub)
{
    ULONG v = (Mhz * Ns + 500) / 1000;
    return v > Sub + 8 ? v - Sub : 8;
}

/* the LPSS private registers of an ACPI controller's kind (dwi2cids.h) and the
   value that ends its reset */
static ULONG KindPriv(UCHAR Kind)
{
    return Kind == 1 || Kind == 2 ? 0x800 : Kind == 3 ? 0x200 : 0;
}

static ULONG KindReset(UCHAR Kind)
{
    return Kind == 3 ? 7 : 3;
}

/* take a controller out of the LPSS private reset, as the probe and the ACPI
   scan do before DwInit; Priv 0 means the controller has no such reset */
static void DwReset(DW_CTRL *c)
{
    if (c->Priv == 0) {
        return;
    }
    if ((MmioRd32(c->Regs + c->Priv + 4) & c->Rst) != c->Rst &&
        MmioRd32(c->Regs + c->Priv + 4) != 0xFFFFFFFFUL) {
        MmioWr32(c->Regs + c->Priv + 4, 0);
        OsStallUs(10);
        MmioWr32(c->Regs + c->Priv + 4, c->Rst);
        OsStallUs(100);
    }
}

static void DwInit(DW_CTRL *c, int Kind)
{
    ULONG p = RD(c, DW_COMP_PARAM1);
    ULONG ver = RD(c, DW_COMP_VERSION);

    c->TxDepth = ((p >> 16) & 0xFF) + 1;
    c->RxDepth = ((p >> 8) & 0xFF) + 1;
    if (p == 0 || c->TxDepth < 2 || c->RxDepth < 2) {
        c->TxDepth = c->RxDepth = 16;
    }
    c->BiosFast = (UCHAR)(((RD(c, DW_CON) >> 1) & 3) == 2);    /* 3 is the reset value */
    DwDisable(c);
    /* SCL counts: the firmware's when it set them, else from the clock */
    if (RD(c, DW_SS_HCNT) == 0 || RD(c, DW_SS_LCNT) == 0 || RD(c, DW_FS_HCNT) == 0 || RD(c, DW_FS_LCNT) == 0) {
        if (Kind == 1) {                            /* Bay Trail / Cherry Trail */
            WR(c, DW_SS_HCNT, 0x200); WR(c, DW_SS_LCNT, 0x200);
            WR(c, DW_FS_HCNT, 0x55); WR(c, DW_FS_LCNT, 0x99);
        } else if (Kind == 2) {                     /* Haswell / Broadwell */
            WR(c, DW_SS_HCNT, 0x1B0); WR(c, DW_SS_LCNT, 0x1FB);
            WR(c, DW_FS_HCNT, 0x48); WR(c, DW_FS_LCNT, 0xA0);
        } else {
            ULONG m = c->ClkMhz ? c->ClkMhz : 100;
            WR(c, DW_SS_HCNT, Count(m, 4000 + 300, 3));
            WR(c, DW_SS_LCNT, Count(m, 4700 + 300, 1));
            WR(c, DW_FS_HCNT, Count(m, 600 + 300, 3));
            WR(c, DW_FS_LCNT, Count(m, 1300 + 300, 1));
        }
        if (ver >= 0x3131312AUL && (RD(c, DW_SDA_HOLD) & 0xFFFF) == 0) {
            WR(c, DW_SDA_HOLD, Kind == 1 ? 6 : Kind == 2 ? 9 : Count(c->ClkMhz ? c->ClkMhz : 100, 300, 0));
        }
    }
    WR(c, DW_INTR_MASK, 0);
    (void)RD(c, DW_CLR_INTR);
}

#ifdef PLAT_I2C_WDM
static DW_CTRL *AddCtrl(ULONGLONG Phys, UCHAR *Regs, const char *What)
#else
static DW_CTRL *AddCtrl(ULONG Phys, UCHAR *Regs, const char *What)
#endif
{
    DW_CTRL *c;
    int i;

    for (i = 0; i < NCtrl; i++) {
#ifdef PLAT_I2C_WDM
        if (Ctrls[i]->AssignedBase == Phys) {
#else
        if (Ctrls[i]->Phys == Phys) {
#endif
            return NULL;
        }
    }
    if (NCtrl >= MAX_CTRL) {
        return NULL;
    }
#ifdef PLAT_I2C_WDM
    c = &Assigned[NCtrl];
#else
    c = (DW_CTRL *)OsAlloc(sizeof(DW_CTRL));
#endif
    if (c == NULL) {
        return NULL;
    }
    c->Phys = (ULONG)Phys;
#ifdef PLAT_I2C_WDM
    c->AssignedBase = Phys;
#endif
    c->Regs = Regs;
    UsbFormat(c->Name, sizeof(c->Name), "%s", What);
    LOCK_INIT(c->Lock);
    Ctrls[NCtrl++] = c;
    return c;
}

static UCHAR FindCap(UCHAR Bus, UCHAR Dev, UCHAR Fn, UCHAR Id)
{
    UCHAR p;
    int n = 0;

    if (!(OsPciRead(Bus, Dev, Fn, 0x06, 2) & 0x10)) {
        return 0;
    }
    p = (UCHAR)(OsPciRead(Bus, Dev, Fn, 0x34, 1) & 0xFC);
    while (p && n++ < 48) {
        if (OsPciRead(Bus, Dev, Fn, p, 1) == Id) {
            return p;
        }
        p = (UCHAR)(OsPciRead(Bus, Dev, Fn, p + 1, 1) & 0xFC);
    }
    return 0;
}

/* called by the PCI scan for every function */
void I2cPciProbe(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Id, ULONG Class)
{
    USHORT vid = (USHORT)Id, did = (USHORT)(Id >> 16);
    ULONG clk = 0, bar, priv = 0x200, rst = 7;
    int kind = 0;
    UCHAR *regs;
    UCHAR pm;
    DW_CTRL *c;

    if (GetMode() == 0 || !I2cPciMatch(Id, Class)) {
        return;
    }
    clk = LpssClock(did);
    if (IsOldLpss(did)) {
        kind = (did >= 0x9C00) ? 2 : 1;
        priv = 0x800;
        rst = 3;
        clk = (kind == 1) ? 133 : 100;
    }
    I2cPciRemember(Bus, Dev, Fn);
    bar = OsPciRead(Bus, Dev, Fn, 0x10, 4);
    if ((bar & 1) || (bar & ~0xFFFUL) == 0) {
        return;
    }
    if (((bar >> 1) & 3) == 2 && OsPciRead(Bus, Dev, Fn, 0x14, 4) != 0) {
        ULONG base = UsbPciRelocateBar(Bus, Dev, Fn, 0x10);
        if (base == 0) {
            return;
        }
        bar = base | (bar & 0xFUL);
        I2cPciRemember(Bus, Dev, Fn);
    }
    pm = FindCap(Bus, Dev, Fn, 0x01);
    if (pm && (OsPciRead(Bus, Dev, Fn, pm + 4, 2) & 3) != 0) {
        OsPciWrite(Bus, Dev, Fn, pm + 4, OsPciRead(Bus, Dev, Fn, pm + 4, 2) & ~3UL, 2);
        OsSleepMs(10);
    }
    OsPciWrite(Bus, Dev, Fn, 4, OsPciRead(Bus, Dev, Fn, 4, 2) | 0x0002, 2);
    regs = (UCHAR *)OsMapMmio(Bus, bar & ~0xFFFUL, 0x1000);
    if (regs == NULL) {
        return;
    }
    /* take the function out of reset (only the known LPSS functions) */
    if ((clk != 0 || kind != 0) && (MmioRd32(regs + priv + 4) & rst) != rst) {
        MmioWr32(regs + priv + 4, 0);
        OsStallUs(10);
        MmioWr32(regs + priv + 4, rst);
        OsStallUs(100);
    }
    if (MmioRd32(regs + DW_COMP_TYPE) != DW_TYPE_VALUE) {
        if (clk != 0 || kind != 0) {
            UsbLog(LOG_INFO, "i2c %02x:%02x.%u: %04x:%04x is not a DesignWare I2C controller (%08x)\n", Bus, Dev, Fn,
                   vid, did, MmioRd32(regs + DW_COMP_TYPE));
        }
        OsUnmapMmio(regs, 0x1000);
        return;
    }
    c = AddCtrl(bar & ~0xFFFUL, regs, "");
    if (c == NULL) {
        OsUnmapMmio(regs, 0x1000);
        return;
    }
    c->Pci = 1;
    c->Bar = bar;
    c->Bus = Bus;
    c->Dev = Dev;
    c->Fn = Fn;
    c->Vendor = vid;
    c->Device = did;
    c->ClkMhz = clk;
    UsbFormat(c->Name, sizeof(c->Name), "%02x:%02x.%u", Bus, Dev, Fn);
    c->Kind = (UCHAR)kind;
    c->Priv = (clk != 0 || kind != 0) ? priv : 0;
    c->Rst = rst;
    DwInit(c, kind);
}

/* ------------------------------------------------------------------ */
/* ACPI                                                                 */
/* ------------------------------------------------------------------ */

static BOOLEAN NameChar(UCHAR ch, BOOLEAN First)
{
    if ((ch >= 'A' && ch <= 'Z') || ch == '_') {
        return TRUE;
    }
    return (BOOLEAN)(!First && ch >= '0' && ch <= '9');
}

static BOOLEAN SegOk(const UCHAR *p)
{
    return (BOOLEAN)(NameChar(p[0], TRUE) && NameChar(p[1], FALSE) && NameChar(p[2], FALSE) && NameChar(p[3], FALSE));
}

static ULONG PkgLen(const UCHAR *p, ULONG Avail, ULONG *Hdr)
{
    ULONG n = p[0] >> 6, len, i;

    if (Avail < n + 1) {
        return 0;
    }
    if (n == 0) {
        *Hdr = 1;
        return p[0] & 0x3F;
    }
    len = p[0] & 0x0F;
    for (i = 0; i < n; i++) {
        len |= (ULONG)p[1 + i] << (4 + 8 * i);
    }
    *Hdr = n + 1;
    return len;
}

/* decodes a NameString; Last gets its last segment; returns its length */
static ULONG NameStr(const UCHAR *p, ULONG Avail, char *Last)
{
    ULONG o = 0, segs = 1;

    while (o < Avail && (p[o] == '\\' || p[o] == '^')) {
        o++;
    }
    if (o >= Avail) {
        return 0;
    }
    if (p[o] == 0x2E) {
        segs = 2;
        o++;
    } else if (p[o] == 0x2F) {
        if (o + 1 >= Avail) {
            return 0;
        }
        segs = p[o + 1];
        o += 2;
    } else if (p[o] == 0x00) {
        return 0;
    }
    if (segs == 0 || o + segs * 4 > Avail) {
        return 0;
    }
    while (segs--) {
        if (!SegOk(p + o)) {
            return 0;
        }
        if (segs == 0 && Last != NULL) {
            UsbMemCpy(Last, p + o, 4);
            Last[4] = 0;
        }
        o += 4;
    }
    return o;
}

typedef struct _AML_DEV {
    ULONG Body;     /* first byte after the name */
#ifdef PLAT_NT_ACPI_IDENTITY
    ULONG Operator;
#endif
    ULONG End;
    char  Name[5];
} AML_DEV;

/* the innermost Device () that contains Pos */
static BOOLEAN DeviceAt(const UCHAR *T, ULONG Len, ULONG Pos, AML_DEV *D)
{
    ULONG i;
    BOOLEAN found = FALSE;

    for (i = 36; i + 8 < Len && i < Pos; i++) {
        ULONG hdr, plen, nl;
        char name[5];
        if (T[i] != 0x5B || T[i + 1] != 0x82) {
            continue;
        }
        plen = PkgLen(T + i + 2, Len - i - 2, &hdr);
        if (plen < hdr + 4 || i + 2 + plen > Len || i + 2 + plen <= Pos) {
            continue;
        }
        nl = NameStr(T + i + 2 + hdr, plen - hdr, name);
        if (nl == 0) {
            continue;
        }
        if (!found || i + 2 + hdr + nl > D->Body) {
            D->Body = i + 2 + hdr + nl;
#ifdef PLAT_NT_ACPI_IDENTITY
            D->Operator = i - 36;
#endif
            D->End = i + 2 + plen;
            UsbMemCpy(D->Name, name, 5);
            found = TRUE;
        }
    }
    return found;
}

static BOOLEAN Find(const UCHAR *T, ULONG From, ULONG To, const UCHAR *Pat, ULONG N, ULONG *At)
{
    ULONG i;

    for (i = From; i + N <= To; i++) {
        if (T[i] == Pat[0] && UsbMemCmp(T + i, Pat, N) == 0) {
            if (At != NULL) {
                *At = i;
            }
            return TRUE;
        }
    }
    return FALSE;
}

static void EisaStr(const UCHAR *b, char *Out)
{
    USHORT v = (USHORT)((b[0] << 8) | b[1]);
    static const char hex[] = "0123456789ABCDEF";

    Out[0] = (char)('@' + ((v >> 10) & 0x1F));
    Out[1] = (char)('@' + ((v >> 5) & 0x1F));
    Out[2] = (char)('@' + (v & 0x1F));
    Out[3] = hex[b[2] >> 4];
    Out[4] = hex[b[2] & 15];
    Out[5] = hex[b[3] >> 4];
    Out[6] = hex[b[3] & 15];
    Out[7] = 0;
}

/* the _HID of a device as text */
static void DevHid(const UCHAR *T, const AML_DEV *D, char *Out, ULONG Size)
{
    static const UCHAR pat[] = { 0x08, '_', 'H', 'I', 'D' };
    ULONG at, i;

    Out[0] = 0;
    if (!Find(T, D->Body, D->End, pat, 5, &at) || at + 6 >= D->End) {
        return;
    }
    at += 5;
    if (T[at] == 0x0D) {
        for (i = 0; i + 1 < Size && at + 1 + i < D->End && T[at + 1 + i] >= 0x20 && T[at + 1 + i] < 0x7F; i++) {
            Out[i] = (char)T[at + 1 + i];
        }
        Out[i] = 0;
    } else if (T[at] == 0x0C && at + 5 <= D->End && Size >= 8) {
        EisaStr(T + at + 1, Out);
    }
}

static BOOLEAN IsHidI2c(const UCHAR *T, const AML_DEV *D)
{
    static const UCHAR eisa[] = { 0x0C, 0x41, 0xD0, 0x0C, 0x50 };
    static const UCHAR s1[] = { 0x0D, 'P', 'N', 'P', '0', 'C', '5', '0', 0 };
    static const UCHAR s2[] = { 0x0D, 'A', 'C', 'P', 'I', '0', 'C', '5', '0', 0 };

    return (BOOLEAN)(Find(T, D->Body, D->End, eisa, sizeof(eisa), NULL) ||
                     Find(T, D->Body, D->End, s1, sizeof(s1), NULL) ||
                     Find(T, D->Body, D->End, s2, sizeof(s2), NULL));
}

/* constants returned by the _DSM of a HID over I2C device: the register of
   the HID descriptor */
static void DsmRegs(const UCHAR *T, const AML_DEV *D, I2C_CAND *Cd)
{
    static const UCHAR dsm[] = { '_', 'D', 'S', 'M' };
    ULONG at, i, end;

    ULONG from = D->Body, hs;

    for (;;) {
        if (!Find(T, from, D->End, dsm, 4, &at) || at < 2) {
            return;
        }
        /* Method (_DSM, 4, ...): 14 PkgLength _DSM */
        end = 0;
        for (hs = 1; hs <= 4 && at > hs; hs++) {
            ULONG hdr, plen;
            if (T[at - hs - 1] == 0x14 && (plen = PkgLen(T + at - hs, hs, &hdr)) != 0 && hdr == hs &&
                at - hs + plen <= D->End) {
                end = at - hs + plen;
                break;
            }
        }
        if (end != 0) {
            break;
        }
        from = at + 4;
    }
    for (i = at + 4; i + 2 < end && Cd->NRegs < 4; i++) {
        ULONG v;
        if (T[i] != 0xA4) {
            continue;
        }
        if (T[i + 1] == 0x0A) {
            v = T[i + 2];
        } else if (T[i + 1] == 0x0B && i + 3 < end) {
            v = GET16(T + i + 2);
        } else if (T[i + 1] == 0x01) {
            v = 1;
        } else {
            continue;
        }
        if (v != 0 && (Cd->NRegs == 0 || Cd->Regs[Cd->NRegs - 1] != v)) {
            Cd->Regs[Cd->NRegs++] = (USHORT)v;
        }
    }
}

static BOOLEAN SamePath(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (BOOLEAN)(*a == *b);
}

typedef char ACPI_PATH_CAPACITY_CHECK[
    sizeof(((DW_CTRL *)0)->ControllerPath) == AML_PATH &&
    sizeof(((I2C_CAND *)0)->Path) == AML_PATH &&
    sizeof(((I2C_CAND *)0)->CtrlPath) == AML_PATH ? 1 : -1];

static BOOLEAN CopyAcpiPath(char *dst, ULONG size, const char *src)
{
    ULONG n = 0;
    if (!size) return FALSE;
    while (n < size - 1 && src[n]) n++;
    if (src[n]) {
        UsbLog(LOG_INFO, "acpi: %s: namespace path too long, skipped\n", src);
        return FALSE;
    }
    UsbMemCpy(dst, src, n + 1);
    return TRUE;
}

/* Namespace paths use dotted four-character segments. */
static BOOLEAN ParentPath(const char *path, char *parent, ULONG size)
{
    ULONG n, end = 0;

    if (!CopyAcpiPath(parent, size, path)) return FALSE;
    for (n = 0; parent[n]; n++) if (parent[n] == '.') end = n;
    parent[end] = 0;
    return (BOOLEAN)(end != 0);
}

static I2C_CAND *AddCand(UCHAR Addr, UCHAR Fast, const char *Ctrl, const char *Path,
                         const char *DevicePath, const char *Hid, const USHORT *Regs, UCHAR NRegs)
{
    int i;
    I2C_CAND *c;

    for (i = 0; i < NCand; i++) {
        if (Cands[i].Addr == Addr && (FilterAddresses() ?
            (SamePath(Cands[i].CtrlPath, Path) && SamePath(Cands[i].Path, DevicePath)) :
            (!Ctrl[0] || UsbMemCmp(Cands[i].Ctrl, Ctrl, 4) == 0))) {
            return NULL;
        }
    }
    if (NCand >= MAX_CAND) {
        OMIT_CANDIDATE();
        return NULL;
    }
    c = &Cands[NCand++];
    UsbMemSet(c, 0, sizeof(*c));
    c->Addr = Addr;
    c->Fast = Fast;
    c->FromAcpi = 1;
    CopyAcpiPath(c->Path, sizeof(c->Path), DevicePath);
    UsbMemCpy(c->Ctrl, Ctrl, 5);
    UsbFormat(c->CtrlPath, sizeof(c->CtrlPath), "%s", Path);
    UsbFormat(c->Hid, sizeof(c->Hid), "%s", Hid);
    for (i = 0; i < NRegs && i < 4; i++) {
        c->Regs[i] = Regs[i];
    }
    c->NRegs = NRegs;
#ifdef PLAT_NT_ACPI_IDENTITY
    c->Node.table = ACPI_IDENT_NONE;
    c->IdentityIndex = ACPI_IDENT_NONE;
#endif
    return c;
}

#ifdef PLAT_NT_ACPI_IDENTITY
/* An absolute ResourceSource with its NameSegs padded to four characters,
   as namespace paths are written here; "" for anything else. */
static void AbsoluteRoute(char *Out, ULONG Size, const char *Source)
{
    ULONG used = 0, n;

    Out[0] = 0;
    if (*Source != '\\') return;
    Source++;
    while (*Source) {
        for (n = 0; *Source && *Source != '.' && n < 4; n++) {
            char c = *Source++;

            /* a NameSeg holds A to Z, _ and, past its first place, digits */
            if (used + 1 >= Size || !((c >= 'A' && c <= 'Z') || c == '_' ||
                (n && c >= '0' && c <= '9'))) goto none;
            Out[used++] = c;
        }
        if (!n || (*Source && *Source != '.')) goto none;
        while (n++ < 4) {
            if (used + 1 >= Size) goto none;
            Out[used++] = '_';
        }
        if (*Source) {
            if (used + 1 >= Size || !Source[1]) goto none;
            Out[used++] = *Source++;
        }
    }
    Out[used] = 0;
    return;
none:
    Out[0] = 0;
}

/* Note the route of one descriptor on the candidate it made or joined. */
static void NoteRoute(UCHAR Addr, const char *Ctrl, const char *Path,
                      const char *DevicePath, const char *Source)
{
    char route[AML_PATH];
    int i;

    AbsoluteRoute(route, sizeof(route), Source);
    for (i = 0; i < NCand; i++) {
        I2C_CAND *c = &Cands[i];

        if (c->Addr != Addr || !(FilterAddresses() ?
            (SamePath(c->CtrlPath, Path) && SamePath(c->Path, DevicePath)) :
            (!Ctrl[0] || UsbMemCmp(c->Ctrl, Ctrl, 4) == 0)))
            continue;
        if (!c->Routed) {
            c->Routed = 1;
            CopyAcpiPath(c->Route, sizeof(c->Route), route);
        } else if (!SamePath(c->Route, route)) {
            c->Route[0] = 0;
        }
        return;
    }
}
#endif

/* DesignWare controllers that the firmware describes only in ACPI */
static const struct { const char *Hid; UCHAR Kind; UCHAR Mhz; } DwHids[] = {
#define DW_PCI(Id, Mhz)
#define DW_OLD(Id)
#define DW_ACPI(Id, Kind, Mhz) { #Id, Kind, Mhz },
#include "dwi2cids.h"
#undef DW_ACPI
#undef DW_OLD
#undef DW_PCI
    { "AMDI0019", 9, 0 }                            /* shared with the PSP: never touched */
};
static ULONG Forbid[4];
static int NForbid;

/* The devices above whose table bytes hold an address. The others are left to
   EvaluatedControllers. */
#define MAX_LITERAL 32
static const char *Literal[MAX_LITERAL];
static int NLiteral;

/* A mapped page of an ACPI controller: out of its private reset, identified
   and added. FALSE when the page is not one. An Evaluated page is written to
   only when it reads as a controller held in reset does. */
#ifndef PLAT_I2C_WDM
static BOOLEAN AddAcpiCtrl(ULONG base, int k, const char *name, const char *route, BOOLEAN Evaluated)
{
    ULONG priv = KindPriv(DwHids[k].Kind), rst = KindReset(DwHids[k].Kind);
    UCHAR *regs = (UCHAR *)OsMapMmio(0, base, 0x1000);
    DW_CTRL *c;

    if (regs == NULL) return FALSE;
    if (Evaluated && MmioRd32(regs + DW_COMP_TYPE) != DW_TYPE_VALUE &&
        (MmioRd32(regs + DW_COMP_TYPE) != 0 || MmioRd32(regs + DW_COMP_VERSION) != 0 ||
         MmioRd32(regs + DW_COMP_PARAM1) != 0)) {
        OsUnmapMmio(regs, 0x1000);
        return FALSE;
    }
    if (priv && (MmioRd32(regs + priv + 4) & rst) != rst && MmioRd32(regs + priv + 4) != 0xFFFFFFFFUL) {
        MmioWr32(regs + priv + 4, rst);
        OsStallUs(100);
    }
    if (MmioRd32(regs + DW_COMP_TYPE) != DW_TYPE_VALUE ||
        (c = AddCtrl(base, regs, "")) == NULL) {
        OsUnmapMmio(regs, 0x1000);
        return FALSE;
    }
    UsbFormat(c->Name, sizeof(c->Name), "%s %s", name, DwHids[k].Hid);
    UsbMemCpy(c->AcpiName, name, 5);
    if (route) CopyAcpiPath(c->ControllerPath, sizeof(c->ControllerPath), route);
    c->ClkMhz = DwHids[k].Mhz;
    c->Kind = DwHids[k].Kind;
    c->Priv = priv;
    c->Rst = rst;
    DwInit(c, DwHids[k].Kind);
    return TRUE;
}
#endif

static ULONG NameLength(const char *s)
{
    ULONG n = 0;

    while (s[n]) n++;
    return n;
}

static void AcpiScan(void)
{
    int ti, ci;
    const ACPI_TABLE *t;
    BOOLEAN filtered = FilterAddresses();

    NLiteral = 0;
    /* Build the routes anew. A bad duplicate cannot erase a route found
       earlier in this scan. */
    if (filtered) {
        for (ci = 0; ci < NCtrl; ci++) Ctrls[ci]->ControllerPath[0] = 0;
    }
    for (ti = 0; (t = AcpiTable(ti)) != NULL; ti++) {
        const UCHAR *T = t->Va;
        ULONG len = t->Len, i;
#ifdef PLAT_NT_ACPI_IDENTITY
        unsigned tableIndex;
#endif

        if (t->Sig != ACPI_SIG('D', 'S', 'D', 'T') && t->Sig != ACPI_SIG('S', 'S', 'D', 'T')) {
            continue;
        }
#ifdef PLAT_NT_ACPI_IDENTITY
        tableIndex = AcpiNtIdentTableIndex(T);
#endif
        for (i = 36; i + 20 < len; i++) {
            AML_DEV d;
            char hid[16];

            /* I2cSerialBus (V2) resource */
            if (T[i] == 0x8E && (T[i + 3] == 1 || T[i + 3] == 2) && T[i + 5] == 1 && GET16(T + i + 10) >= 6 &&
                GET16(T + i + 1) >= 15 && i + 3 + GET16(T + i + 1) <= len) {
                ULONG dl = GET16(T + i + 1);
                ULONG tl = GET16(T + i + 10);
                UCHAR addr = (UCHAR)(GET16(T + i + 16) & 0x7F);
                ULONG speed = GET32(T + i + 12);
                char ctrl[5] = {0};
                char path[AML_PATH] = {0};
                const char *scope;
                ULONG s = i + 12 + tl;
                ULONG k;
                I2C_CAND tmp;

                if (s >= i + 3 + dl || T[s] == 0) {
#ifdef LEGACY_LOGICAL_INVENTORY
                    if (DeviceAt(T, len, i, &d) && IsHidI2c(T, &d)) OMIT_CANDIDATE();
#endif
                    i += 3 + dl - 1;
                    continue;
                }
                /* resource source: "\_SB.PCI0.I2C1" -> I2C1, "\_SB.PCI0.S28" -> S28_ */
                {
                    ULONG seg = s, n;
                    for (k = s; k < i + 3 + dl && T[k] != 0; k++) {
                        if (T[k] == '.' || T[k] == '\\' || T[k] == '^') {
                            seg = k + 1;
                        }
                    }
                    n = k - seg;
                    if (k < i + 3 + dl && n >= 1 && n <= 4) {
                        ULONG m;
                        for (m = 0; m < 4; m++) {
                            ctrl[m] = (char)(m < n ? T[seg + m] : '_');
                        }
                        ctrl[4] = 0;
                        if (!SegOk((const UCHAR *)ctrl)) {
                            ctrl[0] = 0;
                        }
                    }
                }
                if (!DeviceAt(T, len, i, &d) || !IsHidI2c(T, &d)) {
                    i += 3 + dl - 1;
                    continue;
                }
                if (k == i + 3 + dl || k - s >= AML_PATH) {
                    OMIT_CANDIDATE();
                    UsbLog(LOG_INFO, "acpi: %s: invalid resource source path, skipped\n", d.Name);
                    i += 3 + dl - 1;
                    continue;
                }
                scope = AmlDevicePath(T + d.Body);
                if (filtered && !scope[0]) {
                    /* The namespace does not have it: a Device below a false If,
                       or in a table that could not be read. */
                    OMIT_CANDIDATE();
                    UsbLog(LOG_DBG, "acpi: %s: not in the namespace, skipped\n", d.Name);
                    i += 3 + dl - 1;
                    continue;
                }
                if (filtered) {
                    const char *source;
                    UCHAR bus, dev, fn;

                    source = AmlResourcePath(scope, (const char *)T + s);
                    if (!source[0] || !CopyAcpiPath(path, sizeof(path), source)) {
                        OMIT_CANDIDATE();
                        UsbLog(LOG_DBG, "acpi: %s: no usable controller scope, skipped\n", d.Name);
                        i += 3 + dl - 1;
                        continue;
                    }
                    if (AmlPciAddress(path, &bus, &dev, &fn))
                        RememberPciBars(&AcpiRanges, bus, dev, fn);
                }
                DevHid(T, &d, hid, sizeof(hid));
                UsbMemSet(&tmp, 0, sizeof(tmp));
                DsmRegs(T, &d, &tmp);
                if (addr >= 0x08 && addr <= 0x77 && !(GET16(T + i + 7) & 1)) {
#ifdef PLAT_NT_ACPI_IDENTITY
                    I2C_CAND *candidate;
#endif
                    UsbLog(LOG_INFO, "acpi: %s (%s) HID over I2C at %02x on %s, %u kHz%s\n", d.Name, hid, addr,
                           ctrl[0] ? ctrl : "?", speed / 1000, tmp.NRegs ? "" : ", descriptor register unknown");
#ifdef PLAT_NT_ACPI_IDENTITY
                    candidate =
#endif
                    AddCand(addr, (UCHAR)(speed >= 400000), ctrl, path, scope, hid, tmp.Regs, tmp.NRegs);
#ifdef PLAT_NT_ACPI_IDENTITY
                    NoteRoute(addr, ctrl, path, scope, (const char *)T + s);
                    if (candidate != NULL) {
                        candidate->Node.table = (UCHAR)tableIndex;
                        candidate->Node.offset = d.Operator;
                    }
#endif
                } else {
                    UsbLog(LOG_DBG, "acpi: %s (%s) HID over I2C, address set at run time\n", d.Name, hid);
                }
                i += 3 + dl - 1;
                continue;
            }
            /* any address in its bytes keeps a controller on the path below */
            if (T[i] == 0x86 && T[i + 1] == 9 && T[i + 2] == 0 && T[i + 3] <= 1 &&
                GET32(T + i + 4) != 0 && DeviceAt(T, len, i, &d)) {
                ULONG k;
                DevHid(T, &d, hid, sizeof(hid));
                for (k = 0; k < sizeof(DwHids) / sizeof(DwHids[0]); k++) {
                    if (UsbMemCmp(DwHids[k].Hid, hid, NameLength(DwHids[k].Hid) + 1)) continue;
                    if (NLiteral < MAX_LITERAL) Literal[NLiteral] = AmlDevicePath(T + d.Body);
                    NLiteral++;
                    break;
                }
            }
            /* Memory32Fixed of a DesignWare controller device */
            if (T[i] == 0x86 && T[i + 1] == 9 && T[i + 2] == 0 && GET32(T + i + 4) >= 0x10000000UL &&
                GET32(T + i + 8) >= 0x100 && GET32(T + i + 8) <= 0x10000 && DeviceAt(T, len, i, &d)) {
#ifdef PLAT_I2C_WDM
                ULONG base = GET32(T + i + 4);
#else
                ULONG base = GET32(T + i + 4) & ~0xFFFUL;
#endif
                ULONG k;
                DevHid(T, &d, hid, sizeof(hid));
                for (k = 0; k < sizeof(DwHids) / sizeof(DwHids[0]); k++) {
                    const char *h = DwHids[k].Hid;
                    ULONG n = 0;
                    while (h[n] && h[n] == hid[n]) n++;
                    if (h[n] == 0 && hid[n] == 0) {
                        DW_CTRL *c;
                        char route[AML_PATH] = {0};
                        /* Preserve the descriptor's complete range. */
                        ULONG endOffset = GET32(T + i + 4) - base + GET32(T + i + 8);

                        if (filtered) {
                            const char *path = AmlDevicePath(T + d.Body);

                            RememberRange(&AcpiRanges, base, endOffset < 0x1000 ? 0x1000 : endOffset,
                                          NO_PCI_ADDRESS, path);
                        }
                        if (DwHids[k].Kind == 9) {
                            if (NForbid < 4) Forbid[NForbid++] = base;
                            break;
                        }
                        if (!Owned(base)) {
                            break;
                        }
                        if (filtered) {
                            const char *path = AmlDevicePath(T + d.Body);
                            if (!path[0] || !CopyAcpiPath(route, sizeof(route), path)) {
                                UsbLog(LOG_INFO, "acpi: %s: no usable namespace path, skipping HID candidates\n", d.Name);
                                continue;
                            }
                            for (ci = 0; ci < NCtrl; ci++) {
                                c = Ctrls[ci];
#ifdef PLAT_I2C_WDM
                                if (c->AssignedBase == base) {
#else
                                if (c->Phys == base) {
#endif
                                    if (!c->Pci && !c->ControllerPath[0]) {
                                        CopyAcpiPath(c->ControllerPath, sizeof(c->ControllerPath), route);
#ifdef PLAT_I2C_WDM
                                        UsbMemCpy(c->AcpiName, d.Name, 5);
#endif
                                    }
                                    break;
                                }
                            }
                            if (ci < NCtrl) break;
                        }
#ifdef PLAT_I2C_WDM
                        /* PnP alone supplies controller register windows. */
                        break;
#endif
#ifndef PLAT_I2C_WDM
                        /* the private registers of kind 3 must be in the range */
                        if (DwHids[k].Kind == 3 && GET32(T + i + 8) < 0x208) break;
                        AddAcpiCtrl(base, k, d.Name, filtered ? route : NULL, FALSE);
#endif
                        break;
                    }
                }
            }
        }
        if (filtered) continue;
        /* names of the PCI controllers: Device (I2C1) { Name (_ADR, 0x00150001) } */
        for (i = 36; i + 12 < len; i++) {
            static const UCHAR adr[] = { 0x08, '_', 'A', 'D', 'R', 0x0C };
            ULONG v;
            int k;
            AML_DEV d;
            if (T[i] != 0x08 || UsbMemCmp(T + i, adr, 6) != 0) {
                continue;
            }
            v = GET32(T + i + 6);
            for (k = 0; k < NCtrl; k++) {
                DW_CTRL *c = Ctrls[k];
                if (c->Pci && c->Bus == 0 && (v >> 16) == c->Dev && (v & 0xFFFF) == c->Fn &&
                    DeviceAt(T, len, i, &d)) {
                    if (!c->AcpiName[0]) UsbMemCpy(c->AcpiName, d.Name, 5);
                }
            }
        }
    }
    if (filtered) {
        int k;
        for (k = 0; k < NCtrl; k++) {
            DW_CTRL *c = Ctrls[k];
            const char *path;
            if (!c->Pci) continue;
            path = AmlPciDevicePath(c->Bus, c->Dev, c->Fn);
            if (!path[0] || !CopyAcpiPath(c->ControllerPath, sizeof(c->ControllerPath), path)) {
                UsbLog(LOG_INFO, "acpi: PCI %02x:%02x.%u: no unique namespace route, skipping HID candidates\n",
                       c->Bus, c->Dev, c->Fn);
                continue;
            }
        }
    }
}

/* AMD FCH I2C controllers at their fixed addresses (when ACPI did not show them) */
static void AmdFixed(void)
{
    static const ULONG bases[] = { 0xFEDC2000UL, 0xFEDC3000UL, 0xFEDC4000UL, 0xFEDC5000UL, 0xFEDC6000UL, 0xFEDCB000UL };
    ULONG i;

    if ((OsPciRead(0, 0, 0, 0, 4) & 0xFFFF) != 0x1022) {
        return;
    }
    for (i = 0; i < sizeof(bases) / sizeof(bases[0]); i++) {
        UCHAR *regs;
        DW_CTRL *c;
        int f;
        if (FilterAddresses()) RememberRange(&AcpiRanges, bases[i], 0x1000, NO_PCI_ADDRESS, NULL);
        for (f = 0; f < NForbid && Forbid[f] != bases[i]; f++) {
        }
        if (f < NForbid) {
            continue;
        }
        if (!Owned(bases[i])) {
            continue;
        }
        for (f = 0; f < NCtrl && Ctrls[f]->Phys != bases[i]; f++) {
        }
        if (f < NCtrl) continue;
        regs = (UCHAR *)OsMapMmio(0, bases[i], 0x1000);
        if (regs == NULL) {
            continue;
        }
        if (MmioRd32(regs + DW_COMP_TYPE) != DW_TYPE_VALUE || (c = AddCtrl(bases[i], regs, "")) == NULL) {
            OsUnmapMmio(regs, 0x1000);
            continue;
        }
        UsbFormat(c->Name, sizeof(c->Name), "AMD FCH I2C%u", i < 5 ? i : 5);
        c->ClkMhz = 150;
        c->Kind = 0;
        DwInit(c, 0);
    }
}

/* ------------------------------------------------------------------ */
/* AML: conditional _CRS / _DSM / _STA / _PS0 / GPIO                     */
/* ------------------------------------------------------------------ */
static ULONG GpioMode(void)
{
    return OsGetConfig("I2cHidGpio", 1);
}

static BOOLEAN IdIs(const char *s, const char *want)
{
    while (*s && *want) {
        char a = *s++, b = *want++;
        if (a >= 'a' && a <= 'z') a -= 32;
        if (b >= 'a' && b <= 'z') b -= 32;
        if (a != b) return FALSE;
    }
    return (BOOLEAN)(*s == 0 && *want == 0);
}

static BOOLEAN IsHidI2cId(const char *hid, const char *cid)
{
    return (BOOLEAN)(IdIs(hid, "PNP0C50") || IdIs(cid, "PNP0C50") ||
                     IdIs(hid, "ACPI0C50") || IdIs(cid, "ACPI0C50"));
}

static void BeginControllerAml(AML_RESTRICTION *scope, const DW_CTRL *ctrl, BOOLEAN writes)
{
    UsbMemSet(scope, 0, sizeof(*scope));
    scope->MemoryRange = I2cAllowAmlMemory;
    scope->WriteRange = AllowAmlWrite;
    scope->Context = ctrl;
    if (ctrl != NULL) {
        scope->AllowWrites = writes;
        scope->AllowPci = scope->RouteResolved = ctrl->Pci;
        scope->Bus = ctrl->Bus;
        scope->Dev = ctrl->Dev;
        scope->Fn = ctrl->Fn;
    }
    AmlBeginRestricted(scope);
}

static int EvalHidMethod(const DW_CTRL *ctrl, const char *path, const char *method, const AML_VAL *args,
                         int nargs, AML_VAL *out)
{
    AML_RESTRICTION scope;
    int result;

    /* The policy holds with and without an ownership list. Only the power
       methods may write, everything else has its writes captured. */
    BeginControllerAml(&scope, ctrl, (BOOLEAN)(UsbMemCmp(method, "_PS0", 5) == 0 ||
                       UsbMemCmp(method, "_PS3", 5) == 0));
    result = AmlEvalMethod(path, method, args, nargs, out);
    return AmlEndRestricted() ? AML_BLOCKED : result;
}

/* A method the interpreter refuses has not run at all. The device is then
   used in the state the firmware left it in, as without the method. */
static void RunOptionalMethod(const DW_CTRL *ctrl, const char *path, const char *method)
{
    AML_VAL out;
    int result;

    if (path == NULL || path[0] == 0 || !AmlHasObject(path, method)) return;
    result = EvalHidMethod(ctrl, path, method, NULL, 0, &out);
    if (result == AML_OK) UsbLog(LOG_DBG, "aml: %s.%s ran\n", path, method);
    else UsbLog(LOG_INFO, "aml: %s.%s not run\n", path, method);
    AmlFree(&out);
}

/* Leave controller power methods to acpi.sys when it is loaded,
   including PCI companions. HID methods use their own path. */
#ifdef PLAT_I2C_WDM
static BOOLEAN AcpiPresent = TRUE;     /* also true if absence could not be confirmed */

void I2cControllerSetAcpiPresent(BOOLEAN Present)
{
    AcpiPresent = Present;
}

static void RunControllerPower(const DW_CTRL *ctrl, const char *path, const char *method)
{
    if (!AcpiPresent) RunOptionalMethod(ctrl, path, method);
}
#else
#define RunControllerPower RunOptionalMethod
#endif

/* _DSM function 1 of a HID over I2C device: the HID descriptor register.
   Accepts an integer result or a Package whose first element is the integer. */
static int DsmReg(const DW_CTRL *ctrl, const char *path, USHORT *reg)
{
    static const UCHAR uuid[16] = { 0xF7, 0xF6, 0xDF, 0x3C, 0x67, 0x42, 0x55, 0x45,
                                    0xAD, 0x05, 0xB3, 0x0A, 0x3D, 0x89, 0x38, 0xDE };
    AML_VAL args[4], out;
    ULONGLONG v = 0;
    int r;
    if (!AmlHasObject(path, "_DSM")) {
        return AML_FAIL;
    }
    UsbMemSet(args, 0, sizeof(args));
    args[0].Kind = AMLV_BUF;
    args[0].Buf = (UCHAR *)OsAlloc(16);
    if (args[0].Buf == NULL) {
        return AML_FAIL;
    }
    UsbMemCpy(args[0].Buf, uuid, 16);
    args[0].Len = 16;
    AmlSetInt(&args[1], 1);                 /* revision */
    AmlSetInt(&args[2], 1);                 /* function index 1 */
    args[3].Kind = AMLV_PKG;                /* empty argument package */
    args[3].Len = 0;
    args[3].Pkg = (AML_VAL *)OsAlloc(sizeof(AML_VAL));
    r = EvalHidMethod(ctrl, path, "_DSM", args, 4, &out);
    AmlFree(&args[0]);
    AmlFree(&args[3]);
    if (r != AML_OK) {
        AmlFree(&out);
        return r;
    }
    if (out.Kind == AMLV_INT) {
        v = out.Int;
    } else if (out.Kind == AMLV_PKG) {
        const AML_VAL *e = AmlPkgElem(&out, 0);
        if (e) {
            AmlAsInt(e, &v);
        }
    }
    AmlFree(&out);
    if (v == 0 || v > 0xFFFF) {
        return AML_FAIL;
    }
    *reg = (USHORT)v;
    return AML_OK;
}

/* The first Memory32Fixed of an evaluated resource buffer, by the rules
   resolve() of the 9x dwi2c.c has for it: a page of its own, at least 4 KB, no
   wrap at 4 GB, not in the range of another controller. Of the bounds the scan of
   the bytes has, the lower limit and the largest length apply too. */
static BOOLEAN EvaluatedWindow(const AML_VAL *value, ULONG *base, ULONG *length)
{
    const UCHAR *p = value->Buf;
    ULONG i = 0, n, b, l;

    if (value->Kind != AMLV_BUF || p == NULL) return FALSE;
    while (i < value->Len && (p[i] & 0xF8) != 0x78) {
        n = 1 + (p[i] & 7);
        if (p[i] & 0x80) {
            if (value->Len - i < 3) return FALSE;
            n = 3UL + GET16(p + i + 1);
        }
        if (n > value->Len - i) return FALSE;
        if (p[i] == 0x86 && n == 12 && p[i + 3] <= 1) {
            b = GET32(p + i + 4);
            l = GET32(p + i + 8);
            if (b < 0x10000000UL || (b & 0xFFF) || l < 0x1000 || l > 0x10000 || b > 0xFFFFFFFFUL - (l - 1) ||
                !CheckControllerRanges(&PciRanges, NULL, b, (ULONGLONG)b + l) ||
                !CheckControllerRanges(&AcpiRanges, NULL, b, (ULONGLONG)b + l)) return FALSE;
            for (n = 0; n < (ULONG)NForbid; n++)
                if (Forbid[n] >= b && Forbid[n] - b < l) return FALSE;
            *base = b;
            *length = l;
            return TRUE;
        }
        i += n;
    }
    return FALSE;
}

/* A controller the bytes give no address for: firmware keeps the address in
   its NVS memory (reserved in the memory map, so no memory of NT) and _CRS puts
   it into the buffer. _CRS runs as that of a HID device does: no write reaches
   the hardware and no controller is read. Whatever fails, the device is left
   alone. */
static int EvaluatedController(const char *path, const char *hid, const char *cid, void *ctx)
{
    AML_VAL value;
    ULONGLONG sta = 0xF;
    ULONG base, length;
    char name[5];
    int k, i, result;
    const int ids = sizeof(DwHids) / sizeof(DwHids[0]);
    BOOLEAN good;

    (void)ctx;
    /* Haswell firmware can answer _HID by a method: then _CID names the kind. */
    for (k = 0; k < ids && !IdIs(hid, DwHids[k].Hid); k++) {}
    if (k == ids) for (k = 0; k < ids && !IdIs(cid, DwHids[k].Hid); k++) {}
    if (k == ids || DwHids[k].Kind == 9 || !AmlHasObject(path, "_CRS")) return TRUE;
    for (i = 0; i < NLiteral; i++)
        if (SamePath(Literal[i], path)) return TRUE;
    if (AmlHasObject(path, "_STA")) {
        result = EvalHidMethod(NULL, path, "_STA", NULL, 0, &value);
        good = (BOOLEAN)(result == AML_OK && AmlAsInt(&value, &sta) && (sta & 1));
        AmlFree(&value);
        if (!good) {
            if (result != AML_OK) UsbLog(LOG_INFO, "acpi: %s: _STA not readable, controller left alone\n", path);
            return TRUE;
        }
    }
    result = EvalHidMethod(NULL, path, "_CRS", NULL, 0, &value);
    good = (BOOLEAN)(result == AML_OK && EvaluatedWindow(&value, &base, &length));
    AmlFree(&value);
    if (!good) {
        UsbLog(LOG_INFO, "acpi: %s: no usable address from _CRS, controller left alone\n", path);
        return TRUE;
    }
    for (i = 0; path[i]; i++) {}
    if (i < 4) return TRUE;
    UsbMemCpy(name, path + i - 4, 5);
    if (FilterAddresses()) RememberRange(&AcpiRanges, base, length, NO_PCI_ADDRESS, path);
    if (!Owned(base)) return TRUE;
    for (i = 0; i < NCtrl; i++) {
        DW_CTRL *c = Ctrls[i];

#ifdef PLAT_I2C_WDM
        if (c->AssignedBase != base) continue;
#else
        if (c->Phys > base ? c->Phys - base < length : base != c->Phys && base - c->Phys < c->Window)
            return TRUE;                    /* one inside the other */
        if (c->Phys != base) continue;
#endif
        if (!c->Pci && !c->ControllerPath[0]) {
            CopyAcpiPath(c->ControllerPath, sizeof(c->ControllerPath), path);
            UsbMemCpy(c->AcpiName, name, 5);
        }
        return TRUE;
    }
#ifndef PLAT_I2C_WDM
    /* Nobody has claimed this page for us: it must not be memory. */
    if (base < UsbPciHoleBottom()) {
        UsbLog(LOG_INFO, "acpi: %s: %08x is memory, controller left alone\n", path, base);
        return TRUE;
    }
    if (AddAcpiCtrl(base, k, name, FilterAddresses() ? path : NULL, TRUE)) Ctrls[NCtrl - 1]->Window = length;
#endif
    return TRUE;
}

static void EvaluatedControllers(void)
{
    if (NLiteral <= MAX_LITERAL) AmlForEachDevice(EvaluatedController, NULL);
}

static void AddAmlCand(const I2C_CAND *src)
{
    int i;
    for (i = 0; i < NCand; i++) {
        if (Cands[i].Addr == src->Addr && (FilterAddresses() ? (SamePath(Cands[i].CtrlPath, src->CtrlPath) &&
            SamePath(Cands[i].Path, src->Path)) : (!src->Ctrl[0] || !Cands[i].Ctrl[0] || UsbMemCmp(Cands[i].Ctrl, src->Ctrl, 4) == 0))) {
#ifdef PLAT_NT_ACPI_IDENTITY
            /* Two evaluated descriptions on different controllers: the
               candidate cannot name one. */
            if (Cands[i].FromAml && (!SamePath(Cands[i].CtrlPath, src->CtrlPath) ||
                !SamePath(Cands[i].Route, src->Route)))
                Cands[i].Route[0] = 0;
#endif
            /* enrich an address-only candidate found by the static scan */
            if (!Cands[i].FromAml) {
                I2C_CAND old = Cands[i];
                int k, n;

                Cands[i] = *src;
#ifdef PLAT_NT_ACPI_IDENTITY
                if (src->Node.table == ACPI_IDENT_NONE && old.Node.table != ACPI_IDENT_NONE)
                    Cands[i].Node = old.Node;
#endif
                /* The evaluated register first, then those of the bytes. */
                for (k = 0; k < old.NRegs && Cands[i].NRegs < 4; k++) {
                    for (n = 0; n < Cands[i].NRegs && Cands[i].Regs[n] != old.Regs[k]; n++) {}
                    if (n == Cands[i].NRegs) Cands[i].Regs[Cands[i].NRegs++] = old.Regs[k];
                }
            }
            return;
        }
    }
    if (NCand >= MAX_CAND) {
        OMIT_CANDIDATE();
        return;
    }
    Cands[NCand++] = *src;
}

static BOOLEAN CandidateController(const DW_CTRL *c, const char *name, const char *path)
{
    if (c->Gone || (!c->Pci && !Owned(c->Phys))) return FALSE;
    if (FilterAddresses()) return (BOOLEAN)(path[0] && SamePath(path, c->ControllerPath));
    return (BOOLEAN)(!name[0] || !c->AcpiName[0] || UsbMemCmp(name, c->AcpiName, 4) == 0);
}

static DW_CTRL *FindOwnedController(const char *path)
{
    int i;
    for (i = 0; i < NCtrl; i++) {
        if (CandidateController(Ctrls[i], "", path)) return Ctrls[i];
    }
    return NULL;
}

static int EvalCrs(const char *path, AML_CRS *crs)
{
    AML_VAL value;
    int result = EvalHidMethod(NULL, path, "_CRS", NULL, 0, &value);

    if (result == AML_OK) AmlParseCrs(&value, crs);
    AmlFree(&value);
    return result;
}

/* A raw scan can see an unused branch of a method. Once the resource is
   known, keep only a matching raw candidate for this device. */
static void ReconcileRawCandidates(const char *Path, const char *Controller, USHORT Addr)
{
    int i, kept = 0;
    for (i = 0; i < NCand; i++) {
        I2C_CAND *c = &Cands[i];

        if (!c->FromAml && SamePath(c->Path, Path) &&
            (Controller == NULL || !SamePath(c->CtrlPath, Controller) || c->Addr != Addr))
            continue;
        Cands[kept++] = *c;
    }
    NCand = kept;
}

static void CheckRawCandidates(const char *Path, const char *Controller, USHORT Addr)
{
    if (FilterAddresses()) ReconcileRawCandidates(Path, Controller, Addr);
}

/* The address _CRS gives replaces the others the byte scan found in the same
   device. */
static void DropOtherAddresses(const I2C_CAND *Known)
{
    int i, kept = 0;

    for (i = 0; i < NCand; i++) {
        I2C_CAND *c = &Cands[i];

        if (!c->FromAml && c->Addr != Known->Addr && SamePath(c->Path, Known->Path)
#ifdef PLAT_NT_ACPI_IDENTITY
            && c->Node.table == Known->Node.table && c->Node.offset == Known->Node.offset
#endif
           ) continue;
        Cands[kept++] = *c;
    }
    NCand = kept;
}

static UCHAR ProtocolFamily(const char *hid, const char *cid)
{
    if (IdIs(hid, "ELAN0001") || IdIs(cid, "ELAN0001")) return I2C_FAMILY_ELAN;
    return 0;
}

#ifndef PLAT_I2C_WDM
static BOOLEAN ProtoAt(const DW_CTRL *c, USHORT Addr)
{
    int i;

    for (i = 0; i < NProto; i++)
        if (Protos[i].Addr == Addr && CandidateController(c, Protos[i].Ctrl, Protos[i].CtrlPath))
            return TRUE;
    return FALSE;
}
#endif

/* One device per controller and address: where the names of two nodes both
 * match this controller, the first stands for both. */
static BOOLEAN ProtoShadowed(const DW_CTRL *c, int Index)
{
    int i;

    for (i = 0; i < Index; i++)
        if (Protos[i].Addr == Protos[Index].Addr && CandidateController(c, Protos[i].Ctrl, Protos[i].CtrlPath))
            return TRUE;
    return FALSE;
}

/* A HID candidate's address stays its own: no protocol node is opened there. */
static BOOLEAN HidCandidateAt(const DW_CTRL *c, USHORT Addr)
{
    int i;

    for (i = 0; i < NCand; i++)
        if (Cands[i].Addr == Addr && CandidateController(c, Cands[i].Ctrl, Cands[i].CtrlPath))
            return TRUE;
    return FALSE;
}

/* A protocol node is optional: whatever fails here only leaves it out. It never marks discovery
   incomplete and drops no HID candidate, so those are what they would be without it. */
static void AddProtoNode(const char *path, UCHAR family, AML_CRS *crs, I2C_CAND *cd)
{
    AML_VAL sta;
    char parent[AML_PATH];
    const char *controller;
    DW_CTRL *ctrl = NULL;
    int i, result;

    for (i = 0; i < NProto; i++)
        if (SamePath(Protos[i].Path, path)) return;
    if (NProto >= I2C_PROTOCOL_MAX) return;
    UsbMemSet(crs, 0, sizeof(*crs));
    if (!AmlStaticCrs(path, crs) && EvalCrs(path, crs) != AML_OK) return;
    if (crs->NI2c < 1 || crs->I2c[0].Addr < 0x08 || crs->I2c[0].Addr > 0x77 || crs->I2c[0].BadSource)
        return;
    if (crs->I2c[0].Ctrl[0]) {
        controller = AmlResourcePath(path, crs->I2c[0].Ctrl);
    } else {
        if (!ParentPath(path, parent, sizeof(parent))) return;
        controller = parent;
    }
    if (FilterAddresses() && (ctrl = FindOwnedController(controller)) == NULL) return;
    if (AmlHasObject(path, "_STA")) {
        ULONGLONG s = 0xF;

        result = EvalHidMethod(ctrl, path, "_STA", NULL, 0, &sta);
        if (result == AML_OK) AmlAsInt(&sta, &s);
        AmlFree(&sta);
        if ((s & 1) == 0) return;
    }
    UsbMemSet(cd, 0, sizeof(*cd));
#ifdef PLAT_NT_ACPI_IDENTITY
    cd->Node.table = ACPI_IDENT_NONE;
    cd->IdentityIndex = ACPI_IDENT_NONE;
#endif
    cd->FromAml = 1;
    cd->FromAcpi = 1;
    cd->Addr = (UCHAR)crs->I2c[0].Addr;
    cd->Fast = (UCHAR)(crs->I2c[0].Speed >= 400000);
    UsbMemCpy(cd->Ctrl, crs->I2c[0].Ctrl4, 5);
    if (!CopyAcpiPath(cd->Path, sizeof(cd->Path), path) ||
        !CopyAcpiPath(cd->CtrlPath, sizeof(cd->CtrlPath), controller))
        return;
    for (i = 0; i < crs->NGpio; i++) {
        AML_GPIO_RES *g = &crs->Gpio[i];

        if (g->IsInt && !cd->HasInt) {
            cd->HasInt = 1;
            cd->IntPin = g->Pin;
            cd->IntActiveLow = g->ActiveLow;
            cd->IntLevel = g->Level;
            UsbMemCpy(cd->IntCtrl, g->Ctrl4, 5);
        }
    }
    /* Two nodes at one address of one controller are one device. */
    for (i = 0; i < NProto; i++)
        if (Protos[i].Addr == cd->Addr && SamePath(Protos[i].CtrlPath, cd->CtrlPath)) return;
    UsbLog(LOG_INFO, "aml: %s at %02x on %s, protocol node of family %u\n", path, cd->Addr,
           cd->Ctrl[0] ? cd->Ctrl : "?", family);
    Protos[NProto] = *cd;
    ProtoFamily[NProto] = family;
    NProto++;
}

static int AmlDevice(const char *path, const char *hid, const char *cid, void *ctx, AML_CRS *crs, I2C_CAND *cd)
{
    AML_VAL sta;
    USHORT reg = 0;
    char parent[AML_PATH];
    const char *controller;
    DW_CTRL *ctrl = NULL;
    int i, result;
#ifdef PLAT_NT_ACPI_IDENTITY
    BOOLEAN first = *(const BOOLEAN *)ctx;
#else
    (void)ctx;
#endif

    UsbMemSet(crs, 0, sizeof(*crs));
    if (!CopyAcpiPath(parent, sizeof(parent), path)) {
        OMIT_CANDIDATE();
        return TRUE;
    }
    if (!AmlStaticCrs(path, crs)) {
        result = EvalCrs(path, crs);
        if (result != AML_OK) {
            OMIT_CANDIDATE();
            /* An address from the bytes alone may be a variant this machine does
               not have, and a probe writes a register number to it. */
            CheckRawCandidates(path, NULL, 0);
            return TRUE;
        }
    }
    /* Native HID discovery consumes only the first route. A full parser
       array also covers any fifth route the parser could not retain. */
    if (crs->NI2c > 1) OMIT_CANDIDATE();
    if (crs->NI2c < 1 || crs->I2c[0].Addr < 0x08 || crs->I2c[0].Addr > 0x77 ||
        crs->I2c[0].BadSource) {
        OMIT_CANDIDATE();
        CheckRawCandidates(path, NULL, 0);
        return TRUE;
    }
    if (crs->I2c[0].Ctrl[0]) {
        controller = AmlResourcePath(path, crs->I2c[0].Ctrl);
    } else {
        if (!ParentPath(path, parent, sizeof(parent))) {
            OMIT_CANDIDATE();
            ReconcileRawCandidates(path, NULL, 0);
            return TRUE;
        }
        controller = parent;
    }
    if (FilterAddresses() && (ctrl = FindOwnedController(controller)) == NULL) {
        OMIT_CANDIDATE();
        CheckRawCandidates(path, NULL, 0);
        return TRUE;
    }
    /* _STA: skip a device the firmware says is not present */
    if (AmlHasObject(path, "_STA")) {
        ULONGLONG s = 0xF;
#ifdef PLAT_NT_ACPI_IDENTITY
        AML_DISCOVERY_NODE *node = first ? AmlDiscoveryNode(path, TRUE) : NULL;
#endif
        result = EvalHidMethod(ctrl, path, "_STA", NULL, 0, &sta);
#ifdef PLAT_NT_ACPI_IDENTITY
        if (node != NULL && node->StaState == AML_STA_UNREAD) {
            if (result == AML_OK && sta.Kind == AMLV_INT && !(sta.Int >> 32)) {
                node->StaState = AML_STA_INTEGER;
                node->Sta = (ULONG)sta.Int;
            } else {
                node->StaState = AML_STA_UNKNOWN;
            }
        }
#endif
        if (result == AML_OK) AmlAsInt(&sta, &s);
        AmlFree(&sta);
        if ((s & 1) == 0) {
            CheckRawCandidates(path, NULL, 0);
            UsbLog(LOG_INFO, "aml: %s (%s) _STA=%x: absent, skipped\n", path, hid[0] ? hid : cid, (ULONG)s);
            return TRUE;
        }
    }
    UsbMemSet(cd, 0, sizeof(*cd));
#ifdef PLAT_NT_ACPI_IDENTITY
    {
        const AML_DISCOVERY_NODE *node = AmlDiscoveryNode(path, FALSE);
        cd->Node.table = ACPI_IDENT_NONE;
        if (node != NULL) cd->Node = node->Node;
    }
    cd->IdentityIndex = ACPI_IDENT_NONE;
#endif
    cd->FromAml = 1;
    cd->FromAcpi = 1;
#ifdef PLAT_NT_ACPI_IDENTITY
    /* The source itself, not the namespace lookup, which fails for a
       controller the interpreter does not hold. */
    AbsoluteRoute(cd->Route, sizeof(cd->Route), crs->I2c[0].Ctrl);
    /* every description of the same address the parser holds has to agree */
    for (i = 1; i < crs->NI2c; i++) {
        char other[AML_PATH];

        if (crs->I2c[i].Addr != crs->I2c[0].Addr) continue;
        AbsoluteRoute(other, sizeof(other), crs->I2c[i].Ctrl);
        if (!SamePath(other, cd->Route)) cd->Route[0] = 0;
    }
#endif
    cd->Addr = (UCHAR)crs->I2c[0].Addr;
    cd->Fast = (UCHAR)(crs->I2c[0].Speed >= 400000);
    UsbMemCpy(cd->Ctrl, crs->I2c[0].Ctrl4, 5);
    if (!CopyAcpiPath(cd->Path, sizeof(cd->Path), path) ||
        !CopyAcpiPath(cd->CtrlPath, sizeof(cd->CtrlPath), controller)) {
        OMIT_CANDIDATE();
        return TRUE;
    }
    {
        ULONG n = 0;
        while (hid[n] && n + 1 < (int)sizeof(cd->Hid)) { cd->Hid[n] = hid[n]; n++; }
        cd->Hid[n] = 0;
    }
    result = DsmReg(ctrl, path, &reg);
    if (result == AML_OK) {
        cd->Regs[cd->NRegs++] = reg;
        UsbLog(LOG_INFO, "aml: %s (%s) at %02x on %s, descriptor register %04x (_DSM)\n", path,
               cd->Hid[0] ? cd->Hid : "?", cd->Addr, cd->Ctrl[0] ? cd->Ctrl : "?", reg);
    } else {
        UsbLog(LOG_INFO, "aml: %s (%s) at %02x on %s, descriptor register from _DSM unknown\n", path,
               cd->Hid[0] ? cd->Hid : "?", cd->Addr, cd->Ctrl[0] ? cd->Ctrl : "?");
    }
    /* GpioInt (data ready). A GpioIo is not used: nothing in _CRS says that
       it is a reset line, and a wrong guess switches the device off. */
    for (i = 0; i < crs->NGpio; i++) {
        AML_GPIO_RES *g = &crs->Gpio[i];
        if (g->IsInt && !cd->HasInt) {
            cd->HasInt = 1;
            cd->IntPin = g->Pin;
            cd->IntActiveLow = g->ActiveLow;
            cd->IntLevel = g->Level;
            UsbMemCpy(cd->IntCtrl, g->Ctrl4, 5);
        }
    }
    CheckRawCandidates(path, cd->CtrlPath, cd->Addr);
    if (!FilterAddresses()) DropOtherAddresses(cd);
    AddAmlCand(cd);
    return TRUE;
}

/* Both records are too large for the kernel stack below an evaluation. */
typedef struct { AML_CRS Crs; I2C_CAND Cand; } DISCOVERED;
static int AmlDevCb(const char *path, const char *hid, const char *cid, void *ctx)
{
    DISCOVERED *work;
    int result;

    if (!IsHidI2cId(hid, cid)) {
        /* Off unless Setup asked: a PC without the value gets no protocol node, and nothing
           here differs for it. */
        UCHAR family = ProtocolFamily(hid, cid);        /* the setting is read only for these */

        if (family && OsGetConfig("I2cProtocolNodes", 0) && (work = (DISCOVERED *)OsAlloc(sizeof(*work))) != NULL) {
            AddProtoNode(path, family, &work->Crs, &work->Cand);
            OsFree(work);
        }
        return TRUE;
    }
    work = (DISCOVERED *)OsAlloc(sizeof(*work));
    if (work == NULL) {
        OMIT_CANDIDATE();
        return TRUE;
    }
    result = AmlDevice(path, hid, cid, ctx, &work->Crs, &work->Cand);
    OsFree(work);
    return result;
}

static void AmlScan(BOOLEAN First)
{
#ifndef PLAT_NT_ACPI_IDENTITY
    (void)First;
#endif
    if (OsGetConfig("I2cHidAml", 1) == 0) {
        return;
    }
    if (AmlInit() == 0) {
        OMIT_CANDIDATE();
        return;
    }
    {
        AML_RESTRICTION scope;

        BeginControllerAml(&scope, NULL, FALSE);
        AmlPrepareHid();
        AmlEndRestricted();
    }
#ifdef PLAT_NT_ACPI_IDENTITY
    if (AmlNamespaceOmitted()) OMIT_CANDIDATE();
    AmlForEachDevice(AmlDevCb, &First);
#else
    AmlForEachDevice(AmlDevCb, NULL);
#endif
}


#ifdef PLAT_THC
/* The firmware data of a Touch Host Controller (record 0010, section 6) and its
   start. Nothing of the function is touched before all of it has passed. */
static void BindThc(void)
{
    int i;

    for (i = 0; i < NCtrl; i++) {
        DW_CTRL *c = Ctrls[i];
        AML_VAL icrs, isub;
        THC_FIRMWARE fw;
        const char *path;
        I2C_CAND *cd;
        USHORT reg = 0;
        BOOLEAN ok;

        if (c->Thc == NULL) continue;
        c->Gone = TRUE;
        if (ThcDead(c->Thc)) continue;
        if (OsGetConfig("I2cHidAml", 1) == 0 || NCand >= MAX_CAND) continue;
        /* none for a function that two devices claim */
        path = AmlPciDevicePath(c->Bus, c->Dev, c->Fn);
        if (path == NULL || !path[0] || !CopyAcpiPath(c->ControllerPath, sizeof(c->ControllerPath), path)) {
            UsbLog(LOG_INFO, "i2c: THC %04x has no ACPI device of its own, left alone\n", c->Device);
            continue;
        }
        UsbMemSet(&icrs, 0, sizeof(icrs));
        UsbMemSet(&isub, 0, sizeof(isub));
        ok = (BOOLEAN)(DsmReg(c, c->ControllerPath, &reg) == AML_OK &&
                       EvalHidMethod(c, c->ControllerPath, "ICRS", NULL, 0, &icrs) == AML_OK &&
                       EvalHidMethod(c, c->ControllerPath, "ISUB", NULL, 0, &isub) == AML_OK &&
                       icrs.Kind == AMLV_BUF && isub.Kind == AMLV_BUF &&
                       ThcFirmwareCheck(c->Device, icrs.Buf, icrs.Len, isub.Buf, isub.Len, &fw));
        AmlFree(&icrs);
        AmlFree(&isub);
        if (!ok) {
            UsbLog(LOG_INFO, "i2c: THC %04x: no usable _DSM, ICRS or ISUB, left alone\n", c->Device);
            continue;
        }
        fw.DescriptorRegister = reg;
        if (AmlHasObject(c->ControllerPath, "_RST"))
            UsbLog(LOG_INFO, "i2c: THC %04x: the firmware has a device reset that is not used\n", c->Device);
        if (!ThcStart(c->Thc, &fw)) continue;
        c->Gone = FALSE;
        cd = &Cands[NCand++];
        UsbMemSet(cd, 0, sizeof(*cd));
        cd->Addr = (UCHAR)fw.Address;
        cd->Fast = (UCHAR)(fw.SpeedHz >= 400000);
        cd->NRegs = 1;
        cd->Regs[0] = reg;
        cd->FromAcpi = 1;
        UsbMemCpy(cd->Hid, "PNP0C50", 8);
        CopyAcpiPath(cd->Path, sizeof(cd->Path), c->ControllerPath);
        CopyAcpiPath(cd->CtrlPath, sizeof(cd->CtrlPath), c->ControllerPath);
#ifdef PLAT_NT_ACPI_IDENTITY
        cd->Node.table = ACPI_IDENT_NONE;
        cd->IdentityIndex = ACPI_IDENT_NONE;
        CopyAcpiPath(cd->Route, sizeof(cd->Route), c->ControllerPath);
#endif
    }
}
#endif

/* The inventory remains stable once the provider is published. */
static volatile BOOLEAN BusRunning, BusAwake;
#ifdef I2C_MUTEX
static I2C_MUTEX AmlLock;
#endif
static LONG BusReferences;

#ifdef PLAT_NT_ACPI_IDENTITY
typedef char NT_IDENTITY_PAYLOAD_CHECK[
    (ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES) * sizeof(struct acpi_ident_entry) == 12960 ? 1 : -1];

static BOOLEAN SameNode(const struct acpi_ident_node *Left, const struct acpi_ident_node *Right)
{
    return (BOOLEAN)(Left->table == Right->table && Left->offset == Right->offset);
}

static void CollectIdentity(struct acpi_ident_entry *Entries, void *Scratch,
                            USHORT *Total, UCHAR *Complete)
{
    struct acpi_ident_node nodes[ACPI_IDENT_CANDIDATES];
    const AML_DISCOVERY_NODE *sta;
    unsigned count = 0, j;
    int i, cursor = 0;

    for (i = 0; i < NCand && count < ACPI_IDENT_CANDIDATES; i++) {
        const struct acpi_ident_node *node = &Cands[i].Node;

        if (node->table == ACPI_IDENT_NONE) continue;
        for (j = 0; j < count; j++)
            if (SameNode(node, &nodes[j])) break;
        if (j == count) nodes[count++] = *node;
    }
    AcpiNtIdentCollect(Entries, Total, Complete, nodes, count, Scratch);
    while ((sta = AmlNextDiscoverySta(&cursor)) != NULL)
        AcpiNtIdentOverlaySta(Entries, sta->Node.table, sta->Node.offset,
                              sta->StaState == AML_STA_INTEGER, sta->Sta, 0);
}

static void JoinCandidateIdentity(I2C_CAND *Candidate, const struct acpi_ident_entry *Entries)
{
    unsigned i;

    Candidate->IdentityIndex = ACPI_IDENT_NONE;
    if (Entries == NULL || Candidate->Node.table == ACPI_IDENT_NONE) return;
    for (i = 0; i < ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES; i++) {
        const struct acpi_ident_entry *entry = &Entries[i];

        if (entry->kind == PLAT_ACPI_NODE_HIDI2C && entry->node_table == Candidate->Node.table &&
            entry->node_offset == Candidate->Node.offset) {
            Candidate->IdentityIndex = (UCHAR)i;
            return;
        }
    }
}

/* The controller path a candidate's identity names: the ResourceSource the
   candidate is bound by, as an absolute path. That is the evaluated _CRS
   where the driver evaluated one and it names a controller, else the
   descriptor read from the table bytes. None when the driver holds the
   candidate through another controller object. */
static const char *BoundController(const I2C_CAND *Candidate, const DW_CTRL *Ctrl)
{
    const char *route = Candidate->Route;

    if (Ctrl != NULL && Ctrl->ControllerPath[0] && !SamePath(Ctrl->ControllerPath, route))
        return "";
    return route;
}

#if defined(PLAT_I2C_WDM) || defined(USB_HARNESS)
#include "plat_i2c_bus.h"

/* The WDM query's answer for one candidate; NULL is a candidate that is gone. */
static int ProjectIdentity(const I2C_CAND *Candidate, const DW_CTRL *Ctrl,
                           const struct acpi_ident_entry *Entries, PLAT_ACPI_IDENT *Ident)
{
    const struct acpi_ident_entry *entry = NULL;
    const char *bound;

    UsbMemSet(Ident, 0, sizeof(*Ident));
    Ident->Size = sizeof(*Ident);
    Ident->Version = PLAT_ACPI_IDENT_VERSION;
    if (Candidate == NULL) return PLAT_I2C_NOT_READY;
    if (Entries == NULL) return PLAT_I2C_UNSUPPORTED;
    if (Candidate->IdentityIndex < ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES)
        entry = &Entries[Candidate->IdentityIndex];
    if (entry == NULL || !entry->kind) {
        Ident->Flags = PLAT_ACPI_NO_NODE;
        if (Candidate->FromAcpi) Ident->Kind = PLAT_ACPI_NODE_HIDI2C;
    } else {
        Ident->Kind = entry->kind;
        Ident->Flags = entry->flags;
        Ident->Sta = entry->sta;
        Ident->CidCount = entry->cid_count;
        UsbMemCpy(Ident->Hid, entry->hid, sizeof(Ident->Hid));
        UsbMemCpy(Ident->Cid, entry->cid, sizeof(Ident->Cid));
        UsbMemCpy(Ident->Path, entry->path, sizeof(Ident->Path));
    }
    /* The controller is the bound one, never the tables' static reading. */
    Ident->Flags &= ~(PLAT_ACPI_CONTROLLER | PLAT_ACPI_CONTROLLER_AMBIGUOUS |
                      PLAT_ACPI_CONTROLLER_TRUNCATED);
    bound = BoundController(Candidate, Ctrl);
    if (bound[0]) {
        Ident->Flags = (Ident->Flags & ~PLAT_ACPI_NO_NODE) | PLAT_ACPI_CONTROLLER;
        CopyAcpiPath(Ident->ControllerPath, sizeof(Ident->ControllerPath), bound);
    }
    return PLAT_I2C_OK;
}
#endif

#endif

#ifdef IDENTITY_STORE
static struct acpi_ident_entry *IdentityEntries;
static BOOLEAN IdentityStarted;

static void FinishIdentityScan(void *Scratch)
{
    USHORT total;
    UCHAR complete;

    if (IdentityEntries == NULL) return;
    CollectIdentity(IdentityEntries, Scratch, &total, &complete);
#ifdef LEGACY_LOGICAL_INVENTORY
    NtI2cIdentityPublish(IdentityEntries, total, complete);
#endif
}
#endif

#ifdef LEGACY_LOGICAL_INVENTORY

/* Discovery and controller wake run on the startup or serialized worker
   path. Copy only resolved firmware candidates, without preparing targets. */
static void PublishLogicalInventory(ULONG epoch)
{
    NT_I2C_INVENTORY_ROW *records = NULL;
    ULONG count = 0;
    BOOLEAN complete = (BOOLEAN)!DiscoveryIncomplete;
    int i, j;

    if (NCand != 0) {
        records = OsAlloc(NCand * sizeof(*records));
        if (records == NULL) {
            NtI2cPublish(epoch, NULL, 0, FALSE);
            return;
        }
    }

    for (i = 0; i < NCand; i++) {
        const I2C_CAND *cd = &Cands[i];
        PLAT_I2C_CANDIDATE *record;
        int owner = -1;

        for (j = 0; j < NCtrl; j++) {
            DW_CTRL *c = Ctrls[j];

            if (!CandidateController(c, cd->Ctrl, cd->CtrlPath)) continue;
            if (c->ControllerPath[0] && cd->CtrlPath[0]) {
                if (!SamePath(c->ControllerPath, cd->CtrlPath)) continue;
            } else if (!c->AcpiName[0] || !cd->Ctrl[0] ||
                       UsbMemCmp(c->AcpiName, cd->Ctrl, 4) != 0) {
                continue;
            }
            if (owner >= 0) {
                owner = -1;
                break;
            }
            owner = j;
        }
        if (owner < 0) {
            complete = FALSE;
            continue;
        }

        /* Several firmware descriptions can name the same address. */
        for (j = 0; (ULONG)j < count; j++)
            if (records[j].Candidate.Owner == (plat_u32)owner + 1 &&
                records[j].Candidate.Address == cd->Addr) break;
        if ((ULONG)j < count) continue;

        records[count].IdentityIndex = cd->IdentityIndex;
        CopyAcpiPath(records[count].ControllerPath, sizeof(records[count].ControllerPath),
                     BoundController(cd, Ctrls[owner]));
        record = &records[count++].Candidate;
        record->Owner = (plat_u32)owner + 1;
        record->Address = cd->Addr;
        record->Speed = cd->Fast ? PLAT_I2C_SPEED_FAST : PLAT_I2C_SPEED_STANDARD;
        record->Provenance = PLAT_I2C_PROVENANCE_FIRMWARE;
        record->RegisterCount = cd->NRegs;
        UsbMemCpy(record->Registers, cd->Regs, cd->NRegs * sizeof(cd->Regs[0]));
    }
    NtI2cPublish(epoch, records, count, complete);
}
#endif

void I2cControllerInit(void)
{
    int i;
    BOOLEAN acpi;
#ifdef LEGACY_LOGICAL_INVENTORY
    ULONG epoch = NtI2cInvalidate();
#endif
#ifdef IDENTITY_STORE
    BOOLEAN first = (BOOLEAN)!IdentityStarted;
    void *scratch = NULL;

    DiscoveryIncomplete = FALSE;
    if (first) {
        IdentityStarted = TRUE;
        IdentityEntries = (struct acpi_ident_entry *)OsAlloc(12960);
        if (IdentityEntries != NULL) scratch = (ExAllocatePool)(PagedPool, ACPI_IDENT_SCRATCH_BYTES);
#ifdef PLAT_I2C_WDM
        /* No scan without scratch: answer "no table", not "no node". */
        if (scratch == NULL) {
            OsFree(IdentityEntries);
            IdentityEntries = NULL;
        }
#endif
    }
#endif

    if (GetMode() == 0) {
        BusAwake = BusRunning = TRUE;
#ifdef IDENTITY_STORE
        if (first && IdentityEntries != NULL) {
            AcpiIdentityInit();
            FinishIdentityScan(scratch);
            OsFree(scratch);
        }
#endif
#ifdef LEGACY_LOGICAL_INVENTORY
        NtI2cPublish(epoch, NULL, 0, TRUE);
#endif
        return;
    }
    LOCK_INIT(AmlLock);
    /* PCI inventory runs before discovery. Rebuild only the ACPI/FCH ranges. */
    UsbMemSet(&AcpiRanges, 0, sizeof(AcpiRanges));
    NForbid = 0;
    acpi = (BOOLEAN)(AcpiInit() != 0);
#ifdef IDENTITY_STORE
    AcpiIdentityInit();
    if (AcpiTableFlags != 0) OMIT_CANDIDATE();
#endif
    if (acpi) {
        AcpiScan();
        EvaluatedControllers();
        if (FilterAddresses()) {
            int kept = 0;
            for (i = 0; i < NCand; i++) {
                I2C_CAND *cd = &Cands[i];
                if (FindOwnedController(cd->CtrlPath)) {
                    Cands[kept++] = *cd;
                } else {
                    OMIT_CANDIDATE();
                    UsbLog(LOG_DBG, "acpi: HID at %02x: resource source %s is not an owned controller, skipped\n",
                           cd->Addr, cd->CtrlPath);
                }
            }
            NCand = kept;
        }
    }
#ifndef PLAT_I2C_WDM
    AmdFixed();
#endif
#ifdef IDENTITY_STORE
    if (acpi) AmlScan((BOOLEAN)(first && IdentityEntries != NULL));
    if (first) {
        FinishIdentityScan(scratch);
        OsFree(scratch);
    }
    for (i = 0; i < NCand; i++) JoinCandidateIdentity(&Cands[i], IdentityEntries);
#else
    if (acpi) AmlScan(FALSE);
#endif
#ifdef PLAT_THC
    if (acpi) BindThc();
#endif
    for (i = 0; i < NCtrl; i++) {
        DW_CTRL *c = Ctrls[i];
#ifdef PLAT_THC
        if (c->Thc != NULL) continue;
#endif
        UsbLog(LOG_INFO, "i2c: DesignWare I2C controller %s%s%s at %08x, FIFO %u/%u, %u MHz%s\n", c->Name,
               c->AcpiName[0] ? " = " : "", c->AcpiName, c->Phys, c->TxDepth, c->RxDepth, c->ClkMhz,
               c->BiosFast ? ", fast mode set by the firmware" : "");
    }

    for (i = 0; i < NCtrl; i++) {
        Ctrls[i]->WakeFailed = FALSE;
        Ctrls[i]->Ready = (BOOLEAN)!Ctrls[i]->Gone;
    }
    BusAwake = BusRunning = TRUE;
#ifdef LEGACY_LOGICAL_INVENTORY
    PublishLogicalInventory(epoch);
#endif
}
/* Controller setup and HID restart run at PASSIVE_LEVEL on wake with
   the worker paused, or on the serialized worker after a failed wake. */
static BOOLEAN RestoreController(DW_CTRL *c)
{
    const char *path = c->WakePath[0] ? c->WakePath : c->ControllerPath;

#ifdef PLAT_THC
    if (c->Thc != NULL) {
        /* one that does not come back is tried again by ThcService, with its
           growing rests: each try can take a second */
        ThcStart(c->Thc, NULL);
        c->Gone = ThcDead(c->Thc);
        if (c->Gone) c->WakeRetries = 0;
        return (BOOLEAN)!c->Gone;
    }
#endif
    c->Gone = TRUE;
    RunControllerPower(c, path, "_PS0");
#ifndef PLAT_I2C_WDM
    if (c->Pci) {
        UCHAR pm = FindCap(c->Bus, c->Dev, c->Fn, 0x01);
        ULONG cmd;

        if (!RestorePciD0(c->Bus, c->Dev, c->Fn, pm)) goto unavailable;
        cmd = OsPciRead(c->Bus, c->Dev, c->Fn, 4, 2);
        if (!EnablePciMem(c->Bus, c->Dev, c->Fn, 0x10, c->Bar, cmd, 0x0002, 0))
            goto unavailable;
    }
#endif
    DwReset(c);
    if (RD(c, DW_COMP_TYPE) != DW_TYPE_VALUE) goto unavailable;
    DwInit(c, c->Kind);
    c->Gone = FALSE;
    return TRUE;

unavailable:
    RunControllerPower(c, path, "_PS3");
    return FALSE;
}


struct _I2C_TARGET {
    DW_CTRL *Ctrl;
    const I2C_CAND *Candidate;
    UCHAR Addr, Fast;
    BOOLEAN IntReady, RstReady, Attached;
    BOOLEAN LineProbe;               /* the next read checks the interrupt line */
    UCHAR LineMissed;
    ULONG LineChecked;
    GPIO_PIN IntPin, RstPin;
};

static void BusReference(void)
{
#ifndef USB_HARNESS
    InterlockedIncrement(&BusReferences);
#else
    BusReferences++;
#endif
}

static void BusRelease(void)
{
#ifndef USB_HARNESS
    InterlockedDecrement(&BusReferences);
#else
    BusReferences--;
#endif
}

static BOOLEAN ControllerReady(const DW_CTRL *c)
{
#ifdef PLAT_THC
    if (c->Thc != NULL && ThcDead(c->Thc)) return FALSE;
#endif
    return (BOOLEAN)(BusRunning && BusAwake && c->Ready);
}

/* Check before waiting and again once the transfer lock is held. A caller
   arriving during a power transition never waits behind that transition. */
static BOOLEAN EnterController(DW_CTRL *c)
{
    if (!ControllerReady(c)) return FALSE;
    ACQUIRE(c->Lock);
    if (ControllerReady(c)) return TRUE;
    RELEASE(c->Lock);
    return FALSE;
}

static int BusInventory(int *Controllers, int *Candidates, BOOLEAN *Fallback)
{
#ifndef PLAT_I2C_WDM
    int i;
#endif

    if (!BusRunning || !BusAwake) return I2C_NOT_READY;
#ifndef PLAT_I2C_WDM
    for (i = 0; i < NCtrl; i++) {
        if (!Ctrls[i]->Ready && !Ctrls[i]->WakeFailed) return I2C_NOT_READY;
    }
#endif
    *Controllers = NCtrl;
    *Candidates = NCand;
#ifdef PLAT_I2C_WDM
    *Fallback = FALSE;
#else
    *Fallback = (BOOLEAN)(Mode == 1);
#endif
    return I2C_OK;
}

static void ResolveLines(DW_CTRL *c, const I2C_CAND *cd, I2C_TARGET *t)
{
    AML_RESTRICTION scope;

    if (GpioMode() == 0 || (!cd->HasRst && !cd->HasInt)) return;
    BeginControllerAml(&scope, c, FALSE);
    if (cd->HasRst) t->RstReady = GpioResolvePin(cd->RstCtrl, cd->RstPin, &t->RstPin);
    if (cd->HasInt) t->IntReady = GpioResolvePin(cd->IntCtrl, cd->IntPin, &t->IntPin);
    if (AmlEndRestricted()) t->RstReady = t->IntReady = FALSE;
    t->LineChecked = OsTimeMs();
    if (t->IntReady)
        UsbLog(LOG_INFO, "i2c: %s uses GpioInt %s/%u (%s) for data ready\n", cd->Path,
               cd->IntCtrl, cd->IntPin, cd->IntActiveLow ? "active low" : "active high");
    if (t->RstReady)
        UsbLog(LOG_INFO, "i2c: %s uses reset line %s/%u\n", cd->Path, cd->RstCtrl, cd->RstPin);
}

static int BusOpen(int Controller, int Candidate, UCHAR Address,
                   I2C_TARGET **Target, I2C_TARGET_INFO *Info)
{
    DW_CTRL *c;
    const I2C_CAND *cd = NULL;
    I2C_TARGET *t;
    int result = I2C_NO_TARGET;

    *Target = NULL;
    if (!BusRunning || !BusAwake) return I2C_NOT_READY;
    if (Controller < 0 || Controller >= NCtrl || Candidate < I2C_FALLBACK ||
        (Candidate >= NCand &&
         (Candidate < I2C_PROTOCOL || Candidate >= I2C_PROTOCOL + NProto))) return I2C_NO_TARGET;
    c = Ctrls[Controller];
    if (!EnterController(c)) return I2C_NOT_READY;
    if (Candidate != I2C_FALLBACK) {
        cd = Candidate >= I2C_PROTOCOL ? &Protos[Candidate - I2C_PROTOCOL] : &Cands[Candidate];
        if (!CandidateController(c, cd->Ctrl, cd->CtrlPath)) goto done;
        Address = cd->Addr;
        if (Candidate >= I2C_PROTOCOL &&
            (HidCandidateAt(c, Address) || ProtoShadowed(c, Candidate - I2C_PROTOCOL))) goto done;
#ifdef PLAT_I2C_WDM
    } else {
        goto done;
#else
    } else if (Mode != 1 || (!c->Pci && !Owned(c->Phys)) || ProtoAt(c, Address)) {
        goto done;
#endif
    }
    if (Address > 0x7F) goto done;
#ifdef PLAT_THC
    if (c->Thc != NULL && c->Owner != NULL) goto done;
#endif
    t = (I2C_TARGET *)OsAlloc(sizeof(*t));
    if (t == NULL) {
        result = I2C_ERR;
        goto done;
    }
    t->Ctrl = c;
    t->Candidate = cd;
    t->Addr = Address;
    t->Fast = cd != NULL ? cd->Fast : c->BiosFast;
    if (cd != NULL && cd->FromAml) {
        ACQUIRE(AmlLock);
        RunControllerPower(c, cd->CtrlPath, "_PS0");
        ResolveLines(c, cd, t);
        RELEASE(AmlLock);
    }
    UsbMemSet(Info, 0, sizeof(*Info));
    Info->Address = Address;
    Info->Fast = t->Fast;
    UsbFormat(Info->Name, sizeof(Info->Name), "%s", c->AcpiName[0] ? c->AcpiName : c->Name);
    if (Candidate >= I2C_PROTOCOL) {
        Info->Registers[0] = ProtoFamily[Candidate - I2C_PROTOCOL];
    } else if (cd != NULL) {
        Info->RegisterCount = cd->NRegs;
        UsbMemCpy(Info->Registers, cd->Regs, sizeof(Info->Registers));
    }
#ifdef PLAT_THC
    if (c->Thc != NULL) c->Owner = t;       /* one input queue, one reader */
#endif
    BusReference();
    *Target = t;
    result = I2C_OK;

done:
    RELEASE(c->Lock);
    return result;
}

static void DrainRead(DW_CTRL *c)
{
#ifdef PLAT_THC
    if (c->Thc != NULL) return;             /* nothing is under way between two calls */
#endif
    if (c->Busy) {
        UCHAR tmp[64];
        DwCollect(c, tmp, c->BusyLen, TRUE);
    }
    c->Owner = NULL;
}

static void BusClose(I2C_TARGET *Target)
{
    DW_CTRL *c = Target->Ctrl;

#ifdef PLAT_THC
    if (c->Thc != NULL) {
        ACQUIRE(c->Lock);                   /* also while it sleeps or is gone */
        if (c->Owner == Target) {
            if (ControllerReady(c)) ThcDrain(c->Thc);
            c->Owner = NULL;
        }
        RELEASE(c->Lock);
        OsFree(Target);
        BusRelease();
        return;
    }
#endif
    if (EnterController(c)) {
        if (c->Owner == Target) DrainRead(c);
        RELEASE(c->Lock);
    }
    OsFree(Target);
    BusRelease();
}

static int BusWriteRead(I2C_TARGET *t, BOOLEAN Fast, const UCHAR *W, ULONG Wl,
                        UCHAR *R, ULONG Rl)
{
    DW_CTRL *c = t->Ctrl;
    int r;

    if (!EnterController(c)) return I2C_NOT_READY;
    if (Wl > 65535 || Rl > 65535 || (Wl && W == NULL) || (Rl && R == NULL)) {
        r = I2C_ERR;
#ifdef PLAT_THC
    } else if (c->Thc != NULL) {
        r = ThcTransfer(c->Thc, W, Wl, R, Rl);
#endif
    } else {
        DrainRead(c);
        r = DwXfer(c, t->Addr, Fast, W, Wl, R, Rl);
    }
    RELEASE(c->Lock);
    return r;
}

static int BusWrite(I2C_TARGET *t, const UCHAR *Buf, ULONG Len)
{
    return BusWriteRead(t, t->Fast, Buf, Len, NULL, 0);
}

static int BusRead(I2C_TARGET *t, BOOLEAN Fast, UCHAR *Buf, ULONG Len)
{
    return BusWriteRead(t, Fast, NULL, 0, Buf, Len);
}

#ifdef PLAT_THC
/* The node has no I2cSerialBus and its power belongs to acpi.sys: what the
   client asks is answered from what the start read. */
static int ThcEvaluate(const DW_CTRL *c, const I2C_CAND *cd, I2C_METHOD Method, I2C_METHOD_RESULT *Result)
{
    if (Method >= I2C_PS0) return I2C_OK;
    if (Result == NULL) return I2C_NO_TARGET;
    UsbMemSet(Result, 0, sizeof(*Result));
    if (Method == I2C_STA) {
        Result->Sta = 0xF;
    } else if (Method == I2C_DSM) {
        Result->DescriptorRegister = cd->Regs[0];
    } else {
        Result->Crs.NI2c = 1;
        Result->Crs.I2c[0].Addr = cd->Addr;
        Result->Crs.I2c[0].Speed = cd->Fast ? 400000 : 100000;
        CopyAcpiPath(Result->Crs.I2c[0].Ctrl, sizeof(Result->Crs.I2c[0].Ctrl), c->ControllerPath);
    }
    return I2C_OK;
}
#endif

static int BusEvaluate(I2C_TARGET *t, I2C_METHOD Method, I2C_METHOD_RESULT *Result)
{
    static const char *const methods[] = { "_STA", "_CRS", "_DSM", "_PS0", "_PS3", "_INI" };
    DW_CTRL *c = t->Ctrl;
    const I2C_CAND *cd = t->Candidate;
    int r = I2C_NO_TARGET;
    AML_VAL out;

    if (!EnterController(c)) return I2C_NOT_READY;
    if (cd == NULL || !cd->Path[0] || (unsigned)Method >= sizeof(methods) / sizeof(methods[0]))
        goto done;
#ifdef PLAT_THC
    if (c->Thc != NULL) {
        r = ThcEvaluate(c, cd, Method, Result);
        goto done;
    }
#endif
#ifdef PLAT_I2C_WDM
    if (Method == I2C_INI) goto done;
#endif
    ACQUIRE(AmlLock);
    if (Method >= I2C_PS0) {
        /* Raw ACPI candidates keep their original discovery policy. */
        /* _INI has run at discovery with its writes captured. */
        if (cd->FromAml && Method != I2C_INI) RunOptionalMethod(c, cd->Path, methods[Method]);
        r = I2C_OK;
    } else if (Result != NULL) {
        int aml;
        if (Method == I2C_DSM) {
            aml = DsmReg(c, cd->Path, &Result->DescriptorRegister);
        } else {
            aml = EvalHidMethod(c, cd->Path, methods[Method], NULL, 0, &out);
            if (aml == AML_OK) {
                if (Method == I2C_CRS) {
                    AmlParseCrs(&out, &Result->Crs);
                } else if (!AmlAsInt(&out, &Result->Sta)) {
                    aml = AML_FAIL;
                }
            }
            AmlFree(&out);
        }
        r = aml == AML_OK ? I2C_OK : aml == AML_BLOCKED ? I2C_DENIED : I2C_NO_TARGET;
    }
    RELEASE(AmlLock);
done:
    RELEASE(c->Lock);
    return r;
}

static int BusGpio(I2C_TARGET *t, I2C_GPIO_OP Op, BOOLEAN *Value)
{
    DW_CTRL *c = t->Ctrl;
    const I2C_CAND *cd = t->Candidate;
    int r = I2C_NO_TARGET;

    if (!EnterController(c)) return I2C_NOT_READY;
#ifdef PLAT_THC
    if (c->Thc != NULL) {
        if (Op == I2C_GPIO_INTERRUPT && Value != NULL) {
            *Value = ThcPending(c->Thc);
            r = ThcDead(c->Thc) ? I2C_NOT_READY : I2C_OK;
        }
        RELEASE(c->Lock);
        return r;
    }
#endif
    /* GPIO controllers can be shared by multiple I2C controllers. */
    ACQUIRE(AmlLock);
    if (Op == I2C_GPIO_INTERRUPT && t->IntReady && Value != NULL) {
        int level = GpioGet(&t->IntPin);
        ULONG now = OsTimeMs();
        if (level >= 0) {
            *Value = (BOOLEAN)(cd->IntActiveLow != 0 ? level == 0 : level != 0);
            r = I2C_OK;
            if (*Value) {
                t->LineProbe = FALSE;
                t->LineMissed = 0;
                t->LineChecked = now;
            } else if (now - t->LineChecked >= LINE_CHECK_MS) {
                /* Read without the line from time to time: data then means
                   that this pin is not the interrupt of the device. */
                t->LineChecked = now;
                t->LineProbe = TRUE;
                r = I2C_NO_TARGET;
            }
        }
    } else if (t->RstReady) {
        if (Op == I2C_GPIO_RESET_ASSERT || Op == I2C_GPIO_RESET_RELEASE) {
            GpioSet(&t->RstPin, (BOOLEAN)((Op == I2C_GPIO_RESET_ASSERT) != (cd->RstActiveLow != 0)));
            r = I2C_OK;
        } else if (Op == I2C_GPIO_HAS_RESET) {
            r = I2C_OK;
        }
    }
    RELEASE(AmlLock);
    RELEASE(c->Lock);
    return r;
}

static void CheckLine(I2C_TARGET *t, const UCHAR *Buf, ULONG Len)
{
    ULONG got = Len >= 2 ? (ULONG)Buf[0] | ((ULONG)Buf[1] << 8) : 0;

    if (!t->LineProbe) return;
    t->LineProbe = FALSE;
    if (got < 3 || got > Len) {
        t->LineMissed = 0;
        return;
    }
    if (++t->LineMissed < LINE_MISSES) return;
    t->IntReady = FALSE;
    UsbLog(LOG_INFO, "i2c: %s has data without its interrupt line, polling without GPIO\n",
           t->Candidate->Path);
}

static int BusPoll(I2C_TARGET *t, I2C_POLL_OP Op, UCHAR *Buf, ULONG Len)
{
    DW_CTRL *c = t->Ctrl;
    int r = I2C_IDLE;

    if (!EnterController(c)) return I2C_NOT_READY;
#ifdef PLAT_THC
    if (c->Thc != NULL) {
        if (Op == I2C_POLL_DRAIN) ThcDrain(c->Thc);
        else if (Op == I2C_POLL_START && Len != 0 && Len <= 512 && Buf != NULL) r = ThcInput(c->Thc, Buf, Len);
        RELEASE(c->Lock);
        return r;
    }
#endif
    if (Op == I2C_POLL_DRAIN) {
        if (c->Owner == t) DrainRead(c);
    } else if (Op == I2C_POLL_COLLECT) {
        if (c->Busy && c->Owner == t && Len == c->BusyLen && Buf != NULL) {
            r = DwCollect(c, Buf, Len, FALSE);
            if (!c->Busy) c->Owner = NULL;
            if (r == I2C_OK) CheckLine(t, Buf, Len);
        }
    } else if (Op == I2C_POLL_START && Len != 0 && Len <= 512 && Buf != NULL) {
        if (c->Busy) {
            r = I2C_DEFERRED;
        } else if (Len <= 64 && Len <= c->RxDepth && Len <= c->TxDepth) {
            r = DwStartRead(c, t->Addr, t->Fast, Len, t);
            if (r == I2C_OK) r = I2C_PENDING;
        } else {
            r = DwXfer(c, t->Addr, t->Fast, NULL, 0, Buf, Len);
            if (r == I2C_OK) CheckLine(t, Buf, Len);
        }
    }
    RELEASE(c->Lock);
    return r;
}

static int BusState(I2C_TARGET *t)
{
#ifdef PLAT_THC
    if (BusRunning && BusAwake && t->Ctrl->Thc != NULL) {
        if (ThcLost(t->Ctrl->Thc)) return I2C_WAKE_FAILED;
        if (!ThcUp(t->Ctrl->Thc)) return I2C_NOT_READY;
    }
#endif
    if (ControllerReady(t->Ctrl)) return I2C_OK;
    if (BusRunning && BusAwake && t->Ctrl->WakeFailed) return I2C_WAKE_FAILED;
    return I2C_NOT_READY;
}

static void BusAttached(I2C_TARGET *t)
{
    DW_CTRL *c = t->Ctrl;

    if (!EnterController(c)) return;
    t->Attached = TRUE;
    if (c->WakePath[0] == 0 && t->Candidate != NULL &&
        t->Candidate->FromAml)
        UsbMemCpy(c->WakePath, t->Candidate->CtrlPath, sizeof(c->WakePath));
    RELEASE(c->Lock);
}

const I2C_BUS I2cControllerBus = {
    sizeof(I2C_BUS), I2C_BUS_VERSION, BusReference, BusRelease,
    BusInventory, BusOpen, BusClose, BusWrite, BusRead, BusWriteRead,
    BusEvaluate, BusGpio, BusPoll, BusState, BusAttached
};

void I2cControllerSuspend(void)
{
    int i;

    BusAwake = FALSE;
#ifdef LEGACY_LOGICAL_INVENTORY
    NtI2cInvalidate();
#endif
    for (i = 0; i < NCtrl; i++) {
        DW_CTRL *c = Ctrls[i];

        ACQUIRE(c->Lock);
        if (c->Ready) {
#ifndef PLAT_I2C_WDM
            const char *path = c->WakePath[0] ? c->WakePath : c->ControllerPath;
#endif

            DrainRead(c);
            c->Ready = FALSE;
#ifndef PLAT_I2C_WDM
            ACQUIRE(AmlLock);
            RunControllerPower(c, path, "_PS3");
            RELEASE(AmlLock);
#endif
        }
        c->WakeRetries = 0;
        RELEASE(c->Lock);
    }
}

/* Run with the controller lock held. Keep it closed to clients until both
   AML and the guarded BAR / hardware restore have finished. */
static void RetryController(DW_CTRL *c)
{
#ifdef PLAT_THC
    /* no AML in it, and the lines of the other controllers need that lock */
    if (c->Thc != NULL) {
        c->Ready = RestoreController(c);
    } else
#endif
    {
        ACQUIRE(AmlLock);
        c->Ready = RestoreController(c);
        RELEASE(AmlLock);
    }
    if (c->Ready) {
        c->WakeRetries = 0;
    } else {
        c->WakeFailedAt = OsTimeMs();
        c->WakeFailed = (BOOLEAN)(c->WakeRetries == 0);
    }
}

void I2cControllerResume(void)
{
    int i;
#ifdef LEGACY_LOGICAL_INVENTORY
    ULONG epoch;
#endif

    if (!BusRunning) return;
#ifdef LEGACY_LOGICAL_INVENTORY
    epoch = NtI2cInvalidate();
#endif
    for (i = 0; i < NCtrl; i++) {
        Ctrls[i]->Ready = FALSE;
        Ctrls[i]->WakeFailed = FALSE;
    }
    BusAwake = TRUE;
    for (i = 0; i < NCtrl; i++) {
        DW_CTRL *c = Ctrls[i];

        ACQUIRE(c->Lock);
        DrainRead(c);
        c->WakeRetries = WAKE_RETRIES;
        RetryController(c);
        if (!c->Ready) UsbLog(LOG_INFO, "i2c: %s unavailable at wake, will retry\n", c->Name);
        RELEASE(c->Lock);
    }
#ifdef LEGACY_LOGICAL_INVENTORY
    if (Mode == 0) NtI2cPublish(epoch, NULL, 0, TRUE);
    else PublishLogicalInventory(epoch);
#endif
}

void I2cControllerService(void)
{
    int i;
#ifdef LEGACY_LOGICAL_INVENTORY
    ULONG epoch = 0;
#endif

    if (!BusRunning || !BusAwake) return;
    for (i = 0; i < NCtrl; i++) {
        DW_CTRL *c = Ctrls[i];

#ifdef PLAT_THC
        if (c->Ready && c->Thc != NULL && !ThcUp(c->Thc)) {
            ACQUIRE(c->Lock);
            if (ControllerReady(c)) ThcService(c->Thc);
            RELEASE(c->Lock);
        }
#endif
        if (c->Ready) continue;
        ACQUIRE(c->Lock);
        if (BusRunning && BusAwake && c->WakeRetries != 0 &&
            OsTimeMs() - c->WakeFailedAt >= WAKE_RETRY_MS) {
            c->WakeRetries--;
            RetryController(c);
#ifdef LEGACY_LOGICAL_INVENTORY
            if (c->Ready && epoch == 0) epoch = NtI2cInvalidate();
#endif
            if (c->Ready) UsbLog(LOG_INFO, "i2c: %s recovered after wake\n", c->Name);
            else if (c->WakeFailed) UsbLog(LOG_ERR, "i2c: %s wake retries exhausted\n", c->Name);
        }
        RELEASE(c->Lock);
    }
#ifdef LEGACY_LOGICAL_INVENTORY
    if (epoch != 0 && BusRunning && BusAwake) PublishLogicalInventory(epoch);
#endif
}

void I2cControllerShutdown(void)
{
    if (!BusRunning) return;
    BusRunning = FALSE;
#ifndef PLAT_I2C_WDM
    I2cControllerSuspend();
#endif
    AmlShutdown();
#if defined(PLAT_I2C_WDM) && defined(IDENTITY_STORE)
    /* A WDM image unloads and can start again: give the table back. */
    OsFree(IdentityEntries);
    IdentityEntries = NULL;
    IdentityStarted = FALSE;
#endif
}

#if defined(PLAT_I2C_WDM) && defined(PLAT_NT_ACPI_IDENTITY)
int I2cControllerIdentity(int Controller, int Candidate, PLAT_ACPI_IDENT *Ident)
{
    return ProjectIdentity(Candidate >= 0 && Candidate < NCand ? &Cands[Candidate] : NULL,
                           Controller >= 0 && Controller < NCtrl ? Ctrls[Controller] : NULL,
                           IdentityEntries, Ident);
}
#endif

#ifdef PLAT_I2C_WDM
int I2cControllerAssign(ULONGLONG RawBase, UCHAR *Registers, ULONG Length,
                        ULONG PciKey, USHORT Device, UCHAR Kind, ULONG Clock)
{
    DW_CTRL *c;
    ULONG priv = 0, reset = 3;
    int i;

    if (GetMode() == 0 || Length < 0x100 || NCtrl == MAX_CTRL ||
        RawBase > ~(ULONGLONG)0 - Length)
        return -1;
    for (i = 0; i < NCtrl; i++) {
        c = Ctrls[i];
        if (RawBase < c->AssignedBase + c->AssignedLength &&
            c->AssignedBase < RawBase + Length)
            return -1;
    }
    if (PciKey != MAXULONG) {
        Clock = LpssClock(Device);
        if (IsOldLpss(Device)) {
            Kind = (UCHAR)(Device >= 0x9C00 ? 2 : 1);
            Clock = Kind == 1 ? 133 : 100;
        }
        reset = Kind ? 3 : 7;
        priv = Kind ? 0x800 : Clock ? 0x200 : 0;
    } else {
        priv = KindPriv(Kind);
        reset = KindReset(Kind);
    }
    if (priv && Length < priv + 8) return -1;
    /* Reset only known LPSS windows. Unclassified PCI functions must
       identify themselves by the read-only component signature. */
    if (priv && (MmioRd32(Registers + priv + 4) & reset) != reset) {
        if (PciKey != MAXULONG) {
            MmioWr32(Registers + priv + 4, 0);
            OsStallUs(10);
        }
        MmioWr32(Registers + priv + 4, reset);
        OsStallUs(100);
    }
    if (MmioRd32(Registers + DW_COMP_TYPE) != DW_TYPE_VALUE) return -1;
    c = AddCtrl(RawBase, Registers, "PnP");
    if (c == NULL) return -1;
    c->Pci = (BOOLEAN)(PciKey != MAXULONG);
    if (c->Pci) {
        c->Bus = (UCHAR)(PciKey >> 8);
        c->Dev = (UCHAR)((PciKey >> 3) & 31);
        c->Fn = (UCHAR)(PciKey & 7);
        c->Device = Device;
        c->Vendor = 0x8086;
    }
    c->AssignedLength = Length;
    c->Kind = Kind;
    c->ClkMhz = Clock;
    c->Priv = priv;
    c->Rst = reset;
    DwInit(c, Kind);
    return NCtrl - 1;
}

#ifdef PLAT_THC
/* No register is touched here: the start follows when the tables are read. */
int I2cControllerAssignThc(ULONGLONG RawBase, UCHAR *Registers, ULONG Length,
                           ULONG PciKey, USHORT Device, void *Pdo)
{
    DW_CTRL *c;
    THC *thc;
    int i;

    if (GetMode() == 0 || NCtrl == MAX_CTRL || RawBase > ~(ULONGLONG)0 - Length) return -1;
    for (i = 0; i < NCtrl; i++) {
        c = Ctrls[i];
        if (RawBase < c->AssignedBase + c->AssignedLength && c->AssignedBase < RawBase + Length) return -1;
    }
    thc = ThcAssign(Registers, RawBase, Length, PciKey, Device, Pdo);
    if (thc == NULL) return -1;
    c = AddCtrl(RawBase, Registers, "THC");
    if (c == NULL) return -1;
    c->Thc = thc;
    c->Pci = TRUE;
    c->Bus = (UCHAR)(PciKey >> 8);
    c->Dev = (UCHAR)((PciKey >> 3) & 31);
    c->Fn = (UCHAR)(PciKey & 7);
    c->Device = Device;
    c->Vendor = 0x8086;
    c->AssignedLength = Length;
    c->Gone = TRUE;
    return NCtrl - 1;
}

void I2cControllerGone(int Controller)
{
    if (Controller >= 0 && Controller < NCtrl && Ctrls[Controller]->Thc != NULL) ThcGone(Ctrls[Controller]->Thc);
}
#endif

BOOLEAN I2cControllerChild(int Controller, int Candidate, UCHAR *Address)
{
    DW_CTRL *c;
    const I2C_CAND *cd;
    int i;

    if (Controller < 0 || Controller >= NCtrl || Candidate < 0 || Candidate >= NCand)
        return FALSE;
    c = Ctrls[Controller];
    cd = &Cands[Candidate];
    if (!CandidateController(c, cd->Ctrl, cd->CtrlPath))
        return FALSE;
    for (i = 0; i < Candidate; i++) {
        const I2C_CAND *other = &Cands[i];

        if (other->Addr == cd->Addr && CandidateController(c, other->Ctrl, other->CtrlPath))
            return FALSE;
    }
    *Address = cd->Addr;
    return TRUE;
}

BOOLEAN I2cControllerProtocolChild(int Controller, int Index, UCHAR *Address, UCHAR *Family)
{
    DW_CTRL *c;
    const I2C_CAND *cd;
    if (Controller < 0 || Controller >= NCtrl || Index < 0 || Index >= NProto)
        return FALSE;
    c = Ctrls[Controller];
    cd = &Protos[Index];
    if (!CandidateController(c, cd->Ctrl, cd->CtrlPath) || HidCandidateAt(c, cd->Addr) ||
        ProtoShadowed(c, Index))
        return FALSE;
    *Address = cd->Addr;
    *Family = ProtoFamily[Index];
    return TRUE;
}

void I2cControllerDeviceOff(int Controller, BOOLEAN PowerDown)
{
    DW_CTRL *c = Ctrls[Controller];
    BOOLEAN ready = c->Ready;

#ifdef PLAT_THC
    if (c->Thc != NULL) ThcLeave(c->Thc, TRUE);
#endif
    c->Ready = FALSE;
    ACQUIRE(c->Lock);
    c->WakeRetries = 0;
#ifdef PLAT_THC
    if (c->Thc != NULL) {
        ThcStop(c->Thc);
        ready = FALSE;
        ThcForget(c->Thc);
        if (!PowerDown) ThcDetach(c->Thc);
    }
#endif
    if (PowerDown && ready) {
        const char *path = c->WakePath[0] ? c->WakePath : c->ControllerPath;

        DrainRead(c);
        ACQUIRE(AmlLock);
        RunControllerPower(c, path, "_PS3");
        RELEASE(AmlLock);
    }
    if (!PowerDown) {
        c->Regs = NULL;
        c->Owner = NULL;
        c->Busy = 0;
        c->Gone = TRUE;
    }
    RELEASE(c->Lock);
}

void I2cControllerDeviceOn(int Controller)
{
    DW_CTRL *c = Ctrls[Controller];

    ACQUIRE(c->Lock);
#ifdef PLAT_THC
    if (c->Thc != NULL && c->Regs != NULL) ThcLeave(c->Thc, FALSE);
#endif
    if (BusRunning && c->Regs != NULL && !c->Ready) {
        c->WakeRetries = WAKE_RETRIES;
        RetryController(c);
    }
    RELEASE(c->Lock);
}
#endif

int I2cControllerCount(void)
{
    return NCtrl;
}

int I2cControllerDescribe(int Index, char *Buf, int Size)
{
    if (Index < NCtrl) {
        DW_CTRL *c = Ctrls[Index];
        return UsbFormat(Buf, Size, "I2CCTRL %d %s acpi=%s phys=%08x fifo=%u/%u clk=%u", Index, c->Name,
                         c->AcpiName[0] ? c->AcpiName : "-", c->Phys, c->TxDepth, c->RxDepth, c->ClkMhz);
    }
    return 0;
}

BOOLEAN I2cControllerInfo(int Index, UCHAR *Kind, char *Name, int NameSize, char *Detail, int DetailSize)
{
    if (Index < NCtrl) {
        DW_CTRL *c = Ctrls[Index];
        *Kind = 1;
        if (c->Pci) {
            UsbFormat(Name, NameSize, "I2C controller %02x:%02x.%u", c->Bus, c->Dev, c->Fn);
            UsbFormat(Detail, DetailSize, "DesignWare I2C, PCI %04X:%04X%s%s\nRegisters at %08X, FIFO %u/%u, "
                      "clock %u MHz", c->Vendor, c->Device, c->AcpiName[0] ? ", ACPI " : "", c->AcpiName, c->Phys,
                      c->TxDepth, c->RxDepth, c->ClkMhz);
        } else {
            UsbFormat(Name, NameSize, "I2C controller %s", c->Name);
            UsbFormat(Detail, DetailSize, "DesignWare I2C (ACPI / fixed address)\nRegisters at %08X, FIFO %u/%u, "
                      "clock %u MHz", c->Phys, c->TxDepth, c->RxDepth, c->ClkMhz);
        }
        return TRUE;
    }
    return FALSE;
}
