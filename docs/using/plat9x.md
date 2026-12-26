# Uninstalling PLAT on Windows 95, 98 and ME

Run `PLATUNIN` from a DOS box in the Windows installation you want to
remove PLAT from. If the selection includes another Windows 95, 98 or ME
installation, PLATUNIN stops before making changes. Select the running
installation or run PLATUNIN from MS-DOS mode where available.

On Windows 95, open Start, choose Shut Down, and select "Restart the
computer in MS-DOS mode?" On Windows 98, open Start, choose Shut Down,
and select "Restart in MS-DOS mode". On either version, you can also
press F8 as Windows starts (on Windows 98, hold Ctrl after the startup
test) and choose "Command prompt only". Windows ME has no MS-DOS mode.

## Current Setup and input

From DOS, run `PLATINST` to copy the matching `PLAT.VXD` and
`PLATDEV.INF` to Windows and register the `WIN4G.VXD` startup entry
when applicable. For Plug and Play, use Device Manager's Have Disk
option with `PLATDEV.INF`. Setup accepts `/NOPS2` for compatibility.
PLAT.VXD 0.3.x provides the I2C controller and bus interface, including
fallback discovery for eligible controllers. I2C pointer input requires
RDCHID.VXD 0.0.1.0 or later from rdc-winhid and an active RDCMOU.DRV
mouse route. When upgrading an older input image,
Setup warns before it writes because the target is offline.
To upgrade from PLAT.VXD 0.1.0.0, use `PLATINST` only; do not use
Device Manager's Have Disk, which skips the checks and restores that
`PLATINST` makes. The DOS
installer and uninstaller also clean up the old development
`SYSTEM\IOSUBSYS\PLAT.PDR` and the `platdrv.sys` entry in the
`IOS.INI` `[SafeList]`.

## Windows 3.x enhanced mode

PLAT.386 0.3.x provides the I2C bus interface only. Input comes from
rdc-winhid's RDCHID.386 with RDCMOU.DRV as the Windows mouse driver; the
real and standard mode pointer drivers moved to winhid as well
(RDCMOU.DRV, RDCMO12.DRV). PLATMOU.DRV's callback registration is refused by
the 0.3.x image.

## Recovering PS/2 settings during uninstall

PLAT.VXD leaves the current PS/2 driver in place during startup. On
request from PLATUNIN, it restores legacy PS/2 settings for devnodes
whose loader still names PLAT.VXD. It uses saved registry values or a
matching `SYSTEM\PLATPS.PRE`, `PLATPS.REG` or `PLATPS.BAK` backup,
with standard PS/2 stand-in values when the legacy Have Disk install
has no original settings. It leaves other drivers' settings alone.
If a previous restore already wrote the recorded loader, PLAT can
finish clearing its own backup records. Optional values marked as
skipped in the backup are left untouched.

The uninstaller uses V86 functions 3 and 4 to schedule the restore and
read its result. Function 21h reports the restore ownership rule.
Function 20h returns the I2C bus table to the system VM.

## Legacy PS/2 installation (PLAT.VXD 0.1.0.0)

The Setup commands in this section apply to the legacy input package.
Use the restore instructions for existing PLAT PS/2 backups.

The legacy driver saves the Windows mouse settings when it adopts the mouse. Before using Have
Disk, run `PLATINST` in a DOS box so it can export the original settings
to `SYSTEM\PLATPS.PRE`. Setup exports only from the running Windows
installation. It skips other selected installations and continues if the
running installation has no supported PS/2 mouse with an installed driver.
Optional values that are too long or stored in a non-string format are
left untouched during restore.

If the export fails, run `PLATINST` from MS-DOS mode where available.
Setup skips the export there, and PLAT saves the live mouse settings
when it adopts the mouse at the next Windows start. Let Windows start
with PLAT before using Have Disk for the mouse. Use `PLATINST /NOPS2` to
install the other platform drivers without setting up the PS/2 mouse.

The Have Disk install of `PLATDEV.INF` copies `PLAT.VXD` only. Where the
computer's firmware puts a needed controller address above 4 GiB, run
`PLATINST` first: it copies and loads `WIN4G.VXD`. The package no longer carries
PLATMOU.DRV or the wheel helper (they moved to winhid as RDCMOU.DRV and
RDCWHL.EXE), and `PLATINST` sets up no pointer driver. The rest of this
section describes what the legacy package did; `PLATUNIN` still undoes
it. The legacy install set `[boot] mouse.drv=platmou.drv` in `SYSTEM.INI`.
If `[386Enh] mouse=` contains `msmouse`, setup saves the original value
as `[PLATDRV] Old386Mouse` and changes the mouse line to `mouse=*vmd`.
Setup keeps an existing saved value on reinstall, and if `[386Enh] mouse`
contains no `msmouse`, PLATUNIN restores a non-empty saved value or writes
the stock `*vmouse, msmouse.vxd` only when the saved value is missing or
empty, `[boot] mouse.drv` is `platmou.drv`, and `[386Enh] mouse` is still
`*vmd`.

## Restore fallback

If PLAT never saw the original settings, PLATUNIN restores the standard
PS/2 mouse settings and finishes with a warning. Check the mouse in
Device Manager after restarting Windows.

If PLATUNIN stops because it cannot confirm the restore, it keeps the
PLAT files and any `SYSTEM\PLATPS.REG` and `SYSTEM\PLATPS.BAK` backups.
If an older `PLAT.VXD` returns FFFFh when asked to confirm the restore,
uninstall proceeds silently when both backup files are absent, with or
without `/FORCE`. If either backup exists, that result requires `/FORCE`.

1. Open Device Manager and select the PS/2 mouse under Mouse.
2. Open its properties, select the Driver tab, and use Update Driver
   (Change Driver on Windows 95) to select the original Windows
   PS/2 mouse driver. Restart Windows if prompted.
3. Run `PLATUNIN /FORCE` from a DOS box. If restoration still cannot
   be confirmed, uninstall continues and preserves the registry backups.

If you reinstall PLAT after a failed cleanup, the mouse keeps working on
Windows' own driver and PLAT waits for PLATUNIN to finish the cleanup
before the legacy input build can adopt it again.

On Windows 95 or 98 you can also run PLATUNIN in MS-DOS mode to import
the saved registry settings. If a value was absent, this import writes
the standard PS/2 loader, descriptions and INF settings where applicable,
and an empty string for Options and the other optional values. It also
clears the saved backup strings so the next installation can use a fresh
export. Windows ME users can use the Device Manager procedure above.

DRAFT. An MS-DOS mode import needs four unused scratch names in `SYSTEM`.
PLATUNIN tries `PLATP000.$$$` through `PLATP999.$$$` once each and skips
occupied names, including files left by an interrupted run. If fewer
than four names are available, it stops and keeps the registry backups.
A warning names any scratch file that this run created but could not
remove.

PLATUNIN removes `SYSTEM\PLATPS.PRE` after a confirmed restore. When no
restore ran and neither backup exists, it removes the PRE if the registry
check finds no mouse devnode that uses the PLAT loader. An inconclusive
check or a forced unconfirmed restore keeps the PRE.
