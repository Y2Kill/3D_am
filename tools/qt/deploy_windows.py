"""Stage, inventory and smoke-test the Release Windows Widgets application."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

sys.path.insert(0, str(Path(__file__).parent))
import windows_licenses

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build/win-gui-release/bin"
DEST = ROOT / ".cache/gui-deploy/Release"
EXPECTED = ROOT / "packaging/windows/gui-files.txt"


def digest(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").digest()


def pe_imports(path):
    """Read PE32+ import descriptors, including the separate delay-load directory."""
    data = path.read_bytes()

    def number(offset):
        return struct.unpack_from("<I", data, offset)[0]

    try:
        pe = number(60)
        optional = pe + 24
        if (data[:2] != b"MZ" or data[pe:pe+6] != b"PE\0\0\x64\x86"
                or data[optional:optional+2] != b"\x0b\x02" or number(optional + 108) < 14):
            raise ValueError("expected an AMD64 PE32+ image")
        start = optional + struct.unpack_from("<H", data, pe + 20)[0]
        sections = [struct.unpack_from("<III", data, start + 40 * i + 12)
                    for i in range(struct.unpack_from("<H", data, pe + 6)[0])]

        def offset(rva):
            for base, size, raw in sections:
                if base <= rva < base + size:
                    return raw + rva - base
            raise ValueError(f"unmapped RVA {rva:#x}")

        for index, kind, stride, field in [(1, "import", 20, 12), (13, "delay import", 32, 4)]:
            rva, size = struct.unpack_from("<II", data, optional + 112 + index * 8)
            if not rva and not size:
                continue
            pos = offset(rva)
            end = min(pos + size, len(data))
            while pos + stride <= end:
                if not any(data[pos:pos+stride]):
                    break
                if index == 13 and number(pos) != 1:
                    raise ValueError("unsupported delay descriptor")
                name = offset(number(pos + field))
                dll = data[name:data.index(b"\0", name)].decode("ascii").lower()
                if not re.fullmatch(r"[\w.+-]+\.dll", dll):
                    raise ValueError(f"invalid {kind} {dll!r}")
                yield kind, dll
                pos += stride
            else:
                raise ValueError(f"unterminated {kind} directory")
    except (struct.error, ValueError) as error:
        raise ValueError(f"{path.name}: {error}") from error


def crt_directory():
    vc = Path(os.environ["VCINSTALLDIR"]).resolve()
    version = (vc / "Auxiliary/Build/Microsoft.VCRedistVersion.default.txt").read_text().strip()
    root = (vc / "Redist/MSVC" / version).resolve()
    selected = Path(os.environ.get("VCToolsRedistDir", root)).resolve()
    folder = selected / "x64/Microsoft.VC143.CRT"
    if selected != root or not folder.is_dir():
        raise ValueError(f"Expected the selected toolset's x64 Release CRT at {folder}")
    return folder


def check_imports(stage, crt=None):
    system = set((EXPECTED.parent / "system-dlls.txt").read_text("utf8").splitlines())
    pending = [p for p in stage.rglob("*") if p.suffix.lower() in (".exe", ".dll")]
    while pending:
        path = pending.pop()
        for kind, dll in pe_imports(path):
            target = stage / dll
            if dll in system or target.is_file():
                continue
            if crt and (crt / dll).is_file():
                shutil.copyfile(crt / dll, target)
                pending.append(target)
            else:
                raise ValueError(f"{path.name}: unresolved {kind} {dll}")


def copy_application(stage):
    # Explicit roots include the archive engine, loaded by the host at run time.
    pending = [BUILD / name for name in ("am.exe", "am-gui.exe", "am-archive-host.exe", "7zip.dll")]
    local = {p.name.lower(): p for p in BUILD.glob("*.dll")}
    while pending:
        source = pending.pop()
        if (stage / source.name).exists():
            continue
        shutil.copy2(source, stage / source.name)
        for _, name in pe_imports(source):
            if name in local and not name.startswith(("qt6", "vcruntime", "msvcp")):
                pending.append(local[name])


def stage_release(stage):
    lock = json.loads((ROOT / "tools/qt/qt.lock.json").read_text("utf8"))
    kit = ROOT / ".cache/qt" / lock["qt_version"] / lock["kits"]["windows"]["sdk_dir"]
    copy_application(stage)
    if not (BUILD / "help/gui/index.md").is_file():
        raise ValueError("Missing built-in User Guide")
    shutil.copytree(BUILD / "help", stage / "help")
    subprocess.run([kit / "bin/windeployqt.exe", "--release", "--dir", stage,
                    "--no-compiler-runtime", "--no-system-d3d-compiler", "--no-system-dxc-compiler",
                    "--no-opengl-sw", "--no-translations", "--no-network", "--skip-plugin-types",
                    "generic,networkinformation,tls", "--include-plugins", "qoffscreen",
                    stage / "am-gui.exe"], check=True)
    (stage / "qt.conf").write_text("[Paths]\nPrefix=.\nPlugins=.\nTranslations=translations\n",
                                   encoding="utf8")
    icu = stage / "icuuc.dll"
    if icu.exists():
        if digest(icu) != digest(Path(os.environ["SystemRoot"]) / "System32/icuuc.dll"):
            raise ValueError("Unexpected non-system icuuc.dll")
        icu.unlink()
    crt = crt_directory()
    check_imports(stage, crt)
    windows_licenses.copy_notices(stage, BUILD.parent, kit, crt)


def inventory(stage):
    check_imports(stage)
    actual = {p.relative_to(stage).as_posix() for p in stage.rglob("*") if p.is_file()}
    expected = set(EXPECTED.read_text("utf8").splitlines())
    docs = ROOT / "docs/user"
    for source in docs.rglob("*"):
        relative = source.relative_to(docs)
        if relative != Path("cli.md") and not (
                "gui" in relative.parts[:2] and source.suffix in (".md", ".png") and source.name != "README.md"):
            continue
        name = "help/" + relative.as_posix()
        expected.add(name)
        if name not in actual or digest(source) != digest(stage / name):
            raise ValueError(f"Missing or changed help file: {name}")
    if expected != actual:
        raise ValueError(f"Release inventory mismatch: missing={sorted(expected - actual)}, "
                         f"extra={sorted(actual - expected)}")
    return sorted(actual)


def check_archives(run, work):
    fixtures = ROOT / "tests/fixtures/archives"
    cases = json.loads((fixtures / "cases.json").read_text("utf8"))["cases"]
    for name in ("rar5-store", "7z-solid"):
        case = next(c for c in cases if c["name"] == name)
        output = work / name
        run("am.exe", "analyze", fixtures / name, "--level", "deep", "--out", output, "--json")
        report = json.loads((output / "report.json").read_text("utf8"))
        actual = {item["path"].split("!/", 1)[1]: item["sha256"] for item in report["objects"]
                  if "!/" in item["path"] and "sha256" in item}
        if not actual or actual != {key: value["sha256"] for key, value in case["files"].items()}:
            raise ValueError(f"Archive contents mismatch: {name}")
        print(f"{name}: verified {len(actual)} file digests")


def smoke(stage, offscreen_only, version):
    work = stage.parent
    env = {k: v for k, v in os.environ.items() if not k.startswith(("QT_", "QML", "AM_"))}
    env["PATH"] = str(Path(os.environ["SystemRoot"]) / "System32")
    for key in ("TEMP", "TMP", "USERPROFILE", "APPDATA", "LOCALAPPDATA"):
        folder = work / key
        folder.mkdir()
        env[key] = str(folder)

    def run(program, *args):
        # Hypothesis: process guard for a hung smoke test.
        proc = subprocess.run([stage / program, *args], env=env, cwd=work, capture_output=True,
                              encoding="utf8", stdin=subprocess.DEVNULL, timeout=60)
        if proc.returncode:
            raise ValueError(f"{program} {args} failed ({proc.returncode}): {proc.stderr[:500]}")
        return proc.stdout.strip()

    identity = json.loads(run("am.exe", "--version", "--json"))
    engine = identity["archive_engine"]
    if (identity["version"] != version or engine.get("engine") != "7-zip" or engine.get("protocol") != 1
            or engine.get("engine_version") != "26.04" or engine.get("engine_sha256") != digest(stage / "7zip.dll").hex()):
        raise ValueError(f"Archive host or version mismatch: {identity}")
    for exe in ("am.exe", "am-gui.exe"):
        if run(exe, "--version") != f"am {version} (asset format v1)":
            raise ValueError(f"Unexpected application version: {exe}")
    print(f"am {version}: archive host verified")
    check_archives(run, work)
    prefix = "selftest=ok panels=5 qm_loaded=1 menu=1 config=1 indicator=1 source="
    for mode in (["offscreen"] if offscreen_only else ["offscreen", "windows"]):
        env["QT_QPA_PLATFORM"] = mode
        result = run("am-gui.exe", "--selftest", "--config-dir", work / "settings")
        if not result.startswith(prefix + "explicit path=") or "settings" not in result:
            raise ValueError(f"Unexpected selftest output: {result!r}")
        print(f"{mode}: {result}")
        if mode == "windows":
            frame = run("am-gui.exe", "--selftest-3d")
            if not re.match(r"^selftest_3d=ok renderer=\S", frame):
                raise ValueError(f"Unexpected 3D selftest output: {frame!r}")
            print(frame)

    # Only the disposable extraction gets a flag. Keep the profile empty.
    profile = work / "portable-profile"
    for key in ("USERPROFILE", "APPDATA", "LOCALAPPDATA"):
        folder = profile / key
        folder.mkdir(parents=True)
        env[key] = str(folder)
    (stage / "portable.flag").touch()
    result = run("am-gui.exe", "--selftest")
    run("am.exe", "--version")
    if (not result.startswith(prefix + "portable.flag path=<exe-dir>/data ")
            or not any((stage / "data/logs").glob("*.jsonl"))
            or any(any(folder.iterdir()) for folder in profile.iterdir())):
        raise ValueError(f"Portable mode check failed: {result}")
    print("portable: settings and logs local, profile unchanged")


def package(stage, work, version, offscreen_only):
    name = f"am-{version}-windows-x64"
    output = work / name
    output.mkdir()
    archive = output / (name + ".zip")
    files = inventory(stage)
    with zipfile.ZipFile(archive, "w") as bundle:
        for relative in files:
            # ZipInfo fixes the timestamp independently of checkout and build times.
            info = zipfile.ZipInfo(f"{name}/{relative}")
            bundle.writestr(info, (stage / relative).read_bytes(), compress_type=zipfile.ZIP_DEFLATED)
    unpack = work / "AM \u041f\u0440\u043e\u0431\u0430"
    with zipfile.ZipFile(archive) as bundle:
        if bundle.namelist() != [f"{name}/{path}" for path in files]:
            raise ValueError("Unexpected ZIP contents")
        bundle.extractall(unpack)
    extracted = unpack / name
    if inventory(extracted) != files or any(digest(extracted / p) != digest(stage / p) for p in files):
        raise ValueError("Extracted files differ from the verified deployment")
    smoke(extracted, offscreen_only, version)
    checksum = f"{digest(archive).hex()}  {archive.name}\n"
    (output / "SHA256SUMS").write_text(checksum, encoding="ascii", newline="\n")
    print(f"{len(files)} files, {archive.stat().st_size} bytes, SHA256 {checksum.strip()}")
    return output


def deploy(offscreen_only):
    DEST.parent.mkdir(parents=True, exist_ok=True)
    version = json.loads((ROOT / "vcpkg.json").read_text("utf8"))["version-semver"]
    with tempfile.TemporaryDirectory(dir=DEST.parent) as directory:
        work = Path(directory)
        stage = work / "Release"
        stage.mkdir()
        stage_release(stage)
        readme = (EXPECTED.parent / "README.txt.in").read_text("utf8")
        (stage / "README.txt").write_text(readme.replace("@VERSION@", version), encoding="utf8")
        output = package(stage, work, version, offscreen_only)
        for source in (stage, output):
            target = DEST.parent / source.name
            previous = work / ("old-" + source.name)
            if target.exists():
                target.rename(previous)
            try:
                source.rename(target)
            except OSError:
                if previous.exists():
                    previous.rename(target)
                raise
    print(f"Verified Release deployment: {DEST}")
    print(f"Package: {DEST.parent / output.name}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--offscreen-only", action="store_true", help="Hosted runner without a desktop")
    try:
        deploy(parser.parse_args().offscreen_only)
    except (OSError, ValueError, KeyError, subprocess.SubprocessError, zipfile.BadZipFile) as error:
        parser.exit(1, f"Deployment failed: {error}\n")
