"""T-044: real CLI Telegram/default comparison and immutable source bytes."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
PROJECT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PROJECT / 'tests/support'))
import scratch


def fingerprint(root):
    return {str(p.relative_to(root)): (p.stat().st_size, p.stat().st_mtime_ns,
                                      hashlib.sha256(p.read_bytes()).hexdigest())
            for p in root.rglob('*') if p.is_file()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--root', type=Path, required=True)
    args = parser.parse_args()
    with scratch.Workspace(args.root) as work:
        source = work.path / 'source'
        for name in ('t044-copy-set', 't044-copy-duplicates'):
            shutil.copytree(PROJECT / 'tests/fixtures/archives' / name, source / name)
        before = fingerprint(source)
        profile = work.path / 'profile'
        profile.mkdir()
        env = os.environ.copy()
        env.pop('AM_LOG_DIR', None)
        env.pop('AM_LOG_LEVEL', None)
        for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
            env[key] = str(profile)
        for selected in ('telegram', 'default'):
            output = work.path / (selected + '.json')
            process = subprocess.run([str(args.am.resolve()), 'import', 'scan', str(source),
                                      '--profile', selected, '--plan', str(output), '--json'],
                                     cwd=work.path, env=env, capture_output=True, text=True,
                                     encoding='utf8', timeout=120)
            assert process.returncode == 0, (process.stdout, process.stderr)
            plan = json.loads(output.read_text('utf8'))
            sets = [v for c in plan['candidates'] for v in c['volume_sets']]
            if selected == 'telegram':
                assert plan['scan']['completeness'] == 'complete', plan
                assert len(sets) == 1 and sets[0]['confirmed'] and len(sets[0]['members']) == 3, sets
                assert all(c['action'] == 'import' for c in plan['candidates']), plan['candidates']
                assert any('volume_hint_rejected' in c['reasons'] for c in plan['candidates'])
            else:
                assert not sets, sets
            assert fingerprint(source) == before, 'Source changed during scan'
        work.succeed()
    print('T-044 CLI: Telegram/default PASS; source unchanged')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
