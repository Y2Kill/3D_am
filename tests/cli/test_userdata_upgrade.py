"""ADR-0066 acceptance with the released executable, outside normal CI."""
from contextlib import closing
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import uuid
import tomllib


def hashes(root):
    return {p.relative_to(root): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in root.rglob("*") if p.is_file()}


def snapshot(path):
    with closing(sqlite3.connect(path.resolve().as_uri() + "?mode=ro&immutable=1", uri=True)) as db:
        assert db.execute("pragma integrity_check").fetchone() == ("ok",)
        assert not db.execute("pragma foreign_key_check").fetchall()
        version = db.execute("pragma user_version").fetchone()[0]
        tables = [r[0] for r in db.execute("select name from sqlite_schema where type='table'")]
        return version, {t: db.execute(f'select * from "{t}" order by rowid').fetchall() for t in tables}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("beta", "bin", "work"):
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    work = args.work.resolve() / str(uuid.uuid4())
    assert work.is_relative_to(Path(__file__).resolve().parents[2] / ".cache")
    work.mkdir(parents=True)
    env = os.environ.copy()
    for key in ("APPDATA", "HOME", "LOCALAPPDATA", "XDG_CONFIG_HOME", "XDG_STATE_HOME", "TMP", "TEMP", "TMPDIR"):
        env[key] = str(work)
    beta = args.beta.resolve()
    helper = args.bin.resolve() / "am_backup_process_helper"
    print("Work", work)

    def run(exe, *argv, code=0):
        r = subprocess.run([exe, *map(str, argv)], cwd=work, env=env, capture_output=True, timeout=120)
        assert r.returncode == code, (argv, r.returncode, r.stdout, r.stderr)
        return r.stdout

    am = args.bin.resolve() / "am.exe"

    def cli(*words, exe=am):
        return json.loads(run(exe, *words, "--no-log", "--json"))

    def find(*words):
        return [json.loads(row) for row in run(am, "find", *words, "--no-log", "--json").splitlines()]

    def marks(lib, *ids):
        return cli("attention", "list", lib, *ids)["items"]

    for filled in (False, True):
        source = work / ("populated" if filled else "empty")
        run(beta, "library", "init", source, "--no-log")
        if filled:
            run(beta, "library", "create-asset", source, "--title", "Chair", "--no-log")
            run(beta, "collection", "add", source, "Shelf", "--no-log")
            run(beta, "saved-search", "add", source, "Chairs", "--value-json",
                json.dumps(dict(v=1, where=dict(word="chair"))), "--no-log")
        db = ".am/userdata.sqlite"
        version, original = snapshot(source / db)
        assert version == 1 and len(original) == 11 and any(original.values()) == filled
        upgraded = {**original, "attention_marks": []}
        before = hashes(source)
        assert int(run(helper, "immutable", source, "-")) == 1 and hashes(source) == before
        for mode, steps in (("migration", ["before_backup", "after_backup", "after_begin", "after_table",
                                           "after_version", "after_integrity", "before_commit", "after_commit"]),
                            ("no-space", ["before_backup", "after_table", "before_commit"])):
            for step in steps:
                target = shutil.copytree(source, work / (source.name + "-" + mode + "-" + step))
                run(helper, mode, target, step, code=73 if mode == "migration" else 0)
                points = list((target / ".am/backup").glob("userdata-v1-*.sqlite"))
                assert len(points) == int(step != "before_backup"), step
                for point in points:
                    assert snapshot(point) == (1, original)
                # Read through WAL after abrupt termination, before any retry.
                with closing(sqlite3.connect(target / db)) as live:
                    assert live.execute("pragma user_version").fetchone()[0] == (2 if step == "after_commit" else 1)
                assert snapshot(target / db) == ((2, upgraded) if step == "after_commit" else (1, original))
                assert int(run(helper, "migration", target, "-")) == 2
                assert snapshot(target / db) == (2, upgraded)
                points = list((target / ".am/backup").glob("userdata-v1-*.sqlite"))
                assert int(run(helper, "migration", target, "-")) == 2
                assert list((target / ".am/backup").glob("userdata-v1-*.sqlite")) == points
        print(source.name, "PASS: immutable, 8 process exits, 3 space failures, reopen, 11 tables")


    # The populated library above was created by beta.1 and has only been read.
    original_id = next((source / "assets").rglob("*.zip")).stem
    live = shutil.copytree(source, work / "live-reader")
    run(helper, "live-reader", live, original_id)
    # A reader can outlive the last writer and leave committed changes in WAL.
    with closing(sqlite3.connect((live / db).resolve().as_uri() + "?mode=ro", uri=True)) as user:
        assert user.execute("PRAGMA user_version").fetchone() == (2,)
    assert marks(live)[0]["note"] == "Check the base"
    print("PASS: one attached reader across migration, filter, negation, facet, GUI note")
    modern = work / "modern"
    cli("library", "init", modern)
    for title in ("Desk", "Lamp"):
        cli("library", "create-asset", modern, "--title", title)
    first, second = sorted(p.stem for p in (modern / "assets").rglob("*.zip"))
    zips = hashes(modern / "assets")
    assert marks(source) == []
    for expr in ("health:ok", "review:pending"):
        argv = ("find", source, expr, "--json", "--no-log")
        assert run(am, *argv) == run(beta, *argv)
    assert find(source, "attention:marked", "--count")[-1]["count"] == 0
    assert find(source, "-attention:marked", "--count")[-1]["count"] == 1
    assert find(source, "--facets", "attention")[-1]["facets"]["attention"][0]["count"] == 0

    def set_mark(*ids, note=None):
        options = [] if note is None else ["--note", note]
        return cli("attention", "set", modern, *ids, *options)["changed"]

    assert set_mark(first, note="Check base") == 1
    initial = marks(modern)
    assert set_mark(first) == set_mark(first, note="Check base") == 0 and marks(modern) == initial
    assert set_mark(first, note="") == 1 and marks(modern)[0]["note"] is None
    assert set_mark(first, note="Проверить") == 1
    for tail in ([second], [str(uuid.uuid4())], ["--note", "bad\nnote"]):
        p = subprocess.run([am, "attention", "set", modern, second, *tail, "--no-log", "--json"],
                           cwd=work, env=env, capture_output=True, timeout=120)
        assert p.returncode and "error" in json.loads(p.stdout) and not marks(modern, second)
    assert hashes(modern / "assets") == zips
    assert find(modern, "Проверить", "--count")[-1]["count"] == 0
    settings = work / "config"
    settings.mkdir()

    def identity(lib):
        return tomllib.loads((lib / "am-library.toml").read_text("utf8"))["library_id"]

    (settings / "libraries.toml").write_text(
        f"version=1\nlibrary_id='{identity(modern)}'\npath={json.dumps(modern.as_posix())}\n"
        f"[[connected]]\nlibrary_id='{identity(source)}'\npath={json.dumps(source.as_posix())}\nname='Old'\n", "utf8")
    all_libs = ["--all-libraries", "--config-dir", settings]
    for expr, ids in (("attention:marked", {first}), ("-attention:marked", {second, original_id})):
        rows = find(*all_libs, expr)
        assert all(r["version"] == 4 for r in rows) and all(l["state"] == "available" for l in rows[0]["libraries"])
        assert {r["asset_id"] for r in rows[1:-1]} == ids
    assert find(*all_libs, "--facets", "attention")[-1]["facets"]["attention"][0]["count"] == 1
    assert snapshot(source / db)[0] == 1
    print("PASS: original v1/v2 query bytes, v1 read-only, v1+v2 connected, private notes, atomic CLI edits")

    old_target = shutil.copytree(modern, work / "beta-refusal")
    for command in (["find", old_target], ["collection", "add", old_target, "Refused"]):
        before = hashes(old_target)
        p = subprocess.run([beta, *command, "--json", "--no-log"], cwd=work, env=env,
                           capture_output=True, timeout=120)
        assert p.returncode and p.stderr and "error" in json.loads(p.stdout), (p.stdout, p.stderr)
        print("Beta refusal:", p.returncode, p.stderr.decode().strip())
        assert hashes(old_target) == before
    print("PASS: beta refusal, hashes unchanged")

    for v, lib, exe, asset in ((1, source, beta, original_id), (2, modern, am, first)):
        expected = marks(lib)
        (work / f"copies{v}").mkdir()
        backup = Path(cli("library", "backup", lib, "--to", work / f"copies{v}", exe=exe)["path"])
        manifest = json.loads((backup / "backup-manifest.json").read_bytes())
        assert manifest["userdata"]["schema_version"] == v
        frozen = hashes(backup)
        cli("library", "verify-backup", backup, "--level", "trial", "--work", work / f"trial{v}")
        restored = work / f"restored{v}"
        cli("library", "restore-backup", backup, "--to", restored)
        assert snapshot(restored / db)[0] == 2 and marks(restored) == expected
        target = shutil.copytree(lib, work / f"merge{v}")
        merge = ["library", "restore-userdata", backup, "--into", target]
        cli(*merge, "--on-conflict", "keep", "--dry-run")
        assert snapshot(target / db)[0] == 2
        cli("attention", "set", target, asset, "--note", "Target")
        cli(*merge, "--on-conflict", "keep")
        assert marks(target)[0]["note"] == "Target"
        cli(*merge, "--table", "attention_marks", "--on-conflict", "backup", "--yes")
        assert (marks(target) == expected if v == 2 else marks(target)[0]["note"] == "Target")
        cli("attention", "clear", target, asset)
        selected = ["library", "restore-assets", backup, "--into", target, asset, "--with-userdata"]
        cli(*selected, "--on-conflict", "replace", "--yes")
        assert marks(target) == expected
        cli("meta", "set", target, asset, "title", "--value-json", json.dumps("Conflict"))
        copied = cli(*selected, "--on-conflict", "copy")
        assert marks(target) == expected
        if v == 2:
            assert "copy_identity" in str(copied) and "Проверить" not in str(copied)
            foreign = cli("library", "restore-userdata", backup, "--into", source,
                          "--allow-other-library", "--table", "attention_marks", "--on-conflict", "keep")
            assert "other_library" in str(foreign) and not marks(source)
        assert hashes(backup) == frozen
        print(f"PASS: v{v} creation, trial verification, full restore, merge, selected restore, copy, backup hashes")

    cli("library", "copy", modern, first)
    assert len(marks(modern)) == 1
    cli("library", "trash", modern, first)
    assert marks(modern)[0]["asset_id"] == first
    assert find(modern, "attention:marked in:trash", "--count")[-1]["count"] == 1
    cli("library", "purge", modern, first, "--yes")
    assert not marks(modern)
    print("PASS: independent copy, trash, purge")


if __name__ == "__main__":
    main()
