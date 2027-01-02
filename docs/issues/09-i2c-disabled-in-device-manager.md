# An I2C controller disabled in Device Manager goes on working on 95 to ME

Open, for the next version. Until then the way to switch I2C support off is
to remove it with Setup.

Seen on Windows ME with ACPI in QEMU, with a controller that only the
firmware's ACPI table describes (`ACPI\80860F41`). In Device Manager,
**Disable in this hardware profile** was ticked for "PLAT Intel LPSS / AMD
I2C Controller" and Windows was restarted. The tick stayed, and the touch
pad went on working (150 reports in 14 seconds, 149 before). Windows ME and
98 SE behave the same when the value is written by a program.

Windows stores the choice as `CSConfigFlags` = 1 under
`HKEY_CURRENT_CONFIG\Enum\ACPI\80860F41\<instance>`. Its configuration
manager goes on reporting problem 9 for the device (it cannot use the
interrupt above 15), not problem 22. `src/host/9x/vxd/pnpboot.c` takes a
controller as disabled only for problem 22, so it never sees the choice.

To do:

- read `CSConfigFlags` of the current hardware profile in `pnpboot.c`, and
  leave the controller alone when bit 0 is set;
- a host test with the value absent, 0 and 1, and with problem 9 and 22;
- two guest rows, ME and 98 SE: disabled by hand, no reports after the
  restart; enabled again, reports come back.

Not read: what Device Manager stores on Windows 95, and a controller found
on the PCI bus.
