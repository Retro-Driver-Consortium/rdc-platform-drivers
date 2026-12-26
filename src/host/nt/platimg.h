/*
 * platimg.h - the NT host's per-image entry points and input operations.
 */
#ifndef PLATIMG_H
#define PLATIMG_H

#include "usbos.h"

#ifdef USB_HARNESS
typedef struct _DRIVER_OBJECT *PDRIVER_OBJECT;
typedef struct _DEVICE_OBJECT *PDEVICE_OBJECT;
typedef struct _IRP *PIRP;
typedef struct _FILE_OBJECT *PFILE_OBJECT;
typedef LONG NTSTATUS;
typedef unsigned short WCHAR;
#endif

#ifndef USB_HARNESS
/* Internal IOCTL for querying the versioned pad table on a host device. */
#define IOCTL_PLAT_PAD_QUERY CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)
#endif

typedef struct _PLAT_IMAGE {
    const char *Name;
    const char *Version;
    const WCHAR *ServiceName;           /* Parameters service when no loader path is supplied */
    const WCHAR *DeviceName;            /* host device, NULL for anonymous */
    const WCHAR *SymbolicName;          /* public link, if published by the image's Init */
    void (*Init)(PDRIVER_OBJECT Drv);
    void (*Service)(BOOLEAN Boot);     /* TRUE during DriverEntry's boot wait */
#ifdef USB_WDM
    BOOLEAN (*Poll)(void);             /* at DISPATCH_LEVEL, TRUE for fast worker polling */
#else
    void (*Poll)(void);                /* timer DPC, at DISPATCH_LEVEL */
#endif
    void (*Suspend)(void);             /* with the worker and poll paused */
    void (*Resume)(void);              /* before restarting the worker and poll */
    void (*Shutdown)(void);            /* after the worker stops; NULL keeps it serving */
    NTSTATUS (*InputIoctl)(PDEVICE_OBJECT Dev, PIRP Irp);
    NTSTATUS (*ControlIoctl)(PIRP Irp);  /* internal requests on the host device */
} PLAT_IMAGE;

extern const PLAT_IMAGE PlatImage;

void NtImageSuspend(void);
void NtImageResume(void);
BOOLEAN NtImageShutdownNotified(void);

typedef struct _NT_INPUT_OPS {
    void (*Ps2SetLeds)(ULONG Indicators);
    void (*Ps2SetTypematic)(ULONG DelayMs, ULONG RateCps);
    BOOLEAN (*Ps2MouseWheel)(void);
    ULONG (*Ps2MouseButtons)(void);
    void (*HidSetLeds)(ULONG Indicators);
    void (*HidSetTypematic)(ULONG DelayMs, ULONG RateCps);
    BOOLEAN (*HidMouseHasWheel)(void);
    ULONG (*HidMouseButtons)(void);
} NT_INPUT_OPS;

/* Register before publishing ports. The table must live as long as the ports. */
void NtInputRegisterOps(const NT_INPUT_OPS *Ops);

#endif
