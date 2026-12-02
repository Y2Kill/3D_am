"""Check the actual archive-host handshake against the built adjacent engine."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--engine', type=Path, required=True)
    args = parser.parse_args()
    result = subprocess.run([str(args.am.resolve()), '--version', '--json'],
                            capture_output=True, check=True, encoding='utf8', timeout=30)
    identity = json.loads(result.stdout)['archive_engine']
    with args.engine.open('rb') as source:
        digest = hashlib.file_digest(source, 'sha256').hexdigest()
    if (identity.get('protocol') != 1 or identity.get('engine') != '7-zip' or
            identity.get('engine_version') != '26.04' or identity.get('engine_sha256') != digest):
        raise RuntimeError(f'Unexpected archive engine: {identity}')
    print(json.dumps(identity, sort_keys=True))


if __name__ == '__main__':
    main()
