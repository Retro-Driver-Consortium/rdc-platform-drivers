@echo off
rem build-win.cmd
rem Builds PLATINST.EXE and PLATUNIN.EXE into out\host\9x\.

setlocal EnableExtensions DisableDelayedExpansion
set SRC=%~dp0
for %%I in ("%~dp0..\..\..") do set ROOT=%%~fI
set INC=%SRC%inc
if "%WATCOM%"=="" set WATCOM=%ROOT%\tools\watcom
if not exist "%WATCOM%\h" goto nowatcom
set PATH=%WATCOM%\binnt64;%WATCOM%\binnt;%PATH%
set INCLUDE=%WATCOM%\h

set OUT=%ROOT%\out\host\9x
if not exist "%OUT%" mkdir "%OUT%" || goto fail
if exist "%OUT%\PLATINST.EXE" del "%OUT%\PLATINST.EXE"
if exist "%OUT%\PLATUNIN.EXE" del "%OUT%\PLATUNIN.EXE"

rem Remove stale outputs from before the pointer drivers moved to winhid.
if exist "%OUT%\PLATMOU.DRV" del "%OUT%\PLATMOU.DRV"
if exist "%OUT%\PLATMO12.DRV" del "%OUT%\PLATMO12.DRV"
if exist "%OUT%\PLATWHL.EXE" del "%OUT%\PLATWHL.EXE"

rem ---- PLATINST.EXE and PLATUNIN.EXE: the installer (winsetup.c) ----
set S1=%ROOT%\src\common\setup
python -B "%SRC%setup\retired.py" "%SRC%setup\retired-files.txt" "%OUT%\retired.inc" || goto fail
set DF=-q -ml -bt=dos -ox -s -wx -I"%INC%" -I"%S1%" -I"%OUT%"
wcc %DF% -fo="%OUT%\retiredsha.obj" "%SRC%setup\sha256.c" || goto fail
wcc %DF% -fo="%OUT%\platinst.obj" "%SRC%setup\winsetup.c" || goto fail
wcc %DF% -DUNINST -fo="%OUT%\platunin.obj" "%SRC%setup\winsetup.c" || goto fail
pushd "%OUT%"
wlink system dos name PLATINST.EXE file platinst.obj option quiet, stack=12288 file retiredsha.obj || (popd & goto fail)
wlink system dos name PLATUNIN.EXE file platunin.obj option quiet, stack=12288 file retiredsha.obj || (popd & goto fail)
popd

echo Built PLATINST.EXE and PLATUNIN.EXE in %OUT%
exit /b 0

:nowatcom
echo Required build kit not found.
exit /b 1
:fail
echo Build failed
exit /b 1
