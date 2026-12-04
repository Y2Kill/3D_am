"""Build a local HTML page for visual review of test E (preview vs archive).

Reads _out/mismatch_assets.jsonl (from `mismatch.py score`) and thumbnails in _data/review/.
Writes _out/mismatch_report.html (ignored by git: it shows real collection data, keep it local).
Marks made on the page are kept in the browser and exported as JSON -> future real gold.
usage: python mismatch_report.py
"""
import html, json, os

from common import DATA, OUT, asset_text, load_config, load_manifest
from rules import NSFW

PAGE = """<!DOCTYPE html>
<html lang="ru"><head><meta charset="utf-8"><title>S8 — превью и архив</title>
<style>
:root { color-scheme: light dark; --bg:#f6f6f4; --card:#fff; --fg:#1d1d1b; --mut:#6b6b66; --line:#ddd;
  --bad:#c0392b; --warn:#b9770e; --none:#7f8c8d; --ok:#1e8449; }
@media (prefers-color-scheme: dark) { :root { --bg:#161615; --card:#21211f; --fg:#ecece8; --mut:#9a9a94; --line:#3a3a37; } }
body { margin:0; font:14px/1.45 system-ui, sans-serif; background:var(--bg); color:var(--fg); }
header { position:sticky; top:0; background:var(--bg); padding:12px 20px; border-bottom:1px solid var(--line); z-index:2;
  display:flex; gap:16px; align-items:center; flex-wrap:wrap; }
h1 { font-size:17px; margin:0 12px 0 0; }
.f button, header > button { border:1px solid var(--line); background:var(--card); color:var(--fg); border-radius:6px; padding:4px 10px; cursor:pointer; }
.f button.on { border-color:var(--fg); font-weight:600; }
main { padding:16px 20px; display:grid; gap:14px; }
.card { background:var(--card); border:1px solid var(--line); border-radius:10px; padding:12px 14px; }
.top { display:flex; gap:10px; align-items:baseline; flex-wrap:wrap; }
.v { font-weight:600; padding:1px 8px; border-radius:10px; color:#fff; font-size:12px; }
.v0 { background:var(--bad); } .v1 { background:var(--warn); } .v2 { background:var(--none); } .v3 { background:var(--ok); }
.name { font-weight:600; } .mut { color:var(--mut); font-size:12px; }
.row { display:flex; gap:8px; flex-wrap:wrap; margin-top:8px; align-items:flex-start; }
.lbl { width:72px; color:var(--mut); font-size:12px; padding-top:4px; }
figure { margin:0; width:150px; } figure img { width:150px; height:150px; object-fit:contain; background:#0001; border-radius:6px;
  border:2px solid transparent; }
figure.cur img { border-color:#2e86c1; } figure.best img { border-color:var(--ok); }
figcaption { font-size:11px; color:var(--mut); word-break:break-all; }
.nsfw { font-size:11px; padding:1px 7px; border-radius:10px; border:1px solid var(--bad); color:var(--bad); }
.sig { font-size:12px; color:var(--mut); margin-top:6px; }
.mark { margin-top:8px; display:flex; gap:12px; font-size:13px; } textarea { width:100%; margin-top:6px; font:inherit; }
</style></head><body>
<header><h1>Превью ↔ архив: визуальная проверка</h1>
<div class="f" id="filters"></div>
<button onclick="exportMarks()">Выгрузить отметки (JSON)</button>
<span class="mut">рамка: <span style="color:#2e86c1">синяя</span> — текущее превью, <span style="color:var(--ok)">зелёная</span> — лучшее по оценке</span>
</header><main id="cards">__CARDS__</main>
<script>
const KEY = "s8-mismatch-marks";
const marks = JSON.parse(localStorage.getItem(KEY) || "{}");
document.querySelectorAll(".card").forEach(c => {
  const id = c.dataset.id, m = marks[id] || {};
  c.querySelectorAll("input[type=radio]").forEach(r => { r.checked = r.value === m.v;
    r.onchange = () => { marks[id] = {...(marks[id]||{}), v:r.value}; save(); }; });
  const t = c.querySelector("textarea"); t.value = m.note || "";
  t.oninput = () => { marks[id] = {...(marks[id]||{}), note:t.value}; save(); };
});
function save() { localStorage.setItem(KEY, JSON.stringify(marks)); }
function exportMarks() {
  const b = new Blob([JSON.stringify(marks, null, 1)], {type:"application/json"});
  const a = document.createElement("a"); a.href = URL.createObjectURL(b); a.download = "mismatch_marks.json"; a.click();
}
const verdicts = [...new Set([...document.querySelectorAll(".card")].map(c => c.dataset.v))];
const f = document.getElementById("filters");
["все", ...verdicts].forEach(v => { const b = document.createElement("button"); b.textContent = v;
  b.onclick = () => { f.querySelectorAll("button").forEach(x => x.classList.toggle("on", x === b));
    document.querySelectorAll(".card").forEach(c => c.style.display = (v === "все" || c.dataset.v === v) ? "" : "none"); };
  f.appendChild(b); });
f.firstChild.classList.add("on");
</script></body></html>"""

VCLASS = {"не похоже на содержимое": 0, "вероятно не то фото": 1, "мало данных": 2, "согласуется": 3}


def fig(src: str, cap: str, cls: str) -> str:
    return f'<figure class="{cls}"><img loading="lazy" src="{src}"><figcaption>{html.escape(cap)}</figcaption></figure>'


def nsfw_sources(r: dict, adult: tuple, siglip: dict) -> list[str]:
    """Which signals call the asset NSFW: channel name, file-name words, SigLIP on the preview. Label only."""
    src = []
    if adult and r["channel"].startswith(adult):
        src.append("канал")
    if NSFW.search(asset_text(r, 400)):
        src.append("имена")
    if siglip.get(r["id"]):
        src.append("картинка")
    return src


def main() -> None:
    rows = {r["id"]: r for r in load_manifest()}
    adult = tuple(load_config().get("adult_channel_prefixes", []))
    sp = OUT / "siglip.jsonl"
    siglip = {o["id"]: o.get("nsfw") for o in map(json.loads, open(sp, encoding="utf-8"))} if sp.exists() else {}
    rel = os.path.relpath(DATA / "review", OUT).replace("\\", "/")
    cards = []
    for line in open(OUT / "mismatch_assets.jsonl", encoding="utf-8"):
        a = json.loads(line)
        i, r = a["id"], rows[a["id"]]
        ns = nsfw_sources(r, adult, siglip)
        tag = f'<span class="nsfw">18+: {" + ".join(ns)}</span>' if ns else ""
        outer = "".join(fig(f"{rel}/{i:03d}/outer_{k}.jpg",
                            f"{n} · {a['outer_scores'][k] if k < len(a['outer_scores']) else ''}",
                            ("cur " if k == a["outer_cur"] else "") + ("best" if k == a["outer_best"] else ""))
                        for k, n in enumerate(a["outer_names"]))
        inner = "".join(fig(f"{rel}/{i:03d}/inner_{k}.jpg", n, "") for k, n in enumerate(a["inner_names"])) \
            or '<span class="mut">картинок в архиве нет (или не прочитаны)</span>'
        arch = [f for f in r["files"] if not f.lower().endswith((".jpg", ".jpeg", ".png", ".webp"))][:6]
        dirs = sorted({m.split("/")[0] for m in r["archive_members"]})[:6]
        sig = " · ".join(f"{k}={v}" for k, v in a["signals"].items())
        cards.append(f"""<section class="card" data-id="{i}" data-v="{a['verdict']}">
<div class="top"><span class="v v{VCLASS[a['verdict']]}">{a['verdict']}</span><span class="mut">№{i}</span>
<span class="name">{html.escape(r['folder'])}</span><span class="mut">{html.escape(r['channel'])}</span>{tag}</div>
<div class="row"><div class="lbl">снаружи</div>{outer}</div>
<div class="row"><div class="lbl">в архиве</div>{inner}</div>
<div class="sig">архивы: {html.escape(', '.join(arch))} · папки: {html.escape(', '.join(dirs))}</div>
<div class="sig">слова на превью: {html.escape(', '.join(a['ocr_words'])) or '—'}</div>
<div class="sig">судья: {html.escape(a['judge']) or '—'}</div>
<div class="sig">признаки: {html.escape(sig)}</div>
<div class="mark"><label><input type="radio" name="m{i}" value="ok"> верно</label>
<label><input type="radio" name="m{i}" value="wrong_photo"> не то фото из нескольких</label>
<label><input type="radio" name="m{i}" value="foreign"> картинка от другого</label>
<label><input type="radio" name="m{i}" value="unclear"> не понять</label></div>
<textarea rows="1" placeholder="комментарий"></textarea></section>""")
    (OUT / "mismatch_report.html").write_text(PAGE.replace("__CARDS__", "\n".join(cards)), encoding="utf-8")
    print(OUT / "mismatch_report.html", len(cards), "cards")


if __name__ == "__main__":
    main()
