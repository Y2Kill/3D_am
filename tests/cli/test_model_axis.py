"""Saved model orientation commands and published JSON responses."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "support"))
import scratch


@scratch.runner
def main():
    parser = argparse.ArgumentParser()
    for name in ("am", "helper", "work", "pylib"):
        parser.add_argument("--" + name, required=True, type=Path)
    args = parser.parse_args()
    sys.path.insert(0, str(args.pylib))
    import jsonschema
    schemas = Path(__file__).resolve().parents[2] / "schemas"
    validator = jsonschema.Draft202012Validator(json.loads(
        (schemas / "model-up-axis.v1.schema.json").read_text(encoding="utf8")))
    for action in ("list", "set"):
        validator.validate(json.loads((schemas / "examples" / f"model-up-axis.v1.{action}.json").read_text(encoding="utf8")))
    work = scratch.own(args.work.resolve() / str(uuid.uuid4()))
    work.mkdir(parents=True)
    env = os.environ.copy()
    for name in ("HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "TMP", "TEMP", "TMPDIR", "XDG_STATE_HOME"):
        env[name] = str(work)
    env["AM_LOG_DIR"] = str(work / "logs")
    (work / "logs").mkdir()
    lib = work / "library"
    seed = json.loads(subprocess.check_output([args.helper, "seed", lib, "-", "1"], env=env, cwd=work))
    asset = seed["assets"][0]

    def run(*words, code=0):
        p = subprocess.run([args.am, *map(str, words), "--json"], cwd=work, env=env,
                           encoding="utf8", capture_output=True, timeout=180)
        assert p.returncode == code, (words, p.returncode, p.stdout, p.stderr)
        return json.loads(p.stdout)

    def axis(action, *words, code=0):
        data = run("model", "up-axis", action, lib, asset, *words, code=code)
        validator.validate(data)
        assert data["action"] == action and data.get("exit_code", 0) == code
        return data

    axis("list")
    if os.name != "nt":
        axis("set", "x", "--expected-rev", 1, "--all", code=4)
        return
    asset = run("library", "create-asset", lib, "--title", "Empty")["asset_id"]
    assert not axis("list")["models"]
    axis("set", "y", "--all", "--expected-rev", 1, code=4)
    paths = [work / name for name in ("one.stl", "two.STL", "note.txt")]
    for path in paths:
        path.write_bytes(path.name.encode("ascii"))
    asset = run("library", "create-asset", lib, "--title", "Assembly", *paths)["asset_id"]
    before = axis("list")
    a, b = [model["file_id"] for model in before["models"]]
    assert all(m["saved_axis"] is None and m["effective_axis"] == "z" for m in before["models"])
    axis("set", "invalid", "--all", "--expected-rev", 1, code=2)
    axis("set", "y", "--file", a, "--file", uuid.uuid4(), "--expected-rev", 1, code=2)
    assert axis("set", "z", "--all", "--expected-rev", 1)["outcome"] == "no_op"
    result = axis("set", "y", "--file", a, "--expected-rev", 1, "--expected-manifest-sha256", before["manifest_sha256"])
    assert result["revision"] == 2 and len(result["models"]) == 1
    axis("set", "x", "--file", b, "--expected-rev", 2, "--expected-manifest-sha256", before["manifest_sha256"], code=4)
    assert axis("set", "neg_x", "--all", "--expected-rev", 2, code=2)["error"]["detail"] == "1"
    result = axis("set", "y", "--all", "--expected-rev", 2)
    assert [row["status"] for row in result["models"]] == ["unchanged", "changed"]
    assert axis("set", "neg_z", "--all", "--yes", "--expected-rev", 3)["revision"] == 4
    assert all(m["saved_axis"] == "neg_z" for m in axis("list")["models"])
    result = axis("set", "z", "--file", b, "--file", a, "--expected-rev", 4)
    assert [m["file_id"] for m in result["models"]] == [a, b]
    assert axis("list")["models"] == before["models"]
    assert axis("set", "x", "--all", "--expected-rev", 5, "--enqueue-only")["outcome"] == "queued"
    assert axis("list")["revision"] == 5

    ply = work / "scan.PLY"
    ply.write_bytes(b"ply\nformat ascii 1.0\nelement vertex 0\nend_header\n")
    obj = work / "model.OBJ"
    obj.write_bytes(b"v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")
    project = work / "assembly.3MF"
    project.write_bytes(b"axis metadata needs no geometry")
    asset = run("library", "create-asset", lib, "--title", "Scan", obj, ply, paths[0], project)["asset_id"]
    models = axis("list")["models"]
    assert [Path(m["path"]).suffix.lower() for m in models] == [".obj", ".ply", ".stl", ".3mf"]
    oid, pid = models[0]["file_id"], models[1]["file_id"]
    assert axis("set", "neg_y", "--file", pid, "--file", oid, "--expected-rev", 1)["revision"] == 2
    assert [m["saved_axis"] for m in axis("list")["models"]] == ["neg_y", "neg_y", None, None]
    assert axis("set", "neg_y", "--all", "--expected-rev", 2)["revision"] == 3
    assert [m["saved_axis"] for m in axis("list")["models"]] == ["neg_y"] * 4
    assert axis("set", "z", "--yes", "--all", "--expected-rev", 3)["revision"] == 4
    assert axis("list")["models"] == models


if __name__ == "__main__":
    main()
