"""K-63, K-64, K-65. Validate published records and actual ZIP/index transitions."""
import argparse
from contextlib import closing
import json
import os
import shutil
import zipfile
from pathlib import Path
import sqlite3
import subprocess
import sys
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "support"))
from scratch import Workspace

parser = argparse.ArgumentParser()
for option in ("helper", "work", "am", "pylib"):
    parser.add_argument("--" + option, type=Path, required=True)
args = parser.parse_args()
sys.path.insert(0, str(args.pylib))
import jsonschema


def validator(name):
    path = Path(__file__).resolve().parents[2] / "schemas" / (name + ".v1.schema.json")
    return jsonschema.Draft202012Validator(json.loads(path.read_text(encoding="utf8")))


bulk = validator("metadata-bulk-result")
plan = validator("metadata-bulk-plan")
suggestions = validator("suggestions")


def check(work):
    lib = work / "library"
    env = os.environ.copy()
    for key in ("HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "XDG_STATE_HOME", "TMP", "TEMP", "TMPDIR"):
        env[key] = str(work)
    env.pop("AM_LOG_DIR", None)
    seeded = json.loads(subprocess.check_output([args.helper, "seed", lib, "-", "2"], env=env))
    a, b = seeded["assets"]
    ids = work / "ids.txt"
    ids.write_text(a + "\n" + b + "\n", encoding="utf8")

    def call(*words, code=0, schema=bulk):
        proc = subprocess.run([args.am, *words, "--json"], env=env, cwd=work, capture_output=True,
                              encoding="utf8", timeout=120)
        assert proc.returncode == code, (words, proc.returncode, proc.stdout, proc.stderr)
        rows = [json.loads(x) for x in proc.stdout.splitlines()]
        assert rows, (words, proc.stderr)
        for row in rows:
            if schema:
                schema.validate(row)
        return rows

    with closing(sqlite3.connect(lib / ".am/index.sqlite")) as db, db:
        db.executemany("""INSERT INTO suggestions(id,asset_id,owner_scope,owner_id,target_json,value_json,
            handler,handler_version,content_key,candidate_key,basis_key,created_at)
            VALUES (?,?,'asset',?,?,?,'test','1','content',?,'basis','2026-12-21T00:00:00Z')""",
            [(n, a, a, json.dumps(dict(kind="standard", field="tags")), json.dumps([str(n)]), str(n))
             for n in range(1, 5)])
    listing = ("suggestion", "list", lib, a)
    assert len(call(*listing, schema=suggestions)[0]["items"]) == 4
    pick = ("--ids-from", ids)
    source = json.dumps(dict(kind="telegram_channel", name="Prints"))
    preview = call("meta", "bulk", "meta.set", lib, "sources", "--add-json", source, *pick,
                   "--dry-run", schema=plan)
    assert preview[0]["fields"] == ["sources"] and preview[-1]["change"] == 2
    call("library", "purge", lib, *pick, "--enqueue", code=2, schema=None)
    if os.name != "nt":
        call("meta", "bulk", "tag.add", lib, "blue", *pick, code=4, schema=None)
        return
    def compare(action, *words, code=0):
        # The planning reader gets an independent, closed copy of the same library.
        replica = work / str(uuid.uuid4())
        shutil.copytree(lib, replica)

        # SQLite readers can create empty WAL sidecars. No committed frames may change.
        def contents():
            return {p: p.read_bytes() for p in replica.rglob("*")
                    if p.is_file() and (p.suffix in (".zip", ".sqlite") or (p.name.endswith("-wal") and p.stat().st_size))}

        before = contents()
        preview = call("meta", "bulk", action, replica, *words, *pick, "--dry-run", schema=plan, code=code)
        assert before == contents(), action
        actual = call("meta", "bulk", action, lib, *words, *pick, code=code)
        if action == "suggestion.confirm":
            assert len(actual) == 3 and actual[0]["revision"] == actual[1]["revision"]
        expected = {}
        for r in actual[:-1]:
            outcome = {"changed": "change", "failed": "error", "conflict": "error"}.get(r["outcome"], r["outcome"])
            if r.get("message_id") == "am.repo.write_unsupported_version":
                outcome = "error"
            expected[r["asset_id"]] = (outcome, r.get("message_id"))
        assert preview[-1]["count"] == len(expected) == len(preview) - 1
        assert {r["asset_id"]: (r["outcome"], r.get("message_id")) for r in preview[:-1]} == expected, (preview, actual)
        for k in ("change", "no_op", "skipped", "error"):
            assert preview[-1][k] == sum(x[0] == k for x in expected.values())
        return preview

    assert compare("meta.set", "sources", "--add-json", source)[-1]["change"] == 2
    assert compare("meta.set", "sources", "--add-json", source)[-1]["no_op"] == 2
    assert compare("meta.set", "sources", "--confirm-json", source)[-1]["no_op"] == 2
    assert compare("meta.set", "sources", "--remove-json", source)[-1]["change"] == 2
    assert compare("tag.add", "sample")[0]["fields"] == ["tags"]
    compare("tag.replace", "--value-json", '["other"]', "--yes")
    compare("tag.remove", "other")
    compare("category.add", "--segment", "A")
    compare("category.replace", "--value-json", '["A"]', "--branch-to-json", '["New"]', "--yes")
    compare("category.replace", "--value-json", '[["B"]]', "--yes")
    compare("category.remove", "--segment", "B")
    compare("meta.set", "title", "--value-json", '"Name"')
    compare("meta.clear", "title", "--yes")
    link = json.dumps(dict(rel="source", url="https://example.invalid/"))
    for flag in ("--add-json", "--remove-json"):
        assert compare("meta.set", "links", flag, link)[-1]["change"] == 2
        assert compare("meta.set", "links", flag, link)[-1]["no_op"] == 2
    author_item = json.dumps(dict(name="Pat"))
    for flag in ("--add-json", "--remove-json"):
        assert compare("meta.set", "authors", flag, author_item)[-1]["change"] == 2
        assert compare("meta.set", "authors", flag, author_item)[-1]["no_op"] == 2
    definition = dict(name="Choice", type="multi_enum", scopes=["asset"],
                      options=[dict(id=x, label=x) for x in ("x", "y")])
    field = call("field", "define", lib, "--value-json", json.dumps(definition), schema=None)[0]["object"]["id"]
    compare("field.set", field, "--value-json", '["x","y"]')
    assert compare("field.set", field, "--value-json", '["y","x"]')[-1]["no_op"] == 2
    compare("field.propagate", field)
    compare("field.clear", field, "--yes")
    first = call("meta", "bulk", "tag.add", lib, "blue", *pick)
    assert [r["asset_id"] for r in first[:-1]] == [a, b]
    assert first[-1]["outcome"] == "completed"
    duplicate = call("meta", "bulk", "tag.add", lib, "BLUE", "--by-key", *pick)
    assert all(row["outcome"] == "no_op" for row in duplicate[:-1])
    spelling = call("meta", "bulk", "tag.replace", lib, "--value-json", '"blue"', "--to", "BLUE",
                    "--by-key", "--yes", *pick)
    assert all(row["outcome"] == "changed" for row in spelling[:-1])
    with closing(sqlite3.connect(lib / ".am/index.sqlite")) as db:
        assert db.execute("SELECT tag FROM asset_tags WHERE tag_key='blue'").fetchall() == [("BLUE",)] * 2
    with closing(sqlite3.connect(lib / ".am/state.sqlite")) as db, db:
        assert db.execute("SELECT state FROM jobs WHERE type='dev.probe'").fetchone()[0] == "queued"
        db.execute("DELETE FROM jobs WHERE type='dev.probe'")
    preview = compare("suggestion.confirm", "--id", "1", "--id", "2")
    assert preview[0]["fields"] == ["tags"]
    compare("suggestion.dismiss", "--id", "3")
    assert compare("suggestion.dismiss", "--id", "3")[-1]["no_op"] == 1
    compare("suggestion.reject", "--all")
    assert [s["state"] for s in call(*listing, schema=suggestions)[0]["items"]] == ["dismissed"] * 2
    call("meta", "bulk", "meta.set", lib, "title", "--value-json", '"New"', "--query",
         '{"v":1,"where":null,"scope":"library"}')
    with closing(sqlite3.connect(lib / ".am/index.sqlite")) as db, db:
        db.execute("""INSERT INTO suggestions(id,asset_id,owner_scope,owner_id,target_json,value_json,
            handler,handler_version,content_key,candidate_key,basis_key,created_at)
            VALUES (5,?,'asset',?,?,?,'test','1','content','5','basis','2026-12-21T00:00:00Z')""",
                   (a, a, json.dumps(dict(kind="standard", field="title")), json.dumps("Confirmed")))
    call("suggestion", "confirm", lib, a, "--id", "5")
    call("meta", "clear", lib, a, "title", "--drop-claims", "--yes", schema=None)
    call("library", "trash", lib, *pick)
    compare("tag.add", "in-trash", code=3)
    call("library", "restore", lib, *pick)
    # Synthetic manifests only. Preserve the source files of the test corpus.
    for asset in (a, b):
        path = lib / "assets" / asset[-2:] / (asset + ".zip")
        with zipfile.ZipFile(path) as archive:
            files = {n: archive.read(n) for n in archive.namelist()}
        doc = json.loads(files["manifest.json"])
        if asset == a:
            author = str(uuid.uuid4())
            meta = doc["asset"].setdefault("metadata", {})
            meta["authors"] = [dict(id=author, name="Protected")]
            meta["claims"] = [dict(id=str(uuid.uuid4()), relation="supports_selected", method="user_input",
                                   created_at=doc["asset"]["created_at"],
                                   target=dict(kind="standard_item", field="authors", item_id=author))]
        else:
            doc["format"]["version"]["minor"] = 1
        files["manifest.json"] = json.dumps(doc).encode()
        with zipfile.ZipFile(path, "w") as archive:
            for name, content in files.items():
                archive.writestr(name, content)
    # Adding a second author must preserve the first author's supporting claim.
    ids.write_text(a + "\n", encoding="utf8")
    assert compare("meta.set", "authors", "--add-json", author_item, "--drop-claims")[-1]["change"] == 1
    ids.write_text(a + "\n" + b + "\n" + str(uuid.uuid4()), encoding="utf8")
    errors = compare("meta.clear", "authors", "--yes", code=3)
    assert [r["message_id"] for r in errors[:-1]] == [
        "am.metadata.value_referenced", "am.repo.write_unsupported_version", "am.repo.not_found"]
    ids.write_text(a + "\n" + b + "\n", encoding="utf8")
    call("library", "trash", lib, *pick)
    call("library", "purge", lib, *pick, "--yes")
    queued = call("meta", "bulk", "tag.remove", lib, "blue", *pick, "--enqueue")
    assert len(queued) == 1 and queued[0]["outcome"] == "queued"
    call("jobs", "run", lib, code=3, schema=None)
    ids.write_text(str(uuid.uuid4()), encoding="utf8")
    assert call("meta", "bulk", "tag.remove", lib, "blue", *pick, code=3)[0]["outcome"] == "skipped"


with Workspace(args.work) as workspace:
    check(workspace.path)
    workspace.succeed()
