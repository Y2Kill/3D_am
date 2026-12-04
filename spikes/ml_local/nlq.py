"""Test C2: natural-language query -> structured query (LLM) -> full-text search (SQLite FTS5).

The LLM only rewrites the Russian query into English keywords/synonyms and optional filters
(ТЗ §11.5.2 b); ranking is plain BM25 over file names, as the catalogue itself would do.
usage: python nlq.py <lms_model_key>      -> _out/nlq_<model>.jsonl (per-query ranking)
"""
import json, re, sqlite3, sys, time

from common import OUT, asset_text, chat, load_manifest, write_jsonl
from meta import KINDS
from search import QUERIES

SCHEMA = {
    "type": "object",
    "properties": {
        "keywords": {"type": "array", "items": {"type": "string"}},
        "kind": {"type": ["string", "null"], "enum": KINDS + [None]},
        "presupported": {"type": ["boolean", "null"]},
    },
    "required": ["keywords", "kind", "presupported"],
    "additionalProperties": False,
}
SYSTEM = """You turn a user's search request (often in Russian) for a catalogue of 3D-printable model packs
into a keyword query over ENGLISH file and folder names. Return JSON:
- keywords: 4-12 short English search terms: the literal translation, singular forms, synonyms,
  hobby jargon, and specific names of factions/units/characters the request clearly implies
  (e.g. a faction name -> its known unit names). No generic words that match almost anything ("model", "stl", "3d", "unit", "warrior",
  "soldier", "armor", "battle") unless they are the subject itself.
- kind: miniature, statue, bust, cosplay_prop, terrain, vehicle, other, or null if not implied.
- presupported: true/false only if the request says so, else null."""


def fts_query(words: list[str]) -> str:
    toks = {t.lower() for w in words for t in re.findall(r"[A-Za-z0-9]+", w) if len(t) > 2}
    return " OR ".join(f'"{t}"' for t in sorted(toks)) or '""'  # porter stemming, no greedy prefixes


def build_index(rows: list[dict]) -> sqlite3.Connection:
    db = sqlite3.connect(":memory:")
    db.execute("CREATE VIRTUAL TABLE docs USING fts5(id UNINDEXED, body, tokenize='porter unicode61')")
    for r in rows:  # split CamelCase and snake_case so 'OrcPeon' matches 'orc'
        body = re.sub(r"([a-z])([A-Z])", r"\1 \2", asset_text(r, 60)).replace("_", " ")
        db.execute("INSERT INTO docs VALUES (?, ?)", (r["id"], body))
    return db


def rank(db: sqlite3.Connection, q: str, k: int = 10) -> list[int]:
    try:
        return [int(i) for (i,) in db.execute(
            "SELECT id FROM docs WHERE docs MATCH ? ORDER BY bm25(docs) LIMIT ?", (q, k))]
    except sqlite3.OperationalError:
        return []


def evaluate(name: str, ranked: dict[str, list[int]]) -> dict:
    recalls, hits = [], []
    for q, rel in QUERIES.items():
        top = ranked.get(q, [])[:5]
        k = min(5, len(rel))
        recalls.append(len(set(top[:k]) & rel) / k)
        hits.append(bool(top) and top[0] in rel)
        print(f"  {q:32s} top5={top}  R@{k}={recalls[-1]:.2f}")
    res = {"variant": name, "mean_recall": round(sum(recalls) / len(recalls), 2),
           "hit_at_1": f"{sum(hits)}/{len(hits)}"}
    print(json.dumps(res, ensure_ascii=False))
    return res


def main(model: str) -> None:
    db = build_index(load_manifest())
    extra = {"reasoning_effort": "none"} if ("nemotron" in model or "qwen3.5" in model) else None
    out, raw, llm = [], {}, {}
    for q in QUERIES:
        raw[q] = rank(db, fts_query([q]))  # baseline: Russian words straight into FTS (expected ~0)
        try:
            content, st = chat(model, [{"role": "system", "content": SYSTEM}, {"role": "user", "content": q}],
                               SCHEMA, max_tokens=200, extra=extra)
            pred = json.loads(content)
        except Exception as e:
            pred, st = {"keywords": [], "error": str(e)[:200]}, {"sec": None}
        fq = fts_query(pred.get("keywords", []))
        llm[q] = rank(db, fq)
        out.append({"query": q, "pred": pred, "fts": fq, "ranked": llm[q], **st})
        print(f"{st.get('sec')}s {q} -> {pred.get('keywords')}", flush=True)
    write_jsonl(OUT / f"nlq_{model.replace('/', '_')}.jsonl", out)
    summary = [evaluate("fts_raw_russian", raw), evaluate(f"llm_keywords+fts ({model})", llm)]
    secs = [r["sec"] for r in out if r.get("sec")]
    summary[-1]["median_llm_sec"] = sorted(secs)[len(secs) // 2] if secs else None
    (OUT / f"nlq_{model.replace('/', '_')}_summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=1),
                                                                     encoding="utf-8")


if __name__ == "__main__":
    t0 = time.perf_counter()
    main(sys.argv[1])
    print(f"total {time.perf_counter() - t0:.1f}s")
