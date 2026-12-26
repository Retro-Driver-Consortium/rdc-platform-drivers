/* Legacy I2C transport, logical table and identity requests with a fake I/O manager. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ntdrv.h"
#include "../i2cif_query.h"
#include "i2cctrl.h"

static DEVICE_OBJECT I2cDevice;
static FILE_OBJECT I2cObject, ForeignObject;
static int I2cRefs, I2cTableRefs, Checks, Failures;
static BOOLEAN I2cPresent, Pending;
static IRP Request;
static IO_STACK_LOCATION RequestStack[2];
#define Stack RequestStack[1]
static PLAT_I2C_BUS LogicalTable;
static PLAT_I2C_ACQUIRE_REPLY LogicalReply;
static ULONG LogicalBytes;
static PVOID AcpiOutput;
static PLAT_I2C_ACPI_REPLY AcpiBuffer;
static BOOLEAN OldAcpiProvider, BadAcpiReply;
static int LogicalDrops;
static BOOLEAN RealLogical, LogicalStopping;
static KIRQL LogicalIrql = PASSIVE_LEVEL;
static BOOLEAN LogicalLocked;
extern const PLAT_I2C_BUS fixture_logical;
static IO_STATUS_BLOCK *Result;

static void Check(int ok, const char *what)
{
    Checks++;
    if (!ok) {
        printf("FAIL %s\n", what);
        Failures++;
    }
}

#define IoCompleteRequest TestComplete
#define ObDereferenceObject TestDereference
#define RtlInitUnicodeString TestInitString
#define KeInitializeEvent TestInitEvent
#define KeWaitForSingleObject TestWait

static VOID NTAPI TestComplete(PIRP irp, CCHAR boost) { (void)irp; (void)boost; }
static LONG NTAPI TestDereference(PVOID obj)
{
    Check(obj == &I2cObject && I2cRefs > 0 && !LogicalLocked,
          "drops the lookup file outside the provider lock");
    return --I2cRefs;
}
static VOID NTAPI TestInitString(PUNICODE_STRING dst, PCWSTR text)
{ dst->Buffer = (PWSTR)text; }

static VOID NTAPI TestInitEvent(PKEVENT ev, EVENT_TYPE type, BOOLEAN state)
{ (void)ev; (void)type; (void)state; }
static NTSTATUS NTAPI TestWait(PVOID obj, KWAIT_REASON reason, KPROCESSOR_MODE mode,
                               BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    (void)obj; (void)reason; (void)mode; (void)alertable; (void)timeout;
    return STATUS_SUCCESS;
}

static const PLAT_I2C_CANDIDATE *InventoryRecord;
static const plat_u16 *InventoryTotal;
static const plat_u8 *InventoryComplete, *InventoryFallback;

static void CheckInventoryCanaries(void)
{
    if (InventoryRecord != NULL) {
        PLAT_I2C_CANDIDATE canary;

        memset(&canary, 0xff, sizeof(canary));
        Check(!memcmp(InventoryRecord, &canary, sizeof(canary)) &&
              *InventoryTotal == 123 && *InventoryComplete == 123 &&
              *InventoryFallback == 123, "pageable Inventory outputs untouched while locked");
    }
}

static VOID NTAPI TestInitSpin(PKSPIN_LOCK lock)
{
    *lock = 0;
}
static VOID NTAPI TestTakeSpin(PKSPIN_LOCK lock, PKIRQL old)
{
    (void)lock;
    Check(!LogicalLocked, "logical registry lock taken once");
    LogicalLocked = TRUE;
    CheckInventoryCanaries();
    *old = LogicalIrql;
}
static VOID NTAPI TestDropSpin(PKSPIN_LOCK lock, KIRQL old)
{
    (void)lock;
    (void)old;
    Check(LogicalLocked, "logical registry lock released after acquisition");
    CheckInventoryCanaries();
    LogicalLocked = FALSE;
}
static NTSTATUS NTAPI TestReference(PVOID object, ACCESS_MASK access,
                                    POBJECT_TYPE type, KPROCESSOR_MODE mode)
{
    Check(object == &I2cObject && access == 0 && type == NULL && mode == KernelMode &&
          I2cRefs > 0 && !LogicalLocked, "provider references the lookup file outside its lock");
    I2cRefs++;
    return STATUS_SUCCESS;
}

BOOLEAN NtImageStopping(void) { return LogicalStopping; }
#undef KeInitializeSpinLock
#define KeInitializeSpinLock TestInitSpin
#define KeAcquireSpinLock TestTakeSpin
#define KeReleaseSpinLock TestDropSpin
#define ObReferenceObjectByPointer TestReference
#define KeGetCurrentIrql() LogicalIrql
#include "../i2cif.c"
#include "i2c/nt/i2copen.c"
#undef KeGetCurrentIrql
#include "plat_i2c_validate.c"

NTSTATUS IoGetDeviceObjectPointer(PUNICODE_STRING name, ACCESS_MASK access,
                                  PFILE_OBJECT *file, PDEVICE_OBJECT *device)
{
    (void)access;
    if (wcscmp(name->Buffer, PLAT_I2C_NAME) == 0 && I2cPresent) {
        *file = &I2cObject;
        *device = &I2cDevice;
        I2cRefs++;
        return STATUS_SUCCESS;
    }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

PIRP IoBuildDeviceIoControlRequest(ULONG code, PDEVICE_OBJECT dev, PVOID in,
                                  ULONG inSize, PVOID out, ULONG outSize,
                                  BOOLEAN internal, PKEVENT done, PIO_STATUS_BLOCK ios)
{
    (void)dev; (void)done;
    memset(&Request, 0, sizeof(Request));
    memset(RequestStack, 0, sizeof(RequestStack));
    Request.Tail.Overlay.CurrentStackLocation = &Stack;
    Request.RequestorMode = KernelMode;
    Request.AssociatedIrp.SystemBuffer = out;
    Stack.MajorFunction = internal ? IRP_MJ_INTERNAL_DEVICE_CONTROL : IRP_MJ_DEVICE_CONTROL;
    Stack.Parameters.DeviceIoControl.IoControlCode = code;
    Stack.Parameters.DeviceIoControl.OutputBufferLength = outSize;
    Stack.Parameters.DeviceIoControl.InputBufferLength = inSize;
    if (in != NULL) {
        AcpiOutput = out;
        memset(&AcpiBuffer, 0xff, sizeof(AcpiBuffer));
        memcpy(&AcpiBuffer, in, inSize);
        Request.AssociatedIrp.SystemBuffer = &AcpiBuffer;
    }
    Check(internal, "queries use internal device control");
    Result = ios;
    return &Request;
}

static void TakeI2c(void) { I2cTableRefs++; }
static void DropI2c(void) { I2cTableRefs--; }
static int InventoryI2c(int *controllers, int *candidates, BOOLEAN *fallback)
{ (void)controllers; (void)candidates; (void)fallback; return I2C_OK; }
static int OpenI2c(int c, int candidate, UCHAR a, I2C_TARGET **t, I2C_TARGET_INFO *i)
{ (void)c; (void)candidate; (void)a; (void)t; (void)i; return I2C_NO_TARGET; }
static void CloseI2c(I2C_TARGET *t) { (void)t; }
static int WriteI2c(I2C_TARGET *t, const UCHAR *buf, ULONG len)
{ (void)t; (void)buf; (void)len; return I2C_OK; }
static int ReadI2c(I2C_TARGET *t, BOOLEAN fast, UCHAR *buf, ULONG len)
{ (void)t; (void)fast; (void)buf; (void)len; return I2C_OK; }
static int WriteReadI2c(I2C_TARGET *t, BOOLEAN fast, const UCHAR *w, ULONG wl, UCHAR *r, ULONG rl)
{ (void)t; (void)fast; (void)w; (void)wl; (void)r; (void)rl; return I2C_OK; }
static int EvalI2c(I2C_TARGET *t, I2C_METHOD m, I2C_METHOD_RESULT *r)
{ (void)t; (void)m; (void)r; return I2C_OK; }
static int GpioI2c(I2C_TARGET *t, I2C_GPIO_OP op, BOOLEAN *v)
{ (void)t; (void)op; (void)v; return I2C_NO_TARGET; }
static int PollI2c(I2C_TARGET *t, I2C_POLL_OP op, UCHAR *buf, ULONG len)
{ (void)t; (void)op; (void)buf; (void)len; return I2C_IDLE; }
static int StateI2c(I2C_TARGET *t) { (void)t; return I2C_OK; }

#define TEST_I2C_TABLE { \
    sizeof(I2C_BUS), I2C_BUS_VERSION, TakeI2c, DropI2c, \
    InventoryI2c, OpenI2c, CloseI2c, WriteI2c, ReadI2c, WriteReadI2c, \
    EvalI2c, GpioI2c, PollI2c, StateI2c, CloseI2c \
}

const I2C_BUS I2cControllerBus = TEST_I2C_TABLE;
static I2C_BUS TestI2c = TEST_I2C_TABLE;
#undef TEST_I2C_TABLE

static int Queries, Acquires, NodeQueries, IdentityQueries;

static NTSTATUS ImageQuery(PIRP irp, const I2C_BUS *table)
{
    Queries++;
    return NtI2cQuery(irp, table);
}

static NTSTATUS ImageProviderControl(PIRP irp)
{
    ULONG code = IoGetCurrentIrpStackLocation(irp)->Parameters.DeviceIoControl.IoControlCode;

    if (code == IOCTL_PLAT_I2C_LOGICAL_ACQUIRE) Acquires++;
    if (code == IOCTL_PLAT_I2C_ACPI_NODES) NodeQueries++;
    if (code == IOCTL_PLAT_I2C_ACPI_IDENTITY) IdentityQueries++;
    return NtI2cProviderControl(irp);
}

#define NtI2cQuery ImageQuery
#define NtI2cProviderControl ImageProviderControl
#include "../img_all.c"
#undef NtI2cProviderControl
#undef NtI2cQuery

static int Scans, ControllerInits;
static int ControllerServices, ControllerSuspends, ControllerResumes, ControllerShutdowns, ClockChecks;
void PlatScan(PDRIVER_OBJECT drv, BOOLEAN combined)
{
    Check(drv != NULL && combined, "combined provider retains its scan mode");
    Scans++;
}
void I2cControllerInit(void)
{
    Check(Scans == 1, "provider scans before controller initialization");
    ControllerInits++;
}
void I2cControllerService(void) { ControllerServices++; }
void I2cControllerSuspend(void) { ControllerSuspends++; }
void I2cControllerResume(void) { ControllerResumes++; }
void I2cControllerShutdown(void) { ControllerShutdowns++; }
void NtClockCheck(void) { ClockChecks++; }
void *OsAlloc(ULONG size) { return calloc(1, size); }
void OsFree(void *p) { free(p); }
void UsbMemCpy(void *dst, const void *src, ULONG len) { memcpy(dst, src, len); }
void UsbMemSet(void *dst, int value, ULONG len) { memset(dst, value, len); }

NTSTATUS NTAPI IoCallDriver(PDEVICE_OBJECT dev, PIRP irp)
{
    NTSTATUS status;

    if (dev == &I2cDevice) {
        if (Stack.Parameters.DeviceIoControl.IoControlCode == IOCTL_PLAT_I2C_LOGICAL_ACQUIRE) {
            Check(RequestStack[0].FileObject == &I2cObject && I2cRefs >= 1,
                  "logical request carries its referenced file");
            Check(irp->RequestorMode == KernelMode &&
                  Stack.MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL &&
                  Stack.Parameters.DeviceIoControl.OutputBufferLength == sizeof(LogicalReply),
                  "logical request is kernel internal buffered with the v1 output size");
            if (RealLogical) {
                Stack.FileObject = RequestStack[0].FileObject;
                Stack.DeviceObject = dev;
                status = PlatImage.ControlIoctl(irp);
            } else {
                memcpy(irp->AssociatedIrp.SystemBuffer, &LogicalReply, sizeof(LogicalReply));
                irp->IoStatus.Information = LogicalBytes;
                status = irp->IoStatus.Status = STATUS_SUCCESS;
            }
        } else if (Stack.Parameters.DeviceIoControl.IoControlCode == IOCTL_PLAT_I2C_ACPI_NODES ||
                   Stack.Parameters.DeviceIoControl.IoControlCode == IOCTL_PLAT_I2C_ACPI_IDENTITY) {
            Check(RequestStack[0].FileObject == &I2cObject && I2cRefs >= 1,
                  "ACPI request carries its referenced file");
            if (OldAcpiProvider) {
                status = irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
            } else {
                status = PlatImage.ControlIoctl(irp);
                if (BadAcpiReply) AcpiBuffer.Result = 0x1234;
                if (NT_SUCCESS(status)) memcpy(AcpiOutput, &AcpiBuffer, sizeof(AcpiBuffer));
            }
        } else {
            status = PlatImage.ControlIoctl(irp);
            if (NT_SUCCESS(status)) {
                Check(irp->IoStatus.Information == sizeof(I2cControllerBus) &&
                      !memcmp(irp->AssociatedIrp.SystemBuffer, &I2cControllerBus, sizeof(I2cControllerBus)),
                      "image query returns the controller table");
                memcpy(irp->AssociatedIrp.SystemBuffer, &TestI2c, sizeof(TestI2c));
            }
        }
    } else {
        status = irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    }
    *Result = irp->IoStatus;
    return Pending ? STATUS_PENDING : status;
}

static void PLAT_NT_CALL TestLogicalDrop(const PLAT_I2C_BUS *bus)
{
    Check(bus == LogicalReply.Bus && I2cRefs == 1,
          "Drop receives the returned bus while the lookup file is held");
    LogicalDrops++;
}

#include "tlogical.inc"

static void TestLogicalTransport(void)
{
    const PLAT_I2C_BUS *bus = &LogicalTable;
    int calls;
    extern int fixture_logical_calls;

    LogicalTable = fixture_logical;
    LogicalReply.Size = LogicalBytes = sizeof(LogicalReply);
    LogicalReply.Version = PLAT_I2C_ACQUIRE_VERSION;
    LogicalReply.Bus = &LogicalTable;
    LogicalReply.Drop = TestLogicalDrop;
    Pending = TRUE;
    Check(NtPlatI2cOpen(&bus) && bus == &LogicalTable && I2cRefs == 0 &&
          LogicalDrops == 0, "logical open transfers the reply reference");
    if (bus != NULL) bus->Release(bus);
    calls = fixture_logical_calls;

    LogicalBytes--;
    LogicalReply.Bus = (const PLAT_I2C_BUS *)1;
    Check(!NtPlatI2cOpen(&bus) && bus == NULL && I2cRefs == 0 && LogicalDrops == 0,
          "short success cannot authorize reading reply fields or calling Drop");
    LogicalBytes += 2;
    Check(!NtPlatI2cOpen(&bus) && bus == NULL && I2cRefs == 0 && LogicalDrops == 0,
          "oversized success cannot authorize reading reply fields or calling Drop");
    LogicalBytes--;
    LogicalReply.Size--;
    Check(!NtPlatI2cOpen(&bus) && bus == NULL && I2cRefs == 0 && LogicalDrops == 1,
          "complete reply with bad size is dropped before table access");
    LogicalReply.Size++;
    LogicalReply.Version++;
    Check(!NtPlatI2cOpen(&bus) && bus == NULL && I2cRefs == 0 && LogicalDrops == 2,
          "complete reply with bad version is dropped before table access");
    LogicalReply.Version--;
    LogicalReply.Bus = &LogicalTable;
    LogicalTable.Inventory = NULL;
    Check(!NtPlatI2cOpen(&bus) && bus == NULL && I2cRefs == 0 && LogicalDrops == 3 &&
          fixture_logical_calls == calls, "malformed table is dropped without calling table slots");
    LogicalTable = fixture_logical;
    LogicalReply.Drop = NULL;
    Check(!NtPlatI2cOpen(&bus) && bus == NULL && I2cRefs == 0 && LogicalDrops == 3,
          "reply without required Drop is rejected");
}

static void TestI2cTransport(void)
{
    I2C_BUS opened;
    PFILE_OBJECT file;

    Check(!NtI2cOpen(&opened, &file) && file == NULL, "I2C provider can be absent");
    I2cPresent = TRUE;
    Pending = TRUE;
    Check(NtI2cOpen(&opened, &file) && file == &I2cObject &&
          I2cRefs == 1 && I2cTableRefs == 1, "pending I2C query completes and acquires both references");
    if (file != NULL) NtI2cClose(&opened, file);
    Check(I2cRefs == 0 && I2cTableRefs == 0, "I2C close releases both references");
    TestI2c.Size--;
    Check(!NtI2cOpen(&opened, &file) && file == NULL && I2cRefs == 0 &&
          I2cTableRefs == 0, "I2C transport refuses and releases a smaller table");
    TestI2c.Size++;
    TestI2c.Version++;
    Check(!NtI2cOpen(&opened, &file) && file == NULL && I2cRefs == 0 &&
          I2cTableRefs == 0, "I2C transport refuses and releases another version");
    TestI2c.Version--;

    Request.RequestorMode = UserMode;
    Check(NtI2cQuery(&Request, &TestI2c) == STATUS_INVALID_DEVICE_REQUEST &&
          Request.IoStatus.Information == 0, "I2C provider rejects direct user requests");
    Request.RequestorMode = KernelMode;
    Stack.MajorFunction = IRP_MJ_DEVICE_CONTROL;
    Check(NtI2cQuery(&Request, &TestI2c) == STATUS_INVALID_DEVICE_REQUEST,
          "I2C provider requires an internal query");
    Stack.MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    Stack.Parameters.DeviceIoControl.IoControlCode = IOCTL_PLAT_PAD_QUERY;
    Check(NtI2cQuery(&Request, &TestI2c) == STATUS_INVALID_DEVICE_REQUEST,
          "I2C provider rejects the pad query");
}


int __cdecl main(void)
{
    DRIVER_OBJECT driver = { 0 };

    Check(PlatImage.InputIoctl == NULL && PlatImage.Poll == NULL,
          "combined image exposes only provider control and service");
    Check(PlatImage.DeviceName != NULL && wcscmp(PlatImage.DeviceName, PLAT_I2C_NAME) == 0,
          "image publishes the I2C provider endpoint");
    PlatImage.Init(&driver);
    Check(Scans == 1, "image scans once");
    Check(ControllerInits == 1, "image initializes the controller once");
    if (PlatImage.Service) PlatImage.Service(TRUE);
    Check(ControllerServices == 1 && ClockChecks == 0, "boot services I2C without checking the clock");
    if (PlatImage.Service) PlatImage.Service(FALSE);
    Check(ControllerServices == 2 && ClockChecks == 1, "worker services I2C and checks the clock");
    if (PlatImage.Suspend) PlatImage.Suspend();
    Check(ControllerSuspends == 1, "image suspends the controller");
    if (PlatImage.Resume) PlatImage.Resume();
    Check(ControllerResumes == 1, "image resumes the controller");
    TestI2cTransport();
    TestLogicalTransport();
    TestLogicalProvider();
    TestAcpiProvider();
    Check(Queries > 0 && Acquires > 0 && NodeQueries > 0 && IdentityQueries > 0,
          "image routes table query, logical acquire, ACPI node and identity controls");
    if (PlatImage.Shutdown) PlatImage.Shutdown();
    Check(ControllerShutdowns == 1, "image shuts down the controller");
    printf("%d checks, %d failures\n", Checks, Failures);
    return Failures != 0;
}
