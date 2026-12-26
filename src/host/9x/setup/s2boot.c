#include <string.h>
#include "s2.h"

static SSpan literal(const char *s)
{
    SSpan span;
    span.bytes = s;
    span.length = (unsigned)strlen(s);
    return span;
}

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

static int same_name(SSpan a, SSpan b)
{
    unsigned i;
    if (a.length != b.length || (a.length && (!a.bytes || !b.bytes)))
        return 0;
    for (i = 0; i < a.length; ++i)
        if (upper(a.bytes[i]) != upper(b.bytes[i]))
            return 0;
    return 1;
}

static SSpan label8(SSpan name)
{
    if (name.length > 8u)
        name.length = 8u;
    return name;
}

static SSpan trim(SSpan s)
{
    while (s.length && (s.bytes[0] == ' ' || s.bytes[0] == '\t')) {
        ++s.bytes;
        --s.length;
    }
    while (s.length && (s.bytes[s.length - 1u] == ' ' ||
                        s.bytes[s.length - 1u] == '\t'))
        --s.length;
    return s;
}

static SSpan split(SSpan *s, char delimiter)
{
    SSpan part = *s;
    const char *p = s->length ? memchr(s->bytes, delimiter, s->length) : 0;

    if (p) {
        part.length = (unsigned)(p - s->bytes);
        s->bytes = p + 1;
        s->length -= part.length + 1u;
    } else {
        s->length = 0;
    }
    return trim(part);
}

static SSpan line(SSpan *s)
{
    SSpan row = split(s, '\n');
    if (row.length && row.bytes[row.length - 1u] == '\r')
        --row.length;
    return trim(row);
}

static SSpan block_name(SSpan row)
{
    SSpan none = { 0, 0 };
    if (row.length < 3u || row.bytes[0] != '[' || row.bytes[row.length - 1u] != ']')
        return none;
    ++row.bytes;
    row.length -= 2u;
    return trim(row);
}

static int numeric_choice(SSpan choice)
{
    return choice.length == 1u && choice.bytes[0] >= '1' && choice.bytes[0] <= '9';
}

static SSpan menu_digit(SSpan row)
{
    SSpan none = { 0, 0 }, key;

    if (row.length < 6u || (row.bytes[4] != ' ' && row.bytes[4] != '\t'))
        return none;
    key.bytes = row.bytes;
    key.length = 4u;
    if (!same_name(key, literal("MENU")))
        return none;
    row.bytes += 5;
    row.length -= 5u;
    row = trim(row);
    if (!row.length || (row.length > 1u && row.bytes[1] != ' ' && row.bytes[1] != '\t'))
        return none;
    row.length = 1;
    return numeric_choice(row) ? row : none;
}

SSpan s2_fd_prefix(SSpan row)
{
    SSpan prefix = { 0, 0 };
    unsigned n = 0;

    prefix.bytes = row.bytes;

    while (n < row.length && row.bytes[n] >= '0' && row.bytes[n] <= '9')
        ++n;
    if (n < row.length && row.bytes[n] == '?')
        prefix.length = n;
    return prefix;
}

static int reserved(SSpan config, const SSpan *batch, unsigned count, SSpan name)
{
    SSpan row, key, file, prefix;
    unsigned i;

    while (config.length) {
        row = line(&config);
        prefix = s2_fd_prefix(row);
        if (numeric_choice(name) && (same_name(menu_digit(row), name) ||
            (prefix.length && memchr(prefix.bytes, name.bytes[0], prefix.length))))
            return 1;
        if (same_name(block_name(row), name))
            return 1;
        key = split(&row, '=');
        if ((same_name(key, literal("INCLUDE")) ||
             same_name(key, literal("MENUITEM")) ||
             same_name(key, literal("SUBMENU")) ||
             same_name(key, literal("MENUDEFAULT"))) &&
            same_name(split(&row, ','), name))
            return 1;
    }
    for (i = 0; i < count; ++i) {
        file = batch[i];
        while (file.length) {
            row = line(&file);
            if (row.length && row.bytes[0] == ':') {
                ++row.bytes;
                --row.length;
                if (same_name(label8(trim(row)), label8(name)))
                    return 1;
            }
        }
    }
    return 0;
}

int s2_trial_name(SSpan config, const SSpan *batch, unsigned count, SSpan *name)
{
    static const char *const names[] = {
        "S2TR1", "S2TR2", "S2TR3", "S2TR4", "S2TR5", "S2TR6", "S2TR7", "S2TR8"
    };
    unsigned i;

    if (!name || (count && !batch))
        return 0;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        *name = literal(names[i]);
        if (!reserved(config, batch, count, *name))
            return 1;
    }
    name->length = 0;
    return 0;
}

int s2_fd_trial_name(SSpan config, const SSpan *batch, unsigned count, SSpan *name)
{
    static const char digits[] = "123456789";
    unsigned i;

    if (!name || (count && !batch))
        return 0;
    name->length = 1u;
    for (i = 0; i < sizeof(digits) - 1u; ++i) {
        name->bytes = digits + i;
        if (!reserved(config, batch, count, *name))
            return 1;
    }
    name->length = 0;
    return 0;
}

static int in_block(SSpan config, SSpan from, SSpan to, unsigned depth,
                    unsigned *budget, int menu)
{
    SSpan row, section, key, whole = config;
    int active = 0;

    if (!depth || !*budget)
        return 0;
    --*budget;
    while (config.length) {
        row = line(&config);
        section = block_name(row);
        if (section.length) {
            active = same_name(section, from);
            if (!menu && active && same_name(section, to))
                return 1;
            continue;
        }
        if (!active)
            continue;
        key = split(&row, '=');
        if (menu && same_name(key, literal("MENUITEM")) &&
            same_name(split(&row, ','), to))
            return 1;
        if ((menu && same_name(key, literal("SUBMENU"))) ||
            (!menu && same_name(key, literal("INCLUDE")))) {
            SSpan target = split(&row, ',');
            /* Each recursion scans the original CONFIG, including earlier blocks. */
            if (in_block(whole, target, to, depth - 1u, budget, menu))
                return 1;
        }
    }
    return 0;
}

int s2_config_choice(SSpan config, SSpan choice, SSpan block)
{
    unsigned budget = S2_LIMIT, choices = 0;
    SSpan scan = config;

    if (numeric_choice(choice) && block.length) {
        while (scan.length)
            if (same_name(menu_digit(line(&scan)), choice))
                ++choices;
        return choices == 1u && numeric_choice(block) && same_name(choice, block);
    }
    return choice.length && block.length &&
           in_block(config, literal("MENU"), choice, 8u, &budget, 1) &&
           (same_name(block, literal("COMMON")) ||
            in_block(config, choice, block, 8u, &budget, 0));
}

/* Project the retained menu and the lines that control shared DOS drivers.
 * Keep section identity and order, including nested INCLUDE targets. */
static SSpan retained_row(SSpan *config, SSpan *section, SSpan omitted)
{
    SSpan row, section_name, rest, key;
    SSpan none = { 0, 0 };

    while (config->length) {
        row = line(config);
        section_name = block_name(row);
        if (section_name.length) {
            *section = section_name;
            continue;
        }
        rest = row;
        key = split(&rest, '=');
        if (same_name(key, literal("INCLUDE")) || same_name(key, literal("SUBMENU")))
            return row;
        if (same_name(key, literal("MENUITEM")) || menu_digit(row).length) {
            if (!same_name(split(&rest, ','), omitted) && !same_name(menu_digit(row), omitted))
                return row;
        }
        if (row.length && row.bytes[0] != ';' && !same_name(key, literal("REM"))) {
            unsigned i;
            for (i = 0; i + 11u <= row.length; ++i) {
                SSpan name;
                name.bytes = row.bytes + i;
                name.length = 11u;
                if (same_name(name, literal("RDCHDRV.SYS")) ||
                    same_name(name, literal("RDCUDOS.SYS")))
                    return row;
            }
        }
    }
    return none;
}

static int retained_config(SSpan before, SSpan after, const S2BootProof *proof)
{
    SSpan old_section = { 0, 0 }, new_section = { 0, 0 }, old_row, new_row;

    SSpan old_choice = proof->old_choice, scan = before, row, key;
    int old_menu = 0;

    while (scan.length) {
        row = line(&scan);
        old_menu |= menu_digit(row).length != 0;
        key = split(&row, '=');
        old_menu |= same_name(key, literal("MENUITEM"));
    }
    do {
        old_row = retained_row(&before, &old_section, proof->trial_choice);
        new_row = retained_row(&after, &new_section, proof->trial_choice);
        if (!old_menu && new_row.length) {
            row = new_row;
            key = split(&row, '=');
            if ((same_name(key, literal("MENUITEM")) &&
                 same_name(split(&row, ','), old_choice)) ||
                same_name(menu_digit(new_row), old_choice))
                new_row = retained_row(&after, &new_section, proof->trial_choice);
        }
        if (!same_name(old_row, new_row) ||
            (old_row.length && !same_name(old_section, new_section)))
            return 0;
    } while (old_row.length);
    return 1;
}

static int trial_menu(SSpan config, const S2BootProof *proof, int freedos)
{
    unsigned defaults = 0, trial_items = 0, trial_blocks = 0, old_items = 0;
    SSpan row, section, key, choice;
    int menu = freedos;

    while (config.length) {
        row = line(&config);
        section = block_name(row);
        if (freedos) {
            SSpan digit = menu_digit(row);
            if (same_name(digit, proof->old_choice))
                ++old_items;
            if (same_name(digit, proof->trial_choice))
                ++trial_items;
        }
        if (section.length) {
            if (freedos)
                return 0;
            menu = same_name(section, literal("MENU"));
            if (same_name(section, proof->trial_choice))
                ++trial_blocks;
            continue;
        }
        if (!menu)
            continue;
        key = split(&row, '=');
        choice = split(&row, ',');
        if (same_name(key, literal("MENUDEFAULT"))) {
            if (!same_name(choice, proof->old_choice) || !same_name(trim(row), literal("10")))
                return 0;
            ++defaults;
        } else if (same_name(key, literal("MENUITEM")) || same_name(key, literal("SUBMENU"))) {
            if (same_name(choice, proof->old_choice))
                ++old_items;
            if (same_name(choice, proof->trial_choice)) {
                if (!same_name(key, literal("MENUITEM")))
                    return 0;
                ++trial_items;
            }
        }
    }
    return defaults == 1u && old_items == 1u && trial_items == 1u &&
           (freedos ? numeric_choice(proof->old_choice) && numeric_choice(proof->trial_choice) :
                      trial_blocks == 1u);
}

static SSpan basename(SSpan path, SSpan *dir)
{
    unsigned i;
    *dir = path;
    dir->length = 0;
    for (i = 0; i < path.length; ++i)
        if (path.bytes[i] == '\\')
            dir->length = i + 1u;
    if (dir->length)
        path.bytes += dir->length;
    path.length -= dir->length;
    return path;
}

int s2_boot_move(const SEffect *e)
{
    const SObject *o = &e->forward.object;
    SSpan dir, alias_dir, leaf, alias;

    if (o->kind != SP_FAT_RENAME || o->scope != SP_INSTANCE ||
        !s2_equal(e->rule, literal("boot-rename")) ||
        !s2_path83(o->object, 1) || !s2_path83(o->field, 1))
        return 0;
    leaf = basename(o->object, &dir);
    alias = basename(o->field, &alias_dir);
    return (same_name(leaf, literal("CONFIG.SYS")) ||
            same_name(leaf, literal("FDCONFIG.SYS")) ||
            (leaf.length > 4u &&
             upper(leaf.bytes[leaf.length - 4u]) == '.' &&
             upper(leaf.bytes[leaf.length - 3u]) == 'B' &&
             upper(leaf.bytes[leaf.length - 2u]) == 'A' &&
             upper(leaf.bytes[leaf.length - 1u]) == 'T')) &&
           same_name(dir, alias_dir) && !same_name(leaf, alias) &&
           alias.bytes[alias.length - 1u] == '~' &&
           (e->forward.before.presence == SP_PRESENT) !=
           (e->forward.after.presence == SP_PRESENT);
}

SJState s2_boot_endpoints(const SEffect *e, const S2BootEndpoint *live,
                          const S2BootEndpoint *sibling, const S2BootEndpoint *saved)
{
    const S2BootEndpoint *file;
    int release, published;
    const SState *expected;

    if (!e || !live || !sibling || !s2_boot_move(e) || live->alias_conflict || sibling->alias_conflict)
        return SJ_FOREIGN;
    release = e->forward.before.presence == SP_ABSENT;
    published = live->state.presence == SP_PRESENT;
    file = published ? live : sibling;
    expected = release ? &e->forward.after : &e->forward.before;
    if (file->state.presence == SP_ABSENT)
        return saved && !saved->alias_conflict && saved->chain_verified && saved->cluster &&
               s2_state_equal(&saved->state, expected) &&
               s2_equal(saved->owner, e->owner_before) ? SJ_INCOMPLETE : SJ_FOREIGN;
    if (!file->chain_verified || !file->cluster || !s2_state_equal(&file->state, expected) ||
        !s2_equal(file->owner, published ?
                           (release ? e->owner_after : e->owner_before) :
                           (release ? e->owner_before : e->owner_after)))
        return SJ_FOREIGN;
    if (live->state.presence == SP_PRESENT && sibling->state.presence == SP_PRESENT)
        return sibling->chain_verified && sibling->cluster == live->cluster &&
               s2_state_equal(&sibling->state, expected) &&
               s2_equal(sibling->owner, release ? e->owner_before : e->owner_after) ?
               SJ_CROSSLINKED : SJ_FOREIGN;
    return release == published ? SJ_AFTER : SJ_BEFORE;
}

static SSpan word(SSpan *s)
{
    unsigned n = 0;
    SSpan part;

    *s = trim(*s);
    while (n < s->length && s->bytes[n] != ' ' && s->bytes[n] != '\t')
        ++n;
    part.bytes = s->bytes;
    part.length = n;
    if (n)
        s->bytes += n;
    s->length -= n;
    return part;
}

static int decimal(SSpan text)
{
    unsigned i;

    if (!text.length)
        return 0;
    for (i = 0; i < text.length; ++i)
        if (text.bytes[i] < '0' || text.bytes[i] > '9')
            return 0;
    return 1;
}

int s2_startup_file(SSpan shell, int freedos, SSpan *file)
{
    SSpan command, dir, arg, key;
    int permanent = 0, directory = 0;

    if (!file || (shell.length && !shell.bytes))
        return 0;
    *file = literal("");
    if (!shell.length) {
        *file = literal("AUTOEXEC.BAT");
        return 1;
    }
    command = word(&shell);
    if (!s2_path83(command, 1) ||
        !same_name(basename(command, &dir), literal("COMMAND.COM")))
        return 0;
    while ((arg = word(&shell)).length) {
        if (same_name(arg, literal("/P"))) {
            if (permanent++)
                return 0;
            *file = literal("AUTOEXEC.BAT");
            continue;
        }
        if (arg.length > 3u && arg.bytes[0] == '/' &&
            (arg.bytes[2] == ':' || arg.bytes[2] == '=')) {
            key = arg;
            key.length = 2;
            arg.bytes += 3;
            arg.length -= 3u;
            if (same_name(key, literal("/E")) && decimal(arg))
                continue;
            if (freedos && same_name(key, literal("/P")) && !permanent++ &&
                arg.length > 4u && s2_path83(arg, 1)) {
                SSpan suffix = arg;

                suffix.bytes += arg.length - 4u;
                suffix.length = 4u;
                if (!same_name(suffix, literal(".BAT")))
                    return 0;
                *file = arg;
                continue;
            }
            return 0;
        }
        /* An optional absolute directory for the transient interpreter. */
        if (arg.bytes[arg.length - 1u] == '\\' && arg.length > 3u)
            --arg.length;
        if (directory++ || permanent ||
            !(s2_path83(arg, 0) ||
              (arg.length == 3u && upper(arg.bytes[0]) >= 'A' &&
               upper(arg.bytes[0]) <= 'Z' && arg.bytes[1] == ':' && arg.bytes[2] == '\\')))
            return 0;
    }
    return 1;
}

static int batch_text(SSpan row, int goto_config)
{
    unsigned i;

    for (i = 0; i < row.length; ++i) {
        unsigned char c = (unsigned char)row.bytes[i];
        if ((c < ' ' && c != '\t') || c >= 127u ||
            strchr("\"|&<>^", c) || (c == '%' && !goto_config))
            return 0;
    }
    return 1;
}

static int goto_label(SSpan script, SSpan target, int freedos, SSpan *at)
{
    SSpan row;
    unsigned hits = 0;

    if (!freedos)
        target = label8(target);
    while (script.length) {
        row = line(&script);
        if (!row.length || row.bytes[0] != ':')
            continue;
        ++row.bytes;
        --row.length;
        row = word(&row);
        if (same_name(freedos ? row : label8(row), target)) {
            if (!hits)
                *at = script;
            ++hits;
        }
    }
    return hits == 1u;
}

int s2_batch_trace(SSpan script, SSpan choice, SSpan config, int config_present,
                   int freedos, int (*command)(void *, SSpan), void *ctx)
{
    SSpan at = script, row, key, operand;
    unsigned steps = 0;
    int skip;

    if (!command || (script.length && !script.bytes))
        return 0;
    while (at.length) {
        if (++steps >= S2_LIMIT)
            return 0;
        row = line(&at);
        if (row.length && row.bytes[0] == '@') {
            ++row.bytes;
            --row.length;
        }
        if (!batch_text(row, 1))
            return 0;
        if (!row.length || row.bytes[0] == ':')
            continue;
        skip = 0;
        key = word(&row);
        if (same_name(key, literal("REM"))) {
            if (!batch_text(row, 0))
                return 0;
            continue;
        }
        if (same_name(key, literal("IF"))) {
            if (!same_name(word(&row), literal("NOT")) ||
                !same_name(word(&row), literal("EXIST")) ||
                !same_name(word(&row), config))
                return 0;
            skip = config_present;
            key = word(&row);
            if (!same_name(key, literal("GOTO")))
                return 0;
        }
        if (same_name(key, literal("GOTO"))) {
            operand = word(&row);
            if (!operand.length || trim(row).length ||
                (!same_name(operand, literal("%CONFIG%")) && !batch_text(operand, 0)))
                return 0;
            if (same_name(operand, literal("%CONFIG%")))
                operand = choice;
            if (!skip && (!operand.length || !goto_label(script, operand, freedos, &at)))
                return 0;
        } else {
            row.length += (unsigned)(row.bytes - key.bytes);
            row.bytes = key.bytes;
            if (!command(ctx, row))
                return 0;
        }
    }
    return 1;
}

int s2_stage_pair(SSpan driver, SSpan core)
{
    SSpan dir, core_dir, leaf, core_leaf;
    unsigned i;
    int digit = 0;

    if (!s2_path83(driver, 0) || !s2_path83(core, 0))
        return 0;
    leaf = basename(driver, &dir);
    core_leaf = basename(core, &core_dir);
    if (dir.length <= 4u || !same_name(dir, core_dir) ||
        !same_name(leaf, literal("PLATDRV.SYS")) || !same_name(core_leaf, literal("PLATCORE.BIN")))
        return 0;
    for (i = dir.length - 1u; i > 3u && dir.bytes[i - 1u] != '\\'; --i)
        digit |= dir.bytes[i - 1u] >= '0' && dir.bytes[i - 1u] <= '9';
    return digit;
}

typedef struct {
    const S2BootFiles *files;
    SSpan choice;
    unsigned depth, budget;
    int config_present, starts_win;
} BatchTrace;

static SSpan extension(SSpan leaf)
{
    const char *dot = memchr(leaf.bytes, '.', leaf.length);
    SSpan suffix = { 0, 0 };

    if (dot) {
        suffix.bytes = dot;
        suffix.length = leaf.length - (unsigned)(dot - leaf.bytes);
    }
    return suffix;
}

static int win_command(SSpan leaf)
{
    leaf.length -= extension(leaf).length;
    return same_name(leaf, literal("WIN"));
}

static int high_region(SSpan arg)
{
    SSpan region, number;

    if (arg.length < 4u || arg.bytes[0] != '/' ||
        upper(arg.bytes[1]) != 'L' || arg.bytes[2] != ':')
        return 0;
    arg.bytes += 3;
    arg.length -= 3u;
    do {
        region = split(&arg, ';');
        number = split(&region, ',');
        if (!decimal(number) || (region.length && !decimal(region)))
            return 0;
    } while (arg.length);
    return 1;
}

static int startup_utility(SSpan executable)
{
    static const char *const names[] = {
        "MOUSE", "CTMOUSE", "SMARTDRV", "DOSKEY", "MSCDEX", "SHSUCDX",
        "SHARE", "KEYB", "MODE", "NLSFUNC"
    };
    SSpan dir, leaf, suffix;
    unsigned i;

    if (!s2_path83(executable, 0))
        return 0;
    leaf = basename(executable, &dir);
    suffix = extension(leaf);
    if (!same_name(suffix, literal(".COM")) && !same_name(suffix, literal(".EXE")))
        return 0;
    leaf.length -= suffix.length;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (same_name(leaf, literal(names[i])))
            return 1;
    return 0;
}

int s2_same_boot_programs(const SBootProgram *a, unsigned na,
                          const SBootProgram *b, unsigned nb)
{
    unsigned i;

    if (na != nb || na > SP_BOOT_PROGRAMS || (na && (!a || !b)))
        return 0;
    for (i = 0; i < na; ++i)
        if (!s2_equal(a[i].invocation, b[i].invocation) ||
            !s2_equal(a[i].executable, b[i].executable) ||
            !s2_equal(a[i].hash, b[i].hash) ||
            a[i].size != b[i].size || a[i].attributes != b[i].attributes)
            return 0;
    return 1;
}

int s2_boot_inputs_match(const S2BootFiles *f, const SFlatBoot *boot)
{
    return f && f->default_startup_known == boot->default_startup_known &&
           s2_state_equal(&f->default_startup, &boot->default_startup) &&
           s2_same_boot_programs(f->programs, f->program_count,
                                 boot->programs, boot->program_count);
}

static int qualified_program(const S2BootFiles *files, SSpan invocation, SSpan command)
{
    SSpan dir, leaf, suffix, requested_dir, requested;
    const SBootProgram *program;
    unsigned i;

    if (!s2_path83(command, 1))
        return 0;
    requested = basename(command, &requested_dir);
    for (i = 0; i < files->program_count; ++i) {
        program = files->programs + i;
        if (!same_name(program->invocation, invocation))
            continue;
        leaf = basename(program->executable, &dir);
        suffix = extension(leaf);
        if (requested_dir.length && !same_name(requested_dir, dir))
            continue;
        if (!extension(requested).length)
            leaf.length -= suffix.length;
        if (same_name(requested, leaf))
            return 1;
    }
    return 0;
}

static int batch_command(void *ctx, SSpan row)
{
    BatchTrace *trace = ctx;
    SSpan invocation = row, command = word(&row), leaf, dir, key, assignment;
    unsigned i;
    int call = same_name(command, literal("CALL")), ok, high = 0;

    if (!trace->budget || !batch_text(invocation, 0))
        return 0;
    --trace->budget;
    if (same_name(command, literal("LH")) || same_name(command, literal("LOADHIGH"))) {
        high = 1;
        invocation = trim(row);
        command = word(&row);
        if (!trace->files->freedos && high_region(command)) {
            invocation = trim(row);
            command = word(&row);
            if (same_name(command, literal("/S"))) {
                invocation = trim(row);
                command = word(&row);
            }
        }
    }
    if (call) {
        invocation = trim(row);
        command = word(&row);
    }
    if (!command.length)
        return 0;
    leaf = basename(command, &dir);
    if (win_command(leaf)) {
        SSpan suffix = extension(leaf);

        trace->starts_win = 1;
        return !call && !high && (!suffix.length ||
               same_name(suffix, literal(".COM")) || same_name(suffix, literal(".EXE")));
    }
    key = leaf;
    key.length -= extension(key).length;
    if (same_name(key, literal("COMMAND")) || same_name(key, literal("FREECOM")))
        return 0;
    if (call) {
        if (high || !s2_path83(command, 0) ||
            !same_name(extension(leaf), literal(".BAT")) ||
            trim(row).length || trace->depth == 8u)
            return 0;
        for (i = 0; i < trace->files->batch_count; ++i)
            if (same_name(command, trace->files->batches[i].name)) {
                ++trace->depth;
                ok = s2_batch_trace(trace->files->batches[i].image, trace->choice,
                                   trace->files->guard_config, trace->config_present,
                                   trace->files->freedos, batch_command, trace);
                --trace->depth;
                return ok;
            }
        return 0;
    }
    if (!high && same_name(command, literal("SET"))) {
        key = split(&row, '=');
        return !same_name(key, literal("CONFIG")) &&
               !same_name(key, literal("COMSPEC"));
    }
    assignment = command;
    if (!high && same_name(split(&assignment, '='), literal("PATH")))
        return 1;
    return (!high && (same_name(command, literal("ECHO")) ||
           same_name(command, literal("PROMPT")) ||
           same_name(command, trace->files->worker))) ||
           qualified_program(trace->files, invocation, command);
}

static int trace_startup(const S2BootFiles *f, SSpan script, SSpan choice,
                         int config_present, int *starts_win)
{
    BatchTrace trace;

    if ((f->batch_count && !f->batches) || f->batch_count > S2_LIMIT)
        return 0;
    memset(&trace, 0, sizeof(trace));
    trace.files = f;
    trace.choice = choice;
    trace.config_present = config_present;
    trace.budget = S2_LIMIT;
    if (!s2_batch_trace(script, choice, f->guard_config, config_present,
                        f->freedos, batch_command, &trace))
        return 0;
    *starts_win = trace.starts_win;
    return 1;
}

static SSpan root_name(SSpan name, char drive)
{
    if (name.length > 3u && upper(name.bytes[0]) == upper(drive) &&
        name.bytes[1] == ':' && name.bytes[2] == '\\') {
        name.bytes += 3;
        name.length -= 3u;
    } else if (name.length && name.bytes[0] == '\\') {
        ++name.bytes;
        --name.length;
    }
    return name;
}

static int startup_choice(const S2BootFiles *files, S2BootPath *path)
{
    SSpan scan = path->config_image, row, key, prefix;
    SSpan section = { 0, 0 }, shell = { 0, 0 }, name;
    unsigned i;
    int known_choice;
    char drive = files->drive;

    if (scan.length && !scan.bytes)
        return 0;
    known_choice = s2_config_choice(scan, path->choice, path->choice);
    for (i = 0; i < scan.length; ++i) {
        unsigned char c = (unsigned char)scan.bytes[i];

        if (c < ' ' && c != '\r' && c != '\n' && c != '\t')
            return 0;
    }

    while (scan.length) {
        row = line(&scan);
        if (block_name(row).length) {
            section = block_name(row);
            continue;
        }
        prefix = s2_fd_prefix(row);
        if (prefix.length && files->freedos) {
            row.bytes += prefix.length + 1u;
            row.length -= prefix.length + 1u;
        } else {
            prefix.length = 0;
        }
        key = split(&row, '=');
        /* Refuse prompted/ambiguous SHELL directives. Also recognize the
         * whitespace form so it cannot fall through as a default shell. */
        if (!row.length) {
            row = key;
            key = word(&row);
        } else if (memchr(key.bytes, ' ', key.length) ||
                   memchr(key.bytes, '\t', key.length)) {
            /* Keep the rest of the original row, including any /P=file. */
            row.length += (unsigned)(row.bytes - key.bytes);
            row.bytes = key.bytes;
            key = word(&row);
        }
        if (key.length && memchr(key.bytes, '?', key.length))
            return 0;
        if (same_name(key, literal("SHELL")) || same_name(key, literal("SHELLHIGH"))) {
            if (prefix.length) {
                if (!known_choice)
                    return 0;
                if (!memchr(prefix.bytes, path->choice.bytes[0], prefix.length))
                    continue;
            }
            if (section.length && !same_name(section, literal("COMMON"))) {
                if (!known_choice)
                    return 0;
                if (!s2_config_choice(path->config_image, path->choice, section))
                    continue;
            }
            if (shell.length || !row.length || !batch_text(row, 0))
                return 0;
            shell = row;
        }
    }
    if (!s2_startup_file(shell, files->freedos, &name))
        return 0;
    name = root_name(name, drive);
    if (name.length && same_name(root_name(files->startup, drive), name))
        return 1;
    path->startup = path->startup_image = literal("");
    path->startup_attributes = 0;
    if (!name.length)
        return 1;
    if (!same_name(name, literal("AUTOEXEC.BAT")) || !files->default_startup_known)
        return 0;
    if (files->default_startup.presence == SP_PRESENT) {
        path->startup = name;
        path->startup_image = files->default_startup.data.value.data;
        path->startup_attributes = files->default_startup.data.value.dword;
    }
    return 1;
}

static SSpan image_bytes(const SState *state)
{
    SSpan empty = { 0, 0 };

    return state->presence == SP_PRESENT ? state->data.value.data : empty;
}

static void boot_images(const S2BootFiles *f, S2BootCut cut, S2BootPath *p)
{
    SSpan empty = { 0, 0 };
    unsigned i;
    int initial_config = f->config_present || f->fdconfig_present;
    int startup_present = f->startup_present;

    p->config = initial_config ? f->config : empty;
    p->config_image = initial_config ? f->fixed_config : empty;
    p->startup_image = f->fixed_startup;
    p->config_attributes = initial_config ? f->config_attributes : 0;
    p->startup_attributes = f->startup_attributes;
    for (i = 0; i < f->count; ++i) {
        const SChange *change = &f->effects[i].forward;
        int release = change->before.presence == SP_ABSENT;

        if (same_name(change->object.object, f->config)) {
            if (cut == S2_BOOT_AFTER && release) {
                p->config = f->config;
                p->config_image = image_bytes(&change->after);
                p->config_attributes = change->after.data.value.dword;
            } else if (!release && cut != S2_BOOT_AFTER) {
                p->config_image = image_bytes(&change->before);
                p->config_attributes = change->before.data.value.dword;
            }
        } else if (same_name(change->object.object, f->startup)) {
            if (cut >= S2_BOOT_GUARDED && release) {
                startup_present = 1;
                p->startup_image = image_bytes(&change->after);
                p->startup_attributes = change->after.data.value.dword;
            } else if (!release) {
                if (cut < S2_BOOT_GUARDED) {
                    p->startup_image = image_bytes(&change->before);
                    p->startup_attributes = change->before.data.value.dword;
                } else
                    startup_present = 0;
            }
        }
    }
    if (cut == S2_BOOT_CONFIG_GAP ||
        (cut == S2_BOOT_AFTER && f->restore_config_absence)) {
        int fallback = f->freedos && f->fdconfig_present && f->config_present;
        p->config = fallback ? literal("CONFIG.SYS") : empty;
        p->config_image = fallback ? f->fallback_config : empty;
        p->config_attributes = fallback ? f->fallback_attributes : 0;
    }
    if (cut == S2_BOOT_STARTUP_GAP || p->bypass)
        startup_present = 0;
    p->startup = startup_present ? f->startup : empty;
    if (!startup_present) {
        p->startup_image = empty;
        p->startup_attributes = 0;
    }
}

static int next_move(const S2BootFiles *files, unsigned *at, SSpan live, int release)
{
    const SEffect *e;
    const SState *file;

    if (*at >= files->count)
        return 0;
    e = files->effects + (*at)++;
    file = release ? &e->forward.after : &e->forward.before;
    return s2_boot_move(e) && s2_equal(e->forward.object.object, live) &&
           file->presence == SP_PRESENT && file->data.value.type == SP_BINARY &&
           file->data.value.data.bytes &&
           (release ? e->forward.before.presence : e->forward.after.presence) == SP_ABSENT &&
           s2_object_equal(&e->forward.object, &e->inverse.object) &&
           s2_state_equal(&e->forward.before, &e->inverse.after) &&
           s2_state_equal(&e->forward.after, &e->inverse.before) &&
           e->owner_before.length && e->owner_after.length &&
           e->first_original.length && e->pre_run.length;
}

static int boot_inputs_valid(const S2BootFiles *f)
{
    const SState *startup = &f->default_startup;
    unsigned i, j;

    if (f->default_startup_known > 1u ||
        (startup->presence != SP_ABSENT &&
         (!f->default_startup_known || startup->presence != SP_PRESENT ||
          startup->data.value.type != SP_BINARY ||
          (startup->data.value.data.length && !startup->data.value.data.bytes))) ||
        f->program_count > SP_BOOT_PROGRAMS || (f->program_count && !f->programs))
        return 0;
    for (i = 0; i < f->program_count; ++i) {
        const SBootProgram *program = f->programs + i;

        if (!program->hash.bytes || !program->hash.length || !program->size ||
            !startup_utility(program->executable) ||
            !program->invocation.length || !program->invocation.bytes ||
            !batch_text(program->invocation, 0))
            return 0;
        for (j = 0; j < i; ++j)
            if (same_name(program->invocation, f->programs[j].invocation))
                return 0;
    }
    return 1;
}

int s2_boot_cut(const S2BootFiles *f, const S2BootProof *b,
                S2BootCut cut, SJDirection dir)
{
    S2BootPath p, expected;
    int starts_win;
    unsigned i, old = 0, trial = 0, bypass = 0;
    int removal, gap, new_trial, committed;

    if (!f || !f->effects || !f->count || !b || cut < S2_BOOT_BEFORE || cut > S2_BOOT_AFTER ||
        dir < SJ_FORWARD || dir > SJ_INVERSE || !b->path ||
        !s2_path83(f->worker, 0) || f->drive < 'A' || f->drive > 'Z' ||
        upper(f->worker.bytes[0]) != f->drive || !b->choices[cut] || b->choices[cut] > S2_LIMIT ||
        !boot_inputs_valid(f))
        return 0;
    removal = f->effects[0].operation == S_UNINSTALL;
    gap = cut == S2_BOOT_CONFIG_GAP || (cut == S2_BOOT_AFTER && f->restore_config_absence);
    new_trial = cut == S2_BOOT_AFTER && !f->follow_on && !removal;
    committed = f->follow_on == SJ_GUARD ||
                (f->follow_on == SJ_MENU && cut == S2_BOOT_AFTER);
    for (i = 0; i < b->choices[cut]; ++i) {
        memset(&p, 0, sizeof(p));
        if (b->path(b->ctx, cut, dir, i, &p) != SIO_OK ||
            !p.keyboard || !p.pointer || !p.prompt || !p.executables ||
            !s2_equal(p.worker, f->worker) || !s2_equal(p.recovery, f->recovery) ||
            !s2_same_boot_programs(p.programs, p.program_count, f->programs, f->program_count))
            return 0;
        expected = p;
        boot_images(f, cut, &expected);
        if ((!p.bypass && !startup_choice(f, &expected)) ||
            !same_name(p.config, expected.config) ||
            !same_name(root_name(p.startup, f->drive),
                       root_name(expected.startup, f->drive)) ||
            !s2_equal(p.config_image, expected.config_image) ||
            !s2_equal(p.startup_image, expected.startup_image) ||
            p.config_attributes != expected.config_attributes ||
            p.startup_attributes != expected.startup_attributes ||
            !trace_startup(f, expected.startup_image,
                           s2_config_choice(expected.config_image, p.choice, p.choice) ?
                           p.choice : literal(""),
                           same_name(expected.config, f->config), &starts_win) ||
            starts_win != !!p.starts_win ||
            ((gap || p.bypass || !f->guard || cut == S2_BOOT_STARTUP_GAP) && starts_win))
            return 0;
        if (p.bypass) {
            ++bypass;
            continue;
        }
        if (cut == S2_BOOT_STARTUP_GAP && !p.independent)
            return 0;
        if (same_name(p.choice, b->old_choice))
            ++old;
        if (same_name(p.choice, b->trial_choice))
            ++trial;
    }
    if ((b->bypass && !bypass) || bypass == b->choices[cut])
        return 0;
    if (new_trial)
        return old == 1u && trial == 1u;
    if (committed)
        return trial && !old;
    return gap || old || (removal && cut == S2_BOOT_AFTER && trial);
}

int s2_publish(const S2BootFiles *f, const S2BootProof *b, SPlan *p)
{
    unsigned at = 0, i, j;
    SJDirection dir;
    int startup, config, exists, restore_startup;
    const SEffect *replacement;
    SSpan guard_dir;

    if (!f || !b || !p || !f->effects || !f->count || f->count > 4u ||
        !f->volume.length || !s2_equal(f->volume, p->target.volume) ||
        !s2_path83(f->worker, 0) || !f->recovery.length ||
        !b->old_choice.length || !b->trial_choice.length ||
        same_name(b->old_choice, b->trial_choice) ||
        !same_name(f->config, literal(f->freedos && f->fdconfig_present ?
                                    "FDCONFIG.SYS" : "CONFIG.SYS")) ||
        (f->follow_on && (!f->committed ||
         (f->follow_on != SJ_MENU && f->follow_on != SJ_GUARD))) ||
        (f->follow_on == SJ_GUARD && (!f->guard || !f->committed_only)))
        return SP_PREREQUISITE;

    startup = f->guard && f->follow_on != SJ_MENU;
    config = f->follow_on != SJ_GUARD;
    restore_startup = f->follow_on != SJ_GUARD || f->original_startup.presence == SP_PRESENT;
    exists = f->fdconfig_present || f->config_present;
    if (startup && ((!s2_path83(f->startup, 1)) ||
        (f->startup_present && !next_move(f, &at, f->startup, 0)) ||
        (restore_startup && !next_move(f, &at, f->startup, 1))))
        return SP_SCHEMA;
    if (startup && (!s2_path83(f->guard_config, 0) ||
        f->guard_config.length != f->config.length + 3u ||
        upper(f->guard_config.bytes[0]) != f->drive ||
        !same_name(basename(f->guard_config, &guard_dir), f->config)))
        return SP_PREREQUISITE;
    if (f->restore_config_absence && (p->operation != S_UNINSTALL || !exists || !config))
        return SP_SCHEMA;
    if (config && ((exists && !next_move(f, &at, f->config, 0)) ||
        (!f->restore_config_absence && !next_move(f, &at, f->config, 1))))
        return SP_SCHEMA;
    if (at != f->count)
        return SP_SCHEMA;
    for (i = 0; i < at; ++i) {
        if (f->effects[i].operation != p->operation)
            return SP_SCHEMA;
        for (j = 0; j < i; ++j)
            if (same_name(f->effects[i].forward.object.field, f->effects[j].forward.object.field))
                return SP_SCHEMA;
    }
    replacement = f->effects + at - 1u;
    if (!f->follow_on && p->operation != S_UNINSTALL) {
        SSpan prior = { 0, 0 };
        if (exists)
            prior = f->effects[at - 2u].forward.before.data.value.data;
        if ((startup && f->startup_present &&
             reserved(prior, &f->effects[0].forward.before.data.value.data, 1u, b->trial_choice)) ||
            (b->prior_batch_count && !b->prior_batches) ||
            reserved(prior, b->prior_batches, b->prior_batch_count, b->trial_choice) ||
            !trial_menu(replacement->forward.after.data.value.data, b, f->freedos) ||
            !retained_config(prior, replacement->forward.after.data.value.data, b))
            return SP_PREREQUISITE;
    }
    for (dir = SJ_FORWARD; dir <= SJ_INVERSE; ++dir)
        if (!s2_boot_cut(f, b, S2_BOOT_BEFORE, dir) ||
            (startup && (!s2_boot_cut(f, b, S2_BOOT_STARTUP_GAP, dir) ||
                         !s2_boot_cut(f, b, S2_BOOT_GUARDED, dir))) ||
            (config && !s2_boot_cut(f, b, S2_BOOT_CONFIG_GAP, dir)) ||
            !s2_boot_cut(f, b, S2_BOOT_AFTER, dir))
            return SP_PREREQUISITE;
    p->flat_boot.program_count = f->program_count;
    if (f->program_count)
        memcpy(p->flat_boot.programs, f->programs,
               f->program_count * sizeof(*f->programs));
    p->flat_boot.default_startup_known = f->default_startup_known;
    p->flat_boot.default_startup = f->default_startup;
    p->flat_boot.published = 1;
    p->flat_boot.freedos = !!f->freedos;
    p->flat_boot.batch_name = f->startup;
    p->flat_boot.original_startup = f->original_startup;
    p->flat_boot.original_name = f->original_name;
    p->flat_boot.guarded_startup = f->guarded_startup;
    for (i = 0; i < f->count; ++i) {
        const SChange *move = &f->effects[i].forward;
        int release = move->before.presence == SP_ABSENT;

        if (same_name(move->object.object, f->config)) {
            if (release)
                p->flat_boot.config_after = move->after;
            else
                p->flat_boot.config_before = move->before;
        } else if (f->follow_on != SJ_GUARD) {
            if (release)
                p->flat_boot.guarded_startup = move->after;
            else {
                p->flat_boot.original_startup = move->before;
                p->flat_boot.original_name = move->object.field;
            }
        }
    }
    if (!config) {
        p->flat_boot.config_before.presence = SP_PRESENT;
        p->flat_boot.config_before.data.value.type = SP_BINARY;
        p->flat_boot.config_before.data.value.dword = f->config_attributes;
        p->flat_boot.config_before.data.value.data = f->fixed_config;
        p->flat_boot.config_after = p->flat_boot.config_before;
    }
    p->flat_boot.old_choice = b->old_choice;
    p->flat_boot.trial_choice = b->trial_choice;
    p->effects = f->effects;
    p->effect_count = f->count;
    return SP_OK;
}

static SU32 le(const unsigned char *p, unsigned n)
{
    SU32 result = 0;
    while (n)
        result = (result << 8) | p[--n];
    return result;
}

static int address(const S2ResidentRange *r, unsigned offset, unsigned length, SU32 *at)
{
    unsigned long end, base;

    if (r->segment < 0x50u || r->segment >= 0xffffu)
        return 0;
#if UINT_MAX > 0xffffu
    if (offset > 0xffffu)
        return 0;
#endif
    end = (unsigned long)offset + length;
    base = (unsigned long)r->segment * 16UL;
    if (end > 0x10000UL || end < offset ||
        base + end > 0x100000UL || r->high > 0x100000UL ||
        base + offset < r->low || base + end > r->high)
        return 0;
    *at = base + offset;
    return 1;
}

static int stamp_matches(const S2BootTrial *t, const S2BootStamp *s, SJWord boot)
{
    return s->publication == t->publication && s->attempt == t->attempt &&
           s->boot == boot;
}

static int observations(const S2BootTrial *t, const S2Evidence *e)
{
    SJWord boot = e->cold_boot.boot;

    return t->publication && t->attempt && boot > t->after_boot &&
           e->disk_before.boot == t->after_boot &&
           stamp_matches(t, &e->disk_before, t->after_boot) &&
           stamp_matches(t, &e->cold_boot, boot) &&
           stamp_matches(t, &e->resident, boot) &&
           stamp_matches(t, &e->disk_after, boot) &&
           stamp_matches(t, &e->modules, boot) &&
           stamp_matches(t, &e->consumer, boot) &&
           e->disk_before.sequence && e->disk_before.sequence < e->cold_boot.sequence &&
           e->cold_boot.sequence < e->resident.sequence &&
           e->resident.sequence < e->disk_after.sequence &&
           e->disk_after.sequence < e->modules.sequence &&
           e->modules.sequence < e->consumer.sequence &&
           t->volume.length && t->choice.length &&
           s2_equal(t->volume, e->volume) && s2_equal(t->choice, e->choice) &&
           s2_equal(t->config, e->config) && s2_equal(t->config_image, e->config_image) &&
           s2_equal(t->includes, e->includes) &&
           e->keyboard && e->pointer && e->delivered &&
           (t->absent ? !e->ring_owner && !e->platform_8042 :
            t->route == e->route &&
           (t->route == S2_INPUT_RING ? e->ring_owner && !e->platform_8042 :
            (t->route == S2_INPUT_MAILBOX ||
             (t->route == S2_INPUT_8042 && e->platform_8042)) && !e->ring_owner));
}

static int option_line(const S2BootTrial *t, const S2Evidence *e)
{
    unsigned char buf[S2_DEVICE_MAX + 1u];
    SSpan tail, tag;
    SU32 at, installation, generation;
    unsigned i, j;

    if (!t->invariant_count || t->invariant_count > S2_LIMIT ||
        !t->invariants || !t->invariant_offsets ||
        !address(&e->loader, t->optline, sizeof(buf), &at))
        return 0;
    for (i = 0; i < t->invariant_count; ++i) {
        SSpan invariant = t->invariants[i];
        unsigned start = t->invariant_offsets[i];
        SU32 mark;
        if (!invariant.length || !invariant.bytes ||
            !address(&e->loader, start, invariant.length, &mark))
            return 0;
        for (j = 0; j < invariant.length; ++j)
            if (e->read(e->ctx, mark + j, buf, 1u) != SIO_OK ||
                buf[0] != (unsigned char)invariant.bytes[j])
                return 0;
    }
    if (e->read(e->ctx, at, buf, sizeof(buf)) != SIO_OK)
        return 0;
    if (t->device.tail.length >= sizeof(buf) || buf[t->device.tail.length] != 0)
        return 0;
    for (i = 0; i < t->device.tail.length; ++i)
        if (buf[i] != (unsigned char)upper(t->device.tail.bytes[i]))
            return 0;
    tail.bytes = (const char *)buf;
    tail.length = i;
    if (!s2_tail_tag(tail, &tag, &installation, &generation))
        return 0;
    if (t->old_choice)
        return !tag.length || installation != t->installation || generation != t->generation;
    return tag.length && t->installation && t->generation &&
           installation == t->installation && generation == t->generation;
}

static int resident(const S2BootTrial *t, const S2Evidence *e)
{
    unsigned char hdr[8], words[8];
    SU32 at;
    unsigned size;
    const SBootLine *a = &t->device, *b = &e->device;

    if (!e->plat_at || e->absent || !e->read || !a->path.length || !a->image.length ||
        !t->core.length || !s2_equal(a->choice, t->choice) ||
        !s2_equal(a->choice, b->choice) || !s2_equal(a->block, b->block) ||
        !s2_equal(a->path, b->path) || !s2_equal(a->tail, b->tail) ||
        !s2_equal(a->image, b->image) || !s2_equal(a->image, e->image_before) ||
        !s2_equal(a->image, e->image_after) || !s2_equal(t->core, e->core_before) ||
        !s2_equal(t->core, e->core_after) || !s2_equal(t->modules, e->modules_seen) ||
        !address(&e->block, e->block.offset, sizeof(hdr), &at) ||
        e->read(e->ctx, at, hdr, sizeof(hdr)) != SIO_OK)
        return 0;
    size = (unsigned)le(hdr + 6, 2);
    if (le(hdr, 4) != 0x42433357UL || le(hdr + 4, 2) != t->version ||
        size < 36u || size != t->size || !address(&e->block, e->block.offset, size, &at) ||
        e->read(e->ctx, at + 12UL, words, 8u) != SIO_OK ||
        le(words, 4) != t->flags || le(words + 4, 4) != t->caps ||
        !s2_dos_pair_accepted((unsigned)le(hdr + 4, 2), le(words + 4, 4), NULL) ||
        e->read(e->ctx, at + 34UL, words, 2u) != SIO_OK ||
        le(words, 2) != e->loader.segment || e->loader.offset)
        return 0;
    if (!t->manifest.length || !s2_equal(t->manifest, e->manifest_seen))
        return 0;
    return option_line(t, e);
}

int s2_dos_proof(const S2BootTrial *t, const S2Evidence *e, SEvidence *out)
{
    if (!out)
        return SIO_UNREADABLE;
    memset(out, 0, sizeof(*out));
    out->proof = SJ_FAILED;
    if (!t || !e || !observations(t, e))
        return SIO_OK;
    if (t->absent ? !(t->old_choice && e->absent && !e->plat_at) : !resident(t, e))
        return SIO_OK;
    out->proof = SJ_PROVED;
    out->reference = t->publication;
    return SIO_OK;
}
