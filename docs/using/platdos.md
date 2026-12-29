# PLATDRV.SYS DOS settings (DRAFT)

Set DOS driver options on the PLATDRV.SYS line in CONFIG.SYS.

PLATDRV.SYS needs a processor with a time stamp counter. While it starts it
measures the counter's rate with the timer chip's speaker channel (channel 2):
port 61h is put back, the channel's count stays the measurement's, and every
program that sounds the speaker sets its own. Where that gives no usable rate,
it times one second of the real-time clock, read through the BIOS, which makes
the start longer, by about four seconds at most on most PCs: the wait is given
up after 77 BIOS timer ticks, checked after each reading of the clock (a slow
BIOS, or a tick that is lost or stands still, adds to it). This step needs the new
PLATDRV.SYS: one from before loads a new PLATCORE.BIN and goes on without it.
Where neither gives a rate, it assumes 6 GHz and says so in the log: its waits are then longer, never
shorter, and it polls once each BIOS timer tick (every 55 ms).

Install PLATDRV.SYS and PLATCORE.BIN as a pair, including when rolling
back. The 0123h loader rejects a core with a missing or mismatched
pairing version.

The DOS pair provides I2C controllers, PCI relocation, the module loader
and the event ring. Winhid provides keyboard and pointer delivery in DOS
and Windows standard mode. For I2C pointer input, install RDCHDRV.SYS and
load RDCHI2C.MOD through the platform's /M: option. The module waits for
RDCHDRV.SYS to publish its peer block before starting input devices.

### Pointer input in Windows 1.x to 3.x

WinHID supplies the mouse drivers and wheel helper for real and standard
mode. The older platform files (PLATMOU.DRV, PLATMO12.DRV and PLATWHL.EXE)
no longer receive mouse input from the DOS pair. Setup warns when it finds
an older driver that it leaves in place.

When PLATINST installs the 0123h DOS pair for an early Windows mouse
handoff, it uses RDCMOU.DRV, RDCMO12.DRV and RDCWHL.EXE from the winhid
kit. Use `/WINHID:path` to choose the folder. Without that switch, Setup
tries the adjacent `win1-3` folder and may ask for the location. With
`/YES`, `/ALL`, `/UNATTENDED` or redirected input, Setup stops when it
cannot verify the kit. A failed check of an explicit `/WINHID` path
stops Setup so you can correct the path and retry.

On Windows 3.x, Setup can replace a verified older platform mouse
driver or fill an empty or no-mouse setting. It copies RDCMOU.DRV and
RDCWHL.EXE into SYSTEM and updates SYSTEM.INI and WIN.INI. The wheel
startup path needs a Windows directory path without spaces or commas.
On Windows 1.x and 2.x, Setup can link RDCMO12.DRV into WIN100.BIN or
WIN200.BIN when it recognises the linked platform driver or a supported
no-mouse stub. It keeps the original BIN and OVL together. On Windows
1.x through 3.x, a mouse driver chosen in Windows Setup stays in place.

Use `/W:windir` to select one installation. If Setup finds an older
platform mouse route outside the selection, it stops before changing
the DOS pair, including with `/NOWIN`. Include the named tree with
`/W:windir` or `/ALL`. Set up early Windows and Windows 95, 98 or Me
in separate runs. If `/ALL` includes both, run Setup without `/ALL` and
select the early Windows trees together. If Setup cannot verify an
earlier linked mouse and its backups, place the earlier PLATMO12.DRV in
the staging folder or on the media, then retry.

Run PLATUNIN to undo the mouse changes made by PLATINST and restore the
previous driver. Keep the saved Windows files and settings until
removal. PLATOWN.LST in the DOS driver
directory lists the Windows installations that use the handoff. When
you remove one handoff, the shared DOS files and CONFIG.SYS entry stay
while other installations remain on the list. If Setup reports missing
restore files, recover those files before retrying. Remove the handoffs
before installing an older DOS pair.

Setup keeps a newer winhid mouse or wheel file. When the winhid
ownership marker covers a binding, the current driver and settings
stay in use. PLATUNIN leaves changed files and their backups in place,
and keeps a wheel helper while any Windows installation it finds still
has a startup entry for it.

In Windows 3.x enhanced mode PLAT.386 0.3.x supplies the I2C controllers
and bus interface only; input comes from RDCHID.386 with RDCMOU.DRV.

- /NOI2C leaves the I2C controllers disabled.
- /NORELOC moves no PCI BAR. An I2C controller whose registers are above
  4 GB is then left alone, and the log says so. Without the switch, BARs are
  moved only while the driver starts. Later, in DOS and in Windows 3.x
  enhanced mode, a controller above 4 GB is left alone, and so is one that is
  no longer where it was last used: in DOS since the driver started, in
  enhanced mode since PLAT.386 first used it.
- /NOSMB, /NOTP and /NOPS2 are accepted for compatibility. Their option
  bits have no effect on the DOS or enhanced-mode bus host.
- The resident also reads /NOKBC for A20 ordering. If A20 is off during
  a raw switch, the loader tries port 92h first. The XMS manager may still
  access the 8042 during XMS moves or when the raw switch falls back to XMS.
