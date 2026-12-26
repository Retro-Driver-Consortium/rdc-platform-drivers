# Windows Me shutdown hangs after the uninstall and the restore is lost

This issue is open. The shutdown hang looks like the one in
[issue 02](02-98se-shutdown-idle-hang.md), and the lost restore follows from the
hang. It was seen only in a run that carried a test-only devnode, so the
release images are not shown to cause it. A Me run on the release images with
no test devnode (`winhid-s0f-me-1`) decides whether it can happen without it.

## What was seen

In the install and uninstall reading `winhid-s0e-me-4`, a test build of
`PLAT.VXD` created one devnode with no driver (problem 1, not configured),
which makes Windows Me raise the Add New Hardware Wizard. The rig cancelled
the wizard at each start. The uninstall ran in the third boot and exited
with 0. Its listing taken in the same boot, `uninstalled-class-mouse`, shows
the mouse class key restored: `DevLoader` `*vmouse`, `DriverDesc`
`PS/2 Compatible Mouse Port`. The debug output shows
`pnp: PS/2 mouse devnode ...: mouse driver restored`.

The guest then did not power off. At 60 s and at 300 s after the power-off
request the processor was still in ring 0 inside the VMM (CPL 0, not
halted), and the rig ended the guest. The debug output ends at
`vxd: mouse released`, with no `ps2: stop` after it, as in issue 02. At the
next start the class key had its earlier PLAT values again
(`DevLoader` `PLAT.VXD`, `PlatAdoptPending`, `PlatBackup`), so four rows
failed: the class key, the loader, the stock pointer movement and the
cleared bookkeeping.

The writes to the registry were made and read back in the same boot. The
guest was stopped before it finished shutting down, so they did not reach the
disk.

## What is known of the cause

The restore path (`PLATUNIN`, `pnp_ps2_restore`, V86 API functions 3 and 4)
is unchanged between dev and the branch that was tested. The tree walk that
finds the mouse nodes records a failing node and keeps going, so one
unconfigured devnode does not stop the restore, and in this run it did not.

The unconfigured devnode reported problem 26 (`CM_PROB_TOO_EARLY`) once on
the second boot, 8 s after it was created, and problem 1 afterwards. It is a
state every driverless device has.

The cause of the hang is not known. Two earlier Me readings with no test
devnode (`s0c` and `s0d`) shut down normally.

## Next step

Run the Me install and uninstall reading on the release images several times
(`winhid-s0f-me-1` is the first). If it hangs at shutdown with no test devnode,
close this as issue 02. If it hangs only with an unconfigured devnode, capture
the loaded modules at the power-off request, as issue 02 proposes, and read
what the shutdown waits for.

## Later readings

Ten Me readings on the release images with no test devnode (`winhid-s0h-me-1` to
`winhid-s0h-me-10`, one build) passed every row, including the uninstall restore, and
none hung at the power-off after the uninstall. One of them (`winhid-s0h-me-10`) did
not switch off after the final power-off request (fourth boot, ring 0 in the VMM, same
as above); the uninstall had been persisted two boots earlier, so no row was lost. A
98 SE reading on the same build lost its restore in the same way (see
[issue 02](02-98se-shutdown-idle-hang.md)). The hang therefore does not need a
test devnode and is the base Windows hang of issue 02.
