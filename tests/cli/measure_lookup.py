"""T-051 observations: child peak memory while streaming external lookup results."""
import argparse
from contextlib import closing
import hashlib
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'performance'))
import scratch
from run_scale import measured


@scratch.runner
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    work = scratch.own(args.work.resolve() / str(uuid.uuid4()))
    work.mkdir(parents=True)
    profile = work / 'profile'
    profile.mkdir()
    for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        os.environ[key] = str(profile)
    os.environ['AM_TEST_SCRATCH_PARENT'] = str(work)
    for key in list(os.environ):
        if key.startswith('AM_LOG_'):
            os.environ.pop(key)
    source = work / 'lookup.bin'
    source.write_bytes(b'synthetic lookup source')
    digest = hashlib.sha256(source.read_bytes()).hexdigest()
    observations = []
    def asset_id(number):
        return f'00000000-0000-4000-8000-{number:012x}'
    for count in (1000, 100000):
        library = work / f'library-{count}'
        subprocess.run([args.am.resolve(), 'library', 'init', library], check=True, capture_output=True)
        with closing(sqlite3.connect(library / '.am/index.sqlite')) as db:
            db.executemany('INSERT INTO meta(key,value) VALUES(?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value',
                           [('writer_session', 'closed'), ('rebuild_required', '0')])
            db.executemany('INSERT INTO assets(asset_id,revision,rel_path,zip_size,zip_mtime_ns,manifest_sha256,'
                           'format_major,format_minor,created_at,modified_at,manifest_json) '
                           'VALUES(?,1,?,\'0\',0,?,1,0,?,?,\'{}\')',
                           ((asset_id(i), f'assets/{asset_id(i)}.zip', 'f' * 64,
                             '2026-12-12T00:00:00Z', '2026-12-12T00:00:00Z') for i in range(1, count + 1)))
            db.executemany('INSERT INTO files(asset_id,file_id,storage_path,name,name_key,size,sha256,origin_kind) '
                           'VALUES(?, ?,\'content/different.bin\',\'different.bin\',\'different.bin\',?,?,\'imported\')',
                           ((asset_id(i), asset_id(1), str(source.stat().st_size), digest) for i in range(1, count + 1)))
            db.commit()
        command = [args.am.resolve(), 'lookup', library, source, '--max-file-fanout', str(count + 1),
                   '--work', work / 'workspace', '--json']
        metric, output = measured(command, work)
        assert output.count(b'\n') == count + 3
        summary = json.loads(output.splitlines()[-1])
        assert summary['found_exact'] == 1
        observations.append({'matches': count, 'metric': metric, 'output_bytes': len(output),
                             'records': count + 3})
    report = {'data': 'synthetic index rows and one external file; no asset ZIP generation',
              'cache': 'warm_or_uncontrolled', 'build': 'caller binary; no normative thresholds',
              'binary_sha256': hashlib.sha256(args.am.read_bytes()).hexdigest(),
              'observations': observations}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print(json.dumps(report))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
