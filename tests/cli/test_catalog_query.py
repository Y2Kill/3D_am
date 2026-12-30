"""K-62 independent set oracle and K-15 CLI JSON Lines contract."""
import argparse
from collections import Counter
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

def check_facets(am, library, typed):
    fields = ("tag", "category", "format", "source", "health")
    with closing(sqlite3.connect(library / ".am/index.sqlite")) as db, db:
        db.execute("UPDATE assets SET health='warn' WHERE rowid%3=0")
        if typed:
            # Neither the source name nor a value inside formats JSON is a unique key.
            db.execute("""INSERT INTO sources(asset_id,source_id,kind,name,url)
                          SELECT asset_id,'duplicate-name',kind,name,url FROM sources LIMIT 1""")
            db.execute("""UPDATE assets SET formats=json_insert(formats,'$[#]',json_extract(formats,'$[0]'))
                          WHERE asset_id=(SELECT asset_id FROM assets WHERE json_array_length(formats)>0 LIMIT 1)""")
        records = {}
        for asset, trash, health, formats in db.execute("SELECT asset_id,in_trash,health,formats FROM assets"):
            values = {f: set() for f in fields}
            values["health"].add(health)
            values["format"].update(json.loads(formats or "[]"))
            records[asset] = (bool(trash), values)
        for field, table, column in (("tag","asset_tags","tag"), ("category","asset_categories","path"),
                                     ("source","sources","name")):
            for asset, value in db.execute(f"SELECT asset_id,{column} FROM {table}"):
                if value:
                    records[asset][1][field].add(value)

    def eq(field, value):
        return {"field": field, "op": "eq", "value": value}

    # Each clause specifies its independent set predicate and which single facet
    # may omit it. A mixed OR group must remain present for every facet.
    tags = sorted({t for _, values in records.values() for t in values["tag"]})
    first, second = tags[:2]
    one = ("tag", eq("tag", first), lambda v: first in v["tag"])
    exclude = ("tag", {"not": eq("tag", first)}, lambda v: first not in v["tag"])
    either = ("tag", {"any":[eq("tag", first),eq("tag", second)]}, lambda v: bool(v["tag"] & {first,second}))
    fmt = ("format", eq("format","STL"), lambda v: "stl" in v["format"])
    src = ("source", eq("source","Studio 1"), lambda v: "Studio 1" in v["source"])
    health = ("health", eq("health","ok"), lambda v: "ok" in v["health"])
    path = json.loads(min(p for _, v in records.values() for p in v["category"]))[:1]
    category = ("category", eq("category",path), lambda v: any(json.loads(p)[:1]==path for p in v["category"]))
    mixed = (None, {"any":[one[1],fmt[1]]}, lambda v: one[2](v) or fmt[2](v))
    assert {trash for trash, _ in records.values()} == {True, False}
    for trash in ("exclude", "only", "include"):
        for clauses in ([], [one], [exclude], [either,src], [fmt], [category], [health], [mixed,category]):
            tree = {"all":[c[1] for c in clauses]} if clauses else None
            q = {"v":1, "where":tree, "trash":trash}
            summary = run([am,"find",library,"--json","--query-json","-","--facets",",".join(fields)],
                          stdin=json.dumps(q))[-1]
            expected = {}
            for field in fields:
                counter = Counter()
                for in_trash, values in records.values():
                    if trash != "include" and in_trash != (trash == "only"):
                        continue
                    if all(test(values) for own, _, test in clauses if own != field):
                        counter.update(values[field])
                ordered = sorted(counter.items(), key=lambda item: (-item[1], item[0].encode("utf-8")))[:50]
                expected[field] = [{"value":json.loads(v) if field=="category" else v,"count":n} for v,n in ordered]
            assert summary["facets"] == expected, (q, summary["facets"], expected)

def check_review(command, library, ids):
    # K-62, ADR-0053. Only the current-basis dismissal is authoritative.
    import jsonschema
    from referencing import Registry, Resource

    schemas = Path(__file__).resolve().parents[2] / "schemas"
    registry = Registry()
    for v in (1, 2, 3):
        schema = json.loads((schemas / f"query.v{v}.schema.json").read_text("utf8"))
        registry = registry.with_resource(schema["$id"], Resource.from_contents(schema))
    schema = json.loads((schemas / "find-result.v2.schema.json").read_text("utf8"))
    validator = jsonschema.Draft202012Validator(schema, registry=registry)

    def find(*args, **kwargs):
        rows = run([*command, *args], **kwargs)
        for row in rows:
            validator.validate(row)
        return rows

    asset, dismissed, group, file = sorted(ids)[:4]
    with closing(sqlite3.connect(library / ".am/index.sqlite")) as db, db:
        trash, = db.execute("SELECT asset_id FROM assets WHERE in_trash=1 LIMIT 1").fetchone()
        db.execute("UPDATE suggestions SET state='dismissed' WHERE candidate_key='keep'")
        db.execute("UPDATE assets SET health='warn' WHERE asset_id=?", (file,))
        db.executemany("""INSERT INTO suggestions(asset_id,owner_scope,owner_id,target_json,value_json,handler,
            handler_version,content_key,candidate_key,basis_key,created_at)
            VALUES (?,?,?,'{}','[]','test','1','content',?,'basis','2026-01-01T00:00:00Z')""",
            [(dismissed, "asset", dismissed, "hide"), (group, "group", "g", "a"),
             (group, "group", "g", "b"), (file, "file", "f", "c"), (trash, "asset", trash, "d")])
    with closing(sqlite3.connect(library / ".am/userdata.sqlite")) as db, db:
        db.execute("""INSERT INTO suggestion_decisions(decision_id,asset_id,owner_scope,owner_id,target_json,
            candidate_key,basis_key,created_at) VALUES ('hide',?,'asset',?,'{}','hide','basis','2026')""",
                   (dismissed, dismissed))
    expected = {asset: 1, group: 2, file: 1, trash: 1}
    all_rows = run([*command, "trash:include"])
    assert all(row["version"] == 1 for row in all_rows)
    assert {r["asset_id"]: r["suggestion_count"] for r in all_rows[1:-1] if r["suggestion_count"]} == expected
    for scope, matches in (("", set(expected) - {trash}), (" in:trash", {trash}), (" trash:include", set(expected))):
        rows = find("review:pending" + scope)
        assert {r["asset_id"] for r in rows[1:-1]} == matches
        assert rows[0]["query"]["v"] == 2
    assert {r["asset_id"] for r in find("-review:pending")[1:-1]} == ids - set(expected)
    for text, total in (("health:warn", 1), ("health:missing", 0), ("health:ok", 2)):
        header, summary = find(text, "--facets", "review")
        assert header["query"]["v"] == 1
        count = find(text + " review:pending", "--count")[-1]["count"]
        assert count == total
        assert summary["facets"]["review"] == [{"value": "pending", "count": count}]
    facets = find("health:warn -review:pending", "--facets", "health,review")[-1]["facets"]
    assert facets["review"][0]["count"] == 1
    assert facets["health"] == [{"value": "ok", "count": len(ids) - 3}]
    printed, = find("review:pending", "--print-query")
    assert printed["text"] == "review:pending"
    assert find("--query-json", "-", "--count", stdin=json.dumps(printed["query"]))[-1]["count"] == 3
    find("review:pending", "--after", "invalid", ok=False)
    assert run([*command, "review:foo"], ok=False)[0]["error"]["message_id"] == "am.query.invalid_value"
    # ADR-0066. Both rows belong to Review, but manual AND still intersects.
    with closing(sqlite3.connect(library / ".am/userdata.sqlite")) as db, db:
        db.executemany("INSERT INTO attention_marks VALUES (?, 'private', 'now', 'now')",
                       [(dismissed,), (group,), (trash,)])
    validator = jsonschema.Draft202012Validator(
        json.loads((schemas / "find-result.v4.schema.json").read_text("utf8")), registry=registry)
    for expr, matches in (("attention:marked", {dismissed, group}), ("-attention:marked", ids - {dismissed, group}),
                          ("attention:marked in:trash", {trash}), ("review:pending attention:marked", {group}),
                          ("review:pending OR attention:marked", {dismissed, group, asset, file})):
        rows = find(expr)
        assert rows[0]["query"]["v"] == 3 and {r["asset_id"] for r in rows[1:-1]} == matches
        assert "private" not in json.dumps(rows)
    for expr in ("review:pending OR attention:marked", "-attention:marked -review:pending", "health:ok"):
        facets = find(expr, "--facets", "review,attention")[-1]["facets"]
        assert facets["review"][0]["count"] == (2 if expr == "health:ok" else 3)
        assert facets["attention"] == [{"value": "marked", "count": 2}]
    find("attention:marked", "--after", "invalid", ok=False)
    legacy = run([*command, "health:ok", "--print-query"])
    assert legacy == run([*command, "--query-json", "-", "--print-query"],
                         stdin=json.dumps(dict(legacy[0]["query"], v=2)))


def main():
    parser = argparse.ArgumentParser()
    for key in ("am", "generator", "work"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--pylib")
    args = parser.parse_args()
    if args.pylib:
        sys.path.insert(0, args.pylib)
    args.work.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=args.work) as temp:
        library = Path(temp) / "lib # %"
        flags = ["--assume-capabilities"] if sys.platform.startswith("linux") else []
        run([args.generator, "--out", library, "--count", "25", "--profile", "query-v1",
             "--trash-fraction", "0.2", "--json", *flags])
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
                candidate_key,basis_key,created_at) VALUES ('test',?,'asset',?,'{}','dismiss','basis','2026-01-01T00:00:00Z')""",
                       (asset,asset))
            # A decision about another basis must not hide this open candidate.
            db.execute("""INSERT INTO suggestion_decisions(decision_id,asset_id,owner_scope,owner_id,target_json,
                candidate_key,basis_key,created_at) VALUES ('other',?,'asset',?,'{}','keep','old','2026-01-01T00:00:00Z')""",
                       (asset,asset))
        tokens = {"t": "tag:" + json.dumps(tag, ensure_ascii=False), "f": "format:stl", "s": 'src:"Studio 1"'}
        cases = [
            ("{t} {f}", tags & stls), ("{t} OR {f}", tags | stls),
            ("{t} AND {f}", tags & stls), ("{f} AND NOT {t}", stls - tags),
            ("NOT({t} OR {f})", ids - (tags | stls)),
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
        check_review(command, library, ids)
        check_facets(args.am, library, True)
        default = Path(temp) / "default"
        run([args.generator, "--out", default, "--count", "25", "--trash-fraction", "0.2", "--json", *flags])
        check_facets(args.am, default, False)
    print("PASS catalog query set oracle and CLI records")

if __name__ == "__main__":
    main()
