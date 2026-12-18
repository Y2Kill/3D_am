"""Check the PE subsystem, pipes, files and a real parent console (Windows)."""
import ctypes
from ctypes import wintypes
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def subsystem(exe):
    with exe.open("rb") as source:
        if source.read(2) != b"MZ":
            raise ValueError("Missing DOS signature")
        source.seek(0x3C)
        source.seek(struct.unpack("<I", source.read(4))[0])
        if source.read(4) != b"PE\0\0":
            raise ValueError("Missing PE signature")
        source.seek(20, 1)  # COFF header
        optional = source.read(70)
        if struct.unpack_from("<H", optional)[0] not in (0x10B, 0x20B):
            raise ValueError("Unknown optional header")
        return struct.unpack_from("<H", optional, 68)[0]


def run(args, code, **kwargs):
    # Hypothesis: guard a failed launch that instead entered the GUI event loop.
    result = subprocess.run(args, timeout=60, **kwargs)
    if result.returncode != code:
        raise ValueError(f"{args}: expected {code}, got {result!r}")
    return result


def check_console(cases):
    # Read only the private hidden test console, never the caller's screen.
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    read = kernel.ReadConsoleOutputCharacterW
    read.argtypes = [wintypes.HANDLE, wintypes.LPWSTR, wintypes.DWORD, wintypes.DWORD,
                     ctypes.POINTER(wintypes.DWORD)]
    read.restype = wintypes.BOOL
    kernel.CreateFileW.restype = wintypes.HANDLE
    handle = kernel.CreateFileW("CONOUT$", 0x80000000, 3, None, 3, 0, None)  # Shared read, OPEN_EXISTING
    if handle == wintypes.HANDLE(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        for args, code, stream, expected in cases:
            run(args, code)
            data = ctypes.create_unicode_buffer(4096)
            count = wintypes.DWORD()
            if not read(handle, data, len(data), 0, ctypes.byref(count)):
                raise ctypes.WinError(ctypes.get_last_error())
            if expected.decode("ascii") not in data[:count.value]:
                raise ValueError(f"Missing {stream} on parent console: {data[:count.value].rstrip()!r}")
    finally:
        kernel.CloseHandle(wintypes.HANDLE(handle))


def main():
    exe, root = map(Path, sys.argv[1:3])
    if subsystem(exe) != 2:
        raise ValueError("am-gui.exe must use IMAGE_SUBSYSTEM_WINDOWS_GUI")
    version = run([exe, "--version"], 0, capture_output=True).stdout.strip()
    if not version:
        raise ValueError("Empty version")
    cases = [([exe, "--version"], 0, "stdout", version),
             ([exe, "--selftest", "--config-dir", root / "settings"], 0, "stdout", b"selftest=ok")]
    if sys.argv[3] == "1":
        cases.append(([exe, "--config-dir"], 2, "stderr", b"Missing configuration directory"))
    if len(sys.argv) > 4:
        check_console(cases)
        return

    for args, code, stream, expected in cases:
        output = run(args, code, **{stream: subprocess.PIPE})
        if expected not in getattr(output, stream):
            raise ValueError(f"{stream} pipe: {output!r}")
        with tempfile.TemporaryFile(dir=root) as target:
            run(args, code, **{stream: target})
            target.seek(0)
            if expected not in target.read():
                raise ValueError(f"Missing {stream} in redirected file")
        run(args, code, creationflags=subprocess.CREATE_NO_WINDOW)

    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    run([sys.executable, "-I", "-B", *sys.argv, "--console"], 0, startupinfo=startup, stderr=subprocess.PIPE,
        creationflags=subprocess.CREATE_NEW_CONSOLE)
    print("PE subsystem=2; stdout/stderr pipes, files, no console and parent console OK")


if __name__ == "__main__":
    main()
