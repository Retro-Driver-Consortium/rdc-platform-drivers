/* Legacy NT table source for the shared WINUSB 1.4 identity helpers. */
#include "winusbnt.h"
#include "../winusbnt/acpi.h"
#include "nt_ident.h"

typedef plat_u8 u8;
typedef plat_u16 u16;
typedef plat_u32 u32;

#define AML_PATH_SIZE 64
static const u8 *acpi_aml_tab[AML_TABLE_MAX];
static u32 acpi_aml_len[AML_TABLE_MAX];
static int acpi_naml;
static int root_xsdt;

static int AmlMapped(const ACPI_TABLE *table)
{
    return table->Va != NULL && table->Len >= 36;
}

static void AppendAml(const ACPI_TABLE *table)
{
    if (!AmlMapped(table) || acpi_naml == AML_TABLE_MAX) {
        root_xsdt |= 2;
        return;
    }
    acpi_aml_tab[acpi_naml] = table->Va + 36;
    acpi_aml_len[acpi_naml++] = table->Len - 36;
}

static void aml_load(void)
{
    const ACPI_TABLE *table;
    int i;

    acpi_naml = 0;
    root_xsdt = AcpiTableFlags ? 2 : 0;
    table = AcpiDsdt();
    if (table) AppendAml(table);
    for (i = 0; (table = AcpiIdentityTable(i)) != NULL; i++) {
        if (table->Sig == ACPI_SIG('S','S','D','T')) AppendAml(table);
    }
}

unsigned AcpiNtIdentTableIndex(const unsigned char *base)
{
    const ACPI_TABLE *table = AcpiDsdt();
    unsigned index = 0;
    int i;

    if (table && AmlMapped(table)) {
        if (table->Va == base) return index;
        index++;
    }
    for (i = 0; index < AML_TABLE_MAX && (table = AcpiIdentityTable(i)) != NULL; i++) {
        if (table->Sig != ACPI_SIG('S','S','D','T') || !AmlMapped(table)) continue;
        if (table->Va == base) return index;
        index++;
    }
    return ACPI_IDENT_NONE;
}

/* Give the shared helpers internal linkage in this translation unit. */
static const u8 *acpi_aml_pkg_end(const u8 *, const u8 *, int *);
static int acpi_aml_const(const u8 *, const u8 *, u32 *);
static int acpi_segch(u8, int);
static const u8 *acpi_aml_path(const u8 *, const u8 *, const char *, char *);
static const u8 *acpi_aml_arg(const u8 *, const u8 *, const char *, int);
static void acpi_ident_collect(struct acpi_ident_entry *, u16 *, u8 *,
                               const struct acpi_ident_node *, unsigned, void *);

#include "acpi_pkglen.inc"
#include "acpi_name_id.inc"
#include "acpi_aml_const.inc"
#include "acpi_aml_arg.inc"
#include "acpi_single_return.inc"
#include "acpi_pnp0c50.inc"
#include "acpi_ident.inc"

void AcpiNtIdentCollect(struct acpi_ident_entry *entries, u16 *total,
                        u8 *complete, const struct acpi_ident_node *candidates,
                        unsigned count, void *scratch)
{
    ASSERT(KeGetCurrentIrql() == PASSIVE_LEVEL);
    if (count > ACPI_IDENT_CANDIDATES) count = ACPI_IDENT_CANDIDATES;
    acpi_ident_collect(entries, total, complete, candidates, count, scratch);
}

void AcpiNtIdentOverlaySta(struct acpi_ident_entry *entries, unsigned table,
                           u32 offset, int integer, u32 low, u32 high)
{
    unsigned i;

    for (i = 0; i < ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES; i++) {
        struct acpi_ident_entry *entry = &entries[i];
        if (!entry->kind || entry->node_table != table || entry->node_offset != offset)
            continue;
        entry->flags &= ~(PLAT_ACPI_STA_LITERAL | PLAT_ACPI_STA_RETURN |
                          PLAT_ACPI_STA_METHOD | PLAT_ACPI_STA_WRITTEN |
                          PLAT_ACPI_STA_DEFAULT | PLAT_ACPI_STA_EVALUATED);
        if (integer && !high) {
            entry->sta = low;
            entry->flags |= PLAT_ACPI_STA_EVALUATED;
        } else {
            entry->sta = 0;
            entry->flags |= PLAT_ACPI_STA_METHOD;
        }
    }
}
