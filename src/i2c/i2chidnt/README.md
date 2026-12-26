# i2chidnt

DesignWare I2C controller and GPIO support for Windows NT 3.1 to 4.0,
2000 and XP (x86 and XP x64). The provider discovers Intel LPSS and AMD
controllers on PCI or through ACPI and supplies the NT I2C bus table.
The HID client, device model and client tests moved to rdc-winhid's
`RDCHIDI.SYS` (record 0018, slice P-NT).

## Files

| File | What it is | From WINUSB 1.4 |
|---|---|---|
| `i2cctrl.c` | DesignWare, LPSS and AMD controllers, ACPI discovery and ownership, BAR guard, controller power and bus provider | Controller and discovery code from `src/nt/src/i2chid.c` |
| `i2cbus.h`, `i2cctrl.h` | Versioned bus table and provider declarations | Written here |
| `i2clegacy.c` | Pinned adapter for the original combined-host entry points | Written here |
| `i2chid.h` | Client declarations retained for `i2clegacy.c` | Written here |
| `gpio.c`, `gpio.h` | GPIO pads of Intel PCHs and SoCs, Bay Trail / Cherry Trail and AMD FCH: the power and reset `GpioIo` lines | `src/nt/src/gpio.c`, `gpio.h` |
| `gpiotab.h` | Intel GPIO tables, generated from Linux `drivers/pinctrl/intel` | `src/nt/src/gpiotab.h` |
| `dwi2cids.h` | Shared ACPI and PCI controller IDs for the legacy scan and WDM roles | New |
| `lpssids.h` | Intel LPSS I2C PCI ids and input clocks, generated from Linux's `intel-lpss-pci` | `src/nt/src/lpssids.h` |
| `test/taml.c` | Host test of the AML interpreter and GPIO guard | `src/nt/test/host/taml.c` |
| `test/ti2cown.c` | Host tests of controller ownership, AML, setup and wake | Written here |
| `test/ti2cbus.c` | Host test of bus requests, references and transfer serialization | Written here |

The provider also uses ACPI and AML from [common/winusbnt](../../common/winusbnt/README.md).

## Building

Build legacy `platnt` or `plati2c`, or the WDM `plati2c`, as described
in the [NT host README](../../host/nt/README.md). The platform builds
use `i2cctrl.c` directly. The pinned `i2clegacy.c` and its declarations
stay available for existing source consumers.

## Controller ownership

On legacy NT, `I2cOwnedCount` and `I2cOwned0` through `I2cOwned7` limit
ACPI and fixed FCH discovery when supplied. PCI discovery uses the host's
claimed functions. Firmware serial-bus routes must resolve to the
claimed controller. A descriptor without a source uses the device's
parent scope. The controller transfer lock serializes access. Suspend
closes admission and drains transfers before power-down. Resume
restores power, checks the BAR and restores controller programming
before reopening admission.

On WDM, the provider uses the resources assigned by Plug and Play.
When acpi.sys owns controller power, the provider leaves controller
_PS0 and _PS3 to it. GPIO windows are claimed when available. A refused
claim leaves the GPIO lines at firmware settings and the controller
can still start.

See the [legacy provider guide](../../../docs/using/plat-i2c.md) and
[WDM controller guide](../../../docs/using/plati2c-wdm.md) for settings
and installation.

## Licence

WINUSB 1.4's code, under GPL version 2 ([LICENSE](../../../LICENSE)).
`gpiotab.h` and `lpssids.h` hold data generated from Linux (GPL-2.0).
See [NOTICE.md](../../../NOTICE.md).
