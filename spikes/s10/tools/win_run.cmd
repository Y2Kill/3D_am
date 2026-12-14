@echo off
setlocal DisableDelayedExpansion
for %%I in ("%~dp0..\..\..") do set "S10_PROJECT=%%~fI"
set "TMP=%S10_PROJECT%\.cache\s10\tmp"
set "TEMP=%TMP%"
if not exist "%TMP%" mkdir "%TMP%" || exit /b 1
set "S10_VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%S10_VSWHERE%" exit /b 2
set "S10_VS="
"%S10_VSWHERE%" -latest -products * -version "[17.0,18.0)" -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > "%TMP%\vswhere.txt" || exit /b 2
for /f "usebackq delims=" %%I in ("%TMP%\vswhere.txt") do set "S10_VS=%%I"
if not defined S10_VS exit /b 2
call "%S10_VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 2
chcp 65001 >nul
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0win_run.ps1" %*
exit /b %ERRORLEVEL%
