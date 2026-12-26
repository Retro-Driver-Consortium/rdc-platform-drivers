/* ps2test.c - host harness: ps2tp.c and ptp.c against models of a Synaptics (absolute mode,
   W, AGM, clickpad, pass-through TrackPoint), the Synaptics 7.4 of the HP Mini 5103 (two
   buttons of its own below the pad), an ELAN v4 and ALPS v2 PS/2 touchpads */
#include "tp.h"
#include "../../../core/ptp.c"
#include "../../../core/ps2tp.c"

/* ---------------------------------------------------------------- device model */
static int model;                   /* 1 Synaptics, 2 ELAN, 3 HP Mini, 4 ALPS */
static u8 alps_e7[3], alps_e6[3], alps_commands[64];
static int alps_ncmd, alps_nak, alps_drained, alps_f5s;
static int alps_run, alps_rep;
static int drain_mode, draining, drains;
static u32 drain_start, drain_time[2];
static u8 outq[8];
static int on, op;
static int argfor;                  /* the command whose argument comes next */
static int e8n, e6n, f8;
static u8 e8v, f8q;
static int mode, agm, streaming, n_cmds;
static u8 regs[256];

static void put(u8 b) { outq[on++] = b; }

static void info(void)
{
    u8 q = e8v;
    if (model == 4 && e8n == 1 && q == 0 && alps_run == 3) {
        const u8 *r = alps_rep == 0xE6 ? alps_e6 : alps_e7;
        if (alps_rep == 0xEC) { put(0x88); put(0x07); put(0x90); }
        else { put(r[0]); put(r[1]); put(r[2]); }
    } else if (model == 3 && e8n == 4) {
        switch (q) {
        case 0x00: put(0x04); put(0x47); put(0x17); break;     /* identify: 7.4, model 1 */
        case 0x02: put(0xD0); put(0x47); put(0x33); break;     /* caps: extended, 5 requests, multifinger, palm */
        case 0x03: put(0x01); put(0xC0); put(0xB1); break;     /* model: new absolute format */
        case 0x08: put(85); put(0x80); put(64); break;
        case 0x09: put(0xE4); put(0x00); put(0x00); break;
        case 0x0C: put(0x02); put(0x00); put(0x00); break;     /* max dimensions only: no clickpad, no AGM */
        case 0x0D: put(171); put(0x00); put(139); break;       /* 5472 x 4448 */
        default: put(0); put(0); put(0);
        }
    } else if (model == 1 && e8n == 4) {
        switch (q) {
        case 0x00: put(0x01); put(0x47); put(0x18); break;     /* identify: major 8 */
        case 0x02: put(0xD0); put(0x47); put(0x83); break;     /* caps: extended, 5 requests, pass-through, multifinger, palm */
        case 0x03: put(0x01); put(0x6B); put(0x80); break;     /* model: new absolute format */
        case 0x08: put(85); put(0x80); put(94); break;         /* resolution */
        case 0x0C: put(0x1A); put(0x40); put(0x00); break;     /* clickpad, AGM, max dimensions, InterTouch */
        case 0x0D: put(175); put(0x00); put(143); break;       /* 5600 x 4576 */
        default: put(0); put(0); put(0);
        }
    } else if (model == 2 && f8) {
        switch (f8q) {
        case 0x00: put(0x7B); put(0xB8); put(0xD0); break;     /* 3000 x 2000 */
        case 0x02: put(0x00); put(15); put(10); break;
        case 0x04: put(0x00); put(0x44); put(0x00); break;
        case 0x03: put(0x00); put(0x00); put(0x00); break;
        default: put(0); put(0); put(0);
        }
    } else if (model == 2 && e8n == 4 && e8v == 0x01) {
        put(0x46); put(0x1F); put(0x01);                        /* firmware: IC 6 -> v4, clickpad */
    } else if (model == 2 && e6n >= 3) {
        put(0x3C); put(0x03); put(0xC8);
    } else {
        put(0x00); put(0x02); put(0x64);
    }
    e8n = 0; e8v = 0; e6n = 0; f8 = 0; alps_run = 0;
}

static int dev_cmd(u8 c)
{
    n_cmds++;
    draining = 0;
    on = op = 0;
    if (model == 4) {
        if (alps_ncmd < (int)sizeof(alps_commands)) alps_commands[alps_ncmd] = c;
        if (alps_ncmd++ == alps_nak) return -1;
        if (c == 0xE6 || c == 0xE7 || c == 0xEC) {
            alps_run = alps_rep == c ? alps_run + 1 : 1;
            alps_rep = c;
        } else if (c != 0xE9 && c != 0xF5) {
            alps_run = 0;
        }
        if (c != 0xF5) alps_f5s = 0;
    }
    if (argfor) {
        int a = argfor;
        argfor = 0;
        if (a == 0xE8) { e8v = (u8)((e8v << 2) | (c & 3)); e8n++; }
        if (a == 0xF3) {
            if ((model == 1 || model == 3) && c == 0x14 && e8n == 4) mode = e8v;
            if (model == 1 && c == 0xC8 && e8n == 4 && e8v == 3) agm = 1;
            e8n = 0; e8v = 0;
        }
        if (a == 0xF8) { f8q = c; f8 = 1; regs[0] = c; }
        put(0xFA);
        return 0;
    }
    switch (c) {
    case 0xE8: case 0xF3: case 0xF8: argfor = c; break;
    case 0xE6: if (model != 4) { if (!f8) { e6n++; e8n = 0; e8v = 0; } else f8 = 0; } break;
    case 0xE9: put(0xFA); info(); return 0;
    case 0xF4: streaming = 1; break;
    case 0xF5:
        streaming = 0;
        if (model == 4 && ++alps_f5s == 1 && alps_run == 3 && (alps_rep == 0xE6 || alps_rep == 0xE7)) {
            alps_run = 0;
            draining = 1;
            drains++;
            drain_start = now_us;
            put(0xFA);
            if (drain_mode != 1) {
                put(0x08); put(1);
                if (!drain_mode) put(2);
            }
            return 0;
        }
        break;
    case 0xF6: mode = 0; agm = 0; e6n = e8n = 0; streaming = 0; break;
    case 0xFF: mode = 0; agm = 0; put(0xFA); put(0xAA); put(0x00); return 0;
    }
    put(0xFA);
    return 0;
}

static int io_cmd(u8 c)
{
    dev_cmd(c);
    if (op < on && outq[op] == 0xFA) { op++; return 0; }
    return -1;
}

static int io_read(u32 ms)
{
    if (draining) {
        if (op == on) now_us += ms * 1000;
        else {
            now_us += 30000;
            alps_drained++;
        }
        drain_time[drains - 1] = (now_us - drain_start) / 1000;
    } else {
        now_us += 200;
    }
    return op < on ? outq[op++] : -1;
}

static const struct ps2io io_ = { io_cmd, io_read };

static void bytes(const u8 *b, int n)
{
    int i;
    for (i = 0; i < n; i++) { now_us += 100; ps2tp_byte(b[i]); }
}

static void run(u32 ms)
{
    u32 end = now_us + ms * 1000;
    while (now_us < end) { now_us += 1000; ps2tp_tick(); ptp_tick(); }
}

/* ---------------------------------------------------------------- Synaptics packets */
static void syn(int x, int y, int z, int w, int press)
{
    u8 b[6];
    b[0] = (u8)(0x80 | (((w >> 2) & 3) << 4) | (((w >> 1) & 1) << 2));
    b[1] = (u8)((((y >> 8) & 0x0F) << 4) | ((x >> 8) & 0x0F));
    b[2] = (u8)z;
    b[3] = (u8)(0xC0 | (((x >> 12) & 1) << 4) | (((y >> 12) & 1) << 5) | ((w & 1) << 2) | (press ? 1 : 0));
    b[4] = (u8)x;
    b[5] = (u8)y;
    bytes(b, 6);
    run(12);
}

/* advanced gesture mode: the position of the second finger (W 2 packet) */
static void syn_2nd(int x, int y)
{
    u8 b[6];
    int w = 2;
    x >>= 1;
    y >>= 1;
    b[0] = (u8)(0x80 | (((w >> 2) & 3) << 4) | (((w >> 1) & 1) << 2));
    b[1] = (u8)x;
    b[2] = (u8)y;
    b[3] = (u8)(0xC0 | ((w & 1) << 2));
    b[4] = (u8)(((x >> 8) & 0x0F) | (((y >> 8) & 0x0F) << 4));
    b[5] = 0x10;
    bytes(b, 6);
}

/* a pad with buttons of its own: left / right in bytes 1 and 4 alike (no middle button) */
static void syn_btn(int x, int y, int z, int w, int btn)
{
    u8 b[6];
    b[0] = (u8)(0x80 | (((w >> 2) & 3) << 4) | (((w >> 1) & 1) << 2) | (btn & 3));
    b[1] = (u8)((((y >> 8) & 0x0F) << 4) | ((x >> 8) & 0x0F));
    b[2] = (u8)z;
    b[3] = (u8)(0xC0 | (((x >> 12) & 1) << 4) | (((y >> 12) & 1) << 5) | ((w & 1) << 2) | (btn & 3));
    b[4] = (u8)x;
    b[5] = (u8)y;
    bytes(b, 6);
    run(12);
}

static void syn_stick(int dx, int dy, int btn)
{
    u8 b[6];
    int w = 3;
    b[0] = (u8)(0x80 | (((w >> 2) & 3) << 4) | (((w >> 1) & 1) << 2));
    b[1] = (u8)(btn | 0x08 | (dx < 0 ? 0x10 : 0) | (dy < 0 ? 0x20 : 0));
    b[2] = 0;
    b[3] = (u8)(0xC0 | ((w & 1) << 2));
    b[4] = (u8)dx;
    b[5] = (u8)dy;
    bytes(b, 6);
    run(12);
}

static void test_synaptics(void)
{
    int i;
    u8 sa;
    model = 1;
    CHECK(ps2tp_probe(&io_, plat_mouse) == 1, "Synaptics not found");
    CHECK(mode == 0xC1, "mode %02x, want C1 (absolute, high rate, W)", mode);
    CHECK(agm, "advanced gesture mode not set");
    CHECK(ps2tp_kind(&sa) == 1 && sa == 0x2C, "kind / SMBus address %02x", sa);
    CHECK(xmax == 5600 && ymax == 4576, "range %d %d", (int)xmax, (int)ymax);
    printf("synaptics: %d commands, %s\n", n_cmds, ps2tp_name());
    /* one finger to the right: pointer right */
    ev_reset();
    for (i = 0; i < 30; i++) syn(2000 + i * 40, 3000, 60, 6, 0);
    syn(0, 0, 0, 0, 0);
    run(100);
    printf("  move right: dx %d dy %d wheel %d clicks %d\n", ev_dx, ev_dy, ev_dz, ev_clicks[0]);
    CHECK(ev_dx > 50 && abs(ev_dy) < 3 && !ev_dz && !ev_clicks[0], "one-finger move");
    /* one finger up (raw y grows): pointer up */
    ev_reset();
    for (i = 0; i < 30; i++) syn(3000, 2000 + i * 40, 60, 6, 0);
    syn(0, 0, 0, 0, 0);
    run(100);
    CHECK(ev_dy < -50 && abs(ev_dx) < 3, "one-finger move up: dy %d", ev_dy);
    /* two fingers (W 0) down: wheel towards the user (negative) */
    ev_reset();
    for (i = 0; i < 40; i++) syn(3000, 3500 - i * 40, 70, 0, 0);
    syn(0, 0, 0, 0, 0);
    run(100);
    printf("  two-finger scroll down: wheel %d pointer %d %d\n", ev_dz, ev_dx, ev_dy);
    CHECK(ev_dz < -3 && !ev_dx && !ev_dy, "two-finger scroll");
    /* tap: left click; two-finger tap: right click */
    ev_reset();
    syn(3000, 3000, 60, 6, 0); syn(3002, 3000, 60, 6, 0); syn(0, 0, 0, 0, 0);
    run(300);
    CHECK(ev_clicks[0] == 1 && !ev_lastbtn, "tap: clicks %d", ev_clicks[0]);
    /* tap and drag: the button stays down while the finger moves, up when it lifts */
    ev_reset();
    syn(3000, 3000, 60, 6, 0); syn(3002, 3000, 60, 6, 0); syn(0, 0, 0, 0, 0);
    run(50);
    for (i = 0; i < 30; i++) syn(3000 + i * 40, 3000, 60, 6, 0);
    CHECK(ev_btn == 1 && ev_dx > 30, "tap and drag: buttons %d dx %d", ev_btn, ev_dx);
    syn(0, 0, 0, 0, 0);
    run(300);
    CHECK(ev_clicks[0] == 1 && !ev_lastbtn, "drag ends: clicks %d btn %d", ev_clicks[0], ev_lastbtn);
    /* tap and drag at the pace of a hand: the second touch a quarter of a second later */
    ev_reset();
    syn(3000, 3000, 60, 6, 0); syn(3002, 3000, 60, 6, 0); syn(0, 0, 0, 0, 0);
    run(250);
    for (i = 0; i < 30; i++) syn(3000 + i * 40, 3000, 60, 6, 0);
    CHECK(ev_btn == 1 && ev_dx > 30, "slow tap and drag: buttons %d dx %d", ev_btn, ev_dx);
    syn(0, 0, 0, 0, 0);
    run(400);
    CHECK(ev_clicks[0] == 1 && !ev_lastbtn, "slow drag ends: clicks %d btn %d", ev_clicks[0], ev_lastbtn);
    /* double tap: two clicks */
    ev_reset();
    syn(3000, 3000, 60, 6, 0); syn(3002, 3000, 60, 6, 0); syn(0, 0, 0, 0, 0);
    run(50);
    syn(3000, 3000, 60, 6, 0); syn(3002, 3000, 60, 6, 0); syn(0, 0, 0, 0, 0);
    run(300);
    CHECK(ev_clicks[0] == 2 && !ev_lastbtn, "double tap: clicks %d", ev_clicks[0]);
    /* three fingers (W 1) to the right: back (button 4) */
    ev_reset();
    for (i = 0; i < 30; i++) syn(2000 + i * 80, 3000, 70, 1, 0);
    syn(0, 0, 0, 0, 0);
    run(300);
    CHECK(ev_clicks[3] == 1 && !ev_dx, "three-finger swipe: back %d pointer %d", ev_clicks[3], ev_dx);
    ev_reset();
    syn(3000, 3000, 60, 0, 0); syn(3002, 3000, 60, 0, 0); syn(0, 0, 0, 0, 0);
    run(100);
    CHECK(ev_clicks[1] == 1 && !ev_clicks[0], "two-finger tap: right %d left %d", ev_clicks[1], ev_clicks[0]);
    /* clickpad press with one finger: left button held while pressed */
    ev_reset();
    syn(3000, 3000, 80, 6, 0);
    for (i = 0; i < 10; i++) syn(3000, 3000, 90, 6, 1);
    CHECK(ev_btn == 1, "clickpad press: buttons %d", ev_btn);
    syn(3000, 3000, 80, 6, 0); syn(0, 0, 0, 0, 0);
    run(100);
    CHECK(ev_clicks[0] == 1 && !ev_btn, "clickpad release: clicks %d btn %d", ev_clicks[0], ev_btn);
    /* clickpad: the thumb presses the button area at the bottom, another finger drags:
       the left button (not the right one of a two-finger click) */
    ev_reset();
    syn_2nd(3000, 3500); syn(3000, 1500, 80, 0, 0);
    for (i = 0; i < 20; i++) {
        syn_2nd(3000 + i * 40, 3500);
        syn(3000, 1500, 90, 0, 1);
    }
    CHECK(ev_btn == 1 && ev_dx > 30, "clickpad thumb drag: buttons %d dx %d", ev_btn, ev_dx);
    syn(3000, 1500, 80, 0, 0); syn(0, 0, 0, 0, 0);
    run(100);
    CHECK(ev_clicks[0] == 1 && !ev_clicks[1] && !ev_btn, "clickpad thumb drag ends: left %d right %d",
          ev_clicks[0], ev_clicks[1]);
    /* TrackPoint through the pass-through port: motion, middle-button scrolling */
    ev_reset();
    for (i = 0; i < 5; i++) syn_stick(10, 0, 0);
    CHECK(ev_dx == 50, "stick motion %d", ev_dx);
    ev_reset();
    for (i = 0; i < 10; i++) syn_stick(0, -10, 4);
    syn_stick(0, 0, 0);
    CHECK(ev_dz < 0 && !ev_dy && !ev_clicks[2], "stick scroll: wheel %d dy %d middle %d", ev_dz, ev_dy, ev_clicks[2]);
    /* resynchronization after a lost byte */
    {
        u8 junk[2] = { 0x12, 0x34 };
        u32 bad0, bad1;
        ps2tp_stats(&bad0);
        bytes(junk, 2);
        ev_reset();
        for (i = 0; i < 10; i++) syn(2000 + i * 40, 3000, 60, 6, 0);
        ps2tp_stats(&bad1);
        CHECK(bad1 > bad0 && ev_dx > 10, "resync: bad %u dx %d", bad1 - bad0, ev_dx);
    }
    /* again after the BIOS reset it */
    dev_cmd(0xFF);
    mode = 0;
    CHECK(ps2tp_reprogram(&io_) == 1 && mode == 0xC1, "reprogram: mode %02x", mode);
}

/* the HP Mini 5103: Synaptics 7.4, two buttons below the pad (GitHub issue #8: a released
   button stayed down until the finger moved again) */
static void test_hpmini(void)
{
    int i;
    model = 3;
    mode = agm = 0;
    CHECK(ps2tp_probe(&io_, plat_mouse) == 1, "Synaptics 7.4 not found");
    CHECK(mode == 0xC1 && !agm && !syn_clickpad, "mode %02x agm %d clickpad %d", mode, agm, syn_clickpad);
    printf("hp mini 5103: %d commands, %s\n", n_cmds, ps2tp_name());
    /* the left button, no finger on the pad: pressed and released */
    ev_reset();
    for (i = 0; i < 3; i++) syn_btn(0, 0, 0, 0, 1);
    CHECK(ev_btn == 1, "left button alone: buttons %d", ev_btn);
    for (i = 0; i < 3; i++) syn_btn(0, 0, 0, 0, 0);
    CHECK(ev_clicks[0] == 1 && !ev_btn, "left button alone released: clicks %d btn %d", ev_clicks[0], ev_btn);
    run(400);
    CHECK(ev_clicks[0] == 1 && !ev_btn, "left button alone: no tap click after it %d", ev_clicks[0]);
    /* the right button */
    ev_reset();
    for (i = 0; i < 3; i++) syn_btn(0, 0, 0, 0, 2);
    for (i = 0; i < 3; i++) syn_btn(0, 0, 0, 0, 0);
    CHECK(ev_clicks[1] == 1 && !ev_clicks[0] && !ev_btn, "right button alone: right %d left %d btn %d", ev_clicks[1],
          ev_clicks[0], ev_btn);
    /* a finger rests on the pad, the left button is clicked: released while the finger stays */
    ev_reset();
    for (i = 0; i < 5; i++) syn_btn(3000, 3000, 60, 5, 0);
    for (i = 0; i < 5; i++) syn_btn(3000, 3000, 60, 5, 1);
    for (i = 0; i < 5; i++) syn_btn(3000, 3000, 60, 5, 0);
    CHECK(ev_clicks[0] == 1 && !ev_btn, "button, resting finger: clicks %d btn %d", ev_clicks[0], ev_btn);
    syn_btn(0, 0, 0, 0, 0);
    run(400);
    CHECK(ev_clicks[0] == 1 && !ev_clicks[1] && !ev_btn, "button, resting finger: no tap after it %d", ev_clicks[0]);
    /* the left button while two fingers rest on the pad: still the left button */
    ev_reset();
    for (i = 0; i < 3; i++) syn_btn(3000, 3000, 60, 0, 0);
    for (i = 0; i < 3; i++) syn_btn(3000, 3000, 60, 0, 1);
    for (i = 0; i < 3; i++) syn_btn(3000, 3000, 60, 0, 0);
    syn_btn(0, 0, 0, 0, 0);
    run(400);
    CHECK(ev_clicks[0] == 1 && !ev_clicks[1], "left button, two fingers: left %d right %d", ev_clicks[0], ev_clicks[1]);
    /* both buttons */
    ev_reset();
    syn_btn(0, 0, 0, 0, 1); syn_btn(0, 0, 0, 0, 3);
    CHECK(ev_btn == 3, "both buttons: %d", ev_btn);
    syn_btn(0, 0, 0, 0, 1); syn_btn(0, 0, 0, 0, 0);
    CHECK(!ev_btn && ev_clicks[0] == 1 && ev_clicks[1] == 1, "both buttons released: %d", ev_btn);
    /* a tap, and the pointer */
    ev_reset();
    syn_btn(3000, 3000, 60, 5, 0); syn_btn(3002, 3000, 60, 5, 0); syn_btn(0, 0, 0, 0, 0);
    run(400);
    CHECK(ev_clicks[0] == 1 && !ev_btn, "tap: clicks %d", ev_clicks[0]);
    ev_reset();
    for (i = 0; i < 20; i++) syn_btn(2000 + i * 40, 3000, 60, 5, 0);
    syn_btn(0, 0, 0, 0, 0);
    printf("  move right: dx %d dy %d\n", ev_dx, ev_dy);
    CHECK(ev_dx > 50 && !ev_clicks[0], "move: dx %d", ev_dx);
}

/* ---------------------------------------------------------------- ELAN v4 packets */
static void el_head(int id, int x, int ydown, int btn)
{
    int y = 2000 - ydown;
    u8 b[6];
    b[0] = (u8)(0x50 | btn);
    b[1] = (u8)(0x30 | ((x >> 8) & 0x0F));
    b[2] = (u8)x;
    b[3] = (u8)(((id + 1) << 5) | 0x10 | 0x01);
    b[4] = (u8)(0x20 | ((y >> 8) & 0x0F));
    b[5] = (u8)y;
    bytes(b, 6);
    run(10);
}

static void el_motion(int id, int dx, int dydown, int sid, int dx2, int dy2down, int btn)
{
    u8 b[6];
    b[0] = (u8)(((id + 1) << 5) | btn);
    b[1] = (u8)dx;
    b[2] = (u8)-dydown;
    b[3] = (u8)(((sid + 1) << 5) | 0x10 | 0x02);
    b[4] = (u8)dx2;
    b[5] = (u8)-dy2down;
    bytes(b, 6);
    run(10);
}

static void el_status(int mask, int btn)
{
    u8 b[6] = { 0, 0, 0, 0x10, 0, 0 };
    b[0] = (u8)btn;
    b[1] = (u8)mask;
    bytes(b, 6);
    run(10);
}

static void test_elan(void)
{
    int i;
    u8 sa;
    model = 2;
    n_cmds = 0;
    CHECK(ps2tp_probe(&io_, plat_mouse) == 1, "ELAN not found");
    CHECK(ps2tp_kind(&sa) == 2 && el_hw == 4 && el_buttonpad, "ELAN kind %d hw %d", ps2tp_kind(NULL), el_hw);
    CHECK(xmax == 3000 && ymax == 2000, "ELAN range %d %d", (int)xmax, (int)ymax);
    printf("elan: %d commands, %s\n", n_cmds, ps2tp_name());
    ev_reset();
    el_status(1, 0);
    el_head(0, 1000, 1000, 0);
    for (i = 0; i < 30; i++) el_motion(0, 20, 0, -1, 0, 0, 0);
    el_status(0, 0);
    run(100);
    printf("  move right: dx %d dy %d\n", ev_dx, ev_dy);
    CHECK(ev_dx > 50 && !ev_dy && !ev_clicks[0], "ELAN move");
    ev_reset();
    el_status(3, 0);
    el_head(0, 1000, 800, 0);
    el_head(1, 1400, 800, 0);
    for (i = 0; i < 40; i++) el_motion(0, 0, 20, 1, 0, 20, 0);
    el_status(0, 0);
    run(100);
    printf("  two-finger scroll down: wheel %d\n", ev_dz);
    CHECK(ev_dz < -3 && !ev_dx && !ev_dy, "ELAN scroll");
    ev_reset();
    el_status(1, 0);
    el_head(0, 1000, 1000, 0);
    el_status(0, 0);
    run(100);
    CHECK(ev_clicks[0] == 1, "ELAN tap");
    ev_reset();
    el_status(1, 0);
    el_head(0, 1000, 1000, 0);
    el_motion(0, 0, 0, -1, 0, 0, 2);       /* the pad pressed (either bit: left on a clickpad) */
    CHECK(ev_btn == 1, "ELAN clickpad press %d", ev_btn);
    el_motion(0, 0, 0, -1, 0, 0, 0);
    el_status(0, 0);
}

/* ---------------------------------------------------------------- ALPS v2 */

static const u8 alps_reports[] = {
    0xE8, 0, 0xE6, 0xE6, 0xE6, 0xE9, 0xE8, 0, 0xE7, 0xE7, 0xE7, 0xE9,
    0xE8, 0, 0xEC, 0xEC, 0xEC, 0xE9, 0xEA
};
static const u8 alps_init_pass[] = {
    0xE7, 0xE7, 0xE7, 0xF5, 0xE9, 0xF5, 0xF5, 0xE8, 0,
    0xF5, 0xF5, 0xF5, 0xE9, 0xF5, 0xF5, 0xF5, 0xF5, 0xF4, 0xF0, 0xE6, 0xE6, 0xE6, 0xF5, 0xEA, 0xF5
};
static const u8 alps_init_plain[] = {
    0xE9, 0xF5, 0xF5, 0xE8, 0, 0xF5, 0xF5, 0xF5, 0xE9, 0xF5, 0xF5, 0xF5, 0xF5, 0xF4, 0xF0, 0xEA, 0xF5
};
#define ALPS_REPORT_START 15        /* Synaptics probe, then ELAN probe, with default resets */
#define ALPS_INIT_START (ALPS_REPORT_START + (int)sizeof(alps_reports))

static int alps_device(u8 a, u8 b, u8 c, int nak, u8 e6first, u8 e6second, u8 rate)
{
    model = 4;
    alps_e7[0] = a; alps_e7[1] = b; alps_e7[2] = c;
    alps_e6[0] = e6first; alps_e6[1] = e6second; alps_e6[2] = rate;
    alps_ncmd = alps_drained = alps_run = alps_f5s = argfor = streaming = 0;
    alps_nak = nak;
    drains = draining = 0;
    drain_time[0] = drain_time[1] = 0;
    return ps2tp_probe(&io_, plat_mouse);
}

static int alps_test_probe(u8 a, u8 b, u8 c, int pass, const char *label)
{
    const u8 *init = pass ? alps_init_pass : alps_init_plain;
    int len = pass ? sizeof(alps_init_pass) : sizeof(alps_init_plain);
    u8 sa = 0xFF;
    int found = alps_device(a, b, c, -1, 5, 0, 10);
    printf("alps %s: %02x %02x %02x -> %s\n", label, a, b, c, found ? ps2tp_name() : "plain mouse");
    CHECK(found && ps2tp_kind(&sa) == 3 && !sa, "native ALPS v2 with no SMBus companion");
    CHECK(alps_ncmd == ALPS_INIT_START + len &&
          !memcmp(alps_commands + ALPS_REPORT_START, alps_reports, sizeof(alps_reports)) &&
          !memcmp(alps_commands + ALPS_INIT_START, init, len), "ALPS report/init commands, count %d", alps_ncmd);
    CHECK(!streaming && alps_drained == (pass ? 6 : 0), "ALPS reporting off, drained %d", alps_drained);
    CHECK(pad && pad->xrange == 1023 && pad->yrange == 767 && pad->realbtn, "ALPS geometry/buttons");
    return found;
}

static void alps_frame(u8 head, int x, int y, int z, int b2, int b3)
{
    u8 b[6];
    b[0] = head;
    b[1] = (u8)(x & 127);
    b[2] = (u8)(((x >> 4) & 0x78) | b2);
    b[3] = (u8)(((y >> 3) & 0x70) | 8 | b3);
    b[4] = (u8)(y & 127);
    b[5] = (u8)z;
    bytes(b, sizeof(b));
}

static void alps_fallback(u8 a, u8 b, u8 c, const char *label)
{
    int found = alps_device(a, b, c, -1, 0, 0, 100);
    printf("alps %s: %02x %02x %02x -> %s\n", label, a, b, c, found ? ps2tp_name() : "plain mouse");
    CHECK(!found && !ps2tp_active() && !streaming &&
          alps_ncmd == ALPS_INIT_START + 1 && alps_commands[ALPS_INIT_START] == 0xF6,
          "unsupported ALPS leaves the device in mouse mode");
}

static void test_alps_detection(void)
{
    int i;
    alps_fallback(0x33, 0x02, 0x0A, "v1 UMAX");
    alps_fallback(0x73, 0x00, 0x14, "v6 XT2");
    alps_fallback(0x73, 0x03, 0x50, "v5");
    CHECK(alps_device(0x73, 0x02, 0x0A, -1, 0, 0, 100), "ALPS E6 rate 100");
    CHECK(!alps_device(0x73, 0x02, 0x0A, -1, 8, 0, 10), "ALPS E6 first-byte mask");
    CHECK(!alps_device(0x73, 0x02, 0x0A, -1, 0, 1, 10), "ALPS E6 byte 1 must be zero");
    CHECK(!alps_device(0x73, 0x02, 0x0A, -1, 0, 0, 20), "ALPS E6 rate must be 10 or 100");
    for (i = ALPS_REPORT_START; i < ALPS_INIT_START + (int)sizeof(alps_init_pass); i++) {
        int found = alps_device(0x63, 0x03, 0xC8, i, 0, 0, 10);
        CHECK(!found && !ps2tp_active() && !streaming && alps_commands[alps_ncmd - 1] == 0xF6,
              "ALPS command %d NAK: fall back for the host to reset the device", i);
    }
    printf("alps D800 init NAK: plain mouse\n");
    for (drain_mode = 1; drain_mode <= 2; drain_mode++) {
        int found = alps_device(0x63, 0x03, 0xC8, -1, 0, 0, 10);
        CHECK(found && drains == 2 && alps_drained == (drain_mode == 1 ? 0 : 4) &&
              drain_time[0] == 100 && drain_time[1] == 100, "each ALPS drain has one 100 ms budget");
    }
    drain_mode = 0;
}

static void test_alps_pad(void)
{
    int i;
    if (!alps_test_probe(0x73, 0x02, 0x0A, 0, "plain v2")) return;
    ev_reset();
    alps_frame(0xF8, 391, 563, 30, 3, 0);
    CHECK(pad->nprev == 0, "pressure 30 does not start a contact");
    alps_frame(0xF8, 391, 563, 31, 0, 0);
    CHECK(pad->nprev == 1 && pad->prev[0].x == 391 && pad->prev[0].y == 563, "absolute x/y and pressure 31");
    alps_frame(0xF8, 391, 563, 25, 0, 0);
    CHECK(pad->nprev == 1, "pressure 25 retains the contact");
    alps_frame(0xF8, 391, 563, 24, 0, 0);
    CHECK(pad->nprev == 0, "pressure 24 releases the contact");
    run(400);
    CHECK(ev_clicks[0] == 1 && !ev_btn, "gesture engine tap");

    ev_reset();
    for (i = 0; i < 16; i++) {
        alps_frame(0xF8, 260 + i * 20, 200 + i * 13, 60, 0, 0);
        run(12);
    }
    alps_frame(0xF8, 0, 0, 0, 0, 0);
    CHECK(ev_dx > 200 && ev_dy > 100 && !ev_dz && !ev_clicks[0],
          "one finger moves right and down: dx %d dy %d", ev_dx, ev_dy);
    ev_reset();
    /* Upward travel still scrolls after the touch leaves the right edge. */
    alps_frame(0xF8, 920, 500, 50, 0, 0);
    alps_frame(0xF8, 850, 467, 50, 0, 0);
    alps_frame(0xF8, 860, 436, 50, 0, 0);
    alps_frame(0xF8, 0, 0, 0, 0, 0);
    CHECK(ev_dz == 2 && !ev_dx && !ev_dy && !ev_clicks[0], "one finger up on the right edge scrolls");

    {
        struct ptp_contact fingers[2] = {{0, 350, 436}, {1, 500, 436}};

        ev_reset();
        alps_frame(0xF8, 920, 436, 50, 0, 0);
        alps_frame(0xF8, 920, 500, 50, 0, 0);
        alps_frame(0xF8, 0, 0, 0, 0, 0);
        CHECK(ev_dz < 0, "ALPS right-edge scroll down: negative wheel, got %d", ev_dz);

        ev_reset();
        ptp_contacts(pad, fingers, 2, 0);
        fingers[0].y = fingers[1].y = 500;
        ptp_contacts(pad, fingers, 2, 0);
        ptp_contacts(pad, fingers, 0, 0);
        CHECK(ev_dz < 0, "PTP two-finger scroll down: negative wheel, got %d", ev_dz);
    }

    for (i = 1; i <= 4; i <<= 1) {
        alps_frame(0xF8, 0, 0, 0, 0, i);
        CHECK(ev_btn == i, "separate pad button %d", i);
        alps_frame(0xF8, 0, 0, 0, 0, 0);
        CHECK(!ev_btn, "pad button %d release", i);
    }
    alps_frame(0xF8, 391, 256, 127, 0, 0);
    CHECK(pad->nprev == 1, "pressure 127 on a pad without a stick");
    ev_reset();
    alps_frame(0xF8, 391, 256, 0, 0, 0);
    run(400);
    {
        const u8 external[] = {0x0C, 5, 2, 0x08, 0, 0};
        alps_frame(0xF8, 0, 0, 0, 0, 2);
        ev_reset();
        bytes(external, 3);
        CHECK(ev_dx == 5 && ev_dy == -2 && ev_btn == 6, "external mouse middle and independent pad right");
        bytes(external + 3, 3);
        CHECK(ev_btn == 2, "external mouse release preserves pad right");
    }
}

static void test_alps_special(void)
{
    if (alps_test_probe(0x63, 0x02, 0x50, 0, "FW_BK_1")) {
        alps_frame(0xFF, 0, 0, 0, 0, 0);
        CHECK(ev_btn == 8, "FW_BK_1 back");
        alps_frame(0xEF, 0, 0, 0, 4, 1);
        CHECK(ev_btn == 17, "FW_BK_1 forward and left");
        alps_frame(0xEF, 0, 0, 0, 0, 0);
        CHECK(!ev_btn, "FW_BK_1 release");
    }
    if (alps_test_probe(0x63, 0x02, 0x28, 0, "FW_BK_2")) {
        alps_frame(0xF8, 0, 0, 0, 0, 4);
        CHECK(ev_btn == 8, "FW_BK_2 back");
        alps_frame(0xF8, 0, 0, 0, 4, 0);
        CHECK(ev_btn == 16, "FW_BK_2 forward");
        alps_frame(0xF8, 0, 0, 0, 4, 4);
        CHECK(ev_btn == 4, "FW_BK_2 both give middle");
    }
    if (alps_test_probe(0x63, 0x02, 0x3C, 0, "wheel")) {
        ev_reset();
        alps_frame(0xBF, 0, 0, 0, 4, 0);
        CHECK(ev_dz == 5, "ALPS wheel positive");
        alps_frame(0x9F, 0, 0, 0, 0, 0);
        CHECK(ev_dz == 4, "ALPS wheel negative");
    }
    if (alps_test_probe(0x73, 0x02, 0x50, 0, "four scroll keys")) {
        ev_reset();
        alps_frame(0xFF, 0, 0, 0, 4, 5);
        CHECK(ev_btn == 5 && !ev_dz, "four scroll keys ignored, left and middle kept");
        alps_frame(0xCF, 0, 0, 0, 0, 0);
        CHECK(ev_btn == 0, "four-button pad releases middle");
    }
}

static void test_alps_middle(void)
{
    int i;

    ev_reset();
    alps_frame(0xF8, 0, 0, 0, 0, 4);
    CHECK(ev_btn == 4 && ev_n == 1 && ev_clicks[2] == 1 && !ev_dx && !ev_dy && !ev_dz && !ev_dw,
          "pad frame presses middle");
    for (i = 1; i <= 2; i++) {
        alps_frame(0xF8, 5, 24, 127, 0, 4);
        CHECK(ev_btn == 4 && ev_n == i + 1 && ev_clicks[2] == 1 &&
              ev_dx == 5 * i && ev_dy == -24 * i && !ev_dz && !ev_dw,
              "pad middle stays down during stick pointer motion without scrolling");
    }
    alps_frame(0xF8, 0, 0, 0, 0, 0);
    CHECK(!ev_btn && ev_n == 4 && ev_clicks[2] == 1 && ev_dx == 10 && ev_dy == -48 && !ev_dz && !ev_dw,
          "pad middle releases once");

    for (i = 0; i < 2; i++) {
        ev_reset();
        alps_frame(0xF8, 0, 0, 127, 0, 4);
        CHECK(!ev_n, "stick middle defers the click");
        if (i) {
            alps_frame(0xF8, 5, 24, 127, 0, 4);
            CHECK(!ev_btn && !ev_clicks[2] && !ev_dx && !ev_dy && ev_dz == 3 && !ev_dw,
                  "stick middle motion scrolls without a click");
        }
        ev_reset();
        alps_frame(0xF8, 0, 0, 0, 0, 0);
        if (i)
            CHECK(!ev_n, "pad release after stick scrolling emits no click");
        else
            CHECK(!ev_btn && ev_n == 2 && ev_clicks[2] == 1,
                  "pad release of a still stick emits one middle down and up");
        CHECK(!stick_mid && !ev_dx && !ev_dy && !ev_dz && !ev_dw, "pad release ends stick scroll mode");
        ev_reset();
        alps_frame(0xF8, 5, 24, 127, 0, 0);
        CHECK(!ev_btn && ev_n == 1 && !ev_clicks[2] && ev_dx == 5 && ev_dy == -24 && !ev_dz && !ev_dw,
              "stick moves the pointer after pad release");
    }
}

static void test_alps_stick(void)
{
    const u8 bare[] = {0x39, 0xFD, 0xFB};
    const u8 release[] = {0x08, 0, 0};
    const u8 short_pad[] = {0xF8, 7, 0, 8};
    const u8 tail[] = {0, 60};
    int i;
    u32 bad0, bad1;
    if (alps_test_probe(0x22, 0x02, 0x14, 1, "D600")) {
        ps2tp_stats(&bad0);
        alps_frame(0xF8, 200, 250, 0, 0, 1);
        ps2tp_stats(&bad1);
        CHECK(bad1 > bad0, "D600 requires exact FF header");
        ev_reset();
        alps_frame(0xFF, 200, 250, 0, 0, 1);
        CHECK(ev_btn == 1, "D600 accepts FF header");
    }
    if (!alps_test_probe(0x63, 0x03, 0xC8, 1, "D800")) return;
    ev_reset();
    alps_frame(0xFF, 383, 255, 127, 0, 2);
    CHECK(ev_dx == 383 && ev_dy == -255 && ev_btn == 2, "stick at positive limits, right");
    ev_reset();
    alps_frame(0xF8, 384, 256, 127, 0, 1);
    CHECK(ev_dx == -384 && ev_dy == 256 && ev_btn == 1, "stick at negative limits, left");
    ev_reset();
    alps_frame(0xF8, 0, 8, 127, 0, 4);
    CHECK(!ev_dx && !ev_dy && ev_dz == 1, "stick middle scrolls");
    bytes(release, sizeof(release));
    alps_frame(0xF8, 0, 0, 0, 0, 2);
    ev_reset();
    bytes(bare, sizeof(bare));
    CHECK(ev_dx == -3 && ev_dy == 5 && ev_btn == 1, "bare DualPoint reports the shared buttons");
    bytes(release, sizeof(release));
    CHECK(ev_btn == 0, "bare DualPoint releases the shared buttons");
    for (i = 0; i < 2; i++) {
        ev_reset();
        alps_frame(0xF8, 0, 0, i ? 0 : 127, 0, 1);
        alps_frame(0xF8, 0, 0, i ? 127 : 0, 0, 0);
        CHECK(ev_btn == 0 && ev_clicks[0] == 1,
              "exactly one left down and up across pad and stick packets");
    }

    test_alps_middle();

    ev_reset();
    ps2tp_stats(&bad0);
    bytes(short_pad, sizeof(short_pad));
    alps_frame(0xF8, 391, 563, 40, 0, 0);
    ps2tp_stats(&bad1);
    CHECK(bad1 == bad0 + 1 && pad->nprev == 1 && pad->prev[0].x == 391, "resync on header after lost bytes");

    bytes(short_pad, sizeof(short_pad));
    run(41);
    ps2tp_stats(&bad0);
    bytes(tail, sizeof(tail));
    ps2tp_stats(&bad1);
    CHECK(bad1 > bad0 && pos == 0, "40 ms inter-byte limit discards a stale partial frame");

    bytes(short_pad, sizeof(short_pad));
    run(45);
    ev_reset();
    bytes(bare, sizeof(bare));
    CHECK(!ev_n, "ignore bare packet while out of sync");
    alps_frame(0xF8, 0, 0, 0, 0, 0);
    bytes(bare, sizeof(bare));
    CHECK(ev_dx == -3 && ev_dy == 5, "accept bare packet once synchronized");
}

static void test_alps_interleave(void)
{
    const u8 stuffed[] = {0xCF, 7, 0x18, 0x3F, 0xFE, 0x80, 0x1F, 5, 60};
    const u8 bad_tail[] = {0xCF, 0, 0, 0x0F, 0x80, 0};
    const u8 invalid_header = 0x80;
    const u8 tecra_header = 0xFF;
    u32 good0, bad0, bad1;
    if (!alps_test_probe(0x62, 0x02, 0x14, 1, "interleaved")) return;
    ev_reset();
    bytes(stuffed, 6);
    CHECK(!ev_n, "interleaved packet waits at six bytes");
    bytes(stuffed + 6, 3);
    CHECK(ev_dx == -2 && ev_dy == 128 && ev_btn == 7 && pad->nprev == 1 &&
          pad->prev[0].x == 391 && pad->prev[0].y == 133, "stuffed motion without buttons then completed pad");

    good0 = ps2tp_stats(NULL);
    alps_frame(0xCF, 0, 0, 0, 0, 0x0F);
    run(19);
    CHECK(ps2tp_stats(NULL) == good0 && pad->nprev == 1, "final six-byte packet waits for 20 ms");
    run(1);
    CHECK(ps2tp_stats(NULL) == good0 + 1 && pad->nprev == 0 && ev_btn == 7, "idle flush of the final packet");

    good0 = ps2tp_stats(&bad0);
    alps_frame(0xCF, 0, 0, 0, 0, 0x0F);
    alps_frame(0xDF, 0, 0, 0, 0, 1);
    CHECK(ps2tp_stats(NULL) == good0 + 2 && ev_btn == 1, "seventh byte is the next pad header");
    bytes(bad_tail, sizeof(bad_tail));
    run(20);
    ps2tp_stats(&bad1);
    CHECK(bad1 == bad0 + 1 && ev_btn == 1, "idle flush rejects bad tail");
    alps_frame(0xCF, 0, 0, 0, 0, 0);
    CHECK(!ev_btn, "resync after invalid interleaved tail");

    good0 = ps2tp_stats(&bad0);
    bytes(bad_tail, sizeof(bad_tail));
    alps_frame(0xCF, 0, 0, 0, 0, 2);
    ps2tp_stats(&bad1);
    CHECK(ps2tp_stats(NULL) == good0 + 1 && bad1 == bad0 + 1 && ev_btn == 2, "bad tail before next valid header");

    good0 = ps2tp_stats(&bad0);
    alps_frame(0xCF, 0, 0, 0, 0, 7);
    bytes(&invalid_header, 1);
    ps2tp_stats(&bad1);
    CHECK(ps2tp_stats(NULL) == good0 && bad1 == bad0 + 1 && !pos && ev_btn == 2,
          "invalid high seventh byte discards the held packet");

    if (alps_test_probe(0x52, 0x01, 0x14, 1, "Tecra interleaved")) {
        ev_reset();
        bytes(&tecra_header, 1);
        bytes(stuffed + 1, sizeof(stuffed) - 1);
        CHECK(ev_dx == -2 && ev_dy == 128 && ev_btn == 7, "52 01 14 accepts embedded stick motion");
    }
}

int main(int argc, char **argv)
{
    if (argc > 1) verbose = atoi(argv[1]);
    if (argc < 3 || strcmp(argv[2], "alps")) {
        test_synaptics();
        test_hpmini();
        test_elan();
    }
    test_alps_detection();
    test_alps_pad();
    test_alps_special();
    test_alps_stick();
    test_alps_interleave();
    printf("ps2: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
