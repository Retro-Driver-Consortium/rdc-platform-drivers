@echo off
rem build.cmd
rem
rem Builds the DOS, Windows 1.x to 3.x and 95/98/ME images of the 9x host (design records
rem 0001) into out\host\9x\: PLATCORE.BIN and PLATDRV.SYS (DOS, Windows 1.x to 3.x
rem real and standard mode), PLAT.386 (Windows 3.x 386 enhanced mode), PLAT.VXD (Windows
rem 95/98/ME). The build compiles
rem the core and assembles the entry points, then checks that the linked core
rem holds no USB symbol. Use a source checkout path without shell metacharacters
rem because build flags embed separately quoted source paths.

setlocal EnableExtensions DisableDelayedExpansion
set SRC=%~dp0
for %%I in ("%~dp0..\..\..") do set ROOT=%%~fI
set COMMON=%ROOT%\src\common\winusb9x
set CORE=%SRC%core
set DOS=%SRC%dos
set INC=%SRC%inc
set VXD=%SRC%vxd
set I2C=%ROOT%\src\i2c\i2chid
set I2C_RESULT=%ROOT%\src\common\i2c
set SMBUS=%ROOT%\src\smbus\smbtp
set PS2TP=%ROOT%\src\input\ps2tp
if "%WATCOM%"=="" set WATCOM=%ROOT%\tools\watcom
if "%NASM%"=="" set NASM=%ROOT%\tools\nasm
if not exist "%WATCOM%\h" goto nowatcom
if not exist "%NASM%\nasm.exe" goto nonasm
set "PATH=%WATCOM%\binnt64;%WATCOM%\binnt;%PATH%"
set "INCLUDE=%WATCOM%\h"

set "PLAT_ASM_SWITCH="
for /f %%I in ('python -B "%SRC%test\capcheck.py" --asm-switch') do set "PLAT_ASM_SWITCH=-DPLAT_I2C_SUFFIX_PUBLISHED=%%I"
if not defined PLAT_ASM_SWITCH goto fail
set "PLAT_ASM_IDENT="
for /f %%I in ('python -B "%SRC%test\capcheck.py" --asm-ident-switch') do set "PLAT_ASM_IDENT=-DPLAT_ACPI_IDS_PUBLISHED=%%I"
if not defined PLAT_ASM_IDENT goto fail
set "PLAT_ASM_SWITCH=%PLAT_ASM_SWITCH% %PLAT_ASM_IDENT%"

rem Check the shared capability and version definitions.
python -B "%SRC%test\capcheck.py" --step-a || goto fail

set OUT=%ROOT%\out\host\9x
set "PROBE_DEFINE="
set CF=-q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei -I"%CORE%" -I"%INC%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -I"%I2C_RESULT%" -I"%SMBUS%" -I"%PS2TP%"
if "%~1"=="--devnode-probe" goto probe_output
if not exist "%OUT%" mkdir "%OUT%" || goto fail
if exist "%OUT%\candidate.ini" del "%OUT%\candidate.ini" || goto fail
if exist "%OUT%\PLATCORE.BIN" del "%OUT%\PLATCORE.BIN"
if exist "%OUT%\PLATDRV.SYS" del "%OUT%\PLATDRV.SYS"
if exist "%OUT%\PLAT.386" del "%OUT%\PLAT.386"
if exist "%OUT%\PLAT.VXD" del "%OUT%\PLAT.VXD"
if exist "%OUT%\PLAT.PDR" del "%OUT%\PLAT.PDR" || goto fail
if exist "%OUT%\*.obj" del "%OUT%\*.obj"
if exist "%OUT%\*.lnk" del "%OUT%\*.lnk"
if exist "%OUT%\*.map" del "%OUT%\*.map"

rem PLATCORE.BIN and PLAT.386 link no library: a 64-bit divide or multiply that the
rem compiler would call a helper for fails the link (core\tscdiv.h has them).

rem =====================================================================
rem PLATCORE.BIN: the 32-bit core, flat binary at 80004000h
rem =====================================================================
for %%F in (winlib pci acpi acpigpio) do (
  wcc386 %CF% -DPLAT_NO_INTREE_I2C -fo="%OUT%\%%F.obj" "%COMMON%\%%F.c" || goto fail
)
for %%F in (i2c i2cif dwi2c gpio) do (
  wcc386 %CF% -DPLAT_NO_INTREE_I2C -fo="%OUT%\%%F.obj" "%I2C%\%%F.c" || goto fail
)
wcc386 %CF% -DPLAT_NO_INTREE_I2C -fo="%OUT%\i2c_result.obj" "%I2C_RESULT%\i2c_result.c" || goto fail
for %%F in (corent evring hostopt modload) do (
  wcc386 %CF% -DPLAT_NO_INTREE_I2C -DNO_SMBUS -DPLAT_DOS_CORE -fo="%OUT%\%%F.obj" "%CORE%\%%F.c" || goto fail
)
wcc386 %CF% -DPLAT_NO_INTREE_I2C -fo="%OUT%\platdos.obj" "%DOS%\platdos.c" || goto fail
"%NASM%\nasm.exe" %PLAT_ASM_SWITCH% -DPLAT_NO_INTREE_I2C -f obj -I"%DOS%" -o "%OUT%\dosent.obj" "%DOS%\dosent.asm" || goto fail

pushd "%OUT%" || goto fail
> core.lnk echo format raw bin
>> core.lnk echo name PLATCORE.BIN
>> core.lnk echo option offset=0x80004000
>> core.lnk echo option nodefaultlibs, quiet, map=core.map
>> core.lnk echo disable 1023
>> core.lnk echo order clname CODE segment _HDR clname DATA clname BSS segment _BSSHEAD clname STACK clname ZZEND
>> core.lnk echo file dosent.obj
for %%F in (winlib pci acpi acpigpio i2c i2cif dwi2c gpio i2c_result corent evring hostopt modload platdos) do (
  >> core.lnk echo file %%F.obj
)
wlink @core.lnk || (popd & goto fail)
python -B "%SRC%test\linkcheck.py" --dos-client-free core.map || (popd & goto fail)
findstr /i /c:"smbtp_" /c:"kbc_" /c:"ps2tp_" /c:"kbc.obj" /c:"ps2tp.obj" core.map >nul && (echo The DOS core must carry no input client code. & popd & goto fail)
echo DOS link check: no input client code
popd

rem =====================================================================
rem PLATDRV.SYS: the DOS device driver
rem =====================================================================
"%NASM%\nasm.exe" %PLAT_ASM_SWITCH% -DPLAT_NO_INTREE_I2C -f bin -DPKG_PLAT -I"%DOS%" -I"%INC%" -o "%OUT%\PLATDRV.SYS" "%DOS%\winstor.asm" || goto fail

rem =====================================================================
rem Build separate objects for PLAT.386 and the client-free PLAT.VXD.
rem -nt=_LTEXT -nc=CODE puts code and data where the
rem VxD loader wants them.
rem =====================================================================
:vxd_objects
set OUTV=%OUT%\vxd
if not exist "%OUTV%" mkdir "%OUTV%" || goto fail
set VCF=%CF% %PROBE_DEFINE% -nt=_LTEXT -nc=CODE -I"%VXD%"
set VCF386=%VCF% -DPLAT_NO_INTREE_I2C
for %%F in (winlib pci acpi acpigpio) do (
  wcc386 %VCF386% -fo="%OUTV%\%%F.obj" "%COMMON%\%%F.c" || goto fail
)
for %%F in (i2c i2cif dwi2c gpio) do (
  wcc386 %VCF386% -fo="%OUTV%\%%F.obj" "%I2C%\%%F.c" || goto fail
)
wcc386 %VCF386% -fo="%OUTV%\i2c_result.obj" "%I2C_RESULT%\i2c_result.c" || goto fail
for %%F in (corent hostopt) do (
  wcc386 %VCF386% -fo="%OUTV%\%%F.obj" "%CORE%\%%F.c" || goto fail
)
if not defined PROBE_DEFINE (
  wcc386 %VCF386% -fo="%OUTV%\platvxd.obj" "%VXD%\platvxd.c" || goto fail
)
set VCF9X=%VCF% -DWIN9X -DPLAT_NO_INTREE_I2C
for %%F in (winlib pci acpi acpigpio) do (
  wcc386 %VCF9X% -fo="%OUTV%\%%F9x.obj" "%COMMON%\%%F.c" || goto fail
)
for %%F in (i2c i2cif dwi2c gpio) do (
  wcc386 %VCF9X% -fo="%OUTV%\%%F9x.obj" "%I2C%\%%F.c" || goto fail
)
wcc386 %VCF9X% -fo="%OUTV%\i2c_result9x.obj" "%I2C_RESULT%\i2c_result.c" || goto fail
for %%F in (corent hostopt) do (
  wcc386 %VCF9X% -fo="%OUTV%\%%F9x.obj" "%CORE%\%%F.c" || goto fail
)
for %%F in (platvxd pnp pnpin pnpboot) do (
  wcc386 %VCF9X% -fo="%OUTV%\%%F9x.obj" "%VXD%\%%F.c" || goto fail
)
if defined PROBE_DEFINE (
  wcc386 %VCF9X% -fo="%OUTV%\devnode_probe9x.obj" "%VXD%\devnode_probe.c" || goto fail
)
rem Assemble from the vxd directory for the relative include.
pushd "%VXD%" || goto fail
if not defined PROBE_DEFINE (
  "%NASM%\nasm.exe" %PLAT_ASM_SWITCH% -f obj -I"%COMMON%" -DPLAT_NO_INTREE_I2C -o "%OUTV%\vxdent.obj" vxdent.asm || (popd & goto fail)
)
"%NASM%\nasm.exe" %PLAT_ASM_SWITCH% -f obj -I"%COMMON%" -DWIN9X -DPLAT_NO_INTREE_I2C -o "%OUTV%\vxdent9x.obj" vxdent.asm || (popd & goto fail)
popd
rem The VxD linker leaves the LE Windows resource directory empty.
pushd "%OUT%" || goto fail
wrc -q -r -bt=windows -zm -dWIN9X -dPLAT_NO_INTREE_I2C -fo=platver9x.res "%VXD%\platver.rc" || (popd & goto fail)
wrc -q -r -bt=windows -zm -dPLAT_NO_INTREE_I2C -fo=platver.res "%VXD%\platver.rc" || (popd & goto fail)
popd
if defined PROBE_DEFINE goto vxd9x

rem =====================================================================
rem PLAT.386: the Windows 3.x 386 enhanced mode VxD
rem =====================================================================
pushd "%OUT%" || goto fail
> vxd.lnk echo format windows vxd
>> vxd.lnk echo name PLAT.386
>> vxd.lnk echo option nodefaultlibs, quiet, offset=0, map=vxd.map
>> vxd.lnk echo option description 'PLAT platform driver for Windows 3.x 386 enhanced mode'
>> vxd.lnk echo segment _LTEXT preload nondiscardable
>> vxd.lnk echo segment _LDATA preload nondiscardable
>> vxd.lnk echo export WINCORE_DDB.1
>> vxd.lnk echo file vxd\vxdent.obj
for %%F in (winlib pci acpi acpigpio i2c i2cif dwi2c gpio i2c_result corent hostopt platvxd) do (
  >> vxd.lnk echo file vxd\%%F.obj
)
wlink @vxd.lnk || (popd & goto fail)
python "%ROOT%\src\common\winusb9x\fixvxd.py" PLAT.386 --version-resource platver.res || (popd & goto fail)
python -B "%SRC%test\vxdversion.py" --step-a --client-free --map vxd.map PLAT.386 || (popd & goto fail)
python -B "%SRC%test\linkcheck.py" --step-b-386 --self-test vxd.map || (popd & goto fail)
popd

rem =====================================================================
rem PLAT.VXD: the Windows 95/98/ME Plug and Play VxD
rem =====================================================================
:vxd9x
pushd "%OUT%" || goto fail
> vxd9x.lnk echo format windows vxd dynamic
>> vxd9x.lnk echo name PLAT.VXD
>> vxd9x.lnk echo option nodefaultlibs, quiet, offset=0, map=vxd9x.map
call :runtime_library vxd9x.lnk || (popd & goto fail)
>> vxd9x.lnk echo option description 'PLAT platform driver for Windows 95/98/ME'
>> vxd9x.lnk echo segment _LTEXT preload nondiscardable
>> vxd9x.lnk echo segment _LDATA preload nondiscardable
>> vxd9x.lnk echo export WINCORE_DDB.1
>> vxd9x.lnk echo file vxd\vxdent9x.obj
for %%F in (winlib pci acpi acpigpio i2c i2cif dwi2c gpio i2c_result corent hostopt platvxd pnp pnpin pnpboot) do (
  >> vxd9x.lnk echo file vxd\%%F9x.obj
)
if defined PROBE_DEFINE >> vxd9x.lnk echo file vxd\devnode_probe9x.obj
wlink @vxd9x.lnk || goto vxd9x_failed
python "%ROOT%\src\common\winusb9x\fixvxd.py" PLAT.VXD --version-resource platver9x.res || goto vxd9x_failed
python -B "%SRC%test\vxdversion.py" --step-a --client-free --map vxd9x.map PLAT.VXD || goto vxd9x_failed
python -B "%SRC%test\linkcheck.py" --step-b --self-test vxd9x.map || goto vxd9x_failed
echo Client-free VxD check passed
if not defined PROBE_DEFINE (
  python -B "%SRC%test\probecheck.py" PLAT.VXD vxd9x.map || goto vxd9x_failed
)
popd

if defined PROBE_DEFINE (
  echo Built %OUT%\PLAT.VXD - DO NOT SHIP
  exit /b 0
)
python -B "%SRC%test\capcheck.py" --candidate-manifest "%OUT%" || goto fail
echo Built %OUT%\PLATCORE.BIN, PLATDRV.SYS, PLAT.386, PLAT.VXD
exit /b 0

:vxd9x_failed
if exist PLAT.VXD del /f /q PLAT.VXD
if exist PLAT.VXD echo Could not remove rejected image "%OUT%\PLAT.VXD".
popd
goto fail

:probe_output
set "PROBE_DEFINE=-DPLAT_TEST_DEVNODE_PROBE"
rem Verify the full destination and its ancestors before any probe writes.
python -B "%SRC%test\probepath.py" "%OUT%" "%OUT%\probe" || goto fail
set "OUT=%OUT%\probe"
if not exist "%OUT%" mkdir "%OUT%" || goto fail
pushd "%OUT%" || goto fail
> "DO-NOT-SHIP.txt" echo Test-only devnode probe for Windows 98 SE and Me. DO NOT SHIP.
if errorlevel 1 (popd & goto fail)
popd
if exist "%OUT%\PLAT.VXD" del "%OUT%\PLAT.VXD" || goto fail
goto vxd_objects

:runtime_library
rem Expand the library path after shell metacharacter parsing.
setlocal EnableDelayedExpansion
>> %1 echo library '!WATCOM!\lib386\dos\clib3r.lib'
exit /b %errorlevel%

:nowatcom
echo Required build kit not found.
exit /b 1
:nonasm
echo Required assembly kit not found.
exit /b 1
:fail
echo Build failed
exit /b 1
