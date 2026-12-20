"""Deterministic mesh and four equivalent source layouts for T-090."""
import concurrent.futures
import json
import lzma
from pathlib import Path
import shutil
import struct
import sys
import zipfile
import zlib

import numpy as np
from PIL import Image

sys.dont_write_bytecode = True
from measure_archive_host import number

WORK = Path(__file__).resolve().parents[2] / '.cache/t090'
MIB = 1 << 20


def mesh(path, count, rng):
    # Two triangles per cell. Share vertices across rows, including block seams.
    width = 512
    x = np.arange(width + 1, dtype='f4')[None, :]
    triangle = np.dtype([('n', '<f4', 3), ('p', '<f4', (3, 3)), ('attr', '<u2')])
    previous = None
    with path.open('xb') as out:
        out.write(b'T090'.ljust(80) + struct.pack('<I', count))
        row = 0
        while count:
            y = np.arange(row, row + 65, dtype='f4')[:, None]
            grid = np.empty((65, width+1, 3), 'f4')
            grid[..., 0], grid[..., 1] = x, y
            grid[..., 2] = 3 * np.sin(x / 33) * np.cos(y / 48)
            grid += (rng.random(grid.shape, dtype='f4') - .5) * .015
            if previous is not None:
                grid[0] = previous
            previous = grid[-1].copy()
            data = np.zeros((64, width, 2), dtype=triangle)
            a, b, c, d = grid[:-1, :-1], grid[:-1, 1:], grid[1:, :-1], grid[1:, 1:]
            data['p'][:, :, 0] = np.stack((a, b, d), axis=2)
            data['p'][:, :, 1] = np.stack((a, d, c), axis=2)
            u, v, w = np.moveaxis(data['p'], -2, 0)
            normal = np.cross(v - u, w - u)
            data['n'] = normal / np.linalg.norm(normal, axis=-1, keepdims=True)
            out.write(data.reshape(-1)[:count].tobytes())
            count -= min(count, data.size)
            row += 64


def seven(path, files):
    # T-065 archive(), one solid LZMA2 folder. Patch the start header after streaming.
    names, sizes, crcs = [], [], []
    encoder = lzma.LZMACompressor(format=lzma.FORMAT_RAW,
                                  filters=[dict(id=lzma.FILTER_LZMA2, preset=0, dict_size=MIB)])
    with path.open('xb') as out:
        out.write(bytes(32))
        for f in files:
            names.append(f.name)
            sizes.append(f.stat().st_size)
            crc = 0
            with f.open('rb') as src:
                while chunk := src.read(MIB):
                    crc = zlib.crc32(chunk, crc)
                    out.write(encoder.compress(chunk))
            crcs.append(crc)
        out.write(encoder.flush())
        packed = out.tell() - 32
        pack = b'\x06\x00\x01\x09' + number(packed) + b'\x00'
        unpack = b'\x07\x0b\x01\x00\x01\x21\x21\x01\x10\x0c' + number(sum(sizes)) + b'\x00'
        streams = b'\x08\x0d' + number(len(files)) + b'\x09' + b''.join(map(number, sizes[:-1]))
        streams += b'\x0a\x01' + b''.join(struct.pack('<I', crc) for crc in crcs) + b'\x00'
        paths = b'\x00' + ''.join(name + '\0' for name in names).encode('utf-16le')
        header = (b'\x01\x04' + pack + unpack + streams + b'\x00\x05' + number(len(files))
                  + b'\x11' + number(len(paths)) + paths + b'\x00\x00')
        out.write(header)
        start = struct.pack('<QQI', packed, len(header), zlib.crc32(header))
        out.seek(0)
        out.write(b'7z\xbc\xaf\x27\x1c\x00\x04' + struct.pack('<I', zlib.crc32(start)) + start)
    volume = (packed + 32 + len(header) + 2) // 3
    with path.open('rb') as src:
        for i in range(1, 4):
            with Path(f'{path}.{i:03}').open('xb') as dst:
                for offset in range(0, volume, MIB):
                    dst.write(src.read(min(volume - offset, MIB)))


def generate(size, name):
    base = WORK / 'inputs' / str(size)
    folder = base / name
    rng = np.random.default_rng(90 + ord(name))
    folder.mkdir(parents=True, exist_ok=True)
    if any(folder.iterdir()):
        raise FileExistsError(folder)
    image = Image.fromarray(rng.integers(0, 256, (256, 256, 3), dtype='uint8'))
    image.save(folder / 'view.jpg', quality=90)
    image.save(folder / 'view.png')
    left = size * MIB - sum(p.stat().st_size for p in folder.iterdir()) - 8 * 84
    triangles, tail = divmod(left - 8192, 400)
    for i in range(16):
        (folder / f'note{i:02}.txt').write_bytes(b'print layer\n' * 42 + b' ' * (8 + (tail if not i else 0)))
    for i in range(8):
        mesh(folder / f'model{i}.stl', triangles, rng)
    files = sorted(folder.iterdir())
    assert sum(f.stat().st_size for f in files) == size * MIB
    with zipfile.ZipFile(folder.with_suffix('.zip'), 'x', zipfile.ZIP_DEFLATED, compresslevel=6) as archive:
        for f in files:
            archive.write(f, f.name)
        stl = [e for e in archive.infolist() if e.filename.endswith('.stl')]
        ratio = sum(e.compress_size for e in stl) / sum(e.file_size for e in stl)
    print(size, name, 'Deflate', ratio, flush=True)
    seven(folder.with_suffix('.7z'), files)
    (base / (name + '.json')).write_text(json.dumps(dict(triangles=triangles, ratio=ratio)))
    print(size, name, 'done', flush=True)


if __name__ == '__main__':
    WORK.mkdir(exist_ok=True)
    # Scratch-space hypothesis for inputs, two concurrent jobs and the reference writer.
    if shutil.disk_usage(WORK).free < 60 * 2**30:
        raise RuntimeError('Insufficient scratch space for the full matrix')
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        tasks = [pool.submit(generate, int(s), n) for s in sys.argv[1:] for n in 'AB']
        for task in tasks:
            task.result()
