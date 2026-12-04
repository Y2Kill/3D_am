"""Shared helpers for the local-ML bench: data loading, LM Studio client, timing."""
import base64, json, os, time
from pathlib import Path

import requests

HERE = Path(__file__).parent
DATA = HERE / "_data"
OUT = Path(os.environ.get("S8_OUT", HERE / "_out"))  # separate dirs keep runs apart
LMS = os.environ.get("LMS_URL", "http://127.0.0.1:1234")
GOLD_FILES = {"dev": ["gold.jsonl"], "holdout": ["gold_holdout.jsonl"],
              "all": ["gold.jsonl", "gold_holdout.jsonl"]}


def load_config() -> dict:
    """Collection-specific settings (channel quotas, search queries) live outside git:
    S8_CONFIG or _data/config.json; see config.example.json for the shape."""
    path = Path(os.environ.get("S8_CONFIG", DATA / "config.json"))
    with open(path, encoding="utf-8") as f:
        return json.load(f)

JUNK = (".ds_store", "._", "thumbs.db", "desktop.ini")
IMG = (".jpg", ".jpeg", ".png", ".webp", ".gif", ".bmp")


def load_manifest() -> list[dict]:
    with open(DATA / "manifest.jsonl", encoding="utf-8") as f:
        rows = [json.loads(l) for l in f]
    limit = int(os.environ.get("S8_LIMIT", "0"))  # smoke tests only
    return rows[:limit] if limit else rows


def load_gold(which: str | None = None) -> dict[int, dict]:
    """Gold labels. S8_GOLD: dev (even ids, rules were tuned on it), holdout (odd ids), all."""
    which = which or os.environ.get("S8_GOLD", "dev")
    gold = {}
    for name in GOLD_FILES[which]:
        with open(HERE / name, encoding="utf-8") as f:
            gold.update({r["id"]: r for r in map(json.loads, f)})
    return gold


def asset_text(row: dict, max_lines: int = 45) -> str:
    """Compact text context: folder name, top-level files, de-duplicated archive tree."""
    def ok(p: str) -> bool:
        name = p.rsplit("/", 1)[-1].lower()
        return not name.startswith(JUNK) and name not in JUNK

    members = [m for m in row["archive_members"] if ok(m)]
    lines, seen_dirs, imgs = [], set(), 0
    for m in members:
        parts = m.split("/")
        for i in range(1, len(parts)):  # each directory once
            d = "/".join(parts[:i]) + "/"
            if d not in seen_dirs:
                seen_dirs.add(d)
                lines.append(d)
        if m.lower().endswith(IMG):
            imgs += 1
            if imgs > 2:
                continue
        lines.append(m)
    if len(lines) > max_lines:
        lines = lines[:max_lines] + [f"... (+{len(lines) - max_lines} more entries)"]
    return (f"Telegram channel folder: {row['channel']}\n"
            f"Asset folder: {row['folder']}\n"
            f"Files in folder: {', '.join(row['files'][:10])}\n"
            f"Archive contents ({row['archive_members_total']} entries):\n" + "\n".join(lines))


def chat(model: str, messages: list, schema: dict | None = None, max_tokens: int = 600,
         extra: dict | None = None, timeout: int = 900) -> tuple[str, dict]:
    """OpenAI-compatible call to LM Studio. Returns (content, stats)."""
    body = {"model": model, "messages": messages, "temperature": 0, "max_tokens": max_tokens}
    if schema:
        body["response_format"] = {"type": "json_schema",
                                   "json_schema": {"name": "out", "strict": True, "schema": schema}}
    body.update(extra or {})
    t0 = time.perf_counter()
    r = requests.post(f"{LMS}/v1/chat/completions", json=body, timeout=timeout)
    dt = time.perf_counter() - t0
    r.raise_for_status()
    j = r.json()
    usage = j.get("usage", {})
    stats = {"sec": round(dt, 2), "out_tokens": usage.get("completion_tokens"),
             "in_tokens": usage.get("prompt_tokens")}
    return j["choices"][0]["message"].get("content") or "", stats


def image_part(path: Path) -> dict:
    b64 = base64.b64encode(path.read_bytes()).decode()
    return {"type": "image_url", "image_url": {"url": f"data:image/jpeg;base64,{b64}"}}


def write_jsonl(path: Path, rows: list[dict]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        for r in rows:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")
