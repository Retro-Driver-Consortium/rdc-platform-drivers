/*
 * i2cctrl.h - provider lifecycle, also used by the combined image.
 */
#ifndef I2CCTRL_H
#define I2CCTRL_H

#include "usbos.h"
#include "i2cbus.h"

extern const I2C_BUS I2cControllerBus;
BOOLEAN I2cPciMatch(ULONG Id, ULONG Class);
void I2cPciInventoryBegin(void);
void I2cPciRemember(UCHAR Bus, UCHAR Dev, UCHAR Fn);
void I2cControllerSetMode(ULONG Value);
void I2cControllerInit(void);
void I2cControllerService(void);
void I2cControllerSuspend(void);
void I2cControllerResume(void);
void I2cControllerShutdown(void);
int I2cControllerCount(void);
int I2cControllerDescribe(int Index, char *Buf, int Size);
BOOLEAN I2cControllerInfo(int Index, UCHAR *Kind, char *Name, int NameSize,
                          char *Detail, int DetailSize);
#ifdef PLAT_I2C_WDM
void I2cControllerSetAcpiPresent(BOOLEAN Present);
int I2cControllerAssign(ULONGLONG RawBase, UCHAR *Registers, ULONG Length,
                        ULONG PciKey, USHORT Device, UCHAR Kind, ULONG Clock);
#ifdef PLAT_THC
int I2cControllerAssignThc(ULONGLONG RawBase, UCHAR *Registers, ULONG Length,
                           ULONG PciKey, USHORT Device, void *Pdo);
void I2cControllerGone(int Controller);     /* surprise removal, without a lock */
#endif
BOOLEAN I2cControllerChild(int Controller, int Candidate, UCHAR *Address);
#ifdef PLAT_NT_ACPI_IDENTITY
#include "i2c/9x/acpi_ident.h"
/* Identity of the node behind a candidate, as record 0009 section 2.8. */
int I2cControllerIdentity(int Controller, int Candidate, PLAT_ACPI_IDENT *Ident);
#endif
BOOLEAN I2cControllerProtocolChild(int Controller, int Index, UCHAR *Address, UCHAR *Family);
void I2cControllerDeviceOff(int Controller, BOOLEAN PowerDown);
void I2cControllerDeviceOn(int Controller);
#endif
#endif
