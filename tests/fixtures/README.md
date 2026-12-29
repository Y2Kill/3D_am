# tests/fixtures — synthetic test data (ADR-0029, §13.4)

Each `<case>/` directory contains a test case.
- `input/` holds small generated inputs.
- `expected.json` gives machine-readable expectations for Asset contents, paths, SHA-256 hashes, exclusions and reasons, statuses and errors. The schema is `schemas/expected.v1.schema.json` (M1). Check IDs and times by their properties, without byte comparisons.

Generators live in `tools/fixtures/` (M1). **Never copy** files from the reference collection here.

See [`golden/README.md`](golden/README.md) for the independent ZIP corpus. Source manifests
and packaging parameters live in `tools/fixtures/golden/`. The generator is
`tools/fixtures/make_golden_zips.py`. `golden_regen_check` compares results byte for byte,
`golden_zip` runs the built CLI and `schema_check` checks expectations against
`schemas/expected.v1.schema.json`.

## Import corpus (T-034)

Each `import/<case>/` contains only `case.json` and an independently written `expected.json`.
The corpus covers SC-1…SC-16. Cases named `ch-*` check individual properties. Each run creates
input bytes, long paths, Unicode names and links in `<build>/import_corpus/<case>/source/`
with a fixed mtime. The runner never uses the owner's collection. Ready Assets come from the
golden corpus without modifying originals. The shared `tools/fixtures/zipgen.py` preserves
existing golden bytes and uses Deflate level 0.

The schemas are `schemas/import-case.v1.schema.json` and
`schemas/expected-import.v1.schema.json`, checked by `schema_check`. `source[]` describes
relative paths and kind (file, directory, zip, symlink or golden). Specify bytes in exactly
one way using content (UTF-8), hex, pattern + size (bytes) or zip with recursive entries. ZIP
entry names can have raw_name_hex/flags. Patches modify headers as in the golden corpus.

`scan` sets roots (relative to source, default `.`), args, optional profile_toml and library.
In plan_edits, select a node by path (`archive.zip!entry!nested-entry` for entries) instead of
UUID. Edits include decision, action, mode and merge (the entire candidate into the candidate
containing the into node). Changing an entry decision alone leaves the candidate's action=ask
intact. Confirm explicitly with a separate action edit.

`steps` defines scan/run/verify/rescan/add-ready and exit_code. Use name to repeat a command
with different expectations. In arguments `@library` expands to the case's isolated library. A
run step can supply its own plan_edits to check strict and partial modes on the same input.
Clear all AM_LOG_* variables from the environment. Keep the user profile and temporary files
in the case directory. Each CLI invocation leaves `command-NN.json` with its arguments, exit
code and output.

Match step expectations as recursive subsets. Arrays require exact length and one-to-one
matching in any order. Diagnostic paths use JSON Pointer. The scan view contains summary,
candidates, nodes by relative path, archives, archive_entries and archive_indices (archive
path → index → entry). Each candidate indexes entries by path.
reason_flags/warning_flags/match_flags are sets with true values. The full plan remains in
plan-N.json.

The run view contains summary and assets. Each Asset exposes the original manifest, files with
storage_relative/source_paths, input_count, object_counts, entries, object_entries (object
name!path → entry with file_sha256), raw_entries (Base64 → entry), nested_actions,
input_completeness, has_previews/has_sources and source_contexts with has_review. entries also
contains file_sha256 to link each source path to its file bytes. These dictionaries provide
convenient path lookups. When different objects share paths, check the full manifest,
object_counts and each files[] location. The runner checks UUIDs, revision, every file's
bytes, SHA-256, an unchanged source and an empty temporary area. An outer archive cannot
become a payload file. Only the relevant specialized container case allows this via
preserve_container.

To add a case, first derive the input and expected result with basis from the requirement.
Include at least one SC-n in scenarios and req. Set requires (windows/linux/symlink) for
platform-specific cases. Then run the following commands.

```text
python -I tests/import_corpus/run_import_corpus.py --am build/win-cli/bin/am.exe --cases tests/fixtures/import --work build/win-cli/import_corpus --case sc01-single-stl
python -I tools/fixtures/make_import_cases.py --work .cache/import-regen --check
ctest --test-dir build/win-cli -L import_corpus --output-on-failure
```

CMake discovers directories automatically and creates import_corpus.&lt;case&gt; with labels
import_corpus/req:*. On Linux, tests check the full scan and run refusal with
am.library.storage_read_only. Write checks report NOT_APPLICABLE. Symlink tests without
privileges explicitly SKIP (exit 77). The runner selects the branch using
write_unavailable_reason from library info. When Linux writes become available, run
expectations will apply without case edits.

SC-15 runs both rescans even on read-only filesystems. In expected.json, read_only_steps
specifies the full source contents with empty matches and action=import. An absent import
cannot establish a match or skip-identical. The primary steps expectations apply automatically
when writes are allowed. import_corpus_selftest runs negative runner tests.
import_corpus_regen_check checks generator determinism and boundaries.
