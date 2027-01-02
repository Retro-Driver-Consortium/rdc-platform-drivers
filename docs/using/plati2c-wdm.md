# PLAT DesignWare I2C on Windows 2000 and XP

plati2c drives the DesignWare I2C controllers listed in PLATI2C.INF.
Windows 2000 and XP use the x86 build. Windows XP x64 uses the amd64
build. The controller exposes firmware-described HID-over-I2C devices
as children for winhid's `RDCHIDI.SYS` (rdc-winhid record 0018).

## Install and remove

1. Put the generated PLATI2C.INF and plati2c.sys for the same architecture
   in one folder. See the [build instructions](../../src/host/nt/README.md#wdm-build).
2. In Device Manager, select the ACPI or PCI DesignWare controller.
   Use **Update Driver**, manual driver selection, then **Have Disk**.
   Select **PLAT DesignWare I2C controller**.
3. Restart Windows. Follow winhid's install instructions for the HID
   children.
4. To remove the controller, remove its client drivers first using
   their own uninstall instructions. Uninstall the controller in
   Device Manager. Before restarting, identify the OEM INF copy by
   its original name, PLATI2C, and delete its matching oemN.inf and
   oemN.pnf files. Restart Windows.

The controller maps memory assigned by Plug and Play. PCI devices use the
assigned BAR 0 range, and x86 requires a translated range below 4 GB.
The firmware route must resolve to the started controller. Each usable
target address becomes one PLATI2C\HID child with a local HID& instance
ID. The driver uses firmware resources for discovery and does not probe
unlisted addresses. Only kernel clients can query the bus interface.

## Intel Touch Host Controller

Computers with Intel Lunar Lake and later processors can have a touch
screen and pen behind a Touch Host Controller instead of an I2C controller.
The amd64 build drives it where the firmware runs it in I2C mode (PCI ids
A848, A84A, E348, E34A, E448, E44A, 4D48, 4D4A, D348 and D34A). SPI mode and
older processors are left alone.

This support is experimental. It was tested on an emulated controller only,
never on such a computer. Limits:

- After standby or hibernation the input can stay away until Windows
  restarts, where the device needs the reset that the firmware offers as
  `_RST`. The driver does not run it.
- A device that does not finish its reset is not supported. At the start and
  after standby the driver waits up to 5 seconds for it, four times in about
  40 seconds, and then gives it up until the next wake or restart. Other
  I2C touch devices of the same computer do not respond during these waits,
  and standby can take that much longer.
- Once it has started, the driver stays loaded until Windows restarts. It
  keeps 168 KB for each controller.
- One program at a time can open the device.

## Settings

Set DWORDs under
HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services\plati2c\Parameters
and restart.

| Value | Default | Meaning |
|---|---|---|
| I2cHid | 1 | Set 0 to leave controllers idle. Nonzero enables firmware-described devices. |
| I2cHidAml | 1 | Set 0 to use literal ACPI resources for discovery. |
| I2cHidGpio | 1 | Set 0 to leave GPIO as configured by the firmware. With 1, firmware-described GPIO lines are used if their windows can be claimed. |
| I2cProtocolNodes | 0 | 1 lists an ELAN touch device that is not HID compatible (ACPI ELAN0001) as a device of its own. |
| DebugLevel | 2 | 1 errors, 2 info, 3 debug, 4 trace. |

plati2c claims GPIO windows described by ACPI with IoReportResourceUsage.
It uses this path on systems where the GPIO block has no other owner.
There is no GPIO function driver or separate GPIO D0 gate, and the driver
leaves P2SB hidden. Windows may report a conflict with a PNP0C02 reservation
or another owner. If a claim is refused, plati2c releases any GPIO
windows it acquired while opening that GPIO controller. Reset lines
stay at firmware settings and the controller devnode can still start.
Shutdown releases the remaining claims.

When \Driver\ACPI is present, plati2c leaves controller _PS0 and _PS3
to acpi.sys. On a non-ACPI HAL, only PCI controllers bind and plati2c
runs their companion power methods when available. The WDM drivers
issue no private _INI calls. A kernel client can still request methods
on its own device. The private interpreter
cannot synchronize those methods with acpi.sys, so simultaneous accesses
to shared ACPI operation regions can lose updates.

Windows can defer removal of a running stack until restart. Surprise
removal stops this image and withdraws its children. Retail installation,
hardware matching and sleep checks are pending.
