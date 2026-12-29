# Who answered INT 2Fh D4h: guest readings

`PLAT.VXD` and `PLAT.386` beside `RDCUDOS.SYS` of rdc-usb-dos, which gives
WINUSB.SYS's answer to INT 2Fh AX D400h (record 0001, section 6). Emulator
readings, each a single run; no real PC.

## Windows 95, 98 SE and ME

- Machine: QEMU `pc` under TCG, a modelled DesignWare PCI controller with a HID
  over I2C touch screen that the ACPI table names, an xHCI controller without a
  device (`RDCUDOS.SYS` stays in memory only where it has a controller).
- rdc-winhid's `RDCHID.VXD` serves the touch screen through `PLAT.VXD`. A
  program in the guest asked INT 2Fh D400h in a DOS session, a tap was played,
  and the window messages and the saved report were read.
- "Released": `PLAT.VXD` of rdc-winhid 0.0.1.0 and `RDCUDOS.SYS` of rdc-usb-dos
  0.1.0.0. "New": this `PLAT.VXD`, put there by rdc-winhid's next Setup run
  over the released version while `RDCUDOS.SYS` was loaded.

| Guest | `CONFIG.SYS` | `PLAT.VXD` | D400h in Windows | Touch screen |
|---|---|---|---|---|
| 98 SE | no line | released | none | served, the tap is a click |
| 98 SE | `RDCUDOS.SYS` | released | 3357h, `RDCUSB` | not served, no click; the log says "WINUSB.SYS is present, pointer, I2C and SMBus stay off" |
| 98 SE | `RDCUDOS.SYS` | new | 3357h, `RDCUSB` | served, a click |
| 98 SE | line removed | new | none | served, a click |
| 95 OSR2 | the same four rows | | the same answers | the same four results |
| ME | the same four rows | | none, ME runs no `CONFIG.SYS` driver | served in all four |
| 98 SE | `WINUSB.SYS` 1.2 | new | 3357h, `WINUSB` | not served, no click |
| 98 SE | `PLATDRV.SYS` | new | none | served, a click |

## Windows 3.0 and 3.1, 386 enhanced mode

MS-DOS 6.22, the DOS pair and `PLAT.386` of this commit, rdc-usb-dos's module
for a HID over I2C pad.

- 3.1 without `RDCUDOS.SYS`: the pad and the keys in Windows, in a DOS session,
  after it and in DOS again; then a restart by INT 19h and all of it once more.
  A repeat on a loaded host lost keys in the second Windows start.
- 3.0 and 3.1 with the released `RDCUDOS.SYS`, which gave the answer: the pad
  moves the pointer in Windows, before and after a DOS session, so
  `_CopyPageTable` answers in 3.0 as `PLAT.386` expects.
- After a restart by INT 19h with the released `RDCUDOS.SYS` DOS stopped while
  it started. It stops there without `PLATDRV.SYS` too.

Not read: a page that is not present in a real start (host tests only), SMBus
(`PLAT.VXD` as released with rdc-winhid has no SMBus client), a real PC.
