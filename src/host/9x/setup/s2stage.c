#include <string.h>
#include "s2.h"

const char s2_staging_residue[] = "Unverified staging residue (DRAFT)";

int s2_generation_name(char prefix, SJWord generation, char *name)
{
    static const char digits[] = "0123456789ABCDEF";
    unsigned i;

    if (!generation || !name || (prefix != 'G' && prefix != 'O' &&
        prefix != 'V' && prefix != 'T'))
        return 0;
    name[0] = prefix;
    for (i = 0; i < 7u; ++i)
        name[i + 1u] = digits[(generation >> (28u - 4u * i)) & 15u];
    name[8] = '.';
    name[9] = digits[generation & 15u];
    name[10] = 0;
    return 1;
}

static int nibble(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static unsigned octet(const char *s)
{
    return (unsigned)(16 * nibble(s[0]) + nibble(s[1]));
}

static SU32 little(const char *s, unsigned count)
{
    SU32 value = 0;
    unsigned i;

    for (i = 0; i < count; ++i)
        value |= (SU32)octet(s + 2u * i) << (8u * i);
    return value;
}

int s2_image_slot(SSpan text, unsigned index, S2ImageSlot *slot)
{
    static const char *const tags[] = {
        "SRC-BEFORE=", "DST-BEFORE=", "SRC-AFTER=", "DST-AFTER="
    };
    const char *s;
    unsigned i, n, tag;
    unsigned char c;

    if (index >= 4u || !text.bytes || !slot)
        return 0;
    memset(slot, 0, sizeof(*slot));
    tag = (unsigned)strlen(tags[index]);
    if (text.length < tag + 28u || memcmp(text.bytes, tags[index], tag))
        return 0;
    s = text.bytes + tag;
    for (i = tag; i < text.length; ++i)
        if (nibble(text.bytes[i]) < 0)
            return 0;
    if (octet(s) != 1u || octet(s + 2) > 1u)
        return 0;
    slot->present = octet(s + 2);
    n = (unsigned)little(s + 4, 2u);
    if (!n || n > (text.length - tag - 28u) / 2u ||
        text.length - tag - 28u - 2u * n != (slot->present ? 146u : 0u))
        return 0;
    slot->volume.bytes = s + 8;
    slot->volume.length = 2u * n;
    for (i = 0; i < n; ++i) {
        c = (unsigned char)octet(slot->volume.bytes + 2u * i);
        if (c < 32u || c > 126u)
            return 0;
    }
    s += 8u + 2u * n;
    slot->parent = little(s, 4u);
    slot->sector = little(s + 8, 4u);
    slot->offset = (unsigned)little(s + 16, 2u);
    if (!slot->sector ||
        slot->parent < 2u ||
        slot->offset >= 512u || (slot->offset & 31u))
        return 0;
    if (slot->present) {
        slot->attributes = octet(s + 20);
        slot->length = little(s + 22, 4u);
        slot->cluster = little(s + 30, 4u);
        slot->chain_hash.bytes = s + 38;
        slot->file_hash.bytes = s + 102;
        slot->chain_hash.length = slot->file_hash.length = 64u;
        if ((slot->attributes & ~0x27u) || !slot->length || slot->cluster < 2u ||
            slot->cluster > 0x0FFFFFF6UL)
            return 0;
    }
    return 1;
}

static int suffix(SSpan path, unsigned directory, const char *name)
{
    unsigned n = (unsigned)strlen(name);

    return path.length == directory + n && !memcmp(path.bytes + directory, name, n);
}

/* The canonical image directory is SYSTEM under the selected tree. */
static int image_directory(SSpan path, unsigned directory, SSpan installation)
{
    return installation.length && installation.bytes &&
           directory == installation.length + 8u &&
           !memcmp(path.bytes, installation.bytes, installation.length) &&
           !memcmp(path.bytes + installation.length, "\\SYSTEM\\", 8u);
}

int s2_image_move(const SEffect *effect, SSpan volume, SSpan installation,
                  SJWord generation)
{
    const SObject *o = &effect->forward.object;
    S2ImageSlot old, empty, removed, moved;
    unsigned i, directory = 0, other = 0;
    char sibling[11];
    int save;

    if (effect->rule.length != 13u || memcmp(effect->rule.bytes, "image-publish", 13u) ||
        o->kind != SP_FAT_RENAME || o->scope != SP_INSTANCE ||
        !s2_absolute83(o->object) || !s2_absolute83(o->field) ||
        effect->dependency_count != 4u || !effect->dependencies ||
        effect->forward.before.presence != SP_PRESENT ||
        effect->forward.after.presence != SP_ABSENT ||
        effect->child_count || effect->inverse_child_count)
        return 0;
    for (i = 0; i < o->object.length; ++i)
        if (o->object.bytes[i] == '\\')
            directory = i + 1u;
    for (i = 0; i < o->field.length; ++i)
        if (o->field.bytes[i] == '\\')
            other = i + 1u;
    if (directory != other || memcmp(o->object.bytes, o->field.bytes, directory) ||
        !image_directory(o->object, directory, installation))
        return 0;
    save = suffix(o->object, directory, "PLAT.VXD");
    if ((!save && !suffix(o->field, directory, "PLAT.VXD")) ||
        !s2_generation_name(save ? 'O' : 'V', generation, sibling) ||
        !suffix(save ? o->field : o->object, directory, sibling) ||
        !s2_image_slot(effect->dependencies[0], 0u, &old) ||
        !s2_image_slot(effect->dependencies[1], 1u, &empty) ||
        !s2_image_slot(effect->dependencies[2], 2u, &removed) ||
        !s2_image_slot(effect->dependencies[3], 3u, &moved) ||
        !old.present || empty.present || removed.present || !moved.present ||
        old.parent != moved.parent || old.parent != empty.parent ||
        old.parent != removed.parent || old.cluster != moved.cluster ||
        old.attributes != moved.attributes || old.length != moved.length ||
        !s2_equal(old.chain_hash, moved.chain_hash) ||
        !s2_equal(old.file_hash, moved.file_hash) ||
        !s2_equal(old.volume, empty.volume) || !s2_equal(old.volume, removed.volume) ||
        !s2_equal(old.volume, moved.volume) ||
        volume.length != old.volume.length / 2u)
        return 0;
    for (i = 0; i < volume.length; ++i)
        if ((unsigned char)volume.bytes[i] != octet(old.volume.bytes + 2u * i))
            return 0;
    return save ? 1 : 2;
}

static SSpan image_basename(SSpan path)
{
    unsigned i;

    for (i = path.length; i; --i)
        if (path.bytes[i - 1u] == '\\' || path.bytes[i - 1u] == ':')
            break;
    if (i)
        path.bytes += i;
    path.length -= i;
    return path;
}

static int touches_image(const SObject *o, const SObject *image)
{
    if (o->kind != SP_FLAT_FILE && o->kind != SP_FLAT_ATTRS &&
        o->kind != SP_FAT_RENAME)
        return 0;
    return s2_equal(image_basename(o->object), image_basename(image->object)) ||
           s2_equal(image_basename(o->object), image_basename(image->field)) ||
           (o->kind == SP_FAT_RENAME &&
            (s2_equal(image_basename(o->field), image_basename(image->object)) ||
             s2_equal(image_basename(o->field), image_basename(image->field))));
}

static int effect_touches_image(const SEffect *e, const SObject *image)
{
    unsigned i;

    if (touches_image(&e->forward.object, image))
        return 1;
    for (i = 0; i < e->child_count; ++i)
        if (touches_image(&e->children[i].object, image))
            return 1;
    return 0;
}

int s2_image_sequence(const SPlan *plan, SJWord generation)
{
    unsigned i, j, moves = 0;
    int previous = 0, move;
    const SEffect *e;
    S2ImageSlot prior, next;

    for (i = 0; i < plan->effect_count; ++i) {
        e = plan->effects + i;
        if (e->rule.length != 13u || memcmp(e->rule.bytes, "image-publish", 13u)) {
            if (previous == 1)
                return 0;
            continue;
        }
        move = s2_image_move(e, plan->target.volume, plan->target.installation, generation);
        if (!move || moves >= 2u || (moves && (previous != 1 || move != 2)) ||
            (previous == 1 &&
             (!s2_equal(e[-1].forward.object.object, e->forward.object.field) ||
              !s2_image_slot(e[-1].dependencies[2], 2u, &prior) ||
              !s2_image_slot(e->dependencies[1], 1u, &next) ||
              prior.parent != next.parent || prior.sector != next.sector ||
              prior.offset != next.offset)))
            return 0;
        for (j = 0; j < plan->effect_count; ++j) {
            const SEffect *other = plan->effects + j;

            if (j != i && !(other->rule.length == 13u &&
                            !memcmp(other->rule.bytes, "image-publish", 13u)) &&
                effect_touches_image(other, &e->forward.object))
                return 0;
        }
        for (j = 0; j < plan->cleanup_count; ++j)
            if (effect_touches_image(plan->cleanup + j, &e->forward.object))
                return 0;
        previous = move;
        ++moves;
    }
    return previous != 1;
}

int s2_retire_generation(const S2StageIO *io, SJWord generation)
{
    S2StageEdge edge;
    int status;

    if (!io || !io->edge || !io->unreferenced || !generation ||
        io->unreferenced(io->ctx, generation) != SIO_OK)
        return SIO_FOREIGN;
    for (edge = S2_STAGE_RETIRE; edge <= S2_STAGE_CLEAR; ++edge) {
        status = io->edge(io->ctx, edge, generation, 0, 0);
        if (status != SIO_OK)
            return status;
    }
    return SIO_OK;
}
