"""Cross-check Qt construction sites and the live acceptance tour."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
GUI = ROOT / "src/application/gui"
# Match construction as well as titles (a dialog can have no title or share one).
SITE = re.compile(
    r'\b(?:setWindowTitle|addPanel|addTab|pages->addWidget|(?<== )page)\s*\('
    r'|\bpublic\s+Q(?:Dialog|MainWindow|Wizard|DockWidget)\b'
    r'|\b(?:new\s+Q(?:\w*Dialog|MessageBox|MainWindow|Wizard|DockWidget)\b'
    r'|Q(?:\w*Dialog|MessageBox|MainWindow|Wizard|DockWidget)\s+\w+\s*[(;{]'
    r'|Q\w*Dialog::get\w+|QMessageBox::(?:question|warning|critical|information|about)\b)'
    r'|\b(?:setContextMenuPolicy|bindContextMenu)\s*\(|\bcontextMenuEvent\b|new QMenu\('
    r'|\brules::(?:ask|requestName)\(|\brules::Question\s+\w+\(|new rules::Question\('
    r'|\bQt::Window\b|\bsetWindowFlags?\('
)


def sites():
    for path in sorted(GUI.rglob("*")):
        if path.suffix not in {".cpp", ".hpp", ".h", ".cc", ".cxx"}:
            continue
        for line in path.read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if not line.startswith("//") and SITE.search(line):
                yield f"{path.name} {line}"


def inventory():
    from collections import Counter
    rows = [s.split("\t", 1) for s in Path(__file__).with_suffix(".tsv").read_text(encoding="utf-8").splitlines()]
    actual = Counter(sites())
    expected = Counter(site for _, site in rows)
    if actual != expected:
        raise SystemExit(f"Update the tour and screens.tsv. New: {actual-expected}, stale: {expected-actual}")
    return {key for key, _ in rows}


def exceptions(keys):
    reasons = {}
    for row in Path(__file__).with_name("screen_exceptions.tsv").read_text(encoding="utf-8").splitlines():
        key, reason = row.split("\t")
        if key in reasons or key not in keys or not reason.strip():
            raise SystemExit(f"Invalid exception: {row}")
        reasons[key] = reason
    return reasons


def capture(build, folder, keys, theme, scales):
    import json
    import os
    import subprocess

    profiles = {theme + str(round(scale * 100)): scale for scale in scales}
    for profile in profiles:
        directory = folder / profile
        directory.mkdir(parents=True, exist_ok=True)
        (directory / "frames.json").unlink(missing_ok=True)
    env = dict(os.environ, AM_T077_ALBUM=theme)
    env.pop("AM_LARGE_FONT", None)
    suffixes = ["" if factor == 1 else "_" + re.escape(str(factor)) for factor in scales]
    pattern = "^gui_screenTour(" + "|".join(suffixes[1:]) + ")?$" if len(scales) > 1 else "^gui_screenTour$"
    subprocess.run(["ctest", "--test-dir", str(build), "-R", pattern, "-j", "2",
                    "--no-tests=error", "--output-on-failure"], env=env, check=True)
    for profile, scale in profiles.items():
        directory = folder / profile
        frames = json.loads((directory / "frames.json").read_text(encoding="utf-8"))
        missing = keys - {item["screen"] for item in frames}
        if missing:
            raise SystemExit(f"{profile}: missing screens {sorted(missing)}")
        for item in frames:
            path = folder / item["image"]
            if path.parent != directory or item["scale"] != scale or item["dark"] != (theme == "dark"):
                raise SystemExit(f"Wrong profile: {item}")
            with path.open("rb") as image:
                if image.read(8) != b"\x89PNG\r\n\x1a\n":
                    raise SystemExit(f"Invalid screenshot: {path}")
            yield item


def render(folder, frames, reasons):
    from collections import Counter, defaultdict
    from html import escape
    groups = defaultdict(list)
    for item in frames:
        groups[item["screen"]].append(item)
    totals = Counter(h.split(":")[0] for item in frames for h in item["hints"])
    screens = sorted(groups, key=str.casefold)
    html = ["""<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>M5 · Screen review</title>
<style>
body{margin:0 auto;max-width:108rem;background:#f1f3f5;color:#192631;font:16px/1.5 system-ui}
header,section,details{padding:1rem 3%}h1,h2,h3{margin:.4rem 0}a{color:#155c83}
nav{columns:14rem}nav a{display:block}section{border-top:1px solid #becbd4}
.pair{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:1rem;align-items:start}
figure{margin:0 0 1rem;background:white;padding:.8rem;overflow-wrap:anywhere}
img{display:block;max-width:100%;height:auto;margin:0 auto .7rem}
figcaption{font-size:.9rem}ul{margin:.4rem 0;padding-left:1.3rem;color:#7f4111}
@media(max-width:44rem){.pair{grid-template-columns:1fr}}
</style><header id="top"><h1>M5 · Screen review</h1>""",
            f"<p>{len(screens)} views · {len(frames)} images · {len(reasons)} exclusions. "
            "Open any image at full resolution. Dimensions are logical pixels. "
            "Menus use their fixed popup size. Layout warnings are hypotheses.</p>",
            "<p>" + " · ".join(f"{escape(k)} ({n})" for k, n in sorted(totals.items())) + "</p>",
            '<nav>' + ''.join(f'<a href="#s{i}">{escape(k)}</a>' for i, k in enumerate(screens)) + '</nav></header>',
            '<details><summary>Exclusions</summary><ul>']
    html.extend(f"<li>{escape(k)} — {escape(v)}</li>" for k, v in reasons.items())
    html.append("</ul></details>")
    for i, key in enumerate(screens):
        html.append(f'<section id="s{i}"><a href="#top">Index ↑</a><h2>{escape(key)}</h2>')
        pairs = defaultdict(list)
        for item in groups[key]:
            pairs[item["state"], item["size"], item["scale"]].append(item)
        for (state, size, scale), pair in pairs.items():
            expected = [False, True] if scale in (1, 1.5) else [False]
            if [f["dark"] for f in pair] != expected:
                raise SystemExit(f"Unpaired view: {key} {state} {size} {scale}")
            html.append(f'<h3>{escape(state)} · {escape(size)} · {scale:.0%}</h3><div class="pair">')
            for f in pair:
                src = escape(f["image"])
                title = escape(f'{key} · {state} · {size} · {f["width"]} × {f["height"]} · '
                               f'{"dark" if f["dark"] else "light"} · {scale:.0%}')
                html.append(f'<figure><a href="{src}"><img loading="lazy" src="{src}" alt="{title}"></a>'
                            f'<figcaption>{title}</figcaption>')
                if f["hints"]:
                    html.append("<ul>" + "".join(f"<li>{escape(h)}</li>" for h in f["hints"]) + "</ul>")
                html.append("</figure>")
            html.append("</div>")
        html.append("</section>")
    html.append("</html>")
    index = folder / "index.html"
    index.write_text("\n".join(html), encoding="utf-8")
    print(index, len(frames), "screenshots", totals)


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument("--album", type=Path, metavar="BUILD_DIR", help="capture the full album from a GUI build")
    args = parser.parse_args()
    keys = inventory()
    reasons = exceptions(keys)
    print(sorted(keys))
    if args.album:
        cache = (args.album / "CMakeCache.txt").read_text(encoding="utf-8")
        match = re.search(r"^AM_GUI_TEST_CACHE:PATH=(.+)$", cache, re.MULTILINE)
        folder = (Path(match[1]) if match else ROOT / ".cache") / "t077/album"
        required = keys - reasons.keys()
        dark = list(capture(args.album, folder, required, "dark", (1, 1.5)))
        frames = list(capture(args.album, folder, required, "light", (1, 1.25, 1.5, 2)))
        frames.extend(dark)
        render(folder, frames, reasons)
