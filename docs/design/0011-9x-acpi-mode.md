# 0011: Intel I2C controllers in ACPI mode on 95, 98 and ME

Status: Proposed

## 1. What this record decides

Firmware of Bay Trail, Cherry Trail, Haswell, Broadwell, Sunrise Point and
Apollo Lake can hide an I2C controller from PCI and describe it in ACPI
alone. The table then holds the address 0, and `_CRS` puts the real one in at
run time from a field in the firmware's memory. `PLAT.VXD` starts such a
controller per owner (`i2c_start_owner`, `I2C_OWN_NONE`), and that path takes
an address only from a literal `Name (_CRS)`. This record adds the run-time
address there, for the Intel ids only. A controller with a literal address,
a PCI controller and an AMD controller take the path they take today; a region
whose base is a sum is read for the new lookup alone.

No AML is run. The address is read by the shape of the statements, as the
start without owners (`acpi_dev_mem`) has always done.

## 2. Ids

Each is named as an I2C controller by Linux (`drivers/acpi/acpi_lpss.c` or
`drivers/acpi/x86/lpss.c`, `drivers/mfd/intel-lpss-acpi.c`,
`i2c-designware-platdrv.c`): 80860F41, 808622C1, INT33C2, INT33C3, INT3432,
INT3433, INT3446, INT3447, 80865AAC. `PLATDEV.INF` and `pkg_devnode_kind` get
these nine. The driver's own list has more 8086xxxx numbers, which are PCI
ids; no public source names them as ACPI ids, so they get no model.

## 3. The order of a start

Nothing is written before step 6. A "no" in any step means no controller.

1. The path is absolute and names one Device without doubt, as for a literal
   address. Its `_HID`, or its `_CID` where `_HID` is a method, is one of the
   ids, and it has no `_ADR`. Directly under a PCI root, the slot that its name
   stands for holds no PCI function of Intel's that could be it, as today.
2. The address: the buffer that the Device's own `_CRS` method returns holds
   a Memory32Fixed of base 0. `_CRS` stores one source into that base through
   a `CreateDWordField`: a number, or a whole 32-bit field in SystemMemory.
   If the Device does anything else with these four bytes, the answer is no.
   A field's name and its region's name must mean one place in all tables,
   and the field must lie inside the region's stated length. The length is
   the literal one unless `_CRS` stores another, which is found in the same
   way. The fields are read, 4 bytes each.
3. The checks: aligned to 4 KB, at least 1000h long and at most 10000h, no
   wrap, no overlap with the BAR of an I2C function or with the window of
   another such controller.
4. Memory: the address is not below the end of memory. That is TOLUD where
   the host bridge has it, else the lowest memory BAR that is switched on. If
   neither is known, the answer is no. The lowest answer so far counts: memory
   does not change, but after a standby 98 SE can leave the BARs unset. In the
   guest they were still unset 16 s after the wake, at the last try.
   The controller's own address is none of them: in this mode the firmware
   gives it, in its memory. After a wake the address found before is checked
   against the BARs as they are then, and a BAR that is unset decodes nothing
   there. As at the start, the power register is written only if what it reads
   has the shape of one, and the rest only after step 7. If the registers are
   not the controller's, the next try reads the firmware's memory anew.
   An I2C function of PCI whose first BAR is unset is a no, as before. Where a
   BAR was seen in a page of a controller, the no stays while that BAR is unset
   or its function is not found, and ends when it is seen elsewhere. A 64-bit
   BAR that is read while only one half is written is not recognized.
5. Power, read: the Device's own field `PSAT`, which the firmware's `_PS0`
   writes. Section 4 says when it is used. Without a usable `PSAT` this step
   and step 6 are left out.
6. Power, written: only if the two state bits are not 0, they are cleared,
   and 10 ms pass. This is the first write.
7. Is it a controller: the component type reads 44570140h, or type, version
   and parameter all read 0, as a controller that is held in reset does.
   Anything else, also all ones, ends the start with no further write.
8. In the second case the private reset is released, and the component type
   must then read 44570140h before anything else is written.

A "yes" is kept for the life of the VxD: a wake repeats steps 3 to 8 with the
address that was found. A "no" is kept until a wake, whether a check or the
hardware gave it. The tries of section 5 after a wake then begin at step 1. Each
of them maps the fields of the firmware again. 9x has no way to give such a
mapping back, so up to six tries cost a page of addresses for each field and
each wake at which a controller is missing. No message stops the start of
Windows.

## 4. Why S1B1 + 84h may be written

A controller in ACPI mode has two windows. The second, whose address the same
firmware table takes from the field beside the first (`S1B1` beside `S1B0`),
shows its PCI configuration registers; 84h there is the power management
control register, and `_PS0` of the same Device clears its two low bits. An
operating system with ACPI does this write at each start. We do no more than
`_PS0` does. It is done only when all of this holds:

- the Device is one of the nine ids and passed steps 1 to 4 (a card that came
  between the start and a wake, with its BAR still unset, is not seen there);
- the register is a 32-bit field of this Device, inside a SystemMemory region
  of this Device, at offset 84h of a page, and `_PS0` clears its two low bits:
  by `And (PSAT, mask, PSAT)`, as Bay Trail firmware has it, or by a call of
  `LPD0` with a reference to the field, as Haswell firmware has it (there the
  region's base is a sum, `S1B1 + 84h`, and the field is called `SPCS`);
- that page is not the first window nor that of another controller, passes the
  checks of steps 3 and 4, and overlaps no BAR of an I2C function, asked again
  before each write;
- the register reads as a power control register does: bits 2, 4 to 7 and 16
  to 31 are 0. All ones is therefore refused. Bit 15, which a 1 clears, is
  written as 0.

No other register of the second window is read or written. If `PSAT` lies in
the first window, today's code for a literal address handles it unchanged.

## 5. Devices that Windows does not start

98 and ME use the two old interrupt controllers, with interrupts 0 to 15. The
firmware of Bay Trail names interrupts from 32 on for these devices. Windows
then gives the device no resources, loads no driver for it, and Device Manager
shows problem 9. In guests this was so with interrupt 32 and 16; interrupt 7,
marked as shared, as Haswell firmware has it, started. The driver polls and
needs no interrupt.

Windows 2000 and XP are not shown with an interrupt in the table: the guest's
own ACPI.sys stops before any driver of ours runs. The guests of these two
use the same table without an interrupt.

For these PCs WinHID's Setup lets Windows load `PLAT.VXD` at its start, by
`StaticVxD` in the registry. Loaded so, the driver waits on 98 and ME for the
Appy event as any static load of it does there, and then asks once, in `pnpboot.c`, before the core
starts:

1. Does a table of the firmware name one of the nine ids, or one of the
   other ids that a static load served before (AMD, later Atom), as text or as a number? If not, the core
   does not start: no pool, no poll, no PCI access. The name alone counts, not
   the object that holds it; a name too many starts the core and no more. For one of
   the other ids the core starts as before, and steps 2 and 3 do not apply.
   What is left is the driver itself, its 2 KB of options and the tables,
   which were read once.
2. Does a device of one of these ids have a driver other than `PLAT.VXD`, or
   can that not be read? Then all of them are left alone.
3. Which memory did Windows give to which device? All device nodes are read
   once. Left out are those of the system board and the host bridge (PNP0C01,
   PNP0C02, PNP0A03, PNP0A08), as what they hold can cover the controller rightly. What a node of
   the nine ids holds counts for every controller but the one that begins at the
   same address. Here as below the address is the controller: two names in the
   tables with one address mean the same registers.

A device of the nine ids that the user disabled in Device Manager (problem 22)
is a no for its controller, if Windows does not start it itself. The name of the
device holds the `_HID` and the `_UID` of the firmware. Where the two cannot be
compared, as with an id from a method or a `_UID` above 9, all of them are left
alone. It takes effect with the next start of Windows. Problem 29, which Windows
gives a device without resources from the firmware, says nothing about the
user's wish and is not looked at. All this holds for the nine ids of Intel, not
for the other ids, AMD's among them.

A tree, a node or a list that cannot be read to its end is a no. The answer
holds until Windows starts again. A controller of these ids is then used only
if its registers and the page of its power register lie outside all this
memory, and if no PCI function or bridge has a memory BAR that begins inside
their pages. That is looked at each time the controller is opened: at the start and
at a wake, not before each transfer. The checks of section 3 follow as for any
other. Controllers of other ids are not asked about: they are served as before.

Could Windows give these addresses to another device? The firmware took them
from the same range as the BARs. They can reserve it as a system board resource,
and need not. Windows normally leaves BARs where the firmware put them, so a clash
needs a device that gets its address from Windows itself, such as a PC Card.
One that comes after the start is seen at the next wake, and only if its BAR
is set by then and begins inside the page. If the BARs are still unset, as on
98 SE, it is not seen, and the controller stays open in the range that Windows
then gives back to it. That is a named limit.

If Windows does start a device of these ids itself, as on Haswell, it gave out
the addresses of that one. Until it stops the device, these are used whatever
the answers above, and its power register with them, as in a load by Windows.
If it gave the device several ranges, the first of 4 KB or more is meant. If
none can be read at the first start of a device, it could be any of them: from
then on only controllers are used whose addresses Windows gave out. If none can
be read at a repeated start, only the controller of this device stays closed.
No others are. If the core ran already, the next poll starts the firmware's
controllers anew. They share one owner in the interface. When Windows stops or
removes the device, they are closed, without access to their registers: in the call, or, if it
came in the middle of other work on them, when that ends. Then the others are
opened again, and this one stays closed until Windows starts it.

At a wake the power message starts this for the firmware's controllers. In an
ordinary load they are looked at first: one that answers and still has its
settings stays open, as after a light sleep. If one has lost them, and always in
a load at the start of Windows, where the checks have to be made again, the next
polls close them all and open them again, half a second later. One that does
not answer then is looked for again after 0.5, 1, 2, 4 and 8 seconds, and once
more from the beginning when Windows wakes its device. There is one `PLAT.VXD` in both cases, and one owner for each
controller.

A setup program cannot find the controller there by itself. It may open
`PLAT.VXD` as a Win32 device and ask with the control code 222040h whether step 1
finds a name. DeviceIoControl then succeeds; else it fails, with the error 1168 if
there is no name. No buffer is used, and nothing is started for it.

Two things are not seen. Where the id comes from a method, step 2 does not find
a driver under a name that is none of the nine; if Windows started such a
device, step 3 has its memory. And for a controller that is then left alone the
address is still worked out, which can read memory of the firmware that the
tables name; the controller itself is not touched.

Windows 95, and 98 or ME installed without ACPI, have no device of these ids at
all. Loaded at the start, the driver serves the controller there too. On 98 and
ME this is the way above, with step 2 finding nothing. On 95 the core starts at
once in Device_Init, if step 1 finds a name; step 3 is left out, as the device
tree cannot be read then, and the BARs are looked at as above. A device to which
95 gives the same address later is the named limit from above. Without a device
there is nothing to disable: the way to switch the controller off is to take
the value out, as the removal of WinHID does.

Device Manager goes on showing problem 9 for a device that works this way.

## 6. What is not possible

- Windows 95, and 98 or ME installed without ACPI, have no Device Manager
  node for a device that only ACPI describes. Only the static load of section 5
  serves these PCs, or a PCI controller of the same PC that loads `PLAT.VXD`.
- 98 and ME choose ACPI at their own installation, by the date and the lists
  they carry.
- Firmware that powers the controller by other statements than these two: the
  register is left alone, and the controller is used only if it has power.
- AML that is written to mislead. The statements are found by their bytes; a
  buffer that holds the same bytes as data is not told apart.
- `_STA` is not evaluated, as before. A controller that the firmware switched
  off holds the address 0 in the field, or does not answer in step 7.

## 7. Tests

Host: the three table shapes of the NT test (`ctrlcrs.inc`) through the owner
path; each check of steps 2 to 7 and section 4 with a case that fails it,
each with a count of maps and writes; the cases of today unchanged.

Guests: 98 SE and ME installed with ACPI, `dw-i2c-pci` with fixed windows
and a power register that holds the first window silent until it is cleared;
the earlier `PLAT.VXD` as the control; the same guests without such a
controller.
