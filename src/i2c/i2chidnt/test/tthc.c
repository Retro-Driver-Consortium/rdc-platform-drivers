/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * tthc.c - thc.c against a model of the registers (record 0010, section 8).
 * The model and the driver have one source for what Intel's pages do not say:
 * this shows that the driver keeps its own rules, not that hardware does.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define THC_RD(t, off)      ModelRead(off)
#define THC_WR(t, off, v)   ModelWrite(off, v)
#define THC_BARRIER()       ModelBarrier()
void ModelBarrier(void);
unsigned long ModelRead(unsigned long off);
void ModelWrite(unsigned long off, unsigned long v);
#include "thc.c"

static int checks, fails;
static void Check(int ok, int line, const char *what)
{
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL line %d: %s\n", line, what);
    }
}
#define CHECK(c, what) Check((c) != 0, __LINE__, what)

/* ---- model ---- */

#define REPORT_LENGTH 700

static struct {
    ULONG r[0x400], ic[64], config[64];
    ULONG now, us;
    ULONG accesses, goneAt, absentAt, readyAt, writes, dmaOff, outside, live, early, bad;
    int swWork;
    /* the device */
    UCHAR frames[64][4200];
    ULONG lengths[64], first, count;
    UCHAR last[4200];
    ULONG lastLength, resets, powers, sent;
    BOOLEAN resetPending, silent, nak, never, longAnswer;
    ULONG resetDelay, resetAt;
    /* faults */
    BOOLEAN noQuiet, rxStuck, noTxDone, noSwDone, goStuck, noBack, masterStuck, badEnd;
    ULONG lateBy, lateAt;               /* the write back of an entry arrives that much later */
    ULONG lateTable, lateWord;
    ULONG endless;
    UCHAR abortWhy;
    BOOLEAN firmwareRx, rx1Runs, configDead, answerBadEnd, batch, ones, locked;
    BOOLEAN relaxedStuck, idleSeen;
    BOOLEAN txRuns, addressStuck, graphicsOdd, registersDead;
    ULONG leaveAt, abortAt, holdInside;
    ULONG lag;                          /* engines and cycles end that much later */
    ULONG pioAt, txAt, rxEnd;
    ULONG inputLength, descriptors, oddDescriptor, shortBy;
    BOOLEAN order;                      /* the log of writes runs */
    ULONG log[256], logs;
} m;

/* one write in the log: where, or which register of the I2C block */
#define L_CONFIG    0x10000UL
#define L_IC        0x20000UL
static void Log(ULONG what)
{
    if (m.order && m.logs < 256) m.log[m.logs++] = what;
}

static UCHAR *Block;                    /* what the driver was given, with a page before and behind */
static UCHAR *Given;
static ULONG allocations, releases, keeps;
static THC *T;

#define G(a) m.r[((a) - 0x1000) / 4]

UCHAR *ThcAllocate(void *Pdo, ULONG Bytes, ULONGLONG *Physical)
{
    (void)Pdo;
    allocations++;
    memset(Block, 0xEE, M_SIZE + 3 * PAGE);
    Given = (UCHAR *)(((ULONG)Block + 2 * PAGE - 1) & ~(ULONG)(PAGE - 1));
    memset(Given, 0, Bytes);
    *Physical = (ULONG)Given;
    return Given;
}

void ThcRelease(void *Pdo, ULONG Bytes, UCHAR *Memory, ULONGLONG Physical)
{
    (void)Pdo; (void)Bytes; (void)Memory; (void)Physical;
    releases++;
}

void ThcKeep(void *Pdo) { (void)Pdo; keeps++; }

static BOOLEAN OutsideWhole(void)
{
    const UCHAR *p;

    if (Given == NULL) return TRUE;
    for (p = Block; p < Given; p++) if (*p != 0xEE) return FALSE;
    for (p = Given + M_SIZE; p < Block + M_SIZE + 2 * PAGE; p++) if (*p != 0xEE) return FALSE;
    return TRUE;
}

static UCHAR *Target(ULONG at, ULONG len)
{
    if (!(m.config[1] & 4)) {
        m.dmaOff++;
        return NULL;
    }
    if (at < (ULONG)Given || at + len > (ULONG)Given + M_SIZE) {
        m.outside++;
        return NULL;
    }
    return (UCHAR *)at;
}

static void Descriptor(UCHAR *d)
{
    static const USHORT v[] = { 30, 0x0100, REPORT_LENGTH, 0x0021, 0x0024, 260, 0, 0, 0x0022, 0x0023, 0x056A, 0x53F3, 1, 0, 0 };
    memcpy(d, v, 30);
    if (m.inputLength) {
        d[10] = (UCHAR)m.inputLength;
        d[11] = (UCHAR)(m.inputLength >> 8);
    }
    if (++m.descriptors == m.oddDescriptor) d[22] ^= 1;
}

static void DeviceWrite(const UCHAR *p, ULONG n)
{
    memcpy(m.last, p, n < sizeof(m.last) ? n : sizeof(m.last));
    m.lastLength = n;
    m.sent++;
    if (n >= 4 && GET16(p) == 0x22) {
        if ((p[3] & 15) == 1) {
            m.resets++;
            m.first = m.count = 0;
            m.resetPending = TRUE;
            m.resetAt = m.now + m.resetDelay;
            if (m.leaveAt) m.leaveAt = m.now + 100;
        }
        if ((p[3] & 15) == 8) m.powers++;
    }
}

static BOOLEAN Line(void)
{
    return (BOOLEAN)(m.endless || m.count || (m.resetPending && !m.never && (LONG)(m.now - m.resetAt) >= 0));
}

static void Frame(ULONG len, UCHAR fill);

static ULONG DeviceInput(UCHAR *p)
{
    ULONG n;

    if (m.resetPending && !m.never && (LONG)(m.now - m.resetAt) >= 0) {
        m.resetPending = FALSE;
        if (m.batch) Frame(10, 0x44);
        p[0] = p[1] = 0;
        return 2;
    }
    if (m.count) {
        n = m.lengths[m.first % 64];
        memcpy(p, m.frames[m.first % 64], n);
        m.first++;
        m.count--;
        return n;
    }
    p[0] = p[1] = m.ones ? 0xFF : 0;
    return 2;
}

static void Frame(ULONG len, UCHAR fill)
{
    ULONG at = (m.first + m.count++) % 64;

    memset(m.frames[at], fill, len);
    m.frames[at][0] = (UCHAR)len;
    m.frames[at][1] = (UCHAR)(len >> 8);
    m.lengths[at] = len;
}

static BOOLEAN Aborts(void)
{
    if (!m.nak) return FALSE;
    m.ic[0x80 / 4] = m.abortWhy;
    G(0x1024) |= INT_ABORT;
    return TRUE;
}

/* the answer to a write of n bytes, or -1 */
static int Answer(const UCHAR *w, ULONG n, UCHAR *out)
{
    ULONG i, reg = GET16(w);

    if (reg == 0x20) {
        Descriptor(out);
        return 30;
    }
    if (reg == 0x21) {
        for (i = 0; i < REPORT_LENGTH; i++) out[i] = (UCHAR)(i * 7);
        return REPORT_LENGTH;
    }
    if (reg == 0x24) return (int)DeviceInput(out);
    if (reg == 0x22 && n >= 4 && (w[3] & 15) == 2) {
        i = m.longAnswer ? 40 : 6;
        memset(out, 0x77, i);
        out[0] = (UCHAR)i;
        out[1] = 0;
        return (int)i;
    }
    return -1;
}

static BOOLEAN Scatter(ULONG table, const UCHAR *p, ULONG len)
{
    ULONG i, part, left = len, *e, at;
    UCHAR *to;

    len -= m.shortBy;
    left = len;
    for (i = 0; i < 16; i++) {
        e = (ULONG *)Target(table + i * 16, 16);
        if (e == NULL) return FALSE;
        at = (e[0] << 10) | 0;
        part = e[2] & 0xFFFFFF;
        if (part > left) part = left;
        to = Target(at, part);
        if (to == NULL) return FALSE;
        memcpy(to, p, part);
        p += part;
        left -= part;
        if (m.noBack) ;
        else if (m.lateBy) {
            m.lateAt = m.now + m.lateBy;
            m.lateTable = table + i * 16 + 8;
            m.lateWord = part | 1UL << 24;
        } else e[2] = part | (m.badEnd ? 0 : 1UL << 24);
        if (!left) return TRUE;
    }
    return FALSE;
}

static void Pio(void)
{
    ULONG c = G(SEQ_CONTROL), n = c >> 16, reg = G(SEQ_DATA0);
    UCHAR b[1100];
    int err = 0;

    if (m.lag) {
        if (!m.pioAt) m.pioAt = m.now + m.lag;
        if (m.now < m.pioAt) return;
        m.pioAt = 0;
    }
    memset(b, 0, sizeof(b));
    switch ((c >> 8) & 0xFF) {
    case 0x12:
        G(SEQ_DATA1) = reg == 0x9C ? m.ic[0x6C / 4] & 1 : m.ic[reg / 4];
        break;
    case 0x13:
        m.ic[reg / 4] = G(SEQ_DATA1);
        break;
    case 0x1C:
        if (Aborts()) {
            err = 2;
        } else {
            if (Answer((UCHAR *)&reg, 2, b) < 0) err = 2;
            memcpy(&G(SEQ_DATA1), b, (n + 3) & ~3UL);
        }
        break;
    default:
        err = 2;
    }
    if (m.goStuck) return;
    G(SEQ_CONTROL) &= ~1UL;
    G(SEQ_STATUS) = 1 | err;
}

static void Step(void)
{
    UCHAR b[4200];
    ULONG c, *e, n;
    UCHAR hw, sw;

    if (m.leaveAt > 1 && (LONG)(m.now - m.leaveAt) >= 0) ThcLeave(T, TRUE);
    if (m.abortAt && (LONG)(m.now - m.abortAt) >= 0) {
        G(INT_STATUS) |= INT_ABORT;
        m.ic[0x80 / 4] = m.abortWhy;
        m.abortAt = 0;
    }
    if (m.holdInside && (LONG)(m.now - m.holdInside) >= 0) {
        m.holdInside = 0;
        T->Inside--;
    }
    if (m.lateAt && (LONG)(m.now - m.lateAt) >= 0) {
        e = (ULONG *)Target(m.lateTable, 4);
        if (e) *e = m.lateWord;
        m.lateAt = 0;
    }
    if ((G(CONTROL) & 2) && !m.noQuiet) G(CONTROL) |= 4;
    if (G(SEQ_CONTROL) & 1) Pio();
    if ((G(TX_CONTROL) & 1) && m.now >= m.txAt) {
        e = (ULONG *)Target(G(TX_TABLE), 16);
        if (e && !(e[2] & 0x01000000UL)) m.bad++;
        if (e && !Aborts() && Target(e[0] << 10, e[2] & 0xFFFFFF)) {
            DeviceWrite((UCHAR *)(e[0] << 10), e[2] & 0xFFFFFF);
            if (!m.noTxDone) G(TX_STATUS) |= 1;
        }
        G(TX_CONTROL) &= ~1UL;
        G(TX_STATUS) &= ~8UL;
    }
    if ((G(RXSW + RX_DMA) & 1) && m.swWork) {
        m.swWork = 0;
        c = G(RXSW + RX_CONTROL);
        memset(b, 0, sizeof(b));
        if (!Aborts()) {
            ULONG w[2];
            int got;

            w[0] = G(SEQ_DATA0);
            w[1] = G(SEQ_DATA1);
            got = Answer((UCHAR *)w, c >> 26, b);
            n = c & 0x00800000UL ? GET16(b) : G(SW_LENGTH) & 0xFFFF;
            if (got < 0 || n == 0) G(RXSW + RX_STATUS) |= 2;
            else if (m.badEnd = m.answerBadEnd, Scatter(G(RXSW), b, n) && !m.noSwDone) G(RXSW + RX_STATUS) |= 1;
        }
    }
    c = G(RX2 + RX_DMA);
    if ((c & 1) && !(G(CONTROL) & 2) && !(G(RX2 + RX_STATUS) & 0xA) && !(G(INT_STATUS) & INT_ABORT) && Line()) {
        hw = (UCHAR)(c >> 8);
        sw = (UCHAR)(c >> 16);
        if (hw == sw) {
            G(RX2 + RX_STATUS) |= 8;
        } else {
            n = DeviceInput(b);
            if (Scatter(G(RX2) + (hw & 0x7F) * 256, b, n)) {
                hw = (UCHAR)((hw & 0x7F) == 15 ? (hw & 0x80) ^ 0x80 : hw + 1);
                G(RX2 + RX_DMA) = (c & ~0xFF00UL) | (ULONG)hw << 8;
            } else {
                G(RX2 + RX_STATUS) |= 2;
            }
        }
    }
}

static BOOLEAN Armed(ULONG slot)
{
    const ULONG *e = (const ULONG *)(Given + M_RX_TABLES + slot * 256);

    return (BOOLEAN)(e[0] == ((ULONG)Given + M_FRAMES + slot * FRAME_ROOM) >> 10 && e[2] == (FRAME_ROOM | 0x01000000UL) &&
                     GET16(Given + M_FRAMES + slot * FRAME_ROOM) == 0xFFFF);
}

static BOOLEAN Access(void)
{
    m.accesses++;
    if (m.absentAt && m.accesses == m.absentAt) T->Absent = T->Dead = TRUE;  /* as ThcGone, which then waits for this one */
    return (BOOLEAN)(m.goneAt && m.accesses >= m.goneAt);
}

unsigned long ModelRead(unsigned long off)
{
    ULONG v;

    if (Access() || m.registersDead || m.now < m.readyAt) return 0xFFFFFFFFUL;
    v = G(off);
    m.idleSeen = (BOOLEAN)(off == RXSW + RX_STATUS && !(G(RXSW + RX_DMA) & 1));
    if (off == RX1 + RX_DMA && m.rx1Runs) v |= 1;
    if (off == RX2 + RX_DMA && m.locked) v |= DMA_NOT_SW;
    if (off == TX_CONTROL && m.txRuns) v |= 1;
    if (off == RXSW && m.addressStuck) v ^= 0x1000;
    if (off == RX2 + RX_GFX_BELL && m.graphicsOdd) v ^= 0x1000;
    if (off == RX1 + RX_STATUS || off == RX2 + RX_STATUS || off == RXSW + RX_STATUS) {
        v |= (G(off - 4) & 1) << 8;
        if (off == RX2 + RX_STATUS && (m.rxStuck || m.now < m.rxEnd || (m.firmwareRx && !(m.config[1] & 4)))) v |= 0x100;
    }
    return v;
}

/* The driver goes on to the memory: an answer is there only when a register was
   read after the one that showed its engine at rest. */
void ModelBarrier(void)
{
    if (m.idleSeen) m.bad++;
}

void ModelWrite(unsigned long off, unsigned long v)
{
    ULONG old;

    if (Access()) return;
    m.writes++;
    if (off < SEQ_CONTROL || off > 0x1088) Log(off);
    else if (off == SEQ_CONTROL && (v & 0xFF01) == (0x1300 | 1)) Log(L_IC | G(SEQ_DATA0));
    old = G(off);
    switch (off) {
    case CONTROL:
        if ((old & 2) && !(v & 2)) {
            if (!(old & 4)) m.early++;
            old &= ~4UL;
        }
        G(off) = (v & 0xC300001BUL) | (old & 4) | CTL_SUPPORTED;
        return;
    case INT_STATUS: case ERR_CAUSE: case RX1 + RX_STATUS: case RX2 + RX_STATUS: case RXSW + RX_STATUS:
        G(off) = old & ~v;
        return;
    case TX_STATUS:
        G(off) = old & ~(v & 7);
        return;
    case SEQ_STATUS:
        G(off) = old & ~(v & 3);
        return;
    case SEQ_CONTROL:
        if ((old & 1) || (G(SEQ_STATUS) & 9)) m.live++;
        if (v & 1) G(SEQ_STATUS) |= 8;
        break;
    case TX_CONTROL:
        if (v & 1) {
            if (G(TX_STATUS) & 15) m.bad++;
            if ((G(CONTROL) & 6) != 6) m.bad++;     /* the input is held from before the write */
            m.txAt = m.now + m.lag;
            G(TX_STATUS) |= 8;
        }
        break;
    case RX1 + RX_DMA: case RX2 + RX_DMA: case RXSW + RX_DMA:
        if ((v & 1) && !(old & 1)) {
            if (G(off + 4) & 0x3F) m.bad++;
            if (off == RXSW + RX_DMA) {
                m.swWork = 1;
                if (!(G(CONTROL) & 4) || (G(RX2 + RX_DMA) & 1)) m.bad++;
            }
        }
        if (v & DMA_REWIND) {
            if (old & 1) m.live++;
            v &= 0x7F0000FFUL;
            old = 0;
        }
        if ((old & 1) && !(v & 1) && off == RX2 + RX_DMA && m.lag) m.rxEnd = m.now + m.lag;
        v = (v & ~0xFF00UL) | (old & 0xFF00);
        /* a slot that the driver's pointer gives to the engine is ready for it */
        if (off == RX2 + RX_DMA && (v & 1)) {
            ULONG i, sw = (v >> 16) & 15;
            for (i = 0; i < 16; i++)
                if ((!(old & 1) || i == ((sw - 1) & 15)) && !Armed(i)) m.bad++;
        }
        break;
    case TX_TABLE: case RX1: case RX2: case RXSW: case RX2 + RX_CONTROL: case RXSW + RX_CONTROL:
        if (G(off == TX_TABLE ? TX_CONTROL : (off & ~0xFUL) + RX_DMA) & 1) m.live++;
        break;
    }
    if (off >= SEQ_DATA0 && off <= 0x1088 && (G(SEQ_CONTROL) & 1)) m.live++;
    G(off) = v;
}

void OsStallUs(ULONG Us)
{
    m.us += Us;
    if (m.us >= 1000) {
        m.us -= 1000;
        m.now++;
    }
    Step();
}

void OsSleepMs(ULONG Ms)
{
    while (Ms--) {
        m.now++;
        Step();
    }
}

ULONG OsTimeMs(void) { return m.now; }

ULONG OsPciRead(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off, int Size)
{
    ULONG v = m.config[Off / 4] >> ((Off & 3) * 8);

    (void)Bus; (void)Dev; (void)Fn;
    if (Access()) return 0xFFFFFFFFUL;
    if (m.configDead) return 0xFFFFFFFFUL;
    return Size == 1 ? v & 0xFF : Size == 2 ? v & 0xFFFF : v;
}

void OsPciWrite(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off, ULONG Val, int Size)
{
    ULONG mask = (Size == 2 ? 0xFFFFUL : 0xFFFFFFFFUL) << ((Off & 3) * 8);

    (void)Bus; (void)Dev; (void)Fn;
    if (Access()) return;
    Log(L_CONFIG | (Off == 4 ? Off | (Val & 4) << 8 : Off));
    if (Off == 4 && (Val & 4)) {            /* from here on the engines reach memory: all they hold is the driver's */
        ULONG i, at[] = { TX_TABLE, RX1, RX2, RXSW, RX1 + RX_GFX_TAIL, RX1 + RX_GFX_BELL, RX2 + RX_GFX_TAIL, RX2 + RX_GFX_BELL };
        for (i = 0; i < 8; i++)
            if (!Given || G(at[i]) < (ULONG)Given || G(at[i]) >= (ULONG)Given + M_SIZE) m.bad++;
        for (i = 0; i < 16; i++) if (!Given || !Armed(i)) m.bad++;
    }
    if (Off == 4 && m.masterStuck) Val |= 4;
    if (Off == 0x48 && m.relaxedStuck) Val |= 0x10;
    m.config[Off / 4] = (m.config[Off / 4] & ~mask) | (Val << ((Off & 3) * 8));
}

int UsbMemCmp(const void *A, const void *B, ULONG Len) { return memcmp(A, B, Len); }
void UsbMemCpy(void *A, const void *B, ULONG Len) { memcpy(A, B, Len); }
void UsbMemSet(void *A, int V, ULONG Len) { memset(A, V, Len); }
static ULONG told;
static char toldWhy[40];
void UsbLog(ULONG Level, const char *Fmt, ...)
{
    va_list a;
    const char *why;
    (void)Level;
    if (!strstr(Fmt, "not started: %s")) return;
    va_start(a, Fmt);
    va_arg(a, unsigned);
    why = va_arg(a, const char *);
    va_end(a);
    told++;
    strncpy(toldWhy, why, sizeof(toldWhy) - 1);
}

/* ---- cases ---- */

static THC_FIRMWARE fw = { 0x0A, 0x20, 400000, 0x80, 0x90, 0, 0, 0, 0 };
static int Pdos[2];

static void Fresh(void)
{
    memset(Functions, 0, sizeof(Functions));
    memset(&m, 0, sizeof(m));
    allocations = releases = keeps = 0;
    Given = NULL;
    m.now = 5000;
    m.abortWhy = 1;
    G(CONTROL) = CTL_SUPPORTED | 6;
    G(RX1 + RX_DMA) = G(RX2 + RX_DMA) = 0x40000000UL;
    G(TX_CONTROL) = 0x00800000UL;
    m.config[0] = 0xA8488086UL;
    m.config[1] = 0x00100002UL;
    m.config[4] = 0xF0000004UL;
    m.config[13] = 0x40;
    m.config[16] = 0x00000010UL;            /* PCI Express at 40h, Relaxed Ordering on */
    m.config[18] = 0x00000010UL;
    T = ThcAssign((UCHAR *)0x1000, 0xF0000000UL, 0x8000, 0x80, 0xA848, &Pdos[0]);
}

static void Clean(int line)
{
    Check(!m.dmaOff && !m.outside && !m.live && !m.early && !m.bad && OutsideWhole(), line, "no rule of the engine broken");
}

static BOOLEAN Running(void)
{
    Fresh();
    return (BOOLEAN)(T != NULL && ThcStart(T, &fw));
}

static void Wait(ULONG ms) { OsSleepMs(ms); }

static int Get(UCHAR *b, ULONG n)
{
    return ThcPending(T) ? ThcInput(T, b, n) : I2C_IDLE;
}

static const UCHAR reset[4] = { 0x22, 0, 0, 1 };

/* Section 7 of the record: the writes of a start, of a stop and of one slot,
   in their order. The I2C block by the offset of its register. */
static void Orders(void)
{
    static const ULONG start[] = {
        L_CONFIG | 4,                                       /* 1: bus mastering off */
        INT_ENABLE, CONTROL,                                /* 2, 3 */
        RX1 + RX_DMA, RX2 + RX_DMA, RXSW + RX_DMA, TX_CONTROL,  /* 4 */
        L_CONFIG | 0x48,                                    /* Relaxed Ordering */
        INT_STATUS, ERR_CAUSE, RX1 + RX_STATUS, RX2 + RX_STATUS, RXSW + RX_STATUS, TX_STATUS, /* 5 */
        SEQ_I2C, CONTROL,                                   /* 6 */
        L_IC | 0x6C, L_IC | IC_TAR, L_IC | IC_FS_HIGH, L_IC | IC_FS_LOW, L_IC | IC_CON, /* 7 */
        L_IC | IC_INTR_MASK, L_IC | IC_RX_TL, L_IC | IC_TX_TL, L_IC | IC_DMA_CR, L_IC | IC_DMA_TDLR,
        L_IC | IC_DMA_RDLR, L_IC | 0x6C,
        TSEQ1, DEVINT_CFG, LIMITS,                          /* 8 */
        TX_TABLE + 4, TX_TABLE, RX1 + 4, RX1, RX2 + 4, RX2, RXSW + 4, RXSW, /* 9 */
        RX1 + RX_GFX_TAIL + 4, RX1 + RX_GFX_TAIL, RX1 + RX_GFX_BELL + 4, RX1 + RX_GFX_BELL,
        RX2 + RX_GFX_TAIL + 4, RX2 + RX_GFX_TAIL, RX2 + RX_GFX_BELL + 4, RX2 + RX_GFX_BELL,
        RX1 + RX_CONTROL, RX2 + RX_CONTROL, RXSW + RX_CONTROL, TX_CONTROL,
        INT_ENABLE,                                         /* 10 */
        RX1 + RX_DMA, RX2 + RX_DMA, RXSW + RX_DMA,          /* 11 */
        L_CONFIG | 0x404,                                   /* 12: on */
    };
    static const ULONG stop[] = {
        INT_ENABLE, CONTROL, RX1 + RX_DMA, RX2 + RX_DMA, RXSW + RX_DMA, TX_CONTROL, L_CONFIG | 4
    };
    ULONG i, n = sizeof(start) / sizeof(start[0]);
    UCHAR b[16];

    Fresh();
    m.order = TRUE;
    CHECK(ThcStart(T, &fw), "starts");
    for (i = 0; i < n && m.log[i] == start[i]; i++) ;
    CHECK(i == n, "the writes of a start up to bus mastering, in their order");
    if (i != n) printf("  write %lu is %lx, not %lx\n", i, m.log[i], start[i]);
    CHECK(m.logs > n + 6 && m.log[m.logs - 1] == CONTROL && m.log[m.logs - 2] == RX2 + RX_DMA, "the input engine, then quiesce off, are the last");
    for (i = n; i < m.logs && m.log[i] != (L_CONFIG | 4); i++) ;
    CHECK(i == m.logs, "and bus mastering stays on");
    Frame(10, 1);
    Wait(3);
    m.logs = 0;
    Get(b, 16);
    CHECK(m.logs == 1 && m.log[0] == RX2 + RX_DMA, "a slot goes back with one write");
    m.logs = 0;
    CHECK(ThcStop(T), "stops");
    n = sizeof(stop) / sizeof(stop[0]);
    for (i = 0; i < n && m.log[i] == stop[i]; i++) ;
    CHECK(i == n && m.logs == n, "the writes of a stop, in their order");
    Clean(__LINE__);
}

static void Starts(void)
{
    ULONG i, all, before;
    UCHAR b[16];

    CHECK(Running(), "the function starts");
    CHECK(m.config[1] & 4, "bus mastering is on");
    CHECK(m.config[1] & 0x400, "INTx is off");
    CHECK(!(m.config[18] & 0x10), "Relaxed Ordering is off");
    CHECK(!(G(INT_ENABLE) >> 31) && (G(INT_ENABLE) & 0x295F1000UL) == 0x295F1000UL, "local enables on, the global one off");
    CHECK(G(RX2 + RX_GFX_TAIL) == (ULONG)Given + M_SPILL && G(RX2 + RX_GFX_BELL) == (ULONG)Given + M_SPILL, "the graphics path ends in the buffer");
    CHECK(m.powers == 1 && m.resets == 0, "power on, and no reset of its own");
    CHECK(m.ic[1] == 0x0A && m.ic[0] == 0x665 && m.ic[7] == 0x80 && m.ic[8] == 0x90 && (m.ic[27] & 1), "the I2C block");
    Clean(__LINE__);
    for (i = 0, all = 0; i < 256; i++) {
        const ULONG *e = (const ULONG *)(Given + M_RX_TABLES + i * 16);
        all += i % 16 ? e[0] == ((ULONG)Given + M_SPILL) >> 10 && e[2] == PAGE
                      : e[0] == ((ULONG)Given + M_FRAMES + i / 16 * FRAME_ROOM) >> 10 && e[2] == (FRAME_ROOM | 0x01000000UL);
    }
    CHECK(all == 256, "every entry has its place in the buffer");
    CHECK(ThcStop(T) && !(m.config[1] & 4), "a stop");
    CHECK(ThcStop(T), "a second stop finds nothing to do");
    for (i = 0; i < 8; i++) {
        memset(m.r, 0, sizeof(m.r));            /* D3 took the state */
        G(CONTROL) = CTL_SUPPORTED | 6;
        memset(m.ic, 0, sizeof(m.ic));
        CHECK(ThcStart(T, NULL), "a start again");
        CHECK(ThcStop(T), "and its stop");
    }
    CHECK(allocations == 1 && !releases, "nine starts, one buffer");
    ThcDetach(T);
    CHECK(ThcAssign((UCHAR *)0x1000, 0xF0000000UL, 0x8000, 0x80, 0xA848, &Pdos[1]) == NULL, "another device object: no start");
    CHECK(ThcAssign((UCHAR *)0x1000, 0xF0000000UL, 0x8000, 0x80, 0xA848, &Pdos[0]) == T && ThcStart(T, &fw) && allocations == 1,
          "the same function after a removal: the same buffer");
    Clean(__LINE__);

    /* what firmware left */
    Fresh();
    G(INT_STATUS) = 0x5F7E8000UL;
    G(ERR_CAUSE) = ERR_CLEAR;
    G(RX2 + RX_STATUS) = 0x3F;
    G(TX_STATUS) = 7;
    G(SEQ_STATUS) = 3;
    G(RX2 + RX_DMA) |= 1;
    G(RX2) = 0x12345000UL;
    G(RX2 + RX_GFX_BELL) = 0x77777000UL;
    m.config[1] |= 4;
    CHECK(ThcStart(T, &fw), "stale status and a running engine");
    Clean(__LINE__);
    Fresh();
    G(RX2 + RX_DMA) |= 1;
    m.firmwareRx = TRUE;
    m.config[1] |= 4;
    CHECK(!ThcStart(T, &fw) && ThcDead(T) && !(m.config[1] & 4) && !allocations, "an engine that needs memory to end is not taken over");
    CHECK(!ThcStart(T, &fw), "nor later");

    /* no start, nothing written */
    Fresh();
    G(CONTROL) = 6;
    told = 0;
    CHECK(!ThcStart(T, &fw) && !m.writes && told == 1 && strstr(toldWhy, "not supported"), "a port that is not supported");
    Fresh();
    m.goneAt = 1;
    CHECK(!ThcStart(T, &fw) && !m.writes && !ThcDead(T), "all ones at the first read");
    m.goneAt = 0;
    CHECK(ThcStart(T, &fw), "and there a moment later");
    Fresh();
    m.registersDead = TRUE;
    told = 0;
    before = m.now;
    CHECK(!ThcStart(T, &fw) && !m.writes && !ThcDead(T) && told == 1 && strstr(toldWhy, "do not answer"), "only its registers do not answer yet");
    CHECK(m.now - before >= 1000 && m.now - before < 1100, "it is asked for a second");
    m.registersDead = FALSE;
    told = 0;
    CHECK(!ThcStart(T, NULL) && !told, "no wake starts it: there is no child for it");
    CHECK(ThcStart(T, &fw), "and then they do");
    Fresh();
    m.readyAt = m.now + 900;
    CHECK(ThcStart(T, &fw), "registers that answer late at the first start");
    ThcLeave(T, TRUE);
    ThcStop(T);
    ThcLeave(T, FALSE);
    m.readyAt = m.now + 900;
    before = m.now;
    told = 0;
    CHECK(!ThcStart(T, NULL) && m.now == before && !told, "a later start does not wait, and is not told");
    m.readyAt = 0;
    Fresh();
    m.config[4] = 0xF1000004UL;
    told = 0;
    CHECK(!ThcStart(T, &fw) && !m.writes && !ThcDead(T) && told == 1 && strstr(toldWhy, "its place"), "a BAR that has moved: no register is touched");
    m.config[4] = 0xF0000004UL;
    CHECK(ThcStart(T, &fw), "and moved back");
    Fresh();
    m.config[0] = 0xA8498086UL;
    CHECK(!ThcStart(T, &fw) && !m.writes, "another function in its place");

    /* each fault */
#define BAD(field, what) Fresh(); m.field = TRUE; CHECK(!ThcStart(T, &fw) && !(m.config[1] & 4), what); Clean(__LINE__)
    Fresh();
    G(CONTROL) = CTL_SUPPORTED;
    m.noQuiet = TRUE;
    CHECK(!ThcStart(T, &fw) && ThcDead(T) && !(m.config[1] & 4), "no quiesce");
    m.noQuiet = FALSE;
    CHECK(!ThcStart(T, &fw), "and dead from then on");
    Clean(__LINE__);
    BAD(rxStuck, "an engine that stays active");
    BAD(rx1Runs, "a START bit that stays");
    BAD(txRuns, "one of the write engine");
    BAD(locked, "an input engine that firmware took from the device");
    BAD(answerBadEnd, "an answer without an end mark");
    Fresh();
    m.relaxedStuck = TRUE;
    CHECK(!ThcStart(T, &fw) && !keeps, "Relaxed Ordering that stays on");
    Fresh();
    m.graphicsOdd = TRUE;
    CHECK(!ThcStart(T, &fw) && !(m.config[1] & 4) && !keeps, "an address of the graphics path that is neither");
    Fresh();
    m.addressStuck = TRUE;
    CHECK(!ThcStart(T, &fw) && !keeps && allocations == 1 && releases == 1, "an address that does not stay: the buffer goes back");
    m.addressStuck = FALSE;
    CHECK(ThcStart(T, &fw) && allocations == 2 && keeps == 1, "and a new one later");
    for (i = 2; i <= 3; i++) {
        Fresh();
        m.oddDescriptor = i;
        CHECK(!ThcStart(T, &fw) && !(m.config[1] & 4), "a descriptor that differs the next time");
    }
    Fresh();
    ThcLeave(T, TRUE);
    CHECK(!ThcStart(T, &fw) && !m.accesses, "no start while a sleep is on its way");
    Fresh();
    m.configDead = TRUE;
    CHECK(!ThcStart(T, &fw) && m.config[1] == 0x00100002UL, "configuration reads that fail are not written back");
    Fresh();
    m.config[16] = 0x00004001UL;            /* a list that never ends */
    CHECK(!ThcStart(T, &fw) && !(m.config[1] & 4), "a capability list without an end");
    BAD(noTxDone, "the write DMA does not report with the global enable off");
    BAD(noSwDone, "the software DMA does not report");
    BAD(noBack, "the entry does not come back");
    BAD(goStuck, "GO that stays");
    BAD(nak, "a device that does not answer");
    Fresh();
    m.masterStuck = TRUE;
    CHECK(!ThcStart(T, &fw) && !allocations, "a command register that does not take the write");
    Fresh();
    m.nak = TRUE;
    CHECK(!ThcStart(T, &fw) && !ThcDead(T), "silent once");
    m.nak = FALSE;
    CHECK(!ThcStart(T, NULL), "no start without the firmware data");
    CHECK(ThcStart(T, &fw) && allocations == 1, "and there later, in the same buffer");

    /* gone at each access, and told so at each access */
    Fresh();
    ThcStart(T, &fw);
    all = m.accesses;
    for (i = 1; i <= all; i++) {
        Fresh();
        m.goneAt = i;
        ThcStart(T, &fw);
        if (m.accesses > i + 80 || m.dmaOff || m.outside || !OutsideWhole()) break;
    }
    CHECK(i == all + 1, "all ones from each access on");
    for (i = 2; i <= all; i++) {
        Fresh();
        m.absentAt = i;
        if (ThcStart(T, &fw) || m.accesses != i || !ThcDead(T)) break;
    }
    CHECK(i == all + 1, "removed at each access: none follows");
    CHECK(Running(), "starts");
    ThcGone(T);
    all = m.accesses;
    CHECK(Get(b, 16) == I2C_IDLE && ThcTransfer(T, reset, 4, NULL, 0) == I2C_NOT_READY && !ThcStop(T) &&
          !ThcStart(T, NULL) && m.accesses == all, "nothing touches a removed function");
    CHECK(Running(), "starts");
    T->Inside++;                            /* an access between its look and the register */
    m.holdInside = m.now + 30;
    i = m.now;
    ThcGone(T);
    CHECK(m.now - i >= 30 && !T->Inside, "a removal waits for the access under way");

    /* a function that did not stop, after a sleep */
    CHECK(Running(), "starts");
    m.rxStuck = TRUE;
    CHECK(!ThcStop(T) && ThcDead(T), "dead");
    m.config[1] |= 4;                       /* PCI.sys, at D0 */
    ThcLeave(T, FALSE);
    CHECK(!(m.config[1] & 4), "gets no bus mastering back");
    CHECK(Running(), "starts");
    *(ULONG *)(Given + M_PATTERN + 8) = 0;
    CHECK(!ThcStop(T) && ThcDead(T), "a stop looks behind the buffer");

    /* two functions, one of them dead */
    CHECK(Running(), "starts");
    {
        THC *first = T, *other = ThcAssign((UCHAR *)0x1000, 0xF0000000UL, 0x8000, 0x81, 0xA848, &Pdos[1]);

        CHECK(other != NULL && other != first, "a second function");
        ThcGone(other);
        CHECK(!ThcDead(first) && ThcTransfer(first, NULL, 0, b, 1) == I2C_OK && ThcTransfer(other, NULL, 0, b, 1) == I2C_NOT_READY,
              "a dead one leaves the other alone");
        CHECK(ThcAssign((UCHAR *)0x1000, 0xF0000000UL, 0x8000, 0x82, 0xA848, &Pdos[1]) == NULL, "there is no third");
    }

    /* everything ends a little later than it was told to */
    Fresh();
    m.lag = 2;
    CHECK(ThcStart(T, &fw), "slow engines");
    Frame(10, 3);
    Wait(4);
    CHECK(Get(b, 16) == I2C_OK && b[2] == 3, "a frame");
    Frame(10, 4);
    Wait(1);
    CHECK(ThcTransfer(T, reset, 4, NULL, 0) == I2C_OK && ThcTransfer(T, NULL, 0, b, 1) == I2C_OK, "a reset and a read");
    CHECK(ThcStop(T), "a stop");
    Clean(__LINE__);
}

static void Frames(void)
{
    static const ULONG sizes[] = { 3, 4, 100, 259, 260 };
    UCHAR b[600];
    ULONG i, j, errs, oks;
    int r;

    CHECK(Running(), "starts");
    for (i = 0; i < 5; i++) {
        Frame(sizes[i], (UCHAR)(0x10 + i));
        Wait(5);
        r = Get(b, 512);
        CHECK(r == I2C_OK && GET16(b) == sizes[i] && b[2] == 0x10 + i && b[sizes[i] - 1] == 0x10 + i, "a frame of each size");
    }
    CHECK(Get(b, 512) == I2C_IDLE, "then nothing");
    for (i = 0; i < 200; i++) {                     /* both wraps, many times */
        Frame(20, (UCHAR)i);
        if (i % 3 == 0) Frame(21, (UCHAR)(i + 1));
        Wait(4);
        r = Get(b, 512);
        if (r != I2C_OK || b[0] != 20 || b[2] != (UCHAR)i) break;
        if (i % 3 == 0 && (Get(b, 512) != I2C_OK || b[0] != 21)) break;
    }
    CHECK(i == 200, "in order around the ring");
    Clean(__LINE__);

    /* too long for the client, and a length that lies */
    Frame(300, 1);
    Frame(9, 2);
    Wait(5);
    for (i = 0, errs = 0; i < 8; i++) errs += Get(b, 512) == I2C_ERR;
    CHECK(errs == 8 && Get(b, 512) == I2C_OK && b[0] == 9, "a frame longer than the descriptor says: eight errors, then the next");
    Frame(40, 2);
    Wait(5);
    for (i = 0, errs = 0; i < 8; i++) errs += Get(b, 20) == I2C_ERR;
    CHECK(errs == 8 && Get(b, 20) == I2C_IDLE, "and so does one longer than the buffer");
    /* one read too short, with a loss told of and a frame behind it */
    Frame(10, 1);
    Wait(3);
    TakeRing(T);
    Frame(300, 2);
    Wait(3);
    TakeRing(T);
    CHECK(T->Count == 1 && T->LossAfter == 1 && ThcInput(T, b, 2) == I2C_ERR, "a read shorter than the frame before a loss");
    for (i = 0, errs = 0; i < 7; i++) errs += Get(b, 512) == I2C_ERR;
    for (i = 0; i < 100 && Get(b, 512) == I2C_IDLE; i++) Wait(1);
    CHECK(errs == 7 && i == 100 && !T->Count, "eight errors in a row, and nothing old after them");
    Frame(40, 1);
    Frame(10, 2);
    Wait(6);
    for (i = 0, errs = 0; i < 8; i++) errs += Get(b, 20) == I2C_ERR;
    CHECK(errs == 8 && Get(b, 20) == I2C_IDLE, "what stood behind it goes with it");
    Frame(12, 3);
    m.frames[(m.first + m.count - 1) % 64][0] = 13;
    Wait(5);
    CHECK(Get(b, 512) == I2C_ERR, "a length word that is not the length");
    ThcDrain(T);

    /* a device with long reports: what a client can read, and no more */
    Fresh();
    m.inputLength = 4096;
    CHECK(ThcStart(T, &fw), "starts");
    Frame(511, 1);
    Frame(512, 2);
    Wait(6);
    CHECK(Get(b, 512) == I2C_OK && GET16(b) == 511 && b[510] == 1 && Get(b, 512) == I2C_OK && GET16(b) == 512 && b[511] == 2, "511 and 512 bytes");
    for (j = 513; j <= 4096; j += 4096 - 513) {
        Frame(j, 3);
        Frame(9, 4);
        Wait(6);
        for (i = 0, errs = 0; i < 8; i++) errs += Get(b, 512) == I2C_ERR;
        CHECK(errs == 8 && Get(b, 512) == I2C_OK && b[0] == 9 && b[2] == 4, "513 and 4096: eight errors, then the next");
    }
    CHECK(!T->FaultCount, "without a restart");
    Clean(__LINE__);
    Frame(10, 1);
    Wait(3);
    *(ULONG *)(Given + M_RX_TABLES + (T->Wp & 15) * 256 + 8) = 5000 | 1UL << 24;
    CHECK(Get(b, 512) == I2C_ERR && T->FaultCount == 1, "a length that no device has: started again");
    CHECK(Running(), "starts");
    Frame(10, 1);
    Wait(3);
    G(RX2 + RX_STATUS) |= 2;
    CHECK(Get(b, 512) == I2C_ERR && T->FaultCount == 1, "a transfer error: its frame is not told");

    /* the ring full: what is in it comes, then the errors, then it runs on */
    CHECK(Running(), "starts");
    for (i = 0; i < 20; i++) Frame(10, (UCHAR)i);
    Wait(60);
    for (i = 0, oks = errs = 0; i < 60; i++) {
        r = Get(b, 512);
        if (r == I2C_OK && !errs && b[2] == (UCHAR)oks) oks++;
        else if (r == I2C_ERR) errs++;
        Wait(1);
    }
    CHECK(oks == 16 && errs == 8, "a full ring: 16 frames, 8 errors");
    Frame(10, 99);
    Wait(3);
    CHECK(Get(b, 512) == I2C_OK && b[2] == 99, "and it goes on");
    Clean(__LINE__);

    /* the queue full: the loss stands before what comes later */
    CHECK(Running(), "starts");
    for (j = 0; j < 2; j++) {
        for (i = 0; i < 12; i++) Frame(10, (UCHAR)(j * 12 + i));
        Wait(40);
        T->Deadline = m.now + 1000;
        TakeRing(T);
    }
    for (i = 0; i < 8; i++) if (Get(b, 512) != I2C_ERR) break;
    CHECK(i == 8 && Get(b, 512) == I2C_OK && b[2] == 16, "a full queue: errors first");

    /* an endless interrupt with nothing behind it */
    CHECK(Running(), "starts");
    m.endless = 1;
    for (i = 0; i < 400; i++) {
        Get(b, 512);
        Wait(1);
    }
    CHECK(T->Quiet && (G(CONTROL) & 2), "an endless empty interrupt is quiesced");
    m.endless = 0;
    Frame(10, 5);
    for (i = 0; i < 1100 && Get(b, 512) != I2C_OK; i++) Wait(1);
    CHECK(i > 500 && i < 1100 && b[2] == 5, "and let go a second later");
    Clean(__LINE__);

    /* an entry that comes late while a transfer stops the ring */
    CHECK(Running(), "starts");
    m.lateBy = 50;
    Frame(10, 0x21);
    Wait(3);
    m.lateBy = 0;
    {
        static const UCHAR ask[6] = { 0x22, 0, 0x35, 2, 0x23, 0 };
        CHECK(ThcTransfer(T, ask, 6, b, 60) == I2C_OK && Get(b, 512) == I2C_OK && b[2] == 0x21, "the frame is waited for");
    }

    /* entries that come late, or never */
    CHECK(Running(), "starts");
    m.lateBy = 50;
    Frame(10, 7);
    Wait(3);
    CHECK(Get(b, 512) == I2C_IDLE, "the pointer alone is not enough");
    Wait(60);
    CHECK(Get(b, 512) == I2C_OK && b[2] == 7, "the entry came back");
    m.lateBy = 0;
    m.noBack = TRUE;
    Frame(10, 8);
    Wait(3);
    for (i = 0; i < 1100; i++) {
        r = Get(b, 512);
        if (r == I2C_ERR) break;
        Wait(1);
    }
    CHECK(r == I2C_ERR, "an entry that never comes back: started again");
    m.noBack = FALSE;
    m.badEnd = TRUE;
    ThcDrain(T);
    CHECK(Running(), "starts");
    m.badEnd = TRUE;
    Frame(10, 8);
    Wait(3);
    CHECK(Get(b, 512) == I2C_ERR, "no end mark");
    CHECK(!m.outside && OutsideWhole(), "nothing outside");

    CHECK(Running(), "starts");
    G(RX2 + RX_DMA) = (G(RX2 + RX_DMA) & ~0xFF00UL) | 0x5500;
    CHECK(Get(b, 512) == I2C_ERR && T->Running, "a pointer that is none: started again");

    /* a write of an earlier run lands in the next: the same place */
    CHECK(Running(), "starts");
    m.lateBy = 30;
    Frame(10, 9);
    Wait(3);
    CHECK(ThcStop(T) && ThcStart(T, NULL), "stopped and started with a write under way");
    m.lateBy = 0;
    Wait(40);
    Frame(10, 11);
    Wait(3);
    CHECK(Get(b, 512) == I2C_OK && b[2] == 11 && !m.outside && OutsideWhole(), "the next frame is whole");
    *(ULONG *)(Given + M_PATTERN + 8) = 0;
    Frame(10, 12);
    Wait(3);
    Get(b, 512);
    CHECK(ThcDead(T) && !(m.config[1] & 4), "a write behind the buffer ends it");
    CHECK(Running(), "starts");
    *(ULONG *)(Given + M_PATTERN + 8) = 0;
    Frame(10, 12);
    Wait(3);
    ThcDrain(T);
    CHECK(ThcDead(T) && !(m.config[1] & 4) && !T->Running && !(G(RX2 + RX_DMA) & 1), "also when a close finds it");
}

static void Transfers(void)
{
    static const UCHAR descriptor[2] = { 0x20, 0 }, reports[2] = { 0x21, 0 };
    static const UCHAR get[6] = { 0x22, 0, 0x35, 2, 0x23, 0 };
    static const UCHAR set[9] = { 0x22, 0, 0x35, 3, 0x23, 0, 3, 0, 2 };
    static UCHAR big[4096];
    UCHAR b[REPORT_LENGTH];
    ULONG i, before;
    int r;

    CHECK(Running(), "starts");
    CHECK(ThcTransfer(T, NULL, 0, b, 1) == I2C_OK && b[0] == 30, "the device is there");
    CHECK(ThcTransfer(T, descriptor, 2, b, 30) == I2C_OK && GET16(b + 20) == 0x056A, "the HID descriptor");
    CHECK(ThcTransfer(T, reports, 2, b, REPORT_LENGTH) == I2C_OK, "the report descriptor");
    for (i = 0; i < REPORT_LENGTH && b[i] == (UCHAR)(i * 7); i++) ;
    CHECK(i == REPORT_LENGTH, "all of it");
    memset(b, 1, sizeof(b));
    CHECK(ThcTransfer(T, get, 6, b, 20) == I2C_OK && b[0] == 6 && b[5] == 0x77 && !b[6] && !b[19], "GET_REPORT, the rest zero");
    m.longAnswer = TRUE;
    CHECK(ThcTransfer(T, get, 6, b, 20) == I2C_ERR, "an answer longer than asked");
    m.longAnswer = FALSE;
    m.shortBy = 1;
    CHECK(ThcTransfer(T, get, 6, b, 20) == I2C_ERR, "an answer that is not as long as it says");
    CHECK(ThcTransfer(T, reports, 2, b, REPORT_LENGTH) == I2C_ERR, "a report descriptor that is too short");
    m.shortBy = 0;
    CHECK(!T->FaultCount, "neither stops the input");
    CHECK(ThcTransfer(T, set, 9, NULL, 0) == I2C_OK && m.lastLength == 9 && !memcmp(m.last, set, 9), "SET_REPORT");
    for (i = 0; i < sizeof(big); i++) big[i] = (UCHAR)(i * 3);
    big[0] = 0x30;
    big[1] = 0;
    CHECK(ThcTransfer(T, big, 4096, NULL, 0) == I2C_OK && m.lastLength == 4096 && !memcmp(m.last, big, 4096), "4096 bytes out");
    CHECK(ThcTransfer(T, big, 4097, NULL, 0) == I2C_ERR && ThcTransfer(T, big, 2, NULL, 0) == I2C_ERR &&
          ThcTransfer(T, big, 9, b, 100) == I2C_ERR, "what has no way");
    Clean(__LINE__);

    /* input around a transfer */
    Frame(10, 1);
    Wait(3);
    Frame(10, 2);
    CHECK(ThcTransfer(T, reports, 2, b, REPORT_LENGTH) == I2C_OK, "a long answer with input under way");
    Wait(3);
    CHECK(Get(b, 512) == I2C_OK && b[2] == 1 && Get(b, 512) == I2C_OK && b[2] == 2, "no frame is lost by it");

    /* refused in each kind, and the input after it */
    m.nak = TRUE;
    CHECK(ThcTransfer(T, NULL, 0, b, 1) == I2C_NACK, "nobody there");
    CHECK(ThcTransfer(T, set, 9, NULL, 0) == I2C_NACK, "a refused write");
    CHECK(ThcTransfer(T, get, 6, b, 20) == I2C_NACK, "a refused answer");
    m.abortWhy = 0x80;
    CHECK(ThcTransfer(T, set, 9, NULL, 0) == I2C_ERR, "another cause is an error");
    m.nak = FALSE;
    Frame(10, 3);
    Wait(3);
    CHECK(Get(b, 512) == I2C_OK && b[2] == 3 && !T->FaultCount, "no restart for it");
    /* an abort of the input just before a write is not the write's */
    G(INT_STATUS) |= INT_ABORT;
    m.ic[0x80 / 4] = 1;
    CHECK(ThcTransfer(T, set, 9, NULL, 0) == I2C_OK, "the write is not charged with it");
    CHECK(Get(b, 512) == I2C_ERR, "the input is");
    G(INT_STATUS) |= INT_ABORT;
    T->Deadline = m.now + 5;
    CHECK(HoldInput(T) && T->Deadline - m.now == STEP_MS, "and the write has all its time");
    FreeInput(T);
    ThcDrain(T);
    Frame(10, 6);
    Wait(3);
    G(INT_STATUS) |= INT_ABORT;
    CHECK(ThcTransfer(T, set, 9, NULL, 0) == I2C_OK && Get(b, 512) == I2C_OK && b[2] == 6 && Get(b, 512) == I2C_ERR,
          "a frame from before the abort comes before the errors");
    ThcDrain(T);
    for (i = 0; i < 20; i++) Frame(10, (UCHAR)i);
    Wait(40);
    CHECK(ThcTransfer(T, get, 6, b, 60) == I2C_OK, "GET_REPORT with a full ring");
    for (i = 0; i < 16 && Get(b, 512) == I2C_OK && b[2] == i; i++) ;
    CHECK(i == 16 && Get(b, 512) == I2C_ERR, "its frames, then the errors");
    ThcDrain(T);
    Clean(__LINE__);

    /* a completion that never comes: started again, and the third time it rests */
    m.noTxDone = TRUE;
    before = m.now;
    r = ThcTransfer(T, set, 9, NULL, 0);
    CHECK(r == I2C_ERR && m.now - before < 3500, "a write that does not end");
    m.noTxDone = FALSE;
    for (i = 0; i < 8; i++) Get(b, 512);
    Wait(2100);                             /* the start after it failed too */
    CHECK(ThcTransfer(T, set, 9, NULL, 0) == I2C_OK, "and the next does");
    /* the limits of the firmware are back after the software DMA */
    fw.FrameLimit = 260;
    fw.Delay = 3;
    CHECK(Running() && ThcTransfer(T, get, 6, b, 20) == I2C_OK && G(LIMITS) == (0xC0000000UL | 3UL << 16 | 260), "the limits stay");
    fw.FrameLimit = fw.Delay = 0;
    CHECK(Running(), "starts");
    for (i = 0; i < 3; i++) {
        ThcDrain(T);
        G(INT_STATUS) |= 1UL << 28;
        ThcPending(T);
    }
    CHECK(T->Hold && !T->Running && ThcTransfer(T, set, 9, NULL, 0) == I2C_NOT_READY, "the third error within 10 s rests");
    ThcLeave(T, TRUE);                      /* a sleep and a wake in the middle of it */
    ThcStop(T);
    ThcLeave(T, FALSE);
    CHECK(ThcStart(T, NULL) && ThcTransfer(T, NULL, 0, b, 1) == I2C_OK, "a wake ends the rest");
    ThcStop(T);
    T->Hold = TRUE;
    T->HoldAt = m.now;
    T->HoldMs = 2000;
    Wait(2100);
    CHECK(ThcTransfer(T, set, 9, NULL, 0) == I2C_OK, "for two seconds");
    /* a device that is silent for a while */
    CHECK(Running(), "starts");
    m.nak = TRUE;
    G(INT_STATUS) |= 1UL << 28;
    ThcPending(T);
    CHECK(!ThcUp(T) && !ThcDead(T), "it does not come back at once");
    for (i = 0; i < 100; i++) {
        ThcService(T);
        Wait(100);
    }
    CHECK(!ThcUp(T) && m.now < 40000, "nor for ten seconds, without blocking");
    for (i = 0; i < 2000 && T->HoldMs < 30000; i++) {
        ThcService(T);
        Wait(100);
    }
    CHECK(T->HoldMs == 30000 && m.now > 34000 && m.now < 37000, "its rests grow from 2 seconds to 30");
    m.nak = FALSE;
    for (i = 0; i < 310 && !ThcUp(T); i++) {
        ThcService(T);
        Wait(100);
    }
    CHECK(ThcUp(T), "then it does, by itself");
    Clean(__LINE__);
}

static void Resets(void)
{
    UCHAR b[16];
    ULONG i, before, spent, passes;
    int r;

    CHECK(Running(), "starts");
    m.resetDelay = 600;
    Frame(10, 1);
    Wait(3);
    before = m.now;
    CHECK(ThcTransfer(T, reset, 4, NULL, 0) == I2C_OK && m.now - before >= 600 && m.now - before < 700, "an answer after 600 ms");
    CHECK(Get(b, 2) == I2C_OK && !b[0] && !b[1] && Get(b, 16) == I2C_IDLE, "is the next input, and the old frame is gone");
    CHECK(ThcTransfer(T, reset, 4, NULL, 0) == I2C_OK && m.resets == 2, "a second reset");
    ThcDrain(T);
    Frame(10, 2);
    Wait(3);
    CHECK(Get(b, 16) == I2C_OK && b[2] == 2, "input after it");
    Clean(__LINE__);
    m.resetDelay = 3;
    m.batch = TRUE;
    CHECK(ThcTransfer(T, reset, 4, NULL, 0) == I2C_OK && Get(b, 16) == I2C_OK && !b[0] && (Wait(3), Get(b, 16)) == I2C_OK && b[2] == 0x44,
          "a report right behind the answer");
    m.batch = FALSE;
    m.resetDelay = 6000;
    before = m.now;
    CHECK(ThcTransfer(T, reset, 4, NULL, 0) == I2C_OK && m.now - before >= 5000 && m.now - before < 5100, "late: asked directly");
    before = m.now;
    CHECK(ThcTransfer(T, reset, 4, NULL, 0) == I2C_NOT_READY && m.now == before && m.resets == 4, "the next is not sent while that answer can come");
    Wait(1100);
    ThcPending(T);
    m.resetDelay = 10;
    before = m.now;
    CHECK(ThcTransfer(T, reset, 4, NULL, 0) == I2C_OK && m.now - before < 100 && m.resets == 5, "but as soon as it has come");
    CHECK(Running(), "starts");
    m.never = TRUE;
    m.abortAt = m.now + 200;
    before = m.now;
    CHECK(ThcTransfer(T, reset, 4, NULL, 0) == I2C_NOT_READY && m.now - before < 1000, "an abort ends the wait");
    CHECK(Running(), "starts");
    m.never = TRUE;
    before = m.now;
    i = (ULONG)ThcTransfer(T, reset, 4, NULL, 0);
    CHECK(m.now - before >= 5000 && m.now - before < 9000 && (int)i == I2C_OK, "never: 5 seconds, then two zero bytes of the register count, as for Linux");
    CHECK(Running(), "starts");
    m.never = TRUE;
    m.leaveAt = 1;
    before = m.now;
    CHECK(ThcTransfer(T, reset, 4, NULL, 0) == I2C_NOT_READY && m.now - before < 1000 && !ThcUp(T) && !T->Unreset, "a sleep does not wait for a reset, nor count it");
    ThcStop(T);
    ThcForget(T);
    ThcLeave(T, FALSE);
    m.never = FALSE;
    m.leaveAt = 0;
    CHECK(ThcStart(T, NULL) && Get(b, 16) == I2C_ERR, "after it, errors first");
    CHECK(Running(), "starts");
    m.ones = TRUE;
    m.resetDelay = 7000;
    CHECK(ThcTransfer(T, reset, 4, NULL, 0) == I2C_NOT_READY, "a reset that is not done after 5 seconds");
    before = m.now;
    CHECK(!ThcUp(T) && ThcTransfer(T, reset, 4, NULL, 0) == I2C_NOT_READY && m.now == before, "rests, and nobody waits for it");
    m.ones = FALSE;
    for (r = I2C_NOT_READY, spent = 0; r != I2C_OK && m.now - before < 8000; Wait(50)) {
        i = m.now;
        ThcService(T);
        r = ThcTransfer(T, reset, 4, NULL, 0);
        if (m.resets > 1) m.resetDelay = 10;
        spent += m.now - i;
        if (m.now - before > 1500) m.resetDelay = 10;
    }
    CHECK(r == I2C_OK && !m.resetPending && m.resets == 2 && T->Unreset == 0 && !T->HoldMs, "the next one is sent after it");
    /* never done: the other devices of the caller go on, and it ends */
    CHECK(Running(), "starts");
    m.ones = m.never = TRUE;
    before = m.now;
    for (spent = passes = 0; m.now - before < 300000; Wait(8)) {
        i = m.now;
        ThcService(T);
        if (ThcUp(T)) ThcTransfer(T, reset, 4, NULL, 0);
        spent += m.now - i;
        passes++;
    }
    CHECK(m.resets == 4 && spent < 4 * 5300 && passes > 30000, "a reset that is never done: four tries");
    CHECK(ThcLost(T) && !ThcDead(T) && !T->Running && !(m.config[1] & 4) && ThcTransfer(T, NULL, 0, b, 1) == I2C_NOT_READY, "then it is given up");
    m.ones = m.never = FALSE;
    m.resetDelay = 10;
    ThcLeave(T, TRUE);
    ThcStop(T);
    ThcLeave(T, FALSE);
    CHECK(ThcStart(T, NULL) && !ThcLost(T) && ThcTransfer(T, reset, 4, NULL, 0) == I2C_OK, "until the next wake");
    CHECK(Running(), "starts");
    m.ones = m.never = TRUE;
    for (i = 0; i < 2; i++) {               /* after a wake it gets as many tries again */
        for (passes = 0; passes < 6000; passes++) {
            ThcService(T);
            if (ThcUp(T)) ThcTransfer(T, reset, 4, NULL, 0);
            Wait(8);
        }
        CHECK(ThcLost(T) && m.resets == 4 * (i + 1), "four tries, and four after a wake");
        ThcLeave(T, TRUE);
        ThcStop(T);
        ThcLeave(T, FALSE);
        CHECK(ThcStart(T, NULL), "a wake");
    }
    T->FaultCount = 2;
    T->Faults[0] = T->Faults[1] = m.now;
    ThcLeave(T, TRUE);
    CHECK(T->FaultCount == 2, "the errors before a sleep");
    ThcStop(T);
    ThcLeave(T, FALSE);
    CHECK(!T->FaultCount && ThcStart(T, NULL), "do not count after it");
    CHECK(ThcTransfer(T, reset, 4, NULL, 0) == I2C_NOT_READY && T->Doubt, "one that fails, and a sleep right behind it");
    ThcLeave(T, TRUE);
    ThcStop(T);
    ThcLeave(T, FALSE);
    m.ones = m.never = FALSE;
    CHECK(ThcStart(T, NULL), "a wake");
    before = m.now;
    CHECK(ThcTransfer(T, reset, 4, NULL, 0) == I2C_OK && m.now - before < 100, "nobody waits for an answer from before the sleep");
    m.ones = m.never = TRUE;
    for (passes = 0; passes < 6000; passes++) {
        ThcService(T);
        if (ThcUp(T)) ThcTransfer(T, reset, 4, NULL, 0);
        Wait(8);
    }
    CHECK(ThcLost(T), "given up");
    T->Doubt = TRUE;                        /* as right after the last one */
    T->DoubtAt = m.now;
    ThcStop(T);
    ThcDetach(T);
    m.ones = m.never = FALSE;
    before = m.now;
    CHECK(ThcAssign((UCHAR *)0x1000, 0xF0000000UL, 0x8000, 0x80, 0xA848, &Pdos[0]) == T && !ThcLost(T) && ThcStart(T, &fw) &&
          ThcTransfer(T, reset, 4, NULL, 0) == I2C_OK && m.now - before < 200, "a removal and a new start begin anew");
    Clean(__LINE__);
    CHECK(Running(), "starts");
    m.ones = m.never = TRUE;
    ThcTransfer(T, reset, 4, NULL, 0);
    i = T->HoldMs;
    Frame(10, 1);
    Wait(2100);
    ThcService(T);
    Wait(5);
    for (r = 0; r < 8; r++) Get(b, 16);
    CHECK(Get(b, 16) == I2C_OK && i == 2000 && T->HoldMs == 2000, "a report does not end the growth of its rests");
    CHECK(Running(), "starts");
    m.nak = TRUE;
    before = m.now;
    CHECK(ThcTransfer(T, reset, 4, NULL, 0) == I2C_NOT_READY && m.now - before < 3000, "a refused reset does not go on");
    m.nak = FALSE;
    CHECK(Running(), "starts");
    b[0] = b[1] = 0;
    Frame(10, 1);
    Wait(3);
    Get(b, 16);
    m.endless = 1;
    Wait(1);
    m.endless = 0;
    Wait(2);
    CHECK(Get(b, 16) == I2C_OK && !b[0], "an empty report by itself is passed on once");
}

static void Put64(UCHAR *p, ULONG i, ULONG v) { memset(p + i * 8, 0, 8); memcpy(p + i * 8, &v, 4); }

static void Firmware(void)
{
    UCHAR icrs[13], isub[178];
    THC_FIRMWARE f;
    ULONG i;

    memset(icrs, 0, sizeof(icrs));
    memset(isub, 0, sizeof(isub));
    icrs[0] = 0x0A;
    i = 400000;
    memcpy(icrs + 2, &i, 4);
    for (i = 0; i < 18; i++) Put64(isub, i, i + 1);
    CHECK(ThcFirmwareCheck(0xA848, icrs, 12, isub, 145, &f) && f.Address == 10 && f.High == 5 && f.Low == 6 &&
          f.TxHold == 7 && f.RxHold == 8 && !f.FrameLimit && !f.Delay, "fast mode");
    i = 1000000;
    memcpy(icrs + 2, &i, 4);
    CHECK(ThcFirmwareCheck(0xA848, icrs, 12, isub, 145, &f) && f.High == 10 && f.RxHold == 13, "fast mode plus");
    i = 100000;
    memcpy(icrs + 2, &i, 4);
    CHECK(ThcFirmwareCheck(0xA848, icrs, 12, isub, 145, &f) && f.High == 1, "standard mode");
    Put64(isub, 18, 1); Put64(isub, 19, 255); Put64(isub, 20, 1); Put64(isub, 21, 900);
    CHECK(ThcFirmwareCheck(0xA848, icrs, 12, isub, 177, &f) && !f.FrameLimit && !f.Delay, "no limits on Lunar Lake");
    CHECK(ThcFirmwareCheck(0xE348, icrs, 12, isub, 177, &f) && f.FrameLimit == 255 && f.Delay == 255, "on Panther Lake");
    CHECK(ThcFirmwareCheck(0xE348, icrs, 12, isub, 176, &f) && !f.FrameLimit, "only if they are there");
    Put64(isub, 19, 256);
    CHECK(ThcFirmwareCheck(0xE348, icrs, 12, isub, 177, &f) && !f.FrameLimit && ThcFirmwareCheck(0xD348, icrs, 12, isub, 177, &f) &&
          f.FrameLimit == 256, "up to the processor's");
    CHECK(!ThcFirmwareCheck(0xA848, icrs, 11, isub, 145, &f) && !ThcFirmwareCheck(0xA848, icrs, 12, isub, 144, &f), "too short");
    icrs[9] = 1;
    CHECK(!ThcFirmwareCheck(0xA848, icrs, 12, isub, 145, &f), "a speed beyond 32 bits");
    icrs[9] = 0;
    icrs[10] = 1;
    CHECK(!ThcFirmwareCheck(0xA848, icrs, 12, isub, 145, &f), "10-bit addresses");
    icrs[10] = 0;
    icrs[0] = 0x78;
    CHECK(!ThcFirmwareCheck(0xA848, icrs, 12, isub, 145, &f), "an address out of range");
    icrs[0] = 10;
    Put64(isub, 0, 0);
    CHECK(!ThcFirmwareCheck(0xA848, icrs, 12, isub, 145, &f), "a count of 0");
    Put64(isub, 0, 0x10000);
    CHECK(!ThcFirmwareCheck(0xA848, icrs, 12, isub, 145, &f), "a count too large");
    CHECK(ThcMatch(0xA8488086UL) && ThcMatch(0xD34A8086UL) && !ThcMatch(0xA8498086UL) && !ThcMatch(0x7E498086UL) &&
          !ThcMatch(0xA8481022UL), "the ids of I2C mode and no other");
    Fresh();
    CHECK(ThcAssign((UCHAR *)0x1000, 0xF0000000UL, 0x8000, 0x81, 0xA849, &Pdos[1]) == NULL &&
          ThcAssign((UCHAR *)0x1000, 0xF0000000UL, 0x1000, 0x81, 0xA84A, &Pdos[1]) == NULL, "SPI mode and a short window");
    /* the limit only where the longest input passes */
    fw.FrameLimit = 255;
    CHECK(Running() && !(G(LIMITS) >> 31), "a limit below the longest input stays off");
    fw.FrameLimit = 260;
    fw.Delay = 3;
    CHECK(Running() && G(LIMITS) == (0xC0000000UL | 3UL << 16 | 260), "else it is that length");
    fw.FrameLimit = fw.Delay = 0;
}

int main(void)
{
    setbuf(stdout, NULL);
    Block = (UCHAR *)malloc(M_SIZE + 3 * PAGE);
    if (Block == NULL) return 1;
    Orders();
    Starts();
    Frames();
    Transfers();
    Resets();
    Firmware();
    printf("THC: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
