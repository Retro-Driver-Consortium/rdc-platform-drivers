#include <string.h>
#include "s2.h"
#include "../inc/platid.h"

unsigned s2_get16(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

SU32 s2_get32(const unsigned char *p)
{
    return (SU32)s2_get16(p) | ((SU32)s2_get16(p + 2) << 16);
}

#define S2_DOS_VER_INPUT        0x0122u
#define S2_DOS_VER_CLIENT_FREE  0x0123u

int s2_dos_pair_accepted(unsigned version, SU32 caps, int *live_input)
{
    int accepted =
        (version == S2_DOS_VER_INPUT &&
         (caps == 0x8000001fUL || caps == 0x8000003fUL || caps == 0x8000007fUL)) ||
        (version == S2_DOS_VER_CLIENT_FREE &&
         (caps == 0x8000000eUL || caps == 0x8000002eUL || caps == 0x8000006eUL));

    /* The client-free pair qualifies without platform input routes. */
    if (live_input)
        *live_input = accepted;
    return accepted;
}

int s2_version_compare(const S2Version *v, SU32 ms, SU32 ls)
{
    if (v->ms != ms)
        return v->ms < ms ? -1 : 1;
    if (v->ls != ls)
        return v->ls < ls ? -1 : 1;
    return 0;
}

int s2_input_capable(const S2Version *v)
{
    return v->status != S2_VERSION_ABSENT &&
           (v->status != S2_VERSION_READABLE || s2_version_compare(v, 2, 0) < 0);
}

const char s2_outage_warning[] =
    "This update can stop the affected I2C pointer, and your edition may not "
    "restore it. Confirm that another working pointer and keyboard are "
    "available through restart and recovery, and plan to keep using them.";
const char s2_input_prerequisite[] =
    "Independent working pointer and keyboard are required through restart and recovery.";
const char s2_input_refusal[] =
    "Setup cannot confirm that another working pointer and keyboard are "
    "available through restart and recovery. Keep your current input drivers.";
const char s2_live_unavailable[] = "Setup could not read which input drivers are running.";

int s2_input(const S2Inventory *inv, const SPlan *plan, SFacts *facts)
{
    const S2Input9x *in = inv->input9x;
    int stops;

    *facts = inv->facts;
    if (inv->target.family < S2_9X)
        return SP_OK;
    if (!in) {
        facts->outage = 1;
        facts->keyboard_survives = facts->pointer_survives = 0;
        return SP_PREREQUISITE;
    }
    stops = in->stops_pointer ||
            (in->option_b && s2_input_capable(&in->installed)) ||
            in->service == S2_SERVICE_UNKNOWN || in->service == S2_SERVICE_UNREADABLE;
    facts->outage = in->receiver_transition || (stops && !(in->receiver_available &&
                    in->live_pair && in->live_bus && in->live_input));
    if ((in->service == S2_SERVICE_UNREADABLE && !in->no_served_stop) ||
        !facts->keyboard_survives || !facts->pointer_survives ||
        (facts->outage && plan && plan->unattended))
        return SP_PREREQUISITE;
    return SP_OK;
}

static void put(unsigned char *p, SU32 value, unsigned n)
{
    while (n--) {
        *p++ = (unsigned char)value;
        value >>= 8;
    }
}

/* A fixed record for the request (empty report) and reply. The adapter
 * binds opaque identity tokens to its exact target, boot and journal. */
int s2_bridge_pack(const S2BridgeKey *key, const S2Live *live, unsigned char *p)
{
    if (!key->nonce || !key->target || !key->boot ||
        live->vxd > S2_LIVE_UNREADABLE || live->dos > S2_LIVE_UNREADABLE ||
        (live->vxd != S2_LIVE_PRESENT && (live->version || live->capabilities)) ||
        (live->dos != S2_LIVE_PRESENT && (live->options || live->options2)))
        return 0;
    memset(p, 0, S2_BRIDGE_BYTES);
    memcpy(p, "S2BP", 4);
    put(p + 4, 1, 2);
    put(p + 6, S2_BRIDGE_BYTES, 2);
    put(p + 8, key->nonce, 4);
    put(p + 12, key->target, 4);
    put(p + 16, key->boot, 4);
    p[20] = (unsigned char)live->vxd;
    p[21] = (unsigned char)live->dos;
    put(p + 22, live->version, 4);
    put(p + 26, live->capabilities, 4);
    put(p + 30, live->options, 4);
    put(p + 34, live->options2, 4);
    put(p + 38, sj_crc32(0, p, 38), 4);
    return 1;
}

int s2_bridge_unpack(const S2BridgeKey *key, const unsigned char *p,
                     unsigned length, S2Live *out)
{
    S2Live live;

    memset(out, 0, sizeof(*out));
    if (length != S2_BRIDGE_BYTES || memcmp(p, "S2BP", 4) ||
        s2_get16(p + 4) != 1 || s2_get16(p + 6) != length ||
        !key->nonce || !key->target || !key->boot ||
        key->nonce != s2_get32(p + 8) || key->target != s2_get32(p + 12) ||
        key->boot != s2_get32(p + 16) ||
        p[20] > S2_LIVE_UNREADABLE || p[21] > S2_LIVE_UNREADABLE ||
        s2_get32(p + 38) != sj_crc32(0, p, 38))
        return 0;
    live.vxd = (S2LiveStatus)p[20];
    live.dos = (S2LiveStatus)p[21];
    live.version = s2_get32(p + 22);
    live.capabilities = s2_get32(p + 26);
    live.options = s2_get32(p + 30);
    live.options2 = s2_get32(p + 34);
    if ((live.vxd != S2_LIVE_PRESENT && (live.version || live.capabilities)) ||
        (live.dos != S2_LIVE_PRESENT && (live.options || live.options2)))
        return 0;
    *out = live;
    return 1;
}

int s2_bridge_request(const S2BridgeKey *key, unsigned char *p)
{
    S2Live empty;
    memset(&empty, 0, sizeof(empty));
    if (!s2_bridge_pack(key, &empty, p))
        return 0;
    p[3] = 'Q';
    put(p + 38, sj_crc32(0, p, 38), 4);
    return 1;
}

int s2_bridge_request_key(const unsigned char *p, unsigned n, S2BridgeKey *key)
{
    unsigned i;
    if (n != S2_BRIDGE_BYTES || memcmp(p, "S2BQ", 4) ||
        s2_get16(p + 4) != 1 || s2_get16(p + 6) != n ||
        s2_get32(p + 38) != sj_crc32(0, p, 38))
        return 0;
    for (i = 20; i < 38; ++i)
        if (p[i])
            return 0;
    key->nonce = s2_get32(p + 8);
    key->target = s2_get32(p + 12);
    key->boot = s2_get32(p + 16);
    return key->nonce && key->target && key->boot;
}

void s2_probe(const S2Probe *probe, S2Live *live)
{
    SU32 entry[2];

    memset(live, 0, sizeof(*live));
    live->vxd = probe->lookup_pm(probe->ctx, 0x1684u, PLAT_VXD_ID, entry);
    if (live->vxd == S2_LIVE_PRESENT &&
        !probe->call_pm(probe->ctx, entry, 0, &live->version, &live->capabilities)) {
        live->vxd = S2_LIVE_UNREADABLE;
        live->version = live->capabilities = 0;
    }
    live->dos = probe->resident(probe->ctx, &live->options, &live->options2);
    if (live->dos != S2_LIVE_PRESENT)
        live->options = live->options2 = 0;
}

int s2_equal(SSpan a, SSpan b)
{
    return a.length == b.length &&
           (!a.length || (a.bytes && b.bytes && !memcmp(a.bytes, b.bytes, a.length)));
}

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

static int name83(SSpan name, int directory)
{
    unsigned i, first = 0, last = 0;
    int dot = 0;

    if (!name.length || !name.bytes)
        return 0;
    for (i = 0; i < name.length; ++i) {
        char c = upper(name.bytes[i]);
        if (c == '.' && !dot && !directory) {
            dot = 1;
        } else {
            if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') &&
                c != '_' && c != '-' && c != '~')
                return 0;
            if (dot)
                ++last;
            else
                ++first;
        }
    }
    return first && first <= 8u && (!dot || (last && last <= 3u));
}

int s2_path83(SSpan path, int allow_relative)
{
    unsigned i, start = 0;
    SSpan part;

    if (!path.length || !path.bytes)
        return 0;
    if (path.length >= 4u && path.bytes[1] == ':' && path.bytes[2] == '\\' &&
        upper(path.bytes[0]) >= 'A' && upper(path.bytes[0]) <= 'Z')
        start = 3u;
    else if (!allow_relative)
        return 0;
    else if (path.bytes[0] == '\\')
        start = 1u;
    if (!start)
        return name83(path, 0);
    for (i = start; i < path.length; ++i) {
        if (path.bytes[i] != '\\')
            continue;
        part.bytes = path.bytes + start;
        part.length = i - start;
        if (!name83(part, 0))
            return 0;
        start = i + 1u;
    }
    part.bytes = path.bytes + start;
    part.length = path.length - start;
    return name83(part, 0);
}

int s2_absolute83(SSpan path)
{
    unsigned i;

    if (path.length > 127u || !s2_path83(path, 0))
        return 0;
    for (i = 0; i < path.length; ++i)
        if (path.bytes[i] != upper(path.bytes[i]))
            return 0;
    return 1;
}
