/* Supply the owner boundary for the WDM adapter link audit. */
#include <ntddk.h>
#include "plat_smb_host.h"

const PLAT_SMB_OWNER_HOOKS PlatSmbOwner = {0};

NTSTATUS DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING RegistryPath)
{
    (void)Driver;
    (void)RegistryPath;
    return STATUS_NOT_SUPPORTED;
}
