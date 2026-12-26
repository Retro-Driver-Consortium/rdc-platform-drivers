#include "pairing.h"
#include <stdio.h>
#include <string.h>
#include "setupcmd.h"
#include "setupres.h"
#include "setupplan.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static unsigned checks, failures;

/* DRAFT host fixture diagnostics and fixture labels. */
static void check(const char *group, const char *name, int passed)
{
    ++checks;
    if (!passed) {
        ++failures;
        printf("FAIL %s / %s\n", group, name);
    }
}

static SSpan span(const char *bytes)
{
    SSpan s;

    s.bytes = bytes;
    s.length = (unsigned)strlen(bytes);
    return s;
}

static int same(SSpan a, SSpan b)
{
    return a.length == b.length &&
           (a.length == 0 || memcmp(a.bytes, b.bytes, a.length) == 0);
}

/* A pipe separates adapter tokens. Spaces already belong to the token. */
static int parse(SEntry entry, const char *line, const char *tail,
                 SCommand *command)
{
    SSpan tokens[16];
    SInput input;
    const char *end;

    input.tokens = tokens;
    input.count = 0;
    input.device_tail = span(tail);
    if (*line) {
        do {
            end = strchr(line, '|');
            tokens[input.count] = span(line);
            if (end != NULL)
                tokens[input.count].length = (unsigned)(end - line);
            ++input.count;
            if (end != NULL)
                line = end + 1;
        } while (end != NULL && input.count < COUNT(tokens));
    }
    memset(command, 0, sizeof(*command));
    return setup_parse(&input, entry, command);
}

static void parser(void)
{
    static const struct {
        const char *name;
        SEntry entry;
        const char *line, *tail;
        SOperation op;
        int explicit_op;
        SContinuation continuation;
        SMode mode;
        unsigned flags;
        char drive;
        const char *windows, *log;
        SChoice i2c, smbus, pcireloc, dos;
    } good[] = {
        { "NT defaults", S_ENTRY_NT, "", "", S_INSTALL, 0, S_NEW,
          S_MODE_NONE, 0, 0, "", "", S_OMITTED, S_OMITTED, S_OMITTED, S_OMITTED },
        { "DOS aliases and hyphen", S_ENTRY_DOS_SETUP, "-noWIN|-y|-boot:c:", "",
          S_INSTALL, 0, S_NEW, S_MODE_DOS, S_FLAG_YES, 'C', "", "",
          S_OMITTED, S_OMITTED, S_OMITTED, S_OMITTED },
        { "early Windows path and choices", S_ENTRY_DOS_INST,
          "/Upgrade|/W:C:\\Win Dir|/Mode:rEaL|/I2C|-NoSmBus|/pciReloc", "",
          S_UPGRADE, 1, S_NEW, S_MODE_REAL, 0, 0, "C:\\Win Dir", "",
          S_SELECTED, S_DESELECTED, S_SELECTED, S_OMITTED },
        { "enhanced discovery", S_ENTRY_DOS_SETUP, "/LIST|/W:C:\\WIN|/MODE:ENH", "",
          S_INSTALL, 0, S_NEW, S_MODE_ENH, S_FLAG_LIST, 0, "C:\\WIN", "",
          S_OMITTED, S_OMITTED, S_OMITTED, S_OMITTED },
        { "implied removal with keep", S_ENTRY_DOS_UNIN, "/MODE:DOS|/K", "",
          S_UNINSTALL, 0, S_NEW, S_MODE_DOS, S_FLAG_KEEP, 0, "", "",
          S_OMITTED, S_OMITTED, S_OMITTED, S_OMITTED },
        { "DOS PLATINST no-op", S_ENTRY_DOS_INST, "/NOPS2", "",
          S_INSTALL, 0, S_NEW, S_MODE_NONE, 0, 0, "", "",
          S_OMITTED, S_OMITTED, S_OMITTED, S_OMITTED },
        { "Win32 no-op and log path", S_ENTRY_9X_WIN,
          "/UNINSTALL|/NOPS2|/NOPAUSE|/LOG|C:\\My Dir\\PlAt.log", "",
          S_UNINSTALL, 1, S_NEW, S_MODE_NONE, S_FLAG_NOPAUSE, 0, "",
          "C:\\My Dir\\PlAt.log", S_OMITTED, S_OMITTED, S_OMITTED, S_OMITTED },
        { "DOS box tree and DOS component", S_ENTRY_9X_BOX, "/W:C:\\WIN|/DOS|/NOPS2", "",
          S_INSTALL, 0, S_NEW, S_MODE_NONE, 0, 0, "C:\\WIN", "",
          S_OMITTED, S_OMITTED, S_OMITTED, S_SELECTED },
        { "explicit deselection", S_ENTRY_9X_WIN, "/NOI2C|/SMBUS|/NOPCIRELOC|/NODOS", "",
          S_INSTALL, 0, S_NEW, S_MODE_NONE, 0, 0, "", "",
          S_DESELECTED, S_SELECTED, S_DESELECTED, S_DESELECTED },
        { "staged DOS continuation", S_ENTRY_DOS_INST, "/W:C:\\WIN|/RESUME", "",
          S_INSTALL, 0, S_RESUME, S_MODE_NONE, 0, 0, "C:\\WIN", "",
          S_OMITTED, S_OMITTED, S_OMITTED, S_OMITTED },
        { "verification with explicit operation", S_ENTRY_NT, "/UPGRADE|/VERIFY", "",
          S_UPGRADE, 1, S_VERIFY, S_MODE_NONE, 0, 0, "", "",
          S_OMITTED, S_OMITTED, S_OMITTED, S_OMITTED },
        { "removal recovery", S_ENTRY_DOS_UNIN, "/MODE:DOS|/RECOVER", "",
          S_UNINSTALL, 0, S_RECOVER, S_MODE_DOS, 0, 0, "", "",
          S_OMITTED, S_OMITTED, S_OMITTED, S_OMITTED },
        { "help and list syntax", S_ENTRY_NT, "-?|/LIST", "",
          S_INSTALL, 0, S_NEW, S_MODE_NONE, S_FLAG_HELP | S_FLAG_LIST, 0, "", "",
          S_OMITTED, S_OMITTED, S_OMITTED, S_OMITTED },
        { "O exempts setup-shaped bytes", S_ENTRY_DOS_SETUP, "/MODE:DOS|/O",
          "/ALL /YES /YES -NOI2C:value, /LOG /LIST /O",
          S_INSTALL, 0, S_NEW, S_MODE_DOS, 0, 0, "", "",
          S_OMITTED, S_OMITTED, S_OMITTED, S_OMITTED }
    };
    static const struct {
        SEntry entry;
        const char *line;
    } bad[] = {
        { S_ENTRY_NT, "/ALL" }, { S_ENTRY_NT, "-ALL" },
        { S_ENTRY_NT, "/?|/ALL" }, { S_ENTRY_NT, "/ALL|/?" },
        { S_ENTRY_NT, "/?|/W:C:\\WIN" },
        { S_ENTRY_NT, "/BOGUS" }, { S_ENTRY_NT, "/FORCE" },
        { S_ENTRY_NT, "/REBOOT" }, { S_ENTRY_NT, "orphan" },
        { S_ENTRY_NT, "/LOG" }, { S_ENTRY_NT, "/LOG|" },
        { S_ENTRY_NT, "/LOG|/YES" }, { S_ENTRY_NT, "/LOG|-YES" },
        { S_ENTRY_NT, "/LOG|text.log|extra" },
        { S_ENTRY_NT, "/LOG|a.log|-log|b.log" },
        { S_ENTRY_NT, "/YES|-yes" }, { S_ENTRY_NT, "/LIST|/LIST" },
        { S_ENTRY_NT, "/UNATTENDED|/UNATTENDED" },
        { S_ENTRY_NT, "/NOPAUSE|/NOPAUSE" }, { S_ENTRY_NT, "/?|/?" },
        { S_ENTRY_NT, "/I2C|-i2c" }, { S_ENTRY_NT, "/NOI2C|/I2C" },
        { S_ENTRY_NT, "/SMBUS|/NOSMBUS" },
        { S_ENTRY_NT, "/PCIRELOC|/NOPCIRELOC" },
        { S_ENTRY_9X_WIN, "/DOS|/NODOS" },
        { S_ENTRY_9X_WIN, "/NOPS2|-nops2" },
        { S_ENTRY_NT, "/UPGRADE|/UPGRADE" },
        { S_ENTRY_NT, "/UPGRADE|/UNINSTALL" },
        { S_ENTRY_NT, "/RESUME|/RESUME" },
        { S_ENTRY_NT, "/RESUME|/VERIFY" },
        { S_ENTRY_NT, "/RECOVER|/RESUME" },
        { S_ENTRY_NT, "/LIST|/VERIFY" }, { S_ENTRY_NT, "/RECOVER|/LIST" },
        { S_ENTRY_NT, "/LIST|/RESUME" }, { S_ENTRY_NT, "/BOOT:C:" },
        { S_ENTRY_NT, "/MODE:DOS" }, { S_ENTRY_NT, "/DOS" },
        { S_ENTRY_NT, "/NOPS2" }, { S_ENTRY_NT, "/Y" },
        { S_ENTRY_9X_WIN, "/W:C:\\WIN" }, { S_ENTRY_9X_WIN, "/K|/UNINSTALL" },
        { S_ENTRY_DOS_SETUP, "/MODE:DOS|/Y|-YES" },
        { S_ENTRY_DOS_SETUP, "/MODE:DOS|/NOWIN" },
        { S_ENTRY_DOS_SETUP, "/UPGRADE|/NOWIN" },
        { S_ENTRY_DOS_SETUP, "/MODE:DOS|/UNINSTALL" },
        { S_ENTRY_DOS_UNIN, "/UNINSTALL|/MODE:DOS" },
        { S_ENTRY_DOS_UNIN, "/UPGRADE|/MODE:DOS" },
        { S_ENTRY_DOS_UNIN, "/K|/K|/MODE:DOS" },
        { S_ENTRY_DOS_SETUP, "/K|/MODE:DOS" },
        { S_ENTRY_DOS_SETUP, "/MODE:DOS|/W:C:\\WIN" },
        { S_ENTRY_DOS_SETUP, "/MODE:REAL" },
        { S_ENTRY_DOS_SETUP, "/W:C:\\WIN" },
        { S_ENTRY_DOS_SETUP, "/W:|/MODE:ENH" },
        { S_ENTRY_DOS_SETUP, "/W:C:\\A|/W:C:\\B|/MODE:REAL" },
        { S_ENTRY_DOS_SETUP, "/MODE:OTHER" },
        { S_ENTRY_DOS_SETUP, "/BOOT:1:|/MODE:DOS" },
        { S_ENTRY_DOS_SETUP, "/BOOT:AB:|/MODE:DOS" },
        { S_ENTRY_DOS_SETUP, "/BOOT:C|/MODE:DOS" },
        { S_ENTRY_DOS_SETUP, "/BOOT:C:|/BOOT:D:|/MODE:DOS" },
        { S_ENTRY_DOS_SETUP, "/MODE:DOS|/O" }
    };
    SCommand c;
    unsigned i;

    for (i = 0; i < COUNT(good); ++i) {
        check("parse accept", good[i].name,
              parse(good[i].entry, good[i].line, good[i].tail, &c) == S_PARSE_OK &&
              c.entry == good[i].entry && c.operation == good[i].op &&
              c.explicit_operation == good[i].explicit_op &&
              c.continuation == good[i].continuation && c.mode == good[i].mode &&
              c.flags == good[i].flags && c.boot_drive == good[i].drive &&
              same(c.windows, span(good[i].windows)) &&
              same(c.log, span(good[i].log)) &&
              same(c.device_tail, span(good[i].tail)) &&
              c.i2c == good[i].i2c && c.smbus == good[i].smbus &&
              c.pcireloc == good[i].pcireloc && c.dos == good[i].dos);
    }
    for (i = 0; i < COUNT(bad); ++i)
        check("parse reject", bad[i].line,
              parse(bad[i].entry, bad[i].line, "", &c) == S_PARSE_SYNTAX);
    check("parse reject", "O on NT",
          parse(S_ENTRY_NT, "/O", "/NORELOC", &c) == S_PARSE_SYNTAX);
}

static int action_at(const SDispatch *d, SAction action)
{
    unsigned i;

    for (i = 0; i < d->count && i < S_MAX_ACTIONS; ++i)
        if (d->actions[i] == action)
            return (int)i;
    return -1;
}

#define TRACE(a) (1u << (a))
#define TARGET TRACE(S_ACTION_TARGET_PROMPT)
#define READ TRACE(S_ACTION_INVENTORY)
#define LOCK TRACE(S_ACTION_LOCK)
#define OWNER TRACE(S_ACTION_OWNER_CHECK)
#define PLAN TRACE(S_ACTION_PLAN_CHECK)
#define WARN TRACE(S_ACTION_OUTAGE_WARNING)
#define CONFIRM TRACE(S_ACTION_CONFIRM_INPUT)
#define WRITE (TRACE(S_ACTION_OPEN_LOG) | TRACE(S_ACTION_START_WORKER))
#define READY (READ | LOCK | OWNER | PLAN)
#define EVERYTHING (READY | WARN | CONFIRM | WRITE)

static int matches_dispatch(const SDispatch *d, unsigned expected)
{
    static const SAction order[] = {
        S_ACTION_USAGE, S_ACTION_TARGET_PROMPT, S_ACTION_INVENTORY,
        S_ACTION_LOCK, S_ACTION_OWNER_CHECK, S_ACTION_PLAN_CHECK,
        S_ACTION_OUTAGE_WARNING, S_ACTION_CONFIRM_INPUT,
        S_ACTION_OPEN_LOG, S_ACTION_START_WORKER
    };
    unsigned i, pos;

    pos = 0;
    for (i = 0; i < COUNT(order); ++i) {
        if (expected & TRACE(order[i])) {
            if (pos >= d->count || d->actions[pos] != order[i])
                return 0;
            ++pos;
        }
    }
    return pos == d->count;
}

static void dispatch(void)
{
    static const struct {
        const char *name;
        SEntry entry;
        unsigned flags;
        SMode mode;
        SContinuation continuation;
        char drive, recorded;
        int match, owner, stand_down, outage, keyboard, pointer;
        SConfirmation confirmation;
        int result;
        unsigned actions;
    } cases[] = {
        { "help first", S_ENTRY_DOS_SETUP, S_FLAG_HELP | S_FLAG_LIST | S_FLAG_YES,
          S_MODE_DOS, S_NEW, 0, 0, 0, 1, 1, 1, 0, 0, S_INPUT_UNCONFIRMED,
          0, TRACE(S_ACTION_USAGE) },
        { "preview ahead of silence and log", S_ENTRY_DOS_SETUP,
          S_FLAG_LIST | S_FLAG_YES | S_FLAG_UNATTENDED, S_MODE_DOS, S_NEW,
          0, 0, 1, 0, 0, 0, 1, 1, S_INPUT_UNCONFIRMED, 0, READ },
        { "preview shows outage without prompt", S_ENTRY_9X_WIN, S_FLAG_LIST,
          S_MODE_NONE, S_NEW, 0, 0, 1, 0, 0, 1, 0, 0, S_INPUT_UNCONFIRMED,
          0, READ | WARN },
        { "wrong running tree", S_ENTRY_9X_BOX, S_FLAG_LIST, S_MODE_NONE,
          S_NEW, 0, 0, 0, 0, 0, 0, 1, 1, S_INPUT_UNCONFIRMED, 1, 0 },
        { "DOS YES needs boot drive", S_ENTRY_DOS_SETUP, S_FLAG_YES, S_MODE_DOS,
          S_NEW, 0, 0, 1, 0, 0, 0, 1, 1, S_INPUT_UNCONFIRMED, 1, 0 },
        { "DOS unattended needs boot drive", S_ENTRY_DOS_INST, S_FLAG_UNATTENDED,
          S_MODE_DOS, S_NEW, 0, 0, 1, 0, 0, 0, 1, 1, S_INPUT_UNCONFIRMED, 1, 0 },
        { "DOS selected boot drive", S_ENTRY_DOS_SETUP, S_FLAG_YES, S_MODE_DOS,
          S_NEW, 'C', 0, 1, 0, 0, 0, 1, 1, S_INPUT_UNCONFIRMED, 0, READY | WRITE },
        { "DOS apply without surviving pointer", S_ENTRY_DOS_SETUP,
          S_FLAG_YES, S_MODE_DOS, S_NEW, 'C', 0, 1, 0, 0, 0, 1, 0,
          S_INPUT_UNCONFIRMED, 1, READY },
        { "DOS apply without surviving keyboard", S_ENTRY_DOS_SETUP,
          S_FLAG_YES, S_MODE_DOS, S_NEW, 'C', 0, 1, 0, 0, 0, 0, 1,
          S_INPUT_UNCONFIRMED, 1, READY },
        { "DOS interactive target prompt", S_ENTRY_DOS_SETUP, 0, S_MODE_DOS,
          S_NEW, 0, 0, 1, 0, 0, 0, 1, 1, S_INPUT_UNCONFIRMED, 0, TARGET },
        { "recorded continuation drive", S_ENTRY_DOS_INST, S_FLAG_UNATTENDED,
          S_MODE_NONE, S_RESUME, 0, 'D', 1, 0, 0, 0, 1, 1, S_INPUT_UNCONFIRMED,
          0, READY | WRITE },
        { "enhanced Step A refusal", S_ENTRY_DOS_SETUP, 0, S_MODE_ENH,
          S_NEW, 'C', 0, 1, 0, 0, 0, 1, 1, S_INPUT_UNCONFIRMED, 1, READ },
        { "competing owner precedes warning", S_ENTRY_9X_WIN, S_FLAG_YES,
          S_MODE_NONE, S_NEW, 0, 0, 1, 1, 0, 1, 1, 1, S_INPUT_UNCONFIRMED,
          5, READ | LOCK | OWNER },
        { "stand-down precedes warning", S_ENTRY_9X_WIN, S_FLAG_UNATTENDED,
          S_MODE_NONE, S_NEW, 0, 0, 1, 0, 1, 1, 1, 1, S_INPUT_UNCONFIRMED,
          5, READ | LOCK | OWNER },
        { "YES still needs confirmation", S_ENTRY_9X_WIN, S_FLAG_YES,
          S_MODE_NONE, S_NEW, 0, 0, 1, 0, 0, 1, 1, 1, S_INPUT_UNCONFIRMED,
          1, READY | WARN | CONFIRM },
        { "declined confirmation", S_ENTRY_9X_WIN, 0,
          S_MODE_NONE, S_NEW, 0, 0, 1, 0, 0, 1, 1, 1, S_INPUT_DECLINED,
          1, READY | WARN | CONFIRM },
        { "unattended refuses at warning", S_ENTRY_9X_WIN,
          S_FLAG_UNATTENDED | S_FLAG_YES, S_MODE_NONE, S_NEW, 0, 0, 1,
          0, 0, 1, 1, 1, S_INPUT_CONFIRMED, 1, READY | WARN },
        { "missing pointer", S_ENTRY_9X_WIN, S_FLAG_YES,
          S_MODE_NONE, S_NEW, 0, 0, 1, 0, 0, 1, 1, 0, S_INPUT_CONFIRMED,
          1, READY | WARN },
        { "missing keyboard", S_ENTRY_9X_WIN, S_FLAG_YES,
          S_MODE_NONE, S_NEW, 0, 0, 1, 0, 0, 1, 0, 1, S_INPUT_CONFIRMED,
          1, READY | WARN },
        { "confirmed input before log and worker", S_ENTRY_9X_WIN, S_FLAG_YES,
          S_MODE_NONE, S_NEW, 0, 0, 1, 0, 0, 1, 1, 1, S_INPUT_CONFIRMED,
          0, EVERYTHING }
    };
    SCommand c;
    SFacts f;
    SDispatch d;
    unsigned i;
    int status;

    for (i = 0; i < COUNT(cases); ++i) {
        memset(&c, 0, sizeof(c));
        memset(&f, 0, sizeof(f));
        memset(&d, 0, sizeof(d));
        c.entry = cases[i].entry;
        c.mode = cases[i].mode;
        c.flags = cases[i].flags;
        c.continuation = cases[i].continuation;
        c.boot_drive = cases[i].drive;
        c.log = span("C:\\setup.log");
        c.windows = span(c.entry == S_ENTRY_9X_BOX || c.mode == S_MODE_ENH ||
                         c.continuation != S_NEW ? "C:\\WIN" : "");
        f.target_matches = cases[i].match;
        f.recorded_drive = cases[i].recorded;
        f.plan_admitted = 1;
        f.competing_owner = cases[i].owner;
        f.incomplete_stand_down = cases[i].stand_down;
        f.outage = cases[i].outage;
        f.keyboard_survives = cases[i].keyboard;
        f.pointer_survives = cases[i].pointer;
        f.confirmation = cases[i].confirmation;
        status = setup_select(&c, &f, &d);
        check("dispatch", cases[i].name,
              status == (cases[i].result ? S_SELECT_REFUSED : S_SELECT_OK) &&
              d.result == cases[i].result && matches_dispatch(&d, cases[i].actions) &&
              (!cases[i].recorded || d.boot_drive == cases[i].recorded));
        if (cases[i].actions == TARGET) {
            c.boot_drive = 'D';
            status = setup_select(&c, &f, &d);
            check("dispatch", "DOS target reselected after prompt",
                  status == S_SELECT_OK && d.result == 0 &&
                  d.boot_drive == 'D' && matches_dispatch(&d, READY | WRITE));
        }
    }
}

typedef struct {
    SSpan expected;
    unsigned calls;
    int accepted;
} DeviceProbe;

static int device_probe(void *context, SSpan tail)
{
    DeviceProbe *probe;

    probe = context;
    ++probe->calls;
    return same(probe->expected, tail) && probe->accepted;
}

static void device_tails(void)
{
    static const struct {
        const char *name, *tail;
        int admitted;
    } cases[] = {
        { "prefix, commas and colon suffix", "-NoI2c:value,/NORELOC  /ALL", 1 },
        { "23-byte split", "12345678901234567890123-NOI2C", 1 },
        { "effective inherited conflict", " -NOI2C:value", 0 },
        { "95 bytes", NULL, 1 },
        { "96 bytes", NULL, 0 }
    };
    SCommand c;
    SFacts f;
    SDispatch d;
    DeviceProbe probe;
    char full[97];
    unsigned i;
    int status;

    memset(full, 'x', sizeof(full));
    memset(&f, 0, sizeof(f));
    f.target_matches = f.plan_admitted = 1;
    f.keyboard_survives = f.pointer_survives = 1;
    f.device_valid = device_probe;
    f.device_context = &probe;
    for (i = 0; i < COUNT(cases); ++i) {
        memset(&c, 0, sizeof(c));
        memset(&d, 0, sizeof(d));
        full[95] = cases[i].admitted ? '\0' : 'x';
        full[96] = '\0';
        probe.expected = span(cases[i].tail != NULL ? cases[i].tail : full);
        probe.accepted = cases[i].admitted || cases[i].tail == NULL;
        probe.calls = 0;
        c.entry = S_ENTRY_DOS_SETUP;
        c.mode = S_MODE_DOS;
        c.boot_drive = 'C';
        c.device_tail = probe.expected;
        status = setup_select(&c, &f, &d);
        check("DEVICE", cases[i].name,
              status == (cases[i].admitted ? S_SELECT_OK : S_SELECT_REFUSED) &&
              d.result == (cases[i].admitted ? 0 : 1) && probe.calls == 1 &&
              (action_at(&d, S_ACTION_START_WORKER) >= 0) == cases[i].admitted);
    }
}


static void pending_preview(void)
{
    static const SContinuation pending[] = { S_VERIFY, S_RECOVER };
    static const char *const next[] = {
        "C:\\RDC\\SETUP.EXE /VERIFY", "C:\\RDC\\SETUP.EXE /RECOVER"
    };
    SCommand c;
    SFacts f;
    SDispatch d;
    unsigned i;
    int status;

    memset(&c, 0, sizeof(c));
    memset(&f, 0, sizeof(f));
    c.entry = S_ENTRY_9X_WIN;
    c.flags = S_FLAG_LIST | S_FLAG_YES | S_FLAG_UNATTENDED;
    c.log = span("C:\\setup.log");
    f.target_matches = 1;
    for (i = 0; i < COUNT(pending); ++i) {
        memset(&d, 0, sizeof(d));
        f.pending_action = pending[i];
        f.next_command = span(next[i]);
        status = setup_select(&c, &f, &d);
        check("preview", next[i], status == S_SELECT_OK && d.result == 0 &&
              matches_dispatch(&d, READ) && d.pending_action == pending[i] &&
              same(d.next_command, f.next_command));
    }
}

static void entry_prerequisites(void)
{
    static const struct {
        const char *name, *line;
        SEntry entry;
        int eligible, keep, admitted, result;
    } cases[] = {
        { "Y requires boot drive", "/Y|/MODE:DOS", S_ENTRY_DOS_SETUP, 0, 0, 1, 1 },
        { "Y with boot drive", "/Y|/MODE:DOS|/BOOT:C:", S_ENTRY_DOS_SETUP, 0, 0, 1, 0 },
        { "eligible 95/98 DOS component", "/DOS", S_ENTRY_9X_WIN, 1, 0, 1, 0 },
        { "Me DOS offer refused", "/DOS", S_ENTRY_9X_WIN, 0, 0, 1, 1 },
        { "Me NODOS offer refused", "/NODOS", S_ENTRY_9X_WIN, 0, 0, 1, 1 },
        { "unproved retained files", "/K|/MODE:DOS|/BOOT:C:", S_ENTRY_DOS_UNIN,
          0, 0, 1, 1 },
        { "proven early Windows keep", "/K|/MODE:REAL|/W:C:\\WIN|/BOOT:C:",
          S_ENTRY_DOS_UNIN, 0, 1, 1, 0 },
        { "unadmitted plan", "/YES", S_ENTRY_9X_WIN, 0, 0, 0, 1 }
    };
    SCommand c;
    SFacts f;
    SDispatch d;
    unsigned i;
    int status;

    for (i = 0; i < COUNT(cases); ++i) {
        memset(&f, 0, sizeof(f));
        memset(&d, 0, sizeof(d));
        f.target_matches = 1;
        f.eligible_dos_profile = cases[i].eligible;
        f.keep_admitted = cases[i].keep;
        f.plan_admitted = cases[i].admitted;
        f.keyboard_survives = f.pointer_survives = 1;
        f.outage = !cases[i].admitted;
        status = parse(cases[i].entry, cases[i].line, "", &c);
        if (status == S_PARSE_OK)
            status = setup_select(&c, &f, &d);
        else
            status = S_SELECT_UNIMPLEMENTED;
        check("entry", cases[i].name,
              status == (cases[i].result ? S_SELECT_REFUSED : S_SELECT_OK) &&
              d.result == cases[i].result &&
              (action_at(&d, S_ACTION_START_WORKER) < 0) == cases[i].result &&
              (action_at(&d, S_ACTION_OUTAGE_WARNING) < 0));
    }
}


static void results(void)
{
    static const int unchanged[6][6] = {
        { 0, 1, 2, 3, 4, 5 },
        { 1, 1, 2, 1, 4, 5 },
        { 2, 2, 2, 2, 2, 2 },
        { 3, 1, 2, 3, 4, 5 },
        { 4, 4, 2, 4, 4, 4 },
        { 5, 5, 2, 5, 4, 5 }
    };
    static const struct {
        const char *name;
        SResult targets[3];
        int expected;
    } mixes[] = {
        { "changed without restart and owner refusal", {{0,1},{5,0},{0,0}}, 5 },
        { "changed without restart and input refusal", {{0,1},{1,0},{0,0}}, 1 },
        { "changed on retry plus separate restart and refusal", {{0,1},{3,0},{5,0}}, 3 },
        { "unchanged restart plus refusal", {{0,0},{3,0},{1,0}}, 1 },
        { "staged handoff above changed restart", {{4,0},{3,1},{5,0}}, 4 },
        { "residual work above pending retry", {{4,0},{2,1},{3,1}}, 2 }
    };
    SResult r[3];
    unsigned a, b, bits, i;
    int expected, actual;
    char label[48];

    check("result", "empty", setup_result(NULL, 0) == 0);
    for (a = 0; a < 6; ++a) {
        for (b = 0; b < 6; ++b) {
            for (bits = 0; bits < 4; ++bits) {
                r[0].code = (SResultCode)a;
                r[0].changed = (bits & 1u) != 0;
                r[1].code = (SResultCode)b;
                r[1].changed = (bits & 2u) != 0;
                expected = unchanged[a][b];
                if (bits && (a == 3 || b == 3) &&
                    (expected == 1 || expected == 5))
                    expected = 3;
                actual = setup_result(r, 2);
                sprintf(label, "%u/%d + %u/%d expected %d",
                        a, (bits & 1u) != 0, b, (bits & 2u) != 0, expected);
                check("result pair", label,
                      actual == expected && r[0].code == (SResultCode)a &&
                      r[1].code == (SResultCode)b &&
                      r[0].changed == ((bits & 1u) != 0) &&
                      r[1].changed == ((bits & 2u) != 0));
            }
        }
    }
    for (i = 0; i < COUNT(mixes); ++i)
        check("result mix", mixes[i].name,
              setup_result(mixes[i].targets, 3) == mixes[i].expected);
}

typedef struct {
    SPlan plan;
    SManifest manifest;
    SInventory inventory;
    SEffect effect[2], rule;
    SObserved observed, registration_observed[3];
    SDeviceInstance devices[2];
    SSpan references[3];
    SChange children[3], inverses[3], rule_children[3], rule_inverses[3];
} PlanFixture;

static PlanFixture f;

static void inverse(SChange *out, const SChange *change)
{
    *out = *change;
    out->before = change->after;
    out->after = change->before;
}

static void seal_fixture(PlanFixture *f)
{
    SEffect *e;

    e = &f->effect[0];
    inverse(&e->inverse, &e->forward);
    f->rule = *e;
    f->observed.object = e->forward.object;
    f->observed.current = e->forward.before;
    f->observed.owner = e->owner_before;
    f->observed.first_original = e->first_original;
    f->observed.pre_run = e->pre_run;
    f->observed.reference_scope = e->reference_scope;
}

static void legacy(PlanFixture *f, unsigned relocation)
{
    SEffect *e;

    memset(f, 0, sizeof(*f));
    f->plan.version = SP_VERSION;
    f->plan.operation = S_UPGRADE;
    f->plan.target.row = SP_NT4;
    f->plan.target.arch = SP_X86;
    f->plan.target.installation = span("C:\\WINNT");
    f->plan.target.volume = span("boot-vol-1");
    f->plan.target.registry_view = span("native-x86");
    f->plan.target.control_set = span("ControlSet001");
    f->plan.target.select_snapshot = span("Current=1;Default=1;LastKnownGood=2");
    f->plan.manifest = span("legacy-manifest-v1");
    f->plan.inventory = span("inventory-generation-2");
    f->plan.source = span("source-content-a");
    f->plan.rights = span("administrator");
    f->plan.space = span("space-verified");
    f->plan.filesystem = span("ntfs-admitted");
    f->plan.boot = span("boot-evidence");
    f->plan.effects = f->effect;
    f->plan.effect_count = 1;
    f->manifest.identity = f->plan.manifest;
    f->manifest.source = f->plan.source;
    f->manifest.row = f->plan.target.row;
    f->manifest.arch = f->plan.target.arch;
    f->manifest.rules = &f->rule;
    f->manifest.rule_count = 1;
    f->inventory.identity = f->plan.inventory;
    f->inventory.target = f->plan.target;
    f->inventory.rights = f->plan.rights;
    f->inventory.space = f->plan.space;
    f->inventory.filesystem = f->plan.filesystem;
    f->inventory.boot = f->plan.boot;
    f->inventory.row_admitted = 1;
    f->inventory.stand_down_complete = 1;
    f->inventory.alternate_paths_safe = 1;
    f->inventory.input_boot_proved = 1;
    f->inventory.worker = span("C:\\Program Files\\RDC\\SETUP.EXE");
    f->inventory.objects = &f->observed;
    f->inventory.object_count = 1;
    f->references[0] = span("original:absent");
    f->references[1] = span("pre-run:absent");
    f->references[2] = span("provider-owner");
    f->inventory.references = f->references;
    f->inventory.reference_count = COUNT(f->references);

    e = &f->effect[0];
    e->rule = span("legacy-relocation");
    e->operation = f->plan.operation;
    e->forward.object.kind = SP_PARAMETER;
    e->forward.object.scope = SP_CONTROL_SET;
    e->forward.object.object = span(relocation == 2 ?
        "ControlSet001\\Services\\platrel\\Parameters" :
        "ControlSet001\\Services\\plati2c\\Parameters");
    e->forward.object.field = span("PciReloc");
    e->forward.before.presence = SP_ABSENT;
    e->forward.after.presence = SP_PRESENT;
    e->forward.after.data.value.type = SP_DWORD;
    e->forward.after.data.value.dword = relocation;
    e->owner_after = f->references[2];
    e->first_original = f->references[0];
    e->pre_run = f->references[1];
    e->reference_scope = e->forward.object.object;
    seal_fixture(f);
}

static void wdm(PlanFixture *f)
{
    SEffect *e;

    legacy(f, 0);
    f->plan.target.row = f->manifest.row = f->inventory.target.row = SP_XP64;
    f->plan.target.arch = f->manifest.arch = f->inventory.target.arch = SP_X64;
    f->plan.target.registry_view = f->inventory.target.registry_view = span("native-x64");
    f->inventory.catalog_trusted = 1;
    f->inventory.prompt = SP_IGNORE;
    f->plan.unattended = 1;

    e = &f->effect[0];
    e->rule = span("wdm-controller-package");
    e->forward.object.kind = SP_PACKAGE;
    e->forward.object.scope = SP_SHARED;
    e->forward.object.object = span("C:\\WINNT\\INF\\oem12.inf");
    e->forward.object.field = span("");
    memset(&e->forward.after, 0, sizeof(e->forward.after));
    e->forward.after.presence = SP_PRESENT;
    e->forward.after.data.package.ids = span("PCI\\VEN_8086&DEV_9C61");
    e->forward.after.data.package.section = span("PLATI2C.NTamd64");
    e->forward.after.data.package.sys = span("sys-a");
    e->forward.after.data.package.inf = span("inf-a");
    e->forward.after.data.package.catalog = span("cat-a");
    e->forward.after.data.package.published_inf = e->forward.object.object;
    e->forward.after.data.package.native_artifacts = span("package-a");
    e->forward.after.data.package.arch = SP_X64;
    e->reference_scope = span("package-a");
    seal_fixture(f);
}

static void registration_at(PlanFixture *f, const char *path)
{
    SEffect *e;
    SState *s;
    static const char *const fields[] = { "worker", "removal_command", "add_remove" };
    unsigned i;

    legacy(f, 0);
    e = &f->effect[0];
    e->rule = span("platform-registration");
    e->forward.object.kind = SP_REGISTRATION;
    e->forward.object.object = span(path);
    e->forward.object.field = span("");
    s = &e->forward.after;
    memset(s, 0, sizeof(*s));
    s->presence = SP_PRESENT;
    s->data.registration.worker = f->inventory.worker;
    s->data.registration.removal_command =
        span("\"C:\\Program Files\\RDC\\SETUP.EXE\" /UNINSTALL");
    s->data.registration.add_remove = span("RDC Platform");
    e->reference_scope = e->forward.object.object;
    for (i = 0; i < COUNT(fields); ++i) {
        f->children[i] = e->forward;
        f->children[i].object.field = span(fields[i]);
        if (i != 0)
            f->children[i].after.data.registration.worker = span("");
        if (i != 1)
            f->children[i].after.data.registration.removal_command = span("");
        if (i != 2)
            f->children[i].after.data.registration.add_remove = span("");
        inverse(&f->inverses[i], &f->children[i]);
        f->rule_children[i] = f->children[i];
        f->rule_inverses[i] = f->inverses[i];
    }
    e->children = f->children;
    e->inverse_children = f->inverses;
    e->child_count = e->inverse_child_count = COUNT(fields);
    seal_fixture(f);
    f->rule.children = f->rule_children;
    f->rule.inverse_children = f->rule_inverses;
    for (i = 0; i < COUNT(fields); ++i) {
        f->registration_observed[i] = f->observed;
        f->registration_observed[i].object = f->children[i].object;
    }
    f->inventory.objects = f->registration_observed;
    f->inventory.object_count = COUNT(f->registration_observed);
}

static void registration(PlanFixture *f)
{
    registration_at(f, "sOfTwArE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\RDC Platform");
}

static void schema_check(PlanFixture *f, const char *name, SPlanStatus status)
{
    check("schema", name, sp_validate(&f->plan, &f->manifest, &f->inventory)
          == status);
}

static void forbidden(SChange *change, const char *object, const char *field)
{
    change->object.kind = SP_PARAMETER;
    change->object.object = span(object);
    change->object.field = span(field);
}

static void schema(void)
{
    static const struct {
        const char *object, *field;
    } banned[] = {
        { "ControlSet001\\Services\\plati2c\\Parameters", "ConnectMultiplePorts" },
        { "ControlSet001\\Services\\i8042prt", "Start" },
        { "ControlSet001\\Services\\Pointer Port\\Parameters", "Settings" },
        { "ControlSet001\\Control\\Class\\Mouse", "UpperFilters" }
    };
    static const char *const registration_keys[] = {
        "Software\\Microsoft\\Windows\\CurrentVersion\\Run",
        "Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce",
        "Software\\Microsoft\\Windows\\CurrentVersion\\RunOnceEx\\RDC",
        "Software\\Microsoft\\Windows\\CurrentVersion\\RunServices",
        "Software\\Microsoft\\Windows\\CurrentVersion\\RunServicesOnce",
        "Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon",
        "Software\\Microsoft\\Active Setup\\Installed Components\\RDC",
        "Software\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\RDC",
        "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
        "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\RDC\\Extra",
        "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Run",
        "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Winlogon"
    };
    SEffect *e;
    unsigned i;

    e = &f.effect[0];
    for (i = 0; i < 3; ++i) {
        static const char *const scopes[] = { "legacy no move", "legacy local",
                                             "legacy boot-wide" };
        legacy(&f, i);
        schema_check(&f, scopes[i], SP_OK);
    }
    legacy(&f, 1);
    f.plan.operation = S_UNINSTALL;
    schema_check(&f, "removal cannot add legacy relocation", SP_SCHEMA);
    e->operation = S_UNINSTALL;
    schema_check(&f, "effect cannot override the manifest operation", SP_SCHEMA);
    f.plan.operation = e->operation = f.rule.operation = S_INSTALL;
    schema_check(&f, "install-only rule authorizes install", SP_OK);
    f.plan.operation = e->operation = S_UPGRADE;
    schema_check(&f, "install-only rule refuses upgrade", SP_SCHEMA);
    f.plan.operation = e->operation = S_UNINSTALL;
    e->forward = e->inverse;
    e->owner_before = f.references[2];
    e->owner_after = span("");
    seal_fixture(&f);
    schema_check(&f, "removal rule authorizes owned withdrawal", SP_OK);

    wdm(&f);
    e->forward.object.kind = SP_PRIVATE_SETTING;
    e->forward.object.scope = SP_INSTANCE;
    e->forward.object.object = span("HID\\VID_1234&PID_4321\\MOUSE");
    e->forward.object.field = span("Sensitivity");
    e->reference_scope = e->forward.object.object;
    memset(&e->forward.after.data, 0, sizeof(e->forward.after.data));
    e->forward.after.data.value.type = SP_DWORD;
    e->forward.after.data.value.dword = 1;
    seal_fixture(&f);
    f.inventory.devices = f.devices;
    f.inventory.device_count = 1;
    f.devices[0].instance = e->forward.object.object;
    f.devices[0].device_class = SP_INPUT_DEVICE;
    schema_check(&f, "manifest cannot authorize mouse setting", SP_SCHEMA);
    e->forward.object.object = span("PCI\\VEN_8086&DEV_9C61\\3&1234&0&A0");
    e->reference_scope = e->forward.object.object;
    seal_fixture(&f);
    f.devices[0].device_class = SP_PLATFORM_CONTROLLER;
    schema_check(&f, "setting must match the admitted controller instance", SP_SCHEMA);
    f.devices[0].instance = e->forward.object.object;
    schema_check(&f, "admitted controller private setting", SP_OK);
    f.devices[1] = f.devices[0];
    f.devices[1].device_class = SP_INPUT_DEVICE;
    f.inventory.device_count = 2;
    schema_check(&f, "ambiguous controller identity refuses setting", SP_SCHEMA);

    wdm(&f);
    schema_check(&f, "admitted native WDM package under Ignore", SP_OK);
    e->forward.before = e->forward.after;
    e->owner_before = e->owner_after;
    seal_fixture(&f);
    f.observed.other_references = 1;
    schema_check(&f, "unchanged package with sibling reuse", SP_OK);
    wdm(&f);
    f.inventory.prompt = SP_WARN;
    f.plan.unattended = 0;
    schema_check(&f, "interactive Warn", SP_OK);
    f.plan.unattended = 1;
    schema_check(&f, "unattended Warn", SP_PREREQUISITE);
    f.inventory.prompt = SP_BLOCK;
    f.plan.unattended = 0;
    schema_check(&f, "interactive Block", SP_PREREQUISITE);
    wdm(&f);
    f.inventory.catalog_trusted = 0;
    schema_check(&f, "untrusted catalog", SP_PREREQUISITE);
    wdm(&f);
    f.plan.target.row = f.inventory.target.row = f.manifest.row = SP_SERVER_2003;
    f.inventory.row_admitted = 0;
    schema_check(&f, "held NT row", SP_PREREQUISITE);

    for (i = 0; i < COUNT(registration_keys); ++i) {
        registration_at(&f, registration_keys[i]);
        schema_check(&f, registration_keys[i], SP_SCHEMA);
    }
    registration(&f);
    schema_check(&f, "canonical worker and three registration children", SP_OK);
    e->forward.after.data.registration.removal_command =
        span("\"C:\\Program Files\\RDC\\SETUP.EXE\" /uninstall");
    inverse(&e->inverse, &e->forward);
    f.rule.forward = e->forward;
    f.rule.inverse = e->inverse;
    schema_check(&f, "manifest endorses wrong removal command bytes", SP_SCHEMA);
    registration(&f);
    --e->inverse_child_count;
    schema_check(&f, "registration missing inverse child", SP_SCHEMA);

    registration(&f);
    e->forward.before = e->forward.after;
    e->owner_before = e->owner_after;
    inverse(&e->inverse, &e->forward);
    f.rule.forward = e->forward;
    f.rule.inverse = e->inverse;
    f.rule.owner_before = e->owner_before;
    f.children[0].before = f.children[0].after;
    inverse(&f.inverses[0], &f.children[0]);
    f.rule_children[0] = f.children[0];
    f.rule_inverses[0] = f.inverses[0];
    f.registration_observed[0].current = f.children[0].before;
    f.registration_observed[0].owner = e->owner_after;
    f.inventory.objects = f.registration_observed;
    f.inventory.object_count = COUNT(f.registration_observed);
    schema_check(&f, "registration can start with worker already copied", SP_OK);

    registration(&f);
    f.registration_observed[0].current = f.children[0].after;
    f.registration_observed[0].owner = e->owner_after;
    check("guard", "pending registration write uses only its own before state",
          sp_guard_child(e, &f.manifest, &f.inventory, SP_FORWARD, 1) == SP_GUARD_OK);
    check("guard", "worker inverse with registration siblings still absent",
          sp_guard_child(e, &f.manifest, &f.inventory, SP_INVERSE, 0) == SP_GUARD_OK);
    check("guard", "absent registration child cannot run inverse",
          sp_guard_child(e, &f.manifest, &f.inventory, SP_INVERSE, 1) ==
          SP_GUARD_BLOCKED);
    f.inventory.sole_input_route = 1;
    check("guard", "registration inverse preserves input",
          sp_guard_child(e, &f.manifest, &f.inventory, SP_INVERSE, 0) ==
          SP_GUARD_BLOCKED);
    f.inventory.sole_input_route = 0;
    f.registration_observed[0].owner = span("foreign");
    check("guard", "foreign worker blocks its inverse",
          sp_guard_child(e, &f.manifest, &f.inventory, SP_INVERSE, 0) ==
          SP_GUARD_BLOCKED);

    for (i = 0; i < COUNT(banned); ++i) {
        legacy(&f, 0);
        forbidden(&e->forward, banned[i].object, banned[i].field);
        seal_fixture(&f);
        schema_check(&f, banned[i].field, SP_SCHEMA);
    }
    legacy(&f, 0);
    f.rule.forward.object.field = span("ConnectMultiplePorts");
    schema_check(&f, "ConnectMultiplePorts in supplied manifest alone", SP_SCHEMA);
    legacy(&f, 0);
    e->inverse.object.field = span("ConnectMultiplePorts");
    f.rule.inverse = e->inverse;
    schema_check(&f, "ConnectMultiplePorts in inverse", SP_SCHEMA);

    registration(&f);
    f.children[2].object.field = span("shell");
    inverse(&f.inverses[2], &f.children[2]);
    f.rule_children[2] = f.children[2];
    f.rule_inverses[2] = f.inverses[2];
    schema_check(&f, "extra shell child", SP_SCHEMA);
    registration(&f);
    f.children[2].object.field = span("agent");
    inverse(&f.inverses[2], &f.children[2]);
    f.rule_children[2] = f.children[2];
    f.rule_inverses[2] = f.inverses[2];
    schema_check(&f, "extra agent child", SP_SCHEMA);
    registration(&f);
    forbidden(&f.children[2], "ControlSet001\\Services\\i8042prt", "Start");
    f.rule_children[2] = f.children[2];
    schema_check(&f, "input child", SP_SCHEMA);

    wdm(&f);
    f.children[0].before.presence = SP_ABSENT;
    f.children[0].after.presence = SP_PRESENT;
    f.children[0].after.data.value.type = SP_DWORD;
    forbidden(&f.children[0], "ControlSet001\\Services\\plati2c\\Parameters", "PciReloc");
    inverse(&f.inverses[0], &f.children[0]);
    e->children = f.children;
    e->inverse_children = f.inverses;
    e->child_count = e->inverse_child_count = 1;
    seal_fixture(&f);
    schema_check(&f, "implicit INF PciReloc forward write", SP_SCHEMA);
    f.children[0].object.field = span("ApprovedPrivateValue");
    schema_check(&f, "implicit INF PciReloc inverse write", SP_SCHEMA);

    legacy(&f, 1);
    e->forward.object.object = span("ControlSet001\\Services\\other\\Parameters");
    seal_fixture(&f);
    schema_check(&f, "Parameters for other service", SP_SCHEMA);
    legacy(&f, 1);
    e->forward.object.kind = (SKind)99;
    seal_fixture(&f);
    schema_check(&f, "unknown effect tag", SP_SCHEMA);
    legacy(&f, 1);
    e->forward.object.field = span("*");
    seal_fixture(&f);
    schema_check(&f, "non-enumerable selector", SP_SCHEMA);
    legacy(&f, 1);
    f.effect[1] = *e;
    f.plan.effect_count = 2;
    schema_check(&f, "duplicate effect", SP_SCHEMA);
    f.effect[1].forward.object.object = span("ControlSet001\\Services\\PLATI2C\\Parameters");
    inverse(&f.effect[1].inverse, &f.effect[1].forward);
    schema_check(&f, "case alias overlap", SP_SCHEMA);
    legacy(&f, 1);
    f.plan.version = SP_VERSION + 1;
    schema_check(&f, "unknown schema version", SP_SCHEMA);
    legacy(&f, 1);
    f.manifest.identity = span("stale-manifest");
    schema_check(&f, "stale manifest", SP_SCHEMA);
    legacy(&f, 1);
    f.plan.target.installation = span("C:\\OTHER");
    schema_check(&f, "wrong installation", SP_SCHEMA);
    legacy(&f, 1);
    f.plan.target.volume = span("boot-vol-2");
    schema_check(&f, "wrong boot volume", SP_SCHEMA);
    wdm(&f);
    f.plan.target.registry_view = span("wow64");
    schema_check(&f, "wrong registry view", SP_SCHEMA);
    legacy(&f, 1);
    e->pre_run = span("unresolved");
    schema_check(&f, "unresolved pre-run reference", SP_SCHEMA);
    legacy(&f, 1);
    e->inverse.after = e->forward.after;
    schema_check(&f, "inverse loses exact original absence", SP_SCHEMA);
    legacy(&f, 0);
    f.inventory.owner_conflict = 1;
    schema_check(&f, "installed disabled platnt", SP_OWNER);
    legacy(&f, 0);
    f.inventory.stand_down_complete = 0;
    schema_check(&f, "incomplete input handback", SP_OWNER);
}

static void guard_check(PlanFixture *f, const char *name,
                        SDirection direction, SGuardStatus status)
{
    check("guard", name, sp_guard(f->effect, &f->manifest, &f->inventory,
                                  direction) == status);
}

static void image(PlanFixture *f, SKind kind)
{
    SEffect *e;

    legacy(f, 0);
    e = &f->effect[0];
    e->forward.object.kind = kind;
    e->forward.object.scope = SP_SHARED;
    e->forward.object.field = span("");
    e->forward.after.presence = SP_PRESENT;
    memset(&e->forward.after.data, 0, sizeof(e->forward.after.data));
    if (kind == SP_IMAGE) {
        e->rule = span("legacy-image");
        e->forward.object.object = span("C:\\WINNT\\system32\\drivers\\plati2c.sys");
        e->forward.after.data.image.content = span("image-new");
        e->forward.after.data.image.arch = SP_X86;
        e->forward.before = e->forward.after;
        e->forward.before.data.image.content = span("image-old");
    } else {
        e->rule = span("legacy-service");
        e->forward.object.object = span("ControlSet001\\Services\\plati2c");
        e->forward.after.data.service.type = 1;
        e->forward.after.data.service.start = 1;
        e->forward.after.data.service.error_control = 1;
        e->forward.after.data.service.image_path = span("system32\\drivers\\plati2c.sys");
        e->forward.after.data.service.group = span("Base");
        e->forward.before = e->forward.after;
        e->forward.before.data.service.error_control = 0;
    }
    f->references[0] = span("owned-original");
    f->references[1] = span("owned-pre-run");
    e->first_original = f->references[0];
    e->pre_run = f->references[1];
    e->owner_before = e->owner_after;
    e->reference_scope = e->forward.object.object;
    seal_fixture(f);
}

static void guards(void)
{
    SEffect *e;

    e = &f.effect[0];
    legacy(&f, 1);
    f.observed.current = e->forward.after;
    f.observed.owner = e->owner_after;
    guard_check(&f, "restore owned absence", SP_INVERSE, SP_GUARD_OK);
    f.observed.owner = span("foreign-takeover");
    guard_check(&f, "fresh owner check catches takeover", SP_INVERSE, SP_GUARD_BLOCKED);

    wdm(&f);
    f.observed.current = e->forward.after;
    f.observed.owner = e->owner_after;
    guard_check(&f, "unreferenced INF withdrawal", SP_INVERSE, SP_GUARD_OK);
    f.observed.other_references = 1;
    guard_check(&f, "INF retirement with retained sibling", SP_INVERSE, SP_GUARD_BLOCKED);

    wdm(&f);
    f.inventory.input_boot_proved = 0;
    schema_check(&f, "unqueued package requires input survival", SP_PREREQUISITE);
    f.inventory.input_boot_proved = 1;
    f.inventory.sole_input_route = 1;
    f.observed.current = e->forward.after;
    f.observed.owner = e->owner_after;
    guard_check(&f, "unqueued package inverse preserves input", SP_INVERSE,
                SP_GUARD_BLOCKED);

    image(&f, SP_SERVICE);
    e->forward.after.data.service.image_path = span("system32\\drivers\\unrelated.sys");
    seal_fixture(&f);
    schema_check(&f, "legacy service image is provider-owned", SP_SCHEMA);

    image(&f, SP_SERVICE);
    e->forward.object.object = span("ControlSet001\\Services\\platrel");
    e->forward.after.data.service.start = 0;
    e->forward.after.data.service.group = span("Boot Bus Extender");
    e->forward.before = e->forward.after;
    e->forward.before.data.service.image_path = span("System32\\drivers\\platrel.sys");
    seal_fixture(&f);
    schema_check(&f, "legacy platrel rejects plati2c image", SP_SCHEMA);
    e->forward.after.data.service.image_path = e->forward.before.data.service.image_path;
    seal_fixture(&f);
    schema_check(&f, "legacy platrel admits its boot driver image", SP_OK);

    image(&f, SP_SERVICE);
    f.plan.target.row = f.manifest.row = f.inventory.target.row = SP_XP;
    f.inventory.catalog_trusted = 1;
    e->forward.before.data.service.start = 3;
    e->forward.before.data.service.group = span("");
    seal_fixture(&f);
    e->forward.after.data.service.group = span("");
    seal_fixture(&f);
    schema_check(&f, "WDM rejects system start", SP_SCHEMA);
    e->forward.after.data.service.start = 3;
    e->forward.after.data.service.group = span("Base");
    seal_fixture(&f);
    schema_check(&f, "WDM rejects Base group", SP_SCHEMA);
    e->forward.after.data.service.group = span("");
    seal_fixture(&f);
    schema_check(&f, "WDM admits demand start without group", SP_OK);
    e->forward.after.data.service.type = 16;
    seal_fixture(&f);
    schema_check(&f, "WDM rejects user-mode service type", SP_SCHEMA);

    image(&f, SP_SERVICE);
    schema_check(&f, "legacy service with exact older owned values", SP_OK);
    f.observed.current = e->forward.after;
    guard_check(&f, "exact old service restore", SP_INVERSE, SP_GUARD_OK);
    f.observed.other_references = 1;
    guard_check(&f, "old service restore with retained sibling", SP_INVERSE, SP_GUARD_BLOCKED);

    image(&f, SP_IMAGE);
    f.observed.current = e->forward.after;
    guard_check(&f, "exact old image restore", SP_INVERSE, SP_GUARD_OK);
    f.observed.other_references = 1;
    guard_check(&f, "old image restore with retained sibling", SP_INVERSE, SP_GUARD_BLOCKED);
    f.observed.other_references = 0;
    f.inventory.alternate_paths_safe = 0;
    guard_check(&f, "alternate boot set references image", SP_INVERSE, SP_GUARD_BLOCKED);

    image(&f, SP_IMAGE);
    f.inventory.input_boot_proved = 0;
    guard_check(&f, "publication alone cannot admit boot", SP_FORWARD, SP_GUARD_BLOCKED);
    f.inventory.input_boot_proved = 1;
    f.inventory.sole_input_route = 1;
    guard_check(&f, "sole verified input route", SP_FORWARD, SP_GUARD_BLOCKED);

    image(&f, SP_IMAGE);
    e->queue = span("queue-1");
    e->intended_boot = span("boot-2");
    e->intended_set = f.plan.target.control_set;
    e->effective_readback = span("loaded-image-new");
    f.rule = *e;
    guard_check(&f, "deferred effect admits staging before boot", SP_FORWARD, SP_GUARD_OK);
    f.inventory.consumed_queue = e->queue;
    f.inventory.effective_boot = e->intended_boot;
    f.inventory.effective_set = e->intended_set;
    check("guard", "queue admission alone",
          sp_verify(e, &f.manifest, &f.inventory) == SP_GUARD_BLOCKED);
    f.inventory.effective_readback = e->effective_readback;
    check("guard", "claimed readback cannot replace the intended live image",
          sp_verify(e, &f.manifest, &f.inventory) == SP_GUARD_BLOCKED);
    f.observed.current = e->forward.after;
    check("guard", "queue with intended effective readback",
          sp_verify(e, &f.manifest, &f.inventory) == SP_GUARD_OK);
    guard_check(&f, "inverse checks the effective image before changing it",
                SP_INVERSE, SP_GUARD_OK);
    f.inventory.consumed_queue = span("");
    guard_check(&f, "inverse cannot race a queued forward change",
                SP_INVERSE, SP_GUARD_BLOCKED);
    check("guard", "missing consumed queue cannot verify",
          sp_verify(e, &f.manifest, &f.inventory) == SP_GUARD_BLOCKED);
    f.inventory.consumed_queue = e->queue;
    f.inventory.effective_set = span("ControlSet002");
    check("guard", "readback from alternate boot set",
          sp_verify(e, &f.manifest, &f.inventory) == SP_GUARD_BLOCKED);
}


static void binding_guards(void)
{
    SEffect *e;

    wdm(&f);
    e = &f.effect[0];
    e->rule = span("wdm-controller-binding");
    e->forward.object.kind = SP_BINDING;
    e->forward.object.scope = SP_INSTANCE;
    e->forward.object.object = span("PCI\\VEN_8086&DEV_9C61\\3&1234&0&A0");
    e->reference_scope = e->forward.object.object;
    f.references[2] = span("C:\\WINNT\\INF\\oem12.inf");
    e->owner_after = f.references[2];
    memset(&e->forward.after.data, 0, sizeof(e->forward.after.data));
    e->forward.after.data.binding.ids = span("PCI\\VEN_8086&DEV_9C61");
    e->forward.after.data.binding.package = f.references[2];
    e->forward.after.data.binding.resources = span("native-resources-a");
    e->dependencies = &f.references[2];
    e->dependency_count = 1;
    seal_fixture(&f);
    f.devices[0].instance = e->forward.object.object;
    f.devices[0].device_class = SP_PLATFORM_CONTROLLER;
    f.inventory.devices = f.devices;
    f.inventory.device_count = 1;
    schema_check(&f, "instance binding with admitted package reference", SP_OK);

    f.observed.current = e->forward.after;
    f.observed.owner = e->owner_after;
    guard_check(&f, "instance-only binding inverse", SP_INVERSE, SP_GUARD_OK);
    f.inventory.input_boot_proved = 0;
    guard_check(&f, "unqueued binding withdrawal preserves input", SP_INVERSE,
                SP_GUARD_BLOCKED);
    f.inventory.input_boot_proved = 1;
    f.observed.other_references = 1;
    e->inverse.object.scope = SP_SHARED;
    e->inverse.object.object = span("ControlSet001\\Control\\Class\\Platform");
    e->inverse.object.field = span("shared-class");
    guard_check(&f, "shared class clearing with retained instance", SP_INVERSE,
                SP_GUARD_BLOCKED);
}

static void flat_pair(SProviderKind kind, SU32 ms, SU32 ls, SU32 caps)
{
    SProvider *p;

    memset(&f, 0, sizeof(f));
    f.manifest.identity = span("provider-media");
    f.manifest.i2c_binding = SP_I2C_FLAT_SUFFIX;
    f.manifest.require_live_flat = 1;
    p = &f.manifest.flat_provider;
    p->kind = kind;
    p->manifest = f.manifest.identity;
    p->image_hash = span("verified-image");
    p->owner = span("admitted-owner");
    p->version_present = kind == SP_PROVIDER_DOS ? SP_ABSENT : SP_PRESENT;
    p->version_ms = ms;
    p->version_ls = ls;
    p->capabilities_present = SP_PRESENT;
    p->capabilities = caps;
    if (kind == SP_PROVIDER_DOS) {
        p->core_manifest = p->manifest;
        p->core_hash = span("verified-core");
    }
    f.inventory.flat_provider = *p;
}

static void flat_status(const char *name, SPlanStatus expected)
{
    check("pairing", name, sp_pairing_check(&f.manifest, &f.inventory) == expected);
}

static void nt_pair(unsigned wdm_provider)
{
    SProvider *p = &f.manifest.nt_i2c_provider;

    f.manifest.i2c_binding = wdm_provider ? SP_I2C_NT_WDM : SP_I2C_NT_LEGACY;
    p->kind = wdm_provider ? SP_PROVIDER_NT_WDM : SP_PROVIDER_NT_LEGACY;
    p->manifest = f.manifest.identity;
    p->image_hash = span("actual-i2c-provider-hash");
    p->owner = span("admitted-owner");
    p->version_present = SP_PRESENT;
    p->version_ms = 2;
    f.inventory.nt_i2c_candidate = f.inventory.nt_i2c_live = *p;
    f.inventory.nt_i2c_transport = wdm_provider ?
        SP_TRANSPORT_WDM_QUERY : SP_TRANSPORT_LEGACY_IOCTL;
}

static void pairing_rollback(void)
{
    SEffect *e = &f.effect[0];

    image(&f, SP_IMAGE);
    nt_pair(0);
    schema_check(&f, "paired upgrade admits its owned image change", SP_OK);
    f.inventory.nt_i2c_transport = SP_TRANSPORT_ABSENT;
    schema_check(&f, "offline image admits upgrade before provider loads", SP_OK);
    guard_check(&f, "offline image admits forward write before provider loads",
                SP_FORWARD, SP_GUARD_OK);
    f.inventory.nt_i2c_candidate.image_hash = span("wrong-candidate");
    guard_check(&f, "changed offline candidate blocks an image write",
                SP_FORWARD, SP_GUARD_BLOCKED);
    f.inventory.nt_i2c_candidate = f.manifest.nt_i2c_provider;
    f.observed.current = e->forward.after;
    check("guard", "missing new logical IOCTL blocks live verification",
          sp_verify(e, &f.manifest, &f.inventory) == SP_GUARD_BLOCKED);
    f.inventory.nt_i2c_transport = SP_TRANSPORT_WDM_QUERY;
    check("guard", "wrong logical transport blocks live verification",
          sp_verify(e, &f.manifest, &f.inventory) == SP_GUARD_BLOCKED);
    f.inventory.nt_i2c_transport = SP_TRANSPORT_LEGACY_IOCTL;
    f.inventory.nt_i2c_live.image_hash = span("image-old");
    check("guard", "old loaded image blocks live verification",
          sp_verify(e, &f.manifest, &f.inventory) == SP_GUARD_BLOCKED);
    f.inventory.nt_i2c_live = f.manifest.nt_i2c_provider;
    check("guard", "loaded candidate with matching IOCTL passes Verify",
          sp_verify(e, &f.manifest, &f.inventory) == SP_GUARD_OK);
    f.inventory.nt_i2c_transport = SP_TRANSPORT_ABSENT;
    guard_check(&f, "saved image inverse can restore the prior provider",
                SP_INVERSE, SP_GUARD_OK);
    f.observed.owner = span("foreign");
    guard_check(&f, "missing IOCTL cannot excuse foreign image ownership",
                SP_INVERSE, SP_GUARD_BLOCKED);

    registration(&f);
    nt_pair(0);
    schema_check(&f, "paired registration admits its child writes", SP_OK);
    f.registration_observed[0].current = f.children[0].after;
    f.registration_observed[0].owner = e->owner_after;
    f.inventory.nt_i2c_transport = (SI2cTransport)0;
    check("guard", "missing new logical IOCTL permits an owned child inverse",
          sp_guard_child(e, &f.manifest, &f.inventory, SP_INVERSE, 0) ==
          SP_GUARD_OK);
    check("guard", "offline candidate admits a forward child before load",
          sp_guard_child(e, &f.manifest, &f.inventory, SP_FORWARD, 1) ==
          SP_GUARD_OK);
    f.inventory.nt_i2c_candidate.image_hash = span("wrong-candidate");
    check("guard", "changed offline candidate blocks a forward child",
          sp_guard_child(e, &f.manifest, &f.inventory, SP_FORWARD, 1) ==
          SP_GUARD_BLOCKED);

    image(&f, SP_IMAGE);
    nt_pair(0);
    f.plan.operation = e->operation = S_UNINSTALL;
    memset(&e->forward.after, 0, sizeof(e->forward.after));
    e->owner_after = span("");
    seal_fixture(&f);
    f.inventory.nt_i2c_transport = SP_TRANSPORT_ABSENT;
    memset(&f.inventory.nt_i2c_candidate, 0, sizeof(f.inventory.nt_i2c_candidate));
    memset(&f.inventory.nt_i2c_live, 0, sizeof(f.inventory.nt_i2c_live));
    schema_check(&f, "removal admits an owned image when the provider failed to load",
                 SP_OK);
    guard_check(&f, "dead provider permits owned withdrawal", SP_FORWARD, SP_GUARD_OK);
    f.observed.current = e->forward.after;
    f.observed.owner = e->owner_after;
    check("guard", "verify removal without a running provider",
          sp_verify(e, &f.manifest, &f.inventory) == SP_GUARD_OK);
}

int pairing_preflight_fixture(const SPlan *, const SManifest *,
                              const SInventory *, SPlanStatus);

static void pairing(void)
{
    static const struct {
        SProviderKind kind;
        SU32 ms, ls, caps;
    } pairs[] = {
        {SP_PROVIDER_VXD, 2, 0x10000UL, 0x80000032UL},
        {SP_PROVIDER_VXD, 3, 0x10000UL, 0x80000022UL},
        {SP_PROVIDER_386, 1, 0x10000UL, 0x80000033UL},
        {SP_PROVIDER_DOS, 0, 0, 0x8000003fUL}
    };
    static const struct {
        SProviderKind kind;
        SU32 ms, ls, caps;
    } acpi_pairs[] = {
        {SP_PROVIDER_VXD, 2, 0x20000UL, 0x80000072UL},
        {SP_PROVIDER_VXD, 3, 0x20000UL, 0x80000062UL},
        {SP_PROVIDER_386, 1, 0x20000UL, 0x80000073UL},
        {SP_PROVIDER_DOS, 0, 0, 0x8000007fUL}
    };
    static const SU32 required_bits[] = {0x20UL, 0x80000000UL};
    unsigned i, j;
    SProvider *p;
    SSpan old_media;

    for (i = 0; i < COUNT(acpi_pairs); ++i) {
        flat_pair(acpi_pairs[i].kind, acpi_pairs[i].ms, acpi_pairs[i].ls,
                  acpi_pairs[i].caps);
        flat_status("L manifest-declared later row", SP_OK);
        p = &f.inventory.flat_provider;
        p->capabilities ^= 0x40UL;
        flat_status("L live capability disagrees with manifest", SP_PREREQUISITE);
        p->capabilities = acpi_pairs[i].caps;
        p->version_ls ^= 0x10000UL;
        flat_status("L version disagrees with manifest", SP_PREREQUISITE);
    }
    for (i = 0; i < COUNT(pairs); ++i) {
        flat_pair(pairs[i].kind, pairs[i].ms, pairs[i].ls, pairs[i].caps);
        flat_status("verified suffix pair", SP_OK);
        p = &f.inventory.flat_provider;
        p->capabilities ^= 0x20UL;
        flat_status("suffix bit clear on matching version", SP_PREREQUISITE);
        p->capabilities = pairs[i].caps ^ 1UL;
        flat_status("live capability word differs from the manifest", SP_PREREQUISITE);
        if (pairs[i].kind != SP_PROVIDER_DOS) {
            f.manifest.flat_provider.capabilities = p->capabilities;
            flat_status("matching words violate the first-version capability table",
                        SP_PREREQUISITE);
        }
        for (j = 0; j < COUNT(required_bits); ++j) {
            p->capabilities = pairs[i].caps & ~required_bits[j];
            f.manifest.flat_provider.capabilities = p->capabilities;
            flat_status(j ? "first suffix version needs VALID" :
                            "first suffix version needs SUFFIX", SP_PREREQUISITE);
        }
        p->capabilities = f.manifest.flat_provider.capabilities = pairs[i].caps;
        p->version_ls = 0;
        if (pairs[i].kind != SP_PROVIDER_DOS) {
            p->capabilities = pairs[i].caps ^ 0x20UL;
            f.manifest.flat_provider = *p;
            flat_status("prefix-only pair at suffix consumer", SP_PREREQUISITE);
            p->capabilities = pairs[i].caps;
            f.manifest.flat_provider = *p;
            flat_status("forged suffix bit on prefix version", SP_PREREQUISITE);
            p->capabilities ^= 0x20UL;
        } else {
            p->core_hash = span("different-core");
            flat_status("raw DOS loader and core mismatch", SP_PREREQUISITE);
            p->core_hash = f.manifest.flat_provider.core_hash;
            p->core_manifest = span("different-media");
            flat_status("raw DOS core from another manifest", SP_PREREQUISITE);
        }
        flat_pair(pairs[i].kind, pairs[i].ms, 0, pairs[i].caps ^ 0x20UL);
        f.manifest.i2c_binding = SP_I2C_NATIVE;
        flat_status("existing native v1 pairing", SP_OK);
    }

    flat_pair(SP_PROVIDER_VXD, 2, 0, 0x00000002UL);
    f.manifest.i2c_binding = SP_I2C_NATIVE;
    flat_status("native provider needs VALID", SP_PREREQUISITE);

    flat_pair(SP_PROVIDER_VXD, 2, 0, 0x80000000UL);
    f.manifest.i2c_binding = SP_I2C_NATIVE;
    flat_status("native provider needs BUS", SP_PREREQUISITE);

    flat_pair(SP_PROVIDER_NT_WDM, 2, 0, 0x80000002UL);
    f.manifest.i2c_binding = SP_I2C_NATIVE;
    flat_status("native flat pairing refuses an NT provider", SP_PREREQUISITE);

    flat_pair(SP_PROVIDER_DOS, 0, 0, 0x8000001fUL);
    f.manifest.i2c_binding = SP_I2C_NATIVE;
    f.manifest.flat_provider.core_manifest = span("different-media");
    f.inventory.flat_provider.core_manifest = f.manifest.flat_provider.core_manifest;
    flat_status("DOS rows agree on a foreign core manifest", SP_PREREQUISITE);

    flat_pair(SP_PROVIDER_DOS, 0, 0, 0x8000003fUL);
    f.inventory.flat_provider.capabilities = 0x8000001fUL;
    flat_status("same DOS pairing word cannot replace the live suffix capability",
                SP_PREREQUISITE);
    f.inventory.flat_provider.capabilities_present = SP_ABSENT;
    f.inventory.flat_provider.capabilities = 0;
    flat_status("DOS suffix consumer needs its own resident capability report",
                SP_PREREQUISITE);
    f.manifest.require_live_flat = 0;
    flat_status("verified DOS payload admits offline suffix pairing", SP_OK);

    for (j = 0; j < COUNT(required_bits); ++j) {
        flat_pair(SP_PROVIDER_VXD, 2, 0x20000UL, 0x80000032UL & ~required_bits[j]);
        flat_status(j ? "later VxD row needs VALID" : "later VxD row needs SUFFIX",
                    SP_PREREQUISITE);
    }
    for (i = 0; i < 2U; ++i) {
        flat_pair(SP_PROVIDER_DOS, 0, 0, i ? 0x8000003aUL : 0x8000001fUL);
        f.manifest.i2c_binding = i ? SP_I2C_FLAT_SUFFIX : SP_I2C_NATIVE;
        old_media = f.manifest.identity;
        f.manifest.identity = span("new-windows-media");
        flat_status("new Windows manifest cannot attest retained DOS pair",
                    SP_PREREQUISITE);
        f.manifest.identity = old_media;
        flat_status("sealed old DOS pair admitted under new Windows payload", SP_OK);
        p = &f.inventory.flat_provider;
        p->core_hash = span("replacement-core");
        flat_status("retained DOS pair refuses a swapped core", SP_PREREQUISITE);
        p->core_hash = f.manifest.flat_provider.core_hash;
        p->capabilities ^= 0x10UL;
        flat_status("retained DOS pair refuses a different resident word",
                    SP_PREREQUISITE);
        p->capabilities_present = SP_ABSENT;
        p->capabilities = 0;
        flat_status("retained DOS pair requires its own resident report",
                    SP_PREREQUISITE);
    }

    flat_pair(SP_PROVIDER_VXD, 2, 0x20000UL, 0x80000020UL);
    flat_status("later VxD row needs the bus bit", SP_PREREQUISITE);
    flat_pair(SP_PROVIDER_VXD, 2, 0x20000UL, 0x80000022UL);
    flat_status("later VxD row with bus and suffix", SP_OK);

    flat_pair(SP_PROVIDER_VXD, 2, 0x10000UL, 0x80000032UL);
    p = &f.inventory.flat_provider;
    p->version_ls = 0x10001UL;
    flat_status("wrong file version", SP_PREREQUISITE);
    p->version_ls = 0x10000UL;
    p->manifest = span("different-media");
    flat_status("wrong manifest identity", SP_PREREQUISITE);
    p->manifest = f.manifest.identity;
    p->capabilities_present = SP_ABSENT;
    p->capabilities = 0;
    flat_status("required live report missing", SP_PREREQUISITE);
    f.manifest.require_live_flat = 0;
    flat_status("offline image admitted by version and hash", SP_OK);
    p->image_hash = span("");
    flat_status("missing image evidence", SP_PREREQUISITE);
    f.manifest.i2c_binding = (SI2cBinding)4;
    flat_status("unknown binding", SP_PREREQUISITE);

    for (i = 0; i < 2U; ++i) {
        if (i)
            wdm(&f);
        else
            registration(&f);
        nt_pair(i);
        check("pairing", "admitted candidate starts the journal",
              pairing_preflight_fixture(&f.plan, &f.manifest, &f.inventory, SP_OK));
        p = &f.manifest.nt_i2c_provider;
        p->kind = i ? SP_PROVIDER_NT_LEGACY : SP_PROVIDER_NT_WDM;
        f.inventory.nt_i2c_candidate = *p;
        schema_check(&f, "binding refuses the wrong NT provider kind", SP_PREREQUISITE);
        nt_pair(i);
        p->version_ms = f.inventory.nt_i2c_candidate.version_ms = 1;
        schema_check(&f, "NT provider below 0.2.0.0 refused", SP_PREREQUISITE);
        nt_pair(i);
        f.plan.version = 3;
        schema_check(&f, "plan version 3 rejected", SP_SCHEMA);
        f.plan.version = SP_VERSION;
        f.inventory.nt_i2c_candidate.image_hash = span("input-image-hash");
        schema_check(&f, "input image does not prove I2C provider", SP_PREREQUISITE);
        check("pairing", "refused candidate leaves journal unstaged",
              pairing_preflight_fixture(&f.plan, &f.manifest, &f.inventory,
                                        SP_PREREQUISITE));
        for (j = 0; j < 3U; ++j) {
            f.inventory.nt_i2c_transport = (SI2cTransport)j;
            check("pairing", i ? "loaded WDM provider requires child query" :
                                 "loaded legacy provider requires logical IOCTL",
                  sp_pairing_check_live(&f.manifest, &f.inventory) ==
                  (j == i + 1U ? SP_OK : SP_PREREQUISITE));
        }
    }
    for (i = 0; i < 2U; ++i) {
        registration(&f);
        f.inventory.catalog_trusted = 1;
        if (!i)
            f.plan.target.row = f.manifest.row = f.inventory.target.row = SP_XP;
        schema_check(&f, "registration is admitted on the target row", SP_OK);
        nt_pair(i);
        schema_check(&f, i ? "NT4 refuses WDM binding" : "XP refuses legacy binding",
                     SP_PREREQUISITE);
    }
    f.manifest.i2c_binding = SP_I2C_FLAT_SUFFIX;
    f.manifest.require_live_flat = 1;
    p = &f.manifest.flat_provider;
    p->kind = SP_PROVIDER_VXD;
    p->manifest = f.manifest.identity;
    p->image_hash = span("vxd");
    p->owner = span("vxd-owner");
    p->version_present = p->capabilities_present = SP_PRESENT;
    p->version_ms = 2;
    p->version_ls = 0x10000UL;
    p->capabilities = 0x80000032UL;
    f.inventory.flat_provider = *p;
    flat_status("valid flat suffix pair outside NT planner", SP_OK);
    schema_check(&f, "NT planner refuses flat suffix binding", SP_PREREQUISITE);
}

int journal_fixtures(void);

int main(void)
{
    parser();
    dispatch();
    pending_preview();
    entry_prerequisites();
    device_tails();
    results();
    schema();
    guards();
    binding_guards();
    pairing();
    pairing_rollback();
    /* DRAFT host fixture summary. */
    printf("ts1: %u failed of %u fixtures\n", failures, checks);
    return journal_fixtures() || failures != 0;
}
