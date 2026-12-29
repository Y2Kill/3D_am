"""K-62. Real find processes, disposable libraries and versioned JSON Lines."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import tomllib


def snapshot(libraries):
    # A WAL reader may leave empty sidecars. Pending content would be a write.
    return {p: hashlib.sha256(p.read_bytes()).digest()
            for root in libraries for p in root.rglob("*")
            if p.is_file() and not p.name.endswith(".sqlite-shm")
            and not (p.name.endswith(".sqlite-wal") and not p.stat().st_size)}


def main():
    parser = argparse.ArgumentParser()
    for arg in ("am", "generator", "work"):
        parser.add_argument("--" + arg, type=Path, required=True)
    parser.add_argument("--pylib")
    args = parser.parse_args()
    if args.pylib:
        sys.path.insert(0, args.pylib)
    import jsonschema
    from referencing import Registry, Resource

    schemas = Path(__file__).resolve().parents[2] / "schemas"
    registry = Registry()
    for v in (1, 2):
        schema = json.loads((schemas / f"query.v{v}.schema.json").read_bytes())
        registry = registry.with_resource(schema["$id"], Resource.from_contents(schema))
    validator = jsonschema.Draft202012Validator(
        json.loads((schemas / "find-result.v3.schema.json").read_bytes()), registry=registry)

    def find(*options, code=0, query=None):
        cmd = [args.am, "find", *options, "--json", "--no-log"]
        stdin = None
        if query:
            cmd.extend(["--query-json", "-"])
            stdin = json.dumps(query).encode()
        proc = subprocess.run(cmd, input=stdin, capture_output=True)
        assert proc.returncode == code, (cmd, code, proc.returncode, proc.stdout[:500], proc.stderr)
        return proc

    def multi(*options, **kwargs):
        proc = find(*options, **kwargs)
        rows = [json.loads(line) for line in proc.stdout.splitlines()]
        assert rows
        for record in rows:
            validator.validate(record)
        return rows

    args.work.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=args.work) as temp:
        root = Path(temp)
        a, b, c = libs = [root / name for name in ("one #", "two %", "три")]
        ids = []
        for lib in libs:
            flags = ["--assume-capabilities"] if sys.platform.startswith("linux") else []
            # The generator uses narrow argv on Windows. Exercise the CLI's
            # Unicode handling independently of the system ANSI code page.
            generated = root / ("lib" + str(len(ids)))
            subprocess.run([args.generator, "--out", generated, "--count", "4", "--profile", "query-v1",
                            "--trash-fraction", "0", "--json", *flags], check=True)
            generated.rename(lib)
            ids.append(tomllib.loads((lib / "am-library.toml").read_text("utf8"))["library_id"])

        settings = root / "config"
        settings.mkdir()
        def hint(code, *words):
            result = subprocess.run([args.am, "find", *words, "--no-log"], capture_output=True, encoding="utf8")
            assert result.returncode == code and "no_libraries" not in result.stderr
            return result.stderr

        for message in (hint(2), hint(4, "--all-libraries", "--config-dir", settings)):
            assert "am find <library> [expression]" in message and 'am find "My library" chair' in message
        assert "connected" in hint(4, root / "gone", "--also", root / "absent")
        config = settings / "libraries.toml"
        current = f"version=1\nlibrary_id='{ids[0]}'\npath={json.dumps(a.as_posix())}\n"
        connected = f"[[connected]]\nlibrary_id='{ids[1]}'\npath={json.dumps(b.as_posix())}\nname='Second'\n"
        config.write_text(current, "utf8")
        saved = ["--all-libraries", "--config-dir", settings]
        for options in (["--limit", "1"], ["review:pending"], ["--count", "--facets", "tag,review"]):
            assert find(*saved, *options).stdout == find(a, *options).stdout
        query = dict(v=1, scope="all", where=None)
        error = find(a, query=query, code=4)
        assert json.loads(error.stdout)["error"]["message_id"] == "am.query.scope_unsupported"
        assert b"--also" in error.stderr and b"--all-libraries" in error.stderr
        before = snapshot(libs)
        config.write_text(current + connected, "utf8")
        explicit = [a, "--also", b]
        page = multi(*explicit, "--limit", "3")
        assert page == multi(*saved, "--limit", "3", query=query)
        assert page[0]["query"]["scope"] == "all"
        assert [lib["library_id"] for lib in page[0]["libraries"]] == ids[:2]
        rest = multi(*saved, "--after", page[-1]["next_cursor"])
        all_rows = page[1:-1] + rest[1:-1]
        assert len({(r["library_id"], r["asset_id"]) for r in all_rows}) == len(all_rows) == 8
        for expression in ("health:ok", "-health:warn", "review:pending"):
            assert multi(*saved, expression) == multi(a, expression, "--also", b)
        assert multi(*explicit, "--print-query")[0]["query"] == query | {
            "sort": {"dir": "desc", "key": "added"}, "trash": "exclude"}
        counts = multi(*explicit, "--also", c, "--count", "--facets", "review,tag")
        assert counts[-1]["count"] == 12
        partial = multi(*explicit, "--also", root / "offline", code=3)
        assert partial[0]["libraries"][-1]["state"] == "offline"
        assert partial[1:-1] == all_rows
        failed = multi(root / "gone", "--also", root / "absent", code=4)
        assert failed[0]["error"]["message_id"] == "am.query.no_libraries"
        copy = root / "copy"
        shutil.copytree(a, copy)
        problem = multi(a, "--also", copy, code=4)[0]["error"]
        assert problem["message_id"] == "am.query.duplicate_library"
        assert all(path.as_posix() in problem["detail"] for path in (a, copy))
        config.write_text(current + connected.replace(ids[1], ids[2]), "utf8")
        assert multi(*saved, code=3)[0]["libraries"][1]["state"] == "wrong_library"
        config.write_text(current + "[[connected]]\npath=2\n" + connected, "utf8")
        assert b"libraries.toml" in find(*saved, code=3).stderr
        assert multi(*saved, code=3)[1:-1] == all_rows
        find(*saved, "one", "two", code=2)
        find(*saved, "--also", a, code=2)
        assert snapshot(libs) == before
    print("PASS multi-library CLI, v3, read-only files and single-library compatibility")


if __name__ == "__main__":
    main()
