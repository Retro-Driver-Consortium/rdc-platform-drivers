#include "../../src/common/winusb9x/core.h"
#include "plat_smb_bus.h"

int smb_old_path(struct pcidev *device)
{
    return pci_fill(device, 1, 2, 3);
}
