/*
 * Match the image's INF ids on attached PDOs and in the Enum inventory.
 * Retained Enum entries for this image can hold the barrier until its
 * deadline, even if the device is absent.
 */
#include "wdm.h"

static const WCHAR *ReadId(const WCHAR *Start, const WCHAR *End, PUNICODE_STRING Id)
{
    const WCHAR *next = Start;

    if (Start == End || !*Start)
        return NULL;
    while (next < End && *next)
        next++;
    if (next == End || next - Start > 32766)
        return NULL;
    Id->Buffer = (PWSTR)Start;
    Id->Length = Id->MaximumLength = (USHORT)((next - Start) * sizeof(WCHAR));
    return next + 1;
}

const WDM_ROLE *WdmFindRole(const WCHAR *Ids, ULONG Bytes)
{
    UNICODE_STRING candidate, id;
    const WCHAR *end = Ids + Bytes / sizeof(WCHAR);
    const WDM_ROLE *role;

    while ((Ids = ReadId(Ids, end, &candidate)) != NULL) {
        for (role = WdmRoles; role->Id != NULL; role++) {
            RtlInitUnicodeString(&id, role->Id);
            if (RtlEqualUnicodeString(&candidate, &id, TRUE))
                return role;
        }
    }
    return NULL;
}

NTSTATUS WdmPdoRole(PDEVICE_OBJECT Pdo, const WDM_ROLE **Role)
{
    static const DEVICE_REGISTRY_PROPERTY props[] = { DevicePropertyHardwareID, DevicePropertyCompatibleIDs };
    ULONG bytes, i;
    NTSTATUS st, failure = STATUS_NO_SUCH_DEVICE;
    PVOID data;

    *Role = NULL;
    for (i = 0; i < RTL_NUMBER_OF(props); i++) {
        st = IoGetDeviceProperty(Pdo, props[i], 0, NULL, &bytes);
        if (st == STATUS_OBJECT_NAME_NOT_FOUND)
            continue;
        if (st != STATUS_BUFFER_TOO_SMALL || !bytes) {
            if (!NT_SUCCESS(st))
                failure = st;
            continue;
        }
        data = OsAlloc(bytes);
        if (data == NULL)
            return STATUS_INSUFFICIENT_RESOURCES;
        st = IoGetDeviceProperty(Pdo, props[i], bytes, data, &bytes);
        if (NT_SUCCESS(st))
            *Role = WdmFindRole((const WCHAR *)data, bytes);
        else
            failure = st;
        OsFree(data);
        if (*Role != NULL)
            return STATUS_SUCCESS;
    }
    return failure;
}

static NTSTATUS OpenKey(HANDLE Parent, PUNICODE_STRING Name, PHANDLE Key)
{
    OBJECT_ATTRIBUTES oa;

    InitializeObjectAttributes(&oa, Name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, Parent, NULL);
    return ZwOpenKey(Key, KEY_READ, &oa);
}

typedef union _INVENTORY_BUFFER {
    KEY_BASIC_INFORMATION Key;
    KEY_VALUE_PARTIAL_INFORMATION Value;
    WCHAR Space[1024];
} INVENTORY_BUFFER;

static NTSTATUS OpenIndex(HANDLE Parent, ULONG Index, PHANDLE Key)
{
    INVENTORY_BUFFER data;
    UNICODE_STRING name;
    ULONG bytes;
    NTSTATUS st;

    st = ZwEnumerateKey(Parent, Index, KeyBasicInformation, &data, sizeof(data), &bytes);
    if (!NT_SUCCESS(st))
        return st;
    name.Buffer = data.Key.Name;
    name.Length = name.MaximumLength = (USHORT)data.Key.NameLength;
    return OpenKey(Parent, &name, Key);
}

static NTSTATUS CountFilter(HANDLE Key, ULONG *Count)
{
    INVENTORY_BUFFER data;
    UNICODE_STRING name, entry, service;
    const WCHAR *ids, *end;
    ULONG bytes;
    NTSTATUS st;

    RtlInitUnicodeString(&name, L"UpperFilters");
    st = ZwQueryValueKey(Key, &name, KeyValuePartialInformation, &data, sizeof(data), &bytes);
    if (st == STATUS_OBJECT_NAME_NOT_FOUND)
        return STATUS_SUCCESS;
    if (!NT_SUCCESS(st))
        return st;
    if (data.Value.Type != REG_MULTI_SZ)
        return STATUS_SUCCESS;
    ids = (const WCHAR *)data.Value.Data;
    end = ids + data.Value.DataLength / sizeof(WCHAR);
    RtlInitUnicodeString(&service, PlatImage.ServiceName);
    while ((ids = ReadId(ids, end, &entry)) != NULL) {
        if (RtlEqualUnicodeString(&entry, &service, TRUE)) {
            (*Count)++;
            break;
        }
    }
    return STATUS_SUCCESS;
}

static NTSTATUS CountService(HANDLE Key, ULONG *Count)
{
    INVENTORY_BUFFER data;
    UNICODE_STRING name, entry, service;
    const WCHAR *ids;
    ULONG bytes;
    NTSTATUS st;

    RtlInitUnicodeString(&name, L"Service");
    st = ZwQueryValueKey(Key, &name, KeyValuePartialInformation, &data, sizeof(data), &bytes);
    if (st == STATUS_OBJECT_NAME_NOT_FOUND)
        return STATUS_SUCCESS;
    if (!NT_SUCCESS(st))
        return st;
    if (data.Value.Type != REG_SZ || data.Value.DataLength % sizeof(WCHAR) != 0)
        return STATUS_SUCCESS;
    ids = (const WCHAR *)data.Value.Data;
    RtlInitUnicodeString(&service, PlatImage.ServiceName);
    if (ReadId(ids, ids + data.Value.DataLength / sizeof(WCHAR), &entry) != NULL &&
        entry.Length + sizeof(WCHAR) == data.Value.DataLength &&
        RtlEqualUnicodeString(&entry, &service, TRUE))
        (*Count)++;
    return STATUS_SUCCESS;
}

static NTSTATUS MatchInstance(HANDLE Key, ULONG *Count)
{
    static const WCHAR *const values[] = { L"HardwareID", L"CompatibleIDs" };
    INVENTORY_BUFFER data;
    UNICODE_STRING name;
    ULONG bytes, i;
    const WDM_ROLE *role;
    NTSTATUS st;

    for (i = 0; i < RTL_NUMBER_OF(values); i++) {
        RtlInitUnicodeString(&name, values[i]);
        st = ZwQueryValueKey(Key, &name, KeyValuePartialInformation, &data, sizeof(data), &bytes);
        if (st == STATUS_OBJECT_NAME_NOT_FOUND)
            continue;
        if (!NT_SUCCESS(st))
            return st;
        if (data.Value.Type != REG_MULTI_SZ)
            continue;
        role = WdmFindRole((const WCHAR *)data.Value.Data, data.Value.DataLength);
        if (role != NULL) {
            if (role->Kind == WDM_FILTER)
                return CountFilter(Key, Count);
            if (role->Kind == WDM_BUS)
                return CountService(Key, Count);
            if (role->Kind != WDM_INPUT_PORT)
                (*Count)++;
            break;
        }
    }
    return STATUS_SUCCESS;
}

static NTSTATUS CountInstances(HANDLE Enumerator, ULONG *Count)
{
    HANDLE device, instance;
    ULONG d, i;
    NTSTATUS st;

    for (d = 0; ; d++) {
        st = OpenIndex(Enumerator, d, &device);
        if (!NT_SUCCESS(st))
            break;
        for (i = 0; ; i++) {
            st = OpenIndex(device, i, &instance);
            if (!NT_SUCCESS(st))
                break;
            st = MatchInstance(instance, Count);
            ZwClose(instance);
            if (!NT_SUCCESS(st))
                break;
        }
        ZwClose(device);
        if (st != STATUS_NO_MORE_ENTRIES)
            return st;
    }
    return st == STATUS_NO_MORE_ENTRIES ? STATUS_SUCCESS : st;
}

ULONG WdmCandidateCount(void)
{
    UNICODE_STRING name;
    HANDLE root, enumerator;
    ULONG i, count = 0;
    NTSTATUS st;

    RtlInitUnicodeString(&name, L"\\Registry\\Machine\\System\\CurrentControlSet\\Enum");
    st = OpenKey(NULL, &name, &root);
    if (!NT_SUCCESS(st))
        return MAXULONG;
    for (i = 0; WdmEnumerators[i] != NULL; i++) {
        RtlInitUnicodeString(&name, WdmEnumerators[i]);
        st = OpenKey(root, &name, &enumerator);
        if (st == STATUS_OBJECT_NAME_NOT_FOUND)
            continue;
        if (NT_SUCCESS(st)) {
            st = CountInstances(enumerator, &count);
            ZwClose(enumerator);
        }
        if (!NT_SUCCESS(st)) {
            count = MAXULONG;
            break;
        }
    }
    ZwClose(root);
    return count;
}
