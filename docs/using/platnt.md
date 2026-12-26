# platnt.sys on Windows NT 3.1 to 4.0

`platnt.sys` is the legacy I2C provider for development. It discovers and
claims I2C controllers, provides ACPI and GPIO support and publishes the
kernel I2C bus interface. The NT packages use `plati2c.sys`. NT input
drivers and their settings moved to rdc-winhid (record 0018, slice P-NT).

## Development install

Build `platnt` as described in the [NT host README](../../src/host/nt/README.md).
Copy `platnt.sys` to `%SystemRoot%\system32\drivers`. Use the
[Regedt32 value-entry steps](nt3-4-install.md#regedt32-value-entry) to
register the `platnt` service with Type 1, Start 1, ErrorControl 1, Group
Base and ImagePath `System32\drivers\platnt.sys`. Enable only one legacy
I2C provider per system. Both drivers publish `\Device\PlatI2c`.
Disable the `plati2c` service before restarting.

## Settings

Set DWORDs under `HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services\platnt\Parameters`.

| Setting | Default | Meaning |
|---|---|---|
| `I2cHid` | 1 | 0 disables I2C controller discovery. 1 enables firmware targets and legacy fallback addresses. 2 enables firmware targets only, with the same controller matcher as mode 1. |
| `I2cHidAml` | 1 | 0 uses literal ACPI resources for discovery. |
| `I2cHidGpio` | 1 | 1 uses firmware-described GPIO lines when the window can be claimed. |
| `PciReloc` | 1 | 0 leaves BARs in place, 1 permits relocation of owned BARs, 2 requests the global move before discovery. |
| `I2cOwnedCount` | Absent | If supplied, limits ACPI and fixed FCH discovery to the listed MMIO bases. 0 excludes all such bases. |
| `I2cOwned0` through `I2cOwned7` | 0 | Low 32 bits of the owned controller's physical MMIO base. |
| `BootWaitMs` | 1500 | Boot-time service interval in milliseconds. |
| `NoPollTimer` | 0 | 1 disables the host poll timer. |
| `TimerResolution` | 1 | Requests 1 ms clock resolution when the kernel supports it. |
| `ClockCheck` | 1 | 0 disables the run-time HAL tick calibration against the real-time clock. |
| `DebugLevel` | 2 | 1 errors, 2 information, 3 debug, 4 trace. |
| `DebugPort` | 0 | Optional serial debug port base. |

See [the I2C provider guide](plat-i2c.md) for the resource claim and GPIO
limits. Use the [manual removal steps](nt3-4-install.md#remove) with the
`platnt` service. Disable its I2C clients first.
