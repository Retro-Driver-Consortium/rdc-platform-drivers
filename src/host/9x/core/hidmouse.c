/* hidmouse.c - HID mouse, tablet and touch screen input for pointers on transports other
   than USB (HID over I2C). A report descriptor walk (HID 1.11, the HID Usage Tables) finds
   the Generic Desktop Mouse and Pointer and the Digitizer collections: buttons 1-5, X and Y
   relative or absolute, the wheel, AC Pan, the digitizer tip switch as button 1 and barrel
   and eraser as button 2. Reports come out in WINUSB's conventions: buttons bit 0 left ..
   bit 4 forward, dz positive away from the user, absolute positions 0..65535, delivered by
   plat_mouse or plat_mouse_abs. A device with digitizer and mouse collections on distinct
   report IDs is served on whichever it sends. A multi-input touch screen sends its mouse
   collection until a host writes Input Mode, which this client does not write. */
#include "usb.h"
#include "i2cbus.h"

struct hidfield { s16 off; u8 size; u8 sign; u8 abs; s32 lmin, lmax; };

struct mouselayout {
    u8 repid;
    struct hidfield bx[5], fx, fy, fw, fp;
    struct hidfield b2;             /* barrel and eraser: two fields, one button 2 */
    u8 nbtn;
};

struct hiddev {
    void (*sink)(void *, int, int, int, int, int, int);
    void *sink_ctx;
    struct mouselayout digitizer, mouse;
    const struct mouselayout *served[2];   /* in declaration order, NULL if unused */
};

static s32 getbits(const u8 *d, u32 len, const struct hidfield *f)
{
    u32 v = 0, i;
    if (f->size == 0 || f->off < 0) return 0;
    for (i = 0; i < f->size && i < 32; i++) {
        u32 bit = (u32)f->off + i;
        if (bit / 8 >= len) break;
        if (d[bit / 8] & (1 << (bit % 8))) v |= 1UL << i;
    }
    if (f->sign && f->size < 32 && (v & (1UL << (f->size - 1)))) v |= ~((1UL << f->size) - 1);
    return (s32)v;
}

/* ---- report descriptor walk ---- */
static void init_layout(struct mouselayout *m)
{
    int i;
    m->fx.off = m->fy.off = m->fw.off = m->fp.off = m->b2.off = -1;
    for (i = 0; i < 5; i++) m->bx[i].off = -1;
}

static void parse_mouse(struct hiddev *h, const u8 *p, int n)
{
    u32 upage = 0, rsize = 0, rcount = 0, lmin = 0, lmax = 0, umin = 0, umax = 0;
    u32 usages[16];
    u32 gs[8][6];           /* Push/Pop: Usage Page, Logical Min, Logical Max, Report Size, Report Count, Report ID */
    struct mouselayout *declared[2] = {NULL, NULL};
    struct mouselayout *open = NULL;
    int nus = 0, coll = 0, ndeclared = 0, idset = 0, gsp = 0;
    s32 off = 0;
    s32 offs[256];          /* input bit offset, one per report id */
    u8 cur_id = 0;
    int i, stop = 0;
    init_layout(&h->digitizer);
    init_layout(&h->mouse);
    memset(offs, 0, sizeof(offs));
    while (!stop && n > 0 && (ndeclared < 2 || coll > 0)) {
        u8 b = *p++;
        u32 sz = b & 3, v = 0, k;
        u8 tag = (u8)(b >> 4), type = (u8)((b >> 2) & 3);
        n--;
        if (b == 0xFE) {                   /* long item */
            if (n < 2) break;
            k = p[0];
            if (n < 2 + (int)k) break;
            p += 2 + k; n -= 2 + (int)k;
            continue;
        }
        if (sz == 3) sz = 4;
        if ((int)sz > n) break;
        for (k = 0; k < sz; k++) v |= (u32)p[k] << (8 * k);
        p += sz; n -= (int)sz;
        if (type == 1) {                    /* global */
            switch (tag) {
            case 0: upage = v; break;
            case 1: lmin = v; if (sz && sz < 4 && (v & (1UL << (sz * 8 - 1)))) lmin |= ~((1UL << (sz * 8)) - 1); break;
            case 2: lmax = v; break;
            case 7: rsize = v; break;
            case 8:                     /* Report ID: keep this id's offset, resume the new one */
                offs[cur_id] = off;
                cur_id = (u8)v;
                off = offs[cur_id];
                break;
            case 9: rcount = v; break;
            case 0xA:                       /* Push */
                if (gsp < 8) {
                    gs[gsp][0] = upage; gs[gsp][1] = lmin; gs[gsp][2] = lmax;
                    gs[gsp][3] = rsize; gs[gsp][4] = rcount; gs[gsp][5] = cur_id;
                    gsp++;
                } else if (ndeclared && !open) stop = 1;
                break;
            case 0xB:                       /* Pop */
                if (gsp) {
                    gsp--;
                    upage = gs[gsp][0]; lmin = gs[gsp][1]; lmax = gs[gsp][2];
                    rsize = gs[gsp][3]; rcount = gs[gsp][4];
                    offs[cur_id] = off;
                    cur_id = (u8)gs[gsp][5];
                    off = offs[cur_id];
                } else if (ndeclared && !open) stop = 1;
                break;
            }
        } else if (type == 2) {             /* local */
            if (tag == 0 && nus < 16) usages[nus++] = (sz == 4) ? v : (upage << 16) | v;
            if (tag == 1) umin = (sz == 4) ? v : (upage << 16) | v;
            if (tag == 2) umax = (sz == 4) ? v : (upage << 16) | v;
        } else if (type == 0) {             /* main */
            if (tag == 0x0A) {              /* collection */
                coll++;
                if (!open && v == 1 && nus && ndeclared < 2) {
                    u32 app = usages[0];
                    struct mouselayout *m = NULL;
                    if (app == 0x00010002UL || app == 0x00010001UL)
                        m = &h->mouse;
                    else if (app == 0x000D0001UL || app == 0x000D0002UL || app == 0x000D0004UL)
                        m = &h->digitizer;
                    if (m && m != declared[0]) {
                        declared[ndeclared++] = open = m;
                        idset = 0;
                    }
                }
            } else if (tag == 0x0C) {
                if (coll == 0) break;
                if (--coll == 0) open = NULL;
            } else if (tag == 0x08) {   /* input */
                u32 bits, f;
                struct mouselayout *m = open;
                /* Bound the product first, then check the last field's start. */
                if (rsize > 0xFFFFUL || rcount > 0xFFFFUL) break;
                bits = rsize * rcount;
                if (rcount) {
                    u32 last = bits - rsize;
                    if (last > 0x7FFFUL || (u32)off + last > 0x7FFFUL) break;
                }
                if (!m || (v & 1)) {
                    off += (s32)bits;
                } else {
                    for (f = 0; f < rcount; f++) {
                        u32 u = 0;
                        if (nus) u = usages[f < (u32)nus ? f : (u32)nus - 1];
                        else if (umin) u = umin + f;
                        /* The first input field with a usage fixes this layout's report id. */
                        if (u && !idset) {
                            m->repid = cur_id;
                            idset = 1;
                        }
                        if (u && cur_id == m->repid) {
                            struct hidfield fld;
                            fld.off = (s16)off;
                            fld.size = (u8)rsize;
                            fld.sign = (s32)lmin < 0;
                            fld.abs = !(v & 4);
                            fld.lmin = (s32)lmin;
                            fld.lmax = (s32)lmax;
                            if ((u >> 16) == 9 && (u & 0xFFFF) >= 1 && (u & 0xFFFF) <= 5) {
                                m->bx[(u & 0xFFFF) - 1] = fld;
                                if ((int)(u & 0xFFFF) > m->nbtn) m->nbtn = (u8)(u & 0xFFFF);
                            } else if (u == 0x000D0042UL && m->bx[0].off < 0) {     /* tip switch */
                                m->bx[0] = fld;
                                if (m->nbtn < 1) m->nbtn = 1;
                            } else if (u == 0x000D0044UL || u == 0x000D0045UL) { /* barrel, eraser: button 2 */
                                if (m->bx[1].off < 0) m->bx[1] = fld;
                                else m->b2 = fld;
                                if (m->nbtn < 2) m->nbtn = 2;
                            } else if (u == 0x00010030UL && m->fx.off < 0) {
                                if (fld.size && fld.size < 32 && fld.off >= 0 && !fld.abs) fld.sign = 1;
                                m->fx = fld;
                            } else if (u == 0x00010031UL && m->fy.off < 0) {
                                if (fld.size && fld.off >= 0 && !fld.abs) fld.sign = 1;
                                m->fy = fld;
                            } else if (u == 0x00010038UL) {
                                if (fld.size && fld.off >= 0) fld.sign = 1;
                                m->fw = fld;
                            } else if (u == 0x000C0238UL) {
                                if (fld.size && fld.off >= 0) fld.sign = 1;
                                m->fp = fld;
                            }
                        }
                        off += (s32)rsize;
                    }
                }
            }
            if (tag == 0x08 || tag == 0x09 || tag == 0x0B || tag == 0x0A || tag == 0x0C) {
                nus = 0; umin = umax = 0;
            }
        }
    }
    for (i = 0; i < ndeclared; i++) {
        const struct mouselayout *m = declared[i];
        /* Keep the legacy first layout even if its collection is cut off. */
        if (i > 0 && m == open) continue;
        if (m->fx.off < 0 || m->fy.off < 0) continue;
        if (!h->served[0]) h->served[0] = m;
        else if (h->served[0]->repid && m->repid && h->served[0]->repid != m->repid)
            h->served[1] = m;
    }
}

static int normalize_axis(s32 value, const struct hidfield *f)
{
    u32 range = 32767UL, pos = 0;
    if (f->lmax > f->lmin) range = (u32)f->lmax - (u32)f->lmin;
    if (value > f->lmin) pos = (u32)value - (u32)f->lmin;
    if (pos > range) pos = range;
    /* Scale both operands until the multiply fits in u32. */
    while (range > 0xFFFFUL) {
        range >>= 1;
        pos >>= 1;
    }
    return (int)(pos * 65535UL / range);
}

static void mouse_report(struct hiddev *h, const u8 *r, u32 len)
{
    int b = 0, i;
    s32 dx, dy, dw = 0, dp = 0;
    const struct mouselayout *m;
    if (!len) return;
    m = h->served[0];
    if (m->repid) {
        if (r[0] != m->repid) {
            m = h->served[1];
            if (!m || r[0] != m->repid) return;
        }
        r++;
        len--;
    }
    for (i = 0; i < m->nbtn && i < 5; i++)
        if (getbits(r, len, &m->bx[i])) b |= 1 << i;
    if (m->b2.off >= 0 && getbits(r, len, &m->b2)) b |= 2;   /* barrel and eraser share button 2 */
    dx = getbits(r, len, &m->fx);
    dy = getbits(r, len, &m->fy);
    dw = getbits(r, len, &m->fw);
    dp = getbits(r, len, &m->fp);
    if (m->fx.abs && m->fy.abs) {
        /* tablet, touch screen: normalized 0..65535 */
        int x = normalize_axis(dx, &m->fx);
        int y = normalize_axis(dy, &m->fy);
        if (h->sink) h->sink(h->sink_ctx, 1, x, y, (int)dw, (int)dp, b);
        else plat_mouse_abs(x, y, (int)dw, (int)dp, b);
    } else if (h->sink) {
        h->sink(h->sink_ctx, 0, (int)dx, (int)dy, (int)dw, (int)dp, b);
    } else {
        plat_mouse((int)dx, (int)dy, (int)dw, (int)dp, b);
    }
}

struct hiddev *hid_mouse_new_checked(const u8 *rd, int n, int *nomem)
{
    struct hiddev *h = kmalloc(sizeof(*h));
    int i;
    if (nomem) *nomem = !h;
    if (!h) return NULL;
    memset(h, 0, sizeof(*h));
    parse_mouse(h, rd, n);
    if (!h->served[0]) {
        kfree(h);
        return NULL;
    }
    for (i = 0; i < 2 && h->served[i]; i++) {
        const struct mouselayout *m = h->served[i];
        kprintf("hidmouse: %s, %d buttons%s\n", m->fx.abs ? "tablet / touch screen" : "mouse", m->nbtn, m->fw.off >= 0 ? ", wheel" : "");
    }
    return h;
}

struct hiddev *hid_mouse_new(const u8 *rd, int n)
{
    return hid_mouse_new_checked(rd, n, NULL);
}

void hid_mouse_input(struct hiddev *h, const u8 *r, u32 len)
{
    mouse_report(h, r, len);
}

void hid_mouse_set_sink(struct hiddev *h, void (*sink)(void *, int, int, int, int, int, int), void *ctx)
{
    h->sink = sink;
    h->sink_ctx = ctx;
}

void hid_mouse_release_buttons(struct hiddev *h)
{
    if (h->sink) h->sink(h->sink_ctx, 0, 0, 0, 0, 0, 0);
    else plat_mouse(0, 0, 0, 0, 0);
}

void hid_mouse_free(struct hiddev *h)
{
    if (h) kfree(h);
}
