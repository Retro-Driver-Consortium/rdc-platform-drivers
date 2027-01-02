/* Simulated DesignWare registers, PCI and ACPI for the bus table tests. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "usbos.h"

/* test-only MMIO override, before the module is included */
ULONG DwRd32(const volatile ULONG *a);
void  DwWr32(volatile ULONG *a, ULONG v);
#undef MmioRd32
#define MmioRd32(a)    DwRd32((const volatile ULONG *)(a))
#undef MmioWr32
#define MmioWr32(a, v) DwWr32((volatile ULONG *)(a), (v))

#include "i2cctrl.c"
#include "i2c_test_client.c"
#include "i2clegacy.c"

/* ------------------------------------------------------------------ */
/* fake DesignWare master                                               */
/*                                                                     */
/* The RX FIFO model matters: the module pushes read commands only a     */
/* FIFO depth ahead of what it has collected (pushed - Wl - got is the   */
/* number of commands in flight), so the fake must offer data for exactly */
/* the commands pushed so far and keep ST_RFNE clear once they are read. */
/* ------------------------------------------------------------------ */
static ULONG g_dw[0x400];              /* covers the LPSS private reset at 0x800 */
static UCHAR g_resp[512];               /* the bytes a read transfer gives */
static int   g_dw_nr;                   /* read commands pushed this transfer */
static int   g_dw_ng;                   /* response bytes collected */
static UCHAR g_dw_ok;                   /* the transfer has data to give */
static ULONG g_dw_raw, g_dw_status, g_dw_tar;
static UCHAR g_dw_naddr;
static UCHAR g_dw_dead;                 /* 1: the device no longer answers */
static USHORT g_pm_state;               /* the PM capability power state (0 = D0) */
static int g_power_calls, g_gpio_calls, g_bad_gpio_level;
static int g_reset_held, g_reads_in_reset, g_second_pad;
static ULONG g_now, g_reset_released, g_ready_delay, g_ack_at, g_desc_at;
static ULONG g_power_off_at, g_power_off_elapsed;
static ULONG g_method_delay;
static int g_probe_order, g_ctrl_power_calls, g_ctrl_power_offs;
static int g_device_power_offs, g_block_candidate, g_scope_blocked, g_aml_frees;
static int g_acpi_off, g_ctrl_off, g_unpowered_mmio, g_power_step, g_hid_desc_reads;
static int g_second_desc_reads, g_sleep_commands;
static int g_ini_available, g_ini_calls, g_sleep_at_ps3;
static UCHAR g_sleep_match;
static ULONG g_bar, g_bar_hi;
static int g_bar_hi_stuck, g_ignore_old_bit;
static int g_bar_stuck, g_mmio, g_pci_writes, g_refuse_d0, g_refuse_mem, g_bad_type;
static ULONG g_cmd_written;
static USHORT g_cmd;                    /* the PCI command register */

/* the 30 byte HID descriptor the fake device reports */
static const UCHAR g_desc[30] = {
    0x1E, 0x00,                         /* 30 bytes */
    0x00, 0x01,                         /* bcdVersion 0x0100 */
    0x30, 0x00,                         /* report descriptor length 48 */
    0x20, 0x00,                         /* report descriptor register */
    0x04, 0x00,                         /* input register */
    0x40, 0x00,                         /* max input length 64 */
    0x08, 0x00,                         /* output register */
    0x40, 0x00,                         /* max output length */
    0x44, 0x00,                         /* command register */
    0x00, 0x00,                         /* data register */
    0x34, 0x12,                         /* vendor id */
    0x78, 0x56,                         /* product id */
    0x00, 0x01,                         /* version */
    0x00, 0x00, 0x00, 0x00
};

ULONG DwRd32(const volatile ULONG *a)
{
    ULONG off = (ULONG)((const UCHAR *)a - (const UCHAR *)g_dw);
    g_mmio++;
    if (g_ctrl_off) {
        g_unpowered_mmio++;
        return 0xFFFFFFFFUL;
    }
    if (g_pm_state != 0 || !(g_cmd & 0x0002) || g_bar != 0x90000004UL || g_bar_hi != 0) return 0xFFFFFFFFUL;   /* powered down / no decoding */
    switch (off) {
    case DW_COMP_TYPE:    return g_bad_type ? 0 : DW_TYPE_VALUE;
    case DW_COMP_PARAM1:  return 0x0F0F00UL;     /* TxDepth 16, RxDepth 16 */
    case DW_COMP_VERSION: return 0;
    case DW_SS_HCNT: case DW_SS_LCNT: case DW_FS_HCNT: case DW_FS_LCNT:
        return 0x100;
    case DW_RAW_INTR:     return g_dw_raw;
    case DW_STATUS:       return g_dw_status | (g_dw_ok && g_dw_ng < g_dw_nr ? ST_RFNE : 0);
    case DW_TXFLR:        return 0;
    case DW_RXFLR:        return g_dw_ok && g_dw_ng < g_dw_nr ? (ULONG)(g_dw_nr - g_dw_ng) : 0;
    case DW_ENABLE_STATUS:return 0;
    case DW_DATA_CMD:
        if (g_dw_ok && g_dw_ng < g_dw_nr) return g_resp[g_dw_ng++];
        return 0;
    default:
        return g_dw[off / 4];
    }
}

void DwWr32(volatile ULONG *a, ULONG v)
{
    ULONG off = (ULONG)((volatile UCHAR *)a - (volatile UCHAR *)g_dw);
    g_mmio++;
    if (g_ctrl_off) {
        g_unpowered_mmio++;
        return;
    }
    if (g_pm_state != 0 || !(g_cmd & 0x0002) || g_bar != 0x90000004UL || g_bar_hi != 0) return;
#ifdef I2C_BUS_FIXTURE
    if (off == DW_DATA_CMD) BusTestDataWrite();
#endif
    if (off == DW_ENABLE && g_power_step == 1 && g_dw[0x804 / 4] == 3) g_power_step++;
    switch (off) {
    case DW_ENABLE:
        g_dw[off / 4] = v;
        g_dw_raw = 0;
        g_dw_status = ST_TFE;
        g_dw_nr = g_dw_ng = 0;
        g_dw_ok = 0;
        g_dw_naddr = 0;
        return;
    case DW_TAR:
        g_dw[off / 4] = v;
        g_dw_tar = v;
        return;
    case DW_DATA_CMD:
        if (v & CMD_READ) {
            if (g_reset_held) {
                g_reads_in_reset++;
                g_dw_raw |= INT_TX_ABRT;
                return;
            }
            if (g_dw_nr == 0 && !g_dw_ok) {         /* the first read command */
                if (g_dw_naddr >= 2) {              /* a write-then-read: the descriptor */
                    if (g_dw_dead || g_acpi_off || g_now - g_reset_released < g_ready_delay) {
                        g_dw_raw |= INT_TX_ABRT;
                        g_dw_ok = 0;
                    } else {
                        memcpy(g_resp, g_desc, sizeof(g_desc));
                        if (g_dw_naddr == 2 && g_dw[DW_DATA_CMD / 4] == 1) {
                            g_desc_at = g_now;
                            g_hid_desc_reads++;
                            if (g_dw_tar == 0x2D) g_second_desc_reads++;
                        }
                        memset(g_resp + sizeof(g_desc), 0, sizeof(g_resp) - sizeof(g_desc));
                        g_dw_ok = 1;
                    }
                } else {                            /* a plain read: present / zero length */
                    if ((g_dw_tar != 0x2C && !(g_second_pad && g_dw_tar == 0x2D)) ||
                        g_dw_dead || g_acpi_off || g_now - g_reset_released < g_ready_delay) {
                        g_dw_raw |= INT_TX_ABRT;
                        g_dw_ok = 0;
                    } else {
                        if (g_dw_naddr == 0 && (v & CMD_STOP)) g_ack_at = g_now;
                        memset(g_resp, 0, sizeof(g_resp));
                        g_dw_ok = 1;
                    }
                }
            }
            g_dw_nr++;
        } else {
            if (g_dw_naddr == 0) g_dw[DW_DATA_CMD / 4] = v & 0xFF;
            if (g_dw_naddr == 2) g_sleep_match = (UCHAR)((v & 255) == TEST_POWER_SLEEP);
            if (g_dw_naddr == 3 && g_sleep_match && (v & 255) == TEST_SET_POWER)
                g_sleep_commands++;
            g_dw_naddr++;
        }
        if (v & CMD_STOP) g_dw_raw |= INT_STOP_DET;
        return;
    default:
        g_dw[off / 4] = v;
        return;
    }
}

/* ------------------------------------------------------------------ */
/* OS fakes                                                             */
/* ------------------------------------------------------------------ */
void  UsbMemSet(void *d, int v, ULONG n) { memset(d, v, n); }
void  UsbMemCpy(void *d, const void *s, ULONG n) { memcpy(d, s, n); }
int   UsbMemCmp(const void *a, const void *b, ULONG n) { return memcmp(a, b, n); }
void *OsAlloc(ULONG n) { void *p = malloc(n ? n : 1); if (p) memset(p, 0, n ? n : 1); return p; }
void  OsFree(void *p) { free(p); }
void  OsStallUs(ULONG u) { (void)u; }
void  OsSleepMs(ULONG m) { g_now += m; }
ULONG OsTimeMs(void) { return g_now; }
OS_IRQL OsRaise(void) { return 0; }
void  OsLower(OS_IRQL i) { (void)i; }
static ULONG g_proto_nodes;
ULONG OsGetConfig(const char *n, ULONG d)
{
    if (strcmp(n, "I2cProtocolNodes") == 0) return g_proto_nodes;
    return strcmp(n, "I2cOwnedCount") == 0 ? 0 : d;
}
ULONG OsPciRead(UCHAR b, UCHAR d, UCHAR f, ULONG o, int s)
{
    (void)b; (void)d; (void)f; (void)s;
    if (o == 0x10) return g_bar;
    if (o == 0x14) return g_bar_hi;
    if (o == 0x06) return 0x10;                 /* a capabilities list */
    if (o == 0x34) return 0x40;                 /* it starts at 0x40 */
    if (o == 0x40) return 0x01;                 /* a PM capability */
    if (o == 0x44) return g_pm_state;           /* its power state */
    if (o == 0x04) return g_cmd;                /* the command register */
    return 0;
}
void OsPciWrite(UCHAR b, UCHAR d, UCHAR f, ULONG o, ULONG v, int s)
{
    g_pci_writes++;
    if ((o == 0x44 && g_refuse_d0) || (o == 4 && (v & 2) && g_refuse_mem)) return;
    if (o == 0x04) g_cmd_written = v;
    (void)b; (void)d; (void)f; (void)s;
    if (o == 0x44) g_pm_state = (USHORT)v;
    else if (o == 0x04) g_cmd = (USHORT)(v & (g_ignore_old_bit ? ~0x0100UL : 0xFFFFUL));
    else if (o == 0x10 && !g_bar_stuck) g_bar = v;
    else if (o == 0x14 && !g_bar_hi_stuck) g_bar_hi = v;
}
void *OsMapMmio(UCHAR bus, ULONG phys, ULONG len)
{
    (void)bus; (void)phys; (void)len;
    return g_dw;
}
void OsUnmapMmio(void *va, ULONG len) { (void)va; (void)len; }
ULONG UsbPciHoleBottom(void) { return 0x80000000UL; }
ULONG UsbPciRelocateBar(UCHAR b, UCHAR d, UCHAR f, ULONG o)
{
    (void)b; (void)d; (void)f; (void)o;
    return 0;
}
int UsbFormat(char *Buf, int Size, const char *Fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, Fmt);
    r = _vsnprintf(Buf, Size, Fmt, ap);
    va_end(ap);
    return r;
}
void UsbLog(ULONG level, const char *format, ...) { (void)level; (void)format; }

#ifdef PLAT_THC
int ThcTestAcpi(void);
const char *ThcTestPath(void);
int AcpiInit(void) { return ThcTestAcpi(); }
#else
int AcpiInit(void) { return 0; }
#endif
const ACPI_TABLE *AcpiTable(int i) { (void)i; return NULL; }
int AmlInit(void) { return 0; }
const char *AmlDevicePath(const UCHAR *b) { (void)b; return ""; }
const char *AmlPciDevicePath(UCHAR b, UCHAR d, UCHAR f)
{
    (void)b; (void)d; (void)f;
#ifdef PLAT_THC
    return ThcTestPath();
#else
    return "";
#endif
}
const char *AmlResourcePath(const char *s, const char *n) { (void)s; return n; }
void AmlShutdown(void) { }
void GpioCloseAll(void) { }
BOOLEAN GpioOwnsRange(ULONG b, ULONG n) { (void)b; (void)n; return FALSE; }

int AmlEvalMethod(const char *p, const char *n, const AML_VAL *a, int c, AML_VAL *o)
{
    (void)a; (void)c;
    memset(o, 0, sizeof(*o));
#ifdef I2C_BUS_FIXTURE
    if (BusTestAml(p, n, o)) return AML_OK;
#endif
    if (!strcmp(n, "_INI")) g_ini_calls++;
    if (!strcmp(n, "_PS3")) {
        if (!strcmp(p, "I2C0")) g_ctrl_power_offs++;
        else {
            g_device_power_offs++;
            g_sleep_at_ps3 = g_sleep_commands;
            g_power_off_at = g_now;
            g_power_off_elapsed = g_now - g_reset_released;
        }
        return AML_OK;
    }
    if (g_block_candidate && !strcmp(p, "DENY")) {
        g_scope_blocked = 1;
        return AML_BLOCKED;
    }
    g_power_calls++;
    if (g_method_delay && strcmp(p, "I2C0") && !strcmp(n, "_PS0")) OsSleepMs(g_method_delay);
    if (strcmp(p, "I2C0") == 0) g_ctrl_power_calls++;
    if (strcmp(p, "I2C0") == 0 && g_ctrl_off && g_power_step == 0) {
        g_ctrl_off = 0;
        g_power_step++;
    }
    if (g_probe_order && strcmp(p, "I2C0") == 0 && g_power_step == 2) g_power_step++;
    if (strcmp(p, "TPD0") == 0 && g_power_step == (g_probe_order ? 5 : 4)) {
        g_power_step++;
        g_acpi_off = 0;
    }
    return AML_OK;
}
int AmlHasObject(const char *p, const char *n)
{
#ifdef I2C_BUS_FIXTURE
    if (!strcmp(p, "TPD0") && !strcmp(n, "_DSM")) return TRUE;
#endif
    return (g_ini_available && !strcmp(n, "_INI")) || strcmp(n, "_PS0") == 0 || (!strcmp(n, "_PS3") && (!strcmp(p, "I2C0") || !strcmp(p, "NACK") || !strcmp(p, "TPD0")));
}
void AmlPrepareHid(void) { }
void AmlForEachDevice(AML_DEV_FN f, void *c) { (void)f; (void)c; }
void AmlFree(AML_VAL *v)
{
    g_aml_frees++;
#ifdef I2C_BUS_FIXTURE
    if (v->Kind == AMLV_BUF) OsFree(v->Buf);
    if (v->Kind == AMLV_PKG) OsFree(v->Pkg);
#else
    (void)v;
#endif
}
void AmlSetInt(AML_VAL *v, ULONGLONG n) { (void)v; (void)n; }
BOOLEAN AmlAsInt(const AML_VAL *v, ULONGLONG *n)
{
    if (v->Kind != AMLV_INT) return FALSE;
    *n = v->Int;
    return TRUE;
}
const AML_VAL *AmlPkgElem(const AML_VAL *v, ULONG i) { (void)v; (void)i; return NULL; }
BOOLEAN AmlBeginRestricted(AML_RESTRICTION *scope) { (void)scope; return TRUE; }
BOOLEAN AmlEndRestricted(void)
{
    BOOLEAN blocked = (BOOLEAN)g_scope_blocked;
    g_scope_blocked = 0;
    return blocked;
}
BOOLEAN AmlPciAddress(const char *p, UCHAR *b, UCHAR *d, UCHAR *f)
{ (void)p; (void)b; (void)d; (void)f; return FALSE; }
BOOLEAN AmlStaticCrs(const char *p, AML_CRS *c) { (void)p; (void)c; return FALSE; }
void AmlParseCrs(const AML_VAL *b, AML_CRS *c)
{
    (void)b;
    memset(c, 0, sizeof(*c));
#ifdef I2C_BUS_FIXTURE
    c->NI2c = 1;
    c->I2c[0].Addr = 0x2C;
#endif
}
#ifdef PLAT_I2C_WDM
static BOOLEAN g_gpio_refused;
#endif
BOOLEAN GpioResolvePin(const char *c, ULONG p, GPIO_PIN *g)
{
    (void)c; (void)p; (void)g;
#ifdef PLAT_I2C_WDM
    return (BOOLEAN)!g_gpio_refused;
#else
    return TRUE;
#endif
}
void GpioSet(GPIO_PIN *g, BOOLEAN h)
{
    (void)g;
    g_gpio_calls++;
    g_reset_held = !h;
    if (h) g_reset_released = g_now;
    if (h != (BOOLEAN)((g_gpio_calls - 1) % 2)) g_bad_gpio_level++;
    if ((g_power_step == (g_probe_order ? 3 : 2) && !h) ||
        (g_power_step == (g_probe_order ? 4 : 3) && h == 1)) g_power_step++;
}
#ifndef I2C_BUS_FIXTURE
static int g_line_level = -1;
#endif
int GpioGet(GPIO_PIN *g)
{
    (void)g;
#ifdef I2C_BUS_FIXTURE
    return BusTestGpioLevel;
#else
    return g_line_level;
#endif
}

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
