#ifndef PLAT_I2C_NT_I2CIF_H
#define PLAT_I2C_NT_I2CIF_H

#include "i2cbus.h"
#include "plat_i2c_bus.h"

#pragma pack(push, 8)
#include "../9x/acpi_ident.h"
#define PLAT_I2C_NAME L"\\Device\\PlatI2c"
#define IOCTL_PLAT_I2C_QUERY \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_PLAT_I2C_LOGICAL_ACQUIRE \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define PLAT_I2C_ACQUIRE_VERSION 1
typedef struct _PLAT_I2C_ACQUIRE_REPLY {
    ULONG Size, Version;
    const PLAT_I2C_BUS *Bus;
    void (PLAT_NT_CALL *Drop)(const PLAT_I2C_BUS *);
} PLAT_I2C_ACQUIRE_REPLY;

#define IOCTL_PLAT_I2C_ACPI_IDENTITY \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x810, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_PLAT_I2C_ACPI_NODES \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x811, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define PLAT_I2C_ACPI_VERSION 1
typedef struct _PLAT_I2C_ACPI_REQUEST {
    ULONG Size, Version;
    const PLAT_I2C_BUS *Bus;
    ULONG Key;
} PLAT_I2C_ACPI_REQUEST;
typedef struct _PLAT_I2C_ACPI_REPLY {
    ULONG Size, Version;
    LONG Result;
    ULONG Total, Complete;
    PLAT_ACPI_IDENT Ident;
} PLAT_I2C_ACPI_REPLY;

#ifndef USB_WDM
PLAT_EXTERN_C int PLAT_NT_CALL NtPlatI2cAcpiIdentity(const PLAT_I2C_BUS *, ULONG,
                                                    PLAT_ACPI_IDENT *);
PLAT_EXTERN_C int PLAT_NT_CALL NtPlatI2cAcpiNode(ULONG, PLAT_ACPI_IDENT *,
                                                ULONG *, BOOLEAN *);
PLAT_EXTERN_C BOOLEAN PLAT_NT_CALL NtI2cOpen(I2C_BUS *, PFILE_OBJECT *);
PLAT_EXTERN_C void PLAT_NT_CALL NtI2cClose(const I2C_BUS *, PFILE_OBJECT);
PLAT_EXTERN_C BOOLEAN PLAT_NT_CALL NtPlatI2cOpen(const PLAT_I2C_BUS **);
#endif
#pragma pack(pop)

#endif /* PLAT_I2C_NT_I2CIF_H */
