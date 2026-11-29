"""T-038 B-3/B-4/R-1/E2E: real processes; request-local write capabilities only in the helper."""
import argparse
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

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/e2e'))
from run_e2e import index_snapshot


def hashes(root):
    return {str(p.relative_to(root)): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in root.rglob('*') if p.is_file()}


def userdata(root):
    with closing(sqlite3.connect(root / '.am/userdata.sqlite')) as db:
        tables = sorted(r[0] for r in db.execute("SELECT name FROM sqlite_schema WHERE type='table'"))
        return {t: sorted(db.execute('SELECT * FROM "' + t.replace('"', '""') + '"').fetchall(), key=repr)
                for t in tables}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--helper', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    args = parser.parse_args()
    work = args.work.resolve() / str(uuid.uuid4())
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

    try:
        library = work / 'library'
        seeded = helper('seed', library)
        copies = work / 'copies'
        copies.mkdir()
        first = Path(helper('backup', library, copies)['path'])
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
            actual = cli('library', 'backup', restored, '--to', copies, '--verify-source')
            cli('library', 'verify-backup', actual['path'], '--level', 'trial', '--work', work / 'cli-trial')
            assert not (work / 'cli-trial').exists()
            cli('library', 'restore-backup', actual['path'], '--to', work / 'cli-restored')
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
