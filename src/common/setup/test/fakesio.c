#include <stdlib.h>
#include <string.h>
#include "fakesio.h"

const unsigned char fake_target[] = "C:\\WINDOWS";

static int edge(FakeSIO *f)
{
    if (++f->edges == f->cut)
        f->dead = 1;
    return f->dead;
}

static int recipe_index(const FakeSIO *f, SJWord id)
{
    unsigned i;

    for (i = 0; i < FAKE_RECIPES; ++i)
        if (id && f->recipe[i].generation == id)
            return (int)i;
    return -1;
}

static unsigned file_index(SJObject object)
{
    return object == SJ_SELECTOR;
}

static unsigned char *file_bytes(FakeDisk *disk, SJObject object,
                                 unsigned slot)
{
    if (object == SJ_BANK)
        return disk->bank[slot];
    return disk->selector[slot];
}

static int raw_size(FakeSIO *f, SJObject object, SJWord id, SJWord *size)
{
    int i;

    *size = 0;
    if (object == SJ_RECIPE) {
        if (!id)
            return f->durable.recipes ? SIO_OK : SIO_MISSING;
        i = recipe_index(f, id);
        if (i < 0 || !(f->durable.recipes & (1U << i)))
            return SIO_MISSING;
        *size = f->recipe[i].length;
        return SIO_OK;
    }
    if (f->bad_dir[id])
        return SIO_FOREIGN;
    if (!f->durable.dir[id])
        return SIO_MISSING;
    if (object == SJ_DIR)
        return f->durable.dir[id] == 1U ? SIO_OK : SIO_SHORT;
    if (f->denied[id][file_index(object)])
        return SIO_FOREIGN;
    *size = f->durable.size[id][file_index(object)];
    return *size ? SIO_OK : SIO_MISSING;
}

static int f_size(void *ctx, SJObject object, SJWord id, SJWord *size)
{
    FakeSIO *f = ctx;
    int status;

    if (edge(f))
        return SIO_UNREADABLE;
    status = raw_size(f, object, id, size);
    return edge(f) ? SIO_UNREADABLE : status;
}

static int f_read(void *ctx, SJObject object, SJWord id, SJWord offset,
                  void *buffer, unsigned length)
{
    FakeSIO *f = ctx;
    SJWord size;
    int status;
    if (edge(f))
        return SIO_UNREADABLE;
    status = raw_size(f, object, id, &size);
    if (object == SJ_BANK && !offset)
        f->bank_read_edge[id] = f->edges;
    if (status == SIO_OK) {
        if (object != SJ_RECIPE && f->unreadable[id][file_index(object)])
            status = SIO_UNREADABLE;
        else if (offset > size || length > size - offset ||
                 (f->fault == F_SHORT && f->edges == f->fault_edge))
            status = SIO_SHORT;
        else if (object == SJ_RECIPE) {
            unsigned capacity = sizeof(f->recipe_bytes[0]);
            int index = recipe_index(f, id);

            if (index < 0)
                status = SIO_MISSING;
            else if (offset > capacity || length > capacity - offset)
                status = SIO_SHORT;
            else
                memcpy(buffer, f->recipe_bytes[index] +
                       (unsigned)offset, length);
        } else
            memcpy(buffer, file_bytes(&f->durable, object, (unsigned)id) +
                   (unsigned)offset, length);
    }
    return edge(f) ? SIO_UNREADABLE : status;
}

static int f_write(void *ctx, SJObject object, SJWord id, SJWord offset,
                   const void *buffer, unsigned length)
{
    FakeSIO *f = ctx;
    unsigned char *destination;
    unsigned slot = (unsigned)id;
    unsigned i, size = f->working.size[slot][file_index(object)];
    const unsigned char *source = buffer;

    if (edge(f))
        return SIO_UNREADABLE;
    if (!f->working.dir[slot] || offset || length != size)
        return SIO_FOREIGN;
    ++f->writes;
    if (object == SJ_BANK) {
        f->bank_edge = f->edges;
        if (!f->first_bank_edge) {
            f->first_bank_edge = f->edges;
            f->first_bank_sequence = (SJWord)source[12] |
                ((SJWord)source[13] << 8) | ((SJWord)source[14] << 16) |
                ((SJWord)source[15] << 24);
        }
    } else {
        f->selector_edge = f->edges;
        if (!f->first_selector_edge)
            f->first_selector_edge = f->edges;
    }
    destination = file_bytes(&f->working, object, slot);
    if (f->edges == f->fault_edge &&
        (f->fault == F_PREFIX || f->fault == F_MIXED ||
         f->fault == F_DIR_TEAR)) {
        if (f->fault == F_DIR_TEAR) {
            f->durable.dir[slot] = 0;
            memset(f->durable.size[slot], 0, sizeof(f->durable.size[slot]));
        } else {
            for (i = 0; i < length; ++i)
                if (f->fault == F_PREFIX ? i < 14U : i % 2U == 0)
                    file_bytes(&f->durable, object, slot)[i] =
                        ((const unsigned char *)buffer)[i];
        }
        f->dead = 1;
        return SIO_UNREADABLE;
    }
    memcpy(destination, buffer, length);
    if (f->heal_write)
        f->unreadable[slot][file_index(object)] = 0;
    return edge(f) ? SIO_UNREADABLE : SIO_OK;
}

static int f_barrier(void *ctx, SJObject object, SJWord id)
{
    FakeSIO *f = ctx;
    unsigned slot = (unsigned)id;

    if (edge(f))
        return SIO_UNREADABLE;
    if (object == SJ_BANK)
        f->bank_barrier = f->edges;
    else
        f->selector_barrier = f->edges;
    if (f->fault != F_DROP || f->edges != f->fault_edge)
        memcpy(file_bytes(&f->durable, object, slot),
               file_bytes(&f->working, object, slot),
               f->working.size[slot][file_index(object)]);
    return edge(f) ? SIO_UNREADABLE : SIO_OK;
}

static int f_namespace(void *ctx)
{
    FakeSIO *f = ctx;

    if (edge(f))
        return SIO_UNREADABLE;
    f->namespace_edge = f->edges;
    if (f->fault != F_DROP || f->edges != f->fault_edge) {
        memcpy(f->durable.dir, f->working.dir, sizeof(f->durable.dir));
        memcpy(f->durable.size, f->working.size, sizeof(f->durable.size));
        f->durable.recipes = f->working.recipes;
    }
    return edge(f) ? SIO_UNREADABLE : SIO_OK;
}

static int f_dir(void *ctx, unsigned slot)
{
    FakeSIO *f = ctx;

    if (edge(f) || f->bad_dir[slot])
        return SIO_UNREADABLE;
    ++f->ensures;
    f->dir_edge = f->edges;
    if (f->fault == F_PREFIX && f->edges == f->fault_edge) {
        f->durable.dir[slot] = 2;
        f->dead = 1;
        return SIO_UNREADABLE;
    }
    if (!f->working.dir[slot])
        ++f->namespace_changes;
    f->working.dir[slot] = 1;
    return edge(f) ? SIO_UNREADABLE : SIO_OK;
}

static int f_ensure(void *ctx, unsigned slot, SJObject object, unsigned length)
{
    FakeSIO *f = ctx;
    unsigned index = file_index(object);
    unsigned prior = f->working.size[slot][index];

    if (edge(f) || !f->working.dir[slot] || f->denied[slot][index])
        return SIO_UNREADABLE;
    ++f->ensures;
    f->ensure_edge = f->edges;
    if (f->fault == F_PREFIX && f->edges == f->fault_edge) {
        f->durable.size[slot][index] = length / 2U;
        f->dead = 1;
        return SIO_UNREADABLE;
    }
    if (prior < length)
        memset(file_bytes(&f->working, object, slot) + prior, 0,
               length - prior);
    f->working.size[slot][index] = length;
    return edge(f) ? SIO_UNREADABLE : SIO_OK;
}

static int f_remove(void *ctx, SJObject object, SJWord id)
{
    FakeSIO *f = ctx;
    int i;

    if (edge(f))
        return SIO_UNREADABLE;
    if (f->deletes < 5U) {
        f->deletion[f->deletes] = object;
        f->deletion_id[f->deletes] = id;
    }
    ++f->deletes;
    if (object == SJ_RECIPE) {
        i = recipe_index(f, id);
        if (i < 0)
            return SIO_FOREIGN;
        f->working.recipes &= ~(1U << i);
    } else {
        f->working.size[id][file_index(object)] = 0;
    }
    return edge(f) ? SIO_UNREADABLE : SIO_OK;
}

static int f_bind(void *ctx, const SCheckpoint *cp, const SRecipe **recipe)
{
    FakeSIO *f = ctx;
    int i = recipe_index(f, cp->generation);
    int parent;

    if (edge(f) || i < 0)
        return SIO_UNREADABLE;
    *recipe = &f->recipe[i];
    if ((*recipe)->parent_generation) {
        parent = recipe_index(f, (*recipe)->parent_generation);
        if (parent < 0 || !(f->durable.recipes & (1U << parent)) ||
            f->recipe[parent].length != (*recipe)->parent_length ||
            f->recipe[parent].crc != (*recipe)->parent_crc)
            return SIO_FOREIGN;
    }
    return edge(f) ? SIO_UNREADABLE : SIO_OK;
}

static int f_inspect(void *ctx, const SStep *step, SObservation *observation)
{
    FakeSIO *f = ctx;

    if (edge(f))
        return SIO_UNREADABLE;
    ++f->inspections;
    observation->reference = step->index + 1U;
    if (step->index == f->foreign_step)
        observation->state = SJ_FOREIGN;
    else if (step->direction == SJ_DISCARD)
        observation->state = (SJState)f->durable.cleanup[step->index];
    else
        observation->state = (SJState)f->durable.effects[step->index];
    return edge(f) ? SIO_UNREADABLE : SIO_OK;
}

static int f_change(void *ctx, const SStep *step)
{
    FakeSIO *f = ctx;
    unsigned value = SJ_BEFORE;
    int recipe;

    if (edge(f))
        return SIO_UNREADABLE;
    ++f->mutations;
    f->change_edge = f->edges;
    if (f->fault == F_PREFIX && f->edges == f->fault_edge &&
        step->direction != SJ_DISCARD) {
        f->durable.effects[step->index] = SJ_INCOMPLETE;
        f->dead = 1;
        return SIO_UNREADABLE;
    }
    if (step->direction == SJ_DISCARD)
        f->working.cleanup[step->index] = SJ_AFTER;
    else {
        if (step->direction == SJ_FORWARD) {
            value = SJ_AFTER;
            if (step->index == f->pending_step)
                value = SJ_BEFORE;
            if (step->index == f->partial_step)
                value = SJ_INCOMPLETE;
        }
        f->working.effects[step->index] = value;
        if (f->track_startup && step->index < 2U) {
            recipe = recipe_index(f, step->recipe->generation);
            if (value == SJ_AFTER)
                f->working.startup[step->index] = step->recipe->operation == 3U ?
                    f->working.original[step->index] : 301U + step->index;
            else if (step->direction == SJ_INVERSE && recipe >= 0)
                f->working.startup[step->index] = f->working.pre_run[recipe][step->index];
        }
    }
    return edge(f) ? SIO_UNREADABLE : SIO_OK;
}

static int f_effect_barrier(void *ctx, const SStep *step)
{
    FakeSIO *f = ctx;

    if (edge(f))
        return SIO_UNREADABLE;
    f->effect_flush_edge = f->edges;
    if (f->fault != F_DROP || f->edges != f->fault_edge) {
        if (step->direction == SJ_DISCARD)
            f->durable.cleanup[step->index] = f->working.cleanup[step->index];
        else {
            f->durable.effects[step->index] = f->working.effects[step->index];
            if (f->track_startup && step->index < 2U)
                f->durable.startup[step->index] = f->working.startup[step->index];
        }
    }
    return edge(f) ? SIO_UNREADABLE : SIO_OK;
}

static int f_observe(void *ctx, SJGate gate, const SCheckpoint *cp,
                     const SRecipe *recipe, SEvidence *e)
{
    FakeSIO *f = ctx;
    int i;

    if (edge(f))
        return SIO_UNREADABLE;
    e->proof = SJ_PROVED;
    e->reference = 1;
    switch (gate) {
    case SJ_STAGE:
        i = recipe_index(f, recipe->generation);
        if (i < 0 || f->media_absent)
            return SIO_FOREIGN;
        ++f->stages;
        f->stage_edge = f->edges;
        if (f->fault != F_DROP || f->edges != f->fault_edge)
            fake_seal(f, (unsigned)i);
        break;
    case SJ_DEFERRED:
        e->proof = cp->cursor == f->pending_step && !f->handoff_ready ?
            SJ_OWED : (f->handoff_ready ? SJ_PROVED : SJ_BLOCKED);
        if (e->proof != SJ_OWED)
            break;
        if (recipe->apply_commands) {
            unsigned j;

            for (j = 0; j < recipe->apply_command_count; ++j)
                if (recipe->handoff_cursors[j] == cp->cursor)
                    e->command = recipe->apply_commands[j];
        }
        if (f->deferred_command)
            e->command = f->deferred_command;
        break;
    case SJ_PUBLICATION:
        e->proof = f->publication;
        break;
    case SJ_LIVE:
        e->proof = f->live;
        if (e->proof == SJ_OWED)
            e->command = f->live_command ? f->live_command : recipe->trial_command;
        break;
    case SJ_RESTORED_LIVE:
        e->proof = f->restored;
        break;
    case SJ_RETIRE:
        e->proof = f->retirement;
        break;
    case SJ_FOLLOW:
        e->proof = f->follow;
        break;
    case SJ_KEEP:
        e->proof = f->keep;
        e->retained = f->retention;
        break;
    }
    return edge(f) ? SIO_UNREADABLE : SIO_OK;
}

static int f_now(void *ctx, SJWord *tick)
{
    FakeSIO *f = ctx;

    *tick = f->edges;
    return SIO_OK;
}

void fake_init(FakeSIO *f, SIO *io)
{
    memset(f, 0, sizeof(*f));
    memset(io, 0, sizeof(*io));
    f->foreign_step = f->pending_step = f->partial_step = UINT_MAX;
    f->live = f->publication = f->restored = f->keep = SJ_PROVED;
    f->retirement = SJ_BLOCKED;
    f->follow = SJ_PROVED;
    io->ctx = f;
    io->target = fake_target;
    io->target_length = sizeof(fake_target) - 1U;
    io->isolated_repair = 1;
    io->size = f_size;
    io->read = f_read;
    io->write = f_write;
    io->barrier = f_barrier;
    io->namespace_barrier = f_namespace;
    io->ensure_pair_dir = f_dir;
    io->ensure_slot_object = f_ensure;
    io->remove = f_remove;
    io->bind_recipe = f_bind;
    io->inspect = f_inspect;
    io->change = f_change;
    io->effect_barrier = f_effect_barrier;
    io->observe = f_observe;
    io->now = f_now;
}

void fake_crash(FakeSIO *f)
{
    f->working = f->durable;
    f->cut = f->dead = f->edges = f->fault_edge = 0;
    f->fault = F_NORMAL;
    f->first_bank_edge = f->first_selector_edge = 0;
}

void fake_recipe(FakeSIO *f, unsigned index, SJWord generation,
                 unsigned operation, unsigned count)
{
    SRecipe *r = &f->recipe[index];

    r->generation = generation;
    r->operation = operation;
    r->count = count;
    r->recover_command = "PLATINST.EXE /W:C:\\WINDOWS /BOOT:C: /RECOVER";
    r->trial_command = "PLATINST.EXE /VERIFY";
    if (!fake_encode(f, index))
        exit(EXIT_FAILURE);
}

static void encode_word(unsigned char **p, unsigned value)
{
    *(*p)++ = (unsigned char)value;
    *(*p)++ = (unsigned char)(value >> 8);
}

static int encode_command(unsigned char **p, unsigned available,
                          const char *command)
{
    unsigned length = command ? (unsigned)strlen(command) : 0;

    if (available < 2U || length > available - 2U)
        return 0;
    encode_word(p, length);
    if (length)
        memcpy(*p, command, length);
    *p += length;
    return 1;
}

int fake_encode(FakeSIO *f, unsigned index)
{
    SRecipe *r = &f->recipe[index];
    unsigned char *start = f->recipe_bytes[index], *p = start;
    unsigned char *end = start + sizeof(f->recipe_bytes[index]);
    unsigned i;

    r->length = r->crc = 0;
    if (r->handoffs > (sizeof(f->recipe_bytes[index]) - 6U) / 4U)
        return 0;
    encode_word(&p, 2);
    encode_word(&p, (unsigned)r->handoffs);
    for (i = 0; i < r->handoffs; ++i) {
        if (end - p < 2)
            return 0;
        encode_word(&p, r->handoff_cursors[i]);
        if (!encode_command(&p, (unsigned)(end - p),
                            r->handoff_cursors[i] == r->count ?
                            0 : r->apply_commands[i]))
            return 0;
    }
    if (!encode_command(&p, (unsigned)(end - p), r->trial_command))
        return 0;
    r->length = (unsigned)(p - start);
    r->crc = sj_crc32(0, start, (unsigned)r->length);
    return 1;
}

void fake_seal(FakeSIO *f, unsigned index)
{
    f->working.recipes |= 1U << index;
    f->durable.recipes |= 1U << index;
}
