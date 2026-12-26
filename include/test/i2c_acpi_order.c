#include "plat_types.h"
/* acpi.h's other firmware interfaces still use private scalar names. */
typedef plat_u8 u8;
typedef plat_u16 u16;
typedef plat_u32 u32;
#ifdef I2C_FIRST
#include "i2c/9x/i2cif.h"
#endif
#include "src/common/winusb9x/acpi.h"
#ifdef ACPI_FIRST
#include "i2c/9x/i2cif.h"
#endif
#ifndef I2C_FIRST
#ifndef ACPI_FIRST
#ifdef PLAT_I2C_9X_I2CIF_H
#error acpi.h pulled in the I2C interface
#endif
#endif
#endif
typedef char shape_size[sizeof(struct acpi_hidi2c) == 240 ? 1 : -1];
