#include "plat_i2c_bus.h"
#include "i2c/9x/i2cif.h"

static int valid_extent(plat_u32 size, plat_u32 version, plat_u32 expected,
                        plat_u32 required, plat_u32 returned)
{
    return version == expected && size >= required && size <= returned;
}

int PLAT_CALL PlatI2cBusValid(const PLAT_I2C_BUS *bus, plat_u32 returned)
{
    if (!bus || returned < 2 * sizeof(plat_u32) ||
        !valid_extent(bus->Size, bus->Version, PLAT_I2C_BUS_VERSION,
                      sizeof(*bus), returned))
        return 0;

    return bus->Reference && bus->Release && bus->Inventory && bus->Open &&
           bus->Close && bus->Write && bus->Read && bus->WriteRead &&
           bus->Evaluate && bus->Gpio && bus->Poll && bus->State && bus->Attached;
}

int PLAT_CALL i2c_bus_if_v2_valid(const struct i2c_bus_if *bus, int need_v2)
{
    const struct i2c_bus_if_v2 *extended;
    plat_u32 required = need_v2 ? sizeof(*extended) : sizeof(*bus);

    /* The flat transport verifies that the fixed header is readable and
       maps the advertised extent before passing the pointer here. */
    if (!bus || !valid_extent(bus->size, bus->version, I2C_IF_VERSION,
                              required, (plat_u32)-1))
        return 0;
    if (!bus->addref || !bus->release || !bus->inventory || !bus->open_bus ||
        !bus->xfer || !bus->gpio_get || !bus->gpio_set || !bus->register_client ||
        !bus->unregister_client)
        return 0;
    if (!need_v2)
        return 1;

    extended = (const struct i2c_bus_if_v2 *)bus;
    return extended->target_inventory && extended->target_open &&
           extended->target_close && extended->target_xfer && extended->target_gpio &&
           extended->target_evaluate && extended->target_poll && extended->target_state &&
           extended->target_attached && extended->logical_acquire;
}

int PLAT_CALL i2c_bus_if_acpi_valid(const struct i2c_bus_if *bus)
{
    const struct i2c_bus_if_v3 *extended;

    if (!i2c_bus_if_v2_valid(bus, 1) || bus->size < sizeof(*extended))
        return 0;

    extended = (const struct i2c_bus_if_v3 *)bus;
    return extended->acpi_identity && extended->acpi_input_nodes;
}
