# Using the drivers

Documents for users: installing each driver, its settings and its limits.
Every setting a driver reads is documented here.

- [win4g.md](win4g.md): `WIN4G.VXD`, Windows 95, 98 and ME: moving PCI
  resources the firmware put above 4 GB to below 4 GB at boot.
- [Manual install on Windows NT 3.1 to 4.0](nt3-4-install.md) covers
  installing and removing each function, with REG files on NT 4.0
  and REGINI or Regedt32 on NT 3.x.
- [platnt.md](platnt.md) covers the legacy I2C development provider.
- [I2C on Windows NT 3.1 to 4.0](plat-i2c.md) covers the legacy controller,
  installation and settings.
- [Global PCI BAR relocation on Windows NT](platrel.md) covers the optional `platrel.sys` service.
- [PLATDRV.SYS DOS settings (DRAFT)](platdos.md)
- [Uninstalling PLAT on Windows 95, 98 and ME](plat9x.md)

On Windows 2000, XP and XP x64, use the
[I2C controller guide](plati2c-wdm.md). The NT packages are provider-only.
NT input drivers and their installation instructions moved to rdc-winhid
(record 0018, slice P-NT).

These drivers are experimental. They may not work with every device and can
make Windows unstable.
