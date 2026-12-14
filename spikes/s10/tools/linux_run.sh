#!/usr/bin/env bash
# S10 Linux measurements. Run from the repository root: spikes/s10/tools/linux_run.sh <phase>...
# Phases: a-min a-gl a-xcb a-warm b c
# Everything downloaded or built goes to .cache/s10/. Nothing is installed in the system.
set -uo pipefail
root="$(pwd)"
S="$root/.cache/s10"; mkdir -p "$S"
src="$root/spikes/s10"
jobs="${S10_JOBS:-20}"
export VCPKG_ROOT="$root/.cache/vcpkg-linux"
triplet="${S10_TRIPLET:-x64-linux}"
export VCPKG_MAX_CONCURRENCY="$jobs" CMAKE_BUILD_PARALLEL_LEVEL="$jobs"
export VCPKG_DOWNLOADS="$S/vcpkg-downloads" VCPKG_DEFAULT_BINARY_CACHE="$S/vcpkg-bin"
export VCPKG_REGISTRIES_CACHE="$S/vcpkg-registries"
mkdir -p "$VCPKG_DOWNLOADS" "$VCPKG_DEFAULT_BINARY_CACHE" "$VCPKG_REGISTRIES_CACHE"
ts() { date -u +%H:%M:%S; }
size() { du -sb "$1" 2>/dev/null | awk '{printf "%.1f MiB", $1/1048576}'; }
note() { echo "[$(ts)] $*"; }

xvfb_gl() { # real X11 (xcb) platform on Xvfb with Mesa software GL
  command -v xvfb-run >/dev/null || { note "$2 xvfb: not installed"; return; }
  QT_QPA_PLATFORM=xcb xvfb-run -a -s "-screen 0 1920x1080x24" "$1/am_qt_probe" --selftest 2>&1 | grep -vE "propagateSizeHints"
  note "$2 xvfb selftest rc=${PIPESTATUS[0]}"
}

fresh() { rm -rf "$VCPKG_DEFAULT_BINARY_CACHE" "$VCPKG_DOWNLOADS" "$S"/build-a-*; mkdir -p "$VCPKG_DEFAULT_BINARY_CACHE" "$VCPKG_DOWNLOADS"; note "vcpkg caches cleared (cold)"; }

configure_a() { # $1 tag, $2 features (;-list), $3 gl ON/OFF, $4 linguist ON/OFF
  local b="$S/build-$1"; rm -rf "$b"
  local t0=$(date +%s.%N)
  cmake -S "$src" -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" \
    -DVCPKG_TARGET_TRIPLET="$triplet" -DVCPKG_HOST_TRIPLET="$triplet" -DVCPKG_MANIFEST_FEATURES="$2" -DVCPKG_INSTALLED_DIR="$b/vcpkg_installed" \
    -DPROBE_WITH_GL="$3" -DPROBE_WITH_LINGUIST="$4" > "$S/$1.configure.log" 2>&1
  local rc=$?; local t1=$(date +%s.%N)
  note "$1 configure rc=$rc seconds=$(python3 -c "print(round($t1-$t0,1))")"
  if [ $rc -ne 0 ]; then
    grep -aE "error:|CMake Error|failed|Could NOT find|missing|apt-get|install the|BUILD_FAILED" "$S/$1.configure.log" | head -40
    for f in $(grep -aoE "/[^ ]*vcpkg-linux/buildtrees/[^ ]*\.log" "$S/$1.configure.log" | sort -u | head -3); do
      echo "--- $f (tail)"; tail -25 "$f"; done
    return $rc
  fi
  t0=$(date +%s.%N); cmake --build "$b" > "$S/$1.build.log" 2>&1; rc=$?; t1=$(date +%s.%N)
  note "$1 build rc=$rc seconds=$(python3 -c "print(round($t1-$t0,1))")"
  [ $rc -ne 0 ] && { tail -30 "$S/$1.build.log"; return $rc; }
  note "$1 installed=$(size "$b/vcpkg_installed") binary_cache=$(size "$VCPKG_DEFAULT_BINARY_CACHE") downloads=$(size "$VCPKG_DOWNLOADS")"
  local inst="$b/vcpkg_installed/$triplet"
  "$b/am_qt_probe" --selftest; local src_rc=$?; note "$1 selftest rc=$src_rc"
  if [ $src_rc -ne 0 ]; then
    export QT_PLUGIN_PATH="$(dirname "$(find "$inst" -type d -name platforms -path '*plugins*' | grep -v /debug/ | head -1)")"
    note "$1 retry with QT_PLUGIN_PATH=${QT_PLUGIN_PATH#$root/}"
    "$b/am_qt_probe" --selftest; note "$1 selftest(plugin path) rc=$?"
  fi
  xvfb_gl "$b" "$1"; unset QT_PLUGIN_PATH
  echo "--- shipped shared objects (release):"
  find "$inst/lib" "$inst/Qt6/plugins" "$inst/plugins" -maxdepth 2 -name '*.so*' -type f 2>/dev/null | grep -v /debug/ | sed "s|$inst/||" | sort | tr '\n' ' '; echo
  echo "--- runtime size: $(find "$inst/lib" "$inst/Qt6/plugins" "$inst/plugins" -name '*.so*' -type f 2>/dev/null | grep -v /debug/ | xargs -r du -cb | tail -1 | awk '{printf "%.1f MiB", $1/1048576}')"
  echo "--- licenses:"; for c in "$inst"/share/*/copyright; do printf "%s: " "$(basename "$(dirname "$c")")"; grep -m1 -oE "GNU (Lesser|Library|General) [A-Za-z ]*License|LGPL[-0-9.a-z]*|GPL[-0-9.a-z]*|MIT|BSD|Apache|zlib|Boost|ISC|FreeType|libpng|Unicode|PCRE|Khronos" "$c" | head -1 || echo "?"; done
  [ "$4" = ON ] && { PROBE_LANG=de "$b/am_qt_probe" --selftest | grep -E "qm_loaded|title"; }
  ls "$b/vcpkg_installed/$triplet/lib" | grep -E "^libQt6" | tr '\n' ' '; echo
  grep -aE "^ *[a-z0-9-]+(\[[^]]*\])?:x64-linux@" "$S/$1.configure.log" | sed 's/ -> .*//' | sort -u | tr -s ' ' | head -60
  return 0
}


case_b() {
  local qtv=6.10.2 aqtv=3.3.0
  local venv="$S/venv"
  if [ ! -x "$venv/bin/aqt" ]; then
    python3 -m venv "$venv" && "$venv/bin/pip" install -q "aqtinstall==$aqtv" && note "aqtinstall $aqtv installed"
    "$venv/bin/pip" freeze > "$S/b.pip-freeze.txt"
  fi
  rm -rf "$S/qt-b"; local t0=$(date +%s.%N)
  ( cd "$S" && "$venv/bin/aqt" install-qt linux desktop "$qtv" linux_gcc_64 --archives qtbase qttools icu -O "$S/qt-b" ) > "$S/b.install.log" 2>&1
  local rc=$?; local t1=$(date +%s.%N)
  note "b install rc=$rc seconds=$(python3 -c "print(round($t1-$t0,1))") size=$(size "$S/qt-b")"
  [ $rc -ne 0 ] && { tail -20 "$S/b.install.log"; return 1; }
  grep -aiE "checksum|sha|hash" "$S/b.install.log" | head -5
  local qp="$S/qt-b/$qtv/gcc_64"
  for gl in ON OFF; do
    local b="$S/build-b-gl$gl"; rm -rf "$b"
    cmake -S "$src" -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$qp" \
      -DPROBE_WITH_GL=$gl -DPROBE_WITH_LINGUIST=ON > "$S/b-gl$gl.configure.log" 2>&1
    rc=$?; note "b gl=$gl configure rc=$rc"
    if [ $rc -ne 0 ]; then grep -aE "CMake Error|Could NOT find|not found|OpenGL" "$S/b-gl$gl.configure.log" | head -15; continue; fi
    cmake --build "$b" > "$S/b-gl$gl.build.log" 2>&1; rc=$?; note "b gl=$gl build rc=$rc"
    [ $rc -ne 0 ] && { tail -20 "$S/b-gl$gl.build.log"; continue; }
    "$b/am_qt_probe" --selftest; note "b gl=$gl selftest rc=$?"
    xvfb_gl "$b" "b-gl$gl"
    PROBE_LANG=de "$b/am_qt_probe" --selftest | grep -E "qm_loaded|title"
  done
  echo "--- runtime: unresolved libraries of Qt libs and platform plugins"
  for f in "$qp"/lib/libQt6*.so.6 "$qp"/plugins/platforms/*.so; do
    ldd "$f" 2>/dev/null | awk -v f="$(basename "$f")" '/not found/{print f": "$1}'
  done | sort -u
  ls "$qp/bin" | tr '\n' ' '; echo
}

case_c() {
  note "c: system Qt"
  dpkg -l 'qt6-base-dev' 2>/dev/null | grep ^ii || echo "qt6-base-dev not installed"
  ls /usr/lib/x86_64-linux-gnu/cmake/Qt6 2>/dev/null || echo "no Qt6 CMake package in the system"
  command -v qmake6 qtpaths6 2>/dev/null || echo "no qmake6/qtpaths6"
}

note "S10 linux start jobs=$jobs host_cpus=$(nproc) load=$(cut -d' ' -f1-3 /proc/loadavg)"
note "vcpkg=$(git -C "$VCPKG_ROOT" log -1 --format=%h 2>/dev/null) cmake=$(cmake --version | head -1) gcc=$(gcc -dumpfullversion)"
for p in "$@"; do
  case "$p" in
    fresh) fresh ;;
    a-min) configure_a a-min "" OFF OFF ;;
    a-gl)  configure_a a-gl "gl;linguist" ON ON ;;
    a-xcb) configure_a a-xcb "gl;linguist;xcb" ON ON ;;
    a-xcb-warm) for i in 1 2 3; do configure_a "a-xcb-warm$i" "gl;linguist;xcb" ON ON | grep -E "configure rc|build rc|selftest"; done ;;
    a-warm) for i in 1 2 3; do configure_a "a-min-warm$i" "" OFF OFF | grep -E "configure rc|build rc|selftest rc"; done ;;
    b) case_b ;;
    c) case_c ;;
  esac
done
note "S10 linux done load=$(cut -d' ' -f1-3 /proc/loadavg)"
