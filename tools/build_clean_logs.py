"""Clean only the generated logs of a full build's isolated CTest state."""
import os
from pathlib import Path
import re
import stat
import sys

ROOT = Path(__file__).resolve().parents[1]
NAME = re.compile(r"am-[0-9]{8}T[0-9]{6}Z-[0-9]+(?:\.[0-9]+)?\.jsonl")


def clean(preset):
    if not re.fullmatch(r"(?:win|linux)-[a-z-]+", preset):
        raise ValueError("Invalid build preset")
    folder = ROOT / "build" / preset / "test-state" / ("AM" if os.name == "nt" else "am") / "logs"
    if not folder.is_dir() or folder.resolve() != folder:
        return
    with os.scandir(folder) as entries:
        for entry in entries:
            if not NAME.fullmatch(entry.name) or not entry.is_file(follow_symlinks=False):
                continue
            try:
                info = entry.stat(follow_symlinks=False)
                if getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
                    continue
                marker = folder / (entry.name.split(".", 1)[0] + ".jsonl.lock")
                if not marker.exists():
                    os.unlink(entry.path)
            except (FileNotFoundError, PermissionError):
                continue


if __name__ == "__main__":
    clean(sys.argv[1])
