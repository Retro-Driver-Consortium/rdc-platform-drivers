# AGENTS.md

The maintainers' guide for rdc-platform-drivers. Read it before changing
anything here.

## Purpose

Platform drivers that are not USB: I2C, SMBus, GPIO, PS/2, PCI resources,
sensors and embedded controllers, for DOS, Windows 3.x,
Windows 95, 98 and ME, and Windows NT 3.1 to XP (x64 where a driver says so).
The first drivers are the non-USB parts of WINUSB 1.4; the USB parts are in
the RDC USB repositories (rdc-usb-core, rdc-usb-windows,
rdc-usb-class-drivers, rdc-usb-dos), and nothing here duplicates them.

Scope (maintainers' decision): no disk drivers (IDE, SATA AHCI, NVMe, CD and
DVD, eMMC), no audio drivers (HD Audio, AC'97, Intel SST and SOF, MIDI
synthesizer, Sound Blaster emulation) and no SD card readers. The SD card
readers live in rdc-mmcwin. Do not propose a driver of those kinds here;
`docs/design/0005-reference-inventory.md` says where each lives.

## Layout

| Path | Holds |
|---|---|
| `src/<class>/<driver>/` | One driver: its source, build script, `README.md` (what it is, its files and where each came from, build, status, licence), tests under `test/` |
| `src/common/` | Files several drivers share |
| `include/` | Public platform types and bus bindings for external clients |
| `src/host/` | The host drivers that carry modules which were built into WINUSB's driver |
| `free/<family>/<driver>/` | Released images, byte for byte as `SHA256.TXT` lists them. Families are `dos/`, `win1-3/`, `95-98-me/`, `nt3-4/`, `nt-x86/`, `nt-x64/`. Each family uses the applicable driver folders `ps2/`, `smbus/`, `i2c/`, `i2c-hid/`, `pci-reloc/`, with `pci-4g/` in place of `pci-reloc/` on `dos/`, `win1-3/` and `95-98-me/`. |
| `free/` | Release root files `readme.txt`, `SHA256.TXT`, `LICENSE` and `LICENSE-docs.md`, following rdc-usb-windows. |
| `docs/` | The documentation, indexed by `docs/README.md`: `using/` (user pages per driver: install, settings, limits), `design/` (design records, numbered from 0001), `testing/` (test records), `issues/`, `roadmap.md`, `build-and-test.md`, `legal-provenance.md` |
| `tools/`, `out/` | Toolchains per host and build output; ignored by git |

## How work is done

- **Design first.** A new driver, a host, or a change to what a module
  expects from its host starts as a design record in `docs/design/`
  (`NNNN-name.md`), listed in `docs/design/README.md`. It is reviewed,
  and agreed, before code is written.
- **Small commits** on a branch (`wt/<name>`), never on `main`. A maintainer
  merges.
- **Arrived code stays as it arrived.** A file copied from another project is
  copied byte for byte (line endings aside); a change to it is a commit of its
  own that says why. Its own notices stay.
- **Builds** use the kits named in each driver's `build.cmd` (Open Watcom 2
  and NASM for the 9x line; MSVC 6.0 with the NT 4.0 DDK, and the 2000, XP
  and x64 kits, for the NT line). A built image that is released goes under
  `free/` with its line in `SHA256.TXT`.
- **Tests:** host tests where the toolchain allows; guest runs are recorded
  with the guest, the date and the result in the driver's `README.md` and
  in `docs/testing/`.
- **Documents follow the code:** a setting a driver reads is documented in
  `docs/using/`; a task done is ticked in `docs/roadmap.md`.

## Rules

- Commit messages are plain: no attribution lines (no `Co-Authored-By` or
  similar), no dates, no tool names.
- Do not push, tag, sign or publish; a maintainer does that.
- Text files are ASCII. Line endings: the working tree is CRLF
  (`.gitattributes`); keep new files ASCII and CRLF-clean.
- Licence: GNU GPL version 2 (`LICENSE`). Code taken from elsewhere must be
  compatible with GPL version 2 and keeps its notices; `NOTICE.md` lists
  what came from where.
- Ask before any action that cannot be undone.
