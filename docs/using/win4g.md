# win4g

`WIN4G.VXD`, for Windows 95, 98 and ME. With "Above 4G Decoding" on in the
firmware setup, the firmware may put some devices' registers (64-bit BARs)
and bridge windows above 4 GB, where 32-bit Windows cannot reach them. At
every boot, before Plug and Play enumerates the PCI bus and before any device
driver loads, WIN4G moves those resources into free PCI space below 4 GB: for
USB, audio, disk, Intel LPSS I2C and Thunderbolt controllers, or for every
device with `All4G=1`.

## Installing

Copy `free/pci/win4g/w95-me/WIN4G.VXD` to `WINDOWS\SYSTEM`, add this line to
the `[386Enh]` section of `SYSTEM.INI` and restart:

```
device=win4g.vxd
```

The top-level `SHA256.TXT` lists the file's hash.

## Settings

In a `[WIN4G]` section of `SYSTEM.INI`:

| Key | Value | Effect |
|---|---|---|
| `All4G` | `1` | Move every device and bridge window, not only the classes above |
| `Debug` | `1` | Log to port E9h (the Bochs and QEMU debug console) |
| `Debug` | `COM1` | Log to the first serial port, 115200 baud |

## Removing

Delete the `device=win4g.vxd` line and restart.

## Limits

Not tested here; WINUSB 1.4 records no test of it ([test
records](../testing/README.md)). On Windows NT the same move is `pcirelocnt`,
built into the NT host (design record 0002).
