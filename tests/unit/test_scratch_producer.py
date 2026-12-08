"""T-057 (T-045 remark 3): an artifact producer must live inside scratch.runner.

Without a runner nothing publishes the artifact as ready on success, so it
would silently stay "failed" and leak a directory per run.
"""
import shutil
import sys
import unittest
import uuid
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/support'))
import scratch  # noqa: E402

WORK = ROOT / '.cache/t057-scratch-producer'


class ProducerTests(unittest.TestCase):
    def test_producer_outside_a_runner_is_refused_before_touching_the_disk(self):
        root = WORK / str(uuid.uuid4())
        with self.assertRaisesRegex(RuntimeError, 'scratch.runner'):
            scratch.ArtifactProducer(root, 'outside')
        self.assertFalse(root.exists())

    def test_producer_inside_a_runner_is_published_ready_on_success(self):
        root = WORK / str(uuid.uuid4())
        made = []

        @scratch.runner
        def produce():
            made.append(scratch.ArtifactProducer(root, 'inside'))
            return 0

        try:
            self.assertEqual(produce(), 0)
            self.assertTrue(made[0].finished)
            self.assertEqual(scratch.artifact_info(made[0].path)['state'], 'ready')
        finally:
            shutil.rmtree(root, ignore_errors=True)
            try:
                WORK.rmdir()  # only if empty: parallel runs may still use it
            except OSError:
                pass


if __name__ == '__main__':
    unittest.main()
