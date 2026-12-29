"""Operation selection preserves the scale runner's default measurement set."""
import importlib.util
from pathlib import Path
import unittest
from unittest.mock import patch
import sys

sys.dont_write_bytecode = True

spec = importlib.util.spec_from_file_location('run_scale', Path(__file__).resolve().parents[1] / 'performance/run_scale.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


class ScaleOperationsTests(unittest.TestCase):
    def test_default_is_the_existing_six_operations(self):
        with patch.object(runner, 'measured', return_value=({'seconds': 1, 'peak_memory_bytes': 1}, b'')) as measure:
            with patch.object(runner.sys, 'platform', 'win32'):
                result = runner.operations('am', 'library', 2, Path('.'))
            self.assertEqual(list(result), list(runner.KNOWN_OPERATIONS))
            self.assertEqual(measure.call_count, 12)

    def test_unknown_empty_and_partial_selection(self):
        for value in ('', 'unknown', 'info,', ',info'):
            with self.subTest(value=value), self.assertRaises(runner.argparse.ArgumentTypeError):
                runner.parse_operations(value)
        with patch.object(runner, 'measured', return_value=({'seconds': 1, 'peak_memory_bytes': 1}, b'')) as measure:
            result = runner.operations('am', 'library', 2, Path('.'), runner.parse_operations('version,info'))
            self.assertEqual(measure.call_count, 4)
            self.assertEqual(result['verify'], {'status': 'not_requested'})
            self.assertEqual(result['rebuild'], {'status': 'not_requested'})


if __name__ == '__main__':
    unittest.main(verbosity=2)
