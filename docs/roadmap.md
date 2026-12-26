# Roadmap

The work of this repository, in releases and phases, each task with its
state. A task follows the design record named beside it and is ticked when
its tests have run and are recorded ([testing/](testing/README.md)).

Scope (maintainers' decision): the SD card readers are not platform drivers
of this repository; they live in rdc-mmcwin. Their tasks below keep their
numbers and are marked `[-]`, superseded and moved to rdc-mmcwin; the
records and readings stay as history.

## Release 1

Release 1 covers the drivers and systems in the README's "Systems"
table. Follow [record 0004](design/0004-split-by-function.md#10-decided-by-the-maintainers)
for the per-OS and per-driver release layout. Add completed, guest-read
function images to `free/` and `SHA256.TXT`.

### Phase 1: the import from WINUSB 1.4

- [x] 1.1 The drivers that do not drive USB arrive from WINUSB 1.4 as
  source, byte for byte but for line endings, each in its folder with a
  `README.md` ([NOTICE.md](../NOTICE.md)).
- [x] 1.2 `win4g` builds; its image is byte for byte WINUSB 1.4's
  `WIN4G.VXD`, in `free/pci/win4g/w95-me/`.
- [x] 1.3 Design records 0001, 0002 and 0003 agreed.

### Phase 2: the DOS, Windows 1.x to 3.x and 95/98/ME host (record 0001)

In the order of record 0001, section 10:

- [x] 2.1 Arrival commits, one per group, byte for byte, with `NOTICE.md` and
  a README listing each file's origin.
- [x] 2.2 Reduction commits per file; the `PKG_PLAT` define; constants and
  names.
- [x] 2.3 New files: `usb.h`, `hidmouse.c`, `hostopt.c`; the `ps2_release`
  adaptation.
- [x] 2.4 `build.cmd` and the link check: `PLATCORE.BIN` and `PLATDRV.SYS`,
  then `PLAT.386`, `PLAT.VXD`, `PLATMOU.DRV`, `PLATMO12.DRV`, `PLATWHL.EXE`,
  the installer. The three pointer drivers have since moved to winhid
  (`RDCMOU.DRV`, `RDCMO12.DRV`, `RDCWHL.EXE`).
- [x] 2.5 Test staging, header contract, unit tests.
- [x] Build the Windows 3.0 and 3.1 presence probes (record 0006, section 3).
- [ ] 2.6 Guest runs; README status; `free/` images. Record 0001 section 10
  put record 0003's storage shim and `PLAT.PDR` before them; the card readers
  moved to rdc-mmcwin, so Phase 3 no longer comes first.

### Phase 3: the card readers on the DOS and 9x line (record 0003)

Superseded: the SD card readers moved to rdc-mmcwin. The tasks keep their
numbers; none is open here.

In the order of record 0003, section 7:

- [-] 3.1 `ntshim/winusbnt.h` and `ntshim.c`; the three files compiled
  unchanged; header contract.
- [-] 3.2 `blkvirt.c` and its host test with the RAM card model.
- [-] 3.3 Probe and poll glue in `corent.c`; `blk_poll_hook`; DOS letters.
- [-] 3.4 Windows reader binding. Implement the `PLAT.386` handover with
  SMARTDRV cache handling. Add `pnpsd.c`, `PLATDSK.INF` and `PLAT.PDR` support
  on 95, 98 and ME, including IOS child teardown and request quiescing.
  Gate the bindings on IOS MEDIA CHECK and MEDIA CHECK RESET reporting
  media change or not-ready for a present, pending card. Preserve IOS
  NO DEVICE for I/O that finds the card missing or pending.
  Register reader devnodes without Disable/Remove and reject their
  `CONFIG_TEST` stop/remove until live removal is safe. Restore the
  SDHCI and Realtek INF bindings when those paths are ready.
- [-] 3.5 Dispatch the 9x poll outside the VMM critical section.
  IOS reader lifecycle exclusion is part of 3.4.
- [-] 3.6 Guest runs; the READMEs of `sdhcint`, `rtsxpcint` and
  `storage/sdcard` name the 9x line.

### Phase 4: the Windows NT host, platnt.sys (record 0002)

In the order of record 0002, section 9:

- [x] 4.1 The staging-tree script and header-contract check; the modules'
  host tests build.
- [x] 4.2 Arrival commits, then reductions: `ntos.c` (with the x64
  adaptation), the headers, `ntmain.c`, `platutil.c` and `platscan.c`.
  The host suite compiles the provider sources as kernel C with the image
  build flags.
- [-] 4.3 `ntscsi.c`, `blkvirt.c` with its host tests: the card readers on NT
  3.1 to 4.0. Superseded, moved to rdc-mmcwin. The sub-tasks below are kept
  as history; the readings are in the issue and test records.
  - [x] Fixed placeholder layout, per-window media-change fence and write
    gate, with host checks for fixed-disk retries, same-card restores,
    and poll-driven recovery of an unidentified card.
  - [x] Preserve the CLASS2 pending completion contract and read
    MaxPartitions from the NT registry, with host regression coverage.
  - [-] Retail [placeholder guest checks](issues/01-nt-host-guest-checks.md#legacy-sd-placeholder).
- [x] 4.4 WDM function images and per-driver INFs for 2000, XP and XP x64.
  Install with Update Driver / Have Disk and remove in Device Manager.
  - [x] Common WDM lifecycle and DesignWare controller images and INF
    for x86 and amd64. Retail guest checks are pending.
  - [x] WDM I2C AML ownership, GPIO claims and transfer revocation checks.
  - [-] platsd x86 and amd64 images and INF for PCI SD readers (moved to
    rdc-mmcwin). One stock
    disk-class child per initialized socket. Retail guest checks are pending.
- [ ] 4.5 Guest runs (record 0002, section 8); README status; `free/` images.
- [x] NT host merge-gate fixes and host regressions ([test record](testing/nt-host-tests.md));
  remaining guest readings are in [the issue record](issues/01-nt-host-guest-checks.md).
- [x] Follow-up host checks for SMBus wake and ownership, guarded AML
  discovery, SD media change, and claimed-slot SCSI pass-through
  ([test record](testing/nt-host-tests.md)).
- [x] Host checks for claim drain and MDL mapping, nested AML policy,
  I2C wake recovery and SD initialization ordering
  ([test record](testing/nt-host-tests.md)).
- [x] Guarded owned-controller AML and reset-before-presence setup, unowned
  PCI BAR inventory across scans, and symmetric SCSI medium removal authorization
  ([test record](testing/nt-host-tests.md)).
- [x] Validate AML query and power permissions, GPIO mapping bounds and cleanup,
  PCI BAR inventory refresh, and cleanup after a prepared HID fails presence
  ([test record](testing/nt-host-tests.md)).
- [x] Poll I2C HID presence after reset and preserve discovery when AML uses
  an unsupported address space ([test record](testing/nt-host-tests.md)).

### NT function images (record 0004)

- [x] 9.1 Common NT image structure and image build list.
- [x] 9.2 Separate `plati2c.sys` with the I2C bus interface, GPIO claims,
  host and import checks, and REG and INI installation files.
- [x] NT input moved to rdc-winhid (record 0018, slice P-NT).
  `platnt.sys` remains a legacy I2C development provider.
- [x] Preserve NT DesignWare register access width and check the legacy transfer disassembly.
- [x] 9.3 Separate `platsd.sys` (moved to rdc-mmcwin) and opt-in `platrel.sys` boot images, with
  storage lifecycle checks, link maps, NT import checks and install files.
- [x] I2C follow-up: hidden P2SB claims and the controller boot-wait default.
- [x] 9.4 Record the NT install and release decisions and provide the
  [manual NT 3.1 to 4.0 install and removal files](using/nt3-4-install.md).
- [ ] 7 Guest install and removal checks for the NT providers.
- [-] Keep SD request service active through shutdown, set the SD miniport
  tag, document retail boot order limits, and test local PCI relocation.
  Superseded, moved to rdc-mmcwin.
- [ ] Guest service group order and global PCI relocation order relative to
  its consumers. The SD parts of this task (disk numbering, disk class
  binding, mounted-volume shutdown and media swaps) moved to rdc-mmcwin.

### Stage 0 of the input split (record 0006)

The order follows [record 0006, section 9](design/0006-input-split-prerequisites.md#9-order-of-work-and-tests).

- [x] Package header, capability marker and control block flags.
- [x] I2C bus layer and host tests.
- [x] PLAT VxD service table, late-arrival callback and 3.x query
  with lifecycle tests.
- [x] Windows 3.x presence probe artifacts and host build check.
- [x] Add the V86 bus-table API and nested V86 presence probe (record 0006, sections 3 and 9).
- [ ] Windows 3.0 and 3.1 guest readings for the presence probes.
- [x] DOS `.MOD` loader and event ring with host tests.
- [ ] DOS and Windows guest checks for module loading and the event ring.
- [x] Historical Windows 98 SE and Me devnode probe and release exclusion
  check. The direct winhid VxD route superseded its guest readings
  (record 0006 section 6).

## Release 2

Scope (maintainers' decision): release 2 follows rdc-winhid. Until the
input code is removed, the input copy in this
repository gets only critical fixes; new touch pad work goes to rdc-winhid.

- [ ] Deliver and verify the public bindings in [record 0007, section 12](design/0007-common-core.md#12-order-of-work).
  - [x] Add private flat target Evaluate, Poll, State and Attached ([record 0009, slice H](design/0009-public-bindings.md#3-provider-work-and-buildable-slices)).
  - [x] Add private flat target GPIO with checked grants ([record 0009, slice G](design/0009-public-bindings.md#3-provider-work-and-buildable-slices)).
  Stage `include/plat_types.h` and the canonical ABI headers with the first
  binding that needs them and keep compatibility include paths.
  Supply `include/plat_smb_bus.h` with PCI configuration and claim-checked SMBus
  window access before rdc-winhid task 8.33 (S3). Supply `include/plat_i2c_bus.h`,
  its NT alias, the separate logical table and the size-advertised DOS/9x
  I2C_IF suffix with Version 1 before task 8.34 (S4). Verify each binding with
  the pinned rdc-winhid client. Agree SMBus claim hand-back and retention
  under record 0007 section 8.3 before using the pin. Carry the native I2C
  -2 and post-issue revocation assertions from section 10.5 in the pin
  manifest. Update the platform pin, manifest and build path resolution
  together before dependent builds.
  - [x] Publish the I2C headers and compatibility paths
    ([record 0009](design/0009-public-bindings.md), slice C).
  - [x] Implement and test the shared I2C result mapping helper
    ([record 0009](design/0009-public-bindings.md), slice D).
  - [x] Implement and exercise private flat target inventory, Open, Close and
    lifetime ([record 0009](design/0009-public-bindings.md), slice E).
  - [ ] Publish the flat ACPI identity query for PLAT.VXD, PLAT.386 and the
    DOS core ([record 0009](design/0009-public-bindings.md), section 2.7, slice L).
  - [x] Implement and exercise limited legacy NT logical acquisition and
    inventory ([record 0009](design/0009-public-bindings.md), section 2.3).
  - [x] Implement the NT 3.1 to 4.0 ACPI identity query in platnt.sys and
    legacy plati2c.sys ([record 0009 section 2.8](design/0009-public-bindings.md)).
  - [ ] Deliver the NT ACPI identity query with slice J in the same release.
- [x] DRAFT DOS Step A implementation. Remove the DOS pad and IRQ 12 queue
  code. Route the in-tree I2C pointer through the event ring under /NOKBC
  with zero platform 8042 accesses in the host check. Keep the legacy
  injection path through Step B (record 0007 section 8.4).
- [ ] DRAFT DOS Step A guest gate. Verify winhid's PS/2 takeover, ring
  delivery, coexistence and rollback (record 0007 section 12 step 1c).
- [ ] Remove `src/input` and the input VxD pieces (the input parts of
  PLAT.VXD and PLATMOU) from this repository.
  Stage the interim 9x path under record 0006 after rdc-winhid task 3.2.
  PLAT.VXD carries an LE RT_VERSION resource. VxDs with INPUT set use
  file versions below 0.2.0.0. The legacy 9x input build uses 0.1.0.0.
  The independent DOS word for the baseline and DOS Step A is 8000001Fh.
  Apply record 0006 section 4.1 when the DOS in-tree I2C client is retired.
  At 9x Step A, clear PLAT-owned SMBus bindings for redetection, remove
  the PCI\CC_0C05 row from PLATDEV.INF and ship PLAT.VXD 0.2.0.0 /
  80000012h.
  - [x] 9x Step B host change removes the in-tree I2C HID client and
    input delivery from the PLAT.VXD 0.3.x build. The bus inventory still
    exposes fallback ACK evidence to external clients.
  - [ ] Ship the 9x Step B image and record both releases in the release notes.
  PLATUNIN restores PS/2 instances still using PLAT.VXD.
  At Step B verify replacement clients on the retained DOS .MOD service,
  PLAT.386 V86 API and PLAT.VXD service before shipping the client-free
  DOS, enhanced-mode and 9x packages. Verify replacement clients on the
  retained legacy NT/WDM query routes before retiring their old input
  packages. Apply the live gates in record 0007 before removing each
  in-tree client. At 9x Step A, verify the in-image RDCHID binding,
  working SMBus input, required PS/2 peer handover and teardown.
  Require the separate SMBus transfer table only on targets or later
  builds that retain a distinct SMBus provider.
  Gate PS/2 handback, SMBus clear and offline replacement on the Windows
  95 RTM, 95 OSR2, 98 first edition, 98 SE and Me legs in record 0008.
  Test service 2 delivery, receiver outage and recovery, and verify no
  VxD load or redetection during held work.
  - [ ] Before marking 9x Step A complete, pass the interrupted upgrade,
    in-use image, rollback and retry checks in record 0006 sections 7.1
    and 9.
  - [x] Reserve fresh offline PS/2 import scratch files and keep the
    restored loader identity through live cleanup retries.
  - [x] PLATMOU guard. Superseded: `PLATMOU.DRV` and its source
    `winmouse.asm` are retired from this repository; winhid's `RDCMOU.DRV`
    replaces them over `RDCHDRV.SYS`.
  - [ ] DRAFT maintainer question. If port 92h cannot enable A20 under
    /NOKBC, which XMS managers and configurations can enable it without
    accessing the 8042?
- [x] P2 makes PLAT.386 0.3.x client-free and publishes API version
  0123h. The enhanced-mode host retains its I2C bus services and DOS
  handover. See [the host tests](testing/p2-host.md).
- [ ] Qualify enhanced-mode input with RDCHID.386 and RDCMOU.DRV in a
  guest, including the handover back to DOS. Platform Setup admission
  for enhanced mode follows separately.
- [ ] Common core ([record 0007](design/0007-common-core.md)), after the input removal: move the
  layout to `src/core`, `src/dos`, `src/vxd`, `src/nt` and `include`, with
  byte-identical imports and independently reviewable path edits. Then merge ACPI and AML, I2C controller and GPIO, SMBus host, and PCI in that order. Normalised traces are identical for the compatibility profile, deltas only in their own commits. Gate live use on authority, safety, production ABI and resource budgets as specified in record 0007.
- [ ] Release layout: ship the per-OS folders of
  [record 0004, section 10](design/0004-split-by-function.md#10-decided-by-the-maintainers)
  (`dos/`, `win1-3/`, `95-98-me/`, `nt3-4/`, `nt-x86/`, `nt-x64/`, lowercase
  per-driver subfolders, root `readme.txt`, `SHA256.TXT`, `LICENSE` and
  `LICENSE-docs.md`).
  On agreement apply record 0008's amendments to records 0004 and 0007.
  Use family SETUP.EXE, DOS workers where applicable and NT bus-only
  manifests. Keep the `platnt.sys` development provider outside the
  packages. Check the release tree against the family manifests.
- [ ] Platform Step A with winhid release 1, on current paths. Complete
  record 0007 step 1a before reduction. Verify the applicable step 1b
  bindings and pinned client and the step 1c retained baseline before
  building dependent candidates. Run the Step A live handovers on those
  candidates before release admission or retiring old delivery. Ship
  only routes admitted by record 0008.
- [ ] Platform release 2, after input removal, the common core and the
  release layout checks are complete.
- [ ] Keep the 8042 command-byte audit and fixes with each path while it can
  run (rdc-winhid task 5.11). Verify writes and restore against public 8042
  documentation, aux reply filtering and ambiguous in-flight non-aux bytes
  on command-byte reads. At Step A and on rollback, verify zero platform
  8042 access under /NOKBC with ring delivery, and the unchanged injection
  path without /NOKBC, including BIOS chaining, D3h injection,
  real/standard-mode mailbox delivery and configured D2h wheel keys. Verify
  replacement ring delivery at Step B before retiring the DOS injection code.
- [ ] Move the remaining 8042 audit and fixes with the input code to rdc-winhid,
  including VxD aux handling and legacy NT keyboard/mouse setup. The separate
  USB DOS host follow-up stays in rdc-usb-dos.

The open questions of the design records (0001 section 12, 0002 section 11,
0003 section 8) may add to this list.

### Platform Setup (record 0008)

- [ ] 10.1 (record 0008 S1) After agreement, implement shared Setup
  commands and results, the DOS/9x journal, the provider plan schema and
  crash/restart fixtures.
  - [x] DOS/9x journal and fault fixtures in the host and DOS runner.
- [ ] 10.2 (record 0008 S2) Implement DOS, early Windows and 9x Setup using the
  interim warning and payload check. Exercise DOS safe boot states, 9x
  online fresh bind and offline replacement, INF search rebuild, binding
  handback, receiver-dependent refusal and interrupted uninstall.
  - [x] Implement the 0123h DOS pair's pointer handoff in platform Setup.
    Replace the SYSTEM.INI mouse driver line with winhid's RDCMOU.DRV on
    Windows 3.x. Replace the pointer driver linked into WIN100.BIN/WIN200.BIN
    with winhid's RDCMO12.DRV on Windows 1.x/2.x. Recognise the old
    PLATMOU.DRV, PLATMO12.DRV and PLATWHL.EXE by the names and hashes in
    `src/host/9x/setup/retired-files.txt`. An earlier platform pointer driver
    receives no pointer motion with the 0123h pair until Setup replaces it.
    Refuse before changing DOS or Windows when the winhid kit is missing.
  - [ ] Slice 1b, before the combined platform and winhid release.
    - (a) Migrate legacy mouse routes outside the selection. Walk all local
      fixed drives when replacing a pre-0123h pair.
    - (b) Document and implement recovery for unverifiable earlier linked
      pairs. Require an explicit confirmation and refuse recovery under /Y.
    - (c) Complete the 9x split so a mixed early Windows and 9x run can
      publish as one transaction.
  - [ ] Slice 1c, after slice 1b. Give winhid Setup a caller interface that
    lists the state and targets of each item, installs the I2C part with
    /caller:rdchid, and supports guarded removal of that part. Write a
    result file and record each part's origin and its dependants. Allow winhid
    Setup to remove a part it requested after the last dependant leaves.
    Keep parts installed by platform Setup.
- [ ] 10.3a (record 0008 S3a) Freeze the NT legacy and WDM port contract and
  exercise conformance, including partial effects, restart and inverses.
  Assign the installed worker and Add/Remove entry to journaled platform
  registration.
- [ ] 10.3b (record 0008 S3b) Qualify the upstream import with end-to-end
  fixtures before pinning it. If needed, implement and qualify the
  platform executor against the same fixtures. Qualify INF/catalog rows.
- [ ] 10.4 (record 0008 S4) Build and hash fixed family candidates outside
  free/.
  Complete the applicable record 0007 binding, pinned-client and
  retained baseline checks before dependent builds. Prepare the release
  root files and family install, removal and recovery pages.
  - [ ] Carry the slice I flat publication in the candidate manifest
    ([record 0009](design/0009-public-bindings.md), section 2.4): PLAT.VXD
    0.2.1.0 / 80000032h, PLAT.386 0.1.1.0 / 80000033h, and the rebuilt
    DOS pair, which stays 0.1.0.0 but whose core bytes changed with the
    84-byte header: PLATDRV.SYS SHA-256
    f95e667421cc9c50bd9af2ccb8f2e068830b58fd244d9895f89f6d93e3eef463 and
    PLATCORE.BIN SHA-256
    907f6000d363a830f213089b8096fcdd882829089f5d0e8b5f6b83d39540812c, as built
    from this slice; rebuild and rehash at S4.
- [ ] 10.5 (record 0008 S5) Test those exact candidates on the required guest
  legs and record the routes and holds from record 0008. Require
  step 1c live handover evidence before release admission or retiring
  old delivery.
- [ ] 10.6 (record 0008 S6) Stage the qualified bytes into free/ and verify the
  release manifest and hashes.
