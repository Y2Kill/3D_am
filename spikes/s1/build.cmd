@echo off
rem Isolated Release spike; caches and temporary files stay in the project .cache.
rem Works from the main checkout and from a worktree placed in .cache\<name>.
setlocal DisableDelayedExpansion
for %%I in ("%~dp0..\..") do set "ROOT=%%~fI"
set "CACHE=%ROOT%\.cache"
if not exist "%CACHE%\vcpkg\vcpkg.exe" for %%I in ("%ROOT%\..") do set "CACHE=%%~fI"
if not exist "%CACHE%\vcpkg\vcpkg.exe" (
  echo ERROR: .cache\vcpkg not found.
  exit /b 1
)
set "TMP=%CACHE%\tmp"
set "TEMP=%TMP%"
if not exist "%TMP%" mkdir "%TMP%" || exit /b 1
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "VCPKG_ROOT=%CACHE%\vcpkg"
set "VCPKG_DISABLE_METRICS=1"
set "VCPKG_DOWNLOADS=%VCPKG_ROOT%\downloads"
set "VCPKG_REGISTRIES_CACHE=%CACHE%\vcpkg-registries"
set "VCPKG_DEFAULT_BINARY_CACHE=%CACHE%\vcpkg-bin"
set "CACHE_URI=%CACHE:\=/%"
set "VCPKG_BINARY_SOURCES=clear;files,%CACHE%/vcpkg-bin,readwrite"
set "X_VCPKG_ASSET_SOURCES=clear;x-azurl,file:///%CACHE_URI%/vcpkg-assets,,readwrite"
if "%~1"=="--offline" (
  set "VCPKG_BINARY_SOURCES=clear;files,%CACHE%/vcpkg-bin,read"
  set "X_VCPKG_ASSET_SOURCES=clear;x-azurl,file:///%CACHE_URI%/vcpkg-assets,,read;x-block-origin"
)
cd /d "%ROOT%" || exit /b 1
cmake -S spikes/s1 -B build/s1 -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%/scripts/buildsystems/vcpkg.cmake" "-DVCPKG_INSTALLED_DIR=%CACHE%/vcpkg-installed-s1" -DVCPKG_TARGET_TRIPLET=x64-windows || exit /b 1
cmake --build build/s1 || exit /b 1
endlocal
