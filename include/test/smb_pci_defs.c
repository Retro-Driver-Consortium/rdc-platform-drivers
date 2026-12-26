#include "plat_smb_bus.h"

int PLAT_CALL pci_fill(struct pcidev *p, int bus, int dev, int fn)
{
    p->bus = (plat_u8)bus;
    p->dev = (plat_u8)dev;
    p->fn = (plat_u8)fn;
    p->bar[0] = pci_rd32(bus, dev, fn, 16);
    return 0;
}

plat_u32 PLAT_CALL pci_rd32(int bus, int dev, int fn, int off)
{
    return 0xf0000000UL | ((plat_u32)bus << 16) |
           ((plat_u32)dev << 11) | ((plat_u32)fn << 8) | (plat_u32)off;
}

plat_u16 PLAT_CALL pci_rd16(int bus, int dev, int fn, int off)
{
    return (plat_u16)pci_rd32(bus, dev, fn, off);
}

plat_u8 PLAT_CALL pci_rd8(int bus, int dev, int fn, int off)
{
    return (plat_u8)pci_rd32(bus, dev, fn, off);
}
