@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "SRC=%~dp0"
for %%I in ("%SRC%..\setup") do set "S2=%%~fI"
for %%I in ("%SRC%..\..\..\common\setup") do set "S1=%%~fI"
for %%I in ("%SRC%..\..\..\..") do set "ROOT=%%~fI"
set "OUT=%ROOT%\out\host\9x\setup-s2"
if not defined WATCOM set "WATCOM=E:\rdc-usb-scratch\kits\watcom"
set "PATH=%WATCOM%\binnt64;%WATCOM%\binnt;%PATH%"
set "INCLUDE=%WATCOM%\h"
for %%I in ("%SRC%..\core") do set "CORE=%%~fI"
set "FLAGS=-q -wx -we -I"%S1%" -I"%S1%\test" -I"%S2%" -I"%CORE%" -I"%ROOT%\src\common\winusb9x" -I"%ROOT%\include""
set INPUT="%SRC%ts2pair.c" "%S2%\s2pair.c" "%S2%\s2input.c" "%S2%\s2bridge.c" "%S2%\s2stage.c" "%S2%\s2install.c" "%SRC%ts2boot.c" "%S2%\s2boot.c" "%S2%\s2early.c" ts2opts.obj hostopt.obj "%S2%\s2opts.c" "%S2%\s2move.c" "%SRC%tsetup2.c" "%SRC%fakes2.c" "%S1%\test\fakesio.c" "%S1%\command.c" "%S1%\result.c" "%S1%\journal.c" "%S1%\pairing.c" "%S2%\s2plan.c" "%S2%\s2recipe.c"
if not exist "%OUT%\win32" mkdir "%OUT%\win32" || exit /b 2
if not exist "%OUT%\dos" mkdir "%OUT%\dos" || exit /b 2

if exist "%WATCOM%\binw\dos4gw.exe" (
    if not exist "%OUT%\probe" mkdir "%OUT%\probe" || exit /b 2
    pushd "%OUT%\probe" || exit /b 2
    set "TMP=%OUT%\probe"
    set "TEMP=%OUT%\probe"
    wcl386 -bt=dos -l=dos4g %FLAGS% -fe=s2probe.exe "%S2%\s2probe.c" "%S2%\s2bridge.c" "%S2%\s2input.c" "%S1%\journal.c" || goto fail
    popd
)
call :status_fixture || exit /b 2
pushd "%OUT%\win32" || exit /b 2
set "TMP=%CD%"
set "TEMP=%CD%"
rem The differential fixture uses the core headers with inline port-I/O definitions disabled.
wcl386 -bt=nt -ox %FLAGS% -dPLAT_DOS_HOST_TEST -c "%SRC%ts2opts.c" "%CORE%\hostopt.c" || goto fail
wcl386 -bt=nt -ox %FLAGS% -I"%WATCOM%\h\nt" -dS2_NATIVE_WIN_VERSION -c "%S2%\s2verwin.c" || goto fail
wcl386 -bt=nt -ox %FLAGS% -dS2_PROBE_TEST -c "%S2%\s2probe.c" || goto fail
wcl386 -bt=nt -ox %FLAGS% -za -fe=ts2.exe %INPUT% s2verwin.obj s2probe.obj || goto fail
".\ts2.exe" > result.log
set "HOST_RESULT=%errorlevel%"
findstr /v /b /c:"golden bytes" /c:"golden mixed bytes" /c:"golden boot bytes" /c:"golden publication bytes" /c:"golden pair bytes" /c:"golden route bytes" result.log
popd

pushd "%OUT%\dos" || exit /b 2
set "TMP=%CD%"
set "TEMP=%CD%"
set "DOS_FLAGS=-bt=dos -ml -zt256 -obmilr -k12288 %FLAGS%"
set COMMON="%S1%\command.c" "%S1%\result.c" "%S1%\journal.c" "%S1%\pairing.c" "%S2%\s2plan.c" "%S2%\s2recipe.c"
set ADAPTERS="%S2%\s2pair.c" "%S2%\s2input.c" "%S2%\s2bridge.c" "%S2%\s2stage.c" "%S2%\s2opts.c" "%S2%\s2move.c" "%S2%\s2boot.c" "%S2%\s2install.c" "%S2%\s2verwin.c" "%S2%\s2early.c"
set MODEL="%SRC%fakes2.c" "%S1%\test\fakesio.c"
rem Keep every DOS fixture on the installer and uninstaller stack budget.
findstr /l /c:"name PLATINST.EXE file platinst.obj option quiet, stack=12288 " "%SRC%..\build-win.cmd" >nul || goto fail
findstr /l /c:"name PLATUNIN.EXE file platunin.obj option quiet, stack=12288 " "%SRC%..\build-win.cmd" >nul || goto fail
rem The pair image also carries the recipe-size boundary buffers.
wcl %DOS_FLAGS% -za -wcd=202 -dS2_DOS_PAIR -fe=pair.exe "%SRC%tsetup2.c" "%SRC%ts2pair.c" %MODEL% %ADAPTERS% %COMMON% || goto fail
wcl %DOS_FLAGS% -za -wcd=202 -dS2_DOS_TRANSACTION -fe=trans.exe "%SRC%tsetup2.c" "%SRC%ts2boot.c" %MODEL% %ADAPTERS% %COMMON% || goto fail
rem Verify that the DOS planner was compiled with stack overflow checks.
wdis -l=stack-check.lst s2plan.obj || goto fail
findstr /r /c:"call.*__STK$" stack-check.lst >nul || (
    echo DOS planner stack checks are missing.
    goto fail
)
wcl %DOS_FLAGS% -dPLAT_DOS_HOST_TEST -c "%SRC%ts2opts.c" "%CORE%\hostopt.c" || goto fail
set SUPPORT="%SRC%tsetup2.c" "%SRC%ts2boot.c" ts2opts.obj hostopt.obj
wcl %DOS_FLAGS% -za -dS2_DOS_SUPPORT -fe=support.exe %SUPPORT% %ADAPTERS% %COMMON% || goto fail
rem A frame enters the 1,024-byte margin without writing its low slots.
wcl %DOS_FLAGS% -za -dS2_DOS_SUPPORT -dS2_STACK_MUTANT -fe=ts2m.exe %SUPPORT% %ADAPTERS% %COMMON% || goto fail

rem Guard the conventional-memory load budget before running any image.
set "DOS_IMAGE_BUDGET=560000"
for %%G in (pair trans support ts2m) do (
    if not exist %%G.exe goto fail
    for %%F in (%%G.exe) do (
        echo %%F: %%~zF bytes
        if %%~zF GTR %DOS_IMAGE_BUDGET% (
            echo %%F exceeds the %DOS_IMAGE_BUDGET%-byte DOS image budget.
            goto fail
        )
    )
)
for %%G in (pair trans support mutant) do for %%F in (%%G.log %%G.rc) do if exist %%F del %%F
for %%G in (pair trans support mutant) do for %%F in (%%G.log %%G.rc) do if exist %%F goto fail
>runs2.bat (
    echo @echo off
    for %%G in (pair trans support) do (
        echo if not exist %%G.exe exit
        echo %%G.exe ^> %%G.log
        echo if errorlevel 1 goto %%Gfail
        echo ^>%%G.rc echo 0
        echo goto %%Gdone
        echo :%%Gfail
        echo ^>%%G.rc echo 1
        echo :%%Gdone
    )
    echo if not exist ts2m.exe exit
    echo ts2m.exe ^> mutant.log
    echo if errorlevel 1 goto mfailed
    echo ^>mutant.rc echo 0
    echo exit
    echo :mfailed
    echo ^>mutant.rc echo 1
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
    "$q = [char]34; $args = '-defaultconf -noautoexec -silent -nogui -set ' + $q + 'cpu core=dynamic' + $q + ' -set ' + $q + 'cpu cycles=max' + $q + ' -c ' + $q + 'mount c .' + $q;" ^
    "$args += ' -c c: -c runs2.bat -c exit';" ^
    "$p = Start-Process -FilePath $exe -ArgumentList $args -WindowStyle Hidden -PassThru;" ^
    "if (!$p.WaitForExit(120000)) { $p.Kill(); $p.WaitForExit(); throw 'DOSBox-X timed out.' }" ^
    "if ($p.ExitCode) { exit 1 }"
if errorlevel 1 goto fail
rem Require every group's complete fixture count, including the support
rem group, which contributes no golden lines.
echo DOS pair
call :dos_status pair.rc pair.log "%SRC%setup-s2-pair.txt" || goto fail
echo DOS trans
call :dos_status trans.rc trans.log "%SRC%setup-s2-trans.txt" || goto fail
echo DOS support
call :dos_status support.rc support.log "%SRC%setup-s2-support.txt" || goto fail
call :stack_mutant || goto fail
if not "%HOST_RESULT%"=="0" goto host_fail
rem Pair emits pair and route. Trans emits apply, bytes, mixed, publication,
rem boot and leg traces. Support emits none. Win32 prints this same order.
findstr /b /c:"golden " "..\win32\result.log" > golden32.log || goto fail
(type pair.log & type trans.log & type support.log) | findstr /b /c:"golden " > golden16.log || goto fail
fc /b golden32.log golden16.log >nul || goto fail
findstr /b /c:"golden bytes " /c:"golden mixed bytes " /c:"golden boot bytes " /c:"golden publication bytes " /c:"golden pair bytes " /c:"golden route bytes " golden32.log > golden-recipe.log || goto fail
fc /b "%SRC%setup-s2-golden.txt" golden-recipe.log >nul || goto fail
popd
exit /b 0

:status_fixture
pushd "%OUT%\dos" || exit /b 2
>status-test.expected (
    echo S2 complete first
    echo S2 complete second
)
>status-test.log (
    type status-test.expected
    echo S2 failed 0
)
>status-test.truncated (
    echo S2 complete first
    echo S2 failed 0
)
type nul >status-test.empty
>status-test.blank echo(
>status-test.ok echo 0
>status-test.fail echo 1
call :dos_status status-test.blank status-test.log status-test.expected >nul
if not errorlevel 1 goto fail
call :dos_status status-test.log\missing.rc status-test.log status-test.expected >nul
if not errorlevel 1 goto fail
call :dos_status status-test.empty status-test.log status-test.expected >nul
if not errorlevel 1 goto fail
call :dos_status status-test.ok status-test.blank status-test.expected >nul
if not errorlevel 1 goto fail
call :dos_status status-test.ok status-test.log\missing.log status-test.expected >nul
if not errorlevel 1 goto fail
call :dos_status status-test.ok status-test.log status-test.expected >nul
if errorlevel 1 goto fail
call :dos_status status-test.ok status-test.truncated status-test.expected >nul
if not errorlevel 1 goto fail
call :dos_status status-test.fail status-test.log status-test.expected >nul
if not errorlevel 1 goto fail
popd
exit /b 0

:stack_mutant
if not exist mutant.rc exit /b 2
if not exist mutant.log exit /b 2
set "MUTANT_RESULT="
set /p "MUTANT_RESULT="<mutant.rc
if not "%MUTANT_RESULT%"=="1" (
    echo DOS stack mutant was not caught.
    exit /b 2
)
findstr /x /c:"DOS stack minimum SP reaches the margin" mutant.log >nul || (
    echo DOS stack mutant did not fail on the minimum SP.
    exit /b 2
)
findstr /x /c:"DOS stack writes reach the margin" mutant.log >nul && (
    echo DOS stack mutant failed on the paint scan instead.
    exit /b 2
)
echo DOS stack mutant caught by the minimum SP.
exit /b 0

:dos_status
if not exist "%~1" exit /b 2
if not exist "%~2" exit /b 2
findstr /v /b /c:"golden " "%~2"
findstr /b /c:"S2 complete " "%~2" >status-found.log || exit /b 2
fc /b status-found.log "%~3" >nul || exit /b 2
findstr /b /c:"S2 failed " "%~2" >status-found.log || exit /b 2
>status-expected.log echo S2 failed 0
fc /b status-found.log status-expected.log >nul || exit /b 2
fc /b "%~1" status-test.ok >nul || exit /b 1
exit /b 0

:host_fail
popd
exit /b %HOST_RESULT%

:fail
popd
echo S2 fixture build, emulator or golden comparison failed.
exit /b 2
