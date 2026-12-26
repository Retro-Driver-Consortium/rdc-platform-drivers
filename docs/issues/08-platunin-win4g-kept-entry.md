# PLATUNIN can delete WIN4G.VXD and keep its startup entry

Open. To be fixed before the platform Setup is released. Found by reading
the source, not seen on a computer.

Where a `device=win4g.vxd` line was there before PLATINST but its file was
missing, PLATINST supplies the file, records `OldWin4GFile=0` and does not
take the line as its own (`src/host/9x/setup/winsetup.c:1703`). With none
of the three other sharing drivers present, PLATUNIN keeps the line and
deletes the file (`winsetup.c:1659` and `:2415`).

A replacement of `WIN4G.VXD` queued in `WININIT.INI` stays queued, so an
uninstall before the restart lets it run afterwards (`winsetup.c:2444`).
