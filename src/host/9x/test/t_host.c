/* t_host.c - host tests, built and run on the build machine (wcl386 -bt=nt).
   hidmouse.c against a mouse (wheel and AC Pan), a touch screen, a pen and a touch screen
   with a mouse collection report descriptor; the option parser hostopt.c. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include "core.h"
#include "usb.h"
#include "hostopt.h"

/* ---- the core services, stubbed for the host test (memset and strncmp come from the
   library, whose 4-byte size parameters match core.h's u32) ---- */
struct wincb *cb;
static struct wincb cbstorage;
u32 dbg_level;

void *kmalloc(u32 size)
{
    void *p = malloc(size);
    if (p) memset(p, 0, size);
    return p;
}

void kfree(void *p)
{
    free(p);
}

void kprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

static int last_abs, last_x, last_y, last_dz, last_dw, last_buttons, pointer_calls;

void plat_mouse(int dx, int dy, int dz, int dw, int buttons)
{
    pointer_calls++;
    last_abs = 0;
    last_x = dx; last_y = dy; last_dz = dz; last_dw = dw; last_buttons = buttons;
}

void plat_mouse_abs(int x, int y, int dz, int dw, int buttons)
{
    pointer_calls++;
    last_abs = 1;
    last_x = x; last_y = y; last_dz = dz; last_dw = dw; last_buttons = buttons;
}

#include "../core/hidmouse.c"
#include "../core/hostopt.c"

#define PLAT_DOS_CORE
#define hostopt_parse dos_hostopt_parse
#define opt_eq dos_opt_eq
#include "../core/hostopt.c"
#undef opt_eq
#undef hostopt_parse
#undef PLAT_DOS_CORE

static int fails, checks;

static void check(int ok, const char *what)
{
    checks++;
    if (ok) return;
    printf("FAIL: %s\n", what);
    fails++;
}

static void mouse_fields(int abs, int x, int y, int dz, int dw, int buttons, const char *dev)
{
    char what[64];
    sprintf(what, "%s: absolute flag", dev);
    check(last_abs == abs, what);
    sprintf(what, "%s: x", dev);
    check(last_x == x, what);
    sprintf(what, "%s: y", dev);
    check(last_y == y, what);
    sprintf(what, "%s: wheel (dz)", dev);
    check(last_dz == dz, what);
    sprintf(what, "%s: pan (dw)", dev);
    check(last_dw == dw, what);
    sprintf(what, "%s: buttons", dev);
    check(last_buttons == buttons, what);
}

/* The multi-input touch screen of the HID over I2C model (rdc-winhid qemu-models, i2c_hid_dev.c
   MT_SCREEN with one finger): a touch screen collection on id 1 (Contact Count Maximum feature
   on id 2), a Device Configuration collection with the Input Mode feature on id 3, and a mouse
   collection on id 4. In input mode 0, before a host writes Input Mode, the device sends only
   its id-4 mouse reports. */
#define MT_SIZE_CM 0x65, 0x11, 0x55, 0x0e
#define MT_XY(max_hi) \
    0x05, 0x01, 0x15, 0x00, 0x26, 0xff, max_hi, 0x75, 0x10, 0x95, 0x01, \
    0xa4, MT_SIZE_CM, 0x35, 0, 0x46, 0xb8, 0x0b, 0x09, 0x30, 0x81, 0x02, \
    0x46, 0x08, 0x07, 0x09, 0x31, 0x81, 0x02, 0xb4
#define MT_FINGER(max_hi) \
    0x05, 0x0d, 0x09, 0x22, 0xa1, 0x02, \
    0x15, 0x00, 0x25, 0x01, 0x09, 0x42, 0x09, 0x47, 0x75, 0x01, 0x95, 0x02, 0x81, 0x02, \
    0x95, 0x06, 0x81, 0x03, \
    0x26, 0xff, 0x00, 0x09, 0x51, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, \
    MT_XY(max_hi), 0xc0
#define MT_TOUCH(id) \
    0x05, 0x0d, 0x09, 0x04, 0xa1, 0x01, 0x85, id, \
    MT_FINGER(0x0f), \
    0x05, 0x0d, 0xa4, 0x55, 0x0c, 0x66, 0x01, 0x10, \
    0x27, 0xff, 0xff, 0x00, 0x00, 0x09, 0x56, 0x75, 0x10, 0x95, 0x01, 0x81, 0x02, 0xb4, \
    0x25, 0x05, 0x09, 0x54, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, \
    0x85, 0x02, 0x09, 0x55, 0xb1, 0x02, 0xc0
#define MT_CONFIG \
    0x09, 0x0e, 0xa1, 0x01, 0x85, 0x03, 0x09, 0x22, 0xa1, 0x02, \
    0x25, 0x02, 0x09, 0x52, 0xb1, 0x02, 0xc0, 0xc0
#define MT_MOUSE_APP 0x05, 0x01, 0x09, 0x02, 0xa1, 0x01
#define MT_MOUSE_BODY \
    0x09, 0x01, 0xa1, 0x00, \
    0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03, 0x81, 0x02, \
    0x75, 0x05, 0x95, 0x01, 0x81, 0x03, \
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x02, 0x81, 0x06, \
    0xc0, 0xc0
#define MT_MOUSE(id) MT_MOUSE_APP, 0x85, id, MT_MOUSE_BODY

/* one report into h; checks the number of pointer calls it made */
static void one_report(struct hiddev *h, const u8 *r, u32 len, int calls, const char *what)
{
    char line[96];
    pointer_calls = 0;
    hid_mouse_input(h, r, len);
    sprintf(line, "%s: %d pointer call(s)", what, calls);
    check(pointer_calls == calls, line);
}

struct sink_report {
    int calls, kind, x, y;
};

static void record_sink(void *ctx, int kind, int x, int y, int dz, int dw, int buttons)
{
    struct sink_report *report = ctx;
    (void)dz; (void)dw; (void)buttons;
    report->calls++;
    report->kind = kind;
    report->x = x; report->y = y;
}

/* A touch screen that also has a mouse collection: hidmouse.c serves the collection whose
   report id the device sends (its id-4 mouse reports in input mode 0, its id-1 touch reports
   once in touch mode); a report on any other id makes no pointer call. Two collections the
   report id cannot tell apart are not served side by side: the first declared one is served. */
static void check_two_collections(void)
{
    static const u8 mt_rd[] = { MT_TOUCH(0x01), MT_CONFIG, MT_MOUSE(0x04) };
    static const u8 mt_mouse_first_rd[] = { MT_MOUSE(0x04), 0x05, 0x0d, MT_CONFIG, MT_TOUCH(0x01) };
    /* the touch screen and the mouse collections both on id 1 */
    static const u8 mt_same_id_rd[] = { MT_TOUCH(0x01), MT_MOUSE(0x01) };
    /* a touch screen collection without a report id before a mouse collection on id 4 */
    static const u8 mt_no_id_rd[] = {
        0x05, 0x0d, 0x09, 0x04, 0xa1, 0x01, MT_FINGER(0x0f), 0xc0, MT_MOUSE(0x04)
    };
    /* Pop restores report id 0 before the mouse collection. */
    static const u8 mouse_no_id_rd[] = { 0xa4, MT_TOUCH(0x01), 0xb4, MT_MOUSE_APP, MT_MOUSE_BODY };
    /* a touch screen collection whose X is on id 1 and Y on id 5, then the mouse on id 4 */
    static const u8 mt_split_rd[] = {
        0x05, 0x0d, 0x09, 0x04, 0xa1, 0x01, 0x85, 0x01,
        0x09, 0x42, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02,
        0x75, 0x07, 0x95, 0x01, 0x81, 0x01,
        0x05, 0x01, 0x26, 0xff, 0x0f, 0x75, 0x10, 0x95, 0x01, 0x09, 0x30, 0x81, 0x02,
        0x85, 0x05, 0x09, 0x31, 0x81, 0x02,
        0xc0,
        MT_MOUSE(0x04)
    };
    /* input mode 0: the mouse collection, button 1, X +5, Y -5 */
    static const u8 mouse4[] = { 0x04, 0x01, 0x05, 0xfb };
    /* touch mode: tip switch and in range, contact 0, X 0800h, Y 0800h, scan time, one contact */
    static const u8 touch1[] = { 0x01, 0x03, 0x00, 0x00, 0x08, 0x00, 0x08, 0x10, 0x00, 0x01 };
    /* a touch report on id 1 when the touch screen and the mouse collections both declare id 1 */
    static const u8 same1[] = { 0x01, 0x03, 0x00, 0x00, 0x08, 0x00, 0x08, 0x10, 0x00, 0x01 };
    /* the Input Mode feature id, the Contact Count Maximum feature id, an undeclared id */
    static const u8 id3[] = { 0x03, 0x01, 0x05, 0xfb };
    static const u8 id2[] = { 0x02, 0x01, 0x05, 0xfb };
    static const u8 id9[] = { 0x09, 0x01, 0x05, 0xfb, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
    static const u8 nobyte[] = { 0x04 };
    static const u8 mouse_same_id_rd[] = { MT_MOUSE(0x01), MT_TOUCH(0x01) };
    static const u8 extra_pen_rd[] = {
        MT_TOUCH(0x01),
        0x05, 0x0d, 0x09, 0x02, 0xa1, 0x01, 0x85, 0x05,
        0x09, 0x42, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02,
        0x75, 0x07, 0x81, 0x03,
        MT_XY(0x0f), 0xc0,
        MT_MOUSE(0x04)
    };
    static const u8 unsigned_motion_rd[] = {
        0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x85, 0x04,
        0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x03,
        0x09, 0x30, 0x09, 0x31, 0x09, 0x38, 0x81, 0x06, 0xc0
    };
    static const u8 nested_digitizer_rd[] = {
        0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x85, 0x01,
        0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x02,
        0x09, 0x30, 0x09, 0x31, 0x81, 0x06,
        0x05, 0x0d, 0x09, 0x01, 0xa1, 0x01,
        0x09, 0x42, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02,
        0xc0, 0xc0
    };
    static const u8 short_long_item_rd[] = { MT_MOUSE(0x04), 0xfe, 0x04, 0x00, 0x00 };
    static const u8 trailing_pop_rd[] = { MT_MOUSE(0x04), 0xb4, MT_TOUCH(0x01) };
    static const u8 trailing_push_rd[] = {
        MT_MOUSE(0x04), 0xa4, 0xa4, 0xa4, 0xa4, 0xa4, 0xa4, 0xa4, 0xa4, 0xa4,
        MT_TOUCH(0x01)
    };
    static const u8 short_touch_rd[] = {
        MT_MOUSE(0x04), 0x05, 0x0d, 0x09, 0x04, 0xa1, 0x01, 0x85, 0x01, MT_FINGER(0x0f)
    };
    static const u8 unmatched_end_rd[] = {
        MT_MOUSE(0x04), 0xc0,
        0x05, 0x0d, 0x09, 0x04, 0xa1, 0x01, 0x85, 0x01, MT_FINGER(0x0f)
    };
    /* The vendor collection lets a walk at depth -1 reach the touch fields. */
    static const u8 unmatched_wrapped_rd[] = {
        MT_MOUSE(0x04), 0xc0,
        0x06, 0x00, 0xff, 0x09, 0x01, 0xa1, 0x01, MT_TOUCH(0x01), 0xc0
    };
    static const u8 huge_count_rd[] = {
        MT_MOUSE(0x04), 0x05, 0x01, 0x09, 0x04, 0xa1, 0x01,
        0x75, 0x08, 0x97, 0xff, 0xff, 0xff, 0x7f, 0x81, 0x02, 0xc0
    };
    static const u8 oversized_input_rd[] = {
        MT_MOUSE(0x04), 0x05, 0x01, 0x09, 0x04, 0xa1, 0x01,
        0x75, 0x08, 0x96, 0x00, 0x10, 0x81, 0x03, 0xc0, MT_TOUCH(0x01)
    };
    static const u8 input_after_boundary_rd[] = {
        MT_MOUSE(0x04), 0x05, 0x01, 0x09, 0x04, 0xa1, 0x01, 0x85, 0x05,
        0x75, 0x08, 0x96, 0x00, 0x10, 0x81, 0x03,
        0x95, 0x01, 0x81, 0x03, 0xc0, MT_TOUCH(0x01)
    };
    static const u8 shared_prefix_rd[] = {
        MT_TOUCH(0x01),
        0x05, 0x01, 0x09, 0x04, 0xa1, 0x01, 0x85, 0x04,
        0x09, 0x30, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, 0xc0,
        MT_MOUSE(0x04)
    };
    static const u8 wrapped_mouse_rd[] = {
        0x06, 0x00, 0xff, 0x09, 0x01, 0xa1, 0x01, MT_MOUSE(0x04), 0xc0, MT_TOUCH(0x01)
    };
    static const u8 prefixed_mouse4[] = { 0x04, 0xaa, 0x01, 0x05, 0xfb };
    static const u8 mouse1[] = { 0x01, 0x01, 0x05, 0xfb };
    static const u8 pen5[] = { 0x05, 0x01, 0x00, 0x08, 0x00, 0x08 };
    static const u8 unsigned_motion[] = { 0x04, 0xfb, 0x05, 0xff };
    static const u8 unsigned_negative_motion[] = { 0x04, 0xfb, 0xfb, 0xff };
    static const u8 nested_tip[] = { 0x01, 0xfb, 0x05, 0x01 };
    struct hiddev *h;

    h = hid_mouse_new(mt_rd, (int)sizeof(mt_rd));
    check(h != NULL, "touch screen with a mouse collection: hid_mouse_new");
    if (h) {
        one_report(h, mouse4, sizeof(mouse4), 1, "id-4 mouse report");
        mouse_fields(0, 5, -5, 0, 0, 0x01, "id-4 mouse report");
        one_report(h, touch1, sizeof(touch1), 1, "id-1 touch report");
        mouse_fields(1, 32775, 32775, 0, 0, 0x01, "id-1 touch report");
        one_report(h, mouse4, sizeof(mouse4), 1, "id-4 mouse report after a touch report");
        mouse_fields(0, 5, -5, 0, 0, 0x01, "id-4 mouse report after a touch report");
        one_report(h, id3, sizeof(id3), 0, "id-3 Input Mode feature id");
        one_report(h, id2, sizeof(id2), 0, "id-2 Contact Count Maximum feature id");
        one_report(h, id9, sizeof(id9), 0, "undeclared id 9");
        one_report(h, nobyte, 0, 0, "empty report");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(mt_mouse_first_rd, (int)sizeof(mt_mouse_first_rd));
    check(h != NULL, "mouse collection before the touch screen: hid_mouse_new");
    if (h) {
        one_report(h, touch1, sizeof(touch1), 1, "mouse first, id-1 touch report");
        mouse_fields(1, 32775, 32775, 0, 0, 0x01, "mouse first, id-1 touch report");
        one_report(h, mouse4, sizeof(mouse4), 1, "mouse first, id-4 mouse report");
        mouse_fields(0, 5, -5, 0, 0, 0x01, "mouse first, id-4 mouse report");
        one_report(h, id3, sizeof(id3), 0, "mouse first, id 3");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(mt_same_id_rd, (int)sizeof(mt_same_id_rd));
    check(h != NULL, "touch screen and mouse on one id: hid_mouse_new");
    if (h) {
        one_report(h, same1, sizeof(same1), 1, "one id, report read by the first collection");
        mouse_fields(1, 32775, 32775, 0, 0, 0x01, "one id, report read by the first collection");
        one_report(h, mouse4, sizeof(mouse4), 0, "one id, id-4 report");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(mt_no_id_rd, (int)sizeof(mt_no_id_rd));
    check(h != NULL, "touch screen without an id before a mouse on id 4: hid_mouse_new");
    if (h) {
        /* without ids the first collection reads every report, from its first byte */
        static const u8 noid[] = { 0x03, 0x00, 0x00, 0x08, 0x00, 0x08 };
        one_report(h, noid, sizeof(noid), 1, "no id, touch report");
        mouse_fields(1, 32775, 32775, 0, 0, 0x01, "no id, touch report");
        one_report(h, mouse4, sizeof(mouse4), 1, "no id, an id-4 report is read as a touch report");
        check(last_abs == 1, "no id, an id-4 report is not served by the mouse collection");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(mouse_no_id_rd, (int)sizeof(mouse_no_id_rd));
    check(h != NULL, "touch screen before a mouse without an id: hid_mouse_new");
    if (h) {
        static const u8 id0[] = { 0x00, 0x01, 0x05, 0xfb };
        one_report(h, id0, sizeof(id0), 0, "second layout without an id, id-0 report");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(mt_split_rd, (int)sizeof(mt_split_rd));
    check(h != NULL, "touch screen with X and Y on two ids, then a mouse: hid_mouse_new");
    if (h) {
        static const u8 split1[] = { 0x01, 0x01, 0x00, 0x08 };
        static const u8 split5[] = { 0x05, 0x00, 0x08 };
        one_report(h, mouse4, sizeof(mouse4), 1, "split ids, id-4 mouse report");
        mouse_fields(0, 5, -5, 0, 0, 0x01, "split ids, id-4 mouse report");
        one_report(h, split1, sizeof(split1), 0, "split ids, id-1 report");
        one_report(h, split5, sizeof(split5), 0, "split ids, id-5 report");
        hid_mouse_free(h);
    }

    /* the old latch on the first collection (id 1) served no report of the mode-0 device;
       the mouse collection alone still parses as it did */
    {
        static const u8 mouse_only_rd[] = { MT_MOUSE(0x04) };
        h = hid_mouse_new(mouse_only_rd, (int)sizeof(mouse_only_rd));
        check(h != NULL, "mouse collection alone: hid_mouse_new");
        if (h) {
            one_report(h, mouse4, sizeof(mouse4), 1, "mouse alone, id-4 report");
            one_report(h, touch1, sizeof(touch1), 0, "mouse alone, id-1 report");
            hid_mouse_free(h);
        }
    }

    h = hid_mouse_new(mouse_same_id_rd, (int)sizeof(mouse_same_id_rd));
    check(h != NULL, "mouse first on a shared id: hid_mouse_new");
    if (h) {
        one_report(h, mouse1, sizeof(mouse1), 1, "mouse first on a shared id");
        mouse_fields(0, 5, -5, 0, 0, 1, "mouse first on a shared id");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(extra_pen_rd, (int)sizeof(extra_pen_rd));
    check(h != NULL, "second digitizer: hid_mouse_new");
    if (h) {
        one_report(h, pen5, sizeof(pen5), 0, "second digitizer, id-5 pen report");
        one_report(h, touch1, sizeof(touch1), 1, "second digitizer, id-1 touch report");
        mouse_fields(1, 32775, 32775, 0, 0, 1, "second digitizer, touch");
        one_report(h, mouse4, sizeof(mouse4), 1, "second digitizer, id-4 mouse report");
        mouse_fields(0, 5, -5, 0, 0, 1, "second digitizer, mouse");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(unsigned_motion_rd, (int)sizeof(unsigned_motion_rd));
    check(h != NULL, "zero minimum motion: hid_mouse_new");
    if (h) {
        one_report(h, unsigned_motion, sizeof(unsigned_motion), 1, "zero minimum motion");
        mouse_fields(0, -5, 5, -1, 0, 0, "zero minimum motion");
        one_report(h, unsigned_negative_motion, sizeof(unsigned_negative_motion), 1,
                   "zero minimum motion, negative Y");
        mouse_fields(0, -5, -5, -1, 0, 0, "zero minimum motion, negative Y");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(mt_rd, (int)sizeof(mt_rd));
    check(h != NULL, "two layouts with a sink: hid_mouse_new");
    if (h) {
        static const u8 sink_touch1[] = { 0x01, 0x03, 0x00, 0x00, 0x04, 0x00, 0x08, 0x10, 0x00, 0x01 };
        struct sink_report report = {0, -1, 0, 0};
        hid_mouse_set_sink(h, record_sink, &report);
        one_report(h, mouse4, sizeof(mouse4), 0, "sink, id-4 mouse report");
        check(report.calls == 1 && report.kind == 0, "sink receives relative id-4 report");
        check(report.x == 5 && report.y == -5, "sink receives id-4 relative coordinates");
        one_report(h, sink_touch1, sizeof(sink_touch1), 0, "sink, id-1 touch report");
        check(report.calls == 2 && report.kind == 1, "sink receives absolute id-1 report");
        check(report.x == 16387 && report.y == 32775, "sink receives normalized id-1 coordinates");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(nested_digitizer_rd, (int)sizeof(nested_digitizer_rd));
    check(h != NULL, "nested digitizer: hid_mouse_new");
    if (h) {
        one_report(h, nested_tip, sizeof(nested_tip), 1, "nested digitizer tip switch");
        mouse_fields(0, -5, 5, 0, 0, 1, "nested digitizer tip switch");
        hid_mouse_free(h);
    }

    /* Without the length check the walk also ends, via undefined pointer arithmetic. */
    h = hid_mouse_new(short_long_item_rd, (int)sizeof(short_long_item_rd));
    check(h != NULL, "truncated long item: hid_mouse_new");
    if (h) {
        one_report(h, mouse4, sizeof(mouse4), 1, "truncated long item, id-4 report");
        mouse_fields(0, 5, -5, 0, 0, 1, "truncated long item, mouse");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(trailing_pop_rd, (int)sizeof(trailing_pop_rd));
    check(h != NULL, "trailing unmatched Pop: hid_mouse_new");
    if (h) {
        one_report(h, mouse4, sizeof(mouse4), 1, "trailing unmatched Pop, id-4 report");
        one_report(h, touch1, sizeof(touch1), 0, "trailing unmatched Pop, id-1 report");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(trailing_push_rd, (int)sizeof(trailing_push_rd));
    check(h != NULL, "trailing excess Push: hid_mouse_new");
    if (h) {
        one_report(h, mouse4, sizeof(mouse4), 1, "trailing excess Push, id-4 report");
        one_report(h, touch1, sizeof(touch1), 0, "trailing excess Push, id-1 report");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(short_touch_rd, (int)sizeof(short_touch_rd));
    check(h != NULL, "unclosed second layout: hid_mouse_new");
    if (h) {
        one_report(h, touch1, sizeof(touch1), 0, "unclosed second layout, id-1 report");
        one_report(h, mouse4, sizeof(mouse4), 1, "unclosed second layout, id-4 report");
        mouse_fields(0, 5, -5, 0, 0, 1, "unclosed second layout, mouse");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(unsigned_motion_rd, (int)sizeof(unsigned_motion_rd) - 1);
    check(h != NULL, "unclosed first layout: hid_mouse_new");
    if (h) {
        one_report(h, unsigned_motion, sizeof(unsigned_motion), 1, "unclosed first layout, id-4 report");
        mouse_fields(0, -5, 5, -1, 0, 0, "unclosed first layout, mouse");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(unmatched_end_rd, (int)sizeof(unmatched_end_rd));
    check(h != NULL, "unmatched End Collection: hid_mouse_new");
    if (h) {
        one_report(h, mouse4, sizeof(mouse4), 1, "unmatched End Collection, id-4 report");
        mouse_fields(0, 5, -5, 0, 0, 1, "unmatched End Collection, mouse");
        one_report(h, touch1, sizeof(touch1), 0, "unmatched End Collection, id-1 report");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(unmatched_wrapped_rd, (int)sizeof(unmatched_wrapped_rd));
    check(h != NULL, "wrapped touch after unmatched End Collection: hid_mouse_new");
    if (h) {
        one_report(h, mouse4, sizeof(mouse4), 1, "wrapped touch after unmatched end, id-4 report");
        mouse_fields(0, 5, -5, 0, 0, 1, "wrapped touch after unmatched end, mouse");
        one_report(h, touch1, sizeof(touch1), 0, "wrapped touch after unmatched end, id-1 report");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(oversized_input_rd, (int)sizeof(oversized_input_rd));
    check(h != NULL, "oversized input offset: hid_mouse_new");
    if (h) {
        one_report(h, mouse4, sizeof(mouse4), 1, "oversized input offset, id-4 report");
        mouse_fields(0, 5, -5, 0, 0, 1, "oversized input offset, mouse");
        one_report(h, touch1, sizeof(touch1), 0, "oversized input offset, id-1 report");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(input_after_boundary_rd, (int)sizeof(input_after_boundary_rd));
    check(h != NULL, "input after boundary: hid_mouse_new");
    if (h) {
        one_report(h, mouse4, sizeof(mouse4), 1, "input after boundary, id-4 report");
        one_report(h, touch1, sizeof(touch1), 0, "input after boundary, id-1 report");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(shared_prefix_rd, (int)sizeof(shared_prefix_rd));
    check(h != NULL, "shared report prefix: hid_mouse_new");
    if (h) {
        one_report(h, prefixed_mouse4, sizeof(prefixed_mouse4), 1, "shared report prefix, id-4 report");
        mouse_fields(0, 5, -5, 0, 0, 1, "shared report prefix, mouse");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(wrapped_mouse_rd, (int)sizeof(wrapped_mouse_rd));
    check(h != NULL, "mouse inside vendor collection: hid_mouse_new");
    if (h) {
        one_report(h, mouse4, sizeof(mouse4), 1, "mouse inside vendor collection, id-4 report");
        mouse_fields(0, 5, -5, 0, 0, 1, "mouse inside vendor collection, mouse");
        one_report(h, touch1, sizeof(touch1), 1, "mouse inside vendor collection, id-1 report");
        mouse_fields(1, 32775, 32775, 0, 0, 1, "mouse inside vendor collection, touch");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(huge_count_rd, (int)sizeof(huge_count_rd));
    check(h != NULL, "oversized Report Count: hid_mouse_new");
    if (h) {
        one_report(h, mouse4, sizeof(mouse4), 1, "oversized Report Count, id-4 report");
        mouse_fields(0, 5, -5, 0, 0, 1, "oversized Report Count, mouse");
        hid_mouse_free(h);
    }
}

static void check_short_items(void)
{
    static const u8 leading_pop_rd[] = { 0xb4, MT_MOUSE(0x04) };
    static const u8 leading_push_rd[] = {
        0xa4, 0xa4, 0xa4, 0xa4, 0xa4, 0xa4, 0xa4, 0xa4, 0xa4, MT_MOUSE(0x04)
    };
    static const u8 open_pop_rd[] = { MT_MOUSE_APP, 0x85, 0x04, 0xb4, MT_MOUSE_BODY };
    static const u8 truncated_rd[] = { MT_MOUSE(0x04), 0x26, 0xff };
    static const struct {
        const u8 *descriptor;
        int size;
        const char *name;
    } mouse_cases[] = {
        { leading_pop_rd, sizeof(leading_pop_rd), "leading unmatched Pop" },
        { leading_push_rd, sizeof(leading_push_rd), "leading excess Push" },
        { open_pop_rd, sizeof(open_pop_rd), "unmatched Pop inside mouse collection" },
        { truncated_rd, sizeof(truncated_rd), "truncated short item" }
    };
    static const u8 zero_count_rd[] = {
        MT_MOUSE_APP, 0x85, 0x04,
        0x75, 0x08, 0x95, 0x00, 0x81, 0x03,
        0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7f, 0x95, 0x02, 0x81, 0x06, 0xc0
    };
    static const u8 constant_x_rd[] = {
        MT_MOUSE_APP, 0x85, 0x04,
        0x09, 0x30, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x01, 0x81, 0x03,
        0x09, 0x30, 0x09, 0x31, 0x95, 0x02, 0x81, 0x06, 0xc0
    };
    static const u8 mouse4[] = { 0x04, 0x01, 0x05, 0xfb };
    static const u8 zero_count[] = { 0x04, 0x05, 0xfb };
    static const u8 constant_x[] = { 0x04, 0x63, 0x05, 0xfb };
    struct hiddev *h;
    unsigned int i;

    for (i = 0; i < sizeof(mouse_cases) / sizeof(mouse_cases[0]); i++) {
        h = hid_mouse_new(mouse_cases[i].descriptor, mouse_cases[i].size);
        check(h != NULL, mouse_cases[i].name);
        if (h) {
            one_report(h, mouse4, sizeof(mouse4), 1, mouse_cases[i].name);
            hid_mouse_free(h);
        }
    }

    h = hid_mouse_new(zero_count_rd, (int)sizeof(zero_count_rd));
    check(h != NULL, "zero Report Count: hid_mouse_new");
    if (h) {
        one_report(h, zero_count, sizeof(zero_count), 1, "zero Report Count");
        mouse_fields(0, 5, -5, 0, 0, 0, "zero Report Count");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(constant_x_rd, (int)sizeof(constant_x_rd));
    check(h != NULL, "Constant X: hid_mouse_new");
    if (h) {
        one_report(h, constant_x, sizeof(constant_x), 1, "Constant X");
        mouse_fields(0, 5, -5, 0, 0, 0, "Constant X");
        hid_mouse_free(h);
    }
}

static void check_absolute_ranges(void)
{
    static const u8 wide_rd[] = {
        MT_MOUSE_APP, 0x15, 0x00, 0x27, 0xff, 0xff, 0x0f, 0x00,
        0x75, 0x20, 0x95, 0x02, 0x09, 0x30, 0x09, 0x31, 0x81, 0x02, 0xc0
    };
    static const u8 signed_rd[] = {
        MT_MOUSE_APP, 0x17, 0x01, 0x00, 0x00, 0x80, 0x27, 0xff, 0xff, 0xff, 0x7f,
        0x75, 0x20, 0x95, 0x02, 0x09, 0x30, 0x09, 0x31, 0x81, 0x02, 0xc0
    };
    static const u8 wide_max[]  = { 0xff, 0xff, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00 };
    static const u8 wide_half[] = { 0xff, 0xff, 0x07, 0x00, 0xff, 0xff, 0x0f, 0x00 };
    static const u8 wide_zero[] = { 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0x07, 0x00 };
    static const u8 signed_max[] = { 0xff, 0xff, 0xff, 0x7f, 0x01, 0x00, 0x00, 0x80 };
    struct hiddev *h;

    h = hid_mouse_new(wide_rd, (int)sizeof(wide_rd));
    check(h != NULL, "wide absolute range: hid_mouse_new");
    if (h) {
        /* The range and position are both shifted four bits: half is 32767/65535. */
        one_report(h, wide_max, sizeof(wide_max), 1, "wide absolute maximum");
        mouse_fields(1, 65535, 0, 0, 0, 0, "wide absolute maximum");
        one_report(h, wide_half, sizeof(wide_half), 1, "wide absolute midpoint");
        mouse_fields(1, 32767, 65535, 0, 0, 0, "wide absolute midpoint");
        one_report(h, wide_zero, sizeof(wide_zero), 1, "wide absolute zero");
        mouse_fields(1, 0, 32767, 0, 0, 0, "wide absolute zero");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(signed_rd, (int)sizeof(signed_rd));
    check(h != NULL, "wide signed absolute range: hid_mouse_new");
    if (h) {
        one_report(h, signed_max, sizeof(signed_max), 1, "wide signed absolute endpoints");
        mouse_fields(1, 65535, 0, 0, 0, 0, "wide signed absolute endpoints");
        hid_mouse_free(h);
    }
}

static void check_field_offsets(void)
{
    static const u8 boundary_rd[] = {
        0x05, 0x01, 0x09, 0x02, 0xa1, 0x01,
        0x75, 0x08, 0x96, 0xfe, 0x0f, 0x81, 0x01,
        0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x02, 0x81, 0x06,
        0xc0
    };
    u8 past_boundary_rd[sizeof(boundary_rd)];
    static u8 motion[4096];
    struct hiddev *h;

    h = hid_mouse_new(boundary_rd, (int)sizeof(boundary_rd));
    check(h != NULL, "last field starts within boundary: hid_mouse_new");
    if (h) {
        memset(motion, 0, sizeof(motion));
        motion[4094] = 0x05; motion[4095] = 0xfb;
        one_report(h, motion, sizeof(motion), 1, "last field starts within boundary");
        mouse_fields(0, 5, -5, 0, 0, 0, "last field starts within boundary");
        hid_mouse_free(h);
    }

    memcpy(past_boundary_rd, boundary_rd, sizeof(boundary_rd));
    past_boundary_rd[9] = 0xff;          /* 4095 bytes of constant padding */
    h = hid_mouse_new(past_boundary_rd, (int)sizeof(past_boundary_rd));
    check(h == NULL, "last field starts past boundary: hid_mouse_new");
    hid_mouse_free(h);
}

static void check_dos_option_handoff(void)
{
    static const struct {
        const char *token;
        u32 opts;
        u16 opts2;
    } cases[] = {
        {"/NOSMB", 0, OPT2_NOSMB},
        {"/NOTP", 0, OPT2_NOTP},
        {"/NOPS2", 0, OPT2_NOPS2},
        {"/NOKBC", OPT_NOKBC, 0}
    };
    unsigned i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        u32 opts;
        u16 opts2;

        cb->opts = cb->opts2 = 0;
        hostopt_parse(cases[i].token);
        opts = cb->opts;
        opts2 = cb->opts2;
        check(opts == cases[i].opts && opts2 == cases[i].opts2, cases[i].token);

        cb->opts = cb->opts2 = 0;
        dos_hostopt_parse(cases[i].token);
        check(cb->opts == opts && cb->opts2 == opts2, cases[i].token);
    }
}

static void check_dos_nokbc(void)
{
    static const struct {
        const char *tail;
        int expected;
    } cases[] = {
#define NOKBC_CASE(tail, expected) {tail, expected},
#include "nokbc_cases.h"
#undef NOKBC_CASE
    };
    unsigned i, j;
    char optline[96];
    char what[128];

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const char *tail = cases[i].tail;
        /* Match the DOS copy into optline before the core reads it. */
        for (j = 0; j < sizeof(optline) - 1 && tail[j] &&
                    tail[j] != '\r' && tail[j] != '\n'; j++) {
            char ch = tail[j];
            optline[j] = ch >= 'a' && ch <= 'z' ? ch - ('a' - 'A') : ch;
        }
        optline[j] = 0;
        cb->opts = 0;
        hostopt_parse(optline);
        sprintf(what, "hostopt_parse NOKBC vector %u", i + 1);
        check(((cb->opts & OPT_NOKBC) != 0) == cases[i].expected, what);
        cb->opts = OPT_NOKBC;
        hostopt_parse(optline);
        sprintf(what, "hostopt_parse preserves early NOKBC for vector %u", i + 1);
        check((cb->opts & OPT_NOKBC) != 0, what);
    }
    printf("DOS NOKBC hostopt_parse: %u vectors checked with and without a preset bit\n", i);
}

int main(void)
{
    struct hiddev *h;
    /* mouse: buttons 1-5, X/Y relative, wheel, AC Pan */
    static const u8 mouse_rd[] = {
        0x05,0x01, 0x09,0x02, 0xA1,0x01,
        0x05,0x09, 0x19,0x01, 0x29,0x05, 0x15,0x00, 0x25,0x01, 0x95,0x05, 0x75,0x01, 0x81,0x02,
        0x95,0x01, 0x75,0x03, 0x81,0x01,
        0x05,0x01, 0x09,0x30, 0x09,0x31, 0x09,0x38, 0x15,0x81, 0x25,0x7F, 0x75,0x08, 0x95,0x03, 0x81,0x06,
        0x05,0x0C, 0x0A,0x38,0x02, 0x15,0x81, 0x25,0x7F, 0x75,0x08, 0x95,0x01, 0x81,0x06,
        0xC0
    };
    static const u8 mouse_rep[] = { 0x09, 0xFB, 0x0A, 0xFF, 0x02 };
    /* mouse after an earlier collection that shares its report id: the fields still land in
       the right report bytes (the joystick collection's input occupies the first byte) */
    static const u8 mouse2_rd[] = {
        0x85,0x05,
        0x05,0x01, 0x09,0x04, 0xA1,0x01,
        0x09,0x30, 0x15,0x00, 0x25,0xFF, 0x75,0x08, 0x95,0x01, 0x81,0x02,
        0xC0,
        0x05,0x01, 0x09,0x02, 0xA1,0x01,
        0x05,0x09, 0x19,0x01, 0x29,0x03, 0x15,0x00, 0x25,0x01, 0x95,0x03, 0x75,0x01, 0x81,0x02,
        0x95,0x01, 0x75,0x05, 0x81,0x01,
        0x05,0x01, 0x09,0x30, 0x09,0x31, 0x15,0x81, 0x25,0x7F, 0x75,0x08, 0x95,0x02, 0x81,0x06,
        0xC0
    };
    static const u8 mouse2_rep[] = { 0x05, 0xAA, 0x05, 0xFB, 0x02 };
    /* mouse after an earlier collection sharing its report id, the id redeclared before the
       mouse collection: the fields still start after the joystick byte, not over it */
    static const u8 mouse2b_rd[] = {
        0x85,0x05,
        0x05,0x01, 0x09,0x04, 0xA1,0x01,
        0x09,0x30, 0x15,0x00, 0x25,0xFF, 0x75,0x08, 0x95,0x01, 0x81,0x02,
        0xC0,
        0x85,0x05,
        0x05,0x01, 0x09,0x02, 0xA1,0x01,
        0x05,0x09, 0x19,0x01, 0x29,0x03, 0x15,0x00, 0x25,0x01, 0x95,0x03, 0x75,0x01, 0x81,0x02,
        0x95,0x01, 0x75,0x05, 0x81,0x01,
        0x05,0x01, 0x09,0x30, 0x09,0x31, 0x15,0x81, 0x25,0x7F, 0x75,0x08, 0x95,0x02, 0x81,0x06,
        0xC0
    };
    static const u8 mouse2b_rep[] = { 0x05, 0xAA, 0x05, 0xFB, 0x02 };
    /* mouse with a Push/Pop around a temporary 16-bit field: X/Y use the Report Size, Count
       and logical limits Pop restores, not the temporary ones */
    static const u8 mouse3_rd[] = {
        0x05,0x01, 0x09,0x02, 0xA1,0x01,
        0x05,0x09, 0x19,0x01, 0x29,0x03, 0x15,0x00, 0x25,0x01, 0x95,0x03, 0x75,0x01, 0x81,0x02,
        0x95,0x01, 0x75,0x05, 0x81,0x01,
        0x05,0x01, 0x15,0x81, 0x25,0x7F, 0x75,0x08, 0x95,0x02,
        0xA4,
        0x05,0x06, 0x09,0x20, 0x15,0x00, 0x25,0xFF, 0x75,0x10, 0x95,0x01, 0x81,0x02,
        0xB4,
        0x05,0x01, 0x09,0x30, 0x09,0x31, 0x81,0x06,
        0xC0
    };
    static const u8 mouse3_rep[] = { 0x05, 0xAA, 0xBB, 0xFB, 0x02 };
    /* mouse with a Push/Pop around a temporary report id: X/Y land in the id Pop restores */
    static const u8 mouse4_rd[] = {
        0x05,0x01, 0x09,0x02, 0xA1,0x01,
        0x85,0x01,
        0x05,0x09, 0x19,0x01, 0x29,0x03, 0x15,0x00, 0x25,0x01, 0x95,0x03, 0x75,0x01, 0x81,0x02,
        0x95,0x01, 0x75,0x05, 0x81,0x01,
        0x05,0x01, 0x15,0x81, 0x25,0x7F, 0x75,0x08, 0x95,0x02,
        0xA4,
        0x85,0x02,
        0x05,0x06, 0x09,0x20, 0x15,0x00, 0x25,0xFF, 0x75,0x10, 0x95,0x01, 0x81,0x02,
        0xB4,
        0x05,0x01, 0x09,0x30, 0x09,0x31, 0x81,0x06,
        0xC0
    };
    static const u8 mouse4_rep[] = { 0x01, 0x05, 0xFB, 0x02 };
    /* mouse with a feature report on another id between its fields: the axes after it still
       land in the mouse report */
    static const u8 mouse5_rd[] = {
        0x05,0x01, 0x09,0x02, 0xA1,0x01,
        0x85,0x01,
        0x05,0x09, 0x19,0x01, 0x29,0x03, 0x15,0x00, 0x25,0x01, 0x95,0x03, 0x75,0x01, 0x81,0x02,
        0x95,0x01, 0x75,0x05, 0x81,0x01,
        0x85,0x02,
        0x05,0x06, 0x09,0x20, 0x15,0x00, 0x25,0xFF, 0x75,0x08, 0x95,0x01, 0xB1,0x02,
        0x85,0x01,
        0x05,0x01, 0x09,0x30, 0x09,0x31, 0x15,0x81, 0x25,0x7F, 0x75,0x08, 0x95,0x02, 0x81,0x06,
        0xC0
    };
    static const u8 mouse5_rep[] = { 0x01, 0x05, 0xFB, 0x02 };
    /* mouse whose first input on id 1 is constant padding, its buttons and axes on id 2: the
       report id comes from the first field with a usage */
    static const u8 mouse6_rd[] = {
        0x05,0x01, 0x09,0x02, 0xA1,0x01,
        0x85,0x01, 0x95,0x01, 0x75,0x08, 0x81,0x01,
        0x85,0x02,
        0x05,0x09, 0x19,0x01, 0x29,0x03, 0x15,0x00, 0x25,0x01, 0x95,0x03, 0x75,0x01, 0x81,0x02,
        0x95,0x01, 0x75,0x05, 0x81,0x01,
        0x05,0x01, 0x09,0x30, 0x09,0x31, 0x15,0x81, 0x25,0x7F, 0x75,0x08, 0x95,0x02, 0x81,0x06,
        0xC0
    };
    static const u8 mouse6_rep[] = { 0x02, 0x05, 0xFB, 0x02 };
    /* touch screen: tip switch, absolute X/Y */
    static const u8 touch_rd[] = {
        0x05,0x0D, 0x09,0x04, 0xA1,0x01,
        0x09,0x42, 0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x01, 0x81,0x02,
        0x75,0x07, 0x95,0x01, 0x81,0x01,
        0x05,0x01, 0x09,0x30, 0x09,0x31, 0x15,0x00, 0x26,0xFF,0x7F, 0x75,0x10, 0x95,0x02, 0x81,0x02,
        0xC0
    };
    static const u8 touch_rep[] = { 0x01, 0x00, 0x00, 0xFF, 0x7F };
    /* pen: tip switch, barrel, absolute X/Y */
    static const u8 pen_rd[] = {
        0x05,0x0D, 0x09,0x02, 0xA1,0x01,
        0x09,0x42, 0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x01, 0x81,0x02,
        0x09,0x44, 0x75,0x01, 0x95,0x01, 0x81,0x02,
        0x75,0x06, 0x95,0x01, 0x81,0x01,
        0x05,0x01, 0x09,0x30, 0x09,0x31, 0x15,0x00, 0x26,0xFF,0x7F, 0x75,0x10, 0x95,0x02, 0x81,0x02,
        0xC0
    };
    static const u8 pen_rep[] = { 0x03, 0xFF, 0x7F, 0x00, 0x00 };
    /* pen: tip switch, barrel and eraser (both button 2), absolute X/Y */
    static const u8 pen2_rd[] = {
        0x05,0x0D, 0x09,0x02, 0xA1,0x01,
        0x09,0x42, 0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x01, 0x81,0x02,
        0x09,0x44, 0x75,0x01, 0x95,0x01, 0x81,0x02,
        0x09,0x45, 0x75,0x01, 0x95,0x01, 0x81,0x02,
        0x75,0x05, 0x95,0x01, 0x81,0x01,
        0x05,0x01, 0x09,0x30, 0x09,0x31, 0x15,0x00, 0x26,0xFF,0x7F, 0x75,0x10, 0x95,0x02, 0x81,0x02,
        0xC0
    };
    static const u8 pen2_rep[] = { 0x03, 0xFF, 0x7F, 0x00, 0x00 };
    static const u8 pen2_eraser_rep[] = { 0x05, 0xFF, 0x7F, 0x00, 0x00 };
    static const u8 pen2_both_rep[] = { 0x07, 0xFF, 0x7F, 0x00, 0x00 };

    fails = 0;

    h = hid_mouse_new(mouse_rd, (int)sizeof(mouse_rd));
    check(h != NULL, "mouse: hid_mouse_new");
    if (h) {
        hid_mouse_input(h, mouse_rep, sizeof(mouse_rep));
        mouse_fields(0, -5, 10, -1, 2, 0x09, "mouse");
        hid_mouse_release_buttons(h);
        mouse_fields(0, 0, 0, 0, 0, 0, "mouse release without a sink");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(mouse2_rd, (int)sizeof(mouse2_rd));
    check(h != NULL, "mouse after an earlier collection: hid_mouse_new");
    if (h) {
        hid_mouse_input(h, mouse2_rep, sizeof(mouse2_rep));
        mouse_fields(0, -5, 2, 0, 0, 0x05, "mouse, earlier collection");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(mouse2b_rd, (int)sizeof(mouse2b_rd));
    check(h != NULL, "mouse, shared id redeclared: hid_mouse_new");
    if (h) {
        hid_mouse_input(h, mouse2b_rep, sizeof(mouse2b_rep));
        mouse_fields(0, -5, 2, 0, 0, 0x05, "mouse, shared id redeclared");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(mouse3_rd, (int)sizeof(mouse3_rd));
    check(h != NULL, "mouse with Push/Pop: hid_mouse_new");
    if (h) {
        hid_mouse_input(h, mouse3_rep, sizeof(mouse3_rep));
        mouse_fields(0, -5, 2, 0, 0, 0x05, "mouse, Push/Pop");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(mouse4_rd, (int)sizeof(mouse4_rd));
    check(h != NULL, "mouse with Push/Pop around a report id: hid_mouse_new");
    if (h) {
        hid_mouse_input(h, mouse4_rep, sizeof(mouse4_rep));
        mouse_fields(0, -5, 2, 0, 0, 0x05, "mouse, Push/Pop report id");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(mouse6_rd, (int)sizeof(mouse6_rd));
    check(h != NULL, "mouse with constant padding on another id first: hid_mouse_new");
    if (h) {
        hid_mouse_input(h, mouse6_rep, sizeof(mouse6_rep));
        mouse_fields(0, -5, 2, 0, 0, 0x05, "mouse, padding on another id first");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(mouse5_rd, (int)sizeof(mouse5_rd));
    check(h != NULL, "mouse with a feature report on another id: hid_mouse_new");
    if (h) {
        hid_mouse_input(h, mouse5_rep, sizeof(mouse5_rep));
        mouse_fields(0, -5, 2, 0, 0, 0x05, "mouse, feature on another id");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(touch_rd, (int)sizeof(touch_rd));
    check(h != NULL, "touch screen: hid_mouse_new");
    if (h) {
        hid_mouse_input(h, touch_rep, sizeof(touch_rep));
        mouse_fields(1, 0, 65535, 0, 0, 0x01, "touch screen");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(pen_rd, (int)sizeof(pen_rd));
    check(h != NULL, "pen: hid_mouse_new");
    if (h) {
        hid_mouse_input(h, pen_rep, sizeof(pen_rep));
        mouse_fields(1, 65535, 0, 0, 0, 0x03, "pen");
        hid_mouse_free(h);
    }

    h = hid_mouse_new(pen2_rd, (int)sizeof(pen2_rd));
    check(h != NULL, "pen with barrel and eraser: hid_mouse_new");
    if (h) {
        hid_mouse_input(h, pen2_rep, sizeof(pen2_rep));
        mouse_fields(1, 65535, 0, 0, 0, 0x03, "pen, barrel");
        hid_mouse_input(h, pen2_eraser_rep, sizeof(pen2_eraser_rep));
        mouse_fields(1, 65535, 0, 0, 0, 0x03, "pen, eraser");
        hid_mouse_input(h, pen2_both_rep, sizeof(pen2_both_rep));
        mouse_fields(1, 65535, 0, 0, 0, 0x03, "pen, barrel and eraser");
        hid_mouse_free(h);
    }

    check_two_collections();
    check_short_items();
    check_absolute_ranges();
    check_field_offsets();

    /* ---- the option parser ---- */
    cb = &cbstorage;
    memset(&cbstorage, 0, sizeof(cbstorage));
    hostopt_parse("/NOI2C /NOTP /NOSMB /NOPS2 /NOKBC /NORELOC /ALL4G /D /COM1 /S");
    check((cb->opts & OPT_NOI2C) != 0, "NOI2C sets OPT_NOI2C");
    check((cb->opts & OPT_NOKBC) != 0, "NOKBC sets OPT_NOKBC");
    check((cb->opts & OPT_DEBUG) != 0, "D sets OPT_DEBUG");
    check((cb->opts & OPT_COM1) != 0, "COM1 sets OPT_COM1");
    check((cb->opts & OPT_SCREEN) != 0, "S sets OPT_SCREEN");
    check((cb->opts2 & OPT2_NOTP) != 0, "NOTP sets OPT2_NOTP");
    check((cb->opts2 & OPT2_NOSMB) != 0, "NOSMB sets OPT2_NOSMB");
    check((cb->opts2 & OPT2_NOPS2) != 0, "NOPS2 sets OPT2_NOPS2");
    check((cb->opts2 & OPT2_NORELOC) != 0, "NORELOC sets OPT2_NORELOC");
    check((cb->opts2 & OPT2_ALL4G) != 0, "ALL4G sets OPT2_ALL4G");

    /* pre-set bits (the WINUSB coexistence check) survive the parse */
    memset(&cbstorage, 0, sizeof(cbstorage));
    cb->opts = OPT_NOI2C;
    hostopt_parse("/NOTP");
    check((cb->opts & OPT_NOI2C) != 0, "parse keeps the pre-set OPT_NOI2C");
    check((cb->opts2 & OPT2_NOTP) != 0, "NOTP sets OPT2_NOTP");

    /* Unrecognized tokens leave options alone and do not stop parsing. */
    memset(&cbstorage, 0, sizeof(cbstorage));
    hostopt_parse("/UNKNOWN:7 /NOTP");
    check(!cb->opts && cb->opts2 == OPT2_NOTP, "unknown option is ignored");

    check_dos_option_handoff();
    check_dos_nokbc();

    if (fails) {
        printf("%d of %d check(s) failed\n", fails, checks);
        return 1;
    }
    printf("t_host: all %d checks passed\n", checks);
    return 0;
}
