"""T-104, ADR-0043, ADR-0021, ADR-0047. No Linux tools or SDK required."""
import hashlib
import importlib.util
from pathlib import Path
import tarfile
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("deploy_linux", Path(__file__).with_name("deploy_linux.py"))
deploy = importlib.util.module_from_spec(spec)
spec.loader.exec_module(deploy)


class BundleTest(unittest.TestCase):
    def setUp(self):
        cache = deploy.ROOT / ".cache"
        cache.mkdir(exist_ok=True)
        temp = tempfile.TemporaryDirectory(dir=cache)
        self.addCleanup(temp.cleanup)
        self.work = Path(temp.name)
        self.stage = self.work / "moved bundle"
        self.names = deploy.parse_inventory((deploy.PACKAGE / "gui-files.txt").read_text("utf8"))

    def test_inventory_lines(self):
        self.assertEqual(deploy.parse_inventory("bin/am\r\nbin/am-gui\r\n"), deploy.PROGRAMS)
        for text in ("", "bin/am\n\n", "bin/am\nbin/am", "../bin/am", "lib/../file",
                     "/bin/am", "C:/bin/am", "bin\\am", "./bin/am", "lib//file"):
            with self.subTest(text=text), self.assertRaises(ValueError):
                deploy.parse_inventory(text)

    def test_inventory_exact(self):
        (self.stage / "bin").mkdir(parents=True)
        (self.stage / "bin/am").write_bytes(b"CLI")
        (self.stage / "bin/am-gui").write_bytes(b"GUI")
        deploy.check_inventory(self.stage, deploy.PROGRAMS)
        (self.stage / "bin/am").unlink()
        (self.stage / "bin/test").write_bytes(b"extra")
        with self.assertRaisesRegex(ValueError, "missing=.*bin/am.*extra=.*bin/test"):
            deploy.check_inventory(self.stage, deploy.PROGRAMS)

    def test_release_layout_and_help(self):
        guide = deploy.ROOT / "docs/user"
        expected = {"share/am/help/cli.md"}
        for file in (guide / "gui").rglob("*"):
            if file.suffix in {".md", ".png"} and file.name != "README.md":
                expected.add("share/am/help/" + file.relative_to(guide).as_posix())
        self.assertEqual({n for n in self.names if n.startswith("share/")}, expected)
        self.assertTrue({"bin/help", "bin/qt.conf", "licenses/LGPL-3", "licenses/ICU.txt",
                         "plugins/platforms/libqxcb.so", "plugins/platforms/libqwayland.so",
                         "plugins/platforms/libqoffscreen.so", "lib/libQt6WaylandClient.so.6",
                         "plugins/wayland-shell-integration/libxdg-shell.so", "lib/libQt6OpenGL.so.6",
                         "plugins/xcbglintegrations/libqxcb-glx-integration.so",
                         "plugins/xcbglintegrations/libqxcb-egl-integration.so",
                         "plugins/wayland-graphics-integration-client/libqt-plugin-wayland-egl.so"} <= self.names)
        self.assertFalse(any("OpenGLWidgets" in name for name in self.names))
        self.assertTrue({"libxcb-glx.so.0", "libwayland-egl.so.1"} <= deploy.DESKTOP_LIBS)
        for name in self.names:
            if name.startswith("lib/"):
                self.assertRegex(name, r"^lib/lib(Qt6\w+\.so\.6|icu\w+\.so\.73)$")
        self.assertFalse(any("Qt6Network" in name or "Qt6Qml" in name for name in self.names))

    def test_runpath_rules(self):
        paths = deploy.elf_paths(self.names)
        self.assertEqual(paths["bin/am"], "$ORIGIN/../lib")
        self.assertEqual(paths["bin/am-gui"], "$ORIGIN/../lib")
        self.assertEqual(paths["plugins/platforms/libqxcb.so"], "$ORIGIN/../../lib")
        self.assertEqual(paths["lib/libicuuc.so.73"], "$ORIGIN")
        self.assertNotIn("bin/qt.conf", paths)
        self.assertNotIn("bin/help", paths)
        for name, rule in paths.items():
            parent = (self.stage / name).parent
            self.assertEqual(Path(rule.replace("$ORIGIN", str(parent))).resolve(), self.stage / "lib")

    def test_readelf(self):
        good = " 0x000000000000001d (RUNPATH) Library runpath: [$ORIGIN/../lib]\n"
        deploy.check_dynamic(" (NEEDED) Shared library: [libQt6Gui.so.6]\n" + good, "$ORIGIN/../lib")
        for output in ("", good * 2, good.replace("RUNPATH", "RPATH"),
                       good.replace("$ORIGIN", "/build/bin"), good.replace("lib]", "lib:/opt/Qt]"),
                       good + "(NEEDED) Shared library: [/build/libQt6Gui.so.6]",
                       good + "(RPATH) Library rpath: [/build]"):
            with self.subTest(output=output), self.assertRaises(ValueError):
                deploy.check_dynamic(output, "$ORIGIN/../lib")

    def test_ldd(self):
        lib = self.stage / "lib"
        output = (f"\tlibQt6Core.so.6 => {self.stage}/bin/../lib/libQt6Core.so.6 (0x1234)\n"
                  f"\tlibicuuc.so.73 => {lib}/libicuuc.so.73 (0xabc)\n"
                  "\tlibc.so.6 => /lib/libc.so.6 (0x1)\n\t/lib64/ld-linux-x86-64.so.2 (0x2)\n"
                  "\tlibxcb-cursor.so.0 => not found\n")
        self.assertEqual(deploy.check_ldd(output, lib), {"libxcb-cursor.so.0"})
        for bad in ("libQt6Core.so.6 => not found", "libicuuc.so.73 => /usr/lib/libicuuc.so.73 (0x123)",
                    "libQt6Gui.so.6 => /opt/qt/libQt6Gui.so.6 (0x123)", "libfoo.so => not found",
                    "libxcb-unknown.so.0 => not found", "version 'GLIBC_2.39' not found"):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                deploy.check_ldd(output + bad, lib)

    def test_kit_hash(self):
        name = "lib/libQt6Core.so.6"
        source = self.work / name
        source.parent.mkdir()
        source.write_bytes(b"kit")
        files = {name: hashlib.sha256(b"kit").hexdigest()}
        self.assertEqual(deploy.kit_file(self.work, files, name), source)
        source.write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "Qt file changed"):
            deploy.kit_file(self.work, files, name)

    def test_input_mapping(self):
        build = self.work / "bin"
        share = self.work / "vcpkg"
        sdk = self.work / "sdk"
        guide = build / "help/gui/index.md"
        guide.parent.mkdir(parents=True)
        guide.write_bytes((deploy.ROOT / "docs/user/gui/index.md").read_bytes())
        with patch.object(deploy, "kit_file", side_effect=lambda root, files, name: root / name):
            sources = deploy.source_files(build, self.names, sdk, "6.10.2", {}, share)
        self.assertTrue({"licenses/Lucide.txt", "licenses/THIRD_PARTY.md"} <= self.names)
        self.assertEqual(sources["licenses/Lucide.txt"], deploy.ROOT / "third_party/lucide/1.98.0/LICENSE")
        self.assertIn("Lucide 1.98.0", sources["licenses/THIRD_PARTY.md"].read_text("utf8"))
        self.assertEqual(sources["bin/am"], build / "am")
        self.assertEqual(sources["share/am/help/gui/index.md"], guide)
        self.assertEqual(sources["licenses/vcpkg/sqlite3.txt"], share / "sqlite3/copyright")
        self.assertEqual(sources["licenses/qtbase.spdx"], sdk / "sbom/qtbase-6.10.2.spdx")
        for name in self.names:
            if name.startswith(("lib/", "plugins/")):
                self.assertEqual(sources[name], sdk / name)

    def test_staging_and_archive(self):
        sample = self.work / "input"
        sample.write_bytes(b"sample")
        names = {"bin/am", "bin/am-gui", "lib/libicuuc.so.73", "lib/libQt6Core.so.6",
                 "plugins/platforms/libqxcb.so", "share/am/help/gui/index.md"}
        # Creating a real directory symlink requires privileges on Windows.
        with patch.object(deploy.subprocess, "run") as run, \
                patch.object(Path, "symlink_to", autospec=True) as link:
            deploy.stage_release(self.stage, dict.fromkeys(names, sample), deploy.elf_paths(names))
        link.assert_called_once_with(self.stage / "bin/help", "../share/am/help", target_is_directory=True)
        self.assertEqual({tuple(call.args[0]) for call in run.call_args_list}, {
            ("patchelf", "--set-rpath", "$ORIGIN/../lib", self.stage / "bin/am"),
            ("patchelf", "--set-rpath", "$ORIGIN/../lib", self.stage / "bin/am-gui"),
            ("patchelf", "--set-rpath", "$ORIGIN", self.stage / "lib/libicuuc.so.73")})
        self.assertEqual((self.stage / "bin/qt.conf").read_bytes(), b"[Paths]\nPrefix=..\nPlugins=plugins\n")
        archive = self.work / "bundle.tar.gz"
        deploy.write_archive(self.stage, archive)
        with tarfile.open(archive, "r:gz") as bundle:
            self.assertEqual({m.name for m in bundle if m.isfile()},
                             {self.stage.name + "/" + n for n in names | {"bin/qt.conf"}})

    def test_environment(self):
        with patch.dict(deploy.os.environ, {"QT_PLUGIN_PATH": "/sdk", "LD_LIBRARY_PATH": "/build",
                                            "AM_GUI_HELP_TEST_ROOT": "/source", "LD_PRELOAD": "fake"}):
            env = deploy.clean_environment(self.work)
        self.assertFalse({"QT_PLUGIN_PATH", "LD_LIBRARY_PATH", "LD_PRELOAD", "AM_GUI_HELP_TEST_ROOT"} & env.keys())

    def test_verify_relocated(self):
        (self.stage / "bin").mkdir(parents=True)
        (self.stage / "bin/qt.conf").write_bytes(deploy.qt_conf())
        paths = deploy.elf_paths(self.names)
        seen = set()
        missing = False
        frame = "selftest_3d=ok renderer=Mesa"
        draws = []

        def output(args, **kwargs):
            if args[0] == "readelf":
                name = args[2].relative_to(self.stage).as_posix()
                seen.add(("readelf", name))
                return f"(RUNPATH) Library runpath: [{paths[name]}]"
            if args[0] == "ldd":
                seen.add(("ldd", args[1].relative_to(self.stage).as_posix()))
                if missing:
                    return "libxcb-glx.so.0 => not found"
                return "libc.so.6 => /lib/libc.so.6 (0x123)"
            if args[0] == self.stage / "bin/am-gui":
                if args[1] == "--selftest-3d":
                    self.assertEqual(args[2], "-platform")
                    draws.append(args[3])
                    return frame
                self.assertEqual(args[1:], ("--selftest", "--config-dir", self.work / "settings",
                                             "-platform", "offscreen"))
                seen.add(("run", "bin/am-gui"))
                return "selftest=ok panels=5 qm_loaded=1 menu=1 config=1 indicator=1 source=explicit path=~/settings"
            self.assertEqual(args, (self.stage / "bin/am", "--version"))
            seen.add(("run", "bin/am"))
            return "am 0.1.0"

        with patch.object(deploy, "check_inventory"), patch("builtins.print"), \
                patch.object(deploy.subprocess, "check_output", side_effect=output):
            deploy.verify(self.stage, self.names, self.work)
            self.assertFalse(draws)
            for platform in ("xcb", "wayland"):
                deploy.verify(self.stage, self.names, self.work, platform)
            self.assertEqual(draws, ["xcb", "wayland"])
            frame = "selftest_3d=ok renderer="
            with self.assertRaisesRegex(ValueError, "3D selftest"):
                deploy.verify(self.stage, self.names, self.work, "xcb")
            missing = True
            with self.assertRaisesRegex(ValueError, "Missing desktop"):
                deploy.verify(self.stage, self.names, self.work, "xcb")
            with patch.object(deploy.sys, "stderr"):
                deploy.verify(self.stage, self.names, self.work)
        self.assertEqual(seen, {("readelf", n) for n in paths}
                         | {("ldd", n) for n in paths if n.startswith(("bin/", "plugins/"))}
                         | {("run", n) for n in deploy.PROGRAMS})


if __name__ == "__main__":
    unittest.main()
