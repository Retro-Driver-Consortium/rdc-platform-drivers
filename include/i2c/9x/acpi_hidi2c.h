#ifndef PLAT_I2C_9X_ACPI_HIDI2C_H
#define PLAT_I2C_9X_ACPI_HIDI2C_H

#include "plat_types.h"

#pragma pack(push, 4)
/* HID over I2C devices (PNP0C50 / ACPI0C50) */
struct acpi_hidi2c {
    char seg[5];                    /* the device's name segment */
    char hid[9];                    /* its _HID when it is a Name */
    plat_u16 addr[4];                    /* I2C addresses (alternative resource templates) */
    plat_u32 naddr;
    plat_u32 speed;                      /* Hz */
    char bus[32];                   /* controller of the first I2cSerialBus */
    plat_u16 descreg;                    /* HID descriptor register from _DSM, FFFFh unknown */
    plat_u16 gpin;                       /* GpioInt pin of gctl ("" without one) */
    char gctl[32];
    struct { plat_u16 addr; char path[32]; } resource[4];
    plat_u8 nresource, incomplete;
    plat_u8 gflags;                      /* interrupt flags: bit 0 edge, bits 1-2 polarity (1 low) */
};
#pragma pack(pop)

#endif /* PLAT_I2C_9X_ACPI_HIDI2C_H */
