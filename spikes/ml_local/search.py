"""Test C: semantic search in Russian over English file names (LM Studio embeddings).

usage: python search.py <embedding_model_key> [vision_jsonl_to_enrich_docs]
"""
import json, sys, time

import numpy as np
import requests

from common import LMS, asset_text, load_config, load_manifest

# Russian query -> relevant asset ids of the local sample; kept in the ignored config.
QUERIES = {q: set(ids) for q, ids in load_config()["search_queries"].items()}


def prefixes(model: str) -> tuple[str, str]:
    if "nomic" in model:
        return "search_query: ", "search_document: "
    if "qwen3-embedding" in model:
        return ("Instruct: Given a search query, retrieve matching 3D-printable model packs\nQuery: ", "")
    return "", ""


def embed(model: str, texts: list[str]) -> np.ndarray:
    r = requests.post(f"{LMS}/v1/embeddings", json={"model": model, "input": texts}, timeout=600)
    r.raise_for_status()
    v = np.array([d["embedding"] for d in r.json()["data"]], dtype=np.float32)
    return v / np.linalg.norm(v, axis=1, keepdims=True)


def main(model: str, enrich: str | None) -> None:
    rows = load_manifest()
    desc = {}
    if enrich:
        for l in open(enrich, encoding="utf-8"):
            j = json.loads(l)
            p = j["pred"]
            desc[j["id"]] = f"{p.get('subject', '')}. {', '.join(p.get('tags', []))}. {p.get('description_ru', '')}"
    qp, dp = prefixes(model)
    docs = [dp + asset_text(r, 12) + ("\nDescription: " + desc[r["id"]] if r["id"] in desc else "")
            for r in rows]
    t0 = time.perf_counter()
    D = np.concatenate([embed(model, docs[i:i + 16]) for i in range(0, len(docs), 16)])
    t_docs = time.perf_counter() - t0
    Q = embed(model, [qp + q for q in QUERIES])
    ids = np.array([r["id"] for r in rows])
    recalls, hits = [], []
    for (q, rel), qv in zip(QUERIES.items(), Q):
        top = ids[np.argsort(-(D @ qv))[:5]].tolist()
        k = min(5, len(rel))
        recalls.append(len(set(top[:k]) & rel) / k)
        hits.append(top[0] in rel)
        print(f"{q:32s} top5={top}  R@{k}={recalls[-1]:.2f}")
    print(json.dumps({"model": model, "enriched": bool(enrich), "mean_recall": round(float(np.mean(recalls)), 2),
                      "hit_at_1": f"{sum(hits)}/{len(hits)}", "sec_per_doc": round(t_docs / len(docs), 3)},
                     ensure_ascii=False))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
