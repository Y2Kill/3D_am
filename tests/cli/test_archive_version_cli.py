"""Archive identity and refusal paths through the real CLI and host."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
import scratch

parser = argparse.ArgumentParser()
parser.add_argument('--am', type=Path, required=True)
parser.add_argument('--work', type=Path, required=True)
args, remaining = parser.parse_known_args()
engine_name = '7zip.dll' if args.am.suffix == '.exe' else 'lib7zip.so'
host_name = 'am-archive-host.exe' if args.am.suffix == '.exe' else 'am-archive-host'


class ArchiveVersion(unittest.TestCase):
    def run_version(self, executable, reverse=False):
        options = ['--version', '--json']
        if reverse:
            options.reverse()
        result = subprocess.run([str(executable.resolve()), *options], capture_output=True,
                                encoding='utf8', timeout=15)
        self.assertEqual(result.returncode, 0, result.stderr)
        return json.loads(result.stdout)['archive_engine']

    def copy_program(self, folder, host):
        # Only disposable build outputs; never a collection or library source.
        shutil.copy2(args.am, folder / args.am.name)
        for library in args.am.parent.glob('*.dll'):
            shutil.copy2(library, folder / library.name)
        if host:
            shutil.copy2(args.am.parent / host_name, folder / host_name)
            shutil.copy2(args.am.parent / engine_name, folder / engine_name)

    def test_identity_is_from_the_actual_built_engine(self):
        first = self.run_version(args.am)
        self.assertEqual(first, self.run_version(args.am, reverse=True))
        self.assertEqual(first['engine'], '7-zip')
        with (args.am.parent / engine_name).open('rb') as source:
            self.assertEqual(first['engine_sha256'], hashlib.file_digest(source, 'sha256').hexdigest())

    def test_missing_host_is_explicit_without_fallback(self):
        with scratch.Workspace(args.work) as area:
            folder = area.path
            self.copy_program(folder, False)
            value = self.run_version(folder / args.am.name)
            self.assertEqual(value, {'available': False, 'message_id': 'am.archive.host_unavailable'})
            area.succeed()

    def test_engine_digest_mismatch_is_explicit_before_loading(self):
        with scratch.Workspace(args.work) as area:
            folder = area.path
            self.copy_program(folder, True)
            (folder / engine_name).write_bytes(b'Not an executable library')
            value = self.run_version(folder / args.am.name)
            self.assertEqual(value, {'available': False, 'message_id': 'am.archive.host_unavailable'})
            area.succeed()


if __name__ == '__main__':
    unittest.main(argv=[__file__, *remaining])
