/*
 * contract.c - the header-contract check of record 0002, section 8.
 *
 * It takes every symbol the modules expect (record 0002, section 2) and the
 * module entries the host calls, and binds each to its prototype exactly as
 * WINUSB 1.4 declares it: a function to a pointer with that prototype, a
 * variable to a pointer with that type.  Any mismatch is a compile error.
 *
 * Compiled with MSVC 6.0 in two modes (hosttest.py runs both):
 *   kernel  cl /c /W3 /WX /Gz /Zp8 -D_X86_=1 -Di386=1 -DSTD_CALL \
 *              -DCONDITION_HANDLING=1 -DNT_UP=1 -DNT_INST=0 -DWIN32=100 \
 *              -D_NT1X_=100 -DWINNT=1 -D_WIN32_WINNT=0x0400 \
 *              -DWIN32_LEAN_AND_MEAN=1 -DDBG=0 -DFPO=1
 *   harness cl /c /W3 /WX -DUSB_HARNESS
 * The include path is the staged src/nt/src; the kernel mode also has the
 * NT 4.0 DDK's inc and inc\ddk on it.
 *
 * The host headers also check the new declarations in both modes. Line numbers in the
 * comments are WINUSB 1.4's (the snapshot), not this repository's.
 */

#include "usbos.h"
#include "winusbnt.h"
#include "platpm.h"
#include "platimg.h"
#include "i2cctrl.h"
#include "i2cif_query.h"
#include "gpio.h"

/* ------------------------------------------------------------------ */
/* OS services (usbos.h)                                                */
/* ------------------------------------------------------------------ */
void   *(*const p_OsAlloc)(ULONG Size) = OsAlloc;                    /* usbos.h:56 */
void    (*const p_OsFree)(void *Ptr) = OsFree;                       /* usbos.h:57 */
void    (*const p_OsStallUs)(ULONG Us) = OsStallUs;                  /* usbos.h:62 */
ULONG   (*const p_OsTimeMs)(void) = OsTimeMs;                        /* usbos.h:63 */
void    (*const p_OsSleepMs)(ULONG Ms) = OsSleepMs;                  /* usbos.h:64 */
ULONG   (*const p_OsPciRead)(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off, int Size) = OsPciRead;  /* usbos.h:67 */
void    (*const p_OsPciWrite)(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off, ULONG Val, int Size) = OsPciWrite;  /* usbos.h:68 */
void   *(*const p_OsMapMmio)(UCHAR Bus, ULONG Phys, ULONG Len) = OsMapMmio;  /* usbos.h:71 */
void    (*const p_OsUnmapMmio)(void *Va, ULONG Len) = OsUnmapMmio;   /* usbos.h:72 */
UCHAR   (*const p_OsIn8)(ULONG Port) = OsIn8;                        /* usbos.h:73 */
USHORT  (*const p_OsIn16)(ULONG Port) = OsIn16;                      /* usbos.h:74 */
ULONG   (*const p_OsIn32)(ULONG Port) = OsIn32;                      /* usbos.h:75 */
void    (*const p_OsOut8)(ULONG Port, UCHAR Val) = OsOut8;           /* usbos.h:76 */
void    (*const p_OsOut16)(ULONG Port, USHORT Val) = OsOut16;        /* usbos.h:77 */
void    (*const p_OsOut32)(ULONG Port, ULONG Val) = OsOut32;         /* usbos.h:78 */
OS_IRQL (*const p_OsLock)(void) = OsLock;                            /* usbos.h:88 */
void    (*const p_OsUnlock)(OS_IRQL Irql) = OsUnlock;                /* usbos.h:89 */
OS_IRQL (*const p_OsRaise)(void) = OsRaise;                          /* usbos.h:92 */
void    (*const p_OsLower)(OS_IRQL Irql) = OsLower;                  /* usbos.h:93 */
ULONG   (*const p_OsGetConfig)(const char *Name, ULONG Default) = OsGetConfig;  /* usbos.h:111 */
void    (*const p_OsWakeWorker)(void) = OsWakeWorker;                /* usbos.h:102 */

/* ------------------------------------------------------------------ */
/* Helpers (winusbnt.h)                                                 */
/* ------------------------------------------------------------------ */
void    (*const p_UsbLog)(ULONG Level, const char *Fmt, ...) = UsbLog;    /* winusbnt.h:22 */
int     (*const p_UsbFormat)(char *Buf, int Size, const char *Fmt, ...) = UsbFormat;  /* winusbnt.h:21 */
void    (*const p_UsbMemSet)(void *Dst, int Val, ULONG Len) = UsbMemSet;  /* winusbnt.h:18 */
void    (*const p_UsbMemCpy)(void *Dst, const void *Src, ULONG Len) = UsbMemCpy;  /* winusbnt.h:17 */
int     (*const p_UsbMemCmp)(const void *A, const void *B, ULONG Len) = UsbMemCmp;  /* winusbnt.h:19 */
ULONG  *const p_UsbPollWantMs = &UsbPollWantMs;                       /* winusbnt.h:432 */

/* ------------------------------------------------------------------ */
/* PCI (winusbnt.h)                                                    */
/* ------------------------------------------------------------------ */
ULONG   (*const p_UsbPciRelocateBar)(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off) = UsbPciRelocateBar;  /* winusbnt.h:429 */
void    (*const p_UsbPciRelocateAll)(void) = UsbPciRelocateAll;       /* winusbnt.h:430 */

/* ------------------------------------------------------------------ */
/* Module entries the host calls                                        */
/* ------------------------------------------------------------------ */
void    (*const p_I2cPciProbe)(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Id, ULONG Class) = I2cPciProbe;  /* winusbnt.h:420 */
const PLAT_IMAGE *const p_PlatImage = &PlatImage;
void (*const p_NtImageSuspend)(void) = NtImageSuspend;
void (*const p_NtImageResume)(void) = NtImageResume;
const I2C_BUS *const p_I2cControllerBus = &I2cControllerBus;
void (*const p_I2cControllerSetMode)(ULONG) = I2cControllerSetMode;
void (*const p_I2cControllerInit)(void) = I2cControllerInit;
void (*const p_I2cControllerService)(void) = I2cControllerService;
void (*const p_I2cControllerSuspend)(void) = I2cControllerSuspend;
void (*const p_I2cControllerResume)(void) = I2cControllerResume;
void (*const p_I2cControllerShutdown)(void) = I2cControllerShutdown;
void (*const p_GpioSetClaim)(GPIO_CLAIM) = GpioSetClaim;
BOOLEAN (*const p_I2cBusValid)(const I2C_BUS *, ULONG) = I2cBusValid;
#ifndef USB_HARNESS
NTSTATUS (*const p_NtI2cQuery)(PIRP, const I2C_BUS *) = NtI2cQuery;
BOOLEAN (*const p_NtI2cOpen)(I2C_BUS *, PFILE_OBJECT *) = NtI2cOpen;
void (*const p_NtI2cClose)(const I2C_BUS *, PFILE_OBJECT) = NtI2cClose;
#endif

void I2cBusContract(const I2C_BUS *Bus)
{
    void (*reference)(void) = Bus->Reference;
    void (*release)(void) = Bus->Release;
    int (*inventory)(int *, int *, BOOLEAN *) = Bus->Inventory;
    int (*open)(int, int, UCHAR, I2C_TARGET **, I2C_TARGET_INFO *) = Bus->Open;
    void (*close)(I2C_TARGET *) = Bus->Close;
    int (*write)(I2C_TARGET *, const UCHAR *, ULONG) = Bus->Write;
    int (*read)(I2C_TARGET *, BOOLEAN, UCHAR *, ULONG) = Bus->Read;
    int (*writeRead)(I2C_TARGET *, BOOLEAN, const UCHAR *, ULONG, UCHAR *, ULONG) = Bus->WriteRead;
    int (*eval)(I2C_TARGET *, I2C_METHOD, I2C_METHOD_RESULT *) = Bus->Evaluate;
    int (*gpio)(I2C_TARGET *, I2C_GPIO_OP, BOOLEAN *) = Bus->Gpio;
    int (*poll)(I2C_TARGET *, I2C_POLL_OP, UCHAR *, ULONG) = Bus->Poll;
    int (*state)(I2C_TARGET *) = Bus->State;
    void (*attached)(I2C_TARGET *) = Bus->Attached;

    (void)reference; (void)release; (void)inventory; (void)open; (void)close;
    (void)write; (void)read; (void)writeRead; (void)eval; (void)gpio;
    (void)poll; (void)state; (void)attached;
}

void PlatImageContract(const PLAT_IMAGE *Image)
{
    void (*init)(PDRIVER_OBJECT) = Image->Init;
    void (*service)(BOOLEAN) = Image->Service;
    void (*poll)(void) = Image->Poll;
    void (*suspend)(void) = Image->Suspend;
    void (*resume)(void) = Image->Resume;
    void (*shutdown)(void) = Image->Shutdown;
    NTSTATUS (*input)(PDEVICE_OBJECT, PIRP) = Image->InputIoctl;
    NTSTATUS (*control)(PIRP) = Image->ControlIoctl;
    (void)init; (void)service; (void)poll; (void)suspend; (void)resume; (void)shutdown; (void)input;
    (void)control;
}
