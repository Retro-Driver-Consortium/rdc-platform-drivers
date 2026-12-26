@echo off
rem build.cmd
rem
rem Builds WIN4G.VXD, the static VxD for Windows 95, 98 and ME that moves
rem PCI resources above 4 GB below 4 GB, into out\pci\win4g\. The steps are
rem WINUSB's build.sh for WIN4G.VXD: Open Watcom 2 wcc386 and wlink, NASM,
rem then fixvxd.py on the image.
rem
rem Toolchains: %WATCOM% (Open Watcom 2, with binnt64 or binnt and h) and
rem %NASM% (the folder holding nasm.exe); unset, they default to
rem tools\watcom and tools\nasm in this repository. Python 3 must be on PATH.

setlocal EnableExtensions
set SRC=%~dp0
for %%I in ("%~dp0..\..\..") do set ROOT=%%~fI
set COMMON=%ROOT%\src\common\winusb9x
if "%WATCOM%"=="" set WATCOM=%ROOT%\tools\watcom
if "%NASM%"=="" set NASM=%ROOT%\tools\nasm
if not exist "%WATCOM%\h" goto nowatcom
if not exist "%NASM%\nasm.exe" goto nonasm
set PATH=%WATCOM%\binnt64;%WATCOM%\binnt;%PATH%
set INCLUDE=%WATCOM%\h

set OUT=%ROOT%\out\pci\win4g
if not exist "%OUT%" mkdir "%OUT%" || goto fail
if exist "%OUT%\WIN4G.VXD" del "%OUT%\WIN4G.VXD"
if exist "%OUT%\*.obj" del "%OUT%\*.obj"

set CF=-q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei -nt=_LTEXT -nc=CODE -DPLAT_ACPI_IDS_PUBLISHED=0 -I"%COMMON%" -I"%ROOT%\include"
for %%F in (winlib pci acpi) do (
  wcc386 %CF% -fo="%OUT%\%%F.obj" "%COMMON%\%%F.c" || goto fail
)
wcc386 %CF% -fo="%OUT%\w4gplat.obj" "%SRC%w4gplat.c" || goto fail
"%NASM%\nasm.exe" -f obj -I"%COMMON%\\" -o "%OUT%\win4g.obj" "%SRC%win4g.asm" || goto fail

pushd "%OUT%"
> win4g.lnk echo format windows vxd
>> win4g.lnk echo name WIN4G.VXD
>> win4g.lnk echo option nodefaultlibs, quiet, offset=0, map=win4g.map
>> win4g.lnk echo option description 'WIN4G moves PCI resources above 4G below 4G'
>> win4g.lnk echo segment _LTEXT preload nondiscardable
>> win4g.lnk echo segment _LDATA preload nondiscardable
>> win4g.lnk echo export WIN4G_DDB.1
>> win4g.lnk echo file win4g.obj, w4gplat.obj, winlib.obj, pci.obj, acpi.obj
wlink @win4g.lnk || (popd & goto fail)
python "%COMMON%\fixvxd.py" WIN4G.VXD || (popd & goto fail)
popd
echo Built %OUT%\WIN4G.VXD
exit /b 0

:nowatcom
echo Open Watcom not found at %WATCOM% (set WATCOM)
exit /b 1
:nonasm
echo nasm.exe not found in %NASM% (set NASM)
exit /b 1
:fail
echo Build failed
exit /b 1
