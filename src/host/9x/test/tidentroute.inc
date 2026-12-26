/* Shared AML for all three flat transports. Unrelated controller lifecycle
   fixtures keep their synthetic discovery unless explicitly enabled. */
#include "acpi_int.h"
#include <stdlib.h>

#if PLAT_ACPI_IDENT_ENABLED
#ifdef PLAT_TEST_ROUTED_IDENT
#include "../../../i2c/i2chid/test/acpiidtables.inc"

static struct {
    unsigned allocations, collections;
    u32 size[3];
    int alloc_gate[3], alloc_mask[3], collect_gate, collect_mask;
} route_start;
static int route_start_case;

static int route_start_alloc(u32 size)
{
    if (route_start_case && route_start.allocations++ < 3) {
        unsigned i = route_start.allocations - 1;
        route_start.size[i] = size;
        route_start.alloc_gate[i] = ROUTE_IRQ_DEPTH;
        route_start.alloc_mask[i] = ROUTE_LOADER_MASK;
    }
    return (route_start_case == 2 && size == 12960) ||
           (route_start_case == 3 && size == ACPI_IDENT_SCRATCH_BYTES);
}
#endif
static void *identity_fixture_mmio(u32 phys, u32 size)
{
#ifdef PLAT_TEST_ROUTED_IDENT
    return ident_table_mmio(phys, size);
#else
    (void)phys; (void)size;
    return NULL;
#endif
}

static void identity_fixture_strlcpy(char *out, const char *source, u32 size)
{
    if (!size) return;
    while (--size && *source) *out++ = *source++;
    *out = 0;
}

#define plat_mmio identity_fixture_mmio
#define strlcpy identity_fixture_strlcpy
#define acpi_hid_i2c identity_fixture_legacy
#define acpi_hid_i2c_owner identity_fixture_owner
#define acpi_hid_i2c_discover identity_fixture_discover
#define acpi_hid_i2c_discover_ident identity_fixture_discover_ident
#define acpi_ident_collect identity_fixture_collect
#include "../../../common/winusb9x/acpi.c"
#undef acpi_ident_collect
#undef acpi_hid_i2c_discover_ident
#undef acpi_hid_i2c_discover
#undef acpi_hid_i2c_owner
#undef acpi_hid_i2c
#undef strlcpy
#undef plat_mmio

static const u8 route_keyboard[] = {
    0x5b, 0x82, 0x0f, 'K','E','Y','0',
    0x08, '_','H','I','D', 0x0c, 0x41, 0xd0, 0x03, 0x03
};
static const u8 route_controller[] = {0x5b, 0x82, 5, 'I','2','C','0'};
static const u8 route_pad[] = {
    0x5b, 0x82, 0x4a, 0x04, 0x54, 0x50, 0x44, 0x30, 0x08, 0x5f, 0x48, 0x49,
    0x44, 0x0d, 0x45, 0x4c, 0x41, 0x4e, 0x30, 0x35, 0x30, 0x31, 0x00, 0x08,
    0x5f, 0x43, 0x49, 0x44, 0x12, 0x0c, 0x02, 0x0c, 0x41, 0xd0, 0x0c, 0x50,
    0x0c, 0x41, 0xd0, 0x0f, 0x13, 0x08, 0x5f, 0x43, 0x52, 0x53, 0x11, 0x1d,
    0x0b, 0x19, 0x00, 0x8e, 0x14, 0x00, 0x01, 0x00, 0x01, 0x02, 0x00, 0x00,
    0x01, 0x06, 0x00, 0x80, 0x1a, 0x06, 0x00, 0x2c, 0x00, 0x49, 0x32, 0x43,
    0x30, 0x00, 0x79, 0x00,
};
static u8 route_aml[1024];
static int route_discover;
static unsigned route_length;
#ifdef PLAT_TEST_ROUTED_IDENT
static u8 route_vector[1200000];
static unsigned route_vector_length;
static struct acpi_hidi2c route_devices[ACPI_IDENT_CANDIDATES];
static u8 route_indexes[ACPI_IDENT_CANDIDATES];
static u32 route_rates[ACPI_IDENT_CANDIDATES][4], route_owner;
static int route_count;
#endif

static void identity_fixture_load(void)
{
    unsigned i;
#ifdef PLAT_TEST_ROUTED_IDENT
    if (use_tables) return;
    if (route_vector_length) {
        acpi_aml_tab[0] = route_vector;
        acpi_aml_len[0] = route_vector_length;
        acpi_naml = 1;
        return;
    }
#endif
    if (!route_length) {
        memcpy(route_aml, route_keyboard, sizeof(route_keyboard));
        memcpy(route_aml + sizeof(route_keyboard), route_controller, sizeof(route_controller));
        route_length = sizeof(route_keyboard) + sizeof(route_controller);
        memcpy(route_aml + route_length, route_pad, sizeof(route_pad));
        route_length += sizeof(route_pad);
        for (i = 0; i < 31; i++) {
            memcpy(route_aml + route_length, route_keyboard, sizeof(route_keyboard));
            route_aml[route_length + 3] = 'A' + i / 10;
            route_aml[route_length + 6] = '0' + i % 10;
            route_length += sizeof(route_keyboard);
        }
    }
    acpi_aml_tab[0] = route_aml;
    acpi_aml_len[0] = route_length;
    acpi_naml = 1;
}

void acpi_ident_collect(struct acpi_ident_entry *entries, u16 *total, u8 *complete,
                        const struct acpi_ident_node *nodes, unsigned count, void *index)
{
#ifdef PLAT_TEST_ROUTED_IDENT
    if (route_start_case) {
        route_start.collections++;
        route_start.collect_gate = ROUTE_IRQ_DEPTH;
        route_start.collect_mask = ROUTE_LOADER_MASK;
    }
#endif
    identity_fixture_load();
    identity_fixture_collect(entries, total, complete, nodes, count, index);
}

int acpi_hid_i2c_discover_ident(struct acpi_hidi2c *out, int max, u32 (*rates)[4],
                              struct acpi_ident_node *nodes)
{
    if (route_discover) {
        identity_fixture_load();
        return identity_fixture_discover_ident(out, max, rates, nodes);
    }
    memset(nodes, ACPI_IDENT_NONE, max * sizeof(*nodes));
    return acpi_hid_i2c_discover(out, max, rates);
}

#ifdef PLAT_TEST_ROUTED_IDENT
/* The controller is a host stub. Supply the production AML discovery's
   cache records to the provider with that controller's route and key. */
static int route_cached_devices(void)
{
    return route_vector_length ? route_count : i2c_cached_devices();
}

static void route_cached_device(int i, struct acpi_hidi2c *out)
{
    if (route_vector_length) *out = route_devices[i];
    else i2c_cached_device(i, out);
}

static u32 route_cached_owner(int i)
{
    return route_vector_length ? route_owner : i2c_cached_native_owner(i);
}

static u8 route_cached_identity(int i)
{
    return route_vector_length ? route_indexes[i] : i2c_cached_identity(i);
}

static u32 route_cached_speed(int i, unsigned j)
{
    return route_vector_length ? route_rates[i][j] : i2c_cached_speed(i, j);
}

static int route_cached_route(int i, unsigned j, u32 *owner, u32 *key)
{
    if (!route_vector_length) return i2c_cached_route(i, j, owner, key);
    *owner = *key = route_owner;
    return 1;
}
#endif
#endif
