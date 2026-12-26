# DOS PCI relocator treats unlisted Intel 1180h functions as driver-owned

This issue is open. It does not change what the I2C driver claims.

## What was seen

On DOS, startup calls the shared PCI relocator (`pci_relocate_all`, called
from `src/host/9x/core/corent.c`). In `src/common/winusb9x/pci.c` its
ownership test lists the classes 0480h, 0C80h, 1180h and 0880h as functions
that a platform driver owns, so it treats every Intel function of class 1180h
as owned, including the thermal, UART and SPI functions of the same chipsets.
The I2C driver itself claims a class 1180h function only if its id is in the
list of `lpss_i2c_ids` (`i2c_pci_class` in `src/i2c/i2chid/dwi2c.c`, design
record 0001, section 13).

## What is known of the cause

`pci.c` and `dwi2c.c` do not share the id list, so the relocator cannot tell
a listed I2C function from another 1180h function.

## Follow-up

Move the LPSS I2C id list (ids and clocks) to one header used by `dwi2c.c`
and `pci.c`, test the relocator's ownership rule with `i2c_pci_class`'s
rule, and make `src/i2c/i2chid/test/checklpssids.py` read that header.
