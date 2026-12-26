#include <string.h>
#include "s2.h"
#include "pairing.h"

const char s2_enhanced_restriction[] =
    "Setup does not change Windows 3.x enhanced-mode files yet. Keep the package that works there now.";

S2EnhancedStatus s2_enhanced(const S2Enhanced *e)
{
    SInventory inv;

    if (!e || e->status == SIO_MISSING)
        return S2_ENH_ABSENT;
    if (e->status != SIO_OK)
        return S2_ENH_UNREADABLE;
    if (!e->le_version || !e->v86_service || !e->bus_abi || !e->manifest ||
        !e->provider.image_hash.length ||
        !s2_equal(e->le_image, e->provider.image_hash) ||
        !s2_equal(e->v86_image, e->provider.image_hash) ||
        !s2_equal(e->bus_image, e->provider.image_hash) ||
        e->manifest->i2c_binding == SP_I2C_NONE || e->provider.kind != SP_PROVIDER_386 ||
        e->provider.version_present != SP_PRESENT ||
        e->provider.capabilities_present != SP_PRESENT)
        return S2_ENH_INCOMPATIBLE;
    memset(&inv, 0, sizeof(inv));
    inv.flat_provider = e->provider;
    return sp_pairing_check(e->manifest, &inv) == SP_OK ?
           S2_ENH_PAIRED : S2_ENH_INCOMPATIBLE;
}

static int unchanged(SSpan before, SSpan after, int required)
{
    return (!required || before.length) && s2_equal(before, after);
}

static int early(const S2Inventory *inv, const S2DosInventory *dos)
{
    const S2EarlyRoute *r;
    const S2EarlyOriginal *o;
    unsigned i, names = 0, bit;

    if (!dos->early_routes || !dos->early_route_count || dos->early_route_count > S2_LIMIT ||
        dos->early_original_count > 3u || (dos->early_original_count && !dos->early_originals))
        return 0;
    for (i = 0; i < dos->early_route_count; ++i) {
        r = dos->early_routes + i;
        if (r->kind < S2_MOUSE_STOCK || r->kind > S2_MOUSE_PLATMOU ||
            !r->compatible || !unchanged(r->mouse_before, r->mouse_after, 1) ||
            !unchanged(r->helper_before, r->helper_after, r->wheel_required) ||
            !unchanged(r->dos_before, r->dos_after, r->retained))
            return 0;
    }
    for (i = 0; i < dos->early_original_count; ++i) {
        o = dos->early_originals + i;
        if (o->name.length == 10u && !memcmp(o->name.bytes, "CONFIG.WNP", 10u))
            bit = 1u;
        else if (o->name.length == 10u && !memcmp(o->name.bytes, "SYSTEM.WNP", 10u))
            bit = 2u;
        else if (o->name.length == 7u && !memcmp(o->name.bytes, "WIN.WNP", 7u))
            bit = 4u;
        else
            return 0;
        if ((names & bit) || !inv->target.tree.length || !o->owner.length ||
            !s2_equal(o->target, inv->target.tree) ||
            !s2_equal(o->owner, o->expected_owner) ||
            o->current.presence != SP_PRESENT || !s2_state_equal(&o->current, &o->original))
            return 0;
        names |= bit;
    }
    return 1;
}

int s2_dos_plan(const S2Inventory *inv, const SCommand *cmd, SPlan *p)
{
    const S2DosInventory *dos;

    if (!inv || !cmd || !p || cmd->operation != p->operation ||
        (inv->target.family != S2_DOS && inv->target.family != S2_EARLY))
        return SP_SCHEMA;
    dos = inv->dos;
    if (!dos || !dos->files || !dos->proof || !dos->fat || !dos->qualified_menu ||
        (!dos->files->freedos && dos->dos_major < 6u) || dos->custom_mode ||
        !dos->immutable_stage ||
        sp_pairing_check(inv->manifest, &inv->observed) != SP_OK)
        return SP_PREREQUISITE;
    if (dos->files->drive != inv->target.drive ||
        !s2_equal(inv->target.volume, dos->files->volume) ||
        (dos->files->guard && dos->files->startup.length >= 2u &&
         dos->files->startup.bytes[1] == ':' && dos->files->startup.bytes[0] != inv->target.drive))
        return SP_PREREQUISITE;
    if (inv->device && !dos->files->follow_on && cmd->operation != S_UNINSTALL &&
        (inv->device->trial >= SP_BOOT_LINES ||
         inv->device->trial >= inv->device->after.count ||
         !s2_stage_pair(inv->device->after.line[inv->device->trial].path, dos->staged_core)))
        return SP_PREREQUISITE;
    if (inv->target.family == S2_EARLY &&
        (dos->windows_major != 3u || cmd->mode == S_MODE_ENH || dos->enhanced_write ||
         !dos->early_route_preserved || !dos->originals_owned || dos->shared_changed ||
         !early(inv, dos)))
        return SP_PREREQUISITE;
    return s2_publish(dos->files, dos->proof, p);
}
