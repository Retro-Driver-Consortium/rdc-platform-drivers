#include <stdio.h>
#include "s2fixture.h"

#if defined(__DOS__)
unsigned completed_fixtures;

void s2_fixture_complete(const char *name)
{
    ++completed_fixtures;
    printf("S2 complete %s\n", name);
}
#endif
#include <string.h>
#if defined(__DOS__)
#include <malloc.h>
#endif
#include "s2.h"
#include "fakes2.h"

static unsigned tests, failed;

void s2_check(int ok, unsigned line)
{
    ++tests;
    if (!ok) {
        ++failed;
        printf("S2 assertion at %u\n", line);
    }
}

#define CHECK(x) s2_check((x), __LINE__)

SSpan s2_text(const char *s)
{
    SSpan a;
    a.bytes = s;
    a.length = (unsigned)strlen(s);
    return a;
}

void s2_fixture_target(S2Target *t)
{
    memset(t, 0, sizeof(*t));
    t->family = S2_MIXED;
    t->drive = 'C';
    t->volume = s2_text("VOL-01");
    t->profile = s2_text("MAIN");
    t->tree = s2_text("C:\\WINDOWS");
    t->hives = s2_text("SYSTEM+USER");
    t->worker[S_ENTRY_DOS_INST] = s2_text("C:\\PLAT\\PLATINST.EXE");
    t->worker[S_ENTRY_9X_WIN] = s2_text("C:\\PLAT\\SETUP.EXE");
    t->worker[S_ENTRY_9X_BOX] = s2_text("C:\\PLAT\\SETUPDOS.EXE");
}

#if !defined(S2_DOS_SUPPORT)
#if !defined(S2_DOS_PAIR)
static S2Input input;
static S2Target target;
static unsigned char key[SJ_TARGET_MAX], other[SJ_TARGET_MAX];

static void command_cases(void)
{
    SInput raw;
    SSpan worker;
    SCommand c;
    SResult results[3];
    unsigned n;

    CHECK(s2_parse_raw(s2_text(" \"C:\\A B\\SETUP.EXE\" /LIST /LOG \"a b\" /O   /m:x  -NoI2C "),
                   1, &input, &raw, &worker) == S_PARSE_OK);
    CHECK(setup_parse(&raw, S_ENTRY_9X_WIN, &c) == S_PARSE_OK);
    CHECK(s2_equal(worker, s2_text("C:\\A B\\SETUP.EXE")));
    CHECK(s2_equal(c.log, s2_text("a b")));
    CHECK(s2_equal(c.device_tail, s2_text("  /m:x  -NoI2C ")));
    CHECK(s2_parse_raw(s2_text("/W:\"C:\\WIN 98\" /Y /BOOT:c: /MODE:REAL"),
                   0, &input, &raw, &worker) == S_PARSE_OK);
    CHECK(setup_parse(&raw, S_ENTRY_DOS_SETUP, &c) == S_PARSE_OK);
    CHECK(c.boot_drive == 'C' && s2_equal(c.windows, s2_text("C:\\WIN 98")));
    CHECK(s2_parse_raw(s2_text("/LOG \"a"), 0, &input, &raw, &worker) == S_PARSE_SYNTAX);
    CHECK(s2_parse_raw(s2_text("SETUP.EXE /LIST /VERIFY"), 1, &input, &raw,
                   &worker) == S_PARSE_OK);
    CHECK(setup_parse(&raw, S_ENTRY_9X_WIN, &c) == S_PARSE_SYNTAX);

    s2_fixture_target(&target);
    n = s2_target_key(&target, key, sizeof(key));
    CHECK(n != 0 && !s2_target_key(&target, other, n - 1));
    target.hives = s2_text("OTHER");
    CHECK(s2_target_key(&target, other, sizeof(other)) &&
          memcmp(key, other, n));
    target.drive = 'c';
    CHECK(!s2_target_key(&target, other, sizeof(other)));

    results[0].code = S_RESULT_RESTART;
    results[0].changed = 1;
    results[1].code = S_RESULT_OWNER;
    results[1].changed = 0;
    results[2].code = S_RESULT_REFUSED;
    results[2].changed = 0;
    CHECK(setup_result(results, 3) == 3);
    results[0].changed = 0;
    CHECK(setup_result(results, 3) == 5);
    results[2].code = S_RESULT_PENDING;
    CHECK(setup_result(results, 3) == 4);
    results[1].code = S_RESULT_PARTIAL;
    CHECK(setup_result(results, 3) == 2);
    S2_COMPLETE("command_cases");
}

#endif

static S2Fake fake;
#if !defined(S2_DOS_PAIR)
static S2FakeObject boot_saved[F2_BOOT_ALIASES];
static S2FakeDisk saved_target;
static FakeDisk saved_journal;
#endif
static S2IO io;
static SIO journal;
static S2Context ctx;
static SWorkspace workspace;
static SCheckpoint cp;
static SRecipe recipe;
static SDispatch dispatch;
static SResult result;
static SEffect effect[12], decoded[12], decoded_cleanup[4];
static SChange native_child, native_inverse, decoded_child[4], decoded_inverse[4];
static unsigned char bytes[F2_RECIPE], staged[F2_RECIPE];
static char strings[F2_RECIPE];
static S2Media media;
static unsigned cursors[] = { 3, 4 };
static const char *const resumes[] = {
    "C:\\PLAT\\PLATINST.EXE /W:C:\\WINDOWS /BOOT:C: /RESUME"
};
static const char verify[] = "C:\\PLAT\\SETUP.EXE /VERIFY";
static const char recover[] = "C:\\PLAT\\PLATINST.EXE /W:C:\\WINDOWS /BOOT:C: /RECOVER";
static const char win_recover[] = "C:\\PLAT\\SETUP.EXE /RECOVER";
static const char recover_tail[] = "/W:C:\\WINDOWS /BOOT:C: /RECOVER";
static const char resume_tail[] = "/W:C:\\WINDOWS /BOOT:C: /RESUME";

static void prepare(void)
{
    memset(&ctx, 0, sizeof(ctx));
    ctx.store.bytes = bytes;
    ctx.store.capacity = sizeof(bytes);
    ctx.store.effects = decoded;
    ctx.store.effect_capacity = sizeof(decoded) / sizeof(decoded[0]);
    ctx.store.cleanup = decoded_cleanup;
    ctx.store.cleanup_capacity = sizeof(decoded_cleanup) / sizeof(decoded_cleanup[0]);
    ctx.store.children = decoded_child;
    ctx.store.inverse_children = decoded_inverse;
    ctx.store.child_capacity = sizeof(decoded_child) / sizeof(decoded_child[0]);
    ctx.store.strings = strings;
    ctx.store.string_capacity = sizeof(strings);
    ctx.staged_bytes = staged;
    ctx.staged_length = sizeof(staged);
    CHECK(s2_attach(&ctx, &io) == SIO_OK);
}

static void primitive(SEffect *e, SKind kind, const char *rule, const char *object)
{
    memset(e, 0, sizeof(*e));
    e->rule = s2_text(rule);
    e->forward.object.kind = kind;
    e->forward.object.scope = SP_INSTANCE;
    e->forward.object.object = s2_text(object);
    e->forward.after.presence = SP_PRESENT;
    e->forward.after.data.value.type = SP_BINARY;
    e->forward.after.data.value.data = s2_text("test");
    e->inverse.object = e->forward.object;
    e->inverse.before = e->forward.after;
    e->owner_after = s2_text("OWN");
    e->first_original = s2_text("ABSENT");
    e->pre_run = e->first_original;
}

static const char native_options[] = " /NOI2C";
static SEffect registry_source;
static S2OptionSources load_sources;
static S2Policy load_policy;
static S2OptionEdits load_edits;
static S2DeviceCheck loader_check;
static S2Edit loader_edit;
static S2Policy loader_policy;
static int loader_snapshot, loader_image_changed, missing_input;
static int provider_change, zero_live_identity, profile_ineligible, resident_snapshot;
static SU32 observed_caps;
static SManifest changed_manifest;
static unsigned input_lines;
static const char *input_output[8];
static void input_message(void *, const char *);
static const S2Input9x ordinary_input = { { S2_VERSION_NO_FAILURE, S2_VERSION_ABSENT, 0, 0 },
    S2_SERVICE_IDLE, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1 };
static S2Input9x input_evidence;
static const S2Input9x *input_snapshot;
static S2DosInventory *dos_snapshot;
static S2DosInventory dos_inventory;
static S2BootFiles dos_files;
static SBootProgram dos_program, disk_program;
static S2BootProof dos_paths;
static int fail_startup_gap;
static int (*disk_snapshot)(void *, const S2Target *, S2Inventory *);

static int load_snapshot(void *opaque, const S2Target *target, S2Inventory *inv)
{
    unsigned i;
    int status = disk_snapshot(opaque, target, inv);

    if (status != SIO_OK)
        return status;
    if (changed_manifest.identity.length)
        inv->manifest = &changed_manifest;
    inv->dos = dos_snapshot;
    inv->live_identity = zero_live_identity ? 0 : (provider_change && fake.locked ? 2 : 1);
    if (profile_ineligible)
        inv->facts.eligible_dos_profile = 0;
    if (fake.manifest.i2c_binding == SP_I2C_FLAT_SUFFIX) {
        inv->observed.flat_provider = fake.manifest.flat_provider;
        inv->observed.flat_provider.capabilities = 0;
        inv->observed.flat_provider.capabilities_present = SP_ABSENT;
    }
    if (observed_caps) {
        inv->observed.flat_provider.capabilities = observed_caps;
        inv->observed.flat_provider.capabilities_present = SP_PRESENT;
    }
    inv->input9x = missing_input ? 0 : input_snapshot ? input_snapshot : &ordinary_input;
    if (missing_input == 2 || resident_snapshot)
        inv->options = &load_sources;
    if (resident_snapshot) {
        inv->win_policy = &load_policy;
        inv->option_workspace = &load_edits;
    }
    if (loader_snapshot)
        inv->device = &loader_check;
    for (i = 0; i < media.count; ++i)
        if (media.effects[i].children == &native_child) {
            inv->options = &load_sources;
            inv->win_policy = &load_policy;
            inv->option_workspace = &load_edits;
            break;
        }
    return SIO_OK;
}

static void fixture(void)
{
    loader_snapshot = loader_image_changed = missing_input = 0;
    dos_snapshot = 0;
    input_snapshot = 0;
    provider_change = zero_live_identity = profile_ineligible = resident_snapshot = 0;
    observed_caps = 0;
    changed_manifest.identity = s2_text("");
    input_lines = 0;
    media.pair9x = 0;
    s2_fake_init(&fake, &io, &journal);
    disk_snapshot = io.snapshot;
    io.snapshot = load_snapshot;
    io.input_message = input_message;
    prepare();
    fake.target.family = S2_9X;
    primitive(effect, SP_9X_HIVE, "hive", "USER.DAT");
    effect[0].forward.object.scope = SP_SHARED;
    effect[0].forward.before = effect[0].forward.after;
    memset(&effect[0].forward.after, 0, sizeof(SState));
    effect[0].inverse.object = effect[0].forward.object;
    effect[0].inverse.before = effect[0].forward.after;
    effect[0].inverse.after = effect[0].forward.before;
    effect[0].owner_before = effect[0].owner_after;
    effect[0].owner_after = s2_text("");
    fake.durable.file[10].present = 1;
    fake.durable.file[10].type = SP_BINARY;
    fake.durable.file[10].length = 4;
    memcpy(fake.durable.file[10].bytes, "test", 4);
    fake.durable.file[10].owner_length = 3;
    memcpy(fake.durable.file[10].owner, "OWN", 3);
    fake.durable.file[5] = fake.durable.file[7] = fake.durable.file[9] =
        fake.durable.file[10];
    fake.durable.file[5].cluster = 7;
    fake.durable.file[7].cluster = 9;
    fake.durable.file[9].cluster = 11;
    fake.working = fake.durable;
    primitive(effect + 1, SP_FLAT_INI, "ini", "SYSTEM.INI");
    primitive(effect + 2, SP_FLAT_FILE, "file", "PLAT.VXD");
    primitive(effect + 3, SP_FLAT_FILE, "file", "PLATUNIN.EXE");
    memset(&native_child, 0, sizeof(native_child));
    native_child.object.kind = SP_9X_VALUE;
    native_child.object.object = s2_text("PLATDRV");
    native_child.object.field = s2_text("Options");
    native_child.after.presence = SP_PRESENT;
    native_child.after.data.value.type = SP_STRING;
    native_child.after.data.value.data.bytes = native_options;
    native_child.after.data.value.data.length = sizeof(native_options);
    primitive(&registry_source, SP_9X_VALUE, "value", "PLATDRV");
    registry_source.forward.object.field = s2_text("Options");
    memset(&load_sources, 0, sizeof(load_sources));
    load_sources.registry.effect = &registry_source;
    load_sources.registry.known = load_sources.registry.writable = 1;
    load_sources.standalone = S2_LOAD_LATE;
    load_sources.coexist_known = S2_COEXIST_ALL;
    load_policy.relocation = S2_MOVE_NORMAL;
    native_inverse = native_child;
    native_inverse.before = native_child.after;
    native_inverse.after = native_child.before;
    fake.deferred_child = &native_child;
    fake.deferred_inverse = &native_inverse;
    primitive(effect + 4, SP_FLAT_FILE, "file", "PLATTMP.BIN");
    effect[4].forward.before = effect[4].forward.after;
    memset(&effect[4].forward.after, 0, sizeof(SState));
    effect[4].inverse.before = effect[4].forward.after;
    effect[4].inverse.after = effect[4].forward.before;
    effect[4].owner_before = effect[4].owner_after;
    effect[4].owner_after = s2_text("");
    media.manifest = &fake.manifest;
    fake.manifest.rules = effect;
    fake.manifest.rule_count = 5;
    media.effects = effect;
    media.count = 4;
    media.cleanup = effect + 4;
    media.cleanup_count = 1;
    memset(&recipe, 0, sizeof(recipe));
    recipe.generation = 1;
    recipe.count = 4;
    recipe.operation = 1;
    recipe.cleanup_count = 1;
    recipe.recover_command = recover;
    recipe.trial_command = verify;
    recipe.handoffs = 2;
    recipe.apply_command_count = 1;
    recipe.handoff_cursors = cursors;
    recipe.apply_commands = resumes;
}

static int dispatch_raw(const char *raw, SEntry entry, int new_operation)
{
    return s2_dispatch(&ctx, &workspace, &cp, s2_text(raw), entry,
                       new_operation ? &media : 0, new_operation ? &recipe : 0,
                       &dispatch, &result);
}

static int start(void)
{
    return dispatch_raw("C:\\PLAT\\SETUP.EXE /YES", S_ENTRY_9X_WIN, 1);
}

static void golden_bytes(const char *label)
{
    unsigned i;

    printf("%s", label);
    for (i = 0; i < fake.durable.recipe[0].length; ++i)
        printf(" %02x", (unsigned)fake.durable.recipe[0].bytes[i]);
    putchar('\n');
}

#if !defined(S2_DOS_PAIR)
static void refusal_cases(void)
{
    unsigned i;

    for (i = 1; i <= 7; ++i) {
        fixture();
        fake.race = i;
        CHECK(start() == 1 && !fake.changes && !fake.s1.writes);
    }
    fixture();
    fake.multitask = 1;
    CHECK(start() == 5 && !fake.starts);
    fixture();
    fake.bridge_lost = 1;
    CHECK(start() == 5 && !fake.starts);
    fixture();
    fake.write_behind = 1;
    CHECK(start() == 1 && !fake.starts && !fake.s1.writes);
    fixture();
    fake.invalidation_failed = 1;
    CHECK(start() == 1 && !fake.starts && !fake.s1.writes);
    fixture();
    fake.durable.file[0].present = fake.durable.file[1].present = 1;
    fake.durable.file[0].cluster = fake.durable.file[1].cluster = 9;
    fake.working = fake.durable;
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);
    CHECK(fake.durable.file[0].present && fake.durable.file[1].present);
    fixture();
    fake.durable.file[0].orphan = 1;
    fake.working = fake.durable;
    CHECK(start() == 1 && fake.durable.file[0].orphan && !fake.changes);
    fixture();
    effect[0].inverse.object = effect[1].forward.object;
    CHECK(start() == 1 && !fake.s1.writes);
    fixture();
    effect[0].forward.object.kind = SP_SERVICE;
    effect[0].inverse.object.kind = SP_SERVICE;
    CHECK(start() == 1 && !fake.s1.writes);
    fixture();
    effect[2] = effect[1];
    CHECK(start() == 1 && !fake.s1.writes);
    fixture();
    fake.shared_slot = 2;
    CHECK(start() == 1 && !fake.s1.writes);
    fixture();
    fake.working.file[1].present = fake.durable.file[1].present = 1;
    fake.working.file[1].owner[0] = fake.durable.file[1].owner[0] = 'X';
    fake.working.file[1].owner_length = fake.durable.file[1].owner_length = 1;
    CHECK(start() == 1 && !fake.s1.writes && fake.durable.file[1].present);
    fixture();
    recipe.recover_command = "C:\\PLAT\\SETUP.EXE /VERIFY";
    CHECK(start() == 1 && !fake.s1.writes);
    fixture();
    recipe.generation = 2;
    CHECK(start() == 1 && !fake.s1.writes);
    fixture();
    fake.stale = fake.owner_ended = 1;
    CHECK(start() == 5 && !fake.changes && !fake.locked);
    fixture();
    fake.restored = SJ_PROVED;
    CHECK(start() == 4);
    s2_fake_crash(&fake);
    prepare();
    fake.stale = fake.owner_ended = 1;
    CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == 0 && !fake.locked);
    fixture();
    CHECK(dispatch_raw("A:\\SETUP.EXE /YES", S_ENTRY_9X_WIN, 1) == 4);
    CHECK(workspace.command && !strcmp(workspace.command, resumes[0]));
    fixture();
    fake.restored = SJ_PROVED;
    CHECK(start() == 4);
    CHECK(dispatch_raw(verify, S_ENTRY_9X_WIN, 0) == 4 && cp.phase == SJ_APPLY);
    CHECK(dispatch_raw("C:\\PLAT\\SETUP.EXE /UPGRADE /RECOVER",
                       S_ENTRY_9X_WIN, 0) == 1);
    CHECK(dispatch_raw("/W:C:\\WIN~1 /BOOT:C: /RESUME", S_ENTRY_DOS_INST, 0) == 4);
    CHECK(cp.phase == SJ_APPLY && (cp.flags & SJ_HANDOFF));
    CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == 0);
    CHECK(cp.phase == SJ_SETTLED && cp.cursor == 0 && !fake.durable.file[0].present);
    fixture();
    CHECK(start() == 4);
    fake.race_bank = cp.slot + 1u;
    i = fake.changes;
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == 5 && fake.changes == i);
    fixture();
    fake.restored = SJ_PROVED;
    CHECK(start() == 4);
    s2_fake_crash(&fake);
    prepare();
    fake.durable.original = 0;
    i = fake.changes;
    CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == 4);
    CHECK(fake.changes == i && fake.durable.file[1].present);
    S2_COMPLETE("refusal_cases");
}

#endif

#if !defined(S2_DOS_TRANSACTION)
static void malformed_recipe_cases(void)
{
    static unsigned char limit_bytes[S2_RECIPE_MAX];
    static char padding[S2_RECIPE_MAX];
    unsigned saved;
    SJWord crc;
    SPlan plan;

    fixture();
    CHECK(start() == 4);
    /* Flip the unattended byte after the last plan span (boot profile). */
    for (saved = 0; saved + 12u <= fake.durable.recipe[0].length; ++saved)
        if (!memcmp(fake.durable.recipe[0].bytes + saved, "\004\000MAIN\000\000\004\000\001\000", 12))
            break;
    CHECK(saved + 12u <= fake.durable.recipe[0].length);
    if (saved + 12u > fake.durable.recipe[0].length)
        return;
    fake.durable.recipe[0].bytes[saved + 6u] = 1;
    crc = cp.recipe_crc;
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_FOREIGN);
    cp.recipe_crc = sj_crc32(0, fake.durable.recipe[0].bytes, fake.durable.recipe[0].length);
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_OK &&
          ctx.bound_plan.unattended == 1);
    fake.durable.recipe[0].bytes[saved + 6u] = 0;
    cp.recipe_crc = crc;
    saved = fake.durable.recipe[0].bytes[0];
    crc = cp.recipe_crc;
    fake.durable.recipe[0].bytes[0] = 1;
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_FOREIGN);
    cp.recipe_crc = sj_crc32(0, fake.durable.recipe[0].bytes, fake.durable.recipe[0].length);
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_FOREIGN);
    fake.durable.recipe[0].bytes[0] = (unsigned char)saved;
    cp.recipe_crc = crc;
    /* The unpublished boot extension ends with the two-byte flags word. */
    fake.durable.recipe[0].bytes[cp.recipe_length - 2u] ^= 4u;
    cp.recipe_crc = sj_crc32(0, fake.durable.recipe[0].bytes, fake.durable.recipe[0].length);
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_FOREIGN);
    fake.durable.recipe[0].bytes[cp.recipe_length - 2u] ^= 4u;
    cp.recipe_crc = crc;
    fake.durable.recipe[0].bytes[cp.recipe_length - 1u] ^= 0x80u;
    cp.recipe_crc = sj_crc32(0, fake.durable.recipe[0].bytes, fake.durable.recipe[0].length);
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_FOREIGN);
    fake.durable.recipe[0].bytes[cp.recipe_length - 1u] ^= 0x80u;
    cp.recipe_crc = crc;
    --cp.recipe_length;
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_SHORT);
    ++cp.recipe_length;
    ++cp.generation;
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_MISSING);
    --cp.generation;
    ++cp.operation;
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_FOREIGN);
    --cp.operation;
    fake.fault = F_SHORT;
    fake.fault_edge = fake.edges + 3u;
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_SHORT);

    fixture();
    CHECK(start() == 4);
    plan = ctx.bound_plan;
    ctx.store.bytes = limit_bytes;
    ctx.store.capacity = sizeof(limit_bytes);
    plan.space.length += (unsigned)(S2_RECIPE_MAX - cp.recipe_length);
    plan.space.bytes = padding;
    memset(padding, 'X', plan.space.length + 1u);
    CHECK(s2_seal(&plan, &ctx.store, &recipe) == SIO_OK &&
          recipe.length == S2_RECIPE_MAX);
    ++plan.space.length;
    CHECK(s2_seal(&plan, &ctx.store, &recipe) == SIO_SHORT);
    fixture();
    media.count = S2_LIMIT + 1u;
    CHECK(start() == 1 && !fake.s1.writes);
    S2_COMPLETE("malformed_recipe_cases");
}

#endif

#if !defined(S2_DOS_PAIR)
static void storage_cases(void)
{
    unsigned flush_at, bank_at, i;
    static const FakeFault tears[] = { F_PREFIX, F_MIXED, F_DIR_TEAR };
    static const char value_bytes[] = { 'a', 'b', 0 };
    SObserved seen;

    fixture();
    CHECK(start() == 4);
    flush_at = fake.flush_edge;
    bank_at = fake.s1.first_bank_edge;
    for (i = 0; i < sizeof(tears) / sizeof(tears[0]); ++i) {
        fixture();
        fake.s1.fault = tears[i];
        fake.s1.fault_edge = bank_at;
        CHECK(start() != 0 && !fake.changes);
    }
    fixture();
    fake.restored = SJ_PROVED;
    fake.fault = F_DROP;
    fake.fault_edge = flush_at;
    CHECK(start() == 2);
    s2_fake_crash(&fake);
    prepare();
    CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == 0 &&
          !fake.durable.file[0].present);

    fixture();
    fake.restored = SJ_PROVED;
    CHECK(start() == 4);
    fake.durable.file[6] = fake.durable.file[1];
    fake.working = fake.durable;
    CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == 4);
    CHECK(fake.durable.file[6].present && fake.durable.file[1].present);
    fake.durable.file[6].present = fake.working.file[6].present = 0;
    fake.durable.file[1].orphan = fake.working.file[1].orphan = 1;
    CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == 4);
    CHECK(fake.durable.file[1].present && fake.durable.file[1].orphan);
    fake.durable.file[1].orphan = fake.working.file[1].orphan = 0;
    CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == 0);

    fixture();
    fake.target.family = S2_9X;
    primitive(effect, SP_9X_VALUE, "registration", "UNINSTALL\\PLATFORM");
    effect[0].forward.object.field = s2_text("UninstallString");
    effect[0].forward.after.data.value.type = SP_STRING;
    effect[0].forward.after.data.value.data.bytes = value_bytes;
    effect[0].forward.after.data.value.data.length = sizeof(value_bytes);
    effect[0].inverse.object = effect[0].forward.object;
    effect[0].inverse.before = effect[0].forward.after;
    media.count = fake.manifest.rule_count = recipe.count = 1;
    media.cleanup_count = recipe.cleanup_count = 0;
    recipe.handoffs = recipe.apply_command_count = 0;
    CHECK(start() == 0 && result.changed);
    s2_fake_crash(&fake);
    prepare();
    CHECK(io.query(io.ctx, &effect[0].forward.object, &seen) == SIO_OK &&
          s2_state_equal(&seen.current, &effect[0].forward.after));
    CHECK(dispatch_raw(verify, S_ENTRY_9X_WIN, 0) == 0 && !result.changed);
    S2_COMPLETE("storage_cases");
}

static void rename_fixture(void)
{
    static const unsigned trial_cursor[] = { 1 };
    S2FakeObject *file;

    fixture();
    fake.target.family = S2_DOS;
    fake.target.tree = fake.target.hives = s2_text("");
    media.effects = effect + 1;
    primitive(effect + 1, SP_FAT_RENAME, "rename", "CONFIG.SYS");
    effect[1].forward.object.field = s2_text("CONFIG.SY~");
    effect[1].forward.before = effect[1].forward.after;
    memset(&effect[1].forward.after, 0, sizeof(SState));
    effect[1].inverse.object = effect[1].forward.object;
    effect[1].inverse.before = effect[1].forward.after;
    effect[1].inverse.after = effect[1].forward.before;
    effect[1].owner_before = effect[1].owner_after;
    file = &fake.durable.file[0];
    file->cluster = 12;
    file->length = 4;
    file->present = 1;
    file->type = SP_BINARY;
    memcpy(file->bytes, "test", 4);
    memcpy(file->owner, "OWN", 3);
    file->owner_length = 3;
    fake.working = fake.durable;
    media.count = recipe.count = 1;
    media.cleanup_count = recipe.cleanup_count = recipe.apply_command_count = 0;
    recipe.handoffs = 1;
    recipe.handoff_cursors = trial_cursor;
    recipe.recover_command = "C:\\PLAT\\PLATINST.EXE /BOOT:C: /RECOVER";
    recipe.trial_command = "C:\\PLAT\\PLATINST.EXE /BOOT:C: /VERIFY";
    fake.live = SJ_OWED;
}

static void rename_cases(void)
{
    unsigned flush_at;

    rename_fixture();
    fake.restored = SJ_PROVED;
    CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == 4 &&
          !fake.durable.file[0].present &&
          fake.durable.alias[0].present && fake.durable.alias[0].cluster == 12);
    flush_at = fake.flush_edge;
    s2_fake_crash(&fake);
    prepare();
    CHECK(dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0) == 0);
    CHECK(fake.durable.file[0].present && fake.durable.file[0].cluster == 12 &&
          !fake.durable.alias[0].present && !memcmp(fake.durable.file[0].bytes, "test", 4));

    rename_fixture();
    fake.restored = SJ_PROVED;
    fake.fault = F_PREFIX;
    fake.fault_edge = flush_at;
    CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == 2 &&
          fake.durable.file[0].present && fake.durable.alias[0].present);
    s2_fake_crash(&fake);
    prepare();
    CHECK(dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0) == 4);
    CHECK(fake.durable.file[0].present && fake.durable.alias[0].present &&
          fake.durable.file[0].cluster == fake.durable.alias[0].cluster);
    fake.durable.file[0].present = fake.working.file[0].present = 0;
    fake.durable.alias[0].orphan = fake.working.alias[0].orphan = 1;
    CHECK(dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0) == 4);
    CHECK(fake.durable.alias[0].present && fake.durable.alias[0].orphan);
    S2_COMPLETE("rename_cases");
}

typedef enum { BOOT_EDGE, RESUME_EDGE, VERIFY_EDGE, RECOVERY_EDGE } Leg;

static int run_leg(Leg leg)
{
    switch (leg) {
    case BOOT_EDGE:
        return s2_fake_boot(&fake) == SIO_OK ? 0 : 4;
    case RESUME_EDGE:
        fake.live = SJ_OWED;
        return dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0);
    case VERIFY_EDGE:
        fake.live = SJ_PROVED;
        return dispatch_raw(verify, S_ENTRY_9X_WIN, 0);
    default:
        return dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0);
    }
}

static void reopen_saved(void)
{
    fake.durable = saved_target;
    fake.s1.durable = saved_journal;
    s2_fake_crash(&fake);
    prepare();
}

static void cut_leg(Leg leg)
{
    unsigned i, edges, journal_edges, tries, completed_apply = 0;
    int result_code;
    Leg retry;

    fixture();
    if (leg == RECOVERY_EDGE)
        fake.restored = SJ_PROVED;
    CHECK(start() == 4);
    s2_fake_crash(&fake);
    prepare();
    if (leg == RESUME_EDGE || leg == VERIFY_EDGE)
        CHECK(s2_fake_boot(&fake) == SIO_OK);
    if (leg == VERIFY_EDGE)
        CHECK(run_leg(RESUME_EDGE) == 4 && cp.phase == SJ_TRIAL);
    saved_target = fake.durable;
    saved_journal = fake.s1.durable;
    reopen_saved();
    result_code = run_leg(leg);
    CHECK(result_code == (leg == RESUME_EDGE ? 4 : 0));
    if (leg == VERIFY_EDGE || leg == RECOVERY_EDGE)
        CHECK(!fake.durable.file[8].present && cp.phase == SJ_SETTLED);
    edges = fake.edges;
    journal_edges = fake.s1.edges;
    printf("golden leg %u %u %u\n", (unsigned)leg, edges, journal_edges);
    for (i = 1; i <= edges + journal_edges; ++i) {
        reopen_saved();
        if (i <= edges)
            fake.cut = i;
        else
            fake.s1.cut = i - edges;
        (void)run_leg(leg);
        s2_fake_crash(&fake);
        prepare();
        retry = leg;
        for (tries = 0; tries < 3u; ++tries) {
            if (retry == VERIFY_EDGE || retry == RESUME_EDGE) {
                CHECK(dispatch_raw("C:\\PLAT\\SETUP.EXE /LIST", S_ENTRY_9X_WIN, 0) == 0);
                if (leg == RESUME_EDGE && tries == 0 && cp.phase == SJ_APPLY &&
                    cp.cursor == cp.count && !(cp.flags & SJ_HANDOFF)) {
                    ++completed_apply;
                    CHECK(dispatch.pending_action == S_RECOVER &&
                          s2_equal(dispatch.next_command, s2_text(recover)));
                }
                if (dispatch.pending_action == S_RECOVER) {
                    fake.restored = SJ_PROVED;
                    retry = RECOVERY_EDGE;
                } else if (dispatch.pending_action == S_VERIFY) {
                    retry = VERIFY_EDGE;
                }
            }
            result_code = run_leg(retry);
            if (result_code == 0)
                break;
            s2_fake_crash(&fake);
            prepare();
        }
        if (leg == RESUME_EDGE)
            CHECK(result_code == 0 && cp.phase == SJ_SETTLED);
        CHECK(!fake.locked && fake.durable.worker && fake.durable.original);
        if (leg == BOOT_EDGE)
            CHECK(result_code == 0 && fake.durable.booted && fake.durable.redetected &&
                  fake.durable.registry[0].present);
        if (retry == RECOVERY_EDGE)
            CHECK(result_code == 0 && cp.phase == SJ_SETTLED &&
                  !fake.durable.file[0].present && !fake.durable.file[1].present &&
                  !fake.durable.file[8].present);
        if (retry == VERIFY_EDGE)
            CHECK(result_code == 0 && cp.phase == SJ_SETTLED &&
                  fake.durable.file[0].present && fake.durable.file[1].present &&
                  !fake.durable.file[8].present);
    }
    if (leg == RESUME_EDGE)
        CHECK(completed_apply);
    switch (leg) {
    case BOOT_EDGE: S2_COMPLETE("boot_cut_leg"); break;
    case RESUME_EDGE: S2_COMPLETE("resume_cut_leg"); break;
    case VERIFY_EDGE: S2_COMPLETE("verify_cut_leg"); break;
    default: S2_COMPLETE("recovery_cut_leg"); break;
    }
}

static const unsigned hold_slots[] = { 5, 7, 9 };

static void attr_effect(SEffect *e, const char *name, unsigned long before,
                        unsigned long after, const char *owner)
{
    primitive(e, SP_FLAT_ATTRS, "attrs", name);
    e->forward.after.data.value.type = SP_DWORD;
    e->forward.after.data.value.data = s2_text("");
    e->forward.after.data.value.dword = after;
    e->forward.before = e->forward.after;
    e->forward.before.data.value.dword = before;
    e->inverse.before = e->forward.after;
    e->inverse.after = e->forward.before;
    e->owner_before = e->owner_after = s2_text(owner);
}

static void mixed_fixture(int attrs)
{
    static const char *const names[] = { "IO.SYS", "WIN.COM", "VMM32.VXD" };
    static const unsigned mixed_cursors[] = { 0, 8 };
    static const unsigned attr_cursors[] = { 0, 12 };
    SEffect *hold, *release;
    unsigned long original = attrs == 2 ? 0x80010007UL : 7UL;
    unsigned long required = attrs == 2 ? 0x80000003UL : 3UL;
    unsigned long cleared = original & ~required;
    unsigned i;

    fixture();
    fake.target.family = S2_MIXED;
    memset(effect, 0, sizeof(effect));
    effect[0].rule = s2_text("maintenance-boot");
    effect[0].forward.object.kind = SP_BOOT_PREREQUISITE;
    effect[0].inverse.object = effect[0].forward.object;
    for (i = 0; i < 3u; ++i) {
        hold = effect + 1u + i;
        primitive(hold, SP_9X_HOLD, "startup-hold", names[i]);
        hold->forward.object.scope = SP_SHARED;
        hold->forward.before = hold->forward.after;
        memset(&hold->forward.after, 0, sizeof(SState));
        hold->inverse.object = hold->forward.object;
        hold->inverse.before = hold->forward.after;
        hold->inverse.after = hold->forward.before;
        hold->owner_before = hold->owner_after;
        hold->owner_after = s2_text("HOLD");
        release = effect + 7u - i;
        *release = *hold;
        release->forward = hold->inverse;
        release->inverse = hold->forward;
        release->owner_before = hold->owner_after;
        release->owner_after = hold->owner_before;
    }
    primitive(effect + 4, SP_DOS_STARTUP, "dos-startup", "CONFIG.SYS");
    recipe.count = media.count = fake.manifest.rule_count = 8;
    recipe.cleanup_count = media.cleanup_count = 0;
    recipe.handoff_cursors = mixed_cursors;
    if (attrs) {
        effect[10] = effect[7];
        memmove(effect + 4, effect + 2, 5u * sizeof(*effect));
        effect[2] = effect[1];
        effect[2].required_clear = effect[10].required_clear = required;
        effect[2].forward.before.data.value.dword = cleared;
        effect[2].inverse.after = effect[2].forward.before;
        effect[10].forward = effect[2].inverse;
        effect[10].inverse = effect[2].forward;
        attr_effect(effect + 1, "IO.SYS", original, cleared, "OWN");
        attr_effect(effect + 3, "IO.S2H", cleared, original, "HOLD");
        attr_effect(effect + 9, "IO.S2H", original, cleared, "HOLD");
        attr_effect(effect + 11, "IO.SYS", cleared, original, "OWN");
        fake.working.file[5].attributes = fake.durable.file[5].attributes = original;
        recipe.count = media.count = fake.manifest.rule_count = 12;
        recipe.handoff_cursors = attr_cursors;
    }
}

static int (*read_mixed)(void *, const SEffect *, SObservation *);
static unsigned tamper_slot;
static int tamper_inverse;

static int mixed_read(void *opaque, const SEffect *e, SObservation *out)
{
    S2Fake *f = opaque;
    int status = read_mixed(opaque, e, out);

    if (status == SIO_OK && tamper_slot &&
        e->forward.object.kind == SP_9X_HOLD &&
        s2_equal(e->forward.object.object, s2_text("VMM32.VXD")) &&
        (tamper_inverse ? e->forward.before.presence == SP_ABSENT &&
                          out->state == SJ_BEFORE :
                          e->forward.before.presence == SP_PRESENT &&
                          out->state == SJ_AFTER)) {
        f->durable.alias[tamper_slot].bytes[0] ^= 1;
        tamper_slot = 0;
    }
    return status;
}

static void tamper_held(unsigned slot, int inverse)
{
    read_mixed = io.read_durable;
    io.read_durable = mixed_read;
    tamper_slot = slot;
    tamper_inverse = inverse;
}

static void mixed_handoff(void)
{
    CHECK(start() == 4 && cp.phase == SJ_APPLY && cp.cursor == 0 &&
          (cp.flags & SJ_HANDOFF) && !fake.changes &&
          fake.durable.file[5].present && fake.durable.file[7].present &&
          fake.durable.file[9].present);
    s2_fake_crash(&fake);
    prepare();
    CHECK(run_leg(RESUME_EDGE) == 4 && cp.cursor == 0 &&
          (cp.flags & SJ_HANDOFF) && !fake.changes);
    fake.maintenance_boot = 1;
}

static int payload_before_release(void *opaque, const SEffect *e, SObservation *out)
{
    S2Fake *f = opaque;
    int status = read_mixed(opaque, e, out);

    if (status == SIO_OK && out->state == SJ_BEFORE &&
        e->forward.object.kind == SP_9X_HOLD &&
        e->forward.before.presence == SP_ABSENT &&
        s2_equal(e->forward.object.object, s2_text("VMM32.VXD"))) {
        /* Lose the durable payload after its cursor advanced. */
        memset(&f->durable.file[0], 0, sizeof(f->durable.file[0]));
    }
    return status;
}

static void mixed_payload_readback(void)
{
    unsigned i;

    mixed_fixture(0);
    mixed_handoff();
    read_mixed = io.read_durable;
    io.read_durable = payload_before_release;
    CHECK(run_leg(RESUME_EDGE) == S_RESULT_PARTIAL &&
          cp.phase == SJ_APPLY && cp.cursor == 5 && fake.changes == 4 &&
          fake.working.file[0].present && !fake.durable.file[0].present);
    for (i = 0; i < sizeof(hold_slots) / sizeof(hold_slots[0]); ++i) {
        unsigned slot = hold_slots[i];

        CHECK(!fake.durable.file[slot].present && fake.durable.alias[slot].present &&
              !fake.working.file[slot].present && fake.working.alias[slot].present);
    }
    S2_COMPLETE("mixed_payload_readback");
}

static int fixture_plan_status(void)
{
    S2Inventory inv;
    SPlan plan;
    SCommand command;

    memset(&command, 0, sizeof(command));
    if (s2_inventory(&io, &fake.target, &inv) != SIO_OK)
        return SP_PREREQUISITE;
    return s2_plan(&command, &inv, &media, &recipe, &plan);
}

static void mixed_plan_shape(void)
{
    static const unsigned longer_cursors[] = { 0, 9 };
    static const unsigned shorter_cursors[] = { 0, 7 };

    mixed_fixture(0);
    effect[0] = effect[4];
    primitive(effect + 4, SP_DOS_STARTUP, "dos-startup", "FDCONFIG.SYS");
    CHECK(fixture_plan_status() == SP_SCHEMA);
    CHECK(start() == S_RESULT_REFUSED && !fake.changes && !fake.s1.writes &&
          !fake.durable.staged && !fake.durable.file[0].present);
    CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_REFUSED &&
          !fake.changes && !fake.s1.writes && !fake.durable.staged &&
          !fake.durable.file[0].present && !fake.working.file[0].present);

    mixed_fixture(0);
    primitive(effect + 8, SP_FLAT_FILE, "file", "PLAT.VXD");
    recipe.count = media.count = fake.manifest.rule_count = 9;
    recipe.handoff_cursors = longer_cursors;
    CHECK(start() == S_RESULT_REFUSED && !fake.changes && !fake.s1.writes);

    mixed_fixture(0);
    effect[4].required_clear = 1;
    CHECK(fixture_plan_status() == SP_SCHEMA);
    CHECK(start() == S_RESULT_REFUSED && !fake.changes && !fake.s1.writes);

    mixed_fixture(0);
    memmove(effect + 4, effect + 5, 3u * sizeof(*effect));
    recipe.count = media.count = fake.manifest.rule_count = 7;
    recipe.handoff_cursors = shorter_cursors;
    CHECK(fixture_plan_status() == SP_SCHEMA);
    CHECK(start() == S_RESULT_REFUSED && !fake.changes && !fake.s1.writes);

    mixed_fixture(0);
    memmove(effect + 5, effect + 4, 4u * sizeof(*effect));
    recipe.count = media.count = fake.manifest.rule_count = 9;
    recipe.handoff_cursors = longer_cursors;
    CHECK(fixture_plan_status() == SP_SCHEMA);
    CHECK(start() == S_RESULT_REFUSED && !fake.changes && !fake.s1.writes);
    S2_COMPLETE("mixed_plan_shape");
}

static void online_startup_attrs(void)
{
    mixed_fixture(1);
    fake.target.family = S2_9X;
    effect[0] = effect[1];
    recipe.count = media.count = fake.manifest.rule_count = 1;
    recipe.handoffs = recipe.apply_command_count = 0;
    CHECK(fixture_plan_status() == SP_SCHEMA);
    CHECK(start() == S_RESULT_REFUSED && !fake.changes && !fake.s1.writes &&
          fake.durable.file[5].present && fake.durable.file[5].attributes == 7);
    S2_COMPLETE("online_startup_attrs");
}

static void mixed_recover_commands(void)
{
    unsigned char *record;
    unsigned i;

    mixed_fixture(0);
    recipe.recover_command = win_recover;
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);

    mixed_fixture(0);
    CHECK(start() == 4 && cp.phase == SJ_APPLY && !cp.cursor);
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_OK);
    record = fake.durable.recipe[0].bytes;
    for (i = 0; i + sizeof(recover) - 1u <= cp.recipe_length; ++i)
        if (!memcmp(record + i, recover, sizeof(recover) - 1u))
            break;
    CHECK(i + sizeof(recover) - 1u <= cp.recipe_length);
    if (i + sizeof(recover) - 1u > cp.recipe_length)
        return;
    /* Keep the record length and update its checksum to exercise admission. */
    memset(record + i, ' ', sizeof(recover) - 1u);
    memcpy(record + i, win_recover, sizeof(win_recover) - 1u);
    cp.recipe_crc = sj_crc32(0, record, cp.recipe_length);
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_FOREIGN);
    S2_COMPLETE("mixed_recover_commands");
}

static void online_startup_hold(void)
{
    mixed_fixture(0);
    fake.target.family = S2_9X;
    effect[0] = effect[2];
    recipe.count = media.count = fake.manifest.rule_count = 1;
    recipe.handoffs = recipe.apply_command_count = 0;
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes &&
          fake.durable.file[7].present && !fake.durable.alias[7].present);
    S2_COMPLETE("online_startup_hold");
}

static int neutral_hive(void *opaque, const S2Target *target, const SState *state,
                        S2HivePolicy *out)
{
    (void)opaque;
    (void)target;
    (void)state;
    memset(out, 0, sizeof(*out));
    return 1;
}

static int hive_snapshot(void *opaque, const S2Target *target, S2Inventory *inv)
{
    inv->hive_policy = neutral_hive;
    return load_snapshot(opaque, target, inv);
}

static const char intermediate_options[] = "/D";
static const char *staged_options = intermediate_options;
static unsigned staged_length;

static int staged_hive(void *opaque, const S2Target *target, const SState *state,
                       S2HivePolicy *out)
{
    neutral_hive(opaque, target, state, out);
    if (s2_equal(state->data.value.data, s2_text("replacement"))) {
        out->options.presence = SP_PRESENT;
        out->options.data.value.type = SP_STRING;
        out->options.data.value.data.bytes = staged_options;
        out->options.data.value.data.length = staged_length;
    }
    return 1;
}

static int staged_hive_snapshot(void *opaque, const S2Target *target, S2Inventory *inv)
{
    int status = load_snapshot(opaque, target, inv);

    inv->hive_policy = staged_hive;
    if (status == SIO_OK && !inv->options) {
        /* The swapped hive carries the Options value itself. */
        inv->options = &load_sources;
        inv->win_policy = &load_policy;
        inv->option_workspace = &load_edits;
    }
    return status;
}

/* A native-bind Options child rewrites a value inside the SYSTEM.DAT the
 * plan also swaps, so the swap's sealed endpoint would no longer read back.
 * The swapped hive must carry the derived Options value instead. */
static void staged_hive_bind_case(void)
{
    static const unsigned handoffs[] = { 0, 10 };

    staged_options = intermediate_options;
    staged_length = sizeof(intermediate_options);
    mixed_fixture(0);
    io.snapshot = staged_hive_snapshot;
    memmove(effect + 7, effect + 5, 3u * sizeof(*effect));
    primitive(effect + 5, SP_9X_HIVE, "hive", "SYSTEM.DAT");
    effect[5].forward.object.scope = SP_SHARED;
    effect[5].forward.before = effect[5].forward.after;
    effect[5].forward.after.data.value.data = s2_text("replacement");
    effect[5].inverse.object = effect[5].forward.object;
    effect[5].inverse.before = effect[5].forward.after;
    effect[5].inverse.after = effect[5].forward.before;
    effect[5].owner_before = effect[5].owner_after;
    fake.working.file[4] = fake.durable.file[4] = fake.durable.file[10];

    primitive(effect + 6, SP_9X_BIND, "native-bind", "PLATDEV.INF");
    effect[6].queue = effect[6].intended_boot = effect[6].effective_readback = s2_text("NATIVE");
    native_child.before = native_child.after;
    native_child.before.data.value.data.bytes = intermediate_options;
    native_child.before.data.value.data.length = sizeof(intermediate_options);
    native_inverse.after = native_child.before;
    effect[6].children = &native_child;
    effect[6].inverse_children = &native_inverse;
    effect[6].child_count = effect[6].inverse_child_count = 1;

    recipe.count = media.count = fake.manifest.rule_count = 10;
    recipe.handoff_cursors = handoffs;
    CHECK(fixture_plan_status() == SP_SCHEMA);
    CHECK(start() == S_RESULT_REFUSED && !fake.changes && !fake.s1.writes);

    staged_options = native_options;
    staged_length = sizeof(native_options);
    effect[6].children = effect[6].inverse_children = NULL;
    effect[6].child_count = effect[6].inverse_child_count = 0;
    CHECK(fixture_plan_status() == SP_OK);
    CHECK(start() == S_RESULT_REFUSED && !fake.s1.writes);
    S2_COMPLETE("staged_hive_bind_case");
}

static void online_hive_case(void)
{
    fixture();
    fake.target.mode = S_MODE_DOS;
    io.snapshot = hive_snapshot;
    recipe.count = media.count = fake.manifest.rule_count = 1;
    recipe.cleanup_count = media.cleanup_count = 0;
    recipe.handoffs = recipe.apply_command_count = 0;
    recipe.recover_command = win_recover;
    effect[0].forward.object.object = s2_text("SYSTEM.DAT");
    effect[0].inverse.object = effect[0].forward.object;
    fake.working.file[4] = fake.durable.file[4] = fake.durable.file[10];
    CHECK(fixture_plan_status() == SP_OK);
    CHECK(start() == S_RESULT_REFUSED && !fake.changes && !fake.s1.writes &&
          fake.durable.file[4].present);
    S2_COMPLETE("online_hive_case");
}

static void trial_recover_entry(void)
{
    SStep step;
    SObservation seen;
    unsigned writes;

    mixed_fixture(0);
    mixed_handoff();
    CHECK(run_leg(RESUME_EDGE) == 4 && cp.phase == SJ_TRIAL && fake.changes == 7);
    fake.restored = SJ_PROVED;
    writes = fake.s1.writes;
    CHECK(dispatch_raw(win_recover, S_ENTRY_9X_WIN, 0) == 1 &&
          cp.phase == SJ_TRIAL && fake.changes == 7 && fake.s1.writes == writes);

    /* Exercise the first inverse under both entries past command matching. */
    if (io.lock(io.ctx, &ctx.target) != SIO_OK) {
        CHECK(0);
        return;
    }
    ctx.locked = 1;
    step.recipe = &ctx.bound_recipe;
    step.index = cp.cursor - 1u;
    step.direction = SJ_INVERSE;
    ctx.entry = S_ENTRY_DOS_INST;
    CHECK(ctx.journal.inspect(&ctx, &step, &seen) == SIO_OK && seen.state == SJ_AFTER);
    ctx.entry = S_ENTRY_9X_WIN;
    CHECK(ctx.journal.inspect(&ctx, &step, &seen) == SIO_FOREIGN);
    ctx.locked = 0;
    io.unlock(io.ctx);
    S2_COMPLETE("trial_recover_entry");
}

static void mixed_attribute_masks(void)
{
    mixed_fixture(1);
    attr_effect(effect + 3, "IO.S2H", 4, 0x24, "HOLD");
    attr_effect(effect + 9, "IO.S2H", 0x24, 4, "HOLD");
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);

    mixed_fixture(1);
    attr_effect(effect + 3, "IO.S2H", 4, 0x24, "HOLD");
    attr_effect(effect + 9, "IO.S2H", 0x24, 4, "HOLD");
    effect[10].required_clear = 0x20;
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);

    mixed_fixture(1);
    attr_effect(effect + 1, "IO.SYS", 0x27, 4, "OWN");
    attr_effect(effect + 3, "IO.S2H", 4, 0x27, "HOLD");
    attr_effect(effect + 9, "IO.S2H", 0x27, 4, "HOLD");
    attr_effect(effect + 11, "IO.SYS", 4, 0x27, "OWN");
    fake.working.file[5].attributes = fake.durable.file[5].attributes = 0x27;
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);

    mixed_fixture(1);
    attr_effect(effect + 9, "IO.S2H", 0x27, 4, "HOLD");
    attr_effect(effect + 11, "IO.SYS", 4, 0x27, "OWN");
    effect[10].required_clear = 0x23;
    CHECK(start() == S_RESULT_REFUSED && !fake.changes && !fake.s1.writes);

    mixed_fixture(1);
    effect[2].required_clear = effect[10].required_clear = 0x23;
    CHECK(start() == S_RESULT_REFUSED && !fake.changes && !fake.s1.writes);

    mixed_fixture(2);
    mixed_handoff();
    CHECK(run_leg(RESUME_EDGE) == 4 && cp.phase == SJ_TRIAL &&
          fake.changes == 11 && fake.durable.file[5].attributes == 0x80010007UL);
    fake.restored = SJ_PROVED;
    CHECK(run_leg(RECOVERY_EDGE) == 0 && cp.phase == SJ_SETTLED &&
          !cp.cursor && fake.changes == 22 &&
          fake.durable.file[5].attributes == 0x80010007UL &&
          fake.durable.file[5].present && !fake.durable.alias[5].present);
    S2_COMPLETE("mixed_attribute_masks");
}

static void mixed_cases(void)
{
    static const unsigned late_cursors[] = { 1, 8 };
    static const char *const win_resumes[] = { "C:\\PLAT\\SETUP.EXE /RESUME" };
    static const unsigned missing_cursors[] = { 0, 6 };
    SEffect saved;
    unsigned i;

    mixed_fixture(0);
    saved = effect[4];
    effect[4] = effect[2];
    effect[2] = saved;
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);

    mixed_fixture(0);
    saved = effect[0];
    effect[0] = effect[1];
    effect[1] = saved;
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);

    mixed_fixture(0);
    recipe.handoff_cursors = late_cursors;
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);

    mixed_fixture(0);
    recipe.apply_commands = win_resumes;
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);

    mixed_fixture(0);
    saved = effect[5];
    effect[5] = effect[7];
    effect[7] = saved;
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);

    mixed_fixture(1);
    attr_effect(effect + 3, "WIN.S2H", 4, 7, "HOLD");
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);

    mixed_fixture(1);
    attr_effect(effect + 3, "IO.S2H", 0, 7, "HOLD");
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);

    mixed_fixture(0);
    CHECK(start() == 4 && cp.cursor == 0 && (cp.flags & SJ_HANDOFF));
    fake.restored = SJ_PROVED;
    CHECK(run_leg(RECOVERY_EDGE) == 0 && cp.phase == SJ_SETTLED &&
          !cp.cursor && !fake.changes);

    mixed_fixture(1);
    mixed_handoff();
    golden_bytes("golden mixed bytes");
    CHECK(run_leg(RESUME_EDGE) == 4 && cp.phase == SJ_TRIAL &&
          fake.changes == 11 && fake.durable.file[5].attributes == 7);
    fake.restored = SJ_PROVED;
    CHECK(run_leg(RECOVERY_EDGE) == 0 && cp.phase == SJ_SETTLED &&
          !cp.cursor && fake.changes == 22 && fake.durable.file[5].attributes == 7 &&
          fake.durable.file[5].present && !fake.durable.alias[5].present &&
          !fake.durable.file[0].present);

    for (i = 0; i < 3u; ++i) {
        mixed_fixture(0);
        memmove(effect + 7u - i, effect + 8u - i, i * sizeof(*effect));
        memmove(effect + i + 1u, effect + i + 2u, (5u - i) * sizeof(*effect));
        recipe.count = media.count = fake.manifest.rule_count = 6;
        recipe.handoff_cursors = missing_cursors;
        CHECK(start() == 1 && !fake.changes && !fake.s1.writes);

        fixture();
        CHECK(start() == 4);
        fake.durable.file[hold_slots[i]].present = 0;
        CHECK(s2_fake_boot(&fake) == SIO_FOREIGN &&
              !fake.durable.booted && !fake.durable.redetected);

        mixed_fixture(0);
        mixed_handoff();
        tamper_held(hold_slots[i], 0);
        CHECK(run_leg(RESUME_EDGE) == 4 && cp.phase == SJ_APPLY &&
              cp.cursor == 4 && fake.changes == 3 && !tamper_slot &&
              !fake.durable.file[0].present);
        fake.durable.alias[hold_slots[i]].bytes[0] ^= 1;
        s2_fake_crash(&fake);
        prepare();
        fake.restored = SJ_PROVED;
        CHECK(run_leg(RECOVERY_EDGE) == 0 && cp.phase == SJ_SETTLED &&
              !cp.cursor && fake.changes == 6 && !fake.durable.file[0].present &&
              fake.durable.file[5].present && fake.durable.file[7].present &&
              fake.durable.file[9].present && !fake.durable.alias[5].present &&
              !fake.durable.alias[7].present && !fake.durable.alias[9].present);
    }

    mixed_fixture(0);
    mixed_handoff();
    CHECK(run_leg(RESUME_EDGE) == 4 && cp.phase == SJ_TRIAL &&
          fake.durable.file[5].present && fake.durable.file[7].present &&
          fake.durable.file[9].present && !fake.durable.alias[5].present &&
          !fake.durable.alias[7].present && !fake.durable.alias[9].present);
    CHECK(run_leg(VERIFY_EDGE) == 0 && cp.phase == SJ_SETTLED);

    mixed_fixture(0);
    mixed_handoff();
    CHECK(run_leg(RESUME_EDGE) == 4 && cp.phase == SJ_TRIAL && fake.changes == 7);
    fake.restored = SJ_PROVED;
    tamper_held(5, 1);
    CHECK(run_leg(RECOVERY_EDGE) == 4 && cp.phase == SJ_REVERSE &&
          cp.cursor == 5 && fake.changes == 10 && !tamper_slot &&
          fake.durable.file[0].present && fake.durable.alias[5].present &&
          fake.durable.alias[7].present && fake.durable.alias[9].present);
    fake.durable.alias[5].bytes[0] ^= 1;
    s2_fake_crash(&fake);
    prepare();
    CHECK(run_leg(RECOVERY_EDGE) == 0 && cp.phase == SJ_SETTLED &&
          !cp.cursor && fake.changes == 14 && !fake.durable.file[0].present &&
          fake.durable.file[5].present && fake.durable.file[7].present &&
          fake.durable.file[9].present && !fake.durable.alias[5].present &&
          !fake.durable.alias[7].present && !fake.durable.alias[9].present);
    S2_COMPLETE("mixed_cases");
}

static void plan_cases(void)
{
    static SEffect proposed[4];
    static SSpan dependency;
    S2Inventory inv;
    SPlan plan;
    SCommand command;

    fixture();
    memcpy(proposed, effect, sizeof(proposed));
    media.effects = proposed;
    dependency = s2_text("REQUIRED");
    effect[2].dependencies = &dependency;
    effect[2].dependency_count = 1;
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);
    fixture();
    memcpy(proposed, effect, sizeof(proposed));
    media.effects = proposed;
    effect[2].reference_scope = s2_text("CONTROLLER");
    CHECK(start() == 1 && !fake.changes && !fake.s1.writes);

    fixture();
    memset(&command, 0, sizeof(command));
    fake.manifest.i2c_binding = SP_I2C_NATIVE;
    fake.manifest.flat_provider.kind = SP_PROVIDER_VXD;
    fake.manifest.flat_provider.manifest = fake.manifest.identity;
    fake.manifest.flat_provider.image_hash = s2_text("IMAGE");
    fake.manifest.flat_provider.owner = s2_text("OWN");
    fake.manifest.flat_provider.version_present = SP_PRESENT;
    fake.manifest.flat_provider.version_ms = 2;
    fake.manifest.flat_provider.capabilities_present = SP_PRESENT;
    fake.manifest.flat_provider.capabilities = 0x80000002UL;
    CHECK(s2_inventory(&io, &fake.target, &inv) == SIO_OK);
    inv.observed.flat_provider = fake.manifest.flat_provider;
    CHECK(s2_plan(&command, &inv, &media, &recipe, &plan) == SP_OK);
    inv.observed.flat_provider.image_hash = s2_text("OTHER");
    CHECK(s2_plan(&command, &inv, &media, &recipe, &plan) == SP_PREREQUISITE);
    S2_COMPLETE("plan_cases");
}

static void recovery_cases(void)
{
    unsigned partial, changes;

    for (partial = 0; partial <= 1; ++partial) {
        fixture();
        fake.restored = SJ_PROVED;
        CHECK(start() == 4 && s2_fake_boot(&fake) == SIO_OK);
        if (partial) {
            memset(&fake.durable.file[2], 0, sizeof(fake.durable.file[2]));
            s2_fake_crash(&fake);
            prepare();
        } else {
            fake.live = SJ_OWED;
            CHECK(run_leg(RESUME_EDGE) == 4 && cp.phase == SJ_TRIAL);
        }
        fake.shared_child = 1;
        changes = fake.changes;
        CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == 4);
        CHECK(fake.changes == changes && fake.durable.registry[0].present &&
              !memcmp(fake.durable.registry[0].bytes, native_options, sizeof(native_options)) &&
              !memcmp(fake.durable.registry[0].owner, "OWN", 3));
        fake.shared_child = 0;
        fake.working.registry[0].owner[0] = 'X';
        CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == 4 &&
              fake.changes == changes && fake.durable.registry[0].present);
        fake.working.registry[0].owner[0] = 'O';
        CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == 0 &&
              !fake.durable.registry[0].present && fake.durable.file[10].present);
    }

    fixture();
    CHECK(start() == 4);
    CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == 4 &&
          cp.phase == SJ_REVERSE && cp.cursor == 0 && fake.durable.file[10].present);
    fake.restored = SJ_PROVED;
    CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == 0 &&
          cp.phase == SJ_SETTLED);
    S2_COMPLETE("recovery_cases");
}

static void no_trial_fixture(void)
{
    fixture();
    recipe.handoffs = 1;
    recipe.trial_command = 0;
    CHECK(start() == 4 && s2_fake_boot(&fake) == SIO_OK);
    saved_target = fake.durable;
    saved_journal = fake.s1.durable;
    reopen_saved();
}

static void continuation_cases(void)
{
    unsigned i, edges, found = 0, writes;
    int status;

    no_trial_fixture();
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == 0);
    edges = fake.s1.edges;
    for (i = 1; i <= edges && found != 3u; ++i) {
        reopen_saved();
        fake.s1.cut = i;
        (void)dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0);
        s2_fake_crash(&fake);
        prepare();
        CHECK(dispatch_raw("C:\\PLAT\\SETUP.EXE /LIST", S_ENTRY_9X_WIN, 0) == 0);
        if (cp.phase != SJ_COMMITTED && cp.phase != SJ_CLEANUP)
            continue;
        status = cp.phase == SJ_COMMITTED ? 1 : 2;
        if (found & (unsigned)status)
            continue;
        found |= (unsigned)status;
        CHECK(dispatch.pending_action == S_RECOVER &&
              s2_equal(dispatch.next_command, s2_text(recover)));
        CHECK(dispatch_raw(verify, S_ENTRY_9X_WIN, 0) == 4);
        CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == 0 &&
              cp.phase == SJ_SETTLED && cp.cursor == cp.count &&
              fake.durable.file[0].present && !fake.durable.file[8].present);
    }
    CHECK(found == 3u);

    fixture();
    fake.target.family = S2_9X;
    media.effects = effect + 2;
    media.count = recipe.count = 1;
    recipe.handoffs = recipe.apply_command_count = 0;
    recipe.publication = SJ_MENU;
    recipe.menu_command = resumes[0];
    CHECK(start() == 4 && cp.phase == SJ_SETTLED &&
          workspace.command && !strcmp(workspace.command, resumes[0]));
    memset(&recipe, 0, sizeof(recipe));
    recipe.generation = 2;
    recipe.parent_generation = recipe.pre_run_generation = cp.generation;
    recipe.parent_length = cp.recipe_length;
    recipe.parent_crc = cp.recipe_crc;
    recipe.operation = cp.operation;
    recipe.follow_on = SJ_MENU;
    recipe.recover_command = recover;
    recipe.count = media.count = 1;
    media.cleanup_count = 0;
    primitive(effect + 4, SP_FLAT_FILE, "file", "SETUP.EXE");
    media.effects = effect + 4;
    fake.follow_checks = 0;
    writes = fake.s1.writes;
    CHECK(start() == 4 && fake.s1.writes == writes && !fake.follow_checks);
    (void)dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 1);
    CHECK(fake.follow_checks == 1);
    S2_COMPLETE("continuation_cases");
}

static int fixture_loader_image(void *opaque, const SPlan *plan, SSpan path,
                                int after, SSpan *image)
{
    (void)opaque;
    (void)plan;
    (void)after;
    if (s2_equal(path, s2_text("C:\\PLATDRV.SYS")))
        *image = s2_text(loader_image_changed ? "REPLACED" : "CURRENT");
    else if (s2_equal(path, s2_text("C:\\NEW\\PLATDRV.SYS")) ||
             s2_equal(path, s2_text("C:\\PLAT0001\\PLATDRV.SYS")))
        *image = s2_text("STAGED");
    else
        return 0;
    return 1;
}

static void startup_effect(SEffect *e, const char *before, const char *after)
{
    primitive(e, SP_DOS_STARTUP, "dos-startup", "CONFIG.SYS");
    if (before) {
        e->forward.before = e->forward.after;
        e->forward.before.data.value.data = s2_text(before);
        e->owner_before = e->owner_after;
    }
    e->forward.after.data.value.data = s2_text(after);
    e->inverse.before = e->forward.after;
    e->inverse.after = e->forward.before;
}

static void loader_fixture(SEffect *e)
{
    memset(&loader_check, 0, sizeof(loader_check));
    memset(&loader_policy, 0, sizeof(loader_policy));
    loader_snapshot = 1;
    loader_policy.i2c = 1;
    loader_policy.device_writable = 1;
    loader_policy.relocation = S2_MOVE_NORMAL;
    loader_policy.installation = 0x89abcdefUL;
    loader_policy.generation = 1;
    loader_policy.tokens_complete = 1;
    loader_check.policy = &loader_policy;
    loader_check.edit = &loader_edit;
    loader_check.image = fixture_loader_image;
    loader_check.current = &e->forward.before;
    loader_check.after.count = 1;
    loader_check.after.line[0].choice = s2_text("MAIN");
    loader_check.after.line[0].path = s2_text("C:\\PLATDRV.SYS");
    loader_check.after.line[0].image = s2_text("CURRENT");
    loader_check.after.line[0].tail = s2_text(" /S2GEN:89ABCDEF00000001");
}

int s2_boot_fixture_live(void *, const SPlan *, SJGate, const SCheckpoint *,
                         unsigned, const S2Evidence **);

static SSpan fixture_file_bytes(const S2FakeObject *file)
{
    SSpan contents;

    contents.bytes = (const char *)file->bytes;
    contents.length = file->present ? file->length : 0;

    return contents;
}

static void fixture_file_state(SState *state, const S2FakeObject *file)
{
    state->presence = file->present ? SP_PRESENT : SP_ABSENT;
    state->data.value.data = fixture_file_bytes(file);
    state->data.value.dword = file->attributes;
}

static int boot_paths(void *opaque, S2BootCut cut, SJDirection dir, unsigned i,
                      S2BootPath *p)
{
    static SEffect observed_moves[4];
    S2BootFiles disk = dos_files;
    const S2FakeObject *autoexec = fake.durable.file + 11u;
    const S2FakeObject *startup = autoexec +
        (s2_equal(disk.startup, s2_text("FDAUTO.BAT")) ? 1u : 0u);
    const S2FakeObject *config = fake.durable.file + (disk.fdconfig_present ? 3u : 0u);
    const S2FakeObject *fallback = fake.durable.file;
    unsigned step, slot;

    (void)opaque;
    (void)dir;
    disk.effects = observed_moves;
    fixture_file_state(&disk.default_startup, autoexec);
    disk.fixed_startup = fixture_file_bytes(startup);
    disk.startup_attributes = startup->attributes;
    disk.fixed_config = fixture_file_bytes(config);
    disk.config_attributes = config->attributes;
    disk.fallback_config = fixture_file_bytes(fallback);
    disk.fallback_attributes = fallback->attributes;
    for (step = 0; step < disk.count; ++step) {
        const SChange *move = &dos_files.effects[step].forward;
        SChange *observed = &observed_moves[step].forward;

        *observed = *move;
        for (slot = 0; slot < F2_BOOT_ALIASES; ++slot)
            if (s2_equal(move->object.field, fake.durable.boot_names[slot]))
                break;
        if (slot == F2_BOOT_ALIASES)
            return SIO_UNREADABLE;
        fixture_file_state(move->before.presence == SP_PRESENT ?
                           &observed->before : &observed->after, boot_saved + slot);
    }
    p->programs = &disk_program;
    p->program_count = dos_files.program_count;
    p->worker = dos_files.worker;
    p->recovery = dos_files.recovery;
    p->independent = 1;
    p->choice = (cut == S2_BOOT_AFTER && (i == 1u || dos_files.follow_on == SJ_MENU)) ||
                dos_files.follow_on == SJ_GUARD ? dos_paths.trial_choice : dos_paths.old_choice;
    p->keyboard = p->pointer = p->prompt = p->executables = 1;
    if (cut == S2_BOOT_STARTUP_GAP && fail_startup_gap)
        p->pointer = 0;
    p->bypass = i + 1u == dos_paths.choices[cut];
    s2_fixture_cut(&disk, cut, p);
    p->starts_win = p->startup_image.length &&
                    (p->startup_image.bytes[0] == 'W' ||
                     (p->startup_image.bytes[0] == 'I' && s2_equal(p->config, disk.config)));
    return SIO_OK;
}

static int boot_program(void *opaque, SSpan path, SSpan *hash, SU32 *size, SU32 *attrs)
{
    (void)opaque;
    if (!s2_equal(path, disk_program.executable))
        return SIO_MISSING;
    *hash = disk_program.hash;
    *size = disk_program.size;
    *attrs = disk_program.attributes;
    return SIO_OK;
}

static int boot_cut(void *opaque, const SPlan *p, const SEffect *e, SJDirection dir)
{
    const SState *after = dir == SJ_FORWARD ? &e->forward.after : &e->inverse.after;
    S2BootCut cut = after->presence == SP_ABSENT ? S2_BOOT_CONFIG_GAP :
                    (dir == SJ_FORWARD ? S2_BOOT_AFTER : S2_BOOT_BEFORE);

    (void)opaque;
    (void)p;
    if (s2_equal(e->forward.object.object, dos_files.startup))
        cut = after->presence == SP_ABSENT ? S2_BOOT_STARTUP_GAP :
              (dir == SJ_FORWARD ? S2_BOOT_GUARDED : S2_BOOT_BEFORE);
    return s2_boot_cut(&dos_files, &dos_paths, cut, dir) ? SIO_OK : SIO_FOREIGN;
}

static void observe_dos_boot(const SBootLine *device, SSpan choice)
{
    S2FakeDosBoot *boot = fake.dos_boot + fake.dos_boot_count;
    const S2FakeObject *config = fake.durable.file +
                                 (dos_files.fdconfig_present ? 3u : 0u);

    if (fake.dos_boot_count >= SP_BOOT_LINES)
        return;
    ++fake.dos_boot_count;
    memset(boot, 0, sizeof(*boot));
    boot->publication = cp.generation;
    boot->attempt = 19;
    boot->baseline = 8;
    boot->boot = 8u + fake.dos_boot_count;
    boot->choice = choice;
    boot->config = dos_files.config;
    boot->image = *config;
    if (device)
        boot->device = *device;
}

static void observe_dos_boots(void)
{
    const S2FakeObject *config = fake.durable.file + (dos_files.fdconfig_present ? 3u : 0u);
    const SBootLines *lines = &loader_check.after;
    unsigned i;

    fake.dos_boot_count = 0;
    if (!config->present || (loader_check.current &&
        loader_check.current->presence == SP_PRESENT &&
        config->length == loader_check.current->data.value.data.length &&
        !memcmp(config->bytes, loader_check.current->data.value.data.bytes, config->length)))
        lines = &loader_check.before;
    for (i = 0; i < lines->count; ++i)
        observe_dos_boot(lines->line + i, lines->line[i].choice);
    if (!lines->count || (!dos_files.follow_on && lines == &loader_check.after))
        observe_dos_boot(NULL, dos_paths.old_choice);
}

static SBootResident dos_resident;

static void dos_rename_fixture(int fd, int guard, int absent)
{
    static const char old[] = "REM original\r\n";
    static const char next[] = "[menu]\r\nMENUITEM=MAIN\r\nMENUITEM=TRIAL\r\n"
        "MENUDEFAULT=MAIN,10\r\n[MAIN]\r\n[TRIAL]\r\n"
        "DEVICEHIGH /L:1,500 /S =C:\\PLAT0001\\PLATDRV.SYS /S2GEN:89ABCDEF00000001\r\n";
    static const char freedos_next[] = "MENU 1 - MAIN\r\nMENU 2 - TRIAL\r\nMENUDEFAULT=1,10\r\n"
        "2?DEVICE=C:\\PLAT0001\\PLATDRV.SYS /S2GEN:89ABCDEF00000001\r\n";
    static const char stock_old[] = "SHELL=COMMAND.COM /P=C:\\FDAUTO.BAT\r\n";
    static const char stock_next[] = "SHELL=COMMAND.COM /P=C:\\FDAUTO.BAT\r\n"
        "MENU 1 - MAIN\r\nMENU 2 - TRIAL\r\nMENUDEFAULT=1,10\r\n"
        "2?DEVICE=C:\\PLAT0001\\PLATDRV.SYS /S2GEN:89ABCDEF00000001\r\n";
    static const unsigned boot_handoff[] = { 2 }, guard_handoff[] = { 4 }, absent_handoff[] = { 1 };
    static SState absent_config;
    unsigned i;

    fixture();
    fake.target.tree = fake.target.hives = s2_text("");
    fake.target.family = S2_DOS;
    fake.target.mode = S_MODE_NONE;
    memset(&dos_inventory, 0, sizeof(dos_inventory));
    memset(&dos_files, 0, sizeof(dos_files));
    memset(&dos_paths, 0, sizeof(dos_paths));
    dos_snapshot = &dos_inventory;
    fail_startup_gap = 0;
    dos_inventory.files = &dos_files;
    dos_inventory.proof = &dos_paths;
    dos_inventory.dos_major = 6;
    memset(&dos_resident, 0, sizeof(dos_resident));
    dos_resident.image = s2_text("STAGED");
    dos_resident.manifest = fake.manifest.identity;
    dos_resident.core = s2_text("core-hash");
    dos_resident.modules = s2_text("mod-hash");
    dos_resident.invariant = s2_text("LOADER");
    dos_resident.version = 0x122;
    dos_resident.size = 2048;
    dos_resident.optline = 16;
    dos_resident.flags = 1;
    dos_resident.caps = 0x8000003fUL;
    fake.manifest.flat_provider.kind = SP_PROVIDER_DOS;
    fake.manifest.flat_provider.image_hash = dos_resident.image;
    fake.manifest.flat_provider.core_hash = dos_resident.core;
    fake.manifest.flat_provider.capabilities = dos_resident.caps;
    dos_inventory.residents = &dos_resident;
    dos_inventory.resident_count = 1;
    dos_inventory.attempt = 19;
    dos_inventory.after_boot = 8;
    dos_inventory.includes_before = dos_inventory.includes_after = s2_text("common");
    dos_inventory.staged_core = s2_text("C:\\PLAT0001\\PLATCORE.BIN");
    dos_inventory.fat = dos_inventory.qualified_menu = 1;
    dos_inventory.immutable_stage = 1;
    dos_files.config = s2_text(fd ? "FDCONFIG.SYS" : "CONFIG.SYS");
    dos_files.volume = fake.target.volume;
    dos_files.drive = fake.target.drive;
    dos_files.worker = fake.target.worker[S_ENTRY_DOS_INST];
    dos_files.startup = s2_text(fd == 2 ? "FDAUTO.BAT" : "AUTOEXEC.BAT");
    dos_files.guard_config = s2_text(fd ? "C:\\FDCONFIG.SYS" : "C:\\CONFIG.SYS");
    dos_files.startup_present = dos_files.guard = guard;
    dos_files.freedos = !!fd;
    fake.boot_saved = boot_saved;
    memset(boot_saved, 0, sizeof(boot_saved));
    dos_files.fdconfig_present = fd && !absent;
    dos_files.config_present = !absent && fd != 2;
    dos_files.default_startup_known = fd == 2;
    if (absent)
        dos_files.config = s2_text("CONFIG.SYS");
    dos_files.effects = effect;
    dos_files.count = 2;
    dos_paths.path = boot_paths;
    dos_paths.old_choice = s2_text(fd ? "1" : "MAIN");
    dos_paths.trial_choice = s2_text(fd ? "2" : "TRIAL");
    dos_paths.bypass = 1;
    for (i = 0; i < 5u; ++i)
        dos_paths.choices[i] = 2;
    dos_paths.choices[S2_BOOT_AFTER] = 3;
    startup_effect(effect, fd == 2 ? stock_old : old,
                   fd == 2 ? stock_next : (fd ? freedos_next : next));
    effect[1] = effect[0];
    memset(&effect[0].forward.after, 0, sizeof(SState));
    memset(&effect[1].forward.before, 0, sizeof(SState));
    for (i = 0; i < 2u; ++i) {
        effect[i].forward.object.kind = SP_FAT_RENAME;
        effect[i].rule = s2_text("boot-rename");
        effect[i].forward.object.object = dos_files.config;
        effect[i].forward.object.field = s2_text(i ? "CONFIG.NE~" : "CONFIG.OL~");
        effect[i].inverse = effect[i].forward;
        effect[i].inverse.before = effect[i].forward.after;
        effect[i].inverse.after = effect[i].forward.before;
    }
    media.count = recipe.count = 2;
    media.cleanup_count = recipe.cleanup_count = 0;
    recipe.trial_command = "C:\\PLAT\\PLATINST.EXE /BOOT:C: /VERIFY";
    recipe.recover_command = "C:\\PLAT\\PLATINST.EXE /BOOT:C: /RECOVER";
    dos_files.recovery = s2_text(recipe.recover_command);
    recipe.menu_command = recipe.guard_command = "C:\\PLAT\\PLATINST.EXE /BOOT:C: /RESUME";
    recipe.publication = recipe.retained = SJ_MENU | (guard ? SJ_GUARD : 0u);
    recipe.handoffs = 1;
    recipe.handoff_cursors = boot_handoff;
    recipe.apply_command_count = 0;
    if (guard) {
        effect[2] = effect[0];
        effect[3] = effect[1];
        for (i = 0; i < 2u; ++i) {
            effect[i].forward.object.object = dos_files.startup;
            effect[i].forward.object.field = s2_text(fd == 2 ?
                (i ? "FDAUTO.NE~" : "FDAUTO.OL~") : (i ? "AUTOEXEC.NE~" : "AUTOEXEC.OL~"));
            if (i)
                effect[i].forward.after.data.value.data =
                    s2_text(fd ? "IF NOT EXIST C:\\FDCONFIG.SYS GOTO DONE\r\nWIN\r\n:DONE\r\n" :
                                 "IF NOT EXIST C:\\CONFIG.SYS GOTO DONE\r\nWIN\r\n:DONE\r\n");
            else
                effect[i].forward.before.data.value.data = s2_text("WIN\r\n");
            effect[i].inverse = effect[i].forward;
            effect[i].inverse.before = effect[i].forward.after;
            effect[i].inverse.after = effect[i].forward.before;
        }
        dos_files.count = media.count = recipe.count = 4;
        recipe.handoff_cursors = guard_handoff;
    }
    loader_fixture(effect + (guard ? 2u : 0u));
    loader_check.startup = dos_files.config;
    loader_check.after.line[0].choice = loader_check.after.line[0].block = dos_paths.trial_choice;
    loader_check.after.line[0].path = s2_text("C:\\PLAT0001\\PLATDRV.SYS");
    loader_check.after.line[0].image = s2_text("STAGED");
    if (absent) {
        effect[0] = effect[1];
        dos_files.count = media.count = recipe.count = 1;
        recipe.handoff_cursors = absent_handoff;
        loader_check.current = &absent_config;
    }
    if (fd == 1 && !absent) {
        fake.durable.file[0].present = 1;
        fake.durable.file[0].cluster = 100;
        fake.durable.file[0].type = SP_BINARY;
        fake.durable.file[0].length = 3;
        memcpy(fake.durable.file[0].bytes, "REM", 3);
        dos_files.fallback_config = s2_text("REM");
    }
    io.dos_live = s2_boot_fixture_live;
    io.boot_cut = boot_cut;
    io.boot_program = boot_program;
    s2_fake_boot_files(&fake, &dos_files);
}

static int recover_dos(void)
{
    int code;

    code = dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0);
    if (code == S_RESULT_PENDING && cp.phase == SJ_REVERSE && !cp.cursor) {
        observe_dos_boots();
        code = dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0);
    }
    return code;
}

static void refused_dos_boots(void)
{
    unsigned variant;

    for (variant = 0; variant < 6u; ++variant) {
        dos_rename_fixture(0, 0, 0);
        CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_PENDING &&
              cp.phase == SJ_TRIAL);
        observe_dos_boots();
        if (variant == 0)
            fake.stale_resident = 1;
        if (variant == 1)
            fake.dos_boot_count = 1;
        if (variant == 2)
            fake.dos_boot[1].boot = fake.dos_boot[0].boot;
        if (variant == 3) {
            fake.dos_boot[0].baseline = 7;
            fake.dos_boot[0].boot = 8;
        }
        if (variant == 4)
            fake.dos_boot[0].attempt = 18;
        if (variant == 5) {
            S2FakeObject *config = fake.durable.file;
            config->bytes[config->length++] = ' ';
            fake.working.file[0] = *config;
        }
        CHECK(dispatch_raw("/BOOT:C: /VERIFY", S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
              cp.phase == SJ_REVERSE);
    }
    S2_COMPLETE("refused_dos_boots");
}

static void crosslinked_staging(void)
{
    SJWord cluster;

    dos_rename_fixture(0, 1, 0);
    cluster = fake.durable.boot_alias[1].cluster;
    fake.durable.file[1].present = fake.working.file[1].present = 1;
    fake.durable.file[1].cluster = fake.working.file[1].cluster = cluster;
    CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_REFUSED);
    CHECK(fake.durable.boot_alias[1].present && fake.durable.file[1].present &&
          fake.durable.boot_alias[1].cluster == cluster && fake.durable.file[1].cluster == cluster);
    S2_COMPLETE("crosslinked_staging");
}

static void crosslinked_recovery(void)
{
    S2FakeObject *alias, *live;
    unsigned changes;

    dos_rename_fixture(0, 0, 0);
    CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_PENDING &&
          cp.phase == SJ_TRIAL);
    live = fake.durable.file;
    alias = fake.durable.boot_alias + 1;
    *alias = *live;
    alias->owner_length = effect[1].owner_before.length;
    memcpy(alias->owner, effect[1].owner_before.bytes, alias->owner_length);
    fake.working.boot_alias[1] = *alias;
    changes = fake.changes;
    CHECK(recover_dos() == S_RESULT_PENDING && workspace.evidence == S2_BOOT_CROSSLINKED);
    CHECK(fake.changes == changes && live->present && alias->present &&
          live->cluster == alias->cluster);
    S2_COMPLETE("crosslinked_recovery");
}

static void wrong_trial_choice(void)
{
    static const char wrong[] = "[menu]\r\nMENUITEM=MAIN\r\nMENUITEM=TRIAL\r\n"
        "MENUDEFAULT=MAIN,10\r\n[MAIN]\r\n"
        "DEVICE=C:\\PLAT0001\\PLATDRV.SYS /S2GEN:89ABCDEF00000001\r\n[TRIAL]\r\n";

    dos_rename_fixture(0, 0, 0);
    effect[1].forward.after.data.value.data = s2_text(wrong);
    effect[1].inverse.before = effect[1].forward.after;
    loader_check.after.line[0].choice = loader_check.after.line[0].block = dos_paths.old_choice;
    memcpy(fake.durable.boot_alias[1].bytes, wrong, sizeof(wrong) - 1u);
    fake.durable.boot_alias[1].length = sizeof(wrong) - 1u;
    fake.working.boot_alias[1] = fake.durable.boot_alias[1];
    boot_saved[1] = fake.durable.boot_alias[1];
    CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_REFUSED);
    S2_COMPLETE("wrong_trial_choice");
}

static void set_default_startup(const char *contents)
{
    S2FakeObject *autoexec = fake.durable.file + 11u;
    SSpan image = s2_text(contents);

    autoexec->present = 1;
    autoexec->type = SP_BINARY;
    autoexec->attributes = 0x21;
    autoexec->length = image.length;
    memcpy(autoexec->bytes, image.bytes, image.length);
    fake.working.file[11] = *autoexec;
    dos_files.default_startup.data.value.type = SP_BINARY;
    fixture_file_state(&dos_files.default_startup, autoexec);
}

static void stock_freedos_cases(void)
{
    static SPlan child;
    unsigned mode;

    for (mode = 0; mode < 3u; ++mode) {
        dos_rename_fixture(2, 1, 0);
        if (mode)
            set_default_startup(mode == 1 ? "REM" : "WIN");
        if (mode == 2) {
            CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_REFUSED);
            CHECK(!fake.changes);
        } else {
            CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_PENDING &&
                  cp.phase == SJ_TRIAL);
            CHECK(ctx.bound_plan.flat_boot.default_startup_known &&
                  s2_state_equal(&ctx.bound_plan.flat_boot.default_startup,
                                 &dos_files.default_startup));
        }
        if (mode == 1u) {
            child = ctx.bound_plan;
            child.flat_boot.before = child.flat_boot.after;
            child.flat_boot.config_before = child.flat_boot.config_after;
            child.flat_boot.includes_before = child.flat_boot.includes_after;
            CHECK(s2_boot_parent(&child, &ctx.bound_plan));
            child.flat_boot.default_startup.data.value.data = s2_text("REM changed");
            CHECK(!s2_boot_parent(&child, &ctx.bound_plan));
        }
    }
    S2_COMPLETE("stock_freedos_cases");
}

static int (*publish_boot_recipe)(void *, SJWord, const void *, unsigned);

static int change_default_after_publish(void *opaque, SJWord generation,
                                        const void *bytes, unsigned length)
{
    int status = publish_boot_recipe(opaque, generation, bytes, length);

    if (status == SIO_OK)
        set_default_startup("REM changed");
    return status;
}

static void changed_boot_inventory_case(void)
{
    dos_rename_fixture(2, 1, 0);
    set_default_startup("REM original");
    publish_boot_recipe = io.publish;
    io.publish = change_default_after_publish;

    (void)dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1);
    CHECK(s2_equal(dos_files.default_startup.data.value.data, s2_text("REM changed")));
    CHECK(!fake.changes && cp.cursor == 0u);
    S2_COMPLETE("changed_boot_inventory_case");
}

static void observe_mouse_program(void)
{
    dos_program.invocation = s2_text("MOUSE");
    dos_program.executable = s2_text("C:\\DOS\\MOUSE.COM");
    dos_program.hash = s2_text("observed-mouse-image");
    dos_program.size = 1234;
    dos_program.attributes = 0x20;
    disk_program = dos_program;
    dos_files.programs = &dos_program;
    dos_files.program_count = 1;
}

static int replaced_live_program(void *opaque, SSpan path, SSpan *hash,
                                 SU32 *size, SU32 *attrs)
{
    int status = boot_program(opaque, path, hash, size, attrs);

    if (status == SIO_OK)
        *hash = s2_text("replacement-at-same-path");
    return status;
}

static void first_plan_live_program_case(void)
{
    dos_rename_fixture(0, 1, 0);
    observe_mouse_program();
    io.boot_program = replaced_live_program;
    CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_REFUSED);
    CHECK(!fake.s1.writes && !fake.changes);
    S2_COMPLETE("first_plan_live_program_case");
}

static void rejected_resident_pairs(void)
{
    S2RecipeStore store = ctx.store;
    SRecipe sealed = ctx.bound_recipe;
    SBootResident *resident = ctx.bound_plan.flat_boot.resident;

    store.bytes = ctx.staged_bytes;
    CHECK(s2_seal(&ctx.bound_plan, &store, &sealed) == SIO_OK);
    /* Removing the resident pair predicate in s2plan.c makes these seals succeed. */
    resident->version = 0x0123;
    CHECK(s2_seal(&ctx.bound_plan, &store, &sealed) == SIO_FOREIGN);
    resident->version = 0x0124;
    resident->caps = 0x8000001fUL;
    CHECK(s2_seal(&ctx.bound_plan, &store, &sealed) == SIO_FOREIGN);
    resident->version = 0x0122;
    resident->caps = 0x8000003fUL;
}

static void dos_publication_cases(void)
{
    int fd, status, guard;
    unsigned slot, alias;

    for (fd = 0; fd < 2; ++fd)
      for (guard = 0; guard < 2; ++guard) {
        slot = fd ? 3u : 0u;
        alias = guard ? 2u : 0u;
        dos_rename_fixture(fd, guard, 0);
        if (!fd && guard)
            observe_mouse_program();
        status = dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1);
        CHECK(status == S_RESULT_PENDING && cp.phase == SJ_TRIAL);
        if (!fd && !guard && status == S_RESULT_PENDING && cp.phase == SJ_TRIAL)
            rejected_resident_pairs();
        if (!fd && guard) {
            CHECK(ctx.bound_plan.flat_boot.program_count == 1u &&
                  s2_same_boot_programs(ctx.bound_plan.flat_boot.programs, 1u, &dos_program, 1u));
            golden_bytes("golden publication bytes");
            disk_program.hash = s2_text("replacement-at-same-path");
            CHECK(dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0) == S_RESULT_REFUSED &&
                  cp.phase == SJ_TRIAL);
            disk_program = dos_program;
        }
        CHECK(fake.durable.file[slot].present && fake.durable.boot_alias[alias].present &&
              !fake.durable.boot_alias[alias + 1u].present);
        CHECK(dispatch_raw("/BOOT:C: /LIST", S_ENTRY_DOS_INST, 0) == S_RESULT_DONE &&
              cp.phase == SJ_TRIAL);
        s2_fake_crash(&fake);
        prepare();
        fake.media_lost = 1;
        observe_dos_boots();
        CHECK(dispatch_raw("/BOOT:C: /VERIFY", S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
              cp.phase == SJ_SETTLED && cp.cursor == cp.count && workspace.command);

        dos_rename_fixture(fd, guard, 0);
        CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_PENDING &&
              cp.phase == SJ_TRIAL);
        CHECK(dispatch_raw("/BOOT:C: /VERIFY", S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
              cp.phase == SJ_REVERSE);
        observe_dos_boots();
        CHECK(recover_dos() == S_RESULT_DONE &&
              cp.phase == SJ_SETTLED && !cp.cursor);
        CHECK(fake.durable.file[slot].present && !fake.durable.boot_alias[alias].present &&
              fake.durable.boot_alias[alias + 1u].present);
    }
    S2_COMPLETE("dos_publication_cases");
}

static int safe_durable_boot(int fd)
{
    const S2FakeObject *config = fake.durable.file + (fd ? 3u : 0u);
    const S2FakeObject *startup = fake.durable.file + 11u;
    int old_config = config->present && config->length == sizeof("REM original\r\n") - 1u &&
                     !memcmp(config->bytes, "REM original\r\n", config->length);
    int guarded = startup->present && startup->length >= 12u &&
                  !memcmp(startup->bytes, "IF NOT EXIST", 12u);
    int trial_config = config->present && config->length >= 6u &&
                       !memcmp(config->bytes, fd ? "MENU 1" : "[menu]", 6u);

    if (!fake.durable.worker || !dos_files.worker.length || !dos_files.recovery.length)
        return 0;
    if (fd && !config->present && dos_files.config_present) {
        const S2FakeObject *fallback = fake.durable.file;

        if (!fallback->present || fallback->attributes != dos_files.fallback_attributes ||
            fallback->length != dos_files.fallback_config.length ||
            memcmp(fallback->bytes, dos_files.fallback_config.bytes, fallback->length))
            return 0;
    }
    if (old_config)
        return (startup->present || !fail_startup_gap) &&
               (!startup->present || guarded ||
                (startup->length == 5u && !memcmp(startup->bytes, "WIN\r\n", 5u)));
    if (!dos_files.guard)
        return !startup->present && (!config->present || trial_config);
    return guarded && (!config->present || trial_config);
}

static void dos_publication_cuts(void)
{
    unsigned edges[4][2], move_index, direction, offset;
    int fd;

    unsigned variant, count;
    int guard, absent;

    for (fd = 0; fd < 2; ++fd)
      for (variant = 0; variant < 3u; ++variant) {
        guard = variant == 0u;
        absent = variant == 2u;
        dos_rename_fixture(fd, guard, absent);
        count = dos_files.count;
        if (guard) {
            fake.durable.file[11u].present = 0;
            fake.durable.worker = 1;
            CHECK(safe_durable_boot(fd));
            fail_startup_gap = 1;
            CHECK(!safe_durable_boot(fd));
            fail_startup_gap = 0;
            fake.durable.worker = 0;
            CHECK(!safe_durable_boot(fd));
            dos_rename_fixture(fd, guard, absent);
        }
        CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_PENDING &&
              cp.phase == SJ_TRIAL);
        observe_dos_boots();
        fake.edges = 0;
        CHECK(recover_dos() == S_RESULT_DONE);
        memcpy(edges, fake.boot_rename_edges, sizeof(edges));
        for (move_index = 0; move_index < count; ++move_index)
            for (direction = SJ_FORWARD; direction <= SJ_INVERSE; ++direction)
                for (offset = 0; offset <= 3u; ++offset) {
                    CHECK(edges[move_index][direction] > 0u);
                    dos_rename_fixture(fd, guard, absent);
                    if (direction == SJ_INVERSE) {
                        CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_PENDING);
                        observe_dos_boots();
                        fake.edges = 0;
                    }
                    fake.cut = edges[move_index][direction] + offset;
                    if (direction == SJ_INVERSE)
                        (void)dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0);
                    else
                        (void)dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1);
                    CHECK(fake.dead && safe_durable_boot(fd));
                    s2_fake_crash(&fake);
                    prepare();
                    fake.media_lost = 1;
                    observe_dos_boots();
                    (void)recover_dos();
                    CHECK(safe_durable_boot(fd) && cp.phase == SJ_SETTLED && !cp.cursor);
                }
    }
    S2_COMPLETE("dos_publication_cuts");
}

static void dos_initial_absence_cases(void)
{
    int fd;

    for (fd = 0; fd < 2; ++fd) {
        dos_rename_fixture(fd, 0, 1);
        CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_PENDING &&
              cp.phase == SJ_TRIAL && fake.durable.file[0].present);
        observe_dos_boots();
        CHECK(recover_dos() == S_RESULT_DONE &&
              cp.phase == SJ_SETTLED && !cp.cursor && !fake.durable.file[0].present &&
              fake.durable.boot_alias[0].present);
    }
    S2_COMPLETE("dos_initial_absence_cases");
}

/* Only these durable objects can change during the guard child. */
typedef struct {
    FakeDisk journal;
    S2FakeRecipe recipe;
    S2FakeObject startup, aliases[2];
} GuardCutDisk;

static GuardCutDisk child_cut_start, child_cut_trial;

static void save_guard_cut(GuardCutDisk *disk)
{
    disk->journal = fake.s1.durable;
    disk->recipe = fake.durable.recipe[2];
    disk->startup = fake.durable.file[11];
    disk->aliases[0] = fake.durable.boot_alias[6];
    disk->aliases[1] = fake.durable.boot_alias[7];
}

static void load_guard_cut(const GuardCutDisk *disk)
{
    fake.s1.durable = disk->journal;
    fake.durable.recipe[2] = disk->recipe;
    fake.durable.file[11] = disk->startup;
    fake.durable.boot_alias[6] = disk->aliases[0];
    fake.durable.boot_alias[7] = disk->aliases[1];
    s2_fake_crash(&fake);
    prepare();
}

static void guard_child_cuts(const SState *committed, const SState *guard)
{
    unsigned positions[2][2], i, j, dir;
    int code;

    save_guard_cut(&child_cut_trial);
    for (i = 0; i < 2u; ++i)
        positions[i][SJ_FORWARD] = fake.boot_rename_edges[6u + i][SJ_FORWARD];

    observe_dos_boots();
    fake.retain_boot = SJ_GUARD;
    fake.edges = 0;
    (void)dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0);
    for (i = 0; i < 2u; ++i)
        positions[i][SJ_INVERSE] = fake.boot_rename_edges[6u + i][SJ_INVERSE];

    for (dir = SJ_FORWARD; dir <= SJ_INVERSE; ++dir)
        for (i = 0; i < 2u; ++i)
            for (j = 0; j <= 3u; ++j) {
                CHECK(positions[i][dir] > 0u);
                load_guard_cut(dir == SJ_FORWARD ? &child_cut_start : &child_cut_trial);
                fake.edges = 0;
                fake.cut = positions[i][dir] + j;
                fake.dos_boot_count = 0;
                if (dir == SJ_INVERSE)
                    observe_dos_boots();
                if (dir == SJ_FORWARD)
                    (void)dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1);
                else
                    (void)dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0);
                CHECK(fake.dead && fake.durable.worker && fake.durable.file[0].present &&
                      fake.durable.file[0].length == committed->data.value.data.length &&
                      !memcmp(fake.durable.file[0].bytes, committed->data.value.data.bytes,
                              fake.durable.file[0].length));
                s2_fake_crash(&fake);
                prepare();
                fake.media_lost = 1;
                fake.retain_boot = SJ_GUARD;
                observe_dos_boots();
                code = dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0);
                if (code == S_RESULT_PENDING && cp.phase == SJ_SETTLED)
                    code = dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 0);
                CHECK(code == S_RESULT_DONE && cp.phase == SJ_SETTLED && (cp.flags & SJ_GUARD));
                CHECK(fake.durable.file[11].present &&
                      fake.durable.file[11].length == guard->data.value.data.length &&
                      !memcmp(fake.durable.file[11].bytes, guard->data.value.data.bytes,
                              fake.durable.file[11].length));
            }
    for (dir = SJ_FORWARD; dir <= SJ_INVERSE; ++dir)
        for (i = 0; i < 2u; ++i)
            for (j = F_PREFIX; j <= F_MIXED; ++j) {
                const S2FakeObject *live = fake.durable.file + 11;
                const S2FakeObject *alias = fake.durable.boot_alias + 6u + i;
                int duplicate = (j == F_PREFIX) == (i == dir);
                SJWord cluster;

                load_guard_cut(dir == SJ_FORWARD ? &child_cut_start : &child_cut_trial);
                fake.edges = 0;
                fake.fault = (FakeFault)j;
                fake.fault_edge = positions[i][dir] + 2u;
                if (dir == SJ_FORWARD)
                    (void)dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1);
                else
                    (void)dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0);
                CHECK(fake.dead && !!live->present == duplicate && !!alias->present == duplicate);
                cluster = live->cluster;
                s2_fake_crash(&fake);
                prepare();
                fake.media_lost = 1;
                fake.retain_boot = SJ_GUARD;
                observe_dos_boots();
                code = recover_dos();
                if (duplicate) {
                    CHECK(code != S_RESULT_DONE && live->present && alias->present &&
                          live->cluster == cluster && alias->cluster == cluster);
                } else {
                    if (code == S_RESULT_PENDING && cp.phase == SJ_SETTLED)
                        code = dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 0);
                    CHECK(code == S_RESULT_DONE && cp.phase == SJ_SETTLED && (cp.flags & SJ_GUARD));
                }
            }
    load_guard_cut(&child_cut_trial);
}

static void menu_child_cuts(void)
{
    static S2FakeDisk disk;
    static FakeDisk journal;
    unsigned edges[2], i;
    int status;

    CHECK(cp.generation == 2 && cp.phase == SJ_TRIAL);
    disk = fake.durable;
    journal = fake.s1.durable;
    fake.edges = 0;
    CHECK(recover_dos() == S_RESULT_PENDING && cp.phase == SJ_SETTLED);
    for (i = 0; i < 2u; ++i)
        edges[i] = fake.boot_rename_edges[4u + i][SJ_INVERSE];
    for (i = 0; i < 2u; ++i) {
        fake.durable = disk;
        fake.s1.durable = journal;
        s2_fake_crash(&fake);
        prepare();
        fake.fault = i ? F_MIXED : F_PREFIX;
        fake.fault_edge = edges[i] + 2u;
        (void)dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0);
        CHECK(fake.dead && !fake.durable.file[0].present && fake.durable.file[11].present);
        s2_fake_crash(&fake);
        prepare();
        status = recover_dos();
        CHECK(status == S_RESULT_PENDING && cp.phase == SJ_SETTLED &&
              fake.durable.file[0].present && fake.durable.file[11].present);
    }
    fake.durable = disk;
    fake.s1.durable = journal;
    s2_fake_crash(&fake);
    prepare();
    CHECK(dispatch_raw("/BOOT:C: /LIST", S_ENTRY_DOS_INST, 0) == S_RESULT_DONE &&
          cp.generation == 2 && cp.phase == SJ_TRIAL);
}

static void dos_follow_on_cases(void)
{
    static const char committed[] =
        "DEVICE=C:\\PLAT0001\\PLATDRV.SYS /S2GEN:89ABCDEF00000001\r\n";
    static const char resume_dos[] = "C:\\PLAT\\PLATINST.EXE /BOOT:C: /RESUME";
    SState guard, original, before;
    SBootLine retained;
    SJWord root_length, root_crc;
    unsigned retire;

    for (retire = 0; retire < 4u; ++retire) {
        dos_rename_fixture(0, 1, 0);
        if (!retire)
            observe_mouse_program();
        recipe.publication = recipe.retained = SJ_MENU | SJ_GUARD;
        recipe.menu_command = recipe.guard_command = resume_dos;
        CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_PENDING &&
              cp.phase == SJ_TRIAL);
        observe_dos_boots();
        CHECK(dispatch_raw("/BOOT:C: /VERIFY", S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
              cp.phase == SJ_SETTLED && cp.cursor == cp.count);
        root_length = cp.recipe_length;
        root_crc = cp.recipe_crc;
        before = effect[3].forward.after;
        original = effect[0].forward.before;
        guard = effect[1].forward.after;
        retained = loader_check.after.line[0];

        effect[0] = effect[2];
        effect[1] = effect[3];
        effect[0].forward.before = before;
        effect[1].forward.after.data.value.data = s2_text(committed);
        effect[0].forward.object.field = s2_text("MENU.OL~");
        effect[1].forward.object.field = s2_text("MENU.NE~");
        effect[0].inverse.object = effect[0].forward.object;
        effect[1].inverse.object = effect[1].forward.object;
        effect[0].inverse.after = effect[0].forward.before;
        effect[1].inverse.before = effect[1].forward.after;
        dos_files.fixed_startup = guard.data.value.data;
        dos_files.original_startup = original;
        dos_files.original_name = s2_text("AUTOEXEC.OL~");
        dos_files.guarded_startup = guard;
        dos_files.follow_on = SJ_MENU;
        dos_files.committed = 1;
        dos_files.count = media.count = recipe.count = 2;
        dos_paths.choices[S2_BOOT_AFTER] = 2;
        recipe.generation = 2;
        recipe.pre_run_generation = recipe.parent_generation = 1;
        recipe.parent_length = root_length;
        recipe.parent_crc = root_crc;
        recipe.follow_on = SJ_MENU;
        recipe.publication = SJ_GUARD;
        {
            static const unsigned handoff[] = { 2 };
            recipe.handoff_cursors = handoff;
        }
        loader_check.before = loader_check.after;
        loader_check.current = &effect[0].forward.before;
        loader_check.after.line[0].block = s2_text("");
        loader_check.after.line[0].choice = fake.target.profile;
        loader_policy.installation = loader_policy.generation = 0;
        loader_policy.previous_tag = retained.tail;
        fake.dos_boot_count = 0;
        s2_fake_boot_files(&fake, &dos_files);
        CHECK(dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1) == S_RESULT_PENDING &&
              cp.generation == 2 && cp.phase == SJ_TRIAL);
        if (!retire)
            menu_child_cuts();
        observe_dos_boots();
        CHECK(dispatch_raw("/BOOT:C: /VERIFY", S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
              cp.generation == 2 && cp.phase == SJ_SETTLED && fake.durable.boot_alias[0].present);

        effect[0].forward.object.object = effect[1].forward.object.object = dos_files.startup;
        effect[0].forward.object.field = s2_text("GUARD.OL~");
        effect[1].forward.object.field = s2_text("GUARD.NE~");
        effect[0].forward.before = guard;
        effect[1].forward.after = original;
        effect[0].inverse.object = effect[0].forward.object;
        effect[1].inverse.object = effect[1].forward.object;
        effect[0].inverse.after = guard;
        effect[1].inverse.before = original;
        dos_files.follow_on = SJ_GUARD;
        dos_files.committed_only = 1;
        loader_check.before = loader_check.after;
        /* CONFIG is unchanged while the batch file moves. */
        before = effect[1].forward.after;
        before.data.value.data = s2_text(committed);
        loader_check.current = &before;
        dos_files.fixed_config = before.data.value.data;
        recipe.generation = 3;
        recipe.pre_run_generation = 2;
        recipe.follow_on = SJ_GUARD;
        recipe.publication = 0;
        fake.dos_boot_count = 0;
        s2_fake_boot_files(&fake, &dos_files);
        if (!retire) {
            disk_program.attributes ^= 1u;
            CHECK(dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1) == S_RESULT_REFUSED &&
                  cp.generation == 2 && cp.phase == SJ_SETTLED);
            disk_program = dos_program;
        }
        if (retire == 1u || retire == 2u) {
            static SPlan child;
            SU32 original_attrs = effect[1].forward.after.data.value.dword;
            S2FakeObject *config = fake.durable.file;
            SState exact = before;
            char different[sizeof(committed) + 8u];

            child = ctx.bound_plan;
            child.flat_boot.before = child.flat_boot.after;
            child.flat_boot.config_before = child.flat_boot.config_after;
            child.flat_boot.includes_before = child.flat_boot.includes_after;
            CHECK(s2_boot_parent(&child, &ctx.bound_plan));
            child.flat_boot.original_name = s2_text("OTHER.OL~");
            CHECK(!s2_boot_parent(&child, &ctx.bound_plan));
            fake.durable.boot_alias[0].present = fake.working.boot_alias[0].present = 0;
            CHECK(dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1) == S_RESULT_REFUSED &&
                  cp.generation == 2);
            fake.durable.boot_alias[0].present = fake.working.boot_alias[0].present = 1;
            strcpy(different, committed);
            strcat(different, "REM new");
            before.data.value.data = dos_files.fixed_config = s2_text(different);
            config->length = before.data.value.data.length;
            memcpy(config->bytes, different, config->length);
            fake.working.file[0] = *config;
            CHECK(dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1) == S_RESULT_REFUSED &&
                  cp.generation == 2);
            before = exact;
            dos_files.fixed_config = before.data.value.data;
            config->length = before.data.value.data.length;
            memcpy(config->bytes, committed, config->length);
            fake.working.file[0] = *config;

            effect[1].forward.after.data.value.dword ^= 1u;
            fake.working.boot_alias[7].attributes ^= 1u;
            fake.durable.boot_alias[7].attributes ^= 1u;
            effect[1].inverse.before = effect[1].forward.after;
            CHECK(dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1) == S_RESULT_REFUSED &&
                  cp.generation == 2);
            effect[1].forward.after.data.value.dword = original_attrs;
            fake.working.boot_alias[7].attributes ^= 1u;
            fake.durable.boot_alias[7].attributes ^= 1u;
            effect[1].inverse.before = effect[1].forward.after;
            fake.edges = 0;
            if (retire == 1u)
                save_guard_cut(&child_cut_start);
            CHECK(dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1) == S_RESULT_PENDING &&
                  cp.generation == 3 && cp.phase == SJ_TRIAL);
            if (retire == 1u)
                guard_child_cuts(&before, &guard);
            observe_dos_boots();
            if (retire == 1u) {
                CHECK(dispatch_raw("/BOOT:C: /VERIFY", S_ENTRY_DOS_INST, 0) == S_RESULT_DONE &&
                      cp.generation == 3 && cp.phase == SJ_SETTLED);
                CHECK(fake.durable.file[11].length == original.data.value.data.length &&
                      !memcmp(fake.durable.file[11].bytes, original.data.value.data.bytes,
                              fake.durable.file[11].length));
            } else {
                fail_startup_gap = 1;
                CHECK(dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0) == S_RESULT_PARTIAL &&
                      cp.generation == 3 && cp.phase == SJ_REVERSE && cp.cursor == cp.count);
                fail_startup_gap = 0;
                fake.retain_boot = SJ_GUARD;
                CHECK(dispatch_raw("/BOOT:C: /RECOVER", S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
                      cp.generation == 3 && cp.phase == SJ_SETTLED && !cp.cursor);
                CHECK(dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 0) == S_RESULT_DONE &&
                      cp.generation == 3 && cp.phase == SJ_SETTLED && (cp.flags & SJ_GUARD));
                CHECK(fake.durable.file[11].length == guard.data.value.data.length &&
                      !memcmp(fake.durable.file[11].bytes, guard.data.value.data.bytes,
                              fake.durable.file[11].length));
            }
        } else {
            fail_startup_gap = 1;
            fake.retain_boot = SJ_GUARD;
            if (retire == 3u) {
                S2FakeObject *cfg = fake.durable.file;
                cfg->bytes[cfg->length++] = ' ';
                fake.working.file[0] = *cfg;
                CHECK(dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1) != S_RESULT_DONE &&
                      cp.generation == 2);
                continue;
            }
            CHECK(dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1) == S_RESULT_DONE &&
                  cp.generation == 2 && (cp.flags & SJ_GUARD));
            s2_fake_crash(&fake);
            prepare();
            CHECK(dispatch_raw("/BOOT:C: /LIST", S_ENTRY_DOS_INST, 0) == S_RESULT_DONE &&
                  cp.generation == 2 && (cp.flags & SJ_GUARD));
        }
    }
    S2_COMPLETE("dos_follow_on_cases");
}

static void dos_coexistence_cases(void)
{
    mixed_fixture(0);
    startup_effect(effect + 4, NULL, "DEVICE=C:\\WINUSB\\WINUSB.SYS /V\r\n");
    CHECK(fixture_plan_status() == SP_SCHEMA);
    startup_effect(effect + 4, NULL, "DEVICE=C:\\WINUSB\\WINUSB.SYS/V\r\n");
    CHECK(fixture_plan_status() == SP_SCHEMA);
    startup_effect(effect + 4, NULL, "DEVICE=C:\\WINUSB\\WINUSB.SYS\v/V\r\n");
    CHECK(fixture_plan_status() == SP_SCHEMA);
    startup_effect(effect + 4, NULL, "DEVICEHIGH /L:1,9000 /S =C:\\WINUSB\\WINUSB.SYS\r\n");
    CHECK(fixture_plan_status() == SP_SCHEMA);
    startup_effect(effect + 4, NULL, "DEVICEHIGH SIZE=1A0 C:\\WINUSB\\WINUSB.SYS\r\n");
    CHECK(fixture_plan_status() == SP_SCHEMA);
    startup_effect(effect + 4, NULL, "DEVICEHIGH /L:1,9000 /S =C:\\DOS\\SETVER.EXE\r\n");
    CHECK(fixture_plan_status() == SP_OK);
    S2_COMPLETE("dos_coexistence_cases");
}

static void loader_admission_cases(void)
{
    static const char old[] = "[menu]\r\nmenuitem=MAIN\r\n[MAIN]\r\nDEVICE=C:\\PLATDRV.SYS\r\n";
    static const char mixed[] = "[menu]\r\nmenuitem=MAIN\r\nmenuitem=TRIAL\r\n"
        "[MAIN]\r\nDEVICE=C:\\PLATDRV.SYS\r\n"
        "[TRIAL]\r\nDEVICE=C:\\NEW\\PLATDRV.SYS /S2GEN:89ABCDEF00000001\r\n";
    static const char tagged[] = "DEVICE=C:\\PLATDRV.SYS /S2GEN:89ABCDEF00000001\r\n";
    static const char replaced[] = "DEVICE=C:\\PLATDRV.SYS /S2GEN:89ABCDEF00000002\r\n";
    static const char dos_resume[] = "C:\\PLAT\\PLATINST.EXE /BOOT:C: /RESUME";
    static const char dos_recover[] = "C:\\PLAT\\PLATINST.EXE /BOOT:C: /RECOVER";
    char unselected[sizeof(mixed)];
    char *name;
    unsigned writes;
    const SFlatBoot *sealed;
    S2FakeObject *file;

    mixed_fixture(0);
    startup_effect(effect + 4, old, mixed);
    file = &fake.durable.file[0];
    file->present = 1;
    file->cluster = 12;
    file->type = SP_BINARY;
    file->length = sizeof(old) - 1u;
    memcpy(file->bytes, old, file->length);
    file->owner_length = 3;
    memcpy(file->owner, "OWN", 3);
    fake.working.file[0] = *file;
    loader_fixture(effect + 4);
    loader_check.before.count = 1;
    loader_check.after.count = 2;
    loader_check.trial = 1;
    loader_check.before.line[0] = loader_check.after.line[0];
    loader_check.before.line[0].block = s2_text("MAIN");
    loader_check.before.line[0].tail = s2_text("");
    loader_check.after.line[1] = loader_check.after.line[0];
    loader_check.after.line[0] = loader_check.before.line[0];
    loader_check.after.line[1].choice = loader_check.after.line[1].block = s2_text("TRIAL");
    loader_check.after.line[1].path = s2_text("C:\\NEW\\PLATDRV.SYS");
    loader_check.after.line[1].image = s2_text("STAGED");
    memcpy(unselected, mixed, sizeof(mixed));
    name = strstr(unselected, "menuitem=TRIAL");
    memcpy(name, "menuitem=OTHER", sizeof("menuitem=OTHER") - 1u);
    effect[4].forward.after.data.value.data = s2_text(unselected);
    effect[4].inverse.before = effect[4].forward.after;
    CHECK(start() == S_RESULT_REFUSED && !fake.s1.writes);
    memcpy(unselected, mixed, sizeof(mixed));
    name = strstr(unselected, "[TRIAL]");
    name[sizeof("[TRIAL]") - 1u] = 'X';
    CHECK(start() == S_RESULT_REFUSED && !fake.s1.writes);
    effect[4].forward.after.data.value.data = s2_text(mixed);
    effect[4].inverse.before = effect[4].forward.after;
    CHECK(start() == S_RESULT_PENDING && cp.phase == SJ_APPLY);
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_OK);
    golden_bytes("golden boot bytes");
    sealed = &ctx.bound_plan.flat_boot;
    CHECK(sealed->before.count == 1 && sealed->after.count == 2 &&
          sealed->installation == loader_policy.installation && sealed->generation == 1 &&
          s2_equal(sealed->after.line[0].choice, s2_text("MAIN")) &&
          s2_equal(sealed->after.line[1].block, s2_text("TRIAL")) &&
          s2_equal(sealed->after.line[1].path, s2_text("C:\\NEW\\PLATDRV.SYS")) &&
          s2_equal(sealed->after.line[1].image, s2_text("STAGED")) &&
          s2_equal(sealed->after.line[1].tail, loader_check.after.line[1].tail));

    fixture();
    fake.target.tree = fake.target.hives = s2_text("");
    fake.target.family = S2_DOS;
    media.count = recipe.count = 1;
    media.cleanup_count = recipe.cleanup_count = 0;
    recipe.handoffs = recipe.apply_command_count = 0;
    recipe.trial_command = 0;
    recipe.recover_command = dos_recover;
    recipe.publication = SJ_MENU;
    recipe.menu_command = dos_resume;
    startup_effect(effect, NULL, tagged);
    loader_fixture(effect);
    CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_PENDING &&
          cp.phase == SJ_SETTLED && workspace.command);
    recipe.generation = 2;
    recipe.parent_generation = recipe.pre_run_generation = cp.generation;
    recipe.parent_length = cp.recipe_length;
    recipe.parent_crc = cp.recipe_crc;
    recipe.follow_on = SJ_MENU;
    recipe.publication = 0;
    loader_check.before.count = 1;
    loader_check.before.line[0] = loader_check.after.line[0];
    loader_policy.previous_tag = loader_check.before.line[0].tail;
    loader_policy.generation = 2;
    loader_policy.tokens = &loader_policy.previous_tag;
    loader_policy.token_count = 1;
    loader_check.inherited = loader_policy.previous_tag;
    loader_check.after.line[0].tail = s2_text(" /S2GEN:89ABCDEF00000002");
    startup_effect(effect, tagged, replaced);
    writes = fake.s1.writes;
    CHECK(dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1) == S_RESULT_REFUSED &&
          fake.s1.writes == writes && !fake.follow_checks);
    loader_policy.installation = loader_policy.generation = 0;
    loader_check.after.line[0] = loader_check.before.line[0];
    startup_effect(effect, tagged, "REM menu published\r\nDEVICE=C:\\PLATDRV.SYS /S2GEN:89ABCDEF00000001\r\n");
    recipe.follow_on = SJ_GUARD;
    CHECK(dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1) == S_RESULT_REFUSED &&
          fake.s1.writes == writes && !fake.follow_checks);
    recipe.follow_on = SJ_MENU;
    loader_image_changed = 1;
    loader_check.before.line[0].image = loader_check.after.line[0].image = s2_text("REPLACED");
    CHECK(dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1) == S_RESULT_REFUSED &&
          fake.s1.writes == writes && !fake.follow_checks);
    loader_image_changed = 0;
    loader_check.before.line[0].image = loader_check.after.line[0].image = s2_text("CURRENT");
    (void)dispatch_raw("/BOOT:C: /RESUME", S_ENTRY_DOS_INST, 1);
    CHECK(fake.follow_checks == 1);
    S2_COMPLETE("loader_admission_cases");
}

static void fresh_install_cases(void)
{
    unsigned i;

    for (i = 0; i < 2u; ++i) {
        fixture();
        if (i) {
            CHECK(start() == 4);
            fake.restored = SJ_PROVED;
            CHECK(run_leg(RECOVERY_EDGE) == 0 && cp.phase == SJ_SETTLED &&
                  cp.cursor == 0 && !workspace.command);
            recipe.generation = 2;
            s2_fake_crash(&fake);
            prepare();
        }
        CHECK(start() == 4 && cp.phase == SJ_APPLY &&
              cp.generation == (SJWord)(i + 1u) && (cp.flags & SJ_HANDOFF));
        CHECK(fake.durable.recipe[i].length &&
              fake.durable.recipe[i].generation == (SJWord)(i + 1u) &&
              fake.durable.recipe[0].generation == 1u);
        s2_fake_crash(&fake);
        prepare();
        CHECK(dispatch_raw("C:\\PLAT\\SETUP.EXE /LIST", S_ENTRY_9X_WIN, 0) == 0 &&
              cp.generation == (SJWord)(i + 1u) && dispatch.pending_action == S_RESUME);
        CHECK(s2_fake_boot(&fake) == SIO_OK && run_leg(RESUME_EDGE) == 4 &&
              cp.phase == SJ_TRIAL);
        CHECK(run_leg(VERIFY_EDGE) == 0 && cp.phase == SJ_SETTLED &&
              cp.generation == (SJWord)(i + 1u));
    }
    S2_COMPLETE("fresh_install_cases");
}

static void s2_transaction_cases(void)
{
    unsigned i, n, journal_edges;
    int status;

    fixture();
    fake.foreign_alias = 1;
    CHECK(start() == 1 && !fake.changes);
    fixture();
    fake.stale = 1;
    CHECK(start() == 5 && !fake.changes);
    fixture();
    fake.peer = 1;
    CHECK(start() == 5 && !fake.changes);
    fixture();
    fake.live = SJ_FAILED;
    CHECK(dispatch_raw("C:\\PLAT\\SETUP.EXE /LIST /YES /UNATTENDED /LOG log.txt",
                       S_ENTRY_9X_WIN, 0) == 0);
    CHECK(!fake.logs && !fake.starts && !fake.locks);

    fixture();
    CHECK(start() == 4 && cp.phase == SJ_APPLY && (cp.flags & SJ_HANDOFF));
    CHECK(workspace.command && !strcmp(workspace.command, resumes[0]));
    n = fake.edges;
    journal_edges = fake.s1.edges;
    printf("golden apply %u %u %08lx %u %u\n", cp.phase, cp.cursor,
           (unsigned long)cp.recipe_crc, n, journal_edges);
    golden_bytes("golden bytes");
    s2_fake_crash(&fake);
    prepare();
    fake.media_lost = 1;
    CHECK(dispatch_raw("/W:C:\\OTHER /BOOT:C: /RESUME", S_ENTRY_DOS_INST, 0) != 0);
    CHECK(cp.phase == SJ_APPLY);
    CHECK(s2_fake_boot(&fake) == SIO_OK);
    fake.live = SJ_OWED;
    status = dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0);
    CHECK(status == 4 && cp.phase == SJ_TRIAL);
    CHECK(dispatch_raw("C:\\PLAT\\SETUP.EXE /LIST /YES /LOG log.txt", S_ENTRY_9X_WIN, 0) == 0);
    CHECK(!fake.logs && workspace.command && !strcmp(workspace.command, verify));
    fake.live = SJ_FAILED;
    CHECK(dispatch_raw("C:\\PLAT\\SETUP.EXE /LIST /UNATTENDED /LOG log.txt",
                       S_ENTRY_9X_WIN, 0) == 0 && cp.phase == SJ_TRIAL);
    CHECK(!fake.logs && fake.durable.file[1].present);
    s2_fake_crash(&fake);
    prepare();
    fake.live = SJ_PROVED;
    CHECK(dispatch_raw("C:\\OTHER\\SETUP.EXE /VERIFY", S_ENTRY_9X_WIN, 0) != 0);
    CHECK(dispatch_raw(verify, S_ENTRY_9X_WIN, 0) == 0);

    for (i = 1; i <= n; ++i) {
        fixture();
    fake.restored = SJ_PROVED;
        fake.cut = i;
        (void)start();
        CHECK(!fake.durable.file[10].present ||
              (!fake.durable.file[0].present && !fake.durable.file[1].present));
        s2_fake_crash(&fake);
        prepare();
        status = dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0);
        CHECK((status == 0 || status == 1 || status == 2 || status == 4) && !fake.locked);
        CHECK(status != 0 || (!fake.durable.file[0].present && !fake.durable.file[1].present));
        CHECK(fake.edges < 1024u);
    }
    for (i = 1; i <= journal_edges; ++i) {
        fixture();
    fake.restored = SJ_PROVED;
        fake.s1.cut = i;
        (void)start();
        CHECK(!fake.durable.file[10].present ||
              (!fake.durable.file[0].present && !fake.durable.file[1].present));
        s2_fake_crash(&fake);
        prepare();
        status = dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0);
        CHECK((status == 0 || status == 1 || status == 2 || status == 4) && !fake.locked);
        CHECK(status != 0 || (!fake.durable.file[0].present && !fake.durable.file[1].present));
    }
    mixed_cases();
    mixed_payload_readback();
    mixed_plan_shape();
    online_startup_attrs();
    mixed_recover_commands();
    online_startup_hold();
    online_hive_case();
    staged_hive_bind_case();
    trial_recover_entry();
    mixed_attribute_masks();
    plan_cases();
    recovery_cases();
    continuation_cases();
    dos_coexistence_cases();
    dos_publication_cases();
    stock_freedos_cases();
    changed_boot_inventory_case();
    first_plan_live_program_case();
    crosslinked_staging();
    crosslinked_recovery();
    refused_dos_boots();
    wrong_trial_choice();
    dos_publication_cuts();
    dos_initial_absence_cases();
    dos_follow_on_cases();
    loader_admission_cases();
    fresh_install_cases();
    refusal_cases();
#if !defined(__DOS__)
    malformed_recipe_cases();
#endif
    storage_cases();
    rename_cases();
    cut_leg(BOOT_EDGE);
    cut_leg(RESUME_EDGE);
    cut_leg(VERIFY_EDGE);
    cut_leg(RECOVERY_EDGE);
    S2_COMPLETE("s2_transaction_cases");
}

#endif
#endif

void s2_option_cases(void);

#if defined(__DOS__)
/* Every stack-checked frame (planner, fixture and library) enters __STK
 * with AX holding the bytes it is about to take. This replacement keeps
 * the library's overflow test and records the lowest SP any frame
 * reaches, so a frame whose low slots are never written still counts.
 * The paint scan below covers code built without checks and interrupts.
 * The large-model DOS stack shares DGROUP, so SS addresses both words. */
extern unsigned _STACKLOW;
unsigned s2_stack_low = 0xFFFFu;

#pragma off (check_stack)
void __far s2_stack_entry(void);
#pragma aux s2_stack_entry "__STK"
void __declspec(naked) __far s2_stack_entry(void)
{
    __asm {
        cmp ax, sp
        jae overflow
        sub ax, sp
        neg ax
        cmp ax, word ptr ss:s2_stack_low
        jae recorded
        mov word ptr ss:s2_stack_low, ax
    recorded:
        cmp ax, word ptr ss:_STACKLOW
        jbe overflow
        retf
    overflow:
        mov ax, 4CFFh
        int 21h
    }
}
#pragma on (check_stack)

static volatile unsigned char __near *stack_floor;
static unsigned stack_painted;

static unsigned stack_pointer(void);
#pragma aux stack_pointer = "mov ax,sp" __value [__ax] __modify __exact [__ax]

static void paint_stack(void)
{
    unsigned available = stackavail();
    unsigned i;

    /* The large-model DOS stack shares DGROUP. Leave room above the
     * paint for interrupts and the return from this function. */
    stack_floor = (volatile unsigned char __near *)(stack_pointer() - available);
    CHECK(available > 11000u && available <= 12288u);
    if (available <= 11000u || available > 12288u)
        return;
    stack_painted = available - 128u;
    for (i = 0; i < stack_painted; ++i)
        stack_floor[i] = (unsigned char)(i ^ 0xa5u);
}

static void check_stack(void)
{
    unsigned i = 0, lowest;

    while (i < stack_painted && stack_floor[i] == (unsigned char)(i ^ 0xa5u))
        ++i;
    lowest = s2_stack_low - (unsigned)stack_floor;
    printf("DOS stack high water %u of 12288 bytes, %u bytes untouched\n",
           12288u - i, i);
    printf("DOS stack minimum SP %u bytes above the floor\n", lowest);
    /* The deepest write and the lowest SP must both keep 1,024 bytes. */
    if (i < 1024u)
        printf("DOS stack writes reach the margin\n");
    if (s2_stack_low <= (unsigned)stack_floor || lowest < 1024u)
        printf("DOS stack minimum SP reaches the margin\n");
    CHECK(i >= 1024u && i < stack_painted);
    CHECK(s2_stack_low > (unsigned)stack_floor && lowest >= 1024u &&
          lowest < stack_painted);
}

#if defined(S2_STACK_MUTANT)
/* Mutation: a frame that moves SP into the margin without writing its
 * low slots. The paint scan cannot see it; the minimum SP must. */
static void deepened_frame(void)
{
    volatile unsigned char pad[11264];

    pad[sizeof(pad) - 1u] = 0;
}
#endif
#endif

void s2_boot_cases(void);

#if !defined(S2_DOS_SUPPORT)
static void input_message(void *opaque, const char *text)
{
    (void)opaque;
    if (input_lines < sizeof(input_output) / sizeof(input_output[0]))
        input_output[input_lines++] = text;
}

#if !defined(S2_DOS_TRANSACTION)
const S2BridgeIO *ts2bridge(void);
void ts2_distribution_probe(void);
void ts2_bridge_version(SU32);
void ts2_package(S2IO *, S2Media *, SManifest *);
int ts2_stage(int);

static int bridge_live(void *opaque, const S2Inventory *inv, const S2Live *live)
{
    (void)opaque;
    (void)inv;
    return live->vxd == S2_LIVE_PRESENT && live->version == 0x0122UL &&
           live->capabilities == 0x80000032UL && live->dos == S2_LIVE_ABSENT ?
           SIO_OK : SIO_FOREIGN;
}
static S2BridgeIO withheld_bridge;
static unsigned confirmations, scratch_attempts;
static int confirm_result;

static int confirm_gate(void *opaque)
{
    (void)opaque;
    CHECK(input_lines >= 2 &&
          !strcmp(input_output[input_lines - 2], s2_outage_warning) &&
          !strcmp(input_output[input_lines - 1], s2_input_prerequisite));
    CHECK(!fake.changes && !fake.logs && !fake.starts && !scratch_attempts);
    ++confirmations;
    return confirm_result;
}

static int withhold_bridge(void *opaque, const S2Target *target, S2BridgeKey *key)
{
    (void)opaque;
    (void)target;
    (void)key;
    ++scratch_attempts;
    return SIO_MISSING;
}

static int launch_distribution(void *opaque, const char *tail)
{
    CHECK(confirmations == 1 && !fake.target.worker[S_ENTRY_9X_WIN].length &&
          !fake.starts && !fake.durable.worker);
    ++scratch_attempts;
    return ts2bridge()->launch(opaque, tail);
}

static void option_b_fixture(int live_required)
{
    fixture();
    input_evidence = ordinary_input;
    input_evidence.installed.status = S2_VERSION_READABLE;
    input_evidence.installed.ms = 1;
    input_evidence.option_b = 1;
    input_evidence.live_pair = input_evidence.live_bus = input_evidence.live_input = 0;
    input_evidence.receiver_available = live_required;
    input_snapshot = &input_evidence;
    fake.target.future_win_worker = fake.target.worker[S_ENTRY_9X_WIN];
    fake.target.worker[S_ENTRY_9X_WIN] = s2_text("");
    io.confirm_input = confirm_gate;
    io.input_message = input_message;
    io.bridge_live = bridge_live;
    withheld_bridge = *ts2bridge();
    withheld_bridge.launch = launch_distribution;
    io.bridge = &withheld_bridge;
    confirmations = scratch_attempts = 0;
    confirm_result = S_INPUT_CONFIRMED;
    ts2_distribution_probe();
}

static int accept_bridge(void *opaque, const S2Inventory *inv, const S2Live *live)
{
    (void)opaque;
    (void)inv;
    (void)live;
    return SIO_OK;
}

static void pair_guard_cases(void)
{
    static S2Inventory options_inventory;
    static SPlan options_plan;
    unsigned changes, writes_before, starts;
    SPlan incomplete;
    S2FakeRecipe *saved;
    unsigned end, image_length;

    fixture();
    CHECK(start() == S_RESULT_PENDING && cp.cursor == 3 &&
          !ctx.bound_plan.pair_image.length && s2_fake_boot(&fake) == SIO_OK);
    ts2_package(&io, &media, &fake.manifest);
    fake.media_lost = 1;
    fake.live = SJ_OWED;
    changes = fake.changes;
    writes_before = fake.s1.writes;
    starts = fake.starts;
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          cp.phase == SJ_APPLY && cp.cursor == 3 && fake.changes == changes &&
          fake.starts == starts && fake.s1.writes == writes_before && !ts2_stage(0));

    fixture();
    resident_snapshot = 1;
    load_sources.resident = S2_LOAD_LATE;
    load_sources.resident_bits.opts = 0;
    load_sources.resident_bits.opts2 = 0;
    memset(&options_plan, 0, sizeof(options_plan));
    load_policy.options = &load_edits;
    CHECK(s2_inventory(&io, &fake.target, &options_inventory) == SIO_OK &&
          s2_9x_options(&options_inventory, &load_policy, &options_plan) == SP_OK &&
          options_plan.effect_count == 1u);
    if (options_plan.effect_count)
        effect[2] = options_plan.effects[0];
    CHECK(start() == S_RESULT_PENDING && cp.cursor == 3 &&
          ctx.bound_plan.live_requirements &&
          !ctx.bound_plan.resident_options && !ctx.bound_plan.resident_options2 && s2_fake_boot(&fake) == SIO_OK);
    changes = fake.changes;
    writes_before = fake.s1.writes;
    starts = fake.starts;
    load_sources.resident_bits.opts ^= 1;
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          cp.phase == SJ_APPLY && cp.cursor == 3 && ctx.live_unavailable &&
          fake.changes == changes && fake.starts == starts && fake.s1.writes == writes_before);
    load_sources.resident_bits.opts ^= 1;
    load_sources.resident_bits.opts2 ^= 1;
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          cp.phase == SJ_APPLY && cp.cursor == 3 && ctx.live_unavailable &&
          fake.changes == changes && fake.starts == starts && fake.s1.writes == writes_before);
    load_sources.resident = 0;

    fixture();
    CHECK(start() == S_RESULT_PENDING && s2_fake_boot(&fake) == SIO_OK);
    fake.live = SJ_OWED;
    changes = fake.changes;
    starts = fake.starts;
    changed_manifest = fake.manifest;
    changed_manifest.identity = s2_text("OTHER");
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          cp.phase == SJ_APPLY && cp.cursor == 3 &&
          fake.changes == changes && fake.starts == starts);

    fixture();
    ts2_package(&io, &media, &fake.manifest);
    CHECK(start() == S_RESULT_PENDING && cp.cursor == 3);
    incomplete = ctx.bound_plan;
    incomplete.pair_inf = s2_text("");
    CHECK(s2_seal(&incomplete, &ctx.store, &recipe) != SIO_OK);
    saved = &fake.durable.recipe[0];
    image_length = ctx.bound_plan.pair_image.length;
    end = saved->length - ctx.bound_plan.pair_inf.length - image_length - 6u;
    CHECK(image_length && saved->length > end + 2u &&
          s2_get16(saved->bytes + end) == image_length);
    if (image_length && saved->length > end + 2u) {
        saved->bytes[end] = saved->bytes[end + 1u] = 0;
        memmove(saved->bytes + end + 2u, saved->bytes + end + 2u + image_length,
                saved->length - end - 2u - image_length);
        saved->length -= image_length;
        cp.recipe_length = saved->length;
        cp.recipe_crc = sj_crc32(0, saved->bytes, saved->length);
        CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_FOREIGN);
    }

    fixture();
    CHECK(start() == S_RESULT_PENDING);
    incomplete = ctx.bound_plan;
    incomplete.pair_image = s2_text("image hash");
    CHECK(s2_seal(&incomplete, &ctx.store, &recipe) != SIO_OK);

    option_b_fixture(1);
    ts2_package(&io, &media, &fake.manifest);
    fake.manifest.require_live_flat = 1;
    observed_caps = 0x80000012UL;
    CHECK(dispatch_raw("A:\\SETUP.EXE /YES", S_ENTRY_9X_WIN, 1) == S_RESULT_REFUSED &&
          scratch_attempts == 1 && ctx.live_unavailable &&
          !fake.changes && !fake.starts && !fake.s1.writes);

    option_b_fixture(1);
    ts2_package(&io, &media, &fake.manifest);
    fake.manifest.require_live_flat = 1;
    io.bridge_live = accept_bridge;
    ts2_bridge_version(0x0121);
    CHECK(dispatch_raw("A:\\SETUP.EXE /YES", S_ENTRY_9X_WIN, 1) == S_RESULT_REFUSED &&
          scratch_attempts == 1 && ctx.live_unavailable &&
          !fake.changes && !fake.starts && !fake.s1.writes);
    ts2_distribution_probe();
    S2_COMPLETE("pair_guard_cases");
}

static unsigned bridge_begins, bridge_writes;

static int count_bridge_begin(void *opaque, const S2Target *target, S2BridgeKey *key)
{
    ++bridge_begins;
    return ts2bridge()->begin(opaque, target, key);
}

static int count_bridge_write(void *opaque, const S2BridgeKey *key,
                              const void *data, unsigned length, const S2FileNonce *nonces)
{
    ++bridge_writes;
    return ts2bridge()->write(opaque, key, data, length, nonces);
}

static void route_codec(void)
{
    static const unsigned char route[] = {
        1, 0, 2, 0,
        1, 1, 0, 0, 9, 0, 'C', ':', '\\', 'I', 'O', '.', 'S', 'Y', 'S',
        1, 0, 0, 0, 7, 0, 0, 0,
        1, 2, 3, 4, 5, 6, 7, 8, 1, 2, 3, 4, 5, 6, 7, 8,
        1, 2, 3, 4, 5, 6, 7, 8, 1, 2, 3, 4, 5, 6, 7, 8,
        1, 2, 1, 0, 14, 0,
        'C', ':', '\\', 'C', 'O', 'M', 'M', 'A', 'N', 'D', '.', 'C', 'O', 'M',
        2, 0, 0, 0, 32, 0, 0, 0,
        8, 7, 6, 5, 4, 3, 2, 1, 8, 7, 6, 5, 4, 3, 2, 1,
        8, 7, 6, 5, 4, 3, 2, 1, 8, 7, 6, 5, 4, 3, 2, 1
    };
    static SPlan p;
    unsigned char *old = ctx.store.bytes;
    unsigned i, at;
    SRecipe r = ctx.bound_recipe;
    SSpan raw;

    raw.bytes = (const char *)route;
    raw.length = sizeof(route);
    p = ctx.bound_plan;
    p.flat_boot.route_identity = raw;
    ctx.store.bytes = ctx.staged_bytes;
    CHECK(s2_seal(&p, &ctx.store, &r) == SIO_OK);
    ctx.store.bytes = old;
    fake.durable.recipe[0].length = (unsigned)r.length;
    memcpy(fake.durable.recipe[0].bytes, ctx.staged_bytes, (unsigned)r.length);
    cp.recipe_length = r.length;
    cp.recipe_crc = r.crc;
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_OK &&
          s2_equal(ctx.bound_plan.flat_boot.route_identity, raw));
    at = (unsigned)(ctx.bound_plan.flat_boot.route_identity.bytes - (const char *)old);
    printf("golden route bytes at %u", at);
    for (i = 0; i < ctx.bound_plan.flat_boot.route_identity.length; ++i)
        printf(" %02x", (unsigned)(unsigned char)ctx.bound_plan.flat_boot.route_identity.bytes[i]);
    putchar('\n');

    fake.durable.recipe[0].bytes[at] = 2;
    cp.recipe_crc = sj_crc32(0, fake.durable.recipe[0].bytes, (unsigned)cp.recipe_length);
    CHECK(s2_bind(&cp, &ctx.store, &ctx.bound_plan, &ctx.bound_recipe) == SIO_FOREIGN);
}

static void owed_staged_pair_case(void)
{
    SJWord sequence;
    unsigned writes;

    fixture();
    ts2_package(&io, &media, &fake.manifest);
    CHECK(start() == S_RESULT_PENDING && cp.cursor == 3 && ts2_stage(1) == 1);
    s2_fake_crash(&fake);
    prepare();
    CHECK(s2_fake_boot(&fake) == SIO_OK);
    fake.live = SJ_OWED;
    sequence = cp.sequence;
    writes = fake.s1.writes;
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          ts2_stage(0) == 2 && !ctx.locked && cp.sequence == sequence &&
          fake.s1.writes == writes);
    CHECK(dispatch.pending_action == S_RESUME &&
          s2_equal(dispatch.next_command, s2_text(resumes[0])));
    S2_COMPLETE("owed_staged_pair_case");
}

static void pair_dispatch_cases(void)
{
    unsigned changes, reads;
    SJWord sequence;
    int status;

    option_b_fixture(1);
    ts2_package(&io, &media, &fake.manifest);
    fake.manifest.require_live_flat = 1;
    zero_live_identity = 1;
    bridge_begins = bridge_writes = 0;
    withheld_bridge.begin = count_bridge_begin;
    withheld_bridge.write = count_bridge_write;
    status = dispatch_raw("A:\\SETUP.EXE /YES", S_ENTRY_9X_WIN, 1);
    CHECK((status == S_RESULT_REFUSED || status == S_RESULT_PENDING) &&
          confirmations == 1 && ctx.live_unavailable && !fake.starts);
    CHECK(!bridge_begins);
    CHECK(!bridge_writes);
    CHECK(!scratch_attempts);

    option_b_fixture(0);
    CHECK(dispatch_raw("A:\\SETUP.EXE /YES", S_ENTRY_9X_WIN, 1) == S_RESULT_PENDING &&
          confirmations == 1 && !scratch_attempts && fake.changes &&
          !fake.target.worker[S_ENTRY_9X_WIN].length);

    option_b_fixture(1);
    ts2_package(&io, &media, &fake.manifest);
    fake.manifest.require_live_flat = 1;
    provider_change = 1;
    CHECK(dispatch_raw("A:\\SETUP.EXE /YES", S_ENTRY_9X_WIN, 1) == S_RESULT_REFUSED &&
          confirmations == 1 && scratch_attempts == 1 && ctx.live_unavailable &&
          !fake.changes && !fake.starts && !fake.s1.writes);
    CHECK(input_lines == 4 && !strcmp(input_output[0], s2_outage_warning) &&
          !strcmp(input_output[1], s2_input_prerequisite) &&
          !strcmp(input_output[2], s2_input_refusal) &&
          !strcmp(input_output[3], s2_live_unavailable) &&
          !dispatch.input_refusal.length);

    option_b_fixture(1);
    ts2_package(&io, &media, &fake.manifest);
    fake.manifest.require_live_flat = 1;
    CHECK(dispatch_raw("A:\\SETUP.EXE /YES", S_ENTRY_9X_WIN, 1) == S_RESULT_PENDING &&
          confirmations == 1 && scratch_attempts == 1 && fake.changes &&
          ctx.bridge_report.capabilities == 0x80000032UL &&
          !fake.target.worker[S_ENTRY_9X_WIN].length);
    CHECK(ts2_stage(0) == 1 && cp.phase == SJ_APPLY && cp.cursor == 3);
    golden_bytes("golden pair bytes");
    route_codec();

    fixture();
    ts2_package(&io, &media, &fake.manifest);
    ts2_stage(1);
    CHECK(start() == S_RESULT_PENDING && ts2_stage(0) == 1 && !fake.changes);
    fixture();
    ts2_package(&io, &media, &fake.manifest);
    CHECK(start() == S_RESULT_PENDING && cp.cursor == 3 && ts2_stage(1) == 1);
    s2_fake_crash(&fake);
    prepare();
    fake.media_lost = 1;
    CHECK(s2_fake_boot(&fake) == SIO_OK);
    fake.live = SJ_OWED;
    changes = fake.changes;
    sequence = cp.sequence;
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          cp.phase == SJ_APPLY && cp.sequence == sequence &&
          fake.changes == changes && ts2_stage(0) == 2);
    reads = ts2_stage(0);
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          cp.phase == SJ_TRIAL && ts2_stage(0) == (int)(reads + 1));
    S2_COMPLETE("pair_dispatch_cases");
}

static int warning_row(void)
{
    unsigned i;

    for (i = 0; i < dispatch.count; ++i)
        if (dispatch.actions[i] == S_ACTION_OUTAGE_WARNING)
            return 1;
    return 0;
}

static void isolated_input_cases(void)
{
    unsigned i;

    for (i = 0; i < 2; ++i) {
        fixture();
        input_evidence = ordinary_input;
        input_snapshot = &input_evidence;
        if (i)
            input_evidence.service = S2_SERVICE_UNKNOWN;
        else
            input_evidence.receiver_transition = 1;
        io.input_message = input_message;
        CHECK(dispatch_raw("C:\\PLAT\\SETUP.EXE /UNATTENDED", S_ENTRY_9X_WIN, 1) ==
              S_RESULT_REFUSED && warning_row() && input_lines == 3 &&
              !strcmp(input_output[0], s2_outage_warning) &&
              !fake.changes && !fake.starts && !fake.logs && !fake.s1.writes && !fake.locks);
    }

    for (i = 0; i < 2; ++i) {
        option_b_fixture(0);
        input_evidence.installed.status = S2_VERSION_ABSENT;
        input_evidence.option_b = 0;
        input_evidence.receiver_available = i != 0;
        input_evidence.receiver_transition = i == 0;
        withheld_bridge.begin = withhold_bridge;
        CHECK(dispatch_raw("A:\\SETUP.EXE /YES", S_ENTRY_9X_WIN, 1) == S_RESULT_REFUSED &&
              confirmations == (i == 0) && scratch_attempts == 1 && ctx.live_unavailable &&
              input_lines == (i ? 1u : 4u) &&
              !strcmp(input_output[i ? 0 : 2], s2_live_unavailable) &&
              !fake.changes && !fake.starts && !fake.logs && !fake.s1.writes && !fake.locks);
    }
    S2_COMPLETE("isolated_input_cases");
}

static void input_dispatch_cases(void)
{
    unsigned locks;

    fixture();
    memset(&input_evidence, 0, sizeof(input_evidence));
    input_snapshot = &input_evidence;
    input_evidence.service = S2_SERVICE_IDLE;
    input_evidence.installed.status = S2_VERSION_READABLE;
    input_evidence.installed.ms = 1;
    input_evidence.option_b = 1;
    input_evidence.needs_live = 1;
    input_evidence.receiver_available = 1;
    io.confirm_input = confirm_gate;
    io.input_message = input_message;
    io.bridge_live = bridge_live;
    withheld_bridge = *ts2bridge();
    withheld_bridge.begin = withhold_bridge;
    io.bridge = &withheld_bridge;
    confirmations = scratch_attempts = 0;
    confirm_result = S_INPUT_DECLINED;
    CHECK(dispatch_raw("C:\\PLAT\\SETUP.EXE /LIST /LOG log.txt", S_ENTRY_9X_WIN, 1) == 0 &&
          warning_row() && ctx.live_unavailable && !confirmations &&
          !fake.changes && !fake.starts && !fake.logs);
    CHECK(dispatch_raw("C:\\PLAT\\SETUP.EXE /UNATTENDED /LOG log.txt", S_ENTRY_9X_WIN, 1) == 1 &&
          warning_row() && ctx.input_refused && !confirmations &&
          !fake.changes && !fake.starts && !fake.logs && !fake.locks && !scratch_attempts);
    input_lines = 0;
    profile_ineligible = 1;
    CHECK(dispatch_raw("C:\\PLAT\\SETUP.EXE /UNATTENDED /DOS", S_ENTRY_9X_WIN, 1) == 1 &&
          input_lines == 3 && !strcmp(input_output[0], "This update can stop the affected I2C pointer, and your edition may not "
                                    "restore it. Confirm that another working pointer and keyboard are "
                                    "available through restart and recovery, and plan to keep using them.") &&
          !strcmp(input_output[1], "Independent working pointer and keyboard are required through restart and recovery.") &&
          !strcmp(input_output[2], "Setup cannot confirm that another working pointer and keyboard are "
                                    "available through restart and recovery. Keep your current input drivers.") &&
          !confirmations && !scratch_attempts && !fake.s1.writes);
    profile_ineligible = 0;
    input_lines = 0;
    CHECK(start() == 1 && warning_row() && confirmations == 1 && input_lines == 3 &&
          !fake.changes && !fake.starts && !fake.logs && !fake.locks && !scratch_attempts);

    input_lines = 0;
    confirm_result = S_INPUT_CONFIRMED;
    fake.target.worker[S_ENTRY_9X_WIN] = s2_text("");
    CHECK(dispatch_raw("A:\\SETUP.EXE /YES", S_ENTRY_9X_WIN, 1) == S_RESULT_REFUSED &&
          confirmations == 2 && ctx.live_unavailable &&
          !fake.changes && !fake.starts && !fake.logs && !fake.locks);
    fake.target.worker[S_ENTRY_9X_WIN] = s2_text("C:\\PLAT\\SETUP.EXE");
    CHECK(scratch_attempts == 1);
    scratch_attempts = input_lines = 0;
    input_evidence.needs_live = 0;
    input_evidence.receiver_available = 0;
    CHECK(start() == 4 && confirmations == 3 && !ctx.input_refused &&
          fake.changes && !scratch_attempts);

    fixture();
    memset(&input_evidence, 0, sizeof(input_evidence));
    input_snapshot = &input_evidence;
    input_evidence.service = S2_SERVICE_IDLE;
    input_evidence.installed.status = S2_VERSION_ABSENT;
    confirmations = scratch_attempts = 0;
    io.confirm_input = confirm_gate;
    CHECK(start() == 4 && !warning_row() && !confirmations && !scratch_attempts);
    input_snapshot = 0;

    option_b_fixture(1);
    withheld_bridge.begin = count_bridge_begin;
    bridge_begins = 0;
    io.input_message = 0;
    CHECK(dispatch_raw("A:\\SETUP.EXE /YES", S_ENTRY_9X_WIN, 1) == S_RESULT_REFUSED &&
          !confirmations && !bridge_begins && !scratch_attempts &&
          !fake.changes && !fake.starts && !fake.locks && !fake.logs && !fake.s1.writes);
    CHECK(dispatch.result == S_RESULT_REFUSED && result.code == S_RESULT_REFUSED);
    CHECK(ctx.input_refused && !input_lines &&
          s2_equal(dispatch.input_refusal, s2_text(s2_input_refusal)));
    if (dispatch.input_refusal.length)
        input_message(io.ctx, dispatch.input_refusal.bytes);
    CHECK(input_lines == 1 && !strcmp(input_output[0], s2_input_refusal));

    fixture();
    missing_input = 2;
    load_sources.resident = S2_LOAD_LATE;
    CHECK(start() == S_RESULT_REFUSED && !fake.changes && !fake.starts);
    load_sources.resident = 0;

    fixture();
    CHECK(start() == S_RESULT_PENDING && s2_fake_boot(&fake) == SIO_OK);
    missing_input = 2;
    load_sources.resident = S2_LOAD_LATE;
    locks = fake.locks;
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          cp.phase == SJ_APPLY && ctx.live_unavailable && fake.locks == locks);
    missing_input = load_sources.resident = 0;
    fake.live = SJ_OWED;
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          cp.phase == SJ_TRIAL);
    missing_input = 1;
    fake.live = SJ_PROVED;
    locks = fake.locks;
    CHECK(dispatch_raw(verify, S_ENTRY_9X_WIN, 0) == S_RESULT_PENDING &&
          cp.phase == SJ_TRIAL && ctx.live_unavailable && fake.locks == locks);
    missing_input = 0;

    fixture();
    CHECK(start() == S_RESULT_PENDING);
    fake.restored = SJ_PROVED;
    missing_input = 1;
    CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          cp.phase == SJ_REVERSE && !cp.cursor && ctx.live_unavailable);
    missing_input = 0;
    CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_DONE);
    S2_COMPLETE("input_dispatch_cases");
}

static int refresh_fails;

static int refresh_under_lock(void *opaque, const S2Target *target, S2Inventory *inv)
{
    if (ctx.locked) {
        ++refresh_fails;
        return SIO_UNREADABLE;
    }
    return load_snapshot(opaque, target, inv);
}

static void owed_verify_locked_refresh(void)
{
    SJWord sequence;
    unsigned writes, changes;

    fixture();
    CHECK(start() == S_RESULT_PENDING && s2_fake_boot(&fake) == SIO_OK);
    fake.live = SJ_OWED;
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          cp.phase == SJ_TRIAL);
    CHECK(workspace.command && !strcmp(workspace.command, verify));
    sequence = cp.sequence;
    writes = fake.s1.writes;
    changes = fake.changes;
    refresh_fails = 0;
    io.snapshot = refresh_under_lock;
    CHECK(dispatch_raw(verify, S_ENTRY_9X_WIN, 0) == S_RESULT_PENDING &&
          refresh_fails == 1 && !ctx.locked && !fake.locked &&
          cp.sequence == sequence && fake.s1.writes == writes && fake.changes == changes &&
          dispatch.pending_action == S_VERIFY && s2_equal(dispatch.next_command, s2_text(verify)));
    S2_COMPLETE("owed_verify_locked_refresh");
}

static void owed_recover_locked_refresh(void)
{
    SJWord sequence;
    unsigned writes, changes;

    fixture();
    CHECK(start() == S_RESULT_PENDING);
    CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING && cp.phase == SJ_REVERSE);
    CHECK(workspace.command && !strcmp(workspace.command, recover));
    sequence = cp.sequence;
    writes = fake.s1.writes;
    changes = fake.changes;
    refresh_fails = 0;
    io.snapshot = refresh_under_lock;
    CHECK(dispatch_raw(recover_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          refresh_fails == 1 && !ctx.locked && !fake.locked &&
          cp.sequence == sequence && fake.s1.writes == writes && fake.changes == changes &&
          dispatch.pending_action == S_RECOVER && s2_equal(dispatch.next_command, s2_text(recover)));
    S2_COMPLETE("owed_recover_locked_refresh");
}

int ts2pair(void);

#if !defined(__DOS__)
void ts2_native_setup(S2IO *, S2Media *, SManifest *, const char *);
unsigned ts2_native_calls(void);
unsigned ts2_native_outcomes(void);
void ts2_native_result(unsigned);

static unsigned generic_bind_calls, generic_proofs;

static int forbidden_defer(void *opaque, const SEffect *e, SJDirection d)
{
    (void)opaque;
    (void)e;
    (void)d;
    ++generic_bind_calls;
    return SIO_SHORT;
}

static int (*native_observe_base)(void *, SJGate, const SCheckpoint *,
                                  const SRecipe *, SEvidence *);

static int generic_native_proof(void *opaque, SJGate gate, const SCheckpoint *selected,
                                const SRecipe *r, SEvidence *out)
{
    if (gate != SJ_DEFERRED)
        return native_observe_base(opaque, gate, selected, r, out);
    ++generic_proofs;
    memset(out, 0, sizeof(*out));
    out->proof = SJ_PROVED;
    return SIO_OK;
}

static void native_fixture(unsigned index)
{
    static unsigned positions[2];
    static const char *const commands[] = { "C:\\PLAT\\SETUP.EXE /RESUME" };

    fixture();
    fake.deferred_child = NULL;
    primitive(effect + index, SP_9X_BIND, "native-bind", "PLATDEV.INF");
    effect[index].queue = s2_text("NATIVE");
    effect[index].intended_boot = s2_text("MAIN");
    effect[index].effective_readback = s2_text("PLAT.VXD");
    recipe.count = media.count = index + 1u;
    fake.manifest.rule_count = media.count;
    recipe.cleanup_count = media.cleanup_count = 0;
    positions[0] = index;
    positions[1] = recipe.count;
    recipe.handoff_cursors = positions;
    recipe.apply_commands = commands;
    io.defer = forbidden_defer;
    native_observe_base = io.observe;
    io.observe = generic_native_proof;
    generic_bind_calls = generic_proofs = 0;
    ts2_native_setup(&io, &media, &fake.manifest, commands[0]);
}

static void fixture_le32(unsigned char *p, SJWord word)
{
    unsigned i;

    for (i = 0; i < 4u; ++i)
        p[i] = (unsigned char)(word >> (8u * i));
}

static void foreign_native_peer(unsigned slot)
{
    unsigned char *bank = fake.s1.durable.bank[slot];
    unsigned char *selector = fake.s1.durable.selector[slot];
    SJWord crc;

    bank[52] ^= 0x40;
    memset(bank + 28, 0, 4);
    crc = sj_crc32(0, bank, (unsigned)s2_get32(bank + 8));
    fixture_le32(bank + 28, crc);
    fixture_le32(selector + 20, crc);
    fixture_le32(selector + 28, sj_crc32(0, selector, 28));
}

static int uncertain_bridge_launch(void *opaque, const char *tail)
{
    (void)opaque;
    CHECK(tail && strlen(tail) >= 85u && !ctx.locked);
    ++scratch_attempts;
    return SIO_UNREADABLE;
}

static void owed_bridge_case(void)
{
    SJWord sequence;
    unsigned writes;

    fixture();
    CHECK(start() == S_RESULT_PENDING && cp.cursor == 3 && (cp.flags & SJ_HANDOFF));
    sequence = cp.sequence;
    writes = fake.s1.writes;
    input_evidence = ordinary_input;
    input_evidence.needs_live = 1;
    input_evidence.live_bus = 0;
    input_snapshot = &input_evidence;
    ts2_distribution_probe();
    withheld_bridge = *ts2bridge();
    withheld_bridge.launch = uncertain_bridge_launch;
    io.bridge = &withheld_bridge;
    io.bridge_live = accept_bridge;
    scratch_attempts = 0;
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          scratch_attempts == 1 && !ctx.locked && cp.sequence == sequence &&
          fake.s1.writes == writes && s2_equal(dispatch.next_command, s2_text(resumes[0])));
    ts2_distribution_probe();
}

static void owed_no_bridge_case(void)
{
    SJWord sequence;
    unsigned writes;

    fixture();
    CHECK(start() == S_RESULT_PENDING && (cp.flags & SJ_HANDOFF));
    sequence = cp.sequence;
    writes = fake.s1.writes;
    input_evidence = ordinary_input;
    input_evidence.needs_live = 1;
    input_evidence.live_bus = 0;
    input_snapshot = &input_evidence;
    CHECK(!io.bridge && dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          ctx.live_unavailable && !ctx.locked && cp.sequence == sequence && fake.s1.writes == writes);
    CHECK(dispatch.pending_action == S_RESUME &&
          s2_equal(dispatch.next_command, s2_text(resumes[0])));
}


static int refresh_snapshot(void *opaque, const S2Target *target, S2Inventory *inv)
{
    return refresh_fails ? SIO_UNREADABLE : load_snapshot(opaque, target, inv);
}

/* The child exits with a reply. Every later inventory refresh fails. */
static int launch_then_refresh_fails(void *opaque, const char *tail)
{
    int status = ts2bridge()->launch(opaque, tail);

    CHECK(status == SIO_OK && !ctx.locked);
    ++scratch_attempts;
    refresh_fails = 1;
    return status;
}

/* The bridge returns and reacquires, then the dispatcher's first
 * inventory refresh fails. The run ends pending with the exact owed
 * command and no S1 write. */
static void owed_bridge_refresh_case(void)
{
    SJWord sequence;
    unsigned writes;

    fixture();
    CHECK(start() == S_RESULT_PENDING && cp.cursor == 3 && (cp.flags & SJ_HANDOFF));
    sequence = cp.sequence;
    writes = fake.s1.writes;
    input_evidence = ordinary_input;
    input_evidence.needs_live = 1;
    input_evidence.live_bus = 0;
    input_snapshot = &input_evidence;
    ts2_distribution_probe();
    withheld_bridge = *ts2bridge();
    withheld_bridge.launch = launch_then_refresh_fails;
    io.bridge = &withheld_bridge;
    io.bridge_live = accept_bridge;
    io.snapshot = refresh_snapshot;
    scratch_attempts = 0;
    refresh_fails = 0;
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          scratch_attempts == 1 && !ctx.locked && cp.sequence == sequence &&
          fake.s1.writes == writes && s2_equal(dispatch.next_command, s2_text(resumes[0])));
    refresh_fails = 0;
    io.snapshot = load_snapshot;
    ts2_distribution_probe();
}

static void owed_locked_refresh_case(void)
{
    SJWord sequence;
    unsigned writes;

    fixture();
    CHECK(start() == S_RESULT_PENDING && (cp.flags & SJ_HANDOFF));
    sequence = cp.sequence;
    writes = fake.s1.writes;
    refresh_fails = 0;
    io.snapshot = refresh_under_lock;
    CHECK(dispatch_raw(resume_tail, S_ENTRY_DOS_INST, 0) == S_RESULT_PENDING &&
          refresh_fails == 1 && !ctx.locked && cp.sequence == sequence &&
          fake.s1.writes == writes && dispatch.pending_action == S_RESUME &&
          s2_equal(dispatch.next_command, s2_text(resumes[0])));
}

static unsigned handoff_reads, reselection_failures;

static int fail_native_reselection(void *opaque, SJObject object, SJWord id,
                                  SJWord offset, void *buf, unsigned n)
{
    int status = journal.read(opaque, object, id, offset, buf, n);

    if (status == SIO_OK && object == SJ_BANK && !offset && n == SJ_BANK_SIZE &&
        (s2_get16((const unsigned char *)buf + 38) & SJ_HANDOFF) &&
        ++handoff_reads > 1u) {
        ++reselection_failures;
        return SIO_UNREADABLE;
    }
    return status;
}

static void owed_native_reselection_case(void)
{
    static SIO failing;
    const char *owed;

    native_fixture(0);
    owed = recipe.apply_commands[0];
    failing = journal;
    failing.read = fail_native_reselection;
    io.journal = &failing;
    handoff_reads = reselection_failures = 0;
    CHECK(start() == S_RESULT_PENDING && cp.phase == SJ_APPLY &&
          cp.cursor == 0 && (cp.flags & SJ_HANDOFF) && reselection_failures == 1u &&
          !ts2_native_calls() && !ctx.locked && dispatch.pending_action == S_RESUME &&
          s2_equal(dispatch.next_command, s2_text(owed)));
    io.journal = &journal;
    CHECK(sj_load(&ctx.journal, &workspace, &cp) == SJ_OK && workspace.command &&
          !strcmp(workspace.command, owed));
    ts2_native_setup(&io, &media, &fake.manifest, 0);
}

static void native_dispatch_cases(void)
{
    unsigned index, mismatch;
    const char *owed;

    for (index = 0; index <= 3u; index += 3u) {
        native_fixture(index);
        io.install = 0;
        CHECK(start() == S_RESULT_REFUSED && !generic_bind_calls && !generic_proofs &&
              !fake.s1.writes);
        native_fixture(index);
        CHECK(start() == S_RESULT_PENDING && cp.phase == SJ_APPLY &&
              cp.cursor == index && (cp.flags & SJ_HANDOFF) &&
              ts2_native_calls() == 1u && ts2_native_outcomes() == 1u &&
              !generic_bind_calls && !generic_proofs);
        CHECK(fake.s1.bank_read_edge[1u - cp.slot] > fake.s1.selector_barrier);
        owed = recipe.apply_commands[0];
        if (!(cp.flags & SJ_HANDOFF))
            continue;
        {
            const S2InstallIO *install = io.install;

            io.install = 0;
            CHECK(dispatch_raw(owed, S_ENTRY_9X_WIN, 0) == S_RESULT_PENDING &&
                  s2_equal(dispatch.next_command, s2_text(owed)) &&
                  !generic_bind_calls && !generic_proofs && cp.cursor == index);
            io.install = install;
        }
        saved_journal = fake.s1.durable;
        foreign_native_peer(1u - cp.slot);
        s2_fake_crash(&fake);
        prepare();
        CHECK(dispatch_raw(owed, S_ENTRY_9X_WIN, 0) == S_RESULT_PENDING &&
              ts2_native_calls() == 1u && cp.cursor == index);
        fake.s1.durable = saved_journal;
        s2_fake_crash(&fake);
        prepare();
        CHECK(dispatch_raw(owed, S_ENTRY_9X_WIN, 0) == S_RESULT_PENDING &&
              ts2_native_calls() == 2u && ts2_native_outcomes() == 2u);
        fake.durable.file[2].present = 1;
        fake.durable.file[2].type = SP_BINARY;
        fake.durable.file[2].length = 4;
        memcpy(fake.durable.file[2].bytes, "test", 4);
        fake.durable.file[2].owner_length = 3;
        memcpy(fake.durable.file[2].owner, "OWN", 3);
        s2_fake_crash(&fake);
        prepare();
        for (mismatch = 1u; mismatch <= 6u; ++mismatch) {
            ts2_native_result(mismatch);
            CHECK(dispatch_raw(owed, S_ENTRY_9X_WIN, 0) == S_RESULT_PENDING &&
                  cp.cursor == index && s2_equal(dispatch.next_command, s2_text(owed)));
        }
        ts2_native_result(0);
        fake.live = SJ_OWED;
        CHECK(dispatch_raw(owed, S_ENTRY_9X_WIN, 0) == S_RESULT_PENDING &&
              cp.phase == SJ_TRIAL && cp.cursor == index + 1u &&
              !generic_bind_calls && !generic_proofs);
    }
    ts2_native_setup(&io, &media, &fake.manifest, 0);
}

static SSpan native_reference, native_decoded[1];
static int native_reference_live;

static int native_reference_snapshot(void *opaque, const S2Target *target, S2Inventory *inv)
{
    int status = load_snapshot(opaque, target, inv);

    if (status == SIO_OK && native_reference_live) {
        inv->observed.references = &native_reference;
        inv->observed.reference_count = 1;
    }
    return status;
}

/* The bind needs an immutable reference. When it leaves live inventory
 * before an owed /RESUME, the effect is no longer authorized: SETUPX is
 * not called and the exact command stays owed. */
static void native_authority_cases(void)
{
    unsigned index, calls;
    const char *owed;

    for (index = 0; index <= 3u; index += 3u) {
        native_fixture(index);
        native_reference = s2_text("BIND-REFERENCE");
        effect[index].dependencies = &native_reference;
        effect[index].dependency_count = 1;
        ctx.store.dependencies = native_decoded;
        ctx.store.dependency_capacity = 1;
        native_reference_live = 1;
        io.snapshot = native_reference_snapshot;
        CHECK(start() == S_RESULT_PENDING && cp.phase == SJ_APPLY &&
              cp.cursor == index && (cp.flags & SJ_HANDOFF));
        calls = ts2_native_calls();
        owed = recipe.apply_commands[0];
        native_reference_live = 0;
        CHECK(dispatch_raw(owed, S_ENTRY_9X_WIN, 0) == S_RESULT_PENDING &&
              ts2_native_calls() == calls && cp.cursor == index &&
              s2_equal(dispatch.next_command, s2_text(owed)));
        native_reference_live = 1;
        CHECK(dispatch_raw(owed, S_ENTRY_9X_WIN, 0) == S_RESULT_PENDING &&
              ts2_native_calls() == calls + 1u && cp.cursor == index);
        io.snapshot = load_snapshot;
        effect[index].dependencies = 0;
        effect[index].dependency_count = 0;
        native_reference_live = 0;
    }
    ts2_native_setup(&io, &media, &fake.manifest, 0);
}

/* A name's directory slot stays with the name. A move carries the chain
 * and attributes to the destination slot and leaves the source vacant. */
typedef struct {
    unsigned attributes, chain, slot;
} ImageFile;

static ImageFile image_disk[3];
static unsigned image_moves;
static SSpan image_dependencies[2][4];
static char image_descriptors[2][4][192];
static int image_stage_edges;
static const char *const image_names[] = {
    "C:\\WINDOWS\\SYSTEM\\PLAT.VXD",
    "C:\\WINDOWS\\SYSTEM\\O0000000.1",
    "C:\\WINDOWS\\SYSTEM\\V0000000.1"
};

static unsigned image_name_index(SSpan name)
{
    unsigned i;

    for (i = 0; i < 3u; ++i)
        if (s2_equal(name, s2_text(image_names[i])))
            return i;
    return 3u;
}

static int fixture_image_query(void *opaque, const SObject *o, SObserved *out)
{
    unsigned source = image_name_index(o->object);
    unsigned dest = image_name_index(o->field);
    const SEffect *e = effect + (source == 2u && media.count == 2u);
    unsigned slot;

    (void)opaque;
    if (source >= 3u || dest >= 3u)
        return SIO_FOREIGN;
    memset(out, 0, sizeof(*out));
    out->object = *o;
    slot = image_disk[source].chain ? source : dest;
    out->current = slot == source ? e->forward.before : e->forward.after;
    out->owner = slot == source ? e->owner_before : e->owner_after;
    out->first_original = e->first_original;
    out->pre_run = e->pre_run;
    return SIO_OK;
}

static int fixture_image_read(void *opaque, const SEffect *e, SObservation *out)
{
    unsigned source = image_name_index(e->forward.object.object);
    unsigned dest = image_name_index(e->forward.object.field);

    (void)opaque;
    if (source >= 3u || dest >= 3u)
        return SIO_FOREIGN;
    out->reference = 0;
    if (!image_disk[source].chain == !image_disk[dest].chain)
        out->state = SJ_FOREIGN;
    else
        out->state = image_disk[source].chain ? SJ_BEFORE : SJ_AFTER;
    return SIO_OK;
}

/* The present slot's chain, attributes and position, and unless a later
 * move reuses it, the absent slot's position and vacancy. */
static int fixture_image_endpoint(const SEffect *e, int after, int vacancy)
{
    unsigned source = image_name_index(e->forward.object.object);
    unsigned dest = image_name_index(e->forward.object.field);
    unsigned present = after ? dest : source, absent = after ? source : dest;
    unsigned at = after ? 3u : 0u, vacant = after ? 2u : 1u;
    S2ImageSlot slot;

    if (source >= 3u || dest >= 3u || e->dependency_count != 4u ||
        !s2_image_slot(e->dependencies[at], at, &slot) || !slot.present ||
        slot.cluster != image_disk[present].chain ||
        slot.attributes != image_disk[present].attributes ||
        slot.offset != image_disk[present].slot ||
        !s2_image_slot(e->dependencies[vacant], vacant, &slot) || slot.present ||
        slot.offset != image_disk[absent].slot || (vacancy && image_disk[absent].chain))
        return 0;
    return 1;
}

/* Earlier moves of the plan keep their after destination, which covers
 * the saved old image. The current move matches its observed endpoint. */
static int fixture_image_cut(void *opaque, const SPlan *plan, const SEffect *e,
                              SJDirection direction)
{
    SObservation seen;
    unsigned i;

    (void)direction;
    if (!e || !plan || fixture_image_read(opaque, e, &seen) != SIO_OK ||
        seen.state == SJ_FOREIGN)
        return SIO_FOREIGN;
    for (i = 0; i < plan->effect_count &&
                !s2_object_equal(&plan->effects[i].forward.object, &e->forward.object); ++i)
        if (plan->effects[i].forward.object.kind == SP_FAT_RENAME &&
            !fixture_image_endpoint(plan->effects + i, 1, 0))
            return SIO_FOREIGN;
    if (i == plan->effect_count)
        return SIO_FOREIGN;
    return fixture_image_endpoint(e, seen.state == SJ_AFTER, 1) ? SIO_OK : SIO_FOREIGN;
}

static int fixture_image_snapshot(void *opaque, const S2Target *target, S2Inventory *inv)
{
    static SSpan references[8];
    unsigned i, j;
    int status = load_snapshot(opaque, target, inv);

    if (status != SIO_OK)
        return status;
    for (i = 0; i < media.count; ++i)
        for (j = 0; j < 4u; ++j)
            references[4u * i + j] = image_dependencies[i][j];
    inv->observed.references = references;
    inv->observed.reference_count = 4u * media.count;
    return SIO_OK;
}

static int fixture_image_rename(void *opaque, const SEffect *e, SJDirection direction)
{
    unsigned source = image_name_index(e->forward.object.object);
    unsigned dest = image_name_index(e->forward.object.field);
    unsigned from = direction == SJ_FORWARD ? source : dest;
    unsigned to = direction == SJ_FORWARD ? dest : source;

    (void)opaque;
    if (source >= 3u || dest >= 3u || image_disk[to].chain || !image_disk[from].chain)
        return SIO_FOREIGN;
    image_disk[to].chain = image_disk[from].chain;
    image_disk[to].attributes = image_disk[from].attributes;
    image_disk[from].chain = image_disk[from].attributes = 0;
    ++image_moves;
    return SIO_OK;
}

static int fixture_image_flush(void *opaque, const SEffect *e, SJDirection direction)
{
    (void)opaque;
    (void)e;
    (void)direction;
    return SIO_OK;
}

/* One fault before the guarded rename. The step makes no move and does
 * not acknowledge the effect, whether it holds or starts rollback. Then
 * the journal and checkpoint return to the state before the fault. */
static void image_fault_step(SRequest request, unsigned *disk_word, unsigned flip)
{
    static FakeSIO saved;
    static SWorkspace saved_workspace;
    SCheckpoint before = cp;
    unsigned moves = image_moves;

    saved = fake.s1;
    saved_workspace = workspace;
    *disk_word ^= flip;
    (void)sj_step(&ctx.journal, &workspace, &cp, 0, request, request == SJ_RECOVER ? recover : 0);
    CHECK(image_moves == moves && !(cp.phase == before.phase && cp.cursor != before.cursor));
    *disk_word ^= flip;
    fake.s1 = saved;
    workspace = saved_workspace;
    cp = before;
}

/* A move made but not acknowledged, then a changed endpoint at readback:
 * the step holds without saving. Everything returns to the state before. */
static void image_readback_fault(SRequest request, unsigned index, SJDirection direction,
                                 unsigned *disk_word, unsigned change)
{
    static FakeSIO saved;
    static SWorkspace saved_workspace;
    static ImageFile saved_disk[3];
    SCheckpoint before = cp;
    unsigned moves;

    saved = fake.s1;
    saved_workspace = workspace;
    memcpy(saved_disk, image_disk, sizeof(saved_disk));
    CHECK(fixture_image_rename(&fake, effect + index, direction) == SIO_OK);
    moves = image_moves;
    *disk_word += change;
    CHECK(sj_step(&ctx.journal, &workspace, &cp, 0, request, request == SJ_RECOVER ? recover : 0) ==
              SJ_PENDING && cp.sequence == before.sequence && cp.cursor == before.cursor &&
              image_moves == moves);
    memcpy(image_disk, saved_disk, sizeof(saved_disk));
    fake.s1 = saved;
    workspace = saved_workspace;
    cp = before;
}

/* The vacant destination slot moves, and for the incoming move the saved
 * old image changes, while the source and its descriptor still match. */
static void image_premutation_faults(SRequest request, unsigned index, SJDirection direction)
{
    const SEffect *e = effect + index;
    unsigned vacant = image_name_index(direction == SJ_FORWARD ? e->forward.object.field :
                                                                 e->forward.object.object);

    image_fault_step(request, &image_disk[vacant].slot, 256u);
    if (direction == SJ_FORWARD && index)
        image_fault_step(request, &image_disk[1].attributes, 2u);
}

static int fixture_image_stage(void *opaque, S2StageEdge edge, SJWord generation,
                                const SPlan *p, const SRecipe *r)
{
    (void)opaque;
    (void)edge;
    (void)generation;
    (void)p;
    (void)r;
    ++image_stage_edges;
    return SIO_OK;
}

static void image_effect(unsigned index, unsigned source, unsigned dest)
{
    static const char *const tags[] = {
        "SRC-BEFORE=", "DST-BEFORE=", "SRC-AFTER=", "DST-AFTER="
    };
    static const char chain[] =
        "0000000000000000000000000000000000000000000000000000000000000000"
        "1111111111111111111111111111111111111111111111111111111111111111";
    SEffect *e = effect + index;
    unsigned i, attributes = source == 2u ? 0x21u : 0x20u;
    unsigned cluster = source == 2u ? 4u : 3u;

    primitive(e, SP_FAT_RENAME, "image-publish", image_names[source]);
    e->forward.object.field = s2_text(image_names[dest]);
    e->forward.before = e->forward.after;
    e->forward.before.data.value.dword = attributes;
    memset(&e->forward.after, 0, sizeof(e->forward.after));
    e->inverse.object = e->forward.object;
    e->inverse.before = e->forward.after;
    e->inverse.after = e->forward.before;
    e->owner_before = e->owner_after;
    for (i = 0; i < 4u; ++i) {
        unsigned present = i == 0u || i == 3u;
        unsigned slot = i == 0u || i == 2u ? source : dest;
        char *line = image_descriptors[index][i];

        sprintf(line, "%s01%02X0100410200000002000000%02X00",
                tags[i], present, 32u * slot);
        if (present) {
            sprintf(line + strlen(line), "%02X01000000%02X000000%s",
                    attributes, cluster, chain);
        }
        image_dependencies[index][i] = s2_text(line);
    }
    e->dependencies = image_dependencies[index];
    e->dependency_count = 4u;
}

static void image_journal_cases(void)
{
    static const S2StageIO stage = { 0, fixture_image_stage, 0, 0, 0 };
    static SPlan plan;
    static SCommand command;
    static SSpan decoded_dependencies[8];
    unsigned present, index, peer, moves;
    int status;

    for (present = 0; present <= 1u; ++present) {
        fixture();
        fake.target.volume = s2_text("A");
        recipe.count = media.count = fake.manifest.rule_count = 1u + present;
        recipe.cleanup_count = media.cleanup_count = 0;
        recipe.handoffs = recipe.apply_command_count = 0;
        recipe.trial_command = 0;
        if (present) {
            image_effect(0, 0, 1);
            ts2_package(&io, &media, &fake.manifest);
            observed_caps = fake.manifest.flat_provider.capabilities;
        }
        image_effect(present, 2, 0);
        io.snapshot = fixture_image_snapshot;
        io.query = fixture_image_query;
        io.read_durable = fixture_image_read;
        io.rename = fixture_image_rename;
        io.flush = fixture_image_flush;
        io.image_cut = fixture_image_cut;
        io.stage = &stage;
        memset(image_disk, 0, sizeof(image_disk));
        image_disk[0].slot = 0;
        image_disk[1].slot = 32u;
        image_disk[2].slot = 64u;
        image_disk[0].chain = present ? 3u : 0u;
        image_disk[0].attributes = present ? 0x20u : 0;
        image_disk[2].chain = 4;
        image_disk[2].attributes = 0x21u;
        image_moves = image_stage_edges = 0;
        memset(&command, 0, sizeof(command));
        memset(&workspace, 0, sizeof(workspace));
        memset(&cp, 0, sizeof(cp));
        ctx.target = fake.target;
        ctx.entry = S_ENTRY_DOS_INST;
        ctx.store.dependencies = decoded_dependencies;
        ctx.store.dependency_capacity = sizeof(decoded_dependencies) / sizeof(decoded_dependencies[0]);
        ctx.journal.target_length = s2_target_key(&ctx.target, ctx.identity, sizeof(ctx.identity));
        fake.locked = ctx.locked = 1;
        status = s2_inventory(&io, &fake.target, &ctx.inventory);
        if (status == SIO_OK)
            status = s2_plan(&command, &ctx.inventory, &media, &recipe, &plan);
        CHECK(status == SP_OK);
        if (status != SP_OK)
            continue;
        if (present) {
            plan.pair_image = fake.manifest.flat_provider.image_hash;
            plan.pair_inf = media.pair9x->inf_hash;
        }
        ctx.proposed = &plan;
        status = s2_seal(&plan, &ctx.store, &recipe);
        CHECK(status == SIO_OK);
        if (status != SIO_OK)
            continue;
        memcpy(ctx.staged_bytes, ctx.store.bytes, (unsigned)recipe.length);
        cp.target_length = ctx.journal.target_length;
        memcpy(cp.target, ctx.identity, cp.target_length);
        CHECK(sj_save(&ctx.journal, &workspace, 0, &cp) == SJ_OK);
        status = sj_step(&ctx.journal, &workspace, &cp, &recipe, SJ_START, 0);
        if (status == SJ_OK && cp.phase == SJ_IDLE)
            status = sj_step(&ctx.journal, &workspace, &cp, &recipe, SJ_START, 0);
        CHECK(status == SJ_OK && cp.phase == SJ_APPLY);
        if (cp.phase != SJ_APPLY)
            continue;
        CHECK(sj_load(&ctx.journal, &workspace, &cp) == SJ_OK && workspace.bound_recipe &&
              ctx.bound_plan.effect_count == 1u + present &&
              !!ctx.bound_plan.pair_image.length == present);
        for (index = 0; index <= present; ++index) {
            CHECK(sj_step(&ctx.journal, &workspace, &cp, 0, SJ_CONTINUE, 0) == SJ_OK &&
                  (cp.flags & SJ_ACTIVE) && cp.cursor == index);
            image_premutation_faults(SJ_CONTINUE, index, SJ_FORWARD);
            peer = index == 0u && present ? 1u : 0u;
            image_readback_fault(SJ_CONTINUE, index, SJ_FORWARD, &image_disk[peer].chain, 1u);
            peer = image_name_index(effect[index].forward.object.object);
            image_readback_fault(SJ_CONTINUE, index, SJ_FORWARD, &image_disk[peer].slot, 256u);
            moves = image_moves;
            CHECK(sj_step(&ctx.journal, &workspace, &cp, 0, SJ_CONTINUE, 0) == SJ_OK &&
                  cp.cursor == index + 1u && image_moves == moves + 1u);
        }
        CHECK(sj_step(&ctx.journal, &workspace, &cp, 0, SJ_RECOVER, recover) == SJ_OK &&
              cp.phase == SJ_REVERSE);
        for (index = present + 1u; index; --index) {
            CHECK(cp.phase == SJ_REVERSE && cp.cursor == index);
            image_premutation_faults(SJ_RECOVER, index - 1u, SJ_INVERSE);
            peer = image_name_index(effect[index - 1u].forward.object.object);
            image_readback_fault(SJ_RECOVER, index - 1u, SJ_INVERSE, &image_disk[peer].attributes, 1u);
            peer = image_name_index(effect[index - 1u].forward.object.field);
            image_readback_fault(SJ_RECOVER, index - 1u, SJ_INVERSE, &image_disk[peer].slot, 256u);
            moves = image_moves;
            CHECK(sj_step(&ctx.journal, &workspace, &cp, 0, SJ_RECOVER, recover) == SJ_OK &&
                  cp.cursor == index - 1u && image_moves == moves + 1u);
        }
        CHECK(image_disk[0].chain == (present ? 3u : 0) &&
              image_disk[0].attributes == (present ? 0x20u : 0) &&
              !image_disk[1].chain && image_disk[2].chain == 4u &&
              image_disk[2].attributes == 0x21u);
    }
}

/* The generation namespace has a working view, which the live process
 * sees, and a durable view, which survives a crash. An edge that returns
 * OK has published its change. A cut edge leaves its change unpublished. */
typedef struct {
    int directory, ownership, retirement;
} StageNames;

typedef struct {
    StageNames working, durable;
    int cut;
    unsigned reserve_attempts, reserves, removals, retire_edges;
    SJWord crc, length;
} StageDisk;

static StageDisk stage_disk;
static int (*fixture_publish_base)(void *, SJWord, const void *, unsigned);
static int lose_stage_intent;

static int stage_publish_cut(void *opaque, SJWord generation, const void *data, unsigned n)
{
    int status = fixture_publish_base(opaque, generation, data, n);

    if (status == SIO_OK && lose_stage_intent) {
        lose_stage_intent = 0;
        return SIO_UNREADABLE;
    }
    return status;
}

static int fixture_stage_clearance(void *opaque, SJWord generation)
{
    static SCheckpoint selected;

    (void)opaque;
    if (!stage_disk.working.directory && !stage_disk.working.retirement)
        return SIO_MISSING;
    if (sj_load(&ctx.journal, &workspace, &selected) != SJ_OK ||
        !sj_peer_safe(&workspace, &selected))
        return SIO_FOREIGN;
    if (workspace.pair[0].generation == generation ||
        workspace.pair[1].generation == generation ||
        (workspace.bound_recipe &&
         (workspace.bound_recipe->parent_generation == generation ||
          workspace.bound_recipe->pre_run_generation == generation)))
        return SIO_FOREIGN;
    return stage_disk.working.ownership || stage_disk.working.retirement ? SIO_OK : SIO_FOREIGN;
}

static void stage_crash(void)
{
    stage_disk.working = stage_disk.durable;
    s2_fake_crash(&fake);
    prepare();
}

static int fixture_stage_edge(void *opaque, S2StageEdge edge, SJWord generation,
                               const SPlan *plan, const SRecipe *r)
{
    StageNames *names = &stage_disk.working;
    unsigned char *found = ctx.staged_bytes;
    SJWord length;
    int status;

    (void)opaque;
    (void)plan;
    if (edge >= S2_STAGE_RETIRE)
        ++stage_disk.retire_edges;
    if (edge == S2_STAGE_RESERVE) {
        ++stage_disk.reserve_attempts;
        if (names->directory || names->retirement)
            return SIO_FOREIGN;
        names->directory = 1;
        ++stage_disk.reserves;
    }
    if (edge == S2_STAGE_OWN)
        names->ownership = 1;
    if (edge == S2_STAGE_SEAL) {
        stage_disk.crc = r->crc;
        stage_disk.length = r->length;
    }
    if (edge == S2_STAGE_RETIRE)
        names->retirement = 1;
    if (edge == S2_STAGE_RECIPE) {
        status = journal.size(&fake, SJ_RECIPE, generation, &length);
        if (status != SIO_MISSING) {
            if (!names->retirement || status != SIO_OK || length != stage_disk.length ||
                length > ctx.staged_length ||
                journal.read(&fake, SJ_RECIPE, generation, 0, found, (unsigned)length) != SIO_OK ||
                sj_crc32(0, found, (unsigned)length) != stage_disk.crc ||
                journal.remove(&fake, SJ_RECIPE, generation) != SIO_OK ||
                journal.namespace_barrier(&fake) != SIO_OK ||
                journal.size(&fake, SJ_RECIPE, generation, &length) != SIO_MISSING)
                return SIO_FOREIGN;
            ++stage_disk.removals;
        }
    }
    if (edge == S2_STAGE_DROP_OWN)
        names->ownership = 0;
    if (edge == S2_STAGE_DROP_DIRECTORY) {
        if (!names->retirement || names->ownership)
            return SIO_FOREIGN;
        names->directory = 0;
    }
    if (edge == S2_STAGE_DROP_RETIRE) {
        if (names->directory)
            return SIO_FOREIGN;
        names->retirement = 0;
    }
    if (stage_disk.cut == (int)edge + 1) {
        stage_disk.cut = 0;
        return SIO_UNREADABLE;
    }
    stage_disk.durable = *names;
    return SIO_OK;
}

static int fixture_stage_copy(void *opaque, SJWord generation, const S2Path *inf,
                               const S2Reader *image, const S2Reader *text, const S2Reader *inv)
{
    (void)opaque;
    (void)generation;
    return inf->directory.length && image->length && text->length &&
           inv->status == SIO_OK ? SIO_OK : SIO_FOREIGN;
}

static int recipe_present(SJWord generation)
{
    unsigned i;

    for (i = 0; i < F2_RECIPES; ++i)
        if (fake.durable.recipe[i].length && fake.durable.recipe[i].generation == generation)
            return 1;
    return 0;
}

static void stage_ancestor_case(void)
{
    SRecipe ancestor = ctx.bound_recipe;
    SRecipe descendant = ancestor;
    unsigned char *readback = ctx.store.bytes;
    unsigned slot = cp.slot;
    unsigned char *bank = fake.s1.durable.bank[slot];
    unsigned char *selector = fake.s1.durable.selector[slot];
    unsigned edges, removals;
    StageNames names;
    SJWord crc;

    descendant.generation = 2u;
    descendant.parent_generation = descendant.pre_run_generation = ancestor.generation;
    descendant.parent_length = ancestor.length;
    descendant.parent_crc = ancestor.crc;
    ctx.store.bytes = ctx.staged_bytes;
    CHECK(s2_seal(&ctx.bound_plan, &ctx.store, &descendant) == SIO_OK);
    ctx.store.bytes = readback;
    fake.locked = ctx.locked = 1;
    CHECK(fixture_publish_base(&fake, descendant.generation, ctx.staged_bytes,
                               (unsigned)descendant.length) == SIO_OK);
    /* Keep one real pre-intent bank and replace the other's selected recipe
     * binding with a sealed descendant. Neither bank now names generation 1. */
    fake.s1.durable.size[1u - slot][0] = saved_journal.size[1u - slot][0];
    fake.s1.durable.size[1u - slot][1] = saved_journal.size[1u - slot][1];
    memcpy(fake.s1.durable.bank[1u - slot], saved_journal.bank[1u - slot], SJ_BANK_SIZE);
    memcpy(fake.s1.durable.selector[1u - slot], saved_journal.selector[1u - slot],
           SJ_SELECTOR_SIZE);
    fixture_le32(bank + 20, descendant.generation);
    fixture_le32(bank + 40, descendant.length);
    fixture_le32(bank + 44, descendant.crc);
    memset(bank + 28, 0, 4);
    crc = sj_crc32(0, bank, (unsigned)s2_get32(bank + 8));
    fixture_le32(bank + 28, crc);
    fixture_le32(selector + 20, crc);
    fixture_le32(selector + 28, sj_crc32(0, selector, 28));
    CHECK(fixture_stage_clearance(&fake, ancestor.generation) == SIO_FOREIGN &&
          workspace.pair[slot].generation == descendant.generation &&
          workspace.pair[1u - slot].generation == 0 &&
          workspace.bound_recipe &&
          workspace.bound_recipe->parent_generation == ancestor.generation);
    /* Retirement refuses a durable ancestor referenced by its descendant. */
    edges = stage_disk.retire_edges;
    removals = stage_disk.removals;
    names = stage_disk.durable;
    CHECK(s2_retire_generation(io.stage, ancestor.generation) == SIO_FOREIGN &&
          stage_disk.retire_edges == edges);
    fake.locked = ctx.locked = 0;
    s2_fake_crash(&fake);
    prepare();
    CHECK(start() != S_RESULT_DONE && stage_disk.retire_edges == edges &&
          stage_disk.removals == removals && names.directory && names.ownership &&
          stage_disk.durable.directory && stage_disk.durable.ownership &&
          !stage_disk.durable.retirement &&
          recipe_present(ancestor.generation) && recipe_present(descendant.generation));
}

static SJWord live_stage_generation;
static unsigned live_stage_checks;

static int live_stage_clearance(void *opaque, SJWord generation)
{
    int status = fixture_stage_clearance(opaque, generation);

    ++live_stage_checks;
    return status == SIO_OK && generation == live_stage_generation ? SIO_FOREIGN : status;
}

static void stage_journal_cases(void)
{
    static const S2StageIO stage = {
        0, fixture_stage_edge, fixture_stage_clearance, fixture_stage_copy, fixture_stage_copy
    };
    S2StageEdge edge;
    static S2StageIO live_stage;
    unsigned writes;

    fixture();
    memset(&stage_disk, 0, sizeof(stage_disk));
    ts2_package(&io, &media, &fake.manifest);
    observed_caps = fake.manifest.flat_provider.capabilities;
    fake.target.volume = s2_text("A");
    recipe.count = media.count = fake.manifest.rule_count = 1;
    recipe.cleanup_count = media.cleanup_count = 0;
    recipe.handoffs = recipe.apply_command_count = 0;
    image_effect(0, 0, 1);
    io.snapshot = fixture_image_snapshot;
    io.query = fixture_image_query;
    io.image_cut = fixture_image_cut;
    io.stage = &stage;
    CHECK(dispatch_raw("/BOOT:C: /YES", S_ENTRY_DOS_INST, 1) == S_RESULT_REFUSED &&
          dispatch.count && dispatch.actions[dispatch.count - 1u] == S_ACTION_START_WORKER &&
          !stage_disk.reserves && !fake.s1.writes);

    for (edge = S2_STAGE_DROP_DIRECTORY; edge <= S2_STAGE_DROP_RETIRE; ++edge) {
        fixture();
        memset(&stage_disk, 0, sizeof(stage_disk));
        ts2_package(&io, &media, &fake.manifest);
        io.stage = &stage;
        fixture_publish_base = io.publish;
        io.publish = stage_publish_cut;
        lose_stage_intent = 1;
        CHECK(start() != S_RESULT_DONE && cp.phase == SJ_IDLE &&
              stage_disk.reserves == 1u && fake.durable.recipe[0].length);
        saved_journal = fake.s1.durable;
        stage_crash();
        /* The durable idle checkpoint leaves generation 1 eligible for
         * staging, but a live reference still owns the staged generation. */
        live_stage = stage;
        live_stage.unreferenced = live_stage_clearance;
        io.stage = &live_stage;
        live_stage_generation = recipe.generation;
        live_stage_checks = 0;
        writes = fake.s1.writes;
        CHECK(start() == S_RESULT_PENDING && cp.phase == SJ_IDLE &&
              live_stage_checks == 1u && stage_disk.reserve_attempts == 1u &&
              !stage_disk.retire_edges &&
              !stage_disk.removals && stage_disk.reserves == 1u &&
              stage_disk.durable.directory && stage_disk.durable.ownership &&
              !stage_disk.durable.retirement && recipe_present(live_stage_generation) &&
              fake.s1.writes == writes);
        io.stage = &stage;
        fake.s1.unreadable[1u - cp.slot][0] = 1;
        CHECK(start() == S_RESULT_PENDING && !stage_disk.removals &&
              stage_disk.reserves == 1u && fake.durable.recipe[0].length);
        fake.s1.unreadable[1u - cp.slot][0] = 0;
        stage_disk.cut = (int)edge + 1;
        CHECK(start() == S_RESULT_PENDING && stage_disk.removals == 1u &&
              !stage_disk.working.directory && !stage_disk.working.ownership &&
              stage_disk.working.retirement == (edge == S2_STAGE_DROP_DIRECTORY) &&
              stage_disk.reserves == 1u && !fake.durable.recipe[0].length);
        /* The cut unlink is not durable: the directory, or the retirement
         * record, comes back after the crash and is retired again. */
        CHECK(stage_disk.durable.directory == (edge == S2_STAGE_DROP_DIRECTORY) &&
              stage_disk.durable.retirement && !stage_disk.durable.ownership);
        stage_crash();
        CHECK(stage_disk.working.retirement &&
              stage_disk.working.directory == (edge == S2_STAGE_DROP_DIRECTORY));
        CHECK(start() == S_RESULT_PENDING && cp.phase == SJ_APPLY &&
              stage_disk.reserves == 2u && stage_disk.removals == 1u &&
              stage_disk.durable.directory && stage_disk.durable.ownership &&
              !stage_disk.durable.retirement);
        if (edge == S2_STAGE_DROP_RETIRE && cp.phase == SJ_APPLY)
            stage_ancestor_case();
    }
}

#endif

#endif
#endif

int main(void)
{
#if defined(__DOS__)
    paint_stack();
#endif
#if !defined(__DOS__) || defined(S2_DOS_SUPPORT)
    s2_option_cases();
#endif
#if defined(S2_STACK_MUTANT)
    deepened_frame();
#else
#if !defined(__DOS__) || defined(S2_DOS_PAIR)
    failed += ts2pair();
    input_dispatch_cases();
    isolated_input_cases();
    pair_guard_cases();
    pair_dispatch_cases();
    owed_staged_pair_case();
    owed_verify_locked_refresh();
    owed_recover_locked_refresh();
#if defined(S2_DOS_PAIR)
    malformed_recipe_cases();
#endif
#if !defined(__DOS__)
    native_dispatch_cases();
    native_authority_cases();
    image_journal_cases();
    stage_journal_cases();
    owed_bridge_case();
    owed_no_bridge_case();
    owed_bridge_refresh_case();
    owed_locked_refresh_case();
    owed_native_reselection_case();
#endif
#endif
#if !defined(__DOS__) || defined(S2_DOS_TRANSACTION)
    command_cases();
    s2_transaction_cases();
#endif
#if !defined(__DOS__) || defined(S2_DOS_SUPPORT)
    s2_boot_cases();
#endif
#endif
#if defined(__DOS__)
    check_stack();
#endif
#if defined(__DOS__)
    printf("S2 fixtures completed %u\n", completed_fixtures);
    printf("S2 failed %u\n", failed);
#else
    printf("S2 checks %u, failed %u\n", tests, failed);
#endif
    return failed != 0;
}
