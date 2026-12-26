# Windows 9x host tests

Host runs used `env-p3.cmd` on 2026-12-20.

| Command | Exit code |
|---|---:|
| `src/host/9x/test/test.cmd` | 0 |
| `src/host/9x/build.cmd` | 0 |

PCI owner and legacy startup use bus probes to publish fallback ACK evidence.
The native inventory and suffix catalog return the probed candidate. The
held-address case skips the reserved address, and a stop during the scan
retires the controller before owner publication. Each failing probe can run
up to three times within the same start. The owner and legacy fixtures cover
transient errors that recover inside the scan and persistent errors that
leave incomplete evidence. An unresolved firmware route also leaves the
cache incomplete. Both start paths record the scanned controller and return
success. Native and suffix inventory checks cover incomplete evidence, and
CONFIG_STOP and CONFIG_REMOVE retire the published controller. The 9x
lifecycle fixture injects one failed PCI open during CONFIG_START and one
during APM resume with the same controller and allocation present. In both
cases the start stays pending and the next CONFIG_START opens the controller
and publishes its grant. The failed resume detaches the suspended client in
software, and the retry attaches it again. The client-free build and the
default I2C implementation from 9c85322 passed the same fixture assertions.
The suspend case checks the controller stop callback and its hardware flag.

A queued PS/2 registry restore and a held image reference each veto
Dynamic_Device_Exit (1Ch) while a poll Appy request and its timer are pending.
After both vetoes clear, the retry cancels that work and unloads the image.
The lost-timer case injects a timeout during Appy and fires the recovered
timer to run a second poll. System_VM_Terminate (04h) closes live polling,
and the queued callback drains without polling. Later Kernel32_Shutdown and
System_Exit leave polling closed.

PLAT.VXD reports file version 0.3.2.0. The linked service 0 returns version
0122h and capability word 80000062h. The image check and candidate manifest
resolve both service targets from the exported WINCORE_DDB through the LE
fixups. The image check verifies the PLAT device ID, two distinct targets in
the code object and the service 1 wrapper, including its call to
_vxd_get_bus_interface at the address in vxd9x.map. Its mutations
cover counts of 0, 1 and 3, device ID zero, service 1 redirected to object 1
offset zero, swapped service targets, service 1 calling service 0, and
incorrect or missing service 0 masks. The link map check rejects each
retired input entry point, including decorated spellings. Service 1 and V86
function 20h return the bus interface.

| Image | SHA-256 | Baseline comparison |
|---|---|---|
| `PLATCORE.BIN` | `8f9bc26742ea8b03e56323d3d6d60e0127ad61b07dfff00da36040683b366c31` | Identical |
| `PLATDRV.SYS` | `81d770631758686ca670d6f682f45cfe7b3cc65d8008257cf995123fc6825828` | Identical |
| `PLAT.386` | `b1d4eda07cbfa19450259a192918040e6f18a9e2ff92d34510685abd4daa7f35` | Identical |
| `PLAT.VXD` | `c9f114b5b0cbb7f86c16c94ebf9a0c818e5dc8c2bffcd7f3a7305ac16b7749d5` | Changed |
