/* PLAT.386 discovery fixture with a genuinely inaccessible next page. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include "i2c/9x/i2cif.h"
#include "plat_i2c_bus.h"

static int mapped_bus_valid(const struct i2c_bus_if *bus, plat_u32 mapped)
{
    return mapped >= 2 * sizeof(plat_u32) && bus->size <= mapped &&
           i2c_bus_if_v2_valid(bus, 1);
}

int test_386_mapping(const struct i2c_bus_if *bus)
{
    SYSTEM_INFO system;
    char *pages, *edge;
    unsigned i;
    int ok;
    const unsigned lengths[] = {0, 4, 8, sizeof(struct i2c_bus_if_v2) - 4,
                                sizeof(struct i2c_bus_if_v2), sizeof(struct i2c_bus_if_v3)};

    GetSystemInfo(&system);
    pages = VirtualAlloc(NULL, 2 * system.dwPageSize, MEM_RESERVE, PAGE_NOACCESS);
    if (!pages) return 0;
    edge = pages + system.dwPageSize;
    ok = VirtualAlloc(pages, system.dwPageSize, MEM_COMMIT, PAGE_READWRITE) != NULL;
    if (ok) {
        for (i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
            unsigned n = lengths[i];
            unsigned copy = n < bus->size ? n : bus->size;
            if (copy) memcpy(edge - n, bus, copy);
            if (mapped_bus_valid((const struct i2c_bus_if *)(edge - n), n) !=
                    (n >= bus->size)) ok = 0;
        }
    }
    VirtualFree(pages, 0, MEM_RELEASE);
    return ok;
}

/* Model the owner's data and code objects with real host mappings. The
   second code object is executable but belongs to a different VxD. */
int test_386_logical_mapping(const PLAT_I2C_FLAT_ACQUIRE_REPLY *reply, unsigned fixture,
                            int (*validate)(const PLAT_I2C_FLAT_ACQUIRE_REPLY *,
                                            plat_u32, plat_u32, plat_u32),
                            plat_u32 low, plat_u32 high)
{
    SYSTEM_INFO system;
    PLAT_I2C_FLAT_ACQUIRE_REPLY copy;
    PLAT_I2C_BUS table;
    char *pages, *edge;
    void *foreign = NULL;
    unsigned mapped = sizeof(table);
    int valid = -1;

    GetSystemInfo(&system);
    pages = VirtualAlloc(NULL, 2 * system.dwPageSize, MEM_RESERVE, PAGE_NOACCESS);
    if (!pages) return -1;
    edge = pages + system.dwPageSize;
    if (!VirtualAlloc(pages, system.dwPageSize, MEM_COMMIT, PAGE_READWRITE))
        goto done;

    copy = *reply;
    table = *reply->Bus;
    switch (fixture) {
    case 0:
        mapped = 2; /* Even the Size member crosses the guard page. */
        break;
    case 1:
        table.Size += sizeof(plat_u32); /* Advertised tail crosses the guard. */
        break;
    case 2:
        /* A mapped header advertises an extent that wraps the flat address. */
        table.Size = (plat_u32)-1;
        break;
    case 3:
        foreign = VirtualAlloc(NULL, system.dwPageSize, MEM_RESERVE | MEM_COMMIT,
                               PAGE_EXECUTE_READ);
        if (!foreign || ((plat_u32)foreign >= low && (plat_u32)foreign <= high))
            goto done;
        table.Release = (void (*)(const PLAT_I2C_BUS *))foreign;
        break;
    default:
        goto done;
    }
    memcpy(edge - mapped, &table, mapped);
    copy.Bus = (const PLAT_I2C_BUS *)(edge - mapped);
    /* Use the alleged byte count to isolate address arithmetic in the wrap case. */
    valid = validate(&copy, fixture == 2 ? table.Size : mapped, low, high);
done:
    if (foreign) VirtualFree(foreign, 0, MEM_RELEASE);
    VirtualFree(pages, 0, MEM_RELEASE);
    return valid;
}
