# Portable am package for Linux x86-64

This package contains the desktop application and the command-line program. Extract it to a filesystem that supports symbolic links and running programs. You can rename the `am-linux` folder and move it as a whole. Running it needs neither an installed Qt nor administrator rights. Settings stay in the user profile by default. The package does not include the 7-Zip host for RAR and 7z. On Linux, libraries currently open for reading only.

## Build on Ubuntu 24.04

Run the commands from the project root on a prepared machine. You need the [GUI build environment](../../docs/user/build-gui.md#linux-x86-64), CPython 3.12, `libgl-dev`, `patchelf`, `binutils`, `libc-bin`, `base-files`, `tar`, `gzip` and filled Qt and vcpkg caches. If the system has no `patchelf`, use the binary from the vcpkg tools: `export PATH="$PWD/.cache/vcpkg-linux/downloads/tools/patchelf/0.19.2-x86_64-linux/bin:$PATH"`. The X11 check also needs `xvfb` and `xauth`. The build uses the existing `linux-cli` preset with a separate directory and GUI Release options.

```sh
set -eu
export TMPDIR="$PWD/.cache/tmp-linux"
mkdir -p "$TMPDIR"
export VCPKG_ROOT="$PWD/.cache/vcpkg-linux" VCPKG_DISABLE_METRICS=1
export VCPKG_BINARY_SOURCES="clear;files,$PWD/.cache/vcpkg-bin-linux,read"
export X_VCPKG_ASSET_SOURCES="clear;x-azurl,file://$PWD/.cache/vcpkg-assets,,read;x-block-origin"
AM_QT_ROOT="$(python3 -I tools/qt/fetch_qt.py --check)"
export AM_QT_ROOT
cmake --preset linux-cli -B build/linux-gui-release -DCMAKE_BUILD_TYPE=Release \
  -DAM_BUILD_GUI=ON -DAM_WITH_RENDER3D=ON -DAM_BUILD_CLI=ON -DAM_BUILD_TESTS=OFF -DAM_QT_ROOT="$AM_QT_ROOT" \
  -DAM_WITH_ARCHIVE_HOST=OFF -DVCPKG_MANIFEST_FEATURES=images
cmake --build build/linux-gui-release --target am-gui am_cli
```

If the SDK is not extracted yet, run `python3 -I tools/qt/fetch_qt.py --offline` first. For a finished build, one command assembles and verifies the archive and places it in `.cache/gui-deploy/linux/`. The version comes from `version-semver` in `vcpkg.json`.

```sh
python3 -I tools/qt/deploy_linux.py
```

The default input is `build/linux-gui-release/bin`. Use `--bin-dir DIR` for another directory. It must contain `am`, `am-gui` and an up-to-date `help` directory. The script uses `AM_QT_ROOT` or the path from `tools/qt/qt.lock.json`, compares the selected files with the SDK inventory from `fetch_qt.py` and works only on copies.

## Contents

- `bin/am-gui`, `bin/am`, `bin/qt.conf`. The `am_gui_en.qm` translation is built into the program. The `bin/help` link points to `../share/am/help` with the pages and screenshots for F1.
- `lib/` contains dynamic Qt 6.10.2 and ICU 73 from pinned archives. `plugins/` contains GIF, ICO, JPEG, offscreen, xcb, and Wayland with xdg-shell and Bradient window decorations. For models, the package includes Qt OpenGL, the GLX and EGL plugins for xcb and the EGL plugin for Wayland. The first model request creates an OpenGL 3.3 core context. All other windows use raster output. The system provides the OpenGL driver.
- `licenses/THIRD_PARTY.md` lists third-party notices, including the Lucide and Feather icon licenses in `Lucide.txt`.
- `licenses/` contains LGPL-3, GPL-3 and Apache-2.0 from `/usr/share/common-licenses`, the Qt inventory with notices and texts of non-standard licenses, the [license texts of Qt components](https://github.com/qt/qtbase/tree/v6.10.2/LICENSES) in `Qt.txt`, the [ICU 73.2 license](https://github.com/unicode-org/icu/blob/release-73-2/icu4c/LICENSE) and the `copyright` files of static dependencies from `.cache/vcpkg-installed-linux/x64-linux/share`.
- The [inventory](gui-files.txt) lists every file and the link. When the help pages change, review them together with the inventory. The script sets `RUNPATH` with `patchelf` in the copies of the programs and ICU. Qt and its plugins already have the right value. The exact value is checked in every ELF file: `$ORIGIN/../lib` for programs, `$ORIGIN` for libraries and `$ORIGIN/../../lib` for plugins.

## Ubuntu 24.04 system packages

The system needs glibc and libstdc++ compatible with the build machine. Older distributions have not been tested.

| Purpose | Packages |
| --- | --- |
| Base libraries, graphics and fonts | `libc6 libstdc++6 libgcc-s1 libglib2.0-0t64 libdbus-1-3 libzstd1 zlib1g libegl1 libgl1 libfontconfig1 libfreetype6 libx11-6 libxkbcommon0 fonts-dejavu-core` |
| Wayland | `libwayland-client0 libwayland-cursor0 libwayland-egl1` |
| X11 and XWayland | `libx11-xcb1 libxkbcommon-x11-0 libxcb1 libxcb-glx0 libxcb-cursor0 libxcb-icccm4 libxcb-util1 libxcb-image0 libxcb-keysyms1 libxcb-randr0 libxcb-render0 libxcb-render-util0 libxcb-shape0 libxcb-shm0 libxcb-sync1 libxcb-xfixes0 libxcb-xkb1` |

Since Qt 6.5 the xcb plugin requires `libxcb-cursor0`. Running with `-platform xcb` in a Wayland session needs a working XWayland (package `xwayland`). To check the native Wayland plugin in that session, use `-platform wayland`.

## Check after moving

Check only archives that you built yourself. The following commands extract version 0.1.0 outside the build tree and rename the folder. Change the archive name for another version.

```sh
set -eu
work="$(mktemp -d "$PWD/.cache/check-linux-XXXXXX")"
tar xzf .cache/gui-deploy/linux/am-linux-0.1.0.tar.gz -C "$work"
bundle="$work/moved bundle"
mv "$work/am-linux" "$bundle"
python3 -I tools/qt/deploy_linux.py --verify "$bundle"
unset LD_LIBRARY_PATH LD_PRELOAD QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH
TMPDIR="$work" xvfb-run -a "$bundle/bin/am-gui" --selftest --config-dir "$work/xcb" -platform xcb
TMPDIR="$work" xvfb-run -a python3 -I tools/qt/deploy_linux.py --verify "$bundle" --platform xcb
```

`--verify` needs neither the SDK nor the build directory. It checks the inventory, the link and `qt.conf`, and runs `readelf -d` for every ELF file and `ldd` for both programs and all plugins. In a check without a display, only missing libraries from the Wayland and X11 rows of the table are allowed, with a warning (`DESKTOP_LIBS`). Without them the corresponding session may not start. Loading Qt and ICU from the package, running `am-gui --selftest` offscreen and `am --version` are mandatory. Expect `selftest=ok` and exit code 0.

The separate `--selftest-3d` checks the context and that a model is visible in a test frame. The regular `--selftest` does not create a context. With `--platform xcb` or `--platform wayland` the script requires the full set of desktop system libraries and also runs `--selftest-3d`. Expect the line `selftest_3d=ok renderer=` followed by the renderer name. In a Wayland session, run the last command without `xvfb-run -a` and with `--platform wayland`. Check scaling and dialogs on a real desktop.
