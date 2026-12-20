"""Aggregate the T-090 raw logs without counting nested phase time twice."""
from collections import defaultdict
import json
from pathlib import Path
from statistics import mean, median

WORK = Path(__file__).resolve().parents[2] / '.cache/t090'
MIB = 2**20


def summarize(job):
    phases = defaultdict(float)
    for name, (ns, _) in job['cells'].items():
        step, phase = name.split('.')
        if step in ('written', 'verify', 'digest', 'index', 'commit', 'lock', 'resource'):
            bucket = step
        elif step == 'host':
            bucket = 'receive' if phase in ('pipe', 'rest') else 'materialize'
        elif phase == 'rest' and step in ('prepare', 'preflight'):
            # Between the lease and create: snapshot, opening containers and building the request.
            # Inside create: preparing new sources, manifest and validation before commit.
            bucket = step
        elif phase == 'rest':
            bucket = 'other'
        elif phase == 'pipe':
            bucket = 'open'
        else:
            bucket = phase
        phases[bucket] += ns / 1e9
    seconds = (job['end'] - job['start']) / 1e9
    assert abs(sum(phases.values()) - seconds) < 1e-6
    phases['wall'] = seconds
    phases['coverage'] = 100 * (1 - phases['other'] / seconds)
    return phases


def calculate(run):
    jobs = run['jobs']
    samples = [summarize(job) for job in jobs]
    row = {k: mean(s.get(k, 0) for s in samples) for k in set().union(*samples)}
    row['span'] = (max(j['end'] for j in jobs) - min(j['start'] for j in jobs)) / 1e9
    row['raw'] = mean(z['raw'] for z in run['zips'])
    row['MBps'] = row['raw'] / 1e6 / row['wall']
    row['sum_MBps'] = row['raw'] * len(jobs) / 1e6 / row['span']
    row['zip'] = mean(z['size'] for z in run['zips'])
    for k in ('read', 'write'):
        row['disk_' + k] = run[k] / 1e6 / run['seconds']
    for k in ('peak', 'host_peak'):
        row[k] = run[k] / MIB
    row['cpu'] = mean(run['cpu'])
    row['scan'] = run['scan']
    if 'features' in run:
        row['features'] = run['features']
    if jobs[0]['extract']:
        for i, label in enumerate(('host_extract', 'host_read', 'host_send')):
            row[label] = mean(sum(e[i] for e in j['extract']) for j in jobs) / 1e9
        row['host_MBps'] = row['raw'] / 1e6 / row['host_extract']
    return row


def aggregate(runs):
    groups = defaultdict(list)
    for run in runs:
        groups[run['mode'], run['mib'], run['form'], run['parallel']].append(calculate(run))
    result = []
    for (mode, size, form, jobs), rows in sorted(groups.items()):
        values = {key: median(r.get(key, 0) for r in rows) for key in sorted(set().union(*rows))}
        result.append(dict(mode=mode, mib=size, form=form, parallel=jobs, n=len(rows), **values))
    return result


def save():
    runs = [json.loads(p.read_bytes()) for p in sorted((WORK / 'runs').glob('*.json'))]
    # A separate series allows rerunning all small cases after competing disk activity.
    pilot = []
    if (WORK / 'rar-isolated').is_dir():
        pilot = [r for r in runs if not r['mib']]
        runs = [r for r in runs if r['mib']]
        runs.extend(json.loads(p.read_bytes()) for p in sorted((WORK / 'rar-isolated').glob('*.json')))
    medians = aggregate(runs)
    assert len(runs) == 82 and len(medians) == 28
    assert all(row['n'] == (3 if row['mode'] == 'Release' else 1) for row in medians)
    sizes = (256, 1024, 4096)
    levels = [json.loads((WORK / f'levels-{n}.json').read_bytes()) for n in sizes]
    mesh = {n: [json.loads((WORK / 'inputs' / str(n) / (letter + '.json')).read_bytes())
                for letter in 'AB'] for n in sizes}
    data = dict(units={'parallel': '0 balanced default, 1 --jobs 1', 'cells': '[exclusive ns, logical bytes]',
                       'extract': '[wall ns, read callback ns, send callback ns, read bytes, sent bytes]',
                       'cpu': 'system percent per logical processor during import run',
                       'read_write': 'device bytes during import run',
                       'peak_host_peak': 'process peak working set bytes, sampled every 250 ms',
                       'medians': 'seconds, decimal MB/s, peak MiB, CPU and coverage percent, raw and zip bytes'},
                mesh=mesh, writer=levels, medians=medians, runs=runs, excluded_rar_pilot=pilot)
    target = WORK / 't090-windows.json'
    with target.open('x', encoding='utf8') as out:
        # Keep each raw observation together for comparisons between builds.
        out.write('{\n')
        for key, group in data.items():
            if key != 'units':
                out.write(',\n')
            out.write('  ' + json.dumps(key) + ': ')
            if isinstance(group, list):
                out.write('[\n    ' + ',\n    '.join(map(json.dumps, group)) + '\n  ]')
            else:
                out.write(json.dumps(group))
        out.write('\n}\n')


if __name__ == '__main__':
    save()
