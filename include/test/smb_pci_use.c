#include "plat_smb_bus.h"

int smb_old_path(struct pcidev *);
plat_u32 smb_new_path(const struct pcidev *);

int main(void)
{
    struct pcidev p;

    if (smb_old_path(&p) || smb_new_path(&p) != 0x113 ||
        p.bar[0] != 0xf0011310UL)
        return 1;
    return pci_rd16(1, 2, 3, 4) != 0x1304 || pci_rd8(1, 2, 3, 4) != 4;
}
