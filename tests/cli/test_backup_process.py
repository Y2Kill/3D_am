"""T-038 B-3/B-4/R-1/E2E: real processes; request-local write capabilities only in the helper."""
import argparse
from contextlib import closing
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import time
import uuid
import zipfile

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/e2e'))
from run_e2e import index_snapshot

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
import scratch


def hashes(root):
    return {str(p.relative_to(root)): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in root.rglob('*') if p.is_file()}


def userdata(root):
    with closing(sqlite3.connect(root / '.am/userdata.sqlite')) as db:
        tables = sorted(r[0] for r in db.execute("SELECT name FROM sqlite_schema WHERE type='table'"))
        return {t: sorted(db.execute('SELECT * FROM "' + t.replace('"', '""') + '"').fetchall(), key=repr)
                for t in tables}


@scratch.runner
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--helper', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument("--selective-only", action="store_true")
    args = parser.parse_args()
    work = scratch.own(args.work.resolve() / str(uuid.uuid4()))
    assert work.is_relative_to(ROOT / '.cache')
    work.mkdir(parents=True)
    env = os.environ.copy()
    env.pop('AM_LOG_DIR', None)
    for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        env[key] = str(work)
    children = []
    start = time.monotonic()

    def run(exe, *argv, codes=(0,)):
        result = subprocess.run([str(exe), *map(str, argv)], cwd=ROOT, env=env,
                                capture_output=True, encoding='utf8', timeout=120)
        assert result.returncode in codes, (argv, result.returncode, result.stdout, result.stderr)
        return json.loads(result.stdout)

    def helper(mode, root, target='-', **kwargs):
        return run(args.helper, mode, root, target, **kwargs)

    def cli(*argv, codes=(0,)):
        return run(args.am, *argv, '--json', codes=codes)

    def block(mode, root, target, point=None):
        marker = work / ('barrier-' + str(len(children)))
        argv = [str(args.helper), mode, str(root), str(target if mode != 'hold' else marker)]
        if point:
            argv.extend((point, str(marker)))
        log = (work / ('child-' + str(len(children)) + '.log')).open('w', encoding='utf8')
        child = subprocess.Popen(argv, cwd=ROOT, env=env, stdout=log, stderr=log)
        children.append((child, log))
        until = time.monotonic() + 60  # hypothesis: stalled-process guard
        while not marker.exists():
            assert child.poll() is None, 'Child exited before barrier; inspect child log'
            assert time.monotonic() < until, 'Barrier guard expired'
            time.sleep(.01)
        return child, marker

    if args.selective_only:
        try:
            library = work / 'library'
            seeded = helper('seed', library)
            backup = work / 'synthetic-backup'
            (backup / 'library/.am').mkdir(parents=True)
            manifest = {'format': 'am-backup', 'version': 1, 'library_id': seeded['library_id'],
                        'created_at': '2026-11-29T00:00:00Z', 'application_version': 'test',
                        'mode': 'full', 'trash_included': True, 'completeness': 'complete',
                        'failed': [], 'assets': []}
            for file in sorted((library / 'assets').rglob('*.zip')):
                relative = 'library/' + file.relative_to(library).as_posix()
                target = backup / relative
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(file, target)
                with zipfile.ZipFile(file) as archive:
                    text = archive.read('manifest.json')
                asset = json.loads(text)['asset']
                manifest['assets'].append({'asset_id': asset['id'], 'placement': 'assets', 'path': relative,
                    'revision': asset['revision'], 'manifest_sha256': hashlib.sha256(text).hexdigest(),
                    'size': str(file.stat().st_size), 'sha256': hashlib.sha256(file.read_bytes()).hexdigest(),
                    'source_check': 'not_checked'})
            shutil.copyfile(library / 'am-library.toml', backup / 'library/am-library.toml')
            with closing(sqlite3.connect(library / '.am/userdata.sqlite')) as source:
                with closing(sqlite3.connect(backup / 'library/.am/userdata.sqlite')) as destination:
                    source.backup(destination)
            for kind, relative in [('config', 'library/am-library.toml'), ('userdata', 'library/.am/userdata.sqlite')]:
                file = backup / relative
                manifest[kind] = {'path': relative, 'size': str(file.stat().st_size),
                                  'sha256': hashlib.sha256(file.read_bytes()).hexdigest()}
            with closing(sqlite3.connect(backup / 'library/.am/userdata.sqlite')) as db:
                manifest['userdata']['schema_version'] = db.execute('PRAGMA user_version').fetchone()[0]
            (backup / 'backup-manifest.json').write_text(json.dumps(manifest), encoding='utf8')
            cli('library', 'verify-backup', backup)
            protected = hashes(backup)
            # A4-011: kill after the verified private copy, before any merge.
            temp = library / '.am/.am-tmp'
            for mode in ('userdata', 'selective-userdata'):
                before = userdata(library)
                child, _ = block(mode, backup, library, 'verify.hashed')
                stages = list(temp.glob('restore-input-*'))
                assert len(stages) == 1, stages
                stage = stages[0]
                suffix = stage.name.removeprefix('restore-input-')
                assert str(uuid.UUID(suffix)) == suffix
                assert (stage / 'userdata.sqlite').read_bytes() == (backup / 'library/.am/userdata.sqlite').read_bytes()
                assert not list(work.glob('.am-restore-*'))
                child.kill()
                child.wait(timeout=30)
                assert not list(work.glob('.am-restore-*'))
                helper('rebuild', library)
                assert stage.is_dir(), 'Fresh orphans follow normal retention'
                old = time.time() - 72 * 3600  # Older than the recovery retention hypothesis.
                for entry in [*stage.iterdir(), stage]:
                    os.utime(entry, (old, old))
                helper('check', library)
                assert stage.is_dir(), 'Read-only open must not collect orphans'
                helper('rebuild', library)
                assert not stage.exists()
                assert userdata(library) == before
            helper('clear', library)
            original_userdata = userdata(library)
            child, _ = block('selective', backup, library, 'restore_asset')
            committed = {p.relative_to(library).as_posix(): p.read_bytes() for p in (library / 'assets').rglob('*.zip')}
            assert len(committed) == 1, committed.keys()
            child.kill()
            child.wait(timeout=30)
            helper('check', library)
            resumed = helper('selective', backup, library)
            assert sum(a['result'] == 'identical' for a in resumed['assets']) == 1, resumed
            for relative, value in committed.items():
                assert (library / relative).read_bytes() == value
            assert not list((library / '.am/.am-tmp').iterdir())
            helper('check', library)
            before = index_snapshot(library / '.am/index.sqlite')
            helper('rebuild', library)
            assert index_snapshot(library / '.am/index.sqlite') == before
            with closing(sqlite3.connect(library / '.am/state.sqlite')) as db:
                logs = db.execute("SELECT asset_id,message FROM op_log WHERE code='restore_backup' ORDER BY seq").fetchall()
                assert len(logs) == len(manifest['assets']) + len(committed), logs
                results = [json.loads(row[1])['result'] for row in logs]
                assert results.count('identical') == len(committed), results
                assert results.count('restored') == len(manifest['assets']), results
            assert userdata(library) == original_userdata
            # T-041: use the unchanged T-035 within-library oracle, including
            # ZIP mtime, size, manifest hash and every logical index table.
            def verify_output(json_mode):
                argv = [str(args.am), 'library', 'verify', str(library)]
                if json_mode:
                    argv.append('--json')
                output = subprocess.run(argv, cwd=ROOT, env=env, capture_output=True,
                                        encoding='utf8', timeout=120)
                assert output.returncode == 0, (output.stdout, output.stderr)
                return output.stdout, output.stderr

            baseline_json = json.loads(verify_output(True)[0])
            baseline_text = verify_output(False)
            assert 'damaged_preserved' not in baseline_json
            probe = library / '.am/damaged/cli-preserved-probe.zip'
            probe.parent.mkdir(exist_ok=True)
            probe.write_bytes(b'Preserved evidence')
            shown_json = json.loads(verify_output(True)[0])
            assert shown_json['damaged_preserved'] == {'count': 1, 'bytes': str(probe.stat().st_size)}
            shown_text = verify_output(False)
            count_line = f'Preserved damaged files: 1 ({probe.stat().st_size} bytes)\n'
            assert shown_text[0].count(count_line) == 1, shown_text
            assert 'Preserved damaged files' not in shown_text[1], shown_text
            probe.unlink()  # Explicit fixture-owner cleanup.
            without_json = json.loads(verify_output(True)[0])
            without_text = verify_output(False)
            assert 'damaged_preserved' not in without_json
            # Duration is independently measured on every invocation. It is the
            # only existing output value normalized in this byte comparison.
            def text_without_duration(text):
                return re.sub(r'(?m)^Duration \(ms\): [0-9]+$', 'Duration (ms): <measured>', text)
            for sample in (shown_json, without_json, baseline_json):
                sample.pop('duration_ms')
            shown_json.pop('damaged_preserved')
            assert shown_json == without_json == baseline_json
            assert text_without_duration(shown_text[0].replace(count_line, '')) == text_without_duration(baseline_text[0])
            assert text_without_duration(without_text[0]) == text_without_duration(baseline_text[0])
            assert without_text[1] == baseline_text[1]
            record = manifest['assets'][0]
            active = library / Path(record['path']).relative_to('library')
            trash = library / 'trash' / (record['asset_id'] + '.zip')
            restored_bytes = (backup / record['path']).read_bytes()
            for in_trash in (False, True):
                if in_trash:
                    active.rename(trash)
                target_file = trash if in_trash else active
                for corruption in ('eocd', 'directory', 'manifest'):
                    damaged = bytearray(restored_bytes)
                    with zipfile.ZipFile(target_file) as archive:
                        if corruption == 'eocd':
                            offset = damaged.rfind(b'PK\x05\x06')
                        elif corruption == 'directory':
                            offset = archive.start_dir
                        else:
                            local = archive.getinfo('manifest.json').header_offset
                            name = int.from_bytes(damaged[local + 26:local + 28], 'little')
                            extra = int.from_bytes(damaged[local + 28:local + 30], 'little')
                            offset = local + 30 + name + extra
                    assert offset >= 0
                    damaged[offset] ^= 0x40
                    target_file.write_bytes(damaged)
                    result = helper('selective-replace', backup, library)
                    item = next(a for a in result['assets'] if a['asset_id'] == record['asset_id'])
                    assert item['result'] == 'replaced' and item['replaced_unreadable'], item
                    assert target_file.read_bytes() == restored_bytes
                    assert (library / item['preserved']).read_bytes() == damaged
                    before = index_snapshot(library / '.am/index.sqlite', purpose='rebuild')
                    helper('rebuild', library)
                    assert index_snapshot(library / '.am/index.sqlite', purpose='rebuild') == before
                    helper('check', library)
            with closing(sqlite3.connect(library / '.am/state.sqlite')) as db:
                rows = db.execute("SELECT detail FROM op_log WHERE code='asset.replaced_unreadable'").fetchall()
                assert len(rows) == 6, rows
            assert userdata(library) == original_userdata
            if sys.platform == 'win32':
                done = cli('library', 'restore-assets', backup, '--into', library, '--all', '--dry-run')
                assert all(a['class'] == 'identical' for a in done['assets'])
                cli('library', 'restore-userdata', backup, '--into', library, '--on-conflict', 'keep', '--dry-run')
            else:
                protected_library = hashes(library)
                for command in ('restore-assets', 'restore-userdata'):
                    extra = ['--all'] if command == 'restore-assets' else []
                    denied = cli('library', command, backup, '--into', library, *extra, codes=(4,))
                    assert denied['error']['message_id'] == 'am.library.storage_read_only', denied
                assert hashes(library) == protected_library
            assert hashes(backup) == protected
            facts = {'req': 'K-120|ADR-0030', 'selective_kill_points': ['restore_asset'],
                     'restore_input_kill': ['userdata', 'selective-userdata'], 'aged_inputs_recovered': True,
                     'committed_unchanged': True, 'per_attempt_log': True, 'index_equals_rebuild': True,
                     'unreadable_replacements': 6, 'preserved_old_bytes': True,
                     'seconds': round(time.monotonic() - start, 3), 'platform': sys.platform}
            (work / 'facts.json').write_text(json.dumps(facts, indent=2) + '\n', encoding='utf8')
            print('PASS BackupRestoreProcess: ' + json.dumps(facts))
        finally:
            for child, log in children:
                if child.poll() is None:
                    child.kill()
                    child.wait(timeout=30)
                log.close()
        return

    try:
        library = work / 'library'
        seeded = helper('seed', library)
        copies = work / 'copies'
        copies.mkdir()
        preserved = library / '.am/damaged/owner-preserved.zip'
        preserved.parent.mkdir()
        preserved.write_bytes(b'Owner evidence must not enter an ordinary backup')
        first = Path(helper('backup', library, copies)['path'])
        assert preserved.read_bytes() == b'Owner evidence must not enter an ordinary backup'
        assert not (first / 'library/.am/damaged').exists()
        assert all('damaged' not in p.parts for p in first.rglob('*'))
        # Fixture-owner cleanup is explicit; the product never removes this file.
        preserved.unlink()
        preserved.parent.rmdir()
        baseline = hashes(first)
        # Real directory links need no administrator rights (junction on Windows).
        linked = work / 'linked-destination'
        if sys.platform == 'win32':
            link = subprocess.run(['cmd.exe', '/c', 'mklink', '/J', str(linked), str(copies)],
                                  cwd=ROOT, env=env, capture_output=True, timeout=30)
            assert link.returncode == 0, link.stdout
        else:
            linked.symlink_to(copies, target_is_directory=True)
        rejected = helper('backup', library, linked, codes=(4,))
        assert rejected['error']['message_id'] == 'am.backup.target_invalid'
        remote = r'\\invalid-backup-host\share' if sys.platform == 'win32' else '//invalid-backup-host/share'
        rejected = helper('backup', library, remote, codes=(4,))
        assert rejected['error']['message_id'] == 'am.backup.target_invalid'
        hostile = work / 'hostile'
        shutil.copytree(first, hostile)
        inner_link = hostile / 'library/extra-link'
        if sys.platform == 'win32':
            link = subprocess.run(['cmd.exe', '/c', 'mklink', '/J', str(inner_link), str(copies)],
                                  cwd=ROOT, env=env, capture_output=True, timeout=30)
            assert link.returncode == 0, link.stdout
        else:
            inner_link.symlink_to(copies, target_is_directory=True)
        failed = cli('library', 'verify-backup', hostile, codes=(1,))
        assert failed['message_id'] == 'am.backup.path_invalid'
        assert hashes(first) == baseline
        source_zips = {str(p.relative_to(library)): hashlib.sha256(p.read_bytes()).hexdigest()
                       for p in library.rglob('*.zip')}
        original_user = userdata(library)
        cli('library', 'verify-backup', first)
        held, _ = block('hold', library, '-')
        try:
            denied = helper('backup', library, copies, codes=(4,))
            assert denied['error']['message_id'] == 'am.library.locked'
            assert len(list(copies.iterdir())) == 1
        finally:
            held.kill()
            held.wait(timeout=30)
        points = ['temporary_created', 'zip_block', 'userdata_step', 'manifest_written', 'after_publish']
        kill_start = time.monotonic()
        point_seconds = {}
        for point in points:
            point_start = time.monotonic()
            before = set(copies.glob('am-backup-*'))
            child, _ = block('backup', library, copies, point)
            if point == 'zip_block':
                info = cli('library', 'info', library)
                assert info['owner'] == 'locked'
                assert 'writer_active' in json.dumps(info) or info['write_unavailable_reason'] in ('locked', 'storage_read_only')
                denied = helper('backup', library, copies, codes=(4,))
                assert denied['error']['message_id'] == 'am.library.locked'
            child.kill()
            child.wait(timeout=30)
            assert hashes(first) == baseline
            after = set(copies.glob('am-backup-*'))
            assert len(after - before) == (1 if point == 'after_publish' else 0)
            for published in after:
                assert (published / 'backup-manifest.json').is_file()
                cli('library', 'verify-backup', published)
            checked = helper('check', library)
            assert checked['corrupt'] == checked['unreadable'] == 0
            assert {str(p.relative_to(library)): hashlib.sha256(p.read_bytes()).hexdigest()
                    for p in library.rglob('*.zip')} == source_zips
            point_seconds[point] = round(time.monotonic() - point_start, 3)
        backup_kill_seconds = round(time.monotonic() - kill_start, 3)
        # T-040 J-3: resume the actual persisted queue, with a fresh epoch before
        # publication and a durable intent/checkpoint after publication. Earlier
        # published backups must remain byte-for-byte unchanged in both cases.
        job_copies = work / 'job-copies'
        job_copies.mkdir()
        job_first = Path(helper('backup', library, job_copies)['path'])
        job_baseline = hashes(job_first)
        job_kills = {}
        for point in ('before_publish', 'after_publish'):
            queued = helper('enqueue', library, job_copies)
            assert queued['queued'] is True and queued['type'] == 'library.backup'
            job_id = queued['job_id']
            before = set(job_copies.glob('am-backup-*'))
            child, _ = block('jobs', library, job_copies, point)
            with closing(sqlite3.connect(library / '.am/state.sqlite')) as db:
                state, checkpoint = db.execute('SELECT state,result_json FROM jobs WHERE job_id=?', (job_id,)).fetchone()
                assert state == 'running'
                if point == 'after_publish':
                    assert json.loads(checkpoint)['checkpoint']['phase'] == 'published'
            child.kill()
            child.wait(timeout=30)
            after = set(job_copies.glob('am-backup-*'))
            assert len(after - before) == (1 if point == 'after_publish' else 0)
            published_bytes = {str(p): hashes(p) for p in after}
            if point == 'before_publish':
                assert (job_copies / f'.am-backup-{job_id}.partial').is_dir()
            resumed = helper('jobs', library, job_copies)
            assert resumed['failed'] == 0
            final = set(job_copies.glob('am-backup-*'))
            assert len(final - before) == 1
            assert not list(job_copies.glob('.am-backup-*')), 'The known fresh job stage must be removed on resume'
            assert all(hashes(Path(p)) == data for p, data in published_bytes.items())
            assert hashes(job_first) == job_baseline
            with closing(sqlite3.connect(library / '.am/state.sqlite')) as db:
                state, result = db.execute('SELECT state,result_json FROM jobs WHERE job_id=?', (job_id,)).fetchone()
                assert state == 'succeeded' and 'checkpoint' not in json.loads(result)
                assert Path(json.loads(result)['path']) in final - before
                assert db.execute("SELECT count(*) FROM op_log WHERE code='backup' AND job_id=?", (job_id,)).fetchone()[0] == 1
            job_kills[point] = {'one_copy': True, 'old_copies_unchanged': True, 'no_stage': True}
        assert userdata(library) == original_user
        before_index = index_snapshot(library / '.am/index.sqlite')
        before_export = helper('export', library, work / 'export-before')
        target = work / 'killed-restore'
        restore_kill_start = time.monotonic()
        child, _ = block('restore', first, target, 'restore_asset')
        child.kill()
        child.wait(timeout=30)
        assert not target.exists()
        assert list(work.glob('.am-restore-*')), 'Kill must leave a private orphan, never a published library'
        restore_kill_seconds = round(time.monotonic() - restore_kill_start, 3)
        if sys.platform == 'win32':
            leftovers = {p.name: hashes(p) for p in work.glob('.am-restore-*')}
            assert len(leftovers) == 2, leftovers
            junction = work / ('.am-restore-' + str(uuid.uuid4()))
            subprocess.run(['cmd.exe', '/c', 'mklink', '/J', str(junction), str(copies)],
                           cwd=ROOT, env=env, capture_output=True, timeout=30, check=True)
            retry = [args.am, 'library', 'restore-backup', first, '--to', target]
            notice = subprocess.run(retry, cwd=ROOT, env=env, capture_output=True, encoding='utf8', timeout=120)
            assert notice.returncode == 0, (notice.stdout, notice.stderr)
            assert notice.stderr.count('Possible folder from an interrupted restore') == len(leftovers)
            assert 'no other restore is running' in notice.stderr and 'modified ' in notice.stderr
            assert all(name in notice.stderr for name in leftovers)
            assert junction.name not in notice.stderr and junction.is_dir()
            assert leftovers == {p.name: hashes(p) for p in work.glob('.am-restore-*') if p != junction}
            silent = subprocess.run([*retry, '--json'], cwd=ROOT, env=env, capture_output=True, encoding='utf8', timeout=120)
            assert silent.returncode == 4 and json.loads(silent.stdout)['error']['message_id'] == 'am.backup.target_exists'
            assert '.am-restore-' not in silent.stdout + silent.stderr
        # E2E: source created by the real import pipeline above; now remove only this synthetic library.
        shutil.rmtree(library)
        restored = work / 'restored'
        result = helper('restore', first, restored)
        assert result['library_id'] == seeded['library_id']
        assert userdata(restored) == original_user
        assert index_snapshot(restored / '.am/index.sqlite') == before_index
        assert helper('export', restored, work / 'export-after') == before_export
        assert hashes(first) == baseline
        if sys.platform == 'win32':
            queued = cli('library', 'backup', restored, '--to', copies, '--enqueue-only')
            assert queued['queued'] is True and queued['type'] == 'library.backup'
            completed = cli('jobs', 'run', restored)
            assert completed['processed'] == completed['succeeded'] == 1
            invalid_schedule = cli('library', 'backup-schedule', 'set', restored, '--to', copies, '--every', '0h', codes=(2,))
            assert invalid_schedule['error']['message_id'] == 'am.backup.schedule_invalid'
            configured = cli('library', 'backup-schedule', 'set', restored, '--to', copies, '--every', '1h')
            assert configured['schedule']['interval_seconds'] == 3600
            shown = cli('library', 'backup-schedule', 'show', restored)
            assert shown['schedule'] == configured['schedule'] and shown['runs_only_with_jobs_run'] is True
            assert configured['command'] == 'library backup-schedule set'
            assert shown['command'] == 'library backup-schedule show'
            scheduled = cli('jobs', 'run', restored)
            assert scheduled['processed'] == scheduled['succeeded'] == 1
            shown = cli('library', 'backup-schedule', 'show', restored)
            assert shown['schedule']['last_run'] is not None and shown['schedule']['last_success'] is not None
            assert cli('jobs', 'run', restored)['processed'] == 0
            assert cli('library', 'backup-schedule', 'clear', restored)['schedule'] is None
            actual = cli('library', 'backup', restored, '--to', copies, '--verify-source')
            cli('library', 'verify-backup', actual['path'], '--level', 'trial', '--work', work / 'cli-trial')
            assert not (work / 'cli-trial').exists()
            cli('library', 'restore-backup', actual['path'], '--to', work / 'cli-restored')
            # Independent consent for lost ZIPs and the entire user database.
            damaged_copy = work / 'damaged-copy'
            recovered = work / 'recovered'
            shutil.copytree(actual['path'], damaged_copy)
            restore = ('library', 'restore-backup', damaged_copy, '--to', recovered)
            invalid = cli(*restore, '--without-userdata', codes=(2,))
            assert invalid['error']['message_id'] == 'am.backup.userdata_intact'
            entries = json.loads((damaged_copy / 'backup-manifest.json').read_text('utf8'))['assets']
            assert len(entries) >= 2
            (damaged_copy / entries[0]['path']).unlink()
            check = cli('library', 'verify-backup', damaged_copy, codes=(1,))
            assert not check['verified'] and not check['userdata_damaged']
            assert check['damaged_assets'][0]['reason'] == 'missing'
            denied = cli(*restore, codes=(4,))
            assert denied['error']['message_id'] == 'am.backup.asset_damaged'
            assert denied['damaged_assets'] == check['damaged_assets']
            (damaged_copy / 'library/.am/userdata.sqlite').write_bytes(b'broken')
            cli(*restore, '--skip-damaged', codes=(4,))
            cli(*restore, '--without-userdata', codes=(4,))
            assert not recovered.exists()
            result = cli(*restore, '--skip-damaged', '--without-userdata', codes=(3,))
            assert result['skipped_damaged'] == check['damaged_assets']
            assert result['without_userdata'] and result['restored'] == len(entries) - 1
            assert not userdata(recovered)['collections']
            for entry in entries[1:]:
                path = Path(entry['path'])
                assert (recovered / path.relative_to('library')).read_bytes() == (damaged_copy / path).read_bytes()
            damaged_library = work / 'damaged-library'
            damaged_id = helper('seed', damaged_library)['asset_id']
            helper('damage', damaged_library, damaged_id)
            copied = cli('library', 'backup', damaged_library, '--to', copies)
            ordinary = json.loads((Path(copied['path']) / 'backup-manifest.json').read_text('utf8'))
            record = next(a for a in ordinary['assets'] if a['asset_id'] == damaged_id)
            assert record['source_check'] == 'not_checked'
            assert (Path(copied['path']) / record['path']).read_bytes() == (damaged_library / Path(record['path']).relative_to('library')).read_bytes()
            flagged = cli('library', 'backup', damaged_library, '--to', copies, '--verify-source', codes=(3,))
            checked = json.loads((Path(flagged['path']) / 'backup-manifest.json').read_text('utf8'))
            record = next(a for a in checked['assets'] if a['asset_id'] == damaged_id)
            assert checked['completeness'] == 'complete' and record['source_check'] == 'failed'
            assert any(w['message_id'] == 'am.backup.source_damaged' for w in flagged['warnings'])
            cli('library', 'verify-backup', flagged['path'], codes=(3,))
            cli('library', 'verify-backup', flagged['path'], '--level', 'trial', '--work', work / 'damaged-trial', codes=(3,))
            assert not (work / 'damaged-trial').exists()
        else:
            protected = hashes(restored)
            denied = cli('library', 'backup', restored, '--to', copies, codes=(4,))
            assert denied['error']['message_id'] == 'am.library.storage_read_only'
            denied = cli('library', 'restore-backup', first, '--to', work / 'linux-denied', codes=(4,))
            assert denied['error']['message_id'] == 'am.library.storage_read_only'
            assert not (work / 'linux-denied').exists()
            assert hashes(restored) == protected
        facts = {'req': 'K-118|K-119|K-120|ADR-0030', 'backup_kill_points': points,
                 'preserved_damage_excluded': True,
                 'job_kill_resume': job_kills,
                 'backup_kill_seconds': backup_kill_seconds, 'point_seconds': point_seconds,
                 'restore_kill_seconds': restore_kill_seconds,
                 'restore_kill_points': ['restore_asset'], 'seconds': round(time.monotonic() - start, 3),
                 'capabilities': 'request-local helper; real CLI product policy unchanged', 'platform': sys.platform}
        (work / 'facts.json').write_text(json.dumps(facts, indent=2) + '\n', 'utf8')
        print('PASS BackupProcess: ' + json.dumps(facts))
    finally:
        for child, log in children:
            if child.poll() is None:
                child.kill()
                child.wait(timeout=30)
            log.close()


if __name__ == '__main__':
    main()
