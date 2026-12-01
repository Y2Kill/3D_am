#!/usr/bin/env python3
"""S1 spike driver: libarchive (s1_la.exe) versus 7-Zip (7z.exe = 7z.dll engine).

Commands:
  synth <out>                 build the synthetic corpus with Rar.exe and 7z.exe
  run <out> <s1_la> <result>  run both backends on the synthetic corpus
  real <root> <sig.tsv> <s1_la> <result> [--test-limit N]
                              run both backends on real collection sets, read in place

Real files are never copied or modified; only their paths are passed to the readers.
"""
import json, os, random, re, shutil, subprocess, sys, time
from pathlib import Path

SEVEN = r"C:\Program Files\7-Zip\7z.exe"
RAR = r"C:\Program Files\WinRAR\Rar.exe"
NOPASS = "-pam-s1-no-password"


def run(cmd, timeout=None):
    started = time.perf_counter()
    proc = subprocess.run(cmd, capture_output=True, timeout=timeout)
    return proc, time.perf_counter() - started


# ---------------------------------------------------------------- synthetic corpus
def make_payload(src: Path):
    rng = random.Random(20261201)
    src.mkdir(parents=True, exist_ok=True)
    names = ["model_%02d.stl" % i for i in range(12)] + ["Модель_кириллица.stl", "フィギュア.stl", "readme.txt"]
    for i, name in enumerate(names):
        sub = src / ("parts" if i % 3 else "") / name
        sub.parent.mkdir(parents=True, exist_ok=True)
        # Half pseudo-random (incompressible), half text (compressible): volumes then hold real data.
        size = 1_500_000 + i * 50_000
        data = bytes(rng.getrandbits(8) for _ in range(size // 2))
        data += (("facet normal 0 0 1 vertex %d %d %d\n" % (i, i + 1, i + 2)) * (size // 64)).encode()[: size // 2]
        sub.write_bytes(data)
    (src / "empty_dir").mkdir(exist_ok=True)
    return sum(p.stat().st_size for p in src.rglob("*") if p.is_file()), sum(1 for p in src.rglob("*") if p.is_file())


def rar(args, cwd):
    proc = subprocess.run([RAR] + args, cwd=cwd, capture_output=True)
    if proc.returncode not in (0,):
        raise RuntimeError("Rar failed %s: %s" % (args, (proc.stdout + proc.stderr).decode("cp866", "replace")[-400:]))


def seven(args, cwd):
    proc = subprocess.run([SEVEN] + args, cwd=cwd, capture_output=True)
    if proc.returncode != 0:
        raise RuntimeError("7z failed %s: %s" % (args, proc.stdout.decode("utf-8", "replace")[-400:]))


def flip(path: Path, fraction=0.5, count=16):
    data = bytearray(path.read_bytes())
    at = int(len(data) * fraction)
    for i in range(count):
        data[at + i * 97] ^= 0xFF
    path.write_bytes(bytes(data))


def synth(out: Path):
    out = out.resolve()
    if out.exists():
        shutil.rmtree(out)
    src = out / "payload"
    total, files = make_payload(src)
    cases = []

    def case(name, volumes, expect, note):
        cases.append({"name": name, "volumes": [str(v.relative_to(out)) for v in volumes], "expect": expect, "note": note})

    def build(dirname, maker):
        d = out / dirname
        d.mkdir()
        maker(d)
        return d

    pay = str(src) + os.sep + "*"
    # RAR5 canonical volumes and Telegram-renamed copies of the same set.
    d = build("rar5_vol", lambda d: rar(["a", "-ma5", "-m3", "-v4m", "-r", "-ep1", "-idq", str(d / "set.rar"), pay], out))
    vols = sorted(d.glob("set.part*.rar"))
    case("rar5_volumes", vols, "full", "RAR5 .partN.rar")
    t = out / "rar5_telegram"; t.mkdir()
    renamed = []
    for i, v in enumerate(vols, 1):
        target = t / ("set.rar" if i == 1 else "set (%d).rar" % i)
        shutil.copyfile(v, target); renamed.append(target)
    case("rar5_telegram_names", renamed, "full", "RAR5 volumes renamed ' (N)' like Telegram (copy_suffix)")
    # Missing middle volume, truncated last volume, zeroed and header-only tails.
    mm = out / "rar5_missing"; mm.mkdir(); miss = []
    for i, v in enumerate(vols):
        if i != 1:
            shutil.copyfile(v, mm / v.name); miss.append(mm / v.name)
    case("rar5_missing_middle", miss, "error", "volume 2 absent")
    tr = out / "rar5_truncated"; tr.mkdir(); trunc = []
    for v in vols:
        shutil.copyfile(v, tr / v.name); trunc.append(tr / v.name)
    data = trunc[-1].read_bytes(); trunc[-1].write_bytes(data[: len(data) // 2])
    case("rar5_truncated_last", trunc, "error", "last volume cut in half (interrupted download)")
    z = out / "rar5_zero_tail"; z.mkdir(); zero = []
    for i, v in enumerate(vols):
        target = z / v.name; shutil.copyfile(v, target); zero.append(target)
        if i:
            target.write_bytes(b"\0" * target.stat().st_size)
    case("rar5_zeroed_volumes", zero, "error", "volumes 2..N filled with zero bytes")
    h = out / "rar5_header_only"; h.mkdir(); head = []
    for i, v in enumerate(vols):
        target = h / v.name; shutil.copyfile(v, target); head.append(target)
        if i:
            target.write_bytes(target.read_bytes()[:64])
    case("rar5_header_only_volumes", head, "error", "volumes 2..N keep only the first 64 bytes")
    # RAR4 cannot be created by WinRAR 7.x (-ma4 removed); real RAR4 archives cover it.
    # Single-file variants.
    d = build("rar5_solid", lambda d: rar(["a", "-ma5", "-m5", "-s", "-r", "-ep1", "-idq", str(d / "solid.rar"), pay], out))
    case("rar5_solid", [d / "solid.rar"], "full", "RAR5 solid, best compression")
    d = build("rar5_rr_damaged", lambda d: rar(["a", "-ma5", "-m3", "-rr5%", "-r", "-ep1", "-idq", str(d / "rr.rar"), pay], out))
    flip(d / "rr.rar")
    case("rar5_bitflip_with_recovery_record", [d / "rr.rar"], "error", "16 flipped bytes mid-file; recovery record present")
    d = build("rar5_damaged", lambda d: rar(["a", "-ma5", "-m3", "-r", "-ep1", "-idq", str(d / "bad.rar"), pay], out))
    flip(d / "bad.rar")
    case("rar5_bitflip", [d / "bad.rar"], "error", "16 flipped bytes mid-file")
    d = build("rar5_store_damaged", lambda d: rar(["a", "-ma5", "-m0", "-r", "-ep1", "-idq", str(d / "store.rar"), pay], out))
    flip(d / "store.rar")
    case("rar5_store_bitflip", [d / "store.rar"], "error", "stored (no compression), 16 flipped bytes: only CRC can detect")
    d = build("rar5_cut", lambda d: rar(["a", "-ma5", "-m3", "-r", "-ep1", "-idq", str(d / "cut.rar"), pay], out))
    data = (d / "cut.rar").read_bytes(); (d / "cut.rar").write_bytes(data[: int(len(data) * 0.7)])
    case("rar5_single_truncated", [d / "cut.rar"], "error", "single RAR5 cut at 70%")
    d = build("rar5_enc", lambda d: rar(["a", "-ma5", "-m3", "-psecret", "-r", "-ep1", "-idq", str(d / "enc.rar"), pay], out))
    case("rar5_encrypted_data", [d / "enc.rar"], "encrypted", "file data encrypted, names visible")
    d = build("rar5_hp", lambda d: rar(["a", "-ma5", "-m3", "-hpsecret", "-r", "-ep1", "-idq", str(d / "hp.rar"), pay], out))
    case("rar5_encrypted_headers", [d / "hp.rar"], "encrypted", "headers encrypted, names hidden")
    # Wrong extension: RAR and 7z named .zip.
    d = build("not_zip", lambda d: None)
    shutil.copyfile(out / "rar5_solid" / "solid.rar", d / "actually_rar.zip")
    case("rar_named_zip", [d / "actually_rar.zip"], "full", "RAR5 with .zip extension")
    # 7z: split, solid, damaged, encrypted headers.
    d = build("7z_split", lambda d: seven(["a", "-t7z", "-mx5", "-v4m", "-r", str(d / "set.7z"), pay], out))
    sv = sorted(d.glob("set.7z.[0-9][0-9][0-9]"))
    case("7z_split", sv, "full", "7z split .7z.001..")
    sm = out / "7z_split_missing"; sm.mkdir(); smiss = []
    for i, v in enumerate(sv):
        if i != 1:
            shutil.copyfile(v, sm / v.name); smiss.append(sm / v.name)
    case("7z_split_missing_middle", smiss, "error", "7z split, part 2 absent")
    d = build("7z_solid", lambda d: seven(["a", "-t7z", "-mx9", "-ms=on", "-r", str(d / "solid.7z"), pay], out))
    case("7z_solid", [d / "solid.7z"], "full", "7z solid LZMA2 mx9")
    shutil.copyfile(d / "solid.7z", out / "not_zip" / "actually_7z.zip")
    case("7z_named_zip", [out / "not_zip" / "actually_7z.zip"], "full", "7z with .zip extension")
    d = build("7z_bcj2", lambda d: seven(["a", "-t7z", "-m0=BCJ2", "-m1=LZMA:d25", "-m2=LZMA:d19", "-m3=LZMA:d19",
                                        "-mb0:1", "-mb0s1:2", "-mb0s2:3", "-r", str(d / "bcj2.7z"), pay], out))
    case("7z_bcj2", [d / "bcj2.7z"], "full", "7z with BCJ2 filter chain")
    d = build("7z_damaged", lambda d: seven(["a", "-t7z", "-mx5", "-r", str(d / "bad.7z"), pay], out))
    flip(d / "bad.7z")
    case("7z_bitflip", [d / "bad.7z"], "error", "16 flipped bytes mid-file")
    d = build("7z_hp", lambda d: seven(["a", "-t7z", "-mx5", "-psecret", "-mhe=on", "-r", str(d / "hp.7z"), pay], out))
    case("7z_encrypted_headers", [d / "hp.7z"], "encrypted", "7z AES, headers encrypted")
    d = build("7z_ppmd", lambda d: seven(["a", "-t7z", "-m0=PPMd", "-r", str(d / "ppmd.7z"), pay], out))
    case("7z_ppmd", [d / "ppmd.7z"], "full", "7z PPMd")
    d = build("zip_split", lambda d: seven(["a", "-tzip", "-v4m", "-r", str(d / "set.zip"), pay], out))
    case("zip_split_7z_style", sorted(d.glob("set.zip.[0-9][0-9][0-9]")), "full", "ZIP split by 7-Zip .zip.001..")
    (out / "cases.json").write_text(json.dumps({"payload_bytes": total, "payload_files": files, "cases": cases},
                                               ensure_ascii=False, indent=1), encoding="utf-8", newline="\n")
    print("cases:", len(cases), "payload:", files, "files", total, "bytes")


# ---------------------------------------------------------------- backends
def sniff(path):
    with open(path, "rb") as f:
        b = f.read(8)
    if b.startswith(b"Rar!\x1a\x07\x01\x00"): return "rar5"
    if b.startswith(b"Rar!\x1a\x07\x00"): return "rar"
    if b.startswith(b"7z\xbc\xaf\x27\x1c"): return "7zip"
    return ""


def la(s1_la, mode, volumes, timeout):
    # Own signature check picks the single libarchive format (S1 finding: format_all can be hijacked).
    env = dict(os.environ)
    env["S1_FORMAT"] = sniff(volumes[0]) if os.environ.get("S1_SNIFF") == "1" else ""
    try:
        started = time.perf_counter()
        proc = subprocess.run([s1_la, mode] + [str(v) for v in volumes], capture_output=True, timeout=timeout, env=env)
        secs = time.perf_counter() - started
    except subprocess.TimeoutExpired:
        return {"backend": "libarchive", "ok": False, "error": "timeout", "seconds": timeout}
    try:
        result = json.loads(proc.stdout.decode("utf-8", "replace").strip().splitlines()[-1])
    except Exception:
        result = {"backend": "libarchive", "ok": False, "error": "crash rc=%d %s" % (proc.returncode, proc.stderr[-200:])}
    result["wall"] = round(secs, 3)
    return result


def sz(mode, volumes, timeout):
    first = str(volumes[0])
    result = {"backend": "7z.exe", "mode": mode}
    try:
        proc, secs = run([SEVEN, "l", "-slt", NOPASS, first], timeout)
    except subprocess.TimeoutExpired:
        return {**result, "ok": False, "error": "timeout"}
    text = proc.stdout.decode("utf-8", "replace").replace("\r\n", "\n")
    head, _, body = text.partition("----------")
    m = re.search(r"^Type = (.+)$", head, re.M)
    result["format"] = m.group(1).strip() if m else ""
    blocks = [b for b in body.split("\n\n") if "Path = " in b]
    result["entries"] = len(blocks)
    result["dirs"] = sum(1 for b in blocks if re.search(r"^Folder = \+", b, re.M) or re.search(r"^Attributes = D", b, re.M))
    result["files"] = result["entries"] - result["dirs"]
    result["encrypted"] = sum(1 for b in blocks if re.search(r"^Encrypted = \+", b, re.M))
    result["declared_bytes"] = sum(int(m.group(1)) for b in blocks for m in [re.search(r"^Size = (\d+)", b, re.M)] if m)
    m = re.search(r"^Volumes? = (\d+)", head, re.M)
    if m: result["volumes_seen"] = int(m.group(1))
    errs = [l.strip() for l in (text + proc.stderr.decode("utf-8", "replace")).splitlines()
            if re.search(r"ERROR|Error|Warnings|Unexpected end|Can not open|Missing volume|There are some data after", l)]
    result["list_rc"] = proc.returncode
    result["list_seconds"] = round(secs, 3)
    ok = proc.returncode == 0
    if mode == "test" and ok:
        try:
            proc, secs = run([SEVEN, "t", NOPASS, first], timeout)
        except subprocess.TimeoutExpired:
            return {**result, "ok": False, "error": "timeout"}
        out = proc.stdout.decode("utf-8", "replace") + proc.stderr.decode("utf-8", "replace")
        errs += [l.strip() for l in out.splitlines()
                 if re.search(r"ERROR|Error|Data Error|CRC Failed|Unexpected end|Missing volume|Wrong password|Headers Error", l)]
        result["test_rc"] = proc.returncode
        result["test_seconds"] = round(secs, 3)
        ok = proc.returncode == 0
    result["ok"] = ok
    result["error"] = "; ".join(dict.fromkeys(errs))[:400]
    return result


def verdict(expect, r, payload_files=None):
    """good: full read when expected, or explicit failure for damage. bad: silent success on damage."""
    if expect == "full":
        complete = r.get("ok") and (payload_files is None or r.get("files", 0) >= payload_files)
        return "good" if complete else "fail"
    if expect == "error":
        return "good" if not r.get("ok") else "SILENT"
    if expect == "encrypted":
        if r.get("ok"):
            return "SILENT" if not r.get("encrypted") else "listed"
        return "good" if (r.get("encrypted") or re.search(r"(?i)encrypt|password", r.get("error", ""))) else "fail"
    return "?"


def run_synth(out: Path, s1_la, result_path: Path):
    meta = json.loads((out / "cases.json").read_text(encoding="utf-8"))
    rows = []
    for c in meta["cases"]:
        vols = [out / v for v in c["volumes"]]
        a = la(s1_la, "test", vols, 600)
        b = sz("test", vols, 600)
        need = meta["payload_files"] if c["expect"] == "full" else None
        rows.append({**c, "libarchive": a, "sevenzip": b,
                     "verdict_libarchive": verdict(c["expect"], a, need), "verdict_7z": verdict(c["expect"], b, need)})
        print("%-36s la=%-7s 7z=%-7s" % (c["name"], rows[-1]["verdict_libarchive"], rows[-1]["verdict_7z"]), flush=True)
    result_path.write_text(json.dumps({"payload_files": meta["payload_files"], "rows": rows}, ensure_ascii=False, indent=1),
                           encoding="utf-8", newline="\n")


# ---------------------------------------------------------------- real collection (read in place)
def group_sets(sig_rows):
    sets = {}
    for kind, size, rel in sig_rows:
        name = rel.lower()
        m = re.match(r"(.*)\.part(\d+)\.rar$", name)
        if m: key, idx = m.group(1) + ".partN.rar", int(m.group(2))
        else:
            m = re.match(r"(.*\.(?:7z|zip|rar))\.(\d{3})$", name) or re.match(r"(.*)\.(\d{3})$", name)
            if m: key, idx = m.group(1) + ".NNN", int(m.group(2))
            else: key, idx = name, 1
        sets.setdefault(key, []).append((idx, kind, int(size), rel))
    out = []
    for key, items in sets.items():
        items.sort()
        out.append({"key": key, "volumes": [i[3] for i in items], "kinds": sorted({i[1] for i in items}),
                    "bytes": sum(i[2] for i in items), "multi": len(items) > 1})
    return out


def run_real(root: Path, sig: Path, s1_la, result_path: Path, test_limit: int):
    rows = [l.rstrip("\n").split("\t") for l in sig.read_text(encoding="utf-8").splitlines() if l.strip()]
    sets = [s for s in group_sets(rows) if not s["key"].endswith(".zip")]  # own ZIP reader covers .zip (T-031)
    rng = random.Random(1)
    multi = [s for s in sets if s["multi"]]
    singles = [s for s in sets if not s["multi"]]
    rar4 = [s for s in singles if "rar4" in s["kinds"]]
    sevenz = [s for s in singles if "7z" in s["kinds"]]
    rest = [s for s in singles if s not in rar4 and s not in sevenz]
    rng.shuffle(rest)
    test_set = {s["key"] for s in multi + rar4 + sevenz[: max(5, test_limit // 4)] + rest[: test_limit]}
    results = []
    done = {}
    if result_path.exists():
        for r in json.loads(result_path.read_text(encoding="utf-8"))["rows"]:
            done[(r["key"], r["mode"])] = r
    for s in sorted(sets, key=lambda s: s["bytes"]):
        mode = "test" if s["key"] in test_set else "list"
        if (s["key"], mode) in done:
            results.append(done[(s["key"], mode)]); continue
        vols = [root / v for v in s["volumes"]]
        timeout = max(600, int(s["bytes"] / 20e6))
        a = la(s1_la, mode, vols, timeout)
        b = sz(mode, vols, timeout)
        results.append({"key": s["key"], "volumes": len(vols), "bytes": s["bytes"], "kinds": s["kinds"], "mode": mode,
                        "libarchive": a, "sevenzip": b})
        print("%-5s %-5s %6.0f MB la=%s 7z=%s  %s" % (mode, "multi" if s["multi"] else "", s["bytes"] / 1e6, a.get("ok"), b.get("ok"),
                                                     s["key"][-70:]), flush=True)
        result_path.write_text(json.dumps({"rows": results}, ensure_ascii=False, indent=1), encoding="utf-8", newline="\n")
    result_path.write_text(json.dumps({"rows": results}, ensure_ascii=False, indent=1), encoding="utf-8", newline="\n")


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "synth":
        synth(Path(sys.argv[2]))
    elif cmd == "run":
        run_synth(Path(sys.argv[2]), sys.argv[3], Path(sys.argv[4]))
    elif cmd == "real":
        limit = int(sys.argv[sys.argv.index("--test-limit") + 1]) if "--test-limit" in sys.argv else 30
        run_real(Path(sys.argv[2]), Path(sys.argv[3]), sys.argv[4], Path(sys.argv[5]), limit)
