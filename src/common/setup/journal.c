#include <string.h>
#include "journal.h"

enum { SLOT_VALID, SLOT_INVALID, SLOT_MISSING, SLOT_UNREADABLE, SLOT_FOREIGN };

static const SJWord crc_table[16] = {
    0x00000000UL, 0x1db71064UL, 0x3b6e20c8UL, 0x26d930acUL,
    0x76dc4190UL, 0x6b6b51f4UL, 0x4db26158UL, 0x5005713cUL,
    0xedb88320UL, 0xf00f9344UL, 0xd6d6a3e8UL, 0xcb61b38cUL,
    0x9b64c2b0UL, 0x86d3d2d4UL, 0xa00ae278UL, 0xbdbdf21cUL
};

SJWord sj_crc32(SJWord crc, const void *bytes, unsigned length)
{
    const unsigned char *p = bytes;

    crc ^= SJ_MAX_WORD;
    while (length--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ crc_table[crc & 15U];
        crc = (crc >> 4) ^ crc_table[crc & 15U];
    }
    return crc ^ SJ_MAX_WORD;
}

static unsigned get16(const unsigned char *p)
{
    return (unsigned)((unsigned long)p[0] | ((unsigned long)p[1] << 8));
}

static SJWord get32(const unsigned char *p)
{
    return (SJWord)p[0] | ((SJWord)p[1] << 8) | ((SJWord)p[2] << 16) |
           ((SJWord)p[3] << 24);
}

static void put(unsigned char *p, SJWord value, unsigned bytes)
{
    while (bytes--) {
        *p++ = (unsigned char)value;
        value >>= 8;
    }
}

static int fields(const SCheckpoint *c)
{
    unsigned f = c->flags;

    if (!c->sequence || c->slot > 1U || !c->target_length ||
        c->target_length > SJ_TARGET_MAX || c->phase > SJ_SETTLED ||
        (f & ~63U))
        return 0;
    if (c->phase == SJ_IDLE)
        return !c->operation && !c->generation && !c->count && !c->cursor &&
               !f && !c->recipe_length && !c->recipe_crc;
    if (!c->operation || c->operation > 3U || !c->generation ||
        !c->recipe_length || c->recipe_length > 32768UL ||
        !c->count || c->count > 256U || c->cursor > c->count)
        return 0;
    if ((f & SJ_ACTIVE) && (c->cursor == c->count ||
        (c->phase != SJ_APPLY && c->phase != SJ_REVERSE)))
        return 0;
    if ((f & SJ_HANDOFF) && c->phase != SJ_TRIAL &&
        (c->phase != SJ_APPLY || !(f & SJ_ACTIVE)))
        return 0;
    if ((c->phase == SJ_TRIAL || c->phase == SJ_COMMITTED) &&
        c->cursor != c->count)
        return 0;
    if (c->phase == SJ_RESTORED && c->cursor)
        return 0;
    if (c->phase >= SJ_CLEANUP && c->cursor && c->cursor != c->count)
        return 0;
    if ((f & SJ_TERMINAL) && (c->operation != 3U ||
        c->phase != SJ_SETTLED || c->cursor != c->count || (f & SJ_RETAINED)))
        return 0;
    return !(f & SJ_SECOND) || ((f & SJ_TERMINAL) && c->sequence > 1);
}

static int target_matches(const SIO *io, const SCheckpoint *c)
{
    return io->target && io->target_length &&
           io->target_length <= SJ_TARGET_MAX &&
           c->target_length == io->target_length &&
           !memcmp(io->target, c->target, c->target_length);
}

static int same_payload(const SCheckpoint *a, const SCheckpoint *b)
{
    return a->generation == b->generation && a->operation == b->operation &&
           a->recipe_length == b->recipe_length && a->recipe_crc == b->recipe_crc &&
           a->count == b->count && a->cursor == b->cursor &&
           a->target_length == b->target_length &&
           !memcmp(a->target, b->target, a->target_length);
}

static int same_checkpoint(const SCheckpoint *a, const SCheckpoint *b)
{
    return a->sequence == b->sequence && a->slot == b->slot &&
           a->phase == b->phase && a->flags == b->flags && same_payload(a, b);
}

static int decode(unsigned char *b, unsigned slot, SCheckpoint *c)
{
    SJWord used = get32(b + 8);
    SJWord crc = get32(b + 28);
    unsigned i;

    if (memcmp(b, "PSJR", 4) || get16(b + 4) != 1U ||
        get16(b + 6) != 32U || used < 53 || used > SJ_BANK_SIZE ||
        get32(b + 16) != slot || get32(b + 24) != used - 32 ||
        get16(b + 50))
        return 0;
    c->target_length = get16(b + 48);
    if (used != 52UL + c->target_length || c->target_length > SJ_TARGET_MAX)
        return 0;
    put(b + 28, 0, 4);
    if (sj_crc32(0, b, (unsigned)used) != crc)
        return 0;
    put(b + 28, crc, 4);
    for (i = (unsigned)used; i < SJ_BANK_SIZE; ++i)
        if (b[i])
            return 0;
    c->slot = slot;
    c->sequence = get32(b + 12);
    c->generation = get32(b + 20);
    c->operation = b[32];
    c->phase = b[33];
    c->count = get16(b + 34);
    c->cursor = get16(b + 36);
    c->flags = get16(b + 38);
    c->recipe_length = get32(b + 40);
    c->recipe_crc = get32(b + 44);
    memcpy(c->target, b + 52, c->target_length);
    return fields(c);
}

static void encode(unsigned char *b, unsigned char *s, const SCheckpoint *c)
{
    unsigned used = 52U + c->target_length;
    SJWord crc;

    memset(b, 0, SJ_BANK_SIZE);
    memcpy(b, "PSJR\1\0\40\0", 8);
    put(b + 8, used, 4);
    put(b + 12, c->sequence, 4);
    put(b + 16, c->slot, 4);
    put(b + 20, c->generation, 4);
    put(b + 24, used - 32U, 4);
    b[32] = (unsigned char)c->operation;
    b[33] = (unsigned char)c->phase;
    put(b + 34, c->count, 2);
    put(b + 36, c->cursor, 2);
    put(b + 38, c->flags, 2);
    put(b + 40, c->recipe_length, 4);
    put(b + 44, c->recipe_crc, 4);
    put(b + 48, c->target_length, 2);
    memcpy(b + 52, c->target, c->target_length);
    crc = sj_crc32(0, b, used);
    put(b + 28, crc, 4);

    memset(s, 0, SJ_SELECTOR_SIZE);
    memcpy(s, "PSJS\1\0\40\0", 8);
    put(s + 8, c->sequence, 4);
    put(s + 12, c->slot, 4);
    put(s + 16, used, 4);
    put(s + 20, crc, 4);
    put(s + 28, sj_crc32(0, s, 28), 4);
}

static int size_is(const SIO *io, SJObject object, SJWord id, unsigned length)
{
    SJWord size;
    int state = io->size(io->ctx, object, id, &size);

    if (state == SIO_OK && size != length)
        return SIO_SHORT;
    return state;
}

static int read_exact(const SIO *io, SJObject object, unsigned slot,
                      unsigned char *bytes, unsigned length)
{
    SJWord size;
    int status = io->size(io->ctx, object, slot, &size);

    if (status != SIO_OK)
        return status == SIO_MISSING || status == SIO_SHORT
               ? status : SIO_UNREADABLE;
    if (size > length ||
        (size && io->read(io->ctx, object, slot, 0, bytes, (unsigned)size) != SIO_OK))
        return SIO_UNREADABLE;
    return size == length ? SIO_OK : SIO_SHORT;
}

static int unreadable(int status)
{
    return status != SIO_OK && status != SIO_MISSING && status != SIO_SHORT;
}

/* Bank validity survives deletion of the selector and is checked
 * separately for the terminal suffix. It never authorizes effects.
 */
static void read_slot(const SIO *io, SWorkspace *w, unsigned slot)
{
    unsigned char s[SJ_SELECTOR_SIZE];
    int selector, bank, directory;

    directory = size_is(io, SJ_DIR, slot, 0);
    selector = read_exact(io, SJ_SELECTOR, slot, s, sizeof(s));
    bank = read_exact(io, SJ_BANK, slot, w->record, SJ_BANK_SIZE);
    w->selector_state[slot] = selector;
    w->bank_state[slot] = bank;
    w->bank_valid[slot] = bank == SIO_OK && decode(w->record, slot, &w->pair[slot]);
    if (unreadable(directory) || unreadable(selector) || unreadable(bank))
        w->slot_state[slot] = SLOT_UNREADABLE;
    else if (directory == SIO_MISSING ||
             selector == SIO_MISSING || selector == SIO_SHORT ||
             bank == SIO_MISSING || bank == SIO_SHORT)
        w->slot_state[slot] = SLOT_MISSING;
    else if (selector != SIO_OK ||
             !w->bank_valid[slot] ||
             memcmp(s, "PSJS", 4) || get16(s + 4) != 1U ||
             get16(s + 6) != SJ_SELECTOR_SIZE || get32(s + 12) != slot ||
             get32(s + 24) || get32(s + 28) != sj_crc32(0, s, 28) ||
             get32(s + 8) != w->pair[slot].sequence ||
             get32(s + 16) != get32(w->record + 8) ||
             get32(s + 20) != get32(w->record + 28))
        w->slot_state[slot] = SLOT_INVALID;
    else
        w->slot_state[slot] = directory == SIO_OK ? SLOT_VALID : SLOT_UNREADABLE;
}

static int command_valid(const char *command, const char *verb)
{
    unsigned length = 0, suffix = (unsigned)strlen(verb);

    if (!command)
        return 0;
    while (command[length]) {
        if ((unsigned char)command[length] < 32U ||
            (unsigned char)command[length] > 126U || length == 32767U)
            return 0;
        ++length;
    }
    return length > suffix && !strcmp(command + length - suffix, verb);
}

static int handoffs_valid(const SRecipe *r)
{
    unsigned i, apply = 0;

    if (r->handoffs > (SJWord)r->count + 1UL ||
        (r->handoffs && !r->handoff_cursors) ||
        (r->apply_command_count && !r->apply_commands) ||
        (r->trial_command &&
         !command_valid(r->trial_command, " /VERIFY")))
        return 0;
    for (i = 0; i < r->handoffs; ++i) {
        if (r->handoff_cursors[i] > r->count ||
            (i && r->handoff_cursors[i - 1] >= r->handoff_cursors[i]))
            return 0;
        if (r->handoff_cursors[i] == r->count) {
            if (!r->trial_command || !*r->trial_command)
                return 0;
        } else {
            if (apply >= r->apply_command_count ||
                !command_valid(r->apply_commands[apply], " /RESUME"))
                return 0;
            ++apply;
        }
    }
    return apply == r->apply_command_count;
}

unsigned sj_encode_handoffs(const SRecipe *r, void *buffer, unsigned capacity)
{
    unsigned char *p = buffer;
    unsigned bytes, trial, length, i, cursor;

    if (!r || !buffer || !r->count || r->count > 256U || !handoffs_valid(r))
        return 0;
    trial = r->trial_command ? (unsigned)strlen(r->trial_command) : 0;
    if (capacity > 32768UL)
        capacity = 32768U;
    bytes = 6U + 4U * (unsigned)r->handoffs;
    if (bytes > capacity || trial > capacity - bytes)
        return 0;
    bytes += trial;
    for (i = 0; i < r->apply_command_count; ++i) {
        length = (unsigned)strlen(r->apply_commands[i]);
        if (length > capacity - bytes)
            return 0;
        bytes += length;
    }
    put(p, SJ_RECIPE_VERSION, 2);
    put(p + 2, (unsigned)r->handoffs, 2);
    p += 4;
    for (i = 0; i < r->handoffs; ++i) {
        cursor = r->handoff_cursors[i];
        length = cursor == r->count ? 0 :
                 (unsigned)strlen(r->apply_commands[i]);
        put(p, cursor, 2);
        put(p + 2, length, 2);
        p += 4;
        if (length)
            memcpy(p, r->apply_commands[i], length);
        p += length;
    }
    put(p, trial, 2);
    if (trial)
        memcpy(p + 2, r->trial_command, trial);
    return bytes;
}

static const char *handoff_command(const SRecipe *r, unsigned cursor)
{
    unsigned i;

    for (i = 0; i < r->handoffs; ++i)
        if (r->handoff_cursors[i] == cursor)
            return cursor == r->count ? r->trial_command : r->apply_commands[i];
    return 0;
}

static int command_matches(const char *expected, const char *actual)
{
    return expected && *expected && actual && !strcmp(expected, actual);
}

static const char *command_bytes(const char *command)
{
    return command ? command : "";
}

/* The handoff header precedes the adapter's sealed descriptors. */
static int read_recipe_bytes(const SIO *io, const SCheckpoint *c,
                             SJWord *offset, void *bytes, unsigned length)
{
    if (length > c->recipe_length - *offset ||
        io->read(io->ctx, SJ_RECIPE, c->generation, *offset, bytes, length) != SIO_OK)
        return 0;
    *offset += length;
    return 1;
}

static int sealed_command(const SIO *io, const SCheckpoint *c,
                          SJWord *offset, unsigned length, const char *command)
{
    unsigned char bytes[64];
    unsigned part;

    command = command_bytes(command);
    if (length != strlen(command))
        return 0;
    while (length) {
        part = length < sizeof(bytes) ? length : sizeof(bytes);
        if (!read_recipe_bytes(io, c, offset, bytes, part) ||
            memcmp(bytes, command, part))
            return 0;
        command += part;
        length -= part;
    }
    return 1;
}

static int sealed_handoffs(const SIO *io, const SCheckpoint *c, const SRecipe *r)
{
    unsigned char fields[4];
    SJWord offset = 0;
    unsigned i, cursor;

    if (!read_recipe_bytes(io, c, &offset, fields, sizeof(fields)) ||
        get16(fields) != SJ_RECIPE_VERSION || get16(fields + 2) != r->handoffs)
        return 0;
    for (i = 0; i < r->handoffs; ++i) {
        cursor = r->handoff_cursors[i];
        if (!read_recipe_bytes(io, c, &offset, fields, sizeof(fields)) ||
            get16(fields) != cursor ||
            !sealed_command(io, c, &offset, get16(fields + 2),
                            cursor == r->count ? 0 : r->apply_commands[i]))
            return 0;
    }
    return read_recipe_bytes(io, c, &offset, fields, 2) &&
           sealed_command(io, c, &offset, get16(fields), r->trial_command);
}

static int same_handoffs(const SRecipe *a, const SRecipe *b)
{
    unsigned i;

    if (a->handoffs != b->handoffs ||
        strcmp(command_bytes(a->trial_command), command_bytes(b->trial_command)))
        return 0;
    for (i = 0; i < a->handoffs; ++i) {
        if (a->handoff_cursors[i] != b->handoff_cursors[i])
            return 0;
        if (a->handoff_cursors[i] < a->count &&
            strcmp(a->apply_commands[i], b->apply_commands[i]))
            return 0;
    }
    return 1;
}

static int check_recipe(const SIO *io, const SCheckpoint *c, const SRecipe **out)
{
    unsigned char bytes[256];
    SJWord size, offset, crc;
    unsigned length;
    const SRecipe *r;

    if (io->size(io->ctx, SJ_RECIPE, c->generation, &size) != SIO_OK ||
        size != c->recipe_length)
        return 0;
    crc = 0;
    for (offset = 0; offset < size; offset += length) {
        length = sizeof(bytes);
        if (size - offset < length)
            length = (unsigned)(size - offset);
        if (io->read(io->ctx, SJ_RECIPE, c->generation, offset,
                     bytes, length) != SIO_OK)
            return 0;
        crc = sj_crc32(crc, bytes, length);
    }
    if (crc != c->recipe_crc ||
        io->bind_recipe(io->ctx, c, out) != SIO_OK || !*out)
        return 0;
    r = *out;
    if (r->follow_on &&
        ((r->follow_on != SJ_MENU && r->follow_on != SJ_GUARD) ||
         !r->parent_generation || r->parent_generation >= r->generation ||
         !r->parent_length || !r->pre_run_generation ||
         r->pre_run_generation >= r->generation))
        return 0;
    return r->generation == c->generation && r->operation == c->operation &&
           r->count == c->count && r->length == c->recipe_length &&
           r->crc == c->recipe_crc && r->recover_command && r->recover_command[0] &&
           !(r->retained & ~SJ_RETAINED) && !(r->publication & ~SJ_RETAINED) &&
           !(c->flags & SJ_RETAINED & ~r->retained) &&
           handoffs_valid(r) && sealed_handoffs(io, c, r) &&
           (!(c->flags & SJ_HANDOFF) || handoff_command(r, c->cursor));
}

static int terminal_predecessor(const SCheckpoint *older, const SCheckpoint *c)
{
    return older->sequence == c->sequence - 1 &&
           older->phase == SJ_SETTLED && older->flags == SJ_TERMINAL &&
           same_payload(older, c);
}

static int terminal_suffix(const SIO *io, SWorkspace *w, const SCheckpoint *c)
{
    unsigned other = 1U - c->slot;
    SJWord size;
    int recipe = io->size(io->ctx, SJ_RECIPE, c->generation, &size);

    if (w->selector_state[other] != SIO_MISSING)
        return recipe == SIO_OK && w->slot_state[other] == SLOT_VALID &&
               terminal_predecessor(&w->pair[other], c);
    if (w->bank_state[other] != SIO_MISSING)
        return recipe == SIO_OK && w->bank_valid[other] &&
               terminal_predecessor(&w->pair[other], c);
    return recipe == SIO_OK || recipe == SIO_MISSING;
}

/* A torn initial Idle write can leave any mix of virgin zero bytes
 * and the exact bytes for this target, slot and initial sequence.
 */
static int idle_bytes(const SIO *io, SJObject object, unsigned slot,
                      const unsigned char *expected, unsigned length)
{
    unsigned char bytes[256];
    SJWord size;
    unsigned offset, chunk, i;
    int status = io->size(io->ctx, object, slot, &size);

    if (status == SIO_MISSING)
        return 1;
    if (status != SIO_OK || size > length)
        return 0;
    for (offset = 0; offset < size; offset += chunk) {
        chunk = (unsigned)size - offset;
        if (chunk > sizeof(bytes))
            chunk = sizeof(bytes);
        if (io->read(io->ctx, object, slot, offset, bytes, chunk) != SIO_OK)
            return 0;
        for (i = 0; i < chunk; ++i)
            if (bytes[i] && bytes[i] != expected[offset + i])
                return 0;
    }
    return 1;
}

static int terminal_bank(const SIO *io, const SWorkspace *w, unsigned slot)
{
    return w->bank_valid[slot] && (w->pair[slot].flags & SJ_TERMINAL) &&
           target_matches(io, &w->pair[slot]);
}

static int idle_content(const SIO *io, SWorkspace *w)
{
    unsigned char selector[SJ_SELECTOR_SIZE];
    unsigned slot;
    SCheckpoint *idle = &w->next;

    memset(idle, 0, sizeof(*idle));
    idle->target_length = io->target_length;
    memcpy(idle->target, io->target, idle->target_length);
    for (slot = 0; slot < 2U; ++slot) {
        idle->slot = slot;
        idle->sequence = slot + 1U;
        encode(w->record, selector, idle);
        if (!idle_bytes(io, SJ_SELECTOR, slot, selector, sizeof(selector)) ||
            (!terminal_bank(io, w, slot) &&
             !idle_bytes(io, SJ_BANK, slot, w->record, SJ_BANK_SIZE)))
            return 0;
    }
    return 1;
}

static int select_pair(const SIO *io, SWorkspace *w, SCheckpoint *c)
{
    unsigned slot, other;
    SJWord size;
    int any_recipe;

    w->bound_recipe = 0;
    if (!io->target || !io->target_length || io->target_length > SJ_TARGET_MAX)
        return SJ_HOLD;
    read_slot(io, w, 0);
    read_slot(io, w, 1);
    if (w->slot_state[0] != SLOT_VALID && w->slot_state[1] != SLOT_VALID) {
        any_recipe = io->size(io->ctx, SJ_RECIPE, 0, &size);
        if (any_recipe != SIO_MISSING || w->slot_state[0] == SLOT_UNREADABLE ||
            w->slot_state[1] == SLOT_UNREADABLE)
            return SJ_HOLD;
        slot = w->bank_state[0] == SIO_MISSING;
        if (w->selector_state[0] == SIO_MISSING && w->selector_state[1] == SIO_MISSING &&
            w->bank_state[1U - slot] == SIO_MISSING && terminal_bank(io, w, slot) &&
            (w->pair[slot].flags & SJ_SECOND)) {
            *c = w->pair[slot];
            return SJ_RESIDUE;
        }
        return idle_content(io, w) ? SJ_UNUSED : SJ_HOLD;
    }

    slot = w->slot_state[0] != SLOT_VALID;
    if (w->slot_state[0] == SLOT_VALID && w->slot_state[1] == SLOT_VALID) {
        if (w->pair[0].sequence == w->pair[1].sequence)
            return SJ_HOLD;
        slot = w->pair[0].sequence < w->pair[1].sequence;
    }
    if (!target_matches(io, &w->pair[slot]))
        return SJ_HOLD;
    *c = w->pair[slot];
    other = 1U - slot;
    if (w->slot_state[other] != SLOT_UNREADABLE && w->bank_valid[other] &&
        !target_matches(io, &w->pair[other]))
        w->slot_state[other] = SLOT_FOREIGN;
    if (c->flags & SJ_SECOND) {
        if (!terminal_suffix(io, w, c))
            return SJ_HOLD;
        if (io->size(io->ctx, SJ_RECIPE, c->generation, &size) == SIO_MISSING)
            return SJ_OK;
    }
    if (c->phase != SJ_IDLE && !check_recipe(io, c, &w->bound_recipe))
        return SJ_HOLD;
    return SJ_OK;
}

static int repairable(int state)
{
    return state == SIO_OK || state == SIO_MISSING || state == SIO_SHORT;
}

static int destination(const SIO *io, const SWorkspace *w,
                       const SCheckpoint *prior, unsigned slot)
{
    int dir, bank, selector;
    void *ctx = io->ctx;

    if (w->slot_state[slot] == SLOT_UNREADABLE)
        return SJ_PENDING;
    if (w->slot_state[slot] == SLOT_FOREIGN)
        return SJ_HOLD;
    dir = size_is(io, SJ_DIR, slot, 0);
    bank = size_is(io, SJ_BANK, slot, SJ_BANK_SIZE);
    selector = size_is(io, SJ_SELECTOR, slot, SJ_SELECTOR_SIZE);
    if (dir == SIO_OK && bank == SIO_OK && selector == SIO_OK)
        return SJ_OK;
    if (!repairable(dir) || !repairable(bank) || !repairable(selector) ||
        (prior && prior->phase != SJ_IDLE &&
         (!io->isolated_repair || (dir != SIO_OK && prior->phase <= SJ_REVERSE))))
        return SJ_PENDING;

    if (dir != SIO_OK &&
        (io->ensure_pair_dir(ctx, slot) != SIO_OK ||
         io->namespace_barrier(ctx) != SIO_OK ||
         size_is(io, SJ_DIR, slot, 0) != SIO_OK))
        return SJ_PARTIAL;
    if (io->ensure_slot_object(ctx, slot, SJ_BANK, SJ_BANK_SIZE) != SIO_OK ||
        io->ensure_slot_object(ctx, slot, SJ_SELECTOR, SJ_SELECTOR_SIZE) != SIO_OK ||
        io->barrier(ctx, SJ_BANK, slot) != SIO_OK ||
        io->barrier(ctx, SJ_SELECTOR, slot) != SIO_OK ||
        io->namespace_barrier(ctx) != SIO_OK ||
        size_is(io, SJ_BANK, slot, SJ_BANK_SIZE) != SIO_OK ||
        size_is(io, SJ_SELECTOR, slot, SJ_SELECTOR_SIZE) != SIO_OK)
        return SJ_PARTIAL;
    return SJ_OK;
}

static int durable_write(const SIO *io, SJObject object, unsigned slot,
                         const unsigned char *bytes, unsigned length)
{
    unsigned char verify[256];
    unsigned offset, chunk;

    if (io->write(io->ctx, object, slot, 0, bytes, length) != SIO_OK ||
        io->barrier(io->ctx, object, slot) != SIO_OK ||
        size_is(io, object, slot, length) != SIO_OK)
        return 0;
    for (offset = 0; offset < length; offset += chunk) {
        chunk = length - offset;
        if (chunk > sizeof(verify))
            chunk = sizeof(verify);
        if (io->read(io->ctx, object, slot, offset, verify, chunk) != SIO_OK ||
            memcmp(verify, bytes + offset, chunk))
            return 0;
    }
    return 1;
}

static int write_pair(const SIO *io, SWorkspace *w, const SCheckpoint *c,
                      int advancing)
{
    unsigned char selector[SJ_SELECTOR_SIZE];

    encode(w->record, selector, c);
    if (advancing) {
        w->attempted = 1;
        w->attempted_slot = c->slot;
        w->attempted_sequence = c->sequence;
        w->attempted_crc = get32(w->record + 28);
    }
    if (!durable_write(io, SJ_BANK, c->slot, w->record, SJ_BANK_SIZE) ||
        !durable_write(io, SJ_SELECTOR, c->slot, selector, sizeof(selector)))
        return SJ_PARTIAL;
    read_slot(io, w, c->slot);
    if (w->slot_state[c->slot] != SLOT_VALID ||
        !same_checkpoint(c, &w->pair[c->slot]))
        return SJ_PARTIAL;

    if (advancing) {
        w->attempted = 0;
        w->live_sequence = c->sequence;
        w->live_generation = c->generation;
    }
    return SJ_OK;
}

static int delete_one(const SIO *io, SJObject object, SJWord id);

static int legal_transition(const SCheckpoint *prior, const SCheckpoint *next,
                            int fallback)
{
    unsigned before, after, retained;

    if (!prior)
        return next->phase == SJ_IDLE;
    before = prior->flags;
    after = next->flags;
    retained = before & SJ_RETAINED;
    if (next->phase == SJ_APPLY &&
        (prior->phase == SJ_IDLE || prior->phase == SJ_SETTLED))
        return !(before & SJ_TERMINAL) && prior->generation != SJ_MAX_WORD &&
               next->generation == prior->generation + 1 &&
               !next->cursor && after == retained;
    if (prior->generation != next->generation || prior->operation != next->operation ||
        prior->count != next->count || prior->recipe_length != next->recipe_length ||
        prior->recipe_crc != next->recipe_crc)
        return 0;

    switch (prior->phase) {
    case SJ_IDLE:
        return next->phase == SJ_IDLE;
    case SJ_APPLY:
        if (next->phase == SJ_REVERSE)
            return next->cursor == prior->cursor &&
                   (after == (before & ~SJ_HANDOFF) ||
                    (fallback && after == (retained | SJ_ACTIVE)));
        if (next->phase == SJ_TRIAL)
            return prior->cursor == prior->count && after == retained;
        if (next->phase != SJ_APPLY)
            return 0;
        if (next->cursor != prior->cursor)
            return (before & SJ_ACTIVE) && next->cursor == prior->cursor + 1 &&
                   after == retained;
        return (!(before & SJ_ACTIVE) && after == (retained | SJ_ACTIVE)) ||
               ((before & SJ_ACTIVE) && !(before & SJ_HANDOFF) &&
                after == (before | SJ_HANDOFF));
    case SJ_TRIAL:
        if (next->phase == SJ_TRIAL)
            return !(before & SJ_HANDOFF) && after == (before | SJ_HANDOFF);
        return (next->phase == SJ_COMMITTED || next->phase == SJ_REVERSE) &&
               next->cursor == prior->cursor && after == retained;
    case SJ_REVERSE:
        if (after != retained)
            return 0;
        if (next->phase == SJ_RESTORED)
            return !prior->cursor && !(before & SJ_ACTIVE);
        if (next->phase != SJ_REVERSE)
            return 0;
        if (next->cursor == prior->cursor)
            return (before & SJ_ACTIVE) || (fallback && prior->cursor < prior->count);
        return !(before & SJ_ACTIVE) && prior->cursor &&
               next->cursor == prior->cursor - 1;
    case SJ_COMMITTED:
    case SJ_RESTORED:
        return next->phase == SJ_CLEANUP && next->cursor == prior->cursor &&
               after == before;
    case SJ_CLEANUP:
        return next->phase == SJ_SETTLED && next->cursor == prior->cursor &&
               after == before;
    case SJ_SETTLED:
        if (next->phase != SJ_SETTLED || next->cursor != prior->cursor)
            return 0;
        if (before & SJ_TERMINAL)
            return before == SJ_TERMINAL && after == (SJ_TERMINAL | SJ_SECOND);
        return (after == SJ_TERMINAL && !before) ||
               (after != before && (after & before) == before && !(after & ~SJ_RETAINED));
    }
    return 0;
}

static int save_next(const SIO *io, SWorkspace *w, const SCheckpoint *prior,
                     SCheckpoint *next)
{
    const SRecipe *recipe = 0;
    unsigned slot;
    int status;

    if (prior && prior->sequence == SJ_MAX_WORD)
        return SJ_REFUSED;
    next->sequence = prior ? prior->sequence + 1 : 1;
    next->slot = prior ? 1U - prior->slot : 0;
    if (!fields(next) || !target_matches(io, next) ||
        !legal_transition(prior, next, prior &&
                          (w->slot_state[next->slot] == SLOT_UNREADABLE ||
                           w->slot_state[next->slot] == SLOT_MISSING)) ||
        (next->phase != SJ_IDLE && !check_recipe(io, next, &recipe)))
        return SJ_HOLD;
    /* Start with virgin contents so a torn Idle write stays recognizable. */
    if (!prior)
        for (slot = 0; slot < 2U; ++slot)
            if (terminal_bank(io, w, slot) && !delete_one(io, SJ_BANK, slot))
                return SJ_PARTIAL;
    status = destination(io, w, prior, next->slot);
    if (status != SJ_OK)
        return status;
    return write_pair(io, w, next, 1);
}

static int acknowledge_attempt(SWorkspace *w, const SCheckpoint *c)
{
    unsigned char selector[SJ_SELECTOR_SIZE];

    if (!w->attempted || w->attempted_sequence != c->sequence ||
        w->attempted_slot != c->slot)
        return 0;
    encode(w->record, selector, c);
    if (w->attempted_crc != get32(w->record + 28))
        return 0;
    w->attempted = 0;
    w->live_sequence = c->sequence;
    w->live_generation = c->generation;
    return 1;
}

int sj_save(const SIO *io, SWorkspace *w, const SCheckpoint *prior,
            SCheckpoint *next)
{
    int status;

    if (next->phase != SJ_IDLE || (prior && prior->phase != SJ_IDLE))
        return SJ_HOLD;
    status = select_pair(io, w, &w->scratch);
    if (status == SJ_OK && next->target_length <= SJ_TARGET_MAX &&
        same_checkpoint(next, &w->scratch) && acknowledge_attempt(w, &w->scratch))
        return SJ_OK;
    if (prior) {
        if (status != SJ_OK || !same_checkpoint(prior, &w->scratch))
            return SJ_HOLD;
        if (prior->sequence == SJ_MAX_WORD)
            return SJ_REFUSED;
        if (prior == next)
            return SJ_HOLD;
    } else if (status != SJ_UNUSED) {
        return SJ_HOLD;
    }
    return save_next(io, w, prior, next);
}

static int gate(const SIO *io, SWorkspace *w, SJGate which,
                const SCheckpoint *c, const SRecipe *recipe, SEvidence *e)
{
    memset(e, 0, sizeof(*e));
    if (io->observe(io->ctx, which, c, recipe, e) != SIO_OK)
        e->proof = SJ_BLOCKED;
    w->evidence = e->reference;
    return e->proof;
}

static int advance(const SIO *io, SWorkspace *w, SCheckpoint *c)
{
    int status = save_next(io, w, c, &w->next);

    if (status == SJ_OK)
        *c = w->next;
    return status;
}

static int enter(const SIO *io, SWorkspace *w, SCheckpoint *c,
                 unsigned phase, unsigned flags)
{
    w->next = *c;
    w->next.phase = phase;
    w->next.flags = flags;
    return advance(io, w, c);
}

static int provision_idle(const SIO *io, SWorkspace *w, SCheckpoint *c, int load)
{
    int status;

    if (load == SJ_UNUSED) {
        if (!io->target || !io->target_length || io->target_length > SJ_TARGET_MAX)
            return SJ_HOLD;
        memset(c, 0, sizeof(*c));
        c->target_length = io->target_length;
        memcpy(c->target, io->target, c->target_length);
        status = save_next(io, w, 0, c);
        if (status != SJ_OK)
            return status;
        w->slot_state[1] = SLOT_MISSING;
    }
    if (w->slot_state[1U - c->slot] != SLOT_VALID)
        return enter(io, w, c, SJ_IDLE, 0);
    if (w->pair[1U - c->slot].phase != SJ_IDLE)
        return SJ_HOLD;
    return SJ_OK;
}

static int admit(const SIO *io, SWorkspace *w, SCheckpoint *c,
                 const SRecipe *recipe)
{
    SJWord reserve;
    const SRecipe *sealed = 0;
    SEvidence e;
    int status;

    if (!recipe || !recipe->count || recipe->count > 256U ||
        !recipe->operation || recipe->operation > 3U || !handoffs_valid(recipe) ||
        !recipe->length || recipe->length > 32768UL ||
        c->generation == SJ_MAX_WORD || recipe->generation != c->generation + 1 ||
        (c->flags & SJ_RETAINED & ~recipe->retained))
        return SJ_REFUSED;
    reserve = 3UL * recipe->count + 9UL;
    if (recipe->handoffs > (SJ_MAX_WORD - reserve) / 2UL)
        return SJ_REFUSED;
    reserve += 2UL * recipe->handoffs;
    if (SJ_MAX_WORD - c->sequence < reserve)
        return SJ_REFUSED;
    status = destination(io, w, c, 1U - c->slot);
    if (status != SJ_OK)
        return status;
    if (gate(io, w, SJ_STAGE, c, recipe, &e) != SJ_PROVED)
        return SJ_PENDING;
    w->next = *c;
    w->next.generation = recipe->generation;
    w->next.operation = recipe->operation;
    w->next.phase = SJ_APPLY;
    w->next.count = recipe->count;
    w->next.cursor = 0;
    w->next.flags &= SJ_RETAINED;
    w->next.recipe_length = recipe->length;
    w->next.recipe_crc = recipe->crc;
    if (!check_recipe(io, &w->next, &sealed) ||
        !same_handoffs(sealed, recipe) ||
        sealed->cleanup_count != recipe->cleanup_count ||
        sealed->follow_on != recipe->follow_on ||
        sealed->publication != recipe->publication ||
        sealed->retained != recipe->retained ||
        sealed->parent_generation != recipe->parent_generation ||
        sealed->parent_length != recipe->parent_length ||
        sealed->parent_crc != recipe->parent_crc ||
        sealed->pre_run_generation != recipe->pre_run_generation)
        return SJ_HOLD;
    return advance(io, w, c);
}

static int reverse_entry(const SIO *io, SWorkspace *w, SCheckpoint *c,
                         const SRecipe *recipe, unsigned flags)
{
    int status;

    w->reversing = 1;
    w->command = recipe->recover_command;
    status = enter(io, w, c, SJ_REVERSE, flags & (SJ_ACTIVE | SJ_RETAINED));
    if (status == SJ_OK)
        w->reversing = 0;
    return status;
}

static int inspect(const SIO *io, SWorkspace *w, const SStep *step,
                   SObservation *o)
{
    if (io->inspect(io->ctx, step, o) != SIO_OK)
        return 0;
    w->evidence = o->reference;
    return o->state == SJ_BEFORE || o->state == SJ_AFTER ||
           o->state == SJ_INCOMPLETE;
}

/* Recheck owner and exact state immediately before changing, including
 * inverses and cleanup. An already completed edge still needs durable
 * readback after its barrier.
 */
static int effect(const SIO *io, SWorkspace *w, const SStep *step,
                  SJState want)
{
    SObservation o;

    if (!inspect(io, w, step, &o))
        return SJ_PENDING;
    if (o.state != want && io->change(io->ctx, step) != SIO_OK)
        return SJ_PARTIAL;
    if (io->effect_barrier(io->ctx, step) != SIO_OK ||
        !inspect(io, w, step, &o) || o.state != want)
        return SJ_PARTIAL;
    return SJ_OK;
}

static int apply_step(const SIO *io, SWorkspace *w, SCheckpoint *c,
                      const SRecipe *recipe, SRequest request, int fallback,
                      int live, const char *command)
{
    SStep step;
    SObservation o;
    SEvidence e;
    unsigned flags = c->flags;
    int status;
    const char *owed = handoff_command(recipe, c->cursor);

    if ((flags & SJ_HANDOFF) && request != SJ_RECOVER &&
        (request != SJ_RESUME || !command_matches(owed, command))) {
        w->command = fallback ? recipe->recover_command : owed;
        return SJ_PENDING;
    }
    if (fallback) {
        flags &= ~SJ_HANDOFF;
        if (c->cursor < c->count)
            flags |= SJ_ACTIVE;
    }
    if (fallback || request == SJ_RECOVER || w->reversing ||
        (!live && !(flags & SJ_HANDOFF)))
        return reverse_entry(io, w, c, recipe, flags);
    if (c->cursor == c->count)
        return enter(io, w, c, SJ_TRIAL, flags);
    if (!(flags & SJ_ACTIVE))
        return enter(io, w, c, SJ_APPLY, flags | SJ_ACTIVE);

    step.index = c->cursor;
    step.direction = SJ_FORWARD;
    step.recipe = recipe;
    if (flags & SJ_HANDOFF) {
        status = gate(io, w, SJ_DEFERRED, c, recipe, &e);
        if (status == SJ_FAILED)
            return reverse_entry(io, w, c, recipe, flags);
        if (status != SJ_PROVED ||
            !inspect(io, w, &step, &o) || o.state != SJ_AFTER ||
            io->effect_barrier(io->ctx, &step) != SIO_OK ||
            !inspect(io, w, &step, &o) || o.state != SJ_AFTER) {
            w->command = owed;
            return SJ_PENDING;
        }
        w->next = *c;
        ++w->next.cursor;
        w->next.flags &= ~(SJ_ACTIVE | SJ_HANDOFF);
        return advance(io, w, c);
    }
    if (c->sequence == SJ_MAX_WORD)
        return SJ_REFUSED;
    status = destination(io, w, c, 1U - c->slot);
    if (status != SJ_OK)
        return status;
    status = effect(io, w, &step, SJ_AFTER);
    if (status != SJ_OK) {
        if (status == SJ_PARTIAL && owed &&
            gate(io, w, SJ_DEFERRED, c, recipe, &e) == SJ_OWED &&
            command_matches(owed, e.command)) {
            status = enter(io, w, c, SJ_APPLY, flags | SJ_HANDOFF);
            if (status != SJ_OK)
                return status;
            w->command = owed;
            return SJ_PENDING;
        }
        if (status == SJ_PARTIAL)
            w->reversing = 1;
        w->command = recipe->recover_command;
        return status;
    }
    w->next = *c;
    ++w->next.cursor;
    w->next.flags &= ~SJ_ACTIVE;
    status = advance(io, w, c);
    if (status != SJ_OK)
        w->command = recipe->recover_command;
    return status;
}

static int trial_step(const SIO *io, SWorkspace *w, SCheckpoint *c,
                      const SRecipe *recipe, SRequest request, int live,
                      const char *command)
{
    SEvidence e;
    int proof, status;

    if (w->slot_state[1U - c->slot] != SLOT_VALID && !w->reversing) {
        w->reversing = 1;
        if (request != SJ_RECOVER) {
            w->command = recipe->recover_command;
            return SJ_PENDING;
        }
    }
    if (request == SJ_RECOVER || w->reversing)
        return reverse_entry(io, w, c, recipe, c->flags);
    if (request == SJ_RESUME ||
        (request == SJ_VERIFY &&
         !command_matches(recipe->trial_command, command))) {
        w->command = recipe->trial_command;
        return w->command ? SJ_PENDING : SJ_HOLD;
    }
    proof = gate(io, w, SJ_PUBLICATION, c, recipe, &e);
    if (proof == SJ_OWED)
        return SJ_HOLD;
    if (proof != SJ_PROVED)
        return reverse_entry(io, w, c, recipe, c->flags);
    proof = gate(io, w, SJ_LIVE, c, recipe, &e);
    if (proof == SJ_OWED) {
        if (!command_matches(handoff_command(recipe, c->cursor), e.command))
            return SJ_HOLD;
        if (!(c->flags & SJ_HANDOFF)) {
            status = enter(io, w, c, SJ_TRIAL, c->flags | SJ_HANDOFF);
            if (status != SJ_OK)
                return status;
        }
        w->command = recipe->trial_command;
        return SJ_PENDING;
    }
    if (proof != SJ_PROVED)
        return reverse_entry(io, w, c, recipe, c->flags);
    if ((!live || (c->flags & SJ_HANDOFF)) && request != SJ_VERIFY) {
        if (!recipe->trial_command || !recipe->trial_command[0])
            return SJ_HOLD;
        w->command = recipe->trial_command;
        return SJ_PENDING;
    }
    return enter(io, w, c, SJ_COMMITTED, c->flags & SJ_RETAINED);
}

static int unwind(const SIO *io, SWorkspace *w, SCheckpoint *c,
                  const SRecipe *recipe, int fallback)
{
    SStep step;
    SObservation o;
    SEvidence e;
    unsigned active = c->flags & SJ_ACTIVE;
    int status;

    w->command = recipe->recover_command;
    if (c->sequence == SJ_MAX_WORD)
        return SJ_REFUSED;
    if (w->slot_state[1U - c->slot] == SLOT_FOREIGN)
        return SJ_HOLD;
    step.direction = SJ_INVERSE;
    step.recipe = recipe;
    w->next = *c;
    if (active || (fallback && c->cursor < c->count)) {
        step.index = c->cursor;
        if (!inspect(io, w, &step, &o))
            return SJ_PENDING;
        status = destination(io, w, c, 1U - c->slot);
        if (status != SJ_OK)
            return status;
        status = effect(io, w, &step, SJ_BEFORE);
        if (status != SJ_OK)
            return status;
        if (active || o.state != SJ_BEFORE)
            return enter(io, w, c, SJ_REVERSE, c->flags & SJ_RETAINED);
    }
    if (!c->cursor) {
        if (gate(io, w, SJ_RESTORED_LIVE, c, recipe, &e) != SJ_PROVED)
            return SJ_PENDING;
        return enter(io, w, c, SJ_RESTORED, c->flags);
    }
    step.index = c->cursor - 1U;
    status = destination(io, w, c, 1U - c->slot);
    if (status != SJ_OK)
        return status;
    status = effect(io, w, &step, SJ_BEFORE);
    if (status != SJ_OK)
        return status;
    --w->next.cursor;
    return advance(io, w, c);
}

static unsigned next_publication(const SCheckpoint *c, const SRecipe *recipe)
{
    unsigned owed = recipe->publication;

    if (c->cursor)
        owed &= ~recipe->follow_on;
    else if (recipe->follow_on)
        owed |= recipe->follow_on;
    else
        return 0;
    owed &= SJ_RETAINED & ~c->flags;
    return owed & SJ_MENU ? SJ_MENU : owed & SJ_GUARD;
}

static const char *publication_command(const SRecipe *recipe, unsigned item)
{
    return item == SJ_MENU ? recipe->menu_command : recipe->guard_command;
}

static int cleanup(const SIO *io, SWorkspace *w, SCheckpoint *c,
                   const SRecipe *recipe)
{
    unsigned other = 1U - c->slot;
    SStep step;
    int status;

    if (c->sequence <= 1 || w->slot_state[other] == SLOT_FOREIGN)
        return SJ_HOLD;
    if (c->sequence == SJ_MAX_WORD)
        return SJ_REFUSED;
    w->next = *c;
    w->next.sequence = c->sequence - 1;
    w->next.slot = other;
    w->next.phase = c->cursor ? SJ_COMMITTED : SJ_RESTORED;
    if (w->slot_state[other] == SLOT_VALID) {
        if (!same_checkpoint(&w->next, &w->pair[other]))
            return SJ_HOLD;
    } else {
        status = destination(io, w, c, other);
        if (status != SJ_OK)
            return status;
        status = write_pair(io, w, &w->next, 0);
        if (status != SJ_OK)
            return status;
    }
    step.recipe = recipe;
    step.direction = SJ_DISCARD;
    for (step.index = 0; step.index < recipe->cleanup_count; ++step.index) {
        status = effect(io, w, &step, SJ_AFTER);
        if (status != SJ_OK)
            return status;
    }
    status = enter(io, w, c, SJ_SETTLED, c->flags);
    if (status == SJ_OK && next_publication(c, recipe)) {
        w->command = publication_command(recipe, next_publication(c, recipe));
        return SJ_PENDING;
    }
    return status;
}

static int delete_one(const SIO *io, SJObject object, SJWord id)
{
    SJWord size;
    int status = io->size(io->ctx, object, id, &size);

    if (status == SIO_MISSING)
        return 1;
    return status == SIO_OK && io->remove(io->ctx, object, id) == SIO_OK &&
           io->namespace_barrier(io->ctx) == SIO_OK &&
           io->size(io->ctx, object, id, &size) == SIO_MISSING;
}

static int retire(const SIO *io, SWorkspace *w, SCheckpoint *c, int residue)
{
    unsigned other = 1U - c->slot;
    int status;

    if (!residue &&
        (!delete_one(io, SJ_SELECTOR, other) || !delete_one(io, SJ_BANK, other) ||
         !delete_one(io, SJ_RECIPE, c->generation) ||
         !delete_one(io, SJ_SELECTOR, c->slot)))
        return SJ_PARTIAL;
    if (!delete_one(io, SJ_BANK, c->slot))
        return SJ_PARTIAL;
    status = select_pair(io, w, &w->scratch);
    return status == SJ_UNUSED ? status : SJ_HOLD;
}

static int child_matches(const SCheckpoint *c, const SRecipe *parent,
                         const SRecipe *child, unsigned item)
{
    SJWord generation = parent->parent_generation;
    SJWord length = parent->parent_length;
    SJWord crc = parent->parent_crc;

    if (!generation) {
        generation = c->generation;
        length = c->recipe_length;
        crc = c->recipe_crc;
    }
    return child && child->follow_on == item &&
           (child->publication & ~item) == (parent->publication & ~c->flags & ~item) &&
           child->pre_run_generation == c->generation &&
           child->parent_generation == generation &&
           child->parent_length == length && child->parent_crc == crc;
}

static int settled(const SIO *io, SWorkspace *w, SCheckpoint *c,
                   const SRecipe *recipe, const SRecipe *child, SRequest request)
{
    unsigned item, flags;
    SEvidence e;
    int proof, status;

    if (c->flags & SJ_TERMINAL)
        return enter(io, w, c, SJ_SETTLED, SJ_TERMINAL | SJ_SECOND);

    item = next_publication(c, recipe);
    if (item) {
        proof = gate(io, w, SJ_FOLLOW, c, child, &e);
        w->command = publication_command(recipe, item);
        if (!w->command)
            return SJ_HOLD;
        if (c->cursor == 0 && recipe->follow_on)
            proof = SJ_RETAIN;
        if (proof == SJ_RETAIN) {
            if (gate(io, w, SJ_KEEP, c, recipe, &e) != SJ_PROVED)
                return SJ_PENDING;
            flags = item;
            if (item == SJ_MENU)
                flags |= (recipe->publication | e.retained) & SJ_GUARD;
            if ((flags & e.retained) != flags ||
                (flags & recipe->retained) != flags)
                return SJ_PENDING;
            status = enter(io, w, c, SJ_SETTLED, c->flags | flags);
            if (status == SJ_OK) {
                w->retained = c->flags & SJ_RETAINED;
                item = next_publication(c, recipe);
                w->command = item ? publication_command(recipe, item) : 0;
                if (item)
                    return SJ_PENDING;
            }
            return status;
        }
        if (request != SJ_START || proof != SJ_PROVED ||
            !child_matches(c, recipe, child, item))
            return SJ_PENDING;
        return admit(io, w, c, child);
    }

    if (request == SJ_START) {
        if (!child || child->follow_on)
            return SJ_REFUSED;
        return admit(io, w, c, child);
    }
    if (c->operation == 3U && c->cursor == c->count &&
        !(c->flags & SJ_RETAINED)) {
        proof = gate(io, w, SJ_RETIRE, c, recipe, &e);
        if (proof == SJ_PROVED) {
            if (SJ_MAX_WORD - c->sequence < 2UL)
                return SJ_REFUSED;
            return enter(io, w, c, SJ_SETTLED, SJ_TERMINAL);
        }
        if (proof == SJ_OWED)
            return SJ_PENDING;
    }
    return SJ_OK;
}

int sj_load(const SIO *io, SWorkspace *w, SCheckpoint *c)
{
    int status = select_pair(io, w, c);
    const SRecipe *recipe = w->bound_recipe;
    unsigned item;
    int alternate;

    w->command = 0;
    w->retained = 0;
    if (status != SJ_OK)
        return status;
    w->retained = c->flags & SJ_RETAINED;
    if (recipe) {
        alternate = w->slot_state[1U - c->slot];
        if (c->phase == SJ_REVERSE || (c->phase == SJ_TRIAL &&
            (w->reversing || alternate != SLOT_VALID)) ||
            (c->phase == SJ_APPLY &&
             (alternate == SLOT_UNREADABLE || alternate == SLOT_MISSING)))
            w->command = recipe->recover_command;
        else if (c->phase == SJ_TRIAL)
            w->command = recipe->trial_command;
        else if (c->flags & SJ_HANDOFF)
            w->command = handoff_command(recipe, c->cursor);
        else if (c->phase == SJ_SETTLED && (item = next_publication(c, recipe)) != 0)
            w->command = publication_command(recipe, item);
    }
    return status;
}

int sj_peer_safe(const SWorkspace *w, const SCheckpoint *c)
{
    unsigned peer;

    if (c->slot >= 2u)
        return 0;
    peer = 1u - c->slot;
    return w->slot_state[c->slot] == SLOT_VALID &&
           w->slot_state[peer] == SLOT_VALID &&
           w->pair[peer].sequence < c->sequence;
}

/* S1 may repair a damaged destination and must still let its existing
 * destination checks classify foreign slots. */
static int s1_peer_usable(const SWorkspace *w, const SCheckpoint *c)
{
    return c->slot < 2u && w->slot_state[1u - c->slot] != SLOT_UNREADABLE &&
           w->slot_state[1u - c->slot] != SLOT_MISSING;
}

int sj_step(const SIO *io, SWorkspace *w, SCheckpoint *c,
            const SRecipe *requested, SRequest request, const char *command)
{
    const SRecipe *recipe = 0;
    int status, live, fallback;

    w->command = 0;
    w->evidence = 0;
    w->retained = 0;
    status = select_pair(io, w, c);
    if (status == SJ_RESIDUE || (status == SJ_OK && (c->flags & SJ_SECOND)))
        return retire(io, w, c, status == SJ_RESIDUE);
    if (status == SJ_UNUSED || (status == SJ_OK && c->phase == SJ_IDLE)) {
        w->reversing = w->attempted = 0;
        status = provision_idle(io, w, c, status);
        if (status != SJ_OK || request != SJ_START)
            return status;
        if (!requested || requested->follow_on)
            return SJ_REFUSED;
        return admit(io, w, c, requested);
    }
    if (status != SJ_OK)
        return status;
    recipe = w->bound_recipe;
    w->retained = c->flags & SJ_RETAINED;
    live = w->live_sequence == c->sequence && w->live_generation == c->generation;
    if (w->attempted) {
        live = acknowledge_attempt(w, c);
        if (!live && (c->phase == SJ_APPLY || c->phase == SJ_TRIAL))
            w->reversing = 1;
        w->attempted = 0;
    }
    if (c->phase >= SJ_REVERSE)
        w->reversing = 0;
    fallback = !s1_peer_usable(w, c);
    switch (c->phase) {
    case SJ_APPLY:
        return apply_step(io, w, c, recipe, request, fallback, live, command);
    case SJ_TRIAL:
        return trial_step(io, w, c, recipe, request, live, command);
    case SJ_REVERSE:
        return unwind(io, w, c, recipe, fallback);
    case SJ_COMMITTED:
    case SJ_RESTORED:
        return enter(io, w, c, SJ_CLEANUP, c->flags);
    case SJ_CLEANUP:
        return cleanup(io, w, c, recipe);
    case SJ_SETTLED:
        return settled(io, w, c, recipe, requested, request);
    default:
        return SJ_HOLD;
    }
}
