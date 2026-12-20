"""Windows T-090 matrix. Run after t090_generate.py and the two t090_build.cmd builds."""
import ctypes as ct
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import zipfile

import psutil

ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / '.cache/t090'
ARCHIVES = ROOT / 'tests/fixtures/archives'
FORMS = {'folder': '', 'zip': '.zip', '7z': '.7z', 'split': '.7z.00?'}
STEPS = 'setup resource prepare host lock preflight pack digest written verify commit index'.split()
PHASES = 'rest read temp write flush sha crc trial deflate inflate pipe minhash cache'.split()


def disk_key():
    kernel = ct.windll.kernel32
    kernel.CreateFileW.restype = ct.c_void_p
    h = ct.c_void_p(kernel.CreateFileW('\\\\.\\' + WORK.drive, 0, 3, None, 3, 0, None))
    try:
        info = (ct.c_ulong * 3)()
        if not kernel.DeviceIoControl(h, 0x2d1080, None, 0, info, 12, ct.byref(ct.c_ulong()), None):
            raise ct.WinError()
        return 'PhysicalDrive' + str(info[1])
    finally:
        kernel.CloseHandle(h)


def decode(err):
    jobs, hosts = {}, {}
    for line in err.splitlines():
        if not line.startswith(b'T090'):
            continue
        kind, *fields = line.split()
        values = list(map(int, fields))
        key = values[0]
        job = jobs.setdefault(key, {'start': key, 'cells': {}, 'extract': []}) if kind != b'T090H' else None
        if kind == b'T090P':
            hosts[values[1]] = job
        elif kind == b'T090H':
            hosts[key]['extract'].append(values[1:])
        else:
            _, end, step, phase, ns, count = values
            job['end'] = end
            job['cells'][STEPS[step] + '.' + PHASES[phase]] = [ns, count]
    for j in jobs.values():
        assert sum(v[0] for v in j['cells'].values()) == j['end'] - j['start']
    return list(jobs.values())


def run(directory, mode, *args, monitor=False):
    env = {k: v for k, v in os.environ.items() if not k.startswith('AM_LOG_')}
    for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        env[key] = str(directory)
    stats = {}
    command = [WORK / mode / 'bin/am.exe', *args, '--json']
    if monitor:
        key = disk_key()
        psutil.cpu_percent(percpu=True)
        before = psutil.disk_io_counters(perdisk=True)[key]
    start = time.perf_counter()
    with tempfile.TemporaryFile(dir=directory) as log:
        p = subprocess.Popen(command, cwd=directory, env=env, stdout=subprocess.PIPE, stderr=log)
        out = None
        if monitor:
            proc = psutil.Process(p.pid)
            peak, host_peak = 0, 0
            while p.poll() is None:
                try:
                    peak = max(peak, proc.memory_info().peak_wset)
                    for child in proc.children():
                        host_peak = max(host_peak, child.memory_info().peak_wset)
                except psutil.NoSuchProcess:
                    pass
                try:
                    out = p.communicate(timeout=.25)[0]
                    break
                except subprocess.TimeoutExpired:
                    continue
        if out is None:
            out = p.communicate()[0]
        stats['seconds'] = time.perf_counter() - start
        if monitor:
            stats.update(cpu=psutil.cpu_percent(percpu=True), peak=peak, host_peak=host_peak)
            after = psutil.disk_io_counters(perdisk=True)[key]
            stats.update(read=after.read_bytes - before.read_bytes, write=after.write_bytes - before.write_bytes)
        log.seek(0)
        err = log.read()
    if p.returncode:
        raise RuntimeError((args[0:2], p.returncode, out[:1500], err[-700:]))
    if monitor:
        stats['jobs'] = decode(err)
    return json.loads(out), stats


def measure(form, size, jobs, repeat, mode='Release'):
    result = dict(form=form, mib=size, parallel=jobs, repeat=repeat, mode=mode)
    if size:
        base = WORK / 'inputs' / str(size)
        sources = [path for n in 'AB' for path in sorted(base.glob(n + FORMS[form]))]
        assert len(sources) == (6 if form == 'split' else 2)
        expected = 2
    else:
        sources = [ARCHIVES / form]
        expected = 1
    with tempfile.TemporaryDirectory(dir=WORK, prefix='measure-') as tmp:
        directory = Path(tmp)
        plan = directory / 'plan.json'
        lib = directory / 'lib'
        run(directory, mode, 'library', 'init', lib)
        summary, scan = run(directory, mode, 'import', 'scan', *sources, '--plan', plan)
        assert summary['actions'] == {'import': expected} and summary['completeness'] == 'complete', summary
        options = ['--jobs', '1'] if jobs == 1 else []
        summary, stats = run(directory, mode, 'import', 'run', '--plan', plan, '--library', lib,
                             *options, monitor=True)
        assert len(stats['jobs']) == expected and all(c['status'] == 'created' for c in summary['candidates'])
        result.update(stats, scan=scan['seconds'])
        result['zips'] = []
        for path in sorted((lib / 'assets').rglob('*.zip')):
            with zipfile.ZipFile(path) as archive:
                entries = [e for e in archive.infolist() if e.filename.startswith('content/')]
                raw = sum(e.file_size for e in entries)
                if size:
                    assert raw == size * 2**20, (raw, size)
                result['zips'].append(dict(raw=raw, size=path.stat().st_size,
                    stored=sum(e.compress_type == 0 for e in entries),
                    deflate=sum(e.compress_type == 8 for e in entries)))
        assert len(result['zips']) == expected
        if form not in ('zip', 'folder'):
            for job in stats['jobs']:
                assert job['extract'] and sum(e[4] for e in job['extract']) == result['zips'][0]['raw']
        if size == 1024 and mode == 'Release' and form == 'folder' and jobs == 1:
            summary, feature = run(directory, mode, 'features', 'build', lib, '--all')
            result['features'] = feature['seconds']
            print('features', summary, flush=True)
    return result


if __name__ == '__main__':
    rar_only = sys.argv[1:] == ['--rar-only']
    if len(sys.argv) > 1 and not rar_only:
        result = measure(sys.argv[1], int(sys.argv[2]), 1, 0)
        print(result)
        sys.exit()
    results = WORK / ('rar-isolated' if rar_only else 'runs')
    results.mkdir(exist_ok=True)
    cases = [(f, 0, 1, i, 'Release') for i in range(3) for f in ('rar5', 'rar5-solid', 'rar5-volumes')]
    if not rar_only:
        cases += [(f, size, jobs, i, 'Release') for size in (256, 1024, 4096)
                  for i in range(3) for f in FORMS for jobs in (1, 0)]
        cases.append(('7z', 1024, 1, 0, 'Debug'))
    for case in cases:
        target = results / ('-'.join(map(str, case)) + '.json')
        if not target.exists():
            print(time.strftime('%H:%M:%S'), case, flush=True)
            result = measure(*case)
            target.write_text(json.dumps(result), encoding='utf8')
            print('seconds', result['seconds'], flush=True)
