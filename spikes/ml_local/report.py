"""Summarize _out/*.jsonl: per-field accuracy and speed per model."""
import json, statistics
from collections import defaultdict

from common import OUT, load_gold
from meta import score

GOLD = load_gold()

for path in sorted(OUT.glob("*.jsonl")):
    rows = [json.loads(l) for l in open(path, encoding="utf-8")]
    if path.stem.startswith("meta_") and path.stem != "meta_rules":  # rescore with current gold
        for r in rows:
            if r["id"] in GOLD and "error" not in r["pred"]:
                r["score"] = score(GOLD[r["id"]], r["pred"])
    acc = defaultdict(list)
    for r in rows:
        for k, v in r.get("score", {}).items():
            acc[k].append(v)
    secs = [r["sec"] for r in rows if r.get("sec")]
    errs = sum(1 for r in rows if "error" in r.get("pred", {}))
    total = [v for vs in acc.values() for v in vs]
    fields = "  ".join(f"{k}={sum(v)}/{len(v)}" for k, v in acc.items())
    speed = f"median {statistics.median(secs):.2f}s" if secs else ""
    print(f"{path.stem:45s} total={sum(total)}/{len(total)} ({100*sum(total)/max(1,len(total)):.0f}%)  {speed}  err={errs}\n    {fields}")
