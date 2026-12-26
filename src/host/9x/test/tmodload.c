/* Exercise the production loader with fixed-base Watcom modules, the real
   ring and I2C registration code, and a stubbed controller. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
/* Win32 includes the hosted string functions, whose size_t differs from
   the core's freestanding unsigned long declarations. */
#define memset core_memset
#define memcpy core_memcpy
#define memcmp core_memcmp
#define strlen core_strlen
#define strlcpy core_strlcpy
#define strlcat core_strlcat
#define strncmp core_strncmp
#include "core.h"
#undef memset
#undef memcpy
#undef memcmp
#undef strlen
#undef strlcpy
#undef strlcat
#undef strncmp
#include "i2cbus.h"
#include "i2cif_private.h"
#include "evring.h"
#include "winmod.h"
#include "tmodwire.h"
#include "modload.h"


static u32 test_irq_save(void) { return 0; }
static void test_irq_restore(u32 flags) { (void)flags; }
#define irq_save test_irq_save
#define irq_restore test_irq_restore
#define i2cif_get test_real_bus
u32 dbg_level;
#include "tidentroute.inc"
int acpi_hid_i2c_discover(struct acpi_hidi2c *out, int max, u32 (*rates)[4])
{ (void)out; (void)max; (void)rates; return 0; }
#if PLAT_ACPI_IDENT_ENABLED
u8 i2c_cached_identity(int i) { (void)i; return ACPI_IDENT_NONE; }
#endif
#include "../../../i2c/i2chid/i2cif.c"
#include "ti2cdw_stub.h"
#undef i2cif_get
#undef irq_restore
#undef irq_save

#define TEST_BASE 0x30000000UL
#define TEST_SECOND 0x30010000UL

static struct wincb control;
struct wincb *cb = &control;
static unsigned checks, register_calls, allocs, frees, delays;
static int reject_registration;
static int bus_unavailable;
static char trace[256], logline[128];
static struct {
    struct win_event_ring ring;
    struct win_event_entry events[WIN_RING_COUNT];
} events;

int __cdecl test_mod_next(const char **cursor, char *name, unsigned *in_list);
extern const u32 test_mod_constants[];

static void check(int ok, const char *message)
{
    ++checks;
    if (ok) return;
    printf("FAIL: %s\n", message);
    exit(1);
}

void kprintf(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    if (fmt[0] == '%') vsprintf(trace + strlen(trace), fmt, args);
    else vsprintf(logline, fmt, args);
    va_end(args);
}

void *kmalloc(u32 size)
{
    ++allocs;
    return malloc(size);
}

void kfree(void *p)
{
    ++frees;
    free(p);
}

u32 plat_ms(void) { return 73; }
void mdelay(u32 ms) { delays += ms; }

static int test_register(const struct i2c_client *client)
{
    ++register_calls;
    if (reject_registration) return I2C_IF_NOT_READY;
    return test_real_bus()->register_client(client);
}

const struct i2c_bus_if *i2cif_get(void)
{
    static struct i2c_bus_if_v2 bus;
    if (bus_unavailable) return NULL;
    bus = *(const struct i2c_bus_if_v2 *)test_real_bus();
    bus.v1.register_client = test_register;
    return &bus.v1;
}

struct i2cbus { int live; };
static struct i2cbus module_bus;

int i2c_bus_lookup(const char *path, u32 bdf, u32 *owner, u32 *key)
{
    *owner = *key = bdf;
    return !path && i2c_bus_live(bdf, bdf) != NULL;
}

struct i2cbus *i2c_bus_live(u32 owner, u32 key)
{
    return module_bus.live && owner == 0xA8 && key == owner ? &module_bus : NULL;
}

int i2c_intree_held(void) { return 0; }
void i2c_bus_revoke(u32 owner) { (void)owner; }
int i2c_bus_next(int *index, u32 *owner, u32 *key)
{
    if ((*index)++ || !module_bus.live) return 0;
    *owner = *key = 0xA8;
    return 1;
}
int i2c_address_attached(struct i2cbus *bus, u8 addr)
{
    (void)bus; (void)addr;
    return 0;
}
int i2c_cached_fallback(u32 owner, u32 key, unsigned *ack)
{
    *ack = 1;
    return i2c_bus_live(owner, key) != NULL;
}
u32 i2c_cached_speed(int i, unsigned j) { (void)i; (void)j; return 0; }
u32 i2c_cached_native_owner(int i) { (void)i; return I2C_OWN_UNKNOWN; }
int i2c_cached_devices(void) { return 0; }
void i2c_cached_device(int i, struct acpi_hidi2c *out) { (void)i; (void)out; }
int i2c_cached_route(int i, unsigned j, u32 *owner, u32 *key)
{
    (void)i; (void)j; (void)owner; (void)key;
    return 0;
}
int i2c_acpi_scanned(void) { return 0; }
int acpi_hid_i2c_owner(struct acpi_hidi2c *out, int max)
{
    (void)out; (void)max;
    return 0;
}
void i2c_resolve(const char *path, u32 *owner)
{
    (void)path;
    *owner = I2C_OWN_UNKNOWN;
}
int i2c_xfer(struct i2cbus *bus, int addr, const u8 *w, int wn, u8 *r, int rn)
{
    (void)bus; (void)addr; (void)w; (void)wn; (void)r; (void)rn;
    return -1;
}
int gpio_get(const char *path, u16 pin) { (void)path; (void)pin; return -1; }
int gpio_set(const char *path, u16 pin, int val)
{
    (void)path; (void)pin; (void)val;
    return -1;
}

static u32 read_image(const char *path, void *buffer, u32 capacity)
{
    FILE *file = fopen(path, "rb");
    u32 count;
    check(file != NULL, "open linked test module");
    count = fread(buffer, 1, capacity, file);
    check(count >= sizeof(struct winmod_header) && feof(file), "read complete test image");
    fclose(file);
    return count;
}

static void refuse(const void *image, u32 size, const char *reason)
{
    logline[0] = 0;
    check(mod_load(image, size) != 0 && strstr(logline, reason) != NULL, reason);
}

static void test_options(void)
{
    const char *tail = " /Q /m:Ab,,b_2,/S/M:third,bad.name,TOOLONGXX,ok-4 /V\r/M:NO";
    unsigned list = 0;
    char name[13];
    check(test_mod_next(&tail, name, &list) && !strcmp(name, "AB.MOD"), "module name and case");
    check(test_mod_next(&tail, name, &list) && !strcmp(name, "B_2.MOD"), "comma and empty item");
    check(test_mod_next(&tail, name, &list) && !strcmp(name, "THIRD.MOD"), "adjacent options");
    check(test_mod_next(&tail, name, &list) && !strcmp(name, "OK-4.MOD"), "skip invalid names");
    check(!test_mod_next(&tail, name, &list), "end at carriage return");
    tail = " /NOI2C\t/NOVXD /OTHER:M:ONE";
    list = 0;
    check(!test_mod_next(&tail, name, &list), "no /M means no modules");
    tail = " /M: /M:, /M";
    check(!test_mod_next(&tail, name, &list), "empty and incomplete options");
    tail = "\t/m:one\t/m:two,m3\n/m:no";
    list = 0;
    check(test_mod_next(&tail, name, &list) && !strcmp(name, "ONE.MOD"), "tab after list");
    check(test_mod_next(&tail, name, &list) && !strcmp(name, "TWO.MOD"), "list after tab");
    check(test_mod_next(&tail, name, &list) && !strcmp(name, "M3.MOD"), "last comma item");
    check(!test_mod_next(&tail, name, &list), "end at line feed");
}

static int module_h_finished, module_h_reserved;

static void finish_module_h(u32 owner, int hw)
{
    check(owner == 0xA8 && !hw, "DOS module H finish is software-only");
    module_h_finished++;
}

static void lose_module_h(void)
{
    module_h_reserved = fixture_poll_reserved;
    i2cif_owner_stop_later(0xA8, finish_module_h);
    i2cif_pump();
    check(!module_h_finished && i2cif_stop_pending(0xA8),
          "DOS module H pump waits for Poll admission");
}

static void test_module_h(const struct winmod_header *header, u32 base)
{
    const struct i2c_client *client = (const struct i2c_client *)(base + header->client_offset);
    const struct i2c_bus_if *bus = i2cif_get();
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET target = 0;
    u32 cookie = 0, evidence;
    u16 total, used = 9;
    u8 complete, fallback, byte = 0, no_bytes = 9;
    int slot = client_index(client);

    check(slot >= 0 && clients[slot].image_refs == 1, "DOS module H starts with the loader pin");
    check(!i2cif_target_inventory(client, &cookie, 0, &entry, &evidence, &total,
                                  &complete, &fallback) && complete && fallback &&
          !i2cif_target_open(client, bus->open_bus(NULL, 0xA8), &entry, evidence,
                             entry.device.addr[0], PLAT_I2C_SPEED_STANDARD, &target, &info),
          "DOS module H opens with its loaded client");
    i2cif_poll_context(0);
    check(fixture_h_state(client, target, 0), "DOS module H refuses calls outside poll");
    i2cif_poll_context(1);
    check(fixture_h_state(client, target, 1), "DOS module H admits calls inside poll");
    fixture_poll_event = lose_module_h;
    check(i2cif_target_poll(client, target, PLAT_I2C_POLL_START,
                           &byte, 1, &used, &no_bytes) == PLAT_I2C_NOT_READY &&
          !fixture_poll_event && !used && !no_bytes && !module_h_finished,
          "DOS module H issued Poll drops its count on loss");
    i2cif_pump();
    check(module_h_finished == 1 && fixture_h_state(client, target, 0) &&
          fixture_poll_reads == 1 && clients[slot].image_refs == 1 &&
          clients[slot].holds == 1 && !clients[slot].admissions,
          "DOS module H late calls preserve the loader and target pins");
    i2cif_target_close(client, target);
    i2cif_pump();
    check(!clients[slot].holds && clients[slot].image_refs == 1,
          "DOS module H Close balances the target pin");
    bus->release(I2C_IF_IMAGE, client);
    check(client_index(client) < 0, "DOS module H Release balances the image pin");
    check(module_h_reserved && !fixture_poll_reserved, "DOS module H holds and releases the controller");
}

/* The host has no INT 2Fh. Model its slot writes with host pointers
 * so the loaded module can follow the same wire structure. */
static unsigned publish_peer(struct plat_peer_slot *peer, u32 owner, u32 linear, u32 length)
{
    if (peer->owner && peer->owner != owner)
        return 0xffff;
    if (!linear && !length)
        owner = 0;
    if (owner && peer->owner == owner && peer->linear == linear && peer->length == length)
        return 0;
    ++peer->generation;
    peer->owner = owner;
    peer->linear = linear;
    peer->length = length;
    ++peer->generation;
    return 0;
}

int main(int argc, char **argv)
{
    static u8 first[4096], second[4096], bad[4096];
    struct winmod_header *h = (struct winmod_header *)bad;
    struct winmod_import *imports;
    u32 one, two;
    unsigned i;
    void *window;
    struct plat_peer_slot *peer = (struct plat_peer_slot *)((u8 *)&control + 448);
    static u32 peer_data[5] = {TEST_PEER_READ};

    check(argc == 3, "two module filenames");
    check(sizeof(*h) == 64 && sizeof(*imports) == 8, "module binary layout");
    check(test_mod_constants[0] == PLAT_MOD_SIGNATURE &&
          test_mod_constants[1] == PLAT_MOD_BASE &&
          test_mod_constants[2] == PLAT_MOD_BYTES, "C and DOS module window agree");
    test_options();

    one = read_image(argv[1], first, sizeof(first));
    two = read_image(argv[2], second, sizeof(second));
    window = VirtualAlloc((void *)TEST_BASE, PLAT_MOD_BYTES, MEM_COMMIT | MEM_RESERVE,
                          PAGE_EXECUTE_READWRITE);
    check(window == (void *)TEST_BASE, "map the fixed test module window");
    mod_window(TEST_BASE);
    check(sizeof(*peer) == 24 && sizeof(struct test_caps) == 8, "1.1 wire layout");
    control.version = 0x0123;
    control.size = WIN_CBSIZE;
    control.caps = 0x8000006eUL;
    peer->signature = 0x52454550UL;
    peer->version = 1;
    peer->size = 24;
    ring_init(&events.ring, WIN_RING_COUNT);

    memcpy(bad, first, one);
    h->signature = 0;
    refuse(bad, one, "bad signature");
    memcpy(bad, first, one);
    ++h->header_version;
    refuse(bad, one, "unsupported header version");
    memcpy(bad, first, one);
    ++h->if_major;
    refuse(bad, one, "incompatible interface major");
    memcpy(bad, first, one);
    h->flags = 0;
    refuse(bad, one, "invalid flags or IRQ entry");
    memcpy(bad, first, one);
    h->irq = 0;
    refuse(bad, one, "invalid flags or IRQ entry");
    h->irq = one;
    refuse(bad, one, "invalid entry offset");
    memcpy(bad, first, one);
    h->load_base = TEST_BASE - 4;
    refuse(bad, one, "load base outside module window");
    h->load_base = TEST_BASE + PLAT_MOD_BYTES - 4;
    refuse(bad, one, "load base outside module window");
    refuse(first, one - 1, "invalid image size");
    refuse(first, 1, "invalid image size");
    memcpy(bad, first, one);
    h->poll = one;
    refuse(bad, one, "invalid entry offset");
    memcpy(bad, first, one);
    ++h->client_offset;
    refuse(bad, one, "invalid client offset");
    h->client_offset = one;
    refuse(bad, one, "invalid client offset");
    memcpy(bad, first, one);
    h->import_count = 0xffffffffUL;
    refuse(bad, one, "invalid import count");
    memcpy(bad, first, one);
    h->imports = one;
    refuse(bad, one, "invalid import table offset");
    memcpy(bad, first, one);
    imports = (struct winmod_import *)(bad + h->imports);
    ++imports[0].slot;
    refuse(bad, one, "invalid import slot offset");
    imports[0].slot = sizeof(*h) - sizeof(u32);
    refuse(bad, one, "invalid import slot offset");
    imports[0].slot = h->imports;
    refuse(bad, one, "invalid import slot offset");
    memcpy(bad, first, one);
    imports[0].service = 1000;
    refuse(bad, one, "unknown or unavailable import");
    memcpy(bad, first, one);
    h->client_offset = 0;  /* Reach the BUS_IF import check. */
    bus_unavailable = 1;
    refuse(bad, one, "unknown or unavailable import");
    bus_unavailable = 0;
    memcpy(bad, second, two);
    check(h->if_minor == 1 && h->import_count == 11, "1.1 image contains both new imports");
    h->if_minor = 0;
    refuse(bad, two, "unknown or unavailable import");
    imports = (struct winmod_import *)(bad + h->imports);
    check(imports[9].service == 10 && imports[10].service == 11, "1.1 service numbers");
    imports[9] = imports[10];
    h->import_count = 10;
    refuse(bad, two, "unknown or unavailable import");
    check(!trace[0] && !register_calls, "refusals run no module code");

    control.opts = OPT_NOI2C;
    refuse(first, one, "init failed");
    mod_poll();
    mod_shutdown();
    mod_resume();
    check(!strcmp(trace, "I1") && !register_calls && !events.ring.tail,
          "failed init never registers or runs later hooks");
    control.opts = 0;
    trace[0] = 0;
    i2cif_dos_mode();
    module_bus.live = 1;
    i2cif_owner_started(0xA8);
    check(!mod_load(first, one) && !register_calls && !strcmp(trace, "I1") &&
          i2cif_image_busy() && !i2cif_owner_present(0xA8),
          "load pins the image and defers owner publication and replay");
    refuse(first, one, "load range overlaps a module");
    memcpy(bad, second, two);
    h->load_base = TEST_BASE + 4;
    refuse(bad, two, "load range overlaps a module");

    i2cif_poll_context(1);
    i2cif_pump();
    reject_registration = 1;
    mod_poll();
    check(register_calls == 1 && i2cif_image_busy() && !strcmp(trace, "I1"),
          "deferred replay retains the pin and keeps hooks ineligible");
    reject_registration = 0;
    check(((struct winmod_header *)second)->load_base == TEST_SECOND, "second fixed module base");
    if (mod_load(second, two)) {
        printf("FAIL: interface 1.1 module load: %s\n", logline);
        return 1;
    }
    check(register_calls == 1 && !strcmp(trace, "I1I2"),
          "second module loads with pending registration");

    /* The host publishes into the real slot. The module must follow the
       slot pointer on poll and write evidence into the pointed-to block. */
    publish_peer(peer, TEST_PEER_OWNER, (u32)peer_data, 4 * sizeof(u32));
    check(peer->generation == 2, "first peer publication advances the generation by two");
    check(!memcmp(&peer->owner, "RDCH", 4), "peer owner is stored in ASCII byte order");
    publish_peer(peer, TEST_PEER_OWNER, (u32)peer_data, 4 * sizeof(u32));
    check(peer->generation == 2, "identical peer publication preserves the generation");
    control.version = 0x0124;
    control.caps = 0x8000001fUL;
    trace[0] = 0;
    mod_poll();
    check(register_calls == 3 && !strcmp(trace, "A1Q1P1A2Q2P2"),
          "replay precedes each module's first IRQ check and poll");
    check(events.ring.tail == 4 && events.events[0].kind == WIN_RING_ABS &&
          events.events[0].x == 1234 && events.events[0].y == 5678 &&
          events.events[1].kind == WIN_RING_KEY && events.events[1].key == 0x31 &&
          events.events[0].source == 1 && events.events[3].source == 2,
          "pointer and key imports publish real ring entries in load order");
    check(peer_data[1] == TEST_PEER_WRITE, "1.1 module writes through the peer slot");
    check(peer_data[2] == 2, "1.1 module sees the published peer generation");
    check(publish_peer(peer, 0, 0, 0) == 0xffff &&
          peer->generation == 2 && peer->owner == TEST_PEER_OWNER &&
          peer->linear == (u32)peer_data && peer->length == 4 * sizeof(u32),
          "foreign clear leaves the live slot unchanged");
    check(!publish_peer(peer, TEST_PEER_OWNER, 0, 0), "current owner can clear the slot");
    check(peer->generation == 4 && !peer->owner && !peer->linear && !peer->length,
          "clear of a live slot advances the generation and zeros the fields");
    check(!publish_peer(peer, 1, 0, 0), "any owner can clear an empty slot");
    check(peer->generation == 6 && !peer->owner && !peer->linear && !peer->length,
          "clear of an empty slot advances the generation and leaves the fields zero");
    peer_data[1] = 0;
    trace[0] = 0;
    mod_shutdown();
    mod_poll();
    mod_shutdown();
    check(!strcmp(trace, "S2S1"), "shutdown runs once in reverse order and pauses poll");
    mod_resume();
    mod_resume();
    check(!strcmp(trace, "S2S1R1R2") && register_calls == 3,
          "resume runs once in load order without registering again");
    mod_poll();
    check(!strcmp(trace, "S2S1R1R2Q1P1Q2P2"), "poll resumes");
    check(!peer_data[1], "cleared peer slot stops module writes");
    publish_peer(peer, TEST_PEER_OWNER, (u32)peer_data, 4 * sizeof(u32));
    publish_peer(peer, TEST_PEER_OWNER, (u32)peer_data, sizeof(peer_data));
    check(peer->generation == 10 && peer->length == sizeof(peer_data),
          "changed peer block advances the generation by two");
    mod_poll();
    check(peer_data[1] == TEST_PEER_WRITE && peer_data[2] == 10,
          "1.1 module follows the updated peer generation after republishing");
    publish_peer(peer, TEST_PEER_OWNER, 0, 0);
    check(allocs == 3 && frees == 3 && delays == 6, "allocator and delay imports ran");

    memset(h, 0, sizeof(*h));
    h->signature = PLAT_MOD_SIGNATURE;
    h->header_version = PLAT_MOD_HEADER_VERSION;
    h->if_major = PLAT_MOD_IF_MAJOR;
    h->if_minor = 2;
    h->image_size = sizeof(*h);
    h->load_base = TEST_SECOND + sizeof(second);
    check(mod_load(h, sizeof(*h)) != 0, "interface minor 2 is refused");

    /* A second CAPS import after changing the live block must return the
       original snapshot, not just leave the first module's copy intact. */
    {
        struct caps_image {
            struct winmod_header header;
            struct winmod_import import;
            u32 slot;
        } image = {0};
        const struct caps_image *loaded;
        const struct test_caps *caps;
        image.header.signature = PLAT_MOD_SIGNATURE;
        image.header.header_version = PLAT_MOD_HEADER_VERSION;
        image.header.if_major = PLAT_MOD_IF_MAJOR;
        image.header.if_minor = 1;
        image.header.image_size = sizeof(image);
        image.header.load_base = TEST_SECOND + sizeof(second);
        image.header.imports = offsetof(struct caps_image, import);
        image.header.import_count = 1;
        image.import.service = 10;
        image.import.slot = offsetof(struct caps_image, slot);
        check(!mod_load(&image, sizeof(image)), "second CAPS request loads");
        loaded = (const struct caps_image *)image.header.load_base;
        caps = (const struct test_caps *)loaded->slot;
        check(caps && caps->version == 0x0123 && caps->size == 8 && caps->word == 0x8000006eUL,
              "second CAPS import sees the original snapshot");
    }

    /* Fill the remaining slots with header-only images at distinct bases. */
    memset(h, 0, sizeof(*h));
    h->signature = PLAT_MOD_SIGNATURE;
    h->header_version = PLAT_MOD_HEADER_VERSION;
    h->if_major = PLAT_MOD_IF_MAJOR;
    h->image_size = sizeof(*h);
    h->load_base = TEST_SECOND + 2 * sizeof(second);
    for (i = 3; i < 16; ++i) {
        check(!mod_load(h, sizeof(*h)), "fill module table");
        h->load_base += sizeof(*h);
    }
    refuse(h, sizeof(*h), "module table full");

    check(test_real_bus()->size == sizeof(struct i2c_bus_if_v3),
          "L DOS module import has both identity slots");
    test_module_h((const struct winmod_header *)first, TEST_BASE);
    printf("DOS module loader: %u checks passed\n", checks);
    return 0;
}
