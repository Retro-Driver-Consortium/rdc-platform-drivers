/* acpi.c - just enough ACPI for I2C HID devices: the DSDT and SSDTs are searched (no AML
   interpreter) for I2cSerialBus resource descriptors, whether a "PNP0C50" (HID over I2C)
   identifier comes shortly before them, and for the FMCN / SSCN timing packages of the
   I2C controllers. */
#ifndef CORE_H
#include "core.h"
#endif
#include "acpi.h"
#include "acpi_int.h"

static int sum8(const u8 *p, u32 n)
{
    u8 s = 0;
    while (n--) s = (u8)(s + *p++);
    return s;
}

/* Search aligned starts in the region. The last candidate's checksum
   may span memory beyond the search window. */
static u32 scan_rsdp(u32 phys, u32 size, int *incomplete)
{
    const u8 *region = plat_mmio(phys, size);
    u32 i;
    if (!region) {
        if (incomplete) *incomplete = 1;
        return 0;
    }
    for (i = 0; i < size; i += 16) {
        const u8 *candidate = region + i;
        if (memcmp(candidate, "RSD PTR ", 8)) continue;
        if (size - i < 20) {
            candidate = plat_mmio(phys + i, 20);
            if (!candidate) {
                if (incomplete) *incomplete = 1;
                continue;
            }
        }
        if (!sum8(candidate, 20)) return phys + i;
    }
    return 0;
}

/* the RSDP in the EBDA or in E0000-FFFFF */
static u32 find_rsdp(int *incomplete)
{
    const u16 *ebseg = plat_mmio(0x40EUL, 2);
    u32 found, eb = ebseg ? (u32)*ebseg << 4 : 0;
    if (incomplete && !ebseg) *incomplete = 1;
    if (eb >= 0x80000UL && eb < 0xA0000UL) {
        found = scan_rsdp(eb, 1024, incomplete);
        if (found) return found;
    }
    return scan_rsdp(0xE0000UL, 0x20000UL, incomplete);
}

/* a whole table (header first to learn its length) */
static u8 *map_table(u32 phys)
{
    u8 *h = plat_mmio(phys, 36);
    u32 len;
    if (!h) return NULL;
    len = *(u32 *)(h + 4);
    if (len < 36 || len > 0x400000UL || len - 1 > 0xffffffffUL - phys) return NULL;
    return plat_mmio(phys, len);
}

/* ---------------------------------------------------------------- AML scan */

#include "../acpiident/acpi_pnp0c50.inc"

static int near_hid(const u8 *aml, u32 pos)
{
    u32 from = pos > 2048 ? pos - 2048 : 0, i;
    for (i = pos; i-- > from; ) {
        if (!memcmp(aml + i, pnp0c50, 5) || !memcmp(aml + i, "PNP0C50", 7) || !memcmp(aml + i, "ACPI0C50", 8))
            return 1;
        if (aml[i] == 0x5B && aml[i + 1] == 0x82) return 0;  /* DeviceOp: start of this device */
    }
    return 0;
}

int acpi_scan_aml(const u8 *aml, u32 len, struct acpi_i2c *out, int n, int max)
{
    u32 i;
    for (i = 0; i + 20 < len && n < max; i++) {
        u32 dl, speed, k;
        u16 addr, tlen;
        const u8 *d = aml + i;
        struct acpi_i2c *e;
        if (d[0] != 0x8E || d[5] != 1) continue;        /* serial bus descriptor, I2C */
        dl = d[1] | (d[2] << 8);
        tlen = (u16)(d[10] | (d[11] << 8));
        if (dl < 15 || dl > 200 || tlen < 6 || i + 3 + dl > len || 12 + tlen > 3 + dl) continue;
        speed = d[12] | ((u32)d[13] << 8) | ((u32)d[14] << 16) | ((u32)d[15] << 24);
        addr = (u16)(d[16] | (d[17] << 8));
        if (speed < 10000UL || speed > 3400000UL || (d[7] & 1) || addr < 0x08 || addr > 0x77) continue;
        for (k = 0; k < (u32)n && (out[k].addr != addr || strncmp(out[k].path, (const char *)d + 12 + tlen, 31)); k++) ;
        if (k < (u32)n) {
            if (near_hid(aml, i)) out[k].hid = 1;
            continue;
        }
        e = &out[n++];
        memset(e, 0, sizeof(*e));
        e->addr = addr;
        e->speed = speed;
        e->hid = (u8)near_hid(aml, i);
        strlcpy(e->path, (const char *)d + 12 + tlen, sizeof(e->path));
        i += 2 + dl;
    }
    return n;
}

/* Name (FMCN, Package () { HCNT, LCNT, SDA hold }) */
static int scan_name(const u8 *aml, u32 len, const char *name, u16 *v)
{
    u32 i;
    for (i = 0; i + 12 < len; i++) {
        const u8 *p = aml + i;
        int k, n;
        u32 pl;
        if (p[0] != 0x08 || memcmp(p + 1, name, 4) || p[5] != 0x12) continue;
        p += 6;
        pl = (p[0] >> 6) + 1;                           /* PkgLength bytes */
        p += pl;
        n = *p++;
        if (n < 2) continue;
        for (k = 0; k < 3 && k < n; k++) {
            if (*p == 0x0A) { v[k] = p[1]; p += 2; }
            else if (*p == 0x0B) { v[k] = (u16)(p[1] | (p[2] << 8)); p += 3; }
            else if (*p == 0x0C) { v[k] = (u16)(p[1] | (p[2] << 8)); p += 5; }
            else if (*p == 0x00) { v[k] = 0; p++; }
            else if (*p == 0x01) { v[k] = 1; p++; }
            else break;
        }
        if (k >= 2) return 0;
    }
    return -1;
}

/* the RSDT / XSDT, mapped once */
static u8 *root_tab;
/* Bit zero selects the entry width. Bit one records an incomplete table list. */
static int root_xsdt;

static u8 *acpi_root(void)
{
    u32 rsdp, root;
    u8 *r;
    int incomplete = 0, xsdt;
    if (root_tab) return root_tab;
    rsdp = find_rsdp(PLAT_ACPI_IDENT_ENABLED ? &incomplete : NULL);
    root_xsdt = incomplete << 1;
    if (!rsdp) return NULL;
    r = plat_mmio(rsdp, 36);
    if (!r) {
#if PLAT_ACPI_IDENT_ENABLED
        root_xsdt |= 2;
#endif
        return NULL;
    }
    xsdt = r[15] >= 2 && *(u32 *)(r + 24) && !*(u32 *)(r + 28);
    root_xsdt |= xsdt;
    root = xsdt ? *(u32 *)(r + 24) : *(u32 *)(r + 16);
    root_tab = map_table(root);
#if PLAT_ACPI_IDENT_ENABLED
    if (root_tab && memcmp(root_tab, xsdt ? "XSDT" : "RSDT", 4)) root_tab = NULL;
    if (!root_tab) root_xsdt |= 2;
#endif
    DBG("acpi: RSDP at %05lx, %s\n", rsdp, xsdt ? "XSDT" : "RSDT");
    return root_tab;
}

/* the idx-th table with signature 'sig' below 4G (mapped), NULL if none */
void *acpi_table(const char *sig, int idx)
{
    u8 *t = acpi_root();
    u32 i, entries, esz;
    if (!t) return NULL;
    esz = root_xsdt & 1 ? 8 : 4;
    entries = (*(u32 *)(t + 4) - 36) / esz;
    for (i = 0; i < entries; i++) {
        u32 phys = *(u32 *)(t + 36 + i * esz);
        u8 *h;
        if ((root_xsdt & 1) && *(u32 *)(t + 40 + i * esz)) continue;
        h = plat_mmio(phys, 36);
        if (!h || memcmp(h, sig, 4)) continue;
        if (idx-- > 0) continue;
        return map_table(phys);
    }
    return NULL;
}

/* every I2C device of the DSDT and the SSDTs; FMCN / SSCN when found (else 0) */
int acpi_i2c_devices(struct acpi_i2c *out, int max, u16 *fmcn, u16 *sscn)
{
    u32 rsdp = find_rsdp(NULL), root, entries, i, esz;
    u8 *r, *t;
    int n = 0, xsdt;
    if (!rsdp) {
        kprintf("acpi: no RSDP\n");
        return 0;
    }
    r = plat_mmio(rsdp, 36);
    xsdt = r[15] >= 2 && *(u32 *)(r + 24) && !*(u32 *)(r + 28);
    root = xsdt ? *(u32 *)(r + 24) : *(u32 *)(r + 16);
    t = map_table(root);
    if (!t) return 0;
    esz = xsdt ? 8 : 4;
    entries = (*(u32 *)(t + 4) - 36) / esz;
    DBG("acpi: RSDP at %05lx, %s with %lu tables\n", rsdp, xsdt ? "XSDT" : "RSDT", entries);
    for (i = 0; i < entries; i++) {
        u32 phys = *(u32 *)(t + 36 + i * esz);
        u8 *h, *aml;
        if (xsdt && *(u32 *)(t + 40 + i * esz)) continue;  /* above 4 GB */
        h = plat_mmio(phys, 36);
        if (!h) continue;
        if (!memcmp(h, "FACP", 4)) {
            u8 *f = map_table(phys);
            u32 dsdt = f ? *(u32 *)(f + 40) : 0;
            if (f && *(u32 *)(f + 4) >= 148 && *(u32 *)(f + 140) && !*(u32 *)(f + 144)) dsdt = *(u32 *)(f + 140);
            if (!dsdt || !(aml = map_table(dsdt))) continue;
        } else if (!memcmp(h, "SSDT", 4)) {
            if (!(aml = map_table(phys))) continue;
        } else {
            continue;
        }
        {
            char sig[5];
            memcpy(sig, aml, 4);
            sig[4] = 0;
            DBG("acpi: %s, %lu bytes\n", sig, *(u32 *)(aml + 4));
        }
        n = acpi_scan_aml(aml + 36, *(u32 *)(aml + 4) - 36, out, n, max);
        if (fmcn && !fmcn[0]) scan_name(aml + 36, *(u32 *)(aml + 4) - 36, "FMCN", fmcn);
        if (sscn && !sscn[0]) scan_name(aml + 36, *(u32 *)(aml + 4) - 36, "SSCN", sscn);
    }
    for (i = 0; i < (u32)n; i++)
        DBG("acpi: I2C device %02x on %s, %lu Hz%s\n", out[i].addr, out[i].path, out[i].speed,
            out[i].hid ? ", HID" : "");
    return n;
}

/* ---------------------------------------------------------------- devices by _HID
   No AML interpreter: every Device () of the DSDT and the SSDTs is found by its opcode,
   its _HID / _CID string or EISA id read when it is a Name, and the resource descriptors
   (I2cSerialBus, GpioIo / GpioInt) collected from its body up to the first child device.
   _STA is not evaluated: the drivers check that the chip answers. */

#include "../acpiident/acpi_pkglen.inc"

/* the last name segment of a NameString; its length in *n */
static const u8 *namestr(const u8 *p, int *n, char *seg)
{
    const u8 *s = p;
    while (*p == '\\' || *p == '^') p++;
    if (*p == 0x2E) {
        memcpy(seg, p + 5, 4);
        p += 9;
    } else if (*p == 0x2F) {
        int c = p[1];
        memcpy(seg, p + 2 + (c - 1) * 4, 4);
        p += 2 + c * 4;
    } else if (*p == 0) {
        memset(seg, 0, 4);
        p++;
    } else {
        memcpy(seg, p, 4);
        p += 4;
    }
    seg[4] = 0;
    *n = (int)(p - s);
    return p;
}

#include "../acpiident/acpi_name_id.inc"

static int name_int(const u8 *p, const u8 *end, u32 *v)
{
    if (p >= end) return 0;
    switch (*p) {
    case 0x00: *v = 0; return 1;
    case 0x01: *v = 1; return 1;
    case 0x0A: *v = p[1]; return 1;
    case 0x0B: *v = *(const u16 *)(p + 1); return 1;
    case 0x0C: *v = *(const u32 *)(p + 1); return 1;
    case 0x0E: *v = *(const u32 *)(p + 1); return 1;
    }
    return 0;
}

static void dev_resources(const u8 *b, const u8 *end, struct acpi_dev *d)
{
    const u8 *p;
    for (p = b; p + 20 < end; p++) {
        if (p[0] == 0x5B && p[1] == 0x82) break;                    /* child device */
        if (p[0] == 0x8E && p[5] == 1 && d->ni2c < 2) {             /* I2cSerialBus */
            u32 dl = p[1] | (p[2] << 8), tl = p[10] | (p[11] << 8), sp = *(const u32 *)(p + 12);
            u16 a = *(const u16 *)(p + 16);
            if (dl < 15 || dl > 200 || tl < 6 || p + 3 + dl > end || 12 + tl > 3 + dl) continue;
            if (sp < 10000UL || sp > 3400000UL || a < 0x08 || a > 0x77) continue;
            if (!d->ni2c) {
                strlcpy(d->i2cbus, (const char *)p + 12 + tl, sizeof(d->i2cbus));
                d->i2cspeed = sp;
            }
            d->i2caddr[d->ni2c++] = a;
            p += 2 + dl;
        } else if (p[0] == 0x8C && p[3] == 1 && p[4] <= 1 && d->ngpio < 4) {   /* GpioInt / GpioIo */
            u32 dl = p[1] | (p[2] << 8), pt = p[14] | (p[15] << 8), rs = p[17] | (p[18] << 8);
            if (dl < 22 || dl > 200 || p + 3 + dl > end || pt >= 3 + dl || rs >= 3 + dl) continue;
            d->gpio[d->ngpio].io = p[4];
            d->gpio[d->ngpio].pull = p[9];
            d->gpio[d->ngpio].pin = *(const u16 *)(p + pt);
            strlcpy(d->gpio[d->ngpio].ctl, (const char *)p + rs, sizeof(d->gpio[0].ctl));
            d->ngpio++;
            p += 2 + dl;
        }
    }
}

static int scan_devices(const u8 *aml, u32 len, const char *const *hids, struct acpi_dev *out, int n, int max)
{
    u32 i;
    for (i = 0; i + 8 < len && n < max; i++) {
        const u8 *p = aml + i, *body, *end, *q;
        u32 pl;
        int k, nn, j, found = 0;
        char seg[5], id[9];
        if (p[0] != 0x5B || p[1] != 0x82) continue;
        pl = pkglen(p + 2, &k);
        if (pl < 6 || i + 2 + pl > len) continue;
        end = p + 2 + pl;
        body = namestr(p + 2 + k, &nn, seg);
        if (body > end) continue;
        /* _HID / _CID as Name objects, before any child device */
        for (q = body; q + 6 < end && !found; q++) {
            if (q[0] == 0x5B && q[1] == 0x82) break;
            if (q[0] != 0x08 || (memcmp(q + 1, "_HID", 4) && memcmp(q + 1, "_CID", 4))) continue;
            if (!name_id(q + 5, end, id)) continue;
            for (j = 0; hids[j]; j++)
                if (!strncmp(id, hids[j], 9)) {
                    found = 1;
                    break;
                }
        }
        if (!found) continue;
        memset(&out[n], 0, sizeof(out[n]));
        strlcpy(out[n].hid, id, sizeof(out[n].hid));
        memcpy(out[n].path, seg, 5);
        for (q = body; q + 6 < end; q++) {
            if (q[0] == 0x5B && q[1] == 0x82) break;
            if (q[0] == 0x08 && !memcmp(q + 1, "_ADR", 4)) {
                name_int(q + 5, end, &out[n].adr);
                break;
            }
        }
        dev_resources(body, end, &out[n]);
        n++;
    }
    return n;
}

/* the AML of the DSDT and every SSDT (mapped) */
const u8 *acpi_aml_tab[AML_TABLE_MAX];
u32 acpi_aml_len[AML_TABLE_MAX];
int acpi_naml = -1;

#if PLAT_ACPI_IDENT_ENABLED
static void aml_append(const u8 *table)
{
    acpi_aml_tab[acpi_naml] = table + 36;
    acpi_aml_len[acpi_naml++] = *(const u32 *)(table + 4) - 36;
}

static void aml_load_ident(void)
{
    const u8 *root = acpi_root(), *entry, *end;
    int esz, fadt_seen = 0;
    if (!root) return;
    esz = root_xsdt & 1 ? 8 : 4;
    end = root + *(const u32 *)(root + 4);
    if ((end - root - 36) % esz) root_xsdt |= 2;
    /* DSDT always precedes the SSDTs in the legacy flat table list. */
    for (entry = root + 36; end - entry >= esz; entry += esz) {
        const u8 *header, *fadt, *dsdt;
        u32 phys, address, size;
        if ((esz == 8 && *(const u32 *)(entry + 4)) ||
            !(header = plat_mmio(phys = *(const u32 *)entry, 36))) {
            root_xsdt |= 2;
            continue;
        }
        if (memcmp(header, "FACP", 4)) continue;
        fadt = map_table(phys);
        if (!fadt || (size = *(const u32 *)(fadt + 4)) < 44) {
            root_xsdt |= 2;
            fadt_seen = 1;
            continue;
        }
        if (fadt_seen) continue;
        fadt_seen = 1;
        address = *(const u32 *)(fadt + 40);
        if (size >= 148) {
            if (*(const u32 *)(fadt + 144)) {
                if (!address) root_xsdt |= 2;
            } else if (*(const u32 *)(fadt + 140))
                address = *(const u32 *)(fadt + 140);
        }
        if (!address) continue;
        dsdt = map_table(address);
        if (dsdt && *(const u32 *)dsdt == 0x54445344UL) aml_append(dsdt); /* DSDT */
        else root_xsdt |= 2;
    }
    for (entry = root + 36; end - entry >= esz; entry += esz) {
        const u8 *header, *table;
        u32 phys = *(const u32 *)entry;
        if (esz == 8 && *(const u32 *)(entry + 4)) continue;
        header = plat_mmio(phys, 36);
        if (!header || memcmp(header, "SSDT", 4)) continue;
        if (acpi_naml == AML_TABLE_MAX) {
            root_xsdt |= 2;
            continue;
        }
        table = map_table(phys);
        if (table) aml_append(table);
        else root_xsdt |= 2;
    }
}
#endif

static void aml_load(void)
{
#if PLAT_ACPI_IDENT_ENABLED
    if (acpi_naml >= 0) return;
    acpi_naml = 0;
    aml_load_ident();
#else
    u8 *f, *t;
    int i;
    if (acpi_naml >= 0) return;
    acpi_naml = 0;
    f = acpi_table("FACP", 0);
    if (f) {
        u32 dsdt = *(u32 *)(f + 40);
        if (*(u32 *)(f + 4) >= 148 && *(u32 *)(f + 140) && !*(u32 *)(f + 144)) dsdt = *(u32 *)(f + 140);
        if (dsdt && (t = map_table(dsdt)) != NULL) {
            acpi_aml_tab[acpi_naml] = t + 36;
            acpi_aml_len[acpi_naml++] = *(u32 *)(t + 4) - 36;
        }
    }
    for (i = 0; acpi_naml < (int)ARRAY_SIZE(acpi_aml_tab) && (t = acpi_table("SSDT", i)) != NULL; i++) {
        acpi_aml_tab[acpi_naml] = t + 36;
        acpi_aml_len[acpi_naml++] = *(u32 *)(t + 4) - 36;
    }
#endif
}

int acpi_find_devices(const char *const *hids, struct acpi_dev *out, int max)
{
    int i, n = 0;
    aml_load();
    for (i = 0; i < acpi_naml; i++) n = scan_devices(acpi_aml_tab[i], acpi_aml_len[i], hids, out, n, max);
    return n;
}

/* Haswell firmware returns its id from a method: the id is looked for, not a Name. As a
   string, or as a number that reads as it. */
int acpi_names(const char *const *ids)
{
    const u8 *p, *end;
    char id[9];
    int i, j;
    aml_load();
    for (i = 0; i < acpi_naml; i++)
        for (p = acpi_aml_tab[i], end = p + acpi_aml_len[i]; p < end; p++) {
            if ((*p != 0x0D && *p != 0x0C) || !name_id(p, end, id)) continue;
            /* a text ends where the id does */
            if (*p == 0x0D && (p + 1 + strlen(id) >= end || p[1 + strlen(id)])) continue;
            for (j = 0; ids[j]; j++) if (!strncmp(id, ids[j], 9)) return 1;
        }
    return 0;
}

/* the Device () named by the last segment of 'path': its body up to the end */
static const u8 *find_dev(const char *path, const u8 **endp)
{
    const char *seg = path + strlen(path);
    int i;
    u32 k;
    while (seg > path && seg[-1] != '.' && seg[-1] != '\\') seg--;
    if (strlen(seg) != 4) return NULL;
    aml_load();
    for (i = 0; i < acpi_naml; i++) {
        const u8 *aml = acpi_aml_tab[i];
        for (k = 0; k + 12 < acpi_aml_len[i]; k++) {
            const u8 *p = aml + k, *body;
            u32 pl;
            int n, nn;
            char s[5];
            if (p[0] != 0x5B || p[1] != 0x82) continue;
            pl = pkglen(p + 2, &n);
            if (pl < 6 || k + 2 + pl > acpi_aml_len[i]) continue;
            body = namestr(p + 2 + n, &nn, s);
            if (memcmp(s, seg, 4)) continue;
            *endp = p + 2 + pl;
            return body;
        }
    }
    return NULL;
}

/* _ADR of the device named by the last segment of 'path' (e.g. I2C1): PCI dev << 16 | fn */
int acpi_path_adr(const char *path, u32 *adr)
{
    const u8 *end, *q, *body = find_dev(path, &end);
    if (!body) return -1;
    for (q = body; q + 6 < end; q++) {
        if (q[0] == 0x5B && q[1] == 0x82) break;
        if (q[0] == 0x08 && !memcmp(q + 1, "_ADR", 4) && name_int(q + 5, end, adr)) return 0;
    }
    return -1;
}

/* _HID, _UID and the Memory32Fixed ranges (base 0 when the BIOS fills them in at run time) of
   the device named by 'path'; returns the number of ranges, -1 when there is no such device */
int acpi_dev_info(const char *path, char *hid, u32 *uid, u32 *mem, int maxmem)
{
    const u8 *end, *q, *body = find_dev(path, &end);
    int n = 0;
    if (!body) return -1;
    hid[0] = 0;
    *uid = 0;
    for (q = body; q + 6 < end; q++) {
        if (q[0] == 0x5B && q[1] == 0x82) break;
        if (q[0] == 0x08 && !memcmp(q + 1, "_HID", 4)) name_id(q + 5, end, hid);
        if (q[0] == 0x08 && !memcmp(q + 1, "_UID", 4)) {
            if (q[5] == 0x0D) {
                const u8 *c = q + 6;
                u32 v = 0;
                while (c < end && *c >= '0' && *c <= '9') v = v * 10 + (u32)(*c++ - '0');
                *uid = v;
            } else {
                name_int(q + 5, end, uid);
            }
        }
        /* Memory32Fixed: 86 09 00 rw base length */
        if (q[0] == 0x86 && q[1] == 0x09 && q[2] == 0x00 && q[3] <= 1 && q + 12 <= end && n < maxmem) {
            mem[n++] = *(const u32 *)(q + 4);
            q += 11;
        }
    }
    return n;
}

/* Name (xxxx, integer) anywhere in the tables (e.g. SBRG, the sideband register base) */
int acpi_name_int(const char *name, u32 *v)
{
    int i;
    u32 k;
    aml_load();
    for (i = 0; i < acpi_naml; i++)
        for (k = 0; k + 10 < acpi_aml_len[i]; k++) {
            const u8 *p = acpi_aml_tab[i] + k;
            if (p[0] == 0x08 && !memcmp(p + 1, name, 4) && (p[5] == 0x0C || p[5] == 0x0E) &&
                name_int(p + 5, acpi_aml_tab[i] + acpi_aml_len[i], v))
                return 0;
        }
    return -1;
}

/* ---------------------------------------------------------------- device properties (_DSD)
   A property is a package (string, value). Without an interpreter the key string is looked
   for in the tables and the object after it read; 'scope' (a NameSeg) limits the search to
   the package of Name (scope, Package ()), e.g. the subproperties of a SoundWire link. */

/* body of Name (seg, Package ()) up to *end, NULL if there is none */
static const u8 *name_pkg(const char *seg, const u8 **end)
{
    int i, n;
    u32 k, pl;
    aml_load();
    for (i = 0; i < acpi_naml; i++)
        for (k = 0; k + 8 < acpi_aml_len[i]; k++) {
            const u8 *p = acpi_aml_tab[i] + k;
            if (p[0] != 0x08 || memcmp(p + 1, seg, 4) || p[5] != 0x12) continue;
            pl = pkglen(p + 6, &n);
            if (pl < 2 || k + 6 + pl > acpi_aml_len[i]) continue;
            *end = p + 6 + pl;
            return p + 6 + n;
        }
    return NULL;
}

/* the object after the string "key" in [b, end) */
static const u8 *prop_val(const u8 *b, const u8 *end, const char *key)
{
    u32 kl = strlen(key);
    const u8 *p;
    for (p = b; p + kl + 3 <= end; p++)
        if (p[0] == 0x0D && p[1] == (u8)key[0] && !memcmp(p + 1, key, kl) && p[1 + kl] == 0) return p + 2 + kl;
    return NULL;
}

static const u8 *prop_find(const char *scope, const char *key, const u8 **end)
{
    const u8 *b, *e, *v;
    int i;
    if (scope && scope[0]) {
        b = name_pkg(scope, &e);
        if (!b || (v = prop_val(b, e, key)) == NULL) return NULL;
        *end = e;
        return v;
    }
    aml_load();
    for (i = 0; i < acpi_naml; i++) {
        e = acpi_aml_tab[i] + acpi_aml_len[i];
        if ((v = prop_val(acpi_aml_tab[i], e, key)) != NULL) {
            *end = e;
            return v;
        }
    }
    return NULL;
}

int acpi_prop_int(const char *scope, const char *key, u32 *v)
{
    const u8 *end, *p = prop_find(scope, key, &end);
    u32 sz;
    if (!p) return -1;
    sz = *p == 0x0A ? 2 : *p == 0x0B ? 3 : *p == 0x0C ? 5 : *p == 0x0E ? 9 : 1;
    if (p + sz > end) return -1;
    if (*p == 0xFF) {                                   /* OnesOp */
        *v = 0xFFFFFFFFUL;
        return 0;
    }
    return name_int(p, end, v) ? 0 : -1;
}

int acpi_prop_str(const char *scope, const char *key, char *out, int n)
{
    const u8 *end, *p = prop_find(scope, key, &end);
    int i;
    if (!p || *p != 0x0D || n < 1) return -1;
    for (i = 0; i + 1 < n && p + 1 + i < end && p[1 + i]; i++) out[i] = (char)p[1 + i];
    out[i] = 0;
    return 0;
}

/* ---------------------------------------------------------------- devices by _ADR */

/* ---------------------------------------------------------------- values set at run time
   The Atom and Broadwell devices in ACPI mode (audio DSP, LPSS I2C, GPIO) often carry a
   resource template that their _CRS method completes with fields of the BIOS's global NVS
   area, and power up through a field of their PCI configuration space mirror:
       Name (RBUF, ResourceTemplate () { Memory32Fixed (ReadWrite, 0, 0x1000, BAR0) ... })
       Method (_CRS) { CreateDWordField (RBUF, 0x04, B0BA)  Store (I21A, B0BA)  Return (RBUF) }
       OperationRegion (GNVS, SystemMemory, 0x7B9FA000, 0x0300)  Field (GNVS, ...) { ..., I21A, 32 }
       OperationRegion (KEYS, SystemMemory, I21B, 0x100)  Field (KEYS, ...) { Offset (0x84), PSAT, 32 }
   Without an interpreter exactly these patterns are followed: CreateDWordField and Store
   into the template, named fields of SystemMemory regions whose base is a constant, a name
   or another such field. */

#include "../acpiident/acpi_aml_const.inc"

/* a NameString at p (prefixes, dual / multi name paths): its length and last segment, 0 if
   p is none */
static int aml_name(const u8 *p, const u8 *end, char *seg)
{
    const u8 *s = p;
    int n, i;
    while (p < end && (*p == '\\' || *p == '^')) p++;
    if (p >= end) return 0;
    if (*p == 0x2E) {
        n = 2;
        p++;
    } else if (*p == 0x2F) {
        if (end - p < 2) return 0;
        n = p[1];
        p += 2;
    } else {
        n = 1;
    }
    if (n < 1 || end - p < 4 * n) return 0;
    for (i = 0; i < 4 * n; i++)
        if (!acpi_segch(p[i], !(i & 3))) return 0;
    memcpy(seg, p + 4 * (n - 1), 4);
    seg[4] = 0;
    return (int)(p + 4 * n - s);
}

/* a Device () at p: its end, NULL if p is no (well formed) device */
static const u8 *dev_at(const u8 *p, const u8 *end)
{
    u32 pl;
    int k;
    char s[5];
    if (p + 8 > end || p[0] != 0x5B || p[1] != 0x82) return NULL;
    pl = pkglen(p + 2, &k);
    if (pl < 6 || p + 2 + pl > end || !aml_name(p + 2 + k, p + 2 + pl, s)) return NULL;
    return p + 2 + pl;
}

/* the Device () and Scope () blocks whose name ends in 'seg' */
static int dev_spans(const char *seg, struct span *sp, int max)
{
    int i, n = 0, k, nn;
    u32 j, pl;
    char s[5];
    aml_load();
    for (i = 0; i < acpi_naml; i++) {
        const u8 *t = acpi_aml_tab[i], *te = t + acpi_aml_len[i];
        for (j = 0; j + 8 < acpi_aml_len[i] && n < max; j++) {
            const u8 *p = t + j, *nm, *e;
            if (p[0] == 0x5B && p[1] == 0x82) {
                pl = pkglen(p + 2, &k);
                nm = p + 2 + k;
                e = p + 2 + pl;
            } else if (p[0] == 0x10) {
                pl = pkglen(p + 1, &k);
                nm = p + 1 + k;
                e = p + 1 + pl;
            } else {
                continue;
            }
            if (pl < 6 || e > te || (nn = aml_name(nm, e, s)) == 0 || memcmp(s, seg, 4)) continue;
            sp[n].b = nm + nn;
            sp[n].e = e;
            n++;
        }
    }
    return n;
}

/* the last segment of a path */
static void path_seg(const char *path, char *seg)
{
    const char *s = path + strlen(path);
    while (s > path && s[-1] != '.' && s[-1] != '\\') s--;
    memset(seg, 0, 5);
    strlcpy(seg, s, 5);
}

#include "../acpiident/acpi_aml_arg.inc"

static int aml_create_field(int op)
{
    return (op >= 0x8A && op <= 0x8D) || op == 0x8F || op == 0x5B13;
}

void acpi_aml_walk_init(struct aml_walk *w, const u8 *p, u32 len)
{
    w->depth = 0;
    w->next = w->start = p;
    w->frame[0].end = p + len;
    w->discovery = 0;
    w->trusted_scope = NULL;
    w->frame[0].else_ok = 0;
    w->frame[0].branch = NULL;
    w->frame[0].uncertain = 0;
    w->frame[0].path[0] = 0;
}


/* Targets are narrower than TermArgs. A name here is an object reference,
   so no method arguments follow it. */
const u8 *acpi_aml_target(const u8 *p, const u8 *end, const char *scope)
{
    if (p == end) return NULL;
    if (*p == 0 || (*p >= 0x60 && *p <= 0x6E)) return p + 1;
    return acpi_aml_path(p, end, scope, NULL);
}

/* ACPI AML grammar, Computational Data, Type 2 Opcodes and SuperName.
   Skip only expressions with known operand layouts. Both the expression
   end and the recursion limit are checked before walking a branch. */
static const u8 *aml_predicate(const u8 *p, const u8 *end, const char *scope, int depth)
{
    int args, targets = 0, upward;
    static char path[AML_PATH_SIZE];

    if (p == end || !depth) return NULL;
    switch (*p++) {
    case 0x72: case 0x73: case 0x74: case 0x77:     /* Add, Concat, Subtract, Multiply */
    case 0x79: case 0x7A: case 0x7B: case 0x7C:    /* ShiftLeft, ShiftRight, And, Nand */
    case 0x7D: case 0x7E: case 0x7F: case 0x85:    /* Or, Nor, Xor, Mod */
        args = 2; targets = 1; break;
    case 0x78:                                     /* Divide */
        args = 2; targets = 2; break;
    case 0x80: case 0x81: case 0x82:                /* Not, FindSetLeftBit, FindSetRightBit */
        args = targets = 1; break;
    case 0x75: case 0x76: case 0x87:                /* Increment, Decrement, SizeOf */
        return acpi_aml_target(p, end, scope);
    case 0x90: case 0x91: case 0x93: case 0x94: case 0x95:
        args = 2; break;                           /* LAnd, LOr, LEqual, LGreater, LLess */
    case 0x92:                                     /* LNot */
        args = 1; break;
    case 0x5B:
        if (p == end) return NULL;
        if (*p == 0x30) return p + 1;              /* Revision */
        if (*p++ != 0x12) return NULL;             /* CondRefOf */
        p = acpi_aml_target(p, end, scope);
        return p ? acpi_aml_target(p, end, scope) : NULL;
    default:
        p--;
        if (!acpi_segch(*p, 1) && *p != '\\' && *p != '^' && *p != 0x2E && *p != 0x2F)
            return acpi_aml_arg(p, end, scope, 1);
        p = acpi_aml_path(p, end, scope, path);
        if (!p || aml_nullname) return NULL;
        upward = aml_single;
        args = acpi_aml_lookup(path, upward, scope, 1, NULL);
        if (args < 0) return NULL;
        break;
    }
    while (args-- && p) p = aml_predicate(p, end, scope, depth - 1);
    while (targets-- && p) p = acpi_aml_target(p, end, scope);
    return p;
}

/* Set while an Intel controller in ACPI mode is looked up (record 0011): a
   region's base may then be a sum. For every other lookup such a term stays
   unreadable, as it was. */
static int region_sums, sums_met;             /* sums_met: one was left unread */
void acpi_region_sums(int on) { region_sums = on; }

/* A region's base or length: an argument, or the sum of two that is kept nowhere */
static const u8 *region_arg(const u8 *p, const u8 *end, const char *scope)
{
    if (p < end && *p == 0x72 && !region_sums) sums_met = 1;
    if (p == end || *p != 0x72 || !region_sums) return acpi_aml_arg(p, end, scope, 0);
    p = acpi_aml_arg(p + 1, end, scope, 0);
    if (p) p = acpi_aml_arg(p, end, scope, 0);
    return p && p < end && !*p ? p + 1 : NULL;
}

/* 1 for a term, 0 at the end of the table, -1 if its namespace is incomplete. */
static int aml_next_raw(struct aml_walk *w, struct aml_term *term)
{
    const u8 *p = w->next, *end, *pkg, *body;
    const char *scope;
    int k, descend = 0, extra = 0, args = 0, else_ok;

    while (p == w->frame[w->depth].end) {
        if (!w->depth) return 0;
        p = w->frame[w->depth--].resume;
    }
    w->start = p;
    end = w->frame[w->depth].end;
    scope = w->frame[w->depth].path;
    else_ok = w->frame[w->depth].else_ok;
    w->frame[w->depth].else_ok = 0;
    term->branch = w->frame[w->depth].branch;
    term->uncertain = w->frame[w->depth].uncertain;
    term->nargs = 0;
    term->op = *p++;
    term->path[0] = 0;
    term->body = NULL;
    term->end = NULL;
    if (term->op == 0x5B) {
        if (p == end) return -1;
        term->op = 0x5B00 | *p++;
    }
    switch (term->op) {
    case 0x5B83: extra = 6; goto scope_term;        /* Processor */
    case 0x5B84: extra = 3; goto scope_term;        /* PowerResource */
    case 0x10: case 0x5B82: case 0x5B85:           /* Scope, Device, ThermalZone */
    scope_term:
        descend = 1;
        goto named_package;
    case 0x14:                                     /* Method */
        extra = 1;
    named_package:
        pkg = acpi_aml_pkg_end(p, end, &k);
        if (!pkg) return -1;
        p = acpi_aml_path(p + k, pkg, scope, term->path);
        if (!p || pkg - p < extra) return -1;
        /* NullName names only the current scope; it defines nothing. */
        if (aml_nullname && term->op != 0x10) return -1;
        /* A single-segment Scope can bind upwards from any namespace.
           The direct child wins when its declaration can be confirmed. */
        if (term->op == 0x10 && aml_single && *scope && !term->uncertain) {
            if (w->discovery) {
                /* The caller already proved the path to its current scope. */
                k = (int)strlen(term->path);
                if (!w->trusted_scope || strncmp(w->trusted_scope, term->path, k) ||
                    (w->trusted_scope[k] && w->trusted_scope[k] != '.')) term->uncertain = 1;
            } else if (!acpi_aml_lookup(term->path, 0, scope, 0, NULL)) term->uncertain = 1;
        }
        if (term->op == 0x14) term->nargs = *p & 7;
        term->body = p + extra;
        term->end = pkg;
        p = pkg;
        break;
    case 0xA0: case 0xA1: case 0xA2:                /* If, Else, While */
        pkg = acpi_aml_pkg_end(p, end, &k);
        if (!pkg) return -1;
        strcpy(term->path, scope);
        term->body = p + k;
        term->end = p = pkg;
        body = NULL;
        if (!w->discovery && w->depth < (int)ARRAY_SIZE(w->frame) - 1) {
            if (term->op == 0xA0 && !term->uncertain)
                body = aml_predicate(term->body, pkg, scope, 16);
            if (term->op == 0xA1 && else_ok) body = term->body;
        }
        if (!body) break;
        if (term->op == 0xA0) w->frame[w->depth].else_ok = 1;
        /* Emit the contents with the enclosing namespace and branch flag. */
        w->depth++;
        w->frame[w->depth].end = w->frame[w->depth].resume = pkg;
        w->frame[w->depth].else_ok = 0;
        w->frame[w->depth].branch = term->body;
        w->frame[w->depth].uncertain = term->uncertain;
        strcpy(w->frame[w->depth].path, term->path);
        w->next = body;
        term->op = 0xA3;
        return 1;
    case 0x11: case 0x12: case 0x13:                /* Buffer, Package, VarPackage */
    case 0x5B81: case 0x5B86: case 0x5B87:          /* Field, IndexField, BankField */
        p = acpi_aml_pkg_end(p, end, &k);
        break;
    case 0x06:                                     /* Alias */
        term->body = p;
        p = acpi_aml_path(p, end, scope, NULL);
        if (!p) return -1;
        term->end = p;
        goto named_term;
    case 0x15: extra = 2; goto named_term;          /* External */
    case 0x5B01: extra = 1; goto named_term;        /* Mutex */
    case 0x5B80: extra = 1; args = 2; goto named_term; /* OperationRegion */
    case 0x08: case 0x5B02:                        /* Name, Event */
    named_term:
        p = acpi_aml_path(p, end, scope, term->path);
        if (!p || end - p < extra || aml_nullname) return -1;
        if (term->op == 0x15 && *p == 8) term->nargs = -1;
        p += extra;
        if (term->op == 0x08) {
            term->body = p;
            p = acpi_aml_arg(p, end, scope, 0);
            term->end = p;
        }
        while (args-- && p) p = region_arg(p, end, scope);
        break;
    case 0x8A: case 0x8B: case 0x8C: case 0x8D: case 0x8F: case 0x5B13:
        args = term->op == 0x5B13 ? 3 : 2;
        while (args-- && p) p = acpi_aml_arg(p, end, scope, 1);
        if (p) p = acpi_aml_path(p, end, scope, term->path);
        if (p && aml_nullname) return -1;
        break;
    case 0x00:                                     /* Zero padding in a branch TermList */
        if (!term->branch) return -1;
        break;
    case 0xA3:                                     /* Noop */
        break;
    default:
        return -1;
    }
    if (!p) return -1;
    if (descend) {
        struct aml_frame *f;
        if (w->depth == (int)ARRAY_SIZE(w->frame) - 1) return -1;
        f = &w->frame[++w->depth];
        f->end = f->resume = p;
        f->else_ok = 0;
        f->branch = term->branch;
        f->uncertain = term->uncertain;
        strcpy(f->path, term->path);
        p = term->body;
    }
    w->next = p;
    return 1;
}

/* As aml_next_raw, but a term that cannot be parsed inside a Device or Scope
   ends only that package: an AML_SKIPPED term gives the bytes left out. */
int acpi_aml_next(struct aml_walk *w, struct aml_term *term)
{
    struct aml_frame *f;
    int r = aml_next_raw(w, term);
    if (r >= 0 || !w->depth) return r;
    f = &w->frame[w->depth];
    term->op = AML_SKIPPED;
    term->branch = f->branch;
    term->uncertain = f->uncertain;
    term->body = w->start;
    term->end = f->end;
    strcpy(term->path, f->path);
    w->next = f->resume;
    w->depth--;
    return 1;
}

/* the bytes of 'what' (n long) anywhere in b .. e */
int acpi_aml_holds(const u8 *b, const u8 *e, const char *what, int n)
{
    for (; e - b >= n; b++)
        if (!memcmp(b, what, n)) return 1;
    return 0;
}

/* Code that runs at load time (If, Else, While) or bytes the walker skipped
   may define any name; their contents are searched, not parsed. */
int acpi_aml_opaque(const struct aml_term *term)
{
    return term->op == AML_SKIPPED || (term->op >= 0xA0 && term->op <= 0xA2);
}

static int aml_holds_hid(const u8 *b, const u8 *e)
{
    return acpi_aml_holds(b, e, (const char *)pnp0c50, 5) || acpi_aml_holds(b, e, "PNP0C50", 7) ||
           acpi_aml_holds(b, e, "ACPI0C50", 8);
}

const char *acpi_aml_last_seg(const char *path)
{
    int n = (int)strlen(path);
    return n ? path + n - 4 : path;
}

int acpi_aml_child(const char *path, const char *parent)
{
    int n = (int)strlen(parent);
    if (!n) return strlen(path) == 4;
    return !strncmp(path, parent, n) && path[n] == '.' && strlen(path + n + 1) == 4;
}

/* Return a definition's NameString and its enclosing byte limit. */
static const u8 *opaque_name(const u8 *p, const u8 **end, int *op)
{
    const u8 *e = *end, *pkg;
    char seg[5];
    int k;

    *op = *p++;
    if (*op == 0x5B) {
        if (p == e || *p < 0x82 || *p > 0x85) return NULL;
        *op = 0x5B00 | *p++;
    }
    switch (*op) {
    case 0x10: case 0x14: case 0x5B82: case 0x5B83: case 0x5B84: case 0x5B85:
        pkg = acpi_aml_pkg_end(p, e, &k);
        if (!pkg) return NULL;
        *end = pkg;
        return p + k;
    case 0x06:
        k = aml_name(p, e, seg);
        return k ? p + k : NULL;
    case 0x08:
        return p;
    }
    return NULL;
}

/* A discovery walk leaves all predicates opaque and needs no further
   lookups. Confirm a Scope's direct child or find a predicate method.
   For a single relative NameSeg the closest visible object shadows
   objects with the same name in ancestor namespaces. */
int acpi_aml_lookup(const char *path, int upward, const char *scope, int method,
                    acpi_aml_reject reject)
{
    static struct aml_walk w;
    static struct aml_term term;
    const char *seg = acpi_aml_last_seg(path);
    int i, best = -1, value = 0, found_method = 0;

    for (i = 0; i < acpi_naml; i++) {
        acpi_aml_walk_init(&w, acpi_aml_tab[i], acpi_aml_len[i]);
        w.discovery = 1;
        w.trusted_scope = scope;
        while (acpi_aml_next(&w, &term) > 0) {
            int op = term.op, n, result;
            if (reject && reject(&term, path)) return -1;
            if (acpi_aml_opaque(&term) && method) {
                const u8 *b;
                for (b = term.body; b < term.end; b++) {
                    const u8 *e = term.end, *name;
                    char last[5];
                    if (*b != 0x14) continue;
                    name = opaque_name(b, &e, &op);
                    if (name && aml_name(name, e, last) && !memcmp(last, seg, 4)) return -1;
                }
                continue;
            }
            if (op != 0x08 && op != 0x14 && op != 0x06 && op != 0x15 &&
                (op < 0x5B82 || op > 0x5B85) && op != 0x5B02 && op != 0x5B01 &&
                op != 0x5B80 && !aml_create_field(op)) continue;
            if (strncmp(acpi_aml_last_seg(term.path), seg, 5)) continue;
            n = (int)strlen(term.path);
            if (strncmp(term.path, path, AML_PATH_SIZE) &&
                (!upward || (n != 4 &&
                 (n >= (int)strlen(path) || strncmp(term.path, path, n - 5) ||
                  path[n - 5] != '.')))) continue;
            if (!method) {
                if (!term.uncertain && op >= 0x5B82 && op <= 0x5B85) return 1;
                continue;
            }
            if (reject) {
                if (term.branch || term.uncertain || best >= 0 ||
                    (op != 0x08 && op != 0x14)) return -1;
                best = n;
                continue;
            }
            if (op == 0x15 && !term.nargs) continue;
            if (term.uncertain || op == 0x06) return -1;
            if (n < best) continue;
            result = op == 0x14 ? term.nargs : op == 0x15 ? -1 : 0;
            if (n == best && op == 0x15) continue;
            if (n == best && value >= 0 && (found_method || op == 0x14)) return -1;
            best = n;
            value = result;
            found_method = op == 0x14;
        }
    }
    if (reject) return best >= 0;
    /* _OSI is predefined by ACPI and normally has no AML Method object. */
    if (method && best < 0 && !strncmp(seg, "_OSI", 5) && (upward || !strncmp(path, seg, AML_PATH_SIZE))) return 1;
    return value;
}

int acpi_aml_u32(const struct aml_term *term, u32 *v)
{
    int n = acpi_aml_const(term->body, term->end, v);
    return n && (n != 9 || !*(const u32 *)(term->body + 5));
}

/* the bit offset and width of field unit 'name' in the Field () at f (5B 81); its region */
static int field_bits(const u8 *f, const u8 *end, const char *name, char *region, u32 *bit, u32 *width)
{
    u32 off = 0, w;
    int k, n;
    const u8 *p, *fe = acpi_aml_pkg_end(f + 2, end, &k);
    if (!fe) return -1;
    p = f + 2 + k;
    n = aml_name(p, fe, region);
    if (!n || fe - p <= n) return -1;
    p += n + 1;                                         /* field flags */
    while (p < fe) {
        if (*p == 0x00) {                               /* reserved bits (Offset ()) */
            if (fe - p < 2 || fe - p - 1 <= (p[1] >> 6)) return -1;
            w = pkglen(p + 1, &k);
            p += 1 + k;
            off += w;
        } else if (*p == 0x01) {                        /* AccessAs */
            if (fe - p < 3) return -1;
            p += 3;
        } else if (*p == 0x03) {                        /* extended AccessAs */
            if (fe - p < 4) return -1;
            p += 4;
        } else if (p + 5 <= fe && acpi_segch(p[0], 1) && acpi_segch(p[1], 0) && acpi_segch(p[2], 0) && acpi_segch(p[3], 0)) {
            if (fe - p - 4 <= (p[4] >> 6)) return -1;
            w = pkglen(p + 4, &k);
            if (!memcmp(p, name, 4)) {
                *bit = off;
                *width = w;
                return 0;
            }
            p += 4 + k;
            off += w;
        } else {
            return -1;                                  /* Connection () and the like */
        }
    }
    return -1;
}

static int field_value(const char *name, const struct span *sp, int nsp, u32 *v, int depth);

/* the base of SystemMemory region 'seg' (OperationRegion 5B 80) in [b, e) */
static int region_in(const u8 *b, const u8 *e, const char *seg, u32 *base, int depth)
{
    const u8 *p;
    char s[5];
    int n, m;
    for (p = b; p + 8 < e; p++) {
        if (p[0] != 0x5B || p[1] != 0x80 || (n = aml_name(p + 2, e, s)) == 0 || memcmp(s, seg, 4)) continue;
        if (e - p <= 2 + n || p[2 + n] != 0) return -1; /* requires SystemMemory */
        if ((m = acpi_aml_const(p + 3 + n, e, base)) != 0) return 0;
        if (depth < 2 && aml_name(p + 3 + n, e, s) &&
            (!field_value(s, NULL, 0, base, depth + 1) || !acpi_name_int(s, base)))
            return 0;
        return -1;
    }
    return -1;
}

/* the physical address and width of field unit 'name': first in the spans, then anywhere */
static int field_addr(const char *name, const struct span *sp, int nsp, u32 *phys, u32 *width, int depth)
{
    int i, pass;
    aml_load();
    for (pass = 0; pass < 2; pass++) {
        int cnt = pass ? acpi_naml : nsp;
        for (i = 0; i < cnt; i++) {
            const u8 *b = pass ? acpi_aml_tab[i] : sp[i].b, *e = pass ? acpi_aml_tab[i] + acpi_aml_len[i] : sp[i].e, *p;
            for (p = b; p + 8 < e; p++) {
                char region[5];
                u32 bit, base;
                int j;
                if (p[0] != 0x5B || p[1] != 0x81 || field_bits(p, e, name, region, &bit, width)) continue;
                /* the region: in the same spans first */
                for (j = 0; j < nsp; j++)
                    if (!region_in(sp[j].b, sp[j].e, region, &base, depth)) break;
                if (j == nsp) {
                    for (j = 0; j < acpi_naml; j++)
                        if (!region_in(acpi_aml_tab[j], acpi_aml_tab[j] + acpi_aml_len[j], region, &base, depth)) break;
                    if (j == acpi_naml) return -1;
                }
                if ((bit & 7) || base > 0xFFFFFFFFUL - bit / 8) return -1;
                *phys = base + bit / 8;
                return 0;
            }
        }
    }
    return -1;
}

/* the current value of field unit 'name' (at most 32 bits) */
static int field_value(const char *name, const struct span *sp, int nsp, u32 *v, int depth)
{
    u32 phys, width;
    u8 *m;
    if (field_addr(name, sp, nsp, &phys, &width, depth) || !width || !phys) return -1;
    m = plat_mmio(phys, 4);
    if (!m) return -1;
    *v = width >= 32 ? *(volatile u32 *)m : *(volatile u32 *)m & ((1UL << width) - 1);
    return 0;
}

/* the value _CRS stores into the dword at byte 'idx' of buffer 'buf' (CreateDWordField /
   Store), 0 when found */
static int crs_store(const struct span *sp, int nsp, const char *buf, u32 idx, u32 *v)
{
    int i, j, n, m;
    const u8 *p, *q;
    char s[5], fld[5], src[5];
    u32 x;
    for (i = 0; i < nsp; i++)
        for (p = sp[i].b; p + 8 < sp[i].e; p++) {
            if (p[0] != 0x8A || (n = aml_name(p + 1, sp[i].e, s)) == 0 || memcmp(s, buf, 4)) continue;
            if ((m = acpi_aml_const(p + 1 + n, sp[i].e, &x)) == 0 || x != idx) continue;
            if (!aml_name(p + 1 + n + m, sp[i].e, fld)) continue;
            /* Store (source, field) */
            for (j = 0; j < nsp; j++)
                for (q = sp[j].b; q + 6 < sp[j].e; q++) {
                    int a;
                    if (q[0] != 0x70) continue;
                    if ((a = acpi_aml_const(q + 1, sp[j].e, &x)) != 0) {
                        src[0] = 0;
                    } else if ((a = aml_name(q + 1, sp[j].e, src)) == 0) {
                        continue;
                    }
                    if (!aml_name(q + 1 + a, sp[j].e, s) || memcmp(s, fld, 4)) continue;
                    if (!src[0]) {
                        *v = x;
                        return 0;
                    }
                    if (!field_value(src, sp, nsp, v, 0) || !acpi_name_int(src, v)) return 0;
                }
        }
    return -1;
}

/* the template buffer around descriptor q: Name (xxxx, Buffer ()) - its name and data */
static const u8 *tmpl_of(const u8 *b, const u8 *q, char *name)
{
    const u8 *r;
    for (r = q - 1; r >= b + 5 && r + 512 > q; r--) {
        u32 pl, sz;
        int k, m;
        const u8 *data;
        if (r[0] != 0x11 || r[-5] != 0x08) continue;
        pl = pkglen(r + 1, &k);
        m = acpi_aml_const(r + 1 + k, q, &sz);
        if (!m) continue;
        data = r + 1 + k + m;
        if (data > q || q + 12 > r + 1 + pl || !aml_name(r - 4, r, name)) continue;
        return data;
    }
    return NULL;
}

int acpi_dev_mem(const char *path, u32 *base, u32 *len, int max)
{
    struct span sp[4];
    int nsp, i, n = 0;
    char seg[5];
    path_seg(path, seg);
    nsp = dev_spans(seg, sp, 4);
    if (!nsp) return -1;
    for (i = 0; i < nsp; i++) {
        const u8 *p = sp[i].b, *e = sp[i].e, *nd;
        while (p + 12 <= e && n < max) {
            const u8 *data;
            char buf[5];
            u32 v;
            if ((nd = dev_at(p, e)) != NULL) {          /* child devices have their own */
                p = nd;
                continue;
            }
            if (p[0] != 0x86 || p[1] != 0x09 || p[2] != 0x00 || p[3] > 1) {
                p++;
                continue;
            }
            base[n] = *(const u32 *)(p + 4);
            len[n] = *(const u32 *)(p + 8);
            data = tmpl_of(sp[i].b, p, buf);
            if (data) {
                if (!crs_store(sp, nsp, buf, (u32)(p - data) + 4, &v) && v && v != 0xFFFFFFFFUL) base[n] = v;
                if (!crs_store(sp, nsp, buf, (u32)(p - data) + 8, &v) && v && v != 0xFFFFFFFFUL) len[n] = v;
            }
            n++;
            p += 12;
        }
    }
    return n;
}

int acpi_dev_irqs(const char *path)
{
    struct span sp[4];
    int nsp, i, n = 0;
    char seg[5];
    path_seg(path, seg);
    nsp = dev_spans(seg, sp, 4);
    if (!nsp) return -1;
    for (i = 0; i < nsp; i++) {
        const u8 *p = sp[i].b, *e = sp[i].e, *nd;
        while (p + 9 <= e) {
            if ((nd = dev_at(p, e)) != NULL) {
                p = nd;
                continue;
            }
            /* Extended Interrupt: 89 len16 flags count irq[count] */
            if (p[0] == 0x89 && p[2] == 0 && p[4] >= 1 && p[1] >= 2 + 4 * p[4] && p[1] <= 2 + 4 * p[4] + 40) {
                n += p[4];
                p += 3 + p[1];
                continue;
            }
            p++;
        }
    }
    return n;
}

int acpi_dev_field(const char *path, const char *name, u32 *phys)
{
    struct span sp[4];
    int nsp, i;
    u32 width;
    char seg[5];
    const u8 *p;
    path_seg(path, seg);
    nsp = dev_spans(seg, sp, 4);
    /* the field must be the device's own */
    for (i = 0; i < nsp; i++)
        for (p = sp[i].b; p + 8 < sp[i].e; p++) {
            char region[5];
            u32 bit;
            if (p[0] == 0x5B && p[1] == 0x81 && !field_bits(p, sp[i].e, name, region, &bit, &width))
                return field_addr(name, sp, nsp, phys, &width, 0);
        }
    return -1;
}

#include "../acpiident/acpi_single_return.inc"

int acpi_dev_const(const char *path, const char *name, u32 *v)
{
    struct span sp[4];
    int nsp, i, k;
    char seg[5];
    path_seg(path, seg);
    nsp = dev_spans(seg, sp, 4);
    for (i = 0; i < nsp; i++) {
        const u8 *p = sp[i].b, *e = sp[i].e, *nd;
        while (p + 6 < e) {
            if ((nd = dev_at(p, e)) != NULL) {          /* child devices have their own */
                p = nd;
                continue;
            }
            if (p[0] == 0x08 && !memcmp(p + 1, name, 4) && acpi_aml_const(p + 5, e, v)) return 0;
            if (p[0] == 0x14) {                         /* Method: PkgLength, name, flags, body */
                u32 pl = pkglen(p + 1, &k);
                const u8 *me = p + 1 + pl, *b = p + 1 + k + 5;
                if (pl > 6 && me <= e && !memcmp(p + 1 + k, name, 4) && acpi_segch(p[1 + k], 1)) {
                    /* the body is a single Return (constant) */
                    const u8 *value = acpi_single_return(b, me);
                    if (value && acpi_aml_const(value, me, v)) return 0;
                    return -1;
                }
            }
            p++;
        }
    }
    return -1;
}

int acpi_dev_irq(const char *path, u32 *irq)
{
    struct span sp[4];
    int nsp, i;
    char seg[5];
    path_seg(path, seg);
    nsp = dev_spans(seg, sp, 4);
    for (i = 0; i < nsp; i++) {
        const u8 *p = sp[i].b, *e = sp[i].e, *nd;
        while (p + 9 <= e) {
            if ((nd = dev_at(p, e)) != NULL) {
                p = nd;
                continue;
            }
            if (p[0] == 0x89 && p[2] == 0 && p[4] >= 1 && p[1] >= 2 + 4 * p[4] && p[1] <= 2 + 4 * p[4] + 40) {
                *irq = *(const u32 *)(p + 5);
                return 0;
            }
            p++;
        }
    }
    return -1;
}

int acpi_dev_prop(const char *path, const char *key, u32 *v)
{
    struct span sp[4];
    int nsp, i;
    char seg[5];
    path_seg(path, seg);
    nsp = dev_spans(seg, sp, 4);
    for (i = 0; i < nsp; i++) {
        const u8 *p = prop_val(sp[i].b, sp[i].e, key);
        if (p && acpi_aml_const(p, sp[i].e, v)) return 0;
    }
    return -1;
}

int acpi_dev_pkg(const char *path, const char *name, u32 *v, int n)
{
    struct span sp[4];
    int nsp, i, k, c, got;
    char seg[5];
    const u8 *p, *q, *e;
    path_seg(path, seg);
    nsp = dev_spans(seg, sp, 4);
    for (i = 0; i < nsp; i++)
        for (p = sp[i].b; p + 8 < sp[i].e; p++) {
            if (p[0] != 0x08 || memcmp(p + 1, name, 4) || p[5] != 0x12) continue;
            e = p + 6 + pkglen(p + 6, &k);
            if (e > sp[i].e) continue;
            q = p + 6 + k;
            c = *q++;
            for (got = 0; got < c && got < n; got++) {
                int m = acpi_aml_const(q, e, &v[got]);
                if (!m) break;
                q += m;
            }
            return got;
        }
    return -1;
}

/* ---------------------------------------------------------------- HID over I2C devices
   Every Device () whose _HID or _CID is PNP0C50 / ACPI0C50 (string or EISA id, as Name or as
   the value a Method returns): its I2cSerialBus addresses (alternatives of several resource
   templates included), its GpioInt line and the address of its HID descriptor, which _DSM
   function 1 of the HID over I2C UUID returns. */

/* ToUUID ("3cdff6f7-4267-4555-ad05-b30a3d8938de") */
static const u8 hid_dsm_uuid[16] = {
    0xF7, 0xF6, 0xDF, 0x3C, 0x67, 0x42, 0x55, 0x45, 0xAD, 0x05, 0xB3, 0x0A, 0x3D, 0x89, 0x38, 0xDE
};

static int has_hidi2c(const u8 *b, const u8 *e, int strict)
{
    const u8 *p;
    /* Keep the legacy scanner's lookahead for DOS and 3.x. */
    for (p = b; e - p >= (strict ? 5 : 9); p++) {
        if (p[0] == 0x5B && p[1] == 0x82) break;
        if (!memcmp(p, pnp0c50, 5) ||
            (e - p >= 8 && !memcmp(p, "PNP0C50", 8)) ||
            (e - p >= 9 && !memcmp(p, "ACPI0C50", 9))) return 1;
    }
    return 0;
}

#if PLAT_ACPI_IDENT_ENABLED
#include "../acpiident/acpi_ident.inc"
#endif

/* the value of an operand: a constant, or Name (seg, constant) in the device, else anywhere;
   a field unit of the device's SystemMemory region last */
static int operand_val(const char *dev, const u8 *p, const u8 *pe, const u8 *db, const u8 *de, u32 *v)
{
    char seg[5];
    int i;
    u32 phys;
    if (acpi_aml_const(p, pe, v)) return 0;
    if (!aml_name(p, pe, seg)) return -1;
    for (i = -1; i < acpi_naml; i++) {
        const u8 *b = i < 0 ? db : acpi_aml_tab[i], *e = i < 0 ? de : acpi_aml_tab[i] + acpi_aml_len[i], *q;
        for (q = b; q + 6 < e; q++)
            if (q[0] == 0x08 && !memcmp(q + 1, seg, 4) && acpi_aml_const(q + 5, e, v)) return 0;
    }
    if (!acpi_dev_field(dev, seg, &phys) && phys) {
        u8 *m = plat_mmio(phys, 2);
        if (m) {
            *v = m[0];
            return 0;
        }
    }
    return -1;
}

/* the HID descriptor register: Return (x) after "Arg2 == One" (also through ToInteger and
   the _T_n temporaries of Switch) behind the UUID, or the last argument of a helper method
   called with (Arg0, Arg1, Arg2, Arg3, x); 0xFFFF when not found */
static u16 dsm_descreg(const char *dev, const u8 *b, const u8 *e)
{
    const u8 *p, *q, *u = NULL;
    u32 v;
    for (p = b; p + 16 < e && !u; p++) {
        if (p[0] == 0x5B && p[1] == 0x82) break;
        if (!memcmp(p, hid_dsm_uuid, 16)) u = p + 16;
    }
    if (!u) return 0xFFFF;
    for (p = u; p + 3 < e && p < u + 600; p++) {
        int n = 0;
        if (p + 4 < e && p[0] == 0x68 && p[1] == 0x69 && p[2] == 0x6A && p[3] == 0x6B)
            if (!operand_val(dev, p + 4, e, b, e, &v) && v < 0x10000UL) return (u16)v;
        if (p[0] != 0x93) continue;
        q = p + 1;
        if (q[0] == 0x99 && q[1] == 0x6A && q[2] == 0x00) n = 3;
        else if (q[0] == 0x6A) n = 1;
        else if (q[0] == '_' && q[1] == 'T' && q[2] == '_') n = 4;
        if (!n || e - q <= n || q[n] != 0x01) continue;
        for (q += n + 1; q + 1 < e && q < p + 24; q++)
            if (q[0] == 0xA4) {
                if (!operand_val(dev, q + 1, e, b, e, &v) && v < 0x10000UL) return (u16)v;
                break;
            }
    }
    return 0xFFFF;
}


static void hid_resources(struct acpi_hidi2c *d, const u8 *q, const u8 *end, int strict, u32 *rates)
{
    for (; end - q >= 6; q++) {
        if (q[0] == 0x5B && q[1] == 0x82 && !strict) break;
        if (strict && ((q[0] == 0x5B && q[1] == 0x82) || q[0] == 0x10)) {
            const u8 *pkg = q + (q[0] == 0x10 ? 1 : 2), *child;
            char seg[5];
            int k;
            child = acpi_aml_pkg_end(pkg, end, &k);
            if (child && aml_name(pkg + k, child, seg)) {
                q = child - 1;
                continue;
            }
        }
        if (q[0] == 0x8E && q[5] == 1) {                  /* I2cSerialBus */
            u32 dl = q[1] | (q[2] << 8), tl, sp, a;
            u16 ad;
            const u8 *path, *last, *z;
            if (dl < 15 || dl > 200 || dl + 3 > (u32)(end - q)) {
                if (strict) d->incomplete = 1;
                continue;
            }
            tl = q[10] | (q[11] << 8);
            sp = *(const u32 *)(q + 12);
            ad = *(const u16 *)(q + 16);
            if (tl < 6 || 12 + tl >= 3 + dl || sp < 10000UL || sp > 3400000UL ||
                ad < 0x08 || ad > 0x77 || (q[7] & 1)) {
                if (strict) d->incomplete = 1;
                continue;
            }
            path = q + 12 + tl;
            last = q + 3 + dl;
            for (z = path; z < last && *z; z++) ;
            if (strict) {
                if (z == last || z == path || z - path >= (int)sizeof(d->bus)) {
                    d->incomplete = 1;
                    continue;
                }
                for (a = 0; a < d->nresource; a++)
                    if (d->resource[a].addr == ad && !strncmp(d->resource[a].path, (const char *)path, sizeof(d->bus))) break;
                if (a == ARRAY_SIZE(d->resource)) d->incomplete = 1;
                else if (a == d->nresource) {
                    d->resource[a].addr = ad;
                    memcpy(d->resource[d->nresource++].path, path, z - path + 1);
                    if (rates) rates[a] = sp;
                } else if (rates && rates[a] != sp) {
                    rates[a] = 0;
                }
            }
            for (a = 0; a < d->naddr && d->addr[a] != ad; a++) ;
            if (a == d->naddr && d->naddr < ARRAY_SIZE(d->addr)) d->addr[d->naddr++] = ad;
            if (!d->bus[0]) {
                u32 bytes = (u32)(z - path);
                if (bytes >= sizeof(d->bus)) bytes = sizeof(d->bus) - 1;
                memcpy(d->bus, path, bytes);
                d->bus[bytes] = 0;
                d->speed = sp;
            }
            q = last - 1;
        } else if (q[0] == 0x8C && q[3] == 1 && q[4] == 0 && !d->gctl[0]) { /* GpioInt */
            u32 dl = q[1] | (q[2] << 8), pt, rs, bytes;
            const u8 *path, *z, *last;
            if (dl < 22 || dl > 200 || dl + 3 > (u32)(end - q)) continue;
            pt = q[14] | (q[15] << 8);
            rs = q[17] | (q[18] << 8);
            if (pt + 2 > 3 + dl || rs >= 3 + dl) continue;
            last = q + 3 + dl;
            path = q + rs;
            for (z = path; z < last && *z; z++) ;
            bytes = (u32)(z - path);
            if (bytes >= sizeof(d->gctl)) bytes = sizeof(d->gctl) - 1;
            d->gpin = *(const u16 *)(q + pt);
            d->gflags = q[7];
            memcpy(d->gctl, path, bytes);
            d->gctl[bytes] = 0;
            q = last - 1;
        }
    }
}

/* Scope extensions can supply HID identity for a Device in another table. */
static int hid_scope_index(u8 candidates[256])
{
    int i, complete = 1;
    for (i = 0; i < acpi_naml; i++) {
        static struct aml_walk w;
        static struct aml_term term;
        int r;
        acpi_aml_walk_init(&w, acpi_aml_tab[i], acpi_aml_len[i]);
        while ((r = acpi_aml_next(&w, &term)) > 0) {
            if (acpi_aml_opaque(&term) && aml_holds_hid(term.body, term.end)) complete = 0;
            if (term.op == 0x10 && term.path[0] && has_hidi2c(term.body, term.end, 1))
                candidates[(u8)*acpi_aml_last_seg(term.path)] = 1;
        }
        if (r < 0) complete = 0;
    }
    return complete;
}

static void hid_identity(struct acpi_hidi2c *d, const char *seg, const u8 *body, const u8 *end)
{
    const u8 *q;
    memset(d, 0, sizeof(*d));
    memcpy(d->seg, seg, 5);
    d->descreg = 0xFFFF;
    for (q = body; end - q >= 6; q++) {
        if (q[0] == 0x5B && q[1] == 0x82) break;
        if (q[0] == 0x08 && !memcmp(q + 1, "_HID", 4)) {
            name_id(q + 5, end, d->hid);
            break;
        }
    }
}

static void hid_log(const struct acpi_hidi2c *d)
{
    DBG("acpi: HID over I2C %s (%s) at %02x on %s, descriptor %04x, GpioInt %s %u (%02x)\n", d->seg,
        d->hid, d->addr[0], d->bus, d->descreg, d->gctl[0] ? d->gctl : "-", d->gpin, d->gflags);
}

int acpi_hid_i2c(struct acpi_hidi2c *out, int max)
{
    int i, n = 0;
    aml_load();
    for (i = 0; i < acpi_naml; i++) {
        const u8 *t = acpi_aml_tab[i], *limit = t + acpi_aml_len[i], *p;
        for (p = t; limit - p >= 2 && n < max; p++) {
            const u8 *body, *end;
            struct acpi_hidi2c *d = &out[n];
            char seg[5];
            int k, nn;
            if (p[0] != 0x5B || p[1] != 0x82) continue;
            end = acpi_aml_pkg_end(p + 2, limit, &k);
            if (!end || !(nn = aml_name(p + 2 + k, end, seg))) continue;
            body = p + 2 + k + nn;
            if (!has_hidi2c(body, end, 0)) continue;
            hid_identity(d, seg, body, end);
            hid_resources(d, body, end, 0, NULL);
            if (!d->naddr) continue;
            d->descreg = dsm_descreg(seg, body, end);
            hid_log(d);
            n++;
            p = end - 1;
        }
    }
    return n;
}

/* A controller that only the reading with sums finds, without _ADR and without a
   fixed window: the kind the lookup of record 0011 is for. Leaves the sums on. */
static int only_with_sums(const char *path)
{
    char hid[9];
    u32 adr, base, len;
    int bus0, r;
    region_sums = 0;
    r = acpi_i2c_path(path, hid, &adr, &bus0, &base, &len);
    region_sums = 1;
    return r && !acpi_i2c_path(path, hid, &adr, &bus0, &base, &len) && adr == 0xFFFFFFFFUL && !base;
}

#if PLAT_ACPI_IDENT_ENABLED
int acpi_hid_i2c_discover_ident(struct acpi_hidi2c *out, int max, u32 (*rates)[4],
                              struct acpi_ident_node *nodes)
#else
int acpi_hid_i2c_discover(struct acpi_hidi2c *out, int max, u32 (*rates)[4])
#endif
{
    u8 candidates[256] = {0};
    int i, k, n = 0, first = 0, tables_complete, inventory_complete;
    const u8 *found[16];
    aml_load();
    tables_complete = acpi_naml < (int)ARRAY_SIZE(acpi_aml_tab);
    sums_met = 0;
    inventory_complete = hid_scope_index(candidates);
#if PLAT_ACPI_IDENT_ENABLED
    if (nodes) memset(nodes, 0xff, max * sizeof(*nodes));
#endif
again:
    for (i = 0; i < acpi_naml && n < max; i++) {
        static struct aml_walk w;
        static struct aml_term term;
        acpi_aml_walk_init(&w, acpi_aml_tab[i], acpi_aml_len[i]);
        while (n < max && acpi_aml_next(&w, &term) > 0) {
            struct acpi_hidi2c *d = &out[n];
            struct span sp[4];
            const char *seg = acpi_aml_last_seg(term.path);
            int body_hid, scope_hid = 0, s, ns;
            if (term.op != 0x5B82 || !*seg) continue;
            for (k = 0; k < first && found[k] != term.body; k++) ;
            if (k < first) continue;
            body_hid = has_hidi2c(term.body, term.end, 1);
            if (!body_hid && !candidates[(u8)seg[0]]) continue;
            ns = acpi_unique_device(term.path, sp, ARRAY_SIZE(sp), &scope_hid, term.branch);
            if (!body_hid && !scope_hid) continue;
            hid_identity(d, seg, term.body, term.end);
            if (rates) memset(rates[n], 0, sizeof(rates[n]));
            if (ns && tables_complete) {
                /* Keep the Device body first for its usual descriptor and GPIO hints. */
                hid_resources(d, term.body, term.end, 1, rates ? rates[n] : NULL);
                d->descreg = dsm_descreg(seg, term.body, term.end);
                for (s = 0; s < ns; s++) {
                    if (sp[s].b == term.body) continue;
                    hid_resources(d, sp[s].b, sp[s].e, 1, rates ? rates[n] : NULL);
                    if (d->descreg == 0xFFFF) d->descreg = dsm_descreg(seg, sp[s].b, sp[s].e);
                }
                if (term.branch && !d->nresource) d->incomplete = 1;
            } else d->incomplete = 1;
            if (region_sums && (d->incomplete || !d->nresource || !only_with_sums(d->resource[0].path))) continue;
            if (n < (int)ARRAY_SIZE(found)) found[n] = term.body;
            hid_log(d);
#if PLAT_ACPI_IDENT_ENABLED
            if (nodes && !d->incomplete && d->nresource) {
                nodes[n].table = i;
                nodes[n].offset = (u32)(w.start - acpi_aml_tab[i]);
            }
#endif
            n++;
        }
    }
    /* A region with a sum for its base hides the rest of its Device. Only where one was
       met the tables are read once more, for the devices on such controllers alone. */
    if (!region_sums && sums_met && n <= (int)ARRAY_SIZE(found)) {
        first = n;
        region_sums = 1;
        goto again;
    }
    region_sums = 0;
    if ((!tables_complete || !inventory_complete) && n < max) {
        memset(&out[n], 0, sizeof(out[n]));
        out[n++].incomplete = 1;
    }
    return n;
}

#if PLAT_ACPI_IDENT_ENABLED
int acpi_hid_i2c_discover(struct acpi_hidi2c *out, int max, u32 (*rates)[4])
{
    return acpi_hid_i2c_discover_ident(out, max, rates, NULL);
}
#endif

int acpi_hid_i2c_owner(struct acpi_hidi2c *out, int max)
{
    return acpi_hid_i2c_discover(out, max, NULL);
}

/* A fixed Memory32 descriptor in a literal _CRS resource buffer. Dynamic
   SystemMemory fields are deliberately left to the legacy AML reader. */
static void fixed_crs(const u8 *p, const u8 *end, u32 *base, u32 *len)
{
    u32 pl, size;
    int k, n;
    const u8 *pkg = p + 1;
    if (p + 2 > end || *p != 0x11 || p + 2 + (p[1] >> 6) > end) return;
    pl = pkglen(pkg, &k);
    if (pl > (u32)(end - pkg) || pl <= (u32)k) return;
    end = pkg + pl;
    p = pkg + k;
    n = acpi_aml_const(p, end, &size);
    if (!n || size > (u32)(end - p - n)) return;
    p += n;
    end = p + size;
    while (p < end && *p != 0x79) {
        u32 bytes = 1 + (*p & 7);
        if (*p & 0x80) {
            if (end - p < 3) return;
            bytes = 3U + p[1] + ((u32)p[2] << 8);
        }
        if (bytes > (u32)(end - p)) return;
        if (*p == 0x86 && bytes == 12 && p[3] <= 1) {
            *base = *(const u32 *)(p + 4);
            *len = *(const u32 *)(p + 8);
            return;
        }
        p += bytes;
    }
}

static int property_name(const char *seg)
{
    return !strncmp(seg, "_ADR", 5) || !strncmp(seg, "_HID", 5) || !strncmp(seg, "_CRS", 5) ||
           !strncmp(seg, "_BBN", 5) || !strncmp(seg, "_SEG", 5);
}

/* Opaque bytes may contain false positives. Require a definition opcode
   and a bounded NameString so mere references do not poison ownership. */
static int opaque_defines_device(const u8 *p, const u8 *end, const char *seg)
{
    for (; p < end; p++) {
        const u8 *e = end, *name;
        char last[5];
        int op;
        if (*p != 0x5B && *p != 0x06) continue;
        name = opaque_name(p, &e, &op);
        if (name && aml_name(name, e, last) && !memcmp(last, seg, 4)) return 1;
    }
    return 0;
}

static int opaque_defines_prop(const struct aml_term *term, const char *path)
{
    const u8 *p, *end = term->end, *scope_end[16];
    int depth = 0, scope_match[17] = {0};
    const char *seg = acpi_aml_last_seg(path);
    int n = (int)strlen(path);
    int same = !strncmp(term->path, path, AML_PATH_SIZE);
    int levels = 0;
    if (!strncmp(term->path, path, n) && term->path[n] == '.')
        for (p = (const u8 *)term->path + n; *p; p++) if (*p == '.') levels++;

    for (p = term->body; p < end; p++) {
        const u8 *e = end, *name, *first;
        char last[5];
        int op, k, match_depth;
        while (depth && p >= scope_end[depth - 1]) depth--;
        match_depth = scope_match[depth];
        if (*p != 0x06 && *p != 0x08 && *p != 0x10 && *p != 0x14 && *p != 0x5B) continue;
        name = opaque_name(p, &e, &op);
        if (!name || !(k = aml_name(name, e, last))) continue;
        if (op == 0x10 || (op >= 0x5B82 && op <= 0x5B85)) {
            /* Track the TermList inside a matching Scope separately from
               nested devices' properties. Never extend an enclosing package. */
            int matches = op == 0x10 && !strncmp(last, seg, 5);
            if (depth + 1 < (int)ARRAY_SIZE(scope_match) && (!depth || e <= scope_end[depth - 1])) {
                scope_end[depth++] = e;
                scope_match[depth] = matches ? depth : match_depth;
            } else if (matches || match_depth || levels) return 1;
            continue;
        }
        if (!property_name(last)) {
            /* Skip a recognizable Name initializer so its bytes cannot
               masquerade as a Scope and hide the next property. */
            if (op == 0x08 && (!depth || name + k <= scope_end[depth - 1])) {
                const u8 *next = acpi_aml_arg(name + k, depth ? scope_end[depth - 1] : end,
                                         term->path, 0);
                if (next) p = next - 1;
            }
            continue;
        }
        first = name;
        if (*first == '\\') first++;
        while (*first == '^') first++;
        if (name + k - first == 4) {
            if (same || (match_depth && (depth == match_depth ||
                (*name == '^' && first - name == depth - match_depth))) ||
                (levels && *name == '^' &&
                 (first - name == levels + depth || first - name == levels || term->uncertain))) return 1;
        } else if (name + k - first > 8 && !memcmp(name + k - 8, seg, 4)) {
            return 1;
        }
    }
    return 0;
}

/* Both device scans finish before starting the next namespace lookup. */
struct aml_walk acpi_device_walk;
struct aml_term acpi_device_term;

/* Count final-segment matches even when the namespace paths differ. */
int acpi_unique_device(const char *path, struct span *sp, int max, int *scope_hid, const u8 *branch)
{
    const char *seg = acpi_aml_last_seg(path);
    int i, found = 0, n = 0, ambiguous = 0;
    for (i = 0; i < acpi_naml; i++) {
        int r;
        acpi_aml_walk_init(&acpi_device_walk, acpi_aml_tab[i], acpi_aml_len[i]);
        while ((r = acpi_aml_next(&acpi_device_walk, &acpi_device_term)) > 0) {
            if (acpi_aml_opaque(&acpi_device_term)) {
                if (opaque_defines_device(acpi_device_term.body, acpi_device_term.end, seg) ||
                    (scope_hid && opaque_defines_prop(&acpi_device_term, path))) ambiguous = 1;
                continue;
            }
            if (scope_hid && acpi_device_term.branch && acpi_device_term.branch != branch && acpi_aml_child(acpi_device_term.path, path) &&
                (acpi_device_term.op == 0x08 || acpi_device_term.op == 0x14 || acpi_device_term.op == 0x06) &&
                property_name(acpi_aml_last_seg(acpi_device_term.path))) ambiguous = 1;
            if (strncmp(acpi_aml_last_seg(acpi_device_term.path), seg, 4)) continue;
            if (acpi_device_term.op == 0x06 || (acpi_device_term.op >= 0x5B83 && acpi_device_term.op <= 0x5B85)) ambiguous = 1;
            if (acpi_device_term.op != 0x10 && acpi_device_term.op != 0x5B82) continue;
            if (acpi_device_term.uncertain) {
                ambiguous = 1;
                continue;
            }
            if (strncmp(acpi_device_term.path, path, AML_PATH_SIZE)) {
                if (acpi_device_term.op == 0x5B82 || !acpi_device_term.branch) ambiguous = 1;
                continue;
            }
            if (acpi_device_term.op == 0x5B82) {
                if (found) ambiguous = 1;
                found = 1;
            } else if (scope_hid && has_hidi2c(acpi_device_term.body, acpi_device_term.end, 1)) {
                *scope_hid = 1;
            }
            if (n < max) {
                sp[n].b = acpi_device_term.body;
                sp[n++].e = acpi_device_term.end;
            } else ambiguous = 1;
        }
        if (r < 0) ambiguous = 1;
    }
    return found && !ambiguous ? n : 0;
}

/* Executable AML can modify a literal resource template. Keep the
   conservative CreateField check inside opaque executable packages. */
static int code_creates_field(const u8 *p, const u8 *end)
{
    for (; p < end; p++)
        if (aml_create_field(*p) || (end - p >= 2 && p[0] == 0x5B && p[1] == 0x13))
            return 1;
    return 0;
}

/* a term under a guessed Scope path whose parent's last NameSeg is that of path */
static int uncertain_child(const char *term_path, const char *path)
{
    int n = (int)strlen(term_path);
    return n >= 9 && !strncmp(term_path + n - 9, acpi_aml_last_seg(path), 4);
}

int acpi_read_namespace_props(const char *path, struct aml_props *v, int bridge,
                                acpi_aml_visit visit, void *context)
{
    int i;
    memset(v, 0, sizeof(*v));
    v->adr = 0xFFFFFFFFUL;
    v->fixed = v->valid = 1;
    for (i = 0; i < acpi_naml; i++) {
        static struct aml_walk w;
        static struct aml_term term;
        int r;
        const char *name;
        acpi_aml_walk_init(&w, acpi_aml_tab[i], acpi_aml_len[i]);
        while ((r = acpi_aml_next(&w, &term)) > 0) {
            if (visit) visit(&w, &term, path, context);
            if (acpi_aml_opaque(&term)) {
                if (!bridge && !strncmp(term.path, path, AML_PATH_SIZE) &&
                    code_creates_field(term.body, term.end)) v->fixed = 0;
                if (opaque_defines_prop(&term, path)) v->valid = 0;
                continue;
            }
            if (term.uncertain && uncertain_child(term.path, path)) v->valid = 0;
            if (!acpi_aml_child(term.path, path) || term.op == 0x15) continue;
            name = acpi_aml_last_seg(term.path);
            if (term.branch && property_name(name)) {
                v->valid = 0;
                continue;
            }
            if (!strncmp(name, "_HID", 5) && (bridge || term.op == 0x08) &&
                (v->hid[0] || term.op != 0x08 || !name_id(term.body, term.end, v->hid))) v->valid = 0;
            if (bridge) {
                if (!strncmp(name, "_BBN", 5) &&
                    (v->have_bbn++ || term.op != 0x08 || !acpi_aml_u32(&term, &v->bbn))) v->valid = 0;
                if (!strncmp(name, "_SEG", 5) &&
                    (v->have_segment++ || term.op != 0x08 || !acpi_aml_u32(&term, &v->segment))) v->valid = 0;
                continue;
            }
            if (!strncmp(name, "_ADR", 5) &&
                (v->have_adr++ || term.op != 0x08 || !acpi_aml_u32(&term, &v->adr) ||
                 v->adr == 0xFFFFFFFFUL)) v->valid = 0;
            if (!strncmp(name, "_CRS", 5)) {
                if (v->have_crs++) v->valid = 0;
                if (term.op == 0x08) fixed_crs(term.body, term.end, &v->base, &v->len);
                else v->fixed = 0;
            }
            if (aml_create_field(term.op) ||
                (term.op == 0x14 && code_creates_field(term.body, term.end))) v->fixed = 0;
        }
        if (r < 0) return 0;
    }
    if (!v->fixed) v->base = v->len = 0;
    return v->valid;
}

/* A Device with Name (_ADR, adr): 0 when found; up holds its namespace
   ancestors' addresses (0xFFFFFFFF when unknown). */
int acpi_find_adr(u32 adr, u32 *up, int n)
{
    struct span sp[32];
    struct aml_props v;
    char path[AML_PATH_SIZE];
    int i;
    aml_load();
    for (i = 0; i < n; i++) up[i] = 0xFFFFFFFFUL;
    if (adr == 0xFFFFFFFFUL || acpi_naml == (int)ARRAY_SIZE(acpi_aml_tab)) return -1;
    for (i = 0; i < acpi_naml; i++) {
        static struct aml_walk w;
        static struct aml_term term;
        int r, j;
        u32 a;
        acpi_aml_walk_init(&w, acpi_aml_tab[i], acpi_aml_len[i]);
        while ((r = acpi_aml_next(&w, &term)) > 0) {
            if (term.op != 0x08 || strncmp(acpi_aml_last_seg(term.path), "_ADR", 5) ||
                !acpi_aml_u32(&term, &a) || a != adr || strlen(term.path) < 9) continue;
            strcpy(path, term.path);
            path[strlen(path) - 5] = 0;
            if (!acpi_unique_device(path, sp, ARRAY_SIZE(sp), NULL, NULL) ||
                !acpi_read_namespace_props(path, &v, 0, NULL, NULL) || v.adr != adr) continue;
            for (j = 0; j < n && strlen(path) >= 9; j++) {
                path[strlen(path) - 5] = 0;
                if (acpi_unique_device(path, sp, ARRAY_SIZE(sp), NULL, NULL) &&
                    acpi_read_namespace_props(path, &v, 0, NULL, NULL)) up[j] = v.adr;
            }
            return 0;
        }
    }
    return -1;
}

/* An absolute path with every segment padded to four characters; parent is
   the dot before the last segment, NULL for a single segment. */
int acpi_canonical_path(const char *path, char canonical[AML_PATH_SIZE], char **parent)
{
    char *out = canonical;
    *parent = NULL;
    /* A relative resource cannot be resolved without its declaring scope. */
    if (*path++ != '\\') return -1;
    while (*path) {
        int n = 0;
        if (out + 5 > canonical + AML_PATH_SIZE) return -1;
        while (*path && *path != '.') {
            if (n == 4 || !acpi_segch((u8)*path, n == 0)) return -1;
            *out++ = *path++;
            n++;
        }
        if (!n) return -1;
        while (n++ < 4) *out++ = '_';
        if (*path) {
            *parent = out;
            *out++ = *path++;
            if (!*path) return -1;
        }
    }
    *out = 0;
    return out == canonical ? -1 : 0;
}

/* The device's own statements: the next byte of a span, over child devices. */
static const u8 *own_step(const u8 *p, const u8 *e)
{
    const u8 *child = dev_at(p, e);
    return child ? child : p + 1;
}

static int sysmem_field(const char *name, u32 *v, int depth);

/* Name (name, number), wherever the tables have it: 1 with its value, 0
   without one, -1 when it is no 32-bit number or has two values */
static int named_number(const char *name, u32 *v)
{
    int i, n, found = 0;
    const u8 *p, *e;
    u32 x;
    for (i = 0; i < acpi_naml; i++)
        for (p = acpi_aml_tab[i], e = p + acpi_aml_len[i]; p + 6 <= e; p++) {
            if (p[0] != 0x08 || memcmp(p + 1, name, 4)) continue;
            n = acpi_aml_const(p + 5, e, &x);
            if (!n || (n == 9 && *(const u32 *)(p + 10)) || (found && x != *v)) return -1;
            *v = x;
            found = 1;
        }
    return found;
}

/* A region's base or length: a number, a Name that holds one, a field, or the
   sum of two of these. The bytes used, 0 when it is none of these or does not fit 32 bits. */
static int region_number(const u8 *p, const u8 *e, u32 *v, int depth)
{
    char s[5];
    int i, n = acpi_aml_const(p, e, v);
    u32 more;
    if (n) return n == 9 && *(const u32 *)(p + 5) ? 0 : n;
    if (p < e && *p == 0x72 && depth < 2) {             /* Add, its result kept nowhere */
        if (!(n = region_number(p + 1, e, v, depth + 1)) ||
            !(i = region_number(p + 1 + n, e, &more, depth + 1)) || e - p < n + i + 2 || p[1 + n + i] ||
            *v > 0xFFFFFFFFUL - more) return 0;
        *v += more;
        return n + i + 2;
    }
    if (!(n = aml_name(p, e, s)) || depth >= 2) return 0;
    i = named_number(s, v);
    return i > 0 || (!i && !sysmem_field(s, v, depth + 1)) ? n : 0;
}

/* OperationRegion 'seg' at p: 1 with its bounds in SystemMemory, 0 when it is
   something else, -1 when it cannot be used */
static int region_term(const u8 *p, const u8 *e, const char *seg, u32 *base, u32 *len, int depth)
{
    char s[5];
    int n;
    if (e - p < 8 || p[0] != 0x5B || p[1] != 0x80 || !(n = aml_name(p + 2, e, s)) || memcmp(s, seg, 4)) return 0;
    p += 2 + n;
    if (p >= e || *p++) return -1;
    if (!(n = region_number(p, e, base, depth)) || !region_number(p + n, e, len, depth)) return -1;
    return 1;
}

/* the address of a whole 32-bit field at 'bit' of a region, when it lies inside */
static int region_dword(u32 base, u32 len, u32 bit, u32 width, u32 *phys)
{
    u32 at = bit / 8;
    if (width != 32 || (bit & 7) || !base || len < 4 || at > len - 4 || base > 0xFFFFFFFCUL - at) return -1;
    *phys = base + at;
    return 0;
}

/* The 32-bit SystemMemory field of this name. Wherever the tables declare the
   name, or its region, they must mean the same place. */
static int sysmem_field(const char *name, u32 *v, int depth)
{
    u32 bit, width, base, len, phys, seen = 0;
    char region[5];
    const u8 *p, *q;
    u8 *map;
    int i, j, r;
    for (i = 0; i < acpi_naml; i++) {
        const u8 *e = acpi_aml_tab[i] + acpi_aml_len[i];
        for (p = acpi_aml_tab[i]; p + 8 < e; p++) {
            if (p[0] != 0x5B || p[1] != 0x81 || field_bits(p, e, name, region, &bit, &width)) continue;
            for (j = 0, r = 0; j < acpi_naml; j++) {
                const u8 *te = acpi_aml_tab[j] + acpi_aml_len[j];
                for (q = acpi_aml_tab[j]; q + 8 < te; q++) {
                    int k = region_term(q, te, region, &base, &len, depth);
                    if (!k) continue;
                    if (k < 0 || region_dword(base, len, bit, width, &phys) || (seen && seen != phys)) return -1;
                    seen = phys;
                    r = 1;
                }
            }
            if (!r) return -1;
        }
    }
    /* a Name of the same four letters would be another object */
    if (!seen || named_number(name, &bit) || (map = plat_mmio(seen, 4)) == NULL) return -1;
    *v = *(volatile u32 *)map;
    return 0;
}

/* the device's own method of this name: 1 with its body, 0 without one, -1 with two */
static int own_method(const struct span *sp, int nsp, const char *name, struct span *body)
{
    const u8 *p, *e;
    int i, k, n = 0;
    for (i = 0; i < nsp; i++)
        for (p = sp[i].b; p + 7 < sp[i].e; p = own_step(p, sp[i].e)) {
            if (p[0] != 0x14 || (e = acpi_aml_pkg_end(p + 1, sp[i].e, &k)) == NULL || e - p < k + 6 ||
                memcmp(p + 1 + k, name, 4)) continue;
            if (n++) return -1;
            body->b = p + k + 6;
            body->e = e;
        }
    return n;
}

/* _CRS returns nothing but this buffer, alone or as the first of two joined
   ones, and besides that only creates fields of it. */
static int returns_buffer(const struct span *crs, const char *buf)
{
    int returned = 0, returns = 0, created = 0, uses = 0;
    const u8 *p;
    char s[5];
    for (p = crs->b; p < crs->e; p++) {
        returns += p[0] == 0xA4;
        if (crs->e - p < 4) continue;
        uses += !memcmp(p, buf, 4);
        if (crs->e - p < 5) continue;
        if (p[0] == 0xA4 && aml_name(p + 1 + (p[1] == 0x84), crs->e, s) && !memcmp(s, buf, 4)) returned++;
        if (aml_create_field(p[0]) && aml_name(p + 1, crs->e, s) && !memcmp(s, buf, 4)) created++;
    }
    return returned && returned == returns && uses == returned + created;
}

/* The one value _CRS stores into the dword at byte 'idx' of buffer 'buf': a
   number, or a whole 32-bit field of SystemMemory. 1 when no field covers the
   dword, -1 when the device does anything else with it. */
static int runtime_dword(const struct span *sp, int nsp, const struct span *crs, const char *buf, u32 idx, u32 *v)
{
    char s[5], fld[5], src[5], seen[5];
    int i, a, n, created = 0, stores = 0, uses = 0;
    const u8 *p;
    u32 x, size;
    for (i = 0; i < nsp; i++)
        for (p = sp[i].b; p + 8 < sp[i].e; p = own_step(p, sp[i].e)) {
            int bits = p[0] == 0x5B && p[1] == 0x13;
            if ((!bits && !aml_create_field(p[0])) || !(n = aml_name(p + 1 + bits, sp[i].e, s)) ||
                memcmp(s, buf, 4)) continue;
            size = p[0] == 0x8A ? 4 : p[0] == 0x8B ? 2 : p[0] == 0x8C ? 1 : p[0] == 0x8F ? 8 : 0;
            if (!size || !(a = acpi_aml_const(p + 1 + n, sp[i].e, &x)) || x > 0xFFFFUL ||
                (a == 9 && *(const u32 *)(p + 1 + n + 5))) return -1;
            if (x + size <= idx || x >= idx + 4) continue;
            if (size != 4 || x != idx || created++ || !aml_name(p + 1 + n + a, sp[i].e, fld)) return -1;
        }
    if (!created) return 1;
    for (p = crs->b; p + 6 <= crs->e; p++) {
        if (p[0] != 0x70) continue;
        memset(src, 0, sizeof(src));
        if (!(a = acpi_aml_const(p + 1, crs->e, &x)) && !(a = aml_name(p + 1, crs->e, src))) continue;
        if (!aml_name(p + 1 + a, crs->e, s) || memcmp(s, fld, 4)) continue;
        if (stores++ && (memcmp(src, seen, 5) || (!src[0] && x != *v))) return -1;
        memcpy(seen, src, 5);
        if (!src[0]) *v = x;
    }
    /* the field is named where it is created and where it is stored to, nowhere else */
    for (i = 0; i < nsp; i++)
        for (p = sp[i].b; p + 4 <= sp[i].e; p = own_step(p, sp[i].e)) uses += !memcmp(p, fld, 4);
    if (!stores || uses != stores + 1) return -1;
    return seen[0] ? sysmem_field(seen, v, 0) : 0;
}

/* The field whose two low bits _PS0 clears: And (field, mask, field), or
   LPD0 (RefOf (field)) as Haswell firmware has it */
static int power_field(const struct span *ps0, char *field)
{
    const u8 *p, *e;
    char s[5];
    u32 mask;
    int i, k, n, helpers = 0;
    for (p = ps0->b; p + 9 <= ps0->e; p++) {
        if (p[0] == 0x7B && (n = aml_name(p + 1, ps0->e, field)) != 0)
            return (k = acpi_aml_const(p + 1 + n, ps0->e, &mask)) != 0 && !(mask & 3) &&
                   aml_name(p + 1 + n + k, ps0->e, s) && !memcmp(s, field, 4) ? 0 : -1;
        if (!(n = aml_name(p, ps0->e, s)) || memcmp(s, "LPD0", 4)) continue;
        if (ps0->e - p <= n || p[n] != 0x71 || !aml_name(p + n + 1, ps0->e, field)) return -1;
        for (i = 0; i < acpi_naml; i++)
            for (p = acpi_aml_tab[i]; p + 7 < acpi_aml_tab[i] + acpi_aml_len[i]; p++) {
                if (p[0] != 0x14 || (e = acpi_aml_pkg_end(p + 1, acpi_aml_tab[i] + acpi_aml_len[i], &k)) == NULL ||
                    e - p < k + 6 || memcmp(p + 1 + k, "LPD0", 4)) continue;
                /* And (DerefOf (Arg0), 0xFFFFFFFC, Arg0), or Store (And (.., ..), Arg0) */
                if (helpers++ || (!acpi_aml_holds(p + k + 6, e, "\x7B\x83\x68\x0C\xFC\xFF\xFF\xFF\x68", 9) &&
                                  !acpi_aml_holds(p + k + 6, e, "\x70\x7B\x83\x68\x0C\xFC\xFF\xFF\xFF\x00\x68", 11))) return -1;
            }
        return helpers ? 0 : -1;
    }
    return -1;
}

/* The address of that field, when it and its region are the device's own; 0 without one. */
static u32 own_power(const struct span *sp, int nsp)
{
    u32 bit = 0, width = 0, base, len, phys = 0;
    struct span ps0;
    char field[5], region[5], s[5];
    const u8 *p;
    int i, k, fields = 0, regions = 0;
    if (own_method(sp, nsp, "_PS0", &ps0) != 1 || power_field(&ps0, field)) return 0;
    for (i = 0; i < nsp; i++)
        for (p = sp[i].b; p + 8 < sp[i].e; p = own_step(p, sp[i].e)) {
            u32 b, w;
            if (p[0] != 0x5B || p[1] != 0x81 || field_bits(p, sp[i].e, field, s, &b, &w)) continue;
            if (fields++) return 0;
            memcpy(region, s, 5);
            bit = b;
            width = w;
        }
    if (!fields) return 0;
    for (i = 0; i < nsp; i++)
        for (p = sp[i].b; p + 8 < sp[i].e; p = own_step(p, sp[i].e)) {
            k = region_term(p, sp[i].e, region, &base, &len, 0);
            if (!k) continue;
            if (k < 0 || regions++ || region_dword(base, len, bit, width, &phys)) return 0;
        }
    return regions ? phys : 0;
}

int acpi_i2c_runtime(const char *path, char *hid, int (*listed)(const char *), u32 *base, u32 *len, u32 *power)
{
    char canonical[AML_PATH_SIZE], *parent, buf[5];
    struct span sp[8], crs, body;
    const u8 *p, *data;
    u32 at;
    int i, nsp, r;
    *base = *len = *power = 0;
    if (acpi_canonical_path(path, canonical, &parent)) return -1;
    aml_load();
    if (acpi_naml == (int)ARRAY_SIZE(acpi_aml_tab)) return -1;
    nsp = acpi_unique_device(canonical, sp, ARRAY_SIZE(sp), NULL, NULL);
    if (!nsp || own_method(sp, nsp, "_CRS", &crs) != 1) return -1;
    /* Haswell firmware can answer _HID by a method: then _CID names the kind */
    for (i = 0; i < nsp && !hid[0] && own_method(sp, nsp, "_HID", &body) == 1; i++)
        for (p = sp[i].b; p + 8 < sp[i].e && !hid[0]; p = own_step(p, sp[i].e))
            if (p[0] == 0x08 && !memcmp(p + 1, "_CID", 4)) name_id(p + 5, sp[i].e, hid);
    if (!listed(hid)) return -2;
    for (i = 0; i < nsp; i++)
        for (p = sp[i].b; p + 12 <= sp[i].e; p = own_step(p, sp[i].e)) {
            if (p[0] != 0x86 || p[1] != 0x09 || p[2] != 0x00 || p[3] > 1) continue;
            data = tmpl_of(sp[i].b, p, buf);
            if (!data || !returns_buffer(&crs, buf)) continue;
            /* the first window; an address in the bytes is the caller's to judge */
            at = (u32)(p - data);
            if (*(const u32 *)(p + 4) || runtime_dword(sp, nsp, &crs, buf, at + 4, base)) return -1;
            *len = *(const u32 *)(p + 8);
            r = runtime_dword(sp, nsp, &crs, buf, at + 8, len);
            if (r < 0 || !*len) return -1;
            *power = own_power(sp, nsp);
            return 0;
        }
    return -1;
}

int acpi_i2c_path(const char *path, char *hid, u32 *adr, int *bus0, u32 *base, u32 *len)
{
    char canonical[AML_PATH_SIZE], *parent;
    struct span sp[32];
    struct aml_props v;
    if (acpi_canonical_path(path, canonical, &parent)) return -1;
    aml_load();
    if (acpi_naml == (int)ARRAY_SIZE(acpi_aml_tab)) return -1;
    if (!acpi_unique_device(canonical, sp, ARRAY_SIZE(sp), NULL, NULL) ||
        !acpi_read_namespace_props(canonical, &v, 0, NULL, NULL)) return -1;

    strcpy(hid, v.hid);
    *adr = v.adr;
    *base = v.base;
    *len = v.len;
    *bus0 = 0;
    if (parent) {
        *parent = 0;
        *bus0 = acpi_unique_device(canonical, sp, ARRAY_SIZE(sp), NULL, NULL) &&
                acpi_read_namespace_props(canonical, &v, 1, NULL, NULL) && !v.bbn && !v.segment &&
                (!strncmp(v.hid, "PNP0A03", 8) || !strncmp(v.hid, "PNP0A08", 8));
    }
    return 0;
}
