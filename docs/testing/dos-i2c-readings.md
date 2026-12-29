# DOS and Windows 3.x I2C host readings

What was run for the DOS core without a library module, the sources of the
counter rate and `/NORELOC`. All of it is emulator readings, each a single run
unless said.

- Builds: the core and the pair at commit e4306cf9 ("new"), c45a0bf7's as the
  control ("released").
- Guest: MS-DOS 6.22, the `WIN /3` rows Windows for Workgroups 3.11, on a
  QEMU `pc` machine under TCG, 32 MB, with a modelled DesignWare PCI
  controller at 00:15.0 (a 64-bit BAR), one HID over I2C precision pad and an
  ACPI table that names it. No module is loaded, so no input is read.
- A 4 GB case is made by a test driver loaded before `PLATDRV.SYS` that sets
  the upper half of the controller's BAR to 1.
- A clock case is made by a core built to take no sample from channel 2
  ("no channel 2"), also none from the real-time clock ("neither"), or by a
  loader built to see the carry set after INT 1Ah ("no BIOS time").

## The pair

| Row | Reading |
|---|---|
| released `PLATDRV.SYS`, released core | loads, the controller opens |
| released `PLATDRV.SYS`, new core | loads, the controller opens |
| new `PLATDRV.SYS`, released core | loads, the controller opens |
| new pair, and under `EMM386` | loads, the controller opens |
| released `PLATDRV.SYS`, new core, no channel 2 | 6 GHz assumed at once (the released loader does not call again), the controller opens |

## The counter rate

| Row | Reading |
|---|---|
| new pair | channel 2, 2.99 to 3.02 GHz |
| no channel 2 | the real-time clock through INT 1Ah, 2.99 GHz, the start about 2 s longer |
| no channel 2, under `EMM386` | the same |
| neither, and no BIOS time | the log says the rate was not measured and 6 GHz is assumed |
| neither, `WIN /3` | `PLAT.386` measures the rate itself, the desktop comes up |

## BARs

| Row | Reading |
|---|---|
| below 4 GB, DOS and `WIN /3` | the BAR stays, `PLAT.386` opens the controller, the desktop comes up |
| above 4 GB, no `/NORELOC` | the start's pass moves the BAR below 4 GB, the controller opens |
| above 4 GB, `/NORELOC` | the log says the controller is left alone |
| above 4 GB, `/NORELOC`, `WIN /3` | DOS and `PLAT.386` both leave the controller alone, BAR unchanged, the desktop comes up |

PCI configuration writes were not traced in these rows.

With the rate assumed, a wait inside one call into the core, where the BIOS
tick stands still, lasts as many times longer as 6 GHz is the counter's rate:
about 6 times on a 1 GHz counter (a 20 ms transfer limit about 120 ms). This
is accepted.

`PLAT.386` differs from c45a0bf7 in two things, both wanted: it links no
library (the clock's arithmetic is in `tscdiv.h`), and it never sizes or moves
a BAR: a controller above 4 GB, or one whose BAR is not where it was, is left
alone with a log line. The DOS core moves a BAR only while it starts. When the
DOS core comes back from Windows it reads the PCI functions again, which
writes the configuration address port (CF8h).

## Host tests

`src/host/9x/test/test.cmd` with `tdiv64.c` (the clock's arithmetic); the
rate's sources (with the INT 1Ah answers as input), port 61h, no access to
the CMOS, the poll each BIOS tick, resume and
BAR move cases of `tdoscf.c`; the above 4 GB, moved BAR and left-alone cases
of `resolvetest.c`; and the library module check of `linkcheck.py`. The cases
for a BAR below 4 GB at the start show that the bus opens with no new log
line, not that every access to the hardware is as before: the function is
now read again before the BAR is used.

Not read in a guest: a processor without a time stamp counter, a moved BAR
after the start, a pad that moves with an assumed rate, a real PC.
