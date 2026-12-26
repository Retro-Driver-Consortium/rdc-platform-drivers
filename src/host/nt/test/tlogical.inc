/* Provider contract exercised through the real public client's transport. */
static void CheckInventory(const PLAT_I2C_BUS *table, const PLAT_I2C_BUS *key,
                           plat_u16 index, int expected, plat_u16 count,
                           plat_u8 complete, plat_u32 id, plat_u8 address)
{
    PLAT_I2C_CANDIDATE record, zero;
    plat_u16 total = 123;
    plat_u8 all = 123, fallback = 123;

    memset(&record, 0xff, sizeof(record));
    memset(&zero, 0, sizeof(zero));
    InventoryRecord = &record;
    InventoryTotal = &total;
    InventoryComplete = &all;
    InventoryFallback = &fallback;
    Check(table->Inventory(key, index, &record, &total, &all, &fallback) == expected &&
          total == count && all == complete && fallback == 0, "inventory status and metadata");
    InventoryRecord = NULL;
    if (expected == PLAT_I2C_OK) {
        Check(record.Id == id && record.Owner == 3 && record.Generation != 0 &&
              record.Address == address && record.Speed == PLAT_I2C_SPEED_FAST &&
              record.Provenance == PLAT_I2C_PROVENANCE_FIRMWARE &&
              record.RegisterCount == 1 && record.Registers[0] == 0x20 &&
              record.Registers[1] == 0, "inventory returns a copied candidate");
    } else {
        Check(memcmp(&record, &zero, sizeof(record)) == 0, "inventory clears the record");
    }
}

static void CheckLimitedSlots(const PLAT_I2C_BUS *bus)
{
    PLAT_I2C_TARGET target = 1;
    PLAT_I2C_TARGET_INFO info, zero;
    plat_u8 data = 0x7a, noBytes, value = 1;
    plat_u16 used;
    plat_u32 sta = 1;

    memset(&info, 0xff, sizeof(info));
    memset(&zero, 0, sizeof(zero));
    Check(bus->Open(bus, 1, &target, &info) == PLAT_I2C_UNSUPPORTED &&
          target == 0 && memcmp(&info, &zero, sizeof(info)) == 0, "limited Open clears outputs");
    bus->Close(bus, 1);
    bus->Attached(bus, 1);
    noBytes = 1;
    Check(bus->Write(bus, 1, &data, 1, &noBytes) == PLAT_I2C_UNSUPPORTED &&
          noBytes == 0, "limited Write clears NoBytes");
    used = noBytes = 1;
    Check(bus->Read(bus, 1, &data, 1, &used, &noBytes) == PLAT_I2C_UNSUPPORTED &&
          !used && !noBytes && data == 0x7a, "limited Read clears counts");
    used = noBytes = 1;
    Check(bus->WriteRead(bus, 1, &data, 1, &data, 1, &used, &noBytes) == PLAT_I2C_UNSUPPORTED &&
          !used && !noBytes && data == 0x7a, "limited WriteRead clears counts");
    Check(bus->Evaluate(bus, 1, PLAT_I2C_METHOD_STA, &sta) == PLAT_I2C_UNSUPPORTED && !sta,
          "limited Evaluate clears Sta");
    Check(bus->Gpio(bus, 1, PLAT_I2C_GPIO_INTERRUPT, &value) == PLAT_I2C_UNSUPPORTED && !value,
          "limited Gpio clears Value");
    used = noBytes = 1;
    Check(bus->Poll(bus, 1, PLAT_I2C_POLL_START, &data, 1, &used, &noBytes) == PLAT_I2C_UNSUPPORTED &&
          !used && !noBytes && data == 0x7a, "limited Poll clears counts");
    Check(bus->State(bus, 1) == PLAT_I2C_NOT_READY, "limited State has no live target");
}

static void CheckBadLogicalRequest(PLAT_I2C_ACQUIRE_REPLY *reply, NTSTATUS expected)
{
    Request.IoStatus.Information = 99;
    Check(NtI2cLogicalControl(&Request) == expected && !Request.IoStatus.Information &&
          I2cRefs == 1, "rejected logical IOCTL returns no bytes or reference");
    Check(reply->Bus == NULL && reply->Drop == NULL, "rejected logical IOCTL issues no table");
}

static void TestLogicalProvider(void)
{
    const PLAT_I2C_BUS *bus, *stale, *foreign = (const PLAT_I2C_BUS *)1;
    const PLAT_I2C_BUS *held[BINDING_COUNT];
    NT_I2C_INVENTORY_ROW *records;
    PLAT_I2C_ACQUIRE_REPLY reply;
    IO_STATUS_BLOCK ios;
    ULONG epoch;
    unsigned i;
    int refs;

    NtI2cLogicalInit();
    RealLogical = I2cPresent = TRUE;
    I2cObject.DeviceObject = &I2cDevice;
    Check(!NtPlatI2cOpen(&bus) && bus == NULL && I2cRefs == 0, "acquisition waits for discovery");

    epoch = NtI2cInvalidate();
    records = OsAlloc(2 * sizeof(*records));
    records[0].Candidate.Address = 0x14;
    records[0].Candidate.Owner = 3;
    records[0].Candidate.Speed = PLAT_I2C_SPEED_FAST;
    records[0].Candidate.RegisterCount = 1;
    records[0].Candidate.Registers[0] = 0x20;
    records[1] = records[0];
    records[1].Candidate.Address = 0x2c;
    NtI2cPublish(epoch, records, 2, FALSE);
    Check(NtPlatI2cOpen(&bus) && I2cRefs == 1 && PlatI2cBusValid(bus, sizeof(*bus)),
          "real versioned acquisition pins the file and supplies all slots");
    if (bus == NULL) return;
    CheckInventory(bus, bus, 0, PLAT_I2C_OK, 2, 0, 1, 0x14);
    CheckInventory(bus, bus, 1, PLAT_I2C_OK, 2, 0, 2, 0x2c);
    CheckInventory(bus, bus, 2, PLAT_I2C_NO_TARGET, 2, 0, 0, 0);
    CheckInventory(bus, foreign, 0, PLAT_I2C_NOT_READY, 0, 0, 0, 0);
    bus->Reference(foreign);
    bus->Release(foreign);
    CheckLimitedSlots(bus);

    bus->Reference(bus);
    bus->Release(bus);
    Check(I2cRefs == 1, "extra reference holds the binding after Release");
    for (i = 0; i < BINDING_COUNT - 1; i++)
        Check(NtPlatI2cOpen(&held[i]), "acquire a free registry entry");
    Check(!NtPlatI2cOpen(&held[i]) && held[i] == NULL && I2cRefs == BINDING_COUNT,
          "registry exhaustion leaks no file reference");
    stale = held[0];
    stale->Release(stale);
    CheckInventory(bus, stale, 0, PLAT_I2C_NOT_READY, 0, 0, 0, 0);
    bus->Reference(stale);
    bus->Release(stale);
    Check(NtPlatI2cOpen(&held[0]) && I2cRefs == BINDING_COUNT, "released registry entry can be reused");
    for (i = 0; i < BINDING_COUNT - 1; i++) held[i]->Release(held[i]);

    epoch = NtI2cInvalidate();
    CheckInventory(bus, bus, 0, PLAT_I2C_NOT_READY, 0, 0, 0, 0);
    CheckInventory(bus, bus, 2, PLAT_I2C_NOT_READY, 0, 0, 0, 0);
    NtI2cPublish(epoch - 1, NULL, 0, TRUE);
    Check(!NtPlatI2cOpen(&held[0]), "a retired generation cannot publish");
    NtI2cPublish(epoch, NULL, 0x10000UL, TRUE);
    Check(NtPlatI2cOpen(&held[0]), "acquire overflow snapshot");
    CheckInventory(held[0], held[0], 0, PLAT_I2C_ERR, 0, 0, 0, 0);
    CheckInventory(bus, bus, 0, PLAT_I2C_NOT_READY, 0, 0, 0, 0);
    held[0]->Release(held[0]);
    bus->Release(bus);

    epoch = NtI2cInvalidate();
    NtI2cPublish(epoch, NULL, 0, TRUE);
    I2cRefs = 1; /* fixture owns the lookup file */
    memset(&reply, 0, sizeof(reply));
    IoBuildDeviceIoControlRequest(IOCTL_PLAT_I2C_LOGICAL_ACQUIRE, &I2cDevice, NULL, 0,
                                  &reply, sizeof(reply), TRUE, NULL, &ios);
    Stack.DeviceObject = &I2cDevice;
    Stack.FileObject = &I2cObject;
    Stack.Parameters.DeviceIoControl.OutputBufferLength--;
    CheckBadLogicalRequest(&reply, STATUS_BUFFER_TOO_SMALL);
    Stack.Parameters.DeviceIoControl.OutputBufferLength++;
    Stack.Parameters.DeviceIoControl.InputBufferLength = 1;
    CheckBadLogicalRequest(&reply, STATUS_INVALID_DEVICE_REQUEST);
    Stack.Parameters.DeviceIoControl.InputBufferLength = 0;
    Request.AssociatedIrp.SystemBuffer = NULL;
    CheckBadLogicalRequest(&reply, STATUS_BUFFER_TOO_SMALL);
    Request.AssociatedIrp.SystemBuffer = &reply;
    Request.RequestorMode = UserMode;
    CheckBadLogicalRequest(&reply, STATUS_INVALID_DEVICE_REQUEST);
    Request.RequestorMode = KernelMode;
    LogicalIrql = DISPATCH_LEVEL;
    CheckBadLogicalRequest(&reply, STATUS_INVALID_DEVICE_REQUEST);
    LogicalIrql = PASSIVE_LEVEL;
    Stack.MajorFunction = IRP_MJ_DEVICE_CONTROL;
    CheckBadLogicalRequest(&reply, STATUS_INVALID_DEVICE_REQUEST);
    Stack.MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    Stack.Parameters.DeviceIoControl.IoControlCode = IOCTL_PLAT_I2C_QUERY;
    CheckBadLogicalRequest(&reply, STATUS_INVALID_DEVICE_REQUEST);
    Stack.Parameters.DeviceIoControl.IoControlCode = IOCTL_PLAT_I2C_LOGICAL_ACQUIRE;
    Stack.FileObject = &ForeignObject;
    CheckBadLogicalRequest(&reply, STATUS_INVALID_DEVICE_REQUEST);
    Stack.FileObject = NULL;
    CheckBadLogicalRequest(&reply, STATUS_INVALID_DEVICE_REQUEST);
    Stack.FileObject = &I2cObject;
    Check(NtI2cLogicalControl(&Request) == STATUS_SUCCESS && I2cRefs == 2 &&
          Request.IoStatus.Information == sizeof(reply) && reply.Size == sizeof(reply) &&
          reply.Version == PLAT_I2C_ACQUIRE_VERSION && reply.Bus && reply.Drop, "complete v1 reply");
    refs = I2cRefs;
    reply.Bus->Reference(reply.Bus);
    reply.Drop(reply.Bus);
    Check(I2cRefs == refs, "Drop releases exactly one binding reference");
    CheckInventory(reply.Bus, reply.Bus, 0, PLAT_I2C_NO_TARGET, 0, 1, 0, 0);
    LogicalStopping = TRUE;
    CheckInventory(reply.Bus, reply.Bus, 0, PLAT_I2C_NOT_READY, 0, 0, 0, 0);
    Check(!NtPlatI2cOpen(&bus) && bus == NULL && I2cRefs == refs, "stop closes acquisition");
    reply.Drop(reply.Bus);
    Check(I2cRefs == 1, "final Drop returns provider's file reference");
    TestDereference(&I2cObject);
    NtI2cInvalidate();
    LogicalStopping = RealLogical = I2cPresent = FALSE;
}


static void CheckAcpiTransport(NTSTATUS Expected)
{
    Request.IoStatus.Information = 99;
    Check(NtI2cAcpiControl(&Request) == Expected &&
          Request.IoStatus.Information == (NT_SUCCESS(Expected) ? sizeof(AcpiBuffer) : 0),
          "ACPI transport status and byte count");
}

static void TestAcpiProvider(void)
{
    static struct acpi_ident_entry entries[ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES];
    NT_I2C_INVENTORY_ROW *records;
    const PLAT_I2C_BUS *bus, *stale;
    PLAT_ACPI_IDENT ident, zero, empty, canary;
    PLAT_I2C_CANDIDATE candidate;
    plat_u16 count;
    plat_u8 all, fallback;
    PLAT_I2C_ACPI_REQUEST request;
    IO_STATUS_BLOCK ios;
    ULONG epoch, total;
    BOOLEAN complete;

    memset(&empty, 0, sizeof(empty));
    empty.Size = sizeof(empty);
    empty.Version = PLAT_ACPI_IDENT_VERSION;
    memset(&canary, 0xa5, sizeof(canary));
    canary.Size = sizeof(canary);
    ident = canary;
    total = 123;
    complete = TRUE;
    Check(NtPlatI2cAcpiNode(0, &ident, &total, &complete) == PLAT_I2C_UNSUPPORTED &&
          I2cRefs == 0 && !total && !complete && !memcmp(&ident, &empty, sizeof(ident)),
          "absent ACPI endpoint clears output");
    I2cPresent = RealLogical = TRUE;
    epoch = NtI2cInvalidate();
    records = OsAlloc(3 * sizeof(*records));
    records[0].IdentityIndex = 0;
    records[1].IdentityIndex = 0;
    records[1].Candidate.Provenance = PLAT_I2C_PROVENANCE_PROBED;
    records[2].IdentityIndex = ACPI_IDENT_NONE;
    strcpy(records[0].ControllerPath, "_SB_.PCI0.I2C1");
    strcpy(records[2].ControllerPath, "_SB_.PCI0.I2C2");
    NtI2cPublish(epoch, records, 3, TRUE);
    Check(NtPlatI2cOpen(&bus), "acquire ACPI candidate inventory");
    if (bus == NULL) return;
    Check(NtPlatI2cAcpiIdentity(bus, 1, &ident) == PLAT_I2C_NOT_READY &&
          NtPlatI2cAcpiIdentity((const PLAT_I2C_BUS *)1, 1, &ident) == PLAT_I2C_NOT_READY,
          "unlisted and foreign keys remain NOT_READY without the identity table");
    for (count = 0; count < 3; count++) {
        plat_u16 listed;
        Check(bus->Inventory(bus, count, &candidate, &listed, &all, &fallback) == PLAT_I2C_OK &&
              candidate.Id == (plat_u32)count + 1, "list identity key on the first binding");
    }
    Check(NtPlatI2cAcpiNode(0, &ident, &total, &complete) == PLAT_I2C_UNSUPPORTED &&
          NtPlatI2cAcpiIdentity(bus, 1, &ident) == PLAT_I2C_UNSUPPORTED && I2cRefs == 1,
          "identity allocation failure leaves both requests unavailable");

    entries[0].kind = PLAT_ACPI_NODE_HIDI2C;
    /* What the tables read statically is not what a candidate is bound by. */
    entries[0].flags = PLAT_ACPI_STA_EVALUATED | PLAT_ACPI_CONTROLLER |
                       PLAT_ACPI_CONTROLLER_AMBIGUOUS;
    strcpy(entries[0].controller_path, "_SB_.PCI0.OLD0");
    entries[0].sta = 15;
    strcpy(entries[0].hid, "PNP0C50");
    NtI2cIdentityPublish(entries, 1, TRUE);
    Check(NtPlatI2cAcpiNode(0, &ident, &total, &complete) == PLAT_I2C_OK &&
          total == 1 && complete && ident.Sta == 15 && !strcmp(ident.Hid, "PNP0C50"),
          "ACPI node by index");
    Check(NtPlatI2cAcpiIdentity(bus, 1, &ident) == PLAT_I2C_OK &&
          ident.Kind == PLAT_ACPI_NODE_HIDI2C &&
          ident.Flags == (PLAT_ACPI_STA_EVALUATED | PLAT_ACPI_CONTROLLER) &&
          !strcmp(ident.ControllerPath, "_SB_.PCI0.I2C1") &&
          AcpiBuffer.Total == 0 && AcpiBuffer.Complete == 0, "ACPI identity by logical Id");
    Check(NtPlatI2cAcpiIdentity(bus, 2, &ident) == PLAT_I2C_OK &&
          ident.Kind == 0 && ident.Flags == PLAT_ACPI_NO_NODE && ident.Hid[0] == 0,
          "probed candidate gives no firmware node");
    Check(NtPlatI2cAcpiIdentity(bus, 3, &ident) == PLAT_I2C_OK &&
          ident.Kind == PLAT_ACPI_NODE_HIDI2C && ident.Flags == PLAT_ACPI_CONTROLLER &&
          !strcmp(ident.ControllerPath, "_SB_.PCI0.I2C2"),
          "a bound controller replaces the missing node flag");
    Check(NtPlatI2cAcpiNode(0x10000UL, &ident, &total, &complete) == PLAT_I2C_NO_TARGET &&
          total == 1 && complete, "ACPI END retains metadata without narrowing the index");
    memset(&zero, 0, sizeof(zero));
    Check(!memcmp(&AcpiBuffer.Ident, &zero, sizeof(zero)), "ACPI END clears entire wire identity");
    ident = canary;
    Check(NtPlatI2cAcpiIdentity(NULL, 1, &ident) == PLAT_I2C_ERR &&
          NtPlatI2cAcpiIdentity(bus, 0x10000UL, &ident) == PLAT_I2C_ERR &&
          !memcmp(&ident, &canary, sizeof(ident)) &&
          NtPlatI2cAcpiIdentity(bus, 4, &ident) == PLAT_I2C_NOT_READY,
          "ACPI identity validates keys");
    Check(NtPlatI2cAcpiIdentity((const PLAT_I2C_BUS *)1, 1, &ident) == PLAT_I2C_NOT_READY,
          "foreign key is compared without dereferencing");
    Check(NtPlatI2cOpen(&stale), "acquire a second binding");
    if (stale != NULL) {
        Check(NtPlatI2cAcpiIdentity(stale, 1, &ident) == PLAT_I2C_NOT_READY,
              "second binding cannot query an Id listed on the first");
        Check(stale->Inventory(stale, 0, &candidate, &count, &all, &fallback) == PLAT_I2C_OK &&
              NtPlatI2cAcpiIdentity(stale, candidate.Id, &ident) == PLAT_I2C_OK &&
              NtPlatI2cAcpiIdentity(stale, 2, &ident) == PLAT_I2C_NOT_READY,
              "second binding can query only the Id it listed");
        stale->Release(stale);
    }
    Check(NtPlatI2cAcpiIdentity(stale, 1, &ident) == PLAT_I2C_NOT_READY,
          "released ACPI binding is stale");
    NtI2cInvalidate();
    Check(NtPlatI2cAcpiIdentity(bus, 1, &ident) == PLAT_I2C_NOT_READY &&
          NtPlatI2cAcpiNode(0, &ident, &total, &complete) == PLAT_I2C_OK,
          "snapshot invalidation leaves node enumeration available");
    bus->Release(bus);

    OldAcpiProvider = TRUE;
    ident = canary;
    total = 123;
    complete = TRUE;
    Check(NtPlatI2cAcpiNode(0, &ident, &total, &complete) == PLAT_I2C_UNSUPPORTED &&
          I2cRefs == 0 && !total && !complete && !memcmp(&ident, &empty, sizeof(ident)),
          "older provider releases the reference and clears output");
    OldAcpiProvider = FALSE;
    BadAcpiReply = TRUE;
    ident = canary;
    total = 123;
    complete = TRUE;
    Check(NtPlatI2cAcpiNode(0, &ident, &total, &complete) == PLAT_I2C_UNSUPPORTED &&
          I2cRefs == 0 && !total && !complete && !memcmp(&ident, &empty, sizeof(ident)),
          "invalid reply releases the reference and clears output");
    BadAcpiReply = FALSE;

    memset(&request, 0, sizeof(request));
    request.Size = sizeof(request);
    request.Version = PLAT_I2C_ACPI_VERSION;
    request.Key = 1;
    IoBuildDeviceIoControlRequest(IOCTL_PLAT_I2C_ACPI_NODES, &I2cDevice, &request,
                                  sizeof(request), NULL, sizeof(AcpiBuffer), TRUE, NULL, &ios);
    Request.RequestorMode = UserMode;
    CheckAcpiTransport(STATUS_INVALID_DEVICE_REQUEST);
    Request.RequestorMode = KernelMode;
    Stack.MajorFunction = IRP_MJ_DEVICE_CONTROL;
    CheckAcpiTransport(STATUS_INVALID_DEVICE_REQUEST);
    Stack.MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    LogicalIrql = DISPATCH_LEVEL;
    CheckAcpiTransport(STATUS_INVALID_DEVICE_REQUEST);
    LogicalIrql = PASSIVE_LEVEL;
    Stack.Parameters.DeviceIoControl.IoControlCode = IOCTL_PLAT_I2C_QUERY;
    CheckAcpiTransport(STATUS_INVALID_DEVICE_REQUEST);
    Stack.Parameters.DeviceIoControl.IoControlCode = IOCTL_PLAT_I2C_ACPI_NODES;
    Stack.Parameters.DeviceIoControl.OutputBufferLength--;
    CheckAcpiTransport(STATUS_BUFFER_TOO_SMALL);
    Stack.Parameters.DeviceIoControl.OutputBufferLength++;
    Stack.Parameters.DeviceIoControl.InputBufferLength--;
    CheckAcpiTransport(STATUS_BUFFER_TOO_SMALL);
    Stack.Parameters.DeviceIoControl.InputBufferLength++;
    request.Version++;
    memcpy(&AcpiBuffer, &request, sizeof(request));
    CheckAcpiTransport(STATUS_BUFFER_TOO_SMALL);
    request.Version--;
    request.Size--;
    memcpy(&AcpiBuffer, &request, sizeof(request));
    CheckAcpiTransport(STATUS_BUFFER_TOO_SMALL);
    request.Size++;
    memcpy(&AcpiBuffer, &request, sizeof(request));
    CheckAcpiTransport(STATUS_SUCCESS);
    Check(AcpiBuffer.Result == PLAT_I2C_NO_TARGET && AcpiBuffer.Total == 1 &&
          AcpiBuffer.Complete == 1 && !memcmp(&AcpiBuffer.Ident, &zero, sizeof(zero)),
          "well-formed END gives a zero-filled reply and success on the transport");
    RealLogical = I2cPresent = FALSE;
}
