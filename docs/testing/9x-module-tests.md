# The 9x host's module tests, first run

The module tests of the 9x line (`i2chid`, `smbtp`, `ps2tp`) were staged as
WINUSB 1.4 laid them out (record 0001, section 9, the layout adapter), built
with Open Watcom's `wcl386 -bt=nt` as 32-bit Windows console programs, and run
on the build machine. The test and module sources are unchanged from WINUSB
1.4: `src/host/9x/test/layout.txt` names each file and its hash, and
`src/host/9x/test/stage.py` checks each hash as it stages. The data files two
of the tests read (`rd.bin`, `rep.bin`, `aml.bin`) are written by
`src/host/9x/test/modtest.py` the way WINUSB's own runner wrote them.

Built from the commit that adds `layout.txt`, `stage.py` and `modtest.py`
(`5ec62d4`), with Open Watcom 2.0.

## What was run

| Test | Checks | Result |
|---|---|---|
| `ps2test.c` | 44 | ok |
| `smbtest.c` | 14 | ok; one warning (no prototype for `smbtp_stop`) |
| `acpitest.c` | 3 | ok |
| `i2ctest.c` | 5 | does not build with Open Watcom (below) |

Three of the four build and pass, 61 checks in all.

## `i2ctest.c` with gcc

`i2ctest.c` fills a local array from a value that is read at run time:

```
u16 v[15] = { 30, 0x100, (u16)rdlen, ... };
```

`rdlen` is the length read from `rd.bin`, so the initialiser is not a constant
expression. Open Watcom rejects it (E1054 "Expression must be constant"), and
its C99 flag does not change that. WINUSB built these tests with gcc, which
allows it. The test is left unchanged, as it arrived; `modtest.py` builds it
with gcc -m32 under WSL, as record 0001, section 9 allows where gcc is
present, with WINUSB's flags (`-w -O1`, its `run.sh`).

## Second run

With `modtest.py` building `i2ctest.c` with gcc -m32 (gcc 15.2), the other
three with Open Watcom 2.0:

| Test | Compiler | Result |
|---|---|---|
| `ps2test.c` | Open Watcom | ok |
| `smbtest.c` | Open Watcom | ok; the same warning |
| `i2ctest.c` | gcc -m32 | ok: pointer 240 0 wheel -4, left 1 right 1, 179 input reads (5 empty), 5967 line reads |
| `acpitest.c` | Open Watcom | ok |

All four build and pass.

## Second merge-gate follow-up

Host validation used Open Watcom 2 and NASM, with gcc -m32
for `i2ctest`. The ABI checks used the public Windows 95, Windows 98
(including the combined kit), and Windows ME DDK headers. The lifecycle
mocks use the CONFIGMG subfunctions and flag bits for each system and put
the buffer pointer before the byte count in each IOS scatter/gather
descriptor.

| Command | Result |
|---|---|
| `build.cmd` | DOS core and driver, PLAT.386, PLAT.VXD and PLAT.PDR built; the link check passed on core.map, vxd.map and vxd9x.map |
| `build-win.cmd` | PLATINST and PLATUNIN built (the mouse drivers and PLATWHL moved to winhid) |
| `test/test.cmd` | At that point: 106 HID/options, 231 block adapter, 11 blank-media and 480 lifecycle checks passed (the block adapter tests were removed with the SD card readers, see the scope note in the README). Now: t_host 101, tvxdlife 470, tcorei2c 18/18 and the snapshot header tests passed |
| `test/run.cmd` | winfix passed all 83 checks |
| `test/modtest.py` | PS/2, SMBus, I2C, ACPI, owner and resolver tests passed |

Mocks cover observing a completed PS/2 restore through function 3 before
consuming it through function 4, the prune-only export and its retry,
failed promotion and rollback, stale temporary files, CONFIG callbacks
during polling validation, and retirement of a vanished PCI devnode.
The block tests cover invalid GPT entries overlapping valid ones,
384-byte entries, the entry-count limit, and withholding drive letters
until a failed array read can be retried. The SMBus tests cover a busy
I2C core, suppression of nested SMBus polls, and stop, retirement and
restart against the modeled PCI host. No guest run was performed.

## Stage 0 round A capability marker

`test/test.cmd` and `build.cmd` run `capcheck.py`. It compares the DOS
loader's version against `WIN_DOS_VERSION` (0123h) in `winapi.h` and
compares the capability constants with their NASM equates in
`platid.inc`. The DOS base word is 8000000Eh with optional 20h and
40h publication bits and bit 4 clear. The VxD and 386 base words
remain 80000012h and 80000013h, respectively, with the same optional
publication bits. The host test mutates the version and capability
values and requires the checker to reject mismatches. The compiled
header contract checks the
four-byte capability field at offset 16, the options at offset 20 and
the 2048-byte control block size.

## Stage 0 round B I2C bus interface

Stage 0 defers removal of `i2c_busy` until the in-tree client moves to the bus interface.

`test/test.cmd` runs `i2cif_test.c` via `modtest.py --owners`. The
host model covers attach replay and reentrant start and stop, callback
unregistration, per-owner stop vetoes, stale handles, suspend and resume,
and forced exit. It also checks transfer admission during callbacks,
the 85 ms drain limit and timeout counter, and deferral when interrupts
are disabled. The inventory cases cover a short caller buffer, an
incomplete or unresolved ACPI scan, and address ACK probing only on a
PCI bus with a complete scan and no ACPI HID device. They also cover
bus contention, skipping attached addresses and keeping handle slots available.

`tvxdlife` exercises CONFIG_TEST vetoes, deferred STOP and REMOVE, and
CONFIG_START retry through the real PnP, I2C and core code with modeled
controller I/O. It checks APM and legacy suspend and resume with a
registered client, including detach when a controller fails to return.
`ownertest` checks that a busy bus leaves the in-tree report due for its next poll.

The host suite and both build scripts passed.

## Stage 0 round C VxD services

The lifecycle test calls the two entries through the assembled PLAT DDB
and checks the version, capabilities and availability of the bus table.
The mock winhid calls PLAT's bus service through the DDB received in
EAX during dynamic initialization, while PLAT's DDB is absent from VMM
lookup and the core is stopped. The test checks register and flag
preservation through both calls. It checks arrival suppression for a
duplicate PLAT id, an absent winhid, a wrong DDB name, missing services,
repeated dynamic initialization, and static initialization. It also
checks the image-reference veto, unload after release, and detach and
client cleanup on forced exit.

The test calls the assembled Control entry with Windows 3.0 and 3.1
mocked and checks carry, the ESI result with an initialized image and
a stopped core, ESI preservation before initialization, and signature
handling. The
Windows 3.0 and 3.1 guest broadcast checks in design record 0006 are
still pending.

## Stage 0 round D1 DOS event ring

The host gate checks pointer and key entries, index wrap, the four-slot
reserve, and resync for every source when space becomes available on an
idle tick. The test reader discards queued entries and its own state on
reset or generation change. It resets both indices, then acknowledges
the request. The test checks that the writer records source levels
without writing to the ring until acknowledgement, and that its resync
includes button releases and reports all keys up. The host gate also
builds the same reader as a 16-bit compact-model DOS executable.
The layout check compares the compiled C sizes and offsets with the
NASM equates and verifies that deliberately changed equates fail.

The DOS `INT 2Fh` functions 08h and 09h return the resident ring and
extension in `ES:DI`. Function 0Ah accepts the extension's table pointer
in `EDX`. The 32-byte extension has signature `RDCP` at offset 0, version
at 4, size at 6, instance at 8, table pointer at 12, and checksum at 16.
The sum of its sixteen little-endian words, including the checksum, is
zero modulo 65536. The loader publishes the signature last. It increments
the resident extension's instance on initialization. Enhanced-mode
startup and exit both clear the table pointer and republish the extension.

The host gate assembles the resident loader to check the extension bytes
and checks the handler instruction sequences against the C model. The
model checks the first instance, a second initialization using the same
storage, wrap, checksums and register results for 08h, 09h and 0Ah.
The core test checks the version, size and capability gate and the ring
reset on resume. The real-mode interrupt and enhanced-mode handover
remain to be verified in DOS and Windows guests.

## Stage 0 round D2 DOS module loader

The host gate links two flat Watcom test modules at fixed addresses and
runs their code through the production loader. It checks import binding,
pointer and key delivery through the real ring writer, and deferred IRQ
checks and polls in load order. Shutdown runs in reverse order and
resume runs forward. The production I2C interface replays an existing
controller after init, with one registration per successful client.
The gate checks validation refusals, failed init, and the shared DOS
`/M:` parser, including an absent list.

`PLATDRV.SYS` uses the XMS core window for module images and staging.
The host test maps the corresponding region in its own process. DOS
guest verification of file loading and the XMS mapping remains pending.

## Stage 0 round E devnode probe

Run `src\host\9x\build-probe.cmd` to build PLAT.VXD with
`PLAT_TEST_DEVNODE_PROBE` in `out\host\9x\probe`, alongside
`DO-NOT-SHIP.txt`. Use this image on Windows 98 SE or Me with no matching
HID over I2C driver installed. Once the core is up and PnP has synced,
the Appy poll creates one `PLATI2C\HID\PROBE00` below the Configuration
Manager root and immediately writes its HardwareID and DeviceDesc. The
Windows 98 DDK's VxD CONFIGMG create flags offer no way to hold installation
until those writes finish. The rig may encounter the New Hardware wizard
on a clean guest. If either write fails, the E9 log reports
`probe: identity write failed` and the probe stops sampling.

If CONFIGMG reports a duplicate devnode, the probe keeps its registry values
and labels its readings `preexisting`. The E9 log records the devnode's
status flags, problem code and device ID immediately, about two seconds
later, and about ten seconds after that. The probe checks the handle's
device ID before each status call and stops with `probe: node gone` if
the ID cannot be verified or the handle goes stale. It skips the NTKERN
lookup because the host has no NTKERN device ID.

The release exclusion check requires both PLAT.VXD and its link map and
scans them for probe strings and symbols in ASCII, UTF-16LE and UTF-16BE.
The host gate builds both images, checks each probe artifact against its
release counterpart, and exercises mixed-case mutations in all three
encodings. Windows 98 SE and Me guest readings are pending.
