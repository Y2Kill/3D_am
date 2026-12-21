"""T-094. Windows Release only. Isolated libraries from reproducible payloads."""
import json
import os
from pathlib import Path
import shutil
import statistics
import struct
import subprocess
import sys
import tempfile
import time
import zipfile
import zlib

import numpy as np
import psutil

from t090_generate import mesh

WORK = Path(__file__).resolve().parents[2] / '.cache/t094'
GIB = 1 << 30
CASES = {'a': (1, GIB, 0), 'b': (0, 0, GIB), 'c': (8, GIB // 4, 2 * GIB)}


def chunk(name, data):
    return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))


def generate(case, folder):
    models, size, pictures = CASES[case]
    rng = np.random.default_rng(9400 + ord(case))
    folder.mkdir()
    for n in range(models):
        path = folder / f'mesh{n}.stl'
        triangles, tail = divmod(size - 84, 50)
        mesh(path, triangles, rng)
        with path.open('ab') as f:
            f.write(bytes(tail))
    if pictures:
        # Unfiltered noisy RGB, with a private ancillary chunk for exact byte counts.
        q, r = divmod(pictures, 2000)
        width = 400
        height = (q - 2048) // (1 + width * 3)
        header = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
        end = chunk(b'IEND', b'')
        for n in range(2000):
            pixels = rng.integers(256, size=(height, 1 + width * 3), dtype='u1')
            pixels[:, 0] = 0
            image = header + chunk(b'IDAT', zlib.compress(pixels, 0))
            pad = q + (n < r) - len(image) - 12 - len(end)
            (folder / f'view{n:04}.png').write_bytes(image + chunk(b'paDd', bytes(pad)) + end)


def invoke(work, build, *args):
    binary = WORK / build
    assert 'CMAKE_BUILD_TYPE:STRING=Release' in (binary / 'CMakeCache.txt').read_text(encoding='utf-8')
    env = {k: v for k, v in os.environ.items() if not k.startswith('AM_LOG_')}
    for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        env[key] = str(work)
    with tempfile.TemporaryFile(dir=work) as log:
        start = time.perf_counter()
        p = subprocess.Popen([binary / 'bin/am.exe', *args, '--json'], cwd=work, env=env,
                             stdout=subprocess.PIPE, stderr=log)
        proc = psutil.Process(p.pid)
        peak = 0
        while True:
            try:
                peak = max(peak, proc.memory_info().peak_wset)
            except psutil.NoSuchProcess:
                pass
            try:
                out = p.communicate(timeout=.05)[0]
                break
            except subprocess.TimeoutExpired:
                pass
        wall = time.perf_counter() - start
        log.seek(0)
        err = log.read()
    if p.returncode:
        raise RuntimeError((args[:2], p.returncode, out[:1500], err[-700:]))
    return json.loads(out), wall, peak, err


def inspect(case, path):
    models, size, pictures = CASES[case]
    with zipfile.ZipFile(path) as archive:
        manifest = json.loads(archive.read('manifest.json'))
        entries = archive.infolist()[1:]
        assert len(entries) == len(manifest['files']) == models + (2000 if pictures else 0)
        deflate = [e.file_size for e in entries if e.compress_type == 8]
        stored = [e.file_size for e in entries if e.compress_type == 0]
        assert deflate == [size] * models and sum(stored) == pictures
        assert len(deflate) + len(stored) == len(entries)
        return manifest, sum(deflate) + sum(stored)


def seed(case):
    root = WORK / ('seed-' + case)
    if root.exists():
        inspect(case, asset(root))
        return
    with tempfile.TemporaryDirectory(dir=WORK) as temp:
        work = Path(temp)
        source, lib, plan = work / 'source', work / 'library', work / 'plan.json'
        generate(case, source)
        print('Generated', case, flush=True)
        invoke(work, 'Release', 'library', 'init', lib)
        scan = invoke(work, 'Release', 'import', 'scan', source, '--plan', plan)[0]
        assert scan['actions'] == {'import': 1} and scan['completeness'] == 'complete', scan['actions']
        created = invoke(work, 'Release', 'import', 'run', '--plan', plan, '--library', lib, '--jobs', '1')[0]
        assert created['candidates'][0]['status'] == 'created', created['candidates'][0]
        inspect(case, asset(lib))
        lib.rename(root)
    print('Seeded', case, asset(root).stat().st_size, flush=True)


def asset(root):
    path, = (root / 'assets').rglob('*.zip')
    return path


STEPS = 'other base manifest raw finish digest written verify replace journal index'.split()
PHASES = 'rest wait read write flush inflate crc sha'.split()


def decode(err):
    times = {}
    for line in err.splitlines():
        if not line.startswith(b'T094 '):
            continue
        _, who, *nums = line.decode().split()
        if who == 'start':
            times['startup_ns'] = int(nums[0])
            continue
        step, phase, ns, size, calls = map(int, nums)
        row = times.setdefault(who, {}).setdefault(STEPS[step] + '.' + PHASES[phase], [0, 0, 0])
        row[0] += ns
        row[1] += size
        row[2] += calls
    return times


def measure(case, build):
    original = WORK / ('seed-' + case)
    source = asset(original)
    before, raw = inspect(case, source)
    size = source.stat().st_size
    with tempfile.TemporaryDirectory(dir=WORK) as temp:
        work = Path(temp)
        lib = work / 'library'
        # Copy the closed library and preserve the timestamps used by sync.
        shutil.copytree(original, lib)
        start = time.perf_counter()
        shutil.copyfile(source, work / 'copy.zip')
        copy = time.perf_counter() - start
        result, wall, peak, err = invoke(work, build, 'tag', 'add', lib, source.stem, 'T094')
        after, _ = inspect(case, asset(lib))
        assert not result['no_op'] and result['revision'] == before['asset']['revision'] + 1
        assert 'T094' in after['asset']['metadata']['tags'] and after['files'] == before['files']
        assert after['asset']['revision'] == result['revision']
        profile = decode(err)
        if build == 'Profile':
            assert 'main' in profile and profile['main']['digest.sha'][1] == asset(lib).stat().st_size
        return dict(wall=wall, peak=peak, copy=copy, zip_bytes=size, raw_bytes=raw,
                    zip_MBps=size / 1e6 / wall, raw_MBps=raw / 1e6 / wall, profile=profile)


def summary(row):
    values = {k: row[k] for k in ('wall', 'peak', 'copy', 'zip_MBps', 'raw_MBps')}
    profile = row['profile']
    if not profile:
        return values
    main = profile['main']
    for step in STEPS:
        values[step] = sum(v[0] for k, v in main.items() if k.split('.')[0] == step) / 1e9
    values['flush'] = main['finish.flush'][0] / 1e9
    values['finish'] -= values['flush']
    values['startup'] = profile['startup_ns'] / 1e9
    values['outside'] = row['wall'] - sum(v[0] for v in main.values()) / 1e9 - values['startup']
    for step in ('raw', 'digest', 'written', 'verify'):
        for phase in PHASES:
            key = step + '.' + phase
            values[key] = main.get(key, [0])[0] / 1e9
            if step == 'verify':
                values['workers.' + phase] = profile.get('worker', {}).get(key, [0])[0] / 1e9
    values['checks'] = values['written'] + values['verify']
    values['checks_pct'] = values['checks'] * 100 / row['wall']
    return values


def calibrate():
    samples = []
    for _ in range(3):
        for count in (1, os.cpu_count()):
            sample = subprocess.check_output([WORK / 'Release/bin/t094_memory.exe',
                                              asset(WORK / 'seed-a'), str(count)], cwd=WORK)
            samples.append(list(map(int, sample.split())))
    data = dict(columns=['threads', 'private_before', 'private_live', 'working_set_before',
                         'working_set_live'], samples=samples)
    print(data, flush=True)
    (WORK / 'memory.json').write_text(json.dumps(data, indent=2) + '\n', encoding='utf-8')


def run(name, build):
    directory = WORK / name / build
    directory.mkdir(parents=True, exist_ok=True)
    data = dict(build_type='Release', instrumented=build == 'Profile',
                logical_cpus=os.cpu_count(), ram=psutil.virtual_memory().total,
                cases={}, medians={})
    for n in range(3):
        for case in CASES:
            output = directory / f'{case}{n}.json'
            if not output.exists():
                row = measure(case, build)
                output.write_text(json.dumps(row), encoding='utf-8')
            row = json.loads(output.read_text(encoding='utf-8'))
            data['cases'].setdefault(case, []).append(row)
            print(name, build, case, n, round(row['wall'], 3), round(row['zip_MBps'], 2),
                  round(summary(row).get('checks_pct', 0), 2), flush=True)
    for case, rows in data['cases'].items():
        samples = [summary(row) for row in rows]
        data['medians'][case] = {key: statistics.median(s[key] for s in samples) for key in samples[0]}
    (directory / 'results.json').write_text(json.dumps(data, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    if sys.argv[1:] == ['memory']:
        calibrate()
    elif sys.argv[1:] == ['seed']:
        for case in CASES:
            seed(case)
    elif len(sys.argv) == 3 and sys.argv[1] in ('before', 'after') and sys.argv[2] in ('Release', 'Profile'):
        run(*sys.argv[1:])
    else:
        raise SystemExit('Use seed, memory, or before|after Release|Profile')
