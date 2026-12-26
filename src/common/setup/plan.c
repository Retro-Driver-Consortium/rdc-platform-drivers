
#include <string.h>
#include "pairing.h"

#define SP_MAX_EFFECTS 256u

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

static int valid(SSpan s)
{
    return !s.length || s.bytes != NULL;
}

static int text_span(SSpan s)
{
    return s.length && valid(s) && !memchr(s.bytes, '\0', s.length);
}

static int equal(SSpan a, SSpan b)
{
    return valid(a) && valid(b) && a.length == b.length &&
           (!a.length || memcmp(a.bytes, b.bytes, a.length) == 0);
}

static int match(SSpan a, SSpan b)
{
    unsigned i;

    if (!valid(a) || !valid(b) || a.length != b.length)
        return 0;
    for (i = 0; i < a.length; ++i)
        if (upper(a.bytes[i]) != upper(b.bytes[i]))
            return 0;
    return 1;
}

static SSpan literal(const char *s)
{
    SSpan span;

    span.bytes = s;
    span.length = (unsigned)strlen(s);
    return span;
}

static int named(SSpan s, const char *name)
{
    return match(s, literal(name));
}

static int consume(SSpan *s, SSpan part)
{
    SSpan head;

    if (s->length < part.length)
        return 0;
    head.bytes = s->bytes;
    head.length = part.length;
    if (!match(head, part))
        return 0;
    s->bytes += part.length;
    s->length -= part.length;
    return 1;
}

static int wdm(const STarget *target)
{
    return target->row >= SP_2000;
}

static int admitted(const STarget *target, const SInventory *inv,
                    int unattended)
{
    if (!inv->row_admitted)
        return 0;
    switch (target->row) {
    case SP_NT3:
    case SP_NT4:
        return target->arch == SP_X86;
    case SP_XP:
        if (target->arch != SP_X86)
            return 0;
        break;
    case SP_XP64:
        if (target->arch != SP_X64)
            return 0;
        break;
    default:
        return 0;
    }
    return inv->catalog_trusted &&
           (inv->prompt == SP_IGNORE || (inv->prompt == SP_WARN && !unattended));
}

static int forbidden_segment(SSpan name)
{
    return named(name, ".") || named(name, "..") ||
           named(name, "Run") || named(name, "RunOnce") ||
           named(name, "Winlogon") || named(name, "i8042prt") ||
           named(name, "Pointer Port") || named(name, "platnt") ||
           named(name, "platps2") || named(name, "platsmb") ||
           named(name, "plathidi");
}

static int object_name(SSpan s)
{
    SSpan part;
    unsigned i;

    if (!text_span(s) || memchr(s.bytes, '*', s.length) ||
        memchr(s.bytes, '?', s.length) || memchr(s.bytes, '/', s.length))
        return 0;
    part.bytes = s.bytes;
    part.length = 0;
    for (i = 0; i < s.length; ++i) {
        if (s.bytes[i] == '\\') {
            if (!part.length || forbidden_segment(part))
                return 0;
            part.bytes = s.bytes + i + 1;
            part.length = 0;
        } else {
            ++part.length;
        }
    }
    return part.length && !forbidden_segment(part);
}

static int scope_valid(const SObject *object)
{
    switch (object->kind) {
    case SP_BINDING:
    case SP_PRIVATE_SETTING:
        return object->scope == SP_INSTANCE;
    case SP_PARAMETER:
        return object->scope == SP_CONTROL_SET || object->scope == SP_SHARED;
    case SP_SERVICE:
        return object->scope == SP_CONTROL_SET || object->scope == SP_SHARED;
    case SP_IMAGE:
    case SP_PACKAGE:
    case SP_REGISTRATION:
        return object->scope == SP_SHARED || object->scope == SP_CONTROL_SET;
    }
    return 0;
}

/* Return 1 for plati2c and 2 for legacy platrel. */
static int service(const SObject *object, const STarget *target)
{
    SSpan path = object->object;
    const char *i2c = "plati2c";
    const char *rel = "platrel";

    if (!consume(&path, target->control_set) ||
        !consume(&path, literal("\\Services\\")))
        return 0;
    if (object->kind == SP_PARAMETER) {
        i2c = "plati2c\\Parameters";
        rel = "platrel\\Parameters";
    }
    if (named(path, i2c))
        return 1;
    return !wdm(target) && named(path, rel) ? 2 : 0;
}

static int object_valid(const SObject *o, const STarget *target)
{
    SSpan path = o->object;

    if (!scope_valid(o) || !object_name(path) ||
        (o->field.length && (!object_name(o->field) ||
                             memchr(o->field.bytes, '\\', o->field.length))) ||
        named(o->field, "ConnectMultiplePorts") ||
        named(o->field, "UpperFilters") || named(o->field, "LowerFilters") ||
        (wdm(target) && named(o->field, "PciReloc")))
        return 0;

    switch (o->kind) {
    case SP_IMAGE:
        if (o->field.length || !consume(&path, target->installation) ||
            !consume(&path, literal("\\system32\\drivers\\")))
            return 0;
        return named(path, "plati2c.sys") ||
               (!wdm(target) && named(path, "platrel.sys"));
    case SP_SERVICE:
        return !o->field.length && service(o, target);
    case SP_PARAMETER:
        return o->field.length && service(o, target);
    case SP_PACKAGE:
        return wdm(target) && !o->field.length &&
               consume(&path, target->installation) &&
               consume(&path, literal("\\INF\\")) && path.length &&
               !memchr(path.bytes, '\\', path.length);
    case SP_BINDING:
        return wdm(target) && !o->field.length;
    case SP_PRIVATE_SETTING:
        return wdm(target) && o->field.length;
    case SP_REGISTRATION:
        return consume(&path, literal("Software\\Microsoft\\Windows\\CurrentVersion\\"
                                      "Uninstall\\")) &&
               path.length && !memchr(path.bytes, '\\', path.length) &&
               (!o->field.length || named(o->field, "worker") ||
                named(o->field, "removal_command") || named(o->field, "add_remove"));
    }
    return 0;
}

static int removal_command(SSpan command, SSpan worker)
{
    static const char suffix[] = " /UNINSTALL";
    unsigned i, quoted = 0;

    if (!text_span(worker) || !text_span(command) || worker.length < 4 ||
        worker.bytes[1] != ':' || worker.bytes[2] != '\\')
        return 0;
    for (i = 0; i < worker.length; ++i) {
        if (worker.bytes[i] == ' ' || worker.bytes[i] == '\t')
            quoted = 1;
        else if (worker.bytes[i] == '"' || (unsigned char)worker.bytes[i] < 32)
            return 0;
    }
    if (command.length < worker.length ||
        command.length - worker.length != 2u * quoted + sizeof(suffix) - 1u)
        return 0;
    return (!quoted || (command.bytes[0] == '"' &&
                        command.bytes[worker.length + 1] == '"')) &&
           !memcmp(command.bytes + quoted, worker.bytes, worker.length) &&
           !memcmp(command.bytes + worker.length + 2u * quoted,
                   suffix, sizeof(suffix) - 1u);
}

static int state_valid(const SObject *o, const SState *s,
                       const SInventory *inv, int proposed)
{
    const STarget *t = &inv->target;
    int svc;
    SSpan path;

    if (s->presence == SP_ABSENT)
        return 1;
    if (s->presence != SP_PRESENT)
        return 0;
    switch (o->kind) {
    case SP_IMAGE:
        return s->data.image.arch == t->arch && text_span(s->data.image.content);
    case SP_SERVICE:
        path = s->data.service.image_path;
        if (!text_span(path) || !valid(s->data.service.group) ||
            s->data.service.type != 1)
            return 0;
        svc = service(o, t);
        if (wdm(t)) {
            if (s->data.service.start != 3 || s->data.service.group.length)
                return 0;
            if ((consume(&path, t->installation) ||
                 consume(&path, literal("\\SystemRoot"))) &&
                !consume(&path, literal("\\")))
                return 0;
        }
        if (!consume(&path, literal("System32\\drivers\\")) ||
            !named(path, svc == 1 ? "plati2c.sys" : "platrel.sys"))
            return 0;
        return !proposed || wdm(t) ||
               (s->data.service.start == (svc == 1 ? 1u : 0u) &&
                named(s->data.service.group, svc == 1 ? "Base" : "Boot Bus Extender"));
    case SP_PARAMETER:
        if (proposed && named(o->field, "PciReloc"))
            return s->data.value.type == SP_DWORD &&
                   (service(o, t) == 1 ? s->data.value.dword <= 1 :
                                         s->data.value.dword == 2);
        /* fall through */
    case SP_PRIVATE_SETTING:
        return s->data.value.type == SP_DWORD ||
               ((s->data.value.type == SP_STRING || s->data.value.type == SP_BINARY) &&
                valid(s->data.value.data));
    case SP_PACKAGE:
        return text_span(s->data.package.ids) && text_span(s->data.package.section) &&
               text_span(s->data.package.sys) && text_span(s->data.package.inf) &&
               text_span(s->data.package.catalog) &&
               match(s->data.package.published_inf, o->object) &&
               text_span(s->data.package.native_artifacts) &&
               s->data.package.arch == t->arch;
    case SP_BINDING:
        return text_span(s->data.binding.ids) && text_span(s->data.binding.package) &&
               text_span(s->data.binding.resources);
    case SP_REGISTRATION:
        if (named(o->field, "worker"))
            return text_span(inv->worker) &&
                   equal(s->data.registration.worker, inv->worker) &&
                   !s->data.registration.removal_command.length &&
                   !s->data.registration.add_remove.length;
        if (named(o->field, "removal_command"))
            return !s->data.registration.worker.length &&
                   removal_command(s->data.registration.removal_command, inv->worker) &&
                   !s->data.registration.add_remove.length;
        if (named(o->field, "add_remove"))
            return !s->data.registration.worker.length &&
                   !s->data.registration.removal_command.length &&
                   text_span(s->data.registration.add_remove);
        return equal(s->data.registration.worker, inv->worker) &&
               removal_command(s->data.registration.removal_command, inv->worker) &&
               text_span(s->data.registration.add_remove);
    }
    return 0;
}

static int state_equal(SKind kind, const SState *a, const SState *b)
{
    if (a->presence != b->presence)
        return 0;
    if (a->presence == SP_ABSENT)
        return 1;
    if (a->presence != SP_PRESENT)
        return 0;
    switch (kind) {
    case SP_IMAGE:
        return a->data.image.arch == b->data.image.arch &&
               equal(a->data.image.content, b->data.image.content);
    case SP_SERVICE:
        return a->data.service.type == b->data.service.type &&
               a->data.service.start == b->data.service.start &&
               a->data.service.error_control == b->data.service.error_control &&
               equal(a->data.service.image_path, b->data.service.image_path) &&
               equal(a->data.service.group, b->data.service.group);
    case SP_PARAMETER:
    case SP_PRIVATE_SETTING:
        return a->data.value.type == b->data.value.type &&
               (a->data.value.type == SP_DWORD ?
                a->data.value.dword == b->data.value.dword :
                equal(a->data.value.data, b->data.value.data));
    case SP_PACKAGE:
        return equal(a->data.package.ids, b->data.package.ids) &&
               equal(a->data.package.section, b->data.package.section) &&
               equal(a->data.package.sys, b->data.package.sys) &&
               equal(a->data.package.inf, b->data.package.inf) &&
               equal(a->data.package.catalog, b->data.package.catalog) &&
               equal(a->data.package.published_inf, b->data.package.published_inf) &&
               equal(a->data.package.native_artifacts, b->data.package.native_artifacts) &&
               a->data.package.arch == b->data.package.arch;
    case SP_BINDING:
        return equal(a->data.binding.ids, b->data.binding.ids) &&
               equal(a->data.binding.package, b->data.binding.package) &&
               equal(a->data.binding.resources, b->data.binding.resources);
    case SP_REGISTRATION:
        return equal(a->data.registration.worker, b->data.registration.worker) &&
               equal(a->data.registration.removal_command, b->data.registration.removal_command) &&
               equal(a->data.registration.add_remove, b->data.registration.add_remove);
    }
    return 0;
}

static int same_object(const SObject *a, const SObject *b)
{
    return a->kind == b->kind && a->scope == b->scope &&
           match(a->object, b->object) && match(a->field, b->field);
}

static int same_change(const SChange *a, const SChange *b)
{
    return same_object(&a->object, &b->object) &&
           state_equal(a->object.kind, &a->before, &b->before) &&
           state_equal(a->object.kind, &a->after, &b->after);
}

static int overlap(const SObject *a, const SObject *b)
{
    return match(a->object, b->object) &&
           (!a->field.length || !b->field.length || match(a->field, b->field));
}

static int exact_inverse(const SChange *forward, const SChange *inverse,
                         const SInventory *inv)
{
    const SObject *o = &forward->object;

    return object_valid(o, &inv->target) && same_object(o, &inverse->object) &&
           state_valid(o, &forward->before, inv, 0) &&
           state_valid(o, &forward->after, inv, 1) &&
           state_equal(o->kind, &forward->after, &inverse->before) &&
           state_equal(o->kind, &forward->before, &inverse->after);
}

static int resolved(SSpan ref, const SInventory *inv)
{
    unsigned i;

    if (!text_span(ref))
        return 0;
    for (i = 0; i < inv->reference_count; ++i)
        if (equal(ref, inv->references[i]))
            return 1;
    return 0;
}

static int owner_valid(SSpan owner, const SState *s, const SInventory *inv)
{
    return s->presence == SP_ABSENT ? owner.length == 0 : resolved(owner, inv);
}

static const SObserved *observation(const SObject *object, const SInventory *inv)
{
    const SObserved *found = NULL;
    unsigned i;

    for (i = 0; i < inv->object_count; ++i) {
        if (same_object(object, &inv->objects[i].object)) {
            if (found)
                return NULL;
            found = &inv->objects[i];
        } else if (overlap(object, &inv->objects[i].object)) {
            return NULL;
        }
    }
    return found;
}

static int platform_controller(SSpan instance, const SInventory *inv)
{
    const SDeviceInstance *found = NULL;
    unsigned i;

    for (i = 0; i < inv->device_count; ++i) {
        if (match(instance, inv->devices[i].instance)) {
            if (found)
                return 0;
            found = &inv->devices[i];
        }
    }
    return found && found->device_class == SP_PLATFORM_CONTROLLER;
}

static int inventory_valid(const SInventory *inv)
{
    return inv && (!inv->object_count || inv->objects) &&
           (!inv->reference_count || inv->references) &&
           (!inv->device_count || inv->devices) &&
           text_span(inv->target.installation) && text_span(inv->target.volume) &&
           text_span(inv->target.control_set) && text_span(inv->target.select_snapshot) &&
           named(inv->target.registry_view,
                 inv->target.arch == SP_X64 ? "native-x64" : "native-x86");
}

static int same_target(const STarget *a, const STarget *b)
{
    return a->row == b->row && a->arch == b->arch &&
           match(a->installation, b->installation) && equal(a->volume, b->volume) &&
           equal(a->registry_view, b->registry_view) &&
           match(a->control_set, b->control_set) &&
           equal(a->select_snapshot, b->select_snapshot);
}

static int effect_valid(const SEffect *e, const SInventory *inv)
{
    const SObject *o = &e->forward.object;
    const SChange *child;
    unsigned i, j;

    if (!text_span(e->rule) || e->operation < S_INSTALL ||
        e->operation > S_UNINSTALL || !exact_inverse(&e->forward, &e->inverse, inv) ||
        !owner_valid(e->owner_before, &e->forward.before, inv) ||
        !owner_valid(e->owner_after, &e->forward.after, inv) ||
        !resolved(e->first_original, inv) || !resolved(e->pre_run, inv) ||
        !text_span(e->reference_scope) || e->dependency_count > SP_MAX_EFFECTS ||
        (e->dependency_count && !e->dependencies) ||
        e->child_count > SP_MAX_EFFECTS || e->child_count != e->inverse_child_count ||
        (e->child_count && (!e->children || !e->inverse_children)))
        return 0;

    if (e->queue.length || e->intended_boot.length || e->intended_set.length ||
        e->effective_readback.length) {
        if (!text_span(e->queue) || !text_span(e->intended_boot) ||
            !text_span(e->intended_set) || !text_span(e->effective_readback))
            return 0;
    }
    for (i = 0; i < e->dependency_count; ++i)
        if (!resolved(e->dependencies[i], inv))
            return 0;
    if ((o->kind == SP_PRIVATE_SETTING || o->kind == SP_BINDING) &&
        !platform_controller(o->object, inv))
        return 0;
    if (o->kind == SP_BINDING &&
        ((e->forward.before.presence == SP_PRESENT &&
          !resolved(e->forward.before.data.binding.package, inv)) ||
         (e->forward.after.presence == SP_PRESENT &&
          !resolved(e->forward.after.data.binding.package, inv))))
        return 0;
    if (o->kind == SP_REGISTRATION) {
        if (o->field.length || e->child_count != 3)
            return 0;
    } else if (e->child_count && o->kind != SP_PACKAGE) {
        return 0;
    }
    for (i = 0; i < e->child_count; ++i) {
        child = &e->children[i];
        if (!exact_inverse(child, &e->inverse_children[i], inv))
            return 0;
        if (o->kind == SP_REGISTRATION) {
            if (child->object.kind != o->kind || child->object.scope != o->scope ||
                !match(child->object.object, o->object) || !child->object.field.length ||
                (child->before.presence == SP_PRESENT && !e->owner_before.length) ||
                (child->after.presence == SP_PRESENT && !e->owner_after.length))
                return 0;
        } else if ((child->object.kind != SP_SERVICE &&
                    child->object.kind != SP_PARAMETER && child->object.kind != SP_IMAGE) ||
                   overlap(&child->object, o)) {
            return 0;
        }
        for (j = 0; j < i; ++j)
            if (overlap(&child->object, &e->children[j].object))
                return 0;
    }
    return 1;
}

static int rule_matches(const SEffect *e, const SEffect *r)
{
    unsigned i;

    if (e->operation != r->operation ||
        !same_change(&e->forward, &r->forward) ||
        !same_change(&e->inverse, &r->inverse) ||
        !equal(e->owner_before, r->owner_before) || !equal(e->owner_after, r->owner_after) ||
        !equal(e->first_original, r->first_original) || !equal(e->pre_run, r->pre_run) ||
        !equal(e->reference_scope, r->reference_scope) ||
        !equal(e->queue, r->queue) || !equal(e->intended_boot, r->intended_boot) ||
        !equal(e->intended_set, r->intended_set) ||
        !equal(e->effective_readback, r->effective_readback) ||
        e->dependency_count != r->dependency_count || e->child_count != r->child_count)
        return 0;
    for (i = 0; i < e->dependency_count; ++i)
        if (!equal(e->dependencies[i], r->dependencies[i]))
            return 0;
    for (i = 0; i < e->child_count; ++i)
        if (!same_change(&e->children[i], &r->children[i]) ||
            !same_change(&e->inverse_children[i], &r->inverse_children[i]))
            return 0;
    return 1;
}

static int authorized(const SEffect *e, const SManifest *manifest,
                      const SInventory *inv)
{
    const SEffect *rule = NULL;
    unsigned i;

    for (i = 0; i < manifest->rule_count; ++i) {
        if (equal(e->rule, manifest->rules[i].rule)) {
            if (rule)
                return 0;
            rule = &manifest->rules[i];
        }
    }
    return rule && effect_valid(e, inv) && effect_valid(rule, inv) &&
           rule_matches(e, rule);
}

static int disjoint(const SEffect *a, const SEffect *b)
{
    unsigned i, j;

    if (overlap(&a->forward.object, &b->forward.object))
        return 0;
    for (i = 0; i < a->child_count; ++i) {
        if (overlap(&a->children[i].object, &b->forward.object))
            return 0;
        for (j = 0; j < b->child_count; ++j)
            if (overlap(&a->children[i].object, &b->children[j].object))
                return 0;
    }
    for (j = 0; j < b->child_count; ++j)
        if (overlap(&a->forward.object, &b->children[j].object))
            return 0;
    return 1;
}

static int manifest_valid(const SManifest *m, const STarget *t)
{
    return m && text_span(m->identity) && text_span(m->source) &&
           m->row == t->row && m->arch == t->arch &&
           m->rule_count <= SP_MAX_EFFECTS && (!m->rule_count || m->rules);
}

static int evidence(SSpan sealed, SSpan live)
{
    return text_span(sealed) && equal(sealed, live);
}

static int change_guard(const SEffect *e, const SChange *change,
                        const SInventory *inv, SSpan owner, SSpan next_owner,
                        int child, int effective, unsigned parent_references)
{
    const SObserved *obs = observation(&change->object, inv);
    SKind kind = change->object.kind;

    if (child && change->before.presence == SP_ABSENT)
        owner = literal("");
    if (child && change->after.presence == SP_ABSENT)
        next_owner = literal("");
    if (!obs ||
        ((!child || kind == SP_REGISTRATION) &&
         (!equal(e->first_original, obs->first_original) ||
          !equal(e->pre_run, obs->pre_run) ||
          !equal(e->reference_scope, obs->reference_scope))) ||
        !equal(effective ? next_owner : owner, obs->owner) ||
        !state_equal(kind, effective ? &change->after : &change->before, &obs->current))
        return 0;

    if (state_equal(kind, &change->before, &change->after) && equal(owner, next_owner))
        return 1;
    if (!inv->input_boot_proved || inv->sole_input_route || parent_references ||
        (obs->other_references &&
         (change->object.scope != SP_INSTANCE || !inv->coordinated_transition)))
        return 0;
    return (kind != SP_IMAGE && kind != SP_SERVICE && !e->queue.length) ||
           inv->alternate_paths_safe;
}

static int effect_guard(const SEffect *e, const SInventory *inv,
                        SDirection direction, int effective)
{
    const SChange *change = direction == SP_FORWARD ? &e->forward : &e->inverse;
    const SChange *children = direction == SP_FORWARD ? e->children : e->inverse_children;
    SSpan owner = direction == SP_FORWARD ? e->owner_before : e->owner_after;
    SSpan next_owner = direction == SP_FORWARD ? e->owner_after : e->owner_before;
    unsigned i, parent_references = 0;

    if (change->object.kind != SP_REGISTRATION) {
        if (!change_guard(e, change, inv, owner, next_owner, 0, effective, 0))
            return 0;
        if (e->child_count)
            parent_references = observation(&change->object, inv)->other_references;
    }
    for (i = 0; i < e->child_count; ++i)
        if (!change_guard(e, &children[i], inv, owner, next_owner, 1,
                          effective, parent_references))
            return 0;
    return 1;
}

static int nt_pairing(const SManifest *manifest, const SInventory *inv,
                      SOperation operation, int verify)
{
    if (manifest->i2c_binding == SP_I2C_FLAT_SUFFIX ||
        manifest->i2c_binding < SP_I2C_NONE ||
        manifest->i2c_binding > SP_I2C_NT_WDM ||
        (manifest->i2c_binding == SP_I2C_NT_LEGACY && inv->target.row > SP_NT4) ||
        (manifest->i2c_binding == SP_I2C_NT_WDM && inv->target.row <= SP_NT4))
        return SP_PREREQUISITE;
    if (operation == S_UNINSTALL)
        return SP_OK;
    return verify ? sp_pairing_check_live(manifest, inv) :
                    sp_pairing_check(manifest, inv);
}

static int guard_admitted(const SEffect *effect, const SManifest *manifest,
                          const SInventory *inv, SDirection direction, int verify)
{
    return effect && inventory_valid(inv) && manifest_valid(manifest, &inv->target) &&
           (direction == SP_FORWARD || direction == SP_INVERSE) &&
           !inv->owner_conflict && inv->stand_down_complete &&
           admitted(&inv->target, inv, 0) &&
           (direction == SP_INVERSE ||
            nt_pairing(manifest, inv, effect->operation, verify) == SP_OK) &&
           authorized(effect, manifest, inv);
}

int sp_validate(const SPlan *plan, const SManifest *manifest,
                const SInventory *inv)
{
    unsigned i, j;

    if (!plan || !inventory_valid(inv) || !manifest_valid(manifest, &inv->target) ||
        plan->version != SP_VERSION || plan->operation < S_INSTALL ||
        plan->operation > S_UNINSTALL || !same_target(&plan->target, &inv->target) ||
        !equal(plan->manifest, manifest->identity) || !equal(plan->source, manifest->source) ||
        !evidence(plan->inventory, inv->identity) ||
        plan->effect_count > SP_MAX_EFFECTS || (plan->effect_count && !plan->effects))
        return SP_SCHEMA;
    if (inv->owner_conflict || !inv->stand_down_complete)
        return SP_OWNER;
    if (!admitted(&plan->target, inv, plan->unattended) ||
        nt_pairing(manifest, inv, plan->operation, 0) != SP_OK ||
        !evidence(plan->rights, inv->rights) || !evidence(plan->space, inv->space) ||
        !evidence(plan->filesystem, inv->filesystem) || !evidence(plan->boot, inv->boot))
        return SP_PREREQUISITE;

    for (i = 0; i < manifest->rule_count; ++i)
        if (!effect_valid(&manifest->rules[i], inv))
            return SP_SCHEMA;
    for (i = 0; i < plan->effect_count; ++i) {
        if (plan->effects[i].operation != plan->operation ||
            !authorized(&plan->effects[i], manifest, inv))
            return SP_SCHEMA;
        for (j = 0; j < i; ++j)
            if (!disjoint(&plan->effects[i], &plan->effects[j]))
                return SP_SCHEMA;
    }
    for (i = 0; i < plan->effect_count; ++i)
        if (!effect_guard(&plan->effects[i], inv, SP_FORWARD, 0))
            return SP_PREREQUISITE;
    return SP_OK;
}

int sp_start(const SPlan *plan, const SManifest *manifest, const SInventory *inv,
             const SIO *io, SWorkspace *work, SCheckpoint *checkpoint,
             const SRecipe *recipe)
{
    if (sp_validate(plan, manifest, inv) != SP_OK || !recipe ||
        recipe->operation != (unsigned)plan->operation)
        return SJ_REFUSED;
    return sj_step(io, work, checkpoint, recipe, SJ_START, 0);
}

static int queue_effective(const SEffect *effect, const SInventory *inv)
{
    return !effect->queue.length ||
           (evidence(effect->queue, inv->consumed_queue) &&
            evidence(effect->intended_boot, inv->effective_boot) &&
            evidence(effect->intended_set, inv->effective_set) &&
            evidence(effect->effective_readback, inv->effective_readback));
}

int sp_guard(const SEffect *effect, const SManifest *manifest,
             const SInventory *inv, SDirection direction)
{
    if (!guard_admitted(effect, manifest, inv, direction, 0) ||
        (direction == SP_INVERSE && !queue_effective(effect, inv)) ||
        !effect_guard(effect, inv, direction, 0))
        return SP_GUARD_BLOCKED;
    return SP_GUARD_OK;
}

int sp_verify(const SEffect *effect, const SManifest *manifest,
              const SInventory *inv)
{
    if (!guard_admitted(effect, manifest, inv, SP_FORWARD, 1) ||
        !queue_effective(effect, inv) ||
        !effect_guard(effect, inv, SP_FORWARD, 1))
        return SP_GUARD_BLOCKED;
    return SP_GUARD_OK;
}

int sp_guard_child(const SEffect *effect, const SManifest *manifest,
                   const SInventory *inv, SDirection direction, unsigned index)
{
    const SChange *child;
    SSpan owner, next_owner;

    if (!guard_admitted(effect, manifest, inv, direction, 0) ||
        effect->forward.object.kind != SP_REGISTRATION || index >= effect->child_count ||
        (direction == SP_INVERSE && !queue_effective(effect, inv)))
        return SP_GUARD_BLOCKED;
    child = direction == SP_FORWARD ? &effect->children[index] :
                                      &effect->inverse_children[index];
    owner = direction == SP_FORWARD ? effect->owner_before : effect->owner_after;
    next_owner = direction == SP_FORWARD ? effect->owner_after : effect->owner_before;
    if (!change_guard(effect, child, inv, owner, next_owner, 1, 0, 0))
        return SP_GUARD_BLOCKED;
    return SP_GUARD_OK;
}
