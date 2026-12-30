"""T-055: readable restore-userdata text output (table, totals, folding).

The backup directory is assembled like the C++ test fixture, so the test needs
no directory-publication capability. Library writes require verified NTFS,
so CMake registers this test on Windows only.
"""
import argparse
import hashlib
import json
import shutil
import sqlite3
import subprocess
import sys
import tomllib
import uuid
from contextlib import closing
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
import scratch  # noqa: E402

ROWS = 60
FOLD = 50  # hypothesis shared with the CLI, not a product norm


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


@scratch.runner
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    args = parser.parse_args()
    # The scratch runner removes this run's directory on success and keeps it
    # for diagnosis on failure (T-047).
    work = scratch.own(args.work / str(uuid.uuid4()))
    work.mkdir(parents=True)
    library, backup = work / 'library', work / 'backup'

    def am(*argv, code=0):
        result = subprocess.run([str(args.am), *map(str, argv)], capture_output=True, encoding='utf8', timeout=120)
        assert result.returncode == code, (argv, result.returncode, result.stdout, result.stderr)
        return result.stdout

    am('library', 'init', library)
    user = library / '.am/userdata.sqlite'
    with closing(sqlite3.connect(user)) as db:
        db.executemany("INSERT INTO saved_searches VALUES(?,?,'{}','2020','2020')",
                       [(f's{i:03d}', f'S{i}') for i in range(ROWS)])
        # T-057: a non-ASCII key (stays identical in the target) checks that the
        # columns are aligned by characters, not by UTF-8 bytes.
        db.execute("INSERT INTO saved_searches VALUES('s004-ёж','Ё','{}','2020','2020')")
        db.commit()
    (backup / 'library/.am').mkdir(parents=True)
    with closing(sqlite3.connect(user)) as source, closing(sqlite3.connect(backup / 'library/.am/userdata.sqlite')) as copy:
        source.backup(copy)
    shutil.copyfile(library / 'am-library.toml', backup / 'library/am-library.toml')
    library_id = tomllib.loads((library / 'am-library.toml').read_text('utf8'))['library_id']
    manifest = {'format': 'am-backup', 'version': 1, 'library_id': library_id, 'created_at': '2026-12-06T00:00:00Z',
                'application_version': 'test', 'mode': 'full', 'trash_included': True, 'completeness': 'complete',
                'failed': [], 'assets': []}
    for kind, rel in (('config', 'library/am-library.toml'), ('userdata', 'library/.am/userdata.sqlite')):
        manifest[kind] = {'path': rel, 'size': str((backup / rel).stat().st_size), 'sha256': sha256(backup / rel)}
    with closing(sqlite3.connect(backup / 'library/.am/userdata.sqlite')) as db:
        manifest['userdata']['schema_version'] = db.execute('PRAGMA user_version').fetchone()[0]
    (backup / 'backup-manifest.json').write_text(json.dumps(manifest), 'utf8')
    # Target: 55 rows missing, two rows changed, the rest identical.
    with closing(sqlite3.connect(user)) as db:
        db.execute("DELETE FROM saved_searches WHERE search_id >= 's005'")
        db.execute("UPDATE saved_searches SET name='Changed' WHERE search_id IN ('s000','s001')")
        db.commit()
    base = ('library', 'restore-userdata', backup, '--into', library, '--on-conflict', 'keep', '--dry-run')
    plan = json.loads(am(*base, '--json'))
    rows = plan['userdata']['rows']
    total = len(rows)
    assert total > FOLD, total
    classes = {}
    for row in rows:
        classes[row['class']] = classes.get(row['class'], 0) + 1
    assert classes.get('absent') == ROWS - 5 and classes.get('conflict') == 2, classes
    text = am(*base).splitlines()
    assert text[0] == 'Restore plan and results', text[:3]
    assert text[1] == 'User data', text[:3]
    assert text[2].split() == ['Table', 'Key', 'Class', 'Action', 'Result'], text[2]
    body = text[3:3 + FOLD]
    assert all(line.startswith('saved_searches') or line.split()[0] in {r['table'] for r in rows} for line in body), body
    first = rows[0]
    expected_first = [first['table'], *[f'{k}={v}' for k, v in first['key'].items()], first['class'], first['action'], first['result']]
    assert body[0].split() == expected_first, (body[0], expected_first)
    assert text[3 + FOLD] == f'Only the first rows are shown; use --json or --verbose for the full list. Rows shown / total: {FOLD} / {total}', text[3 + FOLD]
    totals = ', '.join(f'{name} {count}' for name, count in sorted(classes.items()))
    assert text[4 + FOLD] == f'Totals by class: {totals}', text[4 + FOLD]
    assert 'Rows inserted: ' + str(plan['userdata']['inserted']) in text, text[-5:]
    assert 'Applied: false' in text and 'Dry run: true' in text, text[-5:]
    assert not any(line.lstrip().startswith('{') for line in text), 'Text output must not print raw JSON rows'
    verbose = am(*base, '--verbose').splitlines()
    assert len(verbose) == len(text) + total - FOLD - 1, (len(verbose), len(text), total)
    assert not any(line.startswith('Only the first rows') for line in verbose)
    header = verbose[2]
    column = header.index('Class')
    body = verbose[3:3 + total]
    assert any('ёж' in line for line in body), body
    for line, row in zip(body, rows):
        assert line[column:].split()[0] == row['class'], (line, column, row)
    print(json.dumps({'req': 'K-120|ADR-0034', 'rows': total, 'shown': FOLD, 'platform': sys.platform}))
    return 0


if __name__ == '__main__':
    sys.exit(main())
