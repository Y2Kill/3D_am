"""T-052: 10,000 identical image references over 100 synthetic indexed assets."""
import argparse
from contextlib import closing
import hashlib
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'performance'))
import scratch
from run_scale import measured


@scratch.runner
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    work = scratch.own(args.work.resolve()/str(uuid.uuid4()))
    work.mkdir(parents=True)
    profile = work/'profile'
    profile.mkdir()
    for key in ('HOME', 'USERPROFILE', 'APPDATA', 'LOCALAPPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        os.environ[key] = str(profile)
    os.environ['AM_TEST_SCRATCH_PARENT'] = str(work)
    for key in list(os.environ):
        if key.startswith('AM_LOG_'):
            os.environ.pop(key)
    library = work/'library'
    subprocess.run([args.am.resolve(), 'library', 'init', library], check=True, capture_output=True)
    root = Path(__file__).resolve().parents[2]
    image = (root/'tests/fixtures/images/reference-0.png').read_bytes()
    reference = json.loads((root/'tests/fixtures/images/reference.json').read_text())['reference'][0]
    def signed(n):
        return n if n < 1 << 63 else n-(1 << 64)
    def ident(n):
        return f'00000000-0000-4000-8000-{n:012x}'
    with closing(sqlite3.connect(library/'.am/index.sqlite')) as db:
        db.executemany('INSERT INTO meta(key,value) VALUES(?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value',
                       [('writer_session', 'closed'), ('rebuild_required', '0')])
        for n in range(1, 101):
            asset = ident(n)
            db.execute('INSERT INTO assets(asset_id,revision,rel_path,zip_size,zip_mtime_ns,manifest_sha256,'
                       'format_major,format_minor,created_at,modified_at,manifest_json) VALUES(?,1,?,\'0\',0,?,1,0,?,?,\'{}\')',
                       (asset, f'assets/{asset}.zip', 'f'*64, '2026-12-12T00:00:00Z', '2026-12-12T00:00:00Z'))
            for m in range(100):
                ref = ident(10000+m)
                sha = hashlib.sha256(image).hexdigest()
                db.execute('INSERT INTO files(asset_id,file_id,storage_path,name,name_key,size,sha256,origin_kind,type_id) VALUES(?,?,?,?,?,?,?,\'generated\',\'image.png\')',
                           (asset, ref, f'generated/{ref}.png', 'preview.png', 'preview.png', str(len(image)), sha))
                db.execute('INSERT INTO image_hashes(asset_id,ref,sha256,algo_ver,phash,dhash,w,h) VALUES(?,?,?,1,?,?,128,96)',
                           (asset, ref, sha, signed(int(reference['phash'], 16)), signed(int(reference['dhash'], 16))))
        db.commit()
    metric, output = measured([args.am.resolve(), 'dedup', 'run', library, '--mode', 'deep', '--json'], work)
    rows = [json.loads(line) for line in output.splitlines()]
    assert rows[-1]['pairs'] == 4950, rows[-1]
    pairs = sum(e['details']['file_pairs'] for row in rows if row['type'] == 'pair' for e in row['evidence'] if e['method'] == 'image_phash')
    assert pairs == 49500000, pairs
    report = {'data': 'synthetic index: 100 assets x 100 identical generated preview references; no asset ZIP generation',
              'cache': 'warm_or_uncontrolled', 'image_references': 10000, 'asset_pairs': 4950, 'image_pairs': pairs,
              'metric': metric, 'output_bytes': len(output), 'records': len(rows),
              'binary_sha256': hashlib.sha256(args.am.read_bytes()).hexdigest()}
    args.output.write_text(json.dumps(report, indent=2)+'\n', encoding='utf8')
    print(json.dumps(report))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
