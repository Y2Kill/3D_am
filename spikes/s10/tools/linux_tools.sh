#!/usr/bin/env bash
# S10: autotools for vcpkg ports without admin rights.
# apt-get download + dpkg -x into .cache/s10/tools-root; hard-coded /usr paths in the scripts are rewritten
# to the unpacked location. Then runs linux_run.sh with that PATH and fresh vcpkg caches (cold build).
set -uo pipefail
root="$(pwd)"; S="$root/.cache/s10"; TR="$S/tools-root"; D="$S/tools-debs"
rm -rf "$TR" "$D"; mkdir -p "$TR" "$D"
pkgs="autoconf autoconf-archive automake libtool libtool-bin m4 autopoint gettext bison flex libltdl-dev"
( cd "$D" && apt-get download $pkgs ) 2>&1 | tail -2
for f in "$D"/*.deb; do dpkg -x "$f" "$TR"; done
( cd "$D" && sha256sum *.deb ) > "$S/tools-root.sha256"
echo "tools debs: $(ls "$D" | tr '\n' ' ')"
U="$TR/usr"
grep -rlI -e /usr/share/autoconf -e /usr/share/automake -e /usr/share/aclocal -e /usr/share/libtool \
  -e /usr/bin/m4 -e /usr/bin/autom4te -e /usr/share/gettext -e /usr/share/bison -e /usr/bin/auto -e /usr/bin/aclocal -e /usr/bin/libtoolize "$U/bin" "$U/share/autoconf" "$U/share/automake-"* 2>/dev/null |
while read -r f; do
  sed -i -e "s|/usr/share/autoconf|$U/share/autoconf|g" -e "s|/usr/share/automake|$U/share/automake|g" \
    -e "s|/usr/share/aclocal|$U/share/aclocal|g" -e "s|/usr/share/libtool|$U/share/libtool|g" \
    -e "s|/usr/bin/m4|$U/bin/m4|g" -e "s|/usr/bin/auto|$U/bin/auto|g" -e "s|/usr/bin/aclocal|$U/bin/aclocal|g" \
    -e "s|/usr/bin/libtoolize|$U/bin/libtoolize|g" \
    -e "s|/usr/share/gettext|$U/share/gettext|g" -e "s|/usr/share/bison|$U/share/bison|g" "$f"
done
for v in automake aclocal; do [ -e "$U/bin/$v" ] || ln -s "$(basename "$(ls "$U/bin/$v"-1.* | head -1)")" "$U/bin/$v"; done
export PATH="$U/bin:$PATH" ACLOCAL_PATH="$U/share/aclocal" BISON_PKGDATADIR="$U/share/bison" M4="$U/bin/m4"
for t in autoconf automake libtoolize m4 bison flex autopoint; do printf "%s: " $t; $t --version 2>&1 | head -1; done
# self-check: autoreconf a tiny project
T="$S/autotools-selfcheck"; rm -rf "$T"; mkdir -p "$T"; cd "$T"
printf 'AC_INIT([t],[1])\nAM_INIT_AUTOMAKE([foreign])\nLT_INIT\nAC_PROG_CC\nAC_CONFIG_FILES([Makefile])\nAC_OUTPUT\n' > configure.ac
printf 'lib_LTLIBRARIES=libt.la\nlibt_la_SOURCES=t.c\n' > Makefile.am; echo 'int t(void){return 1;}' > t.c
autoreconf -fi > ac.log 2>&1 && ./configure -q > cf.log 2>&1 && make -s > mk.log 2>&1 && echo "autotools selfcheck ok" || { echo "autotools selfcheck FAILED"; for l in ac.log cf.log mk.log; do [ -f $l ] && tail -n 15 $l; done; }
cd "$root"
grep -q "selfcheck ok" /dev/null
rm -rf "$S/vcpkg-bin" "$S/vcpkg-downloads" "$S"/build-a-*
bash "$root/spikes/s10/tools/linux_run.sh" "$@"
