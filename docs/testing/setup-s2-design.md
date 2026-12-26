# Setup S2 design

The NT input code described here moved to rdc-winhid (record 0018, slice P-NT).

Companion to 0008 sections 2, 3, 4, 5.1 and 6, including the 0009 pairing
amendment to section 5.1. Implement the sub-slices in order, starting each
with failing fixtures. Keep the current src/host/9x paths until
the 0007 section 3 move. Live VxD delivery and the NT executor have separate
designs. All proposed identifiers and fixture descriptions here are internal.
Mark every new user-visible string DRAFT until agreed, including help, plan
labels, prompts, diagnostics, pending reasons, log text and package descriptions.
The outage and refusal quotations below are approved text. Render commands from
the recorded target and worker, with any new surrounding wording marked DRAFT.

## Setup strings

These are the Setup strings of sub-slices 0 through 4 beyond the approved warning and refusal of record 0008.

| Source | Context | Exact text |
|---|---|---|
| `src/host/9x/setup/s2early.c:6` | Early Windows enhanced-mode write restriction | Setup does not change Windows 3.x enhanced-mode files yet. Keep the package that works there now. |
| `src/host/9x/setup/s2input.c:35` | Independent input prerequisite displayed with the outage warning | Independent working pointer and keyboard are required through restart and recovery. |
| `src/host/9x/setup/s2input.c:39` | Required live facts unavailable during preview, admission or continuation | Setup could not read which input drivers are running. |

The S2 host gate also has the following diagnostics. They are host-only and need no approval.

| Source | Context | Exact text |
|---|---|---|
| `src/host/9x/test/setup-s2.cmd:50` | Missing DOS planner stack checks | DOS planner stack checks are missing. |
| `src/host/9x/test/setup-s2.cmd:83` | Configured emulator missing | Required DOSBox-X kit not found. |
| `src/host/9x/test/setup-s2.cmd:90` | Resolved emulator missing | Required DOSBox-X kit not found. |
| `src/host/9x/test/setup-s2.cmd:94` | Emulator time limit exceeded | DOSBox-X timed out. |
| `src/host/9x/test/setup-s2.cmd:133` | Stack mutation returned an unexpected status | DOS stack mutant was not caught. |
| `src/host/9x/test/setup-s2.cmd:137` | Expected stack pointer diagnostic missing | DOS stack mutant did not fail on the minimum SP. |
| `src/host/9x/test/setup-s2.cmd:141` | Unexpected stack paint diagnostic | DOS stack mutant failed on the paint scan instead. |
| `src/host/9x/test/setup-s2.cmd:144` | Expected stack mutation failure confirmed | DOS stack mutant caught by the minimum SP. |
| `src/host/9x/test/setup-s2.cmd:167` | Fixture gate failed | S2 fixture build, emulator or golden comparison failed. |

## 0. Shared provider pairing

Land the pairing unit and its failing fixtures before wiring any family
planner. Add src/common/setup/pairing.c and pairing.h, exporting
sp_pairing_check(const SManifest *, const SInventory *). The DOS, Windows
1.x to 3.x and 9x planners call it directly before any write. sp_validate
requires an SP_VERSION 4 plan and calls the same unit for NT rows. Start
a validated plan through sp_start under the writer lock before journal
staging. NT install and upgrade use the offline candidate's image and
manifest at admission and recheck them under the lock before dependent
forward effects. Post-load Verify compares the loaded provider identity
and logical transport before releasing the hold. NT uninstall stays
callable if the provider failed to start and needs no candidate or live
pairing evidence. Inverse guards use ownership, observed state and
the saved inverse. For restored live proof, check the restored provider
against the sealed pre-run pairing when one was required.
When flat admission depends on a live provider, require its reported
capability word from qualified read-only evidence, including the section 4
probe when needed. On-disk identity qualifies the offline candidate.
Without a required live report, return SP_PREREQUISITE before target
staging, provisioning or logging. Section 4 defines the conservative
old-input upgrade decision and the separate preflight scratch lifecycle.

S1 uses SP_VERSION 3. S2 moves to SP_VERSION 4. It adds flat_provider
to the manifest and inventory and require_live_flat to the manifest.
The NT inventory carries nt_i2c_candidate for the offline image and
nt_i2c_live and nt_i2c_transport for the loaded provider. Recognize five
manifest bindings: no pairing required, flat native v1, flat suffix,
legacy NT logical acquisition and WDM logical acquisition. Match the inventory's verified
manifest identity, file version and capability word to the admitted
provider row. Verify offline candidates by image identity,
version and hashes, and verify the reported capability word on the live
provider. Record explicit absence for a raw image's file version or an
unavailable capability word. Preserve existing ownership checks and
pairings for native v1 callers.

| Provider | Evidence for the required binding |
|---|---|
| 9x PLAT.VXD | Step A 0.2.1.0 / 80000032h or Step B 0.3.1.0 / 80000022h. |
| Enhanced-mode PLAT.386 | 0.1.1.0 / 80000033h with input and interim I2C. |
| DOS PLATDRV.SYS and PLATCORE.BIN | Verify both raw files by membership and hashes in the same manifest and check the resident word separately. For suffix consumers, require a suffix-bearing word from the DOS accepted set in record 0008 and match the selected manifest. |
| NT legacy or WDM | Verify the actual I2C provider using `IOCTL_PLAT_I2C_LOGICAL_ACQUIRE` on legacy NT or `IRP_MN_QUERY_INTERFACE` for the native v1 I2C child interface on WDM, including when the input package selects RDCPS2.SYS. Record absent transport explicitly. |

Require VALID (80000000h), BUS (02h) and I2C_SUFFIX (20h) for the flat
suffix binding. Require the exact version and full capability word for
an admitted suffix-bearing image. Later provider rows must declare the
required binding and match their declared version, capability and
ownership state.

For the mixed 95/98 trial in section 6.3, admit the retained old DOS pair
under the new Windows payload as a provider combination. Check the old
loader and core against their sealed manifest and require their exact
resident layout and reported capability evidence. A prefix-only old
resident is admissible on the prefix path, using native v1 pairing for
that block. Check any suffix binding separately against its actual
provider. The new VxD's capability word is evidence for the VxD only.

Start with fixtures in src/common/setup/test for the verified pairs and
native v1 pairs. Reject unknown binding values, missing evidence, wrong
manifest identity, wrong version, wrong capability word, raw DOS
loader/core skew and an unmodified prefix-only pair at a suffix consumer.
Separately reject a matching version with bit 20h clear and a prefix-only
version with bit 20h forged. Accept legacy NT with its logical IOCTL and
WDM with its logical child query at Verify. Refuse missing or swapped
logical transports at Verify, and allow dependent forward work with a
verified offline candidate while the new provider has yet to load.
Reject a version 3 plan through sp_validate and assert that pairing
refusals through sp_start precede journal staging and writes. Wire
pairing.c and the
fixtures into the S1 src/common/setup/test/test.cmd 32-bit host and 16-bit
DOSBox-X runs. Include pairing.c in its 16-bit Windows compile check.

## 1. Dispatch, inventory and transaction adapter

Keep winsetup.c as the entry, console, prompt and exit-code layer. Put C89
interfaces in setup/s2.h and split implementations as named below. Use
setup_parse, setup_select and setup_result from S1. Bind SInput to the raw DOS
tail or Win32 command line, including original /O bytes. Use caller-owned
bounded spans, explicit little-endian fields and checked offsets. Keep the
SWorkspace and streaming buffers off the 16-bit stack and within segment
limits. Use setupini.h for tested text parsing where it preserves exact bytes
and absence. Its legacy save/replace routines do not establish S1 durability.

| File | Proposed C API and contract |
|---|---|
| s2plan.c | int s2_inventory(const S2IO *, const S2Target *, S2Inventory *); int s2_plan(const SCommand *, const S2Inventory *, const S2Media *, const SRecipe *, SPlan *); int s2_guard(const SEffect *, const S2Inventory *, SJDirection); |
| s2recipe.c | int s2_seal(const SPlan *, S2RecipeStore *, SRecipe *); int s2_bind(const SCheckpoint *, const S2RecipeStore *, SPlan *, SRecipe *); int s2_execute(const S2IO *, SWorkspace *, SCheckpoint *, const SRecipe *, SRequest, SResult *); |
| s2dosio.c, s2winio.c | int s2_dos_io(S2Context *, S2IO *, SIO *); int s2_win_io(S2Context *, S2IO *, SIO *); bind real adapters to one target. |
| test/fakes2.c | void s2_fake_init(S2Fake *, S2IO *, SIO *); void s2_fake_crash(S2Fake *); extend the S1 fake for target objects, boot and native installer effects. |

Use SP_VERSION 4 from sub-slice 0. Extend the shared SPlan and SEffect
for flat planners through the family-specific effect kinds and encoding
below, with no further SP_VERSION bump. Discriminate target families
before decoding their objects. Add DOS startup, INI/file publication,
FAT rename, 9x hive swap, typed online registry, startup hold and native
bind observation kinds to the common effect record. Share state, ownership, first originals, pre-run references,
dependencies and exact inverse fields. Keep the NT rule table closed and
use separate closed DOS/early Windows and 9x tables. Each rule fixes the
kind, admissible scope, object identities, state types and allowed
children. A mixed recipe must satisfy both tables and the cross-family
boot rules in section 6. Mixed Apply cursor zero owns only the
maintenance boot prerequisite. Acquire the startup hold from the
independent boot before any payload effect.
Validate the full plan, guard each effect and
inverse against independently read manifest, ownership and inventory, and
verify live state separately. Reject unknown kinds, cross-family rules,
alias collisions, implicit writes and missing inverses. Version 3 belongs
to the original S1 NT rules. Require version 4 in S2 validation and reject
older sealed recipes at that entry point.

Seal the shared plan and length-checked S1 recipe in S1's generation file.
Encode target/operation, media and manifest, local worker identities, boot
and hold evidence expectations, ordered primitives and inverse descriptors,
original and pre-run references, handoff cursors and exact commands,
cleanup and parent/child references. The base flat recipe marker is 5035h.
Recipes with sealed 9x pair or live bindings use the extension in section 4.
An explicit extension word records DOS publication and edition
independently of the rename classifier. Published
recipes seal exact CONFIG endpoints, the original and guarded startup
states, the unchanged root AUTOEXEC.BAT inventory and program identities,
resident identities and layouts, and the attempt and boot baseline.
Live verification compares the current CONFIG and consumes observations of
each required cold boot. Guard retirement and retention check the sealed
startup endpoints and committed CONFIG. A rename with both directory names
absent can recover from a verified saved copy. A shared chain holds recovery
until the alias conflict is resolved.
Generation and follow-on kind are in the recipe header. Operation identifies
uninstall. The plan carries the effective DOS startup file, the token's
installation and generation IDs, and the before and after DEVICE records.
Each record contains its boot choice, block, absolute path, image identity
and exact tail. The stored golden streams cover both the header and the
mixed publication with resolved DEVICE records. Store large exact states
in verified immutable local backups.
Reopening validates bounds, identities, references and S1 length/CRC before
any replay. Use sj_load, sj_save and sj_step; retain the S1 phase, selector,
reservation, predecessor repair, terminal and follow-on rules.

### Required S1 change

Land cursor-specific Apply commands before S2 code. Keep the SRecipe
handoff count and sorted handoff_cursors array. Add apply_commands, an
array of command strings in the same order as the Apply cursors (k < N).
Keep trial_command for Trial at k=N, including explicit /VERIFY on a
reopened Trial that owes no reboot. The optional k=N entry comes last and
uses trial_command. Keep recover_command separate.

Version the serialized recipe independently of SP_VERSION. Reserve
recipe version 1 for the old single-command contract and require version
2 for S2 recipes and the new S1 handoff fixtures. Start the version 2
recipe with a little-endian 16-bit version and handoff count, then ordered
entries with a 16-bit cursor, a 16-bit command byte length, and that many
ASCII bytes. After the table encode trial_command as a 16-bit byte length
and that many ASCII bytes for use at k=N.
The k=N entry has zero command bytes and references that field. Include
the version, table and trial command in the sealed length and CRC.
Reject unknown versions and version 1 at the S2 entry. The PSJR/PSJS
record and selector stay at version 1, and the shared plan stays at
SP_VERSION 4.

At bind and admission validate H <= N+1, strict cursor order, k <= N,
and exactly one nonempty command for each listed Apply cursor. Require a
nonempty trial_command when k=N is listed. An absent trial command is
allowed otherwise. After durable commit, S2 reports the sealed /VERIFY
for committed cleanup when present and the sealed /RECOVER otherwise.
At SJ_COMMITTED and committed SJ_CLEANUP, that invocation only advances
the S1 cleanup path. It neither re-verifies Trial nor reverses committed
effects. Reject empty command strings, embedded NULs and missing
or extra command entries. Validate lengths and bounds, and compare
the sealed and proposed cursor/command pairs and trial_command byte for
byte before intent. Validate each command against the canonical worker,
entry, target selectors and its continuation verb. Bind operation and
generation through the selected checkpoint and recipe. Under the writer
lock require the exact command for the selected phase and cursor before
admitting a continuation. On an owed deferred gate compare its command
against that cursor's sealed string. Use the same lookup for Apply
pending and sj_load, and use trial_command for Trial. A missing entry or
mismatched owed command cannot admit a handoff. When S2 reopens Apply
without a handoff, it reports the sealed /RECOVER. This includes k=N
after the completed cursor is durable and before Trial is durable. S1
reverses an interrupted Apply without live writer evidence or an
authorized handoff. Once Trial is durable, use its sealed /VERIFY
subject to S1's fallback rules. Keep the existing save
budget and fallback and reversal rules.

Add S1 fixtures with two different Apply commands and a third Trial
command in one recipe. Check binding, owed admission, pending output and
fresh reopen at each cursor, including ready Trial with no k=N entry.
Reject wrong-cursor and swapped-phase commands, missing, extra, empty,
truncated and embedded-NUL commands, unsorted, duplicate and out-of-range
cursors, sealed/proposed command mismatch, wrong recipe version and
command bytes changed under the old CRC. Check malformed inputs in the
16-bit and 32-bit fixture runs. Cut bank and selector saves at handoff
admission and consumption and confirm existing fallback decisions and
durable cursor advancement.

S2IO callbacks take an opaque context and canonical typed objects. Use
status for present, absent, short, foreign and unreadable, as appropriate.
All mutation calls are scoped to a sealed primitive under exclusion.

| Callback | Real and fake contract |
|---|---|
| resolve(ctx, selector, target), lock(ctx, target), unlock(ctx) | Bind canonical volume, boot profile, tree and hive set. Real-DOS writers probe INT 2Fh AX=1600h, 4680h and 4B02h and check known task switchers and multitaskers including DOSSHELL. Refuse under Windows 3.x, active task switchers or multitaskers, or ambiguous single-task evidence. On a proved single-task boot with mounts excluded, a matching journal and a provably ended owner permit stale-lock reclamation. On 9x take a target-specific named Win32 mutex and exclusively open the shared lock file with deny-read/write sharing. The DOS-box probe uses delegated exclusion as described in section 4. Verify actual sharing enforcement. A stale marker or an abandoned mutex alone grants no ownership. |
| Lock across reboot | The shared lock file carries no persistent owner. After the maintenance boot the DOS writer takes exclusion from fresh single-task and mount evidence. For Win32 /VERIFY after reboot, take the target mutex and exclusively open the same file. For Win32-to-DOS continuation, establish fresh real-DOS exclusion. In either direction reselect and validate the durable operation, generation, phase and owed command under the new lock. |
| query(ctx, object, state), read_at(ctx, object, offset, buffer, length), enumerate(ctx, scope, cursor, state) | Stable IDs, exact bytes and attributes, typed values and subtrees, references and provenance. Native reads use the Win32 registry/configuration and file APIs and the section 4 bridge. DOS reads exact offline files and the bound hive set. |
| replace(ctx, effect, direction), rename(ctx, effect, direction), set_attrs(ctx, effect, direction), set_value(ctx, effect, direction) | Guard exact endpoints and ownership immediately before mutation. Stream INI transformations to an 8.3 staged sibling, with streaming CRC and exact byte comparison and an exact inverse. Swap staged offline hives per section 6. Online typed values use the running registry APIs only at the qualified checkpoints below. |
| flush(ctx, object, scope), read_durable(ctx, object, state) | Real DOS commits each written handle with INT 21h AH=68h, then resets disks with INT 21h AH=0Dh for directory/FAT metadata. Detect SMARTDRV with INT 2Fh AX=4A10h and drain it and disable write-behind on the target. Detect FreeDOS LBACACHE and other supported caches and require an edition-tested flush and invalidation or verified inactive cache. Refuse unknown caches, unsupported calls and unproved device write-cache persistence. Close and reopen after drain/invalidation and compare with independent uncached sector readback of journal banks/selectors, directory entries, FAT chains and file bytes through the qualified volume path. |
| flush and read_durable on 9x | FlushFileBuffers on each written handle, close and use INT 21h AX=710Dh via VWIN32 DeviceIoControl to commit metadata and flush/invalidate the target volume before reopening and reading durable bytes and namespace. Online registry writes and inverses also require the locked backing-hive capture below before acknowledgment. Qualify on-disk persistence with independent readback and power-cut/reboot fixtures. |
| observe(ctx, probe, evidence) | Read PCI/resources, startup, boot, queues, candidates, live image/ABI, input and bus. Observe native installer effects separately. |

For each online typed effect, require successful RegFlushKey on a
surviving key in every affected backing hive, checked closure of dirty
handles, and the volume flush and invalidation on each backing volume.
Use the qualified exclusive volume locks in setup-s2-adapters.md
section 4. Hold all backing-volume locks before capturing any hive
sector. Qualify exclusion of ordinary, mapped, kernel, registry and
paging writers, including queued writes, along with raw cache bypass
and device persistence. Under that exclusion, validate and read the
complete backing hives and applicable recovery files, including BPB,
FAT copies, directory entries and chains. Repeat the full capture and
require exact equality of data and metadata. Parse only the captured
bytes and verify expected typed state or absence, backing identity and
unaffected records. Compare with fresh typed queries taken before and
after the capture. Require checked lock release.

If live coherence or persistence cannot be qualified, route the work
through authorized maintenance with sealed offline hive effects. If an
online result is already outstanding when exclusion or capture fails,
leave its cursor active and pending without acknowledgment. Use
authorized maintenance from independent real DOS with exclusive mounts
to capture the offline hives and classify that result for recovery.
An unlocked read or later power-return observation cannot authorize a
live cursor advance.

Bind SIO inspect to exact before/after, known partial or foreign/unreadable
classification. SIO change and effect_barrier execute and persist only the
named primitive. Map SIO observe to stage, deferred, publication, live,
restored-live, retirement and follow-on predicates. Preserve originals and
record blocked inverses with expected and observed owners. Pre-run snapshots
are separate and are never substituted for the original on final removal.
Provision and flush workers, backups and intent before effects. Read back
before acknowledging any write. Refuse unproved barriers or FAT slot repair.

Stage and flush all file data, including expanded INIs and hives, immutable
backups, receipt slots, and preallocated journal/worker files before intent.
Use a fixed private 8.3 local directory for journal, recipes, worker and
backups on the target volume. Reserve its ancestor entries outside root
directory sectors touched by CONFIG, AUTOEXEC or IO.SYS changes. Keep files
being published and their rename backups in the same directory as their
canonical names. Require whole-sector atomic writes, ordered completed
barriers and a FAT implementation that qualifies fixed-size journal writes
and namespace changes without directory or FAT chain growth. In phases
1-3 Setup's direct filesystem writes are fixed-size writes, sealed
attribute changes or qualified same-directory renames. Check available
directory space for the kernel's rename behavior before intent.
Reversal restores names or absence by rename alone, including quarantine
of owned generated files. Keep staging and quarantine files until durable
commit or restored live proof, then unlink only in phase 6 after checking
ownership, chains and references. Unlinking incomplete private staging
before intent is also permitted under those checks.

The native installer and OS rebuild may allocate at their admitted
cursors with no concurrent Setup filesystem writes. Recheck journal and backup
identities before continuing. Precommit online registry mutations
that can allocate or free storage are OS-managed effects. Execute them
only as sealed typed primitives after durable active intent in phase 1
or durable reversal in phase 3. Phase 2 is observation only. Seal the
exact typed endpoints and each allowed partial state, including owner
and key creation or removal. Hold adapter exclusion, serialize the OS
call and its persistence barrier with journal progress, and revalidate
the journal, backups and target on return. Flush the affected hive,
requery the typed state and enforce the qualified persistence barrier
in the table above before advancing in either direction. On reopen,
reconcile each qualified partial state with the same typed guards.
Qualify OS-managed allocation, freeing, flush failures and power cuts
in both directions. Hold routes whose partial states, persistence or
inverse cannot be qualified. Owned terminal registration deletion is
a phase 6 cleanup primitive under the same guard and barrier contract.

Use only same-directory 8.3 renames to unused, non-searchable 8.3 names
(for example PLATDEV.IN~). Refuse affected LFN aliases and destination
collisions. Seal destination names and qualify whole-sector writes and
every resulting endpoint state on the maintenance kernel. Inspect directory entries and FAT chains, including start
clusters across both endpoints and any affected aliases. An owned source
alone is before, the owned destination alone is after, and the documented
between-renames states are recoverable. Both names pointing at one chain,
a missing-both pair, orphan LFN slots, unexpected FAT changes or foreign
names are blocked. Never unlink either entry of a cross-linked pair.
Keep or reestablish independent boot exclusion and require separately
verified repair before replay. Admit only namespace adapters whose cut
tests preserve safe startup or the independent hold.

| Entry state | Transition and invariant |
|---|---|
| Syntax, help or target discovery | Parse all switches first. Resolve short aliases before inventory. DOS scripts need /BOOT:X:, early Windows needs /W and mode, DOS mode excludes /W. DOS-box /W must be the running tree and live facts need Win32 or a proved bridge. |
| /LIST | Read-only snapshot, phase, prerequisites, exact next command and result 0 for valid preview. No writer lock, writable log, verifier, reversal or worker. |
| New or continuation | Under lock reselect the sole record and compare operation, generation, phase, boot volume, installation and installed worker. Validate the complete plan and each inverse again. Competing owner/incomplete stand-down yields 5. Stranded keyboard or pointer yields 1. |
| Admitted | Recheck input and dependencies through each possible boot and reversal. Apply with S1 and return 4 with the recorded next invocation for deferred work. Unexpected native prompts enter recovery. Restart is separately authorized. |
| Verification or recovery | /VERIFY uses fresh live evidence tied to an admitted boot. /RECOVER reconciles the actual effects and reverses to pre-run. Commit or settle restored state through S1 before cleanup. |

Use S1 flags and results, including /Y and /NOWIN alias rules, /O last,
/NOPS2 no-op, /NOPAUSE and filtered /LOG separate from the journal. Reject
/FORCE, /REBOOT, conflicting continuations and /LIST with continuation.
Fold changed bits and per-target outcomes in S1 order (2, 4, changed+3,
5, 1, 3, 0). Propagate actual worker result to the waitable console or
DOS ERRORLEVEL. A valid preview bypasses the fold.

**Host gate.** Link tsetup2.c and fakes2.c to real S1 and S2 helpers on both
models from sub-slice 1. Wire test/test.cmd and test/run.cmd --setup-s2
here. Build strict C89 with warnings as errors using wcl -ml for DOS and
wcl386 for Win32, with separate out/host/9x test directories. Run the DOS
fixtures in the project-local emulator through S1_DOSBOX_X and propagate
both exit statuses. Compare golden recipe bytes, traces and classifications
across models. Check the recipe bytes against the fixture stored with the
runner. Re-run S1 command/journal cases. Add wrong alias/target,
volume, hive set, operation, worker, generation and phase, stale lock and
reselection races. Exercise mixed results with changed bits and retry, and
/LIST during failed and unverified trials with silent and /LOG options.
Cover exact worker invocations and loss of distribution media.
The fake separates working and durable file bytes, registry, namespace,
queues and boot configuration. Cut both edges of lock, reads, staging,
worker/registration creation, original adoption, intent, every primitive,
barrier, selector, partial write and inverse, boot admission, verification,
commit and cleanup. Crash again at each recovery edge. Include zero progress,
partial staging/rename/queue consumption, torn selectors and banks, short
I/O, dropped barriers and lost acknowledgment. Seed a write-behind cache
that ignores 68h, failed cache invalidation, duplicate FAT start clusters
and an orphan LFN. Assert failed admission or blocked recovery with neither
alias deleted. Probe Windows 3.x and DOS multitaskers and simulate stale
locks, DOS-box versus Win32 collisions and a lost bridge lock handoff.
Fixture DOS-to-Win32 /VERIFY and Win32-to-DOS /RESUME across reboot.
Assert fresh exclusion, rejection of a competing owner or wrong
continuation, and reacquisition with an intact lock file. Reopen from durable
state alone, model boot/queue/redetection in order and assert bounded progress
once faults stop or stable blocked recovery until the conflict clears.
Run fresh, old-input, reduced, missing-original, shared and foreign-owner
cases wherever applicable. Section 8 locates each seeded mutation.

## 2. Option policy and relocation inventory

Files setup/s2opts.c and setup/s2move.c. APIs
int s2_device_options(SSpan inherited, SSpan tail, const S2Policy *, S2Edit *);
int s2_9x_options(const S2Inventory *, const S2Policy *, SPlan *);
int s2_mover(const S2Inventory *, const SCommand *, S2Move *);
Use s2_device_options for SFacts.device_valid and DOS publication. Match
hostopt.c and the loader, with differential fixtures against hostopt_parse.
Read the loader's exact uppercased, at-most-95-byte effective tail and
validate the separate longer /M: scanner and module paths too. Model ASCII
case folding, space/tab/comma delimiters, one optional slash or hyphen per
chunk, and exact option match or colon suffix. Every 23 bytes end a chunk
even without a separator. The next chunk can independently set a bit.
Reparse the complete proposed line after every edit; a removed chunk can
change neighboring boundaries. Preserve unrelated bytes and loader/module
semantics or refuse. Refuse truncation that changes effective policy. On each owned trial
DEVICE line append a space and /S2GEN: followed by 16 uppercase hex digits
(24 bytes together). Allocate the token from a sealed, non-reused
installation/generation identity and check for collision with retained
profiles and prior generations. Reserve the namespace and refuse inherited
duplicates. Reparse the full tail with the token, including the loader's
own switches and the longer module scanner. Require identical effective
policy, one complete token within 95 bytes and unchanged module resolution.
Keep the token on the committed DEVICE line through menu and guard
follow-ons. The committed-only boot proves the same resident token.
Budget the full 24 bytes in every later publication retaining that line,
including follow-ons and their inverses. A later trial replaces the token
on its new line and budgets one token per tagged line. A retained
previously committed choice keeps its sealed prior token. On uninstall
retire the token with the owned line by restoring the exact original or
prior absence. Keep the installed token in the sealed pre-run inverse
for a failed uninstall and in any owned line deliberately retained.

| Source or choice | Plan transition and invariant |
|---|---|
| DOS selected I2C / deselected | Remove all effective NOI2C chunks from inherited and /O input for selected. Emit an effective /NOI2C for deselected, including relocation-only. This gates provider and interim pointer. Replan /NOKBC and /M: for each route. |
| DOS relocation off / on | Off emits /NORELOC on owned lines and refuses inherited or explicit /ALL4G. On omits /NORELOC, refuses conflicting inherited or explicit /NORELOC and uses normal scope unless /ALL4G is validated. Preserve unrelated options with /O omitted. |
| 9x PnP or deferred start | Read first controller's software-key Options. Model the read into the 128-byte buffer with a 127-byte limit and a reserved NUL byte. Absent, empty, wrong-type and oversized values fall back to [PLATDRV] Options in SYSTEM.INI where available. Check the returned REG_SZ length in API bytes, including the stored terminator where counted. A static deferred start can apply cached INI first. Simulate each reachable order with accumulated bits and any reused resident DOS block. Removing a disk token cannot clear a resident bit. A missing writable registry value may be created when a PnP or deferred route needs a setting the INI cannot supply. Check the result across all reachable routes. |
| Option edit or coexistence | Refuse an owned registry edit that changes type or exceeds the successful REG_SZ read limit. Edit each affected owned registry/INI source using equivalent I2C/relocation policy, with exact typed/text/absence inverses. Require every reachable load to match policy. Reject incompatible shared or foreign sources. Check WINMOUSE.DRV as mouse.drv, WINUSB.SYS resident/startup and WINUSB.386/WINUSB.VXD loaded or configured. Refuse unresolved coexistence or a promised I2C/SMBus provider forced off. |
| Detect / adopt / repair | Detect supported controller plus tied device for I2C and supported Intel i801 or AMD ID for SMBus. Keep SMBus out of Step A choices until a separate provider-only image qualifies. Fresh relocation default requires original assignment above 4 GB and proven movability. Adopt effective DOS/WIN4G choice and scope. Repair checks the recorded choice against the effective scope and refuses a difference while dependency is uncertain. |
| Mover evidence / withdrawal | Use original ACPI/PnP resources or mover log/readback bound to exact device, BAR and boot profile. Require trusted size/alignment, supported scope and compatible free destination/bridge window, or verified same-route move with unchanged prerequisites. Low live BAR alone proves neither original placement nor movability. Keep required active owned mover and scope. Refuse a change that might withdraw an uncertain dependency. |

Checked choices require ownership and resource proof even when explicit.
Detection reads the qualified live BAR through the PCI configuration
accessor. Live placement never supplies original assignment or size.
Detection uses no bus transfers or PCI writes, including BAR sizing.
Explain unchecked choices with incomplete evidence (DRAFT). Compare
interactive and unattended plans. Resolve actual DOS mover and WIN4G
independently of VxD parser bits. Use the main qualified 95/98 profile only
for optional DOS startup and reject that option on Me.

Resolve the exact CONFIG.SYS or FDCONFIG.SYS publication under exclusion.
A DEVICE line outside menu blocks executes under the target profile. For
a menu publication, qualify each DEVICE line in its selected MENUITEM
block. Refuse ambiguous execution such as INCLUDE, SUBMENU or conditional
DEVICE routes. Model the DEVICE and DEVICEHIGH forms of the MS-DOS 6.22
help: DEVICE= and DEVICEHIGH= with any load-high switches after '=', the
MemMaker form with /L:region[,minsize][;region[,minsize]] and /S before
'=', and the MS-DOS 5 form DEVICEHIGH SIZE=hexsize before the path. Any
other form, such as a keyword and path separated only by whitespace, is
not shown to load or skip the driver the same way across MS-DOS and
FreeDOS. Refuse such a line when a word in it names PLATDRV.SYS or
WINUSB.SYS, and otherwise leave it alone. FreeDOS handling of the
load-high switches and SIZE= is unverified: in FDCONFIG.SYS they count as
unmodelled forms. The plan does not know the DOS edition behind a
CONFIG.SYS, so there the MS-DOS model applies and the section 3 guest
gate checks FreeDOS. The sealed boot record holds
the driver path and the exact loader tail after it; the DEVICE or
DEVICEHIGH keyword and its load-high switches are not part of it; DOS is
expected to pass the driver its line from the path on. A line in any
modeled form matches its record.
Refuse quoted paths; an apostrophe is a DOS file name byte and stays
allowed, as do the other DOS name punctuation bytes. As in the loader, the
first slash or byte at or below ASCII space ends the path and starts the
tail. The loader copies at most 80 path bytes; refuse a PLATDRV.SYS path
longer than that, since its rest would start the option tail. Resolve each
path to its uppercase absolute DOS name and qualify
the image at that path against the corresponding Apply endpoint. A
mixed trial with an existing DEVICE line keeps that line and adds the new
tagged line in its own choice. Use the exact tail of the previous line,
including an empty tail, when deriving the trial line. A fresh line starts
with an empty inherited tail. When the derived tail starts with a byte that
does not end the loader path (a fresh /O tail such as -D, D or a comma, or
a removed first switch), the derivation puts one space before it, so the
sealed and published tails are the same bytes. Menu and guard follow-ons use the committed
line and token recorded in the parent. Uninstall validates any retained
line against the DOS policy and token budget. Cleanup cannot remove or
rename a CONFIG.SYS or FDCONFIG.SYS namespace entry or retire PLATDRV.SYS.

Derive the exact 9x Options endpoints before sealing. A whole SYSTEM.INI
effect can publish Options and WIN4G together when both projections match
the policy. Read the first case-insensitive Options key and refuse
duplicate keys. The VMM Get_Profile_String handling of boundary whitespace
and quotes is unverified. Refuse either in owned INI values and trim
whitespace exposed by an edit before publishing the result. Include the
post-edit mouse.drv and WINUSB startup settings in the coexistence check
alongside live and unedited routes.

A qualified offline SYSTEM.DAT reader derives the typed Options, mover
scope and coexistence state from both exact hive endpoints. Refuse opaque
hive effects. Refuse a plan that swaps SYSTEM.DAT and also has a native
bind write an Options child: the child changes a value inside the swapped
hive, so the swap would no longer read back at its sealed endpoint during
Apply, hold release or reversal. The swapped hive carries the derived
Options value itself, checked against the registry derivation.
Use caller-owned DOS and Windows option workspaces.
Run the DOS fixture with stack overflow checks on the 12,288-byte installer
stack. The fixture's stack check entry keeps the library's overflow test
and records the lowest SP of every checked frame; a paint scan finds the
deepest written byte. Both must stay at least 1,024 bytes above the stack
floor. A mutant with a frame that reaches into that margin without writing
its low slots must fail on the minimum SP. Check the workspace buffer
budgets.

**Host gate.** Run tsetup2 in both models and retain t_host.c option tests.
Seed inherited and /O variants, hyphen, commas, NOI2C:value, a long token
with NOI2C at the next chunk, and exact 94/95/96-byte tails. Compare unrelated
tokens, /Q, /NOVXD and /V, selected/unselected, relocation-only and exact restored bytes.
Exercise incompatible shared DEVICE lines, dependent deselection, every 9x
source alone and combined, empty registry, 126/127/128 API-byte REG_SZ
reads, wrong type, cached INI and sticky resident
bits, relocation conflicts and each coexistence trigger. Seed BIOS-high,
already moved, low-only, absent/unreadable or unsupported evidence, controller
without device, bad SMBus ID and incompatible placement. Reject a write-all-ones
BAR probe. **Guest gate.** Measure actual BARs/windows against firmware
baseline on selected, unselected and restored boots, including inherited,
shared and owned mover withdrawal and both-direction Windows/DOS cuts.

## 3. DOS and early Windows publication

Files setup/s2boot.c and setup/s2early.c. APIs
int s2_dos_plan(const S2Inventory *, const SCommand *, SPlan *);
int s2_publish(const S2BootFiles *, const S2BootProof *, SPlan *);
int s2_dos_proof(const S2BootTrial *, const S2Evidence *, SEvidence *);
Select the actual FAT volume, CONFIG.SYS or effective FreeDOS FDCONFIG.SYS,
all menu choices/includes and the effective shell startup file per choice
and bypass. Resolve SHELL /P alternate startup files, including path and
volume, and qualify FreeDOS FDAUTO.BAT versus default AUTOEXEC.BAT with and
without FDCONFIG.SYS. Account for lower-priority CONFIG.SYS and alternate
startup files when a canonical name is absent. Trace AUTOEXEC GOTO
%CONFIG% and each resulting branch. Allocate trial menu block names
case-insensitively outside all existing blocks, INCLUDE targets and batch
labels. Preserve old nested choices and branch meanings. Set MENUDEFAULT
to the complete old profile with a 10-second timeout. Explicit selection
is required for the trial. Qualify the equivalent on FreeDOS.
Require a qualified DOS 6+ menu or FreeDOS equivalent, selectable complete
old profile and F5/F8 bypass where available. Hold custom MS-DOS mode and
menu-less DOS editions without a qualified floppy-backed path. Hold early
1.x/2.x linked/OEM work and 3.x enhanced writes. Inventory both modes and
other installations. For enhanced 3.x, inventory PLAT.386 LE version,
V86 service and bus ABI separately from the DOS control block. Feed the
image version and capability word into sub-slice 0 pairing. Bind the LE,
V86 and bus observations to the same PLAT.386 image identity as the
provider. In /LIST,
classify absent, unreadable and incompatible evidence separately and
report the actual enhanced-mode restriction (approved text in the strings section). Preserve RDCHDRV.SYS/RDCUDOS.SYS and their ordering,
all dependencies and the compatible 3.x real/standard stock, OEM or
PLATMOU.DRV route and required PLATWHL helper. Adopt CONFIG.WNP, SYSTEM.WNP
or WIN.WNP only with verified ownership and target. Refuse edits/inverses
that break a shared mouse.drv, helper or DOS pair. Preserve later edits.

Stage immutable PLATDRV.SYS, adjacent PLATCORE.BIN and admitted /M: modules
under a fresh versioned 8.3 directory with unchanged basenames. Prove all
executable references, independent input and worker access in each of the
three 0008 section 4.1 safe states: complete old profile; new profile with
complete old menu choice; absent effective CONFIG with default DOS input
and prompt recovery. After qualified post-commit retirement the committed
profile may boot alone. Resolve both menu branches, includes and bypass.
In all guard publications and inverses, old CONFIG with its effective
AUTOEXEC absent is an old-profile variant only if old CONFIG alone gives a
working keyboard, separate pointer and callable worker. Refuse otherwise.
AUTOEXEC in the transition table means the resolved startup file. If it
starts WIN, first publish a guard testing the canonical effective CONFIG
path for that branch, including SHELL /P, FDAUTO.BAT and fallback cases.
Skip WIN if the expected CONFIG is absent or an admitted fallback is
effective. Refuse if the guard cannot distinguish that state. Preserve
prior batch branches, startup and independent input. Check the exact
CONFIG and startup names, images and attributes in each cut observation.
Resolve startup for each choice in the effective CONFIG, including the
FreeDOS FDCONFIG.SYS to CONFIG.SYS fallback. With no effective SHELL, the
default permanent interpreter runs the boot drive's AUTOEXEC.BAT.
SHELL without /P runs no startup file. Bare /P runs AUTOEXEC.BAT on both
editions. FreeCOM /P:file or /P=file can select FDAUTO.BAT or another
batch. A FreeDOS choice prefix on SHELL or SHELLHIGH, such as 12?,
applies only to the listed menu choices. Use the inventoried boot drive
to compare startup names, and require the worker to be on that drive.
Hold unresolved shells and switches, including MS-DOS /K (which replaces
AUTOEXEC), /C and /Y. When the resolved name is root AUTOEXEC.BAT and
publication tracks a different file, inventory AUTOEXEC.BAT as an unchanged
file, with exact presence, bytes and attributes. Trace it when present.
An absent AUTOEXEC.BAT leaves the prompt at the FDCONFIG.SYS rename gap.
Hold unknown inventory and other distinct startup names.

Trace exact absolute CALL targets from inventoried batch bytes, with a
depth and command budget. Hold implicit batch transfers, other shells,
untraceable calls and branches, substitutions except a resolved
GOTO %CONFIG%, quotes, redirection and command separators. An MS-DOS
GOTO uses the first match on the first eight case-insensitive characters.
Hold ambiguous matches. FreeCOM uses full labels for the qualified path.
Reserve trial labels against the eight-character projection. Hold
assignments to CONFIG or COMSPEC on a traced path.

Allow ECHO, literal PATH/SET/PROMPT and the exact local worker. The fixed
program name set is MOUSE, CTMOUSE, SMARTDRV, DOSKEY, MSCDEX, SHSUCDX,
SHARE, KEYB, MODE and NLSFUNC, with COM or EXE extensions. The set keeps
launchers such as WIN, COMMAND, FREECOM, DOSSHELL and menu programs out
of ordinary program admission. Inventory the exact invocation and the
executable it resolves to. Qualify the arguments and prove DOS lookup
with the effective current directory, PATH and extension search order,
including commands in called batches. For up to 16 distinct invocations,
seal each invocation and path with the observed hash, size and attributes.
Compare that identity at every cut and on recovery to detect a replacement
at the same path. Apply the same rule behind LH or LOADHIGH, including
MS-DOS /L region lists and /S. Recognize direct WIN by its case-insensitive
basename with or without extension and path. Allow it only in states whose
observed and traced boot permits Windows. Derive retained menu entries,
INCLUDEs and shared DOS driver order from CONFIG. Use the inventoried DOS edition even when FreeDOS
uses CONFIG.SYS. Reserve each choice in a FreeDOS conditional prefix, such
as 12?, and hold owned lines whose execution across several choices cannot
be represented. Leave FreeDOS MemMaker syntax to guest qualification.
If any missing name, fallback, bypass or mixed startup cannot be proved safe,
refuse the plan. Mixed 95/98 profiles also require section 6's offline hold.

Owed to the DOS I/O adapter slice

- At each live recheck, prove DOS lookup still resolves to the sealed
  executable. A MOUSE.BAT in the current directory or earlier on PATH
  could otherwise take precedence.
- Drain SMARTDRV's write-behind cache before each readback. Name SMARTDRV
  in the write-behind fault case.

| Durable state | Forward step and exact inverse |
|---|---|
| Old CONFIG and AUTOEXEC intact | Flush new generation, staged siblings, exact old file bytes/attributes or absence, and intent. No canonical change. Inverse leaves staging for phase 6 cleanup after references clear. |
| AUTOEXEC absent during guard publication, CONFIG still old | On the guard path rename old AUTOEXEC to unused sibling and flush/read back. Require safe old-profile input and local prompt/worker even without AUTOEXEC. Inverse restores the named sibling or recorded absence. |
| Guard live, CONFIG still old | On the guard path rename verified guarded sibling into AUTOEXEC, flush/read back. Inverse moves guard out, verifies missing-name state and restores original AUTOEXEC only after old CONFIG is safe. Skip both AUTOEXEC renames when effective startup cannot launch WIN. |
| CONFIG absent, guard effective or startup unchanged | Move old canonical CONFIG to unused sibling, flush/read back. Prove admitted fallback/default DOS keyboard, independent pointer and callable worker with CONFIG absent in both directions, including when startup is unchanged on the no-guard path. Inverse moves the verified old sibling back and flushes it. If CONFIG was absent originally, preserve that absence on reversal. |
| Trial CONFIG live, guard retained or startup unchanged | Rename verified new sibling to canonical name, flush/read back. Both complete choices available. Inverse moves trial name to a verified unused sibling, flushes and proves the same missing-CONFIG state, then restores old canonical name. Reverse the guard only on the guard path. On the no-guard path all CONFIG renames and inverses leave startup unchanged. |
| Trial admitted / committed | Return 4 for trial. After live proof, commit/read back the S1 generation. Keep referenced old bytes. Missing or failed proof when due leaves reversal pending, with restored boot required before closure. |
| Menu follow-on | New S1 generation with committed pre-run profile and exact inverse. Publish CONFIG alone via live-to-sibling then new-to-live, each flushed and checked. Keep any published guard throughout both directions. Restore menu-less layout if introduced solely for the trial. Require committed-only live boot. |
| Guard follow-on | When a guard was published, use a separate generation after committed-only proof. Publish prior AUTOEXEC WIN behavior with exact inverse only after the committed-only missing-startup predicate below passes. Reverse back to guarded state if required. Verify boot before settling. |

For guard retirement, evaluate the exact live committed-only CONFIG
with the resolved effective AUTOEXEC absent. Resolve SHELL /P, fallback
batch files and bypass again for that missing-name state. Require a
working keyboard, an independently working pointer, and a prompt or
qualified path to invoke the exact local worker and recovery command,
without depending on the removed startup file or commands it ran.
Prove this before admitting the guard child and recheck at the
missing-name cut in both directions (guard to prior startup and prior
startup back to guard). If preflight fails, retain the guard. If live
state diverges after the child starts, stop unsafe replay, preserve the
inverse and require independent recovery before settlement.

Every rename verifies both endpoints, attributes and expected owner, and
reconciles unacknowledged or missing canonical names before moving anything.
Keep required paths/helpers through all intermediate states. Permit only
observed complete or qualified partial states at a crash. A verified
two-name rename pair with the same FAT chain, matching endpoints and
owners is reported as the cross-linked boot rename restriction
(S2_BOOT_CROSSLINKED). Stop recovery and keep both entries. In offline
FAT repair, verify the journal endpoints and that the pair are the only
references to the chain. Clear the stale sibling directory entry while
retaining the canonical entry and every cluster in the chain, then
recheck the canonical bytes, attributes and owner before retrying
recovery. An ordinary file deletion can release the shared chain. Use S1's ordered
child recipes with the parent reference and both outstanding commands.
Parent committed state persists and reports 4 until each follow-on settles
or is durably retained. A failed qualification records retention only after
checking the committed CONFIG, guarded startup and saved original startup
bytes and attributes, and settling any started reversal. If the
menu stays, retain the guard where present. Preserve and report these
records across reopening, and cut at every child and retention checkpoint.

Require a subsequent cold boot tied to exact volume, effective choice,
includes, DEVICE and options, immutable manifest loader/core and separate
module identities before and after boot. Check INT 2Fh PL/AT AL=00h,
the control block signature 42433357h at offset 0, version at offset 4
and size at 6 against the sealed resident layout, the flags and
capability words at offsets 12 and 16, and actual consumer delivery.
Setup recognises DOS version 0122h with 8000001Fh, 8000003Fh or 8000007Fh,
and client-free 0123h with 8000000Eh, 8000002Eh or 8000006Eh.
Match the exact version and word in the sealed manifest and the
sub-slice 0 pairing evidence.
Check that the returned segment and offset each fit in 16 bits before
computing physical addresses.
Require a size covering each field in full, at least
36 bytes through the drvseg word at offset 34 for this layout. Check the
declared block extent against the readable resident range before using
drvseg. Use widened checked arithmetic for the block and the loader
segment, including each invariant-byte span and the entire 96-byte
optline span at its sealed build offset. Reject offset wrap, segment
crossing, invalid segment or physical addresses, and spans outside the
qualified readable resident ranges. Match invariant resident loader
bytes before reading optline and require its NUL within the buffer.
The baseline shares the signature. An unavailable or mismatched layout,
stale resident, or missing, wrong or duplicate token cannot prove the
trial. Require the
exact effective tail and token for the new choice. For an unchanged old
choice, prove a separate cold boot with its original effective tail and
the old resident identity or expected absence, and its live consumer.
The evidence callback supplies observations. The sealed recipe supplies
the expected CONFIG, loader, core, module and manifest identities, resident
layout and invariant bytes, attempt, and pre-boot baseline. Bind the
ordered observations to that publication and trial attempt.
The old choice carries no token for the new attempt, and the new choice
must carry that exact token. Mixed trials use the additional admission
and Windows proof in section 6.3. Exercise 8042 injection, standard-mode mailbox or ring ownership
and delivery as selected. Use the same publication/reversal for uninstall.

**Host gate.** Both models enumerate every DOS 6.22 and FreeDOS durable
state and inverse including initially absent files, guard and loader
cuts, FDCONFIG fallback, old/new/bypass paths, follow-ons and media loss.
Cut guard and follow-on moves with old CONFIG and absent startup file.
Separately cut both guard-retirement directions with committed-only
CONFIG and absent effective AUTOEXEC. Test successful input and worker
access, and remove each in turn by making the missing startup file the
sole source of keyboard support, pointer support or worker access.
Include an old profile that passes while the committed-only one fails.
Exercise independent input/worker success and failure, alternate SHELL /P
files, FreeDOS fallback, old branch labels and collisions and menu timeout.
Seed old resident with matching version/flags and correct new disk bytes,
a matching signature/version/flags with reported size 35 and a
plausible drvseg beyond that size, a size-20 block, segment and offset
wrap, and a 96-byte span outside the readable range. Reject before
reading the out-of-range field or span. Also test absent/wrong/duplicated token, exhausted tail and missing module, broken consumer, sole-input removal, premature commit and
retirement, inherited shared early Windows paths and changed originals.
**Guest gate.** Exact DOS and Windows 3.1 real/standard candidates exercise
all admitted publication states, native injection/mailbox and /NOKBC ring
with zero platform 8042 access, winhid and rdc-usb-dos coexistence, handback,
both menu choices, bypass and rollback. For each tested guest profile,
record counts of real sample AUTOEXEC.BAT files from the guest images
admitted and refused by the startup admission rule. Boot one PLATDRV line in the
MemMaker form (/L and /S before '=') on MS-DOS and compare the resident
option line with the sealed tail; boot the same line from a FreeDOS
CONFIG.SYS and record whether FreeDOS loads it and with which option line.
Keep 1.x/2.x held until exact linked
pair, OEM continuation, original bytes and live input qualify.

## 4. Paired 9x preflight and input confirmation

Files setup/s2pair.c, setup/s2verwin.c and setup/s2input.c. APIs
int s2_le_version(const S2Reader *, S2Version *);
int s2_win_version(const S2IO *, const S2Path *, S2Version *);
int s2_pair(const S2Media *, const S2IO *, S2Pair *);
int s2_input(const S2Inventory *, const SPlan *, SFacts *);
Extract the interim LE and INF readers from winsetup.c. s2_pair gathers
manifest, image and INF evidence for 9x preflight. The 9x planner passes
the manifest and inventory to the shared pairing check in sub-slice 0.
The DOS LE reader bounds MZ/e_lfanew, LE header, Windows resource offset
and length, every entry and RT_VERSION 16/id 1 payload, ANSI key, fixed-info length, format
and signature. Use checked unsigned byte decoding and reject ambiguous
duplicates, truncation and offsets outside file or seek range. Win32 uses
GetFileVersionInfoSize, GetFileVersionInfo and VerQueryValue root with
length and fixed-info validation. Separate path absence from access failure,
resource/version failure and file changes during read. Both return the same
unsigned MS then LS comparison and classifications for admitted LE layout.
An API/LE disagreement is a held edition/payload until resolved.

| Image / input evidence | Classification and admission |
|---|---|
| Absent, unreadable, readable | Distinguish all three. Keep the 0.2.0.0 input-planning floor for prefix-only images (MS=2, LS=0). Treat unreadable images and versions below that floor as input-capable for planning. For suffix pairing, require Step A 0.2.1.0 (MS=2, LS=00010000h) or Step B 0.3.1.0 (MS=3, LS=00010000h) with the corresponding capability word in sub-slice 0. Establish ownership and live input independently. |
| Candidate pair | Verify same manifest directory, byte hashes and allowed model IDs/sections and full INF effects. Recheck online, staged and offline; hold either missing member, malformed pair, retired PCI\CC_0C05 or mismatched content. For a relied-on live provider, compare the reported capability word against the manifest and check the working bus separately. |
| Outage during receiver transition, or served pointer stops and receiver unavailable | Show approved warning and independent input prerequisite in plan. /LIST returns 0 read-only. Interactive apply requires explicit confirmation even with /YES or /Y. Verify any relied-on receiver live before and after. |
| Missing input, declined confirmation, or /UNATTENDED at warning | Show warning and prerequisite and issue approved refusal with result 1 before target, transaction-record or log writes. Unreadable service evidence refuses unless proved no served pointer will stop. |

Setup warning

> This update can stop the affected I2C pointer, and your edition may not
> restore it. Confirm that another working pointer and keyboard are
> available through restart and recovery, and plan to keep using them.

Input-safety refusal (result 1)

> Setup cannot confirm that another working pointer and keyboard are
> available through restart and recovery. Keep your current input drivers.

Apply the input gate from read-only inventory, installed package
identities and verified alternate input. For the 0008 section 4.2 option
(b) upgrade, classify an old or unreadable image conservatively as
input-capable and assume the affected pointer can stop. Use the warning,
explicit confirmation and independently proved keyboard and pointer
through restart and recovery. This decision needs no live VxD version
or capability word. A missing local worker or reply slot does not bar
this upgrade path.

Decide whether to show the outage warning and whether to refuse
/UNATTENDED before launching any probe. If read-only inventory cannot
rule out the outage, apply the warning conservatively. Obtain any
required interactive confirmation before launch. The Setup UI must
supply an `input_message` renderer for 9x dispatch. If the callback is
missing, dispatch refuses with result 1 before any probe or worker
launch and returns the approved refusal in `SDispatch.input_refusal`.
The Setup UI must display that text once before completing the refusal.
Refusal at the input gate leaves probe scratch untouched.

The renderer presents the warning and prerequisite before the
confirmation callback runs. Treat the returned
`S_ACTION_OUTAGE_WARNING` as a plan indication for text already
delivered by the callback. Do not render that text again or prompt a
second time from the returned actions. A locked inventory recheck may
deliver the first warning if it discovers a new outage. It delivers no
second warning or prerequisite and requests no further confirmation.

Require live facts to admit a relied-on resident provider or receiver
(including its pairing, working input and bus), to rely on resident DOS
flags or a reused control block for effective options, to claim that no
served pointer will stop based on live service state, or to prove a
Trial or restored boot. If required facts remain unavailable, refuse
admission with result 1 before target, transaction-record or log writes,
or leave continuation pending under the applicable recovery rules.

**Win32 bridge.** Use a manifest-verified probe entry from distribution
media or an exact verified local worker. Start it in a waitable DOS box
with a sealed request. The probe enters protected mode as a DPMI client,
looks up PLAT_VXD_ID with protected-mode INT 2Fh AX=1684h and calls the
protected-mode entry with AX=0. Read the version in EAX and the
capability word in ECX. Never call V86 AX=0, or V86 AX=3 or AX=4, which
queue a PS/2 restore. Query the DOS resident separately with INT 2Fh
PL/AT AL=00h. Record both sources even if the VxD reuses the DOS block.
The probe accepts only read-only queries and private reply publication.
The host gate compiles s2probe.exe and exercises its queries with stubs.
The executable still requires live 9x qualification.

Put the request and preallocated reply in Setup's private scratch
outside the target installation, on the boot or target drive. Record
scratch ownership, exact paths and request identity in that scratch
before launching. Reuse the S1 adapter barriers and residue classification
for scratch publication and cleanup, using the scratch ownership record.
Verify the durable reply before consuming it. Clean owned scratch after
success or refusal and reconcile owned residue after interruption. The
target journal, installation and logs stay read-only during preflight.
Resolve the future local Win32 copy by its canonical target path before
it exists. That path binds the sealed verifier and target key. Actual
continuation entry still requires the installed worker.
After admission the Win32 read/write adapter stages target files, writes
the transaction journal and owns qualified Uninstall registration.

The parent retains the target mutex across delegation. For preflight
use a private scratch lock for the request and reply. If the shared
target lock already exists, also delegate its exclusive open. For
transaction continuations delegate the shared target lock. Flush the
sealed request before closing the delegated handle. The child must
exclusively open the delegated lock, validate the request and hold
exclusion through readback and reply publication. The parent waits for
exit, reacquires the delegated lock, and rechecks the target and journal identity with
read-only queries before consuming the reply. Before any target write,
take the normal target writer lock and revalidate the plan and evidence.
Refuse intervening changes, competing locks and changed boot identity.
A snapshot supplies a nonzero identity for the exact running provider,
boot and inventory. Compare it by value across probe launch, writer-lock
acquisition and refreshes. Carry the qualified PM capability word into
each matching snapshot used by the forward guards.
Use a fixed, bounded little-endian reply with version, length, request
nonce, target and boot identity, two absent/present/unreadable statuses,
raw version and capability fields, bounded resident option evidence,
and CRC. The PM query failure sentinel FFFFh leaves the VxD unreadable.
Process exit status reports probe success or failure. Missing,
short, stale, wrong-identity or invalid replies never prove live state.
Valid /LIST uses read-only facts and reports live facts it cannot obtain
without starting the bridge as unavailable (approved text in the strings section).

**Host gate.** Both models exercise bounded LE, INF, classification and
warning decisions. Compare 32-bit Win32 and DOS readers on identical missing,
unreadable, truncated, old and same-MS/different-LS fixtures and exact version
words. Use native API integration on qualified systems as well as stubs for
error/length cases. Exercise bridge replies for old and new VxDs, absent
VxD, DOS-resident-only and mixed boots, a reused DOS block, and truncated,
unreadable, mismatched and stale replies. Exercise all six accepted DOS
version and capability combinations through the resident probe. Require
unreadable status and cleared options for rejected combinations,
including mixed versions and words, unknown versions and VALID clear.
Cut the writer lock handoff.
Fixture protected-mode lookup 1684h and query AX=0, verify the EAX and
ECX fields, and assert zero calls to the V86 entry, including AX=0, 3
and 4. For a 0.1.0.0 install without a local worker or reply slot, prove
the distribution probe can return live evidence through scratch and that
option (b) also admits with independent input and confirmation when a
live report is unnecessary. Withhold a required live pairing report
with independent input proved. Assert SP_PREREQUISITE, no target
staging, provisioning or log writes, and guarded scratch cleanup.
Cut scratch request, reply and cleanup at the S1 adapter barriers.
Check residue classification, guarded cleanup, stale replies and target
revalidation after delegation. Assert the outage warning and /UNATTENDED
refusal are decided before any probe launch, and assert zero launches
and scratch writes on refusal at that gate. Cut before warnings and
compare original input, file and journal state on every refusal. Include
fresh bind and old-input upgrade, preview, /YES, /UNATTENDED, missing
keyboard/pointer and service evidence.
**Adapter boundary.** The interim installer keeps its FILE-based LE and
INF entry points for the legacy fixture. The S2 adapters use s2_le_version
and s2_pair_inf with bounded random-access readers. The S2 INF admission
grammar requires a controller-only manifest, the exact model set and the
qualified copy and registry effects. The interim INF still carries its
legacy distribution effects.

Open the image and INF together and keep both identities stable through
readback. Preflight checks the catalog model list. The staged pair and
offline /RESUME must match both sealed member hashes and pass the version
and INF grammar checks. Exact INF hash equality retains the catalog
model check. The adapter resolves the staged directory by generation.
The recipe extension also seals the plan's live dependencies and any
resident option words. Recipes with these bindings use format 5036h.
Recipes without them retain format 5035h and its serialized layout.
An older suffix recipe with no exact pair binding stays pending on
offline /RESUME.
A DOS reader either holds the file identity stable through the read or
uses its caller's exclusion. Report access and malformed resources
separately. For Win32, s2_native_win_version supplies
the version API calls. The adapter supplies a file identity that it can
recheck after those calls. The live bridge uses the S2BridgeIO scratch
and exclusion callbacks with S1 before, after, incomplete and foreign
classifications. The host adapter exercises those boundaries. A release
adapter must provide the verified launch path, exact scratch ownership,
persistence barriers and revalidation on the running edition.

The bridge uses S2PROBE.LCK, S2PROBE.OWN, S2PROBE.REQ and S2PROBE.RPL
inside the adapter-owned directory. The child compares the ownership key
to the sealed request while holding the scratch lock and, when delegated,
the shared lock. The parent supplies the absolute shared lock path in
that case. A request and a reply have distinct identifiers. The parent
checks both the reply CRC and the sealed target, boot and request
identity after reacquiring exclusion.

**Guest gate.** Each offered 9x edition tests both routes with receiver
absent/held, with independent input and with either device missing, and
unattended even when both work. Verify output, refusal result, continued
original input or working alternate input through restart and recovery.
Qualify the DPMI version and capability query on exact 0.1.0.0,
0.2.0.0 and 0.2.1.0 images, checking the expected results for each
build and unchanged PS/2 restore state. Include the 0.1.0.0 path with
distribution media and no installed worker or reply slot.

## 5. Online fresh controller bind

File setup/s2bind.c. APIs
int s2_bind_plan(const S2Inventory *, const S2Pair *, SPlan *);
int s2_bind_observe(const S2BindIntent *, const S2Inventory *, SEvidence *);
Limit admission to a matched unbound instance with no competing published
candidate, no in-use image replacement and no direct hive, SYSTEM.INI or
WININIT.INI edits. Verify candidate paths, references, queues and input
before staging. Win32 /UNINSTALL registration uses the exact verified local
Setup command where supported; admit its registration only at a qualified
registration checkpoint with typed inverse through the running OS registry
API, outside the native bind cursor. Establish the local worker before
offering /RESUME so media loss cannot strand a binding intent.
The online route follows the amendment to record 0008 section 4.2.

| State | Allowed transition and inverse |
|---|---|
| Unbound / private staged | Flush sources and worker outside INF and driver search paths. Preserve published candidates, queues and bindings. Return 4 with installed Win32 /RESUME. A boot before /RESUME stays unbound. |
| /RESUME admission | Recheck the exact unbound controller, candidates, queue and edition. Finish private staging, seal one generation, durably record the selected route as specified below, and persist intent and the active native-bind cursor. |
| Active k=0, handoff absent | The forward change callback prepares and reads back the private native-bind obligation and returns SJ_PARTIAL without installer effects. SJ_DEFERRED returns SJ_OWED with the sealed installed Win32 /RESUME. S1 saves SJ_HANDOFF and returns SJ_PENDING. A fresh reopen before this durable save takes S1 reversal. |
| Handoff durable, same process | After S1 returns pending for that save and before exit, the S2 Setup dispatcher reselects the durable handoff under writer exclusion, reconciles the cursor and validates the route evidence. Only the recorded primary route pins the sources per setup-s2-adapters.md section 2 and calls the qualified 16-bit SETUPX DiInstallDevice path and companions with the exact devnode, staged INF and section, then records the outcome under the same generation and cursor. Return 4 with the exact owed command for verification unless guarded reversal has taken over. |
| Handoff durable, reopen before call | On the exact installed /RESUME, reselect and reconcile the same cursor before entering the S1 owed-command verification path. For the recorded primary route, from a proved unbound baseline with no outstanding native work, the dispatcher may idempotently run the call with fresh source pins. Otherwise use the recorded inverse when proved safe, or keep the command pending if state is uncertain. |
| Handoff durable, call complete or outcome uncertain | Inspect the devnode, actual installed files and copies or queues, including after a qualified restart. An exact result goes to verification without another call. Retry a primary call only from the proved unbound baseline with no pending native effects. Use guarded reversal for known partial effects or cancellation, and hold uncertain or unsafe state pending. |
| Manual Have Disk fallback | Use only for an edition without a qualified primary SETUPX route. Document the exact recorded instance and private INF path. In Device Manager use Properties, Driver, Update Driver (Change Driver on 95), then Have Disk. The same k=0 intent and exact installed /RESUME command stay owed. At the same-process handoff leave the command pending and release Setup writer exclusion for manual action. On /RESUME reselect under fresh exclusion. If the devnode is still unbound with no outstanding effects, leave k=0 and the same command pending for manual action. Setup makes zero SETUPX calls on this route. |
| /RESUME result verification | Reconcile the same cursor and intent before any retry. Hash the actual SYSTEM PLAT.VXD and installed INF against the sealed outputs. Match the INF\OTHER name from the devnode effective InfPath and require the sealed edition-qualified PNF expectation, either durable absence or an exact hash. Verify the effective install section, Enum and class binding, typed DevLoader and Options, and all effective deferred copies. Save acknowledgment only on durable exact evidence. Report "Windows installed different files" (DRAFT) on mismatch and offer "Repair" (DRAFT) or "Rollback" (DRAFT) through the recorded guards. |
| Cut, cancel or unexpected prompt | Prove each reachable partial effect through activation, restart and queue consumption. Admit only the recorded unbound state or exact candidate and binding before use, with working independent input and a working bus when bound. Cancellation or known partial effects use guarded inverses to unbound, with proved offline recovery where needed. Hold on unsafe intermediate boot or unproved inverse. |
| Trial /VERIFY after restart | After durable native-bind completion and remaining Apply effects, enter Trial at k=N. Save the Trial handoff before authorizing restart with installed Win32 /VERIFY. Check the new boot identity, actual file and loaded image or absence, INF, binding, queue consumption, owner, input and bus. Commit only verified intended binding. Withdrawal uses offline ownership and restart guards. |

Before bind intent flush the complete recipe, local workers, immutable
candidate, first originals or absence, separate pre-run state and
reserved evidence and inverse storage. The existing native-bind
descriptor carries the allowed effects and guarded inverses. Before
saving intent, persist and read back immutable route evidence in the
reserved S2 evidence storage, recording either primary SETUPX or manual
Have Disk. Bind it to the exact target, generation, recipe identity and
hash, devnode, staged INF and section, and owed command. On both entries
under writer exclusion, reselect the authoritative handoff and validate
that evidence against the selected intent before dispatch. Missing,
unreadable or conflicting evidence holds the cursor without a call.
The dispatcher admits a native call only for the recorded primary
SETUPX route at the authoritative Apply k=0
checkpoint with SJ_ACTIVE and SJ_HANDOFF, the same target, generation,
recipe and exact owed command, and no S1 fallback or reversal. Wrong
commands, /LIST and /RECOVER cannot invoke the installer. Record the
returned status and observed outcome in reserved S2 evidence with the
applicable barriers and readback. A cut, missing evidence or a failed
record leaves /RESUME owed and requires observation of the actual
state. The status record alone never establishes completion.

The integration point is in S2's Win32 dispatch loop immediately
after sj_step returns SJ_PENDING for the durable handoff save and
before releasing writer exclusion or exiting. The matching /RESUME
dispatch runs the same reconciliation before driving sj_step for an
owed k=0 handoff. A proved exact result permits SJ_DEFERRED to return
SJ_PROVED. S1 then inspects, applies the effect barrier, inspects again
and saves k+1. An incomplete result remains owed, or the dispatcher
requests the existing guarded reversal. The S1 owed-command path does
not call change. No additional S1 callback, code change, journal field
or recipe format change is required for this bind amendment. S2 needs
the dispatch integration, durable route evidence, forward obligation
and deferred evidence callbacks, and SETUPX adapter with qualified
source pins, outcome recording and recovery. Update route fixtures and affected golden
expectations with the existing byte layout.

Permit only qualified PLAT.VXD copy or reuse, INF and PNF publication,
the target Enum and class binding, DevLoader, Options and proved queue
effects. WININIT stays unchanged. The INF omits WIN4G and other driver
and input effects. Keep k=0 active until durable verification.
Prefer to defer activation and restart until Trial. Qualify any
earlier activation or restart at Apply with /RESUME still owed until
durable verification and a separate authorized Trial boot.

**Host gate.** Both models exercise native installer results against
the sealed intent, including no controller, foreign owner, published
candidate, enumeration before intent, cancellation and cuts at intent,
install, verification and restart. Reuse the legacy Have Disk fixture
data and recorded Enum/class pairs. Cut before and after the durable
handoff save, before the call, during native effects, and after return
before and during outcome recording. Prove same-process invocation
after the save, pre-save reversal on fresh reopen, and post-save
reconciliation on the exact owed command, including after a qualified
installer restart. Inject a wrong command and S1 fallback at reopen.
Assert no call under either, no second intent, no duplicate binding
and no advance without durable exact readback. Select manual Have Disk
with an unbound devnode. Trace the same-process entry and the exact
/RESUME after reopen before manual action, including when a primary
adapter is available at reopen. Require zero SETUPX calls at both
entries, the same k=0 command pending for manual action and no Trial.
Inject missing and mismatched route evidence and require a held cursor
and zero calls. Seed the wrong folder on the fallback and each
installed-result mismatch independently. Require unchanged WININIT,
guarded reversal to pre-run unbound state and shared file retention.
Reopen after the Trial restart under /VERIFY and require fresh live
proof before commit.

**Guest gate.** In the combined adapter guest leg qualify the 16-bit
SETUPX path separately on 95 RTM, 95 OSR2, 98 SE and Me,
independently of offline qualification. Probe 98 first edition and
record the outcome only. A supported primary route on that edition
requires explicit qualification. Exercise manual fallback
with the correct private INF and a wrong folder on any edition without
a qualified SETUPX path. Check copy, activation, /RESUME verification
and guarded repair or rollback.

## 6. Offline replacement, INF migration and handback

Use setup-s2-adapters.md section 2 for offline image publication and
pre-seal recovery, including a published recipe with no durable S1
intent. Refuse any layout requiring a separate attribute effect on
an image rename endpoint in either direction.

Files setup/s2offline.c, setup/s2cache.c, setup/s2handback.c and
setup/s2hive.c. APIs
int s2_queue_guard(const S2Inventory *, const SPlan *);
int s2_hold_proof(const S2Target *, const S2Evidence *, SEvidence *);
int s2_cache_plan(const S2Inventory *, const S2Pair *, SPlan *);
int s2_handback(const S2Inventory *, const S2Originals *, SPlan *);
Use winfix.h parsing and existing PS/2 fixture evidence where applicable.
Treat mouseini.h, ps2pre.h and ps2import.h as legacy input paths; the new
executor uses enumerated guarded primitives and can read verified legacy
originals. Import winhid rdchup.c, rdchup.h and test/t_rdchup.c in setup/imported
at an approved pin, byte-for-byte with notices, origin in NOTICE.md and
repo, commit and paths in src/host/9x/setup/imported/winhid-hup.pin and
the byte hashes in src/host/9x/setup/imported/winhid-hup.sha256. Qualify upstream and adapter tests
on import/refresh. Keep changed adapters outside imported files.

| State | Guarded transition and inverse |
|---|---|
| Stage and admit maintenance boot | Check WININIT before staging and again offline. Resolve both rename endpoints, case, 8.3 aliases and NUL deletions against image, hives, cache, INF, pointer files and workers. Refuse overlap or unresolved aliases. Preserve unrelated persisted queues. Complete private staging, then save intent and the Apply handoff at k=0. Return 4 with exact real-DOS PLATINST.EXE /W:dir /BOOT:X: /RESUME and keep the sealed /RECOVER command callable. |
| Maintenance boot | Consume the k=0 handoff with fresh independent real-DOS proof, then acquire the per-edition startup block below at the next Apply cursors, including any sealed attribute changes. No target publication is allowed until absence of all admitted startup names and both durability and recovery access are proved. |
| Offline apply | Recheck lock, volume/hive identity, paired payload, current owners, detached image and hold. Directly replace PLAT.VXD with exact file inverse. Journal WIN4G image and [386Enh] entries or absence, inherited paths and WINUSB/WINDISK/WINAUDIO consumers. Require one compatible effective entry when selected; remove only owned unreferenced entries/image. Preserve shared/foreign state and required scope. Apply DOS publication in the same mixed transaction and use the two-boot proof below. |
| Cache and handback | Run enumerated transitions below under hold. Preserve exact first originals and Step A pre-run separately. Own IOS.INI SafeList platdrv.sys and PLAT.PDR/PLAT.~PD cleanup only with exact inverses. Hold affected migration if unproved. |
| Preboot admission | Before VxD load or PnP redetection verify intended publication or complete reversal, exact target, image or absence, candidates, mappings/DevLoader, queues, startup and input dependencies. Reject earlier, simulated or forbidden boots as evidence. Failure keeps the hold. |
| Foreign takeover | Keep foreign effect and pending inverse with recorded expected/observed owner. Independently recover unless exact foreign startup and redetection are proved safe, with no retired candidate, relevant queue or startup owner/image change. Revalidate immediately before release; retain worker, originals and inverse. |
| Trial /VERIFY | Complete hold release and all Apply effects, then enter Trial at k=N. With publication proved, save the Trial handoff and return 4 with the target's installed Win32 /VERIFY before permitting restart. After restart record loaded image, effective owner, working input and bus and rebuilt INF search. A failed live check requires fresh hold and guarded reversal. Verify restored live state before settlement. |

Before the offline intent, flush the recipe and all private staging
under section 1, including verified local and rescue workers, expanded
INIs and edited hive siblings, first-original and separate pre-run
backups, and unused rename destinations and preallocated receipt slots. Verify that the
canonical snapshots are stable. Refuse the staged route if any required
snapshot or copy cannot be proved before intent.

Apply cursor zero owns only the maintenance boot prerequisite. Save
active, persist and read back the owed boot evidence and report the
forward effect incomplete (SJ_PARTIAL). With SJ_DEFERRED returning
SJ_OWED and the sealed real-DOS /RESUME, save and read back active plus
handoff before authorizing the
reboot. The real-DOS continuation rebinds the generation and verifies the
independent boot, target and unchanged staging and pre-run references
under exclusion. SJ_DEFERRED is proved only with this fresh proof and an
after-state readback of the boot prerequisite. Advance to k=1 with both
flags clear in one durable save, then acquire the hold and continue under
the same writer lock through Trial admission. The boot prerequisite has
no canonical inverse or target object. In reversal its inspect returns
BEFORE. Fixture S1 unwind with k=0 still active and assert reconciliation
without a target write or a pending inverse. Cut points after cursor consumption and before
Trial follow S1 interrupted-Apply reversal rules if the writer is lost.

For either 9x route, authorize an Apply or Trial restart only after the
matching handoff bank and selector have passed barriers and durable
readback. For Trial, require SJ_PUBLICATION proved and SJ_LIVE owed
with the sealed Win32 /VERIFY command before saving the handoff.
Reopen from durable bytes with a fresh workspace and lock.
Exercise wrong worker, verb, target, generation and boot, repeated
invocation while still owed, cuts before and after admission and
consumption saves, and an unreadable or missing alternate. A valid
authorized maintenance reboot must continue at Apply k=0, consume it
once, and reach offline hold acquisition without entering Reverse.
A valid Trial reboot must select k=N, report /VERIFY, and commit with
fresh positive proof. Assert that /RESUME cannot commit Trial and
that /VERIFY cannot consume an Apply handoff. Verify each owed command
in pending output and sj_load. An unauthorized cut cannot authorize a reboot or advance by
assumption. S1 fallback, explicit /RECOVER and failed due proof still
take precedence.

| Object | Forward state and exact inverse |
|---|---|
| Published PLATDEV / PLATMOU candidates | Enumerate by actual path/content, rows and all references, including absent and pending consumers. Remove retired owned copies from search or replace a qualified shared PLATDEV in place, keeping published identity for retained I2C. Verify exact retained section, Enum/class, Options, DevLoader and image. Refuse unreconciled sharing. Restore exact saved paths, bytes and attributes or absence offline. |
| Native caches | Rename stale PNF siblings and the complete DRVIDX.BIN/DRVDATA.BIN pair to non-searchable 8.3 siblings in place on 98/Me. Use the same rule for retired INF files. Quarantine only verified owned regenerated artifacts by same-directory rename to unused non-searchable names. Allow native whole-cache rebuild after release. Reverse offline by quarantining those artifacts before restoring saved bytes/attributes or absence. Unlink quarantined files only in phase 6 after proof and reference checks. Verify retired matches absent and unrelated searches and I2C work after rebuild. Hold 95 RTM/OSR2 until respective cache inventory and rebuild qualify, and 98/Me if proof fails. Repeat on withdrawal after last reference. |
| PS/2 instance | For each logical edit/inverse re-resolve exact Enum Driver and Mouse class and check expected DevLoader (case-insensitive PLAT.VXD for owned starting state). Require verified independent stock original/files. For omitted Driver use unambiguous saved pair or verified live mapping. Reserve fresh private Mouse class if saved class shared or reserved. Clear omitted binding values and Enum LogConfig, merge exact typed saved values/subtrees, remap Driver and recreate LogConfig only if saved. Preserve shared class values/subkeys. Seal exact intermediate mapping, values, type, subtree or absence. Reverse the qualified whole-hive swap under the hold. Refuse ambiguous, missing or self-referential originals. |
| PS/2 INI and wheel | Restore owned SYSTEM.INI keys only. Require OldMouse; apply documented Old386Mouse fallback (*vmouse, msmouse.vxd) for matching PLATMOU/*vmd. Distinguish absent and empty OldMouseDesc. Remove only owned PLATWHL load/run tokens from WIN.INI. Restore exact pre-run bytes on rollback. |
| SMBus instance | Clear each PLAT-owned Enum Driver and private class binding values including DevLoader to unbound. Seal intermediate identities for each logical edit in the hive effect. Preserve foreign and RDCHID instances, shared class and unrelated fields. Halt on blocked or failed first instance before touching the next. Reverse exact typed mapping/values/subtree or absence. Native PnP may choose retained winhid RDCSMBD.INF; Setup never invokes it. |

### 6.1. Startup block

Use independent startup media containing the exact worker or a verified
bootstrap to the fixed local worker. Boot it with its own CONFIG, shell,
keyboard and pointer. Mount the target as data. On 95 and 98 the startup
menu or Restart in MS-DOS mode can be used for discovery. Acquire the
block from the independent boot on all editions. Me uses independent
startup media from the start and supports the same offline in-use
replacement, recovery and uninstall path.

| Edition | Hold effects in acquisition order |
|---|---|
| 95 RTM and OSR2 | Root IO.SYS to IO.S2H, the target Windows WIN.COM to WIN.S2H, and target Windows SYSTEM VMM32.VXD to VMM32.S2H. Qualify the loader and paths separately for RTM and OSR2. |
| 98 first edition and SE | Root IO.SYS to IO.S2H, Windows WIN.COM to WIN.S2H, and Windows SYSTEM VMM32.VXD to VMM32.S2H. Qualify both editions separately, including fallback with media removed. |
| Me | Root IO.SYS to IO.S2H, Windows WIN.COM to WIN.S2H, and Windows SYSTEM VMM32.VXD to VMM32.S2H. Qualify Me's direct startup path and any explicit WIN path independently. VMM32 absence blocks protected-mode startup even on a path that skips WIN.COM. |

Bind actual paths from the target's boot sector, MSDOS.SYS paths and
Windows tree. Removing the canonical IO.SYS blocks the target boot
sector before CONFIG reads, including the mixed DOS profile. Removing
WIN.COM blocks the installed explicit WIN command. Removing VMM32.VXD
blocks entry to the installed VMM that would load static and PnP VxDs,
including PLAT.VXD and WIN4G.VXD. The platform image remains at its exact
path until separately replaced under that block. Reject multiple boot
trees, alternate system loaders (including WINBOOT.SYS if reachable),
loose VMM fallbacks, recovery partitions or alternate launch paths unless
inventory proves they cannot reach the target. Check short names, boot
order and foreign boot media/mount exclusion. MSDOS.SYS stays byte-exact.

Qualify same-directory INT 21h AH=56h rename on IO.SYS, SYSTEM.DAT
and USER.DAT with their actual hidden, system and read-only attributes
on each admitted maintenance DOS. On the Windows 95 boot sector prove
that IO.SYS retains its directory slot across the hold rename and its
inverse, including release and reversal. Check physical directory slot
and actual startup at the relevant cuts. Refuse a kernel and volume
combination that cannot preserve the required slot or safe endpoints.

If a kernel requires clearing attributes, seal each clear and restore as
a separate S1 primitive before intent. Each names the exact endpoint,
file and chain identity, original and allowed intermediate masks and
exact inverse. Each bracketed startup rename declares its required clear
mask. Both clears must remove exactly those bits, and each restore must
put back the full saved mask. Inspect
the exact pre-change mask as BEFORE and the exact post-change mask as
AFTER for the bound name and identity. Classify other masks or identities
as blocked. Flush and read back the directory entry at each attribute
change. Seal the rename with the intermediate mask when required.
Restore the intended full mask at the destination with a separate
primitive, including the saved hive sibling if it was cleared. Reverse
those primitives in reverse order around each rename to recover the
exact original masks. Preserve the hold and input predicates at every
attribute-only cut. Count each attribute primitive in the step budget.

Before the first rename, seal intent and exact before/after endpoints,
attributes, hashes, chain identities, unused siblings and inverse for
each acquisition and release rename. Stage verified rescue copies and
provide a local recovery command runnable from independent media. Use
one S1 primitive per rename in each direction, with guard, namespace
barrier and durable readback. Prove the block on acquisition, before
each offline effect and after any reset. No payload edit during partial
acquisition. The S2 mixed-plan validator requires the cursor-zero
maintenance boot handoff and a maintenance-DOS /RECOVER command at seal
and reopen. It requires the three hold acquisitions in table order and
their exact releases in reverse order after the payload. Separate
attribute effects can bracket each rename at its source and destination.
The executor refuses mixed target recovery effects from Win32, including
at Trial. It reads back all three sealed held
endpoints when inspecting a payload step, including resumed and
inverse steps. It reads back the payload before a forward release
rename. Only the complete old profile can run at acquisition cuts.
The online Win32 route also refuses startup holds for 9x-only plans.
IO.SYS attribute effects are admitted only in mixed hold brackets.
The rule tables remain available so sub-slice 6 can add offline admission.
An intact canonical endpoint with absent sibling is the unblocked state
for that object. An intact sibling with absent canonical endpoint is
the blocked state. An unacknowledged rename is reconciled from those
identities, using the masks sealed for that rename. Loss of both, both
present, unexpected attributes or changed contents,
cross-linked chains and orphan slots stop replay and require independent
recovery with verified originals. Keep the independent boot exclusion on
such faults, including external isolation of the target from boot while
preserving access as data. Never guess an endpoint by filename alone.

Release only after durable preboot verification of the entire intended
state, exact pre-run reversal or admitted foreign state. Restore VMM32,
then WIN.COM, then IO.SYS by the exact sibling-to-original renames with
barriers at each boundary. Seal any attribute changes needed for these
renames and restore the canonical masks before authorizing restart. Cuts before the final rename still block the
target boot sector. At release cuts where explicit WIN becomes available,
the whole target is already preboot-qualified. Reversal inverts release
first (IO.SYS, WIN.COM, VMM32), re-proves the full hold, reverses payload
effects, and inverts acquisition in release order. Keep both input and
the independent worker callable at every prefix. Media loss during the
full block must stop target startup. Reinsert the independently verified
maintenance medium to continue or reverse without distribution media.

### 6.2. Offline hive swap and restore detection

Implement a native C89 CREG reader/editor in setup/s2hive.c, used by the
real-DOS worker. Derive and document structures only from public 9x
format documentation. Qualify SYSTEM.DAT and each selected USER.DAT
with distinct fixture sets for 95 RTM, 95 OSR2, 98 first edition, 98 SE
and Me. Each set must cover that edition's header and record variants,
index and data blocks, free space, profile paths and actual typed value
encodings. Inventory the default and enabled per-user profile hives.
Bind every hive by role, exact path and identity. Record and prove absence
where applicable. Qualify only recognized CREG variants on each edition.
Reject unsupported signatures, compression or extensions, unknown
referenced structures, overlaps, cycles, malformed lengths, truncation,
unsupported edited types and target/profile ambiguity. Include any
additional hive the edition loads in inventory (for example Me
CLASSES.DAT). Prove it is unchanged and independent of the edit or
refuse that plan. Keep NT hives and REGEDIT import outside this adapter.

Maintain the CREG header and RGDB block checksums. Validate them on
input and recompute the header checksum and each affected RGDB checksum
after final layout. For each created key compute the RGKN lookup hash
as the sum of the uppercased name bytes using the admitted edition's
name encoding and hash width. Validate hash lookup and index links.
Keep RGKN and RGDB sizes, unused space, free-list links and counts,
and next-id bookkeeping consistent through allocation and freeing.
Resolve per-key data by (id, block number) and keep each record within
one qualified RGDB block. If a grown record cannot fit in its current
block, relocate it to a block with enough space or allocate a new block
and update the header block count and layout. Update the RGKN data
reference and affected block IDs and free-list bookkeeping, then free
the old extent. Refuse an edit that cannot fit in a legal block or would
overflow a field or exceed the edition's qualified bounds.

Stream a whole-file copy to an unused same-directory 8.3 sibling with
bounded DOS buffers and checked offsets. Edit only that copy. Preserve
unrelated keys, exact value types and bytes, class and instance owners,
value absence and deleted subtrees. Create, replace and delete values
and keys including Enum LogConfig. Seal the ordered logical edits and
their typed before/after projections and exact inverse data. Re-resolve
every affected instance and class during planning/editing. Abort the
entire staging run if any guard fails, including the first of multiple
SMBus instances. Validate all offsets, indexes and storage after editing,
compare exact untouched data, and read back the intended projection
through a fresh parse. Verify stage CRC, length, exact bytes and
attributes against the sealed descriptor after the file and namespace
barriers in section 1. Revalidate the live hive and all ownership
preconditions immediately before publishing. A torn copy, failed edit
or lost staging barrier cannot reach intent, and canonical files remain
untouched. Clean known incomplete private staging only after ownership
and chain checks.

Count one S1 swap effect per affected hive file. Keep inline the hive
role and endpoint references, swap and reversal rules, and the fixed
reference to a per-hive immutable edit file. The reference binds the
generation, hive, private 8.3 filename, byte length, record count and
CRC. Store the ordered typed edit list externally even for one edit.
Each record carries length-prefixed identities and before/after typed
projections, including exact inverse bytes or checked spans of sealed
immutable backups. Encode absence explicitly. Use little-endian 32-bit
lengths and offsets checked against the referenced file and a maximum
external edit file size of 16 MiB. Use length-delimited records parsed
with a fixed 4 KiB DOS buffer, streaming large values/subtrees and CRCs
in chunks. Bound record count by the file length and minimum record
size. Validate record and span bounds, ownership, file identity, CRC
and exact end of stream before intent and on reopening. Rescan the
stream as needed instead of loading it or building an unbounded index.
Externalize bulk hive data only. The inline recipe must still meet the
S1 byte limit and contain every primitive and inverse reference.
Hold remains effective
through the complete hive set. For each hive the crash states are:

| Canonical / staged / saved pre-run | Forward and inverse |
|---|---|
| Old / new / absent | Forward renames old to the sealed saved sibling. This is also the inverse's completed state. |
| Absent / new / old | Forward renames the staged copy to canonical. Inverse renames the old sibling back to canonical. |
| New / absent / old | Forward is complete. Inverse renames canonical new back to its staging name, then restores old. |

These states apply at the swap cursor with the attribute masks sealed
for its renames. If the kernel requires clearing attributes, use section
6.1 primitives before and after the swap, with exact inverses on the
named endpoints. Stage the new sibling with the mask required for its
rename and seal its intended final canonical mask separately. Account
for the saved pre-run mask in the guards and exact restore.

Use separate namespace barrier and durable parse/identity readback after
each sub-rename. An initially absent hive omits the first rename and its
inverse restores absence by moving the exact new hive back to staging.
Use S1 known partial for the listed missing-canonical state and the
postboot reversal states below. Acknowledging
one swap requires complete canonical readback, the saved old identity
(or original absence), and an effective hold. No in-place writes. Assume
qualified FAT sector atomicity and barriers from section 1. Treat
endpoint and chain combinations outside the tables and torn canonical
bytes as blocked, with all surviving files retained. Preserve separate first-original data for removal.

Compare the library's results with Windows-written reference hives for
the same edits on each admitted edition. Fixture key creation and lookup
(including LogConfig and Driver keys), typed value edits, deletion and
free-space reuse, growth in place, relocation to an existing block and
growth requiring a new RGDB block. Check native lookup and complete
typed projections, untouched data, checksums, hashes, block count and
free-list/ID consistency. Permit different valid storage placement
from the Windows-written hive, with the same logical projection.
Include malformed checksum, hash, free-list and reference cases.

Backup engines can change a hive outside Setup's lock, including at boot
between release and verification. Inventory the following sources
before intent and at release. Leave OS backups and restore points intact.

| Edition | Restore sources and gate |
|---|---|
| 95 RTM and OSR2 | Inventory and fingerprint SYSTEM.DA0 and any present USER.DA0. Qualify fallback to older copies, including restoring SYSTEM.DAT without restoring USER.DAT. Keep backup files outside the swap. |
| 98 first edition and SE | Inventory SCANREG/AUTOSCAN enablement, paths, configured backup directory and all RB0xx.CAB slots. Qualify automatic restore, manual restore and rolling backup of the new registry. Identify restored hive pairs and separately restored members. |
| Me | Apply the 98 scan/backup inventory and qualify System Restore rollback of registry, protected files and startup names together or separately. Include the possibility of a restored PLAT.VXD, VMM32.VXD, INF or Uninstall entry as well as hive replacement. Never enter System Restore with the block active. Validate the block again after a reset or a restored boot before using the offline worker. |

Before intent, qualify and seal the reachable precommit states and
inverse rules. Revalidate the same gate immediately before release.
Prove section 3 input and safe startup and redetection
for every reachable restore-source combination with the installed file,
binding, INF/cache, queue and startup states, including rollback to older
coherent and mixed sets. Require upgrade admission to show safe first
boot even if restore precedes the bridge. Refuse an individual plan if
a reachable restore combination cannot be proved safe and reversible
by the sealed precommit rules below. Include ordinary online changes
through both trial boots and until phase 4 is durably selected. Hold
the route if that interval cannot be constrained to qualified states,
including coupled restores of non-hive objects. An active hold
prevents the installed OS restore engines from running. Independent
maintenance media must also exclude manual restore and other writers.

Seal a receipt in preallocated private local slots outside known restore
scope. Include generation, restore-source fingerprints, exact pre-run
and intended hive hashes, targeted typed projections and image, startup,
registration, queue and binding identities. Keep receipt and recovery
references through commit while a restore can undo owned effects.
On the first boot and every later local /LIST, /VERIFY, /RESUME or
/UNINSTALL, compare the owned projection and effective evidence with the
receipt. Use exact file hashes for offline identities and match owned
state after legitimate online hive churn. Changed backup inventory alone
does not imply restore. Detect a known older projection, mixed pre-run
and committed fields, missing registration or a known restored file
before acknowledging live proof or admitting new work. Preserve foreign
or unexplained state. Document the independent real-DOS check when
Windows cannot start or the entry was restored away (DRAFT).

Keep the saved pre-run sibling and reserve an empty same-directory
quarantine name per affected hive before intent. Seal the recovery
classes below for each hive and the allowed combinations across the
whole set. After boot and before committing or acknowledging any
inverse, recheck every canonical and saved member, its role, aliases,
attributes and separate chain, and all sealed owner guards. A
fingerprint or targeted projection alone cannot authorize a rename.
For a recognized restored or legitimately rewritten file, classify
it by a fresh complete typed comparison against the immutable pre-run
and intended copies, including untouched keys, subtrees, value types,
profile mappings and every logical owner. Allow physical layout
differences only for an edition-qualified rewrite. Any unexplained
metadata change blocks reversal. Qualify restore provenance from the
sealed source inventory or known OS rewrite path and observed full
state. An exact pre-run canonical restored by the OS still requires
an independently intact saved sibling when one was recorded.

| Postboot canonical state under hold | Precommit reversal |
|---|---|
| Exact intended endpoint | Use the ordinary exact inverse. |
| Qualified restore or rewrite equivalent to the full intended state, with its owners intact | Rename canonical to the sealed quarantine name, then restore the exact saved pre-run sibling or recorded absence. |
| Qualified restore or rewrite equivalent to the full pre-run state | Use the same quarantine and restore sequence to reestablish the exact pre-run endpoint. A previously absent hive restored to absence is already reversed when its saved name is also absent and the observed absence is qualified by the sealed restore rule. |
| Absent canonical after a qualified quarantine rename | Require durable identity of the quarantined file and intact saved sibling or recorded original absence. Restore the saved sibling or verify absence. Recognize the completed inverse by the exact pre-run endpoint and the recorded quarantined object. |
| Other state, including a known older projection differing from both full states, a newer owner, unrelated logical edits, or a missing or damaged saved sibling | Keep the observed hive and owners intact and block the inverse under independent hold. Do not settle. |

Before the quarantine rename, durably record the classified member's
exact identity in a preallocated recovery slot bound to generation,
hive and inverse step. Flush and read back each rename and use that
record to reconcile a cut before or after either rename. Recheck the
whole set before moving its first member and guard each step again.
Treat an unexpected postboot state as blocked even when the targeted
values alone match. Record the actual leftover (DRAFT), including the
affected paths, expected and observed identities/owners, reachable
worker and pending recovery action. Keep the hold, journal, copies
and receipt for independent recovery. Phase 3 uses these rules for
failed verification, explicit recovery and torn-commit fallback.
Require exact restored readback and restored live proof before phase 5.
Quarantined files remain until guarded cleanup.

After durable commit, qualify the observed restore against the receipt
and finish the prior S1 settlement and any owed follow-ons before new
intent. From independent real DOS with the target mounted as data and
boot excluded, recheck the current owners and stage and verify fresh
copies of the current hives, their edits, exact pre-run backups and
unused recovery names. Flush them and seal the new S1 generation,
with hold acquisition (three renames and any required attribute
primitives) first and release after replay. Save and read back intent,
then save active for the first primitive before changing a startup entry. Acquire and prove the full
startup block before replaying any still-owned intended projection.
Use exact pre-run inverses and restore affected files or registration
through the qualified adapter at its admitted checkpoint. Preserve
unrelated post-commit registry changes. Recheck input and native effects before release and
require fresh live proof before settling. A divergent owner, unreadable
receipt or unproved restore remains pending with independent recovery.
Never replay a committed whole-hive copy over a newer hive. Cut detection,
staging, intent, each hold rename and replay. Assert that incomplete
staging or intent leaves startup names unchanged, partial hold permits
no payload replay, and reopening reconciles hold endpoints under S1.
Prove repeated restore or reset is idempotent.

### 6.3. Mixed trial and primitive budget

Optional DOS startup for 95/98 remains in release 1 for qualified
profiles. For mixed 95/98, stage before intent and hold throughout
offline apply. Admit the retained old DOS pair under the new Windows
payload (PLAT.VXD, migrated INF and registry state) as the slot-one boot
combination. The retained choice must start Windows with its old DOS
driver resident and its exact sealed prior tail, with no /S2GEN token
if the prior tail had none or with exactly its sealed prior-generation
token. Refuse a choice that stops at DOS. Before releasing the hold,
apply the shared pairing check in sub-slice 0 and the section 4 preboot
input proof to this specific combination, including any reused DOS
control block and the working keyboard and pointer through boot and
recovery. Seal one final S1 Trial handoff at k=N with two required
evidence slots and the same Win32 /VERIFY command for both observations.

Bind both preallocated slots to the recipe, target, exact publication
and sealed receipt, and a non-reused trial attempt. Publication identity
covers the effective CONFIG, startup files, loader/core/modules and
published Windows images and INF choices. Compare OS-managed state
to the receipt's permitted projections and owner guards at each boot.
Under exclusion record admission in independent maintenance DOS with
no PLATDRV resident. For slot one, boot the retained old choice into
Windows under the new Windows payload. Require the exact old resident
identity and sealed prior tail, with no token or exactly the sealed
prior-generation token as recorded. Reject the new attempt's token in
slot one. Verify the live pairing, working input and callable recovery.
Flush and read back that record before authorizing the second boot.

For slot two, boot the new choice into Windows and require the exact
new resident identity, tail and sealed generation token, using the
section 3 resident checks for both observations. The change in resident
state proves an intervening boot. Also prove mover, loaded VxD, Windows
resources, input, bindings and consumers for the new choice. Slot two
references the exact durable first record. Revalidate publication and
receipt at both observations and before commit. A repeated /VERIFY
with the old resident can report the owed command only. A new resident
before the durable old observation cannot fill either slot. On reopen
in the new boot, recheck the first record and recollect current live
proof even if slot two is durable. A bypass, failed due proof, changed
publication or receipt, torn slot or reordered or replayed evidence
leaves reversal pending. S1 torn-checkpoint fallback takes precedence.
After recovery, a later admitted trial uses a fresh attempt and two
fresh observations. Require restored boot proof after guarded recovery.

Before intent compute the exact S1 cursor count from the sealed
admitted recipe. Count the offline maintenance boot cursor or native
native-bind cursor where applicable, six hold acquisition/release renames
where needed, each file publication rename and each retirement rename before trial,
each hive swap, each attribute clear or restore around hold and hive
renames, and each registration and other deferred primitive.
Count each follow-on against the same limit in its own S1 generation.
Trial observations at k=N and typed hive edit records consume no extra
primitive cursors. Reject a plan above 256 before writes, without
splitting a required atomic operation. Independently compute the exact
serialized .RCP byte length and staged space before writes. Admit a
valid recipe through 32,768 bytes and reject 32,769 or more even if the
cursor count fits. Include external edit files, immutable backups and
space for qualified quarantine renames in staged space and validate external
limits independently. Include token bytes and their inverse data in
each recipe that publishes a tagged DEVICE line. Exercise a combined PS/2,
multiple SMBus, INF/cache, WIN4G and DOS plan with SYSTEM.DAT and USER.DAT.
Vary independently owned INF/PNF pairs and other admitted effects to
reach 255 and 256 primitives, then add one to reach 257. Check the exact
cursor count in both directions and refusal at 257. Grow the typed hive
edit list beyond 256 while preserving the same hive swap cursor count.
At a fixed legal cursor count, vary inline identities and references
to test valid serialized recipes at 32,767 and 32,768 bytes and refusal
at 32,769 before writes. At a fixed inline size, grow the external
list past the DOS buffer, test its 16 MiB limit and reject a file one
byte over it, torn records, bad counts and out-of-range backup spans.

**Host gate.** Both models reuse winfix.c and thavedisk.c data for stale PRE,
omitted values, absent/saved LogConfig and shared/new Mouse class. Cut
each staged DevLoader edit, including failure clearing the first of two
SMBus instances, each swap sub-rename and each inverse in both hives. Cut attribute
clears and restores around hold and hive renames, in both directions.
Check the exact masks and classified states, refusal of unexpected
masks, and the added cursor count.
Seed torn hive copies, dropped swap barriers, cross-links, malformed
CREG and a backup restore after commit on each restore path above.
Before commit, cut failed /VERIFY, /RECOVER and torn commit with exact
intended, fully equivalent rewritten and restored pre-run hives.
Include mixed SYSTEM.DAT and USER.DAT recovery classes, an initially
absent hive, and cuts at the recovery slot and each quarantine and
restore rename. Test refusal before release for a reachable older
non-equivalent restore. Inject an unadmitted older restore, a newer
owner and a change confined to an unrelated subtree, each with the
saved sibling intact. Assert hold, intact observed state and a
reported leftover. Exercise regenerated cache quarantine without
cluster freeing during reversal and cuts in phase 6 unlink.
Cut OS registry calls and barriers during apply, inverse and
registration cleanup, with typed intermediate states and flush
failures. For the mixed trial fixture maintenance admission without a
resident. Accept the exact tokenless prior tail in slot one on the first
upgrade and the exact sealed prior-generation token on a second upgrade,
each followed by the new token in slot two. Reject the new attempt's
token in slot one, a missing sealed token, an unexpected token on a
tokenless tail and any other tail mismatch. Fixture a prefix-only old
resident under the new VxD with a reused control block. Assert shared
pairing and preboot input proof for that combination before hold release
and verify live pairing in slot one. Withhold each proof in turn and
assert the hold stays in place. Also test new first, same-boot duplicates,
missing or wrong slot-two token, an old choice that stops at DOS, bypass,
first-slot replay after a publication change or from another attempt,
torn slot and torn commit. Cut the new recovery generation and test
an unrelated value changed after commit and an owner that must block replay. Seed foreign takeover between guard and write, and safe versus
unproved foreign boot. Cut shared migration/withdrawal at each INF/PNF/cache
move, rebuild and inverse and each instance effect. Seed stale WININIT
replacement or deletion including pointer aliases, and prove unrelated queue
preservation and legitimate consumption. Simulate VxD-only winhid redetection
with and without retained RDCSMBD.INF, unsaved winhid removal and the
prefix-only 0.2.0.0 unbound/no-backup exception alongside the older backup
rule. After winhid removal assert unbound and neither INF reclaiming it.
**Guest gate.** Per 9x edition qualify loaded/missing-distribution
replacement and withdrawal, all hold rename prefixes and inverses,
fallback, explicit WIN, bypass, reset, power return and maintenance-media
loss. Exercise hidden, system and read-only renames on every maintenance
DOS and cut each required attribute change and inverse. Check the IO.SYS directory
slot and actual Windows 95 boot-sector behavior. Verify exact restored
names, attributes and hashes and untouched MSDOS.SYS at each IO.SYS, WIN.COM and VMM32.VXD rename cut during
acquisition, release and reversal. On mixed 95/98 show that target
CONFIG never runs under the full block and run both distinct trial
boots with the old and new resident evidence in order. Exercise cache rebuild,
redetection, IOS.INI/PLAT.PDR, independent recovery and each edition's
CREG and backup-restore cases.

**Windows-written hive reference leg (box 3 only).** On each of 95 RTM,
95 OSR2, 98 first edition, 98 SE and Me use a disposable overlay. Capture
baseline SYSTEM.DAT and selected USER.DAT from independent DOS. Boot
Windows, apply the fixture's recorded typed edits through the native
registry API, verify with native queries, flush, and shut down cleanly.
Boot independent DOS again and capture the Windows-written hives before
another Windows startup. Record edition, hive path and profile, exact
ordered edits, native query results and identities of both captures.
Use the same baseline and edit list for the library comparison in
section 6.2. On a separate overlay verify Windows loads the
library-edited hives and finds the intended keys and values without
repair or fallback.

On Me start with the old VxD loaded and working independent input.
Stage locally, remove distribution media and boot separate real DOS.
Cut before and after each IO.SYS, WIN.COM and VMM32 rename, barrier and
journal acknowledgment on acquire, release and reversal. With the full
block, remove maintenance media and attempt normal startup and fallback.
From independent DOS also attempt the installed explicit WIN path.
Assert that PLAT.VXD and WIN4G never load during the hold and that the
worker remains reachable when media return. Repeat with torn staging
and a cut between hive renames. Complete an upgrade and installed
uninstall, checking restart, cache rebuild, live owner/version, input,
resources and exact recovery to the old state. Exercise SCANREG and
System Restore before /VERIFY and after commit, with hive-only and
file-plus-hive rollback. Check receipt detection, hold reacquisition,
foreign-state refusal and recovery followed by a fresh live proof.
Online fresh bind keeps its separate gate. Cite 0006 section 7.1 bind/pad/release evidence
for 95, 98 SE and Me and 0007 step 1c live handover before promotion.

## 7. Installed uninstall and interrupted recovery

File setup/s2remove.c. APIs
int s2_remove_plan(const S2Inventory *, const S2Originals *, SPlan *);
int s2_recover(const S2IO *, const SCommand *, SWorkspace *, SResult *);
Use the same planning for explicit component deselection and uninstall.
Check active, queued and retained consumers, including winhid install
records and handback dependencies on an image, INF, DevLoader, startup
or option. Where required, remove winhid first, restart and verify input
before planning; follow rdchid-install.md and winhid 0011 section 9.
Preserve required rollback references. Check both removal orders. No
platform Setup operation installs winhid, binds RDCSMBD.INF or changes
receiver-owned Options. /K is only for proved real-DOS or early Windows
removal with inert retained files, publication, handback and dependencies.

| Removal state | Transition and invariant |
|---|---|
| Entry and preflight | Resolve installed PLATUNIN for DOS/early Windows or local Win32 SETUP /UNINSTALL for 9x, with exact recorded target. Save installed pre-run bytes and originals. Prove input, stand-down and shared-state guards before effect. Refuse PS/2 adoption without validated stock original. |
| Restore / withdrawal | Use section 3 publication or section 6 hold. Restore verified release-independent original or prior absence, or leave eligible SMBus unbound. Legacy platform bindings are upgrade rollback state only. Remove no active or shared reference. |
| Legacy fallback | Verify exact old PLATUNIN, target and dependencies. Follow plat9x.md for 95/98 MS-DOS-mode import then real-DOS cleanup, or Me Device Manager handback then DOS-box cleanup. Prove restore and recovery across the split, independently of fresh bind admission. |
| Interrupted /RECOVER | Reacquire exclusion and hold as needed. Reconcile actual effect and invert only owned expected state to installed pre-run. Keep a blocked foreign inverse pending and exact recovery command callable. A successful reboot alone cannot discard residual work. |
| /VERIFY / retirement | Require live input, owner/mapping, image or absence, provider, resources and candidate readback for the exact restored or withdrawn boot. Retire the local entry and worker in the order below. |

Record allowed continuations and exact next invocation by entry and target.
For example, the real-DOS 9x worker uses PLATINST.EXE /W:dir /RESUME or
/RECOVER with the recorded boot identity, including for uninstall. Win32
installed /RESUME continues the fresh native bind and verifies installed
results under section 5. /VERIFY checks the authorized Trial boot. DOS and early Windows use the same recorded worker and mode
selectors with /RESUME, /VERIFY or /RECOVER. /VERIFY cannot cancel a durable
reversal or treat an unreadable alternate as permission to commit.

A retained old menu choice or guard leaves SJ_MENU or SJ_GUARD set. The
S1 terminal flag requires both clear. After verified component removal
return result 4, keep the local worker and retirement evidence callable,
and document the exact retained choice/guard, files and continuation
(DRAFT). Retry must preserve the reported residual state. Test each
retention combination, including an uninstall retry and media loss.

For a terminal 9x uninstall, keep local SETUP.EXE and PLATINST while
Windows verifies withdrawal. Preprovision the cleanup worker outside the
directory to be removed and seal its exact command and cleanup objects.
In phase 6 on Windows remove only the owned Add/Remove Uninstall key
through the running registry API. Flush and verify absence before
advancing.
Persist the next real-DOS cleanup command with the journal. Until the
parent exits, keep the local SETUP.EXE intact and callable even with
the key absent. Boot independent DOS, confirm the Windows image is no
longer running, validate withdrawal, absence proof, receipt dependencies
and the recorded cleanup objects. Retire the inert Windows image and
its directory from the separate DOS worker using journaled cleanup.
Require all recovery references and restore obligations to be clear
before retiring the final worker and journal using the S1 terminal
sequence. DOS PLATUNIN can unlink its own image at its qualified final
cleanup edge. Keep the journal callable through S1's terminal cleanup
order and check idempotent terminal residue.

Cuts before or after Uninstall-key removal resume from the exact typed
key state or absence, without deleting the image. Cuts after Windows exits
or between offline file and directory removal resume from the external
worker and journal. Block on new references or changed ownership. If
online key retirement or the independent cleanup leg cannot complete,
return 4 and document the actual leftover (DRAFT): retained owned
registration if key removal failed, or inert local SETUP.EXE and its
directory if offline retirement failed, plus the exact callable worker
and pending command. Test both cases and cut each registration flush,
parent exit, proof handoff, offline unlink, directory retirement and
terminal write/deletion edge.

**Host gate.** Both models cut registration creation/retirement, stand-down,
partial removal and each inverse, including failed uninstall restoring
Step A pre-run and successful uninstall restoring exact original or absence.
Test /K gates, old PLATUNIN identity and legacy split, media loss, both
removal orders, repeated /RECOVER and /VERIFY on wrong or forbidden boot.
Verify token retention through commit and menu follow-on, exact token
restoration on failed uninstall and retirement on successful uninstall.
Exercise the 95-byte effective tail limit on follow-on publication.
Seed early journal deletion and cursor reset at reboot. Retain pending
worker/entry during incomplete restore and test recovery from cleanup cuts.
**Guest gate.** Installed and legacy paths qualify separately per edition.
Test with loaded images, missing source media, both removal orders, dependent
refusal, actual reboot, recovery and final callable-entry retirement.

## 8. Build, package and fixture wiring

Files build-win.cmd, build.cmd, setup family manifests, inf/PLATDEV.INF and
the family packaging list. Extend build-win.cmd to compile shared helpers
and S1 objects with Open Watcom 16-bit DOS large model (-ml) for
PLATINST.EXE, PLATUNIN.EXE and the DOS SETUP.EXE entry bound to each DOS
or win1-3 media manifest. Keep bulk storage off the stack, use bounded
segment-sized streaming buffers and exercise the production stack bound.
Use the same winsetup.c dispatch, with separate entry definitions for
DOS Setup, install/removal workers and Win32. Build the waitable 32-bit
Win32 SETUP.EXE for 95/98/Me with the Win32 read/write adapter and DOS-box bridge and release OS
import floor. Stage verified local continuation copies with the family
target and command. Keep build.cmd paired DOS/VxD output and existing image
and link checks. Use the 0008 section 7 path changes only with the 0007 move.

| Package row | Build admission |
|---|---|
| dos, win1-3 | Bound DOS entry and workers, PLATDRV.SYS/PLATCORE.BIN and admitted modules only, applicable pci-4g. Preserve existing qualified early Windows input; omit Step A PLAT.386 and new mouse/input payload. |
| 95-98-me | Win32 entry and DOS workers, exact paired Step A PLAT.VXD 0.2.1.0 / 80000032h and PLATDEV.INF, applicable bus/pci-4g. Optional DOS pair only for qualified 95/98 main profile. Omit PLATMOU.INF, PLATMOU.DRV, PLATMO12.DRV and PLATWHL.EXE. |
| PLATDEV.INF | Retain manifest-approved I2C rows, System class, controller section and DevLoader for PLAT.VXD. Drop retired PCI\CC_0C05 in all admitted copies. Remove WIN4G from SourceDisksFiles and CopyFiles. Constrain Options and all implicit writes to qualified effects, with no pointer or mover side effects. For migration verify retained Options or absence through the published identity. |
| Release candidate | S2 package checks verify family binding, exact INF effects and allowed payload rows, including paired images and excluded input payload. Candidate bytes stay outside free/ until S4/S5/S6 qualification. |

Use section 1's sub-slice 1 test/run.cmd --setup-s2 mode and retain
existing winfix and Step A modes. Retain winfix.c and thavedisk.c legacy
coverage. In sub-slice 8 wire packaging and convert setupcheck.py from
extracting static C from winsetup.c to pairing and package checks through
the linked helper binaries. Include malformed resources and INF,
same-MS/different-LS, package mismatches, no writes on refusal and
forbidden WIN4G effects. Run the imported upstream fixture alongside the
platform adapter coverage. Fake-only runs never edit live config or registry.

Run the baseline then enable each seed independently and require its
designated assertion to fail. For section 6's applicable invariant matrix:

| Invariant | Seed and host assertion |
|---|---|
| Preview and refusals leave target and transaction records untouched | Seed a writable /LIST log and pending verifier/reversal start separately. Assert unchanged target state and zero worker starts for /LIST. For a probe-dependent refusal, assert no mutation worker starts and owned scratch is cleaned. |
| Detection read-only | BAR size probe writes all ones. Assert zero PCI writes or bus transactions. |
| First originals and absence survive upgrades/retry | Overwrite the first backup with installed image. Assert immutable originals and separate installed pre-run restore. |
| Intent and backups precede mutation | Skip intent barrier before binding effect. Crash and assert every mutation has recoverable prior state. |
| Valid durable generation only | Select newer torn header, and separately a torn selector with valid record. Assert selection and S1 recovery restrictions. |
| Preserve foreign and unrelated state | Omit last Enum/DevLoader check after takeover. Assert no affected mutation or inverse. |
| Preserve shared state | Clear shared class, retire referenced INF, or restore older shared image with retained 9x sibling. Assert sibling state and references survive. |
| Working input at every admitted boot | Release hold after file copy alone or remove sole verified DOS input route. Assert preboot gate and input survival. |
| Effective deferred readback | Count queue admission as redetection. Assert fresh effective image, owner, mapping, input and bus readback. |
| Exact removal and reversible failure | Discard journal before reversing partial binding clear. Assert pre-run restore and callable removal through cleanup. |
| Bounded idempotent recovery | Reset durable progress on reboot. Assert progress or stable pending and no replay of completed mutation. |

The SCM service/control-set and ConnectMultiplePorts seeds and NT-only legs
belong to S3/S5. S2 runs the corresponding 9x shared-object and deferred
redetection cases above. Host fixture success qualifies logic and fake cuts.
Release admission requires per-route live proof on exact S4 bytes, including
real persistence, boot, native installer or manual fallback, drivers and input. Freeze 0007 step 1a
baseline/traces and satisfy applicable step 1b binding and pinned client
gates before dependent builds. Record S5 live runs in docs/testing and the
affected READMEs. Repeat affected gates after a byte change.

For each 9x edition, qualify joint receiver separately on clean and old
input with both exact packages. Prove active RDCMOU.DRV and RDCHID service 2
relative/absolute motion, buttons and wheel, unchanged Options or absence,
live 0122h and the manifest capability word (80000032h for suffix-bearing
Step A, 80000012h for the prefix-only baseline), and inactive replacement
client. Exercise first boot, retry, reverse and both removal orders.
Prove winhid full-plan refusal on
install and retry for served pad, served non-pad HID and unreadable required
log with started controller. Verify temporary outage warning and explicit
independent input and unattended refusal. Gate combined PS/2 or SMBus plus
interim I2C separately under Appendix A with both orders, ownership, delivery
and independent full-plan refusal. Keep enhanced 3.x on its working package
and hold any unqualified edition or route from candidate advertising.


### DOS pointer handoff strings (DRAFT)

The DOS entry help lists the winhid kit and ownership options.
`/Y` and `/UNATTENDED` are aliases for `/YES`. The inventory below
lists annotated output and help with spacing normalised.

<!-- DOS DRAFT strings start -->
```text
%d files -> %s\SYSTEM
%d of them are in use and get replaced at the next start of Windows (WININIT.INI)
%s cannot be read. Run PLATINST.EXE from the package directory.
%s failed winhid kit validation in "%s". Supply winhid's win1-3 folder.
%s: PS/2 restore is not ready. Check the registry backup and see plat9x.md before retrying.
(without /O the options of an existing installation are kept)
/ALL every supported Windows found, without asking
/BOOT:X: use X: for CONFIG.SYS and the boot ownership marker
/CALLER:RDCHID record a handoff requested by winhid Setup
/DOS Windows 95/98: also load PLATDRV.SYS from CONFIG.SYS (DOS sessions)
/FORCE in a Windows DOS box, continue if PS/2 restore cannot be confirmed
/FORCE install even when WINUSB is found
/K keep the files, change only CONFIG.SYS, SYSTEM.INI and WIN.INI
/NOPS2 accepted for compatibility
/NOWIN skip Windows setup
/O ... everything after /O becomes the PLATDRV.SYS options,
/REBOOT restart the computer when done
/W:windir only this Windows (default: setup lists the Windows installations
/W:windir only this Windows (default: the ones you pick of those found)
/WINHID:path use the win1-3 folder from the winhid release kit
/Y no questions (all Windows found, no confirmation)
/YES select all Windows found without asking for a kit path
Before it changes anything it lists what it will change and asks. The files of the
Cannot keep the list of Windows installations in memory.
Cannot prepare Windows 9x changes for %s.
Cannot prepare Windows pointer changes for %s. Check its files and restore data.
Cannot publish %s
Cannot read %s
Cannot read pointer owner list %s.
Cannot resolve pointer driver path in %s: %s
Cannot stage %s
Cannot stage changes to %s
Cannot verify pointer ownership from %s.
Cannot verify the legacy linked mouse and its backups. Place the earlier PLATMO12.DRV in the staging folder or on the media.
Choose a package directory outside %s to leave its mouse installation unchanged.
Could not reserve four PS/2 scratch files in SYSTEM (PLATP000.$$$ through PLATP999.$$$)%s
Invalid or overlong winhid folder path.
Legacy platform mouse in %s. Include it with /W:%s or /ALL.
Missing pointer restore data in %s [PLATDRV].
Missing pointer restore file: %s\%s
Mouse: %s gets no pointer motion with this DOS pair. Choose a compatible mouse driver in Windows Setup.
Mouse: the driver chosen in Setup stays (%s)
No kit path was entered.
PS/2 mouse: left to its current driver
PS/2 registry restore failed after publishing the file changes. Retry PLATUNIN for this Windows tree. Registry backups were kept%s
PS/2 scratch file left in SYSTEM: %s
Path to winhid's win1-3 folder (Enter to cancel):
Pointer handoff remains in %s.
Remove the existing Windows pointer installation before changing DOS pairs.
Select early Windows and Windows 9x in separate runs with /W:windir.
Selected Windows changes removed. Shared DOS files and CONFIG.SYS were kept.
Supply /WINHID:path to select the winhid win1-3 folder.
The 0123h DOS pair has mismatched versions or an invalid capability word.
The CONFIG.SYS driver path must fit and contain no spaces.
The Windows wheel helper needs a path without spaces or commas.
The kit path is too long. Try again or press Enter to cancel.
The sibling winhid folder path is too long.
Usage: PLATINST.EXE [directory] [/W:windir] [/WINHID:path] [/YES] [/NOWIN]
Usage: PLATUNIN.EXE [/K] [/W:windir] [/Y] [/REBOOT] [/FORCE]
[/ALL] [/DOS] [/FORCE] [/O options...]
and keep any registry backups
cannot delete the previous file at %s
cannot remove the replacement at %s
directory where to install (default: the directory of the newest Windows chosen)
e.g. PLATINST.EXE /O /R:3
existing mouse or wheel file kept: %s
foreign mouse or wheel file kept: %s
in the directory CONFIG.SYS loads the driver from).
it finds and asks which ones to set up)
live file changed or cannot be verified; keeping %s and any backup
live file ownership cannot be verified; keeping %s and any backup
package directory it is started from are kept (the driver's files are deleted only
the old PLAT mouse driver stays installed in %s
the original was kept at %s
unreadable winhid ownership marker in %s
wheel helper kept because Windows startup may still use it: %s
winhid ownership marker keeps the DOS pair and its binding in %s
winhid ownership marker keeps the current PS/2 binding in %s
winhid ownership marker protects %s
winhid owns the pointer binding in %s
winhid startup detected in %s. Checking the pointer restore record.
```
<!-- DOS DRAFT strings end -->

### Pointer handoff ownership

PLATOWN.LST lives beside the DOS pair. Each line has a kind (1 for WIN100,
2 for WIN200, 3 for SYSTEM.INI), the canonical Windows directory and a
trailing by=platform or by=rdchid tag. An older untagged entry is read as
by=platform. Setup carries the list when it changes the pair directory.
Removing one handoff keeps the shared DOS files and CONFIG.SYS while any
owners remain. The list also identifies a handoff whose restore files
have been lost.

On Windows 3.x Setup leaves other mouse routes in place. It can hand off a
verified retired PLATMOU route, repeat its own RDCMOU handoff or fill an
absent or no-mouse setting. MouseHash and WheelHash in [PLATDRV] are stable
adoption keys. Each value is a decimal byte count, one space and the
64-digit SHA-256 digest of the bytes Setup published. Setup checks the live
bytes before replacing or recovering its files.

#### WinHID interface and owed cross-repo reading

Read record 0019 section 9 with the deciding review H1, M1, M4 and P7
against a released kit and both uninstall orders. The kit ships RDCMOU.DRV,
RDCMO12.DRV and RDCWHL.EXE under win1-3. /WINHID is authoritative. Without
it, Setup tries the win1-3 directory beside its package directory before
offering the interactive prompt. SHA256.TXT is one level above win1-3.
Each entry has 64 hexadecimal digits, two spaces and a kit-relative path.
Setup verifies all three hashes and requires MZ and NE headers, matching
resident module names, released descriptions and a 65536-byte ceiling.
The expected Windows field is 0000h for RDCMO12 and 0300h or 030Ah for the
Windows 3.x images. Confirm the field values against the released images.
Order the four numeric fields of the exact nonresident entry 0 description
for file version comparisons. The prefixes are "RDC WinHID mouse driver "
and "RDC WinHID wheel helper ". A copy with the same or a later version
stays in place. Verify these names and descriptions in the final kit,
including the RDCMO12 resident name and the change to MOUSE when linked.

Platform alone swaps PLATMOU or PLATMO12. WinHID delegates the same swap
with /CALLER:RDCHID and /WINHID. Only WinHID writes RDCHOWN.INI and only
platform Setup writes its own record. Read RDCHOWN.INI from the DOS boot
root (or /BOOT:X:) and from each discovered Windows tree. The boot marker
carries [RDCHDRV] and DOS or 3.x [PLATFORM-I2C]. The file sections
[RDCHDRV], [RDCMOU], [RDCMO12], [RDCWHL] and [PLAT386] carry Owner=rdchid,
a marker-relative Path, Version and Sha256. A live matching path and
digest protect the file and its binding. A listed path with changed
bytes is foreign. An unreadable marker makes affected files foreign.

[PLATFORM-I2C] records the platform call result for slice 1c. It
carries Origin and, for an installed part, Version. Pending and Retry
default to zero. Only the platform owns the files of the I2C part.
[RDCHID] Installed=1 and a CONFIG.SYS DEVICE or DEVICEHIGH line for
RDCHDRV.SYS are coarse signs. On adoption keep the live mouse, its
binding and the platform's [PLATDRV] record.

[BINDING-9X] carries Owner=rdchid, Binding, Path and Sha256. Binding
names the mouse.drv value as mousedrv:<file name> or the device instance
as devnode:<instance id>. When the live value and the RDCMOU.DRV digest
match, Setup keeps the PS/2 binding and continues removing the
platform files.

The copy of sha256.c in Setup differs from the adapter's copy only by
replacing SU32 with unsigned long. The adapter branch's s2hive.c should
include sha256.h and drop its own copy.

#### Linked images and staging memory

The early Windows linker copies the nonresident description unchanged.
The host fixture and the scratch relinks of the Windows 1.04 and 2.03
pairs verified that the linked MOUSE description is the RDCMO12
description. If another retail layout drops the description, identify
the linked module by its SHA-256 and record LinkSha256 in the platform
record.

The stock retail Windows 1.04 and 2.03 pairs were read. The module chain
contained 12 and 13 modules, respectively. Both MOUSE modules are installed
mouse drivers and Setup keeps them and reports their descriptions. The verified
retail no-mouse catalogue is empty. The host fixtures supply synthetic rows and
exercise exact description, size and SHA-256 checks. The version field records
the retail release and the matcher checks its Windows family against the
selected tree. The hash covers the raw MOUSE extent in BIN followed by the raw
MOUSE extent in OVL, each ending at the next module's corresponding offset.

| Windows | Resident name | Nonresident description | Code bytes | Data bytes | Module bytes | SHA-256 |
|---|---|---|---:|---:|---:|---|
| 1.04 | MOUSE | Microsoft Mouse (Bus/Serial) | 1430 | 286 | 2912 | 4dba0467e7903d567c0aff0c6892be19d658c1a52824a001d89fce9b4393120f |
| 2.03 | MOUSE | Microsoft Mouse | 2428 | 19 | 5104 | 35713d6e05eeb79cdc23d99819f3328064f8a21671560e695669d5c23c905ccd |

No-mouse installs of 1.04 and 2.03 are still needed. The Windows 1.01 and
2.11 media are unavailable, and both no-mouse and chosen-mouse readings
for those releases are owed. The guest leg needs retail no-mouse pairs
on writable copies, an eligible DOS pair and a validated pointer kit.
Run the 16-bit installer with one and two selected trees, measure peak
conventional memory, check the linked description, and verify that removal
restores both files byte for byte.

The headless DOS harness ran the 16-bit installer on scratch copies.
The normal installer kept and reported all eight selected MOUSE modules
across five runs. A scratch build used test-only identities to reach the
link path with the same retail copies and a synthetic pointer kit. Both
retail layouts have a zero-segment FONTS module. Shifting that module
skips the empty segment table, since a zero-byte DOS write would
truncate the staged BIN. The relinks kept the kit description and the
uninstaller restored both original files byte for byte in all five runs.

| Windows | Selected trees | Stack write high water (bytes) | Setup heap high water (bytes) |
|---|---:|---:|---:|
| 1.04 | 1 | 6286 | 19730 |
| 1.04 | 2 | 6280 | 19730 |
| 2.03 | 1 | 6286 | 19730 |
| 2.03 | 2 | 6280 | 19730 |
| 1.04 and 2.03 | 2 | 6280 | 19730 |

The stack figure is the deepest write in a painted 12288-byte stack.
The heap figure is the maximum live allocation size tracked at Setup's
allocation calls. The peaks were measured independently and exclude
the loaded image, fixed data, allocator overhead and runtime
allocations. The production no-mouse handoff and its memory readings
remain owed on the guest.

The host staging fixture links synthetic pairs with 512 KiB added to BIN
and 256 KiB added to OVL. The image path retains zero complete images and
one 4096-byte transfer buffer, with fixed-size image cursors and link
tables. The independent NE header workspace is 2048 bytes. The measured
host image cursor is 20 bytes. Plan rows hold paths and state and are
limited to 256. The fixture checks a 4096-byte payload buffer, image
cursors of at most 32 bytes each and less than 8192 bytes of plan rows for
the one- and two-tree runs. The figures exclude INI line storage, fixed
link tables, stack and runtime overhead.

| Selected trees | Transfer buffer | Plan rows in bytes | Linked outputs and backups staged in bytes |
|---|---:|---:|---:|
| 1 | 4096 | 4992 | 1575623 |
| 2 | 4096 | 6656 | 3151246 |
