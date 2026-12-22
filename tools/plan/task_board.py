#!/usr/bin/env python3
"""Render docs/tasks/README.md as a single self-contained HTML task board.

The README on `main` is the only source of truth. Live statuses of tasks that
are being worked on come from the README on unmerged `codex/T-NNN` branches.
The queue order comes from the README "Порядок" chain.

Usage: python -I tools/plan/task_board.py [--out PATH]
Default output: <main checkout>/.cache/board/index.html (not tracked by git).
"""
from __future__ import annotations

import argparse
import datetime as dt
import html
import re
import subprocess
import sys
from pathlib import Path

GITHUB = "https://github.com/Y2Kill/3D_am/blob/main/docs/tasks/"
README = "docs/tasks/README.md"
ID_RE = re.compile(r"T-\d{3}")
STATUS_ORDER = ["in_progress", "review", "rework", "ready", "draft", "done"]
STATUS_LABEL = {
    "in_progress": "в работе", "review": "на приёмке", "rework": "доработка",
    "ready": "готова", "draft": "черновик", "done": "принята",
}


def git(root: Path, *args: str) -> str:
    r = subprocess.run(["git", "-C", str(root), *args], capture_output=True,
                       text=True, encoding="utf-8", errors="replace")
    return r.stdout if r.returncode == 0 else ""


def parse_status(cell: str) -> tuple[str, str]:
    cell = cell.strip()
    m = re.match(r"([a-z_]+)\s*(?:\((.*)\))?", cell)
    if not m:
        return "draft", ""
    status, extra = m.group(1), (m.group(2) or "")
    date = re.search(r"\d{4}-\d{2}-\d{2}", extra)
    return status, date.group(0) if date else ""


def parse_rows(text: str) -> list[dict]:
    rows = []
    for line in text.splitlines():
        if not line.startswith("| ") or line.startswith("| ID") or "T-NNN" in line:
            continue
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if len(cells) < 5 or not ID_RE.search(cells[0]):
            continue
        link = re.search(r"\[(T-\d{3})\]\(([^)]+)\)", cells[0])
        status, date = parse_status(cells[2])
        ids = ([link.group(1)] if link else
               expand_range(cells[0]))
        for tid in ids:
            rows.append({
                "id": tid, "file": link.group(2) if link else "",
                "title": cells[1], "status": status, "date": date,
                "deps": expand_deps(cells[3]), "milestone": cells[4],
                "group": not link,
            })
    return rows


def expand_range(cell: str) -> list[str]:
    m = re.search(r"T-(\d{3})\s*…\s*T-(\d{3})", cell)
    if m:
        return [f"T-{n:03d}" for n in range(int(m.group(1)), int(m.group(2)) + 1)]
    return ID_RE.findall(cell)


def expand_deps(cell: str) -> list[str]:
    out: list[str] = []
    for part in re.split(r",", cell):
        out += expand_range(part) if "…" in part else ID_RE.findall(part)
    return list(dict.fromkeys(out))


def queue_order(text: str) -> list[str]:
    m = re.search(r"^\*\*Порядок:\*\*(.*)$", text, re.M)
    return list(dict.fromkeys(ID_RE.findall(m.group(1)))) if m else []


def branch_overlay(root: Path) -> dict[str, tuple[str, str]]:
    """Status of each task on its own unmerged codex/T-NNN branch."""
    out = {}
    for ref in git(root, "branch", "--no-merged", "main", "--format=%(refname:short)").split():
        m = re.fullmatch(r"codex/(T-\d{3})", ref)
        if not m:
            continue
        for row in parse_rows(git(root, "show", f"{ref}:{README}")):
            if row["id"] == m.group(1):
                out[row["id"]] = (row["status"], ref)
    # A branch checked out in a worktree but without commits yet counts as merged
    # for git; the executor is still working on it.
    for line in git(root, "worktree", "list", "--porcelain").splitlines():
        m = re.fullmatch(r"branch refs/heads/codex/(T-\d{3})", line.strip())
        if m and m.group(1) not in out:
            out[m.group(1)] = ("in_progress", f"codex/{m.group(1)}")
        elif m and out[m.group(1)][0] in ("ready", "draft"):
            out[m.group(1)] = ("in_progress", out[m.group(1)][1])
    return out


def task_model(root: Path, file: str) -> str:
    if not file:
        return ""
    text = git(root, "show", f"main:docs/tasks/{file}")
    m = re.search(r"\*\*Модель Codex:\*\*\s*(.+?)(?:\.\s|\.$|·|\(|$)", text, re.M)
    model = m.group(1).strip() if m else ""
    return "" if model.startswith("назнача") else model


def acceptance_date(root: Path, file: str) -> str:
    """Date of the first acceptance section when the README row has none."""
    text = git(root, "show", f"main:docs/tasks/{file}")
    m = re.search(r"^##+ [^\n]*Приёмка[^\n]*?(\d{4}-\d{2}-\d{2})", text, re.M)
    if not m:
        m = re.search(r"\*\*Статус:\*\*\s*done[^\n]*?(\d{4}-\d{2}-\d{2})", text)
    return m.group(1) if m else ""


def inline_md(s: str) -> str:
    s = html.escape(s, quote=False)
    s = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", s)
    s = re.sub(r"`([^`]+)`", r"<code>\1</code>", s)
    return re.sub(r"\*\*([^*]+)\*\*", r"<b>\1</b>", s)


def card(t: dict, by_id: dict, n: int | None, local_dir: Path) -> str:
    st = t["status"]
    deps = []
    blocked = []
    for d in t["deps"]:
        ds = by_id.get(d, {}).get("status", "draft")
        deps.append(f'<span class="dep {"ok" if ds == "done" else "wait"}">{d}</span>')
        if ds != "done":
            blocked.append(d)
    links = ""
    if t["file"]:
        links = (f'<a href="{GITHUB}{t["file"]}" target="_blank">GitHub</a> · '
                 f'<a href="{(local_dir / t["file"]).as_uri()}">файл</a>')
    num = f'<span class="num">{n}</span>' if n else ""
    meta = [f'<span class="ms">{inline_md(t["milestone"])}</span>']
    if t.get("model"):
        meta.append(f'<span class="model">Codex: {html.escape(t["model"])}</span>')
    if t.get("branch"):
        meta.append(f'<span class="model">ветка {html.escape(t["branch"])}</span>')
    if blocked and st not in ("done", "in_progress", "review"):
        meta.append(f'<span class="blocked">ждёт {", ".join(blocked)}</span>')
    return f'''<div class="card s-{st}" data-q="{html.escape((t["id"] + " " + t["title"] + " " + t["milestone"]).lower())}">
  <div class="top">{num}<span class="id">{t["id"]}</span><span class="pill p-{st}">{STATUS_LABEL.get(st, st)}</span>{f'<span class="date">{t["date"]}</span>' if t["date"] else ""}<span class="links">{links}</span></div>
  <div class="title">{inline_md(t["title"])}</div>
  <div class="meta">{" ".join(meta)}{(' <span class="deps">зависит от ' + " ".join(deps) + "</span>") if deps else ""}</div>
</div>'''


CSS = """
:root{--bg:#f6f7f9;--fg:#1d2330;--mut:#6b7385;--card:#fff;--line:#e3e6ec;
--done:#2f9e66;--ready:#2f6fdb;--draft:#8a93a6;--prog:#d9822b;--rev:#8e5bd8;--rew:#d24b4b}
@media (prefers-color-scheme:dark){:root{--bg:#16181d;--fg:#e6e8ee;--mut:#9099ab;--card:#1f232b;--line:#2e333d}}
*{box-sizing:border-box}body{margin:0;font:14px/1.45 system-ui,Segoe UI,sans-serif;background:var(--bg);color:var(--fg)}
main{max-width:1100px;margin:0 auto;padding:24px 20px 60px}
h1{font-size:22px;margin:0 0 4px}h2{font-size:16px;margin:28px 0 10px;color:var(--mut);text-transform:uppercase;letter-spacing:.06em}
.sub{color:var(--mut);font-size:13px}
.bar{display:flex;height:10px;border-radius:5px;overflow:hidden;background:var(--line);margin:14px 0 8px}
.bar span{display:block}.legend{display:flex;gap:14px;flex-wrap:wrap;font-size:13px;color:var(--mut)}
.legend b{color:var(--fg)}.dot{display:inline-block;width:9px;height:9px;border-radius:50%;margin-right:5px}
input{width:100%;padding:8px 12px;border:1px solid var(--line);border-radius:8px;background:var(--card);color:var(--fg);font:inherit;margin-top:16px}
.card{background:var(--card);border:1px solid var(--line);border-left:4px solid var(--draft);border-radius:8px;padding:10px 14px;margin:8px 0}
.s-done{border-left-color:var(--done)}.s-ready{border-left-color:var(--ready)}.s-in_progress{border-left-color:var(--prog)}
.s-review{border-left-color:var(--rev)}.s-rework{border-left-color:var(--rew)}
.top{display:flex;align-items:center;gap:10px;flex-wrap:wrap}.id{font-weight:700}
.num{min-width:22px;height:22px;border-radius:11px;background:var(--line);display:inline-flex;align-items:center;justify-content:center;font-size:12px;font-weight:600}
.pill{font-size:12px;padding:1px 8px;border-radius:10px;color:#fff;background:var(--draft)}
.p-done{background:var(--done)}.p-ready{background:var(--ready)}.p-in_progress{background:var(--prog)}.p-review{background:var(--rev)}.p-rework{background:var(--rew)}
.date{color:var(--mut);font-size:12px}.links{margin-left:auto;font-size:12px}.links a{color:var(--ready);text-decoration:none}
.title{margin:4px 0}.meta{font-size:12px;color:var(--mut);display:flex;gap:10px;flex-wrap:wrap;align-items:center}
.dep{padding:0 6px;border-radius:4px;border:1px solid var(--line)}.dep.ok{color:var(--done)}.dep.wait{color:var(--prog)}
.blocked{color:var(--prog);font-weight:600}.model{color:var(--fg)}
code{font-size:12px;background:var(--line);padding:0 4px;border-radius:3px}
details{margin:6px 0}summary{cursor:pointer;font-weight:600;padding:4px 0}summary span{color:var(--mut);font-weight:400}
.empty{color:var(--mut);font-style:italic}
"""

JS = """
document.getElementById('q').addEventListener('input',e=>{const v=e.target.value.toLowerCase().trim();
document.querySelectorAll('.card').forEach(c=>c.style.display=!v||c.dataset.q.includes(v)?'':'none');
if(v)document.querySelectorAll('details').forEach(d=>d.open=true);});
"""


def render(root: Path) -> str:
    text = git(root, "show", f"main:{README}")
    if not text:
        sys.exit("cannot read main:" + README)
    rows = parse_rows(text)
    by_id = {r["id"]: r for r in rows}
    for tid, (status, ref) in branch_overlay(root).items():
        if tid in by_id and by_id[tid]["status"] != "done":
            by_id[tid].update(status=status, branch=ref)
    for r in rows:
        r["model"] = task_model(root, r["file"]) if r["status"] != "done" else ""
        if r["status"] == "done" and not r["date"] and r["file"]:
            r["date"] = acceptance_date(root, r["file"])
    local_dir = root / "docs" / "tasks"

    order = queue_order(text)
    open_rows = [r for r in rows if r["status"] != "done"]
    pos = {tid: i for i, tid in enumerate(order)}
    open_rows.sort(key=lambda r: (pos.get(r["id"], 10_000), r["id"]))
    now = [r for r in open_rows if r["status"] in ("in_progress", "review", "rework")]
    queue = [r for r in open_rows if r not in now]

    counts = {s: sum(1 for r in rows if r["status"] == s) for s in STATUS_ORDER}
    total = len(rows)
    colors = {"done": "--done", "review": "--rev", "in_progress": "--prog", "rework": "--rew",
              "ready": "--ready", "draft": "--draft"}
    bar = "".join(f'<span style="width:{100 * counts[s] / total:.2f}%;background:var({colors[s]})"></span>'
                  for s in ["done", "review", "in_progress", "rework", "ready", "draft"] if counts[s])
    legend = "".join(f'<span><i class="dot" style="background:var({colors[s]})"></i>{STATUS_LABEL[s]} <b>{counts[s]}</b></span>'
                     for s in ["done", "review", "in_progress", "rework", "ready", "draft"] if counts[s])

    done = [r for r in rows if r["status"] == "done"]
    by_date: dict[str, list[dict]] = {}
    for r in done:
        by_date.setdefault(r["date"] or "без даты", []).append(r)
    dates = sorted((d for d in by_date if d != "без даты"), reverse=True)
    if "без даты" in by_date:
        dates.append("без даты")
    done_html = "".join(
        f'<details{" open" if i < 2 else ""}><summary>{d} <span>· {len(by_date[d])}</span></summary>'
        + "".join(card(r, by_id, None, local_dir) for r in by_date[d]) + "</details>"
        for i, d in enumerate(dates))

    sha = git(root, "rev-parse", "--short", "main").strip()
    stamp = dt.datetime.now().strftime("%Y-%m-%d %H:%M")
    now_html = "".join(card(r, by_id, None, local_dir) for r in now) or '<div class="empty">ничего не выполняется</div>'
    queue_html = "".join(card(r, by_id, i + 1, local_dir) for i, r in enumerate(queue))
    return f"""<!DOCTYPE html><html lang="ru"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>3D_am — задачи</title><style>{CSS}</style></head>
<body><main>
<h1>3D_am — задачи</h1>
<div class="sub">Собрано {stamp} из <code>{README}</code> (main {sha}) и веток <code>codex/T-NNN</code>. Источник правды — README; страница только показывает.</div>
<div class="bar">{bar}</div><div class="legend">{legend}<span>всего <b>{total}</b></span></div>
<input id="q" placeholder="Фильтр: номер, слово из названия, веха…">
<h2>Сейчас</h2>{now_html}
<h2>Очередь</h2>{queue_html}
<h2>Принято</h2>{done_html}
</main><script>{JS}</script></body></html>"""


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", type=Path)
    args = ap.parse_args()
    here = Path(__file__).resolve().parent
    common = Path(git(here, "rev-parse", "--path-format=absolute", "--git-common-dir").strip())
    root = common.parent
    out = args.out or root / ".cache" / "board" / "index.html"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(render(root), encoding="utf-8", newline="\n")
    print(out)


if __name__ == "__main__":
    main()
