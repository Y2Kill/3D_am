"""Check local Markdown links, heading anchors and PNGs in the offline guide."""
from functools import cache
from pathlib import Path
import re
import sys
from urllib.parse import unquote, urlsplit

ROOT = Path(__file__).resolve().parents[2] / "docs/user"
GUI = ROOT / "gui"
LINK = re.compile(r'(!?)\[[^\]]*\]\(\s*(?:<([^>]+)>|([^\s)]+))(?:\s+"[^"]*")?\s*\)')
REFERENCE = re.compile(r'(!?)\[([^\]]+)\]\[([^\]]*)\]')
DEFINITION = re.compile(r'^\s*\[([^\]]+)\]:\s*<?([^>\s]+)>?')


@cache
def lines(path):
    result = []
    fence = None
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if fence:
            if line.strip().startswith(fence):
                fence = None
        elif match := re.match(r"^ {0,3}(`{3,}|~{3,})", line):
            fence = match[1]
        else:
            result.append((number, line))
    return result


@cache
def anchors(path):
    result = set()
    for _, line in lines(path):
        if match := re.match(r"^ {0,3}#{1,6}\s+(.+?)\s*#*\s*$", line):
            title = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", match[1])
            base = re.sub(r"[^\w -]", "", title.lower()).replace(" ", "-")
            name = base
            count = 0
            while name in result:
                count += 1
                name = f"{base}-{count}"
            result.add(name)
    return result


def check(path, target, image, base=ROOT):
    url = urlsplit(target)
    if not image and url.scheme in {"http", "https"} and url.hostname:
        return
    name = unquote(url.path)
    if url.scheme or url.netloc or url.query or name.startswith("/") or "\\" in name or ":" in name:
        raise ValueError("expected a relative path")
    # Resolve links in the same logical namespace as HelpWindow. A partial
    # translation can refer to an English page, image or the shared CLI guide.
    logical = ROOT / path.relative_to(base)
    dest = (logical.parent / name).resolve() if name else logical
    if dest.is_relative_to(GUI):
        local = base / dest.relative_to(ROOT)
        if local.is_file():
            dest = local.resolve()
    elif dest != ROOT / "cli.md":
        raise ValueError("path outside the shipped guide")
    if not dest.is_relative_to(ROOT) or not dest.is_file():
        raise ValueError("missing file or path outside help")
    if dest.suffix != (".png" if image else ".md"):
        raise ValueError("expected a PNG image or Markdown page")
    if path.name != "README.md" and dest.name in {"README.md", "build-gui.md"}:
        raise ValueError("developer page is not shipped")
    if image and not dest.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError("invalid PNG signature")
    if url.fragment and (image or unquote(url.fragment) not in anchors(dest)):
        raise ValueError("unknown anchor")


def main():
    errors = 0
    pages = [(ROOT, path) for path in sorted(GUI.rglob("*.md"))]
    if (ROOT, GUI / "index.md") not in pages:
        sys.exit("Missing gui/index.md")
    for guide in sorted(ROOT.glob("*/gui")):
        for page in sorted(guide.rglob("*.md")):
            pages.append((guide.parent, page))
    for base, path in pages:
        definitions = {m[1].casefold(): m[2] for _, line in lines(path) if (m := DEFINITION.match(line))}
        for number, line in lines(path):
            line = re.sub(r"`[^`]*`", "", line)
            links = [(m[1], m[2] or m[3]) for m in LINK.finditer(line)]
            links.extend((m[1], definitions.get((m[3] or m[2]).casefold())) for m in REFERENCE.finditer(line))
            for image, target in links:
                try:
                    if not target:
                        raise ValueError("undefined reference")
                    check(path, target, image, base)
                except (OSError, ValueError) as error:
                    print(f"{path.relative_to(ROOT)}:{number}: {target}: {error}", file=sys.stderr)
                    errors += 1
    print(f"Guide: {len(pages)} pages, {errors} link errors")
    return int(bool(errors))


if __name__ == "__main__":
    sys.exit(main())
