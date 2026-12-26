# 0007: one common core per subject, with thin platform layers

NT input images: moved to rdc-winhid, record 0018.

Status: proposed. It decides the target layout of this repository and how the
two copies of each shared subject (ACPI tables and AML, the I2C controller
and GPIO, the SMBus host controller, PCI resources and relocation) become one
OS-independent core under `src/core` with a thin layer per platform. It
amends records 0001 and 0002 through sections 3 and 12, record 0004
sections 2 and 5.3 (in section 8), 3.1 (in 8.3) and 5.2 (in 10.1), and
record 0006 sections 2.2 (in 10.5) and 7 (in 8.4). Section 10 preserves
the current client ABIs and identifies proposed additions. `file:line`
citations refer to source revision ad29b8b76d3789b85475562dc1a9523e1e401b91.
The section 3 path map locates surviving code. Line numbers remain those
of the cited revision, including for files reduced during handover.

This record plans one OS-independent common core per subject plus thin
platform implementations in `src/core`, `src/dos`, `src/vxd`, `src/nt` and
`include`, with tests beside each. The layout move and core merges follow.

The cross-repository reference is rdc-winhid 0.0.1.0 at `17d2a153`
(record 0012 final). S3 and S4 are its SMBus and I2C HID common-core slices
(record 0012 section 8, tasks 8.33 and 8.34). Stage 4 is the I2C HID input
milestone for Step B (record 0001 sections 14, 16 and 20).

## 1. What this record decides

There is one OS-independent implementation per subject: ACPI tables and AML, I2C controller and GPIO, SMBus host transactions, and PCI resources and relocation. Each has tests beside it. DOS, VxD and NT layers own entry points, platform operations, resource authority, scheduling, power, and the public bus tables. The shared C interfaces are private to this source tree.

Capture both existing behaviours before replacing either implementation. Normalised traces are identical for the compatibility profile, deltas only in their own commits. Keep unsafe historical paths in fake-ops characterization. Apply the live admission gates in question 23 before the first affected handover or core switchover. Resolve each remaining drift and apply each one-sided fix to both profiles in its own tested commit (step 8).

The starting points are the flat DOS/VxD services and modules in record 0001 sections 2 and 5, the legacy NT and WDM hosts in record 0002 sections 2, 5 and 6, the function split and claims in record 0004 sections 2 and 5, and the client boundary in record 0006 section 2.

## 2. Scope and exclusions

The platform families are DOS, Windows 1.x-3.x real and standard mode through the DOS core, Windows 3.x enhanced mode through PLAT.386, Windows 95/98/ME through VxDs, legacy NT 3.1-4.0, and the existing Windows 2000/XP/x64 WDM builds. Existing build and hardware limits apply per image. For example, the DOS build omits SMBus pad code and checks its map for that exclusion (src/host/9x/build.cmd:48-80). A common implementation does not itself add a driver or a firmware capability to any image.

This work covers ACPI table access and AML needed by the supported devices, I2C discovery, controller and GPIO operations, SMBus controllers, and PCI discovery, BAR handling and relocation. The platform delivers controller services to clients. The input split follows record 0006 and the Release 2 checklist. It precedes the layout move and uses the Step A and Step B gates in section 12. The PS/2 drivers, both copies of ptp.c and their touchpad decoding, gesture processing, pointer delivery and input VxD pieces leave for rdc-winhid. SMBus pad protocol and decoding, and HID-over-I2C wire helpers and report interpretation, belong to rdc-winhid. Existing SMBus clients stay until the target-specific gates in sections 8.4, 10.3 and 12 pass. Record 0006 section 7 describes an interim client before removal is complete. The layout move uses the baseline after that handover. Mixed files are reduced at the input boundary while keeping provider and platform services.

USB, disk, audio and SD card readers are outside the record (AGENTS.md and record 0005). The scope includes existing PCI relocation paths for DOS boot, WIN4G, legacy NT and controller-owned resources where already supported. The WDM layers continue to work with assigned resources and their existing authority (src/host/nt/wdm/wdmi2c.c:78-156, src/host/nt/wdm/wdmsmb.c:89-141,197-284).

## 3. Target layout

```text
include/
    plat_types.h
    plat_ops.h
    plat_i2c_bus.h      logical I2C table and native NT alias
    plat_i2c_validate.c public C89 logical and flat table validators
    plat_smb_bus.h      PCI configuration and SMBus window accessors
    plat_smb_xfer.h     runtime SMBus transactions, if needed
    i2c/9x/             public I2C_IF prefix, suffix and ABI types
        acpi_hidi2c.h
        i2cif.h
    i2c/nt/             public NT I2C ABI headers and client source
        i2cbus.h
        i2cif.h        legacy endpoint and open/close
        i2copen.c      public client open and close source
        wdmi2c.h       WDM interface wrapper, GUID and version
    dos/                DOS module ABI
    vxd/                VxD service identifiers
src/
    core/
        acpi/
            test/
        i2c/
            test/
        smbus/
            test/
        pci/
            test/
        test/           common runner and trace support
    dos/
        host/
            test/
    vxd/
        host/
            test/
        winusb9x/       flat host support shared with DOS
        i2chid/
            test/
        smbtp/
            test/
        win4g/
    nt/
        host/
            wdm/
            test/
        winusbnt/
        i2chidnt/
            test/
        smbtpnt/
            test/
        pcirelocnt/
```

The map gives the destination at the buildable relocation unless marked step 1b. Stage the canonical public ABI headers with their first dependent binding in step 1b. Keep compatibility include paths for existing builds, including the DOS/9x header dependencies. Carry these paths through relocation and verify include resolution at both checkpoints. The subject commits then replace the carried implementations with the files under src/core specified in sections 6-9. This keeps old copies isolated by platform until their trace baselines exist. A mixed file marked with a destination is the portion left after the input prerequisite. A test marked with a destination keeps coverage for that portion. A path marked as leaving has no destination in this tree. Input-only packaging, installer code and fixtures follow the input they serve. Shared installer files and mixed fixtures follow their surviving platform functions. Carried source content and notices are those of the post-input baseline.
The relocation and its mechanical build, include, staging, test and link
path repairs form one buildable commit. Amend the AGENTS.md layout table
in that commit for src/core, src/dos, src/vxd and src/nt. Step 1b adds the
include/ row when it creates that folder. Preserve notices and check
relocated source bytes independently of path edits.
Keep any required edits inside arrived source in their own justified
commits, staged before relocation with compatibility paths if needed.
Check all normal entry points, including the WIN4G source list, at the
relocation checkpoint.

| New public header | Contract |
|---|---|
| `include/plat_types.h` | Fixed-width types for the first dependent public binding in step 1b |
| `include/plat_i2c_bus.h` | Logical I2C table and native NT alias |
| `include/plat_smb_bus.h` | PCI configuration and SMBus window accessors |
| `include/plat_smb_xfer.h` (if needed) | Runtime SMBus transaction table |

| Tracked path before input removal | Path at layout move or disposition |
|---|---|
| `src/common/winusb9x/README.md` | `src/vxd/winusb9x/README.md` |
| `src/common/winusb9x/acpi.c` | `src/vxd/winusb9x/acpi.c` |
| `src/common/winusb9x/acpi.h` | `src/vxd/winusb9x/acpi.h` |
| `src/common/winusb9x/core.h` | `src/vxd/winusb9x/core.h` |
| `src/common/winusb9x/fixvxd.py` | `src/vxd/winusb9x/fixvxd.py` |
| `src/common/winusb9x/pci.c` | `src/vxd/winusb9x/pci.c` |
| `src/common/winusb9x/ptp.c` | Leaves for rdc-winhid |
| `src/common/winusb9x/vxdsvc.inc` | `src/vxd/winusb9x/vxdsvc.inc` |
| `src/common/winusb9x/winapi.h` | `src/vxd/winusb9x/winapi.h` (surviving platform portion) |
| `src/common/winusb9x/winlib.c` | `src/vxd/winusb9x/winlib.c` |
| `src/common/winusb9x/winmod.h` | `include/dos/winmod.h` |
| `src/common/winusb9x/winring.h` | `include/dos/winring.h` |
| `src/common/winusbnt/README.md` | `src/nt/winusbnt/README.md` |
| `src/common/winusbnt/acpi.c` | `src/nt/winusbnt/acpi.c` |
| `src/common/winusbnt/acpi.h` | `src/nt/winusbnt/acpi.h` |
| `src/common/winusbnt/aml.c` | `src/nt/winusbnt/aml.c` |
| `src/common/winusbnt/aml.h` | `src/nt/winusbnt/aml.h` |
| `src/common/winusbnt/pcibar.h` | `src/nt/winusbnt/pcibar.h` |
| `src/common/winusbnt/ptp.c` | Leaves for rdc-winhid |
| `src/common/winusbnt/ptp.h` | Leaves for rdc-winhid |
| `src/common/winusbnt/test/tptp.c` | Leaves for rdc-winhid |
| `src/host/9x/README.md` | `src/vxd/host/README.md` |
| `src/host/9x/build-probe.cmd` | `src/vxd/host/build-probe.cmd` |
| `src/host/9x/build-win.cmd` | `src/vxd/host/build-win.cmd` (surviving installer build) |
| `src/host/9x/build.cmd` | `src/vxd/host/build.cmd` |
| `src/host/9x/core/corent.c` | `src/vxd/host/core/corent.c` (surviving platform portion) |
| `src/host/9x/core/evring.c` | `src/vxd/host/core/evring.c` |
| `src/host/9x/core/evring.h` | `src/vxd/host/core/evring.h` |
| `src/host/9x/core/hidmouse.c` | Leaves for rdc-winhid |
| `src/host/9x/core/hostopt.c` | `src/vxd/host/core/hostopt.c` (surviving platform portion) |
| `src/host/9x/core/hostopt.h` | `src/vxd/host/core/hostopt.h` (surviving platform portion) |
| `src/host/9x/core/modload.c` | `src/vxd/host/core/modload.c` (surviving platform portion) |
| `src/host/9x/core/modload.h` | `src/vxd/host/core/modload.h` (surviving platform portion) |
| `src/host/9x/core/usb.h` | `src/vxd/host/core/usb.h` (surviving platform portion) |
| `src/host/9x/dos/dosent.asm` | `src/dos/host/dosent.asm` |
| `src/host/9x/dos/modopts.inc` | `src/dos/host/modopts.inc` |
| `src/host/9x/dos/platdos.c` | `src/dos/host/platdos.c` (surviving platform portion) |
| `src/host/9x/dos/win30x.inc` | `src/dos/host/win30x.inc` |
| `src/host/9x/dos/winmod.inc` | `src/dos/host/winmod.inc` |
| `src/host/9x/dos/winstor.asm` | `src/dos/host/winstor.asm` (mixed; retain loader and ring service; the aux queue mode and core packet delivery leave at Step A, the 8042 injection queue, INT 15h C2h tracking and mailbox at Step B, under 8.4) |
| `src/host/9x/inc/platid.h` | `include/vxd/platid.h` |
| `src/host/9x/inc/platid.inc` | `include/vxd/platid.inc` |
| `src/host/9x/inc/ps2reg.h` | Leaves for rdc-winhid |
| `src/host/9x/inf/OEMSETUP.INF` | Leaves for rdc-winhid |
| `src/host/9x/inf/PLATDEV.INF` | `src/vxd/host/inf/PLATDEV.INF` |
| `src/host/9x/inf/PLATMOU.INF` | Leaves for rdc-winhid |
| `src/host/9x/setup/mouseini.h` | Leaves for rdc-winhid |
| `src/host/9x/setup/ps2pre.h` | Leaves for rdc-winhid |
| `src/host/9x/setup/setupini.h` | `src/vxd/host/setup/setupini.h` (surviving platform portion) |
| `src/host/9x/setup/winfix.h` | `src/vxd/host/setup/winfix.h` (surviving platform portion) |
| `src/host/9x/setup/winsetup.c` | `src/vxd/host/setup/winsetup.c` (surviving platform portion) |
| `src/host/9x/test/capcheck.py` | `src/vxd/host/test/capcheck.py` |
| `src/host/9x/test/contract.c` | `src/vxd/host/test/contract.c` |
| `src/host/9x/test/fixtures/98se-hd-r7-class-mouse.reg` | `src/vxd/host/test/fixtures/98se-hd-r7-class-mouse.reg` (platform recognition cases only; transfer input installation cases with the client) |
| `src/host/9x/test/fixtures/98se-hd-r7-enum.reg` | `src/vxd/host/test/fixtures/98se-hd-r7-enum.reg` |
| `src/host/9x/test/guest/README.txt` | `src/vxd/host/test/guest/README.txt` |
| `src/host/9x/test/guest/build.cmd` | `src/vxd/host/test/guest/build.cmd` |
| `src/host/9x/test/guest/pres1684.asm` | `src/vxd/host/test/guest/pres1684.asm` |
| `src/host/9x/test/guest/pres3x.asm` | `src/vxd/host/test/guest/pres3x.asm` |
| `src/host/9x/test/guest/ringprobe.asm` | `src/vxd/host/test/guest/ringprobe.asm` |
| `src/host/9x/test/hdrcheck.py` | `src/vxd/host/test/hdrcheck.py` |
| `src/host/9x/test/layout.txt` | `src/vxd/host/test/layout.txt` |
| `src/host/9x/test/linkcheck.py` | `src/vxd/host/test/linkcheck.py` |
| `src/host/9x/test/modtest.py` | `src/vxd/host/test/modtest.py` |
| `src/host/9x/test/probecheck.py` | `src/vxd/host/test/probecheck.py` |
| `src/host/9x/test/probepath.py` | `src/vxd/host/test/probepath.py` |
| `src/host/9x/test/ringcheck.py` | `src/vxd/host/test/ringcheck.py` |
| `src/host/9x/test/run.cmd` | `src/vxd/host/test/run.cmd` |
| `src/host/9x/test/stage.py` | `src/vxd/host/test/stage.py` |
| `src/host/9x/test/statecheck.py` | `src/vxd/host/test/statecheck.py` |
| `src/host/9x/test/t_host.c` | `src/vxd/host/test/t_host.c` (surviving platform portion) |
| `src/host/9x/test/tcorei2c.c` | `src/vxd/host/test/tcorei2c.c` |
| `src/host/9x/test/test.cmd` | `src/vxd/host/test/test.cmd` |
| `src/host/9x/test/thavedisk.c` | `src/vxd/host/test/thavedisk.c` (surviving platform portion) |
| `src/host/9x/test/tmod.c` | `src/dos/host/test/tmod.c` |
| `src/host/9x/test/tmodhdr.asm` | `src/dos/host/test/tmodhdr.asm` |
| `src/host/9x/test/tmodload.c` | `src/dos/host/test/tmodload.c` |
| `src/host/9x/test/tmodopts.asm` | `src/dos/host/test/tmodopts.asm` |
| `src/host/9x/test/tprobepath.py` | `src/vxd/host/test/tprobepath.py` |
| `src/host/9x/test/tring.c` | `src/vxd/host/test/tring.c` |
| `src/host/9x/test/tvxdi2c.inc` | `src/vxd/host/test/tvxdi2c.inc` |
| `src/host/9x/test/tvxdlife.c` | `src/vxd/host/test/tvxdlife.c` (surviving platform portion) |
| `src/host/9x/test/tvxdstub.h` | `src/vxd/host/test/tvxdstub.h` |
| `src/host/9x/test/winfix.c` | `src/vxd/host/test/winfix.c` (surviving platform portion) |
| `src/host/9x/vxd/devnode_probe.c` | `src/vxd/host/vxd/devnode_probe.c` |
| `src/host/9x/vxd/platvxd.c` | `src/vxd/host/vxd/platvxd.c` (surviving platform portion) |
| `src/host/9x/vxd/pnp.c` | `src/vxd/host/vxd/pnp.c` |
| `src/host/9x/vxd/pnpin.c` | `src/vxd/host/vxd/pnpin.c` (surviving platform portion) |
| `src/host/9x/vxd/pnpint.h` | `src/vxd/host/vxd/pnpint.h` |
| `src/host/9x/vxd/vxd.h` | `src/vxd/host/vxd/vxd.h` |
| `src/host/9x/vxd/vxdent.asm` | `src/vxd/host/vxd/vxdent.asm` |
| `src/host/9x/win/asall.cur` | Leaves for rdc-winhid |
| `src/host/9x/win/asdown.cur` | Leaves for rdc-winhid |
| `src/host/9x/win/asleft.cur` | Leaves for rdc-winhid |
| `src/host/9x/win/asright.cur` | Leaves for rdc-winhid |
| `src/host/9x/win/asup.cur` | Leaves for rdc-winhid |
| `src/host/9x/win/nefix.py` | Leaves for rdc-winhid |
| `src/host/9x/win/winmouse.asm` | Leaves for rdc-winhid |
| `src/host/9x/win/winwheel.c` | Leaves for rdc-winhid |
| `src/host/9x/win/winwheel.rc` | Leaves for rdc-winhid |
| `src/host/nt/README.md` | `src/nt/host/README.md` |
| `src/host/nt/build.cmd` | `src/nt/host/build.cmd` |
| `src/host/nt/build.py` | `src/nt/host/build.py` |
| `src/host/nt/build/fixpe.py` | `src/nt/host/build/fixpe.py` |
| `src/host/nt/build/fixpe5.py` | `src/nt/host/build/fixpe5.py` |
| `src/host/nt/build/nt31/hal.exp` | `src/nt/host/build/nt31/hal.exp` |
| `src/host/nt/build/nt31/ntoskrnl.exp` | `src/nt/host/build/nt31/ntoskrnl.exp` |
| `src/host/nt/build/nt31rtm/hal.exp` | `src/nt/host/build/nt31rtm/hal.exp` |
| `src/host/nt/build/nt31rtm/ntoskrnl.exp` | `src/nt/host/build/nt31rtm/ntoskrnl.exp` |
| `src/host/nt/build/nt35/hal.exp` | `src/nt/host/build/nt35/hal.exp` |
| `src/host/nt/build/nt35/ntoskrnl.exp` | `src/nt/host/build/nt35/ntoskrnl.exp` |
| `src/host/nt/build/nt351/hal.exp` | `src/nt/host/build/nt351/hal.exp` |
| `src/host/nt/build/nt351/ntoskrnl.exp` | `src/nt/host/build/nt351/ntoskrnl.exp` |
| `src/host/nt/build/nt4/hal.exp` | `src/nt/host/build/nt4/hal.exp` |
| `src/host/nt/build/nt4/ntoskrnl.exp` | `src/nt/host/build/nt4/ntoskrnl.exp` |
| `src/host/nt/build/pelayout.py` | `src/nt/host/build/pelayout.py` |
| `src/host/nt/build/w2k/hal.exp` | `src/nt/host/build/w2k/hal.exp` |
| `src/host/nt/build/w2k/ntoskrnl.exp` | `src/nt/host/build/w2k/ntoskrnl.exp` |
| `src/host/nt/build/xp64/hal.exp` | `src/nt/host/build/xp64/hal.exp` |
| `src/host/nt/build/xp64/ntoskrnl.exp` | `src/nt/host/build/xp64/ntoskrnl.exp` |
| `src/host/nt/build_wdm.py` | `src/nt/host/build_wdm.py` |
| `src/host/nt/hidin.c` | Leaves for rdc-winhid |
| `src/host/nt/hidparse.c` | Leaves for rdc-winhid |
| `src/host/nt/i2cif.c` | `src/nt/host/i2cif.c` |
| `src/host/nt/i2cif.h` | `include/i2c/nt/i2cif.h` (step 1b, endpoint and open/close). From step 1b declare NtI2cQuery in `src/host/nt/i2cif_query.h`; it moves to `src/nt/host/i2cif_query.h` at step 2. |
| `src/host/nt/img_all.c` | `src/nt/host/img_all.c` (surviving platform portion) |
| `src/host/nt/img_hidi.c` | Leaves for rdc-winhid |
| `src/host/nt/img_i2c.c` | `src/nt/host/img_i2c.c` |
| `src/host/nt/img_ps2.c` | Leaves for rdc-winhid |
| `src/host/nt/img_rel.c` | `src/nt/host/img_rel.c` |
| `src/host/nt/img_smb.c` | `src/nt/host/img_smb.c` (surviving platform portion) |
| `src/host/nt/inf/PLATHIDI.INF` | Leaves for rdc-winhid |
| `src/host/nt/inf/PLATHIDI.INI` | Leaves for rdc-winhid |
| `src/host/nt/inf/PLATHIDI.REG` | Leaves for rdc-winhid |
| `src/host/nt/inf/PLATHIDK.INF` | Leaves for rdc-winhid |
| `src/host/nt/inf/PLATHIMO.INF` | Leaves for rdc-winhid |
| `src/host/nt/inf/PLATI2C.INF` | `src/nt/host/inf/PLATI2C.INF` |
| `src/host/nt/inf/PLATI2C.INI` | `src/nt/host/inf/PLATI2C.INI` |
| `src/host/nt/inf/PLATI2C.REG` | `src/nt/host/inf/PLATI2C.REG` |
| `src/host/nt/inf/PLATNT.REG` | `src/nt/host/inf/PLATNT.REG` |
| `src/host/nt/inf/PLATPS2.INF` | Leaves for rdc-winhid |
| `src/host/nt/inf/PLATPS2.INI` | Leaves for rdc-winhid |
| `src/host/nt/inf/PLATPS2.REG` | Leaves for rdc-winhid |
| `src/host/nt/inf/PLATREL.INI` | `src/nt/host/inf/PLATREL.INI` |
| `src/host/nt/inf/PLATREL.REG` | `src/nt/host/inf/PLATREL.REG` |
| `src/host/nt/inf/PLATSMB.INF` | `src/nt/host/inf/PLATSMB.INF` (provider install/settings only; transfer input entries with the client) |
| `src/host/nt/inf/PLATSMB.INI` | `src/nt/host/inf/PLATSMB.INI` (provider install/settings only; transfer input entries with the client) |
| `src/host/nt/inf/PLATSMB.REG` | `src/nt/host/inf/PLATSMB.REG` (provider install/settings only; transfer input entries with the client) |
| `src/host/nt/inf/PLATSMOU.INF` | Leaves for rdc-winhid |
| `src/host/nt/ntdrv.h` | `src/nt/host/ntdrv.h` |
| `src/host/nt/ntinput.c` | Leaves for rdc-winhid |
| `src/host/nt/ntmain.c` | `src/nt/host/ntmain.c` |
| `src/host/nt/ntos.c` | `src/nt/host/ntos.c` |
| `src/host/nt/ntservice.c` | `src/nt/host/ntservice.c` |
| `src/host/nt/padif.c` | `src/nt/host/padif.c` (surviving platform portion) |
| `src/host/nt/padif.h` | `src/nt/host/padif.h` (surviving platform portion) |
| `src/host/nt/platclaim.c` | `src/nt/host/platclaim.c` |
| `src/host/nt/platclaim.h` | `src/nt/host/platclaim.h` |
| `src/host/nt/platimg.h` | `src/nt/host/platimg.h` |
| `src/host/nt/platnt.rc` | `src/nt/host/platnt.rc` |
| `src/host/nt/platpm.h` | `src/nt/host/platpm.h` |
| `src/host/nt/platscan.c` | `src/nt/host/platscan.c` |
| `src/host/nt/platsmb.c` | `src/nt/host/platsmb.c` |
| `src/host/nt/platsmb.h` | `src/nt/host/platsmb.h` |
| `src/host/nt/platutil.c` | `src/nt/host/platutil.c` |
| `src/host/nt/test/contract.c` | `src/nt/host/test/contract.c` |
| `src/host/nt/test/hosttest.py` | `src/nt/host/test/hosttest.py` (mixed; PS/2 image and fixture wiring follows the client in Step B) |
| `src/host/nt/test/keylog_check.py` | `src/nt/host/test/keylog_check.py` |
| `src/host/nt/test/layout.txt` | `src/nt/host/test/layout.txt` |
| `src/host/nt/test/mmio_width.py` | `src/nt/host/test/mmio_width.py` |
| `src/host/nt/test/plantmutex.c` | `src/nt/host/test/plantmutex.c` |
| `src/host/nt/test/stage.py` | `src/nt/host/test/stage.py` |
| `src/host/nt/test/tbootimg.c` | `src/nt/host/test/tbootimg.c` |
| `src/host/nt/test/tentry.c` | `src/nt/host/test/tentry.c` |
| `src/host/nt/test/thidiimg.c` | rdc-winhid with the legacy PLATHIDI client and its build/test wiring |
| `src/host/nt/test/thidin.c` | Leaves for rdc-winhid |
| `src/host/nt/test/tinputops.c` | Leaves for rdc-winhid |
| `src/host/nt/test/tpadif.c` | `src/nt/host/test/tpadif.c` |
| `src/host/nt/test/trefdriver.c` | `src/nt/host/test/trefdriver.c` |
| `src/host/nt/test/twdm.c` | `src/nt/host/test/twdm.c` (mixed; retain WDM claims, mapping, I2C and SMBus coverage; move PS/2 cases and their fixture wiring in Step B) |
| `src/host/nt/test/twdmi2c.inc` | `src/nt/host/test/twdmi2c.inc` |
| `src/host/nt/usbinput.h` | Leaves for rdc-winhid |
| `src/host/nt/usbos.h` | `src/nt/host/usbos.h` |
| `src/host/nt/wdm/wdm.h` | `src/nt/host/wdm/wdm.h` |
| `src/host/nt/wdm/wdmbus.c` | `src/nt/host/wdm/wdmbus.c` |
| `src/host/nt/wdm/wdmhidi.c` | Leaves for rdc-winhid |
| `src/host/nt/wdm/wdmi2c.c` | `src/nt/host/wdm/wdmi2c.c` |
| `src/host/nt/wdm/wdmi2c.h` | `include/i2c/nt/wdmi2c.h` (step 1b) |
| `src/host/nt/wdm/wdmids.c` | `src/nt/host/wdm/wdmids.c` |
| `src/host/nt/wdm/wdmmain.c` | `src/nt/host/wdm/wdmmain.c` |
| `src/host/nt/wdm/wdmps2.c` | Leaves for rdc-winhid |
| `src/host/nt/wdm/wdmsmb.c` | `src/nt/host/wdm/wdmsmb.c` (surviving platform portion) |
| `src/host/nt/winusbnt.h` | `src/nt/host/winusbnt.h` |
| `src/host/nt/winusbver.h` | `src/nt/host/winusbver.h` |
| `src/i2c/i2chid/README.md` | `src/vxd/i2chid/README.md` |
| `src/i2c/i2chid/dwi2c.c` | `src/vxd/i2chid/dwi2c.c` |
| `src/i2c/i2chid/gpio.c` | `src/vxd/i2chid/gpio.c` |
| `src/i2c/i2chid/gpiotab.h` | `src/vxd/i2chid/gpiotab.h` |
| `src/i2c/i2chid/i2c.c` | `src/vxd/i2chid/i2c.c` (surviving platform portion) |
| `src/i2c/i2chid/i2cbus.h` | `src/vxd/i2chid/i2cbus.h` |
| `src/i2c/i2chid/i2cif.c` | `src/vxd/i2chid/i2cif.c` |
| `src/i2c/i2chid/i2cif.h` | `include/i2c/9x/i2cif.h` (step 1b) |
| `src/i2c/i2chid/mkgpio.py` | `src/vxd/i2chid/mkgpio.py` |
| `src/i2c/i2chid/test/acpitest.c` | `src/vxd/i2chid/test/acpitest.c` |
| `src/i2c/i2chid/test/checklpssids.py` | `src/vxd/i2chid/test/checklpssids.py` |
| `src/i2c/i2chid/test/i2cif_stub.h` | `src/vxd/i2chid/test/i2cif_stub.h` |
| `src/i2c/i2chid/test/i2cif_test.c` | `src/vxd/i2chid/test/i2cif_test.c` |
| `src/i2c/i2chid/test/i2ctest.c` | Leaves for rdc-winhid |
| `src/i2c/i2chid/test/ownertest.c` | `src/vxd/i2chid/test/ownertest.c` (mixed fixture, provider portion) |
| `src/i2c/i2chid/test/resolvetest.c` | `src/vxd/i2chid/test/resolvetest.c` |
| `src/i2c/i2chid/test/tp.h` | `src/vxd/i2chid/test/tp.h` |
| `src/i2c/i2chidnt/README.md` | `src/nt/i2chidnt/README.md` |
| `src/i2c/i2chidnt/dwi2cids.h` | `src/nt/i2chidnt/dwi2cids.h` |
| `src/i2c/i2chidnt/gpio.c` | `src/nt/i2chidnt/gpio.c` |
| `src/i2c/i2chidnt/gpio.h` | `src/nt/i2chidnt/gpio.h` |
| `src/i2c/i2chidnt/gpiotab.h` | `src/nt/i2chidnt/gpiotab.h` |
| `src/i2c/i2chidnt/i2cbus.h` | `include/i2c/nt/i2cbus.h` (step 1b) |
| `src/i2c/i2chidnt/i2cctrl.c` | `src/nt/i2chidnt/i2cctrl.c` |
| `src/i2c/i2chidnt/i2cctrl.h` | `src/nt/i2chidnt/i2cctrl.h` |
| `src/i2c/i2chidnt/i2chid.c` | Leaves for rdc-winhid |
| `src/i2c/i2chidnt/i2chid.h` | Leaves for rdc-winhid |
| `src/i2c/i2chidnt/i2clegacy.c` | `src/nt/i2chidnt/i2clegacy.c` |
| `src/i2c/i2chidnt/lpssids.h` | `src/nt/i2chidnt/lpssids.h` |
| `src/i2c/i2chidnt/test/qemu/i2c_hid_dev.c` | Leaves for rdc-winhid |
| `src/i2c/i2chidnt/test/taml.c` | `src/nt/i2chidnt/test/taml.c` |
| `src/i2c/i2chidnt/test/ti2cbus.c` | `src/nt/i2chidnt/test/ti2cbus.c` |
| `src/i2c/i2chidnt/test/ti2cown.c` | `src/nt/i2chidnt/test/ti2cown.c` |
| `src/i2c/i2chidnt/test/ti2cpm.c` | `src/nt/i2chidnt/test/ti2cpm.c` |
| `src/i2c/i2chidnt/test/ti2cstart.c` | `src/nt/i2chidnt/test/ti2cstart.c` |
| `src/input/ps2nt/README.md` | Leaves for rdc-winhid |
| `src/input/ps2nt/ntps2.c` | Leaves for rdc-winhid |
| `src/input/ps2nt/ps2pad.c` | Leaves for rdc-winhid |
| `src/input/ps2nt/ps2pad.h` | Leaves for rdc-winhid |
| `src/input/ps2nt/test/ntdrv.h` | Leaves for rdc-winhid |
| `src/input/ps2nt/test/qemu/ps2-kbd-absent.patch` | Leaves for rdc-winhid |
| `src/input/ps2nt/test/qemu/ps2-mouse-bat.patch` | Leaves for rdc-winhid |
| `src/input/ps2nt/test/qemu/tp-ps2pad.patch` | Leaves for rdc-winhid |
| `src/input/ps2nt/test/talpsmodel.c` | Leaves for rdc-winhid |
| `src/input/ps2nt/test/tps2give.c` | Leaves for rdc-winhid |
| `src/input/ps2nt/test/tps2pad.c` | Leaves for rdc-winhid |
| `src/input/ps2nt/wdmps2.c` | Leaves for rdc-winhid |
| `src/input/ps2tp/README.md` | Leaves for rdc-winhid |
| `src/input/ps2tp/kbc.c` | Leaves for rdc-winhid |
| `src/input/ps2tp/ps2.c` | Leaves for rdc-winhid |
| `src/input/ps2tp/ps2tp.c` | Leaves for rdc-winhid |
| `src/input/ps2tp/test/ps2test.c` | Leaves for rdc-winhid |
| `src/input/ps2tp/test/qemu/README.TXT` | Leaves for rdc-winhid |
| `src/input/ps2tp/test/qemu/alpspad.c` | Leaves for rdc-winhid |
| `src/input/ps2tp/test/qemu/alpspad_core.h` | Leaves for rdc-winhid |
| `src/input/ps2tp/test/qemu/synpad.c` | Leaves for rdc-winhid |
| `src/input/ps2tp/test/qemu/tptest.c` | Leaves for rdc-winhid |
| `src/input/ps2tp/test/qemu/tptestw.c` | Leaves for rdc-winhid |
| `src/input/ps2tp/test/tp.h` | Leaves for rdc-winhid |
| `src/pci/pcirelocnt/README.md` | `src/nt/pcirelocnt/README.md` |
| `src/pci/pcirelocnt/pcireloc.c` | `src/nt/pcirelocnt/pcireloc.c` |
| `src/pci/win4g/README.md` | `src/vxd/win4g/README.md` |
| `src/pci/win4g/build.cmd` | `src/vxd/win4g/build.cmd` |
| `src/pci/win4g/w4gplat.c` | `src/vxd/win4g/w4gplat.c` |
| `src/pci/win4g/win4g.asm` | `src/vxd/win4g/win4g.asm` |
| `src/smbus/smbtp/README.md` | `src/vxd/smbtp/README.md` |
| `src/smbus/smbtp/smbtp.c` | `src/vxd/smbtp/smbtp.c` (surviving platform portion); not linked into 9x PLAT.VXD from Step A (record 0006 section 7.1) |
| `src/smbus/smbtp/test/smbtest.c` | `src/vxd/smbtp/test/smbtest.c` (mixed fixture, controller portion) |
| `src/smbus/smbtp/test/tp.h` | `src/vxd/smbtp/test/tp.h` (mixed fixture, controller portion) |
| `src/smbus/smbtpnt/README.md` | `src/nt/smbtpnt/README.md` |
| `src/smbus/smbtpnt/smbpci.h` | `src/nt/smbtpnt/smbpci.h` |
| `src/smbus/smbtpnt/smbtp.c` | `src/nt/smbtpnt/smbtp.c` (surviving platform portion) |
| `src/smbus/smbtpnt/smbtp.h` | `src/nt/smbtpnt/smbtp.h` (surviving platform portion) |
| `src/smbus/smbtpnt/smbtpdec.c` | Leaves for rdc-winhid |
| `src/smbus/smbtpnt/smbus.c` | `src/nt/smbtpnt/smbus.c` |
| `src/smbus/smbtpnt/test/qemu/smbus-touchpad.patch` | Mixed fixture. Keep FCH controller coverage with the NT provider and ELAN/RMI4 coverage with rdc-winhid under question 37. |
| `src/smbus/smbtpnt/test/tsmbown.c` | `src/nt/smbtpnt/test/tsmbown.c` (surviving platform portion) |
| `src/smbus/smbtpnt/test/tsmbpm.c` | `src/nt/smbtpnt/test/tsmbpm.c` (surviving platform portion) |
| `src/smbus/smbtpnt/test/tsmbtp.c` | Leaves for rdc-winhid |

The DOS host owns the real-mode loader, XMS/VCPI and flat entry, interrupt chaining, module services and handover. The VxD host owns VMM service thunks, loader sections, PnP/ConfigMgr, polling and power notifications. WIN4G keeps its early VMM entry, options and mapping adapter. The NT host keeps image tables, device objects, IOCTLs, worker and shutdown dispatch, resource claims, WDM PnP/power, and retail import and image fix-ups. The loaders, INF and registry settings, and build and integration test entry points remain platform work (src/host/9x/build.cmd:48-80,98-180, src/host/9x/core/modload.c:24-39, src/pci/win4g/win4g.asm:37-79, src/host/nt/ntmain.c:80-109,186-212, src/host/nt/wdm/wdmmain.c:335-362). Public headers are grouped by ABI so same-named headers cannot silently select the other ABI. Existing ABI types in the old support headers keep their layout through the move. No core source includes those headers.

PLATHIDI is the client on legacy NT and WDM. Its image, consumer glue
and installation entries move together, including INF, INI and REG.
The platform retains PLATI2C and its provider-side child/query glue.
Reduce the SMBus harness and stub to controller coverage and transfer
their pointer, PTP, RMI and ELAN assertions with the client.

## 4. Core conventions

- C89 throughout, with declarations before statements, no stdint.h, inline, or designated initialisers. Fixed-width integer types are in include/plat_types.h, with compile-time width checks on every target. Select a verified 32-bit scalar on LP64 independently of the Watcom unsigned long typedef. Decode firmware and wire fields byte by byte. Use checked unsigned arithmetic and represent physical addresses without depending on pointer width or a compiler-specific 64-bit literal. Keep packing directives at the external ABI boundary.
- Compile the same core C files with Open Watcom 2 in flat 32-bit mode, MSVC 6 /TC for legacy NT, and host gcc under WSL. The WDM targets build the same source with their own kit. Compiler switches, assembly, calling-convention declarations needed by public ABIs, OS headers and native types stay at the host boundary. Core files use neither OS calls nor an implicit CRT dependency.
- One caller-owned context per relevant lifetime. All mutable data, scratch, caches, owner/generation data and pending transactions belong to contexts or caller-supplied storage. File-scope constant tables are permitted. Init establishes the context and limits, start requires valid resources, and stop retires outstanding work before releasing resources. Failed init unwinds everything acquired by that attempt. Separate owner contexts can be used independently subject to any shared host resource lock.
- Entry to a context is serialised by its caller. Core code acquires no lock. Adapters establish the required task/worker context, admission and revocation, and any external resource exclusion. Ops callbacks do not re-enter the same context. An interrupt queues or records work where the platform permits and leaves waits, allocation and client callbacks to the appropriate task.
- Pass all external services through ops with a host cookie. Pure decoding, comparisons and register arithmetic stay in C. Use the minimal set of operations a subject requires and explicit result codes for unavailable or failed operations. Build out the AML interpreter and other large optional features on profiles that do not use them. Bound dynamic workspace, stack and table/mapping use in those that do.

AML integers use two unsigned 32-bit words in the core. Define full
64-bit arithmetic and shifts on the word pair, with checked narrowing
to lengths, offsets and addresses. The NT projection converts both
words to and from the existing 64-bit ABI field. Declare and audit any
arithmetic and memory helpers resolved by each image. Compile the core
in C and link the C++ fixture wrappers to real C objects with C linkage
and the same explicit callback conventions as the corresponding adapter.
Check packing, sizes, offsets and cross-object calls with production
switches, including legacy NT and WDM x86 /Gz and /Zp8, flat -mf and -zp4, and WDM x64's native calling convention. Verify the flat cdecl assembly thunks separately.

## 5. The platform interface

include/plat_ops.h declares the private base callbacks below. Each init binds the base and typed subject ops and their separate cookies. Its private header declares the extension size, callback prototypes, calling convention and required entries per profile. Reject missing required entries before publishing the context. Optional entries report unsupported. Tables and cookies remain valid through final software drain. Memory services provide bounded allocation and exact paired release; ordinary copy and clear are core operations with audited compiler helpers. The adapter validates allowed operations, sizes and resource leases before granting access. One tagged type, typedef struct plat_ops PLAT_OPS, declares the base table. Each subject owns a separate private extension and its context holds both tables and their cookies for the full context lifetime.

Paths in this table are relative to src/. D is host/9x/dos/platdos.c, V is host/9x/vxd/platvxd.c, L is common/winusb9x/winlib.c, H is common/winusb9x/core.h, P is common/winusb9x/pci.c, W is pci/win4g/w4gplat.c and N is host/nt/ntos.c. The WDM build links N with USB_WDM (host/nt/build_wdm.py:19-28,89-93).

| Base service and contract | DOS and Windows real/standard mode today | VxDs today | NT 3.1-4.0 today | WDM today |
|---|---|---|---|---|
| Memory, bounded workspace and optional alloc/free with explicit size, alignment and failure | L:284-294,334-405 pool, initialised in host/9x/core/corent.c:32-43 | Same pool with VMM pages from V:1419-1457. WIN4G starts with static image storage (pci/win4g/win4g.asm:39-43, W:9,38-41, P:135-137,206-207,233-234,470-471) | N:270-285 zeroed NonPagedPool and free | Same N:270-285, e.g. controller host allocations in smbus/smbtpnt/smbus.c:328-355 |
| Log event, numeric event id, severity and typed arguments copied if deferred | L:205-240 formats/rings, D:86-97 writes screen if enabled and COM or E9h | L:205-240, V:169-178 E9h and optional COM. WIN4G has its own character sink W:15-22 | host/nt/platutil.c:222-236 formats, N:799-829 rings and optionally writes serial | Same formatter and sink, host/nt/platutil.c:222-236 and N:799-829 |
| Time, unsigned monotonic milliseconds modulo 2^32, elapsed deltas with bounded intervals | D:104-109 calibrated TSC, usable with IRQs masked | V:184-190 calibrated TSC, VMM time fallback which can stop with IRQs masked. WIN4G's boot adapter uses delay and has no millisecond service (W:15-55) | N:298-320 tick-derived time, with clock calibration at N:711-755 | Same N:298-320 time service |
| Delay, short stall in microseconds and optional task-context wait in milliseconds | D:111-115 spins on the TSC. L:242-245,267-270 supplies module delay helpers | V:192-200 TSC spin or port 80h fallback. WIN4G W:25-29 port 80h | N:287-295 short stalls, N:322-332 passive wait with stall fallback | Same N:287-332. Waiting calls run in a context where a wait is allowed |
| Port I/O, exact 8/16/32-bit operation and status | H:26-37 byte, word and dword port primitives, with PCI accesses at P:4-62 | Same H:26-37 and P:4-62 in WIN4G, with byte-only console and delay I/O at W:15-28 | N:503-508 READ/WRITE_PORT by width | Same N:503-508, with translated port or memory selection in host/nt/wdm/wdmsmb.c:89-124 |
| MMIO map, typed address provenance, length, purpose and opaque lease | D:117-155 cached C0000000h aperture, grows to 16 MiB with pool-backed tables | V:202-210 and W:31-35 VMM map physical | N:485-501 translates PCI then ISA bus address and maps noncached | Assigned I2C memory comes from translated resources (host/nt/wdm/wdmi2c.c:78-139). SMBus resolves granted windows and FCH ranges (host/nt/wdm/wdmsmb.c:89-141,247-284). Shared N:485-501 where called |
| MMIO unmap, retire the exact lease once and invalidate it before reuse | D:117-155 retains mappings for reuse, no paired native unmap. Adapter can retire a logical lease | V:202-210 and W:31-35 expose map only. Compatibility adapter retires logical leases for persistent mappings | N:478-483 unmaps with original length | Same native pairing for I2C (host/nt/wdm/wdmi2c.c:148-157) and SMBus (host/nt/wdm/wdmsmb.c:197-210) |
| MMIO access, width-specific read/write by lease and offset, preserve order and barriers | H:56-61 volatile dword, word and byte accesses | Same H:56-61, e.g. P:247-248,670-675 ECAM | N:466-476 out-of-line volatile byte, word and dword accesses. Audit the compiler's emitted width | Same N:466-476, accessed through owned I2C/SMBus ranges |
| PCI configuration, BDF, offset and native width, with result and a separate read value | P:4-62 mechanism #1 with IRQ exclusion. P:205-251 has a separate MCFG/ECAM path | Same P:4-62 and P:205-251. ConfigMgr resource/identity checks stay in host/9x/vxd/pnp.c:305-363 | N:344-427 chooses HAL offset calls or a spin-locked mechanism #1 cycle. A short HAL read becomes all ones and the current write wrapper discards the HAL byte count | Same N:344-427 access layer. Controller identity and BARs are checked against PnP grants (host/nt/wdm/wdmi2c.c:39-139). Assignment-dependent writes remain host-authorised |

There is no general lock callback. Serialisation is an entry precondition. DOS/VxD host admission uses short IRQ exclusion (host/9x/core/corent.c:92-121, i2c/i2chid/i2cif.c:242-271). Legacy NT has its worker (host/nt/ntmain.c:186-212). WDM uses its passive mutex and removal synchronisation (host/nt/wdm/wdmmain.c:14-29,335-362). A PCI CF8/CFC cycle or SMBus indexed PM pair can require atomicity across multiple accesses. Implement each as an adapter operation holding the short platform exclusion for that pair (N:358-385, host/nt/wdm/wdmsmb.c:289-312). End that exclusion before waiting, mapping, allocation or invoking a client.

The map contract distinguishes a machine physical address, a bus-relative address and an already translated PnP range. A host may retain the underlying mapping within its budget after logical release. The token becomes inaccessible to the core on release or revocation. Access callbacks check width and bounds, and the adapter preserves hardware byte lanes, ordering and W1C semantics. The compatibility profiles preserve the existing latch, HAL sentinel and write/readback rules even where a later fix will strengthen the contract. Code that needs verified writes checks completion or reads back only where the register permits it. Core log events preserve externally significant messages through adapter formatting. Test logs record the structured event and delivery result.


Lease validation and the hardware operation are indivisible with respect
to adapter revocation. Use the same exclusion for withdrawal and for
generation, extent, width and phase checks coupled to each MMIO, port
or config access. A platform stop closes access at the notification
boundary at which the adapter observes and publishes forced loss.
Physical removal before the notification may already make an access
fail. After revocation, drain software references separately before
unmapping or reusing storage.

Elapsed-time polling requires a clock that progresses in the actual
execution context. Use a progressing source or an independent finite
iteration/stall budget when the VMM clock can freeze under IRQ masking.
Record the old time-only FIFO, STOP and 9x SMBus idle/completion loops and the NT stall-count
profile separately. Test wrap and frozen time with no progress, including bounded abort and drain. Also freeze the NT SMBus clock despite stalls. Exercise masked entry, passive service and revocation between successive accesses; capture hanging legacy paths only with a bounded fake. Apply question 23 before the first affected handover or extraction.

Serialize indexed ports by physical pair across all participating
contexts and CPUs, with local interrupt exclusion where necessary.
Keep that domain distinct from higher-level ownership of selector
read/modify/write and mailbox sequences. Serialize those sequences
among participating contexts without holding an IRQ guard through a
wait. The driver cannot exclude acpi.sys or SMM this way. Require other
authority or decline the affected operation where external access could
invalidate it.

## 6. ACPI tables and AML

### 6.1 The two copies compared

Use NT's table reader and typed AML interpreter as the base. Import the
bounded 9x TermList walker, its completeness and ownership checks, and
its legacy hints. DOS and the VxD builds start with static discovery.
Method evaluation is a build-time option with a separate host permission.
The ACPI core supplies evidence and optional execution. I2C still decides
which controller and target can be used, when to run a method, and when
to fall back to a probe.

The ledger cites the current source paths by the following keys.

| Key | File |
|---|---|
| X | src/common/winusb9x/acpi.c |
| XH | src/common/winusb9x/acpi.h |
| T | src/common/winusbnt/acpi.c |
| M | src/common/winusbnt/aml.c |
| MH | src/common/winusbnt/aml.h |
| N | src/i2c/i2chidnt/i2cctrl.c |
| W | src/i2c/i2chid/dwi2c.c |
| H | src/i2c/i2chid/i2c.c |
| F | src/i2c/i2chid/i2cif.c |
| D | src/host/9x/dos/platdos.c |
| V | src/host/9x/vxd/platvxd.c |
| O | src/host/nt/ntos.c |
| P | src/host/nt/wdm/wdmi2c.c |

| Operation | Correspondence and common behavior |
|---|---|
| Find and read firmware tables | X:10-41,120-154 and T:17-63,98-182 use the same modulo-256 checksum for the first 20 RSDP bytes, search the EBDA before the BIOS area on 16-byte boundaries, fetch an SDT header before its payload, and use the same 36-byte to 4 MiB length window. Both prefer a representable XSDT and use the same FADT offsets for the DSDT (X:157-199,372-391, T:65-95). |
| Decode AML | X:213-293,583-626,682-769 and M:224-308,1433-1460,2203-2242, with N:787-860, agree on the PkgLength encoding, the validated NameSeg character grammar, the ordinary integer encodings and the compressed EISA ID transformation. |
| Find names and establish routes | X:866-1135,1856-2050 walks terms and resolves scoped names and literal PCI properties. M:310-482,547-794,2247-2405 indexes them and also resolves relative references and PCI routes. Both have a nearest-enclosing-scope lookup for a single relative NameSeg. N:865-954 adds a raw Device search. |
| Decode resources and discover HID-transport candidates | X:296-323,1300-1361,1488-1777 and M:2412-2438,2560-2663 use the same offsets for well-formed I2C speed and address, first GPIO pin, and Memory32Fixed base and length. X:47-114,1675-1744 and N:945-1001,1084-1302,1433-1717 seek the same HID-over-I2C IDs and descriptor-register information. The raw search, static ownership scan and evaluated results carry different evidence. |
| Query values, fields and methods | X:443-564,1145-1474,1503-1554 provides literal and pattern queries and limited live field reads. M:95-213,488-543,817-1234,1265-2197,2440-2557 adds owned values, runtime method frames, recursive calls, stores, timing and guarded accesses. X:772-862 describes the closest structural operand and predicate handling. X has no general interpreter. |

### 6.2 Difference ledger

The first common implementation reproduces both observable behaviors
through compatibility profiles, including mode-specific ordering, output
limits and caller fallback. Compare traces before changing policy.
Resolve each DRIFT in its own commit with a test. Apply each
FIX IN ONE COPY ONLY to both profiles in its own commit with a failing
regression first. Where a row includes a gap shared by both copies, that
gap gets its own regression. The decisions in the ledger describe the
result of that sequence. Historical behavior on malformed spans is
captured through defined outputs and valid mapping traces. Out-of-span C
reads have no portable behavior to reproduce.

#### Firmware tables

| Difference and evidence | Class | Decision | Test that pins it |
|---|---|---|---|
| X:18-40,117-154,372-391 uses persistent mapping pointers. D:117-155 caches DOS mappings in a growing aperture. V:202-210 maps through VMM. T:34-63,98-114,131-194 releases temporary BDA, scan, RSDP and SDT-header views, releases the root and retained SDTs in WDM, and retains the root and accepted tables in legacy NT. O:478-501 maps through the NT adapter. DOS remembers 64 extents and aligns the end to a page without an overflow check. | PLATFORM NEED | Give firmware views acquire/release operations distinct from device register MMIO. DOS release ends a logical lease and reuses the mapping. Keep retained AML views valid until the last namespace reference is cleared. Preserve VMM mapping and NT lifetime policy in adapters. | Trace successful and failed map stages and logical/physical release on DOS, VxD and NT. Exercise reuse, extent exhaustion and rejection of an unrepresentable aligned end. |
| X:20-28 maps BIOS before the BDA even on an EBDA hit. T:98-114,131-141 maps BIOS only on a miss. | DRIFT | Adopt lazy BIOS mapping after checking the EBDA. | Compare map order for EBDA hit, miss and failed BDA view. Seed both locations to check first hit. |
| X:20-25 maps 2 bytes at 40Eh. T:131-141 maps 100h bytes at 400h, reads 0Eh/0Fh and releases the view. | DRIFT | Preserve the address, length and failure paths in each profile. | Grant only the two-byte view, then allow the wider view and fail the narrow request specifically. |
| X:24-28 tests starts with fewer than 20 bytes left in the scan view. T:106-110 requires a complete 20-byte candidate. | FIX IN ONE COPY ONLY | Use the complete candidate check in both profiles. | Place the signature at the last 16-byte slot and at the last slot that fits. |
| X:33-40 reads length by cast and accepts unchecked SDT contents. X:166-169 can dereference a failed RSDP remap, while X:127-128 guards it in the other path. T:28-63,146-149 uses byte loads, rejects zero and top-page starts before mapping, checks the whole SDT checksum and guards the remap. NT retains the checked header length, but its start guard leaves full-span overflow unchecked. 9x ordinal lookup can map a zero child header (FADT guards zero) and AML consumes the remapped body's length minus 36. | FIX IN ONE COPY ONLY | Share the NT checks. Verify the complete span and the actual lengths of returned views, and revalidate the length on the remapped header before taking a view. | Fail each map and vary the header/body length, checksum, alignment and backend limit. Compare zero root-entry and FADT targets and top-page starts. |
| X:125-132,166-170 selects one root. T:150-159 retries the RSDT if the selected XSDT cannot be mapped or fails its SDT checksum. | FIX IN ONE COPY ONLY | Retain RSDT fallback after rejected XSDT. | Valid RSDT with an unmapped, bad-checksum or unreachable XSDT. |
| X:24-28,127-143,166-177 and T:106-110,146-168 use only the first 20 checksum bytes, then trust the extended address fields of a 36-byte remap. Both ignore a trailing partial root entry and accept a root by mapping without checking its expected signature. Both skip high child addresses, including in the current NT x64 builds. | DRIFT | Validate v2 length and extended checksum before using XSDT. Validate root signature and entry alignment. A valid v1 portion can still lead to an RSDT if extended data is unusable. Keep the current physical-address ceiling explicit in the adapters. Apply to both profiles independently of the XSDT fallback difference above. | v1-only view, v2 bad length/checksum, wrong root signature, partial entry, XSDT with high and low entries. |
| X:182-184,380-385 reads DSDT32 even if the FADT is shorter than 44 bytes. T:89-95 guards that read. Both prefer a nonzero low X_DSDT with zero high word if at least 148 bytes are present. Neither retries DSDT32 after choosing an unusable X_DSDT. X treats the target as AML by position. T indexes a valid SDT of any signature and M:786-790 independently admits only DSDT/SSDT signatures into the namespace. | FIX IN ONE COPY ONLY | Share the short-FADT guard. Check the signature at the DSDT pointer and try the valid legacy pointer if the extended choice fails. | 43/44 and 147/148 byte FADTs, wrong-signature target including an SSDT through the FADT, unmappable X_DSDT and valid DSDT32. |
| X:137-152 is lazy signature/ordinal lookup without physical deduplication. X:157-199 rescans in root order, following FADTs and skipping failed body maps. X:372-391 starts with the first FADT's target, stops at the first failing SSDT ordinal and has 24 AML slots. T:65-95,164-182 indexes all valid SDTs, deduplicates physical addresses, skips bad maps and inserts the FADT target after its FADT within a shared 48-table cap. M:773-794 uses that inventory order. | DRIFT | Start with profile-specific iteration. Converge on a validated inventory with deterministic DSDT selection and DSDT-first namespace construction, explicit rejection/truncation and AML capacity independent of unrelated tables. Preserve required table-only lookup orders at their adapters. | Interleave SSDTs, several FADTs, duplicates, unreadable tables and unrelated SDTs. Check each profile's ordinal sequence, which table supplied a name, and overflow status at both limits. |
| T:65-95 recursively follows targets whose actual signature is FACP, bounded by physical deduplication and the 48-table cap. X:180-199,378-385 treats the first target as AML by position. | DRIFT | Preserve traversal in the old profiles and apply target validation as its own change. | FACP chain, repeated physical address and cap exhaustion. |
| X:120-132 retries a failed root lookup. X:157-170 rediscovers independently and X:372-391 latches even an empty AML cache. T:127-130 latches table initialization failure. | DRIFT | Keep first-attempt semantics in the migration profiles, then retry at host-selected lifecycle points and publish a generation with explicit inventory status. | Fail initial scan, restore the backing map and test repeated entry, then retry after generation invalidation. |
| 9x can latch short or empty AML inventory, and F:315-343 can publish Complete and probe. NT latches Done early, silently skips failed maps and drops excess tables; BusInventory exposes counts and mode-based fallback without completeness (T:65-82,127-174, N:1852-1871). | DRIFT | Track incomplete acquisition on both paths and suppress fallback when evidence is incomplete (0006 section 2.2.1). Keep native projections. | A failed header does not consume a 9x ordinal; a failed matching body does and can stop AML load. Check unreadable entries followed by valid ones, root failure, normal ordinal end and NT capacity loss. |
| X:372-391 has no AML reload. T:186-194 can reset and unmap the WDM table inventory, but M:773-799 only closes GPIO on AML shutdown and leaves cached pointers, flags and nodes. P:302 calls table teardown. | FIX IN ONE COPY ONLY | Carry the table reset through the namespace, region caches and request state before releasing any borrowed views. | Poison released table views. Close and reload a changed SSDT with the same paths and verify fresh values and balanced release. |

#### Static namespace and resources

| Difference and evidence | Class | Decision | Test that pins it |
|---|---|---|---|
| X:583-626,682-689,795-805,902-905,1138-1178 checks operand, frame, package and field-list bounds in the strict path. X:213-293,325-345,402-424,1463-1468 retains weaker legacy paths. M:237-253,488-543,552-753 can read a missing length byte, truncated field or operands against the enclosing scope instead of the local package. M:829-837,1180-1181,1348-1370,1443-1470,2155-2157,2217-2241,2459-2464 uses missing or synthetic operand ends in several readers. N:820-904 bounds complete raw names and needles where X:47-54 does not. | FIX IN ONE COPY ONLY | Carry bounds into every decoder, walker and evaluator using true table, package and object extents. Treat field bit counts as distinct from package byte extents. | Every prefix of representative names, length fields, strings, field lists, nested objects, operands and raw ID needles. Place extra valid bytes after a truncated nested object. |
| X:267-293,583-594,1138-1141 uses short ID strings, omits Ones in legacy Name integers, truncates legacy QWords and rejects nonzero high QWords for strict routing. M:1433-1460,2217-2242,2259-2280 handles 64-bit literals and Ones in evaluation, printable ID text and the first CID package element in enumeration. | DRIFT | Share typed decoding, check terminators and narrowing, and read all literal CID entries in canonical enumeration. Preserve width and display conventions in the compatibility wrappers. | EISA, short and long string IDs, CID match in the second slot, Zero/One/Ones and QWord with nonzero high bits. |
| X:228-249,402-424,642-672 uses last segments and bounded span collections in legacy queries. X:695,728-769 rejects caret underflow, and X:2011-2034 requires rooted text for strict routing and pads short segments. M:310-375,397-453 clamps excess parent traversal for binary NameString, while text ResourceSource rejects excess carets (M:2349-2383). The 64- and 65-byte internal buffers both fit 13 four-character dotted segments without a leading root character. XH:5-10,59-71 exposes 32-byte source fields. | DRIFT | Use bounded canonical paths and retain the actual declaring scope. Reject underflow, overflow and missing context for relative sources. Retain last-segment and short-output conventions only in compatibility projections. | Same final segment under two parents, rooted/relative/caret paths including separate text rejection and binary clamping, padded segments, 13/14 segments and source lengths at the old boundaries. |
| X:907-917,1085-1135,1856-1898 reports uncertain Scope binding and tracks aliases, collisions and span caps in ownership. M:456-482,559-635 binds Scope lexically and Alias against nodes already present. Redefinition can reuse a node and update metadata while retaining the original table pointer and type. | FIX IN ONE COPY ONLY | Import ambiguity checks. Resolve reopened scopes and forward links in bounded passes, detect cycles and keep each definition with its own table and span. Conflicting definitions deny ownership. | Reopened relative Scope across SSDTs, forward and cyclic aliases, duplicate definitions of different types with unequal offsets, span overflow. |
| X:822-1017,1636-1651,1703-1743 walks recognized If/Else bodies with branch provenance and records opaque or uncertain inventory where its checks find it. M:547-770 stops a TermList on Return/If/Else/While, skips many unknown terms by bytes and has no completeness result. | FIX IN ONE COPY ONLY | Use the 9x bounded TermList walk and preserve opaque spans and branch identity. Carry unknown inventory through admission. Discovery does not execute module-level code. | Recognized alternative branches, unsupported predicate, opaque package with a false Device pattern, and a real declaration following a bounded opaque term. |
| X:1779-1973 checks conditional, alias, opaque and duplicate property evidence, and withdraws trusted fixed ranges on potential CreateField mutation. M:2259-2316,2560-2592 checks currently indexed literals without that census. | FIX IN ONE COPY ONLY | Require a complete, unambiguous static proof before using a property to admit hardware. Preserve tentative candidates separately from resolved proof. | Competing _ADR/_CRS, property alias, deferred CreateField and literal buffer immutability case. |
| X:47-87 uses a 2 KiB backward HID heuristic, deduplicates address/source and upgrades the HID flag. X:325-345,1488-1500,1636-1744 also has raw literal IDs and legacy byte-pattern identification, with different 5/9-byte lookahead and child handling, and folds Scope extensions for ownership. N:865-954,1102-1178 finds the innermost raw Device and allows byte-pattern ID evidence. M:2386-2405 can visit ID-bearing Scope nodes, including plain scopes, and uses static IDs. | DRIFT | Share actual Device identity and attach Scope extensions with provenance. Preserve both raw hint profiles until their consumers converge. Indexed NT enumeration uses literal HID/CID data. | Nested devices, lookahead at a body tail, ID in a method or package, cross-table Scope extension, plain ID-bearing Scope and duplicate raw candidates. Include method-valued IDs and a supported ID only in the second CID slot. |
| X:296-323,1300-1333,1558-1632 scans device bytes with different child-skipping rules. X:1749-1777 returns the first exact-size fixed-memory range of a literal _CRS and rejects size beyond the initializer. M:2560-2592 accepts Byte/Word/DWord sizes and clamps to the payload. M:2595-2663 walks Buffer or String through EndTag and keeps up to eight nonzero fixed bases. | DRIFT | Use one framed template decoder. Carry size, flags, EndTag status and zero-base placeholders. Keep static ownership evidence distinct from generated _CRS and raw hints. Resolve trailing zero-fill semantics explicitly before changing literal acceptance. | Embedded descriptor-like bytes, nested child, short/oversize declared initializer, multiple ranges including zero base, String versus Buffer and incomplete EndTag. |
| X:1770 requires the nine-byte Memory32Fixed payload and valid flag byte. M:2647-2652 tests against the entire buffer and can use bytes outside the descriptor, with a one-byte-short boundary check. X:1617-1620 requires the GPIO pin word to fit, while M:2625-2646 can emit a GPIO with a default pin or missing source. | FIX IN ONE COPY ONLY | Validate the length and all offsets within the descriptor, including pin list and optional vendor data extents. A malformed record supplies no usable GPIO or memory resource. | Short descriptor followed by a valid one, last-byte boundary, out-of-range pin/source offsets and a valid pin zero. |
| X:58-85,296-311,1572-1613 applies the 200-byte payload ceiling and 10 kHz to 3.4 MHz range; HID scans accept 08h-77h and reject ten-bit mode, while generic dev_resources omits the mode check. N:1106-1174 checks revision 1/2 and the ten-bit flag, masks to seven address bits and classifies fast at 400 kHz. M:2612-2624 masks to ten bits and discards the mode flag; N:1627-1665 checks the first decoded address and speed. NT raw checks mode after masking to seven bits; evaluated NT masks to ten bits, drops address mode, checks candidate address and BadSource and uses speed only for Fast at 400 kHz (M:2612-2624, N:1106-1175,1627-1665). Preserve absent source separately from an explicitly bad route. | DRIFT | Retain the entire address, mode, revision, flags and speed in the decoder. Validate seven-bit HID admission separately and project legacy speed classes at the host edge. | Both revisions, payload and speed boundaries, ten-bit mode with a low address, reserved bits and 07h/08h/77h/78h. Compare raw and evaluated acceptance for ten-bit 002Ch, upper address bits, zero/extreme speeds and absent versus bad source; enforce descriptor-local validation before corrected admission. |
| X:73-83,307,318 can read beyond the descriptor. X:1588-1602 bounds the NUL and rejects missing, empty or oversized strict serial sources. N:1120-1152 skips an empty, unterminated or oversized raw source, with full path validation in the filtered resolve. M:2412-2438,2623-2624 distinguishes absent payload from bad source. N:1632-1639 falls back to parent after either literal or evaluated _CRS when the decoded source is absent. | FIX IN ONE COPY ONLY | Use bounded source decoding everywhere. Report absent, malformed and unresolved separately. Keep implicit parent in the NT compatibility policy. In the converged policy require an unambiguous parent and explicit permission for the fallback. | Absent, empty, unterminated, truncated and overlong sources; a good relative path and literal/evaluated no-source cases. |
| X:1596-1612 keeps four path/address pairs and four address alternatives, with only the first bus/speed. H:310-392 requires agreeing routes for ownership. M:2612-2624 retains four serial descriptors, and N:1627-1669 picks the first. N:1039-1069,1479-1599 merges by route/path/address when filtered, more loosely otherwise. N:1486-1493 can preserve the raw register count while restoring only register zero. | DRIFT | Keep alternatives with template and speed provenance, and keep evaluated selection explicit. Converge admission on full identity. Fix enrichment to retain the entire vetted raw register list when required. | Two addresses on one controller, same address on two routes, same route with different speed, fifth alternative, and enrichment of four raw hints. |
| X:312-319 keeps four GPIOs with pin/pull/type. X:1614-1630 emits the first usable rev-1 interrupt hint with raw flags. X:1336-1361,1414-1436 counts Extended Interrupt entries or returns a first vector. M:2625-2646 keeps eight GPIO entries, accepts revision <=2, derives level/polarity/sharing and returns source fields including the last segment. It has no Extended Interrupt result. N:1688-1702 selects first interrupt and first I/O reset hint. | DRIFT | Expose validated GPIO flags, pull and bounded pin arrays and Extended Interrupt metadata in the common decoder. Leave pin and interrupt use to the controller. | Multiple pins and connections, pull and flags variants, revision 0/1/2, multiple interrupt vectors, caps and no-claim polling. |
| In strict mode X:1588-1602 rejects an unterminated or oversized serial source, while X:1614-1629 clips a GPIO source and supplies a NUL even when the source is unterminated. | DRIFT | Keep this GPIO projection for legacy replay; admit only validated source strings under canonical policy. | Compare unterminated and oversized sources of both descriptor types and the resulting GPIO resolution. |
| X:90-114,157-199,443-485,494-564,1438-1474 gives first-match FMCN/SSCN triplets narrowed to u16, a raw DWord/QWord-low global integer (including SBRG access), decimal-string UID, and literal property/package helpers. M:1265-1317,2440-2530 offers generic packages, indexed global Name evaluation by final segment and GPIO UID integer/buffer coercion, with no direct timing or _DSD key helper. The GPIO adapters also apply different SBRG alignment/width checks (src/i2c/i2chid/gpio.c:88 and src/i2c/i2chidnt/gpio.c:104). X:1383-1412 also accepts a literal Name or trivial Return where M:2137-2197 can evaluate a general method. | DRIFT | Keep live timing, SBRG, GPIO and legacy constant/property queries as checked accessors. Scope canonical queries and make integer narrowing and UID conversions explicit. Check callers before retiring compatibility exports. | Duplicate and partial timing packages, QWord SBRG, decimal-string and buffer UID, property keys in unrelated objects, package-prefix count and constant versus computed return. |
| X:1484-1554 finds a 16-byte HID UUID, then an Arg2 comparison, temporary or helper operand, with literal, named and byte-field lookup. FFFFh means unknown. N:958-1001 keeps up to four nonzero raw literal returns with adjacent deduplication and no UUID check. N:1433-1476 calls _DSM with actual UUID, revision 1, function 1 and an empty package, accepts integer or first package element convertible from integer or buffer, and rejects zero or values above FFFFh. | DRIFT | Keep separate typed result validity and legacy hint provenance, including original sentinel behavior at the edge. Isolate any live hint read from static ownership. | UUID match and mismatch, helper and Name fallbacks, adjacent/nonadjacent duplicate returns, field hint, empty package, zero, FFFFh and overflow. |
| X:1187-1333 infers CreateDWordField/Store fixups from up to four last-segment spans and can use SystemMemory NVS. It ignores zero/all-ones replacement values. M:1147-1221,1951-2004 updates supported dynamic named buffers and can miss firmware that patches a static RBUF. W:299-329,607-631 uses a separate PSAT pattern for controller power. | DRIFT | Preserve the legacy fixup as a bounded hint with an explicit read grant. Define supported evaluation buffer ownership and mutation, with generation-local state. Keep PSAT writes at the controller edge. | Static RBUF and dynamic buffers, zero and all-ones fixups, same segment in two scopes, denied NVS read and PSAT outside its assigned window. |
| X:1978-2050, W:410-447 uses literal ancestors and identifies a direct, verified bus-zero PCI root. M:2259-2383 can use _BBN and walk segment-zero PCI bridges via config reads, and rejects duplicate reverse BDF matches. N:1153-1165,1180-1245,1295-1302 uses routes and assigned windows. | PLATFORM NEED | Share route evidence and topology calculation. Preserve bus-zero and bridge coverage as profiles until validated on the host. The controller confirms claim and assignment before use. | Direct root, nonzero _BBN, bridge with bad header or bus numbers, duplicate BDF and a correct route outside the assigned window. |

#### Evaluation and host policy

| Difference and evidence | Class | Decision | Test that pins it |
|---|---|---|---|
| X:1145-1244,1515-1519 uses byte-aligned SystemMemory idioms, limited chained base resolution and fixed dword or byte reads, without enforcing declared region length. M:488-543,817-845,878-1062 resolves and caches region terms and supports byte-aligned fields through 64 bits over memory, ports, PCI and GPIO. IndexField reads write the index first. M:502-519,729-736,986-1015 skips named GPIO connections and BankField and supports a subset of inline connections. | DRIFT | Use checked offsets, field width, region extent and generation-local resolution. Treat an index write as a write for admission. Return unsupported for unimplemented field forms. | Declared region one byte too short, chained and cyclic regions, bit misalignment, bank/named/inline connections and IndexField in a read-only request. |
| M:986-1015 selects the first decoded pin plus BitOff / 8, writes the low bit and projects unavailable GpioGet to zero. A void GpioSet can also yield AML_OK despite a failed write. | DRIFT | Preserve those field semantics in the NT profile while retaining typed pin arrays and backend status internally. Validate retained AML and target pins against generation and grant at access. Corrected AML projects denial or failed access as evaluation failure; NT BusGpio uses NOT_READY after revoke, DENIED for policy and ERR for access failure. | Multiple pins, selecting the second pin versus the legacy first-pin offset, non-byte-aligned offsets, low-bit writes and unavailable versus low level. Force grant loss after pin resolution and fail a reset write after Open. |
| X:1241-1243,1515-1519 issues volatile dword or byte reads. M:929-955 emits bytewise MMIO and a dword port fallback for any transfer wider than a word. M:1020-1062 masks a read but writes the selected transfer without preserving neighboring field bits. | DRIFT | Keep observable legacy widths for parity. Require explicit supported widths, alignment and update behavior in the converged dispatcher. Reject an unsupported update or width before access. | Width-sensitive register fake, crossing page, port request wider than a dword and sentinel neighboring bits on a partial-field write. |
| X:1205-1244,1515-1519 has broad last-segment field access. W:619-631 separately confines owner-mode PSAT, whereas W:299-329 is the legacy path. M:847-1015,2165-2179,2537-2557 can intersect nested restrictions, latch denials, constrain SystemMemory to approved ranges, forbid restricted SystemIO and validate PCI BDF, extent and header writes. An unsupported region space fails before evaluating its operands. Some checks are conditional on a restriction being active. | FIX IN ONE COPY ONLY | Carry NT's scoped authorization and its blocked outcome across both families. Require explicit policy even for a compatibility request, then apply the common checks to every runtime read and write. Carry PSAT confinement into the legacy adapter. Apply nested restrictions to the exact access interval. | Allowed and denied ranges, wraparound, foreign controller, header write, port denial, unsupported space with a side-effecting base, nested read-only query and no backend call after denial. |
| X:822-862,866-1017,1249-1277 skips recognized predicates including Concat/Mod layouts, walks branches and infers selected stores. M:1193-1234,1433-1814,1817-2131 has typed values, targets, arithmetic, shifts, comparisons, method calls, control flow, dynamic Name/Store, inc/dec and CreateField forms. Namespace Name stores can be ignored. ToBuffer is pass-through, Index returns by value in the supported path and reference tests are approximated. M:192-209,1496,1569,1586,1612 converts buffers through at most eight bytes and some failed integer conversions yield zero in computations. X:1532-1535 compares all literal UUID bytes. | DRIFT | Keep the NT subset optional. Record exact supported operators and typed conversions. Implement typed comparison before depending on interpreter UUID discrimination, and report unsupported side effects or targets explicitly. | UUID pair with identical first eight bytes, failed conversion and target, named buffer mutation, local versus namespace Store, return, branches, loop and 64-bit arithmetic. |
| X:1133-1135 recognizes the _OSI operand count only. M:1699-1700,1748-1788 returns Timer in 100 ns units from milliseconds, _REV=2, _OS_='Microsoft Windows NT' and an _OSI list through Windows 2015 plus Extended Address Space Descriptor. M:14 describes a narrower profile than the code implements. | PLATFORM NEED | Supply firmware personality and clock through the host profile and ops. Keep the NT list as implemented for parity. A static build needs no synthetic OS values. | _OSI true and false strings, exact _OS_/_REV values and Timer conversion including backend clock wrap. |
| X:866-1017 performs structural skips without waits. M:1717-1731,1817-2101 clamps Stall to 1000 us and Sleep to 200 ms per call, treats Notify and Release/Signal/Reset as no-ops, and simulates successful Acquire/Wait. | DRIFT | Preserve the existing traces first. Budget aggregate execution and elapsed waits in opt-in evaluation. Give unsupported synchronization an explicit outcome when needed for correct execution. Host serialization governs entry only. | Fake clock and ordered delays below and above both clamps, cumulative wait exhaustion, and event/mutex op results. |
| X:368-370,691-725,1003-1017,1703-1744 has fixed table, depth and scratch limits and can expose incomplete evidence. M:25-84,456-482,547-553,1265-1317,1889,2103-2180 has a 3072-node cap, 96 dynamic names, 48 buffer fields, 4096-byte buffers, up to 64 parsed package elements, method depth 0 through 12 and a per-While 200000 iteration threshold. M:1176,1433,1817,2148 leaves other recursion unbudgeted. M:160-188,1297-1315,1665-1666,1923-1928,2116-2118 has partial value or error paths, including ignored argument-copy failures. NT distinguishes absent, ordinary failure and policy denial at evaluation entry (MH:44-48). | FIX IN ONE COPY ONLY | Carry explicit incompleteness into indexed builds. Add aggregate step, nesting and live-allocation budgets, including alias, field and expression descent, and deterministic cleanup. Preserve separate missing, failed and blocked results when projected to callers. | Fill each cap, exhaust work in nested short loops and nested packages, cycle in references/fields, and fail each allocation with a live-allocation and result-status trace. |
| D:117-155 and V:202-210 supply physical bytes, while O:478-501 uses NT bus translation and noncached mappings. X:372-391 and M:773-794 build private firmware views from those bytes. P:245-267 gives NT WDM controller ownership and resource information. | PLATFORM NEED | Keep acquisition and translation in the adapters, and construct the ACPI inventory in the core. WDM resource grants remain host facts. | Replay the same physical bytes on both adapter models and vary only WDM resource assignment to check that ownership changes independently. |
| src/host/9x/core/corent.c:19-76,103-112,146 and src/host/9x/vxd/pnpin.c:41-45, src/host/9x/vxd/pnp.c:695-745 handle all-owner legacy and managed PCI/firmware starts. N:1731-1765 scans after NT PCI inventory, src/host/nt/img_all.c:27 enters the legacy path, and P:225-302 assigns active WDM resources, publishes children. On surprise removal the image stops controllers and releases tables before WdmBusOff withdraws the child PDOs (wdmmain.c:124-134,275-289,345-357; wdmbus.c:66-84). | PLATFORM NEED | Keep enumeration entry, PnP assignment, peer exclusions, child lifetime and transfer revocation in I2C and host glue. | Event and map traces for legacy boot, PCI/firmware owner arrival, missing or revoked grant, WDM child removal and table release. |
| W:198-199,299-329,410-447,568-581 uses timing patterns and selects a controller through static PCI or fixed-window evidence, with legacy NVS fixups. H:256-282,310-392 tries address alternatives. N:1084-1302,1520-1526,1602-1644 mixes raw controller/resource discovery with static _CRS then a dynamic read-only query before controller selection. M:773-790,2247-2257 and N:1709-1717 tie the NT indexed path to I2cHidAml. | DRIFT | Keep static discovery available in the common build with execution off. Preserve the NT switch behavior in the migration profile. Apply independent ownership checks to any evaluated resources. | Execution disabled, literal versus dynamic _CRS, no route, and a dynamic query attempting controller-specific I/O before selecting a controller. |
| X:1383-1412,1675-1744 and H:128-245,256-282 rely on hints and HID transactions without evaluating _STA. N:1645-1686 starts with present status 0Fh on an absent or ordinary failed _STA query, drops the evaluated candidate on absent bit or denial, and leaves the register unknown on ordinary _DSM failure but rejects the evaluated candidate on AML_BLOCKED (N:1675-1686). Raw retention/rejection differs with filter mode (N:1530-1599). | DRIFT | Preserve caller decisions for missing, unsupported, denied and explicit absence. Keep evaluated results and raw reconciliation in the I2C adapter. | Missing, failed and denied _STA/_DSM, clear present bit, malformed result and the corresponding raw and live probe traces with filtering on and off. |
| W:299-329,607-631 can clear PSAT power bits and wait; H:128-245,510-570 uses HID protocol and shutdown. N:1370-1428,1781-1806,1928-1933,2008-2044,2145-2161,2316-2318 can run private power methods. WDM suppresses controller _PS0/_PS3 when acpi.sys is present or absence is uncertain, while HID power remains private for AML candidates. WDM rejects _INI (N:2017-2018 and src/i2c/i2chidnt/i2chid.c:288-316). Legacy HID asks for optional _INI before first _PS0. | PLATFORM NEED | Keep power scheduling and method admission in the controller and host. Constrain PSAT writes and keep WDM and legacy power policies as specified in record 0004 section 5.2. | Startup, sleep, wake and failure trace for DOS/VxD, NT legacy and WDM with acpi.sys present, uncertain and confirmed absent, including _INI suppression and optional absence. |
| X:443-485,1300-1333 and src/i2c/i2chid/gpio.c:88,124-145 supply 9x GPIO metadata and mapping. H:128-245 uses the interrupt hint while polling. M:986-1015,2470-2536 and src/i2c/i2chidnt/gpio.c:181-206,295-405 resolve AML GPIO, including nested read-only metadata queries. P:255-256 provides WDM claim hooks. X:691-694 assumes serialized task/event entry, F:285-299 uses short IRQ masking for probe admission, and N:16-25,1724,1931-1933,2020-2042 uses event locks in production legacy NT and WDM. Only USB_HARNESS builds can use no-op lock macros. | PLATFORM NEED | Keep claims, mappings, poll and interrupt lifecycle in the adapters. Resolve metadata in the core before GPIO dispatch and intersect its read-only policy. Evaluate in serialized task/passive context with a permitted wait service. | Fake claim granted/refused, nested denial, poll fallback and release order. Assert that neither evaluation nor sleep executes while running in an IRQ or holding the admission critical section. |
| H:281-294 suppresses legacy usual-address scanning if any HID candidates exist. H:355-427 gates owner fallback on inventory certainty and attachment. F:302-358 has an independent inventory output cap, probes only an eligible bus without a described device, and marks BUSY or not-ready incomplete. N:1039-1054,1479-1501 silently drops excess raw and AML candidates; failed acquisition can still reach legacy fallback (N:1745-1777,1852-1871). N:1530-1599,1731-1767,2008-2042 tracks denied versus ordinary failures and has per-target/filter fallback rules. | DRIFT | Supply separate inventory completeness, output counts and reason codes. Before the first affected binding, carry acquisition failure, incomplete entries and candidate loss through both existing scanners into the 9x probe decision and the NT Open check in 7.2. Keep output capacity separate from discovery completeness. Map native 9x/DOS BUSY (-3) and NOT_READY (-2) to logical NOT_READY (-23) with the no-byte-issued flag, and ordinary -1 to ERR (-21) (10.5). | Full output array with complete discovery; raw and evaluated overflow; incomplete entries; successful empty scan versus acquisition failure; described but rejected HID and busy buses. Check whether each path issues a probe. |
| src/common/winusb9x/pci.c:209-230 reads MCFG by signature/ordinal. src/smbus/smbtpnt/smbtp.c:310-346 uses indexed NT table views for its pad-ID scan, which belongs with the pad client. | PLATFORM NEED | Provide table-only linkage for MCFG and compatibility enumeration for consumers of table bytes. Keep pad-ID extraction with the input client as it moves to rdc-winhid. | MCFG with AML omitted, and the existing pad fixture against equivalent indexed table views where the client still consumes them. |

### 6.3 The core

The internal header sits with the core and uses the types from
`include/plat_types.h` and the ops contract of section 5. The bus ABIs
stay in their thin layers. The same C89 sources build with Open Watcom 2
(wcl386, flat 32-bit), MSVC 6 /TC for the NT 3.1-4.0 kernel, and host gcc.
Use declarations before statements and fixed-width types from the
compiler header. Keep byte loads explicit for firmware bytes and use the
platform access callbacks for device registers. The build uses no OS
headers, OS calls, C99 integer headers, inline functions or designated
initializers. Check the production link maps for structure copy/clear and
64-bit shift, multiply and divide helpers, including the dependency
avoided by the software divide at M:95-113.

| File under src/core/acpi | Responsibility |
|---|---|
| `acpi.h` | Private source-level interface for the caller, with context sizing, profiles, diagnostics, views, results and request policy. |
| `acpi_internal.h` | Shared checked spans, namespace evidence and internal request state. |
| `tables.c` | Firmware view acquisition, RSDP and root selection, SDT validation and ordered table inventory. Links by itself for table-only consumers. |
| `aml_decode.c` | Bounded literal, PkgLength, NameString, EISA ID and structural operand decoding. |
| `aml_namespace.c` | NT namespace and path base with the 9x bounded walker, streaming and bounded indexed access to the same term evidence, static properties, scope resolution and PCI route proofs. |
| `resources.c` | Framed template decoding, descriptor-local bounds and typed resources with source and alternative provenance. |
| `discovery.c` | Static inventory and compatibility discovery/hints using the shared decoders. Static evidence and optional live hint reads have separate entry points. |
| `aml_eval.c` | Optional NT-derived typed values, method frames, limits, execution and release. |
| `aml_region.c` | Optional evaluator field dispatch and checked live-read services for legacy hints, separable at link time. Address arithmetic, policy intersection and blocked propagation live here. |
| `test/` | Synthetic firmware and AML vectors, fake ops, profile traces and fixture runner. |

Callers provide the context storage and alignment declared by the private
header and own its lifetime. Large scratch and evaluator workspaces can
come from ops allocation within caller-selected limits. All mutable state
belongs to the context or an individual request, including table, region
and namespace caches, limit counters and compatibility scratch. The
host serializes entry. No locks are taken in the core and ops do not
reenter it. GPIO metadata lookup that currently recurses via
`GpioResolvePin` moves before dispatch to the GPIO callback
(M:1006,2470-2536, src/i2c/i2chidnt/gpio.c:295-405).

~~~c
int acpi_open(ACPI_CONTEXT *ctx, const PLAT_OPS *ops, void *host,
              const ACPI_OPS *ext, void *ext_host,
              const ACPI_PROFILE *profile, const ACPI_LIMITS *limits);
int acpi_load_tables(ACPI_CONTEXT *ctx);
int acpi_table_at(const ACPI_CONTEXT *ctx, plat_u32 index,
                  ACPI_TABLE_VIEW *view);
int acpi_table_find(ACPI_CONTEXT *ctx, plat_u32 signature,
                    plat_u32 ordinal, ACPI_TABLE_VIEW *view);
void acpi_table_release(ACPI_CONTEXT *ctx, ACPI_TABLE_VIEW *view);
int acpi_build_namespace(ACPI_CONTEXT *ctx);
int acpi_inventory(ACPI_CONTEXT *ctx, ACPI_INVENTORY *inventory);
int acpi_resolve_source(ACPI_CONTEXT *ctx, const ACPI_SOURCE *source,
                        ACPI_ROUTE *route);
int acpi_static_value(ACPI_CONTEXT *ctx, const char *path,
                       ACPI_VALUE *value);
int acpi_static_property(ACPI_CONTEXT *ctx, const char *path,
                          const char *key, ACPI_VALUE *value);
int acpi_static_crs(ACPI_CONTEXT *ctx, const char *path,
                     ACPI_RESOURCE_LIST *resources);
int acpi_decode_resources(const plat_u8 *bytes, plat_u32 length,
                          ACPI_RESOURCE_LIST *resources);
int acpi_read_hint(ACPI_CONTEXT *ctx, const ACPI_HINT *hint,
                   const ACPI_POLICY *policy, ACPI_VALUE *value);
int acpi_eval(ACPI_CONTEXT *ctx, const char *path, const ACPI_VALUE *args,
              plat_u32 count, const ACPI_POLICY *policy, ACPI_VALUE *value);
void acpi_value_release(ACPI_CONTEXT *ctx, ACPI_VALUE *value);
int acpi_begin_close(ACPI_CONTEXT *ctx);
int acpi_finish_close(ACPI_CONTEXT *ctx);
~~~

A table view contains signature, physical address, byte span and
generation. An acquired read-only view stays valid until released.
Retire the generation only after all view leases drain. Internally a stored definition names its table and
bounded offsets. A source carries the declaring scope and descriptor
provenance. A route carries canonical identity, resolution status and
BDF or firmware window evidence. Route PCI reads, where enabled, use the
PCI ops. Inventory reports written count, total candidates observed and
completeness independently. Resource output retains flags, alternative
and source status and distinguishes malformed data from an absent
resource. Status distinguishes missing, ambiguous, incomplete,
unsupported, malformed, exhausted and denied. The output ownership and failure rules below apply to all profiles.

Use section 5 ops for allocation,
event logging, time, delay, ports, MMIO map and width-specific access,
and PCI configuration. ACPI adds read-only physical-view acquisition
and release, and a GPIO operation that accepts resolved controller and
pin data. The caller supplies a policy with owner identity, allowed
spaces and operations, exact range grants and optional routed BDF.
Nested policy intersects previous permissions. Denial latches to the
outer request. Backends return access status separately from register
value or pin level. The static evidence path needs firmware views and
may request read-only PCI topology evidence. Legacy hint reads go
through a separate bounded read policy, and only authorized evaluation
dispatches firmware writes or waits. Keep GPIO claims and device
lifetime outside the interpreter.

Table views borrow an inventory generation. Static value lookups return
copies into caller-provided storage with explicit capacity and required
size. Resource arrays use caller capacity and report written and total
counts. On failure clear the published output and release partial
allocations. Evaluator trees own their allocated bytes and remain valid
across calls until released through their allocating context. Borrowed
namespace pointers stay internal. Begin close marks the generation retiring, publishes that state to consumers and refuses new work. Release calls remain admitted under the same serializer. Finish returns pending while active calls, views or results remain, then frees retained storage and returns success. Finalization that must wait for view or result release runs outside WdmLock and the entry gate, including when image shutdown begins under WdmLock. Reload uses the same protocol before open. Forced loss invalidates hardware access immediately and leaves software release callable.

For 9x compatibility, mutable table_find lazily discovers and caches the root, retries a failed root lookup and maps selected bodies only. Keep NT eager indexing in load_tables. The tables-only profile requires physical-view acquire/release and can omit evaluator/GPIO callbacks. Cache evaluated region operands within one request and authorization only; cache across requests only proven policy-independent constants. Test cold and warm evaluation under distinct grants and after revocation with a region operand reading another field.

For compatibility, a view can describe an in-bounds SDT whose checksum
failed, so legacy 9x signature/ordinal lookup can return it. NT retains
checksum rejection. Record the filter-off NT SystemMemory access
(M:914-929), including its omission of the region length and scoped
range checks. Permit the old policy on live paths only after exact-span validation
and explicit access authority. Expose only the authorized bytes even
when mappings are page-granular. Keep unsafe historical accesses in
fake replay. Approve and test each live delta in a separate preparatory
commit before the first affected handover or extraction (question 23).

### 6.4 The thin layers

| Host | Responsibilities and limits |
|---|---|
| `src/dos` | Keep the resident loader, XMS backing, A20 and raw/VCPI transition to the 32-bit flat image, DOS memory pool and physical aperture (src/host/9x/dos/winstor.asm:499-607,1440-1468,1891-1967 and D:117-155). Windows 1.x-3.x real/standard mode uses the DOS core, with standard mode preserving the resident instance (record 0006 section 4.3). Keep the 16-bit entry and 32-bit core boundary. The current V86 path requires VCPI, and the flat core requires a 386-class CPU (winstor.asm:375-379,1261-1272). The static profile handles discovery at a serialized entry. The DOS timer/idle path can poll with interrupts disabled (winstor.asm:1061-1080), so it provides no sleep or evaluator entry. Reuse mapped views across Windows hand-back where still valid and reacquire evidence at the host's safe lifecycle point. |
| `src/vxd` | Keep VMM mapping, page/window ownership, PnP grants and deferred event dispatch (V:184-210, src/host/9x/vxd/pnp.c:695-745). Windows 3.x 386 enhanced mode hands over from DOS to PLAT.386 under record 0001 sections 4-5, with a distinct context and the DOS core suspended. The V86 interface from record 0006 carries bus services. PLAT.386 and PLAT.VXD link the static profile by default. Keep boot/legacy and managed-owner policies at their entry points. Method evaluation, if built, requires an explicit policy and a serialized event context outside interrupt and VMM critical sections. |
| `src/nt` | Keep MMIO translation/mapping, width-specific device accesses, port operations, time and nonpaged allocation (O:270-331,466-508), and HAL or serialized CF8/CFC routing (O:343-426). Retain the legacy NT features and imports and the WDM passive lock, assigned windows, resource revocation and acpi.sys decisions. Keep optional method scheduling and legacy configuration in the I2C driver. A controller stop retires that controller. The WDM image owns shared firmware inventory and its restart policy. See the shutdown contract below. |

The current 9x walker uses 192 bytes for 24 pointer/length pairs and
about 9 KiB for its six static walker/term pairs on flat x86
(X:368-370,702-725,1087-1088,1640-1641,1711-1712,1861-1862,
1931-1932,1988-1989). Each walker has 17 frames. This excludes smaller
globals, stack and mapped firmware. NT reserves approximately 492-504
KiB for 3072 NODEs at an estimated 164-168 bytes per NODE on x86,
depending on alignment (M:25-68), plus 768 bytes for 48 x86 table
records (T:11-15, src/common/winusbnt/acpi.h:8-13). The node array
is static even when I2cHidAml is off (M:63,773-784). An NT method frame
takes about 14-16 KiB from the heap on x86, and the maximum 13 active
frames retain about 185-207 KiB before value copies and temporaries
(M:71-84,160-188,2103-2131, MH:33-42). These are layout estimates to
verify in the production builds.

The DOS core has a 1.5 MiB shared pool, a 24 KiB flat stack and a
16 MiB mapping aperture (src/host/9x/dos/winstor.asm:1891,1961-1967,
src/host/9x/dos/dosent.asm:49, D:117-155). The aperture grows in 4 MiB
increments using page-table allocations from the pool and caches 64
mapping records. This is a virtual window, with separate pool and image
costs. Use streaming bounded static evidence for the default DOS/9x
build and omit evaluator code, node array and method frames from that
build. Large workspaces require explicit on-demand budgets. Measure
code, data and BSS, resident segments, worst-case stack, pool high-water,
aperture and mapping-entry use, and DOS image placement before enabling
any evaluator variant. Preserve the table-only footprint for consumers
such as MCFG. Keep NT bounded as well, including kernel stack and
nonpaged memory, and retain the existing build entry points.

The WDM image owns the shared ACPI inventory and AML context. Per-device
stop at P:147-158 retires controller resources. Image shutdown at
P:289-302 closes GPIO and claims and calls AcpiShutdown. Its AmlShutdown
currently leaves initialized namespace nodes and their table-backed
pointers intact (M:42-68,773-799). Preserve the image stop and reboot
requirement after controller surprise removal (wdmmain.c:275-289,345-357).
Coordinate clients first on orderly shutdown under 10.1. Forced
shutdown invalidates hardware access before outstanding software
references drain. Use the pending close in 6.3 for shared inventory
and finalize after the last release. Test forced shutdown with an
unrelated controller, a held child reference, view and result. Verify
zero late hardware access, lock-safe release and the restart gate
separately from reopen with fresh tables (question 26).

### 6.5 Tests for the subject

Keep current fixtures and assertions unchanged at the adapter boundary.
Change staging, includes and fake-op bindings as needed so the suite
exercises the production core. The NT evaluator and ownership harnesses
use /TP for their harness build (src/host/nt/test/hosttest.py:52-69).
Also link the production core as C89 with both production compiler
configurations and host gcc. A C++ harness build gives no evidence of
MSVC 6 /TC compatibility.

| Existing suite or vectors | Carry forward |
|---|---|
| `src/i2c/i2chid/test/acpitest.c:1-29` and `src/host/9x/test/modtest.py:151-206` | Keep the raw AML input, TPD0/TPD1 identity, alternate addresses, descriptor hint, GPIO and non-HID negative checks. This fixture starts with AML bytes. |
| `src/i2c/i2chid/test/resolvetest.c:15-63,133-489,528` and `src/host/9x/test/modtest.py:209-244` | Keep the owner, duplicate, Scope, speed and Scope-HID fixtures and constructed namespace cases. They exercise lookahead, uncertain definitions, routes, windows, PSAT confinement and retired resources. |
| `src/i2c/i2chidnt/test/taml.c:22-116,213-405,468` | Keep injected SSDT and fake hardware vectors for _STA, conditional _CRS, _DSM, power, paths, loop/arithmetic, allocation failure, nested policy, unsupported regions, cross-page mapping and GPIO claims. Its fake table accessor bypasses physical table acquisition. |
| `src/i2c/i2chidnt/test/ti2cown.c:342,502,569-1045` | Keep raw/indexed reconciliation, full and relative paths, guarded access, BAR/region ownership, power and claim rollback on actual AML/controller code. |
| `src/i2c/i2chid/test/ownertest.c` and `i2cif_test.c` in the same folder, `src/host/9x/test/tvxdi2c.inc:34-35`, and `src/i2c/i2chidnt/test/ti2cbus.c`, `i2c_test_power.c` and `i2c_test_start.c` in the NT test folder, plus `src/host/nt/test/ti2cprovider.c` | Retain flat consumer and bus checks for incomplete inventory and claims. The NT fixtures cover native bus lifetime and PM gating, controller reset, power and fallback probing, pending-read drain, retained target references, startup inventory and legacy provider dispatch. Harnesses that stub AML or scan results continue as integration tests at that boundary. NT input reporting and client integration checks belong with winhid. |

Add a shared runner with fake byte views, width-aware register
callbacks, PCI topology, deterministic time, access grants and allocation
failure injection. Give each ledger row its trace assertion. Where
existing fixtures already supply an input, reuse its bytes. New vectors
include the following.

1. Wrap AML fixtures in byte-exact SDTs and exercise physical BDA and
   EBDA discovery, RSDP v1/v2, root and FADT fallback, MCFG without AML,
   ordering and malformed table rejection. Count acquired and released
   views through every injected failure and close/reopen.
2. Compare canonical identity and completeness for truncation at every
   prefix of selected streams, bounds on NameString and paths, duplicate
   and conditional definitions, forward aliases and cycles, Scope
   extensions, mutation evidence, and overflow independent of output
   capacity. Add exact descriptor boundaries, serial mode and speed,
   multiple GPIO pins, extended interrupts and alternative templates.
3. Compare result kind and value tree for methods and static constants.
   Include UUID discrimination, buffers, region bounds, explicit access
   widths, nested denial, IndexField writes on read, cumulative work and
   time limits, and cleanup after failure. Check that static ownership
   scans produce no device MMIO, port or GPIO operations.
4. Record normalized table order, provenance, selected routes, flags,
   statuses, and ordered register, probe, delay and release events from
   each old path and its common-core profile. Serialize named fields;
   struct padding and pointer values are outside the trace. Check the
   adapter action sequence with identical grants and with deliberate
   host policy differences. Production link maps and guest observations
   supply memory and real mapping evidence beyond the host traces.

### 6.6 Decisions needed

1. Firmware personality for the evaluator. (a) Recommended: retain the
   current NT 64-bit evaluation and _OSI answers in its compatibility
   profile. Decide explicit answers for an opt-in DOS or VxD evaluator
   only after measuring it and comparing the affected branches on
   firmware fixtures. (b) Adopt a revision-aware integer width and a
   smaller synthetic OS profile across evaluation builds once fixtures
   show the resulting branch choices and values.
2. Resident and working memory limits for evaluation. (a) Recommended:
   keep DOS and VxD release builds static until production link, pool,
   aperture, stack and safe-wait measurements establish separate caps
   for each host. (b) Approve an opt-in indexed evaluator on a specific
   VxD or DOS configuration with a measured bounded allocation and
   defined failure behavior, and retain the streaming release default.
3. Firmware grants beyond assigned controller windows. (a) Recommended:
   admit only a validated controller window or a specifically verified
   read-only NVS interval needed by a supported hint. Leave incomplete
   discoveries unresolved when no such grant exists. (b) Approve an
   explicit board-specific list of additional read-only windows with
   fixture and guest evidence. The host lock serializes this driver.
   Firmware and acpi.sys can still access shared registers independently.

## 7. I2C controller, GPIO and the HID-over-I2C wire

### 7.1 The two copies compared

W refers to `src/i2c/i2chid/`, N to `src/i2c/i2chidnt/` and WA to
`src/common/winusb9x/acpi.c`. Line references describe the tree before
the per-OS move. DOS and Windows 1.x-3.x real/standard mode use the legacy
flat host path. The Windows 3.x enhanced-mode PLAT.386 path uses the VxD
host. Records 0001 sections 5 and 13, 0002 section 5, 0004 sections 2 and
5, and 0006 section 2 define the existing resource and client contracts.

| W | N | Correspondence |
|---|---|---|
| dwi2c.c:65-98 `rd/wr`, `bus_read/write`, `enable` | i2cctrl.c:365-367, :433-458 `RD/WR`, `DwDisable`, `DwSetup` | Same 32-bit DW registers and enable-status bit. Access guards, retries and setup differ. |
| dwi2c.c:105-228 `lpss_mhz/lpss_gen/scl_count/bus_init` | src/i2c/i2chidnt/lpssids.h, src/i2c/i2chidnt/dwi2cids.h:3-20, i2cctrl.c:397-427, :590-645 `LpssClock/IsOldLpss/Count/DwReset/DwInit` | Modern PCI ID/clock pairs and old PCI IDs correspond. Count uses the same nearest-integer MHz*ns/1000 minus adjustment with floor 8. Component signature, FIFO field decode and hold-version threshold agree. Reset and choices of timing differ. |
| dwi2c.c:231-548, :561-681 `bus_start/acpi_bus/resolve/independent/owner_bar`, slot, identity and retire helpers | i2cctrl.c:209-364, :648-784, :1070-1342, :1504-1518, :1781-1816, :2224-2344 | Both identify controllers by a PCI function or firmware window, check the signature, and put a PCI function in D0. The range brokers, routing rules, mapping lifetime and restoration paths differ. |
| dwi2c.c:685-759 `bus_xfer/i2c_xfer` | i2cctrl.c:460-589, :1836-1849, :1958-2004, :2076-2101 | Same DATA_CMD byte/read encodings, RESTART on the first read of a combined operation, STOP on its final command. The FIFO pumps, error paths and split-phase support differ. |
| WA:1675-1760, :2011 and W i2c.c:252-319, :355-427 | i2cctrl.c:787-1303, :1348-1717 `AcpiScan/AmlScan` and candidate helpers | Both derive address, controller route and HID descriptor hints from firmware. NT has both a raw scan and a restricted evaluated path. Section 6 owns the ACPI decoding and execution contracts. |
| gpio.c:65-228 `sbreg/port_id/ctl_get/comm_regs/pad_reg/atom_pad`, :231-304 `atom_set/gpio_set/gpio_get` | gpio.c:65-291 `SbregBase/PortId/MapComm/OpenCtrl` and claims, :295-401 `GpioResolvePin/GpioSet/GpioGet/GpioCloseAll` | Same group-to-pad arithmetic and Atom offset formulas, and same AMD read bit 16 and output bits 22/23. Layout data, mapping, mux, input/readback and polarity policy are listed below. |
| i2cif.c:50-766 and i2c.c:429-589 host orchestration | i2cctrl.c:1728-1778, :1818-2344 and i2clegacy.c:10-40 | Both publish controller readiness and serialize access across owner changes. W exports a bus token and owner callbacks. NT exports a target and uses passive admission and PnP ordering. |
| i2c.c:61-119 `le16/reg_read/hid_cmd/irq_line/read_input`, :128-245 `try_device` | i2chid.c:59-137 `RegRead/Command/DescOk/SetFeature/LedOut`, :145-427, :455-500 | Both encode a little-endian register address, four-byte RESET/SET_POWER and SET_REPORT for nonzero IDs. Both recognize a 30-byte, version 0100h descriptor and two-byte input length. Probe, reset timing and client report policies differ. |
| i2c.c:50-59, :252-589 | i2chid.c:244-269, :288-337, :380-451, :502-805 | Both attach, release input and stop. Owner-granular W and combined/WDM NT differ in power, resume and device output. W uses kprintf/DBG in setup and scan; NT has typed describe/info records (N i2cctrl.c:2347 onward, N i2chid.c:772 onward, N i2clegacy.c:42-57). |

### 7.2 Difference ledger

The first extraction replays W legacy, W owned, NT legacy and NT WDM
traces with compatibility profiles, including each mode's register order,
bytes, return values, and admission and completion conditions. The decision
column specifies the disposition after parity. Resolve each DRIFT in its
own tested change. Apply each FIX IN ONE COPY ONLY across both lines in
its own change with a pre-fix failing test. When a row contains independent
decisions, keep their changes independently reviewable. Client-only changes
and their tests follow the client to rdc-winhid. Hosts retain PLATFORM NEED
policies at their existing entry points.

#### Controller discovery, transfers and lifetime

The transfer setup trace includes enable and interrupt ordering. W
dwi2c.c:685-697 waits for enable acknowledgement then reads CLR_INTR.
N i2cctrl.c:447-457 writes INTR_MASK=0 and reads CLR_INTR before enabling.
Seed a stale interrupt and a second interrupt during enable.

| Difference and source | Class | Decision | Test |
|---|---|---|---|
| W dwi2c.c:355 accepts 0C80 independent of vendor in the predicate, then enforces Intel on open; 1180 requires a listed Intel ID. N i2cctrl.c:421 requires Intel and accepts either 0C80 or a listed modern or old ID regardless of class. W can include non-Intel 0C80 in conflict inventory (:370). WDM separately records all class 0C80 peers for AML range checks (src/host/nt/wdm/wdmi2c.c:219-241). | DRIFT | Separate safe binding from conservative conflict classification. Converge the catalog and keep the documented 9x 0C80/1180 gate and NT binding exceptions in their host profiles. | Intel unknown 0C80, non-Intel 0C80, listed nonstandard class, and 1180 UART/SPI negatives. An overlapping non-Intel peer blocks access while remaining ineligible for binding. |
| W dwi2c.c:163 resets modern private space before signature unconditionally, writes REMAP low/high, and RMWs 0x804 for old LPSS, also forcing 0x800 clock on Haswell/Broadwell. N i2cctrl.c:598, :706-763, :1239-1263, :2224-2278 resets only known layouts, usually only if needed, with stalls; legacy ACPI does an old-layout direct write; restart rejects all-ones before toggling, while PCI probe and WDM assignment use reset-bit tests. No NT REMAP/clock-gate write. | DRIFT | Make exact reset, clock and remap actions profile data. Retain W sequences only on positively identified parts where required. Check every private offset, require a valid grant and skip private registers for generic DesignWare and AMD. | Ordered writes for each generation, already-released and all-ones reset, short grant, wrong signature and AMD no-private trace. |
| W dwi2c.c:250 includes INT3446, INT3447, 80865AAC, 80865AAE, 80865AB0, 80865AB2, 80865AB4, 80865AB6, 80863196 and 80863198 beyond the shared six older Intel and three AMD IDs. N dwi2cids.h:21-31 adds HYGO0010 and INTC10EF. NT flags AMDI0019 as forbidden (N i2cctrl.c:1070-1082, :1210, :1306); W has no fixed scan and rejects unlisted HIDs. | DRIFT | Union verified descriptors with per-ID clock/layout and explicit forbidden ID. Distinguish no private registers from generic timing kind 0. | Every PCI ID and clock, every ACPI HID, AMDI0019 exclusion and generic controller without private writes. |
| W dwi2c.c:299, :607 opens only named ACPI controllers; legacy requires page-aligned base and uses PSAT when found, including AMD. Owner mode requires a nonwrapping window of at least 4 KiB. It uses the optional PSAT hint only for Intel and only when aligned and contained in the grant. N i2cctrl.c:1180-1267, :2224-2278 scans Memory32Fixed in table, enforces base >=0x10000000 and lengths 0x100..0x10000, masks legacy base to page, maps a 4K legacy page, and uses the exact firmware base only to match a PnP-assigned WDM window, and does controller AML power through :1401-1430, :1892 and :1781. | PLATFORM NEED | Normalize resources as explicit base/length/source; keep grant policy in adapters. Preserve only checked PSAT as a firmware provider action; use WDM assigned mappings and leave controller power methods to acpi.sys when present. | Misaligned, short, overflowing and full-width ranges. Match raw to assigned resources and trace controller power with acpi.sys present, absent or uncertain. A missing or unsuitable PSAT hint can leave initialization successful with zero PSAT accesses. |
| W legacy PSAT lookup can resolve outside the controller resource (W dwi2c.c:299 versus :607); NT uses AML power methods in place of PSAT and filtered AML excludes other controller ranges and denies SystemIO (N i2cctrl.c:248-298, :308-337, :1370-1399). Filter-off NT keeps its original AML evaluation policy. | FIX IN ONE COPY ONLY | Carry the W owner-mode PSAT confinement into legacy; require NT scoped policy for owned paths, keep runtime AML evaluation in the host adapter. | PSAT on aligned first/last word and outside each end. Reject cross-controller AML accesses and restricted SystemIO. |
| No AMD speculative pages on W (dwi2c.c:250, :607; i2c.c:252, :355); N i2cctrl.c:1306 maps AMD host-bridge-only fixed FEDC2000/3000/4000/5000/6000/B000, skips forbidden, unowned or duplicate pages and checks signature; WDM does no AmdFixed invocation (:1762-1764). | PLATFORM NEED | Keep fixed fallback an explicit legacy NT host policy. Test forbidden pages and duplicates. Never infer an AMD PCI controller from an Intel gate. | AMD/non-AMD host bridge, six pages, forbidden, duplicate, unmapped, unowned and failed signature. WDM maps none by enumeration. |
| W dwi2c.c:370-398 uses a 256-entry PCI inventory and rejects a full inventory and uses read-only alignment upper bound for other I2C BARs, rejects ambiguous/opaque inventory and provisional firmware overlaps. N i2cctrl.c:214-298, :308-337 reserves 4K per remembered low memory BAR, supports header types 0/1, replaces entries on refresh and denies an overflow span once its 64-range table fills. N WDM also checks full-width assigned overlaps (:2224). | PLATFORM NEED | Share checked span math and normalized snapshots. Reserve full known extents or conservative bounds for unknown BARs. Retain distinct broker authority and overflow handling; require fail-closed when evidence is incomplete. | Opaque, full and overflowing inventories, 64-bit peer BAR and WDM overlap, and replacement of an old BAR snapshot. |
| W owner_bar rejects unsuitable BAR0 and high dword; legacy delegates BAR handling to pci_bar_mem (W dwi2c.c:231, :401). NT legacy I2cPciProbe masks base and can relocate above 4G; WDM uses passed registers and length (N i2cctrl.c:706-747, :2224). W sets memory and bus master and disables INTx before PM D0; NT sets memory only after D0. Both wait 10 ms when initially changing PM state. NT restores BAR safety and decode on wake (:1781). | PLATFORM NEED | Keep relocation, command bits, PM and normal/surprise removal ordering under host authority; use memory-only polling where verified. Keep guarded NT restore and avoid BAR sizing on the W owner path. | PCI config trace for 32/64-bit BAR, bad type, relocation failure, D0 delay, decode ordering, wake with changed BAR and surprise removal. |
| W dwi2c.c:266-327, :456-518, :530-548 caches mappings in stable eight-slot legacy/owned pools, with four replacement remaps per slot and separate legacy PSAT cache; disable on hw teardown, retire live bit and retain maps. N i2cctrl.c:648-685 and :1892-1977 uses up to twelve controllers, legacy allocations and WDM retained slot objects plus target allocation, unmaps rejected legacy probes and invalidates assigned pointer on remove (:2304). | PLATFORM NEED | Caller supplies controller storage and mapping cookie, including extent and release capability. Keep W bounded mapping reuse and NT target lifetime. Keep exposed NT controller and candidate indices tied to the same identity or retire them for the native binding lifetime. Reindex or reopen only after retiring the old bindings and requiring fresh discovery. The restart gate provides this boundary until reopen is enabled (10.1). | Slot exhaustion, remap quota, rejected signature and held targets. Test stale indexed Open and stale fallback controller indices across complete-to-complete replacement. |
| W legacy controller selection tries ACPI-HID window first then _ADR or last I2Cn segment; owner resolver requires a unique path on bus 0, validated _ADR/devfn (SPT I2C4, APL/GLK alternate slots), matching BAR and no unresolved Intel 1180 escape to a firmware window (W dwi2c.c:329-446, :561-632). N legacy candidate matching can accept empty/last segment; filter mode uses full route and handles PCI on other buses through namespace (N i2cctrl.c:1084, :1267-1302, :1504). | PLATFORM NEED | Use normalized full route identity and unique matches wherever available. Keep W chipset fallback behind documented owner policy and legacy compatibility vectors. | Duplicate suffixes, _ADR versus guessed slot, SPT I2C4, alternate APL/GLK slots, nonzero bus and ambiguous 1180 route. |
| W caches global FMCN/SSCN from static scan once, writes pairs or defaults, selects fast, and sets thresholds to zero (W dwi2c.c:163-228, WA:157). NT preserves all existing SCL counts if complete; if any zero rewrites all, chooses Atom/Haswell presets or default clock 100 MHz (AMD 133/150), records BIOS fast before setup, clears interrupts without threshold writes (N i2cctrl.c:612-645). | DRIFT | Use per-controller validated timing pairs, prioritize explicit firmware timing then a complete hardware profile. Preserve both default tables as compatibility profiles pending board measurement; avoid borrowing another device's AML timing. | Firmware pairs present or partial, all NT hardware counts present or one zero, clock/preset matrix, initial speed and threshold/interrupt trace. |
| W uses explicit FMCN hold if supplied on version >=1.11a, otherwise programs from known MHz only when TX hold zero. NT programs defaults 6/9 or clock formula only within timing fallback and TX hold zero (W dwi2c.c:218-222, N i2cctrl.c:625-641). | DRIFT | Decide hold independently of SCL pair validity and preserve measured/firmware values. Keep version guard and test all combinations. | Pre-1.11a, zero and nonzero TX hold, explicit hold and missing SCL pair independently. |
| The decoded depth is 1..256. W substitutes 32 per side for depth 1, NT substitutes 16 for both if either is 1 (W dwi2c.c:191-196, N i2cctrl.c:612-625). W owner init fails if disable fails, legacy ignores; NT DwInit ignores disable failure and may write timing anyway. | FIX IN ONE COPY ONLY | Apply the W owner init failure check to both families. Converge FIFO fallback separately after testing parameter validity and one-entry FIFO operation. | Synthetic depth 1 on each side, zero param, depth 256 and stuck disable. Owner trace must stop before timing writes. |
| W dwi2c.c:87, :685 caches TAR and disables only on address change, enables and polls before every transfer. N i2cctrl.c:433-458 disables and sets CON/TAR every transfer, attempts abort bit in second half of 5 ms disable, writes enable without polling. | FIX IN ONE COPY ONLY | Combine W acknowledged enable with NT bounded disable recovery. Cache address and speed only when validity survives abort/reset/regrant. Keep fast and standard as explicit parameters, with W v1 adapter choosing fast. Test cache invalidation after disable timeout, abort and regrant. | Same address, address/speed change, delayed enable, permanently stuck disable, abort-bit phase and failed startup. |
| W dwi2c.c:685-741 uses RXFLR, allows rxdepth outstanding reads, requires STOP and rechecks abort after it without clearing STOP on success, one 20 ms elapsed deadline shared by data/STOP. NT i2cctrl.c:503-568 checks abort before fill, uses STATUS.RFNE, reserves one RX entry, accepts STOP or idle/TFE and uses 10-us stalls and budget 20000 + total*(fast?60:200), raising IRQL in the main loop. NT samples abort again on idle completion, but the STOP branch uses the pre-pump raw sample. | DRIFT | One pump with explicit completion/budget profile until proven equivalent; retain final abort check including after STOP and one shared monotonic budget. Keep NT long-transfer allowance and a bounded short W/DOS path. Validate idle fallback, outstanding limit and coarse clock wrap. | Combined/read/write words with constrained FIFO, early idle, late abort, STOP absent, long descriptor and wrapping clock. |
| W's admitted transfer returns -1 for failure, returns BUSY -3 before issuing commands, and has no timeout disable or abort-source detail. NT reads ABRT_SOURCE (low nibble yields NACK), clears abort/interrupts, clears STOP, disables on synchronous timeout (N i2cctrl.c:460-568; W dwi2c.c:685-759). W rejects empty, lacks signed length/pointer checks; NT accepts empty, bounds each length to 65535 and checks buffers (:1979). | FIX IN ONE COPY ONLY | Keep NT validation and timeout recovery, and retain explicit abort status internally when still granted. Preserve native BUSY (-3) and nested revocation checks. Map native 9x/DOS BUSY (-3) and NOT_READY (-2) to logical NOT_READY (-23) with the no-byte-issued flag, and ordinary -1 to ERR (-21) (10.5). Freeze empty-transfer results at each existing ABI and normalize validation in the shared API. | Empty, negative, null and limit lengths, busy before DATA_CMD, NACK and other aborts, timeout disable and revocation during cleanup. |
| NT async splits start/collect, limits split-phase work to both FIFO depths and 64 bytes, caps Poll START at 512 bytes, checks ownership/length, blocks a competing async start with DEFERRED, drains before sync, close and suspend. Collect uses 100 ms timeout, checks abort then accepts all requested bytes and clears STOP without waiting for STOP to appear; reads >64 or beyond either FIFO depth fall back to sync. W has only synchronous polling (N i2cctrl.c:470-499, :570-589, :1958-1994, :2076; W i2c.c:103, :528). | PLATFORM NEED | Keep optional async policy above the shared FIFO pump. After the abort check, the initial NT profile drains all requested bytes as soon as they are available, clears STOP, retires the pending owner and returns OK even if the bus is active and STOP has yet to appear. Require a separately approved change for idle/STOP completion. Preserve owner checks, timeout cleanup and distinct DEFERRED/PENDING/IDLE mapping. | Two targets, wrong owner/length, pending/idle/deferred, boundary FIFO and 64/65 bytes, timeout, sync/close/suspend drain. With delayed STOP and a busy bus, pin immediate OK, data and pending-owner retirement in the initial NT trace. For an approved idle/STOP change, pin PENDING until idle or STOP and timeout cleanup if neither arrives. |
| W i2cif.c:101-207, :208-272 uses refs, opaque token, INFLIGHT under IRQ masking, live recheck and STOPPING admission; :407-665 notifies first, closes, waits at most 85 ms when safe, revokes nested/deferred teardown and reserves STOP slots/lost events. W i2c.c:121 and :452-526 cancels nested setup. NT i2cctrl.c:1818-1869, :2128-2340 closes gate before passive event lock, does not have W callbacks/veto, WDM remove clears state rather than doing MMIO. | PLATFORM NEED | Keep each lifecycle adapter. Prove no I/O after grant loss, preserve attach-order replay and forced exit cleanup, and keep NT lock ordering controller then AML. Do not spin or sleep waiting for a transfer interrupted by W teardown. | Nested stop/suspend during callbacks and FIFO work, queue pressure, replay, forced exit and removal with hardware gone. |
| W shutdown/suspend clears device inventory and restarts by owner or globally (W i2c.c:429-589), retains W client tokens across suspend and invalidates them on detach (W i2cif.c:407, :714). NT retains controller and target references, retries restore 8 times at 250 ms and advertises WakeFailed (N i2cctrl.c:2103, :2157-2211). Reports differ (W kprintf/DBG, NT descriptive records and UsbLog). | PLATFORM NEED | Preserve identity, readiness and generation semantics in adapters and route diagnostics via host reporting. | Reopen and stale token after detach, stable token after suspend, wake retries at 250 ms up to exhaustion, and provider readiness. |
| W static discovery retains up to four possible address/routes and a complete/incomplete distinction, requires alternatives use same route for owned path, caches up to eight firmware HID entries (W i2c.c:15-18), starts only recognized routes (WA:1675-1703, :2011; W i2c.c:252-427). NT up to 24 candidate rows, raw scan per resource with last segment or canonical path, filters reserved/10-bit addresses, parses raw _DSM return constants (N i2cctrl.c:945-1082, :1084-1170). | DRIFT | Normalize complete resource tuples (address, width, speed, route, source) and retain alternatives. Test conflicting, opaque and oversized paths. Do not mask an invalid address into an eligible 7-bit one. | Alternative addresses, mixed routes, incomplete scan, 7-/10-bit and reserved addresses, full candidate table and missing _DSM. |
| NT enumerates literal HID/CID (first package element only), evaluates conditional _CRS and _STA, uses _DSM UUID rev1/function1, reconcile raw candidates, take first GpioInt and first GpioIo, exclude denied addresses and suppress fallback at broader scope when route unknown. W uses conservative static alternatives with no executable method API (N i2cctrl.c:1348-1717; W i2c.c:310-427; WA:1703). | PLATFORM NEED | Feed evaluated results when authorized. Keep unavailable and ambiguous distinct from absent. Correct hint-array preservation in a separate regression change. | Static versus evaluated _CRS, _STA absent/false, GPIO selection, relative paths, denied methods and unknown-route fallback suppression. |
| W external inventory tests ACK by one-byte read on started PCI with no described device and a complete scan; skips attached addresses and returns incomplete on BUSY/not-ready. W in-tree legacy only tries usual addresses when global ACPI count is zero and stops at first attach per bus; owner path may fall back after no attach with complete route evidence. NT inventory returns counts without probing; client uses Mode 1 fallback on legacy, disabled for WDM; it may probe several targets on the same bus (W i2cif.c:273-359; W i2c.c:252-298, :355-427; N i2cctrl.c:1852, :1892, :2282; N i2chid.c:390-451). | PLATFORM NEED | Preserve explicit platform mode and legacy policies at migration. Map native 9x/DOS BUSY (-3) and NOT_READY (-2) to logical NOT_READY (-23) with the no-byte-issued flag, and ordinary -1 to ERR (-21) (10.5). Allow fallback only after complete acquisition and discovery with no described HID on the bus, including a rejected HID. Apply this gate to both flat-host legacy and external paths and to legacy NT. Recheck generation, eligibility, mode, ownership and address blocks at Open(I2C_FALLBACK). Before the DOS/VxD in-tree attachment hook leaves, enforce question 32 so Inventory cannot probe a bound target. | Keep the old read-to-ACK trace in fake replay. At first affected live binding, force candidate overflow and call NT Open with cached fallback permission after a generation change to incomplete discovery. Exercise a bound DOS/VxD fallback target under larger-buffer repeat inventory and late registration, including after suspend and reattach. Verify usable v1 candidates and zero reads to the bound address. |
| W opens slots with raw initialization and PSAT accesses before publication. Nested start cancellation revokes live slots only (W dwi2c.c:163-228, :550-559, :607-632, W i2c.c:492-500). NT WDM bounds private registers and keeps assignment distinct from bus readiness (N i2cctrl.c:1728-1775, :2224-2278). | PLATFORM NEED | Represent mapped, opening, admitted and retired separately. Keep successful publication order. Register the opening lease for revocation before the first access, including PSAT, as a gated change before switchover (question 23). | Cancel immediately before each opening access and before publication. A revoked opening must never become Ready. |
| W direct transfer returns -1 for absent, dead or revoked buses, including revocation during transfer. The exported wrapper returns NOT_READY (-2) when token, owner or live-bus admission fails, and otherwise passes through transfer results including BUSY (-3) (W i2cbus.h:12-17, W i2cif.h:7-14, W i2cif.c:242-270, W dwi2c.c:742-759). NT synchronous calls distinguish NACK and TIMEOUT, with DEFERRED on Poll (N i2cbus.h:9-23, N i2cctrl.c:1979-1993, :2076-2101). | PLATFORM NEED | Preserve native v1 results. Map native 9x/DOS BUSY (-3) and NOT_READY (-2) to logical NOT_READY (-23) with the no-byte-issued flag, and ordinary -1 to ERR (-21). For identified revocation, report logical NOT_READY and set the flag only when no bytes were issued (10.5). | Verify failed admission with zero MMIO, logical NOT_READY with the flag for both native results, logical ERR for ordinary -1, and revocation after a command is issued. |
| NT legacy ownership filtering is opt-in. Absent I2cOwnedCount permits all, while zero permits none. W selects whole-core or independent owner mode by entry (N i2cctrl.c:157-188, :344-364, W dwi2c.c:349-353, W i2c.c:429-480). | PLATFORM NEED | Keep the grant and discovery completeness as separate inputs. WDM derives authority from assigned windows. | Absent, zero and populated NT lists, W all versus independent, WDM assigned versus merely inventoried. |
| W module and VxD discovery and output ordering use the host service and callbacks (src/host/9x/core/modload.c:73, src/host/9x/vxd/platvxd.c:1634, W i2cif.c:674-766). NT combined host binds directly and unwinds client before provider, with separate WDM child binding (N i2clegacy.c:10-40, src/host/nt/wdm/wdmhidi.c:44, src/host/nt/wdm/wdmbus.c:179). | PLATFORM NEED | Keep start and resume provider-first and orderly shutdown client-first. Keep the DOS resident event ring and its lifetime in the platform, and give payload production and the interim winhid pointer service to the client. | Late client load, ref and callback replay, reverse shutdown, and child query/remove. |
| W stores one descriptor hint per HID candidate (WA:1528-1556, :1703-1730). NT raw scan stores up to four, but AddAmlCand restores the saved count and only element zero when enrichment has no replacement hints (N i2cctrl.c:958-1003, :1479-1501). | DRIFT | Keep the one-hint W profile. In the NT enrichment change, preserve all validated hints when replacing metadata without a new hint set. | Enrich a raw candidate with four distinct hints and check all four, then test a genuine evaluated replacement. |

#### GPIO

| Difference and source | Class | Decision | Test |
|---|---|---|---|
| W gpio.c:114-165 keys by path (32-byte cache key), uses four controllers and ACPI extraction; NT gpio.c:178-291 keys by final four chars, uses eight controllers and evaluated AML resources, eagerly maps communities. W maps lazily per BAR; NT caches by community index, stores lengths/stride and closes/rolls back mappings and WDM claims. 9x consumes a cache slot after success; NT installs the key first and can cache a failed AML resolution, grant or map. | PLATFORM NEED | Canonical full identity in common cache, explicit uniqueness check for NT final-segment compatibility. Keep claim/rollback in adapters. Permit intentional no-unmap on W. | Same last segment in two scopes, mapping refusal and teardown rollback, cold re-resolution after wake and exhaustion of cache. Retry after failure with restored permission or mapping in the same generation and after reopen. |
| W gpio.c:65-114 checks Intel LPC, probes both P2SB positions, may unhide directly, caches even failed result, and uses SBRG last with 64K alignment. NT gpio.c:71-145 tries nonzero 16M-aligned SBRG first, chooses location by family, refuses hidden in WDM, claims guarded 16M aperture before NT legacy unhide and verifies revealed BAR, restores hide immediately. NT visible path checks BAR high unconditionally and rejects all-ones. | PLATFORM NEED | Make sideband discovery host-owned and retryable. The core requires a host-owned visibility transaction with authority through verified restoration. Decline unhide without that authority. On failed restore or forced loss, deny further sideband use, record unresolved visibility and require authorized recovery before retrying. Preserve no-unhide WDM, verify BAR width/type and separate family alignment from address arithmetic. | SBRG precedence/alignment, both P2SB locations, hidden WDM, claim denial, BAR mismatch, all-ones and high dword. P2SB visibility rollback test: fail or withdraw access after unhide and before rehide; verify restoration or unresolved state with no unauthorized access. Gate the first live GPIO use that can unhide. |
| W gpio.c:167-240, :288-304 maps fixed 64K, masks PADBAR to 16 bits, tests revision >=0x94 for 16-byte stride. NT gpio.c:147-169, :245-277, :295-353 uses bounded resource length, full PADBAR, requires nonzero in-range PADBAR and readable revision, uses >=0x92, bounds pad offset and checks AML guard. W Cherry Trail calculation has no window-bound check; AMD only pin<256, NT AMD bounded by map (default 0x400, cap 0x2000), Atom cap 0x10000 and validates complete CHT pair. | FIX IN ONE COPY ONLY | Use checked length/offset and no read/drive on absent or unclaimed window. Separate PADBAR bitfield and stride profiles, test revisions 0x91..0x94 and register upper bits. Only expand AMD pin range for documented devices. | PADBAR high bits and revisions 91h through 94h, zero/all-ones, overflowing pins, short map, CHT register pair and AMD last valid pin. |
| W linear fallback only INTC105F (W gpio.c:157-220); NT any unknown HID with one memory resource if PADBAR/revision pass (N gpio.c:272-289). | DRIFT | Keep explicit allowlist and firmware-range check. Require a verified layout before attempting GPIO write. | Unknown HID with plausible PADBAR versus INTC105F, bad revision, claim refusal and one versus two resources. |
| W gpio.c:94-114 and N gpio.c:131-145: SPT/CNL same formulas when valid (NT bounds com). APL UID 1/4 reversed (W C0/C5 vs NT C5/C0), GLK equal, INT34D1 UID5 has no sideband in either, EHL W groups all default CNL com, NT 0x6E-UID. W MTL sideband only allows INTC105E/1083, with 0/1 -> D1/D2 and other communities -> D0 + community. NT also enables INTC1082, rejects community 2 and leaves INTC1084 with no sideband family (W gpiotab.h:145-148, N gpiotab.h:198-201). | DRIFT | Canonical explicit per-(HID,UID,community) port data with vendor/fixture confirmation of APL swap and EHL; no fallback on unknown ports. | Per-community port addresses, APL UID1/4, GLK, EHL UID0..5 and MTL community 2; compare granted registers and addresses. |
| W gpiotab.h:3-150 and N gpiotab.h:3-207 encode same groups/community BARs for 37 shared HID/UID rows. Explicit Com differs for INT344B, INT3452, INT34D1, INT3453 (NT -1 with runtime family rule); NT adds INTC3000/3001, INTC1071, INT34C4, INT3536. W UID 0 wildcard makes INTC1020 UID0 shadow its 1..5 rows; NT wildcard is 255, UID0 exact. W generator conflates missing UID and 0 (W mkgpio.py:61-75). | FIX IN ONE COPY ONLY | Use NT's distinct wildcard (exact before wildcard), preserve all rows with independently verified sideband metadata, generate once from pinned compatible input. Compact form avoids duplicate arrays. | Enumerate all HID/UID/group boundaries. INTC1020 UIDs 0..5 must resolve distinctly after the fix. |
| W gpio.c:231-267 sets Bay Trail mux 0/1 as appropriate and enables both VAL buffers; NT gpio.c:356-379 just enables output by clearing bit1 and sets level. W guards CHT locked native state by PADCTRL1; NT attempts write without lock test. | FIX IN ONE COPY ONLY | Retain W locked-native refusal (after both registers validated). Preserve known Bay Trail mux exceptions only when host owns pad changes, otherwise fail cleanly and poll. | BYT mux exceptions and VAL direction, CHT locked native and unlocked, and GPIO readback on each. |
| W gpio.c:269-304 refuses normal Intel native mode (3-bit mask) and reads TX state when RX disabled; NT clears four-bit PMODE on set, reads RX always, returns void from set and logs readback. W CHT get returns TX in output-only, NT always RX (W :288, N gpio.c:382). Both AMD bit16 read and bits22/23 write agree. | DRIFT | Common read mode distinguishes input vs current output state. Avoid changing mux by default, return explicit status through internal core; maintain raw legacy API conventions at boundary. | Intel PMODE bit widths, RX disabled, CHT input/output-only, AMD read and drive bits, unavailable pin and no unauthorized mux change. |
| W i2c.c:94-101 checks raw level by path with flag-derived polarity; W i2cif.c:761 offers raw GPIO functions directly. NT resolves pins on target open for AML-backed targets, GpioMode disables GPIO, serializes with AmlLock, returns I2C_NO_TARGET and scoped reset/interrupt operations (N i2cctrl.c:1874-1890, :2048-2074). NT v1 firmware GpioIo sets ActiveLow to zero and projects an active-high reset (src/common/winusbnt/aml.c:2633-2642; N i2cctrl.c:1697-1701). | PLATFORM NEED | Preserve both ABIs. Share level/polarity transform and generation-checked pin references. Keep IRQ line sampling only; no hardware IRQ hookup. Apply the same per-access grant checks to NT target reset/interrupt and AML GPIO (6.2). | Asserted/deasserted/unavailable IRQ, firmware active-high and synthetic logical active-low reset, GpioMode off, stale pins and guarded read/drive. |
| N gpio.c:377-379 reads back after a pad write. W gpio.c:235-265,269-285 has no AMD reread and other paths reread only as diagnostics dictate. W i2c.c:161-164 treats nonzero two-bit IRQ polarity as active low; NT uses only value 1 (src/common/winusbnt/aml.c:2633-2641, N i2cctrl.c:2057-2060). | DRIFT | Keep register widths, read counts and all four polarity projections per profile; decide the reserved encodings in question 24. | Production diagnostic profiles, write/read order and polarity values 0 through 3. |

#### HID wire and client compatibility

| Difference and source | Class | Decision | Test |
|---|---|---|---|
| W i2cbus.h:11, W i2c.c:119-151, :247-298 uses 15,2C,20,10,14,24,38,4B,5D. NT i2chid.c:429 uses 2C,15,2A,10,14,5D,38,24,4B. W hint then 01,20,00,30,10,02, skips duplicate hint and aborts on error at first attempt; NT uses all firmware hints then 20,01,00 (fallback only first two defaults), continues on errors other than NOT_READY, continues after a valid descriptor if slots are full or allocation fails and ends search after attempting HidStart or attach (:339-427). | DRIFT | Keep ordered probe tables per compatibility profile initially. Deduplicate registers, classify NACK vs transient errors, and avoid expanding blind probing during extraction. | Ordered addresses and register hints, duplicate hint, failures on first and later reads, invalid descriptor, full slots, allocation failure and attach failure. |
| W i2c.c:128-164 accepts report descriptor length 1..4095, input 3..512 and stores only input/command/data fields. NT i2chid.c:79, :220-242 accepts 1..8192, input >=2 and caps actual read at 512, saves output/register IDs/version too. W four attached devices (i2c.c:15), NT eight (i2chid.c:13). | DRIFT | Common parser with explicit accepted lengths and available buffer; keep 2-byte reset semantics distinct from data payload and decide whether input >512 is truncated or rejected per compatibility policy. Keep allocation limits local. | Descriptor lengths 0/1/4095/4096/8192/8193, input 2/3/512/513, version error and full client slots. |
| W probes descriptor immediately, optional raw IRQ test, then power-on, 1 ms, reset, up to 100 reads of MaxIn spaced 10 ms, potentially waits 50 attempts to see assertion before polling. Owner mode requires reset success/zero response; legacy tolerates failed commands/timeout. NT pulses GPIO 5 ms then 10 ms after release, requests private _INI only legacy, then _PS0, readiness ACK by standard-speed single-byte reads every 5 ms for up to 300 ms. Probe uses standard speed; HidStart writes power/reset, waits 10/50 ms and attempts 20 two-byte reads at 10 ms, tolerates reset error/no zero unless not-ready (W i2c.c:164-209; N i2chid.c:145-216, :272-377, :390-427). | DRIFT | Share phases and wire encoding, choose timing/strict reset policy explicitly. Carry NOT_READY/cancel immediately; allow documented reset quirks with bounded fallback. Preserve NT's optional AML/reset sequence with adapters. | Ordered power/reset frames and delays, assertion that never arrives, no zero reset response, read failure, NOT_READY and cancellation at each phase. |
| W command builder accepts type/id, optional data with truncation on 64-byte array, special extended ID and omit ID when zero. NT SetFeature uses 80 bytes, errors if oversize/zero data register, reads Rep[0] with no minimum-length check, includes supplied ID byte and sends one PTP mode feature; W queries two mode features and strict owner abort on failure. NT adds standalone output-register LED writes (W i2c.c:72, :208; N i2chid.c:68-137, :185-214). | FIX IN ONE COPY ONLY | Use a checked packet encoder with explicit no-report-ID form. Reject packets that exceed the buffer or encoded length and validate the input span before fetching an ID; keep output and feature selection in the client with regression vectors for ID 0, 14, 15, 255. | Golden RESET/SET_POWER, feature IDs 0/14/15/255, capacity edges, empty feature, zero DataReg and LED register payload. |
| W owner setup distinguishes no responder (-1) and retryable/fatal (-2) including checked mouse allocation, checks cancel between operations and unwinds without hardware when revoked. NT Probe returns status plus boolean search termination, best-effort sleep on failed attach, WDM PowerDown for unsuccessful attempts, legacy PowerDown on failed presence; power-up denial can block address until restart (W i2c.c:121-246, :421, :452; N i2chid.c:288-427, N i2cctrl.c:1931-1945, :2024). | PLATFORM NEED | Keep transactional setup stages and explicit failure reason; unwind in reverse order with a live grant, and let adapters choose retry/deny/unconfigure. | Stop at each setup phase, OOM, no responder versus retry, denied power and live versus revoked rollback. |
| W i2c.c:103, :528 reads up to four reports per tick, polls quiet ungated device 30 ms after >50 idle iterations, otherwise 8 ms, and checks even deasserted GPIO after 1 s. Busy leaves read due. NT i2chid.c:455-497, :591-649 collects async then can start one new read per target per service, uses recent activity for 8/30 ms and worker request 2/8 ms, no forced read on successful inactive level, suppresses repeated frames of at most 64 bytes beginning at the 100th consecutive match, counts malformed frames but clears Errors before processing each successful transfer. Malformed successful transfers alone do not build the >50-error power-retry streak; 9x treats malformed lengths as empty and increments only on transfer failure. | DRIFT | Keep the GPIO watchdog and rate/backoff policy above bus transport. Map native 9x/DOS BUSY (-3) and NOT_READY (-2) to logical NOT_READY (-23) with the no-byte-issued flag, and ordinary -1 to ERR (-21) (10.5). Leave a read due after no-byte contention. Optional duplicate suppression must preserve relative repeated motion and reset on restart. Validate 0, 0xFFFF, short and oversized reports identically at framing boundary. | Idle/active cadence, stuck deasserted level, BUSY, malformed lengths and repeated relative-motion data, with retry/backoff trace. Mix malformed frames and failed transfers to check reset and retry thresholds. |
| W reports pointer/touch using a per-owner button union in owner mode and the legacy output path in the whole-core mode, with in-tree PTP tick (:52, :208-236, :321, :528); NT supports keyboard, dual digitizer, LEDs and per-device output, calls PtpTick per live HID, and publishes capabilities (N i2chid.c:114, :175-226, :244-269, :455-516, :591, :717). | PLATFORM NEED | Leave parser, report dispatch, per-source buttons, keyboard capability and tick with rdc-winhid; pass raw report payload and transport state, and keep keyboard output transport available. | Raw payload delivery to fake pointer, keyboard and PTP sinks, button release and LED callback isolation. |
| W drops and recreates per owner/whole image, issues sleep when its grant permits, clears button state. NT drains read, requests SET_POWER sleep and private _PS3 before controller teardown, releases input, retains target for restart, retries on NOT_READY, rebuilds descriptor/input and duplicate history, removes failed legacy target or leaves WDM child suspended. Surprise remove skips WDM sleep when the host clears the PowerDown argument (W i2c.c:321-354, :562-589; N i2chid.c:502-589, :651-770; N i2clegacy.c:21-40). | PLATFORM NEED | Preserve lifecycle contracts and staged resume. Shared transport owns only command/framing state. Keep final sleep before orderly power loss and reject all hardware access after surprise removal. | Sleep before controller power-off, drain before sleep, release on detach/surprise, resume with changed descriptor and pending wake. |
| W /NOI2C blocks discovery and inventory returns complete empty. NT I2cHid mode 0 off, 1 permits fallback on legacy, other nonzero modes omit fallback; I2cHidAml and I2cHidGpio are separate and TouchpadGestures belongs to input (W i2c.c:252, :355, W i2cif.c:302; N i2cctrl.c:142-155, :1348, :1709-1740, :1852; N i2chid.c:190). WDM may check PCI identity and BARs, map the assigned window and inventory PCI before mode 0 prevents controller assignment (src/host/nt/wdm/wdmi2c.c:39-144,221-267; N i2cctrl.c:2224-2233). | PLATFORM NEED | Translate settings in adapters before starting controller work. Preserve defaults and WDM PnP bookkeeping, including read-only PCI discovery and assigned-window map/unmap. Mode 0 admits no controller-register access, AML evaluation or target transfers. | Pin the disabled WDM PCI and mapping trace through stop, with zero controller-register accesses, AML evaluations and transfers. Check disabled W discovery and complete-empty inventory, legacy fallback only in the configured mode, and independent GPIO/AML selection. |

### 7.3 The core

| File under `src/core/i2c/` | Contents |
|---|---|
| `i2c_core.h` | Private controller, range, route, timing, pin and transfer types and operations. Shared fixed-width types come from `include/plat_types.h`. Platform service declarations are in `include/`. |
| `dw.c`, `dw_regs.h` | DesignWare signature, reset, init and quiesce, FIFO arithmetic and transfer engine. Optional split-phase read shares register and abort handling. |
| `dw_profile.c`, `dw_ids.h` | One PCI/ACPI ID and clock catalog, with compatibility selectors for hardware layouts and timing. Distinguish LPSS private offsets and reset bits from timing kind. Generic DW and AMD have no LPSS private space. |
| `i2c_resources.c` | Checked physical spans, overlap and route matching over caller-provided snapshots. Accept normalized firmware candidates with source, address width, bus speed, hint count and completeness. The host owns the broker and decides which routes it can grant. |
| `gpio.c`, `gpio_tables.h`, `mkgpio.py` | Pin/community data and generation, checked offsets, input and drive bitfields and profile-specific mux policy. Map and claim through platform ops. |
| `test/` | Shared C89 scripted MMIO, GPIO and range fixtures. |

The project compiles the same C89 source with Open Watcom 2 wcl386
(flat 32-bit), MSVC 6 /TC (NT 3.1-4.0 kernel) and host gcc/WSL.
Declarations precede statements. Use the common fixed-width types, with
no OS headers, OS calls, stdint, inline or designated initializers. Check
kernel imports and object output for compiler-generated runtime calls.
DOS/9x builds can omit split-phase reads and other large unused features
at build time. The AML interpreter is separately optional under Section 6.
Every mutable object and scratch buffer is supplied by its caller.
The host serializes entry and owns locks and references. The base and I2C extension from section 5 supply registered services. The I2C extension declares target/pin grant resolution and release; builds without GPIO may omit those entries.
The host can supply captured config and firmware records so the pump does
not need either service. Use separate setup, synchronous FIFO pump and finish phases. The NT
runner raises IRQL only for the synchronous pump after DwSetup and lowers
it before STOP clear or timeout disable (N i2cctrl.c:503-565).
Queued Poll START and COLLECT run without that raise
(:470-499,570-589,2089-2097). For an idle controller, valid START lengths
up to 512 that exceed 64 or either FIFO depth use the synchronous
DwXfer path and its pump raise (:2089-2097).
Verify setup, raise, pump, lower and finish in order, including each FIFO
limit below 64. Preserve the old synchronous
call's admission after draining an aborted or timed-out pending read
(:1958-1965,1979-1993). Question 24 governs the later failure projection.

The private C interface below uses `plat_u8`, `plat_u16` and `plat_u32`
as illustrative names for the fixed-width project types. A physical range
uses checked high/low halves and a length so a 32-bit build can represent
an NT assignment without pointer truncation. A mapped window holds a host token, mapped extent and grant generation.
Keep the authorized firmware aperture separate from mapped bytes. W
owned firmware maps 4 KiB and uses a supplementary four-byte PSAT lease
when PSAT is outside that page and within the grant. Keep the separate
legacy PSAT cache in its compatibility path (W dwi2c.c:286-315,455-487,
607-631). Test both, including refusal of the supplementary map.
Register both normal and supplementary leases in Opening; recheck the
generation and publish Ready in the same admission step. MMIO ops return status and check
permission in the same protected step as each register access. An access
failure terminates the operation, including cleanup. Hardware disable
and physical unmap are separate host steps. Pending reads use a caller
owner cookie and caller-supplied drain storage. Each resumed controller
has a validated grant before admitting work.

```c
int i2c_profile(const I2C_ID *id, const I2C_COMPAT *compat, I2C_PROFILE *out);
int i2c_resolve_route(const I2C_RESOURCES *resources, const char *path,
                      I2C_ROUTE *out);
int dw_init(DW *dw, const PLAT_OPS *ops, void *host,
            const I2C_OPS *ext, void *ext_host, const I2C_MAP *map,
            const I2C_PROFILE *profile, const I2C_TIMING *timing);
int dw_quiesce(DW *dw, int orderly);
int dw_xfer_setup(DW *dw, const I2C_REQUEST *request);
int dw_xfer_pump(DW *dw);
int dw_xfer_finish(DW *dw, int pump_status);
int dw_read_start(DW *dw, plat_u8 addr, int fast, void *owner,
                  plat_u8 *inline_out, plat_u32 len);
int dw_read_collect(DW *dw, void *owner, plat_u8 *out, plat_u32 len);
int dw_read_drain(DW *dw, void *owner, plat_u8 *scratch, plat_u32 capacity);
int i2c_gpio_resolve(I2C_GPIO *gpio, plat_u32 pin, I2C_PIN *out);
int i2c_gpio_get(const I2C_PIN *pin, int *level);
int i2c_gpio_set(const I2C_PIN *pin, int level);
```

The caller supplies validated spans in I2C_REQUEST and retains them
through Finish. Setup refusal skips the pump. Setup owns recovery and cache invalidation on partial failure after CON, TAR, enable or disable writes. Finish owns STOP clear and timeout cleanup after pump entry. Both require a live grant. At raised IRQL allow only prevalidated nonblocking MMIO, revocation checks and bounded stalls or clock reads safe at that level. Defer logging, mapping, allocation, firmware, PCI and waits. Trace failure after each setup write and during pump and finish. Log the phase and
IRQL boundaries even when the pump fails. The address is at most 7 bits. Validate signed
adapter lengths, span sums and address width before conversion. Transfer
results distinguish success, admission refusal, busy, revocation, bad
argument, abort/NACK and timeout, with pending/idle/deferred for optional
split-phase reads. Keep one bounded, wrap-safe budget across data and
completion where the profile uses elapsed time. Preserve the measured
stall-count convention of the initial NT profile. Avoid adding a STOP
to split a long transfer. A fake clock and fake MMIO use the same ops
as the hardware paths.

Raw I2C_IF GPIO calls currently use cached mappings with no target or
in-flight owner pin (W i2cif.c:759-763, W gpio.c:114-183,231-304).
Under the corrected adapter, resolve path and pin against the current
firmware generation and find an authorized GPIO-controller grant,
which can serve several I2C owners. Take a software reference and
serialize through the GPIO-controller lock. Pin hardware authority
across the read/modify/write under section 5, and retire it when the
GPIO owner loses the grant, even with bus targets or pin references
still present. Return the existing -1 failure for absent, denied or
revoked raw calls. Replay the old path with fake ops and test shared
owners, one I2C target stopping independently, GPIO teardown, and
revocation on either side of a write (question 23).

### 7.4 The thin layers

| Host | Controller adapter responsibilities and client exports |
|---|---|
| `src/dos` | DOS and real/standard mode 16-bit loader, INT 2Fh and flat module service, whole-core PCI/ACPI startup, mapping window, clock/delay, stop and hand-over. Export I2C_IF v1 by the flat host service. |
| `src/vxd` | PLAT.386 system-VM V86 lookup, PLAT.VXD service and managed 9x devnode claims. Supply verified PCI and firmware-only grants, serialize admission with short IRQ guards, and keep nested/deferred stop, force exit and callback replay in the adapter. Export I2C_IF v1 and enforce per-client image/owner references and tokens (W i2cif.c:101-272, :361-766). |
| `src/nt` | Keep NT 3.1-4.0 PCI config, relocation and D0/shim paths, passive worker and internal-IOCTL or combined binding, and WDM assigned raw/translated mapping, resource claims and child query interface. Keep controller-before-AML lock order, ownership-scoped Evaluate, acpi.sys controller power exclusion, GPIO claims/rollback, suspend and wake retry, and surprise-removal invalidation. The NT wrapper owns target storage/ref lifetime and exports I2C_BUS v1 (N i2cctrl.c:1781-2344, src/host/nt/i2cif.c:10-97, src/host/nt/wdm/wdmi2c.c:145-302). |

I2C_IF v1 retains size/version, refs, client registration and owner
notifications, bounded inventory with independent count and completeness,
open_bus by route/BDF to a nonzero bus token, synchronous xfer with an
explicit address, and raw GPIO by path/pin (W i2cif.h:5-79).
I2C_BUS v1 retains Size/Version and passive Reference/Release, Inventory,
Open/Close, Read/Write/WriteRead, Evaluate, Gpio, Poll, State and Attached
(N i2cbus.h:9-81). Open returns an opaque target plus address, speed and
descriptor hints. Write uses the target's speed; Read/WriteRead accept
a speed flag. Poll supports start/collect/drain. Evaluate exposes typed AML
results and requests for permitted methods. Gpio exposes asserted interrupt
and logical reset operations. The client closes targets before releasing
its provider reference and serializes Close against target use. The v1
tables retain layout, calling conventions, status values and discovery.
The client obtains firmware hints, byte transfers, GPIO samples and
readiness through the tables. It needs neither controller MMIO nor a core
context.

The old file names cover mixed responsibilities. Split by the operations
below during the step 1 client handover. The wire ledger in 7.2 specifies the client-side compatibility profiles.

| Current functions | Destination |
|---|---|
| W i2c.c:300 `i2c_acpi_scanned`, :310 `device_owner` | Provider discovery flag and ownership decision. Normalize the route and check ambiguity in the private core using inputs from the provider. Keep scan lifetime, inventory construction and grant selection in the provider adapter. |
| W i2c.c:252 `start_legacy`, :355 `start_owner` | Split. Firmware scan/cache, resolution, controller lookup/open, PCI refresh and grant activation stay provider-side. Ordered HID probing, attached-device checks, retries for HID setup and first successful attachment go with the client. Gate transitional raw ACK probes in W i2cif.c:285-359 under 7.2 and question 32. |
| W i2c.c:429 `start_all`, :445 `i2c_start`, :452 `i2c_start_owner`, :337 `stop_owner`, :484 `finish_stop`, :492 `cancel_owner_start`, :502 `i2c_stop_owner`, :515 `i2c_suspend_owner`, :562 `finish_shutdown`, :575 `i2c_suspend`, :583 `i2c_shutdown` | Provider-host orchestration retains start/stop entry, bus mode, admission, revocation, grant disable, notification queue and provider inventory invalidation. Client callbacks take over HID attachment lists, attempted-device state, cancelled setup, sleep and input release. Preserve callback-before-close and hardware-present rules while removing direct calls into the client. |
| W i2c.c:50 `i2c_intree_held`, :52 `owner_report`, :302 `i2c_address_attached` | The provider uses transitional in-tree hold and address-attached hooks. Retire them only after the replacement passes the 7.2 gate. The owner button union and sink go with the client. |
| W i2c.c:61 `le16`, :63 `reg_read`, :72 `hid_cmd`, :103 `read_input`, :128 `try_device` | Extract only endian, prefix, encoder, descriptor-field and length-framing work in rdc-winhid. Register and input reads go through v1 calls in client wrappers. Probe, interpretation, allocation, report dispatch and attach/failure policy remain client work. |
| W i2c.c:94 `irq_line`, :121 `setup_cancelled`, :321 `drop_device`, :528 `i2c_poll` | Client assertion test over the raw GPIO API, cancellation observation, detach/sleep and poll/engine tick. Provider owns the actual pad sample and revoke gate. |
| N i2chid.c:59 `RegRead`, :68 `Command`, :79 `DescOk`, :86 `SetFeature`, :114 `LedOut`, :229 `SetDescriptor`, :455 `Report` | Extract only register prefix, command/feature/output encoding, descriptor fields and input span validation in rdc-winhid. Bus calls, target fields, LED report choice, error counters, duplicate suppression and payload dispatch stay in the client. |
| N i2chid.c:139 `ReportBytes`, :145 `HidStart`, :244 `Attach`, :272 `PulseReset`, :288 `PowerDown`, :294 `PowerUp`, :320 `WaitForPresence`, :339 `Probe`, :380 `AlreadyAttached`, :390 `TryTarget`, :429 `I2cHidStart` | Client report sizing helper (currently unused), engine setup, protocol and device power sequencing, presence checks and attachment. GPIO and AML requests go through the bus. |
| N i2chid.c:502 `ReleaseInput`, :510 `FreeHid`, :518 `RemoveHid`, :528 `RestartHid`, :570 `RestartPending`, :591 `I2cHidService`, :651 `I2cHidClientSuspend`, :666 `I2cHidClientResume`, :677 `I2cHidStop`, :694 `FindHid`, :707 `I2cHidConnect`, :717 `I2cHidCapabilities`, :726 `I2cHidDeviceSleep`, :741 `I2cHidDeviceWake`, :759 `I2cHidDisconnect`, :772 `I2cHidDescribeDevice`, :783 `I2cHidDeviceInfo` | Client lifetime, scheduling, outputs, capabilities and diagnostics. N i2cctrl.c provides controller management. |

HID report parsing, touchpad decoders, ptp.c, gesture state, input sinks
and report engines go to rdc-winhid. The transition uses the established
controller-before-client start order and retains orderly client sleep
before provider teardown. Physical resource ownership and AML permission
remain with the provider when the client leaves.

In step 1, capture both original wire traces before reducing mixed
files. Extract and compare the wire helpers in rdc-winhid, where they
stay. The recommended handover uses a pinned DOS/VxD I2C_IF v1 client and native NT I2C_BUS v1 on legacy NT and WDM (question 29). Verify the live gates before any replacement binds. Clients needing Evaluate or other suffix operations require the implemented and negotiated extension. Keep the
record 0006 section 7 interim 9x client until its removal gate passes.
Verify the DOS .MOD path and PLAT.386 enhanced-mode V86 binding and
handover separately. Step 5 merges provider transfers, GPIO and
controller operations against the post-handover provider baseline.

### 7.5 Tests for the subject

Carry over the existing assertions and expected platform results unchanged
for initial parity. Fixtures that include source directly need build-path
and harness changes when their files move.

| Existing fixture | Where its cases belong |
|---|---|
| W test/acpitest.c and test/resolvetest.c:15-103, :133-654 | Static firmware parsing under Section 6 and provider routing/resource/PSAT/transfer tests. Keep the synthetic owners, duplicate routes, scope, speed and late-abort vectors. |
| W test/i2ctest.c:13-149 and test/ownertest.c:22-200, :221-379 | Transitional client tests with generated descriptor/report data and fake bus/time. Carry the client cases to rdc-winhid. Keep nested start and stop, admission and rollback assertions at the adapter boundary. |
| W test/i2cif_test.c:43-139, :187 onward, and src/host/9x/test/tcorei2c.c and tvxdi2c.inc | Versioned interface, ownership, registration/replay, revocation, queue/drain and host lifecycle tests beside the 9x/DOS adapters. |
| W test/checklpssids.py:5-26 and src/host/9x/test/test.cmd:114 | Compare compatibility ID/clock tables and the applicable INF list. After deduplication check generated views and binding gates against the pinned catalog. |
| N test/taml.c:123-833 and test/ti2cown.c:569-1050 | Section 6 parser tests and NT GPIO/AML policy, candidate reconciliation, ownership and P2SB claim/refusal vectors. |
| N test/ti2cpm.c:83-456, :500 onward, test/ti2cbus.c:38-115, :176-326 and test/ti2cstart.c:31 onward | NT fake PCI D0/BAR and DW MMIO, passive serialization, interface size/ref, assigned window and power/order tests. Retain existing client assertions in the client fixtures. |
| N test/qemu/i2c_hid_dev.c:418-592 | Device-side HID model for transport replay and guest setup. Keep distinct from host register tests. |

New shared vectors use the fake register and clock services in sections 5 and 7.3 for the scenarios in section 7.2.
Run an original-source baseline per compatibility profile and compare
old and new transaction bytes, ordered read/write and delay events,
returned status and payload, FIFO positions and final register state.
Check adapter resource actions, callbacks and rejection paths independently.
Inject grant loss at each MMIO step, including initialization, pending
collect and timeout cleanup. Start a replacement controller with old
handles still retained and prove they cannot address its mapping. Replay
both replacement clients through their published tables using the
rdc-winhid suites and pinned client build at the platform integration
gate. The client suite verifies malformed frames, sleep ordering,
extended report IDs and rollback against the captured old client traces.
Platform tests link surviving adapters with scripted clients. Verify the shared core compiles as C on both target toolchains
and the host compiler. Register scripts establish trace parity. Measure
FIFO service cadence and NT elevated-IRQL latency on target hardware
before converging deadlines or changing pacing.

### 7.6 Decisions needed

1. After parity, which LPSS reset/clock/REMAP and SCL/hold profiles can be
   retired? (a) Recommended. Keep both profiles until identified boards
   and public register descriptions establish which writes and timing
   sources each generation needs. Retire only individually verified
   variants. (b) Keep distinct compatibility profiles indefinitely on
   hardware without evidence. The test gate is an ordered cold-start
   and wake trace plus standard/fast transfers on each affected layout.
2. Which GPIO port, stride and mux rules should win where the tables or
   revision tests disagree? (a) Recommended. Resolve per HID, UID and
   community from public register evidence and board traces, and keep
   polling where the pad cannot be safely used. (b) Retain the two
   compatibility mappings on unresolved hardware with the host's
   existing ownership and claim checks. The test gate covers APL UID 1
   and 4, EHL, MTL, PADBAR masks, revisions 92h and 93h, and native pads.
3. Once the clients use v1, should they share a fallback and presence
   policy? (a) Recommended. Use a complete inventory and a controller
   with no described HID candidate, then use bounded, ordered probes
   only when the host permits fallback. Keep readiness and reset quirks
   explicit. (b) Retain legacy probe orders and reset/presence acceptance
   per client. Decide in rdc-winhid using traces for known but rejected
   descriptors, absent candidates, quiet GPIO, and transient readiness.

## 8. SMBus host controllers

The common core owns the controller register protocol for Intel i801 and
the supported AMD, ATI and Hygon FCH controllers with PIIX4-style registers.
It owns host arbitration, transfer framing, PM register selection and the
IMC mailbox. The pad client in rdc-winhid owns target selection, PS/2
hand-over, Synaptics RMI4 and ELAN commands, report decoding and input
delivery. The controller never selects a pad address on its own. This
changes the placement in record 0004 sections 2 and 5.3. The input split
after rdc-winhid task 3.2 establishes the bus seam against the existing
controller paths before removing their in-tree clients. The per-OS moves
then precede the core merge and the platform release.

### 8.1 The two copies compared

The citations below use these paths.

| Key | File |
|---|---|
| A | src/smbus/smbtp/smbtp.c |
| H | src/smbus/smbtpnt/smbus.c |
| P | src/smbus/smbtpnt/smbtp.c |
| D | src/smbus/smbtpnt/smbtpdec.c |
| N | src/smbus/smbtpnt/smbtp.h |
| V | src/host/9x/vxd/platvxd.c |
| G | src/host/9x/vxd/pnp.c |
| W | src/host/nt/wdm/wdmsmb.c |
| L | src/host/nt/img_smb.c |
| S | src/input/ps2tp/ps2.c |
| C | src/common/winusb9x/pci.c |

The paired functions have no byte-identical bodies. The common i801
register offsets, status flag values, protocol bits, 7-bit address shift,
buffer-index reset by control read and valid block count of 1 through 32
agree (A:17-41,144-195; H:28-64,818-865,943-965). The same RMI mapping bytes
and basic ELAN absolute-mode wire formats occur on the client side
(A:209-249,541-580; P:532-594,975-1035; D:392-441).

| 9x function or state | NT counterpart | Destination and division |
|---|---|---|
| A:46-47,77 host_find | H:316 InList, 328 NewHost, 362 I801Probe, 547 SmbHostProbe; P:1107 SmbusInit | The core matches silicon and decodes BAR/configuration fields. The adapter enumerates, grants, prepares PCI, stores instances and publishes the inventory. Split the pad settings gate from SmbusInit. |
| A:102 host_get, 120 host_put, 125 host_run | H:739 Acquire, 802 Release, 818 Start, 870 ErrCode, 980 Poll, 1025 Sync | Acquire/Release, launch, status, completion and abort go into the core. Sync becomes an adapter pump. Preserve the old return conventions at the existing calls during extraction. |
| A:144 smb_block, 175 smb_read_byte, 186 smb_send_byte | H:879 ByteByByte, 943 Finish, 1050 SmbReadByteData, 1055 SmbWriteByte, 1060 SmbReadBlock, 1065 SmbWriteBlock, 1070 SmbStartReadBlock, 1075 SmbCollect | The core owns FIFO operations, count and byte staging. The adapter dispatches the convenience calls or publishes request/collect. SmbWriteByte is SMBus Send Byte. |
| A:198 notified | H:28-64,980-1022 has no notify path | Core reads the latch, returns the sender and acknowledges it. The winhid client matches its address and chooses when to poll. |
| A:586 smbtp_stop, 595 smbtp_start, 628 smbtp_retire_owner | H:590 I801Restore, 657 FchRestore, 705 SmbHostService, 718 SmbHostReady, 726 SmbHostStart, 1080 SmbHostIdle; P:1537 SmbusAbandon | Split disposition of the pad and the grant. Core handles readiness, validation and retained hardware hand-off. Adapter owns BDF retirement, publication and regrant. Winhid owns pad start, stop and loss notification handling. |
| A:75 plat_smbus_allowed | H:120 SmbHostSetClaim, 125 Claim, 156 WindowRead, 163 WindowWrite; P:173 SmbusSetOwned, 182 ReadSmbOwned | Grants, translation, indexed pair exclusion and ordered byte access are adapter services. |
| A:73-205 has no FCH backend | H:205 PmRead, 227 PmWrite, 251 PortSel, 271 ImcWrite, 283 ImcRead, 296 ImcMailbox, 420 FchDecodeBase, 436 FchSetup, 470 FchMmioEnabled, 482 FchProbe | FCH register protocol, decode, routing and mailbox sequencer go into the core. PM and IMC pair cycles are ops. FchProbe splits into chip steps and adapter reservation, mapping and rollback. |
| A:95 host log, 586-593 host state reset | H:116-153 SmbHostCount, SmbHostKey, SmbHostFree; H:567 SmbHostGet, 572 SmbHostPorts, 577 SmbHostName, 582 SmbHostDescribe | Adapter owns the registry, storage, names and text. Core supplies typed identity, readiness, port count and counters. |

| Pad functions | Destination and division |
|---|---|
| A:48-71 pad state, 209 rmi_cmd, 231 rmi_read, 243 rmi_write; P:532 RmiCode, 562 RmiRead, 581 RmiWrite, 596 RmiRead1 | Winhid owns mapping slots, register traffic and chunking. It submits ordinary byte-data and block requests. |
| A:260 rmi_desc, 309 desc_off, 322 bitcount, 332 f12_setup, 372 f11_setup; P:604 RmiDesc, 620 RmiF12, 672 RmiF11; D:204 RmiDescStructSize, 215 RmiParseRegDesc, 264 RmiDescHas, 269 RmiDescIndex, 283 RmiDescByteOffset | Winhid owns descriptor parsing, report geometry and setup. |
| A:388 rmi_setup, 482 rmi_buttons, 494 rmi_poll; P:699 RmiGpio, 755 RmiF03, 786 RmiInit, 912 RmiCommit, 952 RmiJob, 1302 RmiNext, 1328 Service; D:297 AddContact, 316 RmiF12Decode, 330 RmiF11Decode, 349 RmiGpioButtons, 371 RmiF03Bytes, 448 SmbPs2Packet | Winhid owns discovery, status polling, jobs, GPIO interpretation and stick pass-through. RMI F01 interrupt status is pad data obtained by a transfer. |
| A:536 elan_res, 541 elan_setup, 563 elan_poll; P:975 ElanInit, 1015 ElanReport; D:392 ElanDecode | Winhid owns ELAN setup, dimensions, reports and scheduling. |
| A:586 smbtp_stop, 595 smbtp_start, 633 smbtp_active, 639 smbtp_poll; P:118 SmbusPadAttached, 391 Field, 401 PadLayout, 419 PutContact, 432 PadFrame, 478 StickOut, 489 Attach, 1042 Known, 1052 StartPad, 1058 Probe, 1241 DirectProbe | Winhid takes creation, output, attach/probe and client polling. Start opens a granted bus, stop closes its client reference, and retire becomes an adapter loss notification. |
| P:126 SmbusReturnFailedPad, 131 SmbusSetPs2GiveBack, 141 SmbusHoldDirectProbe, 146 SmbusPs2Present, 151 SmbusPs2Resolved, 156 GetMode, 1158 PreparePs2Pad, 1170 SmbusTouchpadTakeOver, 1273 CanReturnOnFailure, 1278 QueueGiveBack, 1285 Failed; D:19 Out, 25 GetInfo, 43 Sliced, 58 SynQuery, 70 EtpQuery, 79 Synaptics, 121 EtpSignatureOk, 143 Elantech, 181 SmbPs2Identify; S:79-95,384-412 | Winhid takes PS/2 identification, mode policy, takeover, fallback, peer ordering and retry. Move the pad callback and data types in N:75-207 with it. |
| P:207 PkgLen, 226 EisaStr, 241 IdLike, 254 AddId, 267 IdsIn, 284 DeviceAround, 310 ReadAcpiIds, 349 AcpiWhitelisted, 360 AcpiForcePad, 371 AcpiHasId; D:485 IdEq, 496 InIds, 504 SmbPnpWhitelisted, 509 SmbPnpForcePad | Winhid takes pad firmware identity and allow/deny policy. Firmware table views come through its firmware adapter. SMBus PM access uses chip registers. |
| P:1448 SmbusService, 1477 SmbusShutdown, 1501 SuspendHosts, 1525 SmbusSuspend, 1531 SmbusSuspendHost, 1537 SmbusAbandon, 1558 ClearInputHistory, 1575 RestartPad, 1624 RestartPads, 1644 ResumeHosts, 1674 SmbusResume, 1680 SmbusResumeHost | Adapter takes controller service, power and drain calls. Winhid takes probe/poll scheduling, input history, pad reattach and give-back. Loss is per controller, with global shutdown visiting each controller. |
| P:1687 SmbusDescribe, 1705 SmbusInfo | Adapter reports the controller portion. Winhid reports the pad portion. |

### 8.2 Difference ledger

Replay result, register, clock and lifecycle traces for each existing controller profile under fake ops. Step 6 gates live use. Keep the 3.x
enhanced, managed 9x, legacy NT and WDM adapter conditions distinct.
Apply each convergence or one-copy fix in a separate commit with its
own failing-before test. Corrections needed on both paths are called out
separately from guards already present on one path.

| Difference and evidence | Class | Decision after compatibility replay | Test |
|---|---|---|---|
| A:75-96 and G:305-362,393-405,465-488 require live identity, BAR and a matching CM allocation of at least 32 ports for managed 9x, with acquisition from Appy. V:78-84 permits the legacy 3.x enhanced path without CM. P:173-193,1107-1155 uses bus 0 with multifunction filtering by default or up to eight explicit packed keys, including secondary buses. High bits and duplicates are skipped. W:395-423 uses started keys and translated resources. H:125-130 allows no-hook legacy operation but restricts the installed claim hook to bus 0. | PLATFORM NEED | Enumeration and ownership stay with the adapters. An explicit secondary key alone confers no legacy claim. Represent the agreed unmanaged legacy authority explicitly. Require a live grant for every access that touches the controller or PM/IMC. | Function .4 after .3 rejection, short/moved BAR, longer matching allocation, Appy order, legacy no-hook and bus-0 claim-hook cases, explicit empty/secondary/invalid/duplicate keys and translated window. |
| A:79-88 tries Intel class 0C/05 at 00:1f.3 then .4 and keeps one. H:178-199,328-359,547-565 uses PCI IDs irrespective of class, caps four, records revision, rejects FF revision in WDM and excludes ATI 4385 below revision 40h. | DRIFT | Use the controller catalog for exact known IDs and retain enumeration order and inventory caps in adapters. Unknown Intel compatibility is in 8.6. Hidden P2SB SMBus and unlisted original PIIX4 devices stay outside the match set. | Known ID with changed class, unknown class match, 4385 at 3Fh/40h, FF revision, duplicate and excess hosts. |
| A:86-88 and H:364-386 WDM reject high BAR bits; legacy NT masks them off at probe. Restore validates the current BAR and legacy repairs a cleared value (H:620-629). | FIX IN ONE COPY ONLY | Reject a high or otherwise unusable I/O BAR before claim or port access on all paths. | A BAR with the same low aligned base and high bits set must cause zero port accesses and no claim. Cover inaccessible config separately from high-bit truncation and a cleared BAR. |
| A:89-94 refuses I2C mode and can set host enable. Legacy H:388-412 can enable PCI I/O and clear I2C mode; WDM expects PCI I/O already enabled, rejects all-ones configuration on initial reads and can set host mode. H:631-653 has readback on restore; probe clears AUX before acquisition. Legacy claims before mode/Command validation and may accept all-ones probe reads WDM refuses; WDM may retain the already cached translated window until function stop (H:364-412, W:126-151,324-333). | PLATFORM NEED | Preserve mode and PCI-owner authority as profile inputs. Verify decode and host-mode readback before controller I/O. Probe and prepare may touch AUX only with a valid window grant and verified hardware hand-off. Otherwise defer AUX setup to an acquired transfer. | Before the first live binding, test a valid window grant with foreign INUSE or BUSY during probe and prepare and require zero AUX writes. Check acquire/AUX order, mode refusal or authorized conversion, denied writes, all-ones reads and disabled decode. Pin claim/map lifetime after each refusal and verify corrected immediate unwind and explicit access failure. |
| A:91 calls pci_enable, which updates Command and wakes PCI, restores saved nonzero BARs and the IRQ line after D-state change, clears INTx Disable and disables enabled MSI/MSI-X (C:65-85,813-850). H:388-398,590-647 has distinct initial decode and legacy wake handling. | PLATFORM NEED | PCI power and interrupt policy stay in the adapter. Keep the legacy write sequence for trace parity, then confine writes to authorized resources and preserve unrelated configuration via masked native-width updates. | PCI write trace, retained command bits, port authority and D0 readback after failed wake. |
| A:144-171 always selects E32B. H:195-196,387,818-939 excludes E32B on 2413/2423/2443/2483 and primes the first write byte, uses BYTE_DONE with up to 2,000 ten-us stalls per byte, learns count at the first read event and sets LAST_BYTE at i == len - 1 before acknowledging that event. It waits separately for terminal status and uses a 100 us abort stall. | PLATFORM NEED | Keep the silicon protocol. Verify count-one LAST_BYTE before expanding coverage. The first core retains the bounded polled path and its cadence. | FIFO counts 1, 2 and 32 in both directions, exact priming, LAST_BYTE and acknowledge trace, incorrect count and missing byte or terminal status. |
| A:73-205 has no FCH path. H:420-467,547-565 uses old PM 2Ch enable bit 0 and aligned base or new 00h bit 4 and high-byte base, rejects FF/FF, and uses new decode on AMD Hudson2 >=41h, AMD KERNCZ >=49h and Hygon KERNCZ. KERNCZ and Hudson2 >=1Fh use 02h/mask 18h/two ports, older AMD 2Eh/mask 06h/four ports, ATI chooses 2Eh or 2Ch via 2Fh bit 0. KERNCZ tests LPC register 40h bit 7 after accepting either AMD or Hygon LPC vendor, including cross-vendor pairings (H:459-465). After a valid LPC ID, an all-ones register 40h read appears to set IMC bit 7. | PLATFORM NEED | Share revision/decode/routing rules and the LPC IMC test. Enable FCH only where the adapter has authority over every required aperture. | Decode and selector thresholds on both sides of each revision boundary, FF/FF, disabled decode and LPC vendor/IMC matrix. Exercise denied LPC config, both cross-vendor LPC pairings, a foreign vendor, all-ones 40h and changed IMC requirement. |
| A:75-95 has one port grant. H:156-176,205-248,470-545 and W:200-279,291-323 use translated byte windows, PM at FED80300h/100h in WDM with decode check (KERNCZ 04h bit 1, otherwise 24h bit 0), then indexed CD6h/CD7h fallback. Track the decode bit even on fallback. Legacy AMD KERNCZ >=51h tries an 8-byte map; claim rejection aborts and map failure may fall back. WDM guards PM index/data with local IRQ exclusion. Both FCH paths add 32 controller ports and, if needed, 3Eh/3Fh for IMC. WDM translates auxiliary ranges on PCI bus 0 even for secondary-bus keys; its claim release and prior-claim re-report can fail independently of unmapping (W:209-241,264-265). | PLATFORM NEED | The adapter owns staged grant/map, final promotion and rollback, translated access and per-pair exclusion. Prove address provenance for each grant. Core interprets PM values and requires verified claim unwind under 8.3. Protect PM and IMC indexed pairs with the adapter's short access guard after parity. | Map success/failure, absent decode, claim rejection at each stage, indexed exclusion, partial unmap and zero accesses outside a live window. Test a started secondary-bus key against the historical bus-zero translation. |
| A:73-205 has no selector. H:251-269 caches the WDM indexed selector and can skip a read; legacy and MMIO read, mask and preserve unrelated bits. H:662-694 invalidates the cache on restore. | DRIFT | Re-read under the hardware semaphore and preserve unrelated bits. | Simulate firmware changing the selector and unrelated bits between transactions and while suspended. |
| A:102-141 uses i801 INUSE. H:773-815,860-865,943-950,990-1020 FCH asks for slave-control bit 4, checks grant, and on block operations sends IMC B4, then B5 on unwind/release (96h mailbox, up to 200 x 100 us per message, H:296-310). Failed B4 turns off future IMC messages until setup and the current operation proceeds. Restore selector before bit 5 release. FCH clears observed status, programs protocol before START, stalls 250 us, completes on idle even without INTR and checks for BUSY after KILL. FCH Acquire acknowledges a nonzero first status, then separately reads BUSY; zero skips both acknowledgement and second read. | PLATFORM NEED | Keep chip-specific hand-off and ordering, including busy-on-acquire unwind and retained hand-off when KILL leaves BUSY. Track the saved selector, base and IMC transaction state until authorized release. Failed B4 policy is in 8.6. | Denied semaphore, busy after select, success and both IMC timeouts, no IMC on byte requests, idle without INTR and delayed completion after KILL. Pin Acquire's separate status samples and acknowledgement independently of Finish. |
| FCH Poll samples terminal status, Finish rereads to test nonzero, and only then takes a third sample for the acknowledgement. Completion uses the first sample (H:943-953,990-997). | DRIFT | Replay independent observations. | Change flags between samples and include a zero second sample. |
| A:104-114 reuses one observation counter across sessions, overrides on observation 50 and writes INUSE on BUSY timeout. H:743-759 checks BUSY first and tracks time per host, with deliberate takeover at about 1 s. H:648-653 refuses wake cleanup when BUSY or INUSE on buffer-capable hosts. The NT timestamp uses now OR 1, which can wrap elapsed at the same even tick. | FIX IN ONE COPY ONLY | Apply NT's wake and BUSY protections, then use default fail-busy for foreign ownership. Keep deliberate takeover only as an approved silicon policy. Fix time origin in its own commit with a valid flag and unsigned elapsed from the real timestamp. | Repeated busy/foreign samples, simultaneous hosts, tick zero/even/rollover and no INUSE release when acquisition fails. |
| A:110-118,125-141,148-171 waits >5 ms for idle, >30 ms for completion and 100 us at KILL. It clears full W1C flags before start, clears E32B after block, leaves PEC off after block and leaves AUX alone for bytes. H:761-770,802-809,998-1047 clears observed start flags, clears stale AUX CRC status and programs PEC/E32B on buffer-capable parts, clears both AUX control bits on release and returns BUSY at acquire. Normal poll expiry is >100 ms with 500 us KILL; Sync retries BUSY up to >200 ms at 500 us intervals and PENDING at 50 us. NT buffered Poll checks >100 ms; paced Collect bypasses that check, taking up to 32 byte stall budgets plus a terminal budget (about 660 ms before abort). 9x may enter with IRQs masked. | DRIFT | Apply the converged i801 AUX and release rules in the next row after parity. Keep scheduler budgets as adapter/profile inputs and keep waits outside CPU locks. | AUX/control/status trace for each operation, persistent BUSY and scripted elapsed around all boundaries, with stalls and polling separately counted. Freeze clocks under bounded fakes and remove authority mid-byte and at terminal wait; enforce the live budget in 8.3. |
| On 9x completion, A:120-123,144-183 reads data then clears ST_CLEAR with ST_INUSE on release. Buffered NT i801 acknowledges sampled St & ST_FLAGS before DAT0/BLKDAT, then releases with ST_FLAGS plus ST_INUSE after AUX cleanup where applicable (H:802-809,943-969). Paced NT acknowledges each ST_BYTE_DONE after servicing the byte, then terminal St & ST_FLAGS and the full release mask (H:902-920). NT buffered acquire samples AUXSTS CRC independently and configures AUXCTL for byte and block traffic. 9x byte operations leave AUX alone. | DRIFT | Pin exact old ordering in characterization. After parity, converge buffered i801 on NT ordering in an isolated change: acknowledge sampled terminal flags before data, clear PEC/E32B on buffer-capable silicon, then release with ST_FLAGS plus ST_INUSE. At acquire, under verified ownership on buffer-capable silicon, read AUXCTL and separately acknowledge stale CRC status in AUXSTS if set. Before launch, write back AUXCTL with PEC and E32B masked off and E32B set exactly for buffered block requests, preserving unrelated bits. | Replay the same byte and buffered block read fixtures before and after convergence. Assert old 9x data-before-release, old NT acknowledgement-before-data, and converged NT ordering and AUX writes on applicable silicon. Seed AUXCTL with PEC and E32B both set and an unrelated bit set. Before launch, assert that the acquire write leaves PEC and E32B clear for a byte request, leaves only E32B set among those controls for a buffered block request, and preserves the unrelated bit in both cases. Check the separate AUXSTS acknowledgement when stale CRC status is set. Include invalid counts, paced read/write with BYTE_DONE and duplicate terminal flag writes. |
| A:129-140 can finish with BUSY and a terminal flag together. H:990-997 waits for idle as well on i801. Both i801 abort paths can release after KILL without checking for stuck BUSY (A:134-137,170-171; H:931-938,998-1017). | FIX IN ONE COPY ONLY | Apply the idle-before-result check to buffered i801. Add a separate stuck-abort check for both, with quarantine and no new transfer until recovery under a valid grant. | BUSY+INTR and BUSY+error followed by idle, then stuck KILL and safe later recovery. |
| A:144-172 accepts unchecked write counts but bounds read copies and drains excess. H:826-843,957-965 and N:65-73 validate block write count, port, readiness and active transfer, with read buffer assumed to hold 32 bytes. 9x reads HSTCNT to reset the index before writing FIFO data or after a valid returned count before draining; invalid read counts do not touch the FIFO. NT buffered Start/Finish reset via HSTCNT before FIFO use; native read and Collect write directly to a supplied buffer (H:943-965,1042,1075-1077). | FIX IN ONE COPY ONLY | Combine validated op/port/address/length/pointer admission with full-size staging, full valid-count drain and bounded delivery. Report actual wire length separately from copied length. | Write 0/33, invalid op/address/port or null span, malformed count 0/33, short and zero capacity with canaries and full valid drain. Pin both directions and malformed count with no FIFO access; assert short 9x copy after draining and NT full-size staging before a bounded copy. |
| A:140-195 uses -1 for failures, write length for block-write success and byte/count on reads. H:870-875,943-1022 distinguishes BUSY, PENDING, timeout, protocol error, NACK (DEV_ERR precedence) and other errors, returns zero on write success and also tracks transfers/errors/waits. H:968-973 reads address/command after relinquishing ownership on error. | DRIFT | Preserve diagnostic distinctions and old wrapper conventions. Capture request metadata before release and log typed events without further register access. | Return map, 00h and FFh data, combined error bits and trace with no command/address reads after release in the corrected path. |
| A:198-204,608,645-652 consumes one pending notify even when its address differs; start discards a pending latch and a matching notify can advance the poll. H:28-64,980-1022 and P:1347-1386 have no host notify implementation. | PLATFORM NEED | Publish polled i801 notify only under an authorized aperture and advertise capability explicitly. Dispatch the consumed source once. Preserve old discard and matching behavior in the 9x client profile. | Missing, matching, unrelated, repeated and lost notify, no notify read on unsupported or revoked owner, poll fallback. |
| A:586-631 drops one host and reprobes; there is no drain on loss. H:590-732,998-1017, P:1477-1555,1644-1683 and W:326-351 separate powered drain, per-host suspend/wake and software abandon. WDM vetoes query-stop and query-remove while started and running; actual STOP abandons and releases mappings, while suspend drains powered hardware (wdmmain.c:275-289,318-357; W:324-349). Legacy Intel can go to D0, wait 10 ms and repair a cleared BAR and decode; WDM relies on the PCI owner. WDM FCH checks decode and original base; legacy without a claim hook can adopt a changed base when no old hand-off is held. The split NT hook refuses any changed Base/PM/PM-kind/IMC tuple once Base is nonzero (H:670-697, src/host/nt/platsmb.c:60-86). NT retries failed restores after 250 ms except an outstanding FCH hand-off at the same base is retried promptly. | PLATFORM NEED | Share chip restore validation and retained hand-off. Keep adapter power, claims and retry scheduling. On loss revoke without status, KILL or cleanup I/O. Check grant and generation again on every access. | Revoke before/after START and mid-poll, unchanged/cleared/moved BAR, changed decode/base and IMC need with and without the installed hook, firmware-owned wake, late completion at old FCH base, per-host versus global drain and backoff. |
| A:46-47,95,586-593 stores one host in static state. H:103,116-153,328-359,413-416,530-544,567-586,731 uses allocated host records, formatted names and a WDM free path. P:1477-1493 legacy shutdown drains through pads and leaves the host registry in place. | DRIFT | Use explicitly initialized caller-owned contexts, typed counters and adapter formatting. Tie mapping/reservation release to the grant lifecycle and preserve legacy resident lifetime. | Interrupted setup at every allocation/claim/map stage, multi-host isolation, last reference after stop and retry without stale registry state. |

The client rows below record differences that leave with rdc-winhid.
Preserve their existing traces at the bus seam. Client corrections and
policy convergence belong in that repository with their own tests.

| Difference and evidence | Class | Decision at the client boundary | Test |
|---|---|---|---|
| A:586-638 and S:79-95 take one PS/2-selected pad, with /NOSMB and /NOTP in the caller. P:156-158,1042-1155,1170-1267,1448-1474 allows two pads, scans host/port/address, stops on a duplicate tuple, and supports direct and override probes. Mode 0 disables, default mode gates Syn by allowlist and ELAN hand-over by new-IC capability, mode 2 broadens hand-over and enables default direct ELAN. Peer presence/resolution gates direct traffic. | PLATFORM NEED | Keep settings, address selection and peer interlock in winhid. Preserve discovery order, then test 7-bit override validation and continuing past duplicates as client changes. Host inventory emits zero target transfers. | Modes, overrides, late peer, no peer, duplicate on first port and second host; assert zero addressed operations at registration. |
| A:595-625 receives kind/address from its PS/2 side (S:79-95 and src/input/ps2tp/ps2tp.c:207,324-362,861-865). P:207-379,1158-1267 and D:19-198,472-512 identify Syn by sliced queries and ELAN by knock/F8 and firmware/bus tests. Syn F5 and a 30 ms guard, and F4 on a lost F5 reply, differ from the 9x caller's preparation. NT scans DSDT/SSDT byte patterns around PNP0Fxx, caches eight IDs, excludes ForcePad and board 2722/LEN0036 in the default hand-over path. Direct overrides bypass normal identity filters subject to the peer gate. | PLATFORM NEED | Keep firmware ID policy advisory and PS/2 commands under the input owner's lock. Preserve record 0004 section 5.3 hand-over states on legacy; WDM probes only already-active SMBus pads. | Scripted PS/2 signatures, lost F5 ACK, board exclusion, ForcePad, override/peer ordering and no WDM PS/2 commands. |
| NT ELAN sends enable, optionally reads A3 and A1, then enters absolute mode (P:979-999). 9x sends enable, enters absolute mode immediately, reads dimensions and optionally A4 (A:545-558). | DRIFT | Keep the option placement in the client profiles. | Failed optional reads followed by successful mode entry on NT and failed A4 after successful entry on 9x. |
| A:209-249,397-398 uses FFFF slot invalidation, exact reads and one-block writes (mapping before oversize check). P:532-601,793-794 zeroes entries/destination, accepts short and long counts by copying min(actual, wanted), advances read address by 32 per chunk, chunks writes, treats zero write as no-op and propagates native errors. Both consume a slot on programming failure. A copies writes through a temporary block. | DRIFT | Keep the eight-slot mapping out of the core. Use explicit valid state and exact lengths for fixed registers after replay, with bounded short-frame rules where supported. | Mapping bytes, slot rollover and failure, first entry/sentinel, 0/32/33 lengths and short/long reads. |
| A:260-304 reads an extended presence size without a sufficient length check, can overrun initialized structure bytes and drops the high byte of the four-byte size. P:604-617 and D:204-261 check lengths/continuations and decode LE32, cap stored size at FFFF, track up to 64 registers and count all subpackets. A records 16 entries and 32 subpacket bits, uses a 256-bit presence map and clamps structure to 96; NT rejects structures beyond 128 and can accept missing trailing entries. 9x stores at most 16 present records across 256 bits and narrows decoded size to u16; NT indexes below RMI_DESC_REGS and saturates the size. | FIX IN ONE COPY ONLY | Carry over NT bounds and full size decoding in winhid. Add exact-consumption and checked offset rules before narrowing. | Short extended record, truncated continuation and trailing entry, high size byte, register and subpacket capacity, offset overflow. Include a single sparse high register and a four-byte size above FFFFh. |
| A:332-385 requires three F12 descriptors, reads up to 32 control-8 bytes for physical scaling, positive maxima and up to ten objects within 96 bytes. P:620-695 and D:269-290 require control/data descriptors, 4..16 control-8 bytes, allocate descriptor state, count subpackets, require a complete object and cap reports at 32. A reads six F11 query bytes from base, NT four from base+1, with the same bit-4 check and finger/max layout. NT permits zero maxima with Attach fallback. | DRIFT | Preserve geometry and report-size profiles in winhid, require a complete object and make any geometry fallback explicit. | F11/F12 geometry, missing query descriptor, oversize control, zero maxima, short object and multi-block report coherence. |
| A:388-479 and P:786-908 accept FD bytes 1/2 and scan descending six-byte PDT entries. A uses four pages/first empty/first working F11 or F12; NT uses eight/two empty, prefers first F12 without F11 fallback on setup failure, retains last GPIO, adds F03 and F34/F01 boot-loader checks and product logging. A requires nonzero F01 control, NT requires F01 discovery and treats the query product read as optional. A sets configured+04h and replaces interrupt masks; NT preserves 04h and ORs the first handled bit per function. Both clear pending status. | DRIFT | Keep setup in winhid. Retain bounded extended scan and boot checks as the convergence target, allow validated F11 fallback, and select NoSleep/mask policy from pad traces. | Sparse PDT, F12 failure with valid F11, boot-loader and unknown FD, zero F01 address, 04h preservation and full/first-bit mask and pending-clear trace. |
| A:411-447,455-465,501-506 shifts source masks without width validation and drops byte four on collection. P:824-827,855-858,883-900,1388-1395 requires 1..4 IRQ bytes and collects all four; individual helper shifts still need zero-source protection. | FIX IN ONE COPY ONLY | Retain the NT width checks and add explicit total-count and per-function shift validation in winhid. | No sources, bit 31, 33 sources and a zero-count function positioned at 32. |
| A:432-444,467-475,482-510 takes first working F30/F3A, uses startup high bits 0..2 as active-low buttons, treats failed read as release, and reads sensor on either IRQ. Static old button state can survive restart. P:699-784,912-968 and D:349-386,448-465 map GPIO presence, direction and pad/stick role, route clickpad and stick buttons separately, can retain contacts on a GPIO-only job and support F03 F6/F4 setup and signed stick packets. | DRIFT | Keep routing, complete report lengths, per-pad history and documented older-pad fallback in winhid. Preserve previous frame on suitable transport failures. | GPIO-only updates, truncated GPIO, bogus F03 status/bytes, signed stick motion and stop/start with button held. |
| A:494-530 accepts F12 types 1/4/6, F11 states 1/2, raw Syn Y and up to ten contacts. P:912-948 and D:297-347 accept 1/2/4 and F11 accurate state 1, flip/clamp Y and cap decoded contacts at five. Both exclude palm. | DRIFT | Device-family classification/orientation and engine limits are client policy. Validate report length against Data1Off before subtracting and use complete objects only. | Every object class and F11 state, Data1Off beyond count, partial object, orientation and contact caps. |
| A:536-561 reads A4 scaling, accepts >=3 dimension bytes and rejects zero maxima. P:975-1012,494-495 adds optional A3/A1 identity and clickpad metadata, requires exactly three dimension bytes and has geometry fallback. | DRIFT | Keep identity and valid optional resolution in winhid. Use strict dimensions with explicitly evidenced device exceptions. | A0 short/long/zero, A4 scaling and unavailable A1/A3 or A4. |
| A:563-580 handles compact 5D reports only and can emit invalid coordinates or a partial frame. P:1015-1035 and D:392-441 support 60 precision and 5E/5F stick, check coordinate range and require 27 bytes for touch. | FIX IN ONE COPY ONLY | Carry over format and range checks. Require all advertised contacts to fit the identified format while preserving demonstrated compact frames. | 5D compact and truncated final contact, 60 precision, 5E/5F, outside maxima and negative derived Y. |
| A:530,580,586,605-615 feeds direct contacts and one callback with physical dimensions. P:391-524,1558-1571,1652-1671 synthesizes 32-byte PTP reports, sends up records and batches over five slots, suppresses redundant idle, creates separate stick output when applicable. W:379-389 routes output by controller. | PLATFORM NEED | Keep per-source output and button history on the winhid side. Roll back partial attachment and release inputs on detach. | Same device frames through both outputs, contact ups, held buttons, stick attach before mouse allocation failure and no delivery after detach. |
| A:639-667 uses >=8 ms except on notify, waits up to 100 ms since last ELAN notify, clears on success, retries Syn setup once at 20 errors. P:1285-1298,1302-1443,1459-1474 uses jobs and 2 ms worker requests, 8/30 ms rate with 1 s activity threshold, BUSY retry, reset-triggered setup and hand-back or 2 s retry after >50 errors. Successful IRQ status can mask repeated job failure. | DRIFT | Keep cadence and retry in winhid. Distinguish BUSY from device failure, account success over a complete poll and keep request ownership through collect. | Lost notify, active/idle pacing, BUSY without device-error increment, reset and repeated job failure, retry thresholds. |
| A:586-593,627-667 and S:384-412 software-retire and let PS/2 recover externally. P:1273-1298,1477-1683 separates shutdown, powered suspend, abandon and restart, can retry failed PS/2 give-back after 2 s, and can send F4 after failed restart preparation without the split callback. L:123-131 tries give-back at shutdown. | PLATFORM NEED | Keep hand-back and PS/2 context in winhid, drain the host only on orderly paths, and deliver software-only revocation. | Powered drain versus hard loss, shutdown callback, failed give-back retry, regrant with fresh input history and no stale request. |
| A:394,452,477,559,618,665 and P:803-806,861-867,905-907,1009-1011,1687-1725 both omit the unknown FD byte from diagnostics. NT adds identity, geometry, counters and indexed listings, with negative indices insufficiently checked. | DRIFT | Keep redaction and log levels. Move pad text to winhid and drive controller text from typed events. Check negative and upper indices before lookup. | Exact unsupported-version redaction, boundary indices and offline host counters without port access. |

### 8.3 The core

| Path under src/core/smbus | Contents |
|---|---|
| smbus.h, smbus_internal.h | Private C contracts, request/result, controller state, immutable profile and register definitions. |
| smbus.c | Admission, dispatch, request token, byte staging, typed events and statistics, quiesce, service and revoke state. |
| smbi801.c | BAR/config validation, i801 acquire/release, buffered and BYTE_DONE transfers, KILL and optional polled Host Notify. |
| smbfch.c | Decode, PM selector, PIIX4-style transfers, semaphore, IMC mailbox and retained hand-off restore. |
| smbpci.h | Shared PCI catalog from src/smbus/smbtpnt/smbpci.h, with per-ID capabilities and an INF equivalence check. |
| test/ | Shared register/clock scripts, fake ops, expected profile traces and regression vectors. |

Use types from include/plat_types.h throughout (the sketch spells them
u8, u16 and u32). Build the same C89 sources with Open Watcom 2 in 32-bit
flat mode, MSVC 6 /TC and hosted gcc. The core includes no OS header, has
no OS imports, uses no file-scope mutable state and owns no locks. The
caller serializes calls into each context with its host gate. A short CPU
lock can protect admission or an individual indexed pair. Delays and
client callbacks occur outside such locks. FCH, non-buffered i801 and
Host Notify can be selected at build time where the adapter needs them.
The context and its <=32-byte spans are caller-owned. The core does not
need an allocator or a formatter.

```c
typedef struct SmbRequest {
    unsigned op;                /* SEND_BYTE, READ_BYTE_DATA, READ_BLOCK, WRITE_BLOCK */
    u8 port, addr, cmd;          /* addr is unshifted, cmd is data for SEND_BYTE */
    const u8 *write_data;
    unsigned write_len;
} SmbRequest;

typedef struct SmbResult {
    u8 data[32];                 /* a byte-data read uses data[0] */
    unsigned len;               /* actual count, zero on successful writes */
} SmbResult;

int smb_match(const SmbPciId *id, const SmbProfile *profile, SmbChip *out);
int smb_bind(SmbHost *h, const SmbChip *chip, const SmbProfile *profile,
             const PLAT_OPS *ops, void *host, const SmbOps *ext,
             void *ext_host, const SmbGrant *grant);
int smb_probe_pm(SmbHost *h, const SmbGrant *pm,
                 const SmbLpcFacts *facts, SmbFchRanges *out);
int smb_promote(SmbHost *h, const SmbGrant *full, const SmbFchRanges *ranges);
int smb_info(const SmbHost *h, SmbInfo *out);
int smb_start(SmbHost *h, const SmbRequest *req, u32 *token);
int smb_collect(SmbHost *h, u32 token, SmbResult *out);
int smb_notify(SmbHost *h, u8 *source);
int smb_quiesce(SmbHost *h);
int smb_restore(SmbHost *h, const SmbGrant *grant);
int smb_service(SmbHost *h);
void smb_revoke(SmbHost *h);
```

Use the platform ops of section 5 and the subject's indexed-byte
read/write ops. The latter perform one indivisible index/data pair from
the driver's point of view. The core supplies index values and sequences
the pairs. Grants describe windows by opaque handle and extent. I/O and
MMIO ops are ordered byte accesses with a status independent of the byte
value, so FFh data remains valid. PCI ops take BDF, offset, width and
value. Power preparation and staged grant promotion are adapter actions.
For FCH, bind and restore use the same staged contract. In Provisional,
the core probes only the authorized PM aperture and derives host range, route, PM kind and IMC requirement using separately authorized LPC facts passed by the adapter. The adapter claims and
maps those exact ranges, checks that the provisional generation and
decoded tuple still match and promotes the complete grant before Ready.
Represent provisional, ready and retired states explicitly. On failure
or revocation, retire tokens and unwind partial maps and claims in
reverse order, with hardware cleanup only while authorized. The core
requires separate verified outcomes for map retirement and claim
release or restoration. Unverified claims block reuse under the
quarantine rule below. The FCH claim unwind test injects release and
prior-claim re-report failures at each applicable stage and checks
exclusion after successful unmap. Platform callbacks provide a wrapping 32-bit time source, bounded stalls and
structured logging. Full-width translated addresses stay in the adapter.

A transfer is one of the four declared operations. Check the operation,
port, address and spans before hardware access in the converged API.
Copy write bytes at admission. Collect returns a complete result or a
status such as PENDING, BUSY, NOT_READY, NACK, IO_ERROR, TIMEOUT,
BAD_LENGTH or UNSUPPORTED. Notify distinguishes valid source, no event,
unsupported and revoked. Synchronous transfer is an adapter pump using
the selected timing profile. A request token belongs to its opening client
and controller generation at the adapter boundary. A competing client
cannot collect it, and a replacement generation cannot inherit it.
Close invalidates outstanding tags immediately and transfers ownership
of any abandoned request to the provider worker. The worker retains
staging and controller storage, drains or recovers the hardware slot
under a live grant, discards the result and releases its reference.
On revocation retire it in software and retain unresolved hardware
state for authorized recovery. A new tag is valid only in its own
live handle generation after the slot is available. Test last close
after Start and revocation during promotion and drain.

Quiesce closes admission, drains under a valid powered grant and can
return pending. Restore checks decode and hand-off before reopening.
Revoke closes admission and invalidates tokens without hardware access.
An op that sees revocation stops the sequence, including KILL or status
cleanup. The adapter guards each physical access against grant withdrawal
and waits for software callers to leave before unmapping or reusing
storage. A powered, still-busy FCH hand-off remains quarantined at its
original base and routing until it can be released under that grant.
An unacknowledged B4 or B5 also leaves the hand-off unresolved even
with an idle engine. The old path clears NotifyImc after B4 failure and
ignores the B5 result (H:781-815). The recovery path retains pending
mailbox direction and original authority, closes admission, and waits
for verified return of the hand-off or a platform reset that proves
the state clear. Before the first live binding, require effective
exclusion for unresolved hand-off or claim state at the original tuple
across stop and rebind. This amends record 0004 section 3.1 for affected
live WDM FCH function stop, remove and surprise removal. In each path,
retain or release claims only under this section's rules.

For the SMBus source accessors (question 4), the winhid adapter satisfies
its "release after use" by handing the claim back to the platform claim
owner. Under the source binding, the owner is the platform claim code
in the image that made the claim, including when that code runs in the
winhid image. The owner retains the claim and exclusion at the original
tuple across adapter exit, stop, remove, surprise removal and rebind while
BUSY persists, an IMC acknowledgement is missing or claim unwind is
unverified. Keep the claiming image loaded while the hand-off or claim
state is unresolved, including after last-device remove. For example,
retain a device object until the state is verified clear or the system
restarts.

Treat unload with unresolved state as forced loss. Keep the claim and
exclusion until system restart and preserve the original tuple and
quarantine state across unload. A reload starts quarantined at that tuple
with admission closed. Forced loss permits software retirement without
further port or MMIO access. Release after forced loss is possible only
by a platform reset that proves the state clear, since verification
requires port access. With live authority, release requires verified
unwind and hand-off completion or such a reset. Before admitting the
live path, prove that exclusion and quarantine can be retained across
the full lifetime.

Test retained exclusion for stuck BUSY, late B4, unacknowledged B5 and
unverified claim unwind through source adapter exit, core drain and
actual stop, restart, remove and surprise removal entry points, with
powered and forced-loss cases. Test last-device IRP_MN_REMOVE_DEVICE
with the image held, unload with unresolved state and reload in
quarantine at the original tuple. Verify zero hardware access after
forced loss and release only by platform reset.
Test indexed exclusion with two contexts sharing each physical pair. After failed i801 idle/KILL, keep admission closed and retain unresolved ownership until verified recovery. Apply the AUX ownership gate in 8.2 to diagnostics. Capture them before release or use saved data.

Before FCH promotion, obtain separate authorized LPC config-read facts, including 40h when needed. Reject denied and all-ones reads. Retained IMC state belongs to the old tuple and grant. Recover only with explicitly verified authority for that tuple, then discover, verify and claim the new tuple before reopening. Otherwise quarantine.

The core requires provider-owned paced launch and byte service in an admitted passive task or Appy context with interrupts enabled. Keep them in one operation unless the split service in question 30 meets measured bounds from START to first service and between bytes. Admit hardware START only when the service bound is assured, including one-byte reads. Public Collect retrieves the saved result independently of service timing. Allow at most 32 byte waits and one terminal wait of 20 ms each, with a separately bounded abort and a distinct buffered deadline. The paced i801 launch test delays Collect, covers one-byte LAST_BYTE and terminal completion, and injects masked entry, frozen time, close and withdrawal before launch and during service. Gate the first live binding.

### 8.4 The thin layers

- **src/dos.** The current DOS, real-mode and standard-mode shipping
  configurations carry no SMBus client or controller probe
  (docs/design/0001-9x-host.md:756-761; src/host/9x/build.cmd:56-61,80).
  Keep the flat module calling convention and optional service discovery
  here. The table is unavailable in those configurations. Build and test
  the portable controller with the same flat compiler independently of
  shipping inclusion.
- **src/vxd.** PLAT.386 supplies the established legacy candidate policy.
  Until 9x Step A, PLAT.VXD owns the SMBus CM grants, BDF retirement,
  Appy-time acquisition, timer and nested-entry path (V:78-84,539;
  G:248-252,333-362,393-405). Preserve the old start gate through the
  handover. At Step A, RDCHID.VXD owns that SMBus path with its in-image
  SMBus host and client through RDCSMBD.INF. PLAT.VXD retains generic
  platform resource handling (record 0006 section 7.1). Gate removal on
  proof of the RDCSMBD.INF binding, working pad input, PS/2 peer handover,
  and teardown on stop or lost grant. Before Step A ships, cite the
  winhid readings on 95, 98 SE and Me and complete the broader guest
  matrix in winhid record 0001 section 14. The surviving platform portion
  of smbtp.c applies to PLAT.386 and to a later provider seam only.
  Winhid takes PS/2 recovery and pad polling. On a stop or lost allocation,
  close admission and retire the generation before subsequent register
  accesses. Preserve the existing DOS/enhanced VxD hand-over and 9x
  coexistence gate (V:1011-1064; record 0001 section 5 for handover and section 6 for coexistence).
- **src/nt.** Legacy NT retains passive worker and pause/drain, claim
  reporting (src/host/nt/platsmb.c:83; L:90-114), PCI/HAL configuration
  and the raw NT 3.1 fallback (src/host/nt/ntos.c:344-427). WDM retains
  started-function resources, translations, PM/IMC claims, D-state and
  PnP gates and per-host software retirement (W:126-168,200-279,326-351).
  Entries execute at PASSIVE_LEVEL. Keep x64 mapping widths and the
  legacy import set. Move mouse-port creation, pointer routing and
  PS/2 callbacks to winhid at the verified handover. Provider startup is governed by question 25. Publish software-only discovery before input binds, including on WDM independently of the Mouse child. An authorized client requests prepare; enforce Smbus=0 in the provider before hardware access and DisableMouse in the input package before child/port creation. Require client startup acknowledgement before enabling input transfers. Test absent/late clients and failed legacy port or WDM child creation separately.

The following transfer table and discovery routes are proposals for the
separate binding decision in section 13. They have a separate version
and identity from I2C. Agree the public header under 10.3 and questions
4, 30 and 34 using the shared conventions in 10.4. N:11-73 is the existing in-image transfer
contract. The legacy NT kernel-only PAD_SMB_IF v1 is a separate exported
pad peer table (src/host/nt/padif.h:10-40, padif.c:43-97; L:41-50).
Preserve its binary layout, query and peer semantics in the thin
compatibility endpoint while clients migrate. The endpoint delegates pad
callbacks to winhid and pins the provider during invocation. Bus queries
do not return the pad table. Keep I2C_BUS v1 and I2C_IF v1 intact.

Serialize replay, attach, withdrawal and exactly-once detach per generation. Pin callback code, context and provider until invocation returns. Replay runs before later detach or is cancelled before delivery. External unregister drains callbacks before returning; self-unregister cancels future dispatch with final release after return. Dispatch outside the controller gate. Mark powered orderly notifications separately from software-only loss. Use record 0006 section 2.2.1 for ordering. The WDM transport PDO handles the query with a parent lifetime/grant reference under the proposed binding; question 11 decides the endpoint. Test detach versus replay, unregister versus callback, child stop and last reference across surprise loss.

Amended by record 0009: section 2.6 specifies the concrete version 1
runtime discovery, declarations and ownership rules for the
distinct-provider path described here.

The SMBus v1 prefix supplies size, major version, capabilities and
reference/release. Its required calls enumerate ready and offline
controller identities and port counts, open/close an opaque
controller-and-port handle, transfer, and register/unregister lifecycle
notifications where the host uses callbacks. Transfer takes an operation,
unshifted 7-bit address, command and explicit spans. Block read reports
both actual wire count and copied length, with explicit short-capacity
status if the caller supplies a smaller span. Optional size- and
capability-gated entries provide start/collect and polled notify source.
Open matches the expected inventory generation before preparing hardware
and pins that generation on success. Each call rechecks it. A table reference holds the provider image and a call holds
its context until it returns. Late registration replays already-started
owners. Suspend closes admission and drains while powered, resume
publishes readiness after restore, detach invalidates the generation.
Deliver callbacks outside the controller gate. No user-mode or 16-bit
native-pointer entry is added.

The v1 table has the following operation shapes. Handles are opaque and
provider-owned. Request tags are scoped to the open handle. Size, version,
flags, packing and the per-target call convention are part of the ABI.

```c
int Inventory(void *provider, unsigned index, SmbBusInfo *info);
int Open(void *provider, u16 bdf, u8 port, u32 generation, SmbBusHandle *handle);
void Close(SmbBusHandle handle);
int Transfer(SmbBusHandle handle, const SmbBusRequest *request,
             SmbBusReply *reply);
int Start(SmbBusHandle handle, const SmbBusRequest *request, u32 *tag);
int Collect(SmbBusHandle handle, u32 tag, SmbBusReply *reply);
int Notify(SmbBusHandle handle, u8 *source);
```

Inventory has an explicit end status and copies identity, generation,
readiness, capabilities and port count. SmbBusRequest has an op, address,
command, write pointer and write length. SmbBusReply has a caller read
pointer and capacity plus returned copied and wire lengths. Start never
retains a client's buffer pointer. Transfer and Collect take the read
span at the point of delivery. Reference/release cover both the base
table and optional operations. Registration provides attach, detach,
suspend and resume events for the matching generation where callbacks
are used. A late query of a WDM transport child uses normal PnP start
and stop for those notifications.

Apply record 0004 section 5.2 and record 0006 sections 2 through 4 to
discovery. NT 3.1-4.0 uses the named provider and a distinct internal bus
query IOCTL, with a file reference and a table reference. WDM uses
IRP_MN_QUERY_INTERFACE with a dedicated GUID and INTERFACE references.
The recommended WDM child binding is in 8.6. On 95/98/ME a dedicated
PLAT service returns the table. PLAT.386 uses the validated system-VM
INT 2Fh AX=1684h entry and V86 bus query convention for a separately
identified table. Preserve existing I2C ordinals and limits. A DOS
flat-module slot can advertise availability by size/capability when a
provider is compiled in, with the 16-bit thunk unchanged. Validate
version, returned size, mandatory callbacks and optional prefix extent.
Specify calling conventions for the Watcom VxD/module and NT kernel ABIs
and test packing and reference lifetime on each supported target.

For targets or later builds that retain a distinct SMBus provider, agree
the provider/client seam and transfer table in a separate binding
agreement before removing the in-tree SMBus client or its required peer.
Land a working replacement at the actual binding and verify end-to-end
transfer, PS/2 handover where applicable, input delivery and teardown.
Task 3.2 supplies the separate 9x VxD. The 9x Step A removal gate uses
the in-image RDCHID route above.

The provider queues managed preparation through Appy under a scoped ConfigMgr grant. A deferred Open returns no handle and readiness or retry remains generation-scoped. The peer owns the aux transition: keep PS/2 active while waiting, then enter HANDING under the peer gate, quiesce it and commit SMBUS only after provider readiness and the client handshake. Cancellation, failed preparation or loss retires the pending generation and returns the peer to PS2 or detached on physical loss. Only one decoder runs. Test deferred-ready, retry, loss during HANDING and failed preparation with PS/2 restoration before deleting either old peer.

On DOS the 8042 and aux port have one owner per boot. At Step A the
platform's DOS pad code leaves: pad commands, the IRQ 12 queue mode
and its core decode and callback delivery (platdos.c:304-482;
winstor.asm:1105-1135,1145-1212), and pad parking at hand-over. Until
Step B the in-tree DOS I2C client stays. Without /NOKBC it delivers
through the existing 8042 injection queue, D3h and D2h, INT 15h C2h
state tracking and the real/standard-mode mailbox. With /NOKBC, which
the rdc-winhid installer sets, plat_mouse and plat_mouse_abs write
relative and absolute pointer events, button levels and both wheels to
the event ring (record 0006 section 4.3), and the platform performs no
8042 or aux I/O. Rdc-winhid's DOS core drains the ring and delivers.
This amends record 0006 section 7 for DOS. At Step A and on rollback,
verify zero platform 8042 port accesses under /NOKBC, I2C pointer
delivery through the ring with winhid's PS/2 pad active, and the
unchanged injection path without /NOKBC, including BIOS chaining, the
mailbox and D2h wheel keys. At Step B, verify the replacement client
on the same ring through core polling (corent.c:113-127) and the
resident ring ABI (winstor.asm:253,1314-1318; corent.c:37-38), then
retire the remaining DOS 8042 input code. Keep the loader, generic
dispatch and resident ring service.

Use the existing `ring_put_pointer` writer in evring.c for the /NOKBC
path. Winhid drains the events in its serialized INT 08h/28h poll.

Keep the 8042 command-byte audit and fixes with each path for as long as
it can run. Verify writes and restore, aux reply filtering and handling of
ambiguous in-flight non-aux bytes on command-byte reads. Split N:192-207
at the applicable NT handover gate:
split init, service, suspend, resume and diagnostics by responsibility.
Controller lifecycle, transfer service and controller diagnostics stay
with the provider. Pad service, input suspend/resume and PS/2 callbacks
move with the client.

Preserve the startup gates as compatibility policy through handover.
9x prepares the controller only on a permitted pad start. NT latches
one-time init before an early exit when Smbus mode is disabled. Split NT
also gates init on pointer-port creation (A:599-608, P:1107-1122,
L:91-102). A zero Smbus setting continues to suppress controller access
while the default and forced pad selection remain client policy.
Characterize no-client, disabled-mode and failed pointer-port startup
before removing the original path. Question 25 governs independent
provider startup.

Keep the WDM image-wide barrier in the compatibility adapter:
wdmmain.c:206-222 gates controller starts after the image starts, and
:275-289 sets RestartRequired and stops the image on controller surprise
removal. W:437-449 abandons all SMBus hosts. Apply question 38 at
handover. Exercise actual PnP query, cancel, stop and surprise removal
with the client child bound and two hosts, and check powered suspend
separately. Verify child-first orderly drain and forced-loss retirement. Incremental binding and
unaffected-host survival require separately approved and tested changes
(question 26).

The agreed binding declares reference and register/unregister signatures, packing and callback conventions. Test replacement at the same BDF and port between Inventory and Open. The stale Open fails before preparation and a fresh Inventory permits binding. Under question 34(a), Start rejects without a tag or returns PENDING with a generation-bound tag for every accepted request, including inline completions. Collect delivers the saved result and retires the tag on delivery, including short output. Test a read that completes before Start returns with both full and short Collect spans, including copied and required lengths. Verify flat cdecl and production NT ABI details from section 4.

### 8.5 Tests for the subject

Keep existing external assertions and fixtures where their boundary
survives. Tests that include implementation files or simulate both
layers require staging or seam changes. They cannot all carry over as
unchanged source files.

| Existing test | Use after the split |
|---|---|
| src/smbus/smbtp/test/smbtest.c:8-164,213-381 | Preserve .4 selection, grant denial, buffered FIFO/notify and BDF retire traces. Move the real gesture, RMI and ELAN assertions with winhid. The integrated fixture currently includes A directly and completes controller transfers immediately. |
| src/host/9x/test/tvxdlife.c:1195-1210,4468-4489,4574-4705 | Keep the Appy, allocation, stale-owner, park/resume, backoff and stop cases as adapter acceptance. Replace client mocks at the new bus seam. PS/2 recovery assertions follow winhid. |
| src/smbus/smbtpnt/test/tsmbtp.c:47-288 | Carry the decode/PS/2 vectors and assertions unchanged with D in winhid. This fixture does not test host registers. |
| src/smbus/smbtpnt/test/tsmbpm.c:18-20,27-336,462-967 | Preserve host fake clock, i801/FCH/IMC, stuck drain, decode, wake and original-base hand-off scripts. Separate pad retries and history checks. Retain ICH3 bad count and stuck-final-completion cases. |
| src/smbus/smbtpnt/test/tsmbown.c:20,282-531 | Retain legacy/WDM ownership, many candidates, translated port, revoke, PM fallback, claim and selector cases. Its inclusion of P requires rebinding the fixture to the adapter. |
| src/host/nt/test/twdm.c:1036-1054,1159-1198,1326-1334; src/host/nt/test/tpadif.c | Keep claim/map assertions and the pad v1 ABI/hand-back assertions. Move client-side checks with the compatibility endpoint's client. |
| src/smbus/smbtpnt/test/qemu/smbus-touchpad.patch:1,368,597,801-822,859 | Keep AMD FCH grant, transfer and recovery coverage with the provider and supply ELAN/RMI4 models to rdc-winhid under question 37. Preserve paired guest transfer, peer handover and teardown proof across step 1. |

Freeze the original traces first. Build the same C89 core and vector
files with both target compilers and hosted gcc. Run each profile in
each executable through the same fake register and clock ops. Compare
exact return bytes, register order and width, W1C values, FIFO accesses,
clock/deadline events, claims and releases, and final semaphore, selector
and IMC state. Run each ledger regression against its own baseline.
Add successful BYTE_DONE vectors, status overlap and stuck abort,
selector change by firmware, simultaneous clients with wrong/stale token,
revocation between each access, and grant/map failure injection. Include
C89 compile, ABI packing and NT import/link checks and absence of the
disabled backend from the DOS shipping map. Check provider registration
and removal with no winhid client, winhid loaded first, concurrent
close/collect, and no input delivery after detach. Real hardware is needed
for FIFO service timing, LAST_BYTE, KILL, and IMC ownership proof.

### 8.6 Decisions needed

- **WDM client binding.** (a) Recommended. The SMBus controller enumerates
  a transport child on each controller admitted by the image start gate. A winhid
  function driver binds to that child, queries its scoped bus interface and owns the mouse child and output. The provider's query handler pins software lifetime and checks the current grant. Remove the consumer
  before the provider releases mappings; handle surprise removal with
  software-only retirement. Decide the new child ID and INF transition
  together because W currently creates PLATSMB\Mouse itself
  (W:40,395-434). (b) Keep that child identity with a winhid binding and
  move the input role through the existing child stack, subject to a
  retail PnP check of class connection and removal order.
- **Unknown Intel parts and FCH coverage.** (a) Recommended. Keep the
  class-only 9x path as an explicit compatibility option until known
  affected IDs can be cataloged with verified FIFO capability. Enable
  FCH only in the existing NT adapters until a VxD can claim PM, host
  and IMC windows. (b) Require exact IDs for every supported binding
  immediately after parity and accept loss of unknown class-matching
  hardware until identified.
- **Arbitration when firmware fails to respond.** (a) Recommended. Default
  to fail-busy on foreign INUSE and fail a block operation after a required
  IMC B4 timeout. Unwind only verified hand-offs; otherwise keep the
  controller unavailable for the recovery in 8.3. Require evidence before admitting a takeover or IMC bypass
  profile. (b) Retain the historical overrides on individually validated
  hardware with a measured time budget. Keep resume's no-takeover rule.
- **Paced i801 service.** Apply question 30 and the launch and service
  gate in 8.3.
- **PCI state on orderly detach.** (a) Recommended. Keep the existing
  ownership-specific disposition until evidence identifies which saved
  PCI fields can safely be restored; release reservations after verified
  hand-off and claim release under 8.3. (b) Restore verified original fields under the live
  grant before release where the PCI owner authorizes the writes. Neither
  path performs hardware cleanup after forced revocation.

## 9. PCI resources and relocation

The relocation direction is from above 4 GB into a reachable aperture below
4 GB. Share PCI configuration decoding, resource inventory and relocation in
one core. Keep the authority to probe, claim or move resources in the host.
DOS boot and WIN4G run before managed enumeration. Legacy NT has an
opt-in global pass and a claimed-function path. Managed 9x and NT WDM
consume assigned resources. See records 0001 sections 2 and 5, 0002
sections 3 and 5, 0004 sections 2 and 5, and 0006 section 2.

### 9.1 The two copies compared

The following keys name the current files. A key followed by a colon and
line number refers to that file.

| Key | File |
|---|---|
| P | src/common/winusb9x/pci.c |
| R | src/pci/pcirelocnt/pcireloc.c |
| B | src/common/winusbnt/pcibar.h |
| W | src/pci/win4g/w4gplat.c |
| A | src/pci/win4g/win4g.asm |
| O | src/host/nt/ntos.c |
| U | src/host/nt/platutil.c |
| S | src/host/nt/platscan.c |
| C | src/host/nt/platclaim.c |
| V | src/host/9x/vxd/pnp.c |
| E | src/host/9x/core/corent.c |
| I | src/i2c/i2chidnt/i2cctrl.c |
| D | src/i2c/i2chid/dwi2c.c |
| N | src/host/nt/wdm/wdmi2c.c |

| DOS/9x | NT | Correspondence |
|---|---|---|
| cfgaddr, pci_rd*, pci_wr*, pci_present (P:4-62) | PciLookup, PciPortAccess, OsPciRead/Write (O:344-427) | Same mechanism #1 address for legal BDF and aligned offsets, same aligned write lanes. Narrow read width and latch handling differ. Presence probe and backend selection serve different purposes. |
| pci_fill, pci_scan (P:65-126) | PlatScan (S:12-60), ControllerId and AssignedWindow (N:39-120) | Same identity/class fields for valid IDs. The general sweeps use the same bus/device/function limits and function-zero multifunction rule. The WDM owner gets its BDF from the PDO. |
| use, bar_size, collect_function, overlaps (P:139-201,381-386) | RlAddW, RlOverlaps, RlSize32, RlScan (R:41-74,109-155) | Same low memory BAR address mask and type-0/type-1 slot counts, skip I/O and consume wide high slots. Both save the BAR, write a sizing mask and restore it where they probe. The overlap predicate agrees after endpoint conversion for ordinary ranges without ancestor exceptions. |
| mcfg_load, mcfg_ranges, ecfg, rebar_ctl (P:209-275) | RlHoleBottom, RlExtMap, RlShrink (R:162-203,277-322) | Both exclude ECAM, map a BDF page and compare ID to conventional config. Both walk extended capabilities from 0x100 with ID 0x15, a next pointer and a BAR-index match within at most 64 hops. ECAM source and ReBAR writes differ. |
| collect_used, parent_window, find_gap_al, pci_relocate (P:280-445) | RlScan, RlHoleBottom, RlBridges, RlWindow, RlSetWindow, PciRelocateBar (R:123-203,231-271,329-417) | Both seek the highest fitting aligned low address and move one wide BAR by preserving its low attributes and clearing its high dword. The routing, sampling, command and result contracts differ. |
| win64_above, drv_class, add_item, collect_fn/bus, calc, assign, in_group, shrink, write_group, group_drv, pci_relocate_all (P:473-768) | PciRelocateAll, PciRelocateBar, RlSetWindow and RlShrink (R:266-321,329-504), NT wrappers (U:238-285) | Both collect paired high BARs and prioritize large requests. DOS/9x packs children into whole prefetch windows. NT opens non-prefetch windows for individual moves and then has a cleanup pass. |
| pci_bar_mem, pci_bar_io (P:772-788) | ReadBars (C:39-87), I2cPciProbe (I:725-744), AssignedWindow (N:84-120) | The common operation is decoding a BAR. The getter can move a BAR, the legacy NT host reports claims, and WDM matches assignments. |
| pci_intx, pci_find_cap, pci_wake, pci_enable (P:792-850) | FindCap, I2cPciProbe, RestoreController (I:687-744,1781-1795), RestorePciD0 and EnablePciMem (B:10-62) | Same capability-list status bit, initial pointer location for type 0/1, pointer masking, ID match and 48-hop bound. Both have D0 and command preparation. NT resume adds guarded BAR repair. |
| WIN4G Control and services (A:20-89, W:15-55) | Legacy image init and wrappers (src/host/nt/img_rel.c:8-22, U:250-285, O:485-501) | Early entry, configuration, mapping and diagnostic adapters. The relocation loops have no timing call. |

### 9.2 Difference ledger

The first common PCI core reproduces both current behaviours bit for bit on
the fake fabric through compatibility profiles and host adapters, including
access width and order, chosen addresses and wrapper results. Profiles
describe the DOS/9x legacy single and boot paths and the NT legacy single
and boot paths. Managed assignment paths retain their own adapters. The
decisions below describe the disposition after parity. Each DRIFT difference
is resolved in its own tested commit. Each FIX IN ONE COPY ONLY gets its own
commit applying the fix to both, with a vector that fails before it.
PLATFORM NEED differences remain explicit adapter policy or profile data.

| Difference and current evidence | Class | Decision | Test |
|---|---|---|---|
| Backend. DOS/9x uses direct mechanism #1 and checks CF8 before scan and boot move (P:4-62,88-94,694-699). NT resolves HAL get/set as a pair, falls back to a port cycle if either is unavailable, and has no matching CF8 presence probe (O:344-427). | PLATFORM NEED | Keep backend and phase selection in the adapter. Share address/lane encoding for legal mechanism #1 requests. Only a raw backend can use a latch probe. | Paired HAL, each export missing, raw latch absent, and legacy NT fallback without an extra probe. |
| Serialization. DOS/9x saves IF per cycle and around sizing and moves (P:9-49,150-164,434-440,648-682). NT initializes a driver-local lock during backend lookup and acquires it per fallback cycle, with no whole relocation exclusion in R (O:344-386, R:111-116,337-341,400-409). | PLATFORM NEED | Host initializes the backend before admission, holds its operation/owner gate across the session, and serializes each raw cycle separately. Local exclusion covers participating callers. Firmware and other drivers require platform ownership or an exclusive boot phase. | Nest saved IF, interleave competing calls, assert balanced cycle locks and reject a stale lease without a write. |
| Lanes and latch. DOS/9x reads narrow values by shifting a dword, uses off & 2 for word writes, and leaves CF8 set except for its save/restore probe (P:9-61). NT uses native widths at off & 3, masks device/function and clears CF8 after fallback (O:358-386). | DRIFT | Validate BDF, offset, width and alignment. Use native widths and one saved-latch convention in the converged direct backend. | Exact CF8/CFC, byte lanes, word lanes, aligned dword and malformed offsets, with initial nonzero latch. |
| Transfer errors. DOS/9x has width-sized reads and void writes (P:9-49). NT reports short reads as a full 0xFFFFFFFF even for narrow accesses, and discards the HAL write count (O:389-427). | DRIFT | Give config access separate status and value, carry exact transfer count failures, and verify critical writes. | Distinguish successful FF/FFFF from short reads and reject a partial write or an ignored write with successful status. |
| Presence test. DOS/9x rejects vendor zero or FFFF (P:70,102,322,354,567,708). NT's sweeps reject only the whole zero/all-ones dword (R:132,240,436,471,482, S:35). | FIX IN ONE COPY ONLY | Use the vendor test everywhere in enumeration and distinguish absence from failed access. | Mixed device/vendor dwords, absent function zero and holes in a multifunction device. |
| Enumeration and snapshots. DOS/9x fills IRQ/class/revision and six raw type-0 BAR slots, with zeros for other headers, and still reads headers beyond output capacity (P:65-126). NT has live probes and inventory side effects (S:28-59); its ancestor scan can visit functions 1-7 on a single-function device while still searching (R:231-249 versus R:155,455). | DRIFT | Share a lazy iterator with explicit completeness, typed header-aware BAR decoding and optional caller snapshots. Keep class policy/probe callbacks in the host. | Type 0/1/2, exact versus short capacity, failed inventory read and counts of header and extra function reads. |
| Ownership and address form. DOS scans after an optional boot move (E:49-50). CM checks live enumerator identity, a matching BAR0 base with at least 4 KiB and no high half, or a matching i801 port grant (V:305-343). NT remembers eligible inventory regardless of claim success, claims original BARs, moves and re-reports (S:19-52, C:148-215). WDM associates PDO BDF with raw and translated resources, rejects above-32-bit translated extents on x86 and builds relocation stubs (N:39-129, U:238-248). | PLATFORM NEED | Keep those adapters and grant gates. Supply distinct PCI bus, physical and translated addresses. Read-only inventory alone conveys no authority to map or write. | Wrong identity, short/mismatched CM grant, failed legacy claim, and WDM high raw BAR with translated resource and zero relocation writes. |
| Invocation. DOS /NORELOC gates boot-wide move only, /ALL4G widens it, and the legacy getter can still move on demand (E:49, P:772-781). WIN4G uses Sys_Critical_Init and [WIN4G] All4G default 0 (A:48-56, W:37-55). NT per-BAR wrapper defaults to 1 and permits any nonzero value, combined scan runs global only at 2, and standalone platrel defaults to 0 and runs only at 2 (U:274-285, S:24-26, src/host/nt/img_rel.c:10-16). | PLATFORM NEED | Keep phases, entry points and current defaults. Treat global selection and individual authority separately. See 9.6 for the scope of /NORELOC. | DOS option pairs and later getter; WIN4G control messages and profile strings; NT missing/0/1/2/3 for each wrapper. |
| Default boot selection. The inherited WINDRV class filter admits USB, audio, storage, SD and selected Intel classes; one matching item selects its whole group (P:487-496,686-729). NT global tries all candidates, while the NT host's owned path is for claimed functions (R:428-463, S:45-52, C:154-189). | DRIFT | Preserve selectors for parity and keep class selection outside the planner. See 9.6 for the long-term default. The historical filter supplies no driver scope or grant. | Mixed-class siblings and unrelated root BAR, selected with default and explicit all. |
| BAR helpers. DOS/9x assumes caller bounds, reports size zero, may move during a memory lookup, updates a cached low dword and truncates I/O to 16 bits (P:772-788). NT uses live config and supplied memory length or 4-byte I/O claims (C:39-87). Legacy I2C requires a nonzero low page field before it reaches relocation, while WDM accepts a nonzero full address with low base zero (I:725-744, N:95-118). | DRIFT | Use typed, read-only decode with checked layout and length provenance. Split lookup from move internally, retain wrapper semantics until callers migrate and leave controller/page requirements in their adapters. | Bounds, I/O above 64 KiB, unassigned versus high-only memory, cached versus live and size requested without a probe. |
| Sizing authority. DOS/9x sizes assigned low BARs even with decode disabled, including foreign functions, and excludes the entire target BDF from the on-demand occupancy pass (P:171-190,316-330,420). NT estimates other BAR lengths from alignment capped at 256 MiB, probes low masks for low target siblings, and also probes eligible high candidates in its global pass (R:56-60,120-145,439-451). The DOS/9x boot scan sizes high candidates before its default selection (P:518-543,719-731). | PLATFORM NEED | Take firmware/OS extents first. Probe only quiesced, authorized functions in the session. Inventory target siblings too and treat capped guesses as uncertain occupancy. | Foreign BAR write trap, aligned BAR exceeding the cap, decode-disabled occupancy, target-sibling collision and explicit boot permission. |
| Wide size. DOS/9x reads the low mask before writing high, then restores high before low. It rejects zero low size or a non-all-ones high mask for a direct move without computing the full carry-aware size (P:148-168,414-419,534-543). NT probes only low and uses a 1 GiB ceiling (R:31-33,109-117,336-351,443-450). | FIX IN ONE COPY ONLY | Probe both halves with paired restore, compute the full size and validate mask, alignment and power of two. Keep policy ceiling separate. | Exactly 4 GiB, larger and malformed masks, wide target sibling, and valid sizes on either side of profile ceiling. Model a mask valid only with both halves in sizing state, impossible masks and refused restoration. |
| Command/Status. DOS/9x sizes with a native word clearing I/O and MEM, and moves with MEM clear; these generally leave MASTER unchanged (P:150-164,435-439,657-681). NT sizing, endpoint moves and ReBAR resize write dwords echoing sampled Status; bridge open writes a zero high word (R:111-116,268-270,308-311,337-341,400-409,443-448). | FIX IN ONE COPY ONLY | Use native word Command updates, preserve Status W1C bits, and require verified quiescence for affected decoders and bus mastering before mutation. | Pending W1C bits across sizing/resize/open/move, with refused quiet Command and exact Command restore. |
| NT global high-prefetch cleanup writes the window registers without quieting or verifying Command (R:493-497). | DRIFT | Preserve cleanup as an independent compatibility trace and apply quiescence only under the agreed cleanup policy. | Trace pending W1C flags through sizing, ReBAR, bridge open and the separate global cleanup path. |
| ROMs. DOS/9x reserves enabled, assigned type-0/1 ROMs and sizes with enable clear in its probe mask (P:187-190). NT has no ROM inventory (R:135-154). | FIX IN ONE COPY ONLY | Reserve enabled and explicitly reserved ROMs using a known extent or authorized sizing. | Enabled, disabled, unassigned and unknown-length ROM, with candidate intersecting an enabled ROM. |
| Prefetch endpoints. DOS/9x uses the upper base alone in the low exclusion and parent lookup, without checking window type there (P:197-200,368-375). NT checks both upper words for a 64-bit type and drops the entire exclusion when either is nonzero (R:149-153). | FIX IN ONE COPY ONLY | Carry NT's upper-limit awareness to both. Validate both type fields and full endpoints and reserve the low intersection of a valid spanning window. | Disabled window, reserved/mismatched types, upper base zero with upper limit nonzero, and low-only prefetch window with irrelevant upper registers. |
| Range representation and capacity. DOS/9x has 512 inclusive ranges, saturates ends and silently drops excess (P:134-145). NT has 384 half-open ranges with similar silent loss, drops invalid/wrapped additions, clips window top to FFFFFFFF and its BDF+1 tag can wrap to zero (R:31-74,135-154,256-263,363-364). Both occupancy scans may read beyond a malformed final wide BAR slot although candidate collectors guard that slot (P:173-185,522-527, R:134-143,437-442). | DRIFT | Use checked full-width half-open endpoints, explicit origin, header-aware slots and incomplete status for capacity loss. | Exact end at 4 GB, saturated/wrapped span, exact 1 MiB valid window, FFFF BDF encoding, last-slot wide BAR and 384/512-plus ranges. Treat the exact 1 MiB inclusive window as passing and exercise the failing half-open exclusive 4 GiB endpoint separately. Fill DOS/9x capacity and show the first placed group lost to the next placement. |
| Intel hole floor. DOS/9x checks Intel base class 6 and enabled low MCHBAR near the top, then BC TOLUD in [256 MiB,F0000000) (P:288-309). NT checks exact class 060000 and chooses BC or old B0 by device-ID and plausible values in [64 MiB,FC000000) (R:166-174). | DRIFT | Keep chipset-generation rules as explicit profile data. Require corroborated bounds for new placement policy. | Modern/old chipset, contradictory BC/B0, wrong class, high/disabled MCHBAR and each threshold. |
| Intel top and reservations. DOS/9x reserves FEC00000 through FFFFFFFF, may set top FD000000 and replace it with the enabled low PCIEXBAR base when that base exceeds TOLUD, and reserves enabled low 48/50/68/78 blocks as 64 KiB (P:285-308). NT starts at FC000000, may replace both bounds from an existing bridge intersection, has no matching fixed block list and decodes PCIEXBAR differently. In NT code 3 uses 512 MiB with base aligned to that length after the F0000000 mask (R:31,175-182,357-383). DOS/9x uses an FC000000 base mask and when reserving shifts 256 MiB by the size code (P:299-302). DOS/9x local placement also substitutes the selected parent window for root bounds (P:420-427). | DRIFT | Use trusted root bounds and reservations. Verify PCIEXBAR encodings per generation before admitting a profile. Never extend a trusted bound based only on a decoded child window. | Four encodings, disabled/high values, a low PCIEXBAR above FD000000, wrapping end, fixed blocks and existing window above the root ceiling. Test both profiles with bridge spans below or above trusted root bounds and a valid fit only inside the intersection. |
| AMD/Hygon hole facts. DOS/9x tests PCI vendor and the CPUID MSR feature, then masks low TOP_MEM (P:310-314, src/common/winusb9x/core.h:44-50). NT GNU branches use partial CPUID vendor comparisons, full TOP_MEM and MMCONFIG MSR without an explicit MSR-feature test, while the MSVC branches return zero (R:77-106,183-190). | FIX IN ONE COPY ONLY | Carry guarded AMD/Hygon detection into legacy NT through adapter facts. Validate full vendor/family and feature support before requesting an MSR and retain full result. | No CPUID/MSR, false vendor match, unsupported family, high TOP_MEM, and unavailable MSR; check actual adapter build branches. |
| Unknown floor. DOS/9x uses lowest exclusion at or above 256 MiB with initial FEC00000 (P:332-339). NT has optional CMOS 34/35, unused by the current includer, then lowest recorded nonzero range or E0000000 (R:192-203,41-46, U:251-267). | DRIFT | Converge on a trusted allocatable root aperture or refuse a move. Keep legacy fallbacks for parity. | Empty and low-only inventory, optional CMOS in characterization, trusted/unknown aperture and no writes on refusal. |
| Free-space check. DOS/9x uses ranges only (P:381-406). NT maps the candidate span and samples first, periodic pairs and last dword, accepting uniform zeros or ones and rejecting map failure (R:206-224,391-393). | DRIFT | Use proven occupancy and reservation evidence; retain sampling only in NT compatibility characterization unless separately authorized by policy. | Uniform zero/ones, mixed values, failed map and side-effect-marked range; converged planner performs no arbitrary candidate MMIO read. |
| ECAM source and extent. DOS/9x uses first MCFG, up to four low-base segment-zero allocations, computes address from the absolute bus number and reserves start through end bus (P:205-250). NT uses chipset MMCONFIG bounds, without MCFG or a start-bus descriptor (R:175-190,274-284,383). | DRIFT | Normalize verified table descriptors, decode bus-zero base and inclusive bus coverage with checked full-width arithmetic, and reserve all low intersections. Keep segment zero for present host BDF contracts. See 9.6 for chipset fallback. | Nonzero start bus, multiple/overlapping allocations, unsupported segment, high base, arithmetic overflow and ECAM/reservation collision. |
| Map lifetime. DOS/9x holds up to 16 ECAM mappings by BDF, remembers a failed MCFG lookup, and has no release path after identity mismatch (P:209-251). NT caches chipset bounds but maps/unmaps a page for each resize attempt, including ID mismatch (R:274-321). | PLATFORM NEED | Use scoped tokens and bounds, permit a bounded persistent DOS/VMM backing map with logical release, key usable references by generation and revalidate at session changes. | Map exhaustion, transient table absence, mismatched ID, repeated reuse, device replacement and balanced NT release. |
| NT maps BAR bus space and machine-physical chipset ECAM via the same RL_MAP and OsMapMmio(0, ...) path, with PCI then ISA translation (R:206-224,277-284, U:251-267, O:485-501). DOS/9x maps MCFG as physical (P:236-251). | DRIFT | Require physical function-page proof before any live ECAM access under 9.3 and question 27. Keep mismatched projections in fake replay. | ECAM same-ID wrong-page test under 9.3; independent BAR translation and PCI-to-ISA fallback traces. |
| DOS/9x validates ECAM identity on initial map only; cached BDF hits reuse the pointer even if the device ID changes (P:236-250). NT validates each shrink attempt (R:288-297). | DRIFT | Keep that distinction in characterization. Revalidate address and identity before first access under each live owner generation or relocation session. | Change identity at a cached BDF and compare access and rejection. |
| Table provider. DOS/9x checks the first RSDP checksum and table length, with no SDT checksum or failed-XSDT fallback (src/common/winusb9x/acpi.c:18-40,120-153). The NT ACPI reader checks SDT checksums and tries RSDT when XSDT mapping/validation fails, skipping high pointers (src/common/winusbnt/acpi.c:34-63,98-177). NT relocation currently uses the chipset path (R:277-284). | FIX IN ONE COPY ONLY | Reuse the section 6 validated SDT provider for PCI with signature, bounded extent, checksum and matched lifetime. This adds no AML evaluator dependency to relocation. | Bad MCFG and root checksum, truncated allocation and rejected XSDT with usable RSDT, including table lease balance. |
| Extended-capability limits. DOS/9x walks from 0x100 while offset is at least 0x100 and below 0xFFC (P:257-275). NT accepts subsequent nonzero offsets below 0x1000 and indexes by dword; both can overrun the page on a payload read and lack alignment validation. NT size and log paths can shift a 32-bit value by 32 or more (R:298-319). For a misaligned next offset, DOS/9x loads at the raw byte offset; NT indexes cap / 4 and reads the preceding aligned dword. | DRIFT | Validate aligned header and entire declared entry span, cap counts, reject loops, and decode sizes with checked arithmetic. | Misaligned, backward, cyclic and last-page pointers, overlong entry list and size codes at shift boundaries. Assert both old access addresses; corrected access rejects the offset before issuing a dword load. |
| ReBAR policy and side effects. DOS/9x local move never resizes (P:414-433). Its global planner starts unrepresentable sizes at the largest supported representable code it searches, reduces the largest shrinkable member one step and replans up to 64 tries. It writes control only after finding space, but infers a size code even on an otherwise unchanged plan (P:534-543,623-641,670-675,739-745). NT immediately writes the smallest supported code within its limit and recursively retries, misses early upstream-span failure, can repeat a refused resize and may leave the device reduced on failure (R:306-321,342-348,387-417). DOS/9x inferred size search can reach an out-of-width shift on malformed size; NT shifts a 32-bit value by k+20 and uses an unchecked current code. | DRIFT | Defer writes until a complete fit, keep disable and stepwise policy, compare proposed to actual control, verify size and assignment with decode quiet and journal originals. Bound all retries. | Fit only after shrink, too-short ancestor span, no fit, already-at-code, denied resize and failure after a verified resize. Reject malformed sizes and codes before shifting on live paths. Keep undefined legacy arithmetic in bounded characterization without a portable golden. |
| Ancestry. DOS/9x looks for the greatest secondary number whose range covers the bus and otherwise uses root placement (P:343-378,421-427). NT follows first exact-secondary matches to bus 0 with limit 16, can reject a real independent nonzero root and fails missing chains (R:231-252,358-380). | DRIFT | Build a bounded rooted graph from explicit roots and primary/secondary/subordinate evidence. Reject ambiguous, cyclic or unreachable routes. | Nested bridges, overlapping subordinate ranges, independent nonzero root, duplicate/missing parent and depth exhaustion. |
| Ancestor overlap allowance. DOS/9x puts the parent aperture in the same exclusion list as foreign spans so its local search can exclude its own destination (P:192-200,381-397,426-427). NT exempts contained spans within tagged ancestors and intersects existing non-prefetch windows until the first missing one (R:63-74,363-379). | FIX IN ONE COPY ONLY | Allow containment only in the relevant authorized ancestor window class, validate every route hop, and retain sibling/foreign reservations and incompatible windows even on the same bridge. | Target fits only in its own ancestor intersection, with a sibling conflict and a different-class aperture on the same bridge. |
| Search class and granularity. DOS/9x tries prefetch first for a prefetchable BAR then non-prefetch, pads only root single/global BARs to 4 KiB, aligns aggregate windows up to 1 MiB with maximum child alignment, and guards zero/underflow (P:390-427,579-604,739-742). NT uses non-prefetch, pads to 4 KiB everywhere and 1 MiB when opening windows; its unsigned descending loop has no explicit zero/underflow guard (R:351,365-393). | DRIFT | Use compatible routed class, explicit profile padding, checked high-to-low search with deterministic ties and no zero placement. Prefer a usable existing route. | Exact fit, zero and wrap, prefetch fallback, subpage child with/without existing window and 1 MiB bridge granularity. |
| DOS/9x boot grouping aligns and sums u32 child spans and encodes child addresses and bridge windows with unchecked additions (P:579-614,664-668); NT individual relocation has no such packing step. | FIX IN ONE COPY ONLY | Check each sum, align-up, child containment and inclusive limit at every nesting level before any writes. | Individually representable children whose sum overflows, alignment overflow and a nested child escaping the parent. |
| Window mutation and granularity of the move. DOS/9x plans a packed group under a high prefetch window; NT stops inspecting windows at the first missing non-prefetch window and writes the same span there and on every bridge below it, replacing even valid descendant windows (P:549-575,579-614,694-755, R:266-270,365-399,428-463). | PLATFORM NEED | One planner supports a single BAR and a whole authorized subtree. Apply the authority, dependency and rollback gate to every new or replaced route. A legacy NT function claim grants no upstream bridge authority. | Missing ancestor window, valid descendant window and a dependent sibling: replay the old overwrite in fake traces. Deny one bridge grant and require zero route writes. On failure verify restoration of both windows. |
| Topology gaps and partial groups. DOS/9x marks type-1/2 bus ranges non-root, then descends only through type-1 high prefetch windows to depth <8, and can place a window despite skipped children or the 96-item cap (P:499-555,586-604,648-678,714-721). NT scans all buses for endpoints with at most 96 candidates, still needs type-1 ancestry and silently omits extras (R:231-252,428-492). | DRIFT | Require complete inventory of downstream dependencies before changing routing. Explicitly report unknown/CardBus path, skipped children and exhaustion rather than committing a partial group. | Bridge without a high window, CardBus, low BAR in a spanning aperture, unmovable high child, depth bound and >96 candidates. |
| Acceptance and rollback. DOS/9x single move reads back low only, assumes high zero and reports success; group writes have no verification (P:434-445,644-682,754-763). NT checks low address and high zero and tries endpoint rollback, leaving opened windows and resize changes. Its host also tries endpoint restore on claim failure without undoing the bridge/ReBAR changes (R:400-413, C:179-214). | FIX IN ONE COPY ONLY | Extend verified acceptance and rollback to both BAR halves, ReBAR, both window endpoints and Command. Keep the original claim through the transaction, verify before enabling decode and report failed restore separately. | Reject each register write and final claim; verify original route, BAR, control, command and grant or an explicit rollback failure with access retired. |
| Write order and final command. DOS/9x writes high then low locally, low then high in group, writes both prefetch upper dwords before low window and restores Commands in reverse unique-function list order. That list has no general child-first guarantee for a bridge with its own BAR item (P:434-440,518-555,644-682). NT opens windows top-down, writes BAR low then high, forces endpoint MEM and bridge MEM/MASTER (R:266-270,394-409). | DRIFT | Default to saved Command with explicit host set/clear policy. Order changes using graph dependencies and verified quiet state. A bridge write conveys no implicit permission to enable mastering. | Bridge with its own BAR, initially disabled endpoint and bridge, mixed command bits and exact quiet/write/verify/enable traces. |
| Refresh, counts and returns. DOS/9x scans exclusions once, adds each placed aggregate and counts windows with BARs; it logs failures per group. Single move updates the descriptor and returns zero on success internally (P:434-445,731-768). NT rescans for each move, counts BARs only, wrapper drops global count, and single returns low value with attributes or zero on failure (R:353-355,404-417,428-504, U:274-285). NT exchange sorting can reorder equal requests when a larger later entry displaces one; DOS/9x takes the first largest remaining item (R:457-463, P:733-738). | DRIFT | Reserve each plan span, refresh at authority changes, report old/new and size with distinct BAR/window counts and failure stage. Preserve wrapper units and sentinels. Use stable ordering after parity. | Equal sizes with a larger later entry, dependent successive fits, mixed success/failure, and exact wrapper return and snapshot. |
| High-window cleanup. DOS/9x compares both decoded address endpoints but checks only the base type nibble, requires nonzero upper base and leaves empty groups alone (P:473-482,602-604,664-668). NT can consider a spanning window with upper limit only, tests ordering in the low fields and closes when it finds no high wide BAR in the bus range, without checking low BAR dependencies or nested windows (R:465-502). | DRIFT | Require full window validity and positive proof of no dependent resource before any cleanup under explicit global policy. See 9.6. | Empty and populated high windows, low descendant in a spanning window, nested window and unknown descendant. Use mismatched base/limit types on both profiles and ordered high dwords with reversed low fields for NT cleanup. |
| State and bounded cost. DOS/9x has static ranges, table/map caches and item arrays plus recursive group work (P:135-137,206-207,233-234,470-471,549-614). NT has static ranges, chain, target BDF, ECAM bounds and candidates, repeated scans and recursive resize (R:37-55,122,231-252,274-275,342-348,430). | DRIFT | Move all mutable state into caller workspaces; use bounded topology and retry budgets. Keep large inventories off the kernel stack. During parity preserve externally visible scan order. | Independent contexts, budget exhaustion, repeated failed resize and maximum measured workspace/stack. |
| Conventional capabilities. DOS/9x stops below 0x40 (P:799-810). NT I2C stops at zero or 48 hops and can accept reserved offsets (I:687-702). | FIX IN ONE COPY ONLY | Share a guarded walker, checking header-specific pointer, offset and full accessed field. | Reserved offsets, cycle, CardBus pointer, absent status and PMCSR straddling conventional config. |
| D0 and PME. DOS/9x echoes PMCSR including W1C PME, waits 10 ms and assumes success (P:818-826). NT resume writes PME status zero and verifies D0; initial NT probe still echoes and assumes success (B:52-62, I:738-742). | FIX IN ONE COPY ONLY | Use the verified D0 sequence at both resume and initial wake, with checked word access and host delay. | Already D0, failed D0, absent PM read, pending PME retained and no downstream MMIO on failure. |
| Restore of retained mapping. DOS/9x restores all nonzero cached BAR dwords and IRQ following D-state change (P:822-826). NT resume rejects changed assignments, repairs cleared/all-ones fields only, checks MEM/MASTER quiescence and readback, and attempts rollback (B:10-48, I:1789-1795). | FIX IN ONE COPY ONLY | Use guarded owned restore with identity first, checked status and verified rollback. Keep IRQ-line writes explicit host policy. | Changed assignment, stale identity, cleared halves, failed quiet/write/readback, failed restore and preserved IRQ policy. |
| Grant lifetime. Managed 9x checks live identity and grant before reusing a mapping; owner start still uses legacy pci_enable (V:305-325,374-384, D:231-245). Legacy NT keeps a retained mapping when D0/BAR/command succeeds; WDM obtains the current assignment (I:1789-1795, N:84-120). | PLATFORM NEED | Keep managed revalidation and retirement under the host, require a current retained grant for repair, and admit no hardware work after revocation. | Resource revoked while deferred or changed at resume, and replacement BDF/ID or BAR triggers rebind instead of restoration. |
| Interrupt and mastering policy. DOS/9x disables MSI/MSI-X, normally enables INTx, and the I2C owner then masks INTx for polling while requesting MEM and MASTER (P:792-797,829-850, D:238-239). NT I2C requests MEM and preserves other bits at initial and resume paths, with no generic MSI disable there (I:738-744,1794, B:34-36). | PLATFORM NEED | Expose explicit command set/clear and MSI policy within owner authority. Host owns IRQ registration, delivery and EOI. | Initial mixed MEM/I/O/MASTER/INTx and MSI/MSI-X bits under legacy, polling and managed profiles. |
| SMBus grants. CM checks i801 bus 0 dev 31 fn 3/4 with a matching at least 32-port allocation; the 9x module enables PCI I/O through the generic helper (V:327-363, src/smbus/smbtp/smbtp.c:85-94). NT legacy handles controller-specific PCI/PM state, while NT WDM uses PDO resource pairs and claims/translates FCH auxiliary ranges (src/smbus/smbtpnt/smbus.c:364-408,599-645, src/host/nt/wdm/wdmsmb.c:55-149,182-282). | PLATFORM NEED | Share narrow config and PCI identity/capability primitives. Keep i801/FCH controller register sequencing, grant policy and transport with SMBus and its host. | Missing/short port grant, alternate i801 function, legacy wake and WDM FCH claim/map denial. |
### 9.3 The core

| File under src/core/pci | Responsibility |
|---|---|
| pci.h | Private C interface and types for BDF, identity, BAR, bridge, range, authority, plan, result and workspace. Fixed-width scalars come from include/plat_types.h. |
| pci_config.c | Config access validation, mechanism #1 address/lane arithmetic, enumeration, header/slot decoding and conventional capability walk. |
| pci_ecam.c | MCFG descriptor decode from a validated table view, per-function ECAM address calculation and ReBAR capability/size decode. |
| pci_ranges.c | Checked full-width half-open ranges, bridge topology, chipset register interpretation, occupancy and highest aligned fit. |
| pci_reloc.c | Authorized sizing, single BAR and boot group planning, ordered commit with verification, claim coordination and rollback. |
| pci_power.c | D0, guarded restoration of retained BARs and explicit Command and interrupt-mode updates. |
| test/ | Scripted PCI fabric, differential traces and the vectors in 9.2. |

The API below is private to the sources. The hosts implement the section 5
ops and preserve their existing entry points. Paired 32-bit words represent
bus and physical addresses and exclusive endpoints, including 4 GB. Byte
decoders handle little-endian table data without packed structure casts.

```c
typedef struct pci_addr {
    plat_u32 lo;
    plat_u32 hi;
} pci_addr;

typedef struct pci_bdf {
    plat_u16 segment;
    plat_u8 bus;
    plat_u8 dev;
    plat_u8 fn;
} pci_bdf;

typedef struct pci_ctx pci_ctx;
typedef struct pci_profile pci_profile;
typedef struct pci_scope pci_scope;
typedef struct pci_function pci_function;
typedef struct pci_bar pci_bar;
typedef struct pci_plan pci_plan;
typedef struct pci_result pci_result;

typedef int (*pci_visit_fn)(void *, const pci_function *);

int pci_init(pci_ctx *, const PLAT_OPS *, void *host,
             const PCI_OPS *, void *ext_host, void *workspace,
             plat_u32 workspace_bytes, const pci_profile *);
int pci_read_config(pci_ctx *, const pci_bdf *, unsigned offset,
                    unsigned width, plat_u32 *value);
int pci_walk(pci_ctx *, pci_visit_fn, void *, int *complete);
int pci_decode_bar(pci_ctx *, const pci_bdf *, unsigned slot, pci_bar *);
int pci_find_capability(pci_ctx *, const pci_bdf *, unsigned id,
                        unsigned *offset);
int pci_plan_bar(pci_ctx *, const pci_scope *, const pci_bdf *,
                 unsigned slot, pci_plan *);
int pci_plan_function(pci_ctx *, const pci_scope *, const pci_bdf *,
                      pci_plan *);
int pci_plan_boot(pci_ctx *, const pci_scope *, pci_plan *);
int pci_apply(pci_ctx *, const pci_scope *, pci_plan *, pci_result *);
int pci_restore_d0(pci_ctx *, const pci_scope *, const pci_bdf *,
                   unsigned pm_offset);
int pci_prepare_decode(pci_ctx *, const pci_scope *, const pci_bdf *,
                        const pci_bar *retained, plat_u16 set, plat_u16 clear);
```

The private PCI header supplies complete caller-owned context, BAR, plan and result types and specifies workspace size and alignment per profile. Check both at init, and reject incompatible storage before granting operations. Compile and link passing these types across real production objects.

Before sizing, select eligible targets from read-only inventory. Hold an exclusive session with complete dependency evidence, authority for the affected existing resources, quiet decoders and DMA, and checked conflicts. Include siblings, other live apertures and downstream traffic in the lease through final claim or rollback. Constrain fit by trusted root apertures and unchanged ancestor windows. Each replaced or newly opened hop needs a proposed window inside the upstream aperture and authority over all affected dependencies. If any dependency is unknown or refuses consent, issue no sizing or route writes. Test an unselected or independently owned sibling and a competing placement.

Before live ECAM reads or writes, the core requires proof that the
backend maps the authorized physical page for the intended function.
A matching vendor/device ID alone is insufficient. Revalidate per
owner generation and relocation session. The ECAM same-ID wrong-page
test presents two identical IDs under nonidentity translation and
requires zero reads through the unrelated page. Apply this gate before
any affected live use (questions 23 and 27).

An inventory record carries header type, slot and address kind, flags and
optional size with its provenance (assigned, measured, estimated or unknown).
Report absence, access failure, malformed data, incomplete inventory,
conflict, rejected write and failed rollback distinctly. A plan records the
original identity, assignments, Command, ReBAR controls, bridge windows and
the authority generation. The caller serializes entry and holds the host
gate and live authority through planning and commit. Immediately before
mutating, revalidate originals and the grant. Read-only discovery performs
no sizing. An authorized sizing probe restores immediately, with verified
restoration. Each routing change is a transaction covering the whole
affected subtree. Independent boot groups can return independent results.

Before any relocation write, secure the chosen destination by verified reservation or the agreed equivalent boot-time exclusion in question 35. Cover the full decode spans newly exposed at every changed hop and hold that assurance through verification or verified rollback. Decline the move when it is unavailable. Test moving from a high prefetch window to a proposed low window, with an unchanged ancestor constraint and a conflict in newly exposed space outside the BAR.
For a claimed function, plan all BARs and shared routes as one
transaction (pci_plan_function). The adapter owns a journal across all
BARs and keeps original and provisional destination reservations until
the final claim is accepted and the route verified. Reverse-unwind
bridge, BAR, Command and ReBAR changes across the full journal on
failure. Release provisional reservations only after verified rollback.
The old NT report/move/report rollback restores endpoint BAR dwords
and Command only after a prior successful move and has no bridge or
ReBAR journal or verified readback (C:169-214, R:342-415). The new legacy
adapter fails closed before a write unless it can hold both reservations
and guarantee a supported final claim transition (question 22).
Retain affected reservations on unverifiable restore and report
the failing stage. Independent boot groups keep separate journals
and results. Plan scratch and journal
capacity are caller-supplied. A short workspace returns incomplete before
an affected move starts in the converged policy.

All units are C89 with declarations before statements, no stdint, inline or
designated initializers. Compile the same sources with Open Watcom 2 wcl386
in flat 32-bit mode, MSVC 6 /TC for legacy NT, and host gcc/WSL. No OS headers,
OS calls, file-scope mutable state or core locks. All service calls go
through ops. Keep ROM/bridge and ReBAR relocation features and their
workspace out of builds that use only enumeration/decode or assigned
resources. ECAM can consume ACPI tables independently of whether AML
evaluation is built. Avoid unaligned casts and large automatic inventories.
Use checked paired-word arithmetic without a dependency on a compiler's
64-bit division runtime.

### 9.4 The thin layers

| Layer | Retained responsibilities |
|---|---|
| src/dos | Own the flat host boundary, raw configuration/IRQ exclusion, physical mapping and boot options; invoke the boot pass before the inventory, and preserve the legacy on-demand caller for parity (E:49-50, P:772-781, src/host/9x/dos/platdos.c:117-155). The 16-bit front end uses the existing flat entry boundary. Windows 1.x-3.x real/standard mode shares this host. |
| src/vxd | Keep the WIN4G DDB, locked sections, static critical-init entry, SYSTEM.INI profile, mapping thunks and log sinks (A:20-89, W:15-55). Keep PLAT VxD mode/owner admission, CM and translated/live grant checks in the host; managed starts use the allocated address and can retire an owner on allocation or identity change (V:305-384, D:231-245). |
| src/nt | Keep HAL lookup and raw fallback, boot/service defaults and logging, legacy IoReportResourceUsage and translation. Legacy platrel and eligible function/combined images link the relocation units. WDM obtains BDF and raw/translated resource pairs via PnP and links only the read/validate support it needs (O:344-427,485-501, C:91-215, U:238-285, N:39-120). |

Section 5 carries the following PCI services. A context holds the ops and
host cookie. The capability to read config, map a physical table or enumerate
a function is separate from authority to change hardware.

| Service | Contract and current source |
|---|---|
| PCI config and ports | Read/write width 1, 2 or 4 with status and aligned offsets. Adapter resolves HAL exports or uses raw CF8/CFC and serializes the address/data pair. DOS/VMM preserve saved IF and native write widths, legacy NT uses the existing fallback and spinlock discipline (P:4-62, src/common/winusb9x/core.h:26-50, O:344-427). Mechanism #1 is segment zero, conventional offsets only. CMOS, if characterized, is a supplied fact. |
| MMIO mapping and accesses | Use physical vs bus vs translated address explicitly. Pass address, extent, bus where needed, purpose, and an opaque mapping token. ECAM takes physical provenance and an assigned BAR follows its translation/grant rules; admit the legacy NT mapping projection only with the page proof in 9.3. Release every token, including rejection paths. DOS has up to 16 MiB of mapping window, VMM supplies physical mappings, and NT pairs noncached map/unmap with length (src/host/9x/dos/platdos.c:117-155, A:58-75, W:31-35, O:478-501). Width-specific out-of-line accessors preserve dword ECAM accesses (O:466-476). |
| Tables and aperture facts | Borrow bounded validated table bytes and release their lease. Supply root identity, apertures, assigned lengths and reserved ranges, plus guarded CPU/MSR or trusted chipset facts. ACPI provides SDT validation, PCI decodes MCFG entries and PCI bridge/chipset registers (P:209-250,288-315, R:77-106,162-203). |
| Authorization and resource transaction | Caller holds the owner/session gate. Ops check generation and authority for exact functions, windows and access phases, prepare the destination claim, then finalize or release it. WDM/CM keep their ownership and revocation paths. DOS boot/WIN4G use their early phase authority. NT resource reporting stays in the adapter (E:49, A:48-56, V:305-384, C:91-215). Per-cycle locking covers register access only; delay, mapping, resource claims and visitor callbacks run outside it. |
| Memory, delay and time | Host supplies caller-owned workspace or memory ops for any agreed allocation. Reserve early workspace within DOS/VMM budgets, allocate bounded legacy NT workspace before entry and keep it off the kernel stack. Delay callback supplies the 10 ms wake wait (P:823, B:61, W:25-28, O:215-332). The relocation algorithms have no polling clock requirement. |
| Structured logging and policy | Pass typed events with BDF, resource, stage, original/new address and status. Host parses settings, formats logs and owns the sink (P:416,727,767, W:15-22,37-55, U:255-285). Bulk logging runs outside raw cycle exclusion. |

Keep the Watcom flat ABI explicit at the assembly boundary, including
WIN4G's cdecl thunks. Use native pointer width in host map tokens and
explicit fixed widths for register values. Check the oldest NT image
imports, callback calling convention, MMIO widths, WIN4G locked sections
and image footprint when the shared objects are linked. PCI config
interrupt bits are controlled within the owner grant. The hosts keep PIC,
VPICD and NT IRQ APIs.
I2C_BUS v1, I2C_IF v1 and any exported SMBus table remain host interfaces.

Before the first sizing or commit write, acquire an orderly lease
covering the function or boot group and all affected ancestors. Orderly
withdrawal waits through final readback and claim transition, or through
verified rollback. A forced loss immediately ends access including
restore and readback. Mark affected BDFs, routes and both reservation
sets unresolved. Block competing placement and reuse until a later
session explicitly obtains authority for the entire affected route and
verifies or restores its identity and configuration, or the platform
proves a reset and rebuilds authoritative inventory. Keep reservations
or exclude the uncertain ranges until then. Test second-BAR and
final-report failure, and forced loss between low/high BAR writes and
between ancestor and endpoint writes.

### 9.5 Tests for the subject

| Existing vectors to retain unchanged | Coverage |
|---|---|
| src/host/9x/test/tcorei2c.c:83-102 and src/host/9x/test/tvxdlife.c:1115-1136,2290-2436,4334-4462 | Core callers use synthetic PCI inventory; lifecycle checks CM grant/identity changes, retirement and restart. Keep the platform cases from the registry fixtures in section 3. |
| src/host/9x/test/winfix.c:300-318 and src/i2c/i2chid/test/ownertest.c:334 | WIN4G installer ownership and I2C owner/client admission. |
| src/host/nt/test/tbootimg.c:8-28 | Actual platrel init with a fake global relocation call. Keep setting/dispatch vectors. |
| src/i2c/i2chidnt/test/ti2cpm.c:592-722 and ti2cown.c in the same directory | Retained mapping, cleared wide BAR, changed assignment, refused writes, rollback and owner/inventory cases. Reuse the vectors for the private PCI power helper via the original wrapper. |
| src/host/nt/test/twdmi2c.inc:104-231, hosttest.py:404-429 and mmio_width.py in the same directory | WDM raw/translated resource and refusal fixtures, host backend coverage and MMIO access width. |

Add a shared fake fabric with segment/BDF configuration bytes, conventional
and extended capabilities, low/high BAR sizing masks, ROMs, Status and PMCSR
W1C, Command decode/MASTER, root and bridge routing, ACPI table views, and
allocation and grant state. Log exact config/port widths, values and order,
mapping and table leases, delays, claim transitions, outcome counters and
final state. The existing host tests exercise callers and PCI power paths.
The relocation engines require new direct vectors.

Capture traces from the two existing implementations first. For each
profile use the same fabric script and compare the new core through the
corresponding adapter against the original. Compare identical profiles and
inputs across the three compiler builds as well. Retain cases where the
profiles legitimately diverge. Use a bounded fake for historical runaway
search/resize cases and record behaviour through the bound. Run each ledger
test in characterization mode and, for a later fix or convergence, assert
the changed expected result with the same input.

Inject read, map, write, grant and restore failures at each stage, including
each ReBAR/window/BAR/Command write. Compare the entire original/final
configuration and resource lease state. Exercise idempotent re-entry after
a successful pass and after a partial batch, especially DOS followed by
WIN4G. Include revocation between plan and apply and assert no stale MMIO.
Characterize DOS option and getter routing, WIN4G critical-init dispatch,
NT boot and claimed-function order, and CM/WDM read-only enumeration with
assigned resources. Retail guest checks later establish loader phase,
HAL/CM behaviour and resource claims using before/after snapshots and boot
records. Current documented baseline includes the carried WIN4G image
(src/pci/win4g/README.md:31-72) and pending NT boot-wide guest verification
(src/pci/pcirelocnt/README.md:32-36).

### 9.6 Decisions needed

1. DOS boot disable scope. (a) Recommended: after parity, make /NORELOC
   gate on-demand relocation as well, so a DOS run that disables the boot
   pass also leaves a high BAR in place when the legacy getter encounters
   it (E:49, P:772-781). (b) Keep the switch boot-wide only and document the
   independent legacy getter move.
2. DOS/WIN4G default selection. (a) Recommended: after parity, select
   resources needed by this host. Require explicit global opt-in for
   moving or resizing collateral functions, and complete authority over the
   resulting window group (P:487-496,686-729). (b) Retain the carried
   WINDRV selector for the default boot pass and document group effects.
3. Legacy NT upstream authority. (a) Recommended: in owned-function mode
   require a compatible existing route unless the adapter can prove
   authority over each additional bridge and dependent resource. Use the
   explicitly enabled early boot path for broader changes (C:148-195,
   R:365-399). (b) Permit owned-function mode to open missing non-prefetch
   windows, conditional on an adapter grant covering the entire route
   change and its claim rollback.
4. Firmware facts for early hosts. (a) Recommended: allow allocation only
   with corroborated root bounds, and use validated MCFG for resize. Admit
   verified chipset-specific fallback on a per-generation basis when it
   supplies equivalent aperture evidence. (b) Keep explicit legacy
   compatibility profiles for unknown-floor and chipset ECAM fallback
   (P:288-339, R:162-203,277-284). Replay unknown-floor placement only
   with fake ops. Both options require independently verified root
   aperture bounds and destination assurance for live allocation under
   9.3-9.4. Test a conflict-free guessed hole with boot exclusivity but
   no trusted root bounds. Refuse before sizing or relocation writes.
5. Global high-window cleanup. (a) Recommended: leave empty high windows
   in place by default after parity. Enable closure only in an explicit
   global mode with a complete subtree and a verified journal (P:602-604,
   R:465-502). (b) Retain automatic closure in the NT global mode after
   adding those topology and rollback checks.
6. Legacy NT size ceiling. (a) Recommended: keep the existing 1 GiB limit
   as policy until the target adapters demonstrate capacity and reliable
   handling of larger placements (R:31-33,342-351). (b) Derive the ceiling
   from the verified root aperture and explicitly supplied map/ownership
   limits, with the same checked mask rules.

## 10. The bus interfaces

### 10.1 I2C_BUS v1 on NT

Keep the prefix, layout, entry order and calling convention in src/i2c/i2chidnt/i2cbus.h:10-81. The header is Size, Version, Reference, Release. Inventory returns controller count, candidate count and the fallback permission. Open takes controller and candidate indices or I2C_FALLBACK with a supplied address and returns a provider-owned target plus copied target information. Close is serialised with all calls on its target. Write takes target, buffer and length, using the target speed. Read and WriteRead also take an explicit Fast argument. Evaluate returns the supported ACPI method results. Gpio reports interrupt and reset operations. Poll is one callback with COLLECT=0, START=1 and DRAIN=2, followed in the table by State and Attached. Legacy NT can enable fallback according to mode. WDM sets Fallback false. The NT inventory has no separate completeness output (src/i2c/i2chidnt/i2cctrl.c:1852-1871).

Record 0004 section 5.2 defines two transports. NT 3.1-4.0 opens the named kernel endpoint \Device\PlatI2c and queries by internal IOCTL. It validates the returned table and holds the file and table references until all targets close (src/host/nt/i2cif.h:10-16, src/host/nt/i2cif.c:10-94). WDM queries the I2C interface from the child PDO with IRP_MN_QUERY_INTERFACE and keeps the INTERFACE reference. The public PnP wrapper embeds I2C_BUS (10.4). The query checks GUID, caller mode, size, version and parent readiness, and references the child object and bus (src/host/nt/wdm/wdmi2c.c:175-216).

This amends record 0004 section 5.2 for WDM I2C. Orderly removal still
coordinates child teardown first: while hardware is available, drain
client work, close targets and release interfaces before normal provider
retirement. Surprise loss or forced removal invalidates grants promptly
and permits controller unmapping once admitted software calls drain,
even with outstanding targets or interface references (src/host/nt/wdm/wdmi2c.c:147-158,
src/host/nt/wdm/wdmmain.c:275-290,342-366). Keep target and retired
controller software state through drain and final target close; keep
the child object and callable table through final interface release.
Test a held reference during orderly removal coordination and a held
target and interface through forced loss, unmap and late release. After invalidation, status-bearing target operations with a NOT_READY projection return it; Attached does no hardware work, and late Close and Release retire software references. Inventory has no target and checks provider readiness. Its indices are valid only within the native binding that exposed them, under 7.2. A supported reopen requires fresh discovery and a fresh binding before indexed Open. The worker and interface reference alone do not serialize direct calls or preserve hardware access. Production legacy NT and WDM use per-controller event locks. Only USB_HARNESS builds can substitute no-op macros (src/i2c/i2chidnt/i2cctrl.c:16-25,1818-1849,1979-1994). The locks serialize controller operations. Both hosts need a passive call/stop gate to close entry admission and count and drain in-flight direct calls before stop retires resources. Cover external entries, queries and state. Test lock and drain ordering with a harness lock fake. Calls are at PASSIVE_LEVEL. Preserve the existing I2C statuses and NTSTATUS transport errors.

### 10.2 I2C_IF v1 on DOS and the VxDs

Keep the size/version prefix and each entry in src/i2c/i2chid/i2cif.h:6-50. The image reference is separate from references for individual owners and tied to the client identity. The inventory buffer carries firmware records, owner ids and the probed flag. Its total can exceed the supplied capacity. Complete reports whether the controller inventory itself is complete, independently of buffer capacity. Legacy probing stays subject to completeness and controller policy. open_bus takes a path or PCI function and returns a non-reused opaque token tied to its owner and bus, with zero as invalid. xfer takes an explicit target address. gpio_get/set take a path and pin. Under record 0006 section 2.2, AML evaluation stays provider-side, with its results exposed through inventory and open. The DOS/VxD table has no Evaluate slot (src/i2c/i2chid/i2cif.c:208-271,273-358,759-765).

Clients can register attach, detach, suspend, resume and shutdown from task context. Registration pumps pending work before replaying started owners. Clients hold image and owner references as described in record 0006 section 2.2.1. Owner teardown takes the owner out of poll, allows admitted hardware work during the detach or suspend callback when hardware remains available, closes admission as the callback returns, drains work and retires resources. Deferred resource revocation blocks further access to the old mapping and runs teardown with hardware unavailable. A stale handle returns I2C_IF_NOT_READY. Native BUSY (-3) remains distinct at the v1 boundary. See 10.5 for its logical projection. The wrapper owns these transitions and the callback queue (src/i2c/i2chid/i2cif.c:164-195,242-271,400-461,481-648,674-744).

Record 0006 sections 3 and 4 specify the PLAT.VXD service, PLAT.386 system-VM V86 API and DOS .MOD host-service lookup respectively (src/host/9x/vxd/vxdent.asm:78-79,156-164, src/host/9x/vxd/platvxd.c:710-725, src/host/9x/core/modload.c:24-39,73-78,124-134). Those are the public entry points. The core sees opaque owner and controller handles from the adapter.

The platform owns the DOS resident event ring and exports the
record 0006 sections 4.2-4.3 writer services. Keep winring.h, evring.c
and evring.h with the platform. Clients own payload production and
winhid exports its interim pointer service. Verify the AL=08h ES:DI return and module
writer lookup at the handover gate (src/host/9x/core/modload.c:24-39,
corent.c:97-99, src/host/9x/dos/winstor.asm:882-892,1407).

### 10.3 SMBus host interface

The NT host-controller interface is the in-image C contract in src/smbus/smbtpnt/smbtp.h:14-73. It covers probe, optional resource claim, host enumeration and readiness, synchronous byte/block calls, and start/collect for asynchronous block reads. Preserve its byte and length results, SMB_PENDING and distinct busy, NACK, error, timeout and protocol results in the adapter. WDM window and PM operations stay at the host as do legacy NT claims (src/smbus/smbtpnt/smbtp.h:28-55, src/host/nt/platsmb.c:20-87). The current exported legacy NT PAD_SMB_IF table carries Notify, TakeOver and GiveBack for PS/2 hand-off, with references and size/version. Its IOCTL does not supply a generic SMBus transaction table (src/host/nt/padif.h:14-40, src/host/nt/padif.c:40-100, src/host/nt/img_smb.c:41-44). While the old client arrangement exists, preserve that table at the image boundary. Until 9x Step A, PLAT.VXD uses in-image smbtp entry points and file-local host transactions, and the DOS image does not link the SMBus pad module (src/host/9x/core/usb.h:61-67, src/smbus/smbtp/smbtp.c:77-192,595-639, src/host/9x/build.cmd:56-80). For targets or later builds that retain a distinct SMBus provider, the
separately agreed provider/client seam and transfer table, working
replacement binding and end-to-end checks in 8.4 are prerequisites to
removing the in-tree SMBus client. Preserve existing transfer and peer
entry points until the applicable gate passes.
At 9x Step A, RDCHID.VXD takes ownership of the SMBus grant, retirement,
Appy-time and timer path with its in-image SMBus host and client through
RDCSMBD.INF. PLAT.VXD retains generic platform resource handling. The
9x removal gate requires proof of binding, working input, peer handover
and teardown under 8.4 and winhid record 0001 section 14 (platform record
0006 section 7.1).

### 10.4 Conventions shared with rdc-winhid

rdc-winhid docs/design/0001-scope-layout-and-move.md:260-262 (section 9.3) places firmware discovery and controller ownership on the platform side and calls for the equivalent DOS/9x bus functions. Records 0004 section 5.2 and 0006 section 2.2 define the resulting distinct ABIs. The parallel common-core design shares the conventions below. The conventions describe client expectations and new interface design. Existing v1 layouts and semantics remain those in sections 10.1-10.3.

| Shared convention | Reconcile when both records are agreed |
|---|---|
| Size and version first, major version for incompatible change, compatible suffix advertised by size, refuse less than the client's required prefix | Record the required prefix sizes, packing and callable entries on each supported compiler. Test small and extended tables, invalid major versions and missing callbacks at each public entry point. Keep the WDM INTERFACE wrapper distinct from the embedded bus table. |
| References per owner, separate from provider lifetime | Specify which object pins the code, which reference pins a controller/target, which query can be vetoed and which event revokes access. Match DOS/9x owner/image references to NT target, file and PnP object lifetimes without adding fields to v1. |
| Not-ready for unavailable or revoked owners, status translation per ABI | Agree the client's retry rules for busy, deferred/pending, incomplete, not-ready, wake failed, no target and hard errors. Test status and next action for removal during a transfer and later reattach. |
| Passive-level calls, task-context equivalent on DOS/VxD | Agree allowed callback context and re-entry, shutdown/drain ordering, and who queues work when readiness changes at interrupt level. |
| Inventory total and complete reported separately where exposed | Match probing rules, owner identity and generation, output truncation and incomplete inventory policy. NT v1 counts and fallback permission remain distinct from the DOS/9x completeness flag. |
| Attach, detach, suspend, resume and shutdown notifications | Agree ownership transfer, replay order, hardware-available indication, admission cutoff and cancellation; DOS/VxD callback registration and NT PnP/worker lifetime remain separate mechanisms. |
| DOS Step A aux ownership and delivery | One aux owner per boot, selected by /NOKBC (8.4). The /NOKBC path moves the in-tree DOS I2C pointer to the event ring. Winhid record 0001 sections 7.5, 7.7 and 14 adopt this before Step A. The installer saves and restores the platform switches for rollback. |
| Controller service and input client have independent lifetimes | Confirm the provider discovery, absent/late-provider behaviour, compatible image versions, and any new SMBus transaction interface. Keep descriptor/report interpretation and the engine tick with the client (record 0006 sections 2.2.1 and 2.5). |

Publish `include/i2c/nt/wdmi2c.h` with PLAT_I2C_INTERFACE,
PlatI2cInterfaceId and PLAT_I2C_PNP_VERSION. Publish
`include/i2c/nt/i2cif.h` with PLAT_I2C_NAME, NtI2cOpen and NtI2cClose.
Declare NtI2cQuery separately in the private provider header.
Public ABI headers declare their own types, packing and entry conventions
including callbacks. NT I2C_METHOD_RESULT embeds AML_CRS by value
(src/i2c/i2chidnt/i2cbus.h:7-8,37-41). Place that ABI shape and its dependent fields in
the public NT type header with the same offsets, widths and alignment.
Project private AML results into it at the wrapper. Use self-contained
type declarations or an explicit public ABI type header in place of
usbos.h or internal aml.h. Publish the exact 9x acpi_hidi2c shape and its dependent scalars with I2C_IF instead of including the moved private i2cbus.h. Compile standalone consumers and verify callback calls and native ABI sizes, alignment and offsets, including NT BOOLEAN pointers, enums and the ULONGLONG union member. Preserve the module entry convention and
verify cross-object calls, ABI layout and linkage with production flags
as in section 4.

### 10.5 The logical bus header, in step with rdc-winhid

Use rdc-winhid record 0012 section 6 and 0012f at `17d2a153` for the
binding. Since winhid's platform pin `d078390`, the logical table is
separate and never cast from native v1. Evaluate precedes Gpio and Poll
occupies one slot. The NOT_READY mapping now specifies the no-byte-issued
flag for native BUSY and NOT_READY and the ERR projection for ordinary -1.
Deliver and verify the bindings in section 12 before dependent builds.

| Item | Proposed contract |
|---|---|
| I2C header and NT alias | `include/plat_i2c_bus.h` declares `PLAT_I2C_BUS_NT_V1` as an alias of native NT `I2C_BUS` v1 with its exact prototypes, packing and calling conventions. Slot order is Size, Version, Reference, Release, Inventory, Open, Close, Write, Read, WriteRead, Evaluate, Gpio, Poll, State, Attached. Poll takes one enum in the order COLLECT, START, DRAIN (10.1). The separate versioned logical adapter table `PLAT_I2C_BUS` exposes normalized enumeration and results. It follows the same slot order, with logical types and signatures. It is a new table, never cast from or returned as native v1. Check offsets and callable slots with a pinned client on legacy x86 and WDM x86/x64. |
| Types and results | Inventory, Open, Write, Read, WriteRead, Evaluate, Gpio, Poll and State return int status. Reference and Release hold/drop the table pin, Close retires a target, and Attached records successful binding while live. Those four return void. Preserve native values and signatures at both v1 boundaries (NT codes in src/i2c/i2chidnt/i2cbus.h:10-21). Logical results end at UNSUPPORTED (-27). Map native 9x/DOS BUSY (-3) and NOT_READY (-2) to logical NOT_READY (-23), both with the no-byte-issued flag (question 36). Map ordinary -1 to ERR (-21) and identified revocation to NOT_READY (-23). Set the flag on revocation only when no bytes were issued. On DOS/9x the platform logical table computes the mapping and no-byte-issued flag from the native code and the provider's revocation state, and winhid passes the flag through. The flag establishes byte-issue certainty for retrying the current request. Check readiness separately and reacquire the target on loss before any retry. Retry only when the flag is set or device-specific recovery establishes replay safety. If progress is unknown, discard partial output and recover device state or surface failure. Use section 4 fixed-width records and explicit conversions. |
| Discovery | The provider filters candidates and owns fallback eligibility. Legacy NT walks Inventory counts and uses Open for copied indexed target information; WDM uses the child query's controller/candidate identity and disables fallback. Expose normalized records through the adapter only. On DOS/VxD use the inventory owner, path and completeness from 10.2. Apply the 7.2 fallback gate in both bindings. |
| DOS/VxD extension | The Version field stays 1. I2C_IF v2 names the size-advertised suffix. Discover it through PLAT.VXD PLAT_GET_BUS_INTERFACE, PLAT.386 PLAT_API_GET_BUS_TABLE in the system VM or DOS .MOD PLAT_SVC_BUS_IF. Each returns the provider's actual table and size while keeping its existing transport and prefix. Check version 1, then size through the last required suffix entry, then required pointers/capabilities before use. Old clients keep the v1 prefix. The suffix adds provider-owned target open/close with speed, one target-bound combined transfer for Write, Read and WriteRead, target GPIO, Evaluate, Poll, State and Attached. All three transfer forms use the target address, speed, grant and generation. At the first extension-dependent build test all forms at distinct target speeds, after retirement and under a target-open reservation where required. Targets hold an owner reference and generation under the v1 image pin. Keep native task-context and callback conventions. State reports readiness through generation admission; Attached marks a successfully bound target and is inert after retirement. GPIO uses target-bound pin grants, with missing line/reset reported as NO_TARGET. |
| Evaluate and poll | Keep AML provider-side. Under question 33(a), logical Evaluate admits _STA, _PS0, _PS3 and _INI according to capability and policy. Project _CRS resources and _DSM descriptor hints through normalized Inventory/Open records. For the logical interface, use provider method capabilities and execution results to distinguish raw targets, absent or unsupported methods, evaluation failure, policy refusal and execution. Return UNSUPPORTED for unavailable methods and DENIED for policy refusal. An NT v1-only binding retains native optional-power success for eligible raw targets or absent or ordinarily failed methods and native _STA NO_TARGET for absence or ordinary failure. On a live WDM target, native v1 _INI returns NO_TARGET without execution, before the raw or AML-backed projection. Logical Evaluate reports DENIED for WDM _INI policy refusal. At the platform integration gate (7.5 and 12), run the agreed Evaluate cases through the pinned rdc-winhid client and assert the projected results at the client boundary for raw targets, absent methods, ordinary evaluation failure, unsupported methods, policy refusal and successful execution. Include native optional-power success for eligible raw targets and absent or ordinarily failed methods, native _STA NO_TARGET for absence or ordinary failure, logical UNSUPPORTED for unavailable methods, and logical DENIED for policy refusal. On live WDM raw and AML-backed targets, assert native v1 _INI NO_TARGET and logical _INI DENIED through their respective client bindings. Assert zero AML execution for both projections on both target types in the method fixture. Native NT Evaluate retains all six selectors and its result union (src/i2c/i2chidnt/i2cbus.h:33-41, src/i2c/i2chidnt/i2cctrl.c:2006-2040). Poll START takes a client output buffer: inline OK writes bytes before return and leaves no pending read; PENDING retains the owner/length, never the buffer. COLLECT supplies its own buffer; wrong owner, length mismatch or no pending read gives IDLE under NT v1. DRAIN discards and returns IDLE on the live NT path. Close drains under live authority; revocation cancels and retires in software. Test inline reuse and split-phase owner mismatch, the 7.3 thresholds, optional-method projections, and byte-issue guarantees before and after revocation. |
| Pinned I2C client binding | Record 0012f explicitly sets the hook flag only for BUSY. Before using the pin, agree and carry both assertions in the client binding contract in the pin manifest. Native 9x/DOS NOT_READY (-2) must yield logical NOT_READY (-23) with the no-byte-issued flag set. Identified revocation after a command was issued must yield logical NOT_READY (-23) with the flag cleared. Run both through the pinned client in step 1b. |
| SMBus claim hand-back | Before using the SMBus pin, the joint binding agreement must require winhid to amend record 0012 section 6 to define adapter release after use as hand-back to the platform claim code in the image that made the claim, and to end adapter access at hand-back or forced loss. Align it with 0012c D-SMB-09 and 8.3. Keep that image loaded and retain the claim and exclusion at the original tuple while BUSY persists, an IMC acknowledgement is missing or claim unwind is unverified, including after last-device remove. Treat unload with unresolved state as forced loss, retain the claim until restart and start any reload quarantined at the original tuple. Release after forced loss requires a platform reset that proves the state clear. With live authority, release requires verified unwind and hand-off completion or such a reset. |
| SMBus header | `include/plat_smb_bus.h` supplies PCI configuration read/write and claim-checked SMBus window access for the pinned S3 source binding. Use `include/plat_smb_xfer.h` for a separately versioned runtime transaction table if needed (question 4). Keep PAD_SMB_IF through peer handover (10.3). |

## 11. Compatibility and acceptance

Use the section 12 gates for the compatibility profile and separately approved deltas. Capture unsafe history with fake ops only (question 23).

1. Before mixed-file reduction, freeze the old provider and client binaries,
   source revisions, build inputs and fixtures. Build minimal capture variants
   of the old implementations and record controller and client-wire operations
   at the handover seams. Keep the capture code and raw traces reproducible
   from the frozen sources. Compare the same seam at each handover and capture
   the post-input provider baseline before the affected core switchover.
2. Define the normalized format and runner in step 3, then recapture from
   the frozen baselines. Keep separate goldens by subject, fixture and old
   behaviour, identified by source revision, profile and assumptions. Re-run
   after instrumentation changes and keep capture code out of shipped images.
   Drive firmware bytes, fake clocks and faults from fixture data. Trace ops choice and order, widths, addresses, values and failures, logical maps and claims, delays, delivered events and returned data. Use stable logical ids for addresses of allocations and host pointers. Encode physical and register addresses at a fixed width, clock values from the fake clock, buffers as bytes, and event/return values with stable codes. Emit ASCII LF comparison artifacts and normalize golden text only for comparison. Tracked text follows .gitattributes. Remove host paths, process addresses and wall-clock noise only. Preserve order and every hardware-visible operation, including differences in widths, retries, status, and rollback. Delimit each invocation so a missing final operation fails comparison.
3. Compare the same profile byte for byte against its golden and across all built compilers. Compare final register and memory state, pending operations and resource balance as well as the trace. Include map/alloc/claim failures, interrupted or stale ownership, busy and timeout edges with wrap, and boundedness fixtures as applicable. Add a before/after failing vector for each drift or one-sided fix and update only the expected results covered by that change.
4. Run existing host integration suites from their moved entry points. Keep the platform assertions and fixtures for surviving functionality, updating paths and the minimum test wiring for the extracted core. The 9x suite already checks link and probe format, host lifecycle and owner paths (src/host/9x/test/test.cmd:30-50,79-114). The NT suite has distinct AML, I2C and SMBus fixtures and WDM and boot-image tests (src/host/nt/test/hosttest.py:56-73,398-448). Retain the legacy/WDM ABI and ownership assertions and the existing MMIO access-width audit (src/host/nt/test/mmio_width.py).
5. Build the affected production variants with their normal kits. Audit object and image symbol maps, imports and relocations before and after. Core objects may reference other approved core objects and known compiler support resolved by the image. Audit compiler-generated memory, arithmetic and stack helpers, check retail NT 3.1/3.5/3.51/4.0 import allowlists and WDM x86/x64 imports, and check DOS flat and VxD LE entry, locked sections and fixups. Keep test and probe symbols out of release images. Record per-image bytes, code/data/BSS and locked/resident bytes, maximum stack and context/workspace, pool and map high-water, and optional-feature costs. Use before and after figures per profile, compare against the host loader's actual limits and established baseline, and require an agreed budget before accepting an increase above that baseline.

A merge step passes only when both old-profile golden comparisons pass for the affected subject on all three compilers, all applicable integration and ABI checks pass, production variants link and pass their import/layout audits, failure vectors leave the expected register and lifetime state, and image/memory reports meet the profile's budget. Each trace exception requires an approved, isolated drift/fix change with its own expected delta. Question 23 governs changes required by switchover. A skipped result leaves the gate pending. The buildable relocation uses the equivalent gate on pre-core builds and existing tests. Check source byte identity separately from mechanical wiring changes.

Guest runs establish real loader and retail kernel acceptance, VMM/VCPI and handover, ConfigMgr/HAL/PnP grants, actual interrupt or power ordering, ACPI co-ownership, and PCI routing/decode with real guest firmware. Record the guest configuration, driver variant, device set, outcome and evidence in each driver README and docs/testing/. A guest without a model or device for a subject establishes only the paths it exercises. Host fault injection and trace equality remain the parity evidence.

## 12. Order of work

| Step | Gate before the next step |
|---|---|
| 1a. Agree this record, freeze the old binaries and build minimal trace capture (section 11, item 1). | Verify reproducible capture of the pre-handover controller and client-wire operations before reducing mixed files. |
| 1b. Before S3, S4 and any dependent handover build, deliver the bindings from 10.5 in preparatory changes at the section 3 public paths. Add an `include/` row to the AGENTS.md Layout table in the first step 1b commit that creates the folder. Stage `include/plat_types.h` and each canonical ABI header with the first binding that needs it. Keep compatibility include paths for existing builds. Deliver `include/plat_smb_bus.h` before winhid task 8.33. Deliver `include/plat_i2c_bus.h`, its NT alias, the separate logical table and the DOS/9x I2C_IF suffix before winhid task 8.34. | Verify each with the pinned rdc-winhid client on the affected targets. Check native ABI layout and calls, suffix discovery and results. For SMBus, check configuration, claim-checked window access and retained exclusion under 8.3. At the pinned client boundary assert logical NOT_READY with the no-byte-issued flag set for each of native -2 and -3, and logical NOT_READY with the flag cleared for revocation after a command was issued. Update winhid's platform pin, manifest and build path resolution together for the public files used by each delivery in record 0009 section 1. Verify existing builds against the updated pin. |
| 1c. Gate the input handover. Use rdc-winhid record 0001 section 14 as amended by section 20.2 for the non-DOS Step A/B sequence and platform record 0006 sections 3-4 and 7 for the implemented routes and interim delivery. Gate DOS Step A under 8.4. Winhid's DOS core owns the 8042 and aux port when the platform runs with /NOKBC and receives the in-tree I2C pointer through the event ring. After task 3.2, Step A may stage the separate 9x PLAT.VXD with the interim client, ptp.c and hidmouse.c at file version 0.2.0.0 and capability word 80000012h. Step B PLAT.VXD removes the interim client at 0.3.0.0 and 80000002h. VxDs with INPUT set use file versions below 0.2.0.0. The legacy 9x input build uses 0.1.0.0. PLAT.386 retains 0.1.0.0 and 80000013h while INPUT is set. The independent DOS word for the baseline and DOS Step A is 8000001Fh. Apply record 0006 section 4.1 when the DOS in-tree I2C client is retired. Amended by record 0009: the preceding exact pairs are prefix-only. With the full suffix and versioned logical acquisition reply with Drop, Step A PLAT.VXD is 0.2.1.0 / 80000032h, Step B is 0.3.1.0 / 80000022h, and PLAT.386 with INPUT and INTREE_I2C is 0.1.1.0 / 80000033h. The matched DOS baseline and DOS Step A pair reports 8000003Fh. Keep the ownership floors and apply record 0008 section 5.1 before pairing. Step B requires proof of the direct winhid VxD client against the retained platform bus interface on Windows 95, 98 first edition, 98 SE, Me and 3.x enhanced mode before retiring those I2C routes and client packages. For DOS, prove the platform-hosted module and resident ring before retiring the remaining 8042 injection code. Gate legacy NT and WDM input client retirement separately, including PLATHIDI. | Complete the applicable binding delivery in step 1b before its dependent replacement build. Apply question 23 at the first affected live binding, including 7.2 inventory and P2SB, 8.2 AUX arbitration, 8.3 paced launch and FCH unwind/quarantine, and 9.3 PCI and ECAM where used. Verify the WDM lifetime amendment in 10.1 at its first handover. Before removing the SMBus client or required PS/2 peer at 9x Step A, prove RDCSMBD.INF binding to RDCHID's in-image host and client, working input, peer handover and teardown under 8.4 and winhid record 0001 section 14. Check that Step A clears only PLAT-owned SMBus bindings for redetection and retires the PLATDEV.INF PCI\CC_0C05 row. Verify normal PnP selection and winhid uninstall of an unsaved RDCHID-owned SMBus instance on the reduced platform as specified in record 0006 sections 4.4, 7.1 and 9. Run the Step A service index 2 guest checks in record 0006 sections 7.1 and 9. On each target or later build that retains a distinct SMBus provider, complete the separate seam, transfer table and end-to-end gate under 8.4 and 10.3 before removal. Verify the retained DOS .MOD service, PLAT.386 V86 API, PLAT.VXD service and NT query routes with their replacement clients. Keep the command-byte audit and fixes with each path while it can run. Verify writes and restore, aux reply filtering and ambiguous in-flight non-aux bytes (8.4). At DOS Step A and on rollback, prove zero platform 8042 access under /NOKBC, winhid PS/2 takeover and ring-delivered relative and absolute I2C pointer streams, including the rdc-usb-dos coexistence case, and the unchanged platform path without /NOKBC. At Step B, check the loader and replacement I2C pointer delivery through the resident ring before retiring the remaining DOS 8042 injection path. Check SMBus disables and failed starts, and peer rollback and teardown with the paired 8.5 fixture. Transfer client test wiring and installer/settings entries, including mouse children/ports and the mixed 9x Mouse and NT WDM fixtures in section 3. Verify provider-only and replacement packages, exports, link maps and builds. Check the version and capability word per image under record 0006 sections 4.4 and 7.1. Capture the surviving baseline. |
| 2. Move surviving sources by section 3 and update AGENTS.md. Stage mechanical build/path wiring separately as needed to keep relocated imported files byte-identical apart from line endings. | Verify build, staging and test entry points including WIN4G. Any imported-file edit, including step 1 reductions, gets its own justified commit preserving notices. Use question 31 if staging cannot keep each slice buildable. |
| 3. Use the shared types staged in step 1b. Introduce include/plat_ops.h and the common runner. Define the normalized trace format and fixture profiles, then recapture the old traces using the frozen step 1 baselines. Establish compiler/import evidence and image budgets. | Each compiler passes the shared type and fake-ops contract checks. Both old behaviours are captured for each subject before its switchover. Retain a reproducible baseline build and make missing coverage visible. |
| 4. Merge ACPI tables and AML first. I2C enumeration consumes ACPI resources and owner resolution. Retain footprint-appropriate discovery/interpreter profiles. | Section 11 gate with table mapping/lifetime, complete and incomplete namespace, method and power traces, and unchanged downstream I2C and PCI/MCFG golden traces with the existing controller and relocation callers. |
| 5. Merge I2C bus/controller and GPIO provider operations. Keep both public v1 wrappers. | Section 11 gate plus layout and calls for both native v1 prefixes and the delivered logical table and DOS/9x suffix. Check suffix size discovery with Version 1, the step 1b result and flag assertions, admission and drain, opening and GPIO revocation, and interoperability with the pinned rdc-winhid client builds and fixtures from step 1. |
| 6. Merge the SMBus host controller with claims and client hand-off in the adapters. | Section 11 plus question 23: test i801/FCH and per-access generation, probe unwind, paced and frozen-clock bounds, verified abort/idle/hand-off, unresolved IMC quarantine, changed restore authority and zero late accesses. Decline profiles whose authority or recovery cannot be verified. Keep DOS feature selection. |
| 7. Merge PCI discovery/resources/relocation while the host owns claim and boot/move policy. | Section 11 plus question 23: before sizing hold the authorized, quiesced session in 9.3 and check conflicts. Verify restoration after the probe. Before relocation writes secure the destination under 9.3 through verification or rollback. Scope includes siblings and downstream traffic. Decline unsupported moves and record the compatibility delta. Test native widths, topology, power and rollback on the WIN4G, DOS, legacy NT and WDM paths as applicable. |
| 8. Resolve remaining drift and apply remaining fixes. One behavioural difference per commit with a test. | Drift gets the agreed result pinned with a failing-before test. A one-sided fix has a vector that fails on the affected pre-fix profile and passes on both afterward. Every other trace, ABI and production gate still passes. Check affected guest legs for changes that require device or OS evidence. |
| 9. Complete Release 2 layout and release evidence. | Verify lowercase family and driver folders from the roadmap Release 2 checklist and record 0004 sections 9-10 as adjusted by the earlier removals. Keep DOS and win1-3 packages self-contained, use pci-4g on DOS/Windows/VxD families and pci-reloc where supported on NT, keep NT 3.x/4.0 manual install, use per-driver WDM INFs, and omit the combined development image. Check each applicable image, install/removal instructions, root readme.txt, SHA256.TXT, LICENSE and LICENSE-docs.md, and the recorded guest evidence before updating the release checklist. |

For each affected slice maintain NOTICE.md, incoming notices and origin evidence; document changed settings and their owning package in docs/using, including Smbus mode. Record guest, date and result in the driver README and docs/testing.

Proposed guest legs, with checks shared across subjects where the guest provides the device:

- DOS and Windows 3.x on one image. Boot through the flat loader, exercise .MOD table lookup and the PCI boot path if a movable BAR is provided, enter enhanced mode to check PLAT.386 claiming and the V86 table lookup, then return and check DOS restart. Cover real or standard mode on the same image where available.
- One 98 or ME image. Check PLAT.VXD service discovery and managed I2C/SMBus resources, remove/restart and APM where supported. Run WIN4G with a controlled eligible fixture and compare config snapshots across boot; use the no-move case to verify no unexpected changes.
- One NT 3.1 image for loader/imports, the internal I2C bus query and worker shutdown. Check legacy relocation at boot on a controlled guest with a known movable BAR and compare config and claims. Add an NT 4.0 run only where a supported test fixture or an exercised HAL path differs from the first leg.
- One 2000 or XP x86 WDM image for assigned resources, child interface reference/removal, D-state transitions and one transfer on each supported controller fixture. Use a short XP x64 load/start/stop check for the separately linked x64 image. Record absent devices or unavailable transitions explicitly.

## 13. Questions

Questions 1 to 4 decide structure and the SMBus contracts. Questions 5 to 21 refer to the options in sections 6.6, 7.6, 8.6 and 9.6. Questions 22 to 27 cover PCI claims, live safety, I2C convergence, SMBus startup, WDM lifecycle and ECAM. Questions 28 to 31 decide I2C binding, first handover, SMBus deployment and relocation staging. Questions 32 to 38 cover fallback, logical methods, inline completion, boot reservations, busy results, shared fixture ownership and WDM query policy. Option (a) is recommended except for question 29, where option (b) is recommended. Question 36 records the adopted mapping, and question 39 records the adopted DOS aux ownership option (a).

**Decided by the maintainers:** questions 1 to 37 take the recommended option each, which is option (a) except for question 29, where it is option (b). In particular: the NT AML interpreter and table code is the base, taken static-first by the DOS and 9x builds (question 1); the copies converge bit for bit first and then by one commit per difference (question 2); public headers are in include/ and private headers sit beside each core (question 3); and the SMBus interface is agreed with winhid in a separate record before the SMBus step S3 (question 4).

1. **Base of the single AML implementation.** (a) The NT interpreter and
   table code is the base for every build; the DOS and 9x builds take it
   static-first (tables, namespace walk, resource decoder) with evaluation
   compiled out until its memory is measured (6.3), and the 9x bounded
   walker's ownership and completeness rules and legacy hints move into it.
   (b) Keep two implementations, a static walker for the DOS and 9x line and
   the interpreter for NT, sharing only the table access and the resource
   decoder.
2. **How the copies converge.** (a) Each subject's first core commit
   reproduces both existing behaviours bit for bit through compatibility
   profiles, subject to the isolated safety deltas in question 23. Resolve
   each drift and apply each one-sided fix to both profiles in its own
   commit with a test
   (section 12 step 8). (b) Converge in the merge commit, so the core has one
   behaviour at once, and prove it with the existing tests only.
3. **Where the headers live.** (a) The platform interface and the types
   (`include/plat_types.h`, `include/plat_ops.h`) and the public bus tables in
   `include/`; each subject's private headers beside its core in
   `src/core/<subject>/`. (b) Every header in `include/`.
4. **The SMBus host interface for rdc-winhid.** (a) Agree both contracts with rdc-winhid before S3 in a separate record. Pin `include/plat_smb_bus.h` for PCI configuration and claim-checked SMBus window access. It supplies the VxD staging accessors (pci_fill, pci_rd32, pci_rd8, pci_enable, pci_wr8 and PCI_BDF) and applicable NT configuration accessors (rdc-winhid record 0012 section 6 and 0012e D-X-24 at `17d2a153`). The source adapter verifies the window claim before I/O or MMIO and satisfies "release after use" by handing the claim back to the platform claim owner (10.5). The owner is the platform claim code in the image that made the claim. Keep that image loaded and retain the claim and exclusion at the original tuple while BUSY persists, an IMC acknowledgement is missing or claim unwind is unverified, including after last-device remove. Treat unload with unresolved state as forced loss, retain the claim until restart and start any reload quarantined at the original tuple. Forced loss ends hardware access and permits release only by a platform reset that proves the state clear. With live authority, release requires verified unwind and hand-off completion or such a reset (8.3). Scope writes by verified identity and extent and explicitly authorize decode/mode changes; no placement authority follows from that claim. Amended by record 0009: section 2.6 specifies the versioned runtime table in `include/plat_smb_xfer.h` for each target retaining a distinct provider. For that table the platform provider alone holds the claim and performs configuration and sequencing; clients hold transaction handles. Pin each consumer until the agreed replacement and peer pass the target gate. (b) Specify both contracts and their migration here in a preparatory slice before S3 with the same grants and verification.

The questions of the subject sections, in order:

5. to 7. Section 6.6: firmware personality of the evaluator; memory limits
   of evaluation on DOS and the VxDs; firmware grants beyond assigned
   controller windows.
8. to 10. Section 7.6: which LPSS and timing profiles retire after parity;
   which GPIO port, stride and mux rules win; one fallback and presence policy
   for the clients.
11. to 15. Section 8.6: how a WDM client binds to the SMBus controller;
   unknown Intel parts and FCH coverage; arbitration when firmware does not
   answer; the paced i801 service (question 30); PCI state on an orderly detach.
16. to 21. Section 9.6: DOS boot disable scope; WIN4G default selection;
   legacy NT upstream authority; firmware facts for early hosts; global high
   window cleanup; the legacy NT size ceiling.

22. **Legacy NT function claims.** (a) Fail closed on a claimed-function
    move until the adapter can prove concurrent reservations and a
    supported final transition, with whole-function rollback. (b) Add
    a verified dual-reservation and claim-transition adapter as a
    prerequisite to owned-function relocation (9.3-9.5).
23. **Required safety changes at switchover.** (a) Approve and test each required live delta in its own preparatory commit, before the first affected handover or extraction. Check ACPI span, request authority and inventory completeness; I2C opening, raw/target/AML GPIO, P2SB visibility and finite polling; SMBus per-access grant, AUX arbitration, paced launch, bounded abort, verified claim unwind and retained FCH quarantine; PCI admission, ECAM page proof and destination assurance in 9.3. Keep unsafe traces fake-only. Block the affected operation when admission cannot be proved and record the resulting compatibility loss. (b) Retain the existing binding on affected targets until a replacement can pass those checks; gate the corresponding handover or extraction while it is pending.
24. **I2C convergence.** (a) Reject unsupported GPIO polarity values
    2 and 3 and propagate abort or timeout from pending-read drain
    before admitting a new synchronous request. (b) Keep the old
    projections as explicit profiles with bounded recovery and
    documented polarity handling (7.2-7.3).
25. **SMBus startup without a client.** (a) Keep Smbus=0 as a no-access
    controller gate and prepare only on an authorized client request
    after handover. (b) Allow independently enabled provider inventory
    and preparation through an explicit setting and document its
    interaction with existing disables (8.4).
26. **WDM lifecycle after parity.** (a) Keep image-wide stop and the
    restart gate until incremental bind, unaffected-host survival
    and shared firmware reopen pass independent tests. (b) Retain
    restart-only behavior for these paths (6.4 and 8.4).
27. **NT live ECAM mapping.** (a) Use machine-physical mapping
    for verified ECAM and retain HAL translation for BAR bus space.
    (b) Keep the old ECAM translation on an explicitly verified
    compatibility profile. Both require physical function-page proof
    before any live access under 9.3.

28. **I2C binding and extension.** (a) Keep NT v1 as an exact native alias and use a separate logical adapter table. Keep the I2C_IF Version field at 1. The name v2 denotes the size-advertised suffix discovered through the existing entry points in 10.5. (b) Negotiate separate major-2 exports on the flat hosts, retaining the v1 discovery entry points and the same NT ABI.
29. **First I2C handover.** (a) Pin a v1-only replacement with provider-side AML, inventory/open, transfers and permitted GPIO through Step B, and deliver the extension separately before S4. (b) Deliver the NT alias, separate logical table and DOS/9x suffix in step 1b in section 12. Verify them with the pinned client before winhid task 8.34 and keep interim delivery until each dependent client passes its handover gates.
30. **SMBus deployment and paced service.** (a) Stage the verified source dependency, then move provider-backed targets to the runtime transaction table with ready/withdrawal notifications. Admit paced launch and service together under 8.3. (b) Retain the pinned claim-owning source adapter where verified. Allow the provider to split service only with measured START-to-service and per-byte bounds. Disable paced operations wherever the chosen contract cannot be met. Question 4 governs both agreements.
31. **Buildable relocation staging.** (a) Prepare compatible build wiring, move imported files byte-identically, and repair their internals in separate justified commits. (b) Agree an intermediate relocation boundary with maintainers before a split that cannot keep each slice buildable. Keep imported-file edits independently reviewable in either case.

32. **Flat-host fallback at Step B.** (a) Serve v1 a generation-scoped cache of ACK-positive candidates, built only under exclusive pre-client discovery with complete firmware evidence. Inventory and late registration read the cache. On resume, retain only candidates revalidated for the current generation without probing bound targets. Refresh by probing only after client detach and proof of exclusive idle access. (b) Allow live probes only with provider-owned address reservations taken before client setup and held through use and drain, including late clients. Use a negotiated target-open seam where v1 cannot enforce that reservation. Keep the interim client until admission and v1 candidate delivery pass 7.2.
33. **Logical Evaluate surface.** (a) Adopt the four methods and Inventory/Open projections in 10.5. (b) Include optional typed _CRS and _DSM methods with explicit capability and result contracts. Agree supported methods and native status projections with rdc-winhid before any dependent binding. A binding that requires the richer logical outcomes needs the provider capability and result path in 10.5.
34. **SMBus inline completion.** (a) Use a tag and Collect for every accepted Start as in 8.4. (b) Add a reply span to Start for inline delivery and return a tag only for pending work. Verify inline read data and short-span lengths under either contract before agreeing the runtime binding.
35. **Boot-time PCI reservation.** (a) Count an exclusive DOS/WIN4G boot session plus a planner-owned destination reservation as equivalent when the adapter proves all affected resources and reservation conflicts are covered and competing access or assignment stays excluded through verification or rollback. (b) Require a platform-backed reservation in all modes. Decline any move whose required assurance cannot be proved.
36. **Logical I2C result mapping.** Map native 9x/DOS BUSY (-3) and NOT_READY (-2) to logical NOT_READY (-23) with the no-byte-issued flag. Map ordinary -1 to ERR (-21). Preserve native results, keep readiness and lifetime separate, and apply the retry rule in 10.5. Verify the mapping through the pinned client (rdc-winhid record 0012 section 6 and 0012f at `17d2a153`).

37. **SMBus guest fixture ownership.** (a) Split the fixture at handover, with FCH in the provider and ELAN/RMI4 models in rdc-winhid. (b) Pin a shared combined fixture in both projects. Both keep the paired guest cases reproducible across step 1 (8.5).
38. **WDM SMBus query veto at handover.** (a) Retain the started-image veto for query-stop and query-remove, and verify actual stop and power paths separately. (b) Amend the veto only with verified child-first orderly removal and cancel/restart behavior through the live PnP binding. Both apply forced-loss and quarantine rules at actual stop (8.3-8.4).

39. **DOS aux ownership between Step A and Step B.** (a) One owner per boot
    chosen by /NOKBC; the in-tree DOS I2C pointer goes to the event ring
    under /NOKBC; the pad code leaves at Step A and the injection path at
    Step B (8.4). (b) The platform keeps the whole aux path until Step B
    and winhid's DOS PS/2 takeover waits for Step B. (c) Split at Step A
    with an 8042 handshake, recording drain arbitration, IRQ 12 routing,
    BIOS consumer state, mailbox and D2h handling.

## 14. Risks

| Risk | Control and evidence |
|---|---|
| Loss of intentional compatibility through a shared implementation | Keep old profile traces and review all retained differences in sections 6-9. Isolate required live deltas under question 23 and later convergence under step 8. |
| DOS pool and VxD locked image pressure, NT stack and retail imports | Build out the interpreter and other large optional features where unused. Report bounded allocations, worst-case stack, mapping high-water, imports and locked sections for each production image at each gate. |
| AML or GPIO touches a shared or unowned operation region | Validate and scope firmware accesses to the assigned ranges. Track platform power authority, including acpi.sys on WDM. Keep polling fallback where already supported. Use region denial/overlap vectors and guest power evidence. A private AML mutex cannot exclude acpi.sys (record 0004 section 5.2). |
| Client references outlive a controller, revoke races an admitted transfer, or callbacks outlive their module | Close admission and drain before releasing normal resources. Serialize grant validation and each access with adapter revocation, then drain software callers separately after forced loss. Pin and retire owner generations with the ABI-specific references and run lifecycle tests for late registration, reattach, forced exit and in-flight power changes. |
| Native access width, clock quantisation or address width changes on a compiler or platform | Check emitted MMIO width, byte-lane and W1C vectors, wrap-safe time and stall/worker wait behaviour. Exercise 64-bit physical addresses, pointer sizes, overflow and lease retirement separately. |
| PCI relocation touches another owner's resource or fails partway through a window/BAR update | Keep existing resource authority and compatibility profiles, use bounded fake-config failure and restore tests, and qualify write order and resulting topology on a controlled guest. Treat loss of ownership or unverifiable restoration as a distinct failure. |
| Input and platform packages disagree about provider arrival, version or owner readiness | Keep the existing ABI contracts and reconcile section 10.4 against the winhid design. Test late arrival, skew, provider absence and shutdown through their actual loader paths. |
| Available guest hardware exercises only a subset of device quirks | Record the enumerated devices and exercised cases, and carry untested cases as pending evidence. Do not infer real controller or firmware behaviour solely from fake-ops parity. |
