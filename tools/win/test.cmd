@echo off
rem Builds the app and the tests, then runs them. Logs: build\build.log, build\test.log
setlocal
set "ROOT=%~dp0..\.."
call "%~dp0build.cmd" JamFoundry JamFoundryTests
if errorlevel 1 exit /b 1
ctest --test-dir "%ROOT%\build" --output-on-failure > "%ROOT%\build\test.log" 2>&1
exit /b %ERRORLEVEL%
