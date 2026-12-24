"""Test the application owner against an external writer using pipe rendezvous."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "support"))
from scratch import Workspace


def exercise(helper, am, work):
    library = work / "library"

    def command(*args):
        return json.loads(subprocess.check_output(args, cwd=work, timeout=120))

    def child(mode):
        return subprocess.Popen([helper, mode, library], cwd=work, stdin=subprocess.PIPE,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

    seed = command(helper, "seed", library, work / "seed", "1")
    archive, = (library / "assets").rglob(seed["assets"][0] + ".zip")
    before = archive.read_bytes()
    holder = child("hold_pipe")
    processes = [holder]
    try:
        assert holder.stdout.readline().strip() == "locked"
        window = child("window")
        processes.append(window)
        assert window.stdout.readline().strip() == "am.library.locked"
        assert archive.read_bytes() == before
        output, error = holder.communicate("next\n", timeout=120)
        assert holder.returncode == 0, (output, error)
        window.stdin.write("next\n")
        window.stdin.flush()
        assert window.stdout.readline().strip() == "idle"
        with zipfile.ZipFile(archive) as z:
            manifest = json.loads(z.read("manifest.json"))
        assert manifest["asset"]["metadata"]["title"] == "After lock"
        info = command(am, "--no-log", "library", "info", library, "--json")
        assert info["owner"] == "free", info
        if info["write_unavailable_reason"] == "storage_read_only":
            # Unverified Linux filesystems need explicit test capabilities.
            command(helper, "dict_set", library)
        else:
            command(am, "--no-log", "tag", "dict-set", library, "external", "--json")
        output, error = window.communicate("next\n", timeout=120)
        assert window.returncode == 0, (output, error)
        result = json.loads(output)
        assert result["revision"] == 2 and len(result["items"]) == 1, result
    finally:
        for process in processes:
            if process.poll() is None:
                process.kill()
                process.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--helper", required=True)
    parser.add_argument("--am", required=True)
    parser.add_argument("--work", required=True, type=Path)
    args = parser.parse_args()
    with Workspace(args.work) as workspace:
        exercise(args.helper, args.am, workspace.path)
        workspace.succeed()
