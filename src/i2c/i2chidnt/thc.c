/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * thc.c - Intel Touch Host Controller, HIDI2C mode, by polling (record 0010).
 *
 * The order of the register work, the opcodes, the PRD entry, the pointer
 * rule and the values of the I2C block follow the Linux driver intel-thc-hid
 * (Copyright (c) 2024 Intel Corporation, GPL-2.0). Register names and bits
 * are in Intel's public register pages for the Core Ultra processors.
 *
 * The global interrupt enable stays off. The buffer is taken at the first
 * start and stays this driver's until Windows ends; each entry has its fixed
 * piece of it, so whatever the engine still writes lands there.
 */
#ifndef USB_HARNESS
#include "ntdrv.h"
#endif
#include "usbinput.h"
#include "i2c/nt/i2cbus.h"
#include "thc.h"

#ifdef USB_HARNESS
#ifndef THC_RD
#define THC_RD(t, off)      MmioRd32((t)->Regs + (off))
#define THC_WR(t, off, v)   MmioWr32((t)->Regs + (off), v)
#endif
#define THC_ENTER(p)        (++*(p))
#define THC_LEAVE(p)        (--*(p))
#ifndef THC_BARRIER
#define THC_BARRIER()       ((void)0)
#endif
#else
#define THC_RD(t, off)      MmioRd32((t)->Regs + (off))
#define THC_WR(t, off, v)   MmioWr32((t)->Regs + (off), v)
#define THC_ENTER(p)        InterlockedIncrement(p)
#define THC_LEAVE(p)        InterlockedDecrement(p)
static volatile LONG Fence;
#define THC_BARRIER()       InterlockedExchange(&Fence, 0)
#endif

#define CONTROL         0x1008
#define  CTL_QUIESCE    0x00000002UL
#define  CTL_QUIET      0x00000004UL
#define  CTL_SUPPORTED  0x10000000UL
#define LIMITS          0x1014
#define INT_ENABLE      0x1020
#define INT_STATUS      0x1024
#define  INT_ABORT      0x00400000UL
#define  INT_ERRORS     0x51160000UL        /* 30, 28, 24, 20, 18, 17 */
#define  INT_CLEAR      0x5F7E8000UL        /* 30, 28-24, 22-17, 15 */
#define ERR_CAUSE       0x1028
#define  ERR_CLEAR      0x00003600UL        /* 13, 12, 10, 9 */
#define SEQ_CONTROL     0x1040
#define SEQ_STATUS      0x1044
#define SEQ_DATA0       0x1048
#define SEQ_DATA1       0x104C
#define TX_TABLE        0x1090
#define TX_CONTROL      0x1098
#define TX_STATUS       0x109C
#define  TX_ACTIVE      0x08
#define DEVINT_CFG      0x10EC
#define RX1             0x1100
#define RX2             0x1200
#define RXSW            0x12C0
/* offsets from RX1, RX2 and RXSW */
#define RX_CONTROL      0x08
#define RX_DMA          0x0C
#define RX_STATUS       0x10
#define  RX_ACTIVE      0x100
#define RX_GFX_TAIL     0x18
#define RX_GFX_BELL     0x30
#define TSEQ1           0x1128
#define SW_LENGTH       0x12E4
#define SEQ_I2C         0x1304

#define DMA_START       0x00000001UL
#define DMA_STOP_FULL   0x20000000UL
#define DMA_NOT_SW      0x10000000UL
#define DMA_REWIND      0x80000000UL

/* the I2C block behind PIO */
#define IC_CON          0x00
#define IC_TAR          0x04
#define IC_SS_HIGH      0x14
#define IC_SS_LOW       0x18
#define IC_FS_HIGH      0x1C
#define IC_FS_LOW       0x20
#define IC_INTR_MASK    0x30
#define IC_RX_TL        0x38
#define IC_TX_TL        0x3C
#define IC_CLR_ABORT    0x54
#define IC_ENABLE       0x6C
#define IC_SDA_HOLD     0x7C
#define IC_ABORT        0x80
#define IC_DMA_CR       0x88
#define IC_DMA_TDLR     0x8C
#define IC_DMA_RDLR     0x90
#define IC_ENABLED      0x9C

#define OP_IC_READ      0x12
#define OP_IC_WRITE     0x13
#define OP_WRITE_READ   0x1C

/* the buffer */
#define RING            16
#define ENTRIES         16
#define M_RX_TABLES     0x00000
#define M_TX_TABLE      0x01000
#define M_SW_TABLE      0x02000
#define M_FRAMES        0x03000
#define FRAME_ROOM      0x2000
#define M_WRITE         0x23000
#define M_ANSWER        0x24000
#define ANSWER_ROOM     0x3000
#define M_SPILL         0x27000
#define M_IDLE_TABLE    0x28000             /* of read DMA 1, which is never started */
#define M_PATTERN       0x29000
#define M_SIZE          0x2A000
#define PAGE            0x1000
#define PATTERN         0x5A0FC3E1UL

#define QUEUE           16
#define QUEUE_BYTES     512
#define LOSS_ERRORS     8                   /* the client then lets go of everything */
#define STEP_MS         1000
#define FIRST_MS        1000                /* for the first answer of a register */
#define RESET_MS        5000
#define RESET_TRIES     4

#define RESULT_RESTART  1                   /* inside alone: only Stop and Start help */

struct _THC {
    UCHAR      *Regs;
    void       *Pdo;
    ULONG       PciKey;
    USHORT      Device;
    volatile LONG Inside;
    volatile BOOLEAN Absent, Leaving;
    BOOLEAN     Used, Dead, Running, Mastered, Broken, Described;
    UCHAR      *Memory;
    ULONGLONG   Physical;
    THC_FIRMWARE Fw;
    UCHAR       Hid[32];
    USHORT      ReportRegister, InputRegister, CommandRegister, InputLength;
    UCHAR       Wp;                         /* the driver's pointer of the ring */
    BOOLEAN     Late;                       /* the slot at Wp was passed, its length not back */
    ULONG       LateAt, Deadline;
    BOOLEAN     AwaitReset, Answered, Doubt, GaveUp;
    ULONG       DoubtAt, Unreset;           /* resets in a row that were not done */
    BOOLEAN     Quiet;
    ULONG       QuietAt, Empty, Frames;
    ULONG       Faults[3], FaultCount, HoldAt, HoldMs;
    ULONGLONG   Base;                       /* what BAR 0 said when it was mapped */
    BOOLEAN     Hold;
    /* frames for the client, and the place of a loss among them */
    UCHAR       Queue[QUEUE][QUEUE_BYTES];
    USHORT      Length[QUEUE];
    ULONG       First, Count, LossAfter, LossLeft;
};

static THC Functions[2];

static const USHORT Ids[] = {
#define THC_PCI(Id) 0x##Id,
#define DW_PCI(Id, Mhz)
#define DW_OLD(Id)
#define DW_ACPI(Id, Kind, Mhz)
#include "dwi2cids.h"
#undef DW_ACPI
#undef DW_OLD
#undef DW_PCI
#undef THC_PCI
    0
};

BOOLEAN ThcMatch(ULONG Id)
{
    int i;

    if ((Id & 0xFFFF) != 0x8086) return FALSE;
    for (i = 0; Ids[i]; i++)
        if (Ids[i] == (USHORT)(Id >> 16)) return TRUE;
    return FALSE;
}

/* ---- access ---- */

/* Data registers: all ones is a value there. */
static ULONG ReadData(THC *t, ULONG off)
{
    ULONG v = 0xFFFFFFFFUL;

    THC_ENTER(&t->Inside);
    if (!t->Absent) v = THC_RD(t, off);
    THC_LEAVE(&t->Inside);
    return v;
}

/* Control and status registers have bits that read 0. */
static ULONG Read(THC *t, ULONG off)
{
    ULONG v = ReadData(t, off);

    if (v == 0xFFFFFFFFUL) t->Absent = TRUE;
    return v;
}

static void Write(THC *t, ULONG off, ULONG v)
{
    THC_ENTER(&t->Inside);
    if (!t->Absent) THC_WR(t, off, v);
    THC_LEAVE(&t->Inside);
}

static ULONG ConfigData(THC *t, ULONG off, int size)
{
    ULONG v = 0xFFFFFFFFUL;

    THC_ENTER(&t->Inside);
    if (!t->Absent)
        v = OsPciRead((UCHAR)(t->PciKey >> 8), (UCHAR)((t->PciKey >> 3) & 31), (UCHAR)(t->PciKey & 7), off, size);
    THC_LEAVE(&t->Inside);
    return v;
}

/* None of what is read with it can be all ones. */
static ULONG ConfigRead(THC *t, ULONG off, int size)
{
    ULONG v = ConfigData(t, off, size);

    /* a failed read gives 32 ones for every size */
    if (v == 0xFFFFFFFFUL || v == (size == 1 ? 0xFFUL : size == 2 ? 0xFFFFUL : 0xFFFFFFFFUL)) t->Absent = TRUE;
    return v;
}

static void ConfigWrite(THC *t, ULONG off, ULONG v, int size)
{
    THC_ENTER(&t->Inside);
    if (!t->Absent)
        OsPciWrite((UCHAR)(t->PciKey >> 8), (UCHAR)((t->PciKey >> 3) & 31), (UCHAR)(t->PciKey & 7), off, v, size);
    THC_LEAVE(&t->Inside);
}

static void Pause(ULONG *turn)
{
    if (++*turn < 20) OsStallUs(10);
    else OsSleepMs(1);
}

static BOOLEAN Expired(const THC *t)
{
    return (BOOLEAN)((LONG)(OsTimeMs() - t->Deadline) >= 0);
}

static BOOLEAN WaitFor(THC *t, ULONG off, ULONG mask, ULONG want)
{
    ULONG turn = 0;
    BOOLEAN last;

    for (;;) {
        last = Expired(t);
        if ((Read(t, off) & mask) == want && !t->Absent) return TRUE;
        if (last || t->Absent) return FALSE;
        Pause(&turn);
    }
}

/* ---- PIO ---- */

/* One cycle of the sequencer. I2C_ERR: done with its error bit. */
static int Cycle(THC *t, UCHAR op, ULONG address, ULONG count, const ULONG *w, ULONG *r)
{
    ULONG command = (count << 16) | ((ULONG)op << 8), status, turn = 0, i;
    BOOLEAN last;

    if ((Read(t, SEQ_CONTROL) & 1) || (Read(t, SEQ_STATUS) & 8) || t->Absent) return RESULT_RESTART;
    Write(t, SEQ_STATUS, 3);
    Write(t, SEQ_CONTROL, command);
    Write(t, SEQ_DATA0, address);
    if (w != NULL) Write(t, SEQ_DATA1, *w);
    Write(t, SEQ_CONTROL, command | 1);
    for (;;) {
        last = Expired(t);
        status = Read(t, SEQ_STATUS);
        if (t->Absent) return RESULT_RESTART;
        if ((status & 9) == 1 && !(Read(t, SEQ_CONTROL) & 1)) break;
        if (last) return RESULT_RESTART;
        Pause(&turn);
    }
    if (!(status & 2) && r != NULL)
        for (i = 0; i < (count + 3) / 4; i++) r[i] = ReadData(t, SEQ_DATA1 + i * 4);
    Write(t, SEQ_STATUS, 3);
    return t->Absent ? RESULT_RESTART : status & 2 ? I2C_ERR : I2C_OK;
}

static BOOLEAN IcWrite(THC *t, ULONG reg, ULONG v)
{
    return (BOOLEAN)(Cycle(t, OP_IC_WRITE, reg, 4, &v, NULL) == I2C_OK);
}

static BOOLEAN IcRead(THC *t, ULONG reg, ULONG *v)
{
    return (BOOLEAN)(Cycle(t, OP_IC_READ, reg, 4, NULL, v) == I2C_OK);
}

/* The engines are at rest: what was the abort, and clear it. */
static int TakeAbort(THC *t)
{
    ULONG why = 0, none;

    t->Deadline = OsTimeMs() + 100;
    if (!IcRead(t, IC_ABORT, &why) || !IcRead(t, IC_CLR_ABORT, &none)) return RESULT_RESTART;
    Write(t, INT_STATUS, INT_ABORT);
    if ((Read(t, INT_STATUS) & INT_ABORT) || t->Absent) return RESULT_RESTART;
    return why & 0xF ? I2C_NACK : I2C_ERR;
}

static BOOLEAN ErrorSeen(THC *t)
{
    return (BOOLEAN)((Read(t, INT_STATUS) & INT_ERRORS) || (Read(t, ERR_CAUSE) & ERR_CLEAR) || t->Absent);
}

static int WriteRead(THC *t, USHORT reg, UCHAR *buf, ULONG len)
{
    ULONG words[16];
    int r;

    if (len == 0 || len > sizeof(words)) return I2C_ERR;
    Write(t, SEQ_I2C, (2UL << 26) | (1UL << 23));
    r = Cycle(t, OP_WRITE_READ, reg, len, NULL, words);
    if (r == RESULT_RESTART) return r;      /* the cycle may still need it: the start clears it */
    Write(t, SEQ_I2C, 0);
    if (ErrorSeen(t)) return RESULT_RESTART;
    if (Read(t, INT_STATUS) & INT_ABORT) return TakeAbort(t);
    if (r == I2C_OK) UsbMemCpy(buf, words, len);
    return r;
}

/* ---- the buffer ---- */

static void Entry(THC *t, ULONG table, ULONG index, ULONG target, ULONG room, BOOLEAN end)
{
    volatile ULONGLONG *e = (volatile ULONGLONG *)(t->Memory + table + index * 16);

    e[0] = (t->Physical + target) >> 10;
    e[1] = (ULONGLONG)(room | (end ? 1UL << 24 : 0));
}

static ULONG EntryWord(const THC *t, ULONG table)
{
    return *(volatile ULONG *)(t->Memory + table + 8);
}

static void ArmSlot(THC *t, ULONG slot)
{
    *(volatile USHORT *)(t->Memory + M_FRAMES + slot * FRAME_ROOM) = 0xFFFF;
    Entry(t, M_RX_TABLES + slot * ENTRIES * 16, 0, M_FRAMES + slot * FRAME_ROOM, FRAME_ROOM, TRUE);
    THC_BARRIER();
}

static void ArmTables(THC *t)
{
    ULONG i, j;

    for (i = 0; i < RING; i++) {
        for (j = 1; j < ENTRIES; j++) Entry(t, M_RX_TABLES + i * ENTRIES * 16, j, M_SPILL, PAGE, FALSE);
        ArmSlot(t, i);
    }
    for (j = 0; j < PAGE / 16; j++) {
        Entry(t, M_TX_TABLE, j, M_WRITE, 1, TRUE);
        Entry(t, M_IDLE_TABLE, j, M_SPILL, PAGE, TRUE);
        Entry(t, M_SW_TABLE, j, j ? M_SPILL : M_ANSWER, j ? PAGE : ANSWER_ROOM, (BOOLEAN)(j == 0));
    }
    THC_BARRIER();
}

static BOOLEAN PatternWhole(const THC *t)
{
    const ULONG *p = (const ULONG *)(t->Memory + M_PATTERN);
    ULONG i;

    for (i = 0; i < PAGE / 4; i++)
        if (p[i] != PATTERN) return FALSE;
    return TRUE;
}

/* ---- engines ---- */

static BOOLEAN Quiesce(THC *t)
{
    Write(t, CONTROL, Read(t, CONTROL) | CTL_QUIESCE);
    return WaitFor(t, CONTROL, CTL_QUIESCE | CTL_QUIET, CTL_QUIESCE | CTL_QUIET);
}

static void Unquiesce(THC *t)
{
    Write(t, CONTROL, Read(t, CONTROL) & ~CTL_QUIESCE);
}

/* Both read a register once more after ACTIVE is clear: what the engine wrote
   before is in memory then. */
static BOOLEAN StopRead(THC *t, ULONG engine)
{
    Write(t, engine + RX_DMA, Read(t, engine + RX_DMA) & ~(DMA_START | DMA_REWIND));
    return (BOOLEAN)(WaitFor(t, engine + RX_STATUS, RX_ACTIVE, 0) && !(Read(t, engine + RX_DMA) & DMA_START));
}

static BOOLEAN StopWrite(THC *t)
{
    Write(t, TX_CONTROL, Read(t, TX_CONTROL) & ~DMA_START);
    return (BOOLEAN)(WaitFor(t, TX_STATUS, TX_ACTIVE, 0) && !(Read(t, TX_CONTROL) & DMA_START));
}

static void SetMaster(THC *t, BOOLEAN on)
{
    ULONG command = ConfigRead(t, 4, 2);

    /* memory decoding on, INTx off */
    command = (command | 0x0402) & ~4UL;
    if (on) command |= 4;
    ConfigWrite(t, 4, command, 2);
}

static BOOLEAN MasterIs(THC *t, BOOLEAN on)
{
    return (BOOLEAN)((ConfigRead(t, 4, 2) & 0x406) == (on ? 0x406UL : 0x402UL) && !t->Absent);
}

static void Queue(THC *t, const UCHAR *frame, ULONG len)
{
    ULONG at;

    if (t->Count == QUEUE) return;
    at = (t->First + t->Count) % QUEUE;
    UsbMemCpy(t->Queue[at], frame, len);
    t->Length[at] = (USHORT)len;
    t->Count++;
}

/* What follows an earlier loss that is not told yet goes with the new one. */
static void Lose(THC *t)
{
    if (t->LossLeft) {
        if (t->Count > t->LossAfter) t->Count = t->LossAfter;
    } else {
        t->LossAfter = t->Count;
    }
    t->LossLeft = LOSS_ERRORS;
}

static BOOLEAN StartRing(THC *t)
{
    ULONG v = Read(t, RX2 + RX_DMA) & ~(DMA_START | DMA_NOT_SW | DMA_REWIND | 0x00FF0000UL);

    if (Read(t, RX2 + RX_STATUS) & 8) Lose(t);      /* it was full: a report may be missing */
    ArmTables(t);
    Write(t, RX2 + RX_DMA, v | DMA_REWIND);
    Write(t, RX2 + RX_STATUS, 0x3F);
    t->Wp = 0x80;
    t->Late = FALSE;
    Write(t, RX2 + RX_DMA, v | 0x00800000UL | DMA_STOP_FULL | 0x2A | DMA_START);
    /* started, and for the device's interrupts: firmware can have locked that bit */
    if ((Read(t, RX2 + RX_DMA) & (DMA_START | DMA_NOT_SW)) != DMA_START || t->Absent) {
        t->Broken = TRUE;
        return FALSE;
    }
    return TRUE;
}

/* The frames that are complete, at most one round. Marks the function broken
   when a slot is none this driver can read. */
static void TakeRing(THC *t)
{
    ULONG n, slot, word, len, said, table;
    const UCHAR *frame;
    UCHAR hw;

    for (n = 0; n < RING && !t->Broken; n++) {
        hw = (UCHAR)(Read(t, RX2 + RX_DMA) >> 8);
        if (t->Absent) return;
        if ((hw & 0x7F) >= RING) {
            t->Broken = TRUE;
            return;
        }
        if (hw == (UCHAR)(t->Wp ^ 0x80)) return;        /* nothing for the driver */
        THC_BARRIER();
        slot = t->Wp & 0x7F;
        table = M_RX_TABLES + slot * ENTRIES * 16;
        word = EntryWord(t, table);
        len = word & 0xFFFFFF;
        if (len == FRAME_ROOM) {
            if (!t->Late) {
                t->Late = TRUE;
                t->LateAt = OsTimeMs();
            } else if (OsTimeMs() - t->LateAt >= STEP_MS) {
                t->Broken = TRUE;
            }
            return;
        }
        t->Late = FALSE;
        if (len < 2 || len > 4096 || !(word & 0x01000000UL) || (Read(t, RX2 + RX_STATUS) & 2)) {
            t->Broken = TRUE;
            return;
        }
        THC_BARRIER();
        frame = t->Memory + M_FRAMES + slot * FRAME_ROOM;
        said = GET16(frame);
        if (said == 0) {
            t->Doubt = FALSE;               /* the late answer, if it was one */
            if (t->AwaitReset && len == 2) {
                t->AwaitReset = FALSE;      /* what follows is input again */
                t->Answered = TRUE;
                t->Empty = 1;
                Queue(t, frame, 2);
            } else if (!t->AwaitReset) {
                if (++t->Empty == 1) {
                    if (t->Count == QUEUE) Lose(t);
                    else Queue(t, frame, 2);
                }
            }
        } else if (t->AwaitReset) {
            ;                               /* from before the reset was done */
        } else {
            t->Empty = 0;
            if (said != len || len > QUEUE_BYTES || len > t->InputLength) {
                Lose(t);
            } else {
                if (t->Count == QUEUE) {
                    t->Count = t->LossAfter = t->LossLeft = 0;
                    Lose(t);
                }
                Queue(t, frame, len);
            }
        }
        if (!t->Unreset) t->HoldMs = 0;
        ArmSlot(t, slot);
        t->Wp = (UCHAR)((t->Wp & 0x7F) == RING - 1 ? (t->Wp & 0x80) ^ 0x80 : t->Wp + 1);
        word = Read(t, RX2 + RX_DMA) & ~(0x00FF0000UL | DMA_REWIND);
        Write(t, RX2 + RX_DMA, word | ((ULONG)t->Wp << 16));
        if (t->Frames < 64 && ++t->Frames && !PatternWhole(t)) {
            t->Dead = t->Broken = TRUE;
            return;
        }
    }
}

/* The ring stands still: what the engine has begun there ends first. */
static void TakeLast(THC *t)
{
    ULONG turn = 0;

    TakeRing(t);
    while (t->Late && !t->Broken && !t->Absent) {
        if (Expired(t)) {
            t->Late = FALSE;
            Lose(t);
            return;
        }
        Pause(&turn);
        TakeRing(t);
    }
}

/* ---- transfers ---- */

/* The input stands still; what went wrong there is charged to it. */
static BOOLEAN HoldInput(THC *t)
{
    int r;

    if (!Quiesce(t)) return FALSE;
    if (ErrorSeen(t)) return FALSE;
    TakeRing(t);                            /* what came before the abort comes before the loss */
    if (t->Broken) return FALSE;
    if (Read(t, INT_STATUS) & INT_ABORT) {
        r = TakeAbort(t);
        if (r == RESULT_RESTART) return FALSE;
        Lose(t);
        t->Deadline = OsTimeMs() + STEP_MS;     /* what follows has its own time */
    }
    return TRUE;
}

static void FreeInput(THC *t)
{
    t->Quiet = FALSE;
    Unquiesce(t);
}

/* One message by the write DMA. The input is held. */
static int Send(THC *t, const UCHAR *w, ULONG len)
{
    ULONG status = 0, turn = 0;
    BOOLEAN last, done = FALSE;
    int r = I2C_OK;

    if (Read(t, TX_STATUS) & TX_ACTIVE) return RESULT_RESTART;
    Write(t, TX_STATUS, 7);
    UsbMemCpy(t->Memory + M_WRITE, w, len);
    Entry(t, M_TX_TABLE, 0, M_WRITE, len, TRUE);
    THC_BARRIER();
    Write(t, TX_CONTROL, (Read(t, TX_CONTROL) & 0x00FFFFFEUL) | 8 | DMA_START);
    for (;;) {
        last = Expired(t);
        status = Read(t, TX_STATUS);
        if (ErrorSeen(t) || (status & 2)) return RESULT_RESTART;
        if (Read(t, INT_STATUS) & INT_ABORT) break;
        if ((status & (TX_ACTIVE | 1)) == 1) {
            done = TRUE;
            break;
        }
        if (last) return RESULT_RESTART;
        Pause(&turn);
    }
    if (!StopWrite(t)) return RESULT_RESTART;
    if (!done || (Read(t, INT_STATUS) & INT_ABORT)) r = TakeAbort(t);
    Write(t, TX_STATUS, 7);
    return r;
}

/* A command of up to 8 bytes, then the answer, by the software DMA. Want 0:
   the length is in the answer. Leaves the ring stopped. */
static int Ask(THC *t, const UCHAR *w, ULONG wl, ULONG want, UCHAR *buf, ULONG room, ULONG *got)
{
    ULONG data[2], len = 0, status, turn = 0, limits;
    BOOLEAN last, back = FALSE;
    int r = I2C_OK;

    if (wl == 0 || wl > 8) return I2C_ERR;
    data[0] = data[1] = 0;
    UsbMemCpy(data, w, wl);
    limits = Read(t, LIMITS);
    Write(t, LIMITS, limits & 0x3FFFFFFFUL);
    Write(t, RXSW + RX_DMA, (Read(t, RXSW + RX_DMA) & ~(DMA_START | 0x00FF0000UL)) | DMA_REWIND);
    Write(t, RXSW + RX_STATUS, 0x3F);
    Entry(t, M_SW_TABLE, 0, M_ANSWER, ANSWER_ROOM, TRUE);
    *(volatile USHORT *)(t->Memory + M_ANSWER) = 0xFFFF;
    THC_BARRIER();
    if ((Read(t, SEQ_CONTROL) & 1) || (Read(t, SEQ_STATUS) & 8)) return RESULT_RESTART;
    Write(t, SEQ_DATA0, data[0]);
    Write(t, SEQ_DATA1, data[1]);
    Write(t, RXSW + RX_CONTROL, (Read(t, RXSW + RX_CONTROL) & 0x037FFFFFUL) | (wl << 26) | (want ? 0 : 1UL << 23));
    if (want) Write(t, SW_LENGTH, want);
    Write(t, RXSW + RX_DMA, (Read(t, RXSW + RX_DMA) & 0x5F00FFFFUL) | 0x00800000UL | DMA_STOP_FULL | 0x84 | DMA_START);
    for (;;) {
        last = Expired(t);
        status = Read(t, RXSW + RX_STATUS);
        if (ErrorSeen(t) || (status & 0xA)) return RESULT_RESTART;
        if (Read(t, INT_STATUS) & INT_ABORT) break;
        len = EntryWord(t, M_SW_TABLE) & 0xFFFFFF;
        if ((status & 1) && len != ANSWER_ROOM) {
            back = TRUE;
            break;
        }
        if (last) return RESULT_RESTART;
        Pause(&turn);
    }
    if (!StopRead(t, RXSW)) return RESULT_RESTART;
    THC_BARRIER();
    len = EntryWord(t, M_SW_TABLE) & 0xFFFFFF;      /* as it is now that nothing moves */
    if (!back || (Read(t, INT_STATUS) & INT_ABORT)) {
        r = TakeAbort(t);
    } else if (!(EntryWord(t, M_SW_TABLE) & 0x01000000UL)) {
        return RESULT_RESTART;
    } else if (want ? len != want : (len < 2 || len > 4096 || GET16(t->Memory + M_ANSWER) != len)) {
        r = I2C_ERR;
    } else if (len > room) {
        r = I2C_ERR;
    } else {
        UsbMemCpy(buf, t->Memory + M_ANSWER, len);
        *got = len;
    }
    Write(t, RXSW + RX_STATUS, 0x3F);
    Write(t, LIMITS, limits);
    return r;
}

/* ---- start and stop ---- */

static BOOLEAN EnginesDown(THC *t)
{
    BOOLEAN ok;

    Write(t, INT_ENABLE, Read(t, INT_ENABLE) & 0x7FFFFFFFUL);
    ok = Quiesce(t);
    ok = (BOOLEAN)(StopRead(t, RX1) && ok);
    ok = (BOOLEAN)(StopRead(t, RX2) && ok);
    ok = (BOOLEAN)(StopRead(t, RXSW) && ok);
    ok = (BOOLEAN)(StopWrite(t) && ok);
    ok = (BOOLEAN)(WaitFor(t, SEQ_CONTROL, 1, 0) && ok);
    return (BOOLEAN)(WaitFor(t, SEQ_STATUS, 8, 0) && ok);
}

BOOLEAN ThcStop(THC *t)
{
    BOOLEAN ok;

    if (!t->Running) return (BOOLEAN)!t->Dead;
    t->Running = FALSE;
    if (!t->Absent) {
        t->Deadline = OsTimeMs() + STEP_MS;
        ok = EnginesDown(t);
        SetMaster(t, FALSE);
        ok = (BOOLEAN)(MasterIs(t, FALSE) && ok);
        (void)Read(t, CONTROL);
        if (!ok || (t->Memory != NULL && !PatternWhole(t))) t->Dead = TRUE;
    }
    if (t->Absent) t->Dead = TRUE;
    if (t->Dead) UsbLog(LOG_ERR, "i2c: THC %04x did not stop, off until Windows starts again\n", t->Device);
    return (BOOLEAN)!t->Dead;
}

void ThcDetach(THC *t)
{
    t->Regs = NULL;
}

BOOLEAN ThcDead(const THC *t)
{
    return (BOOLEAN)(t->Dead || t->Absent);
}

BOOLEAN ThcLost(const THC *t)
{
    return (BOOLEAN)(ThcDead(t) || t->GaveUp);
}

/* Sleep or a stop is on its way and waits for the lock: nothing long goes on.
   Off: power is back, with the lock held. */
void ThcLeave(THC *t, BOOLEAN on)
{
    t->Leaving = on;
    if (on) return;
    t->Hold = t->GaveUp = t->Doubt = FALSE;
    t->HoldMs = t->Unreset = t->FaultCount = 0;
    /* PCI.sys restored the command register of a function that did not stop */
    if (t->Dead && !t->Absent) SetMaster(t, FALSE);
}

/* Input from before a sleep is not told after it. */
void ThcForget(THC *t)
{
    t->First = t->Count = t->LossAfter = t->LossLeft = 0;
    Lose(t);
}

void ThcGone(THC *t)
{
    ULONG turn = 0;

    t->Absent = TRUE;
    t->Dead = TRUE;
    THC_BARRIER();
    while (t->Inside) Pause(&turn);
}

static BOOLEAN RelaxedOff(THC *t)
{
    ULONG at, next, n;

    if (!(ConfigRead(t, 6, 2) & 0x10)) return (BOOLEAN)!t->Absent;
    at = ConfigRead(t, 0x34, 1) & 0xFC;
    for (n = 0; at >= 0x40 && n < 48 && !t->Absent; n++) {
        next = ConfigRead(t, at, 2);
        if ((next & 0xFF) == 0x10) {
            ConfigWrite(t, at + 8, ConfigRead(t, at + 8, 2) & ~0x10UL, 2);
            return (BOOLEAN)!(ConfigRead(t, at + 8, 2) & 0x10);
        }
        at = (next >> 8) & 0xFC;
    }
    return (BOOLEAN)(!t->Absent && at < 0x40);          /* the list has an end */
}

static BOOLEAN SetBlock(THC *t)
{
    const THC_FIRMWARE *fw = &t->Fw;
    BOOLEAN fast = (BOOLEAN)(fw->SpeedHz > 100000);
    ULONG hold = 0, v, turn = 0;

    if (!IcWrite(t, IC_ENABLE, 0)) return FALSE;
    do {
        if (Expired(t) || !IcRead(t, IC_ENABLED, &v)) return FALSE;
        if (v & 1) Pause(&turn);
    } while (v & 1);
    if (fw->TxHold || fw->RxHold) {
        if (!IcRead(t, IC_SDA_HOLD, &hold)) return FALSE;
        if (fw->TxHold) hold = (hold & 0xFFFF0000UL) | fw->TxHold;
        if (fw->RxHold) hold = (hold & 0xFF00FFFFUL) | (fw->RxHold << 16);
        if (!IcWrite(t, IC_SDA_HOLD, hold)) return FALSE;
    }
    if (!IcWrite(t, IC_TAR, fw->Address) ||
        !IcWrite(t, fast ? IC_FS_HIGH : IC_SS_HIGH, fw->High) ||
        !IcWrite(t, fast ? IC_FS_LOW : IC_SS_LOW, fw->Low) ||
        !IcWrite(t, IC_CON, 0x661 | (fast ? 4 : 2)) ||
        !IcWrite(t, IC_INTR_MASK, 0x7FFF) || !IcWrite(t, IC_RX_TL, 62) || !IcWrite(t, IC_TX_TL, 0) ||
        !IcWrite(t, IC_DMA_CR, 3) || !IcWrite(t, IC_DMA_TDLR, 7) || !IcWrite(t, IC_DMA_RDLR, 7) ||
        !IcWrite(t, IC_ENABLE, 1)) return FALSE;
    turn = 0;
    do {
        if (Expired(t) || !IcRead(t, IC_ENABLED, &v)) return FALSE;
        if (!(v & 1)) Pause(&turn);
    } while (!(v & 1));
    return TRUE;
}

static BOOLEAN SetAddress(THC *t, ULONG low, ULONGLONG at, BOOLEAN orZero)
{
    ULONG a, b;

    Write(t, low + 4, (ULONG)(at >> 32));
    Write(t, low, (ULONG)at);
    a = Read(t, low);
    b = Read(t, low + 4);
    if (t->Absent) return FALSE;
    return (BOOLEAN)((a == (ULONG)at && b == (ULONG)(at >> 32)) || (orZero && a == 0 && b == 0));
}

static BOOLEAN SetCounts(THC *t, ULONG off, ULONG mask, ULONG v)
{
    Write(t, off, (Read(t, off) & ~mask) | v);
    return (BOOLEAN)((Read(t, off) & mask) == v && !t->Absent);
}

static BOOLEAN Describe(THC *t, const UCHAR *d)
{
    ULONG report = GET16(d + 4), input = GET16(d + 10), output = GET16(d + 14);

    if (GET16(d) != 30 || GET16(d + 2) != 0x0100 || !GET16(d + 6) || !GET16(d + 8) || !GET16(d + 16) ||
        report < 1 || report > 8192 || input < 3 || input > 4096 || (output && (output < 3 || output > 4090)))
        return FALSE;
    UsbMemCpy(t->Hid, d, 30);
    t->ReportRegister = (USHORT)GET16(d + 6);
    t->InputRegister = (USHORT)GET16(d + 8);
    t->InputLength = (USHORT)input;
    t->CommandRegister = (USHORT)GET16(d + 16);
    t->Described = TRUE;
    return TRUE;
}

static void SetLimits(THC *t)
{
    ULONG v = Read(t, LIMITS) & 0x3F000000UL;

    if (t->Fw.FrameLimit >= t->InputLength) v |= 0x80000000UL | t->InputLength;
    if (t->Fw.Delay) v |= 0x40000000UL | (t->Fw.Delay << 16);
    if (v & 0xC0000000UL) Write(t, LIMITS, v);
}

static const char *Steps(THC *t)
{
    static const ULONG engines[] = { RX1, RX2, RXSW };
    UCHAR d[32], power[4];
    ULONG i, got = 0;
    ULONGLONG at;

    SetMaster(t, FALSE);
    if (!MasterIs(t, FALSE)) return "command register";
    if (!EnginesDown(t)) {
        t->Dead = TRUE;
        return "an engine that runs on";
    }
    if (!MasterIs(t, FALSE) || !RelaxedOff(t)) return "configuration";
    Write(t, INT_STATUS, INT_CLEAR);
    Write(t, ERR_CAUSE, ERR_CLEAR);
    for (i = 0; i < 3; i++) Write(t, engines[i] + RX_STATUS, 0x3F);
    Write(t, TX_STATUS, 7);
    Write(t, SEQ_STATUS, 3);
    Write(t, SEQ_I2C, 0);
    Write(t, CONTROL, (Read(t, CONTROL) & 0x3CFFFFFFUL) | 0x42000000UL);
    if (!SetBlock(t)) return "the I2C block";
    Write(t, TSEQ1, Read(t, TSEQ1) & 0x7FFFFFFFUL);
    Write(t, DEVINT_CFG, (Read(t, DEVINT_CFG) & 0xFFFF) | 0x00010000UL);
    Write(t, LIMITS, Read(t, LIMITS) & 0x3FFFFFFFUL);

    if (t->Memory == NULL) {
        t->Memory = ThcAllocate(t->Pdo, M_SIZE, &t->Physical);
        if (t->Memory == NULL) return "memory";
        if ((t->Physical & (PAGE - 1)) || t->Physical + M_SIZE > 0xFFFFFFFFUL) return "the place of the memory";
        for (i = 0; i < PAGE / 4; i++) ((ULONG *)(t->Memory + M_PATTERN))[i] = PATTERN;
    }
    ArmTables(t);
    at = t->Physical + M_SPILL;
    if (!SetAddress(t, TX_TABLE, t->Physical + M_TX_TABLE, FALSE) || !SetAddress(t, RX1, t->Physical + M_IDLE_TABLE, FALSE) ||
        !SetAddress(t, RX2, t->Physical + M_RX_TABLES, FALSE) || !SetAddress(t, RXSW, t->Physical + M_SW_TABLE, FALSE) ||
        !SetAddress(t, RX1 + RX_GFX_TAIL, at, TRUE) || !SetAddress(t, RX1 + RX_GFX_BELL, at, TRUE) ||
        !SetAddress(t, RX2 + RX_GFX_TAIL, at, TRUE) || !SetAddress(t, RX2 + RX_GFX_BELL, at, TRUE) ||
        !SetCounts(t, RX1 + RX_CONTROL, 0xFF7F, (ENTRIES - 1) << 8) ||
        !SetCounts(t, RX2 + RX_CONTROL, 0xFF7F, ((ENTRIES - 1) << 8) | (RING - 1)) ||
        !SetCounts(t, RXSW + RX_CONTROL, 0xFF7F, (ENTRIES - 1) << 8) || !SetCounts(t, TX_CONTROL, 0xFF000000UL, 0))
        return "the addresses of the tables";
    Write(t, INT_ENABLE, (Read(t, INT_ENABLE) & 0x7FFFFFFFUL) | 0x295F1000UL);
    for (i = 0; i < 3; i++)
        Write(t, engines[i] + RX_DMA, (Read(t, engines[i] + RX_DMA) & 0x6F00FFFEUL) | DMA_REWIND);
    if (Read(t, RX2 + RX_DMA) & DMA_NOT_SW) return "the source of the input engine";

    ThcKeep(t->Pdo);
    t->Mastered = TRUE;
    SetMaster(t, TRUE);
    if (!MasterIs(t, TRUE)) return "bus mastering";

    if (!t->Described && (WriteRead(t, t->Fw.DescriptorRegister, d, 30) != I2C_OK || !Describe(t, d)))
        return "the HID descriptor";
    power[0] = (UCHAR)t->CommandRegister;
    power[1] = (UCHAR)(t->CommandRegister >> 8);
    power[2] = 0;
    power[3] = 8;
    if (Send(t, power, 4) != I2C_OK) return "the write DMA";
    OsSleepMs(10);
    t->Deadline += 10;
    if (WriteRead(t, t->Fw.DescriptorRegister, d, 30) != I2C_OK || UsbMemCmp(d, t->Hid, 30) != 0)
        return "the HID descriptor after power on";
    power[0] = (UCHAR)t->Fw.DescriptorRegister;
    power[1] = (UCHAR)(t->Fw.DescriptorRegister >> 8);
    UsbMemSet(d, 0, sizeof(d));
    if (Ask(t, power, 2, 30, d, 30, &got) != I2C_OK || UsbMemCmp(d, t->Hid, 30) != 0) return "the software DMA";
    SetLimits(t);
    if (!StartRing(t)) return "the input engine";
    Unquiesce(t);
    return t->Absent ? "the function is gone" : NULL;
}

/* The function is the one that was mapped, where it was mapped. One that does
   not answer yet after a wake is no removed one: the next try asks again. */
static BOOLEAN SamePlace(THC *t)
{
    ULONG low = ConfigData(t, 0x10, 4);
    ULONGLONG base = low & ~15UL;

    if (low & 4) base |= (ULONGLONG)ConfigData(t, 0x14, 4) << 32;
    return (BOOLEAN)(ConfigData(t, 0, 4) == (((ULONG)t->Device << 16) | 0x8086) &&
                     (ConfigData(t, 4, 2) & 2) && base == t->Base && !t->Absent);
}

/* Before its first write only a first start is told: a later one comes again
   and again. step is always a text of this file. */
static BOOLEAN NotStarted(THC *t, BOOLEAN tell, const char *step)
{
    if (tell) UsbLog(LOG_ERR, "i2c: THC %04x not started: %s\n", t->Device, step);
    return FALSE;
}

static BOOLEAN Begin(THC *t, const THC_FIRMWARE *fw)
{
    BOOLEAN first = (BOOLEAN)(fw != NULL);
    const char *step;
    ULONG v, now;

    if (t->Running) return TRUE;
    if (t->Dead || t->Absent || t->Leaving || t->Regs == NULL) return NotStarted(t, first, "off or not mapped");
    if (fw != NULL) t->Fw = *fw;
    if (t->Fw.Address == 0) return NotStarted(t, first, "no device address");    /* the firmware gave nothing usable */
    if (!SamePlace(t)) return NotStarted(t, first, "its id, its place or memory decoding");
    /* the first access to a register, and only a read */
    v = ReadData(t, CONTROL);
    /* the first start has no next try: one that has just left D3 gets its time here */
    for (now = OsTimeMs(); first && v == 0xFFFFFFFFUL && !t->Absent && OsTimeMs() - now < FIRST_MS; v = ReadData(t, CONTROL))
        OsSleepMs(50);
    if (t->Absent || v == 0xFFFFFFFFUL) return NotStarted(t, first, "its registers do not answer");
    if (!(v & CTL_SUPPORTED)) return NotStarted(t, first, "the port is not supported");
    t->Broken = t->Quiet = t->AwaitReset = t->Answered = FALSE;
    t->Empty = t->Frames = 0;
    t->Deadline = OsTimeMs() + STEP_MS;
    t->Running = TRUE;
    step = Steps(t);
    if (step == NULL) {
        t->Hold = FALSE;
        UsbLog(LOG_INFO, "i2c: THC %04x started, device at %02x\n", t->Device, t->Fw.Address);
        return TRUE;
    }
    NotStarted(t, TRUE, step);
    ThcStop(t);
    if (!t->Mastered && t->Memory != NULL) {
        ThcRelease(t->Pdo, M_SIZE, t->Memory, t->Physical);
        t->Memory = NULL;
    }
    return FALSE;
}

/* The next try is 2 s later, then after longer times, up to 30 s. */
static void Rest(THC *t)
{
    t->Hold = TRUE;
    t->HoldAt = OsTimeMs();
    t->HoldMs = t->HoldMs ? (t->HoldMs < 15000 ? t->HoldMs * 2 : 30000) : 2000;
}

BOOLEAN ThcStart(THC *t, const THC_FIRMWARE *fw)
{
    if (Begin(t, fw)) return TRUE;
    /* a first start that fails leaves no child: no later one without its data */
    if (fw != NULL) t->Fw.Address = 0;
    if (fw == NULL && !ThcLost(t) && !t->Leaving) Rest(t);
    return FALSE;
}

/* Stop and start after an error. With a rest, and for the third error within
   10 s, the start waits for the end of it. */
static void Recover(THC *t, BOOLEAN rest)
{
    ULONG now;

    if (!t->Absent) TakeRing(t);
    Lose(t);
    now = OsTimeMs();
    if (rest || (t->FaultCount >= 2 && now - t->Faults[(t->FaultCount - 2) % 3] < 10000)) Rest(t);
    t->Faults[t->FaultCount++ % 3] = now;
    if (t->FaultCount >= 6) t->FaultCount -= 3;
    UsbLog(LOG_INFO, "i2c: THC %04x: status %08x, cause %08x, started again\n", t->Device,
           Read(t, INT_STATUS), Read(t, ERR_CAUSE));
    if (ThcStop(t) && !t->Hold && !t->Leaving) ThcStart(t, NULL);
}

/* Before each call: what stops it, or I2C_OK. */
static int Ready(THC *t)
{
    if (ThcLost(t)) return I2C_NOT_READY;
    if (t->Hold) {
        if (OsTimeMs() - t->HoldAt < t->HoldMs) return I2C_NOT_READY;
        t->Hold = FALSE;
    }
    if (!t->Running && !ThcStart(t, NULL)) return I2C_NOT_READY;
    if (t->Broken) Recover(t, FALSE);
    return t->Running ? I2C_OK : t->Dead ? I2C_NOT_READY : I2C_ERR;
}

static int Settle(THC *t, int r)
{
    if (r != RESULT_RESTART && !t->Broken && !t->Absent) return r;
    Recover(t, FALSE);
    return t->Dead ? I2C_NOT_READY : I2C_ERR;
}

static BOOLEAN Collect(THC *t)
{
    if (t->Quiet) {
        if (OsTimeMs() - t->QuietAt < STEP_MS) return FALSE;
        t->Empty = 0;
        FreeInput(t);
    }
    t->Deadline = OsTimeMs() + STEP_MS;
    TakeRing(t);
    if (t->Broken) return FALSE;
    if (Read(t, RX2 + RX_STATUS) & 8) TakeLast(t);      /* a full ring: its frames first */
    if (ErrorSeen(t) || (Read(t, RX2 + RX_STATUS) & 0xA)) {
        t->Broken = TRUE;
        return FALSE;
    }
    if (Read(t, INT_STATUS) & INT_ABORT) {
        /* an input read that the device refused */
        if (!HoldInput(t)) {
            t->Broken = TRUE;
            return FALSE;
        }
        FreeInput(t);
    }
    if (t->Empty >= 64) {
        if (!Quiesce(t)) t->Broken = TRUE;
        t->Quiet = TRUE;
        t->QuietAt = OsTimeMs();
    }
    return TRUE;
}

static BOOLEAN Waiting(const THC *t)
{
    return (BOOLEAN)(t->Count != 0 || t->LossLeft != 0);
}

BOOLEAN ThcUp(const THC *t)
{
    return (BOOLEAN)(t->Running && !ThcDead(t));
}

void ThcService(THC *t)
{
    if (!t->Running && !ThcLost(t) && t->Fw.Address != 0) Ready(t);
}

BOOLEAN ThcPending(THC *t)
{
    if (ThcDead(t)) return FALSE;
    if (Waiting(t)) return TRUE;
    if (Ready(t) != I2C_OK) return Waiting(t);
    Collect(t);
    if (t->Broken) Recover(t, FALSE);
    return (BOOLEAN)(Waiting(t) && !ThcDead(t));
}

int ThcInput(THC *t, UCHAR *buf, ULONG len)
{
    ULONG n;

    if (!ThcPending(t)) return t->Dead || t->Absent ? I2C_NOT_READY : I2C_IDLE;
    if (t->LossLeft && t->LossAfter == 0) {
        t->LossLeft--;
        return I2C_ERR;
    }
    n = t->Length[t->First];
    UsbMemSet(buf, 0, len);
    if (n > len) {                          /* a cut report would say a length it has not */
        ThcForget(t);                       /* with what stands behind it: the errors come in one row */
        t->LossLeft--;
        return I2C_ERR;
    }
    UsbMemCpy(buf, t->Queue[t->First], n);
    t->First = (t->First + 1) % QUEUE;
    t->Count--;
    if (t->LossLeft) t->LossAfter--;
    return I2C_OK;
}

void ThcDrain(THC *t)
{
    if (t->Running && !t->Dead) {
        t->Deadline = OsTimeMs() + STEP_MS;
        if (!t->Quiet) TakeRing(t);
        if (t->Broken) Recover(t, FALSE);
    }
    t->First = t->Count = t->LossAfter = t->LossLeft = 0;
}

/* RESET, and its answer before anything else is asked of the device. */
static int Reset(THC *t, const UCHAR *w, ULONG len)
{
    ULONG start, turn = 0;
    UCHAR answer[2];
    BOOLEAN sent = FALSE;
    int r;

    /* the answer to a reset given up may still come, and is not to be taken for
       that of this one: it gets its full time first, and the caller asks again */
    if (t->Doubt) {
        TakeRing(t);
        if (t->Broken) goto failed;
        if (t->Doubt && OsTimeMs() - t->DoubtAt < RESET_MS) return I2C_NOT_READY;
        t->Doubt = FALSE;
    }
    if (!HoldInput(t) || !StopRead(t, RX2)) goto failed;
    sent = TRUE;
    r = Send(t, w, len);
    if (r == I2C_NACK) sent = FALSE;        /* the device did not take it */
    if (r != I2C_OK) goto failed;
    if (!StartRing(t)) goto failed;
    t->First = t->Count = t->LossAfter = t->LossLeft = 0;
    t->AwaitReset = TRUE;
    t->Answered = FALSE;
    FreeInput(t);
    start = OsTimeMs();
    do {
        TakeRing(t);
        if (t->Broken || t->Leaving || ErrorSeen(t) || (Read(t, INT_STATUS) & INT_ABORT)) goto failed;
        if (t->Answered) break;
        Pause(&turn);
    } while (OsTimeMs() - start < RESET_MS);
    if (!t->Answered) {
        t->Deadline = OsTimeMs() + STEP_MS;
        if (!HoldInput(t)) goto failed;
        TakeRing(t);
        if (t->Broken) goto failed;
        if (!t->Answered) {
            /* two zero bytes count as the answer, as for Linux: after 5 seconds */
            r = WriteRead(t, t->InputRegister, answer, 2);
            if (r != I2C_OK || answer[0] || answer[1]) goto failed;
            t->Doubt = TRUE;                /* it may still come by itself */
            t->DoubtAt = OsTimeMs();
            t->AwaitReset = FALSE;
            t->Empty = 1;
            Queue(t, answer, 2);
        }
        FreeInput(t);
    }
    t->Unreset = t->HoldMs = 0;
    return I2C_OK;

failed:
    UsbLog(LOG_INFO, "i2c: THC %04x: no answer to the reset\n", t->Device);
    t->AwaitReset = FALSE;
    if (sent) {
        t->Doubt = TRUE;
        t->DoubtAt = OsTimeMs();
        /* each such wait holds up the other devices of the caller: rests between
           them, and not without end */
        if (!t->Leaving && ++t->Unreset >= RESET_TRIES) t->GaveUp = TRUE;
    }
    Recover(t, (BOOLEAN)(sent && !t->Leaving));
    if (t->GaveUp)
        UsbLog(LOG_ERR, "i2c: THC %04x: the device does not finish its reset, off until the next wake\n", t->Device);
    return I2C_NOT_READY;
}

int ThcTransfer(THC *t, const UCHAR *w, ULONG wl, UCHAR *buf, ULONG rl)
{
    USHORT reg;
    ULONG want = 0, got = 0;
    int r;

    if (wl == 0 && rl == 0) return I2C_ERR;
    if (wl == 0 && rl > 1) return ThcInput(t, buf, rl);
    r = Ready(t);
    if (r != I2C_OK) return r;
    t->Deadline = OsTimeMs() + STEP_MS;
    if (wl == 0) {                          /* does it answer? */
        UCHAR d[30];

        if (!HoldInput(t)) return Settle(t, RESULT_RESTART);
        r = WriteRead(t, t->Fw.DescriptorRegister, d, 30);
        if (r == RESULT_RESTART) return Settle(t, r);
        FreeInput(t);
        if (r == I2C_OK) buf[0] = d[0];
        return r;
    }
    if (wl < 2 || wl > 4096) return I2C_ERR;
    reg = (USHORT)GET16(w);
    if (rl == 0) {
        if (wl < 3) return I2C_ERR;
        if (wl >= 4 && reg == t->CommandRegister && (w[3] & 0x0F) == 1) return Reset(t, w, wl);
        if (!HoldInput(t)) return Settle(t, RESULT_RESTART);
        r = Send(t, w, wl);
        if (r == RESULT_RESTART) return Settle(t, r);
        FreeInput(t);
        return r;
    }
    if (wl == 2 && reg == t->ReportRegister && rl <= 8192) want = rl;
    else if (wl == 2 && rl <= 64) want = 0;
    else if (wl < 4 || wl > 7 || reg != t->CommandRegister || (w[3] & 0x0F) != 2) return I2C_ERR;
    if (!HoldInput(t)) return Settle(t, RESULT_RESTART);
    if (wl == 2 && !want) {
        r = WriteRead(t, reg, buf, rl);
        if (r == RESULT_RESTART) return Settle(t, r);
        FreeInput(t);
        return r;
    }
    if (!StopRead(t, RX2)) return Settle(t, RESULT_RESTART);
    TakeLast(t);
    t->Deadline = OsTimeMs() + STEP_MS;
    if (t->Broken) return Settle(t, RESULT_RESTART);
    UsbMemSet(buf, 0, rl);
    r = Ask(t, w, wl, want, buf, rl, &got);
    if (r == RESULT_RESTART) return Settle(t, r);
    if (!StartRing(t)) return Settle(t, RESULT_RESTART);
    FreeInput(t);
    return r;
}

/* ---- the function and its firmware data ---- */

THC *ThcAssign(UCHAR *Registers, ULONGLONG Base, ULONG Length, ULONG PciKey, USHORT Device, void *Pdo)
{
    THC *t = NULL;
    int i;

    if (Registers == NULL || Length < 0x2000 || PciKey > 0xFFFF || !ThcMatch(((ULONG)Device << 16) | 0x8086))
        return NULL;
    for (i = 0; i < (int)(sizeof(Functions) / sizeof(Functions[0])) && t == NULL; i++)
        if (Functions[i].Used && Functions[i].PciKey == PciKey) t = &Functions[i];
    for (i = 0; i < (int)(sizeof(Functions) / sizeof(Functions[0])) && t == NULL; i++)
        if (!Functions[i].Used) t = &Functions[i];
    if (t == NULL) return NULL;
    if (t->Used && (t->Dead || t->Running || t->Pdo != Pdo || t->Device != Device)) return NULL;
    t->Used = TRUE;
    t->PciKey = PciKey;
    t->Device = Device;
    t->Pdo = Pdo;
    t->Regs = Registers;
    t->Base = Base;
    t->Leaving = t->Hold = t->GaveUp = t->Doubt = FALSE;
    t->HoldMs = t->Unreset = 0;
    t->Described = FALSE;
    t->First = t->Count = t->LossAfter = t->LossLeft = 0;
    return t;
}

static BOOLEAN Number(const UCHAR *p, ULONG max, ULONG *v)
{
    ULONGLONG n = (ULONGLONG)GET32(p) | ((ULONGLONG)GET32(p + 4) << 32);

    *v = (ULONG)n;
    return (BOOLEAN)(n <= max);
}

BOOLEAN ThcFirmwareCheck(USHORT Device, const UCHAR *icrs, ULONG icrsLength,
                         const UCHAR *isub, ULONG isubLength, THC_FIRMWARE *fw)
{
    ULONG first, on, v, most = 0;

    if (icrsLength < 12 || isubLength < 145) return FALSE;
    fw->Address = (USHORT)GET16(icrs);
    if (fw->Address < 0x08 || fw->Address > 0x77 || icrs[10] != 0 ||
        !Number(icrs + 2, 1000000, &fw->SpeedHz) || fw->SpeedHz < 10000) return FALSE;
    first = fw->SpeedHz <= 100000 ? 0 : fw->SpeedHz <= 400000 ? 4 : 9;
    if (!Number(isub + first * 8, 0xFFFF, &fw->High) || !Number(isub + first * 8 + 8, 0xFFFF, &fw->Low) ||
        !Number(isub + first * 8 + 16, 0xFFFF, &fw->TxHold) || !Number(isub + first * 8 + 24, 0xFF, &fw->RxHold) ||
        !fw->High || !fw->Low) return FALSE;
    fw->FrameLimit = fw->Delay = 0;
    switch (Device) {
    case 0xE348: case 0xE34A: case 0xE448: case 0xE44A: case 0x4D48: case 0x4D4A: most = 255; break;
    case 0xD348: case 0xD34A: most = 65535; break;
    }
    if (most && isubLength >= 177) {
        /* out of range is not used, as if it were off */
        if (Number(isub + 144, 0xFFFFFFFFUL, &on) && on && Number(isub + 152, most, &v)) fw->FrameLimit = v;
        if (Number(isub + 160, 0xFFFFFFFFUL, &on) && on) fw->Delay = Number(isub + 168, 255, &v) ? v : 255;
    }
    return TRUE;
}
