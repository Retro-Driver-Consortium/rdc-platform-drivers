# Vista x64 is not tested with the Touch Host Controller

Open.

`PLATI2C.INF` offers Intel's Touch Host Controller to every 64-bit Windows
it serves, so Windows Vista x64 gets the same `PLATI2C.SYS` as Windows 7
x64. It was read on XP x64, Server 2003 x64 and 7 x64 on an emulated
controller, not on Vista x64. The user documents do not name Vista for it.

To do: install, touch screen, pen, restart and removal on Vista x64 with the
emulated controller. When that passes, name Vista x64 in the README, in
[the user page](../using/plati2c-wdm.md) and in design record 0010.
