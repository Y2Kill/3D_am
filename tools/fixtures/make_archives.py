#!/usr/bin/env python3
"""Small deterministic payloads for ADR-0040; creation tools are not needed in CI.

Expected names, sizes and digests come from these input bytes, never from an
archive listing. The archive encoders may include their own timestamps/version.
"""
import argparse
import hashlib
import json
from pathlib import Path
import random
import shutil
import subprocess
import zipfile
import sys
import io


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument('--rar', default=r'C:\Program Files\WinRAR\Rar.exe')
    parser.add_argument('--seven', default=r'C:\Program Files\7-Zip\7z.exe')
    parser.add_argument('--t043', action='store_true', help='Create only the additional T-043 cases')
    parser.add_argument('--t043-volume-probe', action='store_true', help='Add the first-volume nesting fixture')
    parser.add_argument('--t043-ratio', action='store_true', help='Add the actual-output ratio fixture')
    parser.add_argument('--t043-special', action='store_true', help='Add a deterministic POSIX FIFO 7z header')
    parser.add_argument('--t043-parameters', action='store_true', help='Add stored 7z archives with 10 and 10000 entries')
    parser.add_argument('--t044', action='store_true', help='Create only the copy-suffix grouping fixtures')
    args = parser.parse_args()
    if args.t044:
        return t044(args)
    if args.t043_parameters:
        return t043_parameters(args)
    if args.t043_special:
        return t043_special(args)
    if args.t043_ratio:
        return t043_ratio(args)
    if args.t043_volume_probe:
        return t043_volume_probe(args)
    if args.t043:
        return t043(args)
    root = args.root.resolve()
    output = root / 'tests/fixtures/archives'
    source = root / '.cache/t042-fixture-source'
    source.mkdir(parents=True, exist_ok=True)
    output.mkdir(parents=True, exist_ok=True)
    rng = random.Random(20261202)
    payload = {
        'model.stl': rng.randbytes(16384),
        'parts/модель.stl': rng.randbytes(4096),
        'parts/フィギュア.txt': ('vertex 1 2 3\n' * 500).encode(),
        'empty.txt': b'',
    }
    for name, data in payload.items():
        path = source / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    (source / 'empty_dir').mkdir(exist_ok=True)
    cases = []

    def expected(values):
        return {name: {'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()}
                for name, data in sorted(values.items())}

    def case(name, volumes, expect='ok', values=payload, errors=None):
        cases.append({'name': name, 'volumes': [str(v.relative_to(output)).replace('\\', '/') for v in volumes],
                      'expect': expect, 'files': expected(values), 'errors': errors or [],
                      'directories': [] if name == '7z-empty' else ['empty_dir'] if name == '7z-directories'
                      else ['empty_dir', 'parts']})

    def build(name, program, options, filename):
        folder = output / name
        folder.mkdir(exist_ok=True)
        target = folder / filename
        if any(folder.iterdir()):
            raise RuntimeError(f'Refusing to overwrite existing fixture directory: {folder}')
        command = [program, 'a', *options, str(target), '*']
        result = subprocess.run(command, cwd=source, capture_output=True)
        if result.returncode:
            raise RuntimeError(f'{command}: {result.returncode}: {result.stdout[-1000:]!r} {result.stderr[-1000:]!r}')
        return sorted(folder.iterdir())

    def clone(name, paths):
        folder = output / name
        folder.mkdir(exist_ok=True)
        result = []
        for path in paths:
            target = folder / path.name
            shutil.copyfile(path, target)
            result.append(target)
        return result

    errors = ['am.archive.corrupt', 'am.archive.entry_corrupt', 'am.archive.entry_truncated',
              'am.archive.volume_missing', 'am.archive.volume_order', 'am.archive.not_archive']
    rar = build('rar5', args.rar, ['-ma5', '-m3', '-r', '-ep1', '-idq'], 'set.rar')
    case('rar5', rar)
    solid = build('rar5-solid', args.rar, ['-ma5', '-m5', '-s', '-r', '-ep1', '-idq'], 'set.rar')
    case('rar5-solid', solid)
    stored = build('rar5-store', args.rar, ['-ma5', '-m0', '-r', '-ep1', '-idq'], 'set.rar')
    case('rar5-store', stored)
    volumes = build('rar5-volumes', args.rar, ['-ma5', '-m3', '-v8k', '-r', '-ep1', '-idq'], 'set.rar')
    if len(volumes) < 3:
        raise RuntimeError('Fixture must contain at least three volumes')
    case('rar5-volumes', volumes)
    renamed = clone('rar5-telegram', volumes)
    for i, path in enumerate(renamed):
        target = path.with_name('set.rar' if not i else f'set ({i+1}).rar')
        path.rename(target)
        renamed[i] = target
    case('rar5-telegram', renamed)
    case('rar5-missing', [volumes[0], *volumes[2:]], 'error', errors=errors)
    case('rar5-order', [volumes[0], *reversed(volumes[1:])], 'error', errors=errors)
    for name, action in [('rar5-truncated', 'cut'), ('rar5-zero', 'zero'), ('rar5-header', 'header')]:
        paths = clone(name, volumes)
        data = paths[-1].read_bytes()
        paths[-1].write_bytes(data[:len(data)//2] if action == 'cut' else b'\0'*len(data) if action == 'zero' else data[:32])
        case(name, paths, 'error', errors=errors)
    for name, paths in [('rar5-store-damaged', stored), ('rar5-damaged', rar)]:
        paths = clone(name, paths)
        data = bytearray(paths[0].read_bytes())
        for i in range(16):
            data[len(data)//2+i] ^= 0xff
        paths[0].write_bytes(data)
        case(name, paths, 'error', errors=errors)
    rr = build('rar5-recovery', args.rar, ['-ma5', '-m3', '-rr5%', '-r', '-ep1', '-idq'], 'set.rar')
    damaged = clone('rar5-recovery-damaged', rr)
    data = bytearray(damaged[0].read_bytes()); data[len(data)//2] ^= 0xff; damaged[0].write_bytes(data)
    case('rar5-recovery', rr)
    case('rar5-recovery-damaged', damaged, 'error', errors=errors)
    for name, option in [('rar5-data-encrypted', '-psecret'), ('rar5-headers-encrypted', '-hpsecret')]:
        paths = build(name, args.rar, ['-ma5', '-m3', option, '-r', '-ep1', '-idq'], 'set.rar')
        case(name, paths, 'error', errors=['am.archive.encrypted'])
    for name, method in [('7z-solid', ['-m0=LZMA2', '-ms=on']), ('7z-ppmd', ['-m0=PPMd']),
                         ('7z-bcj2', ['-m0=BCJ2', '-m1=LZMA:d20', '-m2=LZMA:d19', '-m3=LZMA:d19',
                                      '-mb0:1', '-mb0s1:2', '-mb0s2:3'])]:
        paths = build(name, args.seven, ['-t7z', '-mx5', '-r', *method], 'set.7z')
        case(name, paths)
    seven = output / '7z-solid/set.7z'
    damaged = clone('7z-damaged', [seven])
    data = bytearray(damaged[0].read_bytes()); data[len(data)//2] ^= 0xff; damaged[0].write_bytes(data)
    case('7z-damaged', damaged, 'error', errors=errors)
    split = build('7z-split', args.seven, ['-t7z', '-mx5', '-v8k', '-r'], 'set.7z')
    case('7z-split', split)
    tailed = clone('7z-tail', split)
    tail = b'x' * (1024 * 1024)
    with tailed[-1].open('ab') as stream:
        stream.write(tail)
    case('7z-tail', tailed)
    cases[-1]['tail_bytes'] = len(tail)
    case('7z-split-missing', [split[0], *split[2:]], 'error', errors=errors)
    case('7z-split-order', [split[0], *reversed(split[1:])], 'error', errors=errors)
    renamed = clone('7z-telegram', split)
    for i, path in enumerate(renamed):
        target = path.with_name(f'arbitrary-{i}.bin'); path.rename(target); renamed[i] = target
    case('7z-telegram', renamed)
    tiny = output / '7z-tiny-prefix'; tiny.mkdir(exist_ok=True)
    data = seven.read_bytes()
    (tiny / 'first.bin').write_bytes(data[:16])
    (tiny / 'second.bin').write_bytes(data[16:])
    case('7z-tiny-prefix', [tiny / 'first.bin', tiny / 'second.bin'])
    for name, options in [('7z-data-encrypted', ['-psecret']), ('7z-headers-encrypted', ['-psecret', '-mhe=on'])]:
        paths = build(name, args.seven, ['-t7z', '-mx5', '-r', *options], 'set.7z')
        case(name, paths, 'error', errors=['am.archive.encrypted'])
    for name, original in [('rar5-wrong-extension', rar[0]), ('7z-wrong-extension', seven)]:
        paths = clone(name, [original]); target = paths[0].with_suffix('.zip');paths[0].rename(target);case(name, [target])
    # A real nested ZIP at the RAR tail reproduces the S1 format-bidder trap.
    nested = source / 'zz-tail.zip'
    with zipfile.ZipFile(nested, 'w', compression=zipfile.ZIP_STORED) as z:
        z.writestr('inner.txt', b'inner ZIP is not the outer archive')
    tail_payload = dict(payload, **{'zz-tail.zip': nested.read_bytes()})
    paths = build('rar5-zip-tail', args.rar, ['-ma5', '-m0', '-r', '-ep1', '-idq'], 'set.rar')
    case('rar5-zip-tail', paths, values=tail_payload)
    nested.unlink()
    only = source / 'empty_dir'
    for name, empty in [('7z-empty', True), ('7z-directories', False)]:
        folder = output / name; folder.mkdir(exist_ok=True); target = folder / 'set.7z'
        result = subprocess.run([args.seven, 'a', '-t7z', str(target), str(only)], capture_output=True)
        if result.returncode:
            raise RuntimeError('Empty directory creation failed')
        if empty:
            result = subprocess.run([args.seven, 'd', str(target), 'empty_dir'], capture_output=True)
            if result.returncode:
                raise RuntimeError('Empty archive creation failed')
        case(name, [target], values={})
    manifest = {'format': 'am-archive-fixtures', 'version': 1, 'cases': cases}
    (output / 'cases.json').write_text(json.dumps(manifest, ensure_ascii=False, indent=2)+'\n', encoding='utf8', newline='\n')
    files = sorted(p for p in output.rglob('*') if p.is_file() and p.name != 'SHA256SUMS')
    (output / 'SHA256SUMS').write_text(''.join(
        hashlib.sha256(p.read_bytes()).hexdigest() + '  ' + p.relative_to(output).as_posix() + '\n'
        for p in files), encoding='utf8', newline='\n')
    size = sum(p.stat().st_size for p in output.rglob('*') if p.is_file())
    if size > 3*1024*1024:
        raise RuntimeError(f'Corpus too large: {size}')
    print(f'{len(cases)} cases, {size} bytes; expected digests from generator inputs')


def t043(args):
    """Additive cases only. Existing corpus bytes and expectations are never rewritten."""
    root = args.root.resolve()
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(root / 'tests/support'))
    import scratch
    output = root / 'tests/fixtures/archives'
    destinations = ['t043-' + name for name in ('zip-in-rar5', 'zip-in-7z', 'rar5-in-zip',
        '7z-in-zip', 'rar5-in-7z', '7z-in-rar5', 'appledouble-rar5', 'specialized-rar5')]
    if any((output / name).exists() for name in destinations):
        raise RuntimeError('Refusing to overwrite a T-043 fixture')
    payload = b'facet normal 0 0 1\nvertex 1 2 3\n' * 4
    def zip_bytes(records):
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, 'w', compression=zipfile.ZIP_DEFLATED) as archive:
            for name, data in records.items():
                info = zipfile.ZipInfo(name, (2020, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                archive.writestr(info, data)
        return buf.getvalue()
    with scratch.Workspace(root / '.cache/t043-fixture-source') as work:
        def encode(kind, records, name):
            folder = work.path / name
            folder.mkdir()
            for key, data in records.items():
                path = folder / key
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(data)
            target = work.path / (name + ('.rar' if kind == 'rar5' else '.7z'))
            command = [args.rar, 'a', '-ma5', '-m3', '-ep1', '-r', '-idq', str(target), '*'] if kind == 'rar5' else [args.seven, 'a', '-t7z', '-mx5', '-r', str(target), '*']
            result = subprocess.run(command, cwd=folder, capture_output=True)
            if result.returncode:
                raise RuntimeError(f'Encoder failed: {result.returncode}: {result.stdout!r} {result.stderr!r}')
            return target.read_bytes()
        inner = {'zip': zip_bytes({'model.stl': payload})}
        for kind in ('rar5', '7z'):
            inner[kind] = encode(kind, {'model.stl': payload}, 'inner-' + kind)
        cases = []
        for parent, child in (('rar5', 'zip'), ('7z', 'zip'), ('zip', 'rar5'), ('zip', '7z'), ('7z', 'rar5'), ('rar5', '7z')):
            name = 't043-' + child + '-in-' + parent
            records = {'inner.' + ('rar' if child == 'rar5' else child): inner[child], 'plain.txt': b'plain bytes'}
            data = zip_bytes(records) if parent == 'zip' else encode(parent, records, name)
            folder = output / name
            folder.mkdir()
            path = folder / ('set.' + ('rar' if parent == 'rar5' else parent))
            path.write_bytes(data)
            cases.append({'name': name, 'volumes': [path.relative_to(output).as_posix()],
                'payloads': {'model.stl': payload.hex(), 'plain.txt': b'plain bytes'.hex()},
                'inner': child, 'container': parent})
        records = {'._model.3mf': bytes.fromhex('00051607') + bytes(36), 'model.stl': payload}
        specialized = zip_bytes({'3D/3dmodel.model': b'<model/>', '[Content_Types].xml': b'<Types/>'})
        for name, content in (('t043-appledouble-rar5', records), ('t043-specialized-rar5', {'model.3mf': specialized, 'model.stl': payload})):
            data = encode('rar5', content, name)
            folder = output / name
            folder.mkdir()
            path = folder / 'set.rar'
            path.write_bytes(data)
            cases.append({'name': name, 'volumes': [path.relative_to(output).as_posix()],
                'payloads': {key: value.hex() for key, value in content.items()}, 'container': 'rar5'})
        (output / 'cases-t043.json').write_text(json.dumps({'cases': cases}, ensure_ascii=False, indent=2) + '\n', encoding='utf8', newline='\n')
        existing = (output / 'SHA256SUMS').read_text('utf8')
        new = [output / 'cases-t043.json'] + [output / item['volumes'][0] for item in cases]
        (output / 'SHA256SUMS').write_text(existing + ''.join(hashlib.sha256(p.read_bytes()).hexdigest() + '  ' + p.relative_to(output).as_posix() + '\n' for p in sorted(new)), encoding='utf8', newline='\n')
        work.succeed()
    print(f'T-043: {len(cases)} new archive fixtures; existing corpus unchanged')
    t043_volume_probe(args)
    t043_ratio(args)
    t043_special(args)
    t043_parameters(args)


def t043_volume_probe(args):
    root = args.root.resolve()
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(root / 'tests/support'))
    import scratch
    import os
    output = root / 'tests/fixtures/archives'
    destination = output / 't043-first-volume-in-rar5'
    if destination.exists():
        raise RuntimeError('Refusing to overwrite a volume fixture')
    with scratch.Workspace(root / '.cache/t043-fixture-source') as work:
        pad = work.path / 'a-pad.bin'
        pad.write_bytes(random.Random(43).randbytes(20000))
        os.utime(pad, (1577836800, 1577836800))
        def build(folder, names):
            directory = work.path / folder
            directory.mkdir()
            result = subprocess.run([args.rar, 'a', '-ma5', '-m0', '-v8k', '-ep1', '-idq',
                str(directory / 'set.rar'), *names], cwd=work.path, capture_output=True)
            if result.returncode:
                raise RuntimeError(f'Volume encoder failed: {result.returncode}: {result.stdout!r}')
            return sorted(directory.glob('*.rar'))
        first = build('first', ['a-pad.bin'])[0].read_bytes()
        (work.path / 'inner.rar').write_bytes(first)
        parts = build('second', ['a-pad.bin', 'inner.rar'])
        if parts[0].read_bytes() != first:
            raise RuntimeError('The inner file must equal this set first volume byte for byte')
        destination.mkdir()
        for path in parts:
            (destination / path.name).write_bytes(path.read_bytes())
        index = output / 'cases-t043.json'
        data = json.loads(index.read_text('utf8'))
        data['cases'].append({'name': destination.name, 'container': 'rar5',
            'volumes': [(destination / p.name).relative_to(output).as_posix() for p in parts],
            'payloads': {'a-pad.bin': pad.read_bytes().hex(), 'inner.rar': first.hex()}})
        index.write_text(json.dumps(data, ensure_ascii=False, indent=2) + '\n', encoding='utf8', newline='\n')
        checksum = output / 'SHA256SUMS'
        lines = checksum.read_text('utf8').splitlines(keepends=True)
        lines = [line for line in lines if not line.rstrip().endswith('  cases-t043.json')]
        new = [index, *sorted(destination.iterdir())]
        checksum.write_text(''.join(lines) + ''.join(hashlib.sha256(p.read_bytes()).hexdigest() + '  ' + p.relative_to(output).as_posix() + '\n' for p in new), encoding='utf8', newline='\n')
        work.succeed()
    print('T-043: first-volume copy is exact; nested volume sets remain unsupported')


def t043_ratio(args):
    root = args.root.resolve()
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(root / 'tests/support'))
    import scratch
    output = root / 'tests/fixtures/archives'
    destination = output / 't043-ratio-rar5'
    if destination.exists():
        raise RuntimeError('Refusing to overwrite the ratio fixture')
    with scratch.Workspace(root / '.cache/t043-fixture-source') as work:
        data = b'x' * (2 * 1024 * 1024)
        (work.path / 'large.bin').write_bytes(data)
        target = work.path / 'set.rar'
        result = subprocess.run([args.rar, 'a', '-ma5', '-m5', '-ep1', '-idq', str(target), 'large.bin'], cwd=work.path, capture_output=True)
        if result.returncode:
            raise RuntimeError(f'Ratio fixture encoder failed: {result.returncode}')
        destination.mkdir()
        path = destination / 'set.rar'
        path.write_bytes(target.read_bytes())
        index = output / 'cases-t043.json'
        cases = json.loads(index.read_text('utf8'))
        cases['cases'].append({'name': destination.name, 'container': 'rar5', 'volumes': [path.relative_to(output).as_posix()],
            'files': {'large.bin': {'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()}}})
        index.write_text(json.dumps(cases, ensure_ascii=False, indent=2) + '\n', encoding='utf8', newline='\n')
        checksums = output / 'SHA256SUMS'
        lines = [line for line in checksums.read_text('utf8').splitlines(keepends=True) if not line.rstrip().endswith('  cases-t043.json')]
        checksums.write_text(''.join(lines) + ''.join(hashlib.sha256(p.read_bytes()).hexdigest() + '  ' + p.relative_to(output).as_posix() + '\n' for p in (index, path)), encoding='utf8', newline='\n')
        work.succeed()
    print('T-043: ratio fixture has 2 MiB of known output, beyond the existing warm-up threshold')


def t043_special(args):
    """7z files-only header: empty FIFO, no packed stream or OS FIFO creation."""
    import struct
    import zlib
    output = args.root.resolve() / 'tests/fixtures/archives'
    destination = output / 't043-special-fifo'
    if destination.exists():
        raise RuntimeError('Refusing to overwrite the FIFO fixture')
    name = 'pipe'.encode('utf-16le') + b'\0\0'
    attributes = struct.pack('<I', (0o010600 << 16) | 0x8000)
    # Header, FilesInfo(1), EmptyStream, EmptyFile, Name, WinAttributes, End, End.
    header = b'\x01\x05\x01\x0e\x01\x80\x0f\x01\x80' + b'\x11' + bytes([len(name) + 1]) + b'\0' + name + b'\x15\x06\x01\0' + attributes + b'\0\0'
    start = struct.pack('<QQI', 0, len(header), zlib.crc32(header))
    data = b'7z\xbc\xaf\x27\x1c\0\4' + struct.pack('<I', zlib.crc32(start)) + start + header
    destination.mkdir()
    path = destination / 'set.7z'
    path.write_bytes(data)
    index = output / 'cases-t043.json'
    cases = json.loads(index.read_text('utf8'))
    cases['cases'].append({'name': destination.name, 'container': '7z', 'volumes': [path.relative_to(output).as_posix()],
        'special': {'path': 'pipe', 'posix_mode': '010600', 'size': 0}})
    index.write_text(json.dumps(cases, ensure_ascii=False, indent=2) + '\n', encoding='utf8', newline='\n')
    checksums = output / 'SHA256SUMS'
    lines = [line for line in checksums.read_text('utf8').splitlines(keepends=True) if not line.rstrip().endswith('  cases-t043.json')]
    checksums.write_text(''.join(lines) + ''.join(hashlib.sha256(p.read_bytes()).hexdigest() + '  ' + p.relative_to(output).as_posix() + '\n' for p in (index, path)), encoding='utf8', newline='\n')
    print('T-043: deterministic 64-byte FIFO archive, no special filesystem node created')


def t043_parameters(args):
    root = args.root.resolve()
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(root / 'tests/support'))
    import scratch
    output = root / 'tests/fixtures/archives'
    destinations = [output / f't043-parameters-{count}' for count in (10, 10000)]
    if any(path.exists() for path in destinations):
        raise RuntimeError('Refusing to overwrite the parameter fixtures')
    index = output / 'cases-t043.json'
    cases = json.loads(index.read_text('utf8'))
    added = []
    with scratch.Workspace(root / '.cache/t043-fixture-source') as work:
        for count, destination in zip((10, 10000), destinations):
            source = work.path / str(count)
            source.mkdir()
            for number in range(count):
                (source / f'f{number:05d}.bin').write_bytes(b'x')
            target = work.path / f'{count}.7z'
            command = [args.seven, 'a', '-t7z', '-mx0', '-mhc=off', '-mtm=off', '-mtc=off', '-mta=off', str(target), '*']
            result = subprocess.run(command, cwd=source, capture_output=True)
            if result.returncode:
                raise RuntimeError(f'Parameter fixture encoder failed: {result.returncode}')
            destination.mkdir()
            path = destination / 'set.7z'
            path.write_bytes(target.read_bytes())
            added.append(path)
            cases['cases'].append({'name': destination.name, 'container': '7z',
                'volumes': [path.relative_to(output).as_posix()], 'file_count': count,
                'each_file': {'size': 1, 'sha256': hashlib.sha256(b'x').hexdigest()}})
        index.write_text(json.dumps(cases, ensure_ascii=False, indent=2) + '\n', encoding='utf8', newline='\n')
        checksums = output / 'SHA256SUMS'
        lines = [line for line in checksums.read_text('utf8').splitlines(keepends=True) if not line.rstrip().endswith('  cases-t043.json')]
        checksums.write_text(''.join(lines) + ''.join(hashlib.sha256(p.read_bytes()).hexdigest() + '  ' + p.relative_to(output).as_posix() + '\n' for p in (index, *added)), encoding='utf8', newline='\n')
        work.succeed()
    print('T-043: stored 7z parameters fixtures contain 10 and 10000 known one-byte files')


def t044(args):
    root = args.root.resolve()
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(root / 'tests/support'))
    import scratch
    output = root / 'tests/fixtures/archives'
    names = ['t044-copy-set', 't044-copy-duplicates', 't044-copy-mixed',
             't044-copy-gap', 't044-copy-two-sets', 't044-copy-zip']
    if any((output / name).exists() for name in names) or (output / 'cases-t044.json').exists():
        raise RuntimeError('Refusing to overwrite the T-044 fixtures')
    rng = random.Random(44)
    a, b = rng.randbytes(18000), rng.randbytes(10000)
    small_a, small_b = b'whole archive A' * 8, b'whole archive B' * 12
    cases, written = [], []
    with scratch.Workspace(root / '.cache/t044-fixture-source') as work:
        def rar(folder, payload, filename, split=False):
            source = work.path / folder
            source.mkdir()
            (source / filename).write_bytes(payload)
            target = source / 'set.rar'
            command = [args.rar, 'a', '-ma5', '-m0', '-ep1', '-idq']
            if split:
                command.append('-v8k')
            result = subprocess.run([*command, str(target), filename], cwd=source, capture_output=True)
            if result.returncode:
                raise RuntimeError(f'Copy-suffix encoder failed: {result.returncode}: {result.stdout!r}')
            return sorted(source.glob('*.rar'))
        three = rar('three', a, 'a.bin', True)
        two = rar('two', b, 'b.bin', True)
        first = rar('whole-a', small_a, 'whole-a.bin')[0]
        second = rar('whole-b', small_b, 'whole-b.bin')[0]
        if len(three) != 3 or len(two) != 2:
            raise RuntimeError('Expected three and two volumes from known fixture bytes')
        def emit(name, originals, payloads, suffixes=None):
            destination = output / name
            destination.mkdir()
            paths = []
            for index, original in enumerate(originals):
                number = suffixes[index] if suffixes else index + 1
                leaf = 'X.rar' if index == 0 else f'X ({number}).rar'
                path = destination / leaf
                path.write_bytes(original.read_bytes())
                paths.append(path.relative_to(output).as_posix())
                written.append(path)
            cases.append({'name': name, 'container': 'rar5', 'volumes': paths,
                          'files': {key: {'size': len(value), 'sha256': hashlib.sha256(value).hexdigest()}
                                    for key, value in payloads.items()}})
        emit(names[0], three, {'a.bin': a})
        emit(names[1], [first, second], {'whole-a.bin': small_a, 'whole-b.bin': small_b})
        emit(names[2], [first, *two], {'whole-a.bin': small_a, 'b.bin': b})
        emit(names[3], [three[0], three[2]], {}, [1, 3])
        emit(names[4], [*three, *two], {'a.bin': a, 'b.bin': b})
        destination = output / names[5]
        destination.mkdir()
        paths = []
        for leaf in ['X.zip', 'X (2).zip']:
            path = destination / leaf
            info = zipfile.ZipInfo('same.bin', (2020, 1, 1, 0, 0, 0))
            with zipfile.ZipFile(path, 'w', compression=zipfile.ZIP_STORED) as archive:
                archive.writestr(info, b'zip duplicate')
            paths.append(path.relative_to(output).as_posix())
            written.append(path)
        cases.append({'name': names[5], 'container': 'zip', 'volumes': paths,
                      'files': {'same.bin': {'size': 13, 'sha256': hashlib.sha256(b'zip duplicate').hexdigest()}}})
        index = output / 'cases-t044.json'
        index.write_text(json.dumps({'format': 'am-archive-fixtures', 'version': 1, 'cases': cases},
                                   ensure_ascii=False, indent=2) + '\n', encoding='utf8', newline='\n')
        written.append(index)
        checksums = output / 'SHA256SUMS'
        with checksums.open('a', encoding='utf8', newline='\n') as stream:
            for path in written:
                stream.write(hashlib.sha256(path.read_bytes()).hexdigest() + '  ' + path.relative_to(output).as_posix() + '\n')
        work.succeed()
    print('T-044: six copy-suffix fixtures; expected bytes and hashes come from generator inputs')


if __name__ == '__main__':
    main()
