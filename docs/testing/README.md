# Test records

Records of test runs: what was run, on what, and what was read. A record
names the commit of the build it read and the versions of what it ran on. A
reading on an emulator is called that.

- [winusb-1.4-evaluation.md](winusb-1.4-evaluation.md): how each driver
  stood when it arrived from WINUSB 1.4: what was built here, and what
  WINUSB 1.4's own records say was tested.
- [9x-guest-readings.md](9x-guest-readings.md): PLATINST, the first start,
  the mouse and PLATUNIN on Windows 98 SE, Me and 95 in an emulated PC.
- [dos-i2c-readings.md](dos-i2c-readings.md): the DOS core and `PLAT.386`
  with a modelled I2C controller: the BAR below and above 4 GB, `/NORELOC`
  and the sources of the counter rate.
- [d4h-answer-readings.md](d4h-answer-readings.md): `PLAT.VXD` and `PLAT.386`
  beside `RDCUDOS.SYS` and WINUSB.SYS, which give the same INT 2Fh D4h answer.
- [9x-module-tests.md](9x-module-tests.md): the 9x host's module tests,
  staged and run; three build with Open Watcom and `i2ctest.c` with gcc
  -m32, all four pass.
- [nt-host-tests.md](nt-host-tests.md): NT host tests and header contract
  for the earlier builds. The input and SD card reader results are history.
- [alps-v2-d800-check.md](alps-v2-d800-check.md): hardware check for the
  ALPS v2 pad on a Dell Latitude D800 or D600.
- [alps-v2-readings.md](alps-v2-readings.md): ALPS v2 emulator readings
  on XP and 98 SE, and 9x install readings.
  The NT PS/2 filter moved to rdc-winhid (record 0018, slice P-NT).
- [setup-s1-design.md](setup-s1-design.md): the shared Setup command parser,
  result fold, plan schema and DOS/9x journal (record 0008, slice S1): byte
  layouts, recovery states and the fixture plan.
- [setup-s2-design.md](setup-s2-design.md): DOS, early Windows and 9x Setup
  (record 0008, slice S2): sub-slices, adapters, boot publication, hive swap,
  startup block and the host gate.
