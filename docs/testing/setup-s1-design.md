# Setup S1 design

Companion to design record 0008, sections 2, 3, 4, 5.1, 5.2, 6 and 7.
Identifiers and fixture descriptions below are internal. S1 emits no new
user-facing strings. New frontend wording requires a DRAFT marking.

## Files and C interface

Proposed files under src/common/setup/. Signatures omit parameter names
where the surrounding contract defines them.

| File | Interface |
|---|---|
| setup.h, command.c | setup_parse(input, entry, command), setup_select(command, facts, dispatch), setup_result(results, count) |
| journal.h, journal.c | sj_load(io, workspace, checkpoint), sj_save(io, workspace, prior, next), sj_step(io, workspace, checkpoint, recipe, request) |
| plan.h, plan.c | sp_validate(plan, manifest, inventory), sp_guard(effect, manifest, inventory, direction), sp_verify(effect, manifest, inventory), sp_guard_child(effect, manifest, inventory, direction, index) |
| test/ts1.c, test/test.cmd | Host fixtures, fake I/O and local runner |

Proposed C89 declarations. Each named type is a typedef for a caller-owned
struct, except SEntry, SDirection and SRequest, which are enums.

~~~c
int setup_parse(const SInput *, SEntry, SCommand *);
int setup_select(const SCommand *, const SFacts *, SDispatch *);
int setup_result(const SResult *, unsigned count);
int sj_load(const SIO *, SWorkspace *, SCheckpoint *);
int sj_save(const SIO *, SWorkspace *, const SCheckpoint *prior,
            SCheckpoint *next);
int sj_step(const SIO *, SWorkspace *, SCheckpoint *, const SRecipe *,
            SRequest);
int sp_validate(const SPlan *, const SManifest *, const SInventory *);
int sp_guard(const SEffect *, const SManifest *, const SInventory *,
             SDirection);
int sp_verify(const SEffect *, const SManifest *, const SInventory *);
int sp_guard_child(const SEffect *, const SManifest *, const SInventory *,
                   SDirection, unsigned index);
~~~

The public sj_save call provisions only Idle checkpoints, with no prior
checkpoint or an Idle predecessor. Use sj_step for transaction transitions
so that admission, effects, proof and recovery checks precede their saves.
Parse, selection, journal and schema use distinct
internal status enums. setup_result returns the section 2 exit code.
Inputs and output structures use caller-owned storage. A span is a
pointer and unsigned length, with checked limits at the call boundary.
No allocation, packed structs, native-width disk fields, varargs or
unaligned casts. Require CHAR_BIT == 8 and a 32-bit unsigned type
selected at compile time from unsigned int and unsigned long using
limits.h. Use bytewise encoding and 32-bit checked arithmetic for disk
offsets. Convert operands to an unsigned type before shifting 16-bit
fields, including each input byte widened to unsigned int before
assembly. Use the selected 32-bit unsigned type before shifting 32-bit
fields or CRC values. Each buffer fits in one segment, with the record workspace at
most 4096 bytes. Keep large workspaces off the 16-bit stack.

Journal adapters implement these callbacks over one opaque context.

- read(ctx, object, offset, buffer, length) and size(ctx, object, out).
  Distinguish missing, short and unreadable. Readback checks exact size and bytes.
- write(ctx, object, offset, buffer, length), barrier(ctx, object) and
  namespace_barrier(ctx). The caller holds one writer lock through live
  checks and writes. Normal saves write existing fixed-size objects.
- ensure_pair_dir(ctx, slot) and ensure_slot_object(ctx, slot, object,
  length) provision the fixed names under the bound target, for initial
  provisioning and permitted slot repair. An ensure call may create a
  missing entry or reuse an existing entry whose identity and layout it can
  verify. The object call may finish sizing a verified partial creation.
  Newly allocated bytes read as zero. It preserves an existing correctly
  sized object. Report foreign or
  uncheckable entries as failures. Success establishes the expected type,
  identity and, for files, size in the working namespace. Durability
  requires object barriers for file contents and namespace_barrier for
  the directory, file entries, sizes and allocation metadata, followed
  by durable readback of identity and size. The adapter must preserve
  access to the selected pair and recipe through every repair cut,
  including a tear in shared parent or allocation metadata. If that
  isolation cannot be guaranteed, refuse repair before mutation. The
  isolation refusal does not apply to initial Idle provisioning, which
  has no live transaction pair or recipe to protect.
- inspect(ctx, step, observation), change(ctx, step, direction) and
  effect_barrier(ctx, step) for sealed recipe primitives. Inspection
  classifies exact before, exact after, recognized partial or foreign/
  unreadable, and returns an evidence reference. The barrier covers data
  and namespace or other persistent metadata touched by the step.
- observe(ctx, gate, evidence) supplies fresh publication, boot, live
  verification and retirement evidence. now(ctx, tick) supplies a
  session-local monotonic tick for bounded polling. It cannot authorize a
  boot or transition. Identity and effective readback authorize them.

The fake separates volatile bytes and namespace from durable state. It
supports interruption before/after calls, prefix or mixed writes,
partial directory and file creation, short reads, dropped barriers, and
a crash that discards volatile state.
A dropped barrier can report failure or be exposed by durable readback.
A real adapter must establish the barrier contract even if ordinary reads
hit cache. A silently ineffective barrier with cache-only readback is
indistinguishable from success in S1 and fails filesystem admission.

## Commands and results

Input is a bounded token vector plus the original byte span following
/O, if present. The entry adapter handles platform quoting, retains
spaces in paths, and supplies the raw tail for DEVICE validation. DOS
uses its length-delimited command line. Match switch names and enum
values with ASCII case folding. Preserve path and option bytes.

- Common flags are /LIST /YES /UNATTENDED /NOPAUSE and /LOG path.
  /LOG consumes exactly one nonempty path token, quoted if it contains
  spaces. A missing or switch-shaped operand is a syntax error.
- Operation is install by default, /UPGRADE or /UNINSTALL where the
  entry permits it. Real-DOS PLATUNIN implies /UNINSTALL. Continuation
  is one of /RESUME /VERIFY /RECOVER and uses the recorded operation.
  An explicit operation on continuation must agree with the record.
- Selectors are /W:dir, /MODE:DOS|REAL|ENH and /BOOT:X: (ASCII drive
  letter). Real DOS and its workers use these selectors for the DOS
  and early Windows routes. Online 9x uses the running tree, with
  /W accepted in the DOS box only if it resolves to that tree. NT
  uses the running installation and native architecture. A real-DOS
  9x continuation uses the recorded /W target without an early Windows
  mode. /MODE:DOS excludes /W. Early Windows requires /W and REAL or
  ENH. ENH permits discovery and refuses Step A changes.
- Component pairs are /I2C|/NOI2C, /SMBUS|/NOSMBUS,
  /PCIRELOC|/NOPCIRELOC and /DOS|/NODOS. Store omitted, selected and
  deselected separately. Omitted upgrade choices retain the recorded
  values. /DOS and /NODOS require an eligible 95/98 profile. Me manifests reject the offer. Other choices must pass the family and manifest checks.
- DOS /Y aliases /YES for one target. /NOWIN aliases /MODE:DOS on
  install. /NOPS2 is accepted as a no-op by DOS PLATINST and the
  online 9x entries, including the DOS box. /K is limited
  to real-DOS or early Windows removal and requires proven publication,
  handback, dependencies and inert retained files.
- /O is a terminal switch for a route with a DEVICE option tail. It
  consumes the remaining bytes as a nonempty tail. Setup switches
  cannot follow it as commands. The route validator must check the
  effective loader tokens and full 95-byte tail, including inherited
  options and 23-byte chunk behavior. A continuation may not change
  the recorded choices or tail.
- Technical parser choices accept "-" as a switch prefix equivalent to
  "/". After successful syntax validation, /? prints usage and returns 0
  with no other action. /ALL is a syntax error and returns 1.
- Reject bare operands, opposite values in one pair and duplicate
  semantic switches after alias expansion. This includes /Y with /YES,
  /NOWIN with /MODE:DOS, and explicit /UNINSTALL with PLATUNIN. Reject
  unknown switches, /FORCE, /REBOOT, conflicting operations, multiple
  continuations and /LIST with any continuation. Bytes consumed by /O
  are exempt from setup switch checks and must pass DEVICE validation.

Order before write access

1. Parse the entire command and reject entry-inapplicable syntax.
   Dispatch valid /? before target selection.
2. Select preview for /LIST before acting on /YES, /Y, /UNATTENDED
   or /LOG. Resolve canonical identities, including short aliases,
   before online inventory. Any real-DOS apply with /UNATTENDED, /Y
   or /YES skips the target prompt and requires /BOOT:X:. Interactive
   apply can prompt for a target. After the prompt, select again with
   the chosen boot drive. The prompt dispatch's result 0 is internal.
   Continuation can use the recorded drive. Any pre-lock journal read
   is advisory, for preview only.
3. Preview reads inventory and pending state and reports prerequisites,
   work, phase and the exact recorded next command on stdout. A valid
   preview returns 0 even for an unverified or failed trial. Syntax
   and target-selection failures still return 1. Preview opens no
   writable log or writer lock, launches no worker and writes no state.
4. For apply or continuation, take the writer lock and repeat sj_load
   under it. Bind a continuation to the sole record, comparing operation,
   generation, canonical target (boot volume and installation), phase
   and worker again against the requested continuation and any advisory
   snapshot. A stale or ambiguous binding refuses before writes.
5. Apply requires a determinate admitted plan. Check competing owners
   and incomplete stand-down first and return 5 before any outage prompt.
   Check choices, effects and exact inverses under the lock. Require proof
   that the keyboard and pointer independently survive every apply,
   including when no outage warning is due. At the outage warning require explicit
   input confirmation even with /YES. Missing or unconfirmed input,
   including /UNATTENDED at the warning, returns 1 before writes. Log
   only filtered target, actions, pending work and result, separately
   from recovery. Unexpected OS prompts enter recovery. /NOPAUSE skips
   the final wait. Restart requires separate interactive consent or
   unattended caller action.

Retain each target's code and changed bit, including changes already
made for that transaction on retry. Fold by testing 2, then 4, then
any changed with a restart result (3), then 5, 1, 3 and 0, in that order.
The changed bit is ORed across targets for the third test. Codes
2 and 4 include residual work and staged handoff respectively. Code
3 may also reflect an existing restart requirement with no changes.
If one target changed without requiring restart and another was refused,
the fold can return 5 or 1. The per-target report identifies the changed
target and its result. Empty fold is 0. Preview bypasses the fold.
Forward the actual worker code to the caller, including DOS ERRORLEVEL.

## DOS and 9x journal format

Each recorded target has two fixed pairs. JNL0\SEL.DAT and JNL1\SEL.DAT
are the 32-byte selectors S0/S1. JNL0\REC.DAT and JNL1\REC.DAT are the
4096-byte record banks R0/R1. Each pair lives in its own FAT subdirectory
with these fixed 8.3 names. Optional 95/98 DOS startup and its Windows
changes form one target and one recipe, with atomic commit and reversal
in the same journal.

Offsets are decimal. All integers are unsigned little-endian. Reserved
fields and bank padding are zero. CRC-32/ISO-HDLC uses a 16-entry, 64-byte
nibble table, reflected polynomial EDB88320, initial and final XOR
FFFFFFFF, and check value CBF43926 for 123456789. It detects accidental
corruption. Ownership and trusted object identity come from separate
checks.

| Selector offset | Bytes | Meaning |
|---|---:|---|
| 0 | 4 | ASCII PSJS |
| 4 | 2 | Version 1 |
| 6 | 2 | Slot size 32 |
| 8 | 4 | Sequence, starts at 1, never wraps |
| 12 | 4 | Bank index, equals physical slot index |
| 16 | 4 | Record used length |
| 20 | 4 | Record CRC from header |
| 24 | 4 | Reserved |
| 28 | 4 | CRC of selector bytes 0 through 27 |

| Record offset | Bytes | Meaning |
|---|---:|---|
| 0 | 4 | ASCII PSJR |
| 4 | 2 | Version 1 |
| 6 | 2 | Header size 32 |
| 8 | 4 | Used length, 32 + payload length |
| 12 | 4 | Sequence, equals selector sequence |
| 16 | 4 | Bank index |
| 20 | 4 | Transaction generation, zero for Idle, otherwise nonzero and stable through retry |
| 24 | 4 | Payload length |
| 28 | 4 | CRC of used bytes with this field set to zero |

| Payload offset | Bytes | Meaning |
|---|---:|---|
| 0 | 1 | Operation, 0 Idle, 1 install, 2 upgrade, 3 removal |
| 1 | 1 | Phase, 0 through 7 as below |
| 2 | 2 | Primitive count N, at most 256 |
| 4 | 2 | Prefix cursor k, at most N |
| 6 | 2 | Flags, bit 0 active forward step k, bit 1 admitted handoff, bit 2 old menu choice retained, bit 3 WIN guard retained, bit 4 terminal removal, bit 5 second terminal checkpoint |
| 8 | 4 | Sealed local recipe length, zero for Idle, otherwise 1 to 32768 bytes |
| 12 | 4 | Sealed local recipe CRC, zero for Idle |
| 16 | 2 | Target identity length |
| 18 | 2 | Reserved |
| 20 | variable | 1 to 1024 bytes of adapter-canonical target identity |

All other flag bits are zero. Payload length is exactly 20 + target
length. Target identity binds boot volume and installation/profile. In
the target directory the recipe uses XXXXXXXX.RCP, where XXXXXXXX is
the generation as eight uppercase hexadecimal digits, including leading
zeroes. Verify exact identity and length and stream its CRC through a
fixed-size buffer. The recipe is immutable during the transaction and
binds media, pre-run and original generations, local worker and backups,
ordered effect and inverse descriptors, and boot and cleanup gates. S2
supplies its route-specific representation. Inspect evidence for a
blocked inverse afresh and report expected and observed owners. Preserve
the recipe and referenced evidence while blocked.

Select only complete pairs with valid fields, CRCs and matching records.
Check the full 4096-byte bank on load, including zero padding after the
used bytes. Choose the highest valid sequence. Equal valid sequences
hold as ambiguous. Unknown formats and impossible phase, cursor or flag
combinations invalidate the candidate. A readable but invalid newer pair
cannot supersede a valid older pair. Orphan records cannot authorize
replay. An unreadable selector or bank makes its slot unreadable. When
exactly one slot is unreadable and the other pair is valid, use the
valid pair with the recovery rules below. With a phase 1 through 6
pair selected, a missing alternate directory or object is treated
exactly as an unreadable slot for recovery decisions. Hold if both
slots are unreadable or target identity cannot be checked. For the
selected second terminal checkpoint, an absent recipe is legal only
at the expected deletion suffix below.
That checkpoint authorizes namespace retirement only.

With no valid pair and no recipe, an empty journal or provisioned
objects with only virgin, terminal or Idle-in-progress content can
retry Idle provisioning. Virgin content is missing or zero-filled.
The Idle-in-progress marker is the initial Idle encoding for the
bound target, physical slot and sequence, including any mix of those
encoded bytes and virgin zero bytes left by a torn write. A terminal
bank must validate independently and match the target. Its selector
must be missing, virgin or recognizable as Idle in progress. Finish
the ordered deletion suffix first when a lone second terminal bank
qualifies under the rule below. Otherwise clear verified terminal
banks before writing Idle so a torn write mixes only Idle and zero
bytes. Any recipe or unrecognized, foreign or unreadable content holds
without replay or reinitialization.

Provision the fixed-size objects under the writer lock and flush the
namespace. Write, flush and read back a valid Idle record and selector
in each slot, using sequence 1 in slot 0 and sequence 2 in slot 1.
Both Idle pairs must be durable before the first intent or target
mutation. If provisioning stopped with one valid Idle pair, complete
initialization at the next sequence after confirming the alternate can
be reused. Hold if the alternate is unreadable. Verify any staged
objects under the lock before reusing them.

Before any save or repair, read both slots under the writer lock. Size
and identity checks alone cannot establish that an existing bank or
selector is inactive. A failed or short read of known-size content
blocks reuse until a new selection can read it. Verified missing or
partially sized objects are subject to the recreation rules below.
Save to the inactive bank with a full 4096-byte write, flush and verify
exact readback, then write its selector, flush and verify the selected
pair before proceeding. Fixed sizes avoid FAT chain and size updates
during a normal save. The write can update the inactive pair's directory
entries for timestamps and attributes. Those entries are in that pair's
own directory sector or sectors. Changes to directory contents leave
the parent entries for JNL0 and JNL1 untouched. Flush referenced staging
and namespace changes before intent. While a phase 1 through 3 pair is
selected, make no namespace changes in the parent target directory.
Create recipes before intent and delete them only in cleanup or
retirement. Never overwrite the current pair.
Preserve sequence across generations and refuse exhaustion without wrap.
Before new intent, reserve sequence space for the bounded path through
settlement and any terminal copy.

## Checkpoints and recovery

A primitive has an exact before and after state and an enumerable partial
state, or is split before admission. Each effect and inverse is guarded
immediately before change under exclusion. Durable progress follows
effect barrier and effective readback. Deferral stays active until
effective readback proves completion. Elapsed time or queue admission
alone cannot advance the cursor.

| Phase | Durable meaning and transitions |
|---|---|
| 0 Idle | Generation, operation, N, k, flags, recipe length and recipe CRC are all zero. Identity is present. Idle authorizes completion of provisioning and new intent. |
| 1 Apply | Flush recipe, staging, first originals and separate pre-run backups before intent at k=0. Save active before touching step k. Inspect and apply, flush and read back, then save k+1 with active cleared, including at k=N. A verified deferred handoff saves bit 1 with active set and returns 4. After the k=N save, a separate save enters phase 2. |
| 2 Verify | k=N, active clear. Prove publication before staged restart and verify route and live input after restart. An admitted pending trial saves bit 1 and returns 4. Save phase 4 on successful verification only when the recovery rules below allow commit. |
| 3 Reverse | k counts the completed prefix. If active, first reconcile step k to before, then save with active clear. Restore completed steps in reverse order, using k-1 and saving k-1 only after exact readback. At zero save phase 5 after any required restored live-route proof. |
| 4 Committed | k=N, bits 0 and 1 clear. Read back generation and selector before phase 6. Keep first originals needed for later removal and all references needed by Verify fallback. |
| 5 Restored | k=0, bits 0 and 1 clear. Read back reversal before phase 6. Preserve the restored generation and its references. |
| 6 Cleanup | k=N for commit or k=0 for restore, with bits 0 and 1 clear. Remove only unreferenced artifacts, one guarded and idempotent operation at a time. Keep the worker callable until all restores are accounted for, and retain the checkpoint and its recipe through cleanup. Save phase 7 after readback. |
| 7 Settled | k=N or k=0, bits 0 and 1 clear. A repeat reports the settled outcome or the next owed follow-on. A new transaction increments generation and starts at phase 1 under lock to execute the next owed follow-on, or after resolving the chain. |

Every save checks the phase, cursor and flag transition against this
table. Idle provisioning may save a second Idle pair. Apply may enter
Reverse at its current cursor, and Verify may enter Reverse at k=N.
A fallback in Apply may mark step k active on entry to Reverse. A
fallback in Reverse may save the same cursor after reconciling an
unrecorded active step. The operation, count and recipe remain fixed
within a generation. New intent from Idle or Settled increments the
generation by one, starts at k=0 and carries retained flags forward.
Settled saves in the same generation add retained flags or advance
the terminal checkpoints described below. Predecessor repair writes the
missing lower sequence and preserves the selected phase.

Require 1 <= N <= 256 and 0 <= k <= N for phases 1 through 7.
Active requires k < N and is legal only in phase 1 or 3. Bit 1 is legal
only with active in phase 1 or in phase 2. Set it only after durable
handoff evidence, with an exact next command in the recipe and a
matching cursor in its sealed handoff set. The set consists of distinct,
ordered cursors, with k=N reserved for the trial handoff. After fresh
effective readback of a deferred step, clear active and handoff in the
same save that advances k. This makes consumption durable and prevents
admitting that handoff again. In phase 2 keep bit 1 until commit or
reversal. Entry to reversal clears the handoff bit. Bits 2 and 3
require matching retained-item descriptors in the recipe. Bit 4 is legal
only on a committed removal in phase 7, with bits 2 and 3 clear.
Bit 5 requires bit 4 and identifies the second terminal checkpoint.

An unreadable or missing alternate slot may hide a newer checkpoint.
Treat a truncated bank or selector as missing. Drop bit 1 from the
fallback decision when the alternate is unreadable or missing. In phase 1
or 3 under that fallback, treat step k as active when k < N and
reconcile it by inspection. If reopening selects phase 2 and the
alternate is missing, invalid or unreadable, treat reversal as pending.
The alternate may be a torn reversal, commit or trial-admission save.
A torn save of phase 4 or of phase 2 with bit 1 forces reversal even
with verified trial evidence. Fresh positive proof, including an
explicit /VERIFY, cannot authorize phase 4 in this state. Report
reversal pending with result 4, or result 2 after a partial failure,
and the exact recorded worker and target selectors with /RECOVER.
Retry entry to phase 3 at the next sequence once target identity
and the destination can be checked under lock. Hold with the recovery
references intact if they cannot be checked. Phase 2 authorizes no
inverse, cleanup or retirement of Verify evidence. A valid selected
phase 3 continues reversal. A valid selected phase 4 uses its recorded
commit.

With both pairs valid and phase 2 selected, fresh positive proof permits
saving phase 4 only while no reversal decision is pending. /RECOVER
takes precedence over evaluating positive proof. Failed or missing proof
leaves reversal pending under section 4.1 once proof is due. While an
eligible trial boot is still owed, report its pending gate unless
reversal has been requested. An owed trial requires verified publication,
a matching sealed cursor and the exact command from the recipe. When
any of these are unavailable, hold with result 1, no next command and
the checkpoint and evidence preserved. Enter reversal by saving phase 3 at k=N
with handoff clear. Keep the decision latched across save retries under
the same process and lock, even if readback still shows both old pairs.
Acknowledge reversal only after durable readback of phase 3. A cut
before any durable change can leave both old pairs intact and carries no
durable reversal decision. On that reopen require an explicit /VERIFY
with fresh eligible live proof to commit. Guard each inverse again
before writing and preserve the recovery references when blocked.

Phases 4 through 7 continue with idempotent successors. The next save
targets the other slot and a verified rewrite restores the pair. Each
acknowledged save allows at most one checkpoint's worth of mutation
before the next save goes to the other slot.

After an unacknowledged save, stop mutation and reopen durable evidence
under the writer lock. If the intended new pair validates and matches
the attempted save, the forward path can continue only within the same
process and uninterrupted lock. Otherwise an interrupted forward apply
or failed continuation before commit saves phase 3 before inverse
writes. An explicitly admitted pending handoff or verification can
continue under its recorded gate after revalidation, subject to the
fallback rules above. Inspect actual state before resuming any effect.
An inverse already at before needs only flush, readback and checkpoint
advancement. Foreign or unreadable effect state holds at the current
step without mutation. Report pending work or partial failure per
section 2 and retry after the prerequisite clears. Keep exact original
absence as well as bytes.

Before retiring any artifact during cleanup, require both slots to
carry the outcome for that generation. The phase 4 or 5 save followed
immediately by phase 6 establishes this protection. If phase 6 at
sequence s survives alone, reconstruct its immediate predecessor in
the other slot at s-1 using the same payload and generation, changing
only the phase to 4 for k=N or 5 for k=0, and encoding the other slot's
bank index and checksums. Require s > 1 and verify the rebuilt pair
with normal bank and selector barriers and readback. Leave phase 6
selected throughout. A readable alternate that validates as a
different predecessor holds before cleanup. Retry a torn repair at
s-1. The phase 7 save then targets that same slot at s+1, so any number
of torn phase 7 attempts falling back to phase 6 can repeat the repair
without advancing the sequence.

For journal retirement, require settled committed removal, resolved
follow-ons and no remaining recovery or documentation references to
the journal or recipe. Save phase 7 with bit 4 set, then save the
second terminal checkpoint with bits 4 and 5 set at the next sequence.
Verify both pairs before any deletion. If only the first terminal
checkpoint selects after a cut, retry the second save at the next
sequence. Rebind the selected first pair, target and recipe under the
writer lock before repairing its alternate. Rewrite a readable invalid
pair only when its directory and both objects are verified as the
expected owned destinations. An unreadable alternate blocks the save
until reselection can check its contents.

For missing entries, ensure the alternate JNL subdirectory first.
Flush and verify its durable identity before ensuring the missing
REC.DAT and SEL.DAT at 4096 and 32 bytes. Flush initialized file contents
and then the namespace. Verify both objects' durable identity and size
before starting the normal bank-then-selector save. Apply this same
ensure and durability procedure before recreating a missing entry for
any successor save. Keep the selected pair and recipe intact throughout.
Hold if recreation would change the parent target directory while phase
1 through 3 is selected. Hold on ambiguous ownership, an unexpected
entry or layout, or a failed or unproved barrier.

On FAT, creating a missing directory or object updates directory and
shared allocation metadata, so recreation cannot meet the repair
isolation requirement. If the first terminal checkpoint selects and
the second needs such recreation, hold before any creation or deletion,
keep the journal and recipe as documented leftovers and report result 4
with retirement pending. Initial Idle provisioning can still create
the fixed directories and objects under the writer lock.

A cut during directory creation, object creation or sizing, or their
flush or readback can leave the alternate missing or partially
provisioned. On reopen, reselect under lock and repeat the ensure and
flush sequence for verified repair entries. Partial provisioning alone
confers no authority and consumes no sequence. If the second save tears
and the first checkpoint still selects, repeat repair as needed and
retry at the same next sequence. If the second pair already validates,
check it against the first and proceed under the deletion rules.

Only the selected second checkpoint authorizes deletion. First delete
the older selector and its bank, then the recipe, then the final
selector and finally its bank. Flush and verify each deletion before
proceeding. After a cut, finish the suffix under the selected second
checkpoint when remaining objects match the terminal generation,
target and deletion order. If the older selector is present, require
the first terminal pair. If only its bank remains, validate it
independently against the selected second checkpoint. A terminal bank
can be validated independently of its recipe after the recipe is
deleted. Check its full format, padding, CRC, phase, operation,
terminal flags and canonical target identity.

With no valid pair, the terminal residue from ordered deletion is
the final bank alone, or the empty state. A lone valid terminal bank
with both terminal bits set and both selectors and the recipe absent
authorizes deleting that bank under lock. Flush and verify the empty namespace before fresh Idle
initialization. Apply the Idle provisioning content checks above to
other states with no valid pair. An orphan bank never authorizes effects.

Reserve 3N+2H+9 sequence advances at intent admission, excluding Idle
provisioning. H bounds distinct admitted handoffs in the sealed
recipe. On the restored path count one intent, 2N forward saves, one
entry each to phases 2 and 3, up to N saves for active reconciliation
and prefix reversal combined (active implies k < N), and three saves
for phases 5, 6 and 7. This gives 3N+7, plus up to two retention saves
and up to two saves per handoff, for 3N+2H+9 even when H is zero. The
committed path counts one intent, 2N forward saves, one entry to
phase 2, three saves for phases 4, 6 and 7, up to two retention saves,
up to two terminal saves and up to two saves per handoff, for
2N+2H+9. The reserve covers both paths.
Unacknowledged attempts reuse the next sequence when
the prior pair still selects; a valid new pair counts as the
transition already saved. Predecessor repair consumes zero advances.
Refuse admission before staging if checked arithmetic cannot compute
the reserve or if FFFFFFFF minus the current sequence is less than
the reserve. Unchanged handoff evidence consumes no new saves.
Cleanup scans at most C sealed, ordered cleanup objects per invocation,
where C is bounded by recipe admission. Already retired objects are
recognized by readback. Boot, publication and deferred work can yield
pending without consuming sequence. Repeat without new evidence makes
no durable progress and does not cycle.

Section 4.1 post-commit publications are ordered follow-on transactions.
The parent stays committed. The committed recipe names the follow-ons
and their exact next commands. Retire the old-profile menu choice by
publishing CONFIG.SYS first, then restore the AUTOEXEC.BAT WIN line
after live verification of the committed-only boot. Each publication
uses a new generation whose pre-run state is the current committed
profile. Stage the bytes, journal the exact inverse, keep the WIN guard
through the menu change and its reversal, and require live boot
verification for each publication. A reversal restores that follow-on's
pre-run state. Parent phase 7 returns 4 with the exact next command
until each follow-on settles successfully or is durably recorded as
retained under section 4.1's keep-and-document rule. Each recipe in
the chain carries the parent generation and recipe reference, all
outstanding publications in order, and descriptors identifying the exact temporary menu
choice and WIN guard and their retained states.

If the next publication fails qualification before intent, check under
lock that the current on-disk state still matches the retained
descriptor and save a new phase 7 checkpoint in the same generation,
setting bit 2 for the menu or bit 3 for the guard. After a follow-on
starts, settle any required reversal before recording retention in
its phase 7 checkpoint. A blocked or incomplete reversal remains
recovery work. If the menu choice is retained, record the guard as
retained in that same save when present, since the committed-only boot
prerequisite for removing it has not been met. The bit and its sealed
descriptor document which item remains and that its removal did not
qualify. Report the item from the durable checkpoint and recipe even
after reopening. Keep those references and carry the decisions into
successor checkpoints and recipes while the items remain. They are
documentation references that block journal retirement while needed.

A cut before the retention save validates leaves the command owed.
Recheck qualification and exact retained state under lock on retry.
A valid retention save governs even if acknowledgment was lost.
Once recorded, skip the retained command and any dependent publication
also recorded as retained. Neither retention nor its retry changes
boot files. If retained state cannot be checked, leave the decision
pending and preserve the recorded command and evidence.

## Provider plan schema

S1 defines a versioned, closed typed schema for section 5.2. NT storage
and adapter wire formats belong to S3. A plan header binds family/OS
row, native architecture, canonical installation and volume, control-set
and Select snapshot, operation, manifest and source content identities,
rights, space, filesystem, boot evidence and inventory identity. Each
effect binds a manifest rule, exact canonical object and scope, expected
and intended typed state or absence, guarded inverse, owner before/after,
first-original and pre-run references, dependencies and reference scope.
A deferred effect also binds the queue identity, intended boot/control
set and prescribed effective readback. All references resolve in the
sealed plan, trusted manifest, ownership record or typed inventory.

| Kind | Object and allowed fields |
|---|---|
| Image | Manifest-owned legacy SYS path or admitted WDM package image, content identity, architecture and presence. Loaded/queued identities are required guard evidence. |
| SCM service | Legacy plati2c or platrel, or admitted WDM plati2c INF service effect. Exact Type, Start, ErrorControl, ImagePath and Group. Legacy plati2c is system-start in Base, platrel boot-start in Boot Bus Extender. Each uses its own admitted System32 driver path. The WDM service is a kernel driver with demand start and an empty group, and its image resolves to the admitted plati2c image. Preflight ordering, with no global group or tag edits. |
| Parameter | Exact manifest-approved key/value and registry type/data or absence for plati2c or platrel, restricted to the same service identities and rows as the SCM service kind. Legacy plati2c PciReloc is DWORD 0/1, and enabled platrel requires DWORD 2. A deselected owned platrel uses guarded withdrawal. WDM rejects PciReloc in both directions including implicit INF actions. |
| PnP package | WDM only. Matching IDs and INF section, SYS/INF/catalog content, published INF identity and related native package artifacts, architecture, trust and references. Cleanup uses only the admitted OS-specific route. |
| PnP binding or private setting | WDM only. Exact devnode instance must uniquely match an admitted platform controller in typed inventory. Bind matching IDs, prior and proposed package/owner or absence, dependencies, native resource readback and exact manifest-approved private fields as applicable. |
| Platform registration | Journaled target-owned verified local worker, exact installed removal command and its Add/Remove entry where available. Use the case-insensitive identity Software\Microsoft\Windows\CurrentVersion\Uninstall\<one segment> for the registration object and its children. Build the command from the journaled worker identity (its canonical executable path with required quoting) plus the fixed /UNINSTALL switch. A plan or manifest command value must match those bytes exactly. Enumerate the three children and their exact inverses and keep removal callable through verification and media loss. Each child carries its own presence and value on each side. The registration parent groups the children and supplies their ownership references. A present child requires an owner for that side. |

Validate both directions against a trusted manifest and authenticated
ownership/inventory supplied independently of the plan. Rules are closed
over canonical object identity, operation, fields, types, effects and
compound children, including implicit INF writes. Each rule names one
operation, and its effect must carry that same operation as the plan.
An inverse remains bound to the rule for its forward operation. Reject
unknown tags or fields, ambiguous aliases, unauthorized duplicates or
overlaps, unresolved or mismatched identities, incomplete typed inverses
and opaque operations. An exact owned prior state may differ from current
policy values if the same manifest-authorized object can be safely restored.
Reject input service/binding/settings effects including ConnectMultiplePorts,
i8042prt Start, input filters and Pointer Port settings. Reject Run,
RunOnce and Winlogon continuations explicitly, along with extra shell,
agent and arbitrary command effects even if offered by a manifest.

Bind each effect to its admitted OS/arch row, catalog trust and
prompt policy for WDM. Ignore permits unattended, Warn requires
interactive handling and Block refuses. Held rows and unproved candidates
refuse. Resolve bootable control sets and alternate ImagePath references
before shared or deferred image work. Incomplete input stand-down or
installed platnt, even disabled, is a pre-write owner refusal. Input
handback is external. Guard loss of a provider against live, restart-pending
and retained clients and require release or the proven coordinated
transition. Guard shared service, Parameters, image and package mutations
and inverses against all other references, including absent/pending
instances and loaded/queued images. Reuse unchanged shared state only.
Foreign state or a new consumer blocks the affected inverse without
discarding recovery data. Require proof that both input devices survive
every provider mutation and inverse, including unqueued effects and
individual child changes. Adapters repeat the guards under exclusion
before writing. Registration writes and inverses use the exact state
and owner of the selected child, so a partially registered target can
be checked one child at a time.

Forward staging checks the observed before-state without requiring
queue consumption. Post-boot verification checks the intended
after-state and owner along with the consumed queue, effective
readback, intended boot and control set for deferred effects. A
deferred inverse checks that same queue evidence before changing
the state observed at the start of the inverse.

## Failing fixtures first

The test.cmd gate builds and runs 32-bit ts1 in strict C89 with
warnings enabled. It also builds Open Watcom 16-bit large-model ts1
with strict warnings as errors and runs it under a DOS emulator as a
host step. Set S1_DOSBOX_X to the emulator executable or put DOSBox-X on
PATH. The second 16-bit check compiles command.c, result.c, plan.c and
journal.c with the Windows 3.x consumer's large-model flags and warnings
as errors. Fixtures use deterministic fake storage/clock
and fail on any unexpected status, write, worker, lock, log or evidence
change. Keep build outputs in out/.
Run the baseline and enable one mutation at a time, requiring the
assertion for that invariant to fail. Enumerate reachable durable
checkpoints and cut before/after each I/O, effect, partial and recovery
edge, including a second cut during recovery and dropped barriers.
Reopen from durable bytes alone and assert recovery bounds or a stable
pending state. No guest or live OS effects in this runner.

- Commands: positive entry/alias matrix, case and quoted paths, omitted
  choices, /O and exact tail limits, legal /K and no-op /NOPS2. Check
  the hyphen prefix, usage-only /? result 0, /ALL result 1 and duplicate
  aliases including PLATUNIN with /UNINSTALL. Pass hyphen, comma,
  NOI2C:value and chunk-boundary fixtures through to the DEVICE
  validator contract without reconstructing the raw tail.
  Reject bad switches/operands, continuation conflicts and wrong worker,
  tree, volume, operation, phase or generation. Exercise /BOOT:X: for
  each real-DOS target-prompt bypass and the recorded drive on
  continuation. Refuse an apply without either survival fact even when
  no outage warning is due. Change the journal between advisory read and lock and
  check that the fresh binding refuses the stale continuation. Check
  all result combinations and changed bits, including a changed target
  with no restart combined with a separate refusal of 5 or 1, and
  verify the per-target report. Check pending retry and preview
  priority. Seed writable /LIST log and verifier/reversal start
  separately. With fake outage facts exercise /YES, /UNATTENDED and
  missing input. Check that competing owner and incomplete stand-down
  return 5 ahead of the outage prompt.
- Journal: run the golden byte layouts in 16-bit and 32-bit ts1 and
  compare identical load results for the same bytes. Exercise 0x8000
  or above in every 16-bit field and 0x10000 or above in every 32-bit
  field, including malformed fixtures where the field limit requires
  rejection. Cover the CRC known answer, initial and alternating saves,
  exact full-bank writes and padding checks, wrong bank or identity,
  recipe limits, reserved fields, version and CRC. Reject equal-sequence
  pairs, sequence exhaustion and insufficient sequence reservation, and
  cover every impossible phase, cursor and flag combination.
  Seed a newer torn header and independently a torn selector with a
  valid record. Distinguish readable invalid from unreadable, including
  an unreadable slot after every transition. After every transition in
  phases 1 through 3, independently remove the alternate directory,
  selector or bank, or truncate the selector or bank. Assert the same fallback as for an unreadable slot,
  including active step reconciliation, ignored bit 1 and reversal
  pending in phase 2. Assert no parent target directory namespace
  changes and no successor save into a missing entry without verified
  provisioning. Tear or make unreadable the written pair's directory
  sector at each save and recover from the other valid pair when present.
  Hold writes while an alternate could hide a newer committed pair and
  verify the committed pair selects once its bank or selector can be read.
  Cut at every provisioning step and assert that provisioning retries to
  two Idle pairs, including cuts through the first Idle bank and selector.
  Cut at every retirement step, including the first terminal checkpoint
  alone with the second save torn or its slot absent.
  Recreate each missing object separately and both together, with and
  without the alternate subdirectory. Cut before and after each ensure,
  object and namespace barrier, durable readback, bank and selector
  write, including a second cut on retry. Reopen under a new lock and
  check that the first pair and recipe remain readable and unchanged,
  the retry uses the same next sequence, and deletion waits for the
  verified second pair. Hold on ambiguous destinations and reject an
  adapter whose recreation can damage the surviving pair. On FAT, hold
  terminal-first retirement at result 4 with the journal and recipe
  kept, and accept initial Idle provisioning. Cover
  recipe removal with the final pair present and the lone terminal
  bank after final selector removal. Finish each deletion suffix and
  reinitialize from empty. Seed an orphan nonterminal or foreign bank,
  a corrupt or unreadable terminal bank and a recipe alone and hold.
  Check same-process and same-lock reopening of a valid unacknowledged
  save and recovery after loss of that process or lock. Assert save
  counts by transition. Admit with exactly the stated reserve and
  refuse with one fewer sequence before staging, including when H is
  zero. Refuse unlisted deferred and trial handoffs, and verify that a
  consumed deferred cursor stays advanced on reopen. Tear phase 7
  repeatedly after predecessor repair, including a torn repair.
  Assert phase 6 remains selected at s, repair uses s-1 every time,
  and phase 7 settles at s+1 after faults stop. Seed skipped intent
  barrier, overwritten first backup, early journal retirement after
  partial uninstall and reset of durable recovery progress. Cover exact
  pre-run versus first-original restore, partial effects, zero progress,
  foreign takeover, queue and namespace cuts, publication/live-gate
  failures and media-absent cleanup. Check that mixed 95/98 DOS and
  Windows startup uses one atomic journal. Cut between parent settlement
  and follow-on intent, and check result 4 and the recorded command.
  Refuse a menu child that omits the outstanding WIN guard publication.
  From Verify, request /RECOVER and tear the phase 3 bank or selector
  save so phase 2 survives with an invalid or unreadable alternate.
  Drop the process and lock, then reopen from durable state under a
  new lock with fresh positive proof. Try /VERIFY explicitly and assert
  no phase 4 save or retirement, and no inverse before durable phase 3.
  If the alternate cannot be checked, assert a hold and retry after it
  can be checked. Also cut before the first durable change with both
  pairs still valid. Assert the live process keeps its reversal decision
  under the same lock, and a reopened /RESUME cannot commit from
  positive proof alone. Cover a trial boot still owed, failed or
  missing proof once due, and independently valid phase 3 and phase 4
  checkpoints. Independently tear the phase 4 commit save and the
  phase 2 bit-1 trial-admission save at the bank and selector. Reopen
  with phase 2 selected and an invalid or unreadable alternate. Even
  with fresh positive proof, assert reversal pending, result 4 or 2
  according to whether a partial failure occurred, and the exact
  recorded recovery command, for example
  `PLATINST.EXE /W:C:\WINDOWS /BOOT:C: /RECOVER` for the seeded target.
  Assert that neither commit nor inverse effects proceed from phase 2.
  Cut before and after the retention bank, selector, barriers and
  readback, both before
  follow-on intent and after a restored follow-on settles. Check the
  owed command before retention validates and the documented choice
  or guard afterward, including the dependent guard when the menu
  stays. Reopen after a successor save and check that retention and
  its evidence persist.
- Schema/guards: positive legacy scopes 0/1/2, WDM package and sibling
  reuse, guarded exact absence restore and platform registration. Reject
  unknown or non-enumerable effects, extra shell/agent children with exact
  inverses, and input children. Check private settings against admitted
  controller instances and reject input instances and ambiguous matches.
  Exercise install-only and removal rules against the requested operation
  and seed ConnectMultiplePorts in the supplied manifest, forward and
  inverse. Test stale manifests, wrong targets/views, held rows, trust
  and prompt policies, incomplete handback, alternate boot sets,
  retained consumers and implicit WDM PciReloc. Reject Parameters for
  other services, removal command bytes that differ from the canonical
  worker invocation, and Run, RunOnce and Winlogon continuations.
- At the shared boundary, seed skipped last owner check, shared class
  clearing, INF retirement and older service/image restore with a
  retained sibling. Seed publication-only boot admission, sole DOS
  input route removal and queue admission claimed as effective evidence.
  Use fake guards for these mutations. Native Enum/DevLoader checks,
  CONFIG.SYS publication, boot holds, redetection and SCM/SetupAPI
  behavior require the later executor fixtures. BAR sizing during
  detection is a later inventory fixture since S1 has no detector.
