# Global PCI BAR relocation on Windows NT

`platrel.sys` is an optional x86 Windows NT 3.1, 3.5, 3.51 and 4.0
boot service. It moves PCI memory BARs that firmware placed above 4 GB
into available space below 4 GB and adjusts bridge windows where needed.
It runs once during driver initialization. The legacy I2C provider is
installed separately.

## Install

Build `platrel` with `python src/host/nt/build.py platrel`. The image
and map are written to `out/host/nt/nt4`. Follow the [manual install and removal](nt3-4-install.md),
including the check for the Boot Bus Extender group. Install this service
only when you intend to relocate resources across the system. Keep a
working recovery boot option because the move can affect PCI boot devices.

## Settings

The DWORD `PciReloc` under
`HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services\platrel\Parameters`
must be 2 for the global move. Both install files set it to 2. An absent
value defaults to 0. Other values leave the configuration alone. Changes
take effect at reboot.

## Remove

Follow the [manual removal steps](nt3-4-install.md#remove) for platrel.
