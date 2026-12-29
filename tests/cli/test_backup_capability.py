"""Run positive process scenarios only when the product's target probe succeeds."""
import argparse
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
import scratch

ROOT = Path(__file__).resolve().parents[2]
@scratch.runner
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--helper', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    args = parser.parse_args()
    work = scratch.own(args.work.resolve() / ('probe-' + str(uuid.uuid4())))
    assert work.is_relative_to(ROOT / '.cache')
    work.mkdir(parents=True)
    env = os.environ.copy()
    env.pop('AM_LOG_DIR', None)
    result = subprocess.run([str(args.helper), 'probe', str(work), '-'], cwd=ROOT, env=env,
                            capture_output=True, encoding='utf8', timeout=30)  # hypothesis: stalled-process guard
    assert result.returncode == 0, (result.stdout, result.stderr)
    facts = json.loads(result.stdout)
    assert not list(work.iterdir()), 'The real probe must remove its private directory immediately'

    if not facts['supported']:
        error = facts['error']
        assert error['message_id'] == 'am.backup.target_unsupported'
        assert error['cause']['message_id'] == 'am.storage.publish_unsupported'
        detail = error['detail']
        assert 'errno=' in detail, error
        print('SKIP BackupProcess: measured atomic directory publication unsupported; ' + detail)
        raise SystemExit(77)
    runpy.run_path(str(Path(__file__).with_name('test_backup_process.py')), run_name='__main__')


if __name__ == '__main__':
    main()
