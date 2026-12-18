"""T-086. Compare raw find-result.v1 streams on a disposable query-v1 library."""
import argparse
from contextlib import closing
import hashlib
import json
from pathlib import Path
import re
import sqlite3
import subprocess
from tempfile import TemporaryDirectory


# Keep the case names, directions and page size of measure_catalog_query.cpp.
PAGES = {
    "sort_title": ["--sort", "title:asc"],
    "sort_added": ["--sort", "added:desc"],
    "sort_modified": ["--sort", "modified:desc"],
    "sort_files": ["--sort", "files:desc"],
    "sort_size": ["--sort", "size:desc"],
    "sort_relevance": ["Model", "--sort", "relevance:desc"],
    "common_word": ["Model"],
    "rare_word": ["99998"],
    "trigram": ["name:file_3.stl"],
    "three_conditions": ['format:stl files:>2 -tag:"Model 0"'],
}
TOTALS = {
    "tag_facet": ["--facets", "tag"],
    "format_facet": ["--facets", "format"],
    "four_facets": ["--facets", "tag,format,category,source"],
    "count": ["--count"],
}
ERRORS = {
    "parse_error": (['я😀 "oops'], None),
    "invalid_value": (["size:18446744073709551616"], None),
    "too_complex": ([" ".join(["word"] * 300)], None),
    "cursor_invalid": (["--after", "not-a-cursor"], None),
    "scope_unsupported": (["--query-json", "-"], b'{"v":1,"where":null,"scope":"all"}'),
}


def find(exe, library, options, expected_error=None, stdin=None, *, exact=False):
    proc = subprocess.run([exe, "find", library, "--json", *options], input=stdin, capture_output=True)
    if expected_error:
        assert proc.returncode and json.loads(proc.stdout)["error"]["message_id"] == "am.query." + expected_error, (
            proc.returncode, proc.stdout[:400], proc.stderr[:400])
        return proc.returncode, proc.stdout
    assert proc.returncode == 0, (proc.returncode, proc.stderr[:400])
    lines = proc.stdout.splitlines(keepends=True)
    assert json.loads(lines[0])["type"] == "header"
    summary = json.loads(lines[-1])
    assert summary["type"] == "summary"
    cursor = summary["next_cursor"]
    if exact:
        return proc.stdout, cursor, len(lines) - 2
    # Never decode and serialize an output line for comparison, even on Windows.
    lines[0], changed = re.subn(rb'("index_generation":)[0-9]+', rb'\g<1>0', lines[0])
    assert changed == 1
    if cursor is not None:
        assert cursor
        lines[-1], changed = re.subn(rb'("next_cursor":)"[A-Za-z0-9_-]+"', rb'\g<1>"cursor"', lines[-1])
        assert changed == 1
    return b"".join(lines), cursor, len(lines) - 2


def collect(exe, library, scratch, compare, *, exact=False):
    counts = {}
    sample = None

    def check(name, page, data, rows):
        path = scratch / f"{name}-{page}.jsonl"
        if compare:
            assert path.read_bytes() == data, (name, page)
        else:
            path.write_bytes(data)
        stats = counts.setdefault(name, dict(pages=0, rows=0, bytes=0, digest=hashlib.sha256()))
        stats["pages"] += 1
        stats["rows"] += rows
        stats["bytes"] += len(data)
        stats["digest"].update(data)

    for name, options in {**PAGES, **TOTALS}.items():
        cursor = None
        page = 0
        while True:
            request = options + (["--after", cursor] if cursor else [])
            data, cursor, rows = find(exe, library, request, exact=exact)
            check(name, page, data, rows)
            if name == "sort_title" and page == 0:
                sample = cursor
            if cursor is None:
                if name == "sort_title":
                    check("late_title_page", 0, data, rows)
                break
            assert name in PAGES and rows == 100 and page < 100
            page += 1
    for stats in counts.values():
        stats["sha256"] = stats.pop("digest").hexdigest()
    assert len(counts) == 15 and sample
    errors = {}
    for name, (args, stdin) in {**ERRORS, "cursor_stale": (["--after", sample], None)}.items():
        code, raw = find(exe, library, args, name, stdin)
        errors[name] = (code, raw)
    return counts, sample, errors


def snapshot(library, version):
    with closing(sqlite3.connect((library / ".am/index.sqlite").as_uri() + "?mode=ro", uri=True)) as db:
        assert db.execute("PRAGMA user_version").fetchone() == (version,)
        instance, = db.execute("SELECT value FROM meta WHERE key='index_instance'").fetchone()
        assets = db.execute("SELECT asset_id, revision, rel_path, manifest_sha256 FROM assets ORDER BY asset_id").fetchall()
    assert len(assets) == 10000
    hashes = {p.relative_to(library).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
              for folder in ("assets", "trash") for p in (library / folder).rglob("*.zip")}
    assert set(hashes) == {row[2] for row in assets}
    return instance, assets, hashes


def compare(before, after, library, *, exact=False):
    if not __debug__:
        raise RuntimeError("Byte comparison requires Python assertions")
    folder = ".cache/t087" if exact else ".cache/t086"
    if not library.is_relative_to(Path(__file__).resolve().parents[2] / folder):
        raise ValueError(f"Expected a disposable library under {folder}")
    descriptor = json.loads(library.with_name(library.name + ".gen.json").read_bytes())
    assert descriptor["profile"] == "query-v1" and descriptor["count"] == 10000 and descriptor["seed"] == 1
    with TemporaryDirectory(dir=library.parent) as scratch:
        if exact:
            original = snapshot(library, 4)
            counts, cursor, errors = collect(before, library, Path(scratch), False, exact=True)
            assert snapshot(library, 4) == original
            actual, new_cursor, new_errors = collect(after, library, Path(scratch), True, exact=True)
            assert (actual, new_cursor, new_errors) == (counts, cursor, errors)
            assert snapshot(library, 4) == original
            return dict(cases=counts, zip_and_revision_matches=len(original[2]), index_instance=original[0],
                        instance_changed=False, exact=True,
                        errors={k: dict(exit_code=c, sha256=hashlib.sha256(b).hexdigest())
                                for k, (c, b) in errors.items()})
        instance, assets, hashes = snapshot(library, 3)
        counts, cursor, errors = collect(before, library, Path(scratch), False)
        rebuilt = json.loads(subprocess.check_output([after, "library", "rebuild", library, "--json"]))
        assert rebuilt["indexed"] == len(assets) and not rebuilt["skipped"]
        new_instance, new_assets, new_hashes = snapshot(library, 4)
        assert new_instance != instance and new_assets == assets and new_hashes == hashes
        find(after, library, [*PAGES["sort_title"], "--after", cursor], "cursor_stale")
        actual, _, new_errors = collect(after, library, Path(scratch), True)
        assert actual == counts and new_errors == errors
        return dict(cases=counts, zip_and_revision_matches=len(hashes), instance_changed=True,
                    v3_cursor="am.query.cursor_stale",
                    errors={name: dict(exit_code=code, sha256=hashlib.sha256(raw).hexdigest())
                            for name, (code, raw) in errors.items()})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exact-v4", action="store_true", help="T-087: same v4 index, no masked bytes")
    for option in ("before", "after", "library"):
        parser.add_argument("--" + option, type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(compare(args.before.resolve(), args.after.resolve(), args.library.resolve(),
                             exact=args.exact_v4), indent=2))
