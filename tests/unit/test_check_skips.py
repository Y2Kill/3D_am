"""Independent regression tests for the CI skip gate (K-123)."""
import importlib.util
from pathlib import Path
import tempfile
import unittest
import xml.etree.ElementTree as ET
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'support'))
import scratch


ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('check_skips', ROOT / 'tools/ci/check_skips.py')
gate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gate)


class SkipGateTests(unittest.TestCase):
    def setUp(self):
        cache = ROOT / '.cache/t037/skip-selftest'
        cache.mkdir(parents=True, exist_ok=True)
        area = scratch.fresh(self, cache)
        self.path = area / 'junit.xml'
        self.messages = []
        self.rules = [{'job': 'linux-cli', 'test': 'known', 'reason': 'Windows API only'}]

    def run_gate(self, xml):
        self.path.write_text(xml, encoding='utf8')
        return gate.check('linux-cli', [self.path], self.rules, self.messages.append)

    def test_allowed_status_and_element(self):
        for body in ('<testcase name="known" status="notrun"/>',
                     '<testcase name="known"><skipped message="platform"/></testcase>'):
            with self.subTest(body=body):
                self.assertEqual(self.run_gate('<testsuite>' + body + '</testsuite>'), 0)

    def test_unexpected_skip_includes_name_and_output(self):
        self.assertEqual(self.run_gate('<testsuite><testcase name="new" status="notrun">'
                                      '<system-out>missing privilege</system-out></testcase></testsuite>'), 1)
        self.assertTrue(any('new' in m and 'missing privilege' in m for m in self.messages))

    def test_disappeared_skip_warns_without_failing(self):
        self.assertEqual(self.run_gate('<testsuite><testcase name="known"/></testsuite>'), 0)
        self.assertTrue(any(m.startswith('::warning::') for m in self.messages))

    def test_broken_xml_empty_report_and_bad_rules_fail(self):
        for xml, error in (('<testsuite>', ET.ParseError), ('<testsuite/>', ValueError),
                           ('<not-junit/>', ValueError)):
            with self.subTest(xml=xml), self.assertRaises(error):
                self.run_gate(xml)
        self.rules[0]['reason'] = ''
        with self.assertRaises(ValueError):
            self.run_gate('<testsuite><testcase name="known"/></testsuite>')


if __name__ == '__main__':
    unittest.main(verbosity=2)
