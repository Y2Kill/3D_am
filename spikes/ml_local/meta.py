"""Test A: metadata extraction from folder/archive names with a local LLM (LM Studio).

usage: python meta.py <lms_model_key> [--all]
Writes _out/meta_<model>.jsonl; scores against gold.jsonl (40 assets).
"""
import json, re, sys

from common import OUT, asset_text, chat, load_gold, load_manifest, write_jsonl

KINDS = ["miniature", "statue", "bust", "cosplay_prop", "terrain", "vehicle", "other"]
SCHEMA = {
    "type": "object",
    "properties": {
        "studio": {"type": ["string", "null"]},
        "subject": {"type": "string"},
        "franchise": {"type": ["string", "null"]},
        "scales": {"type": "array", "items": {"type": "string"}},
        "presupported": {"type": "boolean"},
        "nsfw": {"type": "boolean"},
        "kind": {"type": "string", "enum": KINDS},
    },
    "required": ["studio", "subject", "franchise", "scales", "presupported", "nsfw", "kind"],
    "additionalProperties": False,
}
SYSTEM = """You catalogue 3D-printing model packs. From the folder name and archive file list, extract:
- studio: sculptor/studio/brand that made the model (not the Telegram channel or @uploader tag); null if unknown.
- subject: what the model is (character or object name), short.
- franchise: game/film/anime/tabletop universe it belongs to, if clear; null otherwise.
- scales: scales mentioned, normalized like "1/6", "1/72", "32mm", "75mm"; [] if none.
- presupported: true if a supported / pre-supported / PS / SUP version is included.
- nsfw: true if nude/adult content is indicated.
- kind: miniature (tabletop/wargame figure), statue (display figure), bust, cosplay_prop (wearable), terrain (scenery/buildings/props for tabletop), vehicle, other.
Answer with JSON only."""


def norm(s) -> set[str]:
    s = str(s).lower().replace("40k", "40000").replace("warhammer 40,000", "warhammer 40000")
    return {t for t in re.findall(r"[a-z0-9]+", s) if t not in {"the", "of", "and", "a", "in", "with", "x"}}


def text_match(gold, pred) -> bool:
    if pred in (None, ""):
        return False
    g, p = norm(gold), norm(pred)
    return bool(g) and len(g & p) / len(g) >= 0.5


def scale_norm(xs) -> set[str]:
    return {re.sub(r"[\s:]", "", str(x).lower()).replace("scale", "") for x in xs}


def score(gold: dict, pred: dict) -> dict[str, bool]:
    res = {}
    for f in ("studio", "subject", "franchise"):
        if gold[f] != "?":
            res[f] = text_match(gold[f], pred.get(f))
    if gold["scales"] != "?":
        res["scales"] = scale_norm(gold["scales"]) == scale_norm(pred.get("scales") or [])
    for f in ("presupported", "nsfw", "kind"):
        if gold[f] != "?":
            res[f] = gold[f] == pred.get(f)
    return res


def main(model: str, all_rows: bool) -> None:
    gold = load_gold()
    rows = [r for r in load_manifest() if all_rows or r["id"] in gold]
    extra = {"reasoning_effort": "none"} if ("nemotron" in model or "qwen3.5" in model) else None
    out = []
    for r in rows:
        msgs = [{"role": "system", "content": SYSTEM}, {"role": "user", "content": asset_text(r)}]
        try:
            content, st = chat(model, msgs, SCHEMA, max_tokens=300, extra=extra)
            pred = json.loads(content)
        except Exception as e:  # keep going, count as failure
            pred, st = {"error": str(e)[:200]}, {"sec": None}
        rec = {"id": r["id"], "pred": pred, **st}
        if r["id"] in gold:
            rec["score"] = score(gold[r["id"]], pred)
        out.append(rec)
        ok = sum(rec.get("score", {}).values()); n = len(rec.get("score", {}))
        print(f"{r['id']:3d} {st.get('sec')}s {ok}/{n} {json.dumps(pred, ensure_ascii=False)[:150]}", flush=True)
    write_jsonl(OUT / f"meta_{model.replace('/', '_')}.jsonl", out)


if __name__ == "__main__":
    main(sys.argv[1], "--all" in sys.argv)
