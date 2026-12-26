# smbtpnt

Only `smbpci.h` remains in this directory. It holds the SMBus PCI ID list
included by `src/host/nt/smbowner.h` for the NT claim layer.

The NT SMBus engine, pad code and tests moved to rdc-winhid's `RDCSMB.SYS`
(record 0018, slice P-NT).
