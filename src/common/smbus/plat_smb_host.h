#ifndef PLAT_SMB_HOST_H
#define PLAT_SMB_HOST_H

#include "plat_smb_bus.h"

#define SMB_OWNER_I801 1
#define SMB_OWNER_PIIX4 2
#define SMB_OWNER_FCH 3
#define SMB_OWNER_KINDS 5

#define SMB_RETAIN_BUSY 1
#define SMB_RETAIN_IMC 2
#define SMB_RETAIN_RESTORE 4
#define SMB_RETAIN_LOST 8

/* Monotonic microseconds, 64 bits end to end so no interval can wrap. */
#if defined(_MSC_VER) || defined(__WATCOMC__)
typedef unsigned __int64 plat_smb_us;
#else
__extension__ typedef unsigned long long plat_smb_us;
#endif

typedef struct {
    plat_u32 Base;              /* Bus address or physical index selector. */
    plat_u16 Extent;            /* Logical byte span, including indexed space. */
} SMB_OWNER_RANGE;

typedef struct {
    plat_u32 Bdf, Generation, PciId;
    plat_u16 ConfigExtent;
    plat_u8 Profile, DecodeMask, ModeMask, Source;
    SMB_OWNER_RANGE Range[SMB_OWNER_KINDS]; /* Zero extent means absent. */
} SMB_OWNER_GRANT;

typedef struct {
    /* Image-wide task gate. It leaves interrupts enabled, may sleep, and
       serializes withdrawal, token lookup, mode changes and indexed pairs.
       Hook calls may not reenter the adapter while the gate is held. */
    void (*Lock)(void);
    void (*Unlock)(void);
    /* Callable before the gate and inside it. True only in enabled-interrupt
       PASSIVE_LEVEL / task / Appy / protected-mode task context as applicable. */
    int (*Context)(void);
    /* Software-only claim lookup. Verify source, BDF, enabled state, owner,
       quarantine and eligibility (including plat_smbus_allowed on VxD).
       Return public status and a fully initialized immutable grant on OK.
       ConfigExtent is the accessible config span, DecodeMask the PCI command
       decode bits, ModeMask the i801 HOSTC bits. Profile certifies PCI ID
       membership in the owner's supported controller catalog. The adapter
       copies the verified ClaimSource into Source after lookup.
       Range entries are exact pre-authorized tuples, derived by the owner.
       Index windows describe logical bytes, not physical index/data ports. */
    int (*Claim)(plat_u32, plat_u8, SMB_OWNER_GRANT *);
    /* Software-only generation/power/authority check on the original grant.
       Return OK or NOT_READY. Withdrawal and out-of-band decode/resource
       changes invalidate the generation under the same gate. */
    int (*Current)(const SMB_OWNER_GRANT *);
    /* Raw width-preserving PCI cycles. Return public status separately from
       data. Adapter checks identity, scope, extent and write bit permissions. */
    int (*PciRead)(plat_u32, plat_u16, plat_u8, plat_u32 *);
    int (*PciWrite)(plat_u32, plat_u16, plat_u8, plat_u32);
    /* Map exactly the granted kind. Success returns an opaque nonzero map.
       Failure leaves no map. Unmap retires the software map even after loss
       and may return ERR if retirement could not be verified. Never does I/O. */
    int (*Map)(const SMB_OWNER_GRANT *, plat_u8, void **);
    int (*Unmap)(void *);
    /* Ordered byte access. For indexed PM and IMC each call executes one
       indivisible index/data pair, serialized also against other users of
       that physical pair. Failed writes may have reached the device. */
    int (*Read8)(void *, plat_u16, plat_u8 *);
    int (*Write8)(void *, plat_u16, plat_u8);
    /* Monotonic microseconds from a clock of 10 us resolution or better.
       A positive delay is a bounded busy stall, callable inside the gate
       and inside the deadline section. Zero runs outside the gate and waits
       or sleeps in task context so an admitted paced caller can finish
       during HandBack. PacedReady certifies the clock (it resolves 10 us
       and is seen to advance) and attests to the owner's arbitration and
       pacing policy for that controller and current execution context. */
    plat_smb_us (*NowUs)(void);
    void (*DelayUs)(plat_u16);
    int (*PacedReady)(const SMB_OWNER_GRANT *);
    /* Deadline section for paced block service (record 0009 section 2.5).
       Enter runs inside the gate. It excludes every interrupt, DPC and
       other thread on this processor (HIGH_LEVEL with the interrupt flag
       clear on NT, the interrupt flag clear on VxD, 386 and DOS), stores
       the state to restore and returns nonzero, or returns zero with no
       change when it cannot. Until Leave the adapter calls only NowUs,
       positive DelayUs, SectionRead8 and SectionWrite8, so those must be
       callable there. The section accessors take an IO or MMIO map from
       Map and do no further checks: the adapter verified the window just
       before Enter, and the held gate excludes withdrawal. */
    int (*Enter)(plat_u32 *);
    void (*Leave)(plat_u32);
    plat_u8 (*SectionRead8)(void *, plat_u16);
    void (*SectionWrite8)(void *, plat_u16, plat_u8);
    /* Resident memory. Both calls may run inside the task gate. */
    void *(*Alloc)(plat_u32);
    void (*Free)(void *);
    /* Live software hand-back after adapter drain, verified register restore
       and unmap. Verify any remaining owner-managed state and claim unwind.
       Include owner-managed FCH selector, semaphore and routing restoration
       in this verification. Return OK, BUSY or ERR. No controller I/O or
       change to original tuple. The owner may verify those operations during
       its per-access hooks or in the live engine before calling HandBack. */
    int (*Finish)(const SMB_OWNER_GRANT *);
    /* Software-only, idempotent exclusion and pin at the original tuple.
       Persists beyond token lifetime. After forced loss only a verified
       platform reset can clear it. Called before releasing the lease state. */
    void (*Retain)(const SMB_OWNER_GRANT *, plat_u8);
    /* Optional FCH PCI identity read before a lease exists. Return status
       without retaining state. If absent, OpenHost uses PciRead. */
    int (*OpenFchPciId)(plat_u32, plat_u32 *);
} PLAT_SMB_OWNER_HOOKS;

PLAT_EXTERN_C const PLAT_SMB_OWNER_HOOKS PlatSmbOwner;

#ifdef PLAT_SMB_WDM
/* Gate held. Close all leases at this BDF and report whether they drained. */
int PlatSmbCloseOwner(plat_u32 bdf);
#endif

#endif
