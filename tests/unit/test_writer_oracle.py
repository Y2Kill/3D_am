"""Negative tests for the narrowly scoped Q-3 time normalization oracle."""
import copy
import hashlib
import io
import json
from datetime import datetime, timezone
import importlib.util
from pathlib import Path
import sys
import unittest
import zipfile

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('writer_process', Path(__file__).resolve().parents[1] / 'cli/test_writer_process.py')
writer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(writer)
from writer_archive_oracle import ArchiveIDs, ATTEMPT_ID_ROLES, records, normalized_index


def archive_bytes(entries):
    target = io.BytesIO()
    with zipfile.ZipFile(target, 'w', compression=zipfile.ZIP_DEFLATED) as archive:
        for name, data in entries:
            # Fixed timestamp: writestr(str) stamps the current time (2 s DOS
            # granularity), so two calls straddling a boundary give different
            # bytes and the identity oracle sees different archives.
            info = zipfile.ZipInfo(name, date_time=(2020, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(info, data)
    return target.getvalue()


def archive_document(suffix):
    inner = archive_bytes([('part.stl', b'solid inner')])
    source = archive_bytes([('inner.zip', inner), ('part.stl', b'solid outer')])
    root_entry, file_entry, nested_entry = ('entry-' + suffix + str(n) for n in range(3))
    nested, f1, f2 = 'object-' + suffix, 'file-' + suffix + '1', 'file-' + suffix + '2'
    entry = lambda identifier, obj, name, data, **kw: dict(id=identifier, object_id=obj, path=name,
                                                         size_bytes=str(len(data)), **kw)
    file = lambda identifier, name, data: dict(id=identifier, storage_path=name,
                                              size_bytes=str(len(data)), sha256=hashlib.sha256(data).hexdigest())
    doc = {'asset': {'id': 'strict-asset'}, 'inputs': [{'id': 'strict-input', 'objects': [
        {'id': 'strict-root', 'kind': 'archive'},
        {'id': nested, 'kind': 'archive', 'parent_object_id': 'strict-root',
         'parent_entry_id': root_entry, 'nested_action': 'extract'}], 'entries': [
        entry(root_entry, 'strict-root', 'inner.zip', inner),
        entry(file_entry, 'strict-root', 'part.stl', b'solid outer', file_id=f1),
        entry(nested_entry, nested, 'part.stl', b'solid inner', file_id=f2)]}],
        'files': [file(f1, 'outer.stl', b'solid outer'), file(f2, 'inner.stl', b'solid inner')],
        'history': {'entries': [{'changes': [{'target': f1}, {'target': f2}]}]},
        'relations': [{'from': root_entry, 'to': nested_entry}]}
    payloads = {f['storage_path']: f['sha256'] for f in doc['files']}
    return doc, payloads, {'strict-root': source}


class ArchiveOracleTests(unittest.TestCase):
    # CTest carries req:K-121;req:NFR-14.4.3 for every case in this file.
    def oracle(self, suffix):
        doc, payloads, sources = archive_document(suffix)
        ids = ArchiveIDs(); ids.add(doc, payloads, sources)
        return ids, doc, payloads, sources

    def test_closed_roles_and_complete_graph_bijection(self):
        self.assertEqual(ATTEMPT_ID_ROLES, ('archive_file', 'archive_entry', 'nested_archive_object'))
        a, doc, _, _ = self.oracle('A')
        b, other, _, _ = self.oracle('B')
        a.equivalent(b)
        self.assertEqual(a.replace(doc), b.replace(other))
        self.assertEqual(len(a.by_id), 6)
        self.assertEqual(a.replace('strict-asset'), 'strict-asset')
        self.assertEqual(a.replace('strict-input'), 'strict-input')
        changed = copy.deepcopy(other); changed['asset']['id'] = 'different-asset'
        self.assertNotEqual(a.replace(doc), b.replace(changed))
        changed = copy.deepcopy(other); changed['relations'][0]['to'] = 'unmapped-entry'
        self.assertNotEqual(a.replace(doc), b.replace(changed))
        changed = copy.deepcopy(other); changed['history']['entries'].append(changed['history']['entries'][0])
        self.assertNotEqual(a.replace(doc), b.replace(changed))

    def test_source_order_is_not_identity(self):
        ids, doc, payloads, sources = self.oracle('A')
        original = sources['strict-root']
        with zipfile.ZipFile(io.BytesIO(original)) as archive:
            reordered = archive_bytes([(name, archive.read(name)) for name in reversed(archive.namelist())])
        other = ArchiveIDs(); other.add(doc, payloads, {'strict-root': reordered})
        ids.equivalent(other)
        self.assertEqual(ids.by_id, other.by_id)

    def test_missing_ambiguous_and_reused_ids_fail(self):
        for fault in ('missing-name', 'missing-hash', 'dangling-file', 'dangling-object', 'reused-id', 'reused-source', 'unmapped-nested'):
            doc, payloads, sources = archive_document('A')
            entries = doc['inputs'][0]['entries']
            if fault == 'missing-name': entries[0]['path'] = 'missing.zip'
            if fault == 'missing-hash': doc['files'][0]['sha256'] = '0' * 64
            if fault == 'dangling-file': entries[1]['file_id'] = 'missing'
            if fault == 'dangling-object': entries[1]['object_id'] = 'missing'
            if fault == 'reused-id': entries[1]['id'] = entries[0]['id']
            if fault == 'reused-source': entries.append(dict(entries[1], id='another-entry'))
            if fault == 'unmapped-nested': doc['inputs'][0]['objects'][1]['parent_entry_id'] = 'missing'
            with self.subTest(fault=fault), self.assertRaises(AssertionError):
                ArchiveIDs().add(doc, payloads, sources)
        duplicate = archive_bytes([('same', b'data'), ('same', b'data')])
        with self.assertRaises(AssertionError): records(duplicate)

    def test_same_raw_name_with_different_bytes_is_matched_by_hash(self):
        doc, payloads, sources = archive_document('A')
        # Same length/name, distinct SHA: index/order cannot resolve this correctly.
        data = archive_bytes([('part.stl', b'solid inner'), ('part.stl', b'solid outer')])
        doc['inputs'][0]['objects'] = doc['inputs'][0]['objects'][:1]
        doc['inputs'][0]['entries'] = doc['inputs'][0]['entries'][1:]
        for entry in doc['inputs'][0]['entries']: entry['object_id'] = 'strict-root'
        a = ArchiveIDs(); a.add(doc, payloads, {'strict-root': data})
        changed = copy.deepcopy(doc)
        changed['inputs'][0]['entries'][0]['file_id'] = changed['inputs'][0]['entries'][1]['file_id']
        with self.assertRaises(AssertionError): ArchiveIDs().add(changed, payloads, {'strict-root': data})

    def test_id_mapping_cannot_silently_merge_two_records(self):
        ids = ArchiveIDs(); ids.bind('archive_file', ['identity'], 'one')
        with self.assertRaises(AssertionError): ids.bind('archive_file', ['other'], 'one')
        with self.assertRaises(AssertionError): ids.bind('archive_file', ['identity'], 'two')
        other = ArchiveIDs(); other.bind('archive_file', ['missing'], 'three')
        with self.assertRaises(AssertionError): ids.equivalent(other)

    def test_index_checks_raw_derivatives_and_keeps_other_columns(self):
        ids, doc, _, _ = self.oracle('A')
        doc['asset'].update(created_at='2026-11-28T01:00:00Z', modified_at='2026-11-28T02:00:00Z')
        raw = json.dumps(doc).encode('utf8')
        asset = {'manifest': doc, 'manifest_sha256': hashlib.sha256(raw).hexdigest(), 'zip_size': 100}
        row = dict(asset_id='strict-asset', manifest_json=raw.decode('utf8'),
                   manifest_sha256=asset['manifest_sha256'], zip_size='100',
                   created_at=doc['asset']['created_at'], modified_at=doc['asset']['modified_at'],
                   arbitrary_column='must survive')
        snapshot = {'assets': {'columns': list(row), 'rows': [row]},
                    'unrelated': {'columns': ['reference'], 'rows': [{'reference': 'file-A1'}]}}
        normalized = ids.replace(copy.deepcopy(doc))
        normalized['asset'].pop('created_at'); normalized['asset'].pop('modified_at')
        out = normalized_index(snapshot, {'strict-asset': asset}, ids, {'strict-asset': normalized})
        self.assertEqual(out['assets']['rows'][0]['arbitrary_column'], 'must survive')
        self.assertEqual(out['unrelated']['rows'][0]['reference'], ids.replace('file-A1'))
        self.assertEqual(snapshot['assets']['rows'][0]['zip_size'], '100')
        for column in ('manifest_json', 'manifest_sha256', 'zip_size', 'created_at', 'modified_at'):
            corrupt = copy.deepcopy(snapshot); corrupt['assets']['rows'][0][column] = '{}'
            with self.subTest(column=column), self.assertRaises(AssertionError):
                normalized_index(corrupt, {'strict-asset': asset}, ids, {'strict-asset': normalized})


class WriterOracleTests(unittest.TestCase):
    def setUp(self):
        self.window = (datetime(2026, 11, 28, tzinfo=timezone.utc), datetime(2026, 11, 29, tzinfo=timezone.utc))
        self.doc = {'asset': {'created_at': '2026-11-28T01:00:00Z', 'modified_at': '2026-11-28T02:00:00Z',
                              'metadata': {'created_at': 'opaque metadata'}},
                    'inputs': [{'imported_at': '2026-11-28T01:00:00Z'}],
                    'history': {'entries': [{'operation': 'asset_created', 'timestamp': '2026-11-28T01:00:00Z'},
                                            {'operation': 'file_add', 'timestamp': '2026-11-28T02:00:00Z'}]}}

    def test_only_typed_times_are_removed_and_document_is_unchanged(self):
        before = copy.deepcopy(self.doc)
        normalized = writer.timed_manifest(self.doc, self.window)
        self.assertEqual(before, self.doc)
        self.assertEqual(normalized['asset']['metadata']['created_at'], 'opaque metadata')
        changed = copy.deepcopy(self.doc)
        changed['asset']['metadata']['created_at'] = 'changed opaque data'
        self.assertNotEqual(normalized, writer.timed_manifest(changed, self.window))
        changed = copy.deepcopy(self.doc)
        changed['history']['entries'][0]['other_timestamp'] = 'unexpected'
        self.assertNotEqual(normalized, writer.timed_manifest(changed, self.window))

    def test_invalid_outside_and_inverted_times_are_rejected(self):
        for value in ('2026-11-28T01:00:00Z\n', '2026-11-28T01:00:00+00:00', '2026-11-27T01:00:00Z'):
            changed = copy.deepcopy(self.doc); changed['asset']['created_at'] = value
            with self.subTest(value=value), self.assertRaises(AssertionError):
                writer.timed_manifest(changed, self.window)
        changed = copy.deepcopy(self.doc); changed['asset']['created_at'] = '2026-11-28T03:00:00Z'
        with self.assertRaises(AssertionError): writer.timed_manifest(changed, self.window)
        changed = copy.deepcopy(self.doc); changed['history']['entries'].reverse()
        with self.assertRaises(AssertionError): writer.timed_manifest(changed, self.window)

    def test_history_order_and_duplicate_events_are_preserved_for_comparison(self):
        normalized = writer.timed_manifest(self.doc, self.window)
        changed = copy.deepcopy(self.doc)
        changed['history']['entries'].append(copy.deepcopy(changed['history']['entries'][-1]))
        self.assertNotEqual(normalized, writer.timed_manifest(changed, self.window))
        changed = copy.deepcopy(self.doc)
        for entry in changed['history']['entries']: entry['timestamp'] = '2026-11-28T01:00:00Z'
        changed['history']['entries'].reverse()
        self.assertNotEqual(normalized, writer.timed_manifest(changed, self.window))


if __name__ == '__main__':
    unittest.main(verbosity=2)
