/* GPIO resource resolution from literal ACPI templates. */
#ifndef CORE_H
#include "core.h"
#endif
#include "acpi.h"
#include "acpi_int.h"
#include "i2cif_private.h"

static int gpio_ref_reject(const struct aml_term *term, const char *path)
{
    int n;
    if (acpi_aml_opaque(term) &&
        acpi_aml_holds(term->body, term->end, "\x06", 1)) return 1;
    if (term->op != 0x06) return 0;
    n = (int)strlen(term->path);
    return !strncmp(term->path, path, n) && (path[n] == '.' || !path[n]);
}

/* Exempt a reference only at a known operand boundary. Unparsed methods
   and unresolved names still go through the conservative byte scan. */
static int gpio_other_ref(const u8 *operand, const u8 *end, const u8 *seg,
                          const char *path)
{
    char name[AML_PATH_SIZE];
    return operand < end && *operand == '\\' && seg + 4 == end &&
           acpi_aml_path(operand, end, "", name) == end &&
           !acpi_aml_child(name, path) && acpi_aml_lookup(name, 0, "", 1, gpio_ref_reject) == 1;
}

static int gpio_aml_ref(const struct aml_walk *w, const struct aml_term *term,
                        const char *path, const char *name)
{
    const u8 *p = w->start, *end = w->next, *definition = NULL;
    const u8 *operand = NULL, *operand_end = end, *target = NULL;
    if (term->op == 0x08 || term->op == 0x14)
        definition = term->body - (term->op == 0x14 ? 5 : 4);
    if (!term->uncertain) {
        if (term->op == 0x08 || term->op == 0x06) {
            operand = term->body;
            operand_end = term->end;
        }
        if (term->op == 0x14 && term->body < end) {
            if (*term->body == 0xA4) operand = term->body + 1;  /* Return */
            if (*term->body == 0x70) {                         /* Store */
                operand = term->body + 1;
                target = acpi_aml_arg(operand, end, "", 1);
                if (!target || acpi_aml_target(target, end, "") != end)
                    operand = target = NULL;
                else operand_end = target;
            }
        }
    }
    for (; end - p >= 4; p++) {
        if (p == definition || memcmp(p, name, 4)) continue;
        if (operand && gpio_other_ref(operand, operand_end, p, path))
            continue;
        if (target && gpio_other_ref(target, end, p, path)) continue;
        return 1;
    }
    return 0;
}

struct gpio_props {
    struct span dsd;
    const u8 *crs, *crs_end;
    u32 uid;
    int have_uid, bad_uid, dsd_ok, crs_ref;
};

static int literal_uid(const struct aml_term *term, u32 *uid)
{
    const u8 *p = term->body;
    u32 value = 0;
    if (acpi_aml_u32(term, uid)) return 1;
    if (term->end - p < 3 || *p++ != 0x0D) return 0;
    while (p < term->end && *p >= '0' && *p <= '9') {
        unsigned digit = *p++ - '0';
        if (value > (0xFFFFFFFFUL - digit) / 10) return 0;
        value = value * 10 + digit;
    }
    if (p != term->end - 1 || *p) return 0;
    *uid = value;
    return 1;
}

static void gpio_read_term(const struct aml_walk *w, const struct aml_term *term,
                           const char *path, void *context)
{
    struct gpio_props *v = context;
    const char *name;
    if (gpio_aml_ref(w, term, path, "_CRS")) v->crs_ref = 1;
    if (gpio_aml_ref(w, term, path, "_DSD")) v->dsd_ok = 0;
    if (acpi_aml_opaque(term) || !acpi_aml_child(term->path, path) || term->op == 0x15)
        return;
    name = acpi_aml_last_seg(term->path);
    if (!strncmp(name, "_DSD", 5)) {
        if (v->dsd.b || term->op != 0x08 || term->branch || term->uncertain) v->dsd_ok = 0;
        else { v->dsd.b = term->body; v->dsd.e = term->end; }
    }
    if (!strncmp(name, "_CRS", 5) && !term->branch && term->op == 0x08) {
        v->crs = term->body;
        v->crs_end = term->end;
    }
    if (!strncmp(name, "_UID", 5) &&
        (v->have_uid++ || term->branch || term->op != 0x08 ||
         !literal_uid(term, &v->uid))) v->bad_uid = 1;
}

static int gpio_read_props(const char *path, struct aml_props *props, struct gpio_props *gpio)
{
    memset(gpio, 0, sizeof(*gpio));
    gpio->uid = 0xFFFFFFFFUL;
    gpio->dsd_ok = 1;
    return acpi_read_namespace_props(path, props, 0, gpio_read_term, gpio) &&
           props->fixed && !gpio->crs_ref;
}

/* AML integers can be 64-bit. The legacy decoder returns the low dword. */
static int gpio_literal(const u8 *p, const u8 *end, u32 max, u32 *value)
{
    int n = acpi_aml_const(p, end, value);
    if (!n || (n == 9 && *(const u32 *)(p + 5)) || *value > max) return 0;
    return n;
}

/* GPIO only uses literal _CRS from an unambiguous namespace device.
   In particular, the legacy dynamic range and sideband queries may touch
   hardware before the caller can establish authority. */
static const u8 *gpio_crs(const struct gpio_props *props, const u8 **end)
{
    const u8 *p = props->crs, *pkg_end;
    u32 size;
    int k, n;
    if (!p || *p != 0x11) return NULL;
    pkg_end = acpi_aml_pkg_end(p + 1, props->crs_end, &k);
    if (pkg_end != props->crs_end) return NULL;
    p += 1 + k;
    n = gpio_literal(p, pkg_end, (u32)(pkg_end - p), &size);
    if (!n || size != (u32)(pkg_end - p - n)) return NULL;
    p += n;
    *end = p + size;
    return p;
}

static unsigned gpio_resource_size(const u8 *p, const u8 *end)
{
    unsigned size;
    if (*p & 0x80) {
        if (end - p < 3) return 0;
        size = 3U + p[1] + ((unsigned)p[2] << 8);
    } else size = 1 + (*p & 7);
    return size <= (unsigned)(end - p) ? size : 0;
}

/* Validate offsets even for a connection that supplies no grant. */
static const u8 *gpio_source(const u8 *p, unsigned size, unsigned *pin_offset)
{
    unsigned pt, rs, vendor, vendor_len, source_end;
    const u8 *zero;
    if (size < 26 || p[3] != 1 || p[4] > 1) return NULL;
    /* Revision 1 general flags contain only ResourceUsage. Both connection
       types have sharing and wake bits. Only GPIO I/O has drive strength. */
    if ((p[5] & ~1) || p[6] || p[8] || (p[7] & ~(p[4] ? 0x1B : 0x1F)) ||
        (p[9] > 3 && p[9] < 0x80) || (!p[4] && (p[10] || p[11]))) return NULL;
    /* Keep IRQ polarity bits 2:1 intact for the grant status check. */
    pt = p[14] | ((unsigned)p[15] << 8);
    rs = p[17] | ((unsigned)p[18] << 8);
    vendor = p[19] | ((unsigned)p[20] << 8);
    vendor_len = p[21] | ((unsigned)p[22] << 8);
    source_end = vendor ? vendor : size;
    if (pt < 23 || rs <= pt || ((rs - pt) & 1) || rs >= source_end ||
        source_end > size || vendor_len != size - source_end) return NULL;
    for (zero = p + rs; zero < p + source_end && *zero; zero++) ;
    if (zero != p + source_end - 1 || *zero) return NULL;
    *pin_offset = pt;
    return p + rs;
}

/* Checked grants only accept resource types whose shape we can validate. */
static int gpio_resource_valid(const u8 *p, unsigned size)
{
    unsigned offset;
    switch (*p) {
    case 0x22: case 0x23: /* IRQ */
        return 1;
    case 0x86:            /* Memory32Fixed */
        return size == 12 && p[3] <= 1;
    case 0x89:            /* Extended Interrupt */
        if (size < 9 || !p[4]) return 0;
        offset = 5 + 4U * p[4];
        break;
    case 0x8C:
        return gpio_source(p, size, &offset) != NULL;
    case 0x8E:            /* I2C SerialBus */
        if (size < 19 || (p[3] != 1 && p[3] != 2) || p[5] != 1 || p[9] != 1)
            return 0;
        offset = p[10] | ((unsigned)p[11] << 8);
        if (offset < 6 || offset >= size - 12) return 0;
        offset += 11;    /* source index precedes type data */
        break;
    default:
        return 0;
    }
    if (*p == 0x89 && offset == size) return 1;
    if (offset >= size - 1) return 0;
    for (offset++; offset < size && p[offset]; offset++) ;
    return offset == size - 1;
}

/* Every descriptor must fit, and EndTag must occupy the final two
   bytes. Zero checksum is the ACPI convention for an omitted checksum. */
static int gpio_crs_valid(const u8 *p, const u8 *end, u32 *gpio_count)
{
    const u8 *start = p;
    unsigned sum = 0;
    while (p < end) {
        unsigned size = gpio_resource_size(p, end);
        if (!size) return 0;
        if ((*p & 0xF8) == 0x78) {
            if (*p != 0x79 || end - p != 2) return 0;
            if (!p[1]) return 1;
            while (start < end) sum += *start++;
            return !(sum & 0xff);
        }
        if (!gpio_resource_valid(p, size)) return 0;
        if (gpio_count && *p == 0x8C) ++*gpio_count;
        p += size;
    }
    return 0;
}

static int gpio_canonical(const char *path, char *canonical)
{
    unsigned n = 0;
    if (*path++ != '\\') return 0;
    while (*path) {
        unsigned seg = 0;
        if (n + 5 >= AML_PATH_SIZE) return 0;
        while (*path && *path != '.') {
            if (seg == 4 || !acpi_segch((u8)*path, !seg)) return 0;
            canonical[n++] = *path++;
            seg++;
        }
        if (!seg) return 0;
        while (seg++ < 4) canonical[n++] = '_';
        if (*path) {
            canonical[n++] = *path++;
            if (!*path) return 0;
        }
    }
    canonical[n] = 0;
    return n != 0;
}

int acpi_gpio_ranges(const char *path, char *hid, u32 *uid,
                     struct gpio_range *ranges, unsigned max)
{
    char canonical[AML_PATH_SIZE];
    struct span spans[4];
    struct aml_props props;
    struct gpio_props gpio;
    const u8 *p, *end;
    unsigned n = 0;
    if (acpi_naml == (int)ARRAY_SIZE(acpi_aml_tab) || !gpio_canonical(path, canonical) ||
        !acpi_unique_device(canonical, spans, ARRAY_SIZE(spans), NULL, NULL) ||
        !gpio_read_props(canonical, &props, &gpio) || !props.hid[0] || gpio.bad_uid) return 0;
    p = gpio_crs(&gpio, &end);
    if (!p || !gpio_crs_valid(p, end, NULL)) return 0;
    while (p < end) {
        unsigned size = gpio_resource_size(p, end);
        if (*p == 0x79) {
            strcpy(hid, props.hid);
            *uid = gpio.uid;
            return n;
        }
        if (*p == 0x86) {
            if (n == max) return 0;
            ranges[n].base = *(const u32 *)(p + 4);
            ranges[n].length = *(const u32 *)(p + 8);
            ranges[n++].writable = p[3];
        }
        p += size;
    }
    return 0;
}

static int target_crs_path(const char *seg, char *canonical)
{
    int i, found = 0;
    for (i = 0; i < acpi_naml; i++) {
        int rc;
        acpi_aml_walk_init(&acpi_device_walk, acpi_aml_tab[i], acpi_aml_len[i]);
        while ((rc = acpi_aml_next(&acpi_device_walk, &acpi_device_term)) > 0) {
            if (acpi_device_term.op != 0x5B82 || strncmp(acpi_aml_last_seg(acpi_device_term.path), seg, 5)) continue;
            if (found || acpi_device_term.uncertain || acpi_device_term.branch) return 0;
            strcpy(canonical, acpi_device_term.path);
            found = 1;
        }
        if (rc < 0) return 0;
    }
    return found;
}

static int gpio_i2c_route(const struct acpi_hidi2c *dev, unsigned route, const u8 *p, unsigned size)
{
    const u8 *source, *zero;
    unsigned type_len;
    if (size < 19 || p[5] != 1 || (p[7] & 1)) return 0;
    type_len = p[10] | ((unsigned)p[11] << 8);
    if (type_len < 6 || 12 + type_len >= size ||
        *(const u16 *)(p + 16) != dev->resource[route].addr) return 0;
    source = p + 12 + type_len;
    for (zero = source; zero < p + size && *zero; zero++) ;
    return zero < p + size && !strncmp((const char *)source, dev->resource[route].path, sizeof(dev->resource[route].path));
}

static void gpio_connection(struct gpio_pin_resource *pin, const u8 *p, unsigned size)
{
    unsigned pt;
    const u8 *source = gpio_source(p, size, &pt);
    unsigned len;
    if (!source || !(p[5] & 1) || p[16] || *source != '\\' ||
        source != p + pt + 2) return;
    /* A reset binding must identify an output-only connection. */
    if (p[4] && ((p[7] & 0x1B) != 2)) return;
    len = (unsigned)strlen((const char *)source);
    if (len >= sizeof(pin->path)) return;
    memcpy(pin->path, source, len + 1);
    pin->pin = *(const u16 *)(p + pt);
    pin->output = p[4];
    pin->polarity = p[4] ? 0 : ((p[7] >> 1) & 3);
}

/* Recognize the literal single-property Device Properties UUID form.
   The four cells bind reset-gpios to this device's GPIO descriptor index,
   pin index zero (only single-pin connections are granted), and polarity. */
static const u8 *gpio_package(const u8 *p, const u8 *end, unsigned count)
{
    int k;
    if (p == end || *p++ != 0x12 || acpi_aml_pkg_end(p, end, &k) != end) return NULL;
    p += k;
    return p < end && *p == count ? p + 1 : NULL;
}

static int gpio_reset_binding(const struct span *dsd, const char *path,
                              u32 gpio_count, u32 *index, u32 *low)
{
    static const u8 uuid[16] = {
        0x14, 0xd8, 0xff, 0xda, 0xba, 0x6e, 0x8c, 0x4d,
        0x8a, 0x91, 0xbc, 0x9b, 0xbf, 0x4a, 0xa3, 0x01
    };
    const u8 *end = dsd->e, *p, *uuid_end;
    char source[AML_PATH_SIZE];
    u32 size, pin;
    int k, n;
    if (!dsd->b || !gpio_count) return 0;
    p = gpio_package(dsd->b, end, 2);
    if (!p || p == end || *p++ != 0x11) return 0;
    uuid_end = acpi_aml_pkg_end(p, end, &k);
    if (!uuid_end) return 0;
    p += k;
    n = gpio_literal(p, uuid_end, sizeof(uuid), &size);
    if (!n || size != sizeof(uuid) || uuid_end - p - n != sizeof(uuid) ||
        memcmp(p + n, uuid, sizeof(uuid))) return 0;
    p = gpio_package(uuid_end, end, 1);
    if (!p || !(p = gpio_package(p, end, 2)) ||
        end - p < 13 || *p++ != 0x0d || memcmp(p, "reset-gpios", 12)) return 0;
    p = gpio_package(p + 12, end, 4);
    if (!p || p == end || *p != '\\') return 0;
    p = acpi_aml_path(p, end, "", source);
    if (!p || strncmp(source, path, AML_PATH_SIZE)) return 0;
    n = gpio_literal(p, end, gpio_count - 1, index);
    if (!n) return 0;
    p += n;
    n = gpio_literal(p, end, 0, &pin);
    if (!n) return 0;
    p += n;
    n = gpio_literal(p, end, 1, low);
    return n && p + n == end;
}

void acpi_target_gpio(const struct acpi_hidi2c *dev, unsigned route,
                      struct gpio_pin_resource pins[2])
{
    char canonical[AML_PATH_SIZE];
    struct span spans[4];
    struct aml_props props;
    struct gpio_props gpio;
    struct gpio_pin_resource found[2];
    const u8 *p, *end;
    unsigned irq_count = 0, routes = 0;
    u32 gpio_index = 0, gpio_count = 0, reset_index, reset_low;
    int have_reset;
    memset(found, 0, sizeof(found));
    if (route >= dev->nresource || acpi_naml == (int)ARRAY_SIZE(acpi_aml_tab) ||
        !target_crs_path(dev->seg, canonical) ||
        !acpi_unique_device(canonical, spans, ARRAY_SIZE(spans), NULL, NULL) ||
        !gpio_read_props(canonical, &props, &gpio)) return;
    p = gpio_crs(&gpio, &end);
    if (!p || !gpio_crs_valid(p, end, &gpio_count)) return;
    have_reset = gpio.dsd_ok && gpio_reset_binding(&gpio.dsd, canonical, gpio_count, &reset_index, &reset_low);
    while (*p != 0x79) {
        unsigned size = gpio_resource_size(p, end);
        if (*p == 0x8E) {
            if (!gpio_i2c_route(dev, route, p, size)) return;
            routes++;
        }
        if (*p == 0x8C) {
            if (!p[4] && ++irq_count == 1) gpio_connection(&found[0], p, size);
            if (p[4] && have_reset && gpio_index == reset_index) {
                gpio_connection(&found[1], p, size);
                found[1].polarity = (u8)reset_low;
            }
            gpio_index++;
        }
        p += size;
    }
    if (routes != 1) return;
    if (found[0].path[0] && !strncmp(found[0].path, found[1].path, sizeof(found[0].path)) &&
        found[0].pin == found[1].pin) return;
    if (irq_count == 1) pins[0] = found[0];
    pins[1] = found[1];
}
