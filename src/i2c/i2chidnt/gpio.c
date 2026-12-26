/*
 * gpio.c - GPIO pads for i2chid.c (see gpio.h). Ported from WINAUDIO.
 *
 * Sunrise Point and later ("pinctrl-intel"): the controller device (INT344B,
 * INT34BB, INT34C5, INTC1057, ...) has one memory resource per pad community;
 * when the firmware fills those in at run time the community lies at
 * SBREG_BAR + (port id << 16) with SBREG_BAR from the DSDT (SBRG) or the P2SB
 * device. ACPI pin numbers map to pads through the pad groups of each
 * community (tables generated from Linux drivers/pinctrl/intel). PADBAR gives
 * the pad registers; PADCFG0 bit 0 is the output level, bit 1 the input level,
 * bit 8 disables the output. Bay Trail (INT33FC) and Cherry Trail (INT33FF)
 * have their own layouts. AMD FCH (AMDI0030 / AMD0030 / AMDI0031, Linux
 * pinctrl-amd): one 32-bit register per pin at pin*4, output value bit 22,
 * output enable bit 23, input level bit 16. Unknown controllers with one
 * memory resource: pin = pad.
 */
#include "usbinput.h"
#include "acpi.h"
#include "aml.h"
#include "gpio.h"
#ifdef PLAT_I2C_WDM
#include "platclaim.h"
#endif

#define MMIO32(a, o)  (*(volatile ULONG *)((UCHAR *)(a) + (o)))
#ifndef ARRAYSIZE
#define ARRAYSIZE(a)  (sizeof(a) / sizeof((a)[0]))
#endif

typedef struct { USHORT Base, Size; SHORT GpioBase; } GPP;           /* GpioBase -1: no ACPI numbers */
typedef struct { UCHAR Bar; CHAR Com; USHORT PinBase, NPins; UCHAR NGpp; const GPP *Gpp; } COMM;
typedef struct { const char *Hid; UCHAR Uid; UCHAR Fam; const COMM *C; } SOC;   /* Uid 255: any */

#include "gpiotab.h"

#define FAM_SPT   1     /* port id 0xAF - community */
#define FAM_CNL   2     /* 0x6E - community (Cannon Lake .. Alder Lake, Jasper Lake) */
#define FAM_EHL   3
#define FAM_MTL   4
#define FAM_APL   5
#define FAM_GLK   6

#define PADBAR          0x0C
#define PADCFG0_TX      0x001
#define PADCFG0_RX      0x002
#define PADCFG0_TXDIS   0x100
#define PADCFG0_RXDIS   0x200
#define PADCFG0_PMODE   0x3C00

typedef struct {
    char    Name[5];
    UCHAR   Kind;               /* 1 pinctrl-intel, 2 Bay Trail, 3 Cherry Trail, 4 linear, 5 AMD */
    const COMM *C;
    const UCHAR *BytMap;
    ULONG   BytLen;
    UCHAR  *Va[8];
    ULONG   Pa[8], MapLen[8], PadOff[8], PadStride[8];
    BOOLEAN Ok;
} GPIO_CTRL;

#define MAX_GCTRL 8
static GPIO_CTRL g_Ctrl[MAX_GCTRL];
static GPIO_CLAIM ClaimMemory;

void GpioSetClaim(GPIO_CLAIM Claim)
{
    ClaimMemory = Claim;
}

/* The ownership guard must run before an arbiter claim or an MMIO access. */
static BOOLEAN AllowWindow(ULONG Base, ULONG Length)
{
    if (Base == 0 || Length == 0 || Base > 0xFFFFFFFFUL - (Length - 1) ||
        !AmlAllowMemory(Base, Length, I2cAllowAmlMemory)) return FALSE;
    if (ClaimMemory == NULL || ClaimMemory(Base, Length)) return TRUE;
    UsbLog(LOG_INFO, "gpio: window at %08x is unavailable, polling without GPIO\n", Base);
    return FALSE;
}

static void CloseCtrl(GPIO_CTRL *g)
{
    ULONG i;

    for (i = 0; i < ARRAYSIZE(g->Va); i++) {
        if (g->Va[i]) OsUnmapMmio(g->Va[i], g->MapLen[i]);
    }
    UsbMemSet(g, 0, sizeof(*g));
}

/* The Intel PCH sideband aperture is 16 MB. A hidden function does not
   expose its BAR, so claim the standard aperture first and use it only
   if the revealed BAR matches. Firmware can supply other bases via SBRG. */
#define SBREG_BASE   0xFD000000UL
#define SBREG_LENGTH 0x01000000UL

static ULONG SbregBase(UCHAR fam)
{
    UCHAR dev = (fam == FAM_APL || fam == FAM_GLK) ? 0x0D : 0x1F;
    UCHAR fn = (fam == FAM_APL || fam == FAM_GLK) ? 0 : 1;
    ULONG bar;
    BOOLEAN hidden;
    ULONGLONG sbrg = 0;

    if (AmlGlobalInt("SBRG", &sbrg) && sbrg && sbrg <= 0xFFFFFFFFUL && !(sbrg & 0xFFFFFF)) {
        return (ULONG)sbrg;
    }
    hidden = (USHORT)OsPciRead(0, dev, fn, 0, 2) == 0xFFFF;
    if (hidden) {
#ifdef USB_WDM
        return 0;
#else
        if (ClaimMemory == NULL || (USHORT)OsPciRead(0, 0x1F, 0, 0, 2) != 0x8086 ||
            !AllowWindow(SBREG_BASE, SBREG_LENGTH)) return 0;
        OsPciWrite(0, dev, fn, 0xE1, 0, 1);
#endif
    }
    bar = OsPciRead(0, dev, fn, 0x10, 4) & ~0xFUL;
    if (OsPciRead(0, dev, fn, 0x14, 4)) bar = 0;
    if (hidden) {
        OsPciWrite(0, dev, fn, 0xE1, 1, 1);
        if (bar != SBREG_BASE) {
            UsbLog(LOG_INFO, bar == 0 ?
                   "gpio: P2SB BAR unavailable after unhide attempt, polling without GPIO\n" :
                   "gpio: P2SB BAR is outside the claimed window, polling without GPIO\n");
            return 0;
        }
    }
    return (bar && bar != 0xFFFFFFF0UL) ? bar : 0;
}

static ULONG PortId(UCHAR fam, int com, ULONG uid)
{
    static const UCHAR mtl[6] = { 0xD1, 0xD2, 0, 0xD3, 0xD4, 0xD5 };
    static const UCHAR apl[5] = { 0, 0xC5, 0xC4, 0xC7, 0xC0 };
    static const UCHAR glk[5] = { 0, 0xC4, 0xC5, 0xC9, 0xC8 };
    switch (fam) {
    case FAM_SPT: return com >= 0 && com <= 3 ? 0xAF - com : 0;
    case FAM_CNL: return com >= 0 && com <= 5 ? 0x6E - com : 0;
    case FAM_EHL: return uid <= 5 ? 0x6E - uid : 0;
    case FAM_MTL: return com >= 0 && com <= 5 ? mtl[com] : 0;
    case FAM_APL: return uid <= 4 ? apl[uid] : 0;
    case FAM_GLK: return uid <= 4 ? glk[uid] : 0;
    }
    return 0;
}

static BOOLEAN MapComm(GPIO_CTRL *g, ULONG i, ULONG pa, ULONG len)
{
    UCHAR *va;
    ULONG rev, pad;

    if (len < PADBAR + 4) return FALSE;
    va = (UCHAR *)OsMapMmio(0, pa, len);
    if (!va) {
        return FALSE;
    }
    rev = MMIO32(va, 0);
    pad = MMIO32(va, PADBAR);
    if (rev == 0xFFFFFFFF || !pad || pad >= len) {
        UsbLog(LOG_INFO, "gpio: %s community %u at %08x not present (%08x %08x)\n", g->Name, i, pa, rev, pad);
        OsUnmapMmio(va, len);
        return FALSE;
    }
    g->Va[i] = va;
    g->Pa[i] = pa;
    g->PadOff[i] = pad;
    g->MapLen[i] = len;
    g->PadStride[i] = ((rev >> 16) >= 0x092) ? 16 : 8;
    return TRUE;
}

static int StrEq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == 0 && *b == 0;
}

static GPIO_CTRL *OpenCtrl(const char *name)
{
    GPIO_CTRL *g = NULL;
    AML_CRS crs;
    char hid[16];
    ULONG uid = 0, i, n;
#ifdef PLAT_I2C_WDM
    ULONG claims = PlatClaimGpioCount();
#endif

    for (i = 0; i < MAX_GCTRL; i++) {
        if (!g_Ctrl[i].Name[0] && !g) g = &g_Ctrl[i];
        if (!UsbMemCmp(g_Ctrl[i].Name, name, 4))
            return g_Ctrl[i].Ok ? &g_Ctrl[i] : NULL;
    }
    if (!g) return NULL;
    UsbMemCpy(g->Name, name, 4);
    if (!AmlGpioController(name, hid, sizeof(hid), &uid, &crs)) {
        UsbLog(LOG_ERR, "gpio: controller %s not in the ACPI tables\n", name);
        goto fail;
    }
    if (StrEq(hid, "INT33FC") || StrEq(hid, "INT33FF")) {        /* Bay Trail / Cherry Trail */
        ULONG len = crs.NMem && crs.MemLen[0] ? crs.MemLen[0] : 0x8000;
        if (!crs.NMem || !crs.MemBase[0]) {
            UsbLog(LOG_ERR, "gpio: %s (%s) has no memory resource\n", name, hid);
            goto fail;
        }
        g->Kind = (UCHAR)(hid[5] == 'F' && hid[6] == 'C' ? 2 : 3);
        if (g->Kind == 2) {
            if (uid == 1) { g->BytMap = g_BytScore; g->BytLen = sizeof(g_BytScore); }
            else if (uid == 2) { g->BytMap = g_BytNcore; g->BytLen = sizeof(g_BytNcore); }
            else { g->BytMap = g_BytSus; g->BytLen = sizeof(g_BytSus); }
        }
        g->Pa[0] = crs.MemBase[0];
        g->MapLen[0] = len > 0x10000 ? 0x10000 : len;
        if (!AllowWindow(g->Pa[0], g->MapLen[0])) goto fail;
        g->Va[0] = (UCHAR *)OsMapMmio(0, g->Pa[0], g->MapLen[0]);
        g->Ok = g->Va[0] != NULL;
        UsbLog(LOG_INFO, "gpio: %s %s uid %u at %08x\n", name, hid, uid, g->Pa[0]);
        if (g->Ok) return g;
        goto fail;
    }
    if (StrEq(hid, "AMDI0030") || StrEq(hid, "AMD0030") || StrEq(hid, "AMDI0031")) {
        ULONG len = crs.NMem && crs.MemLen[0] ? crs.MemLen[0] : 0x400;
        if (!crs.NMem || !crs.MemBase[0]) {
            UsbLog(LOG_ERR, "gpio: %s (%s) has no memory resource\n", name, hid);
            goto fail;
        }
        g->Kind = 5;
        g->Pa[0] = crs.MemBase[0];
        g->MapLen[0] = len > 0x2000 ? 0x2000 : len;
        if (!AllowWindow(g->Pa[0], g->MapLen[0])) goto fail;
        g->Va[0] = (UCHAR *)OsMapMmio(0, g->Pa[0], g->MapLen[0]);
        g->Ok = g->Va[0] != NULL;
        UsbLog(LOG_INFO, "gpio: %s %s (AMD) at %08x\n", name, hid, g->Pa[0]);
        if (g->Ok) return g;
        goto fail;
    }
    for (i = 0; i < ARRAYSIZE(g_Socs); i++) {
        if (StrEq(g_Socs[i].Hid, hid) && (g_Socs[i].Uid == 255 || g_Socs[i].Uid == uid)) {
            break;
        }
    }
    if (i < ARRAYSIZE(g_Socs)) {
        const SOC *soc = &g_Socs[i];
        ULONG sbreg = 0;
        BOOLEAN sbregRead = FALSE;
        g->Kind = 1;
        g->C = soc->C;
        for (n = 0; n < 8 && soc->C[n].Bar != 0xFF; n++) {
            ULONG bar = soc->C[n].Bar, pa = bar < (ULONG)crs.NMem ? crs.MemBase[bar] : 0, pid;
            ULONG len = pa && crs.MemLen[bar] ? crs.MemLen[bar] : 0x10000;
            int com = soc->C[n].Com;
            if (soc->Fam == FAM_SPT && com < 0) {
                com = n == 2 ? 3 : (int)n;
            }
            if (!pa && (pid = PortId(soc->Fam, com, uid))) {
                if (!sbregRead) {
                    sbregRead = TRUE;
                    sbreg = SbregBase(soc->Fam);
                }
                if (sbreg && sbreg <= 0xFFFFFFFFUL - (pid << 16)) {
                    pa = sbreg + (pid << 16);
                }
            }
            if (!pa) continue;
            if (len > 0x10000) len = 0x10000;
            if (!AllowWindow(pa, len)) goto fail;
            if (MapComm(g, n, pa, len)) {
                g->Ok = TRUE;
            }
        }
        UsbLog(LOG_INFO, "gpio: %s %s uid %u: %u communities%s\n", name, hid, uid, n,
               g->Ok ? "" : ", none reachable");
        if (g->Ok) return g;
        goto fail;
    }
    if (crs.NMem == 1 && crs.MemBase[0]) {
        ULONG len = crs.MemLen[0] && crs.MemLen[0] < 0x10000 ? crs.MemLen[0] : 0x10000;

        if (!AllowWindow(crs.MemBase[0], len)) goto fail;
        if (MapComm(g, 0, crs.MemBase[0], len)) {
            g->Kind = 4;
            g->Ok = TRUE;
            UsbLog(LOG_INFO, "gpio: %s %s: unknown controller, pins taken as pads\n", name, hid);
            return g;
        }
    }
    UsbLog(LOG_ERR, "gpio: %s %s: controller not supported\n", name, hid);
fail:
    CloseCtrl(g);
#ifdef PLAT_I2C_WDM
    PlatClaimTruncateGpioWindows(claims);
#endif
    return NULL;
}

BOOLEAN GpioResolvePin(const char *Ctrl4, ULONG Pin, GPIO_PIN *P)
{
    GPIO_CTRL *g;
    ULONG n = 0, k;
    ULONGLONG offset;
    UsbMemSet(P, 0, sizeof(*P));
    if (Ctrl4 == NULL || Ctrl4[0] == 0) {
        return FALSE;
    }
    UsbMemCpy(P->Ctrl, Ctrl4, 4);
    P->Pin = (USHORT)Pin;
    g = OpenCtrl(Ctrl4);
    if (!g) {
        return FALSE;
    }
    P->Kind = g->Kind;
    switch (g->Kind) {
    case 2:                                                   /* Bay Trail: 16 bytes a pad, VAL at +8 */
        if (Pin >= g->BytLen) {
            return FALSE;
        }
        offset = g->BytMap[Pin] * 16 + 8;
        break;
    case 3:                                                   /* Cherry Trail: families of 15 pads */
        offset = 0x4400 + (ULONGLONG)(Pin / 15) * 0x400 + (Pin % 15) * 8;
        if (offset + 8 > g->MapLen[0]) return FALSE;
        break;
    case 4:
        offset = g->PadOff[0] + (ULONGLONG)Pin * g->PadStride[0];
        break;
    case 5:
        offset = (ULONGLONG)Pin * 4;
        break;
    default:
        for (n = 0; n < 8 && g->C[n].Bar != 0xFF; n++) {
            const COMM *c = &g->C[n];
            for (k = 0; k < c->NGpp; k++) {
                const GPP *gp = &c->Gpp[k];
                if (gp->GpioBase < 0 || Pin < (ULONG)gp->GpioBase || Pin >= (ULONG)gp->GpioBase + gp->Size) {
                    continue;
                }
                if (!g->Va[n]) {
                    return FALSE;
                }
                P->Pad = gp->Base + (Pin - gp->GpioBase) - c->PinBase;
                offset = g->PadOff[n] + (ULONGLONG)P->Pad * g->PadStride[n];
                goto resolve;
            }
        }
        UsbLog(LOG_INFO, "gpio: %s pin %u not in any pad group\n", g->Name, Pin);
        return FALSE;
    }
    P->Pad = Pin;

resolve:
    if (offset + 4 > g->MapLen[n] ||
        !AmlAllowMemory((ULONGLONG)g->Pa[n] + offset, 4, I2cAllowAmlMemory)) return FALSE;
    P->Cfg = g->Va[n] + (ULONG)offset;
    return TRUE;
}

void GpioSet(GPIO_PIN *P, BOOLEAN high)
{
    ULONG v;
    if (!P || !P->Cfg) {
        return;
    }
    v = MMIO32(P->Cfg, 0);
    switch (P->Kind) {
    case 2:                                                   /* VAL: bit 1 output disable (active low) */
        v = (v & ~2UL & ~1UL) | (high ? 1 : 0);
        break;
    case 3:                                                   /* PADCTRL0: GPIOEN 15, GPIOCFG 8-10 = GPO */
        v = (v & ~(0x700UL | 2UL)) | 0x8000UL | 0x100UL | (high ? 2 : 0);
        break;
    case 5:                                                   /* AMD: OUTPUT_VALUE 22, OUTPUT_ENABLE 23 */
        v = (v & ~(1UL << 22)) | (1UL << 23) | (high ? (1UL << 22) : 0);
        break;
    default:
        v = (v & ~(PADCFG0_PMODE | PADCFG0_TXDIS | PADCFG0_TX)) | (high ? PADCFG0_TX : 0);
        break;
    }
    MMIO32(P->Cfg, 0) = v;
    v = MMIO32(P->Cfg, 0);
    UsbLog(LOG_DBG, "gpio: %s pin %u -> %u (%08x)\n", P->Ctrl, P->Pin, high ? 1 : 0, v);
}

int GpioGet(GPIO_PIN *P)
{
    ULONG v;
    if (!P || !P->Cfg) {
        return -1;
    }
    v = MMIO32(P->Cfg, 0);
    switch (P->Kind) {
    case 2: return (int)(v & 1);
    case 3: return (int)(v & 1);
    case 5: return (v & (1UL << 16)) ? 1 : 0;                 /* PIN_STS */
    default: return (v & PADCFG0_RX) ? 1 : 0;
    }
}

BOOLEAN GpioOwnsRange(ULONG Base, ULONG Length)
{
    ULONG i, n;

    for (i = 0; i < MAX_GCTRL; i++) {
        for (n = 0; g_Ctrl[i].Ok && n < ARRAYSIZE(g_Ctrl[i].Va); n++) {
            if (g_Ctrl[i].Va[n] && Base >= g_Ctrl[i].Pa[n] && Length <= g_Ctrl[i].MapLen[n] &&
                Base - g_Ctrl[i].Pa[n] <= g_Ctrl[i].MapLen[n] - Length) return TRUE;
        }
    }
    return FALSE;
}

void GpioCloseAll(void)
{
    ULONG i;

    for (i = 0; i < MAX_GCTRL; i++) CloseCtrl(&g_Ctrl[i]);
}
