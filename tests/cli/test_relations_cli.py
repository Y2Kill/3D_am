"""T-050 / K-45, K-46, K-47: real verdict, review and preservation commands."""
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
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
import scratch


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


@scratch.runner
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    args = parser.parse_args()
    work = scratch.own(args.work.resolve() / str(uuid.uuid4()))
    work.mkdir(parents=True)
    environment = os.environ.copy()
    profile = work / 'profile'
    profile.mkdir()
    for key in ('HOME', 'USERPROFILE', 'APPDATA', 'LOCALAPPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        environment[key] = str(profile)
    environment['AM_TEST_SCRATCH_PARENT'] = str(work)
    for key in list(environment):
        if key.startswith('AM_LOG_'):
            environment.pop(key)

    def am(*argv, code=0, binary=False):
        result = subprocess.run([str(args.am.resolve()), *map(str, argv)], env=environment,
                                encoding=None if binary else 'utf8', capture_output=True, timeout=180)
        assert result.returncode == code, (argv, result.returncode, result.stdout, result.stderr)
        return result

    def rows(*argv):
        # T-084: JSON Lines must use LF even on Windows. Inspect the original bytes.
        data = am(*argv, '--json', binary=True).stdout
        assert b'\r' not in data and (not data or data.endswith(b'\n')), argv
        return [json.loads(line) for line in data.decode('utf8').splitlines()]

    library = work / 'library'
    am('library', 'init', library)
    if os.name != 'nt':
        # Production Linux remains read_only_default. The complete algorithm is
        # tested in Relations.* with request-local capabilities on both platforms.
        pair = ('00000000-0000-4000-8000-000000000001', '00000000-0000-4000-8000-000000000002')
        result = am('relations', 'set', library, '--pair', *pair, '--kind', 'related', '--json', code=4)
        assert 'read_only' in result.stdout, result.stdout
        am('dedup', 'review', 'save', library, '--name', 'review', code=4)
        assert rows('relations', 'list', library) == []
        print('PASS: production writes refused; read-only relation list works')
        return

    source = work / 'model.stl'
    source.write_bytes(b'solid fixture\nendsolid fixture\n')
    zips = []
    ids = []
    for index in range(2):
        target = work / f'asset-{index}.zip'
        am('asset', 'create', source, '-o', target, '--title', f'Relation fixture {index}')
        with zipfile.ZipFile(target) as archive:
            ids.append(json.loads(archive.read('manifest.json'))['asset']['id'])
        zips.append(target)
    am('library', 'add-ready', library, *zips)
    a, b = sorted(ids)
    before = {str(p.relative_to(library)): sha(p) for p in (library / 'assets').rglob('*.zip')}
    am('relations', 'set', library, '--pair', b, a, '--kind', 'not_duplicate', '--note', 'Проверено')
    verdicts = rows('relations', 'list', library)
    assert len(verdicts) == 1 and verdicts[0]['state'] == 'current', verdicts
    assert verdicts[0]['a']['asset'] == a and verdicts[0]['note'] == 'Проверено'
    assert 'Проверено' in am('relations', 'list', library).stdout
    matches = rows('dedup', 'run', library)
    assert matches[0]['verdict']['kind'] == 'not_duplicate'
    assert rows('dedup', 'run', library, '--hide-decided')[-1]['pairs'] == 0
    # A7-007: save identifies the review in plain text.
    response = am('dedup', 'review', 'save', library, '--name', 'Review', '--cursor', a, b)
    saved = rows('dedup', 'review', 'list', library)[0]
    assert saved['review_id'] in response.stdout and 'Review' in response.stdout
    assert saved['cursor'] == {'a': a, 'b': b} and not saved['index_changed']
    missing = am('dedup', 'review', 'resume', library, '--name', 'missing', '--json', code=4)
    assert json.loads(missing.stdout)['command'] == 'dedup review resume'
    duplicate_id = '00000000-0000-7000-8000-000000000001'
    with closing(sqlite3.connect(library / '.am/userdata.sqlite')) as db:
        db.execute('INSERT INTO dedup_reviews SELECT ?,name,params,cursor,created_at,updated_at FROM dedup_reviews',
                   (duplicate_id,))
        db.commit()
    ambiguous = am('dedup', 'review', 'resume', library, '--name', 'Review', '--json', code=2)
    assert 'am.dedup.review_name_ambiguous' in ambiguous.stdout and duplicate_id in ambiguous.stdout
    am('dedup', 'review', 'delete', library, '--id', duplicate_id)
    resumed = rows('dedup', 'review', 'resume', library, '--id', saved['review_id'])
    assert resumed[-1]['pairs'] == 0 and resumed[-1]['groups'] == 1, resumed
    assert 'index_changed' not in resumed[-1]
    am('dedup', 'review', 'resume', library, '--name', 'Review', '--min-jaccard', '0.4', code=2)
    userdata = sha(library / '.am/userdata.sqlite')
    am('library', 'rebuild', library)
    assert sha(library / '.am/userdata.sqlite') == userdata
    assert rows('dedup', 'review', 'list', library)[0]['index_changed']
    resumed = am('dedup', 'review', 'resume', library, '--name', 'Review', '--json')
    assert 'index' in resumed.stderr.lower(), resumed.stderr

    producer = scratch.ArtifactProducer(args.work.resolve().parents[0] / 'relations-result-cases', 'cli-relations')
    exported = producer.path / 'export.json'
    am('relations', 'export', library, '--out', exported)
    document = json.loads(exported.read_text('utf8'))
    assert len(document['relations']) == 1 and 'state' not in document['relations'][0]
    assert all(key not in document['relations'][0] for key in ('rel_id', 'path', 'name'))
    other = work / 'other'
    am('library', 'init', other)
    am('library', 'add-ready', other, *zips)
    imported = rows('relations', 'import', other, exported)
    assert imported[0]['result'] == 'imported', imported
    assert rows('relations', 'list', other)[0]['note'] == 'Проверено'
    assert rows('relations', 'import', other, exported)[0]['result'] == 'unchanged'
    changed = work / 'changed.json'
    document['relations'][0]['a']['rev'] += 1
    changed.write_text(json.dumps(document), encoding='utf8')
    conflict = rows('relations', 'import', other, changed)[0]
    assert conflict['result'] == 'conflict' and conflict['differs'] == ['a_rev'], conflict
    assert rows('relations', 'import', other, changed, '--replace-conflicts')[0]['result'] == 'replaced'
    assert rows('relations', 'list', other)[0]['state'] == 'stale'
    document['relations'][0]['kind'] = 'unknown'
    changed.write_text(json.dumps(document), encoding='utf8')
    invalid = am('relations', 'import', other, changed, '--json', code=2)
    assert 'am.relations.file_invalid' in invalid.stdout
    assert rows('relations', 'list', other)[0]['state'] == 'stale'
    assert before == {str(p.relative_to(library)): sha(p) for p in (library / 'assets').rglob('*.zip')}
    am('relations', 'clear', library, '--pair', a, b, '--pair', b, a)
    assert rows('relations', 'list', library) == []
    am('relations', 'set', library, '--pair', a, b, '--kind', 'related')
    am('dedup', 'review', 'delete', library, '--id', saved['review_id'])
    assert rows('dedup', 'review', 'list', library) == []

    # An independently changed index revision makes the saved decision stale.
    # RelationsPreservation.* covers the real AssetRepository revision path.
    with closing(sqlite3.connect(library / '.am/index.sqlite')) as db:
        db.execute('UPDATE assets SET revision=revision+1 WHERE asset_id=?', (a,))
        db.commit()
    assert rows('relations', 'list', library)[0]['state'] == 'stale'
    assert rows('dedup', 'run', library, '--hide-decided')[-1]['pairs'] == 1
    # A5-002: a saved report must not silently rebind its evidence.
    report = work / 'old.jsonl'
    report.write_text(json.dumps(matches[0]) + '\n', encoding='utf8')
    stale = am('relations', 'set', library, '--kind', 'duplicate', '--from', report, '--json', code=2)
    assert 'am.relations.report_stale' in stale.stdout, stale
    assert rows('relations', 'list', library)[0]['state'] == 'stale'
    for root in (library, other):
        assert before == {str(p.relative_to(root)): sha(p) for p in (root / 'assets').rglob('*.zip')}
    print('PASS: verdicts, streamed exchange, review cursor, rebuild preservation, ZIP SHA-256')


if __name__ == '__main__':
    main()
