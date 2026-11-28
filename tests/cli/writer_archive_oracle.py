"""T-037 V-6: identify attempt-local archive IDs from source bytes, never order."""
import base64
import copy
import hashlib
import io
import json
import struct
import zipfile

# Closed list approved by V-6. Folder files and root objects are deliberately absent.
ATTEMPT_ID_ROLES = ('archive_file', 'archive_entry', 'nested_archive_object')


def canonical(value):
    return json.dumps(value, sort_keys=True, ensure_ascii=False, separators=(',', ':'))


def digest(value):
    return hashlib.sha256(value).hexdigest()


def records(data):
    """Use physical offsets only to read bytes; identity matching never uses index."""
    result = []
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        offset = archive.start_dir
        identities = set()
        for info in archive.infolist():
            assert data[offset:offset + 4] == b'PK\x01\x02'
            name_len, extra_len, comment_len = struct.unpack_from('<HHH', data, offset + 28)
            raw = data[offset + 46:offset + 46 + name_len]
            offset += 46 + name_len + extra_len + comment_len
            content = archive.read(info)
            key = (raw.hex(), len(content), digest(content))
            assert key not in identities, ('ambiguous archive identity', key)
            identities.add(key)
            result.append({'key': key, 'raw': raw, 'data': content, 'crc32': f'{info.CRC:08x}'})
    return result


def raw_path(entry):
    raw = entry.get('path_raw')
    return base64.b64decode(raw['base64'], validate=True) if raw else entry['path'].encode('utf8')


class ArchiveIDs:
    def __init__(self):
        self.by_id = {}
        self.by_key = {}

    def bind(self, role, identity, identifier):
        assert role in ATTEMPT_ID_ROLES
        key = canonical([role, identity])
        assert identifier not in self.by_id, ('reused attempt ID', identifier)
        assert key not in self.by_key, ('non-bijective identity', key)
        self.by_id[identifier] = key
        self.by_key[key] = identifier

    def add(self, document, payloads, sources):
        """sources maps persisted root ObjectID to the actual original ZIP bytes."""
        files = {f['id']: f for f in document.get('files', [])}
        assert len(files) == len(document.get('files', []))
        declared = set(files)
        for source in document.get('inputs', []):
            objects = {o['id']: o for o in source['objects']}
            entries = source.get('entries', [])
            assert len(objects) == len(source['objects'])
            assert len({e['id'] for e in entries}) == len(entries)
            for obj in objects.values():
                assert obj['id'] not in declared, ('duplicate declared ID', obj['id'])
                declared.add(obj['id'])
            for entry in entries:
                assert entry['id'] not in declared, ('duplicate declared ID', entry['id'])
                declared.add(entry['id'])
                assert entry['object_id'] in objects, ('unmapped object', entry)
                if 'file_id' in entry:
                    assert entry['file_id'] in files, ('unmapped file', entry)
            visited = set()

            def walk(obj, data, nesting):
                assert obj['id'] not in visited, ('cyclic object graph', obj['id'])
                visited.add(obj['id'])
                available = records(data)
                used = set()
                for entry in (e for e in entries if e['object_id'] == obj['id']):
                    raw = raw_path(entry)
                    candidates = [r for r in available if r['raw'] == raw
                                  and str(r['key'][1]) == entry['size_bytes']
                                  and ('crc32' not in entry or entry['crc32'] == r['crc32'])]
                    if 'file_id' in entry:
                        file = files[entry['file_id']]
                        assert payloads[file['storage_path']] == file['sha256'], ('file hash', file)
                        assert file['size_bytes'] == entry['size_bytes']
                        candidates = [r for r in candidates if r['key'][2] == file['sha256']]
                    assert len(candidates) == 1, ('missing or ambiguous source identity', entry)
                    record = candidates[0]
                    assert record['key'] not in used, ('source identity used twice', entry)
                    used.add(record['key'])
                    identity = [source['id'], nesting, *record['key']]
                    self.bind('archive_entry', identity, entry['id'])
                    if 'file_id' in entry:
                        self.bind('archive_file', identity, entry['file_id'])
                    children = [o for o in objects.values() if o.get('parent_entry_id') == entry['id']]
                    assert len(children) <= 1, ('multiple nested objects', entry)
                    for child in children:
                        assert child['parent_object_id'] == obj['id']
                        assert child['kind'] == 'archive'
                        self.bind('nested_archive_object', identity, child['id'])
                        if child['nested_action'] == 'extract':
                            walk(child, record['data'], nesting + [list(record['key'])])
                        else:
                            assert child['nested_action'] in ('preserve', 'exclude')
                            assert not any(e['object_id'] == child['id'] for e in entries)
                            visited.add(child['id'])
                assert used == {r['key'] for r in available}, ('unaccounted source records', obj)

            for obj in objects.values():
                if obj['kind'] == 'archive' and 'parent_object_id' not in obj:
                    assert obj['id'] in sources, ('missing root source', obj)
                    # Persisted root ObjectID disambiguates independent archives in one Input.
                    walk(obj, sources[obj['id']], [obj['id']])
            assert {o['id'] for o in objects.values() if o['kind'] == 'archive'} == visited

    def replace(self, value):
        if isinstance(value, str):
            key = self.by_id.get(value)
            return '@attempt:' + digest(key.encode('utf8')) if key is not None else value
        if isinstance(value, list):
            return [self.replace(v) for v in value]
        if isinstance(value, dict):
            result = {self.replace(k): self.replace(v) for k, v in value.items()}
            assert len(result) == len(value), 'renamed key collision'
            return result
        return value

    def equivalent(self, other):
        assert set(self.by_key) == set(other.by_key), 'archive identity bijection differs'


def normalized_index(snapshot, assets, ids, normalized_documents):
    """Cross-run only: validate derived fields before replacing times/attempt IDs.

    Whole ZIP size and time differ legitimately (V-5). Own-index/rebuild comparisons
    use the unchanged strict T-035 oracle and retain those fields.
    """
    value = copy.deepcopy(snapshot)
    for row in value['assets']['rows']:
        asset = assets[row['asset_id']]
        document = asset['manifest']
        assert json.loads(row['manifest_json']) == document
        assert row['manifest_sha256'] == asset['manifest_sha256']
        assert row['zip_size'] == str(asset['zip_size'])
        assert row['created_at'] == document['asset']['created_at']
        assert row['modified_at'] == document['asset']['modified_at']
        normal = normalized_documents[row['asset_id']]
        row['manifest_json'] = canonical(normal)
        row['manifest_sha256'] = digest(canonical(normal).encode('utf8'))
        row['created_at'] = normal['asset'].get('created_at')
        row['modified_at'] = normal['asset'].get('modified_at')
        row.pop('zip_size')
    value['assets']['columns'].remove('zip_size')
    value = ids.replace(value)
    # Row ordering in SQL/FTS is incidental; ordering within manifest JSON is strict.
    for table in value.values():
        if isinstance(table, dict):
            for key in ('rows', 'tokens'):
                if key in table:
                    table[key].sort(key=canonical)
    return value
