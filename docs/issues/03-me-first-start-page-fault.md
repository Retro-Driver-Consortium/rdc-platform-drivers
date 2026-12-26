# Windows Me page fault in a new Win32 thread at start

Windows Me showed the same Win32 bootstrap fault family as rdcuehci.
PLAT now defers static startup on Windows 98 and Me to reduce work during
that window. The underlying cause remains unresolved.

## What was seen

In the emulated PC, Windows Me sometimes stops 16 to 35 s into boot
with a fatal exception 0E at 016F:BFF62170. The fault is in user mode
at the first instruction of a new Win32 thread. Error code 4 means
the page was not present. The user stack was at 0050FFB8, CR2 was
81E43FF4, and EFLAGS was 202. Every address in the ring 0 return chain
on the fault stack is inside VMM.

## Guest readings

The fault address, error code, CR2, and user stack were identical in
two runs. In one, the fault came on the first boot after Setup, before
any PLAT file was installed. The PLAT debug output was empty. In the
other, the debug output shows that PLAT.VXD had started and the fault
came before any PS/2 line. The [earlier guest reading](../testing/9x-guest-readings.md)
records the same fault address in an install with /NOPS2 and no PS/2 start.

Of six Windows Me installs with the current PLAT build, two faulted
(one on the first boot before PLAT was installed and one at the first
PLAT start) and four passed. The PLAT installs were read on 2026-12-15
and 2026-12-16. Three stock Me runs with no PLAT installed went through
four boots each without a fault. The stock runs were read on 2026-12-16.

These runs used different boot sequences, and one of the two faults
counted during the PLAT installs occurred before PLAT was installed.
The counts do not establish a difference in fault rates.

## Third reading, on the release images

`winhid-s0f-me-1` installed PLAT (release `PLAT.VXD` and `PLAT.386`, no test
code) and faulted at the first start with PLAT, about 17 s in:
FATAL-EXCEPTION 0E at 016F:BFF62170. The debug output ends at `PLAT ready`;
the PS/2 line that follows it in good starts was not reached.

The register dump was taken after the fault (the guest was in ring 0 in
VMM code, CS 0028 EIP C0009329, so it is not the faulting instruction), but
its stack holds the exception frame: error code 4, EIP BFF62170, CS 016F,
EFLAGS 202, user ESP 0050FFB8, SS 0177. CR2 is 81E43FF4. These are the same
values as the first reading above (error code 4, stack 0050FFB8, CR2 81E43FF4,
EFLAGS 202), so the two PLAT faults are the same fault.

## The same fault with another driver

`rdcuehci.sys` in rdc-usb-windows shows the same family of faults on Me
(addresses BFF77328, BFF7B018, BFF775DD, BFF6E365 and BFF62170; see its
issue 0021). With no rdc driver bound, 0 faults in 10 runs. With the driver
starting its controller at VMM state 0x40000000, 6 faults in 20 runs. With
the start moved to `SYSSTATE_KERNEL32INITED` (0x50000000), 1 in 20, and the one
fault came while the driver was still waking a worker and a timer every
10 ms. With that threshold and a quiet wait (no work, 1 s timer, until the
state is reached), 0 in 10. The reading there is that an rdc driver that does
hardware work or wakes timers during the Win32 bootstrap makes the fault
likely.

The release PLAT image armed its 16 ms poll timer and started its core
at Device_Init, before the state reached 0x50000000.
The earlier fault before any PLAT file was installed (first reading)
shows the fault can also occur without PLAT, so the cause is not shown.

## Code read

PLAT creates no thread and uses no thread API. At start it uses the
timer and priority-event services and makes one 2 MB fixed contiguous
page allocation below 4 GB. The pool sits near the top of the 256 MB
of guest RAM. These operations might affect timing, but the same
fault occurred before PLAT was installed.

## The fix

On a static boot with VMM later than 4.00 (Windows 98 FE, 98 SE and Me),
Device_Init allocates the control block and parses the SYSTEM.INI options
(up to setup's 1,023-byte limit), preserving early /D and /COM1 diagnostics.
It caches the boot mouse selection for the coexistence check, initializes
Plug and Play, and queues core startup even without a PLAT devnode or
PLATMOU. The application-time batch logs the first state it reads from
VMM and waits at one-second intervals for SYSSTATE_KERNEL32INITED
(0x50000000) before starting or resuming the core and arming the 16 ms
poll. If 120 one-second tries elapse while the state is low or cannot be
queried with IF clear, the Appy batch logs the last result and attempts
startup. A failed timeout or event allocation can be retried on a later
Control or Plug and Play callback. Only a successful Appy event, or the
Kernel32_Initialized state, resets the failure window; timer successes
and lifecycle rearms do not. After 120 seconds of event allocation
failures, a retry in the system VM reports failure for the accepted
devnode starts and tells a waiting PLATMOU to enable BIOS reporting. A
window that runs out before Kernel32_Initialized is restarted by that
state instead of completed, so accepted starts can wait up to another
120 seconds. A later callback can still retry the independent core
startup.

Keyboard and mouse devnodes share the batch and stay stopped until their
starts complete. STOP and PM unregister withdraw their requests while the
independent boot request remains queued. On static 98/Me, PLAT closes
start admission and cancels a cold batch when it receives a shutdown
notification, including System_Exit on systems without a PLAT devnode.
The Appy gate also rejects an observed state at or above
SYSSTATE_KERNEL32TERMINATED (0xA0000000). These checks cover startup
admission. The late-start experiment still encountered the Me shutdown
hang. If core startup fails, the batch logs the failure, clears pending
starts and reports affected devnodes to Configuration Manager.

PLATMOU can ask PM registration for the deferred PS/2 result. It waits
for the batch to finish the takeover attempt before choosing the VxD
path or enabling BIOS reporting. Use the PLATMOU shipped with PLAT.
An older PLATMOU can program the BIOS reporting path before
SYSSTATE_KERNEL32INITED when it registers against a cold core. When
the deferred start or takeover fails, the matching PLATMOU selects
BIOS reporting and later mouse CONFIG_START requests leave it in place.
Windows 95 still starts the
core and the 16 ms poll at Device_Init. Dynamic loading and Windows 3.x
keep their existing start paths.

The late-start experiment passed all rows in 8 of 10 Windows Me runs and
showed the first-start fault in 0 of 10. The other two runs hit the known
Me shutdown hang and an unrelated serial stall with PLAT gone. The release
image showed the first-start fault in 1 of 10 runs.
