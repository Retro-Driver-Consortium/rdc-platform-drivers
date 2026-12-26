#include <string.h>
#include "s2.h"

const char s2_installed_wrong[] = "Windows installed different files (DRAFT)";
const char s2_install_repair[] = "Repair (DRAFT)";
const char s2_install_rollback[] = "Rollback (DRAFT)";

typedef struct {
    const S2InstallIO *io;
    const S2InstallIntent *intent;
    int called, outcome;
} NativeCall;

static int invoke(void *opaque, const S2Path *inf, const S2Reader *image,
                  const S2Reader *text)
{
    NativeCall *call = opaque;

    call->called = 1;
    return call->io->call(call->io->ctx, call->intent, inf, image, text, &call->outcome);
}

static int hash_valid(SSpan hash)
{
    unsigned i;

    if (!hash.bytes || hash.length != 64u)
        return 0;
    for (i = 0; i < hash.length; ++i)
        if (!((hash.bytes[i] >= '0' && hash.bytes[i] <= '9') ||
              (hash.bytes[i] >= 'A' && hash.bytes[i] <= 'F')))
            return 0;
    return 1;
}

static void report_mismatch(const S2InstallIO *io, int reversible)
{
    if (io->message) {
        io->message(io->ctx, s2_installed_wrong);
        io->message(io->ctx, s2_install_repair);
        if (reversible)
            io->message(io->ctx, s2_install_rollback);
    }
}

S2InstallDecision s2_install(S2Context *c, const SCheckpoint *cp,
                             const char *owed, int resume)
{
    const S2InstallIO *io = c->io->install;
    S2InstallIntent intent;
    S2InstallResult result;
    NativeCall call;
    unsigned i;
    int status;

    if (!io || !io->load || !io->observe || !c->locked || c->entry != S_ENTRY_9X_WIN ||
        cp->phase != SJ_APPLY || (cp->flags & ~SJ_RETAINED) != (SJ_ACTIVE | SJ_HANDOFF) ||
        !owed || (resume && (!c->invocation || strcmp(c->invocation, owed))) ||
        cp->cursor >= c->bound_plan.effect_count ||
        c->bound_plan.effects[cp->cursor].forward.object.kind != SP_9X_BIND ||
        !s2_effect_current(c, c->bound_plan.effects + cp->cursor, SJ_FORWARD))
        return S2_INSTALL_HOLD;
    memset(&intent, 0, sizeof(intent));
    memset(&result, 0, sizeof(result));
    if (io->load(io->ctx, &c->bound_plan, cp, owed, &intent) != SIO_OK ||
        (intent.route != S2_INSTALL_SETUPX && intent.route != S2_INSTALL_MANUAL) ||
        !intent.devnode.length || !intent.section.length ||
        !intent.inf_path.bytes || !intent.inf_path.length ||
        (!!intent.hashes[2].length == !!intent.pnf_expected_absent))
        return S2_INSTALL_HOLD;
    for (i = 0; i < 3u; ++i)
        if ((i != 2u || intent.hashes[i].length) && !hash_valid(intent.hashes[i]))
            return S2_INSTALL_HOLD;
    if (!s2_equal(intent.hashes[0], c->bound_plan.pair_image) ||
        io->observe(io->ctx, &intent, &result) != SIO_OK)
        return S2_INSTALL_HOLD;
    if (result.state == S2_NATIVE_PARTIAL && !result.reversible) {
        report_mismatch(io, 0);
        return S2_INSTALL_HOLD;
    }
    if (!result.safe)
        return S2_INSTALL_HOLD;

    if (result.state == S2_NATIVE_INSTALLED && resume && result.durable) {
        for (i = 0; i < 3u; ++i) {
            if (i == 2u && !result.hashes[i].length && !result.pnf_absent)
                return S2_INSTALL_HOLD;
            if ((i != 2u || result.hashes[i].length) && !hash_valid(result.hashes[i]))
                return S2_INSTALL_HOLD;
            if (!s2_equal(intent.hashes[i], result.hashes[i]))
                break;
        }
        if (i == 3u && s2_equal(intent.inf_path, result.inf_path) &&
            result.enum_class && result.devloader &&
            result.typed_options && result.queue_clear)
            return S2_INSTALL_PROVED;
        report_mismatch(io, result.reversible);
        return S2_INSTALL_HOLD;
    }
    if (result.state == S2_NATIVE_PARTIAL) {
        if (resume)
            return S2_INSTALL_REVERSE;
        return S2_INSTALL_HOLD;
    }
    if (resume == 2 || intent.route != S2_INSTALL_SETUPX || result.state != S2_NATIVE_UNBOUND ||
        !result.queue_clear || !result.durable || !io->call || !io->record)
        return S2_INSTALL_HOLD;

    memset(&call, 0, sizeof(call));
    call.io = io;
    call.intent = &intent;
    status = s2_use_staged_pair(c->io, c->inventory.manifest, &c->bound_plan,
                                cp->generation, &c->pair, invoke, &call);
    if (call.called)
        io->record(io->ctx, cp, status == SP_OK ? call.outcome : SIO_UNREADABLE);
    return S2_INSTALL_HOLD;
}
