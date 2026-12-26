
#include <string.h>
#include "setupcmd.h"
#include "setupres.h"

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

static int prefix(SSpan s, const char *name)
{
    unsigned i;

    for (i = 0; name[i]; ++i)
        if (i >= s.length || upper(s.bytes[i]) != name[i])
            return 0;
    return 1;
}

static int is(SSpan s, const char *name)
{
    return s.length == strlen(name) && prefix(s, name);
}

static int nonempty(SSpan s)
{
    return s.length && s.bytes && !memchr(s.bytes, '\0', s.length);
}

static int switch_token(SSpan s)
{
    return s.length && (s.bytes[0] == '/' || s.bytes[0] == '-');
}

static int real_dos(SEntry entry)
{
    return entry == S_ENTRY_DOS_SETUP || entry == S_ENTRY_DOS_INST ||
           entry == S_ENTRY_DOS_UNIN;
}

static int online_9x(SEntry entry)
{
    return entry == S_ENTRY_9X_WIN || entry == S_ENTRY_9X_BOX;
}

int setup_parse(const SInput *input, SEntry entry, SCommand *command)
{
    static const struct {
        const char *name;
        unsigned bit;
    } flags[] = {
        { "LIST", S_FLAG_LIST }, { "YES", S_FLAG_YES },
        { "UNATTENDED", S_FLAG_UNATTENDED }, { "NOPAUSE", S_FLAG_NOPAUSE },
        { "?", S_FLAG_HELP }, { "K", S_FLAG_KEEP }
    };
    static const char *const components[] = { "I2C", "SMBUS", "PCIRELOC", "DOS" };
    SCommand c;
    SChoice *choices[4];
    SSpan s, name;
    unsigned i, j, bit;
    int dos, nowin = 0, nops2 = 0, negative;

    if (!input || !command || (input->count && !input->tokens) ||
        entry < S_ENTRY_DOS_SETUP || entry > S_ENTRY_NT)
        return S_PARSE_SYNTAX;

    memset(&c, 0, sizeof(c));
    c.entry = entry;
    dos = real_dos(entry);
    if (entry == S_ENTRY_DOS_UNIN)
        c.operation = S_UNINSTALL;
    choices[0] = &c.i2c;
    choices[1] = &c.smbus;
    choices[2] = &c.pcireloc;
    choices[3] = &c.dos;
    for (i = 0; i < input->count; ++i) {
        s = input->tokens[i];
        if (!nonempty(s) || !switch_token(s))
            return S_PARSE_SYNTAX;
        ++s.bytes;
        --s.length;
        bit = 0;
        for (j = 0; j < sizeof(flags) / sizeof(flags[0]); ++j)
            if (is(s, flags[j].name))
                bit = flags[j].bit;
        if (dos && is(s, "Y"))
            bit = S_FLAG_YES;
        if (bit) {
            if (c.flags & bit)
                return S_PARSE_SYNTAX;
            c.flags |= bit;
            continue;
        }
        name = s;
        negative = prefix(name, "NO");
        if (negative) {
            name.bytes += 2;
            name.length -= 2;
        }
        for (j = 0; j < sizeof(components) / sizeof(components[0]); ++j)
            if (is(name, components[j]))
                break;
        if (j < sizeof(components) / sizeof(components[0])) {
            if (*choices[j] != S_OMITTED)
                return S_PARSE_SYNTAX;
            *choices[j] = negative ? S_DESELECTED : S_SELECTED;
        } else if (is(s, "LOG")) {
            if (c.log.length || ++i == input->count)
                return S_PARSE_SYNTAX;
            c.log = input->tokens[i];
            if (!nonempty(c.log) || switch_token(c.log))
                return S_PARSE_SYNTAX;
        } else if (is(s, "UPGRADE") || is(s, "UNINSTALL")) {
            if (c.explicit_operation || entry == S_ENTRY_DOS_UNIN ||
                (dos && is(s, "UNINSTALL")))
                return S_PARSE_SYNTAX;
            c.explicit_operation = 1;
            c.operation = is(s, "UPGRADE") ? S_UPGRADE : S_UNINSTALL;
        } else if (is(s, "RESUME") || is(s, "VERIFY") || is(s, "RECOVER")) {
            if (c.continuation != S_NEW)
                return S_PARSE_SYNTAX;
            c.continuation = is(s, "RESUME") ? S_RESUME :
                             is(s, "VERIFY") ? S_VERIFY : S_RECOVER;
        } else if (prefix(s, "W:")) {
            if ((!dos && entry != S_ENTRY_9X_BOX) || c.windows.length ||
                s.length == 2)
                return S_PARSE_SYNTAX;
            c.windows.bytes = s.bytes + 2;
            c.windows.length = s.length - 2;
        } else if (prefix(s, "MODE:") || is(s, "NOWIN")) {
            if (!dos || c.mode != S_MODE_NONE)
                return S_PARSE_SYNTAX;
            nowin = is(s, "NOWIN");
            if (nowin || is(s, "MODE:DOS"))
                c.mode = S_MODE_DOS;
            else if (is(s, "MODE:REAL"))
                c.mode = S_MODE_REAL;
            else if (is(s, "MODE:ENH"))
                c.mode = S_MODE_ENH;
            else
                return S_PARSE_SYNTAX;
        } else if (prefix(s, "BOOT:")) {
            if (!dos || c.boot_drive || s.length != 7 || s.bytes[6] != ':')
                return S_PARSE_SYNTAX;
            c.boot_drive = upper(s.bytes[5]);
            if (c.boot_drive < 'A' || c.boot_drive > 'Z')
                return S_PARSE_SYNTAX;
        } else if (is(s, "NOPS2")) {
            if ((entry != S_ENTRY_DOS_INST && !online_9x(entry)) || nops2)
                return S_PARSE_SYNTAX;
            nops2 = 1;
        } else if (is(s, "O")) {
            if ((!dos && !online_9x(entry)) || i + 1 != input->count ||
                !nonempty(input->device_tail))
                return S_PARSE_SYNTAX;
            c.device_tail = input->device_tail;
        } else {
            return S_PARSE_SYNTAX;
        }
    }

    if (input->device_tail.length != c.device_tail.length ||
        ((c.flags & S_FLAG_LIST) && c.continuation != S_NEW) ||
        (c.dos != S_OMITTED && !online_9x(entry)) ||
        (nowin && (c.operation != S_INSTALL || c.continuation != S_NEW)) ||
        ((c.flags & S_FLAG_KEEP) && entry != S_ENTRY_DOS_UNIN) ||
        (c.mode == S_MODE_DOS && c.windows.length) ||
        ((c.mode == S_MODE_REAL || c.mode == S_MODE_ENH) && !c.windows.length) ||
        (dos && c.windows.length && c.mode == S_MODE_NONE &&
         (entry != S_ENTRY_DOS_INST ||
          (c.continuation != S_RESUME && c.continuation != S_RECOVER))) ||
        (c.device_tail.length && (c.operation == S_UNINSTALL ||
                                  c.mode == S_MODE_ENH ||
                                  c.dos == S_DESELECTED ||
                                  (dos && c.mode == S_MODE_NONE &&
                                   c.windows.length))))
        return S_PARSE_SYNTAX;

    *command = c;
    return S_PARSE_OK;
}

static void action(SDispatch *d, SAction next)
{
    d->actions[d->count++] = next;
}

static int device_admitted(const SCommand *c, const SFacts *f)
{
    if (!c->device_tail.length)
        return 1;
    return f->device_valid &&
           f->device_valid(f->device_context, c->device_tail) &&
           c->device_tail.length <= 95;
}

static int selected(SDispatch *d)
{
    d->result = S_RESULT_DONE;
    return S_SELECT_OK;
}

int setup_select(const SCommand *c, const SFacts *f, SDispatch *d)
{
    int preview = (c->flags & S_FLAG_LIST) != 0;

    memset(d, 0, sizeof(*d));
    d->result = S_RESULT_REFUSED;
    if (c->flags & S_FLAG_HELP) {
        action(d, S_ACTION_USAGE);
        return selected(d);
    }
    if (!f->target_matches)
        return S_SELECT_REFUSED;

    d->boot_drive = c->boot_drive;
    if (!preview && real_dos(c->entry)) {
        if (c->continuation != S_NEW && f->recorded_drive) {
            if (d->boot_drive && d->boot_drive != f->recorded_drive)
                return S_SELECT_REFUSED;
            d->boot_drive = f->recorded_drive;
        }
        if (!d->boot_drive) {
            if (c->flags & (S_FLAG_YES | S_FLAG_UNATTENDED))
                return S_SELECT_REFUSED;
            action(d, S_ACTION_TARGET_PROMPT);
            return selected(d);
        }
    }

    action(d, S_ACTION_INVENTORY);
    if (preview) {
        if (f->outage)
            action(d, S_ACTION_OUTAGE_WARNING);
        d->pending_action = f->pending_action;
        d->next_command = f->next_command;
        return selected(d);
    }
    if (c->mode == S_MODE_ENH)
        return S_SELECT_REFUSED;
    action(d, S_ACTION_LOCK);
    action(d, S_ACTION_OWNER_CHECK);
    if (f->competing_owner || f->incomplete_stand_down) {
        d->result = S_RESULT_OWNER;
        return S_SELECT_REFUSED;
    }
    action(d, S_ACTION_PLAN_CHECK);
    /* The adapter supplies admission for the fresh target, operation and
       recorded choices under the writer lock, including on continuation. */
    if (!f->plan_admitted || (c->dos != S_OMITTED && !f->eligible_dos_profile) ||
        (c->device_tail.length && online_9x(c->entry) && !f->eligible_dos_profile) ||
        ((c->flags & S_FLAG_KEEP) && !f->keep_admitted) ||
        !device_admitted(c, f))
        return S_SELECT_REFUSED;

    if (f->outage)
        action(d, S_ACTION_OUTAGE_WARNING);
    if (!f->keyboard_survives || !f->pointer_survives)
        return S_SELECT_REFUSED;
    if (f->outage) {
        if (c->flags & S_FLAG_UNATTENDED)
            return S_SELECT_REFUSED;
        action(d, S_ACTION_CONFIRM_INPUT);
        if (f->confirmation != S_INPUT_CONFIRMED)
            return S_SELECT_REFUSED;
    }
    if (c->log.length)
        action(d, S_ACTION_OPEN_LOG);
    action(d, S_ACTION_START_WORKER);
    return selected(d);
}
