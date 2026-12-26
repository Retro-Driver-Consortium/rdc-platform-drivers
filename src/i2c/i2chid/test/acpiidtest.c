/* Project fixtures for first-scan ACPI identity evidence. */
#include "tp.h"
#undef ACPI_H
#include <time.h>
#include "acpiidtables.inc"
#define plat_mmio ident_table_mmio
#include "../../../core/acpi.h"
static unsigned scan_allocations;

static void *count_scan_alloc(u32 size)
{
    scan_allocations++;
    return kmalloc(size);
}

static struct {
    u32 remaining;
    unsigned used;
    u32 lookups;
    int full, exhausted, aliases, decl_cut, scope_cut;
} scan_stats;
#define IDENT_TEST_STATS(s) do { \
    scan_stats.remaining = (s)->remaining; \
    scan_stats.used = (s)->used; \
    scan_stats.full = (s)->full; \
    scan_stats.exhausted = (s)->exhausted; \
    scan_stats.aliases = (s)->aliases; \
    scan_stats.lookups = (s)->lookups; \
    scan_stats.decl_cut = (s)->decl_cut; \
    scan_stats.scope_cut = (s)->scope_cut; \
} while (0)
#define kmalloc count_scan_alloc
#include "../../../core/acpi.c"
#undef kmalloc
#undef IDENT_TEST_STATS
static u32 scan_scratch[ACPI_IDENT_SCRATCH_BYTES / sizeof(u32)];
#include "../../../core/acpigpio.c"

static void check_identity_tables(void)
{
#if defined(PLAT_ACPI_IDS_PUBLISHED) && PLAT_ACPI_IDS_PUBLISHED
    static struct acpi_ident_entry entries[40];
    unsigned i, j;
    u16 total;
    u8 complete;
    for (i = 0; i < ARRAY_SIZE(ident_table_cases); i++) {
        acpi_naml = -1;
        root_tab = NULL;
        ident_table_case_start(i);
        acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
        for (j = 0; j < 3 && ident_table_cases[i].paths[j]; j++)
            CHECK(!strcmp(entries[j].path, ident_table_cases[i].paths[j]), "L table order case %u row %u", i, j);
        CHECK(total == j && complete == ident_table_cases[i].complete, "L table-list omission case %u", i);
        if (ident_table_cases[i].unmapped) *ident_table_cases[i].unmapped = 0;
    }
    for (i = 0; i < 4; i++) {
        acpi_naml = -1;
        root_tab = NULL;
        ident_tables(0, 1);
        memset(table_bios, 0, sizeof(table_bios));
        memcpy(i & 1 ? table_bios + sizeof(table_bios) - 16 : table_ebda + sizeof(table_ebda) - 16, table_rsdp, 16);
        missing_rsdp = i >= 2;
        acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
        CHECK(i < 2 ? total == 1 && complete && !strcmp(entries[0].path, "DSK0") :
                      !total && !complete, "L final aligned RSDP start case %u", i);
    }
    missing_rsdp = 0;
    use_tables = 0;
#else
    CHECK(0, "L table-list omission evidence is unavailable");
#endif
}

static void check_identity_vectors(void)
{
#if defined(PLAT_ACPI_IDS_PUBLISHED) && PLAT_ACPI_IDS_PUBLISHED
    static u8 aml[1200000];
    static struct acpi_ident_entry entries[40];
    static const struct {
        u8 kind, count;
        u32 flags, sta;
        const char *hid, *controller;
    } cases[] = {
        {3,1,0xa011UL,15,"ELAN0501","I2C0"},
        {3,1,0x2012UL,15,"ELAN0501",""},
        {3,0,0x2002UL,15,"PNP0C50",""},
        {3,1,0x0414UL,0,"",""},
        {3,0,0x2004UL,15,"",""},
        {3,1,0x2018UL,15,"",""},
        {1,0,0x2004UL,15,"",""},
        {1,1,0x2011UL,15,"LEN0001",""},
        {3,0,0x0101UL,0,"PNP0C50",""},
        {3,5,0x2011UL,15,"PNP0C50",""},
        {3,0,0x0101UL,0x12345678UL,"PNP0C50",""},
        {3,0,0x0001UL,0,"PNP0C50",""},
        {3,0,0x0201UL,0x12345678UL,"PNP0C50",""},
        {3,0,0x0001UL,0,"PNP0C50",""},
        {3,0,0x1a001UL,15,"PNP0C50","I2C0"},
        {3,1,0x12011UL,15,"ELAN0501",""},
        {3,1,0x1a011UL,15,"ELAN0501","I2C0"},
        {3,1,0x1a011UL,15,"ELAN0501","I2C0"},
        {3,1,0x2a011UL,15,"ELAN0501",NULL},
        {3,1,0xa011UL,15,"ELAN0501","I2C0"},
        {3,1,0x2011UL,15,"FIRST001",""},
        {3,1,0x2011UL,15,"@@@0000",""},
        {3,0,0x2000UL,15,"",""},
        {3,0,0x2008UL,15,"",""},
        {3,0,0x2001UL,15,"PNP0C50",""},
        {3,1,0x2018UL,15,"",""}
    };
    static const struct {
        unsigned index;
        char cid[4][9];
    } cids[] = {
        {0, {"PNP0C50"}}, {1, {"PNP0C50"}}, {3, {"PNP0C50"}},
        {5, {"PNP0C50"}}, {7, {"PNP0303"}},
        {9, {"TEST0000", "TEST0001", "TEST0002", "TEST0003"}},
        {15, {"PNP0C50"}}, {16, {"PNP0C50"}}, {17, {"PNP0C50"}},
        {18, {"PNP0C50"}}, {19, {"PNP0C50"}}, {20, {"PNP0C50"}},
        {21, {"PNP0C50"}}, {25, {"PNP0C50"}}, {26, {"PNP0C50"}},
        {27, {"PNP0C50"}}, {28, {"PNP0C50"}}, {29, {"PNP0C50"}},
        {30, {"PNP0C50"}}
    };
    static const char *const detail_files[] = {
        "ident-region.bin", "ident-predicate.bin", "ident-size.bin",
        "ident-depth.bin", "ident-kind.bin", "ident-operands.bin", "ident-cut.bin", "ident-aliases.bin"
    };
    unsigned i, j;
    u16 total;
    u8 complete;
    FILE *f = fopen("ident.bin", "rb");
    CHECK(f != NULL, "L fixture file");
    if (!f) return;
    acpi_aml_tab[0] = aml;
    acpi_aml_len[0] = fread(aml, 1, sizeof(aml), f);
    fclose(f);
    acpi_naml = 1;
    acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
    CHECK(total == 31 && complete, "L all classified input nodes are listed");
    for (i = 0; i < ARRAY_SIZE(cases); i++) {
        const struct acpi_ident_entry *d = &entries[i];
        CHECK(d->kind == cases[i].kind && d->cid_count == cases[i].count &&
              d->flags == cases[i].flags && d->sta == cases[i].sta &&
              !strcmp(d->hid, cases[i].hid), "L values and provenance for node %u", i);
        if (cases[i].controller)
            CHECK(!strcmp(d->controller_path, cases[i].controller),
                  "L controller path for node %u", i);
    }
    {
        static const char *const legacy[] = {"FIRST001", "@@@0000", "", "", ""};
        struct acpi_hidi2c device;
        for (i = 20; i < 25; i++) {
            const u8 *op = aml + entries[i].node_offset;
            const u8 *end, *body;
            struct ident_path root, path;
            int width, upward;
            memset(&root, 0, sizeof(root));
            end = op + 2 <= aml + acpi_aml_len[0] && op[0] == 0x5b && op[1] == 0x82 ?
                acpi_aml_pkg_end(op + 2, aml + acpi_aml_len[0], &width) : NULL;
            body = end ? ident_name(op + 2 + width, end, &root, &path, &upward) : NULL;
            CHECK(body != NULL, "L retained node %u maps to a Device", i);
            if (!body) continue;
            hid_identity(&device, "NODE", body, end);
            CHECK(!strcmp(device.hid, legacy[i - 20]), "L legacy Name-only hid for node %u", i);
            if (i == 20 || i == 21)
                CHECK(!memcmp(device.hid, entries[i].hid, sizeof(device.hid)),
                      "L Device-body literal agrees byte for byte with inventory");
        }
    }
    CHECK(strlen(entries[18].controller_path) == 124, "L cut controller path");
    for (i = j = 0; i < 31; i++) {
        static const char zero[4][9] = {{0}};
        const char (*expected)[9] = zero;
        if (j < ARRAY_SIZE(cids) && cids[j].index == i) expected = cids[j++].cid;
        CHECK(!memcmp(entries[i].cid, expected, sizeof(entries[i].cid)),
              "L complete CID array for node %u", i);
    }
    CHECK(strlen(entries[26].path) == 59 && strlen(entries[27].path) == 64 &&
          strlen(entries[28].path) == 124 && strlen(entries[29].path) == 124 &&
          strlen(entries[30].path) == 124, "L path lengths");
    for (i = 26; i < 31; i++)
        CHECK(!!(entries[i].flags & PLAT_ACPI_PATH_TRUNCATED) == (i >= 29),
              "L path truncated only after a whole segment");
    CHECK(!strcmp(entries[29].path, entries[30].path) &&
          entries[29].node_offset != entries[30].node_offset,
          "L two identical cut paths are different devices");
    for (i = 0; i < ARRAY_SIZE(detail_files); i++) {
        f = fopen(detail_files[i], "rb");
        CHECK(f != NULL, "L detail fixture %s", detail_files[i]);
        if (!f) return;
        acpi_aml_len[0] = fread(aml, 1, sizeof(aml), f);
        fclose(f);
        acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
        switch (i) {
        case 0:
            CHECK(total == 1 && complete && !strcmp(entries[0].path, "KEY0"),
                  "L DataRegion preserves later Device");
            break;
        case 1:
            CHECK(total == 2 && complete &&
                  entries[0].flags == 0x2018UL && !entries[0].hid[0] &&
                  entries[1].flags == 0x2018UL && !entries[1].hid[0],
                  "L If and While predicates write HID");
            break;
        case 2:
            CHECK(total == 1 && complete && entries[0].flags == 0xa011UL &&
                  !strcmp(entries[0].controller_path, "I2C0"),
                  "L named BufferSize preserves encoded route");
            break;
        case 3:
            CHECK(total == 1 && !complete && !strcmp(entries[0].path, "KEY0"),
                  "L 256 nested containers skip the deep node and preserve the sibling");
            break;
        case 4:
            CHECK(total == 3 && complete &&
                  entries[0].kind == PLAT_ACPI_NODE_MOUSE &&
                  entries[1].kind == PLAT_ACPI_NODE_HIDI2C &&
                  !strcmp(entries[1].hid, "ACPI0C50") &&
                  entries[2].kind == PLAT_ACPI_NODE_MOUSE,
                  "L strict Kind patterns and HID over I2C then mouse precedence");
            break;
        case 5:
            CHECK(total == 10 && complete, "L evaluated operands and routes");
            CHECK(entries[0].flags & PLAT_ACPI_STA_WRITTEN, "L OperationRegion writes STA");
            CHECK(entries[1].flags & PLAT_ACPI_HID_WRITTEN, "L BufferSize writes HID");
            CHECK(entries[2].flags & PLAT_ACPI_STA_WRITTEN, "L deep Method writes STA");
            CHECK(!strcmp(entries[3].controller_path, "I2C0") &&
                  !(entries[3].flags & PLAT_ACPI_CONTROLLER_AMBIGUOUS),
                  "L deep Method Return provides the controller");
            CHECK(!strcmp(entries[4].controller_path, "I2C0") &&
                  !(entries[4].flags & PLAT_ACPI_CONTROLLER_AMBIGUOUS),
                  "L four Alias links provide the controller");
            CHECK(!entries[5].controller_path[0] &&
                  (entries[5].flags & PLAT_ACPI_CONTROLLER_AMBIGUOUS),
                  "L controller Alias cycle is ambiguous");
            CHECK(entries[6].flags & PLAT_ACPI_STA_WRITTEN, "L BankField writes STA");
            CHECK(entries[7].flags & PLAT_ACPI_STA_WRITTEN, "L Field Connect buffer writes STA");
            CHECK(entries[8].flags & PLAT_ACPI_STA_WRITTEN, "L CreateField writes STA");
            CHECK(entries[9].flags & PLAT_ACPI_STA_WRITTEN, "L DataRegion writes STA");
            break;
        case 6:
            CHECK(total == 3 && !complete, "L helper cuts make the collection incomplete");
            CHECK(!(entries[0].flags & (0x0fUL | 0x2f00UL)) &&
                  !entries[0].hid[0] && !entries[0].sta, "L cut Scope suppresses HID and STA");
            CHECK((entries[1].flags & PLAT_ACPI_CONTROLLER_AMBIGUOUS) &&
                  !entries[1].controller_path[0] && !entries[1].sta,
                  "L cut Method suppresses Return and value evidence");
            CHECK((entries[2].flags & PLAT_ACPI_CONTROLLER_AMBIGUOUS) &&
                  !entries[2].controller_path[0], "L controller lookup respects the cut");
            break;
        }
    }
    CHECK(total == 11 && !complete, "L expression and writer alias cuts make collection incomplete");
    CHECK((entries[0].flags & PLAT_ACPI_STA_WRITTEN) && !entries[0].sta,
          "L Match preserves the following STA writer");
    CHECK(!entries[1].sta && !entries[1].hid[0] && !entries[1].cid_count &&
          !strcmp(entries[1].controller_path, "I2C0") &&
          (entries[1].flags & PLAT_ACPI_CONTROLLER_AMBIGUOUS),
          "L deep predicate cuts values and preserves the following inline route");
    CHECK((entries[2].flags & PLAT_ACPI_STA_WRITTEN) && !entries[2].sta,
          "L five writer aliases resolve to STA");
    CHECK(!entries[3].sta && !entries[3].hid[0], "L cyclic writer aliases cut values");
    CHECK(!strcmp(entries[4].path, "N004") && entries[4].kind == PLAT_ACPI_NODE_KEYBOARD &&
          !strcmp(entries[4].hid, "PNP0303"),
          "L Buffer bytes do not bound Kind");
    CHECK(!strcmp(entries[5].path, "N005.CHLD"), "L a child ID does not classify its parent");
    CHECK(!entries[6].sta && !entries[6].hid[0], "L unknown opcode cuts value evidence");
    CHECK(!strcmp(entries[7].controller_path, "I2C0") &&
          !(entries[7].flags & PLAT_ACPI_CONTROLLER_AMBIGUOUS),
          "L Breakpoint and Match preserve the following inline route");
    CHECK(!strcmp(entries[8].path, "N008") && entries[8].kind == PLAT_ACPI_NODE_KEYBOARD,
          "L Scope Buffer bytes do not bound Kind");
    CHECK(!strcmp(entries[9].path, "N009") && !strcmp(entries[9].hid, "PNP0303"),
          "L legacy HID choice stops at the embedded byte pair");
    CHECK(!entries[10].sta && !entries[10].flags, "L writer Alias limit cuts value evidence");

    if (total == 11) {
        static const unsigned cut_rows[] = {1, 3, 6, 10};
        u32 offsets[ARRAY_SIZE(cut_rows)], length = acpi_aml_len[0];
        int pkg_width;
        const u8 *end;
        for (i = 0; i < ARRAY_SIZE(cut_rows); i++)
            offsets[i] = entries[cut_rows[i]].node_offset;
        for (i = 0; i < ARRAY_SIZE(cut_rows); i++) {
            acpi_aml_tab[0] = aml + offsets[i];
            end = acpi_aml_pkg_end(acpi_aml_tab[0] + 2, aml + length, &pkg_width);
            if (!end) {
                CHECK(0, "L isolated expression or alias cut fixture %u", i);
                continue;
            }
            acpi_aml_len[0] = (u32)(end - acpi_aml_tab[0]);
            acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
            CHECK(total == 1 && !complete, "L isolated expression or alias cut %u", i);
        }
        acpi_aml_tab[0] = aml;
    }
    f = fopen("ident-field-cut.bin", "rb");
    CHECK(f != NULL, "L Field Connect cut fixture");
    if (!f) return;
    acpi_aml_len[0] = fread(aml, 1, sizeof(aml), f);
    fclose(f);
    acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
    CHECK(total == 1 && !complete && !strcmp(entries[0].path, "KEY0"),
          "L Field Connect expression cut outside an input node");

    f = fopen("ident-external.bin", "rb");
    CHECK(f != NULL, "L External Device fixture");
    if (!f) return;
    acpi_aml_len[0] = fread(aml, 1, sizeof(aml), f);
    fclose(f);
    acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
    CHECK(total == 1 && complete && !strcmp(entries[0].controller_path, "_SB_.I2C1") &&
          !(entries[0].flags & PLAT_ACPI_CONTROLLER_AMBIGUOUS),
          "L External of a Device does not cut its Scope");

    f = fopen("ident-scope-external.bin", "rb");
    CHECK(f != NULL, "L relative Scope and External fixture");
    if (!f) return;
    acpi_aml_len[0] = fread(aml, 1, sizeof(aml), f);
    fclose(f);
    acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
    CHECK(total == 1 && complete && !strcmp(entries[0].path, "ROOT.TARG") &&
          !strcmp(entries[0].hid, "PNP0303") &&
          (entries[0].flags & PLAT_ACPI_STA_WRITTEN), "L forward Scope and External lookup");

    f = fopen("ident-index-full.bin", "rb");
    CHECK(f != NULL, "L index capacity fixture");
    if (!f) return;
    acpi_aml_len[0] = fread(aml, 1, sizeof(aml), f);
    fclose(f);
    acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
    /* Lookups in a full index probe long chains and may also reach the
       work bound; either way the values stay unproven. */
    CHECK(total <= 1 && !complete && scan_stats.full && scan_stats.used == 16384 &&
          !entries[0].sta && !(entries[0].flags & PLAT_ACPI_STA_LITERAL),
          "L index full cuts unproven values");

    f = fopen("ident-work-bound.bin", "rb");
    CHECK(f != NULL, "L work bound fixture");
    if (!f) return;
    acpi_aml_len[0] = fread(aml, 1, sizeof(aml), f);
    fclose(f);
    acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
    CHECK(!complete && scan_stats.exhausted && !scan_stats.full &&
          !entries[0].sta, "L term budget cuts unproven values");

    f = fopen("ident-many.bin", "rb");
    CHECK(f != NULL, "L saturation fixture file");
    if (!f) return;
    acpi_aml_len[0] = fread(aml, 1, sizeof(aml), f);
    fclose(f);
    {
        u32 full = acpi_aml_len[0], one = full / 65537;
        acpi_aml_len[0] = 32 * one;
        acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
        CHECK(total == 32 && complete && entries[31].kind == PLAT_ACPI_NODE_KEYBOARD,
              "L exact input-node limit is complete");
        acpi_aml_len[0] = 33 * one;
        acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
        CHECK(total == 33 && !complete, "L one more node makes the list incomplete");
        acpi_aml_len[0] = full;
    }
    acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
    CHECK(total == 0xffff && !complete, "L Total saturates beyond 32 retained nodes");
#else
    CHECK(0, "L first-scan identity collector is unavailable");
#endif
}

#if PLAT_ACPI_IDENT_ENABLED
static u8 timing_aml[AML_TABLE_MAX][300000];

/* Load length-prefixed tables, or one raw table, of at least 256 KB. */
static int load_timing(const char *path, int framed)
{
    FILE *f = fopen(path, "rb");
    u32 bytes = 0, len;
    unsigned n = 0;
    u8 length[4];
    if (!f) return 0;
    while (n < AML_TABLE_MAX) {
        if (!framed) len = fread(timing_aml[n], 1, sizeof(timing_aml[n]), f);
        else {
            if (fread(length, 1, sizeof(length), f) != sizeof(length)) break;
            len = length[0] | ((u32)length[1] << 8) |
                ((u32)length[2] << 16) | ((u32)length[3] << 24);
            if (!len || len > sizeof(timing_aml[n]) || fread(timing_aml[n], 1, len, f) != len) {
                fclose(f);
                return 0;
            }
        }
        if (!len) break;
        acpi_aml_tab[n] = timing_aml[n];
        acpi_aml_len[n++] = len;
        bytes += len;
        if (!framed) break;
    }
    fclose(f);
    acpi_naml = n;
    root_xsdt = 0;
    return n && bytes >= 262144UL ? (int)bytes : 0;
}

/* Time collection on a realistic set against legacy discovery on the same
   tables, and on a crafted table that must end at the work bound. Both
   must finish within three times the legacy cost of the realistic set, plus
   1 ms of clock granularity. */
/* Twice the counts measured for the generated sets. */
#define TERMS_REALISTIC 293656UL
#define LOOKUPS_REALISTIC 58932UL
#define TERMS_ALIAS_STORES 299308UL
#define LOOKUPS_ALIAS_STORES 62002UL

static double timing_ceiling;
static u32 timing_units, timing_bytes;

/* expect: 1 Complete with every node, 0 ended at the work bound, -1 only
   bounded in time. Term visits and index lookups of a realistic set are
   machine independent; limit them where given. */
static void time_identity(const char *label, const char *path, int framed, int expect,
                          unsigned nodes, unsigned checked, u32 max_terms, u32 max_lookups)
{
    static struct acpi_ident_entry entries[40];
    static struct acpi_hidi2c legacy[8];
    u32 rates[8][4], used, terms;
    int bytes = load_timing(path, framed);
    unsigned i;
    u16 total;
    u8 complete;
    clock_t start;
    double old_time = 0, new_time;

    CHECK(bytes != 0, "L timing tables %s of at least 256 KB", path);
    if (!bytes) return;
    if (!timing_ceiling) {
        start = clock();
        for (i = 0; i < 20; i++)
            acpi_hid_i2c_discover(legacy, ARRAY_SIZE(legacy), rates);
        old_time = (double)(clock() - start) / CLOCKS_PER_SEC / 20;
        timing_ceiling = old_time * 3 + 0.001;
    }
    start = clock();
    for (i = 0; i < 20; i++)
        acpi_ident_collect(entries, &total, &complete, NULL, 0, scan_scratch);
    new_time = (double)(clock() - start) / CLOCKS_PER_SEC / 20;
    used = 4UL * bytes + 65536UL - scan_stats.remaining;
    terms = used - scan_stats.lookups;
    timing_units = used;
    timing_bytes = (u32)bytes;
    printf("%s AML %d bytes in %d tables: legacy %.6fs, identity %.6fs, ceiling %.6fs, "
           "Complete %u, nodes %u, index used %u, work %lu/%lu (terms %lu, lookups %lu), "
           "full %d, exhausted %d, aliases %d, cuts %d/%d\n",
           label, bytes, acpi_naml, old_time, new_time, timing_ceiling, complete, total,
           scan_stats.used, (unsigned long)used, (unsigned long)(4UL * bytes + 65536UL),
           (unsigned long)terms, (unsigned long)scan_stats.lookups,
           scan_stats.full, scan_stats.exhausted,
           scan_stats.aliases, scan_stats.decl_cut, scan_stats.scope_cut);
    if (expect > 0)
        CHECK(complete && !scan_stats.full && !scan_stats.exhausted && (!nodes || total == nodes),
              "L timing completeness for %s", label);
    else if (!expect)
        CHECK(!complete && scan_stats.exhausted && !scan_stats.full,
              "L timing work bound for %s", label);
    CHECK(new_time <= timing_ceiling, "L timing ceiling for %s", label);
    if (max_terms)
        CHECK(terms <= max_terms && scan_stats.lookups <= max_lookups,
              "L term visits and index lookups for %s", label);
    for (i = 0; i < checked && i < total; i++) {
        CHECK(entries[i].kind == PLAT_ACPI_NODE_HIDI2C &&
              (entries[i].flags & PLAT_ACPI_CONTROLLER) &&
              !(entries[i].flags & PLAT_ACPI_CONTROLLER_AMBIGUOUS) &&
              !strcmp(entries[i].controller_path + strlen(entries[i].controller_path) - 4, "I2C0"),
              "L realistic node %u routes to its controller", i);
        CHECK(!(i & 1) == !(entries[i].flags & PLAT_ACPI_STA_WRITTEN),
              "L realistic node %u STA written only through its Alias", i);
    }
}

static void check_identity_timing(const char *outside)
{
    timing_ceiling = 0;
    time_identity("Realistic", "ident-realistic.bin", 1, 1, 12, 12, TERMS_REALISTIC, LOOKUPS_REALISTIC);
    time_identity("Realistic with Alias and named Stores", "ident-alias-stores.bin", 1, 1, 20, 12,
                  TERMS_ALIAS_STORES, LOOKUPS_ALIAS_STORES);
    if (outside) time_identity("Outside DSDT replay", outside, 1, 1, 0, 0, 0, 0);
    /* Keep the headroom against the 4x work bound visible. */
    time_identity("Dense depth 11", "ident-dense.bin", 1, 1, 0, 0, 0, 0);
    CHECK(timing_bytes && timing_units < 3UL * timing_bytes,
          "L dense set uses under 3 work units per AML byte");
    time_identity("Deep references", "ident-deep-refs.bin", 1, 0, 0, 0, 0, 0);
    time_identity("Alias chain", "ident-alias-chain.bin", 1, -1, 0, 0, 0, 0);
    time_identity("Deep Scope/call", "ident-work-bound-large.bin", 0, 0, 0, 0, 0, 0);
}
#endif

int main(int argc, char **argv)
{
    check_identity_vectors();
    check_identity_tables();
#if PLAT_ACPI_IDENT_ENABLED
    check_identity_timing(argc == 2 ? argv[1] : NULL);
#else
    (void)argc;
    (void)argv;
#endif
    CHECK(!scan_allocations, "L first-scan walks make no temporary allocations");
    printf("acpi identity: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
