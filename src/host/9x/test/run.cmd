@echo off
rem run.cmd
rem
rem Run the Step A gates on the test.cmd outputs, or build and run winfix.

setlocal EnableExtensions DisableDelayedExpansion
set SRC=%~dp0
for %%I in ("%~dp0..\..\..\..") do set ROOT=%%~fI
set OUT=%ROOT%\out\host\9x
if "%~1"=="--setup-s2" goto setup_s2
if "%~1"=="--step-a" goto step_a
if "%~1"=="--dos-client-free" goto dos_client_free
if "%WATCOM%"=="" set WATCOM=%ROOT%\tools\watcom
if not exist "%WATCOM%\h" goto nowatcom
set PATH=%WATCOM%\binnt64;%WATCOM%\binnt;%PATH%
set INCLUDE=%WATCOM%\h

if not exist "%OUT%\winfix" mkdir "%OUT%\winfix" || goto fail
pushd "%OUT%\winfix" || goto fail
wcl386 -q -bt=nt -ox -s -wx "%SRC%winfix.c" || (popd & goto fail)
".\winfix.exe"
set RC=%ERRORLEVEL%
del ".\winfix.exe"
del ".\winfix.obj"
popd
exit /b %RC%

:setup_s2
call "%SRC%setup-s2.cmd"
exit /b %errorlevel%

:dos_client_free
if "%WATCOM%"=="" set WATCOM=%ROOT%\tools\watcom
if not exist "%WATCOM%\h" goto nowatcom
set "PATH=%WATCOM%\binnt64;%WATCOM%\binnt;%PATH%"
set "INCLUDE=%WATCOM%\h"
python -B "%SRC%dosclient.py" --self-test "%OUT%" || exit /b 1
python -B "%SRC%ioscan.py" --self-test || exit /b 1
python -B "%SRC%isrchain.py" --self-test "%OUT%\PLATDRV.SYS" || exit /b 1
python -B "%SRC%rstunhook.py" || exit /b 1
python -B "%SRC%initfits.py" || exit /b 1
python -B "%SRC%ctlblock.py" --self-test "%OUT%\PLATDRV.SYS" || exit /b 1
python -B "%SRC%dosresident.py" --self-test "%OUT%\PLATDRV.SYS" --core "%OUT%\PLATCORE.BIN" || exit /b 1
python -B "%SRC%linkcheck.py" --dos-client-free --self-test "%OUT%\core.map" "%OUT%\prefix-core.map" "%OUT%\suffix-core.map" || exit /b 1
exit /b 0

:step_a
set STEP_A_FAILED=0
pushd "%OUT%" || goto fail
python -B "%SRC%capcheck.py" --step-a --self-test --built-pair "%OUT%" || set STEP_A_FAILED=1
python -B "%SRC%vxdversion.py" --client-free --self-test --map "%OUT%\vxd9x.map" "%OUT%\PLAT.VXD" || set STEP_A_FAILED=1
python -B "%SRC%vxdversion.py" --client-free --self-test --map "%OUT%\vxd.map" "%OUT%\PLAT.386" || set STEP_A_FAILED=1
python -B "%SRC%linkcheck.py" --step-b --self-test "%OUT%\vxd9x.map" || set STEP_A_FAILED=1
python -B "%SRC%linkcheck.py" --step-b-386 --self-test "%OUT%\vxd.map" || set STEP_A_FAILED=1
for %%S in (poll-stall-active-priority poll-stall-active-appy poll-stall-race poll-close-priority poll-close-appy exit-stalled-appy poll-deferred-kernel32 poll-deferred-power poll-deferred-critical poll-lost-timer poll-dos-vm poll-shutdown poll-vm-terminate) do (
    "%OUT%\tvxdlife.exe" --client-free-poll %%S || set STEP_A_FAILED=1
)
for %%S in (live empty) do (
    "%OUT%\tvxdlife.exe" --firmware-%%S || set STEP_A_FAILED=1
)
popd
exit /b %STEP_A_FAILED%

:nowatcom
echo Required build kit not found.
exit /b 1
:fail
echo Test build failed
exit /b 1
