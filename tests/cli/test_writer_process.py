"""T-037: real owner/queue processes; no product test flags or external paths."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
import hashlib
import json
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import time
import uuid
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / 'tests/e2e'))
from run_e2e import index_snapshot, equal


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


class Processes:
    def __init__(self, args):
        self.args = args
        self.work = args.work.resolve() / args.case / str(uuid.uuid4())
        if not self.work.is_relative_to(ROOT / '.cache'):
            raise ValueError('Process fixtures must remain in project cache')
        self.work.mkdir(parents=True)
        self.env = os.environ.copy()
        for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
            self.env[key] = str(self.work)
        self.env.pop('AM_LOG_DIR', None)
        self.children = []
        self.facts = {'case': args.case, 'platform': sys.platform, 'req': 'K-123|K-121|NFR-14.4.3|ADR-0031',
                      'capabilities': 'request-local helper; product policy unchanged', 'lock_release_seconds': []}

    def command(self, exe, *args, codes=(0,)):
        result = subprocess.run([str(exe), *map(str, args)], cwd=ROOT, env=self.env,
                                capture_output=True, encoding='utf8', timeout=120)
        if result.returncode not in codes:
            raise AssertionError(f'{args}: exit {result.returncode}\n{result.stdout}\n{result.stderr}')
        return result

    def helper(self, mode, root, *args, codes=(0,)):
        result = self.command(self.args.helper, mode, root, *args, codes=codes)
        return json.loads(result.stdout)

    def am(self, *args, codes=(0,)):
        return self.command(self.args.am, *args, '--json', '--verbose', codes=codes)

    def seed(self, name='library', count=4):
        root = self.work / name
        return root, self.helper('seed', root, '-', count)

    def spawn(self, exe, *args):
        log = (self.work / ('child-' + str(len(self.children)) + '.log')).open('w', encoding='utf8')
        child = subprocess.Popen([str(exe), *map(str, args)], cwd=ROOT, env=self.env, stdout=log, stderr=log)
        self.children.append((child, log))
        return child

    def wait(self, condition, child=None):
        until = time.monotonic() + 60  # hypothesis: stalled-process guard, not a latency target
        while not condition():
            if child is not None and child.poll() is not None:
                raise AssertionError('Child exited before its barrier; see child log')
            if time.monotonic() >= until:
                raise AssertionError('Child readiness guard expired')
            time.sleep(.01)

    def barrier(self, mode, root):
        marker = self.work / ('barrier-' + str(len(self.children)))
        child = self.spawn(self.args.helper, mode, root, marker)
        self.wait(marker.exists, child)
        return child, marker

    @staticmethod
    def rows(root):
        with closing(sqlite3.connect(root / '.am/state.sqlite')) as db:
            db.row_factory = sqlite3.Row
            return {r['job_id']: dict(r) for r in db.execute('SELECT * FROM jobs ORDER BY job_id')}

    @staticmethod
    def sql(root, sql, params=()):
        with closing(sqlite3.connect(root / '.am/state.sqlite')) as db:
            db.execute(sql, params)
            db.commit()

    @staticmethod
    def snapshot(root):
        data = {}
        for kind in ('userdata', 'state'):
            with closing(sqlite3.connect(root / '.am' / (kind + '.sqlite'))) as db:
                tables = [r[0] for r in db.execute("SELECT name FROM sqlite_schema WHERE type='table' ORDER BY name")]
                data[kind] = {t: db.execute('SELECT * FROM "' + t.replace('"', '""') + '"').fetchall() for t in tables}
        data['index'] = index_snapshot(root / '.am/index.sqlite', 'rebuild')
        data['zips'] = {str(p.relative_to(root)): sha(p) for where in ('assets', 'trash') for p in (root / where).rglob('*.zip')}
        data['config'] = sha(root / 'am-library.toml')
        return data

    def writer(self, root, command, *args):
        if os.name == 'nt':
            return self.am('library', command, root, *args, codes=(0, 4))
        result = self.command(self.args.helper, command, root, *args, codes=(0, 4))
        return result

    def recovered(self, root, child):
        start = time.perf_counter()
        child.kill(); child.wait(timeout=30)
        self.helper('try', root)
        self.facts['lock_release_seconds'].append(time.perf_counter() - start)

    def owner(self):
        root, seed = self.seed()
        child, marker = self.barrier('run_barrier', root)
        before = self.snapshot(root)
        job = seed['job_id']; asset = seed['assets'][0]
        ready = next((root / 'assets').rglob('*.zip'))
        plan = self.work / 'plan.json'
        scan = self.command(self.args.am, 'import', 'scan', self.work / 'source.stl', '--plan', plan, '--json')
        assert scan.returncode == 0
        library_commands = [('rebuild',), ('sync',), ('sync', '--full'), ('trash', asset),
                            ('restore', asset), ('purge', asset, '--yes'), ('copy', asset),
                            ('add-ready', ready), ('verify', '--full'), ('verify', '--enqueue')]
        commands = [('library', op[0], root, *op[1:]) for op in library_commands]
        commands += [('jobs', op, root, job) for op in ('pause', 'resume', 'cancel', 'retry')]
        commands += [('jobs', 'move', root, job, '--last'), ('jobs', 'run', root),
                     ('jobs', 'enqueue-dev', root), ('jobs', 'answer', root, job, 'continue'),
                     ('import', 'run', '--plan', plan, '--library', root),
                     ('import', 'run', '--plan', plan, '--library', root, '--enqueue-only')]
        if os.name == 'nt':
            commands.append(('export', root, asset, '--to', self.work, '--enqueue-only'))
        expected = 'am.library.locked' if os.name == 'nt' else 'am.library.storage_read_only'
        for command in commands:
            result = self.am(*command, codes=(4,))
            assert expected in result.stdout + result.stderr, (command, result.stdout, result.stderr)
            assert 'open_read_only' in result.stdout + result.stderr, (command, result.stdout, result.stderr)
            equal(before, self.snapshot(root), '/second-writer')
        if os.name != 'nt':
            result = self.helper('try', root, codes=(4,))
            assert result['error'] == 'am.library.locked'
            assert 'open_read_only' in result['actions']
        self.facts['W-1'] = len(commands)
        for command in [('library', 'info', root), ('library', 'list', root), ('library', 'log', root),
                        ('jobs', 'list', root), ('jobs', 'show', root, job)]:
            result = self.am(*command)
            assert 'recovery_pending' not in result.stdout + result.stderr
            if command[:2] == ('library', 'info'):
                assert json.loads(result.stdout)['owner'] == 'locked'
                assert 'Another process currently owns library writes' in result.stderr
            if command[:2] == ('jobs', 'show'):
                record = json.loads(result.stdout)
                assert record['state'] == 'running' and record['progress']['done'] is not None
            equal(before, self.snapshot(root), '/reader')
        for selection in ([], ['--files', 'all']):
            target = self.work / ('export-full' if not selection else 'export-models')
            target.mkdir()
            result = self.am('export', root, asset, '--to', target, *selection)
            assert list(target.glob('*.zip')), result.stdout
            for output in target.glob('*.zip'):
                with zipfile.ZipFile(output) as archive:
                    assert archive.testzip() is None
            equal(before, self.snapshot(root), '/export-reader')
        self.facts['W-2'] = 'read commands and both export modes preserve every table and ZIP'
        result = self.helper('try', root, codes=(4,))
        assert 'writer-test-A' in result['detail']
        self.facts['W-4'] = result
        self.facts['Q-7'] = 'second jobs run rejected; original job remains on its first attempt'
        assert self.rows(root)[job]['attempt'] == 1
        self.recovered(root, child)
        record = self.rows(root)[job]
        assert record['state'] == 'queued' and record['attempt'] == 1
        self.facts['W-3'] = 'OS lock released by process death; no lock-file deletion'
        self.sql(root, "UPDATE jobs SET params_json=? WHERE job_id=?", (json.dumps({'steps': record['progress_done'] + 5}), job))
        self.helper('run', root)
        assert self.rows(root)[job]['state'] == 'succeeded'

    def window(self):
        for mode in ('preflight', 'check_window'):
            root, _ = self.seed(mode)
            # Force the existing database-check observer on both old and new code.
            with closing(sqlite3.connect(root / '.am/index.sqlite')) as db:
                db.execute("UPDATE meta SET value='open' WHERE key='writer_session'"); db.commit()
            child, marker = self.barrier(mode, root)
            before = self.snapshot(root)
            result = self.helper('try', root, codes=(4,))
            assert result['error'] == 'am.library.locked'
            equal(before, self.snapshot(root), '/window')
            Path(str(marker) + '.release').write_text('continue')
            assert child.wait(timeout=60) == 0
        self.facts['W-5'] = 'owner held before decisions and during full read-only checks'

    def queue(self):
        # Q-1 and Q-2 use the real am jobs run on Windows. The Linux helper uses
        # the very same JobService, with only request-local storage capabilities.
        root, seed = self.seed('Q1')
        job = seed['job_id']
        exe, argv = (self.args.am, ['jobs', 'run', root, '--json']) if os.name == 'nt' else (self.args.helper, ['run', root])
        child = self.spawn(exe, *argv)
        self.wait(lambda: self.rows(root)[job]['progress_done'] not in (None, 0), child)
        self.recovered(root, child)
        record = self.rows(root)[job]
        assert (record['state'], record['attempt']) == ('queued', 1)
        self.sql(root, 'UPDATE jobs SET params_json=? WHERE job_id=?', (json.dumps({'steps': record['progress_done'] + 5}), job))
        self.helper('run', root)
        assert (self.rows(root)[job]['state'], self.rows(root)[job]['attempt']) == ('succeeded', 2)
        self.facts['Q-1'] = 'progress persisted; recovery preserves attempt; next execution increments it'
        root, seed = self.seed('Q2'); job = seed['job_id']
        for attempt in (1, 2, 3):
            old = self.rows(root)[job]['progress_done'] or 0
            exe, argv = (self.args.am, ['jobs', 'run', root, '--json']) if os.name == 'nt' else (self.args.helper, ['run', root])
            child = self.spawn(exe, *argv)
            self.wait(lambda: (self.rows(root)[job]['progress_done'] or 0) > old, child)
            self.recovered(root, child)
            row = self.rows(root)[job]
            assert row['attempt'] == attempt
            assert row['state'] == ('queued' if attempt < 3 else 'failed')
        assert 'am.jobs.attempts_exhausted' in row['error_json']
        other = str(uuid.uuid4())
        self.sql(root, "INSERT INTO jobs(job_id,type,state,params_json,priority,position,created_at) VALUES(?,'dev.probe','queued','{\"steps\":1}',0,2,'2026-11-28T00:00:00Z')", (other,))
        self.helper('run', root)
        assert self.rows(root)[other]['state'] == 'succeeded' and self.rows(root)[job]['attempt'] == 3
        self.facts['Q-2'] = 'three real kills; failed at attempt 3, neighbour completed'
        # Q-5: byte-for-byte SQL values of every unrelated row survive recovery.
        root, seed = self.seed('Q5'); job = seed['job_id']
        for n, state in enumerate(('queued', 'paused', 'needs_decision', 'succeeded', 'failed', 'cancelled')):
            self.sql(root, 'INSERT INTO jobs(job_id,type,state,params_json,priority,position,created_at) VALUES(?,?,?,?,?,?,?)',
                     (str(uuid.uuid4()), 'dev.probe', state, '{"steps":1}', -n-1, n+2, '2026-11-28T00:00:00Z'))
        child, _ = self.barrier('run_barrier', root)
        before = self.rows(root)
        self.recovered(root, child)
        after = self.rows(root)
        equal({k:v for k,v in before.items() if k != job}, {k:v for k,v in after.items() if k != job}, '/unrelated-jobs')
        assert after[job]['state'] == 'queued' and after[job]['attempt'] == before[job]['attempt']
        self.facts['Q-5'] = 'six unrelated states, priority, order and all SQL values unchanged'
        # Q-6: SQLite's actual update hook stops inside recover_running's transaction.
        root, seed = self.seed('Q6')
        self.sql(root, "UPDATE jobs SET state='running',attempt=1")
        for n in range(2):
            self.sql(root, "INSERT INTO jobs(job_id,type,state,params_json,priority,position,created_at,attempt) VALUES(?,'dev.probe','running','{}',0,?,'2026-11-28T00:00:00Z',?)", (str(uuid.uuid4()), n+2, 3 if n else 1))
        before = self.rows(root)
        child, _ = self.barrier('recover_transaction', root)
        equal(before, self.rows(root), '/uncommitted-recovery')
        child.kill(); child.wait(timeout=30)
        equal(before, self.rows(root), '/rolled-back-recovery')
        self.helper('try', root)
        after = self.rows(root)
        assert sorted(r['state'] for r in after.values()) == ['failed', 'queued', 'queued']
        assert [after[k]['attempt'] for k in sorted(after)] == [before[k]['attempt'] for k in sorted(before)]
        self.facts['Q-6'] = 'kill inside actual recovery transaction rolls back all transitions'
        # Q-4: fixed source, queued full verification, kill at persisted progress.
        root, seed = self.seed('Q4', 8)
        self.sql(root, 'DELETE FROM jobs')
        job = self.helper('verify_job', root)['job_id']
        child, _ = self.barrier('run_barrier', root)
        self.recovered(root, child)
        self.helper('run', root)
        recovered = json.loads(self.rows(root)[job]['result_json'])
        second = self.helper('verify_job', root)['job_id']
        self.helper('run', root)
        reference = json.loads(self.rows(root)[second]['result_json'])
        equal(reference, recovered, '/verify-result')
        self.facts['Q-4'] = 'recovered full verification result equals uninterrupted verification'

    def imports(self):
        points = ('after_lock', 'after_prepared', 'mid_write', 'after_finish', 'after_verify',
                  'after_verified_journal', 'before_replace', 'after_replace',
                  'after_committed_journal', 'after_indexed_journal')
        results = []

        def manifests(root):
            out = {}
            for directory in ('assets', 'trash'):
                for zip_path in (root / directory).rglob('*.zip'):
                    with zipfile.ZipFile(zip_path) as archive:
                        doc = json.loads(archive.read('manifest.json'))
                        identifier = doc['asset']['id']
                        assert identifier not in out, '/import/duplicate-asset-id'
                        payloads = {name: hashlib.sha256(archive.read(name)).hexdigest()
                                    for name in archive.namelist() if name.startswith('content/')}
                        out[identifier] = {'manifest': doc, 'payloads': payloads}
            return out

        for mode in ('import_folder', 'import_zip', 'import_nested', 'import_between'):
            for point in (('candidate',) if mode == 'import_between' else points):
                case = self.work / (mode + '-' + point)
                root = case / 'library'
                self.command(self.args.fault_helper, 'seed', root, mode)
                reference = case / 'reference'
                reference.mkdir()
                shutil.copytree(root, reference / 'library')
                shutil.copyfile(case / 'fixture.json', reference / 'fixture.json')
                # The persisted plan and allocated child IDs are shared with the reference.
                marker = case / 'ready'
                child = self.spawn(self.args.fault_helper, 'run', root, mode, point, marker)
                self.wait(marker.exists, child)
                child.kill(); child.wait(timeout=30)
                self.command(self.args.fault_helper, 'resume_import', root)
                self.command(self.args.fault_helper, 'resume_import', reference / 'library')
                actual, expected = manifests(root), manifests(reference / 'library')
                assert set(actual) == set(expected)
                for identifier in actual:
                    equal(expected[identifier]['payloads'], actual[identifier]['payloads'], '/payloads/' + identifier)
                # Each recovered index must also equal a full rebuild of its own ZIPs.
                for library in (root, reference / 'library'):
                    before = index_snapshot(library / '.am/index.sqlite', 'rebuild')
                    self.helper('rebuild', library)
                    equal(before, index_snapshot(library / '.am/index.sqlite', 'rebuild'), '/import/rebuild')
                    self.helper('verify', library)
                results.append({'mode': mode, 'point': point, 'asset_ids': sorted(actual)})
        self.facts['Q-3'] = results

    def race(self):
        root, seed = self.seed('race')
        self.sql(root, 'DELETE FROM jobs')
        ready_root, _ = self.seed('ready-source', 4)
        ready_paths = list((ready_root / 'assets').rglob('*.zip'))
        before = self.snapshot(root)
        iterations = self.args.iterations
        start_marker = self.work / 'start'

        def worker(number):
            state = False
            successes = []; locked = 0
            self.wait(start_marker.exists)
            for n in range(iterations):
                command = 'restore' if state else 'trash'
                result = self.writer(root, command, seed['assets'][number])
                if result.returncode == 4:
                    assert 'am.library.locked' in result.stdout + result.stderr
                    locked += 1
                else:
                    state = not state; successes.append(command)
                # Every process also contests sync, and one unique add-ready.
                if n == 0:
                    result = self.writer(root, 'add-ready', ready_paths[number])
                    if result.returncode == 0: successes.append('add_ready')
                    else:
                        assert 'am.library.locked' in result.stdout + result.stderr; locked += 1
                result = self.writer(root, 'sync')
                if result.returncode == 0: successes.append('sync')
                else:
                    assert 'am.library.locked' in result.stdout + result.stderr; locked += 1
            return successes, locked

        with ThreadPoolExecutor(max_workers=4) as pool:
            futures = [pool.submit(worker, n) for n in range(4)]
            start_marker.write_text('start')
            results = [f.result() for f in futures]
        successful = [c for row, _ in results for c in row]
        after = self.snapshot(root)
        log = after['state']['op_log']
        old = before['state']['op_log']
        new = log[len(old):]
        with closing(sqlite3.connect(root / '.am/state.sqlite')) as db:
            recorded = db.execute("SELECT code,count(*) FROM op_log WHERE seq>? GROUP BY code", (len(old),)).fetchall()
        counts = dict(recorded)
        assert sum(counts.get('library.' + c, 0) for c in ('trash', 'restore', 'add_ready', 'sync')) == len(successful), (counts, successful)
        self.helper('verify', root)
        snapshot = index_snapshot(root / '.am/index.sqlite', 'rebuild')
        self.helper('rebuild', root)
        equal(snapshot, index_snapshot(root / '.am/index.sqlite', 'rebuild'), '/race-rebuild')
        self.facts['W-6'] = {'processes': 4, 'iterations_per_process': iterations,
                             'successes': len(successful), 'locked': sum(n for _, n in results), 'op_log': counts}

    def close(self):
        for child, log in self.children:
            if child.poll() is None:
                child.kill(); child.wait(timeout=30)
            log.close()
        (self.work / 'facts.json').write_text(json.dumps(self.facts, indent=2) + '\n', encoding='utf8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--helper', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--case', choices=('owner', 'window', 'queue', 'imports', 'race'), required=True)
    parser.add_argument('--fault-helper', type=Path)
    parser.add_argument('--iterations', type=int, default=3, help='Hypothesis: fixed contention workload')
    args = parser.parse_args()
    args.am = args.am.resolve(); args.helper = args.helper.resolve()
    if args.fault_helper:
        args.fault_helper = args.fault_helper.resolve()
    suite = Processes(args)
    try:
        getattr(suite, args.case)()
        print('PASS ' + json.dumps(suite.facts))
    finally:
        suite.close()


if __name__ == '__main__':
    raise SystemExit(main())
