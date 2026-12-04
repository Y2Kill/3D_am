"""Test E: does the Telegram preview belong to the archive next to it?

Labels are synthetic: every asset gives one true pair (its own preview) and two swapped pairs
(a random other preview; the time-nearest preview of the same channel = "message shift").
Signals, each scored as P(match):
  img   - SigLIP cosine between the preview and images found INSIDE the archive (+ dHash distance)
  ocr   - share of words printed on the preview (from an ocr_*.jsonl run) found in file/folder names
  txt   - SigLIP text(folder name) vs preview, as a z-score against all previews
  judge - a vision LLM is shown the preview and the file list and asked whether they match
Inner images are read from the collection with `7z e -so` (owner's consent, 2026-12-03); only
256 px thumbnails go to the ignored _data/review/ for the visual report, plus vectors and hashes.

usage: python mismatch.py embed            (GPU/CPU torch; LM Studio models unloaded)
       python mismatch.py judge <vlm_key>  (LM Studio)
       python mismatch.py score [ocr_<model>.jsonl]
"""
import io, json, os, random, re, subprocess, sys, time
from pathlib import Path

os.environ.setdefault("HF_HOME", str(Path(__file__).parent / "_models" / "hf"))

import numpy as np
from PIL import Image

from common import DATA, OUT, asset_text, chat, image_part, load_config, load_manifest, write_jsonl

IMG = (".jpg", ".jpeg", ".png", ".webp")
ARCH = (".zip", ".rar", ".7z")
SEVENZIP = os.environ.get("SEVENZIP", "7z")
STOP = {"stl", "the", "and", "for", "with", "pre", "supported", "presupported", "release", "files", "file",
        "miniatures", "miniature", "patreon", "com", "www", "https", "http", "scale", "model", "models",
        "january", "february", "march", "april", "may", "june", "july", "august", "september", "october",
        "november", "december", "pack", "set", "new", "kit", "kits", "printing", "print", "3d", "mm"}


def words(s: str) -> set[str]:
    s = re.sub(r"([a-z])([A-Z])", r"\1 \2", s)
    return {w for w in re.findall(r"[a-z0-9]+", s.lower()) if len(w) >= 3 and w not in STOP and not w.isdigit()}


def stamp(row: dict) -> str:
    m = re.search(r"(\d{4}-\d{2}-\d{2}_\d{2}-\d{2}-\d{2})", row["preview_src"])
    return m.group(1) if m else ""


def pairs(rows: list[dict]) -> list[dict]:
    """(preview_of, contents_of, kind). Deterministic."""
    rnd = random.Random(7)
    ids = [r["id"] for r in rows]
    out = []
    for r in rows:
        out.append({"preview": r["id"], "contents": r["id"], "kind": "true"})
        out.append({"preview": rnd.choice([i for i in ids if i != r["id"]]), "contents": r["id"], "kind": "random"})
        same = [x for x in rows if x["channel"] == r["channel"] and x["id"] != r["id"]]
        near = min(same, key=lambda x: abs(hash_time(stamp(x)) - hash_time(stamp(r)))) if same else None
        if near:
            out.append({"preview": near["id"], "contents": r["id"], "kind": "shift"})
    return out


def hash_time(s: str) -> float:
    try:
        return time.mktime(time.strptime(s, "%Y-%m-%d_%H-%M-%S"))
    except ValueError:
        return 0.0


def dhash(img: Image.Image) -> int:
    g = img.convert("L").resize((9, 8))
    px = list(g.getdata())
    return sum(1 << i for i in range(64) if px[(i // 8) * 9 + i % 8] > px[(i // 8) * 9 + i % 8 + 1])


def inner_images(row: dict, root: Path, limit: int = 6) -> tuple[list[tuple[str, Image.Image]], dict]:
    names = [m for m in row["archive_members"] if m.lower().endswith(IMG)
             and "__macosx" not in m.lower() and not m.rsplit("/", 1)[-1].startswith("._")][:limit]
    archives = [f for f in row["files"] if f.lower().endswith(ARCH)
                and not re.search(r"\.part(?!0*1\.)\d+\.rar$", f.lower())]
    info = {"listed": len(names), "read": 0, "sec": 0.0, "errors": 0}
    imgs = []
    t0 = time.perf_counter()
    for name in names:
        for a in archives:
            try:
                p = subprocess.run([SEVENZIP, "e", "-so", "-p-", str(root / row["channel"] / row["folder"] / a), name],
                                   capture_output=True, timeout=120)
                if p.stdout:
                    img = Image.open(io.BytesIO(p.stdout)).convert("RGB")
                    img.thumbnail((512, 512))
                    imgs.append((name, img))
                    info["read"] += 1
                    break
            except Exception:
                info["errors"] += 1
    info["sec"] = round(time.perf_counter() - t0, 1)
    return imgs, info


def embed() -> None:
    import torch
    from transformers import AutoModel, AutoProcessor
    from siglip_tags import MODEL, feats

    dev = os.environ.get("S8_DEVICE", "cuda" if torch.cuda.is_available() else "cpu")
    dtype = torch.float16 if dev == "cuda" else torch.float32
    model = AutoModel.from_pretrained(MODEL, torch_dtype=dtype).to(dev).eval()
    proc = AutoProcessor.from_pretrained(MODEL)

    def img_vec(img: Image.Image) -> np.ndarray:
        with torch.no_grad():
            ii = proc(images=img, return_tensors="pt").to(dev)
            ii["pixel_values"] = ii["pixel_values"].to(dtype)
            f = feats(model.get_image_features(**ii))
        f = f / f.norm(dim=-1, keepdim=True)
        return f[0].float().cpu().numpy()

    def txt_vec(t: str) -> np.ndarray:
        with torch.no_grad():
            ti = proc(text=[t], padding="max_length", max_length=64, truncation=True, return_tensors="pt").to(dev)
            f = feats(model.get_text_features(**ti))
        f = f / f.norm(dim=-1, keepdim=True)
        return f[0].float().cpu().numpy()

    root = Path(os.environ.get("S8_COLLECTION") or load_config()["collection_root"])
    review = DATA / "review"  # 256 px thumbnails for the visual report (owner's consent, local only, not in git)
    rows = load_manifest()
    E = {k: {} for k in ("prev", "prev_h", "txt", "inner", "inner_h", "inner_names",
                         "outer", "outer_names", "outer_cur", "meta")}
    for r in rows:
        i = r["id"]
        d = review / f"{i:03d}"
        d.mkdir(parents=True, exist_ok=True)
        im = Image.open(DATA / "previews" / f"{i:03d}.jpg").convert("RGB")
        E["prev"][i], E["prev_h"][i] = img_vec(im), dhash(im)
        name = " ".join(sorted(words(r["folder"]) - {"tridrob"}))
        E["txt"][i] = txt_vec(f"a 3D printable model of {name}")
        # all photos next to the archive (Telegram posts may carry several; the wrong one may be first)
        outer = [f for f in r["files"] if f.lower().endswith(IMG)][:8]
        cur = Path(r["preview_src"]).name
        E["outer"][i], E["outer_names"][i], E["outer_cur"][i] = [], [], None
        for k, f in enumerate(outer):
            try:
                o = Image.open(root / r["channel"] / r["folder"] / f).convert("RGB")
                o.thumbnail((512, 512))
            except Exception:
                continue
            if Path(f).name == cur:
                E["outer_cur"][i] = len(E["outer"][i])
            E["outer"][i].append(img_vec(o))
            E["outer_names"][i].append(Path(f).name)
            o.thumbnail((256, 256))
            o.save(d / f"outer_{len(E['outer'][i]) - 1}.jpg", quality=85)
        imgs, info = inner_images(r, root)
        E["inner"][i] = [img_vec(x) for _, x in imgs]
        E["inner_h"][i] = [dhash(x) for _, x in imgs]
        E["inner_names"][i] = [n.rsplit("/", 1)[-1] for n, _ in imgs]
        for k, (_, x) in enumerate(imgs):
            x.thumbnail((256, 256))
            x.save(d / f"inner_{k}.jpg", quality=85)
        info["outer"] = len(E["outer"][i])
        E["meta"][i] = info
        print(i, info, flush=True)
    np.save(OUT / "mismatch_emb.npy", E, allow_pickle=True)
    meta = E["meta"]
    secs = [m["sec"] for m in meta.values() if m["listed"]]
    print(json.dumps({"with_inner_listed": sum(1 for m in meta.values() if m["listed"]),
                      "with_inner_read": sum(1 for m in meta.values() if m["read"]),
                      "read_sec_median": float(np.median(secs)) if secs else None,
                      "read_sec_max": max(secs) if secs else None}))


JUDGE_SCHEMA = {
    "type": "object",
    "properties": {"match": {"type": "string", "enum": ["yes", "no", "unsure"]},
                   "confidence": {"type": "number"}, "reason": {"type": "string"}},
    "required": ["match", "confidence", "reason"], "additionalProperties": False,
}
JUDGE_PROMPT = """The image was posted next to a 3D-printable model pack. Below are the pack's folder and file names.
Does the image show the content of THIS pack (same character/object/model), or a different product?
Answer JSON: match yes/no/unsure; confidence 0..1; reason (at most 15 words).

"""


def judge(model: str) -> None:
    rows = {r["id"]: r for r in load_manifest()}
    extra = {"reasoning_effort": "none"} if "qwen3.5" in model else None
    out = []
    for p in pairs(list(rows.values())):
        msgs = [{"role": "user", "content": [{"type": "text", "text": JUDGE_PROMPT + asset_text(rows[p["contents"]], 25)},
                                             image_part(DATA / "previews" / f"{p['preview']:03d}.jpg")]}]
        try:
            content, st = chat(model, msgs, JUDGE_SCHEMA, max_tokens=300, extra=extra)
            j = json.loads(content)
        except Exception as e:
            j, st = {"error": str(e)[:200]}, {"sec": None}
        out.append({**p, "pred": j, **st})
        print(p, j, st.get("sec"), flush=True)
    write_jsonl(OUT / f"mismatch_judge_{model.replace('/', '_')}.jsonl", out)


def auc(pos: list[float], neg: list[float]) -> float | None:
    if not pos or not neg:
        return None
    wins = sum((p > n) + 0.5 * (p == n) for p in pos for n in neg)
    return round(wins / (len(pos) * len(neg)), 3)


def tpr_at(pos: list[float], neg: list[float], fpr: float = 0.05) -> str | None:
    """Detection rate of swaps when at most `fpr` of true pairs are flagged (threshold from true pairs)."""
    if not pos or not neg:
        return None
    thr = sorted(pos)[int(fpr * len(pos))]
    caught = sum(1 for n in neg if n < thr)
    return f"{caught}/{len(neg)}"


def score(ocr_path: str | None) -> None:
    rows = {r["id"]: r for r in load_manifest()}
    E = np.load(OUT / "mismatch_emb.npy", allow_pickle=True).item()
    ocr = {}
    if ocr_path:
        for l in open(ocr_path, encoding="utf-8"):
            j = json.loads(l)
            ocr[j["id"]] = set().union(*[words(t) for t in j["pred"].get("texts", [])]) if "error" not in j["pred"] else set()
    judges, reasons = {}, {}
    for jp in sorted(OUT.glob("mismatch_judge_*.jsonl")):
        for l in open(jp, encoding="utf-8"):
            j = json.loads(l)
            p = j["pred"]
            if "error" in p:
                continue
            c = min(max(float(p.get("confidence", 0.5)), 0.0), 1.0)
            reasons[(j["preview"], j["contents"])] = f'{p["match"]} {p.get("confidence")}: {p.get("reason", "")}'
            judges.setdefault(jp.stem, {})[(j["preview"], j["contents"])] = (
                c if p["match"] == "yes" else 1 - c if p["match"] == "no" else 0.5)
    P = np.stack([E["prev"][i] for i in sorted(rows)])
    names = {i: words(asset_text(rows[i], 400)) for i in rows}

    def signals(pv: int, ct: int) -> dict:
        s = {}
        if E["inner"][ct]:
            s["img"] = max(float(E["prev"][pv] @ v) for v in E["inner"][ct])
            s["img_dhash"] = -min(bin(E["prev_h"][pv] ^ h).count("1") for h in E["inner_h"][ct])
        if ocr.get(pv):
            s["ocr"] = len(ocr[pv] & names[ct]) / len(ocr[pv])
        sims = P @ E["txt"][ct]
        s["txt"] = float((E["prev"][pv] @ E["txt"][ct] - sims.mean()) / (sims.std() + 1e-6))
        for name, d in judges.items():
            if (pv, ct) in d:
                s[name.removeprefix("mismatch_judge_")] = d[(pv, ct)]
        # cascade: inner images if any, else printed words, else the judge, else text-image
        jv = next((s[k] for k in s if k not in ("img", "img_dhash", "ocr", "txt")), None)
        s["cascade"] = (s["img"] if "img" in s else 0.5 + s["ocr"] / 2 if "ocr" in s and s["ocr"] > 0
                        else jv if jv is not None else 1 / (1 + np.exp(-s["txt"])))
        return s

    recs = [{**p, "inner": bool(E["inner"][p["contents"]]), **signals(p["preview"], p["contents"])}
            for p in pairs(list(rows.values()))]
    write_jsonl(OUT / "mismatch_scores.jsonl", recs)
    keys = sorted({k for r in recs for k in r} - {"preview", "contents", "kind", "inner"})
    summary = {}
    for case, sel in (("all", lambda r: True), ("inner_images", lambda r: r["inner"]),
                      ("no_inner_images", lambda r: not r["inner"])):
        for neg_kind in ("random", "shift"):
            for k in keys:
                pos = [r[k] for r in recs if sel(r) and r["kind"] == "true" and k in r]
                neg = [r[k] for r in recs if sel(r) and r["kind"] == neg_kind and k in r]
                if pos and neg:
                    summary[f"{case}/{neg_kind}/{k}"] = {"auc": auc(pos, neg), "caught@fpr5%": tpr_at(pos, neg),
                                                         "n_true": len(pos)}
    for k, v in summary.items():
        print(f"{k:45s} {v}")
    # Real pairs may already be mismatched in the collection: list the least plausible ones for a human.
    true = [r for r in recs if r["kind"] == "true"]
    suspects = sorted(true, key=lambda r: r["cascade"])[:10]
    summary["_suspects_real_pairs"] = [{"id": r["contents"], "cascade": round(float(r["cascade"]), 3),
                                        **{k: round(float(r[k]), 3) for k in ("img", "ocr", "txt") if k in r}}
                                       for r in suspects]
    print("least plausible real pairs:", [s["id"] for s in summary["_suspects_real_pairs"]])

    # Per-asset verdicts for the visual report. Threshold: 5% of true pairs fall below it.
    thr = sorted(r["cascade"] for r in true)[int(0.05 * len(true))]
    summary["_cascade_threshold_fpr5"] = round(float(thr), 3)
    assets = []
    for r in true:
        i = r["contents"]
        outer = E["outer"].get(i, [])
        sims = P @ E["txt"][i]
        if E["inner"][i]:
            osc = [max(float(o @ v) for v in E["inner"][i]) for o in outer]
            margin_needed = 0.05
        else:
            osc = [float((o @ E["txt"][i] - sims.mean()) / (sims.std() + 1e-6)) for o in outer]
            margin_needed = 0.5
        cur = E["outer_cur"].get(i)
        best = int(np.argmax(osc)) if osc else None
        base = {"preview", "contents", "kind", "inner", "img", "img_dhash", "ocr", "txt", "cascade"}
        has_judge = any(k not in base for k in r)
        evidence = bool(E["inner"][i]) or bool(ocr.get(i)) or has_judge
        # A wrong pick is only possible when the photos show different things: angles of one model are fine.
        cur_vs_best = float(outer[best] @ outer[cur]) if best is not None and cur is not None else 1.0
        if best is not None and cur is not None:
            r["outer_cur_vs_best"] = cur_vs_best
        if r["cascade"] < thr:
            verdict = "не похоже на содержимое" if evidence else "мало данных"
        elif best != cur and cur_vs_best < 0.8 and osc[best] - osc[cur] > margin_needed:
            verdict = "вероятно не то фото"
        else:
            verdict = "согласуется" if evidence else "мало данных"
        assets.append({"id": i, "verdict": verdict, "cascade": round(float(r["cascade"]), 3),
                       "signals": {k: round(float(r[k]), 3) for k in r
                                   if k not in ("preview", "contents", "kind", "inner")},
                       "outer_names": E["outer_names"].get(i, []), "outer_scores": [round(x, 3) for x in osc],
                       "outer_cur": cur, "outer_best": best, "inner_names": E["inner_names"].get(i, []),
                       "ocr_words": sorted(ocr.get(i, set()))[:30], "judge": reasons.get((i, i), "")})
    order = {"не похоже на содержимое": 0, "вероятно не то фото": 1, "мало данных": 2, "согласуется": 3}
    assets.sort(key=lambda a: (order[a["verdict"]], a["cascade"]))
    write_jsonl(OUT / "mismatch_assets.jsonl", assets)
    from collections import Counter
    summary["_verdicts"] = dict(Counter(a["verdict"] for a in assets))
    print("verdicts:", summary["_verdicts"], "threshold:", summary["_cascade_threshold_fpr5"])
    (OUT / "mismatch_summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=1), encoding="utf-8")


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "embed":
        embed()
    elif cmd == "judge":
        judge(sys.argv[2])
    else:
        score(sys.argv[2] if len(sys.argv) > 2 else None)
