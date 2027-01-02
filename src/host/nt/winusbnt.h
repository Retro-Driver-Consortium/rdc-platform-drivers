/*
 * winusbnt.h - declarations shared by the platform drivers and the host.
 *
 * Reduced from WINUSB 1.4: the USB host controller, device, pipe, transfer,
 * hub and class driver types and the USB protocol constants and core API are
 * gone; what remains is the shared utilities, the error values, and the
 * entries the I2C HID module and the PCI relocation provide.
 */

#ifndef WINUSB_H
#define WINUSB_H

#include "usbos.h"

#include "winusbver.h"


/* ------------------------------------------------------------------ */
/* Utilities (platutil.c)                                               */
/* ------------------------------------------------------------------ */

void    UsbMemCpy(void *Dst, const void *Src, ULONG Len);
void    UsbMemSet(void *Dst, int Val, ULONG Len);
int     UsbMemCmp(const void *A, const void *B, ULONG Len);
int     UsbVFormat(char *Buf, int Size, const char *Fmt, va_list Ap);
int     UsbFormat(char *Buf, int Size, const char *Fmt, ...);
void    UsbLog(ULONG Level, const char *Fmt, ...);

#define LOG_ERR     1
#define LOG_INFO    2
#define LOG_DBG     3
#define LOG_TRACE   4

#define GET16(p)    ((USHORT)(((const UCHAR *)(p))[0] | (((const UCHAR *)(p))[1] << 8)))
#define GET32(p)    ((ULONG)GET16(p) | ((ULONG)GET16((const UCHAR *)(p) + 2) << 16))
#define GETBE16(p)  ((USHORT)((((const UCHAR *)(p))[0] << 8) | ((const UCHAR *)(p))[1]))
#define GETBE32(p)  (((ULONG)GETBE16(p) << 16) | GETBE16((const UCHAR *)(p) + 2))
void    PUT16(void *P, USHORT V);
void    PUT32(void *P, ULONG V);

/* Transfer status */
#define USB_OK              0
#define USB_ERR_STALL       (-1)
#define USB_ERR_IO          (-2)
#define USB_ERR_TIMEOUT     (-3)
#define USB_ERR_ABORTED     (-4)
#define USB_ERR_NODEV       (-5)
#define USB_ERR_NOMEM       (-6)
#define USB_ERR_PARAM       (-7)
#define USB_ERR_BABBLE      (-8)
#define USB_ERR_BUSY        (-9)

/* i2chid.c: HID over I2C (DesignWare I2C controllers) */
void    I2cHidInit(void);
void    I2cHidService(void);
void    I2cHidShutdown(void);
void    I2cPciProbe(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Id, ULONG Class);
int     I2cHidDescribe(int Index, char *Buf, int Size);
BOOLEAN I2cHidInfo(int Index, UCHAR *Kind, char *Name, int NameSize, char *Detail, int DetailSize);
extern int I2cHidCount;
extern ULONG UsbPollWantMs;

/* 64-bit BARs above 4 GB moved below (platutil.c, pcireloc.c) */
ULONG   UsbPciRelocateBar(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off);
void    UsbPciRelocateAll(void);
ULONG   UsbPciHoleBottom(void);            /* where RAM below 4 GB ends, NT 3.1-4.0 */

#endif
