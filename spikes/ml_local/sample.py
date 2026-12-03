"""Build a small read-only sample of the collection for the local-ML bench.

Copies one preview per asset folder (downscaled to 512 px) into _data/previews
and writes _data/manifest.jsonl with the text context (folder name, file names,
archive members from the historical inventory) for metadata extraction.
The collection itself is only read.

usage: python sample.py <collection_root> <inventory.zip>
"""
import json, os, random, sys, zipfile
from collections import defaultdict
from pathlib import Path
from PIL import Image

from common import load_config

IMG = {".jpg", ".jpeg", ".png", ".webp"}
HERE = Path(__file__).parent
OUT = HERE / "_data"


def inventory_members(inv_zip: Path) -> dict[str, list[str]]:
    """folder path (channel/asset) -> archive member names, from the old inventory."""
    members = defaultdict(list)
    with zipfile.ZipFile(inv_zip) as z, z.open("inventory.jsonl") as f:
        for line in f:
            r = json.loads(line)
            if r.get("kind") == "archive_file":
                folder = "/".join(r["virtual_path"].split("::")[0].split("/")[:2])
                members[folder].append(r["archive_member"].replace("\\", "/"))
    return members


ARCH = {".zip", ".rar", ".7z"}
SEVENZIP = os.environ.get("SEVENZIP", "7z")


def list_archive(path: Path) -> list[str]:
    """Read-only listing of archive member names via `7z l -slt` (no extraction)."""
    import subprocess
    try:
        out = subprocess.run([SEVENZIP, "l", "-slt", "-p-", str(path)], capture_output=True,
                             timeout=60, encoding="utf-8", errors="replace").stdout
    except Exception:
        return []
    names, cur, is_dir = [], None, False
    for line in out.splitlines() + [""]:
        if line.startswith("Path = "):
            cur = line[7:]
        elif line.startswith("Folder = "):
            is_dir = is_dir or line.endswith("+")
        elif line.startswith("Attributes = "):
            is_dir = is_dir or line[13:].startswith("D")
        elif line == "" and cur is not None:
            if not is_dir and not Path(cur).is_absolute():
                names.append(cur.replace("\\", "/"))
            cur, is_dir = None, False
    return names


def main(root: Path, inv_zip: Path) -> None:
    random.seed(42)
    quotas = load_config()["sample_quota"]  # channel folder prefix -> number of asset folders
    members = inventory_members(inv_zip)
    (OUT / "previews").mkdir(parents=True, exist_ok=True)
    rows = []
    for channel in sorted(p for p in root.iterdir() if p.is_dir()):
        quota = next((q for k, q in quotas.items() if channel.name.startswith(k)), 0)
        assets = [a for a in channel.iterdir() if a.is_dir()]
        random.shuffle(assets)
        taken = 0
        for asset in assets:
            if taken >= quota:
                break
            files = sorted(f for f in asset.rglob("*") if f.is_file())
            imgs = [f for f in files if f.suffix.lower() in IMG]
            if not imgs:
                continue
            idx = len(rows)
            img = Image.open(imgs[0]).convert("RGB")
            img.thumbnail((512, 512))
            img.save(OUT / "previews" / f"{idx:03d}.jpg", quality=90)
            key = f"{channel.name}/{asset.name}"
            if not members.get(key):
                members[key] = [m for f in files if f.suffix.lower() in ARCH for m in list_archive(f)]
            rows.append({
                "id": idx, "channel": channel.name, "folder": asset.name,
                "preview_src": str(imgs[0].relative_to(root)),
                "files": [str(f.relative_to(asset)) for f in files][:40],
                "archive_members": members.get(key, [])[:60],
                "archive_members_total": len(members.get(key, [])),
            })
            taken += 1
    with open(OUT / "manifest.jsonl", "w", encoding="utf-8") as f:
        for r in rows:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")
    print(f"{len(rows)} assets ->", OUT)


if __name__ == "__main__":
    main(Path(sys.argv[1]), Path(sys.argv[2]))
