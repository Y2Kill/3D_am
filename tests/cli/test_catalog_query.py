"""K-62 independent set oracle and K-15 CLI JSON Lines contract."""
import argparse
from contextlib import closing
import json
from pathlib import Path
import sqlite3
import subprocess
import sys
from tempfile import TemporaryDirectory

def run(command, *, stdin=None, ok=True):
    proc = subprocess.run(command, input=stdin, capture_output=True, encoding="utf-8")
    assert (proc.returncode == 0) == ok, (command, proc.returncode, proc.stderr)
    return [json.loads(line) for line in proc.stdout.splitlines()]

def main():
    parser = argparse.ArgumentParser()
    for key in ("am", "generator", "work"):
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    args.work.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=args.work) as temp:
        library = Path(temp) / "lib # %"
        flags = ["--assume-capabilities"] if sys.platform.startswith("linux") else []
        run([args.generator, "--out", library, "--count", "25", "--profile", "query-v1", "--json", *flags])
        command = [args.am, "find", library, "--json"]
        with closing(sqlite3.connect(library / ".am/index.sqlite")) as db, db:
            ids = {a for a, in db.execute("SELECT asset_id FROM assets WHERE in_trash=0")}
            tag, = db.execute("SELECT tag FROM asset_tags GROUP BY tag ORDER BY count(*) DESC LIMIT 1").fetchone()
            tags = {a for a, value in db.execute("SELECT asset_id,tag FROM asset_tags") if value == tag}
            stls = {a for a, values in db.execute("SELECT asset_id,formats FROM assets") if "stl" in json.loads(values)}
            studios = {a for a, name in db.execute("SELECT asset_id,name FROM sources") if name == "Studio 1"}
            asset = min(ids)
            other = max(ids)
            field = "user:00000000-0000-4000-8000-000000000001"
            db.executemany("INSERT INTO asset_fields(asset_id,scope,owner_id,field_id,txt) VALUES(?,?,?,?,?)",
                           [(asset, "asset", asset, field, "blue"), (other, "file", "file-id", field, "blue")])
            insert = """INSERT INTO suggestions(asset_id,owner_scope,owner_id,target_json,value_json,handler,
                handler_version,content_key,candidate_key,basis_key,created_at)
                VALUES (?,'asset',?,'{}','"blue"','test','1','content',?,'basis','2026-01-01T00:00:00Z')"""
            db.executemany(insert, [(asset,asset,k) for k in ("dismiss","keep","keep")])
        with closing(sqlite3.connect(library / ".am/userdata.sqlite")) as db, db:
            db.execute("INSERT INTO collections(coll_id,name,created_at) VALUES('chosen','Chosen','2026-12-15T00:00:00Z')")
            db.executemany("INSERT INTO collection_items(coll_id,asset_id,added_at) VALUES('chosen',?,'2026-12-15T00:00:00Z')",
                           [(asset,), (other,)])
            db.execute("""INSERT INTO suggestion_decisions(decision_id,asset_id,owner_scope,owner_id,target_json,
                candidate_key,created_at) VALUES ('test',?,'asset',?,'{}','dismiss','2026-01-01T00:00:00Z')""",
                       (asset,asset))
        tokens = {"t": "tag:" + json.dumps(tag, ensure_ascii=False), "f": "format:stl", "s": 'src:"Studio 1"'}
        cases = [
            ("{t} {f}", tags & stls), ("{t} OR {f}", tags | stls),
            ("-{t}", ids - tags), ("({t} OR {f}) -{s}", (tags | stls) - studios),
            ("-({t} {f}) OR {s}", (ids - (tags & stls)) | studios),
            ("field:" + field, {asset}), ("field:" + field + "=blue", {asset}),
            ("field:" + field + "=Blue", set()), ("-field:" + field, ids - {asset}),
            ("collection:chosen", {asset, other}),
        ]
        for template, expected in cases:
            text = template.format(**tokens)
            rows = run([*command, text, "--limit", "1000"])
            assert rows[0]["type"] == "header" and rows[-1]["type"] == "summary"
            assert {r["asset_id"] for r in rows[1:-1]} == ids & expected, text
            via_json = run([*command, "--query-json", "-", "--count"], stdin=json.dumps(rows[0]["query"]))
            assert via_json[-1]["count"] == len(ids & expected)
        first = run([*command, "collection:chosen", "--limit", "1"])
        assert first[-1]["next_cursor"]
        with closing(sqlite3.connect(library / ".am/userdata.sqlite")) as db, db:
            db.execute("DELETE FROM collection_items WHERE coll_id='chosen' AND asset_id<>?", (first[1]["asset_id"],))
        last = run([*command, "collection:chosen", "--limit", "1", "--after", first[-1]["next_cursor"]])
        assert last[0]["index_generation"] == first[0]["index_generation"]
        assert len(last) == 2 and last[-1]["next_cursor"] is None
        rows = run(command)[1:-1]
        assert next(r["suggestion_count"] for r in rows if r["asset_id"] == asset) == 1
        assert all(r["source_count"] and r["formats"] for r in rows)
        assert run([args.am, "find", Path(temp)/"missing", "--json", "--print-query", "tag:x"])[0]["expressible"]
        assert run([*command, "--query-json", "-", "--print-query"], stdin='{"v":1,"where":null,"scope":"all"}')[0]["expressible"] is False
        assert run([*command, "--query-json", "-"], stdin='{"v":1,"where":null,"scope":"all"}', ok=False)[0]["error"]["message_id"] == "am.query.scope_unsupported"
    print("PASS catalog query set oracle and CLI records")

if __name__ == "__main__":
    main()
