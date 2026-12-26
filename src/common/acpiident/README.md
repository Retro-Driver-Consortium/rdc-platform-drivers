# Shared ACPI identity collector

The collector and AML helpers arrived with WINUSB 1.4 via
`src/common/winusb9x/acpi.c` and were adapted here for the flat and
legacy NT readers. The files are distributed under GPL-2.0-only
([LICENSE](../../../LICENSE)). See [NOTICE.md](../../../NOTICE.md).

| File | What it is | Origin |
|---|---|---|
| `README.md` | File inventory and provenance | Written here |
| `acpi_ident.inc` | Bounded AML walk and identity collection | WINUSB 1.4 flat ACPI reader |
| `acpi_aml_arg.inc` | AML argument span reader | WINUSB 1.4 flat ACPI reader |
| `acpi_aml_const.inc` | AML integer literal reader | WINUSB 1.4 flat ACPI reader |
| `acpi_name_id.inc` | AML name segments and paths | WINUSB 1.4 flat ACPI reader |
| `acpi_pkglen.inc` | AML package length and end checks | WINUSB 1.4 flat ACPI reader |
| `acpi_pnp0c50.inc` | PNP0C50 HID-over-I2C identifier matching | WINUSB 1.4 flat ACPI reader |
| `acpi_single_return.inc` | Single-return AML method reader | WINUSB 1.4 flat ACPI reader |
| `acpi_ident_types.h` | Shared internal entry and node types and collection limits | Written here for both readers |
| `nt_ident.c`, `nt_ident.h` | NT table adapter, node lookup and evaluated `_STA` overlay | Written here |
| `test/run.py` | Runs flat and NT parity fixtures at both pointer widths | Written here |
| `test/nt_ident_test.c` | Compares collector outputs and exercises NT table-reader cases | Written here |
| `test/winusbnt.h` | Host fixture definitions for NT reader types and services | Written here |
