"""Generate a ZIP quine: a ZIP whose single entry is byte-identical to the ZIP.

Used as the nested-archive cycle fixture (T-032, cycle detection by SHA-256 of
an ancestor). Construction follows Russ Cox, "Zip Files All The Way Down"
(2010): a DEFLATE program of 14 opcodes of one size UNIT (chosen by
choose_unit; 10 bytes for this name):

    Lit n   empty fixed-Huffman blocks, then a stored block header, LEN, NLEN;
            followed by n literal bytes
    Rep n   fixed-Huffman block copying the last n bytes in 1-3 pieces, padded
            with empty fixed-Huffman blocks (10 bits each) to exactly 8*UNIT bits

The CRC-32 of the entry is part of the entry itself; CRC is affine over GF(2),
so the fixed point is found by solving a 32x32 linear system.

Deterministic output. Usage: python -X utf8 -I make_zip_quine.py <out.zip>
       python -X utf8 -I make_zip_quine.py --check <fixture.zip>
"""
import itertools
import struct
import sys
import zlib

NAME = b"r.zip"

# DEFLATE fixed Huffman tables (RFC 1951, 3.2.5-3.2.6).
LEN_BASE = [3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258]
LEN_EXTRA = [0] * 8 + [1] * 4 + [2] * 4 + [3] * 4 + [4] * 4 + [5] * 4 + [0]
DIST_BASE = [1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
             4097, 6145, 8193, 12289, 16385, 24577]
DIST_EXTRA = [0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13]


class Bits:
    def __init__(self):
        self.bits = []

    def lsb(self, value, n):  # extra bits and header fields: LSB first
        self.bits += [(value >> i) & 1 for i in range(n)]

    def huff(self, code, n):  # Huffman codes: MSB first
        self.bits += [(code >> (n - 1 - i)) & 1 for i in range(n)]

    def bytes(self):
        assert len(self.bits) % 8 == 0, len(self.bits)
        return bytes(sum(b << i for i, b in enumerate(self.bits[k:k + 8])) for k in range(0, len(self.bits), 8))


def length_symbol(n):
    i = max(k for k, b in enumerate(LEN_BASE) if b <= n)
    if n == 258:
        i = 28
    assert n - LEN_BASE[i] < (1 << LEN_EXTRA[i])
    return 257 + i, LEN_EXTRA[i], n - LEN_BASE[i]


def dist_symbol(d):
    i = max(k for k, b in enumerate(DIST_BASE) if b <= d)
    return i, DIST_EXTRA[i], d - DIST_BASE[i]


def copy_bits(length, dist):
    sym, _, _ = length_symbol(length)
    code_len = 7 if sym <= 279 else 8
    return code_len + length_symbol(length)[1] + 5 + dist_symbol(dist)[1]


def emit_copy(b, length, dist):
    sym, eb, ev = length_symbol(length)
    if sym <= 279:
        b.huff(sym - 256, 7)
    else:
        b.huff(0xC0 + sym - 280, 8)
    b.lsb(ev, eb)
    dsym, deb, dev = dist_symbol(dist)
    b.huff(dsym, 5)
    b.lsb(dev, deb)


def empty_fixed(b, final=False):
    # An empty fixed-Huffman block (10 bits) produces no output; it is padding.
    b.lsb(1 if final else 0, 1)
    b.lsb(1, 2)
    b.huff(0, 7)


def plan_rep(n, unit):
    # Copy the last n bytes in k pieces (each from n bytes back) inside one
    # fixed block, then m empty fixed blocks, filling exactly 8*unit bits.
    def splits():
        if 3 <= n <= 258:
            yield (n,)
        for a in range(3, min(n - 2, 259)):
            if 3 <= n - a <= 258:
                yield (a, n - a)
        for a, b in itertools.product(range(3, min(n, 259)), repeat=2):
            if 3 <= n - a - b <= 258:
                yield (a, b, n - a - b)

    for parts in splits():
        used = 3 + sum(copy_bits(x, n) for x in parts) + 7
        rest = 8 * unit - used
        if rest >= 0 and rest % 10 == 0:
            return parts, rest // 10
    return None


def rep(n, unit, final=False):
    plan = plan_rep(n, unit)
    if plan is None:
        raise ValueError(f"no {unit}-byte encoding for Rep {n}")
    parts, empties = plan
    b = Bits()
    b.lsb(1 if final and not empties else 0, 1)
    b.lsb(1, 2)  # BTYPE 01: fixed Huffman
    for x in parts:
        emit_copy(b, x, n)
    b.huff(0, 7)  # end of block (256)
    for i in range(empties):
        empty_fixed(b, final and i == empties - 1)
    out = b.bytes()
    assert len(out) == unit
    return out


def lit_padding(unit):
    for e in range(0, 8):
        if (10 * e + 3 + 7) // 8 + 4 == unit:
            return e
    return None


def lit(n, unit):
    # e empty fixed blocks, then a stored block header padded to a byte, LEN, NLEN.
    b = Bits()
    for _ in range(lit_padding(unit)):
        empty_fixed(b)
    b.lsb(0, 3)
    b.lsb(0, (-len(b.bits)) % 8)
    return b.bytes() + struct.pack("<HH", n, n ^ 0xFFFF)


def choose_unit(p, s):
    for unit in range(5, 16):
        if lit_padding(unit) is None:
            continue
        if all(plan_rep(n, unit) for n in (p + unit, 4 * unit, s + unit)):
            return unit
    raise ValueError("no opcode size fits")


def build(crc):
    # Sizes are fixed by the structure; compute them from a placeholder pass.
    def headers(csize, usize, crc):
        local = struct.pack("<IHHHHHIIIHH", 0x04034B50, 20, 0, 8, 0, 0x21, crc, csize, usize, len(NAME), 0) + NAME
        central = struct.pack("<IHHHHHHIIIHHHHHII", 0x02014B50, 20, 20, 0, 8, 0, 0x21, crc, csize, usize,
                              len(NAME), 0, 0, 0, 0, 0, 0) + NAME
        end = struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, 1, 1, len(central), len(local) + csize, 0)
        return local, central + end

    p_len = 30 + len(NAME)
    s_len = 46 + len(NAME) + 22
    # 14 opcodes of UNIT bytes plus literal payloads P, S and 4+4+4+1+1 units.
    unit = choose_unit(p_len, s_len)
    csize = 14 * unit + p_len + unit + unit + unit + 4 * unit + 4 * unit + 4 * unit + s_len + unit
    usize = p_len + csize + s_len
    P, S = headers(csize, usize, crc)
    assert len(P) == p_len and len(S) == s_len
    p, s, u = len(P), len(S), unit
    L = lambda n: lit(n, u)  # noqa: E731
    R = lambda n, final=False: rep(n, u, final)  # noqa: E731
    ops = [
        (L(p + u), P + L(p + u)),
        (R(p + u), b""),
        (L(u), R(p + u)),
        (L(u), L(u)),
        (L(4 * u), R(p + u) + L(u) + L(u) + L(4 * u)),
        (R(4 * u), b""),
        (L(4 * u), R(4 * u) + L(4 * u) + R(4 * u) + L(4 * u)),
        (R(4 * u), b""),
        (L(4 * u), R(4 * u) + L(0) + L(0) + L(s + u)),
        (R(4 * u), b""),
        (L(0), b""),
        (L(0), b""),
        (L(s + u), R(s + u, final=True) + S),
        (R(s + u, final=True), b""),
    ]
    C = b"".join(op + data for op, data in ops)
    assert len(C) == csize, (len(C), csize)
    return P + C + S


def quine():
    f0 = zlib.crc32(build(0))
    cols = []
    for i in range(32):
        cols.append(zlib.crc32(build(1 << i)) ^ f0 ^ (1 << i))
    # Solve (M xor I) c = f0 over GF(2): column i of M xor I is cols[i].
    rows = [(sum(((cols[i] >> r) & 1) << i for i in range(32)), (f0 >> r) & 1) for r in range(32)]
    pivots = {}
    for r in rows:
        v, t = r
        for col in sorted(pivots, reverse=True):
            if (v >> col) & 1:
                pv, pt = pivots[col]
                v ^= pv
                t ^= pt
        if v:
            pivots[v.bit_length() - 1] = (v, t)
        elif t:
            raise ValueError("CRC system is inconsistent")
    c = 0
    for col in sorted(pivots):
        v, t = pivots[col]
        bit = t
        for k in range(col):
            if (v >> k) & 1:
                bit ^= (c >> k) & 1
        c |= bit << col
    data = build(c)
    assert zlib.crc32(data) == c
    return data


def main(argv):
    if len(argv) == 3 and argv[1] == "--check":
        with open(argv[2], "rb") as f:
            stored = f.read()
        data = quine()
        if stored != data:
            print("zip quine fixture differs from the generator output", file=sys.stderr)
            return 1
        print("OK: zip quine fixture matches,", len(data), "bytes")
        return 0
    data = quine()
    with open(argv[1], "wb") as f:
        f.write(data)
    print(len(data), "bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
