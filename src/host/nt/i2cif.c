/* Kernel-only native and logical queries for the named I2C endpoint. */
#include "ntdrv.h"
#include "i2cif_query.h"

NTSTATUS NtI2cQuery(PIRP Irp, const I2C_BUS *Table)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;

    Irp->IoStatus.Information = 0;
    if (Irp->RequestorMode == KernelMode &&
        stack->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL &&
        stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_PLAT_I2C_QUERY) {
        ULONG size = stack->Parameters.DeviceIoControl.OutputBufferLength;

        /* Return a prefix to an older client. It checks version and size. */
        if (size >= FIELD_OFFSET(I2C_BUS, Reference) && Irp->AssociatedIrp.SystemBuffer != NULL) {
            if (size > Table->Size) size = Table->Size;
            RtlCopyMemory(Irp->AssociatedIrp.SystemBuffer, Table, size);
            Irp->IoStatus.Information = size;
            status = STATUS_SUCCESS;
        } else {
            status = STATUS_BUFFER_TOO_SMALL;
        }
    }
    Irp->IoStatus.Status = status;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return status;
}

#ifndef USB_WDM
#include "../../common/acpiident/acpi_ident_types.h"
#define BINDING_COUNT 16

typedef struct {
    PLAT_I2C_BUS Bus;
    PFILE_OBJECT File;
    ULONG References, Generation, Issued;
} LOGICAL_BINDING;

static KSPIN_LOCK LogicalLock;
static LOGICAL_BINDING *Bindings[BINDING_COUNT];
static ULONG Generation;
static BOOLEAN SnapshotReady, SnapshotComplete;
static ULONG SnapshotCount;
static NT_I2C_INVENTORY_ROW *Snapshot;
static const struct acpi_ident_entry *IdentityEntries;
static USHORT IdentityTotal;
static UCHAR IdentityComplete;

void NtI2cLogicalInit(void)
{
    KeInitializeSpinLock(&LogicalLock);
}

ULONG NtI2cInvalidate(void)
{
    NT_I2C_INVENTORY_ROW *old;
    ULONG generation;
    KIRQL irql;

    KeAcquireSpinLock(&LogicalLock, &irql);
    SnapshotReady = FALSE;
    old = Snapshot;
    Snapshot = NULL;
    /* Do not wrap into an epoch an old binding may still hold. */
    if (Generation != MAXULONG) Generation++;
    generation = Generation;
    KeReleaseSpinLock(&LogicalLock, irql);
    OsFree(old);
    return generation;
}

void NtI2cPublish(ULONG Epoch, NT_I2C_INVENTORY_ROW *Records, ULONG Count, BOOLEAN Complete)
{
    KIRQL irql;

    KeAcquireSpinLock(&LogicalLock, &irql);
    if (Epoch == Generation && Epoch != MAXULONG && !SnapshotReady && !NtImageStopping()) {
        Snapshot = Records;
        SnapshotCount = Count;
        SnapshotComplete = Complete;
        SnapshotReady = TRUE;
        Records = NULL;
    }
    KeReleaseSpinLock(&LogicalLock, irql);
    OsFree(Records);
}

/* The supplied pointer is a key. Only registry-owned objects are read. */
static unsigned FindBinding(const PLAT_I2C_BUS *Bus)
{
    unsigned i;

    for (i = 0; i < BINDING_COUNT; i++)
        if (Bindings[i] != NULL && Bus == &Bindings[i]->Bus) break;
    return i;
}

static void PLAT_CALL LogicalReference(const PLAT_I2C_BUS *Bus)
{
    KIRQL irql;
    unsigned i;

    KeAcquireSpinLock(&LogicalLock, &irql);
    i = FindBinding(Bus);
    if (i < BINDING_COUNT) Bindings[i]->References++;
    KeReleaseSpinLock(&LogicalLock, irql);
}

static void PLAT_CALL LogicalRelease(const PLAT_I2C_BUS *Bus)
{
    KIRQL irql;
    unsigned i;
    LOGICAL_BINDING *retired = NULL;

    KeAcquireSpinLock(&LogicalLock, &irql);
    i = FindBinding(Bus);
    if (i < BINDING_COUNT && --Bindings[i]->References == 0) {
        retired = Bindings[i];
        Bindings[i] = NULL;
    }
    KeReleaseSpinLock(&LogicalLock, irql);
    if (retired != NULL) {
        PFILE_OBJECT file = retired->File;
        OsFree(retired);
        ObDereferenceObject(file);
    }
}

static void PLAT_NT_CALL LogicalDrop(const PLAT_I2C_BUS *Bus)
{
    LogicalRelease(Bus);
}

static int PLAT_CALL LogicalInventory(const PLAT_I2C_BUS *Bus, plat_u16 Index,
                                      PLAT_I2C_CANDIDATE *Record, plat_u16 *Total,
                                      plat_u8 *Complete, plat_u8 *Fallback)
{
    KIRQL irql;
    unsigned i;
    PLAT_I2C_CANDIDATE record;
    plat_u16 total = 0;
    plat_u8 complete = 0;
    int result = PLAT_I2C_NOT_READY;

    RtlZeroMemory(&record, sizeof(record));
    KeAcquireSpinLock(&LogicalLock, &irql);
    i = FindBinding(Bus);
    if (i < BINDING_COUNT && SnapshotReady && !NtImageStopping() &&
        Bindings[i]->Generation == Generation) {
        if (SnapshotCount > NT_I2C_INVENTORY_MAX) {
            result = PLAT_I2C_ERR;
        } else {
            total = (plat_u16)SnapshotCount;
            complete = SnapshotComplete;
            result = PLAT_I2C_NO_TARGET;
            if (Index < SnapshotCount) {
                record = Snapshot[Index].Candidate;
                record.Id = (plat_u32)Index + 1;
                record.Generation = Generation;
                Bindings[i]->Issued |= 1UL << Index;
                result = PLAT_I2C_OK;
            }
        }
    }
    KeReleaseSpinLock(&LogicalLock, irql);
    /* A passive-level client can supply pageable output storage. */
    RtlCopyMemory(Record, &record, sizeof(record));
    *Total = total;
    *Complete = complete;
    *Fallback = 0;
    return result;
}

static int PLAT_CALL LogicalOpen(const PLAT_I2C_BUS *Bus, plat_u32 Id,
                                 PLAT_I2C_TARGET *Target, PLAT_I2C_TARGET_INFO *Info)
{
    if (Target != NULL) *Target = 0;
    if (Info != NULL) RtlZeroMemory(Info, sizeof(*Info));
    return PLAT_I2C_UNSUPPORTED;
}

static void PLAT_CALL LogicalInert(const PLAT_I2C_BUS *Bus, PLAT_I2C_TARGET Target)
{
}

static int PLAT_CALL LogicalWrite(const PLAT_I2C_BUS *Bus, PLAT_I2C_TARGET Target,
                                  const plat_u8 *Data, plat_u16 Length, plat_u8 *NoBytes)
{
    if (NoBytes != NULL) *NoBytes = 0;
    return PLAT_I2C_UNSUPPORTED;
}

static int PLAT_CALL LogicalRead(const PLAT_I2C_BUS *Bus, PLAT_I2C_TARGET Target,
                                 plat_u8 *Data, plat_u16 Length, plat_u16 *Used, plat_u8 *NoBytes)
{
    if (Used != NULL) *Used = 0;
    if (NoBytes != NULL) *NoBytes = 0;
    return PLAT_I2C_UNSUPPORTED;
}

static int PLAT_CALL LogicalWriteRead(const PLAT_I2C_BUS *Bus, PLAT_I2C_TARGET Target,
                                      const plat_u8 *Write, plat_u16 WriteLength,
                                      plat_u8 *Read, plat_u16 ReadLength,
                                      plat_u16 *Used, plat_u8 *NoBytes)
{
    return LogicalRead(Bus, Target, Read, ReadLength, Used, NoBytes);
}

static int PLAT_CALL LogicalEvaluate(const PLAT_I2C_BUS *Bus, PLAT_I2C_TARGET Target,
                                     plat_u8 Method, plat_u32 *Sta)
{
    if (Sta != NULL) *Sta = 0;
    return PLAT_I2C_UNSUPPORTED;
}

static int PLAT_CALL LogicalGpio(const PLAT_I2C_BUS *Bus, PLAT_I2C_TARGET Target,
                                 plat_u8 Op, plat_u8 *Value)
{
    if (Value != NULL) *Value = 0;
    return PLAT_I2C_UNSUPPORTED;
}

static int PLAT_CALL LogicalPoll(const PLAT_I2C_BUS *Bus, PLAT_I2C_TARGET Target,
                                 plat_u8 Op, plat_u8 *Data, plat_u16 Length,
                                 plat_u16 *Used, plat_u8 *NoBytes)
{
    return LogicalRead(Bus, Target, Data, Length, Used, NoBytes);
}

static int PLAT_CALL LogicalState(const PLAT_I2C_BUS *Bus, PLAT_I2C_TARGET Target)
{
    return PLAT_I2C_NOT_READY;
}

static const PLAT_I2C_BUS LogicalBus = {
    sizeof(PLAT_I2C_BUS), PLAT_I2C_BUS_VERSION,
    LogicalReference, LogicalRelease, LogicalInventory, LogicalOpen, LogicalInert,
    LogicalWrite, LogicalRead, LogicalWriteRead, LogicalEvaluate, LogicalGpio,
    LogicalPoll, LogicalState, LogicalInert
};

NTSTATUS PLAT_NT_CALL NtPlatI2cAcquire(PFILE_OBJECT File, const PLAT_I2C_BUS **Bus)
{
    LOGICAL_BINDING *binding;
    NTSTATUS status;
    unsigned i;
    KIRQL irql;

    *Bus = NULL;
    binding = OsAlloc(sizeof(*binding));
    if (binding == NULL) return STATUS_INSUFFICIENT_RESOURCES;
    status = ObReferenceObjectByPointer(File, 0, NULL, KernelMode);
    if (NT_SUCCESS(status)) {
        KeAcquireSpinLock(&LogicalLock, &irql);
        if (!SnapshotReady || NtImageStopping()) {
            status = STATUS_DEVICE_NOT_READY;
        } else {
            for (i = 0; i < BINDING_COUNT && Bindings[i] != NULL; i++) {}
            if (i == BINDING_COUNT) {
                status = STATUS_INSUFFICIENT_RESOURCES;
            } else {
                binding->Bus = LogicalBus;
                binding->File = File;
                binding->References = 1;
                binding->Generation = Generation;
                binding->Issued = 0;
                Bindings[i] = binding;
                *Bus = &binding->Bus;
            }
        }
        KeReleaseSpinLock(&LogicalLock, irql);
        if (!NT_SUCCESS(status)) ObDereferenceObject(File);
    }
    if (!NT_SUCCESS(status)) OsFree(binding);
    return status;
}

NTSTATUS NtI2cLogicalControl(PIRP Irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);
    PLAT_I2C_ACQUIRE_REPLY *reply = Irp->AssociatedIrp.SystemBuffer;
    PFILE_OBJECT file = stack->FileObject;
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;

    Irp->IoStatus.Information = 0;
    if (Irp->RequestorMode == KernelMode && KeGetCurrentIrql() == PASSIVE_LEVEL &&
        stack->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL &&
        stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_PLAT_I2C_LOGICAL_ACQUIRE &&
        stack->Parameters.DeviceIoControl.InputBufferLength == 0 &&
        file != NULL && stack->DeviceObject != NULL && file->DeviceObject == stack->DeviceObject) {
        if (reply == NULL || stack->Parameters.DeviceIoControl.OutputBufferLength < sizeof(*reply)) {
            status = STATUS_BUFFER_TOO_SMALL;
        } else {
            RtlZeroMemory(reply, sizeof(*reply));
            status = NtPlatI2cAcquire(file, &reply->Bus);
            if (NT_SUCCESS(status)) {
                reply->Size = sizeof(*reply);
                reply->Version = PLAT_I2C_ACQUIRE_VERSION;
                reply->Drop = LogicalDrop;
                Irp->IoStatus.Information = sizeof(*reply);
            }
        }
    }
    Irp->IoStatus.Status = status;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return status;
}
void NtI2cIdentityPublish(const struct acpi_ident_entry *Entries, USHORT Total, UCHAR Complete)
{
    KIRQL irql;

    KeAcquireSpinLock(&LogicalLock, &irql);
    IdentityTotal = Total;
    IdentityComplete = Complete;
    IdentityEntries = Entries;
    KeReleaseSpinLock(&LogicalLock, irql);
}

static void CopyIdentity(PLAT_ACPI_IDENT *Ident, const struct acpi_ident_entry *Entry)
{
    Ident->Kind = Entry->kind;
    Ident->Flags = Entry->flags;
    Ident->Sta = Entry->sta;
    Ident->CidCount = Entry->cid_count;
    RtlCopyMemory(Ident->Hid, Entry->hid, sizeof(Ident->Hid));
    RtlCopyMemory(Ident->Cid, Entry->cid, sizeof(Ident->Cid));
    RtlCopyMemory(Ident->Path, Entry->path, sizeof(Ident->Path));
    RtlCopyMemory(Ident->ControllerPath, Entry->controller_path, sizeof(Ident->ControllerPath));
}

/* A candidate's controller is the one its row is bound through, never the
   tables' static reading. */
static void BoundIdentity(PLAT_ACPI_IDENT *Ident, const NT_I2C_INVENTORY_ROW *Row)
{
    Ident->Flags &= ~(PLAT_ACPI_CONTROLLER | PLAT_ACPI_CONTROLLER_AMBIGUOUS |
                      PLAT_ACPI_CONTROLLER_TRUNCATED);
    RtlZeroMemory(Ident->ControllerPath, sizeof(Ident->ControllerPath));
    if (Row->ControllerPath[0]) {
        Ident->Flags = (Ident->Flags & ~PLAT_ACPI_NO_NODE) | PLAT_ACPI_CONTROLLER;
        RtlCopyMemory(Ident->ControllerPath, Row->ControllerPath, sizeof(Row->ControllerPath));
    }
}

static int AcpiResult(const PLAT_I2C_ACPI_REQUEST *Request, BOOLEAN Nodes,
                      PLAT_I2C_ACPI_REPLY *Reply)
{
    unsigned binding;
    ULONG key = Request->Key;
    PLAT_ACPI_IDENT *ident = &Reply->Ident;

    if (Nodes ? Request->Bus != NULL : (Request->Bus == NULL || key > 0xffff))
        return PLAT_I2C_ERR;
    if (Nodes) {
        if (IdentityEntries == NULL) return PLAT_I2C_UNSUPPORTED;
        Reply->Total = IdentityTotal;
        Reply->Complete = IdentityComplete;
        if (key >= IdentityTotal || key >= ACPI_IDENT_NODES) return PLAT_I2C_NO_TARGET;
    } else {
        const NT_I2C_INVENTORY_ROW *row;

        binding = FindBinding(Request->Bus);
        if (binding >= BINDING_COUNT || !SnapshotReady || NtImageStopping() ||
            Bindings[binding]->Generation != Generation || key == 0 ||
            key > SnapshotCount || key > NT_I2C_INVENTORY_MAX ||
            !(Bindings[binding]->Issued & (1UL << (key - 1))))
            return PLAT_I2C_NOT_READY;
        if (IdentityEntries == NULL) return PLAT_I2C_UNSUPPORTED;
        row = &Snapshot[key - 1];
        key = row->IdentityIndex;
        if (row->Candidate.Provenance == PLAT_I2C_PROVENANCE_PROBED ||
            key >= ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES || !IdentityEntries[key].kind) {
            ident->Flags = PLAT_ACPI_NO_NODE;
            if (row->Candidate.Provenance == PLAT_I2C_PROVENANCE_FIRMWARE)
                ident->Kind = PLAT_ACPI_NODE_HIDI2C;
            key = ACPI_IDENT_NONE;
        }
    }
    ident->Size = sizeof(*ident);
    ident->Version = PLAT_ACPI_IDENT_VERSION;
    if (key != ACPI_IDENT_NONE) CopyIdentity(ident, &IdentityEntries[key]);
    if (!Nodes) BoundIdentity(ident, &Snapshot[Request->Key - 1]);
    return PLAT_I2C_OK;
}

NTSTATUS NtI2cAcpiControl(PIRP Irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);
    ULONG code = stack->Parameters.DeviceIoControl.IoControlCode;
    PLAT_I2C_ACPI_REQUEST *input = Irp->AssociatedIrp.SystemBuffer;
    PLAT_I2C_ACPI_REPLY *reply = Irp->AssociatedIrp.SystemBuffer;
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;

    Irp->IoStatus.Information = 0;
    if (Irp->RequestorMode == KernelMode && KeGetCurrentIrql() == PASSIVE_LEVEL &&
        stack->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL &&
        (code == IOCTL_PLAT_I2C_ACPI_IDENTITY || code == IOCTL_PLAT_I2C_ACPI_NODES)) {
        status = STATUS_BUFFER_TOO_SMALL;
        if (input != NULL &&
            stack->Parameters.DeviceIoControl.InputBufferLength >= sizeof(*input) &&
            stack->Parameters.DeviceIoControl.OutputBufferLength >= sizeof(*reply) &&
            input->Size == sizeof(*input) && input->Version == PLAT_I2C_ACPI_VERSION) {
            PLAT_I2C_ACPI_REQUEST request = *input;
            KIRQL irql;

            RtlZeroMemory(reply, sizeof(*reply));
            reply->Size = sizeof(*reply);
            reply->Version = PLAT_I2C_ACPI_VERSION;
            KeAcquireSpinLock(&LogicalLock, &irql);
            reply->Result = AcpiResult(&request, (BOOLEAN)(code == IOCTL_PLAT_I2C_ACPI_NODES), reply);
            KeReleaseSpinLock(&LogicalLock, irql);
            Irp->IoStatus.Information = sizeof(*reply);
            status = STATUS_SUCCESS;
        }
    }
    Irp->IoStatus.Status = status;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return status;
}

NTSTATUS NtI2cProviderControl(PIRP Irp)
{
    ULONG code = IoGetCurrentIrpStackLocation(Irp)->Parameters.DeviceIoControl.IoControlCode;

    if (code == IOCTL_PLAT_I2C_ACPI_IDENTITY || code == IOCTL_PLAT_I2C_ACPI_NODES)
        return NtI2cAcpiControl(Irp);
    return NtI2cLogicalControl(Irp);
}
#endif /* !USB_WDM */
