#include <string.h>
#include "s2.h"

int s2_bridge_run(const S2BridgeIO *io, const S2Target *target, S2Live *live,
                  int *authority)
{
    unsigned char wire[S2_BRIDGE_BYTES];
    char tail[127];
    SSpan path;
    S2BridgeKey key;
    S2FileNonce nonces[S2_RSV_FILES];
    unsigned length;
    int valid = 0, state, locked = 1;
    int writer = authority && *authority;

    memset(live, 0, sizeof(*live));
    if (!io || !io->begin || !io->inspect || !io->write || !io->random ||
        !io->barrier || !io->delegate || !io->launch || !io->reacquire ||
        !io->unchanged || !io->reply || !io->cleanup || !io->end ||
        !io->lock_path || !io->recover ||
        io->begin(io->ctx, target, &key) != SIO_OK)
        return SP_PREREQUISITE;

    /* Begin holds the target mutex and scratch exclusion. The adapter
     * qualifies an orphaned retirement suffix without recreating its lock. */
    state = io->inspect(io->ctx);
    if (state == SJ_INCOMPLETE || state == SJ_AFTER) {
        if (io->recover(io->ctx) != SIO_OK || io->barrier(io->ctx) != SIO_OK)
            goto done;
        state = io->inspect(io->ctx);
    }
    if (state != SJ_BEFORE)
        goto done;
    memset(&path, 0, sizeof(path));
    if (!s2_bridge_request(&key, wire) || io->lock_path(io->ctx, &path) != SIO_OK ||
        !s2_probe_tail(wire, path, tail, sizeof(tail)) ||
        io->random(io->ctx, nonces, sizeof(nonces)) != SIO_OK)
        goto done;
    if (io->write(io->ctx, &key, wire, sizeof(wire), nonces) != SIO_OK ||
        io->barrier(io->ctx) != SIO_OK || io->inspect(io->ctx) != SJ_AFTER)
        goto cleanup;
    if (authority)
        *authority = 0;
    locked = 0;
    if (io->delegate(io->ctx) != SIO_OK)
        goto done;
    state = io->launch(io->ctx, tail);
    if (state == SIO_UNREADABLE || io->reacquire(io->ctx) != SIO_OK)
        goto done;
    locked = 1;
    length = sizeof(wire);
    if (io->unchanged(io->ctx, target, &key) != SIO_OK ||
        io->inspect(io->ctx) != SJ_AFTER)
        goto done;
    if (state == SIO_OK && io->barrier(io->ctx) == SIO_OK &&
        io->reply(io->ctx, wire, &length) == SIO_OK)
        valid = s2_bridge_unpack(&key, wire, length, live);

cleanup:
    state = io->inspect(io->ctx);
    if (state == SJ_AFTER || state == SJ_INCOMPLETE) {
        if (io->cleanup(io->ctx) != SIO_OK || io->barrier(io->ctx) != SIO_OK)
            valid = 0;
    }
    if (io->inspect(io->ctx) != SJ_BEFORE)
        valid = 0;
done:
    io->end(io->ctx, locked, writer && (valid || (authority && *authority)));
    if (writer && valid)
        *authority = 1;
    if (!valid)
        memset(live, 0, sizeof(*live));
    return valid ? SP_OK : SP_PREREQUISITE;
}

int s2_bridge(const S2BridgeIO *io, const S2Target *target, S2Live *live)
{
    return s2_bridge_run(io, target, live, 0);
}

int s2_probe_tail(const unsigned char *request, SSpan lock, char *tail,
                  unsigned capacity)
{
    static const char hex[] = "0123456789ABCDEF";
    S2BridgeKey key;
    unsigned i, n = 0;

    if (!request || !tail || lock.length > 40u ||
        (lock.length && !s2_absolute83(lock)) ||
        capacity < 86u + (lock.length ? 1u + lock.length : 0u) ||
        !s2_bridge_request_key(request, S2_BRIDGE_BYTES, &key))
        return 0;
    tail[n++] = ' ';
    for (i = 0; i < S2_BRIDGE_BYTES; ++i) {
        tail[n++] = hex[request[i] >> 4];
        tail[n++] = hex[request[i] & 15u];
    }
    if (lock.length) {
        tail[n++] = ' ';
        memcpy(tail + n, lock.bytes, lock.length);
        n += lock.length;
    }
    tail[n] = 0;
    return 1;
}

static int digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

int s2_probe_child(const S2BridgeChild *io, const S2Probe *probe, SSpan argument,
                   SSpan lock)
{
    unsigned char request[S2_BRIDGE_BYTES], data[S2_BRIDGE_BYTES];
    S2BridgeKey key;
    S2Live live;
    unsigned i;
    int high, low, result = SIO_FOREIGN, shared = 0;

    if (!io || !probe || !io->reservation || !io->open_shared || !io->open_scratch ||
        !io->read || !io->write_reply || !io->close_scratch || !io->close_shared ||
        !argument.bytes || argument.length != 84u ||
        (lock.length && (lock.length > 40u || !s2_absolute83(lock))))
        return SIO_FOREIGN;
    for (i = 0; i < sizeof(request); ++i) {
        high = digit(argument.bytes[2u * i]);
        low = digit(argument.bytes[2u * i + 1u]);
        if (high < 0 || low < 0)
            return SIO_FOREIGN;
        request[i] = (unsigned char)(16 * high + low);
    }
    if (!s2_bridge_request_key(request, sizeof(request), &key) ||
        io->reservation(io->ctx, &key, lock, 0) != SIO_OK)
        return SIO_FOREIGN;
    if (lock.length) {
        if (io->open_shared(io->ctx, lock) != SIO_OK)
            return SIO_FOREIGN;
        shared = 1;
    }
    if (io->open_scratch(io->ctx) != SIO_OK)
        goto done;
    if (io->reservation(io->ctx, &key, lock, 1) != SIO_OK ||
        io->read(io->ctx, S2_PROBE_OWN, data, sizeof(data)) != SIO_OK ||
        memcmp(request, data, sizeof(data)) ||
        io->read(io->ctx, S2_PROBE_REQ, data, sizeof(data)) != SIO_OK ||
        memcmp(request, data, sizeof(data)) ||
        io->read(io->ctx, S2_PROBE_RPL, data, sizeof(data)) != SIO_OK)
        goto scratch;
    for (i = 0; i < sizeof(data); ++i)
        if (data[i])
            goto scratch;
    s2_probe(probe, &live);
    if (s2_bridge_pack(&key, &live, data))
        result = io->write_reply(io->ctx, data, sizeof(data));
scratch:
    if (io->close_scratch(io->ctx) != SIO_OK)
        result = SIO_UNREADABLE;
done:
    if (shared && io->close_shared(io->ctx) != SIO_OK)
        result = SIO_UNREADABLE;
    return result;
}

int s2_scratch_retire(const S2ScratchRetire *io, unsigned removed)
{
    if (!io || !io->prefix || !io->remove || !io->barrier ||
        removed > S2_SCRATCH_DIRECTORY + 1u ||
        io->prefix(io->ctx, removed) != SIO_OK)
        return SIO_FOREIGN;
    while (removed <= S2_SCRATCH_DIRECTORY) {
        if (io->remove(io->ctx, (S2ScratchName)removed) != SIO_OK ||
            io->barrier(io->ctx) != SIO_OK ||
            io->prefix(io->ctx, removed + 1u) != SIO_OK)
            return SIO_UNREADABLE;
        ++removed;
    }
    return SIO_OK;
}

static const char *const scratch_names[S2_RSV_FILES] = {
    "S2PROBE.LCK", "S2PROBE.RSV", "S2PROBE.OWN", "S2PROBE.REQ", "S2PROBE.RPL"
};

static void rsv_word(unsigned char *, unsigned, SU32);
static int rsv_span(const unsigned char *, unsigned, unsigned *, SSpan *);

void s2_file_identity(unsigned char *out, SU32 serial, SU32 high, SU32 low,
                      SU32 created_low, SU32 created_high)
{
    rsv_word(out, 4u, serial);
    rsv_word(out + 4, 4u, high);
    rsv_word(out + 8, 4u, low);
    rsv_word(out + 12, 4u, created_low);
    rsv_word(out + 16, 4u, created_high);
}

void s2_directory_identity(unsigned char *out, SU32 serial, SU32 created_low,
                           SU32 created_high, SU32 attributes)
{
    rsv_word(out, 4u, serial);
    rsv_word(out + 4, 4u, created_low);
    rsv_word(out + 8, 4u, created_high);
    rsv_word(out + 12, 4u, attributes);
}

static int rsv_file_id(SSpan id)
{
    return id.length == S2_FILE_IDENTITY && id.bytes &&
           (s2_get32((const unsigned char *)id.bytes + 12) ||
            s2_get32((const unsigned char *)id.bytes + 16));
}

int s2_rsv_journal(SSpan journal, S2JournalPin *pins, unsigned capacity)
{
    static const char *const suffixes[S2_RSV_JOURNAL] = {
        "\\JNL0\\SEL.DAT", "\\JNL0\\REC.DAT", "\\JNL1\\SEL.DAT", "\\JNL1\\REC.DAT"
    };
    const unsigned char *p = (const unsigned char *)journal.bytes;
    const unsigned suffix_size = sizeof("\\JNL0\\SEL.DAT") - 1u;
    SSpan root = { 0, 0 };
    S2JournalPin pin;
    unsigned at = 0, i, prefix;

    if (!p || (pins && capacity < S2_RSV_JOURNAL))
        return -1;
    for (i = 0; i < S2_RSV_JOURNAL; ++i) {
        if (!rsv_span(p, journal.length, &at, &pin.path) ||
            !rsv_span(p, journal.length, &at, &pin.identity) ||
            !rsv_span(p, journal.length, &at, &pin.content) ||
            !s2_absolute83(pin.path) || pin.path.length < 2u + suffix_size ||
            ((pin.identity.length || pin.content.length) &&
             (!rsv_file_id(pin.identity) ||
              pin.content.length != (i % 2u ? SJ_BANK_SIZE : SJ_SELECTOR_SIZE))))
            return -1;
        prefix = pin.path.length - suffix_size;
        if (memcmp(pin.path.bytes + prefix, suffixes[i], suffix_size))
            return -1;
        if (!i) {
            root.bytes = pin.path.bytes;
            root.length = prefix;
        } else if (prefix != root.length || memcmp(pin.path.bytes, root.bytes, prefix))
            return -1;
        if (pins)
            pins[i] = pin;
    }
    return at == journal.length ? (int)S2_RSV_JOURNAL : -1;
}

static int rsv_shape(const S2Reservation *r)
{
    unsigned i, j, n;

    if (!r->key.nonce || !r->key.target || !r->key.boot || !r->target.length ||
        !r->boot.length || !r->volume.length || !r->parent.length ||
        r->directory.length != S2_DIRECTORY_IDENTITY ||
        !s2_absolute83(r->scratch) || (r->shared_path.length != 0) != (r->shared_identity.length != 0) ||
        (r->shared_path.length &&
         (r->shared_path.length > 40u || !s2_absolute83(r->shared_path) ||
          !rsv_file_id(r->shared_identity))) ||
        s2_rsv_journal(r->journal, 0, 0) < 0)
        return 0;
    n = r->scratch.length;
    for (i = 0; i < S2_RSV_FILES; ++i) {
        if (r->paths[i].length != n + 12u || !s2_absolute83(r->paths[i]) ||
            !rsv_file_id(r->identities[i]) ||
            memcmp(r->paths[i].bytes, r->scratch.bytes, n) ||
            r->paths[i].bytes[n] != '\\' ||
            memcmp(r->paths[i].bytes + n + 1u, scratch_names[i], 11u) ||
            s2_equal(r->paths[i], r->shared_path))
            return 0;
        for (j = 0; j < i; ++j)
            if (!memcmp(r->identities[i].bytes, r->identities[j].bytes, S2_FILE_TUPLE))
                return 0;
    }
    return 1;
}

static void rsv_word(unsigned char *p, unsigned n, SU32 value)
{
    unsigned i;

    for (i = 0; i < n; ++i)
        p[i] = (unsigned char)(value >> (8u * i));
}

static int rsv_field(unsigned char *out, unsigned cap, unsigned *at, SSpan field)
{
    if (cap - *at < 2u || field.length > cap - *at - 2u ||
        (field.length && !field.bytes))
        return 0;
    rsv_word(out + *at, 2u, field.length);
    *at += 2u;
    if (field.length)
        memcpy(out + *at, field.bytes, field.length);
    *at += field.length;
    return 1;
}

unsigned s2_rsv_encode(const S2Reservation *r, unsigned char *out, unsigned cap)
{
    unsigned i, at = 20u;

    if (!r || !out || cap < 24u || cap > S2_RSV_MAX || !rsv_shape(r))
        return 0;
    cap -= 4u;
    if (!rsv_field(out, cap, &at, r->target) || !rsv_field(out, cap, &at, r->boot) ||
        !rsv_field(out, cap, &at, r->volume) || !rsv_field(out, cap, &at, r->parent) ||
        !rsv_field(out, cap, &at, r->directory) || !rsv_field(out, cap, &at, r->scratch) ||
        !rsv_field(out, cap, &at, r->shared_path) || !rsv_field(out, cap, &at, r->shared_identity) ||
        !rsv_field(out, cap, &at, r->journal))
        return 0;
    for (i = 0; i < S2_RSV_FILES; ++i) {
        if (!rsv_field(out, cap, &at, r->paths[i]) ||
            !rsv_field(out, cap, &at, r->identities[i]) ||
            cap - at < S2_RSV_NONCE_BYTES)
            return 0;
        memcpy(out + at, r->nonces[i].bytes, S2_RSV_NONCE_BYTES);
        at += S2_RSV_NONCE_BYTES;
    }
    memcpy(out, "S2RS", 4);
    rsv_word(out + 4, 2u, S2_RSV_VERSION);
    rsv_word(out + 6, 2u, at + 4u);
    rsv_word(out + 8, 4u, r->key.nonce);
    rsv_word(out + 12, 4u, r->key.target);
    rsv_word(out + 16, 4u, r->key.boot);
    rsv_word(out + at, 4u, sj_crc32(0, out, at));
    return at + 4u;
}

static int rsv_span(const unsigned char *p, unsigned end, unsigned *at, SSpan *span)
{
    unsigned length;

    if (end - *at < 2u)
        return 0;
    length = s2_get16(p + *at);
    *at += 2u;
    if (length > end - *at)
        return 0;
    span->bytes = (const char *)p + *at;
    span->length = length;
    *at += length;
    return 1;
}

int s2_rsv_decode(const unsigned char *p, unsigned n, S2Reservation *r)
{
    unsigned i, at = 20u;

    if (!p || !r || n < 24u || n > S2_RSV_MAX || memcmp(p, "S2RS", 4) ||
        s2_get16(p + 4) != S2_RSV_VERSION || s2_get16(p + 6) != n ||
        s2_get32(p + n - 4u) != sj_crc32(0, p, n - 4u))
        return 0;
    n -= 4u;
    r->key.nonce = s2_get32(p + 8);
    r->key.target = s2_get32(p + 12);
    r->key.boot = s2_get32(p + 16);
    if (!rsv_span(p, n, &at, &r->target) || !rsv_span(p, n, &at, &r->boot) ||
        !rsv_span(p, n, &at, &r->volume) || !rsv_span(p, n, &at, &r->parent) ||
        !rsv_span(p, n, &at, &r->directory) || !rsv_span(p, n, &at, &r->scratch) ||
        !rsv_span(p, n, &at, &r->shared_path) || !rsv_span(p, n, &at, &r->shared_identity) ||
        !rsv_span(p, n, &at, &r->journal))
        return 0;
    for (i = 0; i < S2_RSV_FILES; ++i) {
        if (!rsv_span(p, n, &at, &r->paths[i]) || !rsv_span(p, n, &at, &r->identities[i]) ||
            n - at < S2_RSV_NONCE_BYTES)
            return 0;
        memcpy(r->nonces[i].bytes, p + at, S2_RSV_NONCE_BYTES);
        at += S2_RSV_NONCE_BYTES;
    }
    return at == n && rsv_shape(r);
}
