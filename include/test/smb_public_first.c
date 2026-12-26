#define PLAT_SMB_RAW_STAGING
#include "plat_smb_bus.h"
#include "../../src/common/winusb9x/core.h"
#include "../../src/common/winusb9x/pciraw.h"

plat_u32 smb_new_path(const struct pcidev *device)
{
#ifdef TEST_PRODUCTION_PCI
    pci_wr8(device->bus, device->dev, device->fn, 0x3c, device->irq);
#endif
    return PCI_BDF(device);
}
