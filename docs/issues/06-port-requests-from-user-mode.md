# NT keyboard and pointer ports took class connections from user mode

The NT input code described here moved to rdc-winhid (record 0018, slice P-NT).

This issue is fixed. It affected every NT image with keyboard or pointer
ports (`platnt`, `platps2`, `platsmb` and `plathidi` on NT 3.1 to 4.0, and
the WDM ports of `platsmb` and `plathidi` on Windows 2000, XP and XP x64) and
the WDM PS/2 mouse filter of `platps2`. `plati2c` has no ports. It was found in
rdc-winhid, which shares this host code.

## What was seen

Both hosts route `IRP_MJ_DEVICE_CONTROL` and `IRP_MJ_INTERNAL_DEVICE_CONTROL`
to the same dispatch routine (`ntmain.c` and `wdm/wdmmain.c`), which hands
every request on a keyboard or pointer port to `NtInputIoctl` in
`ntinput.c`. `NtInputIoctl` looked at neither the major function nor the
requestor mode. An ordinary user-mode `DeviceIoControl` on a port device,
with the number of `IOCTL_INTERNAL_KEYBOARD_CONNECT` or
`IOCTL_INTERNAL_MOUSE_CONNECT` (`METHOD_NEITHER`), therefore reached
`Connect`, which read the caller's `CONNECT_DATA` and stored its class
device and service callback. The port calls that callback in kernel mode for
each key or pointer event, so the request let a user-mode caller run code of
its choice in kernel mode. The same path reached disconnect, enable and
disable, and the buffered queries and settings. The NT 3.1 to 4.0 port
devices are named (`\Device\KeyboardPortN`, `\Device\PointerPortN`) and
opened without a security check.

The WDM PS/2 mouse filter (`wdm/wdmps2.c`) kept pointers only from internal
device control, but did not check the requestor mode for its connect, i8042
ISR hook and start information requests, each of which stores a pointer the
filter later calls or uses. It also passed every request it did not keep,
these numbers on `IRP_MJ_DEVICE_CONTROL` among them, down to `i8042prt`
unchanged.

## The fix

- `ntinput.c` serves port requests only on `IRP_MJ_INTERNAL_DEVICE_CONTROL`.
  Connect, disconnect, enable and disable are served only from kernel mode.
  The buffered queries and settings (attributes, typematic, indicators) stay
  served on internal device control from either mode, because `kbdclass` and
  `mouclass` pass them down on behalf of their own callers, user mode among
  them. Any request on `IRP_MJ_DEVICE_CONTROL` is refused, with
  `STATUS_ACCESS_DENIED` from user mode and `STATUS_INVALID_DEVICE_REQUEST`
  from kernel mode; a kernel-only request from user mode is refused with
  `STATUS_ACCESS_DENIED`. One check covers the NT 3.1 to 4.0 host and the
  WDM host, since both call `NtInputIoctl`.
- `wdm/wdmps2.c` completes every `METHOD_NEITHER` request (connect,
  disconnect, enable, disable, the ISR hook, start information and the other
  i8042 requests) itself unless it is internal device control from kernel
  mode: `STATUS_ACCESS_DENIED` from user mode, `STATUS_INVALID_DEVICE_REQUEST`
  from kernel mode. It stores nothing and passes nothing down for them. The
  buffered attribute query `mouclass` passes down for its callers still goes
  down.
- The control devices were already restricted: `ntmain.c` and `padif.c` and
  `i2cif.c` serve the pad and I2C queries only on internal device control
  from kernel mode.

`src/input/ps2nt/wdmps2.c` is the WINUSB 1.4 file kept as it arrived; it is
not built here and is unchanged.

## Tests

`tinputops` (NT 3.1 to 4.0 ports, the host's keyboard and pointer port
state) and `tinputops_wdm` (WDM ports, each a port device with its own state
set up by `NtInputInitPort`) run, on the keyboard port and on the pointer
port, all requests through `NtInputIoctl`. The three refused ways are a
user-mode `IRP_MJ_DEVICE_CONTROL` (access denied), a kernel-mode
`IRP_MJ_DEVICE_CONTROL` (invalid request) and a user-mode internal request
(access denied).

1. Unconnected port: connect and enable, each sent the three refused ways.
   Each is refused; the callback, class device, owner and enable count stay
   empty.
2. A kernel-mode internal connect stores the callback and class device and
   leaves the enable count at zero; on WDM it is kept on the port device's
   own state, not the host's. A kernel-mode internal enable makes the count
   one.
3. Connected port: disable, disconnect and a second connect (with empty
   connect data), each sent the three refused ways. Each is refused; the
   callback, class device and enable count of one are kept.
4. A kernel-mode internal disable brings the count back to zero. A
   kernel-mode internal disconnect clears the connection on WDM; on NT 3.1 to
   4.0, where the port has no disconnect, it returns not implemented and
   keeps the connection.
5. User-mode internal requests for the LED setting and query, the typematic
   setting and query, the indicator translation, and the keyboard and mouse
   attributes are served. The attribute query and the LED setting on
   `IRP_MJ_DEVICE_CONTROL` are refused.

`twdm` sends the filter's connect, disconnect, enable, disable, ISR hook and
start information, and a `METHOD_NEITHER` request no table names, the three
refused ways and checks that each is refused and completed once by the
filter, that nothing reaches the lower driver, and that the filter stores nothing
and rewrites neither the connect data nor the hook. A user-mode attribute
query still goes down, and kernel-mode internal disconnect, enable and
disable go down to `i8042prt` without the filter completing them. The existing kernel-mode connect, hook and
start information cases then run.

The results and mutations are in the
[NT host test record](../testing/nt-host-tests.md#port-requests-from-user-mode).

Guest readings are open: on an NT 4.0 and an XP guest, a user-mode program
that opens a port device and sends the connect number should get
`STATUS_ACCESS_DENIED`, while typing, pointing and the keyboard LEDs keep
working; and a user-mode program that sets the LEDs and the typematic rate
through the keyboard class device should still succeed, which shows that
`kbdclass` passes these down as internal device control.
