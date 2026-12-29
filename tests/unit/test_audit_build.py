"""Offline regressions for the build and architecture checks (T-084)."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / 'tools/arch_check'))
import arch_check


class BuildContracts(unittest.TestCase):
    def test_transitive_dependencies(self):
        # A8-003. A CMake interface target has no architectural level of its own.
        with tempfile.TemporaryDirectory(dir=ROOT / '.cache') as tmp:
            dot = Path(tmp, 'arch_check', 'targets.dot')
            dot.parent.mkdir()
            for src, dst, allowed in [('am_foundation', 'Qt6::Core', False),
                                      ('am_storage', 'am_jobs', False),
                                      ('am_services', 'am_storage', True),
                                      ('am_application', 'Qt6::Widgets', True)]:
                with self.subTest(src=src, dst=dst), patch.object(arch_check.subprocess, 'run') as run:
                    run.return_value.returncode = 0
                    dot.write_text(f'"node0" [ label = "{src}" ];\n"node1" [ label = "bridge" ];\n'
                                   f'"node2" [ label = "{dst}" ];\n'
                                   '"node0" -> "node1";\n"node1" -> "node2";\n', encoding='utf8')
                    errors = arch_check.check_cmake_graph(Path(tmp))
                    if allowed:
                        self.assertEqual(errors, [])
                    else:
                        self.assertIn(f'{src} -> bridge -> {dst}', '\n'.join(errors))

    def test_only_host_executable_is_a_process_boundary(self):
        # A8-002 / A8-003. A library with the same name must not bypass ADR-0040.
        with tempfile.TemporaryDirectory(dir=ROOT / '.cache') as tmp:
            dot = Path(tmp, 'arch_check', 'targets.dot')
            dot.parent.mkdir()
            for shape in ('egg', 'octagon'):
                with self.subTest(shape=shape), patch.object(arch_check.subprocess, 'run') as run:
                    run.return_value.returncode = 0
                    dot.write_text('"node0" [ label = "am_cli" ];\n'
                                   f'"node1" [ label = "am_archive_host", shape = {shape} ];\n'
                                   '"node2" [ label = "7zip::7zip" ];\n'
                                   '"node0" -> "node1";\n"node1" -> "node2";\n', encoding='utf8')
                    errors = arch_check.check_cmake_graph(Path(tmp))
                    self.assertEqual(bool(errors), shape != 'egg', errors)

    def test_no_silent_ci_success(self):
        # A8-004. Script mode reaches the missing-package branch without a compiler or network.
        with tempfile.TemporaryDirectory(dir=ROOT / '.cache') as tmp:
            script = Path(tmp, 'no_gtest.cmake')
            script.write_text('set(AM_REQUIRE_PYTHON_TESTS ON)\nset(AM_FETCH_GTEST OFF)\n'
                              'set(CMAKE_DISABLE_FIND_PACKAGE_GTest ON)\n'
                              'include(tests/CMakeLists.txt)\n', encoding='utf8')
            run = subprocess.run(['cmake', '-P', script], cwd=ROOT, capture_output=True)
            self.assertNotEqual(run.returncode, 0)
            self.assertIn(b'GoogleTest', run.stderr)

    def test_default_packages_can_be_disabled(self):
        # A8-005. Do not install or resolve packages to inspect the manifest.
        manifest = json.loads((ROOT / 'vcpkg.json').read_text(encoding='utf8'))
        for feature, package in [('tests', 'gtest'), ('cli', 'cli11')]:
            with self.subTest(feature=feature):
                self.assertNotIn(package, manifest['dependencies'])
                self.assertIn(feature, manifest['default-features'])
                self.assertEqual(manifest['features'][feature]['dependencies'], [package])


if __name__ == '__main__':
    unittest.main()
