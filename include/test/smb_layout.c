#pragma pack(push, 1)
#include "plat_smb_bus.h"

struct smb_pack_probe { char pad; plat_u32 value; };
#pragma pack(pop)

#include <stddef.h>

struct pcidev_alignment { char c; struct pcidev p; };

#define CHECK(name, condition) typedef char check_##name[(condition) ? 1 : -1]
CHECK(version, PLAT_SMB_BUS_VERSION == 1);
CHECK(host, sizeof(PLAT_SMB_HOST) == 4);
CHECK(window, sizeof(PLAT_SMB_WINDOW) == 4);
CHECK(packing, offsetof(struct smb_pack_probe, value) == 1);
CHECK(alignment, offsetof(struct pcidev_alignment, p) == 4);
CHECK(size, sizeof(struct pcidev) == 36);
#define FIELD(name, offset) CHECK(name, offsetof(struct pcidev, name) == offset)
FIELD(bus, 0);
FIELD(dev, 1);
FIELD(fn, 2);
FIELD(irq, 3);
FIELD(vendor, 4);
FIELD(device, 6);
FIELD(cls, 8);
FIELD(sub, 9);
FIELD(prog, 10);
FIELD(rev, 11);
FIELD(bar, 12);
CHECK(bar_width, sizeof(((struct pcidev *)0)->bar[0]) == 4);
