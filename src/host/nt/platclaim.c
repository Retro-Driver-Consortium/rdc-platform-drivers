/*
 * platclaim.c - shared PCI BAR and GPIO claims from platscan.c.
 * Driver-level claims are cumulative and made at PASSIVE_LEVEL at init.
 */

#include "ntdrv.h"
#include "platclaim.h"
#ifdef PLAT_SMB_LEGACY
#include "platsmb.h"
#endif

#ifndef PLAT_SMB_ONLY
#define PCI_MAX_CLAIM   64      /* maximum reported PCI functions per image */
#define PCI_MAX_BAR     6

typedef struct _PCI_CLAIM {
    UCHAR Bus, Dev, Fn;
    ULONG Count;
    ULONG Base[PCI_MAX_BAR];
    ULONG BaseHigh[PCI_MAX_BAR];    /* upper dword of a 64-bit BAR above 4 GB */
    ULONG Off[PCI_MAX_BAR];         /* the BAR's configuration offset */
    ULONG OrigLow[PCI_MAX_BAR];     /* the BAR as read, to put back after a failed move */
    ULONG Size[PCI_MAX_BAR];
    UCHAR Type[PCI_MAX_BAR];        /* CmResourceTypeMemory or CmResourceTypePort */
} PCI_CLAIM;

static PCI_CLAIM Claims[PCI_MAX_CLAIM];
static ULONG NClaims;
#define GPIO_MAX_CLAIM 64
static struct {
    ULONG Base, Length;
} GpioClaims[GPIO_MAX_CLAIM];
static ULONG NGpioClaims;
static PDRIVER_OBJECT ClaimDriver;
/* The combined image appends the existing SMBus ranges to the same
   resource report. Reporting a second list would replace the first. */
#ifdef PLAT_SMB_LEGACY
static ULONG ClaimReport[3072 + (sizeof(CM_FULL_RESOURCE_DESCRIPTOR) +
                                  3 * NT_SMB_MAX_HOSTS * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR) + 3) / 4];
#else
static ULONG ClaimReport[3072];
#endif

/* read the function's BARs only, never sizing one by writing, into c: a
   conservative window per BAR, the controller register window
   or the base I/O port.  A 64-bit memory BAR (type 10b) is one BAR with its upper
   dword, which is not read as a BAR of its own; its range is claimed where it is
   now, above 4 GB included. */
#ifndef PLAT_I2C_WDM
static void ReadBars(PCI_CLAIM *c, ULONG MemSize)
{
    ULONG off;

    c->Count = 0;
    for (off = 0x10; off <= 0x24 && c->Count < PCI_MAX_BAR; ) {
        ULONG v = OsPciRead(c->Bus, c->Dev, c->Fn, off, 4);
        ULONG n = c->Count;

        if (v == 0) {                   /* unassigned */
            off += 4;
            continue;
        }
        c->Off[n] = off;
        c->OrigLow[n] = v;
        c->BaseHigh[n] = 0;
        if (v & 1) {                    /* I/O BAR */
            if ((v & ~3UL) == 0) {      /* unassigned: no address */
                off += 4;
                continue;
            }
            c->Base[n] = v & ~3UL;
            c->Size[n] = 4;
            c->Type[n] = CmResourceTypePort;
            off += 4;
        } else if ((v & 6) == 4) {      /* 64-bit memory BAR */
            c->Base[n] = v & ~(MemSize - 1);
            c->BaseHigh[n] = off + 4 <= 0x24 ? OsPciRead(c->Bus, c->Dev, c->Fn, off + 4, 4) : 0;
            c->Size[n] = MemSize;
            c->Type[n] = CmResourceTypeMemory;
            off += 8;
            if (c->Base[n] == 0 && c->BaseHigh[n] == 0) {
                continue;               /* unassigned: no address */
            }
        } else if ((v & 6) == 0) {      /* 32-bit memory BAR */
            c->Base[n] = v & ~(MemSize - 1);
            c->Size[n] = MemSize;
            c->Type[n] = CmResourceTypeMemory;
            off += 4;
            if (c->Base[n] == 0) {
                continue;               /* unassigned: no address */
            }
        } else {                        /* reserved type: not a BAR */
            off += 4;
            continue;
        }
        c->Count++;
    }
}

#endif

/* Report the full set together so adding a window retains earlier claims. */
static BOOLEAN ReportClaims(PDRIVER_OBJECT Drv, ULONG PciCount)
{
    PCM_RESOURCE_LIST list = (PCM_RESOURCE_LIST)ClaimReport;
    PCM_FULL_RESOURCE_DESCRIPTOR full;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR pd;
    BOOLEAN conflict = FALSE;
    NTSTATUS st;
    ULONG i, n;

    list->Count = 0;
    full = list->List;
    for (i = 0; i < PciCount; i++) {
        PCI_CLAIM *p = &Claims[i];

        full->InterfaceType = PCIBus;
        full->BusNumber = p->Bus;
        full->PartialResourceList.Version = 0;
        full->PartialResourceList.Revision = 0;
        full->PartialResourceList.Count = p->Count;
        pd = full->PartialResourceList.PartialDescriptors;
        for (n = 0; n < p->Count; n++) {
            pd[n].Type = p->Type[n];
            pd[n].ShareDisposition = CmResourceShareDeviceExclusive;
            pd[n].Flags = (USHORT)(p->Type[n] == CmResourceTypePort ?
                                   CM_RESOURCE_PORT_IO : CM_RESOURCE_MEMORY_READ_WRITE);
            pd[n].u.Port.Start.LowPart = p->Base[n];
            pd[n].u.Port.Start.HighPart = (LONG)p->BaseHigh[n];
            pd[n].u.Port.Length = p->Size[n];
        }
        list->Count++;
        full = (PCM_FULL_RESOURCE_DESCRIPTOR)((PUCHAR)full + sizeof(CM_FULL_RESOURCE_DESCRIPTOR) +
                                              (p->Count ? p->Count - 1 : 0) * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR));
    }
    if (NGpioClaims != 0) {
        full->InterfaceType = Internal;
        full->BusNumber = 0;
        full->PartialResourceList.Version = 0;
        full->PartialResourceList.Revision = 0;
        full->PartialResourceList.Count = NGpioClaims;
        pd = full->PartialResourceList.PartialDescriptors;
        for (i = 0; i < NGpioClaims; i++) {
            pd[i].Type = CmResourceTypeMemory;
            pd[i].ShareDisposition = CmResourceShareDeviceExclusive;
            pd[i].Flags = CM_RESOURCE_MEMORY_READ_WRITE;
            pd[i].u.Memory.Start.LowPart = GpioClaims[i].Base;
            pd[i].u.Memory.Start.HighPart = 0;
            pd[i].u.Memory.Length = GpioClaims[i].Length;
        }
        list->Count++;
        full = (PCM_FULL_RESOURCE_DESCRIPTOR)(pd + NGpioClaims);
    }
#ifdef PLAT_SMB_LEGACY
    full = NtSmbAppendClaims(list, full);
#endif
    st = IoReportResourceUsage(NULL, Drv, list, (ULONG)((PUCHAR)full - (PUCHAR)list),
                               NULL, NULL, 0, FALSE, &conflict);
    return (BOOLEAN)(NT_SUCCESS(st) && !conflict);
}

#ifdef PLAT_SMB_LEGACY
BOOLEAN PlatClaimReportCurrent(void)
{
    return ReportClaims(ClaimDriver, NClaims);
}
#endif

/* claim the function's BARs before anything is written to it: they are claimed
   where they are now, and only when no other driver owns them are BARs above
   4 GB moved below (PciReloc) and claimed again at their new place.  FALSE (and
   the function left out) when another driver owns one of its BARs, the report
   fails, or a BAR above 4 GB cannot be moved. */
#ifndef PLAT_I2C_WDM
BOOLEAN PlatClaimFunction(PDRIVER_OBJECT Drv, UCHAR Bus, UCHAR Dev, UCHAR Fn,
                          ULONG MemSize)
{
    PCI_CLAIM *c;
    PCI_CLAIM orig;
    ULONG n, cmd;
    BOOLEAN moved = FALSE;

    if (NClaims >= PCI_MAX_CLAIM) {
        return FALSE;
    }
    c = &Claims[NClaims];
    c->Bus = Bus;
    c->Dev = Dev;
    c->Fn = Fn;
    ReadBars(c, MemSize);
    if (c->Count == 0) {
        return TRUE;
    }
    if (!ReportClaims(Drv, NClaims + 1)) {
        UsbLog(LOG_INFO, "pci %u:%u.%u: its BARs are owned by another driver, left alone\n", Bus, Dev, Fn);
        c->Count = 0;
        ReportClaims(Drv, NClaims);              /* back to the claims kept before this one */
        return FALSE;
    }
    orig = *c;
    cmd = OsPciRead(Bus, Dev, Fn, 0x04, 2);
    for (n = 0; n < orig.Count; n++) {
        if (orig.BaseHigh[n] != 0) {
            ULONG addr = UsbPciRelocateBar(Bus, Dev, Fn, orig.Off[n]);
            if (addr == 0) {
                UsbLog(LOG_INFO, "pci %u:%u.%u: a BAR above 4 GB cannot be moved, left alone\n", Bus, Dev, Fn);
                goto Rollback;
            }
            moved = TRUE;
        }
    }
    if (moved) {
        ReadBars(c, MemSize);
        if (!ReportClaims(Drv, NClaims + 1)) {
            UsbLog(LOG_INFO, "pci %u:%u.%u: its moved BARs conflict, put back and left alone\n", Bus, Dev, Fn);
            goto Rollback;
        }
    }
    NClaims++;
    return TRUE;

Rollback:
    if (moved) {
        OsPciWrite(Bus, Dev, Fn, 0x04, cmd & ~3UL, 2);
        for (n = 0; n < orig.Count; n++) {
            if (orig.BaseHigh[n] != 0) {
                OsPciWrite(Bus, Dev, Fn, orig.Off[n], orig.OrigLow[n], 4);
                OsPciWrite(Bus, Dev, Fn, orig.Off[n] + 4, orig.BaseHigh[n], 4);
            }
        }
        OsPciWrite(Bus, Dev, Fn, 0x04, cmd, 2);
    }
    c->Count = 0;
    ReportClaims(Drv, NClaims);
    return FALSE;
}

#else
ULONG PlatClaimGpioCount(void)
{
    return NGpioClaims;
}

void PlatClaimTruncateGpioWindows(ULONG Count)
{
    if (NGpioClaims <= Count) return;
    NGpioClaims = Count;
    ReportClaims(ClaimDriver, NClaims);
}
#endif

BOOLEAN PlatClaimGpioWindow(ULONG Base, ULONG Length)
{
    ULONG i;

    for (i = 0; i < NGpioClaims; i++) {
        if (Base >= GpioClaims[i].Base && Length <= GpioClaims[i].Length &&
            Base - GpioClaims[i].Base <= GpioClaims[i].Length - Length) return TRUE;
    }
    if (NGpioClaims == GPIO_MAX_CLAIM) return FALSE;
    GpioClaims[NGpioClaims].Base = Base;
    GpioClaims[NGpioClaims++].Length = Length;
    if (ReportClaims(ClaimDriver, NClaims)) return TRUE;
    NGpioClaims--;
    ReportClaims(ClaimDriver, NClaims);
    return FALSE;
}

void PlatClaimSetDriver(PDRIVER_OBJECT Drv)
{
    ClaimDriver = Drv;
}
#endif /* PLAT_SMB_ONLY */
#ifdef PLAT_SMB_LEGACY
#include "plat_smb_host.h"

typedef struct _LEGACY_SMB LEGACY_SMB;
typedef struct {
    LEGACY_SMB *Owner;
    UCHAR Kind;
    UCHAR *Memory;
} LEGACY_SMB_MAP;

struct _LEGACY_SMB {
    SMB_OWNER_GRANT Grant;
    LEGACY_SMB_MAP Maps[SMB_OWNER_KINDS];
    UCHAR Retained, Unwind, DecodeOffset, Published;
    UCHAR PowerOffset, CommandBits, HostBits;
};

static LEGACY_SMB SmbOwners[NT_SMB_MAX_HOSTS];
static LEGACY_SMB *SmbSlots[256];
static KEVENT SmbGate;
static BOOLEAN SmbInitialized;

void NtSmbOwnerInit(void)
{
    KeInitializeEvent(&SmbGate, SynchronizationEvent, TRUE);
    SmbInitialized = TRUE;
}

BOOLEAN NtSmbEnabled(void)
{
    return (BOOLEAN)(SmbInitialized && OsGetConfig("Smbus", 1) != 0);
}

static int SmbContext(void)
{
    ULONG flags;

    __asm {
        pushfd
        pop eax
        mov flags, eax
    }
    return SmbInitialized && (flags & 0x200) && KeGetCurrentIrql() == PASSIVE_LEVEL;
}

static void SmbLock(void)
{
    KeWaitForSingleObject(&SmbGate, Executive, KernelMode, FALSE, NULL);
}

static void SmbUnlock(void)
{
    KeSetEvent(&SmbGate, 0, FALSE);
}

#define SMB_PCI_READ ReadSlot
#include "smbowner.h"
static int SmbClaim(plat_u32 bdf, plat_u8 source, SMB_OWNER_GRANT *grant)
{
    LEGACY_SMB *slot;

    if (!NtSmbEnabled() || !NtSmbClaimsCurrent()) return PLAT_SMB_NOT_READY;
    if (source != PLAT_SMB_CLAIM_LEGACY || bdf >= 256) return PLAT_SMB_DENIED;
    slot = SmbSlots[bdf];
    if (slot == NULL) return PLAT_SMB_DENIED;
    if (slot->Retained) return PLAT_SMB_NOT_READY;
    if (!slot->Published) return PLAT_SMB_DENIED;
    *grant = slot->Grant;
    return PLAT_SMB_OK;
}

static int SmbCurrent(const SMB_OWNER_GRANT *grant)
{
    LEGACY_SMB *slot = SmbSlots[grant->Bdf];

    return NtSmbEnabled() && NtSmbClaimsCurrent() && !(slot->Retained & SMB_RETAIN_LOST) &&
           slot->Grant.Generation == grant->Generation ? PLAT_SMB_OK : PLAT_SMB_NOT_READY;
}

static void SmbRetain(const SMB_OWNER_GRANT *grant, plat_u8 reason)
{
    /* The legacy images have no unload entry. Keep the reported ranges
       and this table for the life of the loaded image, including removal
       of its last port device. */
    SmbSlots[grant->Bdf]->Retained |= reason;
}

static BOOLEAN SmbPowerOn(LEGACY_SMB *slot)
{
    return (BOOLEAN)(!slot->PowerOffset ||
                     !(ReadSlot(slot->Grant.Bdf, slot->PowerOffset, 2) & 3));
}

static int SmbIdentity(LEGACY_SMB *slot)
{
    SMB_OWNER_GRANT *g = &slot->Grant;
    ULONG barOffset = g->Profile == SMB_OWNER_I801 ? 0x20 : 0x90;
    USHORT span = g->Range[PLAT_SMB_IO].Extent;
    ULONG barMask = span ? ~(ULONG)(span - 1) : 0;
    ULONG command = 0, mode = 0;

    if ((slot->Retained & SMB_RETAIN_LOST) || !NtSmbEnabled() || !NtSmbClaimsCurrent())
        return PLAT_SMB_NOT_READY;
    if (ReadSlot(g->Bdf, 0, 4) == g->PciId && SmbPowerOn(slot)) {
        if (!span) return PLAT_SMB_OK;
        command = ReadSlot(g->Bdf, 4, 2);
        if (g->ModeMask) mode = ReadSlot(g->Bdf, 0x40, 1);
        if (command < 0xffff && (command & 3) == slot->CommandBits &&
            mode < 0xff && (mode & 5) == slot->HostBits &&
            (g->Profile == SMB_OWNER_FCH ||
             (ReadSlot(g->Bdf, barOffset, 4) & (barMask | 1)) == (g->Range[PLAT_SMB_IO].Base | 1)))
            return PLAT_SMB_OK;
    }
    ++g->Generation;
    SmbRetain(g, SMB_RETAIN_LOST);
    return PLAT_SMB_NOT_READY;
}

static int SmbPciRead(plat_u32 bdf, plat_u16 off, plat_u8 width, plat_u32 *value)
{
    if (SmbIdentity(SmbSlots[bdf]) != PLAT_SMB_OK)
        return PLAT_SMB_NOT_READY;
    *value = ReadSlot(bdf, off, width);
    if (width < 4 && *value == 0xffffffffUL) return PLAT_SMB_ERR;
    return PLAT_SMB_OK;
}

static int SmbPciWrite(plat_u32 bdf, plat_u16 off, plat_u8 width, plat_u32 value)
{
    LEGACY_SMB *slot = SmbSlots[bdf];
    ULONG mask, live;

    if (off == 4 && (width == 1 || width == 2))
        mask = slot->Grant.DecodeMask;
    else if (off == 0x40 && width == 1)
        mask = slot->Grant.ModeMask;
    else
        return PLAT_SMB_DENIED;
    if (!mask) return PLAT_SMB_DENIED;
    if (SmbPciRead(bdf, off, width, &live) != PLAT_SMB_OK)
        return PLAT_SMB_NOT_READY;
    if (live == (width == 1 ? 0xffUL : 0xffffUL) || ((live ^ value) & ~mask))
        return PLAT_SMB_DENIED;
    OsPciWrite(0, (UCHAR)(bdf >> 3), (UCHAR)(bdf & 7), off, value, width);
    live = ReadSlot(bdf, off, width);
    if (live == value) {
        if (off == 4) slot->CommandBits = (UCHAR)(live & 3);
        else slot->HostBits = (UCHAR)(live & 5);
    }
    return live == value ? PLAT_SMB_OK : PLAT_SMB_ERR;
}

static int SmbMap(const SMB_OWNER_GRANT *grant, plat_u8 kind, void **out)
{
    LEGACY_SMB *slot = SmbSlots[grant->Bdf];
    LEGACY_SMB_MAP *map = &slot->Maps[kind];

    if (kind == PLAT_SMB_PM_MMIO) {
        map->Memory = (UCHAR *)OsMapMmio(0, grant->Range[kind].Base, grant->Range[kind].Extent);
        if (map->Memory == NULL) return PLAT_SMB_ERR;
    }
    map->Owner = slot;
    map->Kind = kind;
    *out = map;
    return PLAT_SMB_OK;
}

static int SmbUnmap(void *opaque)
{
    LEGACY_SMB_MAP *map = opaque;

    if (map->Memory != NULL) {
        OsUnmapMmio(map->Memory, map->Owner->Grant.Range[map->Kind].Extent);
        map->Memory = NULL;
    }
    map->Owner = NULL;
    return PLAT_SMB_OK;
}

/* Both the adapter and discovery serialize physical index/data pairs
   through SmbGate. The caller has already checked grant authority. */
static UCHAR SmbReadRegister(LEGACY_SMB_MAP *map, ULONG off)
{
    ULONG base = map->Owner->Grant.Range[map->Kind].Base;

    if (map->Memory != NULL) return MmioRd8(map->Memory + off);
    if (map->Kind == PLAT_SMB_IO) return OsIn8(base + off);
    OsOut8(base, (UCHAR)off);
    return OsIn8(base + 1);
}

static USHORT SmbDecodeBase(LEGACY_SMB *slot)
{
    LEGACY_SMB_MAP *pm = &slot->Maps[PLAT_SMB_PM_MMIO];
    UCHAR lo, hi;

    if (pm->Owner == NULL) pm = &slot->Maps[PLAT_SMB_PM_INDEXED];
    if (pm->Owner == NULL) return 0;
    lo = SmbReadRegister(pm, slot->DecodeOffset);
    hi = SmbReadRegister(pm, slot->DecodeOffset + 1);
    return SmbFchBase(slot->DecodeOffset, lo, hi);
}

static BOOLEAN SmbPmMmioEnabled(LEGACY_SMB *slot)
{
    LEGACY_SMB_MAP *pm = &slot->Maps[PLAT_SMB_PM_MMIO];
    UCHAR decode;

    if (!pm->Owner) return FALSE;
    decode = SmbReadRegister(pm, 4);  /* KernCZ PM MMIO enable */
    return (BOOLEAN)(decode != 0xff && (decode & 2) != 0);
}

static int SmbMapLive(LEGACY_SMB_MAP *map)
{
    LEGACY_SMB *slot = map->Owner;
    SMB_OWNER_GRANT *g = &slot->Grant;
    if (SmbIdentity(slot) != PLAT_SMB_OK) return PLAT_SMB_NOT_READY;
    if (!g->Range[PLAT_SMB_IO].Extent) return PLAT_SMB_OK;
    /* SmbIdentity matches the live host mode to the last checked write.
       The adapter requires SMBus host mode for transactions; its INUSE
       hand-off around a mode change runs in any mode. */
    if ((slot->CommandBits & 1) &&
        (g->Profile != SMB_OWNER_FCH ||
         ((!g->Range[PLAT_SMB_PM_MMIO].Extent || SmbPmMmioEnabled(slot)) &&
          SmbDecodeBase(slot) == g->Range[PLAT_SMB_IO].Base)))
        return PLAT_SMB_OK;
    ++g->Generation;
    SmbRetain(g, SMB_RETAIN_LOST);
    return PLAT_SMB_NOT_READY;
}

static int SmbRead8(void *opaque, plat_u16 off, plat_u8 *value)
{
    LEGACY_SMB_MAP *map = opaque;
    int r = SmbMapLive(map);

    if (r == PLAT_SMB_OK) {
        *value = SmbReadRegister(map, off);
        if (map->Kind == PLAT_SMB_IO &&
            (off == 0 || (off == 13 && map->Owner->Grant.Profile == SMB_OWNER_I801)) &&
            *value == 0xff) return PLAT_SMB_ERR;
    }
    return r;
}

static int SmbWrite8(void *opaque, plat_u16 off, plat_u8 value)
{
    LEGACY_SMB_MAP *map = opaque;
    ULONG base;
    int r = SmbMapLive(map);

    if (r != PLAT_SMB_OK) return r;
    base = map->Owner->Grant.Range[map->Kind].Base;
    if (map->Memory != NULL) MmioWr8(map->Memory + off, value);
    else if (map->Kind == PLAT_SMB_IO) OsOut8(base + off, value);
    else {
        OsOut8(base, (UCHAR)off);
        OsOut8(base + 1, value);
    }
    return PLAT_SMB_OK;
}

/* The adapter bounds each byte wait of paced block service at 1 ms with
   this clock and with a count of stalls. The NT tick of 10 to 15.6 ms
   cannot time that; the performance counter can, at any IRQL. */
static plat_smb_us SmbNowUs(void) { return OsTimeUs(); }

/* A positive delay is a bounded stall, callable at any IRQL. Zero runs
   outside the gate and gives up the processor so an admitted paced caller
   can finish during HandBack. */
static void SmbDelayUs(plat_u16 us)
{
    if (us) OsStallUs(us);
    else OsSleepMs(1);
}

/* The paced deadline section: no interrupt, DPC or thread on this
   processor runs until SmbLeave. The gate held by the caller excludes
   withdrawal on every processor. */
static int SmbEnter(plat_u32 *saved)
{
    *saved = OsEnterHigh();
    return 1;
}

static void SmbLeave(plat_u32 saved)
{
    OsLeaveHigh(saved);
}

/* Section access to the verified IO or MMIO transaction window only:
   no configuration cycle, which HIGH_LEVEL does not allow. */
static plat_u8 SmbSectionRead8(void *opaque, plat_u16 off)
{
    return SmbReadRegister((LEGACY_SMB_MAP *)opaque, off);
}

static void SmbSectionWrite8(void *opaque, plat_u16 off, plat_u8 value)
{
    LEGACY_SMB_MAP *map = opaque;

    if (map->Memory != NULL) MmioWr8(map->Memory + off, value);
    else OsOut8(map->Owner->Grant.Range[map->Kind].Base + off, value);
}

static int SmbPacedReady(const SMB_OWNER_GRANT *grant)
{
    (void)grant;
    return SmbContext() && OsTimeUsFine();
}

static int SmbFinish(const SMB_OWNER_GRANT *grant)
{
    UCHAR reason = SmbSlots[grant->Bdf]->Unwind;

    if (reason) SmbRetain(grant, reason);
    if (reason & (SMB_RETAIN_BUSY | SMB_RETAIN_IMC)) return PLAT_SMB_BUSY;
    return reason ? PLAT_SMB_ERR : PLAT_SMB_OK;
}

const PLAT_SMB_OWNER_HOOKS PlatSmbOwner = {
    SmbLock, SmbUnlock, SmbContext, SmbClaim, SmbCurrent, SmbPciRead, SmbPciWrite,
    SmbMap, SmbUnmap, SmbRead8, SmbWrite8, SmbNowUs, SmbDelayUs, SmbPacedReady,
    SmbEnter, SmbLeave, SmbSectionRead8, SmbSectionWrite8,
    OsAlloc, OsFree, SmbFinish, SmbRetain, NULL
};

void NtSmbUnwind(ULONG bdf, UCHAR reason)
{
    SmbLock();
    SmbSlots[bdf]->Unwind = reason;
    SmbUnlock();
}

static USHORT SmbDiscoverBase(const NT_SMB_BINDING *binding, UCHAR kind)
{
    LEGACY_SMB *slot = SmbSlots[binding->Bdf];
    USHORT base = 0;

    if (!SmbContext()) return 0;
    SmbLock();
    if (SmbIdentity(slot) == PLAT_SMB_OK &&
        (kind != PLAT_SMB_PM_MMIO || SmbPmMmioEnabled(slot)))
        base = SmbDecodeBase(slot);
    SmbUnlock();
    return base;
}

/* Publish PM alone to derive the FCH transaction aperture before adding
   it to the resource report. Promotion uses a fresh generation and lease. */
static int SmbOpenPm(NT_SMB_BINDING *binding, UCHAR kind, ULONG address)
{
    ULONG bdf = binding->Bdf;
    SMB_OWNER_GRANT *grant = &SmbSlots[bdf]->Grant;
    BOOLEAN memory = (BOOLEAN)(kind == PLAT_SMB_PM_MMIO);
    int r;

    SmbLock();
    if (SmbSlots[bdf]->Retained || !NtSmbClaimRanges(bdf, 0, 0, address, memory, FALSE)) {
        SmbUnlock();
        return PLAT_SMB_DENIED;
    }
    ++grant->Generation;
    grant->Range[kind].Base = address;
    grant->Range[kind].Extent = memory ? 8 : 256;
    SmbSlots[bdf]->Published = 1;
    SmbUnlock();

    r = PlatSmbOpenHost(bdf, PLAT_SMB_CLAIM_LEGACY, &binding->Host);
    if (r == PLAT_SMB_OK)
        r = PlatSmbClaimPm(binding->Host, bdf, kind, &binding->Pm);
    if (r != PLAT_SMB_OK) {
        if (binding->Host) (void)PlatSmbHandBack(binding->Host);
        binding->Host = 0;
        SmbLock();
        SmbSlots[bdf]->Published = 0;
        if (!SmbSlots[bdf]->Retained) {
            if (NtSmbClaimRanges(bdf, 0, 0, 0, FALSE, FALSE))
                grant->Range[kind].Extent = 0;
            else
                SmbRetain(grant, SMB_RETAIN_RESTORE);
        }
        SmbUnlock();
    }
    return r;
}

static int SmbProbePm(NT_SMB_BINDING *binding, UCHAR kind, ULONG address)
{
    LEGACY_SMB *slot = SmbSlots[binding->Bdf];
    int r = SmbOpenPm(binding, kind, address);

    if (r != PLAT_SMB_OK) return r;
    binding->Base = SmbDiscoverBase(binding, kind);
    r = PlatSmbHandBack(binding->Host);
    binding->Host = binding->Pm = 0;
    SmbLock();
    slot->Published = 0;
    if (!binding->Base && r == PLAT_SMB_OK)
        slot->Grant.Range[kind].Extent = 0;
    SmbUnlock();
    if (r != PLAT_SMB_OK) return r;
    return binding->Base ? PLAT_SMB_OK : PLAT_SMB_NO_TARGET;
}

static int SmbDiscoverFch(NT_SMB_BINDING *binding, ULONG id, ULONG rev,
                          UCHAR *pmKind, BOOLEAN *imc)
{
    ULONG lpc;
    int r = PLAT_SMB_NO_TARGET;

    *pmKind = PLAT_SMB_PM_MMIO;
    if (id == 0x790b1022UL && rev >= 0x51)
        r = SmbProbePm(binding, *pmKind, 0xfed80300UL);
    if (r != PLAT_SMB_OK) {
        *pmKind = PLAT_SMB_PM_INDEXED;
        r = SmbProbePm(binding, *pmKind, 0xcd6);
        if (r != PLAT_SMB_OK) return r;
    }

    if ((id >> 16) == 0x790b) {
        lpc = ReadSlot((0x14 << 3) | 3, 0, 4) & 0xffff;
        if (lpc == 0x1022 || lpc == 0x1d94) {
            lpc = ReadSlot((0x14 << 3) | 3, 0x40, 1);
            if (lpc == 0xffffffffUL || lpc == 0xff) return PLAT_SMB_ERR;
            *imc = (BOOLEAN)((lpc & 0x80) != 0);
        }
    }
    return PLAT_SMB_OK;
}

int NtSmbBind(ULONG bdf, ULONG id, NT_SMB_BINDING *binding)
{
    LEGACY_SMB *slot;
    SMB_OWNER_GRANT *g;
    ULONG bar, rev, value, i, pm = 0;
    USHORT span;
    UCHAR profile, pmKind = PLAT_SMB_PM_INDEXED;
    BOOLEAN imc = FALSE;
    int r = PLAT_SMB_DENIED;

    if (!SmbContext() || !NtSmbEnabled()) return PLAT_SMB_NOT_READY;
    if (bdf >= 256) return PLAT_SMB_DENIED;
    UsbMemSet(binding, 0, sizeof(*binding));
    binding->Bdf = bdf;
    profile = SmbProfile(id);
    if (!profile) return PLAT_SMB_UNSUPPORTED;
    span = (USHORT)(profile == SMB_OWNER_PIIX4 ? 16 : 32);

    SmbLock();
    if (!NtSmbClaimsCurrent() || SmbSlots[bdf] || ReadSlot(bdf, 0, 4) != id) {
        SmbUnlock();
        return PLAT_SMB_DENIED;
    }
    rev = ReadSlot(bdf, 8, 1);
    if (rev >= 0xff || ((USHORT)id == 0x1002 && rev < 0x40)) {
        SmbUnlock();
        return PLAT_SMB_DENIED;
    }
    for (i = 0; i < NT_SMB_MAX_HOSTS && SmbOwners[i].Grant.Profile; ++i) {}
    if (i == NT_SMB_MAX_HOSTS) {
        SmbUnlock();
        return PLAT_SMB_NO_MEMORY;
    }
    slot = SmbSlots[bdf] = &SmbOwners[i];
    g = &slot->Grant;
    ++g->Generation;
    g->Bdf = bdf;
    g->PciId = id;
    g->Profile = profile;
    g->ConfigExtent = 256;
    g->DecodeMask = (UCHAR)(profile == SMB_OWNER_I801 ? 1 : 0);
    g->ModeMask = (UCHAR)(profile == SMB_OWNER_I801 ? 5 : 0);
    slot->PowerOffset = SmbPowerOffset(bdf);
    slot->DecodeOffset = (UCHAR)((id == 0x780b1022UL && rev >= 0x41) ||
                         (id == 0x790b1022UL && rev >= 0x49) ||
                         id == 0x790b1d94UL ? 0 : 0x2c);
    if (!SmbPowerOn(slot)) {
        SmbUnlock();
        goto failed;
    }
    SmbUnlock();

    if (profile == SMB_OWNER_FCH) {
        r = SmbDiscoverFch(binding, id, rev, &pmKind, &imc);
        if (r != PLAT_SMB_OK) goto failed;
        pm = g->Range[pmKind].Base;
        binding->PmMemory = (BOOLEAN)(pmKind == PLAT_SMB_PM_MMIO);
    } else {
        bar = ReadSlot(bdf, profile == SMB_OWNER_I801 ? 0x20 : 0x90, 4);
        if (bar > 0xffff || !(bar & 1) || !(bar & ~(ULONG)(span - 1))) goto failed;
        binding->Base = (USHORT)(bar & ~(ULONG)(span - 1));
    }

    SmbLock();
    value = ReadSlot(bdf, 4, 2);
    if (value >= 0xffff) {
        SmbUnlock();
        r = PLAT_SMB_ERR;
        goto failed;
    }
    slot->CommandBits = (UCHAR)(value & 3);
    if (profile == SMB_OWNER_I801) {
        value = ReadSlot(bdf, 0x40, 1);
        if (value >= 0xff) {
            SmbUnlock();
            r = PLAT_SMB_ERR;
            goto failed;
        }
        slot->HostBits = (UCHAR)(value & 5);
    }
    if (!NtSmbClaimRanges(bdf, binding->Base, span, pm, binding->PmMemory, imc)) {
        SmbUnlock();
        r = PLAT_SMB_DENIED;
        goto failed;
    }
    ++g->Generation;
    g->Range[PLAT_SMB_IO].Base = binding->Base;
    g->Range[PLAT_SMB_IO].Extent = span;
    slot->Published = 1;
    if (imc) {
        g->Range[PLAT_SMB_IMC].Base = 0x3e;
        g->Range[PLAT_SMB_IMC].Extent = 256;
    }
    SmbUnlock();

    r = PlatSmbOpenHost(bdf, PLAT_SMB_CLAIM_LEGACY, &binding->Host);
    if (r != PLAT_SMB_OK) goto failed;
    if (profile == SMB_OWNER_I801) {
        r = PlatSmbPciRead(binding->Host, bdf, 4, 2, &value);
        if (r == PLAT_SMB_OK && !(value & 1))
            r = PlatSmbPciWrite(binding->Host, bdf, 4, 2, value | 1);
        if (r == PLAT_SMB_OK) r = PlatSmbPciRead(binding->Host, bdf, 0x40, 1, &value);
        if (r == PLAT_SMB_OK && (value & 5) != 1)
            r = PlatSmbPciWrite(binding->Host, bdf, 0x40, 1, (value & ~5UL) | 1);
        if (r != PLAT_SMB_OK) goto failed;
    }
    if (pm) {
        r = PlatSmbClaimPm(binding->Host, bdf, pmKind, &binding->Pm);
        if (r != PLAT_SMB_OK) goto failed;
    }
    r = PlatSmbClaimWindow(binding->Host, bdf, PLAT_SMB_IO, binding->Base, span, &binding->Registers);
    if (r == PLAT_SMB_OK && imc)
        r = PlatSmbClaimImc(binding->Host, bdf, &binding->Imc);
    if (r == PLAT_SMB_OK) return r;

failed:
    value = 0;
    if (binding->Host && PlatSmbHandBack(binding->Host) != PLAT_SMB_OK)
        value = SMB_RETAIN_RESTORE;
    SmbLock();
    slot->Published = 0;
    if (value) SmbRetain(g, (UCHAR)value);
    if (!slot->Retained) {
        if (NtSmbClaimRanges(bdf, 0, 0, 0, FALSE, FALSE)) {
            ULONG generation = g->Generation;

            UsbMemSet(slot, 0, sizeof(*slot));
            slot->Grant.Generation = generation;
            SmbSlots[bdf] = NULL;
        } else {
            SmbRetain(g, SMB_RETAIN_RESTORE);
        }
    }
    SmbUnlock();
    UsbMemSet(binding, 0, sizeof(*binding));
    return r;
}
#endif /* PLAT_SMB_LEGACY */
