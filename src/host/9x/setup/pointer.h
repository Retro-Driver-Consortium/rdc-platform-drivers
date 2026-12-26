/* Early Windows pointer setup. All changes are added to the Setup file plan. */

#define RDC_MOUSE "RDCMOU.DRV"
#define RDC_WHEEL "RDCWHL.EXE"
#define PLAT_MOUSE "PLATMOU.DRV"
#define PLAT_WHEEL "PLATWHL.EXE"

static int sys_path(char *path, const char *win, const char *file)
{
    return join(path, win, "SYSTEM") || join(path, path, file);
}

/* An INI value can be absent, but an oversized value makes the edit invalid. */
static const struct {
    const char *name;
    long size;
    unsigned char digest[32];
} retired_files[] = {
#include <retired.inc>
};

static int pointer_digest_feed(S2Sha256 *hash, IMAGE *image, long start, long end)
{
    image->pos = start;
    while (image->pos < end) {
        long left = end - image->pos;
        unsigned n = left > BLOCK_SIZE ? BLOCK_SIZE : (unsigned)left;
        if (image_read(image_buffer, n, image) != n)
            return -1;
        s2_sha256_feed(hash, (unsigned char *)image_buffer, n);
    }
    return 0;
}

static int pointer_digest(IMAGE *image, unsigned char *digest)
{
    S2Sha256 hash;
    s2_sha256_init(&hash);
    if (pointer_digest_feed(&hash, image, 0, image->size))
        return -1;
    s2_sha256_finish(&hash, digest);
    return 0;
}

static int retired_image(IMAGE *image, const char *name)
{
    unsigned char digest[32];
    unsigned i;

    for (i = 0; i < sizeof(retired_files) / sizeof(retired_files[0]); i++)
        if (!stricmp(retired_files[i].name, name))
            break;
    if (i == sizeof(retired_files) / sizeof(retired_files[0]) ||
        image->size != retired_files[i].size)
        return 0;
    return !pointer_digest(image, digest) && !memcmp(digest, retired_files[i].digest, sizeof(digest));
}

static int sha_hex(IMAGE *image, char *value)
{
    unsigned char digest[32];
    unsigned i;
    if (pointer_digest(image, digest))
        return -1;
    for (i = 0; i < sizeof(digest); i++, value += 2)
        sprintf(value, "%02x", (unsigned)digest[i]);
    return 0;
}

static int pointer_hash(IMAGE *image, char *value)
{
    sprintf(value, "%ld ", image->size);
    return sha_hex(image, value + strlen(value));
}

static int retired_path(const char *path, const char *name)
{
    IMAGE image = {0};
    int match = exists(path) && !image_load(&image, path) && retired_image(&image, name);
    image_free(&image);
    return match;
}

static int read_value(TEXT *t, const char *section, const char *key, char *value)
{
    int r = ini_find(t, section, key, value);
    if (r < 0 && value)
        *value = 0;
    if (r == -2)
        t->error = -1;
    return r;
}

/* Resolve the configured name the same way regardless of Setup's cwd. */
static int mouse_path(const char *win, const char *value, char *full)
{
    char path[PMAX], unquoted[PMAX];
    size_t n = strlen(value);

    if (n >= PMAX)
        return -1;
    if (n >= 2 && (value[0] == '"' || value[0] == '\'') && value[n - 1] == value[0]) {
        n -= 2;
        memcpy(unquoted, value + 1, n);
        unquoted[n] = 0;
        value = unquoted;
    }
    if (!n || strpbrk(value, "\"*?"))
        return -1;
    if (value[0] == '\\' || value[0] == '/' || (n >= 2 && value[1] == ':')) {
        if (n >= 2 && value[1] == ':' && value[2] != '\\' && value[2] != '/')
            return -1;
        if (value[0] == '\\' || value[0] == '/') {
            if (n + 2 >= PMAX)
                return -1;
            sprintf(path, "%.2s%s", win, value);
            return truename(path, full);
        }
        return truename(value, full);
    }
    if (sys_path(path, win, value))
        return -1;
    if (!exists(path) && join(path, win, value))
        return -1;
    return truename(path, full);
}

static int mouse_is(const char *win, const char *value, const char *file)
{
    char path[PMAX], actual[PMAX], target[PMAX];

    if (!*value)
        return 0;
    if (sys_path(path, win, file) || truename(path, target) ||
        mouse_path(win, value, actual))
        return -1;
    return !stricmp(actual, target);
}

static const char *file_hash_key(const char *key)
{
    return !strcmp(key, "MouseFile") ? "MouseHash" : "WheelHash";
}

static int published_file(TEXT *sys, const char *key, IMAGE *live)
{
    char saved[VMAX], actual[80];

    if (read_value(sys, SAVESEC, file_hash_key(key), saved) < 0)
        return 0;
    return !pointer_hash(live, actual) && !stricmp(saved, actual);
}

static int winhid_device;

/* Coarse evidence is independent of the per-file ownership records. */
static int winhid_coarse(TEXT *sys)
{
    char value[VMAX];
    return winhid_device ||
           (ini_find(sys, "RDCHID", "Installed", value) >= 0 && !strcmp(value, "1"));
}

struct marker_file {
    struct marker_file *next;
    char path[PMAX];
    int matches;
};

enum marker_origin {
    MARKER_ORIGIN_ABSENT, MARKER_ORIGIN_WINHID,
    MARKER_ORIGIN_PLATFORM, MARKER_ORIGIN_NONE, MARKER_ORIGIN_FAILED
};

struct marker_part {
    enum marker_origin origin;
    unsigned long version[4];
    int pending, retry;
};

struct marker_binding {
    char *mouse, *device;
    int device_checked, device_matches;
};

struct owner_marker {
    struct owner_marker *next;
    struct marker_file *files;
    struct marker_part i2c;
    struct marker_binding binding;
    char root[PMAX];
    int bad;
};

static struct owner_marker *markers;
static int marker_alloc_failed;

static int marker_relative(const char *root, const char *relative, char *full)
{
    char path[PMAX];
    size_t n = strlen(root);
    const char *p = relative;
    if (!*p || *p == '\\' || strlen(p) > 128 || strpbrk(p, "/:\"*?<>|"))
        return -1;
    for (;;) {
        if (p[0] == '.' && p[1] == '.' && (!p[2] || p[2] == '\\'))
            return -1;
        p = strchr(p, '\\');
        if (!p)
            break;
        p++;
    }
    return join(path, root, relative) || truename(path, full) ||
           strnicmp(root, full, n) ||
           (root[n - 1] != '\\' && full[n] != '\\') ? -1 : 0;
}

static int pointer_version(const char *desc, unsigned long version[4], unsigned long max)
{
    unsigned i;
    for (i = 0; i < 4; i++) {
        unsigned long value = 0;
        if (*desc < '0' || *desc > '9')
            return 0;
        do {
            unsigned digit = *desc++ - '0';
            if (value > (max - digit) / 10)
                return 0;
            value = value * 10 + digit;
        } while (*desc >= '0' && *desc <= '9');
        version[i] = value;
        if (*desc++ != (i == 3 ? 0 : '.'))
            return 0;
    }
    return 1;
}

static int marker_sha(const char *value)
{
    return strlen(value) == 64 && strspn(value, "0123456789abcdef") == 64;
}

static int marker_matches(const char *path, const char *expected)
{
    IMAGE image = {0};
    char hash[65];
    int match = present(path) && !image_load(&image, path) &&
                !sha_hex(&image, hash) && !stricmp(expected, hash);
    image_free(&image);
    return match;
}

/* Read the platform call result for slice 1c. */
static int marker_part_load(TEXT *ini, struct marker_part *part)
{
    static const char section[] = "PLATFORM-I2C";
    char value[MARKER_LINE_MAX + 1];
    int result, installed;

    if (ini_sec(ini, section) < 0)
        return 0;
    if (ini_find(ini, section, "Origin", value) < 0)
        return -1;
    if (!strcmp(value, "installed-by-winhid"))
        part->origin = MARKER_ORIGIN_WINHID;
    else if (!strcmp(value, "platform"))
        part->origin = MARKER_ORIGIN_PLATFORM;
    else if (!strcmp(value, "none"))
        part->origin = MARKER_ORIGIN_NONE;
    else if (!strcmp(value, "failed"))
        part->origin = MARKER_ORIGIN_FAILED;
    else
        return -1;

    installed = part->origin == MARKER_ORIGIN_WINHID || part->origin == MARKER_ORIGIN_PLATFORM;
    result = ini_find(ini, section, "Version", value);
    if (installed ? result < 0 || !pointer_version(value, part->version, 65535UL) : result != -1)
        return -1;
    result = ini_find(ini, section, "Pending", value);
    if (result >= 0 && strcmp(value, "0") && strcmp(value, "1"))
        return -1;
    part->pending = result >= 0 && *value == '1';
    result = ini_find(ini, section, "Retry", value);
    if (result >= 0 && strcmp(value, "0") && strcmp(value, "1"))
        return -1;
    part->retry = result >= 0 && *value == '1';
    return ini_find(ini, section, "Log", value) >= 0 && strlen(value) > 128 ? -1 : 0;
}

static int marker_binding_load(TEXT *ini, struct owner_marker *marker)
{
    static const char section[] = "BINDING-9X";
    char value[MARKER_LINE_MAX + 1], path[PMAX], digest[65];
    char **target;
    const char *name;
    unsigned long version[4];

    if (ini_sec(ini, section) < 0)
        return 0;
    if (ini_find(ini, section, "Owner", value) < 0 || strcmp(value, "rdchid") ||
        ini_find(ini, section, "Path", value) < 0 ||
        marker_relative(marker->root, value, path) || stricmp(base(path), "RDCMOU.DRV") ||
        ini_find(ini, section, "Sha256", value) < 0 || !marker_sha(value))
        return -1;
    strcpy(digest, value);
    if (ini_find(ini, section, "Version", value) >= 0 &&
        !pointer_version(value, version, 65535UL))
        return -1;
    if (ini_find(ini, section, "Binding", value) < 0)
        return -1;
    if (!strncmp(value, "mousedrv:", 9)) {
        name = value + 9;
        target = &marker->binding.mouse;
        if (!*name || strpbrk(name, "\\/:\"*?<>|"))
            return -1;
    } else if (!strncmp(value, "devnode:", 8)) {
        name = value + 8;
        target = &marker->binding.device;
        if (!*name || strlen(name) > 128)
            return -1;
    } else
        return -1;

    if (marker_matches(path, digest)) {
        *target = strdup(name);
        if (!*target)
            return -1;
    }
    return 0;
}

/* The shared INI lookup takes the first entry. Reject duplicates first. */
static int marker_syntax(TEXT *ini)
{
    int i, j, header = -1;
    for (i = 0; i < ini->n; i++) {
        char *line = ini->l[i];
        const char *p = skipws(line), *end, *suffix;
        size_t name_len;
        int section = *p == '[';
        char delimiter = section ? ']' : '=';
        if (!*p || *p == ';')
            continue;
        if (section)
            p = skipws(p + 1);
        end = strchr(p, delimiter);
        if (!end || (!section && header < 0))
            return -1;
        if (section && *skipws(end + 1) && *skipws(end + 1) != ';')
            return -1;
        suffix = end;
        while (end > p && SP(end[-1]))
            end--;
        if (end == p)
            return -1;
        name_len = end - p;
        for (j = section ? 0 : header + 1; j < i; j++) {
            const char *q = skipws(ini->l[j]);
            if (section) {
                if (*q != '[')
                    continue;
                q = skipws(q + 1);
            } else if (*q == ';')
                continue;
            if (!strnicmp(p, q, name_len) && *skipws(q + name_len) == delimiter)
                return -1;
        }
        /* Trim names before the shared lookup applies its name-buffer limit. */
        if (section) {
            *line++ = '[';
            header = i;
        }
        memmove(line, p, name_len);
        memmove(line + name_len, suffix, strlen(suffix) + 1);
    }
    return 0;
}

static void marker_load(const char *dir)
{
    static const char *const sections[] = {
        "RDCHDRV", "RDCMOU", "RDCMO12", "RDCWHL", "PLAT386"
    };
    struct owner_marker *marker;
    struct marker_file *entry;
    char path[PMAX], full[PMAX], value[MARKER_LINE_MAX + 1];
    unsigned attr, status, i;
    unsigned long version[4];
    TEXT *ini;

    if (truename(dir, full) || join(path, full, "RDCHOWN.INI")) {
        marker_alloc_failed = 1;
        return;
    }
    for (marker = markers; marker; marker = marker->next)
        if (!stricmp(marker->root, full))
            return;
    status = _dos_getfileattr(path, &attr);
    if (status == 2 || status == 3)
        return;
    marker = calloc(1, sizeof(*marker));
    if (!marker) {
        marker_alloc_failed = 1;
        return;
    }
    strcpy(marker->root, full);
    marker->next = markers;
    markers = marker;
    ini = t_new();
    marker->bad = status || (attr & _A_SUBDIR) || t_load_lines(ini, path, 1) || marker_syntax(ini);
    for (i = 0; !marker->bad && i < sizeof(sections) / sizeof(sections[0]); i++) {
        const char *section = sections[i];
        char digest[65];
        if (ini_sec(ini, section) < 0)
            continue;
        if (ini_find(ini, section, "Owner", value) < 0 || strcmp(value, "rdchid") ||
            ini_find(ini, section, "Version", value) < 0 || !pointer_version(value, version, 65535UL) ||
            ini_find(ini, section, "Path", value) < 0 || marker_relative(marker->root, value, full) ||
            ini_find(ini, section, "Sha256", value) < 0 || !marker_sha(value)) {
            marker->bad = 1;
            break;
        }
        strcpy(digest, value);
        if ((ini_find(ini, section, "Binding", value) >= 0 && strlen(value) > 64) ||
            (!strcmp(section, "RDCMO12") && ini_find(ini, section, "LinkSha256", value) >= 0 &&
             !marker_sha(value))) {
            marker->bad = 1;
            break;
        }
        entry = calloc(1, sizeof(*entry));
        if (!entry) {
            marker->bad = 1;
            break;
        }
        strcpy(entry->path, full);
        entry->matches = marker_matches(full, digest);
        entry->next = marker->files;
        marker->files = entry;
    }
    if (!marker->bad)
        marker->bad = marker_part_load(ini, &marker->i2c) || marker_binding_load(ini, marker);
    t_free(ini);
    if (marker->bad)
        warn("unreadable winhid ownership marker in %s", marker->root);  /* DRAFT */
}

static void marker_tree(const char *dir)
{
    struct winst w;
    if (win_probe(dir, &w))
        marker_load(w.dir);
}

/* 1 means owned, -1 means foreign, 0 means no claim. */
static int marker_claim(const char *path)
{
    struct owner_marker *marker;
    struct marker_file *entry;
    char full[PMAX];
    int claim = 0;
    if (marker_alloc_failed || truename(path, full))
        return -1;
    for (marker = markers; marker; marker = marker->next) {
        size_t n = strlen(marker->root);
        if (marker->bad && !strnicmp(full, marker->root, n) &&
            (!full[n] || full[n] == '\\' || marker->root[n - 1] == '\\'))
            return -1;
        for (entry = marker->files; entry; entry = entry->next)
            if (!stricmp(entry->path, full)) {
                if (!entry->matches)
                    return -1;
                claim = 1;
            }
    }
    return claim;
}

static int marked_pair(const char *dir)
{
    char path[PMAX];
    return *dir && (join(path, dir, SYSFILE) || marker_claim(path) ||
                    join(path, dir, "PLATCORE.BIN") || marker_claim(path));
}

static int marker_pointer(TEXT *sys, const char *win)
{
    char value[VMAX], full[PMAX];
    if (read_value(sys, "boot", "mouse.drv", value) >= 0 &&
        !mouse_path(win, value, full))
        return marker_claim(full);
    return 0;
}

static void read_markers(const char *cfg)
{
    char dir[PMAX];
    int i;
    dir_of(dir, cfg);
    marker_load(dir);
    for (i = 0; i < nwins; i++)
        marker_load(wins[i].dir);
    win_scan_each(marker_tree);
}

/* Compare complete tokens without copying or truncating them. Keep the
   delimiters and quoting of unrelated entries exactly as written. */
static int load_edit(char *value, const char *match, int mode, const char *win, const char *add, int *found)
{
    char *p = value, *out = value;
    const char *start, *end, *name;
    size_t n, length = strlen(match);
    int quoted, equivalent;

    *found = 0;
    while (*p) {
        if (SP(*p) || *p == ',') {
            *out++ = *p++;
            continue;
        }
        start = p;
        quoted = 0;
        do {
            if (*p == '"')
                quoted = !quoted;
            p++;
        } while (*p && (quoted || (!SP(*p) && *p != ',')));
        if (quoted)
            return -1;
        name = start + (*start == '"');
        end = p - (p[-1] == '"');
        if (mode == 1) {
            const char *q;
            for (q = name; q < end; q++)
                if (*q == '\\' || *q == ':' || *q == '/')
                    name = q + 1;
        }
        n = end >= name ? (size_t)(end - name) : 0;
        equivalent = n == length && !strnicmp(name, match, n);
        if (mode == 1) {
            const char *dot = memchr(name, '.', n);
            size_t stem = dot ? (size_t)(dot - name) : n;
            equivalent = length >= 4 && stem == length - 4 &&
                         !strnicmp(name, match, stem);
        }
        if (mode == 2 && !equivalent && n && n < PMAX) {
            char token[PMAX], resolved[PMAX];
            memcpy(token, name, n);
            token[n] = 0;
            equivalent = !mouse_path(win, token, resolved) && !stricmp(resolved, match);
        }
        if (equivalent && (mode == 1 || !*found))
            *found = 1;
        else {
            n = p - start;
            memmove(out, start, n);
            out += n;
        }
    }
    *out = 0;
    /* For removal, leave unrelated tokens and their separators alone. */
    if (add) {
        n = strlen(value);
        if (n + strlen(add) + (n && !SP(value[n - 1])) >= VMAX)
            return -1;
        if (n && !SP(value[n - 1]))
            strcat(value, " ");
        strcat(value, add);
    }
    return 0;
}

static int remove_wheel_token(char *value, const char *path, const char *win, int *found)
{
    if (load_edit(value, path, 0, NULL, NULL, found))
        return -1;
    return *found ? 0 : load_edit(value, path, 2, win, NULL, found);
}

struct early_pair {
    char bin[PMAX], ovl[PMAX], wpb[PMAX], wpo[PMAX], record[PMAX];
    IMAGE image[4];
    char desc[256];
};

static void pair_free(struct early_pair *pair)
{
    unsigned i;
    for (i = 0; i < 4; i++)
        image_free(&pair->image[i]);
}

/* The record binds the linked and saved pairs by their byte counts and
   fingerprints. This also detects replacement of either live image. */
static unsigned long image_fingerprint(IMAGE *im)
{
    unsigned long hash = 2166136261UL;
    unsigned i;
    im->pos = 0;
    while (im->pos < im->size) {
        long left = im->size - im->pos;
        unsigned n = left > BLOCK_SIZE ? BLOCK_SIZE : (unsigned)left;
        if (image_read(image_buffer, n, im) != n)
            break;
        for (i = 0; i < n; i++)
            hash = (hash ^ (unsigned char)image_buffer[i]) * 16777619UL;
    }
    return hash & 0xFFFFFFFFUL;
}

static int linked_pair_open(const struct winst *w, struct early_pair *pair)
{
    const char *bin = w->ver == WV_1X ? "WIN100.BIN" : "WIN200.BIN";
    return join(pair->bin, w->dir, bin) || with_ext(pair->ovl, pair->bin, "OVL") ||
           with_ext(pair->wpb, pair->bin, "WPB") || with_ext(pair->wpo, pair->bin, "WPO") ||
           with_ext(pair->record, pair->bin, "WPM") ||
           image_load(&pair->image[0], pair->bin) || image_load(&pair->image[1], pair->ovl) ||
           !module_desc(&pair->image[0], &pair->image[1], pair->desc, sizeof(pair->desc));
}

static int linked_pair_saved(struct early_pair *pair)
{
    char desc[256];
    return image_load(&pair->image[2], pair->wpb) || image_load(&pair->image[3], pair->wpo) ||
           !module_desc(&pair->image[2], &pair->image[3], desc, sizeof(desc));
}

static const char plat_description[] = "PLATMOU PS/2 mouse driver for Windows 1.x/2.x";

static int pair_record(IMAGE *saved, IMAGE *bin, IMAGE *ovl,
                       const char *kind, const char *desc, char *record)
{
    if (!*desc || strchr(desc, '\r') || strchr(desc, '\n'))
        return -1;
    sprintf(record, "PLAT POINTER 1 %s\r\n%ld %08lX %ld %08lX\r\n%ld %08lX %ld %08lX\r\n%s\r\n",
            kind, bin->size, image_fingerprint(bin), ovl->size, image_fingerprint(ovl),
            saved[0].size, image_fingerprint(&saved[0]),
            saved[1].size, image_fingerprint(&saved[1]), desc);
    return bin->error || ovl->error || saved[0].error || saved[1].error ? -1 : 0;
}

static int record_matches(struct early_pair *pair, const char *kind)
{
    char expected[400], actual[400];
    FILE *f;
    size_t n;
    int bad;

    if (pair_record(pair->image + 2, &pair->image[0], &pair->image[1], kind, pair->desc, expected))
        return 0;
    f = fopen(pair->record, "rb");
    if (!f)
        return 0;
    n = fread(actual, 1, sizeof(actual), f);
    bad = ferror(f);
    fclose(f);
    return !bad && n == strlen(expected) && !memcmp(expected, actual, n);
}

/* An older installation has no record. Reproduce its linked images from
   the backups and the retired package driver before trusting the backups. */
static void legacy_evidence_message(void)
{
    puts("Cannot verify the legacy linked mouse and its backups. Place the earlier "
         "PLATMO12.DRV in the staging folder or on the media.");  /* DRAFT */
}

#ifndef UNINST
static void retained_pointer(const char *driver)
{
    printf("  Mouse: %s gets no pointer motion with this DOS pair. "
           "Choose a compatible mouse driver in Windows Setup.\n", driver);  /* DRAFT */
}

#endif

static int legacy_pair_matches(struct early_pair *pair, const char *stage, const char *media)
{
    IMAGE driver = {0}, bin = {0}, ovl = {0};
    char path[PMAX];
    struct change *last = last_change;
    int verified = 0;

    if (stage && *stage && !join(path, stage, "PLATMO12.DRV") &&
        !image_load(&driver, path) && !retired_image(&driver, "PLATMO12.DRV"))
        image_free(&driver);
    if (!driver.opened &&
        (!media || !*media || join(path, media, "PLATMO12.DRV") ||
         image_load(&driver, path) || !retired_image(&driver, "PLATMO12.DRV"))) {
        image_free(&driver);
        return 0;
    }
    if (!plan_open(pair->bin, &bin) && !plan_open(pair->ovl, &ovl) &&
        link_module(&driver, &pair->image[2], &pair->image[3], &bin, &ovl)) {
        verified = bin.size == pair->image[0].size && ovl.size == pair->image[1].size &&
                   image_fingerprint(&bin) == image_fingerprint(&pair->image[0]) &&
                   image_fingerprint(&ovl) == image_fingerprint(&pair->image[1]) &&
                   !bin.error && !ovl.error && !pair->image[0].error && !pair->image[1].error;
    }
    image_free(&driver);
    image_free(&bin);
    image_free(&ovl);
    plan_trim(last);
    return verified;
}

#define OWNER_LIST "PLATOWN.LST"

struct pointer_owner {
    struct pointer_owner *next;
    char dir[PMAX];
    char kind;
    int rdchid;
};

struct pointer_stage {
    struct pointer_stage *next;
    struct pointer_owner *owners;
    char dir[PMAX];
    int loaded, changed, device;
};

static struct pointer_stage *pointer_stages;

/* Include CONFIG.SYS package directories and recorded owners in discovery. */
static void pointer_trees(void (*visit)(const char *))
{
    struct pointer_stage *stage;
    struct pointer_owner *owner;
    int i;

    for (i = 0; i < nwins; i++)
        visit(wins[i].dir);
    for (stage = pointer_stages; stage; stage = stage->next) {
        visit(stage->dir);
        for (owner = stage->owners; owner; owner = owner->next)
            visit(owner->dir);
    }
    win_scan_each(visit);
}

struct wheel_retirement {
    struct wheel_retirement *next;
    char path[PMAX], backup[PMAX];
    int retire;
};

static struct wheel_retirement *wheel_retirements;
static const char *wheel_name;
static int wheel_used;

static void scan_wheel(const char *dir)
{
    struct winst w;
    struct change *edit;
    char path[PMAX], value[VMAX];
    TEXT *t;
    unsigned attr, file_status;
    int found, status, i, windows = 0;

    if (wheel_used || !win_probe(dir, &w))
        return;
    if (join(path, w.dir, "WIN.INI")) {
        wheel_used = 1;
        return;
    }
    edit = planned_change(path);
    t = t_new();
    status = t_load(t, edit ? edit->tmp : path);
    file_status = _dos_getfileattr(path, &attr);
    wheel_used = status < 0 || (status && (edit || (file_status != 2 && file_status != 3)));
    for (i = 0; !wheel_used && !status && i < t->n; i++) {
        const char *line = skipws(t->l[i]), *eq;
        size_t n;
        if (*line == '[') {
            windows = !strnicmp(line, "[windows]", 9);
            continue;
        }
        if (!windows || *line == ';' || !(eq = strchr(line, '=')))
            continue;
        n = eq - line;
        while (n && SP(line[n - 1])) n--;
        if ((n != 3 || strnicmp(line, "run", n)) &&
            (n != 4 || strnicmp(line, "load", n)))
            continue;
        line = skipws(eq + 1);
        if (strlen(line) >= sizeof(value)) {
            wheel_used = 1;
            break;
        }
        strcpy(value, line);
        wheel_used = load_edit(value, wheel_name, 1, NULL, NULL, &found) || found;
    }
    t_free(t);
}

static int wheel_referenced(const char *path)
{
    wheel_name = base(path);
    wheel_used = 0;
    pointer_trees(scan_wheel);
    if (wheel_used)
        warn("wheel helper kept because Windows startup may still use it: %s", path);  /* DRAFT */
    return wheel_used;
}

static int queue_wheel(const char *path, const char *backup, int retire)
{
    struct wheel_retirement *item = malloc(sizeof(*item));
    if (!item)
        return -1;
    strcpy(item->path, path);
    strcpy(item->backup, backup ? backup : "");
    item->retire = retire;
    item->next = wheel_retirements;
    wheel_retirements = item;
    return 0;
}

static int finish_wheels(int apply)
{
    struct wheel_retirement *item;
    int error = 0;

    while ((item = wheel_retirements) != NULL) {
        wheel_retirements = item->next;
        if (apply && !error && !wheel_referenced(item->path) && item->retire) {
            if (*item->backup)
                error = plan_copy(item->backup, item->path) || plan_delete(item->backup);
            else
                error = plan_delete(item->path);
        }
        free(item);
    }
    return error;
}

static char owner_kind(const struct winst *w)
{
    return w->ver >= WV_30 ? '3' : (w->ver == WV_1X ? '1' : '2');
}

static int add_owner(struct pointer_stage *stage, const char *dir, char kind, int rdchid)
{
    struct pointer_owner **link = &stage->owners, *owner;

    while (*link) {
        if (!stricmp((*link)->dir, dir))
            return (*link)->kind == kind ? 0 : -1;
        link = &(*link)->next;
    }
    owner = malloc(sizeof(*owner));
    if (!owner)
        return -1;
    strcpy(owner->dir, dir);
    owner->kind = kind;
    owner->rdchid = rdchid;
    owner->next = NULL;
    *link = owner;
    stage->changed = 1;
    return 0;
}

static void drop_stage_owners(struct pointer_stage *stage)
{
    while (stage->owners) {
        struct pointer_owner *owner = stage->owners;
        stage->owners = owner->next;
        free(owner);
        stage->changed = 1;
    }
}

static int read_owners(struct pointer_stage *stage, const char *path)
{
    char line[PMAX + 17], full[PMAX], *dir, *by;
    int rdchid, old_format = 0;
    unsigned attr, status = _dos_getfileattr(path, &attr);
    FILE *f;
    int bad = 0;

    if (status == 2 || status == 3)
        return 0;
    if (status || (attr & _A_SUBDIR) || !(f = fopen(path, "rb")))
        return -1;
    while (fgets(line, sizeof(line), f)) {
        dir = line + 2;
        if (line[0] < '1' || line[0] > '3' || line[1] != ' ' ||
            !strchr(line, '\n') || !isalpha((unsigned char)dir[0]) ||
            dir[1] != ':' || dir[2] != '\\') {
            bad = 1;
            break;
        }
        dir[strcspn(dir, "\r\n")] = 0;
        by = strrchr(dir, ' ');
        rdchid = by && !strcmp(by, " by=rdchid");
        if (rdchid || (by && !strcmp(by, " by=platform")))
            *by = 0;
        else if (by && !strncmp(by, " by=", 4)) {
            bad = 1;
            break;
        } else
            old_format = 1;
        if (strpbrk(dir, "\"*?") || truename(dir, full) ||
            add_owner(stage, full, line[0], rdchid)) {
            bad = 1;
            break;
        }
    }
    bad |= ferror(f);
    bad |= fclose(f) != 0;
    stage->loaded = 1;
    stage->changed = old_format;
    return bad ? -1 : 0;
}

static struct pointer_stage *owner_stage(const char *dir)
{
    struct pointer_stage *stage;
    char path[PMAX];

    for (stage = pointer_stages; stage; stage = stage->next)
        if (!stricmp(stage->dir, dir))
            return stage;
    stage = calloc(1, sizeof(*stage));
    if (!stage)
        return NULL;
    if (join(path, dir, OWNER_LIST)) {
        free(stage);
        return NULL;
    }
    strcpy(stage->dir, dir);
    if (read_owners(stage, path)) {
        printf("Cannot read pointer owner list %s.\n", path);  /* DRAFT */
        drop_stage_owners(stage);
        free(stage);
        return NULL;
    }
    stage->next = pointer_stages;
    pointer_stages = stage;
    return stage;
}

static int read_pointer_config(const char *cfg, char *first)
{
    TEXT *t = t_new();
    struct pointer_stage *stage;
    char token[PMAX], path[PMAX], dir[PMAX];
    unsigned attr, status = _dos_getfileattr(cfg, &attr);
    int i, bad = 0;

    *first = 0;
    if (status == 2 || status == 3) {
        t_free(t);
        return 0;
    }
    if (status || (attr & _A_SUBDIR) || t_load(t, cfg) != 0)
        bad = 1;
    for (i = 0; i < t->n && !bad; i++) {
        if (dev_line(t->l[i], "RDCHDRV.SYS", NULL, NULL))
            winhid_device = 1;
        if (!dev_line(t->l[i], SYSFILE, token, NULL))
            continue;
        if (config_device_path(token, path)) {
            printf("Cannot resolve pointer driver path in %s: %s\n", cfg, t->l[i]);  /* DRAFT */
            bad = 1;
        } else {
            dir_of(dir, path);
            stage = owner_stage(dir);
            if (!stage)
                bad = 1;
            else {
                stage->device = 1;
                if (!*first)
                    strcpy(first, dir);
            }
        }
    }
    t_free(t);
    if (bad)
        printf("Cannot verify pointer ownership from %s.\n", cfg);  /* DRAFT */
    return bad ? -1 : 0;
}

static int plan_owners(void)
{
    struct pointer_stage *stage;
    struct pointer_owner *owner;
    char path[PMAX], line[PMAX + 17];

    for (stage = pointer_stages; stage; stage = stage->next) {
        IMAGE image = {0};
        if (!stage->changed)
            continue;
        if (join(path, stage->dir, OWNER_LIST))
            return -1;
        if (!stage->owners) {
            if (stage->loaded && plan_delete(path))
                return -1;
            continue;
        }
        if (plan_open(path, &image))
            return -1;
        for (owner = stage->owners; owner; owner = owner->next) {
            sprintf(line, "%c %s by=%s\r\n", owner->kind, owner->dir,
                    owner->rdchid ? "rdchid" : "platform");
            image_write(line, strlen(line), &image);
        }
        if (image_free(&image))
            return -1;
    }
    return 0;
}

static void free_pointer_stages(void)
{
    while (pointer_stages) {
        struct pointer_stage *stage = pointer_stages;
        pointer_stages = stage->next;
        drop_stage_owners(stage);
        free(stage);
    }
}

#ifdef UNINST
static void remove_owner(const char *dir)
{
    struct pointer_stage *stage;
    struct pointer_owner **link, *owner;

    for (stage = pointer_stages; stage; stage = stage->next)
        for (link = &stage->owners; (owner = *link) != NULL; link = &owner->next)
            if (!stricmp(owner->dir, dir)) {
                *link = owner->next;
                free(owner);
                stage->changed = 1;
                break;
            }
}

static int remaining_owners(void)
{
    struct pointer_stage *stage;
    struct pointer_owner *owner;
    int remaining = 0;

    for (stage = pointer_stages; stage; stage = stage->next)
        for (owner = stage->owners; owner; owner = owner->next) {
            printf("  Pointer handoff remains in %s.\n", owner->dir);  /* DRAFT */
            remaining = 1;
        }
    return remaining;
}

static int missing_restore(const char *dir, const char *name)
{
    if (in_dir(dir, name))
        return 0;
    printf("  Missing pointer restore file: %s\\%s\n", dir, name);  /* DRAFT */
    return 1;
}

static void report_missing_owner_restore(const char *win)
{
    struct pointer_stage *stage;
    struct pointer_owner *owner;
    char dir[PMAX], file[12];

    if (truename(win, dir))
        return;
    for (stage = pointer_stages; stage; stage = stage->next)
        for (owner = stage->owners; owner; owner = owner->next)
            if (!stricmp(owner->dir, dir)) {
                missing_restore(dir, "WIN.INI");
                if (owner->kind == '3')
                    missing_restore(dir, "SYSTEM.INI");
                else {
                    sprintf(file, "WIN%c00.WPM", owner->kind);
                    missing_restore(dir, file);
                    strcpy(file + 7, "WPB");
                    missing_restore(dir, file);
                    strcpy(file + 7, "WPO");
                    missing_restore(dir, file);
                }
                return;
            }
}

static int check_owner_restore(const struct winst *w)
{
    struct pointer_stage *stage;
    struct pointer_owner *owner;
    char file[12];
    int missing = 0;

    for (stage = pointer_stages; stage; stage = stage->next)
        for (owner = stage->owners; owner; owner = owner->next)
            if (!stricmp(owner->dir, w->dir)) {
                if (owner->kind == '3') {
                    TEXT *sys = t_new();
                    char path[PMAX], value[VMAX];
                    missing |= missing_restore(w->dir, "SYSTEM.INI");
                    missing |= missing_restore(w->dir, "WIN.INI");
                    if (!join(path, w->dir, "SYSTEM.INI") && !t_load(sys, path) &&
                        !marker_claim(path) && !marker_pointer(sys, w->dir)) {
                        if (read_value(sys, SAVESEC, "Pointer", value) < 0 ||
                            read_value(sys, SAVESEC, "OldMouse", value) < 0 ||
                            read_value(sys, SAVESEC, "OldMouseDesc", value) < 0) {
                            printf("  Missing pointer restore data in %s [PLATDRV].\n", path);  /* DRAFT */
                            missing = 1;
                        }
                        if (read_value(sys, SAVESEC, "MouseFile", value) >= 0 &&
                            !strcmp(value, "saved"))
                            missing |= missing_restore(w->dir, "SYSTEM\\RDCMOU.WPB");
                        if (read_value(sys, SAVESEC, "WheelFile", value) >= 0 &&
                            !strcmp(value, "saved"))
                            missing |= missing_restore(w->dir, "SYSTEM\\RDCWHL.WPB");
                    }
                    t_free(sys);
                } else {
                    sprintf(file, "WIN%c00.WPM", owner->kind);
                    missing |= missing_restore(w->dir, file);
                    strcpy(file + 7, "WPB");
                    missing |= missing_restore(w->dir, file);
                    strcpy(file + 7, "WPO");
                    missing |= missing_restore(w->dir, file);
                }
                if (missing || owner->kind != owner_kind(w))
                    return -1;
            }
    return 0;
}
#else
static int carry_owners(struct pointer_stage *destination)
{
    struct pointer_stage *stage;
    struct pointer_owner *owner;

    for (stage = pointer_stages; stage; stage = stage->next) {
        if (!stage->device || stage == destination)
            continue;
        for (owner = stage->owners; owner; owner = owner->next)
            if (add_owner(destination, owner->dir, owner->kind, owner->rdchid))
                return -1;
        drop_stage_owners(stage);
    }
    return 0;
}
#endif

#ifndef UNINST
/* The DOS core's pairing dword and the loader's adjacent control-block stores
   are the on-disk fields checked by the DOS build's capability check. */
static int pointer_pair(const char *media, int package)
{
    unsigned char b[30];
    unsigned long caps = 0;
    char path[PMAX];
    FILE *f;
    unsigned version = 0, core = 0, cb, matches = 0;
    int c;

    if (package)
        pkg_file(path, media, "PLATCORE.BIN");
    else if (join(path, media, "PLATCORE.BIN"))
        return -1;
    f = fopen(path, "rb");
    if (f) {
        if (!fseek(f, 72L, SEEK_SET) && fread(b, 1, 4, f) == 4 && !b[2] && !b[3])
            core = b[0] | ((unsigned)b[1] << 8);
        fclose(f);
    }
    if (package)
        pkg_file(path, media, "PLATDRV.SYS");
    else if (join(path, media, "PLATDRV.SYS"))
        return -1;
    f = fopen(path, "rb");
    if (f) {
        while ((c = getc(f)) != EOF) {
            if (c != 0x66)
                continue;
            if (fread(b + 1, 1, sizeof(b) - 1, f) != sizeof(b) - 1)
                break;
            cb = b[3] | ((unsigned)b[4] << 8);
            if (!memcmp(b + 1, "\xc7\x06", 2) && !memcmp(b + 5, "W3CB", 4) &&
                !memcmp(b + 9, "\xc7\x06", 2) && !memcmp(b + 15, "\x66\xc7\x06", 3) &&
                !memcmp(b + 24, "\xc7\x06", 2) && b[28] == 0 && b[29] == 8 &&
                (b[11] | ((unsigned)b[12] << 8)) == cb + 4 &&
                (b[18] | ((unsigned)b[19] << 8)) == cb + 16 &&
                (b[26] | ((unsigned)b[27] << 8)) == cb + 6) {
                version = b[13] | ((unsigned)b[14] << 8);
                caps = b[20] | ((unsigned long)b[21] << 8) |
                       ((unsigned long)b[22] << 16) | ((unsigned long)b[23] << 24);
                matches++;
            } else if (fseek(f, -(long)(sizeof(b) - 1), SEEK_CUR))
                break;
        }
        fclose(f);
    }
    if (version != 0x0123 && core != 0x0123)
        return 0;
    if (matches == 1 && version == core &&
        (caps == 0x8000000eUL || caps == 0x8000002eUL || caps == 0x8000006eUL))
        return 1;
    if (package)
        puts("The 0123h DOS pair has mismatched versions or an invalid capability word.");  /* DRAFT */
    return -1;
}

/* A PLAT record from the optional older-pair route is not a handoff. */
static int early_handoff_owner(const struct winst *w)
{
    char path[PMAX], signature[sizeof("PLAT POINTER 1 PLAT") - 1];
    const char *name = w->ver == WV_1X ? "WIN100.WPM" : "WIN200.WPM";
    FILE *file;
    int older;

    if (join(path, w->dir, name) || !present(path))
        return 0;
    file = fopen(path, "rb");
    if (!file)
        return 1;
    older = fread(signature, 1, sizeof(signature), file) == sizeof(signature) &&
            !memcmp(signature, "PLAT POINTER 1 PLAT", sizeof(signature));
    fclose(file);
    return !older;
}

static int handoff_owner(const struct winst *w)
{
    char path[PMAX], value[VMAX];
    TEXT *t;
    int marked;

    if (IS9X(w))
        return 0;
    if (w->ver < WV_30)
        return early_handoff_owner(w);
    t = t_new();
    marked = join(path, w->dir, "SYSTEM.INI") || t_load(t, path) != 0 ||
             read_value(t, SAVESEC, "Pointer", value) != -1;
    t_free(t);
    return marked;
}

static int outside_legacy_route;

static void scan_legacy_route(const char *dir)
{
    struct winst w;
    char path[PMAX], value[VMAX];
    int i, legacy = 0;

    if (outside_legacy_route || !win_probe(dir, &w))
        return;
    for (i = 0; i < nwins; i++)
        if (!stricmp(w.dir, wins[i].dir))
            return;
    if (w.ver < WV_30) {
        struct early_pair pair = {0};
        if (!linked_pair_open(&w, &pair))
            legacy = !strnicmp(pair.desc, "PLATMOU", 7) ||
                     !strnicmp(pair.desc, "PLATMO12", 8);
        pair_free(&pair);
    } else {
        TEXT *t = t_new();
        if (!join(path, w.dir, "SYSTEM.INI") && !t_load(t, path) &&
            read_value(t, "boot", "mouse.drv", value) >= 0)
            legacy = old_mouse_value(value);
        t_free(t);
    }
    if (legacy) {
        printf("Legacy platform mouse in %s. Include it with /W:%s or /ALL.\n",
               w.dir, w.dir);  /* DRAFT */
        outside_legacy_route = 1;
    }
}

static int legacy_handoff;

static void scan_handoff(const char *dir)
{
    struct winst w;

    if (!legacy_handoff && win_probe(dir, &w) && handoff_owner(&w))
        legacy_handoff = 1;
}

static int refuse_downgrade(struct pointer_stage *destination, int write_config)
{
    struct pointer_stage *stage;
    int i, scan = 0, protect = 0;

    for (stage = pointer_stages; stage; stage = stage->next) {
        if (stage != destination && (!write_config || !stage->device))
            continue;
        if (stage->owners || (stage->device && pointer_pair(stage->dir, 0) != 0))
            protect = 1;
        if (!stage->loaded && stage->device)
            scan = 1;
    }
    if (!protect && scan) {
        for (i = 0; i < nwins && !legacy_handoff; i++)
            legacy_handoff = handoff_owner(&wins[i]);
        pointer_trees(scan_handoff);
        protect = legacy_handoff;
    }
    if (protect)
        puts("Remove the existing Windows pointer installation before changing DOS pairs.");  /* DRAFT */
    return protect;
}

static const char *const kit_files[] = { RDC_MOUSE, "RDCMO12.DRV", RDC_WHEEL };
static IMAGE kit_images[3];

#define KIT_IMAGE_MAX 65536L
static const char *const kit_modules[] = { "RDCMOU", "RDCMO12", "RDCWHL" };
static unsigned long kit_versions[3][4];

static int description_version(const char *desc, unsigned index, unsigned long *version)
{
    const char *prefix = index == 2 ? "RDC WinHID wheel helper " : "RDC WinHID mouse driver ";
    return !strncmp(desc, prefix, strlen(prefix)) &&
           pointer_version(desc + strlen(prefix), version, 0xFFFFFFFFUL);
}

static int kit_identity(IMAGE *image, unsigned index, unsigned long *version, int release)
{
    unsigned char header[0x40], name[258];
    unsigned long ne, offset;
    unsigned size, n, expected;

    image->pos = 0;
    if (image->size > KIT_IMAGE_MAX ||
        image_read(header, sizeof(header), image) != sizeof(header) || memcmp(header, "MZ", 2))
        return 0;
    ne = rdw(header + 0x3c) | ((unsigned long)rdw(header + 0x3e) << 16);
    if (ne < 0x40 || ne > (unsigned long)image->size)
        return 0;
    image->pos = ne;
    if (image_read(header, sizeof(header), image) != sizeof(header) || memcmp(header, "NE", 2))
        return 0;
    expected = rdw(header + 0x3e);
    if (release && (index == 1 ? expected != 0 : expected != 0x0300 && expected != 0x030A))
        return 0;
    n = strlen(kit_modules[index]);
    offset = rdw(header + 0x26);
    if (offset < sizeof(header))
        return 0;
    image->pos = ne + offset;
    if (image_read(name, n + 3, image) != n + 3 || name[0] != n ||
        memcmp(name + 1, kit_modules[index], n) || rdw(name + n + 1))
        return 0;
    size = rdw(header + 0x20);
    offset = rdw(header + 0x2c) | ((unsigned long)rdw(header + 0x2e) << 16);
    if (size < 4 || offset < ne + sizeof(header) || offset > (unsigned long)image->size ||
        size > (unsigned long)image->size - offset)
        return 0;
    image->pos = offset;
    if (image_read(name, 1, image) != 1)
        return 0;
    n = name[0];
    if (n + 3 > size || image_read(name, n + 2, image) != n + 2 ||
        memchr(name, 0, n) || rdw(name + n))
        return 0;
    name[n] = 0;
    return description_version((char *)name, index, version);
}

static int kit_manifest(const char *dir, char hashes[3][65])
{
    char root[PMAX], path[PMAX], line[512];
    unsigned i, n;
    int seen = 0, bad = 0;
    FILE *f;

    dir_of(root, dir);
    if (join(path, root, "SHA256.TXT") || !(f = fopen(path, "rb")))
        return -1;
    while (fgets(line, sizeof(line), f)) {
        char *entry;
        if (!strchr(line, '\n') && !feof(f)) {
            bad = 1;
            break;
        }
        line[strcspn(line, "\r\n")] = 0;
        if (strlen(line) < 66 || line[64] != ' ' || line[65] != ' ')
            continue;
        entry = line + 66;
        if ((strnicmp(entry, "win1-3\\", 7) && strnicmp(entry, "win1-3/", 7)))
            continue;
        for (i = 0; i < 3; i++)
            if (!stricmp(entry + 7, kit_files[i])) {
                for (n = 0; n < 64 && isxdigit((unsigned char)line[n]); n++)
                    ;
                if (n != 64 || (seen & (1 << i)))
                    bad = 1;
                memcpy(hashes[i], line, 64);
                hashes[i][64] = 0;
                seen |= 1 << i;
            }
    }
    bad |= ferror(f);
    fclose(f);
    return !bad && seen == 7 ? 0 : -1;
}

static const char *kit_missing(const char *dir)
{
    char path[PMAX], hashes[3][65], actual[65];
    unsigned i, j;

    if (kit_manifest(dir, hashes))
        return "SHA256.TXT";
    for (i = 0; i < 3; i++) {
        if (join(path, dir, kit_files[i]) || !exists(path) || image_load(&kit_images[i], path) ||
            !kit_identity(&kit_images[i], i, kit_versions[i], 1) ||
            sha_hex(&kit_images[i], actual) || stricmp(hashes[i], actual)) {
            for (j = 0; j <= i; j++)
                image_free(&kit_images[j]);
            return kit_files[i];
        }
    }
    return NULL;
}

static int normalize_kit(const char *input, char *path)
{
    const char *end;
    size_t n;

    input = skipws(input);
    end = input + strlen(input);
    while (end > input && SP(end[-1]))
        end--;
    if (*input == '"' && end > input + 1 && end[-1] == '"') {
        input++;
        end--;
    }
    while (end > input + 1 && end[-1] == '\\' &&
           !(end == input + 3 && input[1] == ':'))
        end--;
    n = end - input;
    if (!n || n >= PMAX || memchr(input, '"', n))
        return -1;
    memmove(path, input, n);
    path[n] = 0;
    return 0;
}

static int kit_try(const char *input, char *kit)
{
    const char *missing;
    char normalized[PMAX];
    if (normalize_kit(input, normalized) || truename(normalized, kit)) {
        puts("Invalid or overlong winhid folder path.");  /* DRAFT */
        return -1;
    }
    missing = kit_missing(kit);
    if (!missing)
        return 0;
    printf("%s failed winhid kit validation in \"%s\". Supply winhid's win1-3 folder.\n",
           missing, kit);  /* DRAFT */
    return -1;
}

static int pointer_preflight(const char *media, const char *given, int unattended, char *kit)
{
    char path[PMAX], parent[PMAX], input[PMAX + 4];
    int r;
    if (given)
        return kit_try(given, kit);
    dir_of(parent, media);
    if (join(path, parent, "win1-3"))
        puts("The sibling winhid folder path is too long.");  /* DRAFT */
    else if (!kit_try(path, kit))
        return 0;
    if (unattended || !kit_console()) {
        puts("Supply /WINHID:path to select the winhid win1-3 folder.");  /* DRAFT */
        return -1;
    }
    while ((r = kit_prompt(input, sizeof(input))) != 0)
        if (r > 0 && !kit_try(input, kit))
            return 0;
    return -1;
}

static const struct {
    unsigned version;
    const char *name, *description;
    long size;
    unsigned char digest[32];
} no_mouse_modules[] = {
#ifdef POINTER_FIXTURE_STUB_ROWS
    POINTER_FIXTURE_STUB_ROWS
#endif
    /* The available retail 1.04 and 2.03 pairs contain installed mouse drivers. */
    { 0, NULL, NULL, 0, { 0 } }
};

static int no_mouse_module(struct early_pair *pair, unsigned family)
{
    IMAGE *bin = &pair->image[0], *ovl = &pair->image[1];
    long start, end, ovl_start, ovl_end;
    unsigned i;
    unsigned char digest[32];
    S2Sha256 hash;

    for (i = 0; no_mouse_modules[i].version; i++) {
        if ((no_mouse_modules[i].version & 0xff00) != family ||
            strcmp(no_mouse_modules[i].name, "MOUSE") ||
            strcmp(no_mouse_modules[i].description, pair->desc) ||
            !find_module(bin, no_mouse_modules[i].name, &start, &end))
            continue;
        /* The raw BIN extent includes the NE and preloads. The OVL extent
           includes the names, deferred segments and reload copies. */
        if (end - start < 0x40 || bin->size - end < 0x40 ||
            fgetw(bin, end) != 0x454e)
            return 0;
        ovl_start = (long)fgetw(bin, start + 0x2c) << 4;
        ovl_end = (long)fgetw(bin, end + 0x2c) << 4;
        if (bin->error || ovl_end <= ovl_start || ovl_end > ovl->size)
            return 0;
        if (end - start + ovl_end - ovl_start != no_mouse_modules[i].size)
            continue;
        s2_sha256_init(&hash);
        if (pointer_digest_feed(&hash, bin, start, end) ||
            pointer_digest_feed(&hash, ovl, ovl_start, ovl_end))
            return 0;
        s2_sha256_finish(&hash, digest);
        if (!memcmp(digest, no_mouse_modules[i].digest, sizeof(digest)))
            return 1;
    }
    return 0;
}

static int pair_install(struct early_pair *pair, unsigned family, const char *media,
                        const char *stage, int rdc, int *owned)
{
    IMAGE d = {0}, bin = {0}, ovl = {0}, record = {0};
    char path[PMAX], desc[256], text[400];
    unsigned long version[4];
    int plat = !strcmp(pair->desc, plat_description);
    int existing = present(pair->record), error = 1;
    int save_original = !existing && !plat;
    const char *kind = rdc ? "RDC" : "PLAT";
    if (existing || plat) {
        if (linked_pair_saved(pair))
            return -1;
        if (existing) {
            if (record_matches(pair, kind)) {
                *owned = rdc;
                return 0;
            }
            if (!rdc || !plat || !record_matches(pair, "PLAT"))
                return -1;
        } else {
            if (!legacy_pair_matches(pair, stage, media)) {
                legacy_evidence_message();
                return -1;
            }
            if (!rdc)
                return 0;
        }
    } else {
        if (present(pair->wpb) || present(pair->wpo) ||
            !strnicmp(pair->desc, "PLATMOU", 7))
            return -1;
        if (!no_mouse_module(pair, family)) {
            printf("  Mouse: the driver chosen in Setup stays (%s)\n", pair->desc);  /* DRAFT */
            if (rdc)
                retained_pointer(pair->desc);
            return 0;
        }
    }
    if (rdc)
        d = kit_images[1];  /* Borrow the already-staged driver for reading. */
    else {
        pkg_file(path, media, "PLATMO12.DRV");
        if (image_load(&d, path) || !retired_image(&d, "PLATMO12.DRV"))
            goto done;
    }
    if (plan_open(pair->bin, &bin) || plan_open(pair->ovl, &ovl) ||
        !link_module(&d, &pair->image[0], &pair->image[1], &bin, &ovl) ||
        !module_desc(&bin, &ovl, desc, sizeof(desc)) ||
        (rdc ? !description_version(desc, 1, version) : strcmp(desc, plat_description)) ||
        pair_record(pair->image + (save_original ? 0 : 2), &bin, &ovl, kind, desc, text) ||
        plan_open(pair->record, &record) ||
        image_write(text, strlen(text), &record) != strlen(text))
        goto done;
    if (save_original &&
        (plan_copy(pair->bin, pair->wpb) || plan_copy(pair->ovl, pair->wpo)))
        goto done;
    error = 0;
done:
    if (!rdc)
        image_free(&d);
    error |= image_free(&bin);
    error |= image_free(&ovl);
    error |= image_free(&record);
    *owned = !error && rdc;
    return error ? -1 : 0;
}

static int compare_kit_version(IMAGE *live, unsigned index)
{
    unsigned long version[4];
    unsigned i;
    if (!kit_identity(live, index, version, 0)) {
        live->error = 0;   /* A foreign image can fail the bounded header probe. */
        return -1;
    }
    for (i = 0; i < 4; i++)
        if (version[i] != kit_versions[index][i])
            return version[i] < kit_versions[index][i];
    return 0;
}

static int install_rdc_file(TEXT *sys, const struct winst *w, const char *kit, const char *key,
                            const char *backup, unsigned index, int repeat)
{
    IMAGE live = {0};
    char src[PMAX], dst[PMAX], from[PMAX], to[PMAX], saved[PMAX], owner[VMAX], hash[80];
    int error = -1, have, readable, order;

    if (join(src, kit, kit_files[index]) || sys_path(dst, w->dir, kit_files[index]) ||
        sys_path(saved, w->dir, backup) || truename(src, from) || truename(dst, to))
        return -1;
    have = present(dst);
    if (marker_claim(dst)) {
        warn("winhid ownership marker protects %s", dst);  /* DRAFT */
        return repeat ? 0 : ini_set(sys, SAVESEC, key, "keep");
    }
    readable = have && !image_load(&live, dst);
    order = readable ? compare_kit_version(&live, index) : 0;
    if (repeat) {
        int r = read_value(sys, SAVESEC, key, owner);
        if (r == -1 && read_value(sys, SAVESEC, "PointerFiles", NULL) == -1) {
            warn("live file ownership cannot be verified; keeping %s and any backup", dst);  /* DRAFT */
            error = 0;
            goto done;
        }
        if (r < 0 ||
            (strcmp(owner, "saved") && strcmp(owner, "new") && strcmp(owner, "keep")))
            goto done;
        if (!strcmp(owner, "keep")) {
            error = readable ? 0 : -1;
            goto done;
        }
        if (!readable || !published_file(sys, key, &live) || order < 0) {
            warn("live file changed or cannot be verified; keeping %s and any backup", dst);  /* DRAFT */
            error = 0;
            goto done;
        }
        if (!strcmp(owner, "saved") != exists(saved))
            goto done;
        if (!order) {
            error = 0;
            goto done;
        }
    } else {
        if (present(saved) || (have && !readable))
            goto done;
        if (order < 0) {
            warn("foreign mouse or wheel file kept: %s", dst);  /* DRAFT */
            goto done;
        }
        if (have && !order && stricmp(from, to))
            warn("existing mouse or wheel file kept: %s", dst);  /* DRAFT */
        if ((have && !order) || !stricmp(from, to)) {
            error = ini_set(sys, SAVESEC, key, "keep");
            goto done;
        }
        if (ini_set(sys, SAVESEC, key, have ? "saved" : "new") ||
            (have && plan_copy(dst, saved)))
            goto done;
    }
    if (!pointer_hash(&kit_images[index], hash) && !ini_set(sys, SAVESEC, file_hash_key(key), hash) &&
        (!stricmp(from, to) || !plan_copy_image(&kit_images[index], to)))
        error = 0;
done:
    image_free(&live);
    return error;
}

/* 0 keeps the chosen driver, 1 permits the handoff, 2 is owned by winhid, 3 is foreign. */
static int pointer_route(const struct winst *w, TEXT *sys, char *current, int *repeat, int *old_plat)
{
    char value[VMAX], path[PMAX];
    int marker, winhid;
    int coarse = winhid_coarse(sys);

    marker = read_value(sys, SAVESEC, "Pointer", value);
    if (marker == -2 || (marker >= 0 && stricmp(value, RDC_MOUSE)))
        return -1;
    *repeat = marker >= 0;
    read_value(sys, "boot", "mouse.drv", current);
    if (sys->error)
        return -1;
    if (join(path, w->dir, "SYSTEM.INI") || marker_claim(path))
        return 2;
    winhid = marker_pointer(sys, w->dir);
    if (winhid)
        return winhid > 0 ? 2 : 3;
    if (sys_path(path, w->dir, RDC_MOUSE))
        return -1;
    winhid = marker_claim(path);
    if (winhid < 0 || (coarse && winhid && !*current))
        return winhid < 0 ? 3 : 2;
    *old_plat = old_mouse_value(current) &&
                !sys_path(path, w->dir, PLAT_MOUSE) &&
                mouse_is(w->dir, current, PLAT_MOUSE) == 1 &&
                retired_path(path, PLAT_MOUSE);
    return *old_plat || !*current || !stricmp(current, "none") ||
           !stricmp(current, "nomouse.drv") ||
           (*repeat && mouse_is(w->dir, current, RDC_MOUSE) == 1);
}

static int probe_pointer_route(const struct winst *w)
{
    TEXT *sys = t_new();
    char path[PMAX], current[VMAX];
    int repeat, old_plat, route = -1;

    if (!join(path, w->dir, "SYSTEM.INI") && !t_load(sys, path))
        route = pointer_route(w, sys, current, &repeat, &old_plat);
    t_free(sys);
    if (route < 0)
        printf("  Cannot prepare Windows pointer changes for %s. Check its files and restore data.\n",
               w->dir);  /* DRAFT */
    return route;
}

static int plan_early_install(const struct winst *w, const char *dir,
                              const char *kit, TEXT *sys, TEXT *win, int *owned, int rdc)
{
    char current[VMAX], val[VMAX], probe[VMAX], wheel[PMAX], path[PMAX];
    int found, present_load, repeat, old_plat;
    int route = pointer_route(w, sys, current, &repeat, &old_plat);

    if (route < 0)
        return -1;
    if (route >= 2) {
        warn(route == 2 ? "winhid owns the pointer binding in %s" :
             "winhid ownership marker protects %s", w->dir);  /* DRAFT */
        return 0;
    }
    if (!route) {
        printf("  Mouse: the driver chosen in Setup stays (%s)\n", current);  /* DRAFT */
        if (rdc)
            retained_pointer(current);
        return 0;
    }
    if (!*kit) {
        if (repeat) {
            puts("Remove the existing Windows pointer installation before changing DOS pairs.");  /* DRAFT */
            return -1;
        }
        if (old_plat)
            warn("the old PLAT mouse driver stays installed in %s", w->dir);  /* DRAFT */
        return 0;
    }
    if (repeat || (old_plat && ini_sec(sys, SAVESEC) >= 0)) {
        if (read_value(sys, SAVESEC, "OldMouse", val) < 0 ||
            read_value(sys, SAVESEC, "OldMouseDesc", val) < 0)
            return -1;
    } else if (old_plat) {
        ini_set(sys, SAVESEC, "OldMouse", "");
        ini_set(sys, SAVESEC, "OldMouseDesc", "");
    } else {
        ini_set(sys, SAVESEC, "OldMouse", current);
        read_value(sys, "boot.description", "mouse.drv", val);
        ini_set(sys, SAVESEC, "OldMouseDesc", val);
    }
    if (!repeat || mouse_is(w->dir, current, RDC_MOUSE) != 1)
        ini_set(sys, "boot", "mouse.drv", "rdcmou.drv");
    ini_set(sys, "boot.description", "mouse.drv",
            "RDCMOU PS/2 mouse driver with wheel for Windows 3.x");
    present_load = read_value(win, "windows", "load", val);
    if (sys_path(wheel, w->dir, RDC_WHEEL))
        return -1;
    if (strpbrk(wheel, " \t,\r\n\"")) {
        puts("The Windows wheel helper needs a path without spaces or commas.");  /* DRAFT */
        return -1;
    }
    if (sys->error || win->error)
        return -1;
    if (old_plat) {
        /* Remove only the retired wheel from the prior platform staging path. */
        if (*dir && !join(path, dir, PLAT_WHEEL) && retired_path(path, PLAT_WHEEL)) {
            if (remove_wheel_token(val, path, w->dir, &found) ||
                (found && ini_set(win, "windows", "load", val)) ||
                queue_wheel(path, NULL, found))
                return -1;
        }
        if (sys_path(path, w->dir, PLAT_MOUSE) || (retired_path(path, PLAT_MOUSE) && plan_delete(path)))
            return -1;
    }
    if (!marker_claim(wheel)) {
        strcpy(probe, val);
        if (load_edit(probe, wheel, 2, w->dir, NULL, &found))
            return -1;
        if (!found) {
            if (load_edit(val, wheel, 0, NULL, wheel, &found))
                return -1;
            ini_set(sys, SAVESEC, "WheelLoad", wheel);
            if (present_load == -1)
                ini_set(sys, SAVESEC, "LoadWasMissing", "1");
        }
        if (present_load >= 0 || val[0])
            ini_set(win, "windows", "load", val);
        if (read_value(win, "WinWheel", "Lines", NULL) == -1) {
            ini_set(win, "WinWheel", "Lines", "3");
            ini_set(sys, SAVESEC, "WheelLines", "1");
        }
        if (read_value(win, "WinWheel", "Invert", NULL) == -1) {
            ini_set(win, "WinWheel", "Invert", "0");
            ini_set(sys, SAVESEC, "WheelInvert", "1");
        }
    }
    ini_set(sys, SAVESEC, "Pointer", RDC_MOUSE);
    if (sys->error || win->error ||
        install_rdc_file(sys, w, kit, "MouseFile", "RDCMOU.WPB", 0, repeat) ||
        install_rdc_file(sys, w, kit, "WheelFile", "RDCWHL.WPB", 2, repeat) ||
        ini_set(sys, SAVESEC, "PointerFiles", "1"))
        return -1;
    *owned = 1;
    return 0;
}

#else
static int pair_remove(struct early_pair *pair, const char *stage, const char *media)
{
    int recorded = present(pair->record);
    if (!recorded && strcmp(pair->desc, plat_description)) {
        if (present(pair->wpb) || present(pair->wpo))
            return -1;
        return 0;
    }
    if (linked_pair_saved(pair) ||
        (recorded ? (!record_matches(pair, "RDC") && !record_matches(pair, "PLAT")) :
                     !legacy_pair_matches(pair, stage, media))) {
        if (!recorded)
            legacy_evidence_message();
        return -1;
    }
    return plan_copy(pair->wpb, pair->bin) || plan_copy(pair->wpo, pair->ovl) ||
           plan_delete(pair->wpb) || plan_delete(pair->wpo) || plan_delete(pair->record) ? -1 : 0;
}

static int mouse_restored;

static void sys_remove(TEXT *t, const char *win, const char *mouse)
{
    char cur[VMAX], old[VMAX], path[PMAX];
    int saved;
    mouse_restored = 0;
    if (read_value(t, "boot", "mouse.drv", cur) == -2)
        return;
    if (mouse_is(win, cur, mouse) != 1) {
        mouse_restored = mouse_is(win, cur, mouse) == 0;
        return;
    }
    saved = read_value(t, SAVESEC, "OldMouse", old);
    if (saved == -2)
        return;
    if (saved == -1)
        strcpy(old, "mouse.drv");
    if (old[0]) {
        ini_set(t, "boot", "mouse.drv", old);
        if (!sys_path(path, win, old) && !exists(path))
            warn("%s is missing; choose a mouse in Windows Setup", path);
    } else
        ini_del(t, "boot", "mouse.drv");
    mouse_restored = mouse_is(win, old, mouse) == 0;
    saved = read_value(t, SAVESEC, "OldMouseDesc", old);
    if (saved == -1)
        strcpy(old, "Microsoft, or IBM PS/2");
    if (saved != -2) {
        if (old[0])
            ini_set(t, "boot.description", "mouse.drv", old);
        else
            ini_del(t, "boot.description", "mouse.drv");
    }
}

static int restore_rdc_file(TEXT *sys, const struct winst *w, const char *key,
                            const char *file, const char *backup, int active, int verified)
{
    char dst[PMAX], saved[PMAX], owner[VMAX];
    int r = read_value(sys, SAVESEC, key, owner);

    if (sys_path(dst, w->dir, file) || sys_path(saved, w->dir, backup))
        return -1;
    if (!verified)
        return 0;
    if (r < 0)
        return -1;
    if (!strcmp(owner, "saved")) {
        if (!exists(saved))
            return -1;
        if (!strcmp(file, RDC_WHEEL))
            return queue_wheel(dst, saved, 1);
        return plan_copy(saved, dst) || plan_delete(saved) ? -1 : 0;
    }
    if (present(saved) || strcmp(owner, "new"))
        return -1;
    return active ? 0 : (!strcmp(file, RDC_WHEEL) ? queue_wheel(dst, NULL, 1) : plan_delete(dst));
}

/* A kept or unverified live file also keeps its active binding. */
static int can_restore_file(TEXT *sys, const struct winst *w, const char *key, const char *file)
{
    char dst[PMAX], owner[VMAX];
    IMAGE live = {0};
    int verified;

    if (read_value(sys, SAVESEC, key, owner) >= 0 && !strcmp(owner, "keep"))
        return 0;
    if (sys_path(dst, w->dir, file))
        return 0;
    verified = !marker_claim(dst) && !image_load(&live, dst) && published_file(sys, key, &live);
    image_free(&live);
    if (!verified)
        warn("live file changed or cannot be verified; keeping %s and any backup", dst);  /* DRAFT */
    return verified;
}

static int plan_early_remove(const struct winst *w, const char *stage, TEXT *sys, TEXT *win)
{
    char value[VMAX], path[PMAX], wheel[VMAX];
    int rdc, found = 0, remove_plat, recorded_load, claim, mouse = 0, helper = 0;

    rdc = read_value(sys, SAVESEC, "Pointer", value);
    if (rdc == -2 || (rdc >= 0 && stricmp(value, RDC_MOUSE)))
        return -1;
    rdc = rdc >= 0;
    if (join(path, w->dir, "SYSTEM.INI") || marker_claim(path))
        return 0;
    claim = marker_pointer(sys, w->dir);
    if (rdc && !claim && winhid_coarse(sys))
        printf("  winhid startup detected in %s. Checking the pointer restore record.\n",
               w->dir);  /* DRAFT */
    if (claim) {
        warn(claim > 0 ? "winhid owns the pointer binding in %s" :
             "winhid ownership marker protects %s", w->dir);  /* DRAFT */
        return 0;
    }
    if (rdc && !sys_path(path, w->dir, RDC_MOUSE) && marker_claim(path)) {
        warn("winhid ownership marker protects %s", path);  /* DRAFT */
        return 0;
    }
    if (rdc && (read_value(sys, SAVESEC, "OldMouse", value) < 0 ||
                read_value(sys, SAVESEC, "OldMouseDesc", value) < 0))
        return -1;
    if (!rdc && ini_sec(sys, SAVESEC) < 0 &&
        read_value(sys, "boot", "mouse.drv", value) != -2 && stricmp(base(value), PLAT_MOUSE))
        return 0;
    if (rdc) {
        mouse = can_restore_file(sys, w, "MouseFile", RDC_MOUSE);
        helper = can_restore_file(sys, w, "WheelFile", RDC_WHEEL);
    }
    mouse_restored = 0;
    if (!rdc || mouse)
        sys_remove(sys, w->dir, rdc ? RDC_MOUSE : PLAT_MOUSE);
    /* Re-evaluate the effective setting after restoring its saved value. */
    read_value(sys, "boot", "mouse.drv", value);
    if (rdc)
        mouse_restored = mouse_is(w->dir, value, RDC_MOUSE) == 0;
    remove_plat = rdc ? read_value(sys, SAVESEC, "RetirePlatMouse", value) >= 0 : mouse_restored;
    recorded_load = read_value(sys, SAVESEC, "WheelLoad", wheel);
    if (!rdc) {
        recorded_load = -1;
        if (*stage && !join(wheel, stage, PLAT_WHEEL) && retired_path(wheel, PLAT_WHEEL))
            recorded_load = 0;
    }
    if (read_value(win, "windows", "load", value) >= 0 && recorded_load >= 0 && (helper || !rdc)) {
        if (remove_wheel_token(value, wheel, w->dir, &found))
            return -1;
        if (found) {
            if (!*skipws(value) && read_value(sys, SAVESEC, "LoadWasMissing", NULL) >= 0)
                ini_del(win, "windows", "load");
            else
                ini_set(win, "windows", "load", value);
        }
    }
    if (!rdc && recorded_load >= 0 && queue_wheel(wheel, NULL, found))
        return -1;
    if ((!rdc || (helper && read_value(sys, SAVESEC, "WheelLines", NULL) >= 0)) &&
        read_value(win, "WinWheel", "Lines", value) >= 0 && !strcmp(value, "3"))
        ini_del(win, "WinWheel", "Lines");
    if ((!rdc || (helper && read_value(sys, SAVESEC, "WheelInvert", NULL) >= 0)) &&
        read_value(win, "WinWheel", "Invert", value) >= 0 && !strcmp(value, "0"))
        ini_del(win, "WinWheel", "Invert");
    if (sys->error || win->error)
        return -1;
    read_value(sys, "boot", "mouse.drv", value);
    if (rdc &&
        (restore_rdc_file(sys, w, "MouseFile", RDC_MOUSE, "RDCMOU.WPB", !mouse_restored, mouse) ||
         restore_rdc_file(sys, w, "WheelFile", RDC_WHEEL, "RDCWHL.WPB",
                          mouse_is(w->dir, value, RDC_WHEEL) != 0, helper)))
        return -1;
    if (remove_plat && mouse_is(w->dir, value, PLAT_MOUSE) == 0 &&
        (sys_path(path, w->dir, PLAT_MOUSE) || (retired_path(path, PLAT_MOUSE) && plan_delete(path))))
        return -1;
    ini_del_sec(sys, SAVESEC);
    return sys->error || win->error ? -1 : 0;
}
#endif

static int early_windows_plan(const struct winst *w, const char *media, const char *dir,
                              const char *kit, struct pointer_stage *destination, int rdchid, int rdc)
{
    int error = 1;
    char ini[PMAX];
#ifndef UNINST
    int owned = 0;
#endif
    if (join(ini, w->dir, "WIN.INI") || marker_claim(ini))
        return 0;
    if (w->ver >= WV_30 && (join(ini, w->dir, "SYSTEM.INI") || marker_claim(ini)))
        return 0;
#ifdef UNINST
    (void)destination;
    (void)rdchid;
    (void)rdc;
    if (check_owner_restore(w))
        return -1;
#endif
#ifndef UNINST
    if (w->ver < WV_30 && !*kit) {
        char driver[PMAX];
        pkg_file(driver, media, "PLATMO12.DRV");
        if (!present(driver)) {
            if (old_wpb_present(w->dir, w->ver, in_dir)) {
                struct early_pair linked = {0};
                if (!linked_pair_open(w, &linked))
                    retained_pointer(linked.desc);
                pair_free(&linked);
            }
            if (early_handoff_owner(w)) {
                puts("Remove the existing Windows pointer installation before changing DOS pairs.");  /* DRAFT */
                return -1;
            }
            return 0;
        }
    }
#else
    (void)kit;
#endif

    if (w->ver < WV_30) {
        struct early_pair pair = {0};
        char path[PMAX];
        if (join(path, w->dir, w->ver == WV_1X ? "WIN100.BIN" : "WIN200.BIN") ||
            marker_claim(path) || with_ext(ini, path, "OVL") || marker_claim(ini))
            return 0;
        if (!linked_pair_open(w, &pair)) {
#ifndef UNINST
            error = pair_install(&pair, w->ver, media, dir, *kit != 0, &owned);
#else
            error = pair_remove(&pair, dir, media);
#endif
        }
        pair_free(&pair);
    } else {
        TEXT *sys = t_new(), *win = t_new();
        char sp[PMAX], wp[PMAX], system[PMAX];
        if (!join(system, w->dir, "SYSTEM") && isdir(system) && !join(sp, w->dir, "SYSTEM.INI") && !join(wp, w->dir, "WIN.INI") &&
            !t_load(sys, sp) && !t_load(win, wp)) {
#ifndef UNINST
            error = plan_early_install(w, dir, kit, sys, win, &owned, rdc);
#else
            error = plan_early_remove(w, dir, sys, win);
#endif
            if (!error)
                error = (sys->changed && plan_text(sys, sp)) ||
                        (win->changed && plan_text(win, wp));
        }
        t_free(sys);
        t_free(win);
    }
#ifndef UNINST
    if (!error && owned)
        error = add_owner(destination, w->dir, owner_kind(w), rdchid);
#else
    if (!error)
        remove_owner(w->dir);
#endif
    if (error)
        printf("  Cannot prepare Windows pointer changes for %s. Check its files and restore data.\n",
               w->dir);  /* DRAFT */
    return error ? -1 : 0;
}
