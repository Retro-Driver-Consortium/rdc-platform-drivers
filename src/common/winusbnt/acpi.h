/* acpi.h - firmware ACPI tables (acpi.c) and a few AML helpers (i2chid.c) */
#ifndef ACPI_H
#define ACPI_H

#define ACPI_SIG(a, b, c, d) ((ULONG)(a) | ((ULONG)(b) << 8) | ((ULONG)(c) << 16) | ((ULONG)(d) << 24))

typedef struct _ACPI_TABLE {
    ULONG        Sig;
    const UCHAR *Va;
    ULONG        Len;
    ULONG        Phys;
} ACPI_TABLE;

int               AcpiInit(void);           /* number of tables found */
const ACPI_TABLE *AcpiTable(int Index);

/* First-scan evidence about tables the reader could not include. */
#define ACPI_TABLE_SEARCH_UNMAPPED  0x01UL
#define ACPI_TABLE_RSDP_UNMAPPED    0x02UL
#define ACPI_TABLE_ROOT_UNREADABLE  0x04UL
#define ACPI_TABLE_ENTRY_UNREADABLE 0x08UL
#define ACPI_TABLE_XSDT_HIGH        0x10UL
#define ACPI_TABLE_FADT_UNREADABLE  0x20UL
#define ACPI_TABLE_AML_UNREADABLE   0x40UL
#define ACPI_TABLE_AML_OMITTED      0x80UL

extern ULONG AcpiTableFlags;
void AcpiIdentityInit(void);
const ACPI_TABLE *AcpiIdentityTable(int Index);
const ACPI_TABLE *AcpiDsdt(void);  /* DSDT reached through the FADT */

#ifdef PLAT_I2C_WDM
void AcpiShutdown(void);
#endif
#endif
