"""ADR-0058. Public file operations, recovery and private paths."""
import argparse
from contextlib import closing
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import uuid
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "support"))
import scratch


@scratch.runner
def main():
    parser = argparse.ArgumentParser()
    for option in ("am", "helper", "work", "pylib"):
        parser.add_argument("--"+option, required=True, type=Path)
    args = parser.parse_args()
    sys.path.insert(0, str(args.pylib))
    import jsonschema
    work = scratch.own(args.work.resolve() / str(uuid.uuid4()))
    work.mkdir(parents=True)
    env = os.environ.copy()
    for name in ("HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "TMP", "TEMP", "TMPDIR", "XDG_STATE_HOME"):
        env[name] = str(work)
    logs = work / "logs"
    logs.mkdir()
    env["AM_LOG_DIR"] = str(logs)
    lib = work / "library"
    schemas = Path(__file__).resolve().parents[2] / "schemas"
    validators = {}
    for name in ("asset-files", "asset-files-result"):
        schema = json.loads((schemas / (name+".v1.schema.json")).read_text(encoding="utf8"))
        jsonschema.Draft202012Validator.check_schema(schema)
        validator = jsonschema.Draft202012Validator(schema)
        validator.validate(json.loads((schemas / "examples" / (name+".v1.example.json")).read_text(encoding="utf8")))
        validators["am-"+name] = validator

    def run(*args_, code=0, text=False):
        proc = subprocess.run([args.am, *map(str, args_), *([] if text else ["--json"])],
                              env=env, cwd=work, encoding="utf8", capture_output=True, timeout=180)
        assert proc.returncode == code, (args_, proc.returncode, proc.stdout, proc.stderr)
        assert "private-folder" not in proc.stderr, proc.stderr
        return proc.stdout

    def command(action, *args_, code=0):
        words = ["create-asset"] if action == "create" else ["files", action]
        output = run("library", *words, lib, *args_, code=code)
        assert "private-folder" not in output
        result = json.loads(output)
        validators[result["format"]].validate(result)
        if "exit_code" in result:
            assert result["exit_code"] == code and result["action"] == action
        return result

    seed = json.loads(subprocess.check_output([args.helper, "seed", lib, "-", "1"], env=env, cwd=work))
    with closing(sqlite3.connect(lib / ".am/state.sqlite")) as db, db:
        db.execute("DELETE FROM jobs WHERE type='dev.probe'")
    initial = command("list", seed["assets"][0])
    assert len(initial["files"]) == 1
    if os.name != "nt":
        denied = command("create", "--title", "Blocked", code=4)
        assert denied["error"]["message_id"] == "am.library.storage_read_only", denied
        return

    private = work / "private-folder"
    private.mkdir()
    src, other = private / "模型.png", private / "second.png"
    src.write_bytes(b"original")
    other.write_bytes(src.read_bytes())
    for words in (("--title", " "), ("--title", "A", "--tag", "x", "--tag", "x"),
                  ("--title", "A", "--category", "x", "--category-json", '["x"]'),
                  ("--title", "A", "--category-json", "bad")):
        command("create", *words, code=2)
    command("create", "--title", "A", private, code=4)
    dup = command("create", "--title", "A", "--keep-duplicates", src, src, code=4)
    assert [item["position"] for item in dup["conflicts"]] == [1, 2]
    queued = command("create", "--title", "Waiting", "--enqueue-only")
    assert queued["outcome"] == "queued" and "revision" not in queued
    result = command("create", "--title", " Карта ", "--tag", "one", "--tag", "two",
                     "--category", "A/B", "--category-json", '["X","Y"]', src, other, "--verbose")
    asset = result["asset_id"]
    archive_path = lib / "assets" / asset[-2:] / (asset+".zip")
    original = archive_path.read_bytes()

    def text_error(*words):
        proc = subprocess.run([args.am, "library", *words], cwd=work, env=env,
                              encoding="utf8", capture_output=True, timeout=180)
        assert proc.returncode == 4 and "private-folder" not in proc.stderr, proc.stderr
        return proc.stderr

    missing = private / "missing.stl"
    assert "File 2 of 2 (missing.stl)" in text_error("create-asset", lib, "--title", "Test", src, missing)
    assert "File 2 of 2 (missing.stl)" in text_error("files", "add", lib, asset, src, missing)
    clash = text_error("files", "add", lib, asset, src, src)
    assert "File 1 of 2 (模型.png)" in clash and "File 2 of 2 (模型.png)" in clash and "position" not in clash
    fid = result["files"][0]["file_id"]
    assert "File 1 of 1 (missing.stl)" in text_error("files", "replace", lib, asset, fid, missing, "--yes")
    assert result["files"][1]["status"] == "skipped_duplicate" and result["files"][1]["file_id"] == fid
    with zipfile.ZipFile(archive_path) as archive:
        raw = archive.read("manifest.json")
        doc = json.loads(raw)
        assert b"private-folder" not in raw and len(doc["inputs"][0]["entries"]) == 1
        assert doc["asset"]["metadata"] == {"title": "Карта", "tags": ["one", "two"],
                                             "categories": [{"path": ["A/B"]}, {"path": ["X", "Y"]}]}
    job = json.loads(run("jobs", "show", lib, result["job_id"]))
    assert job["result"] == result and job["params"]["sources"][0]["path"] == str(src)
    assert json.loads(run("jobs", "show", lib, queued["job_id"]))["state"] == "queued"
    assert command("add", asset, "--cover", fid, other)["outcome"] == "no_op"
    assert not command("list", asset)["files"][0]["cover"]
    command("replace", asset, fid, other, code=2)
    command("remove", asset, fid, code=2)
    wrong = private / "test.jpeg"
    wrong.write_bytes(src.read_bytes())
    assert command("replace", asset, fid, wrong, "--yes")["outcome"] == "no_op"
    wrong.write_bytes(b"other")
    assert command("replace", asset, fid, wrong, "--yes", code=4)["error"]["message_id"] == "am.files.incompatible"
    assert "File 1 of 1 (test.jpeg)" in text_error("files", "replace", lib, asset, fid, wrong, "--yes")
    other.write_bytes(b"%PDF-1.7\n")
    command("replace", asset, fid, other, "--yes", code=4)
    assert archive_path.read_bytes() == original
    other.write_bytes(b"other")
    changed = command("add", asset, "--cover", fid, other)
    fid2 = changed["files"][0]["file_id"]
    assert command("list", asset)["files"][0]["cover"]
    assert fid in run("library", "files", "list", lib, asset, text=True)
    run("dedup", "run", lib, "--mode", "fast")
    replacement = command("replace", asset, fid, other, "--yes")
    assert replacement["files"][0]["status"] == "replaced"
    assert command("list", asset)["files"][0]["cover"]

    def check(count):
        run("library", "verify", lib, "--full")

        def search():
            rows = [json.loads(line) for line in run("find", lib, "Карта").splitlines()]
            return [(r["file_count"], r["content_bytes"], r["revision"]) for r in rows if r.get("asset_id") == asset]
        before = search()
        assert before and before[0][0] == count, before
        run("library", "rebuild", lib)
        assert search() == before
        assert len(command("list", asset)["files"]) == count
    check(2)
    command("remove", asset, fid, "--yes")
    assert not command("list", asset)["files"][0]["cover"]
    check(1)
    command("remove", asset, fid2, "--yes")
    check(0)
    refused = json.loads(run("library", "copy", lib, asset, code=4))
    assert refused["error"]["message_id"] == "am.repo.copy_history_unsupported"
    text = subprocess.run([args.am, "library", "copy", lib, asset], cwd=work, env=env,
                          capture_output=True, encoding="utf8", timeout=180)
    assert text.returncode == 4 and not text.stdout
    assert "deleted files" in text.stderr and "Export the current files" in text.stderr
    run("dedup", "run", lib, "--mode", "fast")
    (work / "export").mkdir()
    run("export", lib, asset, "--to", work / "export")
    backup = work / "backups"
    backup.mkdir()
    run("library", "backup", lib, "--to", backup)
    restored = work / "restored"
    run("library", "restore-backup", next(p for p in backup.iterdir() if p.is_dir()), "--to", restored)
    assert json.loads(run("library", "files", "list", restored, asset))["files"] == []
    run("library", "trash", lib, asset)
    assert command("list", asset)["files"] == []
    command("add", asset, src, code=4)
    assert src.read_bytes() == b"original"
    diagnostic = work / "diag.zip"
    run("diag", "export", diagnostic, "--log-dir", logs, "--library", lib)
    with zipfile.ZipFile(diagnostic) as bundle:
        for name in bundle.namelist():
            assert b"private-folder" not in bundle.read(name), name
    assert list(logs.iterdir())
    for log in logs.rglob("*"):
        if log.is_file():
            assert b"private-folder" not in log.read_bytes(), log


if __name__ == "__main__":
    main()
