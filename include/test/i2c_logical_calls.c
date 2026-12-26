#include "plat_i2c_bus.h"

extern const PLAT_I2C_BUS fixture_logical;
extern int fixture_logical_calls;

#define EXPECT(test) do { if (!(test)) return __LINE__; } while (0)

int i2c_logical_calls(void)
{
    fixture_logical.Reference(&fixture_logical);
    fixture_logical.Release(&fixture_logical);
    EXPECT(fixture_logical.Inventory(&fixture_logical, 0, 0, 0, 0, 0) == 1);
    EXPECT(fixture_logical.Open(&fixture_logical, 0, 0, 0) == 1);
    fixture_logical.Close(&fixture_logical, 0);
    EXPECT(fixture_logical.Write(&fixture_logical, 0, 0, 0, 0) == 1);
    EXPECT(fixture_logical.Read(&fixture_logical, 0, 0, 0, 0, 0) == 1);
    EXPECT(fixture_logical.WriteRead(&fixture_logical, 0, 0, 0, 0, 0, 0, 0) == 1);
    EXPECT(fixture_logical.Evaluate(&fixture_logical, 0, 0, 0) == 1);
    EXPECT(fixture_logical.Gpio(&fixture_logical, 0, 0, 0) == 1);
    EXPECT(fixture_logical.Poll(&fixture_logical, 0, 0, 0, 0, 0, 0) == 1);
    EXPECT(fixture_logical.State(&fixture_logical, 0) == 1);
    fixture_logical.Attached(&fixture_logical, 0);
    EXPECT(fixture_logical_calls == 13);
    return 0;
}
