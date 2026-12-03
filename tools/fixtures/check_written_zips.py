"""Run the C++ fixture generator, then independently check every written ZIP."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import zipfile
import os
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tests/support'))
import scratch


def verify(directory):
    expected = json.loads((directory / "expected.json").read_text(encoding="utf-8"))
    actual_archives = {path.name for path in directory.glob("*.zip")}
    if actual_archives != set(expected):
        raise AssertionError("ZIP file set differs from expectations")
    count = 0
    for name, entries in expected.items():
        with zipfile.ZipFile(directory / name) as archive:
            info = archive.infolist()
            if len(info) != len(entries) or set(archive.namelist()) != set(entries):
                raise AssertionError(f"{name}: entry names differ")
            if archive.testzip() is not None:
                raise AssertionError(f"{name}: CRC verification failed")
            for entry in info:
                if not (entry.flag_bits & 0x800) or entry.flag_bits & 8:
                    raise AssertionError(f"{name}/{entry.filename}: invalid flags")
                if entry.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
                    raise AssertionError(f"{name}/{entry.filename}: invalid compression method")
                if hashlib.sha256(archive.read(entry)).hexdigest() != entries[entry.filename]:
                    raise AssertionError(f"{name}/{entry.filename}: SHA-256 differs")
                count += 1
    print(f"zip_writer_interop: PASS ({len(expected)} archives, {count} entries)")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("directory", type=Path)
    parser.add_argument("--generator", type=Path)
    args = parser.parse_args()
    consumer = scratch.ArtifactConsumer()
    success = False
    producer = 'ZipWriterInterop.GenerateArchivesForIndependentPythonVerification'
    try:
        # Check the CTest fixture before requesting a new generation. The
        # generator's previous successful output must not be overwritten unread.
        previous = consumer.ready(args.directory, producer)
        for directory in previous:
            verify(directory)
        consumer.finish(True)
        if args.generator:
            env = os.environ.copy()
            owner = scratch.run_owner()
            env['AM_TEST_SCRATCH_OWNER'] = f'{owner[0]} {owner[1]}'
            subprocess.run([str(args.generator), "--gtest_filter=ZipWriterInterop.*"], check=True, env=env)
        current = consumer.ready(args.directory, producer)
        for directory in current:
            verify(directory)
        if not current and args.generator:
            raise AssertionError('The generator did not hand off a ready ZIP set')
        if not current and not previous:
            verify(args.directory)  # Legacy manual use; never delete an unowned set.
        success = True
    finally:
        consumer.finish(success)


if __name__ == "__main__":
    main()
