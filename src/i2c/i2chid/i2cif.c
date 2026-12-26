/* i2cif.c - foreign client lifetime and transfer admission */
#include "i2cbus.h"
#include "i2cif_private.h"
#include "platpublish.h"

#define MAX_OWNERS  9                 /* eight controllers and the firmware owner */
#define MAX_CLIENTS 8
#define MAX_HANDLES 8
#define MAX_PENDING 32
#define QUEUE_SLOTS (MAX_PENDING + MAX_OWNERS)
#define MAXACPI     8

#define I2CIF_TARGET_SLOTS 32
#define SNAPSHOTS_PER_CLIENT 4
#define BINDING_SLOTS (MAX_CLIENTS * SNAPSHOTS_PER_CLIENT + I2CIF_TARGET_SLOTS)
#define MAX_ROWS 104
#define RAW_ROW 0xFF

#if PLAT_ACPI_IDENT_ENABLED
#include "acpi_int.h"
/* A firmware resource adds at most one projected candidate. Fallback
   rows each add at most one. Eight firmware records can add up to 24
   candidates beyond the native row count. */
#define MAX_LOGICAL_CANDIDATES (MAX_ROWS + MAXACPI * 3)
#endif

enum client_state { CLIENT_FREE, PINNED, REGISTERED, RETIRING, CLIENT_FINALIZING };
enum target_state { TARGET_FREE, PREPARING, LIVE, REVOKED, CLOSING, FINALIZING };
enum owner_state { FREED, STARTED, STOPPING, CLOSED, SUSPENDED };
enum event_kind { START, STOP, SUSPEND, NOTIFY_SHUTDOWN, SHUTDOWN };

struct owner {
    u32 id, order;
    enum owner_state state;
    unsigned inflight;
    unsigned attached;
    unsigned refs[MAX_CLIENTS];
    u32 generation;
    unsigned fenced : 1, revoked : 1;
};

struct client_slot {
    const struct i2c_client *client;
    unsigned image_refs;
    enum client_state state;
    unsigned holds, callbacks, admissions;
};

struct snapshot {
    u32 cookie;
    u16 total;
    u8 complete, fallback, catalog, binding;
};

struct candidate_row {
    u32 key, generation;
    u8 owner, firmware, resources, address, fast_resources;
};

struct catalog {
    struct i2c_inventory_entry firmware[MAXACPI];
    struct candidate_row rows[MAX_ROWS];
    u32 rates[MAXACPI][4];
    u32 generation[MAX_OWNERS];
    u32 owner[MAX_OWNERS];
    unsigned total;
    u8 complete, fallback, overflow;
#if PLAT_ACPI_IDENT_ENABLED
    u8 identity[MAXACPI];
#endif
};

struct target_slot {
    PLAT_I2C_TARGET token;
    u32 owner, key, generation;
    unsigned client, inflight;
    enum target_state state;
    u8 address, firmware, binding;
    u8 attached : 1, polling : 1;
#ifdef I2CIF_TARGET_AML
    u32 method_scope;
    u8 method_denied;
#endif
    PLAT_I2C_TARGET_INFO info;
    struct gpio_grant pins[2];
};

struct logical_binding {
    PLAT_I2C_BUS bus;
    u32 cookie, first;
    unsigned refs, targets;
    u16 total;
    u8 client, allocated;
#if PLAT_ACPI_IDENT_ENABLED
    u8 listed[(MAX_LOGICAL_CANDIDATES + 7) / 8];
#endif
};

static struct logical_binding *bindings;
#if PLAT_ACPI_IDENT_ENABLED
/* Before collection the empty table carries the temporary scratch pointer.
   Collection replaces it with evidence before publishing identity_extent. */
static union {
    struct acpi_ident_entry entry[ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES];
    void *scratch;
} *identities;
static u16 identity_total;
/* Zero before the first scan, otherwise one plus the number stored. */
static u8 identity_extent, identity_complete;

typedef char acpi_identity_entry_size[sizeof(identities->entry[0]) == 324 ? 1 : -1];

void i2cif_identity_join(const struct acpi_ident_node *nodes, unsigned count, u8 *indexes)
{
    unsigned i, j, used;
    if (!identities) return;
    if (!identity_extent) {
        void *scratch = identities->scratch;
        if (scratch) {
            acpi_ident_collect(identities->entry, &identity_total, &identity_complete,
                               nodes, count, scratch);
            kfree(scratch);
        } else {
            memset(identities->entry, 0, sizeof(identities->entry));
            identity_total = 0;
            identity_complete = 0;
        }
        used = identity_total < ACPI_IDENT_NODES ? identity_total : ACPI_IDENT_NODES;
        for (j = ACPI_IDENT_NODES; j < ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES; j++) {
            if (!identities->entry[j].kind) continue;
            if (used != j) identities->entry[used] = identities->entry[j];
            used++;
        }
        identity_extent = used + 1;
    }
    used = identity_extent - 1;
    for (i = 0; i < count; i++) {
        for (j = 0; j < used; j++) {
            const struct acpi_ident_entry *d = &identities->entry[j];
            if (d->node_table == nodes[i].table && d->node_offset == nodes[i].offset)
                break;
        }
        indexes[i] = j == used ? ACPI_IDENT_NONE : j;
    }
}
#endif
typedef char binding_size_limit[sizeof(struct logical_binding) <= 112 ? 1 : -1];

struct handle_slot {
    i2c_handle token;
    u32 owner, key;
    unsigned inflight;
};

struct event {
    enum event_kind kind;
    u32 owner;
    int hw;
    i2cif_finish finish;
    int closed;
};

static struct owner owners[MAX_OWNERS];
static struct client_slot clients[MAX_CLIENTS];
static struct snapshot snapshots[MAX_CLIENTS][SNAPSHOTS_PER_CLIENT];
static struct catalog catalogs[2];
static struct target_slot targets[I2CIF_TARGET_SLOTS];
static unsigned active_catalog;
static u32 discovery_epoch, generation_sequence, evidence_sequence, target_sequence;
static int catalog_dirty = 1;
static int pin_preparing;
#ifdef I2CIF_TARGET_AML
static int method_executing;
#endif

typedef char client_size_limit[sizeof(struct client_slot) <= 48 ? 1 : -1];
typedef char owner_size_limit[sizeof(struct owner) <= 52 + 8 ? 1 : -1];
typedef char snapshot_size_limit[sizeof(struct snapshot) <= 40 ? 1 : -1];
typedef char row_size_limit[sizeof(struct candidate_row) <= 16 ? 1 : -1];
typedef char catalog_size_limit[sizeof(struct catalog) <= 4096 ? 1 : -1];
typedef char target_size_limit[sizeof(struct target_slot) <= 96 ? 1 : -1];

#ifdef I2CIF_TEST_HOOKS
static void (*test_prepare)(void);
static void (*test_finalize)(void);
#endif

static struct handle_slot handles[MAX_HANDLES];
static struct event pending[QUEUE_SLOTS];
/* One software STOP per owner, plus the all-owner request. */
static struct event lost[MAX_OWNERS + 1];
static unsigned head, count, nlost;
static int locked, shutdown_notified, exiting;
static int dos_delivery, poll_context;
static u32 start_order, next_token, timeouts;

static struct owner *find_owner(u32 id)
{
    int i;
    for (i = 0; i < MAX_OWNERS; i++)
        if (owners[i].state != FREED && owners[i].id == id) return &owners[i];
    return NULL;
}

static void free_binding(struct logical_binding *b)
{
    if (!b->refs && !b->targets) {
        clients[b->client].holds--;
        b->allocated = 0;
    }
}

static void drop_target_pins(struct target_slot *t)
{
    gpio_grant_drop(&t->pins[0]);
    gpio_grant_drop(&t->pins[1]);
}

/* The dispatcher and the IRQ gate jointly protect retirement. */
static void sweep(u32 *flags)
{
    unsigned i;
    for (i = 0; i < ARRAY_SIZE(targets); i++) {
        struct target_slot *t = &targets[i];
        if (t->inflight) continue;
        if (t->state == REVOKED) {
            drop_target_pins(t);
            continue;
        }
        if (t->state != CLOSING) continue;
        t->state = FINALIZING;
        drop_target_pins(t);
#ifdef I2CIF_TEST_HOOKS
        if (test_finalize) {
            irq_restore(*flags);
            test_finalize();
            *flags = irq_save();
        }
#else
        (void)flags;
#endif
        clients[t->client].holds--;
        if (t->binding) {
            struct logical_binding *b = &bindings[t->binding - 1];
            b->targets--;
            free_binding(b);
        }
        memset(t, 0, sizeof(*t));
    }
    for (i = 0; i < MAX_CLIENTS; i++) {
        struct client_slot *c = &clients[i];
        if (c->state != RETIRING || c->holds || c->callbacks || c->admissions)
            continue;
        c->state = CLIENT_FINALIZING;
        if (c->image_refs) c->state = PINNED;
        else memset(c, 0, sizeof(*c));
    }
}

static void sweep_pending(u32 *flags)
{
    int owned = !locked;
    if (owned) locked = 1;
    sweep(flags);
    if (owned) locked = 0;
}

static void invalidate_catalog(void)
{
    discovery_epoch++;
    catalog_dirty = 1;
    memset(snapshots, 0, sizeof(snapshots));
}

static void revoke_target(struct target_slot *t)
{
    if (t->state == LIVE || t->state == PREPARING) {
        t->state = REVOKED;
        t->attached = 0;
    }
}

/* Called with the IRQ gate held. */
static void fence_scope(u32 id, int forced)
{
    unsigned i;
    int changed = 0;
    for (i = 0; i < MAX_OWNERS; i++) {
        struct owner *o = &owners[i];
        unsigned j;
        if (o->state == FREED || (id != I2C_OWN_ALL && o->id != id)) continue;
        if (!o->fenced) changed = 1;
        o->fenced = 1;
        if (!forced) continue;
        if (!o->revoked) changed = 1;
        o->revoked = 1;
        for (j = 0; j < ARRAY_SIZE(targets); j++) {
            struct target_slot *t = &targets[j];
            if (t->owner == o->id && t->generation == o->generation)
                revoke_target(t);
        }
    }
    if (forced) i2c_bus_revoke(id);
    if (changed) invalidate_catalog();
}

static int address_reserved(const struct owner *o, u32 key, int address)
{
    unsigned i;
    for (i = 0; i < ARRAY_SIZE(targets); i++) {
        const struct target_slot *t = &targets[i];
        if (t->state != TARGET_FREE && t->key == key &&
            t->address == address && (t->generation == o->generation || t->inflight))
            return 1;
    }
    return 0;
}

int i2cif_address_held(u32 owner, u32 key, u8 address)
{
    u32 f = irq_save();
    unsigned i;
    int held = 0;
    for (i = 0; i < ARRAY_SIZE(targets); i++) {
        const struct target_slot *t = &targets[i];
        if (t->state != TARGET_FREE && t->owner == owner && t->key == key &&
            t->address == address) {
            held = 1;
            break;
        }
    }
    irq_restore(f);
    return held;
}

int i2cif_discovery_idle(u32 id)
{
    u32 f = irq_save();
    struct owner *o = find_owner(id);
    int idle = !exiting && (!o || (o->state == SUSPENDED && !o->inflight));
    irq_restore(f);
    return idle;
}

static int same_scope(u32 a, u32 b)
{
    return a == b || a == I2C_OWN_ALL || b == I2C_OWN_ALL;
}

/* A lost entry covers its own owner or, if global, every owner.
   Entries stay pending through their completion callbacks. */
static int lost_pending(u32 owner)
{
    unsigned i;
    for (i = 0; i < nlost; i++)
        if (lost[i].owner == owner || lost[i].owner == I2C_OWN_ALL) return 1;
    return 0;
}

/* Call with interrupts masked after revoking a rejected STOP or SUSPEND. */
static void remember_lost(enum event_kind kind, u32 owner, i2cif_finish finish)
{
    unsigned i;
    struct event *e;
    for (i = 0; i < nlost; i++) {
        if (lost[i].owner != owner) continue;
        if (!lost[i].finish) lost[i].finish = finish;
        if (kind == SHUTDOWN) lost[i].kind = kind;
        return;
    }
    if (nlost == ARRAY_SIZE(lost)) return;
    e = &lost[nlost++];
    e->kind = kind == SHUTDOWN ? SHUTDOWN : STOP;
    e->owner = owner;
    e->hw = 0;
    e->finish = finish;
    e->closed = 0;
}

static int client_index(const struct i2c_client *client)
{
    int i;
    for (i = 0; i < MAX_CLIENTS; i++)
        if (clients[i].client == client) return i;
    return -1;
}

static int addref(u32 id, const struct i2c_client *client)
{
    u32 f = irq_save();
    int i = client ? client_index(client) : -1, result = I2C_IF_NOT_READY;
    if (exiting) {
        irq_restore(f);
        return I2C_IF_NOT_READY;
    }
    if (client && id == I2C_IF_IMAGE) {
        if (i < 0) {
            for (i = 0; i < MAX_CLIENTS && clients[i].client; i++) ;
            if (i == MAX_CLIENTS) i = -1;
        }
        if (i >= 0 && clients[i].image_refs != (unsigned)-1) {
            if (!clients[i].client) clients[i].state = PINNED;
            clients[i].client = client;
            clients[i].image_refs++;
            result = 0;
        }
    } else if (i >= 0 && clients[i].state == REGISTERED) {
        struct owner *o = find_owner(id);
        if (o && o->state == STARTED && (o->attached & (1U << i))) {
            o->refs[i]++;
            result = 0;
        }
    }
    irq_restore(f);
    return result;
}

static void unregister_slot(int slot)
{
    int i;
    struct client_slot *c = &clients[slot];
    if (!c->client || c->state == CLIENT_FINALIZING) return;
    c->state = RETIRING;
    memset(snapshots[slot], 0, sizeof(snapshots[slot]));
    for (i = 0; i < I2CIF_TARGET_SLOTS; i++)
        if (targets[i].client == (unsigned)slot) revoke_target(&targets[i]);
    for (i = 0; i < MAX_OWNERS; i++) {
        owners[i].attached &= ~(1U << slot);
        owners[i].refs[slot] = 0;
    }
}

static void drain_client(int slot, u32 flags)
{
    unsigned elapsed = 0, limit = I2C_IF_DRAIN_MS;
    int wait = !locked && (flags & 0x200);
    for (;;) {
        sweep_pending(&flags);
        if (!wait || slot < 0 || (!clients[slot].callbacks && !clients[slot].admissions)) break;
        if (elapsed == limit) {
            if (limit == DW_TARGET_DRAIN_MS || !clients[slot].admissions) break;
            limit = DW_TARGET_DRAIN_MS;
        }
        irq_restore(flags);
        mdelay(1);
        elapsed++;
        flags = irq_save();
    }
    irq_restore(flags);
}

static void unregister_client(const struct i2c_client *client)
{
    u32 f = irq_save();
    int i = client ? client_index(client) : -1;
    if (i >= 0) unregister_slot(i);
    drain_client(i, f);
}

static void release(u32 id, const struct i2c_client *client)
{
    u32 f = irq_save();
    int i = client ? client_index(client) : -1;
    if (i >= 0) {
        if (id == I2C_IF_IMAGE) {
            unregister_slot(i);
            if (clients[i].image_refs) clients[i].image_refs--;
            drain_client(i, f);
            return;
        } else {
            struct owner *o = find_owner(id);
            if (o && o->refs[i]) o->refs[i]--;
        }
    }
    irq_restore(f);
}

int i2cif_owner_present(u32 id)
{
    u32 f = irq_save();
    int present = find_owner(id) != NULL;
    irq_restore(f);
    return present;
}

int i2cif_owner_is_suspended(u32 id)
{
    u32 f = irq_save();
    struct owner *o = find_owner(id);
    int suspended = o && o->state == SUSPENDED;
    irq_restore(f);
    return suspended;
}

int i2cif_can_stop(u32 id)
{
    u32 f = irq_save();
    struct owner *o = find_owner(id);
    int i, result = 1;
    for (i = 0; o && i < MAX_CLIENTS; i++) {
        if (o->refs[i] && !clients[i].client->detach) {
            result = 0;
            break;
        }
    }
    for (i = 0; result && o && !o->revoked && i < I2CIF_TARGET_SLOTS; i++) {
        const struct target_slot *t = &targets[i];
        if ((t->state == PREPARING || t->state == LIVE) &&
            t->generation == o->generation && t->owner == id &&
            !clients[t->client].client->detach) result = 0;
    }
    irq_restore(f);
    return result;
}

static void drop_clients(u32 owner, int hw)
{
    u32 f = irq_save();
    int i;
    (void)owner;
    (void)hw;
    for (i = 0; i < MAX_CLIENTS; i++) {
        unregister_slot(i);
        clients[i].image_refs = 0;
    }
    sweep_pending(&f);
    irq_restore(f);
}

/* A bus key survives controller suspension; a token never survives detach. */
static i2c_handle bus_handle(u32 id, u32 key)
{
    u32 f = irq_save();
    struct owner *o = find_owner(id);
    i2c_handle token = 0;
    int i, free_slot = -1;
    if (!exiting && o && o->state == STARTED) {
        for (i = 0; i < MAX_HANDLES; i++) {
            if (!handles[i].token) { if (!handles[i].inflight) free_slot = i; }
            else if (handles[i].owner == id && handles[i].key == key) break;
        }
        if (i < MAX_HANDLES) token = handles[i].token;
        else if (free_slot >= 0 && next_token != 0xFFFFFFFFUL) {
            struct handle_slot *h = &handles[free_slot];
            h->owner = id;
            h->key = key;
            token = h->token = ++next_token;
        }
    }
    irq_restore(f);
    return token;
}

static i2c_handle open_bus(const char *path, u32 pci_bdf)
{
    u32 id, key;
    u32 f = irq_save();
    int ready = !exiting;
    irq_restore(f);
    if (!ready || !i2c_bus_lookup(path, pci_bdf, &id, &key)) return 0;
    return bus_handle(id, key);
}

/* The caller has checked the owner and bus and taken an in-flight reference. */
static int transfer(struct owner *o, struct handle_slot *h, struct i2cbus *bus, int addr,
                    const u8 *w, int wn, u8 *r, int rn)
{
    int result = i2c_xfer(bus, addr, w, wn, r, rn);
    u32 f = irq_save();
    o->inflight--;
    if (h) h->inflight--;
    irq_restore(f);
    return result;
}

static int xfer(i2c_handle token, int addr, const u8 *w, int wn, u8 *r, int rn)
{
    struct owner *o = NULL;
    struct i2cbus *bus = NULL;
    struct handle_slot *admission = NULL;
    u32 f = irq_save();
    int i;
    for (i = 0; !exiting && token && i < MAX_HANDLES; i++) {
        struct handle_slot *h = &handles[i];
        if (h->token != token) continue;
        o = find_owner(h->owner);
        if (o && !o->revoked && (o->state == STARTED || o->state == STOPPING)) {
            if (address_reserved(o, h->key, addr)) {
                irq_restore(f);
                return I2C_XFER_BUSY;
            }
            bus = i2c_bus_live(h->owner, h->key);
            if (bus) {
                o->inflight++;
                h->inflight++;
                admission = h;
            }
        }
        break;
    }
    irq_restore(f);
    if (!bus) return I2C_IF_NOT_READY;
    return transfer(o, admission, bus, addr, w, wn, r, rn);
}

int i2cif_probe(u32 id, u32 key, u8 addr)
{
    u32 f = irq_save();
    struct owner *o = find_owner(id);
    struct i2cbus *bus = !exiting && o && !o->revoked && o->state == STARTED ? i2c_bus_live(id, key) : NULL;
    u8 byte;
    if (bus && address_reserved(o, key, addr)) {
        irq_restore(f);
        return I2C_XFER_BUSY;
    }
    if (!bus || i2c_address_attached(bus, addr)) {
        irq_restore(f);
        return bus ? 1 : I2C_IF_NOT_READY;  /* Skip an in-tree client's address. */
    }
    o->inflight++;
    irq_restore(f);
    /* DesignWare needs a data command to issue an address. Use a
       one-byte read to test for ACK without writing a register. */
    return transfer(o, NULL, bus, addr, NULL, 0, &byte, 1);
}

static void inventory(struct i2c_inventory_entry *buf, int max, u32 id, int *total, int *complete)
{
    static const u8 usual[] = I2C_USUAL_ADDRESSES;
    u32 resolved[MAXACPI], owner, key;
    int i, n, slot = 0;
    *total = 0;
    *complete = 0;
    if (!cb) return;
    if (cb->opts & OPT_NOI2C) {
        *complete = 1;
        return;
    }
    n = i2c_cached_devices();
    if (n < 0 || i2c_intree_held()) return;
    if (n > MAXACPI) n = MAXACPI;
    *complete = n < MAXACPI;
    for (i = 0; i < n; i++) {
        u32 f = irq_save();
        owner = resolved[i] = i2c_cached_native_owner(i);
        if (owner == I2C_OWN_UNKNOWN) *complete = 0;
        /* Include unresolved entries in the all-owner view. */
        if (id == I2C_OWN_ALL || id == owner) {
            if (*total < max) {
                i2c_cached_device(i, &buf[*total].device);
                buf[*total].owner = owner;
                buf[*total].probed = 0;
            }
            (*total)++;
        }
        irq_restore(f);
    }
    if (!*complete) return;
    while (i2c_bus_next(&slot, &owner, &key)) {
        if (owner > 0xFFFFUL || (id != I2C_OWN_ALL && id != owner)) continue;
        for (i = 0; i < n && resolved[i] != owner; i++) ;
        if (i < n) continue;
        {
            struct owner *o;
            struct i2cbus *bus;
            unsigned ack;
            u32 f = irq_save();
            o = find_owner(owner);
            bus = o && !o->fenced ? i2c_bus_live(owner, key) : NULL;
            if (!bus || !i2c_cached_fallback(owner, key, &ack)) {
                irq_restore(f);
                *complete = 0;
                return;
            }
            for (i = 0; i < (int)sizeof(usual); i++)
                if (i2c_address_attached(bus, usual[i]) || address_reserved(o, key, usual[i]))
                    ack &= ~(1U << i);
            irq_restore(f);
            for (i = 0; i < (int)sizeof(usual); i++) {
                if (!(ack & (1U << i))) continue;
                if (*total < max) {
                    struct i2c_inventory_entry *entry = &buf[*total];
                    memset(entry, 0, sizeof(*entry));
                    entry->owner = owner;
                    entry->probed = 1;
                    entry->device.descreg = 0xFFFF;
                    entry->device.addr[0] = usual[i];
                    entry->device.naddr = 1;
                    entry->device.resource[0].addr = usual[i];
                    entry->device.nresource = 1;
                }
                (*total)++;
            }
        }
    }
}

/* Compare declared fields, including the fixed contents of unused slots. */
static int same_device(const struct acpi_hidi2c *a, const struct acpi_hidi2c *b)
{
    unsigned i;
    if (memcmp(a->seg, b->seg, sizeof(a->seg)) ||
        memcmp(a->hid, b->hid, sizeof(a->hid)) ||
        memcmp(a->addr, b->addr, sizeof(a->addr)) ||
        a->naddr != b->naddr || a->speed != b->speed ||
        memcmp(a->bus, b->bus, sizeof(a->bus)) || a->descreg != b->descreg ||
        a->gpin != b->gpin || memcmp(a->gctl, b->gctl, sizeof(a->gctl)) ||
        a->nresource != b->nresource || a->incomplete != b->incomplete ||
        a->gflags != b->gflags) return 0;
    for (i = 0; i < ARRAY_SIZE(a->resource); i++) {
        if (a->resource[i].addr != b->resource[i].addr ||
            memcmp(a->resource[i].path, b->resource[i].path, sizeof(a->resource[i].path)))
            return 0;
    }
    return 1;
}

static void copy_entry(const struct catalog *bank, const struct candidate_row *row,
                       struct i2c_inventory_entry *out)
{
    if (row->firmware != RAW_ROW) {
        *out = bank->firmware[row->firmware];
        return;
    }
    memset(out, 0, sizeof(*out));
    out->owner = bank->owner[row->owner];
    out->probed = 1;
    out->device.descreg = 0xFFFF;
    out->device.addr[0] = out->device.resource[0].addr = row->address;
    out->device.naddr = out->device.nresource = 1;
}

static int row_has_address(const struct catalog *bank, const struct candidate_row *row,
                           unsigned address)
{
    unsigned i;
    if (row->firmware == RAW_ROW) return row->address == address;
    for (i = 0; i < 4; i++)
        if ((row->resources & (1U << i)) &&
            bank->firmware[row->firmware].device.resource[i].addr == address)
            return 1;
    return 0;
}

static int same_route_facts(const struct catalog *bank, const struct candidate_row *r,
                            unsigned a, const struct candidate_row *s, unsigned b)
{
    return bank->rates[r->firmware][a] == bank->rates[s->firmware][b] &&
           same_device(&bank->firmware[r->firmware].device, &bank->firmware[s->firmware].device);
}

static void discard_conflicts(struct catalog *bank)
{
    unsigned i, j, a, out = 0;
    u8 rejected[MAX_ROWS];
    memset(rejected, 0, sizeof(rejected));
    for (i = 0; i < bank->total; i++) {
        const struct candidate_row *r = &bank->rows[i];
        const struct acpi_hidi2c *d = &bank->firmware[r->firmware].device;
        for (a = 0; a < d->nresource; a++) {
            unsigned b;
            if (!(r->resources & (1U << a))) continue;
            for (b = 0; b < a; b++) {
                if (!(r->resources & (1U << b)) || d->resource[a].addr != d->resource[b].addr ||
                    bank->rates[r->firmware][a] == bank->rates[r->firmware][b]) continue;
                rejected[i] |= (1U << a) | (1U << b);
                bank->complete = 0;
            }
        }
        for (j = 0; j < i; j++) {
            const struct candidate_row *s = &bank->rows[j];
            if (r->owner != s->owner || r->key != s->key) continue;
            for (a = 0; a < d->nresource; a++) {
                unsigned address = d->resource[a].addr;
                unsigned b;
                if (!(r->resources & (1U << a)) || !row_has_address(bank, s, address))
                    continue;
                for (b = 0; b < 4; b++) {
                    if (!(s->resources & (1U << b)) ||
                        bank->firmware[s->firmware].device.resource[b].addr != address ||
                        same_route_facts(bank, r, a, s, b)) continue;
                    rejected[i] |= 1U << a;
                    rejected[j] |= 1U << b;
                    bank->complete = 0;
                }
            }
        }
    }
    for (i = 0; i < bank->total; i++) {
        bank->rows[i].resources &= ~rejected[i];
        if (bank->rows[i].resources) bank->rows[out++] = bank->rows[i];
    }
    bank->total = out;
}

/* The firmware scan and controller start paths maintain the route facts. */
static void build_catalog(struct catalog *bank)
{
    int i, n, routes_complete;
    if (!cb) return;
    if (cb->opts & OPT_NOI2C) {
        bank->complete = 1;
        return;
    }
    n = i2c_cached_devices();
    if (n < 0) return;
    bank->complete = n < MAXACPI;
    for (i = 0; i < n && i < MAXACPI; i++) {
        unsigned j, first = bank->total;
        struct i2c_inventory_entry *e = &bank->firmware[i];
        struct acpi_hidi2c *d = &e->device;
        i2c_cached_device(i, d);
        e->owner = i2c_cached_native_owner(i);
#if PLAT_ACPI_IDENT_ENABLED
        bank->identity[i] = i2c_cached_identity(i);
#endif
        if (d->incomplete || !d->nresource || d->nresource > ARRAY_SIZE(d->resource)) {
            bank->complete = 0;
            continue;
        }
        for (j = 0; j < d->nresource; j++) {
            u32 id, key, speed = i2c_cached_speed(i, j);
            unsigned k, row;
            bank->rates[i][j] = speed;
            if (!i2c_cached_route(i, j, &id, &key)) {
                bank->complete = 0;
                continue;
            }
            for (k = 0; k < MAX_OWNERS; k++)
                if (bank->generation[k] && bank->owner[k] == id) break;
            if (k == MAX_OWNERS) continue;
            if (d->resource[j].addr < 0x08 || d->resource[j].addr >= 0x78) {
                bank->complete = 0;
                continue;
            }
            if (!speed) bank->complete = 0;
            if (speed < 100000UL) continue;
            for (row = first; row < bank->total; row++)
                if (bank->rows[row].key == key && bank->rows[row].owner == k) break;
            if (row == bank->total) {
                struct candidate_row *r = &bank->rows[bank->total++];
                r->key = key;
                r->owner = k;
                r->generation = bank->generation[k];
                r->firmware = i;
            }
            bank->rows[row].resources |= 1U << j;
            if (speed >= 400000UL) bank->rows[row].fast_resources |= 1U << j;
        }
    }
    routes_complete = bank->complete;
    discard_conflicts(bank);
    if (routes_complete) {
        static const u8 usual[] = I2C_USUAL_ADDRESSES;
        unsigned ack, k, j;
        int slot = 0, complete = 1;
        u32 id, key;
        while (i2c_bus_next(&slot, &id, &key)) {
            int described = 0;
            if (id > 0xFFFFUL) continue;
            for (k = 0; k < MAX_OWNERS; k++)
                if (bank->generation[k] && bank->owner[k] == id) break;
            if (k == MAX_OWNERS) continue;
            for (i = 0; i < n && !described; i++) {
                const struct acpi_hidi2c *d = &bank->firmware[i].device;
                for (j = 0; j < d->nresource && j < ARRAY_SIZE(d->resource); j++) {
                    u32 owner, route;
                    if (i2c_cached_route(i, j, &owner, &route) && owner == id && route == key) {
                        described = 1;
                        break;
                    }
                }
            }
            if (described) continue;
            if (!i2c_cached_fallback(id, key, &ack)) {
                complete = 0;
                continue;
            }
            for (j = 0; j < ARRAY_SIZE(usual); j++) {
                struct candidate_row *r;
                if (!(ack & (1U << j))) continue;
                if (bank->total == ARRAY_SIZE(bank->rows)) {
                    bank->overflow = 1;
                    return;
                }
                r = &bank->rows[bank->total++];
                r->key = key;
                r->generation = bank->generation[k];
                r->owner = k;
                r->firmware = RAW_ROW;
                r->address = usual[j];
                bank->fallback = 1;
            }
        }
        bank->complete = bank->complete && complete;
    }
}

static void rebuild_catalog(struct owner *starting, u32 generation)
{
    unsigned i, stage = active_catalog ^ 1;
    struct catalog *bank = &catalogs[stage];
    u32 epoch, f;
    int retry, changed;
    do {
        memset(bank, 0, sizeof(*bank));
#if PLAT_ACPI_IDENT_ENABLED
        memset(bank->identity, ACPI_IDENT_NONE, sizeof(bank->identity));
#endif
        f = irq_save();
        epoch = discovery_epoch;
        for (i = 0; i < MAX_OWNERS; i++) {
            struct owner *o = &owners[i];
            if (o == starting && !o->fenced) bank->generation[i] = generation;
            else if (o->state == STARTED && !o->fenced) bank->generation[i] = o->generation;
            if (bank->generation[i]) bank->owner[i] = o->id;
        }
        irq_restore(f);
        build_catalog(bank);
        changed = memcmp(bank, &catalogs[active_catalog], sizeof(*bank)) != 0;
        f = irq_save();
        retry = epoch != discovery_epoch;
        if (!retry) {
            if (starting && !starting->revoked) starting->generation = generation;
            if (catalog_dirty || changed) {
                memset(snapshots, 0, sizeof(snapshots));
                active_catalog = stage;
            }
            catalog_dirty = 0;
        }
        irq_restore(f);
    } while (retry);
}

static int live_registration(int slot)
{
    return !exiting && slot >= 0 && clients[slot].state == REGISTERED &&
           clients[slot].image_refs;
}

static struct snapshot *new_snapshot(struct snapshot *snap, unsigned binding, unsigned ids)
{
    const struct catalog *bank = &catalogs[active_catalog];
    if (!snap || catalog_dirty || bank->overflow ||
        0xFFFFFFFFUL - evidence_sequence <= bank->total + ids) return NULL;
    snap->cookie = ++evidence_sequence;
    evidence_sequence += bank->total + ids;
    snap->catalog = active_catalog;
    snap->total = bank->total;
    snap->complete = bank->complete;
    snap->fallback = bank->fallback;
    snap->binding = binding;
    return snap;
}

int i2cif_target_inventory(const struct i2c_client *client, u32 *cookie, u16 index,
                          struct i2c_inventory_entry *entry, u32 *evidence,
                          u16 *total, u8 *complete, u8 *fallback)
{
    u32 value = cookie ? *cookie : 0;
    struct snapshot *snap = NULL, *available = NULL;
    const struct catalog *bank;
    int result = PLAT_I2C_NOT_READY, slot, i;
    u32 f;
    if (cookie) *cookie = 0;
    if (entry) memset(entry, 0, sizeof(*entry));
    if (evidence) *evidence = 0;
    if (total) *total = 0;
    if (complete) *complete = 0;
    if (fallback) *fallback = 0;
    f = irq_save();
    sweep_pending(&f);
    slot = client ? client_index(client) : -1;
    if (!live_registration(slot)) goto done;
    for (i = 0; i < SNAPSHOTS_PER_CLIENT; i++) {
        struct snapshot *s = &snapshots[slot][i];
        if (!s->cookie) available = s;
        else if (!s->binding && s->cookie == value) snap = s;
    }
    if (value && !snap) goto done;
    if (snap && !index && !entry && !evidence && !total && !complete && !fallback) {
        snap->cookie = 0;
        result = PLAT_I2C_OK;
        goto done;
    }
    result = PLAT_I2C_ERR;
    if (!cookie || !entry || !evidence || !total || !complete || !fallback ||
        (!value && index)) goto done;
    if (catalog_dirty) {
        result = PLAT_I2C_NOT_READY;
        goto done;
    }
    bank = &catalogs[active_catalog];
    if (!snap) {
        snap = new_snapshot(available, 0, 0);
        if (!snap) goto done;
    }
    *cookie = snap->cookie;
    *total = snap->total;
    *complete = snap->complete;
    *fallback = snap->fallback;
    result = PLAT_I2C_NO_TARGET;
    if (index < snap->total) {
        copy_entry(bank, &bank->rows[index], entry);
        *evidence = snap->cookie + 1 + index;
        result = PLAT_I2C_OK;
    }
done:
    irq_restore(f);
    return result;
}

static struct snapshot *evidence_snapshot(int slot, u32 evidence, unsigned binding)
{
    unsigned i;
    for (i = 0; i < SNAPSHOTS_PER_CLIENT; i++) {
        struct snapshot *s = &snapshots[slot][i];
        if (s->binding == binding && s->cookie && evidence > s->cookie && evidence - s->cookie <= s->total)
            return s;
    }
    return NULL;
}

/* Open requires an unfenced owner throughout pin preparation. */
static int target_preparation_live(void *ctx)
{
    const struct target_slot *t = ctx;
    struct owner *o = find_owner(t->owner);
    return (t->state == LIVE || t->state == PREPARING) &&
           o && o->state == STARTED && !o->fenced && o->generation == t->generation;
}

struct pin_preparation {
    struct target_slot *target;
    u32 evidence, cookie;
};

static int preparing_gpio_live(void *ctx)
{
    const struct pin_preparation *p = ctx;
    const struct target_slot *t = p->target;
    struct snapshot *snap = evidence_snapshot(t->client, p->evidence, t->binding);
    return target_preparation_live(p->target) && snap && snap->cookie == p->cookie;
}

static void prepare_target_pins(struct target_slot *t, const struct i2c_inventory_entry *entry,
                                unsigned resource, u32 evidence, u32 cookie)
{
    struct gpio_pin_resource pins[2];
    struct pin_preparation prep;
    unsigned i;
    u32 f;
    t->pins[0].status = t->pins[1].status = PLAT_I2C_NO_TARGET;
    f = irq_save();
    if (pin_preparing || !target_preparation_live(t) || entry->probed || entry->device.incomplete) {
        irq_restore(f);
        return;
    }
    pin_preparing = 1;
    irq_restore(f);
    memset(pins, 0, sizeof(pins));
    acpi_target_gpio(&entry->device, resource, pins);
    prep.target = t;
    prep.evidence = evidence;
    prep.cookie = cookie;
    for (i = 0; i < ARRAY_SIZE(pins); i++) {
        int rc = PLAT_I2C_NO_TARGET;
        if (pins[i].path[0])
            rc = gpio_grant_prepare(&t->pins[i], &pins[i], t->generation,
                                    preparing_gpio_live, &prep);
        t->pins[i].status = (signed char)rc;
        if (rc == PLAT_I2C_NOT_READY) break;
    }
    f = irq_save();
    pin_preparing = 0;
    irq_restore(f);
}

static int same_granted_pin(const struct gpio_grant *a, const struct gpio_grant *b)
{
    return a->map && a->map == b->map && a->offset == b->offset;
}

static void publish_target_pins(struct target_slot *t)
{
    unsigned i, j, k;
    if (same_granted_pin(&t->pins[0], &t->pins[1])) {
        drop_target_pins(t);
        t->pins[0].status = t->pins[1].status = PLAT_I2C_NO_TARGET;
        return;
    }
    for (i = 0; i < ARRAY_SIZE(t->pins); i++) {
        struct gpio_grant *pin = &t->pins[i];
        for (j = 0; pin->map && j < ARRAY_SIZE(targets); j++) {
            const struct target_slot *other = &targets[j];
            if (other == t || (other->state != LIVE && !other->inflight)) continue;
            for (k = 0; k < ARRAY_SIZE(other->pins); k++) {
                if (!same_granted_pin(pin, &other->pins[k])) continue;
                gpio_grant_drop(pin);
                pin->status = PLAT_I2C_NO_TARGET;
                break;
            }
        }
        if (pin->map)
            t->info.Capabilities |= i ? PLAT_I2C_CAP_RESET : PLAT_I2C_CAP_INTERRUPT;
    }
}

#ifdef I2CIF_TARGET_AML
#define TARGET_METHOD_CAPS (PLAT_I2C_CAP_STA | PLAT_I2C_CAP_PS0 | PLAT_I2C_CAP_PS3 | PLAT_I2C_CAP_INI)

static void prepare_target_methods(struct target_slot *t,
                                   const struct i2c_inventory_entry *entry, unsigned route)
{
    u8 available;
    if (entry->probed || entry->device.incomplete) return;
    available = i2cif_method_scope(&entry->device, route, &t->method_scope, &t->method_denied);
    if (!t->method_scope) {
        t->method_denied = 0;
        return;
    }
    t->info.Capabilities |= available & TARGET_METHOD_CAPS & ~t->method_denied;
}
#endif

static int open_target(const struct i2c_client *client, unsigned binding, i2c_handle handle,
                     const struct i2c_inventory_entry *entry, u32 evidence,
                     u8 address, u8 speed, PLAT_I2C_TARGET *token, PLAT_I2C_TARGET_INFO *info)
{
    struct i2c_inventory_entry copy;
    struct snapshot *snap;
    const struct catalog *bank;
    const struct candidate_row *row;
    struct target_slot *t = NULL;
    struct i2cbus *bus;
    struct owner *o;
    u32 f, key, generation, cookie;
    int slot, result = PLAT_I2C_NOT_READY;
    unsigned i, resource = 0;
    if (token) *token = 0;
    if (info) memset(info, 0, sizeof(*info));
    f = irq_save();
    sweep_pending(&f);
    slot = binding ? bindings[binding - 1].client : client ? client_index(client) : -1;
    if (!live_registration(slot) || catalog_dirty || (dos_delivery && !poll_context)) goto done;
    snap = evidence_snapshot(slot, evidence, binding);
    if (!snap) goto done;
    cookie = snap->cookie;
    bank = &catalogs[snap->catalog];
    row = &bank->rows[evidence - cookie - 1];
    generation = row->generation;
    key = row->key;
    o = &owners[row->owner];
    if (o->state != STARTED || o->fenced || o->generation != generation) goto done;
    for (i = 0; i < MAX_HANDLES; i++)
        if (handle && handles[i].token == handle && handles[i].key == key &&
            handles[i].owner == o->id) break;
    if (!binding && i == MAX_HANDLES) goto done;
    result = PLAT_I2C_ERR;
    if (!entry || !token || !info || address < 0x08 || address >= 0x78 ||
        speed > PLAT_I2C_SPEED_FAST) goto done;
    copy_entry(bank, row, &copy);
    if (entry->owner != copy.owner || entry->probed != copy.probed ||
        !same_device(&entry->device, &copy.device) || !row_has_address(bank, row, address))
        goto done;
    if (row->firmware != RAW_ROW) {
        while (!(row->resources & (1U << resource)) ||
               copy.device.resource[resource].addr != address) resource++;
    }
    if (speed == PLAT_I2C_SPEED_FAST && !(row->fast_resources & (1U << resource))) goto done;
    result = PLAT_I2C_NOT_READY;
    bus = i2c_bus_live(o->id, key);
    if (!bus || i2c_intree_held() || i2c_address_attached(bus, address) ||
        address_reserved(o, key, address) || (!binding && handles[i].inflight)) goto done;
    /* Native probes have no handle admission. */
    if (o->inflight) {
        unsigned scoped = 0;
        for (i = 0; i < ARRAY_SIZE(targets); i++)
            if (targets[i].owner == o->id && targets[i].generation == generation)
                scoped += targets[i].inflight;
        for (i = 0; i < MAX_HANDLES; i++) {
            if (handles[i].owner != o->id) continue;
            if (handles[i].key == key && handles[i].inflight) goto done;
            scoped += handles[i].inflight;
        }
        if (o->inflight != scoped) goto done;
    }
    result = PLAT_I2C_ERR;
    for (i = 0; i < ARRAY_SIZE(targets); i++)
        if (targets[i].state == TARGET_FREE) { t = &targets[i]; break; }
    if (!t || target_sequence == 0xFFFFFFFFUL) goto done;
    t->token = ++target_sequence;
    t->owner = o->id;
    t->key = key;
    t->generation = generation;
    t->client = slot;
    t->binding = binding;
    if (binding) bindings[binding - 1].targets++;
    t->address = address;
    t->firmware = row->firmware;
    t->state = PREPARING;
    t->inflight = 1;
    clients[slot].holds++;
    clients[slot].admissions++;
    o->inflight++;
    irq_restore(f);

#ifdef I2CIF_TEST_HOOKS
    if (test_prepare) test_prepare();
#endif
    prepare_target_pins(t, &copy, resource, evidence, cookie);
#ifdef I2CIF_TARGET_AML
    prepare_target_methods(t, &copy, resource);
#endif
    f = irq_save();
    result = PLAT_I2C_NOT_READY;
    snap = evidence_snapshot(slot, evidence, binding);
    if (t->state == PREPARING && live_registration(slot) && snap && snap->cookie == cookie &&
        !o->fenced && o->generation == generation) {
        t->info.Address = address;
        t->info.Speed = speed;
        if (!copy.probed && copy.device.descreg != 0xFFFF) {
            t->info.RegisterCount = 1;
            t->info.Registers[0] = copy.device.descreg;
        }
        publish_target_pins(t);
        t->state = LIVE;
        *token = t->token;
        *info = t->info;
        result = PLAT_I2C_OK;
    } else {
        t->state = CLOSING;
        t->token = 0;
        drop_target_pins(t);
    }
    t->inflight--;
    clients[slot].admissions--;
    o->inflight--;
    sweep_pending(&f);
done:
    irq_restore(f);
    return result;
}

int i2cif_target_open(const struct i2c_client *client, i2c_handle handle,
                     const struct i2c_inventory_entry *entry, u32 evidence,
                     u8 address, u8 speed, PLAT_I2C_TARGET *token, PLAT_I2C_TARGET_INFO *info)
{
    return open_target(client, 0, handle, entry, evidence, address, speed, token, info);
}

static int target_matches(const struct target_slot *t, int slot, const PLAT_I2C_BUS *bus)
{
    if (t->binding) return bus == &bindings[t->binding - 1].bus;
    return !bus && slot >= 0 && t->client == (unsigned)slot;
}

static void close_target(const struct i2c_client *client, const PLAT_I2C_BUS *bus,
                         PLAT_I2C_TARGET token)
{
    u32 f = irq_save();
    unsigned i;
    int slot, wait = !locked && (f & 0x200);
    sweep_pending(&f);
    slot = client ? client_index(client) : -1;
    for (i = 0; (slot >= 0 || bus) && token && i < ARRAY_SIZE(targets); i++) {
        struct target_slot *t = &targets[i];
        unsigned elapsed = 0;
        if (t->token != token || !target_matches(t, slot, bus) ||
            (t->state != LIVE && t->state != REVOKED)) continue;
        t->token = 0;
        t->attached = 0;
        t->state = CLOSING;
        while (wait && t->state == CLOSING && t->inflight && elapsed < DW_TARGET_DRAIN_MS) {
            irq_restore(f);
            mdelay(1);
            elapsed++;
            f = irq_save();
        }
        break;
    }
    if (wait) sweep_pending(&f);
    irq_restore(f);
}

void i2cif_target_close(const struct i2c_client *client, PLAT_I2C_TARGET token)
{
    close_target(client, NULL, token);
}

static struct target_slot *live_target(int slot, const PLAT_I2C_BUS *bus, PLAT_I2C_TARGET token)
{
    unsigned i;
    if (!token || (!bus && !live_registration(slot)) || (dos_delivery && !poll_context))
        return NULL;
    for (i = 0; i < ARRAY_SIZE(targets); i++) {
        struct target_slot *t = &targets[i];
        if (t->state == LIVE && t->token == token && target_matches(t, slot, bus) &&
            live_registration(t->client))
            return t;
    }
    return NULL;
}

struct target_transfer {
    struct target_slot *target;
    struct owner *owner;
};

/* Admission and request MMIO use this predicate under the IRQ gate. */
static int target_transfer_live(void *ctx)
{
    const struct target_transfer *scope = ctx;
    const struct target_slot *t = scope->target;
    const struct owner *o = scope->owner;
    return t->state == LIVE && o && !o->revoked &&
           (o->state == STARTED || o->state == STOPPING) &&
           o->generation == t->generation;
}

static int target_gpio(const struct i2c_client *client, const PLAT_I2C_BUS *bus,
                       PLAT_I2C_TARGET token,
                      u8 op, u8 *value)
{
    struct target_slot *t;
    struct target_transfer scope;
    struct owner *o;
    const struct gpio_grant *pin;
    u8 level = 0;
    u32 f;
    int slot, result = PLAT_I2C_NOT_READY;
    if (value) *value = 0;
    f = irq_save();
    sweep_pending(&f);
    slot = client ? client_index(client) : -1;
    t = live_target(slot, bus, token);
    if (!t) goto done;
    slot = t->client;
    scope.target = t;
    scope.owner = o = find_owner(t->owner);
    if (!target_transfer_live(&scope)) goto done;
    if (op > PLAT_I2C_GPIO_HAS_RESET ||
        ((op == PLAT_I2C_GPIO_INTERRUPT || op == PLAT_I2C_GPIO_HAS_RESET) != (value != NULL))) {
        result = PLAT_I2C_ERR;
        goto done;
    }
    if (t->polling) goto done;
    pin = &t->pins[op != PLAT_I2C_GPIO_INTERRUPT];
    result = pin->status;
    if (result != PLAT_I2C_OK) goto done;
    t->inflight++;
    o->inflight++;
    clients[slot].admissions++;
    irq_restore(f);

    result = gpio_grant_access(pin, t->generation, op, value ? &level : NULL, target_transfer_live, &scope);

    f = irq_save();
    if (!target_transfer_live(&scope)) result = PLAT_I2C_NOT_READY;
    if (result == PLAT_I2C_OK && value) *value = level;
    clients[slot].admissions--;
    o->inflight--;
    t->inflight--;
    sweep_pending(&f);
done:
    irq_restore(f);
    return result;
}

/* Resolve direct scope and the current owner grant under the IRQ gate. */
static int lookup_target_scope(const struct i2c_client *client, const PLAT_I2C_BUS *bus,
                               PLAT_I2C_TARGET token,
                               struct target_transfer *scope)
{
    scope->target = live_target(client ? client_index(client) : -1, bus, token);
    if (!scope->target) return 0;
    scope->owner = find_owner(scope->target->owner);
    return target_transfer_live(scope);
}

static int target_evaluate(const struct i2c_client *client, const PLAT_I2C_BUS *bus,
                        PLAT_I2C_TARGET token,
                          u8 method, u32 *sta)
{
    struct target_transfer scope;
    u32 f;
    int result = PLAT_I2C_NOT_READY;
#ifdef I2CIF_TARGET_AML
    struct target_slot *t;
    u8 cap;
    I2C_METHOD_OUTCOME outcome;
    u32 status = 0;
#endif

    if (sta) *sta = 0;
    f = irq_save();
    sweep_pending(&f);
    if (!lookup_target_scope(client, bus, token, &scope)) goto done;
    if (method > PLAT_I2C_METHOD_INI || ((method == PLAT_I2C_METHOD_STA) != (sta != NULL))) {
        result = PLAT_I2C_ERR;
        goto done;
    }
    result = PLAT_I2C_UNSUPPORTED;
#ifdef I2CIF_TARGET_AML
    t = scope.target;
    cap = (u8)(PLAT_I2C_CAP_STA << method);
    if (t->method_denied & cap) {
        result = PLAT_I2C_DENIED;
        goto done;
    }
    if (!(t->info.Capabilities & cap)) goto done;
    result = PLAT_I2C_NOT_READY;
    if (t->polling || method_executing || dos_delivery || !(f & 0x200)) goto done;

    method_executing = 1;
    t->inflight++;
    scope.owner->inflight++;
    clients[t->client].admissions++;
    irq_restore(f);

    outcome = i2cif_method_execute(t->method_scope, method, sta ? &status : NULL,
                                   target_transfer_live, &scope);

    f = irq_save();
    if (target_transfer_live(&scope)) {
        switch (outcome) {
        case I2C_METHOD_OK:
            result = PLAT_I2C_OK;
            if (sta) *sta = status & 0x1FUL;
            break;
        case I2C_METHOD_UNSUPPORTED: result = PLAT_I2C_UNSUPPORTED; break;
        case I2C_METHOD_DENIED: result = PLAT_I2C_DENIED; break;
        case I2C_METHOD_WAKE_FAILED: result = PLAT_I2C_WAKE_FAILED; break;
        default: result = PLAT_I2C_ERR; break;
        }
    }
    clients[t->client].admissions--;
    scope.owner->inflight--;
    t->inflight--;
    method_executing = 0;
    sweep_pending(&f);
#endif
done:
    irq_restore(f);
    return result;
}

enum { TARGET_SYNC_XFER = -1, TARGET_WRITE_READ = -2 };

static int target_request(const struct i2c_client *client, const PLAT_I2C_BUS *bus,
                          PLAT_I2C_TARGET token, int op,
                          const u8 *w, u16 wn, u8 *r, u16 rn, u16 *used, u8 *no_bytes)
{
    struct i2c_dw_outcome out;
    struct target_transfer scope;
    struct i2c_dw_grant grant;
    struct target_slot *t;
    struct owner *o;
    struct i2cbus *controller;
    u16 local_used;
    u8 local_no_bytes;
    u32 f;
    int result = PLAT_I2C_NOT_READY;
    if (!used) used = &local_used;
    if (!no_bytes) no_bytes = &local_no_bytes;
    *used = 0;
    *no_bytes = 0;
    f = irq_save();
    sweep_pending(&f);
    if (!lookup_target_scope(client, bus, token, &scope)) goto done;
    t = scope.target;
    o = scope.owner;
    if (op != TARGET_SYNC_XFER && op != TARGET_WRITE_READ && op != PLAT_I2C_POLL_START) {
        result = op == PLAT_I2C_POLL_COLLECT || (op == PLAT_I2C_POLL_DRAIN && !r && !rn)
                 ? PLAT_I2C_IDLE : PLAT_I2C_ERR;
        goto done;
    }
    if ((wn && !w) || (rn && !r) || (!wn && !rn) ||
        (op == TARGET_WRITE_READ && (!wn || !rn)) ||
        DW_TARGET_WIRE_BUDGET_MS(t->info.Speed, wn, rn) > DW_TARGET_MAX_MS) {
        result = PLAT_I2C_ERR;
        goto done;
    }
    if (t->polling || (op == PLAT_I2C_POLL_START && t->inflight)) {
        *no_bytes = 1;
        goto done;
    }
    controller = i2c_bus_live(t->owner, t->key);
    if (!controller) {
        result = I2cMapResult(I2C_IF_NOT_READY, I2C_ISSUE_NONE, I2C_REVOKE_NONE,
                              NULL, no_bytes);
        goto done;
    }
    grant.live = target_transfer_live;
    grant.ctx = &scope;
    grant.reserved = op == PLAT_I2C_POLL_START;
    if (grant.reserved && !i2c_dw_claim(controller)) {
        *no_bytes = 1;
        goto done;
    }
    t->polling = grant.reserved;
    t->inflight++;
    o->inflight++;
    clients[t->client].admissions++;
    irq_restore(f);

    i2c_dw_target_xfer(controller, t->address, t->info.Speed, w, wn, r, rn, &grant, &out);

    f = irq_save();
    if (out.revoked == I2C_REVOKE_NONE && !target_transfer_live(&scope))
        out.revoked = I2C_TRANSFER_LOSS(out.issue);
    result = I2cMapResult(out.native, out.issue, out.revoked, out.typed, no_bytes);
    if (result == PLAT_I2C_OK) *used = out.used;
    if (grant.reserved) i2c_dw_release(controller);
    t->polling = 0;
    clients[t->client].admissions--;
    o->inflight--;
    t->inflight--;
    sweep_pending(&f);
done:
    irq_restore(f);
    return result;
}

int i2cif_target_xfer(const struct i2c_client *client, PLAT_I2C_TARGET token,
                      const u8 *w, u16 wn, u8 *r, u16 rn, u16 *used, u8 *no_bytes)
{
    return target_request(client, NULL, token, TARGET_SYNC_XFER, w, wn, r, rn, used, no_bytes);
}

int i2cif_target_poll(const struct i2c_client *client, PLAT_I2C_TARGET token, u8 op,
                      u8 *buf, u16 len, u16 *used, u8 *no_bytes)
{
    return target_request(client, NULL, token, op, NULL, 0, buf, len, used, no_bytes);
}

static int target_state(const struct i2c_client *client, const PLAT_I2C_BUS *bus,
                        PLAT_I2C_TARGET token)
{
    struct target_transfer scope;
    u32 f = irq_save();
    int ready;
    sweep_pending(&f);
    ready = lookup_target_scope(client, bus, token, &scope);
    irq_restore(f);
    return ready ? PLAT_I2C_OK : PLAT_I2C_NOT_READY;
}

static void target_attached(const struct i2c_client *client, const PLAT_I2C_BUS *bus,
                        PLAT_I2C_TARGET token)
{
    struct target_transfer scope;
    u32 f = irq_save();
    sweep_pending(&f);
    if (lookup_target_scope(client, bus, token, &scope)) scope.target->attached = 1;
    irq_restore(f);
}

int i2cif_target_gpio(const struct i2c_client *client, PLAT_I2C_TARGET token, u8 op, u8 *value)
{
    return target_gpio(client, NULL, token, op, value);
}

int i2cif_target_evaluate(const struct i2c_client *client, PLAT_I2C_TARGET token, u8 method, u32 *sta)
{
    return target_evaluate(client, NULL, token, method, sta);
}

int i2cif_target_state(const struct i2c_client *client, PLAT_I2C_TARGET token)
{
    return target_state(client, NULL, token);
}

void i2cif_target_attached(const struct i2c_client *client, PLAT_I2C_TARGET token)
{
    target_attached(client, NULL, token);
}

int i2cif_target_methods_ready(const struct i2c_client *client, PLAT_I2C_TARGET token, u8 required)
{
    struct target_transfer scope;
    u32 f = irq_save();
    int ready;
    sweep_pending(&f);
    ready = lookup_target_scope(client, NULL, token, &scope) &&
            (scope.target->info.Capabilities & required) == required;
    irq_restore(f);
    return ready;
}

static void attach(struct owner *o, int i, int resumed)
{
    u32 f = irq_save();
    const struct i2c_client *client = clients[i].state == REGISTERED ? clients[i].client : NULL;
    void (*callback)(u32) = NULL;
    if (client) {
        unsigned bit = 1U << i;
        if (!(o->attached & bit)) {
            o->attached |= bit;
            callback = client->attach;
        } else if (resumed) {
            callback = client->resume;
        }
    }
    if (callback) clients[i].callbacks++;
    irq_restore(f);
    if (callback) {
        callback(o->id);
        f = irq_save();
        clients[i].callbacks--;
        sweep(&f);
        irq_restore(f);
    }
}

static void start(u32 id)
{
    u32 f = irq_save();
    struct owner *o;
    int i, resumed;
    u32 generation = 0;
    /* The grant may have been revoked since dispatch checked the head. */
    for (i = 1; i < (int)count; i++) {
        const struct event *e = &pending[(head + i) % QUEUE_SLOTS];
        if (e->kind != START && e->kind != NOTIFY_SHUTDOWN && !e->hw &&
            same_scope(e->owner, id)) break;
    }
    if (lost_pending(id) || i < (int)count) {
        irq_restore(f);
        return;
    }
    o = find_owner(id);
    resumed = o && o->state == SUSPENDED;
    if (!o) {
        for (i = 0; i < MAX_OWNERS && owners[i].state != FREED; i++) ;
        if (i < MAX_OWNERS) {
            o = &owners[i];
            memset(o, 0, sizeof(*o));
            o->id = id;
            o->order = ++start_order;
        }
    }
    if (o) {
        if (resumed || o->state == FREED) {
            o->generation = 0;
            o->revoked = o->fenced = 0;
            if (generation_sequence != 0xFFFFFFFFUL) generation = ++generation_sequence;
        } else generation = o->generation;
        o->state = STARTED;
        shutdown_notified = 0;
    }
    irq_restore(f);
    if (o) rebuild_catalog(o, generation);
    for (i = 0; o && i < MAX_CLIENTS; i++) attach(o, i, resumed);
}

static void close_owner(struct owner *o, int suspend, int hw)
{
    u32 f = irq_save();
    int i;
    if (suspend && o->state == SUSPENDED) {
        irq_restore(f);
        return;
    }
    fence_scope(o->id, 0);
    if (o->state == STARTED) o->state = STOPPING;
    irq_restore(f);
    for (i = 0; i < MAX_CLIENTS; i++) {
        const struct i2c_client *client;
        f = irq_save();
        client = (o->attached & (1U << i)) && clients[i].state == REGISTERED ?
                 clients[i].client : NULL;
        if (client) clients[i].callbacks++;
        if (o->revoked) hw = 0;
        irq_restore(f);
        if (!client) continue;
        if (suspend) {
            if (client->suspend) client->suspend(o->id);
        } else if (client->detach) {
            client->detach(o->id, hw);
        }
        f = irq_save();
        clients[i].callbacks--;
        sweep(&f);
        irq_restore(f);
    }
    f = irq_save();
    for (i = 0; i < I2CIF_TARGET_SLOTS; i++)
        if (targets[i].owner == o->id && targets[i].generation == o->generation)
            revoke_target(&targets[i]);
    o->state = suspend ? SUSPENDED : CLOSED;
    if (!suspend) {
        o->attached = 0;
        memset(o->refs, 0, sizeof(o->refs));
        for (i = 0; i < MAX_HANDLES; i++)
            if (handles[i].owner == o->id) handles[i].token = 0;
    }
    irq_restore(f);
}

/* Call with interrupts masked. */
static int transfers_pending(u32 id)
{
    int i;
    for (i = 0; i < MAX_OWNERS; i++)
        if ((id == I2C_OWN_ALL || owners[i].id == id) && owners[i].inflight) return 1;
    return 0;
}

/* Call with interrupts masked. */
static int targets_pending(u32 id)
{
    unsigned i;
    for (i = 0; i < ARRAY_SIZE(targets); i++)
        if (targets[i].inflight && (id == I2C_OWN_ALL || targets[i].owner == id)) return 1;
    return 0;
}

static int drained(u32 id, int wait)
{
    int elapsed = 0, limit = I2C_IF_DRAIN_MS;
    for (;;) {
        u32 f = irq_save();
        int busy = transfers_pending(id);
        if (elapsed == I2C_IF_DRAIN_MS && targets_pending(id)) limit = DW_TARGET_DRAIN_MS;
        irq_restore(f);
        if (!busy) return 1;
        /* A stop can interrupt its own transfer. In that context leave
           the owner closed and let the host retry without spinning. */
        if (!wait || !(f & 0x200)) return 0;
        if (elapsed == limit) {
            timeouts++;
            return 0;
        }
        mdelay(1);
        elapsed++;
    }
}

/* Call with interrupts masked. */
static int image_busy(void)
{
    int i;
    if (locked || count || nlost || i2c_intree_held() || transfers_pending(I2C_OWN_ALL)) return 1;
    for (i = 0; i < MAX_CLIENTS; i++)
        if (clients[i].image_refs || clients[i].holds || clients[i].callbacks ||
            clients[i].admissions || clients[i].state == CLIENT_FINALIZING) return 1;
    return 0;
}

int i2cif_image_busy(void)
{
    u32 f = irq_save();
    int busy = exiting || image_busy();
    irq_restore(f);
    return busy;
}

int i2cif_reserve_exit(void)
{
    u32 f = irq_save();
    int reserved = !exiting;
    if (reserved) {
        exiting = 1;
        /* This is the last veto. The queue is idle and both transfer entry
           points are closed, so teardown can drain its events synchronously. */
        if (image_busy()) reserved = exiting = 0;
    }
    irq_restore(f);
    return reserved;
}

void i2cif_image_ready(void)
{
    u32 f = irq_save();
    exiting = 0;
    irq_restore(f);
}

static int deliver(struct event *e, int wait)
{
    int i, all = e->owner == I2C_OWN_ALL;
    int suspend = e->kind == SUSPEND;
    if (e->kind == START) {
        if (i2c_intree_held()) return 0;
        start(e->owner);
        return 1;
    }
    if (e->kind != NOTIFY_SHUTDOWN && i2c_intree_held()) return 0;
    if (catalog_dirty && e->kind != NOTIFY_SHUTDOWN) rebuild_catalog(NULL, 0);
    if ((e->kind == SHUTDOWN || e->kind == NOTIFY_SHUTDOWN) && !shutdown_notified) {
        shutdown_notified = 1;
        for (i = 0; i < MAX_CLIENTS; i++) {
            u32 f = irq_save();
            const struct i2c_client *c = clients[i].state == REGISTERED ? clients[i].client : NULL;
            if (c && c->shutdown) {
                clients[i].callbacks++;
                irq_restore(f);
                c->shutdown();
                f = irq_save();
                clients[i].callbacks--;
                sweep(&f);
            }
            irq_restore(f);
        }
    }
    if (e->kind == NOTIFY_SHUTDOWN) return 1;
    if (!e->closed) {
        for (i = 0; i < MAX_OWNERS; i++) {
            struct owner *o = &owners[i];
            if (o->state != FREED && (all || o->id == e->owner))
                close_owner(o, suspend, e->hw && o->state != SUSPENDED);
        }
        e->closed = 1;
    }
    if (!drained(e->owner, wait) || i2c_intree_held()) return 0;
    {
        u32 f = irq_save();
        sweep(&f);
        irq_restore(f);
    }
    if (e->finish) {
        int hw = e->hw;
        u32 f = irq_save();
        for (i = 0; hw && i < MAX_OWNERS; i++)
            if (owners[i].state != FREED && (all || owners[i].id == e->owner) &&
                owners[i].revoked) hw = 0;
        irq_restore(f);
        e->finish(e->owner, hw);
    }
    if (!suspend) {
        u32 f = irq_save();
        for (i = 0; i < MAX_OWNERS; i++)
            if (all || owners[i].id == e->owner) owners[i].state = FREED;
        irq_restore(f);
    }
    return 1;
}

/* Keep the head in place until teardown can run. Callbacks may enqueue
   more work, but only the current dispatcher can advance the head. */
static int dispatch(int wait)
{
    u32 f = irq_save();
    sweep(&f);
again:
    while (count || nlost) {
        int queued = count != 0;
        struct event *e = queued ? &pending[head] : &lost[0];
        int revoked = queued && lost_pending(e->owner);
        int held = nlost && i2c_intree_held();

        /* A queued START predates the lost teardown of that grant. */
        if (revoked && e->kind != START) e->hw = 0;
        irq_restore(f);
        if (held || (!(revoked && e->kind == START) && !deliver(e, wait))) {
            unsigned i;
            f = irq_save();
            /* Closing admission is insufficient if the host can release
               a grant before the admitted transfer returns. */
            for (i = 0; i < count; i++) {
                struct event *next = &pending[(head + i) % QUEUE_SLOTS];
                if (next->kind == STOP || next->kind == SUSPEND || next->kind == SHUTDOWN) {
                    next->hw = 0;
                    fence_scope(next->owner, 1);
                }
            }
            locked = 0;
            irq_restore(f);
            return 0;
        }
        f = irq_save();
        sweep(&f);
        if (queued) {
            head = (head + 1) % QUEUE_SLOTS;
            count--;
        } else {
            lost[0] = lost[--nlost];
        }
    }
    if (catalog_dirty && !i2c_intree_held()) {
        irq_restore(f);
        rebuild_catalog(NULL, 0);
        f = irq_save();
        if (count || nlost) goto again;
    }
    locked = 0;
    irq_restore(f);
    return 1;
}

static int queue(enum event_kind kind, u32 owner, int hw, i2cif_finish finish, int defer)
{
    u32 f = irq_save();
    unsigned n;
    int teardown = kind == STOP || kind == SUSPEND;
    int revoke;
    if (dos_delivery && !poll_context) defer = 1;
    revoke = (teardown || kind == SHUTDOWN) && (!hw || defer);
    if (teardown || kind == SHUTDOWN) fence_scope(owner, revoke);
    if (revoke) {
        hw = 0;
        for (n = 0; n < count; n++) {
            struct event *e = &pending[(head + n) % QUEUE_SLOTS];
            if (e->kind != START && e->kind != NOTIFY_SHUTDOWN &&
                same_scope(e->owner, owner)) e->hw = 0;
        }
    }
    for (n = count; n > 0; n--) {
        struct event *e = &pending[(head + n - 1) % QUEUE_SLOTS];
        if (same_scope(e->owner, owner)) {
            if (e->owner == owner && e->kind == kind && e->finish == finish) {
                /* A resource revocation can arrive while draining. */
                if (!hw) e->hw = 0;
                break;
            }
            n = 0;
            break;
        }
    }
    if (!n) {
        struct event *e;
        /* Keep a stop slot per controller even if other events are backed
           up. Only stops can enter the reserve, so no START can split them. */
        if (count >= MAX_PENDING && kind == STOP && !find_owner(owner)) {
            for (n = 0; n < count; n++) {
                const struct event *queued = &pending[(head + n) % QUEUE_SLOTS];
                if (queued->kind == START && queued->owner == owner) break;
            }
            if (n == count) {
                if (!revoke) fence_scope(owner, 1);
                remember_lost(kind, owner, finish);
                irq_restore(f);
                return !defer;
            }
        }
        if (count == QUEUE_SLOTS || (count >= MAX_PENDING && kind != STOP)) {
            if (teardown || kind == SHUTDOWN) {
                if (!revoke) fence_scope(owner, 1);
                remember_lost(kind, owner, finish);
            }
            irq_restore(f);
            kprintf("i2c: interface lifecycle queue full\n");
            return 0;
        }
        e = &pending[(head + count++) % QUEUE_SLOTS];
        e->kind = kind;
        e->owner = owner;
        e->hw = hw;
        e->finish = finish;
        e->closed = 0;
    }
    if (locked || defer) {
        irq_restore(f);
        return 0;
    }
    locked = 1;
    irq_restore(f);
    return dispatch(1);
}

int i2cif_stop_pending(u32 owner)
{
    u32 f = irq_save();
    unsigned i;
    int stopping = owner == I2C_OWN_ALL ? nlost != 0 : lost_pending(owner);
    for (i = 0; !stopping && i < count; i++) {
        const struct event *e = &pending[(head + i) % QUEUE_SLOTS];
        if (e->kind != START && same_scope(e->owner, owner)) {
            stopping = 1;
            break;
        }
    }
    irq_restore(f);
    return stopping;
}

void i2cif_dos_mode(void)
{
    u32 f = irq_save();
    dos_delivery = 1;
    irq_restore(f);
}

int i2cif_poll_context(int active)
{
    u32 f = irq_save();
    int previous = poll_context;
    poll_context = active;
    irq_restore(f);
    return previous;
}

void i2cif_pump(void)
{
    u32 f = irq_save();
    int run = !locked && (!dos_delivery || poll_context);
    if (run) locked = 1;
    else sweep_pending(&f);
    irq_restore(f);
    if (run) dispatch(0);
}

static int register_client(const struct i2c_client *client)
{
    u32 f, after = 0;
    int i, j;
    for (;;) {
        f = irq_save();
        i = client ? client_index(client) : -1;
        if (exiting || (dos_delivery && !poll_context) || i < 0 || !clients[i].image_refs ||
            clients[i].state == RETIRING || clients[i].state == CLIENT_FINALIZING ||
            (locked && clients[i].state != REGISTERED)) {
            irq_restore(f);
            return I2C_IF_NOT_READY;
        }
        if (clients[i].state == REGISTERED) {
            irq_restore(f);
            return 0;
        }
        locked = 1;
        if (!count && !nlost) break;
        irq_restore(f);
        if (!dispatch(1)) return I2C_IF_NOT_READY;
    }
    clients[i].state = REGISTERED;
    irq_restore(f);
    for (;;) {
        struct owner *next = NULL;
        for (j = 0; j < MAX_OWNERS; j++) {
            struct owner *o = &owners[j];
            if (o->state == STARTED && o->order > after && (!next || o->order < next->order))
                next = o;
        }
        if (!next) break;
        after = next->order;
        attach(next, i, 0);
    }
    dispatch(1);
    return 0;
}

void i2cif_owner_started(u32 id) { queue(START, id, 0, NULL, 0); }
/* Publish the buses rediscovered in legacy mode, then detach any
   suspended owner with no surviving bus. */
void i2cif_legacy_started(void)
{
    int i, slot = 0;
    u32 id, key;
    unsigned live = 0;
    while (i2c_bus_next(&slot, &id, &key)) {
        struct owner *o;
        u32 f;
        if (i2cif_stop_pending(id)) continue;
        i2cif_owner_started(id);
        f = irq_save();
        o = find_owner(id);
        if (o) live |= 1U << (o - owners);
        irq_restore(f);
    }
    for (i = 0; i < MAX_OWNERS; i++) {
        u32 f = irq_save();
        int missing = owners[i].state == SUSPENDED && !(live & (1U << i));
        id = owners[i].id;
        irq_restore(f);
        if (missing && !i2cif_stop_pending(id)) i2cif_owner_stopping(id, 0, NULL);
    }
}

int i2cif_owner_stopping(u32 id, int hw, i2cif_finish finish)
{
    return queue(STOP, id, hw, finish, 0);
}
int i2cif_owner_suspended(u32 id, int hw, i2cif_finish finish)
{
    return queue(SUSPEND, id, hw, finish, 0);
}
int i2cif_owner_stop_later(u32 id, i2cif_finish finish)
{
    return queue(STOP, id, 0, finish, 1);
}
int i2cif_owner_suspend_later(u32 id, i2cif_finish finish)
{
    return queue(SUSPEND, id, 0, finish, 1);
}
void i2cif_notify_shutdown(void) { queue(NOTIFY_SHUTDOWN, I2C_OWN_ALL, 0, NULL, 0); }
int i2cif_shutdown(i2cif_finish finish) { return queue(SHUTDOWN, I2C_OWN_ALL, 1, finish, 0); }
int i2cif_force_exit(void) { return i2cif_shutdown(drop_clients); }
u32 i2cif_drain_timeouts(void) { return timeouts; }

void i2cif_pool_start(void)
{
#if PLAT_I2C_SUFFIX_PUBLISHED
    bindings = kmalloc(BINDING_SLOTS * sizeof(*bindings));
    if (bindings) memset(bindings, 0, BINDING_SLOTS * sizeof(*bindings));
#if PLAT_ACPI_IDENT_ENABLED
    {
    void *scratch;
    identities = kmalloc(sizeof(*identities));
    scratch = kmalloc(ACPI_IDENT_SCRATCH_BYTES);
    if (identities) identities->scratch = scratch;
    else if (scratch) kfree(scratch);
    identity_extent = 0;
    }
#endif
#endif
}

void i2cif_pool_stop(void)
{
    /* The image exit gate has already drained all users. The host frees the pool. */
    bindings = NULL;
#if PLAT_ACPI_IDENT_ENABLED
    if (identities && !identity_extent && identities->scratch) kfree(identities->scratch);
    identities = NULL;
    identity_extent = 0;
#endif
}

#if PLAT_I2C_SUFFIX_PUBLISHED
static struct logical_binding *find_binding(const PLAT_I2C_BUS *bus)
{
    unsigned i;
    if (bindings)
        for (i = 0; i < BINDING_SLOTS; i++)
            if (&bindings[i].bus == bus && bindings[i].allocated) return &bindings[i];
    return NULL;
}

static struct snapshot *binding_snapshot(const struct logical_binding *b)
{
    unsigned i;
    if (b && b->refs && live_registration(b->client))
        for (i = 0; i < SNAPSHOTS_PER_CLIENT; i++)
            if (snapshots[b->client][i].cookie == b->cookie)
                return &snapshots[b->client][i];
    return NULL;
}

static void logical_reference(const PLAT_I2C_BUS *bus)
{
    u32 f = irq_save();
    struct logical_binding *b = find_binding(bus);
    if (b && b->refs && b->refs != (unsigned)-1) b->refs++;
    irq_restore(f);
}

static void release_binding(const PLAT_I2C_BUS *bus, int drop)
{
    u32 f = irq_save();
    struct logical_binding *b = find_binding(bus);
    if (b && b->refs) {
        struct snapshot *snap = binding_snapshot(b);
        if ((drop || b->refs == 1) && snap) snap->cookie = 0;
        if (!--b->refs) {
            free_binding(b);
            sweep_pending(&f);
        }
    }
    irq_restore(f);
}

static void logical_drop(const PLAT_I2C_BUS *bus) { release_binding(bus, 1); }
static void logical_release(const PLAT_I2C_BUS *bus) { release_binding(bus, 0); }

/* Project the immutable native rows into distinct address/controller pairs.
   The return value is either the selected row or the projected count. */
static unsigned project(const struct catalog *bank, unsigned index, PLAT_I2C_CANDIDATE *out)
{
    unsigned i, n = 0;
    for (i = 0; i < bank->total; i++) {
        const struct candidate_row *r = &bank->rows[i];
        const struct acpi_hidi2c *d = r->firmware == RAW_ROW ? NULL :
                                     &bank->firmware[r->firmware].device;
        unsigned j;
        for (j = 0; j < (d ? d->nresource : 1); j++) {
            unsigned a, k;
            if (d && !(r->resources & (1U << j))) continue;
            a = d ? d->resource[j].addr : r->address;
            for (k = 0; k < j; k++)
                if ((r->resources & (1U << k)) && d->resource[k].addr == a) break;
            if (k != j) continue;
            for (k = 0; k < i; k++) {
                const struct candidate_row *old = &bank->rows[k];
                if (old->key == r->key && old->owner == r->owner && row_has_address(bank, old, a))
                    break;
            }
            if (k != i || n++ != index) continue;
            out->Owner = bank->owner[r->owner];
            out->Generation = r->generation;
            out->Address = a;
            out->Speed = (r->fast_resources & (1U << j)) ? PLAT_I2C_SPEED_FAST : PLAT_I2C_SPEED_STANDARD;
            out->Provenance = d ? PLAT_I2C_PROVENANCE_FIRMWARE : PLAT_I2C_PROVENANCE_PROBED;
            if (d && d->descreg != 0xFFFF) {
                out->RegisterCount = 1;
                out->Registers[0] = d->descreg;
            }
            return i;
        }
    }
    return n;
}

static int logical_inventory(const PLAT_I2C_BUS *bus, u16 index, PLAT_I2C_CANDIDATE *out,
                             u16 *total, u8 *complete, u8 *fallback)
{
    u32 f;
    struct logical_binding *b;
    struct snapshot *snap;
    int status = PLAT_I2C_NOT_READY;
    if (out) memset(out, 0, sizeof(*out));
    if (total) *total = 0;
    if (complete) *complete = 0;
    if (fallback) *fallback = 0;
    f = irq_save();
    b = find_binding(bus);
    snap = binding_snapshot(b);
    if (snap) {
        status = PLAT_I2C_ERR;
        if (out && total && complete && fallback) {
            *total = b->total;
            *complete = snap->complete;
            *fallback = snap->fallback;
            status = PLAT_I2C_NO_TARGET;
            if (index < b->total) {
                project(&catalogs[snap->catalog], index, out);
                out->Id = b->first + index;
#if PLAT_ACPI_IDENT_ENABLED
                b->listed[index / 8] |= 1U << (index % 8);
#endif
                status = PLAT_I2C_OK;
            }
        }
    }
    irq_restore(f);
    return status;
}

static int logical_open(const PLAT_I2C_BUS *bus, u32 id, PLAT_I2C_TARGET *token,
                        PLAT_I2C_TARGET_INFO *info)
{
    struct i2c_inventory_entry entry;
    PLAT_I2C_CANDIDATE candidate;
    struct logical_binding *b;
    struct snapshot *snap;
    const struct catalog *bank;
    unsigned row, binding;
    u32 f, evidence;
    if (token) *token = 0;
    if (info) memset(info, 0, sizeof(*info));
    memset(&candidate, 0, sizeof(candidate));
    f = irq_save();
    b = find_binding(bus);
    snap = binding_snapshot(b);
    if (!snap || id < b->first || id - b->first >= b->total) {
        irq_restore(f);
        return PLAT_I2C_NOT_READY;
    }
    bank = &catalogs[snap->catalog];
    row = project(bank, id - b->first, &candidate);
    copy_entry(bank, &bank->rows[row], &entry);
    binding = snap->binding;
    evidence = snap->cookie + 1 + row;
    irq_restore(f);
    return open_target(NULL, binding, 0, &entry, evidence, candidate.Address,
                       candidate.Speed, token, info);
}

static void logical_close(const PLAT_I2C_BUS *bus, PLAT_I2C_TARGET token)
{
    close_target(NULL, bus, token);
}

static int logical_write(const PLAT_I2C_BUS *bus, PLAT_I2C_TARGET token, const u8 *buf,
                         u16 len, u8 *no_bytes)
{
    return target_request(NULL, bus, token, TARGET_SYNC_XFER, buf, len, NULL, 0, NULL, no_bytes);
}

static int logical_read(const PLAT_I2C_BUS *bus, PLAT_I2C_TARGET token, u8 *buf,
                        u16 len, u16 *used, u8 *no_bytes)
{
    return target_request(NULL, bus, token, TARGET_SYNC_XFER, NULL, 0, buf, len, used, no_bytes);
}

static int logical_write_read(const PLAT_I2C_BUS *bus, PLAT_I2C_TARGET token,
                              const u8 *w, u16 wn, u8 *r, u16 rn, u16 *used, u8 *no_bytes)
{
    /* A zero-span WriteRead is malformed even when the other span is valid. */
    return target_request(NULL, bus, token, TARGET_WRITE_READ, w, wn, r, rn, used, no_bytes);
}

static int logical_evaluate(const PLAT_I2C_BUS *bus, PLAT_I2C_TARGET token, u8 method, u32 *sta)
{
    return target_evaluate(NULL, bus, token, method, sta);
}

static int logical_gpio(const PLAT_I2C_BUS *bus, PLAT_I2C_TARGET token, u8 op, u8 *value)
{
    return target_gpio(NULL, bus, token, op, value);
}

static int logical_poll(const PLAT_I2C_BUS *bus, PLAT_I2C_TARGET token, u8 op, u8 *buf,
                        u16 len, u16 *used, u8 *no_bytes)
{
    return target_request(NULL, bus, token, op, NULL, 0, buf, len, used, no_bytes);
}

static int logical_state(const PLAT_I2C_BUS *bus, PLAT_I2C_TARGET token)
{
    return target_state(NULL, bus, token);
}

static void logical_attached(const PLAT_I2C_BUS *bus, PLAT_I2C_TARGET token)
{
    target_attached(NULL, bus, token);
}

static int logical_acquire(const struct i2c_client *client, PLAT_I2C_FLAT_ACQUIRE_REPLY *reply)
{
    struct logical_binding *b = NULL;
    struct snapshot *snap = NULL;
    unsigned i, n = 0, total;
    int slot, status = PLAT_I2C_NOT_READY;
    u32 f;
    if (!reply) return PLAT_I2C_ERR;
    memset(reply, 0, sizeof(*reply));
    f = irq_save();
    slot = client ? client_index(client) : -1;
    if (!live_registration(slot)) goto done;
    status = PLAT_I2C_ERR;
    if (!bindings || catalog_dirty || catalogs[active_catalog].overflow) goto done;
    for (i = 0; i < BINDING_SLOTS; i++) {
        struct logical_binding *current = &bindings[i];
        if (!current->allocated) b = current;
        else if (current->client == slot && current->refs) n++;
    }
    if (!b || n == SNAPSHOTS_PER_CLIENT) goto done;
    for (i = 0; i < SNAPSHOTS_PER_CLIENT; i++)
        if (!snapshots[slot][i].cookie) snap = &snapshots[slot][i];
    if (!snap) goto done;
    total = project(&catalogs[active_catalog], (unsigned)-1, NULL);
    if (!new_snapshot(snap, b - bindings + 1, total)) goto done;
    b->bus.Size = sizeof(b->bus);
    b->bus.Version = PLAT_I2C_BUS_VERSION;
    b->bus.Reference = logical_reference;
    b->bus.Release = logical_release;
    b->bus.Inventory = logical_inventory;
    b->bus.Open = logical_open;
    b->bus.Close = logical_close;
    b->bus.Write = logical_write;
    b->bus.Read = logical_read;
    b->bus.WriteRead = logical_write_read;
    b->bus.Evaluate = logical_evaluate;
    b->bus.Gpio = logical_gpio;
    b->bus.Poll = logical_poll;
    b->bus.State = logical_state;
    b->bus.Attached = logical_attached;
    b->client = slot;
    b->cookie = snap->cookie;
    b->first = snap->cookie + 1 + snap->total;
    b->total = total;
#if PLAT_ACPI_IDENT_ENABLED
    memset(b->listed, 0, sizeof(b->listed));
#endif
    b->refs = 1;
    b->targets = 0;
    b->allocated = 1;
    clients[slot].holds++;
    reply->Size = sizeof(*reply);
    reply->Version = PLAT_I2C_FLAT_ACQUIRE_VERSION;
    reply->Bus = &b->bus;
    reply->Drop = logical_drop;
    status = PLAT_I2C_OK;
done:
    irq_restore(f);
    return status;
}

#endif

#if PLAT_ACPI_IDENT_ENABLED
static void identity_header(PLAT_ACPI_IDENT *out)
{
    memset(out, 0, sizeof(*out));
    out->Size = sizeof(*out);
    out->Version = PLAT_ACPI_IDENT_VERSION;
}

static void identity_copy(PLAT_ACPI_IDENT *out, const struct acpi_ident_entry *entry)
{
    out->Kind = entry->kind;
    out->Flags = entry->flags;
    out->Sta = entry->sta;
    out->CidCount = entry->cid_count;
    memcpy(out->Hid, entry->hid, sizeof(out->Hid));
    memcpy(out->Cid, entry->cid, sizeof(out->Cid));
    memcpy(out->Path, entry->path, sizeof(out->Path));
    memcpy(out->ControllerPath, entry->controller_path, sizeof(out->ControllerPath));
}

/* A source is at most 31 characters, so eight padded NameSegs fit. */
#define PADDED_BYTES 80

/* A character a NameSeg may hold at this place. */
static int name_char(char c, unsigned place)
{
    return (c >= 'A' && c <= 'Z') || c == '_' || (place && c >= '0' && c <= '9');
}

/* An absolute ResourceSource with its NameSegs padded to four characters,
   as the collector writes paths, in a zeroed PADDED_BYTES buffer. Returns
   its length, 0 and an empty buffer for anything else. */
static unsigned padded_route(char *out, const char *source)
{
    unsigned used = 0, n;

    memset(out, 0, PADDED_BYTES);
    if (*source != '\\') goto none;
    source++;
    while (*source) {
        for (n = 0; *source && *source != '.' && n < 4; n++) {
            if (!name_char(*source, n)) goto none;
            out[used++] = *source++;
        }
        if (!n || (*source && *source != '.')) goto none;
        while (n++ < 4) out[used++] = '_';
        if (*source) {
            out[used++] = *source++;
            if (!*source) goto none;
        }
    }
    return used;
none:
    memset(out, 0, PADDED_BYTES);
    return 0;
}

/* The controller of a candidate is the one its firmware route is bound
   through: that descriptor's ResourceSource. A probed row has none. */
static void identity_bound(PLAT_ACPI_IDENT *out, const char *source)
{
    char path[PADDED_BYTES];
    unsigned used;

    out->Flags &= ~(PLAT_ACPI_CONTROLLER | PLAT_ACPI_CONTROLLER_AMBIGUOUS |
                    PLAT_ACPI_CONTROLLER_TRUNCATED);
    memset(out->ControllerPath, 0, sizeof(out->ControllerPath));
    used = padded_route(path, source);
    if (!used) return;
    memcpy(out->ControllerPath, path, used);
    out->Flags = (out->Flags & ~PLAT_ACPI_NO_NODE) | PLAT_ACPI_CONTROLLER;
}

/* The one ResourceSource of the row's resources at this address, any
   address for 0; "" when two of them name different paths. */
static void row_source(char *source, const struct catalog *bank,
                       const struct candidate_row *row, unsigned address)
{
    const struct acpi_hidi2c *d = &bank->firmware[row->firmware].device;
    char first[PADDED_BYTES], next[PADDED_BYTES];
    const char *found = NULL;
    unsigned i;

    for (i = 0; i < 4; i++) {
        if (!(row->resources & (1U << i)) || (address && d->resource[i].addr != address))
            continue;
        if (!found) {
            found = d->resource[i].path;
            padded_route(first, found);
        } else {
            padded_route(next, d->resource[i].path);
            if (memcmp(first, next, sizeof(first))) return;
        }
    }
    if (found) memcpy(source, found, sizeof(d->resource[0].path) - 1);
}

static int PLAT_CALL acpi_identity(const struct i2c_client *client, const PLAT_I2C_BUS *bus,
                                  u32 cookie, u32 key, PLAT_ACPI_IDENT *out)
{
    const struct catalog *bank;
    const struct acpi_ident_entry *entry = NULL;
    struct snapshot *snap = NULL;
    unsigned i, row, firmware, index, address = 0;
    char source[sizeof(((struct acpi_hidi2c *)0)->resource[0].path)];
    int status = PLAT_I2C_NOT_READY, slot;
    u32 flags;
    if (!out || out->Size < sizeof(*out) || (bus && cookie) || (!bus && key > 0xffff))
        return PLAT_I2C_ERR;
    identity_header(out);
    memset(source, 0, sizeof(source));
    flags = irq_save();
    slot = client ? client_index(client) : -1;
    if (!live_registration(slot)) goto done;
    if (catalog_dirty) goto done;
    if (bus) {
        const struct logical_binding *binding = find_binding(bus);
        PLAT_I2C_CANDIDATE candidate;
        if (!binding || binding->client != slot || !(snap = binding_snapshot(binding)) ||
            key < binding->first || key - binding->first >= binding->total) goto done;
        index = key - binding->first;
        if (!(binding->listed[index / 8] & (1U << (index % 8)))) goto done;
        bank = &catalogs[snap->catalog];
        row = project(bank, index, &candidate);
        address = candidate.Address;
    } else {
        if (!cookie) goto done;
        for (i = 0; i < SNAPSHOTS_PER_CLIENT; i++) {
            struct snapshot *s = &snapshots[slot][i];
            if (!s->binding && s->cookie == cookie) snap = s;
        }
        if (!snap) goto done;
        row = key;
        bank = &catalogs[snap->catalog];
    }
    if (!identities) {
        status = PLAT_I2C_UNSUPPORTED;
        goto done;
    }
    if (!bus && key >= snap->total) {
        status = PLAT_I2C_NO_TARGET;
        goto done;
    }
    firmware = bank->rows[row].firmware;
    if (firmware != RAW_ROW) {
        index = bank->identity[firmware];
        if (index + 1 < identity_extent)
            entry = &identities->entry[index];
        else out->Kind = PLAT_ACPI_NODE_HIDI2C;
        row_source(source, bank, &bank->rows[row], address);
    }
    if (!entry) out->Flags = PLAT_ACPI_NO_NODE;
    status = PLAT_I2C_OK;
done:
    irq_restore(flags);
    if (entry) identity_copy(out, entry);
    if (status == PLAT_I2C_OK) identity_bound(out, source);
    return status;
}

static int PLAT_CALL acpi_input_nodes(const struct i2c_client *client, u16 index,
                                     PLAT_ACPI_NODE *out, u16 *total, u8 *complete)
{
    const struct acpi_ident_entry *entry = NULL;
    int status = PLAT_I2C_NOT_READY;
    u32 flags;
    if (!out || out->Size < sizeof(*out) || !total || !complete)
        return PLAT_I2C_ERR;
    identity_header(out);
    *total = 0;
    *complete = 0;
    flags = irq_save();
    if (live_registration(client ? client_index(client) : -1)) {
        status = PLAT_I2C_UNSUPPORTED;
        if (identities) {
            status = PLAT_I2C_NOT_READY;
            if (identity_extent) {
                *total = identity_total;
                *complete = identity_complete;
                status = PLAT_I2C_NO_TARGET;
                if (index < identity_total && index < ACPI_IDENT_NODES) {
                    entry = &identities->entry[index];
                    status = PLAT_I2C_OK;
                }
            }
        }
    }
    irq_restore(flags);
    if (entry) identity_copy(out, entry);
    return status;
}
#endif

#pragma data_seg("CONST2") /* Give bus_if its own DWORD-aligned contribution. */
#if PLAT_I2C_SUFFIX_PUBLISHED
#if PLAT_ACPI_IDENT_ENABLED
static const struct i2c_bus_if_v3 bus_if = {{
#else
static const struct i2c_bus_if_v2 bus_if = {
#endif
    { sizeof(bus_if), I2C_IF_VERSION, addref, release, inventory,
      open_bus, xfer, gpio_get, gpio_set, register_client, unregister_client },
    i2cif_target_inventory, i2cif_target_open, i2cif_target_close, i2cif_target_xfer,
    i2cif_target_gpio, i2cif_target_evaluate, i2cif_target_poll, i2cif_target_state,
    i2cif_target_attached, logical_acquire
#if PLAT_ACPI_IDENT_ENABLED
    }, acpi_identity, acpi_input_nodes
#endif
};
#else
static const struct i2c_bus_if bus_if = {
    sizeof(struct i2c_bus_if), I2C_IF_VERSION, addref, release, inventory,
    open_bus, xfer, gpio_get, gpio_set, register_client, unregister_client
};
#endif
#pragma data_seg()

const struct i2c_bus_if *i2cif_get(void)
{
#if PLAT_ACPI_IDENT_ENABLED
    return &bus_if.v2.v1;
#elif PLAT_I2C_SUFFIX_PUBLISHED
    return &bus_if.v1;
#else
    return &bus_if;
#endif
}
