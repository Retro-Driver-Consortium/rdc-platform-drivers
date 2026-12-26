/* Shared physical ACPI table fixtures for the reader and routed callers. */
static u8 table_bios[0x20000], table_ebda[1024], table_rsdp[36], table_root[36 + 28 * 8];
static u8 table_fadt[148], table_dsdt[53], table_early[53], table_last[53], table_ssdt[37], table_other[36];
static u16 ebda_seg;
static int use_tables, missing_pointer, missing_ebda, missing_bios, missing_rsdp;
static int missing_root, missing_header, missing_fadt, missing_dsdt, missing_ssdt;

#define RSDP_PHYS 0xe0000UL
#define ROOT_PHYS 0x100000UL
#define FADT_PHYS 0x101000UL
#define DSDT_PHYS 0x102000UL
#define SSDT_PHYS 0x103000UL
#define OTHER_PHYS 0x104000UL
#define EARLY_PHYS 0x105000UL
#define LAST_PHYS 0x106000UL
#define EBDA_FINAL 0x803f0UL
#define BIOS_FINAL 0xffff0UL

static void *ident_table_mmio(u32 p, u32 l)
{
    if (!use_tables) return NULL;
    if (p == 0x40e && l == 2) return missing_pointer ? NULL : &ebda_seg;
    if (p == 0x80000 && l == sizeof(table_ebda)) return missing_ebda ? NULL : table_ebda;
    if (p == RSDP_PHYS && l == sizeof(table_bios)) return missing_bios ? NULL : table_bios;
    if ((p == RSDP_PHYS || p == EBDA_FINAL || p == BIOS_FINAL) &&
        (l == 20 || l == sizeof(table_rsdp))) return missing_rsdp ? NULL : table_rsdp;
    if (p == ROOT_PHYS && l <= sizeof(table_root)) return missing_root ? NULL : table_root;
    if (p == FADT_PHYS && l <= sizeof(table_fadt)) return missing_fadt && l > 36 ? NULL : table_fadt;
    if (p == DSDT_PHYS && l <= sizeof(table_dsdt)) return missing_dsdt && l > 36 ? NULL : table_dsdt;
    if (p == SSDT_PHYS && l <= sizeof(table_ssdt)) return missing_ssdt && l > 36 ? NULL : table_ssdt;
    if (p == EARLY_PHYS && l <= sizeof(table_early)) return missing_ssdt && l > 36 ? NULL : table_early;
    if (p == LAST_PHYS && l <= sizeof(table_last)) return table_last;
    if (p == OTHER_PHYS && l == sizeof(table_other)) return missing_header ? NULL : table_other;
    return NULL;
}
static void ident_u32(u8 *p, u32 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
    p[2] = (u8)(v >> 16);
    p[3] = (u8)(v >> 24);
}

static void ident_sdt(u8 *bytes, const char *signature, unsigned size)
{
    memcpy(bytes, signature, 4);
    ident_u32(bytes + 4, size);
}

static void ident_sdt_node(u8 *table, const char *signature, const char *name)
{
    static const u8 key[] = {0x5b, 0x82, 0x0f, 'K','E','Y','0',
                            8, '_','H','I','D', 0x0c, 0x41, 0xd0, 3, 3};
    ident_sdt(table, signature, 36 + sizeof(key));
    memcpy(table + 36, key, sizeof(key));
    memcpy(table + 39, name, 4);
}

static void ident_tables(int count, int present)
{
    unsigned i;
    u8 sum = 0;
    use_tables = 1;
    ebda_seg = 0x8000;
    memset(table_bios, 0, sizeof(table_bios));
    memset(table_ebda, 0, sizeof(table_ebda));
    memset(table_rsdp, 0, sizeof(table_rsdp));
    memset(table_rsdp, 0, sizeof(table_rsdp));
    memset(table_root, 0, sizeof(table_root));
    memset(table_fadt, 0, sizeof(table_fadt));
    if (present) {
        memcpy(table_rsdp, "RSD PTR ", 8);
        table_rsdp[15] = 2;
        ident_u32(table_rsdp + 20, sizeof(table_rsdp));
        ident_u32(table_rsdp + 24, ROOT_PHYS);
        for (i = 0; i < 20; i++) sum += table_rsdp[i];
        table_rsdp[8] = (u8)-sum;
        memcpy(table_bios, table_rsdp, sizeof(table_rsdp));
    }
    ident_sdt(table_fadt, "FACP", sizeof(table_fadt));
    ident_u32(table_fadt + 40, DSDT_PHYS);
    ident_sdt_node(table_dsdt, "DSDT", "DSK0");
    ident_sdt_node(table_early, "SSDT", "SSK0");
    ident_sdt_node(table_last, "SSDT", "SSK1");
    ident_sdt(table_ssdt, "SSDT", sizeof(table_ssdt));
    ident_sdt(table_other, "APIC", sizeof(table_other));
    table_ssdt[36] = 0xa3;
    ident_sdt(table_root, "XSDT", 36 + (count + 3) * 8);
    ident_u32(table_root + 36, FADT_PHYS);
    ident_u32(table_root + 44, OTHER_PHYS);
    for (i = 0; i < (unsigned)count; i++)
        ident_u32(table_root + 52 + i * 8, SSDT_PHYS);
    if (count) ident_u32(table_root + 52, EARLY_PHYS);
    if (count >= 23) {
        ident_u32(table_root + 52 + 10 * 8, OTHER_PHYS);
        ident_u32(table_root + 52 + 23 * 8, LAST_PHYS);
        if (count == 24) ident_u32(table_root + 52 + 24 * 8, SSDT_PHYS);
        ident_u32(table_root + 4, 36 + (count + 4) * 8);
        i++;
    }
    ident_u32(table_root + 52 + i * 8, OTHER_PHYS);
}
static const struct {
    int *unmapped;
    int count, table_rsdp, high;
    u8 complete;
    const char *paths[3];
} ident_table_cases[] = {
    {NULL, 23, 1, 0, 1, {"DSK0", "SSK0", "SSK1"}},
    {NULL, 24, 1, 0, 0, {"DSK0", "SSK0", "SSK1"}},
    {&missing_dsdt, 1, 1, 0, 0, {"SSK0"}},
    {&missing_ssdt, 1, 1, 0, 0, {"DSK0"}},
    {&missing_rsdp, 0, 1, 0, 0, {NULL}},
    {&missing_pointer, 0, 0, 0, 0, {NULL}},
    {&missing_ebda, 0, 0, 0, 0, {NULL}},
    {&missing_bios, 0, 0, 0, 0, {NULL}},
    {&missing_root, 0, 1, 0, 0, {NULL}},
    {NULL, 0, 0, 0, 1, {NULL}},
    {&missing_header, 0, 1, 0, 0, {"DSK0"}},
    {NULL, 0, 1, 1, 0, {"DSK0"}},
    {&missing_fadt, 0, 1, 0, 0, {NULL}},
    {NULL, 0, 1, 2, 0, {NULL}},
    {&missing_ssdt, 1, 1, 3, 0, {"DSK0", "SSK1"}},
    {NULL, 0, 1, 4, 0, {NULL}},
    {NULL, 1, 1, 5, 0, {"SSK0"}},
    {NULL, 0, 1, 6, 0, {NULL}}
};
static void ident_table_case_start(unsigned i)
{
    ident_tables(ident_table_cases[i].count, ident_table_cases[i].table_rsdp);
    if (ident_table_cases[i].unmapped) *ident_table_cases[i].unmapped = 1;
    if (ident_table_cases[i].high == 1) ident_u32(table_root + 48, 1);
    if (ident_table_cases[i].high == 3) ident_u32(table_root + 60, LAST_PHYS);
    if (ident_table_cases[i].high == 4) ident_sdt(table_root, "APIC", 36);
    if (ident_table_cases[i].high == 5) memcpy(table_dsdt, "SSDT", 4);
    if (ident_table_cases[i].high == 6) {
        unsigned j;
        u8 sum = 0;
        ident_u32(table_rsdp + 16, ROOT_PHYS);
        ident_u32(table_rsdp + 24, 0);
        table_rsdp[8] = 0;
        for (j = 0; j < 20; j++) sum += table_rsdp[j];
        table_rsdp[8] = (u8)-sum;
        memcpy(table_bios, table_rsdp, sizeof(table_rsdp));
        ident_sdt(table_root, "XSDT", 36);
    }
    if (ident_table_cases[i].high == 2) {
        ident_u32(table_fadt + 40, 0);
        ident_u32(table_fadt + 144, 1);
    }
}
