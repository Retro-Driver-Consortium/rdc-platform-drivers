
@echo off
rem Run the host and DOS fixtures and the 16-bit Windows compile check.
setlocal EnableExtensions DisableDelayedExpansion
set "SRC=%~dp0"
for %%I in ("%SRC%..") do set "SETUP=%%~fI"
for %%I in ("%SRC%..\..\..\..") do set "ROOT=%%~fI"
if not defined WATCOM set "WATCOM=E:\rdc-usb-scratch\kits\watcom"
set "PATH=%WATCOM%\binnt64;%WATCOM%\binnt;%PATH%"
set "INCLUDE=%WATCOM%\h"
if not exist "%INCLUDE%" goto nokit
if not exist "%WATCOM%\lib286\dos\clibl.lib" goto nokit

set "OUT=%ROOT%\out\setup-s1"
if not exist "%OUT%" mkdir "%OUT%" || exit /b 2
pushd "%OUT%" || exit /b 2
set "TMP=%OUT%"
set "TEMP=%OUT%"

wcl386 -bt=nt -q -za -wx -we -fe=ts1.exe -I"%SETUP%" "%SRC%ts1.c" "%SETUP%\command.c" "%SETUP%\result.c" "%SETUP%\plan.c" "%SETUP%\pairing.c" "%SETUP%\journal.c" "%SRC%tj1.c" "%SRC%fakesio.c"
if errorlevel 1 goto error
echo 32-bit host
"%OUT%\ts1.exe" > ts1host.log
set "HOST_RESULT=%errorlevel%"
type ts1host.log

wcl -bt=dos -ml -zt256 -q -za -wx -we -fe=ts1dos.exe -I"%SETUP%" "%SRC%ts1.c" "%SETUP%\command.c" "%SETUP%\result.c" "%SETUP%\plan.c" "%SETUP%\pairing.c" "%SETUP%\journal.c" "%SRC%tj1.c" "%SRC%fakesio.c"
if errorlevel 1 goto error
if exist ts1dos.log del ts1dos.log
if exist ts1dos.rc del ts1dos.rc
if exist ts1dos.log goto error
if exist ts1dos.rc goto error

>runts1.bat (
    echo @echo off
    echo if not exist ts1dos.exe goto missing
    echo ts1dos.exe ^> ts1dos.log
    echo if errorlevel 1 goto failed
    echo ^>ts1dos.rc echo 0
    echo exit
    echo :failed
    echo ^>ts1dos.rc echo 1
    echo exit
    echo :missing
    echo exit
)

set "SDL_VIDEODRIVER=dummy"
powershell.exe -NoProfile -NonInteractive -Command ^
    "$ErrorActionPreference = 'Stop';" ^
    "$exe = $env:S1_DOSBOX_X;" ^
    "if (!$exe) { $exe = (Get-Command dosbox-x.exe -CommandType Application -ErrorAction SilentlyContinue).Source }" ^
    "if (!$exe -or !(Test-Path -LiteralPath $exe -PathType Leaf)) { Write-Host 'Required DOSBox-X kit not found.'; exit 3 }" ^
    "$exe = (Resolve-Path -LiteralPath $exe).Path;" ^
    "$shim = [IO.Path]::ChangeExtension($exe, '.shim');" ^
    "if (Test-Path -LiteralPath $shim -PathType Leaf) {" ^
    "    $target = Get-Content -LiteralPath $shim | Where-Object { $_ -match '^path\s*=' } | Select-Object -First 1;" ^
    "    if ($target) { $exe = ($target -split '=', 2)[1].Trim().Trim([char]34) }" ^
    "}" ^
    "if (!(Test-Path -LiteralPath $exe -PathType Leaf)) { Write-Host 'Required DOSBox-X kit not found.'; exit 3 }" ^
    "$q = [char]34; $args = '-defaultconf -noautoexec -silent -nogui -set ' + $q + 'cpu cycles=max' + $q + ' -c ' + $q + 'mount c .' + $q;" ^
    "$args += ' -c c: -c runts1.bat -c exit';" ^
    "$p = Start-Process -FilePath $exe -ArgumentList $args -WindowStyle Hidden -PassThru;" ^
    "if (!$p.WaitForExit(30000)) { $p.Kill(); $p.WaitForExit(); throw 'DOSBox-X timed out.' }" ^
    "if ($p.ExitCode) { exit 1 }"
if errorlevel 3 goto missing_dosbox
if errorlevel 1 goto error
if not exist ts1dos.log goto error
if not exist ts1dos.rc goto error

echo 16-bit DOS
type ts1dos.log
set "DOS_RESULT="
set /p "DOS_RESULT="<ts1dos.rc
if "%DOS_RESULT%"=="1" goto failed
if not "%DOS_RESULT%"=="0" goto error
findstr /b /c:"golden " ts1host.log > golden32.log || goto error
findstr /b /c:"golden " ts1dos.log > golden16.log || goto error
fc /l golden32.log golden16.log >nul || goto error
echo 16-bit Windows compile
wcl -c -bt=windows -ml -zw -za -wx -we -q -I"%SETUP%" "%SETUP%\command.c" "%SETUP%\result.c" "%SETUP%\plan.c" "%SETUP%\pairing.c" "%SETUP%\journal.c"
if errorlevel 1 goto error
popd
exit /b %HOST_RESULT%

:missing_dosbox
popd
exit /b 2

:failed
popd
exit /b 1

:error
popd
rem DRAFT host diagnostic.
echo S1 build or emulator run failed.
exit /b 2

:nokit
rem DRAFT host diagnostic.
echo Required Open Watcom kit not found.
exit /b 2
