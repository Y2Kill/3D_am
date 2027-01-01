"""Package the Linux Release binaries or verify a relocated am-linux tree."""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build/linux-gui-release/bin"
DEST = ROOT / ".cache/gui-deploy/linux"
PACKAGE = ROOT / "packaging/linux"
LOCK = ROOT / "tools/qt/qt.lock.json"
HELP = "share/am/help"
HELP_LINK = "../share/am/help"
PROGRAMS = {"bin/am", "bin/am-gui"}
RUNPATH = {"bin": "$ORIGIN/../lib", "lib": "$ORIGIN", "plugins": "$ORIGIN/../../lib"}
# Only desktop-specific libraries can be absent on an offscreen verifier.
DESKTOP_LIBS = {
    "libxcb-glx.so.0", "libwayland-egl.so.1",
    "libwayland-client.so.0", "libwayland-cursor.so.0", "libX11-xcb.so.1",
    "libxkbcommon-x11.so.0", "libxcb.so.1", "libxcb-cursor.so.0",
    "libxcb-icccm.so.4", "libxcb-util.so.1", "libxcb-image.so.0",
    "libxcb-keysyms.so.1", "libxcb-randr.so.0", "libxcb-render.so.0",
    "libxcb-render-util.so.0", "libxcb-shape.so.0", "libxcb-shm.so.0",
    "libxcb-sync.so.1", "libxcb-xfixes.so.0", "libxcb-xkb.so.1",
}


def parse_inventory(text):
    names = set()
    for name in text.splitlines():
        path = PurePosixPath(name)
        if (not name or name in names or name != path.as_posix() or len(path.parts) < 2
                or path.is_absolute() or ".." in path.parts or "\\" in name or ":" in name):
            raise ValueError(f"Invalid or duplicate inventory entry: {name!r}")
        names.add(name)
    if not names:
        raise ValueError("Empty inventory")
    return names


def check_inventory(stage, expected):
    actual = set()
    for file in stage.rglob("*"):
        name = file.relative_to(stage).as_posix()
        if file.is_symlink():
            if name != "bin/help" or os.readlink(file) != HELP_LINK or not file.is_dir():
                raise ValueError(f"Unexpected link: {name}")
        elif file.is_dir():
            continue
        elif not file.is_file() or name == "bin/help" or not file.stat().st_size:
            raise ValueError(f"Expected non-empty file: {name}")
        actual.add(name)
    if expected != actual:
        raise ValueError(f"Inventory mismatch: missing={sorted(expected - actual)}, "
                         f"extra={sorted(actual - expected)}")


def qt_conf():
    return b"[Paths]\nPrefix=..\nPlugins=plugins\n"


def elf_paths(names):
    return {name: RUNPATH[name.split("/")[0]] for name in sorted(names)
            if name in PROGRAMS or name.startswith(("lib/", "plugins/"))}


def check_dynamic(output, expected):
    paths = re.findall(r"\((RPATH|RUNPATH)\)[^\n]*?\[([^\]]*)\]", output)
    if paths != [("RUNPATH", expected)]:
        raise ValueError(f"Expected RUNPATH {expected}, got {paths}")
    for needed in re.findall(r"\(NEEDED\)[^\n]*?\[([^\]]*)\]", output):
        if "/" in needed:
            raise ValueError(f"Non-relocatable dependency: {needed}")


def check_ldd(output, lib):
    missing = set()
    for line in output.splitlines():
        match = re.fullmatch(r"(\S+)\s+=>\s+(.+)", line.strip())
        if not match:
            if "not found" in line:
                raise ValueError(f"Unresolved dependency: {line.strip()}")
            continue
        name, target = match.groups()
        if target == "not found" and name in DESKTOP_LIBS:
            missing.add(name)
        elif target == "not found":
            raise ValueError(f"Unresolved dependency: {line.strip()}")
        elif name.startswith(("libQt6", "libicu")):
            resolved = re.sub(r"\s+\(0x[0-9a-fA-F]+\)$", "", target)
            if Path(resolved).resolve() != lib / name:
                raise ValueError(f"External Qt or ICU dependency: {line.strip()}")
    return missing


def kit_root():
    lock = json.loads(LOCK.read_text("utf8"))
    kit = lock["kits"]["linux"]
    default = ROOT / ".cache/qt" / lock["qt_version"] / kit["sdk_dir"]
    sdk = Path(os.environ.get("AM_QT_ROOT") or default).resolve()
    manifest = json.loads(sdk.with_suffix(".inventory.json").read_text("utf8"))
    archives = {a["name"] for a in kit["archives"] if not a.get("lupdate_only")}
    if (manifest["kit"] != kit["aqt_id"] or manifest["revision"] != lock["revision"]
            or manifest["lock_sha256"] != hashlib.sha256(LOCK.read_bytes()).hexdigest()
            or not archives <= set(manifest["archives"]) <= {a["name"] for a in kit["archives"]}):
        raise ValueError(f"Qt inventory does not match qt.lock.json: {sdk}")
    return sdk, lock["qt_version"], manifest["files"]


def kit_file(sdk, files, name):
    # The SDK has SONAME symlinks. Ship a regular file under each SONAME.
    source = sdk / name
    entry = files[name]
    if isinstance(entry, dict):
        if not source.is_symlink() or os.readlink(source) != entry["link"]:
            raise ValueError(f"Qt symlink changed: {source}")
        source = source.resolve(strict=True)
        entry = files[source.relative_to(sdk).as_posix()]
    if source.is_symlink() or not source.resolve().is_relative_to(sdk):
        raise ValueError(f"Unexpected Qt file: {name}")
    with source.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != entry:
            raise ValueError(f"Qt file changed: {name}")
    return source


def source_files(build, names, sdk, version, files, share):
    sources = {name: build / Path(name).name for name in PROGRAMS}
    for name in names:
        if name.startswith(("lib/libQt6", "lib/libicu", "plugins/")):
            sources[name] = kit_file(sdk, files, name)
        elif name.startswith("licenses/vcpkg/"):
            sources[name] = share / Path(name).stem / "copyright"
    for name in ("Apache-2.0", "GPL-3", "LGPL-3"):
        sources["licenses/" + name] = Path("/usr/share/common-licenses") / name
    sources["licenses/Lucide.txt"] = ROOT / "third_party/lucide/1.98.0/LICENSE"
    for name in ("ICU.txt", "Qt.txt", "THIRD_PARTY.md"):
        sources["licenses/" + name] = PACKAGE / name
    sources["licenses/qtbase.spdx"] = kit_file(sdk, files, f"sbom/qtbase-{version}.spdx")
    for file in (build / "help").rglob("*"):
        if file.is_file():
            relative = file.relative_to(build / "help")
            if file.read_bytes() != (ROOT / "docs/user" / relative).read_bytes():
                raise ValueError(f"Rebuild stale help: {relative}")
            sources[f"{HELP}/{relative.as_posix()}"] = file
    return sources


def stage_release(stage, sources, paths):
    for name, source in sources.items():
        target = stage / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
        if name in paths:
            target.chmod(0o755)
            # The pinned Qt libraries and plugins already have the correct
            # RUNPATH. ICU has legacy DT_RPATH, even though the text matches.
            if name in PROGRAMS or name.startswith("lib/libicu"):
                subprocess.run(["patchelf", "--set-rpath", paths[name], target], check=True)
    (stage / "bin/qt.conf").write_bytes(qt_conf())
    (stage / "bin/help").symlink_to(HELP_LINK, target_is_directory=True)


def clean_environment(work):
    env = {key: value for key, value in os.environ.items()
           if not key.startswith(("LD_", "QT_", "QML", "AM_GUI_"))}
    env.update(LC_ALL="C.UTF-8", TMPDIR=str(work), HOME=str(work),
               XDG_CACHE_HOME=str(work / "cache"), XDG_CONFIG_HOME=str(work / "config"))
    return env


def verify(stage, names, work, platform="offscreen"):
    stage = stage.resolve(strict=True)
    check_inventory(stage, names)
    if (stage / "bin/qt.conf").read_bytes() != qt_conf():
        raise ValueError("Unexpected bin/qt.conf")
    env = clean_environment(work)

    def run(*args):
        # Hypothesis: guard against a hung platform plugin.
        stderr = subprocess.STDOUT if args[0] == "ldd" else None
        return subprocess.check_output(args, cwd=work, env=env, stderr=stderr, text=True, timeout=60)

    missing = set()
    for name, expected in elf_paths(names).items():
        path = stage / name
        try:
            check_dynamic(run("readelf", "-d", path), expected)
            if name in PROGRAMS or name.startswith("plugins/"):
                missing.update(check_ldd(run("ldd", path), stage / "lib"))
        except ValueError as error:
            raise ValueError(f"{name}: {error}") from error
    if missing and platform != "offscreen":
        raise ValueError(f"Missing desktop libraries: {sorted(missing)}")
    if missing:
        print("Missing desktop libraries:", ", ".join(sorted(missing)), file=sys.stderr)
    output = run(stage / "bin/am-gui", "--selftest", "--config-dir", work / "settings",
                 "-platform", "offscreen")
    if not output.startswith("selftest=ok panels=5 qm_loaded=1 menu=1 config=1 indicator=1 "
                             "source=explicit path=") or "settings" not in output:
        raise ValueError(f"Unexpected selftest output: {output!r}")
    print(output.strip())
    if platform != "offscreen":
        frame = run(stage / "bin/am-gui", "--selftest-3d", "-platform", platform)
        if not re.match(r"^selftest_3d=ok renderer=\S", frame):
            raise ValueError(f"Unexpected 3D selftest output: {frame!r}")
        print(frame.strip())
    print(run(stage / "bin/am", "--version").strip())


def write_archive(stage, archive):
    with tarfile.open(archive, "w:gz") as bundle:
        bundle.add(stage, arcname=stage.name)


def deploy(build, names, work, platform="offscreen"):
    sdk, qt_version, files = kit_root()
    share = ROOT / ".cache/vcpkg-installed-linux/x64-linux/share"
    version = json.loads((ROOT / "vcpkg.json").read_text("utf8"))["version-semver"]
    stage = work / "am-linux"
    sources = source_files(build, names, sdk, qt_version, files, share)
    stage_release(stage, sources, elf_paths(names))
    verify(stage, names, work, platform)
    archive = work / f"am-linux-{version}.tar.gz"
    write_archive(stage, archive)
    print("Created", archive.replace(DEST / archive.name))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--bin-dir", type=Path, default=BUILD, help="Release bin directory")
    mode.add_argument("--verify", type=Path, metavar="DIR", help="Check an extracted bundle")
    parser.add_argument("--platform", choices=["offscreen", "xcb", "wayland"], default="offscreen",
                        help="Also verify a complete desktop runtime and a 3D frame on xcb or Wayland")
    args = parser.parse_args()
    if sys.platform != "linux":
        parser.error("Linux is required for deployment and verification")
    try:
        inventory = parse_inventory((PACKAGE / "gui-files.txt").read_text("utf8"))
        DEST.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=DEST) as temp:
            if args.verify:
                verify(args.verify, inventory, Path(temp), args.platform)
            else:
                deploy(args.bin_dir.resolve(), inventory, Path(temp), args.platform)
    except (OSError, KeyError, ValueError, subprocess.SubprocessError, tarfile.TarError) as error:
        parser.exit(1, f"Deployment failed: {error}\n")
