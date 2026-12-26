# Build and test

## Toolchains

Each line keeps WINUSB 1.4's toolchain (`AGENTS.md`, "How work is done"):

- **DOS, Windows 1.x to 3.x, 95, 98, ME:** Open Watcom 2 and NASM, with
  Python 3 for the build's helper scripts.
- **Windows NT 3.1 to 4.0:** MSVC 6.0 with the NT 4.0 DDK.
- **Windows 2000, XP and XP x64:** the Windows Driver Kit 7.1.

Each `build.cmd` reads the kit's location from an environment variable and,
without it, looks under `tools\` (ignored by git). Output goes to `out\`
(ignored by git).

## win4g

```
set WATCOM=C:\path\to\watcom
set NASM=C:\path\to\nasm
src\pci\win4g\build.cmd
```

It writes `out\pci\win4g\WIN4G.VXD`. Without `WATCOM` and `NASM`,
`build.cmd` looks in `tools\watcom` and `tools\nasm`.

## NT 3.1 to 4.0

    set MSVC6DIR=C:\path\to\msvc600
    set NTDDKDIR=C:\path\to\ntddk
    src\host\nt\build.cmd platnt
    python src\host\nt\test\hosttest.py

Use `build.cmd all` for `platnt`, `plati2c` and `platrel` or `nt4` as an alias for
`platnt`. Each image has its own object directory, link map and import
check. The current image and output paths are described in the
[NT host README](../src/host/nt/README.md#building).

## Windows 2000, XP and XP x64

    python src/host/nt/build_wdm.py plati2c both

See the [NT host README](../src/host/nt/README.md#wdm-build) for kit
and output paths. NT input builds are in rdc-winhid (record 0018,
slice P-NT).

## The other drivers

The DOS and 9x drivers are modules built by the host of design record
0001. Each driver's README names the host services it uses. See the
[9x host README](../src/host/9x/README.md) for build instructions.

## Released images

Put each released image in `free/<family>/<driver>/` and list its
byte-for-byte SHA-256 in the release root's `SHA256.TXT`. The family
folders are `dos/`, `win1-3/`, `95-98-me/`, `nt3-4/`, `nt-x86/` and
`nt-x64/`. Include only the applicable lowercase driver folders
`ps2/`, `smbus/`, `i2c/`, `i2c-hid/` and `pci-reloc/`. Use
`pci-4g/` for the 4 GB move on `dos/`, `win1-3/` and `95-98-me/`.
The NT packages are provider-only. Use `i2c/` for `plati2c` and
`pci-reloc/` for legacy `platrel`. The `platnt` development provider
stays outside the packages.
The release root also contains `readme.txt`, `LICENSE` and
`LICENSE-docs.md`, following rdc-usb-windows.

## Tests

Host tests run on the build machine where the toolchain allows; guest runs
are recorded with the guest and the result in the driver's `README.md` and in
[testing/](testing/README.md). Each design record's "Tests" section names the
tests its host or driver must pass.

The NT host suite runs the I2C result mapping matrix. The public header
checks also compile the shared mapping helper with the flat, legacy NT
and WDM kits. Run those checks from the repository root.

    python -B include/test/check.py

Set `I2C_BASELINE` to the path of an unpacked, untouched tree from before
the public I2C header changes to compare native `i2cif.obj` symbols and
call through a baseline table on legacy NT, WDM x86 and WDM amd64.
With the variable unset, each available comparison counts as a skip.
The command exits 2 when there are skips and no failures.
