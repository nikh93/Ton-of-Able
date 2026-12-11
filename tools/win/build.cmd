@echo off
rem Builds JamFoundry (Ninja + MSVC, RelWithDebInfo) into build\. Log: build\build.log
rem Usage: tools\win\build.cmd [targets...]   (default: JamFoundry)
rem MSVC environment: set JAMFOUNDRY_VCVARS to your vcvars64.bat if it is not in D:\BuildTools.
setlocal
set "ROOT=%~dp0..\.."
if not defined JAMFOUNDRY_VCVARS set "JAMFOUNDRY_VCVARS=D:\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if not defined VSCMD_VER call "%JAMFOUNDRY_VCVARS%" >nul 2>&1
set "TARGETS=%*"
if "%TARGETS%"=="" set "TARGETS=JamFoundry"
if not exist "%ROOT%\build\CMakeCache.txt" (
    cmake -S "%ROOT%" -B "%ROOT%\build" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo > "%ROOT%\build-configure.log" 2>&1
    if errorlevel 1 exit /b 1
    move /y "%ROOT%\build-configure.log" "%ROOT%\build\configure.log" >nul
)
cmake --build "%ROOT%\build" --target %TARGETS% > "%ROOT%\build\build.log" 2>&1
exit /b %ERRORLEVEL%
