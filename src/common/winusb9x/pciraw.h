#ifndef PCIRAW_H
#define PCIRAW_H

#include "plat_smb_bus.h"

PLAT_EXTERN_C void PLAT_CALL pci_enable(struct pcidev *, int mem, int io, int master);
PLAT_EXTERN_C void PLAT_CALL pci_wr8(int bus, int dev, int fn, int off, plat_u8 value);

#endif /* PCIRAW_H */
