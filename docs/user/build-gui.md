# Build the desktop GUI

On Windows x64, use Visual Studio 2022 with the C++ tools, CMake 3.28 or later,
Ninja, and x64 CPython 3.12 or 3.14. Run these commands from the repository root.

```bat
tools\ci\bootstrap_vcpkg.cmd
tools\build_gui.cmd
tools\build_gui.cmd --release
```

The first build downloads the pinned Qt SDK and vcpkg dependencies. Debug uses
the `win-debug` preset. Release uses `win-gui-release`, checks the
deployment against `packaging/windows/gui-files.txt` and the bundled help, and runs its selftest
with both the offscreen and Windows platform plugins. The regular selftest
leaves OpenGL idle. On Windows the deployment check also runs `--selftest-3d`
to draw a synthetic model with OpenGL 3.3 core and print the renderer name.
CI uses the offscreen deployment check. Launch
`.cache\gui-deploy\Release\am-gui.exe`. The x64 Visual C++ runtime is bundled. The English translation is embedded in the executable.

```bat
python -I tools\qt\fetch_qt.py --check
tools\build_gui.cmd --offline
tools\build_gui.cmd --offline --release
```

The fetch script prints the kit directory for `AM_QT_ROOT`. It checks the sizes
and SHA-256 hashes of all selected archives before installation. `--check`
reads the installed files and compares them with the inventory created after
relocation. To rebuild the SDK and its Python environment offline, preserve
`.cache/qt-archives/` and `.cache/qt-wheels/` before removing the corresponding
kit and venv under `.cache/qt/`. Offline C++ builds also need the project's
vcpkg caches. CLI and minimal builds use their existing scripts.

To update the English source translations, install the optional tools and run
the translation target explicitly after configuring Debug:

```bat
python -I tools\qt\fetch_qt.py --with-lupdate
cmake --build --preset win-debug --target update_translations
```

## Replace the 7-Zip engine

The archive host verifies the exact contents of its neighboring 7zip.dll.
Replacing only the DLL disables RAR and 7z reading. To use your own build,
start with the AM source tag matching your release. Run the Windows Release
build above once to prepare the dependencies. In an x64 Native Tools Command
Prompt for VS 2022, run the following from the repository root.

Use a compatible shared x64 build of [7-Zip 26.04](https://github.com/ip7z/7zip/tree/26.04).
The pinned vcpkg port applies its patches and adds a CMake project under
`.cache\vcpkg\buildtrees\7zip\src`. If using cached binaries, prepare the
source tree yourself using the [port recipe](https://github.com/microsoft/vcpkg/blob/9eec002df1cd109f8f104cd966a763daf9751489/ports/7zip/portfile.cmake),
including both patches, CMakeLists.txt and 7zip-config.cmake.in.
Set ENGINE_SRC to the prepared directory. Make your changes in a private
copy. Use fresh build and install directories.

```bat
chcp 65001
set "VCPKG_ROOT=%CD%\.cache\vcpkg"
cmake -G Ninja -S "%ENGINE_SRC%" -B .cache/engine-build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON -DVCPKG_TARGET_ARCHITECTURE=x64 -DCMAKE_INSTALL_PREFIX=.cache/engine
cmake --build .cache/engine-build --target install
cmake --preset win-gui-release -B .cache/host -DVCPKG_MANIFEST_INSTALL=OFF "-D7zip_DIR=%CD%/.cache/engine/share/7zip" -DAM_BUILD_TESTS=OFF
cmake --build .cache/host --target am_archive_host
certutil -hashfile .cache\host\bin\7zip.dll SHA256
```

Close AM. In a copy of the unpacked application replace both 7zip.dll
and am-archive-host.exe with the files from `.cache\host\bin`.
From that folder run `am.exe --version --json`. Check that
`archive_engine.engine_sha256` matches the printed SHA-256 and that the
engine version is correct. Test reading known RAR and 7z samples before
using your own files. Restore both original files to revert.

## Linux x86-64

Use CPython 3.12 with venv and pip, the project's Linux CLI build prerequisites,
and the OpenGL development headers required by Qt Widgets. The locked kit
includes ICU. An X11 desktop also needs the xcb runtime libraries listed in
[the Linux package guide](../../packaging/linux/README.md). For an offscreen check on a prepared Linux machine:

```sh
export VCPKG_ROOT="$PWD/.cache/vcpkg-linux"
export AM_QT_ROOT="$(python3 -I tools/qt/fetch_qt.py)"
cmake --preset linux-cli -B build/linux-gui -DAM_BUILD_GUI=ON -DAM_WITH_RENDER3D=ON -DAM_QT_ROOT="$AM_QT_ROOT"
cmake --build build/linux-gui --target am-gui
QT_QPA_PLATFORM=offscreen build/linux-gui/bin/am-gui --selftest
```

On an X11 desktop, run `build/linux-gui/bin/am-gui --selftest-3d -platform xcb`.
On Wayland, use `-platform wayland`. A successful check prints
`selftest_3d=ok renderer=` followed by the driver’s renderer name. The model
view needs Qt OpenGL and a desktop OpenGL 3.3 core context. With
`AM_WITH_RENDER3D=OFF`, the GUI still opens images and lists model files.
