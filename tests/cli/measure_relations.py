"""T-050 observations: child peak memory while streaming synthetic relations."""
import argparse
from contextlib import closing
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


def asset_id(number):
    return f'00000000-0000-4000-8000-{number:012x}'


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
    observations = []
    for count in (1000, 100000):
        library = work / f'library-{count}'
        subprocess.run([str(args.am.resolve()), 'library', 'init', str(library)], check=True, capture_output=True)
        with closing(sqlite3.connect(library / '.am/index.sqlite')) as db:
            db.executemany('INSERT INTO assets(asset_id,revision,rel_path,zip_size,zip_mtime_ns,manifest_sha256,'
                           'format_major,format_minor,created_at,modified_at,manifest_json) '
                           'VALUES(?,1,?,\'0\',0,?,1,0,?,?,\'{}\')',
                           ((asset_id(i), f'assets/{asset_id(i)}.zip', 'f' * 64,
                             '2026-12-11T00:00:00Z', '2026-12-11T00:00:00Z') for i in range(1, count + 2)))
            db.commit()
        with closing(sqlite3.connect(library / '.am/userdata.sqlite')) as db:
            db.executemany('INSERT INTO relations(rel_id,a_asset,a_rev,b_asset,b_rev,kind,evidence,created_at,updated_at) '
                           'VALUES(?,?,1,?,1,\'related\',\'{"manual":true}\',?,?)',
                           ((f'00000000-0000-7000-8000-{i:012x}', asset_id(1), asset_id(i + 2),
                             '2026-12-11T00:00:00Z', '2026-12-11T00:00:00Z') for i in range(count)))
            db.commit()
        metric, output = measured([args.am.resolve(), 'relations', 'list', library, '--json'], work)
        assert output.count(b'\n') == count
        observations.append({'rows': count, 'operation': 'list', 'metric': metric, 'output_bytes': len(output)})
        target = work / f'export-{count}.json'
        metric, _ = measured([args.am.resolve(), 'relations', 'export', library, '--out', target], work)
        observations.append({'rows': count, 'operation': 'export', 'metric': metric, 'output_bytes': target.stat().st_size})
    report = {'data': 'synthetic index/userdata only; no ZIP assets', 'cache': 'warm_or_uncontrolled',
              'limits': 'none; observations only', 'observations': observations}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print(json.dumps(report))


if __name__ == '__main__':
    main()
