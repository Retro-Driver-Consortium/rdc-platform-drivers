# 0008 - Platform Setup

NT input images: moved to rdc-winhid, record 0018.

Status: Proposed

## 1. Release boundary

Ship platform Step A alongside the first rdc-winhid release, subject to
section 7. The payload and input route depend on the selected mode.
The interim PLAT.VXD reports 0122h/80000012h and forwards I2C input
through RDCHID.VXD service 2 to active RDCMOU.DRV. A replacement I2C
client needs the compatible bus ABI, at least 0122h, VALID and BUS set,
and INPUT and INTREE_I2C clear. Keep the runtime, provider, claim and
handover gates in records 0006 and 0007, including 0007 sections 3, 4, 12
and 13.

Adopt the paired image/INF preflight, mouse warning and record 0006
section 7.1 from platform revision
`992e43dd4e448516e98fe92e3a2aa219393446f9`. On agreement replace the
version mapping in 0006 section 4.4. Old input PLAT.VXD is 0.1.0.0,
Step A is 0.2.0.0, and Step B reserves 0.3.0.0/80000002h for the first
client-free build. Step A drops PCI\CC_0C05 and keeps supported I2C
matches. Retain other ABI and guest prerequisites. Section 6 replaces
the adopted Setup test. Winhid 0011 section 9 governs full-plan refusal.
Sections 4.2 and 4.3 replace the preboot clauses with admission
checks for startup and redetection. Commit after live verification.

On agreement this record amends record 0004 section 10 as follows.

- Decision 3. Use family Setup for legacy NT service install and removal,
  and WDM controller binding and withdrawal. The WDM INF remains the device
  description. Input installation belongs to winhid.
- Decision 4. Keep the family layout and four root files. Use section 2's
  mode-specific payloads and admit only provider-only NT rows.
- Decision 5. Use the legacy REG and REGINI files as typed service
  configuration references and older-package manual instructions.
  The new legacy NT package uses the installed Setup removal entry.

Record 0007 section 12 step 9 adopts these entries and payloads in
place of the manual legacy NT and INF-only WDM install and removal
clauses. Sections 6 and 7 here govern package and release evidence.

The 9x joint route depends on winhid 0011 section 9 and Appendix A.

| Family | Package and live evidence |
|---|---|
| 95, 98, Me | Use the first reduced build, 0.2.0.0 (MS 00000002h, LS 00000000h), as the comparison floor for PLAT.VXD in the selected tree. This build retains the interim I2C client. Read live version and flags from PLAT.VXD service 0 or protected-mode function 0. With PLATDRV.SYS resident, the control block reports the DOS word. See section 4.2 for file checks. |
| DOS and 1.x to 3.x real/standard | Verify package membership of loader, core and each selected module by manifest and hashes against each effective DEVICE line and its options. Use the INT 2Fh PL/AT signature and AL=00h control block in record 0006 section 4.1: version at offset 4, size at 6 and capability word at 16. The resident probe requires size 2048 and accepts 0122h with 8000001Fh, 8000003Fh or 8000007Fh, or client-free 0123h with 8000000Eh, 8000002Eh or 8000006Eh. Each accepted pair qualifies for the DOS live input check independently of the Setup build version. Require a manifest-matched PLATDRV.SYS and PLATCORE.BIN, with the core publishing the complete suffix and the loader reporting its capability bit. Require the verified boot and live route proof in section 4.1. For the 0123h early Windows routes, require the platform Setup handoff in the win1-3/ row below. |
| 3.x enhanced | Prefix-only PLAT.386 is 0.1.0.0 / 80000013h with input and interim I2C. Amended by record 0009: suffix-bearing PLAT.386 is 0.1.1.0 / 80000033h in the same ownership state. Check its LE version, V86 services and bus ABI separately from the DOS pairing. See sections 3 and 5.1. |
| NT | Record PE fixed file versions as provenance. Qualify provider-only legacy images by content, effective ImagePath, architecture, control set, filters, devnodes and live provider ABI, including checks for old plathidi and other owners. |

Amended by record 0009: apply the section 5.1 pre-write pairing check
in each family planner when the selected client requires the public
binding. Use the selected flat provider's own version and capability
row, including the distinct DOS word when the loader is resident.

Distinguish absent, present and unreadable evidence. File identity,
resident state and working input are separate checks.

## 2. Entries and package

Follow winhid record 0011 sections 3, 4, 5.1 and 6. Extract the complete
package. Each family root has a SETUP.EXE bound to its own media and OS
family. Installed removal uses a verified local copy and its recorded
target, and works with the distribution absent. Use Add/Remove Programs
where the shell provides it and document the direct removal command on every
family. Create no desktop shortcuts.

| Folder | Step A payload and entry |
|---|---|
| dos/ | DOS SETUP.EXE, PLATINST and PLATUNIN, PLATDRV.SYS and matching PLATCORE.BIN, plus applicable pci-4g. The 0122h pair retains its in-tree I2C HID client and engines. The 0123h pair has no in-tree I2C client. For I2C pointer input it requires the RDCHI2C.MOD module and RDCHDRV.SYS from winhid. Carry additional bus/provider .MOD files only if the candidate manifest names and qualifies them. Omit PLATMOU.DRV, PLATMO12.DRV and PLATWHL.EXE. The platform Setup slice must perform the 0123h Windows pointer handoff described in the win1-3/ row. |
| win1-3/ | Self-contained DOS entry and workers with the same DOS pair and any admitted provider modules for qualified real/standard routes. No Step A PLAT.386. Retain a working installed mouse route, including existing PLATMOU.DRV and PLATWHL.EXE where qualified with the 0122h pair, or perform a verified stock or OEM handback. With the 0123h pair, the platform Setup slice must replace the SYSTEM.INI mouse driver line with winhid's RDCMOU.DRV on Windows 3.x and replace the pointer driver linked into WIN100.BIN/WIN200.BIN with winhid's counterpart on Windows 1.x/2.x. The platform builds neither driver any more and PLATINST installs no pointer driver; an old PLATMOU.DRV or PLATMO12.DRV left by an earlier install receives no pointer motion with 0123h. Recognise the old files by the names and hashes in `src/host/9x/setup/retired-files.txt`. Hold ambiguous or unqualified routes. |
| 95-98-me/ | Win32 SETUP.EXE and DOS workers, paired PLAT.VXD and PLATDEV.INF, applicable bus and pci-4g payload. Omit PLATMOU.INF, PLATMOU.DRV, PLATMO12.DRV and PLATWHL.EXE. Optional 95/98 DOS startup uses the dos/ payload on the qualified main profile. |
| nt3-4/ | SETUP.EXE and admitted legacy i2c/plati2c.sys. Optional pci-reloc/platrel.sys follows its own boot gate. |
| nt-x86/ | SETUP.EXE and admitted WDM plati2c.sys with matching INF/catalog for XP x86. 2000, Server 2003, Vista and 7 x86 are held. |
| nt-x64/ | SETUP.EXE and native worker as needed, AMD64 plati2c.sys with matching INF/catalog for an admitted XP x64 row. Vista and 7 x64 are held. |

Keep lowercase family and applicable driver folders. The release root
contains readme.txt, SHA256.TXT, LICENSE and LICENSE-docs.md.

Retain applicable legacy SMBus bus capability without a competing pad
or a broad PCI class claim. Section 2.1 governs a separately selectable
host image. The combined development platnt.sys stays outside the release.

Continuation and removal use verified installed copies. Record full
paths and print the exact next invocation for pending work.

| Entry and OS | Operation and selection | Continuation, recovery and installed removal |
|---|---|---|
| Real DOS SETUP.EXE or PLATINST.EXE | Install or /UPGRADE. /MODE:DOS selects DOS alone and excludes /W. Use the proposed /BOOT:X: selector for the target boot drive. /W:dir /MODE:REAL selects a 1.x/2.x or 3.x real/standard tree. /W:dir /MODE:ENH identifies enhanced mode for discovery and refusal during Step A. | Resume the same worker with the same selectors and /RESUME. Use /VERIFY after a trial boot or OEM step, or /RECOVER from the documented recovery boot. Remove with installed PLATUNIN.EXE and the same selectors. |
| PLATUNIN.EXE in real DOS | Remove the recorded DOS or early Windows target using the same mode forms. | Use that same entry and selectors with /RESUME, /VERIFY or /RECOVER as applicable. |
| Running 95/98/Me Win32 SETUP.EXE or DOS-box PLATINST.EXE | Preview or stage for the running Windows tree. A DOS-box /W:dir must resolve to that tree. /UPGRADE or /UNINSTALL selects the operation. | In real DOS use the recorded local PLATINST.EXE /W:dir /RESUME for staged apply or /RECOVER for reversal, including uninstall. The Win32 entry requires Windows. Installed SETUP.EXE /UNINSTALL stages removal and is the Add/Remove command. Run installed SETUP.EXE /RESUME to continue the online fresh bind under the section 4.2 amendment, then /VERIFY after the authorized restart. |
| NT SETUP.EXE | Install, /UPGRADE or /UNINSTALL for the running installation and native architecture. | Installed SETUP.EXE /UNINSTALL is the direct and Add/Remove command. Use installed SETUP.EXE /RESUME or /RECOVER for the recorded target. Use /VERIFY for interactive verification. |
| All applicable entries | /I2C or /NOI2C, /SMBUS or /NOSMBUS, /PCIRELOC or /NOPCIRELOC, /DOS or /NODOS on eligible 95/98. Select standalone DOS and early Windows targets with /MODE and /W as above. | Omitted upgrade switches retain recorded choices. Explicit deselection uses the same guarded removal as the UI. |

Resolve aliases including short paths before online inventory. Refuse another
or unreadable Windows tree. Bind the real-DOS worker to the sole recorded
operation, generation, boot volume and installation. Refuse ambiguous records.
Keep workers, journal and backups locally with recovery independent of media.

Common switches are /LIST, /YES, /UNATTENDED, /NOPAUSE and /LOG <path>.
DOS /Y aliases /YES for one target. On install /NOWIN aliases /MODE:DOS.
Keep /O last for validated DEVICE options. Legacy 9x /NOPS2 has no effect.
/K applies only to real-DOS or early Windows removal with proven publication,
handback, dependencies and inert retained files. Reject /FORCE and /REBOOT.
Restart requires separate interactive consent or unattended caller action.

Prompt for interactive target selection. DOS scripts changing CONFIG.SYS
require /BOOT:X:. Early Windows requires /W and a mode. Continuation can
use the recorded drive. Reject invalid switches, /LIST with continuation and
multiple continuations before writes. Then dispatch /LIST ahead of /YES, /Y,
/UNATTENDED and /LOG. Preview takes no writer lock, opens no writable log,
starts no worker other than the read-only native planning child of the NT
x64 media launcher, and changes no state. The media launcher may start only the
same-package native SETUP.EXE bound to /LIST. That child refuses
decision tokens, APPLY and continuation, takes no writer lock, opens
no writable log and stages no record. The installed native SETUP.EXE
is both entry and worker. It displays its own plan and accepts the
decision in-process, with no handoff and no child on /LIST. Return 0
with pending phase, work and exact next command on stdout.

Unattended apply requires a determinate admitted plan and leaves manual
checks pending. At the section 4.2 outage warning, /UNATTENDED refuses
before writes with input-safety result 1 because it cannot confirm another
working pointer. An unexpected OS prompt triggers recovery. /NOPAUSE skips
the final wait. Return actual worker results in a waitable console,
including DOS ERRORLEVEL and 4 for staged handoff. Filter target, actions,
pending work and result in the log, separate from recovery records.

| Code | Result, following winhid section 3.2 |
|---|---|
| 0 | Done, already current or successful preview. |
| 1 | Cancelled, invalid syntax or prerequisite refusal before changes. |
| 2 | Apply or recovery failed part-way. Report residual work. |
| 3 | Done with restart required. |
| 4 | Work pending, including another owner's pending work, an offline action, verification or an accepted deferral. |
| 5 | A competing input owner blocked the plan before changes. |

Report each target and use this precedence for apply and retry. Partial failure
(2) wins, then pending work (4), then restart after successful changes (3).
With no changes or pending work prefer ownership refusal (5), then other
refusal (1), restart (3), then success (0). Use 1 for input-safety refusals
and 5 for a competing owner or incomplete owner stand-down.

### 2.1 Components and defaults

Default to I2C bus (controller, GPIO and ACPI) for a supported
controller with a device, and to SMBus host for a supported Intel i801
or AMD host. On a fresh plan default relocation on only for a proven
movable firmware assignment above 4 GB. Use original ACPI/PnP resources
or the mover's log or readback tied to the exact device, BAR and boot
profile. A live low BAR alone does not prove the firmware assignment.
Prove movability from a trusted size and alignment, supported move scope
and compatible free destination and bridge window, or verified same-route
move evidence with unchanged hardware, resources and ownership.

On legacy adoption infer choices from the effective installed profile:
DOS options, WIN4G entry and scope, or NT services and typed Parameters.
On repair retain recorded choices and reconcile them with effective
state. Keep an active owned mover and its required scope selected when
the route relies on its move. If dependency or movability is uncertain,
refuse a change that could withdraw a required move. Section 5.2
defines the two legacy NT scopes.

| Family | Read-only detection for offered components |
|---|---|
| DOS and Windows 1.x to 3.x | Read PCI IDs and assigned BARs/bridge windows for the selected boot profile and available ACPI device resources or qualified provider inventory that ties a device to a supported controller. Match SMBus by supported vendor/device IDs. The user explicitly selects DOS PLATDRV.SYS and each Windows tree and mode, following winhid Q80/Q97. Hold unqualified profiles. |
| 95, 98, Me | Read the running Configuration Manager devnodes, hardware IDs and assigned resources, and ACPI or qualified live provider inventory linking a device to its I2C controller. Match SMBus by supported IDs and check assigned PCI BARs/bridge windows for WIN4G eligibility. On qualified 95/98 main profiles the DOS driver is opt-in. Me manifests reject that offer. |
| NT 3.x/4.0 | Read supported PCI controller IDs and resources from qualified legacy inventory and link the device through ACPI or qualified provider readback. Use the same PCI inventory for supported SMBus IDs and evidence of movable assignments for platrel. |
| NT WDM x86/x64 | Read native SetupAPI devnodes, hardware IDs and resources and ACPI child resources or qualified provider inventory linking a device to its controller. Use supported PCI IDs for any admitted SMBus host. Verify assigned resources from PnP. The WDM manifest offers no relocation. |

For fresh choices, leave unchecked boxes with incomplete evidence and explain
the missing check. Detection issues no bus transactions or PCI register writes,
including BAR sizing. Explicit choices still need ownership/resource checks.

Omit the SMBus host in Step A until a selectable provider-only image is
proved, including on 9x. The old PLATDEV SMBus match and input-bearing
platsmb cannot supply it. Only winhid lists input drivers as components.
The retained interim client travels with the 9x I2C route.

Show the same component, startup and move plan interactively and unattended.
Confirm interactive writes. Guard uninstall and deselection identically for
ownership, shared objects, dependencies and restore.

## 3. Common transaction

PLAN binds target, media, rights, space, filesystem, boot mode, owners,
live references, originals and exact inverses. Every plan, recovery
handoff and admitted boot (including logon and reversal) requires a
working keyboard and pointer whose dependencies independently survive
the transition. On 9x verify any relied-on receiver live before apply
and after restart. Keep 3.x enhanced on its working package for Step A
until one-owner delivery is proven.

After preview, resolve pending work under one writer lock. Recheck each
effect and inverse. Save exact typed state or absence, owner, target and
backup references. Preserve first originals and separate pre-run state.
Flush staged bytes, backups and intent before writes. The DOS/9x journal
alternates between two independently writable selector slots. Each slot
stores a sequence, record identity and its own checksum, independent of
the record checksum. Reject a torn selector even if its record is valid.
Use the highest sequence with a valid selector checksum and a matching
versioned, length-checked record with a valid checksum. NT uses section 5's
format.

Flush and read back objects before recording progress. Inspect actual
effects after an unacknowledged write. Verify publication before an
admitted staged restart. Commit and read back the generation and selector
after live verification, then retire backups. Recover interrupted apply,
reversal or failed continuation to pre-run state. Preserve foreign
edits and evidence, with expected and observed owners for pending
inverses. Keep removal callable until each restore is accounted for.
Retry idempotently and prove persistence on each admitted filesystem.

## 4. DOS, early Windows and 9x

Build PLATINST.EXE and PLATUNIN.EXE from src/host/9x/setup/winsetup.c.
The frontend reads INI and Enum/class state. The recorded real-DOS
PLATINST worker applies and reverses owned staged 9x effects, including
uninstall. For planning and ownership checks import winhid's
src/vxd/installer/rdchup.c, rdchup.h and test/t_rdchup.c under a separate
src/host/9x/setup/imported/ directory. Apply section 5's pin, byte copy,
notices, NOTICE.md and refresh checks with the 9x and upstream fixtures.

### 4.1 DOS and Windows 1.x to 3.x

Select FAT boot drive, effective menu/includes and Windows tree. Inventory
inherited DEVICE lines and all consumers, including every bootable mode and
other installations. Change only owned lines and preserve unrelated options
and ordering, including RDCHDRV.SYS and RDCUDOS.SYS under winhid 0011 sections
5.2 and 10. Hold custom MS-DOS mode profiles pending discovery and restore.

For each retained DEVICE line, I2C selected removes every effective
/NOI2C, including inherited and /O tokens. I2C unselected emits /NOI2C.
The core's i2c.c suppresses the provider and, where present, the interim pointer client on that bit.
Match hostopt.c, including case, prefix, separators, colon suffix and
23-byte chunks. Verify the exact 95-byte loader tail and refuse a
truncation that changes policy. Apply this to optional 95/98 DOS profiles:
resident DOS option bits can also govern Windows (section 4.2).

Relocation off emits /NORELOC on owned lines. Relocation on omits it
and uses normal scope unless validated /ALL4G applies. Refuse inherited
or explicit /ALL4G with relocation off or /NORELOC with it on. Keep
unrelated text when /O is omitted. Replan /NOKBC and module changes and
show effective options, scope and retained movers. Refuse incompatible
no-move plans. Edit shared lines only with ownership and compatible
requirements across profiles. Unchanged lines must meet chosen policy.
Guard dependent clients and restore exact pre-run or first-original
option text, with live input and placement readback.

Stage matching loader/core and modules in a fresh versioned 8.3
directory with unchanged basenames. Resolve the adjacent core and /M:
as the loader does. Retain all referenced bytes. On FAT publish the
entire CONFIG.SYS with its menu/include edits. Verify and flush staged
files, old backup and rename intent before moving the live name to an
unused sibling and moving the verified new sibling to CONFIG.SYS.
Flush and verify each rename. Use the same sequence for the inverse.

Order all writes so every durable state in either direction boots one
of the following, with section 3 input and the local worker reachable.

- The complete old profile. **Amendment:** During publication or reversal
  of an AUTOEXEC guard, old CONFIG with the effective AUTOEXEC absent is
  allowed only if old CONFIG alone provides a working keyboard, a separate
  working pointer and access to the local worker. Refuse the plan before
  publication if any of these depends on AUTOEXEC.
- The new profile with the complete old profile retained as a verified
  menu choice (DOS 6+ [menu] or the supported FreeDOS equivalent) until
  qualified post-commit retirement, after which the committed profile
  may boot alone. Keep F5/F8 bypass where the edition provides it.
- No CONFIG.SYS, with default DOS input and recovery at the prompt.
  Where AUTOEXEC.BAT starts WIN, publish a verified guard before the
  first CONFIG.SYS rename. It skips WIN when CONFIG.SYS is absent and
  preserves the prior path and independent input startup. Keep it through
  reversal.

Check the actual boot file, including any FreeDOS FDCONFIG.SYS alternate,
bypass and all includes. Preserve mode settings and helpers needed by
both profiles, or refuse if a separate effect would break a safe state.
Hold DOS versions without a supported boot menu from Step A admission
until a floppy-backed safe state and its fixture are qualified. Section
4.3 adds the hold for 9x mixed startup profiles only.

Record durable publication and return 4 for trial. After /LIST dispatch,
require recorded live proof before new apply or backup retirement.
Missing or failed proof leaves reversal pending. Use /RECOVER under
the lock, reconcile exact identities including the missing canonical
name, and verify the restored live route before closing recovery.
After recorded live verification and commit, retire the old-profile
menu choice by publishing the complete committed CONFIG.SYS without the
temporary choice. Restore menu-less startup if Setup introduced the menu
solely for the trial. Keep the AUTOEXEC.BAT WIN guard through that
publication and its reversal. After verifying the resulting boot live,
publish AUTOEXEC.BAT with the prior WIN startup restored. Each removal
is a separate publication with staged bytes, a journaled exact inverse
and the same safe-state rule for every forward and inverse rename. Prove
the committed profile boots safely on its own and that any missing-file
state preserves input and worker access. Keep and document any temporary
choice or guard whose removal cannot be qualified.

Use the same rules for removal, including dependent winhid refusal.

The 0122h DOS Step A pair retains the in-tree I2C pointer (i2c, ptp and hidmouse).
It drops the built-in PS/2 pad, IRQ 12 queue and SMBus pad. Qualify 8042
injection or the standard-mode mailbox without /NOKBC, and winhid
takeover with ring consumption and zero platform 8042 accesses under
/NOKBC. Preserve winhid options and boot order. Test each menu choice
with and without handoff and on rollback. Retire injection after proven
Step B delivery. Preserve eligible input without a winhid owner and
verify the old loader/core and originals before changing references.
For 0123h I2C pointer input, qualify RDCHI2C.MOD with RDCHDRV.SYS and
use winhid's mouse driver in Windows real or standard mode.

For boot provenance, verify a subsequent cold boot on the recorded
volume, menu/include choice and DEVICE line. Match effective options
and the immutable loader/core pair to the manifest before and after
boot. Exclude an earlier effective loader even with the same resident
version and flags. Verify each module executable separately from the
live 8042, mailbox or ring consumer. Check the control block and exercise
the route and options, including /NOKBC ownership. Hold if boot,
executable or consumer proof does not tie to the selected profile.

Hold 1.x/2.x linked mouse pairs and OEM continuation until they pass.

For 3.x real/standard keep compatible stock, OEM or PLATMOU.DRV input
and any required wheel helper until replacement input is verified.
Adopt CONFIG.WNP, SYSTEM.WNP or WIN.WNP only with verified target and
ownership. Preserve later edits. Refuse effects or inverses on shared
mouse.drv, helpers or a DOS pair used by the retained enhanced mode or
a separate DOS profile.

### 4.2 9x input handback

Check the image and INF against the manifest online and offline, with
controller IDs and no PCI\CC_0C05. Win32 uses the file-version API. DOS
uses a bounded LE fixed-info reader checking extents, length and
signature. Both compare unsigned MS then LS and distinguish missing
from unreadable. Treat old or unreadable images as input-capable.
For DOS-box staging require live evidence from Win32 or a proven bridge.

Inventory the effective option sources on load and restart. PnP reads
Options from the first controller's software key, with empty or absent
values falling back to [PLATDRV] Options in SYSTEM.INI when available.
A static deferred start can parse cached INI options before registry
options. Apply the actual load path, including any reused resident DOS
control block and its already-set bits. Recheck options from every
source that can run. Apply section 4.1's I2C and relocation token policy
to owned registry and INI Options, with exact typed or text inverses
including absence. Refuse conflicting foreign or shared sources.
Resolve DOS relocation and WIN4G separately from VxD parsing.

WINMOUSE.DRV as mouse.drv and WINUSB.SYS or WINUSB.386/WINUSB.VXD
presence can force I2C and SMBus off. Refuse a plan promising a forced-off
provider, or one with unresolved coexistence evidence, before writes.

**Amendment to section 4.2 - Online fresh controller bind**

Allow online fresh bind if it replaces no in-use image and Setup needs
no direct hive, SYSTEM.INI or WININIT edit. Refuse admission without a
controller match or with a foreign owner or a published candidate that
could bind the target before Setup. Stage the verified pair and sources
in a private local directory outside Windows INF and driver search paths.
Return 4 with the installed Setup /RESUME command. Keep INF publication,
bindings and queues unchanged until the bind intent is durable.

On Windows 95, 98 SE and Me, Setup installs the driver itself when the
primary route qualifies.
Installed Setup /RESUME rechecks the exact unbound devnode, candidates
and queues, then flushes one bind intent with exact inverses. Once
S1 has durably saved the owed k=0 /RESUME handoff and returned
pending, the same Setup process uses the recorded primary route to call
the 16-bit Windows device installer in SETUPX before exiting. Use
DiInstallDevice and its companion operations, the code behind Have
Disk, for that devnode and the exact staged INF and install section.
The primary route uses no wizard or source browsing. It requires no
guard VxD or special source media.

Qualify the SETUPX call path separately on 95 RTM, 95 OSR2, 98 SE
and Me in the single 9x guest leg. On 98 first edition record the
probed outcome only. A supported primary route on that edition
requires explicit qualification. For an edition without a qualified
primary route, document the
manual Have Disk fallback using the recorded devnode and exact private
INF path. In Device Manager use Properties, Driver, Update Driver
(Change Driver on Windows 95), then Have Disk. The fallback carries the
same durable intent, result verification, startup safety and inverse
requirements. Include a wrong-folder Have Disk case in the guest leg.
Hold any fallback that cannot meet the safety or recovery requirements.

At Apply k=0, the S2 change callback prepares the private obligation
and returns SJ_PARTIAL. SJ_DEFERRED returns SJ_OWED with the sealed
installed Setup /RESUME and S1 saves SJ_HANDOFF before returning
pending. Before intent, persist and read back S2 evidence selecting
primary SETUPX or manual Have Disk for the exact target, generation,
recipe, devnode, source and owed command. At the same-process handoff
return and on the exact owed /RESUME, reselect and reconcile the same
durable cursor under writer exclusion and validate that route evidence.
Hold missing or conflicting evidence without calling SETUPX.

For the recorded primary route only, hold qualified source pins through
native reads and record the call outcome. A fresh reopen before the
durable handoff takes S1 reversal. After the save, reconcile before
entering S1's owed-command proof and readback path, which never calls
change. Inspect the devnode, files and queues if the call may have run.
Accept an exact installed result for verification without rerunning the
call. Retry the primary route only from a proved unbound baseline with
no outstanding native work. Use the guarded inverse when appropriate
or keep uncertain state pending.

For the recorded fallback, leave the command pending at the same-process
entry and release exclusion for manual action. On /RESUME, an unbound
devnode with no outstanding effects leaves k=0 and the same command
pending for manual action with zero SETUPX calls. Verify an installed
result through the same proof and readback path. The dispatch and
native adapter work is in S2. This route uses the existing S1, sealed
command and journal layouts. See setup-s2-design.md section 5 for the state table.

Hash-check the actual PLAT.VXD in SYSTEM and the installed INF against
the sealed expectations. Resolve the INF\OTHER name from the recorded
devnode's effective InfPath and compare it with the sealed name. Seal
the edition-qualified expectation for its companion PNF as either an
empty field for expected absence or an exact hash. A different
presence or hash is a mismatch. Editions without a qualified SETUPX
path use the Have Disk fallback and the same hash checks. Check the
devnode's effective Enum and class binding, install section, typed
DevLoader and Options against the sealed expected state. Check all
effective queued or intermediate copies and prove durability before
acknowledgment. For a mismatch report "Windows installed different files"
(DRAFT) and offer "Repair" (DRAFT) or "Rollback" (DRAFT) under the
recorded ownership and inverse guards. Keep the cursor pending until
the result is reconciled.

Allow only qualified PLAT.VXD copy or reuse, native INF and PNF
publication, the exact target binding and proved queue effects.
The controller-only INF omits WIN4G and all other driver and input
effects. WININIT stays unchanged. At activation and every cut, including
automatic detection and any admitted queue consumption, the reachable
boot must have the recorded unbound state or the exact candidate and
binding before use, with working section 3 input and a working bus when
bound. Prefer to defer activation and restart to Trial. Qualify any
earlier activation or restart separately and keep /RESUME owed until
verification succeeds. Hold a route with any unsafe intermediate boot
or unproved inverse. Cancelled or partial effects use guarded inverses
to the recorded unbound state, with a proved section 4.3 maintenance
path if needed. Keep intent and backups through /VERIFY after the
authorized Trial restart. Commit only verified binding, preserve shared
files and apply section 4.3 ownership and restart guards to withdrawal.

Migrate published PLATDEV.INF under the offline hold. Inventory actual
paths, matching rows, caches and all referencing instances. Keep the
published identity for retained I2C rows and verify their section,
Enum/class mapping, DevLoader and Options. Clear owned SMBus bindings
and withdraw every candidate offering retired PCI\CC_0C05.

Use native INF search rebuild. Offline, move retired INF copies out of the
search path or replace shared copies in place. Remove stale companion PNF
copies and move the complete DRVIDX.BIN/DRVDATA.BIN index pair out of the
search path on 98 and Me. Hold migration and withdrawal on 95 RTM and OSR2
until the applicable cache files and the same whole-cache rebuild are
documented and proved for each. Hold 98 and Me if rebuild fails proof.
Journal paths, exact bytes, attributes or absence, and typed bindings.
Reverse offline to saved INF, PNF and cache files and bindings, removing
only owned regenerated copies and guarding foreign changes. Verify
sources, invalidation and bindings before release, then read back rebuilt
search at next boot for retired and unrelated matches and working I2C.
On failure reverse offline. Apply this on final withdrawal after last
reference. Refuse unreconciled sharing. Keep the pre-upgrade binding for
rollback and a separate verified original or eligible unbound removal target.

While the receiver-only route is unavailable on the edition, allow a
fresh I2C bind or upgrade that would stop a served I2C pointer when the
user confirms another working pointer and keyboard that satisfy section
3. Refuse before writes and preserve the current input drivers if either
is unavailable. If service evidence is unreadable, require proof no
served pointer will stop.

Show the warning in plan output for a receiver transition with temporary
I2C outage or for a bind or upgrade that would stop a served I2C pointer
while the receiver route is unavailable. Require interactive confirmation
of independent input before writes, including with /YES or /Y. If
/UNATTENDED encounters the warning, show it and refuse before writes
with input-safety result 1. Report the prerequisite in /LIST without
changing state or the preview result.

Input-safety refusal (result 1), wording decided by the maintainers

> Setup cannot confirm that another working pointer and keyboard are
> available through restart and recovery. Keep your current input drivers.

Setup warning, wording decided by the maintainers

> This update can stop the affected I2C pointer, and your edition may not
> restore it. Confirm that another working pointer and keyboard are
> available through restart and recovery, and plan to keep using them.

Before retiring files, options or bindings, inventory winhid install records.
Keep any image, INF, DevLoader, startup entry or INI option needed for its
handback and retain rollback data. Follow rdchid-install.md and winhid 0011
section 9. Where required, uninstall winhid first, restart and check section 3
before planning the platform change. Reinstall eligible winhid components
after restart. Guard platform-first removal against handback and live
dependencies and test both orders.

Restore PS/2 only if live Enum Driver maps to the expected class and its
DevLoader matches PLAT.VXD case-insensitively. Restore the saved stock pair's
typed values and subtrees. Resolve an omitted Driver from an unambiguous saved
pair or verified live mapping. Reserve a fresh Mouse class if the saved one
is shared or reserved. Before merging, remove omitted binding values from
Enum and the private destination class and remove Enum LogConfig. Remap
Driver and recreate saved LogConfig only if present. Limit shared-class
cleanup to the target Enum mapping, preserving unrelated values and subkeys.
Refuse missing, ambiguous or self-referential originals or absent files.

Restore only owned SYSTEM.INI values. Require OldMouse, use the documented
Old386Mouse fallback (*vmouse, msmouse.vxd) for matching PLATMOU/*vmd, and
distinguish missing from empty OldMouseDesc. Remove only owned PLATWHL
tokens from WIN.INI load/run.

Clear every PLAT-owned SMBus binding to unbound for PnP redetection. Remove
its Enum Driver mapping and private class binding values, including
DevLoader. Preserve shared classes, foreign bindings and RDCHID. Setup never
binds RDCSMBD.INF. On uninstall restore verified release-independent
originals or prior absence. Without an original leave eligible SMBus unbound
and refuse PS/2 adoption. Keep legacy platform-owned state for upgrade
rollback only and restore the Step A pre-run state on failed uninstall.
Apply migration invalidation and rollback rules to every installed old
PLATDEV.INF or PLATMOU.INF candidate, by actual path, content and ownership.

### 4.3 Offline replacement and recovery

Apply staged upgrade, WIN4G, migration and removal with the recorded
real-DOS worker on the recorded volume and hive set. Admit these only
with a persistent independent maintenance boot on separate media with
the target writable as data. Block startup, explicit WIN and fallback
after media loss. BootGUI=0 alone is insufficient. Test a torn MSDOS.SYS
edit and hold release if used, including exact bytes and attributes.
Verify hive barriers and installed removal without distribution media.
Use the 95/98 startup menu or Restart in MS-DOS mode where appropriate
to reach real DOS. Me requires startup media. Section 4.2 governs
eligible online fresh binds independently.

For legacy removal verify the exact old PLATUNIN and target, winhid
dependencies and section 3. Follow plat9x.md for MS-DOS-mode import and
real-DOS cleanup on 95/98, or Device Manager handback and DOS-box cleanup
on Me. Startup media alone do not prove Me hive restore. Cut between
restore and cleanup and verify recovery after restart. Refuse a failed
legacy route before writes, independent of the clean-install gate.

For optional 95/98 DOS startup the hold must also block target CONFIG.SYS
reads. Publish the DOS pair, CONFIG.SYS and Windows changes together.
Resolve the DEVICE and WIN4G scopes and verify both boots before
commit. Refuse unproved profiles and reject /DOS on Me. Retain legacy
cleanup only for owned IOS.INI SafeList platdrv.sys and PLAT.PDR files,
including staged PLAT.~PD, with exact inverses. Hold affected migration
if cleanup cannot qualify.

Under the offline hold on all admitted 95/98/Me profiles, journal the
exact WIN4G.VXD and SYSTEM.INI [386Enh] device entries. Resolve inherited
paths and inventory ownership, active entries and WINUSB, WINDISK and
WINAUDIO dependencies. Selection requires one effective entry pointing
to a verified compatible image. Deselection removes the owned entry
and retires the owned file when unreferenced. Preserve foreign or shared
entries and files. Show any retained mover, refuse incompatible no-move
plans and hold ambiguous ownership or dependent removal. Restore the
exact prior file and entries or absence. Keep WIN4G out of the controller
INF.

Check WININIT.INI before staging and offline. Resolve 8.3 aliases, case,
paths, rename endpoints and NUL deletions against affected files, including
hives, INFs and pointer files. Refuse unresolved overlap, leave unrelated
entries intact and replace PLAT.VXD directly. Use the adjacent save and
incoming renames when an old image exists, or the incoming rename alone
for pre-run absence. Refuse layouts requiring a separate attribute
effect on any endpoint in either direction. An interruption after
recipe publication but before S1 intent permits exact owned orphan
cleanup only after clearing all durable references as specified in
setup-s2-adapters.md section 2. Before unlinking, durably publish the
sibling retirement record carrying exact ownership. Keep it through
verified durable removal of the empty generation directory, then unlink
the record and prove its durable absence before reusing the generation.
Exclude other boots, mounts and writers under the worker lock.
Reclaim a stale lock only with matching journal and proof the writer
stopped. Apply section 3 barriers.

Journal every hive key, name, type, bytes or prior absence and saved deleted
subtrees. For copy/import enumerate affected objects and observable partial
effects. For PS/2 and SMBus journal instance and class identity, Enum Driver
and DevLoader before, after and at intermediate effects. Recheck both
identities and expected effects at each write and inverse. Reconcile exact
before/after states and reverse known partial effects. Preserve newer owners
and hold conflicting restores pending.

Before VxD load or redetection verify publication or complete reversal
offline, with the exact boot target, image or absence, INF candidates,
bindings, queues and section 3 dependencies. A failed check keeps the hold.
With foreign
takeover keep the affected inverse pending and recover independently
unless the worker proves that exact target safe before boot, including
no retired candidate or queue and no startup change to image or owner.
Reject earlier, simulated or forbidden boot observations as proof.
Revalidate before release. Keep the worker, originals and pending
inverse. Record loaded image, effective owner and working input only as
postboot observations. Failed live checks require a fresh hold and
guarded recovery, including on interrupted uninstall.

## 5. NT bus-only Setup

NT Setup writes the versioned NT PLAN/APPLY journal of winhid record
0011 section 7.6.2, with two fixed sequence/checksum header slots and
a separately published committed generation. Use that format and state
contract for the imported implementation only; the platform has no
second NT journal or executor. S1 does not define or implement the NT
journal.

Every NT platform entry follows items 2 and 8 of winhid record 0011
section 7.6.6, including /LIST, an NT entry while its route is held,
which refuses before changes, and the shared-core route: the shared
machine lock Global\RDCNTSetup (RDCNTSetup where the Global namespace
does not exist), created with a DACL for SYSTEM and
Administrators only; an occupied or inaccessible lock returns
1/REASON_CONCURRENT; another owner's pending transaction returns
4/REASON_PENDING for every APPLY and continuation, with reciprocal
exclusion; each owner's own /RECOVER always reaches idle without action
by another owner, and a plan whose completion needs another owner's
transaction is refused before changes with 5/REASON_OWNER naming that
owner's removal first; the record locations are fixed at
HKLM\Software\RDC\Platform\Setup\<id> and
%SystemRoot%\RDCPLAT\Setup\<id>; and a provider id is 1 to 8
characters from the set stated in that record, with longer ids refused
with REASON_REQUEST.

For the NT import, pin the approved rdc-winhid commit in
src/host/nt/setup/winhid-setup.pin with repo identity, full commit,
upstream paths and byte hashes. Import setupcore.h, setupplan.c,
setupapply.c, test/fakesys.*, test/run.py, test/tapply.c and test/tplan.c,
plus the shared provider-route and concrete SCM, registry, file and
INF port adapter sources. Extend the pin with the exact upstream
paths and byte hashes for the adapter and provider-route sources
once WinHID names them. Copy the pinned files byte for byte with line
endings and notices under a separate imported directory. Verify pin,
source bytes and hash list independently. Run upstream and platform
adapter fixtures on refresh. Update pin, bytes and compatibility
checks together. Keep the platform manifests, platform translation
and read-only inventory adapters, provider check table and extra
platform fixtures outside the copy. Record origins in NOTICE.md.
Production selection of the shared core requires the WinHID S4 SCM
adapter, the S5/S6 concrete INF adapters and native qualification,
and the section 6 evidence.

### 5.1 Provider plan dependency and adapter boundary

Winhid 0011 section 7.6.6 provides the provider route of the shared NT
Setup core. Section 7.6 describes
a planner with winhid paths and shell/agent actions and an executor with
fixed effects, expected and intended states and inverses. The provider
contract permits only named section 5.2 effects from the manifest and
ownership record. Reject extra input, shell and agent effects and any effect
recovery cannot enumerate.

S1 fixes the first schema (SP_VERSION 3) and S2 extends it to
SP_VERSION 4 for the pairing check below. S3a maps the closed NT rule
table into the shared core's typed manifest, maps read-only inventory
including pairing evidence, PciReloc and client counts, and supplies
the provider check table. Platform NT Setup reuses the shared core's
concrete SCM, registry, file and INF port adapters for services
(including INF effects), typed Parameters, SetupAPI devnodes,
bindings and packages, and image files. Pass native architecture,
rights, filesystem, source and manifest identity, boot/control set,
typed inventory and originals. Adapter fixtures verify reads, writes,
barriers, guards and partial/deferred reconciliation through the
shared ports. Check target identity after restart and provider start,
query and release for the exact controller and its consumers.

Amended by record 0009: before writes, a winhid build requiring the
flat suffix must match the manifest identity, version and capability
of the provider it will use. For the first suffix-bearing versions,
require PLAT.VXD 0.2.1.0 / 80000032h (Step A) or 0.3.1.0 / 80000022h
(Step B), or PLAT.386 0.1.1.0 / 80000033h in enhanced mode with
input and interim I2C. DOS requires a manifest-matched loader and core
with the suffix bit in the resident capability word (8000003Fh or
8000007Fh for 0122h, 8000002Eh or 8000006Eh for client-free 0123h).
Verify reported capabilities against the manifest for a live provider
and verify the offline candidate by image identity, version and hashes
against its manifest. Later provider
rows must declare the required binding and match their own version,
capability and ownership state. Apply the parallel check to required
legacy NT logical acquisition via its IOCTL and to WDM native v1 via
the I2C child query for `PlatI2cInterfaceId` (record 0009 section 2.4).
Check the actual I2C provider even when the selected winhid input
package includes `RDCPS2.SYS`. Keep the existing ownership checks and
legacy native v1 pairings.

S2 extends the shared plan schema in src/common/setup/setupplan.h to
SP_VERSION 4 before the first family planner uses this pairing check.
S1 uses SP_VERSION 3. S3a uses the S2 schema for the NT planners.
Add the required I2C binding to SManifest with values for no pairing
required, flat native v1, flat suffix, legacy NT logical acquisition
and WDM native v1. Add flat_provider to SManifest and
SInventory and require_live_flat to SManifest. Use explicit absent
values for a raw image's file version and for a provider without a
capability word. The NT inventory records the verified offline image
and manifest in nt_i2c_candidate. It records the loaded provider in
nt_i2c_live and records nt_i2c_transport as absent, legacy logical
IOCTL or WDM native v1 child query.

Put the pairing rule in one shared pairing unit,
src/common/setup/pairing.c with pairing.h, exporting
sp_pairing_check(const SManifest *, const SInventory *). The flat
planners (DOS, Windows 1.x to 3.x, 9x) call it directly before any
write, and sp_validate calls it for NT rows. Each check matches
the manifest's admitted provider row to the inventory evidence.
For DOS use verified membership and hashes of both raw files in the
same manifest and check the resident capability word when required.
For PLAT.VXD and PLAT.386 use the image file version and capability
word. For NT install and upgrade, the shared core calls the provider
validate hook during PLAN before journal staging. The hook uses
sp_validate with an SP_VERSION 4 plan and checks nt_i2c_candidate.
After revalidation under the writer lock, the core calls the NT
start-check hook in place of sp_start to recheck the offline candidate
before dependent forward effects. The provider hooks are pure,
read-only checks on fresh inventory and the admitted manifest and
plan. The core calls guard immediately before each effect and inverse
and guard child before each registration child write and child
inverse. At post-boot Verify after deferred work, the Verify hook
checks nt_i2c_live and the matching nt_i2c_transport before releasing
the hold. Removal stays callable when the provider failed to start.
Removal and inverse paths run the applicable guards without candidate
or live pairing evidence. In
sp_validate require a version 4 plan and return SP_PREREQUISITE
for missing or mismatched required provider evidence. Fixtures in src/common/setup/test cover each family
input: the verified pairs, a missing suffix, a wrong version, a wrong
capability word, an absent or mismatched NT transport, a raw DOS pair
mismatch, and the existing native v1 pairs. S2 lands the unit and its
fixtures. Apply the same checks to
live and offline evidence as specified above and recheck the pairing
under the writer lock before any dependent effect.

In S2 extend the shared schema and family fixtures to accept the
verified pairs and existing native v1 pairs. Refuse a version 3 plan,
unknown binding values, missing evidence, wrong manifest identity,
prefix-only pairs for a suffix consumer, a matching version with a
missing suffix bit, a prefix-only version with a forged suffix bit and
DOS loader/core skew. Cover legacy NT and WDM in the shared schema
fixtures with correct, missing and swapped transports. In S3a
exercise those NT cases through the SCM and WDM adapters, including a
winhid package with `RDCPS2.SYS` and a missing or incompatible I2C provider.
Assert refusal precedes writes. Run full SCM/WDM planner, APPLY and
recovery fixtures before pinning. The platform implements no NT
executor of its own. Until the shared core's SCM and INF adapters
exist and pass those fixtures, the NT platform Setup route is held and
the held state is named in the candidate manifest and the release
record. Nothing replaces it.

Only the journaled platform registration effect owns the worker,
installed command and Add/Remove entry. Save guarded inverses for
each child. Keep removal callable without media through restart and
reversal. Retire registration after verified removal and any deferred
self-removal with recovery through cleanup. When verified removal
leaves an object held by passive sharing, retain the publisher's first
original, exact installed image, non-consuming cleanup claim and
callable removal entry in its committed generation. The claim never
counts as a consumer, yields pending work or blocks the other owner's
guarded replacement or withdrawal of its own membership. Verified
partial removal returns 0, names the retained object and prints the
exact later installed /UNINSTALL command. The remaining consumer's
verified removal prints that command. Once no consumer remains,
retire the object only if its exact installed image still matches.
On mismatch drop the claim and preserve the object as foreign. A
reinstall by the same owner adopts the claim and its first original.
Section 5.2 still requires verified withdrawal of dependent clients
before provider removal.

### 5.2 Family manifests and operations

- For nt3-4, copy only matching legacy SYS files, register services through
  SCM and apply typed values equivalent to PLATI2C.REG/INI and
  PLATREL.REG/INI. Include Type, Start, ErrorControl, ImagePath, Group,
  applicable Parameters except the relocation choice below. Register
  system-start plati2c in Base before Pointer Port and its I2C clients.
  If selected, register platrel as boot-start in Boot Bus Extender
  before SCSI miniport. Verify recovery with firmware resources.
  Refuse a failed preflight rather than globally reordering groups or tags.
- For nt-x86 and nt-x64, bind only admitted plati2c controller instances.
  Record matching IDs, INF section, package SYS/catalog and architecture,
  published INF, device identity, prior and installed owners, dependencies,
  exact settings and package reference scope. Use the existing PLATI2C.INF
  controller semantics and the version-specific documented SetupAPI routes
  in winhid 0011 section 7.6.3. Hold 2000 withdrawal until the legacy
  OEM INF/PNF and catalog cleanup and shared accounting qualify. Use native
  directories and registry view on x64. Check early NT imports and resolve
  later APIs only on admitted rows. Require matching OS/architecture,
  INF section, CatalogFile and a trusted signed catalog covering the
  package bytes. The current INF describes 2000, XP and XP x64 and lacks
  CatalogFile. Hold each row until package and Setup entry pass separately
  from driver load. The catalog provides integrity. On XP a non-WHQL
  catalog still prompts under Warn policy. Allow unattended apply only
  with effective Ignore policy. Require interactive apply under Warn.
  Refuse Block. Verify policy and trust before writes.
- At record 0009 slice K, extend the admitted WDM planner and
  package rows for the per-controller `PLATSMB\Transport` PDO
  and matching winhid INF binding. Verify their package identities,
  controller scope and client dependency before writes. Journal the
  child binding and shared package references for apply, withdrawal
  and recovery. Keep the mouse child and INF route through the
  applicable peer gate, with one active input route per controller.

Legacy relocation sets plati2c Parameters\PciReloc (REG_DWORD) to 1
when selected and 0 otherwise, saving the exact typed inverse. Enable
platrel with PciReloc=2 only when selected and proved. When deselected,
keep it absent or withdraw an owned installation via the boot-start
sequence. Show controller-local and boot-wide scope and preflight both.
Refuse conflicting movers or an unauthorized required move. WDM omits
PciReloc effects and inverses, including implicit INF writes, and uses
PnP resource readback.

Hold Server 2003 x86 and Vista/7 x86 and x64 pending separate native
entry, elevation, nonvirtualized writes, INF and catalog trust (including
x64 kernel signing), provider, prompt, withdrawal and recovery legs.

NT bus manifests never write ConnectMultiplePorts, i8042prt Start,
input filter order or Pointer Port service settings. Detect legacy and
WDM input owners, including winhid's `RDCPS2.SYS`, `RDCSMB.SYS` and
`RDCHIDI.SYS` and the old platps2, input-bearing platsmb and plathidi
services. Check service presence and state, filters, active or retained
PnP claims and dependencies.
Refuse installed platnt even if Start is disabled. Refuse any unresolved
input owner or incomplete stand-down with code 5 before writes. The
external input handback (winhid or documented manual recovery) owns the
old input service stand-down, deadline, interactive verification and
reversal, including failure to log on or start its continuation. Provider
Setup verifies completed handback by fresh service, filter, devnode and
dependency inventory. Apply section 3 and the handback guard to removal.
Preserve first originals and compatible parameters.

For I2C uninstall, deselection, loaded upgrade and inverses, count live,
restart-pending and retained clients, including compatible ones. Recheck under
exclusion before stop, disable, unbind, delete or replacement, including resume
and deferred work. Require verified client withdrawal and provider release.
For temporary replacement or reversal, a proven coordinated transition may
quiesce clients before provider loss, keep them inactive on disabled boots and
verify compatible restored boots. Section 3 input alone cannot clear this
guard. A new dependency leaves the work pending with recovery data intact.

Restore exact prior typed settings, service, files and PnP owner or absence.
Keep later edits and the prior WDM driver, published identity, INF, binaries,
catalog and references needed by the inverse. Only binding and private
settings belong to an instance. Treat plati2c service, Parameters, disk and
loaded images and published package as shared. With another reference,
reuse shared state only if unchanged, even by implicit INF writes. On
withdrawal or rollback restore instance effects only.

Recheck any shared mutation or inverse under exclusion, including on deferred
work. Count present, absent and pending instances, loaded or queued images
and retained or foreign consumers. Require ownership, exact saved state and no
other reference. Preserve shared state and leave blocked inverses pending.
Stage inverses before disablement and journal exact deferred identities. On
restart check queue consumption, loaded image, effective service and provider.
Keep the installed worker and record through verification.

For loaded legacy plati2c and platrel upgrade, retirement, older-image
restore and rollback, stage local image identities and guarded inverses.
Apply the client guard and check boot without platrel. Stop where supported,
disable intended references and restart. Verify unload, boot devices and
local recovery before service or image change, including queued replacement.
Resume without media. Restore guarded typed state and image, or re-enable
updated references only after publication. Verify effective set, loaded image
and provider or relocation behavior on the resulting boot.

Record boot volume, installation, Select values and each bootable set's
service and ImagePath, including Last Known Good. Recheck before shared or
deferred image effects or inverses. Disable alternate references with readback
or keep the exact older image available at their resolved paths. Refuse unsafe
references. Readback proves only the booted set. Prove normal and restored
boots and independent boot access to hives, files and journal as data if the
continuation cannot run. Resolve the target, set and deferred effects before
recovery writes.

## 6. Fixtures and proposed guest legs

Cut at both edges of every effect and partial result, including zero
progress, torn records, dropped flushes, partial namespace/hive and
queue effects and inverse failures. Reconstruct from durable state,
including effective boot/control set, and model boot gates, queues and
redetection in order. Cut every reachable recovery edge. Enumerate states
and bound progress once faults stop. Reject stuck or cycling recovery
with prerequisites met. Foreign conflicts stabilize without writes and
recover when cleared. Keep upstream NT tests and separate platform cases.

| Operation | Cut points in addition to all reads, writes and flush edges |
|---|---|
| Install | Lock, staging of each file and backup, durable intent and every selector, each CONFIG.SYS/INI or hive edit, file publish and namespace flush, each service/group or INF/PnP operation, restart queue or hold creation, worker and Add/Remove entry creation, verification, commit and backup retirement. |
| Upgrade | Above plus adoption of first originals, save of pre-run generation, hold and worker handoff, each VxD/INF swap, each Enum/class/DevLoader change, live-use or boot-deferred replacement, boot queue consumption and PnP redetection. |
| Uninstall | Entry retention, save of installed pre-run state, client check/stand-down checkpoint, each binding or previous absence restore, service disable/delete and offline file removal, restart/readback, record and removal entry retirement. |
| Recovery | Inspect ambiguous evidence, before and after each inverse (including DevLoader and partial queue consumption), restart with restored state, hold release, generation publication and interrupted cleanup. Cut the next run again at every recovery edge. |

| Invariant | Seeded mutation the fixture must catch |
|---|---|
| Preview and refused plans leave targets and records untouched. Preview starts no worker other than the read-only native planning child of the NT x64 media launcher, bound to /LIST. | Open a writable log or take a writer lock on /LIST, pass a decision token or dispatch APPLY or continuation to the child, start a pending verifier or reversal on /LIST, or start a child from installed native /LIST. |
| Detection is read-only, including PCI configuration. | Write all ones to a BAR to size it during detection. |
| First originals and absence survive upgrade and retry. | Overwrite the first backup with the installed image. |
| Backups and intent outlive every mutation. | Skip the intent barrier before changing a binding. |
| Recovery follows only a valid durable generation. | Select a newer torn header. |
| Foreign owners and unrelated state survive forward and inverse work. | Skip the immediately preceding Enum/DevLoader check after a foreign takeover. |
| Shared class keys, packages, services and images survive other instances' operations. | Clear a shared class, retire an INF or restore older plati2c service values or image with a retained sibling. |
| Every admitted boot has working input. Apply the 9x preboot checks for the selected route. | Release the 9x hold after the file copy alone or remove the only verified DOS input route. |
| Deferred work completes only with effective readback. | Treat queue admission as proof of the new NT boot service or of 9x redetection. |
| NT bus plans leave input settings untouched. | Add a ConnectMultiplePorts write to the platform manifest. |
| Failed uninstall is reversible, successful uninstall restores exact owned state. | Discard the journal before reversing a partially cleared binding. |
| Recovery reaches a stable result and repeat invocation is idempotent. | Reset durable recovery progress on each reboot so the same pending step repeats. |
| Two NT records on one machine exclude each other through one lock, and pending work of either owner blocks the other owner's APPLY and continuation but never its own recovery. | Run a second owner's APPLY while the lock is held, run it while the other owner is pending and not report 4/REASON_PENDING, leave a pending state that only the other owner's action can finish, create the lock without the SYSTEM and Administrators DACL, accept an id longer than 8 characters, or run /LIST, an NT entry while its route is held, which refuses before changes, or the shared-core route without the same lock and record locations. |

Run these cases on fresh, old-input, reduced, missing-original, shared and
foreign-owner fixtures as applicable.

- For each family test positive, absent and unreadable detection. Include
  a supported controller without a device, unsupported SMBus IDs and
  relocation without a movable assignment. Check that unproved choices
  stay unchecked and that interactive and unattended plans agree.
  Seed pre-relocated DOS, 9x and legacy NT BARs on adoption and repair.
  Check the box and preserved move scope, original-resource evidence and
  refusal to drop an uncertain dependency.
- Check aliases, wrong tree/volume, worker, generation and operation.
  Exercise /LIST during unverified and failed trials with silent and
  /LOG flags. Reject conflicting continuations, /FORCE and /REBOOT.
  Legacy 9x /NOPS2 has no effect. Accept /K only for safe real-DOS or
  early Windows removal with inert retained files and proven handback.
- Mix per-target results across families and retries to exercise every
  precedence edge in section 2, including preview priority. Assert 1
  on install and removal for stranding a sole pointer or keyboard.
  Assert 5 for a competing owner.
- Exercise fresh I2C bind and old-input upgrade with a served I2C
  pointer and an unavailable receiver. With independent pointer and
  keyboard, require the warning and explicit input confirmation before
  writes, including with /YES. Refuse before writes with result 1 when
  either device is missing, confirmation is declined, or /UNATTENDED
  reaches the warning. Check output, original input and unchanged
  targets and recovery records on refusal. With /LIST, show the
  prerequisite and warning, return 0 and leave state unchanged. Refuse
  unreadable service evidence unless no served pointer will stop.
- Adopt old PS/2 and SMBus, cut upgrade and uninstall, and distinguish
  pre-run restore from final original or eligible unbound redetection.
  Refuse PS/2 without a verified original.
- Present earlier resident DOS code with matching version/flags and
  correct disk bytes. Require a subsequent matching boot and separate
  module and consumer proof. On MS-DOS 6.22 and FreeDOS enumerate every
  durable publication and reversal state, including the AUTOEXEC WIN
  guard, menu/include choices, bypass and separate post-commit removals
  of the old-profile choice and guard. Assert section 4.1's three states,
  working input, reachable worker and recovery from each. Reject early
  commit or retirement.
- Run both 9x version readers on a missing image, a truncated resource,
  a readable old image and versions sharing MS with different LS.
  Assert identical classifications and full-version results. Refuse
  mismatched image/INF fixtures online and offline.
- Cut after each PS/2 and SMBus DevLoader edit and inverse. Fail clearing
  the first of two SMBus instances and preserve the second. Check omitted
  binding values and saved or absent LogConfig.
- Inject foreign takeover and incomplete or input-breaking preboot
  evidence. Preserve foreign effects and the affected pending inverse.
  Reject earlier or forbidden boot evidence even with working input.
  Separately, fully prove the foreign state under section 4.3 and admit
  startup and redetection after revalidation. Verify the foreign owner
  and working input live. Preserve the worker, originals and pending
  inverse.
- Run SMBus redetection per 0006 sections 4.4 and 7.1 and 0007 step 1c
  with VxD-only winhid, with and without retained RDCSMBD.INF, including
  unsaved winhid uninstall. Assert that platform Setup never invokes
  RDCSMBD.INF and that the SMBus instance remains unbound after winhid
  uninstall in both cases. Assert that neither RDCSMBD.INF nor the retired
  PLATDEV.INF match reclaims it. Check the 0.2.0.0 no-backup exception and
  the older backup rule. Verify PS/2 and foreign owner, published INF
  and DevLoader through redetection and both removal orders.
- Cut shared legacy PLATDEV migration and withdrawal at every INF/PNF
  and cache invalidation, rebuild and inverse and each instance change.
  Check exact I2C identity, section, Options, DevLoader, loaded image
  and bus. Check retired match rejection and unrelated INF searches
  after native rebuild, and exact restoration or held conflict on cut.
  Refuse where references or edition-specific rebuild are unproved.
- Seed each effective 9x option source with /NOI2C, alone and combined,
  and test each WINUSB or WINMOUSE coexistence trigger. Check plan-time
  refusal or owned token removal, exact restoration and live provider
  state. Include conflicting /NORELOC and /ALL4G, cached INI, empty
  registry Options and the resident DOS path.
- Seed WININIT.INI overlap, including a stale replacement and a stale
  deletion of PLAT.VXD or pointer files. Assert refusal before any
  live changes and preservation of unrelated entries and persisted
  queues. Exercise queue consumption on legitimate boots.
- At each restart and recovery cut check image, owner, mappings,
  consumers and section 3. Include bypass, media loss, alternate sets,
  rollback, hold release, unsafe candidates/bindings and fresh bind
  intent, cancellation and native install or fallback cuts before /VERIFY. Check that
  denied boots leave the worker and recovery reachable and durable
  state corresponds to pre-run, committed or admitted foreign state.
- DOS retained pair on each offered profile: check inherited /NOI2C,
  /O, hyphen prefix, comma delimiter, NOI2C:value and a token over 23
  bytes with NOI2C as its next chunk. Check the 95-byte tail, effective
  provider activity and pointer reports on selected, unselected and
  restored boots, including relocation-only. Refuse incompatible shared
  options and dependent deselection. Verify exact restored text.

Required guest legs for each offered route use the exact candidates
from section 7.

- DOS and Windows 3.1 real/standard: section 4.1 states and retained-pair
  fixtures, /NOKBC ring and winhid coexistence, native injection,
  standard-mode mailbox, dependent removal, real handback and mixed-mode
  conflicts. Measure BAR/window placements against firmware baseline on
  selected, unselected and restored boots, including /NORELOC, /ALL4G
  and conflicting inherited options. Gate any later 1.x/2.x OEM route
  on exact linked pair, originals, continuation and live pointer proof.
  For each tested guest profile, record admitted and refused counts for
  real sample AUTOEXEC.BAT files from the guest images using the startup
  admission rule.
- On MS-DOS, boot a MemMaker-form PLATDRV line with /L and /S before
  '=' and compare the resident option line against the sealed tail.
- From FreeDOS CONFIG.SYS, boot the same MemMaker-form line. Record
  whether FreeDOS loads it and which option line reaches the resident.
- Separately on 95 RTM, 95 OSR2, 98 SE and Me: section 4.2 online
  fresh bind without a hold, including missing controller, prior
  candidates, enumeration before /RESUME, per-edition qualification
  of the 16-bit SETUPX call path, native partial effects, cancellation,
  withdrawal and restart before /VERIFY. Record the 98 first edition
  probe outcome only pending explicit qualification. Exercise the manual Have Disk
  fallback at the same-process handoff and with the devnode still
  unbound on /RESUME. Require zero SETUPX calls from Setup at both
  entries, with k=0 pending for manual action and no Trial. Exercise
  Have Disk with the exact private INF and with a wrong folder. Check the
  /RESUME hashes and binding in both cases, including mismatch recovery.
  Cut each edge and verify no in-use replacement or direct hive,
  SYSTEM.INI or WININIT edit. Run offline migration/cache, SMBus, legacy and installed removal
  with image loaded and media absent, and IOS.INI/PLAT.PDR cases. Include
  hold acquisition, release and reversal cuts at each IO.SYS, WIN.COM
  and VMM32.VXD rename for the startup-name hold. Verify MSDOS.SYS
  stays byte-exact on that path. Test a torn MSDOS.SYS edit only if
  the hold edits it. Include bypass, reset, power return, media loss
  and independent recovery. Cite 0006 section 7.1 winhid
  bind, pad and release evidence for 95, 98 SE and Me.
- Windows-only and mixed 95/98 relocation: measure BARs/windows, WIN4G
  run state, effective [386Enh] entry and image, and the DOS mover on
  mixed profiles. Cover inherited, shared and owned withdrawal, conflict
  and both-direction cuts through CONFIG.SYS and Windows publication.
- Joint 9x receiver: each edition with both exact packages, clean and
  old input. On 0.2.0.0 test winhid full-plan refusal on install and retry
  for a served pad, served non-pad HID and unreadable required log with
  a started controller. For the Appendix A route test 0122h/80000012h,
  exact unchanged Options or absence, active RDCMOU.DRV and service 2
  relative/absolute motion, buttons and wheel. Admit a temporary outage
  with independent keyboard and pointer input. Assert that interactive
  output shows the warning and input prerequisite before confirmation.
  Assert that /UNATTENDED shows both and refuses with result 1 before
  writes. Check PS/2 handback, bus, inactive replacement client, both
  removal orders, first boot, retry and reversal.
- On each offered 9x edition with the receiver absent or held, exercise
  fresh bind and old-input upgrade that would stop a served I2C pointer.
  Show the warning, confirm independent keyboard and pointer input, and
  verify both through restart and recovery. Repeat without another
  working pointer, without an independent keyboard and with /UNATTENDED
  even when both work. Check the refusal text, result 1, absence of
  writes and continued operation of the original I2C pointer.
- Combined PS/2 or SMBus and interim I2C: run Appendix A's separate
  ownership and delivery cases on each proposed edition, including both
  removal orders and independent full-plan refusal.
- NT 3.51 or 4.0: legacy SCM and group order, NT 3.1 import floor, each
  distinct entry and startup path, exact typed restore, and separate
  platrel gate. Cut loaded upgrade, uninstall and older-image rollback
  with media absent at disable, restart, unload, replacement and enable.
  For both services boot distinct Last Known Good or alternate sets
  across transition, reversal, verification and retirement. Check sets,
  image retention, conflicts, boot resources and exact typed state.
  Seed differing PciReloc for both selections and verify no-move,
  controller-local and boot-wide placement and refusal/restoration.
- XP x86 and native XP x64: controller bind, catalog trust, Warn prompt
  and interactive continuation, Ignore unattended, Block refusal, prior
  driver or unbound restore and installed removal without media. Cover
  separate 2000 withdrawal and the distinct held rows in section 5.2.
- Legacy NT and affected WDM handback: timed success, timeout, no logon,
  continuation failure and reversal cut. Check disabled-but-installed
  platnt and incomplete handback refusals, fresh verification and
  independent recovery failure. On both NT lines seed retained clients
  and inject at stop, disable, unbind, delete, replacement and inverse.
  Cover retry after release and coordinated disabled and restored boots
  with a retained client, including denial of a new client.
- Each WDM row: two controllers sharing plati2c, including a retained,
  pending or foreign consumer and incompatible shared state. Cut
  install, upgrade, withdrawal and rollback. Verify sibling binding,
  provider, shared typed state including conflicting PciReloc, exact
  images and PnP resources.
- The shared NT core through the platform's inputs: cut worker and
  Add/Remove creation and removal,
  restart without media and verify registration and callable removal.
  Reject valid-looking input writes or unapproved effects in apply
  and recovery.

## 7. Slices and records

Start after agreement, with failing fixtures. Keep current paths until
record 0007 moves them. VxD delivery changes need their own design.

| Slice | Files and gate |
|---|---|
| S1 | Shared commands and results, DOS/9x journal and platform provider plan schema in src/common/setup/, with fixtures. Independent of the NT pin and journal. |
| S2 | Land SP_VERSION 4 and the shared pairing fixtures in section 5.1 before wiring the check into the DOS, early Windows and 9x planners. Deliver Setup in src/host/9x/setup/, helpers, tests, build entries and package INFs. Base this work on the interim paired preflight and mouse warning. Qualify input routes, boot publication, offline handback and removal recovery. |
| S3a | Translate the closed SP_VERSION 4 rules to core manifests, map read-only inventory and implement the provider check table in section 5.1. Use the shared core's concrete SCM, registry, file and INF port adapters and run the NT pairing and provider-route fixtures through those ports. |
| S3b | Run end-to-end fixtures against the upstream candidate before selecting the production pin and importing with origin evidence. Complete NT build wiring and INF/catalog packaging after qualification. Until the shared core's SCM and INF adapters exist, hold the NT platform Setup route; the platform writes no executor of its own. |
| S4 | Build and hash fixed candidates outside free/. Check manifests, versions, flags, pairing, allowed payload, catalog trust, commands and guides. Prepare the four root files and the S4 user pages below. |
| S5 | Run section 6 against the exact S4 bytes. Record effective results and holds in docs/testing/ and affected host/driver READMEs. Rebuild and requalify affected candidates after a byte change. |
| S6 | Stage only the S5-qualified bytes into free/, and verify their paths and hashes against the release manifest. |

For Step A with winhid release 1, freeze baseline and traces before
reduction (0007 step 1a). Before dependent Step A/B builds verify
applicable step 1b bindings, pinned client and step 1c retained baseline.
Run step 1c live handovers on candidate bytes before admission or
retirement. S1, S2, S3a and preliminary S4 may proceed before live proof
and the layout move.

On agreement apply this Setup wiring to the record 0007 section 3 move.

| Item | After the move |
|---|---|
| Evolved DOS, early Windows and 9x entry and platform helpers | src/vxd/host/setup/winsetup.c, src/vxd/host/setup/setupini.h and src/vxd/host/setup/winfix.h. Put new family Setup files and manifests beside winsetup.c. |
| Legacy input-only helpers | mouseini.h, ps2pre.h and ps2import.h go to rdc-winhid with their input-only tests. The platform keeps its guarded handback implementation and tests. |
| Shared and NT Setup | Keep shared sources and fixtures in src/common/setup/ and NT sources and fixtures in src/host/nt/setup/. |
| Build and media | Update src/vxd/host/build-win.cmd for the entry, workers and helper includes, src/vxd/host/build.cmd for the paired DOS and VxD outputs, and packaging for src/vxd/host/inf/PLATDEV.INF and the moved build outputs in the same change. |
| Tests | Move new family Setup fixtures to src/vxd/host/test/ with the surviving winfix.c, thavedisk.c and Enum/class fixtures. Update src/vxd/host/test/test.cmd and run.cmd, fixture paths and helper includes with the builds. Run the moved entry, worker and package checks together. |

Step A requires DOS, 3.x real/standard, legacy NT and XP x86/x64.
Its legacy NT and XP rows wait for the shared core's WinHID S4 SCM and
S5/S6 INF adapters and their section 6 evidence (section 5).
Promote each 9x route on its own section 6 evidence. Online fresh bind
can pass independently of the offline and removal gates. Each offline
route needs its hold and installed-removal proof. Gate legacy fallback
and joint receiver separately. Where the receiver route is unavailable,
promote a fresh bind or upgrade that would stop a served I2C pointer
only with section 6 proof of admission after the warning and explicit
confirmation of independent input, and of refusal before writes with
result 1 when input is unconfirmed or /UNATTENDED reaches the warning.
A candidate advertising a held route fails promotion. For Release 2
follow 0007 section 12 and the roadmap, with section 1's step 9
amendments.

S4 prepares install/removal pages for all six families under
docs/using/, indexed there and linked from applicable driver pages. Include
order, payloads, commands, codes, log and recovery paths, input, restart,
owner checks and removal order. Record invariants, cuts and mutations in
docs/testing/, and guest results and limits there and in affected READMEs.

S4 family page text

> On Windows 95, 98 or Me, check the 95-98-me family guide
> (docs/using/plat9x.md) for supported editions and commands. For an I2C
> touch pad or touch screen, complete the platform Step A update and
> restart before using the supported winhid receiver procedure. Arrange
> independent keyboard and pointer input before starting.
>
> On DOS, use the DOS guide to select a working pointer route. Keep the
> working Windows 3.x enhanced-mode installation. On NT, a winhid I2C
> client needs the matching controller provider and verified stand-down
> of the former input owner. Use the separately admitted winhid-only
> configurations for supported PS/2, SMBus or USB input. Follow winhid's
> takeover checks and OS-specific USB instructions.

S4 text for the 95-98-me family page, wording decided by the maintainers

> Run Setup interactively if the change would stop your I2C pointer.
> At the outage warning, confirm that another working pointer and
> keyboard are available through restart and recovery. If either is
> unavailable, keep your current input drivers. If your edition has no
> supported receiver, plan to keep using the other pointer after restart.
> /UNATTENDED stops at the warning with result 1.

### 7.1 Maintainers' decision

The maintainers chose option (b) for an I2C bind or upgrade that would
stop a served I2C pointer while the receiver-only route is unavailable.
Section 4.2 allows the change after the outage warning and interactive
confirmation of another working pointer and keyboard that satisfy
section 3.

## Appendix A. Request to rdc-winhid

Please qualify a receiver-only install for the 95 RTM, 95 OSR2, 98 first
edition, 98 SE and Me family frontends in running Windows. Proposed
commands are SETUP.EXE /RECEIVER and installed SETUP.EXE /UNINSTALL
/RECEIVER, with /LIST and /UNATTENDED using the same selection rules.
Please confirm the exact interactive and scripted invocations, eligible
frontends and prerequisites. Install RDCHID.VXD and select RDCMOU.DRV
while leaving the platform interim client as I2C owner and the winhid
replacement client inactive and platform Options unchanged on install
and retry. Keep the existing full-takeover refusal and VxD-only behavior.

Please specify the saved original mouse values, files and startup
entries or their absence, binding guards and which backups must remain
through verification. Define installed removal with source media absent,
restoration of the eligible prior mouse route, and refusal while the
platform or another consumer depends on the receiver. Cover clean
install, old-input handback, restart and verification through resumed
I2C input using both exact release packages (section 6).

REQUEST: Define a separate combined plan for winhid PS/2 or SMBus
alongside the interim I2C receiver. Specify ownership, saved state,
dependencies and guarded install, retry and removal transitions for
both routes. Keep the full-plan refusal and VxD-only behavior. The
combined route stays held until the section 6 gate passes.

The NT provider route is built in the shared NT Setup core (winhid
record 0011 section 7.6.6). Platform Setup supplies its provider
manifest, read-only inventory and provider check table, and reuses the
core's PLAN, APPLY, recovery, SCM, registry, file and INF port adapters.
The platform writes no executor of its own. Winhid keeps the contract
that provider PLAN, APPLY and recovery exclude input settings, input
bindings and unrelated shell or agent actions, that a separately owned
platform registration effect is limited to the local worker copy,
installed removal command and its Add/Remove entry with the guards in
section 5.1, and that per-instance mutations, inverses and effect limits
cover legacy SCM and WDM PnP fixtures for shared packages, interruption
and effective post-restart readback.
