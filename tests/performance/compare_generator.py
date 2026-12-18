"""T-087. Compare logical plans and actual ZIP contents, excluding only wall clock fields."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import zipfile


def generate(exe, folder):
    cmd = [exe, "--out", folder, "--count", "1000", "--profile", "query-v1", "--seed", "1", "--json"]
    plan = json.loads(subprocess.check_output(cmd + ["--plan-only"]))
    result = json.loads(subprocess.check_output(cmd))
    assert result["created"] == 1000 and result["plan_sha256"] == plan["plan_sha256"]
    return plan["plan_sha256"], plan["asset_sha256"]


def contents(path):
    with zipfile.ZipFile(path) as z:
        doc = json.loads(z.read("manifest.json"))
        for f in ("created_at", "modified_at"):
            del doc["asset"][f]
        for source in doc["inputs"]:
            del source["imported_at"]
        for entry in doc["history"]["entries"]:
            del entry["timestamp"]
        return doc, {n: z.read(n) for n in z.namelist() if n != "manifest.json"}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("before", "after", "work"):
        parser.add_argument("--" + arg, type=Path, required=True)
    args = parser.parse_args()
    if not __debug__ or not args.work.resolve().is_relative_to(Path(__file__).resolve().parents[2] / ".cache/t087"):
        raise ValueError("Use a fresh path in .cache/t087 and enable assertions")
    a, b = args.work / "before", args.work / "after"
    assert not a.exists() and not b.exists()
    old = generate(args.before, a)
    assert generate(args.after, b) == old
    paths = sorted(z.relative_to(a) for z in a.rglob("*.zip"))
    assert len(old[1]) == len(paths) == 1000 and paths == sorted(z.relative_to(b) for z in b.rglob("*.zip"))
    files = 0
    for p in paths:
        left = contents(a / p)
        assert left == contents(b / p), p
        files += len(left[1])
    print(json.dumps(dict(plan_sha256=old[0], matched_assets=len(paths), matched_payloads=files,
                          asset_hashes_sha256=hashlib.sha256("".join(old[1]).encode()).hexdigest())))
