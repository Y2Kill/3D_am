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


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument('--rar', default=r'C:\Program Files\WinRAR\Rar.exe')
    parser.add_argument('--seven', default=r'C:\Program Files\7-Zip\7z.exe')
    args = parser.parse_args()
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


if __name__ == '__main__':
    main()
