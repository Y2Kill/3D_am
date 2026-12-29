"""ADR-0058. Stop a real file job at a named commit point and let ordinary recovery finish it."""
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
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--helper", type=Path, required=True)
    args = parser.parse_args()
    work = scratch.own(args.work.resolve() / str(uuid.uuid4()))
    work.mkdir(parents=True)
    env = os.environ.copy()
    for name in ("HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "TMP", "TEMP", "TMPDIR", "XDG_STATE_HOME"):
        env[name] = str(work)
    points = ("after_lock", "after_prepared", "mid_write", "after_finish", "after_verify",
              "after_verified_journal", "before_replace", "after_replace", "after_committed_journal",
              "after_indexed_journal")
    for point in (*points, "empty"):
        root = work / point
        src = work / "payload.txt"
        src.write_bytes(b"payload")
        add = point != "empty"
        phase = point if add else "after_replace"
        child = subprocess.run([args.helper, "files_" + phase, root, src, str(int(add))],
                               cwd=work, env=env, capture_output=True, timeout=180)
        assert child.returncode == 85, (point, child)
        state = root / ".am/state.sqlite"
        with closing(sqlite3.connect(state)) as db:
            params, cp = db.execute("SELECT params_json,result_json FROM jobs WHERE state='running'").fetchone()
            p = json.loads(params)
            saved = json.loads(cp)["checkpoint"]
            assert saved["op_id"] == p["op_id"]
        if phase in points[5:]:
            src.unlink()
        resume = subprocess.run([args.helper, "files_resume", root], env=env, cwd=work,
                                capture_output=True, timeout=180)
        assert resume.returncode == 0 and json.loads(resume.stdout)["succeeded"] == 1, (point, resume)
        with closing(sqlite3.connect(state)) as db:
            status, result = db.execute("SELECT state,result_json FROM jobs").fetchone()
            assert status == "succeeded" and json.loads(result) == saved["result"], (point, status, result)
            assert db.execute("SELECT COUNT(*) FROM pending_ops").fetchone()[0] == 0
        paths = list((root / "assets").rglob("*.zip"))
        assert len(paths) == 1 and paths[0].stem == p["asset_id"]
        with zipfile.ZipFile(paths[0]) as archive:
            assert archive.testzip() is None
            doc = json.loads(archive.read("manifest.json"))
            assert doc["asset"]["revision"] == 1 + int(add) and len(doc["files"]) == int(add)
            assert [e["operation_id"] for e in doc["history"]["entries"]].count(p["op_id"]) == 1
        assert not list((root / ".am/.am-tmp").glob("*")), point
        if phase == "after_indexed_journal":
            # Replay the same durable checkpoint against a later, trashed asset.
            subprocess.run([args.helper, "files_later", root, p["asset_id"]], cwd=work, env=env,
                           capture_output=True, timeout=180, check=True)
            with closing(sqlite3.connect(state)) as db, db:
                db.execute("UPDATE jobs SET state='running',result_json=?,attempt=1 WHERE job_id=?",
                           (cp, saved["result"]["job_id"]))
            replay = subprocess.run([args.helper, "files_resume", root], cwd=work, env=env,
                                    capture_output=True, timeout=180, check=True)
            assert json.loads(replay.stdout)["succeeded"] == 1, replay
            with closing(sqlite3.connect(state)) as db:
                original = db.execute("SELECT result_json FROM jobs WHERE job_id=?",
                                      (saved["result"]["job_id"],)).fetchone()[0]
                assert json.loads(original) == saved["result"]
            with zipfile.ZipFile(root / "trash" / (p["asset_id"]+".zip")) as archive:
                doc = json.loads(archive.read("manifest.json"))
                assert doc["asset"]["revision"] == 3 and len(doc["files"]) == 1


if __name__ == "__main__":
    main()
