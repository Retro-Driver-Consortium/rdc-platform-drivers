# 0006: what this repository provides so that the input drivers can live in rdc-winhid

Status: proposed, with the VxD ids decided (section 8). It is the platform side of rdc-winhid's design record 0001 (Stage 0, section 16 there): the interfaces and markers this repository must have before the input code is removed from its hosts. It amends records 0001, 0002 and 0004 only where it says so.

Citations `file:line` are to this repository at the commit that merged the ALPS v2 branch into `dev` (4dbd3ec). "winhid" is rdc-winhid, "record 0001" there is `docs/design/0001-scope-layout-and-move.md`.

## 1. What this record decides

1. The 9x and DOS bus interface that a HID over I2C client uses (section 2), designed from what `i2c.c` calls today.
2. What the platform VxD (`PLAT.VXD`, `PLAT.386`) exports: a service table, `Init_Order` values, a capability marker with a validity test, and how a client finds a VxD that may load late (section 3).
3. The same marker in the DOS loader's control block and information call, the `.MOD` module loader with its host-service table, and the event ring (section 4).
4. The package header that lets the shared files build a second package (section 5).
5. The direct winhid VxD route for I2C HID (section 6).
6. The interim delivery of 9x I2C pointer events through a winhid VxD service between the two removal steps (section 7).
7. The VxD ids and the reserved message number (section 8).
8. The order of work and the tests (section 9).

## 2. The 9x and DOS bus interface

### 2.1 What `i2c.c` needs today

`i2c.c` is the HID client plus the ACPI discovery, the owner bookkeeping and the legacy address probing. It calls the controller side by direct C calls (`i2cbus.h`) and the host through its services:

| Call | Where | Used for |
|---|---|---|
| `i2c_bus_get(acpipath)`, `i2c_bus_pci(pcidev)` | `i2c.c:233`, `i2c.c:253`, `i2c.c:335`, `i2c.c:344` | find a controller by its ACPI path or its PCI function |
| `i2c_xfer(bus, addr, w, wn, r, rn)` | `i2c.c:62`, `i2c.c:84`, `i2c.c:100`, `i2c.c:163` | every transfer |
| `i2c_bus_owner(bus)`, `i2c_resolve(path, &owner)`, `i2c_bus_mode(owner)` | `i2c.c:274`, `i2c.c:298`, `i2c.c:386`, `i2c.c:400` | which Plug and Play owner a controller belongs to |
| `i2c_bus_off_one(owner, hw)`, `i2c_bus_off(hw)` | `i2c.c:309`, `i2c.c:450` | stop a controller, stop all |
| `gpio_get(ctlpath, pin)`, `gpio_set(ctlpath, pin, val)` | `i2c.c:92` and the reset and power lines in the controller | the interrupt line of a device, its reset and power lines |
| `acpi_hid_i2c(devs, max)`, `acpi_hid_i2c_owner(devs, max)` | `i2c.c:225`, `i2c.c:326` | the HID over I2C devices in the ACPI tables (`struct acpi_hidi2c`, `acpi.h:59-72`) |
| `i2c_busy` | `i2c.c:384-451` | serialisation between the controller start and stop (Plug and Play) and the poll |
| `kmalloc`, `kfree`, `kprintf`, `mdelay`, `plat_ms` | `i2c.c:141-210` | the host's memory, log and time services |
| `cb->opts & OPT_NOI2C` | `i2c.c:223`, `i2c.c:318` | the `/NOI2C` switch |
| `hid_mouse_new`, `hid_mouse_new_checked`, `hid_mouse_input`, `ptp_new`, `ptp_input`, `ptp_is_touchpad` | `i2c.c:175-183` | the report engines (winhid's, not the platform's, after the move) |

The client also calls `ptp_tick` from `i2c_poll` and delivers pointer events through `plat_mouse` and `plat_mouse_abs`. The core's own side: `corent.c:19` and `corent.c:42` start the firmware-owned controllers (`I2C_OWN_NONE`) with a retry, `corent.c:86-87` poll, `corent.c:113` shuts down.

### 2.2 The interface

One table, as record 0004 section 5.2 has it on NT (`I2C_BUS` version 1: `Inventory`, `Open`, `Evaluate`, `Gpio`), in a 9x and DOS form. A size and a version come first; a client refuses a table smaller than it was built for.

| Entry | Does |
|---|---|
| `size`, `version` | the table's own; version 1 |
| `addref`, `release` | the reference count; the controller does not unload while a client holds one: while the count is not zero a dynamic `PLAT.VXD` fails `Sys_Dynamic_Device_Exit` for an explicit VXDLDR unload; if a forced exit comes anyway it first calls `detach` and then drops every registered client, so no callback dangles |
| `inventory(buf, max, owner, *total, *complete)` | the HID over I2C devices the controller found. Each entry carries what `struct acpi_hidi2c` carries: segment, `_HID`, up to four addresses, speed, descriptor register hint, GpioInt controller path, pin and `gflags`, the bus path of the first I2cSerialBus, and `resource[4]` (one bus path per alternative address) with `nresource` and `incomplete`, plus the owner id. `*total` returns the number of entries found, which may exceed `max`; a caller that gets `*total > max` knows its own buffer was too small and calls again with a larger one. That is separate from `complete` (2.2.1), which says whether the controller's own scan was complete |
| `open_bus(path_or_pci)` | a handle for a controller, by ACPI path or PCI function; NULL when it is not started. A handle is valid until the `detach` event for its owner returns; after that every call on it returns not-ready (today `i2c_bus_off_one` frees the controller state) |
| `xfer(handle, addr, w, wn, r, rn)` | one transfer. Admission and the in-flight increment are one atomic step with the owner's state test. A transfer is admitted while the owner is started, during `detach`, and during `suspend`, until that callback returns (the client sends its HID sleep command there, 2.2.1). The owner is closed atomically when `detach` or `suspend` returns: no transfer is admitted after that and none is missed by the drain, which finishes before power is removed. A transfer on a starting, closed, suspended or freed owner returns not-ready at once (this replaces `i2c_busy`) |
| `gpio_get(path, pin)`, `gpio_set(path, pin, val)` | as today |
| `register_client(client)` and `unregister_client(client)` | the client registers `attach(owner)`, `detach(owner, hw)`, `suspend`, `resume` and `shutdown`; the controller calls them as its Plug and Play owners start and stop (what `i2c_start_owner` and `i2c_stop_owner` do now), and `shutdown` before the controllers stop (the order `corent.c:113` has: devices to sleep first). `unregister_client` removes them, so an unloaded dynamic winhid VxD leaves no dangling callback; `release` implies it. The firmware-owned controllers (`I2C_OWN_NONE`) are announced to the client as an `attach` with that owner and are retried by the controller (the `corent.c:19` retry), not by the client |

#### 2.2.1 Registration, teardown and references

Stage 0 defers removal of `i2c_busy` until the in-tree client moves to the bus interface.

- **Registration discovers what is already started.** `register_client` runs under the controller's one start-and-stop lock (the lock replaces `i2c_busy`, `i2c.c:384-451`). Under that lock it calls `attach(owner)` once for every owner that is already started, in start order: the firmware-owned controllers (`I2C_OWN_NONE`), the controllers of a static load, and the devnode owners already started. It returns only after those calls. A start or a detach that arrives meanwhile (from Plug and Play, or from a DOS module loaded late whose loader calls `register_client` after its `init`) waits on the lock, so a client sees exactly one `attach` per owner before any `detach` for it, and never misses an owner or sees one twice.
- **Teardown of an owner, in this order.** (a) The controller marks the owner "stopping" and takes it out of the poll. (b) It calls `detach(owner, hw)`. Transfers on that owner's handles are still allowed during `detach`, because the client sends the HID sleep command there, before the controller turns off (`i2c.c:278-309`). (c) When `detach` returns the owner is "closed": every new `xfer` on its handles returns not-ready, and a client must not start one. (d) The controller waits until the owner's in-flight transfer count is zero (each `xfer` increments it on entry and decrements it on exit; the wait is bounded by the controller's own transfer timeout, and nothing waits inside an interrupt). (e) Only then does it turn the controller off and free its state. Suspend follows the same shape: transfers are admitted until the `suspend` callback returns (the client may send its sleep command there), then the owner is "suspended" (closed) and `resume` reopens it. Power can be removed before a deferred drain finishes. The per-bus revoked flag makes an interrupted transfer return -1 without touching the released mapping. For a PCI owner, `CONFIG_STOP`, `CONFIG_PREREMOVE`, `CONFIG_PREREMOVE2` and `CONFIG_REMOVE` retire the devnode's resources and return success. Synchronous `detach` runs before retirement. If teardown is still queued at retirement, it completes with `hw=0`, and `CONFIG_START` waits for it to finish before starting the controller.
- **References are per owner, and separate from the image's.** A client's `addref(owner)` (taken in `attach`) is a reference on that owner; the VxD image has its own count of clients holding the table. The current VxD answers `CONFIG_TEST` for `CAN_STOP` and `CAN_REMOVE` with success for every devnode (`pnp.c:540-541`). The query only vetoes, and nothing else happens on it: it fails only for a devnode whose owner has client references of a client that registered no `detach`, so an unrelated devnode, and any owner whose clients registered `detach`, is never vetoed. `detach` is called on the actual stop or remove (`CONFIG_STOP`, `CONFIG_REMOVE`), never on the query. The image count (clients that still hold the table) decides only `Sys_Dynamic_Device_Exit` and an explicit VXDLDR unload, as in the `addref` row. There is no global veto of `CONFIG_QUERYREMOVE` or `CONFIG_QUERYSTOP`. At 9x Step A, check independent dynamic unload vetoes before changing report admission or polling and recheck them before image retirement (section 7.1).
- **Completeness, and when legacy probing is allowed.** The inventory call returns a `complete` flag with `*total`. The call is `inventory(buf, max, owner, *total, *complete)`. `complete` is false when the controller's scan reached its limit (`uncertain = nacpi == MAXACPI`, `i2c.c:325-370`, the table walk of `acpi.c:1305-1375`), when an entry is `incomplete`, or when ownership is unresolved: missing resources, conflicting bus paths, or a failed owner resolution (`i2c_resolve`, `i2c.c:274`). A client acts on an uncertain inventory as the current code does: it does not treat a missing device as proof that none exists, and it does not drop devices it already has. Probing of the usual addresses (the next paragraph) is allowed only on a PCI function whose controller reports the ACPI scan complete with no HID over I2C device on that bus, and never when `complete` is false.

Legacy probing (the usual addresses tried on LPSS PCI functions, `i2c.c:255`, `i2c.c:370`) needs the HID descriptor check that `try_device` (`i2c.c:115`) makes, which is client knowledge. So the controller only reports which usual addresses ACK, as inventory entries flagged "probed" with no descriptor hint, and the client validates the 30-byte descriptor itself as today. Probing skips addresses attached to the in-tree client and leaves the inventory incomplete when a transfer finds the bus busy. The AML evaluation of `_STA`, `_CRS`, `_DSM`, `_PS0`, `_PS3` stays inside the controller; the client sees the result (the descriptor register, the resources) in the inventory and requests power only through `open_bus`.

### 2.3 What the host provides to a client

A client built as a winhid VxD gets `kmalloc`, `kfree`, `kprintf`, `mdelay`, `plat_ms` and the options from winhid's own core (record 0001 section 7.4). A client built as a DOS `.MOD` hosted by this repository's core gets them from a host-service table (section 4.2). The `/NOI2C` switch stays this repository's, and when it is set the inventory is empty. `/NOHIDI` is winhid's.

### 2.4 How a client gets it

| System | How |
|---|---|
| 95, 98, ME | A service of `PLAT.VXD` (section 3) returning the table |
| 3.x enhanced | The table of `PLAT.386`, reached through the V86 API in section 3 |
| DOS, 3.x real and standard | Not a far pointer: each DOS loader has its own core and address space. The client is a `.MOD` hosted by this repository's core and calls the table directly (section 4) |

### 2.5 The engine tick

`ptp_tick` leaves `i2c_poll`. The engine is the client's: it takes its own lock and runs from the client's own timer. The controller's poll no longer calls into it.

## 3. The platform VxD

- **Service table.** `PLAT.VXD` (id 6D41h) exports `PLAT_Get_Version` (version and capability flags) and `PLAT_Get_Bus_Interface` (the table of 2.2). The bus table is available once the VxD image has initialized. The bus operations handle controller readiness as described in 2.2. winhid provides the pointer delivery service (section 7).
- **Finding it on 9x, and late arrival.** `PLAT.VXD` is both a static VxD (init order 015000000h, `vxdent.asm:46`) and the DevLoader of the `PLATDEV.INF` devnodes (`inf/PLATDEV.INF:37`), so it can be loaded by the configuration manager after winhid's VxD has initialised. For discovery on 9x, winhid calls `Get_DDB(6D41h)` before using PLAT's services and retries at `Init_Complete` if the DDB is absent. During its first successful `Sys_Dynamic_Device_Init`, PLAT looks up the winhid id with `Get_DDB(6D42h)`. PLAT calls `HID_Plat_Arrived` (service index 0) if the owner has the proposed eight-byte DDB name `'RDCHID  '` and a valid service entry. The call passes PLAT's DDB in EAX and ignores the service's outputs. RDCHID validates the supplied DDB during the call and queues a system-VM lookup. In that lookup it rediscovers PLAT with `Get_DDB(6D41h)` and takes an image reference before retaining the bus table (winhid record 0007 section 6). winhid's own Init_Order puts it after PLAT's on a static load: 015000001h (one above PLAT's).
- **Finding it on Windows 3.x.** All VxDs load statically. During
  `Init_Complete` (`PLAT.386` has init order 0A0000000h) or another
  context safe for nested execution, winhid saves the system VM's
  client state and begins nested V86 execution. It clears client ES:DI
  and executes INT 2Fh with AX=1684h and BX=6D41h. A nonzero ES:DI is
  PLAT.386's V86 API entry. It sets client AX=0020h
  (`PLAT_API_GET_BUS_TABLE`), calls that entry via `Simulate_Far_Call`
  and `Resume_Exec`, and reads the result before ending the nest and
  restoring the client state.
  - Success returns EAX=0, EDX=the linear pointer to the table of
    section 2.2, and ECX=`PLAT_QUERY_SIG` ('RDCP', dword 50434452h).
    The table is available once the image is initialized, including
    while the core is stopped. Failure returns EAX=0000FFFFh and EDX=0.
    Function 20h serves only the system VM. A DOS box VM gets failure
    with ECX preserved because the table is a ring-0 pointer and its
    locking assumes the system VM. Other V86 functions preserve ECX.
  - The consumer checks EAX, the signature and that the header is
    mapped before reading it. It requires size >=
    `sizeof(struct i2c_bus_if)`, version == `I2C_IF_VERSION`, all
    `size` bytes mapped, and every function pointer in the table in a
    mapped range. It acquires `I2C_IF_IMAGE` through
    `addref(I2C_IF_IMAGE, client)` before keeping the pointer.
    No entry means the platform is absent. On 9x consumers use
    `Get_DDB(6D41h)` and `PLAT_Get_Bus_Interface`.
  - The VxD ignores the reserved `System_Control` message
    `RDC_PLAT_QUERY` (70005243h). See the 3.00 and 3.10 readings in
    section 9.
  - The PLATDRV identity fallback (matching the extension's instance
    against an instance from PLAT.386 via 1684h) was replaced by V86
    function 20h, which works without PLATDRV.SYS.
- **The reverse lookup.** At `Sys_Dynamic_Device_Init`, PLAT calls
  `Get_DDB(6D42h)` to notify winhid of its arrival. The pointer delivery
  service has its own lookup, described in section 7.
- **The capability marker, and how a reader knows it is valid.** **DRAFT** `vxd_pmapi` function 0 sets `EAX = WIN_VERSION`, reports whether the core is up in `EBX`, and sets `ECX` to the capability flags. Builds before 0121h preserve the caller's `ECX`. The capability marker first appeared in 0121h. A reader checks `WIN_VERSION` first: below 0121h means an old build, whose input code is present; at 0121h or above `ECX` holds the flags and bit 31 is always set. A reader that finds bit 31 clear treats the build as old. The flags: bit 0, input code present: set while the build owns PS/2, the SMBus or PS/2 touch pad, or delivers pointer input through PLATMOU.DRV; clear from 9x Step A (PLAT.VXD), whose in-tree I2C client delivers through winhid's `HID_Pointer_Deliver` (section 7.1) and is marked by bit 4, bit 1 the bus interface is exported, bit 2 the event ring is present. Bit 4 identifies the in-tree I2C HID client from 0122h (section 4.1).

## 4. The DOS loader

The PLATDRV.SYS INT 74h hook carries an interrupt-sharing header (short
jump at offset 0, previous vector at offset 2, 'KB' at offset 6) so another
driver can walk the IRQ 12 chain in either load order.

### 4.1 The marker and the information call

The multiplex id is found at run time by the signature `'PL'`, `'AT'` (`platid.h:20-21`); the installation check (`AL` 00h) returns the control block in `ES:DI` (`winstor.asm:777-787`). The control block (`struct wincb`, `winapi.h:118`) has its `version` at offset 4 and its `size` at offset 6. **DRAFT** The DOS loader writes its version at offset 4 and its 32-bit capability flags at offset 16, using the four former `reserved16` bytes (offsets 16 to 19). The marker first appeared in 0121h. The DOS ring also first appeared in 0121h and uses that minimum for discovery. The reader checks the version and a size of at least 20 bytes before reading the flags, and requires both VALID and RING to initialize the ring. A 0120h block reads as "input code present". Version 0122h first defines bit 4. The client-free loader and core use 0123h.

**DRAFT** Capability bit 4, `PLAT_CAP_INTREE_I2C` (mask 00000010h), is defined
from version 0122h. It is set exactly when the image runs its own I2C
HID client, including 9x Step A, and clear when that client is removed
from the image. The independent DOS word for the baseline and DOS Step A
is 8000001Fh. The 0123h DOS pair uses 8000000Eh with option bits
20h for the I2C suffix and 40h for ACPI identity. It leaves INPUT and
INTREE_I2C clear. The mailbox and keyboard queue fields are reserved,
the former aux ownership flags read zero, and INT 2Fh AL=03h returns
AX=FFFFh without modifying the control block.
Below 0122h the bit is undefined. A later bus-table version only appends
fields (record 0007 section 7).

With the 0123h DOS pair, PLATMOU.DRV and PLATMO12.DRV receive no pointer
motion. For this pair, the platform Setup slice must replace the
SYSTEM.INI mouse driver line with winhid's RDCMOU.DRV on Windows 3.x.
On Windows 1.x/2.x it must replace the pointer driver linked into
WIN100.BIN/WIN200.BIN with winhid's counterpart. The platform no longer
builds PLATMOU.DRV, PLATMO12.DRV or PLATWHL.EXE (winhid ships them as
RDCMOU.DRV, RDCMO12.DRV and RDCWHL.EXE, winhid record 0018), and PLATINST
installs and links no pointer driver. Setup recognises the old files by the
names and hashes kept in `src/host/9x/setup/retired-files.txt`.

The extension returned by INT 2Fh function AL 09h is 32 bytes, with the
following little-endian fields. The information calls AL 08h and 09h
return AX = 0 and ES:DI pointing to the resident ring and extension,
respectively. AL 0Ah accepts the VxD table's 32-bit linear pointer in
EDX and returns AX = 0. Each call preserves the other registers apart
from the named outputs. The capability flags at offset 16 of the
control block include bit 3 for extension presence. The extension has
separate resident storage, so the 2048-byte control block keeps its
size. **DRAFT** The bytes that formerly held the PS/2 IRQ queue still
follow the control block and are reserved and unused. The linear table
pointer field and publication call remain defined for the DOS loader.

| Offset | Bytes | Field |
|---|---|---|
| 0 | 4 | Signature `RDCP` |
| 4 | 2 | Version, 1 |
| 6 | 2 | Size, 32 |
| 8 | 4 | PLATDRV load instance |
| 12 | 4 | Linear table pointer, zero when unpublished |
| 16 | 2 | Checksum word |
| 18 | 14 | Reserved, zero |

PLATDRV increments the counter in its resident extension on load,
starting at 1 in the first initialization and skipping zero on wrap.
An initialization using the same resident storage continues the count.
The loader refuses a second simultaneous copy and has no unload
operation. A fresh driver image starts with a zero counter.

When updating the extension, PLATDRV clears its signature, stores the
payload, then writes the checksum that makes the sum of all sixteen
words (with the final signature) zero modulo 65536. It publishes the
signature last. Enhanced-mode INT 2Fh notifications 1605h and 1606h
republish with a zero table pointer without changing the instance.
Standard-mode notifications leave the extension alone.

### 4.2 The `.MOD` module loader and its host services

The `/M:` loader of record 0004 section 4.1 loads a module as a 32-bit image with a header (the core's interface version, entries init, poll, shutdown, resume, and a table of imports), loaded after `PLATCORE.BIN` from the names on the `PLATDRV.SYS` line. The import table is the host-service table the module calls: `kmalloc`, `kfree`, `kprintf`, `mdelay`, `plat_ms`, the option word, the bus interface table of 2.2, and the event ring writer of 4.3; the loader refuses a module that asks for an import it does not have. The I2C HID client of winhid is such a module, and it brings its own report engines (`ptp`, `hid_mouse_*`).

The loader of record 0004 sections 4.1 and 4.2 carries forward the module header with the core's interface version and the entries init, poll, irq, shutdown and resume (a module may leave `irq` empty). It keeps the `/M:` list on the `PLATDRV.SYS` line and defaults to loading no modules. It still refuses a module with another major interface version and keeps the order (I2C controller before the HID over I2C client, shutdown in reverse and resume forward around the hand-over). This record adds the import table above to the header. The loader calls `register_client` for the client once after its `init` returns, as 2.2.1 describes, so a module loaded late still finds the controllers that started before it.

Stage 0 round D2 implements the DOS module loader and imports. For loader
testing, put the `.MOD` files beside `PLATDRV.SYS` and use
`/M:NAME1,NAME2` on its DOS `DEVICE=` line to load them in that order.
Use case-insensitive DOS filename stems of up to eight characters,
separated by commas without spaces. The driver appends `.MOD`. The
default is no modules. At D2 all platform functions were still in
`PLATCORE.BIN`. DOS Step A removes the PS/2 pad as described in section 7. DOS modules take the bus interface from the host import
table. Enhanced-mode VxDs discover it through section 3.

Interface 1.1 accepts modules with major 1 and minor 0 or 1. Minor 0
images can import services 1 through 9. Minor 1 adds the following
imports. A 1.0 loader refuses either new import as unknown or unavailable.

| Import | Result |
|---|---|
| 10 `PLAT_SVC_CAPS` | Read-only `{u16 version, u16 size, u32 word}`. The first request snapshots the live DOS control block. Size is 8. |
| 11 `PLAT_SVC_PEER` | Read-only live slot at offset 448 in the DOS control block. The first 24 of its 32 bytes hold `{u32 signature, u16 version, u16 size, u32 owner, u32 linear, u32 length, u32 generation}`. The signature is 52454550h (`PEER`), version 1, size 24. INIT leaves the owner, linear address, length and generation zero. |

INT 2Fh AL=0Bh publishes a peer block. BX supplies the first two owner
bytes and CX the last two. For winhid, BX=4452h and CX=4843h store the
dword 48434452h, which reads `RDCH` in memory. ESI is the linear address, and EDI
is the length. Publishing requires a nonzero owner, address at least
400h, length 16 through 8192 bytes, and an end at or below 400000h.
The slot must be empty or already belong to the same owner. ESI=EDI=0
clears it if (CX << 16) | BX equals the live owner or if the slot is
empty (owner zero). AX=0 means success, and AX=FFFFh means refusal with the slot
unchanged. Only a valid identical publish by the current owner succeeds
without changing the generation. Each update, including every clear,
increments the generation before and after writing the three fields.
Starting at zero, publishing once and clearing twice leaves successive
generations of 2, 4 and 6. Readers copy under an even, unchanged generation.

The platform stores the address and length. The I2C module writes
refusal, device evidence and snapshots through the published address
in the core's mapped 4 MB conventional window, under the peer block's
separate evidence sequence word. The module starts devices after its
first complete copy of the peer's settings. Its ring source is 11h.
Source 10h identifies the retired DOS in-tree writer.

### 4.3 The event ring

A one-way ring in conventional or upper memory carries the module's pointer and key events to winhid's DOS core.

- **Header:** a signature, a version, the header size, the entry size in bytes, the entry count, a generation counter, a reset-requested flag, an overflow flag, a lost-event counter, and a head and a tail as 16-bit indices. Head is owned by the reader and tail by the writer. Entries are `entry size` bytes, and a version-1 reader accepts a larger entry size (extra bytes ignored), so the layout can grow under the same version.
- **Entry (version 1, 16 bytes, little-endian):** offset 0 kind (0 relative pointer, 1 absolute pointer, 2 key, 3 resync); 1 source id; 2 flags (bit 0 key break, bit 1 extended key); 3 the full button state after this event (a level, not an edge); 4 s16 dx, or u16 absolute x; 6 s16 dy, or u16 absolute y; 8 s8 wheel; 9 s8 horizontal wheel; 10 u16 key code; 12 u32 reserved, zero.
- **Overflow:** when the ring is full the writer drops the newest event and increments a lost-event counter in the header; a press and its release are never merged (record 0004 section 5.1), so the writer keeps four entries free for button and key changes and drops a motion event once only those remain. Releases survive overflow: every pointer entry carries the full button state, so a later entry corrects a lost one; and if a button or key entry itself cannot be written, the writer sets an overflow flag in the header and queues a resync (kind 3) carrying the button state and, for keys, "all keys up", for every source. Entries queued before the resync may still be delivered; each carries the full level state, and the resync (the full state for every source) restores the correct state, so the worst case is a brief stale level. The reader needs no discard rule. The writer sets the overflow flag when it drops a button or key entry, queues the resync on its next tick or timer even when no new input arrives, and clears the flag itself once the resync is queued.
- **Torn reads:** head and tail are 16-bit and word-aligned, each written by its owner only: the writer writes the entry first, then the tail; the reader reads the entry, then writes the head. A 32-bit writer and a 16-bit reader therefore never see a half-written index, and a 16-bit store from real mode or from 32-bit code is one bus write. The writer never writes head. While the reset-requested flag is set the writer is quiet and writes neither entries nor tail, so the reader may reset both indices without a race.
- **The information call:** a new function `AL` 08h of the loader's INT 2Fh returns the ring's segment and offset; winhid's core reads it once at its own init.
- **Lifetime:** the ring is in memory the platform loader keeps resident for as long as the loader itself; it is not freed at the hand-over to Windows. In 3.x standard mode (`winstart` with the standard-mode bit set, `winstor.asm:828-832`) the DOS core and the DOS client keep running: the ring is not paused and not reset. On exit from 3.x enhanced mode and 9x the core is resumed (`FN_RESUME`, `winstor.asm:831-885`, the `.winexit` path): the writer sets the reset-requested flag, advances the generation counter, clears button levels and treats keys as up. Until the reader acknowledges, incoming events update source state without writing to the ring. On the next tick after acknowledgement the writer queues a resync entry for every source using the latest button levels and an all-keys-up indication for keyboards. It writes neither head nor tail at that point. The reader, on seeing the flag or a changed generation, resets head and tail itself, discards its saved position and state, and clears the flag; the writer starts queueing again only after the flag is clear. While enhanced-mode Windows runs the DOS ring is not written (the VxD delivers by service, section 7). A reader that sees the signature gone treats the ring as absent.

Stage 0 round D1 implements the DOS event ring and its information call.

### 4.4 PLAT file version and PS/2 restore

The first PLAT.VXD without PS/2, SMBus, touch pad and PLATMOU.DRV input
(9x Step A) has file version 0.2.0.0: FileVersionMS 00000002h,
FileVersionLS 0. The high and low words of MS are major and minor, and the
high and low words of LS are build and revision. The first PLAT.VXD
without the in-tree I2C client (Step B) has 0.3.0.0. Both floors are
defined once in platid.h. VxDs with INPUT set use file versions below
0.2.0.0. The legacy 9x input build uses 0.1.0.0. PLAT.386 stays at
0.1.0.0 / 80000013h while INPUT is set.

Take the file version and exact capability word from the target build
configuration (section 7.1). Apply both version floors to the linked
VxDs only:

- below 0.2.0.0, INPUT is set;
- from 0.2.0.0 to below 0.3.0.0, INPUT is clear and INTREE_I2C is set;
- from 0.3.0.0, both are clear.

Amended by record 0009: the preceding versions describe
prefix-only images. Suffix builds increment the build component of
each VxD file version within its ownership band. Apply the same floors
and check the exact version and capability pair in section 7.1.

The winhid installer treats an unreadable file version as carrying input.
winhid's `first_reduced` is 0.2.0.0.

PLAT.VXD and PLAT.386 carry an ANSI Win16 RT_VERSION (ordinal 16,
resource id 1). After linking, the build appends the compiled resource record
and fills the LE Windows resource file offset and byte count
(e32_winresoff and e32_winreslen). This agrees with IMAGE_VXD_HEADER and
the RT_VERSION records in the retail Windows 98 LPT.VXD, MSMOUSE.VXD
and NDIS.VXD. The LE object
resource table is separate. The host check follows the Windows resource
offset and validates the VS_FIXEDFILEINFO signature and file version.

PLATUNIN restores the backed-up PS/2 values per devnode only while its
DevLoader names PLAT.VXD, using a case-insensitive comparison. The
V86 restore functions 3 and 4 share this rule. Function 4 returns
FFFBh when it leaves instances in place and restores none. The
installer checks V86 function 21h for AX=5250h before invoking
restore so an older loaded image cannot overwrite a foreign devnode.
An interrupted restore can finish clearing PLAT's bookkeeping when
the saved loader still matches. The real-mode restore checks the current Enum-to-Mouse-class mapping and the class key's
DevLoader before importing the paired sections. Uninstall continues
for other instances. The message "left to its current driver" is
draft wording.

At 9x Step A the PCI\CC_0C05 row leaves the platform's PLATDEV.INF.
RDCHID.VXD serves those controllers through winhid's RDCSMBD.INF
(winhid record 0007 section 4, item 3). This packaging change applies
to PLATDEV.INF. Winhid's move-check INF is outside its scope.

For an upgrade over a build with INPUT set, stage the reduced image and
INF before the guarded pointer restore and SMBus changes in section 7.1.
Enumerate installed SMBus devnodes and clear every PLAT-owned SMBus
binding for redetection and leave foreign bindings intact. Keep the old
platform package and the per-instance and INF recovery data through
commit or completed rollback. See section 7.1 for the Setup requirements.
Platform Setup never rebinds an SMBus instance to RDCSMBD.INF and uses
no cross-package backup or transaction. Normal PnP redetection may
select winhid's RDCSMBD.INF, including a candidate from an earlier full
winhid install. This path also applies after a VxD-only winhid install
or when winhid Setup is absent. RDCHID's SMBus module may start for a
redetected instance through that normal winhid-owned path.

At winhid uninstall, if an RDCHID-owned SMBus instance has no saved
binding and the installed platform is at or above first_reduced
(0.2.0.0), treat the instance as unbound. Clear the RDCHID binding for
redetection without a backup error. Below first_reduced, apply winhid's
existing backup rule. Record both Step A and Step B PLAT.VXD versions
and capability words in the release notes.

## 5. The package header

The files shared by the two packages carry names, ids and the banner through `inc/platid.h` and `inc/platid.inc` and the `PKG_PLAT` define. The shared C files and headers take them from a package header found first on the include path: this repository keeps `platid.*`, winhid supplies its own `hidid.*` (a `PKG_HID` define). The DOS loader and `vxdent.asm` are forks (record 0001 section 7.3) and do not use this.

## 6. The direct winhid VxD route

Winhid record 0001 section 14 as amended by section 20.2 uses the direct
winhid VxD client for I2C HID on Windows 95, 98 first edition, 98 SE, Me
and 3.x enhanced mode. Before Step B, verify that client against the
retained platform bus interface on those systems. On DOS, verify the
platform-hosted module and resident ring before Step B.

The NTKERN devnode probe for the earlier 98 and Me minidriver design is
historical. It has no Step B acceptance role.

## 7. The interim delivery

### 7.1 DRAFT - 9x Step A

This is the interim PLAT.VXD for Windows 95, 98 and Me between removal
Steps A and B in winhid record 0001 section 14. Platform record 0007 step
1c governs staging and the Step B gate. The receiving contract is winhid
record 0007 sections 2 and 6 at fdad2fb7, with the closed answer of
section 2 at bf7d7d59. I2C pointer delivery requires
RDCHID.VXD and its active mouse route. The installer and platform README
must state that requirement. In 3.x enhanced mode the existing I2C
pointer delivery stays until Step B.

#### DRAFT - Build boundary

- Step A removes ps2.c, its 8042 support in kbc.c, the IRQ 12 handler and
  reclaim, and PS/2 mouse devnode ownership from PLAT.VXD. Remove
  ps2tp.c and its pad tick.
- Remove smbtp.c and its SMBus pad poll and recovery, and the associated
  pad bindings in pnp.c, pnpin.c and the INFs. The PCI SMBus-class match
  used by the pad leaves the platform DevLoader. Retained bus providers
  and generic platform resource handling stay. On 9x the replacement
  SMBus binding is winhid's own: RDCHID.VXD links `smbtp.c` with its host
  part and binds `PCI\CC_0C05` through RDCSMBD.INF (winhid record 0007
  sections 3 and 4). Before Step A ships, cite the winhid readings on
  95, 98 SE and Me showing RDCSMBD.INF bound, a working pad, and release
  on stop or lost grant (record 0007 sections 8.4 and 10.3). Keep the
  broader guest matrix in winhid record 0001 section 14. PLAT.VXD links
  no part of `smbtp.c` from Step A. The surviving SMBus host portion in
  record 0007 section 3 (`src/vxd/smbtp/smbtp.c`) applies to PLAT.386
  and to a later provider seam only.
- Remove the PLATMOU.DRV callback route in platvxd.c, including its
  motion and button queues, callback registration and dispatch. Remove
  the keyboard sink installed by vxd_input_init, the plat_key scan-code
  queue, its event and timer retries, and the VKD owner and Force_Keys
  calls. This path forwards keyboard bytes read by the 8042 mouse code.
  The I2C pointer engines have no keyboard caller on this route. Keep
  the generic poll timer and event dispatch.
- Keep i2c.c, ptp.c and hidmouse.c for the in-tree I2C HID client. Keep
  the I2C controller, GPIO, ACPI, PCI ownership and the exported bus
  table. From Step A, plat_mouse and plat_mouse_abs deliver the in-tree
  I2C client's reports as RDCHID adapters. Step B removes the in-tree
  client, its engines and those adapters after the replacement route is
  proved.
- For devices served by hidmouse.c, the in-tree client writes no Input
  Mode or Device Mode report. Precision touch pads keep their existing
  Input Mode write.
  hidmouse.c keeps one layout for the first digitizer, pen or touch
  screen collection and one for the first mouse or pointer collection,
  in either order. A layout takes input fields until collection depth
  returns to zero, including fields in nested applications. A layout
  needs both X and Y to be served. The second layout also needs its
  collection to close. If both layouts can be served and have distinct
  report ids, each report is decoded by the layout its id names. A
  multi-input touch screen in its default mode sends only its mouse reports
  and is served through that layout. If either layout has no report id,
  or if both use the same id, only the first eligible layout is served.
  A report on an id that no served layout declares makes no pointer call.
  A malformed or oversized trailing item ends the walk and preserves
  layouts that have already closed.
- Remove `vxd_int15`, `thk_int15` and the INT 15h hook in `vxdent.asm`,
  and their declarations in `contract.c`.
- PM API function 0 stays. Functions 1 to 4 answer FFFFh with carry set,
  so a stale PLATMOU.DRV or PLATWHL.EXE fails its registration cleanly.
- V86 functions 3, 4 and 21h and the PS/2 backups stay unchanged until
  Step B.
- The 9x Step A package carries no PLATMOU.INF, PLATMOU.DRV or
  PLATWHL.EXE.
- Before applying an update over a build with INPUT set, Setup warns if
  there is no active RDCHID mouse route. The I2C pointer will stop working
  until RDCHID.VXD and RDCMOU.DRV are active (draft wording).
- Stage the reduced PLAT.VXD and PLATDEV.INF before changing installed
  input state. Keep the old platform package and the original state of
  each setting, binding and installed INF candidate that Setup changes.
- With redetection held, Setup runs the guarded pointer-specific
  restore. Restore the saved `mouse.drv` and remove PLATWHL
  `load=`/`run=` entries where PLAT still owns them. Restore PS/2
  instances only while their DevLoader names PLAT.VXD (section 4.4).
  For SMBus, clear each PLAT-owned binding for redetection.
  Retire the installed platform INF candidates for the old input
  bindings, including the PCI\CC_0C05 row in PLATDEV.INF. Leave RDCHID
  and other owners, unrelated platform configuration and unrelated
  files intact.
- For immediate replacement, install PLAT.VXD after the guarded changes
  and INF retirement. Verify the reduced image, INF and binding changes
  before committing and allowing redetection. On failure or interruption,
  recover before retrying and preserve newer state and foreign bindings.

#### Open requirements before 9x Step A ships (Setup slice)

Meet and test both requirements before 9x Step A ships.

- Replace an in-use PLAT.VXD with the target Windows installation
  offline, without queuing an independent WININIT.INI rename. Finish
  the update or roll it back before Windows starts. Test a failed
  replacement and an interruption after replacement but before commit.
  Verify recovery before VxD load and PnP redetection.
- Keep a per-binding journal for PS/2 restore and SMBus clear. Record
  the Enum-to-class mapping, original owner and expected live owner
  across Setup's DevLoader changes. Check the mapping and expected owner
  before each write and undo. Test interruption immediately after the
  DevLoader change in both paths and a foreign takeover before recovery.

#### DRAFT - Lookup and delivery

The existing index 0 arrival call at the first successful
Sys_Dynamic_Device_Init is unchanged. PLAT keeps no HID_Pointer_Deliver
entry across calls.

For each report it sends, PLAT does the following in one stretch of
ring-0 code with no blocking or yielding service in between (no
CONFIGMG call, `Wait_Semaphore`, `Time_Slice_Sleep`, nested execution or
SHELL service):

1. Call `Get_DDB(6D42h)`.
2. Check all eight DDB name bytes against `'RDCHID  '`, a non-null service
   table, a table size of at least 3, and a non-null entry 2.
3. Call entry 2.

A static RDCHID never unloads. A dynamic one unloads only through
VXDLDR, which cannot run inside that stretch. A missing or failed check
counts as an outage (below). No report is sent during init.

PLAT loads EAX with 0 before the call. With carry clear the report was
queued. Carry set with EAX = 6D428002h (`HID_POINTER_CLOSED`, winhid
record 0007 section 2) is the closed answer: RDCHID is closing or not
yet initialised and holds no buttons of PLAT's source. PLAT treats it
like a missing receiver: the delivered level becomes 0 and a release
obligation ends. With carry set and any other EAX, or a missing
or invalid DDB, discard the report's motion and wheel data and skip
delivery of the remaining reports in this poll. For every rejected or
skipped report, retain the latest combined button level, including a
button-up generated later in the same poll. Keep only one pending level.
If RDCHID may still hold an older level, schedule a later deferred event
to retry the latest level as a relative report with zero motion and
wheel, even if no further hardware input arrives. Each retry looks up
the DDB again. A deferred or refused event submission leaves the level
pending while the image is live, subject to the exit rules below.
Arrange another deferred attempt if reconciliation is still needed. Log one line on the first
dropped report of a continuous outage and rearm the log after a
successful delivery.
The exact line (draft) is "PLAT: I2C pointer delivery to RDCHID unavailable."

#### DRAFT - Call context and wire report

Call HID_Pointer_Deliver only from a non-interrupt deferred callback in
the system VM or from the Kernel32_Shutdown and System_VM_Terminate
control-message handlers (winhid record 0007 section 2). PLAT never
calls it from a VMM timeout callback. Assert the VM and callback
context at the service stub. Interrupts may be enabled or disabled as allowed by the
service. The current 9x path uses the deferred event. vxd_timer and
plat_kick queue EV_POLL, vxd_dispatch_poll requests Appy time, and
vxd_poll_appy runs run_poll(1) and core_poll. The 9x V86 poll request
also queues EV_POLL. At most one poll reservation is outstanding: one
system VM priority event, then one Appy request. A poll reservation is
never canceled or replaced while the image is live. A slow stage is
waited for: on Windows 98 SE, SHELL Appy dispatch takes about half a
second, and the priority event waits for the scheduler behind a busy
MS-DOS box. Only the close and exit paths cancel, in control-message
context, never from a timeout. This relies on no control message running
between the VMM taking an event off its queue and calling its callback;
the public DDK does not state that ordering, but forbids canceling an
event whose callback has been called. A timeout that finds the
reservation's Appy callback running and cannot rearm the timer leaves
recovery to that callback: on completion it rearms the timer or queues
a deferred poll. If the timer cannot be armed and SHELL also refuses
the Appy request while no pointer level is pending, polling waits as
deferred, with no timer and no reservation; it is not retried through
priority events, which would bring back the boost churn. These bring
it back: a VM lifecycle control message (Create_VM through Destroy_VM),
Kernel32_Initialized, a Power_Event resume (PWR_SUSPENDRESUME or
PWR_CRITICALRESUME), plat_kick, the 9x V86 poll request, and a PnP
batch retry.
core_poll reaches i2c_poll, where read_input calls ptp_input or
hid_mouse_input. Those engines report through owner_report on
owner-managed devices, or through the default pointer sinks. ptp_tick
in i2c_poll and core_poll can also report tap releases. The GpioInt line
is sampled by the poll. No interrupt handler of PLAT.VXD reaches the
adapters. The rule that an interrupt handler never calls the service is
kept as an assertion in the host test.

Pass ESI pointing to a 32-byte report valid for the duration of the
call. The fields are in the following order.

| Field | Type | Relative plat_mouse | Absolute plat_mouse_abs |
|---|---|---|---|
| size | u32 | 32 | 32 |
| source | u32 | 0x10, the in-tree PLAT I2C client | 0x10 |
| absolute | u32 | 0 | 1 |
| x, y | i32 each | dx, dy in signed counts. Positive is right and down | x, y in 0 through 65535. Right and down increase from the upper left |
| dz, dw | i32 each | Signed wheel counts. Positive dz is up (away from the user), positive dw is right | Same |
| buttons | u32 | buttons & 0x1F | buttons & 0x1F |

Source 10h is registered in winhid record 0007 section 2.

Copy the axes and wheels as supplied. Apply no inversion, DOS ring
clamping or pointer acceleration in PLAT. RDCHID applies its relative
pointer speed policy. Every report contains the full button level:
bit 0 left, bit 1 right, bit 2 middle, bit 3 fourth and bit 4 fifth.
The I2C owner path combines physical devices with its existing
per-device OR. RDCHID ORs the PLAT source level with its other sources.
A release from one must preserve buttons held by another.

drop_device can produce a release from an owner stop or suspend, start
unwind, or core shutdown, including outside the poll path. Update the
combined level and schedule a deferred event to deliver it as a
zero-motion relative report.

On ordinary dynamic exit, check independent unload vetoes before
changing report admission or polling. A busy result for a live owner,
client reference or unrelated pending operation leaves normal work
running. With the core stopped, a poll reservation that is only an Appy
request not yet running is no veto: SHELL may never dispatch it, for
example after its message server fails. When no other veto applies,
Sys_Dynamic_Device_Exit cancels it and its wakeup timer, and the level
it carried goes through the exit release. Otherwise it is left waiting. If an otherwise eligible unload must defer a final release,
enter an exit-only delivery state. Pause normal report admission and
hardware polling, and allow only a zero-motion report with a zero
button level. Return busy while that release can still be delivered.
A successful release or a fresh lookup that establishes the receiver
is gone ends the release obligation.

Use a single 100 ms deadline from the first eligible exit request.
Check it on deferred work and on each exit retry, and arrange for
expiry even if VXDLDR never retries. A refusal, canceled submission or
repeated exit request does not restart the deadline. Distinguish normal
poll work (poll_timer and normal poll events in ev_pending) from
release-only work in the exit checks. Check live normal work and other
independent vetoes separately from the release obligation.

Serialize the expiry callback and exit retries with the transition
back to ordinary input. At expiry, mark the release attempt terminal,
cancel its retry timer, and make ordinary input eligible to resume.
A timeout never cancels the release's priority event, because the VMM
may already have taken it off its queue. Left queued, its callback finds
no release to deliver, and the close path cancels it. Apply the same transition if deferred delivery
becomes unavailable. A retry after that transition can retire on the
terminal attempt before normal work resumes, after rechecking the
independent vetoes and draining callbacks. It uses the same attempt
and deadline. If ordinary input resumes first, invalidate the earlier
release result before rearming normal polling or admitting ordinary
reports. Reconcile the current input level before further motion.
A later exit request evaluates the current level and live work afresh,
including any pending normal poll work. Restore normal operation if a
retry encounters an independent veto. No callback may survive image
retirement.

The release is delivered by the priority event callback itself. No SHELL
Appy request is made for a release: on Windows 98 SE, Appy dispatch
takes longer than the 100 ms limit, and it ends at shutdown.

During orderly system shutdown, the release is delivered synchronously
at the first of Kernel32_Shutdown and System_VM_Terminate while
admission is open, when the current VM is the system VM. EBX is not
relied on, as the DDK states it only for System_VM_Terminate. Windows
98 SE delivers Kernel32_Shutdown first. The release starts once, with
the same 100 ms limit. A refusal is retried synchronously at the second
message and by a system VM priority event within the same 100 ms. The
later message does not restart the deadline. If the retry timer cannot
be set during shutdown, the attempt keeps its deadline: each shutdown
message and the priority event check it. Once shutdown has begun,
ordinary input never resumes: a vetoed dynamic exit keeps the shutdown
release and its deadline. System_Exit ends the attempt: the close path
cancels queued work before retirement, even if time is left, and a
release still refused then is not retried. Forced exit cancels
immediately.
RDCHID clears source 10h when PLAT disappears or on index 0 arrival
of a new dynamic PLAT load, including reuse of the same DDB address.
RDCHID also clears its source levels when it closes the mouse route.

#### DRAFT - Capability and version

PLAT.VXD of 9x Step A reports `WIN_VERSION` 0122h and the capability word
80000012h (VALID, BUS and INTREE_I2C set; INPUT, RING and EXT clear) from
`PLAT_Get_Version`, PM API function 0 and the standalone control block.
Bit 0 describes PS/2, SMBus and touch pad ownership and the PLATMOU.DRV
route, which this build no longer has. Setting it would send winhid
through record 0007 section 6, rule 4. Bit 4 keeps winhid's I2C client
off. winhid's predicate needs version 0122h or above, BUS set, and both
INPUT and INTREE_I2C clear.

The file version of this PLAT.VXD is 0.2.0.0 (FileVersionMS 00000002h,
FileVersionLS 0). This is `PLAT_FIRST_REDUCED_FILE_VERSION`, the number
winhid's installer compares (winhid record 0007 section 4, item 4, and
section 14). From this version on the installer sets no platform switches
and does not refuse for an I2C pad served by the platform, because Step A
delivers that pad through RDCHID.

The first PLAT.VXD without the in-tree I2C client (Step B) is 0.3.0.0,
`PLAT_FIRST_CLIENT_FREE_FILE_VERSION`. It reports 80000002h.

PLAT.386 keeps the PLATMOU callback in 3.x enhanced mode and stays at
0.1.0.0 / 80000013h while INPUT is set. The independent DOS word for
the baseline and DOS Step A is 8000001Fh. Apply section 4.1 when the
DOS in-tree I2C client is retired.

The VxD version checks apply the floors in section 4.4. The target
build configuration supplies the file version and the exact word for
each image. `PLAT_CAPS_VXD` selects 80000012h for Step A or 80000002h
for Step B. `PLAT_CAPS_386` is 80000013h while INPUT is set.
`PLAT_CAPS_DOS` is independently 8000001Fh for the baseline and DOS
Step A.

Amended by record 0009: for the suffix build configuration, use
PLAT.VXD 0.2.1.0 / 80000032h at Step A and 0.3.1.0 / 80000022h at
Step B. Use PLAT.386 0.1.1.0 / 80000033h while INPUT and INTREE_I2C
are set. DOS baseline and DOS Step A report 8000003Fh for a matched
suffix loader/core pair. Apply section 4.1 at DOS I2C client
retirement, giving 8000002Fh if the remaining bits are unchanged.
The suffix bit requires the complete table and the versioned logical
acquisition reply with Drop in record 0009 section 2.4.

Verify the linked RT_VERSION resource of each VxD and read the exact
word through every applicable interface: `PLAT_Get_Version` on
PLAT.VXD, PM API function 0 and the standalone control block on the
VxDs, and the DOS loader's own control block. C and assembly definitions
must match the target configuration and the word the image reports.

On 9x with PLATDRV.SYS loaded, the control block's caps remain the DOS
loader's word and describe the DOS loader only. Readers of PLAT.VXD use
service 0 or PM function 0.

#### DRAFT - Host test plan

Extend tvxdlife.c's winhid DDB stub with index 2, capturing ESI, the
report, carry and call context. Before adding the adapter, show that
assertions for index 2 delivery, the wire report, a fresh lookup for
each call, and deferred button reconciliation fail on the pre-Step A
build. Keep the existing index 0 arrival and bus-table tests.

- Check index 0 arrival on dynamic init and no pointer delivery during
  init. Pass relative and absolute reports through the poll event on
  static and dynamic startup and after late receiver arrival. Check the
  exact field values, both wheel signs, all button levels, a tap release
  and preservation of another device's held button. At the service stub,
  assert that each call runs in the system VM in a deferred callback, or
  in the Kernel32_Shutdown or System_VM_Terminate handler.
- Exercise absence, a wrong or partially matching eight-byte name,
  short or null tables and null entry 2. Assert dropped reports, one
  outage log, no growing queue and no stale motion after arrival.
- Return carry set for an otherwise valid report, followed by a skipped
  button-up in the same poll and no further hardware input. Assert that
  motion and wheel data are dropped, the latest combined level is kept,
  and the release is sent only on a later deferred event, with a fresh
  lookup and zero motion and wheel. Also reject a release directly and verify
  that deferred or refused event submission preserves the pending level
  for a later attempt.
- Give the fake VMM a system VM boost ledger (raised when a priority
  event is scheduled, lowered when its callback returns, and kept by a
  cancel) and let it stall dispatch. Stall the priority stage and,
  separately, the Appy stage for 10 s, with the core polling and with a
  stopped core holding a pending release. Assert no cancel of either
  stage, never more than one outstanding reservation, no boost left
  behind, a poll as soon as dispatch resumes, and normal polling for 5 s
  after. Let timeouts fire after the VMM has taken the priority event off
  its queue but before its callback runs, and assert that no cancel
  reaches that handle.
- Make the CONFIGMG stub unload the winhid stub during `pnp_validate_owners`
  and during `pnp_tick`, then reload it with a different entry and then with
  the same addresses. Assert one `Get_DDB` per call, no call into a retired
  stub, and only fresh reports after the reload. Cover owner detach, full
  shutdown and release deferral outside the poll. Exercise independent
  unload vetoes for a live owner, client reference and unrelated pending
  work. Verify busy leaves report admission and polling active. With a
  held button in the exit-only state, test successful deferred delivery
  followed by a successful exit retry, receiver disappearance after the
  last accepted press, and permanent rejection. Verify repeated requests
  do not extend the deadline. Verify ordinary exit can finish in each
  case once the release obligation ends and no independent veto remains.
  Make an independent veto appear before an exit retry and verify image
  retirement is refused and normal work resumes. Also have VXDLDR never
  retry after a release-only busy result. At 100 ms, verify the retry
  timer is canceled, a queued release event later finds no release,
  normal polling resumes, and the current button level is reconciled
  before further motion. Verify no callback
  survives image retirement. Exercise orderly shutdown with and without
  deferred delivery and force exit with a held button. Verify RDCHID
  cleanup on disappearance or reload,
  including reuse of the DDB address. Verify that ordinary RDCHID unload
  is refused while its mouse client is registered.
- Use a fake SHELL that accepts but never dispatches Appy requests after
  Kernel32_Shutdown. With a held button, send Kernel32_Shutdown, advance
  20 ms, send System_VM_Terminate, then System_Exit. Assert the release
  reaches the receiver before Kernel32_Shutdown returns, the
  System_VM_Terminate /D line reads delivered=0, and no Appy request is
  made. Repeat in the reverse order. Cover a refusal at the first message
  accepted at the second, refusals at both accepted by the priority
  event within 100 ms, refusal until the deadline, an absent receiver,
  which ends the release at the first message, and no held button. Send
  Kernel32_Shutdown with an unrelated EBX and assert the release is still
  delivered in it. Send System_Exit after two refusals, before the
  priority event runs, and assert the attempt closes with nothing armed.
  Veto a dynamic exit after a refused Kernel32_Shutdown and assert the
  release keeps its deadline and is delivered by System_VM_Terminate. At
  dynamic exit, assert the release makes no Appy request. With the core
  stopped and a release waiting in a poll Appy request that is never
  dispatched, assert another veto leaves that request waiting, and that
  without one dynamic exit cancels that request once, delivers
  the release through the exit priority event, and retires the image.
- Fail the timer and the Appy request together with no level pending.
  Assert polling waits as deferred, a Power_Event suspend request does
  not restart it, and Kernel32_Initialized or either Power_Event resume
  queues a poll that rearms the timer. Let the exit
  timer reach the deadline after the VMM has taken the release's priority
  event off its queue, and assert no cancel reaches it from the timeout.
- With a held button and release delivery still rejected, retry just
  before expiry. Verify the release-only busy result, unchanged deadline
  and paused normal polling. Retry just after expiry and before normal
  work resumes. Verify exit can retire on the terminal attempt if
  independent vetoes are clear, with no second release or deadline.
  In a separate run, let polling resume and report a button down before
  retrying. Verify pending normal poll work counts in the independent
  exit checks. Once independent vetoes clear, verify the current held
  level requires a new release attempt.
- Use an adversarial assembly thunk with a valid return stack, scripted
  CF, and clobbered scratch registers and arithmetic flags. Assert that
  PLAT consumes only CF and, with CF set, whether EAX is the closed
  answer: script EAX as 0, 6D428002h, 6D428003h and FFFFFFFFh with both
  CF results, and expect the closed result only for 6D428002h with CF
  set. Test the real winhid entry separately with general-purpose
  register sentinels and IF initially set and clear. Verify register
  preservation, unchanged IF and both CF results.
- Answer closed at the first shutdown message, in both orders: the
  release ends there with delivered 0 and no event or timer armed, and
  the second message sends nothing. In polling, a release answered closed
  ends like a missing receiver, while an ordinary refusal keeps the
  level pending.
- Pin the exact 32-byte layout with offsets (size 0, source 4, absolute 8,
  x 12, y 16, dz 20, dw 24, buttons 28) in `contract.c`.
- Check the linked resources and exact words from the applicable
  version service, PM API and control blocks against the target build
  configuration. Cover both valid PLAT.VXD pairs, 0.2.0.0 / 80000012h
  and 0.3.0.0 / 80000002h. Run the new exact-value assertions for PLAT.386
  and DOS against the pre-Step A builds. Expect PLAT.386 0.1.0.0 /
  80000013h and DOS 8000001Fh.
  Amended by record 0009: also check each suffix version/word
  pair above through its applicable service, API and control block.
  Refuse swapped prefix/suffix version and word pairs for suffix
  consumers and preserve valid prefix-only pairings.
  Use mismatched fixtures to show that vxdversion.py rejects all three
  version-rule violations:
  - Below 0.2.0.0 with INPUT clear (fixture at 0.1.0.0).
  - From 0.2.0.0 to below 0.3.0.0 with INPUT set or INTREE_I2C clear
    (fixtures at 0.2.0.0).
  - From 0.3.0.0 with INPUT or INTREE_I2C set (fixtures at 0.3.0.0).
  Use capcheck.py to reject C versus NASM mismatches for each target
  with purpose-built mismatched definitions.

- In t_host.c, feed the multi-input touch screen descriptor of the HID
  over I2C model (touch screen on id 1, Input Mode on id 3, mouse on
  id 4). Assert one relative call for an id-4 report, one absolute call
  for an id-1 report in either collection order, and no call for ids 2,
  3 and an undeclared id. Assert that two collections on one id, or a
  collection without an id, are served by the first declared layout
  only, and that a collection whose X and Y lie on two ids is not
  served. Assert that nested applications decode as before, a second
  digitizer is ignored, and a cut-off second collection is not served.
- linkcheck.py fails if the Step A PLAT.VXD map holds any of `ps2.c`,
  `kbc.c`, `ps2tp.c`, `smbtp.c`, `vxd_int15`, `kbc_kbd_sink` or
  `vkd_force_keys`. It also fails if `i2c.c`, `ptp.c` or `hidmouse.c` is
  missing.
- PM API functions 1 to 4 return FFFFh with carry set. V86 functions 3,
  4 and 21h are unchanged.
- Add Setup fixtures for upgrades from a build with INPUT set, with winhid
  absent, with winhid installed, and with a VxD-only winhid installation
  both with and without an earlier RDCSMBD.INF candidate. Verify Setup
  clears eligible PLAT-owned SMBus bindings for redetection, retires the
  PCI\CC_0C05 row from PLATDEV.INF and never invokes an RDCSMBD.INF
  install. Verify RDCHID and other foreign owners and unrelated platform
  configuration are untouched. At winhid uninstall, exercise an RDCHID-owned
  SMBus instance with no saved binding. Verify it is cleared for redetection
  without a backup error at or above first_reduced. Below that floor,
  verify the existing backup rule still applies. Verify the warning
  precedes the update when no RDCHID mouse route is active (Build
  boundary above).
- Inject upgrade failure after clearing the first of two eligible SMBus
  bindings, while retiring an installed platform INF candidate, and
  while replacing PLAT.VXD. For each failure, verify Setup restores the
  old package and undoes only changes that took effect in that attempt.
  Verify the second binding stays untouched when the first clear is the
  only SMBus change. Assign a foreign binding to an already-cleared
  instance before rollback and verify the new owner survives. Interrupt
  recovery and verify Setup retains its recovery data. On each retry,
  verify pending recovery completes first and Step A commits using live
  ownership checks.

The platform test asserts the word it reports. winhid's tests cover
coexistence with 0122h/80000012h and installation with platform 0.2.0.0,
an I2C pad served and `first_reduced` 0.2.0.0, expecting no refusal and no
switches.

#### DRAFT - Guest proof

Run the 9x Step A matrix in section 9 with PLAT.VXD 0.2.0.0, RDCHID.VXD
and active RDCMOU.DRV. Observe relative and absolute motion, button
press and release, and wheel delivery from the in-tree I2C pointer
through service index 2 while INTREE_I2C holds off RDCHID's own I2C
client. Verify loss of I2C pointer output on upgrade without winhid
and restoration when the RDC mouse route is installed and active.
Include the SMBus redetection and uninstall cases in section 9.

#### DRAFT - Open questions for maintainers

- Approve the single outage log line.

### 7.2 DRAFT - DOS Step A

**DRAFT** DOS Step A keeps the in-tree I2C pointer. With /NOKBC it sends
relative and absolute events to the event ring with source ID 0x10. Relative
axes clamp to -32767 through 32767. Positive values passed to plat_mouse
mean dx right, dy down, wheel up and hwheel right.
Both wheels clamp to -127 through 127, the low five button bits carry the
button level, and absolute coordinates keep all 16 bits. I2C pointer
delivery in this mode requires a winhid consumer to read the ring.
Omitting /NOKBC restores 8042 injection and the Windows standard-mode
mailbox delivery. Built-in DOS PS/2 touchpad support is removed in both
modes. With /NOKBC, winhid handles the pad.

**DRAFT** WIN_VERSION 0122h is the minimum for a known DOS Step A
package. Installer recognition depends on the provenance of a known
Step A package. The runtime version and capability fields alone cannot
distinguish it from an earlier development image such as bf966bd, which
reports the same values. Step A removes the IRQ 12 pad queue and decode
path and uses ring-only I2C pointer delivery under /NOKBC.

**DRAFT** Zero platform 8042 access under /NOKBC covers port I/O by the
DOS platform code itself. The loader reads /NOKBC from the DEVICE= line
before its first raw-mode core entry. When A20 is off, that switch tries
port 92h first with /NOKBC. An XMS manager may still access the 8042
during earlier XMS block moves or if the raw switch falls back to XMS.
Windows' own mouse driver is outside the guarantee. The standard-mode
WINMOUSE.DRV path stays as before because the platform's touchpad mode
was already off under /NOKBC.

**DRAFT** Install PLATDRV.SYS and PLATCORE.BIN as a pair, including on
rollback. The loader now rejects a core whose header lacks the matching
version dword at offset 72.

**DRAFT** On the legacy injection path, a timeout after the 8042 command
can still lose the queued byte.

## 8. The VxD ids

The RDC VxD id registry is decided by the maintainers: 6D40h is rdc-usb-dos, 6D41h is this repository's platform VxD (`PLAT.VXD`, `PLAT.386`), 6D42h is the winhid VxD, and 6D43h is the rdc-usb-windows Windows 3.x VxD host (its record 0010 moves from 6D41h to 6D43h). Nothing else uses these ids.

The maintainers' RDC-private assignment of 70005243h (`RDC_PLAT_QUERY`)
remains RESERVED for RDC. Keep the number out of future assignments.
The VxD ignores it. The Windows 3.x route uses INT 2Fh AX=1684h followed
by V86 function 20h.

Approved user-visible text: the two platform setup warnings "  WARNING: Cannot update IOS.INI. The original was kept." and "  WARNING: Cannot update IOS.INI. The original was kept in IOS.~IN." (`src/host/9x/setup/winsetup.c`) are approved as written.

## 9. Order of work and tests

1. This record agreed, with record 0001.
2. The package header, the marker (the `WIN_VERSION` bump in `winapi.h:9` and the literal at `winstor.asm:1225`, with a host check that they are equal; the flags and bit 31) and the control block word, testable by the existing host tests.
3. The bus interface in `i2c.c` and `dwi2c.c`: the table, the register and unregister calls, the removal of `i2c_busy`; the host tests of `i2c.c` rewritten against the table (`i2ctest.c`, `ownertest.c`, `resolvetest.c`).
4. The platform VxD service table, the Init_Order values, `HID_Plat_Arrived`
   and the 3.x nested V86 route. The VxD life test (`tvxdlife.c`) covers
   a load of PLAT after winhid, the V86 API before and after image
   initialization, and rejection of a DOS box VM.
5. The `.MOD` loader with its import table, and the event ring, tested in the DOS host test and in a DOS guest.
6. Before Step B, check the direct winhid VxD client against the retained
   platform bus interface on Windows 95, 98 first edition, 98 SE, Me and
   3.x enhanced mode (section 6 and winhid record 0001 section 14 as
   amended by section 20.2). On DOS, prove the platform-hosted module
   delivers through the resident ring.
7. Run the section 7.1 host checks for the 9x handover, including
   interruption, rollback and retry. Check each VxD
   against its own version and word: Step A PLAT.VXD 0.2.0.0 and
   80000012h, Step B PLAT.VXD 0.3.0.0 and 80000002h, and PLAT.386 at
   0.1.0.0 and 80000013h while it retains input. Check the independent
   DOS word 8000001Fh for the baseline and DOS Step A.
   Amended by record 0009: those checks cover prefix-only images.
   Also check Step A PLAT.VXD 0.2.1.0 / 80000032h, Step B PLAT.VXD
   0.3.1.0 / 80000022h, PLAT.386 0.1.1.0 / 80000033h with input,
   and the independent DOS word 8000003Fh for the matched suffix
   baseline and DOS Step A pair. Check pairing under record 0008
   section 5.1.

Stage 0 presence readings on Windows 3.00 and 3.10 in enhanced mode
showed that the `System_Control` query never reached PLAT.386. ESI stayed
zero, the unknown-message control left the registers unchanged, and
3.00 set carry for both calls. The DDB walk saw only the probe's own
DDB and device 0017h. INT 2Fh AX=1684h BX=6D41h returned PLAT.386's
entry EFDE:04F4 on 3.00 and FF0B:0A67 on 3.10, and no entry in stock
mode on either guest. PRES3X exercises the nested V86 route during
`Init_Complete` and logs each table validation check. The guest rig
requires all checks to pass in plat mode and an absent entry in stock
mode.

For each step, compare the builds before and after on Windows 95 OSR2,
98 first edition, 98 SE and Me, and run the applicable checks on
MS-DOS, FreeDOS and Windows 3.1 enhanced mode. Run the 9x Step A
service index 2 and upgrade matrix on
Windows 95 RTM and OSR2, 98 first edition, 98 SE and Me. This is the
positive I2C pointer check for the Step A systems in winhid record 0001
section 14. Boot PLAT.VXD 0.2.0.0 with RDCHID.VXD and active RDCMOU.DRV.
With an in-tree I2C pointer attached, verify motion, button press and
release, and wheel delivery through service index 2. Exercise relative
and absolute input with
suitable devices or models. Verify INTREE_I2C keeps RDCHID's own I2C
client inactive. Upgrade and reboot without winhid to prove I2C pointer
output is lost as documented, retained bus and unrelated platform
services still work, and stock PS/2 is restored. Install and activate
the RDC mouse route and verify I2C pointer output returns.

Run the Setup slice checks in section 7.1 before 9x Step A ships.
Verify recovery leaves a usable package and bindings, and redetection
follows verification of the installed image, INF and binding changes.

Upgrade and reboot with both PLAT-owned and foreign SMBus instances,
including an existing RDCHID binding. Verify Step A clears only the
PLAT bindings and retires PLATDEV.INF's PCI\CC_0C05 row. After normal
PnP redetection, inspect the selected INF and DevLoader for each
cleared instance, recording any instance with no binding. Run with and
without an installed RDCSMBD.INF candidate, including VxD-only winhid
with a candidate from an earlier full install. Use an eligible cleared
instance with the winhid candidate available and verify PnP selects
RDCSMBD.INF with the RDCHID DevLoader. Without the candidate, verify the
cleared instance has neither an RDCSMBD.INF binding nor a binding from
the retired PLATDEV.INF SMBus row. Verify existing foreign bindings and
RDCHID's PS/2 bindings survive the Step A upgrade.
After PnP binds RDCSMBD.INF without a saved binding, uninstall winhid and
reboot under Step A. Verify uninstall clears the RDCHID binding for
redetection without a backup error. After reboot, inspect the INF and
DevLoader again. Verify neither RDCSMBD.INF nor the retired PLATDEV.INF
SMBus row reclaims the instance and that foreign bindings survive.
Before Step A ships,
cite the winhid SMBus readings required by section 7.1 and complete the
broader guest matrix in winhid record 0001 section 14.
