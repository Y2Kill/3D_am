"""T-065 / A5-013. Time a one-owner lookup, or compare two CLIs on one snapshot.

The M=1 and N=1 controls include CLI startup, scanning, hashing and SQLite.
A synthetic index keeps the timed phase independent of ZIP asset creation.
"""
import argparse
from contextlib import closing
from datetime import datetime, timedelta
import hashlib
import json
from pathlib import Path
import sqlite3
import sys
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from measure_archive_host import WORK, cli, scratch

DATA = b'T065 copies'
DIGEST = hashlib.sha256(DATA).hexdigest()


def key(i):
    return f'00000000-0000-4000-8000-{i:012x}'


def populate(work, binary, m, owners=1):
    library = work / f'library-{m}'
    if library.exists():
        return library
    cli(binary, ['library', 'init', library], work)
    with closing(sqlite3.connect(library / '.am/index.sqlite')) as db:
        db.executemany('INSERT INTO meta(key,value) VALUES(?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value',
                       [('writer_session', 'closed'), ('rebuild_required', '0')])
        for owner in range(1, owners + 1):
            db.execute('INSERT INTO assets(asset_id,revision,rel_path,zip_size,zip_mtime_ns,manifest_sha256,'
                       'format_major,format_minor,created_at,modified_at,manifest_json) '
                       "VALUES(?,1,?,'0',0,?,1,0,?,?,'{}')",
                       (key(owner), f'assets/{key(owner)}.zip', 'f' * 64,
                        '2026-12-17T00:00:00Z', '2026-12-17T00:00:00Z'))
            db.executemany('INSERT INTO files(asset_id,file_id,storage_path,name,name_key,size,sha256,origin_kind) '
                           "VALUES(?,?,?,'target.bin','target.bin',?,?,'imported')",
                           ((key(owner), key(100000 * owner + i), f'content/{i}/target.bin', str(len(DATA)), DIGEST)
                            for i in range(m)))
        db.commit()
    return library


def external(work, n):
    path = work / f'source-{n}.zip'
    if not path.exists():
        with zipfile.ZipFile(path, 'x', compression=zipfile.ZIP_STORED) as z:
            for i in range(n):
                z.writestr(zipfile.ZipInfo(f'{i:06}.bin'), DATA)
    return path


def measure(work, binary, paired):
    for n in (1, 1000, 2500, 5000, 10000):
        for m, count in dict.fromkeys([(1, n), (n, 1), (n, n)]):
            library = populate(work, binary, m)
            source = external(work, count)
            builds = [binary, paired] if paired else [binary]
            times = {build: [] for build in builds}
            expected = None
            for repetition in range(3):
                for build in builds if repetition % 2 == 0 else reversed(builds):
                    out, elapsed, _ = cli(build, ['lookup', library, source, '--mode', 'deep',
                                                  '--work', work / 'tmp', '--json'], work)
                    if expected is None:
                        expected = out
                        rows = [json.loads(line) for line in out.splitlines()]
                        matches = [r for r in rows if r['type'] == 'match']
                        assert len(matches) == 1 and rows[-2]['completeness'] == 'complete'
                        details = next(e['details'] for e in matches[0]['evidence'] if e['method'] == 'sha256_file')
                        assert details['shared_files'] == 1 and details['shared_bytes'] == str(len(DATA))
                        assert details['file_pairs'] == m * count and len(details['files']) == min(20, m * count)
                    assert out == expected
                    times[build].append(elapsed)
            print(json.dumps(dict(m=m, n=count, times=times[binary], paired=times.get(paired),
                                  pairs=details['file_pairs'])), flush=True)


def compare(work, before, after):
    library = populate(work, before, 25, 2)
    source = external(work, 7)
    file = work / 'single.bin'
    file.write_bytes(DATA)
    cli(before, ['relations', 'set', library, '--pair', key(1), key(2), '--kind', 'related'], work)
    cli(before, ['dedup', 'review', 'save', library, '--name', 'T065'], work)
    outputs = {}
    for num, binary in enumerate((before, after)):
        rows = {}
        for command in (['lookup', library, source, '--mode', 'deep', '--work', work / 'tmp'],
                        ['lookup', library, file, '--mode', 'fast'], ['dedup', 'run', library],
                        ['dedup', 'run', library, '--mode', 'deep'], ['dedup', 'run', library, '--hide-decided'],
                        ['dedup', 'review', 'list', library], ['dedup', 'review', 'resume', library, '--name', 'T065'],
                        ['relations', 'list', library]):
            name = ' '.join(str(x) for x in command if not isinstance(x, Path))
            rows[name] = cli(binary, [*command, '--json'], work)[0]
            assert rows[name]
        exported = work / f'export-{num}.json'
        cli(binary, ['relations', 'export', library, '--out', exported], work)
        raw = exported.read_bytes()
        doc = json.loads(raw)
        assert len(doc['relations']) == 1
        assert datetime.fromisoformat(doc['created_at']).utcoffset() == timedelta(0)
        stamp = json.dumps(doc['created_at']).encode()
        start = raw.index(stamp, raw.index(b'"created_at"'))
        assert start < raw.index(b'"relations"')
        rows['export'] = raw[:start] + raw[start + len(stamp):]
        plan = work / f'plan-{num}.json'
        cli(binary, ['import', 'scan', file, '--library', library, '--hash', '--plan', plan, '--json'], work)
        raw = plan.read_bytes().decode('utf8')
        assert json.loads(raw)['version'] == 6
        start = raw.index('[', raw.index('"matches"'))
        matches, length = json.JSONDecoder().raw_decode(raw[start:])
        refs = [e for m in matches for e in m['evidence'] if e['method'] == 'sha256_file']
        assert len(refs) == 50 and all('node' in e and 'object_id' in e for e in refs)
        rows['v6 matches'] = raw[start:start + length].encode()
        if num:
            for name, data in rows.items():
                assert outputs[name] == data, name
                print(name, len(data), hashlib.sha256(data).hexdigest())
        outputs = rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bin', type=Path, required=True)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--compare', type=Path, help='Check commands, export and v6 references')
    mode.add_argument('--paired', type=Path, help='Time both builds on the same data and verify stdout')
    args = parser.parse_args()
    with scratch.Workspace(WORK, 'copies-') as owner:
        (owner.path / 'tmp').mkdir()
        if args.compare:
            compare(owner.path, args.bin.resolve(), args.compare.resolve())
        else:
            measure(owner.path, args.bin.resolve(), args.paired and args.paired.resolve())
        owner.succeed()


if __name__ == '__main__':
    main()
