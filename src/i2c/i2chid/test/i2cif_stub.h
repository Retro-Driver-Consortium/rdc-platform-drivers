/* Keep the platform HID tests focused on the direct controller path. */
#include "../../../core/i2cbus.h"
#include "../../../core/i2cif_private.h"

static u32 deferred_owner, published_owner;
static i2cif_finish deferred_finish;
static int publications;
static void (*stub_revoke)(u32 owner);

void i2c_bus_revoke(u32 owner)
{
    if (stub_revoke) stub_revoke(owner);
}

int i2c_bus_next(int *slot, u32 *owner, u32 *key)
{
    (void)slot; (void)owner; (void)key;
    return 0;
}
int i2cif_discovery_idle(u32 owner) { (void)owner; return 0; }
int i2cif_address_held(u32 owner, u32 key, u8 address)
{
    (void)owner; (void)key; (void)address;
    return 0;
}
int i2c_discovery_probe(struct i2cbus *bus, u8 address)
{
    (void)bus; (void)address;
    return -1;
}
void i2c_store_fallback(struct i2cbus *bus, unsigned ack, int complete)
{
    (void)bus; (void)ack; (void)complete;
}
int acpi_hid_i2c_discover(struct acpi_hidi2c *out, int max, u32 (*rates)[4])
{
    int i, n = acpi_hid_i2c_owner(out, max);
    unsigned j;
    for (i = 0; i < n; i++)
        for (j = 0; j < 4; j++) rates[i][j] = out[i].speed;
    return n;
}
#if PLAT_ACPI_IDENT_ENABLED
#include "../../../core/acpi_int.h"
int acpi_hid_i2c_discover_ident(struct acpi_hidi2c *out, int max, u32 (*rates)[4],
                              struct acpi_ident_node *nodes)
{
    memset(nodes, ACPI_IDENT_NONE, max * sizeof(*nodes));
    return acpi_hid_i2c_discover(out, max, rates);
}
void i2cif_identity_join(const struct acpi_ident_node *nodes, unsigned count, u8 *indexes)
{ (void)nodes; (void)count; (void)indexes; }
#endif
int i2c_bus_lookup(const char *path, u32 bdf, u32 *owner, u32 *key)
{
    if (path) i2c_resolve(path, &bdf);
    *owner = *key = bdf;
    return bdf != I2C_OWN_UNKNOWN;
}

void i2cif_legacy_started(void) {}
static int stub_suspended;
static void (*stub_stopping)(u32 owner, int hw, i2cif_finish finish);
int i2cif_owner_is_suspended(u32 owner) { (void)owner; return stub_suspended; }
void i2cif_owner_started(u32 owner)
{
    published_owner = owner;
    publications++;
}
int i2cif_stop_pending(u32 owner)
{
    return deferred_finish && (owner == deferred_owner || owner == I2C_OWN_ALL);
}
int i2cif_owner_stop_later(u32 owner, i2cif_finish finish)
{
    deferred_owner = owner;
    deferred_finish = finish;
    i2c_bus_revoke(owner);
    return 0;
}
int i2cif_owner_suspend_later(u32 owner, i2cif_finish finish)
{
    return i2cif_owner_stop_later(owner, finish);
}
int i2cif_owner_stopping(u32 owner, int hw, i2cif_finish finish)
{
    if (stub_stopping) stub_stopping(owner, hw, finish);
    if (finish) finish(owner, hw);
    return 1;
}
int i2cif_owner_suspended(u32 owner, int hw, i2cif_finish finish)
{
    finish(owner, hw);
    return 1;
}
void i2cif_pump(void)
{
    i2cif_finish finish = deferred_finish;
    if (!finish) return;
    deferred_finish = NULL;
    finish(deferred_owner, 0);
}
int i2cif_shutdown(i2cif_finish finish)
{
    finish(I2C_OWN_ALL, 1);
    return 1;
}
