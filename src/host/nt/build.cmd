@echo off
rem build.cmd - build an NT host image or every image with MSVC 6.0 and the NT 4.0 DDK.
rem   build.cmd platnt  (nt4 is an alias)    build.cmd plati2c    build.cmd platrel    build.cmd all
python "%~dp0build.py" %*
exit /b %errorlevel%
