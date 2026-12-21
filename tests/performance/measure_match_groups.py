"""A5-012: compare two Release dedup runs on the same synthetic v4 indexes."""
import argparse
from contextlib import closing
import hashlib
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from run_scale import measured


def key(i):
    return f'00000000-0000-4000-8000-{i:012x}'


def populate(binary, library, count, width):
    subprocess.run([binary, 'library', 'init', library], check=True, capture_output=True)
    with closing(sqlite3.connect(library / '.am/index.sqlite')) as db:
        assert db.execute('PRAGMA user_version').fetchone() == (4,)
        db.executemany('INSERT OR REPLACE INTO meta(key,value) VALUES(?,?)',
                       [('writer_session', 'closed'), ('rebuild_required', '0')])
        # Only exact single-file sets are needed. No candidate from LSH is required.
        for i in range(count):
            digest = hashlib.sha256((i // width).to_bytes(8, 'big')).digest()
            db.execute("""INSERT INTO assets(asset_id,revision,rel_path,zip_size,zip_mtime_ns,
                         manifest_sha256,set_sha256,format_major,format_minor,created_at,modified_at,manifest_json)
                         VALUES(?,1,?,'0',0,?,?,1,0,?,?, '{}')""",
                       (key(i), f'assets/{key(i)}.zip', digest.hex(), hashlib.sha256(digest).hexdigest(),
                        '2026-12-21T00:00:00Z', '2026-12-21T00:00:00Z'))
            db.execute("""INSERT INTO files(asset_id,file_id,storage_path,name,name_key,size,sha256,origin_kind)
                          VALUES(?,?,?,'item.bin','item.bin','8',?,'imported')""",
                       (key(i), key(count + i), 'content/item.bin', digest.hex()))
        # Supply statistics so the planner selects assets_set_sha256 over assets_trash.
        db.execute('ANALYZE')
        db.commit()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('phase', choices=['before', 'after'])
    parser.add_argument('--work', type=Path, required=True)
    args = parser.parse_args()
    root = args.work.resolve()
    profile = root / 'profile'
    profile.mkdir(parents=True, exist_ok=True)
    for k in list(os.environ):
        if k.startswith('AM_LOG_'):
            del os.environ[k]
    for k in ('HOME', 'USERPROFILE', 'LOCALAPPDATA', 'APPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        os.environ[k] = str(profile)
    for count, width in ((100000, 2), (800, 800)):
        work = root / str(count)
        library = work / 'library'
        if args.phase == 'before':
            work.mkdir()
            populate(args.binary, library, count, width)
        target = work / (args.phase + '.jsonl')
        metric, _ = measured([args.binary, 'dedup', 'run', library, '--mode', 'fast', '--out', target, '--json'], work)
        with target.open('rb') as stream:
            for line in stream:
                last = line
        summary = json.loads(last)
        assert summary['pairs'] == count * (width - 1) // 2 and summary['groups'] == count // width
        if args.phase == 'after':
            with target.open('rb') as actual, (work / 'before.jsonl').open('rb') as expected:
                for block in iter(lambda: expected.read(1048576), b''):
                    assert actual.read(len(block)) == block
                assert not actual.read(1)
        with target.open('rb') as stream:
            digest = hashlib.file_digest(stream, 'sha256').hexdigest()
        print(json.dumps(dict(count=count, width=width, phase=args.phase, sha256=digest,
                              pairs=summary['pairs'], groups=summary['groups'], **metric)), flush=True)


if __name__ == '__main__':
    main()
