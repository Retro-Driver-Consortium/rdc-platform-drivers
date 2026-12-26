#include <string.h>
#include "s2.h"
#include "pairing.h"

static int printable(SSpan s)
{
    unsigned i;

    if (s.length && !s.bytes)
        return 0;
    for (i = 0; i < s.length; ++i)
        if ((unsigned char)s.bytes[i] < 32u || (unsigned char)s.bytes[i] > 126u)
            return 0;
    return 1;
}

static int text_is(SSpan a, const char *b)
{
    SSpan s;
    s.bytes = b;
    s.length = (unsigned)strlen(b);
    return s2_equal(a, s);
}

static int space(char c)
{
    return c == ' ' || c == '\t';
}

static int raw_token(SSpan raw, unsigned *at, int win32, S2Input *storage,
                     SSpan *out)
{
    int quoted = 0;
    char c;
    unsigned start, n;

    while (*at < raw.length && space(raw.bytes[*at]))
        ++*at;
    out->bytes = storage->bytes + storage->used;
    out->length = 0;
    while (*at < raw.length) {
        c = raw.bytes[*at];
        if (space(c) && !quoted)
            break;
        if (win32 && c == '\\') {
            start = *at;
            while (*at < raw.length && raw.bytes[*at] == '\\')
                ++*at;
            n = *at - start;
            if (*at < raw.length && raw.bytes[*at] == '"') {
                start = n;
                n /= 2u;
                if (start & 1u) {
                    while (n--) {
                        storage->bytes[storage->used++] = '\\';
                        ++out->length;
                    }
                    storage->bytes[storage->used++] = '"';
                    ++out->length;
                    ++*at;
                    continue;
                }
            }
            while (n--) {
                storage->bytes[storage->used++] = '\\';
                ++out->length;
            }
            continue;
        }
        ++*at;
        if (c == '"')
            quoted = !quoted;
        else {
            storage->bytes[storage->used++] = c;
            ++out->length;
        }
    }
    return !quoted && out->length;
}

int s2_parse_raw(SSpan raw, int has_image, S2Input *storage, SInput *input,
             SSpan *image)
{
    unsigned at = 0, i;
    SSpan *token;

    memset(input, 0, sizeof(*input));
    memset(image, 0, sizeof(*image));
    if (raw.length > S2_RAW_MAX || (raw.length && !raw.bytes))
        return S_PARSE_SYNTAX;
    for (i = 0; i < raw.length; ++i)
        if ((!space(raw.bytes[i]) && (unsigned char)raw.bytes[i] < 32u) ||
            (unsigned char)raw.bytes[i] > 126u)
            return S_PARSE_SYNTAX;
    storage->used = 0;
    if (has_image && !raw_token(raw, &at, 0, storage, image))
        return S_PARSE_SYNTAX;
    input->tokens = storage->token;
    while (at < raw.length) {
        while (at < raw.length && space(raw.bytes[at]))
            ++at;
        if (at == raw.length)
            break;
        if (input->count == S2_TOKENS)
            return S_PARSE_SYNTAX;
        token = storage->token + input->count++;
        if (!raw_token(raw, &at, has_image, storage, token))
            return S_PARSE_SYNTAX;
        if (token->length == 2u &&
            (token->bytes[0] == '/' || token->bytes[0] == '-') &&
            (token->bytes[1] == 'O' || token->bytes[1] == 'o')) {
            /* Consume the delimiter only. The remaining bytes belong to /O. */
            if (at < raw.length)
                ++at;
            input->device_tail.bytes = raw.bytes + at;
            input->device_tail.length = raw.length - at;
            break;
        }
    }
    return S_PARSE_OK;
}

static int put_span(unsigned char **p, unsigned *left, SSpan span)
{
    if (*left < 2u || span.length > *left - 2u || !printable(span))
        return 0;
    *(*p)++ = (unsigned char)span.length;
    *(*p)++ = (unsigned char)(span.length >> 8);
    if (span.length)
        memcpy(*p, span.bytes, span.length);
    *p += span.length;
    *left -= span.length + 2u;
    return 1;
}

unsigned s2_target_key(const S2Target *t, void *buffer, unsigned capacity)
{
    unsigned char *p = buffer;
    unsigned left, i;

    if (!t || !buffer || capacity < 4u || t->family < S2_DOS ||
        t->family > S2_MIXED || t->mode < S_MODE_NONE || t->mode > S_MODE_ENH ||
        t->drive < 'A' || t->drive > 'Z' || !t->volume.length ||
        !t->profile.length || (t->family != S2_DOS && !t->tree.length) ||
        (t->family >= S2_9X && !t->hives.length) ||
        (t->family == S2_DOS && (t->tree.length || t->hives.length)) ||
        (t->family == S2_EARLY && t->hives.length))
        return 0;
    *p++ = 1;
    *p++ = (unsigned char)t->family;
    *p++ = (unsigned char)t->mode;
    *p++ = (unsigned char)t->drive;
    left = capacity - 4u;
    if (!put_span(&p, &left, t->volume) || !put_span(&p, &left, t->profile) ||
        !put_span(&p, &left, t->tree) || !put_span(&p, &left, t->hives))
        return 0;
    for (i = 0; i < S_ENTRY_NT; ++i)
        if (!put_span(&p, &left, i == S_ENTRY_9X_WIN && !t->worker[i].length ?
                      t->future_win_worker : t->worker[i]))
            return 0;
    return capacity - left;
}

int s2_inventory(const S2IO *io, const S2Target *target, S2Inventory *out)
{
    int status;

    if (!io || !target || !out || !io->snapshot)
        return SIO_FOREIGN;
    memset(out, 0, sizeof(*out));
    status = io->snapshot(io->ctx, target, out);
    if (status == SIO_OK) {
        out->target = *target;
        if (out->pci_bar) {
            const S2PciBar *bar = out->pci_bar;

            if (!io->pci_config || bar->bus > 255u || bar->device > 31u ||
                bar->function > 7u || bar->bar > 5u)
                return SIO_FOREIGN;
            status = io->pci_config(io->ctx, bar, 0x10u + 4u * bar->bar, 0,
                                    &out->live_bar);
            if (status != SIO_OK)
                return status;
        }
        if (out->device) {
            out->facts.device_valid = s2_device_valid;
            out->facts.device_context = out->device;
        }
    }
    return status;
}

int s2_object_equal(const SObject *a, const SObject *b)
{
    return a->kind == b->kind && a->scope == b->scope &&
           s2_equal(a->object, b->object) && s2_equal(a->field, b->field);
}

int s2_state_equal(const SState *a, const SState *b)
{
    if (a->presence != b->presence)
        return 0;
    if (a->presence == SP_ABSENT)
        return 1;
    return a->data.value.type == b->data.value.type &&
           a->data.value.dword == b->data.value.dword &&
           s2_equal(a->data.value.data, b->data.value.data);
}

typedef struct {
    SKind kind;
    const char *rule, *object, *field;
    unsigned families;
    SScope scope;
    unsigned types;
} Rule;

#define DOS (1u << S2_DOS)
#define EARLY (1u << S2_EARLY)
#define WIN (1u << S2_9X)
#define MIXED (1u << S2_MIXED)
#define BINARY (1u << SP_BINARY)
#define DWORD (1u << SP_DWORD)
#define STRING (1u << SP_STRING)

/* Paths are canonical object IDs within the bound volume or Windows tree.
 * Namespace and typed values have their own objects and never imply children.
 */
static const Rule dos_rules[] = {
    { SP_DOS_STARTUP, "dos-startup", "CONFIG.SYS", "", DOS|EARLY|MIXED, SP_INSTANCE, BINARY },
    { SP_DOS_STARTUP, "dos-startup", "FDCONFIG.SYS", "", DOS|EARLY|MIXED, SP_INSTANCE, BINARY },
    { SP_DOS_STARTUP, "dos-startup", "AUTOEXEC.BAT", "", DOS|EARLY|MIXED, SP_INSTANCE, BINARY },
    { SP_DOS_STARTUP, "dos-startup", "FDAUTO.BAT", "", DOS|EARLY|MIXED, SP_INSTANCE, BINARY },
    { SP_FLAT_INI, "ini", "SYSTEM.INI", "", EARLY, SP_INSTANCE, BINARY },
    { SP_FLAT_INI, "ini", "WIN.INI", "", EARLY, SP_INSTANCE, BINARY },
    { SP_FLAT_FILE, "file", "PLATDRV.SYS", "", DOS|EARLY|MIXED, SP_INSTANCE, BINARY },
    { SP_FLAT_FILE, "file", "PLATCORE.BIN", "", DOS|EARLY|MIXED, SP_INSTANCE, BINARY },
    { SP_FLAT_FILE, "file", "PLAT.386", "", EARLY, SP_INSTANCE, BINARY },
    { SP_FAT_RENAME, "rename", "CONFIG.SYS", "CONFIG.SY~", DOS|EARLY|MIXED, SP_INSTANCE, BINARY }
};

static const Rule worker_rules[] = {
    { SP_FLAT_FILE, "file", "SETUP.EXE", "", DOS|EARLY|WIN|MIXED, SP_INSTANCE, BINARY },
    { SP_FLAT_FILE, "file", "PLATINST.EXE", "", DOS|EARLY|WIN|MIXED, SP_INSTANCE, BINARY },
    { SP_FLAT_FILE, "file", "PLATUNIN.EXE", "", DOS|EARLY|WIN|MIXED, SP_INSTANCE, BINARY },
    { SP_FLAT_FILE, "file", "PLATTMP.BIN", "", DOS|EARLY|WIN|MIXED, SP_INSTANCE, BINARY }
};

static const Rule win_rules[] = {
    { SP_FLAT_INI, "ini", "SYSTEM.INI", "", WIN|MIXED, SP_INSTANCE, BINARY },
    { SP_FLAT_INI, "ini-option", "SYSTEM.INI", "PLATDRV\\Options", WIN|MIXED,
      SP_INSTANCE, BINARY },
    { SP_FLAT_FILE, "file", "PLAT.VXD", "", WIN|MIXED, SP_INSTANCE, BINARY },
    { SP_FLAT_FILE, "file", "WIN4G.VXD", "", WIN|MIXED, SP_INSTANCE, BINARY },
    { SP_FAT_RENAME, "rename", "PLATDEV.INF", "PLATDEV.IN~", WIN|MIXED, SP_INSTANCE, BINARY },
    { SP_9X_HIVE, "hive", "SYSTEM.DAT", "", WIN|MIXED, SP_SHARED, BINARY },
    { SP_9X_HIVE, "hive", "USER.DAT", "", WIN|MIXED, SP_SHARED, BINARY },
    { SP_9X_VALUE, "value", "PLATDRV", "Options", WIN|MIXED, SP_INSTANCE, BINARY|DWORD|STRING },
    { SP_9X_VALUE, "registration", "UNINSTALL\\PLATFORM", "UninstallString", WIN|MIXED, SP_INSTANCE, STRING },
    { SP_9X_HOLD, "startup-hold", "IO.SYS", "", MIXED, SP_SHARED, BINARY },
    { SP_9X_HOLD, "startup-hold", "WIN.COM", "", WIN|MIXED, SP_SHARED, BINARY },
    { SP_9X_HOLD, "startup-hold", "VMM32.VXD", "", MIXED, SP_SHARED, BINARY },
    { SP_9X_BIND, "native-bind", "PLATDEV.INF", "", WIN|MIXED, SP_INSTANCE, BINARY },
    { SP_FLAT_ATTRS, "attrs", "IO.SYS", "", MIXED, SP_INSTANCE, DWORD },
    { SP_FLAT_ATTRS, "attrs", "IO.S2H", "", MIXED, SP_INSTANCE, DWORD },
    { SP_FLAT_ATTRS, "attrs", "WIN.COM", "", MIXED, SP_INSTANCE, DWORD },
    { SP_FLAT_ATTRS, "attrs", "WIN.S2H", "", MIXED, SP_INSTANCE, DWORD },
    { SP_FLAT_ATTRS, "attrs", "VMM32.VXD", "", MIXED, SP_INSTANCE, DWORD },
    { SP_FLAT_ATTRS, "attrs", "VMM32.S2H", "", MIXED, SP_INSTANCE, DWORD }
};

static const Rule *lookup(const Rule *table, unsigned count, const SEffect *e,
                          S2Family family)
{
    const SObject *o = &e->forward.object;
    unsigned i;

    for (i = 0; i < count; ++i)
        if (o->kind == table[i].kind && (table[i].families & (1u << family)) &&
            o->scope == table[i].scope && text_is(o->object, table[i].object) &&
            text_is(o->field, table[i].field) && text_is(e->rule, table[i].rule))
            return table + i;
    return 0;
}

static int state_valid(const SState *state, unsigned types, int mask)
{
    if (state->presence == SP_ABSENT)
        return 1;
    if (state->presence != SP_PRESENT || state->data.value.type < SP_DWORD ||
        state->data.value.type > SP_BINARY ||
        !(types & (1u << state->data.value.type)))
        return 0;
    if (state->data.value.type == SP_DWORD)
        return !state->data.value.data.length;
    return (mask || !state->data.value.dword) &&
           (!state->data.value.data.length || state->data.value.data.bytes);
}

static int overlaps(const SObject *, const SObject *);

static int reversed(const SChange *change, const SChange *inverse, unsigned types)
{
    int mask = change->object.kind == SP_9X_HOLD || change->object.kind == SP_FAT_RENAME;

    return state_valid(&change->before, types, mask) &&
           state_valid(&change->after, types, mask) &&
           !s2_state_equal(&change->before, &change->after) &&
           s2_object_equal(&change->object, &inverse->object) &&
           s2_state_equal(&change->before, &inverse->after) &&
           s2_state_equal(&change->after, &inverse->before);
}

static int registry_options(const SObject *o)
{
    return o->kind == SP_9X_VALUE && text_is(o->object, "PLATDRV") &&
           text_is(o->field, "Options");
}

int s2_system_hive(const SObject *o)
{
    return o->kind == SP_9X_HIVE && text_is(o->object, "SYSTEM.DAT");
}

static int children_valid(const SEffect *e)
{
    const SObject *o;
    unsigned i, j, types;

    if (e->child_count != e->inverse_child_count || e->child_count > S2_CHILDREN)
        return 0;
    if (!e->child_count)
        return 1;
    if (e->forward.object.kind != SP_9X_BIND || !e->children || !e->inverse_children)
        return 0;
    for (i = 0; i < e->child_count; ++i) {
        o = &e->children[i].object;
        if (o->scope != SP_INSTANCE)
            return 0;
        if (o->kind == SP_FLAT_FILE && text_is(o->object, "PLAT.VXD") && !o->field.length)
            types = BINARY;
        else if (registry_options(o))
            types = BINARY|STRING|DWORD;
        else
            return 0;
        if (!reversed(e->children + i, e->inverse_children + i, types))
            return 0;
        for (j = 0; j < i; ++j)
            if (overlaps(o, &e->children[j].object))
                return 0;
    }
    return 1;
}

static int effect_valid(const SEffect *e, SOperation operation, S2Family family)
{
    const SObject *o = &e->forward.object;
    const Rule *r;
    unsigned i, j;

    if (family < S2_DOS || family > S2_MIXED)
        return 0;
    if (o->kind != SP_9X_HOLD && e->required_clear)
        return 0;
    if (o->kind == SP_BOOT_PREREQUISITE)
        return family == S2_MIXED && e->operation == operation &&
               text_is(e->rule, "maintenance-boot") && o->scope == SP_INSTANCE &&
               !o->object.length && !o->field.length &&
               s2_object_equal(o, &e->inverse.object) &&
               e->forward.before.presence == SP_ABSENT &&
               e->forward.after.presence == SP_ABSENT &&
               e->inverse.before.presence == SP_ABSENT &&
               e->inverse.after.presence == SP_ABSENT &&
               !e->child_count && !e->inverse_child_count && !e->dependency_count &&
               !e->owner_before.length && !e->owner_after.length &&
               !e->first_original.length && !e->pre_run.length &&
               !e->reference_scope.length && !e->queue.length &&
               !e->intended_boot.length && !e->intended_set.length &&
               !e->effective_readback.length;
    r = lookup(worker_rules, sizeof(worker_rules) / sizeof(worker_rules[0]), e, family);
    if (!r && family != S2_9X)
        r = lookup(dos_rules, sizeof(dos_rules) / sizeof(dos_rules[0]), e, family);
    if (!r && family >= S2_9X)
        r = lookup(win_rules, sizeof(win_rules) / sizeof(win_rules[0]), e, family);
    if (!r && !(family < S2_9X && s2_boot_move(e)) &&
        !(family >= S2_9X && o->kind == SP_FAT_RENAME && o->scope == SP_INSTANCE &&
          text_is(e->rule, "image-publish")))
        return 0;
    if (e->dependency_count > S2_DEPENDENCIES ||
        (e->dependency_count && !e->dependencies))
        return 0;
    for (i = 0; i < e->dependency_count; ++i) {
        if (!e->dependencies[i].length || !printable(e->dependencies[i]))
            return 0;
        for (j = 0; j < i; ++j)
            if (s2_equal(e->dependencies[i], e->dependencies[j]))
                return 0;
    }
    if (o->kind == SP_9X_BIND &&
        (!e->queue.length || !e->intended_boot.length || !e->effective_readback.length))
        return 0;
    if (o->kind == SP_FAT_RENAME && !s2_boot_move(e) &&
        (e->forward.before.presence != SP_PRESENT ||
         e->forward.after.presence != SP_ABSENT || !e->owner_after.length))
        return 0;
    return e->operation == operation && children_valid(e) &&
           e->first_original.length && printable(e->first_original) &&
           e->pre_run.length && printable(e->pre_run) &&
           printable(e->owner_before) && printable(e->owner_after) &&
           (e->forward.before.presence == SP_ABSENT || e->owner_before.length) &&
           (e->forward.after.presence == SP_ABSENT || e->owner_after.length) &&
           reversed(&e->forward, &e->inverse, r ? r->types : BINARY);
}

static int overlaps(const SObject *a, const SObject *b)
{
    if (s2_equal(a->object, b->object))
        return a->kind != SP_9X_VALUE || b->kind != SP_9X_VALUE ||
               s2_equal(a->field, b->field);
    /* A SYSTEM.DAT swap overlaps every registry value, native-bind Options
     * children included: the value lives in the swapped hive, so the swap
     * would no longer read back at its sealed endpoint during Apply, hold
     * release or reversal. The swapped hive carries derived Options. */
    if ((s2_system_hive(a) &&
         b->kind == SP_9X_VALUE) ||
        (s2_system_hive(b) &&
         a->kind == SP_9X_VALUE))
        return 1;
    return (a->kind == SP_FAT_RENAME && s2_equal(a->field, b->object)) ||
           (b->kind == SP_FAT_RENAME && s2_equal(b->field, a->object)) ||
           (a->kind == SP_FAT_RENAME && b->kind == SP_FAT_RENAME &&
            s2_equal(a->field, b->field));
}

static int effects_overlap(const SEffect *a, const SEffect *b)
{
    const SObject *left, *right;
    unsigned i, j;

    for (i = 0; i <= a->child_count; ++i) {
        left = i ? &a->children[i - 1u].object : &a->forward.object;
        for (j = 0; j <= b->child_count; ++j) {
            right = j ? &b->children[j - 1u].object : &b->forward.object;
            if (overlaps(left, right))
                return 1;
        }
    }
    return 0;
}

int s2_hold_step(const SEffect *e)
{
    return e->forward.object.kind == SP_9X_HOLD ||
           e->forward.object.kind == SP_FLAT_ATTRS;
}

static int hold_attrs(const SEffect *e, const char *name, SSpan owner)
{
    return text_is(e->forward.object.object, name) &&
           e->forward.before.presence == SP_PRESENT &&
           e->forward.after.presence == SP_PRESENT &&
           s2_equal(e->owner_before, owner) && s2_equal(e->owner_after, owner);
}

typedef struct {
    const SEffect *clear, *rename, *restore;
} HoldRename;

static int scan_rename(const SPlan *p, unsigned *at, const char *name,
                       const char *alias, int release, HoldRename *out)
{
    const SEffect *e = p->effects;
    const SState *file;
    SU32 mask, original;

    memset(out, 0, sizeof(*out));
    if (*at < p->effect_count && e[*at].forward.object.kind == SP_FLAT_ATTRS)
        out->clear = e + (*at)++;
    if (*at == p->effect_count)
        return 0;
    out->rename = e + (*at)++;
    e = out->rename;
    if (e->forward.object.kind != SP_9X_HOLD ||
        !text_is(e->forward.object.object, name))
        return 0;
    file = release ? &e->forward.after : &e->forward.before;
    if (file->presence != SP_PRESENT ||
        (release ? e->forward.before.presence : e->forward.after.presence) != SP_ABSENT)
        return 0;
    if (!out->clear)
        return !e->required_clear;
    if (*at == p->effect_count || p->effects[*at].forward.object.kind != SP_FLAT_ATTRS)
        return 0;
    out->restore = p->effects + (*at)++;
    mask = file->data.value.dword;
    original = out->clear->forward.before.data.value.dword;
    return hold_attrs(out->clear, release ? alias : name, e->owner_before) &&
           hold_attrs(out->restore, release ? name : alias, e->owner_after) &&
           out->clear->forward.after.data.value.dword == mask &&
           out->restore->forward.before.data.value.dword == mask &&
           (original & e->required_clear) == e->required_clear &&
           mask == (original & ~e->required_clear) &&
           out->restore->forward.after.data.value.dword == original;
}

static int exact_release(const HoldRename *hold, const HoldRename *release)
{
    const SEffect *a = hold->rename, *b = release->rename;

    return reversed(&a->forward, &b->forward, BINARY) &&
           s2_equal(a->owner_before, b->owner_after) &&
           s2_equal(a->owner_after, b->owner_before) &&
           s2_equal(a->first_original, b->first_original) &&
           s2_equal(a->pre_run, b->pre_run) &&
           s2_equal(a->reference_scope, b->reference_scope) &&
           ((hold->clear == 0) == (release->clear == 0)) &&
           (!hold->clear ||
            (s2_state_equal(&hold->clear->forward.before, &release->restore->forward.after) &&
             s2_state_equal(&hold->restore->forward.after, &release->clear->forward.before)));
}

static int mixed_hold_valid(const SPlan *p)
{
    static const char *const names[] = { "IO.SYS", "WIN.COM", "VMM32.VXD" };
    static const char *const aliases[] = { "IO.S2H", "WIN.S2H", "VMM32.S2H" };
    HoldRename holds[sizeof(names) / sizeof(names[0])], release;
    unsigned at = 1, i, payload;

    if (p->effects[0].forward.object.kind != SP_BOOT_PREREQUISITE)
        return 0;
    for (i = 0; i < sizeof(holds) / sizeof(holds[0]); ++i)
        if (!scan_rename(p, &at, names[i], aliases[i], 0, holds + i))
            return 0;
    payload = at;
    while (at < p->effect_count && !s2_hold_step(p->effects + at) &&
           p->effects[at].forward.object.kind != SP_BOOT_PREREQUISITE)
        ++at;
    if (at == payload)
        return 0;
    while (i) {
        --i;
        if (!scan_rename(p, &at, names[i], aliases[i], 1, &release) ||
            !exact_release(holds + i, &release))
            return 0;
    }
    return at == p->effect_count;
}

static int dos_config(const SObject *);
static int startup_rename(const SObject *);

static int boot_move_pair(const SEffect *a, const SEffect *b)
{
    return s2_boot_move(a) && s2_boot_move(b) &&
           s2_equal(a->forward.object.object, b->forward.object.object) &&
           !s2_equal(a->forward.object.field, b->forward.object.field) &&
           a->forward.after.presence == SP_ABSENT &&
           b->forward.before.presence == SP_ABSENT;
}

int s2_schema_shape(const SPlan *p, const S2Target *target)
{
    unsigned i, j;
    S2Family family;

    if (!p || !target)
        return SP_SCHEMA;
    family = target->family;
    if (family < S2_DOS || family > S2_MIXED || p->version != SP_VERSION ||
        p->operation < S_INSTALL || p->operation > S_UNINSTALL ||
        !p->effect_count || p->effect_count > S2_LIMIT || !p->effects ||
        p->cleanup_count > S2_LIMIT ||
        (p->cleanup_count && !p->cleanup) ||
        !p->manifest.length || !p->source.length || !p->inventory.length ||
        !p->rights.length || !p->space.length || !p->filesystem.length ||
        !p->boot.length || (p->unattended != 0 && p->unattended != 1) ||
        !s2_equal(p->target.installation, target->tree) ||
        !s2_equal(p->target.volume, target->volume) ||
        !s2_equal(p->target.registry_view, target->hives) ||
        !s2_equal(p->target.control_set, target->profile))
        return SP_SCHEMA;
    for (i = 0; i < p->effect_count; ++i) {
        if (!effect_valid(p->effects + i, p->operation, family))
            return SP_SCHEMA;
        for (j = 0; j < i; ++j)
            if (!(family == S2_MIXED && s2_hold_step(p->effects + i) &&
                  s2_hold_step(p->effects + j)) &&
                !(j + 1u == i && boot_move_pair(p->effects + j, p->effects + i)) &&
                !(j + 1u == i && text_is(p->effects[j].rule, "image-publish") &&
                  text_is(p->effects[i].rule, "image-publish")) &&
                effects_overlap(p->effects + i, p->effects + j))
                return SP_SCHEMA;
    }
    if (family == S2_MIXED && !mixed_hold_valid(p))
        return SP_SCHEMA;
    for (i = 0; i < p->cleanup_count; ++i) {
        const SObject *o = &p->cleanup[i].forward.object;

        if (!effect_valid(p->cleanup + i, p->operation, family) ||
            text_is(p->cleanup[i].rule, "image-publish") ||
            dos_config(o) || startup_rename(o) || s2_boot_move(p->cleanup + i) ||
            (o->kind == SP_FLAT_FILE && text_is(o->object, "PLATDRV.SYS")) ||
            p->cleanup[i].forward.after.presence != SP_ABSENT ||
            p->cleanup[i].forward.object.kind == SP_9X_BIND ||
            p->cleanup[i].forward.object.kind == SP_BOOT_PREREQUISITE ||
            (family == S2_MIXED && s2_hold_step(p->cleanup + i)))
            return SP_SCHEMA;
        for (j = 0; j < i; ++j)
            if (effects_overlap(p->cleanup + i, p->cleanup + j))
                return SP_SCHEMA;
    }
    return SP_OK;
}


/* Consume bounded file spans, including exact whitespace in DEVICE tails. */
static SSpan take(SSpan *s, unsigned n)
{
    SSpan prefix = *s;

    prefix.length = n;
    if (n)
        s->bytes += n;
    s->length -= n;
    return prefix;
}

static void skip_space(SSpan *s)
{
    while (s->length && space(*s->bytes))
        take(s, 1u);
}

static SSpan trim(SSpan s)
{
    skip_space(&s);
    while (s.length && space(s.bytes[s.length - 1u]))
        --s.length;
    return s;
}

static int name_is(SSpan s, const char *name)
{
    unsigned i;
    char c;

    for (i = 0; i < s.length && name[i]; ++i) {
        c = s.bytes[i];
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        if (c != name[i])
            return 0;
    }
    return i == s.length && !name[i];
}

static SSpan file_bytes(const SState *s)
{
    SSpan bytes = { 0, 0 };

    if (s->presence == SP_PRESENT)
        bytes = s->data.value.data;
    return bytes;
}

static SSpan file_line(SSpan *file)
{
    unsigned n = 0;
    SSpan line;

    while (n < file->length && file->bytes[n] != '\r' && file->bytes[n] != '\n')
        ++n;
    line = take(file, n);
    while (file->length && (*file->bytes == '\r' || *file->bytes == '\n'))
        take(file, 1u);
    return line;
}

static SSpan assignment(SSpan *line)
{
    unsigned n = 0;
    SSpan key;

    while (n < line->length && line->bytes[n] != '=')
        ++n;
    key = take(line, n);
    if (line->length)
        take(line, 1u);
    return trim(key);
}

static int file_name_is(SSpan path, const char *name)
{
    unsigned i;

    if (path.length >= 2u && path.bytes[0] == '"' &&
        path.bytes[path.length - 1u] == '"') {
        take(&path, 1u);
        --path.length;
    }
    while (path.length && path.bytes[path.length - 1u] == '.')
        --path.length;
    for (i = path.length; i; --i)
        if (path.bytes[i - 1u] == '\\' || path.bytes[i - 1u] == '/' ||
            path.bytes[i - 1u] == ':')
            break;
    take(&path, i);
    return name_is(path, name);
}

static int dos_config(const SObject *o)
{
    return o->kind == SP_DOS_STARTUP &&
           (text_is(o->object, "CONFIG.SYS") || text_is(o->object, "FDCONFIG.SYS"));
}

static int startup_text(const SState *s)
{
    SSpan file = file_bytes(s);

    if (file.length && file.bytes[file.length - 1u] == '\x1a')
        --file.length;
    return !file.length ||
           (!memchr(file.bytes, 0, file.length) && !memchr(file.bytes, 0x1a, file.length));
}

static int same_name(SSpan a, SSpan b)
{
    unsigned i;
    char x, y;

    if (a.length != b.length)
        return 0;
    for (i = 0; i < a.length; ++i) {
        x = a.bytes[i];
        y = b.bytes[i];
        if (x >= 'a' && x <= 'z')
            x -= 'a' - 'A';
        if (y >= 'a' && y <= 'z')
            y -= 'a' - 'A';
        if (x != y)
            return 0;
    }
    return 1;
}

static SSpan section_name(SSpan line)
{
    SSpan name;
    unsigned n;

    line = trim(line);

    if (!line.length || *line.bytes != '[')
        return take(&line, 0);
    take(&line, 1u);
    for (n = 0; n < line.length && line.bytes[n] != ']'; ++n)
        ;
    if (n + 1u != line.length)
        return take(&line, 0);
    name = take(&line, n);
    return trim(name);
}

static int menu_choice(const SState *state, SSpan choice)
{
    SSpan file = file_bytes(state), line, key;
    unsigned n, matches = 0, menus = 0, blocks = 0;
    int menu = 0;

    while (file.length) {
        line = trim(file_line(&file));
        if (line.length && *line.bytes == '[') {
            key = section_name(line);
            menu = name_is(key, "MENU");
            menus += menu;
            blocks += same_name(key, choice);
        } else if (menu) {
            key = assignment(&line);
            if (!name_is(key, "MENUITEM"))
                continue;
            for (n = 0; n < line.length && line.bytes[n] != ','; ++n)
                ;
            if (same_name(trim(take(&line, n)), choice))
                ++matches;
        }
    }
    return menus == 1u && blocks == 1u && matches == 1u;
}

static SSpan path_token(SSpan *line)
{
    unsigned n;
    int quoted;

    skip_space(line);
    if (!line->length)
        return *line;
    quoted = *line->bytes == '"';
    n = quoted;
    while (n < line->length &&
           (quoted ? line->bytes[n] != '"' : !space(line->bytes[n])))
        ++n;
    if (quoted && n < line->length)
        ++n;
    return take(line, n);
}

static int device_directive(SSpan key)
{
    return name_is(key, "DEVICE") || name_is(key, "DEVICEHIGH");
}

static int dos_space(char c)
{
    return (unsigned char)c <= ' ';
}

/* parse_cmdline in dos/winstor.asm copies the driver path up to the first
 * byte at or below space or '/', and at most this many bytes. A longer path
 * leaves its rest at the start of the option tail. */
#define LOADER_PATH_MAX 80u

static int loader_path_end(char c)
{
    return dos_space(c) || c == '/';
}

static SSpan device_path_token(SSpan *line)
{
    unsigned n = 0;

    while (n < line->length && !loader_path_end(line->bytes[n]))
        ++n;
    return take(line, n);
}

/* The DOS file name characters besides letters and digits. A path holds
 * upper case only, so DOS and the planner compare the same bytes. */
static int dos_name_byte(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           (c && strchr("!#$%&'()-@^_`{}~", c) != NULL);
}

static int absolute_path(SSpan path)
{
    unsigned i, start = 3u;

    if (path.length < 4u || path.bytes[0] < 'A' || path.bytes[0] > 'Z' ||
        path.bytes[1] != ':' || path.bytes[2] != '\\')
        return 0;
    for (i = start; i < path.length; ++i) {
        char c = path.bytes[i];

        if (c == '\\') {
            if (i == start || path.bytes[i - 1u] == '.')
                return 0;
            start = i + 1u;
        } else if (c != '.' && !dos_name_byte(c)) {
            return 0;
        }
    }
    return path.bytes[path.length - 1u] != '.' && file_name_is(path, "PLATDRV.SYS");
}

static int device_path(SSpan raw, SSpan path, char drive)
{
    if (!absolute_path(path))
        return 0;
    if (raw.length && *raw.bytes == '\\' && path.bytes[0] == drive)
        take(&path, 2u);
    return same_name(raw, path);
}

/* Words of a DEVICE line, split where DOS or the loader could end a name. */
static int names_driver(SSpan rest)
{
    SSpan word;
    unsigned n;

    for (;;) {
        while (rest.length && (loader_path_end(*rest.bytes) || *rest.bytes == '='))
            take(&rest, 1u);
        if (!rest.length)
            return 0;
        for (n = 0; n < rest.length && !loader_path_end(rest.bytes[n]) &&
                    rest.bytes[n] != '='; ++n)
            ;
        word = take(&rest, n);
        if (file_name_is(word, "PLATDRV.SYS") || file_name_is(word, "WINUSB.SYS"))
            return 1;
    }
}

static int hex_digit(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}

/* MS-DOS 5 form "DEVICEHIGH SIZE=hexsize path". On success *line starts
 * at the blank before the path. */
static int size_prefix(SSpan *line)
{
    SSpan rest = *line;
    unsigned n = 0;

    if (rest.length < 5u || !name_is(take(&rest, 5u), "SIZE="))
        return 0;
    while (n < rest.length && hex_digit(rest.bytes[n]))
        ++n;
    if (!n || n == rest.length || !dos_space(rest.bytes[n]))
        return 0;
    take(&rest, n);
    *line = rest;
    return 1;
}

/* DOS 6 form "DEVICEHIGH /L:region[,min][;region[,min]] [/S] =path", as
 * MemMaker writes it. On success *line starts after the '='. */
static int switch_prefix(SSpan *line)
{
    SSpan rest = *line, word;
    unsigned n, i;

    while (rest.length && *rest.bytes == '/') {
        for (n = 0; n < rest.length && !dos_space(rest.bytes[n]) && rest.bytes[n] != '='; ++n)
            ;
        word = take(&rest, n);
        if (!name_is(word, "/S")) {
            if (word.length < 4u || !name_is(take(&word, 3u), "/L:") ||
                word.bytes[0] < '0' || word.bytes[0] > '9')
                return 0;
            for (i = 0; i < word.length; ++i)
                if ((word.bytes[i] < '0' || word.bytes[i] > '9') &&
                    word.bytes[i] != ',' && word.bytes[i] != ';')
                    return 0;
        }
        while (rest.length && dos_space(*rest.bytes))
            take(&rest, 1u);
    }
    if (rest.length == line->length || !rest.length || *rest.bytes != '=')
        return 0;
    take(&rest, 1u);
    *line = rest;
    return 1;
}

static SSpan device_keyword(SSpan key, int *conditional)
{
    unsigned i;

    if (key.length && key.bytes[key.length - 1u] == '?') {
        --key.length;
        *conditional = 1;
    }
    for (i = key.length; i; --i)
        if (key.bytes[i - 1u] == '?' || key.bytes[i - 1u] == '!') {
            take(&key, i);
            *conditional = 1;
            break;
        }
    return trim(key);
}

static int device_lines(const SState *state, const SBootLines *lines,
                        const S2Target *target, unsigned *coexist, int msdos)
{
    SSpan file = file_bytes(state), line, key, path, args, route_block, block = { 0, 0 };
    unsigned count = 0, n;
    int ambiguous = 0, blocks = 0, high;
    const SBootLine *entry;

    int qualified_choices = (msdos & 2) != 0;
    int freedos = !(msdos & 1);

    msdos &= 1;
    if (!startup_text(state) || lines->count > SP_BOOT_LINES)
        return 0;
    if (file.length && file.bytes[file.length - 1u] == '\x1a')
        --file.length;
    while (file.length) {
        line = file_line(&file);
        skip_space(&line);
        if (line.length && *line.bytes == '[') {
            block = section_name(line);
            blocks = 1;
            ambiguous |= !block.length;
            continue;
        }
        if (freedos) {
            SSpan prefix = s2_fd_prefix(line);
            if (prefix.length) {
                block = prefix;
                take(&line, prefix.length + 1u);
            } else {
                block.length = 0;
            }
        }
        /* Whitespace after the path is part of the loader input. */
        if (line.length && *line.bytes == ';')
            continue;
        for (n = 0; n < line.length && !dos_space(line.bytes[n]) && line.bytes[n] != '='; ++n)
            ;
        route_block = block;
        key = line;
        path = take(&key, n);
        if (name_is(path, "REM"))
            continue;
        if (device_directive(path)) {
            /* The documented forms are "DEVICE=", "DEVICEHIGH=", the
             * MemMaker switches before '=' and SIZE=hex. Another form
             * cannot be shown to load or skip the driver, so it is refused
             * only when it could name PLATDRV.SYS or WINUSB.SYS. */
            high = name_is(path, "DEVICEHIGH");
            while (key.length && dos_space(*key.bytes))
                take(&key, 1u);
            if (key.length && *key.bytes == '=') {
                take(&key, 1u);
            } else if (!high || !msdos ||
                       (!size_prefix(&key) && !switch_prefix(&key))) {
                if (names_driver(key))
                    return 0;
                continue;
            }
            line = key;
        } else {
            key = assignment(&line);
            if (!qualified_choices)
                ambiguous |= name_is(key, "INCLUDE") || name_is(key, "SUBMENU");
            if (!device_directive(device_keyword(key, &ambiguous)))
                continue;
        }
        /* Skip DEVICEHIGH switches before the path. Once the path starts,
         * the first slash or DOS whitespace belongs to the loader tail. */
        args = line;
        while (line.length) {
            if (dos_space(*line.bytes))
                take(&line, 1u);
            else if (*line.bytes == '/' && msdos)
                path_token(&line);
            else
                break;
        }
        if (line.length && *line.bytes == '/') {
            if (names_driver(args))
                return 0;
            continue;
        }
        path = device_path_token(&line);
        /* DOS cannot load a quoted name; an apostrophe is a name byte.
         * '=' is no name byte: SIZE= is documented only before the path. */
        if (path.length && memchr(path.bytes, '"', path.length))
            return 0;
        if (path.length && memchr(path.bytes, '=', path.length)) {
            if (names_driver(args))
                return 0;
            continue;
        }
        if (file_name_is(path, "WINUSB.SYS"))
            *coexist |= S2_WINUSB_DOS;
        if (!file_name_is(path, "PLATDRV.SYS"))
            continue;
        if (count == lines->count || path.length > LOADER_PATH_MAX)
            return 0;
        entry = lines->line + count++;
        if (!same_name(route_block, entry->block) || !device_path(path, entry->path, target->drive) ||
            !s2_equal(line, entry->tail) ||
            (route_block.length ? (qualified_choices ?
                             !s2_config_choice(file_bytes(state), entry->choice, route_block) :
                             (!same_name(route_block, entry->choice) ||
                              !menu_choice(state, entry->choice))) :
                            !same_name(target->profile, entry->choice)))
            return 0;
    }
    return count == lines->count && (!count || (!ambiguous &&
           (!blocks || lines->line[0].block.length)));
}

static int selected(SChoice choice, int enabled)
{
    return choice == S_OMITTED || (choice == S_SELECTED) == !!enabled;
}

static int startup_rename(const SObject *o)
{
    return o->kind == SP_FAT_RENAME &&
           (text_is(o->object, "CONFIG.SYS") || text_is(o->field, "CONFIG.SYS") ||
            text_is(o->object, "FDCONFIG.SYS") || text_is(o->field, "FDCONFIG.SYS"));
}

static int same_line(const SBootLine *a, const SBootLine *b)
{
    return same_name(a->choice, b->choice) && same_name(a->block, b->block) &&
           s2_equal(a->path, b->path) && s2_equal(a->image, b->image) &&
           s2_equal(a->tail, b->tail);
}

static int same_boot_image(const SBootLine *a, const SBootLine *b)
{
    return s2_equal(a->path, b->path) && s2_equal(a->image, b->image) &&
           s2_equal(a->tail, b->tail);
}

static int retained_profile(const SBootLines *before, const SBootLine *line)
{
    unsigned i;

    for (i = 0; i < before->count; ++i)
        if (same_name(before->line[i].choice, line->choice) &&
            same_boot_image(before->line + i, line))
            return 1;
    return 0;
}

static int retained_line(const SBootLines *before, const SBootLine *line)
{
    unsigned i;

    for (i = 0; i < before->count; ++i)
        if (same_line(before->line + i, line))
            return 1;
    return 0;
}

int s2_boot_parent(const SPlan *p, const SPlan *parent)
{
    const SFlatBoot *next = &p->flat_boot, *old = &parent->flat_boot;
    unsigned i;

    if (!s2_state_equal(&next->config_before, &old->config_after) ||
        !s2_equal(next->batch_name, old->batch_name) ||
        !s2_equal(next->original_name, old->original_name) ||
        next->freedos != old->freedos ||
        next->default_startup_known != old->default_startup_known ||
        !s2_state_equal(&next->default_startup, &old->default_startup) ||
        !s2_same_boot_programs(next->programs, next->program_count,
                               old->programs, old->program_count) ||
        !s2_state_equal(&next->original_startup, &old->original_startup) ||
        !s2_state_equal(&next->guarded_startup, &old->guarded_startup) ||
        !s2_equal(next->includes_before, old->includes_after) ||
        !s2_equal(next->startup, old->startup) ||
        !s2_equal(next->old_choice, old->old_choice) ||
        !s2_equal(next->trial_choice, old->trial_choice) ||
        next->installation != old->installation || next->generation != old->generation ||
        next->before.count != old->after.count)
        return 0;
    for (i = 0; i < next->before.count; ++i)
        if (!same_line(next->before.line + i, old->after.line + i))
            return 0;
    return 1;
}

static int line_fields(const SBootLines *lines)
{
    unsigned i;
    SSpan tag;
    SU32 installation, generation;

    if (lines->count > SP_BOOT_LINES)
        return 0;
    for (i = 0; i < lines->count; ++i) {
        const SBootLine *line = lines->line + i;

        if (!line->choice.length || !printable(line->choice) || !printable(line->block) ||
            !absolute_path(line->path) || !line->image.length || !printable(line->image) ||
            !s2_tail_tag(line->tail, &tag, &installation, &generation) ||
            (i && same_name(lines->line[0].choice, line->choice)))
            return 0;
    }
    return 1;
}

static int sealed_startup(const SPlan *p, const S2Target *target)
{
    const SFlatBoot *boot = &p->flat_boot;
    SBootLines empty = { 0 };
    unsigned i, ignored = 0;

    if (boot->published &&
        (!device_lines(&boot->config_before, &boot->before, target, &ignored, 2 | !boot->freedos) ||
         !device_lines(&boot->config_after, &boot->after, target, &ignored, 2 | !boot->freedos)))
        return 0;

    for (i = 0; i < p->effect_count; ++i) {
        const SChange *change = &p->effects[i].forward;
        int effective = s2_equal(change->object.object, boot->startup);

        if (effective && s2_boot_move(p->effects + i)) {
            const SBootLines *lines = change->before.presence == SP_PRESENT ?
                                      &boot->before : &boot->after;
            const SState *bytes = change->before.presence == SP_PRESENT ?
                                  &change->before : &change->after;
            if (!boot->published ||
                !s2_state_equal(bytes, change->before.presence == SP_PRESENT ?
                                &boot->config_before : &boot->config_after) ||
                !device_lines(bytes, lines, target, &ignored, 2 | !boot->freedos))
                return 0;
        } else if (startup_rename(&change->object)) {
            if (boot->startup.length || !device_lines(&change->before, &empty, target, &ignored,
                                                       !boot->freedos))
                return 0;
        } else if (dos_config(&change->object) &&
                   (!device_lines(&change->before, effective ? &boot->before : &empty,
                                  target, &ignored, !boot->freedos) ||
                    !device_lines(&change->after, effective ? &boot->after : &empty,
                                  target, &ignored, !boot->freedos))) {
            return 0;
        }
    }
    return 1;
}

int s2_boot_recipe(const SPlan *p, const SRecipe *r, const S2Target *target)
{
    const SFlatBoot *boot = &p->flat_boot;
    unsigned i, j, committed = 0, moves = 0;
    SSpan tag;
    SU32 installation, generation;

    for (i = 0; i < p->effect_count; ++i) {
        if (!s2_boot_move(p->effects + i))
            continue;
        moves = 1;
        if (!boot->published || !boot->attempt || boot->absent_route > S2_INPUT_RING ||
            !r->trial_command || !r->handoffs || r->handoffs > p->effect_count + 1u ||
            !r->handoff_cursors || r->handoff_cursors[r->handoffs - 1u] != p->effect_count ||
            !boot->old_choice.length || !boot->trial_choice.length ||
            !printable(boot->old_choice) || !printable(boot->trial_choice) ||
            same_name(boot->old_choice, boot->trial_choice) ||
            (!r->follow_on && p->operation != S_UNINSTALL &&
             (!(r->publication & SJ_MENU) || (r->retained & r->publication) != r->publication)))
            return 0;
        break;
    }

    if (moves && !r->follow_on) {
        for (i = 0; i < p->effect_count; ++i) {
            const SChange *change = &p->effects[i].forward;

            if (!s2_boot_move(p->effects + i) || s2_equal(change->object.object, boot->startup))
                continue;
            if (!s2_equal(change->object.object, boot->batch_name))
                return 0;
            if (change->before.presence == SP_PRESENT) {
                if (!s2_equal(change->object.field, boot->original_name) ||
                    !s2_state_equal(&change->before, &boot->original_startup))
                    return 0;
            } else if (!s2_state_equal(&change->after, &boot->guarded_startup)) {
                return 0;
            }
        }
    }
    if (moves && r->follow_on == SJ_GUARD) {
        const SChange *save, *restore;

        if (p->effect_count != (boot->original_startup.presence == SP_PRESENT ? 2u : 1u))
            return 0;
        save = &p->effects[0].forward;
        restore = &p->effects[p->effect_count - 1u].forward;
        if (!s2_equal(save->object.object, boot->batch_name) ||
            !s2_equal(restore->object.object, boot->batch_name) ||
            !s2_state_equal(&save->before, &boot->guarded_startup) ||
            !s2_state_equal(&restore->after, &boot->original_startup) ||
            !s2_state_equal(&boot->config_before, &boot->config_after))
            return 0;
    }
    if (boot->published) {
        if (boot->before.count > SP_BOOT_LINES || boot->after.count > SP_BOOT_LINES ||
            boot->resident_count > 2u * SP_BOOT_LINES)
            return 0;
        for (i = 0; i < boot->resident_count; ++i) {
            const SBootResident *resident = boot->resident + i;

            if (!resident->image.length || !resident->manifest.length || !resident->core.length ||
                !resident->modules.length || resident->size < 36u ||
                !s2_dos_pair_accepted(resident->version, resident->caps, NULL) ||
                !resident->invariant.length || resident->route > S2_INPUT_RING)
                return 0;
            for (j = 0; j < i; ++j)
                if (s2_equal(boot->resident[j].image, resident->image))
                    return 0;
        }
        for (i = 0; i < boot->before.count + boot->after.count; ++i) {
            const SBootLine *line = i < boot->before.count ? boot->before.line + i :
                                    boot->after.line + i - boot->before.count;
            for (j = 0; j < boot->resident_count; ++j)
                if (s2_equal(boot->resident[j].image, line->image))
                    break;
            if (j == boot->resident_count ||
                (!r->follow_on && p->operation != S_UNINSTALL &&
                 i >= boot->before.count && same_name(line->choice, boot->trial_choice) &&
                 !s2_equal(boot->resident[j].manifest, p->manifest)))
                return 0;
        }
    }
    if (moves != boot->published || !r->generation || (r->follow_on && r->follow_on != SJ_MENU &&
        r->follow_on != SJ_GUARD) || (r->follow_on && p->operation == S_UNINSTALL) ||
        !line_fields(&boot->before) || !line_fields(&boot->after) ||
        !sealed_startup(p, target))
        return 0;
    if (!boot->startup.length)
        return !boot->before.count && !boot->after.count &&
               !boot->installation && !boot->generation;
    if (target->family == S2_9X || (!text_is(boot->startup, "CONFIG.SYS") &&
                                   !text_is(boot->startup, "FDCONFIG.SYS")))
        return 0;
    for (i = 0; i < boot->after.count; ++i) {
        const SBootLine *line = boot->after.line + i;

        s2_tail_tag(line->tail, &tag, &installation, &generation);
        if (p->operation != S_UNINSTALL && tag.length &&
            installation == boot->installation && generation == boot->generation) {
            if (boot->published && !r->follow_on && !same_name(line->choice, boot->trial_choice))
                return 0;
            ++committed;
        } else if (!retained_line(&boot->before, line) &&
                 (!boot->old_choice.length || !retained_profile(&boot->before, line)))
            return 0;
    }
    if (p->operation == S_UNINSTALL) {
        if (!boot->installation)
            return !boot->generation;
        for (i = 0; i < boot->before.count; ++i) {
            s2_tail_tag(boot->before.line[i].tail, &tag, &installation, &generation);
            if (tag.length && installation == boot->installation &&
                generation == boot->generation && generation < r->generation)
                return 1;
        }
        return 0;
    }
    return committed == 1u && boot->installation &&
           (r->follow_on ? boot->generation < r->generation : boot->generation == r->generation);
}

static int resolved_images(const S2DeviceCheck *device, const SPlan *p,
                           const SBootLines *lines, int after)
{
    unsigned i;
    SSpan image;

    for (i = 0; i < lines->count; ++i) {
        const SBootLine *line = lines->line + i;

        if (!device->image ||
            !device->image(device->image_context, p, line->path, after, &image) ||
            !s2_equal(image, line->image))
            return 0;
    }
    return 1;
}

static int dos_policy(SPlan *p, const SCommand *c, const S2Inventory *inv,
                      const S2Move *move, const SRecipe *recipe, unsigned *coexist)
{
    const S2DeviceCheck *device = inv->device;
    SFlatBoot *boot = &p->flat_boot;
    SBootLines empty = { 0 };
    const SState *before = device ? device->current : NULL, *after = before;
    int publishes = 0;
    const SChange *change;
    S2Policy policy;
    SSpan tag;
    SU32 installation, generation;
    unsigned i, previous_coexist = 0;
    int msdos = !p->flat_boot.freedos;

    if (boot->published)
        boot->startup = inv->dos->files->config;
    if (device) {
        boot->startup = device->startup;
        if (!boot->startup.length) {
            boot->startup.bytes = "CONFIG.SYS";
            boot->startup.length = sizeof("CONFIG.SYS") - 1u;
        }
        boot->before = device->before;
        boot->after = device->after;
    } else if (c->device_tail.length || c->i2c != S_OMITTED) {
        return 0;
    }
    for (i = 0; i < p->effect_count; ++i) {
        change = &p->effects[i].forward;
        if (startup_rename(&change->object) && s2_boot_move(p->effects + i)) {
            if (!inv->dos || (!device && !device_lines(
                    change->before.presence == SP_PRESENT ? &change->before : &change->after,
                    &empty, &inv->target, coexist, msdos)))
                return 0;
            if (device && !s2_equal(boot->startup, change->object.object))
                return 0;
            if (device && !publishes && (!before || !s2_state_equal(before, &change->before)))
                return 0;
            after = &change->after;
            publishes = 1;
            continue;
        }
        if (startup_rename(&change->object) &&
            (device || !device_lines(&change->before, &empty, &inv->target, &previous_coexist,
                                     msdos)))
            return 0;
        if (!dos_config(&change->object))
            continue;
        if (device) {
            if (!s2_equal(boot->startup, change->object.object) ||
                !before || !s2_state_equal(before, &change->before))
                return 0;
            after = &change->after;
        } else if (!device_lines(&change->before, &empty, &inv->target, &previous_coexist,
                                 msdos) ||
                   !device_lines(&change->after, &empty, &inv->target, coexist,
                                 msdos)) {
            return 0;
        }
    }
    if (!device)
        return !boot->published || !boot->startup.length;
    if (!before || !device->policy || !device->edit ||
        !selected(c->i2c, device->policy->i2c) ||
        (inv->resources && device->policy->relocation != move->dos) ||
        !line_fields(&boot->before) || !line_fields(&boot->after) ||
        !device_lines(before, &boot->before, &inv->target, &previous_coexist,
                      (inv->dos ? 2 : 0) | msdos) ||
        !device_lines(after, &boot->after, &inv->target, coexist,
                      (inv->dos ? 2 : 0) | msdos) ||
        !resolved_images(device, p, &boot->before, 0) ||
        !resolved_images(device, p, &boot->after, 1))
        return 0;
    policy = *device->policy;
    if (p->operation == S_UNINSTALL) {
        if (policy.installation || policy.generation || c->device_tail.length)
            return 0;
        for (i = 0; i < boot->before.count; ++i) {
            s2_tail_tag(boot->before.line[i].tail, &tag, &installation, &generation);
            if (tag.length && generation > boot->generation) {
                boot->installation = installation;
                boot->generation = generation;
            }
        }
        for (i = 0; i < boot->after.count; ++i) {
            SSpan tail = boot->after.line[i].tail;

            if (tail.length > S2_DEVICE_MAX ||
                !s2_tail_tag(tail, &policy.previous_tag, &installation, &generation) ||
                s2_device_options(tail, c->device_tail, &policy, device->edit) != SP_OK ||
                !s2_equal(tail, device->edit->after))
                return 0;
        }
    } else if (recipe->follow_on) {
        if (policy.installation || policy.generation || c->device_tail.length)
            return 0;
        for (i = 0; i < boot->before.count; ++i) {
            if (s2_tail_tag(boot->before.line[i].tail, &tag, &installation, &generation) &&
                tag.length && s2_equal(tag, policy.previous_tag)) {
                boot->installation = installation;
                boot->generation = generation;
            }
        }
        for (i = 0; i < boot->after.count; ++i) {
            unsigned j;

            if (retained_line(&boot->before, boot->after.line + i))
                continue;
            if (recipe->follow_on != SJ_MENU || !inv->dos || boot->after.line[i].block.length)
                return 0;
            for (j = 0; j < boot->before.count; ++j)
                if (same_boot_image(boot->before.line + j, boot->after.line + i))
                    break;
            if (j == boot->before.count)
                return 0;
        }
    } else {
        if (!policy.installation || policy.generation != recipe->generation ||
            device->trial >= boot->after.count ||
            ((inv->target.family == S2_MIXED || inv->dos) && boot->before.count &&
             (boot->before.count != 1u || boot->after.count != 2u ||
              !(inv->dos ? retained_profile(&boot->before, boot->after.line + (1u - device->trial)) :
                same_line(boot->before.line, boot->after.line + (1u - device->trial))))) ||
            s2_device_options(device->inherited, c->device_tail, &policy, device->edit) != SP_OK ||
            !s2_equal(boot->after.line[device->trial].tail, device->edit->after))
            return 0;
        if (boot->before.count) {
            for (i = 0; i < boot->before.count; ++i)
                if (boot->before.count == 1u ||
                    same_name(boot->before.line[i].choice, boot->after.line[device->trial].choice))
                    break;
            if (i == boot->before.count || !s2_equal(boot->before.line[i].tail, device->inherited))
                return 0;
        } else if (device->inherited.length) {
            return 0;
        }
        boot->installation = policy.installation;
        boot->generation = policy.generation;
    }
    return 1;
}

typedef struct {
    SSpan options;
    unsigned option_count, win4g_count, all4g_count, coexist;
    int all4g;
} IniPolicy;

static int ini_policy(const SState *state, IniPolicy *out)
{
    SSpan file = file_bytes(state), line, key, path;
    enum { OTHER, PLATDRV, ENH, WIN4G, BOOT } section = OTHER;

    memset(out, 0, sizeof(*out));
    if (file.length && (memchr(file.bytes, 0, file.length) ||
                        memchr(file.bytes, 0x1a, file.length)))
        return 0;
    while (file.length) {
        line = file_line(&file);
        skip_space(&line);
        if (!line.length || *line.bytes == ';')
            continue;
        if (*line.bytes == '[') {
            line = section_name(line);
            if (!line.length)
                return 0;
            section = OTHER;
            if (name_is(line, "PLATDRV"))
                section = PLATDRV;
            else if (name_is(line, "386ENH"))
                section = ENH;
            else if (name_is(line, "WIN4G"))
                section = WIN4G;
            else if (name_is(line, "BOOT"))
                section = BOOT;
            continue;
        }
        key = assignment(&line);
        if (section == PLATDRV && name_is(key, "OPTIONS")) {
            if (!s2_ini_options_valid(line))
                return 0;
            if (!out->option_count++)
                out->options = line;
        } else if (section == ENH && name_is(key, "DEVICE")) {
            path = path_token(&line);
            if (file_name_is(path, "WIN4G.VXD"))
                ++out->win4g_count;
            if (file_name_is(path, "WINUSB.VXD") || file_name_is(path, "WINUSB.386"))
                out->coexist |= S2_WINUSB_VXD;
        } else if (section == BOOT && name_is(key, "MOUSE.DRV")) {
            if (file_name_is(path_token(&line), "WINMOUSE.DRV"))
                out->coexist |= S2_WINMOUSE;
        } else if (section == WIN4G && name_is(key, "ALL4G")) {
            ++out->all4g_count;
            line = trim(line);
            if (!text_is(line, "0") && !text_is(line, "1"))
                return 0;
            out->all4g = text_is(line, "1");
        }
    }
    return out->option_count <= 1u && out->win4g_count <= 1u && out->all4g_count <= 1u;
}

static S2Scope ini_scope(const IniPolicy *ini)
{
    if (!ini->win4g_count)
        return S2_MOVE_OFF;
    return ini->all4g ? S2_MOVE_ALL : S2_MOVE_NORMAL;
}

static int option_object(const SObject *o)
{
    return registry_options(o) ||
           (o->kind == SP_FLAT_INI && text_is(o->field, "PLATDRV\\Options"));
}

static int same_dependencies(const SEffect *, const SEffect *);

static int same_option(const SEffect *actual, const SEffect *expected)
{
    if (!s2_equal(actual->rule, expected->rule) ||
        !s2_state_equal(&actual->forward.before, &expected->forward.before) ||
        !s2_state_equal(&actual->forward.after, &expected->forward.after) ||
        !s2_equal(actual->owner_before, expected->owner_before) ||
        !s2_equal(actual->owner_after, expected->owner_after) ||
        !s2_equal(actual->first_original, expected->first_original) ||
        !s2_equal(actual->pre_run, expected->pre_run) ||
        !s2_equal(actual->reference_scope, expected->reference_scope) ||
        !s2_equal(actual->queue, expected->queue) ||
        !s2_equal(actual->intended_boot, expected->intended_boot) ||
        !s2_equal(actual->intended_set, expected->intended_set) ||
        !s2_equal(actual->effective_readback, expected->effective_readback) ||
        !same_dependencies(actual, expected))
        return 0;
    return 1;
}

typedef struct {
    SState before, after;
    unsigned introduced;
    int set;
} OptionsProjection;

static void ini_option_state(SState *state, const IniPolicy *ini)
{
    memset(state, 0, sizeof(*state));
    state->presence = ini->option_count ? SP_PRESENT : SP_ABSENT;
    state->data.value.type = SP_BINARY;
    state->data.value.data = ini->options;
}

static int matches_projection(const OptionsProjection *projection,
                               const S2OptionSource *source, const SEffect *expected)
{
    SState absent;
    const SState *before;

    if (!projection->set)
        return !expected;
    if (!source || !source->known)
        return !expected && s2_state_equal(&projection->before, &projection->after);
    memset(&absent, 0, sizeof(absent));
    before = source->effect ? &source->effect->forward.before : &absent;
    return s2_state_equal(&projection->before, before) &&
           s2_state_equal(&projection->after, expected ? &expected->forward.after : before);
}

static int whole_ini(const SEffect *e, S2Scope current, S2Scope wanted,
                     OptionsProjection *projection)
{
    IniPolicy before, after;

    if (projection->set || !ini_policy(&e->forward.before, &before) ||
        !ini_policy(&e->forward.after, &after) ||
        ini_scope(&before) != current || ini_scope(&after) != wanted)
        return 0;
    ini_option_state(&projection->before, &before);
    ini_option_state(&projection->after, &after);
    projection->introduced = after.coexist;
    projection->set = 1;
    return 1;
}

static int system_hive(const SEffect *e, const S2Inventory *inv,
                       S2Scope current, S2Scope wanted, OptionsProjection *projection)
{
    S2HivePolicy before, after;

    if (projection->set || !inv->hive_policy ||
        (inv->target.family != S2_MIXED && inv->target.mode != S_MODE_DOS) ||
        !inv->hive_policy(inv->hive_context, &inv->target, &e->forward.before, &before) ||
        !inv->hive_policy(inv->hive_context, &inv->target, &e->forward.after, &after) ||
        before.scope != current || after.scope != wanted ||
        ((before.coexist | after.coexist) & ~S2_COEXIST_ALL) ||
        !state_valid(&before.options, BINARY|DWORD|STRING, 0) ||
        !state_valid(&after.options, BINARY|DWORD|STRING, 0))
        return 0;
    projection->before = before.options;
    projection->after = after.options;
    projection->introduced = after.coexist;
    projection->set = 1;
    return 1;
}

static int windows_policy(const SPlan *p, const SCommand *c, const S2Inventory *inv,
                          const S2Move *move, unsigned dos_coexist)
{
    S2Policy policy;
    SPlan expected;
    S2Inventory post;
    S2OptionSources sources;
    OptionsProjection ini, hive, child;
    const SEffect *direct[2] = { NULL, NULL };
    const SEffect *wanted[2] = { NULL, NULL };
    const SEffect *e;
    const SObject *o;
    S2Scope current = inv->resources ? inv->resources->win4g.effective : S2_MOVE_OFF;
    unsigned i, j, index, coexist;
    int image_added = 0;

    memset(&ini, 0, sizeof(ini));
    memset(&hive, 0, sizeof(hive));
    memset(&child, 0, sizeof(child));
    for (i = 0; i < p->effect_count + p->cleanup_count; ++i) {
        int cleanup = i >= p->effect_count;

        e = cleanup ? p->cleanup + (i - p->effect_count) : p->effects + i;
        o = &e->forward.object;
        if (option_object(o) && p->operation != S_UNINSTALL) {
            index = o->kind == SP_FLAT_INI;
            if (cleanup || direct[index])
                return 0;
            direct[index] = e;
        }
        for (j = 0; j < e->child_count; ++j) {
            if (!option_object(&e->children[j].object))
                continue;
            if (child.set || !inv->options || !inv->options->registry.known)
                return 0;
            child.before = e->children[j].before;
            child.after = e->children[j].after;
            child.set = 1;
        }
        if (s2_system_hive(o) &&
            (cleanup || !system_hive(e, inv, current, move->win4g, &hive)))
            return 0;
        if (o->kind == SP_FLAT_INI && !o->field.length && text_is(o->object, "SYSTEM.INI") &&
            (cleanup || !whole_ini(e, current, move->win4g, &ini)))
            return 0;
        if (o->kind == SP_FLAT_FILE && text_is(o->object, "WIN4G.VXD")) {
            image_added = e->forward.after.presence == SP_PRESENT;
            if (image_added != (move->win4g != S2_MOVE_OFF))
                return 0;
        }
    }
    if ((!ini.set && !hive.set && current != move->win4g) ||
        (!current && move->win4g && !image_added))
        return 0;
    coexist = ini.introduced | hive.introduced | dos_coexist;
    memset(&expected, 0, sizeof(expected));
    expected.operation = p->operation;
    if (inv->win_policy && p->operation != S_UNINSTALL) {
        if (!inv->options || !inv->option_workspace)
            return 0;
        policy = *inv->win_policy;
        policy.options = inv->option_workspace;
        if (inv->resources)
            policy.relocation = move->win4g;
        sources = *inv->options;
        if (ini.set)
            sources.coexist_ini = ini.introduced;
        if (hive.set)
            sources.coexist_hive = hive.introduced;
        sources.coexist_present |= dos_coexist;
        post = *inv;
        post.options = &sources;
        if (!selected(c->i2c, policy.i2c) || !selected(c->smbus, policy.smbus) ||
            s2_9x_options(&post, &policy, &expected) != SP_OK)
            return 0;
    } else if (p->operation != S_UNINSTALL &&
               (coexist || inv->options || c->i2c != S_OMITTED || c->smbus != S_OMITTED)) {
        return 0;
    }
    for (j = 0; j < expected.effect_count; ++j)
        wanted[expected.effects[j].forward.object.kind == SP_FLAT_INI] = expected.effects + j;
    if (direct[0] && (!wanted[0] || !same_option(direct[0], wanted[0])))
        return 0;
    if (direct[1] && (!wanted[1] || !same_option(direct[1], wanted[1])))
        return 0;
    return matches_projection(hive.set ? &hive : &child,
                              inv->options ? &inv->options->registry : NULL,
                              direct[0] ? NULL : wanted[0]) &&
           (p->operation == S_UNINSTALL ||
            matches_projection(&ini, inv->options ? &inv->options->ini : NULL,
                               direct[1] ? NULL : wanted[1]));
}

static int s2_schema(SPlan *p, const SCommand *c, const S2Inventory *inv,
                     const S2Move *move, const SRecipe *recipe)
{
    unsigned coexist = 0;

    if (s2_schema_shape(p, &inv->target) != SP_OK ||
        (inv->target.family != S2_9X && !dos_policy(p, c, inv, move, recipe, &coexist)) ||
        (inv->target.family >= S2_9X && !windows_policy(p, c, inv, move, coexist)) ||
        !s2_boot_recipe(p, recipe, &inv->target))
        return SP_SCHEMA;
    return SP_OK;
}

int s2_plan(const SCommand *c, const S2Inventory *inv, const S2Media *media,
            const SRecipe *recipe, SPlan *plan)
{
    S2Move move;
    int status;

    if (!c || !inv || !recipe || !plan || recipe->operation != (unsigned)c->operation + 1u)
        return SP_SCHEMA;
    if (!media || !media->manifest || !inv->manifest ||
        (media->manifest->i2c_binding != SP_I2C_NONE &&
         media->manifest->i2c_binding != SP_I2C_FLAT_SUFFIX &&
         media->manifest->i2c_binding != SP_I2C_NATIVE) ||
        media->manifest->i2c_binding != inv->manifest->i2c_binding ||
        !s2_equal(media->manifest->identity, inv->manifest->identity) ||
        !s2_equal(media->manifest->source, inv->manifest->source) ||
        sp_pairing_check(inv->manifest, &inv->observed) != SP_OK)
        return SP_PREREQUISITE;
    if (inv->facts.competing_owner || inv->facts.incomplete_stand_down)
        return SP_OWNER;
    memset(&move, 0, sizeof(move));
    if (inv->resources) {
        status = s2_mover(inv, c, &move);
        if (status != SP_OK)
            return status;
    }
    memset(plan, 0, sizeof(*plan));
    plan->version = SP_VERSION;
    plan->operation = c->operation;
    plan->target.installation = inv->target.tree;
    plan->target.volume = inv->target.volume;
    plan->target.registry_view = inv->target.hives;
    plan->target.control_set = inv->target.profile;
    plan->manifest = inv->manifest->identity;
    plan->source = inv->manifest->source;
    plan->inventory = inv->observed.identity;
    plan->rights = inv->observed.rights;
    plan->space = inv->observed.space;
    plan->filesystem = inv->observed.filesystem;
    plan->boot = inv->observed.boot;
    plan->unattended = (c->flags & S_FLAG_UNATTENDED) != 0;
    plan->flat_boot.freedos = !!inv->freedos;
    plan->effects = media->effects;
    plan->effect_count = media->count;
    plan->cleanup = media->cleanup;
    plan->cleanup_count = media->cleanup_count;
    if (inv->dos && inv->target.family < S2_9X) {
        SSpan recovery;

        recovery.bytes = recipe->recover_command;
        recovery.length = recovery.bytes ? (unsigned)strlen(recovery.bytes) : 0;
        if (!inv->dos->files || !s2_equal(inv->dos->files->recovery, recovery) ||
            inv->dos->files->follow_on != recipe->follow_on ||
            inv->dos->files->effects != media->effects ||
            inv->dos->files->count != media->count)
            return SP_SCHEMA;
        if (!recipe->follow_on && c->operation != S_UNINSTALL &&
            !!(recipe->publication & SJ_GUARD) != !!inv->dos->files->guard)
            return SP_SCHEMA;
        status = s2_dos_plan(inv, c, plan);
        if (status != SP_OK)
            return status;
        if (inv->dos->resident_count > 2u * SP_BOOT_LINES ||
            (inv->dos->resident_count && !inv->dos->residents))
            return SP_SCHEMA;
        plan->flat_boot.resident_count = inv->dos->resident_count;
        if (inv->manifest->flat_provider.kind == SP_PROVIDER_DOS) {
            const SProvider *provider = &inv->manifest->flat_provider;
            unsigned i;

            for (i = 0; i < inv->dos->resident_count; ++i) {
                const SBootResident *resident = inv->dos->residents + i;
                if (s2_equal(resident->manifest, inv->manifest->identity) &&
                    (!s2_equal(resident->image, provider->image_hash) ||
                     !s2_equal(resident->core, provider->core_hash) ||
                     resident->caps != provider->capabilities))
                    return SP_PREREQUISITE;
            }
        }
        if (inv->dos->resident_count)
            memcpy(plan->flat_boot.resident, inv->dos->residents,
                   inv->dos->resident_count * sizeof(plan->flat_boot.resident[0]));
        plan->flat_boot.includes_before = inv->dos->includes_before;
        plan->flat_boot.includes_after = inv->dos->includes_after;
        plan->flat_boot.attempt = inv->dos->attempt;
        plan->flat_boot.after_boot = inv->dos->after_boot;
        plan->flat_boot.absent_route = inv->dos->absent_route;
    }
    return s2_schema(plan, c, inv, &move, recipe);
}

static int same_children(const SEffect *a, const SEffect *b)
{
    unsigned i;

    if (a->child_count != b->child_count || (b->child_count && !b->children))
        return 0;
    for (i = 0; i < a->child_count; ++i)
        if (!s2_object_equal(&a->children[i].object, &b->children[i].object) ||
            !s2_state_equal(&a->children[i].after, &b->children[i].after))
            return 0;
    return 1;
}

static int same_dependencies(const SEffect *a, const SEffect *b)
{
    unsigned i;

    if (a->dependency_count != b->dependency_count ||
        (b->dependency_count && !b->dependencies))
        return 0;
    for (i = 0; i < a->dependency_count; ++i)
        if (!s2_equal(a->dependencies[i], b->dependencies[i]))
            return 0;
    return 1;
}

int s2_authorize(const SEffect *effect, const S2Inventory *inv)
{
    unsigned i, j;

    if (!inv->manifest || !inv->manifest->rules ||
        (inv->observed.reference_count && !inv->observed.references))
        return SP_GUARD_BLOCKED;
    for (i = 0; i < effect->dependency_count; ++i) {
        for (j = 0; j < inv->observed.reference_count; ++j)
            if (s2_equal(effect->dependencies[i], inv->observed.references[j]))
                break;
        if (j == inv->observed.reference_count)
            return SP_GUARD_BLOCKED;
    }
    for (i = 0; i < inv->manifest->rule_count; ++i) {
        const SEffect *r = inv->manifest->rules + i;
        if (effect->operation == r->operation &&
            effect->required_clear == r->required_clear &&
            s2_equal(effect->rule, r->rule) &&
            s2_object_equal(&effect->forward.object, &r->forward.object) &&
            s2_state_equal(&effect->forward.after, &r->forward.after) &&
            s2_equal(effect->owner_after, r->owner_after) &&
            s2_equal(effect->queue, r->queue) &&
            s2_equal(effect->intended_boot, r->intended_boot) &&
            s2_equal(effect->intended_set, r->intended_set) &&
            s2_equal(effect->effective_readback, r->effective_readback) &&
            s2_equal(effect->reference_scope, r->reference_scope) &&
            same_dependencies(effect, r) && same_children(effect, r))
            return SP_GUARD_OK;
    }
    return SP_GUARD_BLOCKED;
}

int s2_guard(const SEffect *e, const S2Inventory *inv, SJDirection direction)
{
    const SChange *change = direction == SJ_INVERSE ? &e->inverse : &e->forward;
    SSpan owner = direction == SJ_INVERSE ? e->owner_after : e->owner_before;
    unsigned i;

    if (!effect_valid(e, e->operation, inv->target.family) ||
        s2_authorize(e, inv) != SP_GUARD_OK ||
        (direction == SJ_FORWARD &&
         sp_pairing_check(inv->manifest, &inv->observed) != SP_OK))
        return SP_GUARD_BLOCKED;
    for (i = 0; i < inv->observed.object_count; ++i) {
        const SObserved *o = inv->observed.objects + i;
        if (s2_object_equal(&change->object, &o->object))
            return s2_state_equal(&o->current, &change->before) &&
                   s2_equal(owner, o->owner) &&
                   s2_equal(e->first_original, o->first_original) &&
                   s2_equal(e->pre_run, o->pre_run) &&
                   s2_equal(e->reference_scope, o->reference_scope) &&
                   !o->other_references ? SP_GUARD_OK : SP_GUARD_BLOCKED;
    }
    return SP_GUARD_BLOCKED;
}
