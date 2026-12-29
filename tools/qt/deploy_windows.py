"""Stage, inventory and smoke-test the Release Windows Widgets application."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build/win-gui-release/bin"
DEST = ROOT / ".cache/gui-deploy/Release"
EXPECTED = ROOT / "packaging/windows/gui-files.txt"


def digest(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").digest()


def copy_application(stage):
    # The bin directory is shared with CLI and tests. Follow only the app-local
    # imports of the GUI and its archive host. windeployqt supplies Qt DLLs and
    # the QPA plugins. The host loads the engine by path, so no import names it.
    local = {p.name.lower(): p for p in BUILD.glob("*.dll")}
    pending = [BUILD / name for name in ("am-gui.exe", "am-archive-host.exe", "7zip.dll")]
    while pending:
        source = pending.pop()
        target = stage / source.name
        if target.exists():
            continue
        shutil.copy2(source, target)
        output = subprocess.check_output(["dumpbin", "/nologo", "/dependents", str(source)])
        for raw in output.splitlines():
            name = raw.strip().lower()
            if re.fullmatch(rb"[\w.+-]+\.dll", name) and not name.startswith(b"qt6"):
                dependency = local.get(name.decode("ascii"))
                if dependency:
                    pending.append(dependency)


def stage_release(stage):
    lock = json.loads((ROOT / "tools/qt/qt.lock.json").read_text("utf8"))
    kit = ROOT / ".cache/qt" / lock["qt_version"] / lock["kits"]["windows"]["sdk_dir"]
    copy_application(stage)
    licenses = stage / "licenses/vcpkg"
    licenses.mkdir(parents=True)
    for port in ("7zip", "fmt", "pugixml", "spdlog"):
        source = ROOT / ".cache/vcpkg-installed/x64-windows/share" / port / "copyright"
        shutil.copy2(source, licenses / (port + ".txt"))
    if not (BUILD / "help/gui/index.md").is_file():
        raise ValueError("Missing built-in User Guide")
    shutil.copytree(BUILD / "help", stage / "help")
    subprocess.run([kit / "bin/windeployqt.exe", "--release", "--dir", stage,
                    "--no-compiler-runtime", "--no-system-d3d-compiler", "--no-system-dxc-compiler",
                    "--no-opengl-sw", "--no-translations", "--no-network", "--skip-plugin-types",
                    "generic,networkinformation,tls", "--include-plugins", "qoffscreen",
                    stage / "am-gui.exe"], check=True)
    (stage / "qt.conf").write_text("[Paths]\nPrefix=.\nPlugins=.\nTranslations=translations\n",
                                   encoding="utf8")
    icu = stage / "icuuc.dll"
    if icu.exists():
        if digest(icu) != digest(Path(os.environ["SystemRoot"]) / "System32/icuuc.dll"):
            raise ValueError("Unexpected non-system icuuc.dll")
        icu.unlink()


def verify(stage, offscreen_only):
    actual = {p.relative_to(stage).as_posix() for p in stage.rglob("*") if p.is_file()}
    if not EXPECTED.is_file():
        raise ValueError(f"Missing Release inventory {EXPECTED.name}. Staged files: {sorted(actual)}")
    expected = set(EXPECTED.read_text("utf8").splitlines())
    if not (stage / "help/gui/index.md").is_file():
        raise ValueError("Missing deployed User Guide")
    for source in (BUILD / "help").rglob("*"):
        if source.is_file():
            relative = source.relative_to(BUILD)
            expected.add(relative.as_posix())
            if digest(source) != digest(stage / relative):
                raise ValueError(f"Help file changed during deployment: {relative}")
    if expected != actual:
        raise ValueError(f"Release inventory mismatch: missing={sorted(expected - actual)}, "
                         f"extra={sorted(actual - expected)}")
    env = dict(os.environ, PATH=str(Path(os.environ["SystemRoot"]) / "System32"))
    for key in ("QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "QML_IMPORT_PATH", "QML2_IMPORT_PATH"):
        env.pop(key, None)
    # The host greets with the engine it verified and stops at the end of input.
    proc = subprocess.run([stage / "am-archive-host.exe"], cwd=stage.parent, env=env, input=b"",
                          stdout=subprocess.PIPE, timeout=60)
    engine = re.search(rb'"engine_sha256":"([0-9a-f]{64})"', proc.stdout)
    if not engine or engine[1].decode() != digest(stage / "7zip.dll").hex():
        raise ValueError(f"Archive host is unusable (exit {proc.returncode}): {proc.stdout[:300]!r}")
    print("archive host: engine verified")
    for mode in (["offscreen"] if offscreen_only else ["offscreen", "windows"]):
        env["QT_QPA_PLATFORM"] = mode
        # Hypothesis: process guard for a hung platform plugin.
        proc = subprocess.run([stage / "am-gui.exe", "--selftest",
                               "--config-dir", stage.parent / "settings"], cwd=stage, env=env,
                              stdout=subprocess.PIPE, text=True, check=True, timeout=60)
        if not proc.stdout.startswith("selftest=ok panels=5 qm_loaded=1 menu=1 config=1 indicator=1 "
                                      "source=explicit path=") or "settings" not in proc.stdout:
            raise ValueError(f"Unexpected selftest output: {proc.stdout!r}")
        print(f"{mode}: {proc.stdout.strip()}")
        if mode == "windows":
            frame = subprocess.run([stage / "am-gui.exe", "--selftest-3d"], cwd=stage, env=env,
                                   stdout=subprocess.PIPE, text=True, check=True, timeout=60)
            if not re.match(r"^selftest_3d=ok renderer=\S", frame.stdout):
                raise ValueError(f"Unexpected 3D selftest output: {frame.stdout!r}")
            print(frame.stdout.strip())


def deploy(offscreen_only):
    DEST.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=DEST.parent) as work:
        stage = Path(work) / "Release"
        stage.mkdir()
        stage_release(stage)
        verify(stage, offscreen_only)
        previous = Path(work) / "previous"
        if DEST.exists():
            DEST.rename(previous)
        try:
            stage.rename(DEST)
        except OSError:
            if previous.exists():
                previous.rename(DEST)
            raise
    print(f"Verified Release deployment: {DEST}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--offscreen-only", action="store_true", help="Hosted runner without a desktop")
    try:
        deploy(parser.parse_args().offscreen_only)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Deployment failed: {error}\n")
