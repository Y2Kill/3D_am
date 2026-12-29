"""T-051: real imported library, read-only JSONL, schema artifacts and cancellation."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import signal
import sqlite3
from contextlib import closing
import subprocess
import sys
import threading
import time
import uuid
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
import scratch


def hashes(root):
    return {str(p.relative_to(root)): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in root.rglob('*') if p.is_file()}


def library_state(root):
    # SQLite readers may create volatile WAL/SHM files. Compare persistent bytes
    # and every logical table so a real write into WAL cannot evade the check.
    files = {path: digest for path, digest in hashes(root).items()
             if not path.endswith(('.sqlite-wal', '.sqlite-shm'))}
    databases = {}
    for path in sorted((root / '.am').glob('*.sqlite')):
        with closing(sqlite3.connect(path.as_uri() + '?mode=ro', uri=True)) as db:
            tables = [name for name, in db.execute("SELECT name FROM sqlite_master WHERE type='table' ORDER BY name")]
            databases[path.name] = (db.execute('PRAGMA user_version').fetchone(),
                                    [(name, sorted(db.execute('SELECT * FROM "' + name + '"').fetchall(), key=repr))
                                     for name in tables])
    return files, databases


@scratch.runner
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--fixture', type=Path, required=True)
    parser.add_argument('--writer', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--artifacts', type=Path, required=True)
    args = parser.parse_args()
    work = scratch.own(args.work.resolve() / str(uuid.uuid4()))
    work.mkdir(parents=True)
    environment = os.environ.copy()
    for key in list(environment):
        if key.startswith('AM_LOG_'):
            environment.pop(key)
    profile = work / 'profile'
    profile.mkdir()
    for key in ('HOME', 'USERPROFILE', 'APPDATA', 'LOCALAPPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        environment[key] = str(profile)
    environment['AM_TEST_SCRATCH_PARENT'] = str(work)
    result = subprocess.run([args.fixture.resolve(), work / 'fixture'], env=environment,
                            capture_output=True, text=True, encoding='utf8', timeout=120)
    assert result.returncode == 0, (result.stdout, result.stderr)
    fixture = json.loads(result.stdout)
    library, source = Path(fixture['library']), Path(fixture['source'])
    workspace = work / 'workspace'
    workspace.mkdir()

    def lookup(paths, *extra, code=0, as_json=True):
        command = [args.am.resolve(), 'lookup', library, *paths, '--work', workspace, *extra]
        if as_json:
            command.append('--json')
        process = subprocess.run(command, env=environment, capture_output=True, text=True,
                                 encoding='utf8', timeout=120)
        assert process.returncode == code, (command, process.returncode, process.stdout, process.stderr)
        assert list(workspace.iterdir()) == [], list(workspace.iterdir())
        return process

    def records(process):
        return [json.loads(line) for line in process.stdout.splitlines()]

    before = library_state(library), hashes(source.parent)
    original = records(lookup([source]))
    assert [r['type'] for r in original] == ['object', 'match', 'object_summary', 'summary'], original
    assert original[2]['result'] == 'found_exact'
    assert original[1]['asset']['asset'] == fixture['asset']
    assert any(e['method'] == 'sha256_input' for e in original[1]['evidence'])
    archive = work / 'repacked-雪.zip'
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as output:
        output.writestr('changed/a.stl', 'alpha1234')
        output.writestr('another/b.bin', 'beta5678')
    weak = records(lookup([archive], '--include-weak'))
    assert weak[-2]['result'] == 'found_heuristic_only', weak
    assert all(not e['exact'] for e in weak[1]['evidence'])
    text = lookup([archive], '--include-weak', as_json=False).stdout
    assert 'Possible match, requires verification' in text, text
    deep = lookup([archive], '--mode', 'deep')
    assert deep.stdout == lookup([archive], '--mode', 'deep').stdout
    assert any(e['method'] == 'set_equal' for r in records(deep) if r['type'] == 'match' for e in r['evidence'])
    assert before == (library_state(library), hashes(source.parent))
    unknown = work / 'unknown.bin'
    unknown.write_bytes(b'This file does not occur in the imported fixture.')
    absent = records(lookup([unknown]))
    assert absent[-2]['result'] == 'not_found' and absent[-2]['completeness'] == 'complete', absent
    producer = scratch.ArtifactProducer(args.artifacts.resolve(), 'cli-lookup')
    for number, row in enumerate(original + weak + records(deep) + absent):
        (producer.path / f'record-{number}.json').write_text(json.dumps(row), encoding='utf8')

    denied = records(lookup([library], code=2))
    assert denied[-1]['error']['message_id'] == 'am.lookup.input_inside_library', denied
    lookup([source], '--min-jaccard', '0.95', code=2)
    marker = work / 'writer.ready'
    holder = subprocess.Popen([args.writer.resolve(), 'hold', library, marker], env=environment,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding='utf8')
    try:
        until = time.monotonic() + 30  # hypothesis: stalled child guard
        while not marker.exists() and holder.poll() is None and time.monotonic() < until:
            time.sleep(.01)
        assert marker.exists(), 'Writer did not reach its barrier'
        before = library_state(library)
        assert records(lookup([source]))[-2]['result'] == 'found_exact'
        assert holder.poll() is None
        assert before == library_state(library)
    finally:
        marker.with_name(marker.name + '.release').write_text('release', encoding='ascii')
        try:
            holder.communicate(timeout=30)
        except subprocess.TimeoutExpired:
            holder.kill()
            holder.communicate()
        holder.stdout.close()
        holder.stderr.close()

    # Cancellation is a real signal to a process hashing a large presented file.
    large = work / 'large.bin'
    with large.open('wb') as output:
        output.truncate(256 * 1024 * 1024)  # hypothesis: signal workload, no latency assertion
    flags = subprocess.CREATE_NEW_PROCESS_GROUP if os.name == 'nt' else 0
    child = subprocess.Popen([args.am.resolve(), 'lookup', library, large, '--mode', 'deep',
                              '--work', workspace, '--json'], env=environment,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf8',
                             creationflags=flags)
    ready = threading.Event()
    errors = []
    def read_errors():
        for line in child.stderr:
            errors.append(line)
            if 'Inspecting lookup inputs' in line:
                ready.set()
    reader = threading.Thread(target=read_errors)
    reader.start()
    try:
        assert ready.wait(30), errors
        child.send_signal(signal.CTRL_BREAK_EVENT if os.name == 'nt' else signal.SIGINT)
        output = child.stdout.read()
        child.wait(timeout=30)
        reader.join(timeout=30)
        assert child.returncode == 3, (child.returncode, output, errors)
        assert list(workspace.iterdir()) == []
    finally:
        if child.poll() is None:
            child.kill()
            child.wait()
        reader.join(timeout=30)
        child.stdout.close()
        child.stderr.close()

    # Incompatible index must not be repaired by a read-only query.
    with closing(sqlite3.connect(library / '.am/index.sqlite')) as db:
        db.execute("UPDATE meta SET value='incompatible' WHERE key='minhash_algo'")
        db.commit()
    before = library_state(library)
    refused = records(lookup([source], code=4))
    assert refused[-1]['error']['message_id'] == 'am.match.index_rebuild_required', refused
    assert before == library_state(library)
    print('lookup CLI: imported ZIP, repack, schema artifacts, writer, boundaries, cancel, incompatible index: PASS')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
