/*
 * ntdrv.h - Windows NT 3.1 - 4.0 side of the driver.
 *
 * Reduced from WINUSB 1.4: the controller interrupt declarations (ntirq.c),
 * the audio and client declarations (ntaudio.c) and the winusbioc.h include
 * are gone.  This NT 4.0 DDK has no kbdmou.h, so the two items the input
 * ports use from it (CONNECT_DATA and the internal connect / enable / disable
 * IOCTLs) are declared here, written from the documented interface.
 */

#ifndef NTDRV_H
#define NTDRV_H

#include "usbinput.h"
#include <ntddkbd.h>
#include <ntddmou.h>

/* the kbdmou.h items the input ports use (this DDK carries no kbdmou.h) */
typedef struct _CONNECT_DATA {
    PDEVICE_OBJECT ClassDeviceObject;
    PVOID ClassService;
} CONNECT_DATA, *PCONNECT_DATA;

#define IOCTL_INTERNAL_KEYBOARD_CONNECT    CTL_CODE(FILE_DEVICE_KEYBOARD, 0x0080, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_INTERNAL_KEYBOARD_DISCONNECT CTL_CODE(FILE_DEVICE_KEYBOARD, 0x0100, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_INTERNAL_KEYBOARD_ENABLE     CTL_CODE(FILE_DEVICE_KEYBOARD, 0x0200, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_INTERNAL_KEYBOARD_DISABLE    CTL_CODE(FILE_DEVICE_KEYBOARD, 0x0400, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_INTERNAL_MOUSE_CONNECT       CTL_CODE(FILE_DEVICE_MOUSE, 0x0080, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_INTERNAL_MOUSE_DISCONNECT    CTL_CODE(FILE_DEVICE_MOUSE, 0x0100, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_INTERNAL_MOUSE_ENABLE        CTL_CODE(FILE_DEVICE_MOUSE, 0x0200, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_INTERNAL_MOUSE_DISABLE       CTL_CODE(FILE_DEVICE_MOUSE, 0x0400, METHOD_NEITHER, FILE_ANY_ACCESS)

#ifndef USB_WDM
/*
 * One binary for NT 3.1 to 4.0: only kernel and HAL entry points that every
 * one of these versions exports. The DDK headers route several calls to the
 * fastcall variants that appeared in NT 3.5 and 3.51.
 */
#undef KeAcquireSpinLock
#undef KeReleaseSpinLock
#undef KeRaiseIrql
#undef KeLowerIrql
#undef IoCompleteRequest
#undef KeQueryTickCount
#undef KeClearEvent
#undef RtlMoveMemory
#undef RtlCopyMemory
#undef RtlZeroMemory
#undef InterlockedIncrement
#undef InterlockedDecrement
#undef InterlockedExchange
#undef ObDereferenceObject

__declspec(dllimport) VOID NTAPI KeAcquireSpinLock(PKSPIN_LOCK SpinLock, PKIRQL OldIrql);
__declspec(dllimport) VOID NTAPI KeReleaseSpinLock(PKSPIN_LOCK SpinLock, KIRQL NewIrql);
__declspec(dllimport) VOID NTAPI KeRaiseIrql(KIRQL NewIrql, PKIRQL OldIrql);
__declspec(dllimport) VOID NTAPI KeLowerIrql(KIRQL NewIrql);
__declspec(dllimport) VOID NTAPI IoCompleteRequest(PIRP Irp, CCHAR PriorityBoost);
__declspec(dllimport) VOID NTAPI KeQueryTickCount(PLARGE_INTEGER TickCount);
__declspec(dllimport) LONG NTAPI ObDereferenceObject(PVOID Object);     /* NT 3.1 has no ObfDereferenceObject */

LONG    NtAtomicAdd(LONG volatile *Value, LONG Delta);
LONG    NtAtomicSwap(LONG volatile *Value, LONG New);

#define KeClearEvent(e)             KeResetEvent(e)
#define RtlMoveMemory(d, s, n)      UsbMemCpy((d), (s), (ULONG)(n))
#define RtlCopyMemory(d, s, n)      UsbMemCpy((d), (s), (ULONG)(n))
#define RtlZeroMemory(d, n)         UsbMemSet((d), 0, (ULONG)(n))
#define InterlockedIncrement(p)     NtAtomicAdd((LONG volatile *)(p), 1)
#define InterlockedDecrement(p)     NtAtomicAdd((LONG volatile *)(p), -1)
#define InterlockedExchange(p, v)   NtAtomicSwap((LONG volatile *)(p), (LONG)(v))
#else
LONG    NtAtomicAdd(LONG volatile *Value, LONG Delta);
LONG    NtAtomicSwap(LONG volatile *Value, LONG New);
#endif

/* values missing from older DDK headers */
#ifndef MOUSE_WHEEL
#define MOUSE_WHEEL                     0x0400
#endif
#ifndef WHEELMOUSE_I8042_HARDWARE
#define WHEELMOUSE_I8042_HARDWARE       0x0020
#endif
#ifndef FILE_DEVICE_8042_PORT
#define FILE_DEVICE_8042_PORT           0x00000027
#endif

#define EXT_KBD         2
#define EXT_MOUSE       3

typedef VOID (NTAPI *NT_CLASS_SERVICE)(PVOID ClassDeviceObject, PVOID Start, PVOID End, PVOID Consumed);

typedef struct _NT_PORT_STATE {
    PDEVICE_OBJECT Device;
    PDEVICE_OBJECT ClassDevice;
    NT_CLASS_SERVICE Service;
    LONG Enabled;
    ULONG Number;
    PDEVICE_OBJECT Owner;
#ifdef USB_WDM
    KSPIN_LOCK Lock;
    KEYBOARD_TYPEMATIC_PARAMETERS Typematic;
    KEYBOARD_INDICATOR_PARAMETERS Indicators;
    LONG RemX, RemY;
#endif
} NT_PORT_STATE;

typedef struct _NT_EXT {
    ULONG           Kind;
    ULONG           Number;
    PDEVICE_OBJECT  Self;
#ifdef USB_WDM
    NT_PORT_STATE *InputPort;
#endif
} NT_EXT;

/* ntos.c */
void    NtOsInit(PUNICODE_STRING RegistryPath, const WCHAR *ServiceName);
void    NtKernelInit(PDRIVER_OBJECT Drv);
PVOID   NtKernelExport(const char *Name);
PDRIVER_OBJECT NtRefDriver(const WCHAR *Name, BOOLEAN *Absent);   /* \Driver\name, referenced (NT 4.0 and later) */
PVOID   NtHalExport(const char *Name);
void    NtClockCheck(void);
BOOLEAN NtServiceAbsentOrDisabled(const WCHAR *Path);
BOOLEAN NtI8042prtDisabled(void);
BOOLEAN NtI8042prtActive(void);
BOOLEAN NtQueryDword(const WCHAR *Path, const WCHAR *Name, ULONG *Out);
extern  UNICODE_STRING NtRegistryPath;
extern  KEVENT NtWorkerEvent;
extern  PKTHREAD NtWorkerThread;

/* ntinput.c: implemented in rdc-winhid, declared here for the builds that stage this header */
NTSTATUS NtInputCreate(PDRIVER_OBJECT Drv);
NTSTATUS NtInputCreatePorts(PDRIVER_OBJECT Drv, BOOLEAN Keyboard);
BOOLEAN NtInputPointerReady(void);
void    NtInputService(void);           /* worker: USB keys for another keyboard's class driver */

#ifdef USB_WDM
void NtInputInitPort(PDEVICE_OBJECT Dev, NT_PORT_STATE *Port);
void NtInputDisconnect(ULONG Kind, PDEVICE_OBJECT Dev);
void NtInputEnable(ULONG Kind, BOOLEAN Enable, PDEVICE_OBJECT Dev);
void NtInputPortKbd(PDEVICE_OBJECT Dev, const USB_KEY_EVENT *Events, ULONG Count);
void NtInputPortMouse(PDEVICE_OBJECT Dev, const USB_MOUSE_EVENT *Event);
#endif

/* platscan.c */
void    PlatScan(PDRIVER_OBJECT Drv, BOOLEAN Combined);

/* ntps2.c - PS/2 keyboard and mouse: implemented in rdc-winhid */
void    NtPs2Init(void);
BOOLEAN NtPs2Wanted(void);
void    NtPs2Poll(void);
void    NtPs2Service(void);
void    NtPs2SetLeds(ULONG NtIndicators);
void    NtPs2SetTypematic(ULONG DelayMs, ULONG RateCps);
BOOLEAN NtPs2MouseWheel(void);
ULONG   NtPs2MouseButtons(void);
BOOLEAN NtPs2Keyboard(void);
BOOLEAN NtPs2Mouse(void);
NTSTATUS NtInputIoctl(PDEVICE_OBJECT Dev, PIRP Irp);

#endif
