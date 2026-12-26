# 0003: the PCI card readers on DOS, Windows 1.x to 3.x and 95/98/ME

Status: replaced: SD card readers live in rdc-mmcwin. Kept as history; it no
longer governs this repository. It depended on
record 0001 (the 9x-line host).

Citations `file:line`: WINUSB 1.4 snapshot `src` paths (`core/`, `dos/`,
`vxd/`, `pdr/`), and this repository's `src/storage/...` files, which are
WINUSB's `src/nt/src/...` byte for byte.

## 1. What this record decides, and scope

`sdhcint` (`sdhci.c`), `rtsxpcint` (`rtsxpci.c`, `rtsxpreg.h`) and
`storage/sdcard` (`sdcard.c`, `sdcard.h`, `usbblk.h`, `usbscsi.h`) exist only
on WINUSB's NT line. They are written against `winusbnt.sys`: its OS layer
(`Os*`), helpers (`Usb*`), and a block interface where a target answers SCSI
commands (`usbblk.h`). This record brings them to the 9x line through record
0001's host: the same three files, unchanged, compiled into `PLATCORE.BIN`,
`PLAT.386` and `PLAT.VXD`, with a shim that maps what they call onto the
core's services and the core's block layer `core/blk.c`. It decides the
shim (section 3), media change per system (section 4), the request contract
(section 5), tests, order of work and questions.

The WINUSB family did drive SD on the 9x line, in WINDISK, not WINUSB: the
snapshot's `core/core.h:215-239` declares `sdhci_probe`, `sdhci_probe_mmio`,
`sd_slot_info`, `blk.c` has `DK_SD`, `DK_MMC` and a poll hook "for SD slots"
(`core/core.h:180-181`, `199`), `corent.c` probes class 08 05 under
`WIN_DISK` (`core/corent.c:247-275`), and `pnp.c` names a `pnpdisk.c`
(`vxd/pnp.c:1-4`). Those sources (`core/sdhci.c`, `pnpdisk.c`) are not in the
snapshot, so they cannot be carried; the NT files are what this repository
has. Question 1 asks whether WINDISK's are obtainable.

Not in scope: eMMC, UHS, Realtek USB readers (`sdcard.h:73-79`, rdc-usb-class-drivers),
interrupts (both readers are polled on NT too: `sdhci.c:312-316`,
`rtsxpci.c:2006`).

## 2. What the three files call

Read from the files (here: `src/storage/`).

| Group | Calls | Where |
|---|---|---|
| Memory | `OsAlloc`, `OsFree` | `sdcard.c:463,491`; `sdhci.c:293`; `rtsxpci.c:1979,2025` |
| DMA memory | `OsDmaAlloc(len, &phys)`, `OsDmaFree` (32-bit physical) | `rtsxpci.c:2000-2001`, `2023-2024`: a 4 KB command and ADMA table buffer and a 32 KB bounce buffer (`rtsxpci.c:21-23`); `sdhci.c` uses programmed I/O only (`sdhci.c:259-268`) |
| MMIO | `OsMapMmio(bus, phys, len)`, `OsUnmapMmio`; `MmioRd8/16/32`, `MmioWr8/16/32` | `sdhci.c:298`, `77-82`; `rtsxpci.c:1999`, `2022`, `82-83` |
| PCI | `OsPciRead(b,d,f,off,size)`, `OsPciWrite`; `UsbPciExt` (extended space, offsets above 255); `UsbPciRelocateBar` | `sdhci.c:352-361`; `rtsxpci.c:165-172`, `1942-1944`, `1973` |
| Time | `OsTimeMs`, `OsStallUs`, `OsSleepMs` | 20, 18, 18 calls; waits up to 1.5 s (`sdcard.c:182-216`), 2 s (`sdcard.c:289`), 3 s (`sdhci.c:271`) |
| Config | `OsGetConfig("DisableSd")`, `OsGetConfig("SdBrokenCd")` | `sdhci.c:318,351`; `rtsxpci.c:1966` |
| Log, text | `UsbLog(level, fmt, ...)`, `UsbFormat`, `UsbMemSet`, `UsbMemCpy`; `LOG_INFO`, `LOG_ERR` | all three |
| Block | `MscVirtAttach`, `MscVirtDetach`, `MscVirtMediaChange` (and `MscVirtSetKind`, declared, not called); `BlkSense`; `SENSE_*` | `sdcard.c:481,490,529,570`; `usbblk.h:11-37` |
| Types | `UCHAR`, `USHORT`, `ULONG`, `BOOLEAN`, `TRUE`, `FALSE`, `NULL`; `USB_DEV` (opaque, in `sdcard.h`'s USB reader prototypes) | `winusbnt.h` (not here) |
| Entries the host calls | `SdhciProbe(b,d,f,class)`, `RtsxPciProbe(b,d,f,device)`, `SdHostService()` (which calls `RtsxPciService`), `SdHostCount` | `sdcard.h:65-69`; `sdhci.c:349-377`; `rtsxpci.c:1958-2034` |

No `Os` lock, raise or lower, no interrupt and no thread: WINUSB's NT driver
ran all of it on one worker thread (`usbblk.h:26`, "worker context"). Two
facts constrain the shim: `sdhci.c` and `rtsxpci.c` define their own
two-argument `RD32`/`WR32` (`sdhci.c:77-82`, `rtsxpci.c:82-83`), which
collide with `core.h`'s one-argument macros (`core/core.h:55-60`); and the
target is a SCSI command target, not a block device (`usbblk.h:17-21`), while
`blk.c` calls `rw(d, lba, cnt, buf, write)`, `flush`, `ready`
(`core/core.h:150-155`).

## 3. Decision: a shim, the three files unchanged

Adapted copies would be a second, diverging `sdcard.c` (rdc-usb-class-drivers
already carries one adapted for USB, `src/storage/sdcard/README.md`). Every
call in section 2 maps onto a core service, so a shim is feasible, and the
files are compiled as they arrived.

Files, `here:src/host/9x/ntshim/`, written new:

**`winusbnt.h`** (found by `#include "winusbnt.h"` through `-I`; the files'
own folders have none): the NT types (`ULONG` as `unsigned long`, `BOOLEAN`
as `unsigned char`), `TRUE`/`FALSE`/`NULL` under guards, `LOG_*`, the SCSI
sense keys `SENSE_NOT_READY` 02h, `SENSE_MEDIUM_ERROR` 03h,
`SENSE_ILLEGAL_REQUEST` 05h, `SENSE_UNIT_ATTENTION` 06h, `SENSE_DATA_PROTECT`
07h, `typedef struct _USB_DEV USB_DEV;`, inline `MmioRd*`/`MmioWr*` as
volatile accesses, and the prototypes of section 2. It does not include
`core.h`, so the readers' `RD32`/`WR32` stand.

**`ntshim.c`** (includes `core.h` and the shim header, never the readers'
sources):

| NT call | Core service |
|---|---|
| `OsAlloc(n)`, `OsFree(p)` | `kmalloc` (zeroed), `kfree` |
| `OsDmaAlloc(n, &phys)` | `kmalloc_align(n, 4096)`, `*phys = vphys(p)`. The pool is physically contiguous and below 4 GB on both hosts (DOS: one locked XMS block, `core/core.h:110`; VxD: `PageContig` below 4 GB, `vxd/platvxd.c:1588-1597`); 16 MB does not matter (bus masters). The host's pool is sized for 8 readers: 8 x 36 KB plus `blk.c`'s 72 KB bounce |
| `OsDmaFree` | `kfree` |
| `OsMapMmio(bus, phys, len)` | `plat_mmio(phys, len)`; the DOS window reuses mappings (`dos/platdos.c:125-138`) |
| `OsUnmapMmio` | nothing (mappings stay, as for every core driver) |
| `OsPciRead/Write(b,d,f,off,size)` | `pci_rd8/16/32`, `pci_wr8/16/32` |
| `UsbPciExt(b,d,f,off,&v,write)` | offsets below 256: `pci_rd32`/`pci_wr32`; above: the MCFG window found with `acpi_table("MCFG", 0)` and `plat_mmio` per function (the same method as `pci.c`'s static `ecfg`, `common/winusb9x/pci.c:236-254`); FALSE without MCFG |
| `UsbPciRelocateBar(b,d,f,off)` | `pci_fill` then `pci_bar_mem(p, (off-0x10)/4, NULL)`, which moves a 64-bit BAR above 4 GB (`pci.c:772-782`); 0 on failure |
| `OsTimeMs`, `OsStallUs`, `OsSleepMs` | `plat_ms`, `plat_udelay`, `mdelay` (busy waits; section 5.4) |
| `OsGetConfig(name, def)` | record 0001's option table: `DisableSd` from `/NOSD`, `SdBrokenCd` from `/SDCD:mask` |
| `UsbLog`, `UsbFormat`, `UsbMem*` | `kprintf` when `dbg_level` or level is `LOG_ERR`; `ksnprintf`; `memset`, `memcpy` |
| `BlkSense(s, key, asc, ascq)` | fixed-format sense, 18 bytes, written from SPC |

**`blkvirt.c`**: `MscVirtAttach`, `MscVirtDetach`, `MscVirtMediaChange`,
`MscVirtSetKind`: the SCSI-to-block adapter. A target owns one `struct
blkdev` for its life (`kind = DK_SD`, `removable = 1`,
`maxxfer = MaxXfer / 512`, `model` from the name) and `blkops`. The adapter
stores the target's `Identity` in `key` and the packed PCI bus, device and
function in `key2`. The shim records the PCI address from the probe running
when `MscVirtAttach` is called. `sdhci.c:343` builds `Identity` from vendor,
device and slot, so identical readers share an identity and have distinct
PCI addresses. A target attached outside a probe uses an attach sequence
number in `key2` above the range of packed PCI addresses. PCI address zero
also has a reserved nonzero encoding so an all-zero key pair can mean
unidentified in the DOS slot table.

Its `blkops`:

- `rw`: READ(10)/WRITE(10), or (16) when the LBA or count needs it, with
  `Data = buf` (pool memory, `core/core.h:151`), `Dir` IN or OUT;
- `flush`: SYNCHRONIZE CACHE(10) (answered by `sdcard.c:444`);
- `ready`: TEST UNIT READY.

Capacity comes from READ CAPACITY(10), then (16) when it returns FFFFFFFFh
(`sdcard.c:376-388`); `ssize` is the block length (512 for SD); `wprot`
from MODE SENSE(6)'s WP bit (`sdcard.c:389-394`); model and serial from
INQUIRY.

**Entry glue** in the host's `corent.c` (record 0001's reduction): the PCI scan
calls `SdhciProbe` for class 08 05 with prog-if 0-2 and `RtsxPciProbe` for
vendor 10ECh, unless `/NOSD`; on 95/98/ME the same per devnode from
`core_pnp_start`. `core_poll` calls `SdHostService()` and then
`blkvirt_poll()`; `blk_poll_hook` (`core/core.h:199`, called before DOS media
checks and BPB builds) forces a card status sample before running
`blkvirt_poll()`, so a DOS directory listing sees a card change without
waiting for the timer. Background calls to `SdPoll` sample card detect at
most once per 500 ms.

Build the three files with the host's build options. Resolve build
differences with per-file options where possible. Any source edit belongs
in a separate adaptation commit that states the reason.

## 4. Media change and cached data

The card's state machine stays in `sdcard.c`. `SdPoll` calls
`MscVirtMediaChange` at a switch change before it initialises a card or
powers the slot off. With a software eject latched, the first absent poll
signals ABSENT, one poll before a second consecutive absent poll clears the
latch. Reinsertion while the latch is set signals CHANGED before initialization.
`TryCardInit` treats a no-medium initialization result as ABSENT only for slots
that `MscVirtUsesPlaceholder` identifies as placeholder slots. A successful
initialization signals again when the identity changes. Reset restore reports the result of its own
identity check. The reason (changed, absent, same card) is used by the NT
placeholder (record 0002 section 4.1). Here `MscVirtMediaChange` sets the
pending flag and `blkvirt_poll` acts on it outside `SdPoll` and block
requests. If the first initialization fails, `Usable` answers 2/3A and
the early flag can be consumed while the card is still uninitialized.
A later successful initialization signals again so the adapter registers
the card. The adapter sequence is:

1. If the target's `blkdev` is registered: `present = 0`, `blk_unregister`.
2. TEST UNIT READY, READ CAPACITY. If the card answers: fill size and write
   protect, `present = 1`, `blk_register` (Windows 95/98/ME: after the
   previous card's devnode is gone, step 4 below).
3. A request that finds the card gone clears `Present`, signals ABSENT
   and returns NOT READY 2/3A. The adapter also sets the pending flag on
   NOT READY 3A from a registered target. Step 1 runs at the next
   `blkvirt_poll`. The harness checks that the old registration is gone
   before a new card is inserted.
4. The SDHCI shim leaves the media interrupt bits latched when a command
   clears status. It checks for removal at the boundaries of each SD
   command and at the command-register write after the inhibit wait. If
   removal is latched at the write, the shim suppresses the launch and
   lets the reader unwind through its command-error path. The shim also
   sees removal when the reader acknowledges it during a status sample.
   A latched removal marks the registration pending even
   when the slot is still occupied. Polling removes the old registration
   and rebuilds the SD session and write-protect state before registering
   again. This check uses the card detection signals in slots where
   detection is enabled. A status sample may acknowledge the event but
   leaves commands gated. Only the adapter's reset for that target may
   issue initialization commands after a clean status sample. A successful
   restore opens the gate. A failed restore or another media event during
   restore keeps the target pending and delays the next reset by 500 ms.

Per system, what invalidates cached data:

- **DOS, Windows 1.x/2.x, 3.x real and standard mode** (drive letters of
  `PLATDRV.SYS`, a removable block device, `dos/winstor.asm:280`).
  `blk_unregister` marks each unit of the card `US_CHANGED`, bumps its
  generation and drops `US_PRESENT` (`core/blk.c:768-793`); the next MEDIA
  CHECK answers "changed" (`core/blk.c:1037-1046`), so DOS discards its
  buffers and asks BUILD BPB. Ordinary and write-track requests refuse
  writes to a slot while its change flag is set. BUILD BPB returns the
  boot-sector read error and preserves the change flag if that read fails.
  DOS sector and track requests return not ready while media is pending,
  including reads served from a synthetic volume.
  A new card in the same reader slot can reclaim its saved letters by
  the reader's key pair and partition index. A used flag records which
  DOS slots have saved assignments. An unidentified disk cannot claim a
  slot by key match. A saved match takes priority over assigning a spare
  letter to an unmatched partition in the same scan. An incomplete scan
  also protects saved letters for partitions it may find on the next pass.
  MBR partition indices follow the scan order before filesystem filtering
  (primaries followed by logical partitions). A GPT partition keeps its
  zero-based table slot even if earlier entries are empty or discarded.
  Overlapping MBR primaries and extents beyond the card invalidate the
  table. The extended container must be disjoint from the primaries. Overlap, bounds errors or cycles in EBRs leave only the
  disjoint primaries eligible. GPT supports up to 128 entries, each
  128 through 4096 bytes in multiples of 128. Tables beyond these limits
  yield no volumes. A protective MBR entry must have type EEh and start
  at LBA 1, so an EEh byte alone in a FAT boot sector does not select GPT.
  The primary header's AlternateLBA must be the last sector of the device.
  A GPT that names an earlier backup LBA yields no volumes, including
  when it was copied to a larger card. The scanner verifies the primary
  header and entry-array CRCs before publishing any volume. The usable
  range must lie after the primary GPT metadata and before the reserved
  secondary metadata at the end of the card. A recognizable backup header
  must pass its CRC and describe an array outside the usable range. Empty entries and reversed
  extents are ignored. Every other extent participates in overlap checks,
  even if it exceeds the usable range, has a reserved partition type or
  is too large or too far into the card for a DOS unit. Both members of an
  overlapping pair are suppressed. Discarded entries take none of the 24
  output slots. An unreadable GPT sector delays publication until a
  complete scan.
  Reads that fail can leave gaps. Each incomplete scan
  gets up to three retries, at least 500 ms apart for that disk. A rescan
  preserves the units, letters and generations already assigned and adds
  missing partitions. If the mount cannot read a signature
  needed to classify a volume, DOS reads and BUILD BPB report the error.
  The retry can finish that mount in place. Only a successful BUILD BPB
  clears the change flag. Scans wait while a media change is
  pending. Removing the old registration discards its retry state, and
  the replacement card starts with a fresh scan and retry budget.
  Without `/R:n`, the DOS core reserves one slot when it would otherwise
  report zero units. If removable partitions are found at boot, it reserves
  one slot per partition plus a spare, up to the unit and drive-letter
  limits. `/R:n` sets the slot count explicitly, subject to those limits.
  If there are no units (for example, `/R:0` with no fixed units), INIT
  gives DOS an unassigned placeholder so the driver stays resident. Both
  paths supply a valid FAT16 BPB before DOS builds its DPB.
  A card present at boot may also appear as an INT 13h disk. The core
  leaves partitions already mounted by DOS through the BIOS to that BIOS
  disk. A different card inserted later gets a driver letter if a slot is
  available, while the original letter stays with the BIOS disk. Cards
  inserted after boot and cards in readers the BIOS does not expose use the
  driver's slots.
  Empty slots are hidden from DOS through the CDS
  (`MANUAL.md:528-536`). Disk caches that call the device's MEDIA CHECK
  are invalidated the same way.
- **Windows 3.x 386 enhanced mode.** SD letters are not yet implemented
  (roadmap 3.4). If DOS block units are present, PLATDRV refuses enhanced-mode
  startup at INT 2Fh/1605h before shutting down the DOS core. PLAT.386 also
  refuses to adopt the units. A future handover must flush dirty SMARTDRV
  sectors via INT 21h/4A10h or refuse startup while that cache cannot be
  flushed. The current refusal leaves the DOS core serving its units.
- **Windows 95, 98, ME.** Roadmap 3.4 restores SDHCI and Realtek PCI binding
  in the INF when the Windows reader path is ready. The planned path gives
  each inserted card one child devnode under the
  reader's devnode, as WINUSB made one per USB disk (`MANUAL.md:325-335`):
  id `PLATDRV\SDCARD\<reader key><slot>`, `DevLoader=*IOS`,
  `PortDriver=PLAT.PDR` (`PLATDSK.INF`, after `WINUSBD.INF`). The package
  part of `pnp.c` (written new, `pnpsd.c`, on the pattern of `pnpusb.c`'s
  `pkg_sync`) creates it when a card registers and leaves it out of the next
  sync when the card goes, so `pnp.c` removes it at appy time
  (`vxd/pnp.c:433-495`). Removal makes the I/O Supervisor unconfigure the
  DCB and VFAT drop the volume and its VCACHE blocks. The roadmap 3.4 gate
  requires IOS media checks to distinguish ready, changed and absent
  media. `IOR_MEDIA_CHECK` and `IOR_MEDIA_CHECK_RESET` report
  `IORS_UNCERTAIN_MEDIA` while a card is present with `media_pending`, and
  `IORS_NO_MEDIA` once it is absent. Reads and writes propagate
  `IORS_NO_DEVICE` for a missing or pending card, including a removal
  detected during the request. Registration of a new card waits for the old
  devnode's `CONFIG_REMOVE` has come, so a PDR handle (the `blkdev` address,
  `vxd/pnpblk.c:30-37`) never names two cards. The DCB is marked removable.
  At 1605h under DOS 7 the DOS driver hides its letters
  (`dos/winstor.asm:1136-1141`), so DOS-mode letters and IOS drives never
  coexist.

## 5. Request contract

**5.1 Completion.** Synchronous. `blk.c` calls `rw` and gets the result on
return (`core/blk.c:43-57`); the adapter calls the target's `Command` and
returns. There is no queue in the 9x core, so nothing is pending across a
poll and "detach while queued" cannot happen; a request either ran before a
change or sees its result.

**5.2 Errors.** From `Command`'s result and sense to `blk.c`'s codes
(`core/blk.c:862-867`): `BLK_OK` with `Done` equal to the length: 0.
`BLK_FAILED` with sense 02h (not ready, 3Ah no medium, 04h/02h resetting):
-2, which DOS reports as "not ready" and the PDR as no device. 07h/27h: -3,
"write protect". 05h/21h (LBA out of range): -1. 03h medium error, `BLK_ERROR`
or a short `Done`: a read or write fault. The core retries ordinary I/O
faults twice. A medium error from a transfer uses a terminal fault result
because the card layer already made up to three attempts. The core maps
it to a read or write fault without retrying (question 3). `BLK_NODEV`
(reader gone, `sdcard.c:432`): -2 and the target is marked gone.

On DOS, MEDIA CHECK (01h) returns FFh for a changed slot. BUILD BPB
(02h) returns the new BPB and clears the change flag after a successful
read. The next MEDIA CHECK returns 01h if the card is still present and
unchanged. In the DOS 6.22 blank-card diagnostic, supplying a valid INIT
BPB with `/R:1` let DOS complete file I/O and a card swap with the same
FFh response.

**5.3 Reader removal.** `core_pnp_stop` calls both reader shim removal
hooks for the PCI function. The shim blocks subsequent host MMIO and
unregisters the block targets. Current Windows builds link empty hooks while
reader binding is disabled. Roadmap 3.4 must register reader devnodes without
`DISABLEABLE` or `REMOVABLE` and reject `CONFIG_TEST CAN_STOP/CAN_REMOVE`
until IOS child teardown and request quiescing support a safe live removal.
The current generic callback registers the I2C functions and accepts those
tests for them.

DOS shutdown flushes the block units, ejects ready cards and unregisters
targets. A vanished reader is also retired from idle polling. `core_resume`
schedules revalidation. `blkvirt_poll` resamples presence and write protect
and rebuilds the SD session even if the slot stayed occupied. A failed
restore leaves the unit unavailable and is retried after 500 ms.

**5.4 Context, exclusion and timing.** The NT files assume one worker. The
host gives them one exclusion: in DOS every core call runs inside `callcore`
with interrupts off and re-entry refused (`dos/winstor.asm:554-`); in the VxD
the PDR services run in the critical section. On 9x the global timeout
schedules a system-VM priority event outside the critical section, and
the priority event queues the callable ring-0 Appy callback for the poll.
Roadmap 3.4 covers exclusion with the IOS reader lifecycle when that path
is enabled. `plat_ms` uses the TSC when available and the VMM clock on
older processors. The cost: card initialisation can busy-wait up to
about 3 s (`sdcard.c:152-216`), in DOS with interrupts off, so the BIOS
clock loses those ticks and keys typed meanwhile can be lost. It happens only
when a card is inserted or a request finds an uninitialised card
(`sdcard.c:329-346`). Question 4.

**5.5 Sizes.** `MaxXfer` is 64 KB for SDHCI and 32 KB for Realtek
(`sdhci.c:343-344`, `rtsxpci.c:2018-2019`); `blk.c` splits to `maxxfer` and
bounces through its 64 KB buffer (`core/core.h:200`).

## 6. Tests

- **Header contract.** `test/ntcontract.c` includes the shim `winusbnt.h`,
  `sdcard.h`, `usbblk.h` and `usbscsi.h` and assigns each `Os*`, `Usb*`,
  `MscVirt*` function to a pointer of the NT prototype. The build treats
  warnings as errors.
  The three files and the shim are linked into `PLATCORE.BIN` with no
  undefined symbol (record 0001's link check).
- **Adapter on the host machine.** `test/tblkvirt.c` links `blkvirt.c`,
  `ntshim.c`, `blk.c` and `sdcard.c` with a model of `SD_HOST_OPS` (a RAM
  card with a detect switch and write protect): insert, read, write,
  remove during a request, insert a different card, write protect, a reader
  gone. It checks the unit states (`US_CHANGED`, generation, letter kept),
  MEDIA CHECK answers, the refused write after a change, the error codes of
  section 5.2, and that no `rw` reaches the target between removal and the
  next registration.
- **Register models.** `sdhci.c` against a small SDHCI register model
  (present state, command complete, buffer ready) in the same harness;
  `rtsxpci.c` is left to guest runs.
- **Guest runs** (later) use an emulated PCI SDHCI reader and an SD card
  image. Cover directory listing, file copy and a card swap in DOS 6.22.
  Cover browsing and card swaps in WfW 3.11 enhanced mode, Windows 98 SE
  and Windows ME. Test Realtek readers on hardware.

## 7. Order of work

1. Record 0001's host builds without readers.
2. `ntshim/winusbnt.h` and `ntshim.c`; compile the three files unchanged;
   header contract.
3. `blkvirt.c` and its host test with the RAM card model.
4. Probe and poll glue in `corent.c`; `blk_poll_hook`; DOS letters.
   In steps 2-4 the DOS core services slot retries after processing card
   changes in both the background poll and the DOS media-check/BPB hook.
   The Windows images build with reader stubs until step 5.
5. `PLAT.386` path; then `pnpsd.c`, `PLATDSK.INF`, `PLAT.PDR` on 95/98/ME.
6. The poll event exclusion change in `platvxd.c`.
7. Guest runs; README of `sdhcint`, `rtsxpcint`, `storage/sdcard`: the 9x
   line added to their systems.

## 8. Questions, with proposed answers

1. **WINDISK's 9x SD driver.** `core/sdhci.c` and `vxd/pnpdisk.c` are named
   by the snapshot but not in it. Proposed: ask WINUSB's author; if they come,
   compare them with this shim before step 3 (DMA, ACPI-only SD hosts through
   `sdhci_probe_mmio`, which the NT files lack).
2. **Reader stop and remove on 95/98/ME.** Proposed: not stoppable at run
   time in phase 1; a later adaptation adds `SdhciRemove` and
   `RtsxPciRemove`, shared with the NT host (record 0002).
3. **Retries.** Decided: use the card layer's transfer retries and report
   an exhausted medium error as a read or write fault.
4. **Long busy waits in DOS.** Proposed: accept them for card insertion, and
   have `PLATDRV.SYS` advance the BIOS tick count by the TSC time a core call
   took when it exceeds 55 ms; card initialisation from a DOS request is not
   deferred.
5. **ACPI-only SD hosts** (Bay Trail and later SoCs show SD only in ACPI).
   Proposed: out of phase 1; WINDISK's `sdhci_probe_acpi` path (question 1)
   is the model.
