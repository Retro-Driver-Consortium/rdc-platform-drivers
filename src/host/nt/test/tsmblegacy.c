/* Exercise the legacy claim owner, and adapter against simulated registers. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ntdrv.h"
#include "platsmb.h"
#include "plat_smb_host.h"

static ULONG Id, Command, Mode, Accesses, Starts, AuxAccesses;
static UCHAR Config, Aux, Status, Slave, PmIndex, ImcIndex;
static UCHAR Pm[256], Imc[256];
static ULONG Acquires, Releases;
static BOOLEAN ImcTimeout, IgnoreCommand, MapPm;
static UCHAR PmMemory[8], Revision = 0x49;
static ULONG Reports, Withdrawals, ReportFailsAt, ReportedRanges;
static BOOLEAN ClaimsCurrent = TRUE;
static BOOLEAN IgnoreAux, LoseAux, AdmitPaced, Stuck, FineClock, LateStart, Hang, BusyOnPort;
static ULONG PaceChecks, Clock, Yields, Kills, SectionKills, Sections;
static KIRQL Irql = PASSIVE_LEVEL, StartIrql = PASSIVE_LEVEL;
#define CHECK(test) do { if (!(test)) { \
    printf("FAIL line %d: %s\n", __LINE__, #test); exit(1); \
} } while (0)

ULONG OsGetConfig(const char *name, ULONG fallback)
{
    return strcmp(name, "Smbus") == 0 ? Mode : fallback;
}

ULONG OsPciRead(UCHAR bus, UCHAR dev, UCHAR fn, ULONG off, int width)
{
    CHECK(bus == 0);
    Accesses++;
    if (dev == 0x14 && fn == 3) return off == 0 ? 0x790e1022 : 0x80;
    CHECK(dev < 8 && fn == 0);
    switch (off) {
    case 0: CHECK(width == 4); return Id;
    case 4: CHECK(width == 2 || width == 1); return Command;
    case 8: CHECK(width == 1); return Id == 0x790b1022 ? Revision : 0;
    case 0x20: CHECK(width == 4); return 0x1001 + dev * 32;
    case 0x40: CHECK(width == 1); return Config;
    case 0x90: CHECK(width == 4); return 0x1001;
    }
    return 0;
}

void OsPciWrite(UCHAR bus, UCHAR dev, UCHAR fn, ULONG off, ULONG value, int width)
{
    CHECK(bus == 0 && dev < 8 && fn == 0);
    Accesses++;
    if (off == 4) {
        CHECK((width == 2 || width == 1) && ((value ^ Command) & ~1UL) == 0);
        if (!IgnoreCommand) Command = value;
    } else {
        CHECK(off == 0x40 && width == 1 && ((value ^ Config) & ~5UL) == 0);
        Config = (UCHAR)value;
    }
}

UCHAR OsIn8(ULONG port)
{
    Accesses++;
    if (port == 0xcd7) return Pm[PmIndex];
    if (port == 0x3f) return Imc[ImcIndex];
    switch (port & 31) {
    case 0: {
        UCHAR sampled = Status;
        if ((USHORT)Id == 0x8086 && Id != 0x71138086) Status |= 0x40;
        return sampled;
    }
    case 8: return Slave;
    case 5: return 1;
    case 7: return 0x71;
    case 12: AuxAccesses++; return 0;
    case 13: AuxAccesses++; return LoseAux ? 0xff : Aux;
    }
    return 0;
}

void OsOut8(ULONG port, UCHAR value)
{
    Accesses++;
    if (port == 0xcd6) { PmIndex = value; return; }
    if (port == 0xcd7) {
        Pm[PmIndex] = value;
        /* Another agent's transfer shows up after the port is selected. */
        if (PmIndex == 2 && BusyOnPort) Status = 1;
        return;
    }
    if (port == 0x3e) { ImcIndex = value; return; }
    if (port == 0x3f) {
        Imc[ImcIndex] = value;
        if (ImcIndex == 0x80 && value == 0x96) {
            if (Imc[0x83] == 0xb4) Acquires++;
            if (Imc[0x83] == 0xb5) Releases++;
            if (!ImcTimeout) Imc[0x82] = 0xfa;
        }
        return;
    }
    switch (port & 31) {
    case 8:
        Slave = (value & 0x20) ? 0 : (UCHAR)(value & 0x10);
        break;
    case 0:
        Status &= ~value;
        if (AdmitPaced && value == 0x80) Status = 0x42;
        break;
    case 2:
        if ((value & 2) && !Stuck) {
            Kills++;
            if (Irql == HIGH_LEVEL) SectionKills++;
            Status = (UCHAR)((Status & 0x40) | 0x10);
        }
        if (value & 0x40) {
            Starts++;
            StartIrql = Irql;
            /* LateStart: BYTE_DONE never comes, so the section must end the
               wait and KILL before it lowers IRQL. */
            if (Stuck || Hang || LateStart) Status = (Status & 0x40) | 1;
            else if ((USHORT)Id == 0x8086 && Id != 0x71138086 &&
                     (value & 0x1c) == 0x14 && !(Aux & 2)) {
                CHECK(AdmitPaced && PaceChecks >= 2);
                Status = 0xc1;
            } else Status = (Status & 0x40) | 2;
        }
        break;
    case 12: AuxAccesses++; break;
    case 13: AuxAccesses++; if (!IgnoreAux) Aux = value; break;
    }
}

void *OsAlloc(ULONG n) { return calloc(1, n); }
void OsFree(void *p) { free(p); }
void OsStallUs(ULONG us) { (void)us; }
ULONG OsTimeMs(void) { static ULONG ms; return ms++; }
ULONGLONG OsTimeUs(void) { return Clock += 3; }
BOOLEAN OsTimeUsFine(void) { PaceChecks++; return FineClock; }
ULONG OsEnterHigh(void)
{
    ULONG old = Irql;
    CHECK(Irql == PASSIVE_LEVEL);
    Irql = HIGH_LEVEL;
    Sections++;
    return old | 0x100;
}
void OsLeaveHigh(ULONG saved)
{
    CHECK(Irql == HIGH_LEVEL && saved == (PASSIVE_LEVEL | 0x100));
    Irql = (KIRQL)(saved & 0xff);
}
void OsSleepMs(ULONG ms) { (void)ms; Yields++; }
void *OsMapMmio(UCHAR bus, ULONG low, ULONG size)
{
    CHECK(bus == 0 && low == 0xfed80300UL && size == sizeof(PmMemory));
    return MapPm ? PmMemory : NULL;
}
void OsUnmapMmio(void *p, ULONG size) { (void)p; (void)size; }
UCHAR OsMmioRd8(const volatile void *p) { return *(const volatile UCHAR *)p; }
void OsMmioWr8(volatile void *p, UCHAR value) { *(volatile UCHAR *)p = value; }
void UsbLog(ULONG level, const char *format, ...) { (void)level; (void)format; }
int UsbFormat(char *buf, int size, const char *format, ...)
{ (void)size; (void)format; *buf = 0; return 0; }
void UsbMemSet(void *p, int value, ULONG size) { memset(p, value, size); }

KIRQL KeGetCurrentIrql(void) { return Irql; }
VOID KeInitializeEvent(PRKEVENT e, EVENT_TYPE type, BOOLEAN state)
{ (void)type; e->Header.SignalState = state; }
LONG KeSetEvent(PRKEVENT e, KPRIORITY inc, BOOLEAN wait)
{
    (void)inc; (void)wait;
    CHECK(!e->Header.SignalState);
    e->Header.SignalState = 1;
    return 0;
}
NTSTATUS KeWaitForSingleObject(PVOID p, KWAIT_REASON reason, KPROCESSOR_MODE mode,
                               BOOLEAN alert, PLARGE_INTEGER timeout)
{
    PRKEVENT e = p;
    (void)reason; (void)mode; (void)alert; (void)timeout;
    CHECK(e->Header.SignalState);
    e->Header.SignalState = 0;
    return STATUS_SUCCESS;
}
/* Record the owner's requests at the reporting boundary. */
BOOLEAN NtSmbClaimsCurrent(void) { return ClaimsCurrent; }
BOOLEAN NtSmbClaimRanges(ULONG slot, ULONG base, ULONG span, ULONG pm, BOOLEAN memory, BOOLEAN imc)
{
    (void)slot; (void)span; (void)memory;
    if (++Reports == ReportFailsAt) return FALSE;
    ReportedRanges = (base != 0) + (pm != 0) + (imc != 0);
    if (!ReportedRanges) Withdrawals++;
    return TRUE;
}

static NT_SMB_BINDING Probe(ULONG bdf, ULONG id)
{
    NT_SMB_BINDING binding;
    Id = id;
    CHECK(NtSmbBind(bdf, id, &binding) == PLAT_SMB_OK);
    return binding;
}

static int ReadPaced(NT_SMB_BINDING binding, UCHAR *value)
{
    UCHAR wire, used;
    int status = PlatSmbPacedBlock(binding.Registers, 0x15, 0xa8, NULL, 0, value, 1, &wire, &used);
    if (status == PLAT_SMB_OK) CHECK(wire == 1 && used == 1);
    return status;
}

static UCHAR Mailbox(NT_SMB_BINDING binding, UCHAR flag)
{
    UCHAR reply;

    CHECK(PlatSmbImcWrite8(binding.Imc, 0x82, 0) == PLAT_SMB_OK);
    CHECK(PlatSmbImcWrite8(binding.Imc, 0x83, flag) == PLAT_SMB_OK);
    CHECK(PlatSmbImcWrite8(binding.Imc, 0x80, 0x96) == PLAT_SMB_OK);
    CHECK(PlatSmbImcRead8(binding.Imc, 0x82, &reply) == PLAT_SMB_OK);
    return reply;
}

static int ReadFch(NT_SMB_BINDING binding, UCHAR *value)
{
    UCHAR status;
    int r = PlatSmbWrite8(binding.Registers, 4, 0x2b);
    if (r == PLAT_SMB_OK) r = PlatSmbWrite8(binding.Registers, 3, 0xa8);
    if (r == PLAT_SMB_OK) r = PlatSmbWrite8(binding.Registers, 2, 0x54);
    if (r == PLAT_SMB_OK) r = PlatSmbRead8(binding.Registers, 0, &status);
    if (r != PLAT_SMB_OK) return r;
    if (!(status & 2)) return PLAT_SMB_ERR;
    return PlatSmbRead8(binding.Registers, 7, value);
}

int __cdecl main(int argc, char **argv)
{
    NT_SMB_BINDING binding;
    PLAT_SMB_HOST token;
    UCHAR byte;
    ULONG prior;

    NtSmbOwnerInit();
    CHECK(PlatSmbOpenHost(0, PLAT_SMB_CLAIM_LEGACY, &token) == PLAT_SMB_NOT_READY);
    CHECK(NtSmbBind(0, 0x24c38086, &binding) == PLAT_SMB_NOT_READY);
    CHECK(Accesses == 0);

    Mode = 1;
    Command = 0x104;
    Config = 0x84;
    if (argc > 1 && strcmp(argv[1], "rollback") == 0) {
        NT_SMB_BINDING binding;
        Id = 0x24c38086;
        ReportFailsAt = 1;
        CHECK(NtSmbBind(0, Id, &binding) == PLAT_SMB_DENIED);
        CHECK(Withdrawals == 1 && !ReportedRanges);
        CHECK(PlatSmbOpenHost(0, PLAT_SMB_CLAIM_LEGACY, &token) == PLAT_SMB_DENIED);
        IgnoreCommand = TRUE;
        CHECK(NtSmbBind(0, Id, &binding) != PLAT_SMB_OK);
        CHECK(Withdrawals == 2 && !ReportedRanges && Command == 0x104);
        CHECK(PlatSmbOpenHost(0, PLAT_SMB_CLAIM_LEGACY, &token) == PLAT_SMB_DENIED);
        IgnoreCommand = FALSE;
        ClaimsCurrent = FALSE;
        CHECK(NtSmbBind(0, Id, &binding) == PLAT_SMB_DENIED);
        ClaimsCurrent = TRUE;
        CHECK(NtSmbBind(0, Id, &binding) == PLAT_SMB_OK);
        CHECK(PlatSmbHandBack(binding.Host) == PLAT_SMB_OK);
        return 0;
    }
    if (argc > 1 && (strcmp(argv[1], "pm-disabled") == 0 ||
                     strcmp(argv[1], "pm-lost") == 0)) {
        BOOLEAN enabled = (BOOLEAN)(strcmp(argv[1], "pm-lost") == 0);
        NT_SMB_BINDING binding;
        UCHAR status;

        Id = 0x790b1022;
        Command = 1;
        Revision = 0x51;
        MapPm = TRUE;
        memset(PmMemory, 0xff, sizeof(PmMemory));
        Pm[0] = 0x10;
        Pm[1] = 0x10;
        if (enabled) {
            PmMemory[0] = Pm[0];
            PmMemory[1] = Pm[1];
            PmMemory[4] = 2;
        }
        CHECK(NtSmbBind(0, Id, &binding) == PLAT_SMB_OK);
        CHECK(binding.PmMemory == enabled && binding.Base == 0x1000 && ReportedRanges == 3);
        if (enabled) {
            PmMemory[4] = 0;
            CHECK(PlatSmbRead8(binding.Registers, 0, &status) == PLAT_SMB_NOT_READY);
        }
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "clock") == 0) {
        SMB_OWNER_GRANT grant = {0};

        binding = Probe(0, 0x24438086);
        CHECK(!PlatSmbOwner.PacedReady(&grant)); /* the tick clock cannot time a byte */
        FineClock = TRUE;
        CHECK(PlatSmbOwner.PacedReady(&grant));
        Irql = DISPATCH_LEVEL;
        CHECK(!PlatSmbOwner.PacedReady(&grant));
        Irql = PASSIVE_LEVEL;
        prior = Clock;
        CHECK(PlatSmbOwner.NowUs() == prior + 3);
        PlatSmbOwner.DelayUs(0);
        CHECK(Yields == 1);
        PlatSmbOwner.DelayUs(10);
        CHECK(Yields == 1);
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "late") == 0) {
        binding = Probe(0, 0x24438086);
        FineClock = AdmitPaced = LateStart = TRUE;
        byte = 0xee;
        CHECK(ReadPaced(binding, &byte) == PLAT_SMB_TIMEOUT);
        CHECK(Starts == 1 && Kills == 1 && SectionKills == 1 && byte == 0xee);
        CHECK(StartIrql == HIGH_LEVEL && Irql == PASSIVE_LEVEL && Sections == 1);
        CHECK(Clock < 5000);
        LateStart = FALSE;
        CHECK(ReadPaced(binding, &byte) == PLAT_SMB_OK && byte == 0x71);
        CHECK(Starts == 2 && Kills == 1);
        CHECK(PlatSmbHandBack(binding.Host) == PLAT_SMB_OK);
        return 0;
    }
    if (argc > 1 && (strcmp(argv[1], "fch") == 0 || strcmp(argv[1], "held") == 0)) {
        Command = 1;
        Pm[0] = Pm[1] = 0x10;
        Pm[2] = 8;
        binding = Probe(0, 0x790b1022);
        CHECK(ReportedRanges == 3 && binding.Imc);
        CHECK(Mailbox(binding, 0xb4) == 0xfa && Acquires == 1 && Releases == 0);
        BusyOnPort = (BOOLEAN)(strcmp(argv[1], "held") == 0);
        CHECK(PlatSmbPmWrite8(binding.Pm, 2, 0) == PLAT_SMB_OK);
        CHECK(PlatSmbWrite8(binding.Registers, 8, 0x10) == PLAT_SMB_OK);
        if (BusyOnPort) {
            CHECK(PlatSmbRestorePciDecode(binding.Host, 0) == PLAT_SMB_BUSY);
            CHECK(Starts == 0 && Acquires == 1 && Releases == 0 && Slave == 0x10 && Pm[2] == 0);
            BusyOnPort = FALSE;
            Status = 0; /* the other transfer ends before unwind */
        } else {
            CHECK(ReadFch(binding, &byte) == PLAT_SMB_OK && byte == 0x71);
            CHECK(Starts == 1 && AuxAccesses == 0);
        }
        CHECK(PlatSmbWrite8(binding.Registers, 8, 0x20) == PLAT_SMB_OK);
        CHECK(PlatSmbPmWrite8(binding.Pm, 2, 8) == PLAT_SMB_OK);
        CHECK(Mailbox(binding, 0xb5) == 0xfa && Releases == 1);
        CHECK(PlatSmbHandBack(binding.Host) == PLAT_SMB_OK);
        CHECK(Slave == 0 && Pm[2] == 8);
        if (strcmp(argv[1], "fch") == 0) {
            CHECK(PlatSmbOpenHost(0, PLAT_SMB_CLAIM_LEGACY, &token) == PLAT_SMB_OK);
            CHECK(PlatSmbClaimPm(token, 0, PLAT_SMB_PM_INDEXED, &binding.Pm) == PLAT_SMB_OK);
            CHECK(PlatSmbClaimImc(token, 0, &binding.Imc) == PLAT_SMB_OK);
            ImcTimeout = TRUE;
            CHECK(Mailbox(binding, 0xb4) == 0 && Acquires == 2 && Releases == 1);
            CHECK(PlatSmbHandBack(token) == PLAT_SMB_BUSY);
            prior = Accesses;
            CHECK(PlatSmbOpenHost(0, PLAT_SMB_CLAIM_LEGACY, &token) == PLAT_SMB_NOT_READY);
            CHECK(token == 0 && Accesses == prior);
        } else {
            CHECK(PlatSmbOpenHost(0, PLAT_SMB_CLAIM_LEGACY, &token) == PLAT_SMB_OK);
            CHECK(PlatSmbHandBack(token) == PLAT_SMB_OK);
        }
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "piix4") == 0) {
        Command = 1;
        binding = Probe(0, 0x71138086);
        CHECK(PlatSmbWrite8(binding.Registers, 2, 0x54) == PLAT_SMB_OK);
        CHECK(PlatSmbRead8(binding.Registers, 7, &byte) == PLAT_SMB_OK && byte == 0x71);
        CHECK(Starts == 1 && AuxAccesses == 0 && PaceChecks == 0);
        CHECK(PlatSmbHandBack(binding.Host) == PLAT_SMB_OK);
        return 0;
    }
    if (argc > 1 && strlen(argv[1]) == 4 && argv[1][0] == '2') {
        ULONG device = strtoul(argv[1], NULL, 16);
        UCHAR wire, used;
        binding = Probe(0, (device << 16) | 0x8086);
        CHECK(ReadPaced(binding, &byte) == PLAT_SMB_NOT_READY);
        CHECK(Starts == 0 && AuxAccesses == 0);
        FineClock = AdmitPaced = TRUE;
        CHECK(ReadPaced(binding, &byte) == PLAT_SMB_OK && byte == 0x71);
        CHECK(StartIrql == HIGH_LEVEL && Irql == PASSIVE_LEVEL && Sections == 1);
        CHECK(PlatSmbPacedBlock(binding.Registers, 0x15, 0xa8, &byte, 1, NULL, 0,
                               &wire, &used) == PLAT_SMB_OK);
        CHECK(Starts == 2 && AuxAccesses == 0);
        CHECK(PlatSmbHandBack(binding.Host) == PLAT_SMB_OK);
        return 0;
    }
    binding = Probe(0, 0x24c38086);
    CHECK(Command == 0x105 && Config == 0x81);
    if (argc > 1 && strcmp(argv[1], "latch") == 0) {
        Status = 0x40;
        CHECK(PlatSmbRead8(binding.Registers, 0, &byte) == PLAT_SMB_OK && byte == 0x40);
        CHECK(PlatSmbWrite8(binding.Registers, 0, 0x40) == PLAT_SMB_DENIED);
        CHECK(Status == 0x40 && Starts == 0);
        Status = 1;
        CHECK(PlatSmbRead8(binding.Registers, 0, &byte) == PLAT_SMB_OK && byte == 1);
        CHECK(Status == 1 && Starts == 0);
        Status = 0;
    }
    if (argc > 1 && strcmp(argv[1], "aux") == 0) {
        Aux = 2;
        IgnoreAux = TRUE;
        CHECK(PlatSmbRead8(binding.Registers, 0, &byte) == PLAT_SMB_OK);
        CHECK(PlatSmbWrite8(binding.Registers, 13, 0) == PLAT_SMB_ERR);
        CHECK(PlatSmbWrite8(binding.Registers, 2, 0x54) == PLAT_SMB_DENIED);
        CHECK(PlatSmbWrite8(binding.Registers, 2, 0x44) == PLAT_SMB_OK);
        CHECK(PlatSmbRead8(binding.Registers, 0, &byte) == PLAT_SMB_OK && (byte & 2));
        CHECK(Aux == 2 && Starts == 1);
        IgnoreAux = FALSE;
    }
    if (argc > 1 && strcmp(argv[1], "kill") == 0) {
        CHECK(PlatSmbRead8(binding.Registers, 0, &byte) == PLAT_SMB_OK);
        Hang = TRUE;
        CHECK(PlatSmbWrite8(binding.Registers, 2, 0x44) == PLAT_SMB_OK && Starts == 1);
        CHECK(PlatSmbWrite8(binding.Registers, 2, 2) == PLAT_SMB_OK);
        CHECK(PlatSmbRead8(binding.Registers, 0, &byte) == PLAT_SMB_OK && (byte & 0x10));
        CHECK(PlatSmbHandBack(binding.Host) == PLAT_SMB_OK);
        CHECK(Kills == 1 && Command == 0x104 && Config == 0x84);
        return 0;
    }
    CHECK(PlatSmbPciWrite(binding.Host, 0, 0x20, 4, 0x2001) == PLAT_SMB_DENIED);
    CHECK(PlatSmbPciWrite(binding.Host, 0, 4, 2, Command ^ 4) == PLAT_SMB_DENIED);
    CHECK(PlatSmbPciWrite(binding.Host, 0, 0x40, 1, Config ^ 2) == PLAT_SMB_DENIED);
    CHECK(PlatSmbHandBack(binding.Host) == PLAT_SMB_OK);
    CHECK(Command == 0x104 && Config == 0x84);
    prior = Accesses;
    CHECK(PlatSmbOpenHost(0, PLAT_SMB_CLAIM_WDM_TRANSLATED, &token) == PLAT_SMB_DENIED);
    CHECK(token == 0 && Accesses == prior);
    CHECK(PlatSmbOpenHost(0, PLAT_SMB_CLAIM_LEGACY, &token) == PLAT_SMB_OK);
    Mode = 0;
    prior = Accesses;
    CHECK(PlatSmbHandBack(token) == PLAT_SMB_NOT_READY && Accesses == prior);
    CHECK(PlatSmbOpenHost(0, PLAT_SMB_CLAIM_LEGACY, &token) == PLAT_SMB_NOT_READY);
    CHECK(token == 0 && Accesses == prior);
    Mode = 1;

    binding = Probe(8, 0x24c38086);
    Stuck = TRUE;
    CHECK(PlatSmbRead8(binding.Registers, 0, &byte) == PLAT_SMB_OK);
    CHECK(PlatSmbWrite8(binding.Registers, 13, 2) == PLAT_SMB_OK);
    CHECK(PlatSmbWrite8(binding.Registers, 2, 0x54) == PLAT_SMB_OK);
    CHECK(PlatSmbHandBack(binding.Host) == PLAT_SMB_BUSY);
    CHECK(PlatSmbOpenHost(8, PLAT_SMB_CLAIM_LEGACY, &token) == PLAT_SMB_NOT_READY);
    CHECK(token == 0 && Command == 0x105 && Config == 0x81);
    puts("legacy SMBus binding passed");
    return 0;
}
