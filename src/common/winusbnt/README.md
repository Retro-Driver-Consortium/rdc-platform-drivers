# common/winusbnt

Files of WINUSB 1.4's Windows NT driver (`winusbnt.sys`) shared by the
NT I2C providers here. The NT touch pad engine and its test moved to
rdc-winhid (record 0018, slice P-NT).

| File | What it is | Used by | From WINUSB 1.4 |
|---|---|---|---|
| `acpi.c`, `acpi.h` | Finds the firmware's ACPI tables (RSDP, RSDT / XSDT, FADT, DSDT, SSDTs); NT 3.x and 4.0 have no ACPI of their own | `i2chidnt` | `src/nt/src/acpi.c`, `acpi.h` |
| `aml.c`, `aml.h` | An evaluation-only AML interpreter: enough to run the methods notebook firmware gives HID over I2C devices | `i2chidnt` | `src/nt/src/aml.c`, `aml.h` |
| `pcibar.h` | Restores a cleared PCI memory BAR and rejects a new assignment on wake | `i2chidnt` | Written here |

Slice J adds a legacy NT identity view of the mapped ACPI tables.
`acpi.c` exposes the view separately and records root and AML table
omissions in `AcpiTableFlags` for the collector's completeness result.
`aml.c` records Device ranges and the provenance of the definitions
used for discovery. It also records the first evaluated `_STA` outcome
so the collector can attach it to the matching Device.

`aml.c` loads the DSDT and the SSDTs and runs single methods with one
machine that keeps its operands in allocated frames. Its namespace lookup
supplies full controller paths for Plug and Play ownership, including PCI
paths through bridges. What it may touch, its limits and the reasons are in
[record 0004, section 5.2.1](../../../docs/design/0004-split-by-function.md).
`src/i2c/i2chidnt/test/tamlreal.c` tests it on tables in the shape of
notebook firmware, `taml.c` on small ones.

The NT headers are in [src/host/nt](../../host/nt/README.md).
