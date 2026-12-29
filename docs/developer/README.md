# Developer guide

## Build and test

- Minimal build without vcpkg, the GUI and third-party archive support: `tools\build_min.cmd` on Windows, `tools/build_linux.sh min` on Linux. The full steps are in the main [README](../../README.md#build).
- Other configurations are presets in `CMakePresets.json`, for example `win-cli`, `win-debug`, `linux-cli`.
- The build scripts keep downloads, caches and temporary files in `.cache/` inside the checkout.
- [Building the desktop application](../user/build-gui.md) covers Qt, deployment and the offscreen check.

## Layers

Code of level `X` lives in `src/X/` and `include/am/X/`. Dependencies go in one direction:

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

- Unit tests: `tests/unit/test_<topic>.cpp`. Command-line tests: `tests/cli`. Window tests: `tests/gui`.
- Test data is synthetic and lives in `tests/fixtures`. Published golden ZIP files are never changed; corrections come as new cases.
- `RecordProperty("req", …)` links a test to an identifier from the internal requirements. New tests may omit it.
- Tests labelled `periodic` need a lot of time or a special volume. Exclude them with `-LE periodic`.
- The optional target `am_measure_catalog_window` builds a benchmark of the catalog window over a generated library.

## Published formats

The [JSON schemas](../../schemas) of a released version do not change. The asset format is defined by the
[manifest schema](../../schemas/manifest-1.0.schema.json) and the [golden corpus](../../tests/fixtures/golden).
