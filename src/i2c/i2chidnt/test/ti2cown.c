/*
 * ti2cown.c - host test of the I2cOwned ownership setting (record 0002,
 * section 5) against fake AMD FCH I2C controllers: I2cOwnedCount names how
 * many of I2cOwned0 .. I2cOwned7 hold an owned controller's physical MMIO
 * base, and a controller whose base is not among them is skipped. With the
 * count absent every address is eligible. A count of zero excludes them all.
 *
 * The module is included with a test-only MMIO override, and its statics are
 * reset between scenarios so one program covers them all.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "usbos.h"

ULONG DwRd32(const volatile ULONG *a);
void  DwWr32(volatile ULONG *a, ULONG v);
#undef MmioRd32
#define MmioRd32(a)    DwRd32((const volatile ULONG *)(a))
#undef MmioWr32
#define MmioWr32(a, v) DwWr32((volatile ULONG *)(a), (v))

static const char *TestDevicePath(const UCHAR *Body);
#define GpioResolvePin TestGpioResolvePin
#define GpioSet TestGpioSet
#define GpioGet TestGpioGet
#define AmlDevicePath TestDevicePath
#ifdef PLAT_NT_ACPI_IDENTITY
/* The controller start's identity scan in this harness. */
#define PagedPool 1
static void *ExAllocatePool(int Pool, ULONG Bytes) { (void)Pool; return malloc(Bytes); }
#endif
#include "i2cctrl.c"
#include "i2c_test_client.c"
#include "i2clegacy.c"
#undef AmlDevicePath
#undef GpioResolvePin
#undef GpioSet
#undef GpioGet
#define GpioCloseAll CloseRealGpio
#include "gpio.c"
#undef GpioCloseAll
const char *AmlDevicePath(const UCHAR *Body);

static const char *g_route_override;
static const char *g_duplicate_route;
static const char *TestDevicePath(const UCHAR *Body)
{
    return g_route_override ? g_route_override : AmlDevicePath(Body);
}

/* ------------------------------------------------------------------ */
/* fake DesignWare registers with a switchable answering device         */
/* ------------------------------------------------------------------ */
static int g_foreign;
static ULONG g_dw[0x400];             /* with the private registers at 0x800 */
static BOOLEAN g_last_gpio;
static int g_accesses, g_methods, g_gpio, g_answers, g_excluded_methods, g_inactive_probes;
static ULONG g_maps[8];
static int g_nmaps;
static ULONG g_region[2];
static UCHAR g_gnvs[0x1000];
static int g_gnvs_maps, g_controller_maps, g_blocked;
#define GNVS_BASE 0x0F000000UL
static int g_dsm_writes[2], g_unresolved, g_path_overflow, g_bridge_missing;
static int g_pci_writes;
static UCHAR g_pci_bus, g_pci_dev, g_pci_fn;
static ULONG g_pci_offset, g_pci_value;
static int g_pci_size, g_region_reads, g_legacy_closed;
static const UCHAR *g_legacy_opcode;
static ULONG g_power_bar[0x400], g_sibling_bar[0x400], g_gpio_mmio[0x400];
static ULONG g_moved_bar;
static int g_pci_fixture, g_sibling_maps, g_power_maps, g_long_stalls, g_long_sleeps;
static int g_fake_pad, g_write_bytes, g_read_bytes, g_read_offset;
static UCHAR g_register, g_pad_addr;
static const UCHAR g_pad_desc[30] = {
    30, 0, 0, 1, 1, 0, 0x40, 0, 0x04, 0, 0x40, 0,
    0, 0, 0, 0, 0x44, 0, 0x46, 0, 0x34, 0x12, 0x78, 0x56, 1, 0
};
#define POWER_BAR 0x93001000UL
#define SIBLING_BAR 0x94001000UL
#define GPIO_BASE 0x95000000UL

static BOOLEAN g_p2sb_fixture, g_p2sb_hidden, g_p2sb_allow, g_p2sb_claimed;
static unsigned g_p2sb_changes, g_p2sb_maps, g_p2sb_claims, g_p2sb_unclaimed;
static ULONG g_p2sb_bar;
static ULONG g_p2sb_community[0x10000 / sizeof(ULONG)];

static BOOLEAN Answering(void)
{
    return (BOOLEAN)(g_answers && (!g_fake_pad || g_dw[DW_TAR / 4] == g_pad_addr));
}

ULONG DwRd32(const volatile ULONG *a)
{
    ULONG off = (ULONG)((const UCHAR *)a - (const UCHAR *)g_dw);
    g_accesses++;
    switch (off) {
    case DW_COMP_TYPE:    return g_foreign ? 0x12345678UL : DW_TYPE_VALUE;
    case DW_COMP_PARAM1:  return 0x0F0F00UL;
    case DW_COMP_VERSION: return 0;
    case DW_SS_HCNT: case DW_SS_LCNT: case DW_FS_HCNT: case DW_FS_LCNT:
        return 0x100;
    case DW_ENABLE_STATUS:return 0;
    case DW_RAW_INTR:     return Answering() ? INT_STOP_DET : INT_TX_ABRT;
    case DW_STATUS:       return ST_TFE | (Answering() &&
        (!g_fake_pad || g_read_offset < g_read_bytes) ? ST_RFNE : 0);
    case DW_DATA_CMD:
        if (g_fake_pad) {
            int i = g_read_offset++;
            return g_write_bytes == 2 && g_register == 0x20 && i < sizeof(g_pad_desc) ?
                   g_pad_desc[i] : 0;
        }
        return g_dw[off / 4];
    default:
        return g_dw[off / 4];
    }
}

void DwWr32(volatile ULONG *a, ULONG v)
{
    ULONG off = (ULONG)((volatile UCHAR *)a - (volatile UCHAR *)g_dw);
    g_accesses++;
    if (off == DW_TAR && v == 0x2D) g_inactive_probes++;
    if (g_fake_pad && off == DW_DATA_CMD) {
        if (v & CMD_READ) g_read_bytes++;
        else if (g_write_bytes++ == 0) g_register = (UCHAR)v;
    }
    if (off == DW_ENABLE) {
        if (g_fake_pad) g_write_bytes = g_read_bytes = g_read_offset = 0;
        g_dw[off / 4] = v;
        g_dw[DW_ENABLE_STATUS / 4] = 0;
        return;
    }
    g_dw[off / 4] = v;
}

/* ------------------------------------------------------------------ */
/* OS fakes                                                             */
/* ------------------------------------------------------------------ */
static int g_amd = 1;
static ULONG g_count = 0xFFFFFFFFUL;
static ULONG g_owned[8];

void  UsbMemSet(void *d, int v, ULONG n) { memset(d, v, n); }
void  UsbMemCpy(void *d, const void *s, ULONG n) { memcpy(d, s, n); }
int   UsbMemCmp(const void *a, const void *b, ULONG n) { return memcmp(a, b, n); }
void *OsAlloc(ULONG n) { void *p = malloc(n ? n : 1); if (p) memset(p, 0, n ? n : 1); return p; }
void  OsFree(void *p) { free(p); }
void  OsStallUs(ULONG u) { if (u >= 1000) g_long_stalls = (int)u; }
static ULONG g_now;
void  OsSleepMs(ULONG m) { g_now += m; if (m >= 200) g_long_sleeps = (int)m; }
ULONG OsTimeMs(void) { return g_now; }
OS_IRQL OsRaise(void) { return 0; }
void  OsLower(OS_IRQL i) { (void)i; }
ULONG OsGetConfig(const char *n, ULONG d)
{
    if (strcmp(n, "I2cOwnedCount") == 0) return g_count;
    if (strncmp(n, "I2cOwned", 8) == 0 && n[8] >= '0' && n[8] <= '7' && n[9] == 0) {
        return g_owned[n[8] - '0'];
    }
    return d;
}
ULONG OsPciRead(UCHAR b, UCHAR d, UCHAR f, ULONG o, int s)
{
    (void)s;
    if (g_p2sb_fixture && b == 0 && d == 0x1F) {
        if (f == 0 && o == 0) return 0x8086;
        if (f == 1) {
            if (g_p2sb_hidden) return 0xFFFFFFFFUL;
            if (o == 0) return 0x8086;
            if (o == 0x10) return g_p2sb_bar | 4;
            if (o == 0x14) return 0;
        }
    }
    if (b == 0 && d == 2 && f == 0) {
        if (o == 0x0E) return 1;
        if (o == 0x18) return g_bridge_missing ? 0 : 0x00030300UL;
    }
    if (b == 3 && d == 0 && f == 1) {
        if (o == 0x10) return 0x93000000UL;
        if (o == 0x14 && g_pci_fixture) return g_moved_bar ? g_moved_bar : POWER_BAR;
    }
    if (b == 3 && d == 1 && f == 0 && g_pci_fixture) {
        if (o == 0x10) return 0x94000004UL;    /* 64-bit BAR consumes 0x14 */
        if (o == 0x18) return SIBLING_BAR;     /* next real BAR */
    }
    if (o == 0 && g_amd) return 0x1022UL;                /* AMD FCH, so AmdFixed runs */
    return 0;
}
void OsPciWrite(UCHAR b, UCHAR d, UCHAR f, ULONG o, ULONG v, int s)
{
    if (g_p2sb_fixture && b == 0 && d == 0x1F && f == 1 && o == 0xE1 && s == 1) {
        if (!g_p2sb_claimed) g_p2sb_unclaimed++;
        g_p2sb_changes++;
        g_p2sb_hidden = (BOOLEAN)(v != 0);
    }
    g_pci_writes++;
    g_pci_bus = b; g_pci_dev = d; g_pci_fn = f;
    g_pci_offset = o; g_pci_value = v; g_pci_size = s;
}
void *OsMapMmio(UCHAR bus, ULONG phys, ULONG len)
{
    (void)bus; (void)len;
    if (phys == POWER_BAR) { g_power_maps++; return g_power_bar; }
    if (phys == SIBLING_BAR) { g_sibling_maps++; return g_sibling_bar; }
    if (phys == GPIO_BASE) return g_gpio_mmio;
    if (g_p2sb_fixture && phys == 0xFDAF0000UL) {
        g_p2sb_maps++;
        return g_p2sb_hidden ? g_p2sb_community : NULL;
    }
    if (g_p2sb_fixture) return NULL;
    if (phys == GNVS_BASE) {
        g_gnvs_maps++;
        return g_gnvs;
    }
    if (phys == 0xFEDC1000UL) g_controller_maps++;
    if (g_nmaps < 8) g_maps[g_nmaps] = phys;
    g_nmaps++;
    return g_dw;
}
void OsUnmapMmio(void *va, ULONG len) { (void)va; (void)len; }
ULONG UsbPciRelocateBar(UCHAR b, UCHAR d, UCHAR f, ULONG o)
{
    (void)b; (void)d; (void)f; (void)o;
    return 0;
}
static ULONG g_hole = 0x80000000UL;
ULONG UsbPciHoleBottom(void) { return g_hole; }
int UsbFormat(char *Buf, int Size, const char *Fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, Fmt);
    r = _vsnprintf(Buf, Size, Fmt, ap);
    va_end(ap);
    return r;
}
void UsbLog(ULONG Level, const char *Fmt, ...)
{
    (void)Level;
    if (strstr(Fmt, "no unique namespace route")) g_unresolved++;
    if (strstr(Fmt, "namespace path too long")) g_path_overflow++;
    if (strstr(Fmt, "blocked by the I2C ownership policy")) g_blocked++;
}

/* ------------------------------------------------------------------ */
/* HID stubs and ACPI / GPIO access counters                             */
/* ------------------------------------------------------------------ */
/* Excluded pads can write markers to SystemIO. Eligible pads store only
   into a local. Equal-size terms keep the package boundary fixture fixed. */
#define CRS_REGION 0x70, 0x0A, 5, 'M', 'A', 'R', 'K'
#define CRS_PURE 0xA3, 0xA3, 0xA3, 0xA3, 0xA3, 0xA3, 0xA3
#define PORT_STORE(Value) 0x70, 0x0A, Value, 'M', 'A', 'R', 'K'
#define LOCAL_STORE(Value) 0x70, 0x0A, Value, 0x60, 0xA3, 0xA3, 0xA3
#define PAD_AML(Id, Port, CrsPrefix, Store) \
    0x5B, 0x82, 0x41, 0x0B, 'T', 'P', 'D', Id, \
    0x08, '_', 'H', 'I', 'D', 0x0D, 'P', 'N', 'P', '0', 'C', '5', '0', 0, \
    0x14, 0x46, 4, '_', 'C', 'R', 'S', 0, CrsPrefix, 0xA4, 0x11, 54, 0x0A, 51, \
    0x8E, 20, 0, 2, 0, 1, 2, 0, 0, 1, 6, 0, 0x80, 0x1A, 6, 0, 0x2C, 0, \
     'I', '2', 'C', '0', 0, \
    0x8C, 23, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 19, 0, 0, 21, 0, 7, 0, 'G', 'P', 'O', '0', 0, \
    0x79, 0, \
    0x5B, 0x80, 'P', 'O', 'R', 'T', 1, 0x0B, Port, 6, 1, \
    0x5B, 0x81, 11, 'P', 'O', 'R', 'T', 1, 'M', 'A', 'R', 'K', 8, \
    0x14, 16, '_', 'S', 'T', 'A', 0, Store(1), 0xA4, 0x0A, 15, \
    0x14, 16, '_', 'D', 'S', 'M', 4, Store(2), 0xA4, 0x0A, 0x20, \
    0x14, 13, '_', 'P', 'S', '0', 0, Store(3), \
    0x14, 13, '_', 'I', 'N', 'I', 0, Store(4)

#define CTRL_AML(Base) \
    0x5B, 0x82, 0x4E, 0x0D, 'I', '2', 'C', '0', \
    0x08, '_', 'H', 'I', 'D', 0x0D, 'A', 'M', 'D', '0', '0', '1', '0', 0, \
    0x08, '_', 'C', 'R', 'S', 0x11, 17, 0x0A, 14, \
    0x86, 9, 0, 1, 0, Base, 0xDC, 0xFE, 0, 0x10, 0, 0, 0x79, 0

static UCHAR g_aml[] = {
    'S', 'S', 'D', 'T', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0x10, 0x46, 0x0E, 'B', 'U', 'S', '0', CTRL_AML(0x20), PAD_AML('0', 0, CRS_REGION, PORT_STORE),
    0x10, 0x46, 0x0E, 'B', 'U', 'S', '1', CTRL_AML(0x30), PAD_AML('1', 1, CRS_PURE, LOCAL_STORE),
    0x5B, 0x82, 0x4C, 0x1B, 'P', 'C', 'I', '0',
    0x08, '_', 'H', 'I', 'D', 0x0D, 'P', 'N', 'P', '0', 'A', '0', '8', 0,
    0x5B, 0x82, 0x42, 0x0D, 'B', 'R', 'G', '0',
    0x08, '_', 'A', 'D', 'R', 0x0C, 0, 0, 2, 0,
    0x5B, 0x82, 0x40, 0x0C, 'I', '2', 'C', '0',
    0x08, '_', 'A', 'D', 'R', 0x0A, 1,
    PAD_AML('2', 1, CRS_PURE, LOCAL_STORE),
    0x5B, 0x82, 0x42, 0x0D, 'B', 'R', 'G', '1',
    0x08, '_', 'A', 'D', 'R', 0x0C, 0, 0, 4, 0,
    0x5B, 0x82, 0x40, 0x0C, 'I', '2', 'C', '0',
    0x08, '_', 'A', 'D', 'R', 0x0A, 1,
    PAD_AML('3', 0, CRS_REGION, PORT_STORE)
};
#undef CTRL_AML
#undef PAD_AML
#undef CRS_REGION
#undef CRS_PURE

#define ROUTE_HID 0x08, '_', 'H', 'I', 'D', 0x0D, 'P', 'N', 'P', '0', 'C', '5', '0', 0
#define ROUTE_BUF(Bus) \
    0x11, 0x1D, 0x0A, 0x1A, \
    0x8E, 0x15, 0, 2, 0, 1, 2, 0, 0, 1, 6, 0, 0x80, 0x1A, 6, 0, 0x2C, 0, \
    '\\', 'I', '2', 'C', Bus, 0, 0x79, 0

/* PAD0 is outside I2C0 and names it. BAD0 is under I2C0 but its
   _CRS writes to a field on I2C1 before returning a route to I2C1. */
static const UCHAR routes[] = {
    'S', 'S', 'D', 'T', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0x5B, 0x82, 0x4F, 4, 'I', '2', 'C', '0',
    0x5B, 0x82, 0x47, 4, 'B', 'A', 'D', '0', ROUTE_HID,
    0x14, 0x32, '_', 'C', 'R', 'S', 0,
    0x70, 0x0A, 0x77, 0x5C, 0x2E, 'I', '2', 'C', '1', 'M', 'A', 'R', 'K',
    0xA4, ROUTE_BUF('1'),
    0x5B, 0x82, 0x4F, 0x05, 'I', '2', 'C', '1',
    0x5B, 0x80, 'P', 'O', 'R', 'T', 1, 0x0B, 0, 6, 1,
    0x5B, 0x81, 11, 'P', 'O', 'R', 'T', 1, 'M', 'A', 'R', 'K', 8,
    0x5B, 0x82, 0x3F, 'O', 'W', 'N', '0', ROUTE_HID,
    0x14, 0x2B, '_', 'C', 'R', 'S', 0, 0x70, 'M', 'A', 'R', 'K', 0x60,
    0xA4, ROUTE_BUF('1'),
    0x5B, 0x82, 0x3C, 'P', 'A', 'D', '0', ROUTE_HID,
    0x14, 0x28, '_', 'C', 'R', 'S', 0, 0x70, ROUTE_BUF('0'), 0x60, 0xA4, 0x60,
    /* ROOT is at namespace root and its I2cSerialBus has no ResourceSource. */
    0x5B, 0x82, 0x30, 'R', 'O', 'O', 'T', ROUTE_HID,
    0x08, '_', 'C', 'R', 'S', 0x11, 0x17, 0x0A, 20,
    0x8E, 15, 0, 2, 0, 1, 2, 0, 0, 1, 6, 0, 0x80, 0x1A, 6, 0, 0x2D, 0, 0x79, 0,
    /* Reopen the controller behind BRG0. Its power method writes byte 0x40. */
    0x10, 53, 0x5C, 0x2F, 3, 'P', 'C', 'I', '0', 'B', 'R', 'G', '0', 'I', '2', 'C', '0',
    0x5B, 0x80, 'C', 'F', 'G', '0', 2, 0x0A, 0x40, 1,
    0x5B, 0x81, 11, 'C', 'F', 'G', '0', 1, 'C', 'F', 'G', 'B', 8,
    0x14, 13, '_', 'P', 'S', '0', 0, 0x70, 0x0A, 0x5A, 'C', 'F', 'G', 'B'
};
#undef ROUTE_HID
#undef ROUTE_BUF

static const UCHAR policyAml[] = {
    /* SSDT header */
    0x53, 0x53, 0x44, 0x54, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    /* Owned controller, GNVS and a two-byte region inside an unowned FCH page */
    0x5B, 0x82, 0x2A, 0x49, 0x32, 0x43, 0x30, 0x08, 0x5F, 0x48, 0x49, 0x44,
    0x0D, 0x41, 0x4D, 0x44, 0x30, 0x30, 0x31, 0x30, 0x00, 0x08, 0x5F, 0x43,
    0x52, 0x53, 0x11, 0x11, 0x0A, 0x0E, 0x86, 0x09, 0x00, 0x01, 0x00, 0x30,
    0xDC, 0xFE, 0x00, 0x10, 0x00, 0x00, 0x79, 0x00, 0x5B, 0x80, 0x47, 0x4E,
    0x56, 0x53, 0x00, 0x0C, 0x00, 0x00, 0x00, 0x0F, 0x0A, 0x03, 0x5B, 0x81,
    0x10, 0x47, 0x4E, 0x56, 0x53, 0x01, 0x4F, 0x53, 0x59, 0x53, 0x10, 0x54,
    0x50, 0x44, 0x4D, 0x08, 0x5B, 0x80, 0x49, 0x4F, 0x4D, 0x4D, 0x00, 0x0C,
    0x00, 0x20, 0xDC, 0xFE, 0x0A, 0x02, 0x5B, 0x81, 0x0B, 0x49, 0x4F, 0x4D,
    0x4D, 0x01, 0x43, 0x54, 0x52, 0x4C, 0x08,
    /* Unowned I2C9 has a Memory32Fixed resource of 0x2800 bytes. */
    0x5B, 0x82, 0x2A, 0x49, 0x32, 0x43, 0x39, 0x08, 0x5F, 0x48, 0x49, 0x44,
    0x0D, 0x41, 0x4D, 0x44, 0x30, 0x30, 0x31, 0x30, 0x00, 0x08, 0x5F, 0x43,
    0x52, 0x53, 0x11, 0x11, 0x0A, 0x0E, 0x86, 0x09, 0x00, 0x01, 0x00, 0x00,
    0x00, 0x92, 0x00, 0x28, 0x00, 0x00, 0x79, 0x00,
    /* TPD0._CRS selects among three routes using OSYS and TPDM */
    0x5B, 0x82, 0x4D, 0x08, 0x54, 0x50, 0x44, 0x30, 0x08, 0x5F, 0x48, 0x49,
    0x44, 0x0D, 0x50, 0x4E, 0x50, 0x30, 0x43, 0x35, 0x30, 0x00, 0x14, 0x48,
    0x07, 0x5F, 0x43, 0x52, 0x53, 0x00, 0xA0, 0x29, 0x95, 0x5C, 0x4F, 0x53,
    0x59, 0x53, 0x0B, 0xDC, 0x07, 0xA4, 0x11, 0x1D, 0x0A, 0x1A, 0x8E, 0x15,
    0x00, 0x02, 0x00, 0x01, 0x02, 0x00, 0x00, 0x01, 0x06, 0x00, 0x80, 0x1A,
    0x06, 0x00, 0x2E, 0x00, 0x5C, 0x49, 0x32, 0x43, 0x30, 0x00, 0x79, 0x00,
    0xA0, 0x27, 0x93, 0x5C, 0x54, 0x50, 0x44, 0x4D, 0x00, 0xA4, 0x11, 0x1D,
    0x0A, 0x1A, 0x8E, 0x15, 0x00, 0x02, 0x00, 0x01, 0x02, 0x00, 0x00, 0x01,
    0x06, 0x00, 0x80, 0x1A, 0x06, 0x00, 0x2F, 0x00, 0x5C, 0x49, 0x32, 0x43,
    0x30, 0x00, 0x79, 0x00, 0xA4, 0x11, 0x1D, 0x0A, 0x1A, 0x8E, 0x15, 0x00,
    0x02, 0x00, 0x01, 0x02, 0x00, 0x00, 0x01, 0x06, 0x00, 0x80, 0x1A, 0x06,
    0x00, 0x2C, 0x00, 0x5C, 0x49, 0x32, 0x43, 0x30, 0x00, 0x79, 0x00,
    /* STAB and DSMB read a field in the overlapping region */
    0x5B, 0x82, 0x44, 0x04, 0x53, 0x54, 0x41, 0x42, 0x08, 0x5F, 0x48, 0x49,
    0x44, 0x0D, 0x50, 0x4E, 0x50, 0x30, 0x43, 0x35, 0x30, 0x00, 0x08, 0x5F,
    0x43, 0x52, 0x53, 0x11, 0x1D, 0x0A, 0x1A, 0x8E, 0x15, 0x00, 0x02, 0x00,
    0x01, 0x02, 0x00, 0x00, 0x01, 0x06, 0x00, 0x80, 0x1A, 0x06, 0x00, 0x15,
    0x00, 0x5C, 0x49, 0x32, 0x43, 0x30, 0x00, 0x79, 0x00, 0x14, 0x0C, 0x5F,
    0x53, 0x54, 0x41, 0x00, 0xA4, 0x5C, 0x43, 0x54, 0x52, 0x4C, 0x5B, 0x82,
    0x44, 0x04, 0x44, 0x53, 0x4D, 0x42, 0x08, 0x5F, 0x48, 0x49, 0x44, 0x0D,
    0x50, 0x4E, 0x50, 0x30, 0x43, 0x35, 0x30, 0x00, 0x08, 0x5F, 0x43, 0x52,
    0x53, 0x11, 0x1D, 0x0A, 0x1A, 0x8E, 0x15, 0x00, 0x02, 0x00, 0x01, 0x02,
    0x00, 0x00, 0x01, 0x06, 0x00, 0x80, 0x1A, 0x06, 0x00, 0x2A, 0x00, 0x5C,
    0x49, 0x32, 0x43, 0x30, 0x00, 0x79, 0x00, 0x14, 0x0C, 0x5F, 0x44, 0x53,
    0x4D, 0x04, 0xA4, 0x5C, 0x43, 0x54, 0x52, 0x4C,
    /* WRIT._STA and INIT._INI write GNVS; POWR._PS0 reads the overlapping region. */
    0x5B, 0x82, 0x49, 0x04, 0x57, 0x52, 0x49, 0x54, 0x08, 0x5F, 0x48, 0x49,
    0x44, 0x0D, 0x50, 0x4E, 0x50, 0x30, 0x43, 0x35, 0x30, 0x00, 0x08, 0x5F,
    0x43, 0x52, 0x53, 0x11, 0x1D, 0x0A, 0x1A, 0x8E, 0x15, 0x00, 0x02, 0x00,
    0x01, 0x02, 0x00, 0x00, 0x01, 0x06, 0x00, 0x80, 0x1A, 0x06, 0x00, 0x10,
    0x00, 0x5C, 0x49, 0x32, 0x43, 0x30, 0x00, 0x79, 0x00, 0x14, 0x11, 0x5F,
    0x53, 0x54, 0x41, 0x00, 0x70, 0x0A, 0x77, 0x5C, 0x54, 0x50, 0x44, 0x4D,
    0xA4, 0x0A, 0x0F, 0x5B, 0x82, 0x46, 0x04, 0x49, 0x4E, 0x49, 0x54, 0x08,
    0x5F, 0x48, 0x49, 0x44, 0x0D, 0x50, 0x4E, 0x50, 0x30, 0x43, 0x35, 0x30,
    0x00, 0x08, 0x5F, 0x43, 0x52, 0x53, 0x11, 0x1D, 0x0A, 0x1A, 0x8E, 0x15,
    0x00, 0x02, 0x00, 0x01, 0x02, 0x00, 0x00, 0x01, 0x06, 0x00, 0x80, 0x1A,
    0x06, 0x00, 0x14, 0x00, 0x5C, 0x49, 0x32, 0x43, 0x30, 0x00, 0x79, 0x00,
    0x14, 0x0E, 0x5F, 0x49, 0x4E, 0x49, 0x00, 0x70, 0x0A, 0x77, 0x5C, 0x54,
    0x50, 0x44, 0x4D, 0x5B, 0x82, 0x44, 0x04, 0x50, 0x4F, 0x57, 0x52, 0x08,
    0x5F, 0x48, 0x49, 0x44, 0x0D, 0x50, 0x4E, 0x50, 0x30, 0x43, 0x35, 0x30,
    0x00, 0x08, 0x5F, 0x43, 0x52, 0x53, 0x11, 0x1D, 0x0A, 0x1A, 0x8E, 0x15,
    0x00, 0x02, 0x00, 0x01, 0x02, 0x00, 0x00, 0x01, 0x06, 0x00, 0x80, 0x1A,
    0x06, 0x00, 0x2D, 0x00, 0x5C, 0x49, 0x32, 0x43, 0x30, 0x00, 0x79, 0x00,
    0x14, 0x0C, 0x5F, 0x50, 0x53, 0x30, 0x00, 0xA4, 0x5C, 0x43, 0x54, 0x52,
    0x4C,
    /* A GPIO pad register, reached through SystemMemory, followed by Sleep. */
    0x5B, 0x82, 25, 'G', 'P', 'W', 'R',
    0x14, 0x13, '_', 'P', 'S', '0', 0,
    0x70, 0x0A, 0x66, 0x5C, 'P', 'A', 'D', 'V',
    0x5B, 0x22, 0x0B, 0xE8, 3,
    0x5B, 0x82, 22, 'D', 'L', 'A', 'Y',
    0x14, 0x10, '_', 'P', 'S', '0', 0,
    0x5B, 0x21, 0x0B, 0xD0, 7, 0x5B, 0x22, 0x0B, 0xE8, 3,
    /* Regions used by the filtered writes below. */
#define TEST_REGION(Reg, Space, B0, B1, B2, B3, Field) \
    0x5B, 0x80, Reg, Space, 0x0C, B0, B1, B2, B3, 1, \
    0x5B, 0x81, 11, Reg, 1, Field, 8,
#define TEST_WRITE(Method, Field) \
    0x14, 13, Method, 0, 0x70, 0x0A, 0x55, Field,
#define OWNREG 'B', 'A', 'R', '1'
#define OWNFLD 'P', 'S', 'A', 'T'
#define SIBREG 'S', 'B', 'A', 'R'
#define SIBFLD 'S', 'I', 'B', 'L'
#define ECREG  'E', 'C', 'R', 'G'
#define ECFLD  'E', 'C', 'F', 'L'
#define GSREG  'G', 'S', 'R', 'G'
#define GSFLD  'G', 'S', 'F', 'L'
#define IOREG  'I', 'O', 'R', 'G'
#define IOFLD  'I', 'O', 'F', 'L'
#define GPOREG 'G', 'P', 'I', 'O'
#define GPOFLD 'P', 'A', 'D', 'V'
#define ARGREG 'A', 'R', 'R', 'G'
#define ARGFLD 'A', 'R', 'F', 'L'
    TEST_REGION(OWNREG, 0, 0, 0x10, 0, 0x93, OWNFLD)
    TEST_REGION(SIBREG, 0, 0, 0x10, 0, 0x94, SIBFLD)
    TEST_REGION(ECREG, 3, 0, 0, 0, 0, ECFLD)
    TEST_REGION(GSREG, 9, 0, 0, 0, 0, GSFLD)
    TEST_REGION(IOREG, 1, 0, 6, 0, 0, IOFLD)
    TEST_REGION(GPOREG, 0, 0, 0, 0, 0x95, GPOFLD)
#define OWNMTH '_', 'P', 'S', '0'
#define DSMMTH '_', 'D', 'S', 'M'
#define CRSMTH '_', 'C', 'R', 'S'
#define SIBMTH 'W', 'S', 'I', 'B'
#define ECMTH  'W', 'E', 'C', '_'
#define GSMTH  'W', 'G', 'S', '_'
#define IOMTH  'W', 'I', 'O', '_'
    0x5B, 0x82, 19, 'P', 'W', 'R', '0', TEST_WRITE(OWNMTH, OWNFLD)
    TEST_WRITE(SIBMTH, SIBFLD)
    TEST_WRITE(ECMTH, ECFLD)
    TEST_WRITE(GSMTH, GSFLD)
    TEST_WRITE(IOMTH, IOFLD)
    0x5B, 0x82, 33, 'Q', 'U', 'R', 'Y',
    TEST_WRITE(DSMMTH, OWNFLD)
    TEST_WRITE(CRSMTH, OWNFLD)
    /* A region base that needs a method argument is unsupported by the resolver. */
    0x5B, 0x80, ARGREG, 0, 0x68, 1,
    0x5B, 0x81, 11, ARGREG, 1, ARGFLD, 8,
    0x5B, 0x82, 19, 'W', 'A', 'R', 'G', TEST_WRITE(OWNMTH, ARGFLD)
    /* Identical _STA methods read EC and SystemIO fields, respectively. */
#define TEST_STA_PAD(Device, Addr, Field) \
    0x5B, 0x82, 0x44, 0x04, Device, \
    0x08, '_', 'H', 'I', 'D', 0x0D, 'P', 'N', 'P', '0', 'C', '5', '0', 0, \
    0x08, '_', 'C', 'R', 'S', 0x11, 0x1D, 0x0A, 0x1A, \
    0x8E, 0x15, 0, 2, 0, 1, 2, 0, 0, 1, 6, 0, 0x80, 0x1A, 6, 0, \
    Addr, 0, 0x5C, 'I', '2', 'C', '0', 0, 0x79, 0, \
    0x14, 12, '_', 'S', 'T', 'A', 0, 0xA4, 0x5C, Field,
#define EC_PAD 'E', 'C', 'P', 'D'
#define IO_PAD 'I', 'O', 'P', 'D'
    TEST_STA_PAD(EC_PAD, 0x24, ECFLD)
    TEST_STA_PAD(IO_PAD, 0x38, IOFLD)
#undef EC_PAD
#undef IO_PAD
#undef TEST_STA_PAD
#undef OWNMTH
#undef DSMMTH
#undef CRSMTH
#undef SIBMTH
#undef ECMTH
#undef GSMTH
#undef IOMTH
#undef OWNREG
#undef OWNFLD
#undef SIBREG
#undef SIBFLD
#undef ECREG
#undef ECFLD
#undef GSREG
#undef GSFLD
#undef IOREG
#undef IOFLD
#undef GPOREG
#undef GPOFLD
#undef ARGREG
#undef ARGFLD
#undef TEST_REGION
#undef TEST_WRITE
};

static ACPI_TABLE g_table, g_routes;
static int g_acpi;
int AcpiInit(void) { return g_acpi; }
#ifdef PLAT_NT_ACPI_IDENTITY
void AcpiIdentityInit(void) {}
ULONG AcpiTableFlags;
#endif
const ACPI_TABLE *AcpiTable(int i)
{
    if (i == 1 && g_duplicate_route != NULL) {
        g_route_override = g_duplicate_route;
        return &g_table;
    }
    if (i == 1 && g_routes.Va != NULL) return &g_routes;
    return i == 0 ? &g_table : NULL;
}

UCHAR OsIn8(ULONG port)
{
    if (port < 0x600 || port > 0x601) return 0;
    g_region_reads++;
    return (UCHAR)g_region[port - 0x600];
}
USHORT OsIn16(ULONG port) { return OsIn8(port); }
ULONG OsIn32(ULONG port) { return OsIn8(port); }
void OsOut8(ULONG port, UCHAR value)
{
    if (port >= 0x600 && port <= 0x601) {
        g_region[port - 0x600] = value;
        g_methods++;
        if (port == 0x600) g_excluded_methods++;
        if (value == 2) g_dsm_writes[port - 0x600]++;
    }
}
void OsOut16(ULONG port, USHORT value) { OsOut8(port, (UCHAR)value); }
void OsOut32(ULONG port, ULONG value) { OsOut8(port, (UCHAR)value); }
void GpioCloseAll(void)
{
    CloseRealGpio();
    if (g_legacy_opcode != NULL && *g_legacy_opcode == 0xFE) g_legacy_closed++;
}
BOOLEAN TestGpioResolvePin(const char *c, ULONG p, GPIO_PIN *g)
{
    return g_p2sb_fixture ? GpioResolvePin(c, p, g) : TRUE;
}
void TestGpioSet(GPIO_PIN *g, BOOLEAN h) { (void)g; g_last_gpio = h; g_gpio++; }
int TestGpioGet(GPIO_PIN *g) { (void)g; return -1; }

/* ------------------------------------------------------------------ */
/* checks                                                               */
/* ------------------------------------------------------------------ */
static int fails, checks;
static void chk(int c, const char *what)
{
    checks++;
    if (!c) fails++;
    printf("%s %s\n", c ? "ok  " : "FAIL", what);
}

static int CountCtrls(void)
{
    UCHAR kind; char n[64], d[128]; int i, c = 0;
    for (i = 0; I2cHidInfo(i, &kind, n, sizeof(n), d, sizeof(d)); i++)
        if (kind == 1) c++;
    return c;
}

/* Expected byte boundaries of the two scopes and all their Device objects,
   measured from the fixture bytes, independent of the encoded lengths. */
static BOOLEAN CheckAmlBoundaries(void)
{
    static const struct {
        ULONG Start, End;
        UCHAR Op;
        const char *Name;
    } objects[] = {
        {36, 267, 0x10, "BUS0"}, {43, 267, 0x82, "I2C0"}, {88, 267, 0x82, "TPD0"},
        {267, 498, 0x10, "BUS1"}, {274, 498, 0x82, "I2C0"}, {319, 498, 0x82, "TPD1"},
        {498, sizeof(g_aml), 0x82, "PCI0"}, {520, 732, 0x82, "BRG0"},
        {538, 732, 0x82, "I2C0"}, {553, 732, 0x82, "TPD2"},
        {732, sizeof(g_aml), 0x82, "BRG1"}, {750, sizeof(g_aml), 0x82, "I2C0"},
        {765, sizeof(g_aml), 0x82, "TPD3"}
    };
    ULONG i;
    for (i = 0; i < sizeof(objects) / sizeof(objects[0]); i++) {
        ULONG pos = objects[i].Start;
        ULONG hdr = 0, len;
        if (pos + 2 >= sizeof(g_aml)) return FALSE;
        if (objects[i].Op == 0x82 && g_aml[pos++] != 0x5B) return FALSE;
        if (g_aml[pos++] != objects[i].Op) return FALSE;
        len = PkgLen(g_aml + pos, sizeof(g_aml) - pos, &hdr);
        if (!len || pos + len != objects[i].End || hdr + 4 > len ||
            memcmp(g_aml + pos + hdr, objects[i].Name, 4) != 0) return FALSE;
    }
    return TRUE;
}

static BOOLEAN UnrestrictedCrs(const char *path, AML_CRS *crs)
{
    AML_VAL out;
    int result = AmlEvalMethod(path, "_CRS", NULL, 0, &out);

    if (result == AML_OK) AmlParseCrs(&out, crs);
    AmlFree(&out);
    return (BOOLEAN)(result == AML_OK);
}

#include "ctrlcrs.inc"
static void Nvs(ULONG enabled, ULONG base, ULONG second)
{
    memset(g_gnvs, 0, sizeof(g_gnvs));
    memcpy(g_gnvs, &enabled, 4);
    memcpy(g_gnvs + 4, &base, 4);
    memcpy(g_gnvs + 8, &second, 4);
}

/* One start with a table: the controllers found, which are freed by the next. */
static int StartWith(UCHAR *table, ULONG size)
{
    AmlShutdown();
    while (NCtrl) OsFree(Ctrls[--NCtrl]);
    NCand = 0;
    OwnedRead = 0;
    g_table.Va = table;
    g_table.Len = size;
    g_table.Sig = ACPI_SIG('S', 'S', 'D', 'T');
    memset(g_dw, 0, sizeof(g_dw));
    memset(&AcpiRanges, 0, sizeof(AcpiRanges));      /* as I2cControllerInit */
    NForbid = 0;
    g_nmaps = g_pci_writes = 0;
    AcpiScan();
    EvaluatedControllers();
    return NCtrl;
}

/* Controllers whose address the firmware keeps in NVS. */
static void TestEvaluatedControllers(void)
{
    ACPI_TABLE saved = g_table, routes = g_routes;
    UCHAR literal[sizeof(CrsSunrise)];
    static const ULONG wrong[] = {0, 0x0FFFF000UL, 0x91000800UL, 0xFFFFFFFFUL};
    ULONG i;
    int owned;

    g_routes.Va = NULL;
    for (owned = 0; owned < 2; owned++) {
        g_count = owned ? 1 : 0xFFFFFFFFUL;
        g_owned[0] = 0x91000000UL;
        Nvs(1, 0x91000000UL, 0x91001000UL);
        chk(StartWith(CrsBayTrail, sizeof(CrsBayTrail)) == 1 && Ctrls[0]->Phys == 0x91000000UL &&
            Ctrls[0]->Kind == 1 && Ctrls[0]->ClkMhz == 133 && g_dw[0x804 / 4] == 3 &&
            !strcmp(Ctrls[0]->AcpiName, "I2C1"), "evaluated _CRS: a Bay Trail controller is found");
        chk(NCand == 1 && Cands[0].Addr == 0x2C && CandidateController(Ctrls[0], Cands[0].Ctrl, Cands[0].CtrlPath),
            "evaluated _CRS: its HID device belongs to it");
        chk(StartWith(CrsHaswell, sizeof(CrsHaswell)) == 1 && Ctrls[0]->Phys == 0x91000000UL &&
            Ctrls[0]->Kind == 2 && g_dw[0x804 / 4] == 3 && NCand == 1,
            "evaluated _CRS: a Haswell controller named by _CID is found, its length from _CRS");
        chk(StartWith(CrsSunrise, sizeof(CrsSunrise)) == 1 && Ctrls[0]->Kind == 3 && g_dw[0x204 / 4] == 7 &&
            g_dw[0x804 / 4] == 0 && NCand == 1, "evaluated _CRS: a Sunrise Point controller is found");
        chk(g_nmaps == 1 && g_maps[0] == 0x91000000UL && g_pci_writes == 0,
            "evaluated _CRS: only the controller's own page is mapped");
        chk(StartWith(CrsPorts, sizeof(CrsPorts)) == 0 && g_nmaps == 0,
            "evaluated _CRS: a method that asks a port finds no controller");
        chk(StartWith(CrsEndless, sizeof(CrsEndless)) == 0 && g_nmaps == 0,
            "evaluated _CRS: a method without an end finds no controller");
        for (i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
            Nvs(1, wrong[i], 0);
            g_owned[0] = wrong[i];
            chk(StartWith(CrsBayTrail, sizeof(CrsBayTrail)) == 0 && g_nmaps == 0,
                "evaluated _CRS: an address that cannot be one is not mapped");
        }
        g_owned[0] = 0x91000000UL;
        Nvs(1, 0x91000000UL, 0);
        g_hole = 0xA0000000UL;
        chk(StartWith(CrsBayTrail, sizeof(CrsBayTrail)) == 0 && g_nmaps == 0,
            "evaluated _CRS: an address in memory is not mapped");
        g_hole = 0x80000000UL;
        g_foreign = 1;
        chk(StartWith(CrsSunrise, sizeof(CrsSunrise)) == 0 && g_nmaps == 1 && g_dw[0x204 / 4] == 0,
            "evaluated _CRS: a page that is no controller is not written to");
        g_foreign = 0;
        RememberRange(&PciRanges, 0x91000000UL, 0x1000, 0xA8, NULL);
        chk(StartWith(CrsBayTrail, sizeof(CrsBayTrail)) == 0 && g_nmaps == 0,
            "evaluated _CRS: the BAR of a PCI controller is not taken");
        I2cPciInventoryBegin();
        Nvs(0, 0x91000000UL, 0);
        chk(StartWith(CrsBayTrail, sizeof(CrsBayTrail)) == 0 && g_nmaps == 0,
            "evaluated _CRS: a controller that is switched off is left alone");
        /* an address in the bytes wins, and the firmware's memory is not asked */
        memcpy(literal, CrsSunrise, sizeof(literal));
        for (i = 36; literal[i] != 0x86 || literal[i + 1] != 9 || literal[i + 2]; i++) {}
        literal[i + 6] = 0; literal[i + 7] = 0x92;
        g_owned[0] = 0x92000000UL;
        Nvs(1, 0x91000000UL, 0);
        chk(StartWith(literal, sizeof(literal)) == 1 && Ctrls[0]->Phys == 0x92000000UL && g_nmaps == 1,
            "literal _CRS: the address in the bytes is used as before");
    }
    {
        /* a window of 8 KB with an address in it that is taken or not ours to touch */
        static UCHAR window[] = {0x86, 9, 0, 1, 0, 0, 0, 0x91, 0, 0x20, 0, 0, 0x79, 0};
        AML_VAL value;
        ULONG base = 0, length = 0;

        memset(&value, 0, sizeof(value));
        value.Kind = AMLV_BUF;
        value.Buf = window;
        value.Len = sizeof(window);
        memset(&AcpiRanges, 0, sizeof(AcpiRanges));
        chk(EvaluatedWindow(&value, &base, &length) && base == 0x91000000UL && length == 0x2000,
            "evaluated window: 8 KB are taken");
        NForbid = 1;
        Forbid[0] = 0x91001000UL;
        chk(!EvaluatedWindow(&value, &base, &length), "evaluated window: a shared controller in its second page");
        memcpy(window + 4, "\x00\xE0\xFF\xFF", 4);     /* ends at 4 GB */
        Forbid[0] = 0xFFFFF000UL;
        chk(!EvaluatedWindow(&value, &base, &length), "evaluated window: the same where it ends at 4 GB");
        NForbid = 0;
        chk(EvaluatedWindow(&value, &base, &length) && base == 0xFFFFE000UL, "evaluated window: it may end there");
    }
    g_count = 1;
    g_owned[0] = 0x92000000UL;
    Nvs(1, 0x91000000UL, 0);
    chk(StartWith(CrsSunrise, sizeof(CrsSunrise)) == 0 && g_nmaps == 0,
        "evaluated _CRS: a controller that is not owned is not mapped");
    AmlShutdown();
    while (NCtrl) OsFree(Ctrls[--NCtrl]);
    NCand = 0;
    memset(g_gnvs, 0, sizeof(g_gnvs));
    memset(g_dw, 0, sizeof(g_dw));
    g_count = 0xFFFFFFFFUL;
    memset(g_owned, 0, sizeof(g_owned));
    OwnedRead = 0;
    g_table = saved;
    g_routes = routes;
}

static void TestResourceSources(void)
{
    ACPI_TABLE saved = g_table;
    UCHAR bad[sizeof(g_aml)];
    ULONG i, found = 0, first = 0;
    int good;

    AmlShutdown();
    NCand = NCtrl = 0;
    AddCtrl(0xFEDC3000UL, (UCHAR *)g_dw, "");
    strcpy(Ctrls[0]->ControllerPath, "I2C0");
    g_count = 1;
    g_owned[0] = 0xFEDC3000UL;
    OwnedRead = 0;
    /* Seed the candidate built by the raw resource scan before AML evaluation. */
    AddCand(0x2D, 0, "I2C0", "I2C0", "I2C0.BAD0", "PNP0C50", NULL, 0);
    g_region[0] = 0;
    AmlScan(FALSE);
    chk(g_region[0] == 0, "guarded _CRS: an owned parent cannot write to an unowned controller's region");
    {
        AML_CRS crs;
        memset(&crs, 0, sizeof(crs));
        chk(UnrestrictedCrs("I2C0.BAD0", &crs) && crs.NI2c == 1 && g_region[0] == 0x77,
            "cross-controller fixture: unguarded evaluation would touch the unowned region");
    }
    chk(NCand == 1 && !strcmp(Cands[0].Path, "PAD0") &&
        !strcmp(Cands[0].CtrlPath, "I2C0"),
        "source ownership: allow the external HID and reject the owned controller's child");
    {
        AML_CRS crs;
        int reads = g_region_reads;

        strcpy(Ctrls[0]->ControllerPath, "I2C1");
        AddCand(0x2C, 0, "I2C1", "I2C1", "I2C1.OWN0", "PNP0C50", NULL, 0);
        AmlDevCb("I2C1.OWN0", "PNP0C50", "", NULL);
        chk(NCand == 1 && g_region_reads == reads,
            "guarded _CRS: even an owned parent's own region is unreadable during discovery");
        memset(&crs, 0, sizeof(crs));
        chk(UnrestrictedCrs("I2C1.OWN0", &crs) && crs.NI2c == 1 && g_region_reads == reads + 1,
            "own-region fixture: unrestricted evaluation reads the parent controller's field");
    }
    {
        AML_CRS crs;
        memset(&crs, 0, sizeof(crs));
        chk(AmlStaticCrs("ROOT", &crs) && crs.NI2c == 1 && !crs.I2c[0].BadSource &&
            !crs.I2c[0].Ctrl[0], "root HID fixture has a valid source-less resource");
        g_count = 0xFFFFFFFFUL;
        OwnedRead = 0;
        AddCand(0x2D, 0, "", "", "ROOT", "PNP0C50", NULL, 0);
        chk(NCand == 2, "root HID fixture has a raw candidate to remove");
        AmlDevCb("ROOT", "PNP0C50", "", NULL);
        chk(NCand == 1 && strcmp(Cands[0].Path, "PAD0") == 0,
            "source-less root HID raw candidate is removed even without an ownership list");
    }
    AmlShutdown();

    memcpy(bad, g_aml, sizeof(bad));
    for (i = 36; i + 18 < sizeof(bad); i++) {
        if (bad[i] == 0x8E && bad[i+1] == 20 && bad[i+10] == 6) {
            if (!found) first = i;
            found++;
        }
    }
    chk(found == 4, "raw sources: locate the I2C descriptors in the fixture");
    if (!first) return;
    g_table = saved;
    g_routes.Va = NULL;
    g_table.Va = bad;
    bad[first + 16] = 0x2D;
    g_count = 0xFFFFFFFFUL;
    OwnedRead = 0;
    NCand = 0;
    AcpiScan();
    good = NCand;
    chk(good > 0, "raw sources: the valid descriptors produce candidates");
    bad[first + 10] = 64;
    NCand = 0;
    AcpiScan();
    chk(NCand == good - 1, "raw sources: resource source beyond the descriptor is rejected");
    bad[first + 10] = 6;
    bad[first + 18] = 0;
    NCand = 0;
    AcpiScan();
    chk(NCand == good - 1, "raw sources: an immediately terminated resource source is rejected");
    AmlShutdown();

    /* This unsupported opcode prevents method evaluation, but a legacy
       raw scan can still read the embedded address on the first bus. */
    /* The namespace caches pointers into the table. Both init and shutdown
       are synchronous in this fixture, so use the original table storage. */
    g_table = saved;
    g_aml[first + 16] = 0x2D;
    g_aml[first - 12] = 0xFE;            /* unsupported opcode instead of Store */
    while (NCtrl != 0) OsFree(Ctrls[--NCtrl]);
    NCand = 0;
    g_inactive_probes = g_answers = 0;
    g_count = 0xFFFFFFFFUL;
    OwnedRead = 0;
    I2cHidInit();
    chk(!FilterAddresses(), "legacy _CRS fixture runs with ownership filtering off");
    {
        AML_CRS crs;
        int k;
        memset(&crs, 0, sizeof(crs));
        for (k = 0; k < NCand; k++) {
            if (!Cands[k].FromAml && Cands[k].Addr == 0x2D &&
                !strcmp(Cands[k].Path, "BUS0.I2C0.TPD0")) break;
        }
        chk(AmlHasObject("BUS0.I2C0.TPD0", "_CRS") && !UnrestrictedCrs("BUS0.I2C0.TPD0", &crs),
            "legacy _CRS fixture has an unreadable method");
        chk(k < NCand, "unfiltered _CRS: an unreadable method leaves the raw address available");
        chk(g_inactive_probes != 0, "unfiltered _CRS: the retained raw address is probed");
    }
    g_legacy_opcode = &g_aml[first - 12];
    I2cHidShutdown();
    g_legacy_opcode = NULL;
    chk(g_legacy_closed == 1, "legacy _CRS fixture shuts down before restoring the method bytes");
    g_aml[first - 12] = 0x70;
    g_aml[first + 16] = 0x2C;
    while (NCtrl != 0) OsFree(Ctrls[--NCtrl]);
    NCand = 0;
}


static void TestMethodPolicy(void)
{
    ACPI_TABLE saved = g_table, savedRoutes = g_routes;
    DW_CTRL *c;
    TEST_I2C_CLIENT *h;
    I2C_TARGET *wake = NULL;
    I2C_TARGET_INFO wakeInfo;
    int blocked, maps, i;
    const I2C_CAND *pad = NULL;

    AmlShutdown();
    NCand = NCtrl = 0;
    I2cPciInventoryBegin();
    g_count = 1;
    g_owned[0] = 0xFEDC3000UL;
    OwnedRead = FALSE;
    g_amd = 1;
    g_routes.Va = NULL;
    g_table.Va = policyAml;
    g_table.Len = sizeof(policyAml);
    g_gnvs[0] = 0xDD; g_gnvs[1] = 0x07; g_gnvs[2] = 1;
    blocked = g_blocked;
    maps = g_gnvs_maps;
    AcpiScan();
    chk(!I2cAllowAmlMemory(NULL, 0x920027FFUL, 1) && I2cAllowAmlMemory(NULL, 0x92002800UL, 1),
        "ACPI scan records the full unowned Memory32Fixed controller extent");
    AmdFixed();                       /* record the unowned FEDC2000 page */
    AmlScan(FALSE);
    for (i = 0; i < NCand; i++) {
        if (!strcmp(Cands[i].Path, "TPD0")) pad = &Cands[i];
    }
    chk(pad != NULL && pad->FromAml && pad->Addr == 0x2C && g_gnvs_maps > maps,
        "filtered discovery: TPD0._CRS reads OSYS and TPDM and keeps the selected address");
    chk(NCtrl == 1 && NCand == 8 && g_controller_maps == 0 && g_blocked == blocked + 3,
        "filtered discovery: a refused _STA or _DSM reads no unowned MMIO and keeps the HID");
    chk(g_gnvs[2] == 1, "filtered discovery: a write in _STA or _INI does not reach GNVS");

    if (NCtrl == 1) {
        c = Ctrls[0];
        Bus = &I2cControllerBus;
        BusRunning = BusAwake = c->Ready = TRUE;
        g_gnvs[2] = 1;
        blocked = g_blocked;
        g_answers = 1;
        for (i = 0; i < NCand; i++) {
            if (!strcmp(Cands[i].Path, "INIT") || !strcmp(Cands[i].Path, "POWR")) {
                int pulses = g_gpio;
                ULONG presenceStart;
                Cands[i].HasRst = TRUE;
                strcpy(Cands[i].RstCtrl, "GPO0");
                {
                    I2C_TARGET *target;
                    I2C_TARGET_INFO info;
                    int started = Bus->Open(0, i, 0, &target, &info);

                    if (!strcmp(Cands[i].Path, "POWR") &&
                        Bus->Open(0, i, 0, &wake, &wakeInfo) == I2C_OK)
                        Bus->Attached(wake);
                    if (started == I2C_OK) started = PowerUp(target, TRUE, &presenceStart);
                    if (!strcmp(Cands[i].Path, "INIT")) {
                        chk(started == I2C_OK && target->RstReady && g_gpio == pulses + 2 &&
                            !g_last_gpio, "filtered setup: a set reset line is pulsed once");
                    } else {
                        chk(started == I2C_OK && g_gpio == pulses + 2 && !g_last_gpio,
                            "filtered setup: a refused _PS0 leaves the HID as the firmware left it");
                    }
                    if (target != NULL) Bus->Close(target);
                }
            }
        }
        chk(g_blocked == blocked + 1 && g_controller_maps == 0 && g_gnvs[2] == 1,
            "filtered setup: _INI does not write GNVS and the unowned _PS0 read stays blocked");
        chk(wake != NULL && wakeInfo.Address == 0x2D && BusReferences == 1,
            "filtered wake: the retained device was opened through the bus");
        if (wake == NULL) return;
        h = (TEST_I2C_CLIENT *)OsAlloc(sizeof(*h));
        h->Target = wake;
        h->Addr = wakeInfo.Address;
        Clients[ClientCount++] = h;              /* the input has already been suspended */
        g_inactive_probes = 0;
        I2cHidResume();
        chk(!c->Gone && g_blocked == blocked + 2 && g_controller_maps == 0,
            "filtered wake: a refused device _PS0 does not remove the retained HID by itself");
        while (ClientCount) CloseClient(Clients[--ClientCount]);
        ActiveClients = 0;
        {
            int reads = g_region_reads;
            c->Gone = FALSE;
            c->WakeRetries = 0;
            c->WakePath[0] = 0;
            g_acpi = g_fake_pad = 1;
            g_pad_addr = 0x24;
            I2cHidInit();
            chk(ClientCount == 1 && ActiveClients == 1 && !strcmp(Clients[0]->Target->Candidate->Path, "ECPD"),
                "filtered discovery: an EC read in _STA keeps and attaches the HID");
            I2cHidSuspend();
            while (ClientCount) CloseClient(Clients[--ClientCount]);

            g_pad_addr = 0x38;
            I2cHidInit();
            chk(ClientCount == 1 && ActiveClients == 1 && g_region_reads == reads,
                "filtered discovery: a SystemIO read in _STA is refused and keeps the HID");
            I2cHidSuspend();
            while (ClientCount) CloseClient(Clients[--ClientCount]);
            g_acpi = g_fake_pad = 0;
        }
        OsFree(c);
        NCtrl = 0;
    }
    AmlShutdown();
    g_answers = 0;
    g_table = saved;
    g_routes = savedRoutes;
}

static void TestOwnedPower(void)
{
    static const char *const denied[] = { "WSIB", "WIO_" };
    static const char *const unsupported[] = { "WEC_", "WGS_" };
    DW_CTRL *ctrl;
    AML_VAL out;
    int i, writes, result;
    ACPI_TABLE saved = g_table;

    AmlShutdown();
    g_table.Va = policyAml;
    g_table.Len = sizeof(policyAml);
    g_amd = 0;
    g_acpi = 0;
    g_pci_fixture = 1;
    g_fake_pad = g_answers = 1;
    g_pad_addr = 0x2C;
    ctrl = AddCtrl(0x93000000UL, (UCHAR *)g_dw, "owned PCI controller");
    ctrl->Pci = TRUE;
    ctrl->Bus = 3;
    ctrl->Fn = 1;
    ctrl->TxDepth = ctrl->RxDepth = 16;
    strcpy(ctrl->ControllerPath, "PWR0");

    /* The PCI scan records the sibling even though it never probes it.
       Neither this function nor its BAR has an ACPI resource or route. */
    NCand = 0;
    writes = g_pci_writes;
    for (i = 0; i < 2; i++) {
        I2cPciInventoryBegin();
        I2cPciRemember(3, 0, 1);
        I2cPciRemember(3, 1, 0);
        I2cHidInit();
        result = EvalHidMethod(ctrl, "", "SIBL", NULL, 0, &out);
        AmlFree(&out);
        chk(result == AML_BLOCKED && g_sibling_maps == 0 && g_pci_writes == writes && NCtrl == 1,
            i == 0 ? "PCI inventory: unprobed sibling BAR is guarded" :
                     "PCI inventory: unprobed sibling BAR is still guarded after rescan");
    }

    g_moved_bar = POWER_BAR + 0x2000;
    I2cPciRemember(3, 0, 1);
    chk(I2cAllowAmlMemory(NULL, POWER_BAR, 1) &&
        !I2cAllowAmlMemory(NULL, g_moved_bar, 1) &&
        !I2cAllowAmlMemory(NULL, SIBLING_BAR, 1),
        "PCI inventory: refreshing a function replaces its previous BAR and preserves siblings");
    g_moved_bar = 0;
    I2cPciRemember(3, 0, 1);

    for (i = 0; i < sizeof(denied) / sizeof(denied[0]); i++) {
        result = EvalHidMethod(ctrl, "", denied[i], NULL, 0, &out);
        AmlFree(&out);
        chk(result == AML_BLOCKED && g_sibling_maps == 0 && g_methods == 0,
            denied[i]);
    }
    for (i = 0; i < sizeof(unsupported) / sizeof(unsupported[0]); i++) {
        result = EvalHidMethod(ctrl, "", unsupported[i], NULL, 0, &out);
        AmlFree(&out);
        chk(result == AML_FAIL && g_methods == 0, unsupported[i]);
    }
    result = EvalHidMethod(ctrl, "QURY", "_DSM", NULL, 0, &out);
    AmlFree(&out);
    chk(result == AML_OK && (g_power_bar[0] & 0xFF) != 0x55,
        "a write in _DSM does not reach the controller BAR");
    result = EvalHidMethod(ctrl, "QURY", "_CRS", NULL, 0, &out);
    AmlFree(&out);
    chk(result == AML_OK && (g_power_bar[0] & 0xFF) != 0x55,
        "a write in _CRS does not reach the controller BAR");
    result = EvalHidMethod(ctrl, "WARG", "_PS0", NULL, 0, &out);
    AmlFree(&out);
    chk(result == AML_FAIL, "an unresolvable region operand is an ordinary AML failure");

    for (i = 0; i < 2; i++) {
        I2C_CAND *cd = &Cands[0];

        memset(cd, 0, sizeof(*cd));
        cd->FromAml = 1;
        cd->Addr = g_pad_addr;
        strcpy(cd->CtrlPath, "PWR0");
        strcpy(cd->Path, i == 0 ? "GPWR" : "DLAY");
        NCand = 1;
        g_long_stalls = g_long_sleeps = 0;
        g_power_bar[0] = 0;
        g_gpio_mmio[0] = 0;
        I2cHidInit();
        chk(ClientCount == 1 && ActiveClients == 1 && (g_power_bar[0] & 0xFF) == 0x55,
            "controller _PS0 writes its own BAR1 and the HID attaches");
        if (i == 0) {
            chk(ClientCount == 1 && !g_gpio_mmio[0] && !g_long_sleeps,
                "HID _PS0 that writes to memory of nobody it names does not run");
        } else {
            chk(ClientCount == 1 && g_long_stalls == 1000 && g_long_sleeps == 200,
                "delay-only HID _PS0 attaches with both delays capped");
        }
        I2cHidSuspend();
        while (ClientCount != 0) CloseClient(Clients[--ClientCount]);
    }
    NCand = 0;
    OsFree(Ctrls[--NCtrl]);
    g_fake_pad = g_pci_fixture = g_answers = 0;
    AmlShutdown();
    g_table = saved;
}

static BOOLEAN ClaimP2sb(ULONG base, ULONG length)
{
    if (base == 0xFD000000UL && length == 0x01000000UL && g_p2sb_hidden) {
        g_p2sb_claims++;
        g_p2sb_claimed = g_p2sb_allow;
        return g_p2sb_claimed;
    }
    return (BOOLEAN)(g_p2sb_claimed && g_p2sb_hidden &&
                     base >= 0xFD000000UL && base <= 0xFDFF0000UL && length == 0x10000);
}

/* Model the NT 3.1 configuration port path, which writes a hidden slot.
   The NT 3.5-4.0 HAL path needs a separate guest check. */
static void TestHiddenP2sb(void)
{
    static const UCHAR aml[] = {
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0x5B, 0x82, 0x13, 'G', 'P', 'I', '0',
        0x08, '_', 'H', 'I', 'D', 0x0D, 'I', 'N', 'T', '3', '4', '4', 'B', 0
    };
    GPIO_PIN pin;
    DW_CTRL ctrl;
    I2C_TARGET target;
    I2C_CAND candidate;
    TEST_I2C_CLIENT hid;

    g_table.Va = aml;
    g_table.Len = sizeof(aml);
    g_routes.Va = NULL;
    AmlInit();
    g_p2sb_fixture = g_p2sb_hidden = TRUE;
    g_p2sb_bar = 0xFD000000UL;
    g_p2sb_community[0x0C / 4] = 0x100;
    g_p2sb_community[0x100 / 4] = 2;
    GpioSetClaim(ClaimP2sb);

    memset(&ctrl, 0, sizeof(ctrl));
    memset(&target, 0, sizeof(target));
    memset(&candidate, 0, sizeof(candidate));
    memset(&hid, 0, sizeof(hid));
    strcpy(candidate.IntCtrl, "GPI0");
    candidate.HasInt = TRUE;
    target.Ctrl = &ctrl;
    target.Candidate = &candidate;
    target.Addr = 0x2C;
    ctrl.Regs = (UCHAR *)g_dw;
    ctrl.RxDepth = ctrl.TxDepth = 16;
    BusRunning = BusAwake = ctrl.Ready = TRUE;
    ResolveLines(&ctrl, &candidate, &target);
    chk(!target.IntReady,
        "a refused P2SB claim leaves the HID interrupt line unavailable");
    hid.Target = &target;
    hid.Active = TRUE;
    Bus = &I2cControllerBus;
    Clients[0] = &hid;
    ClientCount = ActiveClients = 1;
    I2cHidService();
    chk(ctrl.Busy && ctrl.Owner == &target && UsbPollWantMs == 2,
        "the HID worker starts a polling read without the interrupt line");
    ClientCount = ActiveClients = 0;
    chk(g_p2sb_claims == 1 && g_p2sb_hidden && g_p2sb_changes == 0 && g_p2sb_maps == 0,
        "a refused claim leaves P2SB hidden and unmapped");

    g_p2sb_allow = TRUE;
    chk(GpioResolvePin("GPI0", 0, &pin) && GpioGet(&pin) == 1,
        "a hidden P2SB without SBRG supplies a GPIO community after the claim");
    chk(g_p2sb_claims == 2 && g_p2sb_hidden && g_p2sb_changes == 2 &&
        g_p2sb_unclaimed == 0 && g_p2sb_maps == 1,
        "P2SB is hidden again before mapping the GPIO community");
    GpioCloseAll();

    g_p2sb_bar = 0xFC000000UL;
    chk(!GpioResolvePin("GPI0", 0, &pin) && g_p2sb_hidden &&
        g_p2sb_changes == 4 && g_p2sb_maps == 1,
        "a revealed BAR outside the claim is rejected after rehiding");

    GpioSetClaim(NULL);
    AmlShutdown();
}

#define IDENTITY_PAD(Address, Sta) \
    0x5B, 0x82, 0x42, 0x04, 'P', 'A', 'D', '0', \
    0x08, '_', 'H', 'I', 'D', 0x0D, 'P', 'N', 'P', '0', 'C', '5', '0', 0, \
    0x08, '_', 'C', 'R', 'S', 0x11, 0x1D, 0x0A, 0x1A, \
    0x8E, 0x15, 0, 2, 0, 1, 2, 0, 0, 1, 6, 0, 0x80, 0x1A, 6, 0, Address, 0, \
    '\\', 'I', '2', 'C', '0', 0, 0x79, 0, \
    0x14, 10, '_', 'S', 'T', 'A', 0, 0xA3, 0xA4, 0x0A, Sta
#define IDENTITY_HEADER \
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, \
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0

/* The byte scan sees a device below a false If, the namespace does not. */
static void TestExcludedDevice(void)
{
    static UCHAR table[] = { IDENTITY_HEADER, 0x5B, 0x82, 6, 'I', '2', 'C', '0', 0xA3,
                             0xA0, 0x47, 0x04, 0x00, IDENTITY_PAD(0x38, 15) };
    ACPI_TABLE saved = g_table;
    const UCHAR *routes = g_routes.Va;
    BOOLEAN first = FALSE;
    int pass;

    g_routes.Va = NULL;
    for (pass = 0; pass < 2; pass++) {
        AmlShutdown();
        g_table.Sig = ACPI_SIG('D','S','D','T');
        g_table.Va = table;
        g_table.Len = sizeof(table);
        table[36 + 11] = (UCHAR)pass;                 /* If (Zero), then If (One) */
        g_acpi = 1;
        g_count = OwnedCount = 0;
        OwnedRead = TRUE;
        NCand = NCtrl = 0;
        AcpiScan();
        chk(FilterAddresses() && NCand == pass, pass ? "byte scan: a device below a true If is a candidate" :
            "byte scan: a device below a false If is no candidate");
    }
    /* Without an ownership list the address of _CRS replaces another one the
       byte scan found in the same device, and only there. */
    OwnedCount = 0xFFFFFFFFUL;
    NCand = 0;
    AcpiScan();
    if (NCand == 1) {
        Cands[1] = Cands[0];
        Cands[0].Addr = 0x2D;
        Cands[1].Addr = 0x2E;
        strcpy(Cands[1].Path, "PAD1");
        NCand = 2;
        AmlDevCb("PAD0", "PNP0C50", "", &first);
    }
    chk(!FilterAddresses() && NCand == 2 && Cands[0].Addr == 0x2E && !Cands[0].FromAml &&
        Cands[1].Addr == 0x38 && Cands[1].FromAml,
        "unfiltered _CRS: the evaluated address replaces the others of its device only");
    NCand = 0;
    AmlShutdown();
    g_table = saved;
    g_routes.Va = routes;
}

#ifdef PLAT_NT_ACPI_IDENTITY
extern "C" {
ULONG IdentTestTableFlags;
const ACPI_TABLE *IdentTestTable(int Index) { return AcpiTable(Index); }
const ACPI_TABLE *IdentTestDsdt(void) { return &g_table; }
}

static void TestIdentityDiscovery(void)
{
    static const UCHAR dsdt[] = { IDENTITY_HEADER, IDENTITY_PAD(0x2c, 15) };
    static const UCHAR ssdt[] = { IDENTITY_HEADER, IDENTITY_PAD(0x2d, 9) };
    static ULONG scratch[ACPI_IDENT_SCRATCH_BYTES / sizeof(ULONG)];
    static struct acpi_ident_entry entries[ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES];
    I2C_CAND raw[2], aml;
    USHORT total;
    UCHAR complete;

    g_table.Sig = ACPI_SIG('D','S','D','T');
    g_table.Va = dsdt;
    g_table.Len = sizeof(dsdt);
    g_routes.Sig = ACPI_SIG('S','S','D','T');
    g_routes.Va = ssdt;
    g_routes.Len = sizeof(ssdt);
    g_acpi = 2;
    OwnedRead = TRUE;
    OwnedCount = 0xffffffffUL;
    AcpiScan();
    chk(NCand == 2 && Cands[0].Node.table == 0 && Cands[1].Node.table == 1 &&
        Cands[0].Node.offset == 0 && Cands[1].Node.offset == 0,
        "byte scan keeps both operator identities for duplicate paths");

    raw[0] = Cands[0];
    raw[1] = Cands[1];

    AmlScan(TRUE);
    chk(NCand == 2 && Cands[0].FromAml && !Cands[1].FromAml &&
        Cands[0].Addr == 0x2c && Cands[1].Addr == 0x2d &&
        Cands[0].Node.table == 0 && Cands[0].Node.offset == 0,
        "interpreter discovery keeps the operator owning the effective route");
    CollectIdentity(entries, scratch, &total, &complete);
    JoinCandidateIdentity(&raw[0], entries);
    JoinCandidateIdentity(&raw[1], entries);
    JoinCandidateIdentity(&Cands[0], entries);
    JoinCandidateIdentity(&Cands[1], entries);
    chk(total == 2 && !strcmp(entries[0].path, entries[1].path) &&
        raw[0].IdentityIndex == 0 && raw[1].IdentityIndex == 1 &&
        Cands[0].IdentityIndex == 0 && Cands[1].IdentityIndex == 1,
        "identity joins by table and offset even when both paths are identical");
    chk((entries[0].flags & PLAT_ACPI_STA_EVALUATED) && entries[0].sta == 15 &&
        (entries[1].flags & PLAT_ACPI_STA_METHOD) && entries[1].sta == 0,
        "only the node evaluated by interpreter discovery receives the _STA overlay");

    aml = raw[1];
    aml.FromAml = TRUE;
    aml.Node.table = ACPI_IDENT_NONE;
    aml.Node.offset = 42;
    AddAmlCand(&aml);
    JoinCandidateIdentity(&Cands[1], entries);
    chk(NCand == 2 && Cands[1].FromAml &&
        Cands[1].Node.table == raw[1].Node.table &&
        Cands[1].Node.offset == raw[1].Node.offset && Cands[1].IdentityIndex == 1,
        "AML enrichment without a node retains the byte-scan identity");
}
static void TestIdentityProjection(void)
{
    static struct acpi_ident_entry entries[ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES];
    PLAT_ACPI_IDENT ident;
    I2C_CAND cd;
    struct acpi_ident_entry *entry = &entries[3];

    memset(&cd, 0, sizeof(cd));
    cd.FromAcpi = 1;
    cd.IdentityIndex = 3;
    cd.FromAml = 1;
    strcpy(cd.Route, "\\_SB_.PCI0.I2C1");
    entry->kind = PLAT_ACPI_NODE_HIDI2C;
    entry->flags = PLAT_ACPI_CONTROLLER | PLAT_ACPI_HID_LITERAL;
    entry->sta = 15;
    entry->cid_count = 1;
    strcpy(entry->hid, "PNP0C50");
    strcpy(entry->cid[0], "ACPI0C50");
    strcpy(entry->path, "\\_SB_.PCI0.I2C1.PAD0");
    strcpy(entry->controller_path, "\\_SB_.PCI0.OLD0");

    memset(&ident, 0x5a, sizeof(ident));
    chk(ProjectIdentity(&cd, NULL, entries, &ident) == PLAT_I2C_OK && ident.Size == sizeof(ident) &&
        ident.Version == PLAT_ACPI_IDENT_VERSION && ident.Kind == PLAT_ACPI_NODE_HIDI2C &&
        ident.Flags == (PLAT_ACPI_CONTROLLER | PLAT_ACPI_HID_LITERAL) && ident.Sta == 15 &&
        ident.CidCount == 1 && !strcmp(ident.Hid, "PNP0C50") &&
        !strcmp(ident.Cid[0], "ACPI0C50") && !strcmp(ident.Path, entry->path) &&
        !strcmp(ident.ControllerPath, "\\_SB_.PCI0.I2C1"),
        "identity of a joined candidate carries every field");
    {
        static DW_CTRL ctrl;
        strcpy(ctrl.ControllerPath, "\\_SB_.PCI0.I2C1");
        chk(ProjectIdentity(&cd, &ctrl, entries, &ident) == PLAT_I2C_OK &&
            !strcmp(ident.ControllerPath, "\\_SB_.PCI0.I2C1"),
            "the controller object the driver holds agrees");
        strcpy(ctrl.ControllerPath, "\\_SB_.PCI1.I2C1");
        chk(ProjectIdentity(&cd, &ctrl, entries, &ident) == PLAT_I2C_OK &&
            !(ident.Flags & PLAT_ACPI_CONTROLLER) && !ident.ControllerPath[0],
            "a candidate bound through another controller object has no path");
    }
    cd.Route[0] = 0;
    chk(ProjectIdentity(&cd, NULL, entries, &ident) == PLAT_I2C_OK &&
        !(ident.Flags & PLAT_ACPI_CONTROLLER) && !ident.ControllerPath[0],
        "a resource that names no controller gives no path");
    cd.FromAml = 0;
    chk(ProjectIdentity(&cd, NULL, entries, &ident) == PLAT_I2C_OK &&
        !(ident.Flags & PLAT_ACPI_CONTROLLER) && !ident.ControllerPath[0],
        "a candidate with neither an evaluated nor a descriptor route has no path");
    strcpy(cd.Route, "\\_SB_.I2CA");
    chk(ProjectIdentity(&cd, NULL, entries, &ident) == PLAT_I2C_OK &&
        !strcmp(ident.ControllerPath, "\\_SB_.I2CA"),
        "a candidate from table bytes names its descriptor's controller");
    strcpy(cd.Route, "\\_SB_.PCI0.I2C1");
    cd.FromAml = 1;
    cd.IdentityIndex = ACPI_IDENT_NONE;
    chk(ProjectIdentity(&cd, NULL, entries, &ident) == PLAT_I2C_OK &&
        ident.Flags == PLAT_ACPI_CONTROLLER && ident.Kind == PLAT_ACPI_NODE_HIDI2C &&
        !strcmp(ident.ControllerPath, "\\_SB_.PCI0.I2C1"),
        "the bound controller needs no collected node");
    cd.FromAml = 0;
    cd.Route[0] = 0;
    chk(ProjectIdentity(&cd, NULL, entries, &ident) == PLAT_I2C_OK &&
        ident.Flags == PLAT_ACPI_NO_NODE && ident.Kind == PLAT_ACPI_NODE_HIDI2C &&
        !ident.ControllerPath[0], "a firmware candidate without a node says so");
    cd.FromAcpi = 0;
    chk(ProjectIdentity(&cd, NULL, entries, &ident) == PLAT_I2C_OK && ident.Flags == PLAT_ACPI_NO_NODE &&
        !ident.Kind, "a probed candidate has no kind");
    cd.IdentityIndex = 4;
    chk(ProjectIdentity(&cd, NULL, entries, &ident) == PLAT_I2C_OK && ident.Flags == PLAT_ACPI_NO_NODE,
        "an empty entry is no node");
    chk(ProjectIdentity(NULL, NULL, entries, &ident) == PLAT_I2C_NOT_READY && !ident.Flags,
        "a gone candidate is not ready");
    chk(ProjectIdentity(&cd, NULL, NULL, &ident) == PLAT_I2C_UNSUPPORTED && !ident.ControllerPath[0],
        "a missing table is unsupported");
}

/* A _CRS only the interpreter can follow: the bound path comes from it, also
   for a controller (bus 9) the namespace does not hold. */
static void TestEvaluatedRoute(char Bus)
{
    static const UCHAR dsdt[] = {
        IDENTITY_HEADER,
        0x5b, 0x82, 0x05, 0x49, 0x32, 0x43, 0x30, 0x5b, 0x82, 0x46, 0x04, 0x50, 0x41, 0x44, 0x30, 0x08,
        0x5f, 0x48, 0x49, 0x44, 0x0d, 0x50, 0x4e, 0x50, 0x30, 0x43, 0x35, 0x30, 0x00, 0x08, 0x52, 0x42,
        0x55, 0x46, 0x11, 0x1d, 0x0a, 0x1a, 0x8e, 0x15, 0x00, 0x01, 0x00, 0x01, 0x02, 0x00, 0x00, 0x01,
        0x06, 0x00, 0x80, 0x1a, 0x06, 0x00, 0x2c, 0x00, 0x5c, 0x49, 0x32, 0x43, 0x30, 0x00, 0x79, 0x00,
        0x14, 0x0e, 0x5f, 0x43, 0x52, 0x53, 0x00, 0x70, 0x52, 0x42, 0x55, 0x46, 0x60, 0xa4, 0x60
    };

    static unsigned char table[sizeof(dsdt)];
    char name[] = "I2C0";
    unsigned i;

    name[3] = Bus;
    memcpy(table, dsdt, sizeof(dsdt));
    for (i = 0; i + 5 <= sizeof(dsdt); i++)
        if (!memcmp(table + i, "\\I2C0", 5)) table[i + 4] = (unsigned char)Bus;
    g_table.Sig = ACPI_SIG('D','S','D','T');
    g_table.Va = table;
    g_table.Len = sizeof(table);
    g_acpi = 1;
    OwnedRead = TRUE;
    OwnedCount = 0xffffffffUL;
    NCand = 0;
    AmlScan(TRUE);
    chk(NCand == 1 && Cands[0].FromAml && Cands[0].Addr == 0x2c &&
        !strcmp(BoundController(&Cands[0], NULL), name),
        "a computed _CRS names the controller the candidate is bound by");
}

/* The byte scan's descriptor names the controller where nothing is evaluated. */
static void TestDescriptorRoute(void)
{
    char out[AML_PATH];
    static const UCHAR dsdt[] = { IDENTITY_HEADER, IDENTITY_PAD(0x2c, 15) };

    AbsoluteRoute(out, sizeof(out), "\\_SB.PCI0.I2C1");
    chk(!strcmp(out, "_SB_.PCI0.I2C1"), "a source is padded to NameSegs");
    AbsoluteRoute(out, sizeof(out), "I2C1");
    chk(!out[0], "a relative source gives no route");
    AbsoluteRoute(out, sizeof(out), "NULL");
    chk(!out[0], "a placeholder gives no route");
    AbsoluteRoute(out, sizeof(out), "\\1BAD.I2C0");
    chk(!out[0], "a leading digit gives no route");
    AbsoluteRoute(out, sizeof(out), "\\_SB.I2-0");
    chk(!out[0], "a character no name holds gives no route");
    AbsoluteRoute(out, sizeof(out), "\\_SB.PCI0LONG");
    chk(!out[0], "a long segment gives no route");
    AbsoluteRoute(out, sizeof(out), "\\_SB.");
    chk(!out[0], "a trailing dot gives no route");

    g_table.Sig = ACPI_SIG('D','S','D','T');
    g_table.Va = dsdt;
    g_table.Len = sizeof(dsdt);
    g_acpi = 1;
    OwnedRead = TRUE;
    OwnedCount = 0xffffffffUL;
    NCand = 0;
    AcpiScan();
    chk(NCand == 1 && !Cands[0].FromAml && !strcmp(BoundController(&Cands[0], NULL), "I2C0"),
        "the byte scan keeps the route it read");
    NoteRoute(Cands[0].Addr, Cands[0].Ctrl, Cands[0].CtrlPath, Cands[0].Path, "\\I2C1");
    chk(!BoundController(&Cands[0], NULL)[0], "two routes for one candidate give none");
    {
        I2C_CAND aml;
        aml = Cands[0];
        aml.FromAml = 1;
        strcpy(aml.Route, "I2C0");
        strcpy(aml.CtrlPath, "I2C0");
        AddAmlCand(&aml);
        chk(!strcmp(BoundController(&Cands[0], NULL), "I2C0"), "an evaluated route replaces the bytes");
        strcpy(aml.Route, "I2C1");
        strcpy(aml.CtrlPath, "I2C1");
        AddAmlCand(&aml);
        chk(NCand == 1 && !BoundController(&Cands[0], NULL)[0],
            "two evaluated controllers for one candidate give none");
    }
}

/* A literal _CRS with two descriptions of one address, the second with no
   absolute path: the candidate names no controller. */
static void TestTwoRoutes(void)
{
    static const UCHAR dsdt[] = {
        IDENTITY_HEADER,
        0x5b, 0x82, 0x05, 0x49, 0x32, 0x43, 0x30, 0x5b, 0x82, 0x4e, 0x04, 0x50, 0x41, 0x44, 0x30, 0x08,
        0x5f, 0x48, 0x49, 0x44, 0x0d, 0x50, 0x4e, 0x50, 0x30, 0x43, 0x35, 0x30, 0x00, 0x08, 0x5f, 0x43,
        0x52, 0x53, 0x11, 0x34, 0x0a, 0x31, 0x8e, 0x15, 0x00, 0x01, 0x00, 0x01, 0x02, 0x00, 0x00, 0x01,
        0x06, 0x00, 0x80, 0x1a, 0x06, 0x00, 0x2c, 0x00, 0x5c, 0x49, 0x32, 0x43, 0x30, 0x00, 0x8e, 0x14,
        0x00, 0x01, 0x00, 0x01, 0x02, 0x00, 0x00, 0x01, 0x06, 0x00, 0x80, 0x1a, 0x06, 0x00, 0x2c, 0x00,
        0x49, 0x32, 0x43, 0x30, 0x00, 0x79, 0x00
    };

    g_table.Sig = ACPI_SIG('D','S','D','T');
    g_table.Va = dsdt;
    g_table.Len = sizeof(dsdt);
    g_acpi = 1;
    OwnedRead = TRUE;
    OwnedCount = 0xffffffffUL;
    NCand = 0;
    AmlScan(TRUE);
    chk(NCand == 1 && Cands[0].FromAml && Cands[0].Addr == 0x2c &&
        !BoundController(&Cands[0], NULL)[0],
        "two descriptions that differ give no controller");
}

/* The controller start itself collects the table and joins the candidates. */
static void TestIdentityInit(void)
{
    static const UCHAR dsdt[] = { IDENTITY_HEADER, IDENTITY_PAD(0x2c, 15) };
    int i, joined = 0;

    g_table.Sig = ACPI_SIG('D','S','D','T');
    g_table.Va = dsdt;
    g_table.Len = sizeof(dsdt);
    g_acpi = 1;
    OwnedRead = TRUE;
    OwnedCount = 0xffffffffUL;
    NCand = 0;
    I2cControllerInit();
    for (i = 0; i < NCand; i++)
        if (IdentityEntries != NULL && Cands[i].IdentityIndex < ACPI_IDENT_NODES + ACPI_IDENT_CANDIDATES &&
            !strcmp(IdentityEntries[Cands[i].IdentityIndex].hid, "PNP0C50"))
            joined++;
    chk(NCand == 1 && joined == 1, "controller start joins its candidate to the identity table");
}

static void TestNamespaceLimit(BOOLEAN Full)
{
    static const UCHAR late[] = {
        /* Keep the descriptor outside the Device so raw discovery cannot use it. */
        0x08, 'R', 'E', 'S', '0', 0x11, 0x1D, 0x0A, 0x1A,
        0x8E, 0x15, 0, 2, 0, 1, 2, 0, 0, 1, 6, 0, 0x80, 0x1A, 6, 0, 0x2c, 0,
        '\\', 'I', '2', 'C', '0', 0, 0x79, 0,
        0x5B, 0x82, 32, 'P', 'A', 'D', '0',
        0x08, '_', 'H', 'I', 'D', 0x0D, 'P', 'N', 'P', '0', 'C', '5', '0', 0,
        0x14, 12, '_', 'C', 'R', 'S', 0, 0xA4, '\\', 'R', 'E', 'S', '0'
    };
    static UCHAR aml[36 + 32768 * 6 + sizeof(late)];
    UCHAR *out = aml + 36;
    unsigned i;

    for (i = 0; Full && i < 32768; i++) {
        *out++ = 0x08;                  /* Name (Nxxx, Zero) */
        *out++ = (UCHAR)('N' + i / (26 * 26 * 26));
        *out++ = (UCHAR)('A' + i / (26 * 26) % 26);
        *out++ = (UCHAR)('A' + i / 26 % 26);
        *out++ = (UCHAR)('A' + i % 26);
        *out++ = 0;
    }
    memcpy(out, late, sizeof(late));
    g_table.Sig = ACPI_SIG('D','S','D','T');
    g_table.Va = aml;
    g_table.Len = (ULONG)(out - aml) + sizeof(late);
    g_acpi = 1;
    OwnedRead = TRUE;
    OwnedCount = 0xffffffffUL;
    AcpiScan();
    chk(NCand == 0, "raw discovery cannot see the method-only route");
    AmlScan(FALSE);
    chk(DiscoveryIncomplete == Full && NCand == (Full ? 0 : 1),
        "namespace exhaustion marks discovery incomplete when a late candidate is lost");
}

#endif

int main(int argc, char **argv)
{
    BOOLEAN valid_aml = CheckAmlBoundaries();
#ifdef PLAT_NT_ACPI_IDENTITY
    if (argc == 2) {
        if (!strcmp(argv[1], "identity-init")) TestIdentityInit();
        else if (!strcmp(argv[1], "evaluated-route")) TestEvaluatedRoute('0');
        else if (!strcmp(argv[1], "unheld-route")) TestEvaluatedRoute('9');
        else if (!strcmp(argv[1], "descriptor-route")) TestDescriptorRoute();
        else if (!strcmp(argv[1], "two-routes")) TestTwoRoutes();
        else if (!strcmp(argv[1], "identity")) {
            TestIdentityDiscovery();
            TestIdentityProjection();
        }
        else TestNamespaceLimit((BOOLEAN)!strcmp(argv[1], "namespace-full"));
        printf("%d checks, %d failures\n", checks, fails);
        return fails != 0;
    }
#endif
    chk(valid_aml, "AML fixture: scope and device lengths end at the expected byte boundaries");
    if (!valid_aml) return 1;
    g_table.Va = g_aml;
    g_table.Len = sizeof(g_aml);
    g_table.Sig = ACPI_SIG('S', 'S', 'D', 'T');
    g_routes.Va = routes;
    g_routes.Len = sizeof(routes);
    g_routes.Sig = g_table.Sig;
    if (argc == 2 && !strcmp(argv[1], "p2sb")) {
        TestExcludedDevice();
        TestHiddenP2sb();
        printf("%d checks, %d failures\n", checks, fails);
        return fails != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "policy")) {
        TestMethodPolicy();          /* a fresh process has its own AML namespace */
        TestOwnedPower();
        {
            DW_CTRL first, second;
            int i;

            memset(&first, 0, sizeof(first));
            memset(&second, 0, sizeof(second));
            first.Pci = second.Pci = TRUE;
            first.Phys = 0xA0000000UL;
            second.Phys = 0xA0010000UL;
            strcpy(first.ControllerPath, "BUS0.I2C0");
            strcpy(second.ControllerPath, "BUS1.I2C0");
            Ctrls[0] = &first;
            Ctrls[1] = &second;
            NCtrl = 2;
            NCand = 0;
            memset(&AcpiRanges, 0, sizeof(AcpiRanges));
            for (i = 0; i <= MAX_CONTROLLER_RANGES; i++)
                RememberRange(&AcpiRanges, 0x81000000UL + i * 0x1000UL, 0x1000, NO_PCI_ADDRESS, NULL);
            chk(AcpiRanges.Full && !I2cAllowAmlMemory(NULL, 0x81040000UL, 1) && I2cAllowAmlMemory(NULL, GNVS_BASE, 1),
                "range overflow guards the excess controller range and permits unrelated memory");
            chk(!I2cAllowAmlMemory(NULL, 0x81000000UL, ~(ULONGLONG)0) &&
                !I2cAllowAmlMemory(NULL, 0xFFFFFFFFUL, 2), "range policy rejects arithmetic wrap and four GiB crossings");
            memset(&AcpiRanges, 0, sizeof(AcpiRanges));
            AcpiRanges.Full = FALSE;
            RememberRange(&PciRanges, 0x800, 0x1000, PciKey(0, 0, 0), NULL);
            chk(I2cAllowAmlMemory(NULL, 0x07FF, 1) && !I2cAllowAmlMemory(NULL, 0x0800, 1),
                "a low memory BAR guards its register base without guarding page zero");
            AcpiRanges.Full = TRUE;
            AcpiRanges.OverflowStart = GNVS_BASE;
            AcpiRanges.OverflowEnd = GNVS_BASE + 1;
            first.Gone = second.Gone = TRUE;
            I2cControllerInit();
            chk(!AcpiRanges.Full && I2cAllowAmlMemory(NULL, GNVS_BASE, 1) &&
                NCtrl == 2, "reinitialization clears the ranges of an earlier scan");
            NCtrl = 0;
        }
        printf("RESULT ti2cown policy %s (%d checks)\n", fails ? "FAIL" : "PASS", checks);
        return fails ? 1 : 0;
    }
    /* with the count absent: all six */
    g_count = 0xFFFFFFFFUL;
    NCtrl = 0; OwnedRead = 0; g_nmaps = 0;
    I2cHidInit();
    chk(CountCtrls() == 6, "I2cOwned absent: all six FCH controllers used");

    /* owned by address: only the second (FEDC3000) */
    g_count = 1; memset(g_owned, 0, sizeof(g_owned)); g_owned[0] = 0xFEDC3000UL;
    NCtrl = 0; OwnedRead = 0; g_nmaps = 0;
    I2cHidInit();
    chk(CountCtrls() == 1 && Ctrls[0]->Phys == 0xFEDC3000UL,
        "I2cOwned = FEDC3000: selected controller address");
    chk(g_nmaps == 1 && g_maps[0] == 0xFEDC3000UL, "only FEDC3000 mapped for access");

    /* owned by address: only the fourth (FEDC5000), the others not owned */
    g_count = 1; memset(g_owned, 0, sizeof(g_owned)); g_owned[0] = 0xFEDC5000UL;
    NCtrl = 0; OwnedRead = 0; g_nmaps = 0;
    I2cHidInit();
    chk(CountCtrls() == 1 && Ctrls[0]->Phys == 0xFEDC5000UL,
        "I2cOwned = FEDC5000: selected controller address");
    chk(g_nmaps == 1 && g_maps[0] == 0xFEDC5000UL, "only FEDC5000 mapped for access");

    /* two owned */
    g_count = 2; memset(g_owned, 0, sizeof(g_owned));
    g_owned[0] = 0xFEDC2000UL; g_owned[1] = 0xFEDCB000UL;
    NCtrl = 0; OwnedRead = 0; g_nmaps = 0;
    I2cHidInit();
    chk(CountCtrls() == 2 && Ctrls[0]->Phys == 0xFEDC2000UL && Ctrls[1]->Phys == 0xFEDCB000UL,
        "I2cOwned = FEDC2000, FEDCB000: selected controller addresses");
    chk(g_nmaps == 2 && g_maps[0] == 0xFEDC2000UL && g_maps[1] == 0xFEDCB000UL,
        "only FEDC2000 and FEDCB000 mapped for access");

    /* An empty list excludes every FCH address. */
    g_count = 0; memset(g_owned, 0, sizeof(g_owned));
    NCtrl = 0; OwnedRead = 0; g_nmaps = 0;
    I2cHidInit();
    chk(CountCtrls() == 0 && g_nmaps == 0, "I2cOwnedCount = 0: no FCH addresses mapped");
    AcpiScan();
    chk(CountCtrls() == 0 && g_nmaps == 0, "I2cOwnedCount = 0: no ACPI addresses mapped");
    NCand = 0;
    AddCtrl(0x90001000UL, (UCHAR *)g_dw, "");
    Ctrls[0]->Pci = 1;
    Ctrls[0]->TxDepth = Ctrls[0]->RxDepth = 16;
    g_accesses = 0;
    I2cHidInit();
    chk(g_accesses != 0 && g_nmaps == 0, "I2cOwnedCount = 0: claimed PCI controller probed");

    /* A nonempty list excludes a registered non-PCI address. */
    NCtrl = 0; OwnedRead = 0;
    g_count = 1; g_owned[0] = 0xFEDC3000UL;

    /* An already registered controller without an ACPI name can answer
       an AML candidate even though its MMIO base is excluded. */
    AddCtrl(0x90000000UL, (UCHAR *)g_dw, "");
    Ctrls[0]->TxDepth = Ctrls[0]->RxDepth = 16;
    NCand = 1;
    Cands[0].FromAml = Cands[0].HasRst = 1;
    Cands[0].Addr = 0x2C;
    strcpy(Cands[0].Ctrl, "I2C0");
    strcpy(Cands[0].CtrlPath, "BUS0.I2C0");
    strcpy(Cands[0].Path, "BUS0.I2C0.TPD0");
    g_answers = 1;
    g_amd = 0;
    g_accesses = 0;
    I2cHidInit();
    chk(g_accesses == 0, "excluded unnamed controller: no MMIO access");
    chk(g_methods == 0 && g_gpio == 0, "excluded candidate: no power method or reset pulse");

    /* Add an eligible unnamed controller and a named one. The excluded
       AML candidate must not run on either, even on an address collision. */
    AddCtrl(0xFEDC3000UL, (UCHAR *)g_dw, "");
    AddCtrl(0x90001000UL, (UCHAR *)g_dw, "");
    strcpy(Ctrls[2]->AcpiName, "I2C0");
    strcpy(Ctrls[2]->ControllerPath, "BUS1.I2C0");
    Ctrls[2]->Pci = 1;
    Ctrls[1]->TxDepth = Ctrls[1]->RxDepth = 16;
    Ctrls[2]->TxDepth = Ctrls[2]->RxDepth = 16;
    NCand = 2;
    Cands[1] = Cands[0];
    strcpy(Cands[1].Ctrl, "I2C0");
    strcpy(Cands[1].CtrlPath, "BUS1.I2C0");
    strcpy(Cands[1].Path, "BUS1.I2C0.TPD1");
    I2cHidInit();
    chk(g_excluded_methods == 0, "mixed controllers: excluded AML candidate runs no methods");
    chk(g_methods == 0 && g_gpio > 0, "mixed controllers: eligible candidate is prepared without port access");

    g_excluded_methods = 0;
    NCand = NCtrl = 0;
    AcpiScan();
    chk(NCtrl == 1 && strcmp(Ctrls[0]->ControllerPath, "BUS1.I2C0") == 0,
        "ACPI scan: only the owned controller is registered with its full path");
    g_count = 2;
    g_owned[1] = 0xFEDC5000UL;
    OwnedRead = 0;
    g_nmaps = 0;
    g_amd = 1;
    AmdFixed();
    chk(NCtrl == 2 && Ctrls[1]->Phys == 0xFEDC5000UL &&
        g_nmaps == 1 && g_maps[0] == 0xFEDC5000UL,
        "fixed scan: adds an owned fixed controller without mapping the ACPI controller again");
    if (NCtrl == 2) OsFree(Ctrls[--NCtrl]);
    g_count = 1;
    OwnedRead = 0;
    {
        /* The same controller under a Sunrise Point id: the two ids have the
           same length, so the table keeps its shape. */
        static const char amd[] = "AMD0010", spt[] = "INT3447";
        DW_CTRL *owned = Ctrls[0];
        ULONG at, hits = 0;

        for (at = 36; at + sizeof(amd) <= sizeof(g_aml); at++)
            if (!memcmp(g_aml + at, amd, sizeof(amd))) {
                memcpy(g_aml + at, spt, sizeof(spt));
                hits++;
            }
        NCtrl = NCand = 0;
        g_dw[0x204 / 4] = 0;
        AcpiScan();
        chk(hits == 2 && NCtrl == 1 && Ctrls[0]->Phys == 0xFEDC3000UL && g_dw[0x204 / 4] == 7 &&
            Ctrls[0]->Kind == 3 && Ctrls[0]->Priv == 0x200 && Ctrls[0]->Rst == 7 &&
            Ctrls[0]->ClkMhz == 120, "ACPI scan: a Sunrise Point controller is taken out of its reset at 0x204");
        g_dw[0x204 / 4] = 0;            /* lost in the sleep of the system */
        if (NCtrl == 1) DwReset(Ctrls[0]);
        chk(g_dw[0x204 / 4] == 7, "wake: its reset at 0x204 is ended again");
        while (NCtrl) OsFree(Ctrls[--NCtrl]);
        for (at = 36; at + sizeof(spt) <= sizeof(g_aml); at++)
            if (!memcmp(g_aml + at, spt, sizeof(spt))) memcpy(g_aml + at, amd, sizeof(amd));
        NCand = 0;
        Ctrls[0] = owned;
        NCtrl = 1;
    }
    {
        char oversized[AML_PATH + 1];
        DW_CTRL *owned = Ctrls[0];
        memset(oversized, 'A', sizeof(oversized) - 1);
        oversized[sizeof(oversized) - 1] = 0;
        AcpiScan();
        chk(Ctrls[0] == owned && !strcmp(owned->ControllerPath, "BUS1.I2C0"),
            "ACPI scan: a valid rescan refreshes the existing controller route");
        g_duplicate_route = oversized;
        AcpiScan();
        chk(!strcmp(owned->ControllerPath, "BUS1.I2C0"),
            "ACPI scan: an oversized duplicate cannot erase a route found in this scan");
        g_duplicate_route = NULL;
        g_route_override = oversized;
        AcpiScan();
        chk(!owned->ControllerPath[0] && !CandidateController(owned, "", "BUS1.I2C0"),
            "ACPI scan: oversized controller route invalidates the old candidate match");
        g_route_override = NULL;
        AcpiScan();
        g_route_override = "";
        AcpiScan();
        chk(!owned->ControllerPath[0], "ACPI scan: empty controller route invalidates the old match");
        g_route_override = NULL;
        AcpiScan();
    }
    NCand = 0;
    AddCand(0x2D, 0, "I2C0", "BUS1.I2C0", "BUS0.I2C0.TPD0", "PNP0C50", NULL, 0);
    AmlScan(FALSE);
    chk(NCand == 1 && !strcmp(Cands[0].Path, "BUS1.I2C0.TPD1"),
        "guarded _CRS: blocked OperationRegion removes the inactive raw address");
    chk(g_excluded_methods == 0 && g_region[0] == 0,
        "AML scan: excluded pad runs no methods and leaves its OperationRegion untouched");
    chk(g_dsm_writes[1] == 0 && g_region[1] == 0 && NCand == 1 && Cands[0].Regs[0] == 0x20,
        "AML scan: the eligible pad returns its descriptor register without port access");
    chk(NCand == 1 && !Cands[0].HasRst,
        "AML scan: a GpioIo of _CRS is not taken for a reset line");

    NCand = 0;
    AddCand(0x2D, 0, "I2C0", "BUS1.I2C0", "BUS0.I2C0.TPD0", "PNP0C50", NULL, 0);
    g_acpi = 1;
    g_answers = g_inactive_probes = 0;
    I2cHidInit();
    chk(g_inactive_probes == 0 && g_region[0] == 0,
        "guarded _CRS: discovery never probes the inactive literal address");

    NCand = NCtrl = 0;
    g_count = 0; OwnedRead = 0;
    AddCtrl(0x90001000UL, (UCHAR *)g_dw, "");
    AddCtrl(0x90002000UL, (UCHAR *)g_dw, "");
    Ctrls[0]->Pci = Ctrls[1]->Pci = 1;
    Ctrls[0]->Bus = 3;
    Ctrls[1]->Bus = 4;
    Ctrls[0]->Fn = Ctrls[1]->Fn = 1;
    g_unresolved = g_answers = 0;
    g_acpi = 1;
    I2cHidInit();
    chk(strcmp(Ctrls[0]->ControllerPath, "PCI0.BRG0.I2C0") == 0,
        "PCI scan follows the bridge to its secondary bus");
    chk(!I2cAllowAmlMemory(NULL, 0x93000000UL, 1),
        "PCI scan records a resource-source BAR behind a bridge for AML checks");
    {
        AML_VAL result;
        int status;
        g_pci_writes = 0;
        status = EvalHidMethod(Ctrls[0], Ctrls[0]->ControllerPath, "_PS0", NULL, 0, &result);
        AmlFree(&result);
        chk(status == AML_OK && g_pci_writes == 1 && g_pci_bus == 3 && g_pci_dev == 0 && g_pci_fn == 1 &&
            g_pci_offset == 0x40 && g_pci_value == 0x5A && g_pci_size == 1,
            "PCI_Config: the controller power method writes to the secondary bus");
        status = EvalHidMethod(Ctrls[1], Ctrls[0]->ControllerPath, "_PS0", NULL, 0, &result);
        AmlFree(&result);
        chk(status == AML_BLOCKED && g_pci_writes == 1,
            "PCI_Config: another controller's BDF is denied");
        g_bridge_missing = 1;
        status = AmlEvalMethod(Ctrls[0]->ControllerPath, "_PS0", NULL, 0, &result);
        AmlFree(&result);
        chk(status == AML_FAIL, "PCI_Config: unresolved bridge fails the controller power method");
        chk(g_pci_writes == 1, "PCI_Config: an unresolved bridge never receives a write");
        g_bridge_missing = 0;
    }
    chk(!Ctrls[1]->ControllerPath[0] && g_unresolved == 1,
        "PCI scan logs an unresolved bridge path");
    chk(NCand == 1 && strcmp(Cands[0].CtrlPath, "PCI0.BRG0.I2C0") == 0 &&
        g_excluded_methods == 0, "only the resolved PCI controller supplies a pad");

    {
        char long_path[AML_PATH + 1];
        int before = g_methods, overflows = g_path_overflow;
        memset(long_path, 'A', sizeof(long_path) - 1);
        long_path[sizeof(long_path) - 1] = 0;
        AmlDevCb(long_path, "PNP0C50", "", NULL);
        chk(g_path_overflow == overflows + 1 && NCand == 1 && g_methods == before,
            "AML scan: an oversized namespace path is logged and dropped");
    }

    chk(!CandidateController(Ctrls[1], "I2C0", "") &&
        !CandidateController(Ctrls[1], "I2C0", "PCI0.BRG0.I2C0"),
        "ownership: an unresolved PCI controller matches no candidate");
    g_bridge_missing = 1;
    AcpiScan();
    chk(!Ctrls[0]->ControllerPath[0] &&
        !CandidateController(Ctrls[0], "", "PCI0.BRG0.I2C0"),
        "PCI scan: an unresolved rescan invalidates the old path");
    g_bridge_missing = 0;
    AcpiScan();
    chk(CandidateController(Ctrls[0], "", "PCI0.BRG0.I2C0"),
        "PCI scan: a later resolved rescan restores the route");

    {
        char short_path[6] = ".....";
        chk(!CopyAcpiPath(short_path, 4, "ABCDE") && !strcmp(short_path, "....."),
            "ACPI path copy preserves the destination on overflow");
        chk(CopyAcpiPath(short_path, 4, "ABC") && !strcmp(short_path, "ABC") &&
            short_path[4] == '.', "ACPI path copy fits the last byte and preserves its canary");
    }

    TestResourceSources();
    TestEvaluatedControllers();
    printf("RESULT ti2cown %s (%d checks)\n", fails ? "FAIL" : "PASS", checks);
    return fails ? 1 : 0;
}
