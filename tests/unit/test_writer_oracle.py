"""Negative tests for the narrowly scoped Q-3 time normalization oracle."""
import copy
from datetime import datetime, timezone
import importlib.util
from pathlib import Path
import sys
import unittest

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('writer_process', Path(__file__).resolve().parents[1] / 'cli/test_writer_process.py')
writer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(writer)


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
