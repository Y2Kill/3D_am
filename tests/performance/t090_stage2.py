"""Stage two of T-090. Requires the same A/B seeds as the initial profile."""
import json
import os
import subprocess
import tempfile
from pathlib import Path
import time

from t090_levels import sha
from t090_measure import WORK, measure
from t090_results import aggregate

ARCHIVE = Path(__file__).parent / 'results'
BASE = json.loads((ARCHIVE / '2026-12-20-t090-windows.json').read_bytes())


def check(run):
    if run['mib'] != 4096:
        return
    previous = [r for r in BASE['runs'] if r['mib'] == 4096 and r['form'] == run['form']
                and r['parallel'] == run['parallel']]
    if run['peak'] > max(r['peak'] for r in previous) + 256 * 2**20:
        raise RuntimeError('T-090: import working set exceeded stage one by more than 256 MiB')


def reference(size):
    source = WORK / 'inputs' / str(size) / 'A'
    with tempfile.TemporaryDirectory(dir=WORK, prefix='ref-') as temp:
        root = Path(temp)
        env = dict(os.environ, TMP=temp, TEMP=temp, HOME=temp, LOCALAPPDATA=temp, APPDATA=temp)
        subprocess.run([WORK / 'Release/bin/t090_writer.exe', source, root, 'reference'],
                       cwd=root, env=env, check=True)
        asset, = (root / 'assets').rglob('*.zip')
        digest = sha(asset)
        if digest != sha(root / 'level6.zip'):
            raise RuntimeError('T-090: ZIP differs between 1 and 6 CPUs')
        return dict(mib=size, bytes=asset.stat().st_size, zip_sha256=digest)


def matrix():
    out = WORK / 'stage2'
    out.mkdir(exist_ok=True)
    cases = [(form, size, jobs, i, 'Release') for size in (1024, 4096)
             for i in range(3) for form in ('folder', '7z') for jobs in (1, 0)]
    cases.append(('7z', 1024, 1, 0, 'Debug'))
    runs = []
    for case in cases:
        path = out / ('-'.join(map(str, case)) + '.json')
        if not path.exists():
            print(time.strftime('%H:%M:%S'), case, flush=True)
            d = measure(*case)
            path.write_text(json.dumps(d), encoding='utf8')
            print(d['seconds'], d['peak'], flush=True)
        run = json.loads(path.read_bytes())
        check(run)
        runs.append(run)
    return runs


if __name__ == '__main__':
    runs = matrix()
    medians = aggregate(runs)
    assert len(medians) == 9 and all(r['n'] == (3 if r['mode'] == 'Release' else 1) for r in medians)
    steps = [json.loads((WORK / f'e{i}.json').read_bytes()) for i in range(5)]
    levels = [json.loads((WORK / f'e1-{size}.json').read_bytes()) for size in (256, 1024, 4096)]
    assert all(old['inputs'] == new['inputs'] for old, new in zip(BASE['writer'], levels))
    blocks = []
    for line in (WORK / 'blocks.txt').read_text(encoding='utf16').splitlines():
        size, slots, length, seconds = line.split()
        blocks.append(dict(mib=int(size), slots=int(slots), compressed=int(length), seconds=float(seconds)))
    assert len(blocks) == 36
    references = [reference(size) for size in (256, 1024, 4096)]
    data = dict(references=references, units=BASE['units'], medians=medians, runs=runs, steps=steps, writer_e1=levels, blocks=blocks)
    with (WORK / 't090-stage2.json').open('w', encoding='utf8') as output:
        output.write('{\n  "units": ' + json.dumps(data.pop('units')))
        for name, items in data.items():
            output.write(',\n  "' + name + '": [\n    ' + ',\n    '.join(map(json.dumps, items)) + '\n  ]')
        output.write('\n}\n')
