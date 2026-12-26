/* Read-only DOS extender client. Run in Setup's private scratch directory
 * with the exact delegated lock names supplied by the verified adapter. */
#include <direct.h>
#include <dos.h>
#include <errno.h>
#include <fcntl.h>
#include <i86.h>
#include <io.h>
#include <share.h>
#include <string.h>
#include "s2.h"
#include "winapi.h"
#include "../inc/platid.h"

#pragma pack(push, 1)
typedef struct {
    unsigned long edi, esi, ebp, reserved, ebx, edx, ecx, eax;
    unsigned short flags, es, ds, fs, gs, ip, cs, sp, ss;
} RealRegs;
#pragma pack(pop)

#if defined(S2_PROBE_TEST)
extern void pm_lookup(unsigned, unsigned, SU32 *);
extern void pm_call(const SU32 *, unsigned, SU32 *);
extern int s2_test_int386x(int, union REGS *, union REGS *, struct SREGS *);
extern int s2_test_int386(int, union REGS *, union REGS *);
#define int386x s2_test_int386x
#define int386 s2_test_int386
extern const unsigned char __far *s2_test_resident_bytes(unsigned, unsigned);
extern int s2_test_commit(int);
#define _commit s2_test_commit
extern char *s2_test_getcwd(char *, size_t);
extern int s2_test_open(const char *, int, int);
extern int s2_test_close(int);
#define getcwd s2_test_getcwd
#define _sopen s2_test_open
#define close s2_test_close
extern int s2_test_handle_identity(int, unsigned char *);
extern int s2_test_directory_identity(const char *, unsigned char *);
#define handle_identity s2_test_handle_identity
#define directory_identity s2_test_directory_identity
#else
static void pm_lookup(unsigned, unsigned, SU32 *);
#pragma aux pm_lookup = \
    "push es" \
    "xor edi,edi" \
    "mov es,di" \
    "int 2fh" \
    "mov [esi],edi" \
    "xor eax,eax" \
    "mov ax,es" \
    "mov [esi+4],eax" \
    "pop es" \
    parm [eax] [ebx] [esi] modify [eax ebx ecx edx edi];

static void pm_call(const SU32 *, unsigned, SU32 *);
#pragma aux pm_call = \
    "push edi" \
    "xor ecx,ecx" \
    "call fword ptr [esi]" \
    "pop edi" \
    "mov [edi],eax" \
    "mov [edi+4],ecx" \
    parm [esi] [eax] [edi] modify [eax ebx ecx edx esi];

#endif

static S2LiveStatus lookup(void *ctx, unsigned ax, unsigned id, SU32 *entry)
{
    (void)ctx;
    pm_lookup(ax, id, entry);
    if (!entry[0] && !entry[1])
        return S2_LIVE_ABSENT;
    return entry[1] ? S2_LIVE_PRESENT : S2_LIVE_UNREADABLE;
}

static int call(void *ctx, const SU32 *entry, unsigned ax, SU32 *version, SU32 *caps)
{
    SU32 result[2];
    (void)ctx;
    pm_call(entry, ax, result);
    *version = result[0];
    *caps = result[1];
    return result[0] != 0 && result[0] != 0xffffUL;
}

static int real_vector(RealRegs *real, unsigned vector)
{
    union REGS r;
    struct SREGS seg;

    memset(&r, 0, sizeof(r));
    segread(&seg);
    seg.es = seg.ds;
    r.w.ax = 0x0300;
    r.h.bl = (unsigned char)vector;
    r.x.edi = (unsigned long)real;
    int386x(0x31, &r, &r, &seg);
    return !r.x.cflag;
}

static int real_interrupt(RealRegs *real)
{
    return real_vector(real, 0x2f);
}

#if !defined(S2_PROBE_TEST)
/* Conventional memory for the real-mode file system calls. */
static int dos_buffer(unsigned *segment, unsigned *selector)
{
    union REGS r;

    memset(&r, 0, sizeof(r));
    r.w.ax = 0x0100;
    r.w.bx = 32; /* 512 bytes */
    int386(0x31, &r, &r);
    if (r.x.cflag)
        return 0;
    *segment = r.w.ax;
    *selector = r.w.dx;
    return 1;
}

static void dos_free(unsigned selector)
{
    union REGS r;

    memset(&r, 0, sizeof(r));
    r.w.ax = 0x0101;
    r.w.dx = selector;
    int386(0x31, &r, &r);
}

/* INT 21h with carry preset, so an unsupported long-name call fails. */
static int dos_call(RealRegs *real)
{
    real->flags = 1;
    return real_vector(real, 0x21) && !(real->flags & 1) &&
           (unsigned short)real->eax != 0x7100;
}

/* INT 21h AX=71A6h: volume serial, file index and creation time of the handle. */
static int handle_identity(int fd, unsigned char *out)
{
    unsigned char info[52];
    unsigned segment, selector;
    RealRegs real;
    int ok = 0;

    if (fd < 0 || !dos_buffer(&segment, &selector))
        return 0;
    memset(&real, 0, sizeof(real));
    real.eax = 0x71a6;
    real.ebx = (unsigned)fd;
    real.ds = (unsigned short)segment;
    _fmemset(MK_FP(selector, 0), 0, sizeof(info));
    if (dos_call(&real)) {
        _fmemcpy(info, MK_FP(selector, 0), sizeof(info));
        s2_file_identity(out, s2_get32(info + 28), s2_get32(info + 44), s2_get32(info + 48),
                         s2_get32(info + 4), s2_get32(info + 8));
        ok = 1;
    }
    dos_free(selector);
    return ok;
}

/* INT 21h AX=6900h for the volume serial, then AX=714Eh and AX=71A1h for
 * the creation time and attributes of the exact directory entry. */
static int directory_identity(const char *path, unsigned char *out)
{
    unsigned char data[44], media[6];
    unsigned segment, selector, n = (unsigned)strlen(path);
    unsigned char __far *buffer;
    RealRegs real;
    int ok = 0;

    if (n < 4u || n > 127u || path[1] != ':' || !dos_buffer(&segment, &selector))
        return 0;
    buffer = MK_FP(selector, 0);
    _fmemcpy(buffer, path, n + 1u);
    memset(&real, 0, sizeof(real));
    real.eax = 0x6900;
    real.ebx = (unsigned)((path[0] & ~0x20) - 'A' + 1);
    real.ds = (unsigned short)segment;
    real.edx = 128;
    if (dos_call(&real)) {
        _fmemcpy(media, buffer + 128, sizeof(media));
        memset(&real, 0, sizeof(real));
        real.eax = 0x714e;
        real.ecx = 0x1016; /* Directory required, hidden and system allowed. */
        real.ds = real.es = (unsigned short)segment;
        real.edi = 192;
        if (dos_call(&real)) {
            _fmemcpy(data, buffer + 192, sizeof(data));
            real.ebx = (unsigned short)real.eax;
            real.eax = 0x71a1;
            if (dos_call(&real) && (data[0] & 0x10)) {
                s2_directory_identity(out, s2_get32(media + 2), s2_get32(data + 4),
                                      s2_get32(data + 8), s2_get32(data));
                ok = 1;
            }
        }
    }
    dos_free(selector);
    return ok;
}
#endif

static int resident_block(const RealRegs *real, SU32 *opts, SU32 *opts2)
{
    union REGS r;
    const unsigned char __far *bytes;
    unsigned char head[24], tail[2];
    unsigned offset = (unsigned short)real->edi;

    if (!real->es || offset > 0x10000UL - 2048 ||
        ((SU32)real->es << 4) + offset + 2048 > 0x100000UL)
        return 0;
    memset(&r, 0, sizeof(r));
    r.w.ax = 2; /* DPMI segment-to-descriptor. The host owns this selector. */
    r.w.bx = real->es;
    int386(0x31, &r, &r);
    if (r.x.cflag)
        return 0;
#if defined(S2_PROBE_TEST)
    bytes = s2_test_resident_bytes(r.w.ax, offset);
#else
    bytes = MK_FP(r.w.ax, offset);
#endif
    _fmemcpy(head, bytes, sizeof(head));
    if (s2_get32(head) != WIN_MAGIC || s2_get16(head + 6) != 2048 ||
        !s2_dos_pair_accepted(s2_get16(head + 4), s2_get32(head + 16), NULL))
        return 0;
    _fmemcpy(tail, bytes + 2046, sizeof(tail));
    *opts = s2_get32(head + 20);
    *opts2 = s2_get16(tail);
    return 1;
}

static S2LiveStatus resident(void *ctx, SU32 *opts, SU32 *opts2)
{
    unsigned mux;
    int found = 0;
    RealRegs real;

    (void)ctx;
    for (mux = PLAT_MX_FIRST; mux <= PLAT_MX_LAST; ++mux) {
        memset(&real, 0, sizeof(real));
        real.eax = (unsigned long)mux << 8;
        if (!real_interrupt(&real))
            return S2_LIVE_UNREADABLE;
        if ((real.eax & 0xff) != 0xff || (unsigned short)real.ebx != PLAT_MX_BX ||
            (unsigned short)real.ecx != PLAT_MX_CX)
            continue;
        if (found || !resident_block(&real, opts, opts2))
            return S2_LIVE_UNREADABLE;
        found = 1;
    }
    return found ? S2_LIVE_PRESENT : S2_LIVE_ABSENT;
}

typedef struct {
    int shared, scratch;
    unsigned length;
    S2Reservation held;
    unsigned char reservation[S2_RSV_MAX];
    unsigned char readback[S2_RSV_MAX];
} ProbeFiles;

static int live_equal(SSpan recorded, const unsigned char *live, unsigned n)
{
    return recorded.length == n && !memcmp(recorded.bytes, live, n);
}

static int handle_matches(int fd, SSpan recorded)
{
    unsigned char live[S2_FILE_IDENTITY];

    return fd >= 0 && handle_identity(fd, live) &&
           live_equal(recorded, live, sizeof(live));
}

/* Open by exact name without write sharing and compare the identity and,
 * for a journal pin, the exact contents. */
static int pinned(const char *name, SSpan recorded, SSpan content)
{
    unsigned char bytes[128];
    unsigned at = 0, n;
    int fd, ok;

    errno = 0;
    fd = _sopen(name, O_RDONLY | O_BINARY, SH_DENYWR);
    if (fd < 0)
        return !recorded.length && errno == ENOENT;
    ok = recorded.length && handle_matches(fd, recorded) &&
         (!content.length || filelength(fd) == (long)content.length);
    while (ok && at < content.length) {
        n = content.length - at;
        if (n > sizeof(bytes))
            n = sizeof(bytes);
        ok = read(fd, bytes, n) == (int)n && !memcmp(bytes, content.bytes + at, n);
        at += n;
    }
    return close(fd) ? 0 : ok;
}

/* Verify both S1 slots, including any objects recorded as absent. */
static int journal_current(SSpan journal)
{
    S2JournalPin pins[S2_RSV_JOURNAL];
    char name[128];
    int count = s2_rsv_journal(journal, pins, S2_RSV_JOURNAL), i;

    if (count != S2_RSV_JOURNAL)
        return 0;
    for (i = 0; i < count; ++i) {
        memcpy(name, pins[i].path.bytes, pins[i].path.length);
        name[pins[i].path.length] = 0;
        if (!pinned(name, pins[i].identity, pins[i].content))
            return 0;
    }
    return 1;
}

/* Verify size, nonce and identity on the same open handle used for I/O.
 * The trailer stays in place when the reply payload is published. */
static int slot_matches(int fd, const S2Reservation *r, unsigned slot, unsigned n)
{
    unsigned char live[S2_RSV_NONCE_BYTES];

    return handle_matches(fd, r->identities[slot]) &&
           filelength(fd) == (long)n + sizeof(live) &&
           lseek(fd, (long)n, SEEK_SET) == (long)n &&
           read(fd, live, sizeof(live)) == sizeof(live) &&
           !memcmp(live, r->nonces[slot].bytes, sizeof(live)) &&
           lseek(fd, 0, SEEK_SET) == 0;
}

static int close_file(int fd, int status)
{
    return close(fd) ? SIO_UNREADABLE : status;
}

static int read_reservation(unsigned char *bytes, unsigned *length,
                            S2Reservation *r, int held)
{
    int fd = _sopen("S2PROBE.RSV", O_RDONLY | O_BINARY, SH_DENYRW);
    long size;
    int status = SIO_FOREIGN;

    if (fd < 0)
        return status;
    size = filelength(fd);
    if (size >= (long)S2_RSV_NONCE_BYTES &&
        size <= (long)S2_RSV_MAX + S2_RSV_NONCE_BYTES) {
        *length = (unsigned)(size - S2_RSV_NONCE_BYTES);
        if (read(fd, bytes, *length) == (int)*length &&
            s2_rsv_decode(bytes, *length, r) &&
            (!held || slot_matches(fd, r, 1u, *length)))
            status = SIO_OK;
    }
    return close_file(fd, status);
}

static int reservation(void *opaque, const S2BridgeKey *key, SSpan lock, int held)
{
    ProbeFiles *files = opaque;
    S2Reservation r;
    unsigned char *bytes = held ? files->readback : files->reservation;
    unsigned char live[S2_DIRECTORY_IDENTITY];
    unsigned length;
    char directory[128];
    SSpan cwd;

    if ((held && (files->scratch < 0 || (lock.length && files->shared < 0))) ||
        read_reservation(bytes, &length, &r, held) != SIO_OK ||
        r.key.nonce != key->nonce ||
        r.key.target != key->target || r.key.boot != key->boot ||
        !s2_equal(r.shared_path, lock) || !getcwd(directory, sizeof(directory)))
        return SIO_FOREIGN;
    cwd.bytes = directory;
    cwd.length = (unsigned)strlen(directory);
    if (!s2_equal(cwd, r.scratch) || !directory_identity(directory, live) ||
        !live_equal(r.directory, live, sizeof(live)) ||
        (held && (length != files->length || memcmp(bytes, files->reservation, length) ||
                  (r.shared_path.length && !handle_matches(files->shared, r.shared_identity)) ||
                  !slot_matches(files->scratch, &r, 0u, 0u) || !journal_current(r.journal))))
        return SIO_FOREIGN;
    files->length = length;
    if (held)
        files->held = r;
    return SIO_OK;
}

static int open_shared(void *opaque, SSpan path)
{
    ProbeFiles *files = opaque;
    char name[41];

    memcpy(name, path.bytes, path.length);
    name[path.length] = 0;
    files->shared = _sopen(name, O_RDONLY | O_BINARY, SH_DENYRW);
    return files->shared < 0 ? SIO_UNREADABLE : SIO_OK;
}

static int open_scratch(void *opaque)
{
    ProbeFiles *files = opaque;

    files->scratch = _sopen("S2PROBE.LCK", O_RDONLY | O_BINARY, SH_DENYRW);
    return files->scratch < 0 ? SIO_UNREADABLE : SIO_OK;
}

static int read_child(void *opaque, unsigned file, void *data, unsigned n)
{
    static const char *const names[] = { "S2PROBE.OWN", "S2PROBE.REQ", "S2PROBE.RPL" };
    ProbeFiles *files = opaque;
    int fd = _sopen(names[file], O_RDONLY | O_BINARY, SH_DENYRW);
    int status = SIO_FOREIGN;

    if (fd < 0)
        return SIO_UNREADABLE;
    if (slot_matches(fd, &files->held, file + 2u, n) && read(fd, data, n) == (int)n)
        status = SIO_OK;
    return close_file(fd, status);
}

static int write_reply(void *opaque, const void *data, unsigned n)
{
    ProbeFiles *files = opaque;
    int fd = _sopen("S2PROBE.RPL", O_RDWR | O_BINARY, SH_DENYRW);
    unsigned char readback[S2_BRIDGE_BYTES];
    unsigned i;
    int status = SIO_UNREADABLE;

    if (fd < 0)
        return status;
    /* The handle written is the reserved reply slot. */
    if (!slot_matches(fd, &files->held, 4u, n))
        status = SIO_FOREIGN;
    else if (n == sizeof(readback) && read(fd, readback, n) == (int)n) {
        for (i = 0; i < n && !readback[i]; ++i)
            ;
        if (i == n && lseek(fd, 0, SEEK_SET) == 0 && write(fd, data, n) == (int)n &&
            !_commit(fd) && lseek(fd, 0, SEEK_SET) == 0 &&
            read(fd, readback, n) == (int)n && !memcmp(data, readback, n))
            status = SIO_OK;
    }
    return close_file(fd, status);
}

static int close_scratch(void *opaque)
{
    ProbeFiles *files = opaque;
    return close_file(files->scratch, SIO_OK);
}

static int close_shared(void *opaque)
{
    ProbeFiles *files = opaque;
    return close_file(files->shared, SIO_OK);
}

#if defined(S2_PROBE_TEST)
#define main s2_probe_main
#endif
int main(int argc, char **argv)
{
    static const S2Probe probe = { 0, lookup, call, resident };
    static ProbeFiles files;
    static const S2BridgeChild io = {
        &files, reservation, open_shared, open_scratch, read_child,
        write_reply, close_scratch, close_shared
    };
    SSpan key, lock;

    if (argc != 2 && argc != 3)
        return 1;
    key.bytes = argv[1];
    key.length = (unsigned)strlen(argv[1]);
    lock.bytes = argc == 3 ? argv[2] : "";
    lock.length = (unsigned)strlen(lock.bytes);
    if (argc == 3 && !lock.length)
        return 1;
    files.shared = files.scratch = -1;
    return s2_probe_child(&io, &probe, key, lock) == SIO_OK ? 0 : 1;
}
