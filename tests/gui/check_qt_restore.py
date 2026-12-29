"""Repeat the online and two offline installations at one private prefix on Windows."""
import json
import os
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def check_restore():
    qt = runpy.run_path(str(ROOT / "tools/qt/fetch_qt.py"))
    if qt["host"]() != "windows":
        raise ValueError("This acceptance check requires the Windows Debug GUI build")
    exe = ROOT / "build/win-debug/bin/am-gui.exe"
    if not exe.is_file():
        raise ValueError("Build win-debug with tools/build_gui.cmd first")
    if not (exe.parent / "help/gui/index.md").is_file():
        raise ValueError("Missing help/gui/index.md in the Debug build")
    work = ROOT / ".cache/t066"
    work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="restore-", dir=work) as directory:
        cache = Path(directory).resolve()
        fetch = qt["fetch"]
        sdk = fetch(cache, "windows")
        inventory = sdk.with_suffix(".inventory.json")
        reference = json.loads(inventory.read_text("utf8"))["files"]
        for name in ("sdk", "sdk-and-venv"):
            paths = [sdk]
            if name == "sdk-and-venv":
                paths.append(cache / "qt" / f"venv-windows-cp3{sys.version_info.minor}")
            for path in paths:
                if not path.resolve().is_relative_to(cache):
                    raise ValueError(f"Expected test directory inside {cache}")
                shutil.rmtree(path)
            fetch(cache, "windows", offline=True)
            fetch(cache, "windows", check=True)
            if json.loads(inventory.read_text("utf8"))["files"] != reference:
                raise ValueError(f"{name}: offline installation differs from online installation")
            system = Path(os.environ["SystemRoot"]) / "System32"
            env = dict(os.environ, PATH=os.pathsep.join(map(str, (sdk / "bin", system))),
                       QT_PLUGIN_PATH=str(sdk / "plugins"), QT_QPA_PLATFORM="offscreen")
            env.pop("QT_QPA_PLATFORM_PLUGIN_PATH", None)
            proc = subprocess.run([exe, "--selftest", "--config-dir", cache / "settings"], cwd=cache, env=env, check=True,
                                  capture_output=True, text=True)
            if not proc.stdout.startswith("selftest=ok panels=5 qm_loaded=1 menu=1 config=1 indicator=1 "
                                          "source=explicit path=") or "settings" not in proc.stdout:
                raise ValueError(f"{name}: unexpected selftest output {proc.stdout!r}")
            print(f"{name}: {len(reference)} identical files, {proc.stdout.strip()}")


if __name__ == "__main__":
    check_restore()
