#pragma pack(push, 1)
#include "i2c/9x/acpi_hidi2c.h"
struct pack_probe { char pad; int value; };
#pragma pack(pop)

#include "i2c_layout.h"
CHECK(pack_restored, offsetof(struct pack_probe, value) == 1);
typedef struct acpi_hidi2c acpi_shape;
RECORD(acpi_shape, acpi_shape, 240, 4);
FIELD(acpi_shape, seg, 0);
FIELD(acpi_shape, hid, 5);
FIELD(acpi_shape, addr, 14);
FIELD(acpi_shape, naddr, 24);
FIELD(acpi_shape, speed, 28);
FIELD(acpi_shape, bus, 32);
FIELD(acpi_shape, descreg, 64);
FIELD(acpi_shape, gpin, 66);
FIELD(acpi_shape, gctl, 68);
FIELD(acpi_shape, resource, 100);
FIELD(acpi_shape, nresource, 236);
FIELD(acpi_shape, incomplete, 237);
FIELD(acpi_shape, gflags, 238);
/* C89 has no spelling for the anonymous element type. */
CHECK(resource_size, sizeof(((acpi_shape *)0)->resource[0]) == 34);
CHECK(resource_addr, offsetof(acpi_shape, resource[0].addr) == 100);
CHECK(resource_path, offsetof(acpi_shape, resource[0].path) == 102);
CHECK(resource_stride, offsetof(acpi_shape, resource[1]) == 134);
typedef struct { char pad; struct { plat_u16 addr; char path[32]; } value; } resource_probe;
CHECK(resource_alignment, offsetof(resource_probe, value) == 2);
