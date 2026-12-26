#include "i2c/9x/i2cif.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const PLAT_I2C_BUS fixture_logical;
extern const struct i2c_bus_if_v2 fixture_flat;
extern int fixture_calls;
extern const struct i2c_client fixture_client;
extern const PLAT_I2C_FLAT_ACQUIRE_REPLY fixture_flat_reply;
extern unsigned int fixture_client_seen;
int i2c_validate_other(void);
int i2c_logical_calls(void);

#define EXPECT(test) do { if (!(test)) { puts(#test); exit(1); } } while (0)
#define MISSING(table, field, test) \
    do { (table).field = 0; EXPECT(!(test)); } while (0)

static void logical_tests(char *edge)
{
    struct { PLAT_I2C_BUS bus; plat_u32 extra; } extended;
    PLAT_I2C_BUS *tail = (PLAT_I2C_BUS *)(edge - 8);

    EXPECT(!PlatI2cBusValid(0, sizeof(PLAT_I2C_BUS)));
    EXPECT(!PlatI2cBusValid((const PLAT_I2C_BUS *)edge, 0));
    EXPECT(!PlatI2cBusValid((const PLAT_I2C_BUS *)(edge - 4), 4));
    memcpy(tail, &fixture_logical, 8);
    EXPECT(!PlatI2cBusValid(tail, 8));
    extended.bus = fixture_logical;
    extended.bus.Version++;
    EXPECT(!PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    extended.bus.Size--;
    EXPECT(!PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus.Size = sizeof extended;
    EXPECT(!PlatI2cBusValid(&extended.bus, sizeof extended.bus));
    EXPECT(PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    MISSING(extended.bus, Reference, PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    MISSING(extended.bus, Release, PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    MISSING(extended.bus, Inventory, PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    MISSING(extended.bus, Open, PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    MISSING(extended.bus, Close, PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    MISSING(extended.bus, Write, PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    MISSING(extended.bus, Read, PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    MISSING(extended.bus, WriteRead, PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    MISSING(extended.bus, Evaluate, PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    MISSING(extended.bus, Gpio, PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    MISSING(extended.bus, Poll, PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    MISSING(extended.bus, State, PlatI2cBusValid(&extended.bus, sizeof extended));
    extended.bus = fixture_logical;
    MISSING(extended.bus, Attached, PlatI2cBusValid(&extended.bus, sizeof extended));
}

static void flat_tests(char *edge)
{
    struct { struct i2c_bus_if_v2 bus; plat_u32 extra; } extended;
    struct i2c_bus_if *tail;

    EXPECT(!i2c_bus_if_v2_valid(0, 0));
    EXPECT(!i2c_bus_if_v2_valid(0, 1));
    tail = (struct i2c_bus_if *)(edge - 8);
    memcpy(tail, &fixture_flat.v1, 8);
    tail->size = 8;
    EXPECT(!i2c_bus_if_v2_valid(tail, 0));
    tail = (struct i2c_bus_if *)(edge - 44);
    memcpy(tail, &fixture_flat.v1, 44);
    tail->size = 44;
    EXPECT(i2c_bus_if_v2_valid(tail, 0));
    EXPECT(!i2c_bus_if_v2_valid(tail, 1));
    EXPECT(!i2c_bus_if_v2_valid(tail, 2));
    tail = (struct i2c_bus_if *)(edge - 80);
    memcpy(tail, &fixture_flat, 80);
    tail->size = 80;
    EXPECT(!i2c_bus_if_v2_valid(tail, 1));

    extended.bus = fixture_flat;
    extended.bus.v1.version++;
    EXPECT(!i2c_bus_if_v2_valid(&extended.bus.v1, 0));
    EXPECT(!i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    extended.bus = fixture_flat;
    extended.bus.v1.size = 43;
    EXPECT(!i2c_bus_if_v2_valid(&extended.bus.v1, 0));
    extended.bus.v1.size = sizeof extended;
    EXPECT(i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    extended.bus = fixture_flat;
    MISSING(extended.bus, v1.addref, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    EXPECT(!i2c_bus_if_v2_valid(&extended.bus.v1, 0));
    extended.bus = fixture_flat;
    MISSING(extended.bus, v1.release, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    EXPECT(!i2c_bus_if_v2_valid(&extended.bus.v1, 0));
    extended.bus = fixture_flat;
    MISSING(extended.bus, v1.inventory, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    EXPECT(!i2c_bus_if_v2_valid(&extended.bus.v1, 0));
    extended.bus = fixture_flat;
    MISSING(extended.bus, v1.open_bus, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    EXPECT(!i2c_bus_if_v2_valid(&extended.bus.v1, 0));
    extended.bus = fixture_flat;
    MISSING(extended.bus, v1.xfer, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    EXPECT(!i2c_bus_if_v2_valid(&extended.bus.v1, 0));
    extended.bus = fixture_flat;
    MISSING(extended.bus, v1.gpio_get, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    EXPECT(!i2c_bus_if_v2_valid(&extended.bus.v1, 0));
    extended.bus = fixture_flat;
    MISSING(extended.bus, v1.gpio_set, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    EXPECT(!i2c_bus_if_v2_valid(&extended.bus.v1, 0));
    extended.bus = fixture_flat;
    MISSING(extended.bus, v1.register_client, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    EXPECT(!i2c_bus_if_v2_valid(&extended.bus.v1, 0));
    extended.bus = fixture_flat;
    MISSING(extended.bus, v1.unregister_client, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    EXPECT(!i2c_bus_if_v2_valid(&extended.bus.v1, 0));
    extended.bus = fixture_flat;
    MISSING(extended.bus, target_inventory, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    extended.bus = fixture_flat;
    MISSING(extended.bus, target_open, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    extended.bus = fixture_flat;
    MISSING(extended.bus, target_close, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    extended.bus = fixture_flat;
    MISSING(extended.bus, target_xfer, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    extended.bus = fixture_flat;
    MISSING(extended.bus, target_gpio, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    extended.bus = fixture_flat;
    MISSING(extended.bus, target_evaluate, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    extended.bus = fixture_flat;
    MISSING(extended.bus, target_poll, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    extended.bus = fixture_flat;
    MISSING(extended.bus, target_state, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    extended.bus = fixture_flat;
    MISSING(extended.bus, target_attached, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    extended.bus = fixture_flat;
    EXPECT(i2c_bus_if_v2_valid(&extended.bus.v1, 2));
    MISSING(extended.bus, logical_acquire, i2c_bus_if_v2_valid(&extended.bus.v1, 1));
    EXPECT(i2c_bus_if_v2_valid(&extended.bus.v1, 0));
}

static int PLAT_CALL test_identity(const struct i2c_client *client,
                                   const PLAT_I2C_BUS *bus, plat_u32 snapshot,
                                   plat_u32 key, PLAT_ACPI_IDENT *out)
{
    (void)client; (void)bus; (void)snapshot; (void)key; (void)out;
    return PLAT_I2C_UNSUPPORTED;
}

static int PLAT_CALL test_nodes(const struct i2c_client *client, plat_u16 index,
                                PLAT_ACPI_NODE *out, plat_u16 *total, plat_u8 *complete)
{
    (void)client; (void)index; (void)out; (void)total; (void)complete;
    return PLAT_I2C_UNSUPPORTED;
}

static void acpi_tests(char *edge)
{
    struct i2c_bus_if_v3 table;
    struct i2c_bus_if *prefix = &table.v2.v1;
    struct i2c_bus_if *short_table = (struct i2c_bus_if *)(edge - 84);

    table.v2 = fixture_flat;
    table.acpi_identity = test_identity;
    table.acpi_input_nodes = test_nodes;
    prefix->size = sizeof(table);
    EXPECT(i2c_bus_if_acpi_valid(prefix));
    EXPECT(i2c_bus_if_v2_valid(prefix, 1));
    EXPECT(!i2c_bus_if_acpi_valid(0));

    memcpy(short_table, prefix, 84);
    short_table->size = 84;
    EXPECT(i2c_bus_if_v2_valid(short_table, 1));
    EXPECT(!i2c_bus_if_acpi_valid(short_table));
    prefix->size--;
    EXPECT(!i2c_bus_if_acpi_valid(prefix));
    prefix->size++;
    MISSING(table, acpi_identity, i2c_bus_if_acpi_valid(prefix));
    table.acpi_identity = test_identity;
    MISSING(table, acpi_input_nodes, i2c_bus_if_acpi_valid(prefix));
    table.acpi_input_nodes = test_nodes;
    MISSING(table, v2.logical_acquire, i2c_bus_if_acpi_valid(prefix));
    EXPECT(i2c_bus_if_v2_valid(prefix, 0));
}

static void call_slots(void)
{
    EXPECT(fixture_flat.v1.addref(0, 0) == 1);
    fixture_flat.v1.release(0, 0);
    fixture_flat.v1.inventory(0, 0, 0, 0, 0);
    EXPECT(fixture_flat.v1.open_bus(0, 0) == 1);
    EXPECT(fixture_flat.v1.xfer(0, 0, 0, 0, 0, 0) == 1);
    EXPECT(fixture_flat.v1.gpio_get(0, 0) == 1);
    EXPECT(fixture_flat.v1.gpio_set(0, 0, 0) == 1);
    EXPECT(fixture_flat.v1.register_client(0) == 1);
    fixture_flat.v1.unregister_client(0);
    EXPECT(fixture_flat.target_inventory(0, 0, 0, 0, 0, 0, 0, 0) == 1);
    EXPECT(fixture_flat.target_open(0, 0, 0, 0, 0, 0, 0, 0) == 1);
    fixture_flat.target_close(0, 0);
    EXPECT(fixture_flat.target_xfer(0, 0, 0, 0, 0, 0, 0, 0) == 1);
    EXPECT(fixture_flat.target_gpio(0, 0, 0, 0) == 1);
    EXPECT(fixture_flat.target_evaluate(0, 0, 0, 0) == 1);
    EXPECT(fixture_flat.target_poll(0, 0, 0, 0, 0, 0, 0) == 1);
    EXPECT(fixture_flat.target_state(0, 0) == 1);
    fixture_flat.target_attached(0, 0);
    EXPECT(fixture_flat.logical_acquire(0, 0) == 1);
    EXPECT(fixture_calls == 19);
    fixture_client.attach(0x1234);
    fixture_client.detach(0x1234, 1);
    fixture_client.suspend(0x1234);
    fixture_client.resume(0x1234);
    fixture_client.shutdown();
    EXPECT(fixture_flat_reply.Bus == &fixture_logical);
    fixture_flat_reply.Drop(fixture_flat_reply.Bus);
    EXPECT(fixture_client_seen == 63);
}

int main(void)
{
    SYSTEM_INFO info;
    char *pages;

    GetSystemInfo(&info);
    pages = VirtualAlloc(0, 2 * info.dwPageSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(pages != 0);
    EXPECT(VirtualAlloc(pages, info.dwPageSize, MEM_COMMIT, PAGE_READWRITE) == pages);
    logical_tests(pages + info.dwPageSize);
    flat_tests(pages + info.dwPageSize);
    acpi_tests(pages + info.dwPageSize);
    EXPECT(VirtualFree(pages, 0, MEM_RELEASE));
    EXPECT(i2c_validate_other());
    EXPECT(i2c_logical_calls() == 0);
    call_slots();
    return 0;
}
