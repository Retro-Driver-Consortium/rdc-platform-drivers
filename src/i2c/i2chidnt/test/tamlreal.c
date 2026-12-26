/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * tamlreal.c - host test of the AML interpreter on tables in the shape of
 * notebook firmware (i2crdsdt.asl, i2creal.asl): terms that cannot run while
 * loading, values set by _INI, methods that must be refused or end by
 * themselves, the rehearsal of writing methods, and damaged tables.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "winusbnt.h"
#include "aml.h"
#include "gpio.h"
#include "acpi.h"
#include "aml.c"
#include "i2creal.inc"

static long Live;
static int FailAt;
void  UsbMemSet(void *d, int v, ULONG n) { memset(d, v, n); }
void  UsbMemCpy(void *d, const void *s, ULONG n) { memcpy(d, s, n); }
int   UsbMemCmp(const void *a, const void *b, ULONG n) { return memcmp(a, b, n); }
void *OsAlloc(ULONG n)
{
    void *p;
    if (FailAt && --FailAt == 0) return NULL;
    p = calloc(1, n ? n : 1);
    if (p) Live++;
    return p;
}
void  OsFree(void *p) { if (p) Live--; free(p); }
static ULONG Slept;
void  OsStallUs(ULONG u) { (void)u; }
void  OsSleepMs(ULONG m) { Slept += m; }
ULONG OsTimeMs(void) { return 0; }
ULONG UsbDebugLevel = 0;
void  UsbLog(ULONG l, const char *f, ...) { (void)l; (void)f; }

#define FBASE 0x50000000UL
static UCHAR Memory[0x8000];
static int PortReads, PortWrites, OtherMaps;
void *OsMapMmio(UCHAR bus, ULONG phys, ULONG len)
{
    (void)bus;
    if (phys >= FBASE && phys < FBASE + sizeof(Memory) && len <= FBASE + sizeof(Memory) - phys)
        return &Memory[phys - FBASE];
    if (phys == 0xE1000000UL && len <= 0x1000) return &Memory[0x4000];
    OtherMaps++;
    return NULL;
}
void   OsUnmapMmio(void *va, ULONG len) { (void)va; (void)len; }
UCHAR  OsIn8(ULONG p) { (void)p; PortReads++; return 0; }
USHORT OsIn16(ULONG p) { (void)p; PortReads++; return 0; }
ULONG  OsIn32(ULONG p) { (void)p; PortReads++; return 0; }
void   OsOut8(ULONG p, UCHAR v) { (void)p; (void)v; PortWrites++; }
void   OsOut16(ULONG p, USHORT v) { (void)p; (void)v; PortWrites++; }
void   OsOut32(ULONG p, ULONG v) { (void)p; (void)v; PortWrites++; }
ULONG  OsPciRead(UCHAR b, UCHAR d, UCHAR f, ULONG o, int s) { (void)b; (void)d; (void)f; (void)o; (void)s; return 0; }
void   OsPciWrite(UCHAR b, UCHAR d, UCHAR f, ULONG o, ULONG v, int s) { (void)b; (void)d; (void)f; (void)o; (void)v; (void)s; PortWrites++; }
static int AmlSwitch = 1;
ULONG  OsGetConfig(const char *n, ULONG d) { return strcmp(n, "I2cHidAml") ? d : (ULONG)AmlSwitch; }
BOOLEAN I2cAllowAmlMemory(const void *c, ULONGLONG b, ULONGLONG n) { (void)c; (void)b; (void)n; return TRUE; }
static int PinSets, PinLevel = -1, PinAsked = -1;
BOOLEAN GpioResolvePin(const char *c, ULONG p, GPIO_PIN *g)
{
    (void)g;
    PinAsked = (int)p;
    return (BOOLEAN)!strcmp(c, "GPI0");
}
void    GpioSet(GPIO_PIN *g, BOOLEAN h) { (void)g; PinSets++; PinLevel = h; }
int     GpioGet(GPIO_PIN *g) { (void)g; return PinLevel; }
void    GpioCloseAll(void) { }

static ACPI_TABLE Tables[2];
int AcpiInit(void) { return 2; }
const ACPI_TABLE *AcpiTable(int i) { return i >= 0 && i < 2 ? &Tables[i] : NULL; }

static int fails, checks;
static void chk(int ok, const char *what)
{
    checks++;
    if (!ok) fails++;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

/* The SSDT comes first here: loading has to find the DSDT by itself. */
static void Load(const UCHAR *dsdt, ULONG dsdtLen, const UCHAR *ssdt, ULONG ssdtLen)
{
    AmlShutdown();
    Tables[0].Sig = ACPI_SIG('S', 'S', 'D', 'T');
    Tables[0].Va = ssdt;
    Tables[0].Len = ssdtLen;
    Tables[1].Sig = ACPI_SIG('D', 'S', 'D', 'T');
    Tables[1].Va = dsdt;
    Tables[1].Len = dsdtLen;
    AmlInit();
}

static BOOLEAN AnyMemory(const void *c, ULONGLONG b, ULONGLONG n) { (void)c; (void)b; (void)n; return TRUE; }
static BOOLEAN OwnWindow(const void *c, ULONGLONG b, ULONGLONG n)
{
    (void)c;
    return (BOOLEAN)(b >= 0x50002000UL && b + n <= 0x50003020UL);
}

static int Eval(const char *path, BOOLEAN writes, ULONGLONG *value)
{
    AML_RESTRICTION scope;
    AML_VAL out;
    int r;
    memset(&scope, 0, sizeof(scope));
    scope.MemoryRange = AnyMemory;
    scope.WriteRange = OwnWindow;
    scope.AllowWrites = writes;
    AmlBeginRestricted(&scope);
    r = AmlEval(path, NULL, 0, &out);
    if (value) { *value = 0; if (r == AML_OK) AmlAsInt(&out, value); }
    AmlFree(&out);
    return AmlEndRestricted() ? AML_BLOCKED : r;
}

static void Prepare(void)
{
    AML_RESTRICTION scope;
    memset(&scope, 0, sizeof(scope));
    scope.MemoryRange = AnyMemory;
    AmlBeginRestricted(&scope);
    AmlPrepareHid();
    AmlEndRestricted();
}

#define TCH "_SB_.PCI0.SA8_.TCH0"
static char SeenHid[16], SeenPath[AML_PATH];
static int Seen;
static int Walk(const char *path, const char *hid, const char *cid, void *ctx)
{
    (void)ctx;
    if (!strcmp(cid, "PNP0C50") || !strcmp(hid, "PNP0C50")) {
        Seen++;
        strcpy(SeenHid, hid);
        strcpy(SeenPath, path);
    }
    return TRUE;
}

static int Dsm(ULONGLONG *reg)
{
    static UCHAR uuid[16] = { 0xF7, 0xF6, 0xDF, 0x3C, 0x67, 0x42, 0x55, 0x45,
                              0xAD, 0x05, 0xB3, 0x0A, 0x3D, 0x89, 0x38, 0xDE };
    AML_VAL args[4], out;
    int r;
    memset(args, 0, sizeof(args));
    args[0].Kind = AMLV_BUF;
    args[0].Buf = uuid;
    args[0].Len = 16;
    AmlSetInt(&args[1], 1);
    AmlSetInt(&args[2], 1);
    args[3].Kind = AMLV_PKG;
    r = AmlEvalMethod(TCH, "_DSM", args, 4, &out);
    *reg = 0;
    if (r == AML_OK) AmlAsInt(&out, reg);
    AmlFree(&out);
    return r;
}

static void TestDevice(const char *what)
{
    AML_CRS crs;
    AML_VAL out;
    ULONGLONG v = 0;
    char text[120];
    int r;

    Prepare();
    Seen = 0;
    AmlForEachDevice(Walk, NULL);
    sprintf(text, "%s: one HID device, named by its _INI", what);
    chk(Seen == 1 && !strcmp(SeenHid, "RDCT0020") && !strcmp(SeenPath, TCH), text);
    sprintf(text, "%s: _STA follows a name set from the answers of _OSI", what);
    chk(Eval(TCH "._STA", FALSE, &v) == AML_OK && v == 15, text);
    r = AmlEvalMethod(TCH, "_CRS", NULL, 0, &out);
    memset(&crs, 0, sizeof(crs));
    if (r == AML_OK) AmlParseCrs(&out, &crs);
    AmlFree(&out);
    sprintf(text, "%s: _CRS built at run time holds the address of _INI", what);
    chk(crs.NI2c == 1 && crs.I2c[0].Addr == 0x2C && crs.I2c[0].Speed == 400000 &&
        !strcmp(AmlResourcePath(TCH, crs.I2c[0].Ctrl), "_SB_.PCI0.SA8_"), text);
    sprintf(text, "%s: _DSM gives the register", what);
    chk(Dsm(&v) == AML_OK && v == 0x20, text);
}

static void TestLoading(void)
{
    ULONGLONG v;

    chk(!strcmp(AmlPciDevicePath(0, 0x15, 0), "_SB_.PCI0.SA8_"), "a controller with an _ADR method has its route");
    chk(Eval("AFTR", FALSE, &v) == AML_OK && v == 0x33 && AmlHasObject("_SB_.PCI0", "EC0_"),
        "a term that cannot run does not lose the rest of the table");
    chk(Eval("ONE1", FALSE, &v) == AML_OK && v == 0x11 && Eval("TWO2", FALSE, &v) == AML_OK && v == 0x22,
        "both branches are entered when the predicate cannot be read");
    chk(Eval("RDUB", FALSE, &v) == AML_FAIL, "a store below such a predicate leaves no known value");
    chk(Eval("RSUR", FALSE, &v) == AML_FAIL, "the target of a store that failed has no known value");
    chk(!OtherMaps && !PortReads && !PortWrites, "loading touches neither ports nor chipset registers");
}

static void TestEvaluation(void)
{
    AML_VAL out;
    ULONGLONG v;
    int shadows;

    chk(AmlEval("MATH", NULL, 0, &out) == AML_OK && out.Kind == AMLV_BUF && out.Len == 4 &&
        out.Buf[0] == 0 && out.Buf[1] == 0xBB && out.Buf[2] == 0xAA && out.Buf[3] == 4,
        "Break, Continue, Divide and fields over a local buffer");
    AmlFree(&out);
    chk(Eval("REFB", FALSE, &v) == AML_OK && v == 0x7E, "a method changes the buffer it was handed");
    chk(Eval("WIDE", FALSE, &v) == AML_OK && v == (ULONGLONG)16 << 32, "integers have 64 bits from revision 2");
    memset(Memory, 0, sizeof(Memory));
    Memory[0x2004] = 1;
    chk(Eval("WCAP", FALSE, &v) == AML_OK && v == 0x5B && Memory[0x2004] == 1 && !Memory[0x2005] && !PortWrites,
        "captured writes are seen by the method and not by the hardware");
    shadows = g_NShadow;
    chk(Eval("WTWO", TRUE, &v) == AML_BLOCKED && !Memory[0x3000] && Eval("CNT0", FALSE, &v) == AML_OK && !v,
        "a refused write stops a method before its first write");
    chk(Eval("WONE", TRUE, &v) == AML_OK && v == 0x66 && Memory[0x3004] == 0x66 &&
        Eval("CNT0", FALSE, &v) == AML_OK && v == 1 && g_NShadow <= shadows, "an allowed method runs once for the hardware and for its names");
    chk(Eval("WMTX", TRUE, &v) == AML_BLOCKED && !Memory[0x3000], "no hardware write under a mutex");
    chk(Eval("WLCK", TRUE, &v) == AML_BLOCKED && !Memory[0x2000], "no hardware write to a field with the Lock rule");
    chk(Eval("WGLK", TRUE, &v) == AML_BLOCKED && Eval("WGLK", FALSE, &v) == AML_BLOCKED, "the Global Lock is refused");
    chk(Eval("WSMI", TRUE, &v) == AML_BLOCKED && Eval("WSMI", FALSE, &v) == AML_BLOCKED && !PortWrites,
        "a port that calls the firmware is refused");
    chk(Eval("RDEC", FALSE, &v) == AML_FAIL && !PortReads, "the embedded controller is never read");
}

static void TestBounds(void)
{
    ULONGLONG v;

    Slept = 0;
    chk(Eval("POLL", FALSE, &v) == AML_FAIL && !Slept, "a wait for a register ends without sleeping when captured");
    chk(Eval("POLL", TRUE, &v) != AML_OK && Slept <= 1000, "a wait for a register ends within a second");
    chk(Eval("SPIN", FALSE, &v) == AML_FAIL, "an endless loop ends");
    {
        AML_VAL arg, out;
        AmlSetInt(&arg, 0);
        chk(AmlEval("SELF", &arg, 1, &out) == AML_FAIL, "endless recursion ends");
        AmlFree(&out);
    }
    chk(Eval("GROW", FALSE, &v) == AML_FAIL && !g_Runs, "a growing buffer ends");
    chk(Eval(TCH "._STA", FALSE, &v) == AML_OK && v == 15, "the interpreter works on after each of them");
}

static ULONG Random = 1;
static ULONG Next(void)
{
    Random = Random * 1103515245UL + 12345;
    return (Random >> 16) & 0x7FFF;
}

/* Copies with exactly the length of the table, so that a checked heap finds
   a read behind it. */
static void TestDamaged(void)
{
    ULONG n, bad = 0, i, k;

    for (n = 36; n < sizeof(RealSsdt) + 200; n++) {
        ULONG len = n < sizeof(RealSsdt) ? n : sizeof(RealSsdt);
        ULONG dlen = n < sizeof(RealDsdt) ? n : sizeof(RealDsdt);
        UCHAR *s = (UCHAR *)malloc(len), *d = (UCHAR *)malloc(dlen);
        AML_VAL out;

        memcpy(s, RealSsdt, len);
        memcpy(d, RealDsdt, dlen);
        if (n >= sizeof(RealSsdt)) {
            for (i = 0; i < 1 + n % 6; i++) {
                k = 36 + Next() % (len - 36);
                s[k] = (UCHAR)Next();
                k = 36 + Next() % (dlen - 36);
                d[k] = (UCHAR)(d[k] ^ (1 << (Next() & 7)));
            }
        }
        Load(d, dlen, s, len);
        Prepare();
        AmlForEachDevice(Walk, NULL);
        AmlEval(TCH "._CRS", NULL, 0, &out);
        AmlFree(&out);
        AmlEval("MATH", NULL, 0, &out);
        AmlFree(&out);
        AmlShutdown();
        if (Live || g_Mem || g_Runs || g_Nodes.Count) bad++;
        free(s);
        free(d);
    }
    chk(!bad && !PortReads && !PortWrites, "shortened and altered tables end, touch no port and give all memory back");
    for (n = 1; n < 400; n++) {
        AML_VAL out;
        FailAt = n;
        Load(RealDsdt, sizeof(RealDsdt), RealSsdt, sizeof(RealSsdt));
        Prepare();
        AmlEval(TCH "._CRS", NULL, 0, &out);
        AmlFree(&out);
        FailAt = 0;
        AmlShutdown();
        if (Live || g_Mem || g_Runs) bad++;
    }
    chk(!bad, "a refused allocation at any place loses no memory");
}

/* Tables no compiler makes, built here byte by byte. */
static UCHAR *Built;
static ULONG BuiltLen;
#define BUILT_MAX 0x200000UL
static void Put(const char *bytes, ULONG n)
{
    memcpy(Built + BuiltLen, bytes, n);
    BuiltLen += n;
}
#define PUT(s) Put(s, sizeof(s) - 1)
static ULONG Open(void)                               /* four bytes of length */
{
    BuiltLen += 4;
    return BuiltLen - 4;
}
static void Close(ULONG at)
{
    ULONG n = BuiltLen - at;
    Built[at] = (UCHAR)(0xC0 | (n & 15));
    Built[at + 1] = (UCHAR)(n >> 4);
    Built[at + 2] = (UCHAR)(n >> 12);
    Built[at + 3] = (UCHAR)(n >> 20);
}
static void NewTable(void)
{
    if (!Built) Built = (UCHAR *)malloc(BUILT_MAX);
    memset(Built, 0, 36);
    Built[8] = 2;
    BuiltLen = 36;
}
static void LoadBuilt(void)
{
    static UCHAR none[37];
    none[8] = 2;
    none[36] = 0xA3;                                  /* Noop */
    Load(Built, BuiltLen, none, sizeof(none));
}

/* OperationRegion (CMOS, SystemIO, 0x70, 2) Field (CMOS, ByteAcc) { XIO_, 8 } */
static void PutPort(void)
{
    ULONG at;
    PUT("\x5B\x80" "CMOS\x01\x0A\x70\x0A\x02\x5B\x81");
    at = Open();
    PUT("CMOS\x01XIO_\x08");
    Close(at);
}

static void TestSwitchedOff(void)
{
    AML_VAL out;

    AmlSwitch = 0;
    Load(RealDsdt, sizeof(RealDsdt), RealSsdt, sizeof(RealSsdt));
    chk(!strcmp(AmlResourcePath("", "\\_SB.PCI0.SA8"), "") && !strcmp(AmlResourcePath("_SB_.PCI0", "SA8"), "") &&
        !strcmp(AmlResourcePath("", "SA8"), "") && !strcmp(AmlPciDevicePath(0, 0x15, 0), "") &&
        !strcmp(AmlDevicePath(RealDsdt + 40), "") && !AmlHasObject("_SB_", "PCI0") &&
        AmlEval("MATH", NULL, 0, &out) != AML_OK, "switched off: every question has an empty answer");
    Prepare();
    AmlSwitch = 1;
    AmlShutdown();
    FailAt = 1;                                       /* the first allocation is the name pool */
    Load(RealDsdt, sizeof(RealDsdt), RealSsdt, sizeof(RealSsdt));
    FailAt = 0;
    chk(!strcmp(AmlResourcePath("", "\\_SB.PCI0.SA8"), ""), "no memory for names: no route and no fault");
    AmlShutdown();
}

static void TestNesting(void)
{
    static const char kinds[] = { 0x11, 0x13 };
    ULONG k, i, n = 200000;
    ULONG *at = (ULONG *)malloc(n * sizeof(ULONG));
    ULONGLONG v;
    AML_CRS crs;

    for (k = 0; k < 2; k++) {
        NewTable();
        PUT("\x08" "DEEP");
        for (i = 0; i < n; i++) {
            Built[BuiltLen++] = (UCHAR)kinds[k];
            at[i] = Open();
        }
        PUT("\x01");
        while (i--) Close(at[i]);
        PUT("\x5B\x82");
        at[0] = Open();
        PUT("DEVX\x08_CRS");
        for (i = 1; i < 100000; i++) {
            Built[BuiltLen++] = (UCHAR)kinds[k];
            at[i] = Open();
        }
        PUT("\x01");
        while (i--) Close(at[i]);
        LoadBuilt();
        chk(Eval("DEEP", FALSE, &v) != AML_OK && !AmlStaticCrs("DEVX", &crs),
            k ? "a VarPackage in the size of a VarPackage is no data" : "a Buffer in the size of a Buffer is no data");
    }
    /* the constants stay allowed */
    NewTable();
    PUT("\x08" "SIZE\x11\x05\x0A\x02\x05\x06\x08" "SIZW\x11\x05\x0B\x02\x00\x05");
    LoadBuilt();
    {
        AML_VAL a, b;
        chk(AmlEval("SIZE", NULL, 0, &a) == AML_OK && a.Len == 2 && a.Buf[1] == 6 &&
            AmlEval("SIZW", NULL, 0, &b) == AML_OK && b.Len == 2 && b.Buf[0] == 5 && b.Buf[1] == 0,
            "a buffer with a number as its size is read");
        AmlFree(&a);
        AmlFree(&b);
    }
    free(at);
}

/* Name (_CRS, <I2cSerialBus 0x2C>), a field over its address, and stores under
   a predicate that reads a port. */
static void TestUnknownNames(void)
{
    static const char crs[] = "\x8E\x11\x00\x01\x00\x01\x02\x00\x00\x01\x06\x00\x80\x1A\x06\x00\x2C\x00"
                              "\\\x00\x79\x00";
    ULONG dev, at, buf, pass;
    ULONGLONG v;
    AML_CRS got;
    AML_VAL out;

    for (pass = 0; pass < 2; pass++) {
        NewTable();
        PutPort();
        PUT("\x5B\x82");
        dev = Open();
        PUT("DEVX\x08_ADR\x0A\x15\x08_STA\x0A\x0F\x08_CRS\x11");
        buf = Open();
        PUT("\x0A\x16");
        Put(crs, 22);
        Close(buf);
        PUT("\x8B_CRS\x0A\x10" "BADR");
        if (pass) {
            PUT("\xA0");
            at = Open();
            PUT("XIO_\x70\x0A\x15" "BADR\x70\x00_STA\x70\x00_ADR");
            Close(at);
        }
        Close(dev);
        LoadBuilt();
        memset(&got, 0, sizeof(got));
        if (!pass) {
            chk(AmlStaticCrs("DEVX", &got) && got.NI2c == 1 && got.I2c[0].Addr == 0x2C &&
                Eval("DEVX._STA", FALSE, &v) == AML_OK && v == 15 && Eval("DEVX._ADR", FALSE, &v) == AML_OK && v == 0x15,
                "names without a doubtful store are read");
            continue;
        }
        chk(!AmlStaticCrs("DEVX", &got), "an address that may have been replaced is not taken from the table");
        chk(AmlEval("DEVX._CRS", NULL, 0, &out) == AML_FAIL, "nor by reading the name");
        AmlFree(&out);
        chk(Eval("DEVX._STA", FALSE, &v) == AML_FAIL, "a doubtful _STA is a failure, not an absent device");
        chk(Eval("DEVX._ADR", FALSE, &v) == AML_FAIL, "a doubtful _ADR is a failure, not device 0");
    }
}

static void TestDeviceAsArgument(void)
{
    ULONG at, dev, i, bad = 0;
    static const char ops[][3] = { "\x5B\x82", "\x10", "\x5B\x85" };

    for (i = 0; i < 3; i++) {
        int k;
        NewTable();
        PUT("\x14");
        at = Open();
        PUT("FOO_\x01\xA3");
        Close(at);
        PUT("FOO_");
        Put(ops[i], i == 1 ? 1 : 2);
        dev = Open();
        PUT("DEVA\x08INNR\x01");
        Close(dev);
        PUT("\x08NAM1\x01\x08NAM2\x01\x08NAM3\x01");
        LoadBuilt();
        for (k = 0; k < g_Devs.Count; k++) if (!IsDevice(DevAt(k)->Node)) bad++;
        for (k = 0; k < g_Bodies.Count; k++) if (!IsDevice(BodyAt(k)->Node)) bad++;
        AmlDevicePath(Built + 60);
        AmlPciDevicePath(0, 1, 0);
        AmlForEachDevice(Walk, NULL);
    }
    chk(!bad, "a Device as the argument of a call leaves no record of a device that is gone");
}

/* While (One) { Store (<field of 131072 bits>, Local0) Increment (CNTR) } */
static void TestLongFields(void)
{
    ULONG at, loop, way;
    ULONGLONG v, n;

    for (way = 0; way < 2; way++) {
        NewTable();
        PUT("\x08" "CNTR\x0B\x00\x00\x14");
        at = Open();
        PUT("BIGL\x00\x70\x11\x05\x0B\x00\x40\x00\x61\x5B\x13\x61\x00\x0C\x00\x00\x02\x00" "BIGF\xA2");
        loop = Open();
        if (way) PUT("\x01\x70\x01" "BIGF\x75" "CNTR");
        else PUT("\x01\x70" "BIGF\x60\x75" "CNTR");
        Close(loop);
        Close(at);
        LoadBuilt();
        chk(Eval("BIGL", FALSE, &v) == AML_FAIL && Eval("CNTR", FALSE, &n) == AML_OK && n && n < 200,
            way ? "writes of a long field use up the steps" : "reads of a long field use up the steps");
    }
}

/* OperationRegion (<name>, SystemMemory, address, length) Field { <list> } */
static void PutMemory(const char *region, ULONG address, ULONG length, const char *list, ULONG n)
{
    ULONG at, i;
    PUT("\x5B\x80");
    Put(region, 4);
    PUT("\x00\x0C");
    for (i = 0; i < 32; i += 8) Built[BuiltLen++] = (UCHAR)(address >> i);
    PUT("\x0C");
    for (i = 0; i < 32; i += 8) Built[BuiltLen++] = (UCHAR)(length >> i);
    PUT("\x5B\x81");
    at = Open();
    Put(region, 4);
    PUT("\x01");
    Put(list, n);
    Close(at);
}
static void PutMethod(const char *name, const char *body, ULONG n)
{
    ULONG at;
    PUT("\x14");
    at = Open();
    Put(name, 4);
    PUT("\x00");
    Put(body, n);
    Close(at);
}
#define METHOD(name, body) PutMethod(name, body, sizeof(body) - 1)
#define MEMORY(name, address, length, list) PutMemory(name, address, length, list, sizeof(list) - 1)

/* Region operands that need an evaluation which needs another one. */
static void TestRunDepth(void)
{
    ULONGLONG v;
    ULONG i, at;
    char name[5];

    NewTable();
    for (i = 0; i < 4; i++) {
        /* OperationRegion (RGNi, SystemMemory, <FLDi-1, or a number>, 4) Field { FLDi, 32 } */
        sprintf(name, "RGN%u", (unsigned)i);
        PUT("\x5B\x80");
        Put(name, 4);
        PUT("\x00");
        if (i) {
            sprintf(name, "FLD%u", (unsigned)i - 1);
            Put(name, 4);
        } else {
            PUT("\x0C\x00\x00\x00\x50");
        }
        PUT("\x0A\x04\x5B\x81");
        at = Open();
        sprintf(name, "RGN%u", (unsigned)i);
        Put(name, 4);
        PUT("\x03");
        sprintf(name, "FLD%u", (unsigned)i);
        Put(name, 4);
        PUT("\x20");
        Close(at);
    }
    memset(Memory, 0, sizeof(Memory));
    Memory[1] = 0x01; Memory[3] = 0x50;               /* FLD0 = 0x50000100 */
    Memory[0x100] = 0x77;
    LoadBuilt();
    chk(Eval("FLD1", FALSE, &v) == AML_OK && v == 0x77, "a region at an address another region holds");

    /* The first one is out of reach while loading, so that the operands of the
       others wait for a method. */
    NewTable();
    MEMORY("RGN0", 0xE1000000UL, 4, "FLD0\x20");
    PUT("\x5B\x80RGN1\x00" "FLD0\x0A\x04\x5B\x81\x0BRGN1\x03" "FLD1\x20");
    PUT("\x5B\x80RGN2\x00" "FLD1\x0A\x04\x5B\x81\x0BRGN2\x03" "FLD2\x20");
    Memory[0x4000 + 1] = 0x01; Memory[0x4000 + 3] = 0x50;
    Memory[0x100] = 0; Memory[0x101] = 0x02; Memory[0x103] = 0x50;
    Memory[0x200] = 0x78;
    LoadBuilt();
    chk(Eval("FLD2", FALSE, &v) != AML_OK && !g_Runs, "an evaluation inside an evaluation starts no third one");
    chk(Eval("FLD1", FALSE, &v) == AML_OK && v == 0x50000200UL && Eval("FLD2", FALSE, &v) == AML_OK && v == 0x78,
        "what one level can read is read");
}

/* Each guard between a captured write and the hardware. */
static void TestWriteGuards(void)
{
    static const char pin[] = "\x8C\x20\x00\x01\x01\x01\x00\x02\x00\x00\x00\x00\x00\x00\x17\x00\x00\x19\x00"
                              "\x23\x00\x00\x00\x07\x00\\_SB.GPI0\x00\x79\x00";
    ULONG at, buf;
    ULONGLONG v;

    NewTable();
    PUT("\x5B\x80" "GPOR\x08\x00\x01\x5B\x81");
    at = Open();
    PUT("GPOR\x01\x02\x11");
    buf = Open();
    PUT("\x0A\x25");
    Put(pin, 37);
    Close(buf);
    PUT("PINF\x01");
    Close(at);
    METHOD("PSET", "\x70\x01PINF\xA4\x0A\x44");
    METHOD("PGET", "\xA4PINF");
    MEMORY("RAWR", 0x50002000UL, 0x20, "NIBL\x04NIBH\x04REGA\x08INDX\x08" "DATA\x08" "BNKS\x08" "BNKD\x08");
    PUT("\x5B\x86");
    at = Open();
    PUT("INDX" "DATA\x01\x00\x08IDXF\x08");
    Close(at);
    PUT("\x5B\x87");
    at = Open();
    PUT("RAWR" "BNKS\x01\x01\x00\x28" "BNKF\x08");
    Close(at);
    METHOD("CAPN", "\x70\x00NIBL\x70\x0A\x05REGA\xA4NIBL");
    METHOD("REAN", "\x70\x0A\x03NIBH\x7DREGA\x01REGA\xA4\x01");
    METHOD("CAPI", "\x70\x01IDXF\xA4\x01");
    METHOD("RDIX", "\xA4IDXF");
    METHOD("CAPB", "\x70\x01" "BNKF\xA4\x01");
    LoadBuilt();
    PinSets = 0;
    PinLevel = 0;
    chk(Eval("PSET", FALSE, &v) != AML_OK && Eval("PSET", TRUE, &v) != AML_OK && Eval("PGET", FALSE, &v) != AML_OK &&
        !PinSets && PinAsked < 0, "a GeneralPurposeIO field is refused, also with write permission");
    memset(Memory, 0, sizeof(Memory));
    Memory[0x2000] = 0xA5;
    Memory[0x2001] = 0xF0;
    Memory[0x2005] = 0x99;
    chk(Eval("CAPN", FALSE, &v) == AML_OK && !v && Memory[0x2000] == 0xA5 && Memory[0x2001] == 0xF0,
        "captured writes to the controller stay in the interpreter");
    chk(Eval("REAN", TRUE, &v) == AML_OK && Memory[0x2000] == 0x35 && Memory[0x2001] == 0xF1,
        "a real write starts from the hardware, not from a captured write");
    chk(Eval("CAPI", FALSE, &v) == AML_BLOCKED && Eval("RDIX", FALSE, &v) == AML_BLOCKED &&
        !Memory[0x2002] && !Memory[0x2003], "an index register is not used while writes are captured");
    chk(Eval("CAPB", FALSE, &v) != AML_OK && Eval("CAPB", TRUE, &v) != AML_OK && !Memory[0x2004] && Memory[0x2005] == 0x99,
        "a BankField is refused");
}

static void TestTwoDefinitions(void)
{
    ULONG at;
    ULONGLONG v;

    NewTable();
    PutPort();
    PUT("\x08SURE\x0A\x07\xA0");
    at = Open();
    PUT("XIO_\x08" "BADR\x0A\x15\x08SURE\x0A\x08\x08LONE\x0A\x09");
    METHOD("MBOT", "\xA4\x01");
    Close(at);
    PUT("\xA1");
    at = Open();
    PUT("\x08" "BADR\x0A\x2C\x08SURE\x0A\x08");
    METHOD("MBOT", "\xA4\x0A\x02");
    Close(at);
    PUT("\x08LAST\x0A\x55");
    METHOD("UMBT", "\xA4MBOT");
    LoadBuilt();
    chk(Eval("BADR", FALSE, &v) != AML_OK && Eval("MBOT", FALSE, &v) != AML_OK && Eval("UMBT", FALSE, &v) != AML_OK,
        "a name with a definition in each undecided branch has no value");
    chk(Eval("SURE", FALSE, &v) == AML_OK && v == 7 && Eval("LONE", FALSE, &v) == AML_OK && v == 9 &&
        Eval("LAST", FALSE, &v) == AML_OK && v == 0x55, "the names beside it keep theirs");
}

/* The same when the name is known before: declared External, or made by the
   Scope term of another table. */
static void TestTwoDefinitionsDeclared(void)
{
    ULONG at, i;
    ULONGLONG v;

    NewTable();
    PutPort();
    PUT("\x15" "BADR\x01\x00\x15" "ONCE\x01\x00\x15SURE\x01\x00");
    PUT("\x10");
    at = Open();
    PUT("\x2ESCP1NONE");                               /* makes SCP1 */
    Close(at);
    for (i = 0; i < 2; i++) {
        Built[BuiltLen++] = (UCHAR)(i ? 0xA1 : 0xA0);
        at = Open();
        if (!i) PUT("XIO_");
        PUT("\x08" "BADR\x0A");
        Built[BuiltLen++] = (UCHAR)(i ? 0x2C : 0x15);
        PUT("\x08SCP1\x0A");
        Built[BuiltLen++] = (UCHAR)(i ? 0x2C : 0x15);
        if (!i) PUT("\x08" "ONCE\x0A\x09");
        Close(at);
    }
    PUT("\x08SURE\x0A\x07");
    LoadBuilt();
    chk(Eval("BADR", FALSE, &v) != AML_OK, "a declared name with a definition in each undecided branch has no value");
    chk(Eval("SCP1", FALSE, &v) != AML_OK, "nor has one a Scope term made");
    chk(Eval("ONCE", FALSE, &v) == AML_OK && v == 9 && Eval("SURE", FALSE, &v) == AML_OK && v == 7,
        "a declared name with one definition has its value");
}

/* A definition in the DSDT goes before one in an SSDT that is listed first. */
static void TestOrder(void)
{
    static UCHAR ssdt[64];
    ULONG n;
    ULONGLONG v;

    NewTable();
    PUT("\x08" "DUPL\x0A\x02");
    n = BuiltLen;
    memcpy(ssdt, Built, n);
    NewTable();
    PUT("\x08" "DUPL\x0A\x03");
    METHOD("SLOW", "\x5B\x22\x0B\x88\x13\x5B\x22\x0B\x88\x13\x5B\x22\x0B\x88\x13"
                   "\x5B\x22\x0B\x88\x13\x5B\x22\x0B\x88\x13\x5B\x22\x0B\x88\x13"
                   "\x5B\x22\x0B\x88\x13\x5B\x22\x0B\x88\x13\x5B\x22\x0B\x88\x13\xA4\x01");  /* Sleep (5000) nine times */
    Load(Built, BuiltLen, ssdt, n);
    chk(Eval("DUPL", FALSE, &v) == AML_OK && v == 3, "the DSDT is loaded first");
    Slept = 0;
    chk(Eval("SLOW", TRUE, &v) != AML_OK && Slept <= 1000, "long delays end a method");
}

/* Firmware that writes long logs. */
static void TestLogs(void)
{
    static const char names[][5] = { "LOG0", "LOG1", "LOG2", "LOG3" };
    ULONG at, i, k, bad = 0;
    ULONGLONG v;
    char text[16];

    NewTable();
    /* 40000 bits, and four times 12000 */
    MEMORY("LOGR", 0x50004000UL, 0x3000, "LOGF\x80\xC4\x09");
    for (i = 0; i < 4; i++) {
        sprintf(text, "LGR%u", (unsigned)i);
        PUT("\x5B\x80");
        Put(text, 4);
        PUT("\x00\x0C\x00");
        Built[BuiltLen++] = (UCHAR)(0x40 + i * 8);
        PUT("\x00\x50\x0B\x00\x08\x5B\x81");
        at = Open();
        Put(text, 4);
        PUT("\x01");
        sprintf(text, "LGF%u", (unsigned)i);
        Put(text, 4);
        PUT("\x80\xEE\x02");
        Close(at);
    }
    PUT("\x5B\x82");
    at = Open();
    PUT("BIGD");
    METHOD("_INI", "\x70\x11\x05\x0B\x88\x13\xFFLOGF");
    Close(at);
    for (i = 0; i < 4; i++) {
        PUT("\x14");
        at = Open();
        Put(names[i], 4);
        PUT("\x00\x70\x11\x05\x0B\xDC\x05\x01LGF");
        Built[BuiltLen++] = (UCHAR)('0' + i);
        PUT("\xA4\x0A\x21");
        Close(at);
    }
    LoadBuilt();
    Prepare();
    chk(!g_NShadow, "an _INI that fills the store for captured writes gives the room back");
    for (k = 0; k < 3; k++) for (i = 0; i < 4; i++)
        if (Eval(names[i], FALSE, &v) != AML_OK || v != 0x21) bad++;
    chk(!bad, "methods that write logs go on working");
}

int main(void)
{
    static UCHAR old[sizeof(RealDsdt)];
    ULONGLONG v;

    Load(RealDsdt, sizeof(RealDsdt), RealSsdt, sizeof(RealSsdt));
    TestLoading();
    TestDevice("first load");
    TestDevice("asked again");
    TestEvaluation();
    TestBounds();
    Load(RealDsdt, sizeof(RealDsdt), RealSsdt, sizeof(RealSsdt));
    TestDevice("second load");
    memcpy(old, RealDsdt, sizeof(old));
    old[8] = 1;
    Load(old, sizeof(old), RealSsdt, sizeof(RealSsdt));
    chk(Eval("WIDE", FALSE, &v) == AML_OK && v == 0, "integers have 32 bits before revision 2");
    AmlShutdown();
    chk(!Live, "shutdown gives all memory back");
    TestDamaged();
    TestSwitchedOff();
    TestNesting();
    TestUnknownNames();
    TestDeviceAsArgument();
    TestLongFields();
    TestRunDepth();
    TestWriteGuards();
    TestTwoDefinitions();
    TestTwoDefinitionsDeclared();
    TestLogs();
    TestOrder();
    AmlShutdown();
    chk(!Live && !g_Mem && !g_Runs, "the built tables give all memory back");
    printf("RESULT tamlreal %s (%d checks)\n", fails ? "FAIL" : "PASS", checks);
    return fails ? 1 : 0;
}
