@echo off
REM Put MSVC, the VS-bundled CMake/Ninja and VCPKG_ROOT on PATH, then run the
REM rest of the command line inside that environment.
REM
REM   scripts\dev-shell.cmd cmake --preset windows
REM   scripts\dev-shell.cmd ctest --preset windows
REM
REM Nothing in this repo assumes a Developer Command Prompt; this is how CI and a
REM plain shell both get one. VsDevCmd is quiet unless it fails.

setlocal
REM VsDevCmd shells out to vswhere and only finds it via %ProgramFiles(x86)%,
REM which a parent shell does not always pass through (the parentheses in the
REM name defeat some launchers). Naming the directory is cheaper than the
REM cosmetic "vswhere.exe is not recognized" it prints otherwise.
set "PATH=C:\Program Files (x86)\Microsoft Visual Studio\Installer;%PATH%"

set "VSROOT="
for /f "usebackq delims=" %%i in (`vswhere.exe -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2^>nul`) do set "VSROOT=%%i"
if not defined VSROOT set "VSROOT=C:\Program Files\Microsoft Visual Studio\18\Community"
if not exist "%VSROOT%\Common7\Tools\VsDevCmd.bat" set "VSROOT=C:\Program Files\Microsoft Visual Studio\2022\Community"
if not exist "%VSROOT%\Common7\Tools\VsDevCmd.bat" (
  echo [dev-shell] no Visual Studio with the x64 C++ tools found: vswhere found none, nor 18\Community or 2022\Community. 1>&2
  exit /b 1
)

call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 -no_logo
if errorlevel 1 exit /b 1

set "PATH=%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
if "%VCPKG_ROOT%"=="" set "VCPKG_ROOT=C:\vcpkg"

%*
