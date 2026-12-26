#include <ctype.h>
#include <string.h>
#include "pairing.h"
#include "s2.h"

int s2_fixed_version(const unsigned char *p, unsigned size, S2Version *out)
{
    if (size != 52 || s2_get32(p) != 0xfeef04bdUL ||
        s2_get32(p + 4) != 0x00010000UL)
        return S2_VERSION_UNREADABLE;
    out->ms = s2_get32(p + 8);
    out->ls = s2_get32(p + 12);
    return out->status = S2_VERSION_READABLE;
}

static int read_bytes(const S2Reader *r, SU32 at, void *buf, unsigned count)
{
    return at <= r->length && count <= r->length - at &&
           r->read(r->ctx, at, buf, count) == SIO_OK;
}

static int version_bytes(const S2Reader *r, SU32 at, void *buf, unsigned count,
                         S2Version *out)
{
    if (at > r->length || count > r->length - at)
        return 0;
    if (r->read(r->ctx, at, buf, count) == SIO_OK)
        return 1;
    out->failure = S2_VERSION_ACCESS;
    return 0;
}

/* Windows resource records are absolute file offsets, not LE objects. */
int s2_le_version(const S2Reader *r, S2Version *out)
{
    unsigned char buffer[0xc4];
    SU32 header, at, left, length;
    int selected;
    S2Version found;

    memset(out, 0, sizeof(*out));
    memset(&found, 0, sizeof(found));
    if (r && r->status == SIO_MISSING)
        return out->status = S2_VERSION_ABSENT;
    if (!r || r->status != SIO_OK || !r->read) {
        out->failure = S2_VERSION_ACCESS;
        return S2_VERSION_UNREADABLE;
    }
    out->failure = S2_VERSION_RESOURCE;
    if (r->length > 0x7fffffffUL ||
        !version_bytes(r, 0, buffer, 64, out) || memcmp(buffer, "MZ", 2))
        return S2_VERSION_UNREADABLE;
    header = s2_get32(buffer + 60);
    if (header < 64 || !version_bytes(r, header, buffer, sizeof(buffer), out) ||
        memcmp(buffer, "LE\0\0", 4))
        return S2_VERSION_UNREADABLE;
    at = s2_get32(buffer + 0xb8);
    left = s2_get32(buffer + 0xbc);
    if (at < header + sizeof(buffer) || at > r->length || left > r->length - at)
        return S2_VERSION_UNREADABLE;
    while (left) {
        if (left < 12 || !version_bytes(r, at, buffer, 12, out) ||
            buffer[0] != 255 || buffer[3] != 255)
            return S2_VERSION_UNREADABLE;
        selected = s2_get16(buffer + 1) == 16 && s2_get16(buffer + 4) == 1;
        length = s2_get32(buffer + 8);
        at += 12;
        left -= 12;
        if (length > left)
            return S2_VERSION_UNREADABLE;
        if (selected &&
            (found.status == S2_VERSION_READABLE || length < 72 ||
             !version_bytes(r, at, buffer, 72, out) ||
             s2_get16(buffer) < 72 || s2_get16(buffer) > length ||
             s2_get16(buffer + 2) != 52 ||
             memcmp(buffer + 4, "VS_VERSION_INFO", 16) ||
             s2_fixed_version(buffer + 20, 52, &found) != S2_VERSION_READABLE))
            return S2_VERSION_UNREADABLE;
        at += length;
        left -= length;
    }
    if (found.status == S2_VERSION_READABLE)
        *out = found;
    return out->status;
}

/* The interim parser uses the same restricted line, section, model and HKR
 * grammar. S2 qualifies each admitted effect against the manifest. */
static int same(const char *a, const char *b)
{
    while (*a && toupper((unsigned char)*a) == toupper((unsigned char)*b)) {
        ++a;
        ++b;
    }
    return toupper((unsigned char)*a) == toupper((unsigned char)*b);
}

static char *trim(char *s)
{
    char *end;
    while (*s == ' ' || *s == '\t')
        ++s;
    end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t'))
        *--end = 0;
    return s;
}

static char *split(char **text, int delim)
{
    char *s = *text, *end;
    if (!s)
        return 0;
    end = strchr(s, delim);
    if (end)
        *end++ = 0;
    *text = end;
    return trim(s);
}

static int text_value(const char *s)
{
    unsigned n = strlen(s);
    /* The line scanner has already verified balanced quotes. */
    return n >= 2 && *s == '"' && strcspn(s + 1, "\"%\\") >= n - 2;
}

enum { VER, DEST, DISKS, FILES, MAKER, MODEL, INSTALL, REG, COPY, STRINGS, SECTIONS };
static const char *const sections[] = {
    "Version", "DestinationDirs", "SourceDisksNames", "SourceDisksFiles",
    "Manufacturer", "PLAT", "PLATDEV.Dev", "PLATDEV.AddReg", "PLATDEV.Copy", "Strings"
};

static const char *const rules[SECTIONS][3] = {
    { "Signature=\"$CHICAGO$\"", "Class=System", "Provider=%Provider%" },
    { "DefaultDestDir=11", 0, 0 },
    { "1=%DiskName%,,0", 0, 0 },
    { "PLAT.VXD=1", 0, 0 },
    { "%Provider%=PLAT", 0, 0 },
    { 0, 0, 0 },
    { "CopyFiles=PLATDEV.Copy", "AddReg=PLATDEV.AddReg", 0 },
    { "HKR,,DevLoader,,PLAT.VXD", "HKR,,Options,,\"\"", 0 },
    { "PLAT.VXD", 0, 0 },
    { "Provider", "DiskName", "I2C.Desc" }
};

static int inf_row(char *s, int section, const S2PairSpec *spec,
                   unsigned char *seen, unsigned char *models, int sealed)
{
    unsigned i;
    char *key, *id, *install;
    if (section == MODEL) {
        key = split(&s, '=');
        install = split(&s, ',');
        id = split(&s, ',');
        if (!same(key, "%I2C.Desc%") || !install || !same(install, "PLATDEV.Dev") ||
            !id || s || !*id || strlen(id) < 5 ||
            (strncmp(id, "PCI\\", 4) && strncmp(id, "ACPI\\", 5)) ||
            id[strspn(id, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789\\_&-")] ||
            same(id, "PCI\\CC_0C05"))
            return 0;
        if (sealed) {
            models[0] = 1;
            return 1;
        }
        for (i = 0; i < spec->model_count; ++i) {
            SSpan model = spec->models[i];
            if (model.length == strlen(id) && !memcmp(model.bytes, id, model.length)) {
                if (models[i])
                    return 0;
                models[i] = 1;
                return 1;
            }
        }
        return 0;
    }
    if (section == STRINGS) {
        key = split(&s, '=');
        if (!s || !text_value(trim(s)))
            return 0;
    } else
        key = s;
    for (i = 0; i < 3 && rules[section][i]; ++i)
        if (same(key, rules[section][i])) {
            if (seen[section] & (1u << i))
                return 0;
            seen[section] |= (unsigned char)(1u << i);
            return 1;
        }
    return 0;
}

static int parse_inf(const S2Reader *r, const S2PairSpec *spec, S2Pair *out, int sealed)
{
    unsigned char seen[SECTIONS];
    unsigned used = 0, physical = 0, flags = 0, i, n, j, mask;
    int section = -1, cr = 0, quote = 0, comment = 0;
    SU32 at = 0;
    char *s, *end;
    char c;

    if (r->status != SIO_OK || !r->read || !r->length || r->length > 65535UL ||
        (!sealed && (!spec->models || !spec->model_count || spec->model_count > S2_PAIR_MODELS)))
        return 0;
    memset(seen, 0, sizeof(seen));
    memset(out->models, 0, sealed ? 1u : spec->model_count);
    while (at <= r->length) {
        n = r->length - at > sizeof(out->chunk) ? sizeof(out->chunk) :
            (unsigned)(r->length - at);
        if (n && !read_bytes(r, at, out->chunk, n))
            return 0;
        at += n ? n : 1;
        for (j = 0; j < (n ? n : 1); ++j) {
            c = n ? out->chunk[j] : '\n';
            if (cr && (c != '\n' || !n))
                return 0;
            if (c == '\r') {
                cr = 1;
                continue;
            }
            if (c != '\n') {
                if (++physical >= sizeof(out->line) || (c != '\t' && (c < ' ' || c > '~')))
                    return 0;
                if (!quote && c == ';')
                    comment = 1;
                if (!comment) {
                    if (c == '"')
                        quote = !quote;
                    out->line[used++] = c;
                }
                continue;
            }
            if (quote)
                return 0;
            out->line[used] = 0;
            s = trim(out->line);
            cr = comment = 0;
            used = physical = 0;
            if (!*s)
                continue;
            end = s + strlen(s) - 1;
            if (*end == '\\')
                return 0;
            if (*s == '[' && *end == ']') {
                *end = 0;
                for (i = 0; i < SECTIONS && !same(s + 1, sections[i]); ++i)
                    ;
                if (i == SECTIONS || (flags & (1u << i)))
                    return 0;
                flags |= 1u << i;
                section = (int)i;
            } else if (section < 0 || !inf_row(s, section, spec, seen, out->models, sealed))
                return 0;
        }
    }
    if (flags != (1u << SECTIONS) - 1)
        return 0;
    for (i = 0; i < SECTIONS; ++i) {
        mask = 0;
        for (j = 0; j < 3 && rules[i][j]; ++j)
            mask |= 1u << j;
        if (i == REG)
            mask &= 1u; /* Options may be absent or the single empty REG_SZ. */
        if ((seen[i] & mask) != mask)
            return 0;
    }
    for (i = 0; i < (sealed ? 1u : spec->model_count); ++i)
        if (!out->models[i])
            return 0;
    return 1;
}

int s2_pair_inf(const S2Reader *r, const S2PairSpec *spec, S2Pair *out)
{
    return parse_inf(r, spec, out, 0);
}

static int exact_pair(const S2IO *io, const SManifest *m, const S2PairSpec *spec,
                      S2Pair *out, int sealed, S2PairUse use, void *context)
{
    S2Path image, inf;
    S2Reader vxd, text;
    SSpan hash;
    int valid = 0;
    S2Version native;

    if (!io->pair_open || !io->pair_close || !spec->directory.length ||
        !spec->directory.bytes || !m->flat_provider.image_hash.length ||
        !spec->inf_hash.length || m->flat_provider.kind != SP_PROVIDER_VXD ||
        m->i2c_binding != SP_I2C_FLAT_SUFFIX)
        return SP_PREREQUISITE;
    out->version.status = S2_VERSION_UNREADABLE;
    image.directory = inf.directory = spec->directory;
    image.name.bytes = "PLAT.VXD";
    image.name.length = 8;
    inf.name.bytes = "PLATDEV.INF";
    inf.name.length = 11;
    memset(&vxd, 0, sizeof(vxd));
    memset(&text, 0, sizeof(text));
    memset(&hash, 0, sizeof(hash));
    if (io->pair_open(io->ctx, &image, &vxd, &hash) != SIO_OK)
        return SP_PREREQUISITE;
    if (!s2_equal(hash, m->flat_provider.image_hash))
        goto close_image;
    memset(&hash, 0, sizeof(hash));
    if (io->pair_open(io->ctx, &inf, &text, &hash) != SIO_OK)
        goto close_image;
    valid = s2_equal(hash, spec->inf_hash) &&
            s2_le_version(&vxd, &out->version) == S2_VERSION_READABLE &&
            sp_flat_suffix_row(&m->flat_provider) &&
            !s2_version_compare(&out->version, m->flat_provider.version_ms,
                                m->flat_provider.version_ls) &&
            parse_inf(&text, spec, out, sealed);
    if (valid && io->version_api)
        valid = s2_win_version(io, &image, &native) == S2_VERSION_READABLE &&
                !s2_version_compare(&native, out->version.ms, out->version.ls);
    if (valid && use)
        valid = use(context, &inf, &vxd, &text) == SIO_OK;
    if (io->pair_close(io->ctx, &text) != SIO_OK)
        valid = 0;
close_image:
    if (io->pair_close(io->ctx, &vxd) != SIO_OK)
        valid = 0;
    return valid ? SP_OK : SP_PREREQUISITE;
}

int s2_pair(const S2Media *media, const S2IO *io, S2Pair *out)
{
    if (!media || !io || !out || !media->pair9x || !media->manifest ||
        !s2_equal(media->pair9x->directory, media->manifest->source))
        return SP_PREREQUISITE;
    return exact_pair(io, media->manifest, media->pair9x, out, 0, 0, 0);
}

typedef struct {
    const S2StageIO *io;
    SJWord generation;
    S2Reader manifest;
    const SPlan *plan;
} SourceCopy;

static int copy_pair(void *opaque, const S2Path *inf, const S2Reader *image,
                     const S2Reader *text)
{
    SourceCopy *copy = opaque;

    return copy->io->copy(copy->io->ctx, copy->generation, inf, image, text,
                          &copy->manifest);
}

static int use_staged_pair(const S2IO *, const SManifest *, const SPlan *,
                           SJWord, S2Pair *, S2PairUse, void *, SourceCopy *);

static int prepare_incoming(void *opaque, const S2Path *inf,
                            const S2Reader *image, const S2Reader *text)
{
    SourceCopy *copy = opaque;

    if (copy->io->edge(copy->io->ctx, S2_STAGE_PREPARE, copy->generation,
                        copy->plan, 0) != SIO_OK)
        return SIO_UNREADABLE;
    return copy->io->incoming(copy->io->ctx, copy->generation, inf, image, text,
                              &copy->manifest);
}

int s2_stage_media(const S2IO *io, const S2Media *media, const SPlan *plan,
                   SJWord generation, S2Pair *pair)
{
    SourceCopy copy;
    S2StageEdge edge;
    int status;

    copy.io = io->stage;
    copy.generation = generation;
    copy.plan = plan;
    if (!generation || !copy.io || !copy.io->edge || !copy.io->copy ||
        !copy.io->incoming || !s2_image_sequence(plan, generation) ||
        !io->pair_manifest || !io->pair_close || !media || !media->pair9x ||
        !media->manifest || !s2_equal(media->manifest->source, media->pair9x->directory) ||
        !s2_equal(media->manifest->identity, plan->manifest) ||
        !s2_equal(media->manifest->source, plan->source))
        return SIO_FOREIGN;
    for (edge = S2_STAGE_RESERVE; edge <= S2_STAGE_OWN; ++edge)
        if (copy.io->edge(copy.io->ctx, edge, generation, plan, 0) != SIO_OK)
            return SIO_UNREADABLE;
    if (io->pair_manifest(io->ctx, plan, media->pair9x->directory, &copy.manifest) != SIO_OK)
        return SIO_FOREIGN;
    status = exact_pair(io, media->manifest, media->pair9x, pair, 0, copy_pair, &copy);
    if (io->pair_close(io->ctx, &copy.manifest) != SIO_OK || status != SP_OK)
        return SIO_FOREIGN;
    if (use_staged_pair(io, media->manifest, plan, generation, pair,
                        prepare_incoming, &copy, &copy) != SP_OK ||
        copy.io->edge(copy.io->ctx, S2_STAGE_VERIFY, generation, plan, 0) != SIO_OK)
        return SIO_UNREADABLE;
    return SIO_OK;
}

static int use_staged_pair(const S2IO *io, const SManifest *m, const SPlan *plan,
                           SJWord generation, S2Pair *out, S2PairUse use,
                           void *ctx, SourceCopy *copy)
{
    S2PairSpec spec;
    S2Reader manifest;
    int status;

    memset(&spec, 0, sizeof(spec));
    if (!generation || !plan->pair_image.length || !m ||
        !s2_equal(m->flat_provider.image_hash, plan->pair_image) ||
        !io->pair_stage || !io->pair_manifest || !io->pair_close ||
        io->pair_stage(io->ctx, generation, &spec.directory) != SIO_OK ||
        io->pair_manifest(io->ctx, plan, spec.directory, &manifest) != SIO_OK)
        return SP_PREREQUISITE;
    if (copy)
        copy->manifest = manifest;
    spec.inf_hash = plan->pair_inf;
    status = exact_pair(io, m, &spec, out, 1, use, ctx);
    if (io->pair_close(io->ctx, &manifest) != SIO_OK)
        status = SP_PREREQUISITE;
    return status;
}

int s2_use_staged_pair(const S2IO *io, const SManifest *m, const SPlan *plan,
                       SJWord generation, S2Pair *out, S2PairUse use, void *ctx)
{
    return use_staged_pair(io, m, plan, generation, out, use, ctx, 0);
}

int s2_staged_pair(const S2IO *io, const SManifest *m, const SPlan *plan,
                   SJWord generation, S2Pair *out)
{
    if (!plan->pair_image.length)
        return SP_OK;
    return s2_use_staged_pair(io, m, plan, generation, out, 0, 0);
}
