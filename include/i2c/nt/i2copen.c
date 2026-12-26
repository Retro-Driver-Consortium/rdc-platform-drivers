/* Public NT I2C client. Legacy opens run at PASSIVE_LEVEL. */
#include "i2cif.h"

BOOLEAN PLAT_NT_CALL I2cBusValid(const I2C_BUS *Bus, ULONG Returned)
{
    return (BOOLEAN)(Returned >= sizeof(*Bus) && Bus->Size >= sizeof(*Bus) &&
                     Bus->Version == I2C_BUS_VERSION && Bus->Reference != NULL &&
                     Bus->Release != NULL && Bus->Inventory != NULL && Bus->Open != NULL &&
                     Bus->Close != NULL && Bus->Write != NULL && Bus->Read != NULL &&
                     Bus->WriteRead != NULL && Bus->Evaluate != NULL && Bus->Gpio != NULL &&
                     Bus->Poll != NULL && Bus->State != NULL && Bus->Attached != NULL);
}

#if !defined(USB_HARNESS) && !defined(USB_WDM) && !defined(_WDMDDK_)
/* NT 3.1 predates the fastcall aliases in later kits. */
#undef IoCallDriver
NTSTATUS NTAPI IoCallDriver(PDEVICE_OBJECT Device, PIRP Irp);
LONG (NTAPI ObDereferenceObject)(PVOID Object);

static NTSTATUS Query(PDEVICE_OBJECT Device, PFILE_OBJECT File, ULONG Code,
                      PVOID Input, ULONG InputLength, PVOID Output, ULONG Length,
                      PIO_STATUS_BLOCK Ios)
{
    KEVENT done;
    PIRP irp;
    NTSTATUS status;

    KeInitializeEvent(&done, NotificationEvent, FALSE);
    Ios->Information = 0;
    irp = IoBuildDeviceIoControlRequest(Code, Device, Input, InputLength,
                                       Output, Length, TRUE, &done, Ios);
    if (irp == NULL) return STATUS_INSUFFICIENT_RESOURCES;
    if (File != NULL) IoGetNextIrpStackLocation(irp)->FileObject = File;
    status = IoCallDriver(Device, irp);
    if (status == STATUS_PENDING) {
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        status = Ios->Status;
    }
    return status;
}

static NTSTATUS Lookup(PFILE_OBJECT *File, PDEVICE_OBJECT *Device)
{
    UNICODE_STRING name;

    RtlInitUnicodeString(&name, PLAT_I2C_NAME);
    return IoGetDeviceObjectPointer(&name, FILE_READ_DATA, File, Device);
}

BOOLEAN PLAT_NT_CALL NtI2cOpen(I2C_BUS *Table, PFILE_OBJECT *File)
{
    PDEVICE_OBJECT device;
    IO_STATUS_BLOCK ios;

    *File = NULL;
    if (!NT_SUCCESS(Lookup(File, &device))) return FALSE;
    if (NT_SUCCESS(Query(device, NULL, IOCTL_PLAT_I2C_QUERY, NULL, 0, Table,
                         sizeof(*Table), &ios)) &&
        I2cBusValid(Table, (ULONG)ios.Information)) {
        Table->Reference();
        return TRUE;
    }
    (ObDereferenceObject)(*File);
    *File = NULL;
    return FALSE;
}

void PLAT_NT_CALL NtI2cClose(const I2C_BUS *Table, PFILE_OBJECT File)
{
    Table->Release();
    (ObDereferenceObject)(File);
}

BOOLEAN PLAT_NT_CALL NtPlatI2cOpen(const PLAT_I2C_BUS **Bus)
{
    PLAT_I2C_ACQUIRE_REPLY reply;
    PFILE_OBJECT file;
    PDEVICE_OBJECT device;
    IO_STATUS_BLOCK ios;

    *Bus = NULL;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL || !NT_SUCCESS(Lookup(&file, &device)))
        return FALSE;

    RtlZeroMemory(&reply, sizeof(reply));
    if (NT_SUCCESS(Query(device, file, IOCTL_PLAT_I2C_LOGICAL_ACQUIRE, NULL, 0, &reply,
                         sizeof(reply), &ios)) && ios.Information == sizeof(reply)) {
        if (reply.Size == sizeof(reply) && reply.Version == PLAT_I2C_ACQUIRE_VERSION &&
            reply.Drop != NULL && PlatI2cBusValid(reply.Bus, sizeof(PLAT_I2C_BUS))) {
            *Bus = reply.Bus;
        } else if (reply.Drop != NULL) {
            reply.Drop(reply.Bus);
        }
    }
    (ObDereferenceObject)(file);
    return (BOOLEAN)(*Bus != NULL);
}

static int QueryAcpi(ULONG Code, const PLAT_I2C_BUS *Bus, ULONG Key,
                     PLAT_ACPI_IDENT *Ident, ULONG *Total, BOOLEAN *Complete)
{
    PLAT_I2C_ACPI_REQUEST request;
    PLAT_I2C_ACPI_REPLY reply;
    PFILE_OBJECT file;
    PDEVICE_OBJECT device;
    IO_STATUS_BLOCK ios;
    NTSTATUS status;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return PLAT_I2C_UNSUPPORTED;
    if (Ident == NULL || Ident->Size < sizeof(*Ident) ||
        (Code == IOCTL_PLAT_I2C_ACPI_IDENTITY && (Bus == NULL || Key > 0xffff)))
        return PLAT_I2C_ERR;
    if (!NT_SUCCESS(Lookup(&file, &device))) goto unsupported;

    RtlZeroMemory(&request, sizeof(request));
    request.Size = sizeof(request);
    request.Version = PLAT_I2C_ACPI_VERSION;
    request.Bus = Bus;
    request.Key = Key;
    RtlZeroMemory(&reply, sizeof(reply));
    status = Query(device, file, Code, &request, sizeof(request), &reply, sizeof(reply), &ios);
    (ObDereferenceObject)(file);
    if (!NT_SUCCESS(status) || ios.Information != sizeof(reply) ||
        reply.Size != sizeof(reply) || reply.Version != PLAT_I2C_ACPI_VERSION ||
        reply.Complete > 1 || reply.Total > 0xffff ||
        (Code == IOCTL_PLAT_I2C_ACPI_IDENTITY && (reply.Complete || reply.Total)))
        goto unsupported;
    switch (reply.Result) {
    case PLAT_I2C_OK:
        if (reply.Ident.Size != sizeof(*Ident) || reply.Ident.Version != PLAT_ACPI_IDENT_VERSION)
            goto unsupported;
        *Ident = reply.Ident;
        break;
    case PLAT_I2C_NO_TARGET:
        if (Code != IOCTL_PLAT_I2C_ACPI_NODES) goto unsupported;
        break;
    case PLAT_I2C_NOT_READY:
        if (Code != IOCTL_PLAT_I2C_ACPI_IDENTITY) goto unsupported;
        break;
    case PLAT_I2C_ERR:
        break;
    case PLAT_I2C_UNSUPPORTED:
        goto unsupported;
    default:
        goto unsupported;
    }
    if (reply.Result != PLAT_I2C_ERR && reply.Result != PLAT_I2C_OK) {
        RtlZeroMemory(Ident, sizeof(*Ident));
        Ident->Size = sizeof(*Ident);
        Ident->Version = PLAT_ACPI_IDENT_VERSION;
    }
    if (Total != NULL && reply.Result != PLAT_I2C_ERR) {
        *Total = reply.Total;
        *Complete = (BOOLEAN)reply.Complete;
    }
    return reply.Result;

unsupported:
    RtlZeroMemory(Ident, sizeof(*Ident));
    Ident->Size = sizeof(*Ident);
    Ident->Version = PLAT_ACPI_IDENT_VERSION;
    if (Total != NULL) {
        *Total = 0;
        *Complete = FALSE;
    }
    return PLAT_I2C_UNSUPPORTED;
}

int PLAT_NT_CALL NtPlatI2cAcpiIdentity(const PLAT_I2C_BUS *Bus, ULONG Id, PLAT_ACPI_IDENT *Ident)
{
    return QueryAcpi(IOCTL_PLAT_I2C_ACPI_IDENTITY, Bus, Id, Ident, NULL, NULL);
}

int PLAT_NT_CALL NtPlatI2cAcpiNode(ULONG Index, PLAT_ACPI_IDENT *Ident, ULONG *Total,
                                 BOOLEAN *Complete)
{
    if (Total == NULL || Complete == NULL) return PLAT_I2C_ERR;
    return QueryAcpi(IOCTL_PLAT_I2C_ACPI_NODES, NULL, Index, Ident, Total, Complete);
}
#endif
