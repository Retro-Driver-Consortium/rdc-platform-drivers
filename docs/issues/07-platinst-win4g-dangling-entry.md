# PLATINST can leave a startup entry for a missing WIN4G.VXD

Open. To be fixed before the platform Setup is released. Found by reading
the source, not seen on a computer.

A repair or an upgrade keeps an existing `device=win4g.vxd` line when the
file is missing and neither the media nor the staging folder has it
(`src/host/9x/setup/winsetup.c:1722` and `:2046`).

Run in a DOS window under Windows, PLATINST can write `SYSTEM.INI` before
it has replaced an existing `WIN4G.VXD`. A failed write can remove the
file, and a failed `WININIT.INI` fallback then reports the error after the
entry is in place (`winsetup.c:362` and `:2789`).
