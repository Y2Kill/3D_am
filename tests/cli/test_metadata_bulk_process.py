"""K-64. Terminate a real writer after commit or after checkpoint, then resume."""
import argparse
from contextlib import closing
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import time
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "support"))
from scratch import Workspace

parser = argparse.ArgumentParser()
for option in ("helper", "work", "am"):
    parser.add_argument("--" + option, type=Path, required=True)
parser.add_argument("--point", required=True)
args = parser.parse_args()
with Workspace(args.work) as workspace:
    root = workspace.path / "library"
    env = os.environ.copy()
    for key in ("HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "XDG_STATE_HOME", "TMP", "TEMP", "TMPDIR"):
        env[key] = str(workspace.path)
    env.pop("AM_LOG_DIR", None)
    seeded = json.loads(subprocess.check_output([args.helper, "seed", root, "-", "3"], env=env))
    state = root / ".am/state.sqlite"
    with closing(sqlite3.connect(state)) as db, db:
        db.execute("DELETE FROM jobs WHERE type='dev.probe'")
    marker = workspace.path / "ready"
    child = subprocess.Popen([args.helper, "bulk_" + args.point, root, marker],
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
    try:
        deadline = time.monotonic() + 120
        while not marker.exists():
            if child.poll() is not None or time.monotonic() > deadline:
                raise AssertionError(child.communicate(timeout=2))
            time.sleep(0.02)
        ids = workspace.path / "ids.txt"
        ids.write_text("\n".join(seeded["assets"]), encoding="utf8")
        plan = subprocess.check_output([args.am, "meta", "bulk", "tag.add", root, "preview",
                                        "--ids-from", ids, "--dry-run", "--json"], env=env, timeout=30)
        assert json.loads(plan.splitlines()[-1])["change"] == 3
        assert child.poll() is None
    finally:
        if child.poll() is None:
            child.kill()
        child.wait(timeout=30)
    with closing(sqlite3.connect(state)) as db:
        checkpoint = json.loads(db.execute("SELECT result_json FROM jobs").fetchone()[0])["checkpoint"]
        assert checkpoint["next"] == (1 if args.point != "checkpoint" else 2)
    command = [args.am, "jobs", "run", root, "--json"] if os.name == "nt" else [args.helper, "bulk_resume", root]
    subprocess.run(command, check=True, timeout=120, env=env, cwd=workspace.path)
    with closing(sqlite3.connect(state)) as db:
        status, raw = db.execute("SELECT state,result_json FROM jobs").fetchone()
        result = json.loads(raw)
        assert status == "succeeded" and result["outcome"] == "completed", result
        assert len(result["rows"]) == 3 and {r["asset_id"] for r in result["rows"]} == set(seeded["assets"])
        for r in result["rows"]:
            assert r["outcome"] == "changed" and r["revision"] == 2, r
            asset = r["asset_id"]
            with zipfile.ZipFile(root / "assets" / asset[-2:] / (asset + ".zip")) as z:
                doc = json.loads(z.read("manifest.json"))
            assert doc["asset"]["revision"] == 2
            if args.point == "reject":
                assert doc["asset"]["metadata"]["claims"][0]["relation"] == "rejected"
                with closing(sqlite3.connect(root / ".am/userdata.sqlite")) as user:
                    assert user.execute("SELECT count(*) FROM suggestion_decisions WHERE asset_id=?",
                                        (asset,)).fetchone()[0] == 1
                if asset == result["rows"][1]["asset_id"]:
                    assert r["warnings"][0]["message_id"] == "metadata.op_log_failed"
                continue
            assert not r["warnings"], r
            assert doc["asset"]["metadata"]["tags"] == ["checkpoint"]
            assert len(doc["history"]["entries"]) == 2
            assert db.execute("SELECT count(*) FROM op_log WHERE code='metadata.tag.add' AND asset_id=?",
                              (asset,)).fetchone()[0] == 1
    workspace.succeed()
