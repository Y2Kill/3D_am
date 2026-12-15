"""Exercise the Qt lock, install refusal, and offline file verification."""
import json
from pathlib import Path
import runpy
import shutil
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
qt = runpy.run_path(str(ROOT / "tools/qt/fetch_qt.py"))
LOCK = json.loads(qt["LOCK"].read_text("utf8"))


class QtLockTests(unittest.TestCase):
    def test_preset_matches_locked_kit(self):
        presets = json.loads((ROOT / "CMakePresets.json").read_text("utf8"))
        windows = next(p for p in presets["configurePresets"] if p["name"] == "windows")
        suffix = LOCK["qt_version"] + "/" + LOCK["kits"]["windows"]["sdk_dir"]
        self.assertEqual(windows["cacheVariables"]["AM_QT_ROOT"], "${sourceDir}/.cache/qt/" + suffix)

    def test_bad_archive_precedes_install(self):
        parent = ROOT / ".cache/t066"
        parent.mkdir(exist_ok=True, parents=True)
        with tempfile.TemporaryDirectory(dir=parent) as scratch:
            cache = Path(scratch)
            directory = cache / "qt-archives"
            directory.mkdir()
            kit = LOCK["kits"]["windows"]
            archive = kit["archives"][0]
            # Damage a disposable copy, keeping its size unchanged.
            source = ROOT / ".cache/qt-archives" / archive["name"]
            if source.is_file():
                copy = directory / source.name
                shutil.copyfile(source, copy)
                with copy.open("r+b") as stream:
                    first = stream.read(1)[0]
                    stream.seek(0)
                    stream.write(bytes([first ^ 1]))
            else:
                (directory / archive["name"]).write_bytes(b"corrupt archive")
            with self.assertRaisesRegex(ValueError, archive["name"]):
                qt["fetch"](cache, "windows", offline=True)
            self.assertFalse((cache / "qt" / LOCK["qt_version"] / kit["sdk_dir"]).exists())

    def test_check_detects_changed_missing_and_extra_files(self):
        parent = ROOT / ".cache/t066"
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent) as scratch:
            cache = Path(scratch)
            kit = LOCK["kits"]["windows"]
            sdk = cache / "qt" / LOCK["qt_version"] / kit["sdk_dir"]
            sdk.mkdir(parents=True)
            (sdk / "changed").write_bytes(b"a")
            (sdk / "missing").write_bytes(b"b")
            manifest = dict(files=qt["inventory"](sdk), revision=LOCK["revision"],
                            lock_sha256=qt["sha256"](qt["LOCK"]), sdk_path=str(sdk),
                            kit=kit["aqt_id"], archives=[a["name"] for a in kit["archives"]])
            sdk.with_suffix(".inventory.json").write_text(json.dumps(manifest))
            qt["fetch"](cache, "windows", check=True)
            (sdk / "changed").write_bytes(b"z")
            (sdk / "missing").unlink()
            (sdk / "extra").touch()
            with self.assertRaisesRegex(ValueError, "changed, extra, missing"):
                qt["fetch"](cache, "windows", check=True)


if __name__ == "__main__":
    unittest.main()
