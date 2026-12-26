#include <string.h>
#include "s2.h"

/* Control-block bits from winapi.h. The fixture links the core parser and
 * checks these values against its actual output in both memory models. */
#define NOI2C   0x80000000UL
#define NOKBC   0x0400u
#define NOSMB   0x2000u
#define NORELOC 0x0040u
#define ALL4G   0x0800u

static const struct {
    const char *name;
    SU32 opts, opts2;
} switches[] = {
    { "NOI2C",   NOI2C, 0 },
    { "NOKBC",   NOKBC, 0 },
    { "NORELOC", 0, NORELOC },
    { "ALL4G",   0, ALL4G },
    { "NOSMB",   0, NOSMB },
    { "NOTP",    0, 0x1000u },
    { "NOPS2",   0, 0x0400u },
    { "D",       0x0020u, 0 },
    { "COM1",    0x0200u, 0 },
    { "S",       0x10000UL, 0 }
};

typedef struct {
    SSpan text;
    unsigned at;
} Scan;

static SSpan span(const char *p, unsigned n)
{
    SSpan s;
    s.bytes = p;
    s.length = n;
    return s;
}

static SSpan clip(SSpan s, unsigned limit)
{
    if (s.length > limit)
        s.length = limit;
    return s;
}

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

static int delimiter(char c)
{
    return c == ' ' || c == '\t' || c == ',';
}

static int text_valid(SSpan s, unsigned max)
{
    unsigned i;

    if (s.length > max || (s.length && !s.bytes))
        return 0;
    for (i = 0; i < s.length; ++i)
        if (s.bytes[i] != '\t' && (s.bytes[i] < ' ' || s.bytes[i] > '~'))
            return 0;
    return 1;
}

static int match(SSpan s, const char *name)
{
    unsigned i;

    for (i = 0; name[i]; ++i)
        if (i == s.length || upper(s.bytes[i]) != name[i])
            return 0;
    return i == s.length || s.bytes[i] == ':';
}

static int chunk(Scan *s, unsigned *begin, SSpan *word)
{
    unsigned first;

    while (s->at < s->text.length && delimiter(s->text.bytes[s->at]))
        ++s->at;
    if (s->at == s->text.length)
        return 0;
    *begin = s->at;
    if (s->text.bytes[s->at] == '/' || s->text.bytes[s->at] == '-')
        ++s->at;
    first = s->at;
    while (s->at < s->text.length && s->at - first < 23u &&
           !delimiter(s->text.bytes[s->at]))
        ++s->at;
    *word = span(s->text.bytes + first, s->at - first);
    return 1;
}

static S2Bits read_bits(SSpan text, unsigned *tags)
{
    Scan s;
    SSpan word;
    S2Bits bits;
    unsigned start, i;

    bits.opts = bits.opts2 = 0;
    *tags = 0;
    s.text = text;
    s.at = 0;
    while (chunk(&s, &start, &word)) {
        if (match(word, "S2GEN"))
            ++*tags;
        for (i = 0; i < sizeof(switches) / sizeof(switches[0]); ++i) {
            if (match(word, switches[i].name)) {
                bits.opts |= switches[i].opts;
                bits.opts2 |= switches[i].opts2;
                break;
            }
        }
    }
    return bits;
}

/* Reserve explicit slash and hyphen spellings even where the host's
 * chunk boundaries would hide them from the core option table. */
static int reserved_tag(SSpan text)
{
    unsigned i;
    SSpan word;

    for (i = 0; i < text.length; ++i) {
        if (text.bytes[i] != '/' && text.bytes[i] != '-')
            continue;
        word = clip(span(text.bytes + i + 1u, text.length - i - 1u), 6u);
        if (word.length == 6u && delimiter(word.bytes[5]))
            word.length = 5u;
        if (match(word, "S2GEN"))
            return 1;
    }
    return 0;
}

static S2Bits combined(S2Bits a, S2Bits b)
{
    a.opts |= b.opts;
    a.opts2 |= b.opts2;
    return a;
}

static int same_bits(S2Bits a, S2Bits b)
{
    return a.opts == b.opts && a.opts2 == b.opts2;
}

static int valid_policy(const S2Policy *p)
{
    return p && p->relocation >= S2_MOVE_OFF && p->relocation <= S2_MOVE_ALL &&
           p->nokbc >= S_OMITTED && p->nokbc <= S_DESELECTED;
}

static int conflict(S2Bits b, const S2Policy *p, int windows)
{
    return ((b.opts2 & NORELOC) && p->relocation != S2_MOVE_OFF) ||
           ((b.opts2 & ALL4G) && p->relocation != S2_MOVE_ALL) ||
           (windows && p->smbus && (b.opts2 & NOSMB));
}

static S2Bits desired(S2Bits b, const S2Policy *p, int windows)
{
    b.opts &= ~(SU32)NOI2C;
    if (!p->i2c)
        b.opts |= NOI2C;
    if (p->relocation == S2_MOVE_OFF)
        b.opts2 |= NORELOC;
    if (p->relocation == S2_MOVE_ALL)
        b.opts2 |= ALL4G;
    if (!windows && p->nokbc != S_OMITTED) {
        b.opts &= ~(SU32)NOKBC;
        if (p->nokbc == S_SELECTED)
            b.opts |= NOKBC;
    }
    return b;
}

static int append(char *out, unsigned *used, unsigned capacity, SSpan add)
{
    if (add.length > capacity - *used)
        return 0;
    if (add.length)
        memcpy(out + *used, add.bytes, add.length);
    *used += add.length;
    return 1;
}

static unsigned loader_bits(SSpan);

/* Preserve every byte outside the managed chunks, including separators.
 * The caller reparses the result to catch changes to chunk boundaries. */
static int rewrite(SSpan text, S2Bits before, S2Bits after, char *out,
                   unsigned capacity, unsigned *used, int dos)
{
    Scan s;
    SSpan word;
    unsigned start, copied, i;
    /* The first four table entries are the editable switches. */

    s.text = text;
    s.at = copied = *used = 0;
    while (chunk(&s, &start, &word)) {
        if (((before.opts & ~after.opts & NOI2C) && match(word, "NOI2C")) ||
            ((before.opts & ~after.opts & NOKBC) && match(word, "NOKBC"))) {
            if (!append(out, used, capacity, span(text.bytes + copied, start - copied)))
                return 0;
            copied = s.at;
            if (dos) {
                /* The private loader also sees slash switches embedded in
                 * a core option's colon value. Keep that suffix intact. */
                const char *slash = memchr(word.bytes, '/', word.length);

                if (slash && loader_bits(span(slash, (unsigned)(text.bytes + s.at - slash))))
                    copied = (unsigned)(slash - text.bytes);
            }
        }
    }
    if (text.length != copied &&
        !append(out, used, capacity, span(text.bytes + copied, text.length - copied)))
        return 0;
    for (i = 0; i < 4u; ++i) {
        const char *name = switches[i].name;

        if (!((after.opts & ~before.opts & switches[i].opts) ||
              (after.opts2 & ~before.opts2 & switches[i].opts2)))
            continue;
        if (!append(out, used, capacity, span(" /", 2u)) ||
            !append(out, used, capacity, span(name, (unsigned)strlen(name))))
            return 0;
    }
    return 1;
}

/* Loader private switches scan the full DOS tail, starting at any '/' or
 * '-'. Only '/' and whitespace terminate the private switch name. */
static unsigned loader_bits(SSpan text)
{
    unsigned at, first, bits = 0;

    at = 0;
    while (at < text.length) {
        char c = text.bytes[at++];
        if (c != '/' && c != '-')
            continue;
        first = at;
        while (at < text.length && text.bytes[at] > ' ' && text.bytes[at] != '/')
            ++at;
        if (at - first == 1u && upper(text.bytes[first]) == 'Q')
            bits |= 1u;
        if (at - first == 1u && upper(text.bytes[first]) == 'V')
            bits |= 2u;
        if (at - first >= 5u &&
            upper(text.bytes[first]) == 'N' && upper(text.bytes[first + 1u]) == 'O' &&
            upper(text.bytes[first + 2u]) == 'V' && upper(text.bytes[first + 3u]) == 'X' &&
            upper(text.bytes[first + 4u]) == 'D')
            bits |= 4u;
    }
    return bits;
}

typedef struct {
    Scan scan;
    int list, loader_limit;
} Modules;

static void modules_init(Modules *m, SSpan text, int loader_limit)
{
    m->scan.text = text;
    m->scan.at = 0;
    m->list = 0;
    m->loader_limit = loader_limit;
    if (loader_limit && text.length >= 254u)
        m->scan.text.length = 255u; /* 254 input bytes, then '?' */
}

static char module_byte(const Modules *m, unsigned at)
{
    if (at >= m->scan.text.length)
        return 0;
    if (m->loader_limit && at == 254u)
        return '?';
    return upper(m->scan.text.bytes[at]);
}

/* Match mod_next, with malformed names refused instead of silently skipped. */
static int module_next(Modules *m, char *name)
{
    unsigned n;
    char c;

    for (;;) {
        c = module_byte(m, m->scan.at);
        if (!m->list) {
            if (!c)
                return 0;
            ++m->scan.at;
            if (c == '/' && module_byte(m, m->scan.at) == 'M' &&
                module_byte(m, m->scan.at + 1u) == ':') {
                m->scan.at += 2u;
                m->list = 1;
            }
            continue;
        }
        n = 0;
        while ((c = module_byte(m, m->scan.at)) > ' ' && c != '/' && c != ',') {
            if (n == 8u || !((c >= '0' && c <= '9') ||
                             (c >= 'A' && c <= 'Z') ||
                             strchr("!#`$%&'()-@^_{}~", c)))
                return -1;
            name[n++] = c;
            ++m->scan.at;
        }
        if (c == ',')
            ++m->scan.at;
        else
            m->list = 0;
        if (n) {
            memcpy(name + n, ".MOD", 5u);
            return 1;
        }
        /* Empty comma items are ignored by the loader. */
    }
}

static int same_modules(SSpan before, SSpan after, const S2Policy *p)
{
    Modules original, original_long, proposed, proposed_long;
    char a[13], b[13], c[13], d[13];
    int status;

    modules_init(&original, before, 1);
    modules_init(&original_long, before, 0);
    modules_init(&proposed, after, 1);
    modules_init(&proposed_long, after, 0);
    for (;;) {
        status = module_next(&original, a);
        if (status < 0 || module_next(&original_long, b) != status ||
            module_next(&proposed, c) != status ||
            module_next(&proposed_long, d) != status)
            return 0;
        if (!status)
            return 1;
        if (strcmp(a, b) || strcmp(a, c) || strcmp(a, d) || !p->module ||
            !p->module(p->module_context, span(d, (unsigned)strlen(d))))
            return 0;
    }
}

static int valid_tag(SSpan tag)
{
    unsigned i;
    char c;

    if (tag.length != S2_TAG_BYTES || !tag.bytes ||
        memcmp(tag.bytes, " /S2GEN:", 8u))
        return 0;
    for (i = 8; i < S2_TAG_BYTES; ++i) {
        c = tag.bytes[i];
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')))
            return 0;
    }
    return 1;
}

int s2_tail_tag(SSpan tail, SSpan *tag, SU32 *installation, SU32 *generation)
{
    unsigned i, tags;
    SU32 value = 0;
    char c;

    *tag = span(NULL, 0);
    *installation = *generation = 0;
    if (!text_valid(tail, S2_RAW_MAX))
        return 0;
    read_bits(tail, &tags);
    if (!tags)
        return !reserved_tag(tail);
    if (tags != 1u || tail.length < S2_TAG_BYTES || tail.length > S2_DEVICE_MAX)
        return 0;
    *tag = span(tail.bytes + tail.length - S2_TAG_BYTES, S2_TAG_BYTES);
    tail.length -= S2_TAG_BYTES;
    if (!valid_tag(*tag) || reserved_tag(tail))
        return 0;
    for (i = 8u; i < S2_TAG_BYTES; ++i) {
        c = tag->bytes[i];
        value = (value << 4) | (unsigned)(c <= '9' ? c - '0' : c - 'A' + 10);
        if (i == 15u) {
            *installation = value;
            value = 0;
        }
    }
    *generation = value;
    return *installation && *generation;
}

static void hex_word(char *out, SU32 word)
{
    unsigned i;

    for (i = 0; i < 8u; ++i)
        out[i] = "0123456789ABCDEF"[(unsigned)(word >> (28u - 4u * i)) & 15u];
}

static int trial_tag(const S2Policy *p, char *tag)
{
    unsigned i;
    int previous_seen = !p->previous_tag.length;

    if (!p->installation || !p->generation || !p->tokens_complete ||
        (p->token_count && !p->tokens))
        return SP_PREREQUISITE;
    memcpy(tag, " /S2GEN:", 8u);
    hex_word(tag + 8, p->installation);
    hex_word(tag + 16, p->generation);
    for (i = 0; i < p->token_count; ++i) {
        if (!valid_tag(p->tokens[i]))
            return SP_PREREQUISITE;
        if (!memcmp(p->tokens[i].bytes, tag, S2_TAG_BYTES))
            return SP_OWNER;
        if (s2_equal(p->tokens[i], p->previous_tag))
            previous_seen = 1;
    }
    return previous_seen ? SP_OK : SP_OWNER;
}

int s2_device_options(SSpan inherited, SSpan tail, const S2Policy *p, S2Edit *e)
{
    SSpan raw, next, prior, tag;
    S2Bits bits, expected;
    char trial[S2_TAG_BYTES];
    unsigned n = 0, tags, kept;
    int rc;

    if (!e || !valid_policy(p))
        return SP_SCHEMA;
    e->after = span(NULL, 0);
    if (!text_valid(inherited, S2_RAW_MAX) || !text_valid(tail, S2_RAW_MAX))
        return SP_PREREQUISITE;
    prior = inherited;
    tag = p->previous_tag;
    if (tag.length) {
        if (!valid_tag(tag) || prior.length < S2_TAG_BYTES ||
            prior.length > S2_DEVICE_MAX)
            return SP_OWNER;
        prior.length -= S2_TAG_BYTES;
        if (memcmp(prior.bytes + prior.length, tag.bytes, S2_TAG_BYTES))
            return SP_OWNER;
    }
    if (p->installation || p->generation) {
        rc = trial_tag(p, trial);
        if (rc != SP_OK)
            return rc;
        tag = span(trial, S2_TAG_BYTES);
    }
    if (!append(e->input, &n, S2_RAW_MAX, prior) ||
        (n && tail.length && !append(e->input, &n, S2_RAW_MAX, span(" ", 1u))) ||
        !append(e->input, &n, S2_RAW_MAX, tail))
        return SP_PREREQUISITE;
    raw = span(e->input, n);
    bits = read_bits(raw, &tags);
    if (tags || reserved_tag(raw))
        return SP_OWNER;
    if (!same_bits(bits, read_bits(clip(raw, S2_DEVICE_MAX), &tags)) ||
        conflict(bits, p, 0))
        return SP_PREREQUISITE;
    expected = desired(bits, p, 0);
    if (!rewrite(raw, bits, expected, e->bytes, S2_RAW_MAX, &n, 1))
        return SP_PREREQUISITE;
    /* The loader ends the driver path at a byte at or below space or at
     * '/', so the published tail must start with one. A fresh /O tail or
     * a removed first switch can leave another byte there. */
    if (n && (unsigned char)e->bytes[0] > ' ' && e->bytes[0] != '/') {
        if (n == S2_RAW_MAX)
            return SP_PREREQUISITE;
        memmove(e->bytes + 1, e->bytes, n++);
        e->bytes[0] = ' ';
    }
    next = span(e->bytes, n);
    if (!same_bits(expected, read_bits(next, &tags)) || tags || reserved_tag(next))
        return SP_PREREQUISITE;
    if (!append(e->bytes, &n, S2_RAW_MAX, tag) ||
        (tag.length && n > S2_DEVICE_MAX))
        return SP_PREREQUISITE;
    e->bytes[n] = 0;
    next.length = n;
    bits = read_bits(clip(next, S2_DEVICE_MAX), &kept);
    if (!same_bits(bits, expected) || kept != (tag.length != 0) ||
        loader_bits(raw) != loader_bits(next) || !same_modules(raw, next, p))
        return SP_PREREQUISITE;
    if (!p->device_writable && !s2_equal(inherited, next))
        return SP_OWNER;
    e->before = inherited;
    e->after = next;
    e->bits = bits;
    return SP_OK;
}

int s2_device_valid(void *opaque, SSpan tail)
{
    const S2DeviceCheck *check = opaque;
    return check && s2_device_options(check->inherited, tail, check->policy,
                                      check->edit) == SP_OK;
}

typedef struct {
    const S2OptionSource *source;
    SSpan raw, text;
    S2Bits bits;
    int present, usable, blocked, changed;
} OptionValue;

static int profile_space(char c)
{
    return c == ' ' || c == '\t';
}

/* Admit only values whose text is independent of profile trimming and
 * quote handling. Empty is a valid INI value. */
int s2_ini_options_valid(SSpan text)
{
    return text_valid(text, S2_INI_MAX) &&
           (!text.length || (!profile_space(*text.bytes) &&
            !profile_space(text.bytes[text.length - 1u]) &&
            !memchr(text.bytes, '"', text.length) &&
            !memchr(text.bytes, '\'', text.length)));
}

static int option_value(const S2OptionSource *source, int registry, OptionValue *v)
{
    const SState *state;
    unsigned n, tags;

    memset(v, 0, sizeof(*v));
    v->source = source;
    if (!source->known)
        return SP_PREREQUISITE;
    if (!source->effect)
        return source->writable ? SP_SCHEMA : SP_OK;
    state = &source->effect->forward.before;
    if (state->presence == SP_ABSENT)
        return SP_OK;
    if (state->presence != SP_PRESENT)
        return SP_SCHEMA;
    v->present = 1;
    v->raw = state->data.value.data;
    if (v->raw.length && !v->raw.bytes)
        return SP_SCHEMA;
    if (registry && (state->data.value.type != SP_STRING || v->raw.length > S2_REG_MAX)) {
        v->blocked = 1;
        return SP_OK;
    }
    if (!registry && state->data.value.type != SP_BINARY)
        return SP_SCHEMA;
    n = 0;
    while (n < v->raw.length && v->raw.bytes[n])
        ++n;
    v->text = span(v->raw.bytes, n);
    if (registry ? !text_valid(v->text, S2_REG_MAX) : !s2_ini_options_valid(v->raw))
        return SP_PREREQUISITE;
    v->bits = read_bits(v->text, &tags);
    v->usable = !registry || n != 0;
    return tags || reserved_tag(v->text) ? SP_OWNER : SP_OK;
}

static int edit_value(OptionValue *v, const S2Policy *p, int registry,
                      int allow_create, char *bytes)
{
    S2Bits expected;
    SSpan result;
    unsigned used, tags, start, capacity = registry ? S2_REG_MAX : S2_INI_MAX;

    if (v->usable && conflict(v->bits, p, 1))
        return SP_OWNER;
    if (!v->source->writable || v->blocked || (!v->usable && !allow_create))
        return SP_OK;
    expected = desired(v->bits, p, 1);
    if (same_bits(expected, v->bits))
        return SP_OK;
    if (!rewrite(v->text, v->bits, expected, bytes, capacity, &used, 0))
        return SP_PREREQUISITE;
    if (!registry) {
        /* Removing or appending a switch can expose separator whitespace. */
        start = 0;
        while (start < used && profile_space(bytes[start]))
            ++start;
        while (used > start && profile_space(bytes[used - 1u]))
            --used;
        used -= start;
        memmove(bytes, bytes + start, used);
    } else if (!used)
        bytes[used++] = ' ';  /* Keep successful registry precedence. */
    result = span(bytes, used);
    if (!same_bits(expected, read_bits(result, &tags)) || tags || reserved_tag(result))
        return SP_PREREQUISITE;
    if (registry && v->present && v->raw.length > v->text.length) {
        if (!append(bytes, &used, capacity,
                    span(v->raw.bytes + v->text.length, v->raw.length - v->text.length)))
            return SP_PREREQUISITE;
    } else if (registry && !v->raw.length) {
        if (!append(bytes, &used, capacity, span("", 1u)))
            return SP_PREREQUISITE;
    }
    bytes[used] = 0;
    v->raw = span(bytes, used);
    v->usable = v->changed = 1;
    v->bits = expected;
    return SP_OK;
}

static int meets_policy(S2Bits b, const S2Policy *p)
{
    return !conflict(b, p, 1) &&
           (!(b.opts & NOI2C) == !!p->i2c) &&
           (!(b.opts2 & NORELOC) == (p->relocation != S2_MOVE_OFF)) &&
           (!!(b.opts2 & ALL4G) == (p->relocation == S2_MOVE_ALL));
}

static int load_paths(unsigned paths, S2Bits base, const OptionValue *reg,
                      const OptionValue *ini, S2Bits cached, const S2Policy *p)
{
    if ((paths & S2_LOAD_PNP) &&
        !meets_policy(combined(base, reg->usable ? reg->bits : ini->bits), p))
        return 0;
    if ((paths & S2_LOAD_DEFERRED) &&
        !meets_policy(combined(combined(base, ini->bits), reg->bits), p))
        return 0;
    if ((paths & S2_LOAD_CACHED) &&
        !meets_policy(combined(combined(base, cached), reg->bits), p))
        return 0;
    if ((paths & S2_LOAD_INI) && !meets_policy(combined(base, ini->bits), p))
        return 0;
    if ((paths & S2_LOAD_LATE) && !meets_policy(combined(base, reg->bits), p))
        return 0;
    return 1;
}

static int option_effect(const OptionValue *v, int registry, SOperation operation,
                         SEffect *e)
{
    const SEffect *original = v->source->effect;
    const SObject *o = &original->forward.object;
    const char *rule = registry ? "value" : "ini-option";

    if (o->kind != (registry ? SP_9X_VALUE : SP_FLAT_INI) ||
        o->scope != SP_INSTANCE ||
        !s2_equal(o->object, registry ? span("PLATDRV", 7u) : span("SYSTEM.INI", 10u)) ||
        !s2_equal(o->field, registry ? span("Options", 7u) : span("PLATDRV\\Options", 15u)) ||
        !original->owner_after.length ||
        (v->present && (!original->owner_before.length ||
                        !s2_equal(original->owner_before, original->owner_after))) ||
        !original->first_original.length || !original->pre_run.length ||
        original->child_count || original->inverse_child_count)
        return SP_OWNER;
    *e = *original;
    e->operation = operation;
    e->rule = span(rule, (unsigned)strlen(rule));
    e->forward.after.presence = SP_PRESENT;
    e->forward.after.data.value.type = registry ? SP_STRING : SP_BINARY;
    e->forward.after.data.value.dword = 0;
    e->forward.after.data.value.data = v->raw;
    e->inverse.object = *o;
    e->inverse.before = e->forward.after;
    e->inverse.after = e->forward.before;
    return SP_OK;
}

int s2_9x_options(const S2Inventory *inv, const S2Policy *p, SPlan *plan)
{
    const S2OptionSources *s;
    S2OptionEdits *edits;
    OptionValue reg, ini;
    S2Bits zero, cached;
    unsigned paths, tags, count = 0;
    int rc, reg_active, ini_active;

    if (!inv || !plan || !valid_policy(p) || !p->options || plan->effect_count ||
        plan->operation == S_UNINSTALL || inv->target.family < S2_9X ||
        inv->target.family > S2_MIXED)
        return SP_SCHEMA;
    s = inv->options;
    edits = p->options;
    if (!s)
        return SP_PREREQUISITE;
    paths = s->standalone | s->resident;
    if (!paths || (paths & ~(S2_LOAD_PNP | S2_LOAD_DEFERRED | S2_LOAD_INI |
                             S2_LOAD_LATE | S2_LOAD_CACHED)))
        return SP_PREREQUISITE;
    if (s->coexist_known != S2_COEXIST_ALL ||
        ((s->coexist_present | s->coexist_ini | s->coexist_hive) &&
         (p->i2c || p->smbus)))
        return SP_OWNER;
    zero.opts = zero.opts2 = 0;
    cached = zero;
    if (paths & S2_LOAD_CACHED) {
        if (!text_valid(s->cached_ini, S2_INI_MAX))
            return SP_PREREQUISITE;
        cached = read_bits(s->cached_ini, &tags);
        if (tags || reserved_tag(s->cached_ini))
            return SP_OWNER;
    }
    reg_active = (paths & (S2_LOAD_PNP | S2_LOAD_DEFERRED | S2_LOAD_LATE |
                           S2_LOAD_CACHED)) != 0;
    memset(&reg, 0, sizeof(reg));
    memset(&ini, 0, sizeof(ini));
    if (reg_active) {
        rc = option_value(&s->registry, 1, &reg);
        if (rc != SP_OK)
            return rc;
    }
    ini_active = (paths & (S2_LOAD_DEFERRED | S2_LOAD_INI)) ||
                 ((paths & S2_LOAD_PNP) && !reg.usable);
    if (ini_active) {
        rc = option_value(&s->ini, 0, &ini);
        if (rc != SP_OK)
            return rc;
        rc = edit_value(&ini, p, 0, 1, edits->ini);
        if (rc != SP_OK)
            return rc;
    }
    if (reg_active) {
        rc = edit_value(&reg, p, 1, (paths & (S2_LOAD_LATE | S2_LOAD_CACHED)) ||
                        ((paths & (S2_LOAD_PNP | S2_LOAD_DEFERRED)) &&
                         !meets_policy(ini.bits, p)),
                        edits->registry);
        if (rc != SP_OK)
            return rc;
    }
    if (s->resident && (conflict(s->resident_bits, p, 1) ||
                        (p->i2c && (s->resident_bits.opts & NOI2C))))
        return SP_PREREQUISITE;
    if (!load_paths(s->standalone, zero, &reg, &ini, cached, p) ||
        !load_paths(s->resident, s->resident_bits, &reg, &ini, cached, p))
        return SP_OWNER;

    if (reg.changed) {
        rc = option_effect(&reg, 1, plan->operation, edits->effects + count);
        if (rc != SP_OK)
            return rc;
        ++count;
    }
    if (ini.changed) {
        rc = option_effect(&ini, 0, plan->operation, edits->effects + count);
        if (rc != SP_OK)
            return rc;
        ++count;
    }
    plan->effects = count ? edits->effects : NULL;
    plan->effect_count = count;
    return SP_OK;
}
