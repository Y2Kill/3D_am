"""T-037: real owner/queue processes; no product test flags or external paths."""
import argparse
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
import copy
from datetime import datetime, timedelta, timezone
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import threading
import time
import uuid
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from writer_archive_oracle import ArchiveIDs, normalized_index
sys.path.insert(0, str(ROOT / 'tests/e2e'))
from run_e2e import index_snapshot, equal

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
import scratch

# Manager decision V-5: this is a closed list of typed manifest locations.
# Never discard a similarly named metadata/opaque field or another timestamp.
TIME_FIELDS = ('asset.created_at', 'asset.modified_at', 'inputs[].imported_at', 'history.entries[].timestamp')
UTC_TIMESTAMP = re.compile(r'[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}(?:\.[0-9]+)?Z')


def timed_manifest(document, window):
    value = copy.deepcopy(document)
    times = {}
    locations = [(value['asset'], key, 'asset.' + key) for key in ('created_at', 'modified_at')]
    locations += [(item, 'imported_at', 'inputs[].imported_at') for item in value.get('inputs', [])]
    locations += [(item, 'timestamp', 'history.entries[].timestamp')
                  for item in value.get('history', {}).get('entries', [])]
    history_times = []
    for parent, key, location in locations:
        assert location in TIME_FIELDS
        text = parent.pop(key)
        assert isinstance(text, str) and UTC_TIMESTAMP.fullmatch(text), (location, text)
        timestamp = datetime.fromisoformat(text.replace('Z', '+00:00'))
        assert window[0] <= timestamp <= window[1], (location, text, window)
        if location.startswith('history.'):
            history_times.append(timestamp)
        else:
            times[location] = timestamp
    assert times['asset.created_at'] <= times['asset.modified_at']
    assert history_times == sorted(history_times)
    return value


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


IMPORT_MODES = ('import_folder', 'import_zip', 'import_nested', 'import_between')


class Processes:
    def __init__(self, args):
        self.args = args
        self.work = scratch.own(args.work.resolve() / str(uuid.uuid4()))
        if not self.work.is_relative_to(ROOT / '.cache'):
            raise ValueError('Process fixtures must remain in project cache')
        self.work.mkdir(parents=True)
        self.env = os.environ.copy()
        for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
            self.env[key] = str(self.work)
        self.env.pop('AM_LOG_DIR', None)
        self.children = []
        self.child_logs = {}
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
        log_path = self.work / ('child-' + str(len(self.children)) + '.log')
        log = log_path.open('w', encoding='utf8')
        child = subprocess.Popen([str(exe), *map(str, args)], cwd=ROOT, env=self.env, stdout=log, stderr=log)
        self.children.append((child, log))
        self.child_logs[child.pid] = log_path
        return child

    def started(self, child):
        # Observe the already-persisted executor event before reading SQLite.
        # Polling jobs during preflight itself can contend for WAL setup locks.
        self.wait(lambda: 'Job started:' in self.child_logs[child.pid].read_text('utf8'), child)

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
        with closing(sqlite3.connect(root / '.am/index.sqlite')) as db:
            data['writer_session'] = db.execute("SELECT value FROM meta WHERE key='writer_session'").fetchone()
        data['zips'] = {str(p.relative_to(root)): sha(p) for where in ('assets', 'trash') for p in (root / where).rglob('*.zip')}
        data['config'] = sha(root / 'am-library.toml')
        data['userdata_sha256'] = sha(root / '.am/userdata.sqlite')
        return data

    def writer(self, root, command, *args):
        if os.name == 'nt':
            return self.am('library', command, root, *args, codes=(0, 4))
        result = self.command(self.args.helper, command, root, *args, codes=(0, 4))
        return result

    def recovered(self, root, child):
        child.kill(); child.wait(timeout=30)
        start = time.perf_counter()  # death has been observed, all child handles are closed
        while True:
            opened = self.helper('try', root, codes=(0, 4))
            if opened.get('opened'):
                break
            assert opened.get('error') == 'am.library.locked', opened
            if time.perf_counter() - start >= 60:  # hypothesis: common stalled-test guard
                raise AssertionError('Owner lock was not released after process death')
            time.sleep(.01)
        self.facts['lock_release_seconds'].append(time.perf_counter() - start)
        assert (root / '.am/library.lock').is_file()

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
                            ('add-ready', ready), ('verify', '--enqueue')]
        if os.name == 'nt':
            library_commands.append(('verify', '--full'))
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
        readers = [('library', 'info', root), ('library', 'list', root), ('library', 'log', root),
                   ('jobs', 'list', root), ('jobs', 'show', root, job)]
        if os.name != 'nt':
            # Existing verify fallback reads without recording health on an
            # unverified Linux filesystem; --enqueue remains a writing command.
            readers.append(('library', 'verify', root, '--full'))
        for command in readers:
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
        # Read-only CLI must distinguish an active session from the same session
        # after a crash, and must never clean even an old orphan in either case.
        root, _ = self.seed('reader-session')
        child, _ = self.barrier('hold', root)
        orphan = root / '.am/.am-tmp' / (str(uuid.uuid4()) + '.zip')
        orphan.write_bytes(b'Unconfirmed old orphan')
        old = time.time() - 72 * 3600  # hypothesis: same stale fixture as T-036
        os.utime(orphan, (old, old))
        for active in (True, False):
            if not active:
                child.kill(); child.wait(timeout=30)
            before = self.snapshot(root)
            result = self.am('library', 'list', root)
            if active:
                assert 'Another process currently owns library writes' in result.stderr
                assert 'Unfinished operations are pending' not in result.stderr
            else:
                assert 'Unfinished operations are pending' in result.stderr
                assert 'Another process currently owns library writes' not in result.stderr
            equal(before, self.snapshot(root), '/reader-session')
            assert orphan.read_bytes() == b'Unconfirmed old orphan'
        self.facts['reader_session'] = 'CLI active=writer_active, free+unclosed=recovery_pending; orphan and writer_session unchanged'

    def queue(self):
        # Q-1 and Q-2 use the real am jobs run on Windows. The Linux helper uses
        # the very same JobService, with only request-local storage capabilities.
        root, seed = self.seed('Q1')
        job = seed['job_id']
        exe, argv = (self.args.am, ['jobs', 'run', root, '--json']) if os.name == 'nt' else (self.args.helper, ['run', root])
        child = self.spawn(exe, *argv)
        self.started(child)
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
            self.started(child)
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
            identifier = str(uuid.uuid4())
            self.sql(root, 'INSERT INTO jobs(job_id,type,state,params_json,priority,position,created_at) VALUES(?,?,?,?,?,?,?)',
                     (identifier, 'dev.probe', state, '{"steps":1}', -n-1, n+2, '2026-11-28T00:00:00Z'))
            if state == 'needs_decision':
                self.sql(root, 'UPDATE jobs SET decision_json=? WHERE job_id=?',
                         (json.dumps({'kind': 'probe', 'options': ['continue', 'stop'], 'context': {}}), identifier))
            elif state == 'succeeded':
                self.sql(root, 'UPDATE jobs SET result_json=? WHERE job_id=?', ('{"steps":1}', identifier))
            elif state == 'failed':
                self.sql(root, 'UPDATE jobs SET error_json=? WHERE job_id=?',
                         ('{"code":"am.internal","message_id":"test.failed"}', identifier))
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
                        manifest_bytes = archive.read('manifest.json')
                        doc = json.loads(manifest_bytes)
                        identifier = doc['asset']['id']
                        assert identifier not in out, '/import/duplicate-asset-id'
                        names = archive.namelist()
                        assert len(names) == len(set(names)), '/import/duplicate-entry-name'
                        payloads = {name: hashlib.sha256(archive.read(name)).hexdigest()
                                    for name in names if name != 'manifest.json'}
                        out[identifier] = {'manifest': doc, 'payloads': payloads, 'names': sorted(names),
                                           'manifest_sha256': hashlib.sha256(manifest_bytes).hexdigest(),
                                           'zip_sha256': sha(zip_path), 'zip_size': zip_path.stat().st_size,
                                           'location': zip_path.relative_to(root).as_posix()}
            return out

        for mode in [self.args.mode] if self.args.mode else IMPORT_MODES:
            for point in (('candidate',) if mode == 'import_between' else points):
                case = self.work / (mode + '-' + point)
                root = case / 'library'
                self.command(self.args.fault_helper, 'seed', root, mode)
                if mode == 'import_nested':
                    self.helper('expand_fixture', root)
                existing = manifests(root)
                parameters = [json.loads(row['params_json']) for row in self.rows(root).values()
                              if row['type'] == 'import.asset']
                allocated = {p['asset_id'] for p in parameters}
                sources = {}
                for params in parameters:
                    plan = json.loads(Path(params['plan_path']).read_text(encoding='utf8'))
                    nodes = {n['id']: n for n in plan['nodes']}
                    for node_id, object_id in params.get('archives', {}).items():
                        node = nodes[node_id]
                        path = Path(plan['roots'][node['root']]['path']) / node['path']
                        sources[object_id] = path.read_bytes()
                reference = case / 'reference'
                reference.mkdir()
                shutil.copytree(root, reference / 'library')
                shutil.copyfile(case / 'fixture.json', reference / 'fixture.json')
                # Copying a file to the reference is a transfer: drvfs copy2
                # can round its mtime to whole seconds. Establish the reference
                # index before the uninterrupted run; never ignore mtime when
                # comparing that same library with its subsequent rebuild.
                self.helper('sync', reference / 'library')
                # The persisted plan and allocated child IDs are shared with the reference.
                marker = case / 'ready'
                # Inputs use second precision, assets/history use milliseconds.
                actual_start = datetime.now(timezone.utc).replace(microsecond=0)
                child = self.spawn(self.args.fault_helper, 'run', root, mode, point, marker)
                self.wait(marker.exists, child)
                # Published ZIPs are complete even before the committed/indexed mark.
                # Windows can retain a non-shared handle until process death. Read
                # immediately after death, before any opener/recovery can modify data.
                child.kill(); child.wait(timeout=30)
                published = manifests(root)
                self.command(self.args.fault_helper, 'resume_import', root)
                actual_end = (datetime.now(timezone.utc) + timedelta(seconds=1)).replace(microsecond=0)
                reference_start = datetime.now(timezone.utc).replace(microsecond=0)
                self.command(self.args.fault_helper, 'resume_import', reference / 'library')
                reference_end = (datetime.now(timezone.utc) + timedelta(seconds=1)).replace(microsecond=0)
                actual, expected = manifests(root), manifests(reference / 'library')
                assert set(actual) == set(expected) == set(existing) | allocated
                for identifier, asset in published.items():
                    assert actual[identifier]['zip_sha256'] == asset['zip_sha256'], '/import/published-zip-rewritten'
                    assert actual[identifier]['location'] == asset['location']
                actual_ids, expected_ids = ArchiveIDs(), ArchiveIDs()
                for identifier in allocated:
                    actual_ids.add(actual[identifier]['manifest'], actual[identifier]['payloads'], sources)
                    expected_ids.add(expected[identifier]['manifest'], expected[identifier]['payloads'], sources)
                actual_ids.equivalent(expected_ids)
                actual_docs, expected_docs = {}, {}
                for identifier in actual:
                    # T-035 transfer normalization drops location/trash columns;
                    # Q-3 requires the same placement, so check the ZIP fact strictly.
                    assert actual[identifier]['location'] == expected[identifier]['location'], '/import/location/' + identifier
                    equal(expected[identifier]['payloads'], actual[identifier]['payloads'], '/payloads/' + identifier)
                    assert expected[identifier]['names'] == actual[identifier]['names']
                    if identifier in existing:
                        assert actual[identifier]['manifest'] == expected[identifier]['manifest'] == existing[identifier]['manifest']
                        actual_docs[identifier] = actual[identifier]['manifest']
                        expected_docs[identifier] = expected[identifier]['manifest']
                    else:
                        a = actual_ids.replace(timed_manifest(actual[identifier]['manifest'], (actual_start, actual_end)))
                        b = expected_ids.replace(timed_manifest(expected[identifier]['manifest'], (reference_start, reference_end)))
                        assert a == b, '/import/manifest/' + identifier
                        actual_docs[identifier], expected_docs[identifier] = a, b
                        ah = a['history']['entries']; bh = b['history']['entries']
                        assert len(ah) == len(bh)
                        assert [e['operation'] for e in ah] == [e['operation'] for e in bh]
                        assert sum(e['operation'] == 'asset_created' for e in ah) == 1
                a_index = normalized_index(index_snapshot(root / '.am/index.sqlite'), actual, actual_ids, actual_docs)
                b_index = normalized_index(index_snapshot(reference / 'library/.am/index.sqlite'), expected, expected_ids, expected_docs)
                assert a_index == b_index, '/import/cross-run-index'
                # Each recovered index must also equal a full rebuild of its own ZIPs.
                for library in (root, reference / 'library'):
                    before = index_snapshot(library / '.am/index.sqlite', 'rebuild')
                    self.helper('rebuild', library)
                    equal(before, index_snapshot(library / '.am/index.sqlite', 'rebuild'), '/import/rebuild')
                    self.helper('verify', library)
                    with closing(sqlite3.connect(library / '.am/state.sqlite')) as db:
                        logged = dict(db.execute("SELECT asset_id,count(*) FROM op_log WHERE code='import.asset.finished' GROUP BY asset_id"))
                    assert logged == {identifier: 1 for identifier in allocated}, logged
                results.append({'mode': mode, 'point': point, 'asset_ids': sorted(actual),
                                'attempt_ids': len(actual_ids.by_id),
                                'published_unchanged': {k: v['zip_sha256'] for k, v in published.items()},
                                'actual_window': [actual_start.isoformat(), actual_end.isoformat()],
                                'reference_window': [reference_start.isoformat(), reference_end.isoformat()]})
        self.facts['Q-3'] = results

    def race(self):
        root, seed = self.seed('race')
        self.sql(root, 'DELETE FROM jobs')
        ready_root, _ = self.seed('ready-source', 4)
        ready_paths = list((ready_root / 'assets').rglob('*.zip'))
        ready_ids = []
        for path in ready_paths:
            with zipfile.ZipFile(path) as archive:
                ready_ids.append(json.loads(archive.read('manifest.json'))['asset']['id'])
        before = self.snapshot(root)
        iterations = self.args.iterations
        start_marker = self.work / 'start'
        failed = threading.Event()

        def run_worker(number):
            state = False
            successes = []; locked = 0; syncs = 0
            self.wait(start_marker.exists)
            for n in range(iterations):
                if failed.is_set():
                    return successes, locked, syncs
                command = 'restore' if state else 'trash'
                result = self.writer(root, command, seed['assets'][number])
                with (self.work / f'race-{number}.jsonl').open('a', encoding='utf8') as log:
                    log.write(json.dumps({'operation': command, 'returncode': result.returncode,
                                          'stdout': result.stdout, 'stderr': result.stderr}) + '\n')
                if result.returncode == 4:
                    assert 'am.library.locked' in result.stdout + result.stderr, (command, result.stdout, result.stderr)
                    locked += 1
                else:
                    state = not state; successes.append(('library.' + command, seed['assets'][number]))
                # Every process also contests sync, and one unique add-ready.
                if n == 0:
                    result = self.writer(root, 'add-ready', ready_paths[number])
                    if result.returncode == 0: successes.append(('library.import_ready', ready_ids[number]))
                    else:
                        assert 'am.library.locked' in result.stdout + result.stderr, ('add-ready', result.stdout, result.stderr)
                        locked += 1
                result = self.writer(root, 'sync')
                with (self.work / f'race-{number}.jsonl').open('a', encoding='utf8') as log:
                    log.write(json.dumps({'operation': 'sync', 'returncode': result.returncode,
                                          'stdout': result.stdout, 'stderr': result.stderr}) + '\n')
                if result.returncode == 0:
                    report = json.loads(result.stdout)
                    assert report['added'] == 0 and report['updated'] == 0
                    assert not report['missing'] and not report['skipped'], report
                    syncs += 1
                else:
                    assert 'am.library.locked' in result.stdout + result.stderr, ('sync', result.stdout, result.stderr)
                    locked += 1
            return successes, locked, syncs

        def worker(number):
            try:
                return run_worker(number)
            except Exception:
                failed.set()
                raise

        with ThreadPoolExecutor(max_workers=4) as pool:
            futures = [pool.submit(worker, n) for n in range(4)]
            start_marker.write_text('start')
            results = [f.result() for f in futures]
        successful = [c for row, _, _ in results for c in row]
        assert successful, '/race: no successful mutation was exercised'
        assert len(successful) + sum(s + n for _, n, s in results) == 4 * (2 * iterations + 1)
        after = self.snapshot(root)
        old = before['state']['op_log']
        with closing(sqlite3.connect(root / '.am/state.sqlite')) as db:
            recorded = db.execute('SELECT code,asset_id FROM op_log WHERE seq>? ORDER BY seq',
                                  (max((row[0] for row in old), default=0),)).fetchall()
        assert Counter(recorded) == Counter(successful), (recorded, successful)
        actual_order, expected_order = defaultdict(list), defaultdict(list)
        for code, identifier in recorded: actual_order[identifier].append(code)
        for code, identifier in successful: expected_order[identifier].append(code)
        assert actual_order == expected_order
        final_ids = set(); locations = {}; final_sha = {}
        for directory in ('assets', 'trash'):
            for path in (root / directory).rglob('*.zip'):
                with zipfile.ZipFile(path) as archive:
                    identifier = json.loads(archive.read('manifest.json'))['asset']['id']
                assert identifier not in final_ids
                final_ids.add(identifier)
                locations[identifier] = directory; final_sha[identifier] = sha(path)
        assert final_ids == set(seed['assets']) | {identifier for code, identifier in successful if code == 'library.import_ready'}
        for identifier in seed['assets']:
            operations = expected_order[identifier]
            assert locations[identifier] == ('trash' if operations and operations[-1] == 'library.trash' else 'assets')
        for relative, digest in before['zips'].items():
            assert final_sha[Path(relative).stem] == digest
        for identifier, path in zip(ready_ids, ready_paths):
            if identifier in final_ids: assert final_sha[identifier] == sha(path)
        assert before['userdata_sha256'] == after['userdata_sha256']
        assert before['config'] == after['config']
        self.helper('verify', root)
        snapshot = index_snapshot(root / '.am/index.sqlite', 'rebuild')
        self.helper('rebuild', root)
        equal(snapshot, index_snapshot(root / '.am/index.sqlite', 'rebuild'), '/race-rebuild')
        self.facts['W-6'] = {'processes': 4, 'iterations_per_process': iterations,
                             'successful_changes': len(successful), 'syncs_without_changes': sum(n for _, _, n in results),
                             'locked': sum(n for _, n, _ in results), 'op_log_rows': len(recorded)}

    def close(self):
        for child, log in self.children:
            if child.poll() is None:
                child.kill(); child.wait(timeout=30)
            log.close()
        (self.work / 'facts.json').write_text(json.dumps(self.facts, indent=2) + '\n', encoding='utf8')


@scratch.runner
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--helper', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--case', choices=('owner', 'window', 'queue', 'imports', 'race'), required=True)
    parser.add_argument('--mode', choices=IMPORT_MODES, help='Only this input of --case imports')
    parser.add_argument('--fault-helper', type=Path)
    parser.add_argument('--iterations', type=int, default=3, help='Hypothesis: fixed contention workload')
    args = parser.parse_args()
    if args.iterations < 1:
        parser.error('--iterations must be positive')
    if args.mode and args.case != 'imports':
        parser.error('--mode requires --case imports')
    if args.case == 'imports' and args.fault_helper is None:
        parser.error('--case imports requires --fault-helper')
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
