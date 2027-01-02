/*
 * wdmi2c.c - DesignWare I2C controller functions and firmware client PDOs.
 */
#include "wdm.h"
#include "wdmi2c.h"
#ifdef PLAT_NT_ACPI_IDENTITY
#include "i2c/nt/i2cif.h"
#endif
#include "i2cctrl.h"
#include "gpio.h"
#include "acpi.h"
#include "platclaim.h"
#include "platver.h"
#ifdef PLAT_THC
#include "thc.h"
#endif

typedef struct _I2C_DEVICE {
    UCHAR *Registers;
    ULONG Length;
    ULONGLONG Base;
    ULONG PciKey;
    USHORT Device;
    UCHAR Kind;
    ULONG Clock;
#ifdef PLAT_THC
    BOOLEAN Thc;
    volatile BOOLEAN Absent;            /* surprise removal, set before the index is read */
#endif
    int Controller;
} I2C_DEVICE;

ULONG UsbPollWantMs;
static const WCHAR HidId[] = L"PLATI2C\\HID";
static const WCHAR ElanId[] = L"PLATI2C\\ELAN0001";

static I2C_DEVICE *ControllerDevice(WDM_EXT *X)
{
    return (I2C_DEVICE *)(X + 1);
}

static BOOLEAN ReadNumber(WDM_EXT *X, DEVICE_REGISTRY_PROPERTY Property, ULONG *Value)
{
    ULONG bytes;
    NTSTATUS st = IoGetDeviceProperty(X->Pdo, Property, sizeof(*Value), Value, &bytes);

    return (BOOLEAN)(NT_SUCCESS(st) && bytes == sizeof(*Value));
}

static BOOLEAN ControllerId(WDM_EXT *X, I2C_DEVICE *Dev)
{
    static const struct {
        const WCHAR *Id;
        UCHAR Kind;
        ULONG Clock;
    } acpi[] = {
#define DW_PCI(Id, Mhz)
#define DW_OLD(Id)
#define DW_WIDE_(Id) L##Id
#define DW_WIDE(Id) DW_WIDE_(Id)
#define DW_ACPI(Id, Kind, Mhz) { L"ACPI\\" DW_WIDE(#Id), Kind, Mhz },
#include "dwi2cids.h"
#undef DW_ACPI
#undef DW_OLD
#undef DW_PCI
    };
    ULONG bus, address, id, cls, i;
    UNICODE_STRING role, candidate;

    Dev->PciKey = MAXULONG;
    if (X->Role->Id[0] == L'P') {
        if (!ReadNumber(X, DevicePropertyBusNumber, &bus) || bus > 255 ||
            !ReadNumber(X, DevicePropertyAddress, &address) ||
            (address >> 16) > 31 || (address & 0xFFFF) > 7)
            return FALSE;
        id = OsPciRead((UCHAR)bus, (UCHAR)(address >> 16), (UCHAR)address, 0, 4);
        cls = OsPciRead((UCHAR)bus, (UCHAR)(address >> 16), (UCHAR)address, 8, 4) >> 8;
#ifdef PLAT_THC
        Dev->Thc = ThcMatch(id);
        if (!Dev->Thc && !I2cPciMatch(id, cls)) return FALSE;
#else
        if (!I2cPciMatch(id, cls)) return FALSE;
#endif
        Dev->PciKey = (bus << 8) | ((address >> 16) << 3) | (address & 7);
        Dev->Device = (USHORT)(id >> 16);
        return TRUE;
    }
    RtlInitUnicodeString(&role, X->Role->Id);
    for (i = 0; i < RTL_NUMBER_OF(acpi); i++) {
        RtlInitUnicodeString(&candidate, acpi[i].Id);
        if (RtlEqualUnicodeString(&role, &candidate, TRUE)) {
            Dev->Kind = acpi[i].Kind;
            Dev->Clock = acpi[i].Clock;
            return TRUE;
        }
    }
    return FALSE;
}

static BOOLEAN AssignedWindow(WDM_EXT *X, I2C_DEVICE *Dev)
{
    PCM_FULL_RESOURCE_DESCRIPTOR raw, translated;
    ULONGLONG bar = 0;
    ULONG i, j;

    if (X->Raw == NULL || X->Translated == NULL || X->Raw->Count != X->Translated->Count)
        return FALSE;
    if (Dev->PciKey != MAXULONG) {
        UCHAR b = (UCHAR)(Dev->PciKey >> 8), d = (UCHAR)((Dev->PciKey >> 3) & 31);
        UCHAR f = (UCHAR)(Dev->PciKey & 7);
        ULONG low = OsPciRead(b, d, f, 0x10, 4);

        if ((low & 7) != 0 && (low & 7) != 4) return FALSE;
        bar = low & ~15UL;
        if (low & 4) bar |= (ULONGLONG)OsPciRead(b, d, f, 0x14, 4) << 32;
        if (bar == 0) return FALSE;
    }

    raw = X->Raw->List;
    translated = X->Translated->List;
    for (i = 0; i < X->Raw->Count; i++) {
        PCM_PARTIAL_RESOURCE_LIST r = &raw->PartialResourceList;
        PCM_PARTIAL_RESOURCE_LIST t = &translated->PartialResourceList;

        if (r->Count != t->Count) return FALSE;
        for (j = 0; j < r->Count; j++) {
            PCM_PARTIAL_RESOURCE_DESCRIPTOR from = &r->PartialDescriptors[j];
            PCM_PARTIAL_RESOURCE_DESCRIPTOR to = &t->PartialDescriptors[j];
            ULONG length = to->u.Memory.Length;

            if (from->Type != CmResourceTypeMemory || to->Type != CmResourceTypeMemory ||
                from->u.Memory.Start.QuadPart <= 0 || to->u.Memory.Start.QuadPart <= 0 ||
                length < 0x100 || length != from->u.Memory.Length ||
                (bar && bar != (ULONGLONG)from->u.Memory.Start.QuadPart))
                continue;
#if !defined(_WIN64) && !defined(_M_AMD64)
            if (to->u.Memory.Start.HighPart != 0 ||
                to->u.Memory.Start.LowPart > MAXULONG - (length - 1))
                continue;
#endif
            Dev->Registers = (UCHAR *)MmMapIoSpace(to->u.Memory.Start, length, MmNonCached);
            if (Dev->Registers == NULL) return FALSE;
            Dev->Length = length;
            Dev->Base = (ULONGLONG)from->u.Memory.Start.QuadPart;
            return TRUE;
        }
        raw = WdmNextResources(raw);
        translated = WdmNextResources(translated);
    }
    return FALSE;
}

static NTSTATUS ControllerStart(WDM_EXT *X)
{
    I2C_DEVICE *dev = ControllerDevice(X);

    dev->Controller = -1;
    if (!ControllerId(X, dev) || !AssignedWindow(X, dev))
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    return STATUS_SUCCESS;
}

static void ControllerStop(WDM_EXT *X)
{
    I2C_DEVICE *dev = ControllerDevice(X);

    if (dev->Controller >= 0) {
        I2cControllerDeviceOff(dev->Controller, FALSE);
        dev->Controller = -1;
    }
    if (dev->Registers != NULL) {
        MmUnmapIoSpace(dev->Registers, dev->Length);
        dev->Registers = NULL;
    }
}

static void ControllerSleep(WDM_EXT *X)
{
    int controller = ControllerDevice(X)->Controller;

    if (controller >= 0) I2cControllerDeviceOff(controller, TRUE);
}

static void ControllerWake(WDM_EXT *X)
{
    int controller = ControllerDevice(X)->Controller;

    if (controller >= 0) I2cControllerDeviceOn(controller);
}

#ifdef PLAT_THC
static void ControllerGone(WDM_EXT *X)
{
    I2C_DEVICE *dev = ControllerDevice(X);

    dev->Absent = TRUE;
    KeMemoryBarrier();
    if (dev->Thc) I2cControllerGone(dev->Controller);
}

/* One buffer for each function, until Windows ends: see thc.c. */
static struct {
    PDEVICE_OBJECT Pdo;
    PDMA_ADAPTER Adapter;
    BOOLEAN Kept;
} ThcHosts[2];
static PDRIVER_OBJECT ThcDriver;

static int ThcHost(void *Pdo)
{
    int i;

    for (i = 0; i < RTL_NUMBER_OF(ThcHosts); i++)
        if (ThcHosts[i].Pdo == (PDEVICE_OBJECT)Pdo) return i;
    return -1;
}

UCHAR *ThcAllocate(void *Pdo, ULONG Bytes, ULONGLONG *Physical)
{
    DEVICE_DESCRIPTION desc;
    PDMA_ADAPTER adapter;
    PHYSICAL_ADDRESS logical;
    PVOID memory;
    ULONG registers = 0;
    int i = ThcHost(NULL);

    if (i < 0 || ThcHost(Pdo) >= 0) return NULL;
    RtlZeroMemory(&desc, sizeof(desc));
    desc.Version = DEVICE_DESCRIPTION_VERSION;
    desc.Master = TRUE;
    desc.ScatterGather = TRUE;
    desc.Dma32BitAddresses = TRUE;
    desc.InterfaceType = PCIBus;
    desc.MaximumLength = Bytes;
    adapter = IoGetDmaAdapter((PDEVICE_OBJECT)Pdo, &desc, &registers);
    if (adapter == NULL) return NULL;
    memory = adapter->DmaOperations->AllocateCommonBuffer(adapter, Bytes, &logical, TRUE);
    if (memory == NULL) {
        adapter->DmaOperations->PutDmaAdapter(adapter);
        return NULL;
    }
    RtlZeroMemory(memory, Bytes);
    ThcHosts[i].Pdo = (PDEVICE_OBJECT)Pdo;
    ThcHosts[i].Adapter = adapter;
    *Physical = (ULONGLONG)logical.QuadPart;
    return (UCHAR *)memory;
}

void ThcRelease(void *Pdo, ULONG Bytes, UCHAR *Memory, ULONGLONG Physical)
{
    PHYSICAL_ADDRESS logical;
    int i = ThcHost(Pdo);

    if (i < 0 || ThcHosts[i].Kept) return;
    logical.QuadPart = (LONGLONG)Physical;
    ThcHosts[i].Adapter->DmaOperations->FreeCommonBuffer(ThcHosts[i].Adapter, Bytes, logical, Memory, TRUE);
    ThcHosts[i].Adapter->DmaOperations->PutDmaAdapter(ThcHosts[i].Adapter);
    ThcHosts[i].Pdo = NULL;
    ThcHosts[i].Adapter = NULL;
}

void ThcKeep(void *Pdo)
{
    int i = ThcHost(Pdo);

    if (i < 0 || ThcHosts[i].Kept) return;
    ThcHosts[i].Kept = TRUE;
    ObReferenceObject(ThcHosts[i].Pdo);     /* no other device gets its address */
    ThcDriver->DriverUnload = NULL;
}
#endif

static VOID NTAPI InterfaceReference(PVOID Context)
{
    ObReferenceObject(Context);
    I2cControllerBus.Reference();
}

static VOID NTAPI InterfaceDereference(PVOID Context)
{
    I2cControllerBus.Release();
    ObDereferenceObject(Context);
}

static NTSTATUS QueryHidInterface(WDM_EXT *X, PIRP Irp)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    PLAT_I2C_INTERFACE *result = (PLAT_I2C_INTERFACE *)sp->Parameters.QueryInterface.Interface;
    NTSTATUS st = Irp->IoStatus.Status;

    if (Irp->RequestorMode != KernelMode || sp->Parameters.QueryInterface.InterfaceType == NULL ||
        RtlCompareMemory(sp->Parameters.QueryInterface.InterfaceType, &PlatI2cInterfaceId,
                         sizeof(GUID)) != sizeof(GUID))
        return WdmComplete(Irp, st, Irp->IoStatus.Information);
    if (result == NULL || sp->Parameters.QueryInterface.Size < sizeof(*result) ||
        sp->Parameters.QueryInterface.Version != PLAT_I2C_PNP_VERSION)
        return WdmComplete(Irp, STATUS_INVALID_PARAMETER, 0);
    WdmLock();
    if (X->Gone || X->Parent->Gone || !X->Parent->Active) {
        st = STATUS_DEVICE_NOT_READY;
    } else {
        result->Header.Size = sizeof(*result);
        result->Header.Version = PLAT_I2C_PNP_VERSION;
        result->Header.Context = X->Nt.Self;
        result->Header.InterfaceReference = InterfaceReference;
        result->Header.InterfaceDereference = InterfaceDereference;
        result->Controller = ControllerDevice(X->Parent)->Controller;
        result->Candidate = (int)X->ChildContext;
        result->Bus = I2cControllerBus;
        InterfaceReference(X->Nt.Self);
        st = STATUS_SUCCESS;
    }
    WdmUnlock();
    return WdmComplete(Irp, st, 0);
}

#ifdef PLAT_NT_ACPI_IDENTITY
/* The legacy identity code on a HID child: no logical binding exists here,
   so the request names the child it is sent to (Bus NULL, Key 0). */
NTSTATUS WdmI2cIdentity(WDM_EXT *X, PIRP Irp)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    PLAT_I2C_ACPI_REQUEST *input = (PLAT_I2C_ACPI_REQUEST *)Irp->AssociatedIrp.SystemBuffer;
    PLAT_I2C_ACPI_REPLY *reply = (PLAT_I2C_ACPI_REPLY *)Irp->AssociatedIrp.SystemBuffer;
    PLAT_I2C_ACPI_REQUEST request;

    if (sp->MajorFunction != IRP_MJ_INTERNAL_DEVICE_CONTROL ||
        Irp->RequestorMode != KernelMode || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return WdmComplete(Irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    if (input == NULL ||
        sp->Parameters.DeviceIoControl.InputBufferLength < sizeof(*input) ||
        sp->Parameters.DeviceIoControl.OutputBufferLength < sizeof(*reply) ||
        input->Size != sizeof(*input) || input->Version != PLAT_I2C_ACPI_VERSION)
        return WdmComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
    request = *input;
    RtlZeroMemory(reply, sizeof(*reply));
    reply->Size = sizeof(*reply);
    reply->Version = PLAT_I2C_ACPI_VERSION;
    WdmLock();
    if (request.Bus != NULL || request.Key != 0)
        reply->Result = PLAT_I2C_ERR;
    else if (X->Gone || X->Parent->Gone || !X->Parent->Active)
        reply->Result = PLAT_I2C_NOT_READY;
    else
        reply->Result = I2cControllerIdentity(ControllerDevice(X->Parent)->Controller,
                                              (int)X->ChildContext, &reply->Ident);
    WdmUnlock();
    if (reply->Result != PLAT_I2C_OK)
        RtlZeroMemory(&reply->Ident, sizeof(reply->Ident));
    return WdmComplete(Irp, STATUS_SUCCESS, sizeof(*reply));
}
#endif

/* Record other controller ranges for the same AML policy as the legacy scan.
   PCI enumeration here never claims, sizes, enables or relocates a BAR. */
static void InventoryPci(void)
{
    ULONG bus, dev, fn;

    I2cPciInventoryBegin();
    for (bus = 0; bus < 256; bus++) {
        for (dev = 0; dev < 32; dev++) {
            for (fn = 0; fn < 8; fn++) {
                UCHAR b = (UCHAR)bus, d = (UCHAR)dev, f = (UCHAR)fn;
                ULONG id = OsPciRead(b, d, f, 0, 4), cls;

                if (id == MAXULONG || id == 0) {
                    if (!fn) break;
                    continue;
                }
                cls = OsPciRead(b, d, f, 8, 4) >> 8;
#ifdef PLAT_THC
                if (ThcMatch(id)) I2cPciRemember(b, d, f);
#endif
                if (I2cPciMatch(id, cls) || (cls >> 8) == 0x0C80)
                    I2cPciRemember(b, d, f);
                if (!fn && !(OsPciRead(b, d, f, 0x0E, 1) & 0x80)) break;
            }
        }
    }
}

static void Init(PDRIVER_OBJECT Drv)
{
    WDM_EXT *x = NULL;
    PDRIVER_OBJECT acpi;
    int controllers, candidates, candidate;
    BOOLEAN fallback, acpiAbsent;

    acpi = NtRefDriver(L"\\Driver\\ACPI", &acpiAbsent);
    I2cControllerSetAcpiPresent((BOOLEAN)!acpiAbsent);
    if (acpi != NULL) ObDereferenceObject(acpi);
    PlatClaimSetDriver(Drv);
#ifdef PLAT_THC
    ThcDriver = Drv;
#endif
    GpioSetClaim(PlatClaimGpioWindow);
    InventoryPci();
    while ((x = WdmNextActive(x)) != NULL) {
        I2C_DEVICE *dev = ControllerDevice(x);

#ifdef PLAT_THC
        if (dev->Thc) continue;             /* after the others: it takes no place from them */
#endif
        dev->Controller = I2cControllerAssign(dev->Base, dev->Registers, dev->Length,
                                              dev->PciKey, dev->Device, dev->Kind, dev->Clock);
        if (dev->Controller < 0)
            UsbLog(LOG_INFO, "i2c: assigned window has no usable DesignWare controller\n");
    }
#ifdef PLAT_THC
    while ((x = WdmNextActive(x)) != NULL) {
        I2C_DEVICE *dev = ControllerDevice(x);

        if (!dev->Thc) continue;
        dev->Controller = I2cControllerAssignThc(dev->Base, dev->Registers, dev->Length,
                                                 dev->PciKey, dev->Device, x->Pdo);
        /* a removal that came before the index was there */
        KeMemoryBarrier();
        if (dev->Absent) I2cControllerGone(dev->Controller);
    }
#endif
    I2cControllerInit();
    if (I2cControllerBus.Inventory(&controllers, &candidates, &fallback) != I2C_OK) return;

    x = NULL;
    while ((x = WdmNextActive(x)) != NULL) {
        for (candidate = 0; candidate < candidates; candidate++) {
            UCHAR address;
            PDEVICE_OBJECT child;

            if (I2cControllerChild(ControllerDevice(x)->Controller, candidate, &address) &&
                !NT_SUCCESS(WdmCreateHidChild(x, HidId, FILE_DEVICE_UNKNOWN, &child,
                                             QueryHidInterface, candidate, address)))
                UsbLog(LOG_ERR, "i2c: could not create HID child at %02x\n", address);
        }
        for (candidate = 0; candidate < I2C_PROTOCOL_MAX; candidate++) {
            UCHAR address, family;
            PDEVICE_OBJECT child;

            /* the one family there is a child for */
            if (I2cControllerProtocolChild(ControllerDevice(x)->Controller, candidate, &address,
                                           &family) && family == I2C_FAMILY_ELAN &&
                !NT_SUCCESS(WdmCreateHidChild(x, ElanId,
                                              FILE_DEVICE_UNKNOWN, &child, QueryHidInterface,
                                              I2C_PROTOCOL + candidate, address)))
                UsbLog(LOG_ERR, "i2c: could not create protocol child at %02x\n", address);
        }
    }
}

static void Service(BOOLEAN Boot)
{
    (void)Boot;
    I2cControllerService();
}

static void Shutdown(void)
{
    WDM_EXT *x = NULL;

    if (NtImageShutdownNotified()) {
        while ((x = WdmNextActive(x)) != NULL)
            if (!x->Gone && !x->Sleeping) ControllerSleep(x);
    }
    x = NULL;
    while ((x = WdmNextActive(x)) != NULL)
        ControllerStop(x);
    I2cControllerShutdown();
    PlatClaimTruncateGpioWindows(0);
    AcpiShutdown();
}

#ifdef PLAT_THC
#define CONTROLLER_GONE ControllerGone
#define THC_PCI(Id) CONTROLLER(L"PCI\\VEN_8086&DEV_" DW_WIDE(#Id))
#else
#define CONTROLLER_GONE NULL
#endif
#define CONTROLLER(Id) { Id, WDM_BUS, sizeof(I2C_DEVICE), NULL, ControllerStart, \
                         ControllerStop, ControllerSleep, ControllerWake, NULL, CONTROLLER_GONE },
#define DW_PCI(Id, Mhz) CONTROLLER(L"PCI\\VEN_8086&DEV_" DW_WIDE(#Id))
#define DW_OLD(Id) DW_PCI(Id, 0)
#define DW_ACPI(Id, Kind, Mhz) CONTROLLER(L"ACPI\\" DW_WIDE(#Id))
const WDM_ROLE WdmRoles[] = {
#include "dwi2cids.h"
    { NULL }
};
const WCHAR *const WdmEnumerators[] = { L"ACPI", L"PCI", NULL };

const PLAT_IMAGE PlatImage = {
    PLAT_IMAGE_NAME, PLAT_FILE_VERSION_STRING, PLAT_SERVICE_NAME, NULL, NULL,
    Init, Service, NULL, NULL, NULL, Shutdown, NULL, NULL
};
