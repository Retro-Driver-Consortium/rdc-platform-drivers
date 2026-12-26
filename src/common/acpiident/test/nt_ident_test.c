/* Compare the NT adapter with the original flat fixtures and assertions. */
#define main flat_fixture_main
#include "acpiidtest.c"
#undef main
#undef acpi_ident_collect
#undef ACPI_H
#include "winusbnt.h"
#include "../../winusbnt/acpi.h"
#include "../nt_ident.h"

void AcpiShutdown(void);
const ACPI_TABLE *FixtureIdentityTable(int);
const ACPI_TABLE *FixtureAcpiDsdt(void);
extern ULONG FixtureAcpiTableFlags;

static ACPI_TABLE mock[AML_TABLE_MAX + 4];
static unsigned mock_count, comparisons;
static struct acpi_ident_entry duplicate_paths[2];
static int physical;
ULONG AcpiTableFlags;

const ACPI_TABLE *AcpiIdentityTable(int index)
{
    if (physical) return FixtureIdentityTable(index);
    return (unsigned)index < mock_count ? &mock[index] : NULL;
}

const ACPI_TABLE *AcpiDsdt(void)
{
    if (physical) return FixtureAcpiDsdt();
    return mock_count > 2 ? &mock[2] : NULL;
}

#define FALLBACK_PHYS 0x107000UL
static u8 bda[0x100], fallback_root[40];
static unsigned rejected_root_unmaps;

void *OsMapMmio(UCHAR bus, ULONG phys, ULONG len)
{
    (void)bus;
    if (phys == 0x400 && len == sizeof(bda)) {
        bda[14] = (u8)ebda_seg;
        bda[15] = (u8)(ebda_seg >> 8);
        return missing_pointer ? NULL : bda;
    }
    if (phys >= 0x200000UL && phys < 0x21c000UL && len <= sizeof(table_ssdt))
        return table_ssdt;
    if (phys == FALLBACK_PHYS && len <= sizeof(fallback_root)) return fallback_root;
    return ident_table_mmio(phys, len);
}

void OsUnmapMmio(void *p, ULONG len)
{
    if (p == table_root && len > 36) rejected_root_unmaps++;
}

void UsbLog(ULONG level, const char *fmt, ...)
{
    (void)level;
    (void)fmt;
}

static void checksum(u8 *table, unsigned len, unsigned field)
{
    unsigned i;
    u8 sum = 0;
    table[field] = 0;
    for (i = 0; i < len; i++) sum += table[i];
    table[field] = (u8)-sum;
}

static void start_reader(void)
{
    unsigned i, root_len = *(u32 *)(table_root + 4);
    /* The flat reader revisits repeated physical entries; the NT reader
       deduplicates them. Give each copy of the empty SSDT its own address. */
    for (i = 36; i + 8 <= root_len; i += 8) {
        if (*(u32 *)(table_root + i) == SSDT_PHYS)
            ident_u32(table_root + i, 0x200000UL + ((i - 36) / 8) * 0x1000);
    }
    checksum(table_root, root_len, 9);
    checksum(table_fadt, sizeof(table_fadt), 9);
    checksum(table_dsdt, sizeof(table_dsdt), 9);
    checksum(table_early, sizeof(table_early), 9);
    checksum(table_last, sizeof(table_last), 9);
    checksum(table_ssdt, sizeof(table_ssdt), 9);
    checksum(table_other, sizeof(table_other), 9);
    AcpiIdentityInit();
    AcpiTableFlags = FixtureAcpiTableFlags;
}

static struct acpi_ident_entry nt_entries[40];

static void compare_collect(struct acpi_ident_entry *entries, u16 *total, u8 *complete,
                            const struct acpi_ident_node *candidates, unsigned count, void *scratch)
{
    unsigned i;
    u16 nt_total;
    u8 nt_complete;

    acpi_ident_collect(entries, total, complete, candidates, count, scratch);
    physical = use_tables;
    if (physical) {
        start_reader();
    } else {
        mock[0].Sig = ACPI_SIG('F','A','C','P');
        mock[1].Sig = ACPI_SIG('A','P','I','C');
        mock_count = 2 + acpi_naml;
        AcpiTableFlags = root_xsdt & 2 ? ACPI_TABLE_ROOT_UNREADABLE : 0;
        for (i = 0; i < (unsigned)acpi_naml; i++) {
            u8 *table = malloc(36 + acpi_aml_len[i]);
            if (!table) exit(2);
            memcpy(table + 36, acpi_aml_tab[i], acpi_aml_len[i]);
            mock[i + 2].Va = table;
            mock[i + 2].Len = 36 + acpi_aml_len[i];
            mock[i + 2].Sig = i ? ACPI_SIG('S','S','D','T') : ACPI_SIG('D','S','D','T');
        }
    }
    AcpiNtIdentCollect(nt_entries, &nt_total, &nt_complete, candidates, count, scratch);
    comparisons++;
    if (comparisons == 1) memcpy(duplicate_paths, nt_entries + 29, sizeof(duplicate_paths));
    CHECK(nt_total == *total && nt_complete == *complete &&
          !memcmp(nt_entries, entries, sizeof(nt_entries)),
          "NT parity case %u: NT %u/%u flat %u/%u flags %lx", comparisons,
          nt_total, nt_complete, *total, *complete, (unsigned long)AcpiTableFlags);
    if (physical) {
        AcpiShutdown();
    } else {
        for (i = 2; i < mock_count; i++) free((void *)mock[i].Va);
    }
}

static void check_nt_reader(void)
{
    u16 total;
    u8 complete;
    static u8 empty[36];
    unsigned i;
    static const ULONG facts[] = {
        0, ACPI_TABLE_AML_OMITTED, ACPI_TABLE_AML_UNREADABLE, ACPI_TABLE_AML_UNREADABLE,
        ACPI_TABLE_RSDP_UNMAPPED, ACPI_TABLE_SEARCH_UNMAPPED,
        ACPI_TABLE_SEARCH_UNMAPPED, ACPI_TABLE_SEARCH_UNMAPPED,
        ACPI_TABLE_ROOT_UNREADABLE, 0, ACPI_TABLE_ENTRY_UNREADABLE,
        ACPI_TABLE_XSDT_HIGH, ACPI_TABLE_FADT_UNREADABLE,
        ACPI_TABLE_AML_UNREADABLE, ACPI_TABLE_AML_UNREADABLE,
        ACPI_TABLE_ROOT_UNREADABLE, ACPI_TABLE_AML_UNREADABLE,
        ACPI_TABLE_ROOT_UNREADABLE
    };

    physical = 1;
    for (i = 0; i < ARRAY_SIZE(ident_table_cases); i++) {
        ident_table_case_start(i);
        start_reader();
        CHECK(AcpiTableFlags == facts[i], "NT reader case %u flags %lx", i,
              (unsigned long)AcpiTableFlags);
        AcpiShutdown();
        if (ident_table_cases[i].unmapped) *ident_table_cases[i].unmapped = 0;
    }

    ident_tables(1, 1);
    start_reader();
    CHECK(AcpiTable(0) && AcpiTable(0)->Sig == ACPI_SIG('F','A','C','P') &&
          AcpiTable(2) && AcpiTable(2)->Sig == ACPI_SIG('A','P','I','C'), "NT AcpiTable order");
    AcpiShutdown();
    table_early[9]++;
    AcpiIdentityInit();
    AcpiTableFlags = FixtureAcpiTableFlags;
    AcpiNtIdentCollect(nt_entries, &total, &complete, NULL, 0, scan_scratch);
    CHECK(total == 1 && !complete && AcpiTableFlags == ACPI_TABLE_AML_UNREADABLE,
          "NT bad checksum makes AML incomplete");
    AcpiShutdown();

    ident_tables(1, 1);
    ident_u32(table_root + 36, OTHER_PHYS);
    ident_u32(table_root + 44, EARLY_PHYS);
    ident_u32(table_root + 52, FADT_PHYS);
    ident_u32(table_root + 60, LAST_PHYS);
    start_reader();
    AcpiNtIdentCollect(nt_entries, &total, &complete, NULL, 0, scan_scratch);
    CHECK(AcpiTable(0) && AcpiTable(0)->Sig == ACPI_SIG('A','P','I','C') &&
          AcpiTable(1) && AcpiTable(1)->Sig == ACPI_SIG('S','S','D','T') &&
          total == 3 && complete && !strcmp(nt_entries[0].path, "DSK0") &&
          !strcmp(nt_entries[1].path, "SSK0") && !strcmp(nt_entries[2].path, "SSK1") &&
          nt_entries[0].node_table == 0 && nt_entries[1].node_table == 1 &&
          nt_entries[2].node_table == 2, "NT DSDT leads AML even after an earlier SSDT");
    AcpiShutdown();

    /* The shared view predates signature validation. Only identity
       may use the fallback, and it must ignore the bogus root payload. */
    for (i = 0; i < 2; i++) {
        ident_tables(1, 1);
        memcpy(table_root, "APIC", 4);
        if (i) {
            ident_sdt(fallback_root, "RSDT", sizeof(fallback_root));
            ident_u32(fallback_root + 36, LAST_PHYS);
            checksum(fallback_root, sizeof(fallback_root), 9);
            ident_u32(table_rsdp + 16, FALLBACK_PHYS);
            checksum(table_rsdp, 20, 8);
            memcpy(table_bios, table_rsdp, sizeof(table_rsdp));
        }
        rejected_root_unmaps = 0;
        start_reader();
        AcpiNtIdentCollect(nt_entries, &total, &complete, NULL, 0, scan_scratch);
        CHECK(total == i && !complete && (!i || !strcmp(nt_entries[0].path, "SSK1")) &&
              AcpiTableFlags == ACPI_TABLE_ROOT_UNREADABLE && rejected_root_unmaps == 2,
              "wrong XSDT signature with fallback %u", i);
        CHECK(AcpiTable(0) && AcpiTable(0)->Phys == FADT_PHYS,
              "identity root validation leaves the shared table list alone");
        AcpiShutdown();
    }

    ident_tables(1, 1);
    ident_u32(table_fadt + 40, OTHER_PHYS);
    ident_u32(table_root + 44, LAST_PHYS);
    ident_u32(table_root + 60, LAST_PHYS);
    start_reader();
    CHECK(AcpiTable(1) && AcpiTable(1)->Phys == OTHER_PHYS && !AcpiDsdt() &&
          AcpiTableFlags == ACPI_TABLE_AML_UNREADABLE,
          "shared reader retains a non-DSDT FADT target in its original position");
    AcpiShutdown();

    ident_tables(1, 1);
    memset(table_bios, 0, sizeof(table_bios));
    memcpy(table_ebda + sizeof(table_ebda) - 16, table_rsdp, 16);
    start_reader();
    CHECK(!AcpiTable(0) && AcpiDsdt() && !AcpiTableFlags,
          "only identity probes an RSDP at the end of the search mapping");
    AcpiShutdown();

    /* Count distinct root entries using the same empty SSDT payload. */
    ident_tables(24, 1);
    start_reader();
    CHECK(AcpiTableFlags == ACPI_TABLE_AML_OMITTED, "NT reader records AML cap omission");
    AcpiShutdown();

    physical = 0;
    AcpiTableFlags = 0;
    mock[2].Va = table_dsdt;
    mock[2].Len = sizeof(table_dsdt);
    for (i = 3; i < 28; i++) {
        mock[i].Va = empty;
        mock[i].Len = sizeof(empty);
        mock[i].Sig = ACPI_SIG('S','S','D','T');
    }
    mock[26].Sig = ACPI_SIG('A','P','I','C');
    mock[25].Va = table_last;
    mock[25].Len = sizeof(table_last);
    mock[27].Va = table_early;
    mock[27].Len = sizeof(table_early);
    for (mock_count = 27; mock_count <= 28; mock_count++) {
        AcpiNtIdentCollect(nt_entries, &total, &complete, NULL, 0, scan_scratch);
        CHECK(total == 2 && complete == (mock_count == 27) &&
              !strcmp(nt_entries[0].path, "DSK0") && !strcmp(nt_entries[1].path, "SSK1") &&
              nt_entries[1].node_table == 23, "NT cap retains the first 24 AML tables");
    }
}

static void check_sta(void)
{
    struct acpi_ident_entry before[2];
    static const u32 sta_flags[] = {
        PLAT_ACPI_STA_LITERAL, PLAT_ACPI_STA_RETURN, PLAT_ACPI_STA_METHOD,
        PLAT_ACPI_STA_WRITTEN, PLAT_ACPI_STA_DEFAULT, PLAT_ACPI_STA_EVALUATED
    };
    unsigned i;
    /* The flat vectors contain two devices with identical truncated text. */
    CHECK(duplicate_paths[0].kind && duplicate_paths[1].kind &&
          !strcmp(duplicate_paths[0].path, duplicate_paths[1].path) &&
          duplicate_paths[0].node_offset != duplicate_paths[1].node_offset,
          "NT duplicate path fixture");
    nt_entries[0] = duplicate_paths[0];
    nt_entries[1] = duplicate_paths[1];
    nt_entries[2] = duplicate_paths[0];
    nt_entries[2].node_table++;
    memcpy(before, nt_entries, sizeof(before));
    for (i = 0; i < ARRAY_SIZE(sta_flags); i++) {
        nt_entries[1].flags = PLAT_ACPI_PATH_TRUNCATED | sta_flags[i];
        AcpiNtIdentOverlaySta(nt_entries, before[1].node_table, before[1].node_offset,
                             TRUE, 0xabcdef01UL, 0);
        CHECK(nt_entries[1].sta == 0xabcdef01UL &&
              nt_entries[1].flags == (PLAT_ACPI_PATH_TRUNCATED | PLAT_ACPI_STA_EVALUATED),
              "NT Integer STA replaces flag %u", i);
    }
    AcpiNtIdentOverlaySta(nt_entries, before[1].node_table, before[1].node_offset, TRUE, 7, 1);
    CHECK(!nt_entries[1].sta &&
          nt_entries[1].flags == (PLAT_ACPI_PATH_TRUNCATED | PLAT_ACPI_STA_METHOD),
          "NT high QWord STA is unavailable");
    AcpiNtIdentOverlaySta(nt_entries, nt_entries[2].node_table, before[0].node_offset, FALSE, 7, 0);
    CHECK(!nt_entries[2].sta && (nt_entries[2].flags & PLAT_ACPI_STA_METHOD) &&
          !memcmp(nt_entries, before, sizeof(before[0])), "NT blocked evaluation joins on table and offset");
    AcpiNtIdentOverlaySta(nt_entries, before[1].node_table, before[1].node_offset, FALSE, 0, 0);
    CHECK(!nt_entries[1].sta && (nt_entries[1].flags & PLAT_ACPI_STA_METHOD),
          "NT failed evaluation yields METHOD and zero");
}

int main(void)
{
    check_identity_vectors();
    check_identity_tables();
    check_identity_timing(NULL);
    check_sta();
    check_nt_reader();
    CHECK(!scan_allocations, "Flat scan allocation count");
    printf("NT ACPI identity: %u parity comparisons, %s (%d failures)\n",
           comparisons, fails ? "FAILED" : "ok", fails);
    return fails != 0;
}
