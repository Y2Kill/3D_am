@echo off
setlocal DisableDelayedExpansion
cd /d "%~dp0..\.."
if /i not "%1"=="Release" if /i not "%1"=="Debug" if /i not "%1"=="test" if /i not "%1"=="writer" exit /b 2
if not exist ".cache\tmp" mkdir ".cache\tmp" || exit /b 1
set "TMP=%CD%\.cache\tmp"
set "TEMP=%TMP%"
set "VCPKG_DISABLE_METRICS=1"
set "OUT=.cache\t090\%1"
if /i "%1"=="writer" set "OUT=.cache\t090\Release"
if /i "%1"=="test" set "OUT=.cache\t090\Release"
"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -version "[17.0,18.0)" -property installationPath > "%TMP%\t090-vs.txt" || exit /b 1
set /p VS=<"%TMP%\t090-vs.txt"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
chcp 65001 >nul
set "DEPS=.cache\vcpkg-installed\x64-windows"
if /i "%1"=="writer" goto writer
if /i "%1"=="test" goto test
set "VCPKG_ROOT=%CD%\.cache\vcpkg"
set "VCPKG_DOWNLOADS=%VCPKG_ROOT%\downloads"
set "VCPKG_REGISTRIES_CACHE=%CD%\.cache\vcpkg-registries"
set "VCPKG_DEFAULT_BINARY_CACHE=%CD%\.cache\vcpkg-bin"
set "VCPKG_BINARY_SOURCES=clear;files,%CD%/.cache/vcpkg-bin,read"
set "X_VCPKG_ASSET_SOURCES=clear;x-azurl,file:///%CD:\=/%/.cache/vcpkg-assets,,read;x-block-origin"
if not exist "%OUT%\build.ninja" cmake --preset win-cli -B "%OUT%" -DCMAKE_BUILD_TYPE=%1 "-DCMAKE_CXX_FLAGS=/EHsc /DAM_T090 /FI%CD%\tests\performance\t090.hpp" || exit /b 1
cmake --build "%OUT%" --target am_cli am_archive_host -j 6
exit /b %errorlevel%

:test
cl /nologo /std:c++20 /EHsc /permissive- /MD /O2 /W4 /utf-8 /DGTEST_LINKED_AS_SHARED_LIBRARY=1 /DAM_T090 /FI"%CD%\tests\performance\t090.hpp" /external:I"%DEPS%\include" /external:W0 tests\performance\t090_test.cpp /Fo"%OUT%\test.obj" /Fe"%OUT%\bin\t090_test.exe" /link /LIBPATH:"%DEPS%\lib" gtest.lib || exit /b 1
set "PATH=%CD%\%DEPS%\bin;%PATH%"
"%OUT%\bin\t090_test.exe" --gtest_repeat=10
exit /b %errorlevel%

:writer
cl /nologo /std:c++20 /EHsc /permissive- /MD /O2 /W4 /utf-8 /DNDEBUG /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00 /Zc:__cplusplus /Zc:preprocessor /Iinclude /Isdk\include /I"%OUT%\generated" /external:I"%DEPS%\include" /external:W0 tests\performance\t090_writer.cpp /Fo"%OUT%\writer.obj" /Fe"%OUT%\bin\t090_writer.exe" /link /LIBPATH:"%OUT%\lib" /LIBPATH:"%DEPS%\lib" am_storage.lib am_domain.lib am_foundation.lib sqlite3.lib libcrypto.lib z.lib zlib-ng.lib spdlog.lib fmt.lib tomlplusplus.lib advapi32.lib shell32.lib ole32.lib user32.lib
