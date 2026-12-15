# AM — 3D/2D asset catalog

AM is a modular C++20 application for cataloguing resources for 3D printing, CNC and laser cutting.
It turns folders and archives into **self-contained ZIP assets** that carry their files, metadata and provenance,
keeps them in a library with a rebuildable index, and finds duplicates and near-duplicates across the collection.

The core never depends on its index: every asset ZIP is complete on its own, and the index can always be
rebuilt from the ZIP files.

## Status

Development follows stages P0–P3. **P0 is complete; P1 (Windows GUI MVP) is in progress.**
Today the program is used through the `am` command-line interface; the Qt 6 desktop GUI (`am-gui`) is being built
in milestone M5.

What works now (CLI, Windows; Linux covers reading, validation, verification and extraction):

- **Asset format 1.0** — published 2026-11-14: [JSON Schema](schemas/manifest-1.0.schema.json),
  validator levels V1–V4 and an immutable golden corpus of ZIP cases ([tests/fixtures/golden](tests/fixtures/golden)).
- **Library** — create, open, sync with files on disk, rebuild the index, verify, trash and restore,
  operation log, crash recovery with a commit protocol.
- **Import** — folders, ZIP (including nested ZIP), RAR4/RAR5 and 7z, multi-volume sets; an editable import plan
  (`import scan` → review → `import run`); ZIP name encodings; archive parsing runs in a separate process.
- **Matching** — exact and near-duplicate search by file hashes, archive contents (MinHash/LSH) and image
  perceptual hashes; saved pair verdicts; `lookup` of external inputs without importing them.
- **Backup and restore** — full backups, verification, restore into a new folder, selective restore of assets
  or user data, scheduled backup jobs.
- **Export and diagnostics** — export of assets and selected files, diagnostic bundles, structured JSONL logs.

## Documentation

- [Command-line reference](docs/user/cli.md)
- [Building the desktop GUI](docs/user/build-gui.md)
- [Archive host protocol](docs/specifications/archive_host.md)
- Asset format 1.0 — normative: [manifest JSON Schema](schemas/manifest-1.0.schema.json) and the
  [golden ZIP corpus](tests/fixtures/golden)

Development documents are written in Russian: the requirements specification
([docs/tz](docs/tz/drafts/TZ_catalog_3D_2D_draft_v1.8.md)), [roadmap](docs/plan/roadmap.md),
[architecture decisions](docs/decisions/ADR_log.md), [tasks](docs/tasks/README.md),
[reports](docs/00_INDEX.md) and the working specifications of the
[asset container and manifest](docs/specifications/container_manifest_v1.md),
[backup format](docs/specifications/backup.md), [export](docs/specifications/export.md),
[format versioning](docs/specifications/versioning.md) and [filesystem support](docs/specifications/fs_support.md).
The program interface, user documentation and code are in English.

## CLI at a glance

```text
am version                         program, format and archive engine versions
am library init|info|list|sync|rebuild|verify|log|trash|restore|purge|copy|add-ready
am import scan <path>... --plan <plan.json>    propose an editable import plan
am import run --plan <plan.json> --library <dir>   apply the reviewed plan
am asset create|inspect|validate|verify|extract
am dedup run|review                find duplicates inside a library
am lookup <library> <path>...      check external inputs against a library
am relations list|set|clear|export|import      saved verdicts on asset pairs
am features build|status           image features for visual matching
am library backup|verify-backup|restore|restore-assets|restore-userdata|backup-schedule
am export <library> <asset-id>... --to <dir>   export assets or selected files
am analyze <path>...               analyse sources without importing
am jobs run <library>              run queued and scheduled jobs
```

See the [CLI reference](docs/user/cli.md) for options, JSON output, error identifiers and exit codes.

## Build

Requirements: CMake ≥ 3.28, Ninja, Python 3.12 and a C++20 compiler (Visual Studio 2022 / MSVC 14.44 on Windows,
GCC 13 on Linux). Dependencies come from vcpkg pinned by `builtin-baseline` in `vcpkg.json`; Qt for the GUI comes
from official binaries pinned by [tools/qt/qt.lock.json](tools/qt/qt.lock.json). All downloads, caches and
temporary files stay inside the checkout (`.cache/`).

Install the Python test modules into a project-local directory:

```sh
python -m pip install --require-hashes --no-deps --target .cache/pylib -r tools/ci/requirements-test.txt
```

Windows:

```bat
tools\build_min.cmd                 minimal core build and tests
tools\ci\bootstrap_vcpkg.cmd
tools\build_cli.cmd                 am.exe and the full test suite
tools\build_gui.cmd                 am-gui (Debug); add --release for Release and deployment
```

Linux (including WSL):

```sh
tools/build_linux.sh min
tools/ci/bootstrap_vcpkg.sh
tools/build_linux.sh cli
```

On a minimal Ubuntu installation, install `build-essential cmake ninja-build git curl zip unzip tar pkg-config perl`
and `python3-pip`. `--offline` rebuilds from local caches only; `--ci` requires the Python checks and writes
`build/<preset>/junit.xml`; further arguments are passed to ctest, for example `tools\build_cli.cmd --ci -R cli_`.
Windows and Linux can share one checkout: they use separate vcpkg clones, installed trees and binary caches.
When sharing it, install Linux Python modules into `.cache/pylib-linux` and set `AM_PYTHON_EXTRA_PATH` to it.

## Continuous integration

The [GitHub Actions workflow](.github/workflows/ci.yml) runs six jobs with the same scripts:
`win-debug-min`, `win-cli`, `win-gui`, `linux-min`, `linux-cli` and `portability-linux`
(assets written on Windows are read and verified on Linux). Each job rejects unexpected skipped tests;
`linux-cli` also runs real disk-full tests on a small tmpfs volume.

## Repository layout

```text
src/<level>/, include/am/<level>/   layered core (ADR-0024): foundation → contracts → domain
                                    → jobs / storage / processing → services → application
src/application/                    public API, cli/, gui/
schemas/                            manifest JSON Schema, SQL schemas
tests/                              unit, cli, e2e, gui, golden fixtures, performance
tools/                              build scripts, CI helpers, Qt fetch and deployment
packaging/                          deployment file lists
spikes/                             technology spikes and their results
docs/                               user documentation, specifications, development documents
```
