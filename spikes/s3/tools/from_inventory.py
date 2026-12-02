"""S3: recover raw ZIP entry-name bytes from the 2026-11-05 inventory snapshot.

The inventory used Python zipfile: names without bit 11 were decoded as CP437,
which is a byte bijection, so encode('cp437') returns the original bytes. Names
that do not encode to CP437 must have been UTF-8 (bit 11). The snapshot is read
in memory; nothing is extracted to disk.

Usage: python -X utf8 -I from_inventory.py <inventory.zip> <out.json>
"""
import base64
import collections
import json
import sys
import zipfile


def classify(name):
    if all(ord(c) < 0x80 for c in name):
        return "ascii", None
    try:
        raw = name.encode("cp437")
    except UnicodeEncodeError:
        return "bit11", None
    try:
        raw.decode("utf-8")
        return "utf8_no_flag", raw
    except UnicodeDecodeError:
        return "legacy", raw


def main(src, out):
    z = zipfile.ZipFile(src)
    groups = collections.defaultdict(list)
    totals = collections.Counter()
    for line in z.read("inventory.jsonl").decode("utf-8").splitlines():
        r = json.loads(line)
        if r.get("kind") != "archive_file" or r.get("format") != "zip":
            continue
        vp = r["virtual_path"]
        archive = vp.rsplit("::", 1)[0]
        cls, raw = classify(r["archive_member"])
        totals[cls] += 1
        if raw is not None:
            groups[archive].append((cls, raw))
    archives = []
    for archive, items in sorted(groups.items()):
        archives.append({
            "archive_index": len(archives),
            "depth": archive.count("::"),
            "legacy": sum(1 for c, _ in items if c == "legacy"),
            "utf8_no_flag": sum(1 for c, _ in items if c == "utf8_no_flag"),
            "names_b64": sorted({base64.b64encode(raw).decode() for c, raw in items if c == "legacy"}),
            "utf8_b64": sorted({base64.b64encode(raw).decode() for c, raw in items if c == "utf8_no_flag"})[:20],
        })
    rep = {"source": "inventory 2026-11-05 (historic snapshot)", "totals": dict(totals), "archives": archives}
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        json.dump(rep, f, ensure_ascii=False, indent=1)
    print(json.dumps(dict(totals)), "archives_with_nonascii_raw:", len(archives),
          "with_legacy:", sum(1 for a in archives if a["legacy"]))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
