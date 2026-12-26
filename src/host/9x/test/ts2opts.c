#include "s2fixture.h"
#include <string.h>
#include "winapi.h"
#include "hostopt.h"
#include "fakes2.h"

#define CHECK(ok) s2_check((ok), __LINE__)

static struct wincb control;
struct wincb *cb = &control;

static S2Policy policy;
static S2Edit edit;
static S2OptionEdits options, planner_options;
static S2Inventory inventory;
static S2OptionSources sources;
static S2Resources resources;
static S2Bar bar;
static SEffect registry, ini;
static SPlan plan;
static SManifest manifest;
static S2Media media;
static SEffect effects[4];
static S2DeviceCheck check;
static SCommand command;
static SRecipe recipe;


static S2Bits host(SSpan value, unsigned limit)
{
    char text[S2_INI_MAX + 1u];
    S2Bits bits;
    unsigned n = value.length < limit ? value.length : limit;

    if (n)
        memcpy(text, value.bytes, n);
    text[n] = 0;
    cb->opts = cb->opts2 = 0;
    hostopt_parse(text);
    bits.opts = cb->opts;
    bits.opts2 = cb->opts2;
    return bits;
}

static int device(const char *inherited, const char *tail)
{
    return s2_device_options(s2_text(inherited), s2_text(tail), &policy, &edit);
}

static void differential(const char *before, const char *extra, S2Bits expected)
{
    S2Bits actual;
    int status = device(before, extra);

    CHECK(status == SP_OK);
    if (status != SP_OK)
        return;
    actual = host(edit.after, S2_DEVICE_MAX);
    CHECK(actual.opts == expected.opts && actual.opts2 == expected.opts2);
    CHECK(actual.opts == edit.bits.opts && actual.opts2 == edit.bits.opts2);
    CHECK(s2_equal(edit.before, s2_text(before)));
}

static int module(void *context, SSpan name)
{
    (void)context;
    return s2_equal(name, s2_text("ONE.MOD")) ||
           s2_equal(name, s2_text("TWO-2.MOD"));
}

static void device_cases(void)
{
    static char limit[257];
    static const char tag[] = " /S2GEN:89ABCDEF01234567";
    static const char old[] = " /D /S2GEN:89ABCDEF01234566";
    SSpan collision;
    S2Bits expected;
    unsigned n;

    memset(&policy, 0, sizeof(policy));
    policy.i2c = 1;
    policy.relocation = S2_MOVE_NORMAL;
    policy.device_writable = 1;
    policy.module = module;
    expected.opts = OPT_COM1 | OPT_SCREEN | OPT_DEBUG;
    expected.opts2 = OPT2_NOTP | OPT2_NOPS2 | OPT2_NOSMB;
    differential(" -nOi2c:value, /cOm1\tS,-NotP", "/nops2 /nosmb D", expected);
    expected.opts = OPT_COM1;
    expected.opts2 = 0;
    differential(" /abcdefghijklmnopqrstuvw-nOi2c", ",-com1", expected);
    differential(" /abcdefghijklmnopqrstuvw-nOi2c:12345678901234567COM1",
                 "", expected);
    expected.opts = OPT_NOKBC;
    differential(" -nokbc:value /M:one,two-2", "", expected);
    CHECK(device(" /M:../BAD", "") == SP_PREREQUISITE);
    expected.opts = 0;
    differential(" /M:one", "/NOI2C", expected);
    CHECK(device(" /M:one,/NOI2C,TWO-2", "") == SP_PREREQUISITE);
    policy.nokbc = S_DESELECTED;
    differential(" -nokbc:value /M:one", "", expected);
    policy.nokbc = S_SELECTED;
    expected.opts = OPT_NOKBC;
    differential(" /M:one", "", expected);
    policy.nokbc = S_OMITTED;
    CHECK(device(" /NORELOC", "") == SP_PREREQUISITE);
    CHECK(device(" /ALL4G", "") == SP_PREREQUISITE);
    policy.relocation = S2_MOVE_ALL;
    expected.opts = 0;
    expected.opts2 = OPT2_ALL4G;
    differential("", "", expected);
    policy.i2c = 0;
    policy.relocation = S2_MOVE_OFF;
    expected.opts = OPT_NOI2C;
    expected.opts2 = OPT2_NORELOC;
    differential(" /Q /NOVXD /V", "", expected);
    CHECK(s2_equal(edit.after, s2_text(" /Q /NOVXD /V /NOI2C /NORELOC")));
    CHECK(device("", "-all4g:yes") == SP_PREREQUISITE);
    policy.device_writable = 0;
    CHECK(device(" /NOI2C", "") == SP_OWNER);
    differential(" /NOI2C /NORELOC", "", expected);
    policy.device_writable = 1;
    policy.i2c = 1;
    policy.relocation = S2_MOVE_NORMAL;
    expected.opts = expected.opts2 = 0;
    differential(" /NOI2C:value/Q", "", expected);
    CHECK(s2_equal(edit.after, s2_text(" /Q")));
    differential(" /NOI2C:value/NOVXD/V", "", expected);
    CHECK(s2_equal(edit.after, s2_text(" /NOVXD/V")));
    /* The loader ends the driver path at a byte up to space or at '/'.
     * Any other first tail byte gets the separator in the derived tail. */
    expected.opts = OPT_DEBUG;
    differential("", "-D", expected);
    CHECK(s2_equal(edit.after, s2_text(" -D")));
    differential("", "D", expected);
    CHECK(s2_equal(edit.after, s2_text(" D")));
    differential("", ",D", expected);
    CHECK(s2_equal(edit.after, s2_text(" ,D")));
    differential("", "/D", expected);
    CHECK(s2_equal(edit.after, s2_text("/D")));
    differential("", "\t-D", expected);
    CHECK(s2_equal(edit.after, s2_text("\t-D")));
    differential("/NOI2C,D", "", expected);
    CHECK(s2_equal(edit.after, s2_text(" ,D")));
    expected.opts = 0;
    CHECK(device(" /NOI2C:12345678901234567-Q", "") == SP_PREREQUISITE);
    memset(limit, ' ', sizeof(limit));
    for (n = 94; n <= 96; ++n) {
        memcpy(limit + n - 2, "/D", 2);
        limit[n] = 0;
        if (n <= 95) {
            expected.opts = OPT_DEBUG;
            differential(limit, "", expected);
        } else {
            CHECK(device(limit, "") == SP_PREREQUISITE);
        }
        memset(limit + n - 2, ' ', 3);
    }
    memcpy(limit + 100, "/M:ONE", 7);
    expected.opts = 0;
    differential(limit, "", expected);
    memcpy(limit + 249, "/M:ONE", 7);
    memset(limit + 100, ' ', 7);
    CHECK(device(limit, "") == SP_PREREQUISITE);

    policy.installation = 0x89abcdefUL;
    policy.generation = 0x01234567UL;
    policy.tokens_complete = 1;
    CHECK(device("", "") == SP_OK && s2_equal(edit.after, s2_text(tag)));
    CHECK(device("", " -s2gen:89abcdef01234567") == SP_OWNER);
    CHECK(device(" /M:ONE/S2GEN:89ABCDEF01234567", "") == SP_OWNER);
    CHECK(device(" /abcdefghijklmnopqrstuvwS2GEN:0123456789ABCDEF", "") == SP_OWNER);
    collision = s2_text(tag);
    policy.tokens = &collision;
    policy.token_count = 1;
    CHECK(device("", "") == SP_OWNER);
    collision = s2_text(" /S2GEN:89ABCDEF01234566");
    policy.previous_tag = collision;
    CHECK(device(old, "") == SP_OK);
    CHECK(s2_equal(edit.before, s2_text(old)));
    CHECK(s2_equal(edit.after, s2_text(" /D /S2GEN:89ABCDEF01234567")));
    CHECK(device(old, "/S2GEN:89ABCDEF01234566") == SP_OWNER);
    CHECK(device("", "") == SP_OWNER);
    policy.installation = policy.generation = 0;
    CHECK(device(old, "") == SP_OK && s2_equal(edit.after, s2_text(old)));
    policy.installation = 0x89abcdefUL;
    policy.generation = 0x01234567UL;
    policy.previous_tag = s2_text("");
    memset(limit, ' ', sizeof(limit));
    memcpy(limit + 65, "/M:ONE", 7);
    CHECK(device(limit, "") == SP_OK && edit.after.length == 95);
    limit[71] = ' ';
    limit[72] = 0;
    CHECK(device(limit, "") == SP_PREREQUISITE);
    S2_COMPLETE("device_cases");
}

static int win_options(void)
{
    memset(&plan, 0, sizeof(plan));
    plan.operation = S_UPGRADE;
    return s2_9x_options(&inventory, &policy, &plan);
}

static void source_effect(SEffect *e, SKind kind, const char *object,
                          const char *field, SValueType type)
{
    memset(e, 0, sizeof(*e));
    e->forward.object.kind = kind;
    e->forward.object.object = s2_text(object);
    e->forward.object.field = s2_text(field);
    e->forward.before.presence = SP_PRESENT;
    e->forward.before.data.value.type = type;
    e->first_original = s2_text("original");
    e->pre_run = s2_text("pre-run");
    e->owner_before = e->owner_after = s2_text("platform");
}

static void windows_cases(void)
{
    static char reg[128];
    SState *r;
    const SEffect *effect;
    const SState *after;
    unsigned n;

    memset(&policy, 0, sizeof(policy));
    memset(&sources, 0, sizeof(sources));
    policy.i2c = 1;
    policy.relocation = S2_MOVE_NORMAL;
    policy.options = &options;
    inventory.target.family = S2_9X;
    inventory.options = &sources;
    sources.registry.known = sources.ini.known = 1;
    sources.coexist_known = S2_COEXIST_ALL;
    sources.registry.effect = &registry;
    sources.ini.effect = &ini;
    sources.standalone = S2_LOAD_PNP;
    source_effect(&registry, SP_9X_VALUE, "PLATDRV", "Options", SP_STRING);
    source_effect(&ini, SP_FLAT_INI, "SYSTEM.INI", "PLATDRV\\Options", SP_BINARY);
    r = &registry.forward.before;
    ini.forward.before.data.value.data = s2_text("/NOI2C");
    memset(reg, ' ', sizeof(reg));
    memcpy(reg, "/D", 2);
    r->data.value.data.bytes = reg;
    for (n = 126; n <= 128; ++n) {
        r->data.value.data.length = n;
        reg[n - 1] = 0;
        CHECK(win_options() == (n <= 127 ? SP_OK : SP_OWNER));
        reg[n - 1] = ' ';
    }
    r->data.value.type = SP_BINARY;
    r->data.value.data.length = 126;
    CHECK(win_options() == SP_OWNER);
    r->data.value.type = SP_STRING;
    r->data.value.data.length = 1;
    reg[0] = 0;
    CHECK(win_options() == SP_OWNER);
    r->presence = SP_ABSENT;
    CHECK(win_options() == SP_OWNER);
    sources.ini.writable = 1;
    CHECK(win_options() == SP_OK && plan.effect_count == 1);
    if (plan.effect_count == 1) {
        effect = plan.effects;
        CHECK(s2_state_equal(&effect->inverse.after, &ini.forward.before));
        CHECK(s2_state_equal(&effect->inverse.before, &effect->forward.after));
    }
    r->presence = SP_PRESENT;
    r->data.value.data = s2_text(" /nOi2c:1 /D");
    ++r->data.value.data.length;
    sources.registry.writable = 1;
    sources.ini.writable = 0;
    CHECK(win_options() == SP_OK && plan.effect_count == 1);
    if (plan.effect_count == 1) {
        effect = plan.effects;
        after = &effect->forward.after;
        CHECK(after->data.value.type == SP_STRING);
        CHECK(after->data.value.data.length == 5 &&
              !memcmp(after->data.value.data.bytes, "  /D", 5));
        CHECK(s2_state_equal(&effect->inverse.after, r));
    }
    r->data.value.data = s2_text("/NOI2C");
    ++r->data.value.data.length;
    CHECK(win_options() == SP_OK && plan.effect_count == 1);
    if (plan.effect_count == 1) {
        after = &plan.effects[0].forward.after;
        CHECK(after->data.value.data.length == 2u &&
              !memcmp(after->data.value.data.bytes, " ", 2u));
    }
    policy.smbus = 1;
    r->data.value.data = s2_text("/NOSMB");
    CHECK(win_options() == SP_OWNER);
    policy.smbus = 0;
    r->data.value.data = s2_text(" /nOi2c:1 /D");
    ++r->data.value.data.length;
    sources.standalone |= S2_LOAD_DEFERRED;
    CHECK(win_options() == SP_OWNER);
    sources.ini.writable = 1;
    CHECK(win_options() == SP_OK && plan.effect_count == 2);
    sources.standalone |= S2_LOAD_CACHED;
    sources.cached_ini = s2_text("/NOI2C");
    CHECK(win_options() == SP_OWNER);
    sources.cached_ini = s2_text("/D");
    CHECK(win_options() == SP_OK);
    sources.resident = S2_LOAD_DEFERRED;
    sources.resident_bits.opts = OPT_NOI2C;
    CHECK(win_options() == SP_PREREQUISITE && plan.effect_count == 0);
    sources.resident_bits.opts = 0;
    for (n = S2_WINMOUSE; n <= S2_WINUSB_VXD; n <<= 1) {
        sources.coexist_present = n;
        CHECK(win_options() == SP_OWNER);
    }
    sources.coexist_present = 0;
    sources.coexist_known &= ~S2_WINUSB_DOS;
    CHECK(win_options() == SP_OWNER);
    sources.coexist_known = S2_COEXIST_ALL;

    sources.standalone = S2_LOAD_LATE;
    sources.resident = 0;
    policy.i2c = 0;
    policy.relocation = S2_MOVE_OFF;
    r->data.value.data.bytes = reg;
    memset(reg, ' ', sizeof(reg));
    reg[126] = 0;
    r->data.value.data.length = 127;
    CHECK(win_options() == SP_PREREQUISITE);
    reg[0] = 0;
    r->data.value.data.length = 1;
    CHECK(win_options() == SP_OK && plan.effect_count == 1);
    if (plan.effect_count == 1)
        CHECK(s2_state_equal(&plan.effects[0].inverse.after, r));
    r->presence = SP_ABSENT;
    CHECK(win_options() == SP_OK && plan.effect_count == 1);
    if (plan.effect_count == 1) {
        effect = plan.effects;
        CHECK(effect->inverse.after.presence == SP_ABSENT);
        CHECK(effect->forward.after.data.value.type == SP_STRING);
    }
    S2_COMPLETE("windows_cases");
}

static void deferred_creation(void)
{
    const SEffect *e;
    SSpan terminated = s2_text(" /NOI2C");

    ++terminated.length;
    sources.standalone = S2_LOAD_DEFERRED;
    sources.ini.writable = 0;
    ini.forward.before.data.value.data = s2_text("");
    sources.registry.writable = 1;
    registry.forward.before.presence = SP_ABSENT;
    policy.relocation = S2_MOVE_NORMAL;
    CHECK(win_options() == SP_OK && plan.effect_count == 1);
    if (plan.effect_count == 1) {
        e = plan.effects;
        CHECK(e->forward.after.data.value.type == SP_STRING &&
              e->inverse.after.presence == SP_ABSENT &&
              s2_equal(e->forward.after.data.value.data,
                       terminated));
    }
    sources.standalone |= S2_LOAD_PNP;
    CHECK(win_options() == SP_OK && plan.effect_count == 1);
    S2_COMPLETE("deferred_creation");
}

typedef struct {
    SU32 bar;
    unsigned reads, writes;
} DetectBus;

static int pci_bar_access(void *opaque, const S2PciBar *bar, unsigned offset,
                          int write, SU32 *value)
{
    DetectBus *bus = opaque;

    CHECK(bar->bus == 1 && bar->device == 31 && bar->function == 2 &&
          bar->bar == 3 && offset == 0x1cu);
    if (write) {
        ++bus->writes;
        bus->bar = *value;
    } else {
        ++bus->reads;
        *value = bus->bar;
    }
    return SIO_OK;
}

static int detect_snapshot(void *opaque, const S2Target *target, S2Inventory *inv)
{
    static const S2PciBar observed = { 1, 31, 2, 3 };

    (void)opaque;
    (void)target;
    inv->pci_bar = &observed;
    resources.read_only = 1;
    inv->resources = &resources;
    return SIO_OK;
}

static void detection_case(void)
{
    DetectBus bus;
    S2IO io;
    S2Target target;

    memset(&io, 0, sizeof(io));
    memset(&target, 0, sizeof(target));
    memset(&bus, 0, sizeof(bus));
    bus.bar = 0xe0000000UL;
    io.ctx = &bus;
    io.snapshot = detect_snapshot;
    io.pci_config = pci_bar_access;
    bar.original_low = 0x12340000UL;
    CHECK(s2_inventory(&io, &target, &inventory) == SIO_OK &&
          inventory.resources == &resources && inventory.resources->read_only);
    CHECK(bus.reads == 1 && bus.writes == 0 &&
          bus.bar == 0xe0000000UL && inventory.live_bar == bus.bar &&
          bar.original_low == 0x12340000UL);
    S2_COMPLETE("detection_case");
}

static void mover_cases(void)
{
    SCommand cmd;
    S2Move move;

    memset(&cmd, 0, sizeof(cmd));
    memset(&resources, 0, sizeof(resources));
    memset(&bar, 0, sizeof(bar));
    inventory.target.family = S2_DOS;
    inventory.target.profile = s2_text("main");
    inventory.resources = &resources;
    resources.read_only = 1;
    resources.dos.known = resources.dos.owned = resources.dos.resources_complete = 1;
    resources.dos.bars = &bar;
    resources.dos.count = 1;
    cmd.pcireloc = S_SELECTED;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_PREREQUISITE);
    bar.profile = inventory.target.profile;
    bar.device = s2_text("PCI:00:1F.0");
    bar.original = S2_ORIGINAL_RESOURCES;
    bar.scopes = 1u << S2_MOVE_NORMAL;
    bar.size = bar.alignment = 0x10000UL;
    bar.free_window = bar.scopes;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_OK &&
          move.dos == S2_MOVE_NORMAL);
    bar.alignment = 0x8000UL;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_PREREQUISITE);
    bar.alignment = bar.size;
    bar.original_low = 0xe0000000UL;
    bar.original = S2_ORIGINAL_UNKNOWN;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_PREREQUISITE);
    bar.original = S2_ORIGINAL_RESOURCES;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_OK &&
          move.dos == S2_MOVE_NORMAL);
    bar.free_window = 0;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_PREREQUISITE);
    bar.free_window = bar.scopes;
    cmd.pcireloc = S_OMITTED;
    resources.i2c_controller = 1;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_OK &&
          move.dos == S2_MOVE_OFF && !move.i2c_default && !move.smbus_default);
    resources.i2c_device = resources.smbus_host = 1;
    bar.original_high = 1;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_OK &&
          move.dos == S2_MOVE_NORMAL && move.i2c_default && !move.smbus_default);
    bar.profile = s2_text("foreign");
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_OK && move.dos == S2_MOVE_OFF);
    bar.profile = inventory.target.profile;
    resources.mode = S2_REPAIR;
    resources.dos.recorded = S2_MOVE_NORMAL;
    resources.dos.dependency = S2_UNCERTAIN;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_PREREQUISITE);
    resources.dos.dependency = S2_INDEPENDENT;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_OK &&
          move.dos == S2_MOVE_NORMAL);
    resources.dos.effective = S2_MOVE_NORMAL;
    resources.dos.dependency = S2_UNCERTAIN;
    cmd.pcireloc = S_DESELECTED;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_PREREQUISITE);
    cmd.pcireloc = S_OMITTED;
    resources.mode = S2_ADOPT;
    bar.original = S2_ORIGINAL_MOVE_LOG;
    bar.free_window = 0;
    bar.unchanged_move = bar.scopes;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_OK &&
          move.dos == S2_MOVE_NORMAL);
    resources.read_only = 0;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_PREREQUISITE);
    resources.read_only = 1;
    inventory.target.family = S2_MIXED;
    inventory.facts.eligible_dos_profile = 1;
    resources.win4g.known = 1;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_OK &&
          move.dos == S2_MOVE_NORMAL && move.win4g == S2_MOVE_OFF);
    resources.me = 1;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_PREREQUISITE);
    inventory.target.family = S2_9X;
    CHECK(s2_mover(&inventory, &cmd, &move) == SP_OK &&
          move.dos == S2_MOVE_OFF && move.win4g == S2_MOVE_OFF);
    S2_COMPLETE("mover_cases");
}

static void media_fixture(S2Family family)
{
    memset(&inventory, 0, sizeof(inventory));
    memset(&command, 0, sizeof(command));
    memset(&manifest, 0, sizeof(manifest));
    memset(&media, 0, sizeof(media));
    memset(&policy, 0, sizeof(policy));
    memset(&resources, 0, sizeof(resources));
    memset(&recipe, 0, sizeof(recipe));
    recipe.generation = 1;
    recipe.operation = S_INSTALL + 1u;
    inventory.option_workspace = &planner_options;
    inventory.target.family = family;
    inventory.target.drive = 'C';
    inventory.target.volume = s2_text("disk");
    inventory.target.profile = s2_text("main");
    inventory.observed.identity = inventory.observed.rights =
        inventory.observed.space = inventory.observed.filesystem =
        inventory.observed.boot = s2_text("observed");
    manifest.identity = s2_text("manifest");
    manifest.source = s2_text("source");
    inventory.manifest = media.manifest = &manifest;
    media.effects = effects;
    media.count = 1;
    policy.i2c = 1;
    policy.device_writable = 1;
    policy.relocation = S2_MOVE_NORMAL;
    policy.options = &options;
}

static void media_effect(SEffect *e, SKind kind, const char *rule,
                         const char *object, const char *field,
                         const char *before, const char *after)
{
    source_effect(e, kind, object, field, SP_BINARY);
    e->rule = s2_text(rule);
    e->forward.before.data.value.data = s2_text(before);
    e->forward.after = e->forward.before;
    e->forward.after.data.value.data = s2_text(after);
    e->inverse.object = e->forward.object;
    e->inverse.before = e->forward.after;
    e->inverse.after = e->forward.before;
}

static void dos_media(const char *before, const char *after)
{
    media_effect(effects, SP_DOS_STARTUP, "dos-startup", "CONFIG.SYS", "",
                 before, after);
}

static char extra_path[100];

/* Builds "C:\" + 8-byte directories + "\PLATDRV.SYS", length bytes long. */
static void long_path(char *out, unsigned length)
{
    unsigned i, dirs = length - 15u;

    memcpy(out, "C:\\", 3u);
    for (i = 0; i < dirs; ++i)
        out[3u + i] = (char)(i % 9u == 8u ? '\\' : 'A' + (char)(i % 9u));
    strcpy(out + 3u + dirs, "\\PLATDRV.SYS");
}

static void fd_media(const char *before, const char *after)
{
    dos_media(before, after);
    effects[0].forward.object.object = s2_text("FDCONFIG.SYS");
    effects[0].inverse.object = effects[0].forward.object;
}

static int dos_image(void *opaque, const SPlan *proposed, SSpan path,
                      int after, SSpan *image)
{
    (void)opaque;
    (void)proposed;
    if (extra_path[0] && s2_equal(path, s2_text(extra_path))) {
        *image = s2_text("old-image");
        return 1;
    }
    if (!s2_equal(path, s2_text("C:\\PLATDRV.SYS")) &&
        !s2_equal(path, s2_text("C:\\TRIAL\\PLATDRV.SYS")))
        return 0;
    *image = s2_text(path.length == sizeof("C:\\PLATDRV.SYS") - 1u ?
                     "old-image" : (after ? "new-image" : "absent"));
    return 1;
}

static void loader(SBootLine *line, const char *choice, const char *block,
                   const char *path, const char *image, const char *tail)
{
    line->choice = s2_text(choice);
    line->block = s2_text(block);
    line->path = s2_text(path);
    line->image = s2_text(image);
    line->tail = s2_text(tail);
}

static int admit(void)
{
    recipe.operation = (unsigned)command.operation + 1u;
    return s2_plan(&command, &inventory, &media, &recipe, &plan);
}

static void dos_plan_cases(void)
{
    static char late[160];
    static const char token[] = " /S2GEN:89ABCDEF01234567";
    static const char tagged[] = "DEVICE=C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n";
    static const char old[] = "DEVICE=C:\\PLATDRV.SYS /NOI2C\r\n";
    unsigned prefix;

    media_fixture(S2_DOS);
    memset(&check, 0, sizeof(check));
    check.policy = &policy;
    check.edit = &edit;
    check.image = dos_image;
    check.current = &effects[0].forward.before;
    inventory.device = &check;
    command.i2c = S_SELECTED;
    check.inherited = s2_text(" /NOI2C");
    check.before.count = check.after.count = 1;
    loader(check.before.line, "main", "", "C:\\PLATDRV.SYS", "old-image", " /NOI2C");
    check.after.line[0] = check.before.line[0];

    dos_media(old, old);
    CHECK(admit() == SP_SCHEMA); /* No generation identity on a new trial. */
    policy.installation = 0x89abcdefUL;
    recipe.generation = policy.generation = 0x01234567UL;
    policy.tokens_complete = 1;
    check.after.line[0].tail = s2_text("  /S2GEN:89ABCDEF01234567");
    dos_media(old, "DEVICE=C:\\PLATDRV.SYS  /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_OK);
    check.before.line[0].tail = check.inherited = s2_text("/NOI2C");
    check.after.line[0].tail = s2_text(token);
    dos_media("DEVICE=C:\\PLATDRV.SYS/NOI2C\r\n", tagged);
    CHECK(admit() == SP_OK);
    /* A tab ends the path and stays in the owned tail. Other control
     * bytes also end the path but the core cannot read them as options. */
    check.before.line[0].tail = check.inherited = s2_text("\t/D");
    check.after.line[0].tail = s2_text("\t/D /S2GEN:89ABCDEF01234567");
    dos_media("DEVICE=C:\\PLATDRV.SYS\t/D\r\n",
              "DEVICE=C:\\PLATDRV.SYS\t/D /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_OK);
    check.before.line[0].tail = check.inherited = s2_text("\v/D");
    check.after.line[0].tail = s2_text("\v/D /S2GEN:89ABCDEF01234567");
    dos_media("DEVICE=C:\\PLATDRV.SYS\v/D\r\n",
              "DEVICE=C:\\PLATDRV.SYS\v/D /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    check.before.line[0].tail = s2_text(" /NOKBC");
    check.inherited = s2_text("");
    dos_media("DEVICE=C:\\PLATDRV.SYS /NOKBC\r\n", tagged);
    CHECK(admit() == SP_SCHEMA);
    /* The inherited tail must be the replaced line's exact tail. */
    policy.module = module;
    check.before.line[0].tail = check.inherited = s2_text(" /M:ONE /NOKBC");
    check.after.line[0].tail = s2_text(" /M:ONE /NOKBC /S2GEN:89ABCDEF01234567");
    dos_media("DEVICE=C:\\PLATDRV.SYS /M:ONE /NOKBC\r\n",
              "DEVICE=C:\\PLATDRV.SYS /M:ONE /NOKBC /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_OK);
    check.inherited = s2_text("");
    check.after.line[0].tail = s2_text(token);
    dos_media("DEVICE=C:\\PLATDRV.SYS /M:ONE /NOKBC\r\n", tagged);
    CHECK(admit() == SP_SCHEMA);
    check.inherited = s2_text(" /D");
    check.after.line[0].tail = s2_text(" /D /S2GEN:89ABCDEF01234567");
    dos_media("DEVICE=C:\\PLATDRV.SYS /M:ONE /NOKBC\r\n",
              "DEVICE=C:\\PLATDRV.SYS /D /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    policy.module = NULL;
    check.before.line[0].tail = s2_text(" /NOKBC");
    check.inherited = s2_text("");
    check.after.line[0].tail = s2_text(token);
    check.before.line[0].tail = s2_text("");
    command.device_tail = s2_text("/D");
    check.after.line[0].tail = s2_text("/D /S2GEN:89ABCDEF01234567");
    dos_media("DEVICE=C:\\PLATDRV.SYS\r\n",
              "DEVICE=C:\\PLATDRV.SYS/D /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_OK);
    command.device_tail = s2_text("-D");
    check.after.line[0].tail = s2_text(" -D /S2GEN:89ABCDEF01234567");
    dos_media("DEVICE=C:\\PLATDRV.SYS\r\n",
              "DEVICE=C:\\PLATDRV.SYS -D /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_OK);
    check.after.line[0].tail = s2_text("-D /S2GEN:89ABCDEF01234567");
    dos_media("DEVICE=C:\\PLATDRV.SYS\r\n",
              "DEVICE=C:\\PLATDRV.SYS-D /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    command.device_tail = s2_text("");
    check.after.line[0].tail = s2_text(token);
    dos_media("REM empty\r\n", tagged);
    CHECK(admit() == SP_SCHEMA);
    check.before.count = 0;
    CHECK(admit() == SP_OK);
    check.inherited = s2_text("/D");
    check.after.line[0].tail = s2_text("/D /S2GEN:89ABCDEF01234567");
    dos_media("REM empty\r\n", "DEVICE=C:\\PLATDRV.SYS/D /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    check.inherited = s2_text("");
    check.after.line[0].tail = s2_text(token);
    dos_media("REM empty\r\n",
              "DEVICE=\"C:\\PLATDRV.SYS\" /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("REM empty\r\n", tagged);
    effects[0].forward.object.object = s2_text("FDCONFIG.SYS");
    effects[0].inverse.object = effects[0].forward.object;
    CHECK(admit() == SP_SCHEMA);
    check.startup = s2_text("FDCONFIG.SYS");
    CHECK(admit() == SP_OK);
    check.startup = s2_text("");

    /* The loader copies at most 80 path bytes; a longer path would
     * leave its rest at the start of the option tail. */
    effects[0].forward.object.object = s2_text("CONFIG.SYS");
    effects[0].inverse.object = effects[0].forward.object;
    for (prefix = 79; prefix <= 82; ++prefix) {
        long_path(extra_path, prefix);
        check.after.line[0].path = s2_text(extra_path);
        /* Written without its drive, an 82-byte record path is 80 bytes. */
        strcpy(late, "DEVICE=");
        strcat(late, extra_path + (prefix == 82u ? 2u : 0u));
        strcat(late, token);
        strcat(late, "\r\n");
        dos_media("REM empty\r\n", late);
        CHECK(admit() == (prefix != 81u ? SP_OK : SP_SCHEMA));
    }
    strcpy(late, "DEVICE=");
    strcat(late, extra_path);
    strcat(late, token);
    strcat(late, "\r\n");
    dos_media("REM empty\r\n", late);
    CHECK(admit() == SP_SCHEMA);
    /* DOS file names may hold an apostrophe; a plus sign is not legal. */
    strcpy(extra_path, "C:\\O'BRIEN\\PLATDRV.SYS");
    check.after.line[0].path = s2_text(extra_path);
    dos_media("DEVICE=C:\\O'BRIEN\\OTHER.SYS\r\n",
              "DEVICE=C:\\O'BRIEN\\OTHER.SYS\r\n"
              "DEVICE=C:\\O'BRIEN\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_OK);
    strcpy(extra_path, "C:\\A+B\\PLATDRV.SYS");
    check.after.line[0].path = s2_text(extra_path);
    dos_media("REM empty\r\n", "DEVICE=C:\\A+B\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    extra_path[0] = 0;
    check.after.line[0].path = s2_text("C:\\PLATDRV.SYS");

    /* DEVICEHIGH forms of the DOS 6.22 help: MemMaker writes the /L and /S
     * switches before '='; MS-DOS 5 wrote SIZE=hex before the path. */
#define S2_TAGGED "DEVICE=C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n"
    dos_media("DEVICEHIGH /L:2,12048 =C:\\DOS\\SETVER.EXE\r\n",
              "DEVICEHIGH /L:2,12048 =C:\\DOS\\SETVER.EXE\r\n" S2_TAGGED);
    CHECK(admit() == SP_OK);
    dos_media("devicehigh /l:1,4096;2 /s=C:\\DOS\\EMM.SYS\r\n",
              "devicehigh /l:1,4096;2 /s=C:\\DOS\\EMM.SYS\r\n" S2_TAGGED);
    CHECK(admit() == SP_OK);
    dos_media("DEVICEHIGH SIZE=1A0 C:\\DOS\\ANSI.SYS\r\n",
              "DEVICEHIGH SIZE=1A0 C:\\DOS\\ANSI.SYS\r\n" S2_TAGGED);
    CHECK(admit() == SP_OK);
    /* A form outside the documented syntax is refused only when it could
     * name the driver or WINUSB.SYS. */
    dos_media("DEVICEHIGH C:\\DOS\\ANSI.SYS\r\n",
              "DEVICEHIGH C:\\DOS\\ANSI.SYS\r\n" S2_TAGGED);
    CHECK(admit() == SP_OK);
    dos_media("DEVICEHIGH /X =C:\\DOS\\ANSI.SYS\r\n",
              "DEVICEHIGH /X =C:\\DOS\\ANSI.SYS\r\n" S2_TAGGED);
    CHECK(admit() == SP_OK);
    dos_media("DEVICEHIGH C:\\WINUSB\\WINUSB.SYS\r\n",
              "DEVICEHIGH C:\\WINUSB\\WINUSB.SYS\r\n" S2_TAGGED);
    CHECK(admit() == SP_SCHEMA);
    /* The driver itself in each load-high form, with its exact tail. */
    dos_media("REM empty\r\n",
              "DEVICEHIGH /L:1,9000;2,500 /S =C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_OK);
    dos_media("REM empty\r\n",
              "DEVICEHIGH /L:1 =C:\\PLATDRV.SYS /D /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("REM empty\r\n",
              "DEVICEHIGH=/L:2 C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_OK);
    dos_media("REM empty\r\n",
              "DEVICEHIGH SIZE=2a0 C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_OK);
    dos_media("REM empty\r\n",
              "DEVICEHIGH SIZE=2G0 C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("REM empty\r\n",
              "DEVICEHIGH /L:1 C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("REM empty\r\n",
              "DEVICEHIGH /X =C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("REM empty\r\n",
              "DEVICE /L:1 =C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    /* A region list starts with a digit; SIZE= hex ends at a blank. */
    dos_media("REM empty\r\n",
              "DEVICEHIGH /L:,5 =C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("REM empty\r\n", S2_TAGGED
              "DEVICEHIGH SIZE=1A0X C:\\OTHER\\PLATDRV.SYS\r\n");
    CHECK(admit() == SP_SCHEMA);
    /* FreeDOS handling of the MS-DOS load-high forms is unverified: in
     * FDCONFIG.SYS they count as unmodelled forms. */
    check.startup = s2_text("FDCONFIG.SYS");
    inventory.freedos = 1;
    fd_media("REM empty\r\n", S2_TAGGED);
    CHECK(admit() == SP_OK);
    fd_media("DEVICEHIGH /L:2,12048 =C:\\DOS\\SETVER.EXE\r\n",
              "DEVICEHIGH /L:2,12048 =C:\\DOS\\SETVER.EXE\r\n" S2_TAGGED);
    CHECK(admit() == SP_OK);
    fd_media("REM empty\r\n",
              "DEVICEHIGH /L:1,9000;2,500 /S =C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    fd_media("REM empty\r\n",
              "DEVICEHIGH SIZE=2a0 C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    fd_media("REM empty\r\n",
              "DEVICEHIGH=/L:2 C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    fd_media("REM empty\r\n", S2_TAGGED
              "DEVICEHIGH SIZE=1A0 C:\\WINUSB\\WINUSB.SYS\r\n");
    CHECK(admit() == SP_SCHEMA);
    check.startup = s2_text("");
    check.startup = s2_text("");
    dos_media("REM empty\r\n",
              "DEVICEHIGH /L:1,9000;2,500 /S =C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    inventory.freedos = 0;
    /* SIZE= after '=' is undocumented: a driver named there is refused. */
    dos_media("REM empty\r\n", S2_TAGGED
              "DEVICEHIGH=SIZE=2A0 C:\\OTHER\\PLATDRV.SYS\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("DEVICEHIGH=SIZE=2A0 C:\\DOS\\ANSI.SYS\r\n",
              "DEVICEHIGH=SIZE=2A0 C:\\DOS\\ANSI.SYS\r\n" S2_TAGGED);
    CHECK(admit() == SP_OK);
#undef S2_TAGGED

    check.inherited = s2_text("");
    check.before.count = 0;
    check.after.line[0].tail = s2_text(token);
    dos_media("REM empty\r\n", "DEVICE=C:\\PLATDRV.SYS\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("REM empty\r\n", tagged);
    CHECK(admit() == SP_OK);
    check.after.line[0].image = s2_text("another-image");
    CHECK(admit() == SP_SCHEMA);
    check.after.line[0].image = s2_text("old-image");
    ++recipe.generation;
    CHECK(admit() == SP_SCHEMA);
    --recipe.generation;

    media_effect(effects + 1, SP_FAT_RENAME, "rename", "CONFIG.SYS", "CONFIG.SY~",
                 tagged, "");
    effects[1].forward.after.presence = SP_ABSENT;
    effects[1].inverse.before = effects[1].forward.after;
    media.cleanup = effects + 1;
    media.cleanup_count = 1;
    CHECK(admit() == SP_SCHEMA);
    media.cleanup_count = 0;

    dos_media("REM empty\r\n",
              "DEVICE=C:\\OTHER\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("REM empty\r\n",
              "[menu]\r\nmenuitem=main\r\nmenuitem=other\r\n"
              "[other]\r\nDEVICE=C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);

    inventory.device = NULL;
    command.i2c = S_OMITTED;
    dos_media("REM empty\r\n", "DEVICE=\"C:\\OTHER.SYS\"\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("DEVICE C:\\PLATDRV.SYS\r\n", "REM empty\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("REM empty\r\n", "DEVICEHIGH\tC:\\PLATDRV.SYS /V=1\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("DEVICE=C:\\PLATDRV.SYS/NOI2C\r\n", "REM empty\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("REM empty\r\n", "1?DEVICE=C:\\PLATDRV.SYS\r\n");
    CHECK(admit() == SP_SCHEMA);
    inventory.device = &check;
    command.i2c = S_SELECTED;

    check.after.line[0].block = s2_text("main");
    dos_media("REM empty\r\n",
              "[menu]\r\nmenuitem=main\r\n[main]\r\n"
              "DEVICE=C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_OK);
    dos_media("REM empty\r\n",
              "[menu]\r\nmenuitem=main\r\nmenuitem=MAIN,Again\r\n[main]\r\n"
              "DEVICE=C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    dos_media("REM empty\r\n",
              "[menu]\r\nmenuitem=main\r\nsubmenu=other\r\n[main]\r\n"
              "DEVICE=C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_SCHEMA);
    check.after.line[0].block = s2_text("");
    dos_media("REM empty\r\n",
              "DEVICE=C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n"
              "[menu]\r\nmenuitem=main\r\n[main]\r\n");
    CHECK(admit() == SP_SCHEMA);

    check.before.count = 2;
    loader(check.before.line, "other", "other", "C:\\PLATDRV.SYS", "old-image", "/D");
    loader(check.before.line + 1, "main", "main", "C:\\PLATDRV.SYS", "old-image", "");
    check.after.line[0].block = s2_text("main");
    dos_media("[menu]\r\nmenuitem=other\r\nmenuitem=main\r\n"
              "[other]\r\nDEVICE=C:\\PLATDRV.SYS/D\r\n"
              "[main]\r\nDEVICE=C:\\PLATDRV.SYS\r\n",
              "[menu]\r\nmenuitem=main\r\n[main]\r\n"
              "DEVICE=C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_OK);
    check.after.line[0].block = s2_text("");

    policy.installation = policy.generation = 0;
    ++recipe.generation;
    recipe.follow_on = SJ_MENU;
    check.before.count = 1;
    check.before.line[0] = check.after.line[0];
    check.inherited = policy.previous_tag = s2_text(token);
    dos_media(tagged, "REM follow-on\r\nDEVICEHIGH=C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    CHECK(admit() == SP_OK);
    --recipe.generation;
    CHECK(admit() == SP_SCHEMA);
    ++recipe.generation;
    recipe.follow_on = SJ_GUARD;
    CHECK(admit() == SP_OK);
    policy.installation = 0x89abcdefUL;
    policy.generation = recipe.generation;
    CHECK(admit() == SP_SCHEMA);
    policy.installation = policy.generation = 0;
    check.after.line[0].tail = s2_text(" /S2GEN:89ABCDEF01234568");
    dos_media(tagged, "DEVICE=C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234568\r\n");
    CHECK(admit() == SP_SCHEMA);

    recipe.follow_on = 0;
    command.operation = S_UNINSTALL;
    dos_media(tagged, "REM retain\r\nDEVICE=C:\\PLATDRV.SYS /S2GEN:89ABCDEF01234567\r\n");
    effects[0].operation = S_UNINSTALL;
    check.after.line[0] = check.before.line[0];
    CHECK(admit() == SP_OK);
    command.i2c = S_OMITTED;
    policy.i2c = 0;
    CHECK(admit() == SP_SCHEMA);
    policy.i2c = 1;
    strcpy(late, "DEVICE=C:\\PLATDRV.SYS");
    prefix = (unsigned)strlen(late);
    memset(late + prefix, ' ', 73u);
    strcpy(late + prefix + 73u, token);
    check.after.line[0].tail = s2_text(late + prefix);
    dos_media(tagged, late);
    effects[0].operation = S_UNINSTALL;
    CHECK(admit() == SP_SCHEMA);
    dos_media(tagged, "REM uninstalled\r\n");
    effects[0].operation = S_UNINSTALL;
    check.before.line[0].tail = s2_text(token);
    check.after.count = 0;
    CHECK(admit() == SP_OK);
    S2_COMPLETE("dos_plan_cases");
}

static void windows_plan_cases(void)
{
    media_fixture(S2_9X);
    memset(&sources, 0, sizeof(sources));
    inventory.options = &sources;
    /* The policy is supplied by the snapshot independently of the media. */
    inventory.win_policy = &policy;
    sources.standalone = S2_LOAD_PNP | S2_LOAD_DEFERRED;
    sources.coexist_known = S2_COEXIST_ALL;
    sources.registry.known = sources.ini.known = 1;
    sources.registry.writable = sources.ini.writable = 1;
    sources.registry.effect = &registry;
    sources.ini.effect = &ini;
    source_effect(&registry, SP_9X_VALUE, "PLATDRV", "Options", SP_STRING);
    registry.forward.before.data.value.data = s2_text(" /NOI2C");
    source_effect(&ini, SP_FLAT_INI, "SYSTEM.INI", "PLATDRV\\Options", SP_BINARY);
    ini.forward.before.data.value.data = s2_text("/NOI2C");
    command.i2c = S_SELECTED;
    media_effect(effects, SP_FLAT_FILE, "file", "PLAT.VXD", "", "old", "new");
    CHECK(s2_plan(&command, &inventory, &media, &recipe, &plan) == SP_SCHEMA);
    CHECK(win_options() == SP_OK && plan.effect_count == 2);
    if (plan.effect_count != 2)
        return;
    effects[1] = plan.effects[0];
    effects[2] = plan.effects[1];
    effects[1].operation = effects[2].operation = command.operation;
    media.count = 3;
    CHECK(s2_plan(&command, &inventory, &media, &recipe, &plan) == SP_OK);
    effects[1].forward.after.data.value.data = s2_text(" /NOI2C /D");
    effects[1].inverse.before = effects[1].forward.after;
    CHECK(s2_plan(&command, &inventory, &media, &recipe, &plan) == SP_SCHEMA);
    effects[1].forward.after.data.value.data = s2_text(" ");
    effects[1].inverse.before = effects[1].forward.after;
    effects[2].forward.after.data.value.data = s2_text(" /D");
    effects[2].inverse.before = effects[2].forward.after;
    CHECK(s2_plan(&command, &inventory, &media, &recipe, &plan) == SP_SCHEMA);
    effects[2].forward.after.data.value.data = s2_text("");
    effects[2].inverse.before = effects[2].forward.after;

    media_effect(effects + 2, SP_FLAT_INI, "ini", "SYSTEM.INI", "",
                 "[PLATDRV]\r\nOptions=/NOI2C\r\n",
                 "[PLATDRV]\r\nOptions=\r\n");
    CHECK(s2_plan(&command, &inventory, &media, &recipe, &plan) == SP_OK);
    media_effect(effects + 2, SP_FLAT_INI, "ini", "SYSTEM.INI", "",
                 "[PLATDRV]\r\nOptions=/NOI2C\r\n",
                 "[PLATDRV]\r\nOptions=\r\n[boot]\r\nmouse.drv=WINMOUSE.DRV\r\n");
    CHECK(s2_plan(&command, &inventory, &media, &recipe, &plan) == SP_SCHEMA);
    media_effect(effects + 2, SP_FLAT_INI, "ini", "SYSTEM.INI", "",
                 "[PLATDRV]\r\nOptions=/NOI2C\r\n",
                 "[PLATDRV]\r\nOptions=\r\n[386Enh]\r\ndevice=WINUSB.386\r\n");
    CHECK(admit() == SP_SCHEMA);
    ini.forward.before.data.value.data = s2_text("");
    media_effect(effects + 2, SP_FLAT_INI, "ini", "SYSTEM.INI", "",
                 "[PLATDRV]\r\nOptions=\r\n",
                 "[PLATDRV]\r\nOptions=\r\n[boot]\r\nmouse.drv=WINMOUSE.DRV\r\n");
    CHECK(admit() == SP_SCHEMA);
    ini.forward.before.data.value.data = s2_text("/NOI2C");
    sources.coexist_ini = S2_WINMOUSE;
    media_effect(effects + 2, SP_FLAT_INI, "ini", "SYSTEM.INI", "",
                 "[PLATDRV]\r\nOptions=/NOI2C\r\n[boot]\r\nmouse.drv=WINMOUSE.DRV\r\n",
                 "[PLATDRV]\r\nOptions=\r\n");
    CHECK(admit() == SP_OK);
    sources.coexist_ini = 0;
    sources.coexist_present = S2_WINMOUSE;
    CHECK(s2_plan(&command, &inventory, &media, &recipe, &plan) == SP_SCHEMA);
    sources.coexist_present = S2_WINUSB_VXD;
    CHECK(s2_plan(&command, &inventory, &media, &recipe, &plan) == SP_SCHEMA);

    media_fixture(S2_9X);
    inventory.resources = &resources;
    resources.read_only = 1;
    resources.win4g.known = resources.win4g.owned = 1;
    media_effect(effects, SP_FLAT_INI, "ini", "SYSTEM.INI", "",
                 "[386Enh]\r\n", "[386Enh]\r\ndevice=win4g.vxd\r\n");
    CHECK(s2_plan(&command, &inventory, &media, &recipe, &plan) == SP_SCHEMA);
    resources.win4g.effective = S2_MOVE_NORMAL;
    resources.mode = S2_ADOPT;
    resources.win4g.resources_complete = 1;
    resources.win4g.bars = &bar;
    resources.win4g.count = 1;
    memset(&bar, 0, sizeof(bar));
    bar.profile = inventory.target.profile;
    bar.device = s2_text("PCI:00:1F.0");
    bar.original = S2_ORIGINAL_MOVE_LOG;
    bar.scopes = bar.unchanged_move = 1u << S2_MOVE_NORMAL;
    resources.win4g.effective = S2_MOVE_OFF;
    bar.size = bar.alignment = 0x10000UL;
    bar.free_window = bar.scopes;
    command.pcireloc = S_SELECTED;
    CHECK(s2_plan(&command, &inventory, &media, &recipe, &plan) == SP_SCHEMA);
    media_effect(effects + 1, SP_FLAT_FILE, "file", "WIN4G.VXD", "", "", "image");
    effects[1].forward.before.presence = SP_ABSENT;
    effects[1].inverse.after = effects[1].forward.before;
    effects[1].owner_before = s2_text("");
    media.count = 2;
    CHECK(s2_plan(&command, &inventory, &media, &recipe, &plan) == SP_OK);
    inventory.options = &sources;
    inventory.win_policy = &policy;
    sources.standalone = S2_LOAD_INI;
    sources.coexist_present = 0;
    media_effect(effects, SP_FLAT_INI, "ini", "SYSTEM.INI", "",
                 "[PLATDRV]\r\nOptions=/NOI2C\r\n",
                 "[PLATDRV]\r\nOptions=\r\n[386Enh]\r\ndevice=win4g.vxd\r\n");
    CHECK(admit() == SP_OK);
    effects[0].forward.after.data.value.data =
        s2_text("[PLATDRV]\r\nOptions=/NOI2C\r\n[386Enh]\r\ndevice=win4g.vxd\r\n");
    effects[0].inverse.before = effects[0].forward.after;
    CHECK(admit() == SP_SCHEMA);
    inventory.options = NULL;
    inventory.win_policy = NULL;
    media.count = 1;
    command.pcireloc = S_OMITTED;
    resources.win4g.effective = S2_MOVE_NORMAL;
    media_effect(effects, SP_FLAT_INI, "ini", "SYSTEM.INI", "",
                 "[386Enh]\r\ndevice=win4g.vxd\r\n",
                 "[386Enh]\r\ndevice=win4g.vxd\r\n[WIN4G]\r\nAll4G=1\r\n");
    CHECK(s2_plan(&command, &inventory, &media, &recipe, &plan) == SP_SCHEMA);
    media_effect(effects, SP_FLAT_INI, "ini", "SYSTEM.INI", "",
                 "[386Enh]\r\ndevice=win4g.vxd\r\n",
                 "[386Enh]\r\ndevice=win4g.vxd\r\n[WIN4G]\r\nDebug=1\r\n");
    CHECK(s2_plan(&command, &inventory, &media, &recipe, &plan) == SP_OK);
    S2_COMPLETE("windows_plan_cases");
}

/* A small hive reader fixture: byte zero stores scope, byte one stores
 * coexistence, byte two is unrelated, and a nonempty remainder is the exact REG_SZ API value. */
static int read_hive(void *opaque, const S2Target *target, const SState *state,
                     S2HivePolicy *out)
{
    SSpan bytes = state->data.value.data;

    (void)opaque;
    (void)target;
    if (state->presence != SP_PRESENT ||
        bytes.length < 3u || bytes.bytes[0] < '0' || bytes.bytes[0] > '2' ||
        (bytes.bytes[1] != '0' && bytes.bytes[1] != '1'))
        return 0;
    memset(out, 0, sizeof(*out));
    out->scope = (S2Scope)(bytes.bytes[0] - '0');
    out->coexist = bytes.bytes[1] == '1' ? S2_WINUSB_VXD : 0;
    if (bytes.length > 3u) {
        out->options.presence = SP_PRESENT;
        out->options.data.value.type = SP_STRING;
        out->options.data.value.data.bytes = bytes.bytes + 3;
        out->options.data.value.data.length = bytes.length - 3u;
    }
    return 1;
}

static void ini_options_cases(void)
{
    static const char base[] = "[PLATDRV]\r\nOptions=/D\r\n";
    static const char *const ambiguous[] = {
        "[PLATDRV]\r\nOptions= /D\r\n",
        "[PLATDRV]\r\nOptions=/D\t\r\n",
        "[PLATDRV]\r\nOptions=\"/D\"\r\n",
        "[PLATDRV]\r\nOptions='/D'\r\n",
        "[PLATDRV]\r\nOptions=/D\r\noptions=/NOI2C\r\n",
        "[PLATDRV]\r\nOptions=/NOI2C\r\noptions=/D\r\n"
    };
    unsigned i;

    media_fixture(S2_9X);
    memset(&sources, 0, sizeof(sources));
    inventory.options = &sources;
    inventory.win_policy = &policy;
    sources.standalone = S2_LOAD_INI;
    sources.coexist_known = S2_COEXIST_ALL;
    sources.ini.known = sources.ini.writable = 1;
    sources.ini.effect = &ini;
    source_effect(&ini, SP_FLAT_INI, "SYSTEM.INI", "PLATDRV\\Options", SP_BINARY);
    ini.forward.before.data.value.data = s2_text("/D");
    media_effect(effects, SP_FLAT_INI, "ini", "SYSTEM.INI", "", base, "[PLATDRV]\r\nOptions=/D\r\n; retained\r\n");
    CHECK(admit() == SP_OK);
    for (i = 0; i < sizeof(ambiguous) / sizeof(ambiguous[0]); ++i) {
        media_effect(effects, SP_FLAT_INI, "ini", "SYSTEM.INI", "", base, ambiguous[i]);
        CHECK(admit() == SP_SCHEMA);
        if (i < 4u) {
            const char *value = strchr(ambiguous[i], '=') + 1;

            ini.forward.before.data.value.data.bytes = value;
            ini.forward.before.data.value.data.length = (unsigned)(strchr(value, '\r') - value);
            CHECK(win_options() == SP_PREREQUISITE);
            ini.forward.before.data.value.data = s2_text("/D");
        }
    }
    ini.forward.before.data.value.data = s2_text("/NOI2C /D");
    media_effect(effects, SP_FLAT_INI, "ini", "SYSTEM.INI", "",
                 "[PLATDRV]\r\nOptions=/NOI2C /D\r\n", base);
    CHECK(admit() == SP_OK);
    ini.forward.before.data.value.data = s2_text("/D /NOI2C");
    media_effect(effects, SP_FLAT_INI, "ini", "SYSTEM.INI", "",
                 "[PLATDRV]\r\nOptions=/D /NOI2C\r\n", base);
    CHECK(admit() == SP_OK);

    inventory.options = NULL;
    inventory.win_policy = NULL;
    media_effect(effects, SP_FLAT_INI, "ini", "SYSTEM.INI", "",
                 "[PLATDRV]\r\nOptions= /D\r\n",
                 "[PLATDRV]\r\nOptions= /D\r\n; unrelated edit\r\n");
    CHECK(admit() == SP_SCHEMA);
    S2_COMPLETE("ini_options_cases");
}

static void option_projections(void)
{
    static SChange native, inverse;

    media_fixture(S2_9X);
    inventory.target.mode = S_MODE_DOS;
    media_effect(effects, SP_9X_HIVE, "hive", "SYSTEM.DAT", "", "00a", "opaque");
    effects[0].forward.object.scope = effects[0].inverse.object.scope = SP_SHARED;
    CHECK(admit() == SP_SCHEMA);
    inventory.hive_policy = read_hive;
    CHECK(admit() == SP_SCHEMA);
    effects[0].forward.after.data.value.data = s2_text("00b");
    effects[0].inverse.before = effects[0].forward.after;
    CHECK(admit() == SP_OK);
    inventory.target.mode = S_MODE_ENH;
    CHECK(admit() == SP_SCHEMA);
    inventory.target.mode = S_MODE_DOS;

    memset(&sources, 0, sizeof(sources));
    inventory.options = &sources;
    inventory.win_policy = &policy;
    sources.standalone = S2_LOAD_LATE;
    sources.coexist_known = S2_COEXIST_ALL;
    sources.registry.known = sources.registry.writable = 1;
    sources.registry.effect = &registry;
    source_effect(&registry, SP_9X_VALUE, "PLATDRV", "Options", SP_STRING);
    registry.forward.before.data.value.data = s2_text(" /NOI2C");
    effects[0].forward.before.data.value.data = s2_text("00a /NOI2C");
    effects[0].forward.after.data.value.data = s2_text("00b ");
    effects[0].inverse.before = effects[0].forward.after;
    effects[0].inverse.after = effects[0].forward.before;
    CHECK(admit() == SP_OK);
    effects[0].forward.after.data.value.data = s2_text("10b ");
    effects[0].inverse.before = effects[0].forward.after;
    CHECK(admit() == SP_SCHEMA);
    effects[0].forward.after.data.value.data = s2_text("01b ");
    effects[0].inverse.before = effects[0].forward.after;
    CHECK(admit() == SP_SCHEMA);

    effects[0].forward.after.data.value.data = s2_text("00b ");
    effects[0].inverse.before = effects[0].forward.after;
    effects[1] = effects[0];
    media_effect(effects, SP_9X_BIND, "native-bind", "PLATDEV.INF", "", "old", "new");
    effects[0].queue = effects[0].intended_boot = effects[0].effective_readback = s2_text("native");
    native = registry.forward;
    native.after = native.before;
    native.after.data.value.data = s2_text(" ");
    inverse = native;
    inverse.before = native.after;
    inverse.after = native.before;
    effects[0].children = &native;
    effects[0].inverse_children = &inverse;
    effects[0].child_count = effects[0].inverse_child_count = 1;
    CHECK(admit() == SP_OK);
    effects[2] = effects[0];
    effects[0] = effects[1];
    effects[1] = effects[2];
    media.count = 2;
    native.before = native.after;
    native.after.data.value.data = s2_text("/NOI2C");
    inverse.before = native.after;
    inverse.after = native.before;
    CHECK(admit() == SP_SCHEMA);

    effects[0].forward.after.data.value.data = s2_text("00b /D");
    effects[0].inverse.before = effects[0].forward.after;
    native.before.data.value.data = s2_text(" /D");
    native.after.data.value.data = s2_text(" ");
    inverse.before = native.after;
    inverse.after = native.before;
    /* Even an ordered derivation is refused: the child rewrites a value in
     * the swapped SYSTEM.DAT, so the swap endpoint no longer reads back. */
    CHECK(admit() == SP_SCHEMA);
    native.before = registry.forward.before;
    inverse.after = native.before;
    CHECK(admit() == SP_SCHEMA);
    native.before.data.value.data = s2_text(" /D");
    inverse.after = native.before;
    effects[0].forward.before.data.value.data = s2_text("00a /D");
    effects[0].inverse.after = effects[0].forward.before;
    CHECK(admit() == SP_SCHEMA);
    effects[0].forward.before.data.value.data = s2_text("00a /NOI2C");
    effects[0].inverse.after = effects[0].forward.before;
    effects[2] = effects[0];
    effects[0] = effects[1];
    effects[1] = effects[2];
    CHECK(admit() == SP_SCHEMA);
    /* The bind and its Options child before a swap that itself carries the
     * derived value: the overlap rule refuses this order too. */
    effects[1].forward.after.data.value.data = s2_text("00b ");
    effects[1].inverse.before = effects[1].forward.after;
    native.before = registry.forward.before;
    native.after.data.value.data = s2_text(" ");
    inverse.before = native.after;
    inverse.after = native.before;
    CHECK(admit() == SP_SCHEMA);
    media.count = 1;
    inventory.options = NULL;
    inventory.win_policy = NULL;
    CHECK(admit() == SP_SCHEMA);
    S2_COMPLETE("option_projections");
}

void s2_option_cases(void)
{
    CHECK(sizeof(edit.bytes) <= 1025u && sizeof(edit.input) <= 1025u &&
          sizeof(planner_options.registry) <= 128u && sizeof(planner_options.ini) <= 1024u);
    device_cases();
    windows_cases();
    deferred_creation();
    detection_case();
    mover_cases();
    dos_plan_cases();
    windows_plan_cases();
    ini_options_cases();
    option_projections();
    S2_COMPLETE("s2_option_cases");
}
