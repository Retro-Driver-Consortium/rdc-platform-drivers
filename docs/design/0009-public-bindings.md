# 0009: public platform bus bindings

Status: Proposed

## Relocation

Under rdc-winhid record 0018, slice P-NT, NT input belongs to
`RDCPS2.SYS`, `RDCSMB.SYS` and `RDCHIDI.SYS`. The reduced `platnt.sys`
is a legacy I2C development provider. `RDCSMB.SYS` consumes the SMBus
claim adapter by source binding. `RDCHIDI.SYS` consumes the native v1
I2C routes and the logical route where the provider publishes it.

## 1. What this record decides

Deliver step 1b of record 0007 before the dependent S3 and S4 builds
(winhid tasks 8.33 and 8.34). Keep the installation pairing from
record 0008 with the publication in section 2.4. Step 1c keeps its independent gates for
each interim input route and each provider/client retirement. The
provider owns firmware, eligible targets and hardware grants. Winhid
owns HID wire requests, report processing and input policy (winhid 0001
section 9.3, 0012 section 6). Existing native interfaces keep their ABI.

| Public path | Step 1b delivery and source of decision |
|---|---|
| `include/plat_types.h` | C89 scalars, 0007 sections 3-4 and question 3 |
| `include/plat_i2c_bus.h` | Separate logical table and exact NT v1 alias, 0007 section 10.5 and questions 28-29, winhid 0012 section 6 |
| `include/plat_i2c_validate.c` | Public C89 definitions of the logical and flat table validators |
| `include/i2c/9x/acpi_hidi2c.h` | Standalone flat ACPI record shared by firmware and the I2C interface |
| `include/i2c/9x/acpi_ident.h` | Flat ACPI identity query structures, section 2.7 (slice L), requested by winhid record 0016 |
| `include/i2c/9x/i2cif.h` | DOS and VxD native v1 and the size-advertised suffix, 0007 sections 10.2, 10.5 and questions 28-29, 0006 section 2.2 |
| `include/i2c/nt/i2cbus.h` | NT v1 bus, including the public AML resource shape, 0007 sections 3, 10.1 and 10.4 |
| `include/i2c/nt/i2cif.h` | Named endpoint and acquisition wire format, 0007 sections 3 and 10.1 |
| `include/i2c/nt/i2copen.c` | Public client source for logical and native opens, native close and native table validation |
| `include/i2c/nt/wdmi2c.h` | Child PnP query wrapper, 0007 sections 3 and 10.4 |
| `include/plat_smb_bus.h` | PCI configuration and claim-checked source access, 0007 sections 10.3, 10.5 and questions 4 and 30, winhid 0012e E.4 D-X-24 |
| `include/plat_smb_xfer.h` | Versioned transaction and lifetime contract in section 2.6. Publish and pin it before each handover that retains a distinct provider. RDCHID at 9x Step A uses its in-image host and client. 0007 sections 8.4, 10.3, 10.5 and questions 4, 30 and 34 |

Keep DOS module/ring and VxD ID headers at their existing paths until
the relocations in record 0007 section 3. `plat_ops.h` belongs to step 3.

## 2. Header outlines

In the outlines, `CALL` stands for
`PLAT_CALL` and `NTCALL` for `PLAT_NT_CALL`. Use distinct include guards
(PLAT_TYPES_H, PLAT_I2C_BUS_H, PLAT_I2C_9X_I2CIF_H, PLAT_I2C_9X_ACPI_HIDI2C_H,
PLAT_I2C_9X_ACPI_IDENT_H,
PLAT_I2C_NT_I2CBUS_H, PLAT_I2C_NT_I2CIF_H, PLAT_I2C_NT_WDMI2C_H,
PLAT_SMB_BUS_H, PLAT_SMB_XFER_H). Enclose function declarations in C linkage for C++
consumers. Each packing push has a local pop.

### 2.1 Scalars and conventions

`plat_types.h` includes limits.h. Typedef `plat_u8` and `plat_s8` as
unsigned and signed char, `plat_u16` and `plat_s16` as unsigned and signed
short. Use unsigned/signed long for `plat_u32`/`plat_s32` if long is
32 bits, else unsigned/signed int if int is 32 bits. Check CHAR_BIT == 8
and the signed and unsigned ranges for each selection (8, 16 and 32
bits, including the signed minimum); reject other representations.
Require 32-bit int at the native ABI boundaries. Native NT names keep
the kit types (UCHAR/BOOLEAN 8, USHORT 16, ULONG 32, ULONGLONG 64;
native enums are int-sized). The common headers require neither an
internal host header nor stdint.h.
Define `PLAT_CALL` to match the native flat x86 register calling
convention for flat production images and stdcall on NT x86. Use the
native x64 calling convention and the host default in non-Windows
fixtures unless explicitly emulating a target ABI. Define
`PLAT_NT_CALL` as stdcall on NT x86 and the native convention on x64,
with explicit ABI emulation where the fixture requires it. Flat native
slots and PCI functions use CALL. Native NT C functions and bus slots
use NTCALL. DDK INTERFACE callbacks use the exact kit typedefs.
Preserve the cdecl assembler thunks. Use the production build and ABI
test entry points for the exact flags and convention spellings
(0007 section 4, 0006 sections 3-4).

### 2.2 Native NT declarations

`i2c/nt/i2cbus.h` uses ntddk.h for legacy and wdm.h for WDM
(USB_WDM), or matching ABI fixture types. Under `#pragma pack(push, 8)`:
```c
typedef struct _I2C_TARGET I2C_TARGET;
typedef struct _AML_I2C_RES {
    USHORT Addr;
    ULONG Speed;
    BOOLEAN BadSource;
    char Ctrl[65], Ctrl4[5];
} AML_I2C_RES;
typedef struct _AML_GPIO_RES {
    USHORT Pin;
    UCHAR IsInt, ActiveLow, Level, Shared;
    char Ctrl[32], Ctrl4[5];
} AML_GPIO_RES;
typedef struct _AML_CRS {
    int NI2c;
    AML_I2C_RES I2c[4];
    int NGpio;
    AML_GPIO_RES Gpio[8];
    int NMem;
    ULONG MemBase[8], MemLen[8];
} AML_CRS;
typedef struct _I2C_TARGET_INFO {
    UCHAR Address, Fast, RegisterCount;
    USHORT Registers[4];
    char Name[40];
} I2C_TARGET_INFO;
typedef enum _I2C_METHOD {
    I2C_STA=0, I2C_CRS=1, I2C_DSM=2, I2C_PS0=3, I2C_PS3=4, I2C_INI=5
} I2C_METHOD;
typedef union _I2C_METHOD_RESULT {
    ULONGLONG Sta;
    AML_CRS Crs;
    USHORT DescriptorRegister;
} I2C_METHOD_RESULT;
typedef enum _I2C_GPIO_OP {
    I2C_GPIO_INTERRUPT=0, I2C_GPIO_RESET_ASSERT=1,
    I2C_GPIO_RESET_RELEASE=2, I2C_GPIO_HAS_RESET=3
} I2C_GPIO_OP;
typedef enum _I2C_POLL_OP {
    I2C_POLL_COLLECT=0, I2C_POLL_START=1, I2C_POLL_DRAIN=2
} I2C_POLL_OP;
typedef struct _I2C_BUS {
    ULONG Size, Version;
    void (NTCALL *Reference)(void);
    void (NTCALL *Release)(void);
    int (NTCALL *Inventory)(int *, int *, BOOLEAN *);
    int (NTCALL *Open)(int Controller, int Candidate, UCHAR Address,
                      I2C_TARGET **, I2C_TARGET_INFO *);
    void (NTCALL *Close)(I2C_TARGET *);
    int (NTCALL *Write)(I2C_TARGET *, const UCHAR *, ULONG);
    int (NTCALL *Read)(I2C_TARGET *, BOOLEAN Fast, UCHAR *, ULONG);
    int (NTCALL *WriteRead)(I2C_TARGET *, BOOLEAN Fast, const UCHAR *, ULONG, UCHAR *, ULONG);
    int (NTCALL *Evaluate)(I2C_TARGET *, I2C_METHOD, I2C_METHOD_RESULT *);
    int (NTCALL *Gpio)(I2C_TARGET *, I2C_GPIO_OP, BOOLEAN *);
    int (NTCALL *Poll)(I2C_TARGET *, I2C_POLL_OP, UCHAR *, ULONG);
    int (NTCALL *State)(I2C_TARGET *);
    void (NTCALL *Attached)(I2C_TARGET *);
} I2C_BUS;
BOOLEAN NTCALL I2cBusValid(const I2C_BUS *, ULONG Returned);
```

Define I2C_BUS_VERSION=1, I2C_FALLBACK=(-1). The other native macros
are I2C_OK=0, I2C_PENDING=1, I2C_IDLE=2, I2C_DEFERRED=3,
I2C_NACK=(-20), I2C_ERR=(-21), I2C_TIMEOUT=(-22), I2C_NOT_READY=(-23),
I2C_NO_TARGET=(-24), I2C_DENIED=(-25), I2C_WAKE_FAILED=(-26).
Keep one canonical declaration of the resource shapes; the wrapper
projects private AML data into this ABI if the representations differ.

`i2c/nt/i2cif.h` includes `i2cbus.h`, `plat_i2c_bus.h` and public kit
file-object types. Publish both kernel-only internal query codes. Under
pack push 8 declare the reply and restore packing locally. The open
and close declarations apply to legacy NT.

```c
#define PLAT_I2C_NAME L"\\Device\\PlatI2c"
#define IOCTL_PLAT_I2C_QUERY \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_PLAT_I2C_LOGICAL_ACQUIRE \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define PLAT_I2C_ACQUIRE_VERSION 1
typedef struct _PLAT_I2C_ACQUIRE_REPLY {
    ULONG Size, Version;
    const PLAT_I2C_BUS *Bus;
    void (NTCALL *Drop)(const PLAT_I2C_BUS *);
} PLAT_I2C_ACQUIRE_REPLY;

BOOLEAN NTCALL NtI2cOpen(I2C_BUS *, PFILE_OBJECT *);
void NTCALL NtI2cClose(const I2C_BUS *, PFILE_OBJECT);
BOOLEAN NTCALL NtPlatI2cOpen(const PLAT_I2C_BUS **);
```

The platform ships `include/i2c/nt/i2copen.c` for client builds. It
implements both opens, NtI2cClose and I2cBusValid using only public
include/ and kit headers. Compile I2cBusValid for both legacy and WDM.
Keep the NT 3.1 IoCallDriver calling convention in the client source.
Remove the NtI2cOpen, NtI2cClose and I2cBusValid definitions from
`src/host/nt/i2cif.c` in slice J and keep provider dispatch there.
Link one i2copen.c object into each image that needs these client
functions. Declare
`NTSTATUS NTCALL NtI2cQuery(PIRP, const I2C_BUS *);` and NtPlatI2cAcquire
in the provider-only `src/host/nt/i2cif_query.h`.
Open validates returned bytes, Size, Version and slots, then holds the
file and table until every target closes. Inventory reports controller
and candidate counts and fallback permission. Its indices belong to
that binding. Preserve the NTSTATUS transport and native call results.

`i2c/nt/wdmi2c.h` includes the public WDM kit header, `i2cbus.h` and
`plat_i2c_bus.h`. Define PLAT_I2C_PNP_VERSION=1. Declare
`static const GUID PlatI2cInterfaceId = {0xade4dd26, 0xbec8, 0x48a5,
{0x9e, 0xdc, 0x8c, 0x42, 0x37, 0xbc, 0xf0, 0x31}};`.
Under pack push 8, typedef struct _PLAT_I2C_INTERFACE as
PLAT_I2C_INTERFACE with fields `INTERFACE Header; int Controller,
Candidate; I2C_BUS Bus;`. The kit Header has USHORT Size, Version; PVOID Context;
PINTERFACE_REFERENCE InterfaceReference; PINTERFACE_DEREFERENCE
InterfaceDereference (both void callbacks take PVOID). Query the child
PDO for this wrapper, validate GUID/requestor mode/size/version and
parent readiness, and bind only its controller/candidate, with no
fallback. Retain references through target drain at PASSIVE_LEVEL.
Orderly removal is child-first. Forced loss closes admission and
allows unmap after admitted calls drain. Late State observes revocation,
Attached performs no I/O, and late Close/Release retire software
references (0007 sections 10.1, 10.4).

The same public header declares a separate logical query under pack
push 8, restoring packing after the wrapper:

```c
#define PLAT_I2C_LOGICAL_PNP_VERSION 1
static const GUID PlatI2cLogicalInterfaceId = {0x343fb2fe, 0x9851, 0x471e,
    {0x90, 0xe8, 0x98, 0x07, 0x8a, 0x0e, 0xf5, 0x58}};
typedef struct _PLAT_I2C_LOGICAL_INTERFACE {
    INTERFACE Header;
    const PLAT_I2C_BUS *Bus;
} PLAT_I2C_LOGICAL_INTERFACE;
```

### 2.3 Logical I2C declarations

`plat_i2c_bus.h` includes `plat_types.h`. With PLAT_I2C_NATIVE_NT
defined before inclusion, include `i2c/nt/i2cbus.h` and declare
`typedef I2C_BUS PLAT_I2C_BUS_NT_V1;`. Otherwise the header has no
kit dependency. Use PLAT_I2C_BUS_VERSION=1 and define these constants as macros.
Selectors use fixed-width parameters.

| Prefix | Names and values |
|---|---|
| PLAT_I2C_ | OK 0, PENDING 1, IDLE 2, DEFERRED 3, NACK -20, ERR -21, TIMEOUT -22, NOT_READY -23, NO_TARGET -24, DENIED -25, WAKE_FAILED -26, UNSUPPORTED -27 |
| PLAT_I2C_METHOD_ | STA 0, PS0 1, PS3 2, INI 3 |
| PLAT_I2C_GPIO_ | INTERRUPT 0, RESET_ASSERT 1, RESET_RELEASE 2, HAS_RESET 3 |
| PLAT_I2C_POLL_ | COLLECT 0, START 1, DRAIN 2 |
| PLAT_I2C_SPEED_ | STANDARD 0 (100 kHz), FAST 1 (400 kHz) |
| PLAT_I2C_PROVENANCE_ | FIRMWARE 0, PROBED 1 |
| PLAT_I2C_CAP_ | STA 0x01, PS0 0x02, PS3 0x04, INI 0x08, INTERRUPT 0x10, RESET 0x20 |

All negative macros use parentheses. Under pack push 4, declare:
```c
typedef plat_u32 PLAT_I2C_TARGET;            /* zero invalid */
typedef struct _PLAT_I2C_CANDIDATE {
    plat_u32 Id, Owner, Generation;
    plat_u8 Address, Speed, Provenance, RegisterCount;
    plat_u16 Registers[4];
} PLAT_I2C_CANDIDATE;
typedef struct _PLAT_I2C_TARGET_INFO {
    plat_u8 Address, Speed, RegisterCount, Capabilities;
    plat_u16 Registers[4];
} PLAT_I2C_TARGET_INFO;
typedef struct _PLAT_I2C_BUS PLAT_I2C_BUS;
struct _PLAT_I2C_BUS {
    plat_u32 Size, Version;
    void (CALL *Reference)(const PLAT_I2C_BUS *);
    void (CALL *Release)(const PLAT_I2C_BUS *);
    int (CALL *Inventory)(const PLAT_I2C_BUS *, plat_u16 Index,
                          PLAT_I2C_CANDIDATE *, plat_u16 *Total,
                          plat_u8 *Complete, plat_u8 *Fallback);
    int (CALL *Open)(const PLAT_I2C_BUS *, plat_u32 Id, PLAT_I2C_TARGET *,
                     PLAT_I2C_TARGET_INFO *);
    void (CALL *Close)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET);
    int (CALL *Write)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET, const plat_u8 *,
                      plat_u16, plat_u8 *NoBytes);
    int (CALL *Read)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET, plat_u8 *, plat_u16,
                     plat_u16 *Used, plat_u8 *NoBytes);
    int (CALL *WriteRead)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET, const plat_u8 *,
                          plat_u16, plat_u8 *, plat_u16, plat_u16 *Used, plat_u8 *NoBytes);
    int (CALL *Evaluate)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET, plat_u8 Method, plat_u32 *Sta);
    int (CALL *Gpio)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET, plat_u8 Op, plat_u8 *Value);
    int (CALL *Poll)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET, plat_u8 Op, plat_u8 *,
                     plat_u16, plat_u16 *Used, plat_u8 *NoBytes);
    int (CALL *State)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET);
    void (CALL *Attached)(const PLAT_I2C_BUS *, PLAT_I2C_TARGET);
};
int CALL PlatI2cBusValid(const PLAT_I2C_BUS *, plat_u32 Returned);
```

The table pointer identifies a provider-issued binding with one
immutable inventory snapshot. Acquire the provider pin before
publication and keep it through final release, target close and drain.
Use PlatI2cBusValid (section 2.4) before calling table slots. V1 logical
tables supply all slots. Operations and target metadata report feature
availability.

On legacy NT, NtPlatI2cAcquire in src/host/nt/i2cif.c publishes the
limited table described below. It takes the transport's referenced
endpoint context and returns one owned const PLAT_I2C_BUS * on success.
NtPlatI2cOpen clears its output, opens the named endpoint at PASSIVE_LEVEL
and sends IOCTL_PLAT_I2C_LOGICAL_ACQUIRE as a buffered internal
device-control request. The kernel-only dispatch in ntmain.c routes the
request to the image's control handler. Carry the open file in
the request stack and verify endpoint identity, kernel mode, request
kind, reply buffer and provider readiness. The provider references
that file and pins the image before returning the complete version 1
reply with Size set to sizeof the reply and the matching byte count.
Failure returns zero bytes and transfers no reference. Check the
exact version 1 byte count before reading any reply field. On success,
validate Size, Version, Bus, Drop and the table while the lookup file
reference is held. Use the nonnull Drop thunk from the complete reply
to unwind a failed check without calling a table slot. Then drop the
lookup file reference. Success transfers the acquisition through table
Release. A successful v1 provider must always supply Drop, including
when its table subsequently fails validation.

For WDM, dispatch PlatI2cLogicalInterfaceId in wdmi2c.c using the
existing child PnP path and PLAT_I2C_LOGICAL_INTERFACE. Query the I2C
child PDO at PASSIVE_LEVEL. Validate kernel mode, GUID, buffer size,
version and child/parent readiness under the PnP gate. Fill Header.Size
with sizeof the wrapper and Header.Version with
PLAT_I2C_LOGICAL_PNP_VERSION. Use the binding as Header.Context. Scope acquisition to the
child's controller and candidate. The binding holds the child, parent
and provider references. The query returns one reference via the
wrapper. Kit callbacks hold or drop that binding reference using
Header.Context. The client validates the wrapper and table before use
and stores the query reference in one client ownership field. Successful
validation selects table Release. Failure unwinds via InterfaceDereference.
Both cleanup paths take and clear the same ownership field under the
client lifetime gate before calling the selected release entry. An empty
field makes later cleanup inert. Each explicit Reference acquires a
separate reference. Both transports unwind on failure and preserve the
native v1 transports and tables.

For the full NT engine, construct the snapshot under the provider discovery and lifetime
gate using private controller/candidate records, eligibility and
completeness evidence, resource and descriptor facts, and any
authorized revalidated fallback cache. Native Inventory counts can
guide discovery. Do not open targets to enumerate them. Give the
adapter private per-target method capabilities and typed evaluator
outcomes before native optional-method projection, and transfer/poll
outcomes with revocation, issue certainty and valid byte count captured
under the controller gate while the request is still admitted. Share
the existing discovery, grant, evaluator and transfer engines. Close
admission on stop, suspend or loss, drain admitted work before unmap,
and retain the software binding until the last reference and target
are retired. Flat acquisition uses logical_acquire and the same owner,
snapshot and target engine as the other suffix calls in section 2.4.

Inventory gives one copied candidate per index. Total, Complete and
Fallback are fixed for the snapshot, including empty and end responses
(NO_TARGET with a zero record). When the snapshot is invalidated,
Inventory returns NOT_READY with all outputs zero, including at end.
On invalidation the caller discards its partial enumeration, releases
this binding, acquires a new one and enumerates from index zero. Open
rejects an invalidated binding or unknown Id before preparation.
Candidate tokens are scoped to the binding, nonzero and never reused
during it. Counts must fit plat_u16. Report ERR with incomplete
inventory and no entries on overflow.

Candidate IDs represent eligible address/controller pairs,
including any cached ACK-positive fallback. Fallback is informational
and confers no rights to probe. WDM restricts inventory to the queried
child and disables fallback. The flat provider builds its logical
snapshot using the suffix inventory engine under the same owner gate.
Keep each record with its live binding. Apply 0007 section 7.2 and
question 32 for exclusive pre-client probing, completeness and cache
revalidation without probing bound targets. Owner is an opaque
provider ID. Copy _CRS/_DSM-derived address, speed and register hints.
Unused register words are zero.

Open clears outputs on failure and returns a target bound to address,
speed, generation and grant on success. Logical and suffix targets use
one provider-lifetime allocator of nonzero tokens with no reuse. Open
returns ERR with cleared outputs on exhaustion, before preparing any
hardware. Resolve each token in its issuing binding or registered
suffix client before hardware admission. Closed or foreign tokens
return NOT_READY on status-bearing calls, including Poll. Void Close
and Attached are inert for those tokens. The client serializes calls
on a target and normally closes it before releasing the table. Each
open target also retains the binding object. If the snapshot retires
first, the table pointer remains valid for operations on those targets
and for Close until the last target retires. Inventory and Open fail
on the retired snapshot. Reacquire on loss. Use the opened speed for
every transfer. The winhid hook checks its speed argument against it. On failure discard partial output and
clear Used; on OK Used is the read count, including short success.
Winhid projects short success to SHORT and inventory end to END.
Buffers must cover the supplied lengths and may be null for zero
length. Write/Read require a nonempty span; WriteRead requires both
spans and uses one repeated-start request. Invalid requests return
ERR before I/O. Winhid 0012f supplies the hook signatures and status
projection, including its NOT_READY (-8).

Evaluate admits only _STA, _PS0, _PS3 and _INI (0007 question 33).
Sta is required for _STA, cleared on failure and holds the defined
low status bits on success; other methods take NULL. Unsupported or
absent methods and raw targets give UNSUPPORTED, policy refusal gives
DENIED, ordinary evaluation failure gives ERR, and a failed wake
gives WAKE_FAILED. WDM _INI gives DENIED without evaluation on live raw
and AML-backed targets. Preserve native optional-power success on
eligible raw targets and absent or ordinarily failed methods, native
_STA NO_TARGET for absence or ordinary failure, and native WDM _INI
NO_TARGET without execution. Native v1 results alone cannot recover
the richer logical distinctions. Gpio returns the asserted level for
INTERRUPT and presence for HAS_RESET through Value (initialized to
zero); reset writes take NULL. A missing line or reset gives NO_TARGET.

Poll START can write inline and leaves no pending read on OK; PENDING
keeps target/length only. COLLECT takes a fresh buffer; no pending
work, wrong target or length mismatch gives IDLE without consuming
another target's work. Live DRAIN discards and returns IDLE, with
NULL and length zero. Retired Poll returns NOT_READY. Close drains
under live authority; after forced loss it cancels and retires in
software. State reports admission separately from byte issue.
Attached marks successful binding while live and is inert after loss.

#### Legacy NT logical table (limited)

On NT 3.1-4.0, platnt.sys and legacy plati2c.sys publish the version 1
logical table through kernel-only buffered internal IOCTL 0x802 at
PASSIVE_LEVEL. Both use the named I2C endpoint and are alternative
providers. The legacy 0x801 query keeps its existing dispatch and reply.

Inventory and the candidate Id support the identity query in 2.8.
Each binding sees one immutable snapshot with fixed Total, Complete
and Fallback, including at END. Ids are nonzero and never reused within
the binding. Counts fit u16. Overflow gives ERR, Complete 0 and zero
entries. Discovery marks Complete 0 when it loses a candidate, including
an overlong ResourceSource, a fifth route, a full array, an unresolvable
controller or an AML evaluation failure that hides a candidate. An
incomplete ACPI table list also clears Complete. Fallback is always 0, meaning no fallback offered. It confers no probing rights.

Suspend, stop and rediscovery generation changes invalidate the snapshot.
A fixed registry of 16 live bindings compares a supplied Bus pointer
against issued pointers before any dereference. Each binding owns one
endpoint file reference. The legacy image has no unload path and remains
resident. Reference adds a binding reference, and Release and Drop each
remove one. The last release removes the registry entry, frees the binding
and drops its file reference. A caller holds a reference throughout each
call. Invalidation leaves live bindings registered for cleanup. The Bus
pointer ceases to identify the binding after its final release.

All slots are nonnull, so PlatI2cBusValid accepts the table.

| Slot | Result |
|---|---|
| Reference | Adds a reference to a registered binding. |
| Release | Releases a reference to a registered binding. |
| Inventory | OK with one copied candidate, NO_TARGET at END with a zero record, ERR on overflow, or NOT_READY with all outputs zero after invalidation or for an unregistered Bus. |
| Open | UNSUPPORTED (-27), with Target and Info cleared. |
| Close | Inert. |
| Write | UNSUPPORTED, with NoBytes cleared. |
| Read | UNSUPPORTED, with Used and NoBytes cleared. |
| WriteRead | UNSUPPORTED, with Used and NoBytes cleared. |
| Evaluate | UNSUPPORTED, with Sta cleared when supplied. |
| Gpio | UNSUPPORTED, with Value cleared. |
| Poll | UNSUPPORTED, with Used and NoBytes cleared. |
| State | NOT_READY, since no target can be opened. |
| Attached | Inert. |

A full NT logical engine requires all three of the following.

- Discovery must account for dropped candidates and provide a revalidated
  ACK-positive fallback cache.
- Snapshots must carry generation and invalidation through suspend and
  recovery, with registry validation of stale and foreign pointers and
  target-held binding references through close and drain.
- Native Evaluate, transfer and poll must expose typed evaluator outcomes
  and issue certainty, revocation and valid byte counts under admission.

### 2.4 Flat native prefix and appended target calls

`i2c/9x/acpi_hidi2c.h` includes only `plat_types.h` and owns the
unchanged flat ACPI shape under pack push 4. Both the interface and
src/common/winusb9x/acpi.h include this shape header directly.

```c
struct acpi_hidi2c {
    char seg[5], hid[9];
    plat_u16 addr[4];
    plat_u32 naddr, speed;               /* speed in Hz */
    char bus[32];
    plat_u16 descreg, gpin;              /* descreg 0xffff if unknown */
    char gctl[32];
    struct { plat_u16 addr; char path[32]; } resource[4];
    plat_u8 nresource, incomplete, gflags;
};
```

`i2c/9x/i2cif.h` also includes `plat_i2c_bus.h`. Use the exact legacy
names with matching production types. Under pack push 4:
```c
struct i2c_client {
    void (CALL *attach)(plat_u32 owner);
    void (CALL *detach)(plat_u32 owner, int hw);
    void (CALL *suspend)(plat_u32 owner);
    void (CALL *resume)(plat_u32 owner);
    void (CALL *shutdown)(void);
};
struct i2c_inventory_entry {
    struct acpi_hidi2c device;
    plat_u32 owner;
    int probed;
};
typedef plat_u32 i2c_handle;             /* zero invalid */
struct i2c_bus_if {
    plat_u32 size, version;
    int (CALL *addref)(plat_u32, const struct i2c_client *);
    void (CALL *release)(plat_u32, const struct i2c_client *);
    void (CALL *inventory)(struct i2c_inventory_entry *, int max, plat_u32 owner,
                           int *total, int *complete);
    i2c_handle (CALL *open_bus)(const char *path, plat_u32 pci_bdf);
    int (CALL *xfer)(i2c_handle, int addr, const plat_u8 *, int, plat_u8 *, int);
    int (CALL *gpio_get)(const char *path, plat_u16 pin);
    int (CALL *gpio_set)(const char *path, plat_u16 pin, int val);
    int (CALL *register_client)(const struct i2c_client *);
    void (CALL *unregister_client)(const struct i2c_client *);
};
#define PLAT_I2C_FLAT_ACQUIRE_VERSION 1
typedef struct _PLAT_I2C_FLAT_ACQUIRE_REPLY {
    plat_u32 Size, Version;
    const PLAT_I2C_BUS *Bus;
    void (CALL *Drop)(const PLAT_I2C_BUS *);
} PLAT_I2C_FLAT_ACQUIRE_REPLY;
struct i2c_bus_if_v2 {
    struct i2c_bus_if v1;
    int (CALL *target_inventory)(const struct i2c_client *, plat_u32 *Snapshot,
                                plat_u16 Index, struct i2c_inventory_entry *,
                                plat_u32 *Evidence, plat_u16 *Total,
                                plat_u8 *Complete, plat_u8 *Fallback);
    int (CALL *target_open)(const struct i2c_client *, i2c_handle,
                           const struct i2c_inventory_entry *, plat_u32 Evidence,
                           plat_u8 Address,
                           plat_u8 Speed, PLAT_I2C_TARGET *, PLAT_I2C_TARGET_INFO *);
    void (CALL *target_close)(const struct i2c_client *, PLAT_I2C_TARGET);
    int (CALL *target_xfer)(const struct i2c_client *, PLAT_I2C_TARGET, const plat_u8 *, plat_u16,
                           plat_u8 *, plat_u16, plat_u16 *Used, plat_u8 *NoBytes);
    int (CALL *target_gpio)(const struct i2c_client *, PLAT_I2C_TARGET, plat_u8 Op, plat_u8 *Value);
    int (CALL *target_evaluate)(const struct i2c_client *, PLAT_I2C_TARGET, plat_u8 Method, plat_u32 *Sta);
    int (CALL *target_poll)(const struct i2c_client *, PLAT_I2C_TARGET, plat_u8 Op, plat_u8 *, plat_u16,
                           plat_u16 *Used, plat_u8 *NoBytes);
    int (CALL *target_state)(const struct i2c_client *, PLAT_I2C_TARGET);
    void (CALL *target_attached)(const struct i2c_client *, PLAT_I2C_TARGET);
    int (CALL *logical_acquire)(const struct i2c_client *,
                                PLAT_I2C_FLAT_ACQUIRE_REPLY *);
};
int CALL i2c_bus_if_v2_valid(const struct i2c_bus_if *, int need_v2);
```

Define I2C_IF_VERSION=1, I2C_IF_NOT_READY=(-2), I2C_XFER_BUSY=(-3),
I2C_XFER_TIMEOUT_MS=20, I2C_IF_DRAIN_MS=(5 + I2C_XFER_TIMEOUT_MS + 55 + 5),
I2C_OWN_NONE=0x10000UL, I2C_OWN_UNKNOWN=0x10001UL, I2C_OWN_ALL=0x10002UL
and I2C_IF_IMAGE=I2C_OWN_ALL. The public timeout and drain macros
retain their v1 values and meaning. Flat DesignWare target transfers
use a private command and completion budget in milliseconds:
max(20, 5 + ceil((write length + read length + 2) * byte_us / 1000)).
Allow 100 us per byte at 100 kHz and 25 us at 400 kHz (ten wire
bits per byte), two address bytes and 5 ms of margin. A budget
above 1000 ms returns ERR before admission or register access.
The maximum combined write and read length is 9,948 bytes at
100 kHz and 39,798 bytes at 400 kHz.
The budget starts after controller setup. Elapsed time equal to
the budget expires it, and a separate bounded poll count covers a
stalled clock. The provider allows up to 1065 ms for drains covering
admitted target work (5 + 1000 + 55 + 5).
gflags bit 0 is edge and bits 1-2
encode polarity (1 low). Keep the validator declarations in their
public headers. Define PlatI2cBusValid and i2c_bus_if_v2_valid in
`include/plat_i2c_validate.c`, built from public headers in C89.
Link one object per image that uses either validator. Keep the shared
version and extent predicate private to that source. Validate a nonnull
fixed header before reading its fields. Require Version 1, an extent
through the last required slot and nonnull required pointers. For the logical table require Size <= Returned.
For the flat table, use the advertised Size after caller mapping
checks. With need_v2 zero validate exactly the v1 requirements.
With need_v2 nonzero require all ten suffix pointers through
logical_acquire before casting the prefix to the enclosing v2 object.
For pointer-based logical acquisition use the provider's verified
readable table extent as Returned. On PLAT.386 verify the logical
fixed header and full advertised extent before reading any slots.
On same-image DOS and pinned kernel/VxD transports the issuer
provides a resident object for the advertised extent. Apply
transport-specific mapping and callability checks before calling slots. Keep internal hooks in
`src/i2c/i2chid/i2cif_private.h`.

Keep task-context callback replay and reference bookkeeping from 0006
section 2.2. Pin the image before registration and through target close.
The platform implements logical_acquire once in
src/i2c/i2chid/i2cif.c, shared by PLAT.VXD, PLAT.386 and the DOS core.
The caller provides a writable reply of exactly the v1 size. The slot
returns ERR for a null reply or unavailable snapshot and NOT_READY
for an unregistered or unpinned client. Failure clears a supplied
reply and transfers no reference. Success returns
PLAT_I2C_OK and fills the reply with Size set to sizeof the reply,
Version set to PLAT_I2C_FLAT_ACQUIRE_VERSION and valid Bus and Drop
pointers. It takes its own image and client software references. The
reply has the same four fields as the legacy NT acquisition reply,
using flat types, packing and calling convention. The snapshot cookie
identifies the snapshot for inventory and evidence.

Keep the registration's native image reference through validation and
cleanup. Before using any table slot, check reply Size and Version,
verify Drop is nonnull and in the provider's callable range using the
same checks as for the suffix slots, and validate Bus, its advertised
extent and its slots. A successful provider must always supply a
callable Drop even when the returned table fails validation. Use the
verified reply Drop(Bus) on rejection, including for an out-of-range
Release. Each live acquisition has a distinct Bus address. Drop
uses that address as the binding identity without reading table
fields. Under the provider's client gate it retires the binding's
snapshot and drops its acquisition, client and image references. Cleanup remains callable after unregister
or generation invalidation while the binding reference is held. For a
validated table, use Release. The client selects one cleanup path for
each acquisition and serializes that decision. The table uses the
target_* engine for inventory, evidence and target calls.

Unregister closes admission and retires all snapshots for that client,
then drains callbacks. Keep binding cleanup and the pin live until
outstanding references and targets retire. Prevent re-registration of
the same client pointer until that registration's targets and bindings
retire. This preserves the identity needed by late Close.

Allow up to four live snapshots per registered client, counting
logical acquisitions and direct suffix inventory together. A zero
Snapshot at index zero requests a new immutable snapshot and returns
its nonzero cookie, even for an empty inventory. A fifth snapshot
returns ERR with cleared outputs from target_inventory or
logical_acquire. Subsequent inventory requests carry the cookie.
Separately, allow up to four outstanding logical acquisitions per
registered client. An acquisition counts from a successful
logical_acquire until its Drop or final Release, even after its
snapshot retires, and a fifth returns ERR with a cleared reply. This
bounds outstanding acquisitions at 32. A released binding whose
targets are still open stays allocated until they close, which the
32 target slots bound at 32 more.
Use the logical inventory status and output rules for end, overflow
and invalidation. Clear the cookie on failure other than
end. A direct suffix consumer can retire its snapshot by calling
target_inventory with the cookie, index zero and all five output
pointers after Index NULL (entry, evidence, total, complete, fallback).
Return OK and clear the cookie for a live snapshot owned by that
client, or NOT_READY and clear it for a retired or foreign cookie.
All enumeration calls require those five output pointers. Final
logical Release retires its own snapshot. Each retirement invalidates
only the associated logical binding's Inventory and Open. Targets
already opened retain their own owner reference, address reservation
and generation and remain usable while that grant and client are live.

Each successful entry supplies nonzero evidence scoped to the
client, snapshot and record. Allocate cookies and evidence without
reuse for the provider image lifetime. Return ERR with cleared
outputs on exhaustion. Retire snapshots on explicit retirement,
unregister or generation invalidation and retain storage until
admitted operations finish.

Suffix Open requires the registered client, its image pin, a live
native bus token, the copied record and its issued evidence. Under the
owner gate resolve evidence in the matching live snapshot and check
the owner's generation. Check the copied fields and the selected
bus, resource, address and speed against that provider record before
preparing hardware. Invalidate affected evidence on suspend, detach
or loss before new generation opens. A logical binding carries its
snapshot cookie and evidence through Open. Logical targets are scoped
to their issuing logical binding. Direct suffix targets are scoped to
their registered client, including across multiple snapshots. A
byte-identical v1 copy alone cannot establish freshness. V1 inventory records and native bus handles keep
their existing formats and lifetime.

Select only eligible 7-bit addresses and speeds within the resource limit.
Retain a separate target-owned owner reference and any required
address reservation, released on Close after drain. Match grants to
the chosen resource even when a firmware record has alternatives.
V1 total may exceed capacity independently of Complete. V1 probe,
transfer, path GPIO and callback results keep their native meanings.
A NULL detach prevents the affected orderly remove while owned.

| Discovery (0006 sections 3-4, 0007 section 10.5) | Return and validation |
|---|---|
| PLAT.VXD (device 6D41h) PLAT_GET_BUS_INTERFACE (service 1) | EAX points at the provider's prefix or is zero before image readiness. Service preserves the other registers and flags. |
| PLAT.386 PLAT_API_GET_BUS_TABLE (AX=0020h after entry lookup, system VM) | EAX=0, EDX=provider linear pointer and ECX=PLAT_QUERY_SIG (50434452h) on success. EAX=FFFFh and EDX=0 on failure. Slot calls require protected mode. |
| DOS .MOD PLAT_SVC_BUS_IF (7) | The loader resolves the import word to a nonzero provider flat pointer. If the service lookup yields zero, the loader refuses the module before image copy or initialization. This is a data import into the same protected-mode core. Resident pointer events use the ring. |

All three advertise the provider size in the first DWORD (44, 84 or,
with slice L, 92 bytes in production; section 2.7). Check PLAT_CAP_VALID and PLAT_CAP_BUS where a
flat capability word exists, and require PLAT_CAP_I2C_SUFFIX for a
suffix consumer. Use i2c_bus_if_v2_valid after the discovery checks.
Acquire logically through the validated logical_acquire slot after
pinning and registering the native client. Verify the reply and its
Drop and validate the returned logical table before use.

For PLAT.386 validate EAX and ECX first, then prove the entire fixed
header at EDX is mapped before reading Size or Version. Reject
address-range wraparound and require the full advertised extent to be
mapped. For a Windows 3.x VxD client the callable range is PLAT.386's
mapped locked code object identified from its DDB. Check each required
pointer is nonzero and inside that object, including the selected
suffix slots. Apply the same range check to the reply Drop and logical
table slots. Take `addref(I2C_IF_IMAGE, client)` before retaining the pointer
(0006 section 3).

#### Image advertisement and pairing

Define PLAT_CAP_I2C_SUFFIX as 0x00000020UL in
src/common/winusb9x/winapi.h and the matching assembly equate in
src/host/9x/inc/platid.inc. Set it only with the complete 84-byte
v2 table, alone or as the first 84 bytes of the 92-byte object of
section 2.7, and its versioned logical acquisition reply. Publish the
exact version and capability in the candidate manifest and use the
binding checks in record 0008 section 5.1.

| First advertising image | File or package version | Advertisement |
|---|---|---|
| PLAT.VXD, 9x Step A | 0.2.1.0, from 0.2.0.0 | 80000032h. Suffix-bearing Step B is 0.3.1.0, from 0.3.0.0, and advertises 80000022h. |
| PLAT.386, enhanced mode | 0.1.1.0, from 0.1.0.0 | 80000033h while INPUT and INTREE_I2C remain set. |
| PLATDRV.SYS and PLATCORE.BIN | Matched manifest pair 0.1.0.0 | Raw files use manifest identity and hashes. The resident DOS control block reports 8000003Fh while the baseline input routes remain. The loader reports the bit only for a matched core publishing the suffix. The core header carries an optional capability field after the pairing word, guarded by its own signature as the module-loader entry is; the loader sets PLAT_CAP_I2C_SUFFIX in the DOS word only when that field is present and has the bit. A prefix-only core with the same pairing word still loads, with the bit clear. |
| platnt.sys (legacy I2C development provider) and legacy plati2c.sys | 0.2.0.0, from 0.1.0.0 | Named endpoint with the logical acquisition IOCTL and v1 reply. Keep platnt.sys outside the release per 0008. |
| WDM plati2c.sys, x86 and x64 | 0.2.0.0 for the logical query, from 0.1.0.0 | Native v1 query on the I2C child PDO. The logical query requires the full engine in section 2.3. |

Use the existing per-image version input to the common platnt.rc.
The legacy platrel.sys remains at 0.1.0.0. Setup identifies I2C
capability from the actual provider row. Keep the 0006 and 0008
ownership and version floors. Require both the applicable
suffix-bearing file version and the capability word under record 0008.
A version match alone cannot establish suffix availability. PLAT.VXD service 0 and
VxD PM function 0 report the owning VxD word. A DOS-resident control block reports the DOS word.
Runtime discovery still checks size, version and required slots.

### 2.5 SMBus source access

`plat_smb_bus.h` includes `plat_types.h`. Define PLAT_SMB_BUS_VERSION
as 1 for the source contract, including the paced operation. Under pack push 4,
publish `struct pcidev` with plat_u8 bus, dev, fn, irq; plat_u16
vendor, device; plat_u8 cls, sub, prog, rev; plat_u32 bar[6], in
that order. Define PCI_BDF(p) as
`(((plat_u32)(p)->bus << 8) | ((p)->dev << 3) | (p)->fn)`.
Publish the exact staging primitives (0012e E.4 D-X-24). Include
pci_rd16 for the enhanced-mode decode check in rdch386host.c.
They retain native returns and preconditions and are used only inside
the scoped host adapter. NT declarations are enabled with
PLAT_SMB_NATIVE_NT (using the public kernel types).
```c
int CALL pci_fill(struct pcidev *, int bus, int dev, int fn);
plat_u32 CALL pci_rd32(int bus, int dev, int fn, int off);
plat_u16 CALL pci_rd16(int bus, int dev, int fn, int off);
plat_u8 CALL pci_rd8(int bus, int dev, int fn, int off);
#ifdef PLAT_SMB_RAW_STAGING
void CALL pci_enable(struct pcidev *, int mem, int io, int master);
void CALL pci_wr8(int bus, int dev, int fn, int off, plat_u8 value);
#endif
#ifdef PLAT_SMB_NATIVE_NT
ULONG NTCALL OsPciRead(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off, int Size);
#ifdef PLAT_SMB_RAW_STAGING
void NTCALL OsPciWrite(UCHAR Bus, UCHAR Dev, UCHAR Fn, ULONG Off, ULONG Val, int Size);
#endif
#endif
```

`plat_smb_bus.h` owns pcidev, PCI_BDF and the four unconditional
flat PCI declarations. Have `src/common/winusb9x/core.h` include it
and remove all six moved declarations. Declare pci_wr8 and pci_enable
with the same signatures in the private `src/common/winusb9x/pciraw.h`,
which includes plat_smb_bus.h. Include pciraw.h explicitly in pci.c,
src/i2c/i2chid/gpio.c and dwi2c.c, the legacy smbtp.c and affected
fixtures. Within the source binding only the scoped host adapter
includes pciraw.h on flat builds or opts into PLAT_SMB_RAW_STAGING
for the NT write declaration. Public staging clients still need the
explicit opt-in for either write API. Check both sets of declarations
together for signature equality. Keep other private PCI declarations
in core.h. In production verify u8/u16/u32 are exactly
the unsigned char/short/long types chosen by plat_u8/u16/u32. Compile
the definitions against the canonical prototypes with the native CALL
convention and preserve the existing symbols. In mixed LP64 fixtures
use plat_u32 explicitly for the moved PCI boundary, including stub
returns and BAR fields. Convert legacy host u32 values at their use
sites with range checks where narrowing is possible. Keep host
pointer-sized storage independent. Compile every object sharing the
PCI boundary against the same declaration.

Link the checked 0012f resource/configuration access in the grant-owning
image. Keep raw addresses private. Reuse the VxD plat_smbus_allowed
check as one input to claim validation. `PLAT_SMB_HOST` and `PLAT_SMB_WINDOW` are
plat_u32 typedefs, zero invalid. Window kind macros PLAT_SMB_IO=0,
PLAT_SMB_MMIO=1, PLAT_SMB_PM_INDEXED=2, PLAT_SMB_PM_MMIO=3,
PLAT_SMB_IMC=4. Define PLAT_SMB_OK=0, PLAT_SMB_BUSY=(-30),
PLAT_SMB_ERR=(-32), PLAT_SMB_TIMEOUT=(-33), PLAT_SMB_NOT_READY=(-23),
PLAT_SMB_NO_TARGET=(-24), PLAT_SMB_DENIED=(-25),
PLAT_SMB_UNSUPPORTED=(-27), PLAT_SMB_INVALID=(-35),
PLAT_SMB_NO_MEMORY=(-36). All lengths and offsets are in bytes,
PCI widths are 1, 2 or 4, and BDF is the PCI_BDF encoding for segment 0.
Define PLAT_SMB_CLAIM_CONFIGMGR=1, PLAT_SMB_CLAIM_LEGACY=2 and
PLAT_SMB_CLAIM_WDM_TRANSLATED=3. Define PLAT_SMB_NACK=(-31) and
PLAT_SMB_PROTO=(-34) for paced wire errors.
```c
int CALL PlatSmbOpenHost(plat_u32 bdf, plat_u8 ClaimSource, PLAT_SMB_HOST *);
int CALL PlatSmbHandBack(PLAT_SMB_HOST);
int CALL PlatSmbPacedBlock(PLAT_SMB_WINDOW, plat_u8 Address, plat_u8 Command,
                          const plat_u8 *Write, plat_u8 WriteLength,
                          plat_u8 *Read, plat_u8 ReadCapacity,
                          plat_u8 *WireCount, plat_u8 *Used);
int CALL PlatSmbEnumerate(PLAT_SMB_HOST, plat_u16 index, plat_u32 *bdf);
int CALL PlatSmbProbeI801(PLAT_SMB_HOST, plat_u32 bdf, plat_u32 *base, plat_u8 *may_change_mode);
int CALL PlatSmbPciRead(PLAT_SMB_HOST, plat_u32 bdf, plat_u16 off, plat_u8 width, plat_u32 *value);
int CALL PlatSmbPciWrite(PLAT_SMB_HOST, plat_u32 bdf, plat_u16 off, plat_u8 width, plat_u32 value);
int CALL PlatSmbClaimWindow(PLAT_SMB_HOST, plat_u32 bdf, plat_u8 kind,
                           plat_u32 base, plat_u16 extent, PLAT_SMB_WINDOW *);
int CALL PlatSmbClaimPm(PLAT_SMB_HOST, plat_u32 bdf, plat_u8 kind, PLAT_SMB_WINDOW *);
int CALL PlatSmbClaimImc(PLAT_SMB_HOST, plat_u32 bdf, PLAT_SMB_WINDOW *);
int CALL PlatSmbRead8(PLAT_SMB_WINDOW, plat_u16 off, plat_u8 *value);
int CALL PlatSmbWrite8(PLAT_SMB_WINDOW, plat_u16 off, plat_u8 value);
int CALL PlatSmbPmRead8(PLAT_SMB_WINDOW, plat_u8 index, plat_u8 *value);
int CALL PlatSmbPmWrite8(PLAT_SMB_WINDOW, plat_u8 index, plat_u8 value);
int CALL PlatSmbImcRead8(PLAT_SMB_WINDOW, plat_u8 index, plat_u8 *value);
int CALL PlatSmbImcWrite8(PLAT_SMB_WINDOW, plat_u8 index, plat_u8 value);
int CALL PlatSmbRestorePciDecode(PLAT_SMB_HOST, plat_u32 bdf);
int CALL PlatSmbReleaseWindow(PLAT_SMB_WINDOW);
```

Platform claim code issues and takes back the token in the grant-owning
image. ClaimSource selects a claim already verified there. It confers
no authority by itself. Only the in-image scoped host adapter may call
OpenHost and HandBack, at PASSIVE_LEVEL on NT (with interrupts enabled),
in task or Appy context with interrupts enabled on VxD/386, or in
interrupt-enabled protected-mode task context on DOS. Use the same
contexts for sleepable window setup, restore and paced service.

| Grant-owning image | Claim source and implementation |
|---|---|
| 9x RDCHID.VXD | CONFIGMGR. The platform source adapter linked into RDCHID validates the ConfigMgr grant for its devnode and owns the checked access. |
| RDCHID.386 (Windows 3.x enhanced mode) | LEGACY. Link the platform source adapter into winhid's RDCHID.386 and wire it through rdch386host.c with the verified legacy claim callback and pci_rd16 for the decode check. |
| Legacy NT RDCSMB.SYS (rdc-winhid) | LEGACY. The retained claim source in src/host/nt/platclaim.c verifies the claim callback for the selected function and granted windows. |
| WDM RDCSMB.SYS (rdc-winhid, x86/x64) | WDM_TRANSLATED. The winhid driver supplies the PnP-translated resource windows and closes admission on stop or withdrawal. |

Keep the DOS core's existing SMBus pad exclusion under record 0007
section 2. Build the portable checked adapter once per target in
src/common/smbus/plat_smb_bus.c under Open Watcom and the NT kits.
Link it into each listed grant owner with that owner's claim hooks.
The adapter owns the shared START predicate and E32B tracking.
The NT engine in winhid calls this shared code.

OpenHost clears the output on failure. It returns OK with one live
host token, INVALID for malformed BDF/source/output, NO_TARGET for
an absent function, DENIED for absent or mismatched authority or a
prohibited call context,
NOT_READY for revocation or a disabled host, BUSY for an outstanding
lease and NO_MEMORY for allocation failure. HandBack closes admission,
drains accepted operations and retires the host and its windows.
It returns DENIED without changing the lease in a prohibited call
context. It returns OK after verified unwind, NOT_READY for a stale or forcibly
withdrawn handle, BUSY for unresolved BUSY or acknowledgement, or ERR
for failed restore. Incomplete unwind retains exclusion as below.
Enumerate grants (NO_TARGET at end) and clear outputs on error. Validate identity
and authorization on each PCI access, including natural alignment,
extent and explicit decode/mode write rights. ProbeI801 derives its
read-only result from the verified BAR and authorization. The claim
owner derives PM/IMC aperture, mode and extent from authorized
platform resources. Check window kind, span, generation and current
authority under the access gate before each port/MMIO access. Serialize indexed
operations under the PM or IMC owner, including index/data pairs.
Run sleepable setup/restore in task context. Hand-back invalidates
the handle even on incomplete restore. Restore requires saved identity
and continuing authority. On i801 change the host mode (HOSTC,
config offset 0x40) only while this host holds INUSE, at a client mode
write and at restore alike: take INUSE through the transaction window
(mapping it for the purpose if no window is claimed), give a foreign
holder until a status sample can be accepted before the 20 ms
microsecond-clock deadline. Check the clock before and after each
sample, including identity and the status read. A sample already in
flight can finish after the deadline. If the clock stops or is
unavailable, the poll cap bounds the number of samples and stalls,
with sample overhead in addition to the stalls.
If the wait expires, return BUSY and retain during hand-back. After
acquiring INUSE in time, write the mode and then release INUSE. If a checked write turned the
window's decode off, turn it on for this exchange and put it back.
Restore PCI decode last, because the release needs the decoded window.

Release after use means hand-back to platform claim code in the
image that made the claim. The adapter stops access on hand-back or
forced loss. Retain that image, the claim and exclusion at the
original tuple while BUSY persists, an IMC acknowledgement is missing
or unwind is unverified, including after last-device removal. Unload
with unresolved state is forced loss. Retain exclusion until restart,
quarantine reload at the same tuple and release only after a platform
reset proves the state clear. On WDM retained state vetoes query-stop and
query-remove, refuses rebinding at the original tuple until restart
and pins the image. An i801 or PIIX4 I/O window is not reserved after
surprise removal because the PnP assignment leaves with the function.
RDCSMB.SYS logs the removal once. The fixed FCH ranges are a driver-level
claim. One reconciler tracks the owner's desired claim and the last
list the allocator accepted. It reports from a system worker or from
the staged discovery step with both the SMBus gate and WDM mutex
released. Discovery checks the attached device, its generation and
PCI identity before staging an accepted claim. One validated MMIO
selector sample chooses the aperture and records the decode state. If
MMIO cannot be used, discovery hands back the provisional lease before
trying indexed PM. If neither PM selector path is usable, discovery
logs the refusal once for this START. Pre-publication checks have no
side effects. At admission, the image mutex stays held while
the owner checks the attached function, PCI identity, power state,
command, PM MMIO decode enable, SMBus decode base, LPC IMC bit and
equality with the last accepted claim immediately before image start.
A mismatch retires the claim to empty so discovery can restage it
after the drop. A failed admission mapping counts toward the two-failure
refusal for this START. Image initialization waits while a drop is pending.
A refused drop gets one retry per second with a bounded budget and
one diagnostic on exhaustion.

| FCH discovery outcome | Action |
| --- | --- |
| Staged (claim accepted, awaiting admission) | Admit or drop and restage. Two consecutive admission failures refuse the function for this START. |
| Admitted | Hand the accepted claim to the image. |
| Refused this START | Skip this function until its next START. |
| Transient | Retire an unretained owner entering drop cleanup. Reconsider after D0 and any pending claim cleanup. |
| Terminal retained | Keep the last accepted claim, quarantine the owner and pin the image. Exclude a second FCH owner and allow eligible peers to initialize. |

Queued drop work holds a device reference through removal, and a
temporary reference keeps the device alive between callbacks until
cleanup. The image thread waits on the retry timer and queues the next
callback. Under live authority release follows verified unwind and
completed hand-off or a reset that proves clear.
The claim grants no placement authority (0007 sections 8.3, 10.5,
question 4). NT input peer paths are owned by winhid.
Run the shared predicate in plat_smb_bus.c under the host access
gate before a write to the verified transaction window. Decode the
protocol from the actual write value with mask 0x1C. A paced launch
through PlatSmbWrite8 returns DENIED before any controller write.
A launch with an unsupported protocol returns UNSUPPORTED before any
controller write. Track verified E32B state under the same gate.
Refuse buffer-capable i801 Block Data START unless E32B is verified set.
Serialize setup and the START check with all mode writes and claim
withdrawal.

| Supported controller family | HST_CNT (offset 0x02) with START (bit 0x40) set |
|---|---|
| Intel i801 | Protocol 0x14 (SMBus Block Data) is paced on no-buffer silicon and buffered when E32B is verified set in AUX_CTL (offset 0x0D, bit 0x02). Otherwise refuse START. Return UNSUPPORTED for 0x18 (I2C block read) and 0x1C (block process call) regardless of E32B. |
| PIIX4-style and AMD/ATI/Hygon FCH in the common core | Protocol 0x14 uses the hardware block buffer, with no i801 E32B selector. Return UNSUPPORTED for 0x18 and 0x1C on these profiles. |

A protocol write with START clear is setup and passes this launch
check. All writes still require the normal claim checks.

Record the compatibility loss under 0007 question 23 in the affected
driver's README and release qualification. Block reads and writes
require the owner operation on i801 ICH/ICH0/ICH2/ICH3 (8086:2413,
8086:2423, 8086:2443 and 8086:2483). Block service on these paths
requires owner admission.

The paced wire deadline holds by construction. In i801 byte-by-byte
block service (E32B clear) the controller sets BYTE_DONE after each
byte and holds SMBCLK low until software clears it, after writing
the next byte for a write or reading the byte (and setting LAST_BYTE
before the final one) for a read. It also clocks the address,
command, count and first data byte after START with no further
software step. So no point from START to the acknowledgement of the
last BYTE_DONE leaves the bus idle-safe: a gap there is either a byte
in flight or SMBCLK held low. Short sections per byte with a lowered
IRQL between them therefore cannot bound the clock-low time, and the
adapter runs that whole span in one deadline section. The owner's
Enter hook excludes OS interrupts, DPCs and other threads on the
processor (HIGH_LEVEL with the interrupt flag clear on NT, the
interrupt flag clear on VxD, 386 and DOS) and the held gate excludes
withdrawal on other processors. In the section the adapter writes
START, waits for each BYTE_DONE, services the byte and clears it,
using only the clock, positive stalls and unchecked accesses to the
window it verified just before Enter. Each wait ends at one byte time
plus margin: 1 ms (one 9-clock byte at the 10 kHz SMBus minimum clock
is 0.9 ms), and 5 ms for the first wait, which covers the address,
command, repeated address, count and first data byte. The terminal
status after the last acknowledgement is awaited in the section too,
with one byte bound, so an unexpected further BYTE_DONE is never left
pending outside it. Each wait is bounded both by the clock and by a
count of 10 us stalls. A sample taken at or after the clock deadline
counts as late even when it shows
the event. A missing BYTE_DONE or terminal status, a wire error or a
bad count issues KILL inside the section and returns TIMEOUT, NACK,
PROTO or ERR with no data. The wait deadlines leave margin below the
25 ms SMBus clock-low timeout under the timing assumptions below.
For a 32-byte transfer, the interrupts-off waits total about 37 ms with
the counter advancing (5 + 31 + 1 ms, plus the final sample and service
overhead). With a frozen counter the cap permits 3,700 stalls and 3,733
samples. At 10 us per stall and about 5 us per status read and counter
sample together, the waits total about 56 ms, plus service overhead.
That bound assumes KeStallExecutionProcessor does not depend on the
counter's timer and that reads and clock queries return in bounded time.
A PIT HAL counter that goes backward during the section can cause a
spurious TIMEOUT, ending the transfer safely.
Only the abort settle after KILL runs outside the section,
with no clock-low exposure. Firmware system management interrupts run
even with interrupts masked and can stall any code; no OS code can
bound them, and the bounds above cover everything the OS schedules.
If Enter cannot
exclude interrupts, admission refuses before START. Admission also
requires, in PASSIVE_LEVEL task context with interrupts enabled, a
performance-counter clock of 10 us resolution or better that is seen
to advance; the NT tick of 10 to 15.6 ms cannot time a byte. A
platform whose HAL reports no such counter gets no paced service.
Times are 64-bit microseconds end to end, so no interval wraps.
PIIX4-style and FCH controllers move the block through their hardware
buffer with no software step between bytes, so they have no paced
service and no such exposure. One chip
limit remains on buffer-capable i801: if AUX_CTL cannot be read or does
not take the written value, E32B is not verified either way. Buffered service would
then use a mode the controller may not be in, and paced service a byte
mode that a set E32B replaces with the 32-byte buffer, so neither can
be proved and block START is refused. Buffered i801 with verified
E32B set and supported PIIX4-style/FCH buffered paths retain block
service. Byte and byte-data operations keep their normal grant
checks.

On QEMU q35 ICH9 with E32B off, paced service ends safely within its
bounds. A one-byte block completes in datasheet order. For longer
blocks, the model raises INTR at the penultimate acknowledgement, so
the section ends with PROTO and KILL. The Intel multi-byte
BYTE_DONE/LAST_BYTE/INTR order still needs verification on real ICH,
ICH0, ICH2 or ICH3 hardware. This verification is not a release gate.

PlatSmbPacedBlock is the claim owner's synchronous launch and service
entry. Call it from the scoped in-image adapter in the contexts
specified for OpenHost. For block write provide Write and a length
of 1 through 32, with Read NULL and ReadCapacity zero. For block read
provide Read and capacity 1 through 32, with Write NULL and length
zero. Address is 7-bit and Command is the SMBus command byte. Require
WireCount and Used and clear them on entry and failure. Return OK
with actual wire count and copied bytes on read, or written payload
count and Used zero on write. Service the entire wire response even
when ReadCapacity is shorter. Return INVALID for bad arguments,
UNSUPPORTED for a non-paced profile, NOT_READY for a lost grant or
unproved admission, BUSY for an active transaction, DENIED for a
forbidden operation, and NACK, PROTO, TIMEOUT or ERR for wire or
controller failure. The operation alone may issue paced START. It
validates generation, interrupts, task context, the clock and the
deadline section before START. The same operation services bytes and
terminal completion independently of client scheduling. Use at most 32
byte waits and one terminal wait of the section bounds above, a
separately bounded abort and a distinct buffered deadline. Bound every
wait by a count of stalls as well as by the clock. Recheck authority
before each checked access and before Enter. On forced withdrawal stop
I/O, retire in software and retain unresolved ownership under the
hand-back rules.

### 2.6 Distinct-provider SMBus runtime

Use this contract for the before-S3 agreement under 0007 question 4(a).
Publish it per target under 0007 sections 8.4 and 10.3 before the
handover that retains a distinct provider. The provider alone holds
the resource grant, selects the port and sequences hardware. Clients
hold transaction handles. RDCHID's 9x Step A uses section 2.5 in-image.

Use plat_types.h and pack push 8 in plat_smb_xfer.h. Restore packing
locally. Use CALL for all table and runtime callbacks. On NT its
calling convention is the same as NTCALL. Use the source result values
from section 2.5, and define PLAT_SMB_XFER_VERSION=1,
PLAT_SMB_PENDING=0x1000, PLAT_SMB_END=1, PLAT_SMB_DEFERRED=2 and
PLAT_SMB_SHORT=3. Share the result definitions between the two
headers. Op is SEND_BYTE=0, READ_BYTE_DATA=1, READ_BLOCK=2 or
WRITE_BLOCK=3 (prefix PLAT_SMB_OP_). Event is READY=0, SUSPEND=1 or
WITHDRAW=2 (prefix PLAT_SMB_EVENT_). Define PLAT_SMB_CAP_ASYNC=0x01
and PLAT_SMB_CAP_NOTIFY=0x02 for Start/Collect and PollNotify.

```c
typedef plat_u32 PLAT_SMB_PORT;            /* zero invalid */
typedef struct _PLAT_SMB_INFO {
    plat_u32 Bdf, Generation;
    plat_u8 Ports, Ready;
    plat_u16 Capabilities;
} PLAT_SMB_INFO;
typedef struct _PLAT_SMB_REQUEST {
    plat_u8 Op, Address, Command, WriteLength;
    const plat_u8 *Write;
} PLAT_SMB_REQUEST;
typedef struct _PLAT_SMB_REPLY {
    plat_u8 *Read;
    plat_u8 ReadCapacity, WireCount, Used;
} PLAT_SMB_REPLY;
typedef void (CALL *PLAT_SMB_EVENT)(void *Context, plat_u8 Event,
                                    const PLAT_SMB_INFO *);
typedef struct _PLAT_SMB_XFER PLAT_SMB_XFER;
struct _PLAT_SMB_XFER {
    plat_u32 Size, Version, Capabilities;
    void (CALL *Reference)(const PLAT_SMB_XFER *);
    void (CALL *Release)(const PLAT_SMB_XFER *);
    int (CALL *Inventory)(const PLAT_SMB_XFER *, plat_u16 Index, PLAT_SMB_INFO *);
    int (CALL *Open)(const PLAT_SMB_XFER *, plat_u32 Bdf, plat_u8 Port,
                     plat_u32 Generation, PLAT_SMB_PORT *);
    void (CALL *Close)(const PLAT_SMB_XFER *, PLAT_SMB_PORT);
    int (CALL *Transfer)(const PLAT_SMB_XFER *, PLAT_SMB_PORT,
                         const PLAT_SMB_REQUEST *, PLAT_SMB_REPLY *);
    int (CALL *Register)(const PLAT_SMB_XFER *, PLAT_SMB_EVENT, void *Context);
    void (CALL *Unregister)(const PLAT_SMB_XFER *);
    int (CALL *Start)(const PLAT_SMB_XFER *, PLAT_SMB_PORT,
                      const PLAT_SMB_REQUEST *, plat_u32 *Tag);
    int (CALL *Collect)(const PLAT_SMB_XFER *, PLAT_SMB_PORT,
                        plat_u32 Tag, PLAT_SMB_REPLY *);
    int (CALL *PollNotify)(const PLAT_SMB_XFER *, PLAT_SMB_PORT, plat_u8 *Source);
};
typedef struct _PLAT_SMB_ACQUIRE_REPLY {
    plat_u32 Size, Version;
    const PLAT_SMB_XFER *Bus;
    void (CALL *Drop)(const PLAT_SMB_XFER *);
} PLAT_SMB_ACQUIRE_REPLY;
typedef int (CALL *PLAT_SMB_ACQUIRE)(PLAT_SMB_ACQUIRE_REPLY *);
```

The required prefix ends at Unregister. Require the extent through
Collect or PollNotify and their nonnull slots when the corresponding
capability bit is set. Table capabilities describe available slots.
Inventory capabilities are the supported subset on that controller.
Inventory reports online and offline controllers, copies the current
generation and port count, and returns END with cleared output at the
end. Valid ports range from zero to Ports minus one. It may change between calls.
Open checks BDF, Port and Generation against current inventory and
authority before preparation. Refuse stale/offline opens with NOT_READY.
An Appy-deferred open returns DEFERRED and a zero handle. Retry after
readiness for that generation or enumerate again after withdrawal.
Each accepted handle pins the binding. Each operation verifies handle
ownership, readiness and generation under the admission gate. Port
tokens, generations and tags are nonzero and never reused in their
provider image lifetime. Exhaustion fails with NO_MEMORY.

The request address is unshifted 7-bit. SEND_BYTE sends Command as
its single payload byte. READ_BYTE_DATA copies one byte. READ_BLOCK
accepts a read capacity of 1 through 32. WRITE_BLOCK requires a write
span of 1 through 32 bytes. Other write spans must be NULL and zero.
Require a reply with a NULL/zero read span for either write, and
exactly one byte of read capacity for READ_BYTE_DATA. Clear counts
on entry and on errors. A successful read reports WireCount and
Used separately. For a block response longer than the capacity,
finish full wire service and return SHORT with the actual count
and copied length. Writes report the transmitted payload count and
Used zero. Apply section 2.5 pacing admission, timing and abort bounds
to paced block transfers. PollNotify returns OK and the unshifted
source address for a pending controller Host Notify, or END when
empty. It clears the output on all other results. Controllers without
that feature return UNSUPPORTED. It is independent of lifecycle events.

Start accepts READ_BLOCK only. Copy the request fields before
returning. Every accepted Start returns PENDING with a nonzero tag
even for inline completion. Refusal clears Tag. Keep at most one
outstanding result per port handle and serialize wire ownership per
controller. The provider services the wire and stores up to 32 result
bytes and the completion status in its own storage. Collect accepts
a read span of 1 through 32 and returns PENDING with zero counts
while incomplete. A valid Collect consumes a completed result once,
including an error or SHORT. Invalid arguments leave it collectable.
After generation withdrawal, Collect returns NOT_READY with cleared
counts. Close discards pending or saved results, cancels queued work and
drains admitted work before releasing the port reference.

Discovery transfers one binding reference. Use version 1 in all
acquisition wrappers. Confirm the expected provider identity before
dispatch and validate byte counts where supplied, version, mapped
extent and callable ranges before using slots. Hold the endpoint
reference while validating. On NT use the public kit types for the
discovery constants and WDM wrapper. Wire acquisition through the
legacy kernel-only dispatch and SMBus image handler or the WDM
transport child query handler. For flat discovery, validate the thunk
before calling it. Its caller supplies a writable reply of exactly
the v1 size. The thunk clears the reply on failure. Flat and legacy
NT acquisition guarantee a resident Bus extent and valid Drop on
success. A rejected Bus is surrendered by Drop from the trusted
reply. WDM rejection uses InterfaceDereference from the query.
Successful validation selects Release. Track that one ownership
reference and consume it once, including on cleanup after loss.

| Provider | Runtime discovery |
|---|---|
| Separate 9x PLAT.VXD | Use Get_DDB(6D41h) and the late-arrival lookup in 0006 section 3. Validate the service table extent and use PLAT_GET_SMB_ACQUIRE (service 2). EAX returns the acquire thunk or zero. Other registers and flags are preserved. Hold the provider through lookup and acquisition under the system-VM loader gate. Verify the thunk and reply callbacks against the provider's locked executable image. |
| Separate enhanced-mode PLAT.386 | Use INT 2Fh AX=1684h with BX=6D41h and system-VM API function AX=0022h. Success returns EAX=0, ECX=50434452h, EDX=acquire thunk. Failure returns EAX=FFFFh and EDX=0. Use the mapped DDB/code object and full-extent checks from section 2.4. Invoke the thunk in protected mode. |
| DOS .MOD if a distinct SMBus provider is compiled in | Resolve PLAT_SVC_SMB_ACQUIRE (10) to the protected-mode acquire thunk in the resident core. A required unresolved import fails before module copy or init. Existing DOS pad exclusion and the 16-bit thunk stay in force. |
| Legacy NT | For a distinct provider, open the `\Device\PlatSmb` endpoint and send kernel-only IOCTL_PLAT_SMB_ACQUIRE, CTL_CODE(FILE_DEVICE_UNKNOWN, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS), as internal device control. Check the open file and endpoint identity, requestor mode, dispatch kind, provider state and reply capacity. Return exactly the v1 reply on success and zero bytes on failure. The binding holds a file reference and image pin. |
| WDM x86/x64 | For a distinct provider, enumerate a `PLATSMB\Transport` PDO per admitted controller and bind winhid through its INF. Query the lower PDO at PASSIVE_LEVEL with IRP_MN_QUERY_INTERFACE, PlatSmbXferInterfaceId {0x6ba7cfa4, 0x72ed, 0x489b, {0x8e, 0x39, 0xc9, 0x3b, 0x40, 0x54, 0xaf, 0x6e}} and version 1. The pack-8 PLAT_SMB_XFER_INTERFACE wrapper is kit INTERFACE Header followed by const PLAT_SMB_XFER *Bus. Check kernel mode, scope, size, version and start state, set Header.Context to the binding and use kit reference/dereference callbacks. Hold child, parent and provider references. Scope Inventory and Open to the queried controller. Keep one active input route per controller. |

The PLAT.VXD service numbers above and in section 2.4 are distinct
from RDCHID.VXD service 2 (the interim pointer route in 0006).

Calls run at PASSIVE_LEVEL on NT, in interrupt-enabled task or Appy
context on VxD/386, or in protected-mode task context with interrupts
enabled on DOS. Register installs one callback and context per binding
and queues readiness replay for all currently ready scoped controllers.
It returns OK with a held registration reference, BUSY if already
registered, INVALID for a null callback or NOT_READY on a withdrawn
binding. The Info passed to a callback lives through its return.
Publish READY after restore, SUSPEND when closing admission for power,
and WITHDRAW on detach or forced loss. Preserve order per generation,
cancel stale replay, and invoke callbacks outside the controller gate
with both images and the context held. The consumer pins its callback
code and context through unregister and drain. Unregister disables new
dispatch and waits for running callbacks. From its own callback it
disables dispatch and defers final drain and reference release until
return. WDM also observes child PnP and power; retain the started-image
query-stop/query-remove veto under 0007 question 38 and test actual
stop and power separately.

On orderly withdrawal close admission, notify, drain calls and retire
client handles. The client stops issuing calls, unregisters, closes
ports and releases its table before child removal completes. The
provider then verifies unwind and releases mappings/grants. Suspend
drains while powered and resume publishes a fresh generation after
restore; old handles remain closeable. Forced withdrawal closes
admission and invalidates generations before unmap. Drain admitted
accesses through the authority gate, stop hardware access on loss and
retain unresolved exclusion under section 2.5. Late Close, Unregister
and Release retire only software state. Keep provider and endpoint
references through final release and the return of admitted calls and
callbacks.

Keep the peer active until readiness and handshake under 0007 section
8.4. Preserve the question 37(a) fixture split and paired FCH and
ELAN/RMI4 coverage under section 8.5. Run the target gate through
end-to-end transfer, peer rollback/handover, input delivery and teardown.

### 2.7 ACPI identity query (slice L)

Slice L adds an identity query beside the published interfaces. It
changes no existing layout: struct i2c_bus_if_v2 stays at 84 bytes and
i2c_bus_if_v2_valid keeps its meaning, and struct acpi_hidi2c, struct
i2c_inventory_entry and the 60-byte logical table are unchanged. The
query returns identity evidence that the ACPI reader collected at its
first firmware scan: identifiers, status values, paths and the
controller path. A query evaluates no AML, reads no table bytes and
touches no device. How a client uses the evidence, including any
binding key, is the client's decision.

```c
#pragma pack(push, 4)
#define PLAT_ACPI_IDENT_VERSION 1
/* Value flags, per field. Read Hid, Cid or Sta only when that field's
   LITERAL, RETURN or EVALUATED flag, or STA_DEFAULT, is set. */
#define PLAT_ACPI_HID_LITERAL      0x00000001UL /* Name(_HID), no writer */
#define PLAT_ACPI_HID_RETURN       0x00000002UL /* Method of one Return */
#define PLAT_ACPI_HID_METHOD       0x00000004UL /* other Method; Hid empty */
#define PLAT_ACPI_HID_WRITTEN      0x00000008UL /* Name with a writer; Hid empty */
#define PLAT_ACPI_CID_LITERAL      0x00000010UL
#define PLAT_ACPI_CID_RETURN       0x00000020UL
#define PLAT_ACPI_CID_METHOD       0x00000040UL /* CidCount 0 */
#define PLAT_ACPI_CID_WRITTEN      0x00000080UL /* CidCount 0 */
#define PLAT_ACPI_STA_LITERAL      0x00000100UL
#define PLAT_ACPI_STA_RETURN       0x00000200UL
#define PLAT_ACPI_STA_METHOD       0x00000400UL /* not evaluated; Sta 0 */
#define PLAT_ACPI_STA_WRITTEN      0x00000800UL /* Sta 0 */
#define PLAT_ACPI_STA_EVALUATED    0x00001000UL /* NT 3.1 to 4.0 scan result */
#define PLAT_ACPI_STA_DEFAULT      0x00002000UL /* no _STA; Sta 0x0F */
#define PLAT_ACPI_PATH_TRUNCATED   0x00004000UL
#define PLAT_ACPI_CONTROLLER       0x00008000UL /* ControllerPath set */
#define PLAT_ACPI_CONTROLLER_AMBIGUOUS 0x00010000UL
#define PLAT_ACPI_CONTROLLER_TRUNCATED 0x00020000UL
#define PLAT_ACPI_NO_NODE          0x00040000UL /* no identity entry */
typedef struct _PLAT_ACPI_IDENT {
    plat_u32 Size, Version, Kind, Flags, Sta, CidCount;   /* 0 .. 23 */
    char Hid[9];                                          /* 24 */
    char Cid[4][9];                                       /* 33 */
    char Path[129];                                       /* 69 */
    char ControllerPath[129];                             /* 198 */
} PLAT_ACPI_IDENT;                       /* 327 + 1 pad = 328 bytes */
#define PLAT_ACPI_NODE_KEYBOARD 1
#define PLAT_ACPI_NODE_MOUSE    2
#define PLAT_ACPI_NODE_HIDI2C   3
typedef PLAT_ACPI_IDENT PLAT_ACPI_NODE;  /* ControllerPath for HID over I2C nodes */

struct i2c_bus_if_v3 {                   /* 92 bytes on 32-bit flat */
    struct i2c_bus_if_v2 v2;             /* 0 .. 83, unchanged */
    int (PLAT_CALL *acpi_identity)(const struct i2c_client *,       /* 84 */
                                   const PLAT_I2C_BUS *Bus,
                                   plat_u32 Snapshot, plat_u32 Key,
                                   PLAT_ACPI_IDENT *);
    int (PLAT_CALL *acpi_input_nodes)(const struct i2c_client *,    /* 88 */
                                      plat_u16 Index, PLAT_ACPI_NODE *,
                                      plat_u16 *Total, plat_u8 *Complete);
};
#pragma pack(pop)
```

Headers, sizes and validation. Place the structures in the new public
header include/i2c/9x/acpi_ident.h (guard PLAT_I2C_9X_ACPI_IDENT_H) and
struct i2c_bus_if_v3 in include/i2c/9x/i2cif.h, both under pack 4.
This amends section 2.4: a production provider advertises 44, 84 or 92
bytes, with Size equal to the actual extent. A 92-byte provider keeps
every v2 offset and meaning; only its first DWORD reads 92, which
i2c_bus_if_v2_valid accepts because it requires an extent of at least
84 bytes, so an older client that validates v2 is unaffected. Host
fixtures that assert an exact size expect 44 for a prefix-only build,
84 for a suffix build without PLAT_CAP_ACPI_IDS and 92 with it.
Add the public predicate i2c_bus_if_acpi_valid(bus) to
include/plat_i2c_validate.c. It requires i2c_bus_if_v2_valid, an
advertised extent of at least sizeof(struct i2c_bus_if_v3) and both
new slots nonnull; the client also applies the section 2.4
callable-range checks to both slots. Define PLAT_CAP_ACPI_IDS as
0x00000040UL in winapi.h and platid.inc. A provider advertises
sizeof(struct i2c_bus_if_v3) and sets the bit only in a build that
publishes both slots, and sets PLAT_CAP_ACPI_IDS only together with
PLAT_CAP_I2C_SUFFIX. A client calls the slots only when
PLAT_CAP_VALID, PLAT_CAP_I2C_SUFFIX and PLAT_CAP_ACPI_IDS are set and
i2c_bus_if_acpi_valid accepts the table.

Results. Both calls take a caller-supplied output whose Size is at
least sizeof(PLAT_ACPI_IDENT). Except for ERR, the provider first
zero-fills sizeof(PLAT_ACPI_IDENT) bytes of the output and writes Size
and Version, and acpi_input_nodes zeroes Total and Complete, before
deciding the result; only OK fills the remaining fields. They return:
- ERR, writing nothing, for a smaller Size or a NULL output, Total or
  Complete;
- NOT_READY for an unregistered or unpinned client and for the
  stale-scope cases below;
- UNSUPPORTED when the identity table could not be allocated at start;
- NO_TARGET past the last entry or node (the END of section 2.3), with
  Total and Complete still written by acpi_input_nodes;
- OK otherwise, with Size and Version written and every field filled;
  strings with no value and unused Cid entries are empty.
Clients check Size and Version before reading other fields.

acpi_identity has two key forms:
- A nonzero Bus with a nonzero Snapshot returns ERR, writing nothing.
- Logical: Bus is a logical binding this client holds (acquired and
  not yet Dropped or finally Released) whose snapshot is live, Snapshot
  is 0 and Key is a candidate Id that binding's Inventory listed. The
  caller holds that acquisition through the call. A binding kept only
  by open targets, a binding whose snapshot was invalidated, a foreign
  binding, or an Id the binding never listed returns NOT_READY.
- Direct: Bus is NULL, Snapshot is a live direct-suffix cookie of this
  client and Key is an inventory index, with the admission and
  stale-scope rules of target_inventory. A Key above FFFFh returns ERR
  before it is narrowed to the 16-bit index. Snapshot 0 returns NOT_READY
  and never creates a snapshot. A direct snapshot taken for identity
  counts toward the four-snapshot limit.
Probed entries have no firmware node: OK with PLAT_ACPI_NO_NODE, Kind
0, empty strings and CidCount 0 (firmware rows without first-scan
evidence: see Storage). Discovery's trailing incomplete marker
is internal and never reaches an inventory.
A firmware entry has Kind PLAT_ACPI_NODE_HIDI2C. For every
PLAT_ACPI_NODE_HIDI2C node, in acpi_identity and acpi_input_nodes
alike, the collector inspects every I2cSerialBus descriptor of the
Device's _CRS, alternative resource templates included, in descriptor
order and before the legacy reader's ResourceSource length check and
four-resource cap, and resolves each ResourceSource in the namespace.
An External that declares an object other than a Method (or of unknown
type) does not mark its path as a Method, so that a later Scope of that
path still resolves. The collector inspects
encoded resource templates only: a Buffer object of _CRS, or the
Buffer operands of a _CRS Method's Return statements in any branch,
the encoded descriptor bytes the legacy reader scans. ControllerPath
is the full path of the first route that resolves, with
PLAT_ACPI_CONTROLLER (for a candidate, section 2.8 replaces these
fields). If the routes name more than one distinct
controller by full identity, if any of them cannot be resolved, or if
the _CRS Method returns anything other than an inline Buffer in some
branch (a computed or indirectly named template), so that an
alternative cannot be inspected, PLAT_ACPI_CONTROLLER_AMBIGUOUS is
set. With no resolved route,
PLAT_ACPI_CONTROLLER is clear and ControllerPath empty. A record that
discovery drops as incomplete, for example for an overlong
ResourceSource or a fifth route, has no inventory entry; its node and
controller evidence are still returned by acpi_input_nodes. Keyboard
and mouse nodes have an empty ControllerPath.

acpi_input_nodes lists the classified input nodes in table order,
whether or not any driver took them, HID over I2C candidates
included. Index 0 starts the list. Total is the number of classified
nodes observed, saturating at FFFFh. The flat table reader records,
as part of L, two facts while it builds its list: an AML table it
could not keep because the list already held AML_TABLE_MAX (24)
entries, found by walking every remaining RSDT/XSDT entry and
classifying it (an SSDT counts, other tables do not; the DSDT comes
from the FADT and takes one slot), and any root table, root entry or AML table
that it could not read or classify: an RSDP it found but could not
map, a search region (the EBDA pointer, the EBDA or the BIOS area)
it could not map while looking for the RSDP, an RSDP whose RSDT or XSDT
cannot be mapped, an entry whose header cannot be
read, an XSDT entry above the flat address range, an unreadable FADT
(which hides the DSDT pointer), a FADT whose X_DSDT lies above the
flat address range while its 32-bit DSDT pointer is zero, and any AML table, the DSDT included,
that could not be mapped. Complete is 1 only when neither
fact is set, every listed table was walked to its end without a
traversal error, and Total is at most 32; otherwise it is 0. A DSDT
and 23 SSDTs with no further SSDT among the remaining entries, walked
fully, with at most 32 nodes, give Complete 1. A search that mapped every region and found no RSDP has no tables to
observe: Total 0, Complete 1. At most 32
nodes are listed.

Identity rule. Every image, flat and NT 3.1 to 4.0, applies the same
rule once, at the first firmware scan, never at query time:
- Kind comes from a byte scan of the Device's own body up to its first
  child Device, in every Device and Scope block of its path. The
  existing strict HID over I2C scan gives PLAT_ACPI_NODE_HIDI2C on its
  three patterns: the PNP0C50 EISAID DWord, and the NUL-terminated
  Strings PNP0C50 and ACPI0C50 (ACPI0C50 has no EISAID form). A PS/2
  keyboard id (PNP0300 to PNP030B, PNP0320, PNP0343, PNP0344) gives
  PLAT_ACPI_NODE_KEYBOARD and a PS/2 mouse id (PNP0F00 to PNP0F1F) gives
  PLAT_ACPI_NODE_MOUSE, each matched as its EISAID DWord operand or as
  its NUL-terminated String. If several classes match,
  HID over I2C wins, then mouse. The scan sets Kind only and never
  fills Hid or Cid.
- Values. _HID and _CID values are a String or an EISAID DWord; a
  String is copied as found up to 8 characters, an EISAID is decoded
  to its 7-character form, and an Integer that is not a valid EISAID
  leaves the value empty with the field's METHOD flag clear and no
  value flag. A _CID may also be a Package of such values; CidCount
  counts every id taken, however many, and the first four are listed. _STA is an
  Integer.
- Source. The value comes from a Name in any Device or Scope block of
  the node's path, with LITERAL; or from a Method in those blocks
  whose whole body is one Return of such a value, with RETURN (the
  single-Return reader acpi_dev_const, extended to String and
  Package operands). When more than one definition exists, the first
  in table order is taken. A Name whose object is the resolved target
  of any AML operator that writes an object (Store, CopyObject, the
  arithmetic, logical and string operators with a Target operand,
  Increment, Decrement and Mid) in those blocks is not taken: WRITTEN,
  empty value. Any other Method is not evaluated: METHOD, empty value.
- struct acpi_hidi2c hid keeps its Name-only meaning. For _HID the
  collector first applies the legacy reader's choice: the first Name
  in the Device body before its first child Device, decoded by the
  same decoder (name_id), which decodes any DWord, zero included as
  @@@0000. If that Name decodes and has no writer, Hid is exactly the
  inventory bytes with LITERAL, and the Values rule for an invalid
  EISAID does not apply to it. Writer detection applies to that Name
  first: with a writer, Hid is empty with WRITTEN, whether or not it
  decodes. Without a writer, if it does not decode (an Integer that is
  not a DWord), Hid is empty with no HID value flag. In both cases
  nothing later is taken. Only when the legacy reader finds
  no _HID Name does the Source rule above look further (Scope blocks, a
  single-Return Method), and then the inventory hid stays empty.
- _STA with no definition gives Sta 0x0F with PLAT_ACPI_STA_DEFAULT.
  A _STA Integer encoded as a QWord with a nonzero upper DWORD is not
  taken: Sta 0 with no STA value flag. Otherwise Sta is the value's low
  32 bits with LITERAL or RETURN; unlike Evaluate (section 2.3), no
  status bits are projected.
- PLAT_ACPI_STA_EVALUATED is reserved for NT 3.1 to 4.0, whose scan
  evaluates _STA (see NT below); flat images never set it.
This is the maintainers' decided limit, not a deferral. In plain words
for winhid's report and documentation: "On Windows 95, 98 and Me,
Windows 3.x, DOS and Windows NT 3.1 to 4.0, an ACPI id that firmware
computes, other than as one constant, is shown as not available."
Windows 2000 and later clients take ids from the system enumerator.

Paths. The existing readers reject longer paths: the flat reader
holds at most 59 characters of dotted 4-character segments (a 64-byte
buffer including the terminator) and the NT reader at most 64 (65
bytes). The identity collector does not use them for its text.
It walks the tables itself, identifies a node by its table and the
offset of its Device operator, and builds the path text alongside: up
to 128 characters, cut at the last whole segment with
PLAT_ACPI_PATH_TRUNCATED, so a deep node is still listed and two cut
paths never merge. ControllerPath is built the same way from the
route's full resolved identity, with
PLAT_ACPI_CONTROLLER_TRUNCATED when cut. Ambiguity is decided on the
full identities, not on the text. A node identity is the pair (table index,
byte offset of the Device operator in that table): the table index is
the flat reader's position of the table in its table list (at most
AML_TABLE_MAX, 24) and the offset is below the table's length, so two
nodes never share an identity. Collection walks the tables in that
list order; a table the reader omits is not observed, and nodes are
listed in collection order. Total counts every classified node and
saturates at FFFFh. A
controller identity is the same pair for the controller's Device. The join from inventory to identity
goes through discovery: when acpi_hid_i2c_discover accepts a firmware
record, it records, under that record's firmware index, the index of
the identity entry whose node identity matches the Device it accepted
from (see the end of Storage). Each catalog row already carries its
firmware record index, so the join never depends on two walks finding
records in the same order. A logical candidate, one of possibly several address and
controller pairs projected from one firmware record, and a direct
inventory entry both reach their firmware record through the catalog
row, and from there their identity entry.

Storage. Flat images take a second start-time allocation from the
core pool for the identity table, separate from the row I binding pool
and taken before the first firmware scan, never under the provider's
IRQ gate (its irq_save sections),
kept for the image lifetime. It holds up to 32 input nodes plus up to
8 HID over I2C candidates (the flat catalog bound): 40 entries of 324
bytes, 12,960 bytes of payload; with the row I pool the two lasting
start-time allocations request at most 20,128 bytes of payload, which
the core allocator's 16-byte block headers and an absorbed remainder
of at most 48 bytes per block bring to at most 20,256 bytes of core
pool. During the first scan the scan scratch (below) adds at most 139,264
bytes of payload and 64 bytes of allocator charge, released when the
scan ends. Each stored entry is, in order: u32 Sta, u32
Flags, u32 node offset, u32 first-route controller offset, u8 node
table index, u8 controller table index, u8 Kind, u8 CidCount, char
Hid[9], char Cid[4][9], char Path[129], char ControllerPath[129]: 323
bytes, padded to 324. The ambiguity test compares route controller
identities during collection and keeps only the result flag. If the
identity allocation fails, the two slots return UNSUPPORTED and
logical acquisition is unaffected. Besides the 8-byte growth of the
published object from 84 to 92 bytes, counted apart as I counts its
object growth, fixed data grows by at most 32 bytes per image: the
identity table pointer and counts, and the 24 bytes of identity
indexes in the discovery cache and catalog banks; this is
the one named exception to the row I rule that later resident fields
go into the start-time allocation. On the DOS core the whole initialization call,
including both start-time allocations, runs with interrupts masked by
the loader; that host mask is not the provider's IRQ gate, and the
core pool allocator is safe under it. No walk allocates during the
scan. Before the identity walks, one pre-pass over the loaded tables
builds a scan index of every Method and External argument count and
every Scope's resolved node identity, keyed by node identity, in a
third start-time allocation, the scan scratch, of at most 139,264 bytes:
the index of at most 16,384 entries of 8 bytes (131,072 bytes), enough
for about 400 KB of typical AML (a 286 KB table set needed 10,185
entries), and the walker workspace of at most 8,192 bytes. It is taken
with the other two before the first scan and released when the first
scan ends; if it cannot be allocated, collection does not run, the
identity table stays empty and Complete is 0. The pre-pass also
indexes the first Device or Alias declared at each path, with its
location and, for an Alias, its declaring scope. Walks look Methods,
Scopes, Devices and Aliases up in that index and never re-walk the
tables for them: controller lookup and the writer lookup that follows
an Alias use it. In the writer lookup a Device, Method or External
stops the search; other named objects are not indexed and do not stop
it, so a write can be reported where the namespace would not reach the
field, never the other way round. If the index fills,
collection sets the incomplete flag (Complete 0) and every field whose
value depends on an entry that could not be indexed takes no value, as
for a cut. A work bound limits all walks of the first scan together to
4 times the loaded AML bytes plus 64 KiB of term visits and index
lookups, every lookup counted; a name resolved upward steps from its
scope's index entry to the parent entry, one lookup per level, and a
walker frame is kept as an indexed path so names below it look up only
their own NameSegs. Reaching the bound
ends collection with the incomplete flag and leaves unproven fields
without values, so crafted tables cannot stall start. The walker
frames and other large walker state are in the scan scratch, neither
in fixed data nor on the stack, since collection runs once,
single-threaded, at start. Collection uses at most 2,048 bytes of
stack in each image; measure each image's worst case and record it
with the slice. Every identity walk, the prepass, Scope lookup, definition and
writer discovery, controller lookup and the collection itself, nests at
most 48 containers (Device, Scope, Method, If, Else, While and other
blocks counted together) in a fixed frame array; a walk that would go
deeper skips that subtree and sets a collection-wide incomplete flag,
so Complete is 0. A node whose own blocks were cut this way takes no
value for a field whose definition or writer could lie below the cut:
that field is empty with no value flag, and a _CRS whose Return could
lie below the cut sets PLAT_ACPI_CONTROLLER_AMBIGUOUS. The facts are
immutable after the first scan; tables loaded later are not observed.
Discovery runs again after a suspend or restart of the provider; a
later discovery does not change collected facts. Each time discovery
accepts a firmware record, it looks up the identity entry by the node
identity of the Device it accepted from and stores that entry's index
with the record, so a later discovery ordinal is joined to the
first-scan evidence by node identity, never by position. The identity index is a
u8 stored with the record in the discovery cache and in each of the
two catalog banks (8 records, 24 bytes); FFh means no identity entry,
every discovery and staging path assigns each slot explicitly (a
cleared bank is set to FFh before it is filled), and a query checks the
value against the table's entry count before reading an entry, part of the discovery facts
that build_catalog copies into the staged catalog bank, so it is published with that bank
under the snapshot gate, and a query reads the index from the bank its
snapshot or binding names, never a newer one. A firmware record whose
node was not collected at the first scan has no identity entry: OK
with PLAT_ACPI_NO_NODE, Kind PLAT_ACPI_NODE_HIDI2C, Path and Hid
empty, CidCount 0 and no value flags. (A route under section 2.8, "The
controller of a candidate", clears NO_NODE and names the controller.)
When I2C is turned off (OPT_NOI2C), the first scan still runs far
enough to collect input nodes, and acpi_input_nodes still lists every
classified node, HID over I2C nodes included, provided the bus
interface is exported. Only the candidate part of the identity table
stays empty, because no firmware record is discovered for an
inventory.

Advertisement.

| Image | Version | Advertisement |
|---|---|---|
| PLAT.VXD, 9x Step A | 0.2.2.0, from 0.2.1.0 | 80000072h |
| PLAT.VXD, 9x Step B | 0.3.2.0, from 0.3.1.0 | 80000062h |
| PLAT.386, enhanced mode | 0.1.2.0, from 0.1.1.0 | 80000073h |
| PLATDRV.SYS and PLATCORE.BIN | Matched manifest pair 0.1.1.0, from 0.1.0.0 | The loader's base word stays PLAT_CAPS_DOS, 8000001Fh. It ORs in only the bits a validated core header field carries, masked with SUFFIX or ACPI_IDS, and takes ACPI_IDS only together with SUFFIX: 8000007Fh for the new pair. A suffix-only core gives 8000003Fh; a core with ACPI_IDS but not SUFFIX, or without the field, gives 8000001Fh. An older PLATDRV.SYS with the new core gives 8000003Fh. |
| platnt.sys and legacy plati2c.sys | Set by the NT amendment with J | See NT below. |

Update PLAT_CAPS_VXD and PLAT_CAPS_386 in winapi.h and platid.inc;
PLAT_CAPS_DOS stays the loader base. Publish version and capability in
the candidate manifest. Setup does not require the bit. The 9x Setup
preflight (s2pair.c) applies record 0008 section 5.1's rule for later
rows, as the shared pairing check already does: it accepts a later
provider whose version and capability word match its manifest-declared
row, and keeps the exact checks for the first suffix versions.

NT 3.1 to 4.0. The same query for platnt.sys and legacy plati2c.sys is
specified by section 2.8, the amendment that lands with slice J,
before any NT code for it. It ships in the same release as J and is not
dropped from it. That amendment keeps these requirements:
the same PLAT_ACPI_IDENT structure and identity rule; kernel-only
requests on the named I2C endpoint with function codes no other
platform endpoint uses; the logical candidate Id as the key; and the
_STA that the NT scan evaluates, reported with PLAT_ACPI_STA_EVALUATED
only for an Integer result whose upper DWORD is zero, as Sta = its low
32 bits, and otherwise Sta 0 with PLAT_ACPI_STA_METHOD; buffered IRP_MJ_INTERNAL_DEVICE_CONTROL
dispatch, with user-mode reports served through the winhid kernel
driver; and an absent endpoint or an unsupported request on an older
image reported as unavailable. It also settles the endpoint wiring in
both images, the public client helpers, the correlation of each NT discovery
path with the identity table, request and reply validation, and NT
storage.

Provenance. No new third-party code is taken. The single-Return
reader acpi_dev_const, the HID over I2C byte scan and the Name-only
identity reader arrived in src/common/winusb9x/acpi.c through WINUSB
1.4 under the existing NOTICE.md row, and the strict scan mode with its
lookahead is an existing platform adaptation of that scan; USBWIN 1.3 has the same
routine and is the model the maintainers chose, but nothing is copied
from it. The flat adaptations (String and Package operands, flag
output, the writer scan) are changes to that arrived file, each in its
own commit that says why. The NT collector reuses the same code
through a shared helper built for both lines, and its commit names the
WINUSB 1.4 origin.

### 2.8 ACPI identity query on NT 3.1 to 4.0 (slice J)

This section is the amendment that section 2.7 requires. It gives
platnt.sys and legacy plati2c.sys the query of section 2.7 with the same
PLAT_ACPI_IDENT structure, Kind values, value flags, WRITTEN meaning
(unknown, never absent), Complete rules, 32 node and 8 candidate
bounds, path and controller rules, work bound and incomplete handling.
Where this section is silent, section 2.7 governs. Windows 2000 and
later take ids from the system enumerator, which does not give the
ACPI path of the I2C controller; the WDM plati2c.sys therefore serves
the identity code too, as "WDM images" below says. The query is
kernel-only and evaluates no AML, reads no table bytes and touches no
device. Platform input code is untouched.

Collector. The flat collector (acpi_ident_collect and the AML term
helpers it calls: acpi_aml_const, acpi_aml_pkg_end, acpi_aml_arg,
acpi_segch, acpi_single_return and name_id) moves, without a change
of behaviour, from src/common/winusb9x into files built by both lines,
in a commit that only moves them; the flat fixtures and measured
figures must come out the same. The helpers keep their arrived
WINUSB 1.4 origin and NOTICE.md row. The collector reaches the
tables only through a small table-source interface (the AML table
list, its lengths and count, and the root-table incomplete flag),
which the flat reader fills from acpi.c and the NT image fills from
winusbnt/acpi.c. Address arithmetic uses offsets and ULONG_PTR-safe
casts so the same source builds for x64; no 32-bit pointer cast
remains. The NT line adds no second collector.

NT table list. The NT adapter builds the AML list from a separate
directory walk that validates the root signature before using its
entries and preserves the existing AcpiTable() view for consumers.
The list starts with the DSDT the FADT reaches, followed by each SSDT
in root entry order, up to AML_TABLE_MAX (24) tables. A table node
identity is (index in this AML list, byte offset of
the Device operator); the index joins the identity entry to the NT
discovery record and is not the AcpiTable() index. winusbnt/acpi.c
records, as flat L does, the incomplete facts: an RSDP or search
region that could not be mapped, a root table or entry that could not
be read, an XSDT entry above the flat range, an unreadable FADT, an
unmapped or bad-checksum AML table (a table it dropped on its
checksum counts as not read), and an AML table omitted by the 24 cap.
The collector's Complete rules apply to them as in 2.7.

Evaluated _STA. The NT first scan evaluates _STA for a candidate
through the AML interpreter. When the scan did so for a node, the
entry's Sta field is that result: an Integer whose upper DWORD is
zero gives Sta = its low 32 bits with PLAT_ACPI_STA_EVALUATED (and
the collector's LITERAL, RETURN, METHOD, WRITTEN and DEFAULT STA
flags cleared); any other result, including a failed or blocked
evaluation and a QWord Integer with a nonzero upper DWORD, gives Sta 0
with PLAT_ACPI_STA_METHOD. A node whose _STA the scan did not evaluate
keeps the collector's flags and value. The query adds no evaluation.

Request path. Two kernel-only internal device-control codes on the
named I2C endpoint \Device\PlatI2c, function codes no endpoint uses
(the endpoints use 0x800 to 0x803):
```c
#define IOCTL_PLAT_I2C_ACPI_IDENTITY \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x810, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_PLAT_I2C_ACPI_NODES \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x811, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define PLAT_I2C_ACPI_VERSION 1
typedef struct _PLAT_I2C_ACPI_REQUEST {   /* input, pack 8 */
    ULONG Size, Version;                   /* sizeof, 1 */
    const PLAT_I2C_BUS *Bus;               /* IDENTITY: held logical binding */
    ULONG Key;                             /* IDENTITY: candidate Id; NODES: Index */
} PLAT_I2C_ACPI_REQUEST;
typedef struct _PLAT_I2C_ACPI_REPLY {      /* output, pack 8 */
    ULONG Size, Version;                   /* sizeof, 1 */
    LONG Result;                           /* a PLAT_I2C_ result code */
    ULONG Total, Complete;                 /* NODES only, else 0 */
    PLAT_ACPI_IDENT Ident;                 /* filled only for OK */
} PLAT_I2C_ACPI_REPLY;
```
Both are declared in include/i2c/nt/i2cif.h, with PLAT_ACPI_IDENT from
include/i2c/9x/acpi_ident.h (the NT header includes it under the same
pack rule and takes no 9x kit dependency; the structure is byte for
byte the 328-byte layout of 2.7, asserted by a layout fixture). Dispatch is
buffered IRP_MJ_INTERNAL_DEVICE_CONTROL, kernel requestor mode only, at
PASSIVE_LEVEL, routed through the kernel-only dispatch in ntmain.c to
img_i2c.c as IOCTL_PLAT_I2C_LOGICAL_ACQUIRE is. A user-mode caller, a
non-internal request, a wrong code, an input shorter than
PLAT_I2C_ACPI_REQUEST, a Size or Version mismatch, or an output
shorter than PLAT_I2C_ACPI_REPLY completes with
STATUS_INVALID_DEVICE_REQUEST (kind, mode) or STATUS_BUFFER_TOO_SMALL
and Information 0; user-mode reports are served through the winhid
kernel driver. Once the request is well formed the transport status is
STATUS_SUCCESS with Information = sizeof(PLAT_I2C_ACPI_REPLY), and the
result of 2.7 is in Result: the reply is zero-filled first, Size and
Version written, and Ident filled only for OK. Results follow 2.7 with
Bus and Key as follows: IDENTITY takes the logical form only (there is
no suffix snapshot on NT): Bus must be a binding this provider issued
and the caller still holds, found by comparison against the provider's
own binding registry before any dereference, with a live snapshot and
Key a candidate Id that binding's Inventory listed; otherwise
NOT_READY. A nonzero Key above FFFFh or a NULL Bus is ERR. NODES takes
Bus NULL and Key as the node Index; it needs no binding, so it works
with I2C turned off. UNSUPPORTED when the identity table could not
be allocated at start; NO_TARGET past the last entry or node with
Total and Complete written. A probed candidate gives OK with
PLAT_ACPI_NO_NODE; a firmware candidate with no collected entry gives
OK with PLAT_ACPI_NO_NODE and Kind HIDI2C, as 2.7 says. In both cases
"The controller of a candidate" below adds the bound controller.

Client helpers. include/i2c/nt/i2copen.c (public files only, no
src/ include) adds NtPlatI2cAcpiIdentity(const PLAT_I2C_BUS *, ULONG
Id, PLAT_ACPI_IDENT *) and NtPlatI2cAcpiNode(ULONG Index,
PLAT_ACPI_IDENT *, ULONG *Total, BOOLEAN *Complete). Each opens the
endpoint at PASSIVE_LEVEL, sends the request as an internal
device-control IRP with the NT 3.1 IoCallDriver calling convention,
checks the transport status, Information, Size, Version and Result,
and drops its file reference on every path. An absent endpoint, a
transport failure, STATUS_INVALID_DEVICE_REQUEST from an image that
predates this section, or a reply failing the checks returns a
distinct "unavailable" result (PLAT_I2C_UNSUPPORTED), never a guess,
and the caller reports the id as not available.

Wiring and correlation. platnt.sys and legacy plati2c.sys wire both
codes in the dispatch beside the existing ones.
Each discovery path stores the first-scan identity index with its
candidate, assigned explicitly for every path (FFh means none): the
byte-scan path in i2cctrl.c records the AML table position and the
offset of the Device operator it accepted from; the namespace
interpreter path records, for each Device it builds, the AML table
position and operator offset when the route and identifier definitions
can be traced to that Device (a small addition to the arrived aml.c,
in its own commit that says why). The join is by node identity, never
by path text or position, so a rescan after suspend does not change
collected facts.

Storage and timing. The NT identity table is one allocation from
nonpaged pool at start, 40 entries of 324 bytes (12,960 bytes of
payload) for the image lifetime, taken before the first scan; if it
fails the two codes return UNSUPPORTED. The scan scratch is one
139,264-byte paged pool allocation taken before and freed after the
first scan, so its resident cost is transient. Collection runs once
at PASSIVE_LEVEL in the image's start path, before AcpiShutdown or
any unmap of the tables. The collection stack stays within the
2,048-byte limit of 2.7. The work bound of 2.7 applies unchanged.

The optimized x86 image collector has a conservative 1,268-byte bound in
both platnt.sys and legacy plati2c.sys, starting at the adapter's
return address. The linked collector objects use the same code. The
bound sums the longest disassembled call chain with stack locals,
return addresses, saved registers, up to 32 bytes of outgoing
arguments per call and a 64-byte allowance for external leaves.
Including the disassembled start-time callers from I2cControllerInit
through the adapter raises the bound to 1,464 bytes in both images.
An optimized x64 build estimates 1,736 bytes from the shared adapter
source, using per-function stack sizes and the disassembled call chain. No
legacy x64 image ships. The existing 3,072-slot legacy AML namespace
array stores Device ranges, definition provenance and the first
evaluated _STA outcome. A dropped namespace object marks the
logical discovery inventory incomplete. The published inventory keeps
one identity index per row.

#### Legacy NT logical table (limited)

IOCTL_PLAT_I2C_LOGICAL_ACQUIRE and NtPlatI2cAcquire publish the limited
table from 2.3. IDENTITY resolves a live binding and an Id from its
immutable inventory. Snapshot invalidation makes the key return
NOT_READY. The identity query requires Inventory and its Id alone.
WDM images do not serve legacy logical acquisition.

#### WDM images

The WDM plati2c.sys (x86 and x64) collects the same table from the same
collector and serves IOCTL_PLAT_I2C_ACPI_IDENTITY, with the request and
reply structures above, on each PLATI2C\HID child device. It has no
logical binding, so the request names the child it is sent to: Bus is
NULL and Key is 0; anything else gives the Result PLAT_I2C_ERR.
IOCTL_PLAT_I2C_ACPI_NODES is not served.

The client sends IRP_MJ_INTERNAL_DEVICE_CONTROL from kernel mode at
PASSIVE_LEVEL down its own stack. Result is OK, ERR, UNSUPPORTED (no
table) or NOT_READY (the controller or the child is going away). Total
and Complete stay 0. An older plati2c.sys leaves the request unanswered
and may complete it with a success status, so the client accepts an
answer only when the request succeeded, Information is the reply size,
and the reply's and the identity's Size and Version match. Otherwise the
identity is not available and the device keeps working.

The table is taken at PASSIVE_LEVEL when the image starts its
controllers and freed when the image stops. The query reads stored data
only.

#### The controller of a candidate

On every image that answers the query for a candidate (flat, legacy NT
and WDM), ControllerPath, PLAT_ACPI_CONTROLLER and the ambiguity and
truncation flags describe the route the candidate is bound by, not the
collector's reading of the tables (section 2.7, which
acpi_input_nodes keeps). The route is the ResourceSource of the
descriptor the driver bound the candidate from: on NT the evaluated _CRS
where the driver evaluated one, as the source is written there and whether
or not the namespace holds it, else the descriptor in the table bytes;
on the flat images the descriptor's bytes. It must be an absolute path of
valid NameSegs
(on NT of at most 64 characters once padded, the discovery reader's
bound),
whose NameSegs are padded to four characters. Without it, or when the
driver holds the candidate through another controller object,
PLAT_ACPI_CONTROLLER is clear and ControllerPath empty. Two descriptions
of one candidate that name different controllers give none. A
description with no absolute path beside one with a path counts as
different. Descriptions are told apart by their address number alone
(the resource parser does not keep the addressing mode). A candidate
that only the table bytes made, although the evaluated description of
the same device named another controller, names its own descriptor's
controller: the driver holds it there. Where an NT
image matches a controller by its name segment only and holds no path for
it, the route given is the descriptor's. A route given
clears PLAT_ACPI_NO_NODE, whether or not a node was collected. The
flags PLAT_ACPI_CONTROLLER_AMBIGUOUS and _TRUNCATED are never set for a
candidate.

Versions and capability. Legacy NT has no capability word; the
query is discovered by sending it. platnt.sys and legacy plati2c.sys
take the file versions of J, which record 0008 section 5.1's rule pairs
with a client that requires the query.

Tests. Host fixtures run the NT adapter against the same
generated and crafted table sets as the flat fixtures and must produce
identical entries for the same input, including Complete, WRITTEN and
the work bound; add the NT-only cases (evaluated _STA with the three
outcomes, table omission by the 24 cap, AcpiTable() order with the
FADT and a leading non-AML table, a blocked _STA, join by node identity
with duplicate path text, request validation, user-mode, short
buffers, stale and foreign Bus values, and the unavailable result of an
old image). Build every affected NT image (x86 legacy, x86 WDM, x64)
and the flat images that share the moved collector.

## 3. Provider work and buildable slices

Land A and B for winhid task 8.33 (S3). B is independent of I2C and
precedes the I2C publication slices I and J, which supply the pin for
winhid task 8.34 (S4). K delivers the section 2.6 runtime binding for
each distinct provider before its target handover. Stage only the
public files each slice needs.

| Work | Implementation and state |
|---|---|
| A. Common types and ABI harness | Stage plat_types.h, the compile-only layout harness and the AGENTS.md Layout row `include/ \| Public platform types and bus bindings for external clients` in the first commit creating include/. Keep the existing provider exports and caller behavior. The NT alias, native NT transports and native PCI declarations preserve their existing ABI. |
| B. SMBus source binding | Platform claim owners implement OpenHost, HandBack, scoped PCI/window access and paced-block admission and service from section 2.5. Move the PCI declarations and wire pciraw.h into the defining unit, existing I2C and SMBus callers, scoped adapter and fixtures in B so every affected build still links. Link plat_smb_bus.c into each grant owner with its claim hooks under Open Watcom and the NT kits. Keep the shared predicate and E32B state in that adapter and call it from smbus.c on NT. Run the claim, pacing, compatibility loss and map checks in section 4 before the SMBus pin. Keep Smbus=0 a no-access gate (0007 sections 8.3-8.4, questions 23, 25 and 30). |
| C. I2C headers and compatibility paths | Forward the old flat i2cif.h to the public header. In the same buildable slice create src/i2c/i2chid/i2cif_private.h for all internal hooks and update corent.c, modload.c, platvxd.c, i2cif.c, i2c.c and the affected harnesses to include it explicitly. This includes tmodload.c, tvxdlife.c and its tvxdi2c.inc fixture, tdosptr.c, i2cif_test.c and i2cif_stub.h. Include private src/i2c/i2chid/i2cbus.h explicitly wherever old transitive controller declarations are used. Preserve private controller declarations. Forward src/i2c/i2chidnt/i2cbus.h, src/host/nt/i2cif.h and src/host/nt/wdm/wdmi2c.h to their canonical counterparts. Move NtI2cQuery to src/host/nt/i2cif_query.h and include it explicitly in i2cif.c, img_i2c.c, img_all.c and the NT contract fixture in the same slice. Link the single public C89 validator source in each image that uses it. Wire the flat ACPI shape header and the native NT AML shapes. Compile the headers alone and in both ACPI include orders. Avoid collisions between native i2cbus.h names. Stage include flags, staged test layouts and consumer changes together under 0007 question 31. Keep incoming notices and separate imported-file edits. |
| D. Mapping | Add a pure provider helper with the cases below and its table-driven test. Sample revocation and command issue while the request still has its admitted software lifetime. Preserve v1 return codes. |
| E. Target Open/Close | Wrap existing owner lookup, references and admission from i2cif.c. Add provider snapshot issuance and invalidation, client-bound evidence and target registries, candidate/grant and generation checks and any required address reservation. Close retires the token, serializes with calls and drains/cancels. Open failures unwind every grant and reference. |
| F. Target transfer | Reuse i2cif.c admission/in-flight accounting and the existing DW combined engine. The v1 xfer slot itself lacks speed and issue evidence. Add controller-serialized timing selection while idle/disabled, bound to target speed, and latch issue certainty at the command write under the access gate. Surface typed abort/timeout only when positively identified. Use the target budget above and preserve native timing and transfer timeout for v1 calls. Reject STOP with commands still unqueued and require the full DesignWare read count at completion. On failure abort a held or partially queued request and confirm disable under controller authority. |
| G. Target GPIO | Wrap existing GPIO helpers only after target and pin-grant checks, under the same admission/drain gate. Add resolved interrupt/reset identity, direction and polarity to the target; reject unsupported polarity 2/3. Missing reset is NO_TARGET. Never call legacy path GPIO for a revoked target. |
| H. Evaluate, Poll, State and Attached | New provider path. Reuse firmware inventory/open facts; i2cif.c has no evaluator wrapper for v1. Add target method capability/policy and typed execution results under the scoped AML policy. Static-only images return UNSUPPORTED for unavailable methods; block dependent handover when the client requires those methods. Poll wraps the target transfer for inline START with exclusive admission; no pending buffer or async state is needed for that profile. COLLECT/DRAIN give IDLE while live. If async is later enabled, retain target/generation/length, never the caller buffer, and propagate drain failure before new synchronous work. State wraps readiness/generation admission; Attached adds a live binding mark cleared at retirement. Neither touches hardware. |
| I. Flat I2C publication | Link the shared flat i2cif.c target engine and logical_acquire initially behind the old size. Implement the versioned reply and Drop cleanup through that slot. Enable the 84-byte constant object and capability together with the applicable file-version bump. Run old-client, acquisition, concurrent binding and stale token tests on PLAT.VXD, PLAT.386 and the DOS core. Storage: the logical binding pool holds 64 objects, 32 for outstanding logical acquisitions (8 clients x 4) and 32 for released bindings that still have an open target. Each object carries its own logical PLAT_I2C_BUS table (60 bytes on flat x86), scope and counts, at most 112 bytes; the 84-byte version 2 object is one constant per image. The pool is one zeroed allocation of at most 7,168 bytes from the core pool, taken once when the I2C provider starts and never under the provider's IRQ gate (on the DOS core, under the loader's initialization mask, which section 2.7 allows). It is never fixed data. It stays allocated for the image lifetime and is released only at image exit, after every binding has retired, together with the core pool. The core pool is 1,536 KiB in the DOS core and 512 KiB to 2 MiB in PLAT.VXD and PLAT.386. Fixed data: E to H add 13,180 bytes in the DOS core and 13,044 bytes in each VxD, which leaves 132 and 268 bytes under the 13 KiB (13,312-byte) estimate. Besides the 40-byte growth of the published object from the 44-byte prefix to 84 bytes, I adds at most 64 bytes of fixed data per image, writable and constant together; the per-binding tables are filled in code, not copied from a linked template. Before I the images use 225,280 resident bytes (DOS core), and 217,088 and 245,760 locked bytes (PLAT.386 and PLAT.VXD). I's code may add pages to these totals; report the new totals with each I change. Measured with I: each image adds 4 bytes of writable and 12 bytes of constant fixed data beyond the object's 40-byte growth, and the DOS core header field adds 8 bytes; the DOS core uses 229,376 resident bytes including its 16 KiB tables, PLAT.386 221,184 locked bytes and PLAT.VXD 245,760 locked bytes. Slice L then adds an accepted budget equal to its measured growth (section 4, L): +16,384 resident bytes in the DOS core and +16,384 locked bytes in each of PLAT.386 and PLAT.VXD, and a 139,264-byte temporary scan scratch. Any later resident field also goes into the start-time allocation, unless the record first raises the 13 KiB estimate or names an exception (section 2.7 names one of at most 32 bytes). If the pool allocation fails, logical_acquire returns ERR and the version 1 slots keep working. Pool exhaustion returns ERR and is unreachable within these bounds. |
| J. NT I2C publication | Also the section 2.8 identity query for platnt.sys and legacy plati2c.sys (shared collector, two kernel-only codes, public client helpers). Publish the limited legacy IOCTL, versioned reply and public-only client source. Wire NtPlatI2cAcquire in the legacy provider. The WDM logical GUID and wrapper require the full engine described in 2.3. Remove NtI2cOpen, NtI2cClose and I2cBusValid definitions from the provider i2cif.c and link i2copen.c into provider images that need them. Run legacy and WDM transport, reference and public-only build tests. Check image versions, pairing and pinned clients under 0008 before S4. |
| L. ACPI identity query | Lands after I. Collect identity facts at the first firmware scan into the separate slice L identity allocation of section 2.7 by its rule, publish include/i2c/9x/acpi_ident.h, struct i2c_bus_if_v3 and i2c_bus_if_acpi_valid, append acpi_identity and acpi_input_nodes with the 92-byte advertisement and PLAT_CAP_ACPI_IDS, and ship the versions in the section 2.7 table for PLAT.VXD (Step A and Step B), PLAT.386 and the DOS pair. The NT query is specified by a record amendment with J and lands after it. Adapt the acpi_dev_const reader that arrived through WINUSB 1.4 in separate commits that say why; the NT collector reuses it through a shared helper. Requested by winhid record 0016 for its device report and calibration binding evidence. Budget, accepted under record 0007's budget rule as the measured growth: DOS core +16,384 resident bytes, PLAT.386 and PLAT.VXD +16,384 locked bytes each, 32 bytes of fixed data per image beyond the 8-byte object growth, and the 139,264-byte scan scratch, temporary; discarding the start-only code would need a new mechanism (section 4, L). |
| K. Distinct-provider SMBus publication | Publish and pin plat_smb_xfer.h and the applicable section 2.6 transport. For WDM, land the transport PDO and winhid INF pairing with the record 0008 section 5.2 planner and package wiring. Run the runtime discovery, operation, lifetime, delayed-Collect and peer gates before the target handover. |

### Mapping assertions (0007 sections 10.5, 12 and question 36)

Initialize the flag on every return. Track issue as proved none,
issued, or unknown; writing the first controller command counts as
issued. Native -2 and -3 must only describe pre-issue failures on
this path; post-admission revocation is identified separately.

| Native result or provider observation | Logical result | NoBytes |
|---|---|---|
| -3 (BUSY) | NOT_READY (-23) | 1 |
| -2 (NOT_READY) | NOT_READY (-23) | 1 |
| Revocation before any command | NOT_READY (-23) | 1 |
| Revocation after issue or with unknown progress | NOT_READY (-23) | 0 |
| Ordinary -1 | ERR (-21) | 0 |
| Success, including short successful read | OK (0) | 0 |
| Explicit typed completion, defer, or failure of the new operation | Matching logical code | 0 unless a failed transfer has an explicit pre-issue guarantee |

Reject inconsistent native -2/-3 with issued or unknown progress in
the fixture. Identified revocation takes precedence in the provider.
Neither the flag nor pending/deferred implies a valid target. Wait
for live readiness, or rediscover and reopen after loss. Retry a
request only with the flag or device-specific recovery establishing
replay safety. Pass the flag through the winhid xfer and poll hooks.

## 4. Acceptance

Compile each public header first and alone from a C89 consumer
translation unit. Use the production build and ABI test entry points
for the flat register ABI and legacy NT x86 and WDM x86/x64 checks.
Use public kit headers on NT builds and explicit kit ABI types in
host fixtures.
Assert sizeof, alignment and offsetof for every public record, nested
record, union and member, including every callback slot. Use C89
negative-size-array assertions. In 32-bit NT ABI fixtures select the
native eight-byte alignment for ULONGLONG. Compile under an outer
incompatible pack and check restoration. Compare with untouched baseline objects.
Call every slot across separately compiled objects, including flat
register calls, NT BOOLEAN outputs, native enum and union projections,
and the kit INTERFACE callbacks. Fixture success does not replace a
production ABI check.

Expected sizes in bytes are 240 for flat acpi_hidi2c and 34 for its
resource element. Inventory entry is 248, i2c_client 20, v1 44 and
v2 84. The flat first slot is at 8, the suffix begins at 44,
and logical_acquire is at 80. The flat acquisition reply is 16 bytes
with Size, Version, Bus and Drop at 0, 4, 8 and 12. NT AML_I2C_RES is 80,
AML_GPIO_RES 44, AML_CRS 748, I2C_METHOD_RESULT 752, I2C_TARGET_INFO
52. Native and logical tables start slots at 8, stepping by pointer
width, and total 60/112 on x86/x64. WDM Header is 16/32, Bus starts
at 24/40 and the native wrapper totals 84/152. The logical WDM wrapper
has the table pointer at 16/32 and totals 20/40. The legacy logical
reply has Size and Version at 0 and 4 and pointers at 8 and 12,
totaling 16 on x86. Logical candidate and
target info are 24 and 12. The pcidev record is 36 bytes. Derive all remaining offsets from
the outlines and confirm them against kit and baseline evidence.
For SMBus runtime v1, inventory is 12 bytes, request and reply each
8/16 bytes on x86/x64. Table slots start at 12/16 and total table
size is 56/104. The acquire reply has pointers at 8 and 12/16 and
totals 16/24. The WDM wrapper has Bus at 16/32 and totals 20/40.

Compile and link both public table validators with multiple caller
translation units and a single plat_i2c_validate.c object per image.
Exercise both public validators with a null header, short fixed header
(where the transport supplies a byte count), wrong version, short
advertised size, and each required slot missing. For the logical
validator test Size greater than Returned and accept a complete larger
same-version table. For the flat validator accept 44 bytes for v1 only,
reject 80 bytes for v2, require logical_acquire nonnull at 84 bytes,
and accept an extended same-version table. Use memory guards to prove
that short tables never cause a suffix read.

Check lookup returns and service/register preservation with absent
providers, short/extended tables, wrong version and missing slots.
Prove DOS refuses an absent bus import before copy, init or registration
and patches a nonzero data pointer on success. For PLAT.386 test an
unmapped and a partly mapped fixed header, a mapped header with a partly
mapped or wrapping advertised extent, and null, unmapped and
non-callable required pointers. Verify refusal before retaining the
table, including a mapped data pointer or a code pointer into another
VxD's image. Verify the image pin on success. On PLAT.VXD, PLAT.386
and the DOS core test provider absent, short table, unregistered or
unpinned client, null reply and logical acquisition success followed
by unregister and Release. Assert failure with a supplied reply
clears it and leaves the pin and snapshot count unchanged. Assert
the image remains pinned through cleanup.
On each image reject a logically acquired table with bad Size,
Version or a missing slot, and one with Release outside the callable
range. Test an unmapped advertised extent on PLAT.386. Check the
flat reply's Size, Version, Bus and Drop, including refusal to call
a null or out-of-range Drop in a reply fixture without ownership.
Reject via the reply Drop and assert it leaves no acquisition pin
and no occupied snapshot slot. Require zero calls through the
rejected table and immediate capacity reuse with a fresh cookie.
Repeat with unregister and generation invalidation racing validation.
Keep other acquisitions live and verify their references are unchanged.
Assert each acquisition is cleaned up once.

Exercise legacy NT and WDM logical acquisition with wrong requestor
mode, identity, version and size, absent/stopped providers, failed
publication, concurrent stop and final release. Test the exact x86
legacy reply count, wrong Size and Version, and Drop on failed table
validation. Compile the public NT client source with only include/
and kit headers on the path. Link both opens, NtI2cClose and
I2cBusValid with the public table validator object. For WDM inject both InterfaceDereference and Release
cleanup paths for the same acquisition in both orders. Assert the
ownership field permits one provider decrement and other references
stay live. Prove native queries
still return their original v1 layouts. Test WDM child scope and
child-first orderly removal, and late calls and retirement after
forced loss on both NT paths. Run the 0007 section 10.5 Evaluate matrix
through native and logical bindings, including zero AML execution for
both WDM _INI projections on raw and AML targets.

Exercise transfer forms at distinct speeds, fallback reservation,
detach during setup and transfer, short reads, split/inline poll,
and lock/drain ordering. For DesignWare reject missing bytes and
premature STOP, drain a final RX byte arriving after the initial drain,
and verify abort and disable after deadline, revocation or a stalled loop
leaves the controller holding the bus. Exercise both speed budgets just
before and at expiry, including the ceiling, and verify peer use after
recovery. On flat hosts replay the old inventory entry
and its evidence after suspend/resume with the same native bus handle
and a byte-identical fresh native entry. Reject the replay before
preparation or hardware access and accept fresh evidence. Across both
logical bindings change generation between inventory indices while
keeping Total equal. Require NOT_READY with cleared outputs, discard
the partial list, release the binding, acquire a new one and enumerate
from index zero. Repeat across the final
index and end response, and cover the live and invalidated empty cases.
Open two concurrent logical bindings for one registered flat client
on each flat image. Verify distinct cookies, foreign evidence and
token rejection, and independent retirement. Hold an open target
across final Release of its logical acquisition and verify the target
can still transfer and Close with its own owner reference and generation.
Verify both bindings hold independent pins. Exercise the four-snapshot
bound with mixed direct and logical use, fifth-acquire failure, and
reuse of capacity with a
fresh cookie. On logical and suffix paths close a target, open another
and call through the stale token. Assert NOT_READY, inert void calls,
no hardware access and no effect on the live target. Inject allocator
exhaustion and assert cleared outputs and no reuse.

Run the result matrix through the pure helper and the pinned client.
Inject revocation after a traced controller command write, and check
that the provider and pinned client observe NOT_READY with NoBytes
clear, Used zero where present and discarded output. Verify no automatic
replay, including after reacquisition. Separately revoke an admitted
request before its first command, assert no issue and NOT_READY with
NoBytes set, and distinguish this trace from the native -2/-3 admission
failures.

For SMBus check config widths, denied writes, zero late accesses,
Smbus=0, unwind and retained exclusion at the original tuple. Check
OpenHost and HandBack on each family with correct, mismatched,
missing and revoked claim sources, wrong context, and an outstanding
transfer or incomplete restore. Assert token/window retirement and
retained exclusion. Under a valid grant test i801 offset 0x02 with
START clear/set, protocols 0x14, 0x18 and 0x1C versus BYTE 0x04
and BYTE_DATA 0x08, LAST_BYTE 0x20 with and without START, and
E32B clear, set or unknown. Include the same values at a different
offset. Cover each no-buffer PCI ID and verify no AUX_CTL access
on that silicon. For every PIIX4-style/FCH profile test START clear
and set for 0x14, 0x18 and 0x1C, byte and byte-data START, and
ensure offset 0x0D has no E32B effect. Assert DENIED for paced i801
0x14 START and UNSUPPORTED for 0x18/0x1C START on each family,
with zero controller writes on refusal. Verify setup, buffered and
non-block vectors pass the predicate. For PlatSmbPacedBlock
measure START-to-first-service and inter-byte timing. Verify one-byte
LAST_BYTE and terminal completion. With wire count 8 and ReadCapacity
3, require service of all eight data bytes through terminal completion,
only the first three bytes copied, intact destination guards, OK,
WireCount=8 and Used=3.
Inject masked entry, a refused deadline section, BYTE_DONE exactly
at the deadline and after it, a
clock frozen before START and one that stops right after START while
the bus runs on, close and withdrawal before START and during service.
Assert that START, every byte service and every KILL for a missing
byte run inside the section and no other hook runs there, that the
clock-low time per byte stays within one bound, refusal before START
when the section or clock cannot be set up, at most 32 byte waits and
one terminal wait, KILL inside the section for a missing or extra
terminal event, bounded abort under live authority, and zero
hardware access after forced withdrawal. Verify termination with
frozen time and retained exclusion when unwind is unresolved. For i801
HOSTC assert the write happens only while this host holds INUSE, a
bounded wait and BUSY with retention for a foreign holder, the release
after the write and the decode restore after the release. On WDM
surprise-remove a retained i801 and a retained PIIX4. Assert no
allocator report, one removal log per function, NOT_READY on rebind,
an independent image pin for each controller and vetoes of query-stop
and query-remove with the function started and the image stopped.
Start and remove a peer during the unlocked FCH discovery report.
Verify that the first pass leaves the claim staged and the next
service pass reuses the claim and admits the candidate. Detach the
candidate during the report and assert that the worker drops the
accepted claim and frees the owner. Refuse the full claim after
accepting the provisional claim. Assert that initialization waits
for the drop and then skips
the refused candidate without repeating the report. Repeat with a
STOP/START after cleanup and verify admission on the fresh START.
Enter D3 during the provisional report and verify admission after
claim cleanup and D0. After removing the FDO, refuse an empty report
and check that the accepted claim and owner remain with a temporary
reference. A successful retry releases all three and permits unload.
Exhaust cleanup before image initialization and verify that a stable
peer binds, the last claim and unload pin remain, a second FCH owner
is excluded and one diagnostic is logged.

Exercise FCH admission and retention with these fixtures.

(a) Cycle D3/D0 during the discovery report and change the decode base.
Verify that admission defers initialization, the worker drops the
claim, and only the restaged tuple reaches Bind on the next pass.

(b) Repeat the changed-base D3/D0 cycle while the staged claim waits
for the start barrier. Verify the drop and restage before Bind.

(c) Cycle D3/D0 with unchanged facts. Verify admission in the same
pass with no restage or extra report.

(d) Change the PCI command during the first accepted report. Verify
that the owner stays unpinned and unretained, the drop barrier holds
peers until the empty report is accepted, and acceptance frees the
owner, releases the reference and clears the FCH owner exclusion.

(e) Lose PCI identity during an open provisional lease whose unwind
cannot be verified. Verify terminal retention of the accepted claim,
an unload pin and admission of a stable peer.

(f) Change the LPC IMC bit before admission. Verify the drop and
restage before Bind.

(g) Return 0xff for the indexed PM selector just before admission
while leaving the decode base readable. Verify that admission defers
initialization, the worker drops the accepted claim, and the next
pass restages and admits once the selector is readable again.

(h) Return 0xff for the indexed PM selector during live access.
Verify revocation, retention of the accepted claim and an unload pin.

(i) Return 0xff for both PM selectors from discovery onward. Verify
refusal with one diagnostic for this START and stable peer binding after
the drop without rediscovery or another diagnostic.

(j) Return enabled on the first MMIO selector read and 0xff on a repeat
within the provisional claim. Leave the indexed selector usable. Verify
that discovery reads the MMIO selector once and admits the MMIO claim
alongside a stable peer.

(k) Stop a staged FCH function while a peer is waiting to START. Verify
that the retiring owner is transient and the peer starts after the drop.

(l) Make the MMIO selector readable during each provisional probe and
unreadable at each admission. Verify that the function is refused for
this START after exactly two failures, both claims drop without
publication, and a stable i801 peer starts. Verify that a fresh START
resets the admission failure count.

(m) Change PCI identity after the report comparison and before
OpenHost creates a token. Verify transient cleanup without retention
or an unload pin, and that the empty report clears FCH owner exclusion.

With decode turned off by a checked write, assert the HOSTC exchange turns
it on and puts it back.

In K, exercise absent and late provider, wrong discovery identity,
version, extent, callable range and slot validation with acquisition
unwind. Test controller and port scope, offline inventory, stale
generations, span and address validation, every transfer operation,
short-capacity status, and foreign or retired handles and tags.
Delay Collect past wire completion and verify traced START-to-first
service and inter-byte timing are independent of collection. Exercise
inline and queued Start, pending Collect, completed-result retry
after invalid arguments, and one-time consumption. Test callback
replay, unregister/drain, suspend/resume, orderly stop, forced loss
during service and late software-only cleanup. Check zero late
hardware accesses, pin balance and unresolved-claim exclusion.
Verify WDM query veto separately from actual stop and power and
complete the paired peer and input coverage in section 2.6.

Compile consumers via old and canonical include paths and trace which
header resolves. Test core.h and plat_smb_bus.h in both orders under
production and LP64 fixture types, including linkage against separately
compiled PCI definitions and stubs. Check exact signatures, unchanged
production symbols and explicit pciraw.h dependencies in B.
Compile acpi.h with only the shared shape dependency and check both
ACPI/I2C include orders. Compile an SMBus consumer with the raw-write
opt-in absent and verify it cannot reference pci_wr8 or pci_enable via
the public declarations. Audit the source binding's link map and
object references for each family. Only the scoped adapter object may
import pci_wr8 or pci_enable within that binding.
Run src/host/9x/test/test.cmd and src/host/nt/test/hosttest.py with their
applicable lifecycle, loader, link, AML, I2C, SMBus, WDM and boot-image
fixtures and the NT MMIO width audit. NT input fixtures are in winhid.
Update wiring and explicit provider size checks only for the affected
publication. Preserve
0007 section 11 baselines, imports, map and resident budgets. Retain
0006 section 7 interim routes through step 1c. Skips leave gates pending.
The 9x SMBus pointer route in src/smbus/smbtp/smbtp.c, linked into
PLAT.386 and PLAT.VXD, is such an interim route: it keeps its 0006 register access
until step 1c, and the 9x SMBus grant owners under section 2.5 are
winhid's RDCHID.VXD and RDCHID.386.

Exercise record 0008 Setup pairing with the prefix-only and
suffix-bearing version/word pairs in section 2.4. Inject a missing
bit in a version-matching suffix candidate and a set bit in a
prefix-only file-version candidate. Check DOS loader/core skew and NT legacy
versus WDM provider rows. Assert refusal before writes for a dependent
winhid build without its required binding, acceptance with the verified
provider, and preservation of existing pairings for v1-only clients.
Assert Setup applies the ownership tests from 0006 and 0008 with the
new bit set and that the bit is clear on each prefix-only build.

ACPI identity query (L). On PLAT.VXD, PLAT.386 and the DOS core, with the same fixture tables giving the same ids on every image, check: Name String, EISAID and Integer values; Return("ELAN0501") and Return(EISAID) Methods with RETURN; an Intel-style TPDx node with an If/Else _HID Method, a Method _STA and a literal _CID PNP0C50 (METHOD flags, Kind HIDI2C, CidCount 1); a node whose only PNP0C50 is inside Method branches and that has no resolved _CID (Kind HIDI2C, CidCount 0); a placeholder Name(_HID) with an _INI Store (WRITTEN, empty Hid); a ThinkPad-style keyboard node whose Method _HID returns PNP0303 in one branch (Kind KEYBOARD, empty Hid); a vendor _HID with a PS/2 _CID; a disabled PNP0C50 node; _CID Packages with more than four ids; no _STA (STA_DEFAULT, 0x0F); a QWord _STA, as a Name and as a single Return, with a zero upper DWORD (low 32 bits, LITERAL or RETURN) and with a nonzero upper DWORD (Sta 0, no value flag); a held live Bus with a Key that binding listed and a nonzero Snapshot (ERR, output unchanged); a _CRS Method with one inline Buffer route and one branch returning a named or computed template (ControllerPath of the inline route, AMBIGUOUS); a readable FADT whose X_DSDT is above the flat range with a zero 32-bit DSDT pointer (Complete 0); STA_EVALUATED never set; dotted paths of 59 and 64 characters (around the flat reader bound) and of 124 and 129 characters (all listed; cut with PATH_TRUNCATED only at 129), two deep nodes whose cut paths would match (both listed), and a cut ControllerPath; through acpi_input_nodes, controller resolved, unresolved and ambiguous, including a node whose routes name two distinct resolvable controllers (ControllerPath of the first, CONTROLLER and AMBIGUOUS), a first route that does not resolve before a later one that does (ControllerPath of the later route, CONTROLLER and AMBIGUOUS), for a candidate row the route it is bound by (section 2.8) and never AMBIGUOUS, and, also through acpi_input_nodes, a record dropped for a ResourceSource longer than the legacy limit or for a fifth distinct resource after the legacy reader's address and path deduplication; probed entries (NO_NODE); both key forms, including a binding kept only by open targets, a binding whose snapshot was invalidated, a foreign binding, an unlisted Id, stale and foreign cookies and Snapshot 0 (NOT_READY, no snapshot created); END past the last entry and node; the 32-node limit with Total and Complete, Total saturating, a DSDT and 24 SSDTs (Complete 0), an unmappable DSDT or SSDT, a found RSDP that cannot be mapped, an EBDA or BIOS search region that cannot be mapped with no RSDP in any readable region (Total 0, Complete 0), and an RSDP whose root table cannot be mapped (Complete 0), no RSDP at all (Total 0, Complete 1), a DSDT and 23 SSDTs among other root entries (Complete 1 when fully walked with at most 32 nodes), identity unchanged after a provider suspend and rediscovery, through fresh direct and logical snapshots, including a rediscovery that assigns a record a different ordinal, with the pre-restart direct cookie and logical acquisition kept across the catalog switch and both returning NOT_READY afterwards; a firmware row without first-scan evidence (index FFh: NO_NODE, Kind HIDI2C) and an index slot left from a cleared bank never read as entry 0; an unreadable root-entry header, an XSDT entry above the flat range and an unreadable FADT (Complete 0); a correlation fixture where the identity walk meets a deep HID node before a retained one; a Device body with two _HID Names, the first decoded by name_id; a zero DWord _HID Name (@@@0000 with LITERAL, equal to the inventory hid); a first _HID Name holding a non-DWord Integer followed by a decodable definition (empty inventory hid and empty query Hid, no HID value flag, no fallback), and the same Name with a writer (WRITTEN); short Size and NULL outputs; Hid equal to the inventory hid under HID_LITERAL for a Name in the Device body, and a Scope-only Name (LITERAL, inventory hid empty); a writer other than Store (for example Increment or a Target operand) giving WRITTEN; identity allocation failure (both calls UNSUPPORTED, logical acquisition unaffected); a firmware record projected as several logical candidates (each maps to the same identity entry); for each non-ERR result, Size and Version written, the fields that result defines filled and every other field and padding zero, and for ERR every supplied output unchanged byte for byte; a direct Key above FFFFh whose low word is a valid index (ERR); I2C turned off (PS/2 nodes still listed). Check the struct i2c_bus_if_v3 layout (92 bytes, pack 4) and PLAT_ACPI_IDENT (328 bytes), that the v2 layout and need_v2 are unchanged, that i2c_bus_if_acpi_valid refuses a missing slot or a short extent, that a suffix build without the bit advertises 84 bytes, that the bit is set only with SUFFIX and both slots, the Step A and Step B PLAT.VXD words, the DOS words for the new pair (8000007Fh), a suffix-only core (8000003Fh), ACPI_IDS without SUFFIX and an absent field (8000001Fh) and an older PLATDRV.SYS with the new core (8000003Fh), and that an old client validating v2 on a 92-byte provider accepts it and sees every v2 offset unchanged with Size 92, that exact-size host fixtures expect 44 for a prefix-only build, 84 for a suffix build without ACPI_IDS and 92 with it, the offsets 84 and 88 of the new slots, and NO_TARGET past the end. The NT checks come with the NT amendment at J. Measure fixed data, the requested payload of each start-time allocation and the core pool consumed against section 2.7. Measured with L: each image adds 32 bytes of writable fixed data beyond the 8-byte object growth; the three start-time allocations request 6,144, 12,960 and 139,264 bytes, the last released after the first scan; the DOS core uses 245,760 resident bytes including its 16 KiB tables, PLAT.386 237,568 locked bytes and PLAT.VXD 262,144 locked bytes (229,376, 221,184 and 245,760 before L). The Open Watcom worst-case stack bound of collection, from the collector's return address with 64 bytes for each library leaf, is 984 bytes in each image (PLAT.386 and PLAT.VXD link the same object). modtest --i2c generates the timing fixtures and acpiidtest runs them by default: a realistic set of 263,514 bytes of AML in 12 tables (PCI-like Devices with Methods, OperationRegions and Fields, SSDT-style Scopes reopening them, Aliases, and 12 HID over I2C nodes with _CRS routes, one through an Alias, and named Stores, one per node pair through an Alias; Complete 1, 147,083 term visits and 29,466 index lookups of 1,119,592); the same set with a table holding one Alias and 8 PNP0C50 nodes of 10 named Stores each (Complete 1, all 20 nodes, 149,654 visits, 31,001 lookups); 66,000 references to a root Method from 45 nested Devices (264,421 bytes), 3,000 chained Aliases with routes and writes through them (262,144 bytes) and a crafted table of calls and Alias-redirected writes 46 levels deep (263,270 bytes), the last three ending at the work bound (Complete 0). On the host each must finish within three times the legacy discovery cost of the realistic set plus 1 ms, and the realistic sets may use at most twice their term visits and index lookups above; they took 6.3 to 7.1 ms for both realistic sets, and 9.4 to 11.0 ms, 19.5 to 21.1 ms and 9.4 to 10.2 ms for the three bounded cases, against 10.9 to 11.7 ms for legacy discovery. A replay of an outside q35 DSDT under distinct scope names (286,104 bytes, Complete 1, 213,430 visits, 55,024 lookups) is an optional extra case and took 8.6 to 10.2 ms against 213 to 225 ms for legacy discovery. Budget: L is accepted as an increase under record 0007's budget rule, equal to the measured growth: DOS core +16,384 resident bytes, PLAT.386 and PLAT.VXD +16,384 locked bytes each, plus the 139,264-byte temporary scan scratch. Discarding the start-only collector code after the first scan is not practical now: the first scan runs at Configuration Manager start and again after a pool restart, and the DOS core has no discardable segment, so it would need a new mechanism.

## 5. Request to the rdc-winhid maintainers

Move src/platform.commit, src/include/platform-files.txt, -PlatformDir
resolution, include search order and pin checks together for each
delivery. Pin the public files used from section 1. Keep exact checkout
revision, pinned contents, required files and clean referenced
directories enforced (winhid 0001 section 7.3, 0012 section 6 and 0012e
E.4). Rebuild NT, VxD, enhanced-mode and legacy DOS paths with the
new pin. Keep the VxD staged PCI objects and enhanced-mode read16
dependency in the manifest.

For slice J, the pin bump replaces src/host/nt/i2cif.c in the winhid
NT client build (RDCHIDI) with include/i2c/nt/i2copen.c and
include/plat_i2c_validate.c. Add src/common/acpiident/* and the NT
reader files it needs (src/common/winusbnt/acpi.c, acpi.h, aml.c and
aml.h) to platform-files.txt. Legacy NT serves 0x802 in a limited
form, providing Inventory and the candidate Id used as the identity key.

For task 8.33, adopt the claim-checked source binding and its scoped
adapter. Take struct pcidev and PCI_BDF from plat_smb_bus.h in
src/core/{i2chid,ps2,smbus}/dos9x/test/tp.h, or assert layout equality
against the public declaration for every retained fixture copy.

For task 8.34, move flat consumers to include/i2c/9x/i2cif.h and
obtain PLAT_I2C_BUS through the validated provider logical_acquire
slot and its versioned reply. Verify Drop in the provider's callable
range and use it to unwind a rejected table. Use Release after
successful validation. Build the public C89 validator source once per
client image that uses it. Move the legacy NT client to the public
NT open source and canonical headers. Remove private NT platform
sources and headers from the winhid build and pin used for the
open/validation path.
Use the public WDM logical wrapper and release rules. Declare the
required binding in the pairing manifest under record 0008. Keep
the interim same-core DOS owner and pump wiring until the service
and resident ring delivery pass their replacement gate.

For the ACPI identity query (slice L, record 0016), a WRITTEN flag
(PLAT_ACPI_HID_WRITTEN, PLAT_ACPI_CID_WRITTEN, PLAT_ACPI_STA_WRITTEN)
means the field's value is unknown: firmware code can change it at run
time. Sta 0 with STA_WRITTEN must not be treated as an absent or
disabled device, an empty Hid with HID_WRITTEN as a device without an
id, or CidCount 0 with CID_WRITTEN as a device without compatible ids.
When the tables contain an Alias, WRITTEN can also be reported
conservatively: Names are not indexed, so a write through an Alias is
assumed to reach the field unless a Device, Method or External stops it
(section 2.7).

Please carry these assertions in the pin manifest and exercise them
through the pinned client (0007 sections 10.5 and 12):

1. Native 9x/DOS NOT_READY (-2) yields logical NOT_READY (-23) with
   NoBytes set. Native BUSY (-3) yields the same result and flag.
2. Revoke after an observed controller command write. The pinned
   client sees NOT_READY (-23) with NoBytes clear, discards output
   with Used zero where present, and performs no automatic replay.
3. Revoke an admitted request before its first command. The pinned
   client sees NOT_READY (-23) with NoBytes set. Assert the zero-command
   trace separately from the native admission failures in item 1.

Align 0012f with these assertions. Amend 0012 section 6 to define
SMBus release-after-use as hand-back to the platform claim owner
under section 2.5 and end adapter access at hand-back or forced loss.
Use sections 2.5 and 2.6 for the before-S3 SMBus agreement under
0007 question 4(a). Establish the I2C pin before S4. A shared source and I2C pin is suitable once both pass their
applicable gates. Deliver the runtime binding ahead of each handover
that keeps a distinct provider.

## 6. Open decisions

- Decide WDM orderly query handling under 0007 question 38 once
  removal and cancel/restart evidence is available. Apply the existing
  query veto and test actual stop and power in the meantime.
