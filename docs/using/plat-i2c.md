# I2C controllers on Windows NT 3.1 to 4.0

`plati2c.sys` drives Intel LPSS and AMD DesignWare controllers on PCI or
described by ACPI, with GPIO when available. It starts in the Base group
and serves kernel clients through `\Device\PlatI2c`. Winhid's
`RDCHIDI.SYS` consumes the I2C bus interface (rdc-winhid record 0018).

## Install and remove

Follow the [manual install and removal](nt3-4-install.md) for plati2c.
Enable only one legacy I2C provider per system. Disable the
[development provider](platnt.md) before starting plati2c. Both publish `\Device\PlatI2c`. Install the provider before its clients and disable the
clients before removing the provider.

## Parameters

Use DWORD values in each service's Parameters key under
HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services.

| Service | Value | Default | Meaning |
|---|---|---|---|
| plati2c | I2cHidAml | 1 | 1 evaluates supported firmware methods for discovery, device setup and power. 0 uses literal ACPI resources for discovery. |
| plati2c | I2cHidGpio | 1 | 1 uses firmware-described reset and data-ready lines when the GPIO window can be claimed. 0 keeps the firmware's GPIO settings. |
| plati2c | PciReloc | 1 | 1 permits relocation of an owned BAR below 4 GB. 0 leaves the BAR in place. |
| plati2c | BootWaitMs | 0 with the supplied install files | Milliseconds spent running boot-time service passes. |
| plati2c | DebugLevel | 2 | 1 errors, 2 information, 3 debug, 4 trace. |

The shared host settings `NoPollTimer`, `TimerResolution` and `DebugPort`
are described in the [development provider guide](platnt.md#settings).
Each service reads its own Parameters.
The PLATI2C install files set BootWaitMs=0, leaving the common host's
minimum 100 ms pause.

If a GPIO resource is unavailable, the provider leaves the reset line
as set by the firmware. Without a firmware-described window, the driver
claims the fixed Intel sideband aperture before
attempting to unhide P2SB and read its BAR. The NT 3.1 configuration port
path is covered by a host fixture. Unhide is unverified on NT 3.5 through
4.0, where the HAL can refuse writes to a function that reads as absent.
The driver writes the hide bit again after the read and uses GPIO only
if the BAR matches the claim.

See the [host test record](../testing/nt-host-tests.md) for earlier
provider checks. Guest installation and removal checks are pending.
