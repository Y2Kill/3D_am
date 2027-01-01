"""Windows release checks on the actual build and disposable files."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from unittest import mock
import unittest

ROOT = Path(__file__).resolve().parents[2]


sys.path.insert(0, str(Path(__file__).parent))
import deploy_windows as deploy


def image(delay=False):
    # One raw section with one import and a null descriptor.
    data = bytearray(1024)
    data[:2] = b"MZ"
    struct.pack_into("<I", data, 60, 64)
    struct.pack_into("<4sHH12xHHH", data, 64, b"PE", 0x8664, 1, 240, 0, 0x20b)
    struct.pack_into("<I", data, 88 + 108, 16)
    struct.pack_into("<III", data, 88 + 240 + 12, 4096, 512, 512)
    struct.pack_into("<II", data, 88 + 112 + 8 * (13 if delay else 1), 4096, 64)
    struct.pack_into("<I", data, 512, 1)
    struct.pack_into("<I", data, 512 + (4 if delay else 12), 4200)
    data[616:627] = b"missing.dll"
    return data


class Deployment(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory(dir=ROOT / ".cache")
        self.addCleanup(work.cleanup)
        self.stage = Path(work.name)

    def test_icons(self):
        import ctypes as ct
        kernel = ct.WinDLL("kernel32", use_last_error=True)
        kernel.LoadLibraryExW.restype = kernel.FindResourceW.restype = ct.c_void_p
        kernel.LoadResource.restype = kernel.LockResource.restype = ct.c_void_p

        def resource(kind, number):
            entry = ct.c_void_p(kernel.FindResourceW(module, number, kind))
            if not entry:
                return None
            data = ct.c_void_p(kernel.LoadResource(module, entry))
            return ct.string_at(kernel.LockResource(data), kernel.SizeofResource(module, entry))

        for exe in ("am.exe", "am-archive-host.exe", "am-gui.exe"):
            module = ct.c_void_p(kernel.LoadLibraryExW(str(BIN / exe), None, 2))  # LOAD_LIBRARY_AS_DATAFILE
            self.assertTrue(module, exe)
            try:
                group = resource(14, 1)  # RT_GROUP_ICON
                if exe != "am-gui.exe":
                    self.assertIsNone(group, exe)
                    continue
                self.assertIsNotNone(group)
                self.assertEqual(struct.unpack_from("<HHH", group), (0, 1, 8))
                for i, size in enumerate((16, 20, 24, 32, 40, 48, 64, 256)):
                    w, h, image = struct.unpack_from("<BB10xH", group, 6 + 14 * i)
                    self.assertEqual((w or 256, h or 256), (size, size))
                    png = ROOT / f"packaging/icons/am-{size}.png"
                    self.assertEqual(resource(3, image), png.read_bytes())  # RT_ICON
            finally:
                kernel.FreeLibrary(module)

    def test_lucide(self):
        rows = json.loads((ROOT / "packaging/windows/components.json").read_text("utf8"))
        self.assertEqual(rows["Lucide"]["tables"], "lucide_tables.inc")
        self.assertIn("licenses/Lucide.txt", deploy.EXPECTED.read_text("utf8").splitlines())
        source = ROOT / "third_party/lucide" / rows["Lucide"]["version"] / "LICENSE"
        (self.stage / "Lucide.txt").write_bytes(source.read_bytes())
        deploy.windows_licenses.write_index(self.stage, {"Lucide": rows["Lucide"]})
        self.assertIn("Lucide 1.98.0", (self.stage / "THIRD_PARTY.md").read_text("utf8"))

    def test_missing_dll(self):
        (self.stage / "app.exe").write_bytes(image())
        (self.stage / "missing.dll").write_bytes(image().replace(b"missing.dll", b"user32.dll\0"))
        deploy.check_imports(self.stage)
        (self.stage / "missing.dll").unlink()
        with self.assertRaisesRegex(ValueError, "app.exe: unresolved import missing.dll"):
            deploy.check_imports(self.stage)

    def test_unknown_plugin_imports(self):
        folder = self.stage / "platforms"
        folder.mkdir()
        for delay, kind in [(False, "import"), (True, "delay import")]:
            (folder / "plugin.dll").write_bytes(image(delay))
            with self.assertRaisesRegex(ValueError, f"plugin.dll: unresolved {kind} missing.dll"):
                deploy.check_imports(self.stage)

    def test_malformed_image(self):
        (self.stage / "bad.exe").write_bytes(b"MZ")
        with self.assertRaisesRegex(ValueError, "bad.exe"):
            deploy.check_imports(self.stage)

    def test_missing_or_empty_license(self):
        row = dict(text="notice.txt", version="1", license="MIT", source="https://example.org/")
        for empty in (False, True):
            if empty:
                (self.stage / "notice.txt").write_bytes(b" ")
            with self.assertRaisesRegex(ValueError, "Missing license for Example"):
                deploy.windows_licenses.write_index(self.stage, {"Example": row})

    def test_extra_file(self):
        manifest = self.stage / "expected.txt"
        with mock.patch.object(deploy, "EXPECTED", manifest), mock.patch.object(deploy, "ROOT", self.stage):
            (self.stage / "system-dlls.txt").touch()
            manifest.write_text("expected.txt\nsystem-dlls.txt", encoding="utf8")
            deploy.inventory(self.stage)
            (self.stage / "extra.pdb").touch()
            with self.assertRaisesRegex(ValueError, "extra.pdb"):
                deploy.inventory(self.stage)

    def test_version(self):
        version = json.loads((ROOT / "vcpkg.json").read_text("utf8"))["version-semver"]
        core, _, beta = version.partition("-beta.")
        numeric = [int(n) for n in core.split(".")] + [int(beta or 0)]
        for name in ("am.exe", "am-gui.exe", "am-archive-host.exe"):
            script = ("$v=(Get-Item -LiteralPath './" + name + "').VersionInfo; "
                      "$v | Select-Object FileVersion,ProductVersion,IsPreRelease,FileMajorPart,FileMinorPart,"
                      "FileBuildPart,FilePrivatePart,ProductMajorPart,ProductMinorPart,ProductBuildPart,"
                      "ProductPrivatePart | ConvertTo-Json")
            props = json.loads(subprocess.check_output(["powershell.exe", "-NoProfile", "-Command", script],
                                                       cwd=BIN))
            for key in ("File", "Product"):
                self.assertEqual(props[key + "Version"], version, name)
                self.assertEqual([props[key + part + "Part"] for part in ("Major", "Minor", "Build", "Private")],
                                 numeric, name)
            self.assertEqual(props["IsPreRelease"], bool(beta))


if __name__ == "__main__":
    BIN = Path(sys.argv.pop(1)).resolve()
    unittest.main()
