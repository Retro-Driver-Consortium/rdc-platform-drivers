/*
 * wdmmain.c - Windows 2000 / XP Plug and Play host.
 * Reduced from WINUSB 1.4. A linked image supplies its roles and modules.
 */
#include "wdm.h"
#ifdef PLAT_NT_ACPI_IDENTITY
#include "i2c/nt/i2cif.h"
#endif

/* Declared in ntifs.h in WDK 7.1; exported on Windows 2000 and XP. */
#ifndef ZwWaitForSingleObject
NTSYSAPI NTSTATUS NTAPI ZwWaitForSingleObject(HANDLE Handle, BOOLEAN Alertable, PLARGE_INTEGER Timeout);
#endif

static PDRIVER_OBJECT Driver;
static LIST_ENTRY Devices;
static KMUTEX Lock;
static HANDLE Worker;
static PDEVICE_OBJECT ControlDevice;
static ULONG FirstStart, Attached, Started, Sleeping, Queries;
static ULONG DeviceGeneration;
static BOOLEAN Barrier, Running, Paused, Stopping, RestartRequired;
static BOOLEAN ShutdownNotified;

void WdmLock(void)
{
    KeWaitForSingleObject(&Lock, Executive, KernelMode, FALSE, NULL);
}

void WdmUnlock(void)
{
    KeReleaseMutex(&Lock, FALSE);
}

/* Walk devices admitted by the current image's start barrier under WdmLock. */
WDM_EXT *WdmNextActive(WDM_EXT *Previous)
{
    LIST_ENTRY *link = Previous != NULL ? Previous->Link.Flink : Devices.Flink;

    for (; link != &Devices; link = link->Flink) {
        WDM_EXT *x = CONTAINING_RECORD(link, WDM_EXT, Link);
        if (x->Active && x->Role->Kind != WDM_INPUT_PORT)
            return x;
    }
    return NULL;
}

NTSTATUS WdmComplete(PIRP Irp, NTSTATUS St, ULONG_PTR Info)
{
    Irp->IoStatus.Status = St;
    Irp->IoStatus.Information = Info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return St;
}

static NTSTATUS NTAPI SyncDone(PDEVICE_OBJECT Dev, PIRP Irp, PVOID Ctx)
{
    (void)Dev;
    (void)Irp;
    KeSetEvent((PKEVENT)Ctx, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS ForwardSync(PDEVICE_OBJECT Lower, PIRP Irp, BOOLEAN Power)
{
    KEVENT done;
    NTSTATUS st;

    KeInitializeEvent(&done, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(Irp);
    IoSetCompletionRoutine(Irp, SyncDone, &done, TRUE, TRUE, TRUE);
    st = Power ? PoCallDriver(Lower, Irp) : IoCallDriver(Lower, Irp);
    if (st == STATUS_PENDING)
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    return Irp->IoStatus.Status;
}

NTSTATUS WdmForwardSync(PDEVICE_OBJECT Lower, PIRP Irp)
{
    return ForwardSync(Lower, Irp, FALSE);
}

NTSTATUS WdmPass(WDM_EXT *X, PIRP Irp)
{
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(X->Lower, Irp);
}

static BOOLEAN StartBarrierReady(ULONG Now)
{
    return (BOOLEAN)(Now - FirstStart >= 30000 ||
                     (Started == Attached && WdmCandidateCount() <= Started));
}

/* Callbacks and list changes are serialized with worker service. No PnP or
 * power IRP is sent down-stack with the mutex held. */
static BOOLEAN Service(ULONG Now)
{
    LIST_ENTRY *link;
    BOOLEAN poll = FALSE;

    if (RestartRequired || Sleeping || (!Running && Queries) || !Started)
        return FALSE;
    if (!Running && Barrier) {
#ifdef PLAT_SMB_WDM
        ULONG generation = DeviceGeneration;
#endif

        if (!StartBarrierReady(Now))
            return FALSE;
        for (link = Devices.Flink; link != &Devices; link = link->Flink) {
            WDM_EXT *x = CONTAINING_RECORD(link, WDM_EXT, Link);
            x->Active = (BOOLEAN)(x->Started && x->Role->Kind != WDM_INPUT_PORT);
        }
#ifdef PLAT_SMB_WDM
        /* Preparation can yield the mutex to PnP before any image callback. */
        if (!WdmSmbPrepare() || RestartRequired || Stopping || Sleeping || Queries || !Started ||
            generation != DeviceGeneration || !StartBarrierReady(OsTimeMs()))
            return FALSE;  /* The next pass rebuilds Active before preparing again. */
        if (!WdmSmbAdmit())
            return FALSE;
#endif
        Running = TRUE;
        if (PlatImage.Init != NULL)
            PlatImage.Init(Driver);
    }
    if (Running && !Paused) {
        if (PlatImage.Service != NULL)
            PlatImage.Service(FALSE);
        if (PlatImage.Poll != NULL && !ShutdownNotified) {
            KIRQL old;
            KeRaiseIrql(DISPATCH_LEVEL, &old);
            poll = PlatImage.Poll();
            KeLowerIrql(old);
        }
    }
    return poll;
}

static void StopImage(void)
{
    LIST_ENTRY *link;

    if (Running) {
        Running = FALSE;
        if (PlatImage.Shutdown != NULL)
            PlatImage.Shutdown();
        for (link = Devices.Flink; link != &Devices; link = link->Flink)
            CONTAINING_RECORD(link, WDM_EXT, Link)->Active = FALSE;
    }
}

static VOID NTAPI WorkerThread(PVOID Ctx)
{
    LARGE_INTEGER delay;
    BOOLEAN idle, poll;

    (void)Ctx;
    NtWorkerThread = KeGetCurrentThread();
    for (;;) {
        WdmLock();
        if (Stopping) {
            WdmUnlock();
            break;
        }
        poll = Service(OsTimeMs());
        idle = RestartRequired || !Started;
        WdmUnlock();
        delay.QuadPart = poll ? -80000 : -1000000;
#ifdef PLAT_HIDI_WDM
        if (poll && UsbPollWantMs == 2) delay.QuadPart = -20000;
#endif
#ifdef PLAT_SMB_WDM
        WdmSmbWait(&NtWorkerEvent, idle ? NULL : &delay);
#else
        KeWaitForSingleObject(&NtWorkerEvent, Executive, KernelMode, FALSE, idle ? NULL : &delay);
#endif
    }
    NtWorkerThread = NULL;
    PsTerminateSystemThread(STATUS_SUCCESS);
}

PCM_FULL_RESOURCE_DESCRIPTOR WdmNextResources(PCM_FULL_RESOURCE_DESCRIPTOR Full)
{
    PCM_PARTIAL_RESOURCE_LIST part = &Full->PartialResourceList;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR end = part->PartialDescriptors + part->Count;
    ULONG bytes = 0;

    if (part->Count && end[-1].Type == CmResourceTypeDeviceSpecific)
        bytes = end[-1].u.DeviceSpecificData.DataSize;
    return (PCM_FULL_RESOURCE_DESCRIPTOR)((PUCHAR)end + bytes);
}

static PCM_RESOURCE_LIST CopyResources(PCM_RESOURCE_LIST List)
{
    PCM_FULL_RESOURCE_DESCRIPTOR full;
    ULONG i, bytes;
    PCM_RESOURCE_LIST copy;

    if (List == NULL)
        return NULL;
    full = List->List;
    for (i = 0; i < List->Count; i++)
        full = WdmNextResources(full);
    bytes = (ULONG)((PUCHAR)full - (PUCHAR)List);
    copy = (PCM_RESOURCE_LIST)OsAlloc(bytes);
    if (copy != NULL)
        RtlCopyMemory(copy, List, bytes);
    return copy;
}

/* A device started once the image runs. The HID over I2C image connects each
 * device by itself, so it serves a late one as any other: Setup installs a
 * second HID device while the first one is in use. The other images set up
 * their devices together and serve it after a restart. */
static BOOLEAN ServesLate(const WDM_EXT *X)
{
#ifdef PLAT_HIDI_WDM
    return (BOOLEAN)(X->Role->Kind == WDM_BUS && !RestartRequired);
#else
    (void)X;
    return FALSE;
#endif
}

static NTSTATUS StartDevice(WDM_EXT *X, PIRP Irp)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    PCM_RESOURCE_LIST raw = sp->Parameters.StartDevice.AllocatedResources;
    PCM_RESOURCE_LIST translated = sp->Parameters.StartDevice.AllocatedResourcesTranslated;
    NTSTATUS st;

    X->Raw = CopyResources(raw);
    X->Translated = CopyResources(translated);
    if ((raw && !X->Raw) || (translated && !X->Translated)) {
        st = STATUS_INSUFFICIENT_RESOURCES;
    } else {
        st = WdmForwardSync(X->Lower, Irp);
    }
    WdmLock();
    if (NT_SUCCESS(st) && !RestartRequired && X->Role->Start != NULL &&
        (!Running || X->Role->Kind == WDM_INPUT_PORT || ServesLate(X))) {
        st = X->Role->Start(X);
        X->RoleStarted = NT_SUCCESS(st);
    }
    if (NT_SUCCESS(st)) {
        X->Started = TRUE;
        if (X->Role->Kind != WDM_INPUT_PORT) {
            if (!Barrier) {
                Barrier = TRUE;
                FirstStart = OsTimeMs();
            }
            Started++;
            ++DeviceGeneration;
            if (Running && ServesLate(X))
                X->Active = TRUE;
            else if (Running || RestartRequired)
                UsbLog(LOG_INFO, "%s: device started late, restart to use it\n", PlatImage.Name);
        }
        if (X->Role->Kind != WDM_INPUT_PORT)
            X->ShutdownRegistered = NT_SUCCESS(IoRegisterShutdownNotification(X->Nt.Self));
        OsWakeWorker();
    } else {
        OsFree(X->Raw);
        OsFree(X->Translated);
        X->Raw = X->Translated = NULL;
    }
    WdmUnlock();
    return WdmComplete(Irp, st, 0);
}

static void DeviceAwake(WDM_EXT *X)
{
    if (!X->Sleeping)
        return;
    X->Sleeping = FALSE;
    Sleeping--;
    if (X->Active && Running && X->Role->Resume != NULL)
        X->Role->Resume(X);
    if (!Sleeping) {
        if (Paused && Running && PlatImage.Resume != NULL)
            PlatImage.Resume();
        Paused = FALSE;
        OsWakeWorker();
    }
}

static void DeviceSleep(WDM_EXT *X)
{
    if (X->Sleeping || !X->Started || X->Gone)
        return;
    X->Sleeping = TRUE;
    Sleeping++;
    if (Sleeping == 1 && Running) {
        Paused = TRUE;
        if (PlatImage.Suspend != NULL)
            PlatImage.Suspend();
    }
    if (X->Active && Running && X->Role->Suspend != NULL)
        X->Role->Suspend(X);
}

static void CancelQuery(WDM_EXT *X)
{
    if (X->QueryPending) {
        X->QueryPending = FALSE;
        Queries--;
        OsWakeWorker();
    }
}

static void StopDevice(WDM_EXT *X, BOOLEAN Surprise)
{
    WdmLock();
    CancelQuery(X);
    if (Surprise && X->Started && X->Role->Kind != WDM_INPUT_PORT) {
        RestartRequired = TRUE;
        StopImage();
        UsbLog(LOG_ERR, "%s: device removed, restart Windows\n", PlatImage.Name);
    }
    if (X->ShutdownRegistered) {
        IoUnregisterShutdownNotification(X->Nt.Self);
        X->ShutdownRegistered = FALSE;
    }
    if (X->RoleStarted && X->Role->Stop != NULL)
        X->Role->Stop(X);
    X->RoleStarted = FALSE;
#if !defined(PLAT_I2C_WDM)
    if (X->Nt.InputPort != NULL && Surprise)
        NtInputDisconnect(X->Nt.Kind, X->Nt.Self);
#endif
    X->Active = FALSE;
    DeviceAwake(X);
    if (X->Started && X->Role->Kind != WDM_INPUT_PORT) {
        Started--;
        ++DeviceGeneration;
    }
    X->Started = FALSE;
    OsFree(X->Raw);
    OsFree(X->Translated);
    X->Raw = X->Translated = NULL;
    WdmUnlock();
}

static NTSTATUS NTAPI DispatchPnp(PDEVICE_OBJECT Dev, PIRP Irp)
{
    WDM_EXT *x = (WDM_EXT *)Dev->DeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS st;
    BOOLEAN refuse;

    if (x->Nt.Kind == WDM_CHILD_PDO)
        return WdmPdoPnp(x, Irp);
    switch (sp->MinorFunction) {
    case IRP_MN_START_DEVICE:
        return StartDevice(x, Irp);
    case IRP_MN_QUERY_STOP_DEVICE:
    case IRP_MN_QUERY_REMOVE_DEVICE:
        WdmLock();
        refuse = x->Started && Running;
#ifdef PLAT_SMB_WDM
        /* Unresolved controller state keeps the PnP resource reservation. */
        if (!refuse && x->Started) refuse = WdmSmbHeld(x);
#endif
        if (!refuse && !x->QueryPending && x->Role->Kind != WDM_INPUT_PORT) {
            x->QueryPending = TRUE;
            Queries++;
        }
        WdmUnlock();
        if (refuse)
            return WdmComplete(Irp, STATUS_DEVICE_BUSY, 0);
        st = WdmForwardSync(x->Lower, Irp);
        if (!NT_SUCCESS(st)) {
            WdmLock();
            CancelQuery(x);
            WdmUnlock();
        }
        return WdmComplete(Irp, st, 0);
    case IRP_MN_CANCEL_STOP_DEVICE:
    case IRP_MN_CANCEL_REMOVE_DEVICE:
        WdmLock();
        CancelQuery(x);
        WdmUnlock();
        break;
    case IRP_MN_STOP_DEVICE:
        StopDevice(x, FALSE);
        break;
    case IRP_MN_SURPRISE_REMOVAL:
        if (x->RoleStarted && x->Role->Gone != NULL)
            x->Role->Gone(x);
#ifdef PLAT_SMB_WDM
        WdmSmbGone(x);
#else
        x->Gone = TRUE;
#endif
        StopDevice(x, TRUE);
        if (x->Role->Kind == WDM_BUS)
            WdmBusOff(x, TRUE);
        break;
    case IRP_MN_REMOVE_DEVICE:
#ifdef PLAT_SMB_WDM
        WdmSmbGone(x);
#else
        x->Gone = TRUE;
#endif
        IoAcquireRemoveLock(&x->RemoveLock, Irp);
        IoReleaseRemoveLockAndWait(&x->RemoveLock, Irp);
        StopDevice(x, TRUE);
        if (x->Role->Kind == WDM_BUS)
            WdmBusOff(x, FALSE);
        WdmLock();
        if (x->Role->Kind != WDM_INPUT_PORT) {
            Attached--;
            ++DeviceGeneration;
        }
        OsWakeWorker();
        RemoveEntryList(&x->Link);
        WdmUnlock();
        st = WdmPass(x, Irp);
        IoDetachDevice(x->Lower);
        IoDeleteDevice(Dev);
        return st;
    case IRP_MN_QUERY_DEVICE_RELATIONS:
        if (x->Role->Kind == WDM_BUS && sp->Parameters.QueryDeviceRelations.Type == BusRelations)
            return WdmBusRelations(x, Irp);
        break;
    }
    return WdmPass(x, Irp);
}

/* Device power may arrive at DISPATCH_LEVEL. A remove lock holds the stack
 * across passive work and the system-to-device power continuation. */
typedef struct _DEVICE_POWER {
    WDM_EXT *X;
    PIRP Irp;
    PIO_WORKITEM Work;
    DEVICE_POWER_STATE State;
    UCHAR Minor;
} DEVICE_POWER;

static void PowerComplete(DEVICE_POWER *P, NTSTATUS St)
{
    WDM_EXT *x = P->X;
    PIRP irp = P->Irp;

    if (P->Work != NULL)
        IoFreeWorkItem(P->Work);
    OsFree(P);
    PoStartNextPowerIrp(irp);
    IoReleaseRemoveLock(&x->RemoveLock, irp);
    WdmComplete(irp, St, 0);
}

static VOID NTAPI DevicePowerWork(PDEVICE_OBJECT Dev, PVOID Ctx)
{
    DEVICE_POWER *p = (DEVICE_POWER *)Ctx;
    WDM_EXT *x = p->X;
    BOOLEAN down = p->State != PowerDeviceD0;
    BOOLEAN changed = FALSE;
    NTSTATUS st;
    POWER_STATE state;

    (void)Dev;
    WdmLock();
    if (p->Minor == IRP_MN_SET_POWER && down) {
        changed = !x->Sleeping;
        DeviceSleep(x);
    }
    WdmUnlock();
    st = ForwardSync(x->Lower, p->Irp, TRUE);
    if (p->Minor == IRP_MN_SET_POWER) {
        WdmLock();
        if (!x->Gone && ((NT_SUCCESS(st) && !down) || (!NT_SUCCESS(st) && changed)))
            DeviceAwake(x);
        WdmUnlock();
        if (NT_SUCCESS(st) && x->Role->Kind != WDM_FILTER) {
            state.DeviceState = p->State;
            PoSetPowerState(x->Nt.Self, DevicePowerState, state);
        }
    }
    PowerComplete(p, st);
}

static VOID NTAPI SystemDeviceDone(PDEVICE_OBJECT Dev, UCHAR Minor, POWER_STATE State,
                                   PVOID Ctx, PIO_STATUS_BLOCK Status)
{
    (void)Dev;
    (void)Minor;
    (void)State;
    PowerComplete((DEVICE_POWER *)Ctx, Status->Status);
}

static NTSTATUS NTAPI SystemPowerDone(PDEVICE_OBJECT Dev, PIRP Irp, PVOID Ctx)
{
    DEVICE_POWER *p = (DEVICE_POWER *)Ctx;
    POWER_STATE state;
    NTSTATUS st = Irp->IoStatus.Status;

    (void)Dev;
    if (NT_SUCCESS(st)) {
        state.DeviceState = p->State;
        st = PoRequestPowerIrp(p->X->Pdo, p->Minor, state, SystemDeviceDone, p, NULL);
        if (NT_SUCCESS(st))
            return STATUS_MORE_PROCESSING_REQUIRED;
    }
    PowerComplete(p, st);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS NTAPI PassDone(PDEVICE_OBJECT Dev, PIRP Irp, PVOID Ctx)
{
    WDM_EXT *x = (WDM_EXT *)Ctx;

    (void)Dev;
    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);
    IoReleaseRemoveLock(&x->RemoveLock, Irp);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI DispatchPower(PDEVICE_OBJECT Dev, PIRP Irp)
{
    WDM_EXT *x = (WDM_EXT *)Dev->DeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    BOOLEAN system = sp->Parameters.Power.Type == SystemPowerState;
    DEVICE_POWER *p;
    NTSTATUS st;

    if (x->Nt.Kind == WDM_CHILD_PDO)
        return WdmPdoPower(x, Irp);
    st = IoAcquireRemoveLock(&x->RemoveLock, Irp);
    if (!NT_SUCCESS(st)) {
        PoStartNextPowerIrp(Irp);
        return WdmComplete(Irp, st, 0);
    }
    if (!x->Started || x->Gone || (system && (x->Role->Kind == WDM_FILTER || x->Role->Kind == WDM_INPUT_PORT)) ||
        (sp->MinorFunction != IRP_MN_SET_POWER && sp->MinorFunction != IRP_MN_QUERY_POWER) ||
        (!system && sp->MinorFunction == IRP_MN_QUERY_POWER)) {
        PoStartNextPowerIrp(Irp);
        IoCopyCurrentIrpStackLocationToNext(Irp);
        IoSetCompletionRoutine(Irp, PassDone, x, TRUE, TRUE, TRUE);
        return PoCallDriver(x->Lower, Irp);
    }
    p = (DEVICE_POWER *)OsAlloc(sizeof(*p));
    if (p == NULL) {
        PoStartNextPowerIrp(Irp);
        IoReleaseRemoveLock(&x->RemoveLock, Irp);
        return WdmComplete(Irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    }
    p->X = x;
    p->Irp = Irp;
    p->Minor = sp->MinorFunction;
    if (system) {
        p->State = sp->Parameters.Power.State.SystemState == PowerSystemWorking ? PowerDeviceD0 : PowerDeviceD3;
        IoMarkIrpPending(Irp);
        IoCopyCurrentIrpStackLocationToNext(Irp);
        IoSetCompletionRoutine(Irp, SystemPowerDone, p, TRUE, TRUE, TRUE);
        PoCallDriver(x->Lower, Irp);
    } else {
        p->State = sp->Parameters.Power.State.DeviceState;
        p->Work = IoAllocateWorkItem(Dev);
        if (p->Work == NULL) {
            PowerComplete(p, STATUS_INSUFFICIENT_RESOURCES);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        IoMarkIrpPending(Irp);
        IoQueueWorkItem(p->Work, DevicePowerWork, DelayedWorkQueue, p);
    }
    return STATUS_PENDING;
}

static NTSTATUS NTAPI DispatchOther(PDEVICE_OBJECT Dev, PIRP Irp)
{
    WDM_EXT *x = (WDM_EXT *)Dev->DeviceExtension;

    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);

    if (x->Nt.Kind == WDM_CONTROL)
        return WdmComplete(Irp, Irp->RequestorMode == KernelMode &&
                           (sp->MajorFunction == IRP_MJ_CREATE || sp->MajorFunction == IRP_MJ_CLOSE ||
                            sp->MajorFunction == IRP_MJ_CLEANUP) ? STATUS_SUCCESS : STATUS_INVALID_DEVICE_REQUEST, 0);
#if !defined(PLAT_I2C_WDM)
    if (x->Nt.InputPort != NULL &&
        (sp->MajorFunction == IRP_MJ_CREATE || sp->MajorFunction == IRP_MJ_CLOSE)) {
        NtInputEnable(x->Nt.Kind, (BOOLEAN)(sp->MajorFunction == IRP_MJ_CREATE), Dev);
        return WdmComplete(Irp, STATUS_SUCCESS, 0);
    }
#endif
    if (x->Lower != NULL)
        return WdmPass(x, Irp);          /* including WMI requests */
    return WdmComplete(Irp, Irp->IoStatus.Status, Irp->IoStatus.Information);
}

#ifdef PLAT_NT_ACPI_IDENTITY
NTSTATUS WdmI2cIdentity(WDM_EXT *X, PIRP Irp);   /* wdmi2c.c */
#endif

static NTSTATUS NTAPI DispatchIoctl(PDEVICE_OBJECT Dev, PIRP Irp)
{
    WDM_EXT *x = (WDM_EXT *)Dev->DeviceExtension;

    if (x->Nt.Kind == WDM_CONTROL)
        return PlatImage.ControlIoctl(Irp);
#ifdef PLAT_NT_ACPI_IDENTITY
    if (x->Nt.Kind == WDM_CHILD_PDO && x->HidInstance &&
        IoGetCurrentIrpStackLocation(Irp)->Parameters.DeviceIoControl.IoControlCode ==
            IOCTL_PLAT_I2C_ACPI_IDENTITY)
        return WdmI2cIdentity(x, Irp);
#endif
    if (x->Role != NULL && x->Role->Ioctl != NULL)
        return x->Role->Ioctl(x, Irp);
    if (x->Nt.Kind == EXT_KBD || x->Nt.Kind == EXT_MOUSE) {
        if (PlatImage.InputIoctl != NULL)
            return PlatImage.InputIoctl(Dev, Irp);
    }
    if (x->Role != NULL && x->Active && PlatImage.ControlIoctl != NULL &&
        IoGetCurrentIrpStackLocation(Irp)->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL)
        return PlatImage.ControlIoctl(Irp);
    return DispatchOther(Dev, Irp);
}

BOOLEAN NtImageShutdownNotified(void)
{
    return ShutdownNotified;
}

static NTSTATUS NTAPI DispatchShutdown(PDEVICE_OBJECT Dev, PIRP Irp)
{
    WdmLock();
    ShutdownNotified = TRUE;
    if (PlatImage.Shutdown != NULL) {
        RestartRequired = TRUE;
        StopImage();
    }
    WdmUnlock();
    return DispatchOther(Dev, Irp);
}

static NTSTATUS NTAPI AddDevice(PDRIVER_OBJECT Drv, PDEVICE_OBJECT Pdo)
{
    const WDM_ROLE *role;
    PDEVICE_OBJECT fdo;
    WDM_EXT *x;
    NTSTATUS st;
    ULONG portBytes;

    st = WdmPdoRole(Pdo, &role);
    if (!NT_SUCCESS(st))
        goto failed;
    portBytes = role->Kind == WDM_INPUT_PORT ? sizeof(NT_PORT_STATE) : 0;
    st = IoCreateDevice(Drv, sizeof(*x) + role->ExtensionBytes + portBytes, NULL,
                        Pdo->DeviceType, 0, FALSE, &fdo);
    if (!NT_SUCCESS(st))
        goto failed;
    x = (WDM_EXT *)fdo->DeviceExtension;
    x->Nt.Kind = role->Kind == WDM_INPUT_PORT ?
        (Pdo->DeviceType == FILE_DEVICE_KEYBOARD ? EXT_KBD : EXT_MOUSE) : role->Kind;
    x->Nt.Self = fdo;
    x->Pdo = Pdo;
    x->Role = role;
#if !defined(PLAT_I2C_WDM)
    if (portBytes)
        NtInputInitPort(fdo, (NT_PORT_STATE *)(x + 1));
#endif
    InitializeListHead(&x->Children);
    IoInitializeRemoveLock(&x->RemoveLock, 'talP', 0, 0);
    x->Lower = IoAttachDeviceToDeviceStack(fdo, Pdo);
    if (x->Lower == NULL) {
        IoDeleteDevice(fdo);
        st = STATUS_NO_SUCH_DEVICE;
        goto failed;
    }
    st = role->Attach != NULL ? role->Attach(x) : STATUS_SUCCESS;
    if (!NT_SUCCESS(st)) {
        IoDetachDevice(x->Lower);
        IoDeleteDevice(fdo);
        goto failed;
    }
    WdmLock();
    InsertTailList(&Devices, &x->Link);
    if (role->Kind != WDM_INPUT_PORT) {
        Attached++;
        ++DeviceGeneration;
    }
    WdmUnlock();
    fdo->DeviceType = x->Lower->DeviceType;
    fdo->Characteristics = x->Lower->Characteristics;
    fdo->Flags |= x->Lower->Flags & (DO_BUFFERED_IO | DO_DIRECT_IO | DO_POWER_PAGABLE);
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;

failed:
    for (role = WdmRoles; role->Id != NULL; role++) {
        if (role->Kind != WDM_FILTER)
            return st;
    }
    UsbLog(LOG_INFO, "%s: mouse left unfiltered (AddDevice status %x)\n", PlatImage.Name, st);
    return STATUS_SUCCESS;
}

static VOID NTAPI Unload(PDRIVER_OBJECT Drv)
{
    (void)Drv;
    WdmLock();
    StopImage();
    Stopping = TRUE;
    WdmUnlock();
    OsWakeWorker();
    ZwWaitForSingleObject(Worker, FALSE, NULL);
    ZwClose(Worker);
    if (ControlDevice != NULL) {
        IoDeleteDevice(ControlDevice);
        ControlDevice = NULL;
    }
    OsFree(NtRegistryPath.Buffer);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT Drv, PUNICODE_STRING RegistryPath)
{
    OBJECT_ATTRIBUTES oa;
    NTSTATUS st;
    ULONG i;

    Driver = Drv;
    KeInitializeMutex(&Lock, 0);
#ifdef PLAT_SMB_WDM
    WdmSmbOwnerInit(Drv);
#endif
    InitializeListHead(&Devices);
    NtOsInit(RegistryPath, PlatImage.ServiceName);
    UsbDebugLevel = OsGetConfig("DebugLevel", LOG_INFO);
    Drv->DriverExtension->AddDevice = AddDevice;
    Drv->DriverUnload = Unload;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++)
        Drv->MajorFunction[i] = DispatchOther;
    Drv->MajorFunction[IRP_MJ_PNP] = DispatchPnp;
    Drv->MajorFunction[IRP_MJ_POWER] = DispatchPower;
    Drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DispatchIoctl;
    Drv->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = DispatchIoctl;
    Drv->MajorFunction[IRP_MJ_SHUTDOWN] = DispatchShutdown;
    InitializeObjectAttributes(&oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    st = PsCreateSystemThread(&Worker, SYNCHRONIZE, &oa, NULL, NULL, WorkerThread, NULL);
    if (!NT_SUCCESS(st)) {
        OsFree(NtRegistryPath.Buffer);
        return st;
    }
    if (PlatImage.DeviceName != NULL && PlatImage.ControlIoctl != NULL) {
        UNICODE_STRING name;
        PDEVICE_OBJECT dev;
        WDM_EXT *x;

        RtlInitUnicodeString(&name, PlatImage.DeviceName);
        st = IoCreateDevice(Drv, sizeof(*x), &name, FILE_DEVICE_UNKNOWN,
                            FILE_DEVICE_SECURE_OPEN, FALSE, &dev);
        if (!NT_SUCCESS(st)) {
            Unload(Drv);
            return st;
        }
        ControlDevice = dev;
        x = (WDM_EXT *)dev->DeviceExtension;
        x->Nt.Kind = WDM_CONTROL;
        ControlDevice->Flags &= ~DO_DEVICE_INITIALIZING;
    }
    return STATUS_SUCCESS;
}
