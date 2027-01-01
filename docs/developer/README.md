# Developer guide

AM is a modular C++20 catalog with a Qt 6 desktop application (`am-gui`)
and a command line (`am`). The interface, user documentation and code are
in English. See the [project overview](../../README.md) for the Windows beta.

## Core capabilities

Windows supports library writes. Linux builds cover reading, validation,
verification and extraction. The command line also exposes operations that
are unavailable in the desktop application.

- The validator checks asset format 1.0 at levels V1–V4.
- Library operations include sync, index rebuild, verification, trash, restore, an operation log and crash recovery through a commit protocol.
- Import supports folders, nested ZIPs, ZIP name encodings, RAR4/RAR5, 7z and multi-volume sets. Review the plan between `import scan` and `import run`. RAR and 7z use a separate process. See the [archive host protocol](../specifications/archive_host.md).
- Matching uses file hashes, MinHash/LSH for archive contents and perceptual hashes for images. Save pair verdicts or use `lookup` on external inputs without importing them.
- Verify full backups, restore to a new folder, restore selected assets or user data and schedule backups.
- Export assets or selected files. Diagnostic bundles include filtered JSON Lines logs.

## CLI at a glance

```text
am --version                       program and format versions; --json adds the archive engine
am library init|info|list|sync|rebuild|verify|log|trash|restore|purge|copy|add-ready
am import scan <path>... --plan <plan.json>    propose an editable import plan
am import run --plan <plan.json> --library <dir>   apply the reviewed plan
am asset create|inspect|validate|verify|extract
am dedup run|review                find duplicates inside a library
am lookup <library> <path>...      check external inputs against a library
am relations list|set|clear|export|import      saved verdicts on asset pairs
am features build|status           image features for visual matching
am library backup|verify-backup|restore-backup|restore-assets|restore-userdata|backup-schedule
am export <library> <asset-id>... --to <dir>   export assets or selected files
am analyze <path>... --level <level> --out <report>   analyse sources without importing
am jobs run <library>              run queued and scheduled jobs
```

See the [CLI reference](../user/cli.md) for options, JSON output, error identifiers and exit codes.

## Build and test

Use CMake ≥ 3.28, Ninja, Python 3.12 and a C++20 compiler (Visual Studio 2022 / MSVC 14.44 on Windows,
GCC 13 on Linux). Libraries come from vcpkg pinned by `builtin-baseline` in `vcpkg.json`. Qt for the GUI comes
from official binaries pinned by [tools/qt/qt.lock.json](../../tools/qt/qt.lock.json). The minimal build needs only
GoogleTest, which CMake downloads. The build scripts keep
their downloads, caches and temporary files inside the checkout (`.cache/`).

Install the Python test modules into a project-local directory.

```sh
python -m pip install --require-hashes --no-deps --target .cache/pylib -r tools/ci/requirements-test.txt
```

### Windows

```bat
rem Minimal core build and tests
tools\build_min.cmd -LE periodic
rem am.exe, core and command-line tests
tools\ci\bootstrap_vcpkg.cmd
tools\build_cli.cmd -LE periodic
rem am-gui (Debug); add --release for Release and deployment
tools\build_gui.cmd
```

### Linux and WSL

```sh
tools/build_linux.sh min -LE periodic
tools/ci/bootstrap_vcpkg.sh
tools/build_linux.sh cli -LE periodic
```

On a minimal Ubuntu installation, install `build-essential cmake ninja-build git curl zip unzip tar pkg-config perl`
and `python3-pip`. `--offline` rebuilds from local caches only. `--ci` requires the Python checks and writes
`build/<preset>/junit.xml`. `build_min`, `build_cli` and `build_linux.sh` pass further arguments
to ctest, for example `tools\build_cli.cmd --ci -R cli_`. Tests labelled `periodic` need hours, a very large
generated library or a special volume, so they are excluded above.
Windows and Linux can share one checkout. They use separate vcpkg clones, installed trees and binary caches.
When sharing it, install Linux Python modules into `.cache/pylib-linux` and set `AM_PYTHON_EXTRA_PATH` to it.

See [Building the desktop application](../user/build-gui.md) for Qt, deployment and the offscreen check.
Other configurations, including `win-cli`, `win-debug` and `linux-cli`, are listed in [CMakePresets.json](../../CMakePresets.json).

## Continuous integration

The [GitHub Actions workflow](../../.github/workflows/ci.yml) runs six jobs with the same scripts. These include
`win-debug-min`, `win-cli`, `win-gui`, `linux-min`, `linux-cli` and `portability-linux`
(assets written on Windows are read and verified on Linux). Each job rejects unexpected skipped tests.
`linux-cli` also runs real disk-full tests on a small tmpfs volume.

## Repository layout

```text
src/<level>/, include/am/<level>/   layered core and public headers
src/application/                    public API, cli/, gui/
schemas/                            manifest JSON Schema, SQL schemas
tests/                              unit, cli, e2e, gui, golden fixtures, performance
tools/                              build scripts, CI helpers, Qt fetch and deployment
packaging/                          deployment file lists
docs/                               user documentation, specifications, developer notes
```

## Layers

Code of level `X` lives in `src/X/` and `include/am/X/`. Dependencies follow this order.

`foundation` → `contracts` → `domain` → `jobs` / `storage` / `processing` → `services` / `automation` / `plugin_runtime` / `ai` → `application`

- `foundation` uses no third-party libraries. Other levels hide external libraries behind their own interfaces.
- An interface needed by several levels belongs in `contracts`; the implementation stays on its own level.
- Only `storage::AssetRepository` changes asset ZIP files in a library.
- Commands are declared with `contracts::Command` and a `permission` level, and registered through `ICommandSink`.
- The `arch_check` test (`tools/arch_check/arch_check.py`) enforces the allowed dependencies.

## Errors and messages

- Functions return `am::Result<T>`. Exceptions do not cross module boundaries or the plugin C ABI.
- `am::Error` carries a stable code, a component and a `message_id`. User-facing messages live in `resources/messages/en.toml`.
- The user interface and command-line messages are in English.

## Tests

- Find unit tests in `tests/unit/test_<topic>.cpp`, command-line tests in `tests/cli` and window tests in `tests/gui`.
- Test data is synthetic and lives in `tests/fixtures`. Published golden ZIP files are never changed. Corrections come as new cases.
- `RecordProperty("req", …)` links a test to an identifier from the internal requirements. Include it in new tests.
- Tests labelled `periodic` need a lot of time or a special volume. Exclude them with `-LE periodic`.
- The optional target `am_measure_catalog_window` builds a benchmark of the catalog window over a generated library.

## Published formats

The [JSON schemas](../../schemas) of a released version do not change. The asset format is defined by the
[manifest schema](../../schemas/manifest-1.0.schema.json) and the [golden corpus](../../tests/fixtures/golden).

See the [specifications](../specifications/) for format and version details.

## Refresh the project screenshots

1. On Windows, use a Release build with OpenGL 3.3. Start with an empty settings folder and a new library called Workshop. From the extracted folder run `am-gui.exe --config-dir .\demo-settings --no-log`. Keep the settings, library and inputs in separate temporary folders.
2. Make 16 synthetic project folders, each with a same-named STL and a short Notes.txt. Use distinct shapes such as a fluted vase, a lamp shade and a cable reel. Use the light theme and 150% display scaling.
3. Drag the 16 folders into AM together. Choose **Scan Sources**, then **Contents**. Capture the 1040 × 580 import window before starting the import.
4. Import the assets. Tag Aster vase with Spiral and Vase and assign Home / Decor. Sort by title in ascending order. Use Cards with medium thumbnails and a 1320 × 890 window. Select Aster vase, click **Show 3D** and wait for every visible thumbnail.
5. Capture the window, then double-click the model and capture the viewer. Sizes above are in logical pixels. Replace any real folder path in the import window with a neutral one. Save just the client areas as `import.png`, `catalog.png` and `model.png` in `docs/user/images/`. Keep each under 500 KB. Check for paths, account names and computer names before publishing.
