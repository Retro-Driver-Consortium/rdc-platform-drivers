/*
 * taml.c - host test of the AML interpreter (src/aml.c) and the GPIO resolver
 * (src/gpio.c) against hand-built ACPI tables and a fake MMIO / IO space.
 * No iasl or QEMU needed: the AML is assembled here (the few opcodes the test
 * exercises), the firmware memory the methods touch is a plain array.
 *
 *   gcc -m32 -w -DUSB_HARNESS -I../../src taml.c ../../src/gpio.c -o /tmp/taml && /tmp/taml
 *
 * Covered: _STA (present / absent), conditional _CRS (returns one of two
 * ResourceTemplates by a firmware "touch pad type" field), _DSM returning the
 * descriptor register from a Package, _PS0 writing a SystemMemory field, a
 * While loop with a method call and arithmetic, and the GPIO resolver /
 * set / get against a fake pinctrl controller.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "winusbnt.h"
#include "aml.h"
#include "gpio.h"
#include "acpi.h"
#include "aml.c"                   /* check the private value copy on allocation failure */

/* ------------------------------------------------------------------ */
/* OS stubs                                                             */
/* ------------------------------------------------------------------ */
void  UsbMemSet(void *d, int v, ULONG n) { memset(d, v, n); }
void  UsbMemCpy(void *d, const void *s, ULONG n) { memcpy(d, s, n); }
int   UsbMemCmp(const void *a, const void *b, ULONG n) { return memcmp(a, b, n); }
static int g_fail_alloc, g_poison_alloc;
void *OsAlloc(ULONG n)
{
    void *p;
    if (g_fail_alloc && --g_fail_alloc == 0) return NULL;
    p = malloc(n ? n : 1);
    if (p) memset(p, g_poison_alloc ? 0xA5 : 0, n ? n : 1);
    return p;
}
void  OsFree(void *p) { free(p); }
void  OsStallUs(ULONG u) { (void)u; }
void  OsSleepMs(ULONG m) { (void)m; }
ULONG OsTimeMs(void) { return 0; }
ULONG UsbDebugLevel = 0;

int verbose;
void UsbLog(ULONG lvl, const char *fmt, ...)
{
    va_list ap;
    if (!verbose && lvl > LOG_INFO) return;
    if (!verbose) return;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

/* fake physical memory window [BASE, BASE+SIZE) */
#define FBASE 0x50000000UL
#define FSIZE 0x10000
static unsigned char g_mem[FSIZE];
static ULONG g_map_len, g_unmap_len;
static ULONG g_policy_base, g_policy_len, g_reject_range;
static int g_fail_gpio_policy, g_pci_reads;

BOOLEAN I2cAllowAmlMemory(const void *context, ULONGLONG base, ULONGLONG length)
{
    (void)context; (void)base; (void)length;
    return !g_fail_gpio_policy;
}

static BOOLEAN AllowGpioClaim;
static int GpioClaims;
static BOOLEAN TestGpioClaim(ULONG Base, ULONG Length)
{
    if (Base == FBASE + 0x1000 && Length == 0x1000) GpioClaims++;
    return AllowGpioClaim;
}

static BOOLEAN ApproveRead(const void *context, ULONGLONG base, ULONGLONG length)
{
    (void)context;
    g_policy_base = (ULONG)base;
    g_policy_len = (ULONG)length;
    return (BOOLEAN)(base != g_reject_range && base >= FBASE && base < FBASE + FSIZE && length <= FBASE + FSIZE - base);
}
void *OsMapMmio(UCHAR bus, ULONG phys, ULONG len)
{
    (void)bus; g_map_len = len;
    if (phys >= FBASE && phys < FBASE + FSIZE) return &g_mem[phys - FBASE];
    return NULL;
}
void OsUnmapMmio(void *va, ULONG len) { (void)va; g_unmap_len = len; }

static unsigned char g_io[0x10000];
UCHAR  OsIn8(ULONG p) { return g_io[p & 0xFFFF]; }
USHORT OsIn16(ULONG p) { return g_io[p & 0xFFFF] | (g_io[(p + 1) & 0xFFFF] << 8); }
ULONG  OsIn32(ULONG p) { return OsIn16(p) | ((ULONG)OsIn16(p + 2) << 16); }
void   OsOut8(ULONG p, UCHAR v) { g_io[p & 0xFFFF] = v; }
void   OsOut16(ULONG p, USHORT v) { g_io[p & 0xFFFF] = (UCHAR)v; g_io[(p + 1) & 0xFFFF] = (UCHAR)(v >> 8); }
void   OsOut32(ULONG p, ULONG v) { OsOut16(p, (USHORT)v); OsOut16(p + 2, (USHORT)(v >> 16)); }
ULONG  OsPciRead(UCHAR b, UCHAR d, UCHAR f, ULONG o, int s) { (void)b;(void)d;(void)f;(void)o;(void)s; g_pci_reads++; return 0xFFFFFFFF; }
void   OsPciWrite(UCHAR b, UCHAR d, UCHAR f, ULONG o, ULONG v, int s) { (void)b;(void)d;(void)f;(void)o;(void)v;(void)s; }

static ULONG g_aml = 1, g_gpio = 1;
ULONG OsGetConfig(const char *name, ULONG def)
{
    if (!strcmp(name, "I2cHidAml")) return g_aml;
    if (!strcmp(name, "I2cHidGpio")) return g_gpio;
    return def;
}

/* ------------------------------------------------------------------ */
/* ACPI table hook (one hand-built SSDT)                                */
/* ------------------------------------------------------------------ */
static ACPI_TABLE g_table;
static int g_have;
int AcpiInit(void) { return g_have; }
const ACPI_TABLE *AcpiTable(int i) { return (i == 0 && g_have) ? &g_table : NULL; }

/* ------------------------------------------------------------------ */
/* tiny AML assembler                                                   */
/* ------------------------------------------------------------------ */
typedef struct { unsigned char d[4096]; int n; } Buf;
static void a1(Buf *b, int v) { b->d[b->n++] = (unsigned char)v; }
static void ad(Buf *b, const void *p, int n) { memcpy(b->d + b->n, p, n); b->n += n; }
static void astr(Buf *b, const char *s) { ad(b, s, (int)strlen(s) + 1); }   /* incl NUL */
static void aname(Buf *b, const char *s) { ad(b, s, 4); }

static int enc_pkglen(unsigned char *o, int content)
{
    int k, v;
    for (k = 1; k <= 4; k++) {
        v = content + k;
        if (k == 1) { if (v < 64) { o[0] = v; return 1; } continue; }
        if (v < (1 << (4 + 8 * (k - 1)))) {
            o[0] = ((k - 1) << 6) | (v & 0x0F);
            v >>= 4;
            { int i; for (i = 1; i < k; i++) { o[i] = v & 0xFF; v >>= 8; } }
            return k;
        }
    }
    return 0;
}

/* op + pkglen(body) + body */
static void wrap1(Buf *out, int op, Buf *body)
{
    unsigned char pl[4];
    int k = enc_pkglen(pl, body->n);
    a1(out, op);
    ad(out, pl, k);
    ad(out, body->d, body->n);
}
static void wrap2(Buf *out, int op0, int op1, Buf *body)
{
    unsigned char pl[4];
    int k = enc_pkglen(pl, body->n);
    a1(out, op0); a1(out, op1);
    ad(out, pl, k);
    ad(out, body->d, body->n);
}

static void aint(Buf *b, unsigned v)
{
    if (v == 0) a1(b, 0x00);
    else if (v == 1) a1(b, 0x01);
    else if (v <= 0xFF) { a1(b, 0x0A); a1(b, v); }
    else if (v <= 0xFFFF) { a1(b, 0x0B); a1(b, v); a1(b, v >> 8); }
    else { a1(b, 0x0C); a1(b, v); a1(b, v >> 8); a1(b, v >> 16); a1(b, v >> 24); }
}

/* Name(seg, <already-encoded object in ob>) */
static void o_name(Buf *b, const char *seg, Buf *ob)
{
    a1(b, 0x08); aname(b, seg); ad(b, ob->d, ob->n);
}

/* I2cSerialBus descriptor into b (source = a path string) */
static void d_i2c(Buf *b, unsigned addr, unsigned speed, const char *src)
{
    Buf d; d.n = 0;
    a1(&d, 2); a1(&d, 0); a1(&d, 1); a1(&d, 0x02); a1(&d, 0); a1(&d, 0); a1(&d, 1);
    a1(&d, 6); a1(&d, 0);                              /* type data length = 6 */
    a1(&d, speed); a1(&d, speed >> 8); a1(&d, speed >> 16); a1(&d, speed >> 24);
    a1(&d, addr); a1(&d, addr >> 8);
    astr(&d, src);
    a1(b, 0x8E); a1(b, d.n & 0xFF); a1(b, d.n >> 8); ad(b, d.d, d.n);
}

/* Memory32Fixed descriptor */
static void d_mem(Buf *b, unsigned base, unsigned len)
{
    a1(b, 0x86); a1(b, 9); a1(b, 0);                   /* tag, len=9 */
    a1(b, 1);                                          /* writeable */
    a1(b, base); a1(b, base >> 8); a1(b, base >> 16); a1(b, base >> 24);
    a1(b, len); a1(b, len >> 8); a1(b, len >> 16); a1(b, len >> 24);
}

/* a ResourceTemplate Buffer object containing descriptors already in rt */
static void o_resbuf(Buf *b, Buf *rt)
{
    Buf body; body.n = 0;
    Buf withend; withend.n = 0;
    ad(&withend, rt->d, rt->n);
    a1(&withend, 0x79); a1(&withend, 0x00);            /* EndTag */
    aint(&body, withend.n);                            /* buffer size */
    ad(&body, withend.d, withend.n);
    wrap1(b, 0x11, &body);                             /* Buffer */
}

/* ------------------------------------------------------------------ */
/* the test SSDT                                                        */
/* ------------------------------------------------------------------ */
static void build_table(void)
{
    Buf sb; sb.n = 0;        /* \_SB body */
    /* OperationRegion(NVSR, SystemMemory, 0x50002000, 0x10) */
    { Buf o; o.n = 0; a1(&o, 0x5B); a1(&o, 0x80); aname(&o, "NVSR"); a1(&o, 0x00);
      aint(&o, 0x50002000); aint(&o, 0x10); ad(&sb, o.d, o.n); }
    /* Field(NVSR, ByteAcc){ TPTY, 8 } */
    { Buf f; f.n = 0; aname(&f, "NVSR"); a1(&f, 0x01); aname(&f, "TPTY"); a1(&f, 8);
      wrap2(&sb, 0x5B, 0x81, &f); }
    /* OperationRegion(PWRR, SystemMemory, 0x50003000, 4) */
    { Buf o; o.n = 0; a1(&o, 0x5B); a1(&o, 0x80); aname(&o, "PWRR"); a1(&o, 0x00);
      aint(&o, 0x50003000); aint(&o, 4); ad(&sb, o.d, o.n); }
    /* Field(PWRR, DWordAcc){ PWST, 32 } */
    { Buf f; f.n = 0; aname(&f, "PWRR"); a1(&f, 0x03); aname(&f, "PWST"); a1(&f, 32);
      wrap2(&sb, 0x5B, 0x81, &f); }
    /* Name(RTA, ResourceTemplate(){ I2cSerialBus(0x2C,...) }) */
    { Buf rt; rt.n = 0; Buf ob; ob.n = 0; d_i2c(&rt, 0x2C, 400000, "\\_SB.I2C0");
      o_resbuf(&ob, &rt); o_name(&sb, "RTA_", &ob); }
    /* Name(RTB, ResourceTemplate(){ I2cSerialBus(0x15,...) }) */
    { Buf rt; rt.n = 0; Buf ob; ob.n = 0; d_i2c(&rt, 0x15, 100000, "\\_SB.I2C0");
      o_resbuf(&ob, &rt); o_name(&sb, "RTB_", &ob); }

    /* Device(TPD0) */
    { Buf dev; dev.n = 0;
      aname(&dev, "TPD0");
      /* Name(_HID, "PNP0C50") */
      { Buf o; o.n = 0; a1(&o, 0x0D); astr(&o, "PNP0C50"); o_name(&dev, "_HID", &o); }
      /* Method(_STA){ Return(0x0F) } */
      { Buf m; m.n = 0; aname(&m, "_STA"); a1(&m, 0); a1(&m, 0xA4); aint(&m, 0x0F);
        wrap1(&dev, 0x14, &m); }
      /* Method(_CRS){ If(LEqual(TPTY,1)){Return(RTA)} Return(RTB) } */
      { Buf m; m.n = 0; aname(&m, "_CRS"); a1(&m, 0);
        { Buf ifb; ifb.n = 0;
          a1(&ifb, 0x93); aname(&ifb, "TPTY"); aint(&ifb, 1);     /* LEqual(TPTY,1) */
          a1(&ifb, 0xA4); aname(&ifb, "RTA_");                    /* Return(RTA) */
          wrap1(&m, 0xA0, &ifb); }
        a1(&m, 0xA4); aname(&m, "RTB_");                          /* Return(RTB) */
        wrap1(&dev, 0x14, &m); }
      /* Method(_DSM, 4){ Return(Package(){0x0020, 0}) } */
      { Buf m; m.n = 0; aname(&m, "_DSM"); a1(&m, 4);
        a1(&m, 0xA4);
        { Buf pk; pk.n = 0; a1(&pk, 2); aint(&pk, 0x0020); aint(&pk, 0);
          wrap1(&m, 0x12, &pk); }
        wrap1(&dev, 0x14, &m); }
      /* Method(_PS0){ Store(0xABCD, PWST) } */
      { Buf m; m.n = 0; aname(&m, "_PS0"); a1(&m, 0);
        a1(&m, 0x70); aint(&m, 0xABCD); aname(&m, "PWST");
        wrap1(&dev, 0x14, &m); }
      /* Method(CALC, 1){ Return(Add(Arg0, One)) } */
      { Buf m; m.n = 0; aname(&m, "CALC"); a1(&m, 1);
        a1(&m, 0xA4); a1(&m, 0x72); a1(&m, 0x68); a1(&m, 0x01); a1(&m, 0x00);   /* Add(Arg0,1,Zero) */
        wrap1(&dev, 0x14, &m); }
      /* Method(LOOP){ Store(5,Local0); Store(0,Local1);
                       While(LGreater(Local0,0)){ Add(Local1,CALC(0),Local1); Decrement(Local0) }
                       Return(Local1) } */
      { Buf m; m.n = 0; aname(&m, "LOOP"); a1(&m, 0);
        a1(&m, 0x70); aint(&m, 5); a1(&m, 0x60);              /* Store(5,Local0) */
        a1(&m, 0x70); aint(&m, 0); a1(&m, 0x61);              /* Store(0,Local1) */
        { Buf wb; wb.n = 0;
          a1(&wb, 0x94); a1(&wb, 0x60); aint(&wb, 0);         /* LGreater(Local0,0) */
          a1(&wb, 0x72); a1(&wb, 0x61);                       /* Add(Local1, */
          aname(&wb, "CALC"); aint(&wb, 0);                   /*   CALC(0), */
          a1(&wb, 0x61);                                      /*   Local1) */
          a1(&wb, 0x76); a1(&wb, 0x60);                       /* Decrement(Local0) */
          wrap1(&m, 0xA2, &wb); }
        a1(&m, 0xA4); a1(&m, 0x61);                           /* Return(Local1) */
        wrap1(&dev, 0x14, &m); }
      wrap2(&sb, 0x5B, 0x82, &dev);
    }

    /* Device(TPD1): present=0 */
    { Buf dev; dev.n = 0; aname(&dev, "TPD1");
      { Buf o; o.n = 0; a1(&o, 0x0D); astr(&o, "PNP0C50"); o_name(&dev, "_HID", &o); }
      { Buf m; m.n = 0; aname(&m, "_STA"); a1(&m, 0); a1(&m, 0xA4); aint(&m, 0);
        wrap1(&dev, 0x14, &m); }
      wrap2(&sb, 0x5B, 0x82, &dev);
    }

    /* Device(GPO0): a fake pinctrl controller with one memory resource */
    { Buf dev; dev.n = 0; aname(&dev, "GPO0");
      { Buf o; o.n = 0; a1(&o, 0x0D); astr(&o, "TEST9999"); o_name(&dev, "_HID", &o); }
      { Buf rt; rt.n = 0; Buf ob; ob.n = 0; d_mem(&rt, 0x50001000, 0x1000);
        o_resbuf(&ob, &rt); o_name(&dev, "_CRS", &ob); }
      wrap2(&sb, 0x5B, 0x82, &dev);
    }

    /* A 59-character device path plus a five-character object suffix. */
    {
        Buf dev, o, m, rt;
        int level;
        dev.n = o.n = m.n = rt.n = 0;
        aname(&dev, "LONG");
        a1(&o, 0x0D); astr(&o, "PNP0C50"); o_name(&dev, "_HID", &o);
        d_mem(&rt, 0x50001000, 0x1000);
        o.n = 0; o_resbuf(&o, &rt); o_name(&dev, "_CRS", &o);
        aname(&m, "_STA"); a1(&m, 0); a1(&m, 0xA4); aint(&m, 15);
        wrap1(&dev, 0x14, &m);
        for (level = 0; level < 10; level++) {
            Buf parent; parent.n = 0;
            aname(&parent, "DEEP");
            wrap2(&parent, 0x5B, 0x82, &dev);
            dev = parent;
        }
        wrap2(&sb, 0x5B, 0x82, &dev);
    }

    /* PCI root and the explicitly addressed 0:0.0 test endpoint. */
    {
        Buf root, dev, ob;
        root.n = dev.n = ob.n = 0;
        aname(&root, "PCI0");
        a1(&ob, 0x0D); astr(&ob, "PNP0A08"); o_name(&root, "_HID", &ob);
        aname(&dev, "CFG0");
        ob.n = 0; aint(&ob, 0); o_name(&dev, "_ADR", &ob);
        a1(&dev, 0x5B); a1(&dev, 0x80); aname(&dev, "PCIR");
        a1(&dev, 2); aint(&dev, 0x40); aint(&dev, 4);
        ob.n = 0; aname(&ob, "PCIR"); a1(&ob, 1); aname(&ob, "PVAL"); a1(&ob, 8);
        wrap2(&dev, 0x5B, 0x81, &ob);
        wrap2(&root, 0x5B, 0x82, &dev);
        wrap2(&sb, 0x5B, 0x82, &root);
    }

    /* A short Bay Trail resource lets a denied lookup be retried in a new scope. */
    {
        Buf dev, ob, rt;
        dev.n = ob.n = rt.n = 0;
        aname(&dev, "BYT0");
        a1(&ob, 0x0D); astr(&ob, "INT33FC"); o_name(&dev, "_HID", &ob);
        ob.n = 0; d_mem(&rt, FBASE + 0x4000, 0x1000);
        o_resbuf(&ob, &rt); o_name(&dev, "_CRS", &ob);
        wrap2(&sb, 0x5B, 0x82, &dev);
    }

    /* Two short pinctrl-intel communities for length and rollback checks. */
    {
        Buf dev, ob, rt;
        dev.n = ob.n = rt.n = 0;
        aname(&dev, "GPO1");
        a1(&ob, 0x0D); astr(&ob, "INT344B"); o_name(&dev, "_HID", &ob);
        ob.n = 0;
        d_mem(&rt, FBASE + 0x5000, 0x100); d_mem(&rt, FBASE + 0x6000, 0x100);
        o_resbuf(&ob, &rt); o_name(&dev, "_CRS", &ob);
        wrap2(&sb, 0x5B, 0x82, &dev);
    }

    /* GPIO _CRS tries an MMIO store while resolving a pin from a power method. */
    {
        Buf dev, ob, rt, method;
        dev.n = ob.n = rt.n = method.n = 0;
        aname(&dev, "GPO2");
        a1(&ob, 0x0D); astr(&ob, "INT33FC"); o_name(&dev, "_HID", &ob);
        aname(&method, "_CRS"); a1(&method, 0);
        a1(&method, 0x70); aint(&method, 0x56); aname(&method, "PWST");
        a1(&method, 0xA4); d_mem(&rt, FBASE + 0x4000, 0x1000);
        o_resbuf(&method, &rt);
        wrap1(&dev, 0x14, &method);
        wrap2(&sb, 0x5B, 0x82, &dev);
    }

    /* Scope(\_SB) { sb } */
    Buf scope; scope.n = 0;
    {
        Buf body; body.n = 0;
        a1(&body, 0x5C); aname(&body, "_SB_");
        ad(&body, sb.d, sb.n);
        wrap1(&scope, 0x10, &body);
    }

    /* SSDT header (36 bytes) + scope */
    {
        static unsigned char tbl[8192];
        int total = 36 + scope.n, i, sum = 0;
        memset(tbl, 0, 36);
        memcpy(tbl, "SSDT", 4);
        tbl[4] = total; tbl[5] = total >> 8; tbl[6] = total >> 16; tbl[7] = total >> 24;
        tbl[8] = 2;
        memcpy(tbl + 10, "WINUSB ", 6);
        memcpy(tbl + 16, "AMLTEST ", 8);
        tbl[24] = 1;
        memcpy(tbl + 28, "USBN", 4);
        tbl[32] = 1;
        memcpy(tbl + 36, scope.d, scope.n);
        for (i = 0; i < total; i++) sum = (sum + tbl[i]) & 0xFF;
        tbl[9] = (256 - sum) & 0xFF;
        g_table.Sig = ACPI_SIG('S', 'S', 'D', 'T');
        g_table.Va = tbl;
        g_table.Len = total;
        g_table.Phys = 0;
        g_have = 1;
    }
}

/* ------------------------------------------------------------------ */
/* checks                                                               */
/* ------------------------------------------------------------------ */
static int fails, checks;
static void chk(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok  " : "FAIL", what);
    checks++;
    if (!cond) fails++;
}

static void BeginTestScope(AML_RESTRICTION *scope, AML_MEMORY_RANGE range)
{
    memset(scope, 0, sizeof(*scope));
    scope->MemoryRange = range;
    AmlBeginRestricted(scope);
}

static void CheckScope(int condition, BOOLEAN blocked, const char *message)
{
    BOOLEAN result = AmlEndRestricted();
    chk(condition && result == blocked, message);
}

static void TestPciPolicy(void)
{
    const char *path = "_SB_.PCI0.CFG0.PVAL";
    int field = FindNode(path);
    NODE *region = NodeAt(SetAt(NodeAt(field)->X)->Region);
    NODE saved = *region;
    AML_RESTRICTION scope = {0};
    AML_VAL out;
    VAL value;
    int reads = g_pci_reads;

    scope.AllowPci = TRUE;
    AmlBeginRestricted(&scope);
    CheckScope(AmlEval(path, NULL, 0, &out) == AML_BLOCKED && g_pci_reads == reads, TRUE, "PCI: unresolved scope cannot use zero BDF");
    scope.RouteResolved = TRUE;
    AmlBeginRestricted(&scope);
    CheckScope(AmlEval(path, NULL, 0, &out) == AML_OK && g_pci_reads == reads + 1, FALSE, "PCI: a resolved zero BDF can read config space");
    AmlFree(&out);
    scope.AllowPci = FALSE;
    AmlBeginRestricted(&scope);
    CheckScope(AmlEval(path, NULL, 0, &out) == AML_BLOCKED && g_pci_reads == reads + 1, TRUE, "PCI: resolved route alone does not grant config access");
    scope.AllowPci = scope.AllowWrites = TRUE;
    region->Val.u.Int = 0x100;
    AmlBeginRestricted(&scope);
    CheckScope(AmlEval(path, NULL, 0, &out) == AML_BLOCKED && g_pci_reads == reads + 1, TRUE, "PCI: invalid config offset is a policy denial");
    region->Val.u.Int = 0x40;
    NodeAt(field)->B = 24;
    reads = g_pci_reads;
    AmlBeginRestricted(&scope);
    CheckScope(AmlEval(path, NULL, 0, &out) == AML_OK && g_pci_reads == reads + 3, FALSE,
        "PCI: a three-byte field is read by its access width");
    AmlFree(&out);
    NodeAt(field)->B = 8;
    region->Val.u.Int = 4;
    SetInt(&value, 1);
    AmlBeginRestricted(&scope);
    CheckScope(WriteField(NULL, field, &value, 0) == AML_FAIL, TRUE,
        "PCI: power methods cannot write the standard configuration header");
    g_EvalBlocked = FALSE;
    *region = saved;
}

int main(int argc, char **argv)
{
    AML_VAL out, args[4];
    ULONGLONG v;
    GPIO_PIN pin;
    int i;
    if (argc > 1 && !strcmp(argv[1], "-v")) verbose = 1;

    build_table();
    chk(AmlInit() > 0, "namespace built from the SSDT");

    {
        const char *path = "_SB_.DEEP.DEEP.DEEP.DEEP.DEEP.DEEP.DEEP.DEEP.DEEP.DEEP.LONG";
        char up[AML_PATH + 8];
        Buf rt;
        AML_VAL empty;
        AML_CRS crs;
        memset(&empty, 0, sizeof(empty));
        memset(&out, 0xA5, sizeof(out));
        chk(AmlEvalMethod(NULL, "_CRS", NULL, 0, &out) == AML_NOTFOUND &&
            !memcmp(&out, &empty, sizeof(out)), "invalid method path clears the result");
        memset(&out, 0xA5, sizeof(out));
        chk(AmlEvalMethod(path, "MISS", NULL, 0, &out) == AML_NOTFOUND &&
            !memcmp(&out, &empty, sizeof(out)), "missing method clears the result");
        chk(AmlHasObject(path, "_STA") &&
            AmlEvalMethod(path, "_STA", NULL, 0, &out) == AML_OK &&
            AmlAsInt(&out, &v) && v == 15, "long AML method path fits the namespace limit");
        AmlFree(&out);
        chk(AmlStaticCrs(path, &crs) && crs.NMem == 1,
            "long literal _CRS path fits the namespace limit");
        chk(!AmlDevicePath(NULL)[0], "null device body has no namespace path");
        memset(up, '^', AML_PATH);
        strcpy(up + AML_PATH, "DEEP");
        chk(!AmlResourcePath(path, up)[0] && !AmlResourcePath("_SB_", "^^_SB_.GPO0")[0],
            "resource paths cannot climb beyond their parent scopes");
        chk(!strcmp(AmlResourcePath("_SB_.TPD0", "^GPO0"), "_SB_.GPO0"),
            "resource path resolves a valid parent prefix");
        memset(up, 'A', sizeof(up) - 1);
        up[sizeof(up) - 1] = 0;
        rt.n = 0;
        d_i2c(&rt, 0x2C, 400000, up);
        out = empty;
        out.Kind = AMLV_BUF;
        out.Buf = rt.d;
        out.Len = rt.n;
        AmlParseCrs(&out, &crs);
        chk(crs.NI2c == 1 && crs.I2c[0].BadSource && !crs.I2c[0].Ctrl[0],
            "oversized resource source is rejected without truncation");
        rt.n = 0;
        d_i2c(&rt, 0x2C, 400000, "");
        out.Len = rt.n;
        AmlParseCrs(&out, &crs);
        chk(crs.NI2c == 1 && crs.I2c[0].BadSource && !crs.I2c[0].Ctrl[0],
            "empty I2C resource source is rejected");
    }

    {
        VAL src, copy;
        ULONG mem = g_Mem;
        g_fail_alloc = 0;
        chk(NewVal(&src, V_PKG, 2) && NewVal(&src.u.Obj->d.Elem[1], V_BUF, 1), "a package value holds a buffer");
        SetInt(&src.u.Obj->d.Elem[0], 42);
        src.u.Obj->d.Elem[1].u.Obj->d.Byte[0] = 'x';
        g_fail_alloc = 2;
        g_poison_alloc = 1;
        chk(!Dup(&copy, &src, 0) && copy.Kind == V_NONE && g_Mem > mem,
            "a failed copy of a package leaves no value");
        g_fail_alloc = 0;
        chk(Dup(&copy, &src, 0) && copy.u.Obj != src.u.Obj && copy.u.Obj->d.Elem[0].u.Int == 42 &&
            copy.u.Obj->d.Elem[1].u.Obj != src.u.Obj->d.Elem[1].u.Obj &&
            copy.u.Obj->d.Elem[1].u.Obj->d.Byte[0] == 'x', "a copy of a package shares nothing");
        g_poison_alloc = 0;
        Drop(&src);
        Drop(&copy);
        chk(g_Mem == mem, "every value gives its memory back");
    }

    /* _STA */
    v = 0;
    chk(AmlEvalMethod("_SB_.TPD0", "_STA", NULL, 0, &out) == AML_OK && AmlAsInt(&out, &v) && v == 0x0F,
        "_STA present returns 0x0F");
    AmlFree(&out);
    v = 1;
    chk(AmlEvalMethod("_SB_.TPD1", "_STA", NULL, 0, &out) == AML_OK && AmlAsInt(&out, &v) && v == 0,
        "_STA of the absent device returns 0");
    AmlFree(&out);

    {
        AML_RESTRICTION outer, inner;
        AML_CRS crs;

        BeginTestScope(&outer, ApproveRead);
        BeginTestScope(&inner, NULL);
        chk(!AmlBeginRestricted(&outer) && g_Restriction == &inner &&
            inner.Previous == &outer && outer.Previous == NULL,
            "an active frame cannot be linked into the scope chain a second time");
        chk(AmlEvalMethod("_SB_.TPD0", "_CRS", NULL, 0, &out) == AML_BLOCKED &&
            out.Kind == 0, "guarded _CRS clears a denied result");
        chk(AmlEvalMethod("_SB_.TPD0", "MISS", NULL, 0, &out) == AML_NOTFOUND &&
            AmlEvalMethod("_SB_.TPD0", "_STA", NULL, 0, &out) == AML_OK,
            "earlier denial does not contaminate missing or successful calls");
        AmlFree(&out);
        chk(AmlGpioController("GPO0", NULL, 0, NULL, &crs) && crs.NMem == 1,
            "earlier denial does not contaminate a later GPIO lookup");
        chk(AmlEndRestricted() && g_Restriction == &outer,
            "ending the nested restriction restores the outer policy");
        chk(AmlEvalMethod("_SB_.TPD0", "_CRS", NULL, 0, &out) == AML_OK,
            "restored outer callback allows a firmware memory read");
        AmlFree(&out);
        chk(AmlEndRestricted() && g_Restriction == NULL && !g_EvalBlocked,
            "the enclosing scope records nested denials and restores unrestricted evaluation");

        BeginTestScope(&outer, NULL);
        BeginTestScope(&inner, ApproveRead);
        chk(AmlEvalMethod("_SB_.TPD0", "_CRS", NULL, 0, &out) == AML_BLOCKED,
            "an inner scope cannot override an enclosing denial");
        AmlEndRestricted();
        AmlEndRestricted();
        chk(!AmlPciAddress(NULL, NULL, NULL, NULL), "PCI lookup rejects a null path");
    }

    {
        int rn = FindNode("_SB_.NVSR");
        int fn = FindNode("_SB_.TPTY");
        NODE saved = *NodeAt(rn), savedField = *NodeAt(fn);
        static UCHAR operands[128] = {0x0C, 0x00, 0x20, 0x00, 0x50, 0x02};
        const UCHAR *savedTable = g_Tab[saved.Tab].Va;
        ULONG savedLen = g_Tab[saved.Tab].Len;
        AML_RESTRICTION scope;
        VAL data;

        g_Tab[saved.Tab].Va = operands - 1;
        g_Tab[saved.Tab].Len = sizeof(operands) + 1;
        NodeAt(rn)->A = 1;
        NodeAt(rn)->State = 0;
        chk(!ResolveRegion(NULL, rn) && NodeAt(rn)->State == 0,
            "failed region length leaves the resolver ready to retry");
        operands[5] = 1;
        chk(ResolveRegion(NULL, rn) && NodeAt(rn)->B == 1,
            "region length can be resolved after an earlier failure");
        g_Tab[saved.Tab].Va = savedTable;
        g_Tab[saved.Tab].Len = savedLen;
        *NodeAt(rn) = saved;

        g_mem[0x2000] = 3;
        g_map_len = 0;
        SetInt(&data, 9);
        BeginTestScope(&scope, ApproveRead);
        CheckScope(WriteField(NULL, fn, &data, 0) == AML_OK && g_mem[0x2000] == 3 &&
            ReadField(NULL, fn, &data, 0) == AML_OK && data.u.Int == 9, FALSE,
            "a read-only scope captures a write: the interpreter sees it, the memory does not");
        g_NShadow = 0;
        BeginTestScope(&scope, NULL);
        CheckScope(WriteField(NULL, fn, &data, 0) == AML_FAIL && !g_NShadow, TRUE,
            "a captured write outside the readable memory is a policy denial");
        g_EvalBlocked = FALSE;
        DropPage();

        NodeAt(rn)->Val.u.Int = FBASE;
        NodeAt(rn)->B = 0xFFFFFFFFUL;
        NodeAt(fn)->A = 0x1000 * 8;
        BeginTestScope(&scope, ApproveRead);
        CheckScope(ReadField(NULL, fn, &data, 0) == AML_OK && g_policy_base == FBASE + 0x1000 &&
            g_policy_len == 1, FALSE,
            "large SystemMemory region authorizes only the bytes in the field");
        NodeAt(rn)->B = 0x1000;
        BeginTestScope(&scope, ApproveRead);
        CheckScope(AmlEval("_SB_.TPTY", NULL, 0, &out) == AML_BLOCKED, TRUE,
            "a field outside its region is a policy denial");

        /* unaligned bits, the access width and the update rule */
        NodeAt(rn)->Val.u.Int = FBASE + 0x7000;
        NodeAt(rn)->B = 16;
        NodeAt(fn)->Arg = 3;
        NodeAt(fn)->A = 30;
        NodeAt(fn)->B = 5;
        memset(g_mem + 0x7000, 0, 8);
        g_mem[0x7003] = 0xC1; g_mem[0x7004] = 0x05;
        chk(ReadField(NULL, fn, &data, 0) == AML_OK && data.u.Int == 0x17,
            "a field across two access units is put together");
        SetInt(&data, 8);
        chk(WriteField(NULL, fn, &data, 0) == AML_OK && g_mem[0x7003] == 0x01 && g_mem[0x7004] == 0x02,
            "a write changes only the bits of the field");
        NodeAt(rn)->B = 5;
        chk(ReadField(NULL, fn, &data, 0) == AML_OK && data.u.Int == 8,
            "the last unit of a short region is read by bytes");

        NodeAt(fn)->A = 0;
        NodeAt(fn)->B = 32;
        NodeAt(rn)->B = 8;
        NodeAt(rn)->Val.u.Int = FBASE + 0xFFE;
        g_mem[0xFFE] = 1; g_mem[0xFFF] = 2; g_mem[0x1000] = 3; g_mem[0x1001] = 4;
        g_map_len = 0;
        BeginTestScope(&scope, ApproveRead);
        chk(ReadField(NULL, fn, &data, 0) == AML_OK && data.u.Int == 0x04030201 && g_map_len == 0x1000,
            "a field crossing a page is read from both pages");
        AmlEndRestricted();
        NodeAt(rn)->Val.u.Int = 0xFFFFFFFEUL;
        BeginTestScope(&scope, ApproveRead);
        chk(AmlEval("_SB_.TPTY", NULL, 0, &out) == AML_BLOCKED,
            "a region crossing four GiB is denied by evaluation");
        AmlEndRestricted();
        *NodeAt(rn) = saved;
        *NodeAt(fn) = savedField;
        DropPage();

        /* the Lock rule and a held mutex keep real writes away */
        memset(&scope, 0, sizeof(scope));
        scope.MemoryRange = ApproveRead;
        scope.AllowWrites = TRUE;
        SetAt(savedField.X)->Flags |= 0x10;
        SetInt(&data, 5);
        AmlBeginRestricted(&scope);
        CheckScope(WriteField(NULL, fn, &data, 0) == AML_FAIL && g_mem[0x2000] == 3 &&
            ReadField(NULL, fn, &data, 0) == AML_OK, TRUE,
            "a field with the Lock rule can be read but not written");
        SetAt(savedField.X)->Flags &= ~0x10;
        g_EvalBlocked = FALSE;
        DropPage();
    }

    /* conditional _CRS: field = 1 -> addr 0x2C */
    g_mem[0x2000] = 1;
    {
        AML_CRS crs;
        chk(AmlEvalMethod("_SB_.TPD0", "_CRS", NULL, 0, &out) == AML_OK, "_CRS (type 1) evaluates");
        AmlParseCrs(&out, &crs);
        chk(crs.NI2c == 1 && crs.I2c[0].Addr == 0x2C, "_CRS type 1 -> I2C address 0x2C");
        AmlFree(&out);
    }
    g_mem[0x2000] = 0;
    {
        AML_CRS crs;
        chk(AmlEvalMethod("_SB_.TPD0", "_CRS", NULL, 0, &out) == AML_OK, "_CRS (type 0) evaluates");
        AmlParseCrs(&out, &crs);
        chk(crs.NI2c == 1 && crs.I2c[0].Addr == 0x15, "_CRS type 0 -> I2C address 0x15");
        AmlFree(&out);
    }

    /* _DSM returns a Package whose first element is the descriptor register */
    memset(args, 0, sizeof(args));
    args[0].Kind = AMLV_BUF; args[0].Buf = (UCHAR *)OsAlloc(16); args[0].Len = 16;
    AmlSetInt(&args[1], 1);
    AmlSetInt(&args[2], 1);
    args[3].Kind = AMLV_PKG; args[3].Len = 0; args[3].Pkg = (AML_VAL *)OsAlloc(sizeof(AML_VAL));
    chk(AmlEvalMethod("_SB_.TPD0", "_DSM", args, 4, &out) == AML_OK && out.Kind == AMLV_PKG &&
        out.Len == 2 && out.Pkg[0].Kind == AMLV_INT && out.Pkg[0].Int == 0x20,
        "_DSM returns Package { 0x20, 0 }");
    AmlFree(&out);
    for (i = 0; i < 4; i++) AmlFree(&args[i]);

    {
        AML_VAL empty;
        memset(&empty, 0, sizeof(empty));
        g_fail_alloc = 4;       /* Machine, call, package, returned package. */
        chk(AmlEvalMethod("_SB_.TPD0", "_DSM", NULL, 0, &out) == AML_FAIL &&
            g_fail_alloc == 0 && !memcmp(&out, &empty, sizeof(out)),
            "a failed result allocation clears the AML value");
        AmlFree(&out);
    }

    /* _PS0 writes 0xABCD into the SystemMemory power field */
    memset(g_mem + 0x3000, 0, 4);
    chk(AmlEvalMethod("_SB_.TPD0", "_PS0", NULL, 0, &out) == AML_OK, "_PS0 evaluates");
    AmlFree(&out);
    chk(g_mem[0x3000] == 0xCD && g_mem[0x3001] == 0xAB, "_PS0 wrote 0xABCD to the power register");

    /* method call + While + arithmetic */
    AmlSetInt(&args[0], 0x41);
    chk(AmlEvalMethod("_SB_.TPD0", "CALC", args, 1, &out) == AML_OK && AmlAsInt(&out, &v) && v == 0x42,
        "method call CALC(0x41) == 0x42");
    AmlFree(&out);
    chk(AmlEvalMethod("_SB_.TPD0", "LOOP", NULL, 0, &out) == AML_OK && AmlAsInt(&out, &v) && v == 5,
        "While loop with a method call sums to 5");
    AmlFree(&out);

    TestPciPolicy();

    {
        static const UCHAR unsupported[] = { 3, 4, 5, 6, 7, 9, 0x0A, 0x80 };
        const char *path = "_SB_.TPTY";
        NODE *region = NodeAt(SetAt(NodeAt(FindNode(path))->X)->Region);
        NODE saved = *region;
        AML_RESTRICTION scope;

        region->State = 0;
        for (unsigned i = 0; i < sizeof(unsupported); i++) {
            char what[80];

            region->Arg = unsupported[i];
            BeginTestScope(&scope, NULL);
            sprintf(what, "Space 0x%02X fails without evaluating its operands or blocking AML", unsupported[i]);
            CheckScope(AmlEval(path, NULL, 0, &out) == AML_FAIL && !region->State,
                FALSE, what);
            AmlFree(&out);
        }
        region->Arg = 1;
        BeginTestScope(&scope, NULL);
        CheckScope(AmlEval(path, NULL, 0, &out) == AML_BLOCKED && !region->State,
            TRUE, "SystemIO is still blocked before either region operand is evaluated");
        AmlFree(&out);
        *region = saved;
    }

    /* GPIO resolver / set / get against the fake pinctrl controller */
    memset(g_mem + 0x1000, 0, 0x1000);
    g_mem[0x100C] = 0x80;                         /* PADBAR = 0x80 */
    g_map_len = 0;
    g_fail_gpio_policy = 1;
    chk(!GpioResolvePin("GPO0", 5, &pin) && !g_map_len,
        "a GPIO lookup without an AML scope checks the default address policy before mapping");
    g_fail_gpio_policy = 0;
    GpioSetClaim(TestGpioClaim);
    chk(!GpioResolvePin("GPO0", 5, &pin) && !g_map_len && GpioClaims == 1,
        "an arbiter refusal leaves the GPIO window unmapped");
    AllowGpioClaim = TRUE;
    chk(GpioResolvePin("GPO0", 5, &pin) && pin.Cfg == g_mem + 0x10A8 && g_map_len == 0x1000,
        "a nonzero GPIO pad uses the stride and maps only the declared resource");
    if (!pin.Cfg) return 1;
    chk(GpioClaims == 2, "a successful retry claims the declared GPIO window");
    GpioSetClaim(NULL);
    GpioSet(&pin, 1);
    chk((*(volatile ULONG *)pin.Cfg) & 1, "GpioSet high sets PADCFG0 TX");
    GpioSet(&pin, 0);
    chk(!((*(volatile ULONG *)pin.Cfg) & 1), "GpioSet low clears PADCFG0 TX");
    *(volatile ULONG *)pin.Cfg |= 2;              /* RX bit */
    chk(GpioGet(&pin) == 1, "GpioGet reads the input level");
    *(volatile ULONG *)pin.Cfg &= ~2UL;
    chk(GpioGet(&pin) == 0, "GpioGet reads a low input level");
    g_fail_gpio_policy = 1;
    chk(!GpioResolvePin("GPO0", 5, &pin) && !pin.Cfg,
        "a cached GPIO pad outside evaluation still checks the default address policy");
    g_fail_gpio_policy = 0;
    chk(!GpioResolvePin("GPO0", 496, &pin) && !pin.Cfg,
        "a GPIO register at the end of a short resource is outside the mapping");
    {
        AML_RESTRICTION scope;

        BeginTestScope(&scope, NULL);
        chk(!GpioResolvePin("GPO0", 5, &pin) && pin.Cfg == NULL && scope.Blocked,
            "a cached GPIO mapping still checks the pad address");
        AmlEndRestricted();
        BeginTestScope(&scope, ApproveRead);
        CheckScope(GpioResolvePin("GPO0", 5, &pin), FALSE,
            "a GPIO denial outside evaluation does not poison the next scoped pad lookup");
        GpioCloseAll();
        BeginTestScope(&scope, NULL);
        chk(!GpioResolvePin("GPO0", 5, &pin) && scope.Blocked,
            "a new GPIO mapping checks the controller range before touching it");
        AmlEndRestricted();
        BeginTestScope(&scope, NULL);
        CheckScope(!GpioResolvePin("BYT0", 0, &pin), TRUE,
            "a direct GPIO mapping denial is reported");
        chk(GpioResolvePin("BYT0", 0, &pin) && pin.Cfg,
            "an earlier denial does not keep a failed GPIO controller cached");
        g_mem[0x500C] = g_mem[0x600C] = 0x80;
        g_reject_range = FBASE + 0x6000;
        g_unmap_len = 0;
        BeginTestScope(&scope, ApproveRead);
        CheckScope(!GpioResolvePin("GPO1", 5, &pin) && g_unmap_len == 0x100, TRUE,
            "a denied GPIO community unmaps the earlier community at its mapped length");
        g_reject_range = 0;
        chk(GpioResolvePin("GPO1", 5, &pin) && pin.Cfg == g_mem + 0x50A8,
            "a valid nonzero pad in a pinctrl-intel community uses the pad stride");
        chk(!GpioResolvePin("GPO1", 16, &pin) && !pin.Cfg,
            "a pinctrl-intel pad cannot reach beyond its short mapped community");
        memset(&scope, 0, sizeof(scope));
        scope.MemoryRange = ApproveRead;
        scope.AllowWrites = TRUE;
        g_mem[0x3000] = 0;
        AmlBeginRestricted(&scope);
        CheckScope(GpioResolvePin("GPO2", 0, &pin) && !g_mem[0x3000], FALSE,
            "GPIO _CRS writes nothing even inside a writable power scope");
    }
    GpioCloseAll();

    {
        FIELDSET *f = SetAt(NodeAt(FindNode("_SB_.TPTY"))->X);
        AML_RESTRICTION scope;
        g_EvalBlocked = FALSE;
        NodeAt(f->Region)->Arg = 8;
        BeginTestScope(&scope, ApproveRead);
        CheckScope(AmlEval("_SB_.TPTY", NULL, 0, &out) == AML_FAIL, FALSE, "a Space 8 field has no handler");
        AmlFree(&out);
        GpioCloseAll();
    }

    AmlShutdown();
    chk(!g_Mem && !g_Nodes.Count && !g_Runs, "the interpreter gives everything back");
    printf("RESULT taml %s (%d checks)\n", fails ? "FAIL" : "PASS", checks);
    return fails ? 1 : 0;
}
