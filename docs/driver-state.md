# The drivers and their state

What each driver in the source is for, which systems it is built for and how it was read.

## What each driver is for

| Driver | Devices | Windows | Builds on its own |
|---|---|---|---|
| `win4g` | PCI resources (64-bit BARs, bridge windows) the firmware put above 4 GB: moved below 4 GB at boot | 95, 98, ME | Yes: `WIN4G.VXD` |
| `pcirelocnt` | The same move, for 32-bit NT without PAE | NT 3.1 to 4.0, 2000, XP | No |
| `i2chid` | HID over I2C touchpads and touch screens on Intel LPSS and AMD DesignWare I2C controllers, found in ACPI | DOS, 3.x, 95, 98, ME | No |
| `i2chidnt` | DesignWare I2C controllers, ACPI and AML discovery, GPIO and the kernel bus interface; on x64 also Intel's Touch Host Controller in I2C mode | NT 3.1 to 4.0, 2000, XP; x64 from XP | No |
| `smbtp` | Synaptics RMI4 (InterTouch) and ELAN touchpads on the Intel i801 SMBus | DOS, 3.x, 95, 98, ME | No |
| `ps2tp` | PS/2 mouse (wheel, 5 buttons) and Synaptics and ELAN touchpads on the 8042 | 3.x, 95, 98, ME | No |

The touch pad drivers feed a gesture engine: one finger moves the pointer,
two fingers scroll, taps click, clickpad buttons, three-finger swipes for back
and forward. The DOS and 9x engine is in `src/common/winusb9x`.

NT input moved to rdc-winhid (record 0018, slice P-NT). Its owners are
`RDCPS2.SYS`, `RDCSMB.SYS` and `RDCHIDI.SYS`. The platform's NT packages
are provider-only. The old NT input images never shipped from the platform.

## Systems

Every driver is meant to run on WINUSB's whole range of systems, through two
hosts: the DOS, Windows 1.x to 3.x and 95/98/ME host (design record 0001;
the card readers of record 0003 moved to rdc-mmcwin) and the Windows NT host
(record 0002).
"Built" means the image builds from source and passes its host tests (a
released image is in `free/`; today only `WIN4G.VXD`); "Built, read" means
the image also has guest readings for the systems and features listed in
its cell. "planned" means its host is designed and still to be built.
"-" means it does not apply, for the reason given.

| Driver | DOS | Windows 1.x, 2.x | Windows 3.x | 95, 98, ME | NT 3.1 to 4.0 | 2000, XP | XP x64 |
|---|---|---|---|---|---|---|---|
| PCI move below 4 GB (`win4g`, `pcirelocnt`) | Built (0001: `PLATCORE.BIN`, at DOS boot), no guest reading | Built (0001: `PLATCORE.BIN`, at DOS boot), no guest reading | Built (0001: `PLATCORE.BIN`, at DOS boot), no guest reading | Built: `WIN4G.VXD` in `free/`, no guest reading | Built (0002: `platrel.sys`), no guest reading | - (Plug and Play owns the resources; turn off Above 4G decoding in the firmware) | - (a 64-bit kernel maps above 4 GB) |
| I2C (`i2chid`, `i2chidnt`) | Built (0001: `PLATCORE.BIN`), no guest reading | Built (0001: `PLATCORE.BIN`), no guest reading | Built (0001: `PLATCORE.BIN` and `PLAT.386` in 386 enhanced mode), no guest reading | Built (0001), no guest reading | `plati2c.sys` and the `platnt.sys` development provider | `plati2c.sys` (WDM) | `plati2c.sys` (WDM) |
| SMBus touch pads (`smbtp`) | - (0001 section 12: not in DOS) | - (real mode uses the DOS core) | Built (0001: `PLAT.386`, 386 enhanced mode only), no guest reading | Built (0001), no guest reading | rdc-winhid | rdc-winhid | rdc-winhid |
| PS/2 mouse and touch pads (`ps2tp`) | DRAFT: Removed at Step A. Winhid owns the PS/2 pad with /NOKBC. | Moved to winhid (`RDCMO12.DRV`) | Moved to winhid (`RDCMOU.DRV`, `RDCHID.386`) | Built, read in QEMU: on 95 OSR2, 98 SE and Me, install with PLATINST, first start with PLAT.VXD, PS/2 pointer and uninstall with PLATUNIN from a DOS box ([9x readings](testing/9x-guest-readings.md)). On 98 SE, also uninstall and reinstall from MS-DOS mode, and Device Manager Update Driver / Have Disk after PLATINST, restart and uninstall (original mouse values saved and restored). On 98 SE the ALPS v2 pad was read for detection, absolute mode, finger drag, stick and edge scroll (finger down scrolls the page down). The ALPS v1 model stays a plain mouse. Other touch pad readings are pending ([ALPS and install readings](testing/alps-v2-readings.md)). | rdc-winhid | rdc-winhid | rdc-winhid |

Readings dated in [docs/testing](testing/README.md).

## How each driver was evaluated

The host drivers have unit tests ([9x](testing/9x-module-tests.md),
[NT](testing/nt-host-tests.md)). QEMU guest readings cover the 9x
host's install, first start, PS/2 pointer and uninstall on Windows 95 OSR2,
98 SE and Me. The 98 SE readings also cover uninstall and reinstall from
MS-DOS mode and the Device Manager Have Disk route, including saving
and restoring the original mouse values. See the
[9x guest readings](testing/9x-guest-readings.md) and
[current install readings](testing/alps-v2-readings.md#the-9x-install-readings-on-the-current-build).

The QEMU `alpspad` model was read on 98 SE with `ps2tp` and on XP SP2
with the former platform PS/2 filter. The Dell Latitude D800 DualPoint model was checked
for ALPS v2 detection, absolute mode, finger drag, stick and edge scroll.
On both lines, moving the finger down scrolls the page down. XP SP2 also
has tap and button readings and a stock PS/2 mouse reading with the mouse
left to `i8042prt`. The ALPS v1 model stays a plain mouse on both lines.
See the [ALPS emulator readings](testing/alps-v2-readings.md) and
the [check for a real Dell Latitude D800](testing/alps-v2-d800-check.md).

Guest checks are still pending for the DOS real-mode core, Windows 1.x to
3.x, HID over I2C, SMBus, PCI move (`win4g`), the NT 3.1 to 4.0 images,
and the remaining Windows 2000 and XP images. Other touch pad protocols
still await readings on the 9x host. The earlier NT 3.51 and 4.0 card reader
readings are kept as history in [the issue record](issues/01-nt-host-guest-checks.md).
WINUSB 1.4's own test records are summarized in
[the WINUSB evaluation](testing/winusb-1.4-evaluation.md).
