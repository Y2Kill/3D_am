"""T-049 / K-40, K-41, K-44: real read-only CLI and atomic JSONL publication."""
import argparse
from contextlib import closing, contextmanager
import hashlib
import json
import os
from pathlib import Path
import signal
import sqlite3
import subprocess
import sys
import threading
import time
import unittest
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
import scratch

CONFIG = None


@contextmanager
def database(path):
    with closing(sqlite3.connect(path)) as connection:
        with connection:
            yield connection


class MatchCli(unittest.TestCase):
    def setUp(self):
        self.work = scratch.fresh(self, CONFIG.root)
        self.environment = os.environ.copy()
        for key in list(self.environment):
            if key.startswith('AM_LOG_'):
                self.environment.pop(key)
        profile = self.work / 'profile'
        profile.mkdir()
        for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
            self.environment[key] = str(profile)
        self.environment['AM_TEST_SCRATCH_PARENT'] = str(self.work)
        self.library = self.work / 'library'
        result = subprocess.run([CONFIG.am, 'library', 'init', self.library, '--json'], capture_output=True,
                                text=True, env=self.environment)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.ids = [str(uuid.UUID(int=(1 << 78) | (2 << 62) | n)) for n in range(1, 401)]
        self.populate(2)

    def populate(self, count):
        with database(self.library / '.am/index.sqlite') as db:
            db.execute("INSERT INTO meta(key,value) VALUES('writer_session','closed') "
                       "ON CONFLICT(key) DO UPDATE SET value='closed'")
            for number, asset in enumerate(self.ids[:count]):
                db.execute('INSERT OR IGNORE INTO assets(asset_id,revision,rel_path,zip_size,zip_mtime_ns,manifest_sha256,'
                           'format_major,format_minor,created_at,modified_at,manifest_json,set_sha256) '
                           'VALUES(?,1,?,\'0\',0,?,1,0,?,?,\'{}\',?)',
                           (asset, 'assets/' + asset + '.zip', 'f' * 64, '2026-12-11T00:00:00Z',
                            '2026-12-11T00:00:00Z', 'a' * 64))
                db.execute('INSERT OR IGNORE INTO files(asset_id,file_id,storage_path,name,name_key,size,sha256,origin_kind) '
                           'VALUES(?, ?,\'content/model.stl\',\'model.stl\',\'model.stl\',\'13\',?,\'imported\')',
                           (asset, str(uuid.UUID(int=(1 << 78) | (2 << 62) | (number + 1001))), '1' * 64))

    def run_am(self, *args, code=0):
        result = subprocess.run([CONFIG.am, 'dedup', 'run', self.library, *args], capture_output=True,
                                encoding='utf8', timeout=60, env=self.environment)
        self.assertEqual(result.returncode, code, (args, result.stdout, result.stderr))
        return result

    def test_json_pages_and_text_evidence(self):
        before = {p.name: hashlib.sha256(p.read_bytes()).hexdigest()
                  for p in (self.library / '.am').glob('*.sqlite')}
        first = self.run_am('--json', '--page-size', '1')
        second = self.run_am('--json', '--page-size', '10')
        rows = [json.loads(line) for line in first.stdout.splitlines()]
        self.assertEqual([r['type'] for r in rows], ['pair', 'group', 'summary'])
        self.assertEqual(first.stdout, second.stdout)
        self.assertEqual({e['method'] for e in rows[0]['evidence']}, {'name_size', 'set_equal', 'sha256_file'})
        self.assertIn('Matching assets', first.stderr)
        plain = self.run_am('--page-size', '1').stdout
        self.assertIn('Asset A', plain)
        self.assertIn('same_file (exact)', plain)
        self.assertIn('min-jaccard=0.3', plain)
        self.assertIn('near-jaccard=0.9', plain)
        self.assertIn('Edges:', plain)
        self.assertEqual(before, {p.name: hashlib.sha256(p.read_bytes()).hexdigest()
                                  for p in (self.library / '.am').glob('*.sqlite')})

    def test_atomic_out_and_usage_errors(self):
        target = self.work / 'pairs.jsonl'
        self.run_am('--out', target, '--json')
        original = target.read_bytes()
        self.assertEqual(json.loads(original.splitlines()[-1])['pairs'], 1)
        self.run_am('--out', target, '--json', code=4)
        self.assertEqual(target.read_bytes(), original)
        self.assertEqual(list(self.work.glob('.am-dedup-*')), [])
        self.run_am('--mode', 'deep', code=2)
        invalid = self.run_am('--group-by', 'sha256_input', '--json', code=2)
        self.assertIn('same_input', invalid.stderr)
        self.run_am('--near-jaccard', '0.2', code=2)
        self.run_am('--min-jaccard', '0.2', code=2)
        self.run_am('--page-size', '0', code=2)

    def test_incompatible_index_is_not_rebuilt(self):
        for key in ('minhash_algo', 'name_key_algo'):
            with database(self.library / '.am/index.sqlite') as db:
                old = db.execute('SELECT value FROM meta WHERE key=?', (key,)).fetchone()[0]
                db.execute('UPDATE meta SET value=\'other\' WHERE key=?', (key,))
            result = self.run_am('--json', code=4)
            self.assertEqual(json.loads(result.stdout)['error']['message_id'], 'am.match.index_rebuild_required')
            with database(self.library / '.am/index.sqlite') as db:
                self.assertEqual(db.execute('SELECT value FROM meta WHERE key=?', (key,)).fetchone()[0], 'other')
                db.execute('UPDATE meta SET value=? WHERE key=?', (old, key))
        with database(self.library / '.am/index.sqlite') as db:
            db.execute('PRAGMA user_version=2')
        self.run_am('--json', code=4)
        with database(self.library / '.am/index.sqlite') as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0], 2)

    def test_ctrl_c_removes_partial_file(self):
        self.populate(400)
        target = self.work / 'cancelled.jsonl'
        flags = subprocess.CREATE_NEW_PROCESS_GROUP if os.name == 'nt' else 0
        process = subprocess.Popen([CONFIG.am, 'dedup', 'run', self.library, '--out', target, '--page-size', '1'],
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf8',
                                   creationflags=flags, env=self.environment)
        errors = []
        ready = threading.Event()

        def read_errors():
            for line in process.stderr:
                errors.append(line)
                if 'Matching assets ' in line:
                    ready.set()

        reader = threading.Thread(target=read_errors)
        reader.start()
        try:
            self.assertTrue(ready.wait(30), ''.join(errors))
            process.send_signal(signal.CTRL_BREAK_EVENT if os.name == 'nt' else signal.SIGINT)
            output = process.stdout.read()
            process.wait(timeout=30)
            reader.join(timeout=30)
            self.assertEqual(process.returncode, 3, (output, ''.join(errors)))
            self.assertFalse(target.exists())
            self.assertEqual(list(self.work.glob('.am-dedup-*')), [])
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=30)
            reader.join(timeout=30)
            process.stdout.close()
            process.stderr.close()

    def test_writer_held_allows_read_only_cli(self):
        marker = self.work / 'writer.ready'
        holder = subprocess.Popen([CONFIG.helper, 'hold', self.library, marker], stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, encoding='utf8', env=self.environment)
        try:
            deadline = time.monotonic() + 30
            while not marker.exists() and holder.poll() is None and time.monotonic() < deadline:
                time.sleep(0.01)
            self.assertTrue(marker.exists(), 'Writer did not reach its ownership barrier')
            before = {p.name: hashlib.sha256(p.read_bytes()).hexdigest()
                      for p in (self.library / '.am').glob('*.sqlite')}
            rows = [json.loads(line) for line in self.run_am('--json').stdout.splitlines()]
            self.assertEqual(rows[-1]['pairs'], 1)
            self.assertIsNone(holder.poll())
            self.assertEqual(before, {p.name: hashlib.sha256(p.read_bytes()).hexdigest()
                                      for p in (self.library / '.am').glob('*.sqlite')})
        finally:
            Path(str(marker) + '.release').write_text('release', encoding='utf8')
            try:
                output, errors = holder.communicate(timeout=30)
                self.assertEqual(holder.returncode, 0, (output, errors))
            finally:
                if holder.poll() is None:
                    holder.kill()
                    holder.communicate(timeout=30)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--helper', type=Path)
    parser.add_argument('--case', required=True)
    CONFIG = parser.parse_args()
    CONFIG.am = CONFIG.am.resolve()
    CONFIG.root = CONFIG.root.resolve()
    CONFIG.helper = (CONFIG.helper or CONFIG.am.with_name(
        'am_writer_process_helper.exe' if os.name == 'nt' else 'am_writer_process_helper')).resolve()
    unittest.main(argv=[__file__, 'MatchCli.test_' + CONFIG.case])
