/*
 * ntmain.c - driver entry, dispatch, worker thread, poll timer (8 ms) and
 * shutdown for platnt.sys on Windows NT 3.1 - 4.0.
 *
 * Reduced from WINUSB 1.4: the USB controller start, the interrupt connection
 * and the USB core calls are cut. The image's entry table supplies the module
 * calls for driver start, worker service, the poll timer and shutdown.
 *
 * Departures from WINUSB 1.4: there is no unload routine - platnt is a
 * system-start driver that serves the keyboard and pointer ports, so its image
 * is never unloaded, which removes the races of unloading while a poll DPC or
 * a PS/2 interrupt can still enter the image.  DriverEntry creates the worker
 * thread before anything else that can enter the image on its own (the port
 * devices, the module inits with their interrupts and DPCs, the poll timer),
 * so a worker-creation failure can be returned without unwinding.  Shutdown is
 * registered with IoRegisterShutdownNotification on a private control device,
 * so the IRP_MJ_SHUTDOWN handler runs at system shutdown. Images with no
 * shutdown callback keep serving requests through the filesystem flush.
 */

#include "ntdrv.h"
#include "i2c/nt/i2cif.h"
#include "platimg.h"

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT Drv, PUNICODE_STRING RegistryPath);

static KTIMER PollTimer;
static KDPC PollDpc;
static volatile LONG Stopping;
static volatile LONG ShutdownNotified;
static PDEVICE_OBJECT CtlDevice;
static volatile LONG Started;
static KEVENT WorkerDone;

/* ------------------------------------------------------------------ */
/* Dispatch                                                             */
/* ------------------------------------------------------------------ */

static NTSTATUS Complete(PIRP Irp, NTSTATUS St)
{
    Irp->IoStatus.Status = St;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return St;
}

static NTSTATUS NTAPI DispatchCreateClose(PDEVICE_OBJECT Dev, PIRP Irp)
{
    Irp->IoStatus.Information = 0;
    if (Dev == CtlDevice && PlatImage.DeviceName != NULL &&
        Irp->RequestorMode != KernelMode &&
        IoGetCurrentIrpStackLocation(Irp)->MajorFunction == IRP_MJ_CREATE) {
        return Complete(Irp, STATUS_ACCESS_DENIED);
    }
    return Complete(Irp, STATUS_SUCCESS);
}

static NTSTATUS NTAPI DispatchDeviceControl(PDEVICE_OBJECT Dev, PIRP Irp)
{
    NT_EXT *ext = (NT_EXT *)Dev->DeviceExtension;

    if (Dev == CtlDevice) {
        PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);

#ifdef PLAT_NT_ACPI_IDENTITY
        ULONG code = stack->Parameters.DeviceIoControl.IoControlCode;
#endif

        Irp->IoStatus.Information = 0;
#ifdef PLAT_NT_ACPI_IDENTITY
        if (code == IOCTL_PLAT_I2C_ACPI_IDENTITY || code == IOCTL_PLAT_I2C_ACPI_NODES) {
            if (!Stopping && PlatImage.ControlIoctl != NULL)
                return PlatImage.ControlIoctl(Irp);
            return Complete(Irp, STATUS_INVALID_DEVICE_REQUEST);
        }
#endif
        if (PlatImage.DeviceName != NULL && Irp->RequestorMode != KernelMode) {
            return Complete(Irp, STATUS_ACCESS_DENIED);
        }
        if (!Stopping && PlatImage.ControlIoctl != NULL &&
            stack->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL &&
            (stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_PLAT_PAD_QUERY ||
             stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_PLAT_I2C_QUERY ||
             stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_PLAT_I2C_LOGICAL_ACQUIRE)) {
            return PlatImage.ControlIoctl(Irp);
        }
    } else if ((ext->Kind == EXT_KBD || ext->Kind == EXT_MOUSE) && PlatImage.InputIoctl != NULL) {
        return PlatImage.InputIoctl(Dev, Irp);
    }
    Irp->IoStatus.Information = 0;
    return Complete(Irp, STATUS_INVALID_DEVICE_REQUEST);
}

void NtImageSuspend(void)
{
    if (PlatImage.Suspend != NULL) {
        PlatImage.Suspend();
    }
}

void NtImageResume(void)
{
    if (PlatImage.Resume != NULL) {
        PlatImage.Resume();
    }
}

/* ------------------------------------------------------------------ */
/* Shutdown                                                             */
/* ------------------------------------------------------------------ */

BOOLEAN NtImageStopping(void)
{
    return (BOOLEAN)(Stopping != 0);
}

BOOLEAN NtImageShutdownNotified(void)
{
    return (BOOLEAN)(ShutdownNotified != 0);
}

/* Stop the poll timer and worker, then let the modules release their input. */
static void StopAndShutdown(void)
{
    NtAtomicSwap(&Stopping, 1);
    KeCancelTimer(&PollTimer);
    OsWakeWorker();
    KeWaitForSingleObject(&WorkerDone, Executive, KernelMode, FALSE, NULL);
    PlatImage.Shutdown();
}

static NTSTATUS NTAPI DispatchShutdown(PDEVICE_OBJECT Dev, PIRP Irp)
{
    (void)Dev;
    if (!NtAtomicSwap(&ShutdownNotified, 1)) {
        if (PlatImage.Shutdown != NULL) {
            StopAndShutdown();
        } else {
            /* The filesystem still has I/O to send after this notification. */
            KeCancelTimer(&PollTimer);
        }
    }
    Irp->IoStatus.Information = 0;
    return Complete(Irp, STATUS_SUCCESS);
}

static NTSTATUS RegisterShutdown(PDRIVER_OBJECT Drv)
{
    UNICODE_STRING name;
    PUNICODE_STRING deviceName = NULL;
    NTSTATUS st;

    if (PlatImage.DeviceName != NULL) {
        RtlInitUnicodeString(&name, PlatImage.DeviceName);
        deviceName = &name;
    }
    st = IoCreateDevice(Drv, sizeof(NT_EXT), deviceName, FILE_DEVICE_UNKNOWN, 0, FALSE, &CtlDevice);

    if (!NT_SUCCESS(st)) {
        return st;
    }
    ((NT_EXT *)CtlDevice->DeviceExtension)->Kind = 0;   /* not a port */
    st = IoRegisterShutdownNotification(CtlDevice);
    if (!NT_SUCCESS(st)) {
        IoDeleteDevice(CtlDevice);
        CtlDevice = NULL;
        return st;
    }
    return STATUS_SUCCESS;
}

/* no unload routine: a system-start driver that serves the keyboard and pointer
   ports is never unloaded, so no teardown has to race a poll DPC or a PS/2
   interrupt still entering the image */

/* ------------------------------------------------------------------ */
/* Poll timer (8 ms)                                                    */
/* ------------------------------------------------------------------ */

static void ArmTimer(void)
{
    LARGE_INTEGER due;

    due.LowPart = (ULONG)-80000;            /* 8 ms */
    due.HighPart = -1;
    KeSetTimer(&PollTimer, due, &PollDpc);
}

static VOID NTAPI PollDpcRoutine(PKDPC Dpc, PVOID Ctx, PVOID A1, PVOID A2)
{
    (void)Dpc;
    (void)Ctx;
    (void)A1;
    (void)A2;
    if (ShutdownNotified) return;
    if (PlatImage.Poll != NULL) {
        PlatImage.Poll();
    }
    if (!ShutdownNotified) {
        ArmTimer();
    }
}

/* ------------------------------------------------------------------ */
/* Worker thread                                                        */
/* ------------------------------------------------------------------ */

static VOID NTAPI WorkerThread(PVOID Ctx)
{
    LARGE_INTEGER t;

    (void)Ctx;
    NtWorkerThread = KeGetCurrentThread();
    KeSetPriorityThread(KeGetCurrentThread(), LOW_REALTIME_PRIORITY);
    for (;;) {
        ULONG ms = (UsbPollWantMs != 0 && UsbPollWantMs < 200) ? UsbPollWantMs : 200;

        t.LowPart = (ULONG)(-(LONG)(ms * 10000));
        t.HighPart = -1;
        KeWaitForSingleObject(&NtWorkerEvent, Executive, KernelMode, FALSE, &t);
        if (Stopping) {
            break;
        }
        if (!Started) {
            continue;                       /* DriverEntry still starting the modules */
        }
        if (PlatImage.Service != NULL) {
            PlatImage.Service(FALSE);
        }
    }
    KeSetEvent(&WorkerDone, 0, FALSE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* ------------------------------------------------------------------ */
/* Entry                                                                */
/* ------------------------------------------------------------------ */

/* the failure path of DriverEntry: WorkerDone is set before the worker calls
   PsTerminateSystemThread, so the image may go only once the thread object
   itself is signaled (ObDereferenceObject as ntdrv.h declares it, the function
   every NT version exports). */

static void WaitWorkerGone(HANDLE Thread)
{
    PVOID obj;

    if (NT_SUCCESS(ObReferenceObjectByHandle(Thread, SYNCHRONIZE, NULL, KernelMode, &obj, NULL))) {
        KeWaitForSingleObject(obj, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(obj);
    } else {
        KeWaitForSingleObject(&WorkerDone, Executive, KernelMode, FALSE, NULL);
    }
    ZwClose(Thread);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT Drv, PUNICODE_STRING RegistryPath)
{
    HANDLE thread;
    NTSTATUS st;
    ULONG waitMs;
    ULONG start;

    NtOsInit(RegistryPath, PlatImage.ServiceName);
    NtKernelInit(Drv);
    UsbDebugLevel = OsGetConfig("DebugLevel", LOG_INFO);
#ifdef WINUSB_FORCE_LOG
    UsbDebugLevel = WINUSB_FORCE_LOG;       /* test builds: a fixed log level */
#endif
    UsbLog(LOG_INFO, "%s %s for Windows NT 3.1-4.0, build %s\n", PlatImage.Name, PlatImage.Version, __DATE__);

    /* An init-only image has no devices to dispatch or work to schedule. */
    if (PlatImage.DeviceName == NULL && PlatImage.Service == NULL &&
        PlatImage.Poll == NULL && PlatImage.Shutdown == NULL) {
        if (PlatImage.Init != NULL) PlatImage.Init(Drv);
        return STATUS_SUCCESS;
    }

    Drv->MajorFunction[IRP_MJ_CREATE] = DispatchCreateClose;
    Drv->MajorFunction[IRP_MJ_CLOSE] = DispatchCreateClose;
    Drv->MajorFunction[IRP_MJ_CLEANUP] = DispatchCreateClose;
    Drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DispatchDeviceControl;
    Drv->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = DispatchDeviceControl;
    Drv->MajorFunction[IRP_MJ_SHUTDOWN] = DispatchShutdown;

    KeInitializeEvent(&WorkerDone, NotificationEvent, FALSE);
    KeInitializeDpc(&PollDpc, PollDpcRoutine, NULL);
    KeInitializeTimer(&PollTimer);

    /* the worker is created before anything that can enter the image on its own -
       the port devices, the module inits with their interrupts and DPCs, and the
       poll timer - so if it cannot be created the failure can be returned with
       nothing to unwind; the worker waits on Started until the inits and the boot
       service pass below are done */
    st = PsCreateSystemThread(&thread, 0, NULL, NULL, NULL, WorkerThread, NULL);
    if (!NT_SUCCESS(st)) {
        UsbLog(LOG_ERR, "cannot create worker thread (%x)\n", st);
        return st;
    }

    st = RegisterShutdown(Drv);
    if (!NT_SUCCESS(st)) {
        /* nothing but the worker has started: tell it to exit and wait for it,
           the reverse of creating it, before returning the failure */
        UsbLog(LOG_ERR, "cannot register shutdown (%x)\n", st);
        NtAtomicSwap(&Stopping, 1);
        OsWakeWorker();
        WaitWorkerGone(thread);
        return st;
    }
    if (PlatImage.Init != NULL) {
        PlatImage.Init(Drv);
    }
    CtlDevice->Flags &= ~DO_DEVICE_INITIALIZING;

    /* a 1 ms clock lets polling notice finished transfers sooner; the kernel export
       exists from Windows 2000 on, on NT 3.x / 4.0 it is not there */
    if (OsGetConfig("TimerResolution", 1)) {
        typedef ULONG (NTAPI *SET_RES)(ULONG, BOOLEAN);
        SET_RES setRes = (SET_RES)NtKernelExport("ExSetTimerResolution");
        if (setRes != NULL) {
            ULONG now = setRes(10000, TRUE);
            UsbLog(LOG_INFO, "timer resolution %u us\n", now / 10);
        }
    }
    if (!OsGetConfig("NoPollTimer", 0)) {
        ArmTimer();
    }

    /* configure the devices present at boot before the class drivers look */
    waitMs = OsGetConfig("BootWaitMs", 1500);
    start = OsTimeMs();
    do {
        if (PlatImage.Service != NULL) {
            PlatImage.Service(TRUE);
        }
        OsSleepMs(100);
    } while (OsTimeMs() - start < waitMs);
    if (PlatImage.Service != NULL) {
        PlatImage.Service(TRUE);
    }

    NtAtomicSwap(&Started, 1);              /* the worker may serve from now on */
    ZwClose(thread);
    UsbLog(LOG_INFO, "initialization complete\n");
    return STATUS_SUCCESS;
}
