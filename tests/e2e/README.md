# End-to-end tests (T-035)

Six scenarios run the actual `am` executable. Each process exits before the next step. The
scenarios live in `CASES`, the `SOURCE` recipe and the branches of `run_case`. With few
scenarios and IDs generated at runtime, a separate JSON language for dependent commands would
complicate checks. Expectations come from the specification, independently of program output.

| CTest | Coverage |
|---|---|
| `e2e-import-transfer` | Directory, ZIP and nested ZIP → import into A → full export → clean B |
| `e2e-ready-transfer` | Every positive golden case, including a newer minor, opaque data, claims and exact numbers. Separate A libraries avoid ID collisions |
| `e2e-copy-transfer` | New ID, revision 1, independent_copy/source_asset history and unchanged streams. Transfer both Assets |
| `e2e-index-rebuild` | Four identical snapshots after incremental indexing, rebuild, deletion/open/rebuild and sync --full |
| `e2e-trash-roundtrip` | Move to trash, reject export, restore and transfer. ZIP SHA stays unchanged |
| `e2e-selective-export` | Four presets. Check selected file names and hashes and the absence of an Asset manifest or marker |

Linux tests check explicit `storage_read_only` refusals without skipping the e2e tests. Write
sequences are marked NOT_APPLICABLE. A separate check reads the Windows bundle. These tests
cover only one transfer direction.

## Snapshots and isolation

`index_snapshot` opens SQLite with `mode=ro`, reads all logical tables including empty ones
and keeps column names. Full comparisons use `expect_match(exact=True)`. T-034 subset
comparisons stay unchanged.

`LOCAL_FIELDS` and `LOCAL_META` define specific exceptions.

- Between A and B, exclude `assets.rel_path`, `in_trash` and `zip_mtime_ns`.
- Within A, exclude nothing from `assets`. Compare the path, trash flag and **mtime**. In `e2e-index-rebuild` one Asset stays in the trash in every snapshot.
- Both comparisons exclude the `meta.rebuilt_at` and `meta.writer_session` rows. The current runner also excludes index_instance and index_generation.
- Exclude the local INTEGER PRIMARY KEY `suggestions.id`.
- Replace physical FTS5 tables of type `shadow` with visible FTS rows and `fts5vocab(instance)`. Replace `doc` and `fts_rowid` with full row contents, preserving links and repetitions.

Always compare `rebuild_required`, ZIP size and ZIP SHA. Include unknown tables and columns.
Within A, matching mtime provides further evidence that rebuild/sync leave ZIPs untouched.
Rebuilding can change physical FTS rowids. Text and tokens stay identical.

Before creating B, rename the source and A and check that the old paths are gone. B has its
own HOME/USERPROFILE/LOCALAPPDATA/XDG_STATE_HOME/TMP/TEMP/TMPDIR. An argument guard rejects
both old and renamed paths and A's environment. A gets local favorites. All userdata tables in
B stay empty. Run negative self-tests without the CLI.

```text
python -I tests/e2e/test_e2e_self.py
```

To add a scenario, add a `CASES` entry, explicit expectations in `run_case` and a CTest with
labels `e2e;req:...`. Add a negative test after changing normalization. Process and CTest
timeouts and the 2 MiB bundle limit are hypotheses to guard test runs. They set no product
performance requirements.

## Windows → WSL / CI

On Windows the `e2e_portability_bundle` CTest creates `build/e2e/portability/`. It contains
full exports of the synthetic import and all positive golden cases, four selective ZIPs, a
plain ZIP of a library with three Assets (one in the trash), Windows snapshots and
`bundle.json` with SHA-256 hashes and sizes. Golden cases with matching IDs come from
different libraries. Verification needs neither the original libraries nor the source.

From the project root in WSL, run **the same command as CI**.

```sh
python3 -I tests/e2e/check_portability.py --am build/linux-cli/bin/am --bundle build/e2e/portability --work build/e2e/portability-linux
```

Check all hashes first. Then check V1–V4/inspect for each ZIP against normative golden
verdicts (partial/newer_minor allowed), selective ZIP contents, the unpacked library's
index/FTS/trash, read-only export with `queued:false` and add-ready refusal. Check that all
rows in all three databases and all ZIP hashes stay unchanged.

The local YAML check uses PyYAML already installed in WSL.

```sh
python3 -I tests/e2e/test_e2e_self.py --workflow .github/workflows/ci.yml
```

`portability-linux` depends on `win-cli`.
