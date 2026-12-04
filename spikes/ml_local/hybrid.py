"""Hybrid pipeline score: rules for scales/presupported/nsfw, a text LLM for subject/studio/franchise,
an image model for kind. Combines existing run outputs; scores dev and holdout gold separately.

usage: python hybrid.py <meta_llm.jsonl> [--kind <siglip.jsonl|vision_*.jsonl>]...
"""
import json, sys
from collections import defaultdict
from pathlib import Path

from common import OUT, load_gold, load_manifest
from meta import score
from rules import extract

RULE_F = ("scales", "presupported", "nsfw")
LLM_F = ("subject", "studio", "franchise")


def read(path: str) -> dict[int, dict]:
    rows = {}
    for line in open(path, encoding="utf-8"):
        j = json.loads(line)
        rows[j["id"]] = j.get("pred", j)  # siglip rows keep fields at top level
    return rows


def main(meta_path: str, kind_paths: list[str]) -> None:
    manifest = {r["id"]: r for r in load_manifest()}
    llm = read(meta_path)
    kinds = {Path(p).stem: read(p) for p in kind_paths}
    summary = {}
    for split in ("dev", "holdout"):
        gold = load_gold(split)
        acc = defaultdict(list)
        for i, g in gold.items():
            if i not in llm or "error" in llm[i]:
                continue
            rules = extract(manifest[i])
            for src, pred in (("rules", rules), ("llm", llm[i])):
                for f, ok in score(g, pred).items():
                    if src == "llm" or f in RULE_F:
                        acc[f"{src}.{f}"].append(ok)
            for name, rows in kinds.items():
                if i in rows and g["kind"] != "?":
                    acc[f"{name}.kind"].append(rows[i].get("kind") == g["kind"])
            hyb = {**{f: llm[i].get(f) for f in LLM_F}, **rules, "kind": llm[i].get("kind")}
            for f, ok in score(g, hyb).items():
                acc[f"hybrid_llmkind.{f}"].append(ok)
            for name, rows in kinds.items():  # same hybrid, kind taken from the image model
                if i in rows:
                    for f, ok in score(g, {**hyb, "kind": rows[i].get("kind")}).items():
                        acc[f"hybrid_{name}.{f}"].append(ok)
        res = {k: f"{sum(v)}/{len(v)}" for k, v in sorted(acc.items())}

        def group(prefix: str, fields) -> str:
            v = [x for f in fields for x in acc.get(f"{prefix}.{f}", [])]
            return f"{sum(v)}/{len(v)} ({100 * sum(v) / max(1, len(v)):.0f}%)"

        res["_groups"] = {
            "rules: scales+presupported+nsfw": group("rules", RULE_F),
            "llm: scales+presupported+nsfw": group("llm", RULE_F),
            "llm: subject+studio+franchise": group("llm", LLM_F),
            "llm: kind": group("llm", ["kind"]),
            **{f"{n}: kind": group(n, ["kind"]) for n in kinds},
            "llm only, all fields": group("llm", RULE_F + LLM_F + ("kind",)),
            "hybrid (rules + llm), all fields": group("hybrid_llmkind", RULE_F + LLM_F + ("kind",)),
            **{f"hybrid, kind from {n}": group(f"hybrid_{n}", RULE_F + LLM_F + ("kind",)) for n in kinds},
        }
        summary[split] = res
        print(f"== {split} (n={len(gold)})")
        for k, v in res["_groups"].items():
            print(f"  {k:40s} {v}")
    tag = Path(meta_path).stem.removeprefix("meta_")
    (OUT / f"hybrid_{tag}.json").write_text(json.dumps(summary, ensure_ascii=False, indent=1), encoding="utf-8")


if __name__ == "__main__":
    args = sys.argv[1:]
    kp = [args[i + 1] for i, a in enumerate(args) if a == "--kind"]
    main(args[0], kp)
