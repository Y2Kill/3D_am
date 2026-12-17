"""T-063. Run on each binary separately, then pass the first report with --compare."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import uuid
import zipfile
import zlib

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/support'))
sys.path.insert(0, str(ROOT / 'tests/performance'))
import scratch
from run_scale import measured


def wide_asset(path):
    class AssetEntry(zipfile.ZipInfo):
        # Asset 1.0 requires bit 11 even for an ASCII name, including manifest.json.
        def _encodeFilenameFlags(self):
            return self.filename.encode('utf8'), self.flag_bits | 0x800

    with zipfile.ZipFile(ROOT / 'tests/fixtures/golden/pos-newer-minor/asset.zip') as src:
        manifest = json.loads(src.read('manifest.json'))
    del manifest['future_key']
    manifest['format']['version']['minor'] = 0
    template = manifest['files'].pop()
    payloads = []
    for n in range(10000):
        payload = f'not an image {n}'.encode()
        name = f'generated/file-{n:05}.bin'
        manifest['files'].append(dict(template, id=f'00000000-0000-4000-8000-{n:012x}',
                                      storage_path=name, size_bytes=str(len(payload)),
                                      sha256=hashlib.sha256(payload).hexdigest()))
        payloads.append((name, payload))
    with zipfile.ZipFile(path, 'x') as dst:
        dst.writestr(AssetEntry('manifest.json'), json.dumps(manifest, separators=(',', ':')))
        for name, payload in payloads:
            dst.writestr(AssetEntry(name), payload)
    with zipfile.ZipFile(path) as archive:
        assert len(archive.infolist()) == 10001 and all(e.flag_bits & 0x800 for e in archive.infolist())


def stable_output(raw, build):
    if build:
        identifier = json.loads(raw)['job_id']
        assert uuid.UUID(identifier).version == 4
        assert raw.count(identifier.encode()) == 1
        raw = raw.replace(identifier.encode(), b'<job_id>')
    return raw


def solid_png(path, width, height):
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    header = struct.pack('>IIBBBBB', width, height, 8, 0, 0, 0, 0)
    compressor = zlib.compressobj()
    row = bytes([0]) + bytes([255]) * width
    payload = b''.join(compressor.compress(row) for _ in range(height)) + compressor.flush()
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header) + chunk(b'IDAT', payload) + chunk(b'IEND', b''))


@scratch.runner
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('case', choices=['empty', 'wide', 'hash', 'outputs'])
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--helper', type=Path)
    parser.add_argument('--library', type=Path, help='Offline am_gen_library volume (empty case only)')
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--compare', type=Path)
    parser.add_argument('--before', type=Path, help='Original CLI executable for outputs')
    args = parser.parse_args()
    work = scratch.own(args.work.resolve() / str(uuid.uuid4()))
    profile = work / 'profile'
    profile.mkdir(parents=True)
    for key in list(os.environ):
        if key.startswith('AM_LOG_'):
            os.environ.pop(key)
    for key in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        os.environ[key] = str(profile)
    os.environ['AM_TEST_SCRATCH_PARENT'] = str(work)
    am = args.am.resolve()
    library = work / 'library'
    rows = {}
    original_bytes = {}
    previous = json.loads(args.compare.read_bytes())['cases'] if args.compare else None

    def sample(label, command, build=False):
        metric, output = measured(command, work)
        stable = stable_output(output, build)
        digest = hashlib.sha256(stable).hexdigest()
        # The auxiliary decode probes include a random absolute scratch path.
        # Compare complete lookup output separately on fixed paths in outputs.
        if args.case == 'outputs' and original_bytes.setdefault(label, stable) != stable:
            raise ValueError(f'Output mismatch: {label}')
        if previous is not None and not label.startswith('decode-') and previous[label]['sha256'] != digest:
            raise ValueError(f'Output mismatch: {label}')
        rows[label] = dict(metric, sha256=digest, bytes=len(stable))
        print(label, rows[label], flush=True)
        return output

    def features(label, action):
        raw = sample(label, [am, 'features', action, library, '--json'], action == 'build')
        obj = json.loads(raw)
        rows[label]['counts'] = obj.get('result', obj)
        return rows[label]['counts']

    if args.case == 'empty':
        descriptor = json.loads(Path(str(args.library) + '.gen.json').read_bytes())
        assert descriptor['count'] == 10000 and descriptor['plan_version'] == 1
        shutil.copytree(args.library, library, ignore=shutil.ignore_patterns('cache', '*.stale-*'))
    elif args.case == 'wide':
        wide_asset(work / 'wide.zip')
        subprocess.run([am, 'library', 'init', library], check=True)
        subprocess.run([am, 'library', 'add-ready', library, work / 'wide.zip'], check=True)
        assert features('cold_status', 'status')['images'] == 0
    elif args.case == 'hash':
        helper = args.helper.resolve()
        raw = sample('hashes', [helper, 'hashes'])
        assert len([line for line in raw.splitlines() if line.startswith(b'case ')]) == 10000
        subprocess.run([am, 'library', 'init', library], check=True)
        for width in (2500, 5000, 10000):
            sample(f'{width // 100}MP', [helper, 'rgba', str(width), '10000'])
            png = work / f'white-{width}.png'
            solid_png(png, width, 10000)
            result = sample(f'decode-{width // 100}MP', [am, 'lookup', library, png, '--mode', 'deep',
                                                         '--work', work / 'lookup', '--json'])
            records = [json.loads(line) for line in result.splitlines()]
            assert records[0]['kind'] == 'image' and records[-2]['completeness'] == 'complete'
    else:
        # Both runs start from the same fixture, including every UUID and path.
        fixture = json.loads(subprocess.check_output([args.helper.resolve(), work / 'fixture']))
        original = Path(fixture['library'])
        before = args.before
        if not before:
            parser.error('outputs requires --before pointing to the original am binary')
        images = ROOT / 'tests/fixtures/images'
        for binary in (before.resolve(), args.am.resolve()):
            am = binary
            library = work / ('first' if previous is None else 'second')
            shutil.copytree(original, library)
            assert features('status_initial', 'status')['without_features'] == 2
            assert features('build', 'build')['with_features'] == 2
            assert features('repeat', 'build')['decoded'] == 0
            assert features('status', 'status')['with_features'] == 2
            sample('dedup', [am, 'dedup', 'run', library, '--mode', 'deep', '--json'])
            sample('lookup', [am, 'lookup', library, images/'base.jpg', images/'crop.png',
                              images/'reference-0.png', images/'reference-1.png',
                              '--mode', 'deep', '--work', work/'lookup', '--json'])
            if previous is None:
                previous, rows = rows, {}
    if args.case in ('empty', 'wide'):
        for label, action in [('first', 'build'), ('repeat', 'build'), ('status', 'status')]:
            result = features(label, action)
            assert result['images'] == result['decoded'] == result['cache_hits'] == 0, result
            assert result['assets'] == (1 if args.case == 'wide' else 9900), result
    report = dict(case=args.case, binary_sha256=hashlib.sha256(am.read_bytes()).hexdigest(),
                  cases=rows, compared=previous is not None, cache='warm_or_uncontrolled')
    args.output.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')


if __name__ == '__main__':
    main()
