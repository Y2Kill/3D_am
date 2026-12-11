"""K-40/K-112 periodic matching measurement; existing synthetic libraries only."""
import argparse
import json
import os
from pathlib import Path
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
    work = scratch.own(args.work.resolve() / str(uuid.uuid4()))
    work.mkdir(parents=True)
    for key in list(os.environ):
        if key.startswith('AM_LOG_'):
            os.environ.pop(key)
    profile = work / 'profile'
    profile.mkdir()
    for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        os.environ[key] = str(profile)
    os.environ['AM_TEST_SCRATCH_PARENT'] = str(work)
    target = work / 'pairs.jsonl'
    metric, _ = measured([args.am.resolve(), 'dedup', 'run', args.library.resolve(), '--mode', 'fast',
                          '--out', target, '--json'], work)
    last = None
    records = 0
    with target.open(encoding='utf8') as stream:
        for line in stream:
            records += 1
            last = json.loads(line)
    assert last['type'] == 'summary'
    result = {'operation': 'dedup', 'metric': metric, 'records': records, 'summary': last,
              'cache': 'warm_or_uncontrolled', 'limits': 'none; observations only'}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + '\n', encoding='utf8')
    print(json.dumps(result))


if __name__ == '__main__':
    main()
