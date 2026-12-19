"""K-112: closed synthetic libraries and cross-platform find-result.v1 bytes."""
import argparse
import base64
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools/perf/library_transfer.py"
sys.dont_write_bytecode = True


def load(path):
    spec = importlib.util.spec_from_file_location(path.stem, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def command(*args, data=None, fail=False, reason=None):
    proc = subprocess.run(args, input=data, capture_output=True)
    assert (proc.returncode != 0) == fail, (proc.args, proc.returncode, proc.stderr[:500])
    if fail:
        assert proc.stderr and b"Traceback" not in proc.stderr, proc.stderr
        if reason:
            assert reason in proc.stderr, proc.stderr
    return proc.stdout


def transfer(*args, **kwargs):
    return command(sys.executable, "-I", SCRIPT, *args, **kwargs)


def lines(raw, windows):
    assert raw.endswith(b"\n")
    if windows:
        assert raw.count(b"\r\n") == raw.count(b"\n") == raw.count(b"\r")
        return raw.replace(b"\r\n", b"\n")
    assert b"\r" not in raw
    return raw


def find_check(am, lib, folder, compare):
    # Reuse T-087 pagination, command arguments, error checks and byte comparison.
    cases = load(ROOT / "tests/cli/compare_find.py")
    original = cases.find

    def find(exe, library, options, expected_error=None, stdin=None, *, exact=False):
        result = original(exe, library, options, expected_error, stdin, exact=exact)
        if expected_error:
            code, raw = result
            return code, lines(raw, os.name == "nt")
        raw, cursor, rows = result
        return lines(raw, os.name == "nt"), cursor, rows

    cases.find = find
    if not compare:
        folder.mkdir(parents=True)
    counts, cursor, errors = cases.collect(am, lib, folder, compare, exact=True)
    result = dict(counts=counts, cursor=cursor, errors={
        name: [code, base64.b64encode(raw).decode("ascii")] for name, (code, raw) in errors.items()})
    path = folder / "results.json"
    if compare:
        assert json.loads(path.read_bytes()) == result
    else:
        path.write_text(json.dumps(result), encoding="utf-8")
    print(json.dumps(dict(cases=len(counts), pages=sum(c["pages"] for c in counts.values()),
                          errors=len(errors), compared=compare)))


def check_restored(args, work, module, manifest, packed, wire):
    copy = work / "copy"
    transfer("unpack", copy, "--in", packed)
    transfer("unpack", copy, data=wire, fail=True)
    transfer("verify", copy, manifest)
    assert module.sibling(copy, ".store.json").read_bytes() == manifest.read_bytes()
    other = work / "stream"
    transfer("unpack", other, data=wire)
    transfer("verify", other, manifest)
    asset = next((other / "assets").rglob("*.zip"))
    s = asset.stat()
    os.utime(asset, ns=(s.st_atime_ns, s.st_mtime_ns + 100))
    transfer("verify", other, manifest, fail=True)
    os.utime(asset, ns=(s.st_atime_ns, s.st_mtime_ns))
    transfer("verify", other, manifest)
    with asset.open("r+b") as file:
        byte = file.read(1)[0]
        file.seek(0)
        file.write(bytes([byte ^ 1]))
    os.utime(asset, ns=(s.st_atime_ns, s.st_mtime_ns))
    transfer("verify", other, manifest, fail=True)
    extra = copy / "extra"
    extra.touch()
    transfer("verify", copy, manifest, fail=True)
    extra.unlink()

    if os.name == "nt":
        info = json.loads(command(args.am, "library", "info", copy, "--json"))
        assert info["databases"]["index"]["rebuild_required"] is False
        sync = json.loads(command(args.am, "library", "sync", copy, "--json"))
        module.check_sync(sync, 0, 10)
    verified = json.loads(command(args.am, "library", "verify", copy, "--full", "--json"))
    assert verified["total"] == verified["ok"] == 10


def smoke(args, work):
    module = load(SCRIPT)
    lib = work / "query-v1-10-s1"
    report = work / "report.json"
    manifest = module.sibling(lib, ".store.json")
    generate = [args.generator, "--out", lib, "--count", "10", "--profile", "query-v1",
                "--trash-fraction", "0.1", "--json"]
    store = ["store", lib, "--am", args.am, "--report", report, "--commit", "abcdef0"]
    if args.helper:
        generate.append("--assume-capabilities")
        store.extend(["--helper", args.helper])
    report.write_bytes(command(*generate))
    if args.helper:
        command(args.helper, lib, fail=True)
    transfer("pack", lib, fail=True)
    with module.closed(lib):
        transfer(*store, fail=True)
    assert not manifest.exists()
    transfer(*store)
    doc = json.loads(manifest.read_bytes())
    assert doc["assets"] == 10 and doc["trash"] == 1 and doc["files"] == 70
    assert doc["plan_sha256"] == json.loads(report.read_bytes())["plan_sha256"]
    assert doc["parameters"] == json.loads(module.sibling(lib, ".gen.json").read_bytes())
    assert doc["index_instance"] and doc["index_generation"] > 0
    assert all(e["mtime_ns"] % 100 == 0 for e in doc["inventory"])
    assert len([e for e in doc["inventory"] if e["path"].startswith("trash/")]) == 1
    transfer("verify", lib, manifest)
    with module.closed(lib):
        transfer("pack", lib, fail=True)
        if os.name == "nt":
            out = command(args.am, "library", "sync", lib, "--json", fail=True)
            assert json.loads(out)["error"]["message_id"] == "am.library.locked"
    for suffix in ("-wal", "-shm"):
        artifact = lib / (module.INDEX + suffix)
        artifact.touch(exist_ok=False)
        transfer("pack", lib, fail=True)
        assert artifact.exists()
        artifact.unlink()  # Only the empty test sentinel created above.
    packed = work / "packed.bin"
    transfer("pack", lib, "--out", packed)
    wire = transfer("pack", lib)
    assert packed.read_bytes() == wire
    transfer("pack", lib, "--out", packed, fail=True)
    existing = work / "existing"
    existing.mkdir()
    transfer("unpack", existing, data=wire, fail=True)
    assert not list(existing.iterdir())

    # Some WSL mounts expose 100 ns stat data but truncate utime to whole
    # seconds. Require a hard failure there, never round a manifest to pass.
    probe = work / "precision"
    probe.touch()
    ns = 1700000000123456700
    os.utime(probe, ns=(ns, ns))
    truncated = (sys.platform.startswith("linux") and "microsoft" in os.uname().release.lower()
                 and probe.stat().st_mtime_ns == ns // 10**9 * 10**9)
    if truncated and any(e["mtime_ns"] % 10**9 for e in doc["inventory"]):
        for name, opts, data in (("file", ["--in", packed], None), ("stream", [], wire)):
            target = work / name
            transfer("unpack", target, *opts, data=data, fail=True, reason=b"Cannot restore exact mtime")
            assert (target / module.PARTIAL).exists() and not (target / module.CONFIG).exists()
            assert not module.sibling(target, ".store.json").exists()
        print("WSL truncates utime to seconds: verified strict rejection for both inputs")
    else:
        check_restored(args, work, module, manifest, packed, wire)

    def reject(name, raw):
        target = work / name
        transfer("unpack", target, data=raw, fail=True)
        assert (target / module.PARTIAL).exists() and not (target / module.CONFIG).exists()
        assert not module.sibling(target, ".store.json").exists()
        transfer("verify", target, manifest, fail=True)

    reject("truncated", wire[:-1])
    reject("extra", wire + b"x")
    offset = len(module.MAGIC) + 8 + 32
    payload = offset + manifest.stat().st_size
    reject("corrupt", wire[:payload] + bytes([wire[payload] ^ 1]) + wire[payload + 1:])
    reject("header", wire[:offset] + b"!" + wire[offset + 1:])
    first = doc["inventory"][0]
    for i, name in enumerate(("../escape", "/absolute", r"..\escape", "C:escape", "NUL", "AM-LIBRARY.TOML")):
        first["path"] = name
        raw = json.dumps(doc).encode()
        reject(f"unsafe{i}", module.MAGIC + struct.pack(">Q", len(raw)) +
               hashlib.sha256(raw).digest() + raw + wire[payload:])
    assert not (work / "escape").exists()

    next((lib / "trash").glob("*.zip")).unlink()
    transfer("pack", lib, fail=True)
    assert lines(b"a\r\nb\r\n", True) == b"a\nb\n"
    for bad in (b"a\n", b"a\r\nb\n", b"a\rb\r\n", b"a\r\nb"):
        try:
            lines(bad, True)
        except AssertionError:
            continue
        raise AssertionError("Accepted invalid Windows line endings")
    print("perf_library_transfer: PASS")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--am", type=Path, required=True)
    parser.add_argument("--generator", type=Path)
    parser.add_argument("--helper", type=Path)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--library", type=Path)
    parser.add_argument("--find", choices=["record", "compare"])
    args = parser.parse_args()
    if not __debug__ or not args.root.resolve().is_relative_to(ROOT / ".cache"):
        parser.error("Enable assertions and use a work path in .cache")
    if args.find:
        if not args.library:
            parser.error("Use --library with --find")
        find_check(args.am, args.library, args.root, args.find == "compare")
    else:
        if not args.generator:
            parser.error("Missing --generator")
        args.root.mkdir(parents=True, exist_ok=True)
        with TemporaryDirectory(dir=args.root) as work:
            smoke(args, Path(work))


if __name__ == "__main__":
    main()
