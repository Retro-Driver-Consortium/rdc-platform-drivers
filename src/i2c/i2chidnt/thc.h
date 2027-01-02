/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * thc.h - Intel Touch Host Controller in HIDI2C mode (record 0010).
 * Only in the amd64 WDM image. Every call but ThcGone runs at PASSIVE_LEVEL
 * with the lock of its controller held.
 */
#ifndef THC_H
#define THC_H

#include "usbos.h"

typedef struct _THC THC;

/* What ICRS, ISUB and _DSM gave, checked by ThcFirmwareCheck */
typedef struct _THC_FIRMWARE {
    USHORT Address, DescriptorRegister;
    ULONG  SpeedHz, High, Low, TxHold, RxHold;
    ULONG  FrameLimit, Delay;               /* 0: off */
} THC_FIRMWARE;

BOOLEAN ThcMatch(ULONG Id);                 /* vendor in the low word, device in the high */
THC *ThcAssign(UCHAR *Registers, ULONGLONG Base, ULONG Length, ULONG PciKey, USHORT Device, void *Pdo);
BOOLEAN ThcFirmwareCheck(USHORT Device, const UCHAR *Icrs, ULONG IcrsLength,
                         const UCHAR *Isub, ULONG IsubLength, THC_FIRMWARE *Fw);

BOOLEAN ThcStart(THC *T, const THC_FIRMWARE *Fw);      /* Fw NULL: again with the same */
BOOLEAN ThcStop(THC *T);                    /* FALSE: dead, no start until Windows starts again */
void    ThcLeave(THC *T, BOOLEAN On);       /* on: without the lock, a stop waits for it */
void    ThcForget(THC *T);
void    ThcDetach(THC *T);                  /* stopped; its registers are unmapped next */
BOOLEAN ThcUp(const THC *T);
void    ThcService(THC *T);                 /* from time to time, for one that did not come back */
BOOLEAN ThcDead(const THC *T);
BOOLEAN ThcLost(const THC *T);              /* dead, or given up until the next wake */
void    ThcGone(THC *T);                    /* surprise removal: no access after this returns */

int     ThcTransfer(THC *T, const UCHAR *W, ULONG Wl, UCHAR *R, ULONG Rl);
int     ThcInput(THC *T, UCHAR *Buf, ULONG Len);
BOOLEAN ThcPending(THC *T);
void    ThcDrain(THC *T);

/* The host's side: one buffer below 4 GB that is never given back after ThcKeep. */
UCHAR  *ThcAllocate(void *Pdo, ULONG Bytes, ULONGLONG *Physical);
void    ThcRelease(void *Pdo, ULONG Bytes, UCHAR *Memory, ULONGLONG Physical);
void    ThcKeep(void *Pdo);                 /* the image stays loaded from now on */

#endif
