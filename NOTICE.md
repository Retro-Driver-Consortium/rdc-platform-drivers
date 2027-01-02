# Notice

This repository is distributed under the GNU General Public License version 2
([LICENSE](LICENSE)).

Every driver here so far comes from WINUSB 1.4 by ages2001, the snapshot of
it dated in its folder name `WINUSB-20261116` (also known as WINUSB 1.4-pre:
it has no git commit). Its files are copied as they are, byte for byte, but for
line endings. The host of the 9x line (`src/host/9x`) carries
WINUSB 1.4's front-end files (`dos/`, `core/corent.c` and `blk.c`, `vxd/`,
`pdr/`, `win/`, `tools/winsetup.c`, `inf/`), which arrived the same way and
are then reduced to their non-USB parts in commits of their own
(`src/host/9x/README.md`). The `win/` pointer drivers have since moved to rdc-winhid. None of the copied source files carries a copyright or licence
line of its own except the test files named below. WINUSB 1.4 is at
https://github.com/ages2001 (WINUSB, and USBNT for its older NT line).

## Files with other sources or licence lines

| Files | Where they come from | Licence |
|---|---|---|
| `src/common/acpiident/acpi_aml_arg.inc`, `src/common/acpiident/acpi_aml_const.inc`, `src/common/acpiident/acpi_ident.inc`, `src/common/acpiident/acpi_name_id.inc`, `src/common/acpiident/acpi_pkglen.inc`, `src/common/acpiident/acpi_pnp0c50.inc`, `src/common/acpiident/acpi_single_return.inc` | WINUSB 1.4 code extracted from `src/common/winusb9x/acpi.c` and adapted here | GPL-2.0-only |
| `src/i2c/i2chid/gpiotab.h`, `src/i2c/i2chidnt/gpiotab.h` | Data generated (by `mkgpio.py` or WINUSB's `gengpio.py`) from Linux `drivers/pinctrl/intel` (and `pinctrl-baytrail.c`, `pinctrl-cherryview.c`, `pinctrl-amd.c`), as each file says | GPL-2.0 (Linux) |
| `src/i2c/i2chidnt/dwi2cids.h` | The ACPI ids and clocks of the Sunrise Point and Apollo Lake I2C controllers, after Linux's `intel-lpss-acpi` driver | GPL-2.0 (Linux) |
| `src/i2c/i2chidnt/thc.c`, `src/i2c/i2chidnt/test/tthc.c`, the `THC_PCI` ids in `src/i2c/i2chidnt/dwi2cids.h` | Ids, register sequences, opcodes, the PRD entry and the pointer rule of the Touch Host Controller, after Linux's `intel-thc-hid` driver (Copyright (c) 2024 Intel Corporation); written anew | GPL-2.0 (Linux) |
| `src/i2c/i2chidnt/lpssids.h` | Intel LPSS I2C PCI ids and clocks generated from Linux's `intel-lpss-pci` driver | GPL-2.0 (Linux) |
| `src/smbus/smbtp/smbtp.c` | Protocols and PCI ids as Linux's `rmi_smbus.c`, `elan_i2c_smbus.c`, `i2c-i801.c` and `i2c-piix4.c` have them, as the files say | GPL-2.0 (Linux, for what follows it) |
| `src/smbus/smbtpnt/smbpci.h` | PCI IDs retained from the former NT i801 and FCH probe tables for the NT claim layer | GPL-2.0 |
| `src/host/9x/core/rdcuqdiv.c` | rdc-usb-dos `src/dos/rdcuqdiv.c` (commit 82b14063b, SHA-256 with LF line endings `7da6a6ffa253bf3cc08e8bab35b362ec4853da492a636b00887e7a69feb0cf79`), copied byte for byte, line endings aside; written new there | GPL-2.0 |
| `src/host/9x/test/rm386.py` | rdc-usb-dos `tests/boot/rm386.py` (commit 59e384247, SHA-256 with LF line endings `31cad18e37fcaa9d8098aeacd3c71df7292efbba9b990bb21293b4ff5566e34c`), copied byte for byte, line endings aside; written new there | GPL-2.0 |
| `src/host/9x/dos/winstor.asm` (`rst_unhook`), `src/host/9x/test/rstunhook.py` | After rdc-usb-dos `src/dos/rdcures.inc` (`rdcu_rst_unhook`) and `tests/dos-host/rstunhook.py` (commit cdcb12ea3); written new there | GPL-2.0 |
| `src/host/9x/dos/winstor.asm` (`init_fits`), `src/host/9x/test/initfits.py` | After rdc-usb-dos `src/dos/rdcudos.asm` (`init_fits`) and `tests/dos-host/initfits.py` (commit d40c76d9a); written new there | GPL-2.0 |
| `src/input/ps2tp/ps2tp.c` | Protocols "after Linux" `synaptics.c`, `elantech.c`, `alps.c`, `psmouse-base.c`, as the files say | GPL-2.0 (Linux, for what follows it) |
| `src/input/ps2tp/test/qemu/tptest.c`, `tptestw.c` | WINUSB 1.4's test programs; "Copyright (C) 2026 ages2001. GPL-2.0-only." | GPL-2.0-only |
| `src/input/ps2tp/test/qemu/alpspad.c` | QEMU device uses the ALPS v2 model data and wire rules from Linux `drivers/input/mouse/alps.c` through `alpspad_core.h` | GPL-2.0 (Linux, for what follows it) |
| `src/input/ps2tp/test/qemu/alpspad_core.h` | QEMU device model data and wire rules follow Linux `drivers/input/mouse/alps.c` | GPL-2.0 (Linux, for what follows it) |
| `src/input/ps2tp/test/ps2test.c` (ALPS v2 fixtures) | Mock model data and wire rules follow Linux `drivers/input/mouse/alps.c` | GPL-2.0 (Linux, for what follows it) |
| `src/input/ps2tp/test/qemu/synpad.c` | QEMU device models written for WINUSB's tests; "licensed under the terms of the GNU GPL, version 2 or later" | GPL-2.0-or-later |

Linux's code is GPL version 2 only; the files that follow it are distributed
here under version 2.

For the relocated NT input sources, protocols and test models, see
rdc-winhid record 0018, slice P-NT, and its provenance records.
