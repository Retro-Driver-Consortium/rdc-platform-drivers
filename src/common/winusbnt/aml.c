/*
 * aml.c - evaluation-only AML interpreter (see aml.h).
 *
 * One machine loads the DSDT and SSDTs and runs single methods. It keeps its
 * operands in frames from the pool, so nested terms and method calls use no
 * kernel stack. Loading follows ACPI: the DSDT first, named objects and
 * module-level If / Else in the order of the table. A term that cannot be
 * executed is skipped by its length and loading goes on after it; when the
 * predicate of a module-level If cannot be read both branches are entered.
 * The first definition of a name wins.
 *
 * Hardware access. Without write permission from the active restriction every
 * write is captured: later reads in this interpreter see it, the hardware
 * does not. Loading and _INI always run that way. SystemIO is refused inside
 * a restriction, except writes to the debug ports, which are dropped. The
 * embedded controller, SMBus, GeneralPurposeIO and the other address spaces,
 * the Global Lock, and hardware writes under a mutex or to a field with the Lock rule are
 * refused, because the ACPI driver of the operating system or the firmware
 * may use them at the same time. A method that may write runs twice: first as
 * a rehearsal with captured writes, and for real only when nothing in it was
 * refused. A refused or failed evaluation gives no result and the caller
 * falls back.
 *
 * Steps, delays, object memory, frames and names are bounded. _OSI answers
 * the Windows strings up to 2015, _REV is 2, \_OS is "Microsoft Windows NT".
 */

#include "usbinput.h"
#include "acpi.h"
#include "aml.h"
#include "gpio.h"

#ifdef PLAT_NT_ACPI_IDENTITY
#include "nt_ident.h"
#endif

/* Host tests can record each hardware access. */
#ifndef AML_TRACE
#define AML_TRACE(Node, Space, Address, Bytes, Access) ((void)0)
#endif
#define AML_READ    0
#define AML_WRITE   1
#define AML_CAPTURE 2
#define AML_REFUSE  3

#define AML_CHUNK       256
#define AML_CHUNKS      128           /* 32768 names */
#define AML_TABS        64
#define AML_HASH        1024          /* power of two */
#define AML_FRAMES      96
#define AML_CALLS       24
#define AML_NEST        8             /* packages in packages */
#define AML_RUNS        2             /* an evaluation inside another one, no deeper */
#define AML_BUF_MAX     16384UL
#define AML_PKG_MAX     1024
#define AML_MEM_MAX     (4UL * 1024 * 1024)
#define AML_LOAD_STEPS  4000000UL
#define AML_EVAL_STEPS  200000UL
#define AML_DELAY_US    1000000UL
#define AML_SHADOW_MAX  4096
#define AML_LOAD_LIMIT  0xE0000000UL  /* chipset registers are above it */

/* node types */
#define NT_SCOPE   0
#define NT_NAME    1
#define NT_METHOD  2
#define NT_REGION  3
#define NT_FIELD   4
#define NT_MUTEX   5
#define NT_EVENT   6
#define NT_ALIAS   7
#define NT_BUFFLD  8
#define NT_EXTERN  9
#define NT_REMOVED 10
#define NT_DOUBT  11                   /* defined twice below an If that cannot be read */

/* internal value kinds; the first ones match aml.h */
#define V_NONE   0
#define V_INT    1
#define V_BUF    2
#define V_PKG    3
#define V_STR    4
#define V_ELEM   5                    /* element Index of Obj */
#define V_NODE   6                    /* namespace node Index */
#define V_LOCAL  7
#define V_ARG    8
#define V_NULL   9
#define V_DEBUG  10
#define V_LAZY   11                   /* Name data not read yet */

typedef struct OBJ OBJ;
typedef struct {
    UCHAR Kind;
    ULONG Index;
    union { ULONGLONG Int; OBJ *Obj; } u;
} VAL;

/* A shared buffer, string or package. Copies are made by a store. */
struct OBJ {
    LONG  Ref;
    ULONG Len;
    ULONG Size;
    UCHAR Kind;
    BOOLEAN Dry;                      /* made by the rehearsal that is running */
    BOOLEAN Unknown;                  /* a write to it may or may not have happened */
    OBJ  *Next;
    union { ULONGLONG Align; UCHAR Byte[8]; VAL Elem[1]; } d;
};

typedef struct {
    ULONG Seg;                        /* the four characters */
    int   Parent, Next;
    ULONG A, B;                       /* NAME: data and end. METHOD: body and end. FIELD and
                                         BUFFLD: bit offset and length. REGION: operands, length */
    int   X;                          /* device record, field set or alias target */
    UCHAR Type, Tab;
    UCHAR Arg;                        /* METHOD arguments, REGION space, FIELD access */
    UCHAR State;                      /* REGION: 0 operands not read, 1 read, 2 being read.
                                         SCOPE: 1 made by a Scope term only */
    BOOLEAN Doubt;                    /* defined below an If that cannot be read */
    VAL   Val;                        /* NAME value, BUFFLD buffer, REGION base */
} NODE;

typedef struct {
    int   Region, IndexN, DataN;
    UCHAR Bank, Flags, Tab;
} FIELDSET;

typedef struct {
    char  Path[AML_PATH];
    int   Node;
    UCHAR AdrState, InitDone;
    ULONG Adr;
#ifdef PLAT_NT_ACPI_IDENTITY
    AML_DISCOVERY_NODE Discovery;
    ULONG Offset, End;
#endif
} DEVREC;

typedef struct { int Node; ULONG Body; UCHAR Tab; } BODY;

typedef struct { UCHAR *Chunk[AML_CHUNKS]; int Count; ULONG Size; } POOL;

typedef struct { ULONG Key; UCHAR Space, Data; } SHADOW;

typedef struct {
    VAL Arg[7], Local[8];
    int Mark, SetMark, Node, Held;
} CALL;

#define F_TERM  0
#define F_BLOCK 1
#define F_CALL  2

typedef struct {
    UCHAR Kind, Tab, N, Loop;
    BOOLEAN Doubt;                    /* below an If whose predicate cannot be read */
    USHORT Code;
    const char *Sig;
    ULONG Start, P, End, Aux;
    int   Scope, Node;
    CALL *C;                          /* the method this frame runs in */
    CALL *Own;                        /* F_CALL: the method being called */
    VAL   V[6];
} FRAME;

typedef struct {
    FRAME F[AML_FRAMES];
    int   Sp, Calls;
    ULONG Steps, Delay;
    BOOLEAN Load;
    CALL *Keep;                       /* go on after a failed statement of this method */
    VAL   Ret;
} MACH;

static struct { const UCHAR *Va; ULONG Len; } g_Tab[AML_TABS];
static int   g_NTab;
static int   g_Hash[AML_HASH];
static POOL  g_Nodes, g_Sets, g_Devs, g_Bodies;
static int   g_Base;                  /* predefined names */
static BOOLEAN g_Done, g_Off, g_Omitted, g_Int32;
static AML_RESTRICTION *g_Restriction;
static BOOLEAN g_Evaluating, g_EvalBlocked, g_Loading;
static int   g_Runs;
static ULONG g_Mem, g_Work, g_DelayMs;
static SHADOW *g_Shadow;
static int   g_NShadow, g_ShadowBase; /* Base: what the _INI methods left */
static BOOLEAN g_ShadowFull;
static UCHAR *g_Page;
static BOOLEAN g_Dry;                 /* rehearsal of a method that may write */
typedef struct { int Node; VAL Val; } UNDO;
static UNDO *g_Undo;
static int   g_NUndo;
#define AML_UNDO_MAX 64
static ULONG g_PagePa;

#define NodeAt(i) (&((NODE *)g_Nodes.Chunk[(i) / AML_CHUNK])[(i) % AML_CHUNK])
#define SetAt(i)  (&((FIELDSET *)g_Sets.Chunk[(i) / AML_CHUNK])[(i) % AML_CHUNK])
#define DevAt(i)  (&((DEVREC *)g_Devs.Chunk[(i) / AML_CHUNK])[(i) % AML_CHUNK])
#define BodyAt(i) (&((BODY *)g_Bodies.Chunk[(i) / AML_CHUNK])[(i) % AML_CHUNK])
#define T_(t)   (g_Tab[t].Va)

#define G16(p)  ((ULONG)(p)[0] | ((ULONG)(p)[1] << 8))
#define G32(p)  (G16(p) | ((ULONG)G16((p) + 2) << 16))

static ULONGLONG G64(const UCHAR *p)
{
    return (ULONGLONG)G32(p) | ((ULONGLONG)G32(p + 4) << 32);
}

/* 64-bit unsigned divide (the driver links no libgcc, so no __udivmoddi4) */
static ULONGLONG Div64(ULONGLONG a, ULONGLONG b, ULONGLONG *rem)
{
    ULONGLONG q = 0, r = 0;
    int i;
    if (b == 0) {
        if (rem) *rem = 0;
        return 0;
    }
    for (i = 63; i >= 0; i--) {
        BOOLEAN carry = (BOOLEAN)(r >> 63);
        r = (r << 1) | ((a >> i) & 1);
        if (carry || r >= b) {
            r -= b;
            q |= (ULONGLONG)1 << i;
        }
    }
    if (rem) *rem = r;
    return q;
}

static BOOLEAN SameText(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (BOOLEAN)(*a == *b);
}

/* ------------------------------------------------------------------ */
/* record pools                                                         */
/* ------------------------------------------------------------------ */
static int PoolAdd(POOL *p, ULONG size, int limit)
{
    int i = p->Count;
    if (i >= limit) {
        g_Omitted = TRUE;
        return -1;
    }
    p->Size = size;
    if (!p->Chunk[i / AML_CHUNK]) {
        p->Chunk[i / AML_CHUNK] = (UCHAR *)OsAlloc(size * AML_CHUNK);
        if (!p->Chunk[i / AML_CHUNK]) {
            g_Omitted = TRUE;
            return -1;
        }
    }
    UsbMemSet(p->Chunk[i / AML_CHUNK] + (i % AML_CHUNK) * size, 0, size);
    p->Count++;
    return i;
}

static void PoolFree(POOL *p)
{
    int i;
    for (i = 0; i < AML_CHUNKS; i++) {
        if (p->Chunk[i]) OsFree(p->Chunk[i]);
    }
    UsbMemSet(p, 0, sizeof(*p));
}

/* ------------------------------------------------------------------ */
/* objects and values                                                   */
/* ------------------------------------------------------------------ */
static OBJ *NewObj(UCHAR kind, ULONG len)
{
    OBJ *o;
    ULONG size;
    if (len > (kind == V_PKG ? (ULONG)AML_PKG_MAX : AML_BUF_MAX)) return NULL;
    size = sizeof(OBJ) + (kind == V_PKG ? len * sizeof(VAL) : len + 1);
    if (size > AML_MEM_MAX - g_Mem) return NULL;
    o = (OBJ *)OsAlloc(size);
    if (!o) return NULL;
    UsbMemSet(o, 0, size);
    g_Mem += size;
    g_Work += size / 64;
    o->Ref = 1;
    o->Len = len;
    o->Size = size;
    o->Kind = kind;
    o->Dry = g_Dry;
    return o;
}

static BOOLEAN HasObj(const VAL *v)
{
    return (BOOLEAN)(v->Kind >= V_BUF && v->Kind <= V_ELEM && v->u.Obj);
}

/* FALSE for a value a write that cannot be decided may have changed */
static BOOLEAN Known(const VAL *v)
{
    return (BOOLEAN)(v->Kind != V_NONE && !(HasObj(v) && v->u.Obj->Unknown));
}

/* Nested packages are freed from a list, not by recursion. */
static void DropObj(OBJ *o)
{
    OBJ *list = NULL;
    if (--o->Ref) return;
    o->Next = NULL;
    list = o;
    while (list) {
        ULONG i;
        o = list;
        list = o->Next;
        if (o->Kind == V_PKG) {
            for (i = 0; i < o->Len; i++) {
                VAL *v = &o->d.Elem[i];
                if (HasObj(v) && --v->u.Obj->Ref == 0) {
                    v->u.Obj->Next = list;
                    list = v->u.Obj;
                }
            }
        }
        g_Mem -= o->Size;
        OsFree(o);
    }
}

static void Drop(VAL *v)
{
    OBJ *o = HasObj(v) ? v->u.Obj : NULL;
    UsbMemSet(v, 0, sizeof(*v));
    if (o) DropObj(o);
}

static void Share(VAL *dst, const VAL *src)
{
    *dst = *src;
    if (HasObj(dst)) dst->u.Obj->Ref++;
}

static void SetInt(VAL *v, ULONGLONG n)
{
    UsbMemSet(v, 0, sizeof(*v));
    v->Kind = V_INT;
    v->u.Int = g_Int32 ? n & 0xFFFFFFFFUL : n;
}

static void SetRef(VAL *v, UCHAR kind, ULONG index)
{
    UsbMemSet(v, 0, sizeof(*v));
    v->Kind = kind;
    v->Index = index;
}

static BOOLEAN NewVal(VAL *v, UCHAR kind, ULONG len)
{
    UsbMemSet(v, 0, sizeof(*v));
    v->u.Obj = NewObj(kind, len);
    if (!v->u.Obj) return FALSE;
    v->Kind = kind;
    return TRUE;
}

/* a private copy, as a store makes it */
static BOOLEAN Dup(VAL *dst, const VAL *src, int depth)
{
    ULONG i;
    if (src->Kind != V_BUF && src->Kind != V_STR && src->Kind != V_PKG) {
        Share(dst, src);
        return TRUE;
    }
    UsbMemSet(dst, 0, sizeof(*dst));
    if (depth >= AML_NEST || !NewVal(dst, src->Kind, src->u.Obj->Len)) return FALSE;
    if (src->Kind != V_PKG) {
        UsbMemCpy(dst->u.Obj->d.Byte, src->u.Obj->d.Byte, src->u.Obj->Len);
        return TRUE;
    }
    for (i = 0; i < src->u.Obj->Len; i++) {
        if (!Dup(&dst->u.Obj->d.Elem[i], &src->u.Obj->d.Elem[i], depth + 1)) {
            Drop(dst);
            return FALSE;
        }
    }
    return TRUE;
}

void AmlFree(AML_VAL *V)
{
    ULONG i;
    if (V == NULL) {
        return;
    }
    if (V->Kind == AMLV_BUF || V->Kind == AMLV_STR) {
        if (V->Buf) OsFree(V->Buf);
    } else if (V->Kind == AMLV_PKG && V->Pkg) {
        for (i = 0; i < V->Len; i++) AmlFree(&V->Pkg[i]);
        OsFree(V->Pkg);
    }
    UsbMemSet(V, 0, sizeof(*V));
}

void AmlSetInt(AML_VAL *V, ULONGLONG N)
{
    UsbMemSet(V, 0, sizeof(*V));
    V->Kind = AMLV_INT;
    V->Int = N;
}

BOOLEAN AmlAsInt(const AML_VAL *V, ULONGLONG *N)
{
    if (V == NULL) {
        return FALSE;
    }
    if (V->Kind == AMLV_INT) {
        *N = V->Int;
        return TRUE;
    }
    if (V->Kind == AMLV_BUF && V->Buf) {
        ULONGLONG v = 0;
        ULONG i, n = V->Len < 8 ? V->Len : 8;
        for (i = 0; i < n; i++) {
            v |= (ULONGLONG)V->Buf[i] << (8 * i);
        }
        *N = v;
        return TRUE;
    }
    return FALSE;
}

const AML_VAL *AmlPkgElem(const AML_VAL *V, ULONG I)
{
    if (V == NULL || V->Kind != AMLV_PKG || I >= V->Len) {
        return NULL;
    }
    return &V->Pkg[I];
}

static BOOLEAN Import(VAL *dst, const AML_VAL *src, int depth)
{
    ULONG i;
    UsbMemSet(dst, 0, sizeof(*dst));
    if (src->Kind == AMLV_INT) {
        SetInt(dst, src->Int);
    } else if (src->Kind == AMLV_BUF || src->Kind == AMLV_STR) {
        if (!NewVal(dst, (UCHAR)(src->Kind == AMLV_BUF ? V_BUF : V_STR), src->Len)) return FALSE;
        if (src->Buf) UsbMemCpy(dst->u.Obj->d.Byte, src->Buf, src->Len);
    } else if (src->Kind == AMLV_PKG) {
        if (depth >= AML_NEST || !NewVal(dst, V_PKG, src->Len)) return FALSE;
        for (i = 0; i < src->Len; i++) {
            if (!Import(&dst->u.Obj->d.Elem[i], &src->Pkg[i], depth + 1)) {
                Drop(dst);
                return FALSE;
            }
        }
    }
    return TRUE;
}

/* References inside a package have no meaning outside and become zero. */
static BOOLEAN Export(AML_VAL *dst, const VAL *src, int depth)
{
    ULONG i;
    AmlSetInt(dst, 0);
    if (src->Kind == V_INT) {
        dst->Int = src->u.Int;
    } else if (src->Kind == V_BUF || src->Kind == V_STR) {
        const OBJ *o = src->u.Obj;
        dst->Buf = (UCHAR *)OsAlloc(o->Len + 1);
        if (!dst->Buf) return FALSE;
        UsbMemCpy(dst->Buf, o->d.Byte, o->Len);
        dst->Buf[o->Len] = 0;
        dst->Kind = (UCHAR)(src->Kind == V_BUF ? AMLV_BUF : AMLV_STR);
        dst->Len = o->Len;
    } else if (src->Kind == V_PKG) {
        const OBJ *o = src->u.Obj;
        if (depth >= AML_NEST) return FALSE;
        dst->Pkg = (AML_VAL *)OsAlloc(sizeof(AML_VAL) * (o->Len ? o->Len : 1));
        if (!dst->Pkg) return FALSE;
        dst->Kind = AMLV_PKG;
        for (i = 0; i < o->Len; i++) {
            if (!Export(&dst->Pkg[i], &o->d.Elem[i], depth + 1)) {
                AmlFree(dst);
                return FALSE;
            }
            dst->Len++;
        }
    }
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* AML byte helpers                                                     */
/* ------------------------------------------------------------------ */
static BOOLEAN NameChar(UCHAR c, BOOLEAN first)
{
    if ((c >= 'A' && c <= 'Z') || c == '_') {
        return TRUE;
    }
    return (BOOLEAN)(!first && c >= '0' && c <= '9');
}

static BOOLEAN SegOk(const UCHAR *p)
{
    return (BOOLEAN)(NameChar(p[0], TRUE) && NameChar(p[1], FALSE) && NameChar(p[2], FALSE) && NameChar(p[3], FALSE));
}

/* 0 when the length does not cover itself */
static ULONG PkgLen(const UCHAR *p, ULONG avail, ULONG *hdr)
{
    ULONG n, len, i;
    *hdr = 1;
    if (!avail) return 0;
    n = p[0] >> 6;
    if (avail < n + 1) return 0;
    if (n == 0) return p[0] & 0x3F;
    len = p[0] & 0x0F;
    for (i = 0; i < n; i++) {
        len |= (ULONG)p[1 + i] << (4 + 8 * i);
    }
    *hdr = n + 1;
    return len;
}

typedef struct { int Up, Root, Count; const UCHAR *Seg; } NAME;

/* decode a NameString; returns its length (0 bad) */
static ULONG NameStr(const UCHAR *p, ULONG avail, NAME *n)
{
    ULONG o = 0;
    n->Up = n->Root = 0;
    n->Count = 1;
    n->Seg = NULL;
    if (avail && p[0] == '\\') {
        n->Root = 1;
        o = 1;
    } else {
        while (o < avail && p[o] == '^') { n->Up++; o++; }
    }
    if (o >= avail) return 0;
    if (p[o] == 0x2E) {
        n->Count = 2;
        o++;
    } else if (p[o] == 0x2F) {
        if (avail - o < 2) return 0;
        n->Count = p[o + 1];
        o += 2;
    } else if (p[o] == 0) {
        n->Count = 0;
        return o + 1;
    }
    if (!n->Count || avail - o < (ULONG)n->Count * 4) return 0;
    {
        int k;
        for (k = 0; k < n->Count; k++) if (!SegOk(p + o + k * 4)) return 0;
    }
    n->Seg = p + o;
    return o + (ULONG)n->Count * 4;
}

/* ------------------------------------------------------------------ */
/* namespace                                                            */
/* ------------------------------------------------------------------ */
static ULONG HashOf(int parent, ULONG seg)
{
    ULONG h = seg ^ (seg >> 15) ^ ((ULONG)parent * 0x9E3779B1UL);
    return (h ^ (h >> 16)) & (AML_HASH - 1);
}

static int Child(int parent, ULONG seg)
{
    int i;
    if (!g_Nodes.Count) return -1;
    for (i = g_Hash[HashOf(parent, seg)]; i > 0; i = NodeAt(i)->Next) {
        if (NodeAt(i)->Parent == parent && NodeAt(i)->Seg == seg && NodeAt(i)->Type != NT_REMOVED) return i;
    }
    return -1;
}

static int NewNode(int parent, ULONG seg, UCHAR type, UCHAR tab)
{
    int i = PoolAdd(&g_Nodes, sizeof(NODE), AML_CHUNK * AML_CHUNKS);
    NODE *n;
    ULONG h;
    if (i < 0) return -1;
    n = NodeAt(i);
    n->Seg = seg;
    n->Parent = parent;
    n->Type = type;
    n->Tab = tab;
    n->X = -1;
    if (i) {
        h = HashOf(parent, seg);
        n->Next = g_Hash[h];
        g_Hash[h] = i;
    }
    return i;
}

/* Names made while a method runs are the newest nodes, in reverse order at
   the head of their chains. */
static void PopNodes(int mark)
{
    while (g_Nodes.Count > mark) {
        NODE *n = NodeAt(g_Nodes.Count - 1);
        g_Hash[HashOf(n->Parent, n->Seg)] = n->Next;
        Drop(&n->Val);
        g_Nodes.Count--;
    }
}

static BOOLEAN Exists(int i)
{
    return (BOOLEAN)(i >= 0 && NodeAt(i)->Type != NT_EXTERN);
}

static int Unalias(int i)
{
    int k;
    for (k = 0; k < 8 && i >= 0 && NodeAt(i)->Type == NT_ALIAS; k++) i = NodeAt(i)->X;
    return i >= 0 && NodeAt(i)->Type == NT_ALIAS ? -1 : i;
}

/* the scope a NameString counts from */
static int NameBase(int scope, const NAME *n)
{
    int k;
    if (n->Root) return 0;
    for (k = 0; k < n->Up; k++) {
        if (scope <= 0) return -1;
        scope = NodeAt(scope)->Parent;
    }
    return scope;
}

/* Search rule: a single segment without a prefix is looked up through the
   parents. Extern gives the declaration of a missing object too. */
static int Lookup(int scope, const NAME *n, BOOLEAN external)
{
    int i = NameBase(scope, n), k;
    if (i < 0) return -1;
    if (!n->Count) return i;
    if (!n->Root && !n->Up && n->Count == 1) {
        int found = -1;
        for (;;) {
            k = Child(i, G32(n->Seg));
            if (Exists(k)) return k;
            if (k >= 0 && found < 0) found = k;
            if (i == 0) return external ? found : -1;
            i = NodeAt(i)->Parent;
        }
    }
    for (k = 0; k < n->Count; k++) {
        i = Child(Unalias(i), G32(n->Seg + k * 4));
        if (i < 0) return -1;
    }
    return external || Exists(i) ? i : -1;
}

/* dotted path without a leading backslash; FALSE when it does not fit */
static BOOLEAN NodePath(int i, char *out)
{
    int depth = 0, k = i, pos;
    while (k > 0) { depth++; k = NodeAt(k)->Parent; }
    if (!depth || depth * 5 > AML_PATH) {
        out[0] = 0;
        return FALSE;
    }
    pos = depth * 5 - 1;
    out[pos] = 0;
    for (k = i; k > 0; k = NodeAt(k)->Parent) {
        ULONG seg = NodeAt(k)->Seg;
        pos -= 4;
        out[pos] = (char)seg; out[pos + 1] = (char)(seg >> 8);
        out[pos + 2] = (char)(seg >> 16); out[pos + 3] = (char)(seg >> 24);
        if (pos) out[--pos] = '.';
    }
    return TRUE;
}

static int FindNode(const char *path)
{
    int i = 0;
    if (!path || !g_Nodes.Count) return -1;
    if (*path == '\\') path++;
    if (!*path) return -1;
    for (;;) {
        if (!path[0] || !path[1] || !path[2] || !path[3]) return -1;
        i = Child(i, G32((const UCHAR *)path));
        if (i < 0) return -1;
        path += 4;
        if (!*path) return Exists(i) ? i : -1;
        if (*path++ != '.') return -1;
    }
}

static int FindChild(int parent, const char *name)
{
    int i = parent < 0 ? -1 : Child(parent, G32((const UCHAR *)name));
    return Exists(i) ? i : -1;
}

/* Define the last segment of a NameString. -1: no room, no parent, or the
   name is defined already. */
static int Define(MACH *m, CALL *c, int scope, const NAME *n, UCHAR type, UCHAR tab)
{
    int parent = NameBase(scope, n), i, k;
    BOOLEAN doubt = (BOOLEAN)(m && m->Sp >= 0 && m->F[m->Sp].Doubt);
    ULONG seg;
    if (parent < 0 || !n->Count) return -1;
    for (k = 0; k < n->Count - 1; k++) {
        ULONG s = G32(n->Seg + k * 4);
        i = Unalias(Child(parent, s));
        if (i < 0 || !Exists(i)) {
            if (c) return -1;
            if (i < 0) {
                i = NewNode(parent, s, NT_SCOPE, tab);     /* a table that refers to another one */
                if (i < 0) return -1;
            } else {
                NodeAt(i)->Type = NT_SCOPE;
            }
            NodeAt(i)->State = 1;
        }
        parent = i;
    }
    seg = G32(n->Seg + k * 4);
    i = Child(parent, seg);
    if (doubt && i >= 0 && NodeAt(i)->Doubt && NodeAt(i)->Type != NT_SCOPE && type != NT_SCOPE) {
        /* one definition in each branch: which one counts is not known */
        NODE *old = NodeAt(i);
        if (old->Type != NT_METHOD || type != NT_METHOD) old->Arg = 0;
        Drop(&old->Val);
        old->Type = NT_DOUBT;
        return -1;
    }
    if (c) {
        if (i >= c->Mark) {
            Drop(&NodeAt(i)->Val);
            NodeAt(i)->Type = type;
            NodeAt(i)->Tab = tab;
            NodeAt(i)->State = 0;
            return i;
        }
        i = NewNode(parent, seg, type, tab);
        if (i >= 0) NodeAt(i)->Doubt = doubt;
        return i;
    }
    if (i >= 0) {
        NODE *old = NodeAt(i);
        if (old->Type == NT_EXTERN || (old->Type == NT_SCOPE && old->State && type != NT_SCOPE)) {
            old->Type = type;
            old->Tab = tab;
            old->State = 0;
            old->X = -1;
            old->Doubt = doubt;
            return i;
        }
        return type == NT_SCOPE && old->Type == NT_SCOPE ? i : -1;
    }
    i = NewNode(parent, seg, type, tab);
    if (i >= 0) NodeAt(i)->Doubt = doubt;
    return i;
}

static void AddDevice(int node, UCHAR tab, ULONG op, ULONG body, ULONG end)
{
    int i;
    if (node < 0) return;
    if (NodeAt(node)->X < 0) {
        DEVREC *d;
        i = PoolAdd(&g_Devs, sizeof(DEVREC), AML_CHUNK * AML_CHUNKS);
        if (i < 0) return;
        d = DevAt(i);
        d->Node = node;
        NodePath(node, d->Path);
#ifdef PLAT_NT_ACPI_IDENTITY
        d->Discovery.Node.table = (UCHAR)AcpiNtIdentTableIndex(T_(tab));
        d->Discovery.Node.offset = op - 36;
        d->Offset = op;
        d->End = end;
#endif
        NodeAt(node)->Tab = tab;
        NodeAt(node)->X = i;
        NodeAt(node)->State = 0;
    }
    (void)op; (void)end;
    i = PoolAdd(&g_Bodies, sizeof(BODY), AML_CHUNK * AML_CHUNKS);
    if (i < 0) return;
    BodyAt(i)->Node = node;
    BodyAt(i)->Tab = tab;
    BodyAt(i)->Body = body;
}

static BOOLEAN IsDevice(int i)
{
    return (BOOLEAN)(i > 0 && NodeAt(i)->Type == NT_SCOPE && NodeAt(i)->X >= 0);
}

/* ------------------------------------------------------------------ */
/* hardware access                                                      */
/* ------------------------------------------------------------------ */
static BOOLEAN PciAddress(int node, UCHAR *Bus, UCHAR *Dev, UCHAR *Fn);
static BOOLEAN RegionTerms(MACH *m, const NODE *r, ULONGLONG *base, ULONGLONG *len);
static int ReadField(MACH *m, int field, VAL *out, int depth);
static int WriteField(MACH *m, int field, const VAL *val, int depth);

static int DenyRestricted(void)
{
    AML_RESTRICTION *scope;

    if (g_Evaluating) g_EvalBlocked = TRUE;
    for (scope = g_Restriction; scope != NULL; scope = scope->Previous)
        scope->Blocked = TRUE;
    return AML_FAIL;
}

BOOLEAN AmlAllowMemory(ULONGLONG Base, ULONGLONG Length, AML_MEMORY_RANGE DefaultRange)
{
    const ULONGLONG limit = (ULONGLONG)0xFFFFFFFFUL + 1;
    AML_RESTRICTION *scope;

    if (!Length || Base >= limit || Length > limit - Base) {
        if (g_Restriction) DenyRestricted();
        return FALSE;
    }
    if (!g_Restriction) return (BOOLEAN)(DefaultRange && DefaultRange(NULL, Base, Length));
    for (scope = g_Restriction; scope != NULL; scope = scope->Previous) {
        if (g_EvalBlocked || scope->MemoryRange == NULL ||
            !scope->MemoryRange(scope->Context, Base, Length)) {
            DenyRestricted();
            return FALSE;
        }
    }
    return TRUE;
}

/* Module-level code and identifiers may read firmware memory. The chipset
   registers near 4 GB stay untouched. */
static BOOLEAN LoadRange(const void *Context, ULONGLONG Base, ULONGLONG Length)
{
    (void)Context;
    return (BOOLEAN)(Base < AML_LOAD_LIMIT && Length <= AML_LOAD_LIMIT - Base);
}

static BOOLEAN Capturing(void)
{
    AML_RESTRICTION *scope;
    for (scope = g_Restriction; scope != NULL; scope = scope->Previous) {
        if (!scope->AllowWrites) return TRUE;
    }
    return FALSE;
}

static void DropPage(void)
{
    if (g_Page) OsUnmapMmio(g_Page, 0x1000);
    g_Page = NULL;
}

static UCHAR *MapByte(ULONG pa)
{
    if (!g_Page || g_PagePa != (pa & ~0xFFFUL)) {
        DropPage();
        g_PagePa = pa & ~0xFFFUL;
        g_Page = (UCHAR *)OsMapMmio(0, g_PagePa, 0x1000);
        if (!g_Page) return NULL;
    }
    return g_Page + (pa & 0xFFF);
}

static BOOLEAN MemoryUnit(ULONG pa, ULONG width, BOOLEAN write, ULONG *val)
{
    UCHAR *va;
    ULONG i;
    if (width != 1 && !(pa & (width - 1))) {
        va = MapByte(pa);
        if (!va) return FALSE;
        if (write) {
            if (width == 2) MmioWr16(va, *val); else MmioWr32(va, *val);
        } else {
            *val = width == 2 ? MmioRd16(va) : MmioRd32(va);
        }
        return TRUE;
    }
    if (!write) *val = 0;
    for (i = 0; i < width; i++) {
        va = MapByte(pa + i);
        if (!va) return FALSE;
        if (write) MmioWr8(va, *val >> (8 * i));
        else *val |= (ULONG)MmioRd8(va) << (8 * i);
    }
    return TRUE;
}

/* Captured writes, by byte. Every later read sees them. */
static BOOLEAN ShadowUnit(UCHAR space, ULONG key, ULONG width, BOOLEAN write, BOOLEAN capture, ULONG *val)
{
    ULONG k;
    int i;
    g_Work += (ULONG)g_NShadow / 256;
    for (k = 0; k < width; k++) {
        for (i = 0; i < g_NShadow; i++) {
            if (g_Shadow[i].Key == key + k && g_Shadow[i].Space == space) break;
        }
        if (!write) {
            if (i < g_NShadow) *val = (*val & ~(0xFFUL << (8 * k))) | ((ULONG)g_Shadow[i].Data << (8 * k));
            continue;
        }
        if (i == g_NShadow) {
            if (!capture) continue;
            if (!g_Shadow) g_Shadow = (SHADOW *)OsAlloc(sizeof(SHADOW) * AML_SHADOW_MAX);
            if (!g_Shadow || g_NShadow == AML_SHADOW_MAX) {
                g_ShadowFull = TRUE;
                return FALSE;
            }
            g_Shadow[i].Key = key + k;
            g_Shadow[i].Space = space;
            g_NShadow++;
        }
        g_Shadow[i].Data = (UCHAR)(*val >> (8 * k));
    }
    return TRUE;
}

static BOOLEAN ResolveRegion(MACH *m, int rn)
{
    NODE *r = NodeAt(rn);
    ULONGLONG base = 0, len = 0;
    BOOLEAN ok;
    if (r->State) return (BOOLEAN)(r->State == 1);
    if (!r->A) return FALSE;
    r->State = 2;                       /* reject a recursive region expression */
    ok = RegionTerms(m, r, &base, &len);
    r->State = (UCHAR)(ok ? 1 : 0);
    if (ok) {
        r->Val.Kind = V_INT;
        r->Val.u.Int = base;
        r->B = len > 0xFFFFFFFFUL ? 0xFFFFFFFFUL : (ULONG)len;
    }
    return ok;
}

/* One access of 1, 2 or 4 bytes at a byte offset of a region. */
static int RegionUnit(MACH *m, int field, int rn, ULONG off, ULONG width, BOOLEAN write, ULONG *val)
{
    NODE *r = NodeAt(rn);
    UCHAR space = r->Arg;
    BOOLEAN capture = Capturing();
    AML_RESTRICTION *policy;
    ULONGLONG base;

    (void)field;
    /* Only SystemMemory, SystemIO and PCI_Config have handlers.
       Reject unsupported spaces before evaluating either region operand. */
    if (space > 2) {
        AML_TRACE(field, space, 0, width, AML_REFUSE);
        return AML_FAIL;
    }
    for (policy = g_Restriction; policy != NULL; policy = policy->Previous) {
        if (g_EvalBlocked || (space == 1 && !write) ||
            (space == 2 && (!policy->AllowPci || !policy->RouteResolved))) {
            AML_TRACE(field, space, 0, width, AML_REFUSE);
            return DenyRestricted();
        }
    }
    if (!ResolveRegion(m, rn)) return AML_FAIL;
    base = r->Val.u.Int;
    if (off > r->B || width > r->B - off) {
        return g_Restriction ? DenyRestricted() : AML_FAIL;
    }
    if (space == 0) {
        const ULONGLONG limit = (ULONGLONG)0xFFFFFFFFUL + 1;
        ULONG pa;
        if (base >= limit || off >= limit - base || width > limit - base - off) {
            AML_TRACE(field, space, 0xFFFFFFFFUL, width, AML_REFUSE);
            return g_Restriction ? DenyRestricted() : AML_FAIL;
        }
        pa = (ULONG)base + off;
        if (g_Restriction && !AmlAllowMemory(pa, width, NULL)) {
            AML_TRACE(field, space, pa, width, AML_REFUSE);
            return AML_FAIL;
        }
        for (policy = write && (g_Dry || !capture) ? g_Restriction : NULL; policy != NULL; policy = policy->Previous) {
            if (policy->AllowWrites && (!policy->WriteRange || !policy->WriteRange(policy->Context, pa, width))) {
                AML_TRACE(field, space, pa, width, AML_REFUSE);
                return DenyRestricted();
            }
        }
        AML_TRACE(field, space, pa, width, !write ? AML_READ : capture ? AML_CAPTURE : AML_WRITE);
        if (!(write && capture) && !MemoryUnit(pa, width, write, val)) return AML_FAIL;
        return ShadowUnit(0, pa, width, write, capture, val) ? AML_OK : AML_FAIL;
    }
    if (space == 1) {                                 /* SystemIO */
        ULONG port = (ULONG)base + off;
        if (base > 0xFFFF || port > 0xFFFF) return g_Restriction ? DenyRestricted() : AML_FAIL;
        if (g_Restriction) {
            /* a progress code for the firmware's debug port is dropped */
            if (write && port >= 0x80 && port + width <= 0x90) return AML_OK;
            AML_TRACE(field, space, port, width, AML_REFUSE);
            return DenyRestricted();
        }
        AML_TRACE(field, space, port, width, write ? AML_WRITE : AML_READ);
        if (write) {
            if (width == 1) OsOut8(port, (UCHAR)*val);
            else if (width == 2) OsOut16(port, (USHORT)*val);
            else OsOut32(port, *val);
        } else {
            *val = width == 1 ? OsIn8(port) : width == 2 ? OsIn16(port) : OsIn32(port);
        }
        return AML_OK;
    }
    {                                                 /* PCI_Config */
        UCHAR bus, dev, fn;
        int node = r->Parent;
        ULONG key;

        if (base >= 0x100 || off + width > 0x100 - (ULONG)base ||
            (g_Restriction && write && (ULONG)base + off < 0x40))
            return g_Restriction ? DenyRestricted() : AML_FAIL;  /* standard PCI header is read-only */
        while (node > 0 && !IsDevice(node)) node = NodeAt(node)->Parent;
        if (node <= 0 || !PciAddress(node, &bus, &dev, &fn)) return AML_FAIL;
        for (policy = g_Restriction; policy != NULL; policy = policy->Previous) {
            if (bus != policy->Bus || dev != policy->Dev || fn != policy->Fn) {
                AML_TRACE(field, space, ((ULONG)bus << 16) | ((ULONG)dev << 11) | ((ULONG)fn << 8), width, AML_REFUSE);
                return DenyRestricted();
            }
        }
        key = ((ULONG)bus << 16) | ((ULONG)dev << 11) | ((ULONG)fn << 8) | ((ULONG)base + off);
        AML_TRACE(field, space, key, width, !write ? AML_READ : capture ? AML_CAPTURE : AML_WRITE);
        if (!write) *val = OsPciRead(bus, dev, fn, (ULONG)base + off, (int)width);
        else if (!capture) OsPciWrite(bus, dev, fn, (ULONG)base + off, *val, (int)width);
        return ShadowUnit(2, key, width, write, capture, val) ? AML_OK : AML_FAIL;
    }
}

static int FieldUnit(MACH *m, int field, const FIELDSET *s, ULONG off, ULONG width, BOOLEAN write,
                     ULONG *val, int depth)
{
    VAL v;
    ULONGLONG n;
    int r;
    if (s->IndexN < 0) return RegionUnit(m, field, s->Region, off, width, write, val);
    /* A captured index write selects nothing in the hardware. */
    if (s->DataN < 0 || depth >= 3) return AML_FAIL;
    if (g_Restriction && Capturing()) return DenyRestricted();
    SetInt(&v, off);
    r = WriteField(m, s->IndexN, &v, depth + 1);
    if (r != AML_OK) return r;
    if (write) {
        SetInt(&v, *val);
        return WriteField(m, s->DataN, &v, depth + 1);
    }
    r = ReadField(m, s->DataN, &v, depth + 1);
    n = v.Kind == V_INT ? v.u.Int : 0;
    if (r == AML_OK && v.Kind != V_INT) r = AML_FAIL;
    Drop(&v);
    *val = (ULONG)n;
    return r;
}

static int CheckField(MACH *m, int field, BOOLEAN write)
{
    const FIELDSET *s;
    if (field < 0 || NodeAt(field)->Type != NT_FIELD || NodeAt(field)->X < 0) return AML_FAIL;
    s = SetAt(NodeAt(field)->X);
    if (s->Bank || !NodeAt(field)->B) return AML_FAIL;
    if (s->IndexN < 0 && (s->Region < 0 || NodeAt(s->Region)->Type != NT_REGION)) return AML_FAIL;
    /* The Global Lock and the mutexes here are not those of the ACPI driver. */
    if (write && g_Restriction && (g_Dry || !Capturing())) {
        int i;
        if (s->Flags & 0x10) return DenyRestricted();
        for (i = m ? m->Sp : -1; i >= 0; i--) {
            if (m->F[i].C && m->F[i].C->Held) return DenyRestricted();
        }
    }
    if (s->IndexN < 0 && NodeAt(s->Region)->Arg == 0 && !ResolveRegion(m, s->Region)) return AML_FAIL;
    return AML_OK;
}

static ULONG UnitWidth(const NODE *f, const FIELDSET *s, ULONG byte)
{
    ULONG w = f->Arg >= 3 && f->Arg <= 4 ? 4 : f->Arg == 2 ? 2 : 1;
    /* the last unit of a region may be shorter than the access */
    if (s->IndexN < 0 && NodeAt(s->Region)->State == 1 && w > 1 &&
        (byte / w) * w + w > NodeAt(s->Region)->B) w = 1;
    return w;
}

static BOOLEAN Spend(MACH *m, ULONG steps)
{
    if (!m) return TRUE;
    if (m->Steps <= steps) {
        m->Steps = 0;
        return FALSE;
    }
    m->Steps -= steps;
    return TRUE;
}

static int ReadField(MACH *m, int field, VAL *out, int depth)
{
    NODE *f;
    const FIELDSET *s;
    ULONG bits, done = 0, n, v, i;
    ULONGLONG num = 0;
    int r = CheckField(m, field, FALSE);
    UsbMemSet(out, 0, sizeof(*out));
    if (r != AML_OK) return r;
    f = NodeAt(field);
    s = SetAt(f->X);
    bits = f->B;
    if (bits > (g_Int32 ? 32UL : 64UL)) {
        if (bits / 8 >= AML_BUF_MAX || !NewVal(out, V_BUF, (bits + 7) / 8)) return AML_FAIL;
    }
    while (done < bits) {
        ULONG at = f->A + done, w = UnitWidth(f, s, at / 8), shift = at % (w * 8);
        n = w * 8 - shift;
        if (n > bits - done) n = bits - done;
        r = Spend(m, 1) ? FieldUnit(m, field, s, at / (w * 8) * w, w, FALSE, &v, depth) : AML_FAIL;
        if (r != AML_OK) {
            Drop(out);
            return r;
        }
        v >>= shift;
        if (n < 32) v &= (1UL << n) - 1;
        if (out->Kind == V_BUF) {
            for (i = 0; i < n; i++) {
                if (v & (1UL << i)) out->u.Obj->d.Byte[(done + i) / 8] |= (UCHAR)(1 << ((done + i) & 7));
            }
        } else {
            num |= (ULONGLONG)v << done;
        }
        done += n;
    }
    if (out->Kind != V_BUF) SetInt(out, num);
    return AML_OK;
}

static int WriteField(MACH *m, int field, const VAL *val, int depth)
{
    NODE *f;
    const FIELDSET *s;
    ULONG bits, done = 0, n, v, i, have;
    UCHAR num[8];
    const UCHAR *data = num;
    int r = CheckField(m, field, TRUE);
    if (r != AML_OK) return r;
    f = NodeAt(field);
    s = SetAt(f->X);
    bits = f->B;
    if (val->Kind == V_INT) {
        for (i = 0; i < 8; i++) num[i] = (UCHAR)(val->u.Int >> (8 * i));
        have = 64;
    } else if (val->Kind == V_BUF || val->Kind == V_STR) {
        data = val->u.Obj->d.Byte;
        have = val->u.Obj->Len * 8;
    } else {
        return AML_FAIL;
    }
    while (done < bits) {
        ULONG at = f->A + done, w = UnitWidth(f, s, at / 8), shift = at % (w * 8), old = 0, part = 0, mask;
        n = w * 8 - shift;
        if (n > bits - done) n = bits - done;
        if (!Spend(m, 1)) return AML_FAIL;
        for (i = 0; i < n && done + i < have; i++) {
            if (data[(done + i) / 8] & (1 << ((done + i) & 7))) part |= 1UL << i;
        }
        mask = n < 32 ? ((1UL << n) - 1) << shift : 0xFFFFFFFFUL;
        if (n != w * 8) {
            ULONG rule = (s->Flags >> 5) & 3;
            if (rule == 1) old = 0xFFFFFFFFUL;
            else if (rule != 2) {
                r = FieldUnit(m, field, s, at / (w * 8) * w, w, FALSE, &old, depth);
                if (r != AML_OK) return r;
            }
        }
        v = (old & ~mask) | (part << shift);
        r = FieldUnit(m, field, s, at / (w * 8) * w, w, TRUE, &v, depth);
        if (r != AML_OK) return r;
        done += n;
    }
    return AML_OK;
}

/* a field over a buffer */
static int ReadBuffField(const NODE *f, VAL *out)
{
    const OBJ *o = f->Val.Kind == V_BUF || f->Val.Kind == V_STR ? f->Val.u.Obj : NULL;
    ULONG i, bits = f->B;
    ULONGLONG n = 0;
    if (!o || o->Unknown || f->A > o->Len * 8 || bits > o->Len * 8 - f->A) return AML_FAIL;
    g_Work += bits / 64;
    if (bits > (g_Int32 ? 32UL : 64UL)) {
        if (!NewVal(out, V_BUF, (bits + 7) / 8)) return AML_FAIL;
    }
    for (i = 0; i < bits; i++) {
        if (!(o->d.Byte[(f->A + i) / 8] & (1 << ((f->A + i) & 7)))) continue;
        if (out->Kind == V_BUF) out->u.Obj->d.Byte[i / 8] |= (UCHAR)(1 << (i & 7));
        else n |= (ULONGLONG)1 << i;
    }
    if (out->Kind != V_BUF) SetInt(out, n);
    return AML_OK;
}

static int WriteBuffField(NODE *f, const VAL *val)
{
    OBJ *o = f->Val.Kind == V_BUF || f->Val.Kind == V_STR ? f->Val.u.Obj : NULL;
    ULONG i, bits = f->B;
    if (!o || f->A > o->Len * 8 || bits > o->Len * 8 - f->A || (g_Dry && !o->Dry)) return AML_FAIL;
    if (val->Kind != V_INT && val->Kind != V_BUF && val->Kind != V_STR) return AML_FAIL;
    g_Work += bits / 64;
    for (i = 0; i < bits; i++) {
        BOOLEAN bit;
        UCHAR *at = &o->d.Byte[(f->A + i) / 8], mask = (UCHAR)(1 << ((f->A + i) & 7));
        if (val->Kind == V_INT) bit = (BOOLEAN)(i < 64 && ((val->u.Int >> i) & 1));
        else bit = (BOOLEAN)(i / 8 < val->u.Obj->Len && (val->u.Obj->d.Byte[i / 8] >> (i & 7)) & 1);
        *at = (UCHAR)(bit ? *at | mask : *at & ~mask);
    }
    return AML_OK;
}

/* ------------------------------------------------------------------ */
/* named objects                                                        */
/* ------------------------------------------------------------------ */
/* Constant data: numbers, strings, buffers of a constant size, packages. */
static BOOLEAN BuildData(UCHAR tab, int scope, ULONG *pp, ULONG end, VAL *out, int depth)
{
    const UCHAR *T = T_(tab);
    ULONG p = *pp, avail, h, len, n, i;
    UCHAR op;
    NAME name;

    UsbMemSet(out, 0, sizeof(*out));
    if (p >= end) return FALSE;
    avail = end - p;
    op = T[p];
    switch (op) {
    case 0x00: SetInt(out, 0); *pp = p + 1; return TRUE;
    case 0x01: SetInt(out, 1); *pp = p + 1; return TRUE;
    case 0xFF: SetInt(out, ~(ULONGLONG)0); *pp = p + 1; return TRUE;
    case 0x0A: if (avail < 2) return FALSE; SetInt(out, T[p + 1]); *pp = p + 2; return TRUE;
    case 0x0B: if (avail < 3) return FALSE; SetInt(out, G16(T + p + 1)); *pp = p + 3; return TRUE;
    case 0x0C: if (avail < 5) return FALSE; SetInt(out, G32(T + p + 1)); *pp = p + 5; return TRUE;
    case 0x0E: if (avail < 9) return FALSE; SetInt(out, G64(T + p + 1)); *pp = p + 9; return TRUE;
    case 0x0D:
        for (n = 1; n < avail && T[p + n]; n++) {}
        g_Work += n / 64;
        if (n == avail || !NewVal(out, V_STR, n - 1)) return FALSE;
        UsbMemCpy(out->u.Obj->d.Byte, T + p + 1, n - 1);
        *pp = p + n + 1;
        return TRUE;
    case 0x11: case 0x12: case 0x13:
        len = PkgLen(T + p + 1, avail - 1, &h);
        if (len <= h || len > avail - 1) return FALSE;
        end = p + 1 + len;
        *pp = end;
        p += 1 + h;
        if (op == 0x12) {
            n = T[p++];
        } else {
            VAL size;
            /* a number only: another Buffer here would nest without a limit */
            if (p >= end || (T[p] > 0x01 && T[p] != 0xFF && (T[p] < 0x0A || T[p] > 0x0E || T[p] == 0x0D)))
                return FALSE;
            if (!BuildData(tab, scope, &p, end, &size, AML_NEST)) return FALSE;
            if (size.Kind != V_INT || size.u.Int > AML_BUF_MAX) {
                Drop(&size);
                return FALSE;
            }
            n = (ULONG)size.u.Int;
        }
        if (op == 0x11) {
            if (n < end - p) n = end - p;
            if (!NewVal(out, V_BUF, n)) return FALSE;
            UsbMemCpy(out->u.Obj->d.Byte, T + p, end - p);
            return TRUE;
        }
        if (depth >= AML_NEST || !NewVal(out, V_PKG, n)) return FALSE;
        for (i = 0; i < n && p < end; i++) {
            if (!BuildData(tab, scope, &p, end, &out->u.Obj->d.Elem[i], depth + 1)) {
                Drop(out);
                return FALSE;
            }
        }
        return TRUE;
    default:
        if (depth >= AML_NEST && depth) return FALSE;
        len = NameStr(T + p, avail, &name);
        if (!len) return FALSE;
        *pp = p + len;
        i = (ULONG)Lookup(scope, &name, FALSE);
        if ((int)i >= 0) SetRef(out, V_NODE, i);
        return TRUE;
    }
}

/* The value of a node; objects without a value give a reference to them. */
static int ReadNode(MACH *m, int i, VAL *out)
{
    NODE *n;
    UsbMemSet(out, 0, sizeof(*out));
    i = Unalias(i);
    if (i < 0 || i >= g_Nodes.Count) return AML_FAIL;
    n = NodeAt(i);
    switch (n->Type) {
    case NT_DOUBT:
        return AML_FAIL;
    case NT_NAME:
        if (n->Val.Kind == V_LAZY) {
            VAL v;
            ULONG p = n->A;
            BOOLEAN dry = g_Dry, ok;
            g_Dry = FALSE;                            /* the name keeps it */
            ok = BuildData(n->Tab, n->Parent, &p, n->B, &v, 0);
            g_Dry = dry;
            if (!ok) return AML_FAIL;
            n->Val = v;
        }
        Share(out, &n->Val);
        return AML_OK;
    case NT_FIELD:
        return ReadField(m, i, out, 0);
    case NT_BUFFLD:
        return ReadBuffField(n, out);
    case NT_EXTERN: case NT_REMOVED:
        return AML_FAIL;
    }
    SetRef(out, V_NODE, i);
    return AML_OK;
}

/* What a reference points at; any other value stays. */
static int Deref(MACH *m, const VAL *v, VAL *out)
{
    CALL *c = m->Sp >= 0 ? m->F[m->Sp].C : NULL;
    if (v->Kind == V_ELEM) {
        const OBJ *o = v->u.Obj;
        UsbMemSet(out, 0, sizeof(*out));
        if (v->Index >= o->Len || o->Unknown) return AML_FAIL;
        if (o->Kind != V_PKG) {
            SetInt(out, o->d.Byte[v->Index]);
            return AML_OK;
        }
        if (o->d.Elem[v->Index].Kind == V_NODE) return ReadNode(m, o->d.Elem[v->Index].Index, out);
        Share(out, &o->d.Elem[v->Index]);
        return AML_OK;
    }
    if (v->Kind == V_NODE) return ReadNode(m, v->Index, out);
    if (v->Kind == V_LOCAL || v->Kind == V_ARG) {
        if (!c) return AML_FAIL;
        Share(out, v->Kind == V_LOCAL ? &c->Local[v->Index] : &c->Arg[v->Index]);
        return AML_OK;
    }
    Share(out, v);
    return AML_OK;
}

static ULONGLONG BytesInt(const OBJ *o)
{
    ULONGLONG n = 0;
    ULONG i, len = g_Int32 ? 4 : 8;
    for (i = 0; i < o->Len && i < len; i++) n |= (ULONGLONG)o->d.Byte[i] << (8 * i);
    return n;
}

static ULONGLONG TextInt(const OBJ *o)
{
    ULONGLONG n = 0;
    ULONG i = 0;
    if (o->Len > 2 && o->d.Byte[0] == '0' && (o->d.Byte[1] | 32) == 'x') i = 2;
    for (; i < o->Len; i++) {
        UCHAR c = o->d.Byte[i];
        if (c >= '0' && c <= '9') c -= '0';
        else if ((c | 32) >= 'a' && (c | 32) <= 'f') c = (UCHAR)((c | 32) - 'a' + 10);
        else break;
        n = (n << 4) | c;
    }
    return n;
}

static BOOLEAN ToInt(MACH *m, const VAL *v, ULONGLONG *n)
{
    VAL d;
    BOOLEAN ok;
    if (v->Kind == V_INT) {
        *n = v->u.Int;
        return TRUE;
    }
    if (v->Kind == V_BUF) {
        *n = BytesInt(v->u.Obj);
        return TRUE;
    }
    if (v->Kind == V_STR) {
        *n = TextInt(v->u.Obj);
        return TRUE;
    }
    if (v->Kind != V_ELEM && v->Kind != V_NODE) return FALSE;
    if (Deref(m, v, &d) != AML_OK) return FALSE;
    ok = (BOOLEAN)(d.Kind != V_ELEM && d.Kind != V_NODE && ToInt(m, &d, n));
    Drop(&d);
    return ok;
}

static ULONG HexText(ULONGLONG n, UCHAR *out)
{
    static const char hex[] = "0123456789ABCDEF";
    ULONG i, digits = g_Int32 ? 8 : 16;
    for (i = 0; i < digits; i++) out[i] = (UCHAR)hex[(ULONG)(n >> (4 * (digits - 1 - i))) & 15];
    return digits;
}

/* Remember what a name held before the rehearsal. */
static BOOLEAN KeepOld(int i)
{
    NODE *n = NodeAt(i);
    VAL copy;
    if (g_NUndo == AML_UNDO_MAX || !Dup(&copy, &n->Val, 0)) return FALSE;
    g_Undo[g_NUndo].Node = i;
    g_Undo[g_NUndo++].Val = n->Val;
    n->Val = copy;
    return TRUE;
}

/* A store into a name keeps the type the name has. */
static int StoreName(MACH *m, int i, const VAL *val)
{
    NODE *n = NodeAt(i);
    VAL cur, v;
    int r = AML_OK;
    if (n->Val.Kind == V_LAZY) {
        r = ReadNode(m, i, &cur);
        Drop(&cur);
        if (r != AML_OK) return r;
    }
    if (g_Dry && !KeepOld(i)) return AML_FAIL;
    UsbMemSet(&v, 0, sizeof(v));
    if (n->Val.Kind == V_INT && (val->Kind == V_BUF || val->Kind == V_STR)) {
        SetInt(&v, val->Kind == V_BUF ? BytesInt(val->u.Obj) : TextInt(val->u.Obj));
    } else if (n->Val.Kind == V_BUF && n->Val.u.Obj->Len &&
               (val->Kind == V_INT || val->Kind == V_BUF || val->Kind == V_STR)) {
        OBJ *o = n->Val.u.Obj;
        ULONG k;
        for (k = 0; k < o->Len; k++) {
            if (val->Kind == V_INT) o->d.Byte[k] = (UCHAR)(k < 8 ? val->u.Int >> (8 * k) : 0);
            else o->d.Byte[k] = (UCHAR)(k < val->u.Obj->Len ? val->u.Obj->d.Byte[k] : 0);
        }
        return AML_OK;
    } else if (n->Val.Kind == V_STR && val->Kind == V_INT) {
        UCHAR text[16];
        ULONG len = HexText(val->u.Int, text);
        if (!NewVal(&v, V_STR, len)) return AML_FAIL;
        UsbMemCpy(v.u.Obj->d.Byte, text, len);
    } else if (val->Kind == V_ELEM) {
        return AML_FAIL;                              /* no reference outlives its method */
    } else if (!Dup(&v, val, 0)) {
        return AML_FAIL;
    }
    Drop(&n->Val);
    n->Val = v;
    return AML_OK;
}

/* No known value from here on. */
static void Forget(int i)
{
    if (i <= 0 || i >= g_Nodes.Count) return;
    if (NodeAt(i)->Type == NT_NAME) Drop(&NodeAt(i)->Val);
    if (NodeAt(i)->Type == NT_BUFFLD && HasObj(&NodeAt(i)->Val)) NodeAt(i)->Val.u.Obj->Unknown = TRUE;
}

static int StoreTo(MACH *m, const VAL *target, const VAL *val)
{
    CALL *c = m->Sp >= 0 ? m->F[m->Sp].C : NULL;
    VAL v;
    int i;
    if (m->Sp >= 0 && m->F[m->Sp].Doubt) {
        /* It may or may not happen: the value is unknown from here on. */
        if (target->Kind == V_LOCAL && c) Drop(&c->Local[target->Index]);
        if (target->Kind == V_NODE) {
            i = Unalias((int)target->Index);
            Forget(i);
        }
        if (target->Kind == V_ELEM) target->u.Obj->Unknown = TRUE;
        return AML_OK;
    }
    switch (target->Kind) {
    case V_NULL: case V_DEBUG:
        return AML_OK;
    case V_LOCAL:
        if (!c || !Dup(&v, val, 0)) return AML_FAIL;
        Drop(&c->Local[target->Index]);
        c->Local[target->Index] = v;
        return AML_OK;
    case V_ARG:
        if (!c) return AML_FAIL;
        if (c->Arg[target->Index].Kind == V_NODE || c->Arg[target->Index].Kind == V_ELEM) {
            VAL ref = c->Arg[target->Index];          /* the caller passed a reference */
            return StoreTo(m, &ref, val);
        }
        if (!Dup(&v, val, 0)) return AML_FAIL;
        Drop(&c->Arg[target->Index]);
        c->Arg[target->Index] = v;
        return AML_OK;
    case V_ELEM: {
        OBJ *o = target->u.Obj;
        ULONGLONG n;
        if (target->Index >= o->Len || (g_Dry && !o->Dry)) return AML_FAIL;
        if (o->Kind != V_PKG) {
            if (!ToInt(m, val, &n)) return AML_FAIL;
            o->d.Byte[target->Index] = (UCHAR)n;
            return AML_OK;
        }
        if (val->Kind == V_ELEM || !Dup(&v, val, 1)) return AML_FAIL;
        Drop(&o->d.Elem[target->Index]);
        o->d.Elem[target->Index] = v;
        return AML_OK;
    }
    case V_NODE:
        i = Unalias((int)target->Index);
        if (i < 0 || i >= g_Nodes.Count) return AML_FAIL;
        if (NodeAt(i)->Type == NT_NAME) return StoreName(m, i, val);
        if (NodeAt(i)->Type == NT_FIELD) return WriteField(m, i, val, 0);
        if (NodeAt(i)->Type == NT_BUFFLD) return WriteBuffField(NodeAt(i), val);
        return AML_FAIL;
    }
    return AML_FAIL;
}

/* ------------------------------------------------------------------ */
/* the machine                                                          */
/* ------------------------------------------------------------------ */
#define X(op) (0x100 | (op))

/* Operands. T: term. S: object reference. C: the same, may be missing.
   R: store target, may be null. N: name to define. b w d: constant bytes.
   L: package length. */
static const struct { USHORT Code; const char *Sig; } g_Ops[] = {
    { 0x06, "NN" }, { 0x08, "NT" }, { 0x10, "LN" }, { 0x11, "LT" }, { 0x12, "Lb" }, { 0x13, "LT" },
    { 0x14, "LNb" }, { 0x15, "Nbb" },
    { 0x70, "TS" }, { 0x71, "S" }, { 0x72, "TTR" }, { 0x73, "TTR" }, { 0x74, "TTR" }, { 0x75, "S" },
    { 0x76, "S" }, { 0x77, "TTR" }, { 0x78, "TTRR" }, { 0x79, "TTR" }, { 0x7A, "TTR" }, { 0x7B, "TTR" },
    { 0x7C, "TTR" }, { 0x7D, "TTR" }, { 0x7E, "TTR" }, { 0x7F, "TTR" }, { 0x80, "TR" }, { 0x81, "TR" },
    { 0x82, "TR" }, { 0x83, "T" }, { 0x84, "TTR" }, { 0x85, "TTR" }, { 0x86, "ST" }, { 0x87, "S" },
    { 0x88, "TTR" }, { 0x89, "TbTbTT" }, { 0x8A, "TTN" }, { 0x8B, "TTN" }, { 0x8C, "TTN" }, { 0x8D, "TTN" },
    { 0x8E, "S" }, { 0x8F, "TTN" }, { 0x90, "TT" }, { 0x91, "TT" }, { 0x92, "T" }, { 0x93, "TT" },
    { 0x94, "TT" }, { 0x95, "TT" }, { 0x96, "TR" }, { 0x97, "TR" }, { 0x98, "TR" }, { 0x99, "TR" },
    { 0x9C, "TTR" }, { 0x9D, "TS" }, { 0x9E, "TTTR" }, { 0x9F, "" }, { 0xA0, "LT" }, { 0xA1, "L" },
    { 0xA2, "LT" }, { 0xA3, "" }, { 0xA4, "T" }, { 0xA5, "" }, { 0xCC, "" },
    { X(0x01), "Nb" }, { X(0x02), "N" }, { X(0x12), "CR" }, { X(0x13), "TTTN" }, { X(0x1F), "TTTTTT" },
    { X(0x20), "SR" }, { X(0x21), "T" }, { X(0x22), "T" }, { X(0x23), "Sw" }, { X(0x24), "S" },
    { X(0x25), "ST" }, { X(0x26), "S" }, { X(0x27), "S" }, { X(0x28), "TR" }, { X(0x29), "TR" },
    { X(0x2A), "S" }, { X(0x30), "" }, { X(0x32), "bdT" }, { X(0x33), "" },
    { X(0x80), "NbTT" }, { X(0x81), "LSb" }, { X(0x82), "LN" }, { X(0x83), "LNbdb" }, { X(0x84), "LNbw" },
    { X(0x85), "LN" }, { X(0x86), "LSSb" }, { X(0x87), "LSSTb" }, { X(0x88), "NTTT" },
    { 0, NULL }
};

static const char *OpSig(USHORT code)
{
    int i;
    for (i = 0; g_Ops[i].Sig; i++) if (g_Ops[i].Code == code) return g_Ops[i].Sig;
    return NULL;
}

static ULONG OpCode(const UCHAR *T, ULONG p, ULONG end, USHORT *code)
{
    if (p >= end) return 0;
    if (T[p] != 0x5B) {
        *code = T[p];
        return 1;
    }
    if (end - p < 2) return 0;
    *code = (USHORT)X(T[p + 1]);
    return 2;
}

/* The length of one term without executing it. */
static BOOLEAN SkipTerm(MACH *m, UCHAR tab, int scope, ULONG *pp, ULONG end, char kind, int depth)
{
    const UCHAR *T = T_(tab);
    ULONG p = *pp, n, h, args = 0;
    USHORT code;
    const char *sig;
    NAME name;

    if (depth > 12 || p >= end || !Spend(m, 1)) return FALSE;
    n = T[p];
    if (kind == 'b' || kind == 'w' || kind == 'd') {
        n = kind == 'b' ? 1 : kind == 'w' ? 2 : 4;
        if (end - p < n) return FALSE;
        *pp = p + n;
        return TRUE;
    }
    if (kind != 'N') {
        ULONG size = n == 0x0A ? 2 : n == 0x0B ? 3 : n == 0x0C ? 5 : n == 0x0E ? 9 :
                     n <= 1 || n == 0xFF || (n >= 0x60 && n <= 0x6E) ? 1 : 0;
        if (size) {
            if (end - p < size) return FALSE;
            *pp = p + size;
            return TRUE;
        }
        if (n == 0x0D) {
            for (p++; p < end && T[p]; p++) {}
            g_Work += (p - *pp) / 64;
            *pp = p + 1;
            return (BOOLEAN)(p < end);
        }
        if (n == 0x5B && end - p >= 2 && T[p + 1] == 0x31) {
            *pp = p + 2;
            return TRUE;
        }
    }
    n = NameStr(T + p, end - p, &name);
    if (n) {
        p += n;
        if (kind == 'T') {
            int i = Unalias(Lookup(scope, &name, TRUE));
            if (i >= 0 && (NodeAt(i)->Type == NT_METHOD || NodeAt(i)->Type == NT_EXTERN || NodeAt(i)->Type == NT_DOUBT))
                args = NodeAt(i)->Arg;
            else if (i < 0) return FALSE;             /* it may be a method with arguments */
        }
        while (args--) if (!SkipTerm(m, tab, scope, &p, end, 'T', depth + 1)) return FALSE;
        *pp = p;
        return TRUE;
    }
    if (kind == 'N') return FALSE;
    n = OpCode(T, p, end, &code);
    if (!n || (sig = OpSig(code)) == NULL) return FALSE;
    p += n;
    if (sig[0] == 'L') {
        n = PkgLen(T + p, end - p, &h);
        if (n < h || n > end - p) return FALSE;
        *pp = p + n;
        return TRUE;
    }
    for (; *sig; sig++) if (!SkipTerm(m, tab, scope, &p, end, *sig, depth + 1)) return FALSE;
    *pp = p;
    return TRUE;
}

static void EndCall(MACH *m, CALL *c)
{
    int i;
    PopNodes(c->Mark);
    g_Sets.Count = c->SetMark;
    for (i = 0; i < 7; i++) Drop(&c->Arg[i]);
    for (i = 0; i < 8; i++) Drop(&c->Local[i]);
    OsFree(c);
    m->Calls--;
}

static void PopFrame(MACH *m)
{
    FRAME *f = &m->F[m->Sp--];
    int i;
    for (i = 0; i < 6; i++) Drop(&f->V[i]);
    if (f->Own) EndCall(m, f->Own);
}

static FRAME *Push(MACH *m, UCHAR kind, UCHAR tab, int scope, ULONG p, ULONG end, CALL *c)
{
    FRAME *f;
    if (m->Sp + 1 >= AML_FRAMES) return NULL;
    f = &m->F[++m->Sp];
    UsbMemSet(f, 0, sizeof(*f));
    f->Kind = kind;
    f->Tab = tab;
    f->Scope = scope;
    f->Start = f->P = p;
    f->End = end;
    f->C = c;
    f->Node = -1;
    f->Doubt = (BOOLEAN)(m->Sp && f[-1].Doubt);
    return f;
}

/* Hands the result of the top frame to the frame below. Takes over *v. */
static int Finish(MACH *m, VAL *v)
{
    ULONG p = m->F[m->Sp].P;
    FRAME *f;
    PopFrame(m);
    if (m->Sp < 0) {
        Drop(&m->Ret);
        m->Ret = *v;
        return AML_OK;
    }
    f = &m->F[m->Sp];
    if (f->Kind != F_BLOCK && p > f->End) {
        Drop(v);
        return AML_FAIL;
    }
    f->P = p;
    if (f->Kind == F_BLOCK) {
        Drop(v);
        return AML_OK;
    }
    if (f->Kind == F_CALL) f->Own->Arg[f->N++] = *v;
    else {
        f->V[f->N++] = *v;
        f->Sig++;
    }
    return AML_OK;
}

static int FinishInt(MACH *m, ULONGLONG n)
{
    VAL v;
    SetInt(&v, n);
    return Finish(m, &v);
}

/* store the result, then hand it on */
static int FinishStore(MACH *m, int target, VAL *v)
{
    int r = StoreTo(m, &m->F[m->Sp].V[target], v);
    if (r != AML_OK) {
        Drop(v);
        return r;
    }
    return Finish(m, v);
}

/* the predefined names \_OSI, \_OS and \_REV */
static int Builtin(const NAME *n)
{
    ULONG seg;
    if (n->Count != 1 || n->Up) return 0;
    seg = G32(n->Seg);
    if (seg == G32((const UCHAR *)"_OSI")) return 1;
    if (seg == G32((const UCHAR *)"_OS_")) return 2;
    if (seg == G32((const UCHAR *)"_REV")) return 3;
    return 0;
}

static BOOLEAN IsMutexGl(const NAME *n)
{
    return (BOOLEAN)(n->Count == 1 && G32(n->Seg) == G32((const UCHAR *)"_GL_"));
}

static int PushTerm(MACH *m, FRAME *f)
{
    USHORT code;
    ULONG n = OpCode(T_(f->Tab), f->P, f->End, &code);
    const char *sig = n ? OpSig(code) : NULL;
    FRAME *t;
    if (!sig) return AML_FAIL;
    t = Push(m, F_TERM, f->Tab, f->Scope, f->P, f->End, f->C);
    if (!t) return AML_FAIL;
    t->P += n;
    t->Code = code;
    t->Sig = sig;
    return AML_OK;
}

static int PushCall(MACH *m, FRAME *f, int node, ULONG skip)
{
    CALL *c;
    FRAME *t;
    if (m->Calls >= AML_CALLS) return AML_FAIL;
    t = Push(m, F_CALL, f->Tab, f->Scope, f->P, f->End, f->C);
    if (!t) return AML_FAIL;
    t->P += skip;
    t->Node = node;
    c = (CALL *)OsAlloc(sizeof(CALL));
    if (!c) return AML_FAIL;
    UsbMemSet(c, 0, sizeof(*c));
    c->Node = node;
    c->Mark = g_Nodes.Count;
    c->SetMark = g_Sets.Count;
    t->Own = c;
    m->Calls++;
    return AML_OK;
}

/* Read the next operand of the top frame, or push a frame that will. */
static int Operand(MACH *m, char kind)
{
    FRAME *f = &m->F[m->Sp];
    CALL *c = f->C;
    VAL *v = f->Kind == F_CALL ? &f->Own->Arg[f->N] : &f->V[f->N];
    const UCHAR *T = T_(f->Tab);
    ULONG p = f->P, avail, n, h;
    int i;
    UCHAR op;
    NAME name;

    if (p >= f->End) return AML_FAIL;
    avail = f->End - p;
    op = T[p];
    if (kind == 'L') {
        n = PkgLen(T + p, avail, &h);
        if (n < h || n > avail) return AML_FAIL;
        f->End = p + n;
        f->P = p + h;
        f->Sig++;
        return AML_OK;
    }
    if (kind == 'b' || kind == 'w' || kind == 'd') {
        n = kind == 'b' ? 1 : kind == 'w' ? 2 : 4;
        if (avail < n) return AML_FAIL;
        SetInt(v, n == 1 ? op : n == 2 ? G16(T + p) : G32(T + p));
        f->P += n;
        goto taken;
    }
    if (kind == 'N') {
        n = NameStr(T + p, avail, &name);
        if (!n) return AML_FAIL;
        SetRef(v, V_NONE, p);
        f->P += n;
        f->Aux = f->P;
        goto taken;
    }
    if (op >= 0x60 && op <= 0x6E) {
        VAL ref;
        if (!c) return AML_FAIL;
        SetRef(&ref, (UCHAR)(op < 0x68 ? V_LOCAL : V_ARG), op < 0x68 ? op - 0x60 : op - 0x68);
        if (kind == 'T') {
            Share(v, op < 0x68 ? &c->Local[ref.Index] : &c->Arg[ref.Index]);
            if (v->Kind == V_NONE) return AML_FAIL;   /* never set */
        } else {
            *v = ref;
        }
        f->P++;
        goto taken;
    }
    if (kind == 'R' && op == 0) {
        SetRef(v, V_NULL, 0);
        f->P++;
        goto taken;
    }
    if (op == 0x5B && avail >= 2 && T[p + 1] == 0x31) {
        SetRef(v, V_DEBUG, 0);
        f->P += 2;
        goto taken;
    }
    n = NameStr(T + p, avail, &name);
    if (n && name.Count) {
        i = Lookup(f->Scope, &name, FALSE);
        if (kind == 'T') {
            int b = Builtin(&name);
            if (b == 1 && !Exists(FindChild(0, "_OSI"))) {
                FRAME *t = Push(m, F_TERM, f->Tab, f->Scope, p, f->End, f->C);
                if (!t) return AML_FAIL;
                t->P += n;
                t->Code = X(0xFF);
                t->Sig = "T";
                return AML_OK;
            }
            if (b == 2) {
                static const char os[] = "Microsoft Windows NT";
                if (!NewVal(v, V_STR, sizeof(os) - 1)) return AML_FAIL;
                UsbMemCpy(v->u.Obj->d.Byte, os, sizeof(os) - 1);
            } else if (b == 3) {
                SetInt(v, 2);
            } else {
                i = Unalias(i);
                if (i < 0) return AML_FAIL;
                if (NodeAt(i)->Type == NT_METHOD) return PushCall(m, f, i, n);
                h = (ULONG)ReadNode(m, i, v);
                if (h != AML_OK) return (int)h;
                if (!Known(v)) return AML_FAIL;
            }
        } else if (i >= 0) {
            SetRef(v, V_NODE, i);
        } else if (IsMutexGl(&name)) {
            return g_Restriction ? DenyRestricted() : AML_FAIL;
        } else if (kind == 'C') {
            SetRef(v, V_NONE, Builtin(&name) != 0);
        } else {
            return AML_FAIL;
        }
        f->P += n;
        goto taken;
    }
    if (op < 0x10 || op == 0xFF) {
        ULONG q = p;
        if (kind != 'T' || !BuildData(f->Tab, f->Scope, &q, f->End, v, 0)) return AML_FAIL;
        f->P = q;
        goto taken;
    }
    if (kind == 'T' && f->Code == 0x08 && !c && op >= 0x11 && op <= 0x13) {
        n = PkgLen(T + p + 1, avail - 1, &h);         /* read when it is used */
        if (n < h || n > avail - 1) return AML_FAIL;
        SetRef(v, V_LAZY, p);
        f->P = p + 1 + n;
        goto taken;
    }
    return PushTerm(m, f);

taken:
    f->N++;
    if (f->Kind != F_CALL) f->Sig++;
    return AML_OK;
}

static BOOLEAN TextOf(MACH *m, const VAL *v, VAL *out)
{
    ULONGLONG n;
    UCHAR text[16];
    ULONG len;
    if (v->Kind == V_STR) {
        Share(out, v);
        return TRUE;
    }
    if (v->Kind == V_BUF) {
        if (!NewVal(out, V_STR, v->u.Obj->Len)) return FALSE;
        UsbMemCpy(out->u.Obj->d.Byte, v->u.Obj->d.Byte, v->u.Obj->Len);
        return TRUE;
    }
    if (!ToInt(m, v, &n)) return FALSE;
    len = HexText(n, text);
    if (!NewVal(out, V_STR, len)) return FALSE;
    UsbMemCpy(out->u.Obj->d.Byte, text, len);
    return TRUE;
}

static BOOLEAN BytesOf(MACH *m, const VAL *v, VAL *out)
{
    ULONGLONG n;
    ULONG i;
    UsbMemSet(out, 0, sizeof(*out));
    if (v->Kind == V_BUF) {
        Share(out, v);
        return TRUE;
    }
    if (v->Kind == V_STR) {
        if (!NewVal(out, V_BUF, v->u.Obj->Len + (v->u.Obj->Len ? 1 : 0))) return FALSE;
        UsbMemCpy(out->u.Obj->d.Byte, v->u.Obj->d.Byte, v->u.Obj->Len);
        return TRUE;
    }
    if (!ToInt(m, v, &n) || !NewVal(out, V_BUF, g_Int32 ? 4 : 8)) return FALSE;
    for (i = 0; i < out->u.Obj->Len; i++) out->u.Obj->d.Byte[i] = (UCHAR)(n >> (8 * i));
    return TRUE;
}

static BOOLEAN JoinObj(VAL *out, UCHAR kind, const OBJ *a, ULONG an, const OBJ *b, ULONG bn, ULONG more)
{
    if (!NewVal(out, kind, an + bn + more)) return FALSE;
    UsbMemCpy(out->u.Obj->d.Byte, a->d.Byte, an);
    UsbMemCpy(out->u.Obj->d.Byte + an, b->d.Byte, bn);
    return TRUE;
}

/* <0, 0, >0 by the type of the left operand; -2 when they do not compare */
static int Compare(MACH *m, const VAL *a, const VAL *b)
{
    ULONGLONG x, y;
    if ((a->Kind == V_STR || a->Kind == V_BUF) && a->Kind == b->Kind) {
        const OBJ *p = a->u.Obj, *q = b->u.Obj;
        ULONG i;
        for (i = 0; i < p->Len && i < q->Len; i++) {
            if (p->d.Byte[i] != q->d.Byte[i]) return p->d.Byte[i] < q->d.Byte[i] ? -1 : 1;
        }
        return p->Len == q->Len ? 0 : p->Len < q->Len ? -1 : 1;
    }
    if (!ToInt(m, a, &x) || !ToInt(m, b, &y)) return -2;
    return x == y ? 0 : x < y ? -1 : 1;
}

static BOOLEAN KnownSystem(const VAL *v)
{
    static const char *const w[] = { "Windows 2001", "Windows 2001 SP1", "Windows 2001 SP2",
                                     "Windows 2001.1", "Windows 2006", "Windows 2006.1",
                                     "Windows 2006 SP1", "Windows 2009", "Windows 2012",
                                     "Windows 2013", "Windows 2015", "Extended Address Space Descriptor", NULL };
    int k;
    if (v->Kind != V_STR) return FALSE;
    for (k = 0; w[k]; k++) if (SameText(w[k], (const char *)v->u.Obj->d.Byte)) return TRUE;
    return FALSE;
}

static ULONG ResourceEnd(const OBJ *o)
{
    ULONG i = 0;
    while (i < o->Len) {
        if ((o->d.Byte[i] >> 3) == 0x0F) return i;
        if (o->d.Byte[i] & 0x80) {
            if (o->Len - i < 3) break;
            i += 3 + G16(o->d.Byte + i + 1);
        } else {
            i += 1 + (o->d.Byte[i] & 7);
        }
    }
    return o->Len;
}

static BOOLEAN MatchOne(ULONGLONG op, ULONGLONG x, ULONGLONG y)
{
    switch ((ULONG)op) {
    case 0: return TRUE;
    case 1: return (BOOLEAN)(x == y);
    case 2: return (BOOLEAN)(x <= y);
    case 3: return (BOOLEAN)(x < y);
    case 4: return (BOOLEAN)(x >= y);
    case 5: return (BOOLEAN)(x > y);
    }
    return FALSE;
}

static ULONGLONG TickNow(void)
{
    /* Skipped delays count, so that a wait for a deadline ends. */
    return ((ULONGLONG)OsTimeMs() + g_DelayMs) * 10000;
}

static int Delay(MACH *m, ULONGLONG us, BOOLEAN sleep)
{
    if ((ULONG)us >= m->Delay) return AML_FAIL;
    m->Delay -= (ULONG)us;
    g_DelayMs += (ULONG)us / 1000;
    if (g_Restriction && Capturing()) return AML_OK;  /* nothing in the hardware to wait for */
    if (sleep) OsSleepMs((ULONG)us / 1000);
    else OsStallUs((ULONG)us);
    return AML_OK;
}

static BOOLEAN AsName(const FRAME *f, int operand, NAME *n)
{
    ULONG p = f->V[operand].Index;
    return (BOOLEAN)(NameStr(T_(f->Tab) + p, f->End - p, n) != 0);
}

/* The units of a Field or IndexField term. */
static BOOLEAN FieldList(MACH *m, FRAME *f, FIELDSET base)
{
    const UCHAR *T = T_(f->Tab);
    ULONG p = f->P, end = f->End, bit = 0, h, w;
    UCHAR access = (UCHAR)(base.Flags & 0x0F);
    int set = PoolAdd(&g_Sets, sizeof(FIELDSET), AML_CHUNK * AML_CHUNKS);

    if (set < 0) return FALSE;
    base.Tab = f->Tab;
    *SetAt(set) = base;
    while (p < end) {
        UCHAR c = T[p];
        if (!Spend(m, 1)) return FALSE;
        if (c == 0) {                                 /* ReservedField */
            w = PkgLen(T + p + 1, end - p - 1, &h);
            p += 1 + h;
            bit += w;
        } else if (c == 1 || c == 3) {                /* AccessField, ExtendedAccessField */
            if (end - p < (c == 1 ? 3UL : 4UL)) return FALSE;
            access = (UCHAR)(T[p + 1] & 0x0F);
            p += c == 1 ? 3 : 4;
        } else if (c == 2) {                          /* ConnectField */
            NAME n;
            set = PoolAdd(&g_Sets, sizeof(FIELDSET), AML_CHUNK * AML_CHUNKS);
            if (set < 0 || end - p < 2) return FALSE;
            if (T[p + 1] == 0x11) {
                w = PkgLen(T + p + 2, end - p - 2, &h);
                if (w <= h || w > end - p - 2) return FALSE;
                p += 2 + w;
            } else {
                w = NameStr(T + p + 1, end - p - 1, &n);
                if (!w) return FALSE;
                p += 1 + w;
            }
            bit = 0;
            *SetAt(set) = base;
        } else if (end - p > 4 && SegOk(T + p)) {
            NAME n;
            int i;
            w = PkgLen(T + p + 4, end - p - 4, &h);
            n.Up = n.Root = 0;
            n.Count = 1;
            n.Seg = T + p;
            i = Define(m, f->C, f->Scope, &n, NT_FIELD, f->Tab);
            if (i >= 0) {
                NodeAt(i)->X = set;
                NodeAt(i)->A = bit;
                NodeAt(i)->B = w;
                NodeAt(i)->Arg = access;
            }
            bit += w;
            p += 4 + h;
        } else {
            return FALSE;
        }
        if (bit > 0x7FFFFFFFUL) return FALSE;
    }
    f->P = end;
    return TRUE;
}

static int NewBlock(MACH *m, UCHAR tab, int scope, ULONG p, ULONG end, CALL *c, BOOLEAN loop)
{
    FRAME *b = Push(m, F_BLOCK, tab, scope, p, end, c);
    if (!b) return AML_FAIL;
    b->Loop = loop;
    return AML_OK;
}

/* All operands of the top frame are there. */
static int Perform(MACH *m)
{
    FRAME *f = &m->F[m->Sp];
    FRAME *up = m->Sp ? &m->F[m->Sp - 1] : NULL;
    VAL *V = f->V, v, t;
    CALL *c = f->C;
    ULONGLONG x = 0, y = 0, z = 0;
    ULONG n, i;
    int r, node;
    NAME name;

    UsbMemSet(&v, 0, sizeof(v));
    UsbMemSet(&t, 0, sizeof(t));
    switch (f->Code) {
    case 0x06:                                        /* Alias */
        if (!AsName(f, 0, &name)) return AML_FAIL;
        r = Lookup(f->Scope, &name, FALSE);
        if (!AsName(f, 1, &name)) return AML_FAIL;
        node = Define(m, c, f->Scope, &name, NT_ALIAS, f->Tab);
        if (node >= 0) NodeAt(node)->X = r == node ? -1 : r;
        return FinishInt(m, 0);
    case 0x08:                                        /* Name */
        if (!AsName(f, 0, &name)) return AML_FAIL;
        if (V[1].Kind != V_LAZY && !Dup(&v, &V[1], 0)) return AML_FAIL;
        if (v.Kind == V_ELEM) {
            Drop(&v);
            return AML_FAIL;
        }
        node = Define(m, c, f->Scope, &name, NT_NAME, f->Tab);
        if (node >= 0) {
            NodeAt(node)->A = f->Aux;
            NodeAt(node)->B = f->P;
            if (V[1].Kind == V_LAZY) NodeAt(node)->Val.Kind = V_LAZY;
            else NodeAt(node)->Val = v;
        } else {
            Drop(&v);
        }
        return FinishInt(m, 0);
    case 0x10: case X(0x82): case X(0x83): case X(0x84): case X(0x85): {
        UCHAR tab = f->Tab;
        ULONG p = f->P, end = f->End, start = f->Start;
        BOOLEAN device = (BOOLEAN)(f->Code == X(0x82));
        /* a statement of a term list, not an operand */
        if (c || !up || up->Kind != F_BLOCK || !AsName(f, 0, &name)) return AML_FAIL;
        node = name.Count ? Lookup(f->Scope, &name, FALSE) : NameBase(f->Scope, &name);
        if (f->Code != 0x10 || node < 0) node = Define(m, NULL, f->Scope, &name, NT_SCOPE, tab);
        else node = Unalias(node);
        if (device) AddDevice(node, tab, start, p, end);
        else if (node > 0 && f->Code != 0x10) NodeAt(node)->State = 0;
        f->P = end;
        r = FinishInt(m, 0);
        if (r != AML_OK || node < 0 || NodeAt(node)->Type != NT_SCOPE) return r;
        return NewBlock(m, tab, node, p, end, NULL, FALSE);
    }
    case 0x14:                                        /* Method */
        if (!AsName(f, 0, &name)) return AML_FAIL;
        node = Define(m, c, f->Scope, &name, NT_METHOD, f->Tab);
        if (node >= 0) {
            NodeAt(node)->A = f->P;
            NodeAt(node)->B = f->End;
            NodeAt(node)->Arg = (UCHAR)(V[1].u.Int & 7);
        }
        f->P = f->End;
        return FinishInt(m, 0);
    case 0x15:                                        /* External */
        if (!AsName(f, 0, &name)) return AML_FAIL;
        if (!c && name.Count && Lookup(f->Scope, &name, TRUE) < 0) {
            NAME parent = name;
            parent.Count--;
            node = parent.Count ? Lookup(f->Scope, &parent, FALSE) : NameBase(f->Scope, &name);
            if (node >= 0) node = NewNode(node, G32(name.Seg + parent.Count * 4), NT_EXTERN, f->Tab);
            if (node >= 0) NodeAt(node)->Arg = (UCHAR)(V[1].u.Int == 8 ? V[2].u.Int & 7 : 0);
        }
        return FinishInt(m, 0);
    case X(0x01): case X(0x02):                       /* Mutex, Event */
        if (!AsName(f, 0, &name)) return AML_FAIL;
        Define(m, c, f->Scope, &name, (UCHAR)(f->Code == X(0x01) ? NT_MUTEX : NT_EVENT), f->Tab);
        return FinishInt(m, 0);
    case X(0x80):                                     /* OperationRegion */
        if (!AsName(f, 0, &name) || !ToInt(m, &V[2], &x) || !ToInt(m, &V[3], &y)) return AML_FAIL;
        node = Define(m, c, f->Scope, &name, NT_REGION, f->Tab);
        if (node >= 0) {
            NodeAt(node)->Arg = (UCHAR)V[1].u.Int;
            NodeAt(node)->B = y > 0xFFFFFFFFUL ? 0xFFFFFFFFUL : (ULONG)y;
            NodeAt(node)->State = 1;
            NodeAt(node)->Val.Kind = V_INT;
            NodeAt(node)->Val.u.Int = x;
        }
        return FinishInt(m, 0);
    case X(0x88):                                     /* DataTableRegion: no handler */
        if (!AsName(f, 0, &name)) return AML_FAIL;
        node = Define(m, c, f->Scope, &name, NT_REGION, f->Tab);
        if (node >= 0) NodeAt(node)->Arg = 0x7E;
        return FinishInt(m, 0);
    case X(0x81): case X(0x86): case X(0x87): {       /* Field, IndexField, BankField */
        FIELDSET s;
        UsbMemSet(&s, 0, sizeof(s));
        s.Region = s.IndexN = s.DataN = -1;
        if (V[0].Kind != V_NODE) return AML_FAIL;
        if (f->Code == X(0x86)) {
            if (V[1].Kind != V_NODE) return AML_FAIL;
            s.IndexN = (int)V[0].Index;
            s.DataN = (int)V[1].Index;
            s.Flags = (UCHAR)V[2].u.Int;
        } else {
            s.Region = (int)V[0].Index;
            s.Bank = (UCHAR)(f->Code == X(0x87));
            s.Flags = (UCHAR)V[s.Bank ? 3 : 1].u.Int;
        }
        FieldList(m, f, s);                           /* the units read so far stay */
        f->P = f->End;
        return FinishInt(m, 0);
    }
    case 0x11:                                        /* Buffer */
        if (!ToInt(m, &V[0], &x) || x > AML_BUF_MAX) return AML_FAIL;
        n = f->End - f->P;
        if (!NewVal(&v, V_BUF, x < n ? n : (ULONG)x)) return AML_FAIL;
        UsbMemCpy(v.u.Obj->d.Byte, T_(f->Tab) + f->P, n);
        f->P = f->End;
        return Finish(m, &v);
    case 0x12: case 0x13:                             /* Package, VarPackage */
        if (!ToInt(m, &V[0], &x) || x > AML_PKG_MAX || !NewVal(&v, V_PKG, (ULONG)x)) return AML_FAIL;
        for (i = 0; i < v.u.Obj->Len && f->P < f->End; i++) {
            if (!Spend(m, 1) || !BuildData(f->Tab, f->Scope, &f->P, f->End, &v.u.Obj->d.Elem[i], 1)) {
                Drop(&v);
                return AML_FAIL;
            }
        }
        f->P = f->End;
        return Finish(m, &v);
    case 0x70:                                        /* Store */
        Share(&v, &V[0]);
        return FinishStore(m, 1, &v);
    case 0x9D:                                        /* CopyObject */
        if (V[1].Kind == V_NODE && NodeAt(V[1].Index)->Type == NT_NAME) {
            if (V[0].Kind == V_ELEM || (g_Dry && !KeepOld((int)V[1].Index)) || !Dup(&v, &V[0], 0)) return AML_FAIL;
            Drop(&NodeAt(V[1].Index)->Val);
            NodeAt(V[1].Index)->Val = v;
            Share(&v, &V[0]);
            return Finish(m, &v);
        }
        Share(&v, &V[0]);
        return FinishStore(m, 1, &v);
    case 0x71:                                        /* RefOf */
        if (V[0].Kind != V_NODE && V[0].Kind != V_ELEM) return AML_FAIL;
        Share(&v, &V[0]);
        return Finish(m, &v);
    case 0x72: case 0x74: case 0x77: case 0x79: case 0x7A: case 0x7B: case 0x7C:
    case 0x7D: case 0x7E: case 0x7F: case 0x85:
        if (!ToInt(m, &V[0], &x) || !ToInt(m, &V[1], &y)) return AML_FAIL;
        switch (f->Code) {
        case 0x72: z = x + y; break;
        case 0x74: z = x - y; break;
        case 0x77: z = x * y; break;
        case 0x79: z = y < 64 ? x << (ULONG)y : 0; break;
        case 0x7A: z = y < 64 ? x >> (ULONG)y : 0; break;
        case 0x7B: z = x & y; break;
        case 0x7C: z = ~(x & y); break;
        case 0x7D: z = x | y; break;
        case 0x7E: z = ~(x | y); break;
        case 0x7F: z = x ^ y; break;
        case 0x85: if (!y) return AML_FAIL; Div64(x, y, &z); break;
        }
        SetInt(&v, z);
        return FinishStore(m, 2, &v);
    case 0x78:                                        /* Divide(a, b, remainder, quotient) */
        if (!ToInt(m, &V[0], &x) || !ToInt(m, &V[1], &y) || !y) return AML_FAIL;
        x = Div64(x, y, &z);
        SetInt(&v, z);
        r = StoreTo(m, &V[2], &v);
        if (r != AML_OK) return r;
        SetInt(&v, x);
        return FinishStore(m, 3, &v);
    case 0x75: case 0x76:                             /* Increment, Decrement */
        r = Deref(m, &V[0], &t);
        if (r != AML_OK) return r;
        if (!ToInt(m, &t, &x)) {
            Drop(&t);
            return AML_FAIL;
        }
        Drop(&t);
        SetInt(&v, f->Code == 0x75 ? x + 1 : x - 1);
        return FinishStore(m, 0, &v);
    case 0x80: case 0x81: case 0x82:                  /* Not, FindSetLeftBit, FindSetRightBit */
        if (!ToInt(m, &V[0], &x)) return AML_FAIL;
        if (f->Code == 0x80) {
            z = ~x;
        } else {
            for (i = 0; i < 64; i++) {
                if (!((x >> (f->Code == 0x81 ? 63 - i : i)) & 1)) continue;
                z = f->Code == 0x81 ? 64 - i : i + 1;
                break;
            }
        }
        SetInt(&v, z);
        return FinishStore(m, 1, &v);
    case X(0x28):                                     /* FromBCD */
        if (!ToInt(m, &V[0], &x)) return AML_FAIL;
        for (i = 16; i-- > 0;) z = z * 10 + ((x >> (4 * i)) & 15);
        SetInt(&v, z);
        return FinishStore(m, 1, &v);
    case X(0x29):                                     /* ToBCD */
        if (!ToInt(m, &V[0], &x)) return AML_FAIL;
        for (i = 0; i < 16; i++) {
            x = Div64(x, 10, &y);
            z |= y << (4 * i);
        }
        SetInt(&v, z);
        return FinishStore(m, 1, &v);
    case 0x83:                                        /* DerefOf */
        if (V[0].Kind == V_STR) {
            node = FindNode((const char *)V[0].u.Obj->d.Byte);
            r = ReadNode(m, node, &v);
        } else {
            r = Deref(m, &V[0], &v);
        }
        return r == AML_OK ? Finish(m, &v) : r;
    case 0x87: case 0x8E:                             /* SizeOf, ObjectType */
        if (f->Code == 0x8E && V[0].Kind == V_NODE) {
            node = Unalias((int)V[0].Index);
            if (node < 0) return AML_FAIL;
            switch (NodeAt(node)->Type) {
            case NT_SCOPE:  return FinishInt(m, 6);
            case NT_FIELD:  return FinishInt(m, 5);
            case NT_EVENT:  return FinishInt(m, 7);
            case NT_METHOD: return FinishInt(m, 8);
            case NT_MUTEX:  return FinishInt(m, 9);
            case NT_REGION: return FinishInt(m, 10);
            case NT_BUFFLD: return FinishInt(m, 14);
            }
        }
        r = Deref(m, &V[0], &t);
        if (r != AML_OK) return r;
        if (t.Kind == V_ELEM || t.Kind == V_NODE) {
            r = Deref(m, &t, &v);
            Drop(&t);
            if (r != AML_OK) return r;
            t = v;
        }
        i = t.Kind;
        n = i == V_BUF || i == V_STR || i == V_PKG ? t.u.Obj->Len : 0;
        Drop(&t);
        if (f->Code == 0x87) return i == V_BUF || i == V_STR || i == V_PKG ? FinishInt(m, n) : AML_FAIL;
        return FinishInt(m, i == V_INT ? 1 : i == V_STR ? 2 : i == V_BUF ? 3 : i == V_PKG ? 4 : 0);
    case 0x88:                                        /* Index */
        if (V[0].Kind == V_ELEM || V[0].Kind == V_NODE) {
            r = Deref(m, &V[0], &t);
            if (r != AML_OK) return r;
            Drop(&V[0]);
            V[0] = t;
        }
        if ((V[0].Kind != V_BUF && V[0].Kind != V_STR && V[0].Kind != V_PKG) || !ToInt(m, &V[1], &x) ||
            x >= V[0].u.Obj->Len) return AML_FAIL;
        Share(&v, &V[0]);
        v.Kind = V_ELEM;
        v.Index = (ULONG)x;
        return FinishStore(m, 2, &v);
    case 0x89:                                        /* Match */
        if (V[0].Kind != V_PKG || !ToInt(m, &V[2], &x) || !ToInt(m, &V[4], &y) || !ToInt(m, &V[5], &z))
            return AML_FAIL;
        g_Work += V[0].u.Obj->Len / 16;
        for (; z < V[0].u.Obj->Len; z++) {
            ULONGLONG e;
            if (ToInt(m, &V[0].u.Obj->d.Elem[(ULONG)z], &e) && MatchOne(V[1].u.Int, e, x) &&
                MatchOne(V[3].u.Int, e, y)) return FinishInt(m, z);
        }
        return FinishInt(m, ~(ULONGLONG)0);
    case 0x8A: case 0x8B: case 0x8C: case 0x8D: case 0x8F: case X(0x13): {
        int last = f->Code == X(0x13) ? 3 : 2;        /* Create...Field */
        if (V[0].Kind == V_NODE || V[0].Kind == V_ELEM) {
            r = Deref(m, &V[0], &t);
            if (r != AML_OK) return r;
            Drop(&V[0]);
            V[0] = t;
        }
        if (V[0].Kind != V_BUF || !ToInt(m, &V[1], &x) || !AsName(f, last, &name)) return AML_FAIL;
        n = f->Code == 0x8A ? 32 : f->Code == 0x8B ? 16 : f->Code == 0x8C ? 8 : f->Code == 0x8D ? 1 : 64;
        if (last == 3) {
            if (!ToInt(m, &V[2], &y) || !y || y > AML_BUF_MAX * 8) return AML_FAIL;
            n = (ULONG)y;
        } else if (f->Code != 0x8D) {
            x = x > AML_BUF_MAX ? AML_BUF_MAX * 8 : x * 8;
        }
        if (x + n > (ULONGLONG)V[0].u.Obj->Len * 8) return AML_FAIL;
        node = Define(m, c, f->Scope, &name, NT_BUFFLD, f->Tab);
        if (node >= 0) {
            NodeAt(node)->A = (ULONG)x;
            NodeAt(node)->B = n;
            Share(&NodeAt(node)->Val, &V[0]);
        }
        return FinishInt(m, 0);
    }
    case 0x90: case 0x91:                             /* LAnd, LOr */
        if (!ToInt(m, &V[0], &x) || !ToInt(m, &V[1], &y)) return AML_FAIL;
        return FinishInt(m, (f->Code == 0x90 ? x && y : x || y) ? ~(ULONGLONG)0 : 0);
    case 0x92:                                        /* LNot */
        if (!ToInt(m, &V[0], &x)) return AML_FAIL;
        return FinishInt(m, x ? 0 : ~(ULONGLONG)0);
    case 0x93: case 0x94: case 0x95:                  /* LEqual, LGreater, LLess */
        r = Compare(m, &V[0], &V[1]);
        if (r == -2) return AML_FAIL;
        return FinishInt(m, (f->Code == 0x93 ? r == 0 : f->Code == 0x94 ? r > 0 : r < 0) ? ~(ULONGLONG)0 : 0);
    case 0x73: case 0x84: {                           /* Concatenate, ConcatenateResTemplate */
        VAL a;
        BOOLEAN ok;
        UsbMemSet(&a, 0, sizeof(a));
        if (f->Code == 0x73 && V[0].Kind == V_STR) {
            ok = (BOOLEAN)(TextOf(m, &V[0], &a) && TextOf(m, &V[1], &t) &&
                           JoinObj(&v, V_STR, a.u.Obj, a.u.Obj->Len, t.u.Obj, t.u.Obj->Len, 0));
        } else if (f->Code == 0x73) {
            ok = (BOOLEAN)(BytesOf(m, &V[0], &a) && BytesOf(m, &V[1], &t) &&
                           JoinObj(&v, V_BUF, a.u.Obj, a.u.Obj->Len, t.u.Obj, t.u.Obj->Len, 0));
        } else {
            ok = (BOOLEAN)(V[0].Kind == V_BUF && V[1].Kind == V_BUF &&
                           JoinObj(&v, V_BUF, V[0].u.Obj, ResourceEnd(V[0].u.Obj),
                                   V[1].u.Obj, ResourceEnd(V[1].u.Obj), 2));
            if (ok) v.u.Obj->d.Byte[v.u.Obj->Len - 2] = 0x79;
        }
        Drop(&a);
        Drop(&t);
        return ok ? FinishStore(m, 2, &v) : AML_FAIL;
    }
    case 0x96:                                        /* ToBuffer */
        if (!BytesOf(m, &V[0], &v)) return AML_FAIL;
        return FinishStore(m, 1, &v);
    case 0x98: case 0x97:                             /* ToHexString, ToDecimalString */
        if (V[0].Kind == V_STR) {
            Share(&v, &V[0]);
        } else {
            UCHAR text[24];
            if (!ToInt(m, &V[0], &x) || V[0].Kind == V_BUF) return AML_FAIL;
            i = sizeof(text);
            do {
                x = Div64(x, f->Code == 0x98 ? 16 : 10, &y);
                text[--i] = (UCHAR)(y < 10 ? '0' + (ULONG)y : 'A' + (ULONG)y - 10);
            } while (x);
            if (!NewVal(&v, V_STR, sizeof(text) - i)) return AML_FAIL;
            UsbMemCpy(v.u.Obj->d.Byte, text + i, sizeof(text) - i);
        }
        return FinishStore(m, 1, &v);
    case 0x99:                                        /* ToInteger */
        if (!ToInt(m, &V[0], &x)) return AML_FAIL;
        if (V[0].Kind == V_STR && V[0].u.Obj->Len && !(V[0].u.Obj->Len > 1 && (V[0].u.Obj->d.Byte[1] | 32) == 'x')) {
            for (x = 0, i = 0; i < V[0].u.Obj->Len && V[0].u.Obj->d.Byte[i] >= '0' &&
                 V[0].u.Obj->d.Byte[i] <= '9'; i++) x = x * 10 + V[0].u.Obj->d.Byte[i] - '0';
        }
        SetInt(&v, x);
        return FinishStore(m, 1, &v);
    case 0x9C:                                        /* ToString */
        if (V[0].Kind != V_BUF || !ToInt(m, &V[1], &x)) return AML_FAIL;
        for (n = 0; n < V[0].u.Obj->Len && n < x && V[0].u.Obj->d.Byte[n]; n++) {}
        if (!NewVal(&v, V_STR, n)) return AML_FAIL;
        UsbMemCpy(v.u.Obj->d.Byte, V[0].u.Obj->d.Byte, n);
        return FinishStore(m, 2, &v);
    case 0x9E:                                        /* Mid */
        if ((V[0].Kind != V_BUF && V[0].Kind != V_STR) || !ToInt(m, &V[1], &x) || !ToInt(m, &V[2], &y))
            return AML_FAIL;
        n = V[0].u.Obj->Len;
        if (x > n) x = n;
        if (y > n - x) y = n - x;
        if (!NewVal(&v, V[0].Kind, (ULONG)y)) return AML_FAIL;
        UsbMemCpy(v.u.Obj->d.Byte, V[0].u.Obj->d.Byte + (ULONG)x, (ULONG)y);
        return FinishStore(m, 3, &v);
    case 0x86: case 0xA3: case 0xCC:                  /* Notify, Noop, BreakPoint */
    case X(0x24): case X(0x26): case X(0x2A):         /* Signal, Reset, Unload */
        return FinishInt(m, 0);
    case 0xA0: {                                      /* If */
        UCHAR tab = f->Tab;
        ULONG p = f->P, end = f->End, q = end, else_p = 0, else_end = 0, h;
        int scope = f->Scope;
        if (!ToInt(m, &V[0], &x) || !up || up->Kind != F_BLOCK) return AML_FAIL;
        if (q < up->End && T_(tab)[q] == 0xA1) {
            n = PkgLen(T_(tab) + q + 1, up->End - q - 1, &h);
            if (n < h || n > up->End - q - 1) return AML_FAIL;
            else_p = q + 1 + h;
            else_end = q + 1 + n;
            q = else_end;
        }
        PopFrame(m);
        up->P = q;
        /* Compilers put the External terms below an If that is never true. */
        if (m->Load && !c && p < end && T_(tab)[p] == 0x15) x = 1;
        if (x) return NewBlock(m, tab, scope, p, end, c, FALSE);
        return else_p ? NewBlock(m, tab, scope, else_p, else_end, c, FALSE) : AML_OK;
    }
    case 0xA1:                                        /* Else without an If */
        f->P = f->End;
        return FinishInt(m, 0);
    case 0xA2: {                                      /* While: the block below runs it again */
        UCHAR tab = f->Tab;
        ULONG p = f->P, end = f->End, start = f->Start;
        int scope = f->Scope;
        if (!ToInt(m, &V[0], &x) || !up || up->Kind != F_BLOCK) return AML_FAIL;
        PopFrame(m);
        up->P = x ? start : end;
        return x ? NewBlock(m, tab, scope, p, end, c, TRUE) : AML_OK;
    }
    case 0xA5: case 0x9F:                             /* Break, Continue */
        PopFrame(m);
        while (m->Sp >= 0 && m->F[m->Sp].Kind == F_BLOCK) {
            BOOLEAN loop = m->F[m->Sp].Loop;
            ULONG end = m->F[m->Sp].End;
            BOOLEAN leave = (BOOLEAN)(loop && f->Code == 0xA5);
            PopFrame(m);
            if (leave && m->Sp >= 0) m->F[m->Sp].P = end;
            if (loop) return AML_OK;
        }
        return AML_FAIL;
    case 0xA4:                                        /* Return */
        if (!c) return AML_FAIL;
        Share(&v, &V[0]);
        while (m->F[m->Sp].Kind != F_CALL) PopFrame(m);
        return Finish(m, &v);
    case X(0x12):                                     /* CondRefOf */
        if (V[0].Kind == V_NONE) {
            if (!V[0].Index) return FinishInt(m, 0);
            SetInt(&v, 0);
        } else {
            Share(&v, &V[0]);
            if (v.Kind == V_LOCAL || v.Kind == V_ARG) {
                r = Deref(m, &V[0], &t);
                if (r != AML_OK) return r;
                i = t.Kind;
                Drop(&t);
                if (i == V_NONE) return FinishInt(m, 0);
                SetInt(&v, 0);
            }
        }
        r = StoreTo(m, &V[1], &v);
        Drop(&v);
        return r == AML_OK ? FinishInt(m, ~(ULONGLONG)0) : r;
    case X(0x1F): case X(0x20):                       /* LoadTable, Load: tables loaded at run time */
        return FinishInt(m, 0);
    case X(0x21): case X(0x22):                       /* Stall, Sleep */
        if (!ToInt(m, &V[0], &x)) return AML_FAIL;
        if (f->Code == X(0x21)) r = Delay(m, x > 1000 ? 1000 : x, FALSE);
        else r = Delay(m, x > 200 ? 200000 : x * 1000, TRUE);
        return r == AML_OK ? FinishInt(m, 0) : r;
    case X(0x23): case X(0x27):                       /* Acquire, Release */
        if (V[0].Kind != V_NODE || !c) return AML_FAIL;
        if (f->Code == X(0x23)) c->Held++;
        else if (c->Held) c->Held--;
        return FinishInt(m, 0);
    case X(0x25):                                     /* Wait: nobody signals */
        return FinishInt(m, ~(ULONGLONG)0);
    case X(0x30): return FinishInt(m, 2);
    case X(0x33): return FinishInt(m, TickNow());
    case X(0xFD):                                     /* the result of an evaluation */
        Share(&v, &V[0]);
        return Finish(m, &v);
    case X(0xFE):                                     /* the operands of a region */
        if (!ToInt(m, &V[0], &x) || !ToInt(m, &V[1], &y) || !NewVal(&v, V_PKG, 2)) return AML_FAIL;
        SetInt(&v.u.Obj->d.Elem[0], x);
        SetInt(&v.u.Obj->d.Elem[1], y);
        return Finish(m, &v);
    case X(0xFF):                                     /* _OSI */
        return FinishInt(m, KnownSystem(&V[0]) ? ~(ULONGLONG)0 : 0);
    }
    return AML_FAIL;                                  /* Fatal and everything unknown */
}

/* The target of a store that did not happen has no known value. */
static void ForgetTarget(MACH *m, const FRAME *b, ULONG p)
{
    const UCHAR *T = T_(b->Tab);
    NAME name;
    if (T[p] != 0x70) return;
    p++;
    if (!SkipTerm(m, b->Tab, b->Scope, &p, b->End, 'T', 0) || p >= b->End) return;
    if (T[p] >= 0x60 && T[p] <= 0x67 && b->C) {
        Drop(&b->C->Local[T[p] - 0x60]);
        return;
    }
    if (!NameStr(T + p, b->End - p, &name) || !name.Count) return;
    Forget(Unalias(Lookup(b->Scope, &name, FALSE)));
}

/* A term failed. While loading, and in an _INI, go on behind it. */
static int Recover(MACH *m)
{
    FRAME t;
    FRAME *b;
    int k;
    ULONG p;
    USHORT code;

    if (!m->Load && !m->Keep) return AML_FAIL;
    g_EvalBlocked = FALSE;
    for (k = m->Sp; k >= 0 && !(m->F[k].Kind == F_BLOCK && m->F[k].C == m->Keep); k--) {}
    if (k < 0 || !m->Steps) return AML_FAIL;
    while (m->Sp > k) PopFrame(m);
    b = &m->F[k];
    p = b->P;
    t = *b;
    if (!OpCode(T_(b->Tab), p, b->End, &code)) {
        b->P = b->End;
        return AML_OK;
    }
    if (m->Load && code == X(0x80) && p + 2 < b->End) {   /* a region whose operands are read later */
        const UCHAR *T = T_(b->Tab);
        NAME name;
        ULONG n = NameStr(T + p + 2, b->End - p - 2, &name);
        if (n && n < b->End - p - 2) {
            int node = Define(m, NULL, b->Scope, &name, NT_REGION, b->Tab);
            if (node >= 0 && !NodeAt(node)->A) {
                NodeAt(node)->Arg = T[p + 2 + n];
                NodeAt(node)->A = p + 3 + n;
            }
        }
    }
    if (!SkipTerm(m, b->Tab, b->Scope, &p, b->End, 'T', 0) || p <= b->P) {
        UsbLog(LOG_DBG, "aml: rest of a scope skipped at %x\n", b->P);
        if (m->Load) g_Omitted = TRUE;
        b->P = b->End;
        return AML_OK;
    }
    ForgetTarget(m, b, b->P);
    b->P = p;
    if (code == 0xA0) {
        /* The predicate cannot be read: enter both branches. */
        ULONG q = t.P + 1, h, n = PkgLen(T_(t.Tab) + q, t.End - q, &h), end = q + n;
        q += h;
        if (!SkipTerm(m, t.Tab, t.Scope, &q, end, 'T', 0)) return AML_OK;
        n = p;
        if (p < t.End && T_(t.Tab)[p] == 0xA1 && SkipTerm(m, t.Tab, t.Scope, &n, t.End, 'T', 0)) {
            ULONG len = PkgLen(T_(t.Tab) + p + 1, t.End - p - 1, &h);
            b->P = n;
            if (NewBlock(m, t.Tab, t.Scope, p + 1 + h, p + 1 + len, t.C, FALSE) != AML_OK) return AML_OK;
            m->F[m->Sp].Doubt = TRUE;
        }
        if (NewBlock(m, t.Tab, t.Scope, q, end, t.C, FALSE) == AML_OK) m->F[m->Sp].Doubt = TRUE;
    }
    return AML_OK;
}

/* Run until the frame stack is empty. */
static int Run(MACH *m)
{
    int r = AML_OK;
    while (m->Sp >= 0) {
        FRAME *f = &m->F[m->Sp];
        ULONG work = 1 + g_Work;
        g_Work = 0;
        if (!Spend(m, work)) {
            r = AML_FAIL;
        } else if (f->Kind == F_BLOCK) {
            if (f->P >= f->End) {
                PopFrame(m);
                r = AML_OK;
                if (m->Sp >= 0 && m->F[m->Sp].Kind == F_CALL) r = FinishInt(m, 0);
            } else {
                NAME name;
                ULONG n = NameStr(T_(f->Tab) + f->P, f->End - f->P, &name);
                if (n && name.Count) {
                    int i = Unalias(Lookup(f->Scope, &name, FALSE));
                    if (i >= 0 && NodeAt(i)->Type == NT_METHOD) r = PushCall(m, f, i, n);
                    else if (Builtin(&name) == 1 || (i >= 0 && NodeAt(i)->Type == NT_DOUBT)) r = AML_FAIL;
                    else if (i >= 0) { f->P += n; r = AML_OK; }
                    else r = AML_FAIL;
                } else {
                    r = PushTerm(m, f);
                }
            }
        } else if (f->Kind == F_CALL) {
            NODE *n = NodeAt(f->Node);
            if (f->N < n->Arg) {
                r = Operand(m, 'T');
            } else if (f->N == 0xFF) {
                r = FinishInt(m, 0);
            } else {
                CALL *c = f->Own;
                f->N = 0xFF;
                c->Mark = g_Nodes.Count;
                c->SetMark = g_Sets.Count;
                r = NewBlock(m, n->Tab, f->Node, n->A, n->B, c, FALSE);
            }
        } else if (*f->Sig) {
            r = Operand(m, *f->Sig);
        } else {
            r = Perform(m);
        }
        if (r != AML_OK) {
            if (m->Sp >= 0) UsbLog(LOG_DBG, "aml: table %u, term %x at %x failed\n", m->F[m->Sp].Tab, m->F[m->Sp].Code,
                   m->F[m->Sp].P);
            r = Recover(m);
            if (r != AML_OK) break;
        }
    }
    while (m->Sp >= 0) PopFrame(m);
    return r;
}

static MACH *NewMach(ULONG steps, BOOLEAN load)
{
    MACH *m;
    if (g_Runs >= AML_RUNS) return NULL;
    m = (MACH *)OsAlloc(sizeof(MACH));
    if (!m) return NULL;
    UsbMemSet(m, 0, sizeof(*m));
    m->Sp = -1;
    m->Steps = steps;
    m->Delay = AML_DELAY_US;
    m->Load = load;
    g_Runs++;
    return m;
}

static void FreeMach(MACH *m)
{
    Drop(&m->Ret);
    OsFree(m);
    if (--g_Runs == 0) DropPage();
}

/* Offset and length of a region, evaluated at its place in the namespace. */
static BOOLEAN RegionTerms(MACH *m, const NODE *r, ULONGLONG *base, ULONGLONG *len)
{
    MACH *run;
    FRAME *f;
    BOOLEAN ok = FALSE;
    ULONG p = r->A;
    VAL v;

    /* Most regions have numbers, which need no machine. */
    if (BuildData(r->Tab, r->Parent, &p, g_Tab[r->Tab].Len, &v, AML_NEST)) {
        ok = (BOOLEAN)(v.Kind == V_INT);
        *base = v.u.Int;
        Drop(&v);
        if (ok && BuildData(r->Tab, r->Parent, &p, g_Tab[r->Tab].Len, &v, AML_NEST)) {
            ok = (BOOLEAN)(v.Kind == V_INT);
            *len = v.u.Int;
            Drop(&v);
            if (ok) return TRUE;
        }
        ok = FALSE;
    }
    run = NewMach(m && m->Steps < AML_EVAL_STEPS ? m->Steps : AML_EVAL_STEPS, FALSE);
    if (!run) return FALSE;
    f = Push(run, F_TERM, r->Tab, r->Parent, r->A, g_Tab[r->Tab].Len, NULL);
    f->Code = X(0xFE);
    f->Sig = "TT";
    if (Run(run) == AML_OK && run->Ret.Kind == V_PKG) {
        *base = run->Ret.u.Obj->d.Elem[0].u.Int;
        *len = run->Ret.u.Obj->d.Elem[1].u.Int;
        ok = TRUE;
    }
    if (m) m->Steps = run->Steps < m->Steps ? run->Steps : m->Steps;
    FreeMach(run);
    return ok;
}

/* ------------------------------------------------------------------ */
/* loading                                                              */
/* ------------------------------------------------------------------ */
typedef struct { AML_RESTRICTION Own; AML_RESTRICTION *Saved; BOOLEAN Evaluating, Blocked; } PRIVATE;

/* Firmware code for the interpreter's own use: writes captured, no I/O, no
   configuration space, and no trace in the caller's policy. */
static void BeginPrivate(PRIVATE *p)
{
    UsbMemSet(p, 0, sizeof(*p));
    p->Saved = g_Restriction;
    p->Evaluating = g_Evaluating;
    p->Blocked = g_EvalBlocked;
    p->Own.MemoryRange = LoadRange;
    g_Restriction = &p->Own;
    g_Evaluating = FALSE;
    g_EvalBlocked = FALSE;
}

static void EndPrivate(PRIVATE *p)
{
    g_Restriction = p->Saved;
    g_Evaluating = p->Evaluating;
    g_EvalBlocked = p->Blocked;
}

static void LoadTable(int ti, ULONG *steps)
{
    const ACPI_TABLE *t = AcpiTable(ti);
    MACH *m;
    if (g_NTab == AML_TABS || t->Len <= 36 || (m = NewMach(*steps, TRUE)) == NULL) {
        g_Omitted = TRUE;
        return;
    }
    g_Tab[g_NTab].Va = t->Va;
    g_Tab[g_NTab].Len = t->Len;
    if (t->Sig == ACPI_SIG('D', 'S', 'D', 'T')) g_Int32 = (BOOLEAN)(t->Va[8] < 2);
    Push(m, F_BLOCK, (UCHAR)g_NTab++, 0, 36, t->Len, NULL);
    if (Run(m) != AML_OK) g_Omitted = TRUE;
    *steps = m->Steps;
    FreeMach(m);
}

int AmlInit(void)
{
    static const char *const names[] = { "_SB_", "_GPE", "_PR_", "_SI_", "_TZ_" };
    int ti, pass;
    const ACPI_TABLE *t;
    ULONG steps = AML_LOAD_STEPS;
    PRIVATE scope;

    if (g_Done) {
        return g_Off ? 0 : g_Nodes.Count - g_Base;
    }
    g_Done = TRUE;
    if (OsGetConfig("I2cHidAml", 1) == 0) {
        g_Off = TRUE;
        return 0;
    }
    AcpiInit();
    if (NewNode(-1, 0, NT_SCOPE, 0) != 0) return 0;
    for (ti = 0; ti < (int)(sizeof(names) / sizeof(names[0])); ti++) {
        int i = NewNode(0, G32((const UCHAR *)names[ti]), NT_SCOPE, 0);
        if (i > 0) NodeAt(i)->State = 1;
    }
    g_Base = g_Nodes.Count;
    BeginPrivate(&scope);
    for (pass = 0; pass < 2; pass++) {
        BOOLEAN first = FALSE;
        for (ti = 0; (t = AcpiTable(ti)) != NULL; ti++) {
            if (t->Sig == ACPI_SIG('D', 'S', 'D', 'T') && !first) {
                first = TRUE;                         /* one DSDT, before every SSDT */
                if (pass == 0) LoadTable(ti, &steps);
            } else if (pass == 1 && t->Sig == ACPI_SIG('S', 'S', 'D', 'T')) {
                LoadTable(ti, &steps);
            }
        }
    }
    EndPrivate(&scope);
    UsbLog(LOG_INFO, "aml: %d named objects from the ACPI tables%s\n", g_Nodes.Count - g_Base,
           g_Omitted ? ", some terms skipped" : "");
    return g_Nodes.Count - g_Base;
}

void AmlShutdown(void)
{
    GpioCloseAll();
    if (g_Nodes.Count) PopNodes(0);
    PoolFree(&g_Nodes);
    PoolFree(&g_Sets);
    PoolFree(&g_Devs);
    PoolFree(&g_Bodies);
    if (g_Shadow) OsFree(g_Shadow);
    g_Shadow = NULL;
    g_NShadow = g_ShadowBase = 0;
    DropPage();
    UsbMemSet(g_Hash, 0, sizeof(g_Hash));
    g_NTab = g_Base = 0;
    g_Done = g_Off = g_Omitted = g_Int32 = FALSE;
}

/* ------------------------------------------------------------------ */
/* public entry points                                                  */
/* ------------------------------------------------------------------ */
static int EvalNode(int node, const AML_VAL *Args, int NArgs, AML_VAL *Out, BOOLEAN keep)
{
    MACH *m;
    int r = AML_OK, i;

    UsbMemSet(Out, 0, sizeof(*Out));
    if (node <= 0) return AML_NOTFOUND;
    m = NewMach(AML_EVAL_STEPS, FALSE);
    if (!m) return AML_FAIL;
    if (NodeAt(node)->Type == NT_METHOD) {
        FRAME *f = Push(m, F_TERM, NodeAt(node)->Tab, NodeAt(node)->Parent, 0, 0, NULL);
        r = PushCall(m, f, node, 0);
        for (i = 0; r == AML_OK && i < NArgs && i < NodeAt(node)->Arg; i++) {
            if (!Import(&m->F[m->Sp].Own->Arg[i], &Args[i], 0)) r = AML_FAIL;
        }
        if (r == AML_OK) {
            /* the term below only receives the result */
            m->F[m->Sp].N = NodeAt(node)->Arg;
            if (keep) m->Keep = m->F[m->Sp].Own;
            f->Sig = "T";
            f->Code = X(0xFD);
            r = Run(m);
        } else {
            while (m->Sp >= 0) PopFrame(m);
        }
    } else {
        VAL v;
        r = NodeAt(node)->Type == NT_NAME || NodeAt(node)->Type == NT_FIELD ? ReadNode(m, node, &v) : AML_FAIL;
        if (r == AML_OK) m->Ret = v;
        if (r == AML_OK && !Known(&v)) r = AML_FAIL;
    }
    for (i = 0; r == AML_OK && i < 4 && (m->Ret.Kind == V_ELEM || m->Ret.Kind == V_NODE); i++) {
        VAL v;
        r = Deref(m, &m->Ret, &v);
        if (r == AML_OK) {
            Drop(&m->Ret);
            m->Ret = v;
        }
    }
    if (r == AML_OK && !Export(Out, &m->Ret, 0)) r = AML_FAIL;
    FreeMach(m);
    return r;
}

/* A method that may write runs with its writes captured first. When anything
   in it is refused or fails, nothing has reached the hardware. */
static BOOLEAN Rehearse(int node, const AML_VAL *Args, int NArgs)
{
    AML_RESTRICTION dry = *g_Restriction;
    SHADOW *saved = NULL;
    int count = g_NShadow, r, mark = g_Nodes.Count;
    AML_VAL out;

    if (g_Dry || g_Undo) return FALSE;
    g_Undo = (UNDO *)OsAlloc(sizeof(UNDO) * AML_UNDO_MAX);
    if (!g_Undo) return FALSE;
    if (count) {
        saved = (SHADOW *)OsAlloc(sizeof(SHADOW) * count);
        if (!saved) {
            OsFree(g_Undo);
            g_Undo = NULL;
            return FALSE;
        }
        UsbMemCpy(saved, g_Shadow, sizeof(SHADOW) * count);
    }
    dry.Previous = g_Restriction;
    dry.AllowWrites = FALSE;
    g_Restriction = &dry;
    g_NUndo = 0;
    g_Dry = TRUE;
    r = EvalNode(node, Args, NArgs, &out, FALSE);
    AmlFree(&out);
    g_Dry = FALSE;
    g_Restriction = dry.Previous;
    while (g_NUndo > 0) {
        UNDO *u = &g_Undo[--g_NUndo];
        if (u->Node < mark) {
            Drop(&NodeAt(u->Node)->Val);
            NodeAt(u->Node)->Val = u->Val;
        } else {
            Drop(&u->Val);
        }
    }
    OsFree(g_Undo);
    g_Undo = NULL;
    if (saved) {
        UsbMemCpy(g_Shadow, saved, sizeof(SHADOW) * count);
        OsFree(saved);
    }
    g_NShadow = count;
    return (BOOLEAN)(r == AML_OK && !g_EvalBlocked);
}

/* A real write starts from what the hardware holds, not from a write to the
   same registers that only this interpreter saw. */
static void ForgetCaptured(void)
{
    const AML_RESTRICTION *policy = g_Restriction;
    int i, kept = 0;

    for (i = 0; i < g_NShadow; i++) {
        if (g_Shadow[i].Space == 2 ||
            (policy->WriteRange && policy->WriteRange(policy->Context, g_Shadow[i].Key, 1))) continue;
        g_Shadow[kept++] = g_Shadow[i];
    }
    g_NShadow = kept;
    if (g_ShadowBase > kept) g_ShadowBase = kept;
}

int AmlEval(const char *Path, const AML_VAL *Args, int NArgs, AML_VAL *Out)
{
    BOOLEAN outerEval, outerBlocked;
    int result = AML_FAIL, node;

    UsbMemSet(Out, 0, sizeof(*Out));
    if (AmlInit() == 0 && g_Off) return AML_FAIL;
    node = Unalias(FindNode(Path));
    outerEval = g_Evaluating;
    outerBlocked = g_EvalBlocked;
    if (!g_Runs) {
        /* Firmware that logs into memory must not use up the room in time. */
        if (g_NShadow > g_ShadowBase && g_NShadow > AML_SHADOW_MAX / 2) g_NShadow = g_ShadowBase;
        if (node > 0 && g_Restriction && !Capturing() && NodeAt(node)->Type == NT_METHOD) ForgetCaptured();
    }
    g_Evaluating = TRUE;
    g_EvalBlocked = FALSE;
    if (node <= 0) result = AML_NOTFOUND;
    else if (!g_Restriction || Capturing() || NodeAt(node)->Type != NT_METHOD || Rehearse(node, Args, NArgs))
        result = EvalNode(node, Args, NArgs, Out, FALSE);
    if (g_EvalBlocked) {
        UsbLog(LOG_INFO, "aml: %s blocked by the I2C ownership policy\n", Path);
        result = AML_BLOCKED;
    }
    g_EvalBlocked = outerBlocked;
    g_Evaluating = outerEval;
    if (result != AML_OK) AmlFree(Out);
    return result;
}

static BOOLEAN ObjectPath(const char *scope, const char *name, char *path)
{
    ULONG n = 0, k;
    if (!scope || !name || !name[0] || !name[1] || !name[2] || !name[3]) return FALSE;
    if (*scope == '\\') scope++;
    while (scope[n] && n < AML_PATH - 1) { path[n] = scope[n]; n++; }
    if (scope[n] || n + (n ? 5 : 4) >= AML_PATH) return FALSE;
    if (n) path[n++] = '.';
    for (k = 0; k < 4; k++) path[n + k] = name[k];
    path[n + 4] = 0;
    return TRUE;
}

int AmlEvalMethod(const char *DevPath, const char *Name, const AML_VAL *Args, int NArgs, AML_VAL *Out)
{
    char full[AML_PATH];

    if (ObjectPath(DevPath, Name, full)) return AmlEval(full, Args, NArgs, Out);
    UsbMemSet(Out, 0, sizeof(*Out));
    return AML_NOTFOUND;
}

int AmlHasObject(const char *DevPath, const char *Name)
{
    char full[AML_PATH];

    AmlInit();
    return ObjectPath(DevPath, Name, full) && FindNode(full) >= 0;
}

/* a value the interpreter needs itself, from a Name or a method */
static BOOLEAN OwnValue(int node, AML_VAL *out)
{
    PRIVATE scope;
    int r;
    node = Unalias(node);
    UsbMemSet(out, 0, sizeof(*out));
    if (node < 0 || (NodeAt(node)->Type != NT_NAME &&
        (NodeAt(node)->Type != NT_METHOD || NodeAt(node)->Arg))) return FALSE;
    BeginPrivate(&scope);
    r = EvalNode(node, NULL, 0, out, FALSE);
    EndPrivate(&scope);
    if (r != AML_OK) AmlFree(out);
    return (BOOLEAN)(r == AML_OK);
}

/* ------------------------------------------------------------------ */
/* device walk and _HID / _CID text                                     */
/* ------------------------------------------------------------------ */
static void EisaStr(const UCHAR *b, char *out)
{
    USHORT v = (USHORT)((b[0] << 8) | b[1]);
    static const char hex[] = "0123456789ABCDEF";
    out[0] = (char)('@' + ((v >> 10) & 0x1F));
    out[1] = (char)('@' + ((v >> 5) & 0x1F));
    out[2] = (char)('@' + (v & 0x1F));
    out[3] = hex[b[2] >> 4];
    out[4] = hex[b[2] & 15];
    out[5] = hex[b[3] >> 4];
    out[6] = hex[b[3] & 15];
    out[7] = 0;
}

static BOOLEAN IdOf(const AML_VAL *v, char *out, ULONG size)
{
    ULONG i;
    out[0] = 0;
    if (v->Kind == AMLV_STR) {
        for (i = 0; i + 1 < size && i < v->Len && v->Buf[i] >= 0x20 && v->Buf[i] < 0x7F; i++) out[i] = (char)v->Buf[i];
        out[i] = 0;
    } else if (v->Kind == AMLV_INT && size >= 8 && (v->Int & 0xFFFFFFFFUL) > 1) {
        UCHAR b[4];
        for (i = 0; i < 4; i++) b[i] = (UCHAR)((ULONG)v->Int >> (8 * i));
        EisaStr(b, out);
    }
    return (BOOLEAN)(out[0] != 0);
}

static BOOLEAN HidI2cId(const char *s)
{
    char c[10];
    int i;
    for (i = 0; i < 9 && s[i]; i++) c[i] = (char)(s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i]);
    c[i] = 0;
    return (BOOLEAN)(SameText(c, "PNP0C50") || SameText(c, "ACPI0C50"));
}

/* The text of an identifier. In a package HID over I2C wins, else the first. */
static void IdText(int node, char *out, ULONG size)
{
    AML_VAL v;
    char id[16];
    ULONG i;
    out[0] = 0;
    if (!OwnValue(node, &v)) return;
    if (v.Kind == AMLV_PKG) {
        for (i = 0; i < v.Len; i++) {
            if (!IdOf(&v.Pkg[i], id, sizeof(id)) || (out[0] && !HidI2cId(id))) continue;
            IdOf(&v.Pkg[i], out, size);
            if (HidI2cId(id)) break;
        }
    } else {
        IdOf(&v, out, size);
    }
    AmlFree(&v);
}

/* The static resource scan identifies the same Device by its table offset. */
const char *AmlDevicePath(const UCHAR *Body)
{
    int i;
    if (!Body) return "";
    AmlInit();
    for (i = 0; i < g_Bodies.Count; i++) {
        if (T_(BodyAt(i)->Tab) + BodyAt(i)->Body == Body) return DevAt(NodeAt(BodyAt(i)->Node)->X)->Path;
    }
    return "";
}

static BOOLEAN PciNumber(int node, const char *name, ULONG fallback, ULONG *number)
{
    AML_VAL v;
    int i = FindChild(node, name);
    BOOLEAN ok;

    *number = fallback;
    if (i < 0) return TRUE;
    if (!OwnValue(i, &v)) return FALSE;
    ok = (BOOLEAN)(v.Kind == AMLV_INT && !(v.Int >> 32));
    if (ok) *number = (ULONG)v.Int;
    AmlFree(&v);
    return ok;
}

static BOOLEAN PciAddress(int node, UCHAR *Bus, UCHAR *Dev_, UCHAR *Fn)
{
    ULONG adr[AML_PATH / 5], seg, bus, route;
    char id[16];
    int depth = 0;

    for (;;) {
        DEVREC *d;
        if (!IsDevice(node) || depth == sizeof(adr) / sizeof(adr[0])) return FALSE;
        d = DevAt(NodeAt(node)->X);
        if (!d->AdrState) {
            d->AdrState = (UCHAR)(PciNumber(node, "_ADR", ~0UL, &d->Adr) &&
                                  (d->Adr >> 16) <= 31 && (d->Adr & 0xFFFF) <= 7 ? 1 : 2);
            d = DevAt(NodeAt(node)->X);
        }
        if (d->AdrState != 1) return FALSE;
        adr[depth++] = d->Adr;
        node = NodeAt(node)->Parent;
        if (!IsDevice(node)) return FALSE;
        IdText(FindChild(node, "_HID"), id, sizeof(id));
        if (SameText(id, "PNP0A03") || SameText(id, "PNP0A08")) break;
    }
    if (!PciNumber(node, "_SEG", 0, &seg) || seg ||
        !PciNumber(node, "_BBN", 0, &bus) || bus > 255) return FALSE;
    while (--depth) {
        UCHAR dev = (UCHAR)(adr[depth] >> 16), fn = (UCHAR)adr[depth];
        if ((OsPciRead((UCHAR)bus, dev, fn, 0x0E, 1) & 0x7F) != 1) return FALSE;
        route = OsPciRead((UCHAR)bus, dev, fn, 0x18, 4);
        if ((route & 255) != bus || ((route >> 8) & 255) <= bus ||
            ((route >> 8) & 255) > ((route >> 16) & 255)) return FALSE;
        bus = (route >> 8) & 255;
    }
    *Bus = (UCHAR)bus;
    *Dev_ = (UCHAR)(adr[0] >> 16);
    *Fn = (UCHAR)adr[0];
    return TRUE;
}

BOOLEAN AmlPciAddress(const char *Path, UCHAR *Bus, UCHAR *Dev, UCHAR *Fn)
{
    int node;

    if (Path == NULL) return FALSE;
    AmlInit();
    node = FindNode(Path);
    return (BOOLEAN)(node > 0 && PciAddress(node, Bus, Dev, Fn));
}

const char *AmlPciDevicePath(UCHAR Bus, UCHAR Dev_, UCHAR Fn)
{
    const char *path = "";
    int i;

    AmlInit();
    for (i = 0; i < g_Devs.Count; i++) {
        UCHAR bus, dev, fn;

        if (!PciAddress(DevAt(i)->Node, &bus, &dev, &fn) ||
            bus != Bus || dev != Dev_ || fn != Fn) continue;
        if (path[0]) return "";                    /* ambiguous route */
        path = DevAt(i)->Path;
    }
    return path;
}

/* ResourceSource is a textual NameString relative to the device. */
const char *AmlResourcePath(const char *Scope, const char *Source)
{
    UCHAR segments[AML_PATH];
    int scope, found;
    NAME name;
    const char *s = Source;
    ULONG i;

    AmlInit();
    if (!g_Nodes.Count) return "";                    /* switched off, or no memory */
    scope = *Scope ? FindNode(Scope) : 0;
    if (scope < 0 || !*s) return "";
    name.Up = name.Root = name.Count = 0;
    name.Seg = segments;
    if (*s == '\\') {
        name.Root = 1;
        s++;
    } else {
        while (*s == '^') { name.Up++; s++; }
    }
    do {
        UCHAR *seg = segments + name.Count * 4;
        if ((ULONG)(name.Count + 1) * 4 > sizeof(segments)) return "";
        for (i = 0; *s && *s != '.' && i < 4; i++) seg[i] = (UCHAR)*s++;
        if (!i || (*s && *s != '.')) return "";
        while (i < 4) seg[i++] = '_';
        name.Count++;
        if (!*s) break;
        s++;
    } while (TRUE);
    found = Lookup(scope, &name, FALSE);
    return found > 0 && IsDevice(found) ? DevAt(NodeAt(found)->X)->Path : "";
}

#ifdef PLAT_NT_ACPI_IDENTITY
BOOLEAN AmlNamespaceOmitted(void)
{
    return g_Omitted;
}

static DEVREC *DeviceByPath(const char *Path)
{
    int i;
    for (i = 0; i < g_Devs.Count; i++) if (DevAt(i)->Path == Path) return DevAt(i);
    return NULL;
}

static BOOLEAN DiscoveryOwns(const DEVREC *Device, const char *Name, BOOLEAN Required)
{
    int i = FindChild(Device->Node, Name);
    const NODE *object;

    if (i < 0) return (BOOLEAN)!Required;
    object = NodeAt(i);
    return (BOOLEAN)((object->Type == NT_NAME || object->Type == NT_METHOD) &&
        object->Tab == NodeAt(Device->Node)->Tab &&
        object->A > Device->Offset && object->A < Device->End && object->B <= Device->End);
}

AML_DISCOVERY_NODE *AmlDiscoveryNode(const char *Path, BOOLEAN Sta)
{
    DEVREC *device = DeviceByPath(Path);

    if (device == NULL || device->Discovery.Node.table == ACPI_IDENT_NONE) return NULL;
    if (Sta) {
        if (!DiscoveryOwns(device, "_STA", TRUE)) return NULL;
    } else if (!DiscoveryOwns(device, "_CRS", TRUE) ||
               !DiscoveryOwns(device, "_HID", FALSE) ||
               !DiscoveryOwns(device, "_CID", FALSE)) {
        return NULL;
    }
    return &device->Discovery;
}

const AML_DISCOVERY_NODE *AmlNextDiscoverySta(int *Cursor)
{
    while (*Cursor < g_Devs.Count) {
        const AML_DISCOVERY_NODE *node = &DevAt((*Cursor)++)->Discovery;

        if (node->Node.table != ACPI_IDENT_NONE && node->StaState != AML_STA_UNREAD)
            return node;
    }
    return NULL;
}
#endif

void AmlForEachDevice(AML_DEV_FN Fn, void *Ctx)
{
    int i;
    AmlInit();
    for (i = 0; i < g_Devs.Count; i++) {
        char hid[16], cid[16];
        if (!DevAt(i)->Path[0]) continue;
        IdText(FindChild(DevAt(i)->Node, "_HID"), hid, sizeof(hid));
        IdText(FindChild(DevAt(i)->Node, "_CID"), cid, sizeof(cid));
        if (hid[0] == 0 && cid[0] == 0) {
            continue;                                 /* only devices with an identifier */
        }
        if (!Fn(DevAt(i)->Path, hid, cid, Ctx)) {
            return;
        }
    }
}

/* _INI of a node and before it those of its parents, each once. */
static void RunInit(int node, BOOLEAN hid)
{
    int chain[AML_PATH / 5 + 1], n = 0, k;

    for (k = node; k >= 0 && n < (int)(sizeof(chain) / sizeof(chain[0])); k = NodeAt(k)->Parent) chain[n++] = k;
    while (n-- > 0) {
        NODE *scope = NodeAt(chain[n]);
        AML_RESTRICTION own, *saved = g_Restriction;
        AML_VAL out;
        BOOLEAN evaluating = g_Evaluating, blocked = g_EvalBlocked;
        int captured = g_NShadow;

        if (scope->Type != NT_SCOPE || scope->Arg) continue;
        scope->Arg = 1;
        k = Unalias(FindChild(chain[n], "_INI"));
        if (k < 0 || NodeAt(k)->Type != NT_METHOD) continue;
        if (!hid && FindChild(chain[n], "_STA") >= 0) {
            ULONGLONG sta = 0xF;
            BOOLEAN known = (BOOLEAN)(OwnValue(FindChild(chain[n], "_STA"), &out) && AmlAsInt(&out, &sta));
            AmlFree(&out);
            if (known && !(sta & 1)) continue;        /* ACPI starts no absent device */
        }
        own = *saved;                                 /* a denial here is not the caller's */
        own.Previous = NULL;
        own.AllowWrites = FALSE;
        if (!hid) own.MemoryRange = LoadRange;
        g_Restriction = &own;
        g_Evaluating = g_EvalBlocked = g_ShadowFull = FALSE;
        if (EvalNode(k, NULL, 0, &out, TRUE) == AML_OK) AmlFree(&out);
        else UsbLog(LOG_INFO, "aml: an _INI did not finish\n");
        if (!hid && g_ShadowFull) g_NShadow = captured; /* it must not take the room of the others */
        g_Restriction = saved;
        g_Evaluating = evaluating;
        g_EvalBlocked = blocked;
    }
}

/* Firmware picks the address, the identifier and the interrupt of a HID in
   _INI, and what _STA and _CRS look at in the _INI of other devices. Run them
   once with every write captured, first those of the PCI root, of each HID
   over I2C device and of its parents, then the others, which may read no more
   than module-level code. The caller's restriction gives the readable memory
   of the first group. */
void AmlPrepareHid(void)
{
    int i, pass;
    char hid[16], cid[16];

    AmlInit();
    if (!g_Restriction) return;
    for (pass = 0; pass < 3; pass++) {
        for (i = 0; i < g_Devs.Count; i++) {
            if (pass == 2) {
                RunInit(DevAt(i)->Node, FALSE);
                continue;
            }
            IdText(FindChild(DevAt(i)->Node, "_HID"), hid, sizeof(hid));
            IdText(FindChild(DevAt(i)->Node, "_CID"), cid, sizeof(cid));
            if (pass ? HidI2cId(hid) || HidI2cId(cid) : SameText(hid, "PNP0A03") || SameText(hid, "PNP0A08"))
                RunInit(DevAt(i)->Node, TRUE);
        }
    }
    g_ShadowBase = g_NShadow;
}

/* ------------------------------------------------------------------ */
/* ResourceTemplate parsing (_CRS result buffers and Field connections) */
/* ------------------------------------------------------------------ */
static BOOLEAN SrcLast(const UCHAR *T, ULONG s, ULONG end, char *full, ULONG size, char *last4)
{
    ULONG seg = s, k, n, m;
    full[0] = last4[0] = 0;
    for (k = s; k < end && T[k]; k++) {}
    n = k - s;
    if (!n || n >= size || k == end) return FALSE;
    for (m = 0; m < n; m++) {
        full[m] = (char)T[s + m];
    }
    full[m] = 0;
    /* last segment */
    seg = s;
    for (k = s; k < end && T[k]; k++) {
        if (T[k] == '.' || T[k] == '\\' || T[k] == '^') {
            seg = k + 1;
        }
    }
    n = k - seg;
    if (n >= 1 && n <= 4) {
        for (m = 0; m < 4; m++) {
            last4[m] = (char)(m < n ? T[seg + m] : '_');
        }
        last4[4] = 0;
    }
    return TRUE;
}

BOOLEAN AmlGlobalInt(const char *Seg4, ULONGLONG *Val)
{
    int i;
    AmlInit();
    for (i = 1; i < g_Nodes.Count; i++) {
        AML_VAL v;
        BOOLEAN ok;
        if (NodeAt(i)->Type != NT_NAME || NodeAt(i)->Seg != G32((const UCHAR *)Seg4)) continue;
        ok = (BOOLEAN)(OwnValue(i, &v) && AmlAsInt(&v, Val));
        AmlFree(&v);
        if (ok) return TRUE;
    }
    return FALSE;
}

BOOLEAN AmlGpioController(const char *Name4, char *HidOut, ULONG HidSize, ULONG *Uid, AML_CRS *Crs)
{
    int i;
    AmlInit();
    if (HidOut) {
        HidOut[0] = 0;
    }
    if (Uid) {
        *Uid = 0;
    }
    UsbMemSet(Crs, 0, sizeof(*Crs));
    for (i = 0; i < g_Devs.Count; i++) {
        const char *path = DevAt(i)->Path;
        char hid[16];
        if (!path[0] || NodeAt(DevAt(i)->Node)->Seg != G32((const UCHAR *)Name4)) continue;
        IdText(FindChild(DevAt(i)->Node, "_HID"), hid, sizeof(hid));
        if (hid[0] == 0) {
            continue;                                 /* must be a real controller device */
        }
        if (HidOut) {
            ULONG k = 0;
            while (hid[k] && k + 1 < HidSize) { HidOut[k] = hid[k]; k++; }
            HidOut[k] = 0;
        }
        {
            AML_VAL v;
            ULONGLONG u = 0;
            AML_RESTRICTION query;
            BOOLEAN restricted = g_Restriction != NULL;
            int result;

            if (restricted) {
                query = *g_Restriction;
                query.AllowWrites = FALSE;
                AmlBeginRestricted(&query);
            }
            result = AmlEvalMethod(path, "_UID", NULL, 0, &v);
            if (result == AML_OK && AmlAsInt(&v, &u) && Uid) *Uid = (ULONG)u;
            AmlFree(&v);
            if (result != AML_BLOCKED) {
                result = AmlEvalMethod(path, "_CRS", NULL, 0, &v);
                if (result == AML_OK) AmlParseCrs(&v, Crs);
                AmlFree(&v);
            }
            if (restricted && AmlEndRestricted()) return FALSE;
            return (BOOLEAN)(result != AML_BLOCKED);
        }
    }
    return FALSE;
}

/* Used by boot discovery, the passive I2C worker and power transitions
   while the host has paused that worker. */
BOOLEAN AmlBeginRestricted(AML_RESTRICTION *Scope)
{
    AML_RESTRICTION *active;

    for (active = g_Restriction; active != NULL; active = active->Previous) {
        if (active == Scope) return FALSE;
    }
    Scope->Previous = g_Restriction;
    Scope->Blocked = FALSE;
    g_Restriction = Scope;
    return TRUE;
}

BOOLEAN AmlEndRestricted(void)
{
    AML_RESTRICTION *scope = g_Restriction;

    if (scope == NULL) return FALSE;
    g_Restriction = scope->Previous;
    return scope->Blocked;
}

/* Read Name (_CRS, Buffer (...)) without entering the evaluator. */
BOOLEAN AmlStaticCrs(const char *Path, AML_CRS *Crs)
{
    char full[AML_PATH];
    NODE *node;
    AML_VAL v;
    VAL data;
    ULONG p;
    int i;

    AmlInit();
    if (!ObjectPath(Path, "_CRS", full)) return FALSE;
    i = FindNode(full);
    if (i < 0 || NodeAt(i)->Type != NT_NAME) return FALSE;
    node = NodeAt(i);
    UsbMemSet(&v, 0, sizeof(v));
    if (node->Val.Kind == V_LAZY) {
        p = node->A;
        if (!BuildData(node->Tab, node->Parent, &p, node->B, &data, 0)) return FALSE;
    } else {
        Share(&data, &node->Val);
    }
    if (data.Kind != V_BUF || !Known(&data)) {
        Drop(&data);
        return FALSE;
    }
    v.Kind = AMLV_BUF;
    v.Buf = data.u.Obj->d.Byte;
    v.Len = data.u.Obj->Len;
    AmlParseCrs(&v, Crs);
    Drop(&data);
    return TRUE;
}

void AmlParseCrs(const AML_VAL *Buf, AML_CRS *Crs)
{
    const UCHAR *T;
    ULONG len, i;
    UsbMemSet(Crs, 0, sizeof(*Crs));
    if (Buf == NULL || (Buf->Kind != AMLV_BUF && Buf->Kind != AMLV_STR) || Buf->Buf == NULL) {
        return;
    }
    T = Buf->Buf;
    len = Buf->Len;
    for (i = 0; i + 2 < len;) {
        UCHAR tag = T[i];
        if (tag & 0x80) {                             /* large resource */
            ULONG dl = (i + 3 <= len) ? G16(T + i + 1) : 0;
            if (i + 3 + dl > len) {
                break;
            }
            if (tag == 0x8E && dl >= 15 && (T[i + 3] == 1 || T[i + 3] == 2) &&
                T[i + 5] == 1 && Crs->NI2c < 4) {
                ULONG tl = G16(T + i + 10);
                AML_I2C_RES *c;
                if (tl < 6 || tl > dl - 9) {
                    i += 3 + dl;
                    continue;
                }
                c = &Crs->I2c[Crs->NI2c++];
                c->Addr = (USHORT)(G16(T + i + 16) & 0x3FF);
                c->Speed = G32(T + i + 12);
                c->BadSource = (BOOLEAN)(tl < dl - 9 && !SrcLast(T, i + 12 + tl, i + 3 + dl,
                                                c->Ctrl, sizeof(c->Ctrl), c->Ctrl4));
            } else if (tag == 0x8C && dl >= 16 && T[i + 3] <= 2 && Crs->NGpio < 8) {   /* GpioInt / GpioIo */
                ULONG pinoff = G16(T + i + 14);
                ULONG srcoff = G16(T + i + 17);
                AML_GPIO_RES *g = &Crs->Gpio[Crs->NGpio++];
                if (pinoff >= 7 && i + pinoff + 2 <= i + 3 + dl) {
                    g->Pin = (USHORT)G16(T + i + pinoff);
                }
                g->IsInt = (UCHAR)(T[i + 4] == 0);    /* 0 = interrupt connection, 1 = IO */
                /* flags at +7 (word): bit0 edge/level for int; polarity bits 1-2 */
                {
                    USHORT fl = (USHORT)G16(T + i + 7);
                    if (g->IsInt) {
                        g->Level = (UCHAR)(!(fl & 1));            /* 0 edge, 1 level (HID over I2C: level) */
                        g->ActiveLow = (UCHAR)(((fl >> 1) & 3) == 1);
                        g->Shared = (UCHAR)((T[i + 9]) & 1);
                    } else {
                        g->ActiveLow = 0;
                    }
                }
                if (srcoff && i + srcoff < i + 3 + dl) {
                    SrcLast(T, i + srcoff, i + 3 + dl, g->Ctrl, sizeof(g->Ctrl), g->Ctrl4);
                }
            } else if (tag == 0x86 && Crs->NMem < 8 && i + 11 <= len) {   /* Memory32Fixed */
                Crs->MemBase[Crs->NMem] = G32(T + i + 4);
                Crs->MemLen[Crs->NMem] = G32(T + i + 8);
                if (Crs->MemBase[Crs->NMem]) {
                    Crs->NMem++;
                }
            }
            i += 3 + dl;
        } else {                                      /* small resource */
            ULONG sl = tag & 0x07;
            if ((tag >> 3) == 0x0F) {                 /* EndTag */
                break;
            }
            i += 1 + sl;
        }
    }
}
