"""Store and transfer closed, synthetic query-v1 libraries. Use python -I."""
import argparse
import contextlib
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import sqlite3
import stat
import struct
import subprocess
import sys
import tempfile


MAGIC = b"AMSTORE1\n"
END = b"\nAMEND1\n"
CONFIG = "am-library.toml"
PARTIAL = ".transfer-incomplete"
PENDING = ".transfer-config"
LOCK = ".am/library.lock"
INDEX = ".am/index.sqlite"
BLOCK = 1024 * 1024


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def sibling(root, suffix):
    return root.with_name(root.name + suffix)


def portable(name):
    # Generator paths are ASCII. Reject aliases even when reading on Linux.
    require(isinstance(name, str) and re.fullmatch(r"[a-zA-Z0-9_.-]+", name)
            and not name.endswith(".") and name.lower() not in (PARTIAL, PENDING)
            and not name.lower().endswith(("-wal", "-shm"))
            and not re.fullmatch(r"con|prn|aux|nul|com[0-9]|lpt[0-9]", name.split(".")[0], re.I),
            f"Unsafe entry or SQLite sidecar: {name}")


def plain(path, directory=False):
    s = os.lstat(path)
    require((stat.S_ISDIR if directory else stat.S_ISREG)(s.st_mode)
            and not getattr(s, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT,
            f"Expected a regular file or directory: {path}")
    return s


def tree(root):
    directories, files = [], []

    def visit(folder, prefix):
        with os.scandir(folder) as entries:
            for entry in entries:
                portable(entry.name)
                relative = prefix + entry.name
                if entry.is_dir(follow_symlinks=False):
                    plain(entry.path, True)
                    directories.append(relative)
                    visit(entry.path, relative + "/")
                else:
                    plain(entry.path)
                    files.append(relative)

    visit(root, "")
    return sorted(directories), sorted(files)


def lock_windows(file):
    import ctypes
    from ctypes import wintypes as w
    import msvcrt

    class Overlapped(ctypes.Structure):
        _fields_ = [("internal", ctypes.c_size_t), ("internal_high", ctypes.c_size_t),
                    ("offset", w.DWORD), ("offset_high", w.DWORD), ("event", w.HANDLE)]

    lock = ctypes.WinDLL("kernel32", use_last_error=True).LockFileEx
    lock.argtypes = [w.HANDLE, w.DWORD, w.DWORD, w.DWORD, w.DWORD, ctypes.POINTER(Overlapped)]
    lock.restype = w.BOOL
    where = Overlapped(offset_high=0x40000000)
    # LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, same byte as OwnerLock.
    if not lock(msvcrt.get_osfhandle(file.fileno()), 3, 0, 1, 0, ctypes.byref(where)):
        raise ctypes.WinError(ctypes.get_last_error())


@contextlib.contextmanager
def closed(root):
    plain(root, True)
    plain(root / ".am", True)
    plain(root / LOCK)
    with (root / LOCK).open("rb") as file:
        try:
            if os.name == "nt":
                lock_windows(file)
            else:
                import fcntl
                fcntl.flock(file, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            raise ValueError(f"Cannot lock closed library: {error}") from error
        yield  # Closing the handle releases the native lock.


def copy_exact(source, size, target=None):
    digest = hashlib.sha256()
    while size:
        data = source.read(min(BLOCK, size))
        require(data, "Truncated input")
        digest.update(data)
        if target is not None:
            target.write(data)
        size -= len(data)
    return digest.hexdigest()


def describe(path, relative, target=None):
    s = plain(path)
    with path.open("rb") as source:
        digest = copy_exact(source, s.st_size, target)
        require(not source.read(1), f"File grew: {relative}")
    after = plain(path)
    require((s.st_size, s.st_mtime_ns) == (after.st_size, after.st_mtime_ns),
            f"File changed: {relative}")
    return dict(path=relative, size=s.st_size, mtime_ns=s.st_mtime_ns, sha256=digest)


def normalize(path):
    s = plain(path)
    require(s.st_nlink == 1, f"Refusing a hard link: {path}")
    rounded = s.st_mtime_ns // 100 * 100
    if s.st_mtime_ns == rounded:
        return False
    os.utime(path, ns=(s.st_atime_ns, rounded))
    require(path.stat().st_mtime_ns == rounded, f"Cannot set exact mtime: {path}")
    return True


def run_json(*cmd):
    proc = subprocess.run(cmd, capture_output=True)
    if proc.returncode:
        raise ValueError(f"{cmd[0]} failed ({proc.returncode}): "
                         + (proc.stderr or proc.stdout).decode("utf-8", "replace"))
    return json.loads(proc.stdout)


def check_sync(report, updated, count):
    require(report["updated"] == updated and report["unchanged"] == count - updated
            and not any(report.get(k) for k in ("full", "added", "missing", "skipped", "ignored")),
            f"Unexpected sync result: {report}")


def check_catalog(args, changed, count):
    # The native writer must own the lock itself for these operations.
    if sys.platform.startswith("linux"):
        result = run_json(args.helper, "--assume-capabilities", args.lib)
        require(result["assume_capabilities"] is True, "Missing synthetic capabilities")
        check_sync(result["first"], changed, count)
        check_sync(result["second"], 0, count)
        report = result["verify"]
    else:
        for expected in (changed, 0):
            check_sync(run_json(args.am, "library", "sync", args.lib, "--json"), expected, count)
        report = run_json(args.am, "library", "verify", args.lib, "--full", "--json")
    require(report["total"] == report["checked"] == report["ok"] == count
            and not report.get("skipped") and not report.get("ignored")
            and not report.get("cancelled"), "Expected a clean full verification")


def index_info(root, zips, report):
    # Only after closing all writers and ruling out WAL/SHM. Never create sidecars.
    uri = (root / INDEX).resolve().as_uri() + "?mode=ro&immutable=1"
    with contextlib.closing(sqlite3.connect(uri, uri=True)) as db:
        require(db.execute("PRAGMA user_version").fetchone() == (5,), "Expected index v5")
        meta = dict(db.execute("SELECT key,value FROM meta"))
        require(meta["writer_session"] == "closed" and meta["rebuild_required"] == "0",
                "Index is not ready")
        remaining = set(zips)
        files = trash = 0
        for name, size, ns, n, deleted in db.execute(
                "SELECT rel_path,zip_size,zip_mtime_ns,file_count,in_trash FROM assets"):
            require(name in remaining, f"Unexpected indexed path: {name}")
            remaining.remove(name)
            s = plain(root / name)
            require((str(s.st_size), s.st_mtime_ns) == (size, ns)
                    and bool(deleted) == name.startswith("trash/"), f"Stale index: {name}")
            files += n
            trash += deleted
        require(not remaining and files == report["files"] and trash == report["trash"],
                "Index totals do not match generation report")
        return int(meta["index_generation"]), meta["index_instance"]


def zip_paths(paths):
    return {name for name in paths if name.startswith(("assets/", "trash/")) and name.endswith(".zip")}


def valid_hash(value):
    return isinstance(value, str) and re.fullmatch("[0-9a-f]{64}", value)


def store(args):
    root = args.lib
    path = sibling(root, ".store.json")
    require(not os.path.lexists(path), f"Store manifest already exists: {path}")
    params = json.loads(sibling(root, ".gen.json").read_bytes())
    report = json.loads(args.report.read_bytes())
    require(re.fullmatch("[0-9a-f]{7,40}", args.commit), "Expected a Git commit ID")
    require(params.get("profile") == "query-v1" and report["schema"] == "am.perf.generator.v1"
            and report["parameters"] == params and not report["plan_only"]
            and report["assets"] == params["count"] == report["created"] + report["skipped"]
            and valid_hash(report["plan_sha256"]), "Expected a complete query-v1 generation report")
    with closed(root):
        _, names = tree(root)
        zips = zip_paths(names)
        require(CONFIG in names and INDEX in names and len(zips) == params["count"],
                "Incomplete synthetic library")
        changed = sum(normalize(root / name) for name in sorted(zips))

    check_catalog(args, changed, len(zips))
    with closed(root):
        dirs, names = tree(root)
        require(zip_paths(names) == zips, "ZIP set changed during store")
        generation, instance = index_info(root, zips, report)
        for name in names:
            if name not in zips:
                normalize(root / name)
        entries = [describe(root / name, name) for name in names]
        doc = dict(schema="am.perf.store.v1", date=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                   parameters=params, plan_sha256=report["plan_sha256"], generator_commit=args.commit,
                   assets=report["assets"], files=report["files"], trash=report["trash"],
                   index_generation=generation, index_instance=instance, normalized_zips=changed,
                   size_bytes=sum(item["size"] for item in entries), directories=dirs, inventory=entries)
        validate(doc)
        with tempfile.TemporaryDirectory(dir=path.parent) as folder:
            temp = Path(folder) / "manifest"
            with temp.open("w", encoding="utf-8", newline="\n") as file:
                json.dump(doc, file, separators=(",", ":"))
            temp.replace(path)
        print(json.dumps({k: v for k, v in doc.items() if k not in ("inventory", "directories")}))

def validate(doc):
    require(doc["schema"] == "am.perf.store.v1" and valid_hash(doc["plan_sha256"])
            and doc["parameters"]["profile"] == "query-v1", "Invalid store manifest")
    dirs = set()
    seen = set()

    def register(name):
        require(isinstance(name, str) and not name.startswith("/"), "Expected a relative path")
        parent, _, leaf = name.rpartition("/")
        portable(leaf)
        require((not parent or parent in dirs) and name.lower() not in seen,
                f"Duplicate or invalid path: {name}")
        seen.add(name.lower())

    for name in doc["directories"]:
        register(name)
        dirs.add(name)
    names = []
    total = 0
    for item in doc["inventory"]:
        name = item["path"]
        register(name)
        require(set(item) == {"path", "size", "sha256", "mtime_ns"}
                and type(item["size"]) is int and item["size"] >= 0
                and type(item["mtime_ns"]) is int and item["mtime_ns"] % 100 == 0
                and valid_hash(item["sha256"]), f"Invalid inventory record: {name}")
        names.append(name)
        total += item["size"]
    require({CONFIG, LOCK, INDEX, ".am/state.sqlite", ".am/userdata.sqlite"}.issubset(names)
            and names == sorted(names) and doc["directories"] == sorted(dirs)
            and doc["assets"] == doc["parameters"]["count"] == len(zip_paths(names))
            and doc["size_bytes"] == total, "Incomplete inventory")


def check_tree(root, doc):
    require(tree(root) == (doc["directories"], [entry["path"] for entry in doc["inventory"]]),
            "Library entries differ from inventory")


def check_files(root, doc, output=None):
    check_tree(root, doc)
    for item in doc["inventory"]:
        name = item["path"]
        require(describe(root / name, name, output) == item, f"File mismatch: {name}")
    check_tree(root, doc)


def pack(args):
    root = args.lib
    with closed(root), contextlib.ExitStack() as stack:
        raw = sibling(root, ".store.json").read_bytes()
        doc = json.loads(raw)
        validate(doc)
        if args.out is None:
            target = sys.stdout.buffer
        else:
            require(not args.out.resolve().is_relative_to(root.resolve()), "Output inside library")
            target = stack.enter_context(args.out.open("xb"))
        target.write(MAGIC + struct.pack(">Q", len(raw)) + hashlib.sha256(raw).digest())
        target.write(raw)
        check_files(root, doc, target)
        # The receiver cannot publish a partial stream if the sender fails a final check.
        target.write(END)
        target.flush()


def read_manifest(source):
    require(source.read(len(MAGIC)) == MAGIC, "Not a library stream")
    size = struct.unpack(">Q", source.read(8))[0]
    digest = source.read(32)
    raw = bytearray()
    while len(raw) < size:
        chunk = source.read(min(BLOCK, size - len(raw)))
        require(chunk, "Truncated inventory")
        raw.extend(chunk)
    require(hashlib.sha256(raw).digest() == digest, "Damaged inventory")
    doc = json.loads(raw)
    validate(doc)
    return raw, doc


def unpack(args):
    root = args.dest
    manifest = sibling(root, ".store.json")
    require(not os.path.lexists(manifest), f"Manifest already exists: {manifest}")
    root.mkdir(parents=True, exist_ok=False)
    marker = root / PARTIAL
    marker.touch(exist_ok=False)
    stream = args.input.open("rb") if args.input else contextlib.nullcontext(sys.stdin.buffer)
    with stream as source:
        raw, doc = read_manifest(source)
        for directory in doc["directories"]:
            (root / directory).mkdir()
        for item in doc["inventory"]:
            name = item["path"]
            dest = root / (PENDING if name == CONFIG else name)
            with dest.open("xb") as file:
                digest = copy_exact(source, item["size"], file)
            require(digest == item["sha256"], f"Damaged payload: {name}")
            ns = item["mtime_ns"]
            os.utime(dest, ns=(ns, ns))
            require(dest.stat().st_mtime_ns == ns, f"Cannot restore exact mtime: {name}")
            require(describe(dest, name) == item, f"Restored file mismatch: {name}")
        require(source.read(len(END)) == END and not source.read(1), "Invalid end of stream")
    with manifest.open("xb") as file:
        file.write(raw)
    # Keep the library unopenable until all contents, times and the manifest are verified.
    marker.unlink()
    try:
        (root / PENDING).rename(root / CONFIG)
    except OSError:
        marker.touch()
        raise


def verify(args):
    with closed(args.lib):
        doc = json.loads(args.manifest.read_bytes())
        validate(doc)
        check_files(args.lib, doc)
        print(json.dumps(dict(verified=len(doc["inventory"]), size_bytes=doc["size_bytes"])))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(required=True)
    for action in (store, pack, unpack, verify):
        command = commands.add_parser(action.__name__)
        command.set_defaults(run=action)
        command.add_argument("dest" if action is unpack else "lib", type=Path)
        if action is store:
            command.add_argument("--report", type=Path, required=True)
            command.add_argument("--commit", required=True)
            command.add_argument("--am", default="am", help="Windows CLI executable")
            command.add_argument("--helper", default="am_store_check", help="Linux synthetic check executable")
        elif action is pack:
            command.add_argument("--out", type=Path)
        elif action is unpack:
            command.add_argument("--in", dest="input", type=Path)
        else:
            command.add_argument("manifest", type=Path)
    args = parser.parse_args()
    try:
        args.run(args)
    except (OSError, ValueError, TypeError, KeyError, AttributeError, OverflowError,
            struct.error, sqlite3.Error, RecursionError) as error:
        parser.exit(1, f"library_transfer: {error}\n")


if __name__ == "__main__":
    main()
