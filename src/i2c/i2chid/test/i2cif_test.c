/* Host test for the foreign I2C bus table and its lifecycle hooks. */
#include "tp.h"
#undef ACPI_H
#undef I2CBUS_H
#include "../../../core/i2cbus.h"
#ifdef I2CIF_TEST_AML
#define I2CIF_TARGET_AML
#endif
#include "../../../core/i2cif_private.h"

static void *plat_mmio(u32 phys, u32 len) { (void)phys; (void)len; return NULL; }
#define acpi_target_gpio firmware_target_gpio
#include "../../../core/acpi.c"
#include "../../../core/acpigpio.c"
#undef acpi_target_gpio

static u32 flags = 0x200;
static int waited, intree_hold;
static void (*on_irq_enable)(void);
static void (*on_delay)(void);
static void (*on_cached_device)(void);
static int extra_fallback_buses;

int i2c_intree_held(void) { return intree_hold; }
static u32 mock_irq_save(void) { u32 f = flags; flags = 0; return f; }
static void mock_irq_restore(u32 f)
{
    flags = f;
    if (f && on_irq_enable) {
        void (*callback)(void) = on_irq_enable;
        on_irq_enable = NULL;
        callback();
    }
}
static void mock_delay(u32 ms);
#define irq_save mock_irq_save
#define irq_restore mock_irq_restore
#define mdelay mock_delay
static int fail_pool, fail_identity_pool;
static unsigned pool_calls;
static u32 pool_bytes, identity_bytes, scratch_bytes;
static void *test_pool_alloc(u32 bytes)
{
    void *pool;
    CHECK(flags == 0x200, "I pool allocation runs outside the IRQ gate");
    pool_calls++;
    if (bytes == 12960) identity_bytes = bytes;
    else if (bytes == ACPI_IDENT_SCRATCH_BYTES) scratch_bytes = bytes;
    else pool_bytes = bytes;
    if (fail_pool || (bytes == 12960 && fail_identity_pool)) return NULL;
    pool = kmalloc(bytes);
    if (pool) memset(pool, 0xff, bytes);
    return pool;
}
#define kmalloc test_pool_alloc
#define I2CIF_TEST_HOOKS
#if PLAT_ACPI_IDENT_ENABLED
static int use_identity_indexes;
static u8 identity_indexes[8];
u8 i2c_cached_identity(int i) { return use_identity_indexes ? identity_indexes[i] : ACPI_IDENT_NONE; }
#endif
#include "../../../core/i2cif.c"
#undef kmalloc
#undef mdelay
#include "plat_i2c_bus.h"
#undef irq_save
#undef irq_restore

struct i2cbus { u32 id; int live, reserved; };
static struct i2cbus buses[] = { {I2C_OWN_NONE, 1, 0}, {0xA8, 1, 0}, {0xA9, 1, 0} };
static struct acpi_hidi2c scan[MAXACPI];
static int acpi_scanned, nscan, probes, finishing, finishes, interrupt_stop, busy_probe, owned_probe;
static int finish_hw, revocations;
static u32 revoked_owner;
static const struct i2c_bus_if *api;
static i2c_handle handle;
static u32 attaches[8], nattach, detaches, suspended, resumed, shutdowns;
static int start_during_attach, stop_during_attach, unregister_in_attach, detach_hw;
static const struct i2c_client client;

static void mock_delay(u32 ms)
{
    CHECK(flags == 0x200 && ms == 1, "drain waits with interrupts enabled");
    waited++;
    if (on_delay) {
        void (*callback)(void) = on_delay;
        on_delay = NULL;
        callback();
        return;
    }
    CHECK(api->xfer(handle, 0x15, NULL, 0, NULL, 0) == I2C_IF_NOT_READY,
          "closed admission during drain");
}

int i2c_bus_next(int *slot, u32 *owner, u32 *key)
{
    while (*slot < (int)ARRAY_SIZE(buses)) {
        struct i2cbus *b = &buses[(*slot)++];
        if (!b->live) continue;
        *owner = *key = b->id;
        return 1;
    }
    if (*slot < extra_fallback_buses) {
        *owner = 0xA8;
        *key = ++*slot;
        return 1;
    }
    return 0;
}

struct i2cbus *i2c_bus_live(u32 id, u32 key)
{
    int i;
    for (i = 0; i < (int)ARRAY_SIZE(buses); i++)
        if (id == key && buses[i].id == id && buses[i].live) return &buses[i];
    return NULL;
}

void i2c_bus_revoke(u32 owner)
{
    CHECK(!flags, "bus revocation runs with interrupts disabled");
    revoked_owner = owner;
    revocations++;
}

void i2c_resolve(const char *path, u32 *id)
{
    *id = I2C_OWN_UNKNOWN;
    if (*path == '\\') path++;
    if (!strcmp(path, "I2C0")) *id = 0xA8;
    if (!strcmp(path, "I2C1")) *id = 0xA9;
    if (!strcmp(path, "I2CF")) *id = I2C_OWN_NONE;
}

int i2c_bus_lookup(const char *path, u32 pci, u32 *owner, u32 *key)
{
    if (path && *path == '\\') path++;
    if (path) i2c_resolve(path, &pci);
    *owner = *key = pci;
    if (path && !strcmp(path, "I2CF2")) {
        *owner = I2C_OWN_NONE;
        *key = 0xF1201000UL;
        return buses[0].live;
    }
    return i2c_bus_live(pci, pci) != NULL;
}

int i2c_cached_fallback(u32 owner, u32 key, unsigned *ack)
{
    static const u8 usual[] = I2C_USUAL_ADDRESSES;
    unsigned i;
    *ack = 0;
    if (extra_fallback_buses && owner == 0xA8) {
        *ack = 0x1FF;
        return 1;
    }
    if (busy_probe || !i2c_bus_live(owner, key)) return 0;
    for (i = 0; i < ARRAY_SIZE(usual); i++)
        if (usual[i] == 0x15) *ack |= 1U << i;
    return 1;
}
static u32 alternate_rate;
u32 i2c_cached_speed(int i, unsigned j)
{
    return j == 1 && alternate_rate ? alternate_rate : scan[i].speed;
}
u32 i2c_cached_native_owner(int i)
{
    const struct acpi_hidi2c *d = &scan[i];
    u32 owner = I2C_OWN_UNKNOWN;
    unsigned j;
    if (!d->incomplete && d->nresource && d->resource[0].path[0]) {
        for (j = 1; j < d->nresource; j++)
            if (strncmp(d->resource[0].path, d->resource[j].path, sizeof(d->bus))) break;
        if (j == d->nresource) i2c_resolve(d->resource[0].path, &owner);
    }
    return owner;
}
int i2c_cached_devices(void) { return acpi_scanned ? nscan : -1; }
void i2c_cached_device(int i, struct acpi_hidi2c *out)
{
    *out = scan[i];
    if (on_cached_device) {
        void (*callback)(void) = on_cached_device;
        on_cached_device = NULL;
        callback();
    }
}
int i2c_cached_route(int i, unsigned j, u32 *owner, u32 *key)
{
    return i2c_bus_lookup(scan[i].resource[j].path, 0, owner, key);
}

int i2c_acpi_scanned(void) { return acpi_scanned; }

static void finish(u32 owner, int hw)
{
    struct owner *o = find_owner(owner);
    CHECK(!o || !o->inflight, "hardware retirement follows drain");
    CHECK(!finishing, "hardware retirement cannot run within the raw transfer");
    finish_hw = hw;
    finishes++;
}

int i2c_xfer(struct i2cbus *b, int addr, const u8 *w, int wn, u8 *r, int rn)
{
    struct owner *o = find_owner(b->id);
    (void)w; (void)wn; (void)r;
    if (b->reserved) return I2C_XFER_BUSY;
    CHECK(o && o->inflight, "raw transfer sees an admitted reference");
    if (rn == 1) {
        probes++;
        if (busy_probe) return I2C_XFER_BUSY;
        CHECK(!owned_probe || addr != 0x15, "inventory must not read an attached device");
    }
    if (interrupt_stop) {
        int can_wait = interrupt_stop == 2;
        interrupt_stop = 0;
        finishing = 1;
        flags = can_wait ? 0x200 : 0;
        CHECK(!i2cif_owner_stopping(b->id, can_wait, finish), "an admitted transfer defers its own stop");
        CHECK(o->state == CLOSED && o->inflight == 1, "interrupted transfer remains counted");
        flags = 0x200;
        finishing = 0;
    }
    return addr == 0x15 ? 0 : -1;
}

int i2c_address_attached(struct i2cbus *b, u8 addr)
{
    return owned_probe && b->id == 0xA9 && addr == 0x15;
}

int gpio_get(const char *path, u16 pin) { (void)path; return pin == 5; }
int gpio_set(const char *path, u16 pin, int val) { (void)path; (void)pin; return val; }

static void on_attach(u32 id)
{
    if (nattach < ARRAY_SIZE(attaches)) attaches[nattach++] = id;
    if (start_during_attach) {
        start_during_attach = 0;
        i2cif_owner_started(0xA9);
        i2cif_owner_started(0xA9);
        CHECK(nattach == 1, "arrival queues behind registration replay");
    }
    if (stop_during_attach) {
        stop_during_attach = 0;
        CHECK(!i2cif_owner_stopping(0xA9, 0, finish), "stop queues during replay");
        CHECK(detaches == 0, "stop cannot overtake replay");
    }
    if (unregister_in_attach) {
        int slot = client_index(&client);
        api->unregister_client(&client);
        CHECK(clients[slot].state == RETIRING && clients[slot].callbacks == 1 &&
              api->register_client(&client) == I2C_IF_NOT_READY,
              "self-unregister retains callback identity through return");
    }
}

static void on_detach(u32 id, int hw)
{
    detaches++;
    detach_hw = hw;
    if (hw && id == 0xA8) {
        CHECK(api->xfer(handle, 0x15, NULL, 0, NULL, 0) == 0, "detach admits transfer");
        CHECK(!api->open_bus(NULL, id), "STOPPING rejects new opens");
    }
}

static void on_suspend(u32 id)
{
    suspended++;
    CHECK(id == 0xA8 && api->xfer(handle, 0x15, NULL, 0, NULL, 0) ==
          (find_owner(id)->revoked ? I2C_IF_NOT_READY : 0),
          "suspend admits transfer only in the orderly callback window");
}

static void on_resume(u32 id)
{
    resumed++;
    CHECK(id == 0xA8 && api->xfer(handle, 0x15, NULL, 0, NULL, 0) == 0,
          "resume reopens before notifying the client");
}

static void on_shutdown(void) { shutdowns++; }

static const struct i2c_client client = { on_attach, on_detach, on_suspend, on_resume, on_shutdown };
static const struct i2c_client fixed_client = { NULL, NULL, NULL, NULL, NULL };

static void check_inventory(void)
{
    struct i2c_inventory_entry out[2];
    int i, total, complete;
    u32 tokens = next_token;
    api->inventory(NULL, 0, I2C_OWN_ALL, &total, &complete);
    CHECK(!complete && !total && !probes, "inventory is incomplete before the ACPI scan");
    cb->opts = OPT_NOI2C;
    api->inventory(NULL, 0, I2C_OWN_ALL, &total, &complete);
    CHECK(complete && !total && !probes, "NOI2C returns an empty inventory");
    cb->opts = 0;
    acpi_scanned = 1;
    nscan = 2;
    memset(scan, 0, sizeof(scan));
    for (i = 0; i < MAXACPI; i++) {
        scan[i].naddr = scan[i].nresource = 1;
        scan[i].addr[0] = scan[i].resource[0].addr = 0x2C;
        strcpy(scan[i].resource[0].path, "I2C0");
    }
    probes = 0;
    api->inventory(out, 1, 0xA8, &total, &complete);
    CHECK(complete && total == 2 && !out[0].probed && !probes,
          "truncated output stays complete and a described bus is never probed");
    api->inventory(out, 2, 0xA9, &total, &complete);
    CHECK(complete && total == 1 && !probes && out[0].probed &&
          out[0].owner == 0xA9 && out[0].device.addr[0] == 0x15 &&
          out[0].device.descreg == 0xFFFF, "complete empty PCI bus reports only ACKs");
    probes = 0;
    owned_probe = 1;
    for (i = 0; i < 32; i++) {
        api->inventory(out, 2, 0xA9, &total, &complete);
        CHECK(complete && !total,
              "inventory skips an attached address without disturbing its input");
    }
    CHECK(!probes && next_token == tokens && api->open_bus(NULL, 0xA9),
          "repeated inventory uses no handle slots and leaves open_bus available");
    owned_probe = 0;
    probes = 0;
    busy_probe = 1;
    api->inventory(out, 2, 0xA9, &total, &complete);
    CHECK(!complete && !total && !probes, "busy probe makes the scan incomplete");
    busy_probe = probes = 0;
    nscan = MAXACPI;
    api->inventory(out, 2, 0xA9, &total, &complete);
    CHECK(!complete && !total && !probes, "scan limit blocks probing");
    nscan = 1;
    scan[0].incomplete = 1;
    api->inventory(out, 2, I2C_OWN_ALL, &total, &complete);
    CHECK(!complete && total == 1 && out[0].owner == I2C_OWN_UNKNOWN &&
          !probes, "incomplete entries remain visible and block probing");
    scan[0].incomplete = scan[0].nresource = 0;
    api->inventory(NULL, 0, 0xA9, &total, &complete);
    CHECK(!complete && !probes, "missing resources block probing");
    scan[0].nresource = 2;
    strcpy(scan[0].resource[1].path, "I2C1");
    api->inventory(NULL, 0, 0xA9, &total, &complete);
    CHECK(!complete && !probes, "conflicting paths block probing");
    scan[0].nresource = 1;
    strcpy(scan[0].resource[0].path, "BAD");
    api->inventory(NULL, 0, 0xA9, &total, &complete);
    CHECK(!complete && !probes, "failed owner resolution blocks probing");
}

static void fill_queue_on_attach(u32 id)
{
    int i;
    if (id != 0xA8) return;
    for (i = 0; i < MAX_PENDING / 2; i++) {
        i2cif_owner_started(0xA9);
        i2cif_owner_suspended(0xA9, 0, NULL);
    }
    CHECK(!i2cif_owner_stopping(id, 1, finish) && i2cif_stop_pending(id),
          "a backed-up lifecycle queue still admits a stop for a live owner");
}

static const struct i2c_client queue_client = { fill_queue_on_attach, NULL, NULL, NULL, NULL };

static void check_deferred_teardown(void)
{
    int finished = finishes, revoked = revocations;
    u32 detached = detaches, parked = suspended;
    i2cif_owner_started(0xA8);
    handle = api->open_bus(NULL, 0xA8);
    CHECK(!api->addref(I2C_IF_IMAGE, &client) && !api->register_client(&client),
          "register callbacks on the owner before deferred teardown");
    CHECK(!i2cif_owner_suspend_later(0xA8, finish) &&
          revocations == revoked + 1 && revoked_owner == 0xA8 &&
          i2cif_stop_pending(0xA8) && suspended == parked && finishes == finished,
          "deferred suspend revokes immediately and leaves callbacks for the pump");
    i2cif_pump();
    CHECK(suspended == parked + 1 && finishes == finished + 1 &&
          !finish_hw && i2cif_owner_is_suspended(0xA8) && !i2cif_stop_pending(0xA8),
          "pump completes suspend in software");
    i2cif_owner_started(0xA8);
    CHECK(!i2cif_owner_stop_later(0xA8, finish) &&
          revocations == revoked + 2 && revoked_owner == 0xA8 &&
          i2cif_stop_pending(0xA8) && detaches == detached && finishes == finished + 1,
          "deferred stop revokes immediately and leaves callbacks for the pump");
    i2cif_pump();
    CHECK(detaches == detached + 1 && !detach_hw && finishes == finished + 2 &&
          !finish_hw && !i2cif_owner_present(0xA8) && !i2cif_stop_pending(0xA8),
          "pump completes stop in software");
    api->release(I2C_IF_IMAGE, &client);
}

static void check_exit_while_held(void)
{
    CHECK(!i2cif_image_busy(), "idle image before in-tree work");
    intree_hold = 1;
    CHECK(i2cif_image_busy() && !i2cif_reserve_exit() && !exiting,
          "in-tree work vetoes exit without closing admission");
    intree_hold = 0;
    CHECK(!i2cif_image_busy() && i2cif_reserve_exit(),
          "exit can proceed after the in-tree hold is released");
    i2cif_image_ready();
}

static void check_dispatch_while_held(void)
{
    int finished = finishes, revoked;
    i2cif_owner_started(0xA8);
    CHECK(!api->addref(I2C_IF_IMAGE, &client), "take a reference before registering");
    CHECK(!i2cif_owner_stop_later(0xA8, finish), "queue STOP before registration");
    intree_hold = 1;
    revoked = revocations;
    CHECK(api->register_client(&client) == I2C_IF_NOT_READY,
          "held STOP prevents registration from draining the queue");
    CHECK(revocations > revoked && revoked_owner == 0xA8,
          "blocked dispatcher revokes the queued STOP grant");
    CHECK(finishes == finished && i2cif_stop_pending(0xA8),
          "held STOP stays queued during registration");
    i2cif_pump();
    CHECK(finishes == finished && i2cif_stop_pending(0xA8),
          "held STOP stays queued during pump");
    /* Use another owner so the pump is tested even if registration drained STOP. */
    CHECK(!i2cif_owner_stop_later(0xA9, finish), "queue another STOP before pumping");
    finished = finishes;
    i2cif_pump();
    CHECK(finishes == finished && i2cif_stop_pending(0xA9),
          "pump cannot finish a queued STOP while in-tree work holds pointers");
    intree_hold = 0;
    i2cif_pump();
    CHECK(finishes == finished + 2 && !finish_hw && !i2cif_stop_pending(I2C_OWN_ALL),
          "both STOPs finish in software once the in-tree hold is released");
    api->release(I2C_IF_IMAGE, &client);
}

static void check_critical_exit_while_held(void)
{
    int finished = finishes, revoked = revocations;
    i2cif_owner_started(0xA8);
    intree_hold = 1;
    CHECK(!i2cif_shutdown(finish) && finishes == finished &&
          revocations == revoked + 1 && revoked_owner == I2C_OWN_ALL &&
          i2cif_owner_present(0xA8) && i2cif_stop_pending(0xA8),
          "critical exit under the hold queues SHUTDOWN and revokes the grant");
    intree_hold = 0;                /* Drain the simulated shutdown for the next test. */
    i2cif_pump();
    CHECK(finishes == finished + 1 && !finish_hw && !i2cif_owner_present(0xA8),
          "queued SHUTDOWN completes in software once the hold clears");
}

static void check_legacy_publication_during_teardown(void)
{
    int finished = finishes;
    i2cif_owner_started(0xA8);
    CHECK(!i2cif_owner_suspend_later(I2C_OWN_ALL, finish), "queue all-owner suspend");
    i2cif_legacy_started();
    i2cif_pump();
    CHECK(finishes == finished + 1 && i2cif_owner_is_suspended(0xA8) &&
          !i2cif_owner_present(0xA9), "legacy publication skips buses pending teardown");
    i2cif_force_exit();
}

static int lost_detaches;

static void detach_lost(u32 owner, int hw)
{
    if (owner != 0xA8) return;
    CHECK(!hw, "lost STOP detaches without hardware access");
    lost_detaches++;
}

static const struct i2c_client lost_client = { NULL, detach_lost, NULL, NULL, NULL };

static void finish_lost(u32 owner, int hw)
{
    struct i2cbus *bus = i2c_bus_live(owner, owner);
    CHECK(bus && !hw, "lost teardown finishes the live slot in software");
    if (bus) bus->live = 0;
    finish(owner, hw);
}

static void check_deferred_revocation_when_full(void)
{
    unsigned i;
    int revoked, finished = finishes;
    int detached = lost_detaches;

    i2cif_owner_started(0xA8);
    CHECK(!api->addref(I2C_IF_IMAGE, &lost_client) && !api->register_client(&lost_client),
          "register the client on the owner before overflowing the queue");
    handle = api->open_bus(NULL, 0xA8);
    locked = 1;
    for (i = 0; i < MAX_PENDING; i++) i2cif_owner_started(0x100 + i);
    locked = 0;
    revoked = revocations;
    CHECK(count == MAX_PENDING && !i2cif_owner_suspended(0xA8, 1, finish_lost) &&
          revocations == revoked + 1 && count == MAX_PENDING,
          "overflow fences and revokes even a synchronous suspend");
    revoked++;
    CHECK(count == MAX_PENDING && !i2cif_owner_suspend_later(0xA8, finish_lost) &&
          revocations == revoked + 1 && revoked_owner == 0xA8 && count == MAX_PENDING &&
          i2cif_stop_pending(0xA8),
          "deferred suspend revokes and stays pending when the normal queue is full");
    CHECK(!i2cif_owner_stop_later(0xA9, finish) &&
          revocations == revoked + 2 && revoked_owner == 0xA9 && count == MAX_PENDING,
          "deferred stop revokes an unpublished owner even when the reserve refuses it");
    locked = 1;
    CHECK(i2cif_owner_stopping(0xA9, 1, finish) && count == MAX_PENDING &&
          revocations == revoked + 3 && revoked_owner == 0xA9,
          "locked stop revokes an unpublished owner even on the reserve's early return");
    for (i = 0; i < QUEUE_SLOTS - MAX_PENDING; i++)
        i2cif_owner_stopping(0x100 + i, 0, NULL);
    locked = 0;
    revoked = revocations;
    CHECK(count == QUEUE_SLOTS && !i2cif_owner_stop_later(0x11F, finish) &&
          revocations == revoked + 1 && revoked_owner == 0x11F && count == QUEUE_SLOTS &&
          finishes == finished, "deferred stop revokes even when the stop reserve is full");
    locked = 1;
    CHECK(!i2cif_owner_stopping(0x11F, 1, finish) && count == QUEUE_SLOTS &&
          revocations == revoked + 2 && revoked_owner == 0x11F,
          "locked stop revokes even when the stop reserve is full");
    locked = 0;
    revoked = revocations;
    CHECK(!i2cif_owner_stop_later(0xA8, finish_lost) &&
          revocations == revoked + 1 && revoked_owner == 0xA8 &&
          i2cif_stop_pending(0xA8) && i2cif_stop_pending(0xA9) && i2cif_stop_pending(0x11F),
          "lost STOPs stay pending for published and unpublished owners");
    intree_hold = 1;
    i2cif_pump();
    CHECK(count == QUEUE_SLOTS && finishes == finished && lost_detaches == detached &&
          i2cif_stop_pending(0xA8) && i2c_bus_live(0xA8, 0xA8),
          "held pump leaves lost teardown pending and the slot allocated");
    intree_hold = 0;
    i2cif_pump();
    CHECK(!count && finishes == finished + 3 && lost_detaches == detached + 1 &&
          !i2cif_owner_present(0xA8) && !i2c_bus_live(0xA8, 0xA8) &&
          !i2cif_stop_pending(I2C_OWN_ALL), "pump finishes each lost teardown once and detaches in software");
    CHECK(api->xfer(handle, 0x15, NULL, 0, NULL, 0) == I2C_IF_NOT_READY,
          "software STOP invalidates the old handle");
    buses[1].live = 1;              /* Fresh grant after the in-tree restart. */
    i2cif_owner_started(0xA8);
    CHECK(i2cif_owner_present(0xA8) && api->open_bus(NULL, 0xA8),
          "START publishes the owner with a fresh grant after lost teardown");
    api->release(I2C_IF_IMAGE, &lost_client);
    i2cif_force_exit();
}

static int shutdown_hw;

static void finish_shutdown_test(u32 owner, int hw)
{
    CHECK(owner == I2C_OWN_ALL, "hardware shutdown retains all-owner scope");
    shutdown_hw = hw;
}

static void check_shutdown_with_lost_stop(void)
{
    u32 f = mock_irq_save();

    /* Seed a synchronous shutdown and a lost stop from a nested callback. */
    pending[head].kind = SHUTDOWN;
    pending[head].owner = I2C_OWN_ALL;
    pending[head].hw = 1;
    pending[head].finish = finish_shutdown_test;
    pending[head].closed = 0;
    i2c_bus_revoke(0xA8);
    remember_lost(STOP, 0xA8, NULL);
    CHECK(i2cif_stop_pending(I2C_OWN_ALL), "all-owner admission sees an individual lost stop");
    count = 1;
    mock_irq_restore(f);

    i2cif_pump();
    CHECK(shutdown_hw == 1, "one lost STOP preserves the all-owner SHUTDOWN hardware flag");
}

static void lose_owner_stop(void)
{
    u32 f = mock_irq_save();
    i2c_bus_revoke(0xA8);
    remember_lost(STOP, 0xA8, finish);
    mock_irq_restore(f);
}

static void finish_queued_stop(u32 owner, int hw)
{
    CHECK(owner == 0xA8 && lost_pending(owner) && !hw,
          "queued hardware STOP finishes in software while its lost STOP is pending");
    finish(owner, hw);
}

static void check_stop_revoked_at_dispatch(void)
{
    int finished = finishes;
    i2cif_owner_started(0xA8);
    /* Record a lost STOP after the hardware STOP is queued, before dispatch. */
    on_irq_enable = lose_owner_stop;
    CHECK(i2cif_owner_stopping(0xA8, 1, finish_queued_stop) && !on_irq_enable &&
          finishes == finished + 2 && !i2cif_stop_pending(0xA8),
          "dispatch completes the queued and lost STOPs");
}

static void check_lost_stop_blocks_exit(void)
{
    int finished = finishes;
    CHECK(!i2cif_image_busy(), "image is idle before a lost STOP");
    lose_owner_stop();
    CHECK(!count && nlost == 1 && i2cif_image_busy(),
          "a lost STOP alone keeps the image busy");
    CHECK(!i2cif_reserve_exit(), "a lost STOP alone prevents reserving image exit");
    i2cif_image_ready();
    i2cif_pump();
    CHECK(finishes == finished + 1 && !i2cif_image_busy(),
          "draining the lost STOP allows image exit");
}

static void check_start_revoked_at_dispatch(void)
{
    int finished = finishes;
    u32 order = start_order;
    nattach = 0;
    CHECK(!api->addref(I2C_IF_IMAGE, &client) && !api->register_client(&client),
          "register the client before queueing START");
    locked = 1;
    i2cif_owner_started(0xA8);
    /* Interrupt after dispatch checks the head and before START publishes. */
    on_irq_enable = lose_owner_stop;
    CHECK(dispatch(0) && !on_irq_enable && finishes == finished + 1,
          "the interrupt records a lost stop and dispatch completes it");
    CHECK(!nattach && start_order == order && !i2cif_owner_present(0xA8),
          "a START revoked after dispatch checks the head never attaches");
    api->release(I2C_IF_IMAGE, &client);
}

static const struct i2c_client second_client = { NULL, NULL, NULL, NULL, NULL };

static unsigned preparations;
static void record_preparation(void) { preparations++; }

static void check_targets(void)
{
    struct i2c_inventory_entry entry, native;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET old = 0, fresh = 0, rejected = 0;
    u32 cookies[5] = {0}, evidence = 0, stale, cookie;
    u16 total = 0;
    u8 complete = 0, fallback = 0;
    int i, n, c;
    i2c_handle h;
    i2cif_force_exit();
    acpi_scanned = nscan = 1;
    memset(scan, 0, sizeof(scan));
    scan[0].naddr = scan[0].nresource = 1;
    scan[0].addr[0] = scan[0].resource[0].addr = 0x2C;
    scan[0].speed = 400000;
    strcpy(scan[0].resource[0].path, "I2C0");
    i2cif_owner_started(0xA8);
    h = api->open_bus(NULL, 0xA8);
    CHECK(!api->addref(I2C_IF_IMAGE, &fixed_client) &&
          !api->register_client(&fixed_client), "target fixture pins a client");
    CHECK(!api->addref(I2C_IF_IMAGE, &second_client) &&
          !api->register_client(&second_client), "target fixture pins a second client");
    for (i = 0; i < 5; i++) {
        int result = i2cif_target_inventory(&fixed_client, &cookies[i], 0,
                           &entry, &evidence, &total, &complete, &fallback);
        CHECK(i == 4 ? result == PLAT_I2C_ERR && !cookies[i] && !total :
                       !result && cookies[i] && evidence && total == 1 && complete && !fallback,
              "four live snapshots exhaust the direct quota");
    }
    cookie = cookies[0];
    CHECK(i2cif_target_inventory(&second_client, &cookie, 0, &entry, &evidence,
          &total, &complete, &fallback) == PLAT_I2C_NOT_READY && !cookie,
          "foreign cookie is rejected and cleared");
    CHECK(i2cif_target_inventory(&fixed_client, &cookies[0], 1, &entry, &evidence,
          &total, &complete, &fallback) == PLAT_I2C_NO_TARGET && cookies[0] &&
          total == 1 && complete && !evidence, "live end retains fixed snapshot metadata");
    CHECK(!i2cif_target_inventory(&fixed_client, &cookies[0], 0, &entry, &evidence,
          &total, &complete, &fallback), "live evidence can be read again");
    api->inventory(&native, 1, 0xA8, &n, &c);
    CHECK(!memcmp(&entry, &native, sizeof(entry)), "native record remains byte identical");
    stale = evidence;
    test_prepare = record_preparation;
    CHECK(i2cif_target_open(&second_client, h, &entry, stale, 0x2C, 0, &rejected,
          &info) == PLAT_I2C_NOT_READY && !rejected && !preparations,
          "foreign evidence cannot prepare");
    CHECK(!i2cif_target_open(&fixed_client, h, &entry, evidence, 0x2C, 0, &old, &info)
          && old && preparations == 1 && !i2cif_can_stop(0xA8),
          "fresh evidence prepares and Open takes a generation-scoped veto");
    CHECK(api->xfer(h, 0x2C, NULL, 0, NULL, 0) == I2C_XFER_BUSY &&
          i2cif_probe(0xA8, 0xA8, 0x2C) == I2C_XFER_BUSY &&
          !api->xfer(h, 0x15, NULL, 0, NULL, 0), "only the reserved address is busy");
    CHECK(i2cif_owner_suspended(0xA8, 1, NULL), "suspend revokes the old target");
    i2cif_owner_started(0xA8);
    CHECK(api->open_bus(NULL, 0xA8) == h && i2cif_can_stop(0xA8),
          "resume preserves the native handle and drops the old veto");
    CHECK(i2cif_target_inventory(&fixed_client, &cookies[0], 1, &entry, &evidence,
          &total, &complete, &fallback) == PLAT_I2C_NOT_READY && !cookies[0] && !total,
          "equal-count resume invalidates an end view");
    CHECK(!i2cif_target_inventory(&fixed_client, &cookies[0], 0, &entry, &evidence,
          &total, &complete, &fallback), "resume exposes a fresh view");
    CHECK(i2cif_target_open(&fixed_client, h, &entry, stale, 0x2C, 0, &rejected,
          &info) == PLAT_I2C_NOT_READY && !rejected && preparations == 1,
          "byte-identical stale evidence cannot prepare");
    CHECK(!i2cif_target_open(&fixed_client, h, &entry, evidence, 0x2C, 0, &fresh,
          &info) && fresh && fresh != old && preparations == 2,
          "same client prepares a fresh target before Close of the drained target");
    test_prepare = NULL;
    i2cif_target_close(&fixed_client, old);
    CHECK(!i2cif_can_stop(0xA8), "old close leaves the new generation veto intact");
    api->release(I2C_IF_IMAGE, &fixed_client);
    api->release(I2C_IF_IMAGE, &second_client);
    if (i2cif_reserve_exit()) {
        CHECK(0, "released native pins leave the open target holding the image");
        i2cif_image_ready();
    }
    i2cif_target_close(&fixed_client, fresh);
    i2cif_pump();
    CHECK(i2cif_reserve_exit(), "last Close and sweep release image exit veto");
    i2cif_image_ready();
    i2cif_force_exit();
}

static struct target_slot *lookup_target(PLAT_I2C_TARGET token)
{
    unsigned i;
    for (i = 0; i < ARRAY_SIZE(targets); i++)
        if (token && targets[i].token == token) return &targets[i];
    return NULL;
}

static int read_target_view(const struct i2c_client *c, u32 *cookie,
                            struct i2c_inventory_entry *entry, u32 *evidence)
{
    u16 total;
    u8 complete, fallback;
    return i2cif_target_inventory(c, cookie, 0, entry, evidence, &total, &complete, &fallback);
}

static PLAT_I2C_TARGET open_fixture_target(const struct i2c_client *c, u32 owner)
{
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET token = 0;
    u32 cookie = 0, evidence;
    int result = read_target_view(c, &cookie, &entry, &evidence);
    if (!result) {
        result = i2cif_target_open(c, api->open_bus(NULL, owner), &entry, evidence,
                                   entry.device.addr[0], 0, &token, &info);
        i2cif_target_inventory(c, &cookie, 0, NULL, NULL, NULL, NULL, NULL);
    }
    CHECK(!result && token, "fixture opens a current target");
    return token;
}

static void seed_target_owner(u32 owner, const char *path)
{
    acpi_scanned = nscan = 1;
    memset(scan, 0, sizeof(scan));
    scan[0].naddr = scan[0].nresource = 1;
    scan[0].addr[0] = scan[0].resource[0].addr = 0x2C;
    scan[0].speed = 400000;
    strcpy(scan[0].resource[0].path, path);
    i2cif_owner_started(owner);
}

static struct target_slot *pending_target;
static PLAT_I2C_TARGET nested_token;
static int cleanups, callback_closes;
static const struct i2c_client nested_client;
static const struct i2c_client replay_client;

static void finalize_nested(void)
{
    cleanups++;
    CHECK(pending_target->state == FINALIZING && i2cif_image_busy() &&
          !i2cif_reserve_exit(), "Finalizing keeps the image pinned");
    test_finalize = NULL;
    i2cif_pump();
    CHECK(pending_target->state == FINALIZING && cleanups == 1,
          "nested pump skips the claimed cleanup");
}

static void close_from_suspend(u32 id)
{
    CHECK(id == 0xA8 && !flags, "teardown callback is nested with IF clear");
    i2cif_target_close(&nested_client, nested_token);
    CHECK(pending_target->state == CLOSING && pending_target->inflight,
          "nested callback Close leaves the admitted target pending");
    callback_closes++;
}

static void close_from_detach(u32 id, int hw)
{
    CHECK(hw, "orderly detach retains hardware authority within its callback");
    close_from_suspend(id);
}

static const struct i2c_client nested_client = {
    NULL, close_from_detach, close_from_suspend, NULL, NULL
};

static void check_masked_close(void)
{
    int slot;
    struct owner *o;
    seed_target_owner(0xA8, "I2C0");
    api->addref(I2C_IF_IMAGE, &fixed_client);
    api->register_client(&fixed_client);
    pending_target = lookup_target(open_fixture_target(&fixed_client, 0xA8));
    if (!pending_target) return;
    o = find_owner(0xA8);
    slot = client_index(&fixed_client);
    flags = 0;
    o->inflight++;
    pending_target->inflight++;
    clients[slot].admissions++;
    i2cif_target_close(&fixed_client, pending_target->token);
    api->unregister_client(&fixed_client);
    i2cif_pump();
    CHECK(pending_target->state == CLOSING && address_reserved(o, 0xA8, 0x2C) &&
          clients[slot].state == RETIRING && api->register_client(&fixed_client) ==
          I2C_IF_NOT_READY && !count && !nlost, "masked Close and unregister stay pending");
    pending_target->inflight--;
    clients[slot].admissions--;
    o->inflight--;
    i2cif_pump();
    flags = 0x200;
    CHECK(pending_target->state == TARGET_FREE && !address_reserved(o, 0xA8, 0x2C) &&
          !clients[slot].holds && !api->register_client(&fixed_client),
          "empty-queue sweep releases the address and registration");
    api->release(I2C_IF_IMAGE, &fixed_client);
    CHECK(i2cif_force_exit(), "masked Close fixture exits");
}

static void check_owner_reuse(void)
{
    struct owner *old_owner;
    PLAT_I2C_TARGET old, fresh;
    seed_target_owner(0xA8, "I2C0");
    api->addref(I2C_IF_IMAGE, &fixed_client);
    api->register_client(&fixed_client);
    old = open_fixture_target(&fixed_client, 0xA8);
    old_owner = find_owner(0xA8);
    i2cif_owner_stopping(0xA8, 0, NULL);
    seed_target_owner(0xA9, "I2C1");
    api->addref(I2C_IF_IMAGE, &second_client);
    api->register_client(&second_client);
    api->addref(0xA9, &second_client);
    fresh = open_fixture_target(&second_client, 0xA9);
    CHECK(find_owner(0xA9) == old_owner, "second owner reuses the retired slot");
    old_owner->inflight++;
    i2cif_target_close(&fixed_client, old);
    CHECK(old_owner->refs[client_index(&second_client)] == 1 && old_owner->inflight == 1 &&
          !i2cif_can_stop(0xA9), "old Close preserves reused owner accounting");
    old_owner->inflight--;
    i2cif_target_close(&second_client, fresh);
    api->release(I2C_IF_IMAGE, &second_client);
    api->release(I2C_IF_IMAGE, &fixed_client);
    CHECK(i2cif_force_exit(), "reused owner fixture exits");
}

static void check_nested_close(int suspend)
{
    struct owner *o;
    int slot;
    seed_target_owner(0xA8, "I2C0");
    api->addref(I2C_IF_IMAGE, &nested_client);
    api->register_client(&nested_client);
    nested_token = open_fixture_target(&nested_client, 0xA8);
    pending_target = lookup_target(nested_token);
    if (!pending_target) return;
    o = find_owner(0xA8);
    slot = client_index(&nested_client);
    o->inflight++;
    pending_target->inflight++;
    clients[slot].admissions++;
    cleanups = callback_closes = 0;
    flags = 0;
    if (suspend) i2cif_owner_suspended(0xA8, 1, finish);
    else i2cif_owner_stopping(0xA8, 1, finish);
    CHECK(callback_closes == 1 && i2cif_stop_pending(0xA8) && !cleanups &&
          pending_target->state == CLOSING, "teardown waits for nested Close to drain");
    api->release(I2C_IF_IMAGE, &nested_client);
    o->inflight--;
    pending_target->inflight--;
    clients[slot].admissions--;
    test_finalize = finalize_nested;
    flags = 0x200;
    i2cif_pump();
    CHECK(cleanups == 1 && pending_target->state == TARGET_FREE &&
          !i2cif_stop_pending(0xA8), "nested finalize runs once and teardown finishes");
    CHECK(i2cif_force_exit(), "nested Close fixture exits");
}

static void check_inventory_limits(void)
{
    struct i2c_inventory_entry entry, modified;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET token, first, second;
    u32 cookie = 0, retired, evidence, saved_sequence, generation;
    u16 total;
    u8 complete, fallback;
    unsigned i;
    i2c_handle h;
    seed_target_owner(0xA8, "I2C0");
    api->addref(I2C_IF_IMAGE, &fixed_client);
    api->register_client(&fixed_client);
    h = api->open_bus(NULL, 0xA8);
    CHECK(i2cif_target_inventory(&fixed_client, &cookie, 1, &entry, &evidence,
          &total, &complete, &fallback) == PLAT_I2C_ERR && !cookie && !total,
          "new snapshot must start at index zero");
    CHECK(i2cif_target_inventory(&fixed_client, &cookie, 0, NULL, &evidence,
          &total, &complete, &fallback) == PLAT_I2C_ERR && !cookie && !evidence,
          "enumeration requires every output");
    CHECK(!read_target_view(&fixed_client, &cookie, &entry, &evidence),
          "limit fixture acquires evidence");
    modified = entry;
    modified.device.resource[3].addr = 0x4B;
    token = 1;
    CHECK(i2cif_target_open(&fixed_client, h, &modified, evidence, 0x2C, 0, &token,
          &info) == PLAT_I2C_ERR && !token, "Open checks fixed alternative fields");
    for (i = 0; i < ARRAY_SIZE(targets); i++) {
        targets[i].state = REVOKED;
        targets[i].owner = I2C_OWN_UNKNOWN;
    }
    CHECK(i2cif_target_open(&fixed_client, h, &entry, evidence, 0x2C, 0, &token,
          &info) == PLAT_I2C_ERR && !token, "target pool exhaustion clears outputs");
    memset(targets, 0, sizeof(targets));
    saved_sequence = target_sequence;
    target_sequence = 0xFFFFFFFEUL;
    CHECK(!i2cif_target_open(&fixed_client, h, &entry, evidence, 0x2C, 0, &token,
          &info) && token == 0xFFFFFFFFUL, "Open uses the last nonzero target token");
    i2cif_target_close(&fixed_client, token);
    CHECK(i2cif_target_open(&fixed_client, h, &entry, evidence, 0x2C, 0, &token,
          &info) == PLAT_I2C_ERR && !token, "target sequence cannot wrap");
    target_sequence = saved_sequence;
    first = open_fixture_target(&fixed_client, 0xA8);
    CHECK(i2cif_target_open(&fixed_client, h, &entry, evidence, 0x2C, 0, &token,
          &info) == PLAT_I2C_NOT_READY && !token, "same-address Open collides");
    i2cif_target_close(&fixed_client, first);
    second = open_fixture_target(&fixed_client, 0xA8);
    i2cif_target_close(&fixed_client, first);
    CHECK(second != first && lookup_target(second), "stale token cannot close a reused slot");
    i2cif_target_close(&fixed_client, second);
    retired = cookie;
    CHECK(i2cif_target_inventory(&fixed_client, &retired, 0, NULL, NULL, NULL, NULL,
          &fallback) == PLAT_I2C_ERR, "a non-null fallback pointer is not the retirement form");
    retired = cookie;
    CHECK(!i2cif_target_inventory(&fixed_client, &cookie, 0, NULL, NULL, NULL, NULL, NULL) &&
          !cookie, "explicit retirement clears the direct snapshot");
    CHECK(i2cif_target_inventory(&fixed_client, &retired, 0, NULL, NULL, NULL, NULL,
          NULL) == PLAT_I2C_NOT_READY && !retired, "repeat retirement rejects stale cookie");
    cb->opts = OPT_NOI2C;
    i2cif_owner_started(0xA8);
    saved_sequence = evidence_sequence;
    evidence_sequence = 0xFFFFFFFEUL;
    CHECK(i2cif_target_inventory(&fixed_client, &cookie, 0, &entry, &evidence,
          &total, &complete, &fallback) == PLAT_I2C_NO_TARGET && cookie == 0xFFFFFFFFUL &&
          !total && complete && !fallback && !evidence, "empty view issues the last cookie");
    CHECK(i2cif_target_inventory(&fixed_client, &cookie, 0xFFFF, &entry, &evidence,
          &total, &complete, &fallback) == PLAT_I2C_NO_TARGET && cookie && !total,
          "past-end empty view keeps its cookie");
    retired = 0;
    CHECK(i2cif_target_inventory(&fixed_client, &retired, 0, &entry, &evidence,
          &total, &complete, &fallback) == PLAT_I2C_ERR && !retired && !complete,
          "cookie sequence cannot wrap");
    evidence_sequence = saved_sequence;
    cb->opts = 0;
    generation = generation_sequence;
    generation_sequence = 0xFFFFFFFFUL;
    i2cif_owner_suspended(0xA8, 1, NULL);
    i2cif_owner_started(0xA8);
    CHECK(!find_owner(0xA8)->generation && api->open_bus(NULL, 0xA8) == h &&
          !api->xfer(h, 0x15, NULL, 0, NULL, 0) &&
          i2cif_target_inventory(&fixed_client, &cookie, 0, &entry, &evidence,
          &total, &complete, &fallback) == PLAT_I2C_NOT_READY && !cookie,
          "generation exhaustion fences suffix grants and preserves the native handle");
    generation_sequence = generation;
    api->release(I2C_IF_IMAGE, &fixed_client);
    CHECK(i2cif_force_exit(), "limit fixture exits");
}

static void check_cross_client_restart(void)
{
    PLAT_I2C_TARGET old, fresh;
    seed_target_owner(0xA8, "I2C0");
    api->addref(I2C_IF_IMAGE, &fixed_client);
    api->register_client(&fixed_client);
    old = open_fixture_target(&fixed_client, 0xA8);
    i2cif_owner_stopping(0xA8, 0, NULL);
    i2cif_owner_started(0xA8);
    api->addref(I2C_IF_IMAGE, &second_client);
    api->register_client(&second_client);
    fresh = open_fixture_target(&second_client, 0xA8);
    CHECK(fresh && fresh != old, "second client reopens before Close of the drained old target");
    i2cif_target_close(&second_client, old);
    CHECK(lookup_target(old), "foreign Close leaves old target identity live for cleanup");
    i2cif_target_close(&fixed_client, old);
    i2cif_target_close(&second_client, fresh);
    api->release(I2C_IF_IMAGE, &second_client);
    api->release(I2C_IF_IMAGE, &fixed_client);
    CHECK(i2cif_force_exit(), "cross-client restart fixture exits");
}

static void check_alternate_routes(void)
{
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET target = 0;
    u32 cookie = 0, evidence = 0;
    u16 total;
    u8 complete, fallback;
    i2c_handle a, b;
    seed_target_owner(0xA8, "I2C0");
    scan[0].naddr = scan[0].nresource = 2;
    scan[0].addr[1] = scan[0].resource[1].addr = 0x2D;
    strcpy(scan[0].resource[1].path, "I2C1");
    alternate_rate = 100000;
    i2cif_owner_started(0xA9);
    a = api->open_bus(NULL, 0xA8);
    b = api->open_bus(NULL, 0xA9);
    api->addref(I2C_IF_IMAGE, &fixed_client);
    api->register_client(&fixed_client);
    CHECK(!i2cif_target_inventory(&fixed_client, &cookie, 0, &entry, &evidence,
          &total, &complete, &fallback) && total == 2 && complete && !fallback,
          "alternate paths give two distinct bus groups");
    CHECK(i2cif_target_open(&fixed_client, a, &entry, evidence, 0x2D, 0, &target,
          &info) == PLAT_I2C_ERR && !target, "first bus group excludes the alternate address");
    CHECK(i2cif_target_open(&fixed_client, b, &entry, evidence, 0x2D, 0, &target,
          &info) == PLAT_I2C_NOT_READY && !target, "first evidence excludes the alternate bus");
    CHECK(!i2cif_target_inventory(&fixed_client, &cookie, 1, &entry, &evidence,
          &total, &complete, &fallback) &&
          i2cif_target_open(&fixed_client, b, &entry, evidence, 0x2D, 1, &target,
          &info) == PLAT_I2C_ERR && !target &&
          !i2cif_target_open(&fixed_client, b, &entry, evidence, 0x2D, 0, &target,
          &info) && target, "alternate Open uses its provider bus and rate limit");
    alternate_rate = 0;
    i2cif_target_close(&fixed_client, target);
    scan[1] = scan[0];
    scan[1].descreg = 0x77;
    scan[1].nresource = 1;
    nscan = 2;
    i2cif_owner_started(0xA8);
    CHECK(i2cif_target_inventory(&fixed_client, &cookie, 1, &entry, &evidence,
          &total, &complete, &fallback) == PLAT_I2C_NOT_READY && !cookie,
          "discovery change on a duplicate START retires the prior view");
    CHECK(!i2cif_target_inventory(&fixed_client, &cookie, 0, &entry, &evidence,
          &total, &complete, &fallback) && total == 1 && !complete && !fallback,
          "conflicting route removes only the affected endpoint");
    api->release(I2C_IF_IMAGE, &fixed_client);
    CHECK(i2cif_force_exit(), "alternate route fixture exits");
}

static void check_cached_bound_address(void)
{
    struct i2c_inventory_entry out[16];
    PLAT_I2C_TARGET token;
    int i, total, complete, wire = probes;
    acpi_scanned = 1;
    nscan = 0;
    i2cif_owner_started(0xA9);
    api->addref(I2C_IF_IMAGE, &fixed_client);
    api->register_client(&fixed_client);
    token = open_fixture_target(&fixed_client, 0xA9);
    for (i = 0; i < 4; i++) {
        api->inventory(out, ARRAY_SIZE(out), 0xA9, &total, &complete);
        CHECK(!total && complete && probes == wire,
              "larger native inventories skip the reserved fallback address");
    }
    i2cif_owner_suspended(0xA9, 1, NULL);
    i2cif_owner_started(0xA9);
    owned_probe = 1;
    api->addref(I2C_IF_IMAGE, &second_client);
    api->register_client(&second_client);
    api->inventory(out, ARRAY_SIZE(out), 0xA9, &total, &complete);
    CHECK(!total && complete && probes == wire,
          "late registration after reattach never probes the in-tree fallback address");
    owned_probe = 0;
    i2cif_target_close(&fixed_client, token);
    api->release(I2C_IF_IMAGE, &second_client);
    api->release(I2C_IF_IMAGE, &fixed_client);
    CHECK(i2cif_force_exit(), "bound fallback fixture exits");
}

static int prepare_stopped;

static void stop_in_prepare(void)
{
    int before = finishes;
    u32 saved = flags;
    flags = 0;
    i2cif_owner_stop_later(0xA8, finish);
    i2cif_pump();
    CHECK(finishes == before && i2cif_stop_pending(0xA8),
          "nested STOP cannot finish during preparation");
    flags = saved;
    prepare_stopped++;
}

static void check_lost_prepare(void)
{
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET token = 0;
    u32 cookie = 0, evidence;
    int before = finishes;
    seed_target_owner(0xA8, "I2C0");
    api->addref(I2C_IF_IMAGE, &fixed_client);
    api->register_client(&fixed_client);
    CHECK(!read_target_view(&fixed_client, &cookie, &entry, &evidence),
          "preparation fixture acquires evidence");
    test_prepare = stop_in_prepare;
    CHECK(i2cif_target_open(&fixed_client, api->open_bus(NULL, 0xA8), &entry, evidence,
          0x2C, 0, &token, &info) == PLAT_I2C_NOT_READY && !token && !info.Address &&
          prepare_stopped == 1 && finishes == before &&
          !clients[client_index(&fixed_client)].holds,
          "lost preparation unwinds and clears every published output");
    test_prepare = NULL;
    i2cif_pump();
    CHECK(finishes == before + 1 && !finish_hw, "host software finish follows Open unwind");
    api->release(I2C_IF_IMAGE, &fixed_client);
    CHECK(i2cif_force_exit(), "preparation fixture exits");
}

static PLAT_I2C_TARGET replay_target;
static u32 replay_evidence, replay_generation;
static int replays;

static void open_in_replay(u32 owner)
{
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET unused = 0;
    u32 cookie = 0, evidence;
    u32 generation = find_owner(owner)->generation;
    CHECK(!read_target_view(&replay_client, &cookie, &entry, &evidence) &&
          generation > replay_generation, "replay sees the published generation and view");
    if (replay_evidence) {
        CHECK(i2cif_target_open(&replay_client, api->open_bus(NULL, owner), &entry, replay_evidence,
              0x2C, 0, &unused, &info) == PLAT_I2C_NOT_READY && !unused,
              "replay rejects prior evidence");
        i2cif_target_close(&replay_client, replay_target);
    }
    CHECK(!i2cif_target_open(&replay_client, api->open_bus(NULL, owner), &entry, evidence,
          0x2C, 0, &replay_target, &info) && replay_target, "Open succeeds inline in replay");
    replay_evidence = evidence;
    replay_generation = generation;
    replays++;
}

static const struct i2c_client replay_client = {
    open_in_replay, NULL, NULL, open_in_replay, NULL
};

static void check_replay_open(void)
{
    seed_target_owner(0xA8, "I2C0");
    api->addref(I2C_IF_IMAGE, &replay_client);
    api->register_client(&replay_client);
    CHECK(replays == 1, "attach replay opens once");
    i2cif_owner_suspended(0xA8, 1, NULL);
    i2cif_owner_started(0xA8);
    CHECK(replays == 2, "resume replay opens the new generation once");
    i2cif_target_close(&replay_client, replay_target);
    api->release(I2C_IF_IMAGE, &replay_client);
    CHECK(i2cif_force_exit(), "replay fixture exits");
}

#include "i2c_result.h"

int i2c_dw_claim(struct i2cbus *bus)
{
    CHECK(!flags, "H controller claim is made with IRQs masked");
    if (bus->reserved) return 0;
    bus->reserved = 1;
    return 1;
}

void i2c_dw_release(struct i2cbus *bus)
{
    CHECK(!flags && bus->reserved, "H controller release is made with IRQs masked");
    bus->reserved = 0;
}

static int dw_calls, dw_native, dw_loss;
static void (*on_target_transfer)(void);
static PLAT_I2C_TARGET poll_peer;
static I2C_ISSUE_STATE dw_issue;
static u8 dw_address;
static u16 dw_written, dw_read;
static int dw_reserved;
static PLAT_I2C_TARGET transfer_token;

static void lose_target_transfer(void)
{
    int before = finishes;
    flags = 0;
    i2cif_owner_stop_later(0xA8, finish);
    i2cif_pump();
    CHECK(finishes == before && i2cif_stop_pending(0xA8),
          "F owner finish waits for admitted transfer");
    flags = 0x200;
}

void i2c_dw_target_xfer(struct i2cbus *bus, u8 address, u8 speed,
                        const u8 *w, u16 wn, u8 *r, u16 rn,
                        const struct i2c_dw_grant *grant, struct i2c_dw_outcome *out)
{
    struct target_slot *t = lookup_target(transfer_token);
    (void)w;
    dw_address = address;
    dw_written = wn;
    dw_read = rn;
    dw_reserved = bus->reserved;
    if (poll_peer && address != t->address) {
        memset(out, 0, sizeof(*out));
        out->issue = bus->reserved ? I2C_ISSUE_NONE : I2C_ISSUE_ISSUED;
        out->native = bus->reserved ? I2C_XFER_BUSY : 0;
        if (!bus->reserved) dw_calls++;
        return;
    }
    CHECK(flags && t && t->inflight == 1 && clients[t->client].admissions == 1 &&
          find_owner(bus->id)->inflight == 1 && address == t->address &&
          speed == t->info.Speed, "F provider enters backend unlocked with all admissions");
    {
        u32 f = mock_irq_save();
        CHECK(grant->live(grant->ctx), "F backend receives the admitted target grant");
        mock_irq_restore(f);
    }
    dw_calls++;
    memset(out, 0, sizeof(*out));
    out->native = dw_native;
    out->issue = dw_issue;
    if (rn && dw_issue == I2C_ISSUE_ISSUED) {
        *r = 0xA5;
        out->used = 1;
    }
    if (dw_loss == 1) {
        lose_target_transfer();
        out->revoked = dw_issue == I2C_ISSUE_NONE ? I2C_REVOKE_BEFORE_COMMAND :
                       dw_issue == I2C_ISSUE_ISSUED ? I2C_REVOKE_AFTER_ISSUE :
                       I2C_REVOKE_UNKNOWN_PROGRESS;
    }
    if (dw_loss == 2) lose_target_transfer();
    if (on_target_transfer) on_target_transfer();
}

static const struct i2c_client callback_client;
static int callback_result, callback_hw, callback_calls;

static void transfer_in_callback(u32 owner, int hw)
{
    u8 byte = 0x42;
    CHECK(owner == 0xA8, "F callback owner matches its target");
    callback_calls++;
    callback_hw = hw;
    callback_result = i2cif_target_xfer(&callback_client, transfer_token,
                                       &byte, 1, NULL, 0, NULL, NULL);
}

static void transfer_in_suspend(u32 owner)
{
    transfer_in_callback(owner, 1);
}

static const struct i2c_client callback_client = {
    NULL, transfer_in_callback, transfer_in_suspend, NULL, NULL
};

static void check_callback_transfer(int suspend, int forced)
{
    u8 byte = 0x42;
    int calls = dw_calls;
    seed_target_owner(0xA8, "I2C0");
    CHECK(!api->addref(I2C_IF_IMAGE, &callback_client) &&
          !api->register_client(&callback_client), "F registers transfer callback client");
    transfer_token = open_fixture_target(&callback_client, 0xA8);
    dw_native = dw_loss = callback_calls = 0;
    dw_issue = I2C_ISSUE_ISSUED;
    if (forced) {
        i2cif_owner_stop_later(0xA8, finish);
        CHECK(i2cif_target_xfer(&callback_client, transfer_token, &byte, 1, NULL, 0,
                               NULL, NULL) == PLAT_I2C_NOT_READY && dw_calls == calls,
              "F forced loss refuses transfer before detach runs");
        i2cif_pump();
    } else if (suspend) {
        i2cif_owner_suspended(0xA8, 1, finish);
    } else {
        i2cif_owner_stopping(0xA8, 1, finish);
    }
    CHECK(callback_calls == 1 && callback_hw == !forced &&
          callback_result == (forced ? PLAT_I2C_NOT_READY : PLAT_I2C_OK) &&
          dw_calls == calls + !forced, "F transfer in %s callback (forced %d)",
          suspend ? "suspend" : "detach", forced);
    calls = dw_calls;
    CHECK(i2cif_target_xfer(&callback_client, transfer_token, &byte, 1, NULL, 0,
                           NULL, NULL) == PLAT_I2C_NOT_READY && dw_calls == calls,
          "F target transfer is refused after callbacks finish");
    i2cif_target_close(&callback_client, transfer_token);
    CHECK(i2cif_force_exit(), "F callback fixture exits");
}

static void check_target_transfer(void)
{
    static const struct {
        int native;
        I2C_ISSUE_STATE issue;
        int loss, result;
        u8 no_bytes;
        const char *name;
    } cases[] = {
        {-2, I2C_ISSUE_NONE, 0, PLAT_I2C_NOT_READY, 1, "native not ready"},
        {-3, I2C_ISSUE_NONE, 0, PLAT_I2C_NOT_READY, 1, "native busy"},
        {-2, I2C_ISSUE_ISSUED, 0, PLAT_I2C_ERR, 0, "inconsistent not ready"},
        {-3, I2C_ISSUE_UNKNOWN, 0, PLAT_I2C_ERR, 0, "inconsistent busy"},
        {-1, I2C_ISSUE_ISSUED, 0, PLAT_I2C_ERR, 0, "ordinary failure"},
        {-1, I2C_ISSUE_NONE, 1, PLAT_I2C_NOT_READY, 1, "loss before command"},
        {-1, I2C_ISSUE_ISSUED, 1, PLAT_I2C_NOT_READY, 0, "loss after command"},
        {-1, I2C_ISSUE_UNKNOWN, 1, PLAT_I2C_NOT_READY, 0, "unknown loss"},
        {0, I2C_ISSUE_ISSUED, 2, PLAT_I2C_NOT_READY, 0, "loss at completion"}
    };
    unsigned i, form, mask;
    PLAT_I2C_TARGET token;
    u8 byte = 0, no_bytes;
    u16 used;
    int result;
    acpi_scanned = 1;
    nscan = 0;
    i2cif_owner_started(0xA8);
    CHECK(!api->addref(I2C_IF_IMAGE, &fixed_client) && !api->register_client(&fixed_client),
          "F fixture registers");
    token = open_fixture_target(&fixed_client, 0xA8);
    transfer_token = token;
    CHECK(api->xfer(api->open_bus(NULL, 0xA8), 0x15, NULL, 0, &byte, 1) == I2C_XFER_BUSY &&
          i2cif_probe(0xA8, 0xA8, 0x15) == I2C_XFER_BUSY,
          "F ACK-positive fallback target reserves its address from native callers");
    dw_issue = I2C_ISSUE_ISSUED;
    for (form = 1; form <= 3; form++) {
        for (mask = 0; mask < 4; mask++) {
            used = no_bytes = 99;
            result = i2cif_target_xfer(&fixed_client, token, form & 1 ? &byte : NULL, form & 1,
                                       form & 2 ? &byte : NULL, form & 2,
                                       mask & 1 ? &used : NULL, mask & 2 ? &no_bytes : NULL);
            CHECK(!result && (!(mask & 1) || used == ((form & 2) != 0)) &&
                  (!(mask & 2) || !no_bytes), "F optional outputs form %u mask %u", form, mask);
        }
    }
    for (form = 0; form < 3; form++) {
        used = no_bytes = 99;
        result = i2cif_target_xfer(&fixed_client, token, NULL, form == 1, NULL, form == 2,
                                   &used, &no_bytes);
        CHECK(result == PLAT_I2C_ERR && !used && !no_bytes, "F malformed spans %u", form);
    }
    used = no_bytes = 99;
    CHECK(i2cif_target_xfer(&second_client, token, NULL, 1, NULL, 0, &used, &no_bytes) ==
          PLAT_I2C_NOT_READY && !used && !no_bytes, "F stale scope clears outputs before span check");
    for (i = 0; i < ARRAY_SIZE(cases); i++) {
        int calls = dw_calls;
        dw_native = cases[i].native;
        dw_issue = cases[i].issue;
        dw_loss = cases[i].loss;
        used = no_bytes = 99;
        result = i2cif_target_xfer(&fixed_client, token, NULL, 0, &byte, 1, &used, &no_bytes);
        CHECK(result == cases[i].result && !used && no_bytes == cases[i].no_bytes,
              "F outcome %s", cases[i].name);
        if (cases[i].loss) {
            i2cif_target_close(&fixed_client, token);
            i2cif_pump();
            i2cif_owner_started(0xA8);
            token = open_fixture_target(&fixed_client, 0xA8);
            CHECK(dw_calls == calls + 1, "F reacquiring target does not replay discarded output");
            transfer_token = token;
        }
    }
    i2cif_target_close(&fixed_client, token);
    i2cif_force_exit();
}

static void stop_admitted_target_owner(void)
{
    int before = waited, finished = finishes;
    u32 timed_out = i2cif_drain_timeouts();
    i2cif_owner_stopping(0xA8, 1, finish);
    CHECK(waited == before + 1065 && i2cif_drain_timeouts() == timed_out + 1 &&
          finishes == finished && i2cif_stop_pending(0xA8),
          "F orderly owner stop drains the admitted target up to 1065 ms");
}

static void unregister_admitted_target_client(void)
{
    int before = waited;
    api->unregister_client(&fixed_client);
    CHECK(waited == before + 1065,
          "F task unregister drains the admitted target up to 1065 ms");
}

static void check_target_drain(void)
{
    u8 byte = 0x42;
    int i;
    for (i = 0; i < 2; i++) {
        seed_target_owner(0xA8, "I2C0");
        CHECK(!api->addref(I2C_IF_IMAGE, &fixed_client) && !api->register_client(&fixed_client),
              "F registers target drain client");
        transfer_token = open_fixture_target(&fixed_client, 0xA8);
        dw_native = dw_loss = 0;
        dw_issue = I2C_ISSUE_ISSUED;
        on_target_transfer = i ? unregister_admitted_target_client : stop_admitted_target_owner;
        CHECK(i2cif_target_xfer(&fixed_client, transfer_token, &byte, 1, NULL, 0,
                               NULL, NULL) == PLAT_I2C_NOT_READY,
              "F target transfer loses its grant during the drain");
        on_target_transfer = NULL;
        i2cif_target_close(&fixed_client, transfer_token);
        api->release(I2C_IF_IMAGE, &fixed_client);
        i2cif_pump();
        CHECK(i2cif_force_exit(), "F target drain fixture exits");
    }
}

static u32 preparing_cookie;

static void retire_during_prepare(void)
{
    CHECK(!i2cif_target_inventory(&fixed_client, &preparing_cookie, 0,
                                  NULL, NULL, NULL, NULL, NULL) && !preparing_cookie,
          "explicit retirement during preparation clears the cookie");
}

#ifndef I2C_TARGET_GPIO_G
/* Keep the fixture runnable at the pre-G head. */
static int i2cif_target_gpio(const struct i2c_client *client, PLAT_I2C_TARGET token,
                             u8 op, u8 *value)
{
    (void)client; (void)token; (void)op; (void)value;
    return PLAT_I2C_UNSUPPORTED;
}
#else
static int gpio_mode = -1, gpio_level, gpio_accesses, gpio_drops;
static int gpio_access_entries;
static u32 gpio_access_pin;
static void (*gpio_loss)(void);
static int gpio_resolutions, gpio_live_prepares;
static int gpio_pin_drops[2];
static void (*gpio_before_prepare)(void);

void acpi_target_gpio(const struct acpi_hidi2c *dev, unsigned route,
                      struct gpio_pin_resource pins[2])
{
    (void)dev; (void)route;
    gpio_resolutions++;
    if (gpio_mode < 0) return;
    strcpy(pins[0].path, "GPIO");
    pins[0].polarity = (u8)(gpio_mode & 3);
    if (!(gpio_mode & 4)) {
        strcpy(pins[1].path, "GPIO");
        pins[1].pin = (gpio_mode & 64) ? 0 : 1;
        pins[1].output = 1;
        pins[1].polarity = (u8)(gpio_mode & 1);
    }
}

int gpio_grant_prepare(struct gpio_grant *grant, const struct gpio_pin_resource *pin,
                       u32 generation, gpio_grant_live live, void *ctx)
{
    u32 f;
    if (gpio_before_prepare) {
        void (*event)(void) = gpio_before_prepare;
        gpio_before_prepare = NULL;
        event();
    }
    if (gpio_loss && (gpio_mode & 32)) gpio_loss();
    f = mock_irq_save();
    if (!live(ctx)) { mock_irq_restore(f); return PLAT_I2C_NOT_READY; }
    gpio_live_prepares++;
    mock_irq_restore(f);
    if (pin->polarity > 1) return PLAT_I2C_UNSUPPORTED;
    if (!pin->path[0] || (gpio_mode & 8)) return PLAT_I2C_NO_TARGET;
    if (gpio_mode & 16) return PLAT_I2C_DENIED;
    grant->generation = generation;
    grant->map = 1;
    grant->offset = pin->pin;
    grant->flags = (u8)(pin->polarity | (pin->output << 1));
    return PLAT_I2C_OK;
}

int gpio_grant_access(const struct gpio_grant *grant, u32 generation, u8 op,
                      u8 *value, gpio_grant_live live, void *ctx)
{
    u32 f = mock_irq_save();
    gpio_access_entries++;
    if (!live(ctx) || grant->generation != generation || !grant->map) {
        mock_irq_restore(f);
        return PLAT_I2C_NOT_READY;
    }
    gpio_accesses++;
    gpio_access_pin = grant->offset;
    if (op == PLAT_I2C_GPIO_INTERRUPT) *value = (u8)(gpio_level ^ (grant->flags & 1));
    else if (op == PLAT_I2C_GPIO_HAS_RESET) *value = 1;
    else gpio_level = (op == PLAT_I2C_GPIO_RESET_ASSERT) ^ (grant->flags & 1);
    if (gpio_loss) gpio_loss();
    mock_irq_restore(f);
    return PLAT_I2C_OK;
}

void gpio_grant_drop(struct gpio_grant *grant)
{
    if (grant->map) {
        gpio_drops++;
        if (grant->offset < ARRAY_SIZE(gpio_pin_drops))
            gpio_pin_drops[grant->offset]++;
    }
    memset(grant, 0, sizeof(*grant));
}

static int gpio_finish_count, gpio_expected_drops;
static void gpio_finish(u32 owner, int hw)
{
    CHECK(gpio_drops == gpio_expected_drops, "G both grants retire before owner finish");
    gpio_finish_count++;
    finish(owner, hw);
}

static void gpio_stop(void)
{
    struct target_slot *t;
    unsigned i;
    for (i = 0; i < ARRAY_SIZE(targets); i++)
        if (targets[i].inflight) break;
    CHECK(i < ARRAY_SIZE(targets), "G stop occurs inside admission");
    if (i == ARRAY_SIZE(targets)) return;
    t = &targets[i];
    CHECK(t->inflight == 1 && clients[t->client].admissions == 1 &&
          find_owner(t->owner)->inflight == 1, "G uses all three admissions");
    i2cif_owner_stop_later(0xA8, gpio_mode & 32 ? finish : gpio_finish);
    if (!(gpio_mode & 32)) {
        i2cif_pump();
        CHECK(!gpio_finish_count && t->pins[0].map && t->pins[1].map,
              "G grants survive a nested pump during flight");
    }
}


static const struct i2c_client gpio_window_client;
static PLAT_I2C_TARGET gpio_window_token;
static int gpio_window_calls, gpio_window_forced, gpio_window_revoke;

static void check_window_ops(int expected, const char *phase)
{
    unsigned op;
    for (op = PLAT_I2C_GPIO_INTERRUPT; op <= PLAT_I2C_GPIO_RESET_RELEASE; op++) {
        int before = gpio_accesses;
        u8 value = 9;
        int rc = i2cif_target_gpio(&gpio_window_client, gpio_window_token, (u8)op,
                                   op == PLAT_I2C_GPIO_INTERRUPT ? &value : NULL);
        CHECK(rc == expected && gpio_accesses == before + (expected == PLAT_I2C_OK),
              "G %s GPIO op %u status %d and backend count", phase, op, rc);
        if (op == PLAT_I2C_GPIO_INTERRUPT && expected != PLAT_I2C_OK)
            CHECK(!value, "G %s clears the unavailable IRQ sample", phase);
    }
}

static void revoke_window_target(void)
{
    struct target_slot *t = lookup_target(gpio_window_token);
    CHECK(t && t->inflight && find_owner(0xA8)->state == STOPPING &&
          !find_owner(0xA8)->revoked, "G target-only loss inside the orderly access");
    if (t) revoke_target(t);
}

static void gpio_window_suspend(u32 owner)
{
    u8 value = 9;
    int before;
    CHECK(owner == 0xA8, "G GPIO callback belongs to the target owner");
    gpio_window_calls++;
    if (gpio_window_forced) {
        check_window_ops(PLAT_I2C_NOT_READY, "forced callback");
        return;
    }
    check_window_ops(PLAT_I2C_OK, "orderly callback");
    if (!gpio_window_revoke) return;
    before = gpio_accesses;
    gpio_loss = revoke_window_target;
    CHECK(i2cif_target_gpio(&gpio_window_client, gpio_window_token,
                           PLAT_I2C_GPIO_INTERRUPT, &value) == PLAT_I2C_NOT_READY &&
          !value && gpio_accesses == before + 1,
          "G loss during orderly GPIO discards the admitted sample");
    gpio_loss = NULL;
    if (gpio_accesses != before) {
        struct target_slot *t = lookup_target(gpio_window_token);
        CHECK(t && t->state == REVOKED, "G revoked target remains tracked until Close");
    }
    check_window_ops(PLAT_I2C_NOT_READY, "revoked callback");
}

static void gpio_window_detach(u32 owner, int hw)
{
    CHECK(hw == !gpio_window_forced, "G detach reports callback authority");
    gpio_window_suspend(owner);
}

static const struct i2c_client gpio_window_client = {
    NULL, gpio_window_detach, gpio_window_suspend, NULL, NULL
};

static void check_gpio_windows(void)
{
    int mode;
    for (mode = 0; mode < 6; mode++) {
        gpio_mode = 0;
        gpio_window_calls = gpio_finish_count = 0;
        gpio_window_forced = mode == 2 || mode == 3;
        gpio_window_revoke = mode >= 4;
        seed_target_owner(0xA8, "I2C0");
        CHECK(!api->addref(I2C_IF_IMAGE, &gpio_window_client) &&
              !api->register_client(&gpio_window_client), "G registers GPIO callback client");
        gpio_window_token = open_fixture_target(&gpio_window_client, 0xA8);
        gpio_expected_drops = gpio_drops + 2;
        if (gpio_window_forced) {
            queue(mode & 1 ? SUSPEND : STOP, 0xA8, 0, gpio_finish, 1);
            check_window_ops(PLAT_I2C_NOT_READY, "forced loss before pump");
        } else if (mode & 1) {
            i2cif_owner_suspended(0xA8, 1, gpio_finish);
        } else {
            i2cif_owner_stopping(0xA8, 1, gpio_finish);
        }
        i2cif_pump();
        CHECK(gpio_window_calls == 1 && gpio_finish_count == 1 &&
              gpio_drops == gpio_expected_drops, "G callback and finish each run once");
        check_window_ops(PLAT_I2C_NOT_READY, "closed window");
        i2cif_target_close(&gpio_window_client, gpio_window_token);
        api->release(I2C_IF_IMAGE, &gpio_window_client);
        CHECK(i2cif_force_exit(), "G GPIO window fixture exits");
    }
    gpio_mode = -1;
}

static void check_gpio_grants(void)
{
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET token;
    u32 cookie, evidence;
    u8 value;
    int mode, status, accesses, drops;
    for (mode = 0; mode <= 6; mode++) {
        gpio_mode = mode < 5 ? mode : mode == 5 ? 8 : 16;
        cookie = 0;
        seed_target_owner(0xA8, "I2C0");
        CHECK(!api->addref(I2C_IF_IMAGE, &fixed_client) && !api->register_client(&fixed_client),
              "G registers client");
        CHECK(!read_target_view(&fixed_client, &cookie, &entry, &evidence) &&
              !i2cif_target_open(&fixed_client, api->open_bus(NULL, 0xA8), &entry, evidence,
                                 0x2C, 0, &token, &info), "G opens checked target %d", mode);
        status = mode < 2 || mode == 4 ? PLAT_I2C_OK : mode < 4 ? PLAT_I2C_UNSUPPORTED :
                 mode == 5 ? PLAT_I2C_NO_TARGET : PLAT_I2C_DENIED;
        CHECK(!!(info.Capabilities & PLAT_I2C_CAP_INTERRUPT) == !status &&
              !!(info.Capabilities & PLAT_I2C_CAP_RESET) == (mode < 2 || mode == 2 || mode == 3),
              "G reports only positively granted capabilities %d", mode);
        for (gpio_level = 0; gpio_level < 2; gpio_level++) {
            value = 9;
            CHECK(i2cif_target_gpio(&fixed_client, token, PLAT_I2C_GPIO_INTERRUPT, &value) ==
                  status && value == (!status ? gpio_level ^ (mode & 1) : 0),
                  "G interrupt result and output %d", mode);
        }
        value = 9;
        CHECK(i2cif_target_gpio(&fixed_client, token, PLAT_I2C_GPIO_HAS_RESET, &value) ==
              (mode < 4 ? PLAT_I2C_OK : mode == 6 ? PLAT_I2C_DENIED : PLAT_I2C_NO_TARGET) &&
              value == (mode < 4), "G reset presence %d", mode);
        if (mode < 2) {
            CHECK(!i2cif_target_gpio(&fixed_client, token, PLAT_I2C_GPIO_RESET_ASSERT, NULL) &&
                  gpio_level == !(mode & 1) &&
                  !i2cif_target_gpio(&fixed_client, token, PLAT_I2C_GPIO_RESET_RELEASE, NULL) &&
                  gpio_level == (mode & 1), "G authorized reset levels");
        }
        accesses = gpio_accesses;
        value = 9;
        CHECK(i2cif_target_gpio(&fixed_client, token, PLAT_I2C_GPIO_RESET_ASSERT, &value) ==
              PLAT_I2C_ERR && !value, "G malformed before live policy");
        CHECK(i2cif_target_gpio(&second_client, token, 255, &value) ==
              PLAT_I2C_NOT_READY && !value && gpio_accesses == accesses,
              "G wrong scope before malformed with zero access");
        CHECK(i2cif_target_gpio(&fixed_client, token, 4, NULL) == PLAT_I2C_ERR &&
              gpio_accesses == accesses, "G unknown live op has zero access");
        if (mode < 2) {
            PLAT_I2C_TARGET old = token;
            gpio_finish_count = 0;
            drops = gpio_drops;
            gpio_expected_drops = drops + 2;
            gpio_loss = gpio_stop;
            CHECK(i2cif_target_gpio(&fixed_client, token, PLAT_I2C_GPIO_INTERRUPT, &value) ==
                  PLAT_I2C_NOT_READY && !value, "G loss during access clears result");
            gpio_loss = NULL;
            i2cif_pump();
            CHECK(gpio_drops == drops + 2 && gpio_finish_count == 1,
                  "G drained revocation retires grants and finishes once");
            accesses = gpio_accesses;
            CHECK(i2cif_target_gpio(&fixed_client, token, 255, &value) == PLAT_I2C_NOT_READY &&
                  gpio_accesses == accesses, "G stale malformed request has no access");
            cookie = 0;
            seed_target_owner(0xA8, "I2C0");
            CHECK(!read_target_view(&fixed_client, &cookie, &entry, &evidence) &&
                  !i2cif_target_open(&fixed_client, api->open_bus(NULL, 0xA8), &entry, evidence,
                                     0x2C, 0, &token, &info) && token != old &&
                  (info.Capabilities & PLAT_I2C_CAP_INTERRUPT), "G reopens with a fresh grant");
            CHECK(i2cif_target_gpio(&fixed_client, old, PLAT_I2C_GPIO_INTERRUPT, &value) ==
                  PLAT_I2C_NOT_READY && !value && gpio_accesses == accesses,
                  "G old token cannot use a reopened grant");
            CHECK(!i2cif_target_gpio(&fixed_client, token, PLAT_I2C_GPIO_INTERRUPT, &value) &&
                  gpio_accesses == accesses + 1, "G reopened grant is usable");
            i2cif_target_close(&fixed_client, old);
        }
        i2cif_target_close(&fixed_client, token);
        api->release(I2C_IF_IMAGE, &fixed_client);
        CHECK(i2cif_force_exit(), "G fixture exits");
    }
    gpio_mode = 32;
    gpio_loss = gpio_stop;
    cookie = 0;
    seed_target_owner(0xA8, "I2C0");
    CHECK(!api->addref(I2C_IF_IMAGE, &fixed_client) && !api->register_client(&fixed_client) &&
          !read_target_view(&fixed_client, &cookie, &entry, &evidence) &&
          i2cif_target_open(&fixed_client, api->open_bus(NULL, 0xA8), &entry, evidence,
                            0x2C, 0, &token, &info) == PLAT_I2C_NOT_READY &&
          !token && !info.Capabilities, "G loss during grant resolution unwinds Open");
    gpio_loss = NULL;
    i2cif_pump();
    api->release(I2C_IF_IMAGE, &fixed_client);
    CHECK(i2cif_force_exit(), "G preparation fixture exits");
}
static void fence_during_gpio_prepare(void)
{
    struct owner *o = find_owner(0xA8);

    /* Hold dispatch without converting the queued hardware STOP into loss. */
    locked = 1;
    CHECK(!i2cif_owner_stopping(0xA8, 1, gpio_finish) &&
          i2cif_stop_pending(0xA8) && o && o->state == STARTED &&
          o->fenced && !o->revoked && !gpio_finish_count,
          "G orderly STOP fences a still-STARTED owner during pin preparation");
}

static void check_gpio_preparation(int retire)
{
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET held, token = 1;
    u32 evidence = 0;
    int interrupt_drops, reset_drops;

    gpio_mode = 0;
    seed_target_owner(0xA8, "I2C0");
    scan[0].naddr = scan[0].nresource = 2;
    scan[0].addr[1] = scan[0].resource[1].addr = 0x2D;
    strcpy(scan[0].resource[1].path, "I2C0");
    i2cif_owner_started(0xA8);
    CHECK(!api->addref(I2C_IF_IMAGE, &fixed_client) && !api->register_client(&fixed_client),
          "G registers pin preparation client");

    /* Give teardown two live grants while the second Open is interrupted. */
    held = open_fixture_target(&fixed_client, 0xA8);
    interrupt_drops = gpio_pin_drops[0];
    reset_drops = gpio_pin_drops[1];
    gpio_expected_drops = gpio_drops + 2;
    gpio_finish_count = gpio_live_prepares = 0;
    preparing_cookie = 0;
    CHECK(!read_target_view(&fixed_client, &preparing_cookie, &entry, &evidence),
          "G reads snapshot for the second Open");
    memset(&info, 0xFF, sizeof(info));
    gpio_before_prepare = retire ? retire_during_prepare : fence_during_gpio_prepare;
    CHECK(i2cif_target_open(&fixed_client, api->open_bus(NULL, 0xA8), &entry, evidence,
                           0x2D, 0, &token, &info) == PLAT_I2C_NOT_READY &&
          !token && !info.Capabilities, "G interrupted pin preparation refuses Open (%d)", retire);
    CHECK(!gpio_before_prepare && !gpio_live_prepares,
          "G no pin prepare passes live after the event (%d)", retire);
    gpio_before_prepare = NULL;
    CHECK(!gpio_finish_count && gpio_pin_drops[0] == interrupt_drops &&
          gpio_pin_drops[1] == reset_drops, "G existing grants survive the interrupted Open");
    if (retire) i2cif_owner_stopping(0xA8, 1, gpio_finish);
    locked = 0;
    i2cif_pump();
    CHECK(gpio_finish_count == 1 && finish_hw &&
          gpio_pin_drops[0] == interrupt_drops + 1 && gpio_pin_drops[1] == reset_drops + 1,
          "G orderly finish follows one drop of each pin (%d)", retire);
    i2cif_target_close(&fixed_client, held);
    api->release(I2C_IF_IMAGE, &fixed_client);
    CHECK(i2cif_force_exit(), "G interrupted preparation fixture exits");
    gpio_mode = -1;
}

static void check_gpio_exclusivity(void)
{
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET first, second;
    struct target_slot *held;
    u32 cookie = 0, evidence, f;
    int before, state;
    u16 total;
    u8 value, complete, fallback;

    gpio_mode = 0;
    seed_target_owner(0xA8, "I2C0");
    scan[0].naddr = scan[0].nresource = 2;
    scan[0].addr[1] = scan[0].resource[1].addr = 0x2D;
    strcpy(scan[0].resource[1].path, "I2C1");
    alternate_rate = 100000;
    i2cif_owner_started(0xA9);
    CHECK(!api->addref(I2C_IF_IMAGE, &fixed_client) && !api->register_client(&fixed_client),
          "G registers pin exclusivity client");
    first = open_fixture_target(&fixed_client, 0xA8);
    held = lookup_target(first);
    CHECK(held && held->pins[0].map && held->pins[1].map, "G first target owns both pins");
    if (held) {
        for (state = 0; state < 2; state++) {
            if (state) {
                f = mock_irq_save();
                held->inflight++;
                revoke_target(held);
                mock_irq_restore(f);
            }
            second = 0;
            memset(&info, 0, sizeof(info));
            CHECK(!i2cif_target_inventory(&fixed_client, &cookie, 0, &entry, &evidence,
                                          &total, &complete, &fallback) &&
                  !i2cif_target_inventory(&fixed_client, &cookie, 1, &entry, &evidence,
                                          &total, &complete, &fallback) &&
                  !i2cif_target_open(&fixed_client, api->open_bus(NULL, 0xA9), &entry, evidence,
                                     0x2D, 0, &second, &info),
                  "G second target opens while first holds pins, revoked %d", state);
            before = gpio_accesses;
            value = 9;
            CHECK(!(info.Capabilities & (PLAT_I2C_CAP_INTERRUPT | PLAT_I2C_CAP_RESET)) &&
                  i2cif_target_gpio(&fixed_client, second, PLAT_I2C_GPIO_INTERRUPT, &value) ==
                  PLAT_I2C_NO_TARGET && !value &&
                  i2cif_target_gpio(&fixed_client, second, PLAT_I2C_GPIO_RESET_ASSERT, NULL) ==
                  PLAT_I2C_NO_TARGET && gpio_accesses == before,
                  "G conflicting target has no GPIO authority, revoked %d", state);
            i2cif_target_close(&fixed_client, second);
            if (state) held->inflight--;
        }
    }
    i2cif_target_close(&fixed_client, first);
    api->release(I2C_IF_IMAGE, &fixed_client);
    alternate_rate = 0;
    CHECK(i2cif_force_exit(), "G pin exclusivity fixture exits");

    gpio_mode = 64;
    seed_target_owner(0xA8, "I2C0");
    api->addref(I2C_IF_IMAGE, &fixed_client);
    api->register_client(&fixed_client);
    first = open_fixture_target(&fixed_client, 0xA8);
    before = gpio_accesses;
    value = 9;
    CHECK(i2cif_target_gpio(&fixed_client, first, PLAT_I2C_GPIO_INTERRUPT, &value) ==
          PLAT_I2C_NO_TARGET && !value &&
          i2cif_target_gpio(&fixed_client, first, PLAT_I2C_GPIO_RESET_ASSERT, NULL) ==
          PLAT_I2C_NO_TARGET && gpio_accesses == before,
          "G IRQ and reset on the same pin authorize neither role");
    i2cif_target_close(&fixed_client, first);
    api->release(I2C_IF_IMAGE, &fixed_client);
    CHECK(i2cif_force_exit(), "G same-pin fixture exits");

    gpio_mode = 0;
    nscan = 0;
    i2cif_owner_started(0xA8);
    api->addref(I2C_IF_IMAGE, &fixed_client);
    api->register_client(&fixed_client);
    before = gpio_resolutions;
    first = open_fixture_target(&fixed_client, 0xA8);
    CHECK(gpio_resolutions == before, "G probed target never resolves GPIO");
    i2cif_target_close(&fixed_client, first);
    api->release(I2C_IF_IMAGE, &fixed_client);
    CHECK(i2cif_force_exit(), "G probed GPIO fixture exits");
    gpio_mode = -1;
}

#endif

static void check_gpio_entry(void)
{
    u8 value = 9;
    CHECK(i2cif_target_gpio(NULL, 0, 255, &value) == PLAT_I2C_NOT_READY && !value,
          "G target GPIO checks stale scope and clears Value");
#ifdef I2C_TARGET_GPIO_G
    check_gpio_grants();
    check_gpio_preparation(0);
    check_gpio_preparation(1);
    check_gpio_windows();
    check_gpio_exclusivity();
#endif
}

static int admission_slot;
static struct owner *admission_owner;
static struct handle_slot *admission_handle;

static void drain_callback(void) { clients[admission_slot].callbacks--; }
static void drain_admission(void) { clients[admission_slot].admissions--; }

static void check_review_admission(void)
{
    struct i2c_inventory_entry entry, changed;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET token = 0;
    u32 cookie = 0, evidence = 0, saved;
    u16 total;
    u8 complete, fallback;
    i2c_handle h;
    struct target_slot *t;
    int i, before;
    seed_target_owner(0xA9, "I2C1");
    scan[0].addr[0] = scan[0].resource[0].addr = 0x15;
    scan[0].descreg = 0x1234;
    i2cif_owner_started(0xA9);
    h = api->open_bus(NULL, 0xA9);
    CHECK(!api->addref(I2C_IF_IMAGE, &fixed_client) && !api->register_client(&fixed_client),
          "pin and register admission fixture");
    admission_slot = client_index(&fixed_client);
    admission_owner = find_owner(0xA9);
    for (i = 0; i < MAX_HANDLES && handles[i].token != h; i++) ;
    admission_handle = &handles[i];
    CHECK(!i2cif_target_inventory(&fixed_client, &cookie, 0, &entry, &evidence,
                                  &total, &complete, &fallback) && total == 1,
          "admission fixture has one firmware record");
    CHECK(!evidence_snapshot(admission_slot, cookie, 0) &&
          !evidence_snapshot(admission_slot, cookie + total + 1, 0),
          "evidence excludes both values immediately outside its range");

    for (i = 0; i < 5; i++) {
        changed = entry;
        switch (i) {
        case 0: changed.device.speed++; break;
        case 1: changed.device.resource[1].path[0] = 'X'; break;
        case 2: changed.device.descreg++; break;
        case 3: changed.probed ^= 1; break;
        case 4: changed.owner ^= 1; break;
        }
        CHECK(i2cif_target_open(&fixed_client, h, &changed, evidence, 0x15, 0, &token, &info)
              == PLAT_I2C_ERR && !token, "Open rejects changed record field %d", i);
        if (token) i2cif_target_close(&fixed_client, token);
    }
    owned_probe = 1;
    CHECK(i2cif_target_open(&fixed_client, h, &entry, evidence, 0x15, 0, &token, &info)
          == PLAT_I2C_NOT_READY && !token, "Open rejects an attached in-tree address");
    if (token) i2cif_target_close(&fixed_client, token);
    owned_probe = 0;

    admission_owner->inflight++;
    CHECK(i2cif_target_open(&fixed_client, h, &entry, evidence, 0x15, 0, &token, &info)
          == PLAT_I2C_NOT_READY && !token, "Open rejects a native probe admission");
    if (token) i2cif_target_close(&fixed_client, token);
    admission_handle->inflight++;
    CHECK(i2cif_target_open(&fixed_client, h, &entry, evidence, 0x15, 0, &token, &info)
          == PLAT_I2C_NOT_READY && !token, "Open rejects a v1 transfer on the selected handle");
    if (token) i2cif_target_close(&fixed_client, token);
    admission_handle->inflight--;
    admission_owner->inflight--;

    preparing_cookie = cookie;
    test_prepare = retire_during_prepare;
    CHECK(i2cif_target_open(&fixed_client, h, &entry, evidence, 0x15, 0, &token, &info)
          == PLAT_I2C_NOT_READY && !token, "Open revalidates evidence after preparation");
    test_prepare = NULL;
    if (token) i2cif_target_close(&fixed_client, token);
    cookie = 0;
    CHECK(!read_target_view(&fixed_client, &cookie, &entry, &evidence) &&
          !i2cif_target_open(&fixed_client, h, &entry, evidence, 0x15, 0, &token, &info) &&
          token && info.RegisterCount == 1 && info.Registers[0] == 0x1234 &&
          !info.Registers[1] && !info.Registers[2] && !info.Registers[3],
          "firmware target info provides the descriptor register and zeros unused words");
    t = live_target(admission_slot, NULL, token);
    CHECK(t != NULL, "firmware target owns a live slot");
    if (t) {
        saved = t->generation;
        t->generation--;
        t->inflight = 1;
        CHECK(address_reserved(admission_owner, t->key, t->address),
              "admitted old generation still holds the reservation");
        CHECK(i2cif_can_stop(0xA9), "old-generation live state does not veto STOP");
        t->generation = saved;
        before = waited;
        i2cif_target_close(&fixed_client, token);
        CHECK(waited == before + 1065, "F Close drain covers the maximum target budget");
        CHECK(i2cif_can_stop(0xA9), "current-generation Closing does not veto STOP");
        t->inflight = 0;
        locked = 1;
        i2cif_pump();
        locked = 0;
        CHECK(t->state == TARGET_FREE, "blocked pump still sweeps drained Closing targets");
    }
    token = open_fixture_target(&fixed_client, 0xA9);
    t = live_target(admission_slot, NULL, token);
    i2cif_target_close(&fixed_client, token);
    CHECK(t && t->state == TARGET_FREE, "task-context Close finalizes an idle target before returning");

    token = open_fixture_target(&fixed_client, 0xA9);
    CHECK(i2cif_owner_suspended(0xA9, 1, finish) && i2cif_can_stop(0xA9),
          "suspend window revokes the current-generation target veto");
    i2cif_target_close(&fixed_client, token);
    i2cif_owner_started(0xA9);

    token = open_fixture_target(&fixed_client, 0xA9);
    cookie = 0;
    CHECK(!read_target_view(&fixed_client, &cookie, &entry, &evidence), "read view before unregister");
    before = waited;
    clients[admission_slot].callbacks++;
    on_delay = drain_callback;
    api->unregister_client(&fixed_client);
    CHECK(waited == before + 1, "task unregister waits for outstanding callback");
    clients[admission_slot].callbacks = 0;
    on_delay = NULL;
    CHECK(i2cif_can_stop(0xA9), "unregister removes the target veto before Close");
    i2cif_target_close(&fixed_client, token);
    CHECK(!api->register_client(&fixed_client) &&
          read_target_view(&fixed_client, &cookie, &entry, &evidence) == PLAT_I2C_NOT_READY,
          "re-registration cannot revive a retired snapshot");

    before = waited;
    clients[admission_slot].admissions++;
    on_delay = drain_admission;
    api->release(I2C_IF_IMAGE, &fixed_client);
    CHECK(waited == before + 1, "task Release waits for outstanding admission");
    clients[admission_slot].admissions = 0;
    on_delay = NULL;
    CHECK(i2cif_force_exit(), "admission fixture exits");
}

static void change_during_catalog_copy(void)
{
    scan[0].descreg = 0xA5;
    invalidate_catalog();
}

static void check_review_catalog(void)
{
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET token = 0;
    u32 cookie = 0, evidence = 0, saved, generation;
    u16 total;
    u8 complete, fallback;
    struct catalog *bank;
    seed_target_owner(0xA8, "I2C0");
    api->addref(I2C_IF_IMAGE, &fixed_client);
    api->register_client(&fixed_client);
    generation = find_owner(0xA8)->generation;
    CHECK(!read_target_view(&fixed_client, &cookie, &entry, &evidence),
          "catalog fixture can read its starting view");
    saved = cookie;
    i2cif_owner_started(0xA8);
    CHECK(!read_target_view(&fixed_client, &cookie, &entry, &evidence) &&
          cookie == saved && find_owner(0xA8)->generation == generation,
          "unchanged duplicate START preserves cookie and generation");

    invalidate_catalog();
    cookie = 0;
    CHECK(read_target_view(&fixed_client, &cookie, &entry, &evidence) == PLAT_I2C_NOT_READY && !cookie,
          "dirty catalog admits no new snapshot");
    on_cached_device = change_during_catalog_copy;
    i2cif_pump();
    CHECK(!read_target_view(&fixed_client, &cookie, &entry, &evidence) &&
          entry.device.descreg == 0xA5, "rebuild retries an epoch change during record copy");

    scan[0].nresource = 2;
    scan[0].resource[1] = scan[0].resource[0];
    alternate_rate = 100000;
    i2cif_owner_started(0xA8);
    cookie = 0;
    CHECK(i2cif_target_inventory(&fixed_client, &cookie, 0, &entry, &evidence,
                                 &total, &complete, &fallback) == PLAT_I2C_NO_TARGET &&
          !total && !complete, "same-record address conflict drops both rates");

    scan[0].nresource = 1;
    scan[0].resource[0].addr = 7;
    i2cif_owner_started(0xA8);
    cookie = 0;
    CHECK(i2cif_target_inventory(&fixed_client, &cookie, 0, &entry, &evidence,
                                 &total, &complete, &fallback) == PLAT_I2C_NO_TARGET &&
          !total && !complete, "addresses below 08h do not produce rows");

    scan[0].resource[0].addr = 0x2C;
    scan[0].speed = 99999;
    i2cif_owner_started(0xA8);
    cookie = 0;
    CHECK(i2cif_target_inventory(&fixed_client, &cookie, 0, &entry, &evidence,
                                 &total, &complete, &fallback) == PLAT_I2C_NO_TARGET &&
          !total && complete, "positive rate below 100 kHz is ineligible");

    strcpy(scan[0].resource[0].path, "UNKNOWN");
    i2cif_owner_started(0xA8);
    cookie = 0;
    CHECK(i2cif_target_inventory(&fixed_client, &cookie, 0, &entry, &evidence,
                                 &total, &complete, &fallback) == PLAT_I2C_NO_TARGET &&
          !total && !complete, "unresolved route marks the view incomplete");

    /* A synthetic producer that over-reports its buses exercises the bound. */
    extra_fallback_buses = 20;
    nscan = 0;
    i2cif_owner_started(0xA8);
    bank = &catalogs[active_catalog];
    CHECK(bank->overflow && bank->total == ARRAY_SIZE(bank->rows),
          "overfull catalog stops at row capacity and records overflow");
    cookie = 0;
    CHECK(i2cif_target_inventory(&fixed_client, &cookie, 0, &entry, &evidence,
                                 &total, &complete, &fallback) == PLAT_I2C_ERR &&
          !cookie && !evidence && !total && !complete && !fallback,
          "overflow returns ERR with cleared inventory outputs");
    extra_fallback_buses = 0;
    alternate_rate = 0;
    CHECK(i2cif_force_exit(), "catalog fixture exits");

    seed_target_owner(I2C_OWN_NONE, "I2CF");
    api->addref(I2C_IF_IMAGE, &fixed_client);
    api->register_client(&fixed_client);
    cookie = 0;
    CHECK(!read_target_view(&fixed_client, &cookie, &entry, &evidence),
          "catalog fixture can read firmware owner's first bus");
    CHECK(api->open_bus("I2CF2", 0) &&
          i2cif_target_open(&fixed_client, api->open_bus("I2CF2", 0), &entry, evidence,
                            0x2C, 0, &token, &info) == PLAT_I2C_NOT_READY && !token,
          "firmware owner's second bus handle cannot open on the first bus");
    if (token) i2cif_target_close(&fixed_client, token);
    CHECK(i2cif_force_exit(), "firmware bus fixture exits");
}

static struct i2c_client view_client;
static int detach_views;

static void review_detach_view(u32 owner, int hw)
{
    struct i2c_inventory_entry entry;
    u32 cookie = 0, evidence;
    (void)hw;
    if (owner != 0xA8) return;
    CHECK(!read_target_view(&view_client, &cookie, &entry, &evidence) && entry.owner == 0xA9,
          "teardown callbacks see the surviving owner's rebuilt view");
    detach_views++;
}

static void finish_with_catalog_change(u32 owner, int hw)
{
    finish(owner, hw);
    invalidate_catalog();
}

static void check_review_windows(void)
{
    struct i2c_inventory_entry entry;
    u32 cookie = 0, evidence;
    int total, complete, i;
    struct handle_slot *held = &handles[MAX_HANDLES - 1];
    acpi_scanned = 1;
    nscan = 0;
    i2cif_owner_started(0xA8);
    i2cif_owner_started(0xA9);
    view_client.detach = review_detach_view;
    api->addref(I2C_IF_IMAGE, &view_client);
    api->register_client(&view_client);
    i2cif_owner_stop_later(0xA8, finish_with_catalog_change);
    api->inventory(&entry, 1, 0xA8, &total, &complete);
    CHECK(!total && !complete, "v1 fallback view excludes a fenced owner before STOP dispatch");
    i2cif_pump();
    CHECK(detach_views == 1 &&
          !read_target_view(&view_client, &cookie, &entry, &evidence) && entry.owner == 0xA9,
          "after the queue drains inventory exposes the remaining owner");
    api->release(I2C_IF_IMAGE, &view_client);

    /* A stop can hide a handle before its admitted transfer releases it. */
    for (i = 0; i < MAX_HANDLES - 1; i++) {
        handles[i].token = i + 1;
        handles[i].owner = 0xA8;
        handles[i].key = i;
    }
    held->token = 0;
    held->inflight = 1;
    CHECK(!bus_handle(0xA9, 0xA9) && held->inflight == 1,
          "allocator cannot recycle an invalidated handle during flight");
    held->inflight = 0;
    CHECK(bus_handle(0xA9, 0xA9), "allocator reuses the handle slot after drain");
    memset(handles, 0, sizeof(handles));
    CHECK(i2cif_force_exit(), "owner window fixture exits");
}


static void open_poll_peer(void);

#ifdef I2CIF_TEST_AML
static PLAT_I2C_TARGET method_peer;
static unsigned method_calls, method_entries;
static I2C_METHOD_OUTCOME method_result;
static int method_loss;
static u8 method_allowed, method_denied;

u8 i2cif_method_scope(const struct acpi_hidi2c *dev, unsigned route, u32 *scope, u8 *denied)
{
    if ((strcmp(dev->seg, "TPD0") && strcmp(dev->seg, "TPD1")) || route != 0) return 0;
    *scope = 42;
    *denied = method_denied;
    return method_allowed;
}

static void check_sta_not_ready(const struct i2c_client *client, PLAT_I2C_TARGET token,
                                const char *context)
{
    unsigned before = method_entries;
    u32 sta = 9;
    CHECK(i2cif_target_evaluate(client, token, PLAT_I2C_METHOD_STA, &sta) ==
          PLAT_I2C_NOT_READY && !sta && method_entries == before,
          "H _STA refuses %s before executor entry and clears Sta", context);
}

I2C_METHOD_OUTCOME i2cif_method_execute(u32 scope, u8 method, u32 *sta,
                                       int (*live)(void *), void *ctx)
{
    struct target_slot *t = lookup_target(transfer_token);
    u32 f = mock_irq_save();
    int admitted = live(ctx);
    mock_irq_restore(f);
    method_entries++;
    if (!admitted) return I2C_METHOD_ERR;
    method_calls++;
    CHECK(flags && scope == 42 && t && t->inflight == 1 &&
          clients[t->client].admissions == 1 && find_owner(t->owner)->inflight == 1,
          "H Evaluate holds scoped admissions in unlocked executor");
    if (method_peer) {
        PLAT_I2C_TARGET peer = method_peer;
        method_peer = 0;
        check_sta_not_ready(&second_client, peer, "a nested call on a second target");
    }
    if (method == PLAT_I2C_METHOD_STA) *sta = 0xFFFFFFFFUL;
    if (method_loss) lose_target_transfer();
    return method_result;
}
#endif

static const u8 h_firmware_sta[] =
    "\x5B\x82\x3FTPD0"                        /* Device (TPD0) */
    "\x08_HID\x0DPNP0C50\x00"                 /* Name (_HID, "PNP0C50") */
    "\x08_CRS\x11\x1C\x0A\x19"               /* Name (_CRS, Buffer (25)) */
    "\x8E\x14\x00\x02\x00\x01\x00\x00\x00\x01\x06\x00\x80\x1A\x06\x00"
    "\x2C\x00" "I2C0\x00\x79\x00"          /* 400 kHz at 0x2C on I2C0 */
    "\x14\x09_STA\x00\xA4\x0A\x0F";         /* Method (_STA, 0) { Return (0x0F) } */

static int h_sta_method_present(void)
{
    struct aml_walk walk;
    struct aml_term term;

    acpi_aml_walk_init(&walk, acpi_aml_tab[0], acpi_aml_len[0]);
    while (acpi_aml_next(&walk, &term) > 0)
        if (term.op == 0x14 && !term.nargs && !strcmp(term.path, "TPD0._STA")) return 1;
    return 0;
}

static void setup_h_target(int raw)
{
    i2cif_force_exit();
    buses[1].live = 1;
    acpi_scanned = 1;
    nscan = raw ? 0 : 1;
    memset(scan, 0, sizeof(scan));
    if (!raw) {
        if (acpi_naml) {
            CHECK(acpi_hid_i2c_owner(scan, MAXACPI) == 1 &&
                  !strcmp(scan[0].seg, "TPD0") && scan[0].nresource == 1 &&
                  scan[0].resource[0].addr == 0x2C,
                  "H firmware discovery supplies the cached TPD0 route");
        } else {
            strcpy(scan[0].seg, "TPD0");
            scan[0].naddr = scan[0].nresource = 1;
            scan[0].addr[0] = scan[0].resource[0].addr = 0x2C;
            scan[0].speed = 400000;
            strcpy(scan[0].resource[0].path, "I2C0");
        }
        scan[1] = scan[0];
        strcpy(scan[1].seg, "TPD1");
        scan[1].addr[0] = scan[1].resource[0].addr = 0x15;
        nscan = 2;
    }
    i2cif_owner_started(0xA8);
    CHECK(!api->addref(I2C_IF_IMAGE, &fixed_client) && !api->register_client(&fixed_client) &&
          !api->addref(I2C_IF_IMAGE, &second_client) && !api->register_client(&second_client),
          "H fixture registers two pinned clients");
    transfer_token = open_fixture_target(&fixed_client, 0xA8);
}

static void check_h_evaluate(void)
{
    const u8 methods = PLAT_I2C_CAP_STA | PLAT_I2C_CAP_PS0 | PLAT_I2C_CAP_PS3 | PLAT_I2C_CAP_INI;
    struct target_slot *t;
    u32 sta;
    unsigned m;
    acpi_aml_tab[0] = h_firmware_sta;
    acpi_aml_len[0] = sizeof(h_firmware_sta) - 1;
    acpi_naml = 1;
    setup_h_target(0);
    t = lookup_target(transfer_token);
    CHECK(h_sta_method_present(), "H firmware contains Method (TPD0._STA, 0)");
    sta = 1;
    CHECK(i2cif_target_evaluate(&fixed_client, transfer_token, PLAT_I2C_METHOD_STA, &sta) ==
          PLAT_I2C_UNSUPPORTED && sta == 0,
          "H static Evaluate cannot execute firmware TPD0._STA");
    CHECK(t && t->firmware == 0 && t->address == 0x2C && !(t->info.Capabilities & methods),
          "H static firmware with a named method has no method capability");
#ifdef I2CIF_TEST_AML
    CHECK(method_calls == 0, "H firmware method without an executor grant does not execute");
#endif
    CHECK(i2cif_target_methods_ready(&fixed_client, transfer_token, 0) &&
          !i2cif_target_methods_ready(&fixed_client, transfer_token, PLAT_I2C_CAP_STA),
          "H static handover only blocks clients requiring AML methods");
    acpi_naml = 0;
    acpi_aml_tab[0] = NULL;
    acpi_aml_len[0] = 0;
    sta = 1;
    CHECK(i2cif_target_evaluate(&second_client, transfer_token, 255, &sta) == PLAT_I2C_NOT_READY &&
          sta == 0, "H Evaluate checks stale scope before malformed method");
    CHECK(i2cif_target_evaluate(&fixed_client, transfer_token, PLAT_I2C_METHOD_STA, NULL) == PLAT_I2C_ERR,
          "H Evaluate requires Sta for _STA even on static firmware");
    sta = 1;
    CHECK(i2cif_target_evaluate(&fixed_client, transfer_token, PLAT_I2C_METHOD_PS0, &sta) == PLAT_I2C_ERR &&
          sta == 0 && i2cif_target_evaluate(&fixed_client, transfer_token, 255, NULL) == PLAT_I2C_ERR,
          "H Evaluate rejects invalid selector and Sta on non-_STA");
    i2cif_target_close(&fixed_client, transfer_token);

#ifdef I2CIF_TEST_AML
    method_allowed = PLAT_I2C_CAP_STA | PLAT_I2C_CAP_PS0 | PLAT_I2C_CAP_INI;
    method_denied = PLAT_I2C_CAP_INI;
#endif
    setup_h_target(1);
    sta = 1;
    CHECK(i2cif_target_evaluate(&fixed_client, transfer_token, PLAT_I2C_METHOD_STA, &sta) ==
          PLAT_I2C_UNSUPPORTED && sta == 0 &&
          !i2cif_target_methods_ready(&fixed_client, transfer_token, PLAT_I2C_CAP_STA),
          "H raw target has no executable methods");
    i2cif_target_close(&fixed_client, transfer_token);
#ifdef I2CIF_TEST_AML
    CHECK(method_calls == 0, "H no executor entry for static, raw or malformed requests");
    setup_h_target(0);
    t = lookup_target(transfer_token);
    CHECK(t && (t->info.Capabilities & methods) == (method_allowed & ~method_denied) &&
          i2cif_target_methods_ready(&fixed_client, transfer_token, method_allowed & ~method_denied) &&
          !i2cif_target_methods_ready(&fixed_client, transfer_token, PLAT_I2C_CAP_INI),
          "H a method both allowed and denied is absent from capabilities and handover");
    CHECK(i2cif_target_evaluate(&fixed_client, transfer_token, PLAT_I2C_METHOD_PS3, NULL) ==
          PLAT_I2C_UNSUPPORTED &&
          i2cif_target_evaluate(&fixed_client, transfer_token, PLAT_I2C_METHOD_INI, NULL) ==
          PLAT_I2C_DENIED && method_entries == 0,
          "H absent and policy denied methods bypass execution");
    method_result = I2C_METHOD_OK;
    flags = 0;
    check_sta_not_ready(&fixed_client, transfer_token, "masked IRQs");
    flags = 0x200;
    i2cif_dos_mode();
    check_sta_not_ready(&fixed_client, transfer_token, "DOS delivery outside the poll");
    i2cif_poll_context(1);
    check_sta_not_ready(&fixed_client, transfer_token, "DOS delivery inside the poll");
    i2cif_poll_context(0);
    dos_delivery = 0;

    open_poll_peer();
    CHECK(poll_peer && i2cif_target_methods_ready(&second_client, poll_peer, PLAT_I2C_CAP_STA),
          "H nested Evaluate peer has an executable _STA");
    method_peer = poll_peer;
    sta = 0;
    CHECK(i2cif_target_evaluate(&fixed_client, transfer_token, PLAT_I2C_METHOD_STA, &sta) ==
          PLAT_I2C_OK && sta == 0x1F && method_calls == 1,
          "H successful _STA exposes only defined status bits");
    CHECK(!method_peer, "H outer executor attempts the nested call");
    method_peer = 0;
    i2cif_target_close(&second_client, poll_peer);
    poll_peer = 0;
    {
        static const I2C_METHOD_OUTCOME results[] = {I2C_METHOD_OK, I2C_METHOD_UNSUPPORTED,
            I2C_METHOD_DENIED, I2C_METHOD_ERR, I2C_METHOD_WAKE_FAILED};
        for (m = 0; m < ARRAY_SIZE(results); m++) {
            method_result = results[m];
            CHECK(i2cif_target_evaluate(&fixed_client, transfer_token, PLAT_I2C_METHOD_PS0, NULL) ==
                  results[m] && method_calls == m + 2, "H typed power method result");
        }
    }
    sta = 1;
    method_result = (I2C_METHOD_OUTCOME)PLAT_I2C_PENDING;
    CHECK(i2cif_target_evaluate(&fixed_client, transfer_token, PLAT_I2C_METHOD_STA, &sta) ==
          PLAT_I2C_ERR && sta == 0, "H invalid executor outcome projects to ERR with zero Sta");
    sta = 1;
    method_loss = 1;
    CHECK(i2cif_target_evaluate(&fixed_client, transfer_token, PLAT_I2C_METHOD_STA, &sta) ==
          PLAT_I2C_NOT_READY && sta == 0, "H Evaluate loss wins before admissions drain");
    m = method_calls;
    CHECK(i2cif_target_evaluate(&fixed_client, transfer_token, PLAT_I2C_METHOD_STA, &sta) ==
          PLAT_I2C_NOT_READY && method_calls == m, "H revoked target cannot execute");
    i2cif_target_close(&fixed_client, transfer_token);
    i2cif_pump();
    setup_h_target(0);
    method_loss = 0;
    on_irq_enable = lose_target_transfer;
    sta = 1;
    CHECK(i2cif_target_evaluate(&fixed_client, transfer_token, PLAT_I2C_METHOD_STA, &sta) ==
          PLAT_I2C_NOT_READY && sta == 0 && method_calls == m,
          "H loss after Evaluate admission prevents method execution");
    on_irq_enable = NULL;
    i2cif_target_close(&fixed_client, transfer_token);
#else
    (void)m;
#endif
    i2cif_force_exit();
}

static void open_poll_peer(void)
{
    struct i2c_inventory_entry entry;
    PLAT_I2C_TARGET_INFO info;
    u32 cookie = 0, evidence;
    u16 total, i;
    u8 complete, fallback;
    int result = PLAT_I2C_NOT_READY;

    if (!i2cif_target_inventory(&second_client, &cookie, 0, &entry, &evidence,
                                &total, &complete, &fallback)) {
        for (i = 0; i < total; i++) {
            if (i && i2cif_target_inventory(&second_client, &cookie, i, &entry, &evidence,
                                            &total, &complete, &fallback)) break;
            if (entry.device.addr[0] != 0x15) continue;
            result = i2cif_target_open(&second_client, api->open_bus(NULL, 0xA8), &entry,
                                       evidence, 0x15, PLAT_I2C_SPEED_STANDARD,
                                       &poll_peer, &info);
            break;
        }
    }
    CHECK(result == PLAT_I2C_OK && poll_peer, "H opens a second address on the same controller");
}

static void check_poll_exclusive(void)
{
    u8 byte = 0, no_bytes = 9;
    u16 used = 9;
    int calls = dw_calls;
#ifdef I2C_TARGET_GPIO_G
    int entries = gpio_access_entries;
    u8 value = 9;
    CHECK(i2cif_target_gpio(&fixed_client, transfer_token, PLAT_I2C_GPIO_INTERRUPT, &value) ==
          PLAT_I2C_NOT_READY && !value && gpio_access_entries == entries,
          "H Poll excludes GPIO INTERRUPT before backend entry and clears Value");
    value = 9;
    CHECK(i2cif_target_gpio(&fixed_client, transfer_token, PLAT_I2C_GPIO_HAS_RESET, &value) ==
          PLAT_I2C_NOT_READY && !value && gpio_access_entries == entries,
          "H Poll excludes GPIO reset query before backend entry and clears Value");
    CHECK(i2cif_target_gpio(&fixed_client, transfer_token, PLAT_I2C_GPIO_RESET_ASSERT, NULL) ==
          PLAT_I2C_NOT_READY && gpio_access_entries == entries,
          "H Poll excludes GPIO reset assertion before backend entry");
#endif
#ifdef I2CIF_TEST_AML
    check_sta_not_ready(&fixed_client, transfer_token, "a polling token");
#endif
    CHECK(i2cif_target_xfer(&fixed_client, transfer_token, NULL, 0, &byte, 1, &used, &no_bytes) ==
          PLAT_I2C_NOT_READY && !used && no_bytes == 1 && !byte && dw_calls == calls,
          "H admitted Poll excludes reentrant transfer before the controller call");
    CHECK(i2cif_target_xfer(&second_client, poll_peer, NULL, 0, &byte, 1, &used, &no_bytes) ==
          PLAT_I2C_NOT_READY && !used && no_bytes == 1 && dw_calls == calls,
          "H Poll excludes a second target at IRQ restore");
    CHECK(i2c_xfer(&buses[1], 0x15, NULL, 0, &byte, 1) == I2C_XFER_BUSY,
          "H Poll excludes a native competitor at IRQ restore");
}

static void check_h_poll(void)
{
    u8 first = 0, second = 0, no_bytes;
    u16 used;
    int calls;
    unsigned op, outputs;
    struct target_slot *t;
#ifdef I2C_TARGET_GPIO_G
    gpio_mode = 0;
#endif
    setup_h_target(0);
    t = lookup_target(transfer_token);
#ifdef I2C_TARGET_GPIO_G
    CHECK(t && t->pins[0].map && t->pins[1].map, "H Poll target has both GPIO grants");
#endif
#ifdef I2CIF_TEST_AML
    CHECK(i2cif_target_methods_ready(&fixed_client, transfer_token, PLAT_I2C_CAP_STA),
          "H Poll target has an executable _STA");
#endif
    dw_native = 0;
    dw_issue = I2C_ISSUE_ISSUED;
    dw_loss = 0;
    calls = dw_calls;
    used = 9;
    no_bytes = 9;
    CHECK(i2cif_target_poll(&fixed_client, transfer_token, PLAT_I2C_POLL_START,
                           &first, 1, &used, &no_bytes) == PLAT_I2C_OK &&
          first == 0xA5 && used == 1 && !no_bytes && dw_calls == calls + 1,
          "H START returns bytes and issue evidence inline");
    buses[1].reserved = 1;
    used = 9;
    no_bytes = 9;
    CHECK(i2cif_target_poll(&fixed_client, transfer_token, PLAT_I2C_POLL_START,
                           &second, 1, &used, &no_bytes) == PLAT_I2C_NOT_READY &&
          !used && no_bytes == 1 && dw_calls == calls + 1 && buses[1].reserved,
          "H START against a held controller leaves its reservation and backend count intact");
    buses[1].reserved = 0;
    for (op = PLAT_I2C_POLL_COLLECT; op <= PLAT_I2C_POLL_DRAIN; op++) {
        for (outputs = 0; outputs < 4; outputs++) {
            int drain = op == PLAT_I2C_POLL_DRAIN;
            used = 9;
            no_bytes = 9;
            CHECK(i2cif_target_poll(&fixed_client, transfer_token, (u8)op,
                                   drain ? NULL : &second, drain ? 0 : 1,
                                   outputs & 1 ? &used : NULL,
                                   outputs & 2 ? &no_bytes : NULL) ==
                  (op == PLAT_I2C_POLL_START ? PLAT_I2C_OK : PLAT_I2C_IDLE) &&
                  used == (outputs & 1 ? op == PLAT_I2C_POLL_START : 9) &&
                  no_bytes == (outputs & 2 ? 0 : 9),
                  "H Poll accepts each optional output independently");
            CHECK(second == (op == PLAT_I2C_POLL_START ? 0xA5 : 0),
                  "H Poll never retains or replays a caller buffer");
            second = 0;
        }
    }
    used = 9;
    no_bytes = 9;
    CHECK(i2cif_target_poll(&fixed_client, transfer_token, PLAT_I2C_POLL_DRAIN,
                           &second, 0, &used, &no_bytes) == PLAT_I2C_ERR &&
          !used && !no_bytes &&
          i2cif_target_poll(&fixed_client, transfer_token, PLAT_I2C_POLL_START,
                           NULL, 1, NULL, NULL) == PLAT_I2C_ERR &&
          i2cif_target_poll(&fixed_client, transfer_token, 255, NULL, 0, NULL, NULL) == PLAT_I2C_ERR,
          "H Poll clears outputs and rejects malformed live operations");
    if (t) t->inflight++;
    used = 9;
    no_bytes = 9;
    CHECK(i2cif_target_poll(&fixed_client, transfer_token, PLAT_I2C_POLL_START,
                           &second, 1, &used, &no_bytes) == PLAT_I2C_NOT_READY &&
          !used && no_bytes == 1 && !second && dw_calls == calls + 5,
          "H START refuses a competing admission before issue");
    if (t) t->inflight--;
    for (op = PLAT_I2C_POLL_COLLECT; op <= PLAT_I2C_POLL_DRAIN; op++) {
        CHECK(i2cif_target_poll(&second_client, transfer_token, (u8)op,
                               NULL, 1, NULL, NULL) == PLAT_I2C_NOT_READY,
              "H foreign Poll takes precedence over invalid spans");
    }
    open_poll_peer();
    on_irq_enable = check_poll_exclusive;
    CHECK(i2cif_target_poll(&fixed_client, transfer_token, PLAT_I2C_POLL_START,
                           &second, 1, &used, &no_bytes) == PLAT_I2C_OK &&
          !on_irq_enable && used == 1 && second == 0xA5,
          "H inline Poll holds exclusive target admission through completion");
    on_irq_enable = NULL;
    i2cif_target_close(&second_client, poll_peer);
    poll_peer = 0;
    dw_loss = 2;
    CHECK(i2cif_target_poll(&fixed_client, transfer_token, PLAT_I2C_POLL_START,
                           &second, 1, &used, &no_bytes) == PLAT_I2C_NOT_READY &&
          !used && !no_bytes, "H issued Poll loss discards the read count");
    dw_loss = 0;
    for (op = PLAT_I2C_POLL_COLLECT; op <= PLAT_I2C_POLL_DRAIN; op++) {
        used = 9;
        no_bytes = 9;
        CHECK(i2cif_target_poll(&fixed_client, transfer_token, (u8)op, NULL, 0, &used, &no_bytes) ==
              PLAT_I2C_NOT_READY && !used && !no_bytes, "H retired Poll always returns NOT_READY");
    }
    i2cif_target_close(&fixed_client, transfer_token);
    i2cif_force_exit();
#ifdef I2C_TARGET_GPIO_G
    gpio_mode = -1;
#endif
}

#ifdef I2C_TARGET_GPIO_G
static void check_h_suffix_sweeps(void)
{
    enum { STATE, ATTACHED, METHODS_READY } op;

    for (op = STATE; op <= METHODS_READY; op++) {
        struct target_slot *closing, *peer;
        int slot, holds, drops, call;
        u32 f;

        gpio_mode = 0;
        setup_h_target(0);
        closing = lookup_target(transfer_token);
        gpio_mode = -1;
        open_poll_peer();
        peer = lookup_target(poll_peer);
        CHECK(closing && peer && closing != peer && closing->pins[0].map && closing->pins[1].map,
              "H suffix sweep fixture owns both pins and has a distinct live peer");
        if (!closing || !peer) break;

        slot = closing->client;
        holds = clients[slot].holds;
        drops = gpio_drops;
        f = mock_irq_save();
        i2cif_target_close(&fixed_client, transfer_token);
        CHECK(closing->state == CLOSING && !closing->inflight && holds > 0 &&
              clients[slot].holds == holds && gpio_drops == drops,
              "H masked Close leaves a drained slot with its hold and pins");
        mock_irq_restore(f);
        for (call = 0; call < 2; call++) {
            switch (op) {
            case STATE:
                CHECK(i2cif_target_state(&second_client, poll_peer) == PLAT_I2C_OK,
                      "H State succeeds on the live peer");
                break;
            case ATTACHED:
                i2cif_target_attached(&second_client, poll_peer);
                CHECK(peer->attached, "H Attached marks the live peer");
                break;
            case METHODS_READY:
                CHECK(i2cif_target_methods_ready(&second_client, poll_peer, 0),
                      "H methods_ready succeeds on the live peer");
                break;
            }
            CHECK(closing->state == TARGET_FREE && !closing->pins[0].map && !closing->pins[1].map &&
                  clients[slot].holds == holds - 1 && gpio_drops == drops + 2,
                  "H suffix %d call %d observes exactly one Close finalization", op, call + 1);
        }
        i2cif_target_close(&second_client, poll_peer);
        poll_peer = 0;
        CHECK(i2cif_force_exit(), "H suffix sweep fixture exits");
    }
}
#endif

static void check_h_state_attached(void)
{
    struct target_slot *t;
    u32 f;
    int calls, before_probes;
    setup_h_target(0);
    t = lookup_target(transfer_token);
    calls = dw_calls;
    before_probes = probes;
    CHECK(i2cif_target_state(&fixed_client, transfer_token) == PLAT_I2C_OK &&
          i2cif_target_state(&second_client, transfer_token) == PLAT_I2C_NOT_READY,
          "H State reports scoped admission without attempting to issue bytes");
    i2cif_target_attached(&second_client, transfer_token);
    CHECK(t && !t->attached, "H foreign Attached leaves the mark clear");
    i2cif_target_attached(&fixed_client, transfer_token);
    CHECK(t && t->attached, "H live Attached marks the target");
    i2cif_owner_stop_later(0xA8, finish);
    CHECK(t && !t->attached && i2cif_target_state(&fixed_client, transfer_token) == PLAT_I2C_NOT_READY,
          "H forced loss clears Attached and fences State");
    i2cif_target_attached(&fixed_client, transfer_token);
    CHECK(t && !t->attached && dw_calls == calls && probes == before_probes,
          "H retired Attached is inert and State and Attached perform no transfers");
    i2cif_target_close(&fixed_client, transfer_token);
    i2cif_pump();

    setup_h_target(0);
    t = lookup_target(transfer_token);
    i2cif_target_attached(&fixed_client, transfer_token);
    f = mock_irq_save();
    i2cif_target_close(&fixed_client, transfer_token);
    CHECK(t && t->state == CLOSING && !t->attached, "H Close clears Attached before finalization");
    mock_irq_restore(f);
    i2cif_force_exit();
}

static void check_logical_publication(void)
{
    static const struct i2c_client group[8];
    const struct i2c_bus_if_v2 *v2;
    PLAT_I2C_FLAT_ACQUIRE_REPLY replies[8][4], failed, retired;
    const PLAT_I2C_BUS *retained[8][4];
    PLAT_I2C_TARGET tokens[8][4];
    PLAT_I2C_CANDIDATE candidate;
    PLAT_I2C_TARGET_INFO info;
    unsigned i, j, k, l;
    u16 total;
    u8 complete, fallback;
    int slot;
    CHECK(api->size >= sizeof(*v2), "I complete flat v2 publication");
    if (api->size < sizeof(*v2)) return;
    v2 = (const struct i2c_bus_if_v2 *)api;
    CHECK(v2->logical_acquire && v2->target_inventory && v2->target_open &&
          v2->target_close && v2->target_xfer && v2->target_gpio &&
          v2->target_evaluate && v2->target_poll && v2->target_state &&
          v2->target_attached, "I all suffix slots are populated");
    if (!v2->logical_acquire) return;
    acpi_scanned = 1;
    nscan = MAXACPI;
    memset(scan, 0, sizeof(scan));
    for (i = 0; i < (unsigned)nscan; i++) {
        scan[i].naddr = scan[i].nresource = 4;
        scan[i].speed = 100000;
        for (j = 0; j < 4; j++) {
            scan[i].addr[j] = scan[i].resource[j].addr = 0x30 + i * 4 + j;
            strcpy(scan[i].resource[j].path, "I2C0");
        }
    }
    i2cif_owner_started(0xA8);
    memset(&failed, 0xff, sizeof(failed));
    CHECK(v2->logical_acquire(&group[0], NULL) == PLAT_I2C_ERR &&
          v2->logical_acquire(&group[0], &failed) == PLAT_I2C_NOT_READY &&
          !failed.Size && !failed.Version && !failed.Bus && !failed.Drop,
          "I null reply and unpinned client");
    for (i = 0; i < 8; i++) {
        CHECK(!api->addref(I2C_IF_IMAGE, &group[i]), "I acquire a legacy pin");
        memset(&failed, 0xff, sizeof(failed));
        CHECK(v2->logical_acquire(&group[i], &failed) == PLAT_I2C_NOT_READY &&
              !failed.Size && !failed.Version && !failed.Bus && !failed.Drop,
              "I pinned unregistered client");
        CHECK(!api->register_client(&group[i]), "I register a legacy client");
        for (j = 0; j < 4; j++) {
            CHECK(!v2->logical_acquire(&group[i], &retired) && retired.Bus,
                  "I acquisition with a target to retain after release");
            if (!retired.Bus) return;
            retained[i][j] = retired.Bus;
            CHECK(!retired.Bus->Inventory(retired.Bus, i * 4 + j, &candidate,
                                         &total, &complete, &fallback) &&
                  !retired.Bus->Open(retired.Bus, candidate.Id, &tokens[i][j], &info),
                  "I open a distinct target for each retained binding");
            retired.Bus->Release(retired.Bus);
        }
        for (j = 0; j < 4; j++) {
            PLAT_I2C_FLAT_ACQUIRE_REPLY *r = &replies[i][j];
            CHECK(v2->logical_acquire(&group[i], r) == PLAT_I2C_OK &&
                  r->Size == sizeof(*r) && r->Version == PLAT_I2C_FLAT_ACQUIRE_VERSION &&
                  r->Bus && r->Drop, "I complete acquired reply");
            if (!r->Bus || !r->Drop) return;
            CHECK(r->Bus->Size == sizeof(*r->Bus) &&
                  r->Bus->Version == PLAT_I2C_BUS_VERSION && r->Bus->Release,
                  "I complete logical header and release");
            for (k = 0; k <= i; k++)
                for (l = 0; l < (k == i ? j : 4); l++)
                    CHECK(r->Bus != replies[k][l].Bus, "I distinct concurrent binding identity");
        }
        memset(&failed, 0xff, sizeof(failed));
        CHECK(v2->logical_acquire(&group[i], &failed) == PLAT_I2C_ERR &&
              !failed.Size && !failed.Version && !failed.Bus && !failed.Drop,
              "I fifth live acquisition clears the reply");
    }

    for (i = 0; i < BINDING_SLOTS; i++)
        CHECK(bindings[i].allocated, "I 32 retained targets coexist with 32 live acquisitions");
    for (i = 0; i < 8; i++)
        for (j = 0; j < 4; j++) {
            CHECK(retained[i][j]->State(retained[i][j], tokens[i][j]) == PLAT_I2C_OK,
                  "I all released bindings still serve their own open targets");
            retained[i][j]->Close(retained[i][j], tokens[i][j]);
        }
    for (i = 0; i < 8; i++) {
        const PLAT_I2C_BUS *bus = replies[i][0].Bus;
        PLAT_I2C_TARGET token = 0;
        u32 id;
        CHECK(!bus->Inventory(bus, i * 4, &candidate, &total, &complete, &fallback) &&
              candidate.Id, "I obtain a live snapshot before nonfinal Release");
        id = candidate.Id;
        bus->Reference(bus);
        bus->Release(bus);
        CHECK(!bus->Inventory(bus, i * 4, &candidate, &total, &complete, &fallback) &&
              candidate.Id == id, "I nonfinal Release preserves live Inventory");
        CHECK(!bus->Open(bus, id, &token, &info) && token,
              "I nonfinal Release preserves live Open");
        if (token) bus->Close(bus, token);
        CHECK(v2->logical_acquire(&group[i], &failed) == PLAT_I2C_ERR && !failed.Bus,
              "I nonfinal Release keeps the acquisition counted");
    }
    invalidate_catalog();
    rebuild_catalog(NULL, 0);
    for (i = 0; i < 8; i++) {
        slot = client_index(&group[i]);
        memset(&failed, 0xff, sizeof(failed));
        CHECK(v2->logical_acquire(&group[i], &failed) == PLAT_I2C_ERR &&
              !failed.Size && !failed.Version && !failed.Bus && !failed.Drop,
              "I invalidation preserves the outstanding-acquisition limit");
        replies[i][0].Drop(replies[i][0].Bus);
        CHECK(v2->logical_acquire(&group[i], &replies[i][0]) == PLAT_I2C_OK,
              "I Drop makes room for a new acquisition");
        if (!replies[i][0].Bus) return;
        api->unregister_client(&group[i]);
        CHECK(api->register_client(&group[i]) == I2C_IF_NOT_READY &&
              clients[slot].holds, "I bindings keep the retired registration pinned");
        replies[i][0].Drop(replies[i][0].Bus);
        for (j = 1; j < 4; j++) replies[i][j].Bus->Release(replies[i][j].Bus);
        CHECK(!clients[slot].holds && !api->register_client(&group[i]),
              "I final cleanup permits registration reuse");
        api->release(I2C_IF_IMAGE, &group[i]);
    }
}

static void check_logical_slots(const PLAT_I2C_BUS *bus, PLAT_I2C_TARGET token)
{
    const u8 command[] = {0x42, 0x43};
    u8 data = 0, no_bytes, value;
    u16 used;
    u32 sta = 1;
    int calls = dw_calls, accesses = gpio_accesses;

    transfer_token = token;
    dw_native = dw_loss = 0;
    dw_issue = I2C_ISSUE_ISSUED;
    CHECK(bus->Write(bus, token, command, sizeof(command), &no_bytes) == PLAT_I2C_OK &&
          !no_bytes && dw_calls == calls + 1 && dw_address == 0x2C &&
          dw_written == sizeof(command) && !dw_read,
          "I logical Write reaches the controller with the full write span");
    CHECK(bus->WriteRead(bus, token, command, sizeof(command), &data, 1, &used,
                         &no_bytes) == PLAT_I2C_OK &&
          used == 1 && data == 0xA5 && !no_bytes && dw_calls == calls + 2 &&
          dw_address == 0x2C && dw_written == sizeof(command) && dw_read == 1,
          "I logical WriteRead reaches the controller with both spans");
    calls = dw_calls;
    CHECK(bus->WriteRead(bus, token, NULL, 0, &data, 1, &used, &no_bytes) == PLAT_I2C_ERR &&
          dw_calls == calls, "I logical WriteRead rejects a zero write span before issue");
    CHECK(bus->WriteRead(bus, token, command, sizeof(command), NULL, 0, &used,
                         &no_bytes) == PLAT_I2C_ERR && dw_calls == calls,
          "I logical WriteRead rejects a zero read span before issue");

#ifdef I2CIF_TEST_AML
    CHECK(bus->Evaluate(bus, token, PLAT_I2C_METHOD_STA, &sta) == PLAT_I2C_OK && sta == 0x1F,
          "I logical Evaluate returns the stub _STA value");
#else
    CHECK(bus->Evaluate(bus, token, PLAT_I2C_METHOD_STA, &sta) == PLAT_I2C_UNSUPPORTED && !sta,
          "I logical Evaluate dispatches _STA in the plain build");
#endif
    sta = 1;
    CHECK(bus->Evaluate(bus, token, PLAT_I2C_METHOD_INI + 1, &sta) == PLAT_I2C_ERR && !sta,
          "I logical Evaluate rejects an out-of-range method");

    gpio_level = 0;
    CHECK(bus->Gpio(bus, token, PLAT_I2C_GPIO_RESET_ASSERT, NULL) == PLAT_I2C_OK &&
          gpio_level == 1 && gpio_accesses == accesses + 1 && gpio_access_pin == 1,
          "I logical GPIO set reaches the granted reset pin");
    CHECK(bus->Gpio(bus, token, PLAT_I2C_GPIO_INTERRUPT, &value) == PLAT_I2C_OK &&
          value == 1 && gpio_accesses == accesses + 2 && !gpio_access_pin,
          "I logical GPIO get reaches the granted interrupt pin");

    data = 0;
    CHECK(bus->Poll(bus, token, PLAT_I2C_POLL_START, &data, 1, &used, &no_bytes) == PLAT_I2C_OK &&
          used == 1 && data == 0xA5 && !no_bytes && dw_calls == calls + 1 &&
          dw_address == 0x2C && !dw_written && dw_read == 1 &&
          dw_reserved && !buses[1].reserved,
          "I logical Poll START claims and releases the controller");
    CHECK(bus->Poll(bus, token, PLAT_I2C_POLL_COLLECT, &data, 1, &used, &no_bytes) == PLAT_I2C_IDLE &&
          bus->Poll(bus, token, PLAT_I2C_POLL_DRAIN, NULL, 0, &used, &no_bytes) == PLAT_I2C_IDLE &&
          dw_calls == calls + 1, "I logical Poll COLLECT and DRAIN stay idle");
    transfer_token = 0;
}

static void check_identity_results(const struct i2c_client *client,
                                   const PLAT_I2C_BUS *bus, u32 cookie, u32 id,
                                   int status)
{
    const struct i2c_bus_if_v3 *v3;
    PLAT_ACPI_IDENT out, expect, before;
    u16 total = 0xaaaa;
    u8 complete = 0xaa;

    if (!i2c_bus_if_acpi_valid(api)) return;
    v3 = (const struct i2c_bus_if_v3 *)api;
    memset(&expect, 0, sizeof(expect));
    expect.Size = sizeof(expect);
    expect.Version = PLAT_ACPI_IDENT_VERSION;

    memset(&out, 0xaa, sizeof(out));
    out.Size = sizeof(out) - 1;
    before = out;
    CHECK(v3->acpi_input_nodes(client, 0, &out, &total, &complete) == PLAT_I2C_ERR &&
          v3->acpi_identity(client, NULL, cookie, 0, &out) == PLAT_I2C_ERR &&
          !memcmp(&out, &before, sizeof(out)) && total == 0xaaaa && complete == 0xaa,
          "L short input output leaves every byte unchanged");
    out.Size++;
    before = out;
    CHECK(v3->acpi_input_nodes(client, 0, &out, NULL, &complete) == PLAT_I2C_ERR &&
          v3->acpi_input_nodes(client, 0, &out, &total, NULL) == PLAT_I2C_ERR &&
          v3->acpi_input_nodes(client, 0, NULL, &total, &complete) == PLAT_I2C_ERR &&
          !memcmp(&out, &before, sizeof(out)) && total == 0xaaaa && complete == 0xaa,
          "L null input output leaves every supplied byte unchanged");
    CHECK(v3->acpi_identity(client, bus, 0, id, NULL) == PLAT_I2C_ERR &&
          v3->acpi_identity(client, NULL, cookie, 0x10000, &out) == PLAT_I2C_ERR &&
          v3->acpi_identity(client, bus, cookie, id, &out) == PLAT_I2C_ERR &&
          !memcmp(&out, &before, sizeof(out)), "L invalid identity calls leave output unchanged");
    CHECK(v3->acpi_identity(client, bus, 0, id, &out) == status &&
          !memcmp(&out, &expect, sizeof(out)), "L logical identity status and header");
    out = before;
    CHECK(v3->acpi_identity(client, NULL, 0, 0, &out) == PLAT_I2C_NOT_READY &&
          !memcmp(&out, &expect, sizeof(out)), "L direct Snapshot 0 creates nothing");
}

static void check_logical_edges(void)
{
    const struct i2c_bus_if_v2 *v2 = (const struct i2c_bus_if_v2 *)api;
    static const struct i2c_client probe_client;
    PLAT_I2C_FLAT_ACQUIRE_REPLY a, b, failed;
    PLAT_I2C_BUS *bad;
    struct logical_binding *binding;
    PLAT_I2C_CANDIDATE candidate;
    static const PLAT_I2C_TARGET_INFO empty_info = {0};
    PLAT_I2C_TARGET_INFO info;
    i2c_handle handle;
    PLAT_I2C_TARGET token = 0, rejected = 99;
    u32 candidate_id;
    struct i2c_inventory_entry entry;
    u32 cookies[3] = {0}, evidence, stale;
    u16 total;
    u8 complete, fallback;
    unsigned i, before, outstanding, holds;
    int slot;

    acpi_scanned = 1;
    nscan = 2;
    memset(scan, 0, sizeof(scan));
    scan[0].naddr = scan[0].nresource = 1;
    scan[0].addr[0] = scan[0].resource[0].addr = 0x2C;
    scan[0].speed = 100000;
    strcpy(scan[0].resource[0].path, "I2C0");
    strcpy(scan[0].seg, "TPD0");
    /* Two native rows project to one logical candidate. Falling through the
       Open end check would pass the missing candidate to open_target. */
    scan[1] = scan[0];
    i2cif_owner_started(0xA8);
    handle = api->open_bus(NULL, 0xA8);
    CHECK(!api->addref(I2C_IF_IMAGE, &probe_client) &&
          !api->register_client(&probe_client) && handle,
          "I v1 operations survive failed allocation");
    slot = client_index(&probe_client);
    memset(&failed, 0xff, sizeof(failed));
    CHECK(v2->logical_acquire(&probe_client, &failed) == PLAT_I2C_ERR &&
          !failed.Size && !failed.Version && !failed.Bus && !failed.Drop &&
          !clients[slot].holds, "I allocation failure clears reply and transfers no hold");

    fail_pool = 0;
    i2cif_pool_start();
    CHECK(pool_calls == 6 && pool_bytes <= 7168 && identity_bytes == 12960 &&
          scratch_bytes == ACPI_IDENT_SCRATCH_BYTES && bindings,
          "I one bounded allocation per start attempt");
    if (!bindings) return;
    for (i = 0; i < pool_bytes; i++)
        if (((const u8 *)bindings)[i]) break;
    CHECK(i == pool_bytes, "I provider zeroes the full pool");
    for (i = 0; i < BINDING_SLOTS; i++) bindings[i].allocated = 1;
    memset(&failed, 0xff, sizeof(failed));
    CHECK(v2->logical_acquire(&probe_client, &failed) == PLAT_I2C_ERR &&
          !failed.Size && !failed.Version && !failed.Bus && !failed.Drop &&
          !clients[slot].holds, "I exhausted pool clears reply and transfers no hold");
    memset(bindings, 0, pool_bytes);

    for (i = 0; i < ARRAY_SIZE(cookies); i++)
        CHECK(!v2->target_inventory(&probe_client, &cookies[i], 0, &entry, &evidence,
                                    &total, &complete, &fallback), "I direct snapshot");
    CHECK(!v2->logical_acquire(&probe_client, &a) && a.Bus && a.Drop,
          "I fourth mixed snapshot");
    if (!a.Bus || !a.Drop) return;
    CHECK(v2->logical_acquire(&probe_client, &failed) == PLAT_I2C_ERR &&
          !failed.Bus, "I logical acquisition shares the direct snapshot quota");
    stale = 0;
    CHECK(v2->target_inventory(&probe_client, &stale, 0, &entry, &evidence,
                              &total, &complete, &fallback) == PLAT_I2C_ERR &&
          !stale && !total, "I direct acquisition shares the logical snapshot quota");

    binding = find_binding(a.Bus);
    stale = binding->cookie;
    CHECK(v2->target_inventory(&probe_client, &stale, 0, &entry, &evidence,
                               &total, &complete, &fallback) == PLAT_I2C_NOT_READY && !stale,
          "I direct Inventory rejects a logical cookie and clears it");
    CHECK(v2->target_inventory(&probe_client, &cookies[0], 0, &entry, &evidence,
                               &total, &complete, &fallback) == PLAT_I2C_OK,
          "I native snapshot supplies the matching entry for direct Open");
    before = preparations;
    test_prepare = record_preparation;
    CHECK(v2->target_open(&probe_client, handle, &entry, binding->cookie + 1, 0x2C,
                         PLAT_I2C_SPEED_STANDARD, &rejected, &info) == PLAT_I2C_NOT_READY &&
          !rejected && preparations == before,
          "I direct Open rejects logical evidence before preparation");
    test_prepare = NULL;
    if (rejected) v2->target_close(&probe_client, rejected);
    stale = binding->cookie;
    CHECK(v2->target_inventory(&probe_client, &stale, 0, NULL, NULL, NULL, NULL, NULL) ==
              PLAT_I2C_NOT_READY && !stale, "I direct retire rejects a logical cookie");
    CHECK(a.Bus->Inventory(a.Bus, 0, &candidate, &total, &complete, &fallback) == PLAT_I2C_OK,
          "I direct retire leaves the logical snapshot live");

    bad = &binding->bus;
    bad->Size = 0;
    bad->Release = NULL;
    CHECK(!PlatI2cBusValid(a.Bus, sizeof(*a.Bus)), "I consumer rejects malformed table");
    a.Drop(a.Bus);
    CHECK(!clients[slot].holds && !find_binding(a.Bus),
          "I verified Drop retires malformed table by address");
    CHECK(!v2->logical_acquire(&probe_client, &a) &&
          PlatI2cBusValid(a.Bus, sizeof(*a.Bus)), "I Drop frees mixed quota");
    if (!a.Bus) return;
    binding = find_binding(a.Bus);
    CHECK(a.Bus->Inventory(a.Bus, 0, &candidate, &total, &complete, &fallback) == PLAT_I2C_OK &&
          total == 1 && binding_snapshot(binding)->total == 2,
          "I logical Inventory projects two native rows to one candidate");
    candidate_id = candidate.Id;
    check_identity_results(&client, a.Bus, cookies[0], candidate_id, PLAT_I2C_NOT_READY);
    check_identity_results(&probe_client, a.Bus, cookies[0],
                           candidate_id + 1, PLAT_I2C_NOT_READY);
    CHECK(a.Bus->Inventory(a.Bus, total, &candidate, &total, &complete, &fallback) ==
              PLAT_I2C_NO_TARGET && !candidate.Id && total == 1,
          "I logical Inventory reports end at Total");
    memset(&info, 0xFF, sizeof(info));
    rejected = 99;
    CHECK(a.Bus->Open(a.Bus, candidate_id + total, &rejected, &info) == PLAT_I2C_NOT_READY &&
          !rejected && !memcmp(&info, &empty_info, sizeof(info)),
          "I logical Open rejects first plus Total and clears its outputs");

    gpio_mode = 0;
#ifdef I2CIF_TEST_AML
    method_allowed = PLAT_I2C_CAP_STA;
    method_denied = 0;
    method_result = I2C_METHOD_OK;
#endif
    CHECK(!a.Bus->Open(a.Bus, candidate_id, &token, &info) && token,
          "I target opens from logical inventory");
    if (token) check_logical_slots(a.Bus, token);
    gpio_mode = -1;
    a.Bus->Release(a.Bus);
    CHECK(a.Bus->State(a.Bus, token) == PLAT_I2C_OK &&
          a.Bus->Inventory(a.Bus, 0, &candidate, &total, &complete, &fallback) ==
              PLAT_I2C_NOT_READY && !candidate.Id && !total && !complete && !fallback,
          "I released table retains target but retires inventory");
    check_identity_results(&probe_client, a.Bus, cookies[0], candidate_id,
                           PLAT_I2C_NOT_READY);
    a.Bus->Reference(a.Bus);
    outstanding = 0;
    for (i = 0; i < BINDING_SLOTS; i++)
        if (bindings[i].allocated && bindings[i].client == slot && bindings[i].refs)
            outstanding++;
    CHECK(!binding->refs && binding->targets == 1 && !outstanding,
          "I Reference after final Release leaves refs and outstanding count at zero");
    CHECK(!v2->logical_acquire(&probe_client, &b) && b.Bus != a.Bus,
          "I released binding is not reused while its target stays open");
    if (!b.Bus) return;
    CHECK(b.Bus->State(b.Bus, token) == PLAT_I2C_NOT_READY,
          "I foreign logical token is refused");
    CHECK(!b.Bus->Inventory(b.Bus, 0, &candidate, &total, &complete, &fallback),
          "I obtain a candidate ID before invalidation");
    candidate_id = candidate.Id;
    stale = cookies[0];
    invalidate_catalog();
    rebuild_catalog(NULL, 0);
    check_identity_results(&probe_client, b.Bus, cookies[0], candidate_id,
                           PLAT_I2C_NOT_READY);
    CHECK(v2->target_inventory(&probe_client, &stale, 0, &entry, &evidence,
                               &total, &complete, &fallback) == PLAT_I2C_NOT_READY &&
          !stale && !evidence, "I stale direct cookie is refused");
    CHECK(b.Bus->Open(b.Bus, candidate_id, &rejected, &info) == PLAT_I2C_NOT_READY &&
          !rejected, "I invalidated logical binding cannot open targets");
    api->unregister_client(&probe_client);
    b.Drop(b.Bus);
    CHECK(api->register_client(&probe_client) == I2C_IF_NOT_READY,
          "I released binding target blocks re-registration");
    holds = clients[slot].holds;
    a.Bus->Close(a.Bus, token);
    CHECK(!binding->allocated && clients[slot].holds + 2 == holds,
          "I Close frees the released binding and drops both holds");
    CHECK(!api->register_client(&probe_client) &&
          !v2->logical_acquire(&probe_client, &b) &&
          b.Bus->State(b.Bus, token) == PLAT_I2C_NOT_READY,
          "I closed logical token stays stale after registration reuse");
    if (b.Bus) b.Bus->Release(b.Bus);
    api->release(I2C_IF_IMAGE, &probe_client);
    i2cif_force_exit();
}

#if PLAT_ACPI_IDENT_ENABLED
static void identity_result(PLAT_ACPI_IDENT *out)
{
    memset(out, 0xff, sizeof(*out));
    out->Size = sizeof(*out);
}

static void identity_expect_empty(const PLAT_ACPI_IDENT *out, u32 kind, u32 flags)
{
    PLAT_ACPI_IDENT expected;
    memset(&expected, 0, sizeof(expected));
    expected.Size = sizeof(expected);
    expected.Version = PLAT_ACPI_IDENT_VERSION;
    expected.Kind = kind;
    expected.Flags = flags;
    CHECK(!memcmp(out, &expected, sizeof(expected)),
          "L undefined fields and padding are zero");
}

static void check_identity_bound(void)
{
    static struct catalog bank;
    struct candidate_row *row = &bank.rows[0];
    struct acpi_hidi2c *d = &bank.firmware[0].device;
    PLAT_ACPI_IDENT out;
    char source[sizeof(d->resource[0].path)];

    memset(&out, 0, sizeof(out));
    out.Flags = PLAT_ACPI_NO_NODE | PLAT_ACPI_CONTROLLER_AMBIGUOUS;
    identity_bound(&out, "\\_SB.PCI0.I2C1");
    CHECK(out.Flags == PLAT_ACPI_CONTROLLER && !strcmp(out.ControllerPath, "_SB_.PCI0.I2C1"),
          "L an absolute source names the bound controller");
    identity_bound(&out, "I2C1");
    CHECK(!out.Flags && !out.ControllerPath[0], "L a relative source names none");
    identity_bound(&out, "\\_SB.");
    CHECK(!out.ControllerPath[0], "L a trailing dot names none");
    identity_bound(&out, "\\1BAD.I2C0");
    CHECK(!out.ControllerPath[0], "L a leading digit names none");
    identity_bound(&out, "\\_SB.I2-0");
    CHECK(!out.ControllerPath[0], "L a character no name holds names none");

    d->nresource = 2;
    d->resource[0].addr = 0x2c;
    strcpy(d->resource[0].path, "\\I2C0");
    d->resource[1].addr = 0x31;
    strcpy(d->resource[1].path, "\\I2C1");
    row->resources = 3;
    memset(source, 0, sizeof(source));
    row_source(source, &bank, row, 0x31);
    CHECK(!strcmp(source, "\\I2C1"), "L an address takes its own source");
    memset(source, 0, sizeof(source));
    row_source(source, &bank, row, 0);
    CHECK(!source[0], "L a row with two controllers names none");
    strcpy(d->resource[0].path, "\\_SB.I2C1");
    strcpy(d->resource[1].path, "\\_SB_.I2C1");
    row_source(source, &bank, row, 0);
    CHECK(!strcmp(source, "\\_SB.I2C1"), "L two spellings of one path agree");
}

static void check_identity_dropped_routes(void)
{
    static const struct i2c_client client;
    static u8 aml[8192];
    const struct i2c_bus_if_v3 *v3 = (const struct i2c_bus_if_v3 *)api;
    PLAT_ACPI_NODE out;
    struct acpi_ident_node positions[MAXACPI];
    struct i2c_inventory_entry row;
    FILE *f = fopen("ident-drop.bin", "rb");
    u32 rates[MAXACPI][4], snapshot = 0, evidence;
    u16 total;
    u8 complete, fallback;
    unsigned i, matched = 0;
    if (!f) {
        CHECK(0, "L fixture for dropped routes");
        return;
    }
    i2cif_image_ready();
    acpi_naml = 1;
    acpi_aml_tab[0] = aml;
    acpi_aml_len[0] = fread(aml, 1, sizeof(aml), f);
    fclose(f);
    nscan = acpi_hid_i2c_discover_ident(scan, MAXACPI, rates, positions);
    CHECK(nscan >= 4 && scan[2].incomplete && scan[3].incomplete,
          "L legacy discovery drops the long resource and the fifth distinct resource");
    if (nscan < 4) return;
    i2cif_pool_start();
    i2cif_identity_join(positions, nscan, identity_indexes);
    use_identity_indexes = acpi_scanned = 1;
    buses[1].live = buses[2].live = 1;
    i2cif_owner_started(0xA8);
    i2cif_owner_started(0xA9);
    CHECK(!api->addref(I2C_IF_IMAGE, &client) && !api->register_client(&client),
          "L dropped route input client");
    for (i = 0; i < 4; i++) {
        identity_result(&out);
        CHECK(!v3->acpi_input_nodes(&client, i, &out, &total, &complete) &&
              total == 4 && complete && out.Kind == PLAT_ACPI_NODE_HIDI2C,
              "L input list includes all four HID nodes");
        CHECK(out.Flags & PLAT_ACPI_CONTROLLER, "L first resolved controller on input node");
        if (i == 2) {
            CHECK(out.Flags & PLAT_ACPI_CONTROLLER_TRUNCATED &&
                  strlen(out.ControllerPath) == 124, "L dropped long resource has a cut controller");
        } else {
            CHECK(!strcmp(out.ControllerPath, i == 1 ? "I2C1" : "I2C0"),
                  "L controller order, including first unresolved route");
            CHECK(!!(out.Flags & PLAT_ACPI_CONTROLLER_AMBIGUOUS) == (i < 2),
                  "L ambiguity follows full route identities");
        }
    }
    for (i = 0; !v3->v2.target_inventory(&client, &snapshot, i, &row, &evidence,
                                         &total, &complete, &fallback); i++) {
        CHECK(strcmp(row.device.seg, "TPD0") && strcmp(row.device.seg, "TPF0"),
              "L incomplete records never reach the inventory");
        if (strcmp(row.device.seg, "TPA0")) continue;
        identity_result(&out);
        CHECK(!v3->acpi_identity(&client, NULL, snapshot, i, &out) &&
              /* Each row names the controller it is bound through. The firmware
                 entry itself has no single owner to tell them apart by. */
              /* The rows follow the descriptors: the first controller first. */
              !strcmp(out.ControllerPath, matched ? "I2C1" : "I2C0") &&
              (out.Flags & (PLAT_ACPI_CONTROLLER | PLAT_ACPI_CONTROLLER_AMBIGUOUS)) ==
              PLAT_ACPI_CONTROLLER,
              "L two resolvable controllers on retained row");
        matched++;
    }
    CHECK(matched == 2, "L retained firmware row reaches both controllers");
    api->unregister_client(&client);
    api->release(I2C_IF_IMAGE, &client);
    i2cif_force_exit();
}

static void check_identity_join(void)
{
    static const struct i2c_client owner, peer;
    static u8 aml[8192];
    const struct i2c_bus_if_v3 *v3 = (const struct i2c_bus_if_v3 *)api;
    PLAT_ACPI_IDENT out, first;
    PLAT_I2C_FLAT_ACQUIRE_REPLY a, b;
    PLAT_I2C_CANDIDATE candidate;
    struct acpi_ident_node positions[MAXACPI], saved;
    struct acpi_hidi2c saved_scan;
    struct i2c_inventory_entry inventory;
    u32 rates[MAXACPI][4], snapshot = 0, fresh = 0, evidence, first_id;
    u16 total;
    u8 complete, fallback;
    unsigned i;
    int index = -1, new_index = -1, tried = 0;
    FILE *f;

    i2cif_image_ready();
    fail_identity_pool = 1;
    i2cif_pool_start();
    CHECK(bindings && !identities, "L the second allocation can fail independently");
    buses[1].live = 1;
    i2cif_owner_started(0xA8);
    CHECK(!api->addref(I2C_IF_IMAGE, &owner) && !api->register_client(&owner) &&
          !v3->v2.logical_acquire(&owner, &a), "L logical acquisition survives allocation failure");
    identity_result(&out);
    CHECK(v3->acpi_input_nodes(&owner, 0, &out, &total, &complete) == PLAT_I2C_UNSUPPORTED &&
          !total && !complete, "L input allocation failure initializes all outputs");
    identity_expect_empty(&out, 0, 0);
    identity_result(&out);
    CHECK(v3->acpi_identity(&owner, NULL, 0, 0, &out) == PLAT_I2C_NOT_READY &&
          v3->acpi_identity(&owner, NULL, 1, 0, &out) == PLAT_I2C_NOT_READY,
          "L zero and unissued snapshots take precedence over allocation failure");
    CHECK(!v3->v2.target_inventory(&owner, &snapshot, 0, &inventory, &evidence,
                                   &total, &complete, &fallback) && snapshot &&
          v3->acpi_identity(&owner, NULL, snapshot, 0, &out) == PLAT_I2C_UNSUPPORTED,
          "L allocation failure on a live direct scope");
    CHECK(v3->acpi_identity(&owner, NULL, snapshot, total, &out) == PLAT_I2C_UNSUPPORTED,
          "L allocation failure on a live direct scope at END");
    identity_expect_empty(&out, 0, 0);
    CHECK(!a.Bus->Inventory(a.Bus, 0, &candidate, &total, &complete, &fallback) &&
          v3->acpi_identity(&owner, a.Bus, 0, candidate.Id, &out) == PLAT_I2C_UNSUPPORTED,
          "L allocation failure on a live listed logical scope");
    identity_expect_empty(&out, 0, 0);
    CHECK(!api->addref(I2C_IF_IMAGE, &peer) && !api->register_client(&peer) &&
          v3->acpi_identity(&peer, NULL, snapshot, 0, &out) == PLAT_I2C_NOT_READY &&
          v3->acpi_identity(&peer, a.Bus, 0, candidate.Id, &out) == PLAT_I2C_NOT_READY,
          "L foreign scopes take precedence over allocation failure");
    api->unregister_client(&peer);
    api->release(I2C_IF_IMAGE, &peer);
    fresh = snapshot;
    v3->v2.target_inventory(&owner, &snapshot, 0, NULL, NULL, NULL, NULL, NULL);
    a.Drop(a.Bus);
    CHECK(v3->acpi_identity(&owner, NULL, fresh, 0, &out) == PLAT_I2C_NOT_READY &&
          v3->acpi_identity(&owner, a.Bus, 0, candidate.Id, &out) == PLAT_I2C_NOT_READY,
          "L stale scopes take precedence over allocation failure");
    snapshot = fresh = 0;
    api->unregister_client(&owner);
    api->release(I2C_IF_IMAGE, &owner);
    kfree(bindings);
    i2cif_pool_stop();
    fail_identity_pool = 0;

    f = fopen("ident-join.bin", "rb");
    CHECK(f != NULL, "L fixture for the firmware-to-catalog join");
    if (!f) return;
    acpi_naml = 1;
    root_xsdt = 0;
    acpi_aml_tab[0] = aml;
    acpi_aml_len[0] = fread(aml, 1, sizeof(aml), f);
    fclose(f);
    acpi_scanned = 1;
    nscan = acpi_hid_i2c_discover_ident(scan, MAXACPI, rates, positions);
    CHECK(nscan >= 2 && !strcmp(scan[0].seg, "TPA0") && !strcmp(scan[1].seg, "TPB0"),
          "L the legacy walk drops the deep leading node");
    if (nscan < 2) return;
    i2cif_pool_start();
    i2cif_identity_join(positions, nscan, identity_indexes);
    use_identity_indexes = 1;
    CHECK(identity_indexes[0] == 1 && identity_indexes[1] == 2,
          "L the join uses the operator offset, after a deep node");
    buses[2].live = 1;
    i2cif_owner_started(0xA8);
    i2cif_owner_started(0xA9);
    CHECK(!api->addref(I2C_IF_IMAGE, &owner) && !api->register_client(&owner) &&
          !api->addref(I2C_IF_IMAGE, &peer) && !api->register_client(&peer),
          "L snapshot clients are pinned and registered");

    identity_result(&out);
    CHECK(!v3->acpi_input_nodes(&owner, 0, &out, &total, &complete) &&
          total == 3 && complete && out.Kind == PLAT_ACPI_NODE_HIDI2C &&
          out.Flags & PLAT_ACPI_PATH_TRUNCATED, "L input nodes include the deep leading pad");

    CHECK(!v3->v2.target_inventory(&owner, &snapshot, 0, &inventory, &evidence,
                                   &total, &complete, &fallback), "L direct snapshot");
    for (i = 0; i < total; i++) {
        if (v3->v2.target_inventory(&owner, &snapshot, i, &inventory, &evidence,
                                    &total, &complete, &fallback)) break;
        if (!strcmp(inventory.device.seg, "TPA0")) index = i;
        if (inventory.probed) {
            identity_result(&out);
            CHECK(!v3->acpi_identity(&owner, NULL, snapshot, i, &out), "L probed row");
            identity_expect_empty(&out, 0, PLAT_ACPI_NO_NODE);
        }
    }
    identity_result(&out);
    CHECK(v3->acpi_identity(&owner, NULL, snapshot, total, &out) == PLAT_I2C_NO_TARGET,
          "L end of direct inventory");
    identity_expect_empty(&out, 0, 0);
    identity_result(&out);
    CHECK(v3->acpi_identity(&peer, NULL, snapshot, 0, &out) == PLAT_I2C_NOT_READY,
          "L foreign cookie");
    identity_expect_empty(&out, 0, 0);
    CHECK(index >= 0, "L retained row has a native index");
    if (index < 0) goto release;
    identity_result(&first);
    CHECK(!v3->acpi_identity(&owner, NULL, snapshot, index, &first) &&
          !strcmp(first.Hid, "ELAN0501") && !strcmp(first.Path, "TPA0") &&
          !strcmp(first.ControllerPath, "I2C0"), "L direct identity is joined to its firmware node");

    CHECK(!v3->v2.logical_acquire(&owner, &a) && a.Bus,
          "L logical snapshot on the original catalog");
    if (!a.Bus) goto release;
    first_id = find_binding(a.Bus)->first;
    identity_result(&out);
    CHECK(v3->acpi_identity(&owner, a.Bus, 0, first_id, &out) == PLAT_I2C_NOT_READY,
          "L in-range but unlisted candidate");
    identity_expect_empty(&out, 0, 0);
    for (i = 0; !a.Bus->Inventory(a.Bus, i, &candidate, &total, &complete, &fallback); i++) {
        if (candidate.Address != 0x2c && candidate.Address != 0x31) continue;
        tried++;
        identity_result(&out);
        CHECK(!v3->acpi_identity(&owner, a.Bus, 0, candidate.Id, &out) &&
              !memcmp(&first, &out, sizeof(out)), "L multiple projections share one identity");
        first_id = candidate.Id;
    }
    CHECK(tried == 2, "L two projected addresses were listed");
    identity_result(&out);
    {
        PLAT_ACPI_IDENT untouched;
        memcpy(&untouched, &out, sizeof(out));
        CHECK(v3->acpi_identity(&owner, a.Bus, snapshot, first_id, &out) == PLAT_I2C_ERR &&
              !memcmp(&out, &untouched, sizeof(out)),
              "L held binding with listed key and nonzero snapshot leaves output unchanged");
    }

    CHECK(i2cif_owner_suspended(0xA8, 1, finish), "L suspend invalidates both snapshots");
    saved = positions[0];
    positions[0] = positions[1];
    positions[1] = saved;
    saved_scan = scan[0];
    scan[0] = scan[1];
    scan[1] = saved_scan;
    /* A later unmatched firmware row gets FF, including when a bank is reused. */
    scan[2] = scan[1];
    scan[2].nresource = scan[2].naddr = 1;
    scan[2].resource[0].addr = scan[2].addr[0] = 0x33;
    memset(&positions[2], 0xff, sizeof(positions[2]));
    nscan = 3;
    i2cif_identity_join(positions, nscan, identity_indexes);
    CHECK(identity_indexes[1] == 1 && identity_indexes[2] == 0xff,
          "L rediscovery joins a different ordinal and explicitly marks an unmatched record");
    buses[1].live = 1;
    i2cif_owner_started(0xA8);
    identity_result(&out);
    CHECK(v3->acpi_identity(&owner, NULL, snapshot, index, &out) == PLAT_I2C_NOT_READY &&
          v3->acpi_identity(&owner, a.Bus, 0, first_id, &out) == PLAT_I2C_NOT_READY,
          "L pre-restart cookie and held logical binding stay invalid");
    identity_expect_empty(&out, 0, 0);

    CHECK(!v3->v2.target_inventory(&owner, &fresh, 0, &inventory, &evidence,
                                   &total, &complete, &fallback), "L fresh native snapshot");
    for (i = 0; i < total; i++) {
        if (v3->v2.target_inventory(&owner, &fresh, i, &inventory, &evidence,
                                    &total, &complete, &fallback)) break;
        identity_result(&out);
        CHECK(!v3->acpi_identity(&owner, NULL, fresh, i, &out), "L fresh native identity");
        if (inventory.device.addr[0] == 0x33)
            /* No node was collected; the bound route still names one. */
            CHECK(out.Kind == PLAT_ACPI_NODE_HIDI2C && out.Flags == PLAT_ACPI_CONTROLLER &&
                  !strcmp(out.ControllerPath, "I2C0") && !out.Path[0],
                  "L a row without a node names its bound controller");
        else if (!strcmp(inventory.device.seg, "TPA0")) {
            new_index = i;
            CHECK(!memcmp(&first, &out, sizeof(out)), "L native facts survive rediscovery");
        }
    }
    CHECK(new_index >= 0 && new_index != index, "L native inventory index changed");
    CHECK(catalogs[active_catalog].identity[7] == 0xff, "L unused bank index is FF");
    CHECK(!v3->v2.logical_acquire(&owner, &b) && b.Bus, "L fresh logical snapshot");
    if (b.Bus) {
        int found = 0;
        for (i = 0; !b.Bus->Inventory(b.Bus, i, &candidate, &total, &complete, &fallback); i++) {
            if (candidate.Address == 0x2c) {
                identity_result(&out);
                CHECK(!v3->acpi_identity(&owner, b.Bus, 0, candidate.Id, &out) &&
                      !memcmp(&first, &out, sizeof(out)), "L logical facts survive rediscovery");
                found = 1;
                break;
            }
        }
        CHECK(found, "L fresh logical inventory contains the 0x2C firmware candidate");
        b.Drop(b.Bus);
    }
    a.Drop(a.Bus);
release:
    api->unregister_client(&peer);
    api->release(I2C_IF_IMAGE, &peer);
    api->unregister_client(&owner);
    api->release(I2C_IF_IMAGE, &owner);
    i2cif_force_exit();
}
#endif

/* Stop the pool first, since the stop releases a scan scratch that was
   never used, then free what the host pool would have reclaimed. */
static void stop_test_pool(void)
{
    void *pool = bindings;
#if PLAT_ACPI_IDENT_ENABLED
    void *identity = identities;
#endif
    i2cif_pool_stop();
    kfree(pool);
#if PLAT_ACPI_IDENT_ENABLED
    kfree(identity);
#endif
}

int main(void)
{
    i2c_handle stale;
    api = i2cif_get();
    CHECK(api->size == sizeof(struct i2c_bus_if_v3),
          "L provider publishes a 92-byte interface");
    CHECK(sizeof(*api) == 44 && api->size >= sizeof(*api) && api->version == 1,
          "I legacy client uses the unchanged prefix");
    CHECK(!api->open_bus(NULL, 0xA8), "unstarted owner cannot be opened");
    i2cif_owner_started(I2C_OWN_NONE);
    i2cif_owner_started(0xA8);
    start_during_attach = 1;
    CHECK(!api->addref(I2C_IF_IMAGE, &client) && !api->register_client(&client),
          "client holds the image and registers");
    CHECK(nattach == 3 && attaches[0] == I2C_OWN_NONE && attaches[1] == 0xA8 &&
          attaches[2] == 0xA9, "already-started owners replay once in order before queued arrival");
    CHECK(api->open_bus("I2CF", 0) && i2cif_image_busy(), "firmware path and image hold");
    handle = api->open_bus("I2C0", 0);
    CHECK(handle && handle == api->open_bus(NULL, 0xA8), "path and BDF identify the same bus");
    CHECK(!api->addref(0xA8, &client) && i2cif_can_stop(0xA8), "detach client never vetoes");
    CHECK(!api->addref(I2C_IF_IMAGE, &fixed_client) && !api->register_client(&fixed_client) &&
          !api->addref(0xA8, &fixed_client), "no-detach client holds only one owner");
    CHECK(!i2cif_can_stop(0xA8) && i2cif_can_stop(0xA9) && i2cif_can_stop(I2C_OWN_NONE) &&
          i2cif_can_stop(0xBB) && !detaches, "CAN_STOP and CAN_REMOVE only veto the held owner");
    api->release(I2C_IF_IMAGE, &fixed_client);
    CHECK(i2cif_can_stop(0xA8), "release unregisters and clears owner veto");
    check_inventory();

    CHECK(i2cif_owner_suspended(0xA8, 1, finish) && suspended == 1,
          "suspend callback before power retirement");
    CHECK(api->xfer(handle, 0x15, NULL, 0, NULL, 0) == I2C_IF_NOT_READY,
          "suspended owner rejects transfer");
    i2cif_owner_started(0xA8);
    CHECK(resumed == 1 && nattach == 3, "resume preserves the attachment and handle");

    CHECK(i2cif_owner_stopping(0xA8, 1, finish) && !waited && detaches == 1 && detach_hw && finish_hw,
          "a synchronous stop calls detach and retires with hardware access");
    stale = handle;
    CHECK(api->xfer(stale, 0x15, NULL, 0, NULL, 0) == I2C_IF_NOT_READY,
          "handle is invalid after detach");
    i2cif_owner_started(0xA8);
    handle = api->open_bus(NULL, 0xA8);
    CHECK(handle != stale && api->xfer(stale, 0x15, NULL, 0, NULL, 0) == I2C_IF_NOT_READY,
          "a new attachment cannot revive a stale handle");

    interrupt_stop = 2;
    CHECK(!api->xfer(handle, 0x15, NULL, 0, NULL, 0) && waited == I2C_IF_DRAIN_MS &&
          i2cif_drain_timeouts() == 1 && finishes == 2 && detach_hw &&
          i2cif_stop_pending(0xA8), "bounded drain leaves hardware intact until the transfer returns");
    CHECK(!api->addref(I2C_IF_IMAGE, &fixed_client) && !api->register_client(&fixed_client) &&
          finishes == 3 && !finish_hw && detaches == 2 && !i2cif_stop_pending(0xA8),
          "registration drains pending teardown in software before replay");
    api->release(I2C_IF_IMAGE, &fixed_client);

    i2cif_owner_started(0xA8);
    handle = api->open_bus(NULL, 0xA8);
    interrupt_stop = 1;
    CHECK(!api->xfer(handle, 0x15, NULL, 0, NULL, 0) && finishes == 3,
          "real admission is atomic with a reentrant close");
    i2cif_pump();
    CHECK(finishes == 4 && detaches == 3 && i2cif_drain_timeouts() == 1,
          "interrupt stop drains without waiting in the interrupt");

    api->unregister_client(&client);
    nattach = 0;
    unregister_in_attach = 1;
    CHECK(!api->register_client(&client) && nattach == 1,
          "unregister in attach prevents further replay callbacks");
    i2cif_owner_started(0xA8);
    CHECK(i2cif_owner_stopping(0xA8, 0, finish) && nattach == 1 && detaches == 3,
          "no callbacks after unregister returns");
    unregister_in_attach = 0;
    CHECK(!api->register_client(&client) && i2cif_shutdown(NULL) &&
          shutdowns == 1 && detaches == 5, "shutdown notifies before detaching remaining owners");
    api->release(I2C_IF_IMAGE, &client);
    CHECK(!i2cif_image_busy(), "last image reference permits unload");

    nattach = detaches = 0;
    i2cif_owner_started(I2C_OWN_NONE);
    i2cif_owner_started(0xA9);
    stop_during_attach = 1;
    CHECK(!api->addref(I2C_IF_IMAGE, &client) && !api->register_client(&client) &&
          nattach == 2 && attaches[1] == 0xA9 && detaches == 1,
          "queued stop follows exactly one replay attach for its owner");
    CHECK(i2cif_force_exit() && shutdowns == 2 && detaches == 2 &&
          !i2cif_image_busy(), "forced exit detaches and drops registered clients");
    i2cif_owner_started(0xA8);
    CHECK(!api->addref(I2C_IF_IMAGE, &queue_client) && !api->register_client(&queue_client) &&
          !i2cif_owner_present(0xA8) && !i2cif_stop_pending(0xA8) && finish_hw,
          "the reserved orderly stop retires the controller after replay");
    i2cif_force_exit();
    check_deferred_teardown();
    catalog_dirty = 1;
    intree_hold = 1;
    i2cif_pump();
    CHECK(catalog_dirty, "empty pump leaves catalog dirty during in-tree writes");
    intree_hold = 0;
    i2cif_pump();
    CHECK(!catalog_dirty, "pump rebuilds the catalog after the in-tree hold");
    check_exit_while_held();
    check_dispatch_while_held();
    check_critical_exit_while_held();
    check_legacy_publication_during_teardown();
    check_deferred_revocation_when_full();
    check_shutdown_with_lost_stop();
    check_stop_revoked_at_dispatch();
    check_lost_stop_blocks_exit();
    check_start_revoked_at_dispatch();
    check_targets();
    check_masked_close();
    check_owner_reuse();
    check_nested_close(0);
    check_nested_close(1);
    check_inventory_limits();
    check_cross_client_restart();
    check_alternate_routes();
    check_cached_bound_address();
    check_lost_prepare();
    check_replay_open();
    check_target_transfer();
    check_target_drain();
    check_callback_transfer(0, 0);
    check_callback_transfer(1, 0);
    check_callback_transfer(0, 1);
    check_gpio_entry();
    check_review_admission();
    check_review_catalog();
    check_review_windows();
    check_h_evaluate();
    check_h_poll();
#ifdef I2C_TARGET_GPIO_G
    check_h_suffix_sweeps();
#endif
    check_h_state_attached();
    fail_pool = 1;
    i2cif_pool_start();
    check_logical_edges();
    check_logical_publication();
    stop_test_pool();
#if PLAT_ACPI_IDENT_ENABLED
    check_identity_bound();
    check_identity_join();
    stop_test_pool();
    check_identity_dropped_routes();
    stop_test_pool();
#endif
    printf("Start-time payloads: bindings %lu, identity %lu, scan scratch %lu bytes\n",
           pool_bytes, identity_bytes, scratch_bytes);
    printf("Private sizes (bytes): registration %u, owner %u, snapshot %u, row %u, bank %u, target %u\n",
           (unsigned)sizeof(struct client_slot), (unsigned)sizeof(struct owner),
           (unsigned)sizeof(struct snapshot), (unsigned)sizeof(struct candidate_row),
           (unsigned)sizeof(struct catalog), (unsigned)sizeof(struct target_slot));
    printf("i2cif_test: %s\n", fails ? "failed" : "ok");
    return fails != 0;
}
