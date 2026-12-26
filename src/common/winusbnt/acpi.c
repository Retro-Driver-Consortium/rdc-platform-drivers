/*
 * acpi.c - finds the ACPI tables of the firmware (RSDP in the EBDA or the
 * BIOS area, RSDT / XSDT, FADT -> DSDT, SSDTs). Windows NT 3.x / 4.0 have no
 * ACPI support of their own; the HID over I2C code reads the definition
 * blocks to learn where touch pads and touch screens are.
 */

#include "winusbnt.h"
#include "acpi.h"
#include "../acpiident/acpi_ident_types.h"

#define ACPI_MAX_TABLES 48

typedef struct {
    ACPI_TABLE Tables[ACPI_MAX_TABLES];
    int Count;
    const ACPI_TABLE *Dsdt;
    BOOLEAN Done;
} ACPI_LIST;

static ACPI_LIST Shared;
#ifdef PLAT_NT_ACPI_IDENTITY
static ACPI_LIST Identity;
ULONG AcpiTableFlags;
#endif

#define SIG_FADT ACPI_SIG('F', 'A', 'C', 'P')
#define SIG_DSDT ACPI_SIG('D', 'S', 'D', 'T')
#define SIG_SSDT ACPI_SIG('S', 'S', 'D', 'T')

static BOOLEAN SumOk(const UCHAR *p, ULONG n)
{
    UCHAR s = 0;
    ULONG i;

    for (i = 0; i < n; i++) {
        s = (UCHAR)(s + p[i]);
    }
    return (BOOLEAN)(s == 0);
}

static ULONG Rd32(const UCHAR *p)
{
    return (ULONG)p[0] | ((ULONG)p[1] << 8) | ((ULONG)p[2] << 16) | ((ULONG)p[3] << 24);
}

static int ReadTableHeader(ULONG Phys, ULONG *Len, ULONG *Sig)
{
    const UCHAR *h;

    if (Phys == 0 || Phys >= 0xFFFFF000UL) return 0;
    h = (const UCHAR *)OsMapMmio(0, Phys, 36);
    if (h == NULL) return 0;
    *Sig = Rd32(h);
    *Len = Rd32(h + 4);
    OsUnmapMmio((void *)h, 36);
    return 1;
}

/* maps one table; NULL when the header or the checksum is wrong */
static const UCHAR *MapTable(ULONG Phys, ULONG *Len, ULONG *Sig, BOOLEAN Strict)
{
    ULONG len;
    UCHAR *t;

    if (!ReadTableHeader(Phys, &len, Sig)) return NULL;
    if (len < 36 || len > 4UL * 1024 * 1024 || (Strict && len - 1 > 0xffffffffUL - Phys)) {
        return NULL;
    }
    t = (UCHAR *)OsMapMmio(0, Phys, len);
    if (t == NULL) {
        return NULL;
    }
    if (!SumOk(t, len)) {
        UsbLog(LOG_DBG, "acpi: table %c%c%c%c at %08x has a bad checksum\n", t[0], t[1], t[2], t[3], Phys);
        OsUnmapMmio(t, len);
        return NULL;
    }
    *Len = len;
    *Sig = Rd32(t);
    return t;
}

static void Add(ACPI_LIST *List, ULONG Phys, BOOLEAN FromFadt, ULONG *Flags)
{
    const UCHAR *t = NULL;
    ULONG len, sig = 0;
    int i;

    if (!Flags && List->Count >= ACPI_MAX_TABLES) return;
    for (i = 0; i < List->Count; i++) {
        if (List->Tables[i].Phys != Phys) continue;
        if (Flags && FromFadt) {
            if (List->Tables[i].Sig != SIG_DSDT) *Flags |= ACPI_TABLE_AML_UNREADABLE;
            else if (!List->Dsdt) List->Dsdt = &List->Tables[i];
        }
        return;
    }
    if (List->Count >= ACPI_MAX_TABLES) {
        if (!ReadTableHeader(Phys, &len, &sig))
            *Flags |= ACPI_TABLE_ENTRY_UNREADABLE;
        else if (FromFadt || sig == SIG_SSDT)
            *Flags |= ACPI_TABLE_AML_OMITTED;
        else if (sig == SIG_FADT)
            *Flags |= ACPI_TABLE_FADT_UNREADABLE;
        return;
    }
    /* Reuse a shared mapping so AML can correlate by table address. */
    if (Flags) {
        for (i = 0; i < Shared.Count; i++) {
            const ACPI_TABLE *table = &Shared.Tables[i];
            if (table->Phys != Phys || table->Len - 1 > 0xffffffffUL - Phys) continue;
            t = table->Va;
            len = table->Len;
            sig = table->Sig;
            break;
        }
    }
    if (!t) {
        t = MapTable(Phys, &len, &sig, (BOOLEAN)(Flags != NULL));
        if (t && Flags && FromFadt && sig != SIG_DSDT) {
            OsUnmapMmio((void *)t, len);
            t = NULL;
        }
    }
    if (Flags && FromFadt && sig != SIG_DSDT) {
        *Flags |= ACPI_TABLE_AML_UNREADABLE;
        return;
    }
    if (!t) {
        if (!Flags) return;
        if (FromFadt || sig == SIG_DSDT || sig == SIG_SSDT)
            *Flags |= ACPI_TABLE_AML_UNREADABLE;
        else if (sig == SIG_FADT)
            *Flags |= ACPI_TABLE_FADT_UNREADABLE;
        else if (!sig)
            *Flags |= ACPI_TABLE_ENTRY_UNREADABLE;
        return;
    }
    List->Tables[List->Count].Sig = sig;
    List->Tables[List->Count].Va = t;
    List->Tables[List->Count].Len = len;
    List->Tables[List->Count].Phys = Phys;
    if (Flags && FromFadt && !List->Dsdt)
        List->Dsdt = &List->Tables[List->Count];
    List->Count++;
    if (sig == SIG_FADT) {
        ULONG dsdt = len >= 44 ? Rd32(t + 40) : 0;

        if (Flags && len < 44) *Flags |= ACPI_TABLE_FADT_UNREADABLE;
        if (len >= 148) {
            if (Rd32(t + 144)) {
                if (Flags && !dsdt) *Flags |= ACPI_TABLE_AML_UNREADABLE;
            } else if (Rd32(t + 140)) {
                dsdt = Rd32(t + 140);
            }
        }
        if (dsdt) Add(List, dsdt, TRUE, Flags);
    }
}

static ULONG FindRsdp(ULONG Base, ULONG Len, ULONG *Flags)
{
    UCHAR *p = (UCHAR *)OsMapMmio(0, Base, Len);
    ULONG o, found = 0;

    if (p == NULL) {
        if (Flags) *Flags |= ACPI_TABLE_SEARCH_UNMAPPED;
        return 0;
    }
    for (o = 0; o + (Flags ? 8 : 20) <= Len; o += 16) {
        const UCHAR *candidate = p + o;
        int separate = Len - o < 20;
        if (memcmp(candidate, "RSD PTR ", 8)) continue;
        if (separate) {
            candidate = (const UCHAR *)OsMapMmio(0, Base + o, 20);
            if (!candidate) {
                *Flags |= ACPI_TABLE_RSDP_UNMAPPED;
                continue;
            }
        }
        if (SumOk(candidate, 20)) found = Base + o;
        if (separate) OsUnmapMmio((void *)candidate, 20);
        if (found) break;
    }
    OsUnmapMmio(p, Len);
    return found;
}

static const UCHAR *MapRoot(ULONG Phys, ULONG Expected, ULONG *Len, ULONG *Flags)
{
    ULONG sig;
    const UCHAR *t = MapTable(Phys, Len, &sig, (BOOLEAN)(Flags != NULL));

    if (Flags && t && sig != Expected) {
        OsUnmapMmio((void *)t, *Len);
        t = NULL;
    }
    if (Flags && !t) *Flags |= ACPI_TABLE_ROOT_UNREADABLE;
    return t;
}

/* The identity walk validates its own directory without changing AcpiTable. */
static int Scan(ACPI_LIST *List, ULONG *Flags)
{
    ULONG rsdp = 0;
    UCHAR *r;
    UCHAR *bda;
    ULONG root = 0;
    int entry = 4;
    const UCHAR *t;
    ULONG len, i;

    if (List->Done) return List->Count;
    List->Done = TRUE;
    bda = (UCHAR *)OsMapMmio(0, 0x400, 0x100);
    if (bda != NULL) {
        ULONG ebda = ((ULONG)bda[0x0E] | ((ULONG)bda[0x0F] << 8)) << 4;
        OsUnmapMmio(bda, 0x100);
        if (ebda >= 0x80000 && ebda < 0xA0000) rsdp = FindRsdp(ebda, 1024, Flags);
    } else if (Flags) {
        *Flags |= ACPI_TABLE_SEARCH_UNMAPPED;
    }
    if (rsdp == 0) rsdp = FindRsdp(0xE0000, 0x20000, Flags);
    if (rsdp == 0) {
        UsbLog(LOG_DBG, "acpi: no RSDP\n");
        return 0;
    }
    r = (UCHAR *)OsMapMmio(0, rsdp, 36);
    if (r == NULL) {
        if (Flags) *Flags |= ACPI_TABLE_RSDP_UNMAPPED;
        return 0;
    }
    if (r[15] >= 2 && Rd32(r + 28) == 0 && Rd32(r + 24) != 0) {
        root = Rd32(r + 24);
        entry = 8;
    }
    if (Flags && r[15] >= 2 && Rd32(r + 28))
        *Flags |= ACPI_TABLE_ROOT_UNREADABLE;
    t = root ? MapRoot(root, ACPI_SIG('X','S','D','T'), &len, Flags) : NULL;
    if (t == NULL) {
        root = Rd32(r + 16);
        entry = 4;
        t = MapRoot(root, ACPI_SIG('R','S','D','T'), &len, Flags);
    }
    OsUnmapMmio(r, 36);
    if (t == NULL) return 0;
    if (Flags && (len - 36) % entry) *Flags |= ACPI_TABLE_ROOT_UNREADABLE;
    for (i = 36; i + entry <= len; i += entry) {
        if (entry == 8 && Rd32(t + i + 4) != 0) {
            if (Flags) *Flags |= ACPI_TABLE_XSDT_HIGH;
            continue;
        }
        Add(List, Rd32(t + i), FALSE, Flags);
    }
    if (Flags) {
        unsigned aml_count = List->Dsdt ? 1 : 0;
        for (i = 0; i < (ULONG)List->Count; i++) {
            if (List->Tables[i].Sig == SIG_SSDT && ++aml_count > AML_TABLE_MAX)
                *Flags |= ACPI_TABLE_AML_OMITTED;
        }
        OsUnmapMmio((void *)t, len);
    } else {
#ifdef PLAT_I2C_WDM
        OsUnmapMmio((void *)t, len);
#endif
        UsbLog(LOG_INFO, "acpi: %d tables (%s at %08x)\n", List->Count, entry == 8 ? "XSDT" : "RSDT", root);
    }
    return List->Count;
}

int AcpiInit(void)
{
    return Scan(&Shared, NULL);
}

const ACPI_TABLE *AcpiTable(int Index)
{
    if (Index < 0 || Index >= Shared.Count) return NULL;
    return &Shared.Tables[Index];
}

#ifdef PLAT_NT_ACPI_IDENTITY
void AcpiIdentityInit(void)
{
    AcpiInit();
    Scan(&Identity, &AcpiTableFlags);
}

const ACPI_TABLE *AcpiIdentityTable(int Index)
{
    if (Index < 0 || Index >= Identity.Count) return NULL;
    return &Identity.Tables[Index];
}

const ACPI_TABLE *AcpiDsdt(void)
{
    return Identity.Dsdt;
}
#endif

#ifdef PLAT_I2C_WDM
void AcpiShutdown(void)
{
#ifdef PLAT_NT_ACPI_IDENTITY
    /* The reader fixture builds both views and resets them between cases. */
    while (Identity.Count != 0) {
        const ACPI_TABLE *table = &Identity.Tables[--Identity.Count];
        int i;

        for (i = 0; i < Shared.Count && table->Va != Shared.Tables[i].Va; i++) {}
        if (i == Shared.Count) OsUnmapMmio((void *)table->Va, table->Len);
    }
    Identity.Dsdt = NULL;
    Identity.Done = FALSE;
    AcpiTableFlags = 0;
#endif
    while (Shared.Count != 0) {
        const ACPI_TABLE *table = &Shared.Tables[--Shared.Count];

        OsUnmapMmio((void *)table->Va, table->Len);
    }
    Shared.Done = FALSE;
}
#endif
