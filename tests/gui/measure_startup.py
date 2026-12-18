"""T-070 startup timing. Supply the staged executable and a generated library."""
from pathlib import Path
import argparse
import json
import os
import re
import statistics
import subprocess
import tempfile
import tomllib

root = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("exe", type=Path)
parser.add_argument("library", type=Path)
parser.add_argument("--pairs", type=int, default=5)
args = parser.parse_args()
scratch = root / ".cache/t070"
library = args.library.resolve(strict=True)
if not library.is_relative_to(scratch.resolve()):
    parser.error("Expected a synthetic library in .cache/t070")
with (library / "am-library.toml").open("rb") as file:
    library_id = tomllib.load(file)["library_id"]
env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
samples = {}
for connected in (False, True):
    case = "library" if connected else "empty"
    for _ in range(args.pairs):
        with tempfile.TemporaryDirectory(dir=scratch) as tmp:
            config = Path(tmp)
            selected = library_id if connected else ""
            (config / "ui.toml").write_text(
                f'version = 1\ntheme = "system"\nworkspace = "Default"\nlibrary_id = "{selected}"\n',
                encoding="utf8")
            if connected:
                (config / "libraries.toml").write_text(
                    f'version = 1\nlibrary_id = "{library_id}"\npath = "{library.as_posix()}"\n', encoding="utf8")
            for run in ("first", "repeat"):
                result = subprocess.run([args.exe.resolve(), "--selftest", "--config-dir", config],
                                        env=env, cwd=scratch, capture_output=True, check=True, timeout=120)
                match = re.search(rb"show_us=(\d+) library_us=(-?\d+)", result.stdout)
                if not match or (int(match[2]) >= 0) != connected:
                    raise ValueError(result.stdout)
                for metric, value in zip(("show", "ready"), match.groups()):
                    if int(value) >= 0:
                        samples.setdefault(f"{case}.{run}.{metric}", []).append(int(value))
print(json.dumps({"samples_us": samples, "median_us": {k: statistics.median(v) for k, v in samples.items()}},
                 indent=2))
