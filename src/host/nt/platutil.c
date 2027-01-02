/*
 * platutil.c - the shared helpers of the host: the small runtime utilities of
 * WINUSB's usbutil.c and the PCI relocation of usbcore.c, each function copied
 * by range from the arrived files (src/host/nt/arrived/), which are removed
 * once this file is in place.
 *
 * From usbutil.c:
 *   UsbDebugLevel     7
 *   UsbMemCpy         9-25
 *   UsbMemSet         27-34
 *   UsbMemCmp         36-49
 *   PUT16             51-56
 *   PUT32             58-65
 *   UsbVFormat        84-196
 *   UsbFormat         198-207
 *   UsbLog            209-223
 *   (UsbHexDump is not copied: no module calls it)
 *
 * From usbcore.c:
 *   RL_CFG32, RL_CFGW32, RL_MAP, RL_UNMAP, the include of pcireloc.c   1389-1395
 *   UsbPciRelocateAll 1414-1425
 *   UsbPciRelocateBar 1427-1433
 *
 * UsbPciRelocateAll/Bar follow this record's PciReloc setting (0/1/2) instead of
 * WINUSB's RelocateBars (0..3).  The relocation is NT 3.1-4.0 only, where the
 * kernel never maps memory above 4 GB, so CanMapHigh and its PAE/x64 case are gone,
 * and platscan.c decides when to run UsbPciRelocateAll.
 *
 * RL_LOG was a variadic macro (usbcore.c 1394); MSVC 6.0 has no variadic
 * macros, so it becomes the static function RlLog below, which emits the same
 * two UsbLog calls (the message, then the newline) as the macro did.
 */

#include "winusbnt.h"

ULONG UsbDebugLevel = LOG_INFO;

void UsbMemCpy(void *Dst, const void *Src, ULONG Len)
{
    UCHAR *d = (UCHAR *)Dst;
    const UCHAR *s = (const UCHAR *)Src;

    if ((((ULONG)(USB_UPTR)d | (ULONG)(USB_UPTR)s) & 3) == 0) {
        while (Len >= 4) {
            *(ULONG *)d = *(const ULONG *)s;
            d += 4;
            s += 4;
            Len -= 4;
        }
    }
    while (Len--) {
        *d++ = *s++;
    }
}

void UsbMemSet(void *Dst, int Val, ULONG Len)
{
    UCHAR *d = (UCHAR *)Dst;

    while (Len--) {
        *d++ = (UCHAR)Val;
    }
}

int UsbMemCmp(const void *A, const void *B, ULONG Len)
{
    const UCHAR *a = (const UCHAR *)A;
    const UCHAR *b = (const UCHAR *)B;

    while (Len--) {
        if (*a != *b) {
            return (int)*a - (int)*b;
        }
        a++;
        b++;
    }
    return 0;
}

void PUT16(void *P, USHORT V)
{
    UCHAR *p = (UCHAR *)P;
    p[0] = (UCHAR)V;
    p[1] = (UCHAR)(V >> 8);
}

void PUT32(void *P, ULONG V)
{
    UCHAR *p = (UCHAR *)P;
    p[0] = (UCHAR)V;
    p[1] = (UCHAR)(V >> 8);
    p[2] = (UCHAR)(V >> 16);
    p[3] = (UCHAR)(V >> 24);
}

/* Minimal formatter: %d %u %x %X %s %c %p %%, optional '0' flag, width, 'l' */
int UsbVFormat(char *Buf, int Size, const char *Fmt, va_list Ap)
{
    int pos = 0;
    char tmp[16];

    if (Size <= 0) {
        return 0;
    }
    while (*Fmt) {
        char c = *Fmt++;
        int width = 0;
        int zero = 0;
        int len;
        ULONG v;
        const char *s;

        if (c != '%') {
            if (pos < Size - 1) {
                Buf[pos++] = c;
            }
            continue;
        }
        if (*Fmt == '0') {
            zero = 1;
            Fmt++;
        }
        while (*Fmt >= '0' && *Fmt <= '9') {
            width = width * 10 + (*Fmt - '0');
            Fmt++;
        }
        if (*Fmt == 'l') {
            Fmt++;
        }
        c = *Fmt++;
        len = 0;
        s = tmp;
        switch (c) {
        case 'd':
        case 'u':
        case 'x':
        case 'X':
        case 'p': {
            int neg = 0;
            ULONG base = (c == 'd' || c == 'u') ? 10 : 16;
            const char *digits = (c == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";
            v = va_arg(Ap, ULONG);
            if (c == 'p') {
                width = 8;
                zero = 1;
            }
            if (c == 'd' && (LONG)v < 0) {
                neg = 1;
                v = (ULONG)(-(LONG)v);
            }
            do {
                tmp[15 - len] = digits[v % base];
                v /= base;
                len++;
            } while (v && len < 15);
            if (neg) {
                if (zero) {
                    if (pos < Size - 1) {
                        Buf[pos++] = '-';
                    }
                    width--;
                } else {
                    tmp[15 - len] = '-';
                    len++;
                }
            }
            s = &tmp[16 - len];
            break;
        }
        case 's':
            s = va_arg(Ap, const char *);
            if (s == NULL) {
                s = "(null)";
            }
            while (s[len]) {
                len++;
            }
            zero = 0;
            break;
        case 'c':
            tmp[0] = (char)va_arg(Ap, int);
            len = 1;
            zero = 0;
            break;
        case '%':
            tmp[0] = '%';
            len = 1;
            break;
        default:
            tmp[0] = '?';
            len = 1;
            break;
        }
        while (width > len) {
            if (pos < Size - 1) {
                Buf[pos++] = zero ? '0' : ' ';
            }
            width--;
        }
        while (len-- > 0) {
            if (pos < Size - 1) {
                Buf[pos++] = *s;
            }
            s++;
        }
    }
    Buf[pos] = 0;
    return pos;
}

int UsbFormat(char *Buf, int Size, const char *Fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, Fmt);
    r = UsbVFormat(Buf, Size, Fmt, ap);
    va_end(ap);
    return r;
}

void UsbLog(ULONG Level, const char *Fmt, ...)
{
    char buf[256];
    va_list ap;
    int n;

    if (Level > UsbDebugLevel) {
        return;
    }
    n = UsbFormat(buf, sizeof(buf), "winusbnt: ");
    va_start(ap, Fmt);
    UsbVFormat(buf + n, sizeof(buf) - n, Fmt, ap);
    va_end(ap);
    OsLogStr(buf);
}

#ifdef USB_WDM
/* Resource assignment is owned by Plug and Play on WDM. */
void UsbPciRelocateAll(void)
{
}

ULONG UsbPciRelocateBar(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off)
{
    UsbLog(LOG_ERR, "PnP: cannot relocate %u:%u.%u BAR %x\n", Bus, Dev, Fn, Off);
    return 0;
}
#else
/* 64-bit BARs that the firmware put above 4 GB go below 4 GB (pcireloc.c) */
#define RL_CFG32(b, d, f, o)     OsPciRead((UCHAR)(b), (UCHAR)(d), (UCHAR)(f), o, 4)
#define RL_CFGW32(b, d, f, o, v) OsPciWrite((UCHAR)(b), (UCHAR)(d), (UCHAR)(f), o, v, 4)
#define RL_MAP(pa, size)         OsMapMmio(0, pa, size)
#define RL_UNMAP(va, size)       OsUnmapMmio(va, size)
static void RlLog(const char *Fmt, ...)
{
    char buf[512];
    va_list ap;

    va_start(ap, Fmt);
    UsbVFormat(buf, sizeof(buf), Fmt, ap);
    va_end(ap);
    UsbLog(LOG_INFO, "%s", buf);
    UsbLog(LOG_INFO, "\n");
}
#define RL_LOG RlLog
#include "pcireloc.c"

/* PciReloc (platscan.c, NT 3.1-4.0 only): 0 move nothing, 1 (default) move only
   the BARs of functions the host drives, through the modules' own
   UsbPciRelocateBar calls, 2 run UsbPciRelocateAll first (WINUSB), which also
   moves other functions and bridge windows.  platscan.c calls UsbPciRelocateAll
   for 2; UsbPciRelocateBar honours 0. */
void UsbPciRelocateAll(void)
{
    PciRelocateAll();
}

ULONG UsbPciHoleBottom(void)
{
    return PciHoleBottom();
}

ULONG UsbPciRelocateBar(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off)
{
    if (!OsGetConfig("PciReloc", 1)) {
        return 0;
    }
    return PciRelocateBar(Bus, Dev, Fn, Off);
}
#endif
