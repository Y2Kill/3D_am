"""T-064, Windows Release. Measure scan and a single read-only run preflight in fresh processes.

Build am_cli, am_archive_host and am_measure_import_plan with /DAM_IMPORT_STAGE_PROBES.
Run with --case zip, --case 7z or --case real. Results are append-free JSON Lines.
Only --case real reads the collection, once, using the registered root in place.
"""
import argparse
import ctypes as ct
from ctypes import wintypes as wt
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zipfile
import zlib

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / '.cache/t064'
sys.path.insert(0, str(ROOT / 'tests/support'))
import scratch


def seven_uint(value):
    """7z integers used by this generator (less than 2**28)."""
    for width in range(4):
        if value < 1 << (7 * (width + 1)):
            prefix = 256 - (256 >> width)
            return bytes([prefix | (value >> (8 * width))]) + struct.pack('<I', value)[:width]
    raise ValueError('Fixture is too large')


def archive(path, count):
    # Same names and one-byte payloads for both readers, no per-file filesystem overhead.
    names = (f'f{i:06}.bin' for i in range(count))
    if path.suffix == '.zip':
        with zipfile.ZipFile(path, 'x', compression=zipfile.ZIP_STORED, allowZip64=True) as out:
            for name in names:
                out.writestr(zipfile.ZipInfo(name), b'x')
        return
    # One 7z Copy folder, a one-byte substream and a CRC per file, uncompressed header.
    n = seven_uint(count)
    pack = b'\x06\x00\x01\x09' + n + b'\x00'
    unpack = b'\x07\x0b\x01\x00\x01\x01\x00\x0c' + n + b'\x00'
    crc = struct.pack('<I', zlib.crc32(b'x'))
    streams = b'\x08\x0d' + n + b'\x09' + b'\x01' * (count - 1) + b'\x0a\x01' + crc * count + b'\x00'
    paths = b'\x00' + ''.join(name + '\0' for name in names).encode('utf-16le')
    files = b'\x05' + n + b'\x11' + seven_uint(len(paths)) + paths + b'\x00'
    header = b'\x01\x04' + pack + unpack + streams + b'\x00' + files + b'\x00'
    start = struct.pack('<QQI', count, len(header), zlib.crc32(header))
    with path.open('xb') as out:
        out.write(b'7z\xbc\xaf\x27\x1c\x00\x04' + struct.pack('<I', zlib.crc32(start)) + start)
        out.write(b'x' * count)
        out.write(header)


class ProcessEntry(ct.Structure):
    _fields_ = [('size', wt.DWORD), ('usage', wt.DWORD), ('pid', wt.DWORD), ('heap', ct.c_size_t),
                ('module', wt.DWORD), ('threads', wt.DWORD), ('parent', wt.DWORD), ('priority', wt.LONG),
                ('flags', wt.DWORD), ('exe', wt.WCHAR * 260)]


class Memory(ct.Structure):
    _fields_ = [('size', wt.DWORD), ('faults', wt.DWORD), ('peak', ct.c_size_t), ('other', ct.c_size_t * 7)]


def windows_api():
    api = ct.WinDLL('kernel32', use_last_error=True)
    for name, result, args in (
            ('CreateToolhelp32Snapshot', wt.HANDLE, [wt.DWORD, wt.DWORD]),
            ('Process32FirstW', wt.BOOL, [wt.HANDLE, ct.POINTER(ProcessEntry)]),
            ('Process32NextW', wt.BOOL, [wt.HANDLE, ct.POINTER(ProcessEntry)]),
            ('OpenProcess', wt.HANDLE, [wt.DWORD, wt.BOOL, wt.DWORD]),
            ('K32GetProcessMemoryInfo', wt.BOOL, [wt.HANDLE, ct.POINTER(Memory), wt.DWORD]),
            ('CloseHandle', wt.BOOL, [wt.HANDLE])):
        fn = getattr(api, name)
        fn.argtypes, fn.restype = args, result
    return api


def discover_hosts(api, pid, hosts):
    # Keep handles until exit so the OS can report the lifetime high-water mark.
    snapshot = api.CreateToolhelp32Snapshot(2, 0)  # TH32CS_SNAPPROCESS
    if snapshot == ct.c_void_p(-1).value:
        raise ct.WinError(ct.get_last_error())
    try:
        entry = ProcessEntry()
        entry.size = ct.sizeof(entry)
        more = api.Process32FirstW(snapshot, ct.byref(entry))
        while more:
            if entry.parent == pid and entry.exe.lower() == 'am-archive-host.exe' and entry.pid not in hosts:
                handle = api.OpenProcess(0x1000, False, entry.pid)  # PROCESS_QUERY_LIMITED_INFORMATION
                if handle:
                    hosts[entry.pid] = handle
            more = api.Process32NextW(snapshot, ct.byref(entry))
    finally:
        api.CloseHandle(snapshot)


def peak(api, handle):
    value = Memory()
    if not api.K32GetProcessMemoryInfo(handle, ct.byref(value), ct.sizeof(value)):
        raise ct.WinError(ct.get_last_error())
    return value.peak


def measure(command, work, monitor_hosts):
    api = windows_api()
    hosts = {}
    row = {'started': datetime.now(timezone.utc).isoformat(), 'stages': []}
    with tempfile.TemporaryFile(dir=work) as out, tempfile.TemporaryFile(dir=work) as err:
        start = time.perf_counter()
        with subprocess.Popen(command, cwd=work, stdout=out, stderr=err) as process:
            try:
                while monitor_hosts and process.poll() is None:
                    discover_hosts(api, process.pid, hosts)
                    try:
                        process.wait(timeout=0.05)
                    except subprocess.TimeoutExpired:
                        pass
                row['code'] = process.wait()
                row['seconds'] = time.perf_counter() - start
                row['peak'] = peak(api, int(process._handle))
                row['observed_hosts'] = len(hosts)
                row['host_peak'] = max((peak(api, h) for h in hosts.values()), default=None)
            finally:
                for handle in hosts.values():
                    api.CloseHandle(handle)
        err.seek(0)
        for line in err:
            if line.startswith(b'{"stage":'):
                row['stages'].append(json.loads(line))
            elif line.startswith(b'{"serialized_bytes":'):
                row['serialized_bytes'] = json.loads(line)['serialized_bytes']
            elif line.startswith(b'{') and b'"counts":' in line:
                row['inventory'] = json.loads(line)
        out.seek(0)
        # Diagnostics and plans may contain private paths, never persist them.
        try:
            result = json.load(out)
        except (ValueError, UnicodeError):
            result = {}
        row['error'] = result.get('error', {}).get('message_id')
        if 'validated' in result:
            row['validated'] = result['validated']
    return row


def real_problems(plan):
    data = json.loads(plan.read_bytes())
    problems = [item.get('problem', {}) for key in ('nodes', 'archives', 'archive_entries') for item in data[key]]
    return {'source_changed': sum(p.get('message_id') == 'am.import.source_changed' for p in problems),
            'read_failed': sum(p.get('code') == 'read_failed' for p in problems),
            'unavailable_files': sum(n['kind'] == 'file' and n['status'] == 'unavailable' for n in data['nodes'])}


def run(args, work, report):
    def save(row):
        print(json.dumps(row, separators=(',', ':')), file=report, flush=True)

    def sample(group, repeat, sources, expected=None, part=0):
        plan = work / 'plan.json'
        key = dict(case=args.case, group=group, repeat=repeat, part=part)
        profile = 'telegram' if args.case == 'real' else 'default'
        scan = measure([args.bin / 'am.exe', 'import', 'scan', *sources, '--profile', profile,
                        '--plan', plan, '--json'], work, args.case != 'zip')
        size = plan.stat().st_size if plan.exists() else None
        if args.case == 'real' and size:
            scan['problems'] = real_problems(plan)
        save(dict(**key, operation='scan', plan_bytes=size, **scan))
        print(group, repeat, part, 'scan', scan['code'], round(scan['seconds'], 3), scan['error'], flush=True)
        if not scan['stages']:
            raise RuntimeError('Missing stage probes')
        if 'serialized_bytes' in scan:
            if size is not None and size != scan['serialized_bytes']:
                raise RuntimeError('Counted and published sizes differ')
            if group == 'million' and [s['stage'] for s in scan['stages']] != [
                    'scan.start', 'scan.inventory', 'scan.plan', 'scan.size', 'scan.failed']:
                raise RuntimeError('Unexpected oversized plan rejection stage')
        if expected is not None:
            facts = scan.get('inventory', {})
            if facts.get('entries') != expected or not facts['complete'] or facts['archives'] != len(sources):
                raise RuntimeError('Incomplete synthetic inventory')
            if args.case == '7z' and scan['observed_hosts'] < len(sources):
                raise RuntimeError('Missed a synthetic archive host')
        if scan['code']:
            if size is not None or scan['error'] != 'am.import.plan_invalid' or group not in ('million', 'real'):
                raise RuntimeError('Unexpected scan failure')
            if list(work.glob('.am-import-plan-*.tmp')):
                raise RuntimeError('Temporary plan survived failed publication')
            return
        if not size or group == 'million':
            raise RuntimeError('Unexpected publication result')
        if args.case != 'real':
            check = measure([args.bin / 'am_measure_import_plan.exe', plan, work / 'library'], work, False)
            save(dict(**key, operation='run', plan_bytes=size, **check))
            if check['code'] or not check.get('validated') or not check['stages']:
                raise RuntimeError('Read-only preflight failed')
        plan.unlink()

    if args.case == 'real':
        registry = json.loads((ROOT / 'tests/real/registry.json').read_bytes())
        source = Path(registry['roots']['collection'])
        if not source.is_dir():
            raise RuntimeError('Registered collection unavailable')
        sample('real', 1, [source])
        return

    for group, count in [('10k', 10_000), ('100k', 100_000), ('million', 100_000), ('batch', 100_000)]:
        if args.group and args.group != group:
            continue
        total = 10 if group in ('million', 'batch') else 1
        save(dict(case=args.case, group=group, free_before_generation=shutil.disk_usage(work).free))
        sources = [work / f'archive-{i:02}.{args.case}' for i in range(total)]
        archive(sources[0], count)
        for target in sources[1:]:
            shutil.copyfile(sources[0], target)
        for repeat in range(1, 4):
            if group == 'batch':
                for i, source in enumerate(sources, 1):
                    sample(group, repeat, [source], count, i)
            else:
                sample(group, repeat, sources, count * total)
        for source in sources:
            source.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bin', type=Path, default=WORK / 'release/bin')
    parser.add_argument('--case', choices=['zip', '7z', 'real'], required=True)
    parser.add_argument('--group', choices=['10k', '100k', 'million', 'batch'])
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    if os.name != 'nt' or (args.group and args.case == 'real'):
        parser.error('Use Windows, with --group only for synthetic archives')
    args.bin = args.bin.resolve()
    with scratch.Workspace(WORK, 'scan-') as owner, scratch.checked_path(args.output).open('x', encoding='utf8') as report:
        for key in list(os.environ):
            if key.startswith('AM_LOG_'):
                os.environ.pop(key)
        for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
            os.environ[key] = str(owner.path)
        run(args, owner.path, report)
        owner.succeed()


if __name__ == '__main__':
    main()
