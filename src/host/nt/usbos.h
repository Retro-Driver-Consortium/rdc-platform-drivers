/*
 * usbos.h - operating system abstraction used by the portable drivers.
 *
 * The modules talk to the outside world only through the functions below.
 * ntos.c implements them for Windows NT 3.1 - 4.0.
 *
 * Reduced from WINUSB 1.4: the binary store (Thunderbolt device keys),
 * entropy and firmware file services and the OS_EVENT transfer abstraction
 * (OsEventWait polls the USB controllers, which are not here) are gone.
 */

#ifndef USBOS_H
#define USBOS_H

#include <stdarg.h>

#ifdef USB_HARNESS

typedef unsigned char   UCHAR;
typedef unsigned short  USHORT;
typedef unsigned long   ULONG;
#ifdef _MSC_VER
typedef unsigned __int64 ULONGLONG;      /* MSVC 6.0 has no long long */
#else
typedef unsigned long long ULONGLONG;
#endif
typedef char            CHAR;
typedef short           SHORT;
typedef long            LONG;
typedef unsigned char   BOOLEAN;
typedef void           *PVOID;
typedef ULONG           OS_IRQL;
typedef ULONG           USB_UPTR;       /* integer as wide as a pointer */

#ifndef TRUE
#define TRUE  1
#define FALSE 0
#endif
#ifndef NULL
#define NULL  ((void *)0)
#endif

#else

#include <ntddk.h>

typedef KIRQL OS_IRQL;
typedef ULONG_PTR USB_UPTR;             /* integer as wide as a pointer */

#endif

/* Memory */
void   *OsAlloc(ULONG Size);                 /* zeroed, non paged */
void    OsFree(void *Ptr);

/* Time */
void    OsStallUs(ULONG Us);
ULONG   OsTimeMs(void);
ULONGLONG OsTimeUs(void);                   /* performance counter, 64 bits */
BOOLEAN OsTimeUsFine(void);                 /* counter resolves 10 us or better */
ULONG   OsEnterHigh(void);                  /* HIGH_LEVEL, interrupts off */
void    OsLeaveHigh(ULONG Saved);
void    OsSleepMs(ULONG Ms);                 /* worker context only */

/* PCI configuration space; Size is 1, 2 or 4 */
ULONG   OsPciRead(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off, int Size);
void    OsPciWrite(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off, ULONG Val, int Size);

/* Register access */
void   *OsMapMmio(UCHAR Bus, ULONG Phys, ULONG Len);
void    OsUnmapMmio(void *Va, ULONG Len);
UCHAR   OsIn8(ULONG Port);
USHORT  OsIn16(ULONG Port);
ULONG   OsIn32(ULONG Port);
void    OsOut8(ULONG Port, UCHAR Val);
void    OsOut16(ULONG Port, USHORT Val);
void    OsOut32(ULONG Port, ULONG Val);

#ifdef USB_HARNESS
#define MmioRd8(a)      (*(volatile UCHAR  *)(a))
#define MmioRd16(a)     (*(volatile USHORT *)(a))
#define MmioRd32(a)     (*(volatile ULONG  *)(a))
#define MmioWr8(a, v)   (*(volatile UCHAR  *)(a) = (UCHAR)(v))
#define MmioWr16(a, v)  (*(volatile USHORT *)(a) = (USHORT)(v))
#define MmioWr32(a, v)  (*(volatile ULONG  *)(a) = (ULONG)(v))
#else
UCHAR   OsMmioRd8(const volatile void *Addr);
USHORT  OsMmioRd16(const volatile void *Addr);
ULONG   OsMmioRd32(const volatile void *Addr);
void    OsMmioWr8(volatile void *Addr, UCHAR Val);
void    OsMmioWr16(volatile void *Addr, USHORT Val);
void    OsMmioWr32(volatile void *Addr, ULONG Val);

#define MmioRd8(a)      OsMmioRd8(a)
#define MmioRd16(a)     OsMmioRd16(a)
#define MmioRd32(a)     OsMmioRd32(a)
#define MmioWr8(a, v)   OsMmioWr8((a), (UCHAR)(v))
#define MmioWr16(a, v)  OsMmioWr16((a), (USHORT)(v))
#define MmioWr32(a, v)  OsMmioWr32((a), (ULONG)(v))
#endif

/* Global lock protecting the driver's shared state */
OS_IRQL OsLock(void);
void    OsUnlock(OS_IRQL Irql);

/* No thread switches until OsLower (short timed register sequences) */
OS_IRQL OsRaise(void);
void    OsLower(OS_IRQL Irql);

/* Wakes the worker (hub change, pending requests) */
void    OsWakeWorker(void);
BOOLEAN OsInWorker(void);                   /* running in the worker (or a single threaded host) */

/* Diagnostics */
void    OsLogStr(const char *Str);
ULONG   OsLogRead(char *Out, ULONG Max);       /* NT: the latest log text */
extern  ULONG UsbDebugLevel;

/* Registry style configuration, returns Default when not present */
ULONG   OsGetConfig(const char *Name, ULONG Default);

#endif
