#include <string.h>
#include "fakes2.h"

static int edge(S2Fake *f)
{
    if (++f->edges == f->cut)
        f->dead = 1;
    return f->dead;
}

static int ended(S2Fake *f, int status)
{
    return edge(f) ? SIO_UNREADABLE : status;
}

static int resolve(void *opaque, const SCommand *c, S2Target *t)
{
    S2Fake *f = opaque;

    if (edge(f))
        return SIO_UNREADABLE;
    f->entry_id = c->entry;
    *t = f->target;
    if (f->foreign_alias || (c->boot_drive && c->boot_drive != t->drive) ||
        (c->windows.length && !s2_equal(c->windows, t->tree) &&
         !s2_equal(c->windows, s2_text("C:\\WIN~1"))))
        return ended(f, SIO_FOREIGN);
    if (f->locked) {
        switch (f->race) {
        case 1: t->volume = s2_text("OTHER"); break;
        case 2: t->hives = s2_text("OTHER"); break;
        case 3: t->profile = s2_text("OTHER"); break;
        case 4: t->tree = s2_text("C:\\OTHER"); break;
        case 5: t->worker[c->entry] = s2_text("C:\\OTHER.EXE"); break;
        case 6: t->mode = S_MODE_DOS; break;
        case 7: t->drive = 'D'; break;
        default: break;
        }
    }
    return ended(f, SIO_OK);
}

static int ended_owner(S2Fake *f, const S2Target *t)
{
    const unsigned char *bank, *selector;
    unsigned i, n;

    if (!f->owner_ended || f->entry_id >= S_ENTRY_9X_WIN)
        return 0;
    n = s2_target_key(t, f->target_key, sizeof(f->target_key));
    if (!n)
        return 0;
    for (i = 0; i < 2u; ++i) {
        bank = f->s1.durable.bank[i];
        selector = f->s1.durable.selector[i];
        if (f->s1.durable.size[i][0] == SJ_BANK_SIZE &&
            f->s1.durable.size[i][1] == SJ_SELECTOR_SIZE &&
            !memcmp(bank, "PSJR", 4) && !memcmp(selector, "PSJS", 4) &&
            bank[48] == (unsigned char)n && bank[49] == (unsigned char)(n >> 8) &&
            !memcmp(bank + 52, f->target_key, n))
            return 1;
    }
    return 0;
}

static int lock_target(void *opaque, const S2Target *t)
{
    S2Fake *f = opaque;
    int status = SIO_OK;

    if (edge(f))
        return SIO_UNREADABLE;
    ++f->locks;
    if (t->drive != f->target.drive || f->peer || f->locked || f->multitask ||
        f->bridge_lost || (f->stale && !ended_owner(f, t)))
        status = SIO_FOREIGN;
    else if (f->write_behind || f->invalidation_failed)
        status = SIO_UNREADABLE;
    status = ended(f, status);
    if (status == SIO_OK) {
        f->locked = 1;
        if (f->race_bank) {
            /* A competing process published or invalidated a selection
             * between the read-only snapshot and writer exclusion. */
            f->s1.durable.selector[f->race_bank - 1u][28] ^= 1u;
            f->s1.working = f->s1.durable;
        }
    }
    return status;
}

static void unlock(void *opaque)
{
    S2Fake *f = opaque;

    edge(f);
    f->locked = 0;
    edge(f);
}

static int snapshot(void *opaque, const S2Target *t, S2Inventory *inv)
{
    S2Fake *f = opaque;

    if (edge(f))
        return SIO_UNREADABLE;
    inv->target = *t;
    inv->manifest = &f->manifest;
    inv->observed.identity = s2_text("LOCAL");
    inv->observed.rights = s2_text("EXCLUSIVE");
    inv->observed.space = s2_text("RESERVED");
    inv->observed.filesystem = s2_text("FAT");
    inv->observed.boot = t->profile;
    inv->facts.keyboard_survives = inv->facts.pointer_survives = 1;
    inv->facts.eligible_dos_profile = 1;
    return ended(f, SIO_OK);
}

static int file_slot(const SObject *o)
{
    static const char *const names[] = {
        "CONFIG.SYS", "PLAT.VXD", "PLATDEV.INF", "FDCONFIG.SYS",
        "SYSTEM.DAT", "IO.SYS", "SETUP.EXE", "WIN.COM", "PLATTMP.BIN",
        "VMM32.VXD", "USER.DAT", "AUTOEXEC.BAT", "FDAUTO.BAT"
    };
    unsigned i;

    if (o->kind == SP_FLAT_ATTRS) {
        if (s2_equal(o->object, s2_text("IO.S2H")))
            return 5;
        if (s2_equal(o->object, s2_text("WIN.S2H")))
            return 7;
        if (s2_equal(o->object, s2_text("VMM32.S2H")))
            return 9;
    }
    if (s2_equal(o->object, s2_text("PLATUNIN.EXE")))
        return 2;
    if (s2_equal(o->object, s2_text("SYSTEM.INI")))
        return 0;
    if (o->kind == SP_9X_VALUE)
        return s2_equal(o->field, s2_text("Options")) ? 0 : 1;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (s2_equal(o->object, s2_text(names[i])))
            return (int)i;
    return -1;
}

static S2FakeObject *object(S2FakeDisk *d, const SObject *o)
{
    int i = file_slot(o);

    if (i < 0)
        return 0;
    if (o->kind == SP_FLAT_ATTRS && o->object.length >= 4u &&
        !memcmp(o->object.bytes + o->object.length - 4u, ".S2H", 4))
        return d->alias + i;
    return o->kind == SP_9X_VALUE ? d->registry + i : d->file + i;
}

static void value(const S2FakeObject *o, SKind kind, SState *s)
{
    memset(s, 0, sizeof(*s));
    s->presence = o->present ? SP_PRESENT : SP_ABSENT;
    if (o->present) {
        s->data.value.type = kind == SP_FLAT_ATTRS ? SP_DWORD : (SValueType)o->type;
        if (s->data.value.type == SP_DWORD || kind == SP_9X_HOLD || kind == SP_FAT_RENAME)
            s->data.value.dword = (SU32)o->attributes;
        if (s->data.value.type != SP_DWORD) {
            s->data.value.data.bytes = (const char *)o->bytes;
            s->data.value.data.length = o->length;
        }
    }
}

static SSpan owner_of(const S2FakeObject *o)
{
    SSpan owner;
    owner.bytes = o->owner;
    owner.length = o->owner_length;
    return owner;
}

static int boot_rule_slot(const S2Fake *f, const SObject *o)
{
    unsigned i;

    if (o->kind == SP_FAT_RENAME)
        for (i = 0; i < f->manifest.rule_count; ++i)
            if (s2_boot_move(f->manifest.rules + i) &&
                s2_object_equal(o, &f->manifest.rules[i].forward.object))
                return (int)i;
    return -1;
}

static int boot_alias_slot(const S2Fake *f, const SObject *o)
{
    unsigned i;

    if (o->kind == SP_FAT_RENAME)
        for (i = 0; i < F2_BOOT_ALIASES; ++i)
            if (f->durable.boot_names[i].length &&
                s2_equal(o->field, f->durable.boot_names[i]))
                return (int)i;
    return -1;
}

static int chain_shared(const S2FakeDisk *disk, const S2FakeObject *a,
                        const S2FakeObject *paired)
{
    unsigned i;

    if (!a->present || !a->cluster)
        return 0;
    for (i = 0; i < F2_OBJECTS; ++i) {
        if (a != disk->file + i && paired != disk->file + i &&
            disk->file[i].present && a->cluster == disk->file[i].cluster)
            return 1;
        if (a != disk->alias + i && disk->alias[i].present && a->cluster == disk->alias[i].cluster)
            return 1;
    }
    for (i = 0; i < F2_BOOT_ALIASES; ++i)
        if (a != disk->boot_alias + i && paired != disk->boot_alias + i &&
            disk->boot_alias[i].present &&
            a->cluster == disk->boot_alias[i].cluster)
            return 1;
    return 0;
}

static S2BootEndpoint boot_endpoint(const S2FakeDisk *disk, const S2FakeObject *a,
                                    const S2FakeObject *paired)
{
    S2BootEndpoint e;

    value(a, SP_FAT_RENAME, &e.state);
    e.owner = owner_of(a);
    e.cluster = a->cluster;
    e.chain_verified = !chain_shared(disk, a, paired);
    e.alias_conflict = a->orphan;
    return e;
}

static int query(void *opaque, const SObject *o, SObserved *s)
{
    S2Fake *f = opaque;
    S2FakeObject *a;
    int alias = boot_alias_slot(f, o), rule = boot_rule_slot(f, o);
    unsigned i;

    if (edge(f))
        return SIO_UNREADABLE;
    a = object(&f->working, o);
    if (!a && o->kind == SP_FLAT_FILE)
        for (i = 0; i < F2_BOOT_ALIASES; ++i)
            if (s2_equal(o->object, f->working.boot_names[i]))
                a = f->working.boot_alias + i;
    if (!a)
        return ended(f, SIO_FOREIGN);
    memset(s, 0, sizeof(*s));
    s->object = *o;
    value(a, o->kind, &s->current);
    s->owner = owner_of(a);
    if ((o->kind == SP_FAT_RENAME || o->kind == SP_9X_HOLD) && !a->present)
        s->owner = owner_of(f->working.alias + file_slot(o));
    s->first_original = s2_text("ABSENT");
    s->pre_run = s2_text("ABSENT");
    if (alias >= 0) {
        if (!a->present)
            s->owner = owner_of(f->working.boot_alias + alias);
    }
    if (rule >= 0) {
        s->first_original = f->manifest.rules[rule].first_original;
        s->pre_run = f->manifest.rules[rule].pre_run;
    }
    s->other_references = o->kind == SP_9X_VALUE ? f->shared_child :
                          (f->shared_slot && f->shared_slot == (unsigned)(file_slot(o) + 1)) ||
                          (o->kind == SP_FLAT_FILE && chain_shared(&f->working, a, NULL));
    return ended(f, SIO_OK);
}

static int read_at(void *opaque, const SObject *o, SJWord at, void *buf, unsigned n)
{
    S2Fake *f = opaque;
    S2FakeObject *a;

    if (edge(f))
        return SIO_UNREADABLE;
    a = object(&f->working, o);
    if (!a || !a->present)
        return ended(f, SIO_MISSING);
    if (at > a->length || n > a->length - at ||
        (f->fault == F_SHORT && f->fault_edge == f->edges))
        return ended(f, SIO_SHORT);
    memcpy(buf, a->bytes + (unsigned)at, n);
    return ended(f, SIO_OK);
}

static int enumerate(void *opaque, SScope scope, unsigned index, SObserved *s)
{
    S2Fake *f = opaque;

    if (index >= f->manifest.rule_count)
        return SIO_MISSING;
    if (scope != f->manifest.rules[index].forward.object.scope)
        return SIO_FOREIGN;
    return query(f, &f->manifest.rules[index].forward.object, s);
}

/* The deferred worker fixture models an external boot action independently
 * of the Setup-owned native-bind route. */
static const SEffect *worker_effect(const S2Fake *f, const SEffect *e, SEffect *copy)
{
    if (!f->deferred_child || e->forward.object.kind != SP_FLAT_FILE ||
        !s2_equal(e->forward.object.object, s2_text("PLATUNIN.EXE")))
        return e;
    *copy = *e;
    copy->forward.object.kind = copy->inverse.object.kind = SP_9X_BIND;
    copy->children = f->deferred_child;
    copy->inverse_children = f->deferred_inverse;
    copy->child_count = copy->inverse_child_count = 1;
    return copy;
}

static int durable(void *opaque, const SEffect *e, SObservation *o)
{
    S2Fake *f = opaque;
    SEffect worker;
    const SObject *id = &worker_effect(f, e, &worker)->forward.object;
    S2FakeObject *a, *alias;
    SState s;
    S2BootEndpoint current, sibling, saved;
    int boot_slot = boot_alias_slot(f, id);
    unsigned i;
    int before, after, parent_valid, child_before, child_after, release;

    if (id == &worker.forward.object)
        e = &worker;
    if (edge(f))
        return SIO_UNREADABLE;
    o->reference = (SJWord)(file_slot(id) + 1);
    o->state = SJ_FOREIGN;
    if (e == &worker && (f->shared_child || (f->working.registry[0].present &&
        !s2_equal(owner_of(f->working.registry), e->owner_after))))
        return ended(f, SIO_OK);
    a = object(&f->durable, id);
    if (!a || a->orphan || f->invalidation_failed)
        return ended(f, SIO_OK);
    if (id->kind != SP_9X_VALUE && a->present && a->cluster)
        for (i = 0; i < F2_OBJECTS; ++i)
            if (a != f->durable.file + i && f->durable.file[i].present &&
                a->cluster == f->durable.file[i].cluster)
                return ended(f, SIO_OK);
    if (boot_slot >= 0) {
        alias = f->durable.boot_alias + boot_slot;
        current = boot_endpoint(&f->durable, a, alias);
        sibling = boot_endpoint(&f->durable, alias, a);
        saved = boot_endpoint(&f->durable, f->boot_saved + boot_slot, NULL);
        o->state = s2_boot_endpoints(e, &current, &sibling, &saved);
        return ended(f, SIO_OK);
    }
    value(a, id->kind, &s);
    if (id->kind == SP_FAT_RENAME || id->kind == SP_9X_HOLD) {
        alias = f->durable.alias + file_slot(id);
        if (alias->orphan || a->present == alias->present)
            return ended(f, SIO_OK);
        release = e->forward.before.presence == SP_ABSENT;
        if (alias->present) {
            value(alias, id->kind, &s);
            if (s2_state_equal(&s, release ? &e->forward.after : &e->forward.before) &&
                s2_equal(owner_of(alias), release ? e->owner_before : e->owner_after))
                o->state = release ? SJ_BEFORE : SJ_AFTER;
        } else if (s2_state_equal(&s, release ? &e->forward.after : &e->forward.before) &&
                   s2_equal(owner_of(a), release ? e->owner_after : e->owner_before))
            o->state = release ? SJ_AFTER : SJ_BEFORE;
        return ended(f, SIO_OK);
    }
    before = s2_state_equal(&s, &e->forward.before) &&
             s2_equal(owner_of(a), e->owner_before);
    after = s2_state_equal(&s, &e->forward.after) &&
            s2_equal(owner_of(a), e->owner_after);
    parent_valid = before || after;
    for (i = 0; i < e->child_count; ++i) {
        a = object(&f->durable, &e->children[i].object);
        if (!a || a->orphan)
            return ended(f, SIO_OK);
        value(a, id->kind, &s);
        child_before = s2_state_equal(&s, &e->children[i].before) &&
                       s2_equal(owner_of(a), e->children[i].before.presence == SP_ABSENT ?
                                s2_text("") : e->owner_before);
        child_after = s2_state_equal(&s, &e->children[i].after) &&
                      s2_equal(owner_of(a), e->children[i].after.presence == SP_ABSENT ?
                               s2_text("") : e->owner_after);
        if (!child_before && !child_after)
            return ended(f, SIO_OK);
        before &= child_before;
        after &= child_after;
    }
    if (before)
        o->state = SJ_BEFORE;
    if (after)
        o->state = SJ_AFTER;
    if (id->kind == SP_9X_BIND &&
        ((parent_valid && !before && !after) ||
         (parent_valid && !after && f->durable.queued == 1u)))
        o->state = SJ_INCOMPLETE;
    return ended(f, SIO_OK);
}

static void set_object(S2FakeObject *a, const SState *s, SSpan owner, int slot)
{
    memset(a, 0, sizeof(*a));
    if (owner.length)
        memcpy(a->owner, owner.bytes, owner.length);
    a->owner_length = owner.length;
    if (s->presence == SP_PRESENT) {
        a->present = 1;
        a->cluster = (SJWord)(slot + 2);
        a->type = s->data.value.type;
        a->attributes = s->data.value.dword;
        a->length = s->data.value.data.length;
        if (a->length)
            memcpy(a->bytes, s->data.value.data.bytes, a->length);
    }
}

static int change(void *opaque, const SEffect *e, SJDirection dir)
{
    S2Fake *f = opaque;
    SEffect worker;
    const SEffect *operation = worker_effect(f, e, &worker);
    const SChange *c = dir == SJ_INVERSE ? &operation->inverse : &operation->forward;
    const SChange *child;
    S2FakeObject *a;
    unsigned i;
    int slot = file_slot(&c->object);

    if (edge(f) || !f->locked)
        return SIO_UNREADABLE;
    a = object(&f->working, &c->object);
    if (!a || c->after.data.value.data.length > F2_BYTES ||
        e->owner_before.length > sizeof(a->owner) ||
        e->owner_after.length > sizeof(a->owner))
        return ended(f, SIO_FOREIGN);
    e = operation;
    ++f->changes;
    if (c->object.kind == SP_9X_BIND) {
        f->working.queued = dir == SJ_INVERSE ? 0u : 1u;
        if (dir == SJ_FORWARD) {
            if (edge(f))
                return SIO_UNREADABLE;
            f->durable.queued = f->working.queued;
            return ended(f, SIO_SHORT);
        }
        for (i = 0; i < e->inverse_child_count; ++i) {
            child = e->inverse_children + i;
            if (edge(f))
                return SIO_UNREADABLE;
            set_object(object(&f->working, &child->object), &child->after,
                       child->after.presence == SP_ABSENT ? s2_text("") : e->owner_before,
                       file_slot(&child->object));
        }
    }
    set_object(a, &c->after, dir == SJ_INVERSE ? e->owner_before : e->owner_after,
               file_slot(&c->object));
    if (f->fault == F_PREFIX && f->fault_edge == f->edges) {
        S2FakeObject *d = object(&f->durable, &c->object);
        d->length = a->length / 2u;
        memcpy(d->bytes, a->bytes, d->length);
        f->dead = 1;
    }
    if (slot == 0)
        f->working.boot = dir != SJ_INVERSE;
    return ended(f, SIO_OK);
}

static int flush(void *opaque, const SEffect *e, SJDirection dir)
{
    S2Fake *f = opaque;
    SEffect worker;
    const SEffect *operation = worker_effect(f, e, &worker);
    const SObject *o = &operation->forward.object;
    S2FakeObject *a, *b;
    const SObject *id;
    unsigned i;
    int boot_slot = boot_alias_slot(f, o);

    (void)dir;
    e = operation;
    if (edge(f) || !f->locked || f->invalidation_failed)
        return SIO_UNREADABLE;
    f->flush_edge = f->edges;
    a = object(&f->durable, o);
    b = object(&f->working, o);
    if (!a || !b)
        return ended(f, SIO_FOREIGN);
    if (!f->write_behind && !(f->fault == F_DROP && f->fault_edge == f->edges)) {
        if (o->kind == SP_FAT_RENAME || o->kind == SP_9X_HOLD) {
            i = (unsigned)file_slot(o);
            if (boot_slot >= 0 && f->fault == F_MIXED && f->fault_edge == f->edges) {
                *a = *b;
                f->dead = 1;
                return SIO_UNREADABLE;
            }
            if (boot_slot >= 0)
                f->durable.boot_alias[boot_slot] = f->working.boot_alias[boot_slot];
            else
                f->durable.alias[i] = f->working.alias[i];
            if (f->fault == F_PREFIX && f->fault_edge == f->edges) {
                f->dead = 1;
                return SIO_UNREADABLE;
            }
        }
        *a = *b;
        if (file_slot(o) == 0)
            f->durable.boot = f->working.boot;
        if (o->kind == SP_9X_BIND)
            f->durable.queued = f->working.queued;
        for (i = 0; i < e->child_count; ++i) {
            id = &e->children[i].object;
            *object(&f->durable, id) = *object(&f->working, id);
            if (edge(f))
                return SIO_UNREADABLE;
        }
    }
    return ended(f, SIO_OK);
}

static int rename_object(void *opaque, const SEffect *e, SJDirection dir)
{
    S2Fake *f = opaque;
    const SObject *o = &e->forward.object;
    S2FakeObject *source, *destination, *alias;
    SSpan owner;
    int slot = file_slot(o), boot_slot = boot_alias_slot(f, o);

    const SChange *step = dir == SJ_INVERSE ? &e->inverse : &e->forward;

    if (o->kind != SP_FAT_RENAME && o->kind != SP_9X_HOLD)
        return change(opaque, e, dir);
    if (edge(f) || !f->locked || slot < 0)
        return SIO_UNREADABLE;
    alias = boot_slot >= 0 ? f->working.boot_alias + boot_slot : f->working.alias + slot;
    source = step->before.presence == SP_ABSENT ? alias : f->working.file + slot;
    destination = step->before.presence == SP_ABSENT ? f->working.file + slot : alias;
    owner = dir == SJ_INVERSE ? e->owner_before : e->owner_after;
    if (boot_slot >= 0 && !source->present && !destination->present &&
        !source->orphan && !destination->orphan) {
        S2BootEndpoint empty = boot_endpoint(&f->durable, source, NULL);
        S2BootEndpoint saved = boot_endpoint(&f->durable, f->boot_saved + boot_slot, NULL);
        if (s2_boot_endpoints(e, &empty, &empty, &saved) == SJ_INCOMPLETE)
            *source = f->boot_saved[boot_slot];
    }
    if (!source->present || source->orphan || destination->present ||
        destination->orphan || owner.length > sizeof(source->owner))
        return ended(f, SIO_FOREIGN);
    if (boot_slot >= 0 && dir <= SJ_INVERSE)
        f->boot_rename_edges[boot_slot][dir] = f->edges;
    *destination = *source;
    destination->owner_length = owner.length;
    if (owner.length)
        memcpy(destination->owner, owner.bytes, owner.length);
    memset(source, 0, sizeof(*source));
    ++f->changes;
    return ended(f, SIO_OK);
}

static int set_attrs(void *opaque, const SEffect *e, SJDirection dir)
{
    S2Fake *f = opaque;
    const SChange *step = dir == SJ_INVERSE ? &e->inverse : &e->forward;
    S2FakeObject *file = object(&f->working, &step->object);

    if (edge(f) || !f->locked || !file || !file->present)
        return SIO_UNREADABLE;
    file->attributes = step->after.data.value.dword;
    ++f->changes;
    return ended(f, SIO_OK);
}

static int stage_flag(S2Fake *f, unsigned *working, unsigned *stable)
{
    if (edge(f))
        return 0;
    *working = 1;
    if (edge(f) || f->write_behind)
        return 0;
    *stable = *working;
    return !edge(f);
}

static S2FakeRecipe *recipe_slot(S2FakeDisk *, SJWord);

static int observe(void *opaque, SJGate gate, const SCheckpoint *cp,
                   const SRecipe *r, SEvidence *e)
{
    S2Fake *f = opaque;
    unsigned i;

    if (edge(f) || !f->locked)
        return SIO_UNREADABLE;
    e->reference = 1;
    e->proof = SJ_PROVED;
    switch (gate) {
    case SJ_STAGE:
        if ((f->media_lost && !f->durable.staged) ||
            !stage_flag(f, &f->working.staged, &f->durable.staged) ||
            !stage_flag(f, &f->working.worker, &f->durable.worker) ||
            !stage_flag(f, &f->working.original, &f->durable.original))
            return ended(f, SIO_UNREADABLE);
        if (r->cleanup_count && !recipe_slot(&f->durable, r->generation)) {
            const SEffect *cleanup = f->manifest.rules + 4;
            set_object(&f->working.file[8], &cleanup->forward.before,
                       cleanup->owner_before, 8);
            if (edge(f))
                return SIO_UNREADABLE;
            f->durable.file[8] = f->working.file[8];
        }
        ++f->starts;
        break;
    case SJ_DEFERRED:
        e->proof = f->durable.queued == 2u && f->durable.redetected ?
                   SJ_PROVED : SJ_OWED;
        if (f->target.family == S2_MIXED && cp->cursor == 0u)
            e->proof = f->maintenance_boot ? SJ_PROVED : SJ_OWED;
        if (e->proof == SJ_OWED)
            for (i = 0; i < r->apply_command_count; ++i)
                if (r->handoff_cursors[i] == cp->cursor)
                    e->command = r->apply_commands[i];
        break;
    case SJ_LIVE:
        e->proof = f->live;
        if (e->proof == SJ_OWED)
            e->command = r->trial_command;
        break;
    case SJ_RESTORED_LIVE:
        e->proof = f->restored;
        break;
    case SJ_FOLLOW:
        ++f->follow_checks;
        break;
    case SJ_KEEP:
        if (f->retain_boot) {
            const SEffect *keep = f->manifest.rules;
            const S2FakeObject *a = object(&f->durable, &keep->forward.object);
            SState guard;

            e->retained = f->retain_boot;
            e->proof = SJ_BLOCKED;
            if (a) {
                value(a, keep->forward.object.kind, &guard);
                if (s2_state_equal(&guard, &keep->forward.before) &&
                    s2_equal(owner_of(a), keep->owner_before))
                    e->proof = SJ_PROVED;
            }
        }
        break;
    case SJ_RETIRE:
        e->proof = SJ_BLOCKED;
        break;
    default:
        break;
    }
    return ended(f, SIO_OK);
}

static S2FakeRecipe *recipe_slot(S2FakeDisk *disk, SJWord generation)
{
    unsigned i;

    for (i = 0; i < F2_RECIPES; ++i)
        if (disk->recipe[i].length &&
            (!generation || disk->recipe[i].generation == generation))
            return disk->recipe + i;
    return 0;
}

static int publish(void *opaque, SJWord generation, const void *bytes, unsigned n)
{
    S2Fake *f = opaque;
    S2FakeRecipe *record;
    unsigned i;

    if (edge(f) || !f->locked || !generation || n > F2_RECIPE)
        return SIO_UNREADABLE;
    record = recipe_slot(&f->durable, generation);
    if (record)
        return ended(f, record->length == n &&
                     !memcmp(record->bytes, bytes, n) ? SIO_OK : SIO_FOREIGN);
    for (i = 0; i < F2_RECIPES; ++i)
        if (!f->durable.recipe[i].length)
            break;
    if (i == F2_RECIPES)
        return ended(f, SIO_FOREIGN);
    record = f->working.recipe + i;
    memcpy(record->bytes, bytes, n);
    record->length = n;
    record->generation = generation;
    if (edge(f) || f->write_behind)
        return SIO_UNREADABLE;
    f->durable.recipe[i] = *record;
    return ended(f, SIO_OK);
}

static int recipe_size(void *opaque, SJObject object_id, SJWord id, SJWord *size)
{
    S2Fake *f = opaque;
    S2FakeRecipe *record;

    if (object_id != SJ_RECIPE)
        return f->backend.size(opaque, object_id, id, size);
    if (edge(f))
        return SIO_UNREADABLE;
    record = recipe_slot(&f->durable, id);
    *size = record ? record->length : 0;
    return ended(f, record ? SIO_OK : SIO_MISSING);
}

static int recipe_read(void *opaque, SJObject o, SJWord id, SJWord at, void *buf,
                       unsigned n)
{
    S2Fake *f = opaque;
    S2FakeRecipe *record;

    if (o != SJ_RECIPE)
        return f->backend.read(opaque, o, id, at, buf, n);
    if (edge(f))
        return SIO_UNREADABLE;
    record = recipe_slot(&f->durable, id);
    if (!record)
        return ended(f, SIO_MISSING);
    if (at > record->length || n > record->length - at)
        return ended(f, SIO_SHORT);
    if (f->fault == F_SHORT && f->fault_edge == f->edges)
        return ended(f, SIO_SHORT);
    memcpy(buf, record->bytes + (unsigned)at, n);
    return ended(f, SIO_OK);
}

static int remove_object(void *opaque, SJObject o, SJWord id)
{
    S2Fake *f = opaque;
    S2FakeRecipe *record;

    if (o != SJ_RECIPE)
        return f->backend.remove(opaque, o, id);
    if (edge(f))
        return SIO_UNREADABLE;
    record = recipe_slot(&f->working, id);
    if (!record)
        return ended(f, SIO_MISSING);
    record->length = 0;
    return ended(f, SIO_OK);
}

static int namespace_barrier(void *opaque)
{
    S2Fake *f = opaque;
    int status = f->backend.namespace_barrier(opaque);
    unsigned i;

    if (status == SIO_OK)
        for (i = 0; i < F2_RECIPES; ++i)
            if (!f->working.recipe[i].length)
                f->durable.recipe[i].length = 0;
    return status;
}

static int references(void *opaque, const SPlan *p, const SRecipe *r)
{
    S2Fake *f = opaque;

    S2FakeRecipe *parent = r->parent_generation ?
                           recipe_slot(&f->durable, r->parent_generation) : 0;
    int ancestry = !r->parent_generation ||
                   (parent && parent->length == r->parent_length &&
                    sj_crc32(0, parent->bytes, parent->length) == r->parent_crc &&
                    recipe_slot(&f->durable, r->pre_run_generation));

    if (edge(f))
        return SIO_UNREADABLE;
    return ended(f, f->durable.worker && f->durable.original && f->durable.staged &&
                 ancestry && s2_equal(p->manifest, f->manifest.identity) ?
                 SIO_OK : SIO_FOREIGN);
}

static int log_open(void *opaque, SSpan path)
{
    S2Fake *f = opaque;

    if (edge(f) || !f->locked || !s2_equal(path, s2_text("log.txt")))
        return SIO_FOREIGN;
    ++f->logs;
    return ended(f, SIO_OK);
}

static int entry(void *opaque, SEntry entry_id, SSpan name, SContinuation action)
{
    S2Fake *f = opaque;

    if (edge(f))
        return SIO_UNREADABLE;
    if (action == S_NEW && entry_id == S_ENTRY_9X_WIN && !f->media_lost &&
        s2_equal(name, s2_text("A:\\SETUP.EXE")))
        return ended(f, SIO_OK);
    return ended(f, s2_equal(f->target.worker[entry_id], name) ? SIO_OK : SIO_FOREIGN);
}

static int boot_staged(void *opaque, const SEffect *e)
{
    S2Fake *f = opaque;
    S2BootEndpoint empty, sibling;
    int slot = boot_alias_slot(f, &e->forward.object);

    if (edge(f) || slot < 0)
        return SIO_UNREADABLE;
    memset(&empty, 0, sizeof(empty));
    sibling = boot_endpoint(&f->durable, f->durable.boot_alias + slot, NULL);
    return ended(f, s2_boot_endpoints(e, &empty, &sibling, NULL) == SJ_BEFORE ?
                 SIO_OK : SIO_FOREIGN);
}

void s2_fake_boot_files(S2Fake *f, const S2BootFiles *files)
{
    unsigned i, alias;
    int live;
    const SEffect *e;

    f->manifest.rules = files->effects;
    f->manifest.rule_count = files->count;
    for (i = 0; i < files->count; ++i) {
        e = files->effects + i;
        live = file_slot(&e->forward.object);
        for (alias = 0; alias < F2_BOOT_ALIASES; ++alias)
            if (!f->durable.boot_names[alias].length)
                break;
        if (live < 0 || alias == F2_BOOT_ALIASES)
            continue;
        f->durable.boot_names[alias] = e->forward.object.field;
        if (e->forward.before.presence == SP_PRESENT) {
            if (!files->follow_on)
                set_object(f->durable.file + live, &e->forward.before, e->owner_before, live);
            f->boot_saved[alias] = f->durable.file[live];
        } else {
            set_object(f->durable.boot_alias + alias, &e->forward.after, e->owner_before,
                       F2_OBJECTS + (int)alias);
            f->boot_saved[alias] = f->durable.boot_alias[alias];
        }
    }
    f->working = f->durable;
}

void s2_fake_init(S2Fake *f, S2IO *io, SIO *j)
{
    memset(f, 0, sizeof(*f));
    memset(io, 0, sizeof(*io));
    fake_init(&f->s1, &f->backend);
    *j = f->backend;
    j->size = recipe_size;
    j->read = recipe_read;
    j->remove = remove_object;
    j->namespace_barrier = namespace_barrier;
    s2_fixture_target(&f->target);
    f->manifest.identity = s2_text("PACKAGE");
    f->manifest.source = s2_text("MEDIA");
    f->live = SJ_PROVED;
    io->ctx = f;
    io->journal = j;
    io->resolve = resolve;
    io->lock = lock_target;
    io->unlock = unlock;
    io->snapshot = snapshot;
    io->query = query;
    io->read_at = read_at;
    io->enumerate = enumerate;
    io->read_durable = durable;
    io->replace = change;
    io->rename = rename_object;
    io->set_attrs = set_attrs;
    io->defer = change;
    io->set_value = change;
    io->flush = flush;
    io->observe = observe;
    io->publish = publish;
    io->references = references;
    io->boot_staged = boot_staged;
    io->open_log = log_open;
    io->entry = entry;
}

void s2_fake_crash(S2Fake *f)
{
    fake_crash(&f->s1);
    f->working = f->durable;
    f->locked = f->cut = f->dead = f->edges = f->fault_edge = 0;
    f->fault = F_NORMAL;
}

int s2_fake_boot(S2Fake *f)
{
    SEffect worker;
    const SEffect *e = worker_effect(f, f->manifest.rules + 3, &worker);
    const SChange *child;
    S2FakeObject *a;
    unsigned i;

    if (edge(f) || f->locked || !f->durable.boot || !f->durable.queued ||
        !f->durable.file[5].present || !f->durable.file[7].present ||
        !f->durable.file[9].present)
        return SIO_FOREIGN;
    f->working.booted = f->durable.booted = 1;
    if (edge(f))
        return SIO_UNREADABLE;
    f->working.queued = f->durable.queued = 2;
    if (edge(f))
        return SIO_UNREADABLE;
    set_object(&f->working.file[2], &e->forward.after, e->owner_after, 2);
    if (edge(f))
        return SIO_UNREADABLE;
    f->durable.file[2] = f->working.file[2];
    for (i = 0; i < e->child_count; ++i) {
        child = e->children + i;
        if (edge(f))
            return SIO_UNREADABLE;
        a = object(&f->working, &child->object);
        set_object(a, &child->after,
                   child->after.presence == SP_ABSENT ? s2_text("") : e->owner_after,
                   file_slot(&child->object));
        if (edge(f))
            return SIO_UNREADABLE;
        *object(&f->durable, &child->object) = *a;
    }
    f->working.redetected = f->durable.redetected = 1;
    return ended(f, SIO_OK);
}
