# i2chid

HID over I2C for DOS, Windows 3.x and Windows 95, 98 and ME: the touchpads and
touch screens of notebooks on the Synopsys DesignWare I2C controllers of the
Intel LPSS (PCI functions, or ACPI devices on Bay Trail, Cherry Trail,
Haswell and Broadwell) and of the AMD FCH. The devices come from the ACPI
tables: each `PNP0C50` / `ACPI0C50` device with its `I2cSerialBus` address,
the controller that resource names, the HID descriptor register its `_DSM`
returns, and its `GpioInt` line. Without one, the usual touchpad addresses are
tried. When the `GpioInt` pad can be read, the input register is read only
while the line is asserted; otherwise it is polled. Touchpads go to the
gesture engine in touchpad mode, other pointers to the mouse code. WINUSB's
switch `/NOI2C` turned it off.

In WINUSB 1.4 this was part of `WINUCORE.BIN` (DOS and Windows 3.x) and
`WINUSB.VXD` (Windows 95, 98 and ME). `WINUSBS.INF` listed the Intel LPSS I2C
controllers (`PCI\VEN_8086&CC_0C80`) for `WINUSB.VXD`. `dwi2c.c` and `gpio.c`
also served WINAUDIO's codec drivers.
Intel functions of class 1180h (signal processing controller, Broxton, Gemini Lake and Sunrise Point) are taken too, only when the device id is a listed I2C controller (`i2c_pci_class` in `dwi2c.c`; ids after Linux intel-lpss-pci).

## Files

| File | What it is | From WINUSB 1.4 |
|---|---|---|
| `i2c.c` | HID over I2C: devices from ACPI, descriptor, reports | `src/core/i2c.c` |
| `i2cif.c` | Foreign client registration, inventory and transfer lifetime | This project |
| `i2cif.h` | DOS and 9x bus interface and controller hooks | This project |
| `test/i2cif_test.c` | Host tests for the foreign bus interface | This project |
| `test/i2cif_stub.h` | Bus interface stubs for the legacy HID host test | This project |
| `i2cbus.h` | The I2C master and GPIO interface | `src/core/i2cbus.h` |
| `dwi2c.c` | The DesignWare I2C master (polled, up to 400 kHz) | `src/core/dwi2c.c` |
| `gpio.c` | Intel GPIO pads (Sunrise Point to Panther Lake, Bay Trail, Cherry Trail) and AMD FCH GPIO | `src/core/gpio.c` |
| `gpiotab.h` | The Intel GPIO communities and pad groups, generated from Linux's pinctrl tables | `src/core/gpiotab.h` |
| `mkgpio.py` | Generates `gpiotab.h` from a Linux tree | `src/tools/mkgpio.py` |
| `test/i2ctest.c`, `test/acpitest.c`, `test/tp.h` | Host tests: HID over I2C with `_DSM` and `GpioInt`, the ACPI scan | `src/tests/host/tp/` |

It also uses `acpi.c` and `core.h` from `../../common/winusb9x`.

## Building

None on its own. `i2c.c` includes WINUSB's `usb.h` (the HID mouse code) and
calls `ptp_input` and the other entries of WINUSB's gesture engine
`src/core/ptp.c`; neither is here. `dwi2c.c` and `gpio.c` compile on their own
with Open Watcom 2 (`wcc386 -q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei
-DWIN_USB -I..\..\common\winusb9x`). With WINUSB 1.4's `usb.h` added to the
include path, `i2c.c` compiles to an object too.

The host tests `#include` WINUSB's `core/ptp.c` and the module's C files by
WINUSB's own paths; they need WINUSB's tree to run.

## Status

Carried as WINUSB 1.4 has it. Not run here.

## Licence

WINUSB 1.4's code, under GPL version 2 ([LICENSE](../../../LICENSE)). `gpiotab.h`
holds data generated from Linux (GPL-2.0). See [NOTICE.md](../../../NOTICE.md).
