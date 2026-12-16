"""Two readers retain the same revision, then edit through successive writer sessions."""
import argparse
import json
from pathlib import Path
import sqlite3
import subprocess
import sys
import time
import uuid
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "support"))
from scratch import Workspace


def exercise(helper, work):
    library = work / "library"
    seeded = subprocess.run([helper, "seed", library, work / "seed", "1"],
                            capture_output=True, text=True, check=True)
    asset, = json.loads(seeded.stdout)["assets"]
    markers = [work / "first", work / "second"]
    children = []
    edits = []
    try:
        for i, marker in enumerate(markers):
            children.append(subprocess.Popen([helper, "metadata_add", library, marker, str(i)],
                                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True))
        deadline = time.monotonic() + 120
        while not all(marker.exists() for marker in markers):
            for child in children:
                if child.poll() is not None:
                    raise AssertionError(child.communicate())
            if time.monotonic() >= deadline:
                raise AssertionError("Readers did not reach the revision barrier")
            time.sleep(0.02)
        for marker, child in zip(markers, children):
            marker.with_suffix(".release").touch()
            output, error = child.communicate(timeout=120)
            assert child.returncode == 0, (output, error)
            reply = json.loads(output)
            assert reply["base"] == 1, reply
            edits.append(reply["edit"])
    finally:
        for child in children:
            if child.poll() is None:
                child.kill()
                child.wait()
    ids = [edit["op_id"] for edit in edits]
    assert [edit["revision"] for edit in edits] == [2, 3]
    assert len(set(ids)) == 2 and all(uuid.UUID(identifier).version == 4 for identifier in ids)
    with zipfile.ZipFile(library / "assets" / asset[-2:] / (asset + ".zip")) as archive:
        manifest = json.loads(archive.read("manifest.json"))
    assert manifest["asset"]["metadata"]["tags"] == ["worker-0", "worker-1"]
    assert [row["operation_id"] for row in manifest["history"]["entries"][1:]] == ids
    connection = sqlite3.connect(library / ".am" / "state.sqlite")
    try:
        logged = connection.execute("SELECT json_extract(detail,'$.op_id') FROM op_log "
                                    "WHERE code='metadata.tag.add' AND asset_id=? ORDER BY seq", (asset,))
        assert [row[0] for row in logged] == ids
    finally:
        connection.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--helper", required=True)
    parser.add_argument("--work", required=True, type=Path)
    args = parser.parse_args()
    with Workspace(args.work) as workspace:
        exercise(args.helper, workspace.path)
        workspace.succeed()
