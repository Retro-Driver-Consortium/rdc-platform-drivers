/* platdos.c - driver core platform layer for DOS real/V86 mode and Windows standard mode.
   The core runs in 32-bit ring-0 protected mode entered by WINDISK.SYS / WINUSB.SYS (raw or VCPI),
   with interrupts disabled for the duration of each call.
   Linear layout: 0-4MB conventional memory (as seen by DOS), 80000000h core window
   (page directory, page tables, image, pool, optional modules), C0000000h MMIO windows. */
#include "core.h"
#include "hostopt.h"
#include "winmod.h"
#include "modload.h"
#include "tscdiv.h"

u32 plat_mode = PM_DOS;

#define CORE_WIN    0x80000000UL
#define PT_MMIO     ((u32 *)(CORE_WIN + 0x3000))
#define MMIO_BASE   0xC0000000UL

void core_resume(void);

static u32 tsc_per_ms, tsc_per_us;
static u64 tsc_base;
static u32 ms_base;
static int mmio_next;
static u16 com_port;

u32 rdtsc_lo(void);
u64 rdtsc64(void);
void reload_cr3(void);
#ifndef PLAT_DOS_HOST_TEST
#pragma aux rdtsc_lo = 0x0F 0x31 value [eax] modify exact [eax edx];
#pragma aux rdtsc64 = 0x0F 0x31 value [edx eax] modify exact [eax edx];
#pragma aux reload_cr3 = "mov eax,cr3" "mov cr3,eax" modify exact [eax];

static u32 bios_ticks(void)
{
    return *(volatile u32 *)0x46C;
}
#else
u32 bios_ticks(void);
#endif

static int scr_on;

/* /S: the log also goes to the text screen (BIOS data area cursor, scrolling), so a hang
   on a machine without a serial port shows its last step */
static void scr_putc(char c)
{
    volatile u8 *bda = (volatile u8 *)0x400;
    volatile u16 *vram;
    u8 mode = bda[0x49], page = bda[0x62];
    u32 cols = *(volatile u16 *)(bda + 0x4A), rows = (u32)bda[0x84] + 1, col, row, i, pos;
    u16 crtc;
    if (mode != 2 && mode != 3 && mode != 7) return;
    if (cols < 40 || cols > 132 || page > 7) return;
    if (rows < 25 || rows > 60) rows = 25;
    vram = (volatile u16 *)((mode == 7 ? 0xB0000UL : 0xB8000UL) + *(volatile u16 *)(bda + 0x4E));
    col = bda[0x50 + page * 2];
    row = bda[0x51 + page * 2];
    if (row >= rows) row = rows - 1;
    if (c == '\r') {
        col = 0;
    } else if (c == '\n') {
        row++;
    } else {
        vram[row * cols + col] = (u16)(0x0700 | (u8)c);
        if (++col >= cols) {
            col = 0;
            row++;
        }
    }
    if (row >= rows) {
        for (i = 0; i < (rows - 1) * cols; i++) vram[i] = vram[i + cols];
        for (i = 0; i < cols; i++) vram[(rows - 1) * cols + i] = 0x0720;
        row = rows - 1;
    }
    bda[0x50 + page * 2] = (u8)col;
    bda[0x51 + page * 2] = (u8)row;
    crtc = *(volatile u16 *)(bda + 0x63);
    if (crtc != 0x3D4 && crtc != 0x3B4) return;
    pos = row * cols + col + (*(volatile u16 *)(bda + 0x4E) >> 1);
    outb(crtc, 0x0E);
    outb((u16)(crtc + 1), (u8)(pos >> 8));
    outb(crtc, 0x0F);
    outb((u16)(crtc + 1), (u8)pos);
}

void plat_screen(int on)
{
    scr_on = on;
}

void plat_putc(char c)
{
    if (c == '\n') plat_putc('\r');
    if (scr_on) scr_putc(c);
    if (com_port) {
        int i;
        for (i = 0; i < 20000 && !(inb((u16)(com_port + 5)) & 0x20); i++) ;
        outb(com_port, (u8)c);
    } else {
        outb(0xE9, (u8)c);
    }
}

/* An assumed rate (see calibrate) is faster than the counter, so the counter alone would
   run slow between the calls into the core. There the BIOS tick (55 ms) carries the time,
   and the counter only what passes inside a call, where the tick stands still. A step of
   more than a minute (midnight, the clock set, a long stop) counts as one tick. Never goes
   back. */
static int tsc_assumed;
static u32 tick_seen, tick_ms, last_ms;
static u64 tick_tsc;

static u32 assumed_ms(void)
{
    u64 now = rdtsc64();
    u32 t = bios_ticks(), d = t - tick_seen;
    if (d) {
        if (d > 1092UL) d = 1;
        tick_seen = t;
        tick_ms += d * 55UL;
        if ((s32)(last_ms - tick_ms) > 0) tick_ms = last_ms;
        tick_tsc = now;
    }
    last_ms = tick_ms + tsc_ms(now - tick_tsc, tsc_per_ms);
    return last_ms;
}

/* milliseconds from the TSC. The BIOS tick count is not usable: timer interrupts are
   lost while the core runs with interrupts disabled. */
u32 plat_ms(void)
{
    if (tsc_assumed) return assumed_ms();
    return ms_base + tsc_ms(rdtsc64() - tsc_base, tsc_per_ms);
}

void plat_udelay(u32 us)
{
    u32 t0 = rdtsc_lo(), want = us * tsc_per_us;
    while (rdtsc_lo() - t0 < want) cpu_pause();
}

/* mappings already made are reused (the core probes the hardware again after Windows) */
static struct { u32 first, pages, lin; } mmio_map[64];
static int mmio_nmap;
static u32 *mmio_pt[4];
static int mmio_npt = 1;

void *plat_mmio(u32 phys, u32 len)
{
    u32 first = phys & ~4095UL, pages, i, lin;
    pages = ((phys + len + 4095) & ~4095UL) - first;
    pages >>= 12;
    for (i = 0; i < (u32)mmio_nmap; i++)
        if (first >= mmio_map[i].first && first + pages * 4096UL <= mmio_map[i].first + mmio_map[i].pages * 4096UL)
            return (void *)(mmio_map[i].lin + (first - mmio_map[i].first) + (phys & 4095));
    /* the window grows by page tables from the pool (4 MB each, 16 MB in all) */
    if (!mmio_pt[0]) mmio_pt[0] = PT_MMIO;
    while ((u32)mmio_next + pages > (u32)mmio_npt * 1024UL) {
        u32 *pt;
        if (mmio_npt >= (int)ARRAY_SIZE(mmio_pt) || !(pt = kmalloc_align(4096, 4096))) {
            kprintf("dos: MMIO window full\n");
            return NULL;
        }
        memset(pt, 0, 4096);
        ((u32 *)CORE_WIN)[768 + mmio_npt] = vphys(pt) | 3;
        mmio_pt[mmio_npt++] = pt;
    }
    lin = MMIO_BASE + mmio_next * 4096UL;
    for (i = 0; i < pages; i++) {
        u32 k = (u32)mmio_next + i;
        mmio_pt[k >> 10][k & 1023] = (first + i * 4096UL) | 0x1B;    /* present, rw, PWT, PCD */
    }
    mmio_next += pages;
    reload_cr3();
    if (mmio_nmap < (int)ARRAY_SIZE(mmio_map)) {
        mmio_map[mmio_nmap].first = first;
        mmio_map[mmio_nmap].pages = pages;
        mmio_map[mmio_nmap++].lin = lin;
    }
    return (void *)(lin + (phys & 4095));
}

void *plat_rm(u32 segoff)
{
    return (void *)(((segoff >> 16) << 4) + (segoff & 0xFFFF));
}

int plat_irq_attach(int irq)
{
    if (irq <= 0 || irq > 15 || irq == 2) return -1;
    cb->irqmask |= (u16)(1U << irq);
    return 0;
}

void plat_irq_detach(int irq)
{
    if (irq <= 0 || irq > 15) return;
    cb->irqmask &= (u16)~(1U << irq);
    /* also a shared line: it keeps firing for a device that nobody serves */
    if (irq < 8) outb(0x21, (u8)(inb(0x21) | (1 << irq)));
    else outb(0xA1, (u8)(inb(0xA1) | (1 << (irq - 8))));
}

void plat_kick(void)
{
    cb->flags |= CBF_KICK;
}

/* The time stamp counter's rate, measured at INIT only, from the first of these that
   gives one:
   1. timer chip channel 2, 10 ms;
   2. the real-time clock: one whole second between two changes of its seconds, which the
      loader reads through the BIOS (INT 1Ah, AH=02h). The core never touches the CMOS.
      It needs a loader that calls again (CPF_AGAIN);
   3. TSC_KHZ_ASSUMED, above any PC of these systems: delays come out longer, never
      shorter (plat_udelay's 32-bit product holds 715 ms at it), and plat_ms follows the
      BIOS tick. */
#define TSC_KHZ_ASSUMED 6000000UL
#define CH2_POLLS 500000UL
#define CLOCK_TICKS 77                  /* the wait's limit in BIOS ticks passed (4.2 s) */
#define CLOCK_STILL 250000UL            /* calls with no new tick: the tick stands still */
#define BIOS_DAY 0x1800B0UL             /* the tick count starts again from 0 here */

static u8 clock_waiting, clock_seen, clock_second, clock_retried, clock_carried;
static u32 clock_calls, clock_tick, clock_start;
static u64 clock_t0, clock_stamp, clock_stamp2;   /* of the two calls before this one */
static u32 clock_slack;                            /* how unsure the first change is */

/* the rate khz if a processor can have it (see tscdiv.h), else 0 */
static u32 plausible(u32 khz)
{
    return khz >= TSC_KHZ_MIN && khz <= TSC_KHZ_MAX ? khz : 0;
}

/* One 10 ms one-shot of channel 2. It counts only when its output (port 61h bit 5) read
   low after the start and high later: a channel that does not run, or an output that
   never moves, gives 0. Port 61h, with the gate, is put back. */
static u32 ch2_khz(void)
{
    rdcu_u64 d;
    u64 t0;
    u32 n;
    int low = 0, high = 0;
    u8 v = inb(0x61);
    outb(0x61, (u8)((v & ~0x02) | 0x01));
    outb(0x43, 0xB0);                   /* ch2, lobyte/hibyte, mode 0 */
    outb(0x42, (u8)(11932 & 0xFF));
    t0 = rdtsc64();                     /* before the count starts: an error only adds */
    outb(0x42, (u8)(11932 >> 8));
    for (n = 0; n < CH2_POLLS && !high; n++) {
        if (!(inb(0x61) & 0x20)) low = 1;
        else high = low;
    }
    d.v = rdtsc64() - t0;
    outb(0x61, v);
    if (!high || d.w[1]) return 0;
    return plausible(d.w[0] / 10);
}

/* the BCD second after s */
static u8 bcd_next(u8 s)
{
    s++;
    if ((s & 15) > 9) s += 6;
    return (u8)(s > 0x59 ? 0 : s);
}

/* One reading of the real-time clock, made by the loader just before this call and handed
   over in the flags: the BCD seconds, or CPF_NOCLOCK. 0: call again. 1: over, with the
   rate in *khz, or 0 there when the clock gave none. One CPF_NOCLOCK is read again, and
   the sample starts again, as a change may have passed with it; two in a row end the
   wait. A second begins only with a change to the successor of the value before. Any
   other change means a second passed unread: once, the sample is dropped and the next
   change waited for, as the one that showed the gap was read late.

   A change lies between the reading that showed it and the last that did not, so
   between this call and the one two before. The second is timed from the earliest time
   it can have begun to the latest it can have ended: the rate never comes out low,
   whatever pause falls where. Where more than a sixteenth of what was so timed is
   unsure, the sample is dropped as well, once. */
static int clock_step(u32 flags, u32 *khz)
{
    u64 t = rdtsc64();                  /* at once: the change was just seen */
    u64 since = clock_stamp2;           /* before the last reading with the old value */
    rdcu_u64 unsure, span;
    u32 slack;
    u32 tick = bios_ticks();            /* runs between the calls, not inside one */
    u8 s = (u8)(flags >> CPF_SECOND);
    *khz = 0;
    clock_stamp2 = clock_stamp;
    clock_stamp = t;
    if ((tick >= clock_start ? tick : tick + BIOS_DAY) - clock_start >= CLOCK_TICKS) return 1;
    if (tick != clock_tick) {
        clock_tick = tick;
        clock_calls = 0;
    } else if (++clock_calls >= CLOCK_STILL) {
        return 1;
    }
    if (flags & CPF_NOCLOCK) {
        if (clock_carried) return 1;
        clock_carried = 1;
        clock_seen = 0;                 /* a change may have passed: start the sample again */
        return 0;
    }
    clock_carried = 0;
    if ((s & 15) > 9 || s > 0x59) return 1;
    if (!clock_seen) {
        clock_seen = 1;                 /* the value to start from */
        clock_second = s;
        return 0;
    }
    if (s == clock_second) return 0;
    if (s != bcd_next(clock_second)) {
        if (clock_retried) return 1;
        clock_retried = 1;
        clock_seen = 1;                 /* not the start of a second: wait for the next */
        clock_second = s;
        return 0;
    }
    unsure.v = t - since;
    slack = unsure.w[1] || unsure.w[0] > 0x7FFFFFFFUL ? 0x7FFFFFFFUL : unsure.w[0];
    if (clock_seen == 2) {
        span.v = t - clock_t0;
        if (clock_slack + slack <= rdcu_div64(span.v, 16)) {
            *khz = plausible(rdcu_div64(span.v, 1000));
            return 1;
        }
        if (clock_retried) return 1;
        clock_retried = 1;
        clock_seen = 1;                 /* wait for another change to start from */
        clock_second = s;
        return 0;
    }
    clock_seen = 2;                     /* a change: a second begins */
    clock_second = s;
    clock_t0 = since;
    clock_slack = slack;
    return 0;
}

/* 1: the rate is set. 0: the real-time clock is being waited for, call again. */
static int calibrate(u32 flags)
{
    u32 khz = 0;
    if (!clock_waiting) {
        khz = ch2_khz();
        if (!khz) khz = ch2_khz();
        if (!khz && (flags & CPF_AGAIN)) {
            clock_waiting = 1;
            clock_seen = clock_retried = clock_carried = 0;
            clock_calls = 0;
            clock_tick = clock_start = bios_ticks();
            clock_stamp = clock_stamp2 = rdtsc64();
            return 0;
        }
    } else if (!clock_step(flags, &khz)) {
        return 0;
    }
    clock_waiting = 0;
    tsc_assumed = !khz;
    tsc_per_ms = khz ? khz : TSC_KHZ_ASSUMED;
    tsc_per_us = (tsc_per_ms + 999) / 1000;     /* upwards: a delay is never short */
    return 1;
}

static void session(void)
{
}

static void session_end(void)
{
    if (cb) cb->pollcnt++;
}

/* stubs kept from WINUSB: the host has no Sound Blaster emulation and no firmware files */
u32 __cdecl ent_vmstart(u32 arg)
{
    (void)arg;
    return 1;
}

u32 __cdecl ent_sbio(u32 arg)
{
    (void)arg;
    return 0xFF;
}

u32 __cdecl ent_sbtick(u32 arg)
{
    (void)arg;
    return 0;
}

/* ---- entry points listed in the PLATCORE.BIN header ---- */
#define PLAT_INIT_AGAIN 2       /* winstor.asm: INIT_AGAIN */

u32 __cdecl ent_init(struct core_params *p)
{
    struct wincb *c = (struct wincb *)p->cb_lin;
    u32 r;
    cb = c;                                          /* hostopt_parse reads the control block */
    if (!clock_waiting) {                           /* not again on the calls that follow */
        if (p->options_lin) hostopt_parse((const char *)p->options_lin);   /* before the log bits below are read */
        if (c->opts & OPT_COM1) {
            com_port = 0x3F8;
            outb(0x3FB, 0x80); outb(0x3F8, 1); outb(0x3F9, 0);   /* 115200 8N1 */
            outb(0x3FB, 0x03); outb(0x3FC, 0x03); outb(0x3FA, 0xC7);
        }
        scr_on = (c->opts & OPT_SCREEN) != 0;
    }
    if (!calibrate(p->flags)) return PLAT_INIT_AGAIN;
    tsc_base = rdtsc64();
    ms_base = bios_ticks() * 55UL;
    tick_seen = bios_ticks();
    tick_ms = last_ms = ms_base;
    tick_tsc = tsc_base;
    session();
    c->tsc_khz = tsc_assumed ? 0 : tsc_per_ms;      /* PLAT.386 then measures its own */
    mod_window(p->reserved[1] == PLAT_MOD_BASE ? PLAT_MOD_BASE : 0);
    r = (u32)core_init(p);
    if (tsc_assumed) kprintf("dos: TSC rate not measured, %lu kHz assumed\n", tsc_per_ms);
    else kprintf("dos: TSC %lu kHz\n", tsc_per_ms);
    session_end();
    return r;
}

u32 __cdecl ent_loadmod(u32 size)
{
    return (u32)mod_load((const void *)PLAT_MOD_STAGE, size);
}

/* Legacy core header slots retain their offsets for the DOS loader. */
u32 __cdecl ent_filedone(u32 arg)
{
    (void)arg;
    return 0;
}

u32 __cdecl ent_dos(u32 pkt)
{
    (void)pkt;
    return (u32)-1;
}

/* Timer poll. Polls are spaced by at least 40 ms of real time: a poll that ran long with
   interrupts disabled makes virtual machines replay the missed timer ticks back to back,
   and polling on every replayed tick would starve DOS. */
u32 __cdecl ent_poll(u32 arg)
{
    static u32 next_poll;
    (void)arg;
    session();
    if ((s32)(plat_ms() - next_poll) >= 0 || (cb->flags & CBF_KICK)) {
        cb->flags &= ~CBF_KICK;
        core_poll();
        next_poll = plat_ms() + 40;
    }
    session_end();
    return 0;
}

u32 __cdecl ent_irq(u32 irq)
{
    u32 r;
    session();
    cb->irqcnt++;
    r = (u32)core_irq((int)irq);
    if (r == 1) core_poll();
    session_end();
    return r;
}

u32 __cdecl ent_api(u32 req)
{
    struct winapireq *r = (struct winapireq *)req;
    session();
    r->status = (u16)core_api(r);
    session_end();
    return r->status;
}

u32 __cdecl ent_shutdown(u32 how)
{
    session();
    (void)how;
    core_suspend();
    return 0;
}

u32 __cdecl ent_resume(u32 arg)
{
    (void)arg;
    session();
    core_resume();
    session_end();
    return 0;
}
