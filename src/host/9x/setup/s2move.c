#include "s2.h"

static int power_two(SU32 value)
{
    return value && !(value & (value - 1u));
}

static int proof(const S2MoveRoute *route, SSpan profile, S2Scope scope, int *high)
{
    unsigned i, j, mask;
    const S2Bar *bar;

    *high = 0;
    if (!route->resources_complete || !route->count || !route->bars ||
        route->count > S2_LIMIT || !profile.length || !profile.bytes)
        return 0;
    mask = 1u << (unsigned)scope;
    for (i = 0; i < route->count; ++i) {
        bar = route->bars + i;
        if (!s2_equal(bar->profile, profile) || !bar->device.length ||
            !bar->device.bytes || bar->bar >= 6u ||
            (bar->original != S2_ORIGINAL_RESOURCES &&
             bar->original != S2_ORIGINAL_MOVE_LOG) || !(bar->scopes & mask))
            return 0;
        for (j = 0; j < i; ++j)
            if (route->bars[j].bar == bar->bar &&
                s2_equal(route->bars[j].device, bar->device))
                return 0;
        if (!((bar->unchanged_move & mask) && scope == route->effective &&
              bar->original == S2_ORIGINAL_MOVE_LOG) &&
            (!(bar->free_window & mask) || !power_two(bar->size) ||
             !power_two(bar->alignment) || bar->alignment < bar->size ||
             (bar->original_low & (bar->alignment - 1u))))
            return 0;
        if (bar->original_high)
            *high = 1;
    }
    return 1;
}

static int route_choice(const S2MoveRoute *route, SSpan profile, S2MoveMode mode,
                        SChoice choice, S2Scope *out)
{
    S2Scope scope = S2_MOVE_OFF;
    int high, proved;

    if (!route->known || route->effective < S2_MOVE_OFF ||
        route->effective > S2_MOVE_ALL || route->recorded < S2_MOVE_OFF ||
        route->recorded > S2_MOVE_ALL || route->requested < S2_MOVE_OFF ||
        route->requested > S2_MOVE_ALL || route->dependency < S2_INDEPENDENT ||
        route->dependency > S2_UNCERTAIN)
        return SP_PREREQUISITE;
    if (choice == S_SELECTED)
        scope = route->requested ? route->requested :
                (route->effective ? route->effective : S2_MOVE_NORMAL);
    else if (choice == S_OMITTED) {
        if (mode == S2_REPAIR)
            scope = route->recorded;
        else if (mode == S2_ADOPT || route->dependency != S2_INDEPENDENT)
            scope = route->effective;
        else if (route->owned && proof(route, profile, S2_MOVE_NORMAL, &high) && high)
            scope = S2_MOVE_NORMAL;
    }
    if (route->requested && scope != route->requested)
        return SP_PREREQUISITE;
    if ((scope != route->effective && route->dependency != S2_INDEPENDENT) ||
        (scope == S2_MOVE_OFF && route->dependency == S2_REQUIRED))
        return SP_PREREQUISITE;
    if ((scope || route->effective) && !route->owned)
        return SP_OWNER;
    proved = !scope || proof(route, profile, scope, &high);
    if (!proved)
        return SP_PREREQUISITE;
    *out = scope;
    return SP_OK;
}

int s2_mover(const S2Inventory *inv, const SCommand *c, S2Move *move)
{
    const S2Resources *r;
    S2Move result;
    SChoice choice;
    int rc, dos, windows;

    if (!inv || !c || !move || inv->target.family < S2_DOS ||
        inv->target.family > S2_MIXED || c->pcireloc < S_OMITTED ||
        c->pcireloc > S_DESELECTED)
        return SP_SCHEMA;
    r = inv->resources;
    if (!r || !r->read_only || r->mode < S2_FRESH || r->mode > S2_REPAIR)
        return SP_PREREQUISITE;
    result.dos = result.win4g = S2_MOVE_OFF;
    result.i2c_default = r->i2c_controller && r->i2c_device;
    result.smbus_default = r->smbus_host && r->smbus_admitted;
    if ((c->i2c == S_SELECTED && !result.i2c_default) ||
        (c->smbus == S_SELECTED && !result.smbus_default))
        return SP_PREREQUISITE;

    dos = inv->target.family != S2_9X;
    windows = inv->target.family >= S2_9X;
    if (windows && (dos || c->dos == S_SELECTED) &&
        (r->me || !inv->facts.eligible_dos_profile || !dos))
        return SP_PREREQUISITE;
    choice = c->operation == S_UNINSTALL ? S_DESELECTED : c->pcireloc;
    if (dos) {
        rc = route_choice(&r->dos, inv->target.profile, r->mode,
                          c->dos == S_DESELECTED ? S_DESELECTED : choice, &result.dos);
        if (rc != SP_OK)
            return rc;
    }
    if (windows) {
        rc = route_choice(&r->win4g, inv->target.profile, r->mode, choice, &result.win4g);
        if (rc != SP_OK)
            return rc;
    }
    *move = result;
    return SP_OK;
}
