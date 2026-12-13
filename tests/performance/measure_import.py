"""K-33/SC-15 periodic import scan: 100 files against 100,000 synthetic assets."""
import argparse
import json
import os
from pathlib import Path
import sqlite3
import sys
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import scratch
from run_scale import measured


@scratch.runner
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--library', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    with sqlite3.connect(args.library.resolve().joinpath('.am/index.sqlite').as_uri() + '?mode=ro', uri=True) as db:
        assets = db.execute('SELECT count(*) FROM assets').fetchone()[0]
        assert assets == 100000, assets
    work = scratch.own(args.work.resolve() / str(uuid.uuid4()))
    source = work / 'source'
    source.mkdir(parents=True)
    for i in range(100):
        (source / f't053-{i:03}.stl').write_text(f'solid t053_{i}\nendsolid t053_{i}\n', encoding='ascii')
    profile = work / 'profile'
    profile.mkdir()
    for key in list(os.environ):
        if key.startswith('AM_LOG_'):
            os.environ.pop(key)
    for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        os.environ[key] = str(profile)
    os.environ['AM_TEST_SCRATCH_PARENT'] = str(work)
    target = work / 'plan.json'
    metric, _ = measured([args.am.resolve(), 'import', 'scan', source, '--single', '--hash',
                          '--library', args.library.resolve(), '--plan', target, '--json'], work)
    plan = json.loads(target.read_text('utf8'))
    assert len([n for n in plan['nodes'] if n['kind'] == 'file']) == 100
    assert len(plan['candidates']) == 1
    result = {'operation': 'import_scan', 'assets': assets, 'source_files': 100,
              'plan_version': plan['version'], 'metric': metric, 'plan_bytes': target.stat().st_size,
              'cache': 'warm_or_uncontrolled', 'limits': 'none; observations only'}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + '\n', encoding='utf8')
    print(json.dumps(result))


if __name__ == '__main__':
    main()
