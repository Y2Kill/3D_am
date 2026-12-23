"""K-63, K-64, K-65. Validate published records and actual ZIP/index transitions."""
import argparse
from contextlib import closing
import json
import os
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
    call("library", "purge", lib, *pick, "--enqueue", code=2, schema=None)
    if os.name != "nt":
        call("meta", "bulk", "tag.add", lib, "blue", *pick, code=4, schema=None)
        return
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
    confirmed = call("suggestion", "confirm", lib, a, "--id", "1", "--id", "2")
    assert len(confirmed) == 3 and confirmed[0]["revision"] == confirmed[1]["revision"]
    call("suggestion", "dismiss", lib, a, "--id", "3")
    call("meta", "bulk", "suggestion.reject", lib, "--all", *pick)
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
    call("library", "restore", lib, *pick)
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
