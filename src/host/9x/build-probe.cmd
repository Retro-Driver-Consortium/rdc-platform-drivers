@echo off
rem Build the test-only PLAT.VXD in out\host\9x\probe.
call "%~dp0build.cmd" --devnode-probe
exit /b %errorlevel%
