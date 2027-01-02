# rdc-platform-drivers

rdc-platform-drivers holds drivers for the parts of a computer's board that other Retro Driver Consortium drivers build on: I2C controllers, GPIO pins and the ACPI tables that say which devices are connected. It is for Windows 95 to 7.

You do not need to download anything here to use a touch pad, touch screen or keyboard on I2C. [rdc-winhid](https://github.com/Retro-Driver-Consortium/rdc-winhid) includes these drivers and its Setup installs them.

## Supported systems

| Driver | Windows |
|---|---|
| `PLAT.VXD` | 95, 98 and Me |
| `PLATI2C.SYS` | NT 3.1, 3.5, 3.51 and 4.0; 2000, XP, Server 2003, Vista and 7, 32-bit and 64-bit |

## Supported hardware

- Intel (LPSS) and AMD DesignWare I2C controllers
- Intel Touch Host Controllers of Lunar Lake and later processors, in I2C mode: touch screens and pens on 64-bit Windows XP, Server 2003 and 7
- The GPIO pins that I2C devices use for their interrupts
- ACPI tables, to find the devices on the I2C bus

The drivers for the devices themselves are in rdc-winhid.

## Not released yet

This source is here for development and is not part of a release:

- I2C for DOS and Windows 1 to 3
- Moving PCI resources from above 4 GB to below it, on Windows 95 to Me and NT 3.1 to 4.0

USB, disk, audio and card reader drivers are not covered here.

## Building

[Build and test](docs/build-and-test.md) says how to build each driver and run its tests.

## Repository layout

| Path | Contents |
|---|---|
| `src/` | The drivers, by kind, with their tests; `src/host/` holds the drivers for each Windows line |
| `include/` | The interfaces that other drivers use |
| `free/` | Built drivers, listed in `SHA256.TXT`. `WIN4G.VXD` there is WINUSB 1.4's built file, not built from this source |
| `docs/` | User guides, design records, test records, issues, provenance |

## Documentation

Start with the [documentation index](docs/README.md). Contributors: read [AGENTS.md](AGENTS.md) first.

## AI usage

This project is developed with substantial help from AI coding agents. Its developers direct the work and approve what goes in.

## Credits

- **Yeo Kheng Meng**, co-developer. [@yeokm1](https://github.com/yeokm1)
- **Atakan Gesmeli**, co-developer. [@ages2001](https://github.com/ages2001)

## Licence

GNU General Public License version 2. [LICENSE](LICENSE). [NOTICE.md](NOTICE.md) lists the files that come from other sources, such as Linux.

These drivers are experimental. They may not work with every device and can make Windows unstable.
