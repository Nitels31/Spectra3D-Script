@echo off
rem Backwards-compatible alias for the old direct gcc build.
rem The real build goes through CMake; see build.bat.
call "%~dp0build.bat" %*
exit /b %ERRORLEVEL%
