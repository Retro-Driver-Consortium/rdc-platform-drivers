/*
 * winsetup.c - installer and uninstaller for the PLAT host (DOS)
 *
 * One source, two programs: PLATINST.EXE and PLATUNIN.EXE (the uninstaller
 * is built with -DUNINST).
 *
 * The installer copies the package to a directory (default: the Windows directory),
 * adds DEVICE=...\PLATDRV.SYS to CONFIG.SYS after the memory managers (/DOS on
 * Windows 95/98, never on ME). On Windows 95/98/ME it also stages the
 * platform drivers in SYSTEM and INF. The Windows 1.x-3.x pointer driver
 * comes from winhid.
 * Every edited file is saved first as *.WNP. The uninstaller also handles
 * pointer drivers from earlier installations. Both programs refuse to run
 * inside Windows.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <dos.h>
#include <direct.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <process.h>
#include <conio.h>
#include "platid.h"
#include "winfix.h"
#ifndef UNINST
#include "oldptr.h"
#endif
#include "sha256.h"

static int exists(const char *path);
#include "setupini.h"

#define PKG      "PLAT"
#define SYSFILE  "PLATDRV.SYS"
#define BAKEXT   "WNP"
#define INSTEXE  "PLATINST.EXE"
#define UNINEXE  "PLATUNIN.EXE"
#define SAVESEC  "PLATDRV"      /* SYSTEM.INI section that keeps the old mouse.drv value */

#define PMAX  128           /* path buffer */

/* the files of the package; 'need' marks the ones the installer cannot do without */
static const struct { const char *name; int need; } pkgfiles[] = {
    { "PLATDRV.SYS", 1 }, { "PLATCORE.BIN", 1 }, { "PLAT.386", 1 },
#ifdef UNINST
    { "PLATMOU.DRV", 1 }, { "PLATMO12.DRV", 0 }, { "PLATWHL.EXE", 1 },
#endif
    { "PLAT.VXD", 0 }, { "PLATDEV.INF", 0 },
#ifdef UNINST
    { "PLATMOU.INF", 0 },
#endif
    { "WIN4G.VXD", 0 },
#ifdef UNINST
    { "OEMSETUP.INF", 0 },
#endif
    { "PLATINST.EXE", 0 }, { "PLATUNIN.EXE", 1 },
    { NULL, 0 }
};

static char bootdrv = 'C';
static int warnings;

/* ---------------------------------------------------------------- strings */

static void strip_slash(char *p)
{
    int n = strlen(p);
    if (n > 3 && p[n - 1] == '\\')
        p[n - 1] = 0;
}

/* A bare drive is relative to that drive's current directory. */
static int join(char *out, const char *dir, const char *name)
{
    size_t n = strlen(dir), m = strlen(name);
    int sep = n && dir[n - 1] != '\\' && !(n == 2 && dir[1] == ':');

    if (n + m + sep >= PMAX) {
        out[0] = 0;
        return -1;
    }
    memmove(out, dir, n);
    if (sep)
        out[n++] = '\\';
    memmove(out + n, name, m + 1);
    return 0;
}

static void dir_of(char *out, const char *path)
{
    size_t n = base(path) - path;
    memmove(out, path, n);
    out[n] = 0;
    if (n > 3 && out[n - 1] == '\\')
        out[n - 1] = 0;
}

static void warn(const char *msg, const char *arg)
{
    printf("  WARNING: ");
    printf(msg, arg);
    printf("\n");
    warnings++;
}

/* ---------------------------------------------------------------- DOS */

static int exists(const char *path)
{
    unsigned a;
    return _dos_getfileattr(path, &a) == 0 && !(a & _A_SUBDIR);
}

static int isdir(const char *path)
{
    unsigned a;
    if (strlen(path) == 2 && path[1] == ':')
        return 1;
    if (strlen(path) == 3 && path[2] == '\\')
        return 1;
    return _dos_getfileattr(path, &a) == 0 && (a & _A_SUBDIR);
}

#ifndef UNINST
/* a file of the package: in the installer's directory, else in the directories of the other
   systems next to it (the package's bin\DOS, bin\WIN3X and bin\WIN9X) */
static void pkg_file(char *out, const char *src, const char *name)
{
    static const char *const sib[] = { "DOS", "WIN3X", "WIN9X" };
    char up[PMAX], d[PMAX];
    int i;
    if (!join(out, src, name) && (exists(out) || isdir(out)))
        return;
    dir_of(up, src);
    if (!stricmp(up, src))
        return;
    for (i = 0; i < 3; i++) {
        if (!join(d, up, sib[i]) && !join(out, d, name) &&
            (exists(out) || isdir(out)))
            return;
    }
    join(out, src, name);
}
#endif

/* canonical upper-case full path (INT 21h AH=60h); the path need not exist */
static int truename(const char *in, char *out)
{
    union REGS r;
    struct SREGS s;
    char buf[PMAX];
    if (!*in || strlen(in) >= PMAX)
        return -1;
    segread(&s);
    r.h.ah = 0x60;
    s.ds = FP_SEG((void __far *)in);
    r.x.si = FP_OFF((void __far *)in);
    s.es = FP_SEG((void __far *)buf);
    r.x.di = FP_OFF((void __far *)buf);
    intdosx(&r, &r, &s);
    if (r.x.cflag)
        return -1;
    strcpy(out, buf);
    strip_slash(out);
    return 0;
}

/* writes the dirty DOS buffers and the SMARTDRV cache, so that the changes survive a
   reset or power-off right after setup */
static void flush_disks(void)
{
    union REGS r;
    r.x.ax = 0x4A10;
    r.x.bx = 0x0001;
    int86(0x2F, &r, &r);
    r.h.ah = 0x0D;
    int86(0x21, &r, &r);
}

static char boot_drive(void)
{
    union REGS r;
    r.x.ax = 0x3305;
    intdos(&r, &r);
    if (r.h.al == 0xFF || r.h.dl < 1 || r.h.dl > 26)
        return 'C';
    return (char)('A' + r.h.dl - 1);
}

/* Windows (enhanced, standard or real mode) or a task switcher is running */
static int win9x_box;           /* running in a DOS box of Windows 95/98/ME */
#ifndef UNINST
static int dosdrv;              /* /DOS: the DOS driver in CONFIG.SYS of MS-DOS 7 too */
#endif

/* critical errors (sharing violation on a driver file Windows has open) fail the call
   instead of asking Abort, Retry, Fail */
static int __far critical_error(unsigned deverr, unsigned errcode, unsigned __far *devhdr)
{
    (void)deverr; (void)errcode; (void)devhdr;
    _hardresume(_HARDERR_FAIL);
    return _HARDERR_FAIL;
}

static int windows_running(void)
{
    union REGS r;
    r.x.ax = 0x1600;
    int86(0x2F, &r, &r);
    if (r.h.al != 0x00 && r.h.al != 0x80) {
        /* Windows 95/98/ME: the files only get copied, the drivers are installed from Device
           Manager; a DOS box is good enough (Windows ME has nothing else) */
        if (r.h.al >= 4 && r.h.al < 0x80) {
            win9x_box = 1;
            return 0;
        }
        return 1;
    }
    r.x.ax = 0x4680;
    int86(0x2F, &r, &r);
    return r.x.ax == 0;
}

#if !defined(UNINST)
/* MS-DOS 7.x: the DOS of Windows 95/98 (Windows ME has no CONFIG.SYS at all) */
static int dos7(void)
{
    union REGS r;
    r.h.ah = 0x30;
    r.h.al = 0;
    int86(0x21, &r, &r);
    return r.h.al >= 7;
}

/* Windows 95/98/ME installed: MS-DOS 7 / 8 whose MSDOS.SYS names a Windows directory with
   SYSTEM\VMM32.VXD in it. Plain MS-DOS 7.x / 8.0 (with or without Windows 3.x) and FreeDOS:
   the DOS drivers go to CONFIG.SYS like on MS-DOS 6. */
static int win9x_installed(void)
{
    static int known = -1;
    union REGS r;
    char f[16], line[160], vmm[200];
    FILE *fp;
    if (known >= 0) return known;
    known = 0;
    if (win9x_box) return known = 1;
    if (!dos7()) return 0;
    r.x.ax = 0x3000;
    int86(0x21, &r, &r);
    if (r.h.bh == 0xFD) return 0;                   /* FreeDOS */
    r.x.ax = 0x3305;
    int86(0x21, &r, &r);
    sprintf(f, "%c:\\MSDOS.SYS", 'A' + r.h.dl - 1);
    fp = fopen(f, "r");
    if (!fp) return 0;
    while (fgets(line, sizeof(line), fp)) {
        char *p = line, *e;
        while (*p == ' ' || *p == '\t') p++;
        if (strnicmp(p, "WinDir", 6)) continue;
        p += 6;
        while (*p == ' ' || *p == '\t') p++;
        if (*p++ != '=') continue;
        while (*p == ' ' || *p == '\t') p++;
        for (e = p; *e && *e != '\r' && *e != '\n' && *e != ' '; e++) ;
        *e = 0;
        if (!*p || strlen(p) > 150) continue;
        sprintf(vmm, "%s%sSYSTEM\\VMM32.VXD", p, p[strlen(p) - 1] == '\\' ? "" : "\\");
        if (exists(vmm)) known = 1;
        break;
    }
    fclose(fp);
    return known;
}
#endif

#if !defined(UNINST)
/* Remember the first new component so a failed publication can also undo
   the directory creation. */
static int make_dir(const char *d, int *created)
{
    char tmp[PMAX];
    char *p;
    strcpy(tmp, d);
    *created = 0;
    if (isdir(tmp))
        return 0;
    for (p = tmp + 3; ; p++) {
        if (*p == '\\' || !*p) {
            char separator = *p;
            *p = 0;
            if (!isdir(tmp)) {
                if (mkdir(tmp))
                    return -1;
                if (!*created)
                    *created = p - tmp;
            }
            if (!separator)
                return 0;
            *p = separator;
        }
    }
}

static void undo_dirs(const char *d, int created)
{
    char tmp[PMAX], *p;
    if (!created)
        return;
    strcpy(tmp, d);
    do {
        rmdir(tmp);
        p = strrchr(tmp, '\\');
        if (!p || p - tmp < created)
            break;
        *p = 0;
    } while (1);
}

#endif
static int copy_file(const char *src, const char *dst)
{
    static char buf[8192];
    FILE *i, *o;
    size_t n;
    unsigned d, t;
    int bad = 0;

    char from[PMAX], to[PMAX];

    if (truename(src, from) || truename(dst, to))
        return -1;
    if (!stricmp(from, to))
        return 0;
    i = fopen(src, "rb");
    if (!i)
        return -1;
    _dos_setfileattr(dst, _A_NORMAL);
    o = fopen(dst, "wb");
    if (!o) {
        fclose(i);
        return -1;
    }
    while ((n = fread(buf, 1, sizeof(buf), i)) > 0)
        if (fwrite(buf, 1, n, o) != n) {
            bad = 1;
            break;
        }
    if (ferror(i))
        bad = 1;
    if (fflush(o))
        bad = 1;
    if (!_dos_getftime(fileno(i), &d, &t))
        _dos_setftime(fileno(o), d, t);
    fclose(i);
    if (fclose(o))
        bad = 1;
    if (bad)
        remove(dst);
    return bad ? -1 : 0;
}

static int del_file(const char *path)
{
    if (!exists(path))
        return 1;
    _dos_setfileattr(path, _A_NORMAL);
    return remove(path) ? -1 : 0;
}

/* ---------------------------------------------------------------- text files */

static int with_ext(char *out, const char *path, const char *ext)
{
    const char *dot = strrchr(base(path), '.');
    size_t n = dot ? (size_t)(dot - path) : strlen(path);
    if (n + strlen(ext) + 1 >= PMAX)
        return -1;
    memcpy(out, path, n);
    out[n] = '.';
    strcpy(out + n + 1, ext);
    return 0;
}

#include "setupstage.h"

/* writes path via a temporary file; the original is kept once as .WNP */
static int t_save_text(TEXT *t, const char *path, int quiet)
{
    char tmp[PMAX], bak[PMAX], prev[PMAX];
    unsigned attr = _A_NORMAL, prev_attr;
    FILE *f;
    int had, result;

    if (with_ext(tmp, path, "$$$") || with_ext(bak, path, BAKEXT) ||
        with_ext(prev, path, "~IN"))
        return -1;
    /* Keep any original left here by an earlier failed rollback. */
    if (!_dos_getfileattr(prev, &prev_attr)) {
        if (!quiet) printf("  Cannot replace %s while %s exists\n", path, prev);
        return -1;
    }
    had = exists(path);
    if (had) {
        _dos_getfileattr(path, &attr);
        /* the first backup is the original file; later runs keep it */
        if (!exists(bak) && copy_file(path, bak)) {
            if (!quiet) printf("  Cannot write backup %s\n", bak);
            return -1;
        }
    }
    f = fopen(tmp, "wb");
    if (!f) {
        if (!quiet) printf("  Cannot create %s\n", tmp);
        return -1;
    }
    if (t_write(t, f)) {
        remove(tmp);
        if (!quiet) printf("  Cannot write %s (disk full?)\n", tmp);
        return -1;
    }
    if (had)
        _dos_setfileattr(path, _A_NORMAL);
    result = t_replace(path, tmp, prev, had);
    if (had || !result)
        _dos_setfileattr(result == -2 ? prev : path,
                         attr & (_A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH));
    if (result) {
        if (!quiet) {
            if (result == -2)
                printf("  Cannot replace %s. The original was kept in %s.\n", path, prev);
            else
                printf("  Cannot replace %s\n", path);
        }
        return result;
    }
    if (!quiet) {
        if (had)
            printf("  %s updated (original: %s)\n", path, bak);
        else
            printf("  %s created\n", path);
    }
    return 0;
}

#ifdef UNINST
static int t_save(TEXT *t, const char *path)
{
    return t_save_text(t, path, 0);
}
#endif

/* ---------------------------------------------------------------- CONFIG.SYS */

/*
 * 1 if the line loads driver 'name' with DEVICE= or DEVICEHIGH=. The path of
 * the driver and the options after it are returned when the buffers are given.
 */
static int dev_line(const char *ln, const char *name, char *path, char *opts)
{
    char key[16];
    char tok[PMAX];
    const char *p = skipws(ln);
    const char *s;
    int k = 0, n;

    while (*p && *p != '=' && !SP(*p) && k < 15)
        key[k++] = (char)toupper((unsigned char)*p++);
    key[k] = 0;
    if (k && key[k - 1] == '?')
        key[--k] = 0;
    if (strcmp(key, "DEVICE") && strcmp(key, "DEVICEHIGH"))
        return 0;
    p = skipws(p);
    if (*p != '=')
        return 0;
    p++;
    for (;;) {
        p = skipws(p);
        if (!*p)
            return 0;
        s = p;
        while (*p && !SP(*p))
            p++;
        n = p - s;
        if (*s == '/' || memchr(s, '=', n))
            continue;       /* DEVICEHIGH /L:... or SIZE=... */
        if (n >= PMAX) {
            const char *file = p;
            while (file > s && file[-1] != '\\' && file[-1] != '/' && file[-1] != ':')
                file--;
            if (name && (strlen(name) != (size_t)(p - file) ||
                         strnicmp(file, name, p - file)))
                return 0;
            if (path)
                path[0] = 0;
            return 1;
        }
        memcpy(tok, s, n);
        tok[n] = 0;
        if (name && stricmp(base(tok), name))
            return 0;
        if (path)
            strcpy(path, tok);
        if (opts) {
            strncpy(opts, skipws(p), 255);
            opts[255] = 0;
            rtrim(opts);
        }
        return 1;
    }
}

/* DEVICE paths are interpreted before DOS changes its current directory. */
static int config_device_path(const char *path, char *full)
{
    char rooted[PMAX];
    const char *tail = path;
    char drive = bootdrv;

    if (!*tail || strpbrk(tail, "\"*?"))
        return -1;
    if (tail[1] == ':') {
        if (!isalpha((unsigned char)tail[0]))
            return -1;
        drive = tail[0];
        tail += 2;
    }
    if (*tail == '\\' || *tail == '/')
        tail++;
    if (!*tail || *tail == '\\' || *tail == '/' || strchr(tail, ':') ||
        strlen(tail) + 3 >= PMAX)
        return -1;
    sprintf(rooted, "%c:\\%s", drive, tail);
    return truename(rooted, full);
}

#ifndef UNINST
/* drivers that PLATDRV.SYS must follow: XMS and memory managers */
static int is_anchor(const char *ln)
{
    static const char *const after[] = {
        "HIMEM.SYS", "HIMEMX.EXE", "HIMEMX.SYS", "EMM386.EXE", "JEMM386.EXE",
        "JEMMEX.EXE", "QEMM386.SYS", "386MAX.SYS",
        NULL
    };
    int i;
    for (i = 0; after[i]; i++)
        if (dev_line(ln, after[i], NULL, NULL))
            return 1;
    return 0;
}

static int cfg_install(const char *cfg, const char *dir, const char *uopts)
{
    TEXT *t = t_new();
    char opts[256] = "", driver[PMAX];
    char o[256];
    char line[PMAX + 300];
    int i, j, e, a, ins, old = 0, added = 0, r;

    printf("Updating %s\n", cfg);
    r = t_load(t, cfg);
    if (r < 0) {
        printf("  Cannot read %s\n", cfg);
        t_free(t);
        return -1;
    }
    for (i = 0; i < t->n;) {
        char token[PMAX], full[PMAX];
        if (dev_line(t->l[i], SYSFILE, token, o)) {
            if (config_device_path(token, full) || marker_claim(full)) {
                t_free(t);
                return -1;
            }
            if (!old)
                strcpy(opts, o);
            old++;
            t_del(t, i);
        } else
            i++;
    }
    if (uopts)
        strcpy(opts, uopts);
    if (join(driver, dir, SYSFILE) || strpbrk(driver, " \t")) {
        puts("The CONFIG.SYS driver path must fit and contain no spaces.");  /* DRAFT */
        t_free(t);
        return -1;
    }
    sprintf(line, "DEVICE=%s%s%s", driver, *opts ? " " : "", opts);
    if (old)
        printf("  replacing the existing %s line%s\n", SYSFILE, old > 1 ? "s" : "");

    /* every block of a multi-configuration CONFIG.SYS gets its own line */
    for (i = 0; i < t->n; i = e) {
        e = i + 1;
        while (e < t->n && !is_section(t->l[e]))
            e++;
        a = -1;
        for (j = i; j < e; j++)
            if (is_anchor(t->l[j]))
                a = j;
        if (a < 0)
            continue;
        /* Load after other DEVICE lines so PLATDRV can detect WINUSB at INIT. */
        for (j = a + 1; j < e; j++)
            if (dev_line(t->l[j], NULL, NULL, NULL))
                a = j;
        ins = a + 1;
        if (t_ins(t, ins, line)) {
            printf("  %s is too long\n", cfg);
            t_free(t);
            return -1;
        }
        added++;
        e++;
    }
    if (!added) {
        /* MS-DOS 7 loads HIMEM.SYS by itself, but only after the CONFIG.SYS drivers */
        const char *wb = getenv("winbootdir");
        char hm[PMAX + 16];
        if (dos7() && wb && strlen(wb) < PMAX) {
            sprintf(hm, "%s\\HIMEM.SYS", wb);
            if (exists(hm)) {
                sprintf(hm, "DEVICE=%s\\HIMEM.SYS", wb);
                if (t_ins(t, 0, hm) || t_ins(t, 1, line))
                    goto full;
                printf("  %s (before %s)\n", hm, SYSFILE);
                added++;
            }
        }
        if (!added) {
            warn("no HIMEM.SYS line found; %s needs an XMS driver loaded before it", SYSFILE);
            if (t_ins(t, t->n, line))
                goto full;
        }
    }
    printf("  %s\n", line);
    r = plan_text(t, cfg);
    t_free(t);
    return r;
full:
    printf("  %s is too long\n", cfg);
    t_free(t);
    return -1;
}
#else
static int cfg_remove(const char *cfg, char *dir)
{
    TEXT *t = t_new();
    char path[PMAX];
    int i, n = 0, r;

    printf("Updating %s\n", cfg);
    r = t_load(t, cfg);
    if (r < 0) {                /* no CONFIG.SYS at all (1) is fine */
        printf("  Cannot read %s\n", cfg);
        t_free(t);
        return -1;
    }
    for (i = 0; i < t->n;) {
        if (dev_line(t->l[i], SYSFILE, path, NULL)) {
            char live[PMAX];
            if (config_device_path(path, live) || marker_claim(live)) {
                if (!config_device_path(path, live))
                    warn("winhid ownership marker protects %s", live);  /* DRAFT */
                i++;
                continue;
            }
            printf("  removing: %s\n", t->l[i]);
            if (!n && !dir[0]) {
                char full[PMAX];
                if (config_device_path(path, full)) {
                    t_free(t);
                    return -1;
                }
                dir_of(dir, full);
            }
            n++;
            t_del(t, i);
        } else
            i++;
    }
    if (!n) {
        printf("  %s is not loaded from %s\n", SYSFILE, cfg);
        t_free(t);
        return 0;
    }
    r = plan_text(t, cfg);
    t_free(t);
    return r;
}
#endif

/* ---------------------------------------------------------------- Windows installations */

/* Windows 95/98/ME: what goes where. 11 = SYSTEM, 17 = INF */
struct w9xfile { const char *name; int where; };
static const struct w9xfile w9xfiles[] = {
    { "PLAT.VXD", 11 }, { "PLATDEV.INF", 17 },
#ifdef UNINST
    { "PLATMOU.DRV", 11 }, { "PLATWHL.EXE", 11 }, { "PLATMOU.INF", 17 },
#endif
    { "WIN4G.VXD", 11 },
    { NULL, 0 }
};

static int w9x_path(char *out, const char *win, int where, const char *name)
{
    return join(out, win, where == 17 ? "INF" : "SYSTEM") || join(out, out, name);
}

#define WV_1X   0x0100      /* Windows 1.0x */
#define WV_2X   0x0200      /* Windows 2.x */
#define WV_386  0x0201      /* Windows/386 2.x */
#define WV_30   0x0300
#define WV_31   0x030A
#define WV_95   0x0400      /* Windows 95, 98, ME: Plug and Play, drivers come from the INF files */
#define WV_98   0x040A
#define WV_ME   0x045A
#define IS9X(w) ((w)->ver >= WV_95)

struct winst {
    char dir[PMAX];
    unsigned ver;
    char mme;               /* 3.0 with Multimedia Extensions */
    char wfw;               /* Windows for Workgroups 3.11 */
    char se;                /* Windows 98 Second Edition */
    int chosen;
    unsigned live_copies;
    int pointer_route;      /* DOS Setup's 3.x handoff eligibility */
};

static struct winst *wins;
static int nwins, win_scan_error;
static size_t win_capacity;

static void win_add_result(const struct winst *w)
{
    struct winst *grown;
    if ((size_t)nwins == win_capacity) {
        size_t capacity = win_capacity ? 2 * win_capacity : 8;
        if (capacity < win_capacity || capacity > (size_t)-1 / sizeof(*wins) ||
            !(grown = realloc(wins, capacity * sizeof(*wins)))) {
            win_scan_error = 1;
            return;
        }
        wins = grown;
        win_capacity = capacity;
    }
    wins[nwins++] = *w;
}

static int in_dir(const char *dir, const char *name)
{
    char f[PMAX];
    return !join(f, dir, name) && exists(f);
}

/* NE header field "expected Windows version" of an executable, 0 if unknown */
static unsigned ne_version(const char *path)
{
    unsigned char h[0x40];
    unsigned ne, v = 0;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return 0;
    if (fread(h, 1, 0x40, fp) == 0x40 && h[0] == 'M' && h[1] == 'Z') {
        ne = h[0x3C] | (h[0x3D] << 8);
        if (fseek(fp, ne, SEEK_SET) == 0 && fread(h, 1, 0x40, fp) == 0x40 && h[0] == 'N' && h[1] == 'E')
            v = h[0x3E] | (h[0x3F] << 8);
    }
    fclose(fp);
    return v;
}

/* version (major << 8 | minor) of the VS_FIXEDFILEINFO in the version resource of a
   file, 0 if there is none: USER.EXE of Windows 98 and ME still says 4.0 in its NE header */
static unsigned fv_build;           /* build number of the last file_version */
static unsigned file_version(const char *path)
{
    static unsigned char __far b[4096 + 16];
    unsigned keep = 0, n, i, v = 0;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return 0;
    for (;;) {
        n = fread(b + keep, 1, 4096, fp);
        if (!n)
            break;
        n += keep;
        for (i = 0; i + 16 <= n; i++) {
            if (b[i] == 0xBD && b[i + 1] == 0x04 && b[i + 2] == 0xEF && b[i + 3] == 0xFE) {
                /* dwSignature, dwStrucVersion, dwFileVersionMS: major in the high word */
                unsigned major = b[i + 10] | (b[i + 11] << 8), minor = b[i + 8] | (b[i + 9] << 8);
                if (major && major < 16 && minor < 256) {
                    v = (major << 8) | minor;
                    fv_build = b[i + 12] | (b[i + 13] << 8);
                }
                break;
            }
        }
        if (v || n < 16)
            break;
        keep = 15;
        memmove(b, b + n - keep, keep);
    }
    fclose(fp);
    return v;
}

/* the Windows version installed in 'dir'; 0 = none */
static int win_probe(const char *dir, struct winst *w)
{
    char f[PMAX];
    unsigned v;
    memset(w, 0, sizeof(*w));
    if (!in_dir(dir, "WIN.INI"))
        return 0;
    if (in_dir(dir, "SYSTEM.INI") && in_dir(dir, "WIN.COM")) {
        if (join(f, dir, "SYSTEM\\USER.EXE"))
            return 0;
        fv_build = 0;
        v = file_version(f);
        if (v < 0x0300)
            v = ne_version(f);
        if (v == 0x0300) {
            w->ver = WV_30;
            w->mme = in_dir(dir, "SYSTEM\\MMSYSTEM.DLL");
        } else if (v >= 0x030A && v < 0x0400) {
            w->ver = WV_31;
            w->wfw = in_dir(dir, "SYSTEM\\IFSMGR.386");
        } else if (v >= 0x0400 && v < 0x040A) {
            w->ver = WV_95;
        } else if (v >= 0x040A && v < 0x045A) {
            w->ver = WV_98;
            w->se = (char)(fv_build >= 2222);
        } else if (v >= 0x045A && v < 0x0500) {
            w->ver = WV_ME;
        } else {
            return 0;
        }
    } else if (in_dir(dir, "WIN200.BIN")) {
        w->ver = in_dir(dir, "WIN386.EXE") ? WV_386 : WV_2X;
    } else if (in_dir(dir, "WIN100.BIN")) {
        w->ver = WV_1X;
    } else {
        return 0;
    }
    if (truename(dir, w->dir))
        strcpy(w->dir, dir);
    return w->ver;
}

static const char *win_name(const struct winst *w)
{
    switch (w->ver) {
    case WV_1X:  return "Windows 1.0x";
    case WV_2X:  return "Windows 2.x";
    case WV_386: return "Windows/386 2.x";
    case WV_30:  return w->mme ? "Windows 3.0 with Multimedia Extensions" : "Windows 3.0";
    case WV_31:  return w->wfw ? "Windows for Workgroups 3.11" : "Windows 3.1";
    case WV_95:  return "Windows 95";
    case WV_98:  return w->se ? "Windows 98 Second Edition" : "Windows 98";
    case WV_ME:  return "Windows ME";
    }
    return "Windows";
}

#ifndef UNINST
/* what this package does for a Windows version; 0 = not supported */
static int pkg_supports(const struct winst *w)
{
    return w->ver != 0;
}

#endif

static void win_add(const char *dir)
{
    struct winst w;
    int i;
    if (win_scan_error || !win_probe(dir, &w))
        return;
    for (i = 0; i < nwins; i++)
        if (!stricmp(wins[i].dir, w.dir))
            return;
    win_add_result(&w);
}

/* directories up to two levels below the root of each local hard disk, and the PATH */
static void win_scan_each(void (*visit)(const char *))
{
    struct find_t f1, f2;
    char d1[PMAX], d2[PMAX], pat[PMAX];
    const char *env = getenv("PATH"), *s;
    int drv, n;
    union REGS r;

    /* a DOS box of Windows 95/98/ME: that Windows, no drive scan (floppy units of the real
       mode mapper and network drives would be touched) */
    if (win9x_box) {
        s = getenv("windir");
        if (s && strlen(s) < PMAX) {
            strcpy(d1, s);
            strip_slash(d1);
            visit(d1);
        }
        return;
    }
    for (drv = 3; drv <= 26; drv++) {
        r.x.ax = 0x4408;                    /* removable? (also tells if the drive exists) */
        r.h.bl = (unsigned char)drv;
        intdos(&r, &r);
        if (r.x.cflag || r.x.ax != 1)
            continue;
        r.x.ax = 0x4409;                    /* remote (network, CD-ROM) drives are skipped */
        r.h.bl = (unsigned char)drv;
        intdos(&r, &r);
        if (!r.x.cflag && (r.x.dx & 0x1000))
            continue;
        sprintf(d1, "%c:\\", 'A' + drv - 1);
        visit(d1);
        sprintf(pat, "%c:\\*.*", 'A' + drv - 1);
        if (_dos_findfirst(pat, _A_SUBDIR | _A_HIDDEN | _A_SYSTEM, &f1))
            continue;
        do {
            if (!(f1.attrib & _A_SUBDIR) || f1.name[0] == '.')
                continue;
            sprintf(d1, "%c:\\%s", 'A' + drv - 1, f1.name);
            visit(d1);
            if (join(pat, d1, "*.*") || _dos_findfirst(pat, _A_SUBDIR | _A_HIDDEN | _A_SYSTEM, &f2))
                continue;
            do {
                if (!(f2.attrib & _A_SUBDIR) || f2.name[0] == '.')
                    continue;
                if (!join(d2, d1, f2.name))
                    visit(d2);
            } while (!_dos_findnext(&f2));
        } while (!_dos_findnext(&f1));
    }
    while (env && *env) {
        s = env;
        while (*env && *env != ';')
            env++;
        n = env - s;
        if (*env)
            env++;
        if (n <= 0 || n >= PMAX - 16)
            continue;
        memcpy(d1, s, n);
        d1[n] = 0;
        rtrim(d1);
        strip_slash(d1);
        visit(d1);
    }
}

static void pointer_trees(void (*visit)(const char *));

static int win_scan(void)
{
    pointer_trees(win_add);
    if (win_scan_error)
        puts("Cannot keep the list of Windows installations in memory.");  /* DRAFT */
    return win_scan_error;
}

#ifndef UNINST
/* /W:dir or the scan: fills wins[] with the supported installations; -1 on error */
static int win_select(const char *given, int verbose)
{
    struct winst w;
    int i, k = 0;
    if (given[0]) {
        if (!win_probe(given, &w)) {
            printf("No Windows installation in %s\n", given);
            return -1;
        }
        if (!pkg_supports(&w)) {
            printf("%s in %s is not supported by " PKG "\n", win_name(&w), w.dir);
            return -1;
        }
        win_add_result(&w);
        if (win_scan_error) {
            puts("Cannot keep the list of Windows installations in memory.");  /* DRAFT */
            return -1;
        }
    } else {
        if (win_scan()) return -1;
        for (i = 0; i < nwins; i++)
            if (pkg_supports(&wins[i]))
                wins[k++] = wins[i];
        nwins = k;
    }
    if (verbose && nwins) {
        printf("Windows installations:\n");
        for (i = 0; i < nwins; i++)
            printf("  %-24s %s\n", wins[i].dir, win_name(&wins[i]));
        printf("\n");
    }
    return 0;
}

#endif

/* Y or N from the console; no console input (redirected): def */
static int ask_yes(const char *q, int def)
{
    char line[16];
    for (;;) {
        printf("%s (Y/N)? ", q);
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) {
            printf("\n");
            return def;
        }
        if (line[0] == 'y' || line[0] == 'Y') return 1;
        if (line[0] == 'n' || line[0] == 'N') return 0;
    }
}

/* The Windows installations found, numbered: the user picks the ones to set up ("1",
   "1,3", "A" all, "0" none). wins[] keeps the chosen ones; their count is returned. */
static int win_choose(void)
{
    char line[80], *p;
    int i, k, n, any;
    long index;
    for (;;) {
        printf("Windows installations found:\n");
        for (i = 0; i < nwins; i++)
            printf("  %d  %-24s %s\n", i + 1, wins[i].dir, win_name(&wins[i]));
#ifdef UNINST
        printf("Remove " PKG " from which of them? Numbers (1%s), A = all, 0 = none: ", nwins > 1 ? " or 1,2" : "");
#else
        printf("Set up which of them? Numbers (1%s), A = all, 0 = none (DOS driver only): ",
               nwins > 1 ? " or 1,2" : "");
#endif
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) {
            printf("\n");
            return nwins;               /* no console input (redirected): all of them */
        }
        for (i = 0; i < nwins; i++) wins[i].chosen = 0;
        any = 0;
        n = 1;
        for (p = line; *p && n; p++) {
            if (*p == ' ' || *p == ',' || *p == ';' || *p == '\t' || *p == '\r' || *p == '\n')
                continue;
            if (*p == 'a' || *p == 'A') {
                for (i = 0; i < nwins; i++) wins[i].chosen = 1;
                any = 1;
            } else if (*p >= '0' && *p <= '9') {
                index = strtol(p, &p, 10);
                p--;
                if (index == 0) {
                    any = 1;
                } else if (index <= nwins) {
                    wins[index - 1].chosen = 1;
                    any = 1;
                } else {
                    n = 0;
                }
            } else {
                n = 0;
            }
        }
        if (n && any)
            break;
        printf("Please answer with the numbers of the list.\n\n");
    }
    for (i = k = 0; i < nwins; i++)
        if (wins[i].chosen)
            wins[k++] = wins[i];
    nwins = k;
    printf("\n");
    return nwins;
}

/* ---------------------------------------------------------------- INI files */

#ifdef UNINST
/* checksum of the whole text, to leave files alone that an edit did not change */
static int ini_edit(const char *win, const char *file, void (*fn)(TEXT *, const char *), const char *arg)
{
    char path[PMAX];
    TEXT *t = t_new();
    int r = 0;

    if (join(path, win, file) || t_load(t, path)) {
        printf("  Cannot read %s\n", path);
        t_free(t);
        return -1;
    }
    fn(t, arg);
    if (t->error)
        r = -1;
    else if (t->changed)
        r = t_save(t, path);
    t_free(t);
    return r;
}

#endif

/* ---------------------------------------------------------------- Windows 1.x/2.x
   Windows 1.x/2.x Setup links the core modules (KERNEL ... MOUSE ... USER) into WIN100.BIN /
   WIN200.BIN and WIN100.OVL / WIN200.OVL; without a mouse chosen in Setup, the MOUSE module
   is a stub and Windows shows no pointer at all.
    - .BIN: KERNEL's DOS header, then per module the NE header with its tables (without the
      non-resident names), the PRELOAD segments (with their relocation records) and the
      PRELOAD resources, each on a paragraph boundary; NE+08h holds the paragraph of the
      next module (0 = end),
    - .OVL: per module the non-resident names (NE+2Ch = paragraph in the .OVL), the segments
      that are not preloaded and a copy of every resource and of every preloaded
      discardable segment (to reload them),
    - segment / resource offsets are paragraphs in the .BIN for preloaded objects and in the
      .OVL otherwise; for preloaded discardable segments the minimum allocation field and for
      preloaded resources the reserved handle field hold the paragraph of the .OVL copy.
   PLATINST replaces a stub or platform MOUSE module with the kit driver:
   its .OVL part is appended to the .OVL, the modules after it move in the .BIN. The files as
   they were are kept as WIN?00.WPB / WIN?00.WPO. PLATUNIN verifies the saved and linked
   pairs against WIN?00.WPM before restoring the original images. */
#define NE_PRELOAD 0x0040
#define NE_DISCARD 0x1000
#define NE_RELOCS  0x0100
#define MAXSEG     16
#define MAXRES     64

static unsigned char __far nehdr[0x800];   /* far: DGROUP is full */


static unsigned rdw(const unsigned char *p)
{
    return p[0] | (p[1] << 8);
}

static void wrw(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}


static unsigned fgetw(IMAGE *f, long pos)
{
    unsigned char b[2] = { 0, 0 };
    f->pos = pos;
    image_read(b, 2, f);
    return rdw(b);
}

static long fpad(IMAGE *o)
{
    long p = o->pos;
    static const unsigned char zeros[16] = {0};
    unsigned count = (unsigned)(-p & 15);
    image_write(zeros, count, o);
    return o->pos;
}

static long pad16(long n)
{
    return (n + 15) & ~15L;
}


/* position of the module 'name' in the .BIN and of the next module */
static int find_module(IMAGE *b, const char *name, long *start, long *end)
{
    long ne = 0x400;
    unsigned len = strlen(name);
    int n;
    for (n = 0; n < 64; n++) {
        unsigned char h[0x40], nm[16];
        unsigned nxt, rn;
        b->pos = ne;
        if (image_read(h, 0x40, b) != 0x40 || h[0] != 'N' || h[1] != 'E')
            return 0;
        nxt = rdw(h + 8);
        rn = rdw(h + 0x26);
        b->pos = ne + rn;
        if (image_read(nm, sizeof(nm), b) != sizeof(nm))
            return 0;
        if (nm[0] == len && !memcmp(nm + 1, name, len)) {
            *start = ne;
            *end = (long)nxt << 4;
            return *end > ne && *end <= b->size;
        }
        if (((long)nxt << 4) <= ne)
            return 0;
        ne = (long)nxt << 4;
    }
    return 0;
}

/* the description of the module (first non-resident name, in the .OVL); "" if none */
static int module_desc(IMAGE *b, IMAGE *o, char *out, unsigned max)
{
    long start, end, offset;
    unsigned char n;
    if (!find_module(b, "MOUSE", &start, &end))
        return 0;
    if (!fgetw(b, start + 0x20)) {
        out[0] = 0;
        return !b->error;
    }
    offset = (long)fgetw(b, start + 0x2C) << 4;
    o->pos = offset;
    if (image_read(&n, 1, o) != 1 || n >= max ||
        n + 1U > fgetw(b, start + 0x20) || image_read(out, n, o) != n ||
        memchr(out, 0, n))
        return 0;
    out[n] = 0;
    return !b->error;
}

/* add delta paragraphs to the .BIN offsets of the modules from ne on */
static int shift_modules(IMAGE *f, long ne, int delta)
{
    int n;
    for (n = 0; n < 64 && ne; n++) {
        unsigned char h[0x40];
        unsigned nxt, segtab, restab, resnam, nseg, i;
        f->pos = ne;
        if (image_read(h, 0x40, f) != 0x40)
            return 0;
        if (h[0] != 'N' || h[1] != 'E')
            return 1;                           /* end block (zeros) */
        nxt = rdw(h + 8);
        if (nxt)
            wrw(h + 8, nxt + delta);
        f->pos = ne;
        image_write(h, 0x40, f);
        segtab = rdw(h + 0x22);
        restab = rdw(h + 0x24);
        resnam = rdw(h + 0x26);
        nseg = rdw(h + 0x1C);
        if (nseg > sizeof(image_buffer) / 8U)
            return 0;
        f->pos = ne + segtab;
        if (image_read(image_buffer, nseg * 8, f) != nseg * 8U)
            return 0;
        for (i = 0; i < nseg; i++) {
            unsigned char *e = (unsigned char *)image_buffer + i * 8;
            if (rdw(e) && (rdw(e + 4) & NE_PRELOAD))
                wrw(e, rdw(e) + delta);
        }
        f->pos = ne + segtab;
        image_write(image_buffer, nseg * 8, f);
        if (resnam > restab + 2) {
            unsigned len = resnam - restab, q = 2;
            if (len > sizeof(image_buffer))
                return 0;
            f->pos = ne + restab;
            if (image_read(image_buffer, len, f) != len)
                return 0;
            while (q + 8 <= len && rdw((unsigned char *)image_buffer + q)) {
                unsigned cnt = rdw((unsigned char *)image_buffer + q + 2), j;
                q += 8;
                if (cnt > (len - q) / 12)
                    return 0;
                for (j = 0; j < cnt; j++, q += 12) {
                    unsigned char *e = (unsigned char *)image_buffer + q;
                    if (rdw(e + 4) & NE_PRELOAD)
                        wrw(e, rdw(e) + delta);
                }
            }
            f->pos = ne + restab;
            image_write(image_buffer, len, f);
        }
        ne = nxt ? ((long)(nxt + delta) << 4) : 0;
    }
    return 1;
}

/* Produce both replacement images without opening their live paths. */
static int link_module(IMAGE *d, IMAGE *b, IMAGE *o, IMAGE *nb, IMAGE *no)
{
    static long segpos[MAXSEG], segsz[MAXSEG], respos[MAXRES], ressz[MAXRES];
    long ne, nonres, start, end, cur, opos, ovlend, binlen;
    unsigned hl, nseg, segtab, restab, resnam, i, nres = 0, q, nonreslen;

    if (fgetw(d, 0) != 0x5A4D)
        return 0;
    ne = fgetw(d, 0x3C) | ((long)fgetw(d, 0x3E) << 16);
    d->pos = ne;
    if (image_read(nehdr, 0x40, d) != 0x40 || nehdr[0] != 'N' || nehdr[1] != 'E')
        return 0;
    nonres = rdw(nehdr + 0x2C) | ((long)rdw(nehdr + 0x2E) << 16);
    if (nonres <= ne || nonres - ne > (long)sizeof(nehdr))
        return 0;
    hl = (unsigned)(nonres - ne);
    d->pos = ne;
    if (hl < 0x40 || image_read(nehdr, hl, d) != hl)
        return 0;
    nonreslen = rdw(nehdr + 0x20);
    nseg = rdw(nehdr + 0x1C);
    segtab = rdw(nehdr + 0x22);
    restab = rdw(nehdr + 0x24);
    resnam = rdw(nehdr + 0x26);
    if (nseg > MAXSEG || segtab > hl || nseg * 8U > hl - segtab ||
        restab > hl || resnam > hl || rdw(nehdr + 0x32) != 4 ||
        !find_module(b, "MOUSE", &start, &end))
        return 0;
    /* Windows loads the linked driver as MOUSE. Preserve its other names. */
    if (resnam + 10U <= hl && nehdr[resnam] == 7 &&
        !memcmp(nehdr + resnam + 1, "RDCMO12", 7)) {
        unsigned endnames = rdw(nehdr + 0x28);
        if (endnames < resnam + 11U || endnames > hl)
            return 0;
        memmove(nehdr + resnam + 6, nehdr + resnam + 8, endnames - resnam - 8);
        memcpy(nehdr + resnam, "\005MOUSE", 6);
        memset(nehdr + endnames - 2, 0, 2);
    }
    b->pos = b->size;
    binlen = b->pos;
    o->pos = o->size;
    ovlend = pad16(o->pos);
    /* layout */
    cur = start + pad16(hl);
    opos = ovlend;
    wrw(nehdr + 0x2C, (unsigned)(opos >> 4));
    wrw(nehdr + 0x2E, 0);
    opos += pad16(nonreslen);
    for (i = 0; i < nseg; i++) {
        unsigned char *e = nehdr + segtab + i * 8;
        unsigned fl = rdw(e + 4);
        segpos[i] = (long)rdw(e) << 4;
        segsz[i] = 0;
        if (!segpos[i])
            continue;
        segsz[i] = rdw(e + 2) ? rdw(e + 2) : 0x10000L;
        if (fl & NE_RELOCS)
            segsz[i] += 2 + 8L * fgetw(d, segpos[i] + segsz[i]);
        if (fl & NE_PRELOAD) {
            wrw(e, (unsigned)(cur >> 4));
            cur += pad16(segsz[i]);
            if (fl & NE_DISCARD) {
                wrw(e + 6, (unsigned)(opos >> 4));
                opos += pad16(segsz[i]);
            }
        } else {
            wrw(e, (unsigned)(opos >> 4));
            opos += pad16(segsz[i]);
        }
    }
    if (resnam > restab + 2) {
        if (rdw(nehdr + restab) != 4)
            return 0;
        q = restab + 2;
        while (q + 8 <= resnam && rdw(nehdr + q)) {
            unsigned cnt = rdw(nehdr + q + 2), j;
            q += 8;
            if (cnt > (resnam - q) / 12)
                return 0;
            for (j = 0; j < cnt; j++, q += 12) {
                unsigned char *e = nehdr + q;
                if (nres >= MAXRES)
                    return 0;
                respos[nres] = (long)rdw(e) << 4;
                ressz[nres] = (long)rdw(e + 2) << 4;
                if (rdw(e + 4) & NE_PRELOAD) {
                    wrw(e, (unsigned)(cur >> 4));
                    cur += ressz[nres];
                    wrw(e + 8, (unsigned)(opos >> 4));
                } else {
                    wrw(e, (unsigned)(opos >> 4));
                    wrw(e + 8, 0);
                }
                opos += ressz[nres];
                nres++;
            }
        }
    }
    if (cur > 0xFFFF0L || opos > 0xFFFF0L || binlen + cur - end > 0xFFFF0L)
        return 0;
    wrw(nehdr + 8, (unsigned)(cur >> 4));       /* next module */
    nehdr[0x0A] = nehdr[0x0B] = 0;
    /* new .BIN */
    if (!image_transfer(nb, b, 0, start))
        return 0;
    image_write(nehdr, hl, nb);
    fpad(nb);
    for (i = 0; i < nseg; i++)
        if (segpos[i] && (rdw(nehdr + segtab + i * 8 + 4) & NE_PRELOAD)) {
            if (!image_transfer(nb, d, segpos[i], segsz[i]))
                return 0;
            fpad(nb);
        }
    q = restab + 2;
    nres = 0;
    if (resnam > restab + 2)
        while (q + 8 <= resnam && rdw(nehdr + q)) {
            unsigned cnt = rdw(nehdr + q + 2), j;
            q += 8;
            for (j = 0; j < cnt; j++, q += 12, nres++)
                if (rdw(nehdr + q + 4) & NE_PRELOAD) {
                    if (!image_transfer(nb, d, respos[nres], ressz[nres]))
                        return 0;
                    fpad(nb);
                }
        }
    if (nb->pos != cur || !image_transfer(nb, b, end, binlen - end))
        return 0;
    binlen = nb->pos;
    if (!shift_modules(nb, cur, (int)((cur - end) >> 4)))
        return 0;
    {   /* KERNEL's DOS header describes the whole file */
        unsigned char m[4];
        wrw(m, (unsigned)(binlen % 512));
        wrw(m + 2, (unsigned)((binlen + 511) / 512));
        nb->pos = 2;
        image_write(m, 4, nb);
    }
    /* new .OVL: the old one and the module's part */
    o->pos = o->size;
    if (!image_transfer(no, o, 0, o->pos))
        return 0;
    fpad(no);
    if (!image_transfer(no, d, nonres, nonreslen))
        return 0;
    fpad(no);
    for (i = 0; i < nseg; i++) {
        unsigned fl = rdw(nehdr + segtab + i * 8 + 4);
        if (segpos[i] && (!(fl & NE_PRELOAD) || (fl & NE_DISCARD))) {
            if (!image_transfer(no, d, segpos[i], segsz[i]))
                return 0;
            fpad(no);
        }
    }
    for (i = 0; i < nres; i++)
        if (!image_transfer(no, d, respos[i], ressz[i]))
            return 0;
    if (no->pos != opos)
        return 0;
    return !d->error && !b->error && !o->error && !nb->error && !no->error;
}

#ifdef UNINST
static int win4g_delete_file;
#endif

#ifndef UNINST
static int kit_console(void)
{
    union REGS r;
    r.x.ax = 0x4400;
    r.x.bx = fileno(stdin);
    intdos(&r, &r);
    /* Device, standard input, and not the NUL device. */
    return !r.x.cflag && (r.x.dx & 0x85) == 0x81;
}

static int kit_prompt(char *path, unsigned size)
{
    char *end;
    int c;
    printf("Path to winhid's win1-3 folder (Enter to cancel): ");  /* DRAFT */
    fflush(stdout);
    if (!fgets(path, size, stdin) || feof(stdin)) {
        puts("No kit path was entered.");  /* DRAFT */
        return 0;
    }
    end = strchr(path, '\n');
    if (!end) {
        while ((c = getchar()) != EOF && c != '\n')
            ;
        puts("The kit path is too long. Try again or press Enter to cancel.");  /* DRAFT */
        return -1;
    }
    *end = 0;
    rtrim(path);
    return *skipws(path) != 0;
}
#endif

#include "pointer.h"

#ifdef UNINST
static void report_delete_failure(const char *path, int defer);
#endif

/* ---------------------------------------------------------------- Windows 95/98/96 */
/* 1 if the line is device=<name> (name compared without path) */
static int device_is(const char *ln, const char *name)
{
    char v[PMAX];
    const char *p = skipws(ln), *eq;
    if (strnicmp(p, "device", 6))
        return 0;
    p = skipws(p + 6);
    if (*p != '=')
        return 0;
    eq = skipws(p + 1);
    if (strlen(eq) >= PMAX)
        return 0;
    strcpy(v, eq);
    rtrim(v);
    return !stricmp(base(v), base(name)) || !stricmp(v, name);
}

/* [386Enh] device=<name>: WIN4G.VXD moves the PCI resources above 4G below 4G at every start,
   before the Plug and Play PCI enumerator runs (Windows ME has no CONFIG.SYS driver that
   could do it); PLAT.VXD loaded at the start is the DevLoader of the drivers */
#define W4G "win4g.vxd"
#define PLATV "plat.vxd"
#ifndef UNINST
/* 1 if [386Enh] has device=<name> already (name compared without path, case-insensitive) */
static int dev_present(TEXT *t, const char *name)
{
    int h = ini_sec(t, "386Enh"), e, j;
    if (h < 0)
        return 0;
    e = ini_end(t, h);
    for (j = h + 1; j < e; j++)
        if (device_is(t->l[j], name))
            return 1;
    return 0;
}

static void dev_add(TEXT *t, const char *name)
{
    int h = ini_sec(t, "386Enh"), e;
    char line[PMAX + 8];
    if (h < 0) {
        ini_set(t, "386Enh", "device", name);
    } else {
        e = ini_end(t, h);
        while (e - 1 > h && !*skipws(t->l[e - 1]))
            e--;
        sprintf(line, "device=%s", name);
        t_ins(t, e, line);
    }
    printf("  [386Enh] device=%s\n", name);
}
#endif
#ifdef UNINST
static void dev_remove(TEXT *t, const char *name)
{
    int h = ini_sec(t, "386Enh"), e, j;
    if (h < 0)
        return;
    e = ini_end(t, h);
    for (j = h + 1; j < e; j++)
        if (device_is(t->l[j], name)) {
            t_del(t, j);
            printf("  [386Enh] device=%s removed\n", name);
            return;
        }
}
#endif

#ifdef UNINST
static const char *ps2_running_windows(char *running)
{
    const char *windir = getenv("WINDIR");
    return windir && strlen(windir) < PMAX && !truename(windir, running) ? running : NULL;
}

/* Use the SYSTEM directory for short paths in COMMAND.COM's command tail.
   START /W waits for the Windows program rather than its DOS launcher. */
static int ps2_export(const char *file, const char *key)
{
    const char *shell = getenv("COMSPEC");
    return shell && *shell &&
           spawnl(P_WAIT, shell, shell, "/C", "START", "/W", "..\\REGEDIT.EXE",
                  "/E", file, key, NULL) == 0;
}

static int ps2_reserve(const char *file)
{
    int handle;
    if (_dos_creatnew(file, _A_NORMAL, &handle)) return 0;
    _dos_close(handle);
    return 1;
}

#endif

/* Both replacement and deletion use the [rename] section of WININIT.INI. */
static int wininit_queue(const char *win, const char *dst, const char *src)
{
    char ini[PMAX], entry[2 * PMAX], *text;
    size_t spare, size, edited;
    long len;
    int result = -1;
    FILE *fp;

    if (join(ini, win, "WININIT.INI") || marker_claim(ini) ||
        strlen(dst) >= PMAX || strlen(src) >= PMAX)
        return -1;
    sprintf(entry, "%s=%s", dst, src);
    spare = strlen(entry) + sizeof("\r\n[rename]\r\n\r\n") - 1;

    fp = fopen(ini, "rb+");
    if (!fp && errno == ENOENT)
        fp = fopen(ini, "wb+");
    if (!fp) return -1;

    if (!fseek(fp, 0, SEEK_END) && (len = ftell(fp)) >= 0 &&
        (unsigned long)len <= (size_t)-1 - spare && !fseek(fp, 0, SEEK_SET)) {
        size = (size_t)len;
        text = malloc(size + spare);
        if (text) {
            if (fread(text, 1, size, fp) == size) {
                edited = wininit_add_rename(text, size, size + spare, entry);
                if (edited == size || (edited && !fseek(fp, 0, SEEK_SET) &&
                                       fwrite(text, 1, edited, fp) == edited))
                    result = 0;
            }
            free(text);
        }
    }
    return fclose(fp) ? -1 : result;
}

/* Clean up development installs that predate the removal of PLAT.PDR. */
static void ios_cleanup(const char *win)
{
    static const char pdr[] = "SYSTEM\\IOSUBSYS\\PLAT.PDR";
    char path[PMAX];
    struct _DOSERROR error;
    TEXT *t;
    int result;

    /* Discard any staged replacement before removing the installed PDR. */
    if (!join(path, win, "SYSTEM\\IOSUBSYS\\PLAT.~PD") && !marker_claim(path))
        del_file(path);
    if (join(path, win, pdr) || marker_claim(path))
        return;
    result = del_file(path);
    if (result == -1) {
        dosexterr(&error);
        if (win9x_defer_delete(win9x_box, result, error.exterror))
            wininit_queue(win, "NUL", path);
    }
    if (!join(path, win, "IOS.INI") && !marker_claim(path) && exists(path)) {
        t = t_new();
        if (!t_load(t, path) && ios_safelist_remove(t)) {
            result = t_save_text(t, path, 1);
            if (result == -2)
                warn("Cannot update IOS.INI. The original was kept in %s.", "IOS.~IN");
            else if (result)
                warn("Cannot update IOS.INI. The original was kept.", NULL);
        }
        t_free(t);
    }
}

#ifndef UNINST
/* a file Windows has open (the loaded VxD, the mouse driver): the copy goes next to it and
   WININIT.INI renames it at the next start of Windows */
static int w9x_copy_later(const char *src, const char *dst, const char *win)
{
    char tmp[PMAX], ext[4];
    const char *e = strrchr(base(dst), '.');
    sprintf(ext, "~%.2s", e ? e + 1 : "");
    if (with_ext(tmp, dst, ext) || copy_file(src, tmp))
        return -1;
    return wininit_queue(win, dst, tmp);
}

/* the INF files in the INF directory of Windows: the files are in place already, so the
   CopyFiles lines go away. Windows takes the source of an INF found there from its own
   setup directory and would ask for the PLAT disk for every file. The INF files of the
   package directory keep them for Have Disk. */
static int inf_copy(const char *src, const char *dst)
{
    TEXT *t = t_new();
    FILE *f;
    const char *p;
    int i, bad = 0;
    if (t_load(t, src)) {
        t_free(t);
        return -1;
    }
    f = fopen(dst, "wb");
    if (!f) {
        t_free(t);
        return -1;
    }
    fputs("; installed by " INSTEXE ": the files are in place, the CopyFiles lines are left out\r\n", f);
    for (i = 0; i < t->n; i++) {
        p = skipws(t->l[i]);
        if (!strnicmp(p, "CopyFiles", 9) && (SP(p[9]) || p[9] == '='))
            continue;
        if (fputs(t->l[i], f) == EOF || fputs("\r\n", f) == EOF)
            bad = 1;
    }
    if (fclose(f))
        bad = 1;
    t_free(t);
    return bad ? -1 : 0;
}

/* Save the original file state before the copy, including across reinstalls. */
static void win4g_save(TEXT *t, const char *win)
{
    char f[PMAX];
    if (ini_find(t, SAVESEC, "OldWin4GFile", NULL) < 0) {
        if (w9x_path(f, win, 11, W4G)) {
            t->error = -1;
            return;
        }
        ini_set(t, SAVESEC, "OldWin4GFile", exists(f) ? "1" : "0");
    }
}

static void w9x_dev_install(TEXT *t, const char *win, int pending_win4g)
{
    char f[PMAX];
    if (w9x_path(f, win, 11, W4G)) {
        t->error = -1;
        return;
    }
    if (win4g_add_line(pending_win4g || exists(f), dev_present(t, W4G))) {
        dev_add(t, W4G);
        ini_set(t, SAVESEC, "OldWin4G", "0");
    }
    if (!dev_present(t, PLATV))
        dev_add(t, PLATV);
}

static unsigned w9x_le16(const unsigned char *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

static unsigned long w9x_le32(const unsigned char *p)
{
    return w9x_le16(p) | ((unsigned long)w9x_le16(p + 2) << 16);
}

static int w9x_read_at(FILE *fp, unsigned long offset, void *buf, unsigned count)
{
    return !fseek(fp, (long)offset, SEEK_SET) && fread(buf, 1, count, fp) == count;
}

/* LE's Windows resource table uses byte offsets from the start of the file. */
static int w9x_version(FILE *fp, unsigned long *version)
{
    unsigned char mz[64], le[0xc4], entry[12], info[72];
    unsigned long header, offset, remain, length;
    long size;
    if (fseek(fp, 0, SEEK_END) || (size = ftell(fp)) < 0 ||
        !w9x_read_at(fp, 0, mz, sizeof(mz)) || memcmp(mz, "MZ", 2))
        return 0;
    header = w9x_le32(mz + 0x3c);
    if (header < sizeof(mz) || header > (unsigned long)size ||
        (unsigned long)size - header < sizeof(le) ||
        !w9x_read_at(fp, header, le, sizeof(le)) || memcmp(le, "LE\0\0", 4))
        return 0;
    offset = w9x_le32(le + 0xb8);
    remain = w9x_le32(le + 0xbc);
    if (offset < header + sizeof(le) || offset > (unsigned long)size ||
        remain > (unsigned long)size - offset)
        return 0;
    while (remain >= sizeof(entry)) {
        if (!w9x_read_at(fp, offset, entry, sizeof(entry)) || entry[0] != 255 || entry[3] != 255)
            return 0;
        offset += sizeof(entry);
        remain -= sizeof(entry);
        length = w9x_le32(entry + 8);
        if (length > remain) return 0;
        if (w9x_le16(entry + 1) == 16 && w9x_le16(entry + 4) == 1) {
            if (length < sizeof(info) || !w9x_read_at(fp, offset, info, sizeof(info)) ||
                w9x_le16(info) < sizeof(info) || w9x_le16(info) > length ||
                w9x_le16(info + 2) != 52 || memcmp(info + 4, "VS_VERSION_INFO", 16) ||
                w9x_le32(info + 20) != 0xFEEF04BDUL || w9x_le32(info + 24) != 0x00010000UL)
                return 0;
            *version = w9x_le32(info + 28);
            return 1;
        }
        offset += length;
        remain -= length;
    }
    return 0;
}

static int w9x_file_version(const char *path, unsigned long *version)
{
    FILE *fp = fopen(path, "rb");
    int valid;
    if (!fp) return 0;
    valid = w9x_version(fp, version);
    fclose(fp);
    return valid;
}

/* An existing image with an unreadable version may still provide input. */
static int w9x_input_build(const char *path)
{
    unsigned long version;
    return exists(path) && (!w9x_file_version(path, &version) ||
           version < (unsigned long)(PLAT_FIRST_REDUCED_FILE_VERSION >> 32));
}

static void w9x_pointer_warning(const char *win)
{
    char path[PMAX];
    if (w9x_path(path, win, 11, "PLAT.VXD"))
        return;
    /* PLATINST runs from DOS. On an offline target the configured files
       and mouse.drv entry cannot establish a live receiver registration. */
    if (w9x_input_build(path))
        warn("The I2C pointer will stop working until RDCHID.VXD and RDCMOU.DRV are active.", NULL);
}

struct w9x_payload {
    char vxd[PMAX], inf[PMAX];
};

/* PLATDEV is a package INF with one manufacturer/model section. Validate
   that layout before Setup copies it to either staging or the target. */
static char *w9x_inf_trim(char *s)
{
    char *end;
    while (isspace((unsigned char)*s)) s++;
    end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) *--end = 0;
    return s;
}

static int w9x_inf_line(FILE *fp, char *line, unsigned size)
{
    unsigned n = 0, physical = 0;
    int c, quoted = 0, comment = 0;
    while ((c = fgetc(fp)) != EOF && c != '\n') {
        if (c == '\r') {
            if (fgetc(fp) != '\n') return -1;
            break;
        }
        if (physical == LMAX - 1) return -1;
        physical++;
        if ((c < ' ' && c != '\t') || c > '~') return -1;
        if (!quoted && c == ';') comment = 1;
        if (comment) continue;
        if (c == '"') quoted = !quoted;
        if (n + 1 == size) return -1;
        line[n++] = (char)c;
    }
    if (ferror(fp) || quoted) return -1;
    line[n] = 0;
    return physical || c != EOF ? 1 : 0;
}

static int w9x_inf_models(char *value, int reduced)
{
    char *next = strchr(value, ',');
    if (!next) return 0;
    *next++ = 0;
    if (stricmp(w9x_inf_trim(value), "PLATDEV.Dev")) return 0;
    do {
        char *id = next;
        unsigned len;
        next = strchr(id, ',');
        if (next) *next++ = 0;
        id = w9x_inf_trim(id);
        len = strlen(id);
        if (len >= 2 && id[0] == '"' && id[len - 1] == '"') {
            id[len - 1] = 0;
            id++;
        }
        if ((strnicmp(id, "PCI\\", 4) && strnicmp(id, "ACPI\\", 5)) ||
            !strchr(id, '\\')[1] ||
            id[strspn(id, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789\\_&-.*")])
            return 0;
        if (reduced && !strnicmp(id, "PCI\\CC_0C05", 11)) return 0;
    } while (next);
    return 1;
}

/* The package uses simple HKR value records at the device's software key.
   Accept quoted fields and zero flags, which unconditionally write REG_SZ. */
static char *w9x_inf_field(char *text)
{
    unsigned len;
    text = w9x_inf_trim(text);
    len = strlen(text);
    if (len >= 2 && text[0] == '"' && text[len - 1] == '"') {
        text[len - 1] = 0;
        text++;
    }
    return text;
}

static int w9x_inf_addreg(char *text, int *loader)
{
    char *field[5], *comma, *end;
    unsigned i;
    for (i = 0; i < 4; i++) {
        comma = strchr(text, ',');
        if (!comma) return 0;
        *comma = 0;
        field[i] = w9x_inf_field(text);
        text = comma + 1;
    }
    field[4] = w9x_inf_field(text);
    if (stricmp(field[0], "HKR") || *field[1]) return 0;
    if (!stricmp(field[2], "Options")) return 1;
    if (stricmp(field[2], "DevLoader") || stricmp(field[4], "PLAT.VXD")) return 0;
    if (*field[3] && (!isdigit((unsigned char)*field[3]) ||
        strtoul(field[3], &end, 0) != 0 || *end)) return 0;
    *loader = 1;
    return 1;
}

static int w9x_valid_inf(FILE *fp, int reduced)
{
    enum { VERSION, DEST, DISKS, FILES, MAKER, MODELS, INSTALL, ADDREG, COPY, STRINGS };
    static const char * const sections[] = {
        "Version", "DestinationDirs", "SourceDisksNames", "SourceDisksFiles",
        "Manufacturer", "PLAT", "PLATDEV.Dev", "PLATDEV.AddReg", "PLATDEV.Copy", "Strings"
    };
    enum { SIGNATURE = 1, MANUFACTURER = 2, MODEL = 4, COPYFILES = 8,
           ADDREG_KEY = 16, IMAGE = 32, CLASS = 64 };
    char line[256];
    unsigned seen = 0, required = 0;
    int section = -1, status, loader = 0, lines = 0;
    while ((status = w9x_inf_line(fp, line, sizeof(line))) > 0) {
        char *key = w9x_inf_trim(line), *value;
        unsigned len = strlen(key);
        /* inf_copy loads the original text, including comments and blank lines. */
        if (++lines > MAXL) return 0;
        if (!len) continue;
        if (key[len - 1] == '\\') return 0; /* No continued records in the package. */
        if (*key == '[') {
            if (key[len - 1] != ']') return 0;
            key[len - 1] = 0;
            key = w9x_inf_trim(key + 1);
            for (section = 0; section <= STRINGS; section++)
                if (!stricmp(key, sections[section])) break;
            if (section > STRINGS || (seen & (1U << section))) return 0;
            seen |= 1U << section;
            continue;
        }
        if (section < 0) return 0;
        if (section == COPY) {
            if (!stricmp(key, "PLAT.VXD")) required |= IMAGE;
            else if (stricmp(key, "WIN4G.VXD")) return 0;
            continue;
        }
        if (section == ADDREG) {
            if (!w9x_inf_addreg(key, &loader)) return 0;
            continue;
        }
        value = strchr(key, '=');
        if (!value) return 0;
        *value++ = 0;
        key = w9x_inf_trim(key);
        value = w9x_inf_trim(value);
        if (!*key || !*value) return 0;
        switch (section) {
        case VERSION:
            if (!stricmp(key, "Signature")) {
                if ((required & SIGNATURE) ||
                    (stricmp(value, "\"$CHICAGO$\"") && stricmp(value, "$CHICAGO$"))) return 0;
                required |= SIGNATURE;
            }
            if (!stricmp(key, "Class")) {
                if ((required & CLASS) || stricmp(value, "System")) return 0;
                required |= CLASS;
            }
            break;
        case MAKER:
            if ((required & MANUFACTURER) || stricmp(value, "PLAT")) return 0;
            required |= MANUFACTURER;
            break;
        case MODELS:
            if (!w9x_inf_models(value, reduced)) return 0;
            required |= MODEL;
            break;
        case INSTALL:
            if (!stricmp(key, "CopyFiles")) {
                if ((required & COPYFILES) || stricmp(value, "PLATDEV.Copy")) return 0;
                required |= COPYFILES;
            } else if (!stricmp(key, "AddReg")) {
                if ((required & ADDREG_KEY) || stricmp(value, "PLATDEV.AddReg")) return 0;
                required |= ADDREG_KEY;
            } else return 0;
            break;
        }
    }
    return status == 0 && loader && seen == (1U << (STRINGS + 1)) - 1 &&
           required == (SIGNATURE | MANUFACTURER | MODEL | COPYFILES | ADDREG_KEY | IMAGE | CLASS);
}

static int w9x_preflight(const char *src, int select_windows, struct w9x_payload *payload)
{
    char parent[PMAX], sibling[PMAX];
    unsigned long version;
    FILE *fp;
    int i, valid, reduced;
    payload->vxd[0] = payload->inf[0] = 0;
    for (i = 0; select_windows && i < nwins; i++)
        if (IS9X(&wins[i])) break;
    if (!select_windows || i == nwins) return 0;

    if (join(payload->vxd, src, "PLAT.VXD") || join(payload->inf, src, "PLATDEV.INF"))
        return 1;
    if (!exists(payload->vxd) && !exists(payload->inf)) {
        dir_of(parent, src);
        if (join(sibling, parent, "WIN9X") || join(payload->vxd, sibling, "PLAT.VXD") ||
            join(payload->inf, sibling, "PLATDEV.INF"))
            return 1;
    }
    if (!w9x_file_version(payload->vxd, &version) || !(fp = fopen(payload->inf, "rb"))) {
        puts("Windows 9x requires a readable PLAT.VXD and PLATDEV.INF from the same package directory.");
        return 1;
    }
    reduced = version >= (unsigned long)(PLAT_FIRST_REDUCED_FILE_VERSION >> 32);
    valid = w9x_valid_inf(fp, reduced);
    if (fclose(fp) || !valid) {
        puts("PLATDEV.INF is malformed or incompatible with the selected PLAT.VXD.");
        return 1;
    }
    if (reduced) {
        for (i = 0; i < nwins; i++)
            if (IS9X(&wins[i])) w9x_pointer_warning(wins[i].dir);
    }
    return 0;
}

static int w9x_install(struct winst *w, const char *dir,
                       const struct w9x_payload *payload, int stage)
{
    char src[PMAX], dst[PMAX], system_ini[PMAX];
    int i, n = 0, later = 0, win4g_pending = 0;
    if (join(system_ini, w->dir, "SYSTEM.INI"))
        return -1;
    if (marker_claim(system_ini))
        return 0;
    if (stage)
        w->live_copies = 0;
    for (i = 0; w9xfiles[i].name; i++) {
        const char *name = w9xfiles[i].name;
        int is_inf = w9xfiles[i].where == 17;
        if (!stricmp(name, "PLAT.VXD")) strcpy(src, payload->vxd);
        else if (!stricmp(name, "PLATDEV.INF")) strcpy(src, payload->inf);
        else {
            if (join(dst, dir, name))
                return -1;
            if (stage) {
                struct change *copy = planned_change(dst);
                strcpy(src, copy ? copy->tmp : dst);
            } else
                strcpy(src, dst);
            if (!exists(src)) continue;
        }
        if (w9x_path(dst, w->dir, w9xfiles[i].where, name))
            return -1;
        if (!stricmp(src, dst) || marker_claim(dst)) continue;
        if (stage) {
            struct change *entry = planned_change(dst);
            if (is_inf) {
                if (!entry) {
                    IMAGE image = {0};
                    if (plan_open(dst, &image) || image_free(&image))
                        return -1;
                    entry = planned_change(dst);
                }
                if (!entry || inf_copy(src, entry->tmp))
                    return -1;
            } else if (!entry) {
                /* The package and Windows may share a destination directory. */
                if (win9x_box && present(dst)) {
                    IMAGE input = {0};
                    if (isdir(dst) || image_load(&input, src) || image_free(&input))
                        return -1;
                    w->live_copies |= 1U << i;
                } else if (plan_copy(src, dst))
                    return -1;
            }
            if (!stricmp(name, W4G))
                win4g_pending = 1;
        } else if (!(w->live_copies & (1U << i))) {
            continue;
        } else if (copy_file(src, dst)) {
            if (w9x_copy_later(src, dst, w->dir)) {
                printf("  Cannot copy %s to %s\n", src, dst);
                return -1;
            }
            later++;
        }
        n++;
    }
    if (stage) {
        TEXT *t = t_new();
        int error = t_load(t, system_ini);
        if (!error) {
            win4g_save(t, w->dir);
            w9x_dev_install(t, w->dir, win4g_pending);
            error = t->error || (t->changed && plan_text(t, system_ini));
        }
        t_free(t);
        return error ? -1 : 0;
    }
    if (n)
        printf("  %d files -> %s\\SYSTEM\n", n, w->dir);  /* DRAFT */
    if (later)
        printf("  %d of them are in use and get replaced at the next start of Windows (WININIT.INI)\n", later);  /* DRAFT */
    ios_cleanup(w->dir);
    puts("  I2C pointer input requires RDCHID.VXD and an active RDCMOU.DRV mouse route.");
    printf("  Plug and Play: Windows loads the drivers from the INF files.\n"
           "  Open Device Manager (Control Panel, System), select the device\n"
           "  (\"PCI Card\" or the I2C controller), Properties, Driver,\n"
           "  Change/Update Driver, Have Disk, and give\n"
           "  %s\\INF. A device Windows has not seen yet gets the\n"
           "  PLAT driver offered at the next start.\n", w->dir);
    return 0;
}
#else
#include "mouseini.h"

static int force_restore;

static void ps2_stand_in_warning(void)
{
    warn("PLAT never saw Windows' own mouse values; the standard PS/2 mouse driver "
         "was put back; check Device Manager%s", "");
}

/* Use short paths relative to SYSTEM for the real-mode command tail. */
static int ps2_dos_regedit(const char *file, const char *key)
{
    const char *ed = "..\\REGEDIT.EXE";
    const char *sd = "/L:..\\SYSTEM.DAT";
    const char *ud = "/R:..\\USER.DAT";
    if (!exists(ed)) return 0;
    if (key) return spawnl(P_WAIT, ed, ed, sd, ud, "/E", file, key, NULL) == 0;
    return spawnl(P_WAIT, ed, ed, sd, ud, file, NULL) == 0;
}

static void ps2_discard_stale_pre(int live)
{
    const char *mouse_key = PS2_CLASS_KEY "Mouse", *enum_key = "HKEY_LOCAL_MACHINE\\Enum";
    const char *mouse_tmp = "PLATPV.$$$", *enum_tmp = "PLATPE.$$$";
    FILE *classes, *enumeration;
    int (*export_key)(const char *, const char *) = live ? ps2_export : ps2_dos_regedit;
    if (!exists("PLATPS.PRE") || !ps2_reserve(mouse_tmp)) return;
    if (ps2_reserve(enum_tmp)) {
        if (export_key(mouse_tmp, mouse_key) && export_key(enum_tmp, enum_key)) {
            int stale;
            classes = fopen(mouse_tmp, "rb");
            enumeration = fopen(enum_tmp, "rb");
            stale = classes && enumeration && ps2_pre_is_stale(classes, enumeration);
            if (classes) fclose(classes);
            if (enumeration) fclose(enumeration);
            if (stale) del_file("PLATPS.PRE");
        }
        remove(enum_tmp);
    }
    remove(mouse_tmp);
}

#include "ps2import.h"

static void ps2_left_message(void)
{
    printf("  PS/2 mouse: left to its current driver\n");   /* DRAFT */
}

/* Windows' own driver back on the PS/2 mouse devnode that PLAT.VXD took over (pnpin.c):
   in a DOS box the running VxD writes Windows' values back into the registry (V86 API
   function 4 at Appy time). In MS-DOS mode, prepare an import from the backup
   in SYSTEM. */
static int ps2_restore_here(int live, int apply)
{
    const char *reg = "PLATPS.REG", *bak = "PLATPS.BAK";
    const char *backup;
    union REGS r;
    struct SREGS s;
    unsigned long ent = 0;
    unsigned res = 0;
    int have_backup;
    have_backup = present(reg) || present(bak);
    if (live) {
        segread(&s);
        s.es = 0;
        r.x.ax = 0x1684;
        r.x.bx = PLAT_VXD_ID;
        r.x.di = 0;
        int86x(0x2F, &r, &r, &s);
        ent = ((unsigned long)s.es << 16) | r.x.di;
        if (ent) {
            _asm {
                mov ax, PLAT_API_PS2_RESTORE_RULE
                call dword ptr ent
                mov res, ax
            }
        }
        if (ent && res == PLAT_PS2_RESTORE_RULE) {
            unsigned tries = 100, failures = 4;
            if (!apply)
                return 0;
            do {
                _asm {
                    mov ax, 4
                    call dword ptr ent
                    mov res, ax
                }
                if (res != 0xFFFE && (res != 0xFFFD || !--failures)) break;
                delay(50);             /* let the system VM run the Appy callback */
            } while (--tries);
        } else res = 0xFFFF;       /* Older handlers can restore a foreign devnode. */
        switch (ps2_box_result(ent, res, have_backup, force_restore)) {
        case PS2_BOX_LEFT:
        case PS2_BOX_STAND_IN:
        case PS2_BOX_RESTORED:
            if (res == PLAT_PS2_LEFT) ps2_left_message();
            else if (res == PLAT_PS2_STAND_IN) ps2_stand_in_warning();
            else printf("  PS/2 mouse: Windows' own driver restored in the registry\n");
            del_file("PLATPS.PRE");
            del_file(reg);
            del_file(bak);
            return 0;
        case PS2_BOX_NO_RESTORE:
            if (apply) ps2_discard_stale_pre(1);
            return 0;
        case PS2_BOX_FORCE:
            if (!apply) return 0;
            warn("PS/2 registry restore was not confirmed. /FORCE keeps any backups and continues.\n"
                 "  In Device Manager, switch the PS/2 mouse back to the Windows mouse driver%s", "");
            return 0;
        case PS2_BOX_REFUSE:
            break;
        }
    } else if (have_backup) {
        int stand_in, restored, left;
        backup = present(reg) ? reg : bak;
        if (ps2_import_current(backup, &stand_in, &restored, &left, apply)) {
            if (!apply) return 0;
            if (left) ps2_left_message();
            if (stand_in) ps2_stand_in_warning();
            else if (restored)
                printf("  PS/2 mouse: Windows' own driver restored in the registry (REGEDIT %s)\n", backup);
            del_file("PLATPS.PRE");
            del_file(reg);
            del_file(bak);
            return 0;
        }
    } else {
        if (apply) ps2_discard_stale_pre(0);
        return 0;
    }
    if (apply)
        warn("PS/2 registry restore failed after publishing the file changes. "
             "Retry PLATUNIN for this Windows tree. Registry backups were kept%s", "");  /* DRAFT */
    return -1;
}

/* Compare the recorded node with an exact key in the current Enum export. */
static int marker_device_matches(const char *win, const char *device)
{
    const char *file = "PLATPB.$$$";
    char cwd[PMAX], system[PMAX], line[VMAX];
    FILE *fp;
    size_t n;
    int line_status, match = 0;
    if (!*device || join(system, win, "SYSTEM") || !getcwd(cwd, sizeof(cwd)))
        return 0;
    if (!_chdrive(toupper(system[0]) - 'A' + 1) && !chdir(system) && ps2_reserve(file)) {
        int (*export_key)(const char *, const char *) = win9x_box ? ps2_export : ps2_dos_regedit;
        if (export_key(file, "HKEY_LOCAL_MACHINE\\Enum") && (fp = fopen(file, "rt")) != NULL) {
            while ((line_status = ps2_scan_line(fp, line, sizeof(line))) > 0) {
                if (line_status != 1)
                    continue;
                n = strlen(line);
                if (n && line[0] == '[' && line[n - 1] == ']' &&
                    ps2_key_prefix(line + 1, PS2_ENUM_KEY)) {
                    line[n - 1] = 0;
                    if (ps2_key_is(line + sizeof(PS2_ENUM_KEY), device)) {
                        match = 1;
                        break;
                    }
                }
            }
            fclose(fp);
        }
        remove(file);
    }
    if (_chdrive(toupper(cwd[0]) - 'A' + 1) || chdir(cwd))
        return -1;
    return match;
}

static int marker_9x_binding(const char *win, TEXT *sys)
{
    struct owner_marker *marker;
    struct marker_binding *binding;
    char full[PMAX], value[VMAX];
    if (truename(win, full))
        return 0;
    for (marker = markers; marker; marker = marker->next)
        if (!stricmp(marker->root, full))
            break;
    if (!marker)
        return 0;
    binding = &marker->binding;
    if (binding->mouse && ini_find(sys, "boot", "mouse.drv", value) >= 0 &&
        !stricmp(value, binding->mouse))
        return 1;
    if (binding->device && !binding->device_checked) {
        binding->device_matches = marker_device_matches(win, binding->device);
        binding->device_checked = 1;
    }
    return binding->device_matches;
}

static int ps2_restore(const char *win, int apply)
{
    char cwd[PMAX], system[PMAX];
    int result = -1;
    int binding;
    TEXT *sys;
    if (join(system, win, "SYSTEM.INI") || marker_claim(system))
        return 0;
    sys = t_new();
    binding = t_load(sys, system) ? 0 : marker_9x_binding(win, sys);
    t_free(sys);
    if (binding < 0)
        return -1;
    if (binding) {
        if (apply)
            warn("winhid ownership marker keeps the current PS/2 binding in %s", win);  /* DRAFT */
        return 0;
    }
    if (join(system, win, "SYSTEM") || !getcwd(cwd, sizeof(cwd)))
        return -1;
    if (!_chdrive(toupper(system[0]) - 'A' + 1) && !chdir(system))
        result = ps2_restore_here(win9x_box, apply);
    if (_chdrive(toupper(cwd[0]) - 'A' + 1) || chdir(cwd)) return -1;
    return result;
}

static int ps2_ready(const char *win)
{
    return ps2_restore(win, 0);
}

/* 1 if WINUSB, WINDISK or WINAUDIO has its Windows 95/98/ME VxD installed: WIN4G.VXD is
   shared with them and stays for them */
static int win4g_other(const char *win)
{
    static const char *const vxd[] = { "WINUSB.VXD", "WINDISK.VXD", "WINAUDIO.VXD" };
    char f[PMAX];
    int i;
    for (i = 0; i < 3; i++) {
        if (!w9x_path(f, win, 11, vxd[i]) && exists(f))
            return 1;
    }
    return 0;
}

static int w9x_wheel_removed;

static void win_remove(TEXT *t, const char *win)
{
    char val[VMAX], path[PMAX];
    if (!sys_path(path, win, PLAT_WHEEL) && retired_path(path, PLAT_WHEEL) &&
        read_value(t, "windows", "load", val) >= 0) {
        if (remove_wheel_token(val, path, win, &w9x_wheel_removed)) {
            w9x_wheel_removed = 0;
            return;
        }
        if (w9x_wheel_removed)
            ini_set(t, "windows", "load", val);
    }
    if (w9x_wheel_removed) {
        if (read_value(t, "WinWheel", "Lines", val) >= 0 && !strcmp(val, "3"))
            ini_del(t, "WinWheel", "Lines");
        if (read_value(t, "WinWheel", "Invert", val) >= 0 && !strcmp(val, "0"))
            ini_del(t, "WinWheel", "Invert");
    }
}

static void w9x_legacy_mouse_remove(TEXT *t, const char *win)
{
    char cur[VMAX], old[VMAX], desc[VMAX], path[PMAX];

    if (ini_find(t, "boot", "mouse.drv", cur) >= 0 && !stricmp(cur, PLAT_MOUSE)) {
        if (ini_find(t, SAVESEC, "OldMouse", old) < 0)
            strcpy(old, "mouse.drv");
        if (ini_find(t, SAVESEC, "OldMouseDesc", desc) < 0)
            strcpy(desc, "Microsoft, or IBM PS/2");
        if (old[0]) {
            ini_set(t, "boot", "mouse.drv", old);
            printf("  [boot] mouse.drv=%s\n", old);
            if (!sys_path(path, win, old) && !exists(path))
                warn("%s is missing; choose a mouse in Windows Setup", path);
        } else
            ini_del(t, "boot", "mouse.drv");
        if (desc[0])
            ini_set(t, "boot.description", "mouse.drv", desc);
        else
            ini_del(t, "boot.description", "mouse.drv");
    }
    ini_del_sec(t, SAVESEC);
}

static int w9x_mouse_active;

static void w9x_sys_remove(TEXT *t, const char *win)
{
    char old[VMAX], path[PMAX];
    int other, has_line_record;

    vmouse_remove(t, NULL);
    other = win4g_other(win);
    has_line_record = ini_find(t, SAVESEC, "OldWin4G", old) >= 0;
    if (!w9x_path(path, win, 11, W4G) && !marker_claim(path) &&
        win4g_remove_line(has_line_record ? old : NULL, other))
        dev_remove(t, W4G);
    win4g_delete_file = win4g_remove(
        ini_find(t, SAVESEC, "OldWin4GFile", old) < 0 || old[0] != '0', other);
    if (!w9x_path(path, win, 11, PLATV) && !marker_claim(path))
        dev_remove(t, PLATV);
    if (!marker_9x_binding(win, t))
        w9x_legacy_mouse_remove(t, win);
    read_value(t, "boot", "mouse.drv", old);
    w9x_mouse_active = mouse_is(win, old, PLAT_MOUSE) != 0;
}

static int w9x_remove(const struct winst *w)
{
    char f[PMAX];
    int i, n = 0;
    if (join(f, w->dir, "SYSTEM.INI") || marker_claim(f))
        return 0;
    printf("  Remove the PLAT devices in Device Manager first; the files go now.\n");
    if (ini_edit(w->dir, "SYSTEM.INI", w9x_sys_remove, w->dir))
        return -1;
    w9x_wheel_removed = 0;
    if (join(f, w->dir, "WIN.INI") ||
        (!marker_claim(f) && ini_edit(w->dir, "WIN.INI", win_remove, w->dir)))
        return -1;
    ios_cleanup(w->dir);
    for (i = 0; w9xfiles[i].name; i++) {
        struct _DOSERROR error;
        int result;
        if (!stricmp(w9xfiles[i].name, "WIN4G.VXD") && !win4g_delete_file)
            continue;
        if (w9x_path(f, w->dir, w9xfiles[i].where, w9xfiles[i].name))
            return -1;
        if ((!stricmp(w9xfiles[i].name, PLAT_MOUSE) &&
             (!retired_path(f, PLAT_MOUSE) || w9x_mouse_active)) ||
            (!stricmp(w9xfiles[i].name, PLAT_WHEEL) &&
             (!retired_path(f, PLAT_WHEEL) || wheel_referenced(f) || !w9x_wheel_removed)))
            continue;
        if (marker_claim(f))
            continue;
        result = del_file(f);
        if (result == 0) {
            n++;
        } else if (result == -1) {
            dosexterr(&error);
            report_delete_failure(f, win9x_defer_delete(win9x_box, result, error.exterror));
        }
    }
    printf("  %d files deleted\n", n);
    return 0;
}
#endif

/* ---------------------------------------------------------------- main */

static void own_dir(char *out, const char *argv0)
{
    char full[PMAX];
    if (truename(argv0, full)) {
        if (strlen(argv0) >= PMAX) {
            out[0] = 0;
            return;
        }
        strcpy(full, argv0);
    }
    dir_of(out, full);
}

#ifndef UNINST
static void usage(void)
{
    printf("Usage: " INSTEXE " [directory] [/W:windir] [/WINHID:path] [/YES] [/NOWIN]\n"
           "       [/ALL] [/DOS] [/FORCE] [/O options...]\n\n"  /* DRAFT */
           "  directory  where to install (default: the directory of the newest Windows chosen)\n"
           "  /W:windir  only this Windows (default: setup lists the Windows installations\n"
           "             it finds and asks which ones to set up)\n"
           "  /ALL       every supported Windows found, without asking\n"
           "  /WINHID:path  use the win1-3 folder from the winhid release kit\n"
           "  /BOOT:X:      use X: for CONFIG.SYS and the boot ownership marker\n"  /* DRAFT */
           "  /CALLER:RDCHID  record a handoff requested by winhid Setup\n"  /* DRAFT */
           "  /YES          select all Windows found without asking for a kit path\n"
           "  /NOWIN     skip Windows setup\n"
           "  /NOPS2     accepted for compatibility\n"
           "  /DOS       Windows 95/98: also load " SYSFILE " from CONFIG.SYS (DOS sessions)\n"
           "  /FORCE     install even when WINUSB is found\n"
           "  /O ...     everything after /O becomes the " SYSFILE " options,\n"
           "             e.g. " INSTEXE " /O /R:3\n"
           "             (without /O the options of an existing installation are kept)\n");  /* DRAFT */
}

/* record 0001, section 6: the host stands down when WINUSB is there, so the installer
   refuses to install over it without /FORCE. WINUSB is found by its INT 2Fh D4h answer
   BX 3357h, by WINUSB.386 / WINUSB.VXD (device 3D34h or a device= line in [386Enh]),
   or by WINMOUSE.DRV configured as mouse.drv. */
static int winusb_present(void)
{
    union REGS r;
    struct SREGS s;
    int i;

    r.x.ax = WINUSB_MPLEX << 8;             /* AH = D4h, AL = 00h */
    int86(0x2F, &r, &r);
    if (r.h.al == 0xFF && r.x.bx == WINUSB_MX_BX)
        return 1;

    segread(&s);
    s.es = 0;
    r.x.ax = 0x1684;
    r.x.bx = WINUSB_VXD_ID;
    r.x.di = 0;
    int86x(0x2F, &r, &r, &s);
    if (s.es || r.x.di)
        return 1;

    for (i = 0; i < nwins; i++) {
        TEXT *t = t_new();
        char f[PMAX], cur[VMAX];
        if (!join(f, wins[i].dir, "SYSTEM.INI") && t_load(t, f) == 0) {
            if (ini_find(t, "boot", "mouse.drv", cur) >= 0 &&
                !stricmp(base(cur), "winmouse.drv")) {
                t_free(t);
                return 1;
            }
            if (dev_present(t, "winusb.386") || dev_present(t, "winusb.vxd")) {
                t_free(t);
                return 1;
            }
        }
        t_free(t);
    }
    return 0;
}

int main(int argc, char **argv)
{
    int legacy_windows, rdc, needs_386;
    struct w9x_payload payload;
    char src[PMAX], dir[PMAX] = "", win[PMAX] = "", opts[256] = "";
    char from[PMAX], to[PMAX], cfg[PMAX], prior[PMAX], kit[PMAX] = "";
    struct pointer_stage *destination;
    int write_config, keep_pair;
    const char *given_kit = NULL;
    int rdchid = 0;
    int yes = 0;
    int created = 0;
    int i, useropts = 0, nowin = 0, allwin = 0, force = 0, pick;

    bootdrv = boot_drive();
    _harderr(critical_error);
    printf(PKG " setup\n\n");
    for (i = 1; i < argc; i++) {
        char *a = argv[i];
        if (a[0] == '/' || a[0] == '-') {
            if (!strnicmp(a + 1, "BOOT:", 5) && isalpha((unsigned char)a[6]) &&
                (!a[7] || (a[7] == ':' && !a[8]))) {
                bootdrv = toupper(a[6]);
            } else if (!stricmp(a + 1, "O")) {
                for (i++; i < argc; i++) {
                    if (strlen(opts) + strlen(argv[i]) + 2 > sizeof(opts))
                        break;
                    if (opts[0])
                        strcat(opts, " ");
                    strcat(opts, argv[i]);
                }
                useropts = 1;
                break;
            } else if (!strnicmp(a + 1, "W:", 2) && a[3] && strlen(a + 3) < PMAX) {
                strcpy(win, a + 3);
                strip_slash(win);
            } else if (!stricmp(a + 1, "CALLER:RDCHID")) {
                rdchid = 1;
            } else if (!strnicmp(a + 1, "WINHID:", 7)) {
                given_kit = a + 8;
            } else if (!stricmp(a + 1, "YES") || !stricmp(a + 1, "Y") ||
                       !stricmp(a + 1, "UNATTENDED")) {
                yes = 1;
            } else if (!stricmp(a + 1, "NOWIN")) {
                nowin = 1;
            } else if (!stricmp(a + 1, "ALL")) {
                allwin = 1;
            } else if (!stricmp(a + 1, "NOPS2")) {
                /* Accepted for compatibility with old Setup command lines. */
            } else if (!stricmp(a + 1, "DOS")) {
                dosdrv = 1;
            } else if (!stricmp(a + 1, "FORCE")) {
                force = 1;
            } else {
                usage();
                return a[1] == '?' ? 0 : 1;
            }
        } else if (!dir[0] && strlen(a) < PMAX) {
            strcpy(dir, a);
        } else {
            usage();
            return 1;
        }
    }
    if (windows_running()) {
        printf("Please exit Windows (or the task switcher) and run " INSTEXE " from DOS.\n");
        return 2;
    }
    if (argc == 1) {
        /* no arguments: say what comes before the drives are searched */
        printf("Setup searches the drives for Windows installations, lists them and asks which\n"
               "ones to set up; then it changes CONFIG.SYS and the files of those Windows.\n"
               INSTEXE " /? lists the options (/W:windir for one Windows only).\n\n");
        if (!ask_yes("Continue", 1)) {
            printf("Nothing changed.\n");
            return 1;
        }
        printf("\n");
    }
    own_dir(src, argv[0]);
    if (!src[0])
        return 1;
    sprintf(cfg, "%c:\\CONFIG.SYS", bootdrv);
    if (read_pointer_config(cfg, prior))
        goto refused;
    if (!nowin) {
        if (win_select(win, win[0] || allwin || yes))
            return 1;
        if (!nwins && win[0]) {
            printf("No Windows installation supported by " PKG " was found in %s.\n", win);
            return 1;
        }
        if (!nwins) {
            /* plain DOS: the DOS driver alone */
            printf("No Windows installation found: the DOS driver only (/W:<windows directory> adds Windows).\n");
            nowin = 1;
        } else if (!win[0] && !allwin && !yes && !win_choose()) {
            printf("No Windows chosen: the DOS driver only.\n");
            nowin = 1;
        }
    }
    if (!force && winusb_present()) {
        printf("WINUSB is installed: its DOS driver, WINUSB.386 / WINUSB.VXD or WINMOUSE.DRV\n"
               "is present, and the PLAT host and WINUSB would both use the same controllers.\n"
               "Remove WINUSB first, or run " INSTEXE " /FORCE to install anyway.\n");
        return 1;
    }
    read_markers(cfg);
    write_config = !win9x_installed() || dosdrv;
    rdc = pointer_pair(src, 1);
    if (rdc < 0)
        goto refused;
    pick = -1;
    legacy_windows = 0;
    needs_386 = win9x_box;
    for (i = 0; i < nwins; i++) {
        int route;
        if (IS9X(&wins[i])) {
            needs_386 = 1;
            continue;
        }
        if (wins[i].ver < WV_30) {
            legacy_windows = 1;
            continue;
        }
        route = wins[i].pointer_route = probe_pointer_route(&wins[i]);
        if (route < 0)
            goto refused;
        if (route == 1) {
            legacy_windows = 1;
            if (pick < 0 || wins[i].ver > wins[pick].ver)
                pick = i;
        }
    }
    if (!dir[0]) {
        if (pick >= 0 && !needs_386)
            strcpy(dir, wins[pick].dir);
        else
            sprintf(dir, "%c:\\PLATDRV", bootdrv);
    }
    if (truename(dir, to)) {
        printf("Invalid directory: %s\n", dir);
        return 1;
    }
    strcpy(dir, to);
    if (strlen(dir) > 60) {
        printf("Directory name too long: %s\n", dir);
        return 1;
    }
    if (needs_386 && !nowin) {
        int early = 0, nine = 0;
        for (i = 0; i < nwins; i++) {
            early |= !IS9X(&wins[i]);
            nine |= IS9X(&wins[i]);
        }
        if (early && nine) {
            puts("Select early Windows and Windows 9x in separate runs with /W:windir.");  /* DRAFT */
            goto refused;
        }
    }
    if (w9x_preflight(src, !nowin, &payload)) goto refused;
    for (i = 0; i < nwins; i++) {
        size_t n = strlen(wins[i].dir);
        if (!IS9X(&wins[i]) && wins[i].ver >= WV_30 &&
            !strnicmp(dir, wins[i].dir, n) && (!dir[n] || dir[n] == '\\') &&
            wins[i].pointer_route != 1) {
            printf("Choose a package directory outside %s to leave its mouse installation unchanged.\n",
                   wins[i].dir);  /* DRAFT */
            goto refused;
        }
    }
    if (!(destination = owner_stage(dir)) ||
        (!rdc && refuse_downgrade(destination, write_config)))
        goto refused;
    if (rdc && (write_config || destination->device)) {
        pointer_trees(scan_legacy_route);
        if (outside_legacy_route)
            goto refused;
    }
    if ((given_kit || (legacy_windows && rdc)) && pointer_preflight(src, given_kit, yes || allwin, kit))
        goto refused;
    if (marker_claim(cfg))
        goto refused;
    keep_pair = marked_pair(prior) || marked_pair(dir);
    if (keep_pair) {
        const char *pair_dir = *prior ? prior : dir;
        warn("winhid ownership marker keeps the DOS pair and its binding in %s", pair_dir);  /* DRAFT */
        if (legacy_windows && rdc && pointer_pair(pair_dir, 0) != 1)
            goto refused;
        destination = owner_stage(pair_dir);
        if (!destination)
            goto refused;
    }
    if (make_dir(dir, &created)) {
        printf("Cannot create %s\n", dir);
        goto refused;
    }
    for (i = 0; pkgfiles[i].name; i++) {
        const char *name = pkgfiles[i].name;
        if (keep_pair && (!stricmp(name, SYSFILE) || !stricmp(name, "PLATCORE.BIN")))
            continue;
        if (payload.vxd[0] && !stricmp(name, "PLAT.VXD"))
            strcpy(from, payload.vxd);
        else if (payload.inf[0] && !stricmp(name, "PLATDEV.INF"))
            strcpy(from, payload.inf);
        else
            pkg_file(from, src, name);
        if (!exists(from)) {
            if ((!pkgfiles[i].need || (rdc && !needs_386 && !stricmp(name, "PLAT.386"))) && !present(from))
                continue;
            printf("%s cannot be read. Run " INSTEXE " from the package directory.\n", name);  /* DRAFT */
            goto refused;
        }
        if (join(to, dir, name) || plan_copy(from, to))
            goto refused;
    }

    /* Windows ME has no CONFIG.SYS. On 95/98 the DOS driver is optional. */
    if (!keep_pair && !write_config) {
        printf("Windows 95/98/ME: " SYSFILE " not added to CONFIG.SYS (Windows has the Plug and Play driver; /DOS adds it for DOS mode)\n");
    } else if (!keep_pair && cfg_install(cfg, dir, useropts ? opts : NULL))
        goto refused;
    for (i = 0; !nowin && i < nwins; i++)
        if (!IS9X(&wins[i]) && early_windows_plan(&wins[i], src, prior[0] ? prior : dir, rdc ? kit : "", destination, rdchid, rdc))
            goto refused;
    if (write_config && !keep_pair && carry_owners(destination))
        goto refused;
    if (finish_wheels(1) || plan_owners())
        goto refused;
    for (i = 0; !nowin && i < nwins; i++)
        if (IS9X(&wins[i]) && w9x_install(&wins[i], dir, &payload, 1)) {
            printf("  Cannot prepare Windows 9x changes for %s.\n", wins[i].dir);  /* DRAFT */
            goto refused;
        }
    for (i = 0; i < 3; i++)
        image_free(&kit_images[i]);
    printf("Installing to %s\n", dir);
    free_pointer_stages();
    if (plan_publish()) {
        undo_dirs(dir, created);
        return 1;
    }
    for (i = 0; !nowin && i < nwins; i++) {
        printf("%s (%s)\n", wins[i].dir, win_name(&wins[i]));
        if (wins[i].ver == WV_386)
            printf("  Windows/386 (WIN386) suspends the driver while it runs (V86 mode, no VCPI);\n"
                   "  run the real-mode copy (WIN86.COM) for the driver inside Windows.\n");
        if (IS9X(&wins[i]) && w9x_install(&wins[i], dir, &payload, 0))
            return 1;
    }
    flush_disks();
    printf("\n" PKG " is installed%s. %s\n"
           "To remove it, run %s\\" UNINEXE ".\n",
           warnings ? " (see the warnings above)" : "",
           install_hint(win9x_box, nowin),
           dir);
    return 0;
refused:
    finish_wheels(0);
    free_pointer_stages();
    plan_discard();
    undo_dirs(dir, created);
    for (i = 0; i < 3; i++)
        image_free(&kit_images[i]);
    puts("Nothing changed.");
    return 1;
}

#else /* UNINST */

static void usage(void)
{
    printf("Usage: " UNINEXE " [/K] [/W:windir] [/Y] [/REBOOT] [/FORCE]\n\n"
           "  /K         keep the files, change only CONFIG.SYS, SYSTEM.INI and WIN.INI\n"
           "  /W:windir  only this Windows (default: the ones you pick of those found)\n"
           "  /Y         no questions (all Windows found, no confirmation)\n"
           "  /REBOOT    restart the computer when done\n"
           "  /BOOT:X:   use X: for CONFIG.SYS and the boot ownership marker\n"  /* DRAFT */
           "  /FORCE     in a Windows DOS box, continue if PS/2 restore cannot be confirmed\n"
           "             and keep any registry backups\n\n"
           "Before it changes anything it lists what it will change and asks. The files of the\n"
           "package directory it is started from are kept (the driver's files are deleted only\n"
           "in the directory CONFIG.SYS loads the driver from).\n");  /* DRAFT */
}

static int reboot_after;

/* a file Windows 95/98/ME has open (PLATWHL.EXE runs): NUL=<file> in WININIT.INI of the
   Windows the uninstaller runs in deletes it at the next start */
static int del_later(const char *path)
{
    const char *w = getenv("WINDIR");
    return win9x_box && w ? wininit_queue(w, "NUL", path) : -1;
}

static void report_delete_failure(const char *path, int defer)
{
    if (defer && del_later(path) == 0)
        printf("  %s is in use: deleted at the next start of Windows (WININIT.INI)\n", path);
    else
        warn("cannot delete %s", path);
}

static int uninstall(int argc, char **argv)
{
    char dir[PMAX] = "", own[PMAX], win[PMAX] = "", f[PMAX], cfg[PMAX], cfg2[PMAX];
    int i, keep = 0, n = 0, inwin, yes = 0, remaining;
    struct pointer_stage *stage;

    bootdrv = boot_drive();
    _harderr(critical_error);
    printf(PKG " uninstall\n\n");
    for (i = 1; i < argc; i++) {
        char *a = argv[i];
        if ((a[0] == '/' || a[0] == '-') && !strnicmp(a + 1, "BOOT:", 5) &&
            isalpha((unsigned char)a[6]) && (!a[7] || (a[7] == ':' && !a[8])))
            bootdrv = toupper(a[6]);
        else if ((a[0] == '/' || a[0] == '-') && !stricmp(a + 1, "K"))
            keep = 1;
        else if ((a[0] == '/' || a[0] == '-') && !stricmp(a + 1, "REBOOT"))
            reboot_after = 1;
        else if ((a[0] == '/' || a[0] == '-') && !stricmp(a + 1, "Y"))
            yes = 1;
        else if ((a[0] == '/' || a[0] == '-') && !stricmp(a + 1, "FORCE"))
            force_restore = 1;
        else if ((a[0] == '/' || a[0] == '-') && !strnicmp(a + 1, "W:", 2) && a[3] && strlen(a + 3) < PMAX) {
            strcpy(win, a + 3);
            strip_slash(win);
        }
        else {
            usage();
            return (a[1] == '?') ? 0 : 1;
        }
    }
    if (windows_running()) {
        printf("Please exit Windows (or the task switcher) and run " UNINEXE " from DOS.\n");
        return 2;
    }
    sprintf(cfg, "%c:\\CONFIG.SYS", bootdrv);
    if (read_pointer_config(cfg, dir))
        goto refused;
    if (win[0]) {
        win_add(win);
        if (!nwins) {
            report_missing_owner_restore(win);
            printf("No Windows installation in %s\n", win);
            goto refused;
        }
    } else {
        if (win_scan()) goto refused;
        /* more than one: the user picks the ones to clean up */
        if (nwins > 1 && !yes && !win_choose() && !ask_yes("No Windows chosen. Remove the DOS driver only", 0))
            return 1;
    }
    read_markers(cfg);
    if (win9x_box) {
        char running[PMAX];
        const char *active = ps2_running_windows(running);
        for (i = 0; i < nwins; i++) {
            if (win9x_uninstall_allowed(win9x_box, IS9X(&wins[i]), wins[i].dir, active)) continue;
            printf("  %s is not the running Windows installation. Nothing changed.\n"
                   "  Select the running installation or run PLATUNIN from MS-DOS mode.\n",
                   wins[i].dir);
            return 1;
        }
    }
    /* the package's own directory (where this program was started from) is the installation
       source or a backup: its files are deleted only when CONFIG.SYS loads the driver from
       there */
    own_dir(own, argv[0]);
    if (!dir[0]) {
        sprintf(f, "%c:\\PLATDRV", bootdrv);
        if (!join(cfg2, f, SYSFILE) && exists(cfg2) && stricmp(f, own))
            strcpy(dir, f);
    }
    if (dir[0] && !owner_stage(dir))
        goto refused;
    if (stricmp(own, dir)) {
        if (!(stage = owner_stage(own)))
            goto refused;
        if (!dir[0] && stage->owners)
            strcpy(dir, own);
    }
    if (!yes) {
        printf("This removes " PKG " from:\n");
        printf("  %s\n", cfg);
        for (i = 0; i < nwins; i++)
            printf("  %-24s %s\n", wins[i].dir, win_name(&wins[i]));
        if (dir[0] && !keep)
            printf("and deletes its files in %s\n", dir);
        if (stricmp(dir, own))
            printf("The files in %s are kept.\n", own);
        if (!ask_yes("Continue", 0)) {
            printf("Nothing changed.\n");
            return 1;
        }
        printf("\n");
    }
    for (i = 0; i < nwins; i++)
        if (!IS9X(&wins[i]) && early_windows_plan(&wins[i], own, dir, NULL, NULL, 0, 0))
            goto refused;
    remaining = remaining_owners();
    if (finish_wheels(1) || plan_owners() || (!remaining && !marked_pair(dir) && !marker_claim(cfg) && cfg_remove(cfg, dir)))
        goto refused;
    for (i = 0; i < nwins; i++) {
        if (!win9x_restore_ready(IS9X(&wins[i]), wins[i].dir, ps2_ready)) {
            printf("  %s: PS/2 restore is not ready. Check the registry backup and "
                   "see plat9x.md before retrying.\n", wins[i].dir);  /* DRAFT */
            goto refused;
        }
    }
    if (plan_publish()) {
        free_pointer_stages();
        return 1;
    }
    for (i = 0; i < nwins; i++)
        if (IS9X(&wins[i]) && ps2_restore(wins[i].dir, 1)) {
            free_pointer_stages();
            return 1;
        }
    for (i = 0; i < nwins; i++) {
        printf("%s (%s)\n", wins[i].dir, win_name(&wins[i]));
        if (IS9X(&wins[i]) && w9x_remove(&wins[i])) {
            free_pointer_stages();
            return 1;
        }
    }
    inwin = 0;
    for (i = 0; i < nwins; i++)
        if (!stricmp(dir, wins[i].dir))
            inwin = 1;
    if (!remaining && marked_pair(dir))
        warn("winhid ownership marker keeps the DOS pair and its binding in %s", dir);  /* DRAFT */
    if (!remaining && !keep && dir[0] && !marked_pair(dir)) {
        printf("Removing files from %s\n", dir);
        for (i = 0; pkgfiles[i].name; i++) {
            const char *nm = pkgfiles[i].name;
            if (join(f, dir, nm))
                continue;
            if (!stricmp(nm, PLAT_WHEEL) ||
                (!stricmp(nm, PLAT_MOUSE) && present(f) && !retired_path(f, PLAT_MOUSE)) ||
                marker_claim(f) || (inwin && !stricmp(nm, "OEMSETUP.INF")))
                continue;
            switch (del_file(f)) {
            case 0:
                n++;
                break;
            case -1:
                report_delete_failure(f, 1);
                break;
            }
        }
        printf("  %d files deleted\n", n);
        if (!inwin && rmdir(dir) == 0)
            printf("  %s removed\n", dir);
    }
    free_pointer_stages();
    flush_disks();
    if (remaining) {
        puts("Selected Windows changes removed. Shared DOS files and CONFIG.SYS were kept.");  /* DRAFT */
        return 0;
    }
    printf("\n" PKG " is uninstalled%s.\n"
           "It stays in memory until the computer is restarted.\n",
           warnings ? " (see the warnings above)" : "");
    return 0;
refused:
    finish_wheels(0);
    free_pointer_stages();
    plan_discard();
    return 1;
}

/* /REBOOT: the uninstaller closes Windows and would start again with the driver still in
   memory; the computer restarts instead */
int main(int argc, char **argv)
{
    void (__far *reset)(void) = (void (__far *)(void))MK_FP(0xFFFF, 0);
    int r = uninstall(argc, argv);
    if (!reboot_after)
        return r;
    if (r) {
        printf("\nPress a key to return to Windows.\n");
        getch();
        return r;
    }
    printf("\nPress a key to restart the computer.\n");
    getch();
    flush_disks();
    *(unsigned short __far *)MK_FP(0x40, 0x72) = 0x1234;    /* warm start */
    outp(0x64, 0xFE);                                       /* keyboard controller reset */
    reset();
    return 0;
}
#endif
