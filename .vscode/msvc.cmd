@echo off
setlocal
rem Each VS Code process task starts with its own environment.
if /i "%VSCMD_ARG_TGT_ARCH%"=="x64" goto run
set "vswhere=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%vswhere%" goto missing
set "vsroot="
for /f "usebackq delims=" %%I in (`"%vswhere%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vsroot=%%I"
if not defined vsroot goto missing
call "%vsroot%\Common7\Tools\VsDevCmd.bat" -no_logo -arch=x64 -host_arch=x64
if errorlevel 1 exit /b 1

:run
%*
exit /b %errorlevel%

:missing
echo Install Visual Studio or Build Tools with MSVC x64, Windows SDK and C++ CMake tools. 1>&2
exit /b 1
