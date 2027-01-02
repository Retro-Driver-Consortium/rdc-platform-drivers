/* pnpin.c - ACPI I2C matches and restore of legacy PS/2 backups. */
#include "pnpint.h"
#include "../inc/platid.h"
#include "../inc/ps2reg.h"

int pkg_enumerates(void)
{
    return 1;
}

int pkg_devnode_kind(const char *id)
{
    static const char *const ids[] = {
        "AMD0010", "AMDI0010", "AMDI0510",
        "80860F41", "808622C1", "INT33C2", "INT33C3", "INT3432", "INT3433",     /* Intel, record 0011 */
        "INT3446", "INT3447", "80865AAC"
    };
    int i;
    if (!strncmp(id, "ACPI\\", 5)) {
        const char *hwid = id + 5;
        for (i = 0; i < (int)ARRAY_SIZE(ids); i++) {
            int n = (int)strlen(ids[i]);
            if (!strncmp(hwid, ids[i], n) && (!hwid[n] || hwid[n] == '\\')) return PK_ACPI_I2C;
        }
    }
    return 0;
}

/* Device Manager name of a controller from its PCI class code: Windows 95 matches only the
   4-digit PCI\CC_xxxx IDs, so the generic INF entry gets the precise name here */
int i2c_pci_class(const struct pcidev *p);        /* dwi2c.c */

const char *pkg_desc(u32 bdf)
{
    struct pcidev d;
    int bus = (int)(bdf >> 8), dev = (int)((bdf >> 3) & 0x1F), fn = (int)(bdf & 7);
    u32 id = pci_rd32(bus, dev, fn, 0), cls = pci_rd32(bus, dev, fn, 8) >> 8;
    memset(&d, 0, sizeof(d));
    d.vendor = (u16)(id & 0xFFFF);
    d.device = (u16)(id >> 16);
    d.cls = (u8)(cls >> 16);
    d.sub = (u8)(cls >> 8);
    if (d.vendor == 0x8086 && i2c_pci_class(&d)) return "PLAT Intel LPSS I2C Controller (HID over I2C)";
    return NULL;
}

/* Restore records written by older PLAT input builds. */
static const char mou_loader[] = "PLAT.VXD";

#define MOU_REAL 1
#define MOU_STAND_IN 2
#define MOU_CAPTURING 3

static int ps2_restored_stand_in, ps2_registry_busy;

static int same_nocase(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20)) return 0;
    return !*a && !*b;
}

static u32 reg_get_status(u32 dn, const char *name, char *buf, u32 max, u32 where)
{
    u32 len = max - 1;
    u32 rc;
    memset(buf, 0, max);
    rc = cm_read_registry_value(dn, NULL, name, REG_SZ, buf, &len, where);
    buf[max - 1] = 0;
    return rc;
}

static int reg_get(u32 dn, const char *name, char *buf, u32 max, u32 where)
{
    return reg_get_status(dn, name, buf, max, where) == CR_SUCCESS;
}

static u32 reg_put(u32 dn, const char *name, const char *v, u32 where)
{
    return cm_write_registry_value(dn, NULL, name, REG_SZ, v, (u32)strlen(v) + 1, where);
}

static int mou_save_old(u32 dn, const char *key, const char *value)
{
    char name[32];
    ksnprintf(name, sizeof(name), "PlatOld%s", key);
    return reg_put(dn, name, value, CM_REGISTRY_SOFTWARE) == CR_SUCCESS;
}

/* Preserve the adoption path's defaults for standard values Windows omitted. */
enum { MOU_SAVED = '0', MOU_ABSENT = '1', MOU_SKIPPED = '2' };

static int mou_save(u32 dn, unsigned i, u32 where, const char *def)
{
    const char *key = ps2_value_names[i];
    char value[128];
    u32 r = reg_get_status(dn, key, value, sizeof(value), where);
    if (r == CR_NO_SUCH_VALUE) {
        if (!def) return MOU_ABSENT;
        return mou_save_old(dn, key, def) ? MOU_SAVED : -1;
    }
    if (i > PS2_DEVICE_DESC) {
        const unsigned char *p = (const unsigned char *)value;
        if (r == CR_WRONG_TYPE || r == CR_BUFFER_SMALL) return MOU_SKIPPED;
        if (r == CR_SUCCESS)
            for (; *p; p++)
                if (*p < 32) return MOU_SKIPPED;
    }
    return r == CR_SUCCESS && mou_save_old(dn, key, value) ? MOU_SAVED : -1;
}

static int mou_backup_kind(u32 dn)
{
    char value[16];
    u32 r = reg_get_status(dn, "PlatBackup", value, sizeof(value), CM_REGISTRY_SOFTWARE);
    if (r == CR_NO_SUCH_VALUE) return 0;
    if (r != CR_SUCCESS) return -1;
    if (!strncmp(value, "real", sizeof("real"))) return MOU_REAL;
    if (!strncmp(value, "stand-in", sizeof("stand-in"))) return MOU_STAND_IN;
    if (!strncmp(value, "capturing", sizeof("capturing"))) return MOU_CAPTURING;
    return 0;
}

/* Mask digits record a saved, absent or skipped value (0, 1 or 2).
   A short legacy mask does not cover the optional values. */
static int mou_missing(u32 dn, char *mask)
{
    u32 r = reg_get_status(dn, "PlatOldMissing", mask, PS2_VALUE_COUNT + 2, CM_REGISTRY_SOFTWARE);
    return r == CR_SUCCESS || r == CR_NO_SUCH_VALUE;
}

static int mou_leave_value(int i, const char *mask)
{
    return i > PS2_DEVICE_DESC && (!mask[i] || mask[i] == '2');
}

/* A missing backup selects the default. A failed read can be retried. */
static int mou_old_value(u32 dn, const char *name, const char *def, char *buf, u32 max)
{
    u32 rc = reg_get_status(dn, name, buf, max, CM_REGISTRY_SOFTWARE);
    if (rc != CR_SUCCESS && rc != CR_NO_SUCH_VALUE) return 0;
    if (rc == CR_NO_SUCH_VALUE) strlcpy(buf, def, max);
    return 1;
}

static int mou_old(u32 dn, int i, char *buf, u32 max)
{
    char name[32];
    ksnprintf(name, sizeof(name), "PlatOld%s", ps2_value_names[i]);
    return mou_old_value(dn, name, ps2_default(i), buf, max);
}

static int mou_old_options(u32 dn, char *buf, u32 max)
{
    char present[4] = {0};
    u32 size = sizeof(present) - 1;
    u32 rc = cm_read_registry_value(dn, NULL, "PlatHadOptions", REG_SZ,
                                    present, &size, CM_REGISTRY_SOFTWARE);
    /* Only our exact marker says that a saved string must be restored. */
    if (rc == CR_NO_SUCH_VALUE) return 0;
    if (rc != CR_SUCCESS) return -1;
    if (present[0] != '1' || present[1]) return 0;
    return reg_get(dn, "PlatOldOptions", buf, max, CM_REGISTRY_SOFTWARE) ? 1 : -1;
}

/* PlatAdoptPending    Return  Meaning
   absent, "", "0"     0       Adoption may start (legacy "0" is complete).
   "1"                 1       Adoption staged.
   "2"                 2       Real-value restore cleanup pending.
   "3"                 3       Stand-in restore cleanup pending.
   A read error returns -1 so a partial adoption keeps its backup. */
static int mou_adopt_pending(u32 dn)
{
    char pending[4] = {0};
    u32 len = sizeof(pending) - 1;
    u32 r = cm_read_registry_value(dn, NULL, PS2_ADOPT_MARKER, REG_SZ,
                                   pending, &len, CM_REGISTRY_SOFTWARE);
    if (r == CR_NO_SUCH_VALUE) return 0;
    if (r != CR_SUCCESS) return -1;
    if (ps2_key_is(pending, PS2_ADOPT_RESTORE_REAL)) return 2;
    if (ps2_key_is(pending, PS2_ADOPT_RESTORE_STAND_IN)) return 3;
    return ps2_key_is(pending, PS2_ADOPT_STAGED);
}

/* PS/2 keyboard (*PNP03xx) or PS/2 mouse of the 8042 (*PNP0F03 ...) found by the BIOS, ACPI
   or Windows detection: 'K', 'M', 0 */
static int input_kind(const char *id)
{
    static const char *const mice[] = { "PNP0F03", "PNP0F0B", "PNP0F0E", "PNP0F12", "PNP0F13", "PNP0F19",
                                        "PNP0F1C" };
    static const char *const pads[] = { "SYN", "ETD", "LEN0", "DLL", "HPQ" };
    const char *s = id;
    int i;
    while (*s && *s != '\\') s++;
    if (!*s) return 0;
    s++;
    if (*s == '*') s++;
    if (!strncmp(s, "PNP03", 5) && s[5] && s[6] && (s[7] == '\\' || !s[7])) return 'K';
    for (i = 0; i < (int)ARRAY_SIZE(mice); i++)
        if (!strncmp(s, mice[i], 7) && (s[7] == '\\' || !s[7])) return 'M';
    /* PS/2 touchpads under their ACPI ids (PNP0F13 is their compatible id) */
    for (i = 0; i < (int)ARRAY_SIZE(pads); i++)
        if (!strncmp(s, pads[i], strlen(pads[i]))) return 'M';
    return 0;
}

static int missing_devnode(u32 rc)
{
    return rc == CR_INVALID_DEVNODE || rc == CR_NO_SUCH_DEVNODE;
}

static int ps2_walk_tree(u32 dn, int depth, int (*fn)(u32))
{
    static char id[200];
    u32 c, rc;
    int n = 0, failed = 0;
    if (depth > 32) return -1;
    memset(id, 0, sizeof(id));
    rc = cm_get_device_id(dn, id, sizeof(id) - 1, 0);
    if (missing_devnode(rc)) return 0;
    if (rc != CR_SUCCESS || !id[0]) failed = 1;
    else if (input_kind(id) == 'M') {
        n = fn(dn);
        if (n < 0) failed = 1;
    }
    rc = cm_get_child(&c, dn, 0);
    while (rc == CR_SUCCESS) {
        int r = ps2_walk_tree(c, depth + 1, fn);
        if (r < 0) failed = 1;
        else n += r;
        rc = cm_get_sibling(&c, c, 0);
    }
    return failed || rc != CR_NO_SUCH_DEVNODE ? -1 : n;
}

#define R0_OPENCREATFILE 0xD500
#define R0_READFILE      0xD600
#define R0_CLOSEFILE     0xD700
#define R0_GETFILESIZE   0xD800
#define R0_FILEATTRIBUTES 0x4300
extern u32 __cdecl vmm_reg_open(u32 key, const char *sub, u32 *out);
extern u32 __cdecl vmm_reg_close(u32 key);
extern u32 __cdecl vmm_reg_delete_value(u32 key, const char *name);

static int ps2_backup_path(char *out, u32 max, const char *path, const char *ext)
{
    u32 len = (u32)strlen(path);
    if (len < 4 || len >= max || strncmp(path + len - 4, ".REG", 4)) return 0;
    memcpy(out, path, len - 3);
    memcpy(out + len - 3, ext, 4);
    return 1;
}

static int ps2_export_keys(u32 dn, char *id, u32 idmax, char *key, u32 keymax)
{
    u32 len = keymax - 1, status;
    memset(id, 0, idmax);
    status = cm_get_device_id(dn, id, idmax - 1, 0);
    if (status == CR_SUCCESS && id[0]) {
        memset(key, 0, keymax);
        status = cm_read_registry_value(dn, NULL, "Driver", REG_SZ, key, &len, CM_REGISTRY_HARDWARE);
        if (status == CR_SUCCESS && key[0]) return 1;
        if (missing_devnode(status))
            status = cm_get_device_id(dn, id, idmax - 1, 0);
    }
    return missing_devnode(status) ? 0 : -1;
}

/* Clear the publication marker before changing the saved values. */
static int ps2_backup_installed(u32 dn)
{
    return reg_put(dn, "PlatBackupWritten", "0", CM_REGISTRY_SOFTWARE) == CR_SUCCESS &&
           reg_put(dn, "PlatBackup", "capturing", CM_REGISTRY_SOFTWARE) == CR_SUCCESS;
}

static struct {
    u8 path, attr, keys, open, read, size, incomplete, length, parse, result;
} ps2_read_logs;

static int ps2_backup_log(u8 *count)
{
    if (*count >= 4) return 0;
    ++*count;
    return 1;
}

/* Missing or unmatched exports allow stand-ins. I/O errors leave the node
   retryable. These buffers are used only under ps2_registry_busy. */
static int ps2_read_backup(u32 dn, const char *ext, int recovery, struct ps2_pre_values *v)
{
    static char text[PS2_REG_MAX], path[280], file[280], id[200], driver[64];
    u32 err, close_err, h, size, n = 0, got, max = sizeof(text);
    unsigned logged_reads = 0;
    int path_ok, keys, exact, fallback = -1, log_read, log_result, plat_loader, real;
    path_ok = vxd_ps2_reg_path(path, sizeof(path));
    if (!path_ok || !ps2_backup_path(file, sizeof(file), path, ext)) {
        if (ps2_backup_log(&ps2_read_logs.path))
            kprintf("pnp: PLATPS %s path failed=%s rc=-1\n", ext,
                    path_ok ? "ps2_backup_path" : "vxd_ps2_reg_path");
        return -1;
    }
    got = ifs_r0io(R0_FILEATTRIBUTES, 0, 0, 0, file, NULL, &err, NULL);
    if (ps2_backup_log(&ps2_read_logs.attr))
        kprintf("pnp: PLATPS %s attr got=%lx err=%lx\n", ext, got, err);
    if (err) return (got & 0xFFFF) == 2 ? 0 : -1;
    /* Clear the diagnostic string in case exporting the ID fails before Driver is read. */
    driver[0] = 0;
    keys = ps2_export_keys(dn, id, sizeof(id), driver, sizeof(driver));
    if (ps2_backup_log(&ps2_read_logs.keys)) {
        /* The VxD formatter does not support string precision. */
        char short_id[61], short_driver[61];
        memcpy(short_id, id, sizeof(short_id) - 1);
        memcpy(short_driver, driver, sizeof(short_driver) - 1);
        short_id[60] = short_driver[60] = 0;
        kprintf("pnp: PLATPS %s keys n=%d id=%s driver=%s\n", ext, keys, short_id, short_driver);
    }
    if (keys <= 0) return -1;
    h = ifs_r0io(R0_OPENCREATFILE, 0x0020, 0, 0x01, file, NULL, &err, NULL);
    if (ps2_backup_log(&ps2_read_logs.open))
        kprintf("pnp: PLATPS %s open err=%lx\n", ext, err);
    if (err) return -1;
    /* Win98 SE can report the requested count when a read starts at EOF. */
    size = ifs_r0io(R0_GETFILESIZE, h, 0, 0, NULL, NULL, &err, NULL);
    log_read = ps2_backup_log(&ps2_read_logs.read);
    while (!err && size < max && n < size) {
        u32 want = size - n;
        got = ifs_r0io(R0_READFILE, h, want, n, text + n, NULL, &err, NULL);
        if (log_read && logged_reads < 2) {
            logged_reads++;
            kprintf("pnp: PLATPS %s read off=%lu want=%lu got=%lu err=%lx\n",
                    ext, n, want, got, err);
        }
        if (err || !got || got > want) break;
        n += got;
    }
    ifs_r0io(R0_CLOSEFILE, h, 0, 0, NULL, NULL, &close_err, NULL);
    if (log_read)
        kprintf("pnp: PLATPS %s size=%lu read n=%lu err=%lx close=%lx\n",
                ext, size, n, err, close_err);
    if (err || close_err) return -1;
    if (!size || size >= max) {
        if (ps2_backup_log(&ps2_read_logs.size)) {
            if (!size) kprintf("pnp: PLATPS %s read size == 0\n", ext);
            else kprintf("pnp: PLATPS %s read size >= max (%lu)\n", ext, max);
        }
        return 0;
    }
    if (n != size) {
        if (ps2_backup_log(&ps2_read_logs.incomplete))
            kprintf("pnp: PLATPS %s read stopped at %lu of %lu bytes\n", ext, n, size);
        return -1;
    }
    text[n] = 0;
    if (strlen(text) != n) {
        if (ps2_backup_log(&ps2_read_logs.length))
            kprintf("pnp: PLATPS %s read strlen != n\n", ext);
        return 0;
    }
    exact = ps2_parse(text, driver, id, recovery, v);
    if (!exact) fallback = ps2_parse(text, NULL, id, recovery, v);
    if (ps2_backup_log(&ps2_read_logs.parse))
        kprintf("pnp: PLATPS %s parse exact=%d null=%d\n", ext, exact, fallback);
    if (!exact && !fallback) return 0;
    log_result = ps2_backup_log(&ps2_read_logs.result);
    plat_loader = (!v->stand_in || log_result) && ps2_key_is(v->value[PS2_LOADER], mou_loader);
    real = !v->stand_in && !plat_loader;
    if (log_result)
        kprintf("pnp: PLATPS %s return=%d stand_in=%d plat_loader=%d\n",
                ext, real, (int)v->stand_in, plat_loader);
    return real;
}

static void ps2_log_backup_choice(int real)
{
    static u8 logs;
    if (ps2_backup_log(&logs))
        kprintf("pnp: PLATPS backup choice=%s\n", real ? "real" : "stand-in");
}

static int ps2_backup_have_disk(u32 dn)
{
    static struct ps2_pre_values v;
    static u8 pre_logs, reg_logs, bak_logs;
    char old[128], missing[PS2_VALUE_COUNT + 2] = {0};
    int i, real, from_pre, kind = mou_backup_kind(dn);
    u32 r;
    if (kind < 0) return 0;
    if (kind == MOU_REAL) return 1;
    real = ps2_read_backup(dn, "PRE", 0, &v);
    if (ps2_backup_log(&pre_logs))
        kprintf("pnp: PLATPS backup kind=%d real=%d ext=PRE\n", kind, real);
    if (real < 0) return 0;
    from_pre = real;
    if (!real && !kind) {
        /* Adopted by an older VxD with real values already saved. */
        r = reg_get_status(dn, "PlatOldDevLoader", old, sizeof(old), CM_REGISTRY_SOFTWARE);
        if (r != CR_SUCCESS && r != CR_NO_SUCH_VALUE) return 0;
        if (r == CR_SUCCESS && old[0] && !ps2_key_is(old, mou_loader)) {
            ps2_log_backup_choice(1);
            return reg_put(dn, "PlatBackup", "real", CM_REGISTRY_SOFTWARE) == CR_SUCCESS;
        }
    }
    if (!real) {
        real = ps2_read_backup(dn, "REG", 1, &v);
        if (ps2_backup_log(&reg_logs))
            kprintf("pnp: PLATPS backup kind=%d real=%d ext=REG\n", kind, real);
    }
    if (!real) {
        real = ps2_read_backup(dn, "BAK", 1, &v);
        if (ps2_backup_log(&bak_logs))
            kprintf("pnp: PLATPS backup kind=%d real=%d ext=BAK\n", kind, real);
    }
    if (!real && kind == MOU_STAND_IN) {
        ps2_log_backup_choice(0);
        return 1;
    }
    if (real < 0 || !ps2_backup_installed(dn)) return 0;
    for (i = 0; i < PS2_VALUE_COUNT; i++) {
        if (real) {
            unsigned bit = 1U << i;
            if ((v.skipped & bit) ||
                (i > PS2_DEVICE_DESC && !from_pre && !((v.present | v.missing) & bit)))
                missing[i] = '2';
            else missing[i] = (v.present & bit) ? '0' : '1';
            if (missing[i] == '0' && !mou_save_old(dn, ps2_value_names[i], v.value[i])) return 0;
        } else {
            int have = MOU_ABSENT;
            /* Have Disk keeps these three values in the driver key. */
            if (i >= PS2_MOUSE_DRIVER && i <= PS2_COM_INFO)
                have = mou_save(dn, i, CM_REGISTRY_SOFTWARE, NULL);
            if (have < 0) return 0;
            if (i <= PS2_DEVICE_DESC && i != PS2_OPTIONS) {
                if (!mou_save_old(dn, ps2_value_names[i], ps2_default(i))) return 0;
                have = MOU_SAVED;
            }
            missing[i] = (char)have;
        }
    }
    ps2_log_backup_choice(real);
    return reg_put(dn, "PlatOldMissing", missing, CM_REGISTRY_SOFTWARE) == CR_SUCCESS &&
           reg_put(dn, "PlatHadOptions", missing[PS2_OPTIONS] == '0' ? "1" : "0",
                   CM_REGISTRY_SOFTWARE) == CR_SUCCESS &&
           reg_put(dn, "PlatBackup", real ? "real" : "stand-in", CM_REGISTRY_SOFTWARE) == CR_SUCCESS;
}

static int ps2_saved_value(u32 dn, int i, char *value, u32 max)
{
    if (i == PS2_OPTIONS) return mou_old_options(dn, value, max);
    return mou_old(dn, i, value, max) ? 1 : -1;
}

static int ps2_open_node_key(u32 dn, int hardware, u32 *key)
{
    char id[200], driver[64], path[240];
    if (ps2_export_keys(dn, id, sizeof(id), driver, sizeof(driver)) <= 0) return 0;
    if (hardware) ksnprintf(path, sizeof(path), "Enum\\%s", id);
    else ksnprintf(path, sizeof(path), "System\\CurrentControlSet\\Services\\Class\\%s", driver);
    return !vmm_reg_open(0x80000002UL, path, key);   /* HKEY_LOCAL_MACHINE */
}

static int ps2_delete_value(u32 key, const char *name)
{
    u32 rc = vmm_reg_delete_value(key, name);
    return !rc || rc == 2;
}

static int ps2_remove_value(u32 dn, int i)
{
    u32 key;
    int ok;
    if (!ps2_open_node_key(dn, ps2_enum_value(i), &key)) return 0;
    ok = ps2_delete_value(key, ps2_value_names[i]);
    vmm_reg_close(key);
    return ok;
}

static int ps2_clear_backup(u32 dn)
{
    unsigned i;
    char name[32];
    u32 key;
    int ok;
    if (!ps2_open_node_key(dn, 0, &key)) return 0;
    ok = ps2_delete_value(key, "PlatBackup") &&
         ps2_delete_value(key, "PlatBackupWritten") &&
         ps2_delete_value(key, "PlatOldMissing") &&
         ps2_delete_value(key, "PlatHadOptions");
    for (i = 1; ok && i < PS2_VALUE_COUNT; i++) {
        ksnprintf(name, sizeof(name), "PlatOld%s", ps2_value_names[i]);
        ok = ps2_delete_value(key, name);
    }
    /* The marker commits cleanup. Until it is retired, retry needs the
       exact restored loader even if the disk backup is stale or absent. */
    if (ok) ok = ps2_delete_value(key, PS2_ADOPT_MARKER);
    if (ok && !ps2_delete_value(key, "PlatOldDevLoader"))
        kprintf("pnp: PS/2 mouse devnode %08lx: could not clear PlatOldDevLoader\n", dn);
    vmm_reg_close(key);
    return ok;
}

static int ps2_left_current;

/* Finishing old bookkeeping never replays driver values. First establish
   that the current loader is still the one that the interrupted restore put back. */
static int ps2_cleanup_owner(u32 dn, int pending, const char *loader)
{
    static struct ps2_pre_values backup;
    char saved[128];
    u32 rc = reg_get_status(dn, "PlatOldDevLoader", saved, sizeof(saved), CM_REGISTRY_SOFTWARE);
    if (rc == CR_SUCCESS && saved[0]) return ps2_key_is(loader, saved);
    if (rc != CR_SUCCESS && rc != CR_NO_SUCH_VALUE) return -1;
    if (pending == 3) return ps2_key_is(loader, ps2_default(PS2_LOADER));
    if (ps2_read_backup(dn, "REG", 1, &backup) > 0 ||
        ps2_read_backup(dn, "BAK", 1, &backup) > 0)
        return ps2_key_is(loader, backup.value[PS2_LOADER]);
    return -1;
}

/* PLATUNIN in a DOS box: Windows' values back on the PS/2 mouse devnodes PLAT took */
static int ps2_restore_node(u32 dn)
{
    char buf[64], v[128], missing[PS2_VALUE_COUNT + 2];
    u32 rc = reg_get_status(dn, "DevLoader", buf, sizeof(buf), CM_REGISTRY_SOFTWARE);
    int j, kind, pending, have;
    if (rc != CR_SUCCESS && rc != CR_NO_SUCH_VALUE) return -1;
    pending = mou_adopt_pending(dn);
    if (pending < 0) return -1;
    if (!ps2_key_is(buf, mou_loader)) {
        if (buf[0]) {
            if (pending >= 2) {
                have = ps2_cleanup_owner(dn, pending, buf);
                if (have < 0) return -1;
                if (have) {
                    kind = pending == 3 ? MOU_STAND_IN : MOU_REAL;
                    goto cleanup;
                }
            }
            ps2_left_current = 1;
            kprintf("pnp: PS/2 mouse devnode %08lx: left to its current driver\n", dn);  /* DRAFT */
            return 0;
        }
        if (pending) return -1;
        return 0;
    }
    if (!ps2_backup_have_disk(dn)) return -1;
    kind = mou_backup_kind(dn);
    if (kind < 0 || kind == MOU_CAPTURING || !mou_missing(dn, missing)) return -1;
    /* Keep adoption blocked while restoring the saved values. */
    if ((!pending && reg_put(dn, PS2_ADOPT_MARKER, PS2_ADOPT_STAGED, CM_REGISTRY_SOFTWARE) != CR_SUCCESS) ||
        reg_put(dn, "PlatBackupWritten", "0", CM_REGISTRY_SOFTWARE) != CR_SUCCESS) return -1;
    for (j = 1; j <= PS2_VALUE_COUNT; j++) {
        int i = j % PS2_VALUE_COUNT;   /* restore the loader last */
        u32 where = ps2_enum_value(i) ? CM_REGISTRY_HARDWARE : CM_REGISTRY_SOFTWARE;
        if (mou_leave_value(i, missing)) continue;
        if (missing[i] == '1') {
            if (i == PS2_LOADER || !ps2_remove_value(dn, i)) return -1;
            continue;
        }
        have = ps2_saved_value(dn, i, v, sizeof(v));
        if (i == PS2_LOADER) {
            const char *marker = kind == MOU_STAND_IN ? PS2_ADOPT_RESTORE_STAND_IN : PS2_ADOPT_RESTORE_REAL;
            if (have != 1 || !v[0] || same_nocase(v, mou_loader)) return -1;
            /* Record the loader actually being restored, which can come
               from PRE while REG still contains the stand-in. */
            if (!mou_save_old(dn, ps2_value_names[i], v) ||
                reg_put(dn, PS2_ADOPT_MARKER, marker, CM_REGISTRY_SOFTWARE) != CR_SUCCESS) return -1;
        }
        if (have < 0 || (have && reg_put(dn, ps2_value_names[i], v, where) != CR_SUCCESS)) return -1;
    }
cleanup:
    if (!ps2_clear_backup(dn)) return -1;
    kprintf("pnp: PS/2 mouse devnode %08lx: mouse driver restored\n", dn);
    if (kind == MOU_STAND_IN) ps2_restored_stand_in = 1;
    return 1;
}

int pnp_ps2_restore(void)
{
    u32 root, f = irq_save();
    int result = -1;
    if (ps2_registry_busy) {
        irq_restore(f);
        return -1;
    }
    ps2_registry_busy = 1;
    irq_restore(f);
    if (cm_locate_devnode(&root, NULL, 0) == CR_SUCCESS) {
        ps2_left_current = 0;
        result = ps2_walk_tree(root, 0, ps2_restore_node);
        if (!result && ps2_left_current && !ps2_restored_stand_in) result = PS2_RESTORE_LEFT;
        if (result >= 0 && ps2_restored_stand_in) {
            result |= PS2_RESTORE_STAND_IN;
            ps2_restored_stand_in = 0;
        }
    }
    ps2_registry_busy = 0;
    return result;
}

void pkg_sync(void)
{
    /* This package has no children to enumerate. */
}
