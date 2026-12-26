# Manual driver installation on Windows NT 3.1 to 4.0

Sign in as an administrator. Use the x86 SYS files with the matching
install files in each `nt3-4/` release folder or in
[src/host/nt/inf](../../src/host/nt/inf/) for a source build. The
[NT host README](../../src/host/nt/README.md) explains how to build each
image under `out/host/nt/nt4`.

| Image and service | NT 4.0 | NT 3.1 to 3.51 | Start and group |
|---|---|---|---|
| [plati2c](plat-i2c.md) | `PLATI2C.REG` | `PLATI2C.INI` | 1, Base |
| [platrel](platrel.md) | `PLATREL.REG` | `PLATREL.INI` | 0, Boot Bus Extender |

The NT packages are provider-only. For NT input drivers and their install
instructions, see rdc-winhid record 0018.

## Install

1. Keep a working recovery boot option. Save the original service values
   and record any absent values before changing them.
2. Before enabling legacy plati2c, disable an installed
   [platnt development provider](platnt.md). Both drivers create
   `\Device\PlatI2c`, even when they serve different controllers.
   Also disable any other I2C provider serving the same controllers.
3. Copy each selected SYS to `%SystemRoot%\system32\drivers`.
4. On NT 4.0, import the matching REGEDIT4 file in `regedit.exe`. For
   example, run `regedit PLATI2C.REG` and accept the import. On NT 3.1
   through 3.51, use a compatible `REGINI.EXE` if available. For example,
   run `regini PLATI2C.INI`. Use the
   [Regedt32 steps](#regedt32-value-entry) on stock NT 3.1 RTM and on
   other NT 3.x installations without a compatible copy of REGINI.
   Verify the resulting values.
   The INIs use flush-left absolute key paths with indented, typed
   values. See
   [Microsoft's REGINI reference](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/regini).
5. Check `Control\ServiceGroupOrder\List` under
   `HKLM\SYSTEM\CurrentControlSet`. For opt-in platrel,
   check whether Boot Bus Extender is present and precedes SCSI miniport.
   If absent, platrel starts after the listed boot groups. Early
   relocation for boot consumers is pending retail guest checks.
6. Restart to load the drivers.

### Regedt32 value entry

1. Run `regedt32.exe` and use its HKEY_LOCAL_MACHINE window. Follow each
   bracketed path in the matching REG file. Use **Edit > Add Key** for
   missing service or Parameters keys.
2. Use **Edit > Add Value** for missing values, or open an existing
   value to edit it. Enter `dword:` data as `REG_DWORD` in hexadecimal.
   Enter quoted strings as `REG_SZ` without the quotes, typing one
   backslash for each doubled backslash in the file.
3. Check `Type` (1), `ErrorControl` (1), `Start`, `Group`, `ImagePath`,
   any `Tag` and the Parameters defaults before restarting.

## Remove

1. In Regedt32, under `HKLM\SYSTEM\CurrentControlSet\Services`, set
   `Start` to 4 for each service being removed. Apply the corresponding
   steps before restarting.

   | Service | Before restarting |
   |---|---|
   | plati2c | Disable `RDCHIDI.SYS` and any other I2C clients before disabling their provider. |
   | platrel | Before disabling it, check that boot devices can start with the resources the firmware assigns at the next boot. |

2. Restart so the disabled drivers are no longer loaded. Delete the
   corresponding service keys and SYS files under
   `%SystemRoot%\system32\drivers`.

The install and removal paths still need retail guest checks.
