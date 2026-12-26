#include "i2c/nt/i2cif.h"

BOOLEAN (__stdcall *const fixture_valid)(const I2C_BUS *, ULONG) = I2cBusValid;
#ifndef USB_WDM
BOOLEAN (__stdcall *const fixture_open)(I2C_BUS *, PFILE_OBJECT *) = NtI2cOpen;
void (__stdcall *const fixture_close)(const I2C_BUS *, PFILE_OBJECT) = NtI2cClose;
BOOLEAN (__stdcall *const fixture_logical_open)(const PLAT_I2C_BUS **) = NtPlatI2cOpen;
int (__stdcall *const fixture_identity)(const PLAT_I2C_BUS *, ULONG,
                                         PLAT_ACPI_IDENT *) = NtPlatI2cAcpiIdentity;
int (__stdcall *const fixture_node)(ULONG, PLAT_ACPI_IDENT *, ULONG *,
                                     BOOLEAN *) = NtPlatI2cAcpiNode;
#endif
