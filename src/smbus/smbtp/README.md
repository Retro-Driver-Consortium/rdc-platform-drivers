# smbtp

Touchpads on the SMBus for DOS, Windows 3.x and Windows 95, 98 and ME: pads on
the SMBus of Intel chipsets (the i801 host) that are PS/2 touchpads too. The
PS/2 driver (`../../input/ps2tp`) finds them and asks this one to take over.

- Synaptics InterTouch (address 2Ch): RMI4 over SMBus, as Linux's
  `rmi_smbus.c`; functions F01, F11 or F12, F30 / F3A; the interrupt status is
  polled.
- ELAN (address 15h), as Linux's `elan_i2c_smbus.c`: absolute mode, reports by
  block read when the pad's Host Notify arrives.

Fingers and buttons go to WINUSB's gesture engine. When the pad stops
answering it goes back to PS/2. WINUSB's switch `/NOSMB` turned it off.

In WINUSB 1.4 this was part of `WINUCORE.BIN` and `WINUSB.VXD`.

## Files

| File | What it is | From WINUSB 1.4 |
|---|---|---|
| `smbtp.c` | The i801 host and the two pad protocols | `src/core/smbtp.c`. The RMI probe diagnostic now omits the version byte because it comes from a responder whose identity has yet to be established. |
| `test/smbtest.c` | RMI4 and ELAN host test on an i801 SMBus model | `src/tests/host/tp/smbtest.c`. The fixture now checks the complete log from the unknown RMI probe. |
| `test/tp.h` | Host test stubs | `src/tests/host/tp/tp.h` |

## Building

None on its own: it includes WINUSB's `usb.h` and calls WINUSB's gesture
engine (`src/core/ptp.c`), neither here. With WINUSB 1.4's `usb.h` on the
include path it compiles to an object with Open Watcom 2.

## Status

The `smbtest` host test passed. It rejects an unknown RMI responder and
compares the full probe log to verify that it omits the version byte.

## Licence

WINUSB 1.4's code, under GPL version 2 ([LICENSE](../../../LICENSE)). The protocols
follow Linux's drivers, as the file says. See [NOTICE.md](../../../NOTICE.md).
