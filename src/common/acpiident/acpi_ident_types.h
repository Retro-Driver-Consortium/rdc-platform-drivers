/* Internal storage and limits shared by both ACPI identity providers. */
#ifndef ACPI_IDENT_TYPES_H
#define ACPI_IDENT_TYPES_H

#include "plat_types.h"

#define AML_TABLE_MAX 24
#define ACPI_IDENT_INDEX_SLOTS 16384
#define ACPI_IDENT_INDEX_BYTES (ACPI_IDENT_INDEX_SLOTS * 8UL)
#define ACPI_IDENT_WORK_BYTES 8192
#define ACPI_IDENT_SCRATCH_BYTES (ACPI_IDENT_INDEX_BYTES + ACPI_IDENT_WORK_BYTES)
#define ACPI_IDENT_NODES 32
#define ACPI_IDENT_CANDIDATES 8
#define ACPI_IDENT_NONE 0xff

struct acpi_ident_entry {
    plat_u32 sta, flags, node_offset, controller_offset;
    plat_u8 node_table, controller_table, kind, cid_count;
    char hid[9], cid[4][9], path[129], controller_path[129];
};

struct acpi_ident_node {
    plat_u32 offset;
    plat_u8 table;
};

#endif
