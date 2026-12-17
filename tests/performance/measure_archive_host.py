"""T-065. Windows Release, with a separate /DAM_ARCHIVE_HOST_PROBES build.

Place the two bin directories under .cache/t065/{release,probe}. Run with
--case solid, registered, collection, memory or peak. Only registered and collection
read real data. The CLI output and all source paths stay out of the report.
"""
import argparse
from collections import defaultdict
from datetime import datetime, timezone
import hashlib
import json
import lzma
import os
from pathlib import Path
import random
import shutil
import struct
import subprocess
import sys
import time
import zlib

ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / '.cache/t065'
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / 'tests/support'))
import scratch


def cli(build, args, work, mt=None):
    env = {k: v for k, v in os.environ.items() if not k.startswith('AM_LOG_') and k != 'T065_MT'}
    for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        env[key] = str(work)
    if mt is not None:
        env['T065_MT'] = str(mt)
    start = time.perf_counter()
    child = subprocess.run([build / 'am.exe', *args], cwd=work, env=env, capture_output=True)
    elapsed = time.perf_counter() - start
    if child.returncode:
        raise RuntimeError(f'CLI failed with exit code {child.returncode}')
    return child.stdout, elapsed, child.stderr


def host_metrics(stderr):
    # Each child belongs to exactly one Job. The same PID may be reused later.
    pending = defaultdict(list)
    hosts = []
    for line in stderr.splitlines():
        if not line.startswith(b'T065 {'):
            continue
        event = json.loads(line[5:])
        pid = event.pop('pid')
        if 'job' in event:
            if not event['job'] or not event['working_set']:
                raise RuntimeError('Invalid host memory counters')
            hosts.append(dict(**event, events=pending.pop(pid, [])))
        else:
            pending[pid].append(event)
    if pending or not hosts:
        raise RuntimeError('Missing host or job measurements')
    return hosts


def summary(host):
    events = host['events']
    inspected = [e for e in events if 'block' in e]
    completed = {e['pass'] for e in events if e.get('ok')}
    return {**{k: v for k, v in host.items() if k != 'events'},
            'open': [e for e in events if 'open' in e or 'blocks' in e or 'mt' in e],
            'extracts': [e for e in events if 'extract' in e],
            'peak_readers': max((e.get('reader_count', 0) for e in events), default=0),
            'peak_writers': max((e.get('writer_count', 0) for e in events), default=0),
            'full': sum(e['to_end'] for e in inspected if e['pass'] in completed),
            'prefix': sum(1-e['to_end'] for e in inspected if e['pass'] in completed),
            'unfinished': sum(e['pass'] not in completed for e in inspected),
            'largest': max(inspected, key=lambda e: e['bytes'], default=None)}


def scan(build, paths, work, profile='default', mt=None):
    plan = work / 'plan.json'
    try:
        _, elapsed, err = cli(build, ['import', 'scan', *paths, '--profile', profile,
                                      '--plan', plan, '--json'], work, mt)
        data = json.loads(plan.read_bytes())
        problems = [item.get('problem', {}) for key in ('nodes', 'archives', 'archive_entries') for item in data[key]]
        files = [n for n in data['nodes'] if n['kind'] == 'file']
        facts = dict(seconds=elapsed, files=len(files), bytes=sum(int(n['size']) for n in files if n.get('size')),
                     archives=len(data['archives']), entries=len(data['archive_entries']),
                     incomplete=data['scan']['completeness'] != 'complete', limits=data['scan']['limits_hit'],
                     unavailable=sum(n['status'] == 'unavailable' for n in files),
                     read_failed=sum(p.get('code') == 'read_failed' for p in problems),
                     source_changed=sum(p.get('message_id') == 'am.import.source_changed' for p in problems),
                     bad_entries=sum(e['status'] == 'unavailable' for e in data['archive_entries']),
                     corrupt=sum(p.get('message_id') == 'am.archive.entry_corrupt' for p in problems),
                     solid=sum(bool(a.get('solid')) for a in data['archives']))
        return facts, err
    finally:
        plan.unlink(missing_ok=True)


def collection(probe, work):
    registry = json.loads((ROOT / 'tests/real/registry.json').read_bytes())
    source = Path(registry['roots']['collection'])
    if not source.is_dir():
        raise RuntimeError('Registry root unavailable')
    facts, stderr = scan(probe, [source], work, 'telegram')
    # Retain only numeric probe records and engine labels for local analysis.
    with (WORK / 'collection-probes.jsonl').open('xb') as out:
        for line in stderr.splitlines():
            if line.startswith(b'T065 {'):
                out.write(line[5:] + b'\n')
    print(json.dumps(facts), flush=True)
    hosts = host_metrics(stderr)
    print(json.dumps(dict(scan=facts, hosts=len(hosts),
                          top_job=[summary(h) for h in sorted(hosts, key=lambda h: -h['job'])[:5]],
                          top_ws=summary(max(hosts, key=lambda h: h['working_set'])))), flush=True)


def number(n):
    for extra in range(8):
        if n < 1 << (7 * (extra + 1)):
            return bytes([256 - (256 >> extra) + (n >> (8 * extra))]) + n.to_bytes(8, 'little')[:extra]
    return b'\xff' + n.to_bytes(8, 'little')


def archive(path, names, sizes, checksums, coder, compressed, encode_header=False):
    # One 7z folder, per-file CRCs, uncompressed header. The packed stream is
    # supplied separately so large, repeated synthetic chunks need not live in RAM.
    count = number(len(names))
    packed = sum(len(part) for part in compressed)
    pack = b'\x06\x00\x01\x09' + number(packed) + b'\x00'
    unpack = b'\x07\x0b\x01\x00\x01' + coder + b'\x0c' + number(sum(sizes)) + b'\x00'
    streams = b'\x08\x0d' + count + b'\x09' + b''.join(map(number, sizes[:-1])) + b'\x0a\x01'
    streams += b''.join(struct.pack('<I', crc) for crc in checksums) + b'\x00'
    paths = b'\x00' + ''.join(name + '\0' for name in names).encode('utf-16le')
    files = b'\x05' + count + b'\x11' + number(len(paths)) + paths + b'\x00'
    header = b'\x01\x04' + pack + unpack + streams + b'\x00' + files + b'\x00'
    if encode_header:
        # Exercise Open with the same dictionary request as Extract.
        encoded = lzma1(header)
        pack = b'\x06' + number(packed) + b'\x01\x09' + number(len(encoded)) + b'\x00'
        unpack = b'\x07\x0b\x01\x00\x01' + coder + b'\x0c' + number(len(header))
        unpack += b'\x0a\x01' + struct.pack('<I', zlib.crc32(header)) + b'\x00'
        header = b'\x17' + pack + unpack + b'\x00'
        compressed = [*compressed, encoded]
        packed += len(encoded)
    start = struct.pack('<QQI', packed, len(header), zlib.crc32(header))
    with path.open('xb') as out:
        out.write(b'7z\xbc\xaf\x27\x1c\x00\x04' + struct.pack('<I', zlib.crc32(start)) + start)
        for part in compressed:
            out.write(part)
        out.write(header)


def solid(path, count, sample):
    # Matched name lengths. No entry has a nested archive signature.
    suffix = '.3mf' if sample else '.bin'
    names = [f'f{i:06}{suffix}' for i in range(count)]
    payloads = [b'T065' + hashlib.sha512(str(i).encode()).digest()[:60] for i in range(count)]
    packed = lzma.compress(b''.join(payloads), format=lzma.FORMAT_RAW,
                           filters=[dict(id=lzma.FILTER_LZMA2, dict_size=1 << 20)])
    archive(path, names, [64] * count, map(zlib.crc32, payloads), b'\x21\x21\x01\x10', [packed])


def lzma1(data):
    return lzma.compress(data, format=lzma.FORMAT_RAW,
                         filters=[dict(id=lzma.FILTER_LZMA1, dict_size=1 << 16)])


def low_memory_fixture(path, encode_header=False):
    # Stream for the one-file regression in test_archive_host.cpp. A large
    # declared LZMA dictionary does not require a large test archive.
    data = b'T065 sample'
    archive(path, ['x.3mf'], [len(data)], [zlib.crc32(data)],
            b'\x23\x03\x01\x01\x05\x5d' + struct.pack('<I', 128 << 20), [lzma1(data)], encode_header)


def registered(work, probe):
    registry = json.loads((ROOT / 'tests/real/registry.json').read_bytes())
    entry = next(e for e in registry['entries'] if e['id'] == 's1-sevenzip-split')
    root = Path(registry['roots'][entry['root']])
    paths = []
    for v in entry['volumes']:
        rel = Path(v['path'])
        if rel.is_absolute() or '..' in rel.parts:
            raise ValueError('Invalid registry entry')
        path = root / rel
        if not path.is_file() or path.stat().st_size != v['size_bytes']:
            raise RuntimeError('Registered volume unavailable or changed')
        with path.open('rb') as file:
            if hashlib.file_digest(file, 'sha256').hexdigest() != v['sha256']:
                raise RuntimeError('Registered volume SHA mismatch')
        paths.append(path)
    facts, err = scan(probe, paths, work)
    hosts = host_metrics(err)
    print(json.dumps(dict(registered=facts, probes=[summary(h) for h in hosts])), flush=True)
    if not facts['solid']:
        return []
    return paths


def lookup(build, paths, work):
    out, elapsed, err = cli(build, ['lookup', work / 'library', *paths, '--mode', 'deep',
                                   '--work', work / 'tmp', '--json'], work)
    lines = out.splitlines()
    obj = json.loads(lines[0])
    result = json.loads(lines[-2])
    if obj['type'] != 'object' or result['type'] != 'object_summary' or json.loads(lines[-1])['objects'] != 1:
        raise AssertionError('Unexpected lookup grouping')
    return dict(seconds=elapsed, entries=len(obj['entries']), incomplete=result['completeness'] != 'complete'), err


def peak_fixture():
    # Match the measured folder lengths, dictionary and entry count, without
    # using any source bytes. Each reset starts with compressed zeros, followed
    # by stored LZMA2 chunks. File boundaries and reset positions are synthetic.
    total, target, segment = 1096649330, 1088758604, 128 << 20
    page = b'\x02\xff\xff' + bytes(65536)

    def encode(size, zeros):
        packed = lzma.compress(bytes(zeros), format=lzma.FORMAT_RAW,
                               filters=[dict(id=lzma.FILTER_LZMA2, dict_size=1 << 16)])
        pages, tail = divmod(size - zeros, 65536)
        remainder = b'\x02' + struct.pack('>H', tail - 1) + bytes(tail) if tail else b''
        return packed[:-1] + page * pages + remainder

    count, last = divmod(total, segment)
    common = encode(segment, (total - target) // count)
    remaining = target - len(common) * count
    zeros = last - remaining
    tried = set()
    while zeros not in tried and 0 < zeros < last:
        tried.add(zeros)
        final = encode(last, zeros) + b'\0'
        if len(final) == remaining:
            break
        zeros += len(final) - remaining
    else:
        raise RuntimeError('Cannot match packed length')
    sizes = [segment * 2] * 3 + [segment * 2 + last]
    crc = zlib.crc32(bytes(segment * 2))
    return sizes, [crc] * 3 + [zlib.crc32(bytes(last), crc)], b'\x21\x21\x01\x1a', [common] * count + [final]


def memory_fixture(args):
    # One solid folder. Independent LZMA2 chunks start with a dictionary
    # reset. Only the last one carries the end marker. Keep one packed chunk
    # in memory and vary compressibility without changing the unpacked size.
    size = args.chunk_mib << 20
    count = args.chunks
    salt = random.Random(65).randbytes((1 << 20) * args.density // 100)
    data = (b'T065' + salt).ljust(1 << 20, b'\0')
    encoder = lzma.LZMACompressor(format=lzma.FORMAT_RAW,
                                  filters=[dict(id=lzma.FILTER_LZMA2, dict_size=1 << 16, preset=0)])
    crc = 0
    parts = []
    for _ in range(args.chunk_mib):
        parts.append(encoder.compress(data))
        crc = zlib.crc32(data, crc)
    packed = b''.join(parts) + encoder.flush()
    assert packed.endswith(b'\0') and (packed[0] == 1 or packed[0] >= 0xe0)
    coder = b'\x21\x21\x01' + bytes([2 * (args.dictionary_log2 - 12)])
    return [size] * count, [crc] * count, coder, [packed[:-1]] * (count - 1) + [packed]


def memory(args, work):
    sizes, correct, coder, streams = peak_fixture() if args.case == 'peak' else memory_fixture(args)
    count = len(sizes)
    path = work / 'memory.7z'
    names = [f'{i}.3mf' for i in range(count)]
    for bad in (False, True):
        checksums = correct.copy()
        if bad:
            checksums[-1] ^= 1
        archive(path, names, sizes, checksums, coder, streams)
        for mt in args.threads:
            facts, err = scan(args.probe.resolve(), [path], work, mt=mt or None)
            host, = host_metrics(err)
            result = summary(host)
            print(json.dumps(dict(mt=mt, bad=bad, facts=facts, probe=result)), flush=True)
            operation, = result['extracts']
            assert facts['solid'] == 1 and facts['entries'] == count and not facts['limits']
            assert facts['corrupt'] == facts['bad_entries'] == int(bad)
            assert result['largest']['bytes'] == sum(sizes) and operation['selected'] == count
            assert result['largest']['packed'] == sum(map(len, streams))
            assert operation['extract'] == 0 and operation['ok'] == int(not bad)
            if mt:
                assert result['open'][0]['mt'] == mt and max(operation['writers'], operation['readers']) <= mt
        path.unlink()


def experiments(args, work):
    normal, probe = args.bin.resolve(), args.probe.resolve()
    if args.case in ('memory', 'peak'):
        return memory(args, work)
    (work / 'tmp').mkdir()
    cli(normal, ['library', 'init', work / 'library'], work)

    def measure(paths, count, sample, repeats):
        for op in (scan, lookup):
            facts, err = op(probe, paths, work)
            observations = [summary(h) for h in host_metrics(err)]
            if count:
                expected = int(sample) + int(op == lookup)
                if (len(observations) != 1 or observations[0]['full'] != expected or
                        observations[0]['prefix'] or observations[0]['unfinished'] or
                        observations[0]['open'][-1]['blocks'] != 1 or not observations[0]['open'][-1]['solid'] or
                        any(e['selected'] != count for e in observations[0]['extracts']) or facts['incomplete'] or
                        facts['entries'] != count + int(op == lookup)):
                    raise AssertionError((observations, facts))
            times = []
            for _ in range(repeats):
                plain, err = op(normal, paths, work)
                if b'T065 {' in err or plain['entries'] != facts['entries'] or plain['incomplete'] != facts['incomplete']:
                    raise AssertionError('Probe and normal builds disagree')
                times.append(plain['seconds'])
            print(json.dumps(dict(op=op.__name__, count=count, sample=sample, facts=facts,
                                  probes=observations, times=times)), flush=True)

    if args.case == 'registered':
        paths = registered(work, probe)
        if paths:
            measure(paths, None, None, 1)
        return
    for count in (1000, 10000, 50000):
        for sample in (True, False):
            path = work / 'solid.7z'
            solid(path, count, sample)
            measure([path], count, sample, 3)
            path.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--case', choices=['collection', 'registered', 'solid', 'memory', 'peak'], required=True)
    parser.add_argument('--bin', type=Path, default=WORK / 'release/bin')
    parser.add_argument('--probe', type=Path, default=WORK / 'probe/bin')
    parser.add_argument('--dictionary-log2', type=int, default=24, choices=range(16, 30))
    parser.add_argument('--chunk-mib', type=int, default=64)
    parser.add_argument('--chunks', type=int, default=16)
    parser.add_argument('--density', type=int, default=50)
    parser.add_argument('--threads', type=int, nargs='+', default=[0, 1, 2, 4, 8], help='0 means engine default')
    args = parser.parse_args()
    if args.chunks < 2 or args.chunk_mib < 1 or not 1 <= args.density <= 99 or any(t not in range(10) for t in args.threads):
        parser.error('Invalid synthetic workload')
    with scratch.Workspace(WORK, args.case + '-') as owner:
        print(json.dumps(dict(started=datetime.now(timezone.utc).isoformat(), free=shutil.disk_usage(WORK).free)),
              flush=True)
        if args.case == 'collection':
            collection(args.probe.resolve(), owner.path)
        else:
            experiments(args, owner.path)
        owner.succeed()


if __name__ == '__main__':
    main()
