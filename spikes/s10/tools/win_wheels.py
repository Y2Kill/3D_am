"""Preserve the exact Python wheel payloads from pip's HTTP cache for S10."""
import argparse
import hashlib
from io import BytesIO
from pathlib import Path
import re
import sys
import zipfile
from pip._vendor import msgpack

sys.dont_write_bytecode = True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run', default='w2')
    args = parser.parse_args()
    if not re.fullmatch(r'[a-zA-Z0-9_-]+', args.run):
        raise ValueError('Invalid run name')
    cache = Path(__file__).resolve().parents[3] / '.cache/s10' / args.run
    output = cache / 'python-wheels'
    output.mkdir(exist_ok=True)
    recovered = 0
    for path in (cache / 'pip-cache').rglob('*'):
        if not path.is_file():
            continue
        data = path.read_bytes()
        if path.suffix == '.body':
            body = data
        elif data.startswith(b'cc=') and b',' in data[:10]:
            record = msgpack.unpackb(data.split(b',', 1)[1], raw=False)
            body = record.get('response', {}).get('body', b'')
        else:
            continue
        if not isinstance(body, bytes) or not zipfile.is_zipfile(BytesIO(body)):
            continue
        with zipfile.ZipFile(BytesIO(body)) as archive:
            if not any(n.endswith('.dist-info/METADATA') for n in archive.namelist()):
                continue
        # Evidence filenames deliberately use content hashes, not inferred wheel tags.
        (output / (hashlib.sha256(body).hexdigest() + '.whl')).write_bytes(body)
        recovered += 1
    if not recovered:
        raise ValueError('No original wheel payloads found')
    print('Python wheel cache payloads preserved:', recovered)


if __name__ == '__main__':
    main()
