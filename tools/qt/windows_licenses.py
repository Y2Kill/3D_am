"""Check the reviewed Windows notices against product build inputs."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[2]
PACKAGE = ROOT / "packaging/windows"
VCPKG = ROOT / ".cache/vcpkg-installed/x64-windows"
SDK_LIBS = set("""advapi32 comdlg32 d3d11 d3d12 dxgi dxguid gdi32 kernel32 mpr ole32 oleaut32
                 shell32 shlwapi user32 userenv uuid windowscodecs winspool""".split())


def match(label, actual, expected):
    if actual != expected:
        raise ValueError(f"{label}: undocumented={sorted(actual - expected)}, unused={sorted(expected - actual)}")


def build_inputs(build):
    targets = ["bin/am.exe", "bin/am-gui.exe", "bin/am-archive-host.exe"]

    def ninja(tool, *args):
        output = subprocess.check_output(["ninja", "-C", build, "-t", tool, *args])
        return output.decode("utf8").replace("\\", "/").splitlines()

    inputs = {Path(s.strip('"')) for s in ninja("inputs", *targets)}
    objects = {p for p in inputs if p.suffix == ".obj"}
    if not objects:
        raise ValueError("Missing product objects in Ninja inputs")
    internal = {p.name for p in inputs if p.parent == Path("lib") and p.name.startswith("am_")}
    libraries = set()
    for line in ninja("commands", *targets):
        if "link.exe" in line.lower():
            line = re.sub(r'(?i)/implib:(?:"[^"]+"|\S+)', '', line)
            libraries.update(re.findall(r'(?i)([\w.+-]+\.lib)(?=["\s]|$)', line))
    libraries -= internal | {name + ".lib" for name in SDK_LIBS}

    # A shared build directory also contains test and benchmark dependencies.
    headers, tables = set(), set()
    active = False
    for line in ninja("deps"):
        if ": #deps " in line:
            active = Path(line.split(": #deps ")[0]) in objects
        elif active and line.startswith("    "):
            name = line.strip()
            if "x64-windows/include/" in name:
                headers.add("x64-windows/include/" + name.split("x64-windows/include/")[-1])
            if name.endswith("_tables.inc"):
                tables.add(Path(name).name)
    if not headers:
        raise ValueError("Missing product headers in Ninja deps")
    return libraries, headers, tables


def validate(rows, stage, build):
    libraries, headers, tables = build_inputs(build)

    def declared(field):
        names = [name for row in rows.values() for name in row.get(field, "").split()]
        if len(names) != len(set(names)):
            raise ValueError(f"Duplicate {field} in components.json")
        return set(names)

    match("Link libraries", libraries, declared("libs"))
    match("Generated tables", tables, declared("tables"))
    match("Packaged DLLs", {p.name for p in stage.rglob("*.dll")}, declared("dll"))
    for name, row in rows.items():
        if not any(row.get(key) for key in ("dll", "libs", "tables")) and not row["text"].startswith("vcpkg/"):
            raise ValueError(f"Unused component: {name}")
    ports = set()
    documented = {name for name, row in rows.items() if row["text"].startswith("vcpkg/")}
    used = set()
    for listing in (VCPKG.parent / "vcpkg/info").glob("*_x64-windows.list"):
        owned = set(listing.read_text("utf8").splitlines())
        port = listing.name.split("_")[0]
        if port in documented:
            row = rows[port]
            for key, folder in (("dll", "bin"), ("libs", "lib")):
                for file in row.get(key, "").split():
                    if f"x64-windows/{folder}/{file}" not in owned:
                        raise ValueError(f"{port} does not supply {file}")
                    used.add(port)
        if headers & owned:
            ports.add(port)
            headers -= owned
    if headers:
        raise ValueError(f"Unknown header: {min(headers)}")
    match("vcpkg components", ports | used, documented)


def copy_notices(stage, build, kit, crt):
    rows = json.loads((PACKAGE / "components.json").read_text("utf8"))
    validate(rows, stage, build)
    lock = ROOT / "tools/qt/qt.lock.json"
    inventory = json.loads(kit.with_suffix(".inventory.json").read_text("utf8"))
    if inventory["lock_sha256"] != hashlib.sha256(lock.read_bytes()).hexdigest():
        raise ValueError("Unexpected Qt inventory")

    def sdk_file(name):
        path = kit / name
        if hashlib.sha256(path.read_bytes()).hexdigest() != inventory["files"][name]:
            raise ValueError(f"Qt SDK inventory mismatch: {name}")
        return path

    dest = stage / "licenses"
    (dest / "vcpkg").mkdir(parents=True)
    for name in ("LICENSE", "LICENSE-EXCEPTION"):
        shutil.copyfile(ROOT / name, stage / name)
    extras = {row["extra"] for row in rows.values() if "extra" in row}
    for source in (PACKAGE / "licenses").glob("*.txt"):
        if source.name not in extras:
            shutil.copyfile(source, dest / source.name)
    shutil.copyfile(ROOT / "third_party/lucide" / rows["Lucide"]["version"] / "LICENSE", dest / "Lucide.txt")
    unicode_root = ROOT / "third_party/unicode"
    ucd = unicode_root / rows["Unicode UCD"]["version"] / "license.txt"
    if ucd.read_bytes() != (unicode_root / "mappings-2.01/LICENSE.txt").read_bytes():
        raise ValueError("Unicode data notices differ")
    shutil.copyfile(ucd, dest / "Unicode.txt")
    qt = json.loads(lock.read_text("utf8"))["qt_version"]
    shutil.copyfile(sdk_file(f"sbom/qtbase-{qt}.spdx"), dest / "qtbase.spdx")
    dlls = {p.name: p for p in stage.rglob("*.dll")}
    for name, row in rows.items():
        if name == "Qt Base":
            if row["version"] != qt:
                raise ValueError("Qt version mismatch")
            sdk_file("lib/Qt6EntryPoint.lib")
        elif name == "Microsoft Visual C++":
            script = ("Get-ChildItem -LiteralPath . -Filter '*.dll' | "
                      "ForEach-Object { $_.VersionInfo.FileVersion } | Sort-Object -Unique")
            version = subprocess.check_output(["powershell.exe", "-NoProfile", "-Command", script],
                                               cwd=crt, text=True).strip()
            if not re.fullmatch(re.escape(row["version"]) + r"\.\d+\.\d+", version):
                raise ValueError(f"Unexpected VC runtime version: {version}")
            row["version"] = version
        elif not row.get("tables"):
            share = VCPKG / "share" / name
            spdx = json.loads((share / "vcpkg.spdx.json").read_text("utf8"))
            port = next(p for p in spdx["packages"] if p["SPDXID"] == "SPDXRef-port")
            if port["name"] != name or port["versionInfo"] != row["version"]:
                raise ValueError(f"SPDX version mismatch: {name}")
            text = (share / "copyright").read_text("utf8")
            if not text.strip():
                raise ValueError(f"Missing copyright: {name}")
            if "extra" in row:
                extra = (PACKAGE / "licenses" / row["extra"]).read_text("utf8")
                if not extra.strip():
                    raise ValueError(f"Empty supplemental notice: {name}")
                text += "\n\n" + extra
            (dest / "vcpkg" / (name + ".txt")).write_text(text, encoding="utf8", newline="\n")
        for dll in row.get("dll", "").split():
            path = dlls[dll]
            if name == "Qt Base":
                source = sdk_file("bin/" + dll if path.parent == stage else "plugins/" + path.relative_to(stage).as_posix())
            elif name == "Microsoft Visual C++":
                source = crt / dll
            else:
                source = VCPKG / "bin" / dll
            if source.read_bytes() != path.read_bytes():
                raise ValueError(f"Modified or unexpected component: {dll}")
    write_index(dest, rows)


def write_index(dest, rows):
    lines = []
    for name, row in rows.items():
        files = row["text"].split()
        if not files or not all(row[k].strip() for k in ("license", "source", "version")):
            raise ValueError(f"Incomplete notice: {name}")
        for file in files:
            if not (dest / file).is_file() or not (dest / file).read_bytes().strip():
                raise ValueError(f"Missing license for {name}: {file}")
        lines.append(f"### {name} {row['version']}\n\n{row['license']}  \n"
                     f"Files: {row.get('dll', row.get('libs', 'embedded data or headers'))}  \n"
                     f"Notices: {', '.join(files)}  \n<{row['source']}>")
    version = json.loads((ROOT / "vcpkg.json").read_text("utf8"))["version-semver"]
    template = (PACKAGE / "THIRD_PARTY.md.in").read_text("utf8")
    text = template.replace("@VERSION@", version).replace("@COMPONENTS@", "\n\n".join(lines))
    (dest / "THIRD_PARTY.md").write_text(text, encoding="utf8", newline="\n")
