/* Claim-checked SMBus source binding. */
#include "plat_smb_host.h"

#define HST_STS 0
#define HST_CNT 2
#define HST_CMD 3
#define HST_ADD 4
#define HST_DAT0 5
#define BLK_DAT 7
#define AUX_STS 12
#define AUX_CTL 13

#define ST_BUSY 0x01
#define ST_INTR 0x02
#define ST_NACK 0x04
#define ST_ERROR 0x18
#define ST_INUSE 0x40
#define ST_BYTE 0x80
#define ST_FLAGS (ST_INTR | ST_NACK | ST_ERROR | ST_BYTE)
#define CNT_KILL 0x02
#define CNT_LAST 0x20
#define CNT_START 0x40
#define PROTO_BLOCK 0x14
#define AUX_E32B 0x02
#define E32B_WRITE_FAILED 3

/* One 9-clock byte at the 10 kHz SMBus minimum clock is 900 us. A byte
   wait in the deadline section ends at BYTE_US. The first wait after START
   covers the address, command, repeated address, count and first data
   byte. WAIT_US bounds the wait for a foreign INUSE holder. */
#define BYTE_US 1000U
#define HEAD_BYTES 5U
#define WAIT_US 20000U
#define STEP_US 10U
#define ABORT_US 2000U

typedef struct {
    PLAT_SMB_WINDOW Token;
    void *Map;
    plat_u8 E32b, Owned, Started, BusySeen, AuxSaved, AuxOriginal;
    plat_u8 ImcFlag, ImcCleared, ImcPending, ImcHeld;
} SMB_WINDOW;

typedef struct {
    int Done, Status;
} SMB_DRAIN;

typedef struct Lease {
    struct Lease *Next;
    SMB_DRAIN *Drain;
    SMB_OWNER_GRANT Grant;
    PLAT_SMB_HOST Token;
    SMB_WINDOW Window[SMB_OWNER_KINDS];
    plat_u32 SavedCommand, SavedMode;
    plat_u8 CommandDirty, ModeDirty, CheckDecode;
    plat_u8 Closing, Active, Fault;
} SMB_LEASE;

/* An image-local registry protected by the owner gate. Zero is permanently
   invalid. Exhaustion after wrap fails closed for the rest of the image. */
static SMB_LEASE *leases;
static plat_u32 next_token = 1;

static SMB_LEASE *find_host(PLAT_SMB_HOST token)
{
    SMB_LEASE *h;
    for (h = leases; h; h = h->Next)
        if (h->Token == token) return h;
    return 0;
}

static SMB_LEASE *find_window(PLAT_SMB_WINDOW token, plat_u8 *kind)
{
    SMB_LEASE *h;
    unsigned i;
    if (token)
        for (h = leases; h; h = h->Next)
            for (i = 0; i < SMB_OWNER_KINDS; ++i)
                if (h->Window[i].Token == token) {
                    *kind = (plat_u8)i;
                    return h;
                }
    return 0;
}

static void keep(SMB_LEASE *h, plat_u8 reason)
{
    if ((h->Fault & reason) != reason) {
        h->Fault |= reason;
        PlatSmbOwner.Retain(&h->Grant, reason);
    }
}

static int current(SMB_LEASE *h)
{
    if ((h->Fault & SMB_RETAIN_LOST) ||
        PlatSmbOwner.Current(&h->Grant) != PLAT_SMB_OK) {
        keep(h, SMB_RETAIN_LOST);
        return PLAT_SMB_NOT_READY;
    }
    return PLAT_SMB_OK;
}

static int admit(SMB_LEASE *h)
{
    if (!h || h->Closing || current(h) != PLAT_SMB_OK)
        return PLAT_SMB_NOT_READY;
    if (h->Active) return PLAT_SMB_BUSY;
    if (h->Fault & (SMB_RETAIN_BUSY | SMB_RETAIN_IMC)) return PLAT_SMB_BUSY;
    if (h->Fault) return PLAT_SMB_ERR;
    return PLAT_SMB_OK;
}

static int cfg_read(SMB_LEASE *h, plat_u16 off, plat_u8 width, plat_u32 *value)
{
    int r = current(h);
    if (r == PLAT_SMB_OK)
        r = PlatSmbOwner.PciRead(h->Grant.Bdf, off, width, value);
    return r;
}

static int cfg_write(SMB_LEASE *h, plat_u16 off, plat_u8 width, plat_u32 value)
{
    int r = current(h);
    if (r == PLAT_SMB_OK)
        r = PlatSmbOwner.PciWrite(h->Grant.Bdf, off, width, value);
    return r;
}

static int identity(SMB_LEASE *h)
{
    plat_u32 id;
    int r = cfg_read(h, 0, 4, &id);
    if (r == PLAT_SMB_OK && id != h->Grant.PciId) {
        keep(h, SMB_RETAIN_LOST);
        r = PLAT_SMB_NOT_READY;
    }
    return r;
}

static int i801(const SMB_LEASE *h)
{
    return h->Grant.Profile == SMB_OWNER_I801;
}

static int has_aux(const SMB_LEASE *h)
{
    plat_u32 id = h->Grant.PciId >> 16;
    return i801(h) && id != 0x2413 && id != 0x2423 &&
           id != 0x2443 && id != 0x2483;
}

static int valid_grant(const SMB_OWNER_GRANT *g, plat_u32 bdf)
{
    plat_u32 ven = g->PciId & 0xffffU;
    if (g->Bdf != bdf || g->ConfigExtent < 8 || g->ConfigExtent > 4096 ||
        (g->DecodeMask & ~3U) || (g->ModeMask & ~5U))
        return 0;
    if (g->Profile == SMB_OWNER_I801)
        return ven == 0x8086 && g->ConfigExtent > 0x40;
    if (g->ModeMask) return 0;
    if (g->Profile == SMB_OWNER_PIIX4) return g->PciId == 0x71138086UL;
    return g->Profile == SMB_OWNER_FCH &&
           (ven == 0x1022 || ven == 0x1002 || ven == 0x1d94);
}

static void clear_bytes(void *buffer, unsigned size)
{
    unsigned char *p = buffer;
    while (size--) *p++ = 0;
}

int PLAT_CALL PlatSmbOpenHost(plat_u32 bdf, plat_u8 source, PLAT_SMB_HOST *out)
{
    SMB_OWNER_GRANT grant;
    SMB_LEASE *h, *other;
    plat_u32 id;
    int r;

    if (!out) return PLAT_SMB_INVALID;
    *out = 0;
    if (bdf > 0xffffU || source < PLAT_SMB_CLAIM_CONFIGMGR ||
        source > PLAT_SMB_CLAIM_WDM_TRANSLATED) return PLAT_SMB_INVALID;
    if (!PlatSmbOwner.Context()) return PLAT_SMB_DENIED;
    PlatSmbOwner.Lock();
    r = PlatSmbOwner.Claim(bdf, source, &grant);
    if (r != PLAT_SMB_OK) goto done;
    if (!valid_grant(&grant, bdf)) {
        r = PLAT_SMB_DENIED;
        goto done;
    }
    for (other = leases; other; other = other->Next)
        if (other->Grant.Bdf == bdf) {
            r = current(other);
            if (r == PLAT_SMB_OK) r = PLAT_SMB_BUSY;
            goto done;
        }
    grant.Source = source;
    r = PlatSmbOwner.Current(&grant);
    if (r != PLAT_SMB_OK) goto done;
    if (grant.Profile == SMB_OWNER_FCH && PlatSmbOwner.OpenFchPciId)
        r = PlatSmbOwner.OpenFchPciId(bdf, &id);
    else
        r = PlatSmbOwner.PciRead(bdf, 0, 4, &id);
    if (r != PLAT_SMB_OK) goto done;
    if (id == 0xffffffffUL || !(id & 0xffffU) || (id & 0xffffU) == 0xffffU) {
        r = PLAT_SMB_NO_TARGET;
        goto done;
    }
    if (id != grant.PciId) {
        r = PLAT_SMB_DENIED;
        goto done;
    }
    h = next_token ? PlatSmbOwner.Alloc((plat_u32)sizeof(*h)) : 0;
    if (!h) {
        r = PLAT_SMB_NO_MEMORY;
        goto done;
    }
    clear_bytes(h, (unsigned)sizeof(*h));
    h->Grant = grant;
    h->Token = next_token++;
    h->Next = leases;
    leases = h;
    *out = h->Token;
done:
    PlatSmbOwner.Unlock();
    return r;
}

int PLAT_CALL PlatSmbEnumerate(PLAT_SMB_HOST token, plat_u16 index, plat_u32 *bdf)
{
    SMB_LEASE *h;
    int r;
    if (!bdf) return PLAT_SMB_INVALID;
    *bdf = 0;
    if (!PlatSmbOwner.Context()) return PLAT_SMB_DENIED;
    PlatSmbOwner.Lock();
    h = find_host(token);
    r = admit(h);
    if (r == PLAT_SMB_OK) {
        if (index) r = PLAT_SMB_NO_TARGET;
        else *bdf = h->Grant.Bdf;
    }
    PlatSmbOwner.Unlock();
    return r;
}

static int pci_scope(SMB_LEASE *h, plat_u32 bdf, plat_u16 off, plat_u8 width)
{
    int r = admit(h);
    if (r != PLAT_SMB_OK) return r;
    if (bdf != h->Grant.Bdf) return PLAT_SMB_DENIED;
    if ((width != 1 && width != 2 && width != 4) ||
        (off & (width - 1)) || (plat_u32)off + width > h->Grant.ConfigExtent)
        return PLAT_SMB_INVALID;
    return PLAT_SMB_OK;
}

int PLAT_CALL PlatSmbPciRead(PLAT_SMB_HOST token, plat_u32 bdf, plat_u16 off,
                            plat_u8 width, plat_u32 *value)
{
    SMB_LEASE *h;
    plat_u32 v = 0;
    int r;
    if (!value) return PLAT_SMB_INVALID;
    *value = 0;
    if (!PlatSmbOwner.Context()) return PLAT_SMB_DENIED;
    PlatSmbOwner.Lock();
    h = find_host(token);
    r = pci_scope(h, bdf, off, width);
    if (r == PLAT_SMB_OK) r = identity(h);
    if (r == PLAT_SMB_OK) r = cfg_read(h, off, width, &v);
    if (r == PLAT_SMB_OK) *value = v;
    PlatSmbOwner.Unlock();
    return r;
}

static int window_read(SMB_LEASE *h, plat_u8 kind, plat_u16 off, plat_u8 *value)
{
    int r = current(h);
    if (r != PLAT_SMB_OK) return r;
    if (!h->Window[kind].Map || off >= h->Grant.Range[kind].Extent)
        return PLAT_SMB_INVALID;
    return PlatSmbOwner.Read8(h->Window[kind].Map, off, value);
}

static int window_write(SMB_LEASE *h, plat_u8 kind, plat_u16 off, plat_u8 value)
{
    int r = current(h);
    if (r != PLAT_SMB_OK) return r;
    if (!h->Window[kind].Map || off >= h->Grant.Range[kind].Extent)
        return PLAT_SMB_INVALID;
    return PlatSmbOwner.Write8(h->Window[kind].Map, off, value);
}

static int registers_enabled(SMB_LEASE *h, plat_u8 kind);
static int sample_status(SMB_LEASE *h, plat_u8 kind, plat_u8 *st);

static int drop_inuse(SMB_LEASE *h, plat_u8 kind, plat_u8 value)
{
    SMB_WINDOW *w = &h->Window[kind];
    int r = window_write(h, kind, HST_STS, value);
    /* An error can arrive after the semaphore has already changed hands. */
    w->Owned = 0;
    w->E32b = 0;
    if (r != PLAT_SMB_OK) {
        if (current(h) != PLAT_SMB_OK) return PLAT_SMB_NOT_READY;
        keep(h, SMB_RETAIN_RESTORE);
        r = PLAT_SMB_ERR;
    }
    return r;
}

static int idle(SMB_LEASE *h, plat_u8 kind)
{
    SMB_WINDOW *w = &h->Window[kind];
    plat_u8 st;
    int r;
    if (!w->Map) return PLAT_SMB_OK;
    r = registers_enabled(h, kind);
    /* A checked config change can disable this window only after the
       live idle check in transaction_idle. Do not read disabled decode. */
    if (r == PLAT_SMB_DENIED && !w->Started && !w->BusySeen && !w->Owned)
        return PLAT_SMB_OK;
    if (r != PLAT_SMB_OK) return r;
    r = sample_status(h, kind, &st);
    if (r != PLAT_SMB_OK) return r;
    if ((st & ST_BUSY) ||
        (w->Started && !(st & (ST_INTR | ST_NACK | ST_ERROR))))
        return PLAT_SMB_BUSY;
    w->BusySeen = 0;
    w->Started = 0;
    return PLAT_SMB_OK;
}

static int transaction_idle(SMB_LEASE *h)
{
    plat_u8 kind;
    for (kind = PLAT_SMB_IO; kind <= PLAT_SMB_MMIO; ++kind) {
        SMB_WINDOW *w = &h->Window[kind];
        int owned = w->Owned;
        int r = idle(h, kind);
        if (r == PLAT_SMB_OK && !owned && w->Owned)
            r = drop_inuse(h, kind, ST_INUSE);
        if (r != PLAT_SMB_OK) return r;
    }
    return PLAT_SMB_OK;
}

static int program_config(SMB_LEASE *h, plat_u16 off, plat_u8 width,
                          plat_u32 value)
{
    plat_u32 verified = 0;
    int r = cfg_write(h, off, width, value);
    if (r == PLAT_SMB_OK) r = cfg_read(h, off, width, &verified);
    if (r == PLAT_SMB_OK && verified != value) r = PLAT_SMB_ERR;
    return r;
}

static int set_mode(SMB_LEASE *h, plat_u32 target);

int PLAT_CALL PlatSmbPciWrite(PLAT_SMB_HOST token, plat_u32 bdf, plat_u16 off,
                             plat_u8 width, plat_u32 value)
{
    SMB_LEASE *h;
    plat_u32 old = 0, mask;
    plat_u8 *dirty;
    plat_u32 *saved;
    int r;

    if (!PlatSmbOwner.Context()) return PLAT_SMB_DENIED;
    PlatSmbOwner.Lock();
    h = find_host(token);
    r = pci_scope(h, bdf, off, width);
    if (r != PLAT_SMB_OK) goto done;
    if (off == 4 && (width == 1 || width == 2)) {
        mask = h->Grant.DecodeMask;
        dirty = &h->CommandDirty;
        saved = &h->SavedCommand;
    } else if (off == 0x40 && width == 1 && i801(h)) {
        mask = h->Grant.ModeMask;
        dirty = &h->ModeDirty;
        saved = &h->SavedMode;
    } else {
        r = PLAT_SMB_DENIED;
        goto done;
    }
    if (!mask || (width == 1 ? value > 0xffU : value > 0xffffU)) {
        r = PLAT_SMB_DENIED;
        goto done;
    }
    r = identity(h);
    if (r == PLAT_SMB_OK) r = cfg_read(h, off, width, &old);
    if (r != PLAT_SMB_OK) goto done;
    if (old == (width == 1 ? 0xffU : 0xffffU)) {
        r = PLAT_SMB_ERR;
        goto done;
    }
    if ((value ^ old) & ~mask) {
        r = PLAT_SMB_DENIED;
        goto done;
    }
    if (value == old) goto done;
    r = transaction_idle(h);
    if (r != PLAT_SMB_OK) goto done;
    if (h->Window[PLAT_SMB_IO].Owned || h->Window[PLAT_SMB_MMIO].Owned) {
        r = PLAT_SMB_BUSY;
        goto done;
    }
    if (!*dirty) *saved = old;
    *dirty = 1;
    h->CheckDecode = 1;
    h->Window[PLAT_SMB_IO].E32b = 0;
    h->Window[PLAT_SMB_MMIO].E32b = 0;
    r = off == 4 ? program_config(h, off, width, value) : set_mode(h, value);
done:
    PlatSmbOwner.Unlock();
    return r;
}

static int verified_bar(SMB_LEASE *h, plat_u32 *base)
{
    plat_u32 bar;
    int r = cfg_read(h, 0x20, 4, &bar);
    if (r != PLAT_SMB_OK) return r;
    if ((bar & 3) != 1 || bar > 0xffffU || !(bar & 0xffe0U))
        return PLAT_SMB_NO_TARGET;
    bar &= 0xffe0U;
    if (h->Grant.Range[PLAT_SMB_IO].Base != bar ||
        h->Grant.Range[PLAT_SMB_IO].Extent < 32) return PLAT_SMB_DENIED;
    *base = bar;
    return PLAT_SMB_OK;
}

int PLAT_CALL PlatSmbProbeI801(PLAT_SMB_HOST token, plat_u32 bdf,
                             plat_u32 *base, plat_u8 *may_change_mode)
{
    SMB_LEASE *h;
    int r;
    if (base) *base = 0;
    if (may_change_mode) *may_change_mode = 0;
    if (!base || !may_change_mode) return PLAT_SMB_INVALID;
    if (!PlatSmbOwner.Context()) return PLAT_SMB_DENIED;
    PlatSmbOwner.Lock();
    h = find_host(token);
    r = pci_scope(h, bdf, 0x20, 4);
    if (r == PLAT_SMB_OK && !i801(h)) r = PLAT_SMB_UNSUPPORTED;
    if (r == PLAT_SMB_OK) r = identity(h);
    if (r == PLAT_SMB_OK) r = verified_bar(h, base);
    if (r == PLAT_SMB_OK)
        *may_change_mode = (plat_u8)((h->Grant.ModeMask & 5) == 5);
    PlatSmbOwner.Unlock();
    return r;
}

static int claim_window(PLAT_SMB_HOST token, plat_u32 bdf, plat_u8 kind,
                        plat_u32 base, plat_u16 extent, PLAT_SMB_WINDOW *out)
{
    SMB_LEASE *h;
    SMB_WINDOW *w;
    SMB_OWNER_RANGE *range;
    plat_u32 v = 0;
    int r;

    if (!out) return PLAT_SMB_INVALID;
    *out = 0;
    if (!PlatSmbOwner.Context()) return PLAT_SMB_DENIED;
    PlatSmbOwner.Lock();
    h = find_host(token);
    r = admit(h);
    if (r != PLAT_SMB_OK) goto done;
    range = &h->Grant.Range[kind];
    w = &h->Window[kind];
    if (bdf != h->Grant.Bdf || !range->Extent ||
        (kind > PLAT_SMB_MMIO && h->Grant.Profile != SMB_OWNER_FCH) ||
        (kind <= PLAT_SMB_MMIO && (base != range->Base || extent != range->Extent))) {
        r = PLAT_SMB_DENIED;
        goto done;
    }
    if (kind <= PLAT_SMB_MMIO &&
        (range->Extent < 8 || range->Base + (range->Extent - 1U) < range->Base ||
         (kind == PLAT_SMB_IO && (range->Base > 0xffffU ||
          range->Base + range->Extent > 0x10000UL)))) {
        r = PLAT_SMB_DENIED;
        goto done;
    }
    if (w->Token || (kind <= PLAT_SMB_MMIO &&
        h->Window[kind == PLAT_SMB_IO ? PLAT_SMB_MMIO : PLAT_SMB_IO].Token)) {
        r = PLAT_SMB_BUSY;
        goto done;
    }
    if (!next_token) {
        r = PLAT_SMB_NO_MEMORY;
        goto done;
    }
    r = identity(h);
    if (r != PLAT_SMB_OK) goto done;
    if (kind <= PLAT_SMB_MMIO) {
        r = cfg_read(h, 4, 2, &v);
        if (r != PLAT_SMB_OK) goto done;
        if (v == 0xffffU || !(v & (kind == PLAT_SMB_IO ? 1 : 2))) {
            r = PLAT_SMB_DENIED;
            goto done;
        }
        if (i801(h)) {
            if (kind == PLAT_SMB_IO) {
                r = verified_bar(h, &v);
                if (r != PLAT_SMB_OK) goto done;
            }
            r = cfg_read(h, 0x40, 1, &v);
            if (r != PLAT_SMB_OK) goto done;
            if (v == 0xffU || (v & 5) != 1) {
                r = PLAT_SMB_DENIED;
                goto done;
            }
        }
    }
    r = current(h);
    if (r == PLAT_SMB_OK) r = PlatSmbOwner.Map(&h->Grant, kind, &w->Map);
    if (r == PLAT_SMB_OK && !w->Map) r = PLAT_SMB_ERR;
    if (r == PLAT_SMB_OK) *out = w->Token = next_token++;
done:
    PlatSmbOwner.Unlock();
    return r;
}

static int bad_window(PLAT_SMB_WINDOW *out)
{
    if (out) *out = 0;
    return PLAT_SMB_INVALID;
}

int PLAT_CALL PlatSmbClaimWindow(PLAT_SMB_HOST h, plat_u32 bdf, plat_u8 kind,
                                plat_u32 base, plat_u16 extent, PLAT_SMB_WINDOW *out)
{
    if (kind > PLAT_SMB_MMIO || !base || !extent) return bad_window(out);
    return claim_window(h, bdf, kind, base, extent, out);
}

int PLAT_CALL PlatSmbClaimPm(PLAT_SMB_HOST h, plat_u32 bdf, plat_u8 kind,
                            PLAT_SMB_WINDOW *out)
{
    if (kind != PLAT_SMB_PM_INDEXED && kind != PLAT_SMB_PM_MMIO)
        return bad_window(out);
    return claim_window(h, bdf, kind, 0, 0, out);
}

int PLAT_CALL PlatSmbClaimImc(PLAT_SMB_HOST h, plat_u32 bdf, PLAT_SMB_WINDOW *out)
{
    return claim_window(h, bdf, PLAT_SMB_IMC, 0, 0, out);
}

/* Reading status acquires i801 INUSE when the bit was clear. */
static int sample_status(SMB_LEASE *h, plat_u8 kind, plat_u8 *st)
{
    SMB_WINDOW *w = &h->Window[kind];
    int owned = w->Owned;
    int r = window_read(h, kind, HST_STS, st);
    if (r != PLAT_SMB_OK) return r;
    w->BusySeen = (plat_u8)(*st & ST_BUSY);
    if (i801(h) && !(*st & ST_INUSE)) w->Owned = 1;
    /* A read can latch INUSE even while another transaction is busy.
       Give back a newly acquired semaphore before returning that status. */
    if (w->BusySeen && !owned && w->Owned)
        return drop_inuse(h, kind, ST_INUSE);
    if (!w->BusySeen && (*st & (ST_INTR | ST_NACK | ST_ERROR)))
        w->Started = 0;
    return PLAT_SMB_OK;
}

static int aux_admit(SMB_LEASE *h, plat_u8 kind)
{
    SMB_WINDOW *w = &h->Window[kind];
    plat_u8 st;
    int r;
    if (!has_aux(h)) return PLAT_SMB_UNSUPPORTED;
    r = sample_status(h, kind, &st);
    if (r != PLAT_SMB_OK) return r;
    return (st & ST_BUSY) || !w->Owned ? PLAT_SMB_BUSY : PLAT_SMB_OK;
}

static int write_aux(SMB_LEASE *h, plat_u8 kind, plat_u8 value)
{
    SMB_WINDOW *w = &h->Window[kind];
    plat_u8 old, actual = 0;
    int r;
    w->E32b = E32B_WRITE_FAILED;
    r = window_read(h, kind, AUX_CTL, &old);
    if (r != PLAT_SMB_OK) return r;
    if (!w->AuxSaved) {
        w->AuxOriginal = old;
        w->AuxSaved = 1;
    }
    r = window_write(h, kind, AUX_CTL, value);
    if (r == PLAT_SMB_OK) r = window_read(h, kind, AUX_CTL, &actual);
    if (r == PLAT_SMB_OK) {
        if (actual != value) r = PLAT_SMB_ERR;
        else w->E32b = (plat_u8)((actual & AUX_E32B) ? 2 : 1);
    }
    return r;
}

static int start_check(const SMB_LEASE *h, plat_u8 kind, plat_u16 off,
                       plat_u8 value, int paced)
{
    unsigned protocol = value & 0x1c;
    if (off != HST_CNT || !(value & CNT_START)) return PLAT_SMB_OK;
    if (protocol == 0x18 || protocol == 0x1c) return PLAT_SMB_UNSUPPORTED;
    if (paced)
        return protocol == PROTO_BLOCK && i801(h) && !has_aux(h)
            ? PLAT_SMB_OK : PLAT_SMB_UNSUPPORTED;
    if (protocol == PROTO_BLOCK && i801(h) &&
        (!has_aux(h) || h->Window[kind].E32b != 2)) return PLAT_SMB_DENIED;
    return PLAT_SMB_OK;
}

static int registers_enabled(SMB_LEASE *h, plat_u8 kind)
{
    plat_u32 v = 0;
    int r;
    /* A checked mode/decode write can invalidate a previously mapped window. */
    if (!h->CheckDecode) return PLAT_SMB_OK;
    r = cfg_read(h, 4, 2, &v);
    if (r != PLAT_SMB_OK) return r;
    if (v == 0xffffU) return PLAT_SMB_ERR;
    if (!(v & (kind == PLAT_SMB_IO ? 1 : 2))) return PLAT_SMB_DENIED;
    if (!i801(h)) return PLAT_SMB_OK;
    r = cfg_read(h, 0x40, 1, &v);
    if (r == PLAT_SMB_OK) {
        if (v == 0xffU) r = PLAT_SMB_ERR;
        else if ((v & 5) != 1) r = PLAT_SMB_DENIED;
    }
    return r;
}

static int imc_write(SMB_LEASE *h, plat_u16 index, plat_u8 value)
{
    SMB_WINDOW *w = &h->Window[PLAT_SMB_IMC];
    int r;
    if (index == 0x80 && (w->ImcPending ||
        (w->ImcHeld && w->ImcFlag != 0xb5))) return PLAT_SMB_BUSY;
    if (index == 0x80) {
        if (value != 0x96 || !w->ImcCleared ||
            (w->ImcFlag != 0xb4 && w->ImcFlag != 0xb5))
            return PLAT_SMB_DENIED;
        w->ImcPending = 1;
        w->ImcCleared = 0;
    }
    if (w->ImcPending && index != 0x80) return PLAT_SMB_BUSY;
    r = window_write(h, PLAT_SMB_IMC, index, value);
    if (r == PLAT_SMB_OK && index == 0x82) w->ImcCleared = (plat_u8)(value == 0);
    if (r == PLAT_SMB_OK && index == 0x83) w->ImcFlag = value;
    return r;
}

static int restore_aux(SMB_LEASE *h, plat_u8 kind);

static int byte_access(PLAT_SMB_WINDOW token, plat_u16 off, plat_u8 *read,
                       plat_u8 value, int write, plat_u8 first, plat_u8 last)
{
    SMB_LEASE *h;
    SMB_WINDOW *w;
    plat_u8 kind = 0, data;
    int r;

    if (!write) {
        if (!read) return PLAT_SMB_INVALID;
        *read = 0;
    }
    if (!PlatSmbOwner.Context()) return PLAT_SMB_DENIED;
    PlatSmbOwner.Lock();
    h = find_window(token, &kind);
    r = admit(h);
    if (r != PLAT_SMB_OK) goto done;
    if (kind < first || kind > last) {
        r = PLAT_SMB_DENIED;
        goto done;
    }
    if (off >= h->Grant.Range[kind].Extent) {
        r = PLAT_SMB_INVALID;
        goto done;
    }
    w = &h->Window[kind];
    if (kind <= PLAT_SMB_MMIO) {
        if (write) {
            r = start_check(h, kind, off, value, 0);
            if (r != PLAT_SMB_OK) goto done;
        }
        r = registers_enabled(h, kind);
        if (r != PLAT_SMB_OK) goto done;
        if (i801(h) && (off == AUX_CTL || off == AUX_STS)) {
            r = aux_admit(h, kind);
            if (r != PLAT_SMB_OK) goto done;
        }
    }
    if (write) {
        if (kind == PLAT_SMB_IMC) {
            r = imc_write(h, off, value);
        } else if (kind <= PLAT_SMB_MMIO && i801(h) && off == AUX_CTL) {
            r = write_aux(h, kind, value);
        } else {
            if (kind <= PLAT_SMB_MMIO && off == HST_CNT && (value & CNT_START))
                w->Started = 1;
            if (kind <= PLAT_SMB_MMIO && off == HST_STS && i801(h) &&
                (value & ST_INUSE)) {
                if (!w->Owned) {
                    r = PLAT_SMB_DENIED;
                    goto done;
                }
                r = idle(h, kind);
                if (r == PLAT_SMB_OK) r = restore_aux(h, kind);
                if (r == PLAT_SMB_OK) r = drop_inuse(h, kind, value);
            } else {
                r = window_write(h, kind, off, value);
            }
        }
    } else {
        if (kind <= PLAT_SMB_MMIO && off == HST_STS)
            r = sample_status(h, kind, &data);
        else
            r = window_read(h, kind, off, &data);
        if (r != PLAT_SMB_OK) goto done;
        if (kind <= PLAT_SMB_MMIO && off == AUX_CTL && i801(h) &&
            w->E32b != E32B_WRITE_FAILED)
            w->E32b = (plat_u8)((data & AUX_E32B) ? 2 : 1);
        if (kind == PLAT_SMB_IMC && off == 0x82 && data == 0xfa && w->ImcPending) {
            w->ImcPending = 0;
            w->ImcHeld = (plat_u8)(w->ImcFlag == 0xb4);
        }
        *read = data;
    }
done:
    PlatSmbOwner.Unlock();
    return r;
}

int PLAT_CALL PlatSmbRead8(PLAT_SMB_WINDOW w, plat_u16 off, plat_u8 *value)
{
    return byte_access(w, off, value, 0, 0, PLAT_SMB_IO, PLAT_SMB_MMIO);
}

int PLAT_CALL PlatSmbWrite8(PLAT_SMB_WINDOW w, plat_u16 off, plat_u8 value)
{
    return byte_access(w, off, 0, value, 1, PLAT_SMB_IO, PLAT_SMB_MMIO);
}

int PLAT_CALL PlatSmbPmRead8(PLAT_SMB_WINDOW w, plat_u8 index, plat_u8 *value)
{
    return byte_access(w, index, value, 0, 0, PLAT_SMB_PM_INDEXED, PLAT_SMB_PM_MMIO);
}

int PLAT_CALL PlatSmbPmWrite8(PLAT_SMB_WINDOW w, plat_u8 index, plat_u8 value)
{
    return byte_access(w, index, 0, value, 1, PLAT_SMB_PM_INDEXED, PLAT_SMB_PM_MMIO);
}

int PLAT_CALL PlatSmbImcRead8(PLAT_SMB_WINDOW w, plat_u8 index, plat_u8 *value)
{
    return byte_access(w, index, value, 0, 0, PLAT_SMB_IMC, PLAT_SMB_IMC);
}

int PLAT_CALL PlatSmbImcWrite8(PLAT_SMB_WINDOW w, plat_u8 index, plat_u8 value)
{
    return byte_access(w, index, 0, value, 1, PLAT_SMB_IMC, PLAT_SMB_IMC);
}

static int unwind_status(SMB_LEASE *h, int r)
{
    if (current(h) != PLAT_SMB_OK) return PLAT_SMB_NOT_READY;
    if (r == PLAT_SMB_BUSY) keep(h, SMB_RETAIN_BUSY);
    else if (r != PLAT_SMB_OK) {
        keep(h, SMB_RETAIN_RESTORE);
        r = PLAT_SMB_ERR;
    }
    return r;
}

static int restore_bits(SMB_LEASE *h, plat_u16 off, plat_u8 width,
                        plat_u32 saved, plat_u32 mask)
{
    plat_u32 value = 0;
    int r = cfg_read(h, off, width, &value);
    if (r != PLAT_SMB_OK) return r;
    if (value == (width == 1 ? 0xffU : 0xffffU)) return PLAT_SMB_ERR;
    if (!((value ^ saved) & mask)) return PLAT_SMB_OK;
    return program_config(h, off, width, (value & ~mask) | (saved & mask));
}

/* Take i801 INUSE for this host. Firmware or another agent holding it
   gets 20 ms to yield an accepted status sample. A sample already in
   flight can finish later. The poll cap bounds the count when the clock
   stops or is unavailable, with sample overhead in addition to stalls. */
static int hold_inuse(SMB_LEASE *h, plat_u8 kind)
{
    unsigned i;
    plat_u8 st;
    int r;
    plat_smb_us since = PlatSmbOwner.NowUs(), elapsed;
    for (i = 0; i <= WAIT_US / STEP_US; ++i) {
        if (PlatSmbOwner.NowUs() - since >= WAIT_US) break;
        r = sample_status(h, kind, &st);
        if (r != PLAT_SMB_OK) return r;
        elapsed = PlatSmbOwner.NowUs() - since;
        if (elapsed >= WAIT_US) break;
        if (h->Window[kind].Owned && !(st & ST_BUSY)) return PLAT_SMB_OK;
        if (i == WAIT_US / STEP_US) break;
        PlatSmbOwner.DelayUs((plat_u16)(WAIT_US - elapsed < STEP_US
                            ? WAIT_US - elapsed : STEP_US));
    }
    return PLAT_SMB_BUSY;
}

/* The i801 host mode (HOSTC) changes only while this host holds INUSE,
   so no other agent can be mid-transaction when it changes. INUSE is
   released after the change; a PCI decode restore follows that, because
   the release needs the decoded window. A transaction window is mapped
   for the semaphore if none is, and its decode is turned on for the
   exchange if a checked write turned it off, then put back. */
static int set_mode(SMB_LEASE *h, plat_u32 target)
{
    plat_u8 kind = (plat_u8)(h->Window[PLAT_SMB_MMIO].Map ? PLAT_SMB_MMIO : PLAT_SMB_IO);
    SMB_WINDOW *w;
    plat_u32 command = 0;
    plat_u8 bit;
    int r, status, mapped = 0, opened = 0;

    if (!h->Window[kind].Map && !h->Grant.Range[kind].Extent)
        kind = PLAT_SMB_MMIO;
    w = &h->Window[kind];
    if (!w->Map) {
        if (!h->Grant.Range[kind].Extent) return PLAT_SMB_ERR;
        r = current(h);
        if (r == PLAT_SMB_OK) r = PlatSmbOwner.Map(&h->Grant, kind, &w->Map);
        if (r == PLAT_SMB_OK && !w->Map) r = PLAT_SMB_ERR;
        if (r != PLAT_SMB_OK) {
            w->Map = 0;
            return r;
        }
        mapped = 1;
    }
    bit = (plat_u8)(kind == PLAT_SMB_IO ? 1 : 2);
    r = cfg_read(h, 4, 1, &command);
    if (r == PLAT_SMB_OK && command == 0xffU) r = PLAT_SMB_ERR;
    if (r == PLAT_SMB_OK && !(command & bit)) {
        if (!(h->Grant.DecodeMask & bit)) r = PLAT_SMB_ERR;
        else r = program_config(h, 4, 1, command | bit);
        opened = r == PLAT_SMB_OK;
    }
    if (r == PLAT_SMB_OK) r = hold_inuse(h, kind);
    if (r == PLAT_SMB_OK) r = restore_bits(h, 0x40, 1, target, h->Grant.ModeMask);
    if (w->Owned) {
        status = drop_inuse(h, kind, ST_INUSE);
        if (r == PLAT_SMB_OK) r = status;
    }
    if (opened) {
        /* Put back only the decode bit; keep any other live change. */
        status = restore_bits(h, 4, 1, command, bit);
        if (r == PLAT_SMB_OK) r = status;
    }
    if (mapped) {
        if (PlatSmbOwner.Unmap(w->Map) != PLAT_SMB_OK) {
            keep(h, SMB_RETAIN_RESTORE);
            if (r == PLAT_SMB_OK) r = PLAT_SMB_ERR;
        }
        clear_bytes(w, (unsigned)sizeof(*w));
    }
    return r;
}

static int restore_config(SMB_LEASE *h)
{
    int r = identity(h);
    if (r == PLAT_SMB_OK && h->ModeDirty) {
        r = set_mode(h, h->SavedMode);
        if (r == PLAT_SMB_OK) h->ModeDirty = 0;
    }
    if (r == PLAT_SMB_OK && h->CommandDirty) {
        r = restore_bits(h, 4, 1, h->SavedCommand, h->Grant.DecodeMask);
        if (r == PLAT_SMB_OK) h->CommandDirty = 0;
    }
    return unwind_status(h, r);
}

int PLAT_CALL PlatSmbRestorePciDecode(PLAT_SMB_HOST token, plat_u32 bdf)
{
    SMB_LEASE *h;
    int r;
    if (!PlatSmbOwner.Context()) return PLAT_SMB_DENIED;
    PlatSmbOwner.Lock();
    h = find_host(token);
    r = admit(h);
    if (r == PLAT_SMB_OK && bdf != h->Grant.Bdf) r = PLAT_SMB_DENIED;
    if (r == PLAT_SMB_OK) r = transaction_idle(h);
    if (r == PLAT_SMB_OK) {
        if (h->Window[PLAT_SMB_IO].Owned || h->Window[PLAT_SMB_MMIO].Owned)
            r = PLAT_SMB_BUSY;
        else
            r = restore_config(h);
    }
    PlatSmbOwner.Unlock();
    return r;
}

static int restore_aux(SMB_LEASE *h, plat_u8 kind)
{
    SMB_WINDOW *w = &h->Window[kind];
    plat_u8 v = 0;
    int r;
    if (!w->AuxSaved) return PLAT_SMB_OK;
    w->E32b = 0;
    r = aux_admit(h, kind);
    if (r == PLAT_SMB_OK) r = window_write(h, kind, AUX_CTL, w->AuxOriginal);
    if (r == PLAT_SMB_OK) r = window_read(h, kind, AUX_CTL, &v);
    if (r == PLAT_SMB_OK && v != w->AuxOriginal) r = PLAT_SMB_ERR;
    if (r == PLAT_SMB_OK) w->AuxSaved = 0;
    return r;
}

static int release_i801(SMB_LEASE *h, plat_u8 kind)
{
    SMB_WINDOW *w = &h->Window[kind];
    int r = restore_aux(h, kind);
    if (r != PLAT_SMB_OK) return r;
    if (w->Owned) return drop_inuse(h, kind, ST_INUSE | ST_FLAGS);
    w->E32b = 0;
    return r;
}

static int retire_window(SMB_LEASE *h, plat_u8 kind)
{
    SMB_WINDOW *w = &h->Window[kind];
    int r = current(h);
    if (r == PLAT_SMB_OK && (h->Fault & SMB_RETAIN_BUSY)) r = PLAT_SMB_BUSY;
    if (r == PLAT_SMB_OK && (h->Fault & SMB_RETAIN_RESTORE)) r = PLAT_SMB_ERR;
    if (r == PLAT_SMB_OK && kind == PLAT_SMB_IMC && (w->ImcHeld || w->ImcPending)) {
        keep(h, SMB_RETAIN_IMC);
        r = PLAT_SMB_BUSY;
    }
    if (r == PLAT_SMB_OK && kind <= PLAT_SMB_MMIO) {
        int owned = w->Owned;
        r = idle(h, kind);
        if (r == PLAT_SMB_OK && i801(h)) {
            if (!owned && w->Owned)
                r = drop_inuse(h, kind, ST_INUSE);
            else
                r = release_i801(h, kind);
        }
    }
    if (PlatSmbOwner.Unmap(w->Map) != PLAT_SMB_OK) {
        keep(h, SMB_RETAIN_RESTORE);
        if (r == PLAT_SMB_OK) r = PLAT_SMB_ERR;
    }
    clear_bytes(w, (unsigned)sizeof(*w));
    return unwind_status(h, r);
}

int PLAT_CALL PlatSmbReleaseWindow(PLAT_SMB_WINDOW token)
{
    SMB_LEASE *h;
    plat_u8 kind = 0;
    int r;
    if (!PlatSmbOwner.Context()) return PLAT_SMB_DENIED;
    PlatSmbOwner.Lock();
    h = find_window(token, &kind);
    if (!h || h->Closing) r = PLAT_SMB_NOT_READY;
    else if (h->Active) r = PLAT_SMB_BUSY;
    else r = retire_window(h, kind);
    PlatSmbOwner.Unlock();
    return r;
}

static int retire_host(SMB_LEASE *h)
{
    SMB_LEASE **link;
    unsigned i, newest;
    int status, r = current(h);
    PLAT_SMB_WINDOW last;
    do {
        last = 0;
        newest = 0;
        for (i = 0; i < SMB_OWNER_KINDS; ++i)
            if (h->Window[i].Token > last) {
                last = h->Window[i].Token;
                newest = i;
            }
        if (last) {
            status = retire_window(h, (plat_u8)newest);
            if (r == PLAT_SMB_OK || status == PLAT_SMB_NOT_READY) r = status;
        }
    } while (last);
    if (r == PLAT_SMB_OK && (h->Fault & (SMB_RETAIN_BUSY | SMB_RETAIN_IMC)))
        r = PLAT_SMB_BUSY;
    if (r == PLAT_SMB_OK && h->Fault) r = PLAT_SMB_ERR;
    if (r == PLAT_SMB_OK) r = restore_config(h);
    if (r == PLAT_SMB_OK) r = unwind_status(h, PlatSmbOwner.Finish(&h->Grant));
    for (link = &leases; *link != h; link = &(*link)->Next) {}
    *link = h->Next;
    PlatSmbOwner.Free(h);
    return r;
}

static void stall(plat_u16 duration)
{
    PlatSmbOwner.Unlock();
    PlatSmbOwner.DelayUs(duration);
    PlatSmbOwner.Lock();
}

int PLAT_CALL PlatSmbHandBack(PLAT_SMB_HOST token)
{
    SMB_DRAIN drain;
    SMB_LEASE *h;
    int r = PLAT_SMB_NOT_READY;
    if (!PlatSmbOwner.Context()) return PLAT_SMB_DENIED;
    PlatSmbOwner.Lock();
    h = find_host(token);
    if (h && !h->Closing) {
        h->Closing = 1;
        if (h->Active) {
            /* The paced caller publishes retirement under the same gate.
               Only this stack record is accessed after dropping the gate. */
            drain.Done = 0;
            h->Drain = &drain;
            while (!drain.Done) stall(0);
            r = drain.Status;
        } else {
            r = retire_host(h);
        }
    }
    PlatSmbOwner.Unlock();
    return r;
}

#ifdef PLAT_SMB_WDM
int PlatSmbCloseOwner(plat_u32 bdf)
{
    SMB_LEASE *h, *next;
    int drained = 1;

    for (h = leases; h; h = next) {
        next = h->Next;
        if (h->Grant.Bdf != bdf) continue;
        h->Closing = 1;
        if (h->Active) {
            drained = 0;
        } else {
            (void)retire_host(h);
        }
    }
    return drained;
}
#endif

static int wire_error(plat_u8 st)
{
    if (st & ST_NACK) return PLAT_SMB_NACK;
    if (st & ST_ERROR) return PLAT_SMB_ERR;
    return PLAT_SMB_OK;
}

/* Inside the deadline section. Wait for BYTE_DONE, or for the terminal
   status, at most 'bound' us after 'since' by the clock and at most
   bound / STEP_US stalls by count. The count bounds a stopped counter
   if each stall and sample returns. A sample at or after the deadline
   counts as late even if it shows the event. A BYTE_DONE seen while awaiting the terminal status
   is a protocol error even alongside INTR, so it is KILLed here. */
static int section_wait(void *map, plat_u32 bound, plat_smb_us since,
                        int terminal, plat_u8 *st)
{
    unsigned i, steps = bound / STEP_US;
    int r, done, other;
    for (i = 0; i <= steps; ++i) {
        if (i) PlatSmbOwner.DelayUs(STEP_US);
        *st = PlatSmbOwner.SectionRead8(map, HST_STS);
        if (PlatSmbOwner.NowUs() - since >= bound) break;
        if (*st == 0xff) return PLAT_SMB_ERR;
        r = wire_error(*st);
        if (r != PLAT_SMB_OK) return r;
        done = !(*st & ST_BUSY) && (*st & ST_INTR);
        other = (*st & ST_BYTE) != 0;
        if (terminal ? other : done) return PLAT_SMB_PROTO;
        if (terminal ? done : other) return PLAT_SMB_OK;
    }
    return PLAT_SMB_TIMEOUT;
}

/* i801 byte-by-byte block service holds SMBCLK low while BYTE_DONE is
   set, so no point between START and the last BYTE_DONE acknowledgement
   is safe to leave unattended. That whole span, and the terminal status
   that follows the last acknowledgement, runs in one deadline section: no interrupt, DPC or thread can delay a byte, and each wait
   ends at its bound. Any other exit issues KILL before the section ends,
   so the clock is never held low for more than one bound. */
static int section(SMB_LEASE *h, plat_u8 kind, plat_u8 *staging, int reading,
                   plat_u8 *count, int *killed, plat_u8 *st)
{
    void *map = h->Window[kind].Map;
    plat_smb_us since;
    plat_u32 saved = 0;
    unsigned i;
    plat_u8 n;
    int r = PLAT_SMB_OK;

    if (!PlatSmbOwner.Enter(&saved)) return PLAT_SMB_NOT_READY;
    h->Window[kind].Started = 1;
    since = PlatSmbOwner.NowUs();
    PlatSmbOwner.SectionWrite8(map, HST_CNT, PROTO_BLOCK | CNT_START);
    for (i = 0; i == 0 || i < *count; ++i) {
        r = section_wait(map, i ? BYTE_US : HEAD_BYTES * BYTE_US, since, 0, st);
        if (r != PLAT_SMB_OK) break;
        if (reading && i == 0) {
            n = PlatSmbOwner.SectionRead8(map, HST_DAT0);
            if (!n || n > 32) {
                r = PLAT_SMB_PROTO;
                break;
            }
            *count = n;
            if (n == 1)
                PlatSmbOwner.SectionWrite8(map, HST_CNT, PROTO_BLOCK | CNT_LAST);
        }
        if (reading) {
            staging[i] = PlatSmbOwner.SectionRead8(map, BLK_DAT);
            if (i + 2U == *count)
                PlatSmbOwner.SectionWrite8(map, HST_CNT, PROTO_BLOCK | CNT_LAST);
        } else if (i + 1U < *count) {
            PlatSmbOwner.SectionWrite8(map, BLK_DAT, staging[i + 1]);
        }
        since = PlatSmbOwner.NowUs();
        PlatSmbOwner.SectionWrite8(map, HST_STS, ST_BYTE);
    }
    if (r == PLAT_SMB_OK) r = section_wait(map, BYTE_US, since, 1, st);
    if (r != PLAT_SMB_OK) {
        PlatSmbOwner.SectionWrite8(map, HST_CNT, CNT_KILL);
        *killed = 1;
    }
    PlatSmbOwner.Leave(saved);
    return r;
}

/* KILL, unless the deadline section already issued it, then clear it and
   wait for the controller to report the end of the transaction. */
static int abort_block(SMB_LEASE *h, plat_u8 kind, int killed)
{
    unsigned i;
    plat_smb_us since;
    plat_u8 st;
    int r;

    if (!killed) {
        r = window_write(h, kind, HST_CNT, CNT_KILL);
        if (r != PLAT_SMB_OK) return unwind_status(h, r);
    }
    since = PlatSmbOwner.NowUs();
    stall(100);
    r = window_write(h, kind, HST_CNT, 0);
    if (r != PLAT_SMB_OK) return unwind_status(h, r);
    for (i = 0; i <= ABORT_US / STEP_US; ++i) {
        r = window_read(h, kind, HST_STS, &st);
        if (r != PLAT_SMB_OK) return unwind_status(h, r);
        if (!(st & ST_BUSY) && (st & (ST_ERROR | ST_NACK | ST_INTR))) {
            h->Window[kind].Started = 0;
            return PLAT_SMB_OK;
        }
        if (PlatSmbOwner.NowUs() - since >= ABORT_US) break;
        stall(STEP_US);
    }
    if (current(h) != PLAT_SMB_OK) return PLAT_SMB_NOT_READY;
    keep(h, SMB_RETAIN_BUSY);
    return PLAT_SMB_BUSY;
}

static int setup_block(SMB_LEASE *h, plat_u8 kind, plat_u8 address,
                       plat_u8 command, const plat_u8 *data, plat_u8 n)
{
    plat_u8 st;
    int r;

    r = sample_status(h, kind, &st);
    if (r != PLAT_SMB_OK) return r;
    if ((st & ST_BUSY) || !h->Window[kind].Owned) return PLAT_SMB_BUSY;
    r = window_write(h, kind, HST_STS, ST_FLAGS);
    if (r == PLAT_SMB_OK) r = window_write(h, kind, HST_ADD,
                                           (plat_u8)((address << 1) | !n));
    if (r == PLAT_SMB_OK) r = window_write(h, kind, HST_CMD, command);
    if (r == PLAT_SMB_OK && n) r = window_write(h, kind, HST_DAT0, n);
    if (r == PLAT_SMB_OK && n) r = window_write(h, kind, BLK_DAT, data[0]);
    return r;
}

int PLAT_CALL PlatSmbPacedBlock(PLAT_SMB_WINDOW token, plat_u8 address,
                               plat_u8 command, const plat_u8 *write,
                               plat_u8 write_length, plat_u8 *read,
                               plat_u8 capacity, plat_u8 *wire_count, plat_u8 *used)
{
    SMB_LEASE *h;
    SMB_WINDOW *w;
    plat_u8 kind = 0, count = write_length, copied = 0, st = 0;
    plat_u8 staging[32];
    unsigned i;
    int r, cleanup, killed = 0;

    if (wire_count) *wire_count = 0;
    if (used) *used = 0;
    if (!wire_count || !used || wire_count == used || address > 0x7f ||
        (write ? (!write_length || write_length > 32 || read || capacity) :
         (write_length || !read || !capacity || capacity > 32)))
        return PLAT_SMB_INVALID;
    if (!PlatSmbOwner.Context()) return PLAT_SMB_NOT_READY;
    for (i = 0; i < write_length; ++i) staging[i] = write[i];

    PlatSmbOwner.Lock();
    h = find_window(token, &kind);
    r = admit(h);
    if (r != PLAT_SMB_OK) goto done;
    if (kind > PLAT_SMB_MMIO) {
        r = PLAT_SMB_DENIED;
        goto done;
    }
    r = start_check(h, kind, HST_CNT, PROTO_BLOCK | CNT_START, 1);
    if (r != PLAT_SMB_OK) goto done;
    r = registers_enabled(h, kind);
    if (r != PLAT_SMB_OK) goto done;
    if (!PlatSmbOwner.PacedReady(&h->Grant)) {
        r = PLAT_SMB_NOT_READY;
        goto done;
    }
    r = current(h);
    if (r != PLAT_SMB_OK) goto done;
    w = &h->Window[kind];
    if (w->Owned || w->Started) {
        r = PLAT_SMB_BUSY;
        goto done;
    }
    h->Active = 1;
    r = setup_block(h, kind, address, command, staging, count);
    if (r == PLAT_SMB_OK && (!PlatSmbOwner.Context() ||
        !PlatSmbOwner.PacedReady(&h->Grant))) r = PLAT_SMB_NOT_READY;
    /* The last checked accesses: the window is live and decoded. */
    if (r == PLAT_SMB_OK) r = registers_enabled(h, kind);
    if (r == PLAT_SMB_OK) r = window_read(h, kind, HST_STS, &st);
    if (r == PLAT_SMB_OK && (st & ST_BUSY)) r = PLAT_SMB_BUSY;
    if (r == PLAT_SMB_OK) r = current(h);
    if (r == PLAT_SMB_OK)
        r = start_check(h, kind, HST_CNT, PROTO_BLOCK | CNT_START, 1);
    if (r == PLAT_SMB_OK) {
        r = section(h, kind, staging, !write, &count, &killed, &st);
        if (r == PLAT_SMB_OK) {
            w->Started = 0;
            r = window_write(h, kind, HST_STS, (plat_u8)(st & ST_FLAGS));
        }
    }
    cleanup = current(h);
    if (cleanup == PLAT_SMB_OK && w->Started)
        cleanup = abort_block(h, kind, killed);
    if (cleanup == PLAT_SMB_OK && w->Owned)
        cleanup = unwind_status(h, release_i801(h, kind));
    if (cleanup == PLAT_SMB_NOT_READY ||
        (r == PLAT_SMB_OK && cleanup != PLAT_SMB_OK)) r = cleanup;
    h->Active = 0;
    if (h->Closing) r = PLAT_SMB_NOT_READY;
    if (r == PLAT_SMB_OK) {
        if (!write) {
            copied = (plat_u8)(count < capacity ? count : capacity);
            for (i = 0; i < copied; ++i) read[i] = staging[i];
        }
        *wire_count = count;
        *used = copied;
    }
done:
    if (h && !h->Active && (h->Closing || (h->Fault & SMB_RETAIN_LOST))) {
        SMB_DRAIN *drain = h->Drain;
        int status = retire_host(h);
        if (drain) {
            drain->Status = status;
            drain->Done = 1;
        }
        r = PLAT_SMB_NOT_READY;
    }
    PlatSmbOwner.Unlock();
    return r;
}
