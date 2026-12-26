#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#endif
#include "../plat_smb_host.h"

#define CHECK(e) do { if (!(e)) { \
    fprintf(stderr, "line %d: %s\n", __LINE__, #e); exit(1); } } while (0)
#define BDF 0x123
#define BASE 0x500
#define START 0x40
#define BLOCK 0x14
#define LAST 0x20

static SMB_OWNER_GRANT grant;
static PLAT_SMB_HOST host;
static PLAT_SMB_WINDOW win;
static plat_smb_us clock_us, launch, service, ready_at, interval, max_low, counter_stop, kill_at;
static unsigned polls_at_start, held_delays, foreign_release_at, section_kills, sections, refuse_enter;
static int in_section, freeze_after_start, inuse_ours, mode_under_inuse, decode_after_release;
static unsigned accesses, writes, aux, late, bytes, polls, delays, starts;
static unsigned kill, count, index_pairs, last_at, terminal_reads, maps;
static unsigned trigger, read_limit, nack, ready_calls;
static int enabled, context, revoked, locked, frozen, paced, running;
static int model, reading, stuck, finish, deny_alloc, closing, ignore_config;
static int missing_terminal, late_after_first, extra_byte;
static unsigned ack_cost, access_cost, gate_cost, release_count, finishes, allocations;
static unsigned identity_cost, order, mode_order, release_order, decode_order;
static plat_smb_us foreign_since, foreign_until, foreign_acquired;
static int ignore_aux;
static int fail_release, drain_entered, drain_result, drain_done, withdraw_during_drain;
#ifdef _WIN32
static CRITICAL_SECTION gate;
#else
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
#endif
static plat_u8 source, retained, cmd, status, last_width;
static plat_u8 config[256], regs[SMB_OWNER_KINDS][256];
static plat_u16 write_offsets[512];
static plat_u8 write_values[512];

/* The owner is valid only while owner_valid is set, so a thread never
   mistakes a stale owner for itself. */
#ifdef _WIN32
static volatile DWORD gate_owner;
static DWORD self(void) { return GetCurrentThreadId(); }
#else
static pthread_t gate_owner;
static pthread_t self(void) { return pthread_self(); }
#endif
static volatile int owner_valid;

static int gate_mine(void)
{
    if (!owner_valid) return 0;
#ifdef _WIN32
    return gate_owner == self();
#else
    return pthread_equal(gate_owner, self());
#endif
}

static void lock(void)
{
    CHECK(!in_section || !gate_mine());
#ifdef _WIN32
    EnterCriticalSection(&gate);
#else
    CHECK(!pthread_mutex_lock(&gate));
#endif
    CHECK(!locked);
    gate_owner = self();
    owner_valid = 1;
    locked = 1;
    clock_us += gate_cost;
}

static void unlock(void)
{
    CHECK(locked && !in_section);
    owner_valid = 0;
    locked = 0;
#ifdef _WIN32
    LeaveCriticalSection(&gate);
#else
    CHECK(!pthread_mutex_unlock(&gate));
#endif
}

static void yield_thread(void)
{
#ifdef _WIN32
    Sleep(1);
#else
    sched_yield();
#endif
}

#ifdef _WIN32
static DWORD WINAPI handback_thread(void *arg)
#else
static void *handback_thread(void *arg)
#endif
{
    int result;
    (void)arg;
    result = PlatSmbHandBack(host);
    lock();
    drain_result = result;
    drain_done = 1;
    drain_entered = 1;
    unlock();
    return 0;
}

static void start_handback(void)
{
#ifdef _WIN32
    HANDLE thread = CreateThread(NULL, 0, handback_thread, NULL, 0, NULL);
    CHECK(thread && CloseHandle(thread));
#else
    pthread_t thread;
    CHECK(!pthread_create(&thread, NULL, handback_thread, NULL));
    CHECK(!pthread_detach(thread));
#endif
}

static void wait_for(int *flag)
{
    int ready_flag;
    do {
        lock();
        ready_flag = *flag;
        unlock();
        if (!ready_flag) yield_thread();
    } while (!ready_flag);
}
static int in_context(void) { CHECK(!in_section); return context; }

static int claim(plat_u32 bdf, plat_u8 from, SMB_OWNER_GRANT *result)
{
    CHECK(locked && !in_section);
    if (!enabled || revoked) return PLAT_SMB_NOT_READY;
    if (bdf != grant.Bdf || from != source || !source || retained)
        return PLAT_SMB_DENIED;
    *result = grant;
    return PLAT_SMB_OK;
}

static int current(const SMB_OWNER_GRANT *g)
{
    CHECK(locked && !in_section && g->Bdf == BDF);
    clock_us += identity_cost;
    return revoked || !enabled || g->Generation != grant.Generation
        ? PLAT_SMB_NOT_READY : PLAT_SMB_OK;
}

static void access(void)
{
    CHECK(locked);
    ++accesses;
    if (revoked) ++late;
}

static int pci_read(plat_u32 bdf, plat_u16 off, plat_u8 width, plat_u32 *v)
{
    unsigned i;
    CHECK(bdf == BDF && off + width <= sizeof(config) && !in_section);
    access();
    *v = 0;
    for (i = 0; i < width; ++i)
        *v |= (plat_u32)config[off + i] << (i * 8);
    return PLAT_SMB_OK;
}

static int pci_write(plat_u32 bdf, plat_u16 off, plat_u8 width, plat_u32 v)
{
    unsigned i;
    CHECK(bdf == BDF && off + width <= sizeof(config) && !in_section);
    access();
    last_width = width;
    if (off == 0x40) {
        mode_under_inuse = inuse_ours;
        mode_order = ++order;
    }
    if (off == 4) {
        decode_after_release = !inuse_ours;
        decode_order = ++order;
    }
    if (!ignore_config)
        for (i = 0; i < width; ++i)
            config[off + i] = (plat_u8)(v >> (i * 8));
    return PLAT_SMB_OK;
}

static int map(const SMB_OWNER_GRANT *g, plat_u8 kind, void **mapped)
{
    CHECK(locked && !in_section && g->Range[kind].Extent);
    ++maps;
    *mapped = regs[kind];
    return PLAT_SMB_OK;
}

static int unmap(void *mapped)
{
    CHECK(locked && !in_section && mapped && maps);
    --maps;
    return PLAT_SMB_OK;
}

static int model_read(void *mapped, plat_u16 off, plat_u8 *v)
{
    plat_u8 *r = mapped;
    access();
    if (r == regs[PLAT_SMB_PM_INDEXED] || r == regs[PLAT_SMB_IMC])
        ++index_pairs;
    if (r != regs[PLAT_SMB_IO] && r != regs[PLAT_SMB_MMIO]) {
        *v = r[off];
        return PLAT_SMB_OK;
    }
    clock_us += access_cost;
    if (!(config[4] & (r == regs[PLAT_SMB_IO] ? 1 : 2))) {
        *v = 0xff; /* decode off: nothing answers */
        return PLAT_SMB_OK;
    }
    if (off == 0 && grant.Profile == SMB_OWNER_I801) {
        *v = r[off];
        if (identity_cost && (r[off] & 0x40) && !inuse_ours) {
            foreign_until = clock_us;
        }
        if (!(r[off] & 0x40)) {
            inuse_ours = 1;
            if (foreign_since) foreign_acquired = clock_us;
        }
        r[off] |= 0x40;
    } else {
        *v = r[off];
    }
    if (off == 13) ++aux;
    if (!model) return PLAT_SMB_OK;
    if (off == 0) {
        ++polls;
        *v = (plat_u8)(status | (*v & 0x40));
        if (running && bytes == count) ++terminal_reads;
        if (!running || stuck || clock_us < ready_at) return PLAT_SMB_OK;
        if (nack) *v = (plat_u8)(4 | (*v & 0x40));
        else if (bytes >= count)
            *v = (plat_u8)((extra_byte == 2 ? 0x82 : extra_byte ? 0x81 :
                            missing_terminal ? 1 : 2) | (*v & 0x40));
        else if (bytes < read_limit) *v = (plat_u8)(0x81 | (*v & 0x40));
    } else if (off == 5 && reading) {
        *v = (plat_u8)count;
    } else if (off == 7 && running) {
        if (count == 1) CHECK(cmd & LAST);
        *v = (plat_u8)(0xa0 + bytes);
    }
    return PLAT_SMB_OK;
}

static int read8(void *mapped, plat_u16 off, plat_u8 *v)
{
    CHECK(!in_section);
    return model_read(mapped, off, v);
}

static plat_u8 section_read(void *mapped, plat_u16 off)
{
    plat_u8 v = 0;
    CHECK(in_section && gate_mine());
    CHECK(mapped == regs[PLAT_SMB_IO] || mapped == regs[PLAT_SMB_MMIO]);
    CHECK(model_read(mapped, off, &v) == PLAT_SMB_OK);
    return v;
}

/* Clock-low exposure: time since the controller finished a byte and
   started to hold SMBCLK low waiting for software. */
static void exposure(void)
{
    if (running && clock_us >= ready_at && clock_us - ready_at > max_low)
        max_low = clock_us - ready_at;
}

static int model_write(void *mapped, plat_u16 off, plat_u8 v)
{
    plat_u8 *r = mapped;
    access();
    if (writes < sizeof(write_values)) {
        write_offsets[writes] = off;
        write_values[writes] = v;
    }
    ++writes;
    if ((r == regs[PLAT_SMB_IO] || r == regs[PLAT_SMB_MMIO]) &&
        !(config[4] & (r == regs[PLAT_SMB_IO] ? 1 : 2)))
        return PLAT_SMB_OK; /* decode off: the write goes nowhere */
    if ((off != 0 || (r != regs[PLAT_SMB_IO] && r != regs[PLAT_SMB_MMIO])) &&
        !(off == 13 && ignore_aux))
        r[off] = v;
    if (r == regs[PLAT_SMB_PM_INDEXED] || r == regs[PLAT_SMB_IMC])
        ++index_pairs;
    if (r != regs[PLAT_SMB_IO] && r != regs[PLAT_SMB_MMIO])
        return PLAT_SMB_OK;
    clock_us += access_cost;
    if (off == 0 && (v & 0x40)) {
        ++release_count;
        release_order = ++order;
        inuse_ours = 0;
        r[0] &= (plat_u8)~0x40;
        if (fail_release) {
            /* The write reached hardware and a peer took the semaphore. */
            r[0] |= 0x40;
            fail_release = 0;
            return PLAT_SMB_ERR;
        }
    }
    if (off == 13) ++aux;
    if (off == 2 && (v & START)) {
        ++starts;
        if (in_section) CHECK(!(r[13] & 2));
        launch = clock_us;
        counter_stop = clock_us;
        polls_at_start = polls;
        if (!model) r[0] = (plat_u8)(2 | (r[0] & 0x40));
        if (model) {
            running = 1;
            status = 1;
            ready_at = clock_us + interval;
        }
    }
    if (!model) return PLAT_SMB_OK;
    if (off == 4) reading = v & 1;
    if (off == 2) {
        cmd = v;
        if (v == 2) {
            exposure();
            kill_at = clock_us;
            ++kill;
            if (in_section) ++section_kills;
            if (stuck != 2) {
                running = 0;
                status = 0x10;
            }
        }
    }
    if (off == 0 && (v & 0x80) && running && bytes < count) {
        exposure();
        if (!ack_cost) CHECK(clock_us - (bytes ? service : launch) <= 20000);
        clock_us += ack_cost;
        service = clock_us;
        if ((cmd & LAST) && !last_at) last_at = bytes + 1;
        ++bytes;
        ready_at = clock_us + (late_after_first ? 21000U :
                              ack_cost && bytes == count ? 0 : interval);
    }
    if (off == 0 && (v & 2)) {
        if (bytes == count) running = 0;
        status = 0;
    }
    return PLAT_SMB_OK;
}

static int write8(void *mapped, plat_u16 off, plat_u8 v)
{
    CHECK(!in_section);
    return model_write(mapped, off, v);
}

static void section_write(void *mapped, plat_u16 off, plat_u8 v)
{
    CHECK(in_section && gate_mine());
    CHECK(mapped == regs[PLAT_SMB_IO] || mapped == regs[PLAT_SMB_MMIO]);
    CHECK(model_write(mapped, off, v) == PLAT_SMB_OK);
}

/* freeze_after_start: the counter stops at START while the bus runs on. */
static plat_smb_us now(void)
{
    return freeze_after_start && starts ? counter_stop : clock_us;
}

static void delay(plat_u16 us)
{
    int race = 0;
    CHECK(us <= 100);
    if (gate_mine()) {
        /* A bounded stall inside the gate or the deadline section. */
        CHECK(us);
        ++held_delays;
        if (identity_cost && held_delays == 1) foreign_since = clock_us - identity_cost;
        if (!frozen) clock_us += us;
        if (held_delays == foreign_release_at) regs[PLAT_SMB_IO][0] &= (plat_u8)~0x40;
        return;
    }
    lock();
    clock_us -= gate_cost; /* The fake charges the adapter for reacquisition. */
    if (!us) {
        CHECK(closing);
        if (withdraw_during_drain) revoked = 1;
        drain_entered = 1;
        unlock();
        yield_thread();
        return;
    }
    ++delays;
    if (!frozen) clock_us += us;
    if (delays == trigger) {
        if (closing) race = 1;
        else revoked = 1;
    }
    unlock();
    if (race) {
        start_handback();
        wait_for(&drain_entered);
    }
}

static int ready(const SMB_OWNER_GRANT *g)
{
    CHECK(locked && !in_section && g->Bdf == BDF);
    ++ready_calls;
    if (trigger == 99999 && ready_calls == 2) revoked = 1;
    if (trigger == 99998) {
        /* The owner can withdraw scheduling admission before START. */
        return 0;
    }
    return paced;
}

static void *allocate(plat_u32 size)
{
    if (deny_alloc) return NULL;
    ++allocations;
    return malloc(size);
}

static void deallocate(void *p)
{
    CHECK(allocations);
    --allocations;
    free(p);
}

static int enter(plat_u32 *saved)
{
    CHECK(gate_mine() && !in_section);
    if (refuse_enter) return 0;
    in_section = 1;
    ++sections;
    *saved = 0x1234;
    return 1;
}

static void leave(plat_u32 saved)
{
    CHECK(in_section && saved == 0x1234);
    in_section = 0;
}

static int handoff(const SMB_OWNER_GRANT *g)
{
    CHECK(locked && !in_section && g->Range[PLAT_SMB_IO].Base == BASE);
    ++finishes;
    return finish;
}

static void retain(const SMB_OWNER_GRANT *g, plat_u8 reason)
{
    CHECK(locked && !in_section && g->Bdf == BDF && g->Range[PLAT_SMB_IO].Base == BASE);
    retained |= reason;
}

const PLAT_SMB_OWNER_HOOKS PlatSmbOwner = {
    lock, unlock, in_context, claim, current, pci_read, pci_write,
    map, unmap, read8, write8, now, delay, ready, enter, leave, section_read, section_write,
    allocate, deallocate, handoff, retain, 0
};

static void reset(plat_u32 id, plat_u8 profile)
{
    unsigned i;
    CHECK(!maps && !locked && !allocations);
    ack_cost = access_cost = gate_cost = release_count = finishes = 0;
    identity_cost = order = mode_order = release_order = decode_order = 0;
    foreign_since = foreign_until = foreign_acquired = 0;
    ignore_aux = 0;
    fail_release = drain_entered = drain_done = withdraw_during_drain = 0;
    drain_result = 1;
    memset(&grant, 0, sizeof(grant));
    memset(config, 0, sizeof(config));
    memset(regs, 0, sizeof(regs));
    grant.Bdf = BDF;
    grant.Generation = 1;
    grant.PciId = id;
    grant.Profile = profile;
    grant.ConfigExtent = 256;
    grant.DecodeMask = 1;
    grant.ModeMask = (plat_u8)(profile == SMB_OWNER_I801 ? 5 : 0);
    grant.Range[PLAT_SMB_IO].Base = BASE;
    grant.Range[PLAT_SMB_IO].Extent = 32;
    grant.Range[PLAT_SMB_MMIO].Base = 0xfed80000UL;
    grant.Range[PLAT_SMB_MMIO].Extent = 32;
    grant.Range[PLAT_SMB_PM_INDEXED].Base = 0xcd6;
    grant.Range[PLAT_SMB_PM_INDEXED].Extent = 256;
    grant.Range[PLAT_SMB_PM_MMIO].Base = 0xfed80300UL;
    grant.Range[PLAT_SMB_PM_MMIO].Extent = 8;
    grant.Range[PLAT_SMB_IMC].Base = 0x3e;
    grant.Range[PLAT_SMB_IMC].Extent = 256;
    for (i = 0; i < 4; ++i) config[i] = (plat_u8)(id >> (8 * i));
    config[0x20] = 1;
    config[0x21] = 5;
    config[4] = 1;
    config[0x40] = 1;
    source = PLAT_SMB_CLAIM_LEGACY;
    enabled = context = paced = 1;
    revoked = frozen = model = running = reading = stuck = closing = 0;
    finish = deny_alloc = ignore_config = missing_terminal = late_after_first = 0;
    extra_byte = 0;
    ready_calls = 0;
    max_low = counter_stop = 0;
    held_delays = foreign_release_at = section_kills = sections = refuse_enter = 0;
    in_section = freeze_after_start = inuse_ours = mode_under_inuse = decode_after_release = 0;
    accesses = writes = aux = late = bytes = polls = delays = starts = 0;
    kill = count = index_pairs = last_at = terminal_reads = trigger = nack = 0;
    read_limit = 32;
    retained = cmd = status = last_width = 0;
    clock_us = launch = service = ready_at = 0;
    interval = 30;
}

static void open_window(void)
{
    CHECK(PlatSmbOpenHost(BDF, source, &host) == PLAT_SMB_OK);
    CHECK(PlatSmbClaimWindow(host, BDF, PLAT_SMB_IO, BASE, 32, &win)
          == PLAT_SMB_OK);
}

static void lifetime(void)
{
    PLAT_SMB_HOST token;
    PLAT_SMB_WINDOW w;
    plat_u32 v;
    plat_u8 b;
    unsigned family, before;
    for (family = 1; family <= 3; ++family) {
        reset(0x24c38086UL, SMB_OWNER_I801);
        source = (plat_u8)family;
        enabled = 0;
        CHECK(PlatSmbOpenHost(BDF, source, &host) == PLAT_SMB_NOT_READY);
        enabled = 1;
        source = 0;
        CHECK(PlatSmbOpenHost(BDF, (plat_u8)family, &host) == PLAT_SMB_DENIED);
        source = (plat_u8)family;
        CHECK(PlatSmbOpenHost(BDF, (plat_u8)(family % 3 + 1), &host)
              == PLAT_SMB_DENIED);
        CHECK(PlatSmbOpenHost(BDF, 0, &host) == PLAT_SMB_INVALID);
        CHECK(PlatSmbOpenHost(BDF + 1, source, &host) == PLAT_SMB_DENIED);
        context = 0;
        CHECK(PlatSmbOpenHost(BDF, source, &host) == PLAT_SMB_DENIED);
        CHECK(!host && !accesses);
        context = 1;
        revoked = 1;
        CHECK(PlatSmbOpenHost(BDF, source, &host) == PLAT_SMB_NOT_READY);
        revoked = 0;
        deny_alloc = 1;
        CHECK(PlatSmbOpenHost(BDF, source, &host) == PLAT_SMB_NO_MEMORY);
        deny_alloc = 0;
        open_window();
        CHECK(PlatSmbOpenHost(BDF, source, &token) == PLAT_SMB_BUSY && !token);
        CHECK(PlatSmbEnumerate(host, 0, &v) == 0 && v == BDF);
        CHECK(PlatSmbEnumerate(host, 1, &v) == PLAT_SMB_NO_TARGET && !v);
        CHECK(PlatSmbProbeI801(host, BDF, &v, &b) == 0 && v == BASE && b);
        CHECK(PlatSmbPciRead(host, BDF, 0, 4, &v) == 0 && v == grant.PciId);
        CHECK(PlatSmbPciRead(host, BDF, 2, 2, &v) == 0 && v == 0x24c3);
        CHECK(PlatSmbPciRead(host, BDF, 1, 1, &v) == 0 && v == 0x80);
        before = accesses;
        CHECK(PlatSmbPciRead(host, BDF, 1, 2, &v) == PLAT_SMB_INVALID && !v);
        CHECK(PlatSmbPciRead(host, BDF, 0, 3, &v) == PLAT_SMB_INVALID);
        CHECK(PlatSmbPciRead(host, BDF, 256, 1, &v) == PLAT_SMB_INVALID);
        CHECK(PlatSmbPciRead(host, BDF + 1, 0, 4, &v) == PLAT_SMB_DENIED);
        CHECK(PlatSmbPciWrite(host, BDF, 0x20, 4, 0x601) == PLAT_SMB_DENIED);
        CHECK(PlatSmbPciWrite(host, BDF, 4, 4, 1) == PLAT_SMB_DENIED);
        CHECK(accesses == before);
        CHECK(PlatSmbPciWrite(host, BDF, 4, 2, 5) == PLAT_SMB_DENIED);
        CHECK(PlatSmbClaimWindow(host, BDF, PLAT_SMB_IO, BASE + 32, 32, &w)
              == PLAT_SMB_DENIED && !w);
        CHECK(PlatSmbPciWrite(host, BDF, 0x40, 1, 0) == 0);
        CHECK(PlatSmbWrite8(win, 2, 0x44) == PLAT_SMB_DENIED && !starts);
        CHECK(PlatSmbRestorePciDecode(host, BDF) == 0 && config[0x40] == 1);
        config[5] = 2;
        CHECK(PlatSmbPciWrite(host, BDF, 4, 1, 0) == 0 && config[5] == 2);
        CHECK(last_width == 1);
        CHECK(PlatSmbRestorePciDecode(host, BDF) == 0 && config[4] == 1);
        context = 0;
        CHECK(PlatSmbHandBack(host) == PLAT_SMB_DENIED);
        context = 1;
        CHECK(PlatSmbReleaseWindow(win) == 0);
        CHECK(PlatSmbClaimWindow(host, BDF, PLAT_SMB_IO, BASE, 32, &w) == 0);
        CHECK(w != win && PlatSmbWrite8(win, 2, 0x44) == PLAT_SMB_NOT_READY);
        token = host;
        CHECK(PlatSmbHandBack(host) == 0 && !maps);
        before = accesses;
        CHECK(PlatSmbRead8(w, 0, &b) == PLAT_SMB_NOT_READY);
        CHECK(PlatSmbHandBack(token) == PLAT_SMB_NOT_READY);
        CHECK(accesses == before);
        open_window();
        CHECK(host != token);
        revoked = 1;
        before = accesses;
        CHECK(PlatSmbWrite8(win, 2, 0x44) == PLAT_SMB_NOT_READY);
        CHECK(PlatSmbHandBack(host) == PLAT_SMB_NOT_READY);
        CHECK(accesses == before && !late && !maps && (retained & SMB_RETAIN_LOST));
    }
    reset(0x24c38086UL, SMB_OWNER_I801);
    open_window();
    CHECK(PlatSmbPciWrite(host, BDF, 4, 2, 0) == 0 && last_width == 2);
    ignore_config = 1;
    CHECK(PlatSmbHandBack(host) == PLAT_SMB_ERR && !maps);
    CHECK(retained & SMB_RETAIN_RESTORE);
    CHECK(PlatSmbOpenHost(BDF, source, &token) == PLAT_SMB_DENIED);
    reset(0x24c38086UL, SMB_OWNER_I801);
    config[0] = config[1] = config[2] = config[3] = 0xff;
    CHECK(PlatSmbOpenHost(BDF, source, &token) == PLAT_SMB_NO_TARGET && !token);
    reset(0x24c38086UL, SMB_OWNER_I801);
    open_window();
    CHECK(PlatSmbWrite8(win, 2, 0x44) == 0);
    regs[PLAT_SMB_IO][0] = 1;
    CHECK(PlatSmbHandBack(host) == PLAT_SMB_BUSY && (retained & SMB_RETAIN_BUSY));
    before = accesses;
    CHECK(PlatSmbRead8(win, 0, &b) == PLAT_SMB_NOT_READY && accesses == before);
    reset(0x24c38086UL, SMB_OWNER_I801);
    open_window();
    regs[PLAT_SMB_IO][0] = 0x40;
    CHECK(PlatSmbWrite8(win, 13, 2) == PLAT_SMB_BUSY && !aux && !writes);
    CHECK(PlatSmbHandBack(host) == 0);
}

static void start_matrix(void)
{
    static const plat_u32 ids[] = {0x24c38086UL, 0x24138086UL, 0x24238086UL,
        0x24438086UL, 0x24838086UL, 0x71138086UL, 0x780b1022UL, 0x790b1022UL,
        0x43851002UL, 0x790b1d94UL};
    static const plat_u8 protocols[] = {BLOCK, 0x18, 0x1c, 4, 8, 0};
    unsigned i, mode, p, bits, offset, before;
    int result;
    plat_u8 v, profile, value;
    for (i = 0; i < sizeof(ids) / sizeof(ids[0]); ++i)
        for (mode = 0; mode < 3; ++mode) {
            profile = (plat_u8)(i < 5 ? SMB_OWNER_I801 :
                                i == 5 ? SMB_OWNER_PIIX4 : SMB_OWNER_FCH);
            reset(ids[i], profile);
            open_window();
            if (i >= 5 || (!i && mode != 0))
                CHECK(PlatSmbWrite8(win, 13, mode == 2 ? 2 : 0) == 0);
            if (i > 0 && i < 5) {
                CHECK(PlatSmbRead8(win, 13, &v) == PLAT_SMB_UNSUPPORTED);
                CHECK(PlatSmbWrite8(win, 13, 2) == PLAT_SMB_UNSUPPORTED);
                CHECK(!aux);
            }
            for (p = 0; p < sizeof(protocols); ++p)
                for (bits = 0; bits < 4; ++bits)
                    for (offset = 2; offset < 4; ++offset) {
                        value = (plat_u8)(protocols[p] | (bits << 5));
                        result = 0;
                        if (offset == 2 && (value & START)) {
                            if (p == 1 || p == 2) result = PLAT_SMB_UNSUPPORTED;
                            if (p == 0 && i < 5 && (i || mode != 2))
                                result = PLAT_SMB_DENIED;
                        }
                        before = writes;
                        CHECK(PlatSmbWrite8(win, (plat_u16)offset, value) == result);
                        CHECK(writes == before + (result == 0));
                    }
            CHECK(PlatSmbHandBack(host) == 0);
            if (i > 0 && i < 5) CHECK(!aux);
        }
}

static void apertures(void)
{
    PLAT_SMB_WINDOW pm, imc, other;
    plat_u8 v;
    reset(0x790b1022UL, SMB_OWNER_FCH);
    open_window();
    CHECK(PlatSmbClaimPm(host, BDF, PLAT_SMB_PM_INDEXED, &pm) == 0);
    CHECK(PlatSmbClaimPm(host, BDF, PLAT_SMB_PM_MMIO, &other) == 0);
    CHECK(PlatSmbClaimImc(host, BDF, &imc) == 0);
    CHECK(PlatSmbPmWrite8(pm, 0xff, 0x55) == 0);
    CHECK(PlatSmbPmRead8(pm, 0xff, &v) == 0 && v == 0x55 && index_pairs == 2);
    CHECK(PlatSmbRead8(pm, 0, &v) == PLAT_SMB_DENIED);
    CHECK(PlatSmbPmRead8(other, 8, &v) == PLAT_SMB_INVALID);
    CHECK(PlatSmbPmWrite8(other, 4, 0xaa) == 0);
    CHECK(PlatSmbPmRead8(other, 4, &v) == 0 && v == 0xaa);
    CHECK(PlatSmbImcWrite8(imc, 0x82, 0) == 0);
    CHECK(PlatSmbImcWrite8(imc, 0x83, 0xb4) == 0);
    CHECK(PlatSmbImcWrite8(imc, 0x80, 0x96) == 0);
    CHECK(PlatSmbHandBack(host) == PLAT_SMB_BUSY && (retained & SMB_RETAIN_IMC));
    reset(0x790b1022UL, SMB_OWNER_FCH);
    config[4] = 2;
    CHECK(PlatSmbOpenHost(BDF, source, &host) == 0);
    CHECK(PlatSmbClaimWindow(host, BDF, PLAT_SMB_MMIO, 0xfed80000UL, 32, &win) == 0);
    CHECK(PlatSmbWrite8(win, 2, BLOCK | START) == 0);
    CHECK(PlatSmbClaimImc(host, BDF, &imc) == 0);
    CHECK(PlatSmbImcWrite8(imc, 0x82, 0) == 0);
    CHECK(PlatSmbImcWrite8(imc, 0x83, 0xb4) == 0);
    CHECK(PlatSmbImcWrite8(imc, 0x80, 0x96) == 0);
    regs[PLAT_SMB_IMC][0x82] = 0xfa;
    CHECK(PlatSmbImcRead8(imc, 0x82, &v) == 0 && v == 0xfa);
    CHECK(PlatSmbImcWrite8(imc, 0x82, 0) == 0);
    CHECK(PlatSmbImcWrite8(imc, 0x83, 0xb5) == 0);
    CHECK(PlatSmbImcWrite8(imc, 0x80, 0x96) == 0);
    regs[PLAT_SMB_IMC][0x82] = 0xfa;
    CHECK(PlatSmbImcRead8(imc, 0x82, &v) == 0 && v == 0xfa);
    CHECK(PlatSmbHandBack(host) == 0 && !retained);
}

static void prepare(unsigned n)
{
    reset(0x24438086UL, SMB_OWNER_I801);
    open_window();
    count = n;
    model = 1;
}

static int block(plat_u8 *buffer, plat_u8 *wire, plat_u8 *used)
{
    return PlatSmbPacedBlock(win, 0x2c, 5, NULL, 0, buffer, 3, wire, used);
}

static void paced_tests(void)
{
    plat_u8 buf[5], wire, used, value;
    unsigned before;
    memset(buf, 0x5a, sizeof(buf));
    prepare(8);
    CHECK(block(buf + 1, &wire, &used) == 0);
    CHECK(wire == 8 && used == 3 && bytes == 8 && terminal_reads && last_at == 7);
    CHECK(buf[0] == 0x5a && buf[1] == 0xa0 && buf[3] == 0xa2 && buf[4] == 0x5a);
    CHECK(service - launch == 8 * interval && !aux);
    CHECK(sections == 1 && !in_section && max_low <= 10);
    CHECK(PlatSmbHandBack(host) == 0);
    prepare(1);
    CHECK(block(buf, &wire, &used) == 0);
    CHECK(wire == 1 && used == 1 && last_at == 1 && terminal_reads);
    CHECK(PlatSmbHandBack(host) == 0);
    prepare(3);
    CHECK(PlatSmbPacedBlock(win, 0x2c, 7, buf, 3, NULL, 0, &wire, &used) == 0);
    CHECK(wire == 3 && !used && bytes == 3 && !last_at);
    CHECK(PlatSmbHandBack(host) == 0);
    prepare(1);
    context = 0;
    CHECK(block(buf, &wire, &used) == PLAT_SMB_NOT_READY && !writes);
    context = 1;
    trigger = 99998;
    CHECK(block(buf, &wire, &used) == PLAT_SMB_NOT_READY && !starts);
    CHECK(PlatSmbHandBack(host) == 0);
    prepare(1);
    trigger = 99999;
    CHECK(block(buf, &wire, &used) == PLAT_SMB_NOT_READY && !starts && !late);
    CHECK(PlatSmbHandBack(host) == PLAT_SMB_NOT_READY && !maps);
    prepare(8);
    trigger = 1; /* revoked at the first stall after the deadline section */
    late_after_first = 1;
    CHECK(block(buf, &wire, &used) == PLAT_SMB_NOT_READY);
    CHECK(starts == 1 && !wire && !used && !late && (retained & SMB_RETAIN_LOST));
    CHECK(!maps && !allocations);
    before = accesses;
    CHECK(PlatSmbHandBack(host) == PLAT_SMB_NOT_READY && !maps);
    CHECK(accesses == before);
    prepare(8);
    interval = 21000;
    CHECK(block(buf, &wire, &used) == PLAT_SMB_TIMEOUT && kill == 1);
    CHECK(!wire && !used && polls < 4100 && !bytes);
    CHECK(PlatSmbHandBack(host) == 0);
    prepare(8);
    late_after_first = 1;
    CHECK(block(buf, &wire, &used) == PLAT_SMB_TIMEOUT && bytes == 1 && !used);
    CHECK(kill == 1 && PlatSmbHandBack(host) == 0);
    prepare(32);
    missing_terminal = 1;
    CHECK(block(buf, &wire, &used) == PLAT_SMB_TIMEOUT && bytes == 32 && !used);
    CHECK(terminal_reads <= 101 && kill == 1 && section_kills == 1);
    CHECK(PlatSmbHandBack(host) == 0);
    prepare(4);
    extra_byte = 1; /* a BYTE_DONE after the last acknowledgement */
    CHECK(block(buf, &wire, &used) == PLAT_SMB_PROTO && bytes == 4 && !used);
    CHECK(kill == 1 && section_kills == 1 && PlatSmbHandBack(host) == 0);
    prepare(4);
    extra_byte = 2; /* BYTE_DONE together with INTR is no completion */
    CHECK(block(buf, &wire, &used) == PLAT_SMB_PROTO && bytes == 4 && !used);
    CHECK(kill == 1 && section_kills == 1 && PlatSmbHandBack(host) == 0);
    prepare(8);
    frozen = stuck = 1; /* a stopped clock: the stall count is the whole bound */
    CHECK(block(buf, &wire, &used) == PLAT_SMB_TIMEOUT && section_kills == 1);
    /* 500 stalls between 501 section samples, then one abort sample. */
    CHECK(polls - polls_at_start == 5 * 1000 / 10 + 1 + 1);
    stuck = 0;
    CHECK(PlatSmbHandBack(host) == 0);
    prepare(33);
    CHECK(block(buf, &wire, &used) == PLAT_SMB_PROTO && !wire && !used);
    CHECK(kill == 1 && PlatSmbHandBack(host) == 0);
    prepare(8);
    nack = 1;
    CHECK(block(buf, &wire, &used) == PLAT_SMB_NACK && !wire && !used);
    CHECK(kill == 1 && PlatSmbHandBack(host) == 0);
    prepare(8);
    CHECK(PlatSmbHandBack(host) == 0);
    before = accesses;
    CHECK(block(buf, &wire, &used) == PLAT_SMB_NOT_READY && accesses == before);
    prepare(8);
    frozen = 1;
    stuck = 2;
    CHECK(block(buf, &wire, &used) == PLAT_SMB_TIMEOUT && kill == 1);
    CHECK(!wire && !used && polls < 4100);
    CHECK(PlatSmbHandBack(host) == PLAT_SMB_BUSY && (retained & SMB_RETAIN_BUSY));
    reset(0x24c38086UL, SMB_OWNER_I801);
    open_window();
    regs[PLAT_SMB_IO][13] = 2;
    before = writes;
    CHECK(block(buf, &wire, &used) == PLAT_SMB_UNSUPPORTED && writes == before);
    CHECK(!starts && !sections && !wire && !used);
    CHECK(PlatSmbWrite8(win, 13, 2) == 0);
    CHECK(block(buf, &wire, &used) == PLAT_SMB_UNSUPPORTED && !sections);
    ignore_aux = 1;
    CHECK(PlatSmbWrite8(win, 13, 3) == PLAT_SMB_ERR);
    CHECK(PlatSmbRead8(win, 13, &value) == 0 && value == 2);
    CHECK(PlatSmbWrite8(win, 2, BLOCK | START) == PLAT_SMB_DENIED && !starts);
    ignore_aux = 0;
    CHECK(PlatSmbHandBack(host) == 0);
}

static void review(unsigned finding)
{
    plat_u8 buf[5], wire, used, st;
    int outcome;
    switch (finding) {
    case 1:
        reset(0x24c38086UL, SMB_OWNER_I801);
        open_window();
        regs[PLAT_SMB_IO][0] = 1;
        CHECK(PlatSmbHandBack(host) == PLAT_SMB_BUSY);
        CHECK(!maps && !finishes && (retained & SMB_RETAIN_BUSY));
        break;
    case 2:
        reset(0x24c38086UL, SMB_OWNER_I801);
        open_window();
        regs[PLAT_SMB_IO][0] = 1;
        CHECK(PlatSmbRead8(win, 0, &st) == 0 && st == 1);
        CHECK(release_count == 1 && regs[PLAT_SMB_IO][0] == 1);
        regs[PLAT_SMB_IO][0] &= (plat_u8)~1;
        CHECK(PlatSmbRead8(win, 0, &st) == 0 && st == 0);
        CHECK(PlatSmbHandBack(host) == 0 && release_count == 2);
        break;
    case 3:
        for (outcome = 0; outcome != 4; ++outcome) {
            /* The section holds the gate, so a hand-back can only meet the
               caller at a stall outside it: here the abort after a late byte. */
            prepare(8);
            closing = 1;
            trigger = 1;
            late_after_first = 1;
            if (outcome == 1) stuck = 2;
            if (outcome == 2) finish = PLAT_SMB_ERR;
            if (outcome == 3) withdraw_during_drain = 1;
            CHECK(block(buf, &wire, &used) == PLAT_SMB_NOT_READY);
            wait_for(&drain_done);
            CHECK(!maps && !allocations && !wire && !used);
            CHECK(PlatSmbHandBack(host) == PLAT_SMB_NOT_READY);
            CHECK(drain_result == (outcome == 0 ? PLAT_SMB_OK :
                  outcome == 1 ? PLAT_SMB_BUSY :
                  outcome == 2 ? PLAT_SMB_ERR : PLAT_SMB_NOT_READY));
            CHECK(kill == 1 && section_kills == 1 && !late);
        }
        break;
    case 4:
        prepare(8);
        trigger = 1;
        late_after_first = 1; /* revoked at the abort stall */
        CHECK(block(buf, &wire, &used) == PLAT_SMB_NOT_READY);
        CHECK(!maps && !allocations && !late && (retained & SMB_RETAIN_LOST));
        CHECK(PlatSmbRead8(win, 0, &st) == PLAT_SMB_NOT_READY);
        CHECK(PlatSmbHandBack(host) == PLAT_SMB_NOT_READY);
        break;
    case 5:
        reset(0x24c38086UL, SMB_OWNER_I801);
        open_window();
        CHECK(PlatSmbRead8(win, 0, &st) == 0);
        fail_release = 1;
        CHECK(PlatSmbWrite8(win, 0, 0x40) == PLAT_SMB_ERR);
        CHECK(PlatSmbRead8(win, 13, &st) != PLAT_SMB_OK && !aux);
        CHECK(PlatSmbHandBack(host) == PLAT_SMB_ERR);
        CHECK(release_count == 1 && (retained & SMB_RETAIN_RESTORE));
        break;
    case 6: /* BYTE_DONE delayed past the byte bound: KILL in the section. */
        prepare(8);
        late_after_first = 1;
        CHECK(block(buf, &wire, &used) == PLAT_SMB_TIMEOUT && !wire && !used);
        CHECK(bytes == 1 && kill == 1 && section_kills == 1 && !max_low);
        CHECK(kill_at - service <= 1010 && sections == 1);
        CHECK(PlatSmbHandBack(host) == 0);
        prepare(8);
        interval = 1000;
        CHECK(block(buf, &wire, &used) == PLAT_SMB_TIMEOUT && !wire && !used);
        CHECK(bytes == 1 && kill == 1 && section_kills == 1 && kill_at - service == 1000);
        CHECK(PlatSmbHandBack(host) == 0);
        prepare(8);
        interval = 990; /* slow but within the bound: served at once */
        CHECK(block(buf, &wire, &used) == 0 && wire == 8 && !kill && max_low <= 10);
        CHECK(PlatSmbHandBack(host) == 0);
        break;
    case 7: /* A stopped clock and a stuck controller: the stall count ends it. */
        prepare(8);
        frozen = 1;
        stuck = 2;
        CHECK(block(buf, &wire, &used) == PLAT_SMB_TIMEOUT && !wire && !used);
        CHECK(section_kills == 1 && polls < 1200);
        CHECK(PlatSmbHandBack(host) == PLAT_SMB_BUSY);
        break;
    case 8: /* The counter stops right after START; the bus runs on. */
        prepare(8);
        freeze_after_start = 1;
        CHECK(block(buf, &wire, &used) == 0 && wire == 8 && used == 3);
        CHECK(max_low <= 10 && !kill && PlatSmbHandBack(host) == 0);
        prepare(8);
        freeze_after_start = late_after_first = 1;
        CHECK(block(buf, &wire, &used) == PLAT_SMB_TIMEOUT && !wire && !used);
        CHECK(bytes == 1 && section_kills == 1 && kill_at - service <= 1020);
        CHECK(PlatSmbHandBack(host) == 0);
        break;
    case 9: /* No deadline section: refused before START. */
        prepare(8);
        refuse_enter = 1;
        CHECK(block(buf, &wire, &used) == PLAT_SMB_NOT_READY && !wire && !used);
        CHECK(!starts && !kill && !sections && !inuse_ours);
        CHECK(PlatSmbHandBack(host) == 0);
        break;
    case 10: /* HOSTC changes only while this host holds INUSE. */
        reset(0x24c38086UL, SMB_OWNER_I801);
        open_window();
        CHECK(PlatSmbPciWrite(host, BDF, 0x40, 1, 0) == 0 && config[0x40] == 0);
        CHECK(mode_under_inuse && !inuse_ours);
        CHECK(PlatSmbReleaseWindow(win) == 0);
        regs[PLAT_SMB_IO][0] = 0x40; /* firmware holds INUSE and keeps it */
        mode_under_inuse = 0;
        CHECK(PlatSmbHandBack(host) == PLAT_SMB_BUSY && config[0x40] == 0);
        CHECK((retained & SMB_RETAIN_BUSY) && !maps && held_delays == 2000);
        CHECK(!mode_under_inuse);
        reset(0x24c38086UL, SMB_OWNER_I801);
        open_window();
        regs[PLAT_SMB_IO][0] = 0x40;
        identity_cost = 990;
        CHECK(PlatSmbPciWrite(host, BDF, 0x40, 1, 0) == PLAT_SMB_BUSY);
        CHECK(foreign_since && foreign_until - foreign_since <= 20000 && held_delays == 20);
        identity_cost = 0;
        regs[PLAT_SMB_IO][0] = 0;
        CHECK(PlatSmbHandBack(host) == 0);
        reset(0x24c38086UL, SMB_OWNER_I801);
        open_window();
        regs[PLAT_SMB_IO][0] = 0x40;
        identity_cost = 1020;
        foreign_release_at = 19;
        CHECK(PlatSmbPciWrite(host, BDF, 0x40, 1, 0) == PLAT_SMB_BUSY);
        CHECK(foreign_since && foreign_acquired && foreign_acquired - foreign_since > 20000 &&
              foreign_acquired - foreign_since - identity_cost < 20000);
        CHECK(!mode_under_inuse && config[0x40] == 1 && !inuse_ours);
        identity_cost = 0;
        CHECK(PlatSmbHandBack(host) == 0);
        reset(0x24c38086UL, SMB_OWNER_I801);
        open_window();
        CHECK(PlatSmbPciWrite(host, BDF, 0x40, 1, 0) == 0);
        CHECK(PlatSmbPciWrite(host, BDF, 4, 1, 0) == 0 && config[4] == 0);
        regs[PLAT_SMB_IO][0] = 0x40; /* firmware gives INUSE back after a wait */
        foreign_release_at = held_delays + 50;
        mode_under_inuse = decode_after_release = 0;
        CHECK(PlatSmbHandBack(host) == 0 && config[0x40] == 1 && config[4] == 1);
        CHECK(mode_under_inuse && decode_after_release && !inuse_ours);
        CHECK(mode_order < release_order && release_order < decode_order);
        CHECK(!retained && !maps && held_delays >= foreign_release_at);
        break;
    }
}

int main(int argc, char **argv)
{
    unsigned finding;
#ifdef _WIN32
    InitializeCriticalSection(&gate);
#endif
    if (argc == 2) {
        review((unsigned)atoi(argv[1]));
        return 0;
    }
    for (finding = 1; finding <= 10; ++finding) review(finding);
    lifetime();
    start_matrix();
    apertures();
    paced_tests();
    puts("checked SMBus tests passed");
    return 0;
}
