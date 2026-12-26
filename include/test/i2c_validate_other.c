#include "i2c/9x/i2cif.h"

extern const PLAT_I2C_BUS fixture_logical;
extern const struct i2c_bus_if_v2 fixture_flat;

int i2c_validate_other(void)
{
    return PlatI2cBusValid(&fixture_logical, sizeof fixture_logical) &&
           i2c_bus_if_v2_valid(&fixture_flat.v1, 1);
}
