#include "plat_smb_bus.h"

void (PLAT_CALL *raw_enable)(struct pcidev *, int, int, int) = pci_enable;
