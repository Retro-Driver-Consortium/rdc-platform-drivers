/* Internal AML helpers shared by the ACPI and GPIO resource readers. */
#ifndef ACPI_INT_H
#define ACPI_INT_H

struct span { const u8 *b, *e; };

/* Namespace terms are visited only at TermList boundaries. Methods and
   other opaque packages advance the cursor without exposing their bytes.
   The walkers use static scratch state and are not re-entrant. Call them
   only from serialized task or event context. */
#define AML_PATH_SIZE 64

/* A term the walker could not parse inside a Device or Scope: the bytes from
   it to the end of that package (body .. end) were skipped, and the callers
   search them conservatively. */
#define AML_SKIPPED 0xFFFF

struct aml_frame {
    const u8 *end, *resume;
    int else_ok;            /* the immediately preceding If had a parsed predicate */
    const u8 *branch;       /* innermost parsed If or Else */
    int uncertain;          /* the frame's path may not be where ACPI puts it */
    char path[AML_PATH_SIZE];
};

struct aml_walk {
    const u8 *next, *start;
    int depth, discovery;
    const char *trusted_scope;
    struct aml_frame frame[17];
};

struct aml_term {
    int op, nargs;
    const u8 *branch;
    int uncertain;          /* inside, or itself, a Scope whose path is a guess */
    const u8 *body, *end;
    char path[AML_PATH_SIZE];
};

struct aml_props {
    char hid[9];
    u32 adr, base, len, bbn, segment;
    int fixed, have_adr, have_crs, have_bbn, have_segment, valid;
};

#include "platpublish.h"

#include "../acpiident/acpi_ident_types.h"

#if PLAT_ACPI_IDENT_ENABLED
int acpi_hid_i2c_discover_ident(struct acpi_hidi2c *, int, u32 (*)[4],
                              struct acpi_ident_node *);
void acpi_ident_collect(struct acpi_ident_entry *, u16 *, u8 *,
                        const struct acpi_ident_node *, unsigned, void *);
#endif

extern const u8 *acpi_aml_tab[AML_TABLE_MAX];
extern u32 acpi_aml_len[AML_TABLE_MAX];
extern int acpi_naml;
extern struct aml_walk acpi_device_walk;
extern struct aml_term acpi_device_term;

/* Optional visitor for consumers that read additional namespace properties. */
typedef void (*acpi_aml_visit)(const struct aml_walk *w, const struct aml_term *term,
                               const char *path, void *context);

int acpi_aml_holds(const u8 *b, const u8 *e, const char *what, int n);
int acpi_aml_opaque(const struct aml_term *term);
int acpi_aml_u32(const struct aml_term *term, u32 *v);
int acpi_aml_const(const u8 *p, const u8 *end, u32 *v);
int acpi_segch(u8 c, int first);
const u8 *acpi_aml_pkg_end(const u8 *pkg, const u8 *end, int *k);
const u8 *acpi_aml_path(const u8 *p, const u8 *end, const char *scope, char *path);
const u8 *acpi_aml_arg(const u8 *p, const u8 *end, const char *scope, int simple);
void acpi_aml_walk_init(struct aml_walk *w, const u8 *p, u32 len);
/* With a reject check, require a unique, unconditional Name or Method. */
typedef int (*acpi_aml_reject)(const struct aml_term *term, const char *path);
int acpi_aml_lookup(const char *path, int upward, const char *scope, int method,
                    acpi_aml_reject reject);
const u8 *acpi_aml_target(const u8 *p, const u8 *end, const char *scope);
int acpi_aml_next(struct aml_walk *w, struct aml_term *term);
const char *acpi_aml_last_seg(const char *path);
int acpi_aml_child(const char *path, const char *parent);
int acpi_unique_device(const char *path, struct span *sp, int max, int *scope_hid, const u8 *branch);
int acpi_read_namespace_props(const char *path, struct aml_props *v, int bridge,
                                acpi_aml_visit visit, void *context);

#endif
