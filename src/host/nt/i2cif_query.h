/* Internal provider dispatch for the named I2C endpoint. */
#ifndef I2CIF_QUERY_H
#define I2CIF_QUERY_H

#include "i2c/nt/i2cif.h"

#ifndef USB_HARNESS
PLAT_EXTERN_C NTSTATUS PLAT_NT_CALL NtI2cQuery(PIRP Irp, const I2C_BUS *Bus);
#ifndef USB_WDM
PLAT_EXTERN_C NTSTATUS PLAT_NT_CALL NtPlatI2cAcquire(PFILE_OBJECT File, const PLAT_I2C_BUS **Bus);
NTSTATUS NtI2cLogicalControl(PIRP Irp);
void NtI2cLogicalInit(void);
BOOLEAN NtImageStopping(void);
ULONG NtI2cInvalidate(void);
struct acpi_ident_entry;

#define NT_I2C_INVENTORY_MAX 32  /* one issued-ID bit per row in ULONG */

typedef struct {
    PLAT_I2C_CANDIDATE Candidate;
    UCHAR IdentityIndex;
    char ControllerPath[65];   /* the bound controller object, "" unknown */
} NT_I2C_INVENTORY_ROW;

NTSTATUS NtI2cAcpiControl(PIRP Irp);
NTSTATUS NtI2cProviderControl(PIRP Irp);
void NtI2cIdentityPublish(const struct acpi_ident_entry *Entries, USHORT Total, UCHAR Complete);
/* Takes ownership of the nonpaged record array, even if Epoch has retired. */
void NtI2cPublish(ULONG Epoch, NT_I2C_INVENTORY_ROW *Records, ULONG Count, BOOLEAN Complete);
#endif
#endif

#endif
