#!/usr/bin/env bash
# S10: dev headers for prebuilt Qt without admin rights.
# apt-get download fetches .deb files (no root), dpkg -x unpacks them into .cache/s10/sysroot.
# Nothing is installed into the system. Broken .so symlinks are pointed at the system runtime libraries.
set -uo pipefail
root="$(pwd)"; S="$root/.cache/s10"; SR="$S/sysroot"; D="$S/debs"
rm -rf "$SR" "$D"; mkdir -p "$SR" "$D"
pkgs="libgl-dev libglx-dev libegl-dev libopengl-dev libgles-dev libglvnd-dev mesa-common-dev libvulkan-dev"
t0=$(date +%s)
( cd "$D" && apt-get download $pkgs ) 2>&1 | tail -3
for f in "$D"/*.deb; do dpkg -x "$f" "$SR"; done
echo "debs: $(ls "$D" | tr '\n' ' ')"
( cd "$D" && sha256sum *.deb ) > "$S/sysroot.sha256"
L="$SR/usr/lib/x86_64-linux-gnu"
for l in "$L"/*.so; do
  [ -e "$l" ] && continue
  b="$(basename "$l")"; sys="$(ls /usr/lib/x86_64-linux-gnu/"$b".* 2>/dev/null | head -1)"
  [ -n "$sys" ] && ln -sf "$sys" "$l" && echo "relinked $b -> system runtime"
done
echo "sysroot seconds=$(( $(date +%s)-t0 )) size=$(du -sh "$SR" | cut -f1)"
ls "$SR/usr/include/GL" | tr '\n' ' '; echo

qp="$S/qt-b/6.10.2/gcc_64"; src="$root/spikes/s10"
for gl in ON OFF; do
  b="$S/build-b2-gl$gl"; rm -rf "$b"
  cmake -S "$src" -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$qp;$SR/usr" \
    -DOPENGL_INCLUDE_DIR="$SR/usr/include" -DOPENGL_opengl_LIBRARY="$L/libOpenGL.so" \
    -DOPENGL_glx_LIBRARY="$L/libGLX.so" -DOPENGL_gl_LIBRARY="$L/libGL.so" \
    -DOPENGL_egl_LIBRARY="$L/libEGL.so" -DOPENGL_EGL_INCLUDE_DIR="$SR/usr/include" \
    -DPROBE_WITH_GL=$gl -DPROBE_WITH_LINGUIST=ON > "$S/b2-gl$gl.configure.log" 2>&1
  rc=$?; echo "b2 gl=$gl configure rc=$rc"
  [ $rc -ne 0 ] && { grep -aE "CMake Error|Could NOT|not found" "$S/b2-gl$gl.configure.log" | head -10; continue; }
  t0=$(date +%s); cmake --build "$b" > "$S/b2-gl$gl.build.log" 2>&1; rc=$?
  echo "b2 gl=$gl build rc=$rc seconds=$(( $(date +%s)-t0 ))"
  [ $rc -ne 0 ] && { tail -15 "$S/b2-gl$gl.build.log"; continue; }
  "$b/am_qt_probe" --selftest; echo "b2 gl=$gl selftest rc=$?"
  PROBE_LANG=de "$b/am_qt_probe" --selftest | grep -E "qm_loaded|title"
done
