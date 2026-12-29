"""Compare live Qt source keys without rewriting the checked-in catalog."""
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

gui = Path(__file__).resolve().parents[2] / "src/application/gui"


def keys(path):
    result = set()
    for context in ET.parse(path).iterfind("context"):
        for msg in context.iterfind("message"):
            key = (context.findtext("name"), msg.findtext("source"), msg.findtext("comment"))
            if msg.find("translation").get("type") in {"obsolete", "vanished"}:
                raise ValueError(f"Obsolete translation: {key}")
            result.add(key)
    return result


with tempfile.TemporaryDirectory(dir=sys.argv[2]) as tmp:
    live = Path(tmp) / "live_en.ts"
    subprocess.run([sys.argv[1], str(gui), "-extensions", "cpp,hpp", "-locations", "none",
                    "-ts", str(live)], check=True)
    expected, actual = keys(live), keys(gui / "i18n/am_gui_en.ts")
    if expected != actual or not expected:
        raise SystemExit(f"Missing: {expected - actual}, stale: {actual - expected}")
    print(f"K-134: {len(actual)} current messages")
