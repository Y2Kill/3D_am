"""Check the supported drawing vocabulary and fail closed on new SVG features."""
from pathlib import Path
import re
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/icons"))
import generate


class Icons(unittest.TestCase):
    def test_unsupported(self):
        with tempfile.TemporaryDirectory(dir=ROOT / ".cache") as temp:
            file = Path(temp) / "unexpected.svg"
            for shape in ('<path d="M0 0 S1 2 3 4"/>', '<polygon/>'):
                file.write_text(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">{shape}</svg>')
                with self.assertRaisesRegex(ValueError, r"unexpected\.svg: unsupported"):
                    list(generate.geometry(file))

    def test_usage(self):
        names = {file.stem.title().replace("-", "") for file in generate.LUCIDE.glob("*.svg")}
        self.assertEqual(len(names), 41)
        used = set()
        for source in generate.GUI.glob("*.cpp"):
            text = source.read_text("utf8")
            if "icons.hpp" in text:
                used.update(re.findall(r"\bName::(\w+)", text))
        self.assertEqual(names, used)

    def test_relative_and_repeated(self):
        commands = list(generate.path("m1 2 3-1h2v3q1 2 3 4z"))
        self.assertEqual(commands, [("Move", 1, 2), ("Line", 4, 1), ("Line", 6, 1),
                                    ("Line", 6, 4), ("Quad", 7, 6, 9, 8), ("Close",)])
        arc, = generate.path("a2 2 0 1 0 2-2")
        self.assertEqual(arc[0], "Arc")
        self.assertAlmostEqual(arc[-1], 270)


if __name__ == "__main__":
    unittest.main()
