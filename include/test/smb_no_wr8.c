#include "plat_smb_bus.h"

void (PLAT_CALL *raw_write)(int, int, int, int, plat_u8) = pci_wr8;
