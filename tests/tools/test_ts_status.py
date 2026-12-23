"""Exercise the translator CLI with several catalogs in one invocation."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
cmd = [sys.executable, "-I", root / "tools/i18n/ts_status.py"]
with tempfile.TemporaryDirectory(dir=root / ".cache") as tmp:
    full, partial, broken = [Path(tmp) / f"{name}.ts" for name in ("full", "partial", "broken")]
    xml = """<TS><context><name>Test</name>
    <message><source>old</source><translation type="vanished"/></message>
    <message><source>gone</source><translation type="obsolete"/></message>
    <message numerus="yes"><source>%n %1 {count}</source><translation>
    <numerusform>%1 %n {count}</numerusform><numerusform>{count} %n %1</numerusform>
    </translation></message></context></TS>"""
    full.write_text(xml, encoding="utf-8")
    partial.write_text(xml.replace("<translation>", '<translation type="unfinished">'), encoding="utf-8")
    broken.write_text(xml.replace("{count} %n %1", "{other} %2"), encoding="utf-8")
    subprocess.run([*cmd, full], check=True)
    result = subprocess.run([*cmd, partial, broken, full], capture_output=True, text=True)
    if result.returncode != 1 or not all(s in result.stdout for s in
            ("0/1", "unfinished:", "placeholders (form 2)", "{other}", "1/1", "full.ts")):
        raise SystemExit(result.stdout + result.stderr)
