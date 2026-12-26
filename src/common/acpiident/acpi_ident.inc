/* First-scan identity evidence. The namespace is walked independently of
   the legacy dotted-path limit. Paths refer to encoded NameSeg sequences
   until an entry is stored. */
#include <stddef.h>
#include "i2c/9x/acpi_ident.h"

#define IDENT_HID 0x4449485fUL
#define IDENT_CID 0x4449435fUL
#define IDENT_STA 0x4154535fUL
#define IDENT_CRS 0x5352435fUL

struct ident_path {
    const struct ident_path *base;
    const u8 *segments;
    unsigned inherited, count;
};

struct ident_frame {
    struct ident_path path;
    const u8 *end;
};

#define IDENT_CONTAINERS 48
#define IDENT_EXPR_DEPTH 16
#define IDENT_ALIAS_LIMIT 48

struct ident_walk {
    struct ident_frame frames[IDENT_CONTAINERS + 1];
    const u8 *next;
    u8 *complete;
    struct ident_writes *writes;
    unsigned depth, base_depth, method_level;
    int cut, scan_methods;
};

struct ident_term {
    struct ident_path path;
    const u8 *op, *body, *end, *eval, *eval_end, *fields;
    const struct ident_path *scope;
    unsigned opcode, args, operands, depth;
    int cut;
};

/* Paths are interned by (parent node, NameSeg), with exact comparison.
   Relative Scope occurrences use a separate key in the same hash table. */
#define IDX_SLOTS ACPI_IDENT_INDEX_SLOTS
#define IDX_ID 0x7fffUL
#define IDX_NODE 0x40000000UL
#define IDX_METHOD 0x80000000UL
/* A Method cannot be reopened by Scope. Reuse the head bits for its args. */
#define IDX_HEAD 15
#define IDX_ARGS IDX_HEAD
#define IDX_UNKNOWN (IDX_SLOTS + 1)

/* Scope keys use 27 bits for table and AML offset. The other four bits
   below the tag and two bits above the pair of IDs encode lexical depth.
   Pending occurrences use the same format, with parent and queue link in
   place of resolved node and sibling. Depth 63 marks an unresolved Scope. */
#define IDX_SCOPE_OP 0x80000000UL
#define IDX_SCOPE_KEY 0x87ffffffUL
#define IDX_OFFSET_BITS 22
#define IDX_OFFSET ((1UL << IDX_OFFSET_BITS) - 1)
#define IDX_DEPTH_HIGH 27
#define IDX_DEPTH_MASK 0x78000000UL
#define IDX_DEPTH_LOW 30
#define IDX_LINK 15
#define IDX_NO_DEPTH 63

/* Declarations are keyed by tag, kind and node id. A NameSeg never has
   bit 23 set, and Scope keys have bit 31 set. The route kind holds the
   first Device or Alias of a path, the scope kind the scope id of that
   Alias, and the tail kind the last Scope occurrence linked to a node. Locations use the table and offset format of Scope keys. */
#define IDX_DECL 0x00800000UL
#define IDX_DECL_ROUTE 1
#define IDX_DECL_SCOPE 2
#define IDX_DECL_TAIL 3
#define IDX_DECL_SET 0x80000000UL
#define IDX_DECL_ALIAS 0x08000000UL
#define IDX_DECL_LOC 0x07ffffffUL

struct ident_index_entry {
    u32 key, info;
};

typedef char ident_index_size[sizeof(struct ident_index_entry) == 8 ? 1 : -1];

/* Each expression keeps only its operand continuation. A writer can
   suspend this stack while its alias lookup walks read-only expressions. */
struct ident_operand {
    const u8 *end;
    u8 args, refs, targets, extra, package, match;
};

struct ident_workspace {
    struct ident_index_entry *entries;
    u32 remaining, lookups;
    u8 *complete;
    unsigned pending, tail, used, max_probe;
    int building, full, exhausted, aliases, scope_cut, decl_cut;
    u8 method_names[32];
    /* Collection, definition block and method body/class walkers. */
    struct ident_walk top, block, code;
    struct acpi_ident_entry temp;
    struct ident_operand operands[2][IDENT_EXPR_DEPTH];
    /* Scopes of the two live Alias source paths of a writer chain. */
    struct ident_path alias_scope[2];
    u8 route_segments[255 * 4];
    const u8 *alias_seen[IDENT_ALIAS_LIMIT];
};

typedef char ident_workspace_size[sizeof(struct ident_workspace) <= ACPI_IDENT_WORK_BYTES ? 1 : -1];

#define ident_scan (*workspace)

static int ident_visit(struct ident_workspace *workspace)
{
    if (ident_scan.remaining) {
        ident_scan.remaining--;
        return 1;
    }
    ident_scan.exhausted = 1;
    *ident_scan.complete = 0;
    return 0;
}

static unsigned ident_index_slot(struct ident_workspace *workspace, u32 key, u32 match, int insert)
{
    struct ident_index_entry *e;
    unsigned i = (unsigned)((u32)((key ^ (key >> 11) ^ (match * (u32)509)) *
                                  (u32)2654435761UL) >> 18);
    unsigned probes, limit = insert && ident_scan.used < IDX_SLOTS ?
                             IDX_SLOTS : ident_scan.max_probe + 1;
    /* Every lookup counts against the work bound. */
    ident_scan.lookups++;
    if (!ident_visit(workspace)) return IDX_UNKNOWN;
    for (probes = 0; probes < limit; probes++, i = (i + 1) & (IDX_SLOTS - 1)) {
        /* Charge long probe chains to the scan as well. */
        if (probes >= 8 && !ident_visit(workspace)) return IDX_UNKNOWN;
        e = &ident_scan.entries[i];
        if (e->key) {
            u32 type = e->key & IDX_SCOPE_OP;
            if ((e->key & (type ? IDX_SCOPE_KEY : 0xffffffffUL)) == key &&
                (type ? type : (e->key & IDX_DECL) ? IDX_DECL : e->info & IDX_ID) == match)
                return i + 1;
        } else {
            if (!insert) return IDX_UNKNOWN;
            e->key = key;
            ident_scan.used++;
            if (probes > ident_scan.max_probe) ident_scan.max_probe = probes;
            e->info = match == IDX_SCOPE_OP || match == IDX_DECL ? 0 : match;
            return i + 1;
        }
    }
    if (insert) {
        ident_scan.full = 1;
        *ident_scan.complete = 0;
    }
    return IDX_UNKNOWN;
}

static struct ident_index_entry *ident_index_entry(struct ident_workspace *workspace, unsigned id)
{
    return &ident_scan.entries[id - 1];
}

static struct ident_index_entry *ident_decl(struct ident_workspace *, unsigned, unsigned, int);

static unsigned ident_depth(const struct ident_path *path)
{
    return path->inherited + path->count;
}

static const u8 *ident_segment(struct ident_workspace *workspace, const struct ident_path *path, unsigned i)
{
    while (i < path->inherited) path = path->base;
    if (path->segments) return path->segments + 4 * (i - path->inherited);
    {
        const struct ident_index_entry *entry = (const struct ident_index_entry *)path->base;
        unsigned back = path->count - 1 - i;
        while (back--) entry = ident_index_entry(workspace, entry->info & IDX_ID);
        return (const u8 *)&entry->key;
    }
}

static unsigned ident_method_bucket(struct ident_workspace *workspace, const struct ident_path *path)
{
    u32 seg = *(const u32 *)ident_segment(workspace, path, ident_depth(path) - 1);
    return (seg ^ (seg >> 7) ^ (seg >> 14) ^ (seg >> 21)) & 255;
}

static unsigned ident_entry_id(struct ident_workspace *workspace, const struct ident_path *path)
{
    return (unsigned)((const struct ident_index_entry *)path->base - ident_scan.entries) + 1;
}

/* An indexed path keeps its entry in base, with no segments. A path that
   inherits from one starts from that entry, so only its own NameSegs are
   looked up. */
static unsigned ident_path_id(struct ident_workspace *workspace, const struct ident_path *path, int insert)
{
    const struct ident_path *base = path->base;
    unsigned i = 0, id = 0, up;
    if (path->count && !path->segments) return ident_entry_id(workspace, path);
    if (path->inherited && base && !base->segments && base->count &&
        path->inherited <= base->count) {
        id = ident_entry_id(workspace, base);
        for (up = base->count - path->inherited; up; up--)
            id = ident_index_entry(workspace, id)->info & IDX_ID;
        i = path->inherited;
    }
    for (; i < ident_depth(path); i++) {
        id = ident_index_slot(workspace, *(const u32 *)ident_segment(workspace, path, i), id, insert);
        if (id == IDX_UNKNOWN) break;
    }
    return id;
}

static void ident_index_path(struct ident_workspace *workspace, struct ident_path *path, unsigned id)
{
    unsigned parent = id;
    path->base = id ? (const struct ident_path *)ident_index_entry(workspace, id) : NULL;
    path->segments = NULL;
    path->inherited = path->count = 0;
    while (parent) {
        path->count++;
        parent = ident_index_entry(workspace, parent)->info & IDX_ID;
    }
}

/* One level up from the last lookup of a single NameSeg, step to the
   parent entry instead of looking the whole prefix up again. */
struct ident_up {
    unsigned base, depth;
};

static unsigned ident_up_id(struct ident_workspace *workspace, const struct ident_path *path,
                            struct ident_up *up)
{
    struct ident_path prefix;
    if (path->count != 1 || !path->segments) return ident_path_id(workspace, path, 0);
    if (up->depth == path->inherited + 1 && up->base && up->base != IDX_UNKNOWN) {
        up->base = ident_index_entry(workspace, up->base)->info & IDX_ID;
        up->depth--;
    } else if (up->depth != path->inherited) {
        prefix = *path;
        prefix.count = 0;
        up->base = ident_path_id(workspace, &prefix, 0);
        up->depth = path->inherited;
    }
    if (up->base == IDX_UNKNOWN) return IDX_UNKNOWN;
    return ident_index_slot(workspace, *(const u32 *)path->segments, up->base, 0);
}

/* Paths are interned, so two paths are equal when their lookups agree.
   Compare NameSegs only when neither path is in the index. */
static int ident_equal(struct ident_workspace *workspace, const struct ident_path *a, const struct ident_path *b)
{
    unsigned i = ident_depth(a), ida, idb;
    if (i != ident_depth(b)) return 0;
    ida = ident_path_id(workspace, a, 0);
    idb = ident_path_id(workspace, b, 0);
    if (ida != IDX_UNKNOWN || idb != IDX_UNKNOWN) return ida == idb;
    while (i) {
        i--;
        if (memcmp(ident_segment(workspace, a, i), ident_segment(workspace, b, i), 4)) return 0;
    }
    return 1;
}

static int ident_render(struct ident_workspace *workspace, const struct ident_path *path, char *text)
{
    unsigned count = ident_depth(path), i, used = 0;
    for (i = 0; i < count && i < 25; i++) {
        if (i) text[used++] = '.';
        memcpy(text + used, ident_segment(workspace, path, i), 4);
        used += 4;
    }
    text[used] = 0;
    return i < count;
}

static const u8 *ident_name(const u8 *p, const u8 *end, const struct ident_path *scope,
                            struct ident_path *path, int *upward)
{
    unsigned i;
    path->base = scope;
    path->inherited = ident_depth(scope);
    path->count = 1;
    *upward = 0;
    if (p == end) return NULL;
    if (*p == '\\') {
        p++;
        path->inherited = 0;
    } else if (*p == '^') {
        do {
            if (!path->inherited) return NULL;
            path->inherited--;
            p++;
        } while (p < end && *p == '^');
    } else if (acpi_segch(*p, 1)) *upward = 1;
    if (p == end) return NULL;
    switch (*p) {
    case 0: path->count = 0; p++; break;
    case 0x2e: path->count = 2; p++; break;
    case 0x2f:
        if (end - p < 2 || !p[1]) return NULL;
        path->count = p[1];
        p += 2;
        break;
    }
    if ((unsigned)(end - p) < 4 * path->count) return NULL;
    for (i = 0; i < 4 * path->count; i++)
        if (!acpi_segch(p[i], !(i & 3))) return NULL;
    path->segments = p;
    return p + 4 * path->count;
}

/* Walk the expression and visit object targets in operand order. */
struct ident_writes {
    const struct ident_path *node;
    unsigned fields, local_fields;
    int aliases, cut;
    u8 *complete;
};

static int ident_next(struct ident_workspace *workspace, struct ident_walk *, struct ident_term *);
static int ident_method_args(struct ident_workspace *workspace, struct ident_path *, int, struct ident_writes *);
static int ident_field_list(struct ident_workspace *workspace, const struct ident_term *, struct ident_writes *);
static void ident_writer_alias(struct ident_workspace *workspace, struct ident_path *, int, struct ident_writes *);

static void ident_write_cut(struct ident_writes *writes)
{
    writes->cut = 1;
    if (writes->complete) *writes->complete = 0;
}

static int ident_field(u32 seg)
{
    if (seg == IDENT_HID) return 0;
    if (seg == IDENT_CID) return 1;
    if (seg == IDENT_STA) return 2;
    return -1;
}

static int ident_write_field(struct ident_workspace *workspace, const struct ident_path *target, int field,
                             struct ident_writes *writes)
{
    struct ident_path parent = *target;
    if (field < 0 || ident_depth(target) != ident_depth(writes->node) + 1) return 0;
    parent.count--;
    if (!ident_equal(workspace, &parent, writes->node)) return 0;
    writes->fields |= 1U << field;
    return 1;
}

static void ident_target(struct ident_workspace *workspace, struct ident_path *target, int upward, struct ident_writes *writes)
{
    int field;
    if (!target->count) return;
    field = ident_field(*(const u32 *)ident_segment(workspace, target, ident_depth(target) - 1));
    if (field >= 0 && upward && (writes->local_fields & (1U << field))) return;
    if (writes->aliases) {
        ident_writer_alias(workspace, target, upward, writes);
        return;
    }
    if (field < 0) return;
    do {
        if (ident_write_field(workspace, target, field, writes) || !upward || !target->inherited)
            return;
        target->inherited--;
    } while (1);
}

static const u8 *ident_expr(struct ident_workspace *workspace, const u8 *p, const u8 *end, const struct ident_path *scope,
                            struct ident_writes *writes)
{
    struct ident_operand *stack = ident_scan.operands[writes && writes->node != NULL];
    struct ident_operand *frame = stack;
    struct ident_path path;
    unsigned opcode, args, refs, targets, extra;
    int width, upward, k, target;
    u32 number;

expression:
    if (p == end || !ident_visit(workspace)) return NULL;
    width = acpi_aml_const(p, end, &number);
    if (width) {
        p += width;
        goto done;
    }
    opcode = *p++;
    args = refs = targets = extra = 0;
    frame->end = end;
    frame->package = frame->match = 0;
    switch (opcode) {
    case 0x0d:
        while (p < end) if (!*p++) goto done;
        return NULL;
    case 0x11: case 0x12: case 0x13:
        end = acpi_aml_pkg_end(p, end, &width);
        if (!end) return NULL;
        p += width;
        if (p == end) return NULL;
        frame->end = end;
        frame->package = opcode;
        if (opcode == 0x12) p++;
        else args = 1;
        break;
    case 0x70: case 0x80: case 0x81: case 0x82:
    case 0x96: case 0x97: case 0x98: case 0x99: case 0x9d:
        args = 1; targets = 1; break;
    case 0x72: case 0x73: case 0x74: case 0x77: case 0x79: case 0x7a:
    case 0x7b: case 0x7c: case 0x7d: case 0x7e: case 0x7f: case 0x84:
    case 0x85: case 0x88: case 0x9c:
        args = 2; targets = 1; break;
    case 0x78:
        args = 2; targets = 2; break;
    case 0x9e:
        args = 3; targets = 1; break;
    case 0x75: case 0x76:
        args = 0; targets = 1; break;
    case 0x71: case 0x87: case 0x8e:
        refs = 1; args = 0; break;
    case 0x83: case 0x92: case 0xa4:
        args = 1; break;
    case 0x86:
        refs = 1; args = 1; break;
    case 0x89:  /* Match: Package, MatchOpcode, Operand, MatchOpcode, Operand, Index */
        frame->match = 3;
        args = 2; break;
    case 0x90: case 0x91: case 0x93: case 0x94: case 0x95:
        args = 2; break;
    case 0x5b:
        if (p == end) return NULL;
        switch (*p++) {
        case 0x12: case 0x20:  /* CondRefOf, Load */
            refs = 1; args = 0; targets = 1; break;
        case 0x28: case 0x29:  /* FromBCD, ToBCD */
            args = 1; targets = 1; break;
        case 0x1f: args = 6; break;
        case 0x21: case 0x22:
            args = 1; break;
        case 0x24: case 0x26: case 0x27: case 0x2a:
            refs = 1; args = 0; break;
        case 0x23: refs = 1; args = 0; extra = 2; break;
        case 0x25: refs = 1; args = 1; break;
        case 0x30: case 0x31: case 0x33: return p;
        case 0x32:
            if (end - p < 5) return NULL;
            p += 5;
            args = 1; break;
        default: return NULL;
        }
        break;
    default:
        p--;
        if (*p >= 0x60 && *p <= 0x6e) {
            p++;
            goto done;
        }
        p = ident_name(p, end, scope, &path, &upward);
        if (!p) return NULL;
        if (!path.count) goto done;
        k = ident_method_bucket(workspace, &path);
        if (!(ident_scan.method_names[k / 8] & (1U << (k % 8)))) goto done;
        k = ident_method_args(workspace, &path, upward, writes);
        if (k < 0) {
            if (ident_scan.building) goto done;
            return NULL;
        }
        args = k;
        break;
    }
    frame->args = args;
    frame->refs = refs;
    frame->targets = targets;
    frame->extra = extra;
    goto operands;

done:
    if (frame == stack) return p;
    frame--;
    end = frame->end;
    if (frame->match > 1) {
        if (p == end || *p > 5) return NULL;
        p++;
        if (--frame->match == 1) frame->args = 2;
    }

operands:
    if (frame->refs) {
        frame->refs--;
        target = 0;
        goto super;
    }
    if (frame->args) {
        frame->args--;
        goto child;
    }
    if (frame->package == 0x11) {
        p = end;
        goto done;
    }
    if (frame->package && p < end) goto child;
    if (frame->targets) {
        frame->targets--;
        target = 1;
        goto super;
    }
    if ((unsigned)(end - p) < frame->extra) return NULL;
    p += frame->extra;
    goto done;

super:
    if (p == end) return NULL;
    if (!*p || (*p >= 0x60 && *p <= 0x6e)) p++;
    else if (end - p >= 2 && p[0] == 0x5b && p[1] == 0x31) p += 2;
    else if (*p == 0x83 || *p == 0x88) goto child;
    else {
        p = ident_name(p, end, scope, &path, &upward);
        if (!p) return NULL;
        if (target && writes && writes->node) ident_target(workspace, &path, upward, writes);
    }
    goto operands;

child:
    if (++frame == stack + IDENT_EXPR_DEPTH) return NULL;
    goto expression;
}

static void ident_walk_start(struct ident_walk *walk, const u8 *start, u32 len,
                             u8 *complete)
{
    walk->depth = walk->base_depth = 0;
    walk->complete = complete;
    walk->writes = NULL;
    walk->cut = walk->scan_methods = 0;
    walk->method_level = 0;
    walk->next = start;
    memset(&walk->frames[0].path, 0, sizeof(walk->frames[0].path));
    walk->frames[0].end = start + len;
}

/* Use the original table order for definitions opened by Scope.
   Compare addresses as integers while the pointers may be in different tables. */
static int ident_table_of(const u8 *op)
{
    size_t address = (size_t)op;
    int table;
    for (table = 0; table < acpi_naml; table++) {
        size_t base = (size_t)acpi_aml_tab[table];
        if (address >= base && address - base < acpi_aml_len[table]) break;
    }
    return table;
}

static unsigned ident_scope_slot(struct ident_workspace *workspace, const u8 *op, int insert)
{
    int table = ident_table_of(op);
    u32 offset;
    if (table == acpi_naml) return IDX_UNKNOWN;
    offset = (u32)(op - acpi_aml_tab[table]);
    if (offset > IDX_OFFSET) return IDX_UNKNOWN;
    return ident_index_slot(workspace, IDX_SCOPE_OP | ((u32)table << IDX_OFFSET_BITS) | offset,
                            IDX_SCOPE_OP, insert);
}

static int ident_scope_table(const struct ident_index_entry *scope)
{
    return (scope->key & IDX_SCOPE_KEY & ~IDX_SCOPE_OP) >> IDX_OFFSET_BITS;
}

static const u8 *ident_scope_op(const struct ident_index_entry *scope)
{
    return acpi_aml_tab[ident_scope_table(scope)] + (scope->key & IDX_OFFSET);
}

static unsigned ident_scope_depth(const struct ident_index_entry *scope)
{
    return ((scope->key & IDX_DEPTH_MASK) >> IDX_DEPTH_HIGH) * 4 +
           (scope->info >> IDX_DEPTH_LOW);
}

static void ident_scope_set(struct ident_index_entry *scope, unsigned node,
                            unsigned depth, unsigned next)
{
    scope->key = (scope->key & IDX_SCOPE_KEY) | ((u32)(depth >> 2) << IDX_DEPTH_HIGH);
    scope->info = node | ((u32)next << IDX_LINK) | ((u32)(depth & 3) << IDX_DEPTH_LOW);
}

/* Each occurrence is visited once in the pre-pass, then its body is
   resumed directly if resolution was deferred. */
static int ident_scope_path(struct ident_workspace *workspace, struct ident_term *term, const struct ident_path *parent)
{
    unsigned id = ident_scope_slot(workspace, term->op, ident_scan.building);
    struct ident_index_entry *e;
    unsigned base;
    if (id == IDX_UNKNOWN) {
        ident_scan.scope_cut = 1;
        return 0;
    }
    e = ident_index_entry(workspace, id);
    if (!ident_scan.building) {
        if (ident_scope_depth(e) == IDX_NO_DEPTH) return 0;
        ident_index_path(workspace, &term->path, e->info & IDX_ID);
        return 1;
    }
    base = ident_path_id(workspace, parent, 1);
    if (base == IDX_UNKNOWN) {
        ident_scan.scope_cut = 1;
        ident_scope_set(e, 0, IDX_NO_DEPTH, 0);
        return 0;
    }
    ident_scope_set(e, base, term->depth < IDENT_CONTAINERS ? term->depth : IDENT_CONTAINERS, 0);
    if (ident_scan.tail)
        ident_index_entry(workspace, ident_scan.tail)->info |= (u32)id << IDX_LINK;
    else ident_scan.pending = id;
    ident_scan.tail = id;
    return 0;
}

static unsigned ident_resolve_scope(struct ident_workspace *workspace, struct ident_path *path)
{
    unsigned inherited = path->inherited, id;
    struct ident_up up;
    up.depth = ~0U;
    do {
        id = ident_up_id(workspace, path, &up);
        if (id && id != IDX_UNKNOWN && (ident_index_entry(workspace, id)->info & IDX_NODE))
            return id;
        if (!path->inherited) break;
        path->inherited--;
    } while (1);
    /* Reserved root scopes need no declaration. Otherwise retain the
       lexical location of a Scope with no Device-like declaration. */
    if (path->count != 1 ||
        (*(const u32 *)path->segments != 0x5f42535fUL &&
         *(const u32 *)path->segments != 0x5f52505fUL &&
         *(const u32 *)path->segments != 0x5f5a545fUL &&
         *(const u32 *)path->segments != 0x5f49535fUL &&
         *(const u32 *)path->segments != 0x5f50475fUL))
        path->inherited = inherited;
    return ident_path_id(workspace, path, 1);
}

static void ident_link_scope(struct ident_workspace *workspace, unsigned id, unsigned node, unsigned depth)
{
    struct ident_index_entry *scope = ident_index_entry(workspace, id), *tail;
    unsigned shift = IDX_HEAD, other;
    u32 *link = &ident_index_entry(workspace, node)->info;
    int table, previous;
    if (*link & IDX_METHOD) {
        ident_scope_set(scope, 0, IDX_NO_DEPTH, 0);
        ident_scan.scope_cut = 1;
        *ident_scan.complete = 0;
        return;
    }
    table = ident_scope_table(scope);
    /* Occurrences usually arrive in order: append after the tail. */
    tail = ident_decl(workspace, node, IDX_DECL_TAIL, 1);
    if (tail && (tail->info & IDX_DECL_SET)) {
        struct ident_index_entry *e = ident_index_entry(workspace, tail->info & IDX_ID);
        previous = ident_scope_table(e);
        if (previous < table || (previous == table && (e->key & IDX_OFFSET) < (scope->key & IDX_OFFSET))) {
            link = &e->info;
            shift = IDX_LINK;
        }
    }
    while ((other = (*link >> shift) & IDX_ID) != 0) {
        struct ident_index_entry *e = ident_index_entry(workspace, other);
        if (!ident_visit(workspace)) return;
        previous = ident_scope_table(e);
        if (previous > table || (previous == table && (e->key & IDX_OFFSET) > (scope->key & IDX_OFFSET))) break;
        link = &e->info;
        shift = IDX_LINK;
    }
    ident_scope_set(scope, node, depth < IDENT_CONTAINERS ? depth : IDENT_CONTAINERS, other);
    *link = (*link & ~((u32)IDX_ID << shift)) | ((u32)id << shift);
    if (tail && !other) tail->info = IDX_DECL_SET | id;
}

static int ident_open_scope(struct ident_workspace *workspace, unsigned id, const struct ident_path *node,
                             struct ident_term *term)
{
    const struct ident_index_entry *scope = ident_index_entry(workspace, id);
    struct ident_path lexical;
    const u8 *name;
    int width, upward, table;
    if (!ident_visit(workspace)) return 0;
    term->op = ident_scope_op(scope);
    table = ident_scope_table(scope);
    term->end = acpi_aml_pkg_end(term->op + 1,
                                acpi_aml_tab[table] + acpi_aml_len[table], &width);
    if (!term->end) return 0;
    /* The NameString was checked in its original context. Use only its
       width here, since a parent prefix can exceed the resolved depth. */
    memset(&lexical, 0, sizeof(lexical));
    name = term->op + 1 + width;
    while (name < term->end && *name == '^') name++;
    term->body = ident_name(name, term->end, &lexical, &term->path, &upward);
    if (!term->body) return 0;
    term->path = *node;
    term->depth = ident_scope_depth(scope);
    term->cut = term->depth >= IDENT_CONTAINERS;
    return 1;
}

static int ident_next(struct ident_workspace *workspace, struct ident_walk *walk, struct ident_term *term)
{
    const u8 *p, *after, *end, *resume;
    const struct ident_path *scope;
    struct ident_frame *frame;
    unsigned extra, descend, args;
    int k, upward, in_method;

    for (;;) {
        p = walk->next;
        while (p == walk->frames[walk->depth].end) {
            if (!walk->depth) return 0;
            if (walk->method_level == walk->depth) walk->method_level = 0;
            walk->depth--;
        }
        if (!ident_visit(workspace)) return 0;
        frame = &walk->frames[walk->depth];
        /* A valid PkgLength lets a cut resume at the following term. */
        resume = end = frame->end;
        scope = &frame->path;
        in_method = walk->method_level != 0;
        extra = descend = args = 0;
        term->path = *scope;
        term->scope = scope;
        term->args = 0;
        term->op = p;
        term->opcode = *p++;
        term->body = term->end = term->eval = term->eval_end = term->fields = NULL;
        term->operands = 0;
        term->depth = walk->base_depth + walk->depth;
        term->cut = 0;
        if (term->opcode == 0x5b) {
            if (p == end) goto bad;
            term->opcode = 0x5b00 | *p++;
        }
        switch (term->opcode) {
        case 0x5b83: extra = 6; goto container;
        case 0x5b84: extra = 3; goto container;
        case 0x10: case 0x5b82: case 0x5b85:
        container:
            descend = 1;
            goto named_package;
        case 0x14:
            extra = 1;
            descend = walk->scan_methods;

        named_package:
            after = acpi_aml_pkg_end(p, end, &k);
            if (!after) goto bad;
            resume = after;
            p = ident_name(p + k, after, scope, &term->path, &upward);
            if (!p || (unsigned)(after - p) < extra ||
                (!term->path.count && term->opcode != 0x10)) goto bad;
            term->body = p + extra;
            term->end = after;
            if (term->opcode == 0x14) term->args = *p & 7;
            if (term->opcode == 0x10 && upward && term->path.inherited &&
                !in_method &&
                !ident_scope_path(workspace, term, scope)) {
                if (!ident_scan.building) {
                    term->cut = walk->cut = 1;
                    *walk->complete = 0;
                }
                walk->next = after;
                term->opcode = 0;
                return 1;
            }
            break;
        case 0xa0: case 0xa1: case 0xa2:
            after = acpi_aml_pkg_end(p, end, &k);
            if (!after) goto bad;
            resume = after;
            term->body = p + k;
            term->end = after;
            if (term->opcode != 0xa1 && term->depth < IDENT_CONTAINERS) {
                term->eval = term->body;
                term->operands = 1;
                term->body = ident_expr(workspace, term->eval, after, scope, walk->writes);
                term->eval_end = term->body;
            }
            if (!term->body) goto bad;
            descend = 1;
            break;
        case 0x5b81: case 0x5b86: case 0x5b87:
            after = acpi_aml_pkg_end(p, end, &k);
            if (!after) goto bad;
            resume = after;
            p = ident_name(p + k, after, scope, &term->path, &upward);
            if (p && term->opcode != 0x5b81)
                p = ident_name(p, after, scope, &term->path, &upward);
            if (!p) goto bad;
            if (term->opcode == 0x5b87) {
                term->eval = p;
                term->operands = 1;
                p = ident_expr(workspace, p, after, scope, walk->writes);
                term->eval_end = p;
            }
            if (!p || p == after) goto bad;
            term->fields = p + 1;
            term->end = after;
            if (walk->writes && !ident_field_list(workspace, term, walk->writes)) goto bad;
            break;
        case 0x08:
        case 0x06: case 0x15: case 0x5b01: case 0x5b02: case 0x5b80: case 0x5b88:
            if (term->opcode == 0x06) {
                term->body = p;
                p = ident_name(p, end, scope, &term->path, &upward);
                term->end = p;
            }
            if (!p) goto bad;
            after = ident_name(p, end, scope, &term->path, &upward);
            if (!after || !term->path.count) goto bad;
            if (term->opcode == 0x08) {
                if (walk->writes && walk->writes->node && term->path.count == 1 &&
                    term->path.inherited == ident_depth(&walk->frames[0].path)) {
                    int field = ident_field(*(const u32 *)term->path.segments);
                    if (field >= 0) walk->writes->local_fields |= 1U << field;
                }
                term->body = after;
                term->eval = after;
                term->operands = 1;
                after = ident_expr(workspace, after, end, scope, walk->writes);
                term->eval_end = term->end = after;
            }
            if (term->opcode == 0x15) extra = 2;
            if (term->opcode == 0x5b01 || term->opcode == 0x5b80) extra = 1;
            if (!after || (unsigned)(end - after) < extra) goto bad;
            if (term->opcode == 0x15 && *after == 8) term->args = after[1] & 7;
            /* An External of a Device or another object that is no Method
               must not be taken for one: a later Scope of the name would be
               refused. An unknown type stays a possible Method. */
            if (term->opcode == 0x15 && *after != 8 && *after != 0) term->opcode = 0;
            after += extra;
            if (term->opcode == 0x5b80) args = 2;
            if (term->opcode == 0x5b88) args = 3;
            if (args) {
                term->eval = after;
                term->operands = args;
                while (args-- && after) after = ident_expr(workspace, after, end, scope, walk->writes);
                term->eval_end = after;
            }
            if (!after) goto bad;
            break;
        case 0x8a: case 0x8b: case 0x8c: case 0x8d: case 0x8f: case 0x5b13:
            args = term->opcode == 0x5b13 ? 3 : 2;
            term->eval = after = p;
            term->operands = args;
            while (args-- && after) after = ident_expr(workspace, after, end, scope, walk->writes);
            term->eval_end = after;
            if (after) after = ident_name(after, end, scope, &term->path, &upward);
            if (!after) goto bad;
            break;
        case 0xa3: case 0xa5: case 0x9f: case 0xcc:
            after = p;
            break;
        default:
            after = ident_expr(workspace, term->op, end, scope, walk->writes);
            if (!after) goto bad;
            term->eval = term->op;
            term->operands = 1;
            term->eval_end = term->end = after;
            break;
        }
        if ((descend || term->opcode == 0x14) &&
            term->depth >= IDENT_CONTAINERS) {
            term->cut = walk->cut = 1;
            if (walk->complete) *walk->complete = 0;
        } else if (descend) {
            walk->depth++;
            if (term->opcode == 0x14 && !in_method)
                walk->method_level = walk->depth;
            frame = &walk->frames[walk->depth];
            frame->path = term->path;
            frame->end = after;
            /* Keep the frame as an indexed path so names below it look up
               only their own NameSegs. */
            if (frame->path.segments) {
                unsigned id = ident_path_id(workspace, &frame->path, ident_scan.building);
                if (id && id != IDX_UNKNOWN) ident_index_path(workspace, &frame->path, id);
            }
            after = term->body;
        }
        walk->next = after;
        if (!in_method) return 1;
        continue;
    bad:
        walk->cut = term->cut = 1;
        if (walk->complete) *walk->complete = 0;
        if (walk->writes) ident_write_cut(walk->writes);
        walk->next = resume;
        term->opcode = 0;
        term->operands = 0;
        term->fields = NULL;
        if (!in_method) return 1;
    }
}

static int ident_method_args(struct ident_workspace *workspace, struct ident_path *path, int upward, struct ident_writes *writes)
{
    unsigned id, info;
    struct ident_up up;
    up.depth = ~0U;
    do {
        id = ident_up_id(workspace, path, &up);
        if (id == IDX_UNKNOWN && ident_scan.full) break;
        if (id && id != IDX_UNKNOWN) {
            info = ident_index_entry(workspace, id)->info;
            if (info & IDX_METHOD) return (info >> IDX_ARGS) & 7;
        }
        if (!upward || !path->inherited) return 0;
        path->inherited--;
    } while (1);
    if (writes) ident_write_cut(writes);
    return -1;
}

static struct ident_index_entry *ident_decl(struct ident_workspace *workspace, unsigned id,
                                            unsigned kind, int insert)
{
    unsigned slot = ident_index_slot(workspace, IDX_DECL | ((u32)kind << 16) | id, IDX_DECL, insert);
    return slot == IDX_UNKNOWN ? NULL : ident_index_entry(workspace, slot);
}

static const u8 *ident_decl_op(u32 info)
{
    return acpi_aml_tab[(info & IDX_DECL_LOC) >> IDX_OFFSET_BITS] + (info & IDX_OFFSET);
}

/* Keep the first declaration in table and offset order, which is the
   order of a lexical walk. */
static void ident_declare(struct ident_workspace *workspace, const struct ident_term *term,
                          unsigned id, unsigned kind)
{
    struct ident_index_entry *e, *scope;
    int table = ident_table_of(term->op);
    u32 offset, loc;
    unsigned parent;
    if (table == acpi_naml) return;
    offset = (u32)(term->op - acpi_aml_tab[table]);
    e = offset > IDX_OFFSET ? NULL : ident_decl(workspace, id, kind, 1);
    if (!e) {
        ident_scan.decl_cut = 1;
        *ident_scan.complete = 0;
        return;
    }
    loc = ((u32)table << IDX_OFFSET_BITS) | offset;
    if ((e->info & IDX_DECL_SET) && (e->info & IDX_DECL_LOC) <= loc) return;
    e->info = IDX_DECL_SET | loc | (term->opcode == 0x06 ? IDX_DECL_ALIAS : 0);
    if (term->opcode != 0x06) return;
    scope = ident_decl(workspace, id, IDX_DECL_SCOPE, 1);
    if (!scope) {
        ident_scan.decl_cut = 1;
        return;
    }
    parent = ident_path_id(workspace, term->scope, 1);
    scope->info = parent == IDX_UNKNOWN ? 0 : IDX_DECL_SET | parent;
}

/* Resolve a writer target through the index. Devices, Methods and
   Externals stop the search and an Alias redirects it. Other named
   objects are not indexed and do not stop it, so a write may be
   reported where the namespace would not reach a field. */
static int ident_writer_object(struct ident_workspace *workspace, struct ident_path *path, struct ident_writes *writes,
                               u32 *info, unsigned *object, struct ident_up *up)
{
    const struct ident_index_entry *e = NULL;
    unsigned id = ident_up_id(workspace, path, up);
    u32 kind = 0;
    if (id && id != IDX_UNKNOWN) {
        kind = ident_index_entry(workspace, id)->info & (IDX_METHOD | IDX_NODE);
        e = ident_decl(workspace, id, IDX_DECL_ROUTE, 0);
        if (e && (e->info & IDX_DECL_SET) && (e->info & IDX_DECL_ALIAS)) {
            /* An Alias and another declaration of one path. */
            if (kind) writes->cut = 1;
            *info = kind ? 0 : e->info;
            *object = id;
            return 1;
        }
        if (kind || (e && (e->info & IDX_DECL_SET))) {
            *info = 0;
            return 1;
        }
    }
    if (ident_scan.full || ident_scan.decl_cut) writes->cut = 1;
    return 0;
}

/* Parse the source of an indexed Alias in its declaring scope. */
static int ident_alias_source(struct ident_workspace *workspace, unsigned object, const u8 *op,
                              struct ident_path *scope, struct ident_path *source, int *upward)
{
    const struct ident_index_entry *e = ident_decl(workspace, object, IDX_DECL_SCOPE, 0);
    int table = ident_table_of(op);
    if (!e || !(e->info & IDX_DECL_SET) || table == acpi_naml) return 0;
    ident_index_path(workspace, scope, e->info & IDX_ID);
    return ident_name(op + 1, acpi_aml_tab[table] + acpi_aml_len[table], scope, source, upward) &&
           source->count;
}

static void ident_writer_alias(struct ident_workspace *workspace, struct ident_path *target, int upward, struct ident_writes *writes)
{
    struct ident_path source;
    const u8 **seen = ident_scan.alias_seen;
    const u8 *op;
    unsigned slot = 0, count = 0, i, object;
    int field;
    u32 info;
    struct ident_up up;

    up.depth = ~0U;
    for (;;) {
        field = ident_field(*(const u32 *)ident_segment(workspace, target, ident_depth(target) - 1));
        if (ident_write_field(workspace, target, field, writes)) return;
        if (ident_writer_object(workspace, target, writes, &info, &object, &up)) {
            if (!(info & IDX_DECL_ALIAS)) return;
            op = ident_decl_op(info);
            for (i = 0; i < count; i++)
                if (seen[i] == op) goto cut;
            if (count == IDENT_ALIAS_LIMIT) goto cut;
            seen[count++] = op;
            if (!ident_alias_source(workspace, object, op, &ident_scan.alias_scope[slot],
                                    &source, &upward)) goto cut;
            if (!ident_visit(workspace)) goto cut;
            target = &source;
            up.depth = ~0U;
            slot ^= 1;
        } else {
            if (!upward || !target->inherited) return;
            target->inherited--;
        }
    }
cut:
    ident_write_cut(writes);
}

static const u8 *ident_legacy_end(const u8 *body, const u8 *end)
{
    const u8 *p;
    for (p = body; end - p >= 2; p++)
        if (p[0] == 0x5b && p[1] == 0x82) return p;
    return end;
}

static unsigned ident_class(struct ident_workspace *workspace, const struct ident_term *block, u8 *complete)
{
    struct ident_walk *walk = &ident_scan.code;
    struct ident_term term;
    const u8 *body = block->body, *end = block->end;
    const u8 *p;
    unsigned kind = 0, id, high, low;
    ident_walk_start(walk, body, (u32)(end - body), complete);
    walk->frames[0].path = block->path;
    walk->base_depth = block->depth + 1;
    while (ident_next(workspace, walk, &term)) {
        if (term.opcode == 0x5b82) {
            end = term.op;
            break;
        }
    }
    for (p = body; end - p >= 5; p++) {
        if (!memcmp(p, pnp0c50, 5) ||
            (end - p >= 8 && !memcmp(p, "PNP0C50", 8)) ||
            (end - p >= 9 && !memcmp(p, "ACPI0C50", 9))) return PLAT_ACPI_NODE_HIDI2C;
        if (p[0] == 0x0c && p[1] == 0x41 && p[2] == 0xd0)
            id = (p[3] << 8) | p[4];
        else if (end - p >= 8 && p[0] == 'P' && p[1] == 'N' && p[2] == 'P' &&
                 p[3] == '0' && !p[7]) {
            high = p[4] == 'F' ? 15 : p[4] - '0';
            low = p[6] >= 'A' ? p[6] - 'A' + 10 : p[6] - '0';
            if ((p[4] != 'F' && (p[4] < '0' || p[4] > '9')) ||
                p[5] < '0' || p[5] > '9' ||
                ((p[6] < '0' || p[6] > '9') && (p[6] < 'A' || p[6] > 'F')))
                continue;
            id = (high << 8) | ((p[5] - '0') << 4) | low;
        } else continue;
        if (id >= 0x0f00 && id <= 0x0f1f) kind = PLAT_ACPI_NODE_MOUSE;
        if (!kind && ((id >= 0x0300 && id <= 0x030b) ||
                      id == 0x0320 || id == 0x0343 || id == 0x0344))
            kind = PLAT_ACPI_NODE_KEYBOARD;
    }
    return kind;
}

static int ident_value(const u8 *p, const u8 *end, char *out)
{
    if (p >= end || (*p != 0x0d && *p != 0x0c)) return 0;
    if (*p == 0x0c && end - p >= 5) {
        unsigned letters = (p[1] << 8) | p[2];
        unsigned a = letters >> 10, b = letters >> 5 & 31, c = letters & 31;
        if (!a || a > 26 || !b || b > 26 || !c || c > 26) return 0;
    }
    return name_id(p, end, out);
}

struct ident_definition {
    const u8 *body, *end;
    unsigned method;
};

static void ident_values(struct acpi_ident_entry *entry,
                         const struct ident_definition *defs, unsigned writers,
                         int legacy_hid, int cut)
{
    unsigned field;
    for (field = 0; field < 3; field++) {
        const u8 *p = defs[field].body, *end = defs[field].end, *after;
        u32 value, flag = 1UL << (4 * field);
        int width;
        if (cut) continue;
        if (!p) {
            if (field == 2) {
                entry->sta = 15;
                entry->flags |= PLAT_ACPI_STA_DEFAULT;
            }
            continue;
        }
        if (!defs[field].method && (writers & (1U << field))) {
            entry->flags |= flag << 3;
            continue;
        }
        if (defs[field].method) {
            p = acpi_single_return(p, end);
            width = p ? acpi_aml_const(p, end, &value) : 0;
            if (!p || (!width && !(field < 2 && *p == 0x0d) &&
                                      !(field == 1 && *p == 0x12))) {
                entry->flags |= flag << 2;
                continue;
            }
            flag <<= 1;
        }
        if (field == 0) {
            if ((legacy_hid ? name_id(p, end, entry->hid) :
                              ident_value(p, end, entry->hid)))
                entry->flags |= flag;
        } else if (field == 1) {
            if (*p == 0x12 && (after = acpi_aml_pkg_end(p + 1, end, &width)) &&
                p + 1 + width < after) {
                unsigned left;
                p += 1 + width;
                left = *p++;
                for (; left && p < after; left--) {
                    char ignored[9];
                    char *out = entry->cid_count < 4 ? entry->cid[entry->cid_count] : ignored;
                    if (ident_value(p, after, out)) entry->cid_count++;
                    p = acpi_aml_arg(p, after, "", 0);
                    if (!p) break;
                }
                entry->flags |= flag;
            } else if (ident_value(p, end, entry->cid[0])) {
                entry->cid_count = 1;
                entry->flags |= flag;
            }
        } else if (acpi_aml_const(p, end, &value) &&
                   (*p != 0x0e || !*(const u32 *)(p + 5))) {
            entry->sta = value;
            entry->flags |= flag;
        }
    }
}

static int ident_route_name(const u8 *source, const u8 *end, const struct ident_path *scope,
                            struct ident_path *path, u8 *segments, int *upward)
{
    unsigned length, i;
    int root = *source == '\\';
    path->base = scope;
    path->inherited = root ? 0 : ident_depth(scope);
    path->segments = segments;
    path->count = 0;
    *upward = !root && *source != '^';
    if (root) source++;
    while (source < end && *source == '^') {
        if (!path->inherited) return 0;
        path->inherited--;
        source++;
    }
    while (source < end) {
        if (path->count == 255) return 0;
        for (length = 0; source + length < end && source[length] != '.'; length++) {
            if (length == 4 || !acpi_segch(source[length], !length)) return 0;
            segments[length] = source[length];
        }
        if (!length) return 0;
        for (i = length; i < 4; i++) segments[i] = '_';
        segments += 4;
        path->count++;
        source += length;
        if (source != end && ++source == end) return 0;
    }
    *upward &= path->count == 1;
    return path->count != 0;
}

struct ident_alias {
    const u8 *op;
    int table;
    unsigned object;
};

static int ident_route_lookup(struct ident_workspace *workspace, struct acpi_ident_entry *entry, struct ident_path *name,
                              int upward, struct ident_alias *alias)
{
    const struct ident_index_entry *e;
    struct ident_path path;
    unsigned id;
    int table;
    u32 offset;
    struct ident_up up;
    up.depth = ~0U;
    do {
        id = ident_up_id(workspace, name, &up);
        e = id && id != IDX_UNKNOWN ? ident_decl(workspace, id, IDX_DECL_ROUTE, 0) : NULL;
        if (e && (e->info & IDX_DECL_SET)) {
            table = (int)((e->info & IDX_DECL_LOC) >> IDX_OFFSET_BITS);
            if (e->info & IDX_DECL_ALIAS) {
                alias->op = ident_decl_op(e->info);
                alias->table = table;
                alias->object = id;
                return 1;
            }
            offset = e->info & IDX_OFFSET;
            if (entry->flags & PLAT_ACPI_CONTROLLER) {
                if (entry->controller_table != table || entry->controller_offset != offset)
                    entry->flags |= PLAT_ACPI_CONTROLLER_AMBIGUOUS;
            } else {
                entry->controller_table = table;
                entry->controller_offset = offset;
                entry->flags |= PLAT_ACPI_CONTROLLER;
                ident_index_path(workspace, &path, id);
                if (ident_render(workspace, &path, entry->controller_path))
                    entry->flags |= PLAT_ACPI_CONTROLLER_TRUNCATED;
            }
            alias->op = NULL;
            return 1;
        }
        if (!upward || !name->inherited) break;
        name->inherited--;
    } while (1);
    return 0;
}

static int ident_route_alias(struct ident_workspace *workspace, struct acpi_ident_entry *entry, struct ident_alias *alias)
{
    struct ident_path scope, source;
    int upward;
    return ident_alias_source(workspace, alias->object, alias->op, &scope, &source, &upward) &&
           ident_route_lookup(workspace, entry, &source, upward, alias);
}

static void ident_route(struct ident_workspace *workspace, struct acpi_ident_entry *entry, const struct ident_path *scope,
                        const u8 *source, const u8 *end)
{
    struct ident_path name;
    struct ident_alias alias, checkpoint;
    u8 *segments = ident_scan.route_segments;
    u32 span = 1, steps = 0;
    int upward;
    if (source == end || !ident_route_name(source, end, scope, &name, segments, &upward) ||
        !ident_route_lookup(workspace, entry, &name, upward, &alias)) goto ambiguous;
    /* Revisit encoded Alias locations so the chain needs constant storage.
       Advance the cycle checkpoint at exponentially spaced intervals. */
    checkpoint = alias;
    while (alias.op) {
        if (!ident_visit(workspace) || !ident_route_alias(workspace, entry, &alias)) goto ambiguous;
        if (alias.op == checkpoint.op && alias.table == checkpoint.table) goto ambiguous;
        if (++steps == span) {
            checkpoint = alias;
            span *= 2;
            steps = 0;
        }
    }
    return;
ambiguous:
    entry->flags |= PLAT_ACPI_CONTROLLER_AMBIGUOUS;
}

static void ident_buffer(struct ident_workspace *workspace, struct acpi_ident_entry *entry, const struct ident_path *scope,
                         const u8 *buffer, const u8 *end, struct ident_writes *writes)
{
    const u8 *p, *last, *source, *zero;
    u32 length, typed;
    int k;
    last = acpi_aml_pkg_end(buffer + 1, end, &k);
    if (!last) goto opaque;
    /* BufferSize is a TermArg. The package extent bounds the encoded
       initializer even when the size would require AML evaluation. */
    p = ident_expr(workspace, buffer + 1 + k, last, scope, writes);
    if (!p) goto opaque;
    while (p < last) {
        if (*p == 0x79) return;
        if (*p & 0x80) {
            if (last - p < 3) goto opaque;
            length = (p[1] | ((u32)p[2] << 8)) + 3;
            if (length > (u32)(last - p)) goto opaque;
            if (*p == 0x8e && length >= 6 && p[5] == 1) {
                typed = length >= 12 ? p[10] | ((u32)p[11] << 8) : 0;
                if (typed < 6 || typed + 12 >= length)
                    entry->flags |= PLAT_ACPI_CONTROLLER_AMBIGUOUS;
                else {
                    source = p + typed + 12;
                    for (zero = source; zero < p + length && *zero; zero++) ;
                    if (zero == p + length)
                        entry->flags |= PLAT_ACPI_CONTROLLER_AMBIGUOUS;
                    else ident_route(workspace, entry, scope, source, zero);
                }
            }
        } else length = 1 + (*p & 7);
        if (length > (u32)(last - p)) goto opaque;
        p += length;
    }
    return;
opaque:
    entry->flags |= PLAT_ACPI_CONTROLLER_AMBIGUOUS;
}

/* FieldList stores bit widths in PkgLength encoding. ConnectField may
   carry a Buffer with an evaluated size. */
static int ident_field_list(struct ident_workspace *workspace, const struct ident_term *term, struct ident_writes *writes)
{
    const u8 *p = term->fields, *end = term->end;
    struct ident_path name;
    unsigned i;
    int upward;
    while (p && p < end) {
        switch (*p) {
        case 1: /* AccessField */
            if (end - p < 3) return 0;
            p += 3;
            continue;
        case 2: /* ConnectField */
            if (++p == end) return 0;
            if (*p == 0x11) p = ident_expr(workspace, p, end, term->scope, writes);
            else p = ident_name(p, end, term->scope, &name, &upward);
            continue;
        case 3: /* ExtendedAccessField */
            if (end - p < 4) return 0;
            p += 4;
            continue;
        case 0: /* ReservedField */
            p++;
            break;
        default: /* NamedField */
            if (end - p < 4) return 0;
            for (i = 0; i < 4; i++)
                if (!acpi_segch(p[i], i == 0)) return 0;
            p += 4;
            break;
        }
        if (p == end || end - p <= (*p >> 6)) return 0;
        p += 1 + (*p >> 6);
    }
    return p != NULL;
}

static void ident_code(struct ident_workspace *workspace, const struct ident_term *method, struct ident_writes *writes,
                       struct acpi_ident_entry *route)
{
    struct ident_walk *walk = &ident_scan.code;
    struct ident_term term;
    ident_walk_start(walk, method->body, (u32)(method->end - method->body), writes->complete);
    walk->frames[0].path = method->path;
    walk->base_depth = method->depth + 1;
    walk->writes = writes;
    while (ident_next(workspace, walk, &term)) {
        if (route && term.opcode == 0xa4) {
            if (term.op + 1 < term.end && term.op[1] == 0x11)
                ident_buffer(workspace, route, term.scope, term.op + 1, term.end, writes);
            else route->flags |= PLAT_ACPI_CONTROLLER_AMBIGUOUS;
        }
    }
    if (walk->cut) writes->cut = 1;
    if (route && walk->cut)
        route->flags |= PLAT_ACPI_CONTROLLER_AMBIGUOUS;
}

static void ident_block(struct ident_workspace *workspace, struct acpi_ident_entry *entry, struct ident_definition *defs,
                        struct ident_writes *writes, const struct ident_path *node,
                        const struct ident_term *block)
{
    struct ident_walk *walk = &ident_scan.block;
    struct ident_term term;
    ident_walk_start(walk, block->body, (u32)(block->end - block->body), writes->complete);
    if (block->cut) {
        writes->cut = 1;
        if (entry->kind == PLAT_ACPI_NODE_HIDI2C)
            entry->flags |= PLAT_ACPI_CONTROLLER_AMBIGUOUS;
        return;
    }
    walk->frames[0].path = *node;
    walk->base_depth = block->depth + 1;
    while (ident_next(workspace, walk, &term)) {
        struct ident_path parent;
        int field;
        unsigned i;
        u32 seg;
        const u8 *operand = term.eval;
        if (ident_equal(workspace, term.scope, node)) {
            for (i = 0; i < term.operands && operand; i++)
                operand = ident_expr(workspace, operand, term.eval_end, term.scope, writes);
            if ((term.operands && !operand) ||
                (term.fields && !ident_field_list(workspace, &term, writes)) ||
                (term.cut && (!term.opcode || (term.opcode >= 0xa0 && term.opcode <= 0xa2)))) {
                ident_write_cut(writes);
                if (entry->kind == PLAT_ACPI_NODE_HIDI2C)
                    entry->flags |= PLAT_ACPI_CONTROLLER_AMBIGUOUS;
            }
        }
        if (term.opcode != 0x08 && term.opcode != 0x14) continue;
        if (!term.path.count) continue;
        parent = term.path;
        parent.count--;
        if (!ident_equal(workspace, &parent, node)) continue;
        seg = *(const u32 *)ident_segment(workspace, &term.path, ident_depth(&term.path) - 1);
        field = ident_field(seg);
        if (field >= 0 && !defs[field].body) {
            defs[field].body = term.body;
            defs[field].end = term.end;
            defs[field].method = term.opcode == 0x14;
        }
        if (term.opcode == 0x14) {
            struct acpi_ident_entry *route = seg == IDENT_CRS &&
                entry->kind == PLAT_ACPI_NODE_HIDI2C ? entry : NULL;
            if (term.cut) {
                writes->cut = 1;
                if (route) route->flags |= PLAT_ACPI_CONTROLLER_AMBIGUOUS;
            } else {
                writes->local_fields = 0;
                ident_code(workspace, &term, writes, route);
                writes->local_fields = 0;
            }
        }
        if (seg == IDENT_CRS && term.opcode == 0x08 && term.body < term.end &&
            *term.body == 0x11 && entry->kind == PLAT_ACPI_NODE_HIDI2C)
            ident_buffer(workspace, entry, term.scope, term.body, term.end, writes);
    }
}

static unsigned ident_details(struct ident_workspace *workspace, struct acpi_ident_entry *entry, const struct ident_term *device,
                              int table, unsigned scopes, int store, u8 *complete)
{
    struct ident_definition defs[3];
    struct ident_writes writes;
    struct ident_term term;
    const u8 *p, *device_end = ident_legacy_end(device->body, device->end);
    const u8 *legacy_hid = NULL;
    unsigned id, kind;
    int device_done = 0, scope_table;

    memset(entry, 0, sizeof(*entry));
    memset(defs, 0, sizeof(defs));
    writes.node = &device->path;
    writes.fields = writes.local_fields = 0;
    writes.aliases = ident_scan.aliases;
    writes.cut = 0;
    writes.complete = complete;
    entry->kind = ident_class(workspace, device, complete);
    for (id = scopes; id && entry->kind != PLAT_ACPI_NODE_HIDI2C;
         id = (ident_index_entry(workspace, id)->info >> IDX_LINK) & IDX_ID) {
        if (!ident_open_scope(workspace, id, &device->path, &term) || term.cut) continue;
        kind = ident_class(workspace, &term, complete);
        if (kind > entry->kind) entry->kind = kind;
    }
    if (!entry->kind || !store) return entry->kind;

    for (id = scopes; id; id = (ident_index_entry(workspace, id)->info >> IDX_LINK) & IDX_ID) {
        if (!ident_open_scope(workspace, id, &device->path, &term)) {
            writes.cut = 1;
            break;
        }
        scope_table = ident_table_of(term.op);
        if (!device_done && (scope_table > table || (scope_table == table && term.op > device->op))) {
            ident_block(workspace, entry, defs, &writes, &device->path, device);
            device_done = 1;
        }
        ident_block(workspace, entry, defs, &writes, &device->path, &term);
    }
    if (!device_done) ident_block(workspace, entry, defs, &writes, &device->path, device);

    for (p = device->body; device_end - p >= 6; p++) {
        if (*p == 0x08 && *(const u32 *)(p + 1) == IDENT_HID) {
            legacy_hid = p + 5;
            break;
        }
    }
    if (legacy_hid) {
        defs[0].body = legacy_hid;
        defs[0].end = device->end;
        defs[0].method = 0;
    }
    ident_values(entry, defs, writes.fields, legacy_hid != NULL, writes.cut ||
                 ident_scan.scope_cut || ident_scan.exhausted);
    if (ident_scan.exhausted) return 0;
    if (ident_scan.scope_cut && entry->kind == PLAT_ACPI_NODE_HIDI2C) {
        entry->flags &= ~(PLAT_ACPI_CONTROLLER | PLAT_ACPI_CONTROLLER_TRUNCATED);
        entry->flags |= PLAT_ACPI_CONTROLLER_AMBIGUOUS;
        entry->controller_offset = entry->controller_table = 0;
        memset(entry->controller_path, 0, sizeof(entry->controller_path));
    }
    entry->node_table = table;
    entry->node_offset = (u32)(device->op - acpi_aml_tab[table]);
    if (ident_render(workspace, &device->path, entry->path)) entry->flags |= PLAT_ACPI_PATH_TRUNCATED;
    return entry->kind;
}

static void ident_index_walk(struct ident_workspace *workspace, struct ident_walk *walk)
{
    struct ident_term term;
    unsigned id, scope, last;
    u32 *info;
    while (ident_next(workspace, walk, &term)) {
        if (term.opcode == 0x06) ident_scan.aliases = 1;
        if ((term.cut && term.opcode != 0x10) || !ident_depth(&term.path)) continue;
        if (term.opcode != 0x10 && term.opcode != 0x14 && term.opcode != 0x15 &&
            term.opcode != 0x06 && (term.opcode < 0x5b82 || term.opcode > 0x5b85))
            continue;
        if (term.opcode == 0x14 || term.opcode == 0x15) {
            last = ident_method_bucket(workspace, &term.path);
            ident_scan.method_names[last / 8] |= 1U << (last % 8);
        }
        id = ident_path_id(workspace, &term.path, 1);
        if (id == IDX_UNKNOWN) {
            if (term.opcode == 0x10) ident_scan.scope_cut = 1;
            else if (term.opcode == 0x06 || term.opcode == 0x5b82) ident_scan.decl_cut = 1;
            continue;
        }
        if (term.opcode == 0x06 || term.opcode == 0x5b82)
            ident_declare(workspace, &term, id, IDX_DECL_ROUTE);
        info = &ident_index_entry(workspace, id)->info;
        if (term.opcode == 0x06) continue;
        if (term.opcode == 0x10) {
            scope = ident_scope_slot(workspace, term.op, 1);
            if (scope == IDX_UNKNOWN) ident_scan.scope_cut = 1;
            else ident_link_scope(workspace, scope, id, term.depth);
        } else if (term.opcode >= 0x5b82) *info |= IDX_NODE;
        else if (!(*info & (IDX_METHOD | IDX_NODE))) {
            if ((*info >> IDX_HEAD) & IDX_ID) {
                ident_scan.scope_cut = 1;
                *ident_scan.complete = 0;
            } else *info |= IDX_METHOD | ((u32)term.args << IDX_ARGS);
        }
    }
}

static void ident_index_scopes(struct ident_workspace *workspace, u8 *complete)
{
    struct ident_walk *walk = &ident_scan.top;
    struct ident_index_entry *e;
    struct ident_path parent, path;
    const u8 *op, *end, *body;
    unsigned id, depth, scope;
    int table, width, upward;
    while (ident_scan.pending && !ident_scan.exhausted) {
        scope = ident_scan.pending;
        e = ident_index_entry(workspace, scope);
        ident_scan.pending = (e->info >> IDX_LINK) & IDX_ID;
        if (!ident_scan.pending) ident_scan.tail = 0;
        depth = ident_scope_depth(e);
        ident_index_path(workspace, &parent, e->info & IDX_ID);
        ident_scope_set(e, 0, IDX_NO_DEPTH, 0);
        if (ident_scan.full) {
            ident_scan.scope_cut = 1;
            continue;
        }
        op = ident_scope_op(e);
        table = ident_scope_table(e);
        end = acpi_aml_pkg_end(op + 1, acpi_aml_tab[table] + acpi_aml_len[table], &width);
        if (!end) continue;
        body = ident_name(op + 1 + width, end, &parent, &path, &upward);
        if (!body) continue;
        id = ident_resolve_scope(workspace, &path);
        if (id == IDX_UNKNOWN) {
            ident_scan.scope_cut = 1;
            continue;
        }
        ident_link_scope(workspace, scope, id, depth);
        if (ident_scope_depth(e) == IDX_NO_DEPTH) continue;
        if (depth >= IDENT_CONTAINERS) {
            *complete = 0;
            continue;
        }
        ident_walk_start(walk, body, (u32)(end - body), complete);
        ident_index_path(workspace, &walk->frames[0].path, id);
        walk->base_depth = depth + 1;
        ident_index_walk(workspace, walk);
        if (walk->cut) ident_scan.decl_cut = 1;
    }
}

void acpi_ident_collect(struct acpi_ident_entry *entries, u16 *total, u8 *complete,
                        const struct acpi_ident_node *candidates, unsigned count, void *scratch)
{
    struct ident_workspace *workspace;
    struct ident_walk *walk;
    struct ident_term term;
    struct ident_writes validation;
    unsigned i, slot, id;
    u32 info;
    int table;
    *total = 0;
    *complete = 0;
    memset(entries, 0, (ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES) * sizeof(*entries));
    if (!scratch) return;
    aml_load();
    *complete = !(root_xsdt & 2);
    memset(scratch, 0, ACPI_IDENT_INDEX_BYTES);
    workspace = (struct ident_workspace *)((u8 *)scratch + ACPI_IDENT_INDEX_BYTES);
    memset(workspace, 0, sizeof(*workspace));
    walk = &ident_scan.top;
    ident_scan.entries = scratch;
    ident_scan.complete = complete;
    ident_scan.remaining = 65536UL;
    for (table = 0; table < acpi_naml; table++) {
        u32 len = acpi_aml_len[table];
        if (len > (0xffffffffUL - ident_scan.remaining) / 4)
            ident_scan.remaining = 0xffffffffUL;
        else ident_scan.remaining += 4 * len;
    }
    ident_scan.building = 1;
    for (table = 0; table < acpi_naml && !ident_scan.exhausted; table++) {
        ident_walk_start(walk, acpi_aml_tab[table], acpi_aml_len[table], complete);
        ident_index_walk(workspace, walk);
        if (walk->cut) ident_scan.decl_cut = 1;
    }
    ident_index_scopes(workspace, complete);
    ident_scan.building = 0;

    /* Validate bodies even for Methods outside the retained input nodes. */
    memset(&validation, 0, sizeof(validation));
    validation.complete = complete;
    for (table = 0; table < acpi_naml && !ident_scan.exhausted; table++) {
        ident_walk_start(walk, acpi_aml_tab[table], acpi_aml_len[table], complete);
        walk->scan_methods = 1;
        walk->writes = &validation;
        while (ident_next(workspace, walk, &term)) ;
    }
    for (table = 0; table < acpi_naml && !ident_scan.exhausted; table++) {
        ident_walk_start(walk, acpi_aml_tab[table], acpi_aml_len[table], complete);
        while (ident_next(workspace, walk, &term)) {
            if (term.opcode != 0x5b82 || term.cut) continue;
            slot = *total;
            if (slot >= ACPI_IDENT_NODES) {
                slot = ACPI_IDENT_NONE;
                for (i = 0; i < count; i++) {
                    if (candidates[i].table == table &&
                        candidates[i].offset == (u32)(term.op - acpi_aml_tab[table])) {
                        slot = ACPI_IDENT_NODES + i;
                        break;
                    }
                }
            }
            id = ident_path_id(workspace, &term.path, 0);
            info = id == IDX_UNKNOWN ? 0 : ident_index_entry(workspace, id)->info;
            if (info & IDX_METHOD) info = 0;
            if (ident_details(workspace, &ident_scan.temp, &term, table, (info >> IDX_HEAD) & IDX_ID,
                              slot != ACPI_IDENT_NONE, complete) && !ident_scan.exhausted) {
                if (*total != 0xffff) (*total)++;
                if (slot != ACPI_IDENT_NONE) entries[slot] = ident_scan.temp;
            }
        }
    }
    if (*total > ACPI_IDENT_NODES) *complete = 0;
#ifdef IDENT_TEST_STATS
    IDENT_TEST_STATS(workspace);
#endif
}
