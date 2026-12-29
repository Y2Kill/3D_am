#!/usr/bin/env bash
# K-61. Run under an isolated user/mount namespace as in run_small_volume.py.
# unshare --user --map-root-user --mount bash tests/cli/catalog_readonly_volume.sh
set -euo pipefail
cd "$(dirname "$0")/../.."
export TMPDIR="$PWD/.cache/tmp-linux"
mkdir -p "$TMPDIR"
volume="$(mktemp -d "$TMPDIR/t087-XXXXXX")"
trap 'umount "$volume" && rmdir "$volume"' EXIT
# The ZIP commit path reserves at least 256 MiB (O-17).
mount -t tmpfs -o size=512m tmpfs "$volume"
bin="$PWD/build/linux-cli/bin"
"$bin/am_gen_library" --out "$volume/lib" --profile query-v1 --images 1 --count 1 --assume-capabilities --json
asset="$(basename "$(find "$volume/lib/assets" -type f -name '*.zip' -print -quit)" .zip)"
mount -o remount,bind,ro "$volume" "$volume"
findmnt --target "$volume" -n -o FSTYPE,OPTIONS | grep -E '^tmpfs +ro(,|$)'
"$bin/am_catalog_session_helper" memory "$volume/lib" "$asset"
test ! -e "$volume/lib/.am/cache/thumbs"
echo 'CatalogSession on read-only tmpfs: PASS'
