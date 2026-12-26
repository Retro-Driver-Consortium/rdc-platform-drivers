@echo off
rem Build the test-only DOS and Windows 3.x guest probes. No guest is run.
setlocal EnableExtensions DisableDelayedExpansion
set "SRC=%~dp0"
for %%I in ("%SRC%..\..\..\..\..") do set "ROOT=%%~fI"
set "COMMON=%ROOT%\src\common\winusb9x"
set "INC=%ROOT%\src\host\9x\inc"
set "OUT=%ROOT%\out\host\9x\guest"
if "%WATCOM%"=="" set "WATCOM=%ROOT%\tools\watcom"
if "%NASM%"=="" set "NASM=%ROOT%\tools\nasm"
if not exist "%WATCOM%\h" goto nokit
if not exist "%NASM%\nasm.exe" goto nokit
set "PATH=%WATCOM%\binnt64;%WATCOM%\binnt;%PATH%"

if not exist "%OUT%" mkdir "%OUT%" || goto fail
"%NASM%\nasm.exe" -w+error -f obj -I"%COMMON%" -I"%INC%" -o "%OUT%\pres3x.obj" "%SRC%pres3x.asm" || goto fail
"%NASM%\nasm.exe" -w+error -f bin -I"%INC%" -o "%OUT%\PRES1684.COM" "%SRC%pres1684.asm" || goto fail
"%NASM%\nasm.exe" -w+error -f bin -o "%OUT%\RINGPROBE.COM" "%SRC%ringprobe.asm" || goto fail

pushd "%OUT%" || goto fail
> pres3x.lnk echo format windows vxd
>> pres3x.lnk echo name PRES3X.386
>> pres3x.lnk echo option nodefaultlibs, quiet, offset=0, map=pres3x.map
>> pres3x.lnk echo option description 'Test-only Windows 3.x presence probe'
>> pres3x.lnk echo segment _LTEXT preload nondiscardable
>> pres3x.lnk echo segment _LDATA preload nondiscardable
>> pres3x.lnk echo export PRES3X_DDB.1
>> pres3x.lnk echo file pres3x.obj
wlink @pres3x.lnk || (popd & goto fail)
python -B "%COMMON%\fixvxd.py" PRES3X.386 || (popd & goto fail)
popd

echo Built test-only PRES3X.386, PRES1684.COM and RINGPROBE.COM in %OUT%
exit /b 0

:nokit
echo Required guest build kit not found.
exit /b 1
:fail
echo Guest probe build failed.
exit /b 1
