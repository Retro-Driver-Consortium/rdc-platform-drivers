/* I2C lifecycle tests through real CONFIGMG handling, core and bus interface.
   Controller I/O and firmware discovery are stubbed. */
#include "i2cbus.h"
#include "i2cif_private.h"

struct i2cbus { u32 bdf; };
static struct i2cbus test_bus = { 0xA8 };
static int expose_firmware_bus;
static void (*during_controller_start)(void);
static int discovery_errors, fail_next_pci_open;
static int missing_i2c_bus, i2c_revoked, i2c_write_attempts, firmware_scans;
static int i2c_hardware_transfers, i2c_allocations;
static int fixture_fallback, discovery_probes, discovery_complete;
static unsigned discovery_ack;
static void (*during_i2c_transfer)(int wn, int rn);

#if PLAT_ACPI_IDENT_ENABLED
static int route_start_alloc(u32 size);
#endif
void *kmalloc(u32 n)
{
    void *p;
#if PLAT_ACPI_IDENT_ENABLED
    if (route_start_alloc(n)) return NULL;
#endif
    p = calloc(1, n);
    if (p) i2c_allocations++;
    return p;
}
void kfree(void *p)
{
    if (p) i2c_allocations--;
    free(p);
}
void mdelay(u32 ms) { mock_systime += ms; }
void log_init(void) {}
void pool_init(u32 lin, u32 phys, u32 n) { (void)lin; (void)phys; (void)n; }
u32 pool_free_bytes(void) { return 0; }
void log_copy(char *buf, u32 max, u32 *len) { (void)buf; (void)max; *len = 0; }
u32 dbg_level;
#define DBG(...) do { if (dbg_level) kprintf(__VA_ARGS__); } while (0)

int pci_scan(struct pcidev *out, int max)
{
    if (!max || pci_fill(out, 0, 0x15, 0)) return 0;
    return 1;
}
void pci_relocate_all(int all) { (void)all; }
int acpi_hid_i2c(struct acpi_hidi2c *out, int max) { (void)out; (void)max; return 0; }
int acpi_hid_i2c_owner(struct acpi_hidi2c *out, int max) { return acpi_hid_i2c(out, max); }
int acpi_hid_i2c_discover(struct acpi_hidi2c *out, int max, u32 (*rates)[4])
{
    (void)rates;
    return acpi_hid_i2c_owner(out, max);
}
void i2c_bus_mode(u32 owner)
{
    if (owner == I2C_OWN_NONE) firmware_scans++;
}
void i2c_resolve(const char *path, u32 *owner) { (void)path; *owner = I2C_OWN_UNKNOWN; }
u32 i2c_bus_owner(struct i2cbus *b) { return b->bdf; }
u32 i2c_bus_id(struct i2cbus *b) { return b->bdf; }
struct i2cbus *i2c_bus_get(const char *path) { (void)path; return NULL; }
void i2c_firmware_fresh(void) { }
int i2c_firmware_intact(void) { return 0; }

struct i2cbus *i2c_bus_pci(struct pcidev *d)
{
    if (PCI_BDF(d) != test_bus.bdf || missing_i2c_bus) return NULL;
    if (fail_next_pci_open) {
        fail_next_pci_open = 0;
        return NULL;
    }
    pci_starts[0]++;
    discovery_ack = discovery_complete = 0;
    pci_live[0] = 1;
    i2c_revoked = 0;
    if (during_controller_start) {
        void (*notify)(void) = during_controller_start;
        during_controller_start = NULL;
        notify();
    }
    return &test_bus;
}

void i2c_bus_off_one(u32 bdf, int hw)
{
    if (bdf != test_bus.bdf || !pci_live[0]) return;
    mock_stop_owner(bdf, hw);
}
void i2c_bus_off(int hw) { i2c_bus_off_one(test_bus.bdf, hw); }

void i2c_bus_revoke(u32 owner)
{
    check(mock_irq_mask, "I2C revoke: interrupts are masked");
    if (owner == I2C_OWN_ALL || owner == test_bus.bdf) i2c_revoked = 1;
}

struct i2cbus *i2c_bus_live(u32 owner, u32 key)
{
    return pci_live[0] && owner == test_bus.bdf && key == owner ? &test_bus : NULL;
}

int i2c_bus_next(int *slot, u32 *owner, u32 *key)
{
    if ((*slot)++) return 0;
    if (expose_firmware_bus) {
        *owner = I2C_OWN_NONE;
        *key = 0xF1201000UL;
        return 1;
    }
    if (!pci_live[0]) return 0;
    *owner = *key = test_bus.bdf;
    return 1;
}

int i2c_bus_lookup(const char *path, u32 bdf, u32 *owner, u32 *key)
{
    *owner = *key = bdf;
    return !path && i2c_bus_live(bdf, bdf) != NULL;
}

int i2c_xfer(struct i2cbus *b, int addr, const u8 *w, int wn, u8 *r, int rn)
{
    (void)addr; (void)w;
    if (i2c_revoked) return -1;
    check(b == &test_bus && pci_live[0], "I2C interface: raw transfer has a live controller");
    i2c_hardware_transfers++;
    if (during_i2c_transfer) {
        void (*callback)(int, int) = during_i2c_transfer;
        during_i2c_transfer = NULL;
        callback(wn, rn);
        if (i2c_revoked) return -1;
    }
    if (wn) i2c_write_attempts++;
    if (wn || rn != 1) return -1;
    *r = 0;
    return 0;
}

int gpio_get(const char *path, u16 pin) { (void)path; (void)pin; return -1; }
int gpio_set(const char *path, u16 pin, int val) { (void)path; (void)pin; (void)val; return -1; }
/* Both VxDs exercise the owner-only I2C build. */
#include "../../../i2c/i2chid/i2c.c"
int i2c_discovery_probe(struct i2cbus *bus, u8 addr)
{
    check(bus == &test_bus && pci_live[0] && !i2c_revoked,
          "I2C discovery probe uses a live bus");
    discovery_probes++;
    if (discovery_errors) {
        if (discovery_errors > 0) discovery_errors--;
        return I2C_XFER_BUSY;
    }
    return addr != 0x15;
}
void i2c_store_fallback(struct i2cbus *bus, unsigned ack, int complete)
{
    check(bus == &test_bus, "I2C fallback evidence belongs to the probed bus");
    discovery_ack = ack;
    discovery_complete = complete;
}
int i2c_cached_fallback(u32 owner, u32 key, unsigned *ack)
{
    *ack = fixture_fallback ? (unsigned)fixture_fallback : discovery_ack;
    return i2c_bus_live(owner, key) && (fixture_fallback || discovery_complete);
}
#define PLAT_TEST_ROUTED_IDENT
#define ROUTE_IRQ_DEPTH mock_irq_mask
#define ROUTE_LOADER_MASK 0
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

static int vxd_h_finished, vxd_h_reserved;

static void finish_vxd_h(u32 owner, int hw)
{
    check(owner == test_bus.bdf && !hw, "VxD H finishes in software");
    vxd_h_finished++;
}

static void deliver_vxd_h_loss(void)
{
    vxd_h_reserved = fixture_poll_reserved;
    i2cif_owner_stop_later(test_bus.bdf, finish_vxd_h);
    i2cif_pump();
    check(!vxd_h_finished && i2cif_stop_pending(test_bus.bdf),
          "VxD H event pump defers finish while Poll holds admission");
}

static void lose_vxd_h(void)
{
    int was_started = started, was_up = core_up, timer = poll_timer;
    started = core_up = poll_timer = 1;
#ifdef WIN9X
    ev_pending |= EV_POLL;
    poll_hook = deliver_vxd_h_loss;
    vxd_poll_appy(poll_generation);
    poll_hook = NULL;
#else
    during_core_poll = deliver_vxd_h_loss;
    fakecrs.eax = 2;
    call_vm_callback((void *)WINCORE_DDB[DDB_V86], VMH, &fakecrs, 0);
    if (win31_event.entry) {
        struct vm_callback callback = win31_event;
        win31_event.entry = NULL;
        call_vm_callback(callback.entry, VMH, &fakecrs, callback.ref);
    }
    during_core_poll = NULL;
#endif
    started = was_started;
    core_up = was_up;
    poll_timer = timer;
}

static void test_target_exit(void)
{
    const struct i2c_bus_if *bus = i2cif_get();
    static const struct i2c_client client = { NULL, NULL, NULL, NULL, NULL };
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET target = 0;
    u32 cookie = 0, evidence;
    u16 total;
    u8 complete, fallback;
    int old_nacpi = nacpi;
    int was_live = pci_live[0];
    int reserved;
    u8 byte, no_bytes = 9;
    u16 used = 9;
    check(bus->size == sizeof(struct i2c_bus_if_v3),
          "I VxD publishes the complete suffix");
    fixture_fallback = 1;
    nacpi = 0;
    pci_live[0] = 1;
    i2cif_owner_started(test_bus.bdf);
    check(!bus->addref(I2C_IF_IMAGE, &client) && !bus->register_client(&client),
          "VxD exit fixture pins and registers the client");
    check(!i2cif_target_inventory(&client, &cookie, 0, &entry, &evidence, &total,
                                  &complete, &fallback) && complete && fallback &&
          !i2cif_target_open(&client, bus->open_bus(NULL, test_bus.bdf), &entry, evidence,
                             entry.device.addr[0], PLAT_I2C_SPEED_STANDARD, &target, &info),
          "VxD exit fixture opens a cached target");
    check(fixture_h_state(&client, target, 1), "VxD H software calls on a live grant");
    fixture_poll_event = lose_vxd_h;
    check(i2cif_target_poll(&client, target, PLAT_I2C_POLL_START,
                           &byte, 1, &used, &no_bytes) == PLAT_I2C_NOT_READY &&
          !fixture_poll_event && !used && !no_bytes && !vxd_h_finished,
          "VxD H issued Poll drops its count on loss");
    i2cif_pump();
    check(vxd_h_finished == 1 && fixture_h_state(&client, target, 0) &&
          fixture_poll_reads == 1, "VxD H finish drains and late calls stay in software");
    check(vxd_h_reserved && !fixture_poll_reserved, "VxD H holds and releases the controller");
    bus->release(I2C_IF_IMAGE, &client);
    reserved = i2cif_reserve_exit();
    check(!reserved, "VxD exit is vetoed by the revoked target");
    if (reserved) i2cif_image_ready();
    i2cif_target_close(&client, target);
    i2cif_pump();
    check(i2cif_reserve_exit(), "VxD exit is available after the final Close");
    i2cif_image_ready();
    fixture_fallback = 0;
    nacpi = old_nacpi;
    pci_live[0] = was_live;
}

#define core_init real_core_init
#define core_poll real_core_poll
#define core_pnp_start real_core_pnp_start
#define core_pnp_stop real_core_pnp_stop
#define core_pnp_firmware_wake real_core_pnp_firmware_wake
#define core_pnp_firmware_late real_core_pnp_firmware_late
#define core_pnp_suspend real_core_pnp_suspend
#define core_shutdown real_core_shutdown
#define core_suspend real_core_suspend
#define core_resume real_core_resume
#define core_irq real_core_irq
#define core_api real_core_api
#include "../core/corent.c"
#undef core_init
#undef core_poll
#undef core_pnp_start
#undef core_pnp_stop
#undef core_pnp_firmware_wake
#undef core_pnp_firmware_late
#undef core_pnp_suspend
#undef core_shutdown
#undef core_suspend
#undef core_resume
#undef core_irq
#undef core_api

#ifndef WIN9X
#define ROUTE_GUARD_PAGES
int test_386_mapping(const struct i2c_bus_if *bus);
#endif
#include "tlogicalroute.inc"

static void run_live_logical_route(int startup_case)
{
    static const struct i2c_client client = { NULL, NULL, NULL, NULL, NULL };
    struct wincb control;
    const struct i2c_bus_if *bus;

    /* The mock allocator stands in for the DMA pool freed at image exit. */
    kfree(bindings);
#if PLAT_ACPI_IDENT_ENABLED
    kfree(identities);
#endif
    i2cif_pool_stop();
    memset(&control, 0, sizeof(control));
    control.magic = WIN_MAGIC;
    cb = &control;
    core_up = started = poll_timer = poll_suspended = poll_transition = 0;
    fakevm.client = (u32)&fakecrs;
    fakevm.high = 0;
    cb_far = 0;
    mock_timeout_fail = mock_page_fail = 0;
    real_i2c = 1;
    nacpi = startup_case ? -1 : 0;
    if (startup_case == 1) control.opts |= OPT_NOI2C;
    check(!vxd_control(0x00, VMH, 0, 0, 0), "I VxD initializes its BSS");
#ifdef WIN9X
    static_boot = deferred_boot = boot_options_pending = 0;
    mock_version = 0x400;
#else
    mock_version = 0x30A;
#endif
#if PLAT_ACPI_IDENT_ENABLED
    route_start_case = startup_case;
    memset(&route_start, 0, sizeof(route_start));
#endif
    if (startup_case == 1) mock_boot_options = "/NOI2C";
    check(!vxd_control(0x01, VMH, 0, 0, 0), "I VxD starts its real core");
    if (startup_case == 1) mock_boot_options = NULL;
#ifdef WIN9X
    bus = call_plat_bus(((const u32 *)WINCORE_DDB[DDB_SERVICES])[PLAT_GET_BUS_INTERFACE]);
#else
    fakecrs.eax = PLAT_API_GET_BUS_TABLE;
    vxd_v86api(VMH, &fakecrs);
    check(!fakecrs.eax && fakecrs.ecx == PLAT_QUERY_SIG, "I PLAT.386 V86 discovery");
    bus = (const struct i2c_bus_if *)fakecrs.edx;
#endif
#if PLAT_ACPI_IDENT_ENABLED
    if (!startup_case) i2cif_identity_join(NULL, 0, NULL);
#endif
    if (startup_case == 1) check(nacpi == -1, "L VxD I2C-off boot leaves discovery disabled");
    check(vxd_core_up() && bus, "I route is available after real VxD startup");
    if (bus) {
#ifndef WIN9X
        check(test_386_mapping(bus), "I PLAT.386 rejects unmapped and partly mapped native tables");
#endif
        fixture_fallback = 3;
        pci_live[0] = 1;
        i2c_revoked = 0;
        i2cif_owner_started(test_bus.bdf);
        i2cif_pump();
        check(!bus->addref(I2C_IF_IMAGE, &client) && !bus->register_client(&client),
              "I route registers after VxD startup");
#if PLAT_ACPI_IDENT_ENABLED
        if (startup_case) {
            check_identity_start_route(bus, &client, 0);
            bus->unregister_client(&client);
            bus->release(I2C_IF_IMAGE, &client);
        } else
#endif
            check_logical_route((const struct i2c_bus_if_v2 *)bus, &client, test_bus.bdf);
    }
    fixture_fallback = 0;
#if PLAT_ACPI_IDENT_ENABLED
    route_start_case = 0;
#endif
    cancel_poll_timer();
    core_shutdown(0);
    kfree(bindings);
#if PLAT_ACPI_IDENT_ENABLED
    kfree(identities);
#endif
    i2cif_pool_stop();
}

static void test_live_logical_route(void)
{
    run_live_logical_route(0);
#if PLAT_ACPI_IDENT_ENABLED
    run_live_logical_route(1);
    run_live_logical_route(2);
    run_live_logical_route(3);
#endif
}

#ifdef WIN9X
static void test_static_firmware_i2c(void)
{
    int scans = firmware_scans;
    init_static_test(0x40A);
    real_i2c = 1;
    vxd_control(0x01, VMH, 0, 0, 0);
    fire_batch();
    check(firmware_scans == scans && !poll_timer && !vxd_core_up(),
          "static firmware I2C: bootstrap runs no firmware scan or poll");
    mock_init_state = SYSSTATE_KERNEL32INITED;
    fire_batch();
    check(firmware_scans == scans + 1 && !pnp_nnodes && vxd_core_up() &&
          mock_last_timeout_ms == 16,
          "static firmware I2C: Appy reaches the firmware scan without a devnode or a mouse client");
    vxd_control(0x06, VMH, 0, 0, 0);
    real_i2c = static_boot = 0;
    mock_system_root = NULL;
}

static const struct i2c_bus_if *life_if;
static struct pnode *life_node;
static int life_attaches, life_detaches, life_detach_hw, life_suspends, life_resumes;
static u32 stop_notification;

static void life_attach(u32 bdf) { if (bdf == test_bus.bdf) life_attaches++; }
static void life_resume(u32 bdf) { if (bdf == test_bus.bdf) life_resumes++; }
static void life_suspend(u32 bdf)
{
    if (bdf != test_bus.bdf) return;
    life_suspends++;
    check(pci_live[0] && (!life_node || (!life_node->apm_parked && life_node->started)),
          "I2C interface: suspend callback precedes parking and hardware retirement");
}
static void life_detach(u32 bdf, int hw)
{
    if (bdf != test_bus.bdf) return;
    life_detaches++;
    life_detach_hw = hw;
}

static const struct i2c_client life_client = {
    life_attach, life_detach, life_suspend, life_resume, NULL
};
static const struct i2c_client fixed_life_client = { NULL, NULL, NULL, NULL, NULL };

static void stop_inside_i2c(int wn, int rn)
{
    u32 dn = life_node->dn;
    int starts_before = pci_starts[0];
    (void)wn; (void)rn;
    check(vxd_cmconfig(stop_notification, 0, dn, 0, 0) == CR_SUCCESS &&
          !life_node->started && !life_node->window && pci_live[0] &&
          i2cif_stop_pending(test_bus.bdf) && i2cif_stop_pending(I2C_OWN_ALL),
          "I2C interface: stop notification retires the devnode and defers teardown");
    if (stop_notification == CONFIG_REMOVE) {
        check(!life_node->dn && !pnp_node_by_dn(dn), "I2C interface: deferred REMOVE forgets the devnode");
        return;
    }
    check(i2c_start_owner(NULL, 0, test_bus.bdf) == -1,
          "I2C interface: the real owner start rejects a pending stop");
    check(vxd_cmconfig(CONFIG_START, 0, dn, 0, 0) == CR_SUCCESS &&
          life_node->retry_pci && restart_pci, "I2C interface: CONFIG_START arms a retry");
    batch_run();
    check(pci_starts[0] == starts_before && life_node->started != 2,
          "I2C interface: no handover while stop is pending");
    if (mock_pci_window[0] > 0xFFFFDFFFUL) {
        check(0, "I2C interface: moved BAR fits in 32 bits");
        return;
    }
    mock_pci_window[0] += 0x2000;
    mock_pci_bar[0] = (plat_u32)mock_pci_window[0];
}

static void resume_inside_i2c(int wn, int rn)
{
    int before = pci_starts[0], resumed = life_resumes;
    (void)wn; (void)rn;
    core_suspend();
    check(i2cif_stop_pending(I2C_OWN_ALL), "I2C interface: legacy suspend waits for admitted transfer");
    core_resume();
    check(legacy_i2c_retry && pci_starts[0] == before && life_resumes == resumed,
          "I2C interface: core_resume defers legacy start until suspend drains");
}

static void suspend_then_stop_inside_i2c(int wn, int rn)
{
    (void)wn; (void)rn;
    core_suspend();
    check(i2cif_stop_pending(I2C_OWN_ALL) && pci_live[0],
          "I2C interface: SUSPEND(ALL) defers with a live mapping");
    check(vxd_cmconfig(CONFIG_STOP, 0, life_node->dn, 0, 0) == CR_SUCCESS &&
          !life_node->started && !life_node->window && pci_live[0],
          "I2C interface: STOP retires the grant behind the deferred suspend");
    if (mock_pci_window[0] > 0xFFFFDFFFUL) {
        check(0, "I2C interface: moved BAR fits in 32 bits");
        return;
    }
    mock_pci_window[0] += 0x2000;
    mock_pci_bar[0] = (plat_u32)mock_pci_window[0];
}

static void test_i2c_interface(void)
{
    struct core_params params;
    struct wincb control, *saved_cb = cb;
    u8 byte;
    i2c_handle token;
    int hw_before, sw_before, writes_before, i;
    static const u32 notifications[] = { CONFIG_STOP, CONFIG_PREREMOVE, CONFIG_PREREMOVE2 };

    memset(&params, 0, sizeof(params));
    memset(&control, 0, sizeof(control));
    params.cb_lin = (u32)&control;
    params.flags = CPF_PNP;
    pnp_init();
    real_i2c = mock_i2c = pnp_active = core_up = started = poll_timer = 1;
    pci_live[0] = 0;
    poll_suspended = poll_transition = poll_deferred = 0;
    mock_version = 0x0400;
    mock_pci_bar[0] = mock_pci_window[0] = 0xF1201000UL;
    life_node = pnp_node_alloc();
    life_node->dn = 0x7580;
    life_node->kind = PK_PCI;
    life_node->bdf = test_bus.bdf;
    strcpy(life_node->id, "PCI\\VEN_8086&DEV_1234");
    core_init(&params);
    life_if = i2cif_get();
    check(!life_if->addref(I2C_IF_IMAGE, &life_client) && !life_if->register_client(&life_client),
          "I2C interface: register the detachable client");
    fail_next_pci_open = 1;
    vxd_cmconfig(CONFIG_START, 0, life_node->dn, 0, 0);
    fire_batch();
    check(!fail_next_pci_open && life_node->retry_pci && life_node->started != 2 &&
          !pci_live[0] && !life_attaches && !i2cif_owner_present(test_bus.bdf),
          "I2C interface: failed PCI open leaves CONFIG_START pending");
    vxd_cmconfig(CONFIG_START, 0, life_node->dn, 0, 0);
    fire_batch();
    check(life_node->started == 2 && !life_node->retry_pci && pci_live[0] && life_attaches == 1,
          "I2C interface: next CONFIG_START opens the PCI controller and attaches");

    check(!life_if->addref(I2C_IF_IMAGE, &fixed_life_client) &&
          !life_if->register_client(&fixed_life_client) &&
          !life_if->addref(test_bus.bdf, &fixed_life_client), "I2C interface: register a fixed client");
    check(vxd_cmconfig(CONFIG_TEST, 0, life_node->dn, 0, 0) == CR_FAILURE &&
          vxd_cmconfig(CONFIG_TEST, 1, life_node->dn, 0, 0) == CR_FAILURE &&
          life_node->started == 2 && !life_detaches, "I2C interface: CONFIG_TEST vetoes without retiring");
    life_if->release(I2C_IF_IMAGE, &fixed_life_client);
    check(vxd_cmconfig(CONFIG_TEST, 0, life_node->dn, 0, 0) == CR_SUCCESS,
          "I2C interface: CONFIG_TEST allows stop when the reference is released");

    for (i = 0; i < (int)ARRAY_SIZE(notifications); i++) {
        stop_notification = notifications[i];
        token = life_if->open_bus(NULL, test_bus.bdf);
        hw_before = pci_hw_stops[0];
        sw_before = pci_sw_stops[0];
        during_i2c_transfer = stop_inside_i2c;
        check(token && life_if->xfer(token, 0x15, NULL, 0, &byte, 1) == -1 &&
              i2cif_stop_pending(test_bus.bdf) && pci_live[0],
              "I2C interface: interrupted transfer aborts before teardown");
        core_poll();
        check(!i2cif_stop_pending(test_bus.bdf) && !pci_live[0] &&
              pci_hw_stops[0] == hw_before && pci_sw_stops[0] == sw_before + 1,
              "I2C interface: deferred stop finishes without writing the old BAR");
        batch_run();
        check(life_node->started == 2 && life_attaches == i + 2 &&
              life_if->xfer(token, 0x15, NULL, 0, &byte, 1) == I2C_IF_NOT_READY,
              "I2C interface: retry attaches at the new grant and leaves the old handle closed");
    }

    /* Exercise the owner-present gate when CONFIGMG has no started flag. */
    life_node->started = 0;
    stop_notification = CONFIG_REMOVE;
    during_i2c_transfer = stop_inside_i2c;
    token = life_if->open_bus(NULL, test_bus.bdf);
    check(token && life_if->xfer(token, 0x15, NULL, 0, &byte, 1) == -1,
          "I2C interface: REMOVE revokes a still-present owner");
    core_poll();
    check(!i2cif_owner_present(test_bus.bdf) && !pci_live[0] && !life_detach_hw,
          "I2C interface: deferred REMOVE completes in software");

    life_node->dn = 0x7581;
    vxd_cmconfig(CONFIG_START, 0, life_node->dn, 0, 0);
    fire_batch();
    vxd_cmconfig(CONFIG_APM, DDK95_SUSPEND_OK, life_node->dn, 0, 0);
    check(life_node->apm_parked && i2cif_owner_is_suspended(test_bus.bdf) && life_suspends == 1,
          "I2C interface: APM parks the suspended owner");
    core_resume();
    vxd_cmconfig(CONFIG_APM, DDK95_RESUME_SUSPEND, life_node->dn, 0, 0);
    fire_batch();
    check(life_node->started == 2 && life_resumes == 1 && life_attaches == 5,
          "I2C interface: APM resume preserves the client attachment");

    vxd_cmconfig(CONFIG_APM, DDK95_SUSPEND_OK, life_node->dn, 0, 0);
    fail_next_pci_open = 1;
    hw_before = pci_hw_stops[0];
    vxd_cmconfig(CONFIG_APM, DDK95_RESUME_SUSPEND, life_node->dn, 0, 0);
    fire_batch();
    check(!fail_next_pci_open && life_node->retry_pci && life_node->started != 2 &&
          !pci_live[0] && !i2cif_owner_present(test_bus.bdf) &&
          life_detaches == 5 && !life_detach_hw && pci_hw_stops[0] == hw_before,
          "I2C interface: failed APM PCI open leaves a retry and detaches in software");
    vxd_cmconfig(CONFIG_START, 0, life_node->dn, 0, 0);
    fire_batch();
    check(life_node->started == 2 && !life_node->retry_pci && pci_live[0] &&
          i2cif_owner_present(test_bus.bdf) && life_attaches == 6 && life_resumes == 1,
          "I2C interface: next CONFIG_START opens the PCI controller after failed APM resume");
    vxd_cmconfig(CONFIG_APM, DDK95_SUSPEND_OK, life_node->dn, 0, 0);
    check(life_node->apm_parked && !life_node->started &&
          vxd_cmconfig(CONFIG_STOP, 0, life_node->dn, 0, 0) == CR_SUCCESS &&
          !i2cif_owner_present(test_bus.bdf) && life_detaches == 6 && !life_detach_hw,
          "I2C interface: STOP detaches an APM-parked controller in software");
    core_shutdown(0);
    pnp_init();

    life_node = NULL;
    params.flags = 0;
    missing_i2c_bus = 0;
    core_init(&params);
    token = life_if->open_bus(NULL, test_bus.bdf);
    during_i2c_transfer = resume_inside_i2c;
    check(token && life_if->xfer(token, 0x15, NULL, 0, &byte, 1) == -1 && i2cif_stop_pending(I2C_OWN_ALL),
          "I2C interface: legacy stop stays pending until the interrupted transfer aborts");
    core_poll();
    check(!legacy_i2c_retry && life_resumes == 2 && life_attaches == 7 &&
          !life_if->xfer(token, 0x15, NULL, 0, &byte, 1),
          "I2C interface: core_poll drains and resumes the same legacy attachment");
    core_suspend();
    missing_i2c_bus = 1;
    core_resume();
    check(!i2cif_owner_present(test_bus.bdf) && life_detaches == 7 && !life_detach_hw,
          "I2C interface: vanished legacy bus detaches on resume");
    core_shutdown(0);

    params.flags = CPF_PNP;
    missing_i2c_bus = 0;
    pnp_active = 1;
    life_node = pnp_node_alloc();
    life_node->dn = 0x7582;
    life_node->kind = PK_PCI;
    life_node->bdf = test_bus.bdf;
    strcpy(life_node->id, "PCI\\VEN_8086&DEV_1234");
    core_init(&params);
    vxd_cmconfig(CONFIG_START, 0, life_node->dn, 0, 0);
    fire_batch();
    check(life_node->started == 2 && pci_live[0],
          "I2C interface: suspend regression starts with a valid grant");
    life_node->started = 1;
    pnp_park_owners(1);
    check(!life_node->apm_parked && pci_live[0], "I2C interface: parking skips this owner");
    hw_before = pci_hw_stops[0];
    sw_before = pci_sw_stops[0];
    writes_before = i2c_write_attempts;
    token = life_if->open_bus(NULL, test_bus.bdf);
    during_i2c_transfer = suspend_then_stop_inside_i2c;
    check(token && life_if->xfer(token, 0x15, NULL, 0, &byte, 1) == -1,
          "I2C interface: suspend and STOP abort the interrupted transfer");
    i2cif_pump();
    check(!i2cif_stop_pending(I2C_OWN_ALL) && !pci_live[0] &&
          pci_hw_stops[0] == hw_before && pci_sw_stops[0] == sw_before + 1 &&
          i2c_write_attempts == writes_before,
          "I2C interface: deferred SUSPEND(ALL) and STOP never write through the old BAR");
    core_shutdown(0);
    pnp_init();
    life_node = NULL;
    life_if->release(I2C_IF_IMAGE, &life_client);
    real_i2c = mock_i2c = missing_i2c_bus = 0;
    cb = saved_cb;
}

static int hardware_at_notification;

static void retire_start_inside_i2c(void)
{
    u32 sub = stop_notification == CONFIG_APM ? DDK98_SET_D1 : 0;
    check(starting_pci == life_node && !i2c_revoked,
          "I2C start: notification interrupts controller acquisition");
    check(vxd_cmconfig(stop_notification, sub, life_node->dn, 0, 0) == CR_SUCCESS &&
          i2c_revoked && !life_node->started && i2cif_stop_pending(test_bus.bdf),
          "I2C start: notification revokes the unpublished grant before returning");
    hardware_at_notification = i2c_hardware_transfers;
}

static struct pnode *start_test_node(u32 dn)
{
    struct pnode *p = pnp_node_alloc();
    p->dn = dn;
    p->kind = PK_PCI;
    p->bdf = test_bus.bdf;
    strcpy(p->id, "PCI\\VEN_8086&DEV_1234");
    return p;
}

static void test_i2c_start_cancelled(void)
{
    struct core_params params;
    struct wincb control, *saved_cb = cb;
    static const u32 notifications[] = { CONFIG_STOP, CONFIG_REMOVE, CONFIG_APM };
    u32 dn = 0x7583;
    int i;

    memset(&params, 0, sizeof(params));
    memset(&control, 0, sizeof(control));
    params.cb_lin = (u32)&control;
    params.flags = CPF_PNP;
    pnp_init();
    real_i2c = mock_i2c = pnp_active = core_up = started = poll_timer = 1;
    mock_version = 0x040A;
    poll_suspended = poll_transition = poll_deferred = 0;
    mock_pci_bar[0] = mock_pci_window[0] = 0xF1201000UL;
    core_init(&params);
    life_if = i2cif_get();
    check(!life_if->addref(I2C_IF_IMAGE, &life_client) && !life_if->register_client(&life_client),
          "I2C start: register a client before PCI handover");

    for (i = 0; i < (int)ARRAY_SIZE(notifications); i++) {
        struct i2c_inventory_entry entry;
        static const u8 addresses[] = I2C_USUAL_ADDRESSES;
        u32 cookie = 0, evidence;
        u16 total;
        u8 complete, fallback;
        int probes = discovery_probes;
        int attached = life_attaches, allocated = i2c_allocations, hw_stops = pci_hw_stops[0];
        life_node = start_test_node(dn);
        stop_notification = notifications[i];
        during_controller_start = retire_start_inside_i2c;
        check(vxd_cmconfig(CONFIG_START, 0, dn, 0, 0) == CR_SUCCESS,
              "I2C start: queue PCI handover");
        fire_batch();
        check(!during_controller_start && i2c_hardware_transfers == hardware_at_notification &&
              pci_hw_stops[0] == hw_stops, "I2C start: retirement allows no further hardware access");
        check(!i2cif_owner_present(test_bus.bdf) && life_attaches == attached &&
              i2c_allocations == allocated,
              "I2C start: cancelled owner stays unpublished and has no device allocations");
        check(stop_notification == CONFIG_REMOVE ? !pnp_node_by_dn(dn) :
              life_node->apm_parked == (stop_notification == CONFIG_APM),
              "I2C start: CONFIGMG records the remove or park");
        check(!i2cif_stop_pending(test_bus.bdf) && !pci_live[0],
              "I2C start: retirement is complete when the batch returns");
        if (!life_node->dn) life_node = start_test_node(dn);
        discovery_errors = 1;
        check(vxd_cmconfig(CONFIG_START, 0, dn, 0, 0) == CR_SUCCESS,
              "I2C start: queue a fresh handover without polling");
        fire_batch();
        check(life_node->started == 2 && i2cif_owner_present(test_bus.bdf) &&
              life_attaches == attached + 1 && !i2c_address_attached(&test_bus, 0x15),
              "I2C start: fresh grant publishes the owner and attaches the bus client");
        if (life_node->started != 2) {
            i2cif_pump();
            batch_run();
        }
        i2c_poll();
        check(i2c_hardware_transfers == hardware_at_notification &&
              discovery_probes == probes + ARRAY_SIZE(addresses) + 1 &&
              discovery_complete && discovery_ack == 1,
              "I2C start and poll: only bus-table discovery probes run");
        check(!i2cif_target_inventory(&life_client, &cookie, 0, &entry, &evidence, &total,
                                      &complete, &fallback) && complete && fallback && total == 1 &&
              entry.device.addr[0] == 0x15,
              "I2C start: inventory includes the probed candidate");
        if (cookie) i2cif_target_inventory(&life_client, &cookie, 0, NULL, NULL, NULL, NULL, NULL);
        vxd_cmconfig(CONFIG_REMOVE, 0, dn, 0, 0);
        check(!i2cif_owner_present(test_bus.bdf) && !pci_live[0] && i2c_allocations == allocated,
              "I2C start: removal retires the restarted owner");

        life_node = start_test_node(dn);
        discovery_errors = -1;
        probes = discovery_probes;
        cookie = 0;
        vxd_cmconfig(CONFIG_START, 0, dn, 0, 0);
        fire_batch();
        check(life_node->started == 2 && !life_node->retry_pci && pci_live[0] &&
              i2cif_owner_present(test_bus.bdf) && discovery_probes == probes + 3 &&
              !discovery_complete && !discovery_ack,
              "I2C start: persistent failure leaves a published bus and no pending retry");
        check(i2cif_target_inventory(&life_client, &cookie, 0, &entry, &evidence, &total,
                                     &complete, &fallback) == PLAT_I2C_NO_TARGET &&
              cookie && !complete && !total,
              "I2C start: inventory reports incomplete evidence");
        if (cookie) i2cif_target_inventory(&life_client, &cookie, 0, NULL, NULL, NULL, NULL, NULL);
        vxd_cmconfig(i == 0 ? CONFIG_STOP : CONFIG_REMOVE, 0, dn, 0, 0);
        fire_batch();
        check(!i2cif_owner_present(test_bus.bdf) && !pci_live[0] && i2c_allocations == allocated,
              "I2C start: STOP or REMOVE retires the bus with incomplete evidence");
        if (life_node->dn) vxd_cmconfig(CONFIG_REMOVE, 0, dn, 0, 0);
        discovery_errors = 0;
    }
    life_if->release(I2C_IF_IMAGE, &life_client);
    core_shutdown(0);
    pnp_init();
    life_node = NULL;
    real_i2c = mock_i2c = 0;
    cb = saved_cb;
}

static void try_plat_exit_inside_i2c(int wn, int rn)
{
    struct service_frame frames[2];
    (void)wn; (void)rn;
    check(call_plat_control(WINCORE_DDB[DDB_CONTROL], 0x1C, VMH, 0, 0, frames),
          "PLAT exit: vetoes a transfer in flight without an image reference");
    check(!pnp_shutting_down() && started && core_up && pci_live[0] &&
          !shutdown_notified && !i2cif_stop_pending(I2C_OWN_ALL),
          "PLAT exit: veto preserves PnP, the core and the I2C queue");
}

static void admit_late_transfer(void)
{
    /* Model a transfer preempted after admission and before completion. */
    find_owner(test_bus.bdf)->inflight++;
}

static void queue_late_shutdown(void)
{
    /* Model an already deferred shutdown at the reservation check. */
    struct event *e = &pending[head];
    memset(e, 0, sizeof(*e));
    e->kind = SHUTDOWN;
    e->owner = I2C_OWN_ALL;
    count = 1;
}

static void acquire_late_image_ref(void)
{
    check(!i2cif_get()->addref(I2C_IF_IMAGE, &life_client),
          "PLAT exit: a reference can still enter before reservation");
}

static i2c_handle exit_token;

static void try_admission_during_exit(void)
{
    const struct i2c_bus_if *bus = i2cif_get();
    u8 byte;
    check(!pnp_shutting_down() && pci_live[0],
          "PLAT exit: test admission before PnP teardown");
    check(bus->addref(I2C_IF_IMAGE, &life_client) == I2C_IF_NOT_READY &&
          bus->addref(test_bus.bdf, &life_client) == I2C_IF_NOT_READY &&
          bus->register_client(&life_client) == I2C_IF_NOT_READY &&
          !bus->open_bus(NULL, test_bus.bdf) &&
          bus->xfer(exit_token, 0x15, NULL, 0, &byte, 1) == I2C_IF_NOT_READY,
          "PLAT exit: reservation refuses new I2C admission");
}

static void test_plat_bus_exit(void)
{
    const struct i2c_bus_if *bus = i2cif_get();
    u32 control = WINCORE_DDB[DDB_CONTROL];
    struct service_frame frames[2];
    u32 init_count;
    i2c_handle token;
    u8 byte;
    int detached = life_detaches;

    /* Clear unrelated unload vetoes before testing the bus client. */
    static_boot = restore_event = poll_transition = poll_timer = 0;
    ev_pending = 0;
    started = core_up = 0;
    dyn_state = DYN_NEW;
    check(!call_plat_control(control, 0x1B, VMH, 0, 0, frames) && !pnp_shutting_down(),
          "PLAT exit: initialize the dynamic image");

    check(!bus->addref(I2C_IF_IMAGE, &life_client) &&
          call_plat_control(control, 0x1C, VMH, 0, 0, frames) && !pnp_shutting_down(),
          "PLAT exit: a held table alone vetoes dynamic unload");
    bus->release(I2C_IF_IMAGE, &life_client);
    pci_live[0] = started = core_up = 1;
    i2c_revoked = 0;
    i2cif_owner_started(test_bus.bdf);
    token = bus->open_bus(NULL, test_bus.bdf);
    during_i2c_transfer = try_plat_exit_inside_i2c;
    check(token && !bus->xfer(token, 0x15, NULL, 0, &byte, 1) && !during_i2c_transfer,
          "PLAT exit: the interrupted transfer completes");
    init_count = n_pnp_init;

    after_image_check = admit_late_transfer;
    check(call_plat_control(control, 0x1C, VMH, 0, 0, frames) &&
          !after_image_check && !exiting && find_owner(test_bus.bdf)->inflight == 1 &&
          !pnp_shutting_down() && started && core_up && pci_live[0] &&
          !shutdown_notified && !i2cif_stop_pending(I2C_OWN_ALL),
          "PLAT exit: reservation vetoes a late transfer before any teardown");
    find_owner(test_bus.bdf)->inflight--;

    after_image_check = queue_late_shutdown;
    check(call_plat_control(control, 0x1C, VMH, 0, 0, frames) &&
          !after_image_check && !exiting && count == 1 &&
          i2cif_stop_pending(I2C_OWN_ALL) && !shutdown_notified &&
          !pnp_shutting_down() && core_up && pci_live[0],
          "PLAT exit: reservation leaves a late queued shutdown untouched");
    count = 0;                        /* Remove the event injected by the test. */

    after_image_check = acquire_late_image_ref;
    check(call_plat_control(control, 0x1C, VMH, 0, 0, frames) &&
          !after_image_check && !exiting && i2cif_image_busy() &&
          !pnp_shutting_down() && core_up && pci_live[0],
          "PLAT exit: reservation preserves an image reference acquired after preflight");
    bus->release(I2C_IF_IMAGE, &life_client);

    check(!call_plat_control(control, 0x1B, VMH, 0, 0, frames) &&
          !pnp_shutting_down() && n_pnp_init == init_count &&
          bus->open_bus(NULL, test_bus.bdf) == token &&
          !bus->xfer(token, 0x15, NULL, 0, &byte, 1),
          "PLAT exit: after a late veto repeated init keeps working PnP and I2C");

    exit_token = token;
    after_exit_reservation = try_admission_during_exit;
    check(!call_plat_control(control, 0x1C, VMH, 0, 0, frames) &&
          !after_exit_reservation &&
          pnp_shutting_down() && !core_up && !i2cif_owner_present(test_bus.bdf) &&
          bus->addref(I2C_IF_IMAGE, &life_client) == I2C_IF_NOT_READY,
          "PLAT exit: dynamic unload succeeds once the transfer drains");
    pci_live[0] = 0;
    check(!call_plat_control(control, 0x1B, VMH, 0, 0, frames) &&
          !pnp_shutting_down() && n_pnp_init == init_count + 1,
          "PLAT exit: dynamic init after unload runs PnP initialization");

    i2cif_owner_started(test_bus.bdf);
    check(!bus->addref(I2C_IF_IMAGE, &life_client) && !bus->register_client(&life_client),
          "PLAT forced exit: register a client on a live owner");
    check(!call_plat_control(control, 0x06, VMH, 0, 0, frames) &&
          life_detaches == detached + 1 && !i2cif_owner_present(test_bus.bdf) &&
          !i2cif_image_busy() && bus->register_client(&life_client) == I2C_IF_NOT_READY,
          "PLAT forced exit: detaches owners and drops held client references");
}
#endif
