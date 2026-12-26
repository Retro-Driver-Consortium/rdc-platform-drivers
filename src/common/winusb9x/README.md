# common/winusb9x

Files of WINUSB 1.4's 32-bit core (the DOS, Windows 3.x and Windows 95, 98
and ME line) that the drivers here use. They are copied as WINUSB 1.4 has
them. They are not a library of their own: WINUSB built them into each of its
drivers.

| File | What it is | Used by | From WINUSB 1.4 |
|---|---|---|---|
| `core.h` | Types, port I/O and CPU helpers, the `plat_*` services each host provides, PCI and pool declarations | all | `src/core/core.h` |
| `winapi.h` | WINUSB's shared structures, included by `core.h` | all | `src/inc/winapi.h` |
| `vxdsvc.inc` | VxD service numbers for NASM | `win4g` | `src/inc/vxdsvc.inc` |
| `winlib.c` | A small C library, the formatter and log ring, the DMA pool | `win4g` | `src/core/winlib.c` |
| `pci.c` | PCI configuration mechanism #1, the bus scan, BAR helpers and the relocation of resources above 4 GB | `win4g` | `src/core/pci.c` |
| `acpi.c`, `acpi.h` | The ACPI tables: I2C devices (`I2cSerialBus`, `_DSM`, `GpioInt`) without an AML interpreter, and MCFG | `win4g`, `i2chid` | `src/core/acpi.c`, `acpi.h` |
| `../acpiident/acpi_pnp0c50.inc`, `../acpiident/acpi_pkglen.inc`, `../acpiident/acpi_name_id.inc`, `../acpiident/acpi_aml_const.inc`, `../acpiident/acpi_aml_arg.inc`, `../acpiident/acpi_single_return.inc` | AML helpers shared by the flat readers and the identity collector | `win4g`, `i2chid` | Moved from this repository's `acpi.c`, originally `src/core/acpi.c` |
| `ptp.c` | The touchpad gesture engine: precision touchpads over I2C, and the pads whose protocol a driver decodes into contacts (PS/2, SMBus): pointer, two-finger scrolling, taps, clickpad buttons, swipes | `i2chid`, `smbtp`, `ps2tp` | `src/core/ptp.c`; `ptp_relative` and `ptp_physical_buttons` added here (a stick sharing the pad's buttons) |
| `fixvxd.py` | Corrects the LE image wlink writes so that the Windows 3.1 and 95 loaders accept it | `win4g` | `src/buildtools/fixvxd.py` |

`ptp.c` also has WINUSB's USB touchpad entries; rdc-usb-class-drivers carries
an adapted copy for USB touchpads. This copy is WINUSB 1.4's whole file.

The 9x ALPS v2 edge scroll sign was reversed in `src/input/ps2tp/ps2tp.c`
to match `ptp.c`'s two-finger scroll convention. Moving towards the user
now emits a negative wheel delta and scrolls the page down.

`core.h` also declares WINUSB's USB, disk and sound functions. The drivers
here do not call them.
