"""T-058: real SQLite contention across processes, synthetic libraries only."""
import argparse
from contextlib import closing
import hashlib
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import time
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
import scratch


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


@scratch.runner
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--helper', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--case', choices=('metadata', 'copy'), required=True)
    args = parser.parse_args()
    if args.case == 'copy' and sys.platform != 'win32':
        print('SKIP: production library writes require verified fixed NTFS; Linux is read_only_default')
        return 77
    with scratch.Workspace(args.work.resolve(), 'busy-') as owned:
        work = owned.path
        env = os.environ.copy()
        for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
            env[key] = str(work)
        env.pop('AM_LOG_DIR', None)
        helper, am = args.helper.resolve(), args.am.resolve()

        def run(exe, *parameters):
            result = subprocess.run([str(exe), *map(str, parameters)], cwd=work, env=env,
                                    capture_output=True, encoding='utf8', timeout=45)
            assert result.returncode == 0, (parameters, result.returncode, result.stdout, result.stderr)
            return json.loads(result.stdout)

        facts = {'req': 'K-123', 'case': args.case, 'outcomes': []}
        for expires in (False, True):
            root = work / ('expires' if expires else 'released')
            seed = run(helper, 'seed', root, '-', 1)
            identifier = seed['assets'][0]
            original = next((root / 'assets').rglob('*.zip'))
            before = digest(original)
            marker = work / ('ready-expired' if expires else 'ready-released')
            command = ([str(helper), 'busy_change', str(root), str(marker), '150' if expires else '2000']
                       if args.case == 'metadata' else
                       [str(am), 'library', 'copy', str(root), identifier, '--json', '--verbose'])
            process = None
            with closing(sqlite3.connect(root / '.am/state.sqlite', timeout=0)) as holder:
                try:
                    if args.case == 'metadata':
                        process = subprocess.Popen(command, cwd=work, env=env, stdout=subprocess.PIPE,
                                                   stderr=subprocess.PIPE, encoding='utf8')
                        guard = time.monotonic() + 30  # hypothesis: stalled-child guard
                        while not marker.exists():
                            assert process.poll() is None, process.communicate()
                            assert time.monotonic() < guard, 'Metadata child did not reach its open barrier'
                            time.sleep(.005)
                    holder.execute('BEGIN IMMEDIATE')
                    started = time.monotonic()
                    if args.case == 'metadata':
                        Path(str(marker) + '.release').write_text('continue', encoding='utf8')
                    else:
                        process = subprocess.Popen(command, cwd=work, env=env, stdout=subprocess.PIPE,
                                                   stderr=subprocess.PIPE, encoding='utf8')
                    if not expires:
                        try:
                            process.wait(timeout=.3)
                        except subprocess.TimeoutExpired:
                            pass
                        else:
                            raise AssertionError(('Writer failed before the 300 ms holder released', process.communicate()))
                        holder.commit()
                    stdout, stderr = process.communicate(timeout=40)
                    elapsed = time.monotonic() - started
                    value = json.loads(stdout)
                    assert process.returncode == (4 if expires else 0), (command, value, stderr)
                    if expires:
                        if args.case == 'metadata':
                            assert value['error'] == 'am.repo.locked', value
                            assert value['code'] == 'am.locked', value
                            assert elapsed >= .15, elapsed
                        else:
                            error = value['error']
                            assert error['code'] == 'am.locked', value
                            assert error['message_id'] in ('am.library.locked', 'am.repo.locked'), value
                            assert elapsed >= 10, elapsed  # the named default budget, not a performance norm
                            assert value['asset_id'] is None, value
                        assert digest(original) == before
                        assert len(list((root / 'assets').rglob('*.zip'))) == 1
                    elif args.case == 'metadata':
                        assert value['revision'] == 2, value
                        with zipfile.ZipFile(original) as archive:
                            document = json.loads(archive.read('manifest.json'))
                        assert document['asset']['metadata']['title'] == 'After SQLite contention', document['asset']
                    else:
                        assert value['asset_id'] != identifier and value['revision'] == 1, value
                        assert len(list((root / 'assets').rglob('*.zip'))) == 2
                        assert digest(original) == before
                    assert not list((root / '.am/.am-tmp').iterdir())
                    facts['outcomes'].append({'expired': expires, 'seconds': elapsed,
                                              'message_id': value.get('error')})
                finally:
                    holder.rollback()
                    if process is not None and process.poll() is None:
                        process.kill()
                        process.communicate(timeout=30)
            # Recovery/verification and a fresh attempt after a real deadline failure.
            run(helper, 'verify', root, '-')
            if expires:
                if args.case == 'metadata':
                    retry = work / 'retry'; Path(str(retry) + '.release').write_text('continue', encoding='utf8')
                    assert run(helper, 'busy_change', root, retry, 2000)['revision'] == 2
                else:
                    assert run(am, 'library', 'copy', root, identifier, '--json')['asset_id'] != identifier
                run(helper, 'verify', root, '-')
        print('PASS ' + json.dumps(facts))
        owned.succeed()
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
