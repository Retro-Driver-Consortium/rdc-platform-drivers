# host/9x

The host of the DOS, Windows 1.x to 3.x and Windows 95, 98 and ME line
(design record 0001). The Windows VxDs provide I2C bus services. The DOS
core owns I2C controllers, PCI relocation, and the DOS module and event-ring
services.
Its front ends are `PLATDRV.SYS` and `PLATCORE.BIN` (DOS and
Windows 1.x to 3.x real and standard mode), `PLAT.386` (Windows 3.x 386 enhanced mode),
`PLAT.VXD` (Windows 95, 98 and ME), `PLATINST.EXE` and
`PLATUNIN.EXE` (DOS installer). The Windows pointer drivers `PLATMOU.DRV`,
`PLATMO12.DRV` and `PLATWHL.EXE` moved to rdc-winhid, which builds them as
`RDCMOU.DRV`, `RDCMO12.DRV` and `RDCWHL.EXE`; `setup/retired-files.txt`
keeps their names and hashes so Platform Setup can recognise and replace
an old copy when installing the 0123h DOS pair.

The front-end files arrived whole from WINUSB 1.4; each reduction to the
non-USB parts is a commit of its own that says what was cut and why.

The 0123h DOS pair is client-free. Winhid handles PS/2 and provides I2C
input through `RDCHI2C.MOD` and `RDCHDRV.SYS` together.
`/NOSMB`, `/NOTP` and `/NOPS2` are compatibility tokens. `/NOKBC`
selects the A20 gate order only. `/NOI2C` disables the I2C controllers.
See the [DOS settings](../../../docs/using/platdos.md).

## Files and where each came from

| Here | From WINUSB 1.4 (`src/`) |
|---|---|
| `dos/winstor.asm`, `dos/win30x.inc`, `dos/dosent.asm`, `dos/platdos.c` | `dos/` |
| `core/corent.c` | `core/` |
| `vxd/vxdent.asm`, `vxd/vxd.h`, `vxd/platvxd.c`, `vxd/pnp.c`, `vxd/pnpint.h`, `vxd/pnpin.c` | `vxd/` |
| `setup/winsetup.c`, `setup/setupini.h`, `setup/mouseini.h` | `tools/winsetup.c` |
| `inf/PLATDEV.INF` | `inf/` |

The SD card readers moved to rdc-mmcwin. The block layer, DOS drive-letter
slots, IOS services, `PLAT.PDR` and `PLATDSK.INF` left with them.
`PLATDRV.SYS` stays resident as a DOS character device and leaves drive
letters to DOS and its disk drivers.

The front ends derive from the platform and input paths of WINUSB.
The PS/2 input parts of `pnpusb.c` became `pnpin.c`.
`ps2.c` gains `ps2_release` (record 0001, section 5).

Written new (record 0001, section 3.3):

| File | What it is |
|---|---|
| `core/usb.h` | The host's interface to the modules: only WINUSB's `core/usb.h` declarations (HID mouse, gesture engine, ps2io, ps2tp, kbc, smbtp), guard `USB_H`, no USB type |
| `core/hidmouse.c` | `hid_mouse_new/input/free`: the HID 1.11 report descriptor walk for HID over I2C mice, tablets and touch screens; a device with a digitizer and a mouse collection on distinct report ids is served on whichever it sends |
| `core/hostopt.c`, `core/hostopt.h` | The shared host option parser |
| `core/tscdiv.h`, `core/rdcuqdiv.c` | The time stamp counter's 64-bit arithmetic without a compiler helper (`rdcuqdiv.c` is rdc-usb-dos's, `NOTICE.md`): `PLATCORE.BIN` and `PLAT.386` link no library |
| `build.cmd` | Builds `PLATCORE.BIN`, `PLATDRV.SYS`, `PLAT.386` and `PLAT.VXD` |
| `test/tdiv64.c` | `core/tscdiv.h` against the compiler's 64-bit arithmetic |
| `test/tpciport.c` | the PCI accesses of `winusb9x/pci.c` leave port CF8h as they found it |
| `test/linkcheck.py` | Rejects a library module in the `PLATCORE.BIN` and `PLAT.386` maps, USB symbols and retired input symbols in the applicable maps and checks that VxD CONST and CONST2 end at or before _bss_begin |
| `test/t_host.c`, `test/test.cmd` | The host unit tests |
| `test/isrchain.py` | Checks that PLATDRV.SYS hooks only INT 08h, 13h, 28h, 2Fh and 19h |
| `test/rstunhook.py`, `test/rm386.py` | The driver at INT 19h, run on an interpreter of the 386's real mode (`rm386.py` is rdc-usb-dos's, `NOTICE.md`): the poll and the core stopped, every pointer to its handlers put back; altered copies must fail |
| `test/initfits.py` | The driver loaded high into a block smaller than its file: refused with one line, FreeDOS's memory chain left whole; altered copies must fail |
| `test/tvxdlife.c`, `test/tvxdstub.h` | VxD lifecycle, bus services and I2C owners with mocked VMM services, plus 9x Configuration Manager startup and legacy backup restore |
| `test/contract.c`, `test/hdrcheck.py` | The header contract (record 0001, section 9) |

## Windows 3.x enhanced mode

PLAT.386 0.3.x owns the I2C controllers, DMA pool and poll timer. The DOS
resident still hands over through the 1605h startup information and the
V86 entry handles its requests. Service 0 and PM function 0 report API
version 0123h and capability word 80000062h with the I2C suffix and ACPI
identity enabled. Service 1 returns the ring-0 bus table after image
initialization. V86 function 20h also returns the table with the RDCP
signature to the system VM. PM functions 1 through 4 return FFFFh with
carry set.

RDCHID.386 from rdc-winhid supplies enhanced-mode input. Use RDCMOU.DRV
for its pointer route.

Two things differ from the pair this repository shipped before: `PLAT.386` links no
library, and it never sizes or moves a BAR. A controller whose window is above
4 GB, or not where it was, is left alone and logged. The DOS core sizes and
moves BARs only while it starts.

## Windows 95, 98 and ME

PLAT.VXD 0.3.x retains the I2C controller and bus interface, including
fallback ACK evidence for eligible controllers. I2C pointer input requires
RDCHID.VXD 0.0.1.0 or later from rdc-winhid and an active RDCMOU.DRV
mouse route. Setup installs PLAT.VXD and
PLATDEV.INF as a pair and accepts /NOPS2 for compatibility.

PLAT.VXD leaves the current PS/2 driver in place during startup.
For uninstall, V86 functions 3 and 4 still queue and report recovery
of legacy PS/2 settings for devnodes that still name PLAT.VXD. The
restore can finish clearing PLAT's own backup records after a prior
restore wrote the saved loader. It leaves settings owned by RDCHID.VXD
or another current driver alone. V86 function 21h reports this
ownership rule and function 20h returns the bus table to the system VM.

## Builds

`build.cmd` produces `PLATCORE.BIN`, `PLATDRV.SYS`, `PLAT.386` and `PLAT.VXD`
in `out/host/9x/`. PLAT.386 carries no input code (bus interface only).
`build-win.cmd` builds PLATINST.EXE and PLATUNIN.EXE. The DOS pointer handoff
fixtures exercise both entries through real INI edits and the Windows 1.x and 2.x
linker.

On Windows 98/ME installed with ACPI, the AMD0010, AMDI0010 and AMDI0510
controllers and the Intel controllers of record 0011 are firmware-managed.
Windows 95, and 98/ME without ACPI, have no Device Manager node for them. On a dynamic load their Device Manager nodes can
queue core startup. The core starts the controllers only when
it can verify their independence from PCI controllers. Owner-mode AML
lookup requires an absolute controller path and a fixed _CRS memory
descriptor for ACPI-only controllers. An Intel controller whose table holds
the address 0 takes the address that _CRS stores at run time, under the
checks of [record 0011](../../../docs/design/0011-9x-acpi-mode.md). Other
computed ACPI windows stay unresolved. PCI BAR alignment gives a conservative window
bound when the host checks for overlap without programming the BARs.
The host caches
eight owner-mode controller mappings and allows four remaps per slot.
A further window change makes that slot's start fail.

The DOS and Windows 3.x emulator readings of the I2C host are in
[dos-i2c-readings.md](../../../docs/testing/dos-i2c-readings.md).

## Licence

GNU GPL version 2, as the repository (`NOTICE.md`).
