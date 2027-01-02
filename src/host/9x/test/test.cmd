@echo off
rem test.cmd [snapshot core\usb.h] - builds and runs the host unit tests on the
rem build machine. t_host.c tests the HID mouse report descriptor and option
rem parser; tvxdlife.c tests the VxD lifecycle and the Have Disk PRE round trip.
rem contract.c checks the header contract (record 0001, section 9), treating
rem warnings as errors. Supply
rem the snapshot header as the first argument to also compare its declarations
rem line by line. See build.cmd for the build environment.

setlocal EnableExtensions DisableDelayedExpansion
set SRC=%~dp0
if "%~1"=="--setup-s2" goto setup_s2
for %%I in ("%~dp0..") do set HOST=%%~fI
for %%I in ("%~dp0..\..\..\..") do set ROOT=%%~fI
set COMMON=%ROOT%\src\common\winusb9x
set CORE=%HOST%\core
set INC=%HOST%\inc
set VXD=%HOST%\vxd
set I2C=%ROOT%\src\i2c\i2chid
set I2C_RESULT=%ROOT%\src\common\i2c
set SMBUS=%ROOT%\src\smbus\smbtp
set PS2TP=%ROOT%\src\input\ps2tp
if "%WATCOM%"=="" set WATCOM=%ROOT%\tools\watcom
if not exist "%WATCOM%\h" goto nowatcom
set "PATH=%WATCOM%\binnt64;%WATCOM%\binnt;%PATH%"
set "INCLUDE=%WATCOM%\h"

if "%NASM%"=="" set NASM=%ROOT%\tools\nasm
if not exist "%NASM%\nasm.exe" goto nonasm

set "PLAT_ASM_SWITCH="
for /f %%I in ('python -B "%SRC%capcheck.py" --asm-switch') do set "PLAT_ASM_SWITCH=-DPLAT_I2C_SUFFIX_PUBLISHED=%%I"
if not defined PLAT_ASM_SWITCH goto fail
set "PLAT_ASM_IDENT="
for /f %%I in ('python -B "%SRC%capcheck.py" --asm-ident-switch') do set "PLAT_ASM_IDENT=-DPLAT_ACPI_IDS_PUBLISHED=%%I"
if not defined PLAT_ASM_IDENT goto fail
set "PLAT_ASM_SWITCH=%PLAT_ASM_SWITCH% %PLAT_ASM_IDENT%"

rem ---- the DOS and VxD capability marker contract ----
python -B "%SRC%capcheck.py" --self-test || goto fail
python -B "%SRC%statecheck.py" || goto fail

set OUT=%ROOT%\out\host\9x
if not exist "%OUT%" mkdir "%OUT%" || goto fail

rem ---- guard the entire test-only build destination ----
python -B "%SRC%tprobepath.py" "%OUT%" || goto fail

rem ---- the DOS I2C translation unit excludes private HID client code ----
python -B "%SRC%dosclient.py" --self-test "%OUT%" || goto fail

rem ---- the release VxD excludes the probe; the actual probe image and map fail ----
call "%HOST%\build.cmd" || goto fail
python -B "%SRC%clientfree.py" "%OUT%" || goto fail
rem Rebuild the prefix and suffix-only DOS provider variants.
call :link_dos_variant prefix 0 || goto fail
call :link_dos_variant suffix 1 || goto fail
"%NASM%\nasm.exe" -DPLAT_NO_INTREE_I2C -DPLAT_I2C_SUFFIX_PUBLISHED=1 -DPLAT_ACPI_IDS_PUBLISHED=0 -f bin -DPKG_PLAT -I"%HOST%\dos" -I"%INC%" -o "%OUT%\suffix-driver.sys" "%HOST%\dos\winstor.asm" || goto fail
python -B "%SRC%capcheck.py" --built-pair "%OUT%" --self-test || goto fail
python -B "%SRC%linkcheck.py" --step-b --self-test "%OUT%\vxd9x.map" || goto fail
python -B "%SRC%linkcheck.py" --step-b-386 --self-test "%OUT%\vxd.map" || goto fail
python -B "%SRC%linkcheck.py" --pci-baseline "%OUT%\core.map" "%OUT%\vxd.map" "%OUT%\vxd9x.map" || goto fail
python -B "%SRC%probecheck.py" "%OUT%\PLAT.VXD" "%OUT%\vxd9x.map" --self-test || goto fail
python -B "%SRC%probecheck.py" "%OUT%\PLAT.VXD"
if not "%errorlevel%"=="2" goto fail
call "%HOST%\build-probe.cmd" || goto fail
python -B "%SRC%probecheck.py" "%OUT%\probe\PLAT.VXD" "%OUT%\vxd9x.map"
if not "%errorlevel%"=="1" goto fail
python -B "%SRC%probecheck.py" "%OUT%\PLAT.VXD" "%OUT%\probe\vxd9x.map"
if not "%errorlevel%"=="1" goto fail
echo Probe check: accepted the release and rejected the test image and map

if exist "%OUT%\t_host.exe" del "%OUT%\t_host.exe"
if exist "%OUT%\contract.obj" del "%OUT%\contract.obj"

rem ---- the HID mouse and option parser unit tests ----
pushd "%OUT%"
wcl386 -bt=nt -q -I"%CORE%" -I"%INC%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -I"%I2C_RESULT%" -I"%SMBUS%" -I"%PS2TP%" "%SRC%t_host.c" || (popd & goto fail)
popd
"%OUT%\t_host.exe" || goto fail

rem ---- the DOS core's 64-bit arithmetic against the compiler's ----
pushd "%OUT%"
wcl386 -bt=nt -q -wx -we -I"%CORE%" -I"%COMMON%" -I"%ROOT%\include" "%SRC%tdiv64.c" || (popd & goto fail)
popd
"%OUT%\tdiv64.exe" || goto fail

rem ---- the PCI address port is left as it was ----
pushd "%OUT%"
wcl386 -bt=nt -q -wx -we -DPLAT_DOS_HOST_TEST -I"%CORE%" -I"%COMMON%" -I"%ROOT%\include" "%SRC%tpciport.c" || (popd & goto fail)
popd
"%OUT%\tpciport.exe" || goto fail

rem ---- client-free DOS entry points and resident contracts ----
if not exist "%OUT%\doscf" mkdir "%OUT%\doscf" || goto fail
pushd "%OUT%\doscf" || goto fail
wcl386 -bt=nt -q -wx -we -DPLAT_DOS_HOST_TEST -DPLAT_DOS_CORE -DPLAT_NO_INTREE_I2C -DNO_SMBUS -I"%CORE%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -I"%I2C_RESULT%" "%SRC%tdoscf.c" "%HOST%\dos\platdos.c" "%CORE%\corent.c" "%CORE%\evring.c" "%CORE%\hostopt.c" || (popd & goto fail)
popd
"%OUT%\doscf\tdoscf.exe" || goto fail

call "%SRC%run.cmd" --dos-client-free || goto fail

rem ---- Windows setup helpers and offline PS/2 import fixtures ----
if not exist "%OUT%\winfix" mkdir "%OUT%\winfix" || goto fail
pushd "%OUT%\winfix" || goto fail
wcl386 -q -bt=nt -ox -s -wx "%SRC%winfix.c" || (popd & goto fail)
"%OUT%\winfix\winfix.exe" || (popd & goto fail)
popd

python -B "%SRC%setupcheck.py" "%OUT%\setupcheck" || goto fail
python -B "%SRC%pointercheck.py" "%ROOT%\out\p" || goto fail

rem ---- the DOS event ring writer, reader handshake and C/asm layout ----
pushd "%OUT%"
wcl386 -bt=nt -q -wx -we -I"%CORE%" -I"%COMMON%" -I"%ROOT%\include" "%SRC%tring.c" "%CORE%\evring.c" || (popd & goto fail)
wcl -bt=dos -mc -q -wx -we -fe=tring16.exe -fo=*16.obj -I"%CORE%" -I"%COMMON%" -I"%ROOT%\include" "%SRC%tring.c" "%CORE%\evring.c" || (popd & goto fail)
popd
echo Built 16-bit DOS ring reader tring16.exe (Watcom compact model)
"%OUT%\tring.exe" || goto fail
python -B "%SRC%ringcheck.py" "%OUT%\tring.exe" --self-test || goto fail

rem ---- the fixed-address DOS module loader and shared /M: parser ----
pushd "%OUT%"
call :test_module 1 0x30000000 0 || (popd & goto fail)
call :test_module 2 0x30010000 1 || (popd & goto fail)
"%NASM%\nasm.exe" -f obj -I"%HOST%\dos" -o tmodopts.obj "%SRC%tmodopts.asm" || (popd & goto fail)
wcl386 -bt=nt -q -wx -we -fe=tmodload.exe -I"%WATCOM%\h\nt" -I"%CORE%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -I"%I2C_RESULT%" "%SRC%tmodload.c" "%CORE%\modload.c" "%CORE%\evring.c" tmodopts.obj "%I2C_RESULT%\i2c_result.c" || (popd & goto fail)
python -B "%SRC%modtest.py" --dos-modules "%OUT%" || (popd & goto fail)
popd

python -B "%SRC%modtest.py" --identity-fixtures || goto fail
set "PLAT_ROUTE_FIXTURES=%OUT%\test"

rem ---- the 9x VxD lifecycle, legacy backup recovery and restore API ----
if exist "%OUT%\tvxdlife.exe" del "%OUT%\tvxdlife.exe"
if exist "%OUT%\tvxdlife.obj" del "%OUT%\tvxdlife.obj"
pushd "%VXD%"
"%NASM%\nasm.exe" %PLAT_ASM_SWITCH% -f obj -DTEST_VXD_ENTRY -DWIN9X -DPLAT_NO_INTREE_I2C -o "%OUT%\tvxdent.obj" vxdent.asm || (popd & goto fail)
popd
pushd "%OUT%"
wcl386 -bt=nt -q -DWIN9X -DPLAT_NO_INTREE_I2C -I"%CORE%" -I"%VXD%" -I"%INC%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -I"%I2C_RESULT%" -I"%SMBUS%" -I"%PS2TP%" "%SRC%tvxdlife.c" "%SRC%thavedisk.c" "%ROOT%\include\plat_i2c_validate.c" tvxdent.obj "%I2C_RESULT%\i2c_result.c" || (popd & goto fail)
popd
"%OUT%\tvxdlife.exe" || goto fail
pushd "%OUT%"
"%OUT%\tvxdlife.exe" "%SRC%fixtures\98se-hd-r7-enum.reg" "%SRC%fixtures\98se-hd-r7-class-mouse.reg" || (popd & goto fail)
popd

rem ---- a static load: is there an I2C controller for it ----
pushd "%OUT%"
wcl386 -bt=nt -q -wx -we -DWIN9X -DPLAT_NO_INTREE_I2C -I"%CORE%" -I"%VXD%" -I"%INC%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -I"%I2C_RESULT%" "%SRC%tpnpboot.c" || (popd & goto fail)
popd
"%OUT%\tpnpboot.exe" || goto fail

rem ---- Windows 3.x bus services, owner lifecycle and poll recovery ----
pushd "%VXD%"
"%NASM%\nasm.exe" %PLAT_ASM_SWITCH% -f obj -DTEST_VXD_ENTRY -DPLAT_NO_INTREE_I2C -o "%OUT%\tvxdent31.obj" vxdent.asm || (popd & goto fail)
popd
pushd "%OUT%"
wcc386 -bt=nt -q -DPLAT_NO_INTREE_I2C -fo=tvxdlife31.obj -I"%CORE%" -I"%VXD%" -I"%INC%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -I"%I2C_RESULT%" -I"%SMBUS%" -I"%PS2TP%" "%SRC%tvxdlife.c" || (popd & goto fail)
wcl386 -bt=nt -q -fe=tvxdlife31.exe -I"%ROOT%\include" tvxdlife31.obj tvxdent31.obj "%SRC%t386map.c" -I"%WATCOM%\h\nt" "%ROOT%\include\plat_i2c_validate.c" "%I2C_RESULT%\i2c_result.c" || (popd & goto fail)
popd
"%OUT%\tvxdlife31.exe" || goto fail

rem ---- the core's PCI handover, ring capability gate and resume ----
pushd "%OUT%"
rem Link the real DOS entry point. The fixture models time and pointer output.
wcc386 -bt=nt -q -DPLAT_DOS_HOST_TEST -DPLAT_DOS_CORE -DPLAT_NO_INTREE_I2C -DNO_SMBUS -Dplat_mode=dos_plat_mode -Dplat_ms=dos_plat_ms -Dplat_rm=dos_plat_rm -Dplat_mouse=dos_plat_mouse -Dplat_mouse_abs=dos_plat_mouse_abs -I"%CORE%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -fo=tcore-dos.obj "%HOST%\dos\platdos.c" || (popd & goto fail)
wcl386 -bt=nt -q -I"%CORE%" -I"%INC%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -I"%I2C_RESULT%" "%SRC%tcorei2c.c" "%CORE%\evring.c" "%I2C_RESULT%\i2c_result.c" "%CORE%\modload.c" "%ROOT%\include\plat_i2c_validate.c" tcore-dos.obj || (popd & goto fail)
wcl386 -bt=nt -q -DPLAT_NO_INTREE_I2C -fe=tcorei2c9x.exe -I"%CORE%" -I"%INC%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -I"%I2C_RESULT%" "%SRC%tcorei2c.c" "%CORE%\evring.c" "%I2C_RESULT%\i2c_result.c" "%CORE%\modload.c" "%ROOT%\include\plat_i2c_validate.c" tcore-dos.obj || (popd & goto fail)
popd
"%OUT%\tcorei2c.exe" || goto fail
"%OUT%\tcorei2c9x.exe" || goto fail

rem ---- the I2C owner, resolver and foreign interface module tests ----
python -B "%SRC%modtest.py" --owners || goto fail

rem ---- the class 11h id list of dwi2c.c against the NT list and the INF ----
python -B "%SRC%..\..\..\i2c\i2chid\test\checklpssids.py" "%SRC%..\inf\PLATDEV.INF" || goto fail

rem ---- the header contract (record 0001, section 9) ----
pushd "%OUT%" || goto fail
wcc386 -q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei -I"%CORE%" -I"%VXD%" -I"%COMMON%" -I"%ROOT%\include" -fo="%OUT%\contract.obj" "%SRC%contract.c" || (popd & goto fail)
popd
if "%~1"=="" (
    python "%SRC%hdrcheck.py" || goto fail
    echo Header comparison skipped because no snapshot header path was supplied.
) else (
    python "%SRC%hdrcheck.py" "%~1" || goto fail
)

rem ---- compile the DOS and Windows 3.x probes for later guest runs ----
call "%SRC%guest\build.cmd" || goto fail

echo Pre-existing 9x host suite passed.
call "%SRC%run.cmd" --step-a
if errorlevel 1 exit /b %errorlevel%
:setup_s2
call "%SRC%run.cmd" --setup-s2
exit /b %errorlevel%

:link_dos_variant
wcc386 -q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei -DPLAT_NO_INTREE_I2C -DPLAT_I2C_SUFFIX_PUBLISHED=%2 -DPLAT_ACPI_IDS_PUBLISHED=0 -I"%CORE%" -I"%INC%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -I"%I2C_RESULT%" -I"%SMBUS%" -I"%PS2TP%" -fo="%OUT%\%1-acpi.obj" "%COMMON%\acpi.c" || exit /b 1
wcc386 -q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei -DPLAT_NO_INTREE_I2C -DPLAT_I2C_SUFFIX_PUBLISHED=%2 -DPLAT_ACPI_IDS_PUBLISHED=0 -I"%CORE%" -I"%INC%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -I"%I2C_RESULT%" -I"%SMBUS%" -I"%PS2TP%" -fo="%OUT%\%1-i2cif.obj" "%I2C%\i2cif.c" || exit /b 1
wcc386 -q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei -DPLAT_NO_INTREE_I2C -DPLAT_I2C_SUFFIX_PUBLISHED=%2 -DPLAT_ACPI_IDS_PUBLISHED=0 -I"%CORE%" -I"%INC%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -I"%I2C_RESULT%" -I"%SMBUS%" -I"%PS2TP%" -fo="%OUT%\%1-i2c.obj" "%I2C%\i2c.c" || exit /b 1
"%NASM%\nasm.exe" -DPLAT_NO_INTREE_I2C -DPLAT_I2C_SUFFIX_PUBLISHED=%2 -DPLAT_ACPI_IDS_PUBLISHED=0 -f obj -I"%HOST%\dos" -o "%OUT%\%1-dosent.obj" "%HOST%\dos\dosent.asm" || exit /b 1
pushd "%OUT%" || exit /b 1
> %1-core.lnk echo name %1-core.bin
>> %1-core.lnk echo option nodefaultlibs, quiet, map=%1-core.map
>> %1-core.lnk echo file %1-dosent.obj
>> %1-core.lnk echo file %1-acpi.obj
>> %1-core.lnk echo file %1-i2cif.obj
>> %1-core.lnk echo file %1-i2c.obj
findstr /v /i /c:"name PLATCORE.BIN" /c:"map=core.map" /c:"file dosent.obj" /c:"file acpi.obj" /c:"file i2cif.obj" /c:"file i2c.obj" core.lnk >> %1-core.lnk
wlink @%1-core.lnk || (popd & exit /b 1)
popd
exit /b 0

:test_module
wcc386 -q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei -I"%CORE%" -I"%COMMON%" -I"%ROOT%\include" -I"%I2C%" -I"%I2C_RESULT%" -dTEST_MODULE=%1 -fo=tmod%1.obj "%SRC%tmod.c" || exit /b 1
"%NASM%\nasm.exe" -f obj -DTEST_BASE=%2 -DTEST_IF_MINOR=%3 -o tmodhdr%1.obj "%SRC%tmodhdr.asm" || exit /b 1
> tmod%1.lnk echo format raw bin
>> tmod%1.lnk echo name tmod%1.mod
>> tmod%1.lnk echo option offset=%2, nodefaultlibs, quiet
>> tmod%1.lnk echo disable 1014, 1023
>> tmod%1.lnk echo order clname CODE segment _HDR clname DATA clname ZZEND
>> tmod%1.lnk echo file tmodhdr%1.obj,tmod%1.obj
wlink @tmod%1.lnk
exit /b %errorlevel%

:nowatcom
echo Required build kit not found.
exit /b 1
:nonasm
echo Required assembly kit not found.
exit /b 1
:fail
echo Tests failed
exit /b 1
