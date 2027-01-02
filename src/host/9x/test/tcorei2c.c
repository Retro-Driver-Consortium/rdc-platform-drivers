/* Test the actual core's startup, PCI handover, polling and resume. */
#include <stdio.h>
#include "core.h"
#include "acpi_int.h"
static int provider_gate, dos_loader_mask;
static u32 mock_irq_save(void) { return provider_gate++; }
static void mock_irq_restore(u32 f) { provider_gate = (int)f; }
#define irq_save mock_irq_save
#define irq_restore mock_irq_restore
#define PLAT_DOS_CORE
#include "modload.h"
static void fixture_mod_poll(void);
#define mod_poll fixture_mod_poll
#include "../core/corent.c"
#undef mod_poll

/* Use the 9x core for PnP tests and the DOS core for modules and the ring. */
#undef PLAT_DOS_CORE
#define WIN9X
#define cb vxd_cb
#define core_flags vxd_core_flags
#define core_init vxd_core_init
#define core_pnp_start vxd_core_pnp_start
#define core_pnp_stop vxd_core_pnp_stop
#define core_pnp_firmware_again vxd_core_pnp_firmware_again
#define core_pnp_firmware_stop vxd_core_pnp_firmware_stop
#define core_pnp_firmware_wake vxd_core_pnp_firmware_wake
#define core_pnp_firmware_late vxd_core_pnp_firmware_late
#define core_pnp_suspend vxd_core_pnp_suspend
#define core_poll vxd_core_poll
#define core_irq vxd_core_irq
#define core_shutdown vxd_core_shutdown
#define core_suspend vxd_core_suspend
#define core_resume vxd_core_resume
#define core_api vxd_core_api
#define pnp_mode vxd_pnp_mode
#define firmware_i2c_retry vxd_firmware_i2c_retry
#define legacy_i2c_retry vxd_legacy_i2c_retry
#define firmware_i2c_attempt vxd_firmware_i2c_attempt
#define pcis vxd_pcis
#define npci vxd_npci
#define start_ms vxd_start_ms
#define start_legacy_i2c vxd_start_legacy_i2c
#define start_firmware_i2c vxd_start_firmware_i2c
#define core_stop_i2c vxd_core_stop_i2c
#include "../core/corent.c"
#undef WIN9X
#undef core_stop_i2c
#undef start_firmware_i2c
#undef start_legacy_i2c
#undef start_ms
#undef npci
#undef pcis
#undef firmware_i2c_attempt
#undef legacy_i2c_retry
#undef firmware_i2c_retry
#undef pnp_mode
#undef core_api
#undef core_resume
#undef core_suspend
#undef core_shutdown
#undef core_irq
#undef core_poll
#undef core_pnp_suspend
#undef core_pnp_stop
#undef core_pnp_firmware_again
#undef core_pnp_firmware_stop
#undef core_pnp_firmware_wake
#undef core_pnp_firmware_late
#undef core_pnp_start
#undef core_init
#undef core_flags
#undef cb

u32 __cdecl ent_shutdown(u32 how);

static struct wincb control;
static int owner_calls, legacy_calls, legacy_count, stopped;
static int child_count, owner_count, shutdowns;
static int guard_poll, guarded_poll, unguarded_poll;
static u32 last_owner, last_bar, last_stop, now;
static int software_stops, real_lifecycle;
static int retired, retired_hw, resume_probes, probe_busy, probe_ack;
static unsigned cache_ack;
static int cache_complete, wire[128];
static void real_suspend(void);
int real_start_owner(struct pcidev *, int, u32);
static int route_boot;
static void real_shutdown(void);
u32 plat_mode = PM_VXD;
u32 dbg_level;
int i2c_may_move;                           /* dwi2c.c */
int i2c_pci_class(const struct pcidev *p)
{
    /* the rule of dwi2c.c: class 0C80h, or Intel 1180h with a listed id (here 31AC) */
    if (p->sub != 0x80) return 0;
    return p->cls == 0x0C || (p->cls == 0x11 && p->vendor == 0x8086 && p->device == 0x31AC);
}
void i2c_start(struct pcidev *p, int n) { (void)p; legacy_calls++; legacy_count = n; }
int i2c_suspend_owner(u32 owner) { return i2c_stop_owner(owner, 0); }
static int n_firmware_stops, n_firmware_suspends;
int i2c_stop_firmware(void) { n_firmware_stops++; return 1; }
static int wake_lost = 1, n_missing, answers_at, n_asked;
int i2c_firmware_intact(void) { return !wake_lost; }
int i2c_firmware_missing(int again)
{
    if (again && n_missing && ++n_asked == answers_at) {
        n_missing--;
        return n_missing + 1;
    }
    return n_missing;
}
int i2c_suspend_firmware(void) { n_firmware_suspends++; return 1; }
int i2c_start_owner(struct pcidev *p, int n, u32 owner)
{
    if (route_boot) return real_start_owner(p, n, owner);
    if (owner == I2C_OWN_ALL) {
        i2c_start(p, n);
        return 0;
    }
    owner_calls++;
    last_owner = owner;
    owner_count = n;
    last_bar = n ? p->bar[0] : 0;
    return child_count;
}
int i2c_stop_owner(u32 owner, int hw)
{
    if (hw) stopped++;
    else software_stops++;
    last_stop = owner;
    return 1;
}
void i2c_poll(void)
{
    if (!guard_poll) return;
    if (!i2c_busy) {
        unguarded_poll++;
        return;
    }
    guarded_poll++;
    vxd_core_poll();          /* a poll arriving inside the report read must skip it */
}
void i2c_shutdown(void) { if (real_lifecycle) real_shutdown(); else shutdowns++; }
void i2c_suspend(void) { if (real_lifecycle) real_suspend(); else shutdowns++; }
struct i2cbus { int live; };
static struct i2cbus fixture_bus;
static unsigned fixture_ack = 1;
int i2c_intree_held(void) { return 0; }
int i2c_bus_next(int *slot, u32 *owner, u32 *key)
{
    if ((*slot)++ || !fixture_bus.live) return 0;
    *owner = *key = 0xA8;
    return 1;
}
struct i2cbus *i2c_bus_live(u32 owner, u32 key)
{
    return fixture_bus.live && owner == 0xA8 && key == owner ? &fixture_bus : NULL;
}
int i2c_bus_lookup(const char *path, u32 bdf, u32 *owner, u32 *key)
{
    *owner = *key = bdf;
    return !path && i2c_bus_live(bdf, bdf) != NULL;
}
void i2c_bus_revoke(u32 owner) { (void)owner; fixture_bus.live = 0; }
int i2c_xfer(struct i2cbus *bus, int addr, const u8 *w, int wn, u8 *r, int rn)
{
    (void)bus; (void)w; (void)wn; (void)r; (void)rn;
    if (real_lifecycle) wire[addr]++;
    return -1;
}
int i2c_address_attached(struct i2cbus *bus, u8 addr) { (void)bus; (void)addr; return 0; }
int i2c_acpi_scanned(void) { return 0; }
int acpi_hid_i2c_owner(struct acpi_hidi2c *out, int max) { (void)out; (void)max; return 0; }
void i2c_resolve(const char *path, u32 *owner) { (void)path; *owner = I2C_OWN_UNKNOWN; }
int gpio_get(const char *path, u16 pin) { (void)path; (void)pin; return -1; }
int gpio_set(const char *path, u16 pin, int value)
{
    (void)path; (void)pin; (void)value;
    return -1;
}
#if PLAT_ACPI_IDENT_ENABLED
static int route_start_alloc(u32 size);
#endif
void *kmalloc(u32 n)
{
    static u32 pool[7168 / sizeof(u32)];
#if PLAT_ACPI_IDENT_ENABLED
    static u32 ident_pool[12960 / sizeof(u32)];
    static u32 scratch_pool[ACPI_IDENT_SCRATCH_BYTES / sizeof(u32)];
    if (route_start_alloc(n)) return NULL;
    if (n == sizeof(scratch_pool)) return scratch_pool;
    if (n == sizeof(ident_pool)) return ident_pool;
#endif
    return n <= sizeof(pool) ? pool : NULL;
}
void kfree(void *p) { (void)p; }
void mdelay(u32 ms) { (void)ms; }
u32 i2c_cached_speed(int i, unsigned j) { (void)i; (void)j; return 0; }
u32 i2c_cached_native_owner(int i) { (void)i; return I2C_OWN_UNKNOWN; }
int i2c_cached_devices(void) { return 0; }
void i2c_cached_device(int i, struct acpi_hidi2c *out) { (void)i; (void)out; }
int i2c_cached_route(int i, unsigned j, u32 *owner, u32 *key)
{
    (void)i; (void)j; (void)owner; (void)key;
    return 0;
}
int i2c_cached_fallback(u32 owner, u32 key, unsigned *ack)
{
    *ack = real_lifecycle ? cache_ack : fixture_ack;
    return i2c_bus_live(owner, key) && (!real_lifecycle || cache_complete);
}

#if PLAT_ACPI_IDENT_ENABLED
u8 i2c_cached_identity(int i) { (void)i; return ACPI_IDENT_NONE; }
#endif
#define PLAT_TEST_ROUTED_IDENT
#define ROUTE_IRQ_DEPTH provider_gate
#define ROUTE_LOADER_MASK dos_loader_mask
#include "tidentroute.inc"
#if PLAT_ACPI_IDENT_ENABLED
#define i2c_cached_devices route_cached_devices
#define i2c_cached_device route_cached_device
#define i2c_cached_native_owner route_cached_owner
#define i2c_cached_identity route_cached_identity
#define i2c_cached_speed route_cached_speed
#define i2c_cached_route route_cached_route
#endif
#include "../../../i2c/i2chid/i2cif.c"
#if PLAT_ACPI_IDENT_ENABLED
#undef i2c_cached_devices
#undef i2c_cached_device
#undef i2c_cached_native_owner
#undef i2c_cached_identity
#undef i2c_cached_speed
#undef i2c_cached_route
#endif
#include "ti2cdw_stub.h"

/* Use the real HID lifecycle alongside the synthetic core-routing cases. */
#define i2c_start real_start
#define i2c_start_owner real_start_owner
#define i2c_suspend_firmware real_suspend_firmware
#define i2c_firmware_missing real_firmware_missing
#define i2c_stop_firmware real_stop_firmware
#define i2c_stop_owner real_stop_owner
#define i2c_suspend_owner real_suspend_owner
#define i2c_suspend real_suspend
#define i2c_shutdown real_shutdown
#define i2c_poll real_poll
#define i2c_intree_held real_intree_held
#define i2c_cached_identity real_cached_identity
#define i2c_cached_devices real_cached_devices
#define i2c_cached_device real_cached_device
#define i2c_cached_route real_cached_route
#define i2c_cached_speed real_cached_speed
#define i2c_cached_native_owner real_cached_native_owner
#define i2c_acpi_scanned real_acpi_scanned
#define i2c_address_attached real_address_attached
int real_address_attached(struct i2cbus *bus, u8 address);
#include "../../../i2c/i2chid/i2c.c"
#undef i2c_suspend
#undef i2c_shutdown

void i2c_bus_mode(u32 owner) { (void)owner; }
u32 i2c_bus_owner(struct i2cbus *bus) { (void)bus; return 0xA8; }
struct i2cbus *i2c_bus_get(const char *path) { (void)path; return NULL; }
void i2c_firmware_fresh(void) { }
struct i2cbus *i2c_bus_pci(struct pcidev *pci)
{
    (void)pci;
    fixture_bus.live = 1;
    cache_ack = cache_complete = 0;
    return &fixture_bus;
}
void i2c_bus_off(int hw)
{
    retired++;
    retired_hw = hw;
    fixture_bus.live = 0;
}
void i2c_bus_off_one(u32 owner, int hw) { (void)owner; i2c_bus_off(hw); }
int acpi_hid_i2c(struct acpi_hidi2c *out, int max) { (void)out; (void)max; return 0; }
int acpi_hid_i2c_discover(struct acpi_hidi2c *out, int max, u32 (*rates)[4])
{
    (void)out; (void)max; (void)rates;
    return 0;
}
int i2c_discovery_probe(struct i2cbus *bus, u8 address)
{
    (void)bus;
    wire[address]++;
    resume_probes++;
    if (probe_busy) {
        if (probe_busy > 0) probe_busy--;
        return I2C_XFER_BUSY;
    }
    return !(probe_ack && address == 0x15);
}
void i2c_store_fallback(struct i2cbus *bus, unsigned ack, int complete)
{
    (void)bus;
    cache_ack = ack;
    cache_complete = complete;
}
#ifndef PLAT_NO_INTREE_I2C
void plat_mouse(int x, int y, int dx, int dw, int b)
{
    (void)x; (void)y; (void)dx; (void)dw; (void)b;
}
void plat_mouse_abs(int x, int y, int dx, int dw, int b) { plat_mouse(x, y, dx, dw, b); }
#endif
int ptp_is_touchpad(const u8 *rd, int n) { (void)rd; (void)n; return 0; }
struct ptp *ptp_new(const u8 *rd, int n) { (void)rd; (void)n; return NULL; }
void ptp_free(struct ptp *p) { (void)p; }
void ptp_release_buttons(struct ptp *p) { (void)p; }
void ptp_set_sink(struct ptp *p, void (*fn)(void *, int, int, int, int, int, int), void *ctx)
{
    (void)p; (void)fn; (void)ctx;
}
void ptp_input(struct ptp *p, const u8 *r, u32 n) { (void)p; (void)r; (void)n; }
int ptp_feature(struct ptp *p, int which, u8 *buf, int n)
{
    (void)p; (void)which; (void)buf; (void)n;
    return 0;
}
struct hiddev *hid_mouse_new(const u8 *rd, int n) { (void)rd; (void)n; return NULL; }
struct hiddev *hid_mouse_new_checked(const u8 *rd, int n, int *nomem)
{
    *nomem = 0;
    return hid_mouse_new(rd, n);
}
void hid_mouse_free(struct hiddev *h) { (void)h; }
void hid_mouse_release_buttons(struct hiddev *h) { (void)h; }
void hid_mouse_input(struct hiddev *h, const u8 *r, u32 n) { (void)h; (void)r; (void)n; }
void hid_mouse_set_sink(struct hiddev *h, void (*fn)(void *, int, int, int, int, int, int), void *ctx)
{
    (void)h; (void)fn; (void)ctx;
}
static void (*module_poll_call)(void);
static void fixture_mod_poll(void)
{
    mod_poll();
    if (module_poll_call) module_poll_call();
}

/* The DOS entry object links other services which this fixture never calls. */
void hostopt_parse(const char *options) { (void)options; }
u8 inb(u16 port) { (void)port; return 0; }
void outb(u16 port, u8 value) { (void)port; (void)value; }
u32 rdtsc_lo(void) { return 0; }
u64 rdtsc64(void) { return 0; }
u32 bios_ticks(void) { return 0; }
void reload_cr3(void) {}
void cpu_pause(void) {}
void *kmalloc_align(u32 n, u32 align) { (void)n; (void)align; return NULL; }
u32 vphys(const void *p) { (void)p; return 0; }
void mouse_speed(int *dx, int *dy) { (void)dx; (void)dy; }

/* The fixture still compiles the standalone I2C HID report path. */
void ptp_tick(void) {}

int PLAT_CALL pci_fill(struct pcidev *out, int bus, int dev, int fn)
{
    memset(out, 0, sizeof(*out));
    out->bus = (u8)bus;
    out->dev = (u8)dev;
    out->fn = (u8)fn;
    out->vendor = 0x8086;
    out->cls = 0x0C;
    out->sub = 0x80;
    out->bar[0] = 0xF0310000;
    return 0;
}
int pci_scan(struct pcidev *out, int max)
{
    (void)max;
    pci_fill(out, 0, 0x15, 0);
    out->bar[0] = 0xF0010000;
    return 1;
}
void pci_relocate_all(int all) { (void)all; }
void *plat_rm(u32 p) { (void)p; return NULL; }
u32 plat_ms(void) { return now; }
void pool_init(u32 l, u32 p, u32 n) { (void)l; (void)p; (void)n; }
u32 pool_free_bytes(void) { return 0; }
void log_init(void) {}
void log_copy(char *p, u32 n, u32 *out) { (void)p; (void)n; *out = 0; }
void kprintf(const char *fmt, ...) { (void)fmt; }
void strlcpy(char *dst, const char *src, u32 n)
{
    while (n > 1 && *src) { *dst++ = *src++; n--; }
    if (n) *dst = 0;
}

static int fails, checks;
static void check(int ok, const char *text)
{
    checks++;
    if (!ok) { fails++; printf("FAIL: %s\n", text); }
}

static void test_dos_ring(struct core_params *p)
{
    static struct win_event_ring header;
    static const struct {
        u16 version, size;
        u32 caps;
        const char *message;
    } rejected[] = {
        {0x0120, 20, PLAT_CAPS_DOS, "0120h control block skips ring init"},
        {WIN_VERSION, 19, PLAT_CAPS_DOS, "short control block skips ring init"},
        {WIN_VERSION, 20, PLAT_CAP_RING, "invalid capability marker skips ring init"},
        {WIN_VERSION, 20, PLAT_CAP_VALID, "missing ring capability skips ring init"}
    };
    unsigned int i;

    plat_mode = PM_DOS;
    p->flags = 0;
    p->reserved[0] = (u32)&header;
    for (i = 0; i < ARRAY_SIZE(rejected); ++i) {
        control.version = rejected[i].version;
        control.size = rejected[i].size;
        control.caps = rejected[i].caps;
        core_init(p);
        check(header.signature == 0, rejected[i].message);
    }

    memset(&header, 0, sizeof(header));
    control.version = 0x0121;
    control.size = 20;
    control.caps = PLAT_CAPS_DOS & ~PLAT_CAP_INTREE_I2C;
    core_init(p);
    check(header.signature == WIN_RING_SIGNATURE && header.count == WIN_RING_COUNT,
          "0121h ring capability initializes the resident header");
    core_shutdown(0);
    core_resume();
    check(header.generation == 1 && header.flags == WIN_RING_RESET,
          "core resume requests a ring reset and advances the generation");
}

static const struct i2c_client dos_h_client = { NULL, NULL, NULL, NULL, NULL };
static PLAT_I2C_TARGET dos_h_target;
static int dos_h_finished, dos_h_reserved;

static void finish_dos_h(u32 owner, int hw)
{
    check(owner == 0xA8 && !hw, "DOS H finishes in software");
    dos_h_finished++;
}

static void lose_dos_h(void)
{
    dos_h_reserved = fixture_poll_reserved;
    i2cif_owner_suspend_later(0xA8, finish_dos_h);
    i2cif_pump();
    check(!dos_h_finished && i2cif_stop_pending(0xA8),
          "DOS H pump defers finish while Poll holds admission");
}

static void poll_dos_h(void)
{
    u8 byte = 0, no_bytes = 9;
    u16 used = 9;
    module_poll_call = NULL;
    check(fixture_h_state(&dos_h_client, dos_h_target, 1),
          "DOS H calls admit from the core module poll");
    fixture_poll_event = lose_dos_h;
    check(i2cif_target_poll(&dos_h_client, dos_h_target, PLAT_I2C_POLL_START,
                           &byte, 1, &used, &no_bytes) == PLAT_I2C_NOT_READY &&
          !fixture_poll_event && !used && !no_bytes && !dos_h_finished,
          "DOS H issued Poll loses its grant before publishing its count");
}

static void test_dos_target_exit(void)
{
    const struct i2c_client *client = &dos_h_client;
    const struct i2c_bus_if *bus = i2cif_get();
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    u32 cookie = 0, evidence;
    u16 total;
    u8 complete, fallback, byte = 0, no_bytes = 9;
    u16 used = 9;
    const struct i2c_bus_if_v2 *v2 = (const struct i2c_bus_if_v2 *)bus;
    PLAT_I2C_FLAT_ACQUIRE_REPLY reply;
    check(bus->size == 84 + 8 * PLAT_ACPI_IDENT_ENABLED && v2->logical_acquire,
          "I DOS core publishes the complete suffix");
    fixture_bus.live = 1;
    i2cif_owner_started(0xA8);
    check(!i2cif_owner_present(0xA8), "DOS owner publication waits for poll");
    core_poll();
    check(i2cif_owner_present(0xA8), "DOS core poll publishes the owner");
    i2cif_poll_context(1);
    check(!bus->addref(I2C_IF_IMAGE, client) && !bus->register_client(client) &&
          !i2cif_target_inventory(client, &cookie, 0, &entry, &evidence, &total,
                                  &complete, &fallback) && complete && fallback &&
          !i2cif_target_open(client, bus->open_bus(NULL, 0xA8), &entry, evidence,
                             entry.device.addr[0], PLAT_I2C_SPEED_STANDARD, &dos_h_target, &info),
          "DOS exit fixture opens in poll context");
    check(!v2->logical_acquire(client, &reply) && reply.Size == sizeof(reply) &&
          reply.Version == PLAT_I2C_FLAT_ACQUIRE_VERSION && reply.Bus && reply.Drop,
          "I DOS core startup supplies a usable logical binding pool");
    if (reply.Drop) reply.Drop(reply.Bus);
    i2cif_poll_context(0);
    check(fixture_h_state(client, dos_h_target, 0) &&
          i2cif_target_poll(client, dos_h_target, PLAT_I2C_POLL_START,
                           &byte, 1, &used, &no_bytes) == PLAT_I2C_NOT_READY &&
          !byte && !used && !no_bytes && !fixture_poll_reads,
          "DOS H calls outside the core poll cannot admit");
    module_poll_call = poll_dos_h;
    core_poll();
    core_poll();
    check(dos_h_finished == 1 && !i2cif_stop_pending(0xA8) && fixture_poll_reads == 1 &&
          fixture_h_state(client, dos_h_target, 0),
          "DOS H finishes after admission drops and late calls stay in software");
    bus->release(I2C_IF_IMAGE, client);
    check(!i2cif_reserve_exit(), "DOS exit is vetoed by the revoked target");
    i2cif_target_close(client, dos_h_target);
    i2cif_owner_stop_later(0xA8, NULL);
    core_poll();
    check(i2cif_reserve_exit(), "DOS poll clears the exit veto after Close");
    check(dos_h_reserved && !fixture_poll_reserved, "DOS H holds and releases the controller");
    i2cif_image_ready();
}

#ifdef PLAT_NO_INTREE_I2C
static void test_real_lifecycle(struct pcidev *pci)
{
    static const struct i2c_client client = { NULL, NULL, NULL, NULL, NULL };
    static const u8 addresses[] = I2C_USUAL_ADDRESSES;
    const struct i2c_bus_if *bus = i2cif_get();
    struct i2c_inventory_entry entry;
    u32 cookie = 0, evidence;
    u16 total;
    u8 complete, fallback;
    int expected_wire[ARRAY_SIZE(wire)] = {0};
    unsigned i;
    int stopped = retired, native_total, native_complete;

    real_lifecycle = 1;
    probe_ack = 1;
    probe_busy = 1;
    memset(wire, 0, sizeof(wire));
    pci_fill(pci, 0, 0x15, 0);
    i2cif_poll_context(1);
    check(real_start_owner(pci, 1, 0xA8) == 0 &&
          i2cif_owner_present(0xA8) && fixture_bus.live,
          "client-free core: start publishes the controller");
    real_poll();
    check(resume_probes == ARRAY_SIZE(addresses) + 1 && cache_complete && cache_ack == 1 &&
          !real_address_attached(&fixture_bus, 0x15),
          "client-free core: complete fallback scan without a local client");
    for (i = 0; i < ARRAY_SIZE(addresses); i++) expected_wire[addresses[i]]++;
    expected_wire[addresses[0]]++;
    check(!memcmp(wire, expected_wire, sizeof(wire)),
          "client-free core: only discovery touches the bus");
    bus->inventory(&entry, 1, 0xA8, &native_total, &native_complete);
    check(native_complete && native_total == 1 && entry.probed && entry.device.addr[0] == 0x15,
          "client-free core: native inventory returns the ACK-positive candidate");
    check(!bus->addref(I2C_IF_IMAGE, &client) && !bus->register_client(&client),
          "client-free core: register an external client");
    check(!i2cif_target_inventory(&client, &cookie, 0, &entry, &evidence, &total,
                                  &complete, &fallback) && complete && fallback && total == 1 &&
          entry.device.addr[0] == 0x15,
          "client-free core: inventory returns the ACK-positive candidate");
    bus->release(I2C_IF_IMAGE, &client);
    real_suspend_owner(0xA8);
    check(i2cif_owner_is_suspended(0xA8) && retired == stopped + 1 && !retired_hw,
          "client-free core: suspend retires the grant");
    check(real_start_owner(pci, 1, 0xA8) == 0 && i2cif_owner_present(0xA8) &&
          !i2cif_owner_is_suspended(0xA8), "client-free core: resume publishes a grant");
    real_stop_owner(0xA8, 1);
    check(!fixture_bus.live && !i2cif_owner_present(0xA8),
          "client-free core: stop retires the grant");
    probe_busy = -1;
    resume_probes = 0;
    check(real_start_owner(pci, 1, 0xA8) == 0 && i2cif_owner_present(0xA8) &&
          fixture_bus.live && resume_probes == 3 && !cache_complete && !cache_ack,
          "client-free core: persistent probe errors publish a live bus with incomplete evidence");
    bus->inventory(&entry, 1, 0xA8, &native_total, &native_complete);
    check(!native_complete && !native_total,
          "client-free core: native inventory reports the incomplete scan");
    probe_busy = 0;
    real_shutdown();
    check(!fixture_bus.live && !i2cif_owner_present(0xA8),
          "client-free core: shutdown retires the grant");
    i2cif_poll_context(0);
}
#else
static void test_real_lifecycle(struct pcidev *pci)
{
    static const struct i2c_client client = { NULL, NULL, NULL, NULL, NULL };
    const struct i2c_bus_if *bus = i2cif_get();
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET target = 0;
    u32 cookie = 0, evidence;
    u16 total;
    u8 complete, fallback;

    real_lifecycle = 1;
    probe_ack = 1;
    pci_fill(pci, 0, 0x15, 0);
    check(!bus->addref(I2C_IF_IMAGE, &client) &&
          bus->register_client(&client) == I2C_IF_NOT_READY,
          "DOS registration outside poll is deferred");
    i2cif_poll_context(1);
    check(!bus->register_client(&client), "register fixture client inside poll");
    check(real_start_owner(pci, 1, 0xA8) == 0 && cache_complete && cache_ack && resume_probes,
          "first start caches fresh ACK evidence");
    check(!i2cif_target_inventory(&client, &cookie, 0, &entry, &evidence, &total,
                                  &complete, &fallback) && complete && fallback,
          "read snapshot at first start");
    i2cif_poll_context(0);
    check(i2cif_target_open(&client, bus->open_bus(NULL, 0xA8), &entry, evidence, 0x15,
                            PLAT_I2C_SPEED_STANDARD, &target, &info) == PLAT_I2C_NOT_READY &&
          !target, "DOS Open outside poll is refused");
    if (target) i2cif_target_close(&client, target);
    i2cif_poll_context(1);
    check(!i2cif_target_open(&client, bus->open_bus(NULL, 0xA8), &entry, evidence,
                             0x15, PLAT_I2C_SPEED_STANDARD, &target, &info),
          "open target at the detected address");
    memset(wire, 0, sizeof(wire));
    discover_fallback(&fixture_bus, 0xA8);
    check(!wire[0x2C] && cache_complete, "fallback discovery skips a published owner");
    i2cif_poll_context(0);
    ent_shutdown(0);
    check(retired == 1 && retired_hw && !fixture_bus.live,
          "serialized core suspend retires the real I2C bus synchronously with hardware access");
    core_poll();

    memset(wire, 0, sizeof(wire));
    resume_probes = 0;
    i2cif_poll_context(1);
    check(real_start_owner(pci, 1, 0xA8) == 0 && !wire[0x15],
          "resume skips every access to a held address");
    check(cache_complete && resume_probes == ARRAY_SIZE(usual) - 1,
          "resume probes the other addresses and completes the fallback cache");
    i2cif_target_close(&client, target);
    target = 0;
    cookie = 0;
    check(!i2cif_target_inventory(&client, &cookie, 0, &entry, &evidence, &total,
                                  &complete, &fallback) && complete && fallback &&
          !i2cif_target_open(&client, bus->open_bus(NULL, 0xA8), &entry, evidence,
                             0x15, PLAT_I2C_SPEED_STANDARD, &target, &info) && target,
          "resume reopens the held address from the new view");
    i2cif_target_close(&client, target);
    real_stop_owner(0xA8, 1);
    probe_ack = 0;
    check(real_start_owner(pci, 1, 0xA8) == 0 && cache_complete && !cache_ack,
          "STOP and restart clear old positive ACK evidence");
    real_stop_owner(0xA8, 1);
    probe_busy = 1;
    check(real_start_owner(pci, 1, 0xA8) == 0 && !cache_complete && !cache_ack,
          "BUSY leaves discovery incomplete");

    retired = 0;
    i2c_busy = 1;
    ent_shutdown(0);
    check(!retired && i2cif_stop_pending(I2C_OWN_ALL),
          "nested core suspend defers even inside a delivery context");
    i2c_busy = 0;
    i2cif_pump();
    check(retired == 1 && !retired_hw, "deferred nested suspend retires in software");
    bus->release(I2C_IF_IMAGE, &client);
    i2cif_poll_context(0);
}
#endif

#include "winmod.h"
#include <stddef.h>
#include "tlogicalroute.inc"

#if PLAT_ACPI_IDENT_ENABLED
static void test_identity_start_restart(void)
{
    static const struct i2c_client client;
    const struct i2c_bus_if_v3 *v3 = (const struct i2c_bus_if_v3 *)i2cif_get();
    const struct i2c_bus_if *prefix = &v3->v2.v1;
    unsigned original_length, offset, i;
    PLAT_ACPI_IDENT id;
    u16 total;
    u8 complete;
    u32 opts = cb->opts;

    i2cif_poll_context(1);
    real_shutdown();
    i2cif_image_ready();
    i2cif_pool_start();
    check(!prefix->addref(I2C_IF_IMAGE, &client) && !prefix->register_client(&client),
          "L production startup registers an identity client");
    /* Reveal an earlier pad on rediscovery without moving the first pad. */
    identity_fixture_load();
    original_length = route_length;
    offset = sizeof(route_keyboard) + sizeof(route_controller);
    for (i = route_length; i > offset; i--)
        route_aml[i - 1 + sizeof(route_pad)] = route_aml[i - 1];
    memcpy(route_aml + offset, route_pad, sizeof(route_pad));
    route_length += sizeof(route_pad);
    route_aml[offset + 7] = '1';
    route_aml[offset + 35] = 0x51;
    route_aml[offset + 40] = 0x20;
    cb->opts |= OPT_NOI2C;
    real_start(NULL, 0);
    id.Size = sizeof(id);
    check(!v3->acpi_input_nodes(&client, 0, &id, &total, &complete) &&
          id.Kind == PLAT_ACPI_NODE_KEYBOARD && total == 33 && !complete &&
          !v3->acpi_input_nodes(&client, 1, &id, &total, &complete) &&
          id.Kind == PLAT_ACPI_NODE_HIDI2C && nacpi == -1,
          "L production I2C-off first start inventories mixed AML");
    identity_extent = 0;
    identities->scratch = kmalloc(ACPI_IDENT_SCRATCH_BYTES);
    check(!real_start_owner(NULL, 0, I2C_OWN_NONE) &&
          !v3->acpi_input_nodes(&client, 0, &id, &total, &complete) &&
          id.Kind == PLAT_ACPI_NODE_KEYBOARD && total == 33 && !complete &&
          !v3->acpi_input_nodes(&client, 1, &id, &total, &complete) &&
          id.Kind == PLAT_ACPI_NODE_HIDI2C && nacpi == -1,
          "L production owner-mode I2C-off first scan inventories mixed AML");
    cb->opts &= ~OPT_NOI2C;
    route_discover = 1;
    real_start(NULL, 0);
    check(nacpi == 1 && real_cached_identity(0) == 1,
          "L production discovery caches first-scan identity");
    real_suspend();
    check(nacpi == -1, "L production suspend invalidates discovery");
    route_aml[offset + 35] = 0x50;
    real_start(NULL, 0);
    check(nacpi == 2 && real_cached_identity(0) == ACPI_IDENT_NONE &&
          real_cached_identity(1) == 1, "L production restart refreshes shifted identity ordinal");
    for (i = offset; i < original_length; i++) route_aml[i] = route_aml[i + sizeof(route_pad)];
    route_length = original_length;
    route_discover = 0;
    cb->opts = opts;
    prefix->unregister_client(&client);
    prefix->release(I2C_IF_IMAGE, &client);
    real_shutdown();
    i2cif_pool_stop();
    i2cif_poll_context(0);
}
#endif

static void test_dos_import_route(struct core_params *params, int startup_case)
{
    struct route_module {
        struct winmod_header header;
        struct winmod_import import;
        struct i2c_client client;
        const struct i2c_bus_if_v2 *bus;
    } image;
    struct core_params boot = *params;
    struct wincb *control_block = (struct wincb *)boot.cb_lin;
    u32 options = control_block->opts;
    static u8 module_windows[4][sizeof(image) + 3];
    struct route_module *loaded =
        (struct route_module *)(((u32)module_windows[startup_case] + 3) & ~3UL);
    int loaded_ok;

    memset(&image, 0, sizeof(image));
    image.header.signature = PLAT_MOD_SIGNATURE;
    image.header.header_version = PLAT_MOD_HEADER_VERSION;
    image.header.if_major = PLAT_MOD_IF_MAJOR;
    image.header.image_size = sizeof(image);
    image.header.load_base = (u32)loaded;
    image.header.imports = offsetof(struct route_module, import);
    image.header.import_count = 1;
    image.header.client_offset = offsetof(struct route_module, client);
    image.import.service = PLAT_SVC_BUS_IF;
    image.import.slot = offsetof(struct route_module, bus);

    real_lifecycle = 0;
    fixture_ack = 3;
    plat_mode = PM_DOS;
    i2cif_pool_stop();
#if PLAT_ACPI_IDENT_ENABLED
    route_start_case = startup_case;
    memset(&route_start, 0, sizeof(route_start));
    if (startup_case) {
        boot.flags = 0;
        if (startup_case == 1) control_block->opts |= OPT_NOI2C;
        i2cif_poll_context(1);
        real_shutdown();
        i2cif_poll_context(0);
        i2cif_image_ready();
        route_boot = 1;
    }
#else
    (void)startup_case;
#endif
    /* The DOS loader enters the core under CLI, outside the provider gate. */
    dos_loader_mask = 1;
    core_init(&boot);
    dos_loader_mask = 0;
    route_boot = 0;
#if PLAT_ACPI_IDENT_ENABLED
    if (!startup_case) i2cif_identity_join(NULL, 0, NULL);
    else if (startup_case == 1) check(nacpi == -1, "L DOS I2C-off boot leaves discovery disabled");
#endif
    mod_resume();
    mod_window((u32)loaded);
    loaded_ok = !mod_load(&image, sizeof(image));
    check(loaded_ok, "I real DOS module loader patches the import");
    if (loaded_ok) {
        fixture_bus.live = 1;
        i2cif_owner_started(0xA8);
        core_poll();
        i2cif_poll_context(1);
#if PLAT_ACPI_IDENT_ENABLED
        if (startup_case) {
            const struct i2c_bus_if *bus = &loaded->bus->v1;
            check_identity_start_route(bus, &loaded->client, 1);
            bus->unregister_client(&loaded->client);
            bus->release(I2C_IF_IMAGE, &loaded->client);
        } else
#endif
            check_logical_route(loaded->bus, &loaded->client, 0xA8);
        i2cif_poll_context(0);
    }
    core_shutdown(0);
    control_block->opts = options;
#if PLAT_ACPI_IDENT_ENABLED
    route_start_case = 0;
#endif
}

#ifdef PLAT_NO_INTREE_I2C
int main(void)
{
    struct pcidev pci;

    cb = &control;
    i2cif_image_ready();
    test_real_lifecycle(&pci);
    printf("tcorei2c client-free: %d/%d checks passed\n", checks - fails, checks);
    return fails != 0;
}
#else
int main(void)
{
    struct core_params p;
    struct pcidev d;
    memset(&p, 0, sizeof(p));
    p.cb_lin = (u32)&control;
    p.flags = CPF_PNP;
    vxd_core_init(&p);
    check(owner_calls == 1 && last_owner == I2C_OWN_NONE && !owner_count && !legacy_calls,
          "PnP init starts only firmware-managed controllers");
    child_count = 2;
    pci_fill(&d, 0, 0x15, 0);
    check(vxd_core_pnp_start(&d) == 1 && owner_calls == 2 && last_owner == 0xA8 &&
          last_bar == 0xF0310000 && owner_count == 1, "uses supplied BAR, returns attached");
    d.fn = 1;
    child_count = 0;
    check(vxd_core_pnp_start(&d) == 0 && last_owner == 0xA9 && owner_calls == 3,
          "valid controller without a HID child returns zero");
    child_count = -1;
    check(vxd_core_pnp_start(&d) == -1 && owner_calls == 4,
          "module start failure is retryable");
    pci_fill(&d, 0, 31, 4);
    d.sub = 5;
    check(vxd_core_pnp_start(&d) == 0 && owner_calls == 4,
          "validated i801 handover leaves pad discovery to PS/2 and skips LPSS probing");
    pci_fill(&d, 0, 0x15, 2);
    d.cls = 0x11; d.device = 0x31AC; child_count = 1;
    check(vxd_core_pnp_start(&d) == 1 && owner_calls == 5, "Gemini Lake 31AC of class 1180h is an I2C controller");
    d.device = 0x9D31;
    check(vxd_core_pnp_start(&d) == 0 && owner_calls == 5, "a thermal function of class 1180h (9D31) is not touched");
    d.device = 0x31BC;
    check(vxd_core_pnp_start(&d) == 0 && owner_calls == 5, "31BC of class 1180h is not touched");
    child_count = -1;
    vxd_core_pnp_stop(0xB0, 1);
    check(stopped == 1 && last_stop == 0xB0, "per-function stop does not depend on the PCI inventory");
    vxd_core_pnp_stop(0xA9, 0);
    check(stopped == 1 && software_stops == 1 && last_stop == 0xA9,
          "revoked handover retires the I2C owner without I2C hardware access");
    vxd_core_shutdown(0);
    vxd_core_resume();
    check(shutdowns == 1 && owner_calls == 6 && last_owner == I2C_OWN_NONE &&
          !owner_count && !legacy_calls, "PnP resume starts only I2C_OWN_NONE");

    guard_poll = 1;
    now = 499;
    vxd_core_poll();
    check(guarded_poll == 1 && !unguarded_poll && !i2c_busy,
          "normal poll holds the I2C guard and skips nested I2C work");
    check(owner_calls == 6, "firmware-managed setup waits for the retry interval");
    now++;
    child_count = 1;
    vxd_core_poll();
    check(owner_calls == 7 && last_owner == I2C_OWN_NONE, "poll retries only the firmware-managed setup");
    now += 500;
    vxd_core_poll();
    check(owner_calls == 7, "successful setup clears the retry");

    check(guarded_poll == 3 && !unguarded_poll && !i2c_busy,
          "firmware retry also retains the outer poll guard");
    i2c_busy = 1;
    vxd_core_poll();
    check(guarded_poll == 3 && !unguarded_poll && i2c_busy,
          "a busy I2C owner keeps its guard across a poll");
    vxd_core_pnp_firmware_again();
    vxd_core_poll();
    check(!n_firmware_stops && owner_calls == 7, "a firmware route that may be open now waits for the owner too");
    i2c_busy = 0;
    vxd_core_poll();
    check(n_firmware_stops == 1 && owner_calls == 8 && last_owner == I2C_OWN_NONE, "the next poll starts the owner anew");
    vxd_core_poll();
    check(n_firmware_stops == 1 && owner_calls == 8, "and once only");
    vxd_core_pnp_firmware_stop();
    check(n_firmware_stops == 2 && owner_calls == 8, "a stop by Windows closes the firmware's controllers at once");
    vxd_core_poll();
    check(n_firmware_stops == 3 && owner_calls == 9, "and the next poll opens those that are left");
    vxd_core_pnp_firmware_wake(0);
    check(!n_firmware_suspends, "a wake waits for the poll");
    vxd_core_poll();
    vxd_core_poll();
    check(n_firmware_suspends == 1 && n_firmware_stops == 3 && owner_calls == 10, "which sets the controllers up again, once");
    wake_lost = 0;
    vxd_core_pnp_firmware_wake(0);
    vxd_core_poll();
    check(n_firmware_suspends == 1 && owner_calls == 10, "a wake that lost nothing leaves them open");
    vxd_core_pnp_firmware_wake(1);
    vxd_core_poll();
    check(n_firmware_suspends == 2 && owner_calls == 11, "but not where the checks are made again");
    now += 20000;
    vxd_core_poll();
    vxd_core_poll();
    check(owner_calls == 11, "no tries where none is missing");
    {
        static const u32 pause[] = { 500, 1000, 2000, 4000, 8000 };
        int k, n;
        for (n = 0; n < 2; n++) {
            n_missing = 1;
            owner_calls = n_asked = 0;
            if (n) vxd_core_pnp_firmware_late();
            else {
                vxd_core_pnp_firmware_wake(1);
                vxd_core_poll();
                owner_calls = 0;
            }
            vxd_core_poll();
            for (k = 0; k < 5; k++) {
                now += pause[k] - 1;
                vxd_core_poll();
                check(owner_calls == k, "a missing one is not tried before its time");
                now++;
                vxd_core_poll();
                check(owner_calls == k + 1, "but then");
            }
            now += 60000;
            vxd_core_poll();
            vxd_core_poll();
            check(owner_calls == 5, "five times at most");
        }
        n = n_firmware_stops;
        vxd_core_pnp_firmware_late();
        vxd_core_poll();
        owner_calls = n_asked = 0;
        answers_at = 2;
        now += 500;
        vxd_core_poll();
        check(owner_calls == 1 && n_firmware_stops == n, "still missing");
        now += 1000;
        vxd_core_poll();
        vxd_core_poll();
        check(owner_calls == 3 && n_firmware_stops == n + 1, "it came late: the owner is started anew, for its clients");
        now += 60000;
        vxd_core_poll();
        vxd_core_poll();
        check(owner_calls == 3 && n_firmware_stops == n + 1, "and that is all");
        /* one that was refused opens by a start of Windows: one restart */
        n_missing = 1;
        vxd_core_pnp_firmware_again();
        vxd_core_poll();
        n_missing = 0;
        n = n_firmware_stops;
        owner_calls = 0;
        vxd_core_pnp_firmware_again();
        vxd_core_poll();
        vxd_core_poll();
        check(owner_calls == 1 && n_firmware_stops == n + 1, "a start by Windows restarts the owner once");
        /* a wake while the poll is suspended */
        n = n_firmware_suspends;
        owner_calls = 0;
        vxd_core_pnp_firmware_wake(1);
        vxd_core_resume();
        check(owner_calls == 1 && n_firmware_suspends == n, "the resume of the poll starts them, wake or not");
        vxd_core_poll();
        check(owner_calls == 1 && n_firmware_suspends == n, "and only once");
        n_missing = 1;
        answers_at = 0;
        vxd_core_pnp_firmware_wake(1);
        vxd_core_resume();
        now += 500;
        vxd_core_poll();
        check(owner_calls == 3, "one that is missing after it is tried again");
        n_missing = 0;
    }
    owner_calls = 7;
    guard_poll = 0;
    plat_mode = PM_DOS;
    p.flags = 0;
    core_init(&p);
    core_pnp_stop(0, 1);
    check(stopped == 1, "PnP stop leaves the DOS I2C inventory alone");
    core_shutdown(0);
    core_resume();
    check(legacy_calls == 2 && legacy_count == 1 && shutdowns == 2 &&
          owner_calls == 7, "DOS init and resume keep the legacy entry and boot inventory");
    plat_mode = PM_VXD;
    p.flags = CPF_PNP;
    child_count = 0;
    core_init(&p);
    d.vendor = 0x1022;
    check(core_pnp_start(&d) == 0 && owner_calls == 8,
          "a non-Intel PCI function does not open an LPSS controller");
    now += 1000;
    core_poll();
    check(owner_calls == 8, "no firmware HID children means no retry");
    test_dos_ring(&p);
    test_dos_target_exit();
    test_real_lifecycle(&d);
    test_dos_import_route(&p, 0);
#if PLAT_ACPI_IDENT_ENABLED
    test_dos_import_route(&p, 1);
    test_dos_import_route(&p, 2);
    test_dos_import_route(&p, 3);
    test_identity_start_restart();
#endif
    printf("tcorei2c: %d/%d checks passed\n", checks - fails, checks);
    return fails != 0;
}
#endif
