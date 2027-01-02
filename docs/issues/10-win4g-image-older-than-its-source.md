# WIN4G.VXD in free/ is older than its source

Open, for a later version.

`free/pci/win4g/w95-me/WIN4G.VXD` is WINUSB 1.4's built file (28831 bytes).
The shared files it is made from, `pci.c` and `acpi.c`, have changed since.
Built from this source with Open Watcom 2 and NASM, the image has 46307
bytes and the SHA-256
`8c906427e1cc0ad7361b6a6e917f2bc8997082a52670d83ca571ba8a83bc27ff`. It has
not run in any Windows.

To do: build it from the source of that version, and start Windows 95, 98 SE
and Me with a device above 4 GB and the new file. The device must be moved
below 4 GB and its driver must start. Then put the file into `free/` with its
line in `SHA256.TXT`.
