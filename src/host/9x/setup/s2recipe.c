#include <string.h>
#include "s2.h"
#define WINAPI_CAPABILITIES_ONLY
#include "winapi.h"
#undef WINAPI_CAPABILITIES_ONLY
#include "pairing.h"

typedef struct {
    unsigned char *bytes;
    unsigned at, size;
    char *strings;
    unsigned used, space;
    SChange *children, *inverse_children;
    unsigned child_used, child_capacity;
    SSpan *dependencies;
    unsigned dependency_used, dependency_capacity;
    int reading, ok;
} Codec;

static unsigned char *take(Codec *c, unsigned n)
{
    unsigned char *p;

    if (!c->ok || n > c->size - c->at) {
        c->ok = 0;
        return 0;
    }
    p = c->bytes + c->at;
    c->at += n;
    return p;
}

static SJWord word(Codec *c, SJWord value, unsigned size)
{
    unsigned char *p = take(c, size);
    unsigned i;

    if (!p)
        return 0;
    if (c->reading) {
        value = 0;
        for (i = 0; i < size; ++i)
            value |= (SJWord)p[i] << (8u * i);
    } else {
        if (size == 2u && value > 65535UL)
            c->ok = 0;
        for (i = 0; i < size; ++i)
            p[i] = (unsigned char)(value >> (8u * i));
    }
    return value;
}

static SSpan span(Codec *c, SSpan s)
{
    unsigned n = (unsigned)word(c, s.length, 2u);
    unsigned char *p = take(c, n);

    if (c->reading) {
        s.bytes = (const char *)p;
        s.length = p ? n : 0;
    } else if (n && p) {
        if (!s.bytes)
            c->ok = 0;
        else
            memcpy(p, s.bytes, n);
    }
    return s;
}

static const char *command_field(Codec *c, const char *s)
{
    SSpan v;
    char *dst;
    unsigned i;

    v.bytes = s;
    v.length = s ? (unsigned)strlen(s) : 0;
    v = span(c, v);
    if (!v.length || !c->ok)
        return 0;
    for (i = 0; i < v.length; ++i)
        if ((unsigned char)v.bytes[i] < 32u || (unsigned char)v.bytes[i] > 126u)
            c->ok = 0;
    if (!c->reading)
        return s;
    if (v.length >= c->space - c->used) {
        c->ok = 0;
        return 0;
    }
    dst = c->strings + c->used;
    memcpy(dst, v.bytes, v.length);
    dst[v.length] = 0;
    c->used += v.length + 1u;
    return dst;
}

static void state_fields(Codec *c, SState *s)
{
    s->presence = (SPresence)word(c, s->presence, 2u);
    if (s->presence != SP_ABSENT) {
        s->data.value.type = (SValueType)word(c, s->data.value.type, 2u);
        s->data.value.dword = (SU32)word(c, s->data.value.dword, 4u);
        s->data.value.data = span(c, s->data.value.data);
    }
}

static void change_fields(Codec *c, SChange *s)
{
    s->object.kind = (SKind)word(c, s->object.kind, 2u);
    s->object.scope = (SScope)word(c, s->object.scope, 2u);
    s->object.object = span(c, s->object.object);
    s->object.field = span(c, s->object.field);
    state_fields(c, &s->before);
    state_fields(c, &s->after);
}

static void effect_fields(Codec *c, SEffect *e)
{
    SSpan dep;
    SChange child;
    unsigned i;

    e->rule = span(c, e->rule);
    e->operation = (SOperation)word(c, e->operation, 2u);
    change_fields(c, &e->forward);
    change_fields(c, &e->inverse);
    e->owner_before = span(c, e->owner_before);
    e->owner_after = span(c, e->owner_after);
    e->first_original = span(c, e->first_original);
    e->pre_run = span(c, e->pre_run);
    e->reference_scope = span(c, e->reference_scope);
    e->queue = span(c, e->queue);
    e->intended_boot = span(c, e->intended_boot);
    e->intended_set = span(c, e->intended_set);
    e->effective_readback = span(c, e->effective_readback);
    e->dependency_count = (unsigned)word(c, e->dependency_count, 2u);
    if (e->dependency_count > S2_DEPENDENCIES) {
        c->ok = 0;
        return;
    }
    if (c->reading && e->dependency_count) {
        if (!c->dependencies ||
            e->dependency_count > c->dependency_capacity - c->dependency_used) {
            c->ok = 0;
            return;
        }
        e->dependencies = c->dependencies + c->dependency_used;
    }
    for (i = 0; i < e->dependency_count; ++i) {
        if (c->reading) {
            dep.bytes = 0;
            dep.length = 0;
            c->dependencies[c->dependency_used++] = span(c, dep);
        } else
            span(c, e->dependencies[i]);
    }
    if (e->forward.object.kind == SP_9X_HOLD) {
        /* Startup renames have no children. A tag of one carries a mask. */
        i = (unsigned)word(c, e->required_clear != 0, 2u);
        if (i == 1u) {
            e->required_clear = (SU32)word(c, e->required_clear, 4u);
            if (!e->required_clear)
                c->ok = 0;
        } else if (i)
            c->ok = 0;
        return;
    }
    e->child_count = (unsigned)word(c, e->child_count, 2u);
    e->inverse_child_count = e->child_count;
    if (e->child_count > S2_CHILDREN) {
        c->ok = 0;
        return;
    }
    if (c->reading && e->child_count) {
        if (!c->children || !c->inverse_children ||
            e->child_count > c->child_capacity - c->child_used) {
            c->ok = 0;
            return;
        }
        e->children = c->children + c->child_used;
        e->inverse_children = c->inverse_children + c->child_used;
        for (i = 0; i < e->child_count; ++i) {
            memset(c->children + c->child_used, 0, sizeof(child));
            memset(c->inverse_children + c->child_used, 0, sizeof(child));
            change_fields(c, c->children + c->child_used);
            change_fields(c, c->inverse_children + c->child_used);
            ++c->child_used;
        }
    } else if (!c->reading) {
        for (i = 0; i < e->child_count; ++i) {
            child = e->children[i];
            change_fields(c, &child);
            child = e->inverse_children[i];
            change_fields(c, &child);
        }
    }
}

static void boot_lines(Codec *c, SBootLines *lines)
{
    unsigned i;

    lines->count = (unsigned)word(c, lines->count, 2u);
    if (lines->count > SP_BOOT_LINES) {
        c->ok = 0;
        return;
    }
    for (i = 0; i < lines->count; ++i) {
        SBootLine *line = lines->line + i;

        line->choice = span(c, line->choice);
        line->block = span(c, line->block);
        line->path = span(c, line->path);
        line->image = span(c, line->image);
        line->tail = span(c, line->tail);
    }
}

static void plan_fields(Codec *c, SPlan *p)
{
    p->version = (unsigned)word(c, p->version, 2u);
    p->operation = (SOperation)word(c, p->operation, 2u);
    p->target.installation = span(c, p->target.installation);
    p->target.volume = span(c, p->target.volume);
    p->target.registry_view = span(c, p->target.registry_view);
    p->target.control_set = span(c, p->target.control_set);
    p->manifest = span(c, p->manifest);
    p->source = span(c, p->source);
    p->inventory = span(c, p->inventory);
    p->rights = span(c, p->rights);
    p->space = span(c, p->space);
    p->filesystem = span(c, p->filesystem);
    p->boot = span(c, p->boot);
    p->unattended = (int)word(c, (unsigned)p->unattended, 2u);
    p->effect_count = (unsigned)word(c, p->effect_count, 2u);
    p->cleanup_count = (unsigned)word(c, p->cleanup_count, 2u);
    p->flat_boot.startup = span(c, p->flat_boot.startup);
    if (p->flat_boot.startup.length) {
        p->flat_boot.installation = word(c, p->flat_boot.installation, 4u);
        p->flat_boot.generation = word(c, p->flat_boot.generation, 4u);
        boot_lines(c, &p->flat_boot.before);
        boot_lines(c, &p->flat_boot.after);
    }
}

static void recipe_fields(Codec *c, SRecipe *r)
{
    r->generation = word(c, r->generation, 4u);
    r->parent_generation = word(c, r->parent_generation, 4u);
    r->parent_length = word(c, r->parent_length, 4u);
    r->parent_crc = word(c, r->parent_crc, 4u);
    r->pre_run_generation = word(c, r->pre_run_generation, 4u);
    r->operation = (unsigned)word(c, r->operation, 2u);
    r->count = (unsigned)word(c, r->count, 2u);
    r->cleanup_count = (unsigned)word(c, r->cleanup_count, 2u);
    r->retained = (unsigned)word(c, r->retained, 2u);
    r->follow_on = (unsigned)word(c, r->follow_on, 2u);
    r->publication = (unsigned)word(c, r->publication, 2u);
    r->recover_command = command_field(c, r->recover_command);
    r->menu_command = command_field(c, r->menu_command);
    r->guard_command = command_field(c, r->guard_command);
}

static void read_handoffs(Codec *c, S2RecipeStore *store, SRecipe *r)
{
    unsigned i;

    if (word(c, 0, 2u) != SJ_RECIPE_VERSION)
        c->ok = 0;
    r->handoffs = word(c, 0, 2u);
    if (r->handoffs > S2_LIMIT + 1u) {
        c->ok = 0;
        return;
    }
    for (i = 0; i < r->handoffs; ++i) {
        store->cursors[i] = (unsigned)word(c, 0, 2u);
        if (i == S2_LIMIT) {
            if (word(c, 0, 2u))
                c->ok = 0;
        } else
            store->commands[i] = command_field(c, 0);
    }
    r->trial_command = command_field(c, 0);
    r->handoff_cursors = store->cursors;
    r->apply_commands = store->commands;
}

static int canonical_command(const char *raw, SContinuation action,
                             const S2Target *t, S2Input *scratch,
                             int maintenance)
{
    SCommand command;
    SInput input;
    SSpan all, image;
    unsigned i;

    if (!raw)
        return 0;
    all.bytes = raw;
    all.length = (unsigned)strlen(raw);
    if (s2_parse_raw(all, 1, scratch, &input, &image) != S_PARSE_OK)
        return 0;
    for (i = 0; i < S_ENTRY_NT; ++i) {
        if (!s2_equal(i == S_ENTRY_9X_WIN && !t->worker[i].length ?
                      t->future_win_worker : t->worker[i], image) ||
            setup_parse(&input, (SEntry)i, &command) != S_PARSE_OK ||
            command.continuation != action || command.flags ||
            command.explicit_operation || command.log.length ||
            command.device_tail.length || command.i2c || command.smbus ||
            command.pcireloc || command.dos)
            continue;
        if (i == S_ENTRY_9X_WIN || i == S_ENTRY_9X_BOX) {
            if (!maintenance && t->family >= S2_9X && !command.boot_drive &&
                (i == S_ENTRY_9X_WIN || s2_equal(t->tree, command.windows)))
                return 1;
        } else if (command.boot_drive == t->drive &&
                   s2_equal(t->tree, command.windows) && command.mode == t->mode)
            return 1;
    }
    return 0;
}

static int envelope(const SPlan *p, const SRecipe *r, S2RecipeStore *s)
{
    unsigned i, apply = 0;

    if (s2_schema_shape(p, s->target) != SP_OK ||
        !s2_image_sequence(p, r->generation) ||
        !s2_boot_recipe(p, r, s->target) ||
        r->operation != (unsigned)p->operation + 1u ||
        r->count != p->effect_count || r->cleanup_count != p->cleanup_count ||
        r->handoffs > r->count + 1u || (r->handoffs && !r->handoff_cursors) ||
        (s->target->family == S2_MIXED &&
         (!r->handoffs || r->handoff_cursors[0] != 0u)) ||
        (r->retained & ~SJ_RETAINED) || (r->publication & ~SJ_RETAINED) ||
        (r->follow_on && r->follow_on != SJ_MENU && r->follow_on != SJ_GUARD) ||
        (r->follow_on && (!r->parent_generation || !r->pre_run_generation)) ||
        r->parent_generation >= r->generation ||
        r->pre_run_generation >= r->generation ||
        (r->parent_generation ? !r->parent_length :
         (r->parent_length || r->parent_crc)) ||
        ((r->publication & SJ_MENU) && !r->menu_command) ||
        ((r->publication & SJ_GUARD) && !r->guard_command) ||
        !canonical_command(r->recover_command, S_RECOVER, s->target, &s->command_input,
                           s->target->family == S2_MIXED) ||
        (r->trial_command &&
         !canonical_command(r->trial_command, S_VERIFY, s->target, &s->command_input, 0)) ||
        (r->menu_command &&
         !canonical_command(r->menu_command, S_RESUME, s->target, &s->command_input, 0)) ||
        (r->guard_command &&
         !canonical_command(r->guard_command, S_RESUME, s->target, &s->command_input, 0)))
        return 0;
    for (i = 0; i < r->handoffs; ++i) {
        if ((i && r->handoff_cursors[i - 1] >= r->handoff_cursors[i]) ||
            r->handoff_cursors[i] > r->count)
            return 0;
        if (r->handoff_cursors[i] == r->count) {
            if (!r->trial_command)
                return 0;
        } else {
            if (apply >= r->apply_command_count || !r->apply_commands ||
                !canonical_command(r->apply_commands[apply], S_RESUME,
                                   s->target, &s->command_input,
                                   s->target->family == S2_MIXED &&
                                   r->handoff_cursors[i] == 0u))
                return 0;
            ++apply;
        }
    }
    return apply == r->apply_command_count;
}

#define S2_RECIPE_FORMAT 0x5035u
#define S2_RECIPE_BOUND_FACTS 0x5036u
#define S2_REQUIRE_LIVE 1u
#define S2_REQUIRE_RESIDENT 2u

static int bound_facts(const SPlan *p)
{
    return p->pair_image.length || p->pair_inf.length || p->live_requirements;
}

static void facts_extension(Codec *c, SPlan *p)
{
    p->pair_image = span(c, p->pair_image);
    p->pair_inf = span(c, p->pair_inf);
    p->live_requirements = (unsigned)word(c, p->live_requirements, 2u);
    if (p->live_requirements & S2_REQUIRE_RESIDENT) {
        p->resident_options = (SU32)word(c, p->resident_options, 4u);
        p->resident_options2 = (SU32)word(c, p->resident_options2, 4u);
    }
    if (!!p->pair_image.length != !!p->pair_inf.length ||
        (p->live_requirements & ~(S2_REQUIRE_LIVE | S2_REQUIRE_RESIDENT)) ||
        !bound_facts(p))
        c->ok = 0;
}

static void route_extension(Codec *c, SFlatBoot *boot)
{
    unsigned start = c->at, version, count, i, route, role, ordinal;
    unsigned previous = 0, next = 0, coverage = 0;
    SSpan path;

    if (!c->reading) {
        unsigned char *out = take(c, boot->route_identity.length);
        Codec check;

        if (!out || !boot->route_identity.bytes) {
            c->ok = 0;
            return;
        }
        memcpy(out, boot->route_identity.bytes, boot->route_identity.length);
        memset(&check, 0, sizeof(check));
        check.bytes = out;
        check.size = boot->route_identity.length;
        check.reading = check.ok = 1;
        route_extension(&check, boot);
        c->ok = check.ok && check.at == check.size;
        return;
    }
    version = (unsigned)word(c, 0, 2u);
    count = (unsigned)word(c, 0, 2u);
    if (version != 1u || !count || count > 255u)
        c->ok = 0;
    for (i = 0; i < count && c->ok; ++i) {
        route = (unsigned)word(c, 0, 1u);
        role = (unsigned)word(c, 0, 1u);
        ordinal = (unsigned)word(c, 0, 2u);
        path.length = 0;
        path.bytes = 0;
        path = span(c, path);
        word(c, 0, 4u);
        if (word(c, 0, 4u) & ~0x27UL)
            c->ok = 0;
        take(c, 32u);
        if (route < 1u || route > 6u || role < 1u || role > 3u ||
            route < previous || !s2_absolute83(path)) {
            c->ok = 0;
            break;
        }
        if (route != previous) {
            if (previous && (coverage & 6u) != 6u)
                c->ok = 0;
            next = coverage = 0;
            previous = route;
        }
        if (ordinal != next++)
            c->ok = 0;
        coverage |= 1u << role;
    }
    if ((coverage & 6u) != 6u)
        c->ok = 0;
    boot->route_identity.bytes = (const char *)(c->bytes + start);
    boot->route_identity.length = c->at - start;
}

static void boot_extension(Codec *c, SFlatBoot *boot)
{
    unsigned flags = boot->published | (boot->freedos << 1) |
                     (boot->route_identity.length ? 4u : 0u), i;

    flags = (unsigned)word(c, flags, 2u);
    if (flags & ~7u) {
        c->ok = 0;
        return;
    }
    boot->published = flags & 1u;
    boot->freedos = (flags >> 1) & 1u;
    if (!boot->published) {
        if (flags & 4u)
            route_extension(c, boot);
        return;
    }
    boot->default_startup_known = (unsigned)word(c, boot->default_startup_known, 2u);
    if (boot->default_startup_known > 1u) {
        c->ok = 0;
        return;
    }
    if (boot->default_startup_known)
        state_fields(c, &boot->default_startup);
    boot->program_count = (unsigned)word(c, boot->program_count, 2u);
    if (boot->program_count > SP_BOOT_PROGRAMS) {
        c->ok = 0;
        return;
    }
    for (i = 0; i < boot->program_count; ++i) {
        SBootProgram *program = boot->programs + i;

        program->invocation = span(c, program->invocation);
        program->executable = span(c, program->executable);
        program->hash = span(c, program->hash);
        program->size = (SU32)word(c, program->size, 4u);
        program->attributes = (SU32)word(c, program->attributes, 4u);
    }
    boot->old_choice = span(c, boot->old_choice);
    boot->trial_choice = span(c, boot->trial_choice);
    boot->batch_name = span(c, boot->batch_name);
    boot->original_name = span(c, boot->original_name);
    state_fields(c, &boot->config_before);
    state_fields(c, &boot->config_after);
    state_fields(c, &boot->original_startup);
    state_fields(c, &boot->guarded_startup);
    boot->includes_before = span(c, boot->includes_before);
    boot->includes_after = span(c, boot->includes_after);
    boot->attempt = word(c, boot->attempt, 4u);
    boot->after_boot = word(c, boot->after_boot, 4u);
    boot->absent_route = (unsigned)word(c, boot->absent_route, 2u);
    boot->resident_count = (unsigned)word(c, boot->resident_count, 2u);
    if (boot->resident_count > 2u * SP_BOOT_LINES) {
        c->ok = 0;
        return;
    }
    for (i = 0; i < boot->resident_count; ++i) {
        SBootResident *r = boot->resident + i;

        r->image = span(c, r->image);
        r->manifest = span(c, r->manifest);
        r->core = span(c, r->core);
        r->modules = span(c, r->modules);
        r->invariant = span(c, r->invariant);
        r->version = (unsigned)word(c, r->version, 2u);
        r->size = (unsigned)word(c, r->size, 2u);
        r->optline = (unsigned)word(c, r->optline, 2u);
        r->invariant_offset = (unsigned)word(c, r->invariant_offset, 2u);
        r->route = (unsigned)word(c, r->route, 2u);
        r->flags = word(c, r->flags, 4u);
        r->caps = word(c, r->caps, 4u);
    }
    if (flags & 4u)
        route_extension(c, boot);
}

int s2_seal(const SPlan *plan, S2RecipeStore *store, SRecipe *r)
{
    Codec c;
    SPlan p;
    SRecipe copy;
    SEffect e;
    unsigned n, i;
    unsigned char *identity;
    unsigned identity_length;

    if (!plan || !store || !store->target || !store->bytes || !r ||
        store->capacity > S2_RECIPE_MAX || !envelope(plan, r, store))
        return SIO_FOREIGN;
    n = sj_encode_handoffs(r, store->bytes, store->capacity);
    if (!n)
        return SIO_SHORT;
    memset(&c, 0, sizeof(c));
    c.ok = 1;
    c.bytes = store->bytes;
    c.size = store->capacity;
    c.at = n;
    word(&c, bound_facts(plan) ? S2_RECIPE_BOUND_FACTS : S2_RECIPE_FORMAT, 2u);
    if (c.size - c.at < 2u)
        return SIO_SHORT;
    identity = c.bytes + c.at + 2u;
    identity_length = s2_target_key(store->target, identity, c.size - c.at - 2u);
    if (!identity_length || identity_length > SJ_TARGET_MAX)
        return SIO_SHORT;
    word(&c, identity_length, 2u);
    take(&c, identity_length);
    copy = *r;
    p = *plan;
    recipe_fields(&c, &copy);
    plan_fields(&c, &p);
    for (i = 0; i < p.effect_count; ++i) {
        e = p.effects[i];
        effect_fields(&c, &e);
    }
    for (i = 0; i < p.cleanup_count; ++i) {
        e = p.cleanup[i];
        effect_fields(&c, &e);
    }
    boot_extension(&c, &p.flat_boot);
    if (bound_facts(&p))
        facts_extension(&c, &p);
    if (!c.ok)
        return SIO_SHORT;
    r->length = c.at;
    r->crc = sj_crc32(0, store->bytes, c.at);
    return SIO_OK;
}

int s2_bind(const SCheckpoint *cp, S2RecipeStore *store, SPlan *p, SRecipe *r)
{
    Codec c;
    SJWord size;
    unsigned i, n, format;
    unsigned char *key;
    int status;

    if (!cp || !store || !store->journal || !store->target || !store->bytes ||
        !store->effects || !store->strings || !p || !r ||
        !cp->target_length || cp->target_length > SJ_TARGET_MAX ||
        !cp->recipe_length || cp->recipe_length > S2_RECIPE_MAX ||
        cp->recipe_length > store->capacity)
        return SIO_FOREIGN;
    n = s2_target_key(store->target, store->bytes, store->capacity);
    if (n != cp->target_length || memcmp(store->bytes, cp->target, n))
        return SIO_FOREIGN;
    status = store->journal->size(store->journal->ctx, SJ_RECIPE, cp->generation, &size);
    if (status != SIO_OK)
        return status;
    if (size != cp->recipe_length)
        return SIO_SHORT;
    status = store->journal->read(store->journal->ctx, SJ_RECIPE, cp->generation,
                                  0, store->bytes, (unsigned)size);
    if (status != SIO_OK)
        return status;
    if (sj_crc32(0, store->bytes, (unsigned)size) != cp->recipe_crc)
        return SIO_FOREIGN;

    memset(&c, 0, sizeof(c));
    memset(p, 0, sizeof(*p));
    memset(r, 0, sizeof(*r));
    c.bytes = store->bytes;
    c.size = (unsigned)size;
    c.strings = store->strings;
    c.space = store->string_capacity;
    c.children = store->children;
    c.inverse_children = store->inverse_children;
    c.child_capacity = store->child_capacity;
    c.dependencies = store->dependencies;
    c.dependency_capacity = store->dependency_capacity;
    c.reading = c.ok = 1;
    read_handoffs(&c, store, r);
    format = (unsigned)word(&c, 0, 2u);
    if (format != S2_RECIPE_FORMAT && format != S2_RECIPE_BOUND_FACTS)
        return SIO_FOREIGN;
    n = (unsigned)word(&c, 0, 2u);
    key = take(&c, n);
    if (!key || n != cp->target_length || memcmp(key, cp->target, n))
        return SIO_FOREIGN;
    recipe_fields(&c, r);
    plan_fields(&c, p);
    if (!c.ok || p->effect_count > S2_LIMIT || p->effect_count > store->effect_capacity ||
        p->cleanup_count > S2_LIMIT || p->cleanup_count > store->cleanup_capacity ||
        (p->cleanup_count && !store->cleanup) ||
        r->handoffs > p->effect_count + 1u)
        return SIO_FOREIGN;

    for (i = 0; i < r->handoffs; ++i) {
        if (store->cursors[i] < p->effect_count) {
            if (i == S2_LIMIT || !store->commands[i])
                return SIO_FOREIGN;
            ++r->apply_command_count;
        } else if (i < S2_LIMIT && store->commands[i])
            return SIO_FOREIGN;
    }
    memset(store->effects, 0, p->effect_count * sizeof(*store->effects));
    for (i = 0; i < p->effect_count; ++i)
        effect_fields(&c, store->effects + i);
    if (p->cleanup_count)
        memset(store->cleanup, 0, p->cleanup_count * sizeof(*store->cleanup));
    for (i = 0; i < p->cleanup_count; ++i)
        effect_fields(&c, store->cleanup + i);
    p->effects = store->effects;
    p->cleanup = store->cleanup;
    boot_extension(&c, &p->flat_boot);
    if (format == S2_RECIPE_BOUND_FACTS)
        facts_extension(&c, p);
    r->length = size;
    r->crc = cp->recipe_crc;
    if (!c.ok || c.at != c.size || r->count != cp->count ||
        r->generation != cp->generation || r->operation != cp->operation ||
        !envelope(p, r, store))
        return SIO_FOREIGN;
    if (!store->references)
        return SIO_FOREIGN;
    return store->references(store->ctx, p, r);
}

static int jsize(void *opaque, SJObject o, SJWord id, SJWord *n)
{
    S2Context *c = opaque;
    return c->io->journal->size(c->io->journal->ctx, o, id, n);
}

static int jread(void *opaque, SJObject o, SJWord id, SJWord at, void *buf, unsigned n)
{
    S2Context *c = opaque;
    return c->io->journal->read(c->io->journal->ctx, o, id, at, buf, n);
}

static int jwrite(void *opaque, SJObject o, SJWord id, SJWord at,
                  const void *buf, unsigned n)
{
    S2Context *c = opaque;
    return c->locked ? c->io->journal->write(c->io->journal->ctx, o, id, at,
                                             buf, n) : SIO_FOREIGN;
}

static int jbarrier(void *opaque, SJObject o, SJWord id)
{
    S2Context *c = opaque;
    return c->locked ? c->io->journal->barrier(c->io->journal->ctx, o, id) : SIO_FOREIGN;
}

static int jnamespace(void *opaque)
{
    S2Context *c = opaque;
    return c->locked ? c->io->journal->namespace_barrier(c->io->journal->ctx) : SIO_FOREIGN;
}

static int jdir(void *opaque, unsigned slot)
{
    S2Context *c = opaque;
    return c->locked ? c->io->journal->ensure_pair_dir(c->io->journal->ctx, slot) : SIO_FOREIGN;
}

static int jensure(void *opaque, unsigned slot, SJObject o, unsigned n)
{
    S2Context *c = opaque;
    return c->locked ? c->io->journal->ensure_slot_object(c->io->journal->ctx,
                                                          slot, o, n) : SIO_FOREIGN;
}

static int jremove(void *opaque, SJObject o, SJWord id)
{
    S2Context *c = opaque;
    return c->locked ? c->io->journal->remove(c->io->journal->ctx, o, id) : SIO_FOREIGN;
}

static int jnow(void *opaque, SJWord *tick)
{
    S2Context *c = opaque;
    return c->io->journal->now(c->io->journal->ctx, tick);
}

static int jbind(void *opaque, const SCheckpoint *cp, const SRecipe **out)
{
    S2Context *c = opaque;
    int status = s2_bind(cp, &c->store, &c->bound_plan, &c->bound_recipe);

    if (status == SIO_OK)
        *out = &c->bound_recipe;
    return status;
}

static const SEffect *descriptor(S2Context *c, const SStep *s)
{
    const SPlan *p = &c->bound_plan;

    if (s->recipe != &c->bound_recipe)
        return 0;
    if (s->direction == SJ_DISCARD)
        return s->index < p->cleanup_count ? p->cleanup + s->index : 0;
    return s->index < p->effect_count ? p->effects + s->index : 0;
}

static int live_boot_programs(const S2IO *io, const SFlatBoot *boot)
{
    unsigned i;

    for (i = 0; i < boot->program_count; ++i) {
        const SBootProgram *program = boot->programs + i;
        SSpan hash;
        SU32 size, attributes;

        if (!io->boot_program ||
            io->boot_program(io->ctx, program->executable, &hash, &size, &attributes) != SIO_OK ||
            !s2_equal(program->hash, hash) || program->size != size ||
            program->attributes != attributes)
            return 0;
    }
    return 1;
}

static int bridge_current(S2Context *c)
{
    if (!c->bridge_identity)
        return 1;
    if (c->bridge_identity != c->inventory.live_identity ||
        c->io->bridge_live(c->io->ctx, &c->inventory, &c->bridge_report) != SIO_OK)
        return 0;
    if (c->inventory.manifest && c->inventory.manifest->require_live_flat &&
        c->bridge_report.vxd == S2_LIVE_PRESENT) {
        if (c->inventory.observed.flat_provider.capabilities_present == SP_PRESENT &&
            c->inventory.observed.flat_provider.capabilities != c->bridge_report.capabilities)
            return 0;
        c->inventory.observed.flat_provider.capabilities_present = SP_PRESENT;
        c->inventory.observed.flat_provider.capabilities = c->bridge_report.capabilities;
    }
    return 1;
}

static unsigned live_needed(const S2Inventory *, const SPlan *, int);
static int live_checked(const S2Context *, const SPlan *, unsigned);

static int evidence(S2Context *c, const SPlan *p)
{
    if (s2_inventory(c->io, &c->target, &c->inventory) != SIO_OK ||
        !c->inventory.manifest || !bridge_current(c) ||
        !s2_equal(p->manifest, c->inventory.manifest->identity) ||
        !s2_equal(p->source, c->inventory.manifest->source) ||
        c->inventory.facts.competing_owner || c->inventory.facts.incomplete_stand_down ||
        !c->inventory.facts.keyboard_survives || !c->inventory.facts.pointer_survives)
        return 0;
    return 1;
}

static int matches_endpoint(const SObserved *seen, const SState *state, SSpan owner)
{
    return s2_state_equal(&seen->current, state) && s2_equal(seen->owner, owner);
}

static int inverse_children_clear(const S2IO *io, const SEffect *e)
{
    SObserved seen;
    const SChange *child;
    const SSpan span_empty = { 0, 0 };
    SSpan before, after;
    unsigned i;

    for (i = 0; i < e->inverse_child_count; ++i) {
        child = e->inverse_children + i;
        if (io->query(io->ctx, &child->object, &seen) != SIO_OK ||
            !s2_object_equal(&seen.object, &child->object) ||
            seen.other_references)
            return 0;
        before = child->before.presence == SP_ABSENT ? span_empty : e->owner_after;
        after = child->after.presence == SP_ABSENT ? span_empty : e->owner_before;
        if (!matches_endpoint(&seen, &child->before, before) &&
            !matches_endpoint(&seen, &child->after, after))
            return 0;
    }
    return 1;
}

/* Schema validation leaves one contiguous payload between the hold groups. */
static void payload_range(const SPlan *p, unsigned *first, unsigned *end)
{
    *first = 1;
    while (*first < p->effect_count && s2_hold_step(p->effects + *first))
        ++*first;
    *end = *first;
    while (*end < p->effect_count && !s2_hold_step(p->effects + *end))
        ++*end;
}

static int held_durable(S2Context *c, unsigned end)
{
    const SEffect *effects = c->bound_plan.effects;
    const SEffect *e;
    SEffect held;
    SObservation seen;
    unsigned i;

    for (i = 1; i < end; ++i) {
        e = effects + i;
        if (e->forward.object.kind != SP_9X_HOLD)
            continue;
        if (s2_authorize(e, &c->inventory) != SP_GUARD_OK)
            return 0;
        /* The saved endpoint carries the restored mask after its bracket. */
        if (i + 1u < end && effects[i - 1u].forward.object.kind == SP_FLAT_ATTRS &&
            s2_equal(effects[i - 1u].forward.object.object, e->forward.object.object)) {
            held = *e;
            held.forward.before.data.value.dword =
                effects[i + 1u].forward.after.data.value.dword;
            held.inverse.after = held.forward.before;
            e = &held;
        }
        if (c->io->read_durable(c->io->ctx, e, &seen) != SIO_OK ||
            seen.state != SJ_AFTER)
            return 0;
    }
    return 1;
}

static int durable_range(S2Context *c, unsigned first, unsigned end)
{
    const SEffect *e;
    SObservation seen;

    while (first < end) {
        e = c->bound_plan.effects + first++;
        if (s2_authorize(e, &c->inventory) != SP_GUARD_OK ||
            c->io->read_durable(c->io->ctx, e, &seen) != SIO_OK ||
            seen.state != SJ_AFTER)
            return 0;
    }
    return 1;
}

static int offline_effect_in_windows(const S2Context *c, const SEffect *e)
{
    const SObject *o = &e->forward.object;

    return c->target.family == S2_9X && c->entry >= S_ENTRY_9X_WIN &&
           (o->kind == SP_9X_HOLD || s2_system_hive(o));
}

static int image_publication(const SEffect *e)
{
    return e->rule.length == 13u && !memcmp(e->rule.bytes, "image-publish", 13u);
}

static int image_endpoint(S2Context *c, const SStep *s, const SEffect *e)
{
    const S2IO *io = c->io;

    return c->entry < S_ENTRY_9X_WIN && io->image_cut &&
           s2_staged_pair(io, c->inventory.manifest, &c->bound_plan,
                          s->recipe->generation, &c->pair) == SP_OK &&
           io->image_cut(io->ctx, &c->bound_plan, e, s->direction) == SIO_OK;
}

static const SEffect *native_bind_at(const SPlan *plan, unsigned index)
{
    if (index < plan->effect_count &&
        plan->effects[index].forward.object.kind == SP_9X_BIND)
        return plan->effects + index;
    return 0;
}

static const char *apply_command(const SRecipe *r, unsigned index)
{
    unsigned i;

    for (i = 0; i < r->apply_command_count; ++i)
        if (r->handoff_cursors[i] == index)
            return r->apply_commands[i];
    return 0;
}

/* Current S2 authority for an effect: fresh evidence and authorization,
 * and for a forward step the live checks and pairing. */
int s2_effect_current(S2Context *c, const SEffect *e, SJDirection direction)
{
    return evidence(c, &c->bound_plan) &&
           s2_authorize(e, &c->inventory) == SP_GUARD_OK &&
           (direction != SJ_FORWARD ||
            ((c->target.family < S2_9X ||
              live_checked(c, &c->bound_plan, live_needed(&c->inventory, &c->bound_plan, 0))) &&
             sp_pairing_check(c->inventory.manifest, &c->inventory.observed) == SP_OK));
}

static int jinspect(void *opaque, const SStep *s, SObservation *o)
{
    S2Context *c = opaque;
    const SEffect *e = descriptor(c, s);
    unsigned first, end;
    int status;

    if (!c->locked || !e || offline_effect_in_windows(c, e))
        return SIO_FOREIGN;
    if (e->forward.object.kind == SP_BOOT_PREREQUISITE) {
        o->reference = 0;
        o->state = s->direction == SJ_FORWARD && c->maintenance_ready ?
                   SJ_AFTER : SJ_BEFORE;
        return SIO_OK;
    }
    if (!s2_effect_current(c, e, s->direction))
        return SIO_FOREIGN;
    if (c->target.family == S2_MIXED && s->direction != SJ_DISCARD) {
        if (c->entry >= S_ENTRY_9X_WIN)
            return SIO_FOREIGN;
        payload_range(&c->bound_plan, &first, &end);
        if (s->index >= first && s->index < end && !held_durable(c, first))
            return SIO_FOREIGN;
    }
    status = c->io->read_durable(c->io->ctx, e, o);
    if (status == SIO_OK && image_publication(e) &&
        ((s->direction == SJ_FORWARD && o->state == SJ_AFTER) ||
         (s->direction == SJ_INVERSE && o->state == SJ_BEFORE)) &&
        !image_endpoint(c, s, e))
        return SIO_FOREIGN;
    if (status == SIO_OK && s->direction == SJ_FORWARD &&
        e->forward.object.kind == SP_9X_BIND && o->state == SJ_AFTER &&
        (c->install_proved <= 0 || c->selected.cursor != s->index ||
         s2_install(c, &c->selected, apply_command(s->recipe, s->index), 2) != S2_INSTALL_PROVED))
        return SIO_FOREIGN;
    if (status == SIO_OK && s->direction == SJ_INVERSE &&
        (o->state == SJ_AFTER || o->state == SJ_INCOMPLETE) &&
        !inverse_children_clear(c->io, e))
        return SIO_FOREIGN;
    if (status == SIO_OK && o->state == SJ_CROSSLINKED)
        o->reference = S2_BOOT_CROSSLINKED;
    if (c->awaiting_readback) {
        if (status == SIO_OK &&
            o->state == (s->direction == SJ_INVERSE ? SJ_BEFORE : SJ_AFTER))
            c->changed = 1;
        c->awaiting_readback = 0;
    }
    return status;
}

static int jchange(void *opaque, const SStep *s)
{
    S2Context *c = opaque;
    const SEffect *e = descriptor(c, s);
    const S2IO *io = c->io;
    SObservation o;
    SJDirection direction = s->direction;
    SObserved seen;
    unsigned first, end;
    int guarded;
    int (*mutate)(void *, const SEffect *, SJDirection);

    if (!e || e->forward.object.kind == SP_BOOT_PREREQUISITE ||
        jinspect(c, s, &o) != SIO_OK || o.state == SJ_FOREIGN || o.state == SJ_CROSSLINKED)
        return SIO_FOREIGN;
    if (o.state == SJ_INCOMPLETE && direction == SJ_INVERSE &&
        e->forward.object.kind == SP_9X_BIND &&
        (io->query(io->ctx, &e->forward.object, &seen) != SIO_OK ||
         !s2_object_equal(&seen.object, &e->forward.object) || seen.other_references ||
         !s2_equal(seen.reference_scope, e->reference_scope) ||
         !s2_equal(seen.first_original, e->first_original) ||
         !s2_equal(seen.pre_run, e->pre_run) ||
         (!matches_endpoint(&seen, &e->forward.before, e->owner_before) &&
          !matches_endpoint(&seen, &e->forward.after, e->owner_after))))
        return SIO_FOREIGN;
    if (o.state != SJ_INCOMPLETE) {
        if (io->query(io->ctx, &e->forward.object, &seen) != SIO_OK)
            return SIO_FOREIGN;
        c->inventory.observed.objects = &seen;
        c->inventory.observed.object_count = 1;
        guarded = s2_guard(e, &c->inventory, direction);
        c->inventory.observed.objects = 0;
        c->inventory.observed.object_count = 0;
        if (guarded != SP_GUARD_OK)
            return SIO_FOREIGN;
    } else if (direction == SJ_FORWARD &&
               sp_pairing_check(c->inventory.manifest, &c->inventory.observed) != SP_OK)
        return SIO_FOREIGN;

    if (c->target.family == S2_MIXED && direction == SJ_FORWARD) {
        payload_range(&c->bound_plan, &first, &end);
        if (s->index >= end && !durable_range(c, first, end))
            return SIO_FOREIGN;
    }
    if (image_publication(e) && !image_endpoint(c, s, e))
        return SIO_FOREIGN;
    if (s2_boot_move(e) &&
        (!c->inventory.dos ||
         !s2_boot_inputs_match(c->inventory.dos->files, &c->bound_plan.flat_boot) ||
         !live_boot_programs(io, &c->bound_plan.flat_boot) ||
         !io->boot_cut || io->boot_cut(io->ctx, &c->bound_plan, e, direction) != SIO_OK))
        return SIO_FOREIGN;
    if (direction == SJ_FORWARD && e->forward.object.kind == SP_9X_BIND) {
        c->install_prepared = io->install && io->install->prepare &&
            apply_command(s->recipe, s->index) &&
            io->install->prepare(io->install->ctx, &c->bound_plan, s->recipe, e) == SIO_OK;
        /* S1 asks SJ_DEFERRED for the owed command before saving HANDOFF. */
        return SIO_SHORT;
    }
    switch (e->forward.object.kind) {
    case SP_9X_BIND:
        /* Forward binding is handled above. An inverse needs its adapter. */
        if (!io->install)
            return SIO_FOREIGN;
        mutate = io->defer;
        break;
    case SP_9X_VALUE: mutate = io->set_value; break;
    case SP_FLAT_ATTRS: mutate = io->set_attrs; break;
    case SP_FAT_RENAME:
    case SP_9X_HIVE:
    case SP_9X_HOLD: mutate = io->rename; break;
    default: mutate = io->replace; break;
    }
    if (!mutate)
        return SIO_UNREADABLE;
    c->dirty = 1;
    return mutate(io->ctx, e, direction);
}

static int jflush(void *opaque, const SStep *s)
{
    S2Context *c = opaque;
    const SEffect *e = descriptor(c, s);
    int status;

    if (!c->locked || !e)
        return SIO_FOREIGN;
    if (e->forward.object.kind == SP_BOOT_PREREQUISITE)
        return SIO_OK;
    status = c->io->flush(c->io->ctx, e, s->direction);
    if (status == SIO_OK && c->dirty) {
        c->awaiting_readback = 1;
        c->dirty = 0;
    }
    return status;
}

static int initial_effects(S2Context *c, const SPlan *plan, int readback)
{
    const SEffect *e;
    SEffect initial;
    SObserved seen;
    SObservation durable;
    unsigned i, first = 0, end = plan->effect_count;
    int guarded;

    if (c->target.family == S2_MIXED)
        payload_range(plan, &first, &end);
    for (i = 0; i < plan->effect_count; ++i) {
        e = plan->effects + i;
        if (e->rule.length == 13u && !memcmp(e->rule.bytes, "image-publish", 13u)) {
            if (!c->io->stage || !c->io->image_cut ||
                s2_authorize(e, &c->inventory) != SP_GUARD_OK)
                return 0;
            continue;
        }
        if (e->forward.object.kind == SP_BOOT_PREREQUISITE)
            continue;
        if (i >= end || (i < first && e->forward.object.kind == SP_FLAT_ATTRS &&
                         i > 2u && plan->effects[i - 2u].forward.object.kind == SP_FLAT_ATTRS &&
                         plan->effects[i - 1u].forward.object.kind == SP_9X_HOLD &&
                         s2_equal(plan->effects[i - 2u].forward.object.object,
                                  plan->effects[i - 1u].forward.object.object))) {
            if (s2_authorize(e, &c->inventory) != SP_GUARD_OK)
                return 0;
            continue;
        }
        if (i < first && e->forward.object.kind == SP_9X_HOLD &&
            plan->effects[i - 1u].forward.object.kind == SP_FLAT_ATTRS &&
            s2_equal(plan->effects[i - 1u].forward.object.object,
                     e->forward.object.object)) {
            /* Verify the initial file and vacant sibling before the clear. */
            initial = *e;
            initial.forward.before.data.value.dword =
                plan->effects[i - 1u].forward.before.data.value.dword;
            initial.inverse.after = initial.forward.before;
            e = &initial;
        }
        if (s2_boot_move(e) && e->forward.before.presence == SP_ABSENT &&
            i && s2_equal(plan->effects[i - 1u].forward.object.object,
                          e->forward.object.object)) {
            if (s2_authorize(e, &c->inventory) != SP_GUARD_OK ||
                !c->io->boot_staged || c->io->boot_staged(c->io->ctx, e) != SIO_OK)
                return 0;
            continue;
        }
        if (c->io->query(c->io->ctx, &e->forward.object, &seen) != SIO_OK ||
            (readback && (c->io->read_durable(c->io->ctx, e, &durable) != SIO_OK ||
                          durable.state != SJ_BEFORE)))
            return 0;
        c->inventory.observed.objects = &seen;
        c->inventory.observed.object_count = 1;
        guarded = s2_guard(e, &c->inventory, SJ_FORWARD);
        c->inventory.observed.objects = 0;
        c->inventory.observed.object_count = 0;
        if (guarded != SP_GUARD_OK)
            return 0;
    }
    return 1;
}

static int live_boot_file(S2Context *c, SSpan name, const SState *expected)
{
    SObject object;
    SObserved seen;

    if (!name.length)
        return expected->presence == SP_ABSENT;
    memset(&object, 0, sizeof(object));
    object.kind = SP_FLAT_FILE;
    object.object = name;
    return c->io->query(c->io->ctx, &object, &seen) == SIO_OK &&
           !seen.other_references && s2_object_equal(&object, &seen.object) &&
           s2_state_equal(expected, &seen.current);
}

static int dos_live(S2Context *c, SJGate gate, const SCheckpoint *cp,
                    const SRecipe *r, SEvidence *out)
{
    const SFlatBoot *boot = &c->bound_plan.flat_boot;
    const SBootLines *lines = gate == SJ_LIVE ? &boot->after : &boot->before;
    const SState *config = gate == SJ_LIVE ? &boot->config_after : &boot->config_before;
    const S2Evidence *seen;
    const SBootResident *resident;
    S2BootTrial expected;
    unsigned i, j, count = lines->count;
    SJWord previous_boot = 0;

    if (gate == SJ_LIVE && !r->follow_on && c->bound_plan.operation != S_UNINSTALL &&
        lines->count == 1u)
        ++count;
    if (!count)
        count = 1;
    memset(out, 0, sizeof(*out));
    out->proof = SJ_FAILED;
    if (!c->io->dos_live)
        return SIO_OK;
    if (gate == SJ_LIVE && !(cp->flags & SJ_HANDOFF)) {
        out->proof = SJ_OWED;
        out->command = r->trial_command;
        return SIO_OK;
    }
    if (!live_boot_file(c, boot->startup, config))
        return SIO_OK;
    for (i = 0; i < count; ++i) {
        memset(&expected, 0, sizeof(expected));
        expected.publication = cp->generation;
        expected.installation = boot->installation;
        expected.generation = boot->generation;
        expected.attempt = boot->attempt;
        expected.after_boot = boot->after_boot;
        expected.volume = c->bound_plan.target.volume;
        expected.config = boot->startup;
        if (config->presence == SP_PRESENT)
            expected.config_image = config->data.value.data;
        expected.includes = gate == SJ_LIVE ? boot->includes_after : boot->includes_before;
        expected.absent = i >= lines->count;
        expected.choice = expected.absent ? boot->old_choice : lines->line[i].choice;
        expected.old_choice = expected.absent ||
            (!r->follow_on && (gate != SJ_LIVE || c->bound_plan.operation == S_UNINSTALL)) ||
            ((!r->follow_on || (r->follow_on == SJ_MENU && gate == SJ_RESTORED_LIVE)) &&
             s2_equal(expected.choice, boot->old_choice));
        expected.route = (S2DosRoute)boot->absent_route;
        if (!expected.absent) {
            expected.device = lines->line[i];
            resident = NULL;
            for (j = 0; j < boot->resident_count; ++j)
                if (s2_equal(boot->resident[j].image, expected.device.image))
                    resident = boot->resident + j;
            if (!resident)
                break;
            expected.manifest = resident->manifest;
            expected.core = resident->core;
            expected.modules = resident->modules;
            expected.version = resident->version;
            expected.size = resident->size;
            expected.optline = resident->optline;
            expected.flags = resident->flags;
            expected.caps = resident->caps;
            expected.route = (S2DosRoute)resident->route;
            expected.invariant_count = 1;
            expected.invariants = &resident->invariant;
            expected.invariant_offsets = &resident->invariant_offset;
        }
        seen = NULL;
        if (c->io->dos_live(c->io->ctx, &c->bound_plan, gate, cp, i, &seen) != SIO_OK ||
            !seen || previous_boot >= seen->cold_boot.boot ||
            s2_dos_proof(&expected, seen, out) != SIO_OK || out->proof != SJ_PROVED)
            break;
        previous_boot = seen->cold_boot.boot;
    }
    if (i != count)
        out->proof = SJ_FAILED;
    return SIO_OK;
}

static int jobject(void *opaque, SJGate gate, const SCheckpoint *cp,
                   const SRecipe *r, SEvidence *out)
{
    S2Context *c = opaque;
    const SPlan *plan = gate == SJ_STAGE ? c->proposed : &c->bound_plan;
    const S2IO *io = c->io;
    int status;

    if (!c->locked || !plan || !evidence(c, plan))
        return SIO_FOREIGN;
    if (gate == SJ_STAGE && !initial_effects(c, plan, 0))
        return SIO_FOREIGN;
    if (gate == SJ_LIVE || gate == SJ_RESTORED_LIVE) {
        unsigned i;

        if (c->target.family >= S2_9X &&
            !live_checked(c, plan, live_needed(&c->inventory, plan, 1))) {
            c->live_unavailable = 1;
            memset(out, 0, sizeof(*out));
            out->proof = SJ_OWED;
            if (gate == SJ_LIVE)
                out->command = r->trial_command;
            return SIO_OK;
        }
        for (i = 0; i < plan->effect_count; ++i)
            if (s2_boot_move(plan->effects + i))
                return dos_live(c, gate, cp, r, out);
    }
    if (gate == SJ_FOLLOW && c->retain_follow) {
        memset(out, 0, sizeof(*out));
        out->proof = SJ_RETAIN;
        return SIO_OK;
    }
    if (gate == SJ_KEEP && plan->flat_boot.published &&
        (!live_boot_file(c, plan->flat_boot.startup,
                         cp->cursor ? &plan->flat_boot.config_after : &plan->flat_boot.config_before) ||
         !live_boot_file(c, plan->flat_boot.batch_name, &plan->flat_boot.guarded_startup) ||
         !live_boot_file(c, plan->flat_boot.original_name, &plan->flat_boot.original_startup))) {
        memset(out, 0, sizeof(*out));
        out->proof = SJ_BLOCKED;
        return SIO_OK;
    }
    if (gate == SJ_DEFERRED && native_bind_at(plan, cp->cursor)) {
        memset(out, 0, sizeof(*out));
        out->command = apply_command(r, cp->cursor);
        if (!io->install || !out->command)
            out->proof = SJ_BLOCKED;
        else if (cp->flags & SJ_HANDOFF)
            out->proof = c->install_proved > 0 && cp->cursor == c->selected.cursor ? SJ_PROVED :
                         c->install_proved < 0 && cp->cursor == c->selected.cursor ? SJ_FAILED : SJ_OWED;
        else
            out->proof = c->install_prepared ? SJ_OWED : SJ_BLOCKED;
        return SIO_OK;
    }
    status = io->observe(io->ctx, gate, cp, r, out);
    if (status == SIO_OK && gate == SJ_DEFERRED && cp->cursor == 0u &&
        c->target.family == S2_MIXED && (cp->flags & SJ_HANDOFF)) {
        c->maintenance_ready = out->proof == SJ_PROVED && c->entry < S_ENTRY_9X_WIN;
        if (out->proof == SJ_PROVED && !c->maintenance_ready)
            return SIO_FOREIGN;
    }
    if (status != SIO_OK || gate != SJ_STAGE || out->proof != SJ_PROVED)
        return status;
    if (s2_staged_pair(io, c->inventory.manifest, plan, r->generation, &c->pair) != SP_OK)
        return SIO_FOREIGN;
    if (io->stage && plan->pair_image.length &&
        io->stage->edge(io->stage->ctx, S2_STAGE_ADMIT, r->generation, plan, r) != SIO_OK)
        return SIO_FOREIGN;
    return io->publish(io->ctx, r->generation, c->staged_bytes, (unsigned)r->length);
}

int s2_attach(S2Context *c, const S2IO *io)
{
    const SIO *j;

    if (!c || !io || !io->journal || !io->resolve || !io->lock || !io->unlock ||
        !io->snapshot || !io->query || !io->read_durable || !io->flush ||
        !io->observe || !io->publish || !io->references || !io->entry)
        return SIO_FOREIGN;
    j = io->journal;
    if (!j->size || !j->read || !j->write || !j->barrier || !j->namespace_barrier ||
        !j->ensure_pair_dir || !j->ensure_slot_object || !j->remove || !j->now)
        return SIO_FOREIGN;
    c->io = io;
    c->store.target = &c->target;
    c->store.ctx = io->ctx;
    c->store.references = io->references;
    c->store.journal = j;
    memset(&c->journal, 0, sizeof(c->journal));
    c->journal.ctx = c;
    c->journal.target = c->identity;
    c->journal.isolated_repair = j->isolated_repair;
    c->journal.size = jsize;
    c->journal.read = jread;
    c->journal.write = jwrite;
    c->journal.barrier = jbarrier;
    c->journal.namespace_barrier = jnamespace;
    c->journal.ensure_pair_dir = jdir;
    c->journal.ensure_slot_object = jensure;
    c->journal.remove = jremove;
    c->journal.now = jnow;
    c->journal.bind_recipe = jbind;
    c->journal.inspect = jinspect;
    c->journal.change = jchange;
    c->journal.effect_barrier = jflush;
    c->journal.observe = jobject;
    return SIO_OK;
}

static int checkpoint_equal(const SCheckpoint *a, const SCheckpoint *b)
{
    return a->sequence == b->sequence && a->generation == b->generation &&
           a->recipe_length == b->recipe_length && a->recipe_crc == b->recipe_crc &&
           a->phase == b->phase && a->cursor == b->cursor && a->flags == b->flags &&
           a->operation == b->operation && a->count == b->count &&
           a->slot == b->slot && a->target_length == b->target_length &&
           !memcmp(a->target, b->target, a->target_length);
}

static int committed_cleanup(const SCheckpoint *cp)
{
    return cp->phase == SJ_COMMITTED ||
           (cp->phase == SJ_CLEANUP && cp->cursor == cp->count);
}

static void continuation_command(SWorkspace *w, const SCheckpoint *cp)
{
    const SRecipe *r = w->bound_recipe;

    if (w->command || !r)
        return;
    if (committed_cleanup(cp))
        w->command = r->trial_command ? r->trial_command : r->recover_command;
    else if (cp->phase == SJ_APPLY && !(cp->flags & SJ_HANDOFF))
        w->command = r->recover_command;
}

static SContinuation action_for(const SWorkspace *w)
{
    if (!w->command || !w->bound_recipe)
        return S_NEW;
    if (w->command == w->bound_recipe->recover_command)
        return S_RECOVER;
    return w->command == w->bound_recipe->trial_command ? S_VERIFY : S_RESUME;
}

int s2_execute(S2Context *c, SWorkspace *w, SCheckpoint *cp, const SRecipe *r,
               SRequest request, SResult *result)
{
    unsigned i;
    SJWord previous;
    unsigned phase, flags;
    SRequest first = request;
    int status = SJ_REFUSED;

    result->changed = 0;
    result->code = S_RESULT_REFUSED;
    if (!c->locked)
        return result->code;
    for (i = 0; i < 8u * S2_LIMIT + 32u; ++i) {
        previous = cp->sequence;
        phase = cp->phase;
        flags = cp->flags;
        status = sj_step(&c->journal, w, cp, r, request, c->invocation);
        if (status != SJ_OK || (flags & SJ_SECOND))
            break;
        if (previous == cp->sequence && phase == cp->phase) {
            if (phase != SJ_SETTLED)
                status = SJ_PENDING;
            break;
        }
        request = SJ_CONTINUE;
    }
    result->changed = c->changed;
    if (status == SJ_OK && i < 8u * S2_LIMIT + 32u) {
        result->code = S_RESULT_DONE;
        if (cp->phase == SJ_SETTLED && cp->cursor == 0u && first != SJ_RECOVER &&
            !(cp->flags & SJ_RETAINED))
            result->code = S_RESULT_REFUSED;
        if (cp->phase == SJ_SETTLED && (cp->flags & SJ_RETAINED) &&
            cp->operation == (unsigned)S_UNINSTALL + 1u)
            result->code = S_RESULT_PENDING;
    }
    else if (status == SJ_PARTIAL)
        result->code = S_RESULT_PARTIAL;
    else if (status == SJ_REFUSED)
        result->code = S_RESULT_REFUSED;
    else
        result->code = S_RESULT_PENDING;
    return result->code;
}

static int invocation(S2Context *c, SSpan raw, SSpan worker, SEntry entry)
{
    unsigned used = 0;
    int quote;

    if (entry != S_ENTRY_9X_WIN) {
        quote = memchr(worker.bytes, ' ', worker.length) != 0;
        if (worker.length + 3u > S2_RAW_MAX)
            return 0;
        if (quote)
            c->raw[used++] = '"';
        memcpy(c->raw + used, worker.bytes, worker.length);
        used += worker.length;
        if (quote)
            c->raw[used++] = '"';
        if (raw.length && raw.bytes[0] != ' ' && raw.bytes[0] != '\t')
            c->raw[used++] = ' ';
    }
    if (raw.length > S2_RAW_MAX - used)
        return 0;
    if (raw.length)
        memcpy(c->raw + used, raw.bytes, raw.length);
    c->raw[used + raw.length] = 0;
    c->invocation = c->raw;
    return 1;
}

static int preflight(S2Context *c, const SPlan *plan)
{
    unsigned i;

    if (!initial_effects(c, plan, 1))
        return 0;
    for (i = 0; i < plan->effect_count; ++i)
        if (offline_effect_in_windows(c, plan->effects + i))
            return 0;
    for (i = 0; i < plan->cleanup_count; ++i)
        if (offline_effect_in_windows(c, plan->cleanup + i) ||
            s2_authorize(plan->cleanup + i, &c->inventory) != SP_GUARD_OK)
            return 0;
    return 1;
}

static void input_message(const S2IO *io, const char *message)
{
    if (io->input_message)
        io->input_message(io->ctx, message);
}

static void input_notice(S2Context *c, int refused)
{
    if (!c->input_noticed) {
        input_message(c->io, s2_outage_warning);
        input_message(c->io, s2_input_prerequisite);
        c->input_noticed = 1;
    }
    if (refused && !c->input_refusal_shown) {
        input_message(c->io, s2_input_refusal);
        c->input_refusal_shown = 1;
    }
}

/* Preserve the warning action even if ordinary selection stops at an
 * unrelated plan prerequisite. The text was emitted by the input gate. */
static void input_selection(const SCommand *cmd, const SFacts *facts, SDispatch *d)
{
    unsigned i;

    setup_select(cmd, facts, d);
    for (i = 0; i < d->count; ++i)
        if (d->actions[i] == S_ACTION_OUTAGE_WARNING)
            return;
    if (facts->outage && d->count < sizeof(d->actions) / sizeof(d->actions[0]))
        d->actions[d->count++] = S_ACTION_OUTAGE_WARNING;
}

static int input_gate(S2Context *c, const SCommand *cmd, SFacts *facts,
                      int confirmed, int ask)
{
    int status = s2_input(&c->inventory, 0, facts);

    if ((facts->outage || status != SP_OK) && (ask || (cmd->flags & S_FLAG_LIST)))
        input_notice(c, 0);
    if (cmd->flags & S_FLAG_LIST)
        return SP_OK;
    if (facts->outage && (cmd->flags & S_FLAG_UNATTENDED))
        status = SP_PREREQUISITE;
    if (status == SP_OK && facts->outage && !confirmed && ask &&
        c->io->input_message && c->io->confirm_input)
        confirmed = c->io->confirm_input(c->io->ctx) ==
                    S_INPUT_CONFIRMED;
    facts->confirmation = confirmed ? S_INPUT_CONFIRMED : S_INPUT_DECLINED;
    if (facts->outage && !confirmed)
        status = SP_PREREQUISITE;
    if (status != SP_OK)
        input_notice(c, 1);
    c->input_refused = status != SP_OK;
    return status;
}

static unsigned live_needed(const S2Inventory *inv, const SPlan *plan, int proof)
{
    const S2Input9x *in = inv->input9x;
    unsigned need = plan ? plan->live_requirements : 0;

    if (proof || (in && (in->needs_live || in->receiver_transition ||
                         in->receiver_available || in->no_served_stop ||
                         in->service == S2_SERVICE_SERVED ||
                         (in->service == S2_SERVICE_IDLE && !in->option_b &&
                          !in->stops_pointer && s2_input_capable(&in->installed)))) ||
        (inv->manifest && inv->manifest->require_live_flat))
        need |= S2_REQUIRE_LIVE;
    if (inv->options && inv->options->resident)
        need |= S2_REQUIRE_RESIDENT;
    return need;
}

static int live_checked(const S2Context *c, const SPlan *plan, unsigned need)
{
    const S2Inventory *inv = &c->inventory;
    const S2Input9x *in = inv->input9x;
    const SManifest *manifest = inv->manifest;
    const S2Live *probe = &c->bridge_report;

    if (!need)
        return 1;
    if (!in)
        return 0;
    if (need & S2_REQUIRE_RESIDENT) {
        if (!inv->options || !inv->options->resident ||
            (plan && (plan->live_requirements & S2_REQUIRE_RESIDENT) &&
             (plan->resident_options != inv->options->resident_bits.opts ||
              plan->resident_options2 != inv->options->resident_bits.opts2)))
            return 0;
        if (c->bridge_identity) {
            if (probe->dos != S2_LIVE_PRESENT ||
                probe->options != inv->options->resident_bits.opts ||
                probe->options2 != inv->options->resident_bits.opts2)
                return 0;
        } else if (!in->live_options)
            return 0;
    }
    if (c->bridge_identity) {
        if (manifest && manifest->require_live_flat &&
            (probe->vxd != S2_LIVE_PRESENT || probe->version != WIN_VERSION ||
             probe->capabilities != manifest->flat_provider.capabilities))
            return 0;
    } else if (!in->live_pair || !in->live_bus || !in->live_input)
        return 0;
    return !manifest || sp_pairing_check(manifest, &inv->observed) == SP_OK;
}

static int continuing_proof(const SCommand *cmd, const SCheckpoint *cp)
{
    return cmd->continuation == S_VERIFY ||
           (cmd->continuation == S_RECOVER && cp->phase == SJ_REVERSE && !cp->cursor) ||
           (cmd->continuation == S_RESUME && cp->phase == SJ_TRIAL);
}

static void bind_facts(SPlan *plan, const S2Media *media, const S2Inventory *inv,
                       int paired)
{
    plan->live_requirements = live_needed(inv, 0, 0);
    if (plan->live_requirements & S2_REQUIRE_RESIDENT) {
        plan->resident_options = inv->options->resident_bits.opts;
        plan->resident_options2 = inv->options->resident_bits.opts2;
    }
    if (paired) {
        plan->pair_image = media->manifest->flat_provider.image_hash;
        plan->pair_inf = media->pair9x->inf_hash;
    }
}

static int selector_matches(const SCommand *command, const S2Target *target)
{
    if (command->boot_drive && command->boot_drive != target->drive)
        return 0;
    if (command->mode != S_MODE_NONE && command->mode != target->mode)
        return 0;
    return command->entry < S_ENTRY_9X_WIN || target->family >= S2_9X;
}

static void copy_owed_command(const SWorkspace *w, SDispatch *d)
{
    if (w->command) {
        d->next_command.bytes = w->command;
        d->next_command.length = (unsigned)strlen(w->command);
        d->pending_action = action_for(w);
    }
}

int s2_dispatch(S2Context *c, SWorkspace *w, SCheckpoint *cp, SSpan raw,
                SEntry entry, const S2Media *media, SRecipe *recipe,
                SDispatch *d, SResult *result)
{
    SCommand cmd;
    SInput input;
    SSpan image, worker, running;
    SFacts facts;
    SPlan plan;
    SRequest request = SJ_START;
    const S2IO *io = c->io;
    unsigned target_length, n, need;
    const SPlan *bound;
    SU32 probe_identity;
    int preview, status, selected, paired, input9x, confirmed = 0;
    int code = S_RESULT_REFUSED;

    memset(d, 0, sizeof(*d));
    d->result = S_RESULT_REFUSED;
    result->changed = 0;
    result->code = S_RESULT_REFUSED;
    if (entry < S_ENTRY_DOS_SETUP || entry >= S_ENTRY_NT ||
        s2_parse_raw(raw, entry == S_ENTRY_9X_WIN, &c->input, &input, &image) != S_PARSE_OK ||
        setup_parse(&input, entry, &cmd) != S_PARSE_OK)
        return S_RESULT_REFUSED;
    memset(&facts, 0, sizeof(facts));
    if (cmd.flags & S_FLAG_HELP) {
        setup_select(&cmd, &facts, d);
        result->code = S_RESULT_DONE;
        return S_RESULT_DONE;
    }
    preview = (cmd.flags & S_FLAG_LIST) != 0;
    if (io->resolve(io->ctx, &cmd, &c->target) != SIO_OK ||
        !selector_matches(&cmd, &c->target))
        return S_RESULT_REFUSED;
    target_length = s2_target_key(&c->target, c->identity, sizeof(c->identity));
    if (!target_length)
        return S_RESULT_REFUSED;
    c->journal.target_length = target_length;
    worker = c->target.worker[entry];
    running = entry == S_ENTRY_9X_WIN ? image : worker;
    if ((!worker.length && (entry != S_ENTRY_9X_WIN || cmd.continuation != S_NEW)) ||
        (cmd.continuation != S_NEW && !s2_equal(worker, running)) ||
        io->entry(io->ctx, entry, running, cmd.continuation) != SIO_OK ||
        !invocation(c, raw, worker, entry) ||
        s2_inventory(io, &c->target, &c->inventory) != SIO_OK)
        return S_RESULT_REFUSED;
    c->enhanced_status = S2_ENH_ABSENT;
    c->enhanced_restriction = 0;
    c->input_refused = c->live_unavailable = 0;
    c->input_noticed = c->input_refusal_shown = 0;
    c->bridge_identity = 0;
    if (c->target.family >= S2_9X && !io->input_message) {
        c->input_refused = 1;
        d->input_refusal.bytes = s2_input_refusal;
        d->input_refusal.length = (unsigned)strlen(s2_input_refusal);
        return S_RESULT_REFUSED;
    }
    paired = c->target.family >= S2_9X && cmd.continuation == S_NEW &&
             cmd.operation != S_UNINSTALL && media && media->manifest &&
             media->manifest->i2c_binding == SP_I2C_FLAT_SUFFIX;
    if (preview && c->target.family == S2_EARLY) {
        c->enhanced_status = s2_enhanced(c->inventory.dos ? c->inventory.dos->enhanced : 0);
        c->enhanced_restriction = s2_enhanced_restriction;
    }
    memset(w, 0, sizeof(*w));
    memset(cp, 0, sizeof(*cp));
    selected = sj_load(&c->journal, w, cp);
    if (selected == SJ_OK)
        continuation_command(w, cp);
    bound = w->bound_recipe ? &c->bound_plan : 0;
    need = live_needed(&c->inventory, bound, continuing_proof(&cmd, cp));
    input9x = c->target.family >= S2_9X && (c->inventory.input9x || paired || need);
    status = SP_OK;
    if (input9x && !c->inventory.facts.competing_owner &&
        !c->inventory.facts.incomplete_stand_down) {
        status = input_gate(c, &cmd, &facts, 0, !preview);
        confirmed = facts.confirmation == S_INPUT_CONFIRMED;
    } else
        facts = c->inventory.facts;
    facts.target_matches = 1;
    facts.recorded_drive = c->target.drive;
    facts.pending_action = action_for(w);
    if (w->command) {
        facts.next_command.bytes = w->command;
        facts.next_command.length = (unsigned)strlen(w->command);
    }
    if (preview && input9x && !live_checked(c, bound, need)) {
        c->live_unavailable = 1;
        input_message(io, s2_live_unavailable);
    }
    if (preview || (entry < S_ENTRY_9X_WIN && cmd.continuation == S_NEW &&
                    !cmd.boot_drive)) {
        setup_select(&cmd, &facts, d);
        result->code = (SResultCode)d->result;
        return d->result;
    }

    if (status != SP_OK) {
        facts.plan_admitted = 1;
        facts.keyboard_survives = facts.pointer_survives = 0;
        input_selection(&cmd, &facts, d);
        if (!c->inventory.input9x && need && cmd.continuation != S_NEW &&
            selected == SJ_OK && !(cmd.flags & S_FLAG_UNATTENDED)) {
            c->live_unavailable = 1;
            input_message(io, s2_live_unavailable);
            d->result = result->code = S_RESULT_PENDING;
        } else
            d->result = S_RESULT_REFUSED;
        return d->result;
    }
    if (input9x && !facts.competing_owner && !facts.incomplete_stand_down) {
        if (cmd.continuation == S_NEW && !live_checked(c, bound, need)) {
            probe_identity = c->inventory.live_identity;
            if (probe_identity && io->bridge_live &&
                s2_bridge(io->bridge, &c->target, &c->bridge_report) == SP_OK)
                c->bridge_identity = probe_identity;
            if (!c->bridge_identity || !bridge_current(c) || !live_checked(c, bound, need)) {
                c->live_unavailable = 1;
                input_message(io, s2_live_unavailable);
                facts.plan_admitted = 1;
                facts.pointer_survives = 0;
                if (facts.outage)
                    input_notice(c, 1);
                input_selection(&cmd, &facts, d);
                if (cmd.continuation != S_NEW)
                    d->result = result->code = S_RESULT_PENDING;
                return d->result;
            }
        }
    }

    c->selected = *cp;
    status = io->lock(io->ctx, &c->target);
    if (status != SIO_OK) {
        code = status == SIO_FOREIGN ? S_RESULT_OWNER : S_RESULT_REFUSED;
        goto finish;
    }
    c->locked = 1;
    c->entry = entry;
    c->maintenance_ready = c->retain_follow = c->install_prepared = c->install_proved = 0;
    c->changed = c->dirty = c->awaiting_readback = 0;
    if (io->resolve(io->ctx, &cmd, &c->locked_target) != SIO_OK ||
        !selector_matches(&cmd, &c->locked_target) ||
        io->entry(io->ctx, entry, running, cmd.continuation) != SIO_OK)
        goto unlock;
    n = s2_target_key(&c->locked_target, c->locked_identity, sizeof(c->locked_identity));
    if (n != target_length || memcmp(c->identity, c->locked_identity, n))
        goto unlock;

    memset(w, 0, sizeof(*w));
    status = sj_load(&c->journal, w, cp);
    if (status != selected ||
        ((status == SJ_OK || status == SJ_RESIDUE) && !checkpoint_equal(cp, &c->selected))) {
        code = S_RESULT_OWNER;
        goto unlock;
    }
    if (status == SJ_OK)
        continuation_command(w, cp);
    if (s2_inventory(io, &c->target, &c->inventory) != SIO_OK) {
        if (cmd.continuation != S_NEW && w->command && action_for(w) == cmd.continuation &&
            !strcmp(c->invocation, w->command)) {
            copy_owed_command(w, d);
            code = S_RESULT_PENDING;
        }
        goto unlock;
    }
    bound = w->bound_recipe ? &c->bound_plan : 0;
    need = live_needed(&c->inventory, bound, continuing_proof(&cmd, cp));
    if (c->target.family >= S2_9X && (input9x || c->inventory.input9x || need)) {
        if (input_gate(c, &cmd, &facts, confirmed, 0) != SP_OK) {
            facts.target_matches = 1;
            facts.recorded_drive = c->target.drive;
            facts.plan_admitted = 1;
            facts.keyboard_survives = facts.pointer_survives = 0;
            input_selection(&cmd, &facts, d);
            goto unlock;
        }
        if (cmd.continuation != S_NEW && selected == SJ_OK && w->command &&
            !strcmp(c->invocation, w->command) && !live_checked(c, bound, need) && io->bridge_live &&
            (probe_identity = c->inventory.live_identity) != 0) {
            /* The owed command is the caller's exact invocation. Keep it
             * through any failure after the bridge clears the workspace. */
            SContinuation owed_action = action_for(w);

            if (s2_bridge_run(io->bridge, &c->target, &c->bridge_report, &c->locked) == SP_OK) {
                memset(w, 0, sizeof(*w));
                if (sj_load(&c->journal, w, cp) != selected ||
                    !checkpoint_equal(cp, &c->selected) ||
                    s2_inventory(io, &c->target, &c->inventory) != SIO_OK)
                    c->locked = 0;
                else {
                    continuation_command(w, cp);
                    c->bridge_identity = probe_identity;
                }
            }
            if (!c->locked) {
                d->next_command.bytes = c->invocation;
                d->next_command.length = (unsigned)strlen(c->invocation);
                d->pending_action = owed_action;
                code = S_RESULT_PENDING;
                goto unlock;
            }
        }
        if (!bridge_current(c) || !live_checked(c, bound, need)) {
            c->live_unavailable = 1;
            if (facts.outage)
                input_notice(c, 1);
            if (cmd.continuation != S_NEW) {
                copy_owed_command(w, d);
                code = S_RESULT_PENDING;
            }
            goto unlock;
        }
    } else
        facts = c->inventory.facts;
    facts.target_matches = 1;
    facts.recorded_drive = c->target.drive;
    if (facts.competing_owner || facts.incomplete_stand_down) {
        code = S_RESULT_OWNER;
        goto unlock;
    }
    if (cmd.continuation == S_NEW) {
        copy_owed_command(w, d);
        if (status != SJ_UNUSED &&
            (status != SJ_OK || (cp->phase != SJ_IDLE && cp->phase != SJ_SETTLED) ||
             (cp->flags & SJ_TERMINAL) || w->command)) {
            code = S_RESULT_PENDING;
            goto unlock;
        }
        if (!recipe || recipe->follow_on ||
            recipe->generation != (status == SJ_UNUSED ? 1u : cp->generation + 1u) ||
            (paired && s2_pair(media, io, &c->pair) != SP_OK) ||
            s2_plan(&cmd, &c->inventory, media, recipe, &plan) != SP_OK ||
            !live_boot_programs(io, &plan.flat_boot) || !preflight(c, &plan))
            goto unlock;
        if (paired && !s2_equal(media->manifest->flat_provider.image_hash,
                                c->inventory.manifest->flat_provider.image_hash))
            goto unlock;
        if (c->target.family >= S2_9X)
            bind_facts(&plan, media, &c->inventory, paired);
        facts.plan_admitted = 1;
    } else {
        if ((status != SJ_OK && status != SJ_RESIDUE) ||
            (!w->bound_recipe && !(cp->flags & SJ_SECOND))) {
            code = status == SJ_UNUSED ? S_RESULT_REFUSED : S_RESULT_PENDING;
            goto unlock;
        }
        if (w->bound_recipe && cmd.continuation == S_RESUME && entry < S_ENTRY_9X_WIN &&
            ((c->target.family >= S2_9X && !c->inventory.manifest &&
              c->bound_plan.operation != S_UNINSTALL) ||
             (c->inventory.manifest &&
              c->inventory.manifest->i2c_binding == SP_I2C_FLAT_SUFFIX &&
              c->bound_plan.operation != S_UNINSTALL && !c->bound_plan.pair_image.length) ||
             s2_staged_pair(io, c->inventory.manifest, &c->bound_plan,
                            cp->generation, &c->pair) != SP_OK)) {
            copy_owed_command(w, d);
            code = S_RESULT_PENDING;
            goto unlock;
        }
        if (w->bound_recipe && !live_boot_programs(io, &c->bound_plan.flat_boot))
            goto unlock;
        facts.pending_action = action_for(w);
        if (w->command) {
            facts.next_command.bytes = w->command;
            facts.next_command.length = (unsigned)strlen(w->command);
            d->next_command = facts.next_command;
            d->pending_action = facts.pending_action;
        }
        if ((cmd.explicit_operation || entry == S_ENTRY_DOS_UNIN) &&
            (unsigned)cmd.operation + 1u != cp->operation)
            goto unlock;
        switch (cmd.continuation) {
        case S_RESUME: request = SJ_RESUME; break;
        case S_VERIFY: request = SJ_VERIFY; break;
        default: request = SJ_RECOVER; break;
        }
        if (!w->bound_recipe) {
            /* S1's terminal suffix can outlive the sealed recipe. It has
             * already authorized deletion; only S1 may finish that suffix.
             */
            if (request != SJ_RECOVER || cmd.flags || cmd.log.length ||
                cmd.i2c || cmd.smbus || cmd.pcireloc || cmd.dos ||
                cmd.device_tail.length)
                goto unlock;
        } else if (request == SJ_RECOVER) {
            if (cp->phase < SJ_APPLY ||
                (cp->phase > SJ_REVERSE &&
                 !(cp->phase == SJ_RESTORED ||
                   (cp->phase >= SJ_CLEANUP && cp->cursor == 0u) ||
                   (!w->bound_recipe->trial_command &&
                    (committed_cleanup(cp) ||
                     (cp->phase == SJ_SETTLED && !w->command))))) ||
                strcmp(c->invocation, w->bound_recipe->recover_command))
                goto unlock;
        } else if (request == SJ_VERIFY &&
                   (committed_cleanup(cp) ||
                    (cp->phase == SJ_SETTLED && cp->cursor == cp->count &&
                     !w->command)) &&
                   w->bound_recipe->trial_command &&
                   !strcmp(c->invocation, w->bound_recipe->trial_command)) {
            /* Resume durable verification cleanup on the same entry. */
        } else if ((request == SJ_VERIFY && facts.pending_action != S_VERIFY) ||
                   (request == SJ_RESUME && facts.pending_action != S_RESUME) ||
                   !w->command || strcmp(c->invocation, w->command)) {
            code = S_RESULT_PENDING;
            goto unlock;
        }
        if (request == SJ_RESUME && cp->phase == SJ_SETTLED && media && recipe) {
            if ((unsigned)cmd.operation + 1u != cp->operation)
                cmd.operation = (SOperation)(cp->operation - 1u);
            if (!w->bound_recipe || recipe->generation != cp->generation + 1u ||
                recipe->follow_on != (w->command == w->bound_recipe->menu_command ?
                                      SJ_MENU : SJ_GUARD))
                goto unlock;
            if (c->bound_plan.flat_boot.published &&
                (!c->inventory.dos || !c->inventory.dos->files ||
                 c->inventory.dos->files->drive != c->target.drive ||
                 !s2_boot_inputs_match(c->inventory.dos->files, &c->bound_plan.flat_boot)))
                goto unlock;
            paired = c->target.family >= S2_9X && cmd.operation != S_UNINSTALL &&
                     media->manifest && media->manifest->i2c_binding == SP_I2C_FLAT_SUFFIX;
            if (paired && (!c->inventory.input9x ||
                s2_pair(media, io, &c->pair) != SP_OK ||
                !s2_equal(media->manifest->flat_provider.image_hash,
                          c->inventory.manifest->flat_provider.image_hash)))
                goto unlock;
            status = s2_plan(&cmd, &c->inventory, media, recipe, &plan);
            if (status == SP_PREREQUISITE && recipe->follow_on == SJ_GUARD &&
                c->inventory.dos && c->inventory.dos->files &&
                c->inventory.dos->proof &&
                c->inventory.dos->files->follow_on == SJ_GUARD &&
                c->inventory.dos->files->committed_only &&
                (!s2_boot_cut(c->inventory.dos->files, c->inventory.dos->proof,
                              S2_BOOT_STARTUP_GAP, SJ_FORWARD) ||
                 !s2_boot_cut(c->inventory.dos->files, c->inventory.dos->proof,
                              S2_BOOT_STARTUP_GAP, SJ_INVERSE))) {
                /* S1 still owes SJ_KEEP against the exact bound parent. */
                c->retain_follow = 1;
            } else {
                if (status != SP_OK ||
                    !s2_boot_parent(&plan, &c->bound_plan) ||
                    (recipe->follow_on == SJ_GUARD &&
                     (!live_boot_file(c, plan.flat_boot.startup, &plan.flat_boot.config_before) ||
                      !live_boot_file(c, plan.flat_boot.original_name, &plan.flat_boot.original_startup))) ||
                    !preflight(c, &plan))
                    goto unlock;
                if (c->target.family >= S2_9X)
                    bind_facts(&plan, media, &c->inventory, paired);
                request = SJ_START;
            }
        }
        facts.plan_admitted = 1;
    }

    setup_select(&cmd, &facts, d);
    if (w->command) {
        d->next_command.bytes = w->command;
        d->next_command.length = (unsigned)strlen(w->command);
        d->pending_action = action_for(w);
    }
    code = d->result;
    if (code != S_RESULT_DONE)
        goto unlock;
    if (request == SJ_RESUME && entry < S_ENTRY_9X_WIN && w->bound_recipe &&
        cp->phase == SJ_APPLY && cp->cursor == 0u && (cp->flags & SJ_HANDOFF)) {
        unsigned i;

        for (i = 0; i < c->bound_plan.effect_count; ++i) {
            const SEffect *e = c->bound_plan.effects + i;

            if (e->rule.length == 13u && !memcmp(e->rule.bytes, "image-publish", 13u) &&
                (!c->io->image_cut ||
                 c->io->image_cut(c->io->ctx, &c->bound_plan, 0, SJ_FORWARD) != SIO_OK)) {
                code = S_RESULT_PENDING;
                goto unlock;
            }
        }
    }
    if (request == SJ_START) {
        unsigned i;
        int native = 0;

        if (!s2_image_sequence(&plan, recipe->generation)) {
            code = S_RESULT_REFUSED;
            goto unlock;
        }
        for (i = 0; i < plan.effect_count; ++i)
            if (native_bind_at(&plan, i))
                native = 1;
        if (native && (!io->install || !io->install->seal)) {
            code = S_RESULT_REFUSED;
            goto unlock;
        }
        if (plan.pair_image.length && io->stage) {
            int residue = io->stage->unreferenced ?
                          io->stage->unreferenced(io->stage->ctx, recipe->generation) :
                          SIO_UNREADABLE;

            if ((residue != SIO_MISSING &&
                 (residue != SIO_OK ||
                  s2_retire_generation(io->stage, recipe->generation) != SIO_OK)) ||
                s2_stage_media(io, media, &plan, recipe->generation, &c->pair) != SIO_OK) {
                input_message(io, s2_staging_residue);
                code = S_RESULT_PENDING;
                goto unlock;
            }
        }
        if (!c->staged_bytes ||
            s2_seal(&plan, &c->store, recipe) != SIO_OK ||
            recipe->length > c->staged_length) {
            code = S_RESULT_REFUSED;
            goto unlock;
        }
        memcpy(c->staged_bytes, c->store.bytes, (unsigned)recipe->length);
        if ((io->stage && plan.pair_image.length &&
             io->stage->edge(io->stage->ctx, S2_STAGE_SEAL, recipe->generation, &plan,
                             recipe) != SIO_OK) ||
            (native && io->install->seal(io->install->ctx, &plan, recipe, c->staged_bytes) != SIO_OK)) {
            code = S_RESULT_PENDING;
            goto unlock;
        }
        c->proposed = &plan;
    }
    if (cmd.log.length && (!io->open_log || io->open_log(io->ctx, cmd.log) != SIO_OK)) {
        code = S_RESULT_REFUSED;
        goto unlock;
    }
    if (request == SJ_START && status == SJ_UNUSED) {
        memset(cp, 0, sizeof(*cp));
        cp->target_length = target_length;
        memcpy(cp->target, c->identity, target_length);
        if (sj_save(&c->journal, w, 0, cp) != SJ_OK) {
            code = S_RESULT_PENDING;
            goto unlock;
        }
    }
    if (request == SJ_RESUME && cp->phase == SJ_APPLY && (cp->flags & SJ_HANDOFF) &&
        w->bound_recipe && native_bind_at(&c->bound_plan, cp->cursor)) {
        S2InstallDecision decision;

        code = S_RESULT_PENDING;
        if (entry != S_ENTRY_9X_WIN || !sj_peer_safe(w, cp))
            goto unlock;
        decision = s2_install(c, cp, w->command, 1);
        if (decision == S2_INSTALL_HOLD)
            goto unlock;
        c->install_proved = decision == S2_INSTALL_PROVED ? 1 : -1;
    }
    code = s2_execute(c, w, cp, recipe, request, result);
    if (io->install && entry == S_ENTRY_9X_WIN && code == S_RESULT_PENDING &&
        cp->phase == SJ_APPLY && (cp->flags & SJ_HANDOFF) &&
        !checkpoint_equal(cp, &c->selected) && native_bind_at(&c->bound_plan, cp->cursor)) {
        unsigned owed_length = w->command ? (unsigned)strlen(w->command) : 0;
        SContinuation owed_action = action_for(w);

        /* Reload can overwrite the recipe store that owns w->command. */
        if (owed_length)
            memcpy(c->raw, w->command, owed_length + 1u);
        c->selected = *cp;
        if (sj_load(&c->journal, w, cp) == SJ_OK &&
            checkpoint_equal(cp, &c->selected) && sj_peer_safe(w, cp))
            s2_install(c, cp, w->command, 0);
        else {
            *cp = c->selected;
            if (owed_length) {
                d->next_command.bytes = c->raw;
                d->next_command.length = owed_length;
                d->pending_action = owed_action;
            }
            goto unlock;
        }
    }
    continuation_command(w, cp);
    if (w->command) {
        d->next_command.bytes = w->command;
        d->next_command.length = (unsigned)strlen(w->command);
        d->pending_action = action_for(w);
    }
unlock:
    c->proposed = 0;
    io->unlock(io->ctx);
    c->locked = 0;
finish:
    if (c->live_unavailable)
        input_message(io, s2_live_unavailable);
    if (code == S_RESULT_REFUSED && facts.outage)
        input_notice(c, 1);
    result->code = (SResultCode)code;
    d->result = setup_result(result, 1u);
    return d->result;
}
