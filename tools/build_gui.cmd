@echo off
rem Build the GUI, run its offscreen tests, and optionally verify a Release deployment.
rem --offline uses project caches read-only and blocks origin downloads.
setlocal DisableDelayedExpansion
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
set "TMP=%ROOT%\.cache\tmp"
set "TEMP=%ROOT%\.cache\tmp"
if not exist "%TMP%" mkdir "%TMP%" || exit /b 1
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
  echo ERROR: vswhere.exe not found. Install Visual Studio 2022 with C++ tools.
  exit /b 1
)
set "VSINSTALL="
"%VSWHERE%" -latest -products * -version "[17.0,18.0)" -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > "%TMP%\am-vswhere-gui.txt" || exit /b 1
for /f "usebackq delims=" %%I in ("%TMP%\am-vswhere-gui.txt") do set "VSINSTALL=%%I"
if not defined VSINSTALL (
  echo ERROR: Visual Studio 2022 with x64 C++ tools was not found by vswhere.
  exit /b 1
)
echo Visual Studio: %VSINSTALL%
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

set "VCPKG_ROOT=%ROOT%\.cache\vcpkg"
set "VCPKG_DISABLE_METRICS=1"
set "VCPKG_DOWNLOADS=%VCPKG_ROOT%\downloads"
set "VCPKG_REGISTRIES_CACHE=%ROOT%\.cache\vcpkg-registries"
set "VCPKG_DEFAULT_BINARY_CACHE=%ROOT%\.cache\vcpkg-bin"
set "CACHE_URI=%ROOT:\=/%"
set "VCPKG_BINARY_SOURCES=clear;files,%ROOT%/.cache/vcpkg-bin,readwrite"
set "X_VCPKG_ASSET_SOURCES=clear;x-azurl,file:///%CACHE_URI%/.cache/vcpkg-assets,,readwrite"
if not exist "%VCPKG_ROOT%\vcpkg.exe" (
  echo ERROR: Bootstrap .cache\vcpkg with bootstrap-vcpkg.bat -disableMetrics first.
  exit /b 1
)
for %%I in ("%VCPKG_DOWNLOADS%" "%VCPKG_REGISTRIES_CACHE%" "%VCPKG_DEFAULT_BINARY_CACHE%" "%ROOT%\.cache\vcpkg-assets") do (
  if not exist "%%~I" mkdir "%%~I" || exit /b 1
)
set "CI_CONFIG=-DAM_REQUIRE_PYTHON_TESTS=OFF"
set "CI_CTEST="
set "PRESET=win-debug"
set "QT_MODE="
set "QT_LUPDATE="
set "DEPLOY_MODE="
:collect_args
if "%~1"=="" goto build
if "%~1"=="--ci" (
  set "CI_CONFIG=-DAM_REQUIRE_PYTHON_TESTS=ON"
  set "CI_CTEST=--output-junit junit.xml"
  set "DEPLOY_MODE=--offscreen-only"
  shift
  goto collect_args
)
if "%~1"=="--offline" (
  set "QT_MODE=--offline"
  set "VCPKG_BINARY_SOURCES=clear;files,%ROOT%/.cache/vcpkg-bin,read"
  set "X_VCPKG_ASSET_SOURCES=clear;x-azurl,file:///%CACHE_URI%/.cache/vcpkg-assets,,read;x-block-origin"
  shift
  goto collect_args
)
if "%~1"=="--with-lupdate" (
  set "QT_LUPDATE=--with-lupdate"
  shift
  goto collect_args
)
if "%~1"=="--release" (
  set "PRESET=win-gui-release"
  shift
  goto collect_args
)
echo ERROR: usage: build_gui.cmd [--release] [--offline] [--ci] [--with-lupdate]
exit /b 2

:build
set "PYTHON_CONFIG="
if defined AM_PYTHON_EXTRA_PATH set PYTHON_CONFIG="-DAM_PYTHON_EXTRA_PATH=%AM_PYTHON_EXTRA_PATH%"
cd /d "%ROOT%" || exit /b 1
echo VCPKG_BINARY_SOURCES=%VCPKG_BINARY_SOURCES%
echo X_VCPKG_ASSET_SOURCES=%X_VCPKG_ASSET_SOURCES%
rem Generation and build must see one console code page: CMake writes the
rem localized cl.exe /showIncludes prefix into rules.ninja in the console
rem code page, and a mismatch silently drops header dependencies.
set "AM_OLD_CP="
for /f "tokens=2 delims=:" %%C in ('chcp') do set "AM_OLD_CP=%%C"
if defined AM_OLD_CP set "AM_OLD_CP=%AM_OLD_CP: =%"
chcp 65001 >nul
call :run_build
set "AM_RESULT=%ERRORLEVEL%"
if defined AM_OLD_CP chcp %AM_OLD_CP% >nul
exit /b %AM_RESULT%

:run_build
python -I tools\qt\fetch_qt.py %QT_MODE% %QT_LUPDATE% || exit /b 1
cmake --preset %PRESET% %CI_CONFIG% %PYTHON_CONFIG% || exit /b 1
cmake --build --preset %PRESET% --target am-gui am_gui_tests am_cli || exit /b 1
rem Qt's resource tables and empty automoc units for inline QTests have no includes.
ninja -C "%ROOT%\build\%PRESET%" -t deps > "%TMP%\am-gui-deps.txt" || exit /b 1
findstr /C:"#deps 0," "%TMP%\am-gui-deps.txt" | findstr /V /B /C:"tests/gui/CMakeFiles/am_gui_tests.dir/am_gui_tests_autogen/mocs_compilation.cpp.obj:" /C:"tests/gui/CMakeFiles/am_view_tests.dir/am_view_tests_autogen/mocs_compilation.cpp.obj:" /C:"src/application/gui/CMakeFiles/am-gui.dir/.qt/rcc/qrc_am-gui_translations.cpp.obj:" /C:"src/application/gui/CMakeFiles/am-gui.dir/.qt/rcc/qrc_app_icons.cpp.obj:" /C:"tests/gui/CMakeFiles/am_gui_tests.dir/.qt/rcc/qrc_test_icons.cpp.obj:"
if not errorlevel 1 (
  echo ERROR: Ninja recorded no header dependencies for a source file.
  exit /b 1
)
python -I tools\build_clean_logs.py %PRESET% || exit /b 1
pushd "%ROOT%\build\%PRESET%" || exit /b 1
ctest -L gui --no-tests=error --output-on-failure %CI_CTEST%
set "TEST_RESULT=%ERRORLEVEL%"
popd
if not "%TEST_RESULT%"=="0" exit /b %TEST_RESULT%
if "%PRESET%"=="win-gui-release" python -I tools\qt\deploy_windows.py %DEPLOY_MODE%
exit /b %ERRORLEVEL%
