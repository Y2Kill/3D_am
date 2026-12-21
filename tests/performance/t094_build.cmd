@echo off
setlocal DisableDelayedExpansion
cd /d "%~dp0..\.."
if not "%1"=="Release" if not "%1"=="Profile" if not "%1"=="Memory" exit /b 2
set "OUT=.cache\t094\%1"
if "%1"=="Memory" set "OUT=.cache\t094\Release"
if not exist "%OUT%" mkdir "%OUT%" || exit /b 1
set "TMP=%CD%\%OUT%"
set "TEMP=%TMP%"
set "VCPKG_DISABLE_METRICS=1"
set "VCPKG_ROOT=%CD%\.cache\vcpkg"
set "VCPKG_DOWNLOADS=%VCPKG_ROOT%\downloads"
set "VCPKG_REGISTRIES_CACHE=%CD%\.cache\vcpkg-registries"
set "VCPKG_DEFAULT_BINARY_CACHE=%CD%\.cache\vcpkg-bin"
set "VCPKG_BINARY_SOURCES=clear;files,%CD%/.cache/vcpkg-bin,read"
set "X_VCPKG_ASSET_SOURCES=clear;x-azurl,file:///%CD:\=/%/.cache/vcpkg-assets,,read;x-block-origin"
"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -version "[17.0,18.0)" -property installationPath > "%TMP%\vs.txt" || exit /b 1
set /p VS=<"%TMP%\vs.txt"
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
chcp 65001 >nul
set "VCPKG_ROOT=%CD%\.cache\vcpkg"
if "%1"=="Memory" goto memory
set "FLAGS=/EHsc"
if "%1"=="Profile" set "FLAGS=/EHsc /DAM_T094 /FI%CD%\tests\performance\t094.hpp"
cmake --preset win-cli -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" -DVCPKG_MANIFEST_INSTALL=OFF -B "%OUT%" -DCMAKE_BUILD_TYPE=Release "-DCMAKE_CXX_FLAGS=%FLAGS%" || exit /b 1
cmake --build "%OUT%" --target am_cli am_archive_host -j 6
exit /b %errorlevel%

:memory
set "DEPS=.cache\vcpkg-installed\x64-windows"
cl /nologo /std:c++20 /EHsc /permissive- /MD /O2 /W4 /utf-8 /DNDEBUG /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00 /Zc:__cplusplus /Zc:preprocessor /Iinclude /Isdk\include /I"%OUT%\generated" /external:I"%DEPS%\include" /external:W0 tests\performance\t094_memory.cpp /Fo"%OUT%\memory.obj" /Fe"%OUT%\bin\t094_memory.exe" /link /LIBPATH:"%OUT%\lib" /LIBPATH:"%DEPS%\lib" am_storage.lib am_domain.lib am_foundation.lib sqlite3.lib libcrypto.lib z.lib zlib-ng.lib spdlog.lib fmt.lib tomlplusplus.lib advapi32.lib shell32.lib ole32.lib user32.lib psapi.lib
