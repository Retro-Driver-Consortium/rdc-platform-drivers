/* A package's declared end, with the length encoding itself bounded. */
const u8 *acpi_aml_pkg_end(const u8 *pkg, const u8 *end, int *k)
{
    u32 pl;
    if (pkg >= end || end - pkg <= (*pkg >> 6)) return NULL;
    pl = pkglen(pkg, k);
    if (pl < (u32)*k || pl > (u32)(end - pkg)) return NULL;
    return pkg + pl;
}

static int aml_nullname, aml_single;    /* the last acpi_aml_path: NullName, one relative NameSeg */

/* Canonical paths have four bytes per segment and no leading backslash. */
const u8 *acpi_aml_path(const u8 *p, const u8 *end, const char *scope, char *path)
{
    int used = (int)strlen(scope), count = 1, i, prefixed = 0;
    if (p == end) return NULL;
    if (*p == '\\') {
        used = 0;
        prefixed = 1;
        p++;
    } else while (p < end && *p == '^') {
        if (!used) return NULL;
        used = used == 4 ? 0 : used - 5;
        prefixed = 1;
        p++;
    }
    if (p == end) return NULL;
    aml_nullname = *p == 0;
    aml_single = !prefixed && *p != 0 && *p != 0x2E && *p != 0x2F;
    switch (*p) {
    case 0: count = 0; p++; break;                  /* NullName */
    case 0x2E: count = 2; p++; break;
    case 0x2F:
        if (end - p < 2 || !p[1]) return NULL;
        count = p[1];
        p += 2;
        break;
    }
    if (end - p < 4 * count) return NULL;
    for (i = 0; i < 4 * count; i++)
        if (!acpi_segch(p[i], !(i & 3))) return NULL;
    if (path) {
        if (used + 5 * count - (!used && count) >= AML_PATH_SIZE) return NULL;
        memcpy(path, scope, used);
        while (count--) {
            if (used) path[used++] = '.';
            memcpy(path + used, p, 4);
            used += 4;
            p += 4;
        }
        path[used] = 0;
        return p;
    }
    return p + 4 * count;
}

const u8 *acpi_aml_arg(const u8 *p, const u8 *end, const char *scope, int simple)
{
    u32 ignored;
    int k;
    if (p == end) return NULL;
    k = acpi_aml_const(p, end, &ignored);
    if (k) return p + k;
    switch (*p) {
    case 0x0D:                                     /* String */
        for (p++; p < end; p++) if (!*p) return p + 1;
        return NULL;
    case 0x11: case 0x12: case 0x13:               /* Buffer, Package, VarPackage */
        return acpi_aml_pkg_end(p + 1, end, &k);
    }
    if (simple && *p >= 0x60 && *p <= 0x6E) return p + 1;  /* Local, Arg */
    return acpi_aml_path(p, end, scope, NULL);
}
