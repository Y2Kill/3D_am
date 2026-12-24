"""K-15 / K-66: exercise the public editor, its output and user-data preservation."""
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


@scratch.runner
def main():
    parser = argparse.ArgumentParser()
    for option in ('am', 'helper', 'work'):
        parser.add_argument('--' + option, required=True, type=Path)
    source = Path(__file__).resolve().parents[2]
    parser.add_argument('--pylib', type=Path, default=source / '.cache/pylib')
    args = parser.parse_args()
    sys.path.insert(0, str(args.pylib))
    import jsonschema
    validator = jsonschema.Draft202012Validator(json.loads(
        (source / 'schemas/metadata-edit-result.v1.schema.json').read_text(encoding='utf8')))
    work = scratch.own(args.work.resolve() / str(uuid.uuid4()))
    work.mkdir(parents=True)
    env = os.environ.copy()
    for key in ('HOME', 'USERPROFILE', 'APPDATA', 'LOCALAPPDATA', 'XDG_STATE_HOME', 'TMP', 'TEMP', 'TMPDIR'):
        env[key] = str(work)
    env.pop('AM_LOG_DIR', None)

    def run(exe, *words, code=0):
        result = subprocess.run([str(exe.resolve()), *map(str, words)], cwd=work, env=env,
                                encoding='utf8', capture_output=True, timeout=120)
        assert result.returncode == code, (words, result.returncode, result.stdout, result.stderr)
        return result.stdout

    def am(*words, code=0):
        return run(args.am, *words, '--json', code=code)

    library = work / 'library'
    seed = json.loads(run(args.helper, 'seed', library, '-', 2))
    first, second = seed['assets']

    def edit(group, action, *more, code=0):
        out = json.loads(am(group, action, library, *more, code=code))
        validator.validate(out)
        if code == 0:
            assert out['format'] == 'am-metadata-edit-result' and out['version'] == 1
            assert uuid.UUID(out['library_id']) and isinstance(out['warnings'], list)
            assert ('op_id' in out) != out['no_op'], out
            if 'op_id' in out:
                version = 4 if out['object']['kind'] == 'asset' else 7
                assert uuid.UUID(out['op_id']).version == version, out
        return out

    assert edit('collection', 'list')['items'] == []
    ambiguous = edit('meta', 'set', first, 'license', '--value-json', '{"spdx":"MIT","s\\u0070dx":"GPL-3.0"}', code=2)
    assert ambiguous['error']['message_id'] == 'am.metadata.invalid_argument'
    assert ambiguous['error']['detail'] == 'am.json.duplicate_key'
    # The OS policy for product writes is exercised through the shipped CLI on both platforms.
    if os.name != 'nt':
        denied = edit('tag', 'add', first, 'alpha', code=4)
        assert denied['error']['message_id'] == 'am.library.storage_read_only'
        assert edit('saved-search', 'list')['items'] == []
        return

    cover_zip = work / 'image.zip'
    am('asset', 'create', source / 'tests/fixtures/images/base.jpg', '-o', cover_zip)
    am('library', 'add-ready', library, cover_zip)
    with zipfile.ZipFile(cover_zip) as archive:
        image = json.loads(archive.read('manifest.json'))
    for unchanged in (False, True):
        result = json.loads(am('meta', 'cover', 'set', library, image['asset']['id'], image['files'][0]['id']))
        validator.validate(result)
        assert result['object']['kind'] == 'asset' and result['no_op'] == unchanged, result

    asset_path, = (library / 'assets').rglob(first + '.zip')

    def manifest():
        with zipfile.ZipFile(asset_path) as archive:
            return archive.read('manifest.json')

    old = json.loads(manifest())['asset']['revision']
    changed = edit('tag', 'add', first, 'alpha')
    assert changed['revision'] == old + 1
    assert json.loads(manifest())['history']['entries'][-1]['operation_id'] == changed['op_id']
    assert edit('tag', 'add', first, 'alpha')['no_op']
    assert edit('tag', 'remove', first, 'absent')['no_op']
    am('tag', 'replace', library, first, '--value-json', '[]', code=2)
    am('tag', 'replace', library, first, '--value-json', '[]', '--yes=false', code=2)
    conflict = edit('tag', 'replace', first, '--value-json', '[]', '--yes', '--expected-rev', old, code=4)
    assert conflict['error']['message_id'] == 'am.repo.revision_conflict'
    assert conflict['current'] == dict(revision=old + 1, manifest_sha256=hashlib.sha256(manifest()).hexdigest(),
                                       value=['alpha'])
    bad_sha = edit('meta', 'set', first, 'description', '--value-json', '"A"',
                   '--expected-rev', old + 1, '--expected-manifest-sha256', '0' * 64, code=4)
    assert 'value' not in bad_sha['current']
    variants = ['  Ａ\u00a0Straße ', 'a strasse']
    variant = edit('tag', 'replace', first, '--value-json', json.dumps(variants), '--yes')
    assert 'metadata.tag_variant' in {w['message_id'] for w in variant['warnings']}
    assert json.loads(manifest())['asset']['metadata']['tags'] == variants
    edit('tag', 'rename', first, variants[0], 'Former')
    merged = edit('tag', 'rename', first, 'Former', variants[1])
    assert 'metadata.tag_merged' in {w['message_id'] for w in merged['warnings']}
    assert json.loads(manifest())['asset']['metadata']['tags'] == [variants[1]]
    missing = edit('tag', 'rename', first, 'Former', 'Never', code=4)
    assert missing['error']['message_id'] == 'am.metadata.value_not_found'
    duplicate = edit('tag', 'replace', first, '--value-json', '["x","x"]', '--yes', code=4)
    assert duplicate['error']['message_id'] == 'am.metadata.duplicate_value'
    edit('tag', 'replace', first, '--value-json', '["alpha"]', '--yes')

    fields = {'title': 'A new title', 'description': 'Details', 'authors': [{'name': 'Author'}],
              'license': {'spdx': 'MIT'}, 'links': [{'url': 'https://example.org', 'rel': 'source'}],
              'dates': {'published': '2026-12-16'}}
    for name, value in fields.items():
        edit('meta', 'set', first, name, '--value-json', json.dumps(value))
        assert json.loads(manifest())['asset']['metadata'][name] == value
        edit('meta', 'clear', first, name, '--yes')
        assert name not in json.loads(manifest())['asset']['metadata']
    edit('category', 'add', first, '--segment', 'A/B', '--segment', 'C')
    assert json.loads(manifest())['asset']['metadata']['categories'] == [{'path': ['A/B', 'C']}]
    edit('category', 'remove', first, '--value-json', '["A/B","C"]')
    edit('tag', 'dict-set', 'alpha', '--display', 'Alpha', '--color', '#1199aa')
    edit('tag', 'alias-add', 'alpha', 'azure')
    edit('tag', 'add', second, 'azure')
    for spelling in ('alpha', 'azure'):
        found = [json.loads(line) for line in am('find', library, 'tag:' + spelling).splitlines()]
        assert {r['asset_id'] for r in found if r['type'] == 'asset'} == {first, second}, found
    edit('category', 'tree-set', '--segment', 'A/B', '--display', 'A slash', '--position', 0)
    definition = {'name': 'Printable', 'type': 'boolean', 'scopes': ['asset']}
    field = edit('field', 'define', '--value-json', json.dumps(definition))['object']['id']
    edit('field', 'set', first, field, '--value-json', 'false')
    value, = json.loads(manifest())['asset']['metadata']['custom_values']
    assert value['field_id'] == field and value['value'] is False
    assert edit('field', 'set', first, field, '--value-json', 'false')['no_op']
    am('field', 'clear', library, first, field, code=2)
    edit('field', 'clear', first, field, '--yes')
    assert any(d['id'] == field for d in json.loads(manifest())['field_definitions'])
    int_field = edit('field', 'define', '--value-json', json.dumps(dict(definition, name='Count', type='integer')))['object']['id']
    maximum = '9223372036854775807'
    edit('field', 'set', first, int_field, '--value-json', json.dumps(maximum))
    int_value, = json.loads(manifest())['asset']['metadata']['custom_values']
    assert int_value['field_id'] == int_field and int_value['value'] == maximum
    assert edit('field', 'set', first, int_field, '--value-json', json.dumps(maximum))['no_op']
    before_invalid_number = asset_path.read_bytes()
    for invalid in (maximum, '"9223372036854775808"'):
        rejected = edit('field', 'set', first, int_field, '--value-json', invalid, code=1)
        assert rejected['error']['message_id'] == 'am.manifest.value_representation'
        assert asset_path.read_bytes() == before_invalid_number
    am('asset', 'verify', asset_path)

    collection = edit('collection', 'add', 'Models')['object']['id']
    edit('collection', 'add-assets', collection, first, second)
    edit('collection', 'order-assets', collection, second, first)
    assert [r['asset_id'] for r in edit('collection', 'list', collection)['items']] == [second, first]
    saved = edit('saved-search', 'add', 'Tags', '--value-json', '{"v":1,"where":null}')
    edit('saved-search', 'rename', saved['object']['id'], 'All')

    db_path = library / '.am/userdata.sqlite'
    pending = '{"v":2,"where":{"field":"review","op":"eq","value":"pending"}}'
    health = '{"v":1,"where":{"field":"health","op":"eq","value":"ok"}}'
    sid = edit('saved-search', 'add', 'Pending', '--value-json', pending)['object']['id']
    edit('saved-search', 'rename', sid, 'Review')
    edit('saved-search', 'set', sid, '--value-json', health)
    assert edit('saved-search', 'list')['items'][1]['query']['v'] == 1
    edit('saved-search', 'set', sid, '--value-json', pending)
    assert edit('saved-search', 'list')['items'][1]['query']['v'] == 2
    for raw in ('{"v":3,"where":null}', '{'):
        bad = edit('saved-search', 'add', 'Unknown', '--value-json', health)['object']['id']
        with closing(sqlite3.connect(db_path)) as db, db:
            db.execute("UPDATE saved_searches SET query_json=? WHERE search_id=?", (raw, bad))
        assert len(edit('saved-search', 'list')['items']) == 3
        edit('saved-search', 'rename', bad, 'Unreadable')
        rejected = edit('saved-search', 'set', bad, '--value-json', health, code=4)
        assert rejected['error']['message_id'] == 'am.query.invalid_value'
        with closing(sqlite3.connect(db_path)) as db:
            assert db.execute("SELECT name,query_json FROM saved_searches WHERE search_id=?", (bad,)).fetchone() == (
                'Unreadable', raw)
        edit('saved-search', 'remove', bad)
    tables = ('collection_items', 'collections', 'saved_searches', 'tag_aliases', 'tag_dict',
              'category_tree', 'field_defs')

    def dump():
        with closing(sqlite3.connect(db_path)) as db:
            return {table: sorted(db.execute(f'SELECT * FROM {table}').fetchall()) for table in tables}

    snapshot = dump()
    assert all(snapshot.values()), snapshot
    am('library', 'rebuild', library)
    assert dump() == snapshot
    am('library', 'sync', library)
    assert dump() == snapshot
    destination = work / 'backups'
    destination.mkdir()
    backup = json.loads(am('library', 'backup', library, '--to', destination))
    # Simulate data loss in the isolated test library. The production restore supplies every row.
    with closing(sqlite3.connect(db_path)) as db, db:
        db.execute('PRAGMA foreign_keys=ON')
        for table in tables:
            db.execute(f'DELETE FROM {table}')
    assert not any(dump().values())
    am('library', 'restore-userdata', backup['path'], '--into', library, '--on-conflict', 'keep')
    assert dump() == snapshot

    hashes = {p: hashlib.sha256(p.read_bytes()).digest() for p in library.rglob('*.zip')}
    edit('tag', 'merge', 'Main', 'Word', 'Second')
    edit('tag', 'dict-remove', 'main')
    edit('category', 'tree-set', '--segment', 'Literal/slash')
    edit('category', 'tree-remove', '--segment', 'Literal/slash')
    edit('field', 'undefine', int_field)
    am('library', 'rebuild', library)
    assert not any(row['id'] == int_field for row in edit('field', 'list')['items'])
    assert not any(row['path'] == ['Literal/slash'] for row in edit('category', 'tree-list')['items'])
    assert {p: hashlib.sha256(p.read_bytes()).digest() for p in library.rglob('*.zip')} == hashes


if __name__ == '__main__':
    main()
