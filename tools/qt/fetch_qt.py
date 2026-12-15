"""Install the locked Qt desktop kit under the project's .cache directory."""
import argparse
from contextlib import contextmanager
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request

HERE = Path(__file__).resolve().parent
CACHE = HERE.parents[1] / ".cache"
LOCK = HERE / "qt.lock.json"
REQUIREMENTS = HERE / "requirements.txt"


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def host():
    name = platform.system().lower()
    supported = {"windows": (12, 14), "linux": (12,)}
    if (sys.implementation.name != "cpython" or sys.version_info.major != 3
            or sys.version_info.minor not in supported.get(name, ())
            or platform.machine().lower() not in ("amd64", "x86_64")
            or sys.maxsize <= 2**32):
        raise ValueError("Supported: CPython x64 3.12 (Windows/Linux) or 3.14 (Windows)")
    return name


@contextmanager
def install_lock(path):
    # OS releases this lock even if the installing process is interrupted.
    with path.open("a+b") as stream:
        stream.seek(0)
        if os.name == "nt":
            import msvcrt
            msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(stream, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield


def archive_files(kit, entries, directory, offline):
    directory.mkdir(parents=True, exist_ok=True)
    paths = []
    for entry in entries:
        name = entry["name"]
        path = directory / name
        if not path.exists():
            if offline:
                raise ValueError(f"Missing offline archive: {name}")
            url = kit["archive_url"] + name
            # S10 verified this payload mirror; the digest always comes from Git.
            mirror = url.replace("https://download.qt.io/", "https://qt.mirror.constant.com/")
            with tempfile.TemporaryDirectory(dir=directory) as work:
                payload = Path(work) / name
                try:
                    download(mirror, payload)
                except (OSError, urllib.error.URLError):
                    download(url, payload)
                verify_archive(payload, entry)
                payload.replace(path)
        else:
            verify_archive(path, entry)
        paths.append(path)
    return paths


def download(url, path):
    # Hypothesis: per-read mirror timeout, independent of the installation time.
    with urllib.request.urlopen(url, timeout=120) as response, path.open("wb") as out:
        shutil.copyfileobj(response, out)


def verify_archive(path, entry):
    if path.stat().st_size != entry["bytes"] or sha256(path) != entry["sha256"]:
        raise ValueError(f"Archive size or SHA-256 mismatch: {path.name}")


def python_environment(cache, os_name, offline, env):
    venv = cache / "qt" / f"venv-{os_name}-cp3{sys.version_info.minor}"
    python = venv / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
    marker = venv / ".am-requirements"
    expected = sha256(REQUIREMENTS)
    if python.exists() and marker.exists() and marker.read_text() == expected:
        return python
    # Ubuntu can provide system pip without the optional ensurepip bundle.
    bundled_pip = importlib.util.find_spec("ensurepip") is not None
    create = [sys.executable, "-I", "-m", "venv"]
    if not bundled_pip:
        create.append("--without-pip")
    subprocess.run([*create, str(venv)], env=env, check=True)
    wheels = cache / "qt-wheels"
    wheels.mkdir(exist_ok=True)
    pip = [str(python) if bundled_pip else sys.executable, "-I", "-m", "pip"]
    if not bundled_pip:
        pip.extend(["--python", str(python)])
    pip.extend(["--isolated", "--disable-pip-version-check", "--no-cache-dir"])
    requirements = ["--only-binary=:all:", "--require-hashes", "-r", str(REQUIREMENTS)]
    if not offline:
        # Windows and WSL share the wheelhouse. Publish only complete wheels.
        with tempfile.TemporaryDirectory(dir=wheels) as work:
            subprocess.run([*pip, "download", "--dest", work, "--find-links", str(wheels),
                            *requirements], stdout=sys.stderr, env=env, check=True)
            for wheel in Path(work).glob("*.whl"):
                if not (wheels / wheel.name).exists() or sha256(wheel) != sha256(wheels / wheel.name):
                    wheel.replace(wheels / wheel.name)
    subprocess.run([*pip, "install", "--force-reinstall", "--no-index", "--find-links", str(wheels), *requirements],
                   stdout=sys.stderr, env=env, check=True)
    marker.write_text(expected)
    return python


def unpack(sdk, os_name, aqt_id, *archives):
    # Executed by the pinned venv. Only verified archives reach this entry point.
    import py7zr
    from aqt.archives import TargetConfig
    from aqt.updater import Updater

    sdk = Path(sdk)
    kit = json.loads(LOCK.read_text("utf8"))["kits"][os_name]
    destinations = {a["name"]: sdk / a.get("install_dir", ".") for a in kit["archives"]}
    for path in archives:
        with py7zr.SevenZipFile(path) as archive:
            archive.extractall(destinations[Path(path).name])
    target = TargetConfig(sdk.parent.name, "desktop", aqt_id, os_name)
    Updater.update(target, sdk.parent.parent, sdk.name)
    qmake = sdk / "bin" / ("qmake.exe" if os_name == "windows" else "qmake")
    prefix = subprocess.check_output([qmake, "-query", "QT_INSTALL_PREFIX"], text=True).strip()
    if Path(prefix).resolve() != sdk.resolve():
        raise ValueError(f"Qt prefix mismatch: expected {sdk}, got {prefix}")


def inventory(sdk):
    files = {}
    directories = [sdk]
    while directories:
        with os.scandir(directories.pop()) as children:
            for child in children:
                path = Path(child.path)
                if child.is_dir(follow_symlinks=False):
                    directories.append(path)
                    continue
                key = path.relative_to(sdk).as_posix()
                if child.is_symlink():
                    files[key] = {"link": os.readlink(path)}
                elif child.is_file():
                    files[key] = sha256(path)
    return files


def fetch(cache, os_name, offline=False, check=False, with_lupdate=False):
    lock = json.loads(LOCK.read_text("utf8"))
    kit = lock["kits"][os_name]
    base = cache / "qt"
    sdk = base / lock["qt_version"] / kit["sdk_dir"]
    manifest = sdk.with_suffix(".inventory.json")
    if check and not manifest.is_file():
        raise ValueError(f"Missing Qt inventory: {manifest}")
    base.mkdir(parents=True, exist_ok=True)
    with install_lock(base / (kit["sdk_dir"] + ".lock")):
        try:
            previous = json.loads(manifest.read_text("utf8"))
        except (FileNotFoundError, ValueError):
            previous = {}
        if not isinstance(previous, dict) or not isinstance(previous.get("files"), dict):
            previous = {}
        entries = [a for a in kit["archives"] if with_lupdate or not a.get("lupdate_only")]
        selected = {a["name"] for a in entries}
        recorded = set(previous.get("archives", []))
        identity = {"lock_sha256": sha256(LOCK), "revision": lock["revision"],
                    "sdk_path": str(sdk), "kit": kit["aqt_id"]}
        ready = (sdk.is_dir() and all(previous.get(k) == v for k, v in identity.items())
                 and selected <= recorded <= {a["name"] for a in kit["archives"]})
        if check:
            if not ready:
                raise ValueError(f"Missing or outdated Qt installation: {sdk}")
            actual = inventory(sdk)
            expected = previous["files"]
            differences = [p for p in sorted(actual.keys() | expected.keys())
                           if actual.get(p) != expected.get(p)]
            if differences:
                raise ValueError("Qt installation differs: " + ", ".join(differences[:10]))
        elif not ready:
            archives = archive_files(kit, entries, cache / "qt-archives", offline)
            tmp = base / ("tmp-" + os_name)
            tmp.mkdir(exist_ok=True)
            env = dict(os.environ, TMP=str(tmp), TEMP=str(tmp), TMPDIR=str(tmp),
                       PYTHONNOUSERSITE="1", PYTHONDONTWRITEBYTECODE="1")
            python = python_environment(cache, os_name, offline, env)
            sdk.parent.mkdir(exist_ok=True)
            # Invalidate the completion marker before touching the tree. A failed
            # or interrupted install is rebuilt from the verified cache on retry.
            manifest.unlink(missing_ok=True)
            if sdk.exists():
                if sdk.resolve().parent != (base / lock["qt_version"]).resolve():
                    raise ValueError("SDK directory must be inside the project Qt cache")
                shutil.rmtree(sdk)
            sdk.mkdir()
            subprocess.run([str(python), "-I", "-B", "-c",
                            "import runpy,sys; runpy.run_path(sys.argv[1])['unpack'](*sys.argv[2:])",
                            str(Path(__file__).resolve()), str(sdk), os_name, kit["aqt_id"],
                            *map(str, archives)], env=env, cwd=tmp, check=True, stdout=sys.stderr)
            data = dict(identity, archives=sorted(selected), files=inventory(sdk))
            temp = manifest.with_suffix(".tmp")
            temp.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n", encoding="utf8")
            temp.replace(manifest)
    return sdk


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--offline", action="store_true", help="Use cached archives and wheels only")
    parser.add_argument("--check", action="store_true", help="Verify every installed file offline")
    parser.add_argument("--with-lupdate", action="store_true", help="Include the optional lupdate dependencies")
    args = parser.parse_args()
    try:
        print(fetch(CACHE, host(), args.offline, args.check, args.with_lupdate))
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Qt setup failed: {error}\n")
