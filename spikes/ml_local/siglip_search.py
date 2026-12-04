"""Test C3: text -> preview search with SigLIP2 (no file names), plus rank fusion with C2.

Variants: Russian query as is; English keywords from an nlq_*.jsonl run (if given);
reciprocal-rank fusion of the SigLIP ranking with the FTS ranking of that same run.
usage: python siglip_search.py [nlq_<model>.jsonl]
"""
import json, os, sys, time
from pathlib import Path

os.environ.setdefault("HF_HOME", str(Path(__file__).parent / "_models" / "hf"))

import torch
from PIL import Image
from transformers import AutoModel, AutoProcessor

from common import DATA, OUT, load_manifest
from nlq import evaluate
from search import QUERIES
from siglip_tags import MODEL, feats


def rrf(*rankings: list[int], k: int = 60) -> list[int]:
    score: dict[int, float] = {}
    for r in rankings:
        for pos, i in enumerate(r):
            score[i] = score.get(i, 0.0) + 1.0 / (k + pos + 1)
    return sorted(score, key=lambda i: -score[i])


def main(nlq_path: str | None) -> None:
    dev = os.environ.get("S8_DEVICE", "cuda" if torch.cuda.is_available() else "cpu")
    dtype = torch.float16 if dev == "cuda" else torch.float32
    model = AutoModel.from_pretrained(MODEL, torch_dtype=dtype).to(dev).eval()
    proc = AutoProcessor.from_pretrained(MODEL)
    rows = load_manifest()
    ids = [r["id"] for r in rows]
    t0 = time.perf_counter()
    with torch.no_grad():
        imgs = []
        for r in rows:
            ii = proc(images=Image.open(DATA / "previews" / f"{r['id']:03d}.jpg").convert("RGB"),
                      return_tensors="pt").to(dev)
            ii["pixel_values"] = ii["pixel_values"].to(dtype)
            f = feats(model.get_image_features(**ii))
            imgs.append(f / f.norm(dim=-1, keepdim=True))
        I = torch.cat(imgs)
    t_index = time.perf_counter() - t0

    def search(texts: dict[str, str]) -> dict[str, list[int]]:
        with torch.no_grad():
            ti = proc(text=list(texts.values()), padding="max_length", max_length=64,
                      return_tensors="pt").to(dev)
            T = feats(model.get_text_features(**ti))
            T = T / T.norm(dim=-1, keepdim=True)
        sims = (T @ I.T).float().cpu()
        return {q: [ids[j] for j in sims[n].argsort(descending=True)[:20].tolist()]
                for n, q in enumerate(texts)}

    summary = [evaluate("siglip_ru", search({q: q for q in QUERIES}))]
    if nlq_path:
        runs = {j["query"]: j for j in map(json.loads, open(nlq_path, encoding="utf-8"))}
        en = {q: "a 3D model of " + ", ".join(runs[q]["pred"].get("keywords", [])[:6]) for q in QUERIES}
        sig_en = search(en)
        summary.append(evaluate("siglip_llm_keywords_en", sig_en))
        summary.append(evaluate("fts_llm_keywords (from nlq)", {q: runs[q]["ranked"] for q in QUERIES}))
        summary.append(evaluate("rrf(fts, siglip_en)", {q: rrf(runs[q]["ranked"], sig_en[q]) for q in QUERIES}))
    info = {"device": dev, "index_sec_per_image": round(t_index / len(rows), 3), "source": nlq_path and Path(nlq_path).name}
    print(json.dumps(info))
    tag = Path(nlq_path).stem.removeprefix("nlq_") if nlq_path else "plain"
    (OUT / f"siglip_search_{tag}.json").write_text(json.dumps({"info": info, "results": summary},
                                                              ensure_ascii=False, indent=1), encoding="utf-8")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else None)
