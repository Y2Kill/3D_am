"""Generate the synthetic T-052 image corpus; never reads owner assets."""
import json
import random
import sys
import subprocess
import tempfile
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / '.cache/pylib'))
sys.path.insert(0, str(ROOT / 'tests/tools'))
from PIL import Image
from image_hash_reference import reference, decode


def main():
    root = ROOT / 'tests/fixtures/images'
    root.mkdir(parents=True, exist_ok=True)
    expected = []
    for number in range(3):
        rng = random.Random(52100+number)
        raw = bytearray()
        for y in range(96):
            for x in range(128):
                raw.extend(((x*3+y*2+rng.randrange(61)-30+number*81) % 256,
                            (x+y*4+rng.randrange(61)-30+number*33) % 256,
                            (x*2-y*3+rng.randrange(61)-30+number*109) % 256, 255))
        image = Image.frombytes('RGBA', (128, 96), bytes(raw))
        image.save(root/f'reference-{number}.png')
        (root/f'reference-{number}.rgba').write_bytes(raw)
        p, d, margin = reference(raw, 128, 96)
        assert margin > 1e-8, margin
        expected.append({'phash': f'{p:016x}', 'dhash': f'{d:016x}', 'median_margin': margin})
    with Image.open(root/'reference-0.png') as base:
        rgb = base.convert('RGB')
        for suffix in ('jpg', 'bmp', 'tga', 'webp'):
            rgb.save(root/f'base.{suffix}', **({'quality': 95} if suffix in ('jpg', 'webp') else {}))
        rgb.resize((64, 48), Image.Resampling.BOX).save(root/'half.jpg', quality=95)
        rgb.crop((6, 5, 122, 91)).resize(rgb.size).save(root/'crop.png')
        rgb.save(root/'unsupported.tiff')
        with Image.open(root/'reference-1.png') as other:
            rgb.save(root/'animated.gif', save_all=True, append_images=[other.convert('RGB')], duration=100, loop=0)
        with Image.open(root/'animated.gif') as gif:
            gif.seek(0)
            gif.convert('RGBA').save(root/'gif-first.png')
    (root/'unsupported.psd').write_bytes(b'8BPS'+bytes(64))
    (root/'truncated.png').write_bytes((root/'reference-0.png').read_bytes()[:20])
    (root/'corrupt.jpg').write_bytes(b'\xff\xd8\xff'+bytes(100))
    rows = ['#pragma once', '#include <array>', '#include <cstdint>',
            'inline constexpr std::array<std::array<std::uint64_t,2>,3> image_reference{{']
    rows += ['  {UINT64_C(0x'+e['phash']+'),UINT64_C(0x'+e['dhash']+')},' for e in expected]
    rows += ['}};', '']
    (root/'reference.hpp').write_text('\n'.join(rows), encoding='utf8')
    measurements = {'reference': expected, 'distances': {}}
    phash = int(expected[0]['phash'], 16)
    for name in ('base.jpg', 'half.jpg', 'crop.png', 'reference-1.png', 'reference-2.png'):
        p, _, _ = decode(root/name)
        measurements['distances'][name] = (p ^ phash).bit_count()
    (root/'reference.json').write_text(json.dumps(measurements, indent=2)+'\n', encoding='utf8')
    if '--archives' in sys.argv:
        with tempfile.TemporaryDirectory(prefix='T-052-images-', dir=ROOT/'.cache') as work:
            work=Path(work)
            for name in ('picture-a.dat','picture-b.dat'):
                (work/name).write_bytes((root/'half.jpg').read_bytes())
            for name in ('host-images.7z','host-images.rar'):
                (root/name).unlink(missing_ok=True)
            commands=[['C:/Program Files/7-Zip/7z.exe','a','-t7z','-mx5','-ms=on',str(root/'host-images.7z'),'picture-a.dat','picture-b.dat'],
                      ['C:/Program Files/WinRAR/Rar.exe','a','-ma5','-m0','-idq',str(root/'host-images.rar'),'picture-a.dat','picture-b.dat']]
            for command in commands:
                subprocess.run(command,cwd=work,check=True,capture_output=True)
    print(json.dumps(measurements))


if __name__ == '__main__':
    main()
