# S2 adapter slice

Companion to setup-s2-design.md sections 1, 3, 4 and 8, and records
0008 and 0009. Start with failing fixtures. Use the current setup paths.
Keep SP_VERSION 4, S1 journal and command semantics, and recipe
format IDs 5035h and 5036h. Version their boot extension as specified
below. This slice supplies the I/O and evidence for those rules.
All new user-visible strings, including diagnostics, residue reports,
plan text and package descriptions, are DRAFT. Reuse approved warnings
and render continuation commands from the selected recipe.

## 1. Waitable Win32 bridge

Resolve the running Windows tree, volume, boot/profile and hive set.
Bind the canonical future local SETUP.EXE path even when absent. For a
new request select the manifest-verified distribution probe or the exact
verified installed probe/worker. A continuation requires the recorded
installed entry and local probe bytes. Verify the actual entry and probe
path and image identity, including any DOS extender dependency. Prefer a
self-contained DOS probe. If an external extender is required, bind its
exact local pathname and bytes and qualify its lookup on each edition.
Use the verified absolute 8.3 executable as the explicit application to
CreateProcessA, with the private scratch directory as its current
directory and the mandatory 84-character uppercase hex argument encoding the exact
42 REQ bytes retained by the parent from verified publication, then
the optional absolute 8.3 shared lock argument. Quote the image as
argv[0]. Compute the DOS tail from the exact paths planned for RSV
before publishing any scratch objects. The 126-byte limit leaves 40
bytes for the delegated lock path after 84 hex characters and two
separators. Refuse a longer lock path before scratch publication.
Verify the actual DOS loader tail and parsed argv before delegation. Build the key from retained bytes independent of cwd.
Keep launch names stable through process creation with deny-write sharing
and qualified media or local namespace exclusion. Use the DOS/DPMI
session of the running 9x boot. Wait on the child process handle and
require its actual exit code to be zero. Close process and thread handles.
Use no shell, association, PATH fallback, or detached launcher. If wait
fails and child exit is uncertain, leave the scratch reserved for
reconciliation after the child is proved ended.

Warn and get any explicit input confirmation before touching scratch.
A conservative 0008 option (b) upgrade can proceed with independent
keyboard and pointer and confirmation without a live report. /LIST
starts no child and reports unavailable evidence. Required
live evidence missing before new admission gives SP_PREREQUISITE and
result 1. For owed continuation evidence, follow the pending/recovery
rules. Probe exit and receipt alone establish neither ownership nor
working input or bus.

### Ownership and lock transitions

Use one fixed private 8.3 scratch directory per canonical target, outside
the installation, on the boot or target volume only. Refuse a third
volume. Bind the scratch volume, physical directory identity,
parent identity and exact name map. Exclude redirects, aliases, reuse and
uncoordinated writers for the reservation's lifetime. Use a separate
immutable S2PROBE.RSV record with length and CRC, full target and boot
identity, launch nonce, directory and file identities, exact absolute paths,
delegated shared-lock identity or recorded absence, and the complete
journal selection or recorded absence. The reservation records the
volume serial and file index reported for each entry. Their meaning as
file identity on 9x FAT is unproven until the section 6 file identity
leg passes on the edition and FAT variant in use. Record planned
identities before publication of the corresponding contents. Validate
against the live namespace under the target mutex and applicable lock
handles, with the explicit post-unlink exception below.
The version 3 reservation starts with S2RS, LE u16 version and
total length, then the three LE u32 launch identifiers. It carries
LE u16 length-prefixed full target, boot, volume, parent, directory,
scratch path, shared-lock path and identity, and journal selection.
Zero lengths for the shared-lock fields encode its recorded absence.
Five ordered entries follow for LCK, RSV, OWN, REQ and RPL. Each
contains a length-prefixed path and identity followed by a 16-byte
nonce. An LE u32 CRC covers the record up to the CRC. The RSV
record length includes the CRC. Versions before 3 are refused.

Before publishing a reservation, obtain fresh random bytes from the
parent adapter's OS entropy source. If randomness is unavailable,
stop before writing any reservation files. At creation, append the
matching 16-byte nonce to each file's payload. LCK has no payload,
RSV has the CRC-protected record, and OWN, REQ and RPL each have a
42-byte payload. The nonce trailer is outside the RSV record length
and the request and reply wire messages. Reply publication overwrites
only the RPL payload. The delegated shared lock and S1 journal retain
their existing formats.
Each file identity is the LE u32 volume serial and file index high
and low words followed by the LE 64-bit creation time reported for the
same open handle. The creation time must be available and match even
when the volume and index match. With both applicable locks held,
the probe checks each reserved file's exact size, identity and nonce
on the handle it reads. It repeats those checks and checks the zeroed
payload on the handle it writes. An identical copy with a different
identity and a replacement with a matching identity but a different
nonce both fail. Qualify the creation-time readings on each FAT route. Refuse bridge launch and
orphan cleanup on editions and FAT variants with unavailable,
unstable or non-unique tuples. The bridge requires qualified identities for
the locks and reservation. A file path that uses a fallback needs both
the exact content hash and the independently observed directory slot
under exclusion. A matching tuple alone cannot authorize replacement,
cleanup or reuse. The directory
identity is the LE u32 volume serial, the 64-bit creation time and the
attributes of the exact directory entry, 16 bytes. The journal
selection holds four ordered pins for JNL0 and JNL1, with SEL.DAT
followed by REC.DAT in each slot under the same journal root. Each pin
has an LE u16 length-prefixed absolute 8.3 path, identity and full
contents (32 bytes per selector and 4,096 bytes per bank). A zero
identity and content length records the expected absence of that
named object. The probe verifies each recorded absence independently
and compares the directory before and under the locks. Under both locks it compares the shared-lock and scratch-lock
handles, the RSV, OWN, REQ and RPL slots and every journal pin with
RSV, and it checks the reply handle again before writing. A
substituted object refuses without a probe or reply write.

Keep RSV readable by the child and immutable through delegation. The
42-byte OWN payload is the matching request key. REQ and RPL carry
the existing wire payloads. Never recycle a nonce in a live boot or adopt an existing
directory on the strength of short names, a CRC or an abandoned mutex.

Use one lock order for parent, child and cleanup: target mutex, shared
lock, scratch lock. The parent holds the target mutex throughout and
the child runs under that reservation. A preflight opens an existing
shared lock without creating it. A continuation enters with the shared
writer lock already held. Clear S1 writer authority (c->locked = 0)
before either delegating close. Restore it only after full reacquisition
and complete reselection and revalidation of the checkpoint. Change the
delegate contract in s2.h to require this authority transition. A failed
or uncertain return ends the run pending before any further S1 call,
including acknowledgment or a journal write. A failed reselection or
inventory refresh after a successful return does the same. Each of
these ends keeps the exact owed command. Scratch remains reserved
for controlled cleanup.

| Durable edge or live state | Locks, recovery and required proof |
|---|---|
| Directory, lock and slots reserved, RSV absent or torn | Exclusive create and establish the exact layout. The live creator can clean up handles it still proves it owns. A fresh parent holds unproved residue in place, including an empty directory unless it has independent proof of reservation. No launch. |
| RSV durable, OWN absent or torn | With both locks held, persist RSV before writing OWN, REQ and RPL with a zeroed reply payload. Check exact lengths, zero reply, bytes and namespace under the scratch volume barrier. No release before exact OWN and all objects pass. A fresh parent treats identifiable partial objects as cleanup only after the old boot is proved ended. Hold any object whose size, identity or nonce disagrees with RSV. |
| OWN and publication durable, partial delegation | Drop scratch, then shared. If launch was never attempted, reacquire in lock order for exact cleanup. A failed or uncertain lock transition ends the run pending with S1 writer authority clear. A live parent that proves launch was never attempted can clean up under both locks. A fresh parent treats complete publication as possibly launched. |
| Launch attempted, child may still open either lock | Keep the process handle and wait for signaled termination and a successfully queried exit code. If process creation definitively made no child, record that outcome in memory. An uncertain wait, status, or launch blocks reacquire even when both lock opens could succeed. This check is inside reacquire, including after a failed launch return. Parent death before the child first opens either lock does not change this rule. |
| Child runs | Decode and validate the launch REQ before opening locks. Read RSV without mutation and match its nonce and target/boot tokens to the launch key. Resolve actual DOS drive/cwd and optional absolute lock against full RSV identity. Open shared then scratch deny-read/write and repeat checks, including RSV bytes and journal selection or absence. Verify the map and require OWN and REQ to equal the 42 launch bytes byte for byte before opening RPL for write. Require exact RPL identity, size, nonce and zero payload. Commit and read back the fixed reply, check reply close under lock and require all closes before zero exit. Any wrong argument, key or identity fails without writing RPL. |
| Confirmed exit, partial or complete return | Reacquire shared then scratch exclusively. On failure or uncertainty leave S1 writer authority clear and end the run pending. Release any partially reacquired handles at exit and leave the reservation intact. With both reacquired, repeat target, boot, provider and journal selection; check any lock that was previously absent. Apply the scratch-volume barrier and verify exact reply bytes, size, identity and nonce. Only exit zero with a current validated reply and completed cleanup can supply evidence. |
| Parent dies before consume | A fresh parent never consumes that reply. Require a proved cold boot ending the old Windows/DOS session, then new exclusion, RSV identity proof and cleanup before a fresh probe with a new nonce. Same-boot orphaned publication stays reserved even with free locks. |
| Cleanup through scratch lock | Durably unlink REQ, RPL and OWN in order under exclusion. Verify each removed prefix and remaining identity. Keep the target mutex and recorded shared lock (or prove continued recorded absence). Close and unlink the exact scratch lock only after the three earlier absences are durable. Maintain namespace exclusion across close/unlink and verify durable absence and unchanged RSV and directory. |
| Scratch lock absent, RSV exact | A fresh parent first proves a cold boot ended the delegated session. Take the target mutex, then the recorded shared lock exclusively or prove continued recorded absence. Under those controls and scratch namespace exclusion verify the parent and scratch identities, exact durable map (RSV only, all four earlier names absent), target and old boot binding and journal selection. This is cleanup only. Never recreate the scratch lock. A live parent can take this edge with confirmed exit or proved no launch. |
| RSV and directory retirement | Unlink the exact RSV under suffix exclusion and verify durable absence. Recheck the expected empty directory identity before removing it. Prove directory absence and allocation disposition. A fresh parent holds a post-RSV directory unless it independently proves that exact empty reservation. Same-boot orphans, recreated locks, changed journal and foreign, aliased or unreadable residue hold without cleanup or reuse. |

Keep the current 42-byte little-endian v1 request S2BQ and reply S2BP,
including length, nonce, target and boot tokens and CRC. The reply has
separate absent/present/unreadable VxD and DOS statuses and raw report
words. Reject stale, short, oversized, malformed, wrong-identity or
unreadable required evidence. The child uses protected-mode INT 2Fh
AX=1684h for PLAT_VXD_ID and calls only PM AX=0, reading EAX and ECX.
FFFFh is unreadable. Query the DOS resident separately through PL/AT
AL=00h. Before taking option words, verify the signature, size 2048 and
an accepted version and capability combination. Accept 0122h with
8000001Fh, 8000003Fh or 8000007Fh, or client-free 0123h with 8000000Eh,
8000002Eh or 8000006Eh. Report an unaccepted combination as unreadable.
Never invoke the V86 entry, including AX=0, 3 or 4. A reused DOS block still
describes the DOS resident. The child's current commit and same-handle
read are an initial check. The production reply callback must establish
the independent volume readback described below.

Before any target write acquire normal writer exclusion and reselect and
revalidate the plan. The bridge_live callback qualifies evidence against
exact live ownership and independent input and bus observations. Carry
the PM capability word only with the same nonzero live snapshot identity
across launch, writer-lock acquisition, refreshes and forward guards.

## 2. Generation and pair binding

| State | Required evidence before progress |
|---|---|
| Media preflight | s2_pair checks the same canonical manifest directory, member hashes, exact LE version and manifest capability row, catalog model set and controller-only INF effects. Win32 also agrees with the native version reader. |
| Staged, before recipe seal and publication | Record durable pre-seal ownership as specified below, then copy both members to the private generation directory on the target volume. Flush data and namespace and independently read back both members. pair_stage resolves the generation from the reserved or bound transaction identity under writer exclusion. Check directory identity, ownership and volume. Never pick a directory from the current working directory, media search or latest generation. s2_staged_pair must pass before publish acknowledges the sealed recipe. |
| Sealed and reopened | Store both exact member hashes in 5036h with the live dependencies and applicable resident option words. Bind the generation directory and immutable references through the verified target/recipe, and read back the recipe under the S1 length/CRC and journal barrier rules. 5035h retains its layout for plans without those bindings. |
| Offline /RESUME | Reacquire independent real-DOS exclusion, select the durable checkpoint, check operation, generation, phase, exact local worker and owed command. Reopen that generation and run s2_staged_pair before consuming the handoff or mutating payload. Match both sealed hashes and reparse LE and INF. Exact INF hash equality carries forward the preflight model-set check. Missing or changed members or an older suffix install/upgrade without exact pair binding leave the recorded continuation pending. Uninstall does not acquire a candidate obligation. |

pair_open opens the exact named member and returns a bounded S2Reader
and hash computed over its stable bytes. Both opens coexist through
version and INF validation, including native path-based version queries.
Win32 opens for reading with read sharing only, checks handle and path
identity under verified sharing, and rechecks identity at pair_close.
Use the serial and index as identity only on a route qualified by
section 6. If the tuple is unavailable or non-unique, refuse unless
the adapter can compare both the exact content hash and the canonical
FAT directory slot under the same exclusion through close.
DOS uses qualified deny-write opens or proved single-task exclusion.
Keep both identities and the directory stable for the entire paired
read. Bind volume, canonical directory entry and file identity, length
and content. Times or successful opens alone are insufficient. Check
for replacement, aliases, short reads and close failures. Access
failure, absence and malformed resource remain distinct. Staging
rechecks use durable bytes after the file and namespace barriers. Cuts
leave owned staging residue under S1 rules. A staged file or partial
recipe by itself grants no authority to execute.

### Binding through consumption

Use the target's fixed private S1 directory and its recorded volume and
ancestor identities. Map generation g to the 8.3 component Ghhhhhhh.h
under that directory, using the eight uppercase hexadecimal digits of g
from most to least significant (seven before the dot, one after).
Reserve with exclusive creation. Use PLAT.VXD, PLATDEV.INF and INV.MAN at fixed
names in that directory. INV.MAN is the exact validated inventory manifest
copied from media, including the original source identity. Its canonical
identity and source must match the bound plan's manifest and source
fields. Bind the exact INV.MAN bytes through the plan's immutable
references and compare their sealed hash on reopen. The path is derived from the selected generation,
and no on-disk recipe field is added. Never recover provenance from media
search, another generation, an installed INF or a manifest found by name
alone. Preflight must establish these bindings before publishing 5036h.

| Consumer | Binding held through the last byte or namespace operation |
|---|---|
| Copy from media | Hold both exact source readers and the canonical media directory generation through both copies, or reopen and simultaneously pin both before copying. Verify the source volume, directory, member identities, lengths and hashes against preflight, including the manifest. Stream from the checked handles, recheck both identities and hashes after copying and check all closes. Flush and independently verify all three staged objects. Any media change between the copies invalidates the pair. |
| Staged read and offline handoff | Select the journal generation under exclusion. Reopen INV.MAN on that volume, check its sealed identity, binding policy and original source identity, then reopen both members and check exact sealed hashes, lengths, identities and LE/INF policy. Pin the checked readers until the consuming operation ends, or repeat the entire check immediately at that consumer under qualified exclusion. An absent or unreadable manifest, including for an older unbound install or upgrade, cannot establish that a suffix binding is unnecessary. Unknown provenance or invalid pair keeps the exact recorded command pending with no handoff consumption. |
| Rename or offline publication | Use the pre-intent sibling and exact rename states below under exclusive real-DOS mounts. |
| Online fresh bind | Keep qualified shared-read, deny-write and deny-delete pins on the exact staged PLATDEV.INF and PLAT.VXD through all SETUPX source opens and reads. Keep INV.MAN pinned and protect the generation and ancestors against replacement over the same interval. Reconcile Windows-installed results on /RESUME. The manual Have Disk fallback uses the same private INF and result gate. |

For Win32 pins, qualify deny-write sharing including delete/rename and
alias opens. For operations that require closing a pin, require exclusive
namespace control through the close/use gap. The Setup mutex by itself
coordinates only Setup. For real DOS require single-task operation and no
other mounts or writers of the volume. A pathname read, timestamp or post-use
hash by itself cannot authorize use. Keep the generation, INV.MAN and
both members while any current or ancestral recipe, reverse, recovery,
pending native bind or verification references them. Retire only after durable
reference clearance, exact ownership and the S1 cleanup barrier for each
unlink. Never reuse a generation while any residue remains.

### Offline image publication

Before recipe seal, stage under writer exclusion using the next S1
generation (the selected checkpoint generation plus one). Derive Vhhhhhhh.h (incoming) and
Ohhhhhhh.h (save) from g using the same digit split as Ghhhhhhh.h.
Reserve the side names in the canonical PLAT.VXD directory and refuse
any short-name or LFN collision. Before copying, durably create an
ownership record in Ghhhhhhh.h with target identity, g, nonce, planned
names and the reserved namespace identities. Only then copy the pair,
prepare the source and create the incoming sibling exclusively from
the pinned PLAT.VXD. Check copy counts and closes, apply the file and
namespace barriers, independently read back lengths and hashes, and
observe the physical slot, chain and attribute identities before
sealing. Before publishing the recipe, add its exact length and hash
and the owned artifact identities to the durable ownership proof.
Recheck the same generation and identities at S1 admission.

On reopen, reselect the authoritative S1 checkpoint under writer
exclusion. If it still selects the preceding generation, inspect both
durable selector/bank pairs, including any recoverable predecessor,
and walk all live and ancestral recipe references, reserved or owed
continuations, and reversal, recovery and retention references. Exclude
the orphan recipe's own internal references only after proving it has
no durable inbound reference. A checkpoint or other durable reference
to g or any of its artifacts preserves them for the owning path.
Uncertain selection or unreadable reference evidence holds cleanup.

When g and its artifacts are proved unreferenced, prepare retirement
before unlinking anything. Reserve Thhhhhhh.h alongside Ghhhhhhh.h under
the fixed private S1 directory, using the same digit split. Refuse any
short-name or LFN collision. Publish and independently read back this
retirement record with the file and namespace barriers. It carries the
exact ownership proof, including the generation directory's recorded
identity and the expected artifact identities and allocation disposition.
Keep it outside the directory and intact throughout cleanup. If its
publication is uncertain, leave the in-directory proof and all owned
objects in place.

Retire the exact owned orphan recipe first if published, checking its
target, generation, namespace identity, length and hash. Then clean only
residue matched to the durable ownership proof. Use the S1 cleanup
barrier and read back absence for each unlink. After removing the owned
artifacts, remove the in-directory ownership record under the surviving
retirement record and verify that the exact
generation directory is empty. Remove that directory, then independently
verify its durable absence, including aliases and FAT chain disposition,
before unlinking the retirement record. Verify the retirement record's
durable absence and allocation disposition too. These are the final two
namespace removals, in that order.

On reopen, repeat selection and reference checks before continuing from
the surviving proof. With an exact empty generation directory and exact
retirement record, remove the directory first. With durable directory
absence and an exact retirement record, confirm all other reserved names
are clear and finish retiring the record without recreating the directory.
If both are durably absent and every other reservation is clear, cleanup
is complete. Retry g only from that completed state. The same cleanup
applies when recipe publication never became durable and absence is
proved. Missing or torn proof, foreign residue or uncertain identity
leaves the generation pending with
"Unverified staging residue" (DRAFT). Do not rely on a matching name
alone.

Admit SP_FAT_RENAME under the named dynamic rule image-publish only
for WIN or MIXED targets with SP_INSTANCE scope. Require canonical
absolute ASCII 8.3 endpoints in the bound canonical PLAT.VXD directory.
Allow only canonical to generation save and generation incoming to
canonical, with exactly one endpoint present on each side of each move.
The sole ordered overlap exception is the adjacent pair (j+1==i),
canonical to save first and incoming to that same canonical path second.
The inverse is the exact pair in reverse order. With pre-run absence
admit the incoming move alone. No other effect in the plan may touch
canonical PLAT.VXD, the save endpoint or the incoming endpoint,
including SP_FLAT_FILE and separate attribute effects before, between
or after the renames. Prepare the incoming attributes before intent
and seal their exact readback. Refuse the layout before intent if
either direction requires changing the attributes of any endpoint
apart from its sealed rename state.

Keep absent SState values SP_ABSENT. Store both endpoints' slot
descriptors for both states in four ordered immutable dependencies
under fixed tags SRC-BEFORE, DST-BEFORE, SRC-AFTER and DST-AFTER, each
followed by "=" and uppercase hex encoding of the schema 1 bytes.
Each descriptor contains u8 schema=1, u8 presence (0 absent, 1 present),
LE u16 volume-key length and the exact bound volume key, LE u32 parent
start cluster (0 for the fixed FAT12/16 root), LE u32 volume-relative
entry sector and LE u16 byte offset of the 32-byte entry. For a present
endpoint append u8 FAT attributes, LE u32 length, LE u32 start cluster,
32 raw SHA-256 bytes of the ordered cluster numbers encoded as LE u32,
and 32 raw SHA-256 bytes of the complete file. For an absent endpoint
record the slot proved by layout simulation and omit present-data
fields. A rename may reuse the slot recorded at both endpoints.
Require exact tags, encoding, lengths and alignment. Guard both
endpoints against the decoded descriptors, including volume, parent,
slot and name absence for an absent endpoint, and swap the before/after
and source/destination roles for inverse checks. Reject unexpected
aliases and FAT-copy differences.
Both endpoints of each image move are in the SYSTEM directory of the
selected installation on its volume. A consistent move under any other
directory, including another tree on the same volume, refuses at shape
and therefore before staging.

The dependency fields already survive the 5035h and 5036h codecs,
including when SState omits bytes for an absent endpoint. The
image-publish rule and native-bind change require new recipe fixtures
and updated route expectations for any affected golden streams. They
require no change to the S1 journal or S2 recipe/golden byte layout.
The boot trailer extension below has its own golden coverage.

| Durable state | Allowed transition |
|---|---|
| Owed maintenance boot | Verify exact generation, incoming sibling and pre-run endpoints before consuming the handoff. A substituted sibling fails even when the generation pair is intact. |
| Startup holds durable, old canonical present | Recheck generation, incoming sibling and old image. Rename canonical to save with sealed endpoint attributes and readback. For pre-run absence, prove absence and omit this rename. |
| Canonical absent, incoming exact | Immediately before INT 21h AH=56h, recheck generation, sibling bytes and identities, save state and canonical absence. Close readers with checked status under continued exclusive mounts and rename incoming to canonical in that directory. Barrier and prove exact canonical slot, chain, attributes and hash, incoming absence and unchanged save state before advance. |
| Published, inverse due | Rename canonical back to incoming and verify it, then restore the saved old canonical when present. Verify the sealed inverse endpoint states including attributes. |
| Foreign, missing or unreadable outside these states | Retain the exact pending command and recovery references. Never recreate the sibling under intent. |

Phase 1 image publication uses only the sealed rename effects and
journal barriers. When readback finds a completed forward or inverse
move, check the sealed endpoint before acknowledging it. No phase 1-3 Setup payload copy, overwrite or
allocation is allowed for this publication.

### Online fresh bind source and result admission

Use the private local generation and sealed pair described above.
Verify the staged INF, its selected section, and the exact target
devnode under writer exclusion before the native call. Keep the Win32
handles used to check the exact staged PLATDEV.INF, PLAT.VXD and
INV.MAN open with read-only access and read sharing only. Qualify
these pins against write, delete and rename, including alias opens.
Qualify namespace exclusion against substitution of the generation
directory or any ancestor. Hold protection from final identity and
hash checks through the last actual INF and image read by SETUPX or a
companion. Native readers must be able to open and consume the exact
pinned files concurrently. Before releasing pins, check completion of
all native staged-source reads and recheck handle and path identities
and close status. Refuse the primary route on an edition that needs
incompatible opens, unprotected source lookup or a deferred staged
read beyond the qualified protection interval. Post-install hashes
are a separate result gate.

After S1 returns pending from a durable native-bind handoff and again
on the exact owed /RESUME, reselect under writer exclusion. Require a
valid older peer for the selected target and validate the durable S2
route evidence bound to the selected cursor and intent, per
setup-s2-design.md section 5. Only a recorded primary SETUPX route can
invoke the native step, with qualified pins and recorded outcome.
Before loading the intent and before any native call, refresh the
inventory and check current S2 effect authority for the bind at the
cursor: manifest and source evidence, effect authorization including
every immutable reference in live inventory, live checks and pairing.
Any failure keeps the exact command owed with zero SETUPX calls.
Reconcile actual native state before retry or verification. Qualify
source selection, copy or reuse, activation and restart per edition. Record the 98 first edition probe
outcome only pending explicit primary-route qualification.

For the live Windows check, derive live_pair, live_bus and live_input from
PLAT.VXD's version, its capability word and observed hashes. Never reuse
the booleans from an earlier probe. Judge the DOS pair only by
s2_dos_pair_accepted.

Setup requires the install adapter at every native-bind cursor.
On /RESUME the production adapter hashes the actual SYSTEM PLAT.VXD
and resolves the recorded devnode's effective InfPath. Verify that the
resolved path stays inside the selected Windows INF tree, canonicalize
its INF-relative OTHER name, and return that name for comparison with
the sealed name. Read the INF from the resolved path and read its PNF
companion beside it. If either file's identity, contents or presence
cannot be established, return a failure status.

Before intent, bind the expected outputs to the exact staged input,
install section and edition. Seal the companion PNF expectation as an
empty field when the edition is expected to leave it absent, or as an
exact hash when the edition writes it. The intent loader explicitly marks
an empty expectation after decoding the sealed field. The observer
explicitly marks PNF absence after checking the companion's location.
Advance only on durable readback with the exact hash or explicit absence
required by the intent. An unexpected, missing or different PNF is a
mismatch.
Resolve the effective install section and check the
devnode's Enum and class binding, DevLoader and typed Options against
the sealed expected state. Check every effective deferred or
intermediate copy, prove durability using section 4, and advance
only after exact installed-result evidence. Keep the cursor pending
on a mismatch and report "Windows installed different files" (DRAFT).
Offer "Repair" (DRAFT) or "Rollback" (DRAFT) through the guarded
continuation or inverse. An identified irreversible partial result
shows the mismatch text and Repair before the safety hold. Unreadable
results also leave the cursor pending. Qualify reachable activation
and boot states independently of the later hash check.

For editions without a qualified SETUPX path, use the documented
manual Have Disk fallback for the recorded instance and private INF.
The same intent, /RESUME result gate and inverse apply. At the
same-process handoff return, leave the command pending and release
writer exclusion for the manual action. On /RESUME with the devnode
still unbound and no outstanding effects, keep k=0 and the exact command
pending for manual action with zero SETUPX calls. Repeat the guest case
with a wrong folder whose candidate produces a different installed
result. Verify that the mismatch never advances k=0 or authorizes Trial.
Hold the route if a reachable activation or boot state is unsafe or
cannot be reversed.

### Strings

| Text | Condition |
|---|---|
| Setup could not read which input drivers are running. | Required live input evidence is unavailable. |
| Unverified staging residue (DRAFT) | Staging could not establish the requested generation. |
| Windows installed different files (DRAFT) | Installed result disagrees with the sealed expectation or a partial result cannot be reversed. |
| Repair (DRAFT) | Reconcile the recorded install obligation. |
| Rollback (DRAFT) | A guarded inverse is available. |

## 3. Interim readers

Keep the interim winsetup.c entry points and replace their private FILE
parsers with bounded binary FILE-backed S2Reader adapters for
s2_le_version and s2_pair_inf. Check length, seek bounds and exact read
counts. In the Win32 build require qualified file identity or the
hash and slot comparison above. Supply bounded S2VersionAPI workspace,
install s2_native_win_version and compare
s2_win_version unsigned MS and LS words with the LE reader. Preserve
the input warning and deferred-copy behavior.

### Interim grammar and build gates

Select an explicit interim INF policy for the interim caller, with old
and reduced model rules selected by the full unsigned MS/LS tuple at
0.2.0.0. Use the shipped old and reduced files byte-for-byte as positives.
Parse binary ASCII with tab, CRLF or LF, and a final unterminated record.
Reject bare CR, bad quotes, control bytes and continuations. Count every
physical line including blank and comment lines against 4000, and count
every byte before the terminator including comment bytes against 2047.
Strip semicolon comments only outside quotes. Limit the retained record
to 255 bytes before trimming. Use case-insensitive section and key names.

Require each of Version, DestinationDirs, SourceDisksNames,
SourceDisksFiles, Manufacturer, PLAT, PLATDEV.Dev, PLATDEV.AddReg,
PLATDEV.Copy and Strings exactly once. Require a single Chicago Signature
and System Class, a single manufacturer mapping to PLAT, at least one
PLATDEV.Dev model with nonempty PCI or ACPI IDs using the existing
identifier character set, and exactly the CopyFiles and AddReg directives
to the named local lists. Admit PCI\CC_0C05 class models only for the old
row. Require HKR records at the empty subkey, with Options and DevLoader
only. DevLoader must be PLAT.VXD with empty or numeric zero flags. Keep
the existing nonempty key/value metadata rows for Version, disk and
destination tables and Strings. Require PLAT.VXD in the copy list.
Accept legacy WIN4G.VXD in source and copy rows, including in a reduced
distribution INF. Preserve the distribution CopyFiles for SETUPX and the
manual Have Disk fallback.
Use interim inf_copy for the installed copy, stripping CopyFiles
directives so the installed INF requests no WIN4G or image recopy.
The production S2 policy separately rejects retired class and WIN4G
effects and requires the exact approved controller model set.

Only a confirmed missing file in a readable, resolved source directory
counts as absence. A denied open, unreadable file, bad image, alias,
I/O failure or inaccessible directory fails that source. Try the sibling
WIN9X directory only when both primary members are confirmed absent.
Never complete a partial pair from a sibling. Confirmed absent installed
PLAT.VXD produces no outage warning. An older, malformed or unreadable
installed PLAT.VXD, including an access failure during lookup, follows
the existing conservative warning before any copy or staging.

| Fixture | Interim target and gate |
|---|---|
| setupcheck.py | Drive the host SETUPCHECK.EXE target linked with the interim winsetup dispatcher and shared readers, using stubbed platform calls. Invoke the dispatch entry and assert preflight completes before the first mkdir, staging open, copy or other write. Assert no staging on preflight failure and warning before first write. Exercise real preflight/copy selection, native stubs and same-MS/different-LS cases without extracting source. |
| winfix.c | Build and run WINFIX.EXE against the interim winfix restore helpers, retaining typed restore and stale PRE cases. No dependency on the production PLATINST entry. |
| thavedisk.c | Link the interim ps2_make_pre writer used by legacy PLATINST into the TVXDLIFE.EXE host targets with and without in-tree I2C. Generate PRE from the imported Enum/class fixture with that writer and pass its exact bytes into the VxD fixture. No invocation of S2 PLATINST. |

Compile the install dispatcher body from winsetup.c as
winsetup_dispatch(int argc, char **argv) in both builds. Native main
calls it. Exclude native main, DOS headers, register unions,
int86/int86x, _harderr and native DOS CRT implementations at
preprocessing time in SETUPCHECK. Put them behind plain C platform
declarations for boot and critical-error setup, Windows and drive
discovery, canonicalization, file/status/stream operations, console
answers and mutations. Supply DOS implementations in the native build
and fixture implementations in the host build. Keep parsing,
w9x_preflight, pair selection, warning decisions and make_dir/copy
dispatch in the common function. SETUPCHECK's own main loads a fixture
and calls winsetup_dispatch with its argc/argv. Stub below the reader
at file/status calls and use the existing native version API boundary.
Link without DOS headers or unresolved native symbols and trace
preflight return, warnings and every write attempt in one stream.

Keep an unpackaged PLATLEG.EXE interim integration target built from
winsetup.c with the legacy PLATINST definition and shared readers for the
native compile/link gate. Run the three host gates before replacing
the parsers and after linking the shared readers.

## 4. Production adapter bindings

Construct s2_dos_io and s2_win_io for one canonical target. Pass their
S2IO and underlying SIO through s2_attach. Keep syscall handles and
streaming workspace in the adapter and preserve the existing status
distinctions, including SIO_MISSING, SHORT, UNREADABLE and FOREIGN.

| S2IO callbacks | Bound implementation |
|---|---|
| resolve, entry, lock, unlock | Canonical target and actual entry identity. DOS INT 21h canonical names and real-DOS exclusion below. Win32 canonical short aliases, bound running tree and a target-specific named mutex plus exclusive shared lock file open. Resolve again under lock. |
| snapshot, query, read_at, enumerate, pci_config | Exact typed states, bounded file reads, owner/volume/FAT or registry identity, read-only PCI/resources, boot and queue evidence. DOS reads offline files and the selected hive set. Win32 uses native file, registry and configuration queries and qualified bridge evidence. Reject PCI writes. |
| replace, rename, set_attrs, set_value, defer | Apply only the named guarded primitive, in either direction. Stream and verify an exact sibling for replace. DOS supports sealed offline file/hive steps and attributes. Win32 uses native file/typed registry calls and only qualified deferred queue/native installer effects. Unsupported effect/edition combinations refuse. |
| flush, read_durable | Persist and independently classify the exact effect and children, including ownership, namespace, data and attributes. Use the edition barriers below. |
| publish, references, pair_stage/open/close | Verify immutable originals, pre-run files, worker, references and ancestry. Publish the exact recipe bytes durably by generation. Use section 2 for pair callbacks. |
| boot_staged, boot_cut, boot_lookup, dos_live, observe | Prove staged incoming sibling before freeing a canonical name, qualify safe startup and the next cut, prove effective command lookup, and supply independent cold-boot and gate-specific evidence. Never infer boot from a queued effect or a written file. |
| version_api, bridge, bridge_live, input_message, confirm_input, open_log | Win32 binds native version and section 1 evidence. DOS uses LE and qualified local evidence, with no Win32 bridge. Route approved messages and explicit confirmation via winsetup.c. Open only the separately authorized filtered log after admission. |

The underlying SIO maps size/read/write to fixed private S1 directory,
slot bank/selector and generation recipe objects. Recipe id zero is the
S1 existence query. Writes are bounded exact offsets to owned objects.
barrier persists file data and verifies by fresh durable read.
namespace_barrier persists directory and FAT metadata and verifies
entries and chains. ensure_pair_dir and ensure_slot_object provision
the exact directory, bank and selector identities and sizes with
ownership and preallocation checks. remove only unlinks an exact owned
object. now supplies the S1 tick. Leave isolated_repair disabled until
slot isolation and repair are qualified on that layout. Keep private
ancestor entries out of sectors used for startup renames.

s2_attach wraps these as jsize/jread/jwrite/jbarrier/jnamespace/jdir/
jensure/jremove/jnow. bind_recipe is jbind/s2_bind. inspect is jinspect
over durable states; change is jchange, dispatching guarded set_value,
set_attrs, defer, rename or replace for that SStep; effect_barrier is
jflush over flush with independent read_durable before acknowledgment.
observe is jobject, mapping SJ_STAGE, SJ_DEFERRED, SJ_PUBLICATION,
SJ_LIVE, SJ_RESTORED_LIVE, SJ_RETIRE, SJ_FOLLOW and SJ_KEEP to their
existing evidence predicates. Reject missing evidence under those rules.

### Writer exclusion and dispatch

Real DOS requires a single-task kernel and exclusive mounts. Check INT
2Fh AX=1600h, 4680h and 4B02h and known task switchers including
DOSSHELL. Win32 requires the target mutex and an exclusive share-deny
open of the shared lock. Prove DOS/Win32 share enforcement against a
live competing opener. A stale lock marker grants no ownership. After
reboot take fresh exclusion and reselect the complete checkpoint.

S_ENTRY_9X_BOX parses and canonicalizes before dispatch. /LIST runs
in-process with read-only discovery, no children, no writer lock, no
drain and no writes, including /LOG and bridge scratch. For staging
install, /UPGRADE or /UNINSTALL, require the running tree and bind
the exact package or installed Win32 console SETUP.EXE and its
namespace. EXEC that absolute image from the Windows DOS box via
INT 21h AX=4B00h using the qualified synchronous Win32 console
launch path. In the parent take the DOS-box WINDIR environment value
as a candidate, require an absolute drive path, canonicalize it and
any explicit /W with INT 21h AH=60h, and compare volume and directory
identity. Missing, ambiguous or different trees refuse. In the DOS
EXEC parameter block pass a copied environment with all prior
S2BOXTREE entries removed and one S2BOXTREE=canonical-short-path
entry. Preserve the rest of the environment and its DOS terminators.
The child checks this assertion against the actual running tree.
Reject /BOOT in the BOX parser. Emit only
native S_ENTRY_9X_WIN arguments: explicit /UPGRADE or /UNINSTALL,
explicit /YES, /UNATTENDED and /NOPAUSE, explicit component selectors
(/I2C, /SMBUS, /PCIRELOC, /DOS or their /NO forms), and /LOG with
its argument. Preserve accepted /NOPS2 as a compatibility no-op.
Omit /W, implicit install and omitted selectors. The native entry
binds GetWindowsDirectoryA and the running Windows volume. If the
BOX assertion is present, require one well-formed entry resolving to
that exact volume and directory before preflight. A direct native
launch without it still binds the running tree. Resolve the entry
against the same session and repeat tree and identity checks under
writer exclusion. The assertion can only constrain the native
lookup. Native syntax offers no alternate tree selector.

Quote ordinary arguments for the native tokenizer, doubling
backslashes before a closing quote and escaping embedded quotes.
Emit /O last when supplied and append the exact original raw bytes
following that token, including separator and tail spacing. Before
EXEC, round-trip through the production native tokenizer and
setup_parse(S_ENTRY_9X_WIN) and compare operation, flags,
explicit/omitted selectors, log and raw device tail. Refuse NUL,
CR/LF, a changed /O span or more than 126 bytes before the terminating
CR. Supply the length byte and CR.
Forward the child's plan, diagnostics and pending command on the same
console without rewriting them.
There is no temporary command file, PATH search or detached launch.
Wait through the synchronous return and use INT 21h AH=4Dh to
propagate AL unchanged as DOS ERRORLEVEL for AH=0 and AL=0 through 5,
including 4 and its exact next command. EXEC carry, AH nonzero or a
normal exit outside 0-5 returns 1. Pin the verified Win32 image and its namespace through
loading. Native SETUP.EXE resolves the running tree and entry again
before staging. The DOS entry performs no online mutation.

For a new Win32 request, resolve and parse, inspect read-only, warn and
confirm, then do bridge preflight if needed. Reacquire normal writer
exclusion, reselect and compare the exact target and journal (including
absence), and refresh evidence before any target write. A lock or
journal appearing during preflight forces readmission or pending
without a write. For a Win32 continuation, acquire normal exclusion
and reselect the recorded command before any required bridge call.
Move continuation probes after io->lock, with section 1 delegation
and revalidation on return. Confirmations still precede scratch writes.
Offline continuation uses only the recorded real-DOS entry.

### DOS and Win32 barriers

Bind the local FAT volume by device, partition bounds, geometry and BPB.
Validate the sector mapping independently of drive-letter aliases. A
durable read reopens the exact object and compares it with a fresh
volume-sector walk including all relevant FAT copies and directory
entries. Validate full counts, offsets, owner, attributes, chain and
bytes. For DOS use direct BIOS INT 13h EDD packet reads of mapped
physical LBAs, or the qualified INT 13h CHS path on a CHS-only device.
Check status, transfer completeness and media identity. For Win32 open
\\.\VWIN32 with CreateFileA, access and share zero, OPEN_EXISTING and
FILE_FLAG_DELETE_ON_CLOSE. Use DeviceIoControl with the same 28-byte
in/out DIOC_REGISTERS (seven LE DWORDs in order EBX, EDX, ECX, EAX,
EDI, ESI, EFLAGS). Clear unused registers and set input carry. Check
Win32 success, returned register size, returned carry clear and DOS
error on failure. Use an exact-size, resident flat transfer buffer.
Use a packed 10-byte packet containing LE DWORD volume-relative first
sector, LE WORD sector count, and LE DWORD flat buffer address. Use
one sector per call, within the qualified BPB and partition bounds.
Check complete transfer. Where the interface reports no byte count
for the sector buffer, require two successful reads into differently
initialized buffers to produce identical complete sectors under the
read exclusion below. Reject inconsistent data, impossible mapping
and short or failed calls.

| Running edition and format | Interrupt and lock contract |
|---|---|
| 95 RTM, FAT12/16 | DIOC_DOS_INT25 (2), INT 25h packet form, EAX=drive index (0=A:), ECX=FFFFh, EBX=packet flat address. Reject FAT32 before any raw call. |
| 95 OSR2, 98 first edition, 98 SE, Me, FAT12/16 | Same INT 25h packet form. Qualify the packet path for each edition and offered FAT12/16 volume. |
| 95 OSR2, 98 first edition, 98 SE, Me, FAT32 | DIOC_DOS_DRIVEINFO (6), INT 21h AX=7305h, ECX=FFFFh, EDX=drive number (1=A:), EBX=packet flat address, ESI=0 for read. INT 25h supplies no FAT32 fallback. |

For this adapter require a qualified exclusive level-zero logical
volume lock before the raw walk, including read-only observations.
Use DIOC_DOS_IOCTL (1), INT 21h AX=440Dh, CX=084Ah on FAT12/16 or
484Ah on FAT32, BX with BL=drive number (1=A:) and BH=0, EDX=0.
Acquire multi-volume locks in physical-volume order and unwind in
reverse. Unlock with AX=440Dh, CX=086Ah or 486Ah respectively and
the same drive. Check every result and lock/volume identity. The
lock is an adapter coherence prerequisite even where a raw read can
succeed unlocked. Qualify exclusion of ordinary, mapped, kernel and
registry writers and any already queued writes for the locked
interval. Require write-through device operation or a checked
persistence fence on write paths, and prove the raw path bypasses
cached data. Prove per edition, filesystem, driver and device that
these calls and locks actually meet those conditions. Failed lock,
release, cache bypass or persistence proof holds the effect. No
unlocked read fallback is allowed. If a lock acquisition itself can
drain or modify state, preview and read-only inspection decline it.

For a native hive effect, close dirty file and hive handles and
perform RegFlushKey and the volume barrier as ordered below before
taking the read locks. Acquire the locks for all backing volumes
before reading any hive sector. With locks held, read and validate
the BPB, all relevant FAT copies, parent and hive entries, complete
chains, and all sectors of every affected backing hive and its
applicable recovery files. Read the same set again and require exact
equality, including allocation and metadata. Parse only that bounded
captured byte set, requiring structural consistency and an exact
typed effect or absence, with expected unaffected records. Compare
freshly opened typed queries before and after capture, including
identity and absence. Hold on any mismatch. Equality of repeated
sector reads is an integrity check within exclusion. A successful
logical lock call alone does not prove that registry or paging
writers honor it. If Windows can still write any captured hive or its
FAT/metadata under that lock, or the system volume refuses the lock,
keep the cursor active and the result pending without acknowledgment.
Use the authorized maintenance route for offline capture from
independent real DOS with exclusive mounts to classify that state for
recovery. If the live lock cannot be qualified, route the work through
the maintenance path with sealed offline hive effects. Later power-return evidence qualifies the adapter and
cannot retroactively authorize a live cursor advance.

For each Setup-owned typed value, including admitted Options and
Uninstall registration, Setup is the sole admitted writer at the
typed-effect cursor. The target mutex excludes other Setup writers.
No native installer or Configuration Manager cursor may be active.
Hold any edition or route where the OS also writes the owned value.
Query the exact typed state immediately before set or delete and compare
with the sealed before state. Query again immediately after the call
and compare with the sealed after state. Re-query after capture locks
are released, immediately before S1 saves the acknowledgment. Apply
all three edges to the inverse with expected states exchanged. Hold on
any disagreement. Check again at each later cursor, Trial, /VERIFY and
inverse guard. The remaining third-party race inside the registry call
is a 9x technical limit. Its registry API has no compare-and-set and
the level-0 volume lock does not serialize registry writers.

| Barrier | Exact sequence and success condition |
|---|---|
| DOS admission and cache control | Before any mutation inspect the active resident chain and cache configuration. Confirm the SMARTDRV edition with INT 2Fh AX=4A10h BX=0000h and its installed/version response, followed by a per-drive status check. For an admitted active SMARTDRV, disable caching on every touched drive via its drive-minus control (disables write-behind as well). Check utility exit status and the SMARTDRV /S drive table again, requiring disabled read caching and write-behind on each drive. Keep that state through final readback. If the disable, drain or /R result cannot be confirmed on the installed revision, refuse progress. Detect LBACACHE by active FreeDOS boot inventory and a qualified resident/status check even when its filename was changed. Admit verified inactive LBACACHE or a proved active write-through instance. Qualify the LBACACHE FLUSH invalidation and write-through status check separately for each offered FreeDOS release. Require confirmed write-through and successful invalidation before dependent readback, repeating FLUSH at each required cache-invalidation barrier. Hold an indeterminate instance. Unknown caches or ambiguous detection also hold. |
| DOS file or namespace | INT 21h AH=68h on every dirty handle, check carry and critical-error state, then close each with AH=3Eh and check carry. After the last close or namespace-only primitive issue INT 21h AH=0Dh. This reset has global DOS buffer scope, so qualify all mounts that its buffers can touch. Use a fail-on-critical-error handler and require normal completion and the qualified raw metadata result since reset has no portable error return. Then drain SMARTDRV via INT 2Fh AX=4A10h BX=0001h (all drives), then invalidate with its /R control. Verify the admitted interface response, utility status, continued drive-minus state and independent sector result. For any call without a portable status, require the qualified observable postcondition and raw readback. Drain after disk reset, which can emit more writes. Finish with the device persistence check and independent reads. |
| Win32 file or namespace | FlushFileBuffers on every dirty handle, check nonzero, then CloseHandle and check success. Use INT 21h AX=710Dh via VWIN32 DIOC_DOS_IOCTL, CX=0001h for flush and invalidate, with DX set to the affected drive number (DL=1 for A:, DH=0, never 0/default). Check DeviceIoControl return and returned carry/DOS status. Apply separately to each touched physical volume including scratch when placed on the boot volume distinct from the target. Finish with the device persistence check and independent reads. |
| Win32 typed registry | Apply the guarded typed effect. RegFlushKey on a surviving key in each affected backing hive (use its enclosing hive key after deletion), require ERROR_SUCCESS, then close the key handles with checked RegCloseKey status. Flush/invalidate every affected backing volume as above. Take fresh typed queries and the locked raw backing-hive capture specified above. Require exact typed state, including qualified partial states and key absence, before acknowledgment. DOS edits only sealed offline hives through the DOS file and rename barriers. |

| Object | Barrier and independent acknowledgment |
|---|---|
| Inactive journal bank | File barrier on fixed offsets, FAT/entry and full bank bytes including sequence and CRC. Match exact generation and unchanged live selector and peer identities before writing the selector. |
| Selector | Separate file barrier after verified bank, selector bytes and identity from its own sectors, then independently reselect the exact checkpoint and referenced bank. Apply to each S1 pair. |
| Staged file, manifest, recipe, worker, backup | File barrier plus namespace after creation. Walk the exact entry and chain, compare length and sealed bytes/hash, and check adjacent protected objects. |
| Rename, attributes and FAT/directory changes | Namespace barrier even without dirty handles. Check both endpoints, masks, chains, aliases, affected FAT copies, parent and protected journal/worker sectors. |
| Native typed hive effect | Registry row above, then verify raw hive identity, on-media typed value or absence, ownership and unaffected fields. Match normal typed query before advancing. |
| Bridge scratch, request, reply, ownership | File and namespace barrier on the scratch volume at each publication edge. On return repeat the volume barrier after checked child commit and close. Independently verify reserved identities and exact reply bytes before use. |
| Unlink and directory retirement | Namespace barrier on the object's volume. Read the parent slots, aliases and FAT allocation to verify absence and owned-chain disposition, unaffected peers, and required surviving references. |

/LIST and read-only recovery inspection issue no commit, reset, cache
control, invalidate, device flush or RegFlushKey. Use observational
reads of stable sectors and compare with reopened views where those
views can be proved current without drains. A dirty, inconsistent or
unverified view yields unavailable preview evidence or a held recovery
state. Active recovery may run the full ordered barrier only after
fresh exclusion and authorization for the specific owned effect.

### Startup lookup and cut admission

Replace the absolute-path boot_program callback with
`boot_lookup(ctx, plan, checkpoint, gate, effect_or_null, direction)`.
It returns proved, changed or unreadable/unsupported for the whole
route. The plan carries sealed invocations and boot identities. The
checkpoint and gate select the exact normal, trial, restored, bypass
or recovery route. Cover SJ_STAGE, SJ_PUBLICATION, SJ_LIVE,
SJ_RESTORED_LIVE, and SJ_RETIRE, SJ_FOLLOW and SJ_KEEP when they
rely on boot or guard state. The effect and direction supply the next cut and
its allowed endpoint states, or null for a live-only check. Replay
from independently read startup, interpreter, environment and
namespace. Require this check before admission, on continuation
and recovery reopen, at each live proof or refresh, before each
forward and inverse boot cut, and before guard or menu retirement.
Use boot_cut as an additional startup exclusion check.

Bind the actual kernel and effective COMMAND.COM or qualified SHELL
image by canonical name and hash, including COMSPEC/default shell,
FDCONFIG-to-CONFIG and missing-CONFIG shell/AUTOEXEC fallback.
Replay the selected CONFIG/menu branch and actual AUTOEXEC or FDAUTO,
including nested CALL frames, %CONFIG% and other admitted expansion,
GOTO, SET PATH, drive switches and CD. Track current drive, cwd per
drive, ordered PATH, batch frame, arguments and environment. Parse
LH/LOADHIGH including /L region arguments and /S before resolving
its executable. Identify internal commands before external lookup
where that interpreter recognizes them. Replay their state effects
or refuse unsupported behavior. Explicit paths use the named drive
and its cwd for drive-relative forms. Bare commands search the
current directory then ordered PATH on the qualified interpreter.
For each eligible directory try .COM, .EXE, .BAT in that order
when extension is omitted, without PATHEXT. An explicit extension
matches only that extension, including explicit .BAT in admitted
nested CALL. Apply edition-specific CALL, interpreter and batch
semantics, resolving qualified batch and shell identities as well
as external COM/EXE targets. Treat ambiguous or unreadable earlier
candidates as failure. The effective winning path, hash, size and
attributes must match the sealed identity. With one sealed identity
per invocation text, all reachable occurrences of identical text
must resolve to that same identity. Refuse divergent winners and
any replay that cannot be represented within the sealed grammar.

### Sealed route identity encoding

In both 5035h and 5036h use bit 2 (0004h) of the existing LE u16
boot flags to indicate a versioned identity trailer. Bits 0 and 1
retain their existing meanings. Emit the existing body unchanged
when bit 0 is set. Append the trailer immediately after that body
(or directly after flags when bit 0 is clear), before the 5036h
bound-facts extension. Use LE u16 version=1, LE u16 record count
(1-255), then exactly that many records:

| Field in order | Encoding |
|---|---|
| Route | u8: 1 normal, 2 trial, 3 restored, 4 bypass, 5 recovery, 6 maintenance. |
| Role | u8: 1 kernel component, 2 interpreter image, 3 called or chained batch. |
| Occurrence | LE u16, zero-based contiguous ordinal of route control-file reads in replay order. |
| Path | LE u16 byte count 4-127, then canonical uppercase absolute ASCII 8.3 path with drive and backslashes, no NUL. |
| Size and attributes | LE u32 byte count and LE u32 DOS attribute mask. |
| Content | 32 raw SHA-256 bytes over the entire file in logical byte order. |

Order records by route then ordinal. Cover the actual kernel image
set for the selected boot (including separate kernel components when
used), every effective COMMAND.COM/SHELL and any subsequently
entered interpreter image, and each executed CALL or chain batch,
including repeated and nested opens. The sealed startup endpoint
fields still bind CONFIG and the original and guarded startup files.
Build the trailer from independently resolved expected route states
before intent. Require closed replay for each allowed choice and
forward and inverse endpoint state. If the same route ID would need
different ordered control-file records in different reachable states,
hold before intent. Track the bound volumes and actual boot origin
when resolving canonical paths. At every replay gate compare the
complete expected sequence, count and each field, including the
kernel and interpreter actually used or selected for the next cut.
An exact external invocation winner does not excuse a control-file
mismatch. Missing, unreadable, additional, reordered or substituted
control files refuse progress.

Reject unknown flags, version, route or role, malformed or duplicate
ordinals, incomplete coverage, overflow and trailing bytes. A route
that shares a file across roles still records each actual role and
occurrence. Include
the trailer in existing recipe length and CRC. Decode old records
without bit 2 with their original layout. A boot-dependent gate with
no trailer keeps its exact pending command and performs no boot
mutation or guard retirement. Never derive a replacement baseline
from a live changed route. Recipes whose gates do not depend on boot
lookup leave bit 2 clear.

At follow-on child admission, compare the child's trailer with the
sealed parent's trailer. Only records whose control file is an endpoint
of a sealed parent or child startup effect, or whose ordinal shifts
because of such an effect, may differ, and only as the effect predicts.
Carry the kernel, interpreter and every unaffected batch record forward
byte for byte. Hold on any discrepancy before child intent.

Before intent verify whole-sector atomicity at the device and FAT
layers, ordered barriers, directory slots for every forward and
inverse primitive, and no Setup directory allocation or FAT chain
growth in phases 1-3. Preallocate workers, backups, staging, bank
and selector objects and receipt space. Simulate the kernel's
actual slot search and reserve enough capacity for the longest
forward and reverse sequence including unused destination names.
Seal slot, sector, chain and attribute identities. Require isolation
of both S1 pairs: all banks and selectors have disjoint sectors and
chains, and directory entries, FAT metadata and ancestors are
isolated from all mutable startup, hive and payload sectors and
from any repair that could damage a peer. Preserve first originals,
pre-run copies and callable recovery on isolated sectors. Recheck
layout under exclusion before intent and before each primitive.
Native installer/OS rebuild and sealed OS-managed typed registry
effects use their separately qualified allocation and partial-state
rules in the parent design, with no concurrent Setup filesystem
mutation. Phase 2 observes only.

| Atomic sector cut | Admission and startup invariant |
|---|---|
| Same slot or same sector for both endpoints | Admit only if each possible completed sector image is exactly source-only or destination-only with the expected chain and mask. Prove no additional writes to aliases, FAT or protected entries. On 95 require the IO.SYS physical slot preserved in both directions. |
| Destination slot in another sector, destination first | A cut with both names pointing to one chain is refused before intent, even when both names appear harmless at boot. |
| Source sector first, destination in another sector | A cut missing both names is refused before intent, even if the target cannot boot. |
| Other multi-sector writes within a rename | Admit only if all write prefixes and observable reorderings are endpoint-equivalent. The one sector changing the visible endpoint must atomically transition both names. Every additional sector write must preserve that invariant, startup safety, FAT ownership and protected objects. Refuse a split endpoint, orphan LFN, changed chain or torn sector. |
| Attribute clear and restore | Separate sealed sector operations before and after each rename. Require exactly the prior or intended mask on the same entry and prove startup and hold at all intermediate masks. Reverse in exact reverse order. |
| Distinct hive sub-renames, either direction | Verify all hold names before the first sub-rename and across the intermediate absent canonical hive, with exact saved sibling and incoming sibling. Every individual rename obeys the atomic endpoint rules. Release only after all hive effects, typed values, boot dependencies, and reverse obligations are durable. |
| Acquire or release IO.SYS, WIN.COM, VMM32.VXD | Cut each internal metadata write and between each separately sealed rename and attribute effect. Acquire in that order from independent DOS and release in reverse. Only the complete old startup may run during partial acquisition. No payload mutation until all hold endpoints are durable. During release the remaining hold must prevent an incomplete profile from running. At the last release edge prove complete new or restored old startup. Reversal follows the same invariants. |

Enumerate cuts on actual slot layouts before intent, including any
delayed or reordered metadata sectors the kernel can expose. For DOS
startup edits require old profile, qualified guard or complete new
profile at each reachable boot. A classified damaged endpoint never
authorizes progress. A layout reaching one is held before intent.

| Rename and journal state | Allowed action |
|---|---|
| Before | Owned source only, destination absent. Verify namespace, exact chain, bytes, attributes, owner and no affected LFN aliases. Use same-directory INT 21h AH=56h in real DOS with the sealed unused 8.3 sibling. Check endpoints again immediately before rename. |
| After | Owned destination only, source absent. Recheck entries and chain after barrier, then advance. Inverse uses the same checks with endpoints reversed. |
| Incomplete | Only a documented cut between distinct renames can continue, with startup/hold proof and verified saved bytes where the recipe permits repair. Both endpoints missing in one rename is blocked unless a separate sealed recovery rule proves the saved copy. |
| Foreign or cross-linked | Hold on collision, changed attributes/owner, duplicate chain, orphan LFN, unexpected FAT state or unreadable proof. Preserve both names and the recovery worker. |
| Intent / Apply / Trial | Flush workers, backups, staged files and intent before effects. Preserve startup-safe states and exact inverses. Advance cursor only on durable endpoint readback. Use the sealed pending command and require the matching cold-boot/live gate. |
| Reverse / committed / cleanup | Reverse only owned expected state to pre-run, retaining first originals. A committed record follows S1 cleanup. Clear references before retirement and retain callable recovery on blocked inverse or cleanup. |

## 5. Fixtures and cuts

Run baselines, then seed each fault independently and require its
designated assertion to fail. Extend fakes2 and S1 fakesio with
separate working/durable bytes, namespace, cache, locks, registry
and boot state. Cut before and after each write, close, barrier,
readback, selector, lock transition and acknowledgment, including
reverse and cleanup. Reopen from durable state only, crash again at
each recovery edge, and require bounded progress or stable pending
once faults stop. Reuse the S1 command/journal and pairing fixtures,
tsetup2.c and its golden streams, ts2pair.c, ts2boot.c, ts2opts.c,
the existing probe stubs, winfix.c, thavedisk.c and setupcheck.py.
Persistent fakes for the bridge scratch namespace and the generation
namespace keep a working view and a durable view. A barrier or an
edge that returns OK publishes the working view, and a crash restores
the durable one. Fixtures cut an unlink before its barrier and require
the object back after the crash, recreate a scratch lock after its
durable removal and require cold reopen to hold. Retirement fixtures
check a durable ancestor reference and a live reference to a staged
generation while the dispatcher starts from an idle journal. The bridge
runs from the Win32 parent. Its persistent fixtures run on the Win32
host leg and in the DOS pair executable. The DOS fixture images stay
within the emulator's conventional memory. Each group compares its
ordered list of fixture completion markers with the expected list. A
truncated fixture fails the group even when all its assertions passed.

| Failing fixture seed | Assertion that must catch it |
|---|---|
| Launch wrong image/extender, search PATH, use local worker before it exists, or accept launch before child exit | Only exact distribution or recorded local entry runs, and report use follows waited successful exit. Include old install with neither local worker nor reply slot and continuation with media removed. |
| Probe at preview, before warning, or after declined confirmation, missing input or unattended warning | No launch or scratch write. Required live report withheld with independent input still refuses before target staging, logging or provisioning. Option (b) without required live evidence succeeds with confirmation. |
| Lost delegation, share ignored, competing lock, stale marker, target/boot/provider/journal swap | No stale success, unowned cleanup or target write. Include an absent lock that appears and both directions of reboot handoff. |
| Torn OWN/REQ/RPL, dropped scratch barrier, lost child acknowledgment, stale nonce, wrong CRC/size, foreign or incomplete residue | Consume only a current durable reply and remove only exact owned paths. Repeat cuts during cleanup. Separate absent/unreadable and DOS-only/mixed/reused reports. |
| PM lookup/call wrong, FFFFh accepted, any V86 call, DOS word substituted | Check exact 1684h/AX=0 sequence, EAX/ECX, DOS option provenance and unchanged restore state. |
| Pair missing, swapped, wrong generation, unsealed, altered after open or after staging, stale native identity | Block before intent or offline handoff consumption. Include same-MS/different-LS, malformed resources and INF, retired PCI class, wrong catalog set, WIN4G and legacy-only effects. |
| SMARTDRV ignores 68h; LBACACHE FLUSH or write-through status is indeterminate; failed invalidation, 0Dh/710Dh/RegFlushKey failure, cached or short read | No durable progress. Crash after each call to expose lost data or namespace. Include a cache/device whose successful write status hides loss. |
| Earlier MOUSE.BAT, PATH/cwd change, replacement at sealed name, CALL/LH shadow | Independent lookup and cut proof refuse before the next rename or guard retirement. Include stock FreeDOS and MS-DOS fallback paths. |
| Duplicate start cluster, both missing, orphan LFN, rename collision, changed attributes or owner | Classify before/after/qualified incomplete exactly and hold foreign states without deleting aliases. Cut each forward/inverse rename and attribute change. |
| Lost intent, torn bank/selector, premature cursor, reordered cleanup, foreign takeover | S1 selects only qualified durable state, preserves originals and unrelated state, recovers exact pre-run state or retains a callable pending worker. |
| DOS-box and native dispatch | Round-trip /W:C:\WINDOWS /UPGRADE /NOI2C /LOG "C:\MY LOG.TXT" /O  /NOI2C   /NOKBC using the canonical running C:\WINDOWS tree. Require emitted native arguments without /W and with the original /O bytes intact. Exercise omitted selectors, explicit selections and uninstall without /O. Inject foreign /W, a falsified WINDIR plus matching /W, a conflicting or malformed tree assertion, /BOOT, raw-tail alteration, overlength, wrong writer, EXEC carry and each abnormal AH. Parse actual child arguments and propagate normal 0, 1, 2, 3, 4 and 5, with exact pending command for 4. /LIST with /LOG and pending state starts no child and makes no writes. Inject competing lock or journal between probe and writer admission. Continuation probes follow lock and checkpoint selection. |
| Persistent bridge cuts | Cut before RSV and OWN, between delegating closes, after launch before child lock open, on reply close failure, after lost exit status, during partial reacquisition and after parent death before consume. Substitute a cwd with a second valid reservation whose local RSV, OWN and REQ agree, with no shared lock. Wrong launch key must leave both replies untouched. Cut at every unlink, including immediately after scratch-lock absence becomes durable with RSV still present. A new cold-boot parent removes only the exact suffix without recreating a lock. Repeat with same-boot orphan, changed RSV/map, reappearing lock and contended shared lock, all held. |
| Post-pair_close consumption | Substitute either media member before or between copies, replace a staged member or generation after validation, remove or substitute INV.MAN, and try an older unbound suffix recipe. Replace incoming Vhhhhhhh.h with a different chain containing identical bytes, then with different bytes, leaving the entire generation intact. Inject before handoff and after hold just before rename. Require no affected rename or false acknowledgment. For online bind substitute the staged INF before the native call, or alter the actual SYSTEM image, INF, PNF or binding after a legitimate install with staging intact. Require refusal before cursor advance or Trial and preserve the exact pending command. |
| SETUPX replacement during source reads | Attempt write, delete, rename and alias replacement of the staged INF during native INF parsing, and of the staged image during the native image copy. Attempt generation or ancestor substitution while those reads are open. Require exclusion and prove the actual bytes read and image activated come from the pinned files. Inject ineffective sharing, incompatible opens and a deferred source read past pin release. Refuse qualification even if a later result check could pass. |
| Delegated lock tail and failed return | With a delegated lock, accept a 40-byte path at a 126-byte tail and reject 41 before scratch publication. Enter continuation with the shared writer lock held, fail or make its return uncertain, and assert authority is clear and zero S1 journal writes. |
| Pre-seal staging cuts | Cut before ownership is durable, after incoming sibling allocation, after failed source preparation, and after durable recipe publication before durable S1 intent. In the last case reselect the preceding generation, prove reference clearance, remove the exact orphan recipe and clean the owned residue with the cleanup barriers. Cut during retirement-record publication and verify that no unlink proceeds without durable proof. Cut before and after each unlink and its barrier. Repeat with a durable reference from either bank or a retained recipe, with unreadable reference evidence and with substituted recipe or sibling identity. Preserve referenced artifacts and hold uncertain or foreign residue. |
| Final directory removal | After durable removal of the in-directory proof, reopen with the exact empty directory and the sibling retirement record. Cut before removal, after removal before the barrier, and after durable directory absence. If the exact empty directory survives, remove it first. If it is absent, prove durable absence and chain disposition before unlinking the surviving record. Hold a substituted directory or uncertain absence. |
| Final retirement-record unlink | Cut before unlink, after unlink before the barrier, and after durable record absence. On reopen verify directory absence and chain disposition again. Retry against the exact record if it survives. When both are absent, verify both names, aliases, allocations and all other reservations are clear before reusing g. Hold a torn or substituted record. |
| Image-publish codec, shape and S1 execution | Seal and decode through both real codec formats and check all descriptors including absent slots. Accept the adjacent save/incoming pair and refuse reordered, non-adjacent or third-effect overlap, including SP_FLAT_FILE. Refuse layouts that require separate canonical, incoming or save attribute effects for forward or inverse publication, including side-name steps just outside the adjacent pair. Execute through S1 with old image present and absent and prove attributes at both endpoints in both directions. Cut between the two moves and between their inverses for the two-move case. Cut before and after the lone move and inverse for pre-run absence. Drive every move and inverse through the guarded rename. Before each rename move the vacant destination slot and, for the incoming move, change the saved old image while incoming and canonical still match, and require no move and no acknowledgment. |
| Typed writer edges | In forward and inverse, seed a foreign writer before the set and after capture. The pre-query catches the first edge. The pre-ack query or next gate catches the second. Assert no silent inverse overwrite and no acknowledgment after a detected mismatch. |
| Child trailer continuity | At follow-on admission change the interpreter or a nested batch while leaving program winners and startup facts unchanged. Hold instead of adopting live bytes. Accept only the exact predicted endpoint and ordinal changes. |
| Independent durability faults | Delay DOS, SMARTDRV, LBACACHE, VFAT or device writes independently. Fake successful flush with lost metadata. Drop or reorder bank, selector, reset, drain, invalidate, typed hive flush or unlink completion. Inject wrong DIOC, wrong drive base, wrong packet or SI, unsupported RTM FAT32, carry and a short transfer with API success. Change a hive page, FAT link or hive entry between reads, including under a lock that reports success but allows an OS writer. Require held cursor and no acknowledgment, even when the fresh typed query succeeds. Assert RegFlushKey and checked close before volume flush, separate barriers on each touched volume, and no drain on /LIST or inspection. |
| Pre-intent layout and startup proof | Seed non-atomic sectors, full directory, directory or FAT growth, shared bank/selector sectors and journal ancestors in startup sectors. Cut within same-slot, same-sector and split-sector renames in both sector orders, at attribute masks, hive sub-renames and all three hold edges in both directions. Assert refusal before intent for unsafe layouts. |
| Route replay | Inject cwd/PATH COM, EXE and BAT shadows, explicit extensions, changed per-drive cwd, internal command precedence, nested CALL, LH /L and /S, FDCONFIG fallback and missing CONFIG. Repeat one invocation with different winners. Independently replace a kernel component, COMMAND.COM, selected SHELL and a nested called batch with all sealed program winners intact. In the batch case change whether a command runs or its order. Replay at reopen, forward/inverse cut and guard retirement and assert refusal. Decode bit-2-clear originals and hold dependent gates. Seed unknown version, truncated hash, misordered or missing records and trailing data in both formats. |
| Interim reader and dispatch | Use shipped old and reduced pairs, legacy WIN4G distribution versus filtered installed copy, old PCI class versus reduced, 2047/2048 bytes including comments and 4000/4001 physical lines. Stub preflight error and access-denied primary or installed image, including a valid sibling. Assert no fallback on access failure, conservative warning for unreadable installed image, and preflight-before-staging from the linked dispatch trace. |

## 6. One combined guest campaign

Run on box3 disposable overlays. Expand the rows below as specified.
A missing combination is held. Record exact boot, filesystem and cache
configuration, manifest, image/INF/entry/worker identities, expected and
observed provider evidence, lock and barrier outcomes, cut point,
pre/post durable identities, restore state, input and pass/fail/held in
docs/testing and the affected README. Pin file versions by hash and both
resource words. Use the same evidence columns for every expanded row.

In the table, O is VxD file 0.1.0.0 with PM AX=0 returning version
0122h and capability 80000013h. R is 0.2.0.0 with 0122h/80000012h.
S is 0.2.1.0 with 0122h/80000032h. Obtain these via protected-mode
INT 2Fh AX=1684h and the PM entry, independently corroborated by the
loaded image identity. Dp and Ds are the legacy DOS resident fixtures
for this guest matrix. Their separately observed version and word are
0122h/8000001Fh (prefix) and 0122h/8000003Fh (suffix), with the
manifest-pinned resident pair and baseline input routes. Obtain them
through a separate PL/AT AL=00h observation of the validated block,
reading version at 4 and capability at 16, and corroborate the bridge
presence and option words at 20 and 2046 from that resident. For a
reused block compare address and DOS words before and after VxD load.
Its reuse must preserve Dp or Ds even when the VxD reports S. Absent
means a qualified absence, and unreadable means the explicit failure
status. For offline rows VxD absent means no Windows provider is
running. Fixture providers are absent during maintenance unless the
row calls for a later resident trial. Never use a V86 service.

| Required guest row and expansion | Expected VxD evidence | Expected DOS evidence | Required result |
|---|---|---|---|
| Win32 and DOS-box entries on each of 95 RTM, 95 OSR2, 98 first edition, 98 SE and Me, each with O, R and S | O, R or S as pinned | Absent | Compare the actual waitable console dispatch, selectors and ERRORLEVEL; wrong tree refuses, /LIST starts no child and writes nothing. Test old distribution probe without local worker/reply slot and exact installed probe/worker after media loss. Observe real DPMI/loader and any extender, wait, sharing, close, durable reply and cleanup. |
| Resident-only on each applicable 95/98 edition, prefix and suffix | Absent | Dp or Ds as pinned | Independent block observations and bridge presence/options agree; cannot pass a required VxD pair. |
| Mixed on each applicable 95/98 edition, separate and reused blocks, prefix and suffix residents | S | Dp or Ds as pinned | Both observations agree with their providers, including unchanged reused DOS block and distinct PM capability. Me has no mixed main profile. |
| Receiver absent/held, alternate input, keyboard missing, pointer missing, unattended warning, absent report and unreadable report, each edition | O for old-input warning, or injected absent/unreadable on report-failure legs | Absent | Refusal leaves target and journal bytes exact. Confirmed option (b) with independent input can proceed without a live report when permitted. Confirm keyboard/pointer through restart and recovery on admitted paths and no queued or performed PS/2 restore. |
| Real-DOS maintenance on each offered kernel/build, FAT variant and cache configuration | Absent | Absent in maintenance | Run separate cache-free rows for MS-DOS 6.22, independent 95 RTM/OSR2 and 98 first edition/SE maintenance kernels where offered, and offered FreeDOS kernels. Me uses independent media and qualifies every offered maintenance kernel separately against its target. Repeat each offered SMARTDRV configuration with write-behind initially on and initially off and prove the disable/reset/drain/invalidate order. Include verified inactive LBACACHE on offered FreeDOS releases and the separate active-cache rows below. An additional offered kernel or cache combination requires its own row. |
| Stock COMMAND resolution per offered DOS kernel and interpreter | Absent | Absent for lookup; Dp or Ds for a pinned resident trial | Execute actual startup with marker COM/EXE/BAT winners, explicit extensions, cwd and ordered PATH shadows, drive-relative and per-drive cwd cases, internal commands, nested CALL, LH /L and /S, SHELL and missing CONFIG/FDCONFIG fallback. Change each winner after preflight and require hold. Compare actual MemMaker handling and resident option tail on MS-DOS and FreeDOS. |
| Journal and generation persistence on every offered writer/volume/cache route | S online, absent offline | Absent | Exercise scratch on target, on the common boot/target volume and, where distinct, on boot as a separate volume from target. Refuse a third-volume placement before reservation. Cut at bank write, close, flush, readback, selector write, flush and readback independently for both pairs. Cut request/reply, generation publication and the post-scratch-lock cleanup suffix. Hard power return and independent sector inspection must show exact S1 selection and durable references or exact pending state. Check metadata loss despite passed file flush. |
| Pre-intent sibling publication on each admitted migration route | S at verified restart, absent in maintenance | Absent in maintenance | Begin with old image present and absent in separate legs. Verify the generation and sibling hashes before intent. Remove distribution media, consume the maintenance handoff, acquire all holds and trace canonical publication by AH=56h with no phase 1 payload write. Independently verify canonical chain and hash and unchanged generation after publish and inverse. Repeat with a competing sibling substitution before handoff and at the final guard. |
| SETUPX online fresh bind on 95 RTM, 95 OSR2, 98 SE and Me, with a probe on 98 first edition | Absent before binding, S on authorized Trial restart | Absent | Qualify the 16-bit call, exact devnode and staged INF, source pins through the actual reads, copy or reuse, activation and restart. Attempt replacement during both native reads. Record the 98 first edition outcome only pending explicit qualification. Cut on both sides of the handoff save, on both sides of native effects and before /RESUME verification. Check the actual SYSTEM image and installed INF hashes, the edition-qualified PNF expectation and effective typed binding. Seed altered installed output and require a pending mismatch with repair or rollback before Trial. |
| SETUPX PNF qualification on Windows 95 (RTM and OSR2), 98 SE and Me | Absent before binding, S on authorized Trial restart | Absent | On box-3 (owner platsetup2), record for each edition/build the devnode's effective InfPath, the installed INF hash and whether the 16-bit SETUPX install writes the companion PNF. Record its exact hash when present. Pass when the sealed expectation for each edition (expected absent or exact hash) matches durable readback. Repeat with the opposite presence and, when applicable, a different hash. A mismatch keeps the cursor pending and offers Repair, with Rollback when reversible. Use Have Disk plus hash checks on editions without a qualified SETUPX path. |
| Manual Have Disk fallback on editions without a qualified SETUPX path | Absent before binding, S on authorized Trial restart for an exact admitted result | Absent | Observe zero SETUPX calls from Setup at the handoff and on the exact /RESUME while the devnode remains unbound. Require k=0 and the same command pending for manual action, with no Trial. Then run with the recorded private INF and repeat with a wrong folder containing a different candidate. Verify what Windows installed at copy and activation, then check hashes and binding on /RESUME. A mismatch leaves k=0 pending with repair or rollback and no Trial. Prove safe cuts and guarded recovery or hold the fallback. |
| Active LBACACHE on each offered FreeDOS release | Absent in maintenance | As required by the route | Verify write-through status, run the qualified FLUSH, and prove invalidation and independent durable readback. Cut each barrier. Repeat with a failed or indeterminate FLUSH or status and hold without acknowledgment. |
| FAT namespace and startup hold on each supported target and maintenance route | Absent at cut; pinned O, R or S at authorized Windows boot | Absent in maintenance; Dp or Ds on a pinned mixed trial only | Exercise every supported slot/sector layout and attributes, including IO.SYS physical slot on 95, same-sector two slots, split-sector layouts refused, hive sub-renames, all acquisition/release and reverse steps. Cut within writes and between primitives. On power return and bypass verify old/held/new startup, byte-exact MSDOS.SYS, no unsafe boot and exact recovery with media removed. |
| Win32 file and registry persistence on each edition | S before and on authorized live restart | Absent | Trace successful FAT12/16 INT 25h reads and FAT32 7305h reads on each eligible edition and volume. Prove coherent native hive capture under the qualified lock before advancing. Attempt ordinary and native registry writes during the sector walk and verify exclusion or a held cursor. Cut power independently around FlushFileBuffers, 710Dh, RegFlushKey and typed acknowledgment for create, update, removal and inverse. Read FAT and hive on independent boot before Windows repair, then compare restarted typed values, absence and unrelated keys. |
| FAT file identity on Windows 98 SE and Windows 95 (RTM and OSR2), on each applicable FAT variant | Absent | Absent | Run the file identity leg below on box-3. Owner is lane platsetup2. Hold each edition and FAT variant until its identity evidence passes. |
| Cross-environment exclusion on each edition and offered real-DOS handoff | S in Windows, absent in independent DOS | Absent | Keep a live competing opener in the other Windows/DOS-box context for preflight, delegation and lock return, in both opener directions. Verify deny-read/write against the identical lock and no writes on contention. Hold a live conflicting mount for offline admission and require refusal. After crossing boots in either direction, require new exclusion and checkpoint selection. Cut parent death before child lock open and before reply consume. |
| Installed removal on each edition | Pinned installed provider before withdrawal, absent after verified withdrawal | Absent for Windows-only or pinned Dp/Ds until admitted mixed withdrawal, then absent | Cut Uninstall-key effect and flush, Win32 parent exit and proof handoff, offline image unlink, directory retirement and every terminal journal suffix write and deletion. Verify key/image persistence after power return, callable external worker, exact journal and pending command until obligations and references clear. Repeat with media absent and blocked inverse. |

### FAT file identity observations

On each box-3 overlay, use private files with exact 8.3 names. For each
open, record the edition/build, FAT variant, volume, path, physical
directory slot (directory sector and entry offset), size and content
hash. Record the return status and error or carry, and the raw volume
serial, index high, index low and both creation-time words from Win32
GetFileInformationByHandle and DOS-box INT 21h AX=71A6h. Compare both
interfaces for the same file. Record the nonce trailer for reserved
files.

1. Create a file and a distinct same-byte sibling. Open each, close,
   and reopen by the same path. Require successful matching tuples
   across APIs and reopens, and different indices for the two live
   files on the same volume.
2. Close and rename the original to a vacant 8.3 name on the same
   volume, then reopen it. Require the original name to be absent,
   the content hash and tuple to be unchanged, and the sibling to
   retain its own tuple. Record whether the rename changes the slot.
3. Replace the renamed file with a different file at that same path.
   Test both a changed-content replacement and a same-byte replacement,
   including a delete and recreate that reuses the directory slot.
   Reopen after each replacement. Require the volume serial to stay
   the same. Record whether each interface reports a reused index or
   creation time. Retain the slot and hash observations to distinguish
   path, slot and content reuse from identity continuity. For a
   reservation file with a new nonce, record the under-lock refusal
   even if the reported identity collides. Also record refusal of an
   identical copy at a different identity and acceptance of the original
   reservation.
4. If either interface fails, returns an unusable value, disagrees
   with the other, changes across reopen or rename, or returns a
   duplicate or reused index in these comparisons, record the raw
   observations and hold identity qualification for that combination.
   Exercise the affected adapter path and record its actual disposition.
   The bridge must refuse unavailable identity and the edition must
   stay held for bridge operations if the identity is non-unique.
   Where a file adapter supports fallback, verify that it compares
   both hash and slot under exclusion and refuses either mismatch or
   unreadable evidence. Otherwise require refusal. Record the result,
   the exact pending command if any, and unchanged journal, reply and
   namespace across refusal. An adapter accepting an ambiguous tuple
   fails this leg.

Host fixtures prove dispatch logic, ordering and classification. Guest
rows prove actual COMMAND, DPMI/VMM and extender behavior, cross-environment
sharing, cache, FAT and hive persistence, and live input continuity.
This single campaign qualifies the adapters. Separate release boot,
native bind, manual fallback, migration and removal gates still apply.

## 7. Build and package wiring

- build-win.cmd links S1 and S2 with s2dosio for DOS SETUP.EXE,
  PLATINST.EXE and PLATUNIN.EXE using separate entry definitions and
  the 16-bit large model. Preserve the 12,288-byte worker stack bound
  with checked, caller-owned segment-bounded buffers off stack.
  Build the 32-bit waitable SETUP.EXE with s2winio, the native version
  shim and the verified DOS-box probe. Check imports against 95 RTM
  and make the probe and any pinned extender required outputs.
  Keep build.cmd paired DOS/VxD outputs and existing image/link gates.
- Keep test.cmd and run.cmd --setup-s2 routing through setup-s2.cmd.
  Link both model fixtures and production adapters against syscall
  stubs for fault tests, retain native compile/link checks and the DOS
  emulator run, compare golden bytes/traces, and propagate both exit
  statuses. Keep the section 3 interim targets and the Step A gates.
- Bind DOS and win1-3 media to their own DOS entries/worker manifests,
  the admitted loader/core and modules, and applicable pci-4g.
  Preserve qualified early Windows input and exclude new mouse/input
  payload. For 95-98-me include Win32 entry, DOS workers, probe and
  any required verified extender, paired 0.2.1.0 PLAT.VXD and
  PLATDEV.INF and applicable bus/pci-4g. Stage the exact local
  continuation set with recipe-bound identities. Admit the optional
  DOS pair only for qualified 95/98 main profiles.
- Check PLATDEV.INF for exact approved I2C models, System class and
  DevLoader, qualified Options effects, no retired PCI class or WIN4G
  copy effects, and no pointer/mover side effects. Exclude PLATMOU.INF,
  PLATMOU.DRV, PLATMO12.DRV and PLATWHL.EXE from 95-98-me media.
  Check family manifests, paired hashes and excluded files. Keep
  candidate packages outside free/ through the S4/S5/S6 gates and
  repeat affected qualification after any byte change.
