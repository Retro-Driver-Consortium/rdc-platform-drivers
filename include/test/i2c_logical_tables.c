#include "plat_i2c_bus.h"

int fixture_logical_calls;

static void TEST_CALL logical_Reference(const PLAT_I2C_BUS * arg0)
{
    (void)arg0;
    ++fixture_logical_calls;
}

static void TEST_CALL logical_Release(const PLAT_I2C_BUS * arg0)
{
    (void)arg0;
    ++fixture_logical_calls;
}

static int TEST_CALL logical_Inventory(const PLAT_I2C_BUS * arg0, plat_u16 arg1, PLAT_I2C_CANDIDATE * arg2, plat_u16 * arg3, plat_u8 * arg4, plat_u8 * arg5)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    (void)arg5;
    ++fixture_logical_calls;
    return 1;
}

static int TEST_CALL logical_Open(const PLAT_I2C_BUS * arg0, plat_u32 arg1, PLAT_I2C_TARGET * arg2, PLAT_I2C_TARGET_INFO * arg3)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    ++fixture_logical_calls;
    return 1;
}

static void TEST_CALL logical_Close(const PLAT_I2C_BUS * arg0, PLAT_I2C_TARGET arg1)
{
    (void)arg0;
    (void)arg1;
    ++fixture_logical_calls;
}

static int TEST_CALL logical_Write(const PLAT_I2C_BUS * arg0, PLAT_I2C_TARGET arg1, const plat_u8 * arg2, plat_u16 arg3, plat_u8 * arg4)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    ++fixture_logical_calls;
    return 1;
}

static int TEST_CALL logical_Read(const PLAT_I2C_BUS * arg0, PLAT_I2C_TARGET arg1, plat_u8 * arg2, plat_u16 arg3, plat_u16 * arg4, plat_u8 * arg5)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    (void)arg5;
    ++fixture_logical_calls;
    return 1;
}

static int TEST_CALL logical_WriteRead(const PLAT_I2C_BUS * arg0, PLAT_I2C_TARGET arg1, const plat_u8 * arg2, plat_u16 arg3, plat_u8 * arg4, plat_u16 arg5, plat_u16 * arg6, plat_u8 * arg7)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    (void)arg5;
    (void)arg6;
    (void)arg7;
    ++fixture_logical_calls;
    return 1;
}

static int TEST_CALL logical_Evaluate(const PLAT_I2C_BUS * arg0, PLAT_I2C_TARGET arg1, plat_u8 arg2, plat_u32 * arg3)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    ++fixture_logical_calls;
    return 1;
}

static int TEST_CALL logical_Gpio(const PLAT_I2C_BUS * arg0, PLAT_I2C_TARGET arg1, plat_u8 arg2, plat_u8 * arg3)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    ++fixture_logical_calls;
    return 1;
}

static int TEST_CALL logical_Poll(const PLAT_I2C_BUS * arg0, PLAT_I2C_TARGET arg1, plat_u8 arg2, plat_u8 * arg3, plat_u16 arg4, plat_u16 * arg5, plat_u8 * arg6)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    (void)arg5;
    (void)arg6;
    ++fixture_logical_calls;
    return 1;
}

static int TEST_CALL logical_State(const PLAT_I2C_BUS * arg0, PLAT_I2C_TARGET arg1)
{
    (void)arg0;
    (void)arg1;
    ++fixture_logical_calls;
    return 1;
}

static void TEST_CALL logical_Attached(const PLAT_I2C_BUS * arg0, PLAT_I2C_TARGET arg1)
{
    (void)arg0;
    (void)arg1;
    ++fixture_logical_calls;
}

const PLAT_I2C_BUS fixture_logical = {
    sizeof(PLAT_I2C_BUS), PLAT_I2C_BUS_VERSION,
    logical_Reference,
    logical_Release,
    logical_Inventory,
    logical_Open,
    logical_Close,
    logical_Write,
    logical_Read,
    logical_WriteRead,
    logical_Evaluate,
    logical_Gpio,
    logical_Poll,
    logical_State,
    logical_Attached
};
