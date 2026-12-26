# pcirelocnt

The NT side of `win4g`: moves 64-bit memory BARs that the firmware placed
above 4 GB to free space in the 32-bit PCI hole, where a 32-bit NT kernel
without PAE can map them. The hole runs from the top of low DRAM (Intel TOLUD,
AMD TOP_MEM) to FC000000h, less the MMCONFIG window and every 32-bit BAR and
bridge window found. A candidate address is used only if nothing decodes it.
Bridges with no 32-bit window get one. `PciRelocateAll()` does every function
(largest BARs first), shrinks BARs that do not fit through Resizable BAR, and
closes the empty 64-bit prefetchable bridge windows above 4 GB.

Windows NT 3.1 to 4.0, 2000 and XP, 32-bit.

## Files

| File | What it is | From WINUSB 1.4 |
|---|---|---|
| `pcireloc.c` | The relocation | `src/nt/src/pcireloc.c` |

## Building

None on its own. The file is not compiled by itself: WINUSB's `usbcore.c`
`#include`s it after defining the five macros it needs, `RL_CFG32`,
`RL_CFGW32`, `RL_MAP`, `RL_UNMAP` and `RL_LOG`, and calls it from
`UsbPciRelocateAll` and `UsbPciRelocateBar`. WINUSB's NT driver called
`UsbPciRelocateAll` at start and `UsbPciRelocateBar` before mapping an I2C
or Thunderbolt controller. The file says WINAUDIO shares it.

To use it, a driver defines those macros over its own configuration-space
and mapping functions and includes the file.

## Status

The NT host includes this code through `platutil.c`. The optional
[platrel service](../../../docs/using/platrel.md) runs the global move
at boot. Boot-wide relocation is pending guest verification.

## Licence

WINUSB 1.4's code, under GPL version 2 ([LICENSE](../../../LICENSE)) (see
[NOTICE.md](../../../NOTICE.md)).
