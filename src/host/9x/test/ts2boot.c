#include "s2fixture.h"
#include <limits.h>
#include <string.h>
#include "fakes2.h"

#define CHECK(x) s2_check((x), __LINE__)

static S2BootTrial trial;
static S2Evidence seen;
static S2BootFiles files;
static S2BootProof proof;
static SPlan plan;
static SEffect moves[4];
static unsigned offsets[] = { 0 };
static SSpan invariant[1];
static unsigned char block[2048], loader[128];
static unsigned bad_read, block_limit, loader_limit;
static int harmful_cut, harmful_direction, missing, wrong_fallback, skip_bypass;
static int wrong_startup, wrong_config, wrong_startup_image, wrong_shell_resolution;
static int wrong_attributes;
static SSpan good_config;
static SState default_seen;
static SBootProgram observed_programs[SP_BOOT_PROGRAMS];

static int resident_read(void *ctx, SU32 at, void *out, unsigned n)
{
    (void)ctx;
    if (at >= 0x1000UL && at + n <= 0x1000UL + block_limit)
        memcpy(out, block + (unsigned)(at - 0x1000UL), n);
    else if (at >= 0x2000UL && at + n <= 0x2000UL + loader_limit)
        memcpy(out, loader + (unsigned)(at - 0x2000UL), n);
    else {
        ++bad_read;
        return SIO_UNREADABLE;
    }
    return SIO_OK;
}

static void stamp(S2BootStamp *s, unsigned boot)
{
    s->attempt = trial.attempt;
    s->publication = trial.publication;
    s->boot = boot;
    if (s == &seen.disk_before) s->sequence = 1;
    if (s == &seen.cold_boot) s->sequence = 2;
    if (s == &seen.resident) s->sequence = 3;
    if (s == &seen.disk_after) s->sequence = 4;
    if (s == &seen.modules) s->sequence = 5;
    if (s == &seen.consumer) s->sequence = 6;
}

static void resident_seed(void)
{
    memset(&trial, 0, sizeof(trial));
    memset(&seen, 0, sizeof(seen));
    memset(block, 0, sizeof(block));
    memset(loader, 0, sizeof(loader));
    block_limit = sizeof(block);
    loader_limit = sizeof(loader);
    bad_read = 0;
    trial.publication = 70;
    trial.attempt = 19;
    trial.after_boot = 8;
    trial.installation = 1;
    trial.generation = 2;
    trial.size = sizeof(block);
    trial.manifest = seen.manifest_seen = s2_text("DOS package");
    trial.version = 0x122;
    trial.flags = 1;
    trial.caps = 0x8000003fUL;
    trial.optline = 16;
    trial.volume = seen.volume = s2_text("fat");
    trial.choice = seen.choice = s2_text("S2TRIAL");
    trial.config = seen.config = s2_text("CONFIG.SYS");
    trial.config_image = seen.config_image = s2_text("CONFIG image");
    trial.includes = seen.includes = s2_text("common");
    trial.core = seen.core_before = seen.core_after = s2_text("core-hash");
    trial.modules = seen.modules_seen = s2_text("mod-hash");
    trial.device.choice = trial.choice;
    trial.device.block = trial.choice;
    trial.device.path = s2_text("C:\\PLAT0002\\PLATDRV.SYS");
    trial.device.image = seen.image_before = seen.image_after = s2_text("loader-hash");
    trial.device.tail = s2_text(" /D /S2GEN:0000000100000002");
    seen.device = trial.device;
    trial.invariants = invariant;
    trial.invariant_offsets = offsets;
    trial.invariant_count = 1;
    invariant[0] = s2_text("LOADER");
    memcpy(loader, invariant[0].bytes, invariant[0].length);
    memcpy(loader + trial.optline, trial.device.tail.bytes, trial.device.tail.length);
    block[0] = 0x57; block[1] = 0x33; block[2] = 0x43; block[3] = 0x42;
    block[4] = 0x22; block[5] = 1; block[7] = 8;
    block[12] = 1; block[16] = 0x3f; block[19] = 0x80;
    block[35] = 2;
    seen.read = resident_read;
    seen.block.segment = 0x100;
    seen.block.low = 0x1000UL;
    seen.block.high = 0x1000UL + sizeof(block);
    seen.loader.segment = 0x200;
    seen.loader.low = 0x2000UL;
    seen.loader.high = 0x2000UL + sizeof(loader);
    seen.keyboard = seen.pointer = seen.delivered = seen.plat_at = 1;
    seen.platform_8042 = 1;
    stamp(&seen.disk_before, 8);
    stamp(&seen.cold_boot, 9);
    stamp(&seen.resident, 9);
    stamp(&seen.disk_after, 9);
    stamp(&seen.modules, 9);
    stamp(&seen.consumer, 9);
}

int s2_boot_fixture_live(void *opaque, const SPlan *p, SJGate gate,
                         const SCheckpoint *cp, unsigned i, const S2Evidence **actual)
{
    const S2Fake *f = opaque;
    const S2FakeDosBoot *boot;

    (void)p;
    (void)gate;
    (void)cp;
    if (i >= f->dos_boot_count)
        return SIO_MISSING;
    boot = f->dos_boot + i;
    resident_seed();
    trial.publication = boot->publication;
    trial.attempt = boot->attempt;
    seen.volume = f->target.volume;
    seen.manifest_seen = f->manifest.identity;
    seen.choice = boot->choice;
    seen.config = boot->config;
    seen.config_image.bytes = (const char *)boot->image.bytes;
    seen.config_image.length = boot->image.length;
    seen.includes = s2_text("common");
    seen.device = boot->device;
    if (boot->device.image.length) {
        seen.image_before = seen.image_after = boot->device.image;
        memset(loader + trial.optline, 0, 96);
        memcpy(loader + trial.optline, boot->device.tail.bytes, boot->device.tail.length);
        if (f->stale_resident)
            loader[0] = 'X';
    } else {
        seen.absent = 1;
        seen.plat_at = seen.platform_8042 = 0;
    }
    stamp(&seen.disk_before, (unsigned)boot->baseline);
    stamp(&seen.cold_boot, (unsigned)boot->boot);
    stamp(&seen.resident, (unsigned)boot->boot);
    stamp(&seen.disk_after, (unsigned)boot->boot);
    stamp(&seen.modules, (unsigned)boot->boot);
    stamp(&seen.consumer, (unsigned)boot->boot);
    *actual = &seen;
    return SIO_OK;
}

#if !defined(S2_DOS_TRANSACTION)
static int proves(void)
{
    SEvidence out;

    memset(&out, 0, sizeof(out));
    return s2_dos_proof(&trial, &seen, &out) == SIO_OK &&
           out.proof == SJ_PROVED && out.reference == trial.publication;
}

static void resident_cases(void)
{
    resident_seed();
    CHECK(proves());
    trial.old_choice = 1;
    CHECK(!proves());
    resident_seed();
    trial.size = 2049;
    CHECK(!proves() && !bad_read);
    resident_seed();
    seen.block.low++;
    CHECK(!proves() && !bad_read);
    resident_seed();
    stamp(&seen.cold_boot, 8);
    stamp(&seen.resident, 8);
    stamp(&seen.disk_after, 8);
    stamp(&seen.modules, 8);
    stamp(&seen.consumer, 8);
    CHECK(!proves());
    resident_seed();
    seen.consumer.sequence = seen.modules.sequence;
    CHECK(!proves());
    resident_seed();
    ++seen.resident.boot;
    CHECK(!proves());
    resident_seed();
    block[7] = 0;
    block[6] = 35; block_limit = 35; trial.size = 35;
    CHECK(!proves() && !bad_read);
    block[6] = 20; block_limit = 20; trial.size = 20;
    CHECK(!proves() && !bad_read);
    resident_seed();
    seen.volume = s2_text("another volume");
    CHECK(!proves());
    resident_seed();
    seen.config_image = s2_text("different CONFIG bytes");
    CHECK(!proves());
    resident_seed();
    loader[0] = 'X';
    CHECK(!proves());
    resident_seed();
#if UINT_MAX > 0xffffu
    seen.block.segment = 0x10000100UL;
    CHECK(!proves() && !bad_read);
    resident_seed();
#endif
    seen.block.offset = 65532u;
    seen.block.high = 0x12000UL;
    CHECK(!proves() && !bad_read);
    resident_seed();
    seen.loader.high = 0x206fUL;
    loader_limit = 111;
    CHECK(!proves() && !bad_read);
    resident_seed();
    block[34] = block[35] = 0xff;
    CHECK(!proves() && !bad_read);
    resident_seed();
    memset(loader + trial.optline, 'X', 96);
    memcpy(loader + trial.optline, trial.device.tail.bytes, trial.device.tail.length);
    CHECK(!proves());
    resident_seed();
    loader[trial.optline + trial.device.tail.length - 1u] = '3';
    CHECK(!proves());
    resident_seed();
    trial.device.tail = seen.device.tail = s2_text(" /D /S2GEN:0000000100000003");
    strcpy((char *)loader + trial.optline, trial.device.tail.bytes);
    CHECK(!proves());
    resident_seed();
    loader[trial.optline + 3u] = 0;
    CHECK(!proves());
    resident_seed();
    trial.old_choice = 1;
    trial.device.tail = seen.device.tail = s2_text(" /D");
    loader[trial.optline + 3u] = 0;
    CHECK(proves());
    loader[trial.optline + 2u] = 0;
    CHECK(!proves());
    resident_seed();
    trial.device.tail = seen.device.tail =
        s2_text(" /S2GEN:0000000100000002 /S2GEN:0000000100000002");
    strcpy((char *)loader + trial.optline, trial.device.tail.bytes);
    CHECK(!proves());
    resident_seed();
    seen.modules_seen.length = 0;
    CHECK(!proves());
    resident_seed();
    seen.delivered = 0;
    CHECK(!proves());
    resident_seed();
    trial.route = seen.route = S2_INPUT_RING;
    seen.ring_owner = 1;
    CHECK(!proves());
    seen.platform_8042 = 0;
    CHECK(proves());
    /* Matching the sealed values cannot make an unsupported DOS pair valid. */
    trial.version = 0x0124;
    block[4] = 0x24;
    CHECK(!proves());
    trial.version = 0x0123;
    block[4] = 0x23;
    CHECK(!proves());
    trial.caps = 0x8000002eUL;
    block[16] = 0x2e;
    CHECK(proves());
    resident_seed();
    trial.route = seen.route = S2_INPUT_MAILBOX;
    CHECK(proves());
    trial.old_choice = trial.absent = seen.absent = 1;
    memset(&trial.device, 0, sizeof(trial.device));
    memset(&seen.device, 0, sizeof(seen.device));
    seen.plat_at = seen.platform_8042 = 0;
    CHECK(proves());
    seen.platform_8042 = 1;
    CHECK(!proves());
    S2_COMPLETE("resident_cases");
}

static SState endpoint(const char *text)
{
    SState result;
    memset(&result, 0, sizeof(result));
    if (text) {
        result.presence = SP_PRESENT;
        result.data.value.type = SP_BINARY;
        result.data.value.data = s2_text(text);
    }
    return result;
}

static void move(unsigned i, SSpan live, const char *alias,
                 const char *before, const char *after)
{
    SEffect *e = moves + i;

    memset(e, 0, sizeof(*e));
    e->rule = s2_text("boot-rename");
    e->operation = S_INSTALL;
    e->forward.object.kind = SP_FAT_RENAME;
    e->forward.object.object = live;
    e->forward.object.field = s2_text(alias);
    e->forward.before = endpoint(before);
    e->forward.after = endpoint(after);
    e->inverse = e->forward;
    e->inverse.before = e->forward.after;
    e->inverse.after = e->forward.before;
    e->owner_before = e->owner_after = s2_text("owned");
    e->first_original = s2_text("original");
    e->pre_run = s2_text("pre-run");
}

#endif

/* The fixture disk starts at the original endpoints. Replay the given
 * number of rename edges for each file, then boot from its canonical names.
 * The fixture SHELL table covers only the authored CONFIG images below. */
void s2_fixture_cut(const S2BootFiles *f, S2BootCut cut, S2BootPath *p)
{
    static const unsigned edges[][2] = { {0, 0}, {0, 1}, {0, 2}, {1, 2}, {2, 2} };
    SSpan config = f->fixed_config, startup = f->fixed_startup;
    SSpan empty = { 0, 0 }, name = s2_text("AUTOEXEC.BAT");
    unsigned i, seen[2] = { 0, 0 };
    SU32 config_attrs = f->config_attributes, startup_attrs = f->startup_attributes;
    int has_config = f->config_present || f->fdconfig_present;
    int has_startup = f->startup_present;

    for (i = 0; i < f->count; ++i) {
        const SChange *move = &f->effects[i].forward;
        int batch = s2_equal(move->object.object, f->startup);
        int applied = ++seen[batch] <= edges[cut][batch];
        const SState *state = applied ? &move->after : &move->before;

        if (!applied && seen[batch] != edges[cut][batch] + 1u)
            continue;
        if (batch) {
            has_startup = state->presence == SP_PRESENT;
            startup = has_startup ? state->data.value.data : empty;
            startup_attrs = state->data.value.dword;
        } else {
            has_config = state->presence == SP_PRESENT;
            config = has_config ? state->data.value.data : empty;
            config_attrs = state->data.value.dword;
        }
    }
    if (cut == S2_BOOT_CONFIG_GAP)
        has_config = 0;
    if (cut == S2_BOOT_STARTUP_GAP)
        has_startup = 0;
    p->config = has_config ? f->config : empty;
    p->config_image = has_config ? config : empty;
    p->config_attributes = has_config ? config_attrs : 0;
    p->startup_attributes = 0;
    if (!has_config && f->freedos && f->fdconfig_present && f->config_present) {
        p->config = s2_text("CONFIG.SYS");
        p->config_image = f->fallback_config;
        p->config_attributes = f->fallback_attributes;
    }
    if (s2_equal(p->config_image, s2_text("SHELL=C:\\DOS\\COMMAND.COM")) ||
        s2_equal(p->config_image, s2_text("SHELL=C:\\DOS\\COMMAND.COM /K C:\\OTHER.BAT")))
        name = empty;
    if (s2_equal(p->config_image,
                 s2_text("MENU 1 - OLD\r\nMENU 2 - TRIAL\r\nMENU 3 - OTHER\r\n12?SHELLHIGH=C:\\DOS\\COMMAND.COM /P:c:\\FDAUTO.BAT")) &&
        (s2_equal(p->choice, s2_text("1")) || s2_equal(p->choice, s2_text("2"))))
        name = s2_text("FDAUTO.BAT");
    if (has_config && config.length >= sizeof("SHELL=COMMAND.COM /P=C:\\FDAUTO.BAT") - 1u &&
        !memcmp(config.bytes, "SHELL=COMMAND.COM /P=C:\\FDAUTO.BAT",
                sizeof("SHELL=COMMAND.COM /P=C:\\FDAUTO.BAT") - 1u))
        name = s2_text("FDAUTO.BAT");
    if (!p->bypass && f->default_startup.presence == SP_PRESENT &&
        s2_equal(name, s2_text("AUTOEXEC.BAT")) && !s2_equal(name, f->startup)) {
        p->startup = name;
        p->startup_image = f->default_startup.data.value.data;
        p->startup_attributes = f->default_startup.data.value.dword;
    } else if (!p->bypass && has_startup && s2_equal(name, f->startup)) {
        p->startup = name;
        p->startup_image = startup;
        p->startup_attributes = startup_attrs;
    } else {
        p->startup = p->startup_image = empty;
    }
}

#if !defined(S2_DOS_TRANSACTION)
static int path(void *ctx, S2BootCut cut, SJDirection dir, unsigned i, S2BootPath *p)
{
    S2BootFiles disk = files;

    (void)ctx;
    disk.default_startup = default_seen;
    p->programs = observed_programs;
    p->program_count = files.program_count;
    p->choice = proof.old_choice;
    p->worker = files.worker;
    p->recovery = files.recovery;
    p->independent = !(missing == 3 && (int)cut == harmful_cut &&
                       (int)dir == harmful_direction);
    p->keyboard = p->pointer = p->prompt = p->executables = 1;
    if ((cut == S2_BOOT_AFTER && !files.follow_on && i == 1) ||
        (cut == S2_BOOT_AFTER && files.follow_on == SJ_MENU) ||
        files.follow_on == SJ_GUARD)
        p->choice = proof.trial_choice;
    if (i == proof.choices[cut] - 1u && proof.bypass) {
        p->choice = s2_text(skip_bypass ? "OTHER" : "F5");
        p->bypass = !skip_bypass;
    }
    s2_fixture_cut(&disk, cut, p);
    if (wrong_shell_resolution && !p->bypass) {
        p->startup = files.startup;
        p->startup_image = moves[1].forward.after.data.value.data;
        p->startup_attributes = moves[1].forward.after.data.value.dword;
        if (cut == S2_BOOT_BEFORE) {
            p->startup_image = moves[0].forward.before.data.value.data;
            p->startup_attributes = moves[0].forward.before.data.value.dword;
        }
        if (cut == S2_BOOT_STARTUP_GAP) {
            p->startup = p->startup_image = s2_text("");
            p->startup_attributes = 0;
        }
    }
    if (cut == S2_BOOT_STARTUP_GAP && wrong_startup)
        p->startup = s2_text("C:\\AUTOEXEC.BAT");
    if (cut == S2_BOOT_GUARDED && wrong_startup_image && !p->bypass)
        p->startup_image = s2_text("IF NOT EXIST C:\\CONFIG.SYS GOTO FIN\r\nWIN /S\r\n:FIN\r\n");
    if (cut == S2_BOOT_GUARDED && wrong_attributes && !p->bypass)
        p->startup_attributes ^= 1u;
    if (cut == S2_BOOT_GUARDED && wrong_config)
        p->config_image = s2_text("other CONFIG");
    if (cut == S2_BOOT_CONFIG_GAP && wrong_fallback)
        p->config = s2_text("");
    p->starts_win = p->startup_image.length &&
                    (p->startup_image.bytes[0] == 'W' ||
                     s2_equal(p->startup_image, s2_text("LH WIN")) ||
                     (p->startup_image.bytes[0] == 'I' && s2_equal(p->config, files.config)));
    if ((int)cut == harmful_cut && (int)dir == harmful_direction) {
        p->keyboard = missing != 0;
        p->pointer = missing != 1;
        p->prompt = missing != 2;
    }
    return SIO_OK;
}

static void publication_seed(int fd)
{
    unsigned i;

    memset(&files, 0, sizeof(files));
    memset(&proof, 0, sizeof(proof));
    memset(&plan, 0, sizeof(plan));
    files.volume = s2_text("fat");
    files.drive = 'C';
    files.config = s2_text(fd ? "FDCONFIG.SYS" : "CONFIG.SYS");
    files.startup = s2_text("AUTOEXEC.BAT");
    files.guard_config = s2_text(fd ? "C:\\FDCONFIG.SYS" : "C:\\CONFIG.SYS");
    files.worker = s2_text("C:\\LOCAL\\PLATINST.EXE");
    files.recovery = s2_text("C:\\LOCAL\\PLATINST.EXE /BOOT:C: /RECOVER");
    files.freedos = files.fdconfig_present = fd;
    files.config_present = files.startup_present = files.guard = 1;
    files.effects = moves;
    files.count = 4;
    plan.target.volume = files.volume;
    good_config = s2_text(fd ? "MENU 1 - OLD\r\nMENU 2 - TRIAL\r\nMENUDEFAULT=1,10\r\n" :
                          "[menu]\r\nMENUITEM=OLD\r\nMENUITEM=S2TRIAL\r\n"
                          "MENUDEFAULT=OLD,10\r\n[OLD]\r\n[S2TRIAL]\r\n");
    move(0, files.startup, "AUTO.OL~", "WIN", 0);
    move(1, files.startup, "AUTO.NE~", 0,
         fd ? "IF NOT EXIST C:\\FDCONFIG.SYS GOTO FIN\r\nWIN\r\n:FIN\r\n" :
              "IF NOT EXIST C:\\CONFIG.SYS GOTO FIN\r\nWIN\r\n:FIN\r\n");
    move(2, files.config, "CFG.OL~", "old", 0);
    move(3, files.config, "CFG.NE~", 0, good_config.bytes);
    proof.path = path;
    proof.old_choice = s2_text(fd ? "1" : "OLD");
    proof.trial_choice = s2_text(fd ? "2" : "S2TRIAL");
    proof.bypass = 1;
    for (i = 0; i < 5u; ++i)
        proof.choices[i] = 2;
    proof.choices[S2_BOOT_AFTER] = 3;
    default_seen = endpoint(0);
    harmful_cut = -1;
    wrong_attributes = 0;
    wrong_shell_resolution = wrong_startup = wrong_startup_image = wrong_config = wrong_fallback = skip_bypass = 0;
}

static int count_win(void *ctx, SSpan row)
{
    unsigned *n = ctx;

    if (s2_equal(row, s2_text("WIN")))
        ++*n;
    return 1;
}

static void startup_cases(void)
{
    static const char *const refused[] = {
        "WIN", "@win.com", "WiN.ExE", "C:\\WINDOWS\\WIN.COM",
        "c:\\windows\\wIn.exe", "C:WIN.COM", "\\WINDOWS\\WIN.COM",
        "WIN/S", "LH C:\\WINDOWS\\WIN.COM", "COMMAND /C START.BAT",
        "GOTO MISSING", "CALL C:\\DOS\\MISSING.BAT",
        "START", "C:\\DOS\\MENU.BAT", "MOUSE /unqualified",
        "SET coNFiG=OTHER\r\nGOTO %CONFIG%\r\n:OLD\r\nREM here",
        "GOTO WINDOWS_B\r\n:WINDOWS_A\r\nREM first\r\n:WINDOWS_B\r\nREM second",
        "MENU", "C:\\DOS\\DUNNO.EXE"
    };
    static const char *const admitted[] = {
        "PATH=C:\\DOS;C:\\TOOLS\r\nSET TEMP=C:\\TMP\r\nPROMPT $P$G",
        "MOUSE\r\nSMARTDRV /X\r\nDOSKEY\r\nMSCDEX /D:CD001\r\nSHARE\r\nC:\\DOS\\MOUSE",
        "LH MOUSE\r\nLOADHIGH C:\\DOS\\SMARTDRV.EXE /X\r\nLH /L:1,500;2 /S DOSKEY"
    };
    SBootProgram programs[7];
    static const char *const invocations[] = {
        "MOUSE", "SMARTDRV /X", "DOSKEY", "MSCDEX /D:CD001", "SHARE",
        "C:\\DOS\\SMARTDRV.EXE /X", "C:\\DOS\\MOUSE"
    };
    static const char *const executables[] = {
        "C:\\DOS\\MOUSE.COM", "C:\\DOS\\SMARTDRV.EXE", "C:\\DOS\\DOSKEY.COM",
        "C:\\DOS\\MSCDEX.EXE", "C:\\DOS\\SHARE.EXE", "C:\\DOS\\SMARTDRV.EXE",
        "C:\\DOS\\MOUSE.COM"
    };
    SSpan name;
    unsigned i;

    for (i = 0; i < sizeof(programs) / sizeof(programs[0]); ++i) {
        programs[i].invocation = s2_text(invocations[i]);
        programs[i].executable = s2_text(executables[i]);
        programs[i].hash = s2_text("observed-image");
        programs[i].size = 1234;
        programs[i].attributes = 0x20;
        observed_programs[i] = programs[i];
    }
    publication_seed(0);
    files.guard = 0;
    files.effects = moves + 2;
    files.count = 2;
    move(2, files.config, "CFG.OL~",
         "[menu]\r\nMENUITEM=OLD\r\n[OLD]\r\n", 0);
    files.programs = programs;
    files.program_count = sizeof(programs) / sizeof(programs[0]);
    for (i = 0; i < sizeof(admitted) / sizeof(admitted[0]); ++i) {
        files.fixed_startup = s2_text(admitted[i]);
        CHECK(s2_publish(&files, &proof, &plan) == SP_OK);
    }
    for (i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i) {
        files.fixed_startup = s2_text(refused[i]);
        CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    }
    files.fixed_startup = s2_text("MOUSE");
    files.program_count = 2;
    CHECK(s2_publish(&files, &proof, &plan) == SP_OK);
    programs[1].invocation = programs[0].invocation;
    observed_programs[1] = programs[1];
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    programs[1].invocation = s2_text(invocations[1]);
    observed_programs[1] = programs[1];

    files.program_count = 1;
    CHECK(s2_publish(&files, &proof, &plan) == SP_OK);
    observed_programs[0].hash = s2_text("different-image");
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    observed_programs[0] = programs[0];
    ++observed_programs[0].size;
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    observed_programs[0] = programs[0];
    observed_programs[0].attributes ^= 1u;
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);

    programs[0].invocation = s2_text("C:\\DOS\\MOUSE.COM");
    programs[0].executable = s2_text("C:\\OTHER\\MOUSE.COM");
    files.fixed_startup = programs[0].invocation;
    observed_programs[0] = programs[0];
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_BEFORE, SJ_FORWARD));

    programs[0].invocation = s2_text("DUNNO.EXE");
    programs[0].executable = s2_text("C:\\DOS\\DUNNO.EXE");
    files.fixed_startup = programs[0].invocation;
    observed_programs[0] = programs[0];
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    programs[0].invocation = s2_text("WIN.COM");
    programs[0].executable = s2_text("C:\\DOS\\WIN.COM");
    files.fixed_startup = s2_text("REM no Windows");
    observed_programs[0] = programs[0];
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    programs[0].invocation = s2_text("COMMAND.COM");
    programs[0].executable = s2_text("C:\\DOS\\COMMAND.COM");
    observed_programs[0] = programs[0];
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    files.fixed_startup = s2_text("MOUSE");
    files.program_count = 0;
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);

    publication_seed(1);
    files.guard = 0;
    files.effects = moves + 2;
    files.count = 2;
    files.programs = programs;
    files.program_count = 1;
    programs[0].invocation = s2_text("MOUSE");
    programs[0].executable = s2_text("C:\\DOS\\MOUSE.COM");
    observed_programs[0] = programs[0];
    files.fixed_startup = s2_text("LH MOUSE");
    CHECK(s2_boot_cut(&files, &proof, S2_BOOT_BEFORE, SJ_FORWARD));
    files.fixed_startup = s2_text("LH /L:1 MOUSE");
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_BEFORE, SJ_FORWARD));
    CHECK(s2_startup_file(s2_text("C:\\DOS\\COMMAND.COM C:\\DOS /E:512 /P"), 0, &name) &&
          s2_equal(name, s2_text("AUTOEXEC.BAT")));
    CHECK(s2_startup_file(s2_text("C:\\DOS\\COMMAND.COM"), 0, &name) && !name.length);
    CHECK(!s2_startup_file(s2_text("COMMAND.COM /P /K C:\\ALT.BAT"), 0, &name));
    CHECK(!s2_startup_file(s2_text("COMMAND.COM /P /C C:\\ALT.BAT"), 0, &name));
    CHECK(!s2_startup_file(s2_text("COMMAND.COM /Y /P"), 0, &name));
    CHECK(s2_startup_file(s2_text("COMMAND.COM /P=c:\\DOS\\START.BAT"), 1, &name) &&
          s2_equal(name, s2_text("c:\\DOS\\START.BAT")));

    publication_seed(0);
    CHECK(s2_boot_cut(&files, &proof, S2_BOOT_BEFORE, SJ_FORWARD));
    files.worker = s2_text("D:\\LOCAL\\PLATINST.EXE");
    files.recovery = s2_text("D:\\LOCAL\\PLATINST.EXE /BOOT:C: /RECOVER");
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_BEFORE, SJ_FORWARD));

    publication_seed(0);
    move(0, files.startup, "AUTO.OL~", "WIN.BAT", 0);
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_BEFORE, SJ_FORWARD));

    publication_seed(1);
    files.config_present = 1;
    files.fallback_config = s2_text("MENU 1 - OLD\r\nMENU 2 - TRIAL\r\nMENU 3 - OTHER\r\n12?SHELLHIGH=C:\\DOS\\COMMAND.COM /P:c:\\FDAUTO.BAT");
    files.guard = 0;
    files.effects = moves + 2;
    files.count = 2;
    files.startup = s2_text("FDAUTO.BAT");
    files.fixed_startup = s2_text("REM no Windows");
    CHECK(s2_boot_cut(&files, &proof, S2_BOOT_CONFIG_GAP, SJ_FORWARD));
    proof.old_choice = s2_text("3");
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_CONFIG_GAP, SJ_FORWARD));
    files.startup = s2_text("AUTOEXEC.BAT");
    CHECK(s2_boot_cut(&files, &proof, S2_BOOT_CONFIG_GAP, SJ_FORWARD));

    publication_seed(0);
    files.guard = 0;
    files.effects = moves + 2;
    files.count = 2;
    files.fixed_startup = s2_text("WIN");
    move(2, files.config, "CFG.OL~", "SHELL=C:\\DOS\\COMMAND.COM", 0);
    CHECK(s2_boot_cut(&files, &proof, S2_BOOT_BEFORE, SJ_FORWARD));
    move(2, files.config, "CFG.OL~", "SHELL=C:\\DOS\\COMMAND.COM /K C:\\OTHER.BAT", 0);
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_BEFORE, SJ_FORWARD));
    S2_COMPLETE("startup_cases");
}

static void startup_boundary_cases(void)
{
    S2BatchFile batch;
    publication_seed(1);
    files.config_present = 0;
    files.startup = s2_text("FDAUTO.BAT");
    move(0, files.startup, "FDAUTO.OL~", "WIN", 0);
    move(1, files.startup, "FDAUTO.NE~", 0,
         "IF NOT EXIST C:\\FDCONFIG.SYS GOTO FIN\r\nWIN\r\n:FIN\r\n");
    move(2, files.config, "CFG.OL~", "SHELL=COMMAND.COM /P=C:\\FDAUTO.BAT", 0);
    move(3, files.config, "CFG.NE~", 0,
         "SHELL=COMMAND.COM /P=C:\\FDAUTO.BAT\r\n"
         "MENU 1 - OLD\r\nMENU 2 - TRIAL\r\nMENUDEFAULT=1,10\r\n");
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    files.default_startup_known = 1;
    CHECK(s2_publish(&files, &proof, &plan) == SP_OK);
    files.default_startup = default_seen = endpoint("REM unchanged");
    files.default_startup.data.value.dword = default_seen.data.value.dword = 0x21;
    CHECK(s2_publish(&files, &proof, &plan) == SP_OK);
    default_seen.data.value.dword ^= 1u;
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_CONFIG_GAP, SJ_FORWARD));
    files.default_startup = default_seen = endpoint("WIN");
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_CONFIG_GAP, SJ_FORWARD));
    move(2, files.config, "CFG.OL~", "REM default shell", 0);
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_STARTUP_GAP, SJ_FORWARD));

    publication_seed(0);
    move(1, files.startup, "AUTO.NE~", 0, "WIN");
    CHECK(s2_boot_cut(&files, &proof, S2_BOOT_GUARDED, SJ_FORWARD));
    move(1, files.startup, "AUTO.NE~", 0, "LH WIN");
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_GUARDED, SJ_FORWARD));

    publication_seed(0);
    CHECK(s2_boot_cut(&files, &proof, S2_BOOT_GUARDED, SJ_FORWARD));
    wrong_attributes = 1;
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_GUARDED, SJ_FORWARD));
    wrong_attributes = 0;
    batch.name = s2_text("C:\\DOS\\HELPER.BAT");
    batch.image = s2_text("REM helper");
    files.batches = &batch;
    files.batch_count = 1;
    move(1, files.startup, "AUTO.NE~", 0, "CALL C:\\DOS\\HELPER.BAT");
    CHECK(s2_boot_cut(&files, &proof, S2_BOOT_GUARDED, SJ_FORWARD));
    batch.name = s2_text("C:\\DOS\\COMMAND.BAT");
    move(1, files.startup, "AUTO.NE~", 0, "CALL C:\\DOS\\COMMAND.BAT");
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_GUARDED, SJ_FORWARD));
    move(1, files.startup, "AUTO.NE~", 0, "SET CONFIG=OTHER");
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_GUARDED, SJ_FORWARD));
    move(1, files.startup, "AUTO.NE~", 0, "SET PATH=%PATH%;C:\\X");
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_GUARDED, SJ_FORWARD));

    publication_seed(0);
    CHECK(s2_publish(&files, &proof, &plan) == SP_OK);
    move(3, files.config, "CFG.NE~", 0,
         "[menu]\r\nMENUITEM=OLD\r\nMENUITEM=S2TRIAL\r\n"
         "MENUDEFAULT=OLD,10\r\n[OLD]\r\n[S2TRIAL]\r\n"
         "SHELL=COMMAND.COM /P:C:\\AUTOEXEC.BAT\r\n");
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);

    publication_seed(1);
    move(2, files.config, "CFG.OL~", "SHELL=COMMAND.COM /P=D:\\AUTOEXEC.BAT", 0);
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_BEFORE, SJ_FORWARD));
    move(2, files.config, "CFG.OL~", "1?SHELL=COMMAND.COM /P", 0);
    CHECK(!s2_boot_cut(&files, &proof, S2_BOOT_BEFORE, SJ_FORWARD));
    move(2, files.config, "CFG.OL~", "SHELL=COMMAND.COM /P=C:\\AUTOEXEC.BAT", 0);
    CHECK(s2_boot_cut(&files, &proof, S2_BOOT_BEFORE, SJ_FORWARD));

    publication_seed(0);
    files.worker = s2_text("D:\\LOCAL\\PLATINST.EXE");
    files.guard_config = s2_text("D:\\CONFIG.SYS");
    move(1, files.startup, "AUTO.NE~", 0,
         "IF NOT EXIST D:\\CONFIG.SYS GOTO FIN\r\nWIN\r\n:FIN\r\n");
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    S2_COMPLETE("startup_boundary_cases");
}

static void publication_cases(void)
{
    int fd, dir, cut;
    SSpan batch[1], name;
    S2BatchFile nested[2];
    S2Enhanced enhanced;
    S2Inventory inv;
    S2DosInventory dos;
    S2EarlyRoute route;
    S2EarlyOriginal original;
    SManifest manifest;
    SCommand cmd;
    S2BootEndpoint live, sibling;
    unsigned wins = 0;

    for (fd = 0; fd < 2; ++fd) {
        publication_seed(fd);
        CHECK(s2_publish(&files, &proof, &plan) == SP_OK && plan.effect_count == 4);
        skip_bypass = 1;
        CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
        skip_bypass = 0;
        if (fd) {
            wrong_fallback = 1;
            CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
            wrong_fallback = 0;
        }
        for (dir = SJ_FORWARD; dir <= SJ_INVERSE; ++dir) {
            harmful_direction = dir;
            for (cut = S2_BOOT_BEFORE; cut <= S2_BOOT_AFTER; ++cut) {
                harmful_cut = cut;
                for (missing = 0; missing < 3; ++missing)
                    CHECK(s2_publish(&files, &proof, &plan) == SP_PREREQUISITE);
            }
        }
        publication_seed(fd);
        move(1, files.startup, "AUTO.NE~", 0, "WIN");
        CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
        publication_seed(fd);
        moves[3].inverse.after = endpoint("foreign");
        CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
        publication_seed(fd);
        move(3, files.config, "CFG.NE~", 0,
             fd ? "MENU 1 - OLD\r\nMENU 2 - TRIAL\r\nMENUDEFAULT=1,0\r\n" :
             "[menu]\r\nMENUITEM=OLD\r\nMENUITEM=S2TRIAL\r\n"
             "MENUDEFAULT=OLD,0\r\n[OLD]\r\n[S2TRIAL]\r\n");
        CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
        publication_seed(fd);
        files.follow_on = SJ_MENU;
        files.effects = moves + 2;
        files.count = 2;
        proof.choices[S2_BOOT_AFTER] = 2;
        CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
        files.committed = 1;
        move(3, files.config, "CFG.NE~", 0, "committed");
        CHECK(s2_publish(&files, &proof, &plan) == SP_OK);
        files.follow_on = SJ_GUARD;
        files.effects = moves;
        CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
        files.committed_only = 1;
        files.original_startup = moves[1].forward.after;
        CHECK(s2_publish(&files, &proof, &plan) == SP_OK);
        harmful_cut = S2_BOOT_STARTUP_GAP;
        for (dir = SJ_FORWARD; dir <= SJ_INVERSE; ++dir) {
            harmful_direction = dir;
            for (missing = 0; missing < 4; ++missing)
                CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
        }
        publication_seed(fd);
        files.guard = files.startup_present = files.config_present = 0;
        files.fdconfig_present = 0;
        files.config = s2_text("CONFIG.SYS");
        move(3, files.config, "CFG.NE~", 0, good_config.bytes);
        files.effects = moves + 3;
        files.count = 1;
        CHECK(s2_publish(&files, &proof, &plan) == SP_OK);
    }
    publication_seed(0);
    files.startup_present = 0;
    files.effects = moves + 1;
    files.count = 3;
    CHECK(s2_publish(&files, &proof, &plan) == SP_OK);
    publication_seed(0);
    files.follow_on = SJ_GUARD;
    files.committed = files.committed_only = 1;
    files.fixed_config = s2_text("committed");
    files.count = 1;
    proof.choices[S2_BOOT_AFTER] = 2;
    move(0, files.startup, "AUTO.OL~", "REM guard", 0);
    CHECK(s2_publish(&files, &proof, &plan) == SP_OK);
    publication_seed(0);
    move(1, files.startup, "AUTO.NE~", 0, "CALL C:\\DOS\\START.BAT");
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    publication_seed(0);
    move(1, files.startup, "AUTO.NE~", 0, "CALL C:\\DOS\\START.BAT");
    nested[0].name = s2_text("C:\\DOS\\START.BAT");
    nested[0].image = s2_text("CALL C:\\DOS\\NEXT.BAT");
    nested[1].name = s2_text("C:\\DOS\\NEXT.BAT");
    nested[1].image = s2_text("WIN");
    files.batches = nested;
    files.batch_count = 2;
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    nested[1].image = s2_text("REM no Windows");
    CHECK(s2_publish(&files, &proof, &plan) == SP_OK);
    publication_seed(0);
    wrong_startup = 1;
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    wrong_startup = 0;
    wrong_startup_image = 1;
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    wrong_startup_image = 0;
    wrong_config = 1;
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    publication_seed(0);
    files.guard = 0;
    files.fixed_startup = s2_text("CALL C:\\DOS\\START.BAT");
    nested[1].image = s2_text("WIN");
    files.batches = nested;
    files.batch_count = 2;
    files.effects = moves + 2;
    files.count = 2;
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    publication_seed(0);
    proof.trial_choice = proof.old_choice;
    plan.operation = S_UNINSTALL;
    for (dir = 0; dir < 4; ++dir)
        moves[dir].operation = S_UNINSTALL;
    proof.choices[S2_BOOT_AFTER] = 2;
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    publication_seed(0);
    files.startup = s2_text("C:\\DOS\\START.BAT");
    move(0, files.startup, "C:\\DOS\\START.OL~", "WIN", 0);
    move(1, files.startup, "C:\\DOS\\START.NE~", 0,
         "IF NOT EXIST C:\\CONFIG.SYS GOTO FIN\r\nWIN\r\n:FIN\r\n");
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    default_seen = endpoint("WIN");
    CHECK(s2_boot_cut(&files, &proof, S2_BOOT_CONFIG_GAP, SJ_FORWARD) == 0);
    default_seen = endpoint(0);
    wrong_shell_resolution = 1;
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    wrong_shell_resolution = 0;
    move(1, files.startup, "D:\\DOS\\START.NE~", 0,
         "IF NOT EXIST C:\\CONFIG.SYS GOTO FIN\r\nWIN\r\n:FIN\r\n");
    CHECK(s2_publish(&files, &proof, &plan) != SP_OK);
    CHECK(s2_stage_pair(s2_text("C:\\PLAT0002\\PLATDRV.SYS"),
                        s2_text("C:\\PLAT0002\\PLATCORE.BIN")));
    CHECK(!s2_stage_pair(s2_text("C:\\PLAT0002\\PLATDRV.SYS"),
                         s2_text("C:\\PLAT0003\\PLATCORE.BIN")));
    publication_seed(0);
    memset(&live, 0, sizeof(live));
    memset(&sibling, 0, sizeof(sibling));
    live.state = moves[2].forward.before;
    live.owner = moves[2].owner_before;
    live.cluster = 10;
    live.chain_verified = 1;
    CHECK(s2_boot_endpoints(moves + 2, &live, &sibling, NULL) == SJ_BEFORE);
    CHECK(s2_boot_endpoints(moves + 2, &sibling, &live, NULL) == SJ_AFTER);
    sibling = live;
    sibling.state.data.value.dword ^= 1u;
    CHECK(s2_boot_endpoints(moves + 2, &live, &sibling, NULL) == SJ_FOREIGN);
    sibling.state = live.state;
    sibling.owner = moves[2].owner_after;
    CHECK(s2_boot_endpoints(moves + 2, &live, &sibling, NULL) == SJ_CROSSLINKED);
    sibling.cluster++;
    CHECK(s2_boot_endpoints(moves + 2, &live, &sibling, NULL) == SJ_FOREIGN);
    sibling.cluster--;
    live.state = sibling.state = moves[3].forward.after;
    live.owner = moves[3].owner_after;
    sibling.owner = moves[3].owner_before;
    CHECK(s2_boot_endpoints(moves + 3, &live, &sibling, NULL) == SJ_CROSSLINKED);
    live.state = moves[2].forward.before;
    live.owner = moves[2].owner_before;
    sibling.state.presence = SP_ABSENT;
    CHECK(s2_boot_endpoints(moves + 2, &sibling, &sibling, NULL) == SJ_FOREIGN);
    CHECK(s2_boot_endpoints(moves + 2, &sibling, &sibling, &live) == SJ_INCOMPLETE);
    live.chain_verified = 0;
    CHECK(s2_boot_endpoints(moves + 2, &sibling, &sibling, &live) == SJ_FOREIGN);
    live.chain_verified = 1;
    sibling.alias_conflict = 1;
    CHECK(s2_boot_endpoints(moves + 2, &live, &sibling, NULL) == SJ_FOREIGN);
    sibling.alias_conflict = 0;
    live.state.data.value.dword = 1;
    CHECK(s2_boot_endpoints(moves + 2, &live, &sibling, NULL) == SJ_FOREIGN);
    CHECK(s2_startup_file(s2_text("C:\\DOS\\COMMAND.COM /P:C:\\DOS\\START.BAT"),
                          0, &name) == 0);
    CHECK(s2_startup_file(s2_text("COMMAND.COM /P"), 1, &name) &&
          s2_equal(name, s2_text("AUTOEXEC.BAT")));
    CHECK(s2_startup_file(s2_text("COMMAND.COM /P"), 0, &name) &&
          s2_equal(name, s2_text("AUTOEXEC.BAT")));
    CHECK(s2_config_choice(s2_text("[menu]\r\nsubmenu=SUB\r\n[SHARED]\r\n"
                                   "[SUB]\r\nmenuitem=OLD\r\n[OLD]\r\ninclude=SHARED\r\n"),
                           s2_text("OLD"), s2_text("SHARED")));
    CHECK(!s2_config_choice(s2_text("[menu]\r\nmenuitem=OLD\r\n[OLD]\r\ninclude=OTHER\r\n"),
                            s2_text("OLD"), s2_text("SHARED")));
    batch[0] = s2_text("GOTO %CONFIG%\r\n:OLD\r\n"
                       "IF NOT EXIST C:\\CONFIG.SYS GOTO DONE\r\nWIN\r\n"
                       "GOTO DONE\r\n:NEW\r\nREM no WIN\r\n:DONE\r\n");
    CHECK(s2_batch_trace(batch[0], s2_text("OLD"), s2_text("C:\\CONFIG.SYS"), 1,
                         0, count_win, &wins) && wins == 1);
    CHECK(s2_batch_trace(batch[0], s2_text("NEW"), s2_text("C:\\CONFIG.SYS"), 1,
                         0, count_win, &wins) && wins == 1);
    CHECK(s2_batch_trace(batch[0], s2_text("OLD"), s2_text("C:\\CONFIG.SYS"), 0,
                         0, count_win, &wins) && wins == 1);
    CHECK(s2_batch_trace(s2_text("GOTO WINDOWS_A\r\n:WINDOWS_B\r\nWIN"),
                         s2_text("OLD"), files.guard_config, 1, 0, count_win, &wins) && wins == 2);
    CHECK(!s2_batch_trace(batch[0], s2_text("MISSING"), s2_text("C:\\CONFIG.SYS"), 1,
                          0, count_win, &wins));
    batch[0] = s2_text(":s2tr3\r\n");
    CHECK(s2_trial_name(s2_text("[s2tr1]\r\ninclude=s2tr2\r\n"), batch, 1, &name) &&
          s2_equal(name, s2_text("S2TR4")));
    publication_seed(0);
    memset(&inv, 0, sizeof(inv));
    memset(&dos, 0, sizeof(dos));
    memset(&route, 0, sizeof(route));
    memset(&original, 0, sizeof(original));
    memset(&cmd, 0, sizeof(cmd));
    memset(&manifest, 0, sizeof(manifest));
    inv.dos = &dos;
    inv.manifest = &manifest;
    inv.target.volume = files.volume;
    inv.target.drive = files.drive;
    inv.target.family = S2_EARLY;
    inv.target.tree = s2_text("C:\\WINDOWS");
    dos.early_routes = &route;
    dos.early_route_count = 1;
    route.kind = S2_MOUSE_PLATMOU;
    route.compatible = route.wheel_required = 1;
    route.mouse_before = route.mouse_after = s2_text("PLATMOU.DRV");
    route.helper_before = route.helper_after = s2_text("PLATWHL.EXE");
    dos.early_originals = &original;
    dos.early_original_count = 1;
    original.name = s2_text("SYSTEM.WNP");
    original.target = inv.target.tree;
    original.owner = original.expected_owner = s2_text("owned");
    original.current = original.original = endpoint("[boot]");
    dos.files = &files;
    dos.proof = &proof;
    dos.fat = dos.qualified_menu = dos.immutable_stage = 1;
    dos.early_route_preserved = dos.originals_owned = 1;
    dos.dos_major = 6;
    dos.windows_major = 3;
    CHECK(s2_dos_plan(&inv, &cmd, &plan) == SP_OK);
    inv.target.drive = 'D';
    CHECK(s2_dos_plan(&inv, &cmd, &plan) == SP_PREREQUISITE);
    inv.target.drive = files.drive;
    original.current = endpoint("[changed]");
    CHECK(s2_dos_plan(&inv, &cmd, &plan) != SP_OK);
    original.current = original.original;
    route.helper_after.length = 0;
    CHECK(s2_dos_plan(&inv, &cmd, &plan) != SP_OK);
    route.helper_after = route.helper_before;
    dos.originals_owned = 0;
    CHECK(s2_dos_plan(&inv, &cmd, &plan) != SP_OK);
    dos.originals_owned = 1;
    dos.shared_changed = 1;
    CHECK(s2_dos_plan(&inv, &cmd, &plan) != SP_OK);
    dos.shared_changed = 0;
    cmd.mode = S_MODE_ENH;
    CHECK(s2_dos_plan(&inv, &cmd, &plan) != SP_OK);
    cmd.mode = S_MODE_REAL;
    dos.windows_major = 2;
    CHECK(s2_dos_plan(&inv, &cmd, &plan) != SP_OK);
    dos.windows_major = 3;
    dos.custom_mode = 1;
    CHECK(s2_dos_plan(&inv, &cmd, &plan) != SP_OK);
    dos.custom_mode = 0;
    dos.dos_major = 5;
    CHECK(s2_dos_plan(&inv, &cmd, &plan) != SP_OK);
    dos.dos_major = 6;
    dos.qualified_menu = 0;
    CHECK(s2_dos_plan(&inv, &cmd, &plan) != SP_OK);
    dos.qualified_menu = 1;
    move(2, files.config, "CFG.OL~",
         "[menu]\r\nMENUITEM=OLD\r\n[OLD]\r\nINCLUDE=SHARED\r\n[SHARED]\r\n"
         "DEVICE=C:\\DOS\\RDCHDRV.SYS\r\nDEVICE=C:\\DOS\\RDCUDOS.SYS\r\n", 0);
    move(3, files.config, "CFG.NE~", 0,
         "[menu]\r\nMENUITEM=OLD\r\nMENUITEM=S2TRIAL\r\nMENUDEFAULT=OLD,10\r\n"
         "[OLD]\r\nINCLUDE=SHARED\r\n[SHARED]\r\n"
         "DEVICE=C:\\DOS\\RDCHDRV.SYS\r\nDEVICE=C:\\DOS\\RDCUDOS.SYS\r\n[S2TRIAL]\r\n");
    CHECK(s2_dos_plan(&inv, &cmd, &plan) == SP_OK);
    move(3, files.config, "CFG.NE~", 0,
         "[menu]\r\nMENUITEM=OLD\r\nMENUITEM=S2TRIAL\r\nMENUDEFAULT=OLD,10\r\n"
         "[OLD]\r\nINCLUDE=SHARED\r\n[SHARED]\r\n"
         "DEVICE=C:\\DOS\\RDCUDOS.SYS\r\nDEVICE=C:\\DOS\\RDCHDRV.SYS\r\n[S2TRIAL]\r\n");
    CHECK(s2_dos_plan(&inv, &cmd, &plan) != SP_OK);
    move(3, files.config, "CFG.NE~", 0,
         "[menu]\r\nMENUITEM=OLD\r\nMENUITEM=S2TRIAL\r\nMENUDEFAULT=OLD,10\r\n"
         "[OLD]\r\n[SHARED]\r\n"
         "DEVICE=C:\\DOS\\RDCHDRV.SYS\r\nDEVICE=C:\\DOS\\RDCUDOS.SYS\r\n[S2TRIAL]\r\n");
    CHECK(s2_dos_plan(&inv, &cmd, &plan) != SP_OK);

    batch[0] = s2_text(":3\r\n");
    CHECK(s2_fd_trial_name(s2_text("MENU 1 - OLD\r\n12?DEVICE=C:\\DOS\\OTHER.SYS\r\n"), batch, 1, &name) &&
          s2_equal(name, s2_text("4")));

    memset(&enhanced, 0, sizeof(enhanced));
    enhanced.status = SIO_MISSING;
    CHECK(s2_enhanced(&enhanced) == S2_ENH_ABSENT);
    enhanced.status = SIO_SHORT;
    CHECK(s2_enhanced(&enhanced) == S2_ENH_UNREADABLE);
    enhanced.status = SIO_OK;
    enhanced.le_version = enhanced.v86_service = enhanced.bus_abi = 1;
    CHECK(s2_enhanced(&enhanced) == S2_ENH_INCOMPATIBLE);
    enhanced.manifest = &manifest;
    enhanced.provider.kind = SP_PROVIDER_386;
    enhanced.provider.version_present = SP_PRESENT;
    enhanced.provider.capabilities_present = SP_PRESENT;
    enhanced.provider.version_ms = 1;
    enhanced.provider.version_ls = 0x10000UL;
    enhanced.provider.capabilities = 0x80000033UL;
    enhanced.provider.manifest = manifest.identity = s2_text("386 manifest");
    enhanced.provider.image_hash = s2_text("PLAT.386");
    enhanced.le_image = enhanced.v86_image = enhanced.bus_image = enhanced.provider.image_hash;
    enhanced.provider.owner = s2_text("owned");
    manifest.flat_provider = enhanced.provider;
    manifest.i2c_binding = SP_I2C_FLAT_SUFFIX;
    CHECK(s2_enhanced(&enhanced) == S2_ENH_PAIRED);
    enhanced.v86_image = s2_text("another PLAT.386");
    CHECK(s2_enhanced(&enhanced) == S2_ENH_INCOMPATIBLE);
    enhanced.v86_image = enhanced.provider.image_hash;
    enhanced.bus_image = s2_text("another PLAT.386");
    CHECK(s2_enhanced(&enhanced) == S2_ENH_INCOMPATIBLE);
    enhanced.bus_image = enhanced.provider.image_hash;
    enhanced.provider.capabilities ^= 0x20UL;
    CHECK(s2_enhanced(&enhanced) == S2_ENH_INCOMPATIBLE);
    S2_COMPLETE("publication_cases");
}

void s2_boot_cases(void)
{
    resident_cases();
    publication_cases();
    startup_cases();
    startup_boundary_cases();
    S2_COMPLETE("s2_boot_cases");
}
#endif
