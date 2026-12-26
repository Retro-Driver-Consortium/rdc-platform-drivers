#ifndef PLAT_I2C_NT_WDMI2C_H
#define PLAT_I2C_NT_WDMI2C_H

#pragma pack(push, 8)
#if !defined(PLAT_I2C_NT_FIXTURE)
#include <wdm.h>
#endif
#pragma pack(pop)

#include "i2cbus.h"
#include "plat_i2c_bus.h"

#pragma pack(push, 8)
#define PLAT_I2C_PNP_VERSION 1
static const GUID PlatI2cInterfaceId =
    {0xade4dd26, 0xbec8, 0x48a5, {0x9e, 0xdc, 0x8c, 0x42, 0x37, 0xbc, 0xf0, 0x31}};

typedef struct _PLAT_I2C_INTERFACE {
    INTERFACE Header;
    int Controller, Candidate;
    I2C_BUS Bus;
} PLAT_I2C_INTERFACE;

#define PLAT_I2C_LOGICAL_PNP_VERSION 1
static const GUID PlatI2cLogicalInterfaceId = {0x343fb2fe, 0x9851, 0x471e,
    {0x90, 0xe8, 0x98, 0x07, 0x8a, 0x0e, 0xf5, 0x58}};
typedef struct _PLAT_I2C_LOGICAL_INTERFACE {
    INTERFACE Header;
    const PLAT_I2C_BUS *Bus;
} PLAT_I2C_LOGICAL_INTERFACE;
#pragma pack(pop)

#endif /* PLAT_I2C_NT_WDMI2C_H */
