/* First-scan identity adapter for legacy NT. */
#ifndef ACPI_NT_IDENT_H
#define ACPI_NT_IDENT_H

#include "acpi_ident_types.h"

/* Index of this table mapping in the adapter AML list, or ACPI_IDENT_NONE. */
PLAT_EXTERN_C unsigned AcpiNtIdentTableIndex(const unsigned char *table);

/* Call once in the serialized first scan at PASSIVE_LEVEL, after AcpiInit
   and before unmapping the firmware. Entries is a caller-owned nonpaged
   array of 40 entries. Scratch is caller-owned, pool-aligned paged storage
   of ACPI_IDENT_SCRATCH_BYTES bytes, or NULL to leave the list incomplete.
   The caller can free scratch immediately on return. Any candidate keys
   use the same AML list order and offsets from the start of the AML body. */
PLAT_EXTERN_C void AcpiNtIdentCollect(struct acpi_ident_entry *entries, plat_u16 *total,
                        plat_u8 *complete, const struct acpi_ident_node *candidates,
                        unsigned count, void *scratch);

/* Only call for a node whose evaluation was attempted or blocked.
   Integer is true only for a successful Integer result. */
PLAT_EXTERN_C void AcpiNtIdentOverlaySta(struct acpi_ident_entry *entries, unsigned table,
                           plat_u32 offset, int integer, plat_u32 low, plat_u32 high);

#endif
