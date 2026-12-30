# Format and interface version registry (§14.7.1)

Requirements v1.7 §14.7.1 call for nine independently versioned entities. This registry gives the following information for each one.
- Where to find the version number.
- The current version.
- What constitutes an incompatible change.
- How to read older versions.

MUST means required, MUST NOT means prohibited, SHOULD means recommended and MAY means permitted. (Report 04, R-7.)

## Registry

| # | Entity | Version location | Current version | Incompatible change | Reading older or unknown versions |
|---|---|---|---|---|---|
| 1 | Application | `version-semver` in `vcpkg.json` → `am version` | 0.1.0-beta.1 | SemVer major | — |
| 2 | Asset ZIP format | `manifest.json` contains `format.id = "urn:uuid:0d40b3a5-39ae-48e6-a8e8-da18b1b8c128"` and `format.version = {major, minor}` ([specification](container_manifest_v1.md), [1.0 schema](../../schemas/manifest-1.0.schema.json), [1.0 golden ZIPs](../../tests/fixtures/golden/README.md), §19.4.14, ADR-0035) | **1.0 published 2026-11-14** (ADR-0039, schema, V1–V4 validator, T-013 golden ZIPs, passing Windows/Linux CI) | Major for incompatible changes. A minor change preserves structural compatibility but does not guarantee write access for older applications (§19.4.18.1). An optional field requires a minor change | See the capability matrix below. A newer version gives `Errc::unsupported` for unsupported operations. The application **MUST NOT rewrite** the ZIP (§14.7.4) |
| 3 | Asset revision | Manifest `revision` | — (data, independent of format) | — | See migration rules below |
| 4 | Persistent library data | `userdata.sqlite` and `state.sqlite` use `PRAGMA user_version`. `am-library.toml` uses `schema_version` | 2 / 3 / 1 | Any schema change → +1 and migration | Userdata 1 → 2 adds `attention_marks` (ADR-0066). Read v1 as an empty mark set. State 1 → 2 adds backup_schedule (T-040). 2 → 3 adds nullable pending_ops.base_file_sha256 (T-041). Keep existing rows. Migrate with a restore point (`VACUUM INTO`) and verify the result (§14.7.7). No read-only migration |
| 5 | Indexes | `index.sqlite` uses `PRAGMA user_version`. Each Asset's format version is in `assets.format_major` and `assets.format_minor` | 5 | Any change → +1 | **Rebuild** an incompatible index, selectively where possible, without migration (§14.7.11) |
| 6 | External plugin ABI | `sdk/include/am/am_plugin.h` defines `AM_ABI_VERSION_MAJOR/MINOR` | 1.0 (candidate pending S6, ADR-0026) | Major for incompatibility. Minor only for appending fields to structures | Neither load nor remove incompatible plugins. Preserve their settings and ZIP fields (§14.7.8) |
| 7 | Application settings and import profiles | TOML keys `settings_version` (planned) and `version` (profile, e.g. [`profiles/telegram.toml`](../../profiles/telegram.toml)) | 1 / 1 | Renaming a key or changing its meaning → +1 | Map keys on load. Preserve unknown keys. Warn and use defaults on incompatibility |
| 8 | Scenarios | JSON `format = "am-scenario"`, `version` (ADR-0027), planned schema `schemas/scenario.v1.schema.json` (M-S) | 1 | Step or expression syntax change → +1 | Validate commands before running. A missing handler MUST NOT be replaced by a similar one (§14.7.9) |
| 9 | Backups | `backup-manifest.json` contains `format = "am-backup"` and `version` (ADR-0030), schema `schemas/backup.v1.schema.json`, [description](backup.md) | 1 published 2026-11-29 (T-038 acceptance) | Backup structure change → +1 | Full backup, verification and restore to a new directory. The published schema is immutable. Selective restore (T-039) and jobs (T-040) leave the manifest unchanged. Reject unknown versions |
| 10 | Log record | JSON Lines `v`, schema `schemas/log-record.v1.schema.json` | 1 | Field meaning change → +1. Adding an optional field keeps the version | Diagnostics parse JSON without rounding numbers and count unparseable lines in dropped_lines |
| 11 | Diagnostic export | `diagnostics.json` contains `format = "am-diagnostics"` and `version`, schema `schemas/diagnostics.v1.schema.json` | 1 | Meaning or required structure change → +1 | Standalone local archive. Original logs and library stay unchanged. T-029 added optional metadata.unavailable[] without a version change |
| 12 | Import plan | JSON `format = "am-import-plan"`, `version`, schemas `schemas/import-plan.v1.schema.json`, `schemas/import-plan.v2.schema.json`, `schemas/import-plan.v3.schema.json`, `schemas/import-plan.v4.schema.json`, `schemas/import-plan.v5.schema.json`, `schemas/import-plan.v6.schema.json` | 6 | Meaning or required structure change → +1 | Reads v1–v5. V2 does not expand nested archives. V3 does not run RAR/7z or sets. V1 archive inputs require a rescan. V6 aggregates evidence per Asset, stores parameters/fanout and allows a shared manual skip. Automatic skip requires sha256_input for all objects. V5 stores one encoding decision per ZIP. V1–v4 keep per-name decoding. Reject unknown versions with `am.import.plan_invalid`. Check schema and semantics before use |
| 13 | Derived feature cache | `.am/cache/features.sqlite` (`PRAGMA user_version`), pairs `(sha256,algo,algo_ver)` and `non_images(sha256)` | Schema 2, pHash/dHash algo_ver=1 | Change the schema version for schema changes and algo_ver for formula changes | Backups exclude the cache. Writers upgrade schema 1 preserving pairs and recreate incompatible versions. Readers and the indexer open schemas 1 and 2 read-only |
| 14 | Workspaces | [workspaces.toml](user_config.md#workspacestoml), `version` | 1 | New required fields or meaning change → +1 | T-070 draft. Open newer versions read-only and use the built-in Default workspace |
| 15 | Key bindings | [keybindings.toml](user_config.md#keybindingstoml), `version` | 1 | New required fields or meaning change → +1 | T-070 draft. Open newer versions read-only and use default bindings |
| 16 | User interface | [ui.toml](user_config.md#uitoml), `version` | 1 | New required fields or meaning change → +1 | T-070 draft. Open newer versions read-only and use the system theme and Default |
| 17 | Connected libraries | [libraries.toml](user_config.md#librariestoml), `version` | 1 | New required fields or meaning change → +1 | T-070 draft. Open newer versions read-only without automatic connection |

**Additional machine-readable formats** follow the same versioning rules outside §14.7.1.
- `analysis.v1` is the `am analyze` report (ADR-0029), with `format = "am-analysis"`, `version = 1` and schema `schemas/analysis.v1.schema.json` (T-045). This format is independent of the import plan. A change to meaning or required structure requires a new version. `--reuse` rejects unknown versions.
- `match-result.v1` contains JSON Lines results from `am dedup run` with `format = "am-match-result"` and `version = 1`. Record types are `pair`, `group` and `summary`. Schema `schemas/match-result.v1.schema.json` (T-049) includes reserved verdict and image fields for T-050/T-052. The accepted v1 schema is immutable. Incompatible changes require a new version.
- `expected.v1` defines fixture expectations (ADR-0029).
- [applications.toml](user_config.md#applicationstoml) uses integer `version = 1` for local programs and ordered assignments (ADR-0064). Newer versions are read-only, with automatic selection disabled.
- Internal working copy records `open/records/<uuid>.json` use integer `version = 1` (ADR-0064). Each record binds the directory under `open/files/` to a library ID and root, Asset ID, File ID, revision, program ID, opening time and phase (`preparing` or `ready`). It records issued paths, roles, file identities and baseline digests, warnings, accepted additions and any pending operation and job. Preserve unrecognized records and their directories without launching or deleting anything. Both formats require a new version for changes to required fields or meaning.

## ZIP format capability matrix (§19.4.18.2)

The application explicitly declares its capabilities for each format version. `recognize`/`read` do not imply `write` (§19.4.7.5).

| Format version | recognize | read | validate | write | migrate | Notes |
|---|---|---|---|---|---|---|
| 1.0 | yes | yes | yes (V1–V4) | yes | — | Current, published 2026-11-14 |
| 1.x, x > supported minor | yes | yes, preserving unknown keys | V1, partial V2–V4 | **no** | — | Open the Asset read-only |
| Matching `format.id`, `format.version.major ≠ 1` | yes (by `format.id`) | no | no | no | — | `Errc::unsupported` |
| 1.0 with plugin TypeID or extension without a handler | yes | yes | Core V1–V4. Report plugin validation as unchecked instead of `invalid` | Only if the value stays **unchanged** and dependencies permit | — | ADR-0036 item 6 (R-09.4, R-09.5) |
| 1.0 with unknown numbers the serializer cannot guarantee to preserve exactly | yes | yes | yes | **no** until comparison by owner keys confirms preservation (ADR-0038) | — | ADR-0036 item 6 (R-09.8), ADR-0037 item 4 (all opaque JSON locations), ADR-0038 |
| Older or future container with safe opaque entries | yes | yes, preserving unknown data | V1–V4 as far as possible. Opaque streams reach at most `verified_crc_size_only`. Overall result `partial` | Only if preservation of opaque data and extra fields is proven, otherwise read-only | — | ADR-0037 item 9 (O-15). This does not establish full 1.0 validity. Copying compressed bytes grants no permission to rewrite the manifest or downgrade the version |
| Drafts before 1.0 (`am-asset`, bundle v0.1) | no | no | no | no | — | Never released. No migration (§19.6.2, C-02) |
| ZIP without the Asset `format.id` | no (foreign ZIP) | no | no | no | — | No legacy formats. 1.0 is the first version (ADR-0039 item 7) |

The 1.0 schema accepts only `minor = 0`. A newer minor version fails the 1.0 schema and follows this matrix (ADR-0036 item 6). Add a row with each newly supported version. Golden ZIPs for every released version are immutable (§19.4.18.2, §19.4.18.7). In 1.0, keep existing cases in `tests/fixtures/golden/` unchanged, including `asset.zip` bytes and expectations. Add only **new** cases consistent with published cases. The `manifest-1.0.schema.json` schema MUST NOT change. A change in meaning requires a new format version.

## Rules

1. **Lazy ZIP migration (§14.7.5).**
   - Migrate an older ZIP only when a change is needed, as part of the same `ChangeRequest`.
   - Batch migration uses a separate command with confirmation.
   - Application upgrades MUST NOT start bulk migration automatically.
2. **ZIP migration is transactional (§14.7.6)** and follows the commit protocol (ADR-0006).
   - Preserve the AssetID, original payload bytes, provenance, history and unknown compatible fields.
   - Record the technical conversion in `history` as `format_migrated` with `details{from, to, steps[]}`.
   - A migration that changes persistent data **increments `revision` by 1** in a single commit regardless of step count. Repacking alone leaves it unchanged (v1.8 §19.4.2.6, §19.4.18.3, question 47 resolved).
3. **Rolling back executables leaves data at their current version (§14.7.10).**
   - Reverse migrations are not guaranteed.
   - Before an incompatible format change, the application warns the user and offers to create a backup (ADR-0030).
4. **The range of supported older ZIP versions** will be decided after the first stable format version (§14.7.13).
5. **Every new version** MUST be recorded here in the same change as the code.

- `relations.v1` exchanges verdicts using `format = "am-relations"`, `version = 1` and schema `schemas/relations.v1.schema.json` (T-050, ADR-0042). Only active verdicts on Asset pairs are included. The recipient assigns new UUIDs. Reject unknown versions before writing. Changes to required structure or meaning require a new version.
  The CLI output of `dedup review list` is documented in [cli.md](../user/cli.md) and has no separate schema.

- `lookup-result.v1` is the JSON Lines stream from `am lookup` with `format = "am-lookup-result"`, `version = 1` and schema `schemas/lookup-result.v1.schema.json` (T-051, ADR-0042).
  For each object, emit `object`, then `match` records in ascending AssetID order, then `object_summary`.
  End the stream with one `summary`.
  This includes optional T-052 image fields. The accepted v1 structure is immutable.
  Incompatible changes require a new version.

- `query.v1` specifies the catalog condition tree, scope, trash and sort order with `v = 1`. Saved searches and CLI input use `schemas/query.v1.schema.json`. Incompatible changes require a new version.
- `query.v2` uses `schemas/query.v2.schema.json` and adds the `review` condition with `op = eq` and `value = pending` (`suggestion_count > 0`). For queries without attention, readers accept v1 and v2. Normalization and saving emit v1 without this condition and v2 with it. A v1 word remains a word. Never execute or overwrite an unknown version (ADR-0053).
- `query.v3` uses `schemas/query.v3.schema.json` and adds `attention` with `op = eq` and `value = marked` (ADR-0066). Readers accept v1–v3. Emit the minimum version after normalization, including under negation. Attention requires v3, review alone requires v2 and all earlier conditions use v1. Literal words in earlier searches retain their meaning.
- `find-result.v1` is the JSON Lines output of `am find` with `format = "am-find-result"` and `version = 1`. `schemas/find-result.v1.schema.json` defines record types and required fields. Incompatible changes require a new version.
- `find-result.v2` uses `schemas/find-result.v2.schema.json`. For one library without attention, set `version = 2` throughout the stream for a normalized v2 query or the `review` facet. If only the facet requires v2, the embedded query stays v1. Other v1 queries keep v1 output (ADR-0053).
- `find-result.v3` uses `schemas/find-result.v3.schema.json`, published 2026-12-26 (T-112). For multiple libraries without attention, all records have `version = 3`. The header replaces a single `index_generation` with `libraries` in request order. Each library entry requires `library_id` (MAY be `null` if unknown), `name`, `path`, `state`, `index_generation` and `message_id`. Available libraries have a generation and no skip reason. Others have a reason and no generation. The embedded query stays v1 or v2 under ADR-0053. Asset and summary fields follow v2. Single-library queries without attention keep v1/v2 and the previous cursor.
- `find-result.v4` uses `schemas/find-result.v4.schema.json` for a normalized v3 query or a request for the `attention` facet. All records use version 4, including execution errors. The header carries either a single `index_generation` or the same `libraries` array as v3. Embedded queries use their minimum version (v1–v3). The Asset fields stay unchanged. Notes never appear in the stream.
- `libraries.toml` version 1 keeps the current library's top-level `library_id` and `path`. Each optional `[[connected]]` table holds `library_id`, `path` and the last known `name` of another library. Resolve relative paths from the application directory. Count duplicate IDs once and report entry errors separately.
- `asset-view.v1` is the JSON Lines output of `am library show` with `format = "am-asset-view"` and `version = 1`. Each record follows `schemas/asset-view.v1.schema.json`. After `header` emit one `asset` or `not_found` per requested ID in input order, then `summary`. A failed invocation emits one `error` record. Incompatible changes require a new version.
- `am thumbnail --json` uses the shared CLI object with `command = "thumbnail"`. Success includes `library_id,asset_id,size,file_id,reason,key,cache_hit` and failure includes `error`. The image cache key is the lowercase SHA-256 of the ASCII string `thumb-v1:<sha256>:<size>`. The version covers area downsampling with alpha and WebP quality 80. Change the key version when the algorithm changes.
- `asset-files.v1` lists current files for `am library files list --json`, including an Asset in the trash. See schema `schemas/asset-files.v1.schema.json` and example `schemas/examples/asset-files.v1.example.json`. Keep ZIP order. Size is a decimal string and revision an integer. `cover` indicates the pinned cover.
- `asset-files-result.v1` gives the result of `am library create-asset` and `am library files add/replace/remove` and the corresponding job outcome. See schema `schemas/asset-files-result.v1.schema.json` and example `schemas/examples/asset-files-result.v1.example.json`. `changed` requires a revision and OperationID, `no_op` has only a revision and `queued` has a JobID without a revision. Job parameters for `asset.create` and `asset.files` and the checkpoint use internal version 1. Published job envelopes stay unchanged.
- `model-up-axis.v1` covers responses from `am model up-axis list/set --json` (T-127, ADR-0061). See schema `schemas/model-up-axis.v1.schema.json` and examples `schemas/examples/model-up-axis.v1.list.json` and `schemas/examples/model-up-axis.v1.set.json`. `saved_axis = null` means no value is stored. `effective_axis` is the axis used for display. Read failures use `outcome = "failed"`. Job parameters for `asset.model_up_axis` use internal version 1.
- `asset-sources.v1` gives the result of `am source list --json`. See schema `schemas/asset-sources.v1.schema.json` and examples `schemas/examples/asset-sources.v1.example.json` and `schemas/examples/asset-sources.v1.empty.json`. Sources follow ZIP order. Absent optional data appear as `null`. `unconfirmed` indicates `directory_inference` without `user_input`. Writes via `am source add/set/confirm/remove` use `metadata-edit-result.v1` for one Asset. Bulk operations use the existing `metadata-bulk-plan.v1` and `metadata-bulk-result.v1` formats.
- `metadata-edit-result.v1` is the result object for `am tag/category/meta/field/collection/saved-search` under schema `schemas/metadata-edit-result.v1.schema.json`. A successful edit returns an operation UUID string. Empty edits and list reads return `no_op=true`. Incompatible changes require a new version.
  The commands `am tag dict-remove`, `am tag merge`, `am category tree-remove` and `am field undefine` (T-103) use the same output for `tag`, `category` and `field` objects.
- `metadata-bulk-plan.v1` captures content decisions for `am meta bulk --dry-run`. Each JSONL line follows `schemas/metadata-bulk-plan.v1.schema.json`. Emit one `asset` line per Asset and a final `summary`. Execution rechecks the Asset and file checksums. The plan cannot predict later changes, I/O errors, locks, space shortages or cancellation.
- `metadata-bulk-result.v1` is JSONL for bulk edits, suggestion actions and batch trash operations. Each line follows `schemas/metadata-bulk-result.v1.schema.json`. Line types are `asset`, `suggestion` and `summary`. Incompatible changes require a new version.
  For `category.replace` the optional `branch_to` argument (CLI `--branch-to-json`) moves a branch. In this mode `value` and `branch_to` are arrays of source and destination path segments. Without the argument, list replacement works as before. The action list and plan and result schemas stay unchanged.
- `suggestions.v1` is the `am suggestion list --json` object with an array of suggestions, derived state and the `applied` flag. See schema `schemas/suggestions.v1.schema.json`. Incompatible changes require a new version.
