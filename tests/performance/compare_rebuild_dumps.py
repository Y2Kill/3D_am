"""Compare full SQLite dumps from two rebuild binaries on an offline synthetic library."""
import argparse
from contextlib import closing
import filecmp
import hashlib
import json
from pathlib import Path
import shutil
import sqlite3
import subprocess


def generation(connection):
    value, = connection.execute("SELECT value FROM meta WHERE key='index_generation'").fetchone()
    return int(value)


def rebuild(binary, library, expected):
    output = subprocess.check_output([binary, "library", "rebuild", library, "--json"])
    report = json.loads(output)
    if report["indexed"] != expected or report["skipped"]:
        raise ValueError(f"Incomplete rebuild: {report}")


FTS = ("fts_assets", "fts_names", "fts_docs")


def logical_rows(connection):
    for table in FTS:
        connection.execute(f"INSERT INTO {table}({table}) VALUES('integrity-check')")
        connection.execute(f"CREATE VIRTUAL TABLE temp.vocab USING fts5vocab(main, {table}, instance)")
        try:
            for section, query in (
                ("rows", f"SELECT rowid,* FROM {table} ORDER BY rowid"),
                ("terms", "SELECT term,doc,col,offset FROM temp.vocab ORDER BY term,doc,col,offset"),
            ):
                yield f"-- {table} {section}"
                for row in connection.execute(query):
                    yield json.dumps(row, ensure_ascii=False, separators=(",", ":"))
        finally:
            connection.execute("DROP TABLE temp.vocab")


def online_dump(connection):
    # Keep all DDL, FTS content, ownership maps and non-FTS rows.
    ignored = tuple(f'INSERT INTO "{table}_{suffix}" VALUES(' for table in FTS
                    for suffix in ("data", "idx", "docsize", "config"))
    for sql in connection.iterdump():
        if not sql.startswith(ignored):
            yield sql
    # This is the disposable working copy. The integrity commands need a
    # writable handle, but none of their changes should survive comparison.
    connection.execute("BEGIN")
    try:
        yield from logical_rows(connection)
    finally:
        connection.rollback()


def dump(connection, path, online=False):
    omitted = set()
    digest = hashlib.sha256()
    prefixes = {f"""INSERT INTO "meta" VALUES('{key}',""": key
                for key in ("index_instance", "rebuilt_at")}
    with path.open("xb") as output:
        for sql in (online_dump(connection) if online else connection.iterdump()):
            key = next((name for prefix, name in prefixes.items() if sql.startswith(prefix)), None)
            if key is not None:
                if key in omitted:
                    raise ValueError(f"Repeated metadata key: {key}")
                omitted.add(key)
                continue
            line = (sql + "\n").encode("utf-8")
            output.write(line)
            digest.update(line)
    if omitted != set(prefixes.values()):
        raise ValueError(f"Unexpected metadata dump syntax: matched {omitted}")
    return digest.hexdigest()


def compare(before, after, source, work, online=False):
    descriptor = json.loads(Path(str(source) + ".gen.json").read_text(encoding="utf-8"))
    expected = descriptor["count"]
    if work.is_relative_to(source):
        raise ValueError("Choose a new working directory outside the source library")
    work.mkdir(parents=True, exist_ok=False)
    library = work / "library"
    shutil.copytree(source, library)
    for folder in ("assets", "trash"):
        for original in (source / folder).rglob("*.zip"):
            copied = library / original.relative_to(source)
            if copied.stat().st_mtime_ns != original.stat().st_mtime_ns:
                raise ValueError(f"ZIP timestamp changed during copy: {original.name}")
    index = library / ".am" / "index.sqlite"
    with closing(sqlite3.connect(index)) as db:
        version, = db.execute("PRAGMA user_version").fetchone()
    if version != (5 if online else 3):
        rebuild(before, library, expected)

    # Restore through SQLite backup so the main database and WAL form one snapshot.
    snapshot = work / "initial.sqlite"
    with closing(sqlite3.connect(index)) as db, closing(sqlite3.connect(snapshot)) as saved:
        db.backup(saved)
        initial = generation(saved)
    results = {}
    for label, binary in (("before", before), ("after", after)):
        with closing(sqlite3.connect(snapshot)) as saved, closing(sqlite3.connect(index)) as db:
            saved.backup(db)
        rebuild(binary, library, expected)
        path = work / f"{label}.sql"
        uri = index.as_uri() + ("?mode=rw" if online else "?mode=ro")
        with closing(sqlite3.connect(uri, uri=True)) as db:
            current = generation(db)
            if current != initial + 1:
                raise ValueError(f"{label}: generation {initial} -> {current}")
            results[label] = {"generation": current, "sha256": dump(db, path, online), "bytes": path.stat().st_size}
    if not filecmp.cmp(work / "before.sql", work / "after.sql", shallow=False):
        raise ValueError(f"Different rebuild dumps in {work}")
    return {"assets": expected, "sqlite": sqlite3.sqlite_version, "initial_generation": initial,
            "byte_equal": True, **results}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("before", "after", "library", "work"):
        parser.add_argument("--" + option, required=True, type=Path)
    parser.add_argument("--online", action="store_true", help="Compare v5 FTS rows and positions across job batches")
    args = parser.parse_args()
    print(json.dumps(compare(args.before.resolve(), args.after.resolve(),
                             args.library.resolve(), args.work.resolve(), args.online), indent=2))
