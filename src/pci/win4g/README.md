# win4g

`WIN4G.VXD`, a small static VxD for Windows 95, 98 and ME. With "Above 4G
Decoding" on in the BIOS setup, the firmware may put some devices' registers
(64-bit BARs) and bridge windows above 4 GB, where 32-bit Windows cannot reach
them. At every boot, in `Sys_Critical_Init` (before Plug and Play enumerates
the PCI bus and before any device driver loads), WIN4G moves those resources
into free PCI space below 4 GB. Its default PCI class filter includes USB,
audio, disk controllers, class 0805h, Intel LPSS I2C and Thunderbolt.
With `All4G=1` it covers every device. Windows ME has no
CONFIG.SYS driver, so on ME this is the only way to do the move.

The free space is worked out from the chipset (TOLUD to PCIEXBAR on Intel
Core chipsets, TOP_MEM to FEC00000h on AMD), every BAR and bridge window, and
the ACPI MCFG ranges. A large BAR that does not fit is shrunk with Resizable
BAR when `All4G=1` is set.

## Files

| File | What it is | From WINUSB 1.4 |
|---|---|---|
| `win4g.asm` | The VxD's entry, its DDB and `Sys_Critical_Init`, the memory map and SYSTEM.INI reads | `src/vxd/win4g.asm` |
| `w4gplat.c` | The platform services the relocation code calls: debug output, delays, MMIO mapping | `src/vxd/w4gplat.c` |
| `build.cmd` | The build (below) | Written here from `src/build.sh`'s WIN4G.VXD steps |

It links three files of WINUSB's core from `src/common/winusb9x`: `pci.c`
(configuration space, the bus scan and the relocation), `acpi.c` (the MCFG
table) and `winlib.c` (C library, log), with `core.h`, `winapi.h` and
`vxdsvc.inc`.

## Building

Open Watcom 2, NASM and Python 3:

```
set WATCOM=C:\path\to\watcom
set NASM=C:\path\to\nasm
src\pci\win4g\build.cmd
```

The image is written to `out\pci\win4g\WIN4G.VXD`. Without `WATCOM` and
`NASM` set, `build.cmd` looks in `tools\watcom` and `tools\nasm`.

Built here with Open Watcom 2 and NASM, the image is byte for byte WINUSB
1.4's `bin/WIN9X/WIN4G.VXD` (SHA-256
`8d4fb26325fac03ccbb4269713a2f207b42982c25581796f4ea56d9e5f44adfb`). That
image is in `free/pci/win4g/w95-me/`.

## Installing

Copy `WIN4G.VXD` to `WINDOWS\SYSTEM`, add this line to the `[386Enh]` section
of `SYSTEM.INI` and restart:

```
device=win4g.vxd
```

Settings, in a `[WIN4G]` section of `SYSTEM.INI`:

| Key | Value | Effect |
|---|---|---|
| `All4G` | `1` | Move every device and bridge window, not only the classes above |
| `Debug` | `1` | Log to port E9h (the Bochs and QEMU debug console) |
| `Debug` | `COM1` | Log to the first serial port, 115200 baud |

To remove it, delete the `device=win4g.vxd` line and restart.

## Status

Not tested here. WINUSB's own tests of it are not recorded in WINUSB 1.4.

## Licence

WINUSB 1.4's code, under GPL version 2 ([LICENSE](../../../LICENSE)) (see
[NOTICE.md](../../../NOTICE.md)).
