"""T-043: real CLI RAR5 + 7z-set scan, user edit, run and manifest invariants."""
import argparse
from pathlib import Path
import sys

sys.dont_write_bytecode = True
PROJECT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PROJECT / 'tests/import_corpus'))
from run_import_corpus import run_case


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--am', type=Path, required=True)
    parser.add_argument('--root', type=Path, required=True)
    args = parser.parse_args()
    return run_case(args.am.resolve(), PROJECT / 'tests/fixtures/import', args.root.resolve(),
                    'sc04-rar5-sevenzip-set')


if __name__ == '__main__':
    raise SystemExit(main())
