"""S3 survey: name encodings in ZIP central directories (read-only, in place).

Reads only the end of each file (EOCD, ZIP64 locator/record) and the central
directory. Never writes next to the source and never extracts data.

Usage: python -X utf8 survey.py <collection root> <out.json>
"""
import base64
import json
import os
import struct
import sys

EOCD = b"PK\x05\x06"
CDH = b"PK\x01\x02"
TAIL = 65557  # 22 + max comment


def read_cd(path):
    size = os.path.getsize(path)
    with open(path, "rb") as f:
        head = f.read(4)
        if head[:2] != b"PK":
            return {"error": "not_zip", "head": head.hex()}
        f.seek(max(0, size - TAIL))
        tail = f.read()
        pos = tail.rfind(EOCD)
        if pos < 0:
            return {"error": "no_eocd"}
        (_, _, _, _, count, cd_size, cd_off, _) = struct.unpack_from("<4sHHHHIIH", tail, pos)
        eocd_abs = size - len(tail) + pos
        if count == 0xFFFF or cd_size == 0xFFFFFFFF or cd_off == 0xFFFFFFFF:
            loc = tail.rfind(b"PK\x06\x07", 0, pos)
            if loc < 0:
                return {"error": "zip64_locator_missing"}
            (_, _, rec_off, _) = struct.unpack_from("<4sIQI", tail, loc)
            f.seek(rec_off)
            rec = f.read(56)
            if rec[:4] != b"PK\x06\x06":
                return {"error": "zip64_record_missing"}
            (count, cd_size, cd_off) = struct.unpack_from("<QQQ", rec, 32)
        # Self-extracting or prefixed archives: shift by the observed difference.
        shift = eocd_abs - (cd_off + cd_size)
        if shift < 0 or cd_size > 512 * 1024 * 1024:
            return {"error": "bad_cd_geometry"}
        f.seek(cd_off + shift)
        cd = f.read(cd_size)
    entries = []
    p = 0
    while p + 46 <= len(cd) and cd[p:p + 4] == CDH:
        (made_by, flags, nlen, xlen, clen) = (
            struct.unpack_from("<H", cd, p + 4)[0],
            struct.unpack_from("<H", cd, p + 8)[0],
            *struct.unpack_from("<HHH", cd, p + 28),
        )
        name = cd[p + 46:p + 46 + nlen]
        extra = cd[p + 46 + nlen:p + 46 + nlen + xlen]
        ids = []
        q = 0
        while q + 4 <= len(extra):
            eid, esz = struct.unpack_from("<HH", extra, q)
            ids.append(eid)
            q += 4 + esz
        entries.append({"name": name, "flags": flags, "host": made_by >> 8, "version": made_by & 0xFF, "extra_ids": ids})
        p += 46 + nlen + xlen + clen
    return {"entries": entries, "declared": count, "shift": shift}


def is_utf8(b):
    try:
        b.decode("utf-8", "strict")
        return True
    except UnicodeDecodeError:
        return False


def main(root, out):
    report = {"root_token": "<collection>", "archives": [], "totals": {}}
    totals = dict(zip_files=0, not_zip=0, errors=0, entries=0, bit11=0, x7075=0,
                  ascii=0, utf8_no_flag=0, legacy=0, archives_with_legacy=0)
    for dirpath, _, files in os.walk(root):
        for fn in files:
            if not fn.lower().endswith(".zip"):
                continue
            path = os.path.join(dirpath, fn)
            rel = os.path.relpath(path, root)
            try:
                cd = read_cd(path)
            except OSError as e:
                cd = {"error": "os:" + type(e).__name__}
            if cd.get("error") == "not_zip":
                totals["not_zip"] += 1
                continue
            totals["zip_files"] += 1
            if "error" in cd:
                totals["errors"] += 1
                report["archives"].append({"path": rel, "error": cd["error"]})
                continue
            legacy = []
            hosts = set()
            for e in cd["entries"]:
                totals["entries"] += 1
                hosts.add(e["host"])
                if e["flags"] & 0x800:
                    totals["bit11"] += 1
                elif 0x7075 in e["extra_ids"]:
                    totals["x7075"] += 1
                elif all(c < 0x80 for c in e["name"]):
                    totals["ascii"] += 1
                elif is_utf8(e["name"]):
                    totals["utf8_no_flag"] += 1
                else:
                    totals["legacy"] += 1
                    legacy.append(e)
            if legacy:
                totals["archives_with_legacy"] += 1
                report["archives"].append({
                    "path": rel, "size": os.path.getsize(path), "entries": len(cd["entries"]),
                    "legacy": len(legacy), "hosts": sorted(hosts),
                    "names_b64": [base64.b64encode(e["name"]).decode() for e in legacy[:200]],
                })
    report["totals"] = totals
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        json.dump(report, f, ensure_ascii=False, indent=1)
    print(json.dumps(totals, ensure_ascii=False))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
