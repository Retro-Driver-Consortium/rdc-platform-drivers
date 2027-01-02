/* Real I2C WDM role, with counted firmware and hardware calls. */
#define PLAT_I2C_WDM
#include "wdmi2c.h"
#include "aml.h"
#undef MmMapIoSpace
#undef MmUnmapIoSpace
#define MmMapIoSpace FakeI2cMap
#define MmUnmapIoSpace FakeI2cUnmap
#define IoAllocateIrp FakeI2cAllocateIrp
#define IoFreeIrp FakeI2cFreeIrp
#define RtlCompareMemory FakeCompareMemory
#undef KeGetCurrentIrql
#define KeGetCurrentIrql FakeI2cIrql

static KIRQL I2cIrql;
static KIRQL FakeI2cIrql(void) { return I2cIrql; }

static ULONG I2cMaps, I2cUnmaps, AssignedCalls, BusRefs, BusDrops;
static ULONG ControllerStops, ControllerSleeps, ControllerWakes;
static ULONG TestBar;
static UCHAR I2cMmio[0x1000];

static PVOID FakeI2cMap(PHYSICAL_ADDRESS Address, SIZE_T Bytes, MEMORY_CACHING_TYPE Type)
{
    (void)Type;
    Check(Address.QuadPart == 0xC1000000 && Bytes == sizeof(I2cMmio), "I2C maps translated START address");
    I2cMaps++;
    return I2cMmio;
}

static VOID FakeI2cUnmap(PVOID Address, SIZE_T Bytes)
{
    Check(Address == I2cMmio && Bytes == sizeof(I2cMmio), "I2C frees its mapped START window");
    I2cUnmaps++;
}

static PIRP FakeI2cAllocateIrp(CCHAR StackSize, BOOLEAN ChargeQuota)
{
    PIRP irp = calloc(1, sizeof(IRP) + StackSize * sizeof(IO_STACK_LOCATION));

    (void)ChargeQuota;
    irp->Tail.Overlay.CurrentStackLocation = (PIO_STACK_LOCATION)(irp + 1) + StackSize;
    irp->CurrentLocation = (CCHAR)(StackSize + 1);
    return irp;
}

static VOID FakeI2cFreeIrp(PIRP Irp) { free(Irp); }
static SIZE_T FakeCompareMemory(const VOID *A, const VOID *B, SIZE_T Size)
{ return memcmp(A, B, Size) == 0 ? Size : 0; }

#ifdef PLAT_THC
#define IoGetDmaAdapter FakeGetDmaAdapter
static PDMA_ADAPTER FakeGetDmaAdapter(PDEVICE_OBJECT Pdo, DEVICE_DESCRIPTION *Desc, PULONG Registers);
#undef KeMemoryBarrier
#define KeMemoryBarrier() ((void)0)
#endif
#define PlatImage I2cImage
#define WdmRoles I2cRoles
#define WdmEnumerators I2cEnumerators
#define UsbPollWantMs I2cRolePoll
#define Init I2cRoleInit
#define Service I2cRoleService
#define Shutdown I2cRoleShutdown
#include "../wdm/wdmi2c.c"
#undef Shutdown
#undef Service
#undef Init
#undef UsbPollWantMs
#undef WdmEnumerators
#undef WdmRoles
#undef PlatImage

static void FakeBusRef(void) { BusRefs++; }
static void FakeBusDrop(void) { BusDrops++; }
static int FakeBusInventory(int *Controllers, int *Candidates, BOOLEAN *Fallback)
{
    *Controllers = 1;
    *Candidates = 2;
    *Fallback = FALSE;
    return I2C_OK;
}
const I2C_BUS I2cControllerBus = { sizeof(I2C_BUS), I2C_BUS_VERSION,
                                   FakeBusRef, FakeBusDrop, FakeBusInventory };

BOOLEAN I2cBusValid(const I2C_BUS *Table, ULONG Returned)
{ return (BOOLEAN)(Returned >= sizeof(*Table) && Table->Version == I2C_BUS_VERSION); }
#define I2cBusValid RealI2cBusValid
#include "i2c/nt/i2copen.c"
#undef I2cBusValid

BOOLEAN I2cPciMatch(ULONG Id, ULONG Class) { (void)Id; (void)Class; return FALSE; }
ULONG OsPciRead(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off, int Size)
{
    (void)Bus; (void)Dev; (void)Fn; (void)Size;
    return Off == 0x10 ? TestBar : MAXULONG;
}
void I2cPciInventoryBegin(void) {}
void I2cPciRemember(UCHAR Bus, UCHAR Dev, UCHAR Fn) { (void)Bus; (void)Dev; (void)Fn; }
static BOOLEAN LoadAcpi, AcpiLookupFails, AcpiPresent;
static ULONG AcpiLookups;
static DRIVER_OBJECT AcpiDriver;

PDRIVER_OBJECT NtRefDriver(const WCHAR *Name, BOOLEAN *Absent)
{
    Check(!wcscmp(Name, L"\\Driver\\ACPI"), "I2C checks for the ACPI driver object");
    AcpiLookups++;
    *Absent = (BOOLEAN)(!AcpiLookupFails && !LoadAcpi);
    if (AcpiLookupFails || !LoadAcpi) return NULL;
    References++;
    return &AcpiDriver;
}
void I2cControllerSetAcpiPresent(BOOLEAN Present) { AcpiPresent = Present; }
void AcpiShutdown(void) {}
void I2cControllerInit(void) {}
void I2cControllerService(void) {}
void I2cControllerShutdown(void) { GpioCloseAll(); }

#define GPIO_SINGLE 0xC3000000UL
#define GPIO_COMM0  0xC3100000UL
#define GPIO_COMM1  0xC3110000UL
static ULONG GpioRefused, GpioReports, GpioConflicts, GpioRanges, GpioMaps, GpioUnmaps;
static ULONG GpioAccepted[3], GpioPages[2][0x1000 / sizeof(ULONG)];

NTSTATUS NTAPI IoReportResourceUsage(PUNICODE_STRING Class, PDRIVER_OBJECT Drv,
    PCM_RESOURCE_LIST List, ULONG Bytes, PDEVICE_OBJECT Dev, PCM_RESOURCE_LIST DevList,
    ULONG DevBytes, BOOLEAN Override, PBOOLEAN Conflict)
{
    PCM_FULL_RESOURCE_DESCRIPTOR full = List->List;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR range = full->PartialResourceList.PartialDescriptors;
    ULONG i, count = List->Count ? full->PartialResourceList.Count : 0;

    (void)Class;
    (void)Bytes;
    (void)Dev;
    (void)DevList;
    (void)DevBytes;
    if (Drv != &DriverObject || Override || count > 3) return STATUS_INVALID_PARAMETER;
    GpioReports++;
    *Conflict = FALSE;
    for (i = 0; i < count; i++) {
        if (range[i].u.Memory.Start.LowPart == GpioRefused) {
            *Conflict = TRUE;
            GpioConflicts++;
            return STATUS_SUCCESS;
        }
    }
    GpioRanges = count;
    for (i = 0; i < count; i++) GpioAccepted[i] = range[i].u.Memory.Start.LowPart;
    return STATUS_SUCCESS;
}

BOOLEAN AmlGpioController(const char *Name, char *Hid, ULONG Size, ULONG *Uid, AML_CRS *Crs)
{
    BOOLEAN multi = (BOOLEAN)(strcmp(Name, "GPO1") == 0);

    (void)Size;
    memset(Crs, 0, sizeof(*Crs));
    strcpy(Hid, multi ? "INT34BB" : "AMDI0030");
    *Uid = 0;
    Crs->NMem = multi ? 2 : 1;
    Crs->MemBase[0] = multi ? GPIO_COMM0 : GPIO_SINGLE;
    Crs->MemBase[1] = GPIO_COMM1;
    Crs->MemLen[0] = Crs->MemLen[1] = sizeof(GpioPages[0]);
    return TRUE;
}
BOOLEAN AmlGlobalInt(const char *Name, ULONGLONG *Value)
{ (void)Name; (void)Value; return FALSE; }
BOOLEAN I2cAllowAmlMemory(const void *Context, ULONGLONG Base, ULONGLONG Length)
{ (void)Context; (void)Base; (void)Length; return TRUE; }
BOOLEAN AmlAllowMemory(ULONGLONG Base, ULONGLONG Length, AML_MEMORY_RANGE Allow)
{ return Allow(NULL, Base, Length); }
void *OsMapMmio(UCHAR Bus, ULONG Base, ULONG Length)
{
    ULONG i;

    (void)Bus;
    for (i = 0; i < GpioRanges && GpioAccepted[i] != Base; i++) {}
    Check(i < GpioRanges && Length == sizeof(GpioPages[0]), "GPIO maps only a claimed window");
    GpioMaps++;
    return GpioPages[Base == GPIO_SINGLE ? 0 : 1];
}
void OsUnmapMmio(void *Address, ULONG Length)
{
    Check((Address == GpioPages[0] || Address == GpioPages[1]) &&
           Length == sizeof(GpioPages[0]), "GPIO unmaps the exact window");
    GpioUnmaps++;
}
void OsPciWrite(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off, ULONG Value, int Size)
{
    (void)Bus; (void)Dev; (void)Fn; (void)Off; (void)Value; (void)Size;
    Check(FALSE, "WDM GPIO leaves PCI configuration alone");
}
void UsbMemSet(void *Dest, int Value, ULONG Length) { memset(Dest, Value, Length); }
void UsbMemCpy(void *Dest, const void *Source, ULONG Length) { memcpy(Dest, Source, Length); }
int UsbMemCmp(const void *A, const void *B, ULONG Length) { return memcmp(A, B, Length); }

static void CheckGpioClaims(void)
{
    GPIO_PIN pin;
    ULONG reports;

    Setup(WDM_BUS);
    PlatClaimSetDriver(&DriverObject);
    GpioSetClaim(PlatClaimGpioWindow);
    GpioRefused = GPIO_SINGLE;
    Check(!GpioResolvePin("GPO0", 0, &pin) && GpioGet(&pin) == -1 && !GpioMaps &&
          !GpioRanges && !PlatClaimGpioCount() && GpioConflicts == 1 && GpioReports == 2,
          "refused GPIO window leaves the pin unresolved for polling and restores the claim list");
    GpioRefused = 0;
    Check(GpioResolvePin("GPO0", 0, &pin) && GpioMaps == 1 && GpioRanges == 1 &&
          GpioAccepted[0] == GPIO_SINGLE, "a later GPIO open can claim and map the released window");

    GpioRefused = GPIO_COMM1;
    GpioPages[1][0x0C / sizeof(ULONG)] = 0x100;
    reports = GpioReports;
    Check(!GpioResolvePin("GPO1", 0, &pin) && GpioGet(&pin) == -1 &&
          GpioMaps == 2 && GpioUnmaps == 1 && GpioRanges == 1 &&
          GpioAccepted[0] == GPIO_SINGLE && PlatClaimGpioCount() == 1 &&
          GpioConflicts == 2 && GpioReports == reports + 4,
          "refused second community unmaps and releases the first while preserving earlier controllers");
    I2cRoleShutdown();
    Check(GpioMaps == GpioUnmaps && !GpioRanges && !PlatClaimGpioCount(),
          "I2C shutdown releases all GPIO windows and mappings");
}

int I2cControllerAssign(ULONGLONG RawBase, UCHAR *Registers, ULONG Length,
                        ULONG PciKey, USHORT Device, UCHAR Kind, ULONG Clock)
{
    (void)Device;
    Check(RawBase == 0xC0000000 && Registers == I2cMmio && Length == sizeof(I2cMmio) &&
          PciKey == MAXULONG && Kind == 2 && Clock == 100,
          "DesignWare receives the assigned raw base, mapping and ACPI timing");
    AssignedCalls++;
    return 0;
}

#ifdef PLAT_THC
static ULONG Adapters, AdaptersPut, Buffers, BuffersFreed, ThcAssigned, ThcWentAway;
static BOOLEAN BufferFails;
static UCHAR CommonBuffer[2][64];
static PVOID ThcPdoSeen;

static VOID FakePutAdapter(PDMA_ADAPTER A) { (void)A; AdaptersPut++; }
static PVOID FakeAllocateCommon(PDMA_ADAPTER A, ULONG Bytes, PPHYSICAL_ADDRESS Logical, BOOLEAN Cached)
{
    (void)A;
    Check(Bytes == sizeof(CommonBuffer[0]) && Cached, "THC asks for one cached buffer");
    if (BufferFails) return NULL;
    Logical->QuadPart = 0x1000;
    memset(CommonBuffer[Buffers & 1], 0xEE, Bytes);
    return CommonBuffer[Buffers++ & 1];
}
static VOID FakeFreeCommon(PDMA_ADAPTER A, ULONG Bytes, PHYSICAL_ADDRESS Logical, PVOID Memory, BOOLEAN Cached)
{
    (void)A; (void)Cached;
    Check(Bytes == sizeof(CommonBuffer[0]) && Logical.QuadPart == 0x1000 && Memory != NULL, "THC gives back what it took");
    BuffersFreed++;
}
static PDMA_ADAPTER FakeGetDmaAdapter(PDEVICE_OBJECT Pdo, DEVICE_DESCRIPTION *Desc, PULONG Registers)
{
    static DMA_OPERATIONS operations = { sizeof(operations), FakePutAdapter, FakeAllocateCommon, FakeFreeCommon };
    static DMA_ADAPTER adapter = { 1, sizeof(adapter), &operations };

    (void)Pdo; (void)Registers;
    Check(Desc->Master && Desc->Dma32BitAddresses && Desc->InterfaceType == PCIBus, "THC is a bus master below 4 GB");
    Adapters++;
    return &adapter;
}

BOOLEAN ThcMatch(ULONG Id) { return (BOOLEAN)(Id == 0xA8488086UL); }
int I2cControllerAssignThc(ULONGLONG RawBase, UCHAR *Registers, ULONG Length, ULONG PciKey, USHORT Device, void *Pdo)
{
    (void)RawBase; (void)Registers; (void)Length; (void)PciKey; (void)Device;
    ThcPdoSeen = Pdo;
    ThcAssigned++;
    return 1;
}
void I2cControllerGone(int Controller)
{
    if (Controller == 1) ThcWentAway++;
}

static void CheckThcHost(void)
{
    DEVICE_OBJECT one = { 0 }, two = { 0 }, three = { 0 };
    DRIVER_OBJECT driver = { 0 };
    ULONGLONG at = 0;
    UCHAR *memory;
    LONG refs = References;

    ThcDriver = &driver;
    driver.DriverUnload = Unload;
    Check(WdmFindRole(L"PCI\\VEN_8086&DEV_A848\0", sizeof(L"PCI\\VEN_8086&DEV_A848\0")) != NULL &&
          WdmFindRole(L"PCI\\VEN_8086&DEV_A849\0", sizeof(L"PCI\\VEN_8086&DEV_A849\0")) == NULL,
          "THC roles are those of I2C mode");
    BufferFails = TRUE;
    Check(ThcAllocate(&one, sizeof(CommonBuffer[0]), &at) == NULL && AdaptersPut == 1, "no memory: the adapter goes back");
    BufferFails = FALSE;
    memory = ThcAllocate(&one, sizeof(CommonBuffer[0]), &at);
    Check(memory != NULL && at == 0x1000 && !memory[0] && !memory[63], "a cleared buffer");
    Check(ThcAllocate(&one, sizeof(CommonBuffer[0]), &at) == NULL && Adapters == 2, "one for each function");
    ThcRelease(&one, sizeof(CommonBuffer[0]), memory, at);
    Check(BuffersFreed == 1 && AdaptersPut == 2, "freed while the engines never ran");
    memory = ThcAllocate(&one, sizeof(CommonBuffer[0]), &at);
    Check(driver.DriverUnload != NULL && References == refs, "the image can still go");
    ThcKeep(&one);
    ThcKeep(&one);
    Check(driver.DriverUnload == NULL && References == refs + 1, "kept: the image stays, and the device object, once");
    ThcRelease(&one, sizeof(CommonBuffer[0]), memory, at);
    Check(BuffersFreed == 1 && AdaptersPut == 2, "and nothing of it is given back any more");
    Check(ThcAllocate(&two, sizeof(CommonBuffer[0]), &at) != NULL && ThcAllocate(&three, sizeof(CommonBuffer[0]), &at) == NULL,
          "two functions at most");
    ThcRelease(&two, sizeof(CommonBuffer[0]), CommonBuffer[0], at);
    FakeDeref(&one);                    /* the fixture counts to 0 at its end */
    memset(ThcHosts, 0, sizeof(ThcHosts));
}

/* The index of a THC reaches its removal whichever comes first. */
static void CheckThcGone(WDM_EXT *Ctrl)
{
    I2C_DEVICE *dev = ControllerDevice(Ctrl), saved = *dev;
    ULONG calls = AssignedCalls;

    CheckThcHost();
    dev->Thc = TRUE;
    I2cRoleInit(&DriverObject);
    Check(ThcAssigned == 1 && AssignedCalls == calls && ThcPdoSeen == Ctrl->Pdo && dev->Controller == 1 && !ThcWentAway,
          "a THC is assigned with its device object");
    ControllerGone(Ctrl);
    Check(ThcWentAway == 1 && dev->Absent, "its removal is told at once");
    I2cRoleInit(&DriverObject);
    Check(ThcWentAway == 2, "and again where the index came after it");
    dev->Thc = FALSE;
    ControllerGone(Ctrl);
    Check(ThcWentAway == 2, "an LPSS controller is not asked");
    *dev = saved;
}
#endif

BOOLEAN I2cControllerChild(int ControllerIndex, int Candidate, UCHAR *Address)
{
    if (ControllerIndex != 0 || Candidate != 1) return FALSE;
    *Address = 0x2C;
    return TRUE;
}

static ULONG IdentityCalls;
static int IdentityResult = PLAT_I2C_OK;

int I2cControllerIdentity(int Controller, int Candidate, PLAT_ACPI_IDENT *Ident)
{
    Check(Controller == 0 && Candidate == 1, "identity is asked for the child's own candidate");
    IdentityCalls++;
    Ident->Size = sizeof(*Ident);
    Ident->Version = PLAT_ACPI_IDENT_VERSION;
    Ident->Flags = PLAT_ACPI_CONTROLLER;
    strcpy(Ident->ControllerPath, "\\_SB_.PCI0.I2C1");
    return IdentityResult;
}

BOOLEAN I2cControllerProtocolChild(int ControllerIndex, int Index, UCHAR *Address, UCHAR *Family)
{
    (void)ControllerIndex; (void)Index; (void)Address; (void)Family;
    return FALSE;
}

void I2cControllerDeviceOff(int Index, BOOLEAN PowerDown)
{
    Check(Index == 0, "I2C power uses the controller's own index");
    if (PowerDown) {
        Check(!LowerD3, "I2C controller sleeps before forwarding D3");
        ControllerSleeps++;
    } else ControllerStops++;
}
void I2cControllerDeviceOn(int Index)
{
    Check(Index == 0 && LowerD0, "I2C controller wakes after lower D0");
    ControllerWakes++;
}

static ULONG I2cRelations(PDEVICE_OBJECT Parent, PDEVICE_OBJECT *Children, ULONG Capacity)
{
    IRP irp;
    IO_STACK_LOCATION stack[3];
    PDEVICE_RELATIONS rel;
    ULONG i, count;

    ChildIrp(&irp, stack, IRP_MN_QUERY_DEVICE_RELATIONS);
    stack[1].Parameters.QueryDeviceRelations.Type = BusRelations;
    if (!NT_SUCCESS(Dispatch[IRP_MJ_PNP](Parent, &irp))) return 0;
    rel = (PDEVICE_RELATIONS)irp.IoStatus.Information;
    count = rel->Count;
    for (i = 0; i < count; i++) {
        if (i < Capacity) Children[i] = rel->Objects[i];
        FakeDeref(rel->Objects[i]);
    }
    FakeFree(rel);
    return count;
}

static NTSTATUS SendIdentity(PDEVICE_OBJECT Child, PIRP Irp, PIO_STACK_LOCATION Stack,
                             PLAT_I2C_ACPI_REPLY *Buffer, UCHAR Major)
{
    PLAT_I2C_ACPI_REQUEST *request = (PLAT_I2C_ACPI_REQUEST *)Buffer;

    request->Size = sizeof(*request);
    request->Version = PLAT_I2C_ACPI_VERSION;
    Stack[1].MajorFunction = Major;
    Stack[1].Parameters.DeviceIoControl.IoControlCode = IOCTL_PLAT_I2C_ACPI_IDENTITY;
    Irp->AssociatedIrp.SystemBuffer = Buffer;
    /* What IoBuildDeviceIoControlRequest leaves: success, nothing returned. */
    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    return Dispatch[Major](Child, Irp);
}

static void CheckI2cIdentity(PDEVICE_OBJECT Child, WDM_EXT *Ctrl)
{
    IRP irp;
    IO_STACK_LOCATION stack[3];
    union { PLAT_I2C_ACPI_REQUEST Request; PLAT_I2C_ACPI_REPLY Reply; } buffer;
    PLAT_I2C_ACPI_REPLY *reply = &buffer.Reply;
    ULONG calls = IdentityCalls;

#define ASK() SendIdentity(Child, &irp, stack, reply, IRP_MJ_INTERNAL_DEVICE_CONTROL)
#define PREPARE() (ChildIrp(&irp, stack, 0), memset(&buffer, 0, sizeof(buffer)), \
                   irp.RequestorMode = KernelMode, \
                   stack[1].Parameters.DeviceIoControl.InputBufferLength = sizeof(buffer.Request), \
                   stack[1].Parameters.DeviceIoControl.OutputBufferLength = sizeof(buffer.Reply))
    PREPARE();
    Check(ASK() == STATUS_SUCCESS && irp.IoStatus.Information == sizeof(*reply) &&
          reply->Size == sizeof(*reply) && reply->Version == PLAT_I2C_ACPI_VERSION &&
          reply->Result == PLAT_I2C_OK && !reply->Total && !reply->Complete &&
          reply->Ident.Flags == PLAT_ACPI_CONTROLLER &&
          !strcmp(reply->Ident.ControllerPath, "\\_SB_.PCI0.I2C1") &&
          IdentityCalls == calls + 1, "I2C child answers the identity query");
    PREPARE();
    irp.RequestorMode = UserMode;
    Check(ASK() == STATUS_INVALID_DEVICE_REQUEST && !irp.IoStatus.Information,
          "I2C identity is kernel only");
    PREPARE();
    I2cIrql = DISPATCH_LEVEL;
    Check(ASK() == STATUS_INVALID_DEVICE_REQUEST && !irp.IoStatus.Information,
          "I2C identity is refused above PASSIVE_LEVEL");
    I2cIrql = PASSIVE_LEVEL;
    PREPARE();
    stack[1].Parameters.DeviceIoControl.InputBufferLength--;
    Check(ASK() == STATUS_BUFFER_TOO_SMALL && !irp.IoStatus.Information,
          "I2C identity rejects a short request");
    PREPARE();
    stack[1].Parameters.DeviceIoControl.OutputBufferLength--;
    Check(ASK() == STATUS_BUFFER_TOO_SMALL && !irp.IoStatus.Information,
          "I2C identity rejects a short reply buffer");
    PREPARE();
    Check(SendIdentity(Child, &irp, stack, reply, IRP_MJ_DEVICE_CONTROL) ==
          STATUS_INVALID_DEVICE_REQUEST && !irp.IoStatus.Information,
          "I2C identity is an internal control code only");
    PREPARE();
    buffer.Request.Key = 1;
    Check(ASK() == STATUS_SUCCESS && reply->Result == PLAT_I2C_ERR, "I2C identity takes no key");
    PREPARE();
    buffer.Request.Bus = (const PLAT_I2C_BUS *)&buffer;
    Check(ASK() == STATUS_SUCCESS && reply->Result == PLAT_I2C_ERR, "I2C identity takes no binding");
    PREPARE();
    Ctrl->Active = FALSE;
    Check(ASK() == STATUS_SUCCESS && reply->Result == PLAT_I2C_NOT_READY,
          "I2C identity is not ready while the parent is inactive");
    PREPARE();
    Ctrl->Active = Ctrl->Gone = TRUE;
    Check(ASK() == STATUS_SUCCESS && reply->Result == PLAT_I2C_NOT_READY,
          "I2C identity is not ready for a departing parent");
    Ctrl->Gone = FALSE;
    Check(IdentityCalls == calls + 1, "I2C refused identity queries read nothing");
    PREPARE();
    IdentityResult = PLAT_I2C_UNSUPPORTED;
    Check(ASK() == STATUS_SUCCESS && reply->Result == PLAT_I2C_UNSUPPORTED && !reply->Ident.Size &&
          !reply->Ident.Flags && !reply->Ident.ControllerPath[0],
          "I2C identity that is not OK carries no identity");
    IdentityResult = PLAT_I2C_OK;
#undef PREPARE
#undef ASK
}

static void CheckI2cStart(BOOLEAN Shutdown, BOOLEAN Asleep, BOOLEAN Gone)
{
    DEVICE_OBJECT pdo = { 0 };
    PDEVICE_OBJECT parent, child;
    WDM_EXT *ctrl;
    CM_RESOURCE_LIST resources = { 0 }, trans;
    I2C_DEVICE fixture = { 0 };
    PCM_PARTIAL_RESOURCE_DESCRIPTOR range = resources.List[0].PartialResourceList.PartialDescriptors;
    IRP irp;
    IO_STACK_LOCATION stack[3];
    PLAT_I2C_INTERFACE table;
    ULONG before, stops = ControllerStops, lookups = AcpiLookups;

    LoadAcpi = (BOOLEAN)!Shutdown;
    AcpiLookupFails = Gone;
    I2cMaps = I2cUnmaps = AssignedCalls = BusRefs = BusDrops = 0;
    ControllerSleeps = ControllerWakes = 0;
    Setup(WDM_BUS);
    UseI2c = TRUE;
    ImageRoles = I2cRoles;
    SelectedImage = &I2cImage;
    Inventory = 1;
    Check(NT_SUCCESS(DriverEntry(&DriverObject, NULL)) && ControlDevice == NULL,
          "WDM I2C needs no named control device");
    Check(WdmFindRole(L"ACPI\\AMDI0510\0", sizeof(L"ACPI\\AMDI0510\0")) != NULL &&
          WdmFindRole(L"ACPI\\AMDI0019\0", sizeof(L"ACPI\\AMDI0019\0")) == NULL &&
          WdmFindRole(L"PCI\\VEN_8086&CC_0C80\0", sizeof(L"PCI\\VEN_8086&CC_0C80\0")) == NULL &&
          WdmFindRole(L"PCI\\VEN_1022&CC_0C80\0", sizeof(L"PCI\\VEN_1022&CC_0C80\0")) == NULL,
          "I2C uses legacy models and excludes the shared PSP and foreign PCI class matches");
    Check(RegistryCandidateCount() == 1, "I2C registry inventory requires the exact REG_SZ service");
    parent = Add(&pdo);
    ctrl = (WDM_EXT *)parent->DeviceExtension;
    Check(!NT_SUCCESS(Send(parent, IRP_MJ_PNP, IRP_MN_START_DEVICE, 0, 0, NULL)) && I2cMaps == 0,
          "I2C rejects missing raw and translated resources");
    resources.Count = resources.List[0].PartialResourceList.Count = 1;
    range->Type = CmResourceTypeMemory;
    range->u.Memory.Start.QuadPart = 0xC0000000;
    range->u.Memory.Length = sizeof(I2cMmio);
    trans = resources;
    trans.List[0].PartialResourceList.PartialDescriptors[0].u.Memory.Start.QuadPart = 0xC1000000;
    ctrl->Raw = &resources;
    ctrl->Translated = &trans;
    TestBar = 0xC0001000;
    Check(!AssignedWindow(ctrl, &fixture) && I2cMaps == 0, "I2C rejects a PCI range outside BAR 0");
    fixture.PciKey = MAXULONG;
    range->u.Memory.Length = trans.List[0].PartialResourceList.PartialDescriptors[0].u.Memory.Length = 0x80;
    Check(!AssignedWindow(ctrl, &fixture) && I2cMaps == 0, "I2C rejects an undersized resource");
    range->u.Memory.Length = trans.List[0].PartialResourceList.PartialDescriptors[0].u.Memory.Length = sizeof(I2cMmio);
    trans.List[0].PartialResourceList.PartialDescriptors[0].u.Memory.Start.QuadPart = 0x1C1000000;
    Check(!AssignedWindow(ctrl, &fixture) && I2cMaps == 0, "x86 I2C rejects a translated resource above 4 GB");
    ctrl->Raw = ctrl->Translated = NULL;
    Check(NT_SUCCESS(Send(parent, IRP_MJ_PNP, IRP_MN_START_DEVICE, 0, 0, &resources)) &&
          I2cMaps == 1 && AssignedCalls == 0, "I2C maps START resources and waits for the barrier");
    Service(Now);
    if (I2cRelations(parent, &child, 1) != 1) {
        Check(FALSE, "I2C publishes exactly one routed HID child");
        return;
    }
    Check(AssignedCalls == 1 && References == 1, "I2C child holds a reference on its parent");
    Check(AcpiLookups == lookups + 1 && AcpiPresent == (LoadAcpi || AcpiLookupFails),
          "I2C permits private controller power only after confirming ACPI is absent");
    ChildIrp(&irp, stack, IRP_MN_QUERY_ID);
    stack[1].Parameters.QueryId.IdType = BusQueryInstanceID;
    Check(NT_SUCCESS(Dispatch[IRP_MJ_PNP](child, &irp)) && irp.IoStatus.Information &&
          !wcscmp((PCWSTR)irp.IoStatus.Information, L"HID&0000002C"), "I2C child instance uses its firmware address");
    FakeFree((PVOID)irp.IoStatus.Information);

    ChildIrp(&irp, stack, IRP_MN_QUERY_INTERFACE);
    irp.IoStatus.Status = STATUS_NOT_SUPPORTED;
    stack[1].Parameters.QueryInterface.InterfaceType = &PlatI2cInterfaceId;
    stack[1].Parameters.QueryInterface.Size = sizeof(table);
    stack[1].Parameters.QueryInterface.Version = PLAT_I2C_PNP_VERSION;
    stack[1].Parameters.QueryInterface.Interface = &table.Header;
    irp.RequestorMode = UserMode;
    Check(!NT_SUCCESS(Dispatch[IRP_MJ_PNP](child, &irp)) && BusRefs == 0,
          "I2C rejects a user-mode interface query");
    irp.RequestorMode = KernelMode;
    stack[1].Parameters.QueryInterface.Size--;
    Check(Dispatch[IRP_MJ_PNP](child, &irp) == STATUS_INVALID_PARAMETER && BusRefs == 0,
          "I2C rejects a short interface before taking a reference");
    stack[1].Parameters.QueryInterface.Size++;
    Check(NT_SUCCESS(Dispatch[IRP_MJ_PNP](child, &irp)) && BusRefs == 1 &&
          table.Controller == 0 && table.Candidate == 1 && References == 2,
          "I2C connects the kernel table and the child's specific target");
    table.Header.InterfaceDereference(table.Header.Context);
    Check(BusDrops == 1 && References == 1, "I2C interface release balances both references");

    ctrl->Active = FALSE;
    Check(Dispatch[IRP_MJ_PNP](child, &irp) == STATUS_DEVICE_NOT_READY && BusRefs == 1,
          "I2C refuses the child interface while its parent is inactive");
    ctrl->Active = ctrl->Gone = TRUE;
    Check(Dispatch[IRP_MJ_PNP](child, &irp) == STATUS_DEVICE_NOT_READY && BusRefs == 1,
          "I2C refuses the child interface while a departing parent is still active");
    ctrl->Gone = FALSE;
    CheckI2cIdentity(child, ctrl);
#ifdef PLAT_THC
    if (!ThcAssigned) CheckThcGone(ctrl);
#endif

    before = NextPower;
    Send(parent, IRP_MJ_POWER, IRP_MN_SET_POWER, DevicePowerState, PowerDeviceD3, NULL);
    Check(ControllerSleeps == 1 && I2cUnmaps == 0 && ctrl->Raw && ctrl->Translated,
          "I2C keeps assigned resources and mappings over sleep");
    Send(parent, IRP_MJ_POWER, IRP_MN_SET_POWER, DevicePowerState, PowerDeviceD0, NULL);
    Check(ControllerWakes == 1 && NextPower == before + 2, "I2C D0 and D3 advance both power IRPs");
    if (Shutdown) {
        LowerD3 = 0;
        if (Asleep) Send(parent, IRP_MJ_POWER, IRP_MN_SET_POWER, DevicePowerState, PowerDeviceD3, NULL);
        ctrl->Gone = Gone;
        before = ControllerSleeps;
        Send(parent, IRP_MJ_SHUTDOWN, 0, 0, 0, NULL);
        Check(ControllerSleeps == before + (!Asleep && !Gone),
              "I2C shutdown powers down only an awake controller that is present");
    }
    Send(parent, IRP_MJ_PNP, IRP_MN_SURPRISE_REMOVAL, 0, 0, NULL);
    Check(ControllerStops == stops + 1, "I2C revokes its live controller before unmapping");
    Check(((WDM_EXT *)child->DeviceExtension)->Gone && I2cUnmaps == 1 && References == 1,
          "I2C surprise withdraws the reported child and unmaps once");
    Check(Dispatch[IRP_MJ_PNP](child, &irp) == STATUS_DEVICE_NOT_READY && BusRefs == 1,
          "I2C rejects fresh references after surprise removal");
    Remove(child);
    Remove(parent);
    Unload(&DriverObject);
    Check(References == 0 && I2cUnmaps == 1 && LiveDevices == 0 && ControlDevice == NULL,
          "I2C removal balances mappings and PDOs");
}
