"""Baseline without ML: regex rules for scales / presupported / nsfw on the same 40 gold assets."""
import re

from common import OUT, asset_text, load_config, load_gold, load_manifest, write_jsonl
from meta import score

ADULT = tuple(load_config().get("adult_channel_prefixes", []))  # channels whose content is adult

SCALE = re.compile(r"(?<![\d.])(1[-_/:]\d{1,3})(?!\d)|(?<![\d.])(\d{2,3})\s?mm(?![a-z])", re.I)
SUPPORTED = re.compile(r"pre[-_ ]?support|presupport|(?<![a-z])supported|[-_ ]sup(?:\d|[-_. ]|$)|(?<![a-z])ps(?![a-z])", re.I)
UNSUPPORTED_ONLY = re.compile(r"no[-_ ]?supports?|unsupported|non[-_ ]supported", re.I)
NSFW = re.compile(r"nsfw|nude|naked|topless|futa|bplug|piercing", re.I)


def extract(row: dict) -> dict:
    text = asset_text(row, 400)
    scales = set()
    for m in SCALE.finditer(text):
        if m.group(1):
            scales.add(re.sub(r"[-_:]", "/", m.group(1)))
        elif int(m.group(2)) in (28, 32, 35, 54, 75, 100):  # common figure scales, not base sizes
            scales.add(m.group(2) + "mm")
    lines = text.splitlines()
    sup = any(SUPPORTED.search(l) and not UNSUPPORTED_ONLY.search(l) for l in lines)
    nsfw = bool(NSFW.search(text)) or row["channel"].startswith(ADULT)
    return {"scales": sorted(scales), "presupported": sup, "nsfw": nsfw}


def main() -> None:
    gold = load_gold()
    out = []
    for r in load_manifest():
        if r["id"] not in gold:
            continue
        pred = extract(r)
        g = {k: v for k, v in gold[r["id"]].items()}
        for f in ("studio", "subject", "franchise", "kind"):
            g[f] = "?"  # rules do not attempt these
        out.append({"id": r["id"], "pred": pred, "score": score(g, pred)})
    write_jsonl(OUT / "meta_rules.jsonl", out)


if __name__ == "__main__":
    main()
