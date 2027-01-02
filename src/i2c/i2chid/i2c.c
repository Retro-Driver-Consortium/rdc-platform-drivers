/* i2c.c - HID over I2C: touchpads and touch screens of notebooks on the DesignWare I2C
   controllers of the Intel LPSS (PCI functions or ACPI devices) and of the AMD FCH (dwi2c.c).
   The devices come from the ACPI tables: every PNP0C50 / ACPI0C50 device with its
   I2cSerialBus address, the controller that resource names, the HID descriptor register that
   _DSM function 1 returns and its GpioInt line. Without such a device the usual touchpad
   addresses and descriptor registers are tried on the LPSS PCI functions. When the GpioInt
   pad can be read (gpio.c) and follows the device's interrupt at its reset, the input
   register is read only while the line is asserted; otherwise it is polled. Touchpads go to
   ptp.c in touchpad mode (two-finger scrolling, taps), other pointers to the HID mouse code.
   /NOI2C turns it off. */
#include "usb.h"
#include "i2cbus.h"
#include "i2cif_private.h"

#define MAXACPI     8

#ifndef PLAT_NO_INTREE_I2C
#define MAXHI2C     4
struct hi2c {
    struct i2cbus *bus;
    u8 addr;
    u16 descreg;
    u8 desc[30];
    u16 inreg, inlen, cmdreg, datareg;
    u8 *buf;
    struct ptp *ptp;
    struct hiddev *mouse;
    u32 last, idle;
    u32 errors;
    char gctl[32];              /* GpioInt controller, "" when the line is not used */
    u16 gpin;
    int *buttons;
    u8 gact;                    /* pad level while the interrupt is asserted */
};

static struct hi2c devs[MAXHI2C];
static int ndev;
#endif
static struct acpi_hidi2c adevs[MAXACPI], legacy_devs[MAXACPI];
static u32 resource_rates[MAXACPI][4];
static u8 astarted[MAXACPI];
static u32 attempted_owner[MAXACPI];
static u8 missing[MAXACPI];              /* the firmware's controller did not open */
#ifndef PLAT_NO_INTREE_I2C
static int buttons[MAXHI2C], button_slots[MAXHI2C];
#endif
static int owner_mode;
static u32 start_owner_id = I2C_OWN_ALL;
static volatile int start_cancelled;
static volatile int intree_hold;
volatile int i2c_busy;
static int nacpi = -1, legacy_count;
static u32 pci_tried[8];
static int npci_tried;

#if PLAT_ACPI_IDENT_ENABLED
#include "acpi_int.h"
static u8 cached_identity[MAXACPI];

u8 i2c_cached_identity(int i) { return cached_identity[i]; }

static int discover_identity(void)
{
    struct acpi_ident_node nodes[MAXACPI];
    int n = acpi_hid_i2c_discover_ident(adevs, MAXACPI, resource_rates, nodes);
    memset(cached_identity, ACPI_IDENT_NONE, sizeof(cached_identity));
    i2cif_identity_join(nodes, n, cached_identity);
    return n;
}

static void identity_without_i2c(void)
{
    if (nacpi < 0) memset(cached_identity, ACPI_IDENT_NONE, sizeof(cached_identity));
    i2cif_identity_join(NULL, 0, NULL);
}
#endif

int i2c_intree_held(void) { return intree_hold; }

#ifndef PLAT_NO_INTREE_I2C
static void owner_report(void *ctx, int absolute, int x, int y, int dz, int dw, int b)
{
    int i, combined = 0;
    *(int *)ctx = b;
    for (i = 0; i < MAXHI2C; i++) if (button_slots[i]) combined |= buttons[i];
    if (absolute) plat_mouse_abs(x, y, dz, dw, combined);
    else plat_mouse(x, y, dz, dw, combined);
}

static u16 le16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }

static int reg_read(struct hi2c *d, u16 reg, u8 *buf, int n)
{
    u8 w[2];
    w[0] = (u8)reg;
    w[1] = (u8)(reg >> 8);
    return i2c_xfer(d->bus, d->addr, w, 2, buf, n);
}

/* command register: opcode with report type / ID, then data register data */
static int hid_cmd(struct hi2c *d, int op, int type, int id, const u8 *data, int dn)
{
    u8 b[64];
    int n = 0, k;
    b[n++] = (u8)d->cmdreg;
    b[n++] = (u8)(d->cmdreg >> 8);
    b[n++] = (u8)((type << 4) | (id >= 15 ? 15 : id));
    b[n++] = (u8)op;
    if (id >= 15) b[n++] = (u8)id;
    if (data) {
        int size = 2 + (id ? 1 : 0) + dn;
        b[n++] = (u8)d->datareg;
        b[n++] = (u8)(d->datareg >> 8);
        b[n++] = (u8)size;
        b[n++] = (u8)(size >> 8);
        if (id) b[n++] = (u8)id;
        for (k = 0; k < dn && n < (int)sizeof(b); k++) b[n++] = data[k];
    }
    return i2c_xfer(d->bus, d->addr, b, n, NULL, 0);
}

/* the interrupt line: 1 asserted, 0 not, -1 unknown */
static int irq_line(struct hi2c *d)
{
    int v;
    if (!d->gctl[0]) return -1;
    v = gpio_get(d->gctl, d->gpin);
    if (v < 0) return -1;
    return v == d->gact;
}

static int read_input(struct hi2c *d)
{
    u16 len;
    int result = i2c_xfer(d->bus, d->addr, NULL, 0, d->buf, d->inlen);
    if (result == I2C_XFER_BUSY) return result;
    if (result) {
        d->errors++;
        return -1;
    }
    len = le16(d->buf);
    if (len < 3 || len == 0xFFFF || len > d->inlen) return 0;   /* nothing (or the reset answer) */
    if (d->ptp) ptp_input(d->ptp, d->buf + 2, len - 2U);
    else if (d->mouse) hid_mouse_input(d->mouse, d->buf + 2, len - 2U);
    return 1;
}

static const u16 descregs[] = { 0x0001, 0x0020, 0x0000, 0x0030, 0x0010, 0x0002 };

static int setup_cancelled(struct i2cbus *bus)
{
    return owner_mode ? start_cancelled : i2cif_stop_pending(i2c_bus_owner(bus));
}

/* a HID device at 'addr' of 'bus'? hint: the descriptor register ACPI names (FFFFh none);
   a: the ACPI device (GpioInt), NULL */
static int try_device(struct i2cbus *bus, u8 addr, u16 hint, const struct acpi_hidi2c *a)
{
    struct hi2c *d = &devs[ndev];
    u8 *rd = NULL;
    int i, rdlen, ok = 0, seen = 0, nomem = 0;
    if (ndev >= MAXHI2C) return owner_mode ? -2 : -1;
    if (setup_cancelled(bus)) return owner_mode ? -2 : -1;
    memset(d, 0, sizeof(*d));
    d->bus = bus;
    d->addr = addr;
    for (i = -1; i < (int)ARRAY_SIZE(descregs) && !ok; i++) {
        int result;
        if (i < 0 && hint == 0xFFFF) continue;
        d->descreg = i < 0 ? hint : descregs[i];
        if (i >= 0 && d->descreg == hint) continue;
        if (setup_cancelled(bus)) goto fail;
        result = reg_read(d, d->descreg, d->desc, 30);
        if (setup_cancelled(bus)) goto fail;
        if (result) {
            if (i == -1 || (i == 0 && hint == 0xFFFF)) return -1;     /* nobody at this address */
            continue;
        }
        ok = le16(d->desc) == 30 && le16(d->desc + 2) == 0x0100 && le16(d->desc + 4) && le16(d->desc + 4) < 4096 &&
             le16(d->desc + 10) >= 3 && le16(d->desc + 10) <= 512;
    }
    if (!ok) return -1;
    rdlen = le16(d->desc + 4);
    d->inreg = le16(d->desc + 8);
    d->inlen = le16(d->desc + 10);
    d->cmdreg = le16(d->desc + 16);
    d->datareg = le16(d->desc + 18);
    kprintf("i2c: %s address %02x: HID %04x:%04x (descriptor at %04x)\n", a ? a->seg : "I2C", addr,
            le16(d->desc + 20), le16(d->desc + 22), d->descreg);
    if (a && a->gctl[0]) {
        strlcpy(d->gctl, a->gctl, sizeof(d->gctl));
        d->gpin = a->gpin;
        d->gact = (u8)(((a->gflags >> 1) & 3) == 0 ? 1 : 0);    /* active high, else low */
        if (setup_cancelled(bus)) goto fail;
        if (irq_line(d) < 0) {
            kprintf("i2c: interrupt line %s pin %u not readable, polling\n", d->gctl, d->gpin);
            d->gctl[0] = 0;
        }
    }
    /* power on, reset (the device asserts its interrupt and answers with an empty report) */
    if (setup_cancelled(bus)) goto fail;
    if (hid_cmd(d, 8, 0, 0, NULL, 0) && owner_mode) goto fail;
    if (setup_cancelled(bus)) goto fail;
    mdelay(1);
    if (setup_cancelled(bus)) goto fail;
    if (hid_cmd(d, 1, 0, 0, NULL, 0) && owner_mode) goto fail;
    if (setup_cancelled(bus)) goto fail;
    d->buf = kmalloc(d->inlen + 2U);
    rd = kmalloc((u32)rdlen + 2);
    if (!d->buf || !rd) goto fail;
    for (i = 0; i < 100; i++) {                     /* up to 1 s */
        mdelay(10);
        if (setup_cancelled(bus)) goto fail;
        if (irq_line(d) == 1) seen = 1;
        if (setup_cancelled(bus)) goto fail;
        if (d->gctl[0] && !seen && i < 50) continue;
        if (!i2c_xfer(bus, addr, NULL, 0, d->buf, d->inlen) && le16(d->buf) == 0) break;
        if (setup_cancelled(bus)) goto fail;
    }
    if (setup_cancelled(bus) || (owner_mode && i == 100)) goto fail;
    if (d->gctl[0]) {
        if (seen && irq_line(d) == 0) {
            DBG("i2c: interrupt line %s pin %u follows the device\n", d->gctl, d->gpin);
        } else {
            kprintf("i2c: interrupt line %s pin %u not readable, polling\n", d->gctl, d->gpin);
            d->gctl[0] = 0;
        }
    }
    if (setup_cancelled(bus)) goto fail;
    if (reg_read(d, le16(d->desc + 6), rd, rdlen) || setup_cancelled(bus)) goto fail;
    if (ptp_is_touchpad(rd, rdlen) && (d->ptp = ptp_new(rd, rdlen)) != NULL) {
        u8 fr[16];
        int w, fl;
        for (w = 0; w < 2; w++) {
            fl = ptp_feature(d->ptp, w, fr, sizeof(fr));
            if (setup_cancelled(bus)) goto fail;
            if (fl && hid_cmd(d, 3, 3, fr[0], fr + 1, fl - 1) && owner_mode) goto fail;
            if (setup_cancelled(bus)) goto fail;
        }
    } else {
        d->mouse = owner_mode ? hid_mouse_new_checked(rd, rdlen, &nomem) : hid_mouse_new(rd, rdlen);
        if (nomem) goto fail;
    }
    kfree(rd);
    rd = NULL;
    if (setup_cancelled(bus)) goto fail;
    if (!d->ptp && !d->mouse) {
        kprintf("i2c: address %02x: not a touchpad, mouse or touch screen\n", addr);
        if (!setup_cancelled(bus))
            hid_cmd(d, 8, 0, 1, NULL, 0);           /* back to sleep */
        if (owner_mode) {
            kfree(d->buf);
            return -1;
        }
        goto fail;
    }
    if (owner_mode) {
        for (i = 0; button_slots[i]; i++) ;
        button_slots[i] = 1;
        d->buttons = &buttons[i];
        if (d->ptp) ptp_set_sink(d->ptp, owner_report, d->buttons);
        else hid_mouse_set_sink(d->mouse, owner_report, d->buttons);
    }
    ndev++;
    return 0;
fail:
    if (owner_mode && !setup_cancelled(bus)) hid_cmd(d, 8, 0, 1, NULL, 0);
    if (d->ptp) ptp_free(d->ptp);
    if (d->mouse) hid_mouse_free(d->mouse);
    if (rd) kfree(rd);
    if (d->buf) kfree(d->buf);
    d->buf = NULL;
    return owner_mode ? -2 : -1;
}

#endif

/* Bus discovery supplies fallback address evidence to the public interface. */
static const u8 usual[] = I2C_USUAL_ADDRESSES;

static int fallback_eligible(u32 owner)
{
    int i;
#ifdef PLAT_NO_INTREE_I2C
    int unresolved = 0;
#endif
    if (nacpi < 0 || nacpi >= MAXACPI || owner > 0xFFFFUL || !i2cif_discovery_idle(owner))
        return 0;
    for (i = 0; i < nacpi; i++) {
        const struct acpi_hidi2c *d = &adevs[i];
        unsigned j;
        if (d->incomplete || !d->nresource || d->nresource > ARRAY_SIZE(d->resource))
            return 0;
        for (j = 0; j < d->nresource; j++) {
            u32 resolved;
            i2c_resolve(d->resource[j].path, &resolved);
#ifdef PLAT_NO_INTREE_I2C
            if (resolved == owner) return 0;
            if (resolved == I2C_OWN_UNKNOWN) unresolved = 1;
#else
            if (resolved == I2C_OWN_UNKNOWN || resolved == owner) return 0;
#endif
        }
    }
#ifdef PLAT_NO_INTREE_I2C
    if (unresolved) return -1;  /* A PCI BAR may still be unassigned. */
#endif
    return 1;
}

static void discover_fallback(struct i2cbus *bus, u32 owner)
{
    unsigned i, ack = 0;
#ifdef PLAT_NO_INTREE_I2C
    int eligible = fallback_eligible(owner);
    if (eligible < 0) i2c_store_fallback(bus, 0, 0);
    if (eligible <= 0) return;
#else
    if (!fallback_eligible(owner)) return;
#endif
    /* Publish only a complete scan of this controller start. */
    i2c_store_fallback(bus, 0, 0);
    for (i = 0; i < ARRAY_SIZE(usual); i++) {
        int result;
#ifdef PLAT_NO_INTREE_I2C
        int attempt;
        if (owner_mode && start_cancelled) return;
#endif
        if (i2c_address_attached(bus, usual[i]) || i2cif_stop_pending(owner)) return;
        if (i2cif_address_held(owner, owner, usual[i])) {
            /* A held fallback target already has positive ACK evidence. */
            ack |= 1U << i;
            continue;
        }
#ifdef PLAT_NO_INTREE_I2C
        /* Retry a probe error on this address while the start owns the bus. */
        for (attempt = 0; attempt < 3; attempt++) {
            result = i2c_discovery_probe(bus, usual[i]);
            if (i2cif_stop_pending(owner) || (owner_mode && start_cancelled)) return;
            if (result >= 0) break;
        }
#else
        result = i2c_discovery_probe(bus, usual[i]);
#endif
        if (result < 0) return;
        if (!result) ack |= 1U << i;
    }
    i2c_store_fallback(bus, ack, 1);
}

/* every controller of the list (and those ACPI names); idempotent: the Configuration Manager
   of Windows 95/98/ME hands the LPSS functions over one by one */
static void start_legacy(struct pcidev *pcis, int n)
{
#ifndef PLAT_NO_INTREE_I2C
    int i, k;
#else
    int i;
#endif
    if (cb->opts & OPT_NOI2C) {
#if PLAT_ACPI_IDENT_ENABLED
        identity_without_i2c();
#endif
        return;
    }
    if (nacpi < 0) {
        legacy_count = acpi_hid_i2c(legacy_devs, MAXACPI);
#if PLAT_ACPI_IDENT_ENABLED
        nacpi = discover_identity();
#else
        nacpi = acpi_hid_i2c_discover(adevs, MAXACPI, resource_rates);
#endif
        memset(astarted, 0, sizeof(astarted));
        kprintf("i2c: %d HID over I2C device(s) in ACPI\n", legacy_count);
    }
    for (i = 0; i < legacy_count; i++) {
        struct acpi_hidi2c *a = &legacy_devs[i];
        struct i2cbus *bus;
        u32 owner;
        if (astarted[i] || !a->bus[0]) continue;
        /* The owner is unknown until the controller is opened. */
        if (i2cif_stop_pending(I2C_OWN_ALL)) break;
        bus = i2c_bus_get(a->bus);
        if (!bus) {
            kprintf("i2c: %s: controller %s not found\n", a->seg, a->bus);
            astarted[i] = 2;
            continue;
        }
        owner = i2c_bus_owner(bus);
#ifndef PLAT_NO_INTREE_I2C
        for (k = 0; k < (int)a->naddr && !i2cif_stop_pending(owner); k++)
            if (!try_device(bus, (u8)a->addr[k], a->descreg, a)) break;
#endif
        if (i2cif_stop_pending(owner)) continue;
        attempted_owner[i] = owner;
        astarted[i] = 1;
    }
    for (i = 0; i < legacy_count; i++)
        if (astarted[i] == 1) return;
    /* No legacy controller started. Try LPSS functions at the usual addresses. */
    for (i = 0; i < n; i++) {
        struct pcidev *p = &pcis[i];
        struct i2cbus *bus;
#ifndef PLAT_NO_INTREE_I2C
        int before = ndev, j;
#else
        int j;
#endif
        u32 owner = PCI_BDF(p);
        if (p->vendor != 0x8086 || !i2c_pci_class(p) || i2cif_stop_pending(owner)) continue;
        for (j = 0; j < npci_tried && pci_tried[j] != owner; j++) ;
        if (j < npci_tried || npci_tried >= (int)ARRAY_SIZE(pci_tried)) continue;
        pci_tried[npci_tried++] = owner;
        bus = i2c_bus_pci(p);
        if (!bus) continue;
        owner = i2c_bus_owner(bus);
        discover_fallback(bus, owner);
#ifndef PLAT_NO_INTREE_I2C
        for (k = 0; k < (int)ARRAY_SIZE(usual) && ndev == before && !i2cif_stop_pending(owner); k++)
            if (!i2cif_address_held(owner, owner, usual[k]))
                try_device(bus, usual[k], 0xFFFF, NULL);
#endif
    }
}

/* Capture route resolution during discovery. Catalog readers use these
   facts without walking firmware or accessing PCI configuration space. */
static struct {
    u32 owner, key;
} cached_routes[MAXACPI][4];
static u32 native_owners[MAXACPI];

static void cache_routes(void)
{
    int i;
    unsigned j;
    for (i = 0; i < nacpi; i++) {
        const struct acpi_hidi2c *d = &adevs[i];
        native_owners[i] = I2C_OWN_UNKNOWN;
        if (!d->incomplete && d->nresource && d->resource[0].path[0]) {
            for (j = 1; j < d->nresource; j++)
                if (strncmp(d->resource[0].path, d->resource[j].path, sizeof(d->bus)))
                    break;
            if (j == d->nresource) i2c_resolve(d->resource[0].path, &native_owners[i]);
        }
        for (j = 0; j < ARRAY_SIZE(d->resource); j++) {
            u32 owner, key;
            cached_routes[i][j].owner = I2C_OWN_UNKNOWN;
            if (j < d->nresource && d->resource[j].path[0] &&
                i2c_bus_lookup(d->resource[j].path, 0, &owner, &key)) {
                cached_routes[i][j].owner = owner;
                cached_routes[i][j].key = key;
            }
        }
    }
}

int i2c_cached_devices(void) { return nacpi; }
u32 i2c_cached_native_owner(int i) { return native_owners[i]; }
u32 i2c_cached_speed(int i, unsigned j) { return resource_rates[i][j]; }
void i2c_cached_device(int i, struct acpi_hidi2c *out) { *out = adevs[i]; }
int i2c_cached_route(int i, unsigned resource, u32 *owner, u32 *key)
{
    *owner = cached_routes[i][resource].owner;
    *key = cached_routes[i][resource].key;
    return *owner != I2C_OWN_UNKNOWN;
}

int i2c_acpi_scanned(void) { return nacpi >= 0; }

int i2c_address_attached(struct i2cbus *bus, u8 addr)
{
#ifndef PLAT_NO_INTREE_I2C
    int i;
    for (i = 0; i < ndev; i++)
        if (devs[i].bus == bus && devs[i].addr == addr) return 1;
#else
    /* The bus interface tracks its own claims. There is no local client. */
    (void)bus;
    (void)addr;
#endif
    return 0;
}

static u32 device_owner(const struct acpi_hidi2c *a)
{
    u32 owner;
    int k;
    if (a->incomplete || !a->nresource) return I2C_OWN_UNKNOWN;
    for (k = 1; k < a->nresource; k++)
        if (strncmp(a->resource[0].path, a->resource[k].path, sizeof(a->bus))) return I2C_OWN_UNKNOWN;
    i2c_resolve(a->resource[0].path, &owner);
    return owner;
}

#ifndef PLAT_NO_INTREE_I2C
static void drop_device(struct hi2c *d, int hw)
{
    if (d->buttons) {
        if (*d->buttons) {
            if (d->ptp) ptp_release_buttons(d->ptp);
            else hid_mouse_release_buttons(d->mouse);
        }
        *d->buttons = 0;
        button_slots[d->buttons - buttons] = 0;
    }
    if (hw) hid_cmd(d, 8, 0, 1, NULL, 0);
    if (d->ptp) ptp_free(d->ptp);
    if (d->mouse) hid_mouse_free(d->mouse);
    kfree(d->buf);
}

#endif
static void stop_owner(u32 owner, int hw)
{
#ifndef PLAT_NO_INTREE_I2C
    int i, kept = 0;
    for (i = 0; i < ndev; i++) {
        if (i2c_bus_owner(devs[i].bus) == owner) drop_device(&devs[i], hw);
        else devs[kept++] = devs[i];
    }
    ndev = kept;
#else
    int i;
#endif
    for (i = 0; i < (owner_mode ? nacpi : legacy_count); i++)
        if (astarted[i] && attempted_owner[i] == owner) astarted[i] = 0;
    for (i = 0; i < npci_tried; i++) {
        if (pci_tried[i] != owner) continue;
        pci_tried[i] = pci_tried[--npci_tried];
        break;
    }
    i2c_bus_off_one(owner, hw);
}

static int start_owner(struct pcidev *pcis, int n, u32 owner, int suspended)
{
    struct pcidev *pci = NULL;
    struct i2cbus *bus = NULL;
    u32 resolved[MAXACPI];
#ifndef PLAT_NO_INTREE_I2C
    int before = ndev, uncertain, i, k, found = 0, retry = 0;
#else
    int i;
#endif
    if (cb->opts & OPT_NOI2C) {
#if PLAT_ACPI_IDENT_ENABLED
        identity_without_i2c();
#endif
        return 0;
    }
    if (owner != I2C_OWN_NONE) {
        if (owner > 0xFFFFUL) return -1;
        for (i = 0; i < n; i++) if (PCI_BDF(&pcis[i]) == owner) pci = &pcis[i];
        if (!pci) return -1;
        for (i = 0; i < npci_tried; i++) if (pci_tried[i] == owner) return 0;
    }
    if (nacpi < 0) {
#if PLAT_ACPI_IDENT_ENABLED
        nacpi = discover_identity();
#else
        nacpi = acpi_hid_i2c_discover(adevs, MAXACPI, resource_rates);
#endif
        memset(astarted, 0, sizeof(astarted));
    }
#ifndef PLAT_NO_INTREE_I2C
    uncertain = nacpi == MAXACPI;
    for (i = 0; i < nacpi; i++) {
        resolved[i] = device_owner(&adevs[i]);
        if (resolved[i] == I2C_OWN_UNKNOWN) uncertain = 1;
    }
#else
    for (i = 0; i < nacpi; i++) resolved[i] = device_owner(&adevs[i]);
#endif
    if (start_cancelled) return -1;
    if (pci) {
        bus = i2c_bus_pci(pci);
        if (!bus || start_cancelled) return -1;
        discover_fallback(bus, owner);
#ifndef PLAT_NO_INTREE_I2C
        for (i = 0; i < ndev; i++)
            if (devs[i].bus == bus) found = 1;
#endif
    }
    for (i = 0; i < nacpi; i++) {
        struct acpi_hidi2c *a = &adevs[i];
        struct i2cbus *target;
        /* after a wake the BARs can come back late: one of the firmware's that was known */
        if (owner == I2C_OWN_NONE && resolved[i] == I2C_OWN_UNKNOWN && attempted_owner[i] == owner &&
            !astarted[i]) missing[i] = 1;
        if (resolved[i] != owner || (astarted[i] && attempted_owner[i] == owner)) continue;
        target = bus ? bus : i2c_bus_get(a->resource[0].path);
        missing[i] = !target;
        if (!target) {
            /* A firmware-managed controller is attempted once per core session. */
            if (pci) goto fail;
#ifndef PLAT_NO_INTREE_I2C
        } else {
            int r = 0;
            for (k = 0; k < a->nresource; k++) {
                u8 addr = (u8)a->resource[k].addr;
                if (i2c_address_attached(target, addr)) break;
                if (start_cancelled) goto fail;
                r = try_device(target, addr, a->descreg, a);
                if (r != -1) break;
            }
            if (r == -2) {
                if (pci) goto fail;
                retry = 1;
                continue;
            }
#endif
        }
        astarted[i] = 1;
        attempted_owner[i] = owner;
    }
#ifndef PLAT_NO_INTREE_I2C
    if (pci && !found && ndev == before) {
        if (uncertain) goto fail;
        for (k = 0; k < (int)ARRAY_SIZE(usual); k++) {
            int r;
            if (i2c_address_attached(bus, usual[k]) ||
                i2cif_address_held(owner, owner, usual[k])) continue;
            if (start_cancelled) goto fail;
            r = try_device(bus, usual[k], 0xFFFF, NULL);
            if (!r) break;
            if (r == -2) goto fail;
        }
    }
#endif
    if (pci && npci_tried < (int)ARRAY_SIZE(pci_tried)) pci_tried[npci_tried++] = owner;
#ifndef PLAT_NO_INTREE_I2C
    return retry ? -1 : ndev - before;
#else
    return 0;
#endif
fail:
    /* The caller unwinds a cancelled start, including a suspended owner. */
    if (!suspended && !start_cancelled) stop_owner(owner, 1);
    return -1;
}

static int start_all(struct pcidev *pcis, int n)
{
    int was_busy = i2c_busy;
    if (i2c_intree_held() || i2cif_stop_pending(I2C_OWN_ALL)) return -1;
    i2c_busy = 1;
    owner_mode = 0;
    i2c_bus_mode(I2C_OWN_ALL);
    intree_hold = 1;
    start_legacy(pcis, n);
    cache_routes();
    intree_hold = 0;
    i2cif_legacy_started();
    if (!was_busy) i2cif_pump();
    i2c_busy = was_busy;
    return 0;
}

void i2c_start(struct pcidev *pcis, int n)
{
    start_all(pcis, n);
}

static void finish_stop(u32 owner, int hw);

int i2c_start_owner(struct pcidev *pcis, int n, u32 owner)
{
#ifndef PLAT_NO_INTREE_I2C
    int before = ndev, result, suspended, was_busy = i2c_busy;
    if (owner == I2C_OWN_ALL)
        return start_all(pcis, n) < 0 ? -1 : ndev - before;
#else
    int result, suspended, was_busy = i2c_busy;
    if (owner == I2C_OWN_ALL) return start_all(pcis, n);
#endif
    if (i2c_intree_held() || i2cif_stop_pending(owner)) return -1;
    i2c_busy = 1;
    owner_mode = 1;
    start_cancelled = 0;
    start_owner_id = owner;
    i2c_bus_mode(owner);
    suspended = i2cif_owner_is_suspended(owner);
    intree_hold = 1;
    result = start_owner(pcis, n, owner, suspended);
    cache_routes();
    intree_hold = 0;
    /* Once publication begins, the interface owns callback teardown. */
    start_owner_id = I2C_OWN_ALL;
    if (start_cancelled) {
        stop_owner(owner, 0);
        result = -1;
    } else if (i2cif_stop_pending(owner)) {
        result = -1;
    } else if (suspended && (result < 0 || (cb->opts & OPT_NOI2C))) {
        /* A failed resume may have opened a new controller while the old
           interface grant is still revoked. Retire that unpublished
           hardware here, then detach the suspended grant in software. */
        stop_owner(owner, 1);
        i2cif_owner_stopping(owner, 0, NULL);
    } else if (result >= 0 && !(cb->opts & OPT_NOI2C)) {
        i2cif_owner_started(owner);
    }
    if (!was_busy) i2cif_pump();
    i2c_busy = was_busy;
    return result;
}

static void finish_stop(u32 owner, int hw)
{
    int was_busy = i2c_busy;
    i2c_busy = 1;
    stop_owner(owner, hw);
    i2c_busy = was_busy;
}

static void cancel_owner_start(u32 owner)
{
    if (start_owner_id != I2C_OWN_ALL && start_owner_id == owner) {
        u32 f = irq_save();
        start_cancelled = 1;
        i2c_bus_revoke(owner);
        irq_restore(f);
    }
}

static int stop_one(u32 owner, int hw)
{
    int result, was_busy = i2c_busy;
    i2c_busy = 1;
    cancel_owner_start(owner);
    result = was_busy ? i2cif_owner_stop_later(owner, finish_stop) :
                        i2cif_owner_stopping(owner, hw, finish_stop);
    i2c_busy = was_busy;
    return result;
}

/* One PCI function: firmware-managed controllers have no owner of their own. */
int i2c_stop_owner(u32 owner, int hw)
{
    return owner > 0xFFFFUL || stop_one(owner, hw);
}

int i2c_stop_firmware(void)
{
    return !owner_mode || stop_one(I2C_OWN_NONE, 0);
}

int i2c_firmware_missing(int again)
{
    int i, n = 0;
    for (i = 0; owner_mode && i < nacpi; i++) {
        if (!missing[i] || attempted_owner[i] != I2C_OWN_NONE) continue;
        n++;
        if (again) astarted[i] = 0;
    }
    if (n && again) i2c_firmware_fresh();
    return n;
}

int i2c_suspend_owner(u32 owner)
{
    int result, was_busy = i2c_busy;
    i2c_busy = 1;
    cancel_owner_start(owner);
    result = was_busy ? i2cif_owner_suspend_later(owner, finish_stop) :
                        i2cif_owner_suspended(owner, 0, finish_stop);
    i2c_busy = was_busy;
    return result;
}

int i2c_suspend_firmware(void)
{
    return !owner_mode || i2c_suspend_owner(I2C_OWN_NONE);
}

/* every 10 ms (8 ms in Windows, each tick in DOS); a few reads while reports come. With the
   interrupt line: only while it is asserted (and once a second, should an edge be lost) */
void i2c_poll(void)
{
#ifndef PLAT_NO_INTREE_I2C
    int i, k;
    u32 now = plat_ms();
    intree_hold = 1;
    for (i = 0; i < ndev; i++) {
        struct hi2c *d = &devs[i];
        u32 owner = owner_mode ? i2c_bus_owner(d->bus) : I2C_OWN_ALL;
        int result = 0;
        if (i2cif_stop_pending(owner)) continue;
        if (d->gctl[0]) {
            if (irq_line(d) != 1 && now - d->last < 1000) continue;
        } else if (now - d->last < (d->idle > 50 ? 30UL : 8UL)) {
            continue;
        }
        for (k = 0; k < 4; k++) {
            result = read_input(d);
            if (result <= 0) break;
            if (d->gctl[0] && irq_line(d) != 1) {
                k++;
                break;
            }
        }
        /* A timer poll can interrupt a foreign transfer on this bus.
           Leave this read due for the next poll, including the GPIO watchdog. */
        if (result == I2C_XFER_BUSY) continue;
        d->last = now;
        if (k) d->idle = 0;
        else if (d->idle < 1000) d->idle++;
    }
    intree_hold = 0;
    if (ndev) ptp_tick();
#endif
}

static void finish_shutdown(u32 owner, int hw)
{
#ifndef PLAT_NO_INTREE_I2C
    int i, was_busy = i2c_busy;
#else
    int was_busy = i2c_busy;
#endif
    (void)owner;
    i2c_busy = 1;
#ifndef PLAT_NO_INTREE_I2C
    for (i = 0; i < ndev; i++) drop_device(&devs[i], hw);
    ndev = 0;
#endif
    nacpi = -1;
    legacy_count = 0;
    npci_tried = 0;
    i2c_bus_off(hw);
    i2c_busy = was_busy;
}

void i2c_suspend(void)
{
    int was_busy = i2c_busy;
    i2c_busy = 1;
    i2cif_owner_suspended(I2C_OWN_ALL, 1, finish_shutdown);
    i2c_busy = was_busy;
}

void i2c_shutdown(void)
{
    int was_busy = i2c_busy;
    i2c_busy = 1;
    i2cif_shutdown(finish_shutdown);
    i2c_busy = was_busy;
}
