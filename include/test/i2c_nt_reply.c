#include "i2c/nt/i2cif.h"

extern const PLAT_I2C_BUS fixture_logical;
int fixture_nt_dropped;

static void TEST_NT_CALL nt_drop(const PLAT_I2C_BUS *bus)
{
    if (bus == &fixture_logical)
        ++fixture_nt_dropped;
}

const PLAT_I2C_ACQUIRE_REPLY fixture_nt_reply = {
    sizeof(PLAT_I2C_ACQUIRE_REPLY), PLAT_I2C_ACQUIRE_VERSION,
    &fixture_logical, nt_drop
};
