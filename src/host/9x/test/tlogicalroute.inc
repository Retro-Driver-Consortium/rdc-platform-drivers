/* The fixture models the extent and executable range obtained by discovery.
   A native fallback must never dispatch a callback from a rejected table. */
static int route_callable(u32 address, u32 low, u32 high)
{
    return address && low <= address && address <= high;
}

#ifdef ROUTE_GUARD_PAGES
#define ROUTE_GUARD_CASES 4
int test_386_logical_mapping(const PLAT_I2C_FLAT_ACQUIRE_REPLY *, unsigned,
                            int (*)(const PLAT_I2C_FLAT_ACQUIRE_REPLY *, u32, u32, u32),
                            u32, u32);
#else
#define ROUTE_GUARD_CASES 0
#endif

static int route_extent(u32 address, u32 size)
{
    return size && size - 1 <= (u32)-1 - address;
}

#define ROUTE_SLOT(member) route_callable((u32)b->member, low, high)
static int route_reply_valid(const PLAT_I2C_FLAT_ACQUIRE_REPLY *r, u32 mapped,
                             u32 low, u32 high)
{
    const PLAT_I2C_BUS *b = r->Bus;
    if (r->Size != sizeof(*r) || r->Version != PLAT_I2C_FLAT_ACQUIRE_VERSION ||
        !route_callable((u32)r->Drop, low, high) || !b || mapped < 8 ||
        !route_extent((u32)b, 8) || !route_extent((u32)b, b->Size) ||
        !PlatI2cBusValid(b, mapped)) return 0;
    return ROUTE_SLOT(Reference) && ROUTE_SLOT(Release) && ROUTE_SLOT(Inventory) &&
           ROUTE_SLOT(Open) && ROUTE_SLOT(Close) && ROUTE_SLOT(Write) &&
           ROUTE_SLOT(Read) && ROUTE_SLOT(WriteRead) && ROUTE_SLOT(Evaluate) &&
           ROUTE_SLOT(Gpio) && ROUTE_SLOT(Poll) && ROUTE_SLOT(State) && ROUTE_SLOT(Attached);
}
#undef ROUTE_SLOT

static unsigned rejected_table_calls;

static void unexpected_release(const PLAT_I2C_BUS *bus)
{
    (void)bus;
    rejected_table_calls++;
}

static void check_route_rejection(const struct i2c_bus_if_v2 *v2,
                                  const struct i2c_client *client,
                                  int slot)
{
    enum { LIVE_REPLY, STALE_REPLY, RETIRING_REPLY } phase;
    unsigned i, j, n;
    u32 low = (u32)logical_reference, high = low;
    const u32 code[] = {
        (u32)logical_release, (u32)logical_inventory, (u32)logical_open,
        (u32)logical_close, (u32)logical_write, (u32)logical_read, (u32)logical_write_read,
        (u32)logical_evaluate, (u32)logical_gpio, (u32)logical_poll, (u32)logical_state,
        (u32)logical_attached, (u32)logical_drop, (u32)unexpected_release
    };
    PLAT_I2C_FLAT_ACQUIRE_REPLY r[4];

    for (i = 0; i < ARRAY_SIZE(code); i++) {
        if (code[i] < low) low = code[i];
        if (code[i] > high) high = code[i];
    }
    for (phase = LIVE_REPLY; phase <= RETIRING_REPLY; phase++) {
        for (i = 0; i < 12 + ROUTE_GUARD_CASES; i++) {
            PLAT_I2C_FLAT_ACQUIRE_REPLY wrong, replacement;
            struct logical_binding *binding;
            PLAT_I2C_BUS *bad, saved;
            u32 peer_cookies[3], cookie, mapped = sizeof(PLAT_I2C_BUS);
            unsigned holds, drops = 0;
            int valid, status;

            for (n = 0; n < ARRAY_SIZE(r); n++) {
                status = v2->logical_acquire(client, &r[n]);
                check(!status && r[n].Bus && r[n].Drop, "I rejection matrix acquires each hold");
                if (status || !r[n].Bus || !r[n].Drop) break;
            }
            if (n != ARRAY_SIZE(r)) {
                while (n) {
                    n--;
                    r[n].Drop(r[n].Bus);
                }
                return;
            }
            binding = find_binding(r[0].Bus);
            bad = &binding->bus;
            saved = *bad;
            cookie = binding->cookie;
            holds = clients[slot].holds;
            for (j = 1; j < n; j++) peer_cookies[j - 1] = find_binding(r[j].Bus)->cookie;
            check(route_reply_valid(&r[0], mapped, low, high), "I intact routed reply validates");
            if (phase == STALE_REPLY) {
                invalidate_catalog();
                i2cif_pump();
                check(live_registration(slot) && !binding_snapshot(binding),
                      "I rejection matrix invalidates a registered client's snapshot");
            } else if (phase == RETIRING_REPLY) {
                v2->v1.unregister_client(client);
                check(clients[slot].state == RETIRING && !binding_snapshot(binding),
                      "I rejection matrix reaches unregister with acquisitions outstanding");
            }

            wrong = r[0];
            rejected_table_calls = 0;
            bad->Release = unexpected_release;
            switch (i) {
            case 0: bad->Version++; break;
            case 1: bad->Size--; break;
            case 2: bad->Open = NULL; break;
            case 3: bad->Release = (void (*)(const PLAT_I2C_BUS *))r[1].Bus; break;
            case 4: mapped = 0; break;
            case 5: mapped = 4; break;
            case 6: mapped--; break;
            case 7: wrong.Size--; break;
            case 8: wrong.Version++; break;
            case 9: wrong.Bus = NULL; break;
            case 10: wrong.Drop = NULL; break;
            case 11: wrong.Drop = (void (*)(const PLAT_I2C_BUS *))&wrong; break;
            }
#ifdef ROUTE_GUARD_PAGES
            if (i >= 12)
                valid = test_386_logical_mapping(&wrong, i - 12, route_reply_valid, low, high);
            else
#endif
                valid = route_reply_valid(&wrong, mapped, low, high);
            check(!valid, "I malformed routed reply is refused before dispatch");
            if (!valid && route_callable((u32)r[0].Drop, low, high)) {
                /* Discovery retained the verified Drop and original acquired identity. */
                r[0].Drop(r[0].Bus);
                drops++;
            }
            binding = find_binding(r[0].Bus);
            check(drops == 1 && !rejected_table_calls && !binding &&
                  clients[slot].holds + 1 == holds,
                  phase == STALE_REPLY ? "I verified Drop cleans a stale rejected reply" :
                  phase == RETIRING_REPLY ? "I verified Drop cleans a rejected reply during unregister" :
                  "I verified Drop cleans a live rejected reply");
            for (j = 1; j < n; j++) {
                const struct logical_binding *peer = find_binding(r[j].Bus);
                check(peer && peer->cookie == peer_cookies[j - 1] && peer->refs == 1,
                      "I rejected reply leaves each peer acquisition held");
            }
            if (phase == RETIRING_REPLY) {
                check(v2->logical_acquire(client, &replacement) == PLAT_I2C_NOT_READY &&
                      !replacement.Bus && v2->v1.register_client(client) == I2C_IF_NOT_READY,
                      "I retiring registration blocks acquisition and registration with peers held");
            } else {
                status = v2->logical_acquire(client, &replacement);
                check(!status && replacement.Bus &&
                      find_binding(replacement.Bus)->cookie != cookie,
                      "I rejected reply frees immediate capacity with a fresh cookie");
                if (replacement.Drop) replacement.Drop(replacement.Bus);
            }
            if (binding) {
                *bad = saved;
                r[0].Bus->Release(r[0].Bus);
            }
            for (j = 1; j < n; j++) r[j].Drop(r[j].Bus);
            if (phase == RETIRING_REPLY) {
                status = v2->v1.register_client(client);
                check(!status, "I registration is available immediately after the last peer drops");
                if (status) return;
                status = v2->logical_acquire(client, &replacement);
                check(!status && replacement.Bus &&
                      find_binding(replacement.Bus)->cookie != cookie,
                      "I fresh registration can acquire after rejected reply cleanup");
                if (replacement.Drop) replacement.Drop(replacement.Bus);
            }
        }
    }
}

static void check_route_mixed_quota(const struct i2c_bus_if_v2 *v2,
                                    const struct i2c_client *client)
{
    PLAT_I2C_FLAT_ACQUIRE_REPLY logical[3], extra;
    struct i2c_inventory_entry entry;
    u32 direct = 0, fifth = 0, evidence;
    u16 total;
    u8 complete, fallback;
    unsigned n;
    int status;

    status = v2->target_inventory(client, &direct, 0, &entry, &evidence, &total,
                                  &complete, &fallback);
    check(!status && direct, "I mixed quota admits a direct snapshot");
    if (status || !direct) return;
    for (n = 0; n < ARRAY_SIZE(logical); n++) {
        status = v2->logical_acquire(client, &logical[n]);
        check(!status && logical[n].Bus && logical[n].Drop,
              "I mixed quota admits a logical acquisition");
        if (status || !logical[n].Bus || !logical[n].Drop) break;
    }
    if (n == ARRAY_SIZE(logical)) {
        check(v2->target_inventory(client, &fifth, 0, &entry, &evidence, &total,
                                   &complete, &fallback) == PLAT_I2C_ERR && !fifth,
              "I mixed quota rejects a fifth direct snapshot");
        if (fifth) v2->target_inventory(client, &fifth, 0, NULL, NULL, NULL, NULL, NULL);
        check(v2->logical_acquire(client, &extra) == PLAT_I2C_ERR && !extra.Bus,
              "I mixed quota rejects a fifth logical acquisition");
        if (extra.Drop) extra.Drop(extra.Bus);

        check(!v2->target_inventory(client, &direct, 0, NULL, NULL, NULL, NULL, NULL) &&
              !direct, "I mixed quota retires the direct snapshot");
        status = v2->logical_acquire(client, &extra);
        check(!status && extra.Bus && extra.Drop,
              "I mixed quota admits a logical acquisition after direct retirement");
        if (extra.Drop) extra.Drop(extra.Bus);
        status = v2->target_inventory(client, &direct, 0, &entry, &evidence, &total,
                                      &complete, &fallback);
        check(!status && direct, "I mixed quota refills the direct slot");
        n--;
        logical[n].Drop(logical[n].Bus);
        check(!v2->target_inventory(client, &fifth, 0, &entry, &evidence, &total,
                                    &complete, &fallback) && fifth && fifth != direct,
              "I mixed quota admits a fresh direct snapshot after logical retirement");
        if (fifth) v2->target_inventory(client, &fifth, 0, NULL, NULL, NULL, NULL, NULL);
    }
    if (direct) v2->target_inventory(client, &direct, 0, NULL, NULL, NULL, NULL, NULL);
    while (n) {
        n--;
        logical[n].Drop(logical[n].Bus);
    }
}

static void complete_routed_read(void)
{
    /* The controller stub issues one byte while the binding remains live. */
}

static void check_identity_route(const struct i2c_bus_if *prefix,
                                 const struct i2c_client *client)
{
    const struct i2c_bus_if_v3 *v3;
    static const char cids[4][9] = {"PNP0C50", "PNP0F13"};
    PLAT_ACPI_IDENT id, empty;
    PLAT_I2C_FLAT_ACQUIRE_REPLY binding;
    PLAT_I2C_CANDIDATE candidate;
    const PLAT_I2C_BUS *stale;
    plat_u32 stale_cookie;
    struct i2c_inventory_entry entry;
    plat_u32 cookie = 0, evidence;
    plat_u16 total;
    plat_u8 complete, fallback;

    check(prefix->size == 92 && i2c_bus_if_v2_valid(prefix, 1) &&
          i2c_bus_if_acpi_valid(prefix), "L route publishes both identity slots");
    if (!i2c_bus_if_acpi_valid(prefix)) return;
    v3 = (const struct i2c_bus_if_v3 *)prefix;
    memset(&empty, 0, sizeof(empty));
    empty.Size = sizeof(empty);
    empty.Version = PLAT_ACPI_IDENT_VERSION;
    memset(&id, 0xff, sizeof(id));
    check(v3->acpi_identity(client, NULL, 0, 0, &id) == PLAT_I2C_NOT_READY &&
          !memcmp(&id, &empty, sizeof(id)), "L route never creates a direct snapshot");
    memset(&id, 0xff, sizeof(id));
    check(!v3->acpi_input_nodes(client, 0, &id, &total, &complete) &&
          total == 33 && !complete && id.Kind == PLAT_ACPI_NODE_KEYBOARD &&
          !strncmp(id.Hid, "PNP0303", sizeof(id.Hid)) && !strncmp(id.Path, "KEY0", 5),
          "L route returns the shared identity fixture");
    memset(&id, 0xff, sizeof(id));
    check(!v3->acpi_input_nodes(client, 1, &id, &total, &complete) &&
          total == 33 && !complete && id.Kind == PLAT_ACPI_NODE_HIDI2C &&
          id.Flags == (PLAT_ACPI_HID_LITERAL | PLAT_ACPI_CID_LITERAL |
                       PLAT_ACPI_STA_DEFAULT | PLAT_ACPI_CONTROLLER) &&
          id.Sta == 15 && id.CidCount == 2 && !memcmp(id.Cid, cids, sizeof(cids)) &&
          !strncmp(id.Hid, "ELAN0501", sizeof(id.Hid)) && !strncmp(id.Path, "TPD0", 5) &&
          !strncmp(id.ControllerPath, "I2C0", sizeof(id.ControllerPath)),
          "L route includes the HID over I2C node");
    memset(&id, 0xff, sizeof(id));
    check(v3->acpi_input_nodes(client, 0xffff, &id, &total, &complete) ==
          PLAT_I2C_NO_TARGET && !memcmp(&id, &empty, sizeof(id)),
          "L route reports end of the input list");
    if (!v3->v2.target_inventory(client, &cookie, 0, &entry, &evidence,
                                 &total, &complete, &fallback)) {
        memset(&id, 0xff, sizeof(id));
        empty.Flags = PLAT_ACPI_NO_NODE;
        check(entry.probed && !v3->acpi_identity(client, NULL, cookie, 0, &id) &&
              !memcmp(&id, &empty, sizeof(id)), "L route marks a probed row without a node");
        empty.Flags = 0;
        memset(&id, 0xff, sizeof(id));
        check(v3->acpi_identity(client, NULL, cookie, total, &id) == PLAT_I2C_NO_TARGET &&
              !memcmp(&id, &empty, sizeof(id)), "L route reports end of direct inventory");
    }
    stale_cookie = cookie;
    if (cookie) v3->v2.target_inventory(client, &cookie, 0, NULL, NULL, NULL, NULL, NULL);
    check(stale_cookie && v3->acpi_identity(client, NULL, stale_cookie, 0, &id) ==
          PLAT_I2C_NOT_READY && !memcmp(&id, &empty, sizeof(id)),
          "L route rejects a released direct snapshot");
    if (!v3->v2.logical_acquire(client, &binding)) {
        check(!binding.Bus->Inventory(binding.Bus, 0, &candidate, &total, &complete, &fallback),
              "L route lists a logical identity key");
        empty.Flags = PLAT_ACPI_NO_NODE;
        check(!v3->acpi_identity(client, binding.Bus, 0, candidate.Id, &id) &&
              !memcmp(&id, &empty, sizeof(id)), "L route marks a logical row without a node");
        stale = binding.Bus;
        binding.Drop(stale);
        empty.Flags = 0;
        check(v3->acpi_identity(client, stale, 0, candidate.Id, &id) == PLAT_I2C_NOT_READY &&
              !memcmp(&id, &empty, sizeof(id)), "L route rejects a dropped logical binding");
    } else check(0, "L route acquires a logical identity scope");
}

#if PLAT_ACPI_IDENT_ENABLED
static void route_expected(PLAT_ACPI_IDENT *out, const struct acpi_ident_entry *entry)
{
    memset(out, 0, sizeof(*out));
    out->Size = sizeof(*out);
    out->Version = PLAT_ACPI_IDENT_VERSION;
    if (!entry) return;
    out->Kind = entry->kind;
    out->Flags = entry->flags;
    out->Sta = entry->sta;
    out->CidCount = entry->cid_count;
    memcpy(out->Hid, entry->hid, sizeof(out->Hid));
    memcpy(out->Cid, entry->cid, sizeof(out->Cid));
    memcpy(out->Path, entry->path, sizeof(out->Path));
    memcpy(out->ControllerPath, entry->controller_path, sizeof(out->ControllerPath));
}

/* A candidate names the controller its own descriptor names (record 0009
   section 2.8): an absolute source without its backslash, else none. Every
   NameSeg in these fixtures has four characters. */
static void route_bound(PLAT_ACPI_IDENT *out, const char *source)
{
    out->Flags &= ~(PLAT_ACPI_CONTROLLER | PLAT_ACPI_CONTROLLER_AMBIGUOUS |
                    PLAT_ACPI_CONTROLLER_TRUNCATED);
    memset(out->ControllerPath, 0, sizeof(out->ControllerPath));
    if (!source || source[0] != '\\') return;
    memcpy(out->ControllerPath, source + 1, strlen(source + 1));
    out->Flags = (out->Flags & ~PLAT_ACPI_NO_NODE) | PLAT_ACPI_CONTROLLER;
}

/* The source of the collected descriptor at an address. */
static const char *route_source(unsigned address)
{
    int n;
    unsigned k;

    for (n = 0; n < route_count; n++)
        for (k = 0; k < route_devices[n].nresource && k < 4; k++)
            if (route_devices[n].resource[k].addr == address)
                return route_devices[n].resource[k].path;
    return NULL;
}

static void check_identity_start_route(const struct i2c_bus_if *bus,
                                       const struct i2c_client *client, int loader_mask)
{
    const struct i2c_bus_if_v3 *v3 = (const struct i2c_bus_if_v3 *)bus;
    PLAT_I2C_FLAT_ACQUIRE_REPLY binding;
    PLAT_I2C_CANDIDATE candidate;
    struct i2c_inventory_entry row;
    PLAT_ACPI_IDENT want, got;
    u32 snapshot = 0, evidence;
    u16 total;
    u8 complete, fallback;

    check(route_start.allocations == 3 && route_start.size[0] == 6144 &&
          route_start.size[1] == 12960 && !route_start.alloc_gate[0] &&
          !route_start.alloc_gate[1] && route_start.alloc_mask[0] == loader_mask &&
          route_start.alloc_mask[1] == loader_mask &&
          route_start.size[2] == ACPI_IDENT_SCRATCH_BYTES && !route_start.alloc_gate[2] &&
          route_start.alloc_mask[2] == loader_mask,
          "L routed start allocates three times outside the provider IRQ gate");
    check(route_start_case >= 2 ? !route_start.collections :
          route_start.collections == 1 && !route_start.collect_gate &&
          route_start.collect_mask == loader_mask,
          "L routed initial collector runs outside the provider IRQ gate");
    if (!i2c_bus_if_acpi_valid(bus)) {
        check(0, "L route publishes the startup identity slots");
        return;
    }
    route_expected(&want, NULL);
    memset(&got, 0xa5, sizeof(got));
    got.Size = sizeof(got);
    if (route_start_case == 2) {
        check(v3->acpi_input_nodes(client, 0, &got, &total, &complete) == PLAT_I2C_UNSUPPORTED &&
              !memcmp(&got, &want, sizeof(got)) && !total && !complete,
              "L startup identity allocation failure reaches the routed input slot");
        check(!v3->v2.target_inventory(client, &snapshot, 0, &row, &evidence,
                                       &total, &complete, &fallback) && snapshot &&
              v3->acpi_identity(client, NULL, snapshot, 0, &got) == PLAT_I2C_UNSUPPORTED &&
              !memcmp(&got, &want, sizeof(got)) &&
              v3->acpi_identity(client, NULL, snapshot, total, &got) == PLAT_I2C_UNSUPPORTED &&
              !memcmp(&got, &want, sizeof(got)),
              "L routed startup allocation failure covers an admitted direct key and END");
        if (snapshot) v3->v2.target_inventory(client, &snapshot, 0, NULL, NULL, NULL, NULL, NULL);
        memset(&binding, 0, sizeof(binding));
        check(!v3->v2.logical_acquire(client, &binding) && binding.Bus && binding.Drop,
              "L routed startup allocation failure leaves acquisition usable");
        if (binding.Drop) {
            check(!binding.Bus->Inventory(binding.Bus, 0, &candidate, &total, &complete, &fallback) &&
                  v3->acpi_identity(client, binding.Bus, 0, candidate.Id, &got) == PLAT_I2C_UNSUPPORTED &&
                  !memcmp(&got, &want, sizeof(got)),
                  "L routed startup allocation failure covers a listed logical key");
            binding.Drop(binding.Bus);
        }
    } else if (route_start_case == 3) {
        check(v3->acpi_input_nodes(client, 0, &got, &total, &complete) == PLAT_I2C_NO_TARGET &&
              !memcmp(&got, &want, sizeof(got)) && !total && !complete,
              "L scratch allocation failure leaves the routed identity table empty and incomplete");
    } else {
        want.Kind = PLAT_ACPI_NODE_KEYBOARD;
        want.Flags = PLAT_ACPI_HID_LITERAL | PLAT_ACPI_STA_DEFAULT;
        want.Sta = 15;
        memcpy(want.Hid, "PNP0303", sizeof("PNP0303"));
        memcpy(want.Path, "KEY0", sizeof("KEY0"));
        check(!v3->acpi_input_nodes(client, 0, &got, &total, &complete) &&
              !memcmp(&got, &want, sizeof(got)) && total == 33 && !complete &&
              !v3->acpi_input_nodes(client, 1, &got, &total, &complete) &&
              got.Kind == PLAT_ACPI_NODE_HIDI2C,
              "L routed I2C-off first boot collects mixed AML");
    }
}

static void check_firmware_key_errors(const struct i2c_bus_if_v3 *v3,
                                      const struct i2c_client *client,
                                      const PLAT_I2C_BUS *bus, u32 snapshot, u32 key)
{
    static const struct i2c_client foreign;
    void *saved = identities;
    PLAT_I2C_FLAT_ACQUIRE_REPLY extra;
    PLAT_ACPI_IDENT got, want;
    u16 total = 0xa5a5;
    u8 complete = 0xa5;

    memset(&want, 0xa5, sizeof(want));
    want.Size = sizeof(want) - 1;
    got = want;
    check(v3->acpi_identity(client, bus, 0, key, &got) == PLAT_I2C_ERR &&
          !memcmp(&got, &want, sizeof(got)) &&
          v3->acpi_input_nodes(client, 0, &got, &total, &complete) == PLAT_I2C_ERR &&
          !memcmp(&got, &want, sizeof(got)) && total == 0xa5a5 && complete == 0xa5,
          "L routed short identity outputs stay byte for byte intact");
    check(v3->acpi_input_nodes(client, 0, NULL, &total, &complete) == PLAT_I2C_ERR &&
          total == 0xa5a5 && complete == 0xa5 &&
          v3->acpi_identity(client, bus, 0, key, NULL) == PLAT_I2C_ERR,
          "L routed null identity outputs leave other outputs intact");
    got.Size = want.Size = sizeof(got);
    check(v3->acpi_input_nodes(client, 0, &got, NULL, &complete) == PLAT_I2C_ERR &&
          !memcmp(&got, &want, sizeof(got)) && complete == 0xa5,
          "L routed null Total leaves other outputs intact");
    check(v3->acpi_input_nodes(client, 0, &got, &total, NULL) == PLAT_I2C_ERR &&
          !memcmp(&got, &want, sizeof(got)) && total == 0xa5a5,
          "L routed null Complete leaves other outputs intact");
    check(v3->acpi_identity(client, NULL, snapshot, 0x10000UL, &got) == PLAT_I2C_ERR &&
          !memcmp(&got, &want, sizeof(got)), "L routed oversized direct index is rejected");
    route_expected(&want, NULL);
    check(v3->acpi_identity(client, bus, 0, key + 1, &got) == PLAT_I2C_NOT_READY &&
          !memcmp(&got, &want, sizeof(got)), "L routed unlisted logical ID returns header only");
    check(!v3->v2.v1.addref(I2C_IF_IMAGE, &foreign) &&
          !v3->v2.v1.register_client(&foreign), "L route registers an identity peer");
    check(v3->acpi_identity(&foreign, bus, 0, key, &got) == PLAT_I2C_NOT_READY &&
          !memcmp(&got, &want, sizeof(got)) &&
          v3->acpi_identity(&foreign, NULL, snapshot, 0, &got) == PLAT_I2C_NOT_READY &&
          !memcmp(&got, &want, sizeof(got)), "L routed foreign snapshot and binding return header only");
    v3->v2.v1.unregister_client(&foreign);
    v3->v2.v1.release(I2C_IF_IMAGE, &foreign);

    identities = NULL;
    check(v3->acpi_identity(client, bus, 0, key, &got) == PLAT_I2C_UNSUPPORTED &&
          !memcmp(&got, &want, sizeof(got)) &&
          v3->acpi_identity(client, NULL, snapshot, 0, &got) == PLAT_I2C_UNSUPPORTED &&
          !memcmp(&got, &want, sizeof(got)) &&
          v3->acpi_input_nodes(client, 0, &got, &total, &complete) == PLAT_I2C_UNSUPPORTED &&
          !memcmp(&got, &want, sizeof(got)) && !total && !complete,
          "L routed allocation failure leaves only the identity headers");
    check(!v3->v2.logical_acquire(client, &extra) && extra.Bus && extra.Drop,
          "L routed allocation failure leaves logical acquisition usable");
    if (extra.Drop) extra.Drop(extra.Bus);
    identities = saved;
}

static void check_firmware_keys(const struct i2c_bus_if_v3 *v3,
                                const struct i2c_client *client,
                                const struct acpi_ident_entry *expected,
                                struct acpi_ident_node *positions, int join, int first_scan)
{
    PLAT_I2C_FLAT_ACQUIRE_REPLY binding;
    PLAT_I2C_CANDIDATE candidate;
    PLAT_ACPI_IDENT want, got;
    struct i2c_inventory_entry row;
    u32 snapshot = 0, evidence;
    u16 total;
    u8 complete, fallback;
    unsigned i, j, seen = 0;
    int n, slot, unmatched = 0;

    for (i = 0; !v3->v2.target_inventory(client, &snapshot, i, &row, &evidence,
                                         &total, &complete, &fallback); i++) {
        if (row.probed) continue;
        for (n = 0; n < route_count; n++)
            if (!memcmp(row.device.seg, route_devices[n].seg, sizeof(row.device.seg))) break;
        check(n < route_count, "L routed native firmware row came from AML");
        if (n == route_count) continue;
        for (j = 0; j < ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES; j++)
            if (expected[j].kind && expected[j].node_offset == positions[n].offset &&
                expected[j].node_table == positions[n].table) break;
        if (j == ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES) {
            route_expected(&want, NULL);
            want.Kind = PLAT_ACPI_NODE_HIDI2C;
            want.Flags = PLAT_ACPI_NO_NODE;
            if (!memcmp(row.device.seg, "NEW0", 5)) unmatched = 1;
        } else route_expected(&want, expected + j);
        /* The joined fixture's records name one controller each. The other
           fixture's listed rows are those of its second controller's owner. */
        route_bound(&want, join ? row.device.resource[0].path : "\\I2C1");
        if (join && n < 2)
            check(want.ControllerPath[0] != 0, "L join oracle has a firmware controller");
        memset(&got, 0xff, sizeof(got));
        check(!v3->acpi_identity(client, NULL, snapshot, i, &got) &&
              !memcmp(&got, &want, sizeof(got)), "L routed native firmware identity bytes");
        seen++;
    }
    check(seen != 0, "L route enumerates native firmware identities");
    if (join && !first_scan)
        check(unmatched, "L fresh native snapshot lists the unmatched firmware node");

    if (!v3->v2.logical_acquire(client, &binding)) {
        seen = 0;
        for (i = 0; !binding.Bus->Inventory(binding.Bus, i, &candidate, &total,
                                           &complete, &fallback); i++) {
            if (candidate.Address == 0x2c && join) slot = 1;
            else if (candidate.Address == 0x31) slot = join ? 1 : 0;
            else if (candidate.Address == 0x32) slot = join ? 2 : 1;
            else if (candidate.Address == 0x33 && join && !first_scan) slot = -1;
            else continue;
            route_expected(&want, slot < 0 ? NULL : expected + slot);
            if (slot < 0) {
                want.Kind = PLAT_ACPI_NODE_HIDI2C;
                want.Flags = PLAT_ACPI_NO_NODE;
            }
            route_bound(&want, route_source(candidate.Address));
            memset(&got, 0xff, sizeof(got));
            check(!v3->acpi_identity(client, binding.Bus, 0, candidate.Id, &got) &&
                  !memcmp(&got, &want, sizeof(got)), "L routed logical firmware identity bytes");
            if (first_scan && join && !seen)
                check_firmware_key_errors(v3, client, binding.Bus, snapshot, candidate.Id);
            seen |= slot < 0 ? 8 : candidate.Address == 0x2c ? 1 :
                    candidate.Address == 0x31 ? 2 : 4;
            memset(&got, 0xa5, sizeof(got));
            memset(&want, 0xa5, sizeof(want));
            check(v3->acpi_identity(client, binding.Bus, snapshot, candidate.Id, &got) ==
                  PLAT_I2C_ERR && !memcmp(&got, &want, sizeof(got)),
                  "L routed mixed keys leave output untouched");
        }
        check(seen == (join ? (first_scan ? 7U : 15U) : 6U),
              "L route enumerates each expected firmware address");
        if (join && first_scan) {
            PLAT_I2C_CANDIDATE first;
            u32 stale = snapshot;
            struct acpi_hidi2c first_device = route_devices[0];
            struct acpi_ident_node first_position = positions[0];
            u32 first_rates[4];
            int late = route_count;
            check(!binding.Bus->Inventory(binding.Bus, 0, &first, &total, &complete, &fallback),
                  "L routed firmware binding listed an identity key before invalidation");
            check(late >= 2 && late < MAXACPI, "L routed restart has room for the late firmware record");
            memcpy(first_rates, route_rates[0], sizeof(first_rates));
            route_devices[0] = route_devices[1];
            route_devices[1] = first_device;
            positions[0] = positions[1];
            positions[1] = first_position;
            memcpy(route_rates[0], route_rates[1], sizeof(first_rates));
            memcpy(route_rates[1], first_rates, sizeof(first_rates));
            if (late < MAXACPI) {
                route_devices[late] = first_device;
                memcpy(route_devices[late].seg, "NEW0", 5);
                route_devices[late].nresource = route_devices[late].naddr = 1;
                route_devices[late].resource[0].addr = route_devices[late].addr[0] = 0x33;
                route_rates[late][0] = first_rates[0];
                memset(&positions[late], 0xff, sizeof(positions[late]));
                route_count++;
            }
            i2cif_identity_join(positions, route_count, route_indexes);
            invalidate_catalog();
            i2cif_pump();
            check(route_indexes[0] == 2 && route_indexes[1] == 1 &&
                  late < MAXACPI && route_indexes[late] == ACPI_IDENT_NONE &&
                  catalogs[active_catalog].identity[7] == ACPI_IDENT_NONE,
                  "L routed rediscovery reorders identities and leaves absent indexes empty");
            route_expected(&want, NULL);
            memset(&got, 0xff, sizeof(got));
            check(v3->acpi_identity(client, binding.Bus, 0, first.Id, &got) ==
                      PLAT_I2C_NOT_READY && !memcmp(&got, &want, sizeof(got)),
                  "L stale routed firmware binding returns header only");
            memset(&got, 0xff, sizeof(got));
            check(v3->acpi_identity(client, NULL, stale, 0, &got) ==
                      PLAT_I2C_NOT_READY && !memcmp(&got, &want, sizeof(got)),
                  "L stale routed direct firmware snapshot returns header only");
        }
        binding.Drop(binding.Bus);
    } else check(0, "L route acquires firmware logical snapshot");
    if (snapshot) v3->v2.target_inventory(client, &snapshot, 0, NULL, NULL, NULL, NULL, NULL);
}

static void check_identity_tables_route(const struct i2c_bus_if_v3 *v3,
                                        const struct i2c_client *client)
{
    PLAT_ACPI_IDENT want, got;
    unsigned i, j, limit;
    u16 total;
    u8 complete;
    for (i = 0; i < ARRAY_SIZE(ident_table_cases); i++) {
        root_tab = NULL;
        acpi_naml = -1;
        identity_extent = 0;
        identities->scratch = kmalloc(ACPI_IDENT_SCRATCH_BYTES);
        ident_table_case_start(i);
        i2cif_identity_join(NULL, 0, NULL);
        for (limit = 0; limit < 3 && ident_table_cases[i].paths[limit]; limit++) ;
        for (j = 0; j <= limit; j++) {
            route_expected(&want, NULL);
            if (j < limit) {
                want.Kind = PLAT_ACPI_NODE_KEYBOARD;
                want.Flags = PLAT_ACPI_HID_LITERAL | PLAT_ACPI_STA_DEFAULT;
                want.Sta = 15;
                memcpy(want.Hid, "PNP0303", sizeof("PNP0303"));
                memcpy(want.Path, ident_table_cases[i].paths[j], 4);
            }
            memset(&got, 0xff, sizeof(got));
            check(v3->acpi_input_nodes(client, j, &got, &total, &complete) ==
                      (j == limit ? PLAT_I2C_NO_TARGET : PLAT_I2C_OK) &&
                  !memcmp(&got, &want, sizeof(got)) && total == limit &&
                  complete == ident_table_cases[i].complete, "L routed ACPI table omissions and order");
        }
        if (ident_table_cases[i].unmapped) *ident_table_cases[i].unmapped = 0;
    }
    use_tables = 0;
    root_tab = NULL;
    root_xsdt = 0;
}

static void check_identity_vectors_route(const struct i2c_bus_if_v3 *v3,
                                         const struct i2c_client *client, u32 owner)
{
    static const char *const names[] = {
        "ident.bin", "ident-join.bin", "ident-drop.bin", "ident-many.bin",
        "ident-operands.bin", "ident-cut.bin", "ident-depth.bin", "ident-kind.bin",
        "ident-region.bin", "ident-predicate.bin", "ident-size.bin",
        "ident-32.bin", "ident-33.bin"
    };
    static struct acpi_ident_entry expected[ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES];
    static u32 expected_scratch[ACPI_IDENT_SCRATCH_BYTES / sizeof(u32)];
    struct acpi_ident_node positions[MAXACPI];
    PLAT_ACPI_IDENT want, got;
    const char *directory = getenv("PLAT_ROUTE_FIXTURES");
    char filename[1024];
    unsigned vector, i, limit;
    u16 total, expected_total;
    u8 complete, expected_complete;
    FILE *in;

    check(directory && strlen(directory) < sizeof(filename) - 32,
          "L route has the shared AML vectors");
    if (!directory || strlen(directory) >= sizeof(filename) - 32) return;
    route_owner = owner;
    for (vector = 0; vector < ARRAY_SIZE(names); vector++) {
        sprintf(filename, "%s/%s", directory, names[vector]);
        in = fopen(filename, "rb");
        check(in != NULL, "L route opens the shared AML vector");
        if (!in) continue;
        route_vector_length = fread(route_vector, 1, sizeof(route_vector), in);
        fclose(in);
        identity_fixture_load();
        memset(route_rates, 0, sizeof(route_rates));
        route_count = identity_fixture_discover_ident(route_devices, MAXACPI, route_rates, positions);
        identity_fixture_collect(expected, &expected_total, &expected_complete, positions, route_count, expected_scratch);
        identity_extent = 0;
        identities->scratch = kmalloc(ACPI_IDENT_SCRATCH_BYTES);
        i2cif_identity_join(positions, route_count, route_indexes);
        invalidate_catalog();
        i2cif_pump();
        limit = expected_total < ACPI_IDENT_NODES ? expected_total : ACPI_IDENT_NODES;
        for (i = 0; i <= limit; i++) {
            route_expected(&want, i == limit ? NULL : expected + i);
            memset(&got, 0xff, sizeof(got));
            check(v3->acpi_input_nodes(client, i, &got, &total, &complete) ==
                      (i == limit ? PLAT_I2C_NO_TARGET : PLAT_I2C_OK) &&
                  !memcmp(&got, &want, sizeof(got)) && total == expected_total &&
                  complete == expected_complete, "L routed input node and list bytes");
        }
        if (vector == 1 || vector == 2)
            check_firmware_keys(v3, client, expected, positions, vector == 1, 1);
        if (vector == 1)
            check_firmware_keys(v3, client, expected, positions, 1, 0);
    }
    route_vector_length = 0;
    check_identity_tables_route(v3, client);
    identity_extent = 0;
    identities->scratch = kmalloc(ACPI_IDENT_SCRATCH_BYTES);
    i2cif_identity_join(NULL, 0, NULL);
    invalidate_catalog();
    i2cif_pump();
}
#endif

/* Shared lifecycle checks after discovery through each real flat route. */
static void check_logical_route(const struct i2c_bus_if_v2 *v2,
                                const struct i2c_client *client, u32 owner)
{
    static const struct i2c_client peer = { NULL, NULL, NULL, NULL, NULL };
    PLAT_I2C_FLAT_ACQUIRE_REPLY r[4], extra;
    static const PLAT_I2C_CANDIDATE zero_candidate = { 0 };
    PLAT_I2C_CANDIDATE candidates[2], unused;
    PLAT_I2C_TARGET_INFO info;
    PLAT_I2C_TARGET tokens[2] = {0, 0}, rejected, old_token;
    struct i2c_inventory_entry entry;
    u32 cookie = 0, foreign, evidence;
    u16 total;
    u8 complete, fallback;
    unsigned n, i;
    int slot;

    check(v2 && v2->v1.size >= sizeof(*v2) && v2->v1.version == I2C_IF_VERSION &&
          v2->logical_acquire, "I route publishes the complete suffix");
    if (!v2 || v2->v1.size < sizeof(*v2) || !v2->logical_acquire) return;
    check_identity_route(&v2->v1, client);
#if PLAT_ACPI_IDENT_ENABLED
    if (i2c_bus_if_acpi_valid(&v2->v1))
        check_identity_vectors_route((const struct i2c_bus_if_v3 *)v2, client, owner);
#endif
    slot = client_index(client);
    check(slot >= 0 && clients[slot].image_refs == 1, "I route retains the native image pin");
    if (slot < 0) return;
    check_route_mixed_quota(v2, client);
    check_route_rejection(v2, client, slot);
    check(!v2->v1.addref(I2C_IF_IMAGE, &peer) && !v2->v1.register_client(&peer),
          "I route registers a peer for the foreign cookie test");
    check(!v2->target_inventory(&peer, &cookie, 0, &entry, &evidence, &total,
                                &complete, &fallback) && cookie,
          "I route obtains a native snapshot cookie");
    foreign = cookie;
    check(v2->target_inventory(client, &foreign, 0, &entry, &evidence, &total,
                               &complete, &fallback) == PLAT_I2C_NOT_READY && !foreign,
          "I route rejects a foreign cookie");

    for (n = 0; n < ARRAY_SIZE(r); n++) {
        int rc = v2->logical_acquire(client, &r[n]);
        check(!rc && r[n].Size == sizeof(r[n]) &&
              r[n].Version == PLAT_I2C_FLAT_ACQUIRE_VERSION && r[n].Bus && r[n].Drop,
              "I real startup supplies the routed binding pool");
        if (rc || !r[n].Bus || !r[n].Drop) break;
    }
    if (n == ARRAY_SIZE(r)) {
        check(v2->logical_acquire(client, &extra) == PLAT_I2C_ERR && !extra.Bus,
              "I fifth routed acquisition is refused");
        for (i = 0; i < 2; i++) {
            const PLAT_I2C_BUS *b = r[i].Bus;
            check(!b->Inventory(b, i, &candidates[i], &total, &complete, &fallback) &&
                  !b->Open(b, candidates[i].Id, &tokens[i], &info) && tokens[i],
                  "I concurrent routed binding opens its own target");
        }
        check(r[0].Bus != r[1].Bus && tokens[0] != tokens[1] &&
              r[1].Bus->State(r[1].Bus, tokens[0]) == PLAT_I2C_NOT_READY &&
              r[1].Bus->Open(r[1].Bus, candidates[0].Id, &rejected, &info) ==
                  PLAT_I2C_NOT_READY && !rejected,
              "I route rejects foreign token and candidate ID");
        {
            const PLAT_I2C_BUS *b = r[0].Bus;
            struct target_transfer scope;
            u8 data = 0xFF, no_bytes = 0xFF;
            u16 used = 0xFFFF;
            u32 sta = 1;
            unsigned reads = fixture_poll_reads;
            check(b->Write(b, tokens[0], &data, 1, &no_bytes) == PLAT_I2C_NOT_READY &&
                  no_bytes == 1, "I routed Write reaches the transfer stub");
            check(b->WriteRead(b, tokens[0], &data, 1, NULL, 0, &used, &no_bytes) ==
                      PLAT_I2C_ERR && !used && !no_bytes,
                  "I routed WriteRead rejects a zero read span");
            check(b->Evaluate(b, tokens[0], PLAT_I2C_METHOD_STA, &sta) ==
                      PLAT_I2C_UNSUPPORTED && !sta, "I routed Evaluate dispatches _STA");
            check(b->Gpio(b, tokens[0], PLAT_I2C_GPIO_INTERRUPT, &data) ==
                      PLAT_I2C_NO_TARGET && !data, "I routed GPIO reports the missing interrupt pin");
            fixture_poll_event = complete_routed_read;
            check(b->Poll(b, tokens[0], PLAT_I2C_POLL_START, &data, 1, &used, &no_bytes) ==
                      PLAT_I2C_OK && used == 1 && !no_bytes && data == 0xA5 &&
                  fixture_poll_reads == reads + 1 && !fixture_poll_event && !fixture_poll_reserved,
                  "I routed Poll START returns the stub byte");
            fixture_poll_event = NULL;
            data = 0xFF;
            reads = fixture_poll_reads;
            old_token = tokens[0];
            b->Close(b, old_token);
            check(b->State(b, old_token) == PLAT_I2C_NOT_READY,
                  "I route rejects a closed token");
            check(!b->Open(b, candidates[0].Id, &tokens[0], &info) &&
                  tokens[0] && tokens[0] != old_token,
                  "I route reopens with a distinct token while the peer stays open");
            check(b->State(b, old_token) == PLAT_I2C_NOT_READY,
                  "I route rejects stale status with the replacement live");
            fixture_poll_event = complete_routed_read;
            check(b->Read(b, old_token, &data, 1, &used, &no_bytes) == PLAT_I2C_NOT_READY &&
                  !used && data == 0xFF && !no_bytes && fixture_poll_reads == reads &&
                  fixture_poll_event == complete_routed_read,
                  "I route rejects stale transfer without controller access");
            fixture_poll_event = NULL;
            b->Attached(b, old_token);
            check(lookup_target_scope(NULL, b, tokens[0], &scope) && !scope.target->attached,
                  "I stale Attached leaves the replacement unattached");
            b->Close(b, old_token);
            check(b->State(b, tokens[0]) == PLAT_I2C_OK &&
                  r[1].Bus->State(r[1].Bus, tokens[1]) == PLAT_I2C_OK,
                  "I stale void calls leave the replacement and peer live");
            reads = fixture_poll_reads;
            b->Release(b);
            check(b->Inventory(b, 0, &unused, &total, &complete, &fallback) ==
                      PLAT_I2C_NOT_READY && !memcmp(&unused, &zero_candidate, sizeof(unused)) &&
                  !total && !complete && !fallback &&
                  b->Open(b, candidates[0].Id, &rejected, &info) == PLAT_I2C_NOT_READY &&
                      !rejected, "I final routed Release retires Inventory and Open");
#if PLAT_ACPI_IDENT_ENABLED
            {
                const struct i2c_bus_if_v3 *v3 = (const struct i2c_bus_if_v3 *)v2;
                PLAT_ACPI_IDENT empty, out;
                route_expected(&empty, NULL);
                memset(&out, 0xff, sizeof(out));
                check(v3->acpi_identity(client, b, 0, candidates[0].Id, &out) ==
                          PLAT_I2C_NOT_READY && !memcmp(&empty, &out, sizeof(out)),
                      "L identity rejects a binding retained only by an open target");
            }
#endif
            fixture_poll_event = complete_routed_read;
            check(!b->Read(b, tokens[0], &data, 1, &used, &no_bytes) &&
                  used == 1 && data == 0xA5 && !no_bytes && fixture_poll_reads == reads + 1,
                  "I retained target transfers live after final routed Release");
            fixture_poll_event = NULL;
            b->Close(b, tokens[0]);
            i2cif_pump();
            check(!find_binding(b), "I closing the retained target frees the released binding");
        }
        check(!r[1].Bus->Inventory(r[1].Bus, 0, &unused, &total, &complete, &fallback) &&
              total == 2 && !r[1].Bus->Inventory(r[1].Bus, total - 1, &unused,
                                                &total, &complete, &fallback) &&
              r[1].Bus->Inventory(r[1].Bus, total, &unused, &total, &complete, &fallback) ==
                  PLAT_I2C_NO_TARGET && !unused.Id && total == 2,
              "I routed Inventory reaches the final index and reports end with peers held");
        check(!r[3].Bus->Inventory(r[3].Bus, 0, &unused, &total, &complete, &fallback) &&
              total == 2 && unused.Id, "I routed Inventory starts a nonempty view");
        {
            u32 first_id = unused.Id;
            const PLAT_I2C_BUS *b = r[3].Bus;
            int status;
            invalidate_catalog();
            i2cif_pump();
            memset(&unused, 0xFF, sizeof(unused));
            total = complete = fallback = 1;
            check(b->Inventory(b, 1, &unused, &total, &complete, &fallback) ==
                      PLAT_I2C_NOT_READY && !memcmp(&unused, &zero_candidate, sizeof(unused)) &&
                  !total && !complete && !fallback,
                  "I same-size generation change clears stale final-index outputs");
            b = r[1].Bus;
            memset(&unused, 0xFF, sizeof(unused));
            total = complete = fallback = 1;
            check(b->Inventory(b, 2, &unused, &total, &complete, &fallback) ==
                      PLAT_I2C_NOT_READY && !memcmp(&unused, &zero_candidate, sizeof(unused)) &&
                  !total && !complete && !fallback &&
                  b->Open(b, candidates[1].Id, &rejected, &info) == PLAT_I2C_NOT_READY &&
                      !rejected, "I same-size generation change clears stale end outputs and IDs");
            r[3].Bus->Release(r[3].Bus);
            status = v2->logical_acquire(client, &r[3]);
            check(!status && r[3].Bus, "I released stale binding makes room for a fresh view");
            if (!status && r[3].Bus) {
                b = r[3].Bus;
                check(!b->Inventory(b, 0, &unused, &total, &complete, &fallback) &&
                      total == 2 && unused.Id && unused.Id != first_id,
                      "I replacement generation enumerates the same nonempty Total from zero");
            }
        }
        i2cif_owner_stop_later(owner, NULL);
        i2cif_pump();
        check(v2->target_inventory(&peer, &cookie, 0, &entry, &evidence, &total,
                                   &complete, &fallback) == PLAT_I2C_NOT_READY && !cookie,
              "I route rejects a stale cookie after invalidation");
        check(r[1].Bus->State(r[1].Bus, tokens[1]) == PLAT_I2C_NOT_READY,
              "I route revokes the open peer target when the owner stops");
        {
            int status;
            u32 retired_cookie = 0;
            if (r[3].Drop) {
                retired_cookie = find_binding(r[3].Bus)->cookie;
                r[3].Drop(r[3].Bus);
            }
            status = v2->logical_acquire(client, &r[3]);
            check(!status && r[3].Bus && find_binding(r[3].Bus)->cookie != retired_cookie,
                  "I invalidated binding frees capacity while a peer target remains open");
            if (!status && r[3].Bus) {
                const PLAT_I2C_BUS *b = r[3].Bus;
                check(b->Inventory(b, 0, &unused, &total, &complete, &fallback) ==
                          PLAT_I2C_NO_TARGET && !unused.Id && !total,
                      "I routed Inventory reports an empty new snapshot");
                invalidate_catalog();
                check(b->Inventory(b, 0, &unused, &total, &complete, &fallback) ==
                          PLAT_I2C_NOT_READY && !unused.Id && !total && !complete && !fallback,
                      "I invalidation retires an empty snapshot with peers held");
            }
        }
        v2->v1.unregister_client(client);
        find_binding(r[2].Bus)->bus.Version++;
        r[2].Drop(r[2].Bus);
        check(!find_binding(r[2].Bus), "I late Drop ignores Version with revoked peers live");
        r[1].Bus->Release(r[1].Bus);
        check(clients[slot].holds >= 1, "I released route stays pinned by a late target");
        r[1].Bus->Close(r[1].Bus, tokens[1]);
        if (r[3].Drop) r[3].Drop(r[3].Bus);
        n = 0;
    }
    while (n) {
        n--;
        r[n].Drop(r[n].Bus);
    }
    check(!clients[slot].holds && clients[slot].image_refs == 1,
          "I route balances target and acquisition pins");
    v2->v1.release(I2C_IF_IMAGE, &peer);
    v2->v1.release(I2C_IF_IMAGE, client);
    check(i2cif_reserve_exit(), "I route balances all image pins");
    i2cif_image_ready();
}
