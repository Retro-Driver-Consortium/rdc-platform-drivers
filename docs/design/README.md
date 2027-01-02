# Design records

One numbered record per design, written and agreed before its code
(`AGENTS.md`, "How work is done"). A record is named `NNNN-short-name.md`,
numbered in the order the records are opened; a number is never reused. Its
status line says whether it is proposed, agreed, or replaced (and by which
record); a record changes nothing until it is agreed.

| Record | What it decides | Status |
|---|---|---|
| [0001](0001-9x-host.md) | The DOS, Windows 1.x to 3.x and 95/98/ME host: what the 9x-line modules expect of WINUSB's core, the host's structure, its images, install and tests | Agreed |
| [0002](0002-nt-host.md) | The NT host interfaces, Plug and Play, builds and tests. The development `platnt.sys` image provides I2C on NT 3.1 to 4.0. The WDM I2C host is `plati2c.sys`. NT input images moved to rdc-winhid under record 0018. | Agreed |
| [0003](0003-card-readers-9x.md) | The PCI card readers (`sdhcint`, `rtsxpcint`, `storage/sdcard`) on the DOS and 9x line, on record 0001's host | Replaced: SD card readers live in rdc-mmcwin (history) |
| [0004](0004-split-by-function.md) | One driver per function on both lines: the I2C controller with its clients on it, HID over I2C, PS/2, SMBus touch pads, each installed and removed on its own; a small core only where hardware is shared. NT input images: moved to rdc-winhid, record 0018. | Agreed |
| [0005](0005-reference-inventory.md) | What has and has not been carried over from the reference sources, and where each component lives. NT input images: moved to rdc-winhid, record 0018. | Proposed |
| [0006](0006-input-split-prerequisites.md) | What this repository provides so that the input drivers can live in rdc-winhid: the 9x and DOS bus interface, the platform VxD's service table and marker, the DOS `.MOD` loader and event ring, the package header, the 98 and Me devnode service, the interim delivery | Proposed |
| [0007](0007-common-core.md) | One OS-independent common core per subject (ACPI tables and AML, I2C controller and GPIO, SMBus host controller, PCI resources and relocation) under `src/core`, with thin layers in `src/dos`, `src/vxd` and `src/nt`: the layout, the platform interface, the difference ledger of each subject, compatibility traces, isolated live deltas, production ABI and resource budget checks, and the order of work. NT input images: moved to rdc-winhid, record 0018. | Proposed |
| [0008](0008-platform-setup.md) | Platform Setup, Step A payloads and requirements for safe recovery. NT input images: moved to rdc-winhid, record 0018. | Proposed |
| [0009](0009-public-bindings.md) | Step 1b public I2C and SMBus bindings, native ABI compatibility, and the winhid pin. NT input images: moved to rdc-winhid, record 0018. | Proposed |
| [0010](0010-thc-i2c.md) | HID over I2C devices behind Intel's Touch Host Controller (Lunar Lake and later) for `plati2c.sys` on x64 Windows up to 7: ids, firmware data, transfers, and the limits of what a model can show | Proposed |
| [0011](0011-9x-acpi-mode.md) | Intel I2C controllers that only ACPI describes, with an address `_CRS` fills in at run time, for `PLAT.VXD` on 98 and ME: ids, order of checks and writes, and what stays out | Proposed |
