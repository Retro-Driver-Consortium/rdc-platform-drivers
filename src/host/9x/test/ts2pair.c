#include <stdio.h>
#include "s2fixture.h"
#if !defined(__DOS__)
#include <fcntl.h>
extern int _sopen(const char *, int, int, ...);
extern int close(int);
#endif
#include <string.h>
#include "fakes2.h"
#include "../inc/platid.h"
#if !defined(__DOS__)
#include <i86.h>
#endif

/* Keep the DOS wire versions independent of the build's Windows version. */
extern int s2_dos_pair_accepted(unsigned version, SU32 caps, int *live_input);

static const struct {
    unsigned version;
    SU32 caps;
    int accepted;
} dos_pairs[] = {
    {0x0122, 0x8000001fUL, 1}, {0x0122, 0x8000003fUL, 1},
    {0x0122, 0x8000007fUL, 1}, {0x0123, 0x8000000eUL, 1},
    {0x0123, 0x8000002eUL, 1}, {0x0123, 0x8000006eUL, 1},
    {0x0122, 0x8000000eUL, 0}, {0x0123, 0x8000001fUL, 0},
    {0x0124, 0x8000006eUL, 0}, {0x0121, 0x8000007fUL, 0},
    {0x0122, 0x0000001fUL, 0}, {0x0123, 0x0000000eUL, 0},
    {0x0123, 0x8000000fUL, 0}, {0x0123, 0x8000001eUL, 0},
    {0x0123, 0x8000004eUL, 0}, {0x0122, 0x8000005fUL, 0}
};

static unsigned char image[600];
static S2Inventory inv;
static SPlan plan;
static int failures, checks;

static void check(int ok, const char *name)
{
    ++checks;
    if (!ok) {
        ++failures;
        printf("FAIL 9x preflight: %s\n", name);
    }
}

static int image_error;
static unsigned image_reads;

static int read_image(void *unused, SU32 at, void *out, unsigned n)
{
    (void)unused;
    ++image_reads;
    if (image_error)
        return SIO_UNREADABLE;
    memcpy(out, image + (unsigned)at, n);
    return SIO_OK;
}

static void put32(unsigned at, SU32 value)
{
    unsigned i;
    for (i = 0; i < 4; ++i) {
        image[at + i] = (unsigned char)value;
        value >>= 8;
    }
}


static unsigned char api_bytes[64];
static int api_status, api_change, api_info_rc, api_skew;
static unsigned api_queries, api_length, api_offset;
static SU32 api_size;

static int identity(void *ctx, const S2Path *path, SU32 *id)
{
    (void)ctx;
    (void)path;
    *id = ++api_queries == 1 || !api_change ? 7 : 8;
    return api_status;
}

static SU32 get_size(void *ctx, const S2Path *path)
{
    (void)ctx;
    (void)path;
    return api_size;
}

static int get_info(void *ctx, const S2Path *path, void *out, unsigned n)
{
    (void)ctx;
    (void)path;
    memset(out, 0, n);
    if (api_offset <= sizeof(api_bytes) - 52)
        memcpy((unsigned char *)out + api_offset, image + 432, 52);
    if (api_skew)
        ((unsigned char *)out)[8] ^= 1;
    return api_info_rc;
}

static int get_root(void *ctx, const void *data, unsigned n, unsigned *at, unsigned *length)
{
    (void)ctx;
    (void)data;
    (void)n;
    *at = api_offset;
    *length = api_length;
    return SIO_OK;
}

static const S2VersionAPI api = {
    api_bytes, sizeof(api_bytes), identity, get_size, get_info, get_root
};

static const char admitted_inf[] =
    "[Version]\r\nSignature=\"$CHICAGO$\"\r\nClass=System\r\nProvider=%Provider%\r\n"
    "[DestinationDirs]\r\nDefaultDestDir=11\r\n[SourceDisksNames]\r\n1=%DiskName%,,0\r\n"
    "[SourceDisksFiles]\r\nPLAT.VXD=1\r\n[Manufacturer]\r\n%Provider%=PLAT\r\n"
    "[PLAT]\r\n%I2C.Desc%=PLATDEV.Dev,PCI\\CC_0C80\r\n"
    "[PLATDEV.Dev]\r\nCopyFiles=PLATDEV.Copy\r\nAddReg=PLATDEV.AddReg\r\n"
    "[PLATDEV.AddReg]\r\nHKR,,DevLoader,,PLAT.VXD\r\nHKR,,Options,,\"\"\r\n"
    "[PLATDEV.Copy]\r\nPLAT.VXD\r\n[Strings]\r\nProvider=\"PLAT\"\r\n"
    "DiskName=\"PLAT disk\"\r\nI2C.Desc=\"Controller\"\r\n";
static char inf_bytes[sizeof(admitted_inf) + 40];
static S2IO io;
static S2Pair pair;
static SManifest manifest;
static S2Media media;
static S2Input9x input;
static S2PairSpec spec;
static SSpan model;
static int bad_hash, change_member, change_inf, member_missing;
static int image_open, staged_open, staged_bad_hash, stage_reads;

static int read_inf(void *ctx, SU32 at, void *out, unsigned count)
{
    (void)ctx;
    memcpy(out, inf_bytes + (unsigned)at, count);
    return SIO_OK;
}

static const char native_hash[] =
    "0000000000000000000000000000000000000000000000000000000000000000";
static int native_pair, manifest_open, manifest_missing;

static int pair_open(void *ctx, const S2Path *path, S2Reader *r, SSpan *hash)
{
    (void)ctx;
    staged_open = s2_equal(path->directory, s2_text("C:\\STAGED"));
    if (!staged_open && !s2_equal(path->directory, spec.directory))
        return SIO_FOREIGN;
    r->status = SIO_OK;
    if (s2_equal(path->name, s2_text("PLAT.VXD"))) {
        image_open = 1;
        r->length = 484;
        r->read = read_image;
        *hash = s2_text(native_pair ? native_hash : "image hash");
    } else if (s2_equal(path->name, s2_text("PLATDEV.INF"))) {
        check(image_open, "image remains open while INF is opened");
        if (staged_open)
            ++stage_reads;
        if (member_missing)
            return SIO_MISSING;
        r->length = strlen(inf_bytes);
        r->read = read_inf;
        *hash = s2_text((bad_hash || (staged_open && staged_bad_hash)) ? "wrong hash" : "inf hash");
    } else
        return SIO_FOREIGN;
    return SIO_OK;
}

static int pair_close(void *ctx, const S2Reader *reader)
{
    (void)ctx;
    if (!reader->read) {
        manifest_open = 0;
        return SIO_OK;
    }
    if (reader->read == read_image)
        image_open = 0;
    return (reader->read == read_image ? change_member : change_inf) ? SIO_FOREIGN : SIO_OK;
}

static SJWord expected_stage = 1;

static int pair_stage(void *ctx, SJWord generation, SSpan *directory)
{
    (void)ctx;
    if (generation != expected_stage)
        return SIO_FOREIGN;
    *directory = s2_text("C:\\STAGED");
    return SIO_OK;
}

static int pair_manifest(void *ctx, const SPlan *plan, SSpan directory, S2Reader *r)
{
    (void)ctx;
    if (manifest_missing || !plan->manifest.length || !plan->source.length ||
        (!s2_equal(directory, s2_text("C:\\STAGED")) && !s2_equal(directory, spec.directory)))
        return SIO_FOREIGN;
    memset(r, 0, sizeof(*r));
    manifest_open = 1;
    return SIO_OK;
}

void ts2_package(S2IO *adapter, S2Media *candidate, SManifest *row)
{
    spec.directory = row->source;
    row->i2c_binding = SP_I2C_FLAT_SUFFIX;
    row->flat_provider = manifest.flat_provider;
    row->flat_provider.manifest = row->identity;
    row->flat_provider.owner = s2_text("OWN");
    row->flat_provider.version_ms = 2;
    row->flat_provider.capabilities = 0x80000032UL;
    put32(440, 2);
    candidate->pair9x = &spec;
    adapter->pair_open = pair_open;
    adapter->pair_close = pair_close;
    adapter->pair_stage = pair_stage;
    adapter->pair_manifest = pair_manifest;
    stage_reads = staged_bad_hash = 0;
}

int ts2_stage(int bad)
{
    staged_bad_hash = bad;
    return stage_reads;
}

static void package_cases(S2Reader *r)
{
    S2Path path;
    S2Version v, le;
    static const char duplicate_model[] = "%I2C.Desc%=PLATDEV.Dev,PCI\\CC_0C80\r\n";
    char *edit;

    r->length = 484;
    put32(128 + 0xbc, 84);
    put32(440, 2);
    put32(444, 0x10000UL);
    strcpy(inf_bytes, admitted_inf);
    io.version_api = &api;
    path.directory = s2_text("A:\\WIN9X");
    path.name = s2_text("PLAT.VXD");
    api_status = SIO_MISSING;
    check(s2_win_version(&io, &path, &v) == S2_VERSION_ABSENT, "Win32 missing file");
    api_status = SIO_UNREADABLE;
    check(s2_win_version(&io, &path, &v) == S2_VERSION_UNREADABLE &&
          v.failure == S2_VERSION_ACCESS, "Win32 failed open");
    api_status = SIO_OK;
    api_size = sizeof(api_bytes);
    api_length = 52;
    check(s2_le_version(r, &le) == S2_VERSION_READABLE &&
          s2_win_version(&io, &path, &v) == S2_VERSION_READABLE &&
          !s2_version_compare(&v, le.ms, le.ls), "Win32 and LE exact words");
    api_offset = 8;
    api_size = 52;
    check(s2_win_version(&io, &path, &v) == S2_VERSION_UNREADABLE &&
          v.failure == S2_VERSION_RESOURCE, "root outside API buffer");
    api_offset = 0;
    api_size = sizeof(api_bytes);
    api_length = 51;
    check(s2_win_version(&io, &path, &v) == S2_VERSION_UNREADABLE,
          "short API fixed info");
    api_length = 52;
    api_size = 0;
    check(s2_win_version(&io, &path, &v) == S2_VERSION_UNREADABLE,
          "absent version on existing file");
    api_size = sizeof(api_bytes);
    api_change = 1;
    api_queries = 0;
    check(s2_win_version(&io, &path, &v) == S2_VERSION_UNREADABLE &&
          v.failure == S2_VERSION_CHANGED, "changed behind Win32 path");
    api_change = 0;

    spec.directory = manifest.source = path.directory;
    spec.inf_hash = s2_text("inf hash");
    model = s2_text("PCI\\CC_0C80");
    spec.models = &model;
    spec.model_count = 1;
    manifest.i2c_binding = SP_I2C_FLAT_SUFFIX;
    manifest.flat_provider.kind = SP_PROVIDER_VXD;
    manifest.flat_provider.image_hash = s2_text("image hash");
    manifest.flat_provider.version_present = SP_PRESENT;
    manifest.flat_provider.version_ms = 2;
    manifest.flat_provider.version_ls = 0x10000UL;
    manifest.flat_provider.capabilities_present = SP_PRESENT;
    manifest.flat_provider.capabilities = 0x80000032UL;
    media.manifest = &manifest;
    media.pair9x = &spec;
    io.pair_open = pair_open;
    io.pair_close = pair_close;
    check(s2_pair(&media, &io, &pair) == SP_OK, "exact Step A pair");
    api_info_rc = SIO_UNREADABLE;
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "Win32 and LE disagreement");
    api_info_rc = SIO_OK;
    api_skew = 1;
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "mismatched readable API words");
    api_skew = 0;
    put32(444, 0);
    manifest.flat_provider.version_ls = 0;
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "same MS prefix-only version");
    put32(444, 0x10000UL);
    manifest.flat_provider.version_ls = 0x10000UL;
    manifest.flat_provider.capabilities ^= 0x20;
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "wrong capability row");
    manifest.flat_provider.capabilities ^= 0x20;
    bad_hash = 1;
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "mismatched INF hash");
    bad_hash = 0;
    member_missing = 1;
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "missing INF");
    member_missing = 0;
    change_member = 1;
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "changed pair member");
    change_member = 0;
    change_inf = 1;
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "INF close failure");
    change_inf = 0;
    spec.directory = s2_text("A:\\OTHER");
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "different directory");
    spec.directory = path.directory;
    edit = strstr(inf_bytes, "PCI\\CC_0C80");
    memcpy(edit, "PCI\\CC_0C05", 11);
    model = s2_text("PCI\\CC_0C05");
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "retired model despite membership");
    strcpy(inf_bytes, admitted_inf);
    model = s2_text("PCI\\CC_0C81");
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "unlisted model");
    model = s2_text("PCI\\CC_0C80");
    memcpy(strstr(inf_bytes, "DefaultDestDir=11"), "DefaultDestDir=10", 17);
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "wrong destination");
    strcpy(inf_bytes, admitted_inf);
    strcat(inf_bytes, "[PLATDEV.Copy]\r\nWIN4G.VXD\r\n");
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "duplicate or mover effect");
    strcpy(inf_bytes, admitted_inf);
    memcpy(strstr(inf_bytes, "DevLoader"), "WrongLoad", 9);
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "missing required DevLoader");
    strcpy(inf_bytes, admitted_inf);
    memcpy(strstr(inf_bytes, "Options"), "Foreign", 7);
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "unexpected registry effect");
    strcpy(inf_bytes, admitted_inf);
    strcpy(strstr(inf_bytes, "I2C.Desc=\"Controller\""), "I2C.Desc=\"Controller\r\n");
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "unterminated INF quote");
    strcpy(inf_bytes, admitted_inf);
    edit = strstr(inf_bytes, "PCI\\CC_0C80") + 11;
    memmove(edit + 1, edit, strlen(edit) + 1);
    *edit = '\\';
    model = s2_text("PCI\\CC_0C80\\");
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "INF continuation");
    model = s2_text("PCI\\CC_0C80");
    strcpy(inf_bytes, admitted_inf);
    edit = strstr(inf_bytes, "[PLATDEV.Dev]");
    memmove(edit + sizeof(duplicate_model) - 1, edit, strlen(edit) + 1);
    memcpy(edit, duplicate_model, sizeof(duplicate_model) - 1);
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "duplicate INF model");
    strcpy(inf_bytes, admitted_inf);
    edit = strstr(inf_bytes, "PCI\\CC_0C80") + 11;
    memmove(edit + 2, edit, strlen(edit) + 1);
    memcpy(edit, ",1", 2);
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE, "extra INF model field");
    strcpy(inf_bytes, admitted_inf);
    put32(440, 3);
    manifest.flat_provider.version_ms = 3;
    manifest.flat_provider.capabilities = 0x80000022UL;
    io.version_api = 0;
    check(s2_pair(&media, &io, &pair) == SP_OK, "exact Step B pair");
    manifest.flat_provider.capabilities = 0x80000062UL;
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE,
          "first Step B suffix row remains exact");
    put32(444, 0x20000UL);
    manifest.flat_provider.version_ls = 0x20000UL;
    check(s2_pair(&media, &io, &pair) == SP_OK, "L Step B manifest pair");
    manifest.flat_provider.capabilities ^= 0x20UL;
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE,
          "L Step B manifest missing required suffix");
    manifest.flat_provider.capabilities = 0x80000072UL;
    put32(440, 2);
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE,
          "L manifest version differs from the image");
    manifest.flat_provider.version_ms = 2;
    check(s2_pair(&media, &io, &pair) == SP_OK, "L Step A manifest pair");
    put32(444, 0x10000UL);
    manifest.flat_provider.version_ls = 0x10000UL;
    check(s2_pair(&media, &io, &pair) == SP_PREREQUISITE,
          "first Step A suffix row remains exact");
    S2_COMPLETE("package_cases");
}

static unsigned cut, edge, launches, writes, cleanups, lookups, pm_calls, resident_calls;
static int locked, vxd_present, dos_present, foreign, bad_reply, bad_after, keep_residue;
static int uncertain_launch, lose_delegate, revalidations, reacquires;
static SU32 pm_caps, bridge_version = 0x0122;
static SJState scratch;
static int child_may_run, cold_reopen, scratch_lock_absent, partial_return;
static unsigned orphan_cleanups, partial_closes, returned_shared;
static int persistent_mode;
static S2BridgeKey identity_key = { 11, 22, 33 };
static unsigned char reply_wire[S2_BRIDGE_BYTES];

static int edge_ok(void)
{
    return ++edge != cut;
}

/* Persistent scratch namespace in S2ScratchName order. The working view
 * is what the live parent sees, and the durable view is what survives a
 * crash. A barrier publishes the working view. The scratch lock carries
 * an identity, and RSV records the one it reserved. */
#define NS_NAMES (S2_SCRATCH_DIRECTORY + 1u)
enum { NS_ABSENT, NS_TORN, NS_COMPLETE };
static int ns_working[NS_NAMES], ns_durable[NS_NAMES];
static const S2ScratchName publish_order[] = {
    S2_SCRATCH_RSV, S2_SCRATCH_OWN, S2_SCRATCH_REQ, S2_SCRATCH_RPL
};
static unsigned publish_cut;
static int persist_torn, power_lost;
static unsigned ns_lock, ns_reserved_lock, ns_serial, retire_edge, retire_cut;

static SJState ns_state(void)
{
    unsigned i, present = 0;

    for (i = 0; i < NS_NAMES; ++i)
        present += ns_working[i] == NS_COMPLETE;
    if (present == NS_NAMES)
        return SJ_AFTER;
    for (i = 0; i < NS_NAMES; ++i)
        if (ns_working[i] != NS_ABSENT)
            return SJ_INCOMPLETE;
    return SJ_BEFORE;
}

static void ns_crash(void)
{
    memcpy(ns_working, ns_durable, sizeof(ns_working));
    scratch = ns_state();
}

static int ns_prefix(void *opaque, unsigned removed)
{
    unsigned i;

    (void)opaque;
    for (i = 0; i < NS_NAMES; ++i)
        if (ns_durable[i] != (i < removed ? NS_ABSENT : NS_COMPLETE))
            return SIO_FOREIGN;
    return removed <= S2_SCRATCH_LOCK && ns_lock != ns_reserved_lock ? SIO_FOREIGN : SIO_OK;
}

static int ns_remove(void *opaque, S2ScratchName name)
{
    (void)opaque;
    if (++retire_edge == retire_cut || !ns_working[name])
        return SIO_UNREADABLE;
    ns_working[name] = 0;
    scratch = ns_state();
    return SIO_OK;
}

static int ns_barrier(void *opaque)
{
    (void)opaque;
    if (++retire_edge == retire_cut)
        return SIO_UNREADABLE;
    memcpy(ns_durable, ns_working, sizeof(ns_durable));
    return SIO_OK;
}

static int begin(void *ctx, const S2Target *target, S2BridgeKey *key)
{
    (void)ctx;
    (void)target;
    *key = identity_key;
    locked = 1;
    return SIO_OK;
}

static SJState inspect(void *ctx)
{
    (void)ctx;
    if (persistent_mode)
        scratch = ns_state();
    return locked ? scratch : SJ_FOREIGN;
}

static unsigned random_calls;
static int random_unavailable;

static int scratch_random(void *ctx, void *data, unsigned n)
{
    unsigned char *bytes = data;
    unsigned i;

    (void)ctx;
    ++random_calls;
    if (random_unavailable)
        return SIO_UNREADABLE;
    check(n == S2_RSV_FILES * S2_RSV_NONCE_BYTES, "random bytes for every reserved file");
    for (i = 0; i < n; ++i)
        bytes[i] = (unsigned char)(random_calls + i);
    return SIO_OK;
}

static int write_scratch(void *ctx, const S2BridgeKey *key, const void *data, unsigned n,
                         const S2FileNonce *nonces)
{
    S2BridgeKey request;
    unsigned i;
    (void)ctx;
    ++writes;
    if (!locked || !s2_bridge_request_key(data, n, &request) ||
        request.nonce != key->nonce || request.target != key->target ||
        request.boot != key->boot)
        return SIO_FOREIGN;
    for (i = 0; i < S2_RSV_FILES * S2_RSV_NONCE_BYTES; ++i)
        check(nonces[i / S2_RSV_NONCE_BYTES].bytes[i % S2_RSV_NONCE_BYTES] ==
              (unsigned char)(random_calls + i), "writer receives each fresh file nonce");
    scratch = SJ_INCOMPLETE;
    if (!edge_ok())
        return SIO_SHORT;
    scratch = bad_after ? SJ_INCOMPLETE : SJ_AFTER;
    memset(reply_wire, 0, sizeof(reply_wire));
    if (persistent_mode) {
        ns_working[S2_SCRATCH_DIRECTORY] = ns_durable[S2_SCRATCH_DIRECTORY] = NS_COMPLETE;
        ns_working[S2_SCRATCH_LOCK] = ns_durable[S2_SCRATCH_LOCK] = NS_COMPLETE;
        ns_lock = ns_reserved_lock = ++ns_serial;
        for (i = 0; i < sizeof(publish_order) / sizeof(publish_order[0]); ++i) {
            S2ScratchName name = publish_order[i];

            ns_working[name] = NS_TORN;
            if (publish_cut == i + 1u) {
                if (persist_torn)
                    ns_durable[name] = NS_TORN;
                power_lost = 1;
                return SIO_SHORT;
            }
            ns_working[name] = ns_durable[name] = NS_COMPLETE;
        }
    }
    return SIO_OK;
}

static int barrier(void *ctx)
{
    (void)ctx;
    if (!edge_ok())
        return SIO_UNREADABLE;
    if (persistent_mode)
        memcpy(ns_durable, ns_working, sizeof(ns_durable));
    return SIO_OK;
}

static int delegate(void *ctx)
{
    (void)ctx;
    if (!edge_ok() || lose_delegate)
        return SIO_FOREIGN;
    locked = 0;
    return SIO_OK;
}

static S2LiveStatus lookup_pm(void *ctx, unsigned ax, unsigned id, SU32 *entry)
{
    (void)ctx;
    ++lookups;
    check(ax == 0x1684 && id == 0x6d41, "protected-mode lookup selector");
    entry[0] = 0x12345678;
    entry[1] = 7;
    return (S2LiveStatus)vxd_present;
}

static int call_pm(void *ctx, const SU32 *entry, unsigned ax, SU32 *version, SU32 *caps)
{
    (void)ctx;
    ++pm_calls;
    check(ax == 0 && entry[0] == 0x12345678 && entry[1] == 7, "protected-mode AX=0");
    *version = bridge_version;
    *caps = pm_caps;
    return 1;
}

static S2LiveStatus resident(void *ctx, SU32 *opts, SU32 *opts2)
{
    (void)ctx;
    ++resident_calls;
    *opts = 0x1234;
    *opts2 = 0x34;
    return (S2LiveStatus)dos_present;
}

static int launch(void *ctx, const char *tail)
{
    static const S2Probe probe = { 0, lookup_pm, call_pm, resident };
    S2Live live;
    S2BridgeKey key = identity_key;

    (void)ctx;
    ++launches;
    if (persistent_mode)
        child_may_run = 1;
    check(tail[0] == ' ' && strlen(tail) >= 85u, "retained request argument");
    if (uncertain_launch)
        return SIO_UNREADABLE;
    if (locked || !edge_ok())
        return SIO_FOREIGN;
    child_may_run = 0;
    s2_probe(&probe, &live);
    if (bad_reply == 1)
        --key.nonce;
    if (bad_reply == 2)
        ++key.boot;
    if (bad_reply == 3)
        ++key.target;
    if (bad_reply == 7)
        return s2_bridge_request(&key, reply_wire) ? SIO_OK : SIO_SHORT;
    if (!s2_bridge_pack(&key, &live, reply_wire) || !edge_ok())
        return SIO_SHORT;
    return SIO_OK;
}

static int reacquire(void *ctx)
{
    (void)ctx;
    ++reacquires;
    if (partial_return) {
        returned_shared = 1;
        return SIO_UNREADABLE;
    }
    if (!edge_ok())
        return SIO_FOREIGN;
    locked = 1;
    return SIO_OK;
}

static int unchanged(void *ctx, const S2Target *target, const S2BridgeKey *key)
{
    (void)ctx;
    (void)target;
    (void)key;
    ++revalidations;
    return locked && !foreign ? SIO_OK : SIO_FOREIGN;
}

static int reply(void *ctx, void *wire, unsigned *n)
{
    (void)ctx;
    if (!locked || *n < sizeof(reply_wire) || bad_reply == 5)
        return SIO_UNREADABLE;
    memcpy(wire, reply_wire, sizeof(reply_wire));
    *n = sizeof(reply_wire) - (bad_reply == 4);
    if (bad_reply == 6)
        ((unsigned char *)wire)[38] ^= 1;
    return SIO_OK;
}

static int cleanup(void *ctx)
{
    (void)ctx;
    ++cleanups;
    if (power_lost || !edge_ok())
        return SIO_SHORT;
    scratch = keep_residue ? SJ_INCOMPLETE : SJ_BEFORE;
    if (persistent_mode && !keep_residue)
        memset(ns_working, 0, sizeof(ns_working));
    return SIO_OK;
}

/* A fresh parent retires the durable suffix in order, never recreating
 * or adopting a scratch lock that RSV did not reserve. */
static int recover_orphan(void *ctx)
{
    static const S2ScratchRetire retire = { 0, ns_prefix, ns_remove, ns_barrier };
    unsigned removed = 0;
    int status;

    (void)ctx;
    if (keep_residue || (persistent_mode && (!cold_reopen || child_may_run)) ||
        (scratch_lock_absent && scratch != SJ_INCOMPLETE))
        return SIO_FOREIGN;
    if (!edge_ok())
        return SIO_SHORT;
    if (persistent_mode) {
        while (removed < NS_NAMES && !ns_durable[removed])
            ++removed;
        status = s2_scratch_retire(&retire, removed);
        if (status != SIO_OK)
            return status;
    }
    ++orphan_cleanups;
    scratch_lock_absent = 0;
    scratch = SJ_BEFORE;
    return SIO_OK;
}

static void end(void *ctx, int had_lock, int keep_writer)
{
    (void)ctx;
    check((!had_lock || locked) && (!keep_writer || had_lock),
          "parent releases acquired handles");
    if (returned_shared) {
        check(!had_lock && !keep_writer, "partial return carries no writer authority");
        returned_shared = 0;
        ++partial_closes;
    }
    locked = 0;
}

static SSpan planned_lock;

static int lock_path(void *ctx, SSpan *path)
{
    (void)ctx;
    *path = planned_lock;
    return SIO_OK;
}

static const S2BridgeIO bridge = {
    0, begin, inspect, write_scratch, scratch_random, barrier, delegate, launch, reacquire,
    unchanged, reply, cleanup, end, lock_path, recover_orphan
};

const S2BridgeIO *ts2bridge(void)
{
    return &bridge;
}

void ts2_bridge_version(SU32 version)
{
    bridge_version = version;
}

void ts2_distribution_probe(void)
{
    scratch = SJ_BEFORE;
    locked = vxd_present = 1;
    dos_present = 0;
    pm_caps = 0x80000032UL;
    bridge_version = 0x0122;
}

#if !defined(__DOS__)
int s2_probe_main(int, char **);
static unsigned pm_sequence, mux_queries, commits;
static SU32 pm_version;
static unsigned pm_selector, resident_segment, resident_offset, mappings;
static unsigned char resident_bytes[2048];

const unsigned char __far *s2_test_resident_bytes(unsigned selector, unsigned offset)
{
    check(selector == 7 && offset == resident_offset, "resident mapping address");
    return resident_bytes;
}

void pm_lookup(unsigned ax, unsigned id, SU32 *entry)
{
    check(!pm_sequence++ && ax == 0x1684 && id == PLAT_VXD_ID, "child PM lookup");
    entry[0] = 0x12345678UL;
    entry[1] = pm_selector;
}

void pm_call(const SU32 *entry, unsigned ax, SU32 *out)
{
    check(pm_sequence++ == 1 && !ax && entry[0] == 0x12345678UL && entry[1] == 7,
          "child PM AX=0");
    out[0] = pm_version;
    out[1] = 0x80000032UL;
}

int s2_test_int386x(int which, union REGS *in, union REGS *out, struct SREGS *seg)
{
    SU32 ax;
    unsigned char *real = (unsigned char *)in->x.edi;

    (void)seg;
    ax = *(const SU32 *)(in->x.edi + 7 * sizeof(SU32));
    check(pm_sequence == (pm_selector ? 2u : 1u) && which == 0x31 && in->w.ax == 0x0300 &&
          in->h.bl == 0x2f && ax == ((SU32)(PLAT_MX_FIRST + mux_queries) << 8),
          "child DOS query only, no V86 VxD entry");
    if (!mux_queries && resident_segment) {
        real[28] = 0xff;
        real[16] = (unsigned char)PLAT_MX_BX;
        real[17] = (unsigned char)(PLAT_MX_BX >> 8);
        real[24] = (unsigned char)PLAT_MX_CX;
        real[25] = (unsigned char)(PLAT_MX_CX >> 8);
        real[34] = (unsigned char)resident_segment;
        real[35] = (unsigned char)(resident_segment >> 8);
        real[0] = (unsigned char)resident_offset;
        real[1] = (unsigned char)(resident_offset >> 8);
    }
    ++mux_queries;
    out->x.cflag = 0;
    return 0;
}

int s2_test_int386(int which, union REGS *in, union REGS *out)
{
    check(which == 0x31 && in->w.ax == 2 && in->w.bx == resident_segment,
          "resident segment mapping");
    ++mappings;
    out->w.ax = 7;
    out->x.cflag = 0;
    return 0;
}

/* The host fixture exercises the DOS query and reply code. The DOS
 * environment supplies the actual persistence barrier. */
int s2_test_commit(int fd)
{
    check(fd >= 0, "child reply barrier handle");
    ++commits;
    return 0;
}

static int shared_opened, scratch_opened, delegated, fail_reply_close;
static int reply_fd;

/* Model file creation separately from the reported volume and index.
 * A recreated file can reuse the original directory slot and index. */
#define CHILD_SERIAL 0x53325343UL
enum {
    CHILD_LCK, CHILD_RSV, CHILD_OWN, CHILD_REQ, CHILD_RPL, CHILD_SHARED,
    CHILD_JOURNAL, CHILD_BANK, CHILD_PEER_SEL, CHILD_PEER_BANK, CHILD_OBJECTS
};
enum {
    CHILD_EXACT, CHILD_NEW_RPL, CHILD_NEW_DIRECTORY, CHILD_NEW_SHARED,
    CHILD_NEW_JOURNAL, CHILD_JOURNAL_BYTES, CHILD_NEW_OWN, CHILD_TORN_BANK,
    CHILD_EMPTY_PINS, CHILD_UNEXPECTED_BANK, CHILD_REUSED_RPL, CHILD_NO_BIRTH,
    CHILD_NONCE_COLLISION, CHILD_COPY_RPL
};
static const char *const child_names[CHILD_OBJECTS] = {
    "S2PROBE.LCK", "S2PROBE.RSV", "S2PROBE.OWN", "S2PROBE.REQ", "S2PROBE.RPL",
    "S2LOCK.LCK", "S2SEL0.DAT", "S2REC0.DAT", "S2SEL1.DAT", "S2REC1.DAT"
};
static const char *const child_pin_paths[] = {
    "C:\\STATE\\JNL0\\SEL.DAT", "C:\\STATE\\JNL0\\REC.DAT",
    "C:\\STATE\\JNL1\\SEL.DAT", "C:\\STATE\\JNL1\\REC.DAT"
};
static SU32 child_generation[CHILD_OBJECTS], child_directory;
static unsigned char child_fd[64];
static FakeSIO child_journal;
static SIO child_journal_io;
static SWorkspace child_journal_work;
static SCheckpoint child_checkpoint;
static SU32 child_birth[CHILD_OBJECTS];
static int child_journal_absent;
static S2FileNonce child_nonces[S2_RSV_FILES];

static void child_id(unsigned char *out, unsigned object, unsigned planned)
{
    s2_file_identity(out, CHILD_SERIAL, child_generation[object] + planned, object + 1u,
                     child_birth[object] + planned, 0);
}

static const unsigned char *child_journal_bytes(unsigned pin, unsigned *size)
{
    *size = pin % 2u ? SJ_BANK_SIZE : SJ_SELECTOR_SIZE;
    return pin % 2u ? child_journal.durable.bank[pin / 2u] :
                      child_journal.durable.selector[pin / 2u];
}
static int child_substitute;
enum { WRITE_EXACT, WRITE_SIZE, WRITE_IDENTITY, WRITE_NONCE };
static unsigned child_write_replace, reply_reads, reply_write_opens;

static unsigned child_object(const char *name)
{
    unsigned i;

    for (i = 0; i < CHILD_OBJECTS; ++i)
        if (!strcmp(name, child_names[i]))
            break;
    return i;
}

static void child_write_slot(unsigned object, const void *bytes, unsigned n,
                             int change_nonce)
{
    FILE *f = fopen(child_names[object], "wb");

    ++child_generation[object];
    ++child_birth[object];
    if (!f) {
        check(0, "child scratch open");
        return;
    }
    check(!n || fwrite(bytes, 1, n, f) == n, "child scratch write");
    if (object < S2_RSV_FILES) {
        S2FileNonce nonce = child_nonces[object];

        if (change_nonce)
            nonce.bytes[0] ^= 1;
        check(fwrite(nonce.bytes, 1, sizeof(nonce.bytes), f) == sizeof(nonce.bytes),
              "child scratch nonce trailer");
    }
    check(!fclose(f), "child scratch close");
}

static void child_put(unsigned object, const void *bytes, unsigned n)
{
    child_write_slot(object, bytes, n, 0);
}

int s2_test_handle_identity(int fd, unsigned char *out)
{
    unsigned object = fd >= 0 && fd < 64 ? child_fd[fd] : 0u;

    if (!object--)
        return 0;
    child_id(out, object, 0);
    return 1;
}

int s2_test_directory_identity(const char *path, unsigned char *out)
{
    if (strcmp(path, "C:\\S2SCR"))
        return 0;
    s2_directory_identity(out, CHILD_SERIAL, child_directory, 0, 0x10);
    return 1;
}

char *s2_test_getcwd(char *path, size_t length)
{
    if (length < sizeof("C:\\S2SCR"))
        return 0;
    return strcpy(path, "C:\\S2SCR");
}

int s2_test_open(const char *name, int flags, int sharing)
{
    unsigned object, i;
    int fd;

    for (i = 0; i < 4u; ++i)
        if (!strcmp(name, child_pin_paths[i]))
            name = child_names[CHILD_JOURNAL + i];
    if (!strcmp(name, "C:\\S2LOCK.LCK")) {
        check(!scratch_opened, "real entry opens shared lock first");
        shared_opened = 1;
        name = "S2LOCK.LCK";
    } else if (!strcmp(name, "S2PROBE.LCK")) {
        check(!delegated || shared_opened, "real entry opens scratch after shared");
        scratch_opened = 1;
    }
    object = child_object(name);
    if (object == CHILD_RPL && (flags & O_RDWR)) {
        static const unsigned char zero[S2_BRIDGE_BYTES];
        FILE *f;

        ++reply_write_opens;
        if (child_write_replace) {
            check(reply_reads != 0, "reply replaced after its read open");
            check(!remove(name), "remove original reply before write open");
            child_write_slot(CHILD_RPL, zero, sizeof(zero), child_write_replace == WRITE_NONCE);
            if (child_write_replace != WRITE_IDENTITY) {
                --child_generation[CHILD_RPL];
                --child_birth[CHILD_RPL];
            }
            if (child_write_replace == WRITE_SIZE) {
                f = fopen(name, "ab");
                check(f != 0, "open replacement to extend reply");
                if (f) {
                    check(fputc(0, f) == 0, "append one byte after reply trailer");
                    check(!fclose(f), "close extended reply");
                }
            }
        }
    } else if (object == CHILD_RPL)
        ++reply_reads;
    fd = _sopen(name, flags, sharing);
    if (fd >= 0 && fd < 64)
        child_fd[fd] = (unsigned char)(object < CHILD_OBJECTS ? object + 1u : 0u);
    if (!strcmp(name, "S2PROBE.RPL"))
        reply_fd = fd;
    return fd;
}

int s2_test_close(int fd)
{
    int result = close(fd);

    if (fd >= 0 && fd < 64)
        child_fd[fd] = 0;
    if (fd == reply_fd && commits && fail_reply_close)
        return -1;
    return result;
}

static void child_put16(unsigned char *p, unsigned value)
{
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
}

static unsigned child_rsv(unsigned char *record, int wrong_key)
{
    static const char *const paths[] = {
        "C:\\S2SCR\\S2PROBE.LCK", "C:\\S2SCR\\S2PROBE.RSV",
        "C:\\S2SCR\\S2PROBE.OWN", "C:\\S2SCR\\S2PROBE.REQ",
        "C:\\S2SCR\\S2PROBE.RPL"
    };
    static unsigned char ids[S2_RSV_FILES][S2_FILE_IDENTITY];
    static unsigned char shared[S2_FILE_IDENTITY], directory[S2_DIRECTORY_IDENTITY];
    static unsigned char journal[2u * SJ_BANK_SIZE + 512u];
    S2Reservation r;
    unsigned i, at = 0;

    memset(&r, 0, sizeof(r));
    r.key = identity_key;
    r.key.nonce += wrong_key;
    r.target = r.boot = r.volume = r.parent = s2_text("IDENTITY");
    s2_directory_identity(directory, CHILD_SERIAL, child_directory, 0, 0x10);
    r.directory.bytes = (const char *)directory;
    r.directory.length = sizeof(directory);
    r.scratch = s2_text("C:\\S2SCR");
    if (delegated) {
        r.shared_path = s2_text("C:\\S2LOCK.LCK");
        child_id(shared, CHILD_SHARED, 0);
        r.shared_identity.bytes = (const char *)shared;
        r.shared_identity.length = sizeof(shared);
    }
    /* The record holds its own planned identity, the one it gets when
     * it is written next. */
    for (i = 0; i < S2_RSV_FILES; ++i) {
        r.paths[i] = s2_text(paths[i]);
        child_id(ids[i], i, i == CHILD_RSV);
        r.identities[i].bytes = (const char *)ids[i];
        r.identities[i].length = S2_FILE_IDENTITY;
    }
    for (i = 0; i < 4u && child_substitute != CHILD_EMPTY_PINS; ++i) {
        unsigned n = (unsigned)strlen(child_pin_paths[i]);
        const unsigned char *bytes;

        child_put16(journal + at, n);
        memcpy(journal + at + 2u, child_pin_paths[i], n);
        at += 2u + n;
        child_put16(journal + at, child_journal_absent ? 0u : S2_FILE_IDENTITY);
        at += 2u;
        if (!child_journal_absent) {
            child_id(journal + at, CHILD_JOURNAL + i, 0);
            at += S2_FILE_IDENTITY;
        }
        bytes = child_journal_bytes(i, &n);
        if (child_journal_absent)
            n = 0;
        child_put16(journal + at, n);
        memcpy(journal + at + 2u, bytes, n);
        at += 2u + n;
    }
    memcpy(r.nonces, child_nonces, sizeof(r.nonces));
    r.journal.bytes = (const char *)journal;
    r.journal.length = at;
    return s2_rsv_encode(&r, record, S2_RSV_MAX);
}

/* Replace or change one recorded object after RSV is durable and before
 * the child enters. */
static void child_substitution(void)
{
    static const unsigned char zero[S2_BRIDGE_BYTES];
    FILE *f;

    switch (child_substitute) {
    case CHILD_NONCE_COLLISION:
    case CHILD_COPY_RPL:
        remove(child_names[CHILD_RPL]);
        child_write_slot(CHILD_RPL, zero, sizeof(zero), child_substitute == CHILD_NONCE_COLLISION);
        if (child_substitute == CHILD_NONCE_COLLISION) {
            --child_generation[CHILD_RPL];
            --child_birth[CHILD_RPL];
        }
        break;
    case CHILD_NEW_RPL:
        remove(child_names[CHILD_RPL]);
        child_put(CHILD_RPL, zero, sizeof(zero));
        break;
    case CHILD_NEW_DIRECTORY:
        ++child_directory;
        break;
    case CHILD_NEW_SHARED:
        remove(child_names[CHILD_SHARED]);
        child_put(CHILD_SHARED, 0, 0);
        break;
    case CHILD_NEW_JOURNAL:
        remove(child_names[CHILD_JOURNAL]);
        child_put(CHILD_JOURNAL, child_journal.durable.selector[0], SJ_SELECTOR_SIZE);
        break;
    case CHILD_JOURNAL_BYTES:
        f = fopen(child_names[CHILD_JOURNAL], "r+b");
        check(f && fputc(child_journal.durable.selector[0][0] ^ 1, f) != EOF && !fclose(f),
              "change journal selector in place");
        break;
    case CHILD_TORN_BANK:
        f = fopen(child_names[CHILD_PEER_BANK], "r+b");
        check(f && !fseek(f, SJ_BANK_SIZE - 1, SEEK_SET) && fputc(1, f) != EOF &&
              !fclose(f), "tear the selected bank padding without changing selector or size");
        child_journal.durable.bank[1][SJ_BANK_SIZE - 1] = 1;
        check(sj_load(&child_journal_io, &child_journal_work, &child_checkpoint) == SJ_OK &&
              child_checkpoint.slot == 0, "torn bank reselects the other checkpoint");
        break;
    case CHILD_UNEXPECTED_BANK:
        child_put(CHILD_BANK, child_journal.durable.bank[0], SJ_BANK_SIZE);
        break;
    case CHILD_REUSED_RPL:
    case CHILD_NO_BIRTH:
        remove(child_names[CHILD_RPL]);
        child_put(CHILD_RPL, zero, sizeof(zero));
        --child_generation[CHILD_RPL];
        if (child_substitute == CHILD_NO_BIRTH)
            child_birth[CHILD_RPL] = 0;
        break;
    case CHILD_NEW_OWN:
        {
            unsigned char wire[S2_BRIDGE_BYTES];

            check(s2_bridge_request(&identity_key, wire), "replacement owner bytes");
            remove(child_names[CHILD_OWN]);
            child_put(CHILD_OWN, wire, sizeof(wire));
        }
        break;
    }
}

static void child_report(S2Live *live, int wrong_owner)
{
    static const unsigned objects[] = { CHILD_OWN, CHILD_REQ, CHILD_RPL };
    unsigned char wire[S2_BRIDGE_BYTES];
    unsigned i;
    static unsigned char record[S2_RSV_MAX];
    char tail[127];
    char *argv[4];
    int argc = delegated ? 3 : 2;
    static const char *const write_messages[] = {
        "", "writable reply rejects extra byte", "writable reply rejects different identity",
        "writable reply rejects different nonce"
    };
    int refused = wrong_owner || child_substitute || child_write_replace;
    S2BridgeKey owner = identity_key;
    FILE *f;

    argv[0] = "S2PROBE.EXE";
    argv[1] = tail + 1;
    argv[2] = 0;
    argv[3] = 0;
    ++owner.nonce;

    memset(live, 0, sizeof(*live));
    fake_init(&child_journal, &child_journal_io);
    memset(&child_checkpoint, 0, sizeof(child_checkpoint));
    child_checkpoint.target_length = child_journal_io.target_length;
    memcpy(child_checkpoint.target, child_journal_io.target, child_checkpoint.target_length);
    check(sj_save(&child_journal_io, &child_journal_work, 0, &child_checkpoint) == SJ_OK,
          "write initial S1 checkpoint");
    check(sj_step(&child_journal_io, &child_journal_work, &child_checkpoint,
                  0, SJ_CONTINUE, 0) == SJ_OK &&
          child_checkpoint.slot == 1, "write peer S1 checkpoint");
    child_journal_absent = child_substitute == CHILD_UNEXPECTED_BANK ||
                           (child_substitute == CHILD_EXACT && !delegated);
    if (!child_journal_absent)
        for (i = 0; i < 4u; ++i) {
            unsigned n;
            const unsigned char *bytes = child_journal_bytes(i, &n);
            child_put(CHILD_JOURNAL + i, bytes, n);
        }
    for (i = 0; i < S2_RSV_FILES; ++i)
        memset(child_nonces[i].bytes, i + 1u, S2_RSV_NONCE_BYTES);
    if (delegated)
        child_put(CHILD_SHARED, 0, 0);
    child_put(CHILD_LCK, 0, 0);
    for (i = 0; i < sizeof(objects) / sizeof(objects[0]); ++i) {
        if (!s2_bridge_request(objects[i] == CHILD_OWN && wrong_owner == 1 ? &owner : &identity_key, wire))
            return;
        if (objects[i] == CHILD_RPL)
            memset(wire, 0, sizeof(wire));
        child_put(objects[i], wire, sizeof(wire));
    }
    i = child_rsv(record, wrong_owner == 2);
    if (child_substitute == CHILD_EMPTY_PINS) {
        check(!i, "reservation without journal evidence refused");
        goto clear;
    }
    check(i != 0, "child reservation record");
    if (!i)
        goto clear;
    child_put(CHILD_RSV, record, i);
    child_substitution();
    check(s2_bridge_request(wrong_owner == 3 ? &owner : &identity_key, wire) &&
          s2_probe_tail(wire, s2_text(delegated ? "C:\\S2LOCK.LCK" : ""),
                        tail, sizeof(tail)), "child launch key");
    if (delegated) {
        tail[85] = 0;
        argv[2] = tail + 86;
    }
    shared_opened = scratch_opened = 0;
    reply_fd = -1;
    commits = pm_sequence = mux_queries = mappings = 0;
    reply_reads = reply_write_opens = 0;
    if (child_write_replace)
        check(s2_probe_main(argc, argv) == 1 && reply_reads == 1 &&
              reply_write_opens == 1 && !commits, write_messages[child_write_replace]);
    else if (refused)
        check(s2_probe_main(argc, argv) == 1 && !commits && !pm_sequence && !mux_queries,
              child_substitute == CHILD_NONCE_COLLISION ? "same identity, different nonce refused" :
              child_substitute == CHILD_COPY_RPL ? "identical reply copy at a different identity refused" :
              "foreign owner or identity refuses before probe and reply");
    else
        check(s2_probe_main(argc, argv) == fail_reply_close && commits == 1, "matching reservation accepted and reply committed");
    f = fopen(child_names[CHILD_RPL], "rb");
    if (f) {
        check(fread(wire, 1, sizeof(wire), f) == sizeof(wire), "read child reply");
        if (refused) {
            for (i = 0; i < sizeof(wire) && !wire[i]; ++i)
                ;
            check(i == sizeof(wire), "foreign owner or identity leaves reply unwritten");
        } else
            check(s2_bridge_unpack(&identity_key, wire, sizeof(wire), live), "child reply");
        fclose(f);
    } else
        check(0, "child reply open");
clear:
    for (i = 0; i < CHILD_OBJECTS; ++i)
        remove(child_names[i]);
}

/* Exercise substitutions and missing evidence with and without delegation.
 * Refusal must precede any probe or write to the reserved reply. */
static void child_identity_cases(void)
{
    S2Live live;
    int substitute;

    for (delegated = 0; delegated <= 1; ++delegated)
        for (substitute = CHILD_NEW_RPL; substitute <= CHILD_COPY_RPL; ++substitute) {
            if (substitute == CHILD_NEW_SHARED && !delegated)
                continue;
            child_substitute = substitute;
            child_report(&live, 0);
        }
    delegated = 0;
    child_substitute = CHILD_EXACT;
}

static void child_cases(void)
{
    S2Live live;

    pm_selector = 7;
    pm_version = 0x0122;
    child_report(&live, 2);
    child_report(&live, 3);
    child_identity_cases();
    for (delegated = 0; delegated <= 1; ++delegated)
        for (child_write_replace = WRITE_SIZE; child_write_replace <= WRITE_NONCE;
             ++child_write_replace)
            child_report(&live, 0);
    delegated = 0;
    child_write_replace = WRITE_EXACT;
    child_report(&live, 0);
    check(live.vxd == S2_LIVE_PRESENT && live.version == 0x0122 &&
          live.capabilities == 0x80000032UL && live.dos == S2_LIVE_ABSENT &&
          mux_queries == PLAT_MX_LAST - PLAT_MX_FIRST + 1, "child suffix without DOS");
    delegated = 1;
    child_report(&live, 0);
    fail_reply_close = 1;
    child_report(&live, 0);
    delegated = fail_reply_close = 0;
    pm_version = 0xffff;
    child_report(&live, 0);
    check(live.vxd == S2_LIVE_UNREADABLE && !live.version && !live.capabilities,
          "child PM failure sentinel");
    pm_version = 0x0122;
    child_report(&live, 1);
    pm_selector = 0;
    child_report(&live, 0);
    check(live.vxd == S2_LIVE_UNREADABLE && pm_sequence == 1, "offset without selector");
    pm_selector = 7;
    memcpy(resident_bytes, "W3CB\x22\x01\x00\x08", 8);
    memcpy(resident_bytes + 16, "\x7f\x00\x00\x80", 4);
    resident_bytes[20] = 0x12;
    resident_bytes[2046] = 0x34;
    resident_segment = 0x9000;
    resident_bytes[7] = 7;
    child_report(&live, 0);
    check(live.dos == S2_LIVE_UNREADABLE && mappings == 1 &&
          !live.options && !live.options2, "invalid resident block size");
    resident_bytes[7] = 8;
    resident_segment = 0xc800;
    child_report(&live, 0);
    check(live.dos == S2_LIVE_PRESENT && mappings == 1 &&
          live.options == 0x12 && live.options2 == 0x34, "upper memory resident");
    {
        unsigned i, byte;
        for (i = 0; i < sizeof(dos_pairs) / sizeof(dos_pairs[0]); ++i) {
            resident_bytes[4] = (unsigned char)dos_pairs[i].version;
            resident_bytes[5] = (unsigned char)(dos_pairs[i].version >> 8);
            for (byte = 0; byte < 4; ++byte)
                resident_bytes[16 + byte] = (unsigned char)(dos_pairs[i].caps >> (8 * byte));
            child_report(&live, 0);
            check(mappings == 1, "DOS pair probe maps the resident block");
            if (dos_pairs[i].accepted) {
                check(live.dos == S2_LIVE_PRESENT && live.options == 0x12 &&
                      live.options2 == 0x34, "accepted DOS pair reports live options");
            } else {
                check(live.dos == S2_LIVE_UNREADABLE && !live.options &&
                      !live.options2, "rejected DOS pair does not report options");
            }
        }
    }
    resident_bytes[4] = 0x23;
    resident_bytes[16] = 0x6e;
    resident_segment = 0xff80;
    child_report(&live, 0);
    check(live.dos == S2_LIVE_PRESENT && mappings == 1, "resident ends at one MiB");
    resident_offset = 1;
    child_report(&live, 0);
    check(live.dos == S2_LIVE_UNREADABLE && !mappings &&
          !live.options && !live.options2, "resident straddles one MiB");
    resident_segment = 0x9000;
    resident_offset = 0xf801;
    child_report(&live, 0);
    check(live.dos == S2_LIVE_UNREADABLE && !mappings, "resident crosses segment limit");
}
#endif

/* Retirement edges after a cold boot: request, reply, owner and lock
 * removal each take a remove and a barrier. */
#define RETIRE_LOCK_DURABLE (2u * (S2_SCRATCH_LOCK + 1u))

static void persistent_reopen_cases(const S2Target *target, unsigned cleanups_before)
{
    S2Live live;
    unsigned i;

    /* A cold reopen is cut after the scratch lock removal is durable. */
    cold_reopen = 1;
    retire_edge = 0;
    retire_cut = RETIRE_LOCK_DURABLE + 1u;
    check(s2_bridge(&bridge, target, &live) == SP_PREREQUISITE &&
          orphan_cleanups == cleanups_before, "cut cold retirement holds");
    retire_cut = 0;
    ns_crash();
    for (i = 0; i < NS_NAMES; ++i)
        check(!ns_durable[i] == (i <= S2_SCRATCH_LOCK), "durable map is RSV only");
    cold_reopen = 0;
    check(s2_bridge(&bridge, target, &live) == SP_PREREQUISITE &&
          orphan_cleanups == cleanups_before && ns_durable[S2_SCRATCH_RSV],
          "same boot reopen preserves the reservation-only suffix");

    /* A scratch lock recreated after its durable removal is not the
     * reserved lock. Cold reopen holds without removing anything. */
    ns_working[S2_SCRATCH_LOCK] = ns_durable[S2_SCRATCH_LOCK] = NS_COMPLETE;
    ns_lock = ++ns_serial;
    cold_reopen = 1;
    check(s2_bridge(&bridge, target, &live) == SP_PREREQUISITE &&
          orphan_cleanups == cleanups_before && ns_durable[S2_SCRATCH_LOCK] &&
          ns_durable[S2_SCRATCH_RSV] && ns_durable[S2_SCRATCH_DIRECTORY],
          "cold reopen refuses a recreated scratch lock");
    ns_working[S2_SCRATCH_LOCK] = ns_durable[S2_SCRATCH_LOCK] = 0;
    ns_lock = ns_reserved_lock;

    /* The directory unlink is lost before its barrier. */
    retire_edge = 0;
    retire_cut = 4u;
    check(s2_bridge(&bridge, target, &live) == SP_PREREQUISITE &&
          orphan_cleanups == cleanups_before && !ns_working[S2_SCRATCH_DIRECTORY] &&
          ns_durable[S2_SCRATCH_DIRECTORY], "directory unlink not yet durable");
    retire_cut = 0;
    ns_crash();
    check(ns_durable[S2_SCRATCH_DIRECTORY] && !ns_durable[S2_SCRATCH_RSV] &&
          ns_working[S2_SCRATCH_DIRECTORY], "crash restores the durable directory");
    check(s2_bridge(&bridge, target, &live) == SP_OK &&
          orphan_cleanups == cleanups_before + 1u && ns_state() == SJ_BEFORE &&
          !ns_durable[S2_SCRATCH_DIRECTORY],
          "cold reopen retires the remaining directory, then probes");
    cold_reopen = 0;
}

static void publication_cuts(void)
{
    static const S2ScratchName trailers[] = { S2_SCRATCH_OWN, S2_SCRATCH_REQ, S2_SCRATCH_RPL };
    static const char *const messages[] = {
        "OWN trailer cut after durable RSV", "REQ trailer cut after durable RSV",
        "RPL trailer cut after durable RSV"
    };
    S2Live live;
    unsigned i, j, old_launches = launches, old_writes = writes;

    persistent_mode = 1;
    random_unavailable = 1;
    check(s2_bridge(&bridge, &inv.target, &live) == SP_PREREQUISITE &&
          writes == old_writes && launches == old_launches,
          "unavailable randomness stops publication");
    check(ns_working[S2_SCRATCH_RSV] == NS_ABSENT &&
          ns_durable[S2_SCRATCH_RSV] == NS_ABSENT, "unavailable randomness leaves no RSV");
    random_unavailable = 0;

    for (persist_torn = 0; persist_torn <= 1; ++persist_torn)
        for (i = 0; i < sizeof(trailers) / sizeof(trailers[0]); ++i) {
            publish_cut = i + 2u;
            ++old_writes;
            check(s2_bridge(&bridge, &inv.target, &live) == SP_PREREQUISITE &&
                  power_lost && launches == old_launches && !live.version,
                  "trailer cut prevents delegation");
            check(ns_working[S2_SCRATCH_RSV] == NS_COMPLETE &&
                  ns_durable[S2_SCRATCH_RSV] == NS_COMPLETE &&
                  ns_working[trailers[i]] == NS_TORN, messages[i]);
            ns_crash();
            for (j = 0; j < sizeof(trailers) / sizeof(trailers[0]); ++j) {
                int expected = j < i ? NS_COMPLETE : j == i && persist_torn ? NS_TORN : NS_ABSENT;

                check(ns_working[trailers[j]] == expected, messages[i]);
            }
            check(scratch == SJ_INCOMPLETE &&
                  s2_bridge(&bridge, &inv.target, &live) == SP_PREREQUISITE &&
                  writes == old_writes && launches == old_launches &&
                  ns_durable[S2_SCRATCH_RSV] == NS_COMPLETE,
                  "same boot reopen holds partial publication");
            memset(ns_working, 0, sizeof(ns_working));
            memset(ns_durable, 0, sizeof(ns_durable));
            scratch = SJ_BEFORE;
            power_lost = 0;
        }
    persist_torn = 0;
    publish_cut = 0;
    persistent_mode = 0;
    S2_COMPLETE("publication_cuts");
}

static void bridge_cases(void)
{
    S2Live live;
    unsigned i, old_launches, old_writes;
    int authority;
    S2BridgeKey key;

    check(s2_bridge_request(&identity_key, reply_wire), "empty request");
    reply_wire[30] = 1;
    {
        SU32 crc = sj_crc32(0, reply_wire, 38);
        for (i = 0; i < 4; ++i)
            reply_wire[38 + i] = (unsigned char)(crc >> (8 * i));
    }
    check(!s2_bridge_request_key(reply_wire, sizeof(reply_wire), &key),
          "request with valid CRC and nonzero payload");
    memset(&live, 0, sizeof(live));
    live.options = 1;
    check(!s2_bridge_pack(&identity_key, &live, reply_wire), "options without resident");

    for (i = 0; i < 4; ++i) {
        vxd_present = (i & 1) != 0;
        dos_present = (i & 2) != 0;
        pm_caps = vxd_present && i != 3 ? 0x80000032UL : 0;
        check(s2_bridge(&bridge, &inv.target, &live) == SP_OK &&
              live.vxd == vxd_present && live.dos == dos_present &&
              live.version == (vxd_present ? 0x122 : 0) &&
              live.capabilities == (i == 1 ? 0x80000032UL : 0) &&
              live.options == (dos_present ? 0x1234 : 0) &&
              scratch == SJ_BEFORE, "old/new/absent VxD and independent DOS report");
    }
    check(lookups == 4 && pm_calls == 2 && resident_calls == 4, "only protected-mode VxD calls");
    vxd_present = dos_present = S2_LIVE_UNREADABLE;
    check(s2_bridge(&bridge, &inv.target, &live) == SP_OK &&
          live.vxd == S2_LIVE_UNREADABLE && live.dos == S2_LIVE_UNREADABLE,
          "unreadable service remains distinct from absent");
    for (i = 1; i <= 7; ++i) {
        bad_reply = i;
        check(s2_bridge(&bridge, &inv.target, &live) == SP_PREREQUISITE &&
              scratch == SJ_BEFORE && !live.version, "invalid reply cleaned and suppressed");
    }
    bad_reply = 0;
    foreign = 1;
    check(s2_bridge(&bridge, &inv.target, &live) == SP_PREREQUISITE &&
          scratch == SJ_AFTER, "target revalidation after delegation");
    scratch = SJ_BEFORE;
    foreign = 0;
    for (i = 1; i <= 9; ++i) {
        edge = 0;
        cut = i;
        check(s2_bridge(&bridge, &inv.target, &live) == SP_PREREQUISITE,
              "scratch request/reply/cleanup cut holds");
        cut = 0;
        check(s2_bridge(&bridge, &inv.target, &live) == SP_OK &&
              scratch == SJ_BEFORE, "reopen owned scratch");
    }
    i = cleanups;
    old_launches = launches;
    lose_delegate = authority = 1;
    check(s2_bridge_run(&bridge, &inv.target, &live, &authority) == SP_PREREQUISITE &&
          !authority &&
          cleanups == i && launches == old_launches && scratch == SJ_AFTER,
          "uncertain delegation leaves publication reserved");
    lose_delegate = 0;
    scratch = SJ_BEFORE;

    i = cleanups;
    revalidations = reacquires = 0;
    uncertain_launch = authority = 1;
    check(s2_bridge_run(&bridge, &inv.target, &live, &authority) == SP_PREREQUISITE &&
          !authority &&
          cleanups == i && !revalidations && !reacquires && scratch == SJ_AFTER,
          "uncertain child status blocks reacquisition and cleanup");
    uncertain_launch = 0;
    scratch = SJ_BEFORE;

    persistent_mode = uncertain_launch = authority = 1;
    old_writes = writes;
    i = orphan_cleanups;
    check(s2_bridge_run(&bridge, &inv.target, &live, &authority) == SP_PREREQUISITE &&
          !authority && child_may_run && writes == old_writes + 1u,
          "launch can remain live before the child opens either lock");
    uncertain_launch = 0;
    check(s2_bridge(&bridge, &inv.target, &live) == SP_PREREQUISITE &&
          orphan_cleanups == i && writes == old_writes + 1u && scratch == SJ_AFTER,
          "same boot reopen holds the possibly launched reservation");
    child_may_run = 0;
    check(ns_durable[S2_SCRATCH_DIRECTORY] && ns_durable[S2_SCRATCH_REQ] &&
          ns_state() == SJ_AFTER, "durable publication before reopen");
    persistent_reopen_cases(&inv.target, i);
    partial_return = authority = 1;
    i = cleanups;
    check(s2_bridge_run(&bridge, &inv.target, &live, &authority) == SP_PREREQUISITE &&
          !authority && partial_closes == 1u && cleanups == i && scratch == SJ_AFTER,
          "failed scratch lock return releases only the returned shared handle");
    partial_return = persistent_mode = 0;
    scratch = SJ_BEFORE;

    planned_lock = s2_text("C:\\12345678\\12345678\\12345678\\12345678\\A");
    check(planned_lock.length == 40u &&
          s2_bridge(&bridge, &inv.target, &live) == SP_OK, "40-byte delegated lock");
    old_writes = writes;
    planned_lock = s2_text("C:\\12345678\\12345678\\12345678\\12345678\\AB");
    check(planned_lock.length == 41u &&
          s2_bridge(&bridge, &inv.target, &live) == SP_PREREQUISITE &&
          old_writes == writes, "41-byte delegated lock before scratch");
    planned_lock.length = 0;
    old_launches = launches;
    old_writes = writes;
    bad_after = 1;
    check(s2_bridge(&bridge, &inv.target, &live) == SP_PREREQUISITE &&
          launches == old_launches && writes == old_writes + 1 &&
          scratch == SJ_BEFORE && !live.version, "request incomplete after barrier");
    bad_after = 0;
    keep_residue = 1;
    vxd_present = S2_LIVE_PRESENT;
    check(s2_bridge(&bridge, &inv.target, &live) == SP_PREREQUISITE &&
          launches == old_launches + 1 && writes == old_writes + 2 &&
          scratch == SJ_INCOMPLETE && !live.version, "reply discarded on cleanup residue");
    old_launches = launches;
    old_writes = writes;
    check(s2_bridge(&bridge, &inv.target, &live) == SP_PREREQUISITE &&
          launches == old_launches && writes == old_writes, "residue blocks a new request");
    keep_residue = 0;
    i = cleanups;
    scratch = SJ_FOREIGN;
    check(s2_bridge(&bridge, &inv.target, &live) == SP_PREREQUISITE &&
          cleanups == i, "foreign scratch preserved");
    S2_COMPLETE("bridge_cases");
}

static void input_cases(void)
{
    SFacts facts;

    inv.input9x = &input;
    inv.facts.keyboard_survives = inv.facts.pointer_survives = 1;
    input.installed.status = S2_VERSION_ABSENT;
    input.service = S2_SERVICE_IDLE;
    check(s2_input(&inv, &plan, &facts) == SP_OK && !facts.outage, "fresh bind");
    input.installed.status = S2_VERSION_READABLE;
    input.installed.ms = 1;
    input.option_b = 1;
    check(s2_input(&inv, &plan, &facts) == SP_OK && facts.outage, "old input without worker");
    input.installed.status = S2_VERSION_UNREADABLE;
    check(s2_input(&inv, &plan, &facts) == SP_OK && facts.outage, "unreadable old input");
    plan.unattended = 1;
    check(s2_input(&inv, &plan, &facts) == SP_PREREQUISITE && facts.outage, "unattended outage");
    plan.unattended = 0;
    inv.facts.keyboard_survives = 0;
    check(s2_input(&inv, &plan, &facts) == SP_PREREQUISITE, "missing keyboard");
    inv.facts.keyboard_survives = 1;
    inv.facts.pointer_survives = 0;
    check(s2_input(&inv, &plan, &facts) == SP_PREREQUISITE, "missing pointer");
    inv.facts.pointer_survives = 1;
    input.service = S2_SERVICE_UNREADABLE;
    check(s2_input(&inv, &plan, &facts) == SP_PREREQUISITE, "unreadable service");
    S2_COMPLETE("input_cases");
}

typedef struct {
    S2BridgeKey reservation;
    unsigned char wire[3][S2_BRIDGE_BYTES];
    unsigned state, failed_close, writes;
} ChildOwnership;

static int child_reservation(void *ctx, const S2BridgeKey *key, SSpan path, int held)
{
    ChildOwnership *child = ctx;

    if (key->nonce != child->reservation.nonce ||
        key->target != child->reservation.target ||
        key->boot != child->reservation.boot ||
        child->state != (held ? (path.length ? 3u : 2u) : 0u))
        return SIO_FOREIGN;
    return SIO_OK;
}

static int child_share(void *ctx, SSpan path)
{
    ChildOwnership *child = ctx;

    if (child->state || !path.length)
        return SIO_FOREIGN;
    child->state = 1u;
    return SIO_OK;
}

static int child_scratch(void *ctx)
{
    ChildOwnership *child = ctx;

    if (child->state > 1u)
        return SIO_FOREIGN;
    child->state |= 2u;
    return SIO_OK;
}

static int child_read(void *ctx, unsigned member, void *out, unsigned size)
{
    ChildOwnership *child = ctx;

    if (!(child->state & 2u) || member > 2u || size != S2_BRIDGE_BYTES)
        return SIO_FOREIGN;
    memcpy(out, child->wire[member], size);
    return SIO_OK;
}

static int child_write(void *ctx, const void *reply, unsigned size)
{
    ChildOwnership *child = ctx;

    if (!(child->state & 2u) || size != S2_BRIDGE_BYTES)
        return SIO_FOREIGN;
    memcpy(child->wire[S2_PROBE_RPL], reply, size);
    ++child->writes;
    return SIO_OK;
}

static int child_drop_scratch(void *ctx)
{
    ChildOwnership *child = ctx;

    child->state &= ~2u;
    return child->failed_close ? SIO_UNREADABLE : SIO_OK;
}

static int child_drop_share(void *ctx)
{
    ChildOwnership *child = ctx;

    if (child->state != 1u)
        return SIO_FOREIGN;
    child->state = 0;
    return SIO_OK;
}

/* The v2 layout has the same length-prefixed fields without the
 * per-file nonce bytes. Reframe the valid v3 record in that layout. */
static void refuse_reservation_v2(unsigned char *record, unsigned n, S2Reservation *decoded)
{
    unsigned i, end = n - 4u, at = 20u, out = at;
    SU32 crc;

    for (i = 0; i < 9u + 2u * S2_RSV_FILES; ++i) {
        unsigned size = 2u + record[at] + 256u * record[at + 1u];

        memmove(record + out, record + at, size);
        at += size;
        out += size;
        if (i >= 9u && (i - 9u) % 2u)
            at += S2_RSV_NONCE_BYTES;
    }
    check(at == end, "v2 fixture removes every nonce field");
    n = out + 4u;
    record[4] = 2;
    record[6] = (unsigned char)n;
    record[7] = (unsigned char)(n >> 8);
    crc = sj_crc32(0, record, out);
    for (i = 0; i < 4u; ++i)
        record[out + i] = (unsigned char)(crc >> (8u * i));
    decoded->key.nonce = 0;
    check(!s2_rsv_decode(record, n, decoded) && !decoded->key.nonce,
          "valid RSV v2 refused at the version gate");
}

static void reservation_cases(void)
{
    static S2Reservation expected, decoded;
    static unsigned char record[1024], journal[128];
    static const char *const journal_paths[] = {
        "C:\\STATE\\JNL0\\SEL.DAT", "C:\\STATE\\JNL0\\REC.DAT",
        "C:\\STATE\\JNL1\\SEL.DAT", "C:\\STATE\\JNL1\\REC.DAT"
    };
    unsigned at = 0;
    unsigned n, i;
    static const char *const files[S2_RSV_FILES] = {
        "C:\\S2SCR\\S2PROBE.LCK", "C:\\S2SCR\\S2PROBE.RSV", "C:\\S2SCR\\S2PROBE.OWN",
        "C:\\S2SCR\\S2PROBE.REQ", "C:\\S2SCR\\S2PROBE.RPL"
    };
    static unsigned char ids[S2_RSV_FILES][S2_FILE_IDENTITY];
    static unsigned char directory[S2_DIRECTORY_IDENTITY];

    expected.key = identity_key;
    expected.target = s2_text("WINDOWS|PROFILE|HIVES");
    expected.boot = s2_text("BOOT-123");
    expected.volume = s2_text("VOLUME");
    expected.parent = s2_text("PARENT");
    s2_directory_identity(directory, 1, 2, 3, 0x10);
    expected.directory.bytes = (const char *)directory;
    expected.directory.length = sizeof(directory);
    expected.scratch = s2_text("C:\\S2SCR");
    for (i = 0; i < S2_RSV_FILES; ++i) {
        expected.paths[i] = s2_text(files[i]);
        memset(expected.nonces[i].bytes, i + 1u, S2_RSV_NONCE_BYTES);
        s2_file_identity(ids[i], 1, 0, i + 1u, 1, 0);
        expected.identities[i].bytes = (const char *)ids[i];
        expected.identities[i].length = S2_FILE_IDENTITY;
    }
    for (i = 0; i < S2_RSV_JOURNAL; ++i) {
        unsigned length = (unsigned)strlen(journal_paths[i]);
        journal[at] = (unsigned char)length;
        memcpy(journal + at + 2u, journal_paths[i], length);
        at += length + 6u;
    }
    expected.journal.bytes = (const char *)journal;
    expected.journal.length = at;
    n = s2_rsv_encode(&expected, record, sizeof(record));
    check(n && record[4] == 3 && !record[5] && s2_rsv_decode(record, n, &decoded) &&
          !memcmp(expected.nonces, decoded.nonces, sizeof(expected.nonces)) &&
          s2_equal(expected.target, decoded.target) && s2_equal(expected.boot, decoded.boot) &&
          s2_equal(expected.directory, decoded.directory) &&
          s2_equal(expected.paths[4], decoded.paths[4]) && !decoded.shared_path.length &&
          s2_equal(expected.journal, decoded.journal), "RSV encodes exact namespace and explicit absence");
    if (n) {
        check(!s2_rsv_decode(record, n - 1u, &decoded), "torn RSV refused");
        record[22] ^= 1;
        check(!s2_rsv_decode(record, n, &decoded), "changed RSV CRC refused");
        record[22] ^= 1;
        refuse_reservation_v2(record, n, &decoded);
    }
    expected.paths[4] = s2_text("D:\\S2SCR\\S2PROBE.RPL");
    check(!s2_rsv_encode(&expected, record, sizeof(record)), "foreign reply path refused");
    S2_COMPLETE("reservation_cases");
}

static void child_binding_cases(void)
{
    static const S2Probe probe = { 0, lookup_pm, call_pm, resident };
    static ChildOwnership child;
    static const S2BridgeChild io = {
        &child, child_reservation, child_share, child_scratch, child_read,
        child_write, child_drop_scratch, child_drop_share
    };
    unsigned char wire[S2_BRIDGE_BYTES];
    char tail[127];
    SSpan lock = s2_text("C:\\PLAT\\PLAT.LCK"), arg;
    S2Live live;

    memset(&child, 0, sizeof(child));
    child.reservation = identity_key;
    ++child.reservation.nonce;
    s2_bridge_request(&identity_key, wire);
    s2_bridge_request(&child.reservation, child.wire[S2_PROBE_REQ]);
    memcpy(child.wire[S2_PROBE_OWN], child.wire[S2_PROBE_REQ], S2_BRIDGE_BYTES);
    check(s2_probe_tail(wire, lock, tail, sizeof(tail)), "encode exact child request");
    check(tail[85] == ' ' && !strcmp(tail + 86, lock.bytes), "append exact lock argument");
    arg.bytes = tail + 1;
    arg.length = 84u;
    check(s2_probe_child(&io, &probe, arg, s2_text("")) == SIO_FOREIGN &&
          !child.writes && !child.state, "substituted cwd with internally consistent reservation");
    child.reservation = identity_key;
    memcpy(child.wire[S2_PROBE_REQ], wire, S2_BRIDGE_BYTES);
    check(s2_probe_child(&io, &probe, arg, lock) == SIO_FOREIGN &&
          !child.writes && !child.state, "wrong OWN refused before reply write");
    memcpy(child.wire[S2_PROBE_OWN], wire, S2_BRIDGE_BYTES);
    child.wire[S2_PROBE_REQ][1] ^= 1;
    check(s2_probe_child(&io, &probe, arg, lock) == SIO_FOREIGN &&
          !child.writes, "wrong on-disk REQ refused");
    child.wire[S2_PROBE_REQ][1] ^= 1;
    child.wire[S2_PROBE_RPL][41] = 1;
    check(s2_probe_child(&io, &probe, arg, lock) == SIO_FOREIGN &&
          !child.writes, "nonzero reply refused");
    child.wire[S2_PROBE_RPL][41] = 0;
    check(s2_probe_child(&io, &probe, arg, lock) == SIO_OK && !child.state &&
          child.writes == 1u &&
          s2_bridge_unpack(&identity_key, child.wire[S2_PROBE_RPL], S2_BRIDGE_BYTES, &live),
          "child commits only under shared then scratch exclusion");
    memset(child.wire[S2_PROBE_RPL], 0, S2_BRIDGE_BYTES);
    child.failed_close = 1;
    check(s2_probe_child(&io, &probe, arg, lock) == SIO_UNREADABLE &&
          child.writes == 2u && !child.state, "close fault cannot return child success");
    S2_COMPLETE("child_binding_cases");
}

typedef struct {
    unsigned working, durable, edge, cut;
    int foreign;
} ScratchRetirement;

static int scratch_prefix(void *opaque, unsigned removed)
{
    ScratchRetirement *ret = opaque;

    return !ret->foreign && ret->durable == removed ? SIO_OK : SIO_FOREIGN;
}

static int scratch_remove(void *opaque, S2ScratchName name)
{
    ScratchRetirement *ret = opaque;

    if (++ret->edge == ret->cut || ret->working != (unsigned)name ||
        ret->working != ret->durable)
        return SIO_UNREADABLE;
    ++ret->working;
    return SIO_OK;
}

static int scratch_flush(void *opaque)
{
    ScratchRetirement *ret = opaque;

    if (++ret->edge == ret->cut)
        return SIO_UNREADABLE;
    ret->durable = ret->working;
    return SIO_OK;
}

static void scratch_retirement_cases(void)
{
    static ScratchRetirement state;
    static const S2ScratchRetire io = { &state, scratch_prefix, scratch_remove, scratch_flush };
    unsigned cut;

    for (cut = 1; cut <= 2u * (S2_SCRATCH_DIRECTORY + 1u); ++cut) {
        memset(&state, 0, sizeof(state));
        state.cut = cut;
        check(s2_scratch_retire(&io, 0) == SIO_UNREADABLE &&
              state.durable == (cut - 1u) / 2u,
              "each scratch cleanup cut preserves the exact durable prefix");
        state.working = state.durable;
        state.cut = 0;
        check(s2_scratch_retire(&io, state.durable) == SIO_OK &&
              state.durable == S2_SCRATCH_DIRECTORY + 1u,
              "scratch reopen retires only the remaining suffix");
    }
    state.durable = state.working = S2_SCRATCH_RSV;
    state.foreign = 1;
    check(s2_scratch_retire(&io, state.durable) == SIO_FOREIGN &&
          state.durable == S2_SCRATCH_RSV, "foreign post-lock RSV holds");
    S2_COMPLETE("scratch_retirement_cases");
}

typedef struct {
    unsigned next, cut;
    int reference, retired, directory, proof;
} StageFixture;

static int stage_edge(void *opaque, S2StageEdge edge, SJWord generation,
                      const SPlan *p, const SRecipe *r)
{
    StageFixture *state = opaque;

    (void)p;
    (void)r;
    if (generation != 2u || state->next != (unsigned)edge)
        return SIO_FOREIGN;
    if (edge == S2_STAGE_INCOMING && (!manifest_open || !image_open))
        return SIO_FOREIGN;
    if (state->cut == (unsigned)edge + 1u)
        return SIO_UNREADABLE;
    ++state->next;
    if (edge == S2_STAGE_RETIRE)
        state->retired = 1;
    if (edge == S2_STAGE_DROP_OWN)
        state->proof = 0;
    if (edge == S2_STAGE_DROP_DIRECTORY) {
        if (!state->retired || state->proof)
            return SIO_FOREIGN;
        state->directory = 0;
    }
    if (edge == S2_STAGE_DROP_RETIRE) {
        if (state->directory)
            return SIO_FOREIGN;
        state->retired = 0;
    }
    return SIO_OK;
}

static int stage_unreferenced(void *opaque, SJWord generation)
{
    StageFixture *state = opaque;

    return generation == 2u && !state->reference ? SIO_OK : SIO_FOREIGN;
}

static void image_publish_cases(void)
{
    static const char present[] =
        "010101004102000000020000002000200100000003000000"
        "0000000000000000000000000000000000000000000000000000000000000000"
        "1111111111111111111111111111111111111111111111111111111111111111";
    static const char absent[] = "010001004102000000020000002000";
    static const char *const tags[] = {
        "SRC-BEFORE=", "DST-BEFORE=", "SRC-AFTER=", "DST-AFTER="
    };
    static char bytes[4][sizeof(present) + 12u];
    static SSpan dep[4];
    static SEffect effects[3];
    static SChange child;
    static SPlan p;
    unsigned i;

    for (i = 0; i < 4u; ++i) {
        strcpy(bytes[i], tags[i]);
        strcat(bytes[i], i == 0u || i == 3u ? present : absent);
        dep[i] = s2_text(bytes[i]);
    }
    memset(effects, 0, sizeof(effects));
    effects[0].rule = s2_text("image-publish");
    effects[0].forward.object.kind = SP_FAT_RENAME;
    effects[0].forward.object.scope = SP_INSTANCE;
    effects[0].forward.object.object = s2_text("C:\\WINDOWS\\SYSTEM\\PLAT.VXD");
    effects[0].forward.object.field = s2_text("C:\\WINDOWS\\SYSTEM\\O0000000.1");
    effects[0].forward.before.presence = SP_PRESENT;
    effects[0].dependencies = dep;
    effects[0].dependency_count = 4u;
    effects[1] = effects[0];
    effects[1].forward.object.object = s2_text("C:\\WINDOWS\\SYSTEM\\V0000000.1");
    effects[1].forward.object.field = effects[0].forward.object.object;
    p.target.volume = s2_text("A");
    p.target.installation = s2_text("C:\\WINDOWS");
    p.effects = effects;
    p.effect_count = 2u;
    check(s2_image_sequence(&p, 1u), "adjacent canonical save and incoming publication");
    {
        /* Internally consistent moves under another directory on the
         * selected volume, and the canonical directory of another tree. */
        static const char *const trees[] = { "C:\\WINDOWS", "C:\\WIN" };
        static const char *const names[][3] = {
            { "C:\\OTHER\\PLAT.VXD", "C:\\OTHER\\O0000000.1", "C:\\OTHER\\V0000000.1" },
            { "C:\\WINDOWS\\PLAT.VXD", "C:\\WINDOWS\\O0000000.1", "C:\\WINDOWS\\V0000000.1" },
            { "C:\\WINDOWS\\SYSTEM\\PLAT.VXD", "C:\\WINDOWS\\SYSTEM\\O0000000.1",
              "C:\\WINDOWS\\SYSTEM\\V0000000.1" }
        };
        static SEffect moved[2];
        unsigned k;

        for (k = 0; k < 3u; ++k) {
            moved[0] = effects[0];
            moved[1] = effects[1];
            moved[0].forward.object.object = moved[1].forward.object.field = s2_text(names[k][0]);
            moved[0].forward.object.field = s2_text(names[k][1]);
            moved[1].forward.object.object = s2_text(names[k][2]);
            p.target.installation = s2_text(trees[k == 2u]);
            p.effects = moved;
            check(!s2_image_sequence(&p, 1u),
                  "image moves outside the selected installation's SYSTEM directory refused");
        }
        p.target.installation = s2_text("C:\\WINDOWS");
        p.effects = effects;
    }
    check(!s2_image_sequence(&p, 2u), "foreign generation side names refused");
    p.effects = effects + 1;
    p.effect_count = 1u;
    check(s2_image_sequence(&p, 1u), "pre-run absence admits lone incoming move");
    p.effects = effects;
    check(!s2_image_sequence(&p, 1u), "save move alone refused");
    p.effect_count = 3u;
    effects[2].forward.object.kind = SP_FLAT_ATTRS;
    effects[2].forward.object.object = s2_text("V0000000.1");
    check(!s2_image_sequence(&p, 1u), "side-name attribute bracket refused");
    effects[2].forward.object.kind = SP_FLAT_FILE;
    effects[2].forward.object.object = s2_text("PLAT.VXD");
    check(!s2_image_sequence(&p, 1u), "canonical flat-file overlap refused");
    memset(effects + 2, 0, sizeof(*effects));
    effects[2].rule = s2_text("native-bind");
    effects[2].forward.object.kind = SP_9X_BIND;
    child.object.kind = SP_FLAT_FILE;
    child.object.object = s2_text("PLAT.VXD");
    effects[2].children = &child;
    effects[2].child_count = 1;
    check(!s2_image_sequence(&p, 1u), "native child overlaps absolute publication path");
    effects[2] = effects[1];
    effects[1].rule = s2_text("unrelated");
    effects[1].forward.object.kind = SP_FLAT_INI;
    check(!s2_image_sequence(&p, 1u), "non-adjacent pair refused");
    S2_COMPLETE("image_publish_cases");
}

static int stage_copy(void *opaque, SJWord generation, const S2Path *inf,
                      const S2Reader *image, const S2Reader *text, const S2Reader *inv)
{
    (void)inv;
    if (!manifest_open || !image_open || !image->length || !text->length ||
        !s2_equal(inf->directory, spec.directory))
        return SIO_FOREIGN;
    return stage_edge(opaque, S2_STAGE_COPY, generation, 0, 0);
}

static int stage_incoming(void *opaque, SJWord generation, const S2Path *inf,
                          const S2Reader *image, const S2Reader *text, const S2Reader *inv)
{
    if (!staged_open || !manifest_open || !image_open || !inf->directory.length ||
        !image->length || !text->length || inv->status != SIO_OK)
        return SIO_FOREIGN;
    return stage_edge(opaque, S2_STAGE_INCOMING, generation, 0, 0);
}

static void stage_cuts(void)
{
    StageFixture state;
    S2StageIO adapter;
    S2IO io;
    S2Media candidate;
    static SPlan staged;
    unsigned i;
    char name[11];
    S2ImageSlot slot;
    SSpan descriptor;

    adapter.ctx = &state;
    adapter.edge = stage_edge;
    adapter.unreferenced = stage_unreferenced;
    adapter.copy = stage_copy;
    adapter.incoming = stage_incoming;
    memset(&io, 0, sizeof(io));
    memset(&candidate, 0, sizeof(candidate));
    {
        static SManifest media_row;

        media_row = manifest;
        media_row.source = s2_text("A:\\MEDIA");
        media_row.identity = s2_text("manifest");
        candidate.manifest = &media_row;
        ts2_package(&io, &candidate, &media_row);
    }
    io.stage = &adapter;
    expected_stage = 2u;
    staged.manifest = candidate.manifest->identity;
    staged.source = candidate.manifest->source;
    staged.pair_image = candidate.manifest->flat_provider.image_hash;
    staged.pair_inf = spec.inf_hash;
    strcpy(inf_bytes, admitted_inf);
    for (i = S2_STAGE_RESERVE; i <= S2_STAGE_VERIFY; ++i) {
        memset(&state, 0, sizeof(state));
        state.cut = i + 1u;
        check(s2_stage_media(&io, &candidate, &staged, 2u, &pair) != SIO_OK &&
              state.next == i && !manifest_open && !image_open,
              "stage failure stops at durability edge");
    }
    memset(&state, 0, sizeof(state));
    check(s2_stage_media(&io, &candidate, &staged, 2u, &pair) == SIO_OK &&
          state.next == S2_STAGE_VERIFY + 1u && !manifest_open && !image_open,
          "copy pins the media pair and manifest through both source copies");
    expected_stage = 1u;
    for (i = S2_STAGE_RETIRE; i <= S2_STAGE_CLEAR; ++i) {
        memset(&state, 0, sizeof(state));
        state.directory = state.proof = 1;
        state.next = S2_STAGE_RETIRE;
        state.cut = i + 1u;
        check(s2_retire_generation(&adapter, 2u) == SIO_UNREADABLE &&
              state.next == i && state.retired ==
              (i > S2_STAGE_RETIRE && i <= S2_STAGE_DROP_RETIRE),
              "retirement proof survives through directory removal");
    }
    state.next = S2_STAGE_RETIRE;
    state.reference = 1;
    check(s2_retire_generation(&adapter, 2u) == SIO_FOREIGN &&
          state.next == S2_STAGE_RETIRE, "referenced generation preserved");
    state.reference = state.cut = 0;
    state.directory = state.proof = 1;
    check(s2_retire_generation(&adapter, 2u) == SIO_OK &&
          !state.directory && !state.proof && !state.retired, "exact retirement suffix");
    check(s2_generation_name('G', 0x1234ABCDUL, name) &&
          !strcmp(name, "G1234ABC.D"), "generation name preserves all digits");

    descriptor = s2_text("DST-BEFORE=010001004102000000020000002000");
    check(s2_image_slot(descriptor, 1u, &slot) && !slot.present &&
          slot.parent == 2 && slot.sector == 2 && slot.offset == 32u,
          "absent image endpoint retains volume, parent and slot");
    check(!s2_image_slot(descriptor, 0u, &slot), "image dependency tag and order");
    descriptor = s2_text("DST-BEFORE=010001004102000000020000002100");
    check(!s2_image_slot(descriptor, 1u, &slot), "unaligned absent slot refused");
    descriptor = s2_text("DST-BEFORE=010001004102000000000000002000");
    check(!s2_image_slot(descriptor, 1u, &slot), "image slot refuses sector zero");
    descriptor = s2_text("DST-BEFORE=010001004101000000020000002000");
    check(!s2_image_slot(descriptor, 1u, &slot), "image slot refuses parent below two");
    descriptor = s2_text("DST-BEFORE=010001004102000000020000000002");
    check(!s2_image_slot(descriptor, 1u, &slot), "image slot refuses offset 512");
    descriptor = s2_text(
        "SRC-BEFORE=0101010041020000000200000020002001000000F7FFFF0F"
        "0000000000000000000000000000000000000000000000000000000000000000"
        "1111111111111111111111111111111111111111111111111111111111111111");
    check(!s2_image_slot(descriptor, 0u, &slot), "image slot refuses reserved cluster");
    S2_COMPLETE("image_slot_bounds");
    S2_COMPLETE("stage_cuts");
}

static S2Context install_context;
static SCheckpoint install_checkpoint;
static S2InstallRoute install_route;
static S2InstallResult installed;
static SEffect install_effect;
static unsigned native_calls, install_messages, outcomes;
static int dispatch_install;
static SJWord sealed_crc, sealed_length;
static unsigned prepared_index;
static const char *dispatch_owed;
static const char wrong_native_hash[] =
    "1000000000000000000000000000000000000000000000000000000000000000";

static const char *const install_hashes[] = {
    native_hash,
    "2000000000000000000000000000000000000000000000000000000000000000",
    "3000000000000000000000000000000000000000000000000000000000000000"
};
static const char install_inf_path[] = "OTHER\\RDCPLATDEV.INF";
static int expect_no_pnf, omit_expectation, omit_pnf, mark_pnf_absent;
static unsigned install_observations;
static const char install_inf_tree[] = "C:\\WINDOWS\\INF\\";
static const char *effective_inf, *inf_read_path, *pnf_read_path;
static char canonical_inf[64];
static const char *install_notices[3];

static int install_load(void *ctx, const SPlan *p, const SCheckpoint *cp,
                        const char *command, S2InstallIntent *intent)
{
    unsigned i;

    (void)ctx;
    (void)p;
    if (cp->generation != 1u ||
        strcmp(command, dispatch_install ? dispatch_owed : "SETUP.EXE /RESUME") ||
        (dispatch_install && (cp->cursor != prepared_index ||
         cp->recipe_crc != sealed_crc || cp->recipe_length != sealed_length)))
        return SIO_FOREIGN;
    intent->route = install_route;
    intent->devnode = s2_text("PCI\\VEN_8086");
    intent->section = s2_text("PLATDEV.Dev");
    intent->inf_path = s2_text(install_inf_path);
    for (i = 0; i < 3u; ++i)
        if (i != 2u || !expect_no_pnf)
            intent->hashes[i] = s2_text(install_hashes[i]);
    if (mark_pnf_absent || (expect_no_pnf && !omit_expectation))
        intent->pnf_expected_absent = 1;
    return SIO_OK;
}

static int install_observe(void *ctx, const S2InstallIntent *i, S2InstallResult *out)
{
    char companion[64];
    const char *name;
    unsigned n, j;

    (void)ctx;
    (void)i;
    ++install_observations;
    out->state = installed.state;
    out->safe = installed.safe;
    out->durable = installed.durable;
    out->queue_clear = installed.queue_clear;
    out->reversible = installed.reversible;
    out->enum_class = installed.enum_class;
    out->devloader = installed.devloader;
    out->typed_options = installed.typed_options;
    out->inf_path = installed.inf_path;
    out->hashes[0] = installed.hashes[0];
    out->hashes[1] = installed.hashes[1];
    if (!omit_pnf) {
        out->hashes[2] = installed.hashes[2];
        out->pnf_absent = !installed.hashes[2].length;
    }
    if (!effective_inf)
        return SIO_OK;

    /* Model paths already resolved by the filesystem, then check the tree
     * and read the two corresponding files before returning evidence. */
    if (strncmp(effective_inf, install_inf_tree, sizeof(install_inf_tree) - 1u))
        return SIO_FOREIGN;
    name = effective_inf + sizeof(install_inf_tree) - 1u;
    n = strlen(name);
    if (n >= sizeof(canonical_inf) || n < 5u)
        return SIO_FOREIGN;
    if (strcmp(effective_inf, inf_read_path))
        return SIO_UNREADABLE;
    if (strlen(effective_inf) >= sizeof(companion))
        return SIO_FOREIGN;
    strcpy(companion, effective_inf);
    strcpy(companion + strlen(companion) - 3u, "pnf");
    if (strcmp(companion, pnf_read_path))
        return SIO_UNREADABLE;
    for (j = 0; j < n; ++j)
        canonical_inf[j] = name[j] >= 'a' && name[j] <= 'z' ? name[j] - 'a' + 'A' : name[j];
    canonical_inf[n] = 0;
    if (strncmp(canonical_inf, "OTHER\\", 6u) ||
        strcmp(canonical_inf + n - 4u, ".INF"))
        return SIO_FOREIGN;
    out->inf_path = s2_text(canonical_inf);
    return SIO_OK;
}

static int install_call(void *ctx, const S2InstallIntent *intent, const S2Path *inf,
                        const S2Reader *vxd, const S2Reader *text, int *outcome)
{
    (void)ctx;
    (void)intent;
    check(manifest_open && image_open && staged_open && vxd->length == 484u &&
          text->length && s2_equal(inf->name, s2_text("PLATDEV.INF")),
          "native reads exact private generation while all source pins coexist");
    ++native_calls;
    *outcome = SIO_OK;
    return SIO_OK;
}

static void install_notice(void *ctx, const char *text)
{
    (void)ctx;
    check(strstr(text, "(DRAFT)") != 0, "native result strings are draft");
    if (install_messages < sizeof(install_notices) / sizeof(install_notices[0]))
        install_notices[install_messages] = text;
    ++install_messages;
}

static int install_record(void *ctx, const SCheckpoint *cp, int outcome)
{
    (void)ctx;
    if (cp->generation != 1u || outcome != SIO_OK)
        return SIO_FOREIGN;
    ++outcomes;
    return SIO_OK;
}

#if !defined(__DOS__)
static int install_seal(void *opaque, const SPlan *plan, const SRecipe *recipe,
                        const void *bytes)
{
    (void)opaque;
    if (!plan->pair_image.length || sj_crc32(0, bytes, (unsigned)recipe->length) != recipe->crc)
        return SIO_FOREIGN;
    sealed_crc = recipe->crc;
    sealed_length = recipe->length;
    return SIO_OK;
}

static int install_prepare(void *opaque, const SPlan *plan, const SRecipe *recipe,
                           const SEffect *effect)
{
    (void)opaque;
    if (sealed_crc != recipe->crc || sealed_length != recipe->length)
        return SIO_FOREIGN;
    prepared_index = (unsigned)(effect - plan->effects);
    return SIO_OK;
}

void ts2_native_setup(S2IO *adapter, S2Media *candidate, SManifest *row, const char *owed)
{
    static const S2InstallIO native = {
        0, install_seal, install_prepare, install_load, install_observe,
        install_call, install_record, install_notice
    };

    dispatch_install = owed != 0;
    native_pair = dispatch_install;
    adapter->install = 0;
    if (!owed)
        return;
    ts2_package(adapter, candidate, row);
    row->flat_provider.image_hash = s2_text(native_hash);
    adapter->install = &native;
    dispatch_owed = owed;
    sealed_crc = sealed_length = 0;
    prepared_index = S2_LIMIT;
    native_calls = outcomes = 0;
    install_route = S2_INSTALL_SETUPX;
    memset(&installed, 0, sizeof(installed));
    installed.state = S2_NATIVE_UNBOUND;
    installed.safe = installed.durable = installed.queue_clear = 1;
}

unsigned ts2_native_calls(void)
{
    return native_calls;
}

unsigned ts2_native_outcomes(void)
{
    return outcomes;
}

void ts2_native_result(unsigned mismatch)
{
    unsigned i;

    installed.state = S2_NATIVE_INSTALLED;
    installed.inf_path = s2_text(install_inf_path);
    installed.enum_class = mismatch != 4u;
    installed.devloader = mismatch != 5u;
    installed.typed_options = mismatch != 6u;
    for (i = 0; i < 3u; ++i)
        installed.hashes[i] = s2_text(mismatch == i + 1u ? wrong_native_hash : install_hashes[i]);
}

#endif

static SSpan install_reference;
static int install_reference_live;

/* Current authority for the bind: the manifest row, surviving input, the
 * paired provider and, while it is live, the immutable reference. */
static int install_snapshot(void *ctx, const S2Target *target, S2Inventory *inv)
{
    (void)ctx;
    (void)target;
    inv->manifest = &manifest;
    inv->observed.flat_provider = manifest.flat_provider;
    inv->facts.keyboard_survives = inv->facts.pointer_survives = 1;
    if (install_reference_live) {
        inv->observed.references = &install_reference;
        inv->observed.reference_count = 1;
    }
    return SIO_OK;
}

static void install_path_cases(void)
{
    static const char selected[] = "C:\\WINDOWS\\INF\\other\\rdcplatdev.inf";
    static const char companion[] = "C:\\WINDOWS\\INF\\other\\rdcplatdev.pnf";
    S2InstallIntent intent;
    S2InstallResult result;

    memset(&intent, 0, sizeof(intent));
    memset(&result, 0, sizeof(result));
    install_load(0, &install_context.bound_plan, &install_checkpoint, "SETUP.EXE /RESUME",
                 &intent);
    effective_inf = inf_read_path = selected;
    pnf_read_path = companion;
    check(install_observe(0, &intent, &result) == SIO_OK &&
          s2_equal(result.inf_path, intent.inf_path),
          "adapter canonicalizes the effective OTHER name");
    inf_read_path = "C:\\WINDOWS\\INF\\other\\alternate.inf";
    check(install_observe(0, &intent, &result) == SIO_UNREADABLE,
          "adapter reads INF from the effective path");
    inf_read_path = selected;
    pnf_read_path = "C:\\WINDOWS\\INF\\other\\alternate.pnf";
    check(install_observe(0, &intent, &result) == SIO_UNREADABLE,
          "adapter reads PNF beside the effective INF");
    effective_inf = inf_read_path = "D:\\WINDOWS\\INF\\other\\rdcplatdev.inf";
    pnf_read_path = "D:\\WINDOWS\\INF\\other\\rdcplatdev.pnf";
    check(install_observe(0, &intent, &result) == SIO_FOREIGN,
          "adapter refuses a matching pair outside the selected INF tree");
    effective_inf = 0;
    S2_COMPLETE("install_path_cases");
}

static void install_cases(void)
{
    static const S2InstallIO adapter = {
        0, 0, 0, install_load, install_observe, install_call, install_record, install_notice
    };
    static const char owed[] = "SETUP.EXE /RESUME";
    static const char *const gate_failures[] = {
        "Enum and class mismatch stays pending", "DevLoader mismatch stays pending",
        "typed Options mismatch stays pending", "deferred queue stays pending"
    };
    int *gates[] = {
        &installed.enum_class, &installed.devloader,
        &installed.typed_options, &installed.queue_clear
    };
    const SSpan absent = { 0, 0 };
    S2IO io;
    unsigned i;

    memset(&io, 0, sizeof(io));
    io.install = &adapter;
    io.pair_open = pair_open;
    io.pair_close = pair_close;
    io.pair_stage = pair_stage;
    io.pair_manifest = pair_manifest;
    io.snapshot = install_snapshot;
    manifest.identity = s2_text("manifest");
    manifest.flat_provider.manifest = manifest.identity;
    manifest.flat_provider.owner = s2_text("OWN");
    manifest.rules = &install_effect;
    manifest.rule_count = 1;
    install_context.inventory.manifest = &manifest;
    install_context.io = &io;
    install_context.locked = 1;
    install_context.entry = S_ENTRY_9X_WIN;
    install_context.invocation = owed;
    install_effect.forward.object.kind = SP_9X_BIND;
    install_context.bound_plan.effects = &install_effect;
    install_context.bound_plan.effect_count = 1;
    install_context.bound_plan.pair_image = s2_text(native_hash);
    install_context.bound_plan.pair_inf = s2_text("inf hash");
    install_context.bound_plan.manifest = s2_text("manifest");
    install_context.bound_plan.source = manifest.source;
    install_checkpoint.generation = 1u;
    install_checkpoint.phase = SJ_APPLY;
    install_checkpoint.flags = SJ_ACTIVE | SJ_HANDOFF;
    install_route = S2_INSTALL_MANUAL;
    installed.state = S2_NATIVE_UNBOUND;
    installed.durable = installed.safe = installed.queue_clear = 1;
    check(s2_install(&install_context, &install_checkpoint, owed, 0) == S2_INSTALL_HOLD &&
          s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
          !native_calls, "manual route stays owed without a Setup call");
    native_pair = 1;
    manifest.flat_provider.image_hash = s2_text(native_hash);
    manifest.flat_provider.version_ms = 2u;
    manifest.flat_provider.version_ls = 0x10000UL;
    manifest.flat_provider.capabilities = 0x80000032UL;
    put32(440, 2);
    put32(444, 0x10000UL);
    strcpy(inf_bytes, admitted_inf);
    check(s2_install(&install_context, &install_checkpoint, owed, 0) == S2_INSTALL_HOLD &&
          s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
          !native_calls, "manual route cannot call a qualified primary adapter");
    native_calls = 0;
    install_route = S2_INSTALL_SETUPX;
    manifest_missing = 1;
    check(s2_install(&install_context, &install_checkpoint, owed, 0) == S2_INSTALL_HOLD &&
          !native_calls, "missing private manifest stops Setup-owned installation");
    manifest_missing = 0;
    install_reference = s2_text("BIND-REFERENCE");
    install_effect.dependencies = &install_reference;
    install_effect.dependency_count = 1;
    check(s2_install(&install_context, &install_checkpoint, owed, 0) == S2_INSTALL_HOLD &&
          s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
          !native_calls, "bind reference missing from live inventory blocks the Setup call");
    install_reference_live = 1;
    check(s2_install(&install_context, &install_checkpoint, owed, 0) == S2_INSTALL_HOLD &&
          native_calls == 1u && !manifest_open && !image_open,
          "durable same-process handoff invokes the primary route");
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
          native_calls == 2u, "primary reopen retries only at unbound baseline");
    native_pair = 0;
    manifest.flat_provider.image_hash = s2_text("image hash");
    native_calls = 0;
    installed.state = S2_NATIVE_INSTALLED;
    installed.enum_class = installed.devloader = installed.typed_options = installed.reversible = 1;
    installed.inf_path = s2_text(install_inf_path);
    for (i = 0; i < 3u; ++i)
        installed.hashes[i] = s2_text(install_hashes[i]);
    install_observations = 0;
    mark_pnf_absent = 1;
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
          !install_observations, "PNF hash and absence mark conflict at intent load");
    mark_pnf_absent = 0;
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_PROVED,
          "exact durable installed image, INF, PNF and binding");
    expect_no_pnf = omit_expectation = 1;
    installed.hashes[2] = absent;
    install_observations = 0;
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
          !install_observations, "undecoded PNF expectation cannot authorize a result");
    omit_expectation = 0;
    install_messages = 0;
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_PROVED &&
          !install_messages && !native_calls, "expected absent PNF proves durable absence");
    expect_no_pnf = 0;
    installed.hashes[2] = s2_text(install_hashes[2]);
    S2_COMPLETE("install_pnf_intent_cases");
    for (i = 0; i < 3u; ++i) {
        installed.hashes[i] = s2_text(wrong_native_hash);
        install_messages = 0;
        check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
              install_messages == 3u && !native_calls, "hash mismatch stays at k=0");
        installed.hashes[i] = s2_text(install_hashes[i]);
    }

    expect_no_pnf = 1;
    installed.hashes[2] = absent;
    omit_pnf = 1;
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
          !native_calls, "unobserved PNF cannot prove absence");
    omit_pnf = 0;
    installed.hashes[2] = s2_text(install_hashes[2]);
    install_messages = 0;
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
          install_messages == 3u && !native_calls, "unexpected PNF is a mismatch");
    expect_no_pnf = 0;
    installed.hashes[2] = absent;
    install_messages = 0;
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
          install_messages == 3u && !native_calls, "missing expected PNF is a mismatch");
    installed.hashes[2] = s2_text(install_hashes[2]);
    installed.inf_path = s2_text("OTHER\\OTHERDRV.INF");
    install_messages = 0;
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
          install_messages == 3u && !native_calls, "installed INF name must match devnode InfPath");
    installed.inf_path = s2_text(install_inf_path);
    S2_COMPLETE("install_output_cases");
    install_path_cases();

    for (i = 0; i < sizeof(gates) / sizeof(gates[0]); ++i) {
        *gates[i] = 0;
        install_messages = 0;
        check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
              install_messages == 3u && !native_calls, gate_failures[i]);
        *gates[i] = 1;
    }
    installed.reversible = 0;
    installed.hashes[0] = s2_text(wrong_native_hash);
    install_messages = 0;
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
          install_messages == 2u && install_notices[0] == s2_installed_wrong &&
          install_notices[1] == s2_install_repair && !native_calls,
          "irreversible mismatch shows exactly mismatch and Repair");
    installed.hashes[0] = s2_text(install_hashes[0]);
    installed.state = S2_NATIVE_PARTIAL;
    installed.safe = 0;
    install_messages = 0;
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
          install_messages == 2u && install_notices[0] == s2_installed_wrong &&
          install_notices[1] == s2_install_repair && !native_calls,
          "irreversible partial install shows exactly mismatch and Repair");
    installed.state = S2_NATIVE_INSTALLED;
    installed.safe = installed.reversible = 1;
    S2_COMPLETE("install_mismatch_cases");
    installed.durable = 0;
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD,
          "volatile installed files do not advance");
    installed.state = S2_NATIVE_PARTIAL;
    installed.safe = 0;
    install_messages = 0;
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD &&
          !install_messages && !native_calls, "unsafe partial effects cannot be reversed");
    installed.safe = 1;
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_REVERSE,
          "known reversible partial effects");
    install_context.invocation = "SETUP.EXE /VERIFY";
    check(s2_install(&install_context, &install_checkpoint, owed, 1) == S2_INSTALL_HOLD,
          "wrong invocation cannot use native result");
    S2_COMPLETE("install_cases");
}

static void dos_pair_versions(void)
{
    unsigned i;
    int live_input, accepted;
    for (i = 0; i < sizeof(dos_pairs) / sizeof(dos_pairs[0]); ++i) {
        live_input = 0;
        accepted = s2_dos_pair_accepted(dos_pairs[i].version, dos_pairs[i].caps, &live_input);
        if (accepted != dos_pairs[i].accepted || (accepted && live_input != 1))
            printf("DOS pair case %u: %04Xh / %08lXh\n",
                   i, dos_pairs[i].version, (unsigned long)dos_pairs[i].caps);
        check(accepted == dos_pairs[i].accepted && (!accepted || live_input == 1),
              "DOS pair version and live-input acceptance");
    }
}

int ts2pair(void)
{
    S2Reader r;
    S2Version v;
    SFacts facts;

    memset(&r, 0, sizeof(r));
    r.status = SIO_MISSING;
    check(s2_le_version(&r, &v) == S2_VERSION_ABSENT, "missing image");
    r.status = SIO_OK;
    r.read = read_image;
    r.length = 484;
    memcpy(image, "MZ", 2);
    put32(60, 128);
    memcpy(image + 128, "LE", 2);
    put32(128 + 0xb8, 400);
    put32(128 + 0xbc, 84);
    memcpy(image + 400, "\377\020\0\377\1\0\0\0", 8);
    put32(408, 72);
    image[412] = 72;
    image[414] = 52;
    memcpy(image + 416, "VS_VERSION_INFO", 16);
    put32(432, 0xfeef04bdUL);
    put32(436, 0x10000UL);
    put32(440, 2);
    put32(444, 0x80000000UL);
    check(s2_le_version(&r, &v) == S2_VERSION_READABLE &&
          v.ms == 2 && v.ls == 0x80000000UL && !s2_input_capable(&v),
          "unsigned fixed version above floor");
    put32(444, 0);
    check(s2_le_version(&r, &v) == S2_VERSION_READABLE &&
          v.ms == 2 && !v.ls && !s2_input_capable(&v), "first reduced version");
    put32(440, 1);
    check(s2_le_version(&r, &v) == S2_VERSION_READABLE &&
          s2_input_capable(&v), "old image below floor");
    r.length = 0x80000000UL;
    image_reads = 0;
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE &&
          v.failure == S2_VERSION_RESOURCE && !image_reads, "file exceeds seek range");
    r.length = 484;
    image_error = 1;
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE &&
          v.failure == S2_VERSION_ACCESS, "DOS read access error");
    image_error = 0;
    image[0] = 'X';
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE &&
          v.failure == S2_VERSION_RESOURCE, "invalid MZ");
    image[0] = 'M';
    put32(60, 0xffffffffUL);
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "header outside seek range");
    put32(60, 128);
    image[130] = 1;
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "unsupported LE byte order");
    image[130] = 0;
    memcpy(image + 128, "NE", 2);
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE &&
          v.failure == S2_VERSION_RESOURCE, "NE image");
    memcpy(image + 128, "PE", 2);
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE &&
          v.failure == S2_VERSION_RESOURCE, "PE image");
    memcpy(image + 128, "LE", 2);
    memmove(image + 4, image + 128, 0xc4);
    put32(60, 4);
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE &&
          v.failure == S2_VERSION_RESOURCE, "LE header inside DOS header");
    memset(image + 4, 0, 124);
    memcpy(image + 128, "LE", 2);
    put32(60, 128);
    memmove(image + 320, image + 400, 84);
    memcpy(image + 400, "\377\020\0\377", 4);
    put32(128 + 0xb8, 320);
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE &&
          v.failure == S2_VERSION_RESOURCE, "resource table overlaps LE header");
    put32(128 + 0xb8, 400);
    put32(128 + 0xbc, 83);
    image_reads = 0;
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE &&
          v.failure == S2_VERSION_RESOURCE && image_reads == 3, "record exceeds table only");
    put32(128 + 0xbc, 84);
    image[412] = 73;
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "root block exceeds resource");
    image[412] = 72;
    image[400] = 'T';
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "named resource type");
    image[400] = 255;
    image[403] = 'N';
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "named resource name");
    image[403] = 255;
    image[404] = 2;
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "other resource ID");
    image[404] = 1;
    image[416] = 'X';
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "invalid ANSI root key");
    image[416] = 'V';
    put32(432, 0xfeef04bcUL);
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "invalid fixed signature");
    put32(432, 0xfeef04bdUL);
    put32(436, 2);
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "invalid fixed format");
    put32(436, 0x10000UL);
    image[414] = 53;
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "invalid fixed value size");
    image[414] = 52;
    put32(408, 0xffffffffUL);
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "entry overflows resource");
    put32(408, 72);
    r.length++;
    put32(128 + 0xbc, 85);
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "trailing partial entry");
    put32(128 + 0xbc, 84);
    r.length--;
    r.length--;
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "truncated extent");
    r.length = 568;
    put32(128 + 0xbc, 168);
    memcpy(image + 484, image + 400, 84);
    check(s2_le_version(&r, &v) == S2_VERSION_UNREADABLE, "duplicate version");

    inv.target.family = S2_9X;
    inv.input9x = 0;
    memset(&facts, 0, sizeof(facts));
    check(s2_input(&inv, &plan, &facts) == SP_PREREQUISITE && facts.outage,
          "unqualified input fails closed");
    package_cases(&r);
    publication_cuts();
    bridge_cases();
    reservation_cases();
    child_binding_cases();
    scratch_retirement_cases();
    image_publish_cases();
    stage_cuts();
    install_cases();
#if !defined(__DOS__)
    child_cases();
#endif
    input_cases();
    check(!strcmp(s2_live_unavailable, "Setup could not read which input drivers are running."),
          "approved unavailable evidence text");
    printf("9x preflight: %d checks, %d failed\n", checks, failures);
    dos_pair_versions();
    S2_COMPLETE("ts2pair");
    return failures;
}
