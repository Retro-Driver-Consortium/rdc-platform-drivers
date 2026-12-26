#include "i2c/9x/i2cif.h"

int fixture_calls;

static int PLAT_CALL flat_addref(plat_u32 arg0, const struct i2c_client * arg1)
{
    (void)arg0;
    (void)arg1;
    ++fixture_calls;
    return 1;
}

static void PLAT_CALL flat_release(plat_u32 arg0, const struct i2c_client * arg1)
{
    (void)arg0;
    (void)arg1;
    ++fixture_calls;
}

static void PLAT_CALL flat_inventory(struct i2c_inventory_entry * arg0, int arg1, plat_u32 arg2, int * arg3, int * arg4)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    ++fixture_calls;
}

static i2c_handle PLAT_CALL flat_open_bus(const char * arg0, plat_u32 arg1)
{
    (void)arg0;
    (void)arg1;
    ++fixture_calls;
    return 1;
}

static int PLAT_CALL flat_xfer(i2c_handle arg0, int arg1, const plat_u8 * arg2, int arg3, plat_u8 * arg4, int arg5)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    (void)arg5;
    ++fixture_calls;
    return 1;
}

static int PLAT_CALL flat_gpio_get(const char * arg0, plat_u16 arg1)
{
    (void)arg0;
    (void)arg1;
    ++fixture_calls;
    return 1;
}

static int PLAT_CALL flat_gpio_set(const char * arg0, plat_u16 arg1, int arg2)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    ++fixture_calls;
    return 1;
}

static int PLAT_CALL flat_register_client(const struct i2c_client * arg0)
{
    (void)arg0;
    ++fixture_calls;
    return 1;
}

static void PLAT_CALL flat_unregister_client(const struct i2c_client * arg0)
{
    (void)arg0;
    ++fixture_calls;
}

static int PLAT_CALL flat_target_inventory(const struct i2c_client * arg0, plat_u32 * arg1, plat_u16 arg2, struct i2c_inventory_entry * arg3, plat_u32 * arg4, plat_u16 * arg5, plat_u8 * arg6, plat_u8 * arg7)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    (void)arg5;
    (void)arg6;
    (void)arg7;
    ++fixture_calls;
    return 1;
}

static int PLAT_CALL flat_target_open(const struct i2c_client * arg0, i2c_handle arg1, const struct i2c_inventory_entry * arg2, plat_u32 arg3, plat_u8 arg4, plat_u8 arg5, PLAT_I2C_TARGET * arg6, PLAT_I2C_TARGET_INFO * arg7)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    (void)arg5;
    (void)arg6;
    (void)arg7;
    ++fixture_calls;
    return 1;
}

static void PLAT_CALL flat_target_close(const struct i2c_client * arg0, PLAT_I2C_TARGET arg1)
{
    (void)arg0;
    (void)arg1;
    ++fixture_calls;
}

static int PLAT_CALL flat_target_xfer(const struct i2c_client * arg0, PLAT_I2C_TARGET arg1, const plat_u8 * arg2, plat_u16 arg3, plat_u8 * arg4, plat_u16 arg5, plat_u16 * arg6, plat_u8 * arg7)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    (void)arg5;
    (void)arg6;
    (void)arg7;
    ++fixture_calls;
    return 1;
}

static int PLAT_CALL flat_target_gpio(const struct i2c_client * arg0, PLAT_I2C_TARGET arg1, plat_u8 arg2, plat_u8 * arg3)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    ++fixture_calls;
    return 1;
}

static int PLAT_CALL flat_target_evaluate(const struct i2c_client * arg0, PLAT_I2C_TARGET arg1, plat_u8 arg2, plat_u32 * arg3)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    ++fixture_calls;
    return 1;
}

static int PLAT_CALL flat_target_poll(const struct i2c_client * arg0, PLAT_I2C_TARGET arg1, plat_u8 arg2, plat_u8 * arg3, plat_u16 arg4, plat_u16 * arg5, plat_u8 * arg6)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    (void)arg5;
    (void)arg6;
    ++fixture_calls;
    return 1;
}

static int PLAT_CALL flat_target_state(const struct i2c_client * arg0, PLAT_I2C_TARGET arg1)
{
    (void)arg0;
    (void)arg1;
    ++fixture_calls;
    return 1;
}

static void PLAT_CALL flat_target_attached(const struct i2c_client * arg0, PLAT_I2C_TARGET arg1)
{
    (void)arg0;
    (void)arg1;
    ++fixture_calls;
}

static int PLAT_CALL flat_logical_acquire(const struct i2c_client * arg0, PLAT_I2C_FLAT_ACQUIRE_REPLY * arg1)
{
    (void)arg0;
    (void)arg1;
    ++fixture_calls;
    return 1;
}

const struct i2c_bus_if_v2 fixture_flat = {
    { sizeof(struct i2c_bus_if_v2), I2C_IF_VERSION,
    flat_addref,
    flat_release,
    flat_inventory,
    flat_open_bus,
    flat_xfer,
    flat_gpio_get,
    flat_gpio_set,
    flat_register_client,
    flat_unregister_client },
    flat_target_inventory,
    flat_target_open,
    flat_target_close,
    flat_target_xfer,
    flat_target_gpio,
    flat_target_evaluate,
    flat_target_poll,
    flat_target_state,
    flat_target_attached,
    flat_logical_acquire
};

extern const PLAT_I2C_BUS fixture_logical;
unsigned int fixture_client_seen;

static void __watcall client_attach(plat_u32 owner)
{
    if (owner == 0x1234)
        fixture_client_seen |= 1U;
}

static void __watcall client_detach(plat_u32 owner, int hw)
{
    if (owner == 0x1234 && hw == 1)
        fixture_client_seen |= 2U;
}

static void __watcall client_suspend(plat_u32 owner)
{
    if (owner == 0x1234)
        fixture_client_seen |= 4U;
}

static void __watcall client_resume(plat_u32 owner)
{
    if (owner == 0x1234)
        fixture_client_seen |= 8U;
}

static void __watcall client_shutdown(void)
{
    fixture_client_seen |= 16U;
}

static void __watcall flat_drop(const PLAT_I2C_BUS *bus)
{
    if (bus == &fixture_logical)
        fixture_client_seen |= 32U;
}

const struct i2c_client fixture_client = {
    client_attach, client_detach, client_suspend, client_resume, client_shutdown
};

const PLAT_I2C_FLAT_ACQUIRE_REPLY fixture_flat_reply = {
    sizeof(PLAT_I2C_FLAT_ACQUIRE_REPLY), PLAT_I2C_FLAT_ACQUIRE_VERSION,
    &fixture_logical, flat_drop
};
