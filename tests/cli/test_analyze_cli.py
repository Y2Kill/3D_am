"""T-045: CLI levels, publication, reuse, redaction and real cancellation."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import queue
import signal
import subprocess
import sys
import threading
import unittest
import uuid
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
import scratch

CONFIG = None


class AnalyzeCli(unittest.TestCase):
    def setUp(self):
        self.work = CONFIG.root / str(uuid.uuid4())
        scratch.track(self, self.work)
        self.source = self.work / 'source'
        self.source.mkdir(parents=True)
        self.env = os.environ.copy()
        profile = self.work / 'profile'
        profile.mkdir()
        for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
            self.env[key] = str(profile)
        self.env.pop('AM_LOG_DIR', None)
        self.env.pop('AM_LOG_LEVEL', None)
        self.counter = 0
        self.artifact = scratch.ArtifactProducer(CONFIG.reports, self.id())

    def am(self, *arguments, code=0):
        result = subprocess.run([str(CONFIG.am), *map(str, arguments)], cwd=self.work, env=self.env,
                                capture_output=True, text=True, encoding='utf8', timeout=120)
        self.assertEqual(result.returncode, code, (result.stdout, result.stderr))
        return result

    def analyze(self, level, *options, code=0, source=None):
        self.counter += 1
        output = self.work / ('out-' + str(self.counter))
        result = self.am('analyze', source or self.source, '--level', level, '--out', output, '--json', *options, code=code)
        if code == 0:
            report = json.loads((output / 'report.json').read_text('utf8'))
            sys.path.insert(0, str(CONFIG.pylib))
            import jsonschema
            schema = json.loads((CONFIG.source / 'schemas/analysis.v1.schema.json').read_text('utf8'))
            jsonschema.Draft202012Validator(schema).validate(report)
            (self.artifact.path / (str(self.counter) + '.json')).write_bytes((output / 'report.json').read_bytes())
            self.assertFalse((output / '.am-analyze-tmp').exists())
            self.assertFalse((output / '.am-analyze-lock').exists())
            return json.loads(result.stdout), report, output
        self.assertFalse((output / 'report.json').exists())
        self.assertFalse((output / '.am-analyze-tmp').exists())
        return json.loads(result.stdout), None, output

    def snapshot(self):
        return {str(p.relative_to(self.source)): (p.stat().st_size, p.stat().st_mtime_ns,
                hashlib.sha256(p.read_bytes()).hexdigest()) for p in self.source.rglob('*') if p.is_file()}

    def test_levels(self):
        (self.source / 'part.stl').write_bytes(b'abc')
        with zipfile.ZipFile(self.source / 'input.zip', 'w') as archive:
            archive.writestr('part.bin', b'payload', compress_type=zipfile.ZIP_DEFLATED)
        before = self.snapshot()
        for level in ('inventory', 'structure', 'deep'):
            summary, report, output = self.analyze(level)
            self.assertEqual(summary['command'], 'analyze')
            self.assertEqual(summary['objects'], len(report['objects']))
            self.assertEqual(report['level'], level)
            self.assertEqual(self.snapshot(), before)
            if level == 'inventory':
                self.assertTrue(all('detected' not in o and 'sha256' not in o for o in report['objects']))
            else:
                part = next(o for o in report['objects'] if o['path'] == 'input.zip!/part.bin')
                self.assertEqual(part.get('sha256'), hashlib.sha256(b'payload').hexdigest() if level == 'deep' else None)
            md = (output / 'report.md').read_text('utf8')
            for heading in ('Conditions', 'Completeness and limits', 'Summary', 'Volumes', 'Candidate proposals', 'Problems', 'Limitations'):
                self.assertIn('## ' + heading, md)
        plain = self.am('analyze', self.source, '--level', 'inventory', '--out', self.work / 'plain')
        self.assertIn('Analysis:', plain.stdout)
        (self.artifact.path / 'plain.json').write_bytes((self.work / 'plain/report.json').read_bytes())

    def test_exit_codes(self):
        (self.source / 'part.bin').write_bytes(b'owner')
        self.am('analyze', self.source, '--out', self.work / 'missing-level', '--json', code=2)
        self.am('analyze', self.source, '--level', 'invalid', '--out', self.work / 'invalid-level', '--json', code=2)
        result = self.am('analyze', self.source, '--level', 'inventory', '--out', self.source / 'bad', '--json', code=2)
        self.assertEqual(json.loads(result.stdout)['error']['message_id'], 'am.analyze.out_inside_input')
        owner = self.work / 'owner'
        owner.mkdir()
        (owner / 'keep').write_bytes(b'keep')
        self.am('analyze', self.source, '--level', 'inventory', '--out', owner, '--json', code=2)
        self.assertEqual((owner / 'keep').read_bytes(), b'keep')
        self.analyze('structure', '--profile', self.work / 'missing.toml', code=2)
        self.analyze('structure', source=self.work / 'missing-source', code=4)
        self.analyze('structure', '--reuse', self.work / 'missing-report.json', code=2)

    def test_redact(self):
        (self.source / 'origin.url').write_text('[InternetShortcut]\nURL=https://example.invalid/secret\n', 'utf8')
        _, report, output = self.analyze('deep', '--redact')
        self.assertTrue(report['redacted'])
        self.assertTrue(all('path' not in root for root in report['roots']))
        for name in ('report.json', 'report.md'):
            data = (output / name).read_text('utf8')
            for secret in ('http', str(self.source), self.env['USERPROFILE'], self.env.get('USERNAME', ''), self.env.get('COMPUTERNAME', '')):
                if secret:
                    self.assertNotIn(secret.lower(), data.lower())
        self.analyze('deep', '--reuse', output / 'report.json', code=2)

    def test_reuse(self):
        (self.source / 'part.bin').write_bytes(b'payload')
        _, first, previous = self.analyze('deep')
        _, second, _ = self.analyze('deep', '--reuse', previous / 'report.json')
        part = next(o for o in second['objects'] if o['path'] == 'part.bin')
        self.assertTrue(part['reused'])
        self.assertEqual(part['sha256_source'], 'reused_stat')
        self.assertEqual(part['sha256'], hashlib.sha256(b'payload').hexdigest())
        self.assertGreater(second['reuse']['reused'], 0)
        (self.source / 'part.bin').write_bytes(b'changed')
        _, changed, _ = self.analyze('deep', '--reuse', previous / 'report.json')
        self.assertFalse(next(o for o in changed['objects'] if o['path'] == 'part.bin')['reused'])
        invalid = self.work / 'invalid.json'
        first['objects'][0]['status'] = 'incomplete'
        first['objects'][0].pop('limit', None)
        invalid.write_text(json.dumps(first), 'utf8')
        self.analyze('deep', '--reuse', invalid, code=2)

    def test_signal(self):
        source = self.source / 'large.bin'
        scratch.sparse_file(source, 1 << 30)
        before = source.stat()
        output = self.work / 'cancelled'
        flags = subprocess.CREATE_NEW_PROCESS_GROUP if os.name == 'nt' else 0
        process = subprocess.Popen([str(CONFIG.am), 'analyze', str(self.source), '--level', 'deep', '--out', str(output), '--json'],
                                   cwd=self.work, env=self.env, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                   text=True, encoding='utf8', creationflags=flags)
        ready, errors = queue.Queue(), []

        def read_events():
            for line in process.stderr:
                errors.append(line)
                if 'Analyzing sources...' in line:
                    ready.put(True)
            ready.put(False)

        reader = threading.Thread(target=read_events)
        reader.start()
        try:
            self.assertTrue(ready.get(timeout=30), errors)
            process.send_signal(signal.CTRL_BREAK_EVENT if os.name == 'nt' else signal.SIGINT)
            process.wait(timeout=30)
            stdout = process.stdout.read()
            reader.join(timeout=30)
            self.assertEqual(process.returncode, 3, (stdout, errors))
            self.assertFalse((output / 'report.json').exists())
            self.assertFalse((output / 'report.md').exists())
            self.assertFalse((output / '.am-analyze-tmp').exists())
            self.assertEqual((source.stat().st_size, source.stat().st_mtime_ns), (before.st_size, before.st_mtime_ns))
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=30)
            reader.join(timeout=30)
            process.stdout.close()
            process.stderr.close()


@scratch.runner
def run_case():
    # The runner publishes this run's artifacts as ready only on success;
    # without it atexit marks them failed and they are retained forever.
    unittest.main(argv=[__file__, 'AnalyzeCli.test_' + CONFIG.case])


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding='utf8', errors='backslashreplace')
    parser = argparse.ArgumentParser()
    for name in ('am', 'root', 'source', 'pylib', 'reports'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--case', required=True)
    CONFIG = parser.parse_args()
    for name in ('am', 'root', 'source', 'pylib', 'reports'):
        setattr(CONFIG, name, getattr(CONFIG, name).resolve())
    run_case()
