# src/host/nt - NT platform providers

The NT input images and their sources, install files and tests moved to
rdc-winhid (record 0018, slice P-NT). Winhid owns `RDCPS2.SYS`,
`RDCSMB.SYS` and `RDCHIDI.SYS`. The platform's NT packages are
provider-only. Its former NT input images never shipped.

| Image | Entry | Function |
|---|---|---|
| `platnt.sys` | `img_all.c` | Legacy I2C development provider with the legacy discovery and BAR policy |
| `plati2c.sys` (legacy) | `img_i2c.c` | DesignWare I2C, ACPI, AML, GPIO and the named kernel bus endpoint |
| `plati2c.sys` (WDM) | `wdm/wdmi2c.c` | DesignWare I2C under Plug and Play with a bus interface on each routed child |
| `platrel.sys` | `img_rel.c` | Opt-in legacy PCI BAR and bridge-window relocation at boot |

The legacy providers target x86 NT 3.1 to 4.0 and publish
`\Device\PlatI2c`. Enable only one legacy I2C provider per system.
WDM `plati2c` binds
to listed ACPI and PCI controllers and uses the translated memory
range assigned by Plug and Play. It publishes children for usable
firmware routes. Kernel clients hold references to the bus and open
targets. The [public bindings record](../../../docs/design/0009-public-bindings.md)
describes the native and logical interfaces.
Each WDM child also answers the ACPI identity code with the path of its
I2C controller (record 0009, section 2.8).

## Files

Each file below arrived whole from WINUSB 1.4, one commit each, unless it is
marked new; the SHA-256 is over the snapshot file bytes (its `src/nt/src/`;
`NOTICE.md` names the snapshot).  Reduced files say what was cut.

| File | SHA-256 of the snapshot file | Changed here |
|---|---|---|
| `ntdrv.h` | `103aa0a4109b63563b73cc8ce4ad13fd39ed6eb6e32fcb5b43de149460ade1a5` | reduced: the controller interrupt, audio/client and winusbioc.h parts cut; `CONNECT_DATA` and the internal port IOCTLs declared (the NT 4.0 DDK has no `kbdmou.h`) |
| `usbos.h` | `66f7d512a236c22dfce59f6604b2c302ad575eae2bdab7a9135bbe1de6fe6574` | reduced: the store, entropy, firmware file and `OS_EVENT` services cut; under `_MSC_VER` the harness `ULONGLONG` is `unsigned __int64`, as MSVC 6.0 has no `long long`; NT MMIO uses fixed-width accessors in `ntos.c` to prevent narrowed register reads |
| `platpm.h` | written new | the I2C resume and PCI inventory entries shared with the host |
| `winusbnt.h` | `c1f9ce9e21b52e617d78ed74483037273c1b229e58af2534a0f1212d61cf2baa` | reduced: the USB controller, device, pipe, transfer, hub and class driver types, the USB protocol constants and the core API cut; the utilities, error values and I2C HID / PCI relocation entries stay |
| `winusbver.h` | `4eeee10265b12e74bd26c5281044d53a21233763dab949660e930ca074845fc6` | no |
| `usbinput.h` | `ee0feca195912b158f069053b23e42e0d343217e564c508f660863161c2b105e` | pinned input declarations retained for rdc-winhid |
| `ntos.c` | `5bed6b48a27471e66747d63e4d627c9c89c57570092052164dee6e5aedd30d49` | reduced: store, entropy, firmware files, `OS_EVENT` and the USB/audio/video/Thunderbolt/NVMe config names cut; the config table lists every name a module or the host asks `OsGetConfig` for; `NtAtomicAdd`/`NtAtomicSwap` call `InterlockedExchangeAdd`/`InterlockedExchange` under `_M_AMD64` |
| `ntmain.c` | `9cbaa8d720c9346b8621488174c1cba26a6e8f8bce84bb442f6f2e6e13dc5f94` | reduced: the USB controller start, the interrupt connection and the USB core calls cut; `DriverEntry`, the worker, the 8 ms poll timer and shutdown dispatch through the per-image table; the unload routine is gone |
| `build/fixpe.py` | `f86d8c3d2e6790b9482937d57adf2b92009b25cd7df65350df06d0303311008f` | no, run as it arrived |
| `build/pelayout.py` | - | written here: the layout check the build runs after `build/fixpe.py` (alignment and version fields) |
| `build/*/hal.exp`, `build/*/ntoskrnl.exp` | - | no (the export lists fixpe.py checks against) |
| `wdm/wdm.h` | `257fd4c6a6e87c5233776e85f77d553ba1cd75cb5e6ccdb4a040d55260411915` | yes, reduced for WDM |
| `wdm/wdmbus.c` | `9bead0ecb5d8e18563d2d93cb6882cd1e82d27cb053831bc918a8ed327e14a20` | yes, reduced for WDM |
| `wdm/wdmmain.c` | `acb2a5660e1452e3844e5eca78ce68dfb7c2f444bd939991c9be3bbad2200f3d` | yes, reduced for WDM |


The arrived storage headers and virtual SCSI port source moved with
the SD card readers to rdc-mmcwin.

| File | What it is |
|---|---|
| `platutil.c` | Shared memory, formatting and logging helpers from WINUSB's `usbutil.c`, and the PCI relocation helpers from `usbcore.c` |
| `platscan.c` | Legacy PCI discovery, BAR ownership, PciReloc policy and read-only AML BAR inventory |
| `platclaim.c`, `platclaim.h` | Legacy resource claims |
| `platsmb.h`, `smbowner.h` | Retained SMBus claim declarations and support, with the PCI IDs from `smbpci.h` |
| `i2cif.c`, `i2cif.h`, `i2cif_query.h` | NT I2C interface and provider dispatch |
| `platimg.h`, `platnt.rc` | The image entry table and version resource |
| `img_all.c`, `img_i2c.c`, `img_rel.c` | Legacy provider and relocation entry tables |
| `wdm/wdmi2c.c`, `wdm/wdmi2c.h`, `wdm/wdmids.c` | WDM controller, child interface and IDs |
| `build/fixpe5.py` | WDM image import and PE checks |

## Building

From the repository root:

    set MSVC6DIR=C:\path\to\msvc600
    set NTDDKDIR=C:\path\to\ntddk
    src\host\nt\build.cmd platnt
    src\host\nt\build.cmd all

`build.cmd` passes the target to `build.py`. Use `nt4` as an alias
for `platnt`. The image list in `build.py` specifies each output, source
list, entry-table source, service name and version resource. It lists `platnt`, `plati2c` and `platrel`.

The build compiles the selected sources as kernel C with MSVC 6.0 and
the NT 4.0 DDK. It generates the image's version definitions and compiles
`platnt.rc` with `rc.exe` and `cvtres`. Objects go under
`out/host/nt/nt4/obj/<image>/`. The DDK linker writes each `.sys` and
`.map` to `out/host/nt/nt4/`, using the native 3.10 subsystem, operating
system version 3.10, alignment 0x200 and `DriverEntry@8`, against `int64.lib`,
`ntoskrnl.lib` and `hal.lib`.

For each image, `build/fixpe.py` checks imports against NT 3.1 RTM, 3.1,
3.5, 3.51 and 4.0, checks the PE flags and relocations, and sets the
checksum. A separate layout check then refuses a section or file alignment
below 0x200 and a subsystem or operating system version above 3.10 (NT 3.1
refuses a driver aligned to 0x20). The layout check also refuses the mutex
and resource imports NT 3.1 treats specially. The build removes an image
the check refuses. The link-map check rejects USB host symbols. For each function
image it also rejects objects outside that image's declared sources and
module assignments. The relocation boot image also requires every
expected object to appear in its map.

## WDM build

Run from the repository root:

    python src/host/nt/build_wdm.py plati2c both

The command accepts an image name or all, followed by x86, amd64 or both.
WINDDK71DIR overrides the default kit location, tools/winddk71.
cl compiles with /W3 /WX. Objects, the version resource,
the SYS and link map are written under out/host/nt/wdm/<arch>/<image>/.

The WDM images use wxp for x86 and link with the native 5.01 subsystem.
fixpe5.py checks their imports
against Windows 2000 exports, sets the PE 5.00 version fields for that
target, and writes the checksum. The resulting x86 image targets Windows
2000 and XP. amd64 uses wnet and native 5.02, checks imports against XP
x64 exports, and has no signature. The amd64 link allows only the
compiler's GS unwind helper from its static CRT library. Both maps are
checked against build.py's module ownership table.

Use the generated `PLATI2C.INF` beside the SYS for the selected architecture.
The WDM lifecycle fixture and kernel compiles run from `test/hosttest.py`.


## Install files and settings

| Files under `inf/` | Use |
|---|---|
| `PLATI2C.REG`, `PLATI2C.INI` | Legacy I2C provider |
| `PLATREL.REG`, `PLATREL.INI` | Legacy PCI relocation |
| `PLATNT.REG` | Development service and value list for the reduced `platnt` provider |
| `PLATI2C.INF` | Template for the WDM I2C controller INF |

Use the [legacy install guide](../../../docs/using/nt3-4-install.md) and
the [platnt development settings](../../../docs/using/platnt.md) or the
[WDM controller guide](../../../docs/using/plati2c-wdm.md). The
`platrel` boot group and `PciReloc` setting are described in the
[PCI relocation guide](../../../docs/using/platrel.md).

## Host tests

Run `python src/host/nt/test/hosttest.py` from the repository root
with the same legacy kits as the build. The suite stages headers and
checks their contracts in kernel and harness modes. It covers the
legacy entry and relocation boot paths, resource and PCI handling,
AML and I2C, and WDM controller lifecycle. The MMIO audit checks
DesignWare register access width. See the
[NT host test record](../../../docs/testing/nt-host-tests.md) for
recorded results, including the historical input tests.
