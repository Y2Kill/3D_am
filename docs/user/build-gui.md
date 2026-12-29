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
`.cache\gui-deploy\Release\am-gui.exe` on a machine with the x64 Visual C++
Runtime installed. The English translation is embedded in the executable.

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
