/* pnpboot.c - PLAT.VXD loaded at the start of Windows for an I2C controller that Windows
   does not start itself (record 0011, section 5).

   Windows 98 and ME give a device whose firmware names an interrupt above 15 no resources
   and load no driver for it. The driver polls and needs none. So before the core starts
   without a device node it is asked here: is there such a controller, does nobody else
   drive one, and did Windows give its addresses to another device? Any doubt is a no, and a
   no holds until Windows starts again. Only the controllers of record 0011 are asked for. */
#include "pnpint.h"
#include "acpi.h"
#include "core.h"

extern u32 __cdecl vmm_reg_open(u32 key, const char *sub, u32 *out);
extern u32 __cdecl vmm_reg_close(u32 key);
extern u32 __cdecl vmm_reg_enum(u32 key, u32 i, char *name, u32 len);
extern u32 __cdecl vmm_reg_query(u32 key, const char *name, u32 *rsv, u32 *type, void *data, u32 *len);
#define HKLM 0x80000002UL
#define REG_ABSENT 2            /* ERROR_FILE_NOT_FOUND */
#define REG_END 259             /* ERROR_NO_MORE_ITEMS */
#define CR_NO_MORE_LOG_CONF 0x0E
#define CM_PROB_DISABLED 0x16

#define BOOT_RANGES 96
#define BOOT_NODES 1024
#define BOOT_DEPTH 24
static struct { u32 base, last; int own; } ranges[BOOT_RANGES];
static struct { u32 dn, base, last; volatile int on; } given[16];   /* dn 0: free; on 0: stopped */
static struct { char hid[9]; u32 uid; } off[8];         /* disabled in Device Manager */
static int noff;
static int nranges, asked, wanted, usable, doubt;

static const char *const boot_ids[] = {
    "80860F41", "808622C1", "INT33C2", "INT33C3", "INT3432", "INT3433", "INT3446", "INT3447", "80865AAC", NULL
};

static int ours(const char *loader)
{
    const char *want = "PLAT.VXD";
    for (; *want; want++, loader++)
        if ((*loader >= 'a' && *loader <= 'z' ? *loader - 32 : *loader) != *want) return 0;
    return !*loader;
}

/* 1: a text was read, 0: there is no such value, -1: anything else */
static int text(u32 key, const char *name, char *out, u32 max)
{
    u32 len = max - 1, type = 0, r;
    memset(out, 0, max);
    r = vmm_reg_query(key, name, NULL, &type, out, &len);
    return r == REG_ABSENT ? 0 : r || type != REG_SZ || !out[0] ? -1 : 1;
}

/* Has a device of these ids a driver that is not this one, or can that not be read? */
static int driven(const char *hid)
{
    static char path[160], instance[64], driver[64], loader[32];
    u32 list, key, i, r;
    int found;
    ksnprintf(path, sizeof(path), "Enum\\ACPI\\%s", hid);
    r = vmm_reg_open(HKLM, path, &list);
    if (r) return r != REG_ABSENT;
    for (i = 0; i < 64; i++) {
        memset(instance, 0, sizeof(instance));
        r = vmm_reg_enum(list, i, instance, sizeof(instance) - 1);
        if (r) break;
        ksnprintf(path, sizeof(path), "Enum\\ACPI\\%s\\%s", hid, instance);
        if (vmm_reg_open(HKLM, path, &key)) break;
        found = text(key, "Driver", driver, sizeof(driver));
        vmm_reg_close(key);
        if (!found) continue;
        if (found < 0) break;
        ksnprintf(path, sizeof(path), "System\\CurrentControlSet\\Services\\Class\\%s", driver);
        if (vmm_reg_open(HKLM, path, &key)) break;
        found = text(key, "DevLoader", loader, sizeof(loader));
        vmm_reg_close(key);
        if (found != 1 || !ours(loader)) break;
    }
    vmm_reg_close(list);
    return r != REG_END;
}

static int keep(u32 base, u32 len, int own)
{
    if (!len) return 1;
    if (nranges == BOOT_RANGES || len - 1 > 0xFFFFFFFFUL - base) return 0;
    ranges[nranges].base = base;
    ranges[nranges].own = own;
    ranges[nranges++].last = base + (len - 1);
    return 1;
}

static int record_id(const char *id)
{
    int i, n;
    if (strncmp(id, "ACPI\\", 5)) return 0;
    for (i = 0; boot_ids[i]; i++) {
        n = (int)strlen(boot_ids[i]);
        if (!strncmp(id + 5, boot_ids[i], n) && (!id[5 + n] || id[5 + n] == '\\')) return 1;
    }
    return 0;
}

/* Firmware may reserve the range as a board resource (PNP0C01, PNP0C02) or name it as the host
   bridge's (PNP0A03, PNP0A08). */
static int covers_rightly(const char *id)
{
    static const char *const ids[] = { "PNP0C01", "PNP0C02", "PNP0A03", "PNP0A08" };
    int i;
    if (!strncmp(id, "HTREE\\", 6)) return 1;
    while (*id && *id != '\\') id++;
    if (*id) id++;
    if (*id == '*') id++;
    for (i = 0; i < (int)ARRAY_SIZE(ids); i++)
        if (!strncmp(id, ids[i], 7) && (!id[7] || id[7] == '\\')) return 1;
    return 0;
}

/* Disabled by the user. Windows names a device by its _UID, as in ACPI\80860F41\00000002. Above
   9 the base of the number is open, so then it could be any of them. */
static void disabled(const char *id)
{
    const char *uid = id + 5;
    int i;
    while (*uid && *uid != '\\') uid++;
    i = (int)(uid - id) - 5;
    if (*uid) uid++;
    while (*uid == '0') uid++;
    kprintf("pnp: %s is disabled\n", id);
    if (noff == ARRAY_SIZE(off) || *uid < '1' || *uid > '9' || uid[1]) {
        doubt = 1;
        return;
    }
    strlcpy(off[noff].hid, id + 5, (u32)i + 1); /* record_id(): 7 or 8 characters */
    off[noff++].uid = (u32)(*uid - '0');
}

/* Is a controller that Windows did not start disabled? One whose name or _UID cannot be read
   is, if any is. */
int plat_i2c_off(const char *hid, u32 uid)
{
    int i;
    for (i = 0; i < noff; i++) if (!hid[0] || !uid || (uid == off[i].uid && !strncmp(hid, off[i].hid, sizeof(off[i].hid)))) return 1;
    return 0;
}

/* The memory that Windows gave to one device. */
static int note(u32 dn)
{
    static struct cmconfig cfg;
    static char id[200];
    u32 r;
    int i, own;
    memset(id, 0, sizeof(id));
    if (cm_get_device_id(dn, id, sizeof(id) - 1, 0) != CR_SUCCESS) return 0;
    if (covers_rightly(id)) return 1;
    own = record_id(id);
    if (own) {
        u32 status = 0, problem = 0;
        if (cm_get_devnode_status(&status, &problem, dn, 0) != CR_SUCCESS) return 0;
        if ((status & DN_HAS_PROBLEM) && problem == CM_PROB_DISABLED) disabled(id);
    }
    memset(&cfg, 0, sizeof(cfg));
    r = cm_get_alloc_log_conf(&cfg, dn, 0);
    if (r != CR_SUCCESS) {
        if (r == CR_NO_MORE_LOG_CONF) return 1;         /* it has nothing */
        kprintf("pnp: what Windows gave to %s cannot be read (%lx)\n", id, r);
        return 0;
    }
    if (cfg.nmem > MAX_MEM_REGISTERS) return 0;
    for (i = 0; i < cfg.nmem; i++) if (!keep(cfg.membase[i], cfg.memlen[i], own)) return 0;
    return 1;
}

static int windows_memory(void)
{
    u32 up[BOOT_DEPTH], dn, next, r;
    int depth = 0, n;
    nranges = 0;
    if (cm_locate_devnode(&dn, NULL, 0) != CR_SUCCESS) return 0;
    for (n = 0; n < BOOT_NODES; n++) {
        if (!note(dn)) return 0;
        r = cm_get_child(&next, dn, 0);
        if (r == CR_SUCCESS) {
            if (depth == BOOT_DEPTH) return 0;
            up[depth++] = dn;
            dn = next;
            continue;
        }
        if (r != CR_NO_SUCH_DEVNODE) return 0;
        for (;;) {
            if (!depth) return 1;               /* the root has no neighbour */
            r = cm_get_sibling(&next, dn, 0);
            if (r == CR_SUCCESS) break;
            if (r != CR_NO_SUCH_DEVNODE) return 0;
            dn = up[--depth];
        }
        dn = next;
    }
    return 0;
}

static const char *const other_ids[] = {                /* the others of acpi_lpss in dwi2c.c */
    "AMD0010", "AMDI0010", "AMDI0510", "80865AAE", "80865AB0", "80865AB2", "80865AB4", "80865AB6",
    "80863196", "80863198", NULL
};

/* Windows 95 knows nothing of ACPI: no node, no driver of another for such a controller, and
   the core starts in Device_Init, where the device tree cannot be asked. */
int pkg_boot_named(void)
{
    return acpi_names(boot_ids) || acpi_names(other_ids);
}

/* In the Appy event, before the core starts. 0: no controller of this PC is for us. */
int pkg_boot_wanted(void)
{
    int i;
    if (asked) return wanted;
    asked = 1;
    wanted = acpi_names(other_ids);             /* served by a static load as before */
    if (!acpi_names(boot_ids)) return wanted;
    for (i = 0; boot_ids[i]; i++)
        if (driven(boot_ids[i])) {
            kprintf("pnp: %s can have another driver, controllers left alone\n", boot_ids[i]);
            return wanted;
        }
    if (!windows_memory()) {
        kprintf("pnp: the memory Windows gave out cannot be read, controllers left alone\n");
        return wanted;
    }
    if (doubt) return wanted;
    return wanted = usable = 1;
}

/* Windows starts a controller of the record itself: the first window it gave out for it. In
   CONFIG_START. A new one without a readable window could be any of them: a doubt, so only
   those that Windows gave out are used from then on. */
void pkg_boot_started(u32 dn, const char *id)
{
    static struct cmconfig cfg;
    int i, k = 0, n = -1, known = 0;
    if (!vxd_deferred_boot() || !record_id(id)) return;
    memset(&cfg, 0, sizeof(cfg));
    if (cm_get_alloc_log_conf(&cfg, dn, 0) != CR_SUCCESS || cfg.nmem > MAX_MEM_REGISTERS) cfg.nmem = 0;
    while (k < cfg.nmem && cfg.memlen[k] < 0x1000) k++;
    if (k < cfg.nmem && cfg.memlen[k] - 1 > 0xFFFFFFFFUL - cfg.membase[k]) k = cfg.nmem;
    for (i = 0; !known && i < (int)ARRAY_SIZE(given); i++) {
        known = given[i].dn == dn;
        if (known || !given[i].dn) n = i;
    }
    if (k < cfg.nmem && n >= 0) {
        given[n].on = 0;
        given[n].base = cfg.membase[k];
        given[n].last = cfg.membase[k] + (cfg.memlen[k] - 1);
        given[n].dn = dn;
        given[n].on = 1;                        /* last: a poll can read this */
    } else if (known) {
        given[n].on = 0;                        /* what it had may be another's now */
    } else {
        kprintf("pnp: no window of %s known, controllers left alone\n", id);
        doubt = 1;
        usable = 0;
    }
    core_pnp_firmware_again();                  /* asked anew with this */
}

/* Windows stops it: nobody uses its registers until Windows starts it again. */
void pkg_boot_stopped(u32 dn)
{
    int i, found = 0;
    for (i = 0; i < (int)ARRAY_SIZE(given); i++)
        if (given[i].dn == dn && given[i].on) {
            given[i].on = 0;
            found = 1;
        }
    if (found) core_pnp_firmware_stop();
}

int pkg_boot_holds(u32 dn)
{
    int i;
    for (i = 0; i < (int)ARRAY_SIZE(given); i++) if (given[i].dn == dn && given[i].on) return 1;
    return 0;
}

/* A page of a controller of record 0011. 0: not for us. 1: Windows started the controller
   whose window begins here. 2: no other device has it, as far as Windows knows. The page of
   the power register is nobody's own. */
int plat_i2c_window(u32 base, u32 len, int power)
{
    int i;
    if (!vxd_deferred_boot()) return vxd_boot_load() ? 2 : 1;
    for (i = 0; !power && i < (int)ARRAY_SIZE(given); i++)
        if (given[i].dn && given[i].on && base == given[i].base && base + (len - 1) <= given[i].last) return 1;
    /* any other use of what Windows gave out, now or before a stop */
    for (i = 0; i < (int)ARRAY_SIZE(given); i++)
        if (given[i].dn && base <= given[i].last && base + (len - 1) >= given[i].base) return 0;
    if (!usable) return 0;
    for (i = 0; i < nranges; i++)
        /* what begins at the same address in a node of the record is this controller's own */
        if (base <= ranges[i].last && base + (len - 1) >= ranges[i].base &&
            !(!power && ranges[i].own && ranges[i].base == base && base + (len - 1) <= ranges[i].last)) {
            kprintf("i2c: %08lx is in the memory of another device, left alone\n", base);
            return 0;
        }
    return 2;
}
