/* Withdraw a translated owner while a paced transfer is draining. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "plat_smb_host.h"

#define BDF 0xf8
#define PCI_ID 0x24138086UL
#define BASE 0x100000UL
#define EXTENT 32
#define CHECK(test) do { if (!(test)) { \
    printf("FAIL line %d: %s\n", __LINE__, #test); exit(1); \
} } while (0)

static PLAT_SMB_HOST Host;
static PLAT_SMB_WINDOW Window;
static int Gate, Starts, Kills, Closed, Finishes, Unmaps, Frees;
static plat_u8 Status;
static plat_smb_us Time;

static void Lock(void) { Gate = 1; }
static void Unlock(void) { Gate = 0; }
static int Context(void) { return 1; }

static int Claim(plat_u32 bdf, plat_u8 source, SMB_OWNER_GRANT *grant)
{
    (void)source;
    memset(grant, 0, sizeof(*grant));
    grant->Bdf = bdf;
    grant->PciId = PCI_ID;
    grant->Profile = SMB_OWNER_I801;
    grant->ConfigExtent = 256;
    grant->Range[PLAT_SMB_MMIO].Base = BASE;
    grant->Range[PLAT_SMB_MMIO].Extent = EXTENT;
    return PLAT_SMB_OK;
}

static int Current(const SMB_OWNER_GRANT *grant)
{
    (void)grant;
    return PLAT_SMB_OK;
}

static int PciRead(plat_u32 bdf, plat_u16 off, plat_u8 width, plat_u32 *value)
{
    (void)bdf;
    (void)width;
    switch (off) {
    case 0: *value = PCI_ID; break;
    case 4: *value = 2; break;       /* memory decode */
    case 0x40: *value = 1; break;    /* host enabled */
    default: return PLAT_SMB_INVALID;
    }
    return PLAT_SMB_OK;
}

static int Map(const SMB_OWNER_GRANT *grant, plat_u8 kind, void **map)
{
    (void)grant;
    (void)kind;
    *map = &Status;
    return PLAT_SMB_OK;
}

static int Unmap(void *map)
{
    (void)map;
    ++Unmaps;
    return PLAT_SMB_OK;
}

static plat_u8 SectionRead(void *map, plat_u16 off)
{
    plat_u8 sampled = Status;
    (void)map;
    if (off != 0) return 0;
    Status |= 0x40;                  /* status read latches INUSE */
    return sampled;
}

static void SectionWrite(void *map, plat_u16 off, plat_u8 value)
{
    (void)map;
    if (off == 0) Status &= (plat_u8)~value;
    if (off == 2 && (value & 0x40)) {
        ++Starts;
        Status |= 0x04;              /* no response from the target */
    }
    if (off == 2 && (value & 2)) {
        ++Kills;
        Status = (Status & 0x40) | 0x10;
    }
}

static int Read(void *map, plat_u16 off, plat_u8 *value)
{
    *value = SectionRead(map, off);
    return PLAT_SMB_OK;
}

static int Write(void *map, plat_u16 off, plat_u8 value)
{
    SectionWrite(map, off, value);
    return PLAT_SMB_OK;
}

static plat_smb_us Now(void) { return Time; }

static void Delay(plat_u16 us)
{
    plat_u32 bdf;
    Time += us;
    /* Run the competing owner at the gate release during abort_block. */
    if (Gate || Closed) return;

    CHECK(Starts == 1 && Kills == 1);
    Lock();
    CHECK(!PlatSmbCloseOwner(BDF) && !Frees && !Unmaps && !Finishes);
    Unlock();
    CHECK(PlatSmbEnumerate(Host, 0, &bdf) == PLAT_SMB_NOT_READY);
    Closed = 1;
}

static int PacedReady(const SMB_OWNER_GRANT *grant)
{
    (void)grant;
    return 1;
}

static int Enter(plat_u32 *saved) { *saved = 0; return 1; }
static void Leave(plat_u32 saved) { (void)saved; }
static void *Alloc(plat_u32 bytes) { return malloc(bytes); }
static void Free(void *lease) { ++Frees; free(lease); }

static int Finish(const SMB_OWNER_GRANT *grant)
{
    (void)grant;
    ++Finishes;
    return PLAT_SMB_OK;
}

static void Retain(const SMB_OWNER_GRANT *grant, plat_u8 reason)
{
    (void)grant;
    (void)reason;
}

const PLAT_SMB_OWNER_HOOKS PlatSmbOwner = {
    Lock, Unlock, Context, Claim, Current, PciRead, NULL, Map, Unmap,
    Read, Write, Now, Delay, PacedReady, Enter, Leave, SectionRead, SectionWrite,
    Alloc, Free, Finish, Retain, NULL
};

int __cdecl main(void)
{
    plat_u8 data = 0x5a, wire, used;

    CHECK(PlatSmbOpenHost(BDF, PLAT_SMB_CLAIM_WDM_TRANSLATED, &Host) == PLAT_SMB_OK);
    CHECK(PlatSmbClaimWindow(Host, BDF, PLAT_SMB_MMIO, BASE, EXTENT, &Window) == PLAT_SMB_OK);
    CHECK(PlatSmbPacedBlock(Window, 0x2c, 0, &data, 1, NULL, 0, &wire, &used) ==
          PLAT_SMB_NOT_READY && Closed && !wire && !used);
    CHECK(Frees == 1 && Unmaps == 1 && Finishes == 1);
    CHECK(PlatSmbRead8(Window, 0, &data) == PLAT_SMB_NOT_READY);
    CHECK(PlatSmbOpenHost(BDF, PLAT_SMB_CLAIM_WDM_TRANSLATED, &Host) == PLAT_SMB_OK);
    Lock();
    CHECK(PlatSmbCloseOwner(BDF) && Frees == 2 && Finishes == 2 && Unmaps == 1);
    Unlock();
    puts("RESULT tsmbclose PASS");
    return 0;
}
