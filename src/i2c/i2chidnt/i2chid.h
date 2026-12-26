/*
 * i2chid.h - HID client lifecycle.
 */
#ifndef I2CHID_H
#define I2CHID_H

#include "usbos.h"
#include "i2cbus.h"

#ifdef PLAT_HIDI_WDM
int I2cHidConnect(const I2C_BUS *Interface, int Controller, int Candidate, void *Context);
void I2cHidCapabilities(void *Context, BOOLEAN *Keyboard, BOOLEAN *Mouse);
void I2cHidDeviceSleep(void *Context);
void I2cHidDeviceWake(void *Context);
void I2cHidDisconnect(void *Context, BOOLEAN PowerDown);
void WdmHidKeyboard(void *Context, const USB_KEY_EVENT *Events, ULONG Count);
void WdmHidMouse(void *Context, const USB_MOUSE_EVENT *Event);
#endif

int I2cHidStart(const I2C_BUS *Bus);
void I2cHidService(void);
void I2cHidStop(void);
void I2cHidClientSuspend(void);
void I2cHidClientResume(void);
int I2cHidDescribeDevice(int Index, char *Buf, int Size);
BOOLEAN I2cHidDeviceInfo(int Index, UCHAR *Kind, char *Name, int NameSize,
                         char *Detail, int DetailSize);
#endif
