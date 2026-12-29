"""Local diagnostic process checks (NFR-14.4.9, K-130); synthetic data only."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import queue
import subprocess
import sys
import threading
import unittest
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
import scratch

CONFIG = None


class LoggingCli(unittest.TestCase):
    def setUp(self):
        self.work = CONFIG.root / str(uuid.uuid4())
        scratch.track(self, self.work)
        self.work.mkdir(parents=True)
        self.profile = self.work / 'profile'
        self.profile.mkdir()
        self.env = os.environ.copy()
        for name in ('AM_LOG_DIR', 'AM_LOG_LEVEL'):
            self.env.pop(name, None)
        for name in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
            self.env[name] = str(self.profile)

    def run_am(self, *args, expected=0, env=None):
        result = subprocess.run([str(CONFIG.am), *map(str, args)], cwd=self.work, env=env or self.env,
                                capture_output=True, encoding='utf8', errors='strict', timeout=60)
        self.assertEqual(result.returncode, expected, (args, result.stdout, result.stderr))
        return result

    def records(self, directory):
        records = []
        for path in directory.glob('am-*.jsonl'):
            self.assertRegex(path.name, r'^am-\d{8}T\d{6}Z-\d+(\.\d+)?\.jsonl$')
            content = path.read_text('utf8')
            if content:
                self.assertTrue(content.endswith('\n'))
            records += [json.loads(line) for line in content.splitlines()]
        return records

    def snapshot(self):
        return {str(path.relative_to(self.work)): hashlib.sha256(path.read_bytes()).hexdigest()
                for path in self.work.rglob('*') if path.is_file()}

    def test_default_logging(self):
        for key in ('LOCALAPPDATA', 'XDG_STATE_HOME'):
            self.assertEqual(Path(os.environ[key]).resolve(), CONFIG.am.parent.parent / 'test-state')
        directory = self.profile / ('AM' if os.name == 'nt' else 'am') / 'logs'
        def run_bytes(args, env):
            return subprocess.run([CONFIG.am, *args], cwd=self.work, env=env, capture_output=True, timeout=60)

        for command in (('version',), ('--version', '--json')):
            baseline = run_bytes(('--no-log', *command), self.env)
            self.assertEqual(baseline.returncode, 0)
            self.assertEqual(self.snapshot(), {})
            blocked = self.work / 'blocked'
            blocked.write_text('owner file')
            env = dict(self.env, LOCALAPPDATA=str(blocked), XDG_STATE_HOME=str(blocked))
            failed = run_bytes(command, env)
            self.assertEqual(failed.returncode, baseline.returncode)
            self.assertEqual(failed.stdout, baseline.stdout)
            self.assertEqual(failed.stderr, b'')
            blocked.unlink()
        self.run_am('--no-log', '--log-dir', directory, 'version')
        self.assertEqual(list(self.profile.iterdir()), [])
        self.run_am('version')
        self.assertEqual([r['event'] for r in self.records(directory)], ['app.start', 'app.exit'])
        self.run_am('--version')
        self.assertEqual(len(self.records(directory)), 4)

    def test_configuration(self):
        environment = self.env.copy()
        fallback = self.work / 'fallback'
        environment['AM_LOG_DIR'] = str(fallback)
        environment['AM_LOG_LEVEL'] = 'critical'
        explicit = self.work / 'explicit'
        self.run_am('--log-dir', explicit, '--log-level', 'info', 'version', env=environment)
        self.assertFalse(fallback.exists())
        rows = self.records(explicit)
        self.assertEqual([row['event'] for row in rows], ['app.start', 'app.exit'])
        self.assertEqual(rows[0]['fields']['command'], 'version')
        self.assertEqual(rows[-1]['fields']['exit_code'], 0)
        environment['AM_LOG_LEVEL'] = 'info'
        library = self.work / 'private-library-argument'
        self.run_am('--no-log', 'library', 'init', library)
        self.run_am('library', 'info', library, env=environment)
        rows = self.records(fallback)
        self.assertEqual(rows[0]['fields']['command'], 'library info')
        self.assertNotIn(str(library), json.dumps(rows))
        self.assertEqual(list(self.profile.iterdir()), [])

    def test_failures(self):
        blocked = self.work / 'not-a-directory'
        blocked.write_text('owner file')
        result = self.run_am('--log-dir', blocked, 'version')
        self.assertEqual(result.stderr, '')
        result = self.run_am('--log-dir', blocked, '--verbose', '--version')
        self.assertEqual(result.stderr.count('File logging is unavailable'), 1)
        self.assertEqual(blocked.read_text(), 'owner file')
        directory = self.work / 'logs'
        self.run_am('--log-dir', directory, 'library', 'info', self.work / 'missing', '--json', expected=4)
        rows = self.records(directory)
        self.assertIn('cli.error', [row['event'] for row in rows])
        self.assertEqual(rows[-1]['fields']['exit_code'], 4)
        self.run_am('--log-level', 'invalid', 'version', expected=2)

    def test_concurrent(self):
        directory = self.work / 'logs'
        command = [str(CONFIG.am), '--log-dir', str(directory), 'version']
        processes = [subprocess.Popen(command, cwd=self.work, env=self.env,
                                      stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding='utf8') for _ in range(2)]
        for process in processes:
            stdout, stderr = process.communicate(timeout=60)
            self.assertEqual(process.returncode, 0, (stdout, stderr))
        logs = list(directory.glob('am-*.jsonl'))
        self.assertEqual(len(logs), 2)
        rows = self.records(directory)
        self.assertEqual(len({row['pid'] for row in rows}), 2)
        self.assertEqual(len(rows), 4)

    def test_commit(self):
        source = self.work / 'input.bin'
        source.write_bytes(b'synthetic commit fixture')
        directory = self.work / 'logs'
        if os.name != 'nt':
            self.run_am('--log-dir', directory, '--log-level', 'debug', 'asset', 'create', source,
                        '-o', self.work / 'blocked.zip', '--json', expected=4)
            reason = 'Production writes require a verified fixed NTFS volume; debug commit logging is covered by injected-capability unit tests'
            print(reason)
            self.skipTest(reason)
        self.run_am('--log-dir', directory, 'asset', 'create', source, '-o', self.work / 'info.zip', '--json')
        self.assertNotIn('commit.phase', [row['event'] for row in self.records(directory)])
        self.run_am('--log-dir', directory, '--log-level', 'debug', 'asset', 'create', source,
                    '-o', self.work / 'debug.zip', '--json')
        phases = {row['fields']['phase'] for row in self.records(directory) if row['event'] == 'commit.phase'}
        self.assertEqual(phases, {'prepared', 'verified', 'committed', 'indexed'})

    def test_export(self):
        import zipfile
        directory = self.work / 'logs'
        directory.mkdir()
        record = {'ts': '2026-11-23T10:00:00.000Z', 'msg': 'PrivateOwnerCanary on PrivateHostCanary',
                  'fields': {'root': r'C:\Users\PrivateOwnerCanary\Secret', 'input': '/home/PrivateOwnerCanary/private.stl'},
                  'kinds': {'root': 'path', 'input': 'path'}}
        (directory / 'am-20261123T000000Z-123.jsonl').write_text(json.dumps(record) + '\nbroken JSON\n', encoding='utf8')
        environment = self.env.copy()
        environment.update(AM_LOG_DIR=str(directory), USERNAME='PrivateOwnerCanary', USER='PrivateOwnerCanary',
                           COMPUTERNAME='PrivateHostCanary', HOSTNAME='PrivateHostCanary')
        before = self.snapshot()
        output = self.work / 'diagnostic.zip'
        dry = json.loads(self.run_am('diag', 'export', output, '--dry-run', '--json', env=environment).stdout)
        self.assertTrue(dry['dry_run'])
        self.assertEqual(self.snapshot(), before)
        result = json.loads(self.run_am('diag', 'export', output, '--log-dir', directory, '--json', env=environment).stdout)
        self.assertTrue(result['logs_available'])
        with zipfile.ZipFile(output) as archive:
            combined = b''.join(archive.read(name) for name in archive.namelist()).lower()
            for private in (b'privateownercanary', b'privatehostcanary', b'c:\\users\\', b'/home/'):
                self.assertNotIn(private, combined)
            metadata = json.loads(archive.read('diagnostics.json'))
        version = json.loads((CONFIG.source / 'vcpkg.json').read_text('utf8'))['version-semver']
        self.assertEqual(metadata['app']['version'], version)
        sys.path.insert(0, str(CONFIG.pylib))
        import jsonschema
        schema = json.loads((CONFIG.source / 'schemas/diagnostics.v1.schema.json').read_text('utf8'))
        jsonschema.Draft202012Validator(schema, format_checker=jsonschema.FormatChecker()).validate(metadata)
        self.run_am('diag', 'export', output, '--json', expected=4)
        self.run_am('diag', 'export', self.work / 'bad.zip', '--since', 'bad', '--json', expected=2)
        self.run_am('diag', 'export', self.work / 'absent.zip', '--log-dir', self.work / 'missing', '--json', expected=4)
        self.assertFalse((self.work / 'absent.zip').exists())
        system_only = self.work / 'system.zip'
        value = json.loads(self.run_am('diag', 'export', system_only, '--json').stdout)
        self.assertFalse(value['logs_available'])
        missing_environment = self.env.copy()
        missing_environment['AM_LOG_DIR'] = str(self.work / 'unavailable' / 'blocked')
        (self.work / 'unavailable').write_text('owner file')
        value = json.loads(self.run_am('diag', 'export', self.work / 'fallback.zip', '--json', env=missing_environment).stdout)
        self.assertFalse(value['logs_available'])

    def test_killed(self):
        directory = self.work / 'logs'
        flags = subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0
        process = subprocess.Popen([str(CONFIG.helper), str(directory)], cwd=self.work, env=self.env,
                                   stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                   encoding='utf8', creationflags=flags)
        ready = queue.Queue()
        reader = threading.Thread(target=lambda: ready.put(process.stdout.readline()))
        reader.start()
        try:
            self.assertEqual(ready.get(timeout=30).strip(), 'READY')
            process.kill()
            process.wait(timeout=30)
            reader.join(timeout=30)
            self.assertFalse(reader.is_alive())
            rows = self.records(directory)
            self.assertEqual(len(rows), 1)
            self.assertEqual(rows[0]['event'], 'crash.test')
            self.assertEqual(rows[0]['level'], 'error')
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=30)
            reader.join(timeout=30)
            for stream in (process.stdin, process.stdout, process.stderr):
                stream.close()

    def test_live_quota(self):
        # A6-013. A different process enforces the quota while this family is still rotating.
        directory = self.work / 'logs'
        command = [str(CONFIG.helper), str(directory)]
        with subprocess.Popen([*command, 'rotate'], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, cwd=self.work, env=self.env, text=True) as writer:
            try:
                self.assertEqual(writer.stdout.readline().strip(), 'READY')
                family = {p: p.read_bytes() for p in directory.glob('*.jsonl')}
                self.assertEqual(len(family), 2)
                subprocess.run([*command, 'quota'], cwd=self.work, env=self.env, timeout=30, check=True)
                for path, content in family.items():
                    self.assertTrue(path.exists(), path)
                    self.assertEqual(path.read_bytes(), content)
            finally:
                writer.kill()
        subprocess.run([*command, 'quota'], cwd=self.work, env=self.env, timeout=30, check=True)
        self.assertFalse(any(path.exists() for path in family))

        # Both cleaners reach the same first candidate before either may delete.
        self.assertFalse(list(directory.glob('*.jsonl.lock')))
        for n in range(12):
            (directory / f'am-20010101T000000Z-99999999.{n}.jsonl').write_text('x')
        with subprocess.Popen([*command, 'clean'], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              cwd=self.work, env=self.env, text=True) as first, \
             subprocess.Popen([*command, 'clean'], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              cwd=self.work, env=self.env, text=True) as second:
            for process in (first, second):
                self.assertEqual(process.stdout.readline().strip(), 'READY')
            for process in (first, second):
                process.stdin.close()
            for process in (first, second):
                self.assertEqual(process.wait(timeout=30), 0)
        self.assertLessEqual(len(list(directory.glob('*.jsonl'))), 4)
        self.assertFalse(list(directory.glob('*.jsonl.lock')))

    def test_orphan(self):
        # A6-015. The writer has finished its ZIP but still owns its publication lease.
        command = [str(CONFIG.helper), str(self.work), 'diagnostic']
        with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                              cwd=self.work, env=self.env, text=True) as writer:
            try:
                self.assertEqual(writer.stdout.readline().strip(), 'READY')
                temporary, = self.work.glob('.am-diag-*.tmp')
                os.utime(temporary, (1_000_000_000, 1_000_000_000))
                self.run_am('diag', 'export', self.work / 'while-live.zip')
                self.assertTrue(temporary.exists())
            finally:
                writer.kill()
        self.assertFalse((self.work / 'unfinished.zip').exists())
        self.run_am('diag', 'export', self.work / 'after-crash.zip', '--dry-run')
        self.assertTrue(temporary.exists())
        self.run_am('diag', 'export', self.work / 'after-crash.zip')
        self.assertFalse(temporary.exists())


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding='utf8', errors='backslashreplace')
    parser = argparse.ArgumentParser()
    for name in ('am', 'root', 'helper', 'source', 'pylib'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--case', required=True)
    CONFIG = parser.parse_args()
    for name in ('am', 'root', 'helper', 'source', 'pylib'):
        setattr(CONFIG, name, getattr(CONFIG, name).resolve())
    unittest.main(argv=[__file__, 'LoggingCli.test_' + CONFIG.case])
