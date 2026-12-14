"""S10 B: independently compare saved Qt archives with official SHA-256 sidecars."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

import requests

sys.dont_write_bytecode = True
PROJECT = Path(__file__).resolve().parents[3]


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest() if hasattr(hashlib, 'file_digest') else slow_digest(stream)


def slow_digest(stream):
    result = hashlib.sha256()
    for block in iter(lambda: stream.read(1024 * 1024), b''):
        result.update(block)
    return result.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run', default='w2')
    parser.add_argument('--timeout', type=float, default=30, help='Network timeout hypothesis, seconds.')
    args = parser.parse_args()
    if not re.fullmatch(r'[a-zA-Z0-9_-]+', args.run):
        raise ValueError('Invalid run name')
    cache = PROJECT / '.cache/s10' / args.run
    log = '\n'.join(p.read_text('utf8') for p in [cache / 'aqtinstall.log', cache / 'b.aqt-base.log'] if p.exists())
    urls = sorted(set(re.findall(r'https://download\.qt\.io/\S+\.7z\.sha256', log)))
    checks = []
    for path in sorted((cache / 'aqt-archives').glob('*.7z')):
        url = next(u for u in urls if u.endswith(path.name + '.sha256'))
        response = requests.get(url, timeout=args.timeout)
        response.raise_for_status()
        expected = response.text.split()[0].lower()
        actual = digest(path)
        if not re.fullmatch(r'[0-9a-f]{64}', expected) or actual != expected:
            raise ValueError('Official SHA-256 mismatch: ' + path.name)
        checks.append({'path': path.relative_to(PROJECT).as_posix(), 'bytes': path.stat().st_size,
                       'sha256': actual, 'official_checksum_url': url, 'verified': True})
        (cache / 'aqt-archives' / (path.name + '.sha256')).write_text(expected + '\n', encoding='ascii')
    if len(checks) < 2:
        raise ValueError('Expected at least the qtbase and qttools archives')
    notices = cache / 'qt-b-notices'
    notices.mkdir(exist_ok=True)
    licenses = []
    for name in ['LGPL-3.0-only', 'GPL-3.0-only', 'Qt-GPL-exception-1.0']:
        url = f'https://raw.githubusercontent.com/qt/qtbase/v6.10.2/LICENSES/{name}.txt'
        response = requests.get(url, timeout=args.timeout)
        response.raise_for_status()
        path = notices / (name + '.txt')
        path.write_bytes(response.content)
        licenses.append({'path': path.relative_to(PROJECT).as_posix(), 'url': url, 'sha256': digest(path)})
    (cache / 'b.sources.json').write_text(json.dumps({'qt_version': '6.10.2', 'aqtinstall': '3.3.0',
        'hash_algorithm': 'sha256', 'hash_checks_disabled': False, 'archives': checks, 'license_texts': licenses},
        indent=2) + '\n', encoding='utf8')
    print('Official SHA-256 comparisons passed:', len(checks))
    print('Qt 6.10.2 license texts saved:', len(licenses))


if __name__ == '__main__':
    main()
