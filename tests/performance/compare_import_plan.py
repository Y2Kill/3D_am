"""T-064 differential checks. Pass the uninstrumented before and after bin directories.

Build am_cli, am_archive_host and am_compare_import_plan in both revisions, using
the same test driver. Example: compare_import_plan.py BEFORE AFTER --check corpus
"""
import argparse
import copy
import json
import os
from pathlib import Path
import subprocess
import sys
from types import SimpleNamespace
import zipfile

ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / '.cache/t064'
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / 'tests/import_corpus'))
import run_import_corpus as corpus
import scratch


def driver(directory, request, **options):
    result = subprocess.run([directory / EXE], input=json.dumps(request).encode(), capture_output=True, **options)
    if result.returncode not in (0, 2):
        raise RuntimeError((result.returncode, result.stderr))
    return result.returncode, json.loads(result.stdout) if result.stdout else None


def models(builds):
    fixtures = ROOT / 'tests/fixtures/import_plans'
    plans = {f.stem: json.loads(f.read_bytes()) for f in fixtures.glob('*.json')}
    # Versions before encoding choice used the ordinary ZIP record.
    for version in range(1, 5):
        plan = copy.deepcopy(plans['v5-user'])
        plan['version'] = version
        plan['archives'][0].pop('name_encoding')
        plan['candidates'][0]['reasons'] = []
        if version < 3:
            plan['profile']['limits'].pop('max_depth')
            plan['archives'][0].pop('depth')
        if version == 1:
            plan['profile'].pop('limits')
            plan.pop('archives')
            plan.pop('archive_entries')
            plan['candidates'] = []
        plans[f'v{version}'] = plan
    rejected = 0
    for name, plan in plans.items():
        def compare(value, code):
            before, after = [driver(d, {'model': value}) for d in builds]
            if before != after or before[0] != code:
                raise AssertionError((name, before, after))
            if code == 0 and json.loads(before[1]['bytes']) != value:
                raise AssertionError(f'{name}: model changed')
            if code == 2 and before[1]['message_id'] != 'am.import.plan_invalid':
                raise AssertionError((name, before))
        compare(plan, 0)
        bad = copy.deepcopy(plan)
        bad['unknown'] = True
        compare(bad, 2)
        rejected += 1
        # Compound violations exercise the order of linear checks vs schema errors.
        for group, key in [('archive_entries', 'path_raw'), ('nodes', 'path_raw'),
                           ('nodes', 'name_raw'), ('roots', 'path_raw')]:
            if bad.get(group):
                bad[group][0][key] = '0X'
                compare(bad, 2)
                rejected += 1
    print(f'PASS: {len(plans)} models, {rejected} negative cases')


def publications(builds, only):
    cases = ROOT / 'tests/fixtures/import'
    compared = 0

    def run(args, **kwargs):
        nonlocal compared
        if args[1:3] == ['import', 'scan']:
            end = args.index('--plan')
            options = args[end + 2:]
            request = dict(roots=args[3:end], profile='default', hash=False, single=False, skip_identical=False)
            flags = iter(options)
            for flag in flags:
                if flag in ('--library', '--profile'):
                    request[flag[2:]] = next(flags)
                elif flag in ('--hash', '--single', '--skip-identical'):
                    request[flag[2:].replace('-', '_')] = True
                elif flag != '--json':
                    raise ValueError(flag)
            # Use one generated source, one library state and the very same output path.
            output = Path(args[end + 1])
            request['output'] = str(output)
            data = []
            for directory in builds:
                code, error = driver(directory, request, cwd=kwargs['cwd'], env=kwargs['env'])
                if code:
                    raise AssertionError(error)
                data.append(output.read_bytes())
                output.unlink()
            if data[0] != data[1]:
                raise AssertionError(f'Published bytes changed: {output}')
            compared += 1
        # Keep the runner's real CLI, edits, imports, rescans and invariant checks.
        return subprocess.run(args, **kwargs)

    previous = corpus.subprocess
    corpus.subprocess = SimpleNamespace(run=run)
    skipped = []
    try:
        for name in ([only] if only else sorted(f.parent.name for f in cases.glob('*/case.json'))):
            status = corpus.run_case(builds[1] / CLI, cases, WORK, name)
            if status == 77:
                skipped.append(name)
            elif status:
                raise RuntimeError((name, status))
    finally:
        corpus.subprocess = previous
    if not compared:
        raise AssertionError('No published plans compared')
    print(f'PASS: {compared} byte-identical publications, skipped: {skipped}')


def oversized(builds):
    with scratch.Workspace(WORK, 'oversize-') as owner:
        work = owner.path
        temp, target = work / 'tmp', work / 'target'
        temp.mkdir()
        target.mkdir()
        env = {k: v for k, v in os.environ.items() if not k.startswith('AM_LOG_')}
        for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
            env[key] = str(temp)
        archive = work / 'input.zip'
        # The names and their hex representations alone exceed 128 MiB in v6.
        with zipfile.ZipFile(archive, 'x', compression=zipfile.ZIP_STORED) as out:
            tail = ('a' * 190 + '/') * 20 + 'item.bin'
            for i in range(12_000):
                out.writestr(zipfile.ZipInfo(f'{i:05}/' + tail), b'x')
        for flags in (['--json'], ['--json', '--verbose']):
            results = []
            for directory in builds:
                stamps = [p.stat().st_mtime_ns for p in (target, temp)]
                result = subprocess.run([directory / CLI, 'import', 'scan', archive, '--plan',
                                         target / 'plan.json', *flags], cwd=work, env=env, capture_output=True)
                results.append((result.returncode, result.stdout, result.stderr))
                if (result.returncode != 2 or json.loads(result.stdout)['error']['message_id'] != 'am.import.plan_invalid'
                        or any(target.iterdir()) or any(temp.iterdir()) or set(work.iterdir()) != {archive, target, temp}):
                    raise AssertionError(results[-1])
                # Also catch a create/delete pair, which the old writer performed.
                if directory == builds[1] and stamps != [p.stat().st_mtime_ns for p in (target, temp)]:
                    raise AssertionError('Temporary directory or destination was modified')
            if results[0] != results[1]:
                raise AssertionError(results)
            print('PASS:', *flags, results[1], flush=True)
        owner.succeed()


CLI = 'am.exe' if os.name == 'nt' else 'am'
EXE = 'am_compare_import_plan' + Path(CLI).suffix
if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('before', type=Path)
    parser.add_argument('after', type=Path)
    parser.add_argument('--check', choices=['models', 'corpus', 'oversized'], required=True)
    parser.add_argument('--case', help='Only this corpus case')
    args = parser.parse_args()
    bins = [args.before.resolve(), args.after.resolve()]
    if args.check == 'corpus':
        publications(bins, args.case)
    elif args.check == 'models':
        models(bins)
    else:
        oversized(bins)
