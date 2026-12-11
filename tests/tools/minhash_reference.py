"""Independent T-049 MinHash v1 oracle; standard library only."""
import argparse
import hashlib
import struct
from pathlib import Path

MASK = (1 << 64) - 1

def mix(z):
    z = (z + 0x9E3779B97F4A7C15) & MASK
    z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK
    return z ^ (z >> 31)

def digest(n):
    return f'{n:016x}' + '0' * 48

def reference(numbers):
    raw = sorted({bytes.fromhex(digest(n)) for n in numbers})
    sig = [min(mix(int.from_bytes(h[:8], 'big') ^ mix(i)) >> 32 for h in raw) for i in range(128)]
    buckets = []
    for b in range(32):
        k = mix(b)
        for v in sig[4*b:4*b+4]:
            k = mix(k ^ v)
        buckets.append(k if k < (1 << 63) else k - (1 << 64))
    return struct.pack('<128I', *sig).hex(), buckets, hashlib.sha256(b''.join(raw)).hexdigest()

def header():
    rows = [reference([1, 2, 3]), reference([2, 4])]
    lines = ['// Generated independently by tests/tools/minhash_reference.py.', '#pragma once', '#include <array>', '#include <cstdint>', '#include <string_view>', 'namespace match_reference {']
    for i, (signature, buckets, sha) in enumerate(rows):
        lines.append(f'inline constexpr std::string_view signature_{i} =')
        lines.extend('  "' + signature[p:p+64] + '"' for p in range(0, len(signature), 64))
        lines[-1] += ';'
        lines.append(f'inline constexpr std::string_view set_sha_{i} = "{sha}";')
        lines.append(f'inline constexpr std::array<std::int64_t, 32> buckets_{i}' + '{')
        lines.extend('  ' + str(v) + ('LL,' if v != -(1 << 63) else 'LL,') for v in buckets)
        lines.append('};')
    lines.append('}  // namespace match_reference')
    return '\n'.join(lines) + '\n'

if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--check-header', type=Path)
    args = parser.parse_args()
    value = header()
    if args.check_header:
        assert args.check_header.read_text(encoding='utf8') == value, 'MinHash reference header differs'
        print('PASS: two independent MinHash signatures, set hashes and 64 band keys')
    else:
        print(value, end='')
