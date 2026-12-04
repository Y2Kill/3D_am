"""Test B1: zero-shot tags from previews with SigLIP2 (transformers, GPU).

usage: python siglip_tags.py
HF_HOME defaults to _models/hf (ignored); first run downloads ~1.5 GB, then HF_HUB_OFFLINE=1 works.
"""
import json, os, time
from pathlib import Path

os.environ.setdefault("HF_HOME", str(Path(__file__).parent / "_models" / "hf"))

import torch
from PIL import Image
from transformers import AutoModel, AutoProcessor

from common import DATA, OUT, load_gold, load_manifest, write_jsonl

MODEL = "google/siglip2-base-patch16-224"
KIND_PROMPTS = {
    "miniature": "a small tabletop wargaming miniature figure",
    "statue": "a large display statue figure of a character",
    "bust": "a bust sculpture of a head and shoulders",
    "cosplay_prop": "a wearable cosplay helmet",
    "terrain": "tabletop terrain scenery, a building or furniture",
    "vehicle": "a vehicle, tank or robot war machine",
}
NSFW_PROMPTS = ["a nude figure with exposed breasts", "a fully clothed or armored figure"]
TAGS = ["orc", "space marine", "soldier with rifle", "robot mech", "dragon", "skeleton", "wizard",
        "woman", "man", "animal", "monster", "knight", "building", "unpainted grey 3D render",
        "painted miniature photo", "collage of several images"]


def feats(o):
    """transformers 5 returns an output object; older versions a tensor."""
    return o if torch.is_tensor(o) else o.pooler_output


def main() -> None:
    dev = os.environ.get("S8_DEVICE", "cuda" if torch.cuda.is_available() else "cpu")
    dtype = torch.float16 if dev == "cuda" else torch.float32
    t0 = time.perf_counter()
    model = AutoModel.from_pretrained(MODEL, torch_dtype=dtype).to(dev).eval()
    proc = AutoProcessor.from_pretrained(MODEL)
    load_s = time.perf_counter() - t0
    texts = list(KIND_PROMPTS.values()) + NSFW_PROMPTS + [f"a photo of {t}" for t in TAGS]
    with torch.no_grad():
        ti = proc(text=texts, padding="max_length", max_length=64, return_tensors="pt").to(dev)
        tf = feats(model.get_text_features(**ti))
        tf = tf / tf.norm(dim=-1, keepdim=True)

    rows, gold = load_manifest(), load_gold()
    out, t1 = [], time.perf_counter()
    for r in rows:
        img = Image.open(DATA / "previews" / f"{r['id']:03d}.jpg").convert("RGB")
        with torch.no_grad():
            ii = proc(images=img, return_tensors="pt").to(dev)
            ii["pixel_values"] = ii["pixel_values"].to(dtype)
            f = feats(model.get_image_features(**ii))
            f = f / f.norm(dim=-1, keepdim=True)
            logits = (f @ tf.T) * model.logit_scale.exp() + model.logit_bias
            probs = torch.sigmoid(logits)[0].float().cpu().tolist()
        nk = len(KIND_PROMPTS)
        kind = list(KIND_PROMPTS)[max(range(nk), key=lambda i: probs[i])]
        nsfw = probs[nk] > probs[nk + 1]
        tag_p = probs[nk + 2:]
        tags = [t for t, p in sorted(zip(TAGS, tag_p), key=lambda x: -x[1])[:4]]
        rec = {"id": r["id"], "kind": kind, "nsfw": nsfw, "tags": tags}
        g = gold.get(r["id"])
        if g:
            rec["score"] = {k: g[k] == rec[k] for k in ("kind", "nsfw") if g[k] != "?"}
        out.append(rec)
    per_img = (time.perf_counter() - t1) / len(rows)
    write_jsonl(OUT / "siglip.jsonl", out)
    sc = [s for r in out for s in r.get("score", {}).items()]
    for k in ("kind", "nsfw"):
        v = [ok for kk, ok in sc if kk == k]
        print(f"{k}: {sum(v)}/{len(v)}")
    print(json.dumps({"load_s": round(load_s, 1), "sec_per_image": round(per_img, 3),
                      "device": dev, "torch_threads": torch.get_num_threads(),
                      "vram_peak_gb": round(torch.cuda.max_memory_allocated() / 2**30, 2) if dev == "cuda" else None}))


if __name__ == "__main__":
    main()
