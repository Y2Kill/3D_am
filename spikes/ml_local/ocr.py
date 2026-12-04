"""Test B3: read text and logos printed on the preview with a vision LLM (local OCR substitute).

Scores studio (and presupported / scales when the image states them) against gold; also counts
assets where gold studio is unknown but the image names one (candidate fills for a human).
usage: python ocr.py <lms_vlm_key>   -> _out/ocr_<model>.jsonl, _out/ocr_<model>_summary.json
"""
import json, re, statistics, sys
from collections import defaultdict

from common import DATA, OUT, chat, image_part, load_gold, load_manifest, write_jsonl
from meta import scale_norm, text_match

SCHEMA = {
    "type": "object",
    "properties": {
        "texts": {"type": "array", "items": {"type": "string"}},
        "studio": {"type": ["string", "null"]},
        "release": {"type": ["string", "null"]},
        "presupported": {"type": ["boolean", "null"]},
        "scales": {"type": "array", "items": {"type": "string"}},
    },
    "required": ["texts", "studio", "release", "presupported", "scales"],
    "additionalProperties": False,
}
PROMPT = """This is a promotional preview of a 3D-printable model pack. Read ONLY text that is actually printed
in the image (titles, logos, watermarks, labels). Do not guess from the picture. Return JSON:
texts: every distinct text fragment you can read, verbatim;
studio: the creator/studio/brand name shown as a logo or credit (not a website domain alone, not the product title), else null;
release: release month/date if printed, else null;
presupported: true if the image says pre-supported/supported, false if it says unsupported only, else null;
scales: scales printed in the image, like "32mm", "75mm", "1/6"; [] if none."""


def studio_match(gold: str, pred) -> bool:
    """Logos drop spaces ('my3dprintforge') and add suffixes ('SANIX 3D'): also compare squashed."""
    if text_match(gold, pred):
        return True
    sq = lambda s: re.sub(r"[^a-z0-9]", "", str(s).lower())
    g, p = sq(gold), sq(pred or "")
    return bool(g and p) and (g in p or p in g) and min(len(g), len(p)) >= 4


def main(model: str) -> None:
    gold = load_gold()
    extra = {"reasoning_effort": "none"} if "qwen3.5" in model else None
    out, acc = [], defaultdict(list)
    for r in (r for r in load_manifest() if r["id"] in gold):
        msgs = [{"role": "user", "content": [{"type": "text", "text": PROMPT},
                                             image_part(DATA / "previews" / f"{r['id']:03d}.jpg")]}]
        try:
            content, st = chat(model, msgs, SCHEMA, max_tokens=300, extra=extra)
            pred = json.loads(content)
        except Exception as e:
            pred, st = {"error": str(e)[:200]}, {"sec": None}
        g = gold[r["id"]]
        sc = {}
        if "error" not in pred:
            if g["studio"] != "?":
                sc["studio_known"] = studio_match(g["studio"], pred.get("studio"))
            else:
                acc["studio_unknown_but_named"].append(bool(pred.get("studio")))
            if pred.get("presupported") is not None and g["presupported"] != "?":
                sc["presupported_when_stated"] = pred["presupported"] == g["presupported"]
            if pred.get("scales") and g["scales"] != "?":
                sc["scales_when_stated"] = scale_norm(pred["scales"]) <= scale_norm(g["scales"])
            acc["any_text"].append(bool(pred.get("texts")))
        for k, v in sc.items():
            acc[k].append(v)
        out.append({"id": r["id"], "pred": pred, "score": sc, **st})
        print(f"{r['id']:3d} {st.get('sec')}s {json.dumps(pred, ensure_ascii=False)[:150]}", flush=True)
    tag = model.replace("/", "_")
    write_jsonl(OUT / f"ocr_{tag}.jsonl", out)
    secs = [o["sec"] for o in out if o.get("sec")]
    summary = {k: f"{sum(v)}/{len(v)}" for k, v in acc.items()}
    summary["median_sec"] = round(statistics.median(secs), 2) if secs else None
    print(json.dumps(summary, ensure_ascii=False))
    (OUT / f"ocr_{tag}_summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=1), encoding="utf-8")


if __name__ == "__main__":
    main(sys.argv[1])
