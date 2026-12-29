"""ADR-0064. Real process exits, with no stack unwinding or fixture teardown."""
import json
import os
from pathlib import Path
import subprocess
import sys
import uuid

helper, scratch = sys.argv[1:3]
parent = Path(os.environ.get("AM_TEST_SCRATCH_PARENT") or scratch).resolve()
project = Path(__file__).resolve().parents[2]
if not any(root in parent.parents for root in (project / ".cache", project / "build")):
    raise ValueError("Test directory outside project scratch space")
base = parent / str(uuid.uuid4())


def run(action, cut="-", expected=0):
    result = subprocess.run([helper, "--config-dir", str(config), action, cut], timeout=60, stdout=subprocess.PIPE, text=True)
    assert result.returncode == expected, (stage, action, cut, result.returncode)
    return result.stdout.strip()


def record():
    entries = list((config / "open/records").glob("*.json"))
    assert len(entries) == 1
    return json.loads(entries[0].read_text(encoding="utf-8"))


publication = ["preparing", "before_publish", "published", "ready"]
returns = "--return" in sys.argv
for stage in ([] if returns else publication):
    config = base / stage / "config"
    run("issue", stage, 73)
    item = record()
    assert item["phase"] == ("ready" if stage == "ready" else "preparing")
    folder = config / "open/files" / item["id"]
    main = folder / "part.stl"
    if stage in ("preparing", "before_publish"):
        assert not main.exists()
        run("recover", expected=4)
        main.write_bytes(b"unexpected")
        run("recover", expected=4)
        records = config / "open/records"
        if stage == "before_publish":
            assert list(records.glob("*.part"))
        run("cleanup")
        assert not list(records.glob("*.part"))
        assert main.read_bytes() == b"unexpected"
    else:
        assert main.read_bytes() == b"base"
        run("recover")
        assert record()["phase"] == "ready"
        run("edit", expected=73)
        run("cleanup")
        assert main.read_bytes() == b"edit"
        run("rename")
        run("save_as")
        run("cleanup")
        assert main.read_bytes() == b"next" and (folder / "new.stl").read_bytes() == b"side"

return_steps = ["pending", "queued", "prepared", "before_zip", "after_zip", "finished", "before_accept", "accepted"]
for stage in (return_steps if returns else []):
    config = base / stage / "config"
    run("issue")
    folder = config / "open/files" / record()["id"]
    run("edit", expected=73)
    run("check", "1")
    run("return", stage, 73)
    pending = record()["pending"]
    assert (pending is None) == (stage == "accepted")
    if stage != "accepted":
        run("cleanup")
    assert (folder / "part.stl").read_bytes() == b"edit"
    # The existing storage journal rolls back prepared, but completes verified
    # (including a stop just before the atomic ZIP replacement).
    expected = 10 if stage in ("queued", "prepared") else 0
    result = run("resolve", expected=expected)
    if stage == "pending":
        assert result == "1" and record()["pending"] is None
        run("check", "1")
        assert (folder / "part.stl").read_bytes() == b"edit"
        continue
    assert result == ("1" if expected else "2")
    if expected:
        assert record()["pending"]
        run("check", "1")
    else:
        assert record()["pending"] is None
        run("check", "0")
        assert run("resolve") == "2"
    if stage == "after_zip":
        # The original queued job must resolve from history even after another edit.
        run("rename")
        run("check", "1")
        assert run("retry", pending["job"]) == "2"
        assert (folder / "part.stl").read_bytes() == b"next"
    if stage == "queued":
        run("rename")
        run("save_as")
        run("check", "2")
        run("cleanup")
        assert (folder / "part.stl").read_bytes() == b"next"
        assert (folder / "new.stl").read_bytes() == b"side"
