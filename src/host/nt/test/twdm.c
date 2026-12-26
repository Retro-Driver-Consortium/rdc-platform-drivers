/* Real WDM dispatch with deterministic lower stacks and worker scheduling. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../wdm/wdm.h"

#ifndef RTL_NUMBER_OF
#define RTL_NUMBER_OF(a) (sizeof(a) / sizeof((a)[0]))
#endif

#ifndef OBJ_KERNEL_HANDLE
#define OBJ_KERNEL_HANDLE 0x00000200L
#endif

static int Checks, Failures;
#ifdef PLAT_HIDI_WDM
ULONG UsbPollWantMs;             /* that image reads it in the worker */
#endif
static ULONG Now, Inventory, Inits, Passes, Suspends, Resumes, Shutdowns;
static ULONG DeviceSuspends, DeviceResumes, StopCalls, Completions, LowerPnp, LowerCalls;
static KIRQL Irql;
static BOOLEAN LowerFails, LowerD0, UseI2c, MatchRegistry, FastPoll;
static BOOLEAN CreateFails, AttachFails, AllocFails, PropertyFails;
static ULONG NextPower, RemoveWaits, PowerStates, Disconnects, LiveDevices;
static ULONG LowerD3, LowerSystemPower, PowerRequests;
static PDEVICE_OBJECT Fdos[8];
static ULONG NumFdos;
static DRIVER_OBJECT DriverObject;
static DRIVER_EXTENSION Extension;
static PDRIVER_DISPATCH *Dispatch = DriverObject.MajorFunction;
static WDM_ROLE FixtureRoles[2];
static const WDM_ROLE *ImageRoles;
static ULONG Starts;
static PCM_RESOURCE_LIST Given;

static void Check(int ok, const char *what)
{
    Checks++;
    if (!ok) {
        Failures++;
        printf("FAIL %s\n", what);
        fflush(stdout);
    }
}

#undef IoCallDriver
#undef IoCompleteRequest
#undef KeRaiseIrql
#undef KeLowerIrql
#define IoCallDriver FakeCall
#define PoCallDriver FakeCall
#define IoCompleteRequest FakeComplete
#define KeRaiseIrql FakeRaise
#define KeLowerIrql FakeLower
#define KeSetEvent FakeSetEvent
#define KeInitializeEvent FakeInitializeEvent
#define KeWaitForSingleObject FakeWait
#define KeInitializeMutex FakeInitializeMutex
#define KeReleaseMutex FakeReleaseMutex
#define KeGetCurrentThread FakeCurrentThread
#define RtlInitUnicodeString FakeInitString
#define IoCreateDevice FakeCreateDevice
#define IoAttachDeviceToDeviceStack FakeAttach
#define IoDetachDevice FakeDetach
#define IoDeleteDevice FakeDelete
#define IoInitializeRemoveLockEx FakeInitRemove
#define IoAcquireRemoveLockEx FakeAcquireRemove
#define IoReleaseRemoveLockEx FakeReleaseRemove
#define IoReleaseRemoveLockAndWaitEx FakeRemoveWait
#define IoRegisterShutdownNotification FakeRegisterShutdown
#define IoUnregisterShutdownNotification FakeUnregisterShutdown
#define PsCreateSystemThread FakeCreateThread
#define PsTerminateSystemThread FakeTerminateThread
#define ZwWaitForSingleObject FakeWaitHandle
#define ZwClose FakeClose
#define IoAllocateWorkItem FakeAllocWork
#define IoFreeWorkItem FakeFreeWork
#define IoQueueWorkItem FakeQueueWork
#define PoStartNextPowerIrp FakeNextPower
#define PoSetPowerState FakePowerState
#define PoRequestPowerIrp FakeRequestPower

static VOID FakeInitString(PUNICODE_STRING Dst, PCWSTR Src);
static NTSTATUS FakeCall(PDEVICE_OBJECT Dev, PIRP Irp);
static NTSTATUS FakeRequestPower(PDEVICE_OBJECT Dev, UCHAR Minor, POWER_STATE State,
                                 PREQUEST_POWER_COMPLETE Done, PVOID Ctx, PIRP *Irp);
static VOID FakeNextPower(PIRP Irp) { (void)Irp; NextPower++; }
static VOID FakePowerState(PDEVICE_OBJECT Dev, POWER_STATE_TYPE Type, POWER_STATE State)
{ (void)Dev; (void)Type; (void)State; PowerStates++; }
static VOID FakeComplete(PIRP Irp, CCHAR Boost)
{ (void)Irp; (void)Boost; Completions++; }
static VOID FakeRaise(KIRQL New, PKIRQL Old) { *Old = Irql; Irql = New; }
static BOOLEAN WdmLockHeld;
static KMUTEX Lock;
static VOID FakeLower(KIRQL Old) { Irql = Old; }
static LONG FakeSetEvent(PKEVENT Event, KPRIORITY Increment, BOOLEAN Wait)
{
    (void)Increment; (void)Wait;
    return 0;
}
static VOID FakeInitializeEvent(PKEVENT Event, EVENT_TYPE Type, BOOLEAN State)
{ (void)Event; (void)Type; (void)State; }
static NTSTATUS FakeWait(PVOID O, KWAIT_REASON R, KPROCESSOR_MODE M, BOOLEAN A, PLARGE_INTEGER T)
{
    (void)R; (void)M; (void)A; (void)T;
    if (O == &Lock) {
        Check(!WdmLockHeld, "acquires the available WDM mutex");
        WdmLockHeld = TRUE;
    }
    Check(Irql <= APC_LEVEL, "waits run below DISPATCH_LEVEL");
    return STATUS_SUCCESS;
}
static VOID FakeInitializeMutex(PKMUTEX Mutex, ULONG Level)
{ (void)Mutex; (void)Level; }
static LONG FakeReleaseMutex(PKMUTEX Mutex, BOOLEAN Wait)
{
    (void)Wait;
    Check(Mutex == &Lock && WdmLockHeld, "releases the acquired WDM mutex");
    WdmLockHeld = FALSE;
    return 0;
}
static PKTHREAD FakeCurrentThread(void) { return NULL; }

static NTSTATUS FakeCreateDevice(PDRIVER_OBJECT Drv, ULONG Bytes, PUNICODE_STRING Name, DEVICE_TYPE Type,
                                 ULONG Flags, BOOLEAN Exclusive, PDEVICE_OBJECT *Dev)
{
    (void)Name;
    (void)Exclusive;
    if (CreateFails)
        return STATUS_INSUFFICIENT_RESOURCES;
    *Dev = (PDEVICE_OBJECT)calloc(1, sizeof(**Dev));
    (*Dev)->DeviceExtension = calloc(1, Bytes);
    (*Dev)->DriverObject = Drv;
    (*Dev)->DeviceType = Type;
    (*Dev)->Characteristics = Flags;
    (*Dev)->StackSize = 1;
    (*Dev)->Flags = DO_DEVICE_INITIALIZING;
    Fdos[NumFdos++] = *Dev;
    LiveDevices++;
    return STATUS_SUCCESS;
}

static PDEVICE_OBJECT FakeAttach(PDEVICE_OBJECT Fdo, PDEVICE_OBJECT Pdo)
{
    Fdo->StackSize = (CCHAR)(Pdo->StackSize + 1);
    return AttachFails ? NULL : Pdo;
}
static VOID FakeDetach(PDEVICE_OBJECT Dev) { (void)Dev; }
static ULONG ChildDeletes, LiveChildDeletes;

static VOID FakeDelete(PDEVICE_OBJECT Dev)
{
    WDM_EXT *x = (WDM_EXT *)Dev->DeviceExtension;

    if (x != NULL && x->Nt.Kind == WDM_CHILD_PDO) {
        ChildDeletes++;
        if (!x->Gone) LiveChildDeletes++;
    }
    LiveDevices--;
    free(Dev->DeviceExtension);
    free(Dev);
}
static VOID FakeInitRemove(PIO_REMOVE_LOCK L, ULONG T, ULONG M, ULONG W, ULONG Bytes)
{ (void)L; (void)T; (void)M; (void)W; (void)Bytes; }
static NTSTATUS FakeAcquireRemove(PIO_REMOVE_LOCK L, PVOID Tag, PCSTR File, ULONG Line, ULONG Bytes)
{ (void)L; (void)Tag; (void)File; (void)Line; (void)Bytes; return STATUS_SUCCESS; }
static VOID FakeReleaseRemove(PIO_REMOVE_LOCK L, PVOID Tag, ULONG Bytes)
{ (void)L; (void)Tag; (void)Bytes; }
static VOID FakeRemoveWait(PIO_REMOVE_LOCK L, PVOID Tag, ULONG Bytes)
{ (void)L; (void)Tag; (void)Bytes; RemoveWaits++; }
static NTSTATUS FakeRegisterShutdown(PDEVICE_OBJECT Dev)
{ (void)Dev; return STATUS_SUCCESS; }
static VOID FakeUnregisterShutdown(PDEVICE_OBJECT Dev) { (void)Dev; }
static NTSTATUS FakeCreateThread(PHANDLE H, ACCESS_MASK Access, POBJECT_ATTRIBUTES Oa, HANDLE Process,
                                 PCLIENT_ID Id, PKSTART_ROUTINE Fn, PVOID Ctx)
{
    (void)H; (void)Access; (void)Oa; (void)Process; (void)Id; (void)Fn; (void)Ctx;
    return STATUS_SUCCESS;
}
static VOID FakeTerminateThread(NTSTATUS St) { (void)St; }
NTSTATUS FakeWaitHandle(HANDLE H, BOOLEAN A, PLARGE_INTEGER T)
{ (void)H; (void)A; (void)T; return STATUS_SUCCESS; }
static NTSTATUS FakeClose(HANDLE H) { (void)H; return STATUS_SUCCESS; }
static PIO_WORKITEM FakeAllocWork(PDEVICE_OBJECT D) { return (PIO_WORKITEM)D; }
static VOID FakeFreeWork(PIO_WORKITEM W) { (void)W; }
static VOID FakeQueueWork(PIO_WORKITEM W, PIO_WORKITEM_ROUTINE Fn, WORK_QUEUE_TYPE Q, PVOID Ctx)
{ (void)Q; Fn((PDEVICE_OBJECT)W, Ctx); }

static const PLAT_IMAGE *SelectedImage;
#define PlatImage (*SelectedImage)
#define WdmRoles ImageRoles
#include "../wdm/wdmmain.c"
#undef WdmRoles
#undef PlatImage

static BOOLEAN RunService(ULONG now)
{
    BOOLEAN poll;

    WdmLock();
    poll = Service(now);
    WdmUnlock();
    return poll;
}

static NTSTATUS FakeCall(PDEVICE_OBJECT Dev, PIRP Irp)
{
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(Irp);
    PIO_STACK_LOCATION current = IoGetCurrentIrpStackLocation(Irp);
    PIO_COMPLETION_ROUTINE completion = next->CompletionRoutine;
    NTSTATUS st = LowerFails ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;

    LowerCalls++;
    if (current->MajorFunction == IRP_MJ_PNP) {
        LowerPnp++;
    }
    if (current->MajorFunction == IRP_MJ_POWER &&
        current->Parameters.Power.Type == SystemPowerState)
        LowerSystemPower++;
    if (current->MajorFunction == IRP_MJ_POWER &&
        current->Parameters.Power.Type == DevicePowerState &&
        Running && current->MinorFunction == IRP_MN_SET_POWER) {
        if (current->Parameters.Power.State.DeviceState == PowerDeviceD0) {
            LowerD0 = NT_SUCCESS(st);
        } else {
            Check(Paused, "worker paused before lower device powers down");
            LowerD0 = FALSE;
            LowerD3++;
        }
    }
    Irp->IoStatus.Status = st;
    if (completion != NULL)
        completion(Dev, Irp, next->Context);
    return st;
}

static NTSTATUS Send(PDEVICE_OBJECT Dev, UCHAR Major, UCHAR Minor, ULONG PowerType, ULONG State,
                      PCM_RESOURCE_LIST Resources)
{
    IRP irp;
    IO_STACK_LOCATION frames[4];
    CM_RESOURCE_LIST translated;

    memset(&irp, 0, sizeof(irp));
    memset(frames, 0, sizeof(frames));
    irp.Tail.Overlay.CurrentStackLocation = &frames[2];
    irp.CurrentLocation = 3;
    irp.StackCount = 3;
    frames[2].DeviceObject = Dev;
    frames[2].MajorFunction = Major;
    frames[2].MinorFunction = Minor;
    if (Major == IRP_MJ_POWER) {
        frames[2].Parameters.Power.Type = (POWER_STATE_TYPE)PowerType;
        frames[2].Parameters.Power.State.DeviceState = (DEVICE_POWER_STATE)State;
    } else if (Minor == IRP_MN_START_DEVICE) {
        frames[2].Parameters.StartDevice.AllocatedResources = Resources;
        frames[2].Parameters.StartDevice.AllocatedResourcesTranslated = Resources;
        if (UseI2c && Resources != NULL) {
            translated = *Resources;
            translated.List[0].PartialResourceList.PartialDescriptors[0].u.Memory.Start.QuadPart =
                0xC1000000;
            frames[2].Parameters.StartDevice.AllocatedResourcesTranslated = &translated;
        }
    }
    return Dispatch[Major](Dev, &irp);
}

static NTSTATUS FakeRequestPower(PDEVICE_OBJECT Dev, UCHAR Minor, POWER_STATE State,
                                 PREQUEST_POWER_COMPLETE Done, PVOID Ctx, PIRP *Irp)
{
    IO_STATUS_BLOCK status = { STATUS_SUCCESS };
    ULONG i;

    (void)Irp;
    PowerRequests++;
    for (i = 0; i < NumFdos; i++) {
        WDM_EXT *x = Fdos[i] != NULL ? (WDM_EXT *)Fdos[i]->DeviceExtension : NULL;
        if (x != NULL && x->Pdo == Dev) {
            Send(Fdos[i], IRP_MJ_POWER, Minor, DevicePowerState, State.DeviceState, NULL);
            Done(Dev, Minor, State, Ctx, &status);
            return STATUS_PENDING;
        }
    }
    return STATUS_NO_SUCH_DEVICE;
}

KEVENT NtWorkerEvent;
PKTHREAD NtWorkerThread;
UNICODE_STRING NtRegistryPath;
ULONG UsbDebugLevel;
void NtOsInit(PUNICODE_STRING Path, const WCHAR *Name) { (void)Path; (void)Name; }
ULONG OsGetConfig(const char *Name, ULONG Default) { (void)Name; return Default; }
void OsWakeWorker(void) {}
ULONG OsTimeMs(void) { return Now; }
void *OsAlloc(ULONG Size) { return AllocFails ? NULL : calloc(1, Size); }
void OsFree(void *Ptr) { free(Ptr); }
void UsbLog(ULONG Level, const char *Fmt, ...)
{
    (void)Level; (void)Fmt;
}
void NtInputInitPort(PDEVICE_OBJECT Dev, NT_PORT_STATE *Port)
{ ((NT_EXT *)Dev->DeviceExtension)->InputPort = Port; }
void NtInputDisconnect(ULONG Kind, PDEVICE_OBJECT Dev) { (void)Kind; (void)Dev; Disconnects++; }
void NtInputEnable(ULONG Kind, BOOLEAN Enable, PDEVICE_OBJECT Dev)
{ (void)Kind; (void)Enable; (void)Dev; }

NTSTATUS RegistryPdoRole(PDEVICE_OBJECT Pdo, const WDM_ROLE **Matched);

ULONG WdmCandidateCount(void)
{
    return Inventory;
}
NTSTATUS WdmPdoRole(PDEVICE_OBJECT Pdo, const WDM_ROLE **Matched)
{
    if (UseI2c || MatchRegistry)
        return RegistryPdoRole(Pdo, Matched);
    *Matched = Pdo->DeviceType == FILE_DEVICE_MOUSE ? FixtureRoles : NULL;
    return *Matched != NULL ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}


#undef ExAllocatePoolWithTag
#undef ExFreePool
#undef ObDereferenceObject
#undef ObReferenceObject
#define ExAllocatePoolWithTag FakePool
#define ExFreePool FakeFree
#define ObDereferenceObject FakeDeref
#define ObReferenceObject FakeRef
#define IoInvalidateDeviceRelations FakeInvalidate
#define RtlEqualUnicodeString FakeEqualString

static LONG References;
static ULONG Invalidations;

static PVOID FakePool(POOL_TYPE Type, SIZE_T Size, ULONG Tag)
{ (void)Type; (void)Tag; return calloc(1, Size); }
static VOID FakeFree(PVOID P) { free(P); }
static VOID FakeRef(PVOID Object) { (void)Object; References++; }
static VOID FakeDeref(PVOID Object) { (void)Object; References--; }
static VOID FakeInvalidate(PDEVICE_OBJECT Dev, DEVICE_RELATION_TYPE Type)
{ (void)Dev; Check(Type == BusRelations, "bus invalidates its child relations"); Invalidations++; }
static VOID FakeInitString(PUNICODE_STRING Dst, PCWSTR Src)
{
    Dst->Buffer = (PWSTR)Src;
    Dst->Length = (USHORT)(2 * wcslen(Src));
    Dst->MaximumLength = (USHORT)(Dst->Length + 2);
}
static BOOLEAN FakeEqualString(PUNICODE_STRING A, PUNICODE_STRING B, BOOLEAN IgnoreCase)
{
    ULONG n = A->Length / sizeof(WCHAR);
    if (A->Length != B->Length)
        return FALSE;
    return (BOOLEAN)((IgnoreCase ? _wcsnicmp(A->Buffer, B->Buffer, n) : wcsncmp(A->Buffer, B->Buffer, n)) == 0);
}

#include "../wdm/wdmbus.c"


#define IoGetDeviceProperty FakeDeviceProperty
#define ZwOpenKey FakeOpenKey
#define ZwEnumerateKey FakeEnumerateKey
#define ZwQueryValueKey FakeQueryValueKey

static const WCHAR MouseIds[] = L"*PNP0F13\0";
static const WCHAR I2cIds[] = L"ACPI\\INT33C2\0";

static NTSTATUS FakeDeviceProperty(PDEVICE_OBJECT Dev, DEVICE_REGISTRY_PROPERTY Property,
                                   ULONG Size, PVOID Data, PULONG Length)
{
    if (UseI2c && Property == DevicePropertyHardwareID) {
        const WCHAR *id = L"ACPI\\INT33C2";

        if (Dev->DriverObject == &DriverObject)
            id = ((WDM_EXT *)Dev->DeviceExtension)->ChildId;
        *Length = (ULONG)((wcslen(id) + 1) * sizeof(WCHAR));
        if (Size < *Length) return STATUS_BUFFER_TOO_SMALL;
        memcpy(Data, id, *Length);
        return STATUS_SUCCESS;
    }
    if (Property != DevicePropertyCompatibleIDs || (Dev != NULL && Dev->DeviceType != FILE_DEVICE_MOUSE))
        return STATUS_OBJECT_NAME_NOT_FOUND;
    *Length = sizeof(MouseIds);
    if (Size < *Length)
        return STATUS_BUFFER_TOO_SMALL;
    if (PropertyFails)
        return STATUS_UNSUCCESSFUL;
    memcpy(Data, MouseIds, *Length);
    return STATUS_SUCCESS;
}

static NTSTATUS FakeOpenKey(PHANDLE Key, ACCESS_MASK Access, POBJECT_ATTRIBUTES Attr)
{
    HANDLE parent = Attr->RootDirectory;
    WCHAR first = Attr->ObjectName->Buffer[0];

    (void)Access;
    if (parent == NULL)
        *Key = (HANDLE)1;
    else if (parent == (HANDLE)1 && first == L'A')
        *Key = (HANDLE)2;
    else if (parent == (HANDLE)2)
        *Key = (HANDLE)3;
    else if (parent == (HANDLE)3)
        *Key = (HANDLE)(4 + first - L'0');
    else
        return STATUS_OBJECT_NAME_NOT_FOUND;
    return STATUS_SUCCESS;
}

static NTSTATUS FakeEnumerateKey(HANDLE Key, ULONG Index, KEY_INFORMATION_CLASS Class,
                                 PVOID Data, ULONG Size, PULONG Length)
{
    PKEY_BASIC_INFORMATION info = (PKEY_BASIC_INFORMATION)Data;

    (void)Class;
    (void)Size;
    if (Index >= (Key == (HANDLE)2 ? 1UL : 4UL))
        return STATUS_NO_MORE_ENTRIES;
    info->NameLength = sizeof(WCHAR);
    info->Name[0] = (WCHAR)(L'0' + Index);
    *Length = sizeof(*info);
    return STATUS_SUCCESS;
}

static NTSTATUS FakeQueryValueKey(HANDLE Key, PUNICODE_STRING Name, KEY_VALUE_INFORMATION_CLASS Class,
                                  PVOID Data, ULONG Size, PULONG Length)
{
    PKEY_VALUE_PARTIAL_INFORMATION value = (PKEY_VALUE_PARTIAL_INFORMATION)Data;
    static const WCHAR ours[] = L"PLATI2C";
    static const WCHAR foreign[] = L"plati2cextra";
    static const WCHAR filter[] = L"other\0fixture\0";
    static const WCHAR otherFilter[] = L"fixtureextra\0";
    const WCHAR *source = UseI2c ? I2cIds : MouseIds;
    ULONG bytes = UseI2c ? sizeof(I2cIds) : sizeof(MouseIds);
    ULONG type = REG_MULTI_SZ;

    (void)Class;
    (void)Size;
    if (Name->Buffer[0] == L'S' && UseI2c) {
        if (Key == (HANDLE)5) return STATUS_OBJECT_NAME_NOT_FOUND;
        source = Key == (HANDLE)6 ? foreign : ours;
        bytes = Key == (HANDLE)6 ? sizeof(foreign) : sizeof(ours);
        type = Key == (HANDLE)7 ? REG_MULTI_SZ : REG_SZ;
    } else if (Name->Buffer[0] == L'U') {
        if (Key == (HANDLE)5) return STATUS_OBJECT_NAME_NOT_FOUND;
        source = Key == (HANDLE)6 ? otherFilter : filter;
        bytes = Key == (HANDLE)6 ? sizeof(otherFilter) : sizeof(filter);
    }
    value->Type = type;
    value->DataLength = bytes;
    memcpy(value->Data, source, bytes);
    *Length = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + bytes;
    return STATUS_SUCCESS;
}

extern const WCHAR *const I2cEnumerators[];
#define WdmEnumerators I2cEnumerators
#define WdmCandidateCount RegistryCandidateCount
#define WdmPdoRole RegistryPdoRole
#define PlatImage (*SelectedImage)
#define WdmRoles ImageRoles
#include "../wdm/wdmids.c"
#undef WdmRoles
#undef PlatImage
#undef WdmCandidateCount
#undef WdmEnumerators
#undef WdmPdoRole

static NTSTATUS OnStart(WDM_EXT *X)
{
    Starts++;
    if (Given != NULL) {
        Check(X->Raw != Given && X->Translated != Given, "resources survive the start IRP");
        Check(X->Raw->List[0].PartialResourceList.PartialDescriptors[0].u.Port.Length == 8 &&
              X->Translated->List[0].PartialResourceList.PartialDescriptors[0].u.Port.Length == 8,
              "raw and translated descriptors were copied");
    }
    return STATUS_SUCCESS;
}

static void OnStop(WDM_EXT *X) { (void)X; StopCalls++; }
static void SuspendDevice(WDM_EXT *X)
{ Check(X->Sleeping, "suspend only that devnode"); DeviceSuspends++; }
static void ResumeDevice(WDM_EXT *X)
{ Check(!X->Sleeping, "resume after the devnode returns to D0"); DeviceResumes++; }
static void OnInit(PDRIVER_OBJECT Drv)
{ Check(Drv == &DriverObject, "shared image receives its driver object"); Inits++; }
static void OnService(BOOLEAN Boot) { (void)Boot; Passes++; }
static void OnSuspend(void) { Suspends++; }
static void OnResume(void) { Resumes++; }
static void OnShutdown(void) { Shutdowns++; }

static BOOLEAN OnPoll(void) { return FastPoll; }

static const PLAT_IMAGE FixtureImage = {
    "test", "0", L"fixture", NULL, NULL, OnInit, OnService, OnPoll,
    OnSuspend, OnResume, OnShutdown, NULL, NULL
};


static void Setup(ULONG Kind)
{
    WDM_ROLE *role = FixtureRoles;

    memset(&DriverObject, 0, sizeof(DriverObject));
    memset(role, 0, sizeof(*role));
    DriverObject.DriverExtension = &Extension;
    role->Id = MouseIds;
    role->Kind = Kind;
    ImageRoles = FixtureRoles;
    role->Start = OnStart;
    role->Stop = OnStop;
    role->Suspend = SuspendDevice;
    role->Resume = ResumeDevice;
    SelectedImage = &FixtureImage;
    UseI2c = LowerD0 = LowerFails = MatchRegistry = FastPoll = FALSE;
    NextPower = RemoveWaits = PowerStates = Disconnects = 0;
    References = 0;
    Invalidations = 0;
    LowerD3 = LowerSystemPower = PowerRequests = 0;
    Now = FirstStart = Attached = Started = Sleeping = Queries = 0;
    NumFdos = LowerPnp = Completions = 0;
    Inventory = 2;
    Inits = Passes = Suspends = Resumes = Shutdowns = Starts = 0;
    DeviceSuspends = DeviceResumes = StopCalls = 0;
    Barrier = Running = Paused = Stopping = RestartRequired = ShutdownNotified = FALSE;
    Check(NT_SUCCESS(DriverEntry(&DriverObject, NULL)), "DriverEntry");
}

static PDEVICE_OBJECT Add(PDEVICE_OBJECT Pdo)
{
    Pdo->DeviceType = FILE_DEVICE_MOUSE;
    Pdo->StackSize = 1;
    Check(NT_SUCCESS(Extension.AddDevice(&DriverObject, Pdo)), "AddDevice attaches for the matching role");
    Check((Fdos[NumFdos - 1]->Flags & DO_DEVICE_INITIALIZING) == 0, "filter is published");
    return Fdos[NumFdos - 1];
}

static void Remove(PDEVICE_OBJECT Fdo)
{
    ULONG waits = RemoveWaits;
    BOOLEAN isPdo = ((NT_EXT *)Fdo->DeviceExtension)->Kind == WDM_CHILD_PDO;

    Send(Fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE, 0, 0, NULL);
    if (!isPdo)
        Check(RemoveWaits == waits + 1, "FDO remove waits for the remove lock");
}


static void ChildIrp(PIRP Irp, PIO_STACK_LOCATION Stack, UCHAR Minor)
{
    memset(Irp, 0, sizeof(*Irp));
    memset(Stack, 0, 3 * sizeof(*Stack));
    Irp->Tail.Overlay.CurrentStackLocation = Stack + 1;
    Irp->CurrentLocation = 2;
    Stack[1].MajorFunction = IRP_MJ_PNP;
    Stack[1].MinorFunction = Minor;
}

static void CheckOrderlyRemoval(PDEVICE_OBJECT Parent, PDEVICE_OBJECT *Children, ULONG Count, ULONG Unreported)
{
    LONG refs = References;
    ULONG i, live = LiveDevices, invalidations = Invalidations;

    Check(Send(Parent, IRP_MJ_PNP, IRP_MN_QUERY_REMOVE_DEVICE, 0, 0, NULL) == STATUS_SUCCESS,
          "idle bus accepts orderly QUERY_REMOVE");
    for (i = 0; i < Count; i++) {
        Check(Send(Children[i], IRP_MJ_PNP, IRP_MN_QUERY_REMOVE_DEVICE, 0, 0, NULL) == STATUS_SUCCESS,
              "child accepts orderly QUERY_REMOVE");
        Remove(Children[i]);
    }
    Check(References == refs && LiveDevices == live, "child REMOVE keeps PDOs on the orderly path");
    Remove(Parent);
    Check(References == refs - (LONG)(Count + Unreported) && LiveDevices == live - Count - Unreported - 1 &&
          Invalidations == invalidations, "parent REMOVE deletes every child without invalidating relations");
}

static void CheckChildren(BOOLEAN Surprise)
{
    DEVICE_OBJECT pdo = { 0 };
    PDEVICE_OBJECT parent, kbd, mouse, children[2], unreported;
    PDEVICE_RELATIONS rel;
    IO_STACK_LOCATION stack[3];
    IRP irp;
    ULONG i;
    NTSTATUS st;

    Setup(WDM_BUS);
    parent = Add(&pdo);
    st = WdmCreateChild((WDM_EXT *)parent->DeviceExtension, L"PLATTEST\\Keyboard",
                        FILE_DEVICE_KEYBOARD, &kbd);
    Check(NT_SUCCESS(st), "bus creates a keyboard child");
    Check(NT_SUCCESS(st) && (kbd->Characteristics & FILE_AUTOGENERATED_DEVICE_NAME) != 0,
          "keyboard PDO requests an autogenerated name");
    st = WdmCreateChild((WDM_EXT *)parent->DeviceExtension, L"PLATTEST\\Mouse",
                        FILE_DEVICE_MOUSE, &mouse);
    Check(NT_SUCCESS(st) && Invalidations == 2 && References == 2, "bus creates an independent mouse child");
    Check(NT_SUCCESS(st) && (mouse->Characteristics & FILE_AUTOGENERATED_DEVICE_NAME) != 0,
          "mouse PDO requests an autogenerated name");
    ChildIrp(&irp, stack, IRP_MN_QUERY_DEVICE_RELATIONS);
    stack[1].Parameters.QueryDeviceRelations.Type = BusRelations;
    Check(NT_SUCCESS(Dispatch[IRP_MJ_PNP](parent, &irp)), "bus relations reach the lower stack");
    rel = (PDEVICE_RELATIONS)irp.IoStatus.Information;
    Check(rel != NULL && rel->Count == 2 && rel->Objects[0] == kbd && rel->Objects[1] == mouse,
          "bus relations expose both children");
    for (i = 0; i < rel->Count; i++)
        FakeDeref(rel->Objects[i]);
    FakeFree(rel);

    ChildIrp(&irp, stack, IRP_MN_QUERY_ID);
    stack[1].Parameters.QueryId.IdType = BusQueryHardwareIDs;
    Check(NT_SUCCESS(Dispatch[IRP_MJ_PNP](kbd, &irp)) && irp.IoStatus.Information &&
          memcmp((PVOID)irp.IoStatus.Information, L"PLATTEST\\Keyboard\0",
                 sizeof(L"PLATTEST\\Keyboard\0")) == 0, "keyboard reports its private hardware ID");
    FakeFree((PVOID)irp.IoStatus.Information);
    stack[1].Parameters.QueryId.IdType = BusQueryCompatibleIDs;
    Check(NT_SUCCESS(Dispatch[IRP_MJ_PNP](mouse, &irp)) && irp.IoStatus.Information == 0,
          "mouse PDO exposes no compatible IDs");

    if (!Surprise) {
        Check(NT_SUCCESS(WdmCreateChild((WDM_EXT *)parent->DeviceExtension, L"PLATTEST\\Unreported",
                                      FILE_DEVICE_MOUSE, &unreported)), "bus creates an unreported child");
        children[0] = kbd;
        children[1] = mouse;
        CheckOrderlyRemoval(parent, children, RTL_NUMBER_OF(children), 1);
        return;
    }
    Send(parent, IRP_MJ_PNP, IRP_MN_SURPRISE_REMOVAL, 0, 0, NULL);
    Check(Invalidations == 3 && References == 2, "reported children live until their remove IRPs");
    Remove(kbd);
    Remove(mouse);
    Check(References == 0, "removing both children releases the parent references");
    Remove(parent);
}


#include "twdmi2c.inc"

static void CheckFilterRegistration(void)
{
    DEVICE_OBJECT pdo = { 0 };
    const WDM_ROLE *matched;
    PDEVICE_OBJECT dev;
    WDM_EXT *x;

    Setup(WDM_FILTER);
    MatchRegistry = TRUE;
    pdo.DeviceType = FILE_DEVICE_MOUSE;
    Check(RegistryPdoRole(&pdo, &matched) == STATUS_SUCCESS && matched == FixtureRoles,
          "filter matches a compatible ID when HardwareID is absent");
    PropertyFails = TRUE;
    Check(Extension.AddDevice(&DriverObject, &pdo) == STATUS_SUCCESS && NumFdos == 0,
          "filter AddDevice skips a property read failure");
    PropertyFails = FALSE;
    AllocFails = TRUE;
    Check(Extension.AddDevice(&DriverObject, &pdo) == STATUS_SUCCESS && NumFdos == 0,
          "filter AddDevice skips an ID allocation failure");
    AllocFails = FALSE;
    CreateFails = TRUE;
    Check(Extension.AddDevice(&DriverObject, &pdo) == STATUS_SUCCESS && NumFdos == 0,
          "filter AddDevice skips a device creation failure");
    CreateFails = FALSE;
    AttachFails = TRUE;
    Check(Extension.AddDevice(&DriverObject, &pdo) == STATUS_SUCCESS && LiveDevices == 0 && !Attached,
          "filter AddDevice deletes the unattached FDO");
    AttachFails = FALSE;

    dev = Add(&pdo);
    x = dev->DeviceExtension;
    Inventory = 1;
    Send(dev, IRP_MJ_PNP, IRP_MN_START_DEVICE, 0, 0, NULL);
    Check(!RunService(Now) && Running, "an idle filter does not request fast polling");
    FastPoll = TRUE;
    Check(RunService(Now), "a running filter can request fast polling");
    Send(dev, IRP_MJ_POWER, IRP_MN_SET_POWER, DevicePowerState, PowerDeviceD3, NULL);
    Check(NextPower == 1 && PowerStates == 0 && x->Sleeping && !RunService(Now),
          "filter D3 pauses polling and forwards power without publishing a state");
    Send(dev, IRP_MJ_POWER, IRP_MN_SET_POWER, DevicePowerState, PowerDeviceD0, NULL);
    Check(NextPower == 2 && PowerStates == 0 && RunService(Now),
          "filter D0 resumes polling and forwards power without publishing a state");
    WdmLock();
    x->Gone = TRUE;
    DeviceSleep(x);
    Check(!x->Sleeping && !Sleeping && !Paused, "a departing devnode cannot enter sleep");
    x->Gone = FALSE;
    WdmUnlock();
    Remove(dev);
    Check(!LiveDevices, "filter teardown releases the FDO");
}

int __cdecl main(void)
{
    DEVICE_OBJECT pdo1 = { 0 }, pdo2 = { 0 }, foreign = { 0 };
    PDEVICE_OBJECT a, b;
    CM_RESOURCE_LIST list = { 0 };
    ULONG before;
    WDM_EXT *x;

    Setup(WDM_FILTER);
    Check(WdmFindRole(L"bogus\0*pnp0f13\0", sizeof(L"bogus\0*pnp0f13\0")) == FixtureRoles &&
          WdmFindRole(L"*PNP0F13", sizeof(L"*PNP0F13") - sizeof(WCHAR)) == NULL,
          "registry matching handles later IDs, case and missing terminators");
    Check(RegistryCandidateCount() == 2, "filter inventory requires the exact service in UpperFilters");
    Check(Extension.AddDevice(&DriverObject, &foreign) == STATUS_SUCCESS && NumFdos == 0,
          "filter AddDevice succeeds without creating a device for an unmatched PDO");
    a = Add(&pdo1);
    b = Add(&pdo2);
    list.Count = list.List[0].PartialResourceList.Count = 1;
    list.List[0].PartialResourceList.PartialDescriptors[0].Type = CmResourceTypePort;
    list.List[0].PartialResourceList.PartialDescriptors[0].u.Port.Length = 8;
    Given = &list;
    Check(NT_SUCCESS(Send(a, IRP_MJ_PNP, IRP_MN_START_DEVICE, 0, 0, &list)), "first start");
    Given = NULL;
    RunService(Now);
    Check(Starts == 1 && Inits == 0, "first start waits for the other attached devnode");
    LowerFails = TRUE;
    Check(!NT_SUCCESS(Send(b, IRP_MJ_PNP, IRP_MN_START_DEVICE, 0, 0, NULL)),
          "failed lower start does not enter the barrier");
    LowerFails = FALSE;
    Check(NT_SUCCESS(Send(b, IRP_MJ_PNP, IRP_MN_START_DEVICE, 0, 0, NULL)), "second start");
    RunService(Now);
    Check(Inits == 1 && Passes == 1, "all matching devices start the image immediately");
    before = LowerPnp;
    Check(Send(a, IRP_MJ_PNP, IRP_MN_QUERY_STOP_DEVICE, 0, 0, NULL) == STATUS_DEVICE_BUSY &&
          Send(a, IRP_MJ_PNP, IRP_MN_QUERY_REMOVE_DEVICE, 0, 0, NULL) == STATUS_DEVICE_BUSY &&
          LowerPnp == before, "query stop and query remove are refused above i8042prt");
    Check(Send(a, IRP_MJ_POWER, IRP_MN_SET_POWER, SystemPowerState, PowerSystemSleeping3, NULL) == STATUS_SUCCESS &&
          Suspends == 0, "PS/2 system power passes to the owner");
    Send(a, IRP_MJ_POWER, IRP_MN_SET_POWER, DevicePowerState, PowerDeviceD3, NULL);
    Send(b, IRP_MJ_POWER, IRP_MN_SET_POWER, DevicePowerState, PowerDeviceD3, NULL);
    RunService(Now);
    Check(Suspends == 1 && DeviceSuspends == 2 && Passes == 1, "one image suspend, two device suspends");
    LowerFails = TRUE;
    Send(a, IRP_MJ_POWER, IRP_MN_SET_POWER, DevicePowerState, PowerDeviceD0, NULL);
    LowerFails = FALSE;
    Check(DeviceResumes == 0, "a failed lower D0 leaves the device suspended");
    Send(a, IRP_MJ_POWER, IRP_MN_SET_POWER, DevicePowerState, PowerDeviceD0, NULL);
    RunService(Now);
    Check(DeviceResumes == 1 && Resumes == 0 && Passes == 1, "first D0 resumes its device only");
    Send(b, IRP_MJ_POWER, IRP_MN_SET_POWER, DevicePowerState, PowerDeviceD0, NULL);
    RunService(Now);
    Check(DeviceResumes == 2 && Resumes == 1 && Passes == 2, "worker resumes after the last D0");
    LowerFails = TRUE;
    Send(b, IRP_MJ_POWER, IRP_MN_SET_POWER, DevicePowerState, PowerDeviceD3, NULL);
    LowerFails = FALSE;
    Check(DeviceResumes == 3 && Resumes == 2 && Sleeping == 0, "failed sleep restores the previously powered device");
    Send(a, IRP_MJ_PNP, IRP_MN_SURPRISE_REMOVAL, 0, 0, NULL);
    RunService(Now);
    Check(Shutdowns == 1 && StopCalls == 1 && Passes == 2 && RestartRequired,
          "surprise removal stops module and worker service");
    Remove(a);
    Remove(b);
    Check(Shutdowns == 1 && StopCalls == 2, "final removal releases both stacks once");

    Setup(WDM_FUNCTION);
    Check(Extension.AddDevice(&DriverObject, &foreign) == STATUS_NO_SUCH_DEVICE && NumFdos == 0,
          "function image reports an unmatched PDO as an error");
    a = Add(&pdo1);
    LowerFails = TRUE;
    Check(Send(a, IRP_MJ_PNP, IRP_MN_QUERY_REMOVE_DEVICE, 0, 0, NULL) == STATUS_UNSUCCESSFUL &&
          Queries == 0 && !((WDM_EXT *)a->DeviceExtension)->QueryPending,
          "failed lower query releases the start barrier reservation");
    LowerFails = FALSE;
    Now = 0xFFFFFF00UL;
    Send(a, IRP_MJ_PNP, IRP_MN_START_DEVICE, 0, 0, NULL);
    Now += 29999;
    RunService(Now);
    Check(Inits == 0, "a matching devnode without AddDevice still holds the barrier");
    Now++;
    RunService(Now);
    Check(Inits == 1 && Passes == 1, "deadline starts with the available device across clock wrap");
    b = Add(&pdo2);
    Send(b, IRP_MJ_PNP, IRP_MN_START_DEVICE, 0, 0, NULL);
    x = (WDM_EXT *)b->DeviceExtension;
    Check(x->Started && !x->Active && Starts == 1, "late device is deferred until reboot");
    Send(a, IRP_MJ_POWER, IRP_MN_SET_POWER, SystemPowerState, PowerSystemSleeping3, NULL);
    Check(Suspends == 1 && DeviceSuspends == 1 && Paused, "function policy requests device D3");
    Send(a, IRP_MJ_POWER, IRP_MN_SET_POWER, SystemPowerState, PowerSystemWorking, NULL);
    Check(DeviceResumes == 1 && Resumes == 1 && !Paused, "function policy requests device D0");
    Remove(b);
    Remove(a);

#ifdef PLAT_HIDI_WDM
    /* The HID over I2C image serves a device started after the image. */
    Setup(WDM_BUS);
    a = Add(&pdo1);
    Send(a, IRP_MJ_PNP, IRP_MN_START_DEVICE, 0, 0, NULL);
    Now += 30000;
    RunService(Now);
    Check(Inits == 1 && Starts == 1, "the image starts with the first device");
    b = Add(&pdo2);
    Send(b, IRP_MJ_PNP, IRP_MN_START_DEVICE, 0, 0, NULL);
    x = (WDM_EXT *)b->DeviceExtension;
    Check(x->Started && x->Active && x->RoleStarted && Starts == 2,
          "a device started later is served like the first");
    Remove(b);
    Remove(a);
#endif

    Setup(WDM_FILTER);
    Inventory = 1;
    a = Add(&pdo1);
    Send(a, IRP_MJ_PNP, IRP_MN_START_DEVICE, 0, 0, NULL);
    Check(NT_SUCCESS(Send(a, IRP_MJ_PNP, IRP_MN_QUERY_STOP_DEVICE, 0, 0, NULL)),
          "query can succeed before the image starts");
    RunService(Now);
    Check(Inits == 0, "successful query reserves the stop before module init");
    Send(a, IRP_MJ_PNP, IRP_MN_CANCEL_STOP_DEVICE, 0, 0, NULL);
    RunService(Now);
    Check(Inits == 1, "cancel-stop releases the start barrier");
    Remove(a);
    CheckFilterRegistration();
    CheckChildren(TRUE);
    CheckChildren(FALSE);
    CheckGpioClaims();
    CheckI2cStart(FALSE, FALSE, FALSE);
    CheckI2cStart(TRUE, FALSE, FALSE);
    CheckI2cStart(TRUE, TRUE, FALSE);
    CheckI2cStart(TRUE, FALSE, TRUE);
    Check(ChildDeletes && !LiveChildDeletes, "a deleted child PDO is marked gone first");
    printf("twdm: %d checks, %d failures\n", Checks, Failures);
    return Failures != 0;
}
