"""K-15, K-61, ADR-0044. Catalog reader, asset-view.v1 and thumbnail process checks."""
import argparse
from contextlib import closing
import hashlib
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
from tempfile import TemporaryDirectory
import uuid


def snapshot(root):
    ignore = {f"{db}.sqlite-{suffix}" for db in ("index", "state", "userdata") for suffix in ("wal", "shm")}
    result = {}
    for file in root.rglob("*"):
        rel = file.relative_to(root)
        if rel.parts[0] == "cache" or str(rel) in ignore:
            continue
        result[str(rel)] = (file.stat().st_size, file.stat().st_mtime_ns,
                            hashlib.sha256(file.read_bytes()).hexdigest()) if file.is_file() else None
    return result


def check(args, work, validate):
    library = work / "library"
    meta = library / ".am"
    env = os.environ.copy()
    for key in ("HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "XDG_STATE_HOME", "TMP", "TEMP", "TMPDIR"):
        env[key] = str(work)
    env.pop("AM_LOG_DIR", None)
    options = dict(cwd=work, env=env, encoding="utf8")

    def call(*command, success=True):
        p = subprocess.run(command, **options, capture_output=True, timeout=100)
        assert (p.returncode == 0) == success, (command, p.returncode, p.stdout, p.stderr)
        return p.stdout

    def cli(*cmd, success=True):
        return json.loads(call(args.am, *cmd, "--json", success=success))

    gen = [args.generator, "--profile", "query-v1", "--out", library, "--count", "12",
           "--trash-fraction", "0.25", "--json"]
    if sys.platform.startswith("linux"):
        gen.append("--assume-capabilities")
    if args.images:
        gen.extend(["--images", "1"])
        plan = json.loads(call(*gen, "--plan-only"))
        assert plan["asset_sha256"] == json.loads(call(*gen, "--plan-only"))["asset_sha256"]
        assert plan["parameters"]["images_ppm"] == 1000000
    generated = json.loads(call(*gen))
    if args.images:
        assert generated["plan_sha256"] == plan["plan_sha256"]
        call(*gen, "--images", "0.5", success=False)
    with closing(sqlite3.connect(meta / "index.sqlite")) as db, db:
        ids = [r[0] for r in db.execute("SELECT asset_id FROM assets ORDER BY in_trash,asset_id")]
        first, last = ids[0], ids[-1]
        source = db.execute("SELECT title,description,modified_at FROM assets WHERE asset_id=?", (first,)).fetchone()
        tags = [r[0] for r in db.execute("SELECT tag FROM asset_tags WHERE asset_id=? ORDER BY tag", (first,))]
        cats = [json.loads(r[0]) for r in db.execute(
            "SELECT path FROM asset_categories WHERE asset_id=? ORDER BY path", (first,))]
        target = '{"kind":"standard","field":"tags"}'
        for owner, key, field, value in [
                ("asset", "a", target, ["petg", "PETG"]), ("asset", "b", target, ["PETG", "Z"]),
                ("asset", "c", target, ["Dismissed"]), ("asset", "d", "{}", ["Unrelated"]),
                ("asset", "e", target, "scalar"), ("file", "f", target, ["File tag"])]:
            db.execute("""INSERT INTO suggestions(asset_id,owner_scope,owner_id,target_json,value_json,handler,
                       handler_version,content_key,candidate_key,basis_key,created_at)
                       VALUES (?,?,?,?,?,'test','1','content',?,'basis','2026-01-01T00:00:00Z')""",
                       (first, owner, first, field, json.dumps(value), key))
        db.execute("UPDATE assets SET health='warn',format_minor=1,health_detail='am.catalog.newer_minor' "
                   "WHERE asset_id=?", (ids[1],))
        db.execute("UPDATE assets SET health='corrupt',health_detail='bad' WHERE asset_id=?", (ids[2],))
    with closing(sqlite3.connect(meta / "userdata.sqlite")) as db, db:
        db.execute("""INSERT INTO suggestion_decisions(decision_id,asset_id,owner_scope,owner_id,target_json,
                   candidate_key,basis_key,created_at) VALUES ('test',?,'asset',?,?,'c','basis','2026-01-01T00:00:00Z')""",
                   (first, first, target))

    def show(*wanted, success=True):
        rows = [json.loads(s) for s in call(args.am, "library", "show", library, *wanted,
                                            "--json", success=success).splitlines()]
        for row in rows:
            validate(row)
        return rows

    before = snapshot(meta)
    assert "library.lock" in before
    absent = str(uuid.uuid4())
    wanted = (first, absent, last, first, ids[1], ids[2])
    header, a, missing, trash, dup, newer, corrupt, summary = show(*wanted)
    assert header["type"] == "header" and header["index_generation"] > 0
    assert [r["asset_id"] for r in (a, missing, trash, dup, newer, corrupt)] == list(wanted)
    assert a == dup and a["tags"] == tags and a["categories"] == cats
    assert tuple(a[k] for k in ("title", "description", "modified_at")) == source
    assert a["suggested_tags"] == ["PETG", "Z", "petg"] and a["revision"] == 1
    assert trash["in_trash"] and not a["in_trash"] and missing["type"] == "not_found"
    assert newer["health_detail"] == "am.catalog.newer_minor" and corrupt["health"] == "corrupt"
    for row in (newer, corrupt):
        assert all(row[key] is None for key in ("categories", "tags", "suggested_tags"))
    assert [summary[k] for k in ("requested", "found", "not_found")] == [6, 5, 1]
    assert show("bogus", success=False)[0]["type"] == "error"
    count = call(args.am, "find", library, "--count", "--json").splitlines()
    assert json.loads(count[-1])["count"] == 9
    assert snapshot(meta) == before

    with subprocess.Popen([args.helper, "reader", library], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, **options) as reader:
        old = json.loads(reader.stdout.readline())
        assert old["library_id"] == header["library_id"] and old["count"] == 9
        if os.name == "nt":
            assert cli("library", "rebuild", library)["indexed"] == 12
        else:
            call(args.helper, "rebuild", library)
        output, _ = reader.communicate("rebuilt\n", timeout=60)
        assert reader.returncode == 0 and json.loads(output)["index_instance"] != old["index_instance"]

    command = [args.am, "thumbnail", library, first, "--size", "256", "--json"]
    if not args.images:
        assert json.loads(call(*command, success=False))["error"]["message_id"] == "am.features.unsupported_build"
        return

    def maintenance(name):
        checked = cli("library", "verify", library, "--full")
        rebuilt = cli("library", "rebuild", library)
        target = work / name
        target.mkdir()
        backup = cli("library", "backup", library, "--to", target)
        folder = Path(backup["path"])
        assert not (folder / "library/.am/cache").exists()
        assert backup["verified"] and not backup["failed"]
        restored = work / (name + "-restored")
        result = cli("library", "restore-backup", folder, "--to", restored)
        assert not (restored / ".am/cache/thumbs").exists()
        assert result["restored"] == 12
        return ({k: v for k, v in checked.items() if k not in ("duration_ms", "recovery")},
                {k: v for k, v in rebuilt.items() if k != "duration_ms"},
                [backup[k] for k in ("assets", "level", "completeness", "failed", "verified")])

    if os.name == "nt":
        baseline = maintenance("baseline")
    before = snapshot(meta)
    outputs = [work / f"{i}.webp" for i in range(2)]
    processes = [subprocess.Popen([*command, "--out", file], stdout=subprocess.PIPE, **options) for file in outputs]
    answers = [json.loads(p.communicate(timeout=60)[0]) for p in processes]
    assert all(p.returncode == 0 for p in processes)
    a, b = answers
    assert a["key"] == b["key"] and a["reason"] is None and not (a["cache_hit"] and b["cache_hit"])
    with closing(sqlite3.connect((meta / "index.sqlite").as_uri() + "?mode=ro", uri=True)) as db:
        sha, = db.execute("SELECT sha256 FROM files WHERE asset_id=? AND file_id=?", (first, a["file_id"])).fetchone()
    key = hashlib.sha256(f"thumb-v1:{sha}:256".encode()).hexdigest()
    assert a["key"] == key
    cache = meta / "cache/thumbs"
    file = cache / key[:2] / (key + ".webp")
    assert outputs[0].read_bytes() == outputs[1].read_bytes() == file.read_bytes()
    assert file.read_bytes()[8:12] == b"WEBP" and not list(cache.rglob("*.tmp"))
    assert json.loads(call(*command))["cache_hit"]
    call(*command, "--out", outputs[0], success=False)
    assert outputs[0].read_bytes() == file.read_bytes()
    call(*command, "--out", library / "inside.webp", success=False)
    assert not (library / "inside.webp").exists()
    assert cli("thumbnail", library, last, "--size", "512")["file_id"]
    assert cli("thumbnail", library, absent, "--size", "256", success=False)["error"]["message_id"] == "am.repo.asset_not_found"
    assert snapshot(meta) == before
    if os.name == "nt":
        assert maintenance("populated") == baseline
        assert file.read_bytes() == outputs[0].read_bytes()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for arg in ("am", "generator", "work", "helper", "pylib"):
        parser.add_argument("--" + arg, type=Path, required=True)
    parser.add_argument("--images", type=int, required=True)
    args = parser.parse_args()
    sys.path.insert(0, str(args.pylib))
    import jsonschema
    schema = json.loads((Path(__file__).resolve().parents[2] / "schemas/asset-view.v1.schema.json").read_bytes())
    jsonschema.Draft202012Validator.check_schema(schema)
    args.work.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=args.work) as work:
        check(args, Path(work), jsonschema.Draft202012Validator(schema).validate)
