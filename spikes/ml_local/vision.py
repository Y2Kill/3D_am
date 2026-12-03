"""Test B2: preview image -> structured JSON with a vision LLM in LM Studio.

usage: python vision.py <lms_model_key> [--with-text] [--gold-only]
--with-text also passes the folder/archive context (image + names together).
"""
import json, sys

from common import DATA, OUT, asset_text, chat, image_part, load_gold, load_manifest, write_jsonl
from meta import KINDS

SCHEMA = {
    "type": "object",
    "properties": {
        "kind": {"type": "string", "enum": KINDS},
        "nsfw": {"type": "boolean"},
        "subject": {"type": "string"},
        "tags": {"type": "array", "items": {"type": "string"}},
        "description_ru": {"type": "string"},
    },
    "required": ["kind", "nsfw", "subject", "tags", "description_ru"],
    "additionalProperties": False,
}
PROMPT = """This is a preview of a 3D-printable model pack. Return JSON:
kind: miniature (tabletop/wargame figure), statue (display figure), bust, cosplay_prop (wearable), terrain (scenery/buildings), vehicle, other;
nsfw: true if nudity is shown; subject: what/who is depicted, short;
tags: 5-8 short English tags (creature type, genre, style, pose, equipment);
description_ru: 1-2 sentences in Russian describing the model for a catalogue card."""


def main(model: str, with_text: bool, gold_only: bool) -> None:
    gold = load_gold()
    extra = {"reasoning_effort": "none"} if "qwen3.5" in model else None
    out = []
    for r in (r for r in load_manifest() if not gold_only or r["id"] in gold):
        text = PROMPT + ("\n\nFile context:\n" + asset_text(r, 25) if with_text else "")
        msgs = [{"role": "user", "content": [{"type": "text", "text": text},
                                             image_part(DATA / "previews" / f"{r['id']:03d}.jpg")]}]
        try:
            content, st = chat(model, msgs, SCHEMA, max_tokens=400, extra=extra)
            pred = json.loads(content)
        except Exception as e:
            pred, st = {"error": str(e)[:200]}, {"sec": None}
        rec = {"id": r["id"], "pred": pred, **st}
        g = gold.get(r["id"])
        if g:
            rec["score"] = {k: g[k] == pred.get(k) for k in ("kind", "nsfw") if g[k] != "?"}
        out.append(rec)
        print(f"{r['id']:3d} {st.get('sec')}s {json.dumps(pred, ensure_ascii=False)[:160]}", flush=True)
    tag = model.replace("/", "_") + ("_text" if with_text else "")
    write_jsonl(OUT / f"vision_{tag}.jsonl", out)


if __name__ == "__main__":
    main(sys.argv[1], "--with-text" in sys.argv, "--gold-only" in sys.argv)
