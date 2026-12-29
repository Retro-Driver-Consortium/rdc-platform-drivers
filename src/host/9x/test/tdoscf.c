/* Exercise the production DOS entry points with no external input client. */
#include <stdarg.h>
#include <stdio.h>
#include "core.h"
#include "evring.h"
#include "i2cif_private.h"
#include "modload.h"

u32 __cdecl ent_init(struct core_params *p);
u32 __cdecl ent_poll(u32 arg);
u32 __cdecl ent_irq(u32 irq);
u32 __cdecl ent_shutdown(u32 how);
u32 __cdecl ent_resume(u32 arg);

static unsigned port8042, module_polls, pointer_polls, owner_pumps, failures, com_writes;
static struct wincb control;
static struct {
    struct win_event_ring header;
    struct win_event_entry entry[WIN_RING_COUNT];
} events;
static struct win_event_entry untouched[WIN_RING_COUNT];

static void access_port(u16 port)
{
    if (port == 0x60 || port == 0x64) port8042++;
}

/* A counter of KHZ and the timer chip's channel 2 behind port 61h. Every port access here
   costs ACCESS cycles; bit 5 of port 61h is high 10 ms after the second write to port
   42h. The real-time clock is what the loader's INT 1Ah answers (see init): its seconds
   change every KHZ * 1000 cycles. */
#define KHZ 100000UL
#define SECOND ((u64)KHZ * 1000)
#define ACCESS 1000UL
#define PORT61 0x2D
static u64 cycles, started;
static u32 ticks;
static u8 port61 = PORT61;
static unsigned lsb, reads61, high_first, pause_at, pit0_used, cmos_used;
static u64 pause_for;
static enum { CH2_OK, CH2_LOW, CH2_HIGH } ch2;
static enum { RTC_OK, RTC_STOPPED, RTC_NONE, RTC_BAD } rtc;
static unsigned ch2_dead;                      /* this many starts less one never count */
static unsigned ch2_starts, clock_reads;
static unsigned rtc_skips, rtc_last, rtc_edges;   /* seconds that pass unread */
static unsigned carry_edge;                    /* a failed read that spans this change */
static unsigned rtc_from, carry_at, carries;   /* the clock's second at its first read */
static u64 skip_for;                           /* how long one of those gaps lasts */
static u64 rtc_base;
static u8 told[3];                             /* the last seconds the clock told */
static unsigned pause_tenths, pause_len;       /* one pause of the PC, so long, at so
                                                  many tenths after the clock's first read */
static int pause_in_stamp;                     /* it falls before the counter is read */
static int tick_runs;

u8 inb(u16 port)
{
    access_port(port);
    cycles += ACCESS;
    if (port == 0x40) pit0_used++;
    if (port == 0x61) {
        int out;
        if (++reads61 == pause_at) cycles += pause_for;
        out = ch2 == CH2_HIGH || (ch2 == CH2_OK && !ch2_dead && cycles - started >= (u64)KHZ * 10);
        if (reads61 <= high_first) out = 1;
        return (u8)((port61 & ~0x20) | (out ? 0x20 : 0));
    }
    if (port == 0x70 || port == 0x71) cmos_used++;
    return 0;
}
u16 inw(u16 port) { access_port(port); return 0; }
u32 inl(u16 port) { access_port(port); return 0; }
void outb(u16 port, u8 value)
{
    access_port(port);
    cycles += ACCESS;
    if (port >= 0x3F8 && port <= 0x3FF) com_writes++;
    if (port == 0x61) port61 = value;
    if (port == 0x40 || (port == 0x43 && (value & 0xC0) != 0x80)) pit0_used++;
    if (port == 0x43 && value == 0xB0) {
        ch2_starts++;
        if (ch2_dead) ch2_dead--;
        lsb = 1;
    }
    if (port == 0x42) {
        if (!lsb) started = cycles;
        lsb = 0;
    }
    if (port == 0x70 || port == 0x71) cmos_used++;
}
void outw(u16 port, u16 value) { access_port(port); (void)value; }
void outl(u16 port, u32 value) { access_port(port); (void)value; }

static void pause_now(void);
static int stamp_due;                          /* a reading was made: its stamp follows */
u64 rdtsc64(void)
{
    if (stamp_due) {
        stamp_due = 0;
        /* after the last reading of the old second: the next, 4,010 cycles on, is past */
        if (pause_in_stamp && pause_len && rtc_base && cycles - rtc_base >= SECOND - 4000) {
            cycles += SECOND * pause_len / 10;
            pause_len = 0;
        }
    }
    return cycles += 10;
}
u32 rdtsc_lo(void) { return (u32)rdtsc64(); }
u32 bios_ticks(void)
{
    return (u32)((ticks + (tick_runs ? tick_runs * (u64)(cycles / (KHZ * 55UL)) : 0)) % 0x1800B0UL);
}
void reload_cr3(void) {}
void cpu_pause(void) { rdtsc_lo(); }
u32 irq_save(void) { return 0; }
void irq_restore(u32 f) { (void)f; }

/* Keep the DOS core and ring live. No PCI, I2C or external modules present. */
volatile int i2c_busy;
u32 dbg_level;
void mouse_speed(int *dx, int *dy) { (void)dx; (void)dy; }
static char tsc_line[96];
void kprintf(const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    if (!strncmp(fmt, "dos: TSC", 8)) vsprintf(tsc_line, fmt, a);
    va_end(a);
}
void log_init(void) {}
void log_copy(char *p, u32 n, u32 *out) { (void)p; (void)n; *out = 0; }
void strlcpy(char *d, const char *s, u32 n)
{
    while (n > 1 && *s) { *d++ = *s++; n--; }
    if (n) *d = 0;
}
void pool_init(u32 lin, u32 phys, u32 size) { (void)lin; (void)phys; (void)size; }
u32 pool_free_bytes(void) { return 0; }
void *kmalloc_align(u32 n, u32 align) { (void)n; (void)align; return NULL; }
u32 vphys(const void *p) { (void)p; return 0; }
static unsigned pci_calls;
int i2c_may_move;                           /* dwi2c.c */
static int moved_at_start;
void pci_relocate_all(int all) { (void)all; pci_calls++; }
int pci_scan(struct pcidev *p, int n) { (void)p; (void)n; pci_calls++; return 0; }
int i2c_pci_class(const struct pcidev *p) { (void)p; return 0; }
int i2c_start_owner(struct pcidev *p, int n, u32 owner) { (void)p; (void)n; (void)owner; moved_at_start = i2c_may_move; return 1; }
int i2c_stop_owner(u32 owner, int hw) { (void)owner; (void)hw; return 0; }
int i2c_suspend_owner(u32 owner) { (void)owner; return 0; }
void i2c_poll(void) {}
void i2cif_pump(void) { owner_pumps++; }
void i2cif_dos_mode(void) {}
void i2cif_pool_start(void) {}
int i2cif_poll_context(int active) { (void)active; return 0; }
void i2c_suspend(void) {}
void i2c_shutdown(void) {}
void ptp_tick(void) { pointer_polls++; }
void mod_window(u32 base) { (void)base; }
int mod_load(const void *p, u32 n) { (void)p; (void)n; return 0; }
void mod_poll(void) { module_polls++; }
void mod_shutdown(void) {}
void mod_resume(void) {}

static void check(int ok, const char *message)
{
    if (!ok) {
        printf("FAIL: %s\n", message);
        failures++;
    }
}

static struct core_params p;

static void pause_now(void)
{
    if (pause_len && rtc_base && cycles - rtc_base >= SECOND * pause_tenths / 10) {
        cycles += SECOND * pause_len / 10;
        pause_len = 0;
    }
}

/* INT 1Ah, AH=02h, as the loader reads it: the flags of its next call */
static u32 int1a(void)
{
    unsigned sec;
    cycles += ACCESS * 4;
    clock_reads++;
    stamp_due = 1;
    if (!pause_in_stamp) pause_now();
    if (carry_edge && rtc_base && (cycles - rtc_base) / SECOND >= carry_edge) {
        carry_edge = 0;                        /* the read fails and 0.1 s passes */
        cycles += SECOND / 10;
        return CPF_AGAIN | CPF_NOCLOCK;
    }
    if (rtc == RTC_NONE || (clock_reads >= carry_at && carries)) {
        if (rtc != RTC_NONE) carries--;
        return CPF_AGAIN | CPF_NOCLOCK;
    }
    if (rtc == RTC_BAD) return CPF_AGAIN | (0x7AUL << CPF_SECOND);
    if (rtc == RTC_STOPPED) return CPF_AGAIN | (0x07UL << CPF_SECOND);
    if (rtc_skips && rtc_edges >= 1) {          /* a second passes unread */
        cycles += skip_for;
        rtc_skips--;
        rtc_edges = 0;
        rtc_last = 0xFF;                /* the reading after the gap is no change */
    }
    if (!rtc_base) rtc_base = cycles;
    sec = (unsigned)((rtc_from + (cycles - rtc_base) / SECOND) % 60);
    if (rtc_last != 0xFF && sec != rtc_last) rtc_edges++;
    rtc_last = sec;
    sec = (sec / 10) * 16 + sec % 10;
    if (sec != told[0]) {
        told[2] = told[1];
        told[1] = told[0];
        told[0] = (u8)sec;
    }
    return CPF_AGAIN | ((u32)sec << CPF_SECOND);
}

/* FN_INIT as the loader calls it: again for as long as the answer is 2 */
static unsigned init_calls;
static u32 init(void)
{
    u32 r;
    unsigned before = pci_calls;
    for (init_calls = 1; (r = ent_init(&p)) == 2 && !pit0_used && init_calls < 9000000UL; init_calls++) {
        if (pci_calls != before || control.tsc_khz) return 99;   /* the core waits, untouched */
        p.flags = int1a();
    }
    return r;
}

static void fresh(void)
{
    ch2 = CH2_OK;
    rtc = RTC_OK;
    ch2_dead = high_first = pause_at = reads61 = pit0_used = cmos_used = 0;
    ch2_starts = clock_reads = rtc_skips = rtc_edges = 0;
    rtc_last = 0xFF;
    rtc_from = carry_at = carries = carry_edge = 0;
    pause_tenths = pause_len = 0;
    pause_in_stamp = stamp_due = 0;
    rtc_base = 0;
    skip_for = 2 * SECOND;
    told[0] = told[1] = told[2] = 0xFF;
    tick_runs = 0;
    pause_for = 0;
    port61 = PORT61;
    control.tsc_khz = 0;
    tsc_line[0] = 0;
    p.flags = CPF_AGAIN;
}

/* the rate that came out: what a loaded core publishes and says */
static int measured(void)
{
    return !cmos_used && control.tsc_khz >= KHZ - KHZ / 100 && control.tsc_khz <= KHZ + KHZ / 100 &&
           !strncmp(tsc_line, "dos: TSC ", 9) && strncmp(tsc_line, "dos: TSC rate", 13) && !pit0_used && (port61 & 0x0F) == (PORT61 & 0x0F);
}

static int assumed(void)
{
    return !control.tsc_khz && !cmos_used && !pit0_used && (port61 & 0x0F) == (PORT61 & 0x0F) &&
           !strncmp(tsc_line, "dos: TSC rate not measured, 6000000 kHz assumed\n", 64);
}

static void rate_cases(void)
{
    u64 before;
    fresh();
    check(!init(), "DOS core initializes for the delay");
    before = cycles;
    plat_udelay(1000);
    check(cycles - before >= control.tsc_khz && cycles - before < control.tsc_khz + KHZ / 50,
          "a millisecond of delay is not shorter than a millisecond of the counter");
    fresh();
    check(!init() && init_calls == 1 && measured() && !clock_reads,
          "channel 2 gives the rate, the clock is not asked");
    fresh();
    ch2 = CH2_HIGH;
    check(!init() && init_calls > 1 && measured(),
          "bit 5 always high is no sample: the real-time clock gives the rate");
    fresh();
    ch2 = CH2_LOW;
    check(!init() && measured(), "bit 5 always low is no sample; no access to the CMOS");
    fresh();
    high_first = 3;
    check(!init() && init_calls == 1 && measured(),
          "high at first, then low and high after the period: the sample counts");
    fresh();
    ch2_dead = 2;
    check(!init() && init_calls == 1 && measured() && ch2_starts == 2,
          "a channel 2 that did not count once is tried again");
    fresh();
    pause_at = 100;
    pause_for = (u64)KHZ * 3000;                /* 3 s: over 20 GHz */
    check(!init() && init_calls == 1 && measured(),
          "a long pause in the middle: that sample is dropped, the next counts");
    fresh();
    pause_at = 100;
    pause_for = (u64)1 << 32;
    check(!init() && init_calls == 1 && measured(),
          "a TSC step over 32 bits is no sample");
    fresh();
    ch2 = CH2_LOW;
    rtc = RTC_NONE;
    check(!init() && init_calls == 3 && assumed() && clock_reads == 2,
          "INT 1Ah with carry set twice: 6 GHz assumed");
    fresh();
    ch2 = CH2_LOW;
    carry_at = 3;
    carries = 1;
    check(!init() && measured() && !carries, "one carry between good readings is read again");
    fresh();
    ch2 = CH2_LOW;
    carry_edge = 1;
    check(!init() && measured() && !carry_edge,
          "a failed read over a change: the change seen late does not start the second");
    fresh();
    ch2 = CH2_LOW;
    carry_edge = 2;
    check(!init() && measured() && !carry_edge,
          "a failed read over the closing change: a fresh second is timed");
    fresh();
    ch2 = CH2_LOW;
    carry_at = 3;
    carries = 1;
    pause_tenths = 5;                           /* from 0.5 s to 2.2 s: one second unread */
    pause_len = 17;
    check(!init() && measured() && !pause_len,
          "a gap before the first change: the late one does not start the second");
    fresh();
    ch2 = CH2_LOW;
    pause_tenths = 9;                           /* the first change read 0.25 s late */
    pause_len = 4;
    check(!init() && measured() && !pause_len,
          "a first change read late, the next on time: not a second to time");
    fresh();
    ch2 = CH2_LOW;
    pause_tenths = 19;                          /* the closing change read late */
    pause_len = 4;
    check(!init() && measured() && !pause_len,
          "a closing change read late: the sample is dropped, the next counts");
    fresh();
    ch2 = CH2_LOW;
    pause_in_stamp = 1;                         /* the last reading of the old second, */
    pause_len = 3;                              /* then a pause before its stamp */
    check(!init() && !pause_len && control.tsc_khz >= KHZ,
          "a pause between a reading and the counter: the rate does not come out low");
    fresh();
    ch2 = CH2_LOW;
    carry_at = 3;
    carries = 2;
    check(!init() && assumed() && !carries, "two carries in a row: 6 GHz assumed");
    fresh();
    ch2 = CH2_LOW;
    rtc = RTC_BAD;
    check(!init() && init_calls == 2 && assumed(), "seconds that are not BCD: 6 GHz assumed");
    fresh();
    ch2 = CH2_LOW;
    rtc = RTC_STOPPED;
    tick_runs = 1;
    cycles = 0;
    check(!init() && assumed() && clock_reads <= KHZ * 55UL * 78 / (ACCESS * 4) &&
          clock_reads >= KHZ * 55UL * 75 / (ACCESS * 4 + 10),
          "a clock that stands still is given up after 77 BIOS ticks");
    fresh();
    ch2 = CH2_LOW;
    rtc = RTC_STOPPED;
    check(!init() && assumed() && init_calls <= 250003UL && init_calls >= 250000UL,
          "a clock and a tick that stand still: given up by the count of calls");
    fresh();
    ch2 = CH2_LOW;
    rtc = RTC_STOPPED;
    tick_runs = 1;
    ticks = 0x1800B0UL - 10 - (u32)(cycles / (KHZ * 55UL));
    check(!init() && assumed() && clock_reads <= KHZ * 55UL * 78 / (ACCESS * 4),
          "the ticks passed are counted over midnight");
    fresh();
    ch2 = CH2_LOW;
    tick_runs = 1;
    ticks = 0x1800B0UL - 10 - (u32)(cycles / (KHZ * 55UL));
    check(!init() && measured(), "a second timed over midnight");
    fresh();
    ch2 = CH2_LOW;
    rtc = RTC_STOPPED;
    tick_runs = 2000;                           /* many ticks between two calls */
    check(!init() && assumed() && clock_reads <= KHZ * 55UL / (ACCESS * 4) + 2,
          "ticks that pass between two calls count each");
    fresh();
    ch2 = CH2_LOW;
    rtc_skips = 1;
    check(!init() && measured() && !rtc_skips,
          "a second that passes unread: that sample is dropped, the next counts");
    fresh();
    ch2 = CH2_LOW;
    rtc_skips = 1;
    skip_for = 5 * SECOND / 2;
    check(!init() && measured() && !rtc_skips,
          "a change read late, in the middle of a second, does not start the sample");
    fresh();
    ch2 = CH2_LOW;
    rtc_skips = 2;
    check(!init() && assumed() && !rtc_skips, "a second unread twice: 6 GHz assumed");
    fresh();
    ch2 = CH2_LOW;
    rtc_from = 58;
    check(!init() && measured() && told[1] == 0x59 && told[0] == 0x00,
          "the second timed from 59 to 00");
    fresh();
    ch2 = CH2_LOW;
    rtc_from = 8;
    check(!init() && measured() && told[1] == 0x09 && told[0] == 0x10,
          "the second timed from 09 to 10");
    fresh();
    ch2 = CH2_LOW;
    p.flags = 0;
    check(!init() && init_calls == 1 && assumed() && !clock_reads,
          "a loader that does not call again: 6 GHz assumed at once");
}

/* one poll of the resident: nonzero when the core polled */
static int polled(void)
{
    unsigned before = module_polls;
    ent_poll(0);
    return module_polls != before;
}

static void tick_cases(void)
{
    unsigned i, n;
    fresh();
    ch2 = CH2_LOW;
    p.flags = 0;
    ticks = 0x1800ADUL;                          /* just before midnight */
    check(!init() && assumed(), "DOS core initializes with an assumed rate");
    polled();
    for (n = i = 0; i < 100; i++) n += polled();
    check(!n, "assumed rate: no second poll within one BIOS tick");
    for (n = i = 0; i < 8; i++) {
        ticks = ticks == 0x1800AFUL ? 0 : ticks + 1;
        cycles += 5500000UL;                    /* 55 ms at 100 MHz */
        n += polled();
        n += polled();
    }
    check(n == 8, "assumed rate: one poll each BIOS tick, over midnight too");
    fresh();
    ticks = 0x200000UL;                          /* past the times of the run before */
    check(!init() && measured(), "DOS core initializes again with a measured rate");
    control.flags |= CBF_KICK;                   /* the gate still holds the run before */
    polled();
    ticks += 10;
    check(!polled(), "a measured rate: the poll gate follows the counter, not the tick");
    cycles += (u64)KHZ * 41;
    check(polled(), "a measured rate: a poll 40 ms later");
    ticks = 0;
    module_polls = 0;
}

int main(void)
{
    control.version = 0x0123;
    control.size = WIN_CBSIZE;
    control.caps = 0x8000000eUL;
    p.cb_lin = (u32)&control;
    p.reserved[0] = (u32)&events;
    rate_cases();
    tick_cases();
    fresh();
    ch2 = CH2_HIGH;
    control.opts = OPT_COM1;
    com_writes = 0;
    check(!init() && measured() && com_writes == 6,
          "the serial port is set up once, not on every call");
    control.opts = 0;
    fresh();
    pci_calls = 0;
    check(ent_init(&p) == 0, "DOS core initializes");
    check(control.tsc_khz && pci_calls, "the measured rate is published");
    check(moved_at_start && !i2c_may_move, "a BAR may be moved while the core starts, not after");
    check(events.header.signature == WIN_RING_SIGNATURE, "event ring stays available");
    memcpy(untouched, events.entry, sizeof(untouched));

    /* The reserved bytes never become an active keyboard queue. */
    control.kq_tail = 0;
    control.kq_head = 1;
    control.kq[0] = 0xd21e;
    control.flags |= CBF_KICK;
    ent_poll(0);
    ent_irq(12);
    check(module_polls == 1, "DOS poll reaches the module service");
    check(owner_pumps != 0, "DOS poll reaches the I2C owner");
    check(control.pollcnt != 0, "DOS entry points account for polls");
    check(!pointer_polls, "DOS poll does not tick an in-tree pointer client");
    check(!port8042 && control.kq_tail == 0 && control.kq_head == 1 &&
          control.kq[0] == 0xd21e, "DOS poll and IRQ leave reserved KQ and 8042 alone");

    ent_shutdown(0);
    {
        unsigned scans = pci_calls;
        ent_resume(0);
        check(pci_calls == scans + 1, "DOS resume reads the PCI functions and their BARs again");
        check(!moved_at_start && !i2c_may_move, "no BAR may be moved on the return from Windows");
    }
    check(events.header.generation == 1 && (events.header.flags & WIN_RING_RESET),
          "DOS resume still requests ring reset");
    events.header.flags = 0;
    control.flags |= CBF_KICK;
    ent_poll(0);
    check(!port8042, "DOS entry points never access ports 60h or 64h");
    check(!events.header.tail && !memcmp(untouched, events.entry, sizeof(untouched)),
          "DOS entry points produce no ring records without a module");
    return failures != 0;
}
