#ifdef BASELINE_I2C
#include "wdmi2c.h"
#else
#pragma pack(push, 1)
#include "i2c/nt/wdmi2c.h"
struct pack_probe { char pad; int value; };
#pragma pack(pop)
#endif

#include "i2c_layout.h"
CHECK(plat_i2c_pnp_version, PLAT_I2C_PNP_VERSION == 1);
#ifndef BASELINE_I2C
CHECK(pack_restored, offsetof(struct pack_probe, value) == 1);
#endif
RECORD(INTERFACE, INTERFACE, NATIVE(16, 32), PTR_BYTES);
FIELD(INTERFACE, Size, 0);
FIELD(INTERFACE, Version, 2);
FIELD(INTERFACE, Context, PTR_BYTES);
FIELD(INTERFACE, InterfaceReference, 2 * PTR_BYTES);
FIELD(INTERFACE, InterfaceDereference, 3 * PTR_BYTES);
RECORD(PLAT_I2C_INTERFACE, PLAT_I2C_INTERFACE, NATIVE(84, 152), PTR_BYTES);
FIELD(PLAT_I2C_INTERFACE, Header, 0);
FIELD(PLAT_I2C_INTERFACE, Controller, NATIVE(16, 32));
FIELD(PLAT_I2C_INTERFACE, Candidate, NATIVE(20, 36));
FIELD(PLAT_I2C_INTERFACE, Bus, NATIVE(24, 40));
#ifndef BASELINE_I2C
CHECK(plat_i2c_logical_pnp_version, PLAT_I2C_LOGICAL_PNP_VERSION == 1);
RECORD(PLAT_I2C_LOGICAL_INTERFACE, PLAT_I2C_LOGICAL_INTERFACE, NATIVE(20, 40), PTR_BYTES);
FIELD(PLAT_I2C_LOGICAL_INTERFACE, Header, 0);
FIELD(PLAT_I2C_LOGICAL_INTERFACE, Bus, NATIVE(16, 32));
#endif
