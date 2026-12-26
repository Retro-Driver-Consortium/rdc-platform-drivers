/* modload.c - fixed-address DOS core modules */
#include "core.h"
#include "i2cif_private.h"
#include "evring.h"
#include "winmod.h"
#include "modload.h"

typedef void (PLATMOD_CALL *mod_hook)(void);
typedef int (PLATMOD_CALL *mod_init)(void);

static struct {
    u32 base, size;
    mod_hook poll, irq, shutdown, resume;
    const struct i2c_bus_if *bus;
    const struct i2c_client *pending_client;
} modules[16];
static unsigned nmodules;
static u32 window;
static int suspended;
static struct plat_mod_caps caps;

void mod_window(u32 base)
{
    window = base;
}

static u32 service(u32 id, const struct i2c_bus_if *bus)
{
    switch (id) {
    case PLAT_SVC_KMALLOC: return (u32)kmalloc;
    case PLAT_SVC_KFREE: return (u32)kfree;
    case PLAT_SVC_KPRINTF: return (u32)kprintf;
    case PLAT_SVC_MDELAY: return (u32)mdelay;
    case PLAT_SVC_PLAT_MS: return (u32)plat_ms;
    case PLAT_SVC_OPTS: return (u32)&cb->opts;
    case PLAT_SVC_BUS_IF: return (u32)bus;
    case PLAT_SVC_RING_PUT_POINTER: return (u32)ring_put_pointer;
    case PLAT_SVC_RING_PUT_KEY: return (u32)ring_put_key;
    case PLAT_SVC_CAPS:
        if (!caps.size) {
            caps.version = cb->version;
            caps.word = cb->caps;
            caps.size = sizeof(caps);
        }
        return (u32)&caps;
    case PLAT_SVC_PEER: return (u32)((u8 *)cb + WIN_CB_PEER);
    }
    return 0;
}

static int fits(u32 offset, u32 bytes, u32 size)
{
    return offset >= sizeof(struct winmod_header) && offset <= size && bytes <= size - offset;
}

/* Both ranges have already been bounded to the image or the module window. */
static int overlaps(u32 a, u32 an, u32 b, u32 bn)
{
    return an && bn && a < b + bn && b < a + an;
}

static int entry_fits(u32 offset, const struct winmod_header *h, u32 tablesize)
{
    return !offset || (fits(offset, 1, h->image_size) &&
                       !overlaps(offset, 1, h->imports, tablesize));
}

static mod_hook hook(u32 base, u32 offset)
{
    return offset ? (mod_hook)(base + offset) : NULL;
}

static int refuse(const char *reason)
{
    kprintf("dos: .MOD refused: %s\n", reason);
    return 1;
}

int mod_load(const void *image, u32 size)
{
    const struct winmod_header *h = image;
    const struct winmod_import *imports;
    const struct i2c_client *client = NULL;
    const struct i2c_bus_if *bus = i2cif_get();
    u32 base, tablesize;
    unsigned i;

    if (!window || suspended) return refuse("module window unavailable");
    if (size < sizeof(*h) || size > PLAT_MOD_BYTES || h->image_size != size)
        return refuse("invalid image size");
    if (h->signature != PLAT_MOD_SIGNATURE) return refuse("bad signature");
    if (h->header_version != PLAT_MOD_HEADER_VERSION) return refuse("unsupported header version");
    if (h->if_major != PLAT_MOD_IF_MAJOR) return refuse("incompatible interface major");
    if (h->if_minor > PLAT_MOD_IF_MINOR) return refuse("incompatible interface minor");
    if (h->flags != (h->irq ? PLAT_MOD_HAS_IRQ : 0)) return refuse("invalid flags or IRQ entry");

    base = h->load_base;
    if ((base & 3) || base < window || base - window > PLAT_MOD_BYTES - size)
        return refuse("load base outside module window");
    for (i = 0; i < nmodules; ++i)
        if (overlaps(base, size, modules[i].base, modules[i].size))
            return refuse("load range overlaps a module");
    if (nmodules == ARRAY_SIZE(modules)) return refuse("module table full");

    if (h->import_count > size / sizeof(*imports)) return refuse("invalid import count");
    tablesize = h->import_count * sizeof(*imports);
    if (tablesize ? ((h->imports & 3) || !fits(h->imports, tablesize, size)) : h->imports != 0)
        return refuse("invalid import table offset");
    if (!entry_fits(h->init, h, tablesize) || !entry_fits(h->poll, h, tablesize) ||
        !entry_fits(h->irq, h, tablesize) || !entry_fits(h->shutdown, h, tablesize) ||
        !entry_fits(h->resume, h, tablesize))
        return refuse("invalid entry offset");
    if (h->client_offset) {
        if ((h->client_offset & 3) || !fits(h->client_offset, sizeof(*client), size) ||
            overlaps(h->client_offset, sizeof(*client), h->imports, tablesize))
            return refuse("invalid client offset");
        client = (const struct i2c_client *)(base + h->client_offset);
        if (!bus) return refuse("bus interface unavailable");
    }
    imports = (const struct winmod_import *)((const u8 *)image + h->imports);
    for (i = 0; i < h->import_count; ++i) {
        u32 slot = imports[i].slot;
        if ((slot & 3) || !fits(slot, sizeof(u32), size) ||
            overlaps(slot, sizeof(u32), h->imports, tablesize))
            return refuse("invalid import slot offset");
        if ((!h->if_minor && imports[i].service > PLAT_SVC_RING_PUT_KEY) ||
            !service(imports[i].service, bus))
            return refuse("unknown or unavailable import");
    }

    memcpy((void *)base, image, size);
    for (i = 0; i < h->import_count; ++i)
        *(u32 *)(base + imports[i].slot) = service(imports[i].service, bus);
    if (h->init && ((mod_init)(base + h->init))()) {
        memset((void *)base, 0, size);
        return refuse("init failed");
    }
    if (client) {
        if (bus->addref(I2C_IF_IMAGE, client)) {
            if (h->shutdown) hook(base, h->shutdown)();
            memset((void *)base, 0, size);
            return refuse("could not pin I2C client");
        }
    }

    modules[nmodules].bus = bus;
    modules[nmodules].pending_client = client;
    modules[nmodules].base = base;
    modules[nmodules].size = size;
    modules[nmodules].poll = hook(base, h->poll);
    modules[nmodules].irq = hook(base, h->irq);
    modules[nmodules].shutdown = hook(base, h->shutdown);
    modules[nmodules].resume = hook(base, h->resume);
    ++nmodules;
    return 0;
}

void mod_poll(void)
{
    unsigned i;
    if (suspended) return;
    for (i = 0; i < nmodules; ++i) {
        const struct i2c_client *client = modules[i].pending_client;
        if (client) {
            if (modules[i].bus->register_client(client)) continue;
            modules[i].pending_client = NULL;
        }
        if (modules[i].irq) modules[i].irq();
        if (modules[i].poll) modules[i].poll();
    }
}

void mod_shutdown(void)
{
    unsigned i = nmodules;
    if (suspended) return;
    suspended = 1;
    while (i--)
        if (modules[i].shutdown) modules[i].shutdown();
}

void mod_resume(void)
{
    unsigned i;
    if (!suspended) return;
    for (i = 0; i < nmodules; ++i)
        if (modules[i].resume) modules[i].resume();
    suspended = 0;
}
