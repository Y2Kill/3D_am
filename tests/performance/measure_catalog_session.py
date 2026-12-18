"""T-087. Run on disposable query-v1 libraries in .cache/t087. No product thresholds."""
import argparse
from contextlib import closing
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import shutil
import sqlite3
import sys
from tempfile import TemporaryDirectory
import uuid
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from run_scale import measured, stats, environment

WORK = Path(__file__).resolve().parents[2] / ".cache/t087"


def check_space():
    free = shutil.disk_usage(WORK).free
    if free < 10 * 1024**3:
        raise RuntimeError("T-087 C-13: low disk space")
    return free


def sha(data):
    return hashlib.sha256(data).hexdigest()


def run(args):
    library = args.library.resolve()
    if not __debug__ or not library.is_relative_to(WORK) or library == WORK:
        raise ValueError("Expected an isolated test library and enabled assertions")
    manifest = json.loads(library.with_name(library.name + ".gen.json").read_bytes())
    assert manifest["seed"] == 1 and manifest["profile"] == "query-v1"
    report = dict(task="T-087", started=datetime.now(timezone.utc).isoformat(), free_before=check_space(),
                  parameters=manifest, environment=environment(WORK, args.storage, False),
                  binary_sha256=sha(args.measure.read_bytes()), cli_sha256=sha(args.am.read_bytes()))
    with TemporaryDirectory(dir=WORK) as temp:
        scratch = Path(temp)
        request = scratch / "request.json"
        for key in ("TMP", "TEMP", "TMPDIR", "AM_LOG_DIR"):
            os.environ[key] = str(scratch)

        def execute(action, **params):
            check_space()
            request.write_text(json.dumps(params), encoding="utf8")
            duration, data = measured([args.measure, action, scratch if action == "codecs" else library,
                                       request], scratch)
            value = json.loads(data)
            check_space()
            return duration, value

        if args.mode == "catalog":
            assert manifest["count"] == 250000 and "images_ppm" not in manifest
            report["process"], result = execute("catalog")
            assert result["library"]["count"] == 247500
            report["session"] = result
            for row in result["page"].values():
                samples = []
                cmd = [args.am, "find", library, "--sort", "added:desc", "--limit", "100", "--json"]
                cursor = row.pop("after")
                if cursor:
                    cmd += ["--after", cursor]
                expected = row.pop("ids")
                for i in range(21):
                    check_space()
                    timing, output = measured(cmd, scratch)
                    stream = [json.loads(line) for line in output.splitlines()]
                    assert stream[0]["index_generation"] == result["library"]["index_generation"]
                    assert [r["asset_id"] for r in stream[1:-1]] == expected
                    if i:
                        samples.append(timing)
                row["am_find"] = stats(samples)
                row["id_order_sha256"] = sha("".join(expected).encode())
        else:
            assert manifest["count"] == 10000 and manifest["images_ppm"] > 0
            with closing(sqlite3.connect((library / ".am/index.sqlite").as_uri()+"?mode=ro", uri=True)) as db:
                rows = db.execute("""SELECT a.asset_id, a.rel_path, f.storage_path, f.sha256
                    FROM assets a JOIN files f USING(asset_id)
                    WHERE a.in_trash=0 AND f.name IN ('generated.png','generated.jpg')
                    ORDER BY a.asset_id LIMIT 100""").fetchall()
            assert len({r[3] for r in rows}) == len(rows) == 100
            ids = [r[0] for r in rows]
            for asset, relative, path, digest in rows:
                assert str(uuid.UUID(asset)) == asset
                assert (library / relative).resolve().is_relative_to(library)
                with zipfile.ZipFile(library / relative) as archive:
                    data = archive.read(path)
                assert sha(data) == digest
                (scratch / asset).write_bytes(data)
            report["id_order_sha256"] = sha("".join(ids).encode())
            report["png"] = sum(r[2].endswith(".png") for r in rows)
            report["jpeg"] = len(rows) - report["png"]
            report["thumbnails"] = {}
            for size in (256, 512):
                series = report["thumbnails"][str(size)] = {}
                _, codecs = execute("codecs", ids=ids, size=size)
                series["codecs"] = codecs
                keys = [sha(f"thumb-v1:{r[3]}:{size}".encode()) for r in rows]
                for threads in (1, args.threads):
                    samples = series[str(threads)] = {}
                    for key in keys:
                        file = library / ".am/cache/thumbs" / key[:2] / (key + ".webp")
                        # Only these 100 generated, content-addressed files may be evicted.
                        assert file.resolve() == file
                        file.unlink(missing_ok=True)
                    for warm in (False, True):
                        process, result = execute("thumbnails", ids=ids, threads=threads, size=size, warm=warm)
                        assert result.pop("keys") == keys
                        assert result.pop("encoded_bytes") == [c["q80"] for c in codecs]
                        result["peak_working_set_bytes"] = process["peak_memory_bytes"]
                        samples["disk_hit" if warm else "cold"] = result
        report["free_after"] = check_space()
        report["ended"] = datetime.now(timezone.utc).isoformat()
        args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["catalog", "thumbnails"])
    parser.add_argument("--threads", type=int, default=4, help="Worker count hypothesis")
    parser.add_argument("--storage", default="unspecified")
    for arg in ("am", "measure", "library", "output"):
        parser.add_argument("--"+arg, type=Path, required=True)
    run(parser.parse_args())
