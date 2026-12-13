"""Independent pHash/dHash v1 oracle. Pillow is used only to decode fixtures."""
import math


def reference(rgba, width, height):
    gray = []
    for i in range(0, len(rgba), 4):
        r, g, b, a = rgba[i:i+4]
        channels = [(c*a + 255*(255-a))/255 for c in (r, g, b)]
        gray.append(sum(c*w for c, w in zip(channels, (.299, .587, .114))))

    def box(tw, th):
        out = []
        for y in range(th):
            y0, y1 = y*height/th, (y+1)*height/th
            for x in range(tw):
                x0, x1 = x*width/tw, (x+1)*width/tw
                total = 0
                for sy in range(math.floor(y0), min(height, math.ceil(y1))):
                    for sx in range(math.floor(x0), min(width, math.ceil(x1))):
                        total += gray[sy*width+sx] * (min(x1, sx+1)-max(x0, sx)) * (min(y1, sy+1)-max(y0, sy))
                out.append(total/((x1-x0)*(y1-y0)))
        return out

    small = box(32, 32)
    # Direct two-dimensional expression, independent of the separable C++ DCT.
    coefficients = []
    for row in range(8):
        for col in range(8):
            value = sum(small[y*32+x] * math.cos(math.pi*(2*x+1)*col/64)
                        * math.cos(math.pi*(2*y+1)*row/64) for y in range(32) for x in range(32))
            value *= math.sqrt(1/32 if row == 0 else 2/32) * math.sqrt(1/32 if col == 0 else 2/32)
            coefficients.append(value)
    ordered = sorted(coefficients)
    median = (ordered[31]+ordered[32])/2
    phash = sum((c > median) << (63-i) for i, c in enumerate(coefficients))
    difference = box(9, 8)
    dhash = sum((difference[y*9+x+1] > difference[y*9+x]) << (63-y*8-x) for y in range(8) for x in range(8))
    return phash, dhash, min(abs(c-median) for c in coefficients)


def decode(path):
    from PIL import Image
    with Image.open(path) as image:
        image.seek(0)
        rgba = image.convert('RGBA')
        return reference(rgba.tobytes(), *rgba.size)


if __name__ == '__main__':
    import json
    from pathlib import Path
    root = Path(__file__).resolve().parents[1]/'fixtures/images'
    expected = json.loads((root/'reference.json').read_text('utf8'))['reference']
    header = (root/'reference.hpp').read_text('utf8')
    for number, value in enumerate(expected):
        phash, dhash, margin = reference((root/f'reference-{number}.rgba').read_bytes(), 128, 96)
        assert f'{phash:016x}' == value['phash'] and f'{dhash:016x}' == value['dhash']
        assert value['phash'] in header and value['dhash'] in header
        assert margin > 1e-8
    print('Independent image reference: 3 fixtures, median margins and 64-bit hashes: PASS')
