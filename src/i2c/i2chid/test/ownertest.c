/* Exercise the shipped I2C module and both report engines with fake buses. */
#include "tp.h"
#undef ACPI_H
#undef I2CBUS_H
#include "../../../core/i2cbus.h"

struct i2cbus {
    u32 owner;
    int addr, live, opens, off, sleep, reads, pending, buttons, dx, revoked;
};

static struct i2cbus model[] = {
    {0xA8, 0x2C}, {0xA9, 0x15}, {0xAA, 0x15}
};
static u8 touch_rd[1024];
static int touch_len, uncertain, missing_bar, firmware_only, fail_allocation, allocations;
static int fail_command, no_reset_answer;
static int non_input, busy_input, legacy_firmware, missing_legacy;
static int transfer_index, hook_index, transfer_attempts, late_completion;
static void (*during_transfer)(int addr, const u8 *w, const u8 *r, int wn, int rn);

static void revoke_model(u32 owner)
{
    int i;
    for (i = 0; i < (int)ARRAY_SIZE(model); i++)
        if (model[i].live && model[i].owner == owner) model[i].revoked = 1;
}

static void *probe_alloc(u32 size)
{
    void *p;
    if (fail_allocation && !--fail_allocation) return NULL;
    p = kmalloc(size);
    if (p) allocations++;
    return p;
}

static void (*before_free)(void);

static void probe_free(void *p)
{
    if (before_free) {
        void (*callback)(void) = before_free;
        before_free = NULL;
        callback();
    }
    if (p) allocations--;
    kfree(p);
}
static const u8 mouse_rd[] = {
    5, 1, 9, 2, 0xA1, 1, 9, 1, 0xA1, 0,
    5, 9, 0x19, 1, 0x29, 2, 0x15, 0, 0x25, 1, 0x75, 1, 0x95, 2, 0x81, 2,
    0x75, 6, 0x95, 1, 0x81, 3,
    5, 1, 9, 0x30, 9, 0x31, 0x15, 0x81, 0x25, 0x7F, 0x75, 8, 0x95, 2, 0x81, 6, 0xC0, 0xC0
};

int acpi_hid_i2c(struct acpi_hidi2c *out, int max)
{
    if (!legacy_firmware || max < 2) return 0;
    memset(out, 0, 2 * sizeof(*out));
    strcpy(out[0].bus, "\\_SB.FWI0");
    strcpy(out[1].bus, "\\_SB.FWI1");
    out[0].naddr = out[1].naddr = 1;
    out[0].addr[0] = model[0].addr;
    out[1].addr[0] = model[1].addr;
    out[0].descreg = out[1].descreg = 1;
    return 2;
}
int acpi_hid_i2c_owner(struct acpi_hidi2c *out, int max)
{
    (void)max;
#ifdef PLAT_NO_INTREE_I2C
    if (!firmware_only) return 0;
    memset(out, 0, sizeof(*out));
    out[0].nresource = 1;
    out[0].resource[0].addr = 0x2C;
    strcpy(out[0].resource[0].path, "\\_SB.PCI0.I2C0");
    out[0].descreg = 1;
    return 1;
#else
    memset(out, 0, 2 * sizeof(*out));
    out[0].nresource = 1;
    out[0].resource[0].addr = firmware_only ? 0x15 : 0x2C;
    strcpy(out[0].resource[0].path, firmware_only ? "\\_SB.AMDC" : "\\_SB.PCI0.I2C0");
    out[0].descreg = 1;
    out[0].speed = 400000;
    if (uncertain) {
        out[1].nresource = 2;
        out[1].resource[0].addr = 0x15;
        out[1].resource[1].addr = 0x15;
        strcpy(out[1].resource[0].path, "\\_SB.PCI0.I2C1");
        strcpy(out[1].resource[1].path, "\\_SB.PCI0.I2C2");
    }
    return 1 + uncertain;
#endif
}
static int no_route;
void i2c_resolve(const char *path, u32 *owner)
{
    *owner = !strcmp(path, "\\_SB.AMDC") ? (no_route ? I2C_OWN_UNKNOWN : I2C_OWN_NONE) :
             !strcmp(path, "\\_SB.PCI0.I2C0") ? (missing_bar ? I2C_OWN_UNKNOWN : 0xA8) :
             !strcmp(path, "\\_SB.PCI0.I2C1") ? 0xA9 :
             !strcmp(path, "\\_SB.PCI0.I2C2") ? 0xAA : I2C_OWN_UNKNOWN;
}
void i2c_bus_mode(u32 owner) { (void)owner; }
u32 i2c_bus_owner(struct i2cbus *b) { return b->owner; }
static int no_answer, n_fresh;
void i2c_firmware_fresh(void) { n_fresh++; }
struct i2cbus *i2c_bus_get(const char *path)
{
    if (legacy_firmware && (!strcmp(path, "\\_SB.FWI0") || !strcmp(path, "\\_SB.FWI1"))) {
        int i = path[strlen(path) - 1] - '0';
        struct i2cbus *bus = &model[i];
        if (missing_legacy & (1 << i)) return NULL;
        if (!bus->live) bus->opens++;
        bus->owner = I2C_OWN_NONE;
        bus->live = 1;
        bus->revoked = 0;
        return bus;
    }
    if (firmware_only && !strcmp(path, "\\_SB.AMDC")) {
        if (no_answer) return NULL;
        model[1].live = 1;
        model[1].owner = I2C_OWN_NONE;
        return &model[1];
    }
    CHECK(0, "owner mode cannot open PCI from an AML resource");
    return NULL;
}
int i2c_pci_class(const struct pcidev *p)
{
    /* the rule of dwi2c.c: class 0C80h, or Intel 1180h with a listed id (here 31AC) */
    if (p->sub != 0x80) return 0;
    return p->cls == 0x0C || (p->cls == 0x11 && p->vendor == 0x8086 && p->device == 0x31AC);
}
struct i2cbus *i2c_bus_pci(struct pcidev *p)
{
    int i;
    CHECK(i2c_busy, "start holds busy while opening a controller");
    for (i = 0; i < (int)ARRAY_SIZE(model); i++) {
        if (model[i].owner != PCI_BDF(p)) continue;
        if (!model[i].live) {
            model[i].opens++;
            model[i].revoked = 0;
        }
        model[i].live = 1;
        return &model[i];
    }
    return NULL;
}
void i2c_bus_off_one(u32 owner, int hw)
{
    int i;
    CHECK(i2c_busy, "teardown holds busy while retiring a controller");
    for (i = 0; i < (int)ARRAY_SIZE(model); i++) {
        struct i2cbus *b = &model[i];
        if (!b->live || (owner != I2C_OWN_ALL && b->owner != owner)) continue;
        b->off += hw;
        b->live = 0;
    }
}
void i2c_bus_off(int hw) { i2c_bus_off_one(I2C_OWN_ALL, hw); }
int gpio_get(const char *p, u16 pin) { (void)p; (void)pin; return -1; }
#ifndef PLAT_NO_INTREE_I2C
static void plat_mouse_abs(int x, int y, int dz, int dw, int b) { plat_mouse(x, y, dz, dw, b); }

#endif

int i2c_xfer(struct i2cbus *b, int addr, const u8 *w, int wn, u8 *r, int rn)
{
    int touch = b == &model[0];
    if (touch) transfer_attempts++;
    if (b->revoked) return -1;
    CHECK(b->live, "transfer on a stopped controller");
    b->reads++;
    if (during_transfer && touch && ++transfer_index == hook_index) {
        void (*callback)(int, const u8 *, const u8 *, int, int) = during_transfer;
        during_transfer = NULL;
        callback(addr, w, r, wn, rn);
        /* An interrupt can also arrive after the controller completed the write. */
        if (late_completion) return 0;
        if (b->revoked || !b->live) return -1;
    }
    if (addr != b->addr) return -1;
    if (busy_input && !wn && rn == 40) return I2C_XFER_BUSY;
    if (wn >= 4 && w[3] == fail_command && !(w[3] == 8 && w[2] == 1)) return -1;
    if (wn == 2 && w[0] == 1 && rn == 30) {
        u16 desc[15] = {30, 0x100, 0, 2, 3, 40, 0, 0, 4, 5};
        desc[2] = touch ? (u16)touch_len : (u16)sizeof(mouse_rd);
        memcpy(r, desc, sizeof(desc));
    } else if (wn == 2 && w[0] == 2 && rn > 0) {
        if (non_input) memset(r, 0, rn);
        else memcpy(r, touch ? touch_rd : mouse_rd, rn);
    } else if (!wn && rn == 40) {
        memset(r, 0, rn);
        if (no_reset_answer) r[0] = 0xFF;
        if (b->pending) {
            b->pending = 0;
            if (touch) {
                r[0] = 25;
                r[2] = 1;  /* report ID, three empty slots, scan, count, pad button */
                r[23] = 1;
                r[24] = (u8)b->buttons;
            } else {
                r[0] = 5;
                r[2] = (u8)b->buttons;
                r[3] = (u8)b->dx;
            }
        }
    } else if (wn >= 4 && w[3] == 8 && w[2] == 1) {
        b->sleep++;
    }
    return 0;
}

#ifdef PLAT_NO_INTREE_I2C
#define i2c_discovery_probe unused_stub_probe
#define i2c_store_fallback unused_stub_store
#define i2cif_address_held unused_stub_address_held
#define i2cif_discovery_idle unused_stub_discovery_idle
#include "i2cif_stub.h"
#undef i2c_discovery_probe
#undef i2c_store_fallback
#undef i2cif_address_held
#undef i2cif_discovery_idle

static int probes, cancel_scan, fail_scan, held_address, cache_complete;
static unsigned cache_ack;

struct i2cbus *i2c_bus_live(u32 owner, u32 key)
{
    unsigned i;
    for (i = 0; i < ARRAY_SIZE(model); i++)
        if (model[i].owner == owner && owner == key && model[i].live) return &model[i];
    return NULL;
}

int i2cif_discovery_idle(u32 owner)
{
    return (owner == model[0].owner || owner == model[1].owner) && !i2cif_stop_pending(owner);
}

int i2c_discovery_probe(struct i2cbus *bus, u8 address)
{
    CHECK((bus == &model[0] || bus == &model[1]) && bus->live && !bus->revoked,
          "fallback probes use the live bus table");
    CHECK(address != held_address, "fallback skips the held address");
    if (++probes == 2 && cancel_scan) {
        CHECK(!i2c_stop_owner(bus->owner, 1) && bus->revoked,
              "nested stop revokes the scanning controller");
        return -1;
    }
    if (probes >= 2 && fail_scan) {
        if (fail_scan > 0) fail_scan--;
        return I2C_XFER_BUSY;
    }
    return address != bus->addr;
}

void i2c_store_fallback(struct i2cbus *bus, unsigned ack, int complete)
{
    CHECK(bus == &model[0] || bus == &model[1], "fallback evidence belongs to the probed bus");
    cache_ack = ack;
    cache_complete = complete;
}

int i2cif_address_held(u32 owner, u32 key, u8 address)
{
    return owner == model[0].owner && key == owner && address == held_address;
}

#include "../../../core/i2c.c"

int main(void)
{
    static const u8 addresses[] = I2C_USUAL_ADDRESSES;
    struct pcidev pci;
    int legacy, scenario;

    memset(&pci, 0, sizeof(pci));
    pci.dev = 0x15;
    pci.vendor = 0x8086;
    pci.cls = 0x0C;
    pci.sub = 0x80;
    model[0].addr = 0x15;
    stub_revoke = revoke_model;
    held_address = 0x2C;
    CHECK(i2c_start_owner(&pci, 1, 0xA8) == 0 && model[0].live &&
          published_owner == 0xA8 && publications == 1,
          "owner-only start publishes a controller without attaching a device");
    CHECK(cache_complete && cache_ack == 3 && probes == ARRAY_SIZE(addresses) - 1,
          "owner-only start publishes ACK evidence for probed and held addresses");
    i2c_poll();
    CHECK(!transfer_attempts && !i2c_address_attached(&model[0], (u8)model[0].addr),
          "owner-only start and poll perform no transfers and attach no address");
    CHECK(i2c_suspend_owner(0xA8) && !model[0].live && !model[0].off,
          "owner-only suspend retires the controller in software");
    CHECK(i2c_start_owner(&pci, 1, 0xA8) == 0 && publications == 2 &&
          i2c_stop_owner(0xA8, 1) && !model[0].live && model[0].off == 1,
          "owner-only restart publishes and pairs with hardware stop");
    CHECK(i2c_start_owner(&pci, 1, 0xA8) == 0 && publications == 3,
          "owner-only start after stop publishes again");
    i2c_shutdown();
    CHECK(!model[0].live && model[0].off == 2 && !transfer_attempts,
          "owner-only shutdown retires the controller without a client transfer");

    held_address = probes = 0;
    cancel_scan = 1;
    CHECK(i2c_start_owner(&pci, 1, 0xA8) < 0 && probes == 2 &&
          !model[0].live && model[0].off == 2 && !cache_complete && !cache_ack &&
          !deferred_finish && publications == 3 && !transfer_attempts,
          "cancelled scan stops probing and unwinds without publishing or touching input");
    cancel_scan = probes = 0;
    CHECK(!i2c_start_owner(&pci, 1, I2C_OWN_ALL) && cache_complete && cache_ack == 1 &&
          probes == ARRAY_SIZE(addresses) && !transfer_attempts,
          "legacy start publishes fallback evidence through the bus table");
    i2c_shutdown();
    for (legacy = 0; legacy <= 1; legacy++) {
        /* Transient probe error, persistent probe error, unresolved firmware route. */
        for (scenario = 0; scenario < 3; scenario++) {
            int blocked = scenario == 2, published = publications;
            struct i2cbus *bus = &model[blocked];
            u32 owner = legacy ? I2C_OWN_ALL : bus->owner;
            int opens = bus->opens, scanned;

            /* Scan 00A9 when the firmware route on 00A8 has no BAR. */
            pci.fn = blocked;
            firmware_only = missing_bar = blocked;
            fail_scan = scenario == 1 ? -1 : 2;
            probes = cache_ack = cache_complete = 0;
            CHECK(i2c_start_owner(&pci, 1, owner) == 0 &&
                  npci_tried == 1 && pci_tried[0] == bus->owner && bus->live &&
                  bus->opens == opens + 1 &&
                  (legacy || (publications == published + 1 && published_owner == bus->owner)),
                  "one start records the controller and keeps its bus live");
            CHECK(scenario == 0 ?
                  cache_complete && cache_ack == 1 && probes == ARRAY_SIZE(addresses) + 2 :
                  !cache_complete && !cache_ack && probes == (blocked ? 0 : 4),
                  "fallback scan records recovered or incomplete evidence");
            scanned = probes;
            CHECK(i2c_start_owner(&pci, 1, owner) == 0 &&
                  bus->opens == opens + 1 && probes == scanned,
                  "subsequent starts do not reopen or rescan the recorded bus");
            i2c_shutdown();
            CHECK(!bus->live, "shutdown retires the scanned bus");
        }
    }
    return fails != 0;
}
#else
#include "../../../core/ptp.c"
#define kmalloc probe_alloc
#define kfree probe_free
#include "../../../core/hidmouse.c"
#include "i2cif_stub.h"
#include "../../../core/i2c.c"
#undef kmalloc
#undef kfree

static void reports(int pad, int mouse)
{
    if (pad >= 0) {
        model[0].pending = 1;
        model[0].buttons = pad;
    }
    model[1].pending = 1;
    model[1].buttons = mouse;
    model[1].dx = 3;
    now_us += 40000;
    i2c_poll();
}

static int reads_at_stop, attempts_at_stop;
static int stop_addr, stop_wn, stop_rn, stop_opcode;

static void stop_during_poll(int addr, const u8 *w, const u8 *r, int wn, int rn)
{
    struct hi2c before[MAXHI2C];
    int allocated = allocations;
    (void)addr;
    (void)w;
    memcpy(before, devs, sizeof(before));
    CHECK(i2c_busy && !wn && rn == 40 && r == devs[0].buf,
          "hook interrupts the poll while reading the pad's input buffer");
    CHECK(!i2c_stop_owner(0xA8, 1) && deferred_owner == 0xA8 && deferred_finish &&
          model[0].revoked, "nested poll stop queues teardown and revokes the bus");
    CHECK(ndev == 2 && !memcmp(before, devs, sizeof(before)) &&
          r == devs[0].buf && allocations == allocated,
          "nested stop keeps the poll's buffer and device table intact");
}

static void stop_during_setup(int addr, const u8 *w, const u8 *r, int wn, int rn)
{
    CHECK(i2c_busy && i2c_intree_held() && addr == stop_addr &&
          wn == stop_wn && rn == stop_rn &&
          (stop_opcode < 0 || (wn >= 4 && w[3] == stop_opcode)),
          "nested STOP interrupts the selected setup transfer");
    if (rn == 40)
        CHECK(r == devs[0].buf && allocations == 2, "reset wait owns both setup buffers");
    if (stop_opcode == 3)
        CHECK(devs[0].ptp && devs[0].ptp->used && allocations == 2, "feature write owns the PTP engine and both buffers");
    CHECK(!i2c_stop_owner(0xA8, 1) && deferred_owner == 0xA8 && deferred_finish &&
          model[0].revoked, "nested start stop queues teardown and revokes the bus");
    reads_at_stop = model[0].reads;
    attempts_at_stop = transfer_attempts;
}

static void arm_setup_stop(int index, int addr, int wn, int rn, int opcode)
{
    hook_index = index;
    transfer_index = 0;
    stop_addr = addr;
    stop_wn = wn;
    stop_rn = rn;
    stop_opcode = opcode;
    during_transfer = stop_during_setup;
}

static void test_nested_stop(struct pcidev *p)
{
    int sleeps = model[0].sleep, stops = model[0].off;
    int motion;
    stub_revoke = revoke_model;
    CHECK(i2c_start_owner(p, 2, 0xA8) == 1 && i2c_start_owner(p, 2, 0xA9) == 1,
          "both owners are live before the interrupted poll");
    hook_index = 1;
    transfer_index = 0;
    during_transfer = stop_during_poll;
    i2c_busy = 1;                   /* core_poll holds the guard around i2c_poll */
    reports(0, 2);
    CHECK(i2c_busy && !during_transfer && ndev == 2 && model[0].live,
          "poll returns with teardown still queued and its guard held");
    i2c_busy = 0;
    i2cif_pump();
    CHECK(ndev == 1 && devs[0].bus == &model[1] && !model[0].live &&
          model[0].sleep == sleeps && model[0].off == stops,
          "pump drops the pad in software and keeps the mouse");
    motion = ev_dx;
    reports(-1, 2);
    CHECK(ev_dx == motion + 3, "surviving mouse still reports after the deferred stop");
    i2c_shutdown();
    CHECK(!allocations, "deferred poll stop and shutdown free all report allocations");
}

static void test_nested_setup_stop(struct pcidev *p, int index, int addr,
                                   int wn, int rn, int opcode)
{
    int published = publications, sleeps = model[0].sleep, stops = model[0].off;
    arm_setup_stop(index, addr, wn, rn, opcode);
    CHECK(i2c_start_owner(p, 2, 0xA8) == -1 && !i2c_busy && !during_transfer,
          "interrupted setup returns failure and releases the busy flag");
    CHECK(model[0].reads == reads_at_stop && transfer_attempts == attempts_at_stop &&
          model[0].sleep == sleeps && model[0].off == stops,
          "cancelled setup issues no further transfers or hardware teardown");
    CHECK(publications == published && !ndev && !devs[0].buf && !allocations &&
          !ptps[0].used && !npci_tried && !astarted[0] && !model[0].live,
          "cancelled setup leaves no published or committed device, buffers or probe state");
    CHECK(!deferred_finish, "outer owner start pumps its deferred stop");
    late_completion = 0;
    CHECK(i2c_start_owner(p, 2, 0xA8) == 1 && ndev == 1 && published_owner == 0xA8 &&
          publications == published + 1, "the next start attaches and publishes the pad");
    i2c_shutdown();
    CHECK(!allocations, "the restarted owner frees all allocations on shutdown");
}

static void stop_after_mouse_descriptor(void)
{
    CHECK(i2c_intree_held() && devs[ndev].mouse && !devs[ndev].ptp,
          "the report descriptor has created a mouse before the nested STOP");
    CHECK(!i2c_stop_owner(0xA9, 1) && start_cancelled && model[1].revoked,
          "nested STOP cancels the mouse owner's start");
}

static void test_nested_mouse_stop(struct pcidev *p)
{
    int allocated = allocations;
    before_free = stop_after_mouse_descriptor;  /* Interrupt as setup releases the descriptor. */
    CHECK(i2c_start_owner(p, 2, 0xA9) == -1 && !before_free && !ndev &&
          !model[1].live && !deferred_finish,
          "cancelled mouse setup retires the bus and drains the nested STOP");
    CHECK(allocations == allocated, "cancelled mouse setup frees the HID mouse allocation");
}

static void test_legacy_start_teardown(struct pcidev *p)
{
    struct pcidev pci = *p;
    int published = publications;
    pci.vendor = 0x8086;
    pci.cls = 0x0C;
    pci.sub = 0x80;
    arm_setup_stop(5, 0x2C, 0, 40, -1);  /* First reset answer read. */
    i2c_start(&pci, 1);
    CHECK(!during_transfer && !deferred_finish && !model[0].live,
          "all-owner start pumps its deferred stop before returning");
    CHECK(model[0].reads == reads_at_stop && transfer_attempts == attempts_at_stop &&
          publications == published && !ndev && !allocations && !npci_tried,
          "cancelled legacy setup issues no more transfers and leaves no device or probe state");
    i2c_start(&pci, 1);
    CHECK(ndev == 1 && model[0].live, "legacy start can reopen the stopped bus");
    {
        struct acpi_hidi2c entry;
        u32 owner, key;
        int attempts = transfer_attempts;
        i2c_cached_device(0, &entry);
        CHECK(i2c_cached_devices() == 1 && i2c_cached_route(0, 0, &owner, &key) &&
              owner == 0xA8 && key == owner && entry.nresource == 1 &&
              i2c_cached_speed(0, 0) == 400000 && transfer_attempts == attempts,
              "legacy reattach supplies strict route facts without touching the wire");
    }
    i2c_shutdown();
    CHECK(!allocations, "legacy restart frees all allocations on shutdown");
}

static void stop_firmware_during_setup(int addr, const u8 *w, const u8 *r, int wn, int rn)
{
    (void)w;
    (void)r;
    CHECK(i2c_intree_held() && addr == model[0].addr && wn == 2 && rn == 30,
          "firmware STOP interrupts the first bus's descriptor read");
    CHECK(!i2cif_owner_stop_later(I2C_OWN_NONE, finish_stop) && model[0].revoked,
          "nested firmware STOP revokes the bus and defers teardown");
}

static void test_legacy_firmware_stop(void)
{
    int opens = model[1].opens, reads = model[1].reads;
    legacy_firmware = 1;
    transfer_index = 0;
    hook_index = 1;
    during_transfer = stop_firmware_during_setup;
    i2c_start(NULL, 0);
    CHECK(!during_transfer && !deferred_finish && !model[0].live && !ndev,
          "legacy start drains the nested firmware STOP before returning");
    CHECK(model[1].opens == opens && model[1].reads == reads && !astarted[1],
          "pending STOP leaves the second firmware bus unopened and retryable");
    opens = model[1].opens;
    i2c_start(NULL, 0);
    CHECK(model[1].opens == opens + 1 && model[1].live && ndev == 2,
          "a later legacy start opens the second firmware bus and attaches both devices");
    i2c_shutdown();
    CHECK(!allocations, "legacy firmware shutdown frees both devices");
}

static void test_legacy_pci_fallback(struct pcidev *p)
{
    struct pcidev pci = p[0];
    int opens = model[0].opens;
    pci.vendor = 0x8086;
    pci.cls = 0x0C;
    pci.sub = 0x80;
    legacy_firmware = 1;
    missing_legacy = 3;
    i2c_start(&pci, 1);
    CHECK(astarted[0] == 2 && astarted[1] == 2 &&
          model[0].opens == opens + 1 && model[0].live && npci_tried == 1,
          "missing legacy controllers leave PCI fallback available");
    i2c_shutdown();

    opens = model[0].opens;
    missing_legacy = 1;
    i2c_start(&pci, 1);
    CHECK(astarted[0] == 2 && astarted[1] == 1 &&
          model[0].opens == opens && model[1].live && !npci_tried,
          "one opened legacy controller suppresses PCI fallback");
    i2c_start(&pci, 1);
    CHECK(model[0].opens == opens && !npci_tried,
          "an already opened legacy controller still suppresses PCI fallback");
    i2c_shutdown();
    pci.fn = p[1].fn;
    model[1].owner = 0xA9;
    missing_legacy = 0;
    opens = model[1].opens;
    transfer_index = 0;
    hook_index = 1;
    during_transfer = stop_firmware_during_setup;
    i2c_start(&pci, 1);
    CHECK(!during_transfer && !deferred_finish && !astarted[0] && !astarted[1] &&
          !model[0].live && model[1].opens == opens + 1 && model[1].live && npci_tried == 1,
          "cancelled legacy setup leaves PCI fallback available on another owner");
    i2c_shutdown();
    model[0].owner = 0xA8;
    CHECK(!allocations, "legacy fallback tests free all allocations");
    model[1].owner = 0xA9;
    missing_legacy = legacy_firmware = 0;
}

static int failed_resume_checks;

static void failed_resume_detach(u32 owner, int hw, i2cif_finish finish)
{
    CHECK(owner == 0xA8 && !hw && !finish && !model[0].live && model[0].off == 1,
          "failed resume disables the unpublished controller before software detach");
    failed_resume_checks++;
}

static void test_failed_resume(struct pcidev *pci)
{
    memset(&model[0], 0, sizeof(model[0]));
    model[0].owner = 0xA8;
    model[0].addr = 0x2C;
    /* The controller opens, but the strict firmware scan is incomplete. */
    nacpi = MAXACPI;
    memset(adevs, 0, sizeof(adevs));
    npci_tried = 0;
    stub_suspended = 1;
    stub_stopping = failed_resume_detach;
    CHECK(i2c_start_owner(pci, 1, 0xA8) == -1 && model[0].opens == 1 &&
          failed_resume_checks == 1, "failed resume after reopening reaches detach");
    stub_stopping = NULL;
    stub_suspended = 0;
}

int main(void)
{
    struct pcidev p[2];
    FILE *f = fopen("rd.bin", "rb");
    static const int setup_ops[] = {8, 1, 3};
    int i, reads, motion, count;
    if (!f) return 1;
    touch_len = (int)fread(touch_rd, 1, sizeof(touch_rd), f);
    fclose(f);
    memset(p, 0, sizeof(p));
    for (i = 0; i < 2; i++) {
        p[i].dev = 0x15;
        p[i].fn = (u8)i;
    }
    CHECK(i2c_start_owner(p, 0, I2C_OWN_NONE) == 0 && !model[0].opens, "init honors handover");
    CHECK(i2c_start_owner(p, 2, 0xA8) == 1, "owner A attaches from ACPI");
    CHECK(i2c_start_owner(p, 2, 0xA9) == 1, "owner B uses fallback in a mixed system");
    CHECK(i2c_start_owner(p, 2, 0xAA) == -1 && !model[2].opens, "unhanded PCI function cannot start");
    CHECK(ndev == 2 && devs[0].ptp && devs[1].mouse, "both report engines attached");
    reports(1, 2);
    CHECK(ev_btn == 3 && ev_dx == 3, "different buttons combine");
    busy_input = 1;
    reports(-1, 2);
    CHECK(model[1].pending && !devs[1].errors && ev_dx == 3,
          "a foreign transfer leaves the in-tree input report pending");
    busy_input = 0;
    i2c_poll();                 /* No extra time elapsed to clear poll throttling. */
    CHECK(!model[1].pending && ev_dx == 6, "the next poll reads the same report");
    i2c_stop_owner(0xA8, 1);
    CHECK(ev_btn == 2 && ev_dx == 6 && model[0].sleep == 1 && model[0].off == 1 &&
          model[1].live && !model[1].sleep && !model[1].off, "hardware stop releases only the pad");
    reads = model[0].reads;
    reports(-1, 2);
    CHECK(ev_btn == 2 && ev_dx == 9 && model[0].reads == reads, "survivor continues after hardware stop");
    CHECK(i2c_start_owner(p, 2, 0xA8) == 1 && model[0].opens == 2, "restarted owner delivers");
    reports(1, 1);
    CHECK(ev_btn == 1, "same button from both devices");
    reads = model[0].reads;
    i2c_stop_owner(0xA8, 0);
    CHECK(ev_btn == 1 && model[0].reads == reads && model[0].off == 1 &&
          model[0].sleep == 1, "software stop preserves shared button and performs no I/O");
    reports(-1, 0);
    CHECK(ev_btn == 0, "survivor releases its own button");
    for (i = 0; i < 3; i++) {
        CHECK(i2c_start_owner(p, 2, 0xA8) == 1, "repeated Enable");
        reports(1, 2);
        CHECK(ev_btn == 3, "re-enabled pad reports");
        motion = ev_dx;
        i2c_stop_owner(0xA8, 1);
        CHECK(ev_btn == 2 && ev_dx == motion, "repeated Disable emits a button-only release");
    }
    CHECK(i2c_start_owner(p, 2, 0xA8) == 1, "restart for tap timeout");
    reports(0, 2);
    devs[1].ptp->tapbtn = 1;
    devs[1].ptp->tapup = plat_ms() + 1;
    emit(devs[1].ptp, 0, 0, 0, 0);
    CHECK(ev_btn == 3, "tap contributes its own button");
    now_us += 5000;
    ptp_tick();
    CHECK(ev_btn == 2, "tap timer releases only its own button");
    devs[1].ptp->tapup = plat_ms() + 1;
    emit(devs[1].ptp, 0, 0, 0, 0);
    i2c_stop_owner(0xA8, 0);
    count = ev_n;
    now_us += 5000;
    ptp_tick();
    CHECK(ev_btn == 2 && ev_n == count, "retiring the pad cancels its pending tap");
    i2c_shutdown();
    CHECK(ev_btn == 0 && !model[1].live, "all-owner shutdown releases survivor");
    for (i = 0; i < (int)ARRAY_SIZE(setup_ops); i++) {
        fail_command = setup_ops[i];
        CHECK(i2c_start_owner(p, 2, 0xA8) == -1 && !ndev && !astarted[0] &&
              !npci_tried && !allocations && !model[0].live && !ptps[0].used,
              "power, reset or mode command failure frees partial setup for retry");
        fail_command = 0;
        CHECK(i2c_start_owner(p, 2, 0xA8) == 1 && devs[0].ptp,
              "retry attaches the touchpad once its setup commands succeed");
        i2c_stop_owner(0xA8, 1);
    }
    no_reset_answer = 1;
    CHECK(i2c_start_owner(p, 2, 0xA8) == -1 && !ndev && !astarted[0] &&
          !npci_tried && !allocations && !model[0].live,
          "a readable descriptor cannot mask a reset-answer timeout");
    no_reset_answer = 0;
    CHECK(i2c_start_owner(p, 2, 0xA8) == 1, "retry attaches after receiving the reset answer");
    i2c_shutdown();
    uncertain = 1;
    reads = model[1].reads;
    CHECK(i2c_start_owner(p, 2, 0xA9) == -1 && model[1].reads == reads && !npci_tried,
          "conflicting paths defer the fallback without marking a completed start");
    i2c_shutdown();
    uncertain = 0;
    missing_bar = 1;
    CHECK(i2c_start_owner(p, 2, 0xA9) == -1 && model[1].reads == reads && !model[1].live,
          "another controller's missing BAR prevents fallback transfers");
    missing_bar = 0;
    fail_allocation = 3;
    CHECK(i2c_start_owner(p, 2, 0xA9) == -1 && !allocations && !npci_tried && !model[1].live,
          "a HID mouse allocation failure cleans up and leaves the owner retryable");
    CHECK(i2c_start_owner(p, 2, 0xA9) == 1 && model[1].reads > reads,
          "a later attempt finds the fallback mouse after the BAR and memory become available");
    reports(-1, 1);
    i2c_stop_owner(0xA9, 0);
    CHECK(!ev_btn && !allocations && !buttons[0], "a retiring mouse clears its slot and held button");
    non_input = 1;
    CHECK(i2c_start_owner(p, 2, 0xA9) == 0 && !allocations && npci_tried == 1,
          "an unsupported descriptor frees its buffers and completes the probe");
    i2c_shutdown();
    non_input = 0;
    test_nested_stop(p);
    test_nested_setup_stop(p, 1, 0x2C, 2, 30, -1);  /* ACPI HID descriptor. */
    test_nested_setup_stop(p, 4, 0x2C, 0, 40, -1);  /* Reset answer wait. */
    test_nested_setup_stop(p, 6, 0x2C, 10, 0, 3);  /* First PTP SET_REPORT. */
    late_completion = 1;
    test_nested_setup_stop(p, 7, 0x2C, 10, 0, 3);  /* Last PTP SET_REPORT. */
    model[0].addr = 0x15;           /* Only the usual-address probe finds the pad. */
    test_nested_setup_stop(p, 2, 0x15, 2, 30, -1);
    model[0].addr = 0x2C;
    test_legacy_start_teardown(p);
    firmware_only = 1;
    fail_allocation = 3;
    CHECK(i2c_start_owner(p, 0, I2C_OWN_NONE) == -1 && !astarted[0] && !allocations,
          "firmware-managed HID setup stays retryable after allocation failure");
    i2c_busy = 1;             /* the serialized poll retries firmware-managed setup */
    CHECK(i2c_start_owner(p, 0, I2C_OWN_NONE) == 1 && astarted[0] && i2c_busy,
          "firmware retry attaches and preserves the caller's poll guard");
    i2c_busy = 0;
    CHECK(i2c_stop_owner(I2C_OWN_NONE, 1) == 1 && ndev == 1, "the stop of a PCI function leaves it alone");
    CHECK(i2c_stop_firmware() && !ndev && !model[1].live && !astarted[0] && !i2c_busy, "a stop of the firmware's closes it");
    CHECK(i2c_start_owner(p, 0, I2C_OWN_NONE) == 1 && ndev == 1 && model[1].live, "the next start opens it");
    CHECK(i2c_suspend_firmware() && !ndev && !model[1].live && i2c_start_owner(p, 0, I2C_OWN_NONE) == 1 && ndev == 1,
          "a wake closes and opens it");
    CHECK(!i2c_firmware_missing(1) && !n_fresh && astarted[0], "none is missing");
    no_answer = 1;
    i2c_suspend_firmware();
    CHECK(i2c_start_owner(p, 0, I2C_OWN_NONE) == 0 && !ndev && i2c_firmware_missing(0) == 1 && !n_fresh,
          "one that does not answer after the wake is missing");
    no_answer = 0;
    CHECK(i2c_start_owner(p, 0, I2C_OWN_NONE) == 0 && !ndev, "it is not tried by itself");
    CHECK(i2c_firmware_missing(1) == 1 && n_fresh == 1 && i2c_start_owner(p, 0, I2C_OWN_NONE) == 1 && ndev == 1 &&
          !i2c_firmware_missing(0), "but when it is asked for again");
    no_route = 1;
    i2c_suspend_firmware();
    CHECK(i2c_start_owner(p, 0, I2C_OWN_NONE) == 0 && !ndev && i2c_firmware_missing(0) == 1,
          "one whose address cannot be told after the wake is missing too");
    no_route = 0;
    CHECK(i2c_firmware_missing(1) == 1 && i2c_start_owner(p, 0, I2C_OWN_NONE) == 1 && ndev == 1 &&
          !i2c_firmware_missing(0), "and is opened when it can");
    no_route = 1;
    CHECK(i2c_start_owner(p, 0, I2C_OWN_NONE) == 0 && ndev == 1 && !i2c_firmware_missing(0), "one that is open is not missing");
    i2c_suspend_firmware();
    attempted_owner[0] = 0xA8;
    CHECK(i2c_start_owner(p, 0, I2C_OWN_NONE) == 0 && !missing[0], "nor is one that was never the firmware's");
    attempted_owner[0] = I2C_OWN_NONE;
    no_route = 0;
    CHECK(i2c_start_owner(p, 0, I2C_OWN_NONE) == 1 && ndev == 1, "opened again");
    i2c_busy = 0;
    i2c_shutdown();
    CHECK(!allocations, "shutdown frees all report allocations");
    test_legacy_firmware_stop();
    legacy_firmware = firmware_only = 0;
    model[0].owner = 0xA8;
    model[1].owner = 0xA9;
    test_legacy_pci_fallback(p);
    test_nested_mouse_stop(p);
    test_failed_resume(p);
    printf("I2C owners: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
#endif
