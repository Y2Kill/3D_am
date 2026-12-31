# Command-line interface

`am` operates on standalone asset ZIP files and library directories. In a writable
library, you can edit asset metadata and organize collections and saved searches.
All text and JSON output is UTF-8.

Run `am --help` or `am asset <command> --help` for command help.

## Commands

### Version and archive engine

`am --version --json` includes `archive_engine`:
`protocol`, `engine`, `engine_version` and `engine_sha256` identify the verified
library loaded by the separate archive host. If the host or its verified engine
is unavailable, the field contains `available: false` and its `message_id`.
There is no automatic fallback to another archive backend.

### Scan source inputs

```text
am import scan <path>... [--profile default|telegram|folders|file.toml] [--library <dir>] [--hash] [--skip-identical] [--single] [--min-jaccard <n>] [--near-jaccard <n>] [--max-file-fanout <n>] [--min-crc-overlap <n>] [--near-crc-overlap <n>] --plan <out.json> [--json]
```

Scan reads files and directories and proposes an editable `am-import-plan` v6 JSON file. It does not modify sources or create assets. ZIP, RAR4, RAR5 and 7z entries are listed by signature; existing asset ZIPs are validated and proposed separately. A verified 3MF project remains a file. `import run` applies the edited plan; plans v1–v5 retain their earlier behavior.

The built-in `default` profile proposes one candidate per selected root. `telegram` treats the first directory level as unconfirmed source context and proposes model directories at the next level. Custom TOML profiles can change these version 1 suggestions. `--single` combines remaining inputs; recognized ready assets, including invalid ones requiring review, always stay separate. You can explicitly move a ready ZIP into a `new_asset` candidate as an ordinary file when editing the plan.

Use `--profile folders` for a folder with several models at mixed directory depths.
After reviewing the plan, `am import run --plan review.json --library LIB --enqueue-only`
prints the parent job ID and candidate statuses. Use the ID with `am jobs show`.

During `am import run`, a read failure on an unavailable source puts the affected job in `waiting_resources`. The command reports the source path once. Reconnect it at the same location. Other sources can continue. Ctrl+C requests a safe stop even during the wait. If the automatic wait ends, the job stays pending. Run `am jobs run <library>` after reconnecting. A busy journal before publication also allows an automatic retry with the same operation ID.

```text
am import scan ./incoming --profile folders --plan ./review.json
```

The scanner recognizes models, slicer files and archives by content. For unknown signatures and generic OLE containers, it also checks model, CAD and slicer extensions such as `.fbx`, `.step` and `.lys`, ignoring case. A PDF named `fake.stl` still counts as a document. Excluded system files cannot start a candidate.

For a custom profile, set `candidate = "payload_dir"` under `[boundaries]` and give the profile its own ID. The saved plan omits the strategy, so the IDs `default` and `telegram` retain their historical handling of ZIP encoding decisions. Use `payload_extensions` to add extensions outside the file type registry. The `folders` profile includes `["glb", "gltf", "amf", "dae", "off", "3ds"]`.

Names such as `STL`, `Supported` and `Parts` group subfolders with the parent, ignoring case. Two or more other model subfolders make the directory a source context. Their parent names remain unconfirmed suggestions. Images and documents can accompany a model. Alone, they do not create candidates in this profile.

- **High** covers a model folder with its parts.
- **Medium** flags a folder with its own payload and one other model subfolder, or archives with different base names.
- **Low** flags a loose input in a context directory. It starts with `action: "ask"`. Review the boundary, then set `action` to `"import"` or `"skip"` in the plan. Other candidates can run while this decision is pending. Choosing a ZIP name encoding or finding an exact match with `--skip-identical` leaves the boundary pending.

With `folders` or a custom `payload_dir` profile, the confidence line also shows how many source files are outside all candidates. For example, `high=1 medium=1 low=1 outside_files=3` means three candidates and three files left outside the plan. A file excluded inside a candidate does not count toward `outside_files`. Review this count even when the scan is complete.

The line follows the text summary on stdout. With `--json` it goes to stderr, leaving the JSON summary unchanged. The older profiles report only the three confidence counts on stderr.

`--library` reads the library index without opening its asset ZIPs. Name/size matches are weak hints. `--hash` computes input SHA-256; `--skip-identical` requires it and skips only candidates whose every input object matches a stored input hash. Other matches require review. Identical file sets (`set_equal`) and file SHA matches never enable automatic skip: the original input must match, including every volume. In v6, users may manually set any candidate to `action = "skip"`; run reports `skipped` without opening the source or archive host, even with unresolved encoding. Library and source paths must not overlap in either direction. SQLite may maintain its normal library WAL/SHM files; database, asset and configuration contents are unchanged.

Put `--plan` outside every source root. The output must be new: publication never overwrites an existing file. With `--json`, stdout contains one summary object with node/candidate counts, kinds/actions, exclusions, questions, matches and completeness; status and errors go to stderr. Exit codes: 0 for a completed scan (also when explicitly marked incomplete), 2 for usage/profile/overlap errors, 3 for interruption, 4 for unavailable sources/library/output. Ctrl+C stops at a safe point and leaves no plan or temporary output.

Nested links are recorded and skipped; an explicitly selected root link is resolved. Unknown types, empty files and possible duplicates are retained unless a profile rule says otherwise. Exclusions and boundaries are suggestions. Profiles do not confirm inferred provenance or authorize partial import. Nested archive decisions and their limits apply during scan/run; preview and group sections remain deferred. Large-tree limits are configurable hypotheses, not performance guarantees.

RAR/7z uses the separately installed, verified archive host. Without it a host
archive is unreadable during scan; run defers the candidate with
`am.import.run.archive_host_unavailable` without creating a child job.
Volume naming is only a hint: headers confirm RAR/7z sets. A naming-only set
without a signature remains unconfirmed and does not make scan incomplete.
Missing/misordered volumes and unsupported split ZIP sets require review;
unused trailing volumes are shown explicitly. Run records hashes of used
volumes and stores their selected contents, not the original volumes.

`copy_suffix` (`X.rar`, `X (2).rar`, ...) is disabled in `default` and in custom
profiles that do not override `[volumes]`. `telegram` enables the naming hint:
headers partition it into real volume sets and standalone archives. Rejected
hints add the informational reason `volume_hint_rejected`; copies of numbered
volumes remain separate with `volume_copy_unmerged`. These reasons do not ask
for a decision by themselves. ZIP copies stay standalone. No copy is substituted
for a missing volume; unreadable remainders require review.

Host samples cover archive/specialized extensions and AppleDouble only, in one
extraction call; ordinary records have no `detected` field. All actual output,
including discarded sample bytes, consumes the shared budget. Nested archives
involving RAR/7z require `--library` for numeric temporary files in its managed
area. Choose `expand`, `include` (preserve), or `exclude`; volume sets inside
archives are not assembled. CRC/size failures stop strict import. Partial mode
records failed/unavailable entries with incomplete completeness; limits always
stop the candidate. Password entry is not implemented.

### Asset and library commands

```text
am asset create <files...> -o <out.zip> [--title <text>] [--json] [--verbose]
am asset inspect <zip> [--json] [--verbose]
am asset validate <zip> [--json] [--verbose]
am asset verify <zip> [--level quick|selective|full] [--file <FileID>]... [--json] [--verbose]
am asset extract <zip> -d <dir> [--file <FileID>]... [--names original|stored] [--manifest] [--json] [--verbose]
am library rename <dir> --name <text> [--json]
am library init <dir> [--name <text>] [--json] [--verbose]
am library info <dir> [--json] [--verbose]
am library rebuild <dir> [--json] [--verbose]
am library sync <dir> [--full] [--json] [--verbose]
am library verify <dir> [--full] [--no-trash] [--json] [--verbose]
am library log <dir> [--asset <id>] [--job <id>] [--after <seq>] [--limit <n>] [--json] [--verbose]
am library list <dir> [--json] [--trash] [--verbose]
am library copy <dir> <asset-id> [--json] [--verbose]
am library trash <dir> <asset-id>... [--json] [--verbose]
am library restore <dir> <asset-id>... [--json] [--verbose]
am library purge <dir> (<asset-id>... | --all) --yes [--json] [--verbose]
am library add-ready <dir> <zip>... [--json] [--verbose]
am library add-ready <dir> <zip> --replace <current-manifest-sha256> [--json] [--verbose]
```

### Library initialization and status

Library writes have one process owner. While `am jobs run` owns a library,
another process cannot pause, resume, cancel, retry, move or answer its jobs,
enqueue more work, or run a writing library/import command. It receives
`am.library.locked` with the `open_read_only` action (exit 4). IPC control is
not available yet. Send Ctrl+C to the running owner to request a safe shutdown;
after it exits, use `jobs pause` or `jobs cancel`, then restart `jobs run`.

Repeating `jobs cancel` on a cancelled root job checks its children again. If
a previous cancellation stopped on a storage error, the retry cancels the
remaining eligible children. A cancelled root with no pending cancellations
returns success.
`jobs list`, `jobs show`, `library info` and `library list` remain available
for read-only inspection, including committed progress. `library info` shows
`owner: locked`; `am.library.writer_active` is informational and includes the
owner diagnostics. `am.library.recovery_pending` is reserved for an unclosed
session whose owner lock is free. Readers never recover jobs or remove orphans.
Full and selective export can use the direct read-only path while another
process owns writes. Linux production writes remain subject to the filesystem
support policy and can return `am.library.storage_read_only` first.
SQLite contention during writable opening uses the same `locked`/`open_read_only`
guidance and retains the original database failure as its cause; `owner` still
describes the OS owner lock, rather than inferring ownership from a database lock.

`am library rename "My library" --name "Studio"` changes the display name under the library write lock. The folder, library ID and connection settings stay unchanged. A busy or read-only library cannot be renamed.

`am library init "My library" --name "Models"` initializes a new or empty directory.
Its empty index is complete (`rebuild_required: false`); no initial rebuild is
needed. An index recreated after deletion or damage still requires a rebuild.
Its parent must exist. It creates `assets/`, `trash/`, the `.am/` working directories,
and three SQLite databases, then publishes `am-library.toml` last. Initialization
does not retain a write-owner lock. Reinitializing an existing library or any
nonempty directory returns exit code 4 (`am.library.not_empty`).

An interrupted initialization may leave a nonempty directory without
`am-library.toml`. Inspect and remove that incomplete directory before retrying;
initialization does not repair or overwrite it.

`am library info "My library" --json` opens the library read-only. It reports
`library_id`, `name`, `created_at`, `schema_version`, `mode`, `capabilities`,
`write_unavailable_reason`, `owner` (`free` or `locked`), and `databases` with
`index`, `userdata`, and `state`. Each database has `state` and `user_version`
(null when unknown). States are `ok`, `missing`, `incompatible`, `newer`, or
`unavailable`. An open database also reports `read_mode` (`wal` or `immutable`);
an unavailable database reports `reason` (`wal_pending` or `open_failed`). The
index reports `rebuild_required` when its schema is understood. Locked-owner
diagnostics appear in `owner_detail` and do not establish ownership themselves.

Reading may create SQLite service files `-wal`/`-shm` beside existing databases.
Library data and main database files remain unchanged; missing databases are not
created. When the working directory is not writable, an existing database without
pending WAL pages is opened as immutable; a nonempty WAL instead produces
`unavailable`/`wal_pending` so uncheckpointed data cannot be silently omitted.
`info` returns 0 when the library configuration is understood, even if a database
is missing or unavailable. A directory without configuration returns 4; invalid
configuration returns 1. Unknown TOML keys are accepted without rewriting them.

### Save a model's up axis

```text
am model up-axis list <library> <asset-id> [--json]
am model up-axis set <library> <asset-id> <code> (--file <file-id>... | --all [--yes])
    --expected-rev <n> [--expected-manifest-sha256 <hex>] [--enqueue-only] [--json]
```

Use `list` to get the revision, manifest SHA-256 and the list of STL, PLY, OBJ and 3MF files in manifest order,
including in Trash. In text output the columns are FileID, effective axis, saved
axis (a dash if absent) and path. JSON follows `model-up-axis.v1`. Repeat
`--file` for individual models. `--all` selects all four formats. Add `--yes` to replace different
saved values. The refusal gives the count. Saving updates the selection in one
revision and waits for its job unless you use `--enqueue-only`. Independent
edits can coexist. A changed file, orientation, field definition or membership
of the full selection requires a fresh list. The optional digest pins the exact
manifest. Model bytes and file dimensions stay unchanged.

The file enum `user:e3a7b61f-d21d-4a9a-ae19-16d3b165d566` is named
`Model up axis`, with schema revision 1 and scope `["file"]`. Its options
and centered display coordinates before camera movement are given below.

| Code | Label | Display coordinates |
|---|---|---|
| `z` | Z up | (x, y, z) |
| `y` | Y up | (x, -z, y) |
| `x` | X up | (-z, y, x) |
| `neg_z` | -Z up | (-x, y, -z) |
| `neg_y` | -Y up | (-x, -z, -y) |
| `neg_x` | -X up | (z, y, -x) |

Saving `z` clears the value. Missing values use Z. Unknown values use Z with
a warning and can be replaced. An incompatible definition also gives a warning
and blocks saving. Labels, option order and extra codes can vary. All six codes
must be present, with file scope only and no default, constraints or dependencies.

### Create an asset and edit its files

```text
am library create-asset <library> --title <text> [--tag <tag>]... [--category <name>]...
    [--category-json <array>]... [--keep-duplicates] [files...]
am library files list <library> <asset-id>
am library files add <library> <asset-id> [--keep-duplicates] [--cover <file-id>] <files...>
am library files replace <library> <asset-id> <file-id> <file> --yes
am library files remove <library> <asset-id> <file-id> --yes
```

All five commands support `--json` and `--verbose`. Write commands also accept
`--enqueue-only`. Without it the command runs only the job it just queued.
For example, start with a title, add two files together and find their IDs.

```text
am library create-asset ./models --title "Desk lamp" --tag brass --category Lighting
am library files add ./models <asset-id> lamp.stl photo.jpg
am library files list ./models <asset-id>
```

The title must contain text. A category is one literal segment, including any
slashes. For a nested category pass a JSON array such as
`--category-json '["Furniture","Lighting"]'` in a shell that supports single
quotes. Repeat the options to add different tags or paths. Exact duplicates
are rejected. Creation stores the metadata and all accepted files in revision
one. An empty asset can be searched, edited, backed up and exported as a ZIP.
A filtered export needs a matching file. `am asset create` still builds a
standalone ZIP and requires files.

Supply ordinary files. Folders, links and devices are rejected. Archives are
stored as files. Use import to unpack a set. Each batch has its own input ID.
Within a batch, base names must be unique after Unicode normalization and
case folding. The ZIP records original names and modification times. A name
may be shortened or made safe for Windows. By default the first file with a
given size and SHA-256 wins, including files already in the asset. A skipped
duplicate reports the matching file ID. Use `--keep-duplicates` to store it.

`files list` shows current FileIDs, byte counts and internal paths in ZIP order,
including assets in the trash. Its `asset-files.v1` JSON also includes the
revision, SHA-256, type ID (or null) and a boolean `cover` for the pinned image.
When adding files, `--cover` takes an **existing** image ID. An existing pinned
cover stays in place and produces a warning. If all files are skipped, the
operation leaves the cover and revision unchanged.

**Replacement and removal discard the previous bytes.** Back up the library
first if you need them. Replacement preserves the FileID, ZIP path, metadata,
group membership and cover. The class (model, image or other) and extension
must match. Extension case is ignored, but `.jpg` and `.jpeg` differ. Identical
content leaves the ZIP untouched. Regenerate generated files with their handler.
Removal also removes matching previews and group memberships. An empty group
remains. Removing the pinned image returns cover selection to automatic.
Resolve references in licenses, fields, claims and extension dependencies
before removing a file. Extension dependencies can also prevent replacement.
If a file cannot be opened, text output identifies it by name and position in
the input list. The parent path stays private.

After removal, independent `library copy` is unavailable for that asset
(`am.repo.copy_history_unsupported`). To start a new asset, export the current files and use `am library create-asset`.

Writes require a writable library and an active asset. Keep the original files
available and unchanged until the job finishes. Local job parameters shown by
`am jobs show` contain full source paths. A changed or missing target cancels the
edit even if the job waited in the queue. Other metadata edits can be retained.
A write rewrites and verifies the entire ZIP. Ctrl+C requests a stop before
publication. After publication the journal and index must finish. Resume with
`am jobs run <library>`. Recovery recognizes an already published operation
even after later edits and reports its original revision.

The write result is one `asset-files-result.v1` object. A queued result has a
job ID. A changed result includes the revision and operation ID. A `no_op`
includes the unchanged revision. File rows follow input order. The same result
is available from the completed job. Diagnostics and verbose progress go to
stderr. Exit 0 means queued, changed or unchanged (including skipped duplicates).
Exit 1 signals a failed container check, 2 an argument or confirmation error,
3 interruption, pending attention or a partial check or update, and 4 a refused
or failed operation. Check the outcome and revision before retrying after exit 3.

### Library index

`am library rebuild <dir> --json` takes the library write-owner lock and rebuilds
the index in one transaction from `assets/*/*.zip` and `trash/*.zip`. It does not
change asset ZIPs or user data. Existing readers see the previous index until
commit. The result contains `indexed`, `skipped` (path, reason, message ID),
`ignored`, and `duration_ms`. Unreadable ZIPs, unsupported formats, mismatched
IDs, and duplicate IDs are reported without failing the whole rebuild. Files
with other names are ignored. These files are never removed. A successful
rebuild returns 0 even when files were skipped; lock, read-only, I/O, and
transaction failures return 4.

After a successful rebuild, earlier pending or interrupted rebuild jobs for
this library appear as `cancelled` with `am.jobs.rebuild_superseded`. Jobs
created during the rebuild stay in the queue. If a reader still needs the old
index, the application can reclaim journal space later, on close or when the
library next opens for writing. Read-only opens skip this cleanup.

Manifests that pass V1 and V2 are indexed. A newer minor format that passes V1
and reports V2 as `not_applicable_newer_minor` is indexed with `health: warn`
and detail `am.catalog.newer_minor`, provided its required summary fields have
the expected types. If V3 fails, the index retains the
asset summary, original manifest, and title-search entry with `health: corrupt`.
It omits child rows and filename search entries, and leaves `primary_preview`
null, because references and identifiers may be inconsistent. Newer minor
summaries use the same restrictions.

`am library sync <dir> --json` checks the same candidate paths in one transaction.
It reads added ZIPs and ZIPs whose relative path, size, or modification time has
changed. Unchanged ZIPs are not opened. Moving a ZIP between assets and trash
updates its indexed path. Duplicate IDs use the first relative path in sorted
order (`assets/` before `trash/`); other copies are reported as skipped. A ZIP
outside its AssetID shard is skipped with reason `wrong_shard` before duplicate
IDs are resolved. The shard name is the final two hexadecimal digits of the ID.

Missing ZIPs retain their summary, child rows, and search entries with
`health: missing`. A ZIP that becomes unreadable retains its last indexed data
with `health: corrupt` or `unsupported` and the new size and modification time.
Restored missing ZIPs are always read again. If either `assets/` or `trash/`
cannot be enumerated, sync fails without marking any asset missing.

Use `--full` to read every candidate. This detects changes that preserve both
size and modification time. Sync refuses with exit code 4 when
`rebuild_required` is set; run `rebuild` first. Sync never clears that flag.
The result contains numeric `added`, `updated`, `unchanged`, newly marked
`missing` asset IDs, `skipped` (path, reason, message ID), `ignored`,
`duration_ms`, and boolean `full`. A committed sync returns 0 even with skipped
or missing files; text output warns about them. Lock, read-only, I/O, and
transaction failures return 4.

`am library list <dir> --json` reads the current index and returns `assets` plus
`rebuild_required`. Rows contain `asset_id`, `revision`, `title`, `health`,
`file_count`, `content_bytes`, and `in_trash`. Byte counts are decimal strings;
an unknown or overflowing total is null. `--trash` includes trash rows. A stale
index produces a warning and still returns 0. Use `sync` for disk changes or
`rebuild` when required. Automatic filesystem watching is planned separately. `info` also reports
`indexed_assets` (null if the index is unavailable).

### Recovery and library verification

Ordinary library opening checks SQLite versions, required tables and columns,
and index metadata. Opening a catalog for writing rebuilds an incompatible
index from the library ZIPs.

After an unclosed writer session (including a missing session marker), writable
catalog opening runs `integrity_check` on state, userdata and index before
journal recovery. It also checks foreign keys in state and userdata. Damage in
either database prevents writable opening. A
damaged index is discarded and rebuilt. Recovery then refreshes affected index
rows and runs stat-based sync where appropriate. Individual blocked or unresolved
operations produce warnings with their operation IDs and paths. Read-only opening
reports pending recovery without running database checks or recovery writes.

A missing `state.sqlite` is recreated only when opening for writing. The command's
JSON includes an `am.library.state_recreated` warning, and `library log` records
the event. Later `library info --json` reports `databases.state.state = "ok"`,
`reason = "recreated"`, and `recreated_at` from the latest event. This is a
historical notice: the database is usable, but its previous queue and commit
journal were lost. Existing corrupt or schema-incomplete state databases are
never silently recreated.

That first opening retains orphan commit files regardless of age. An unclosed
session with an empty or missing state WAL also retains them for one opening,
with recovery detail `journal_may_be_lost`; this indicates suspicion, not proof
of WAL loss. After a successful close the usual orphan age policy applies.
Operations with journal rows retain their normal recovery behavior.

Database writes report `am.db.insufficient_space` for `SQLITE_FULL` or an I/O
error whose native cause is disk full. Free space and retry, or abort. Write
failures before ZIP replacement do not publish an asset or export. Once a ZIP
has been replaced, it remains confirmed even if the index update runs out of
space: the existing index warning carries the space error and `free_space`
action. Its exit status follows the usual index-warning rule; use `sync` or
`rebuild` after freeing space. A normal clean opening still avoids scanning all
database pages; both verification levels check state explicitly.

`am library verify <dir>` checks the ZIP candidates on disk, including trash,
independently of index contents. The default quick check runs V1–V3 without
reading payload streams. `--full` also checks stream size, CRC, and SHA-256;
`--no-trash` excludes trash. ZIP bytes remain unchanged.

JSON contains `level`, `total`, `checked`, `ok`, `warn`, `corrupt`, `unsupported`,
`unreadable`, `cancelled`, `duration_ms`, `index_updated`, `items`, `skipped`,
`ignored`, `recovery`, and `databases`. Items include the asset ID, relative path, trash and
index flags, status, message ID, and an optional JSON pointer or failed stream.
Only non-OK items appear by default; `--verbose` includes every checked asset.
Recovery reports recovered operations, reindexed IDs, the previous session
state, and optional startup sync. The service opening report also exposes the
read-only pending count.

Database verification runs `quick_check` by default and `integrity_check` with
`--full` on all three databases. Full verification also runs `foreign_key_check`
on state and userdata. A violation identifies the table and key in `detail`.
The `databases` object has `index`, `userdata`,
and `state` entries, each with `status` (`ok`, `corrupt`, or `unavailable`), `check`,
`detail`, and `message_id`. Text output includes the same findings. A damaged
index produces a warning. Writable verification persists a rebuild marker; the
next writable catalog open rebuilds it. Read-only verification reports findings
without persisting changes. State or userdata damage produces exit code 1, including
when it prevents recovery during writable opening.

With a usable writable index, verification records corrupt or unreadable indexed
assets as corrupt in one final transaction. It restores previously corrupt rows
after successful full verification. Quick verification reports its V1–V3 counts
and emits `am.catalog.known_corrupt` if unchanged ZIPs retain known stream
damage. In that case `known_corrupt` gives their count, including trash.
Run `verify --full` after a rebuild to detect V4 damage in the rebuilt index.
Verification does not add unindexed ZIPs or change rows for
missing ZIPs. An unchanged ZIP retains its corruption mark during stat-based sync.
On Linux or storage without supported production writes, verification retries
read-only and reports `index_updated: false`; verification still runs.

Exit codes are 0 for OK/warnings, 1 for corrupt or unreadable assets or damaged state/userdata databases, 3 for
unsupported assets or cancellation, and 4 for opening or operation errors.
The service API supports progress and cancellation between assets, committing
index results for the assets already checked. The CLI has no cancellation flag.

### Library operation log

`am library log <dir>` reads the persistent operation log in read-only mode,
including on Linux. It reports ready imports, independent copies, trash/restore/
purge, startup recovery, and library verification. Asset `create`/`change` history
stays inside the ZIP; `sync` and `rebuild` return reports without log entries.
A failed log append produces a warning and leaves the completed operation intact.

Entries are ordered by increasing `seq`. `--asset` and `--job` filter entries;
`--after` selects entries with a larger sequence number. `--limit` accepts 1–1000
and defaults to 100. JSON contains `entries` and `next_after` (the last sequence
number, or null for an empty page). Each entry contains `seq`, UTC `at`, `level`,
`code`, `job_id`, `asset_id`, technical `message`, and parsed `detail`. Exact JSON
numbers in details are retained. Text output uses event codes for translated
messages; `--verbose` adds technical diagnostics. Successful reads return 0,
including empty results; invalid arguments return 2.

Job storage now persists states, progress, decisions, and queue positions.
Opening for writing recovers interrupted running jobs after ZIP recovery and
reindexing; read-only opening reports them without changes. The attempt counter
increases at each actual start, rather than during recovery. Retry policy uses
an adjustable `max_attempts` (default 3, a hypothesis for measurement). The CLI never cleans history automatically.

`am jobs remove <dir> <job-id>... [--json]` removes each finished top-level
job and its children in one transaction per root. All of them must have
succeeded, failed or been cancelled. Assets and exported files stay in place.
**Removing an import forgets its plan. Running it again can create duplicate
assets.** The JSON results include `job_id`, `ok` and, on failure, `message_id`.
A rejected removal returns exit code 4. Other requested IDs are still tried.

### Independent asset copy

`am library copy <dir> <asset-id>` creates a separate asset in the same library.
It reads one snapshot of the active source, assigns a new AssetID and new local
instance IDs, and remaps their references and `content/<InputID>/` paths.
Payload bytes and their SHA-256 hashes remain unchanged; compressed ZIP streams
are transferred without recompression. The source ZIP remains unchanged.

The copy starts at revision 1 with one `asset_created` history entry recording
`creation_kind: independent_copy` and the source AssetID and revision. Previous
history, annotations, collection membership, and dismissed suggestions are not
copied. New asset timestamps reflect the copy operation. Contract identifiers
such as FieldID and TypeID remain unchanged.

The current implementation refuses extensions, plugin field values, historical
files, references to deleted files, and unregistered ZIP entries. It also refuses
when a source instance ID remains embedded in other JSON data after remapping.
The error detail identifies the first remaining JSON reference. Newer minor
formats are read-only for this operation. Restore a trashed source before copying.
Ordinary ZIP copying preserves IDs and remains available.

Text shows the source ID and revision, new asset ID, revision and file count.

JSON contains `source: {asset_id, revision}`, the new `asset_id`, `revision: 1`,
`files` (new FileIDs and storage paths), and `error: null` on success. On refusal,
unavailable result fields are null and `error` contains the stable message ID.
`--verbose` adds the successful copy's verification report. Exit code 0 means
the copy was committed; 4 means refusal or failed verification; 2 means invalid
arguments. An index-update warning leaves the committed ZIP in place and marks
the index for rebuilding.

### Library trash

`trash` moves an asset from `assets/` to `trash/<asset-id>.zip`; `restore` moves it
back. These operations keep ZIP bytes, revision, and asset history unchanged.
They also work on damaged ZIPs. An occupied destination is a conflict: neither
file is replaced. An asset in trash must be restored before its contents can be
edited. `list` hides trash by default; `list --trash` includes it.

After a successful `trash` or `purge` the library removes the asset's directory
under `assets/` if empty. Writable opens also clean up old empty two-hex-digit
directories. Files, links, nonempty directories and asset lock files are retained.

`purge` permanently deletes files from trash. It requires `--yes`; omission
returns exit code 2 with `am.cli.purge_confirmation_required`. `--all` selects
regular, correctly named UUIDv4 ZIPs in trash. Other files, directories, and
symbolic links are left in place. There is no automatic cleanup.
An absent trash directory is an empty selection: `purge --all --yes` returns 0.

Each requested ID is processed separately. JSON contains `results`, with
`asset_id`, `status` (`done` or `failed`), and `error` (null on success). Exit code
0 means all selected operations completed; 4 means at least one failed. A failed
ID does not stop processing the remaining IDs. Index-update warnings leave the
file operation committed and set `rebuild_required`; run `rebuild` to repair the
index. The operations use the per-asset lock and recovery journal.

`info` includes `trash: {assets, bytes}` from the current index. `bytes` is an
exact decimal string, or null with a warning if the sum exceeds uint64. `trash`
is null when the index requires rebuilding or is unavailable. User data and
collection membership are retained by all three operations, including purge.

In the desktop application, open [Job Center](gui/jobs.md#answer-an-import-question) to review import questions or retry failed Assets.

### Import a ready asset

`add-ready` imports complete asset ZIPs into a library without changing their
bytes, ID, revision, history, or metadata. Only explicit file paths are accepted;
directories, recursive scans, and wildcard expansion are not supported. Sources
must be outside the destination library. Use `sync` for files already placed there.

The temporary copy receives full V1-V4 verification before publication. Every
registered stream must pass SHA-256 verification. A newer minor version can be
stored unchanged with a warning; unsupported major versions and damaged assets
are refused. Ordinary ZIPs and non-ZIP files are reported as `not_own`; use
`asset create` to create an asset from source material.

Sources are processed in order. A repeated manifest is skipped as `identical`,
with `zip_bytes_identical` showing whether the complete ZIP bytes also match.
Different revisions and different manifests at the same revision are conflicts;
a higher revision never replaces an asset automatically. A matching ID in trash
requires restore or purge first. An unreadable current asset also requires an
explicit trash/purge operation before it can be replaced.

To replace a readable conflict, pass its returned `current.manifest_sha256` to
`--replace` with exactly one source. The current manifest must still match that
hash. An explicitly selected older revision produces a warning. User data is
retained. Use `am library copy` to create an independent copy with new IDs.
In a mixed batch, each input retains its own warnings. The top-level error
identifies a failed input even when an earlier input produced a warning.

JSON contains `results` with `source`, `asset_id`, `classification`, `status`,
`incoming`, `current`, `zip_bytes_identical`, and `error`. Status is `imported`,
`identical`, `replaced`, `conflict`, or `failed`. Metadata includes revision,
manifest SHA-256, ZIP size as a decimal string, and minor version; an unreadable
current asset reports only ZIP size. Verification details appear with `--verbose`
and on verification failure. Exit code 0 means all sources were imported,
replaced, or identical; 4 means at least one conflict/failure; 2 means invalid
command arguments. Index warnings leave the ZIP registered and require a rebuild.

### Create

```text
am asset create "parts/arm.stl" "images/front.png" -o "model.zip" --title "Example model"
```

The output must not already exist, and its parent directory must exist. There is
no overwrite option. Inputs must be files; directory traversal and recursive
import are not supported. Basenames are mapped to safe container paths. Colliding
names, including case and Unicode normalization collisions, are rejected before
file content is read. All files belong to one input and have `origin_kind=user_added`.

Creation uses a staging library named `.am-create-<uuid>` beside the output. The
repository commits the ZIP there, then the application publishes it without
replacing an existing destination. The published ZIP is fully verified. A failed
post-publication verification removes that new output. Staging is cleaned up on
normal success and handled failures.

Writing is currently enabled only for a fixed local NTFS volume on Windows.
Removable NTFS, RAM disks, network volumes, other filesystems, and non-Windows
systems return a read-only-storage error. Reading, verification, and extraction
do not require a writable asset library.

If the process is terminated, `.am-create-*` may remain beside the output. Automatic
cleanup of interrupted staging directories is not provided. A ZIP already
published before termination may also remain; verify it before use.

Successful output includes the asset ID, revision, file count, and output path.

### Inspect

Inspect validates V1/V2 and displays the format version and support state, asset
identity and revision, timestamps, title, counts, and current-file records. It does
not read payload streams or perform V3. A newer minor format is read in compatibility
mode and returns exit code 3; V2 is reported as `not_applicable_newer_minor` and V3
as `not_performed`.

### Validate and verify

`validate` performs V1–V3 without reading payload streams. `verify` uses the same
container verification implementation as the asset repository and additionally
reports V4:

- `full` (default) reads every registered stream, checking size, CRC, and SHA-256.
  Unregistered opaque streams can only receive CRC/size verification, so the result
  is partial.
- `quick` checks the manifest and structure without reading payload streams.
- `selective` checks the requested current FileIDs. Supply at least one `--file`;
  repeat the option to select more files. Duplicate IDs count once. A missing
  FileID (including an attachment ID) has an empty path and status
  `unverifiable` in `v4`. This gives exit code 3 unless another check fails.

Before format recognition, a failed V1 check reports `format_support: "unknown"`.
Unverified streams and unverifiable semantic findings produce a partial result.
Warnings alone do not make a check fail. A validation-only command can pass even
when a payload is damaged; use full verification to check the bytes.

### Extract

The destination must be new or empty. Unknown FileIDs are rejected before writing.
Without `--file`, extraction includes all current files. The default `--names original`
restores source folders and names using the same safety and collision rules as
selective export. Use `--names stored` to reproduce the exact ZIP paths, including
`content/<InputID>/`. Each `extracted[].path` is the actual relative output path.
Historical files, extension attachments, and opaque ZIP entries are not extracted.
`--manifest` also writes the original `manifest.json` bytes. That root name
is reserved when this option is set.

V1–V3 run before extraction. Failed validation prevents any extraction. Each selected
stream is written to a temporary file beside its destination, then checked against
the manifest size and SHA-256 before publication without replacement. A failed file
is removed from the temporary area; successfully extracted files remain. The result
lists extracted and failed FileIDs. Partial semantic validation remains partial
even if every selected file is extracted successfully.

## Output and errors

Standard output contains results. Errors and warnings go to standard error.
`--verbose` includes technical details and cause chains; normal error text uses
the embedded English message catalog. V3 findings use this text form:

```text
<severity> <rule> <JSON Pointer>: <message>
```

`--json` produces exactly one JSON object on standard output. Every object has a
`command` member (`create`, `inspect`, `validate`, `verify`, or `extract`). Validation
and verification preserve the repository verification report fields, including
`v3_findings`, `v3_complete`, and `v3_deferred_rules`. Extraction includes its
pre-extraction `verification` report and `extracted`/`failed` lists.
If this check fails, both lists are empty and no destination directory is created.

An operation error has this shape:

```json
{"command":"create","error":{"code":"am.conflict","message_id":"am.app.output_exists","detail":""}}
```

Technical `detail` can contain absolute paths. Create and extract also report their
result path directly.

Outputs are published without replacing an existing file. If the file was
published but the filesystem did not confirm that its directory entry is durable,
the command still succeeds and reports the warning `am.storage.publish_not_durable`
(in `warnings` with `--json`). The output is complete. A repeated command with
the `fail` conflict policy reports the existing file. Check reports with failed levels are still verification
reports, rather than operation-error objects. Argument errors use CLI11 diagnostics
and exit code 2.

## Exit codes

All commands using `--json` write UTF-8 with LF line endings, including JSON
Lines and error objects. Plain text keeps the system line ending. Failure
to write or flush stdout gives exit code 4, even if the operation itself
succeeded. Check for published files before retrying.

| Code | Meaning |
|---|---|
| 0 | Success; all performed checks passed. |
| 1 | A check failed (including invalid or unsupported ZIP structure at V1), an extracted hash/size did not match, or post-create verification failed. |
| 2 | Usage error: unknown command, invalid arguments, or selective verification without FileIDs. |
| 3 | Partial check: no failed level, but incomplete stream verification, unverifiable semantics, or a newer minor format. |
| 4 | The operation could not be completed: missing or unreadable input, I/O or resource failure, lock, insufficient space, existing output, or invalid extraction destination. |

## Development commands

The existing diagnostics remain available in the `Development` help group:

```text
am version
am uuid [--v4] [count]
am probe <file>...
am volumes <dir>
am zip-path <root> <source-path>
am fix-name <text>
am exclude <entry-path> [file]
```

These retain their diagnostic output. `uuid` generates UUIDv7 by default and UUIDv4
with `--v4`. They are not asset-editing commands.

## Export assets and selected files

```text
am export <library> <asset-id>... --to <directory>
  [--files 3d|3d_preview|slicer|all]... [--file <file-id>]...
  [--name <name>] [--on-conflict fail|rename] [--verify quick|full]
  [--enqueue-only] [--json] [--verbose]
```

With no file selection, export copies one retained asset revision byte for byte,
preserving its AssetID. The output name uses the asset title, with portable filename
sanitization and an AssetID fallback. Unicode spelling is preserved. `--name` is
validated without repair and is available only for a single asset, as is `--file`.
The destination must already exist, be outside the library, and have no link as its
last component. Assets in the trash cannot be exported.

File presets produce ordinary ZIPs without an asset manifest. `3d` selects models;
`3d_preview` adds images and listed preview files; `slicer` selects slicer formats;
`all` selects every current file. Repeat `--files` to combine presets and `--file`
to add explicit current FileIDs. Historical files and user annotations are excluded.
Selection uses TypeID when present, otherwise the filename extension. OBJ dependencies
are not resolved automatically. Without a TypeID, categories use these extensions:

- `3d` models: stl, obj, mtl, 3mf, ply, amf, fbx, gltf, glb, dae, off, 3ds, step, stp, iges, igs, blend.
- Images: png, jpg, jpeg, webp, gif, bmp, tif, tiff.
- `slicer`: stl, 3mf, obj, lys, chitubox, ctb, gcode.

Each ordinary ZIP has a root folder named after the output without `.zip`.
The first included source path for each FileID supplies its name. Expanded nested
archives become folders, for example `kit.zip` becomes `kit/`. With no source
entry, the stored path loses its `content/<InputID>/` prefix and keeps `generated/`.
Unsafe components are repaired. Long paths may exceed 200 bytes, with each
component limited to 255 UTF-8 bytes and 255 UTF-16 units. Folders take priority.
Colliding names get numbered suffixes such as ` (2)` before the extension.
`renamed` lists all changed paths. Compressed streams are copied
without recompression and checked against their manifest hashes.

Existing destination files are never replaced. The default `fail` policy reports
`am.export.target_exists`; `rename` tries numbered names through ` (99)` (a hypothesis).
`--verify quick` is the default: full exports always validate the retained source
through V1–V4 and reread the temporary copy to check its whole-file hash and V1–V3.
`full` additionally rechecks the copied streams. Selective exports always check all
selected streams, regardless of this option.

Writable libraries enqueue `export.run` and one `export.asset` job per asset.
`--enqueue-only` defers execution to `am jobs run`. Read-only libraries export directly
and return `queued:false`; queuing is unavailable there. Checkpoints prevent a retry
after publication from creating another file. Batch failures do not stop other assets.
JSON results list each asset, revision, mode, target name, hash, size and outcome.
Exit codes are 0 for success or successful queuing, 2 for invalid arguments, and 4
when at least one asset was not exported.

## Back up and restore a library

```text
am library backup <library> --to <existing-directory> [--no-trash] [--verify-source] [--json] [--verbose]
am library verify-backup <backup-directory> [--level copied|structure|content|trial] [--work <empty-or-new-directory>] [--json] [--verbose]
am library restore-backup <backup-directory> --to <empty-or-new-library> [--allow-partial] [--skip-damaged] [--without-userdata] [--json] [--verbose]
```

A full backup contains the exact library configuration and asset ZIP bytes,
trash unless `--no-trash` is set, and a consistent `userdata.sqlite` snapshot
including committed WAL changes. It excludes indexes, jobs, state, locks, logs,
temporary files and caches. LibraryID, AssetIDs, revisions and placement survive
restoration; the index and state database are created afresh.

Backup holds the library write-owner lock for the entire operation. Other writers
receive `locked` with `open_read_only`; readers can inspect the library and see
`writer_active`. Normal Catalog recovery and session markers still apply.
Within that owner process, backup now pauses commits only while capturing native
read handles and the SQLite userdata snapshot. ZIPs are parsed and copied from
those retained handles after the pause. Later changes, trash moves or purges do
not change the captured generations. If the retained-source limit is exceeded,
backup keeps the pause for the whole operation and reports
`am.backup.epoch_unavailable` as information.
On filesystems where an open file cannot prove its identity after a rename
(WSL drvfs), backup detects this when it starts and also keeps the pause until
every asset is copied. Concurrent commits wait instead of failing the backup.
The report shows `epoch.mode` `owner_lock` and the warning
`am.backup.owner_lock_mode`.
The destination must be an existing local directory outside the source library
in both directions. UNC/remote destinations and a link as the final component
are rejected. Linux product write policy remains `storage_read_only`; checking
a backup is available without write access to the library.

In text mode, `restore-backup` warns on stderr about possible folders from
interrupted restores beside the destination. Check the paths and modification
dates. Before removing a folder yourself, make sure no other restore is running.
The command leaves those folders untouched. JSON output is unchanged.

Before copying, an empty private directory probes atomic publication on the
destination filesystem and is immediately removed. Restore probes its parent
directory before the content pass. An unsupported primitive returns exit 4,
`am.backup.target_unsupported`, with cause `am.storage.publish_unsupported` and
the native errno. There is no non-atomic directory fallback. WSL drvfs is not
supported as a backup or restore destination. Read-only `copied`, `structure`
and `content` checks remain available; `trial` also requires a supported restore
destination. The existing Linux library write-access refusal keeps priority.

Each backup publishes as `am-backup-<LibraryID>-<UTC timestamp>`, using suffixes
`-2` through `-99` on collisions. Published copies are never overwritten or
automatically deleted. Temporary directories left by a killed process are only
collected after 24 hours (hypothesis), with strict name and link checks. Protect
backup directories with filesystem access permissions: they contain user data.
Retention, encryption, incremental and network backups are not implemented.

Source streams are not fully decompressed by default. `--verify-source` checks
V1–V4 through the retained source. Damaged payloads are still copied exactly:
`source_check:failed` raises `am.backup.source_damaged` and exit code 3 while
`completeness` remains `complete` if every byte was copied. `source_check:partial`
(a newer minor format or unverifiable streams) is informational and returns 0.
Unreadable assets are listed in `failed[]`, omitted from the copy and make it
`partial` (exit 3). Configuration or userdata failures abort publication (exit 4).

Verification levels accumulate: `copied` checks the manifest, files and sizes;
`structure` adds ZIP V1, embedded identity/revision, SQLite integrity/schema and
configuration identity; `content` (default) adds all file SHA-256 hashes.
`trial` requires `--work`, restores the available data there, performs a full
library verification and removes the trial library. Known original stream
damage is reported separately from a damaged backup. Unlisted files cause a
warning and are not restored; unlisted SQLite WAL/journal files are not read.
Exit codes: 0 passed, 1 failed check, 3 intact available portion or known original
damage, 4 operation could not be completed. `--json` retains errors and actions.

Restoration first checks `content`; a partial backup requires `--allow-partial`.
It builds a private library and publishes it in one step. A nonempty destination
is refused without modification. Before creating the temporary library, all asset
ZIPs are checked at V1–V3. Structural damage refuses restoration with a list of
assets; `--skip-damaged` explicitly restores the others and returns exit code 3.
Known payload-only damage is preserved byte for byte with a warning.

If a backup file is lost or changed, verification continues through the remaining
files. Exit 1 and `verified: false` indicate a failed check. Review
`damaged_assets`, `config_damaged` and `userdata_damaged` in the JSON report.
The first problem is recorded in `message_id` and `detail`. Trial stops before
building a library when the copy fails these checks.

```
am library verify-backup D:/Copies/Shelf --level content --json
am library restore-backup D:/Copies/Shelf --to D:/Recovered --skip-damaged --json
```

The second command accepts the listed ZIP losses. Review `skipped_damaged`
for Asset IDs and reasons. A file may be absent (`missing`), differ in size
(`size_mismatch`), fail either digest (`hash_mismatch`), or fail to open or
read (`unreadable`). A structural failure already present in the original
is `source_damaged`. If damage to the copy leaves no usable ZIP, restore
stops. A ZIP that changes during writing aborts publication.

A new library needs a valid backup manifest and library settings. If the user
database is damaged, add `--without-userdata` only if you accept losing
**all** collections, saved searches and other user data. This separate consent
creates an empty database and returns 3. With a healthy database the option
returns 2 and creates nothing. Healthy user data keeps collection memberships
for skipped Assets so that you can restore those IDs later from another copy.

### Backup jobs and schedules

`library backup <library> --to <dest-dir> --enqueue-only` records a
`library.backup` job and returns its ID with `queued: true`; copying starts with
`am jobs run <library>`. Epoch, userdata, copy, verify and publish progress is
reported, including copied bytes and the asset count. Other jobs in that owner
process can commit after the epoch pause, subject to resource limits. Another
process still cannot acquire the write owner.

Cancellation removes the private stage. Pausing or stopping `jobs run` also
removes it; resuming captures a **new epoch and starts copying again**. Retained
handles cannot survive stopping the process. A durable publication intent and
confirmed checkpoint identify an already published backup: a retry checks it
and completes without publishing a second copy. A killed job's own stage is
cleaned immediately on retry; unrelated orphans retain the age rule above.

```
am library backup-schedule set <library> --to <dest-dir> --every 24h
am library backup-schedule show <library> --json
am library backup-schedule clear <library>
am jobs run <library>
```

One schedule per library is stored in `state.sqlite` (introduced in schema 2, currently schema 3). Intervals are
whole hours (`Nh`) or days (`Nd`), at least one hour. `set` also accepts
`--no-trash` and `--verify-source`. `show` reports the last launch, success and
failure. Its existing `runs_only_with_jobs_run` field describes command-line
execution. The [desktop window](gui/backup.md#schedule) also checks when a
writable library opens and once a minute while it remains open.
Read-only opening does not migrate old state: `show` returns
`am.backup.schedule_unavailable` until a writer opening performs migration.
A restored library has fresh state and no backup schedule.

`jobs run` checks at startup and after each completed job. Missed intervals cause
one catch-up job; an unfinished scheduled job prevents another. An unavailable
destination is a failed job visible in `show`; another attempt waits until the
next interval. `clear` prevents future scheduling; already queued jobs remain
under normal jobs controls. Published backups are never removed.
Manually retrying a scheduled job updates its attempt time; a successful retry
clears its previous error. Repeated checks preserve the recorded completion time.

No background service or OS task is installed. For regular checks, configure
Windows Task Scheduler to run `am.exe` with arguments `jobs run "<library>"`,
or cron to invoke `/path/to/am jobs run /path/to/library`, under an account with
library/destination access. Current Linux write policy still applies; a cron
entry does not enable writes on an unsupported filesystem. Retention remains
outside this feature.

### Restore selected assets or user data

```text
am library restore-assets <backup-dir> --into <library> (<asset-id>... | --all)
    [--on-conflict skip|replace|copy] [--yes] [--with-userdata]
    [--allow-other-library] [--dry-run] [--json] [--verbose]
am library restore-userdata <backup-dir> --into <library> [--table <name>]...
    [--on-conflict keep|backup] [--yes] [--allow-other-library]
    [--dry-run] [--json] [--verbose]
```

Both commands validate the backup manifest and take the target library's
write-owner lock. Only requested ZIPs are checked at content level. Use
`--all` for all ZIPs. Neither command needs the backup library settings.
Without `--with-userdata`, restore-assets does not open the database. A
missing or incorrectly sized database produces a warning. Run verify-backup
to check for damage that leaves the size unchanged. A damaged database
blocks `--with-userdata` and restore-userdata. The latter reads no ZIPs. A backup from another LibraryID requires
`--allow-other-library`. `--dry-run` prints the complete plan without applying it.
Both commands open the target for writing. Even with `--dry-run`, opening a
first-beta library saves a restore point and upgrades its user database to v2.
Keep an older backup if you need to search or edit the library with the first beta.
Every conflict needs a policy before any data is restored. An unresolved conflict
returns 4; a missing confirmation returns 2. A feasible dry run returns 0 and
reports whether applying the plan would be partial.

Assets are `absent`, `identical` or `conflict`, comparing both the ZIP and manifest
hashes. The plan shows both revisions, manifest hashes, sizes and locations;
`target_newer` identifies a rollback. Absent assets retain their original ID,
revision and backup location. Identical assets are unchanged. On conflict,
`skip` keeps the target; `replace --yes` replaces it after rechecking the expected
revision and manifest hash; `copy` creates an independent asset with a new ID and
revision 1. Replacement retains the target's current assets/trash location.
**Create a fresh `library backup` before replacing a readable asset: its previous ZIP is not kept.**

An asset batch commits one ZIP at a time. If interrupted, completed assets remain
and are reported in the operation log. Run the same command again to finish;
already restored ZIPs become `identical` for absent/replace actions. Every explicit
repeat of `copy` creates another independent copy. The plan lists indexed
`existing_copies` and reports `am.backup.copy_exists` without changing the exit
code. After interrupting a batch using `copy`, check `existing_copies` with
`--dry-run` and repeat only for the remaining AssetIDs.

A target ZIP whose directory or manifest cannot be read is a conflict marked
`current_unreadable`. Its revision and manifest hash are null; its size and whole
file SHA-256 are shown when available. If its bytes are readable, `replace --yes`
checks the whole-file evidence and preserves the old bytes in
`.am/damaged/<AssetID>.<OpID>.zip` before replacement. The plan reports the expected
`preserve` method (`hardlink`, with verified `copy` fallback); the result reports
the actual method, `replaced_unreadable: true` and the relative `preserved` path.
The restored ZIP and revision are exactly those in the backup; its history is
unchanged. If OS byte reads fail, replacement refuses with
`am.backup.current_unreadable` (exit 4); choose `skip` or `copy` instead.
Damaged payload with a readable manifest still uses normal replacement.

`library verify` and diagnostic export report the count and total bytes of
preserved damaged files as `am.library.damaged_preserved` information.
`library verify --json` adds the optional field `damaged_preserved: {count, bytes}`;
`bytes` is an exact decimal string. The field is absent when the count is zero.
Text output adds one English line with the count and byte size; the exit code
does not change.
Preserved files are not indexed or backed up. Inspect them before deleting them manually from
`.am/damaged/`; the application never purges them automatically, except for a
rollback duplicate while the same damaged bytes remain at the original target.

Structurally damaged backup assets and selected
entries from the backup's `failed[]` list are skipped with exit code 3. Unrelated
assets are never changed.

User data is merged without deleting rows found only in the target. `--table`
selects tables; missing parent collections and tags are added automatically and
shown in the plan. Backups with v1 or v2 user data are supported. A verified
working copy of v1 is upgraded before merging. The original backup stays intact.
Use `--table attention_marks` to merge personal marks and notes. Marks stay
with the same Asset ID in the same library. A new copy or another library
skips them with reason `copy_identity` or `other_library`.
Primary keys classify rows as
absent, identical or conflicting. `keep` retains a conflicting target row;
`backup --yes` updates its non-key columns. Updates preserve target-only child
rows. A secondary unique-key collision is reported as `key_collision` and skipped
(exit 3). The entire merge is one SQLite transaction; a write failure or failed
foreign-key check rolls it back.

`restore-assets --with-userdata` merges collection items, analyzer decisions and
relations belonging to actually restored or identical assets. Both relation
endpoints must exist in the target. For independent copies, collection items use
the new AssetID; relations and analyzer decisions are not transferred. The plan
lists analyzer decisions as `not_transferred` / `copy_identity`; the informational
`am.backup.decisions_not_transferred` diagnostic includes their count and does not
change a successful exit code.

`restore-assets` plans from the library index when it is usable: an indexed asset
whose health is OK or warning and whose path, ZIP size and modification time
still match the file is not reopened during planning. Otherwise the asset's ZIP
is read. When the index needs a rebuild, the command walks the library once and
reports `am.backup.index_unavailable_walk`. Every replacement still rechecks the
current file under the commit lock; an index that disagrees with the disk is
refused with `am.repo.import_current_changed`. User data merges stream rows
from both databases and do not hold a copy of the target in memory.

Text output prints a table per section (assets: AssetID, class, action, result;
user data: table, key, class, action, result), totals by class, and whether the
plan was applied or was a dry run. Only the first 50 rows of each table are
shown, followed by a line with the shown and total row counts; `--verbose` prints
every row. `--json` always contains the complete plan.

Exit codes: 0 completed, 2 invalid arguments or missing confirmation, 3 partial
completion, 4 refused before restoration. `--json` includes the plan, per-asset
and per-table outcomes, and available conflict actions.

## Analyze sources

```sh
am analyze ./incoming --level inventory --out ./inventory-report
am analyze ./incoming --level structure --profile telegram --out ./structure-report --json
am analyze ./incoming --level deep --profile telegram --out ./deep-report --redact
am analyze ./incoming --level deep --out ./rechecked-report --reuse ./previous-report/report.json
```

Analysis needs no library and creates no assets. Sources are read only. Choose a
new or empty output directory outside every input. A successful run publishes
`report.json` (`am-analysis`, version 1) and `report.md`; temporary archive data
stays under `<out>/.am-analyze-tmp/<run-id>/` and is removed after completion,
errors or cancellation. A later run cleans abandoned temporary data while an
output lock prevents cleanup of an active run. Existing reports are never
replaced. No network requests are made, including URLs found in `.url` files.

| Level | Work performed |
|---|---|
| `inventory` | Filesystem metadata and naming hypotheses; file contents are not opened. Exclusion matches by name remain unconfirmed. |
| `structure` | Signatures, ZIP directories, archive-host listings and check-set samples, nested containers within limits, volume confirmation, 3MF and ready-asset recognition. A listing does not verify full extraction. |
| `deep` | Structure plus SHA-256 of source files, volumes and supported archive records, and extraction CRC/size checks. Geometry, image and document content has `unsupported` / `no_handler` even when its bytes were hashed. |

The same import profile controls volume naming, exclusions, nested depth and
limits. Analysis expands nested containers regardless of the import profile's
`nested.action`. The built-in `default` profile disables `copy_suffix`;
`telegram` enables it. Neither analysis nor its report overrides that setting.
Names alone never confirm an archive or a volume set. `volume_hint_rejected`
and `volume_copy_unmerged` are informational observations requiring no decision.
Candidate boundaries are proposals generated by the import boundary logic.

Each object identifies its handler, handler version, recognition basis, status
and relevant reason or limit. Links and cloud placeholders are skipped without
opening their contents; certain exclusions run before nested expansion. Unsafe
entry paths are reported with their original name bytes and never materialized.
A reached limit gives `incomplete`, never a successful object status. Local
container limits allow other containers to continue; exhausted total output
budget gives `skipped` / `budget_exhausted` for remaining containers. Reports
record completeness, counters, full problem references and at most 20 Markdown
examples per category, together with observed process peak memory and temporary
space. These measurements do not establish performance thresholds.

`--redact` removes absolute roots, addresses with a scheme such as `https://` or `file://`,
and the current user name, computer name and home directory from both reports. File names within the roots remain the subject
of analysis; the same values embedded in them are scrubbed.
Original name bytes (`name_raw_b64`) are omitted. Review the report before sharing it:
other personal details in file names, including addresses without a scheme, are not recognized.
The JSON header records `redacted: true`. Redacted reports cannot be reused.

`--reuse` accepts a schema-valid report at the same or a lower level. Content is
reused only when root, relative/raw path identity, size, nanosecond modification
time, profile SHA and all applicable handler versions still match. A container
and its descendants are reused together; changed volume membership invalidates
the affected set. Upgrading the requested level reads the additional content.
Reused hashes are explicitly `sha256_source: "reused_stat"`: size and time do
not prove content identity, and no candidate or identity claim uses these hashes
as fresh evidence. `reused` and `reanalyzed` count report objects, including
filesystem directories refreshed during traversal.

Exit codes: 0 analysis completed (possibly incomplete), 2 invalid usage/profile,
invalid reuse or invalid output location, 3 cancellation, 4 inaccessible input or
output. Progress goes to stderr; `--json` prints one final summary/error to stdout.
Ctrl+C removes temporary data and leaves no published report.

## Process logs

By default each invocation writes a local, rotating JSONL log at level `info`.
At startup the oldest inactive logs are removed in batches when the size or file count limit is reached. A large backlog may take several runs to clear.
Use `am --no-log COMMAND` to disable logging for one run, or
`am --log-dir DIR COMMAND` to choose a folder. The command line overrides
`AM_LOG_DIR`. Use `--log-level debug` or `AM_LOG_LEVEL=debug` for more detail.
If the folder is unavailable the command continues. Use `--verbose` on commands
that support it to see the warning.

Windows uses `%LOCALAPPDATA%\AM\logs`. Linux uses `$XDG_STATE_HOME/am/logs`
or `~/.local/state/am/logs`. With `portable.flag` beside the executable, the
default is `data/logs` beside it. For diagnostic export, specify the source
after the output filename. A dry run creates no process log.

## Diagnostic export

`am diag export out.zip [--log-dir DIR] [--library LIB] [--since TIME]` writes a
redacted diagnostic ZIP. Sources must be local. Symbolic links and directory
junctions are rejected with `am.diag.local_only`. A local volume mounted into a
folder is accepted. A log file removed by rotation or quota cleanup after it was
listed is skipped and reported under `unavailable` with reason `disappeared`;
the export continues. This reason appears in the command result only.
The archive's diagnostics.json lists only cloud placeholders in version 1.


## Import matching and plan v6

With `--library`, scan calls the shared matching service through indexed candidate
keys. Each `candidates[].matches[]` contains one `asset_id` and `evidence[]`:
`method` describes how the match was found, `kind` describes its meaning, and
`exact` distinguishes hashes and exact Jaccard from heuristic name/CRC hints.
File/input evidence preserves full `node` and `object_id` references. Any match
requires review unless every original input qualifies for `--skip-identical`.
There is no automatic merge, replacement or overwrite.

`set_equal`, `set_near` and `set_overlap` require SHA-256 for every useful,
nonempty final file. Repeated hashes count once; expanded archive packaging is
excluded. Scan does not hash archive entries or calculate image features, so
incomplete sets do not produce set evidence. LSH candidate selection is
probabilistic; the reported Jaccard score is exact for the selected sets.

Archives also receive heuristic `crc32_size` evidence, always enabled in import.
Its score is the fraction of distinct available nonempty `(CRC32,size)` pairs
found in one asset's included file entries. Excluded entries and expanded nested
packaging do not contribute. Fanout-suppressed pairs remain in the denominator.
Default hypotheses: score >= 0.9 gives `set_near_weak`; score >= 0.3 gives
`set_overlap_weak`. CRC evidence is never exact and never enables automatic skip.

The configurable hypotheses are `--min-jaccard` (0.3), `--near-jaccard` (0.9),
`--max-file-fanout` (50), `--min-crc-overlap` (0.3) and `--near-crc-overlap` (0.9).
Jaccard follows the shared service range 0.3 <= min <= near <= 1. CRC requires
0 < min <= near <= 1; fanout is a positive owner count. Invalid combinations
report `am.match.options_invalid` and exit 2. They are observations and tuning
parameters, not measured performance or quality limits.

The applied values and per-method suppressed-key counts are saved in
`scan.matching` and the CLI summary. Counts are summed per candidate; the same
key in two candidates is counted twice. `summary.matches` counts all evidence;
`summary.matched_candidates` counts candidates with evidence. Ready assets use
`same_revision_same_content`, `same_revision_different_content`, `newer` or
`older`, comparing raw manifest hashes for equal revisions.

## ZIP name encoding in import plans

`import scan` writes plan version 6, retaining ZIP encoding decisions from v5. ZIP names with the UTF-8 flag or a valid
Unicode Path extra field retain their exact encoding. Other non-ASCII names
are decoded together, once per ZIP; a nested ZIP has its own decision.
Ambiguous legacy names defer the candidate with `name_encoding_ambiguous`.

To answer, edit that archive's `name_encoding` object in the plan:

```json
{"chosen": "cp437", "basis": "user"}
```

Change these two fields in the existing object and keep its other fields.
Supported choices are `utf-8`, `cp866`, `cp1251`, `cp437`, `cp850`, `gbk`
(Microsoft CP936), `cp932` and `cp949`. Alternatives include decoded samples;
you may select any supported encoding that strictly decodes every legacy name.
Leave record paths unchanged: run decodes their original bytes again.
A selected encoding resolves an encoding-only ask; other decisions still need
an answer. Invalid choices report `am.import.plan_invalid` with a JSON pointer.
An unresolved ask returns exit code 3 and creates no asset for that candidate.
Plans v1–v4 keep their historical per-name decoding; rescan to use the current plan version.
`project_3mf_by_name` reports recognition by the model part name fallback and
does not change the candidate decision.


## Find matches inside a library

```text
am dedup run <library> --mode fast [--json] [--out <new-file.jsonl>]
  [--min-jaccard 0.3] [--near-jaccard 0.9]
  [--max-file-fanout 50] [--include-weak]
  [--group-by set_equal,set_near,same_input] [--page-size 100]
```

The command opens the library read-only and works while a writer is open. It never
rebuilds an incompatible index: `am.match.index_rebuild_required` (exit 4) asks you
to run `am library rebuild <library>`. Trash and missing, corrupt or unsupported
assets are excluded. `--mode deep` also compares cached image features. Image
similarity is always heuristic and does not prove that two models are duplicates.

JSON output consists of one pair per asset pair, then groups and one summary,
one JSON object per line. Pairs collect all evidence; file identity and input
identity are exact, while name/size and optional CRC/size evidence are heuristic.
Set overlap reports the exact Jaccard coefficient for candidates selected by LSH.
The thresholds and fanout value are hypotheses and are included in the summary;
thresholds must satisfy `0.3 <= min-jaccard <= near-jaccard <= 1`.

Groups contain connected assets and references to their actual matching edges.
Membership does not assert that every member matches every other member.
`--group-by` accepts kinds such as `same_input`; the old import method name
`sha256_input` is not an alias. Common pair-method keys above the fanout threshold
are suppressed, but remain part of set comparisons. Summary counters report this.

Without `--json`, output is shown in text batches. `--page-size` controls the batch
size; output continues without an interactive prompt and never truncates results.
Progress goes to stderr. `--out` streams JSONL to a new file outside the library;
it does not replace an existing file. Ctrl+C returns exit 3 and removes unfinished
output. A directory durability warning after successful publication does not turn
success into failure. No user verdicts or asset files are changed.

### Pair verdicts and saved reviews

```text
am relations set <library> --kind duplicate|related|not_duplicate|deferred
  (--pair <A> <B> ... | --from <match.jsonl> [--filter method=<m>[,<m>]] [--filter kind=<k>[,<k>]])
  [--note <text>] [--yes] [--json]
am relations clear <library> --pair <A> <B> ... [--yes] [--json]
am relations list <library> [--asset <A>] [--kind <kind>]
  [--state current|stale|orphan|superseded] [--json]
am relations export <library> --out <file.json> [--asset <A> ...] [--json]
am relations import <library> <file.json> [--replace-conflicts] [--json]
am dedup run <library> [matching options] [--hide-decided] [--json]
am dedup review save <library> --name <name> [matching options] [--cursor <A> <B>] [--json]
am dedup review list <library> [--json]
am dedup review resume <library> (--name <name> | --id <review-id>) [--page-size <N>] [--json]
am dedup review delete <library> (--name <name> | --id <review-id>) [--json]
```

Repeat `--pair A B` for multiple pairs. IDs are canonicalized into ascending order.
A decision replaces the four supported kinds for that asset pair in one userdata
transaction. File-level and future relation kinds are preserved. These commands
never change or delete an asset. More than 20 distinct pairs require `--yes`
(hypothesis safety threshold); refusal returns 2 and reports the pair count.
`--from` accepts matching JSON Lines and combines filters with AND between keys
and OR between values. Each filter tests the pair's evidence. If either revision
in any selected row differs from the library, the entire batch fails with
`am.relations.report_stale` (exit 2). This includes repeated pairs with
conflicting revisions. A v1 report has no manifest hashes. Run dedup again
after replacing an asset at the same revision before using `--from`.

`list --json` streams one JSON object per relation: `rel_id`, `a`, `b`, `kind`,
`note`, `evidence`, timestamps, `state` and `current_revisions` (`a`/`b`, null when
missing). A changed revision produces `stale`; a missing or trashed endpoint
produces `orphan`. If restoration retained several kinds for one pair, the latest
`updated_at`, then greatest `rel_id`, selects the effective decision; other rows
are `superseded`. `--hide-decided` hides only current `duplicate` and
`not_duplicate` decisions. Stale decisions remain visible with their verdict.
Groups use the remaining matching edges.

Each local `set` also records both current manifest SHA-256 values privately.
Changing either manifest makes the decision stale even at the same revision.
Reconfirm with `set` to refresh both values. Backups preserve this check.
The v1 exchange file omits these hashes. Imported decisions and older decisions
without hashes use revision checks alone until reconfirmed.

Relation export streams `am-relations` v1 to a new file, without replacing an
existing file. It exports effective decisions, including stale and orphan rows,
with saved revisions and evidence, without paths, filenames, computed states or
relation IDs. Import creates fresh UUIDv7 IDs, retains saved revisions and dates,
and skips missing endpoints or supported future kinds with a report. Repeated
pairs, self-pairs, unknown kinds and invalid schema return 2 before any write.
Different kind, revision, note or evidence is a conflict: `--replace-conflicts`
is required, and `differs` names the fields. Equal decisions are `unchanged`.
Import streams per-pair reports after committing, followed by a command summary.
Both import and `--from` accept exact integer counters through 18446744073709551615,
including decimal and exponent notation. Fractional or out-of-range counters
produce `am.relations.file_invalid`.

A review saves matching mode, thresholds and the last processed pair key. `resume`
accepts no matching parameter overrides; it streams pairs strictly after the key,
then groups built from all matching edges and a v1 summary counting emitted pairs.
If the index changed, the command warns on stderr and succeeds. `review list --json`
streams `review_id`, `name`, `params`, `cursor` (`{a,b}` or null), `created_at`,
`updated_at` and `index_changed`. Saving an existing unique name updates it while
retaining its ID and creation date. Restored duplicate names require `--id` for
resume/delete; save refuses an ambiguous name and reports the IDs.

Rebuild preserves userdata. Asset export and independent copies carry no verdicts;
library backup and userdata restoration carry verdicts and saved reviews. A log
failure after committing a decision is a warning; it does not roll back userdata.
On Linux production writes retain the existing `read_only_default` restriction.

## Look up external inputs without importing

```text
am lookup <library> <path>... [--mode fast|deep] [--profile default|telegram|FILE]
  [--work DIR] [--min-jaccard 0.3] [--near-jaccard 0.9]
  [--max-file-fanout 50] [--include-weak]
  [--max-object-hash-bytes 4294967296] [--json]
```

Lookup reads the existing index without taking the library writer lock and works
while another process owns library writes. It creates no asset, verdict or review.
Inputs must not overlap the library. Temporary nested containers use a private
`am-lookup-<uuid>` directory under `--work` or the system temporary directory;
the workspace must be outside the inputs and library. It is cleaned after success,
error and cancellation. The index must already be compatible; otherwise lookup
returns `am.match.index_rebuild_required` (exit 4) without repairing it.

Each directory is one queried set, regardless of the profile's import boundaries.
Separate files are separate objects. Present all parts of a volume set, or present
their directory; lookup does not discover unlisted sibling volumes. Missing parts
make the result incomplete. Profiles share volume, exclusion, depth and resource
rules with import and analysis. Certain exclusions are listed and omitted;
probable exclusions remain eligible and have `probable_exclusion: true`.

Fast mode hashes presented files and volumes, reads archive directories and name,
size and CRC facts, and does not expand nested containers or create temporary files.
The object hash is skipped for each physical file above `--max-object-hash-bytes`;
`hash_skipped: "size"` and an incomplete result explain the missing exact check.
The default 4 GiB threshold is a hypothesis. Deep mode streams and verifies archive
entries to SHA-256, then compares useful sets by exact Jaccard. Expanded packaging
is not counted twice; verified 3MF packages remain one useful file. Asset ZIP sets
contain only nonempty imported/user-added manifest files. An incomplete set never
produces `set_equal` or `set_overlap`. Verified individual files may still match.

For asset ZIPs, both modes report `asset_file_missing` for a missing useful file
and `asset_file_size_mismatch` for a size that differs from the manifest.
Deep mode also reports `asset_file_hash_mismatch` if the streamed SHA-256 differs.
Each of these reasons makes the set incomplete. Image decoding problems such as
`image_limit_exceeded` make the visual check incomplete while preserving verified
SHA-based set matches. A walk limit (`max_entries`) affects only truncated or
unvisited roots. Volume-like filenames alone leave separate files independent.
An attempted but incomplete volume set retains its archive diagnostic.

`name_size` is always heuristic. ZIP legacy names with an unresolved archive
encoding are omitted from this method; CRC and strong hashes still work.
`--include-weak` enables heuristic CRC/size evidence in either mode. Its score is
the fraction of distinct presented `(CRC,size)` keys found in the asset's included
input records, not Jaccard. `--min-jaccard` filters set evidence only. Thresholds
and fanout are the same configurable hypotheses as matching:
`0.3 <= min-jaccard <= near-jaccard <= 1`, positive fanout.

Results distinguish `found_exact`, `found_heuristic_only` and `not_found`.
Heuristic-only text says “Possible match, requires verification”. A not-found
result with incomplete parsing explicitly reports its missing checks. For an
asset ZIP, `same_asset_id` compares revisions and the SHA-256 of the manifest,
not a stored hash of the whole asset container. Pair verdicts do not apply to an
external object. Deep lookup also compares supported images visually; fast lookup
keeps its byte, name and archive-directory checks.

`--json` streams `lookup-result.v1` JSON Lines. For each object, records are
`object`, its `match` records sorted by AssetID, and `object_summary`; one overall
`summary` follows. `object.entries` maps local `oN/eM` IDs to external file facts,
including excluded entries. File evidence refers to those IDs and library FileIDs.
IDs are local to a run. Invalid native path bytes use the manifest `rawName`
Base64 representation. Output contains no library filesystem paths.
Exit codes are 0 for a completed lookup (including no matches or incomplete
parsing), 2 for invalid arguments, 3 for cancellation and 4 for operational failure.

## Image features and visual matching

```sh
am features build <library> [--asset A ... | --all] [--retry-failed]
am features status <library> [--json]
am dedup run <library> --mode deep --max-hamming-identical 6 --max-hamming-similar 14 --json
am lookup <library> ./preview.jpg --mode deep --json
```

After `add-ready`, image features and thumbnails use the UTF-8 paths recorded in
the asset manifest even when the ZIP entries omit the UTF-8 flag. This applies
only to ready assets. Input archive name decoding is unchanged.

`features build` runs a cancellable job and reports progress. It processes current
assets outside the trash whose health is `ok` or `warn`, including generated
previews. With no selector it processes all such assets. `--asset` restricts them;
`--all` cannot be combined with `--asset`. Each FileID is counted once, including
files referenced by more than one preview. Cache hits do not decode again, and
resuming a paused job reuses committed cache batches.

JPEG, PNG, BMP, TGA, WebP and the first GIF frame are decoded. Recognized TIFF/PSD
images are reported as unsupported. Damaged images are reported as corrupt.
The decode limits are configurable hypotheses:
`--max-image-bytes 67108864` and `--max-image-pixels 100000000`, on `features build`
and deep `lookup`. Dimensions are checked before allocating decoded pixels.
Failed feature results are cached too; `--retry-failed` retries only unsupported,
corrupt and limit-exceeded results. Successful hashes remain cached.

The derived cache `.am/cache/features.sqlite` is keyed by content SHA-256,
algorithm and algorithm version. It survives index rebuilds, is excluded from
backups and may be deleted; `features build` restores it. Rebuild/sync only copy
existing features and never decode images. `features status` counts current image
FileIDs with both version-1 hashes, without hashes and unsupported images (a subset
of those without hashes). Status may inspect bounded headers without decoding.

Matching uses pHash Hamming distance. dHash is computed and cached for later use.
`0 <= identical <= similar <= 64`; defaults 6 and 14 are hypotheses. Each asset
pair gets one `image_phash` evidence with its minimum distance, full image-pair
count and at most 20 deterministic example pairs. Visual evidence has
`exact=false`, no combined score, and `image_identical` or `image_similar` kind.
It is not suppressed by `--max-file-fanout`. Large identical preview sets can
therefore produce many asset pairs.

Deep lookup checks images in files, directories and expanded archives through the
common stream, without temporary image files. A byte-identical useful file can
still give `sha256_file` and `found_exact`; visual evidence alone gives
`found_heuristic_only` and requires verification. Missing library image features
are reported in `completeness.images_without_features` and make an image search
incomplete. JSONL uses the existing reserved fields of `match-result.v1` and
`lookup-result.v1`.

Without image support, `features build`, deep dedup and a visual deep lookup input
return `am.features.unsupported_build` (exit 4). Fast matching and deep lookup of
non-image inputs remain available in container builds. The dependency-free minimal
build has no CLI. Separate `win-cli-noimages` / `linux-cli-noimages` presets test
the container CLI with image support disabled.

The first version decodes in the application process and ignores JPEG EXIF
orientation. Rotated previews can therefore be reported as dissimilar.

## Personal attention marks

```text
am attention set LIBRARY ID... [--note TEXT] [--json]
am attention clear LIBRARY ID... [--json]
am attention list LIBRARY [ID...] [--json]
```

Pass one or more distinct Asset IDs to mark or clear them together. An unknown
or repeated ID cancels the whole change. With `set`, omit `--note` to keep
existing notes. Pass `--note ""` to remove the note while keeping the mark.
A note takes one line of up to 32,767 UTF-16 code units. Repeating an unchanged
request preserves both dates. Clearing a mark deletes its note.

The list includes marked Assets in Trash and omits permanently deleted Assets.
With `--json`, each command prints one object containing `command` and
`library_id` on success. Writes include `changed`, the number of changed rows.
The list returns `items` sorted by `asset_id`, each with `asset_id`, `note`
(text or null), `created_at` and `updated_at`. ZIP files and revisions stay
unchanged. Independent copies and exports omit personal marks.

## Search the catalog

```text
am find LIBRARY [EXPRESSION] [--also LIBRARY]... [OPTIONS]
am find --all-libraries [EXPRESSION] [--config-dir DIR] [OPTIONS]
OPTIONS: [--query-json FILE|-] [--sort KEY[:asc|desc]]
        [--limit N] [--after CURSOR] [--count] [--facets tag,format,...]
        [--print-query] [--json]
```

Pass the expression as one shell argument. With no expression, the command lists active assets. It uses the read-only index and user data. A query works while another process owns the library for writing. Use `--query-json -` to read a UTF-8 structure from stdin. Supply either an expression or a structure. `--print-query` validates and prints the canonical structure and its expression without opening the library path.

```sh
am find ./library 'blue dragon'
am find ./library 'tag:blue' --also ./archive --also ./prints --json
am find --all-libraries 'blue dragon' --config-dir ./settings --count --json
am find ./library '(tag:blue OR tag:red) -format:obj size:>=1.5MiB'
am find ./library 'name:"original archive.zip"' --sort title:asc --limit 20 --json
am find ./library 'tag:blue' --count --facets tag,format --json
am find ./library 'review:pending OR attention:marked' --facets review,attention --count --json
am find ./library 'health:warn review:pending' --count --facets health,review --json
am find ./library --query-json saved.json --sort modified:desc --json
```

For example, `am find "My library" chair` searches the library in the folder
named `My library`. If no library is available, check the paths and connected drives.

**Multiple libraries.** Repeat `--also` to select additional folders. Alternatively, `--all-libraries` reads the current library and the `[[connected]]` entries from `libraries.toml` in the same settings directory as the GUI. Its single optional positional argument is the expression. Use `--config-dir` to select a different settings directory. Each saved ID must match the library at its path. Two copies of the same ID cannot be searched together.

The command opens libraries in parallel for reading. It never rebuilds an index. A partial search returns exit code **3** with the available results. Check the header for skipped libraries before using a count. If none are available, the command returns an error (exit code **4**). In text mode, library paths and states go to standard error and a library ID column identifies each row.

**Words and phrases.** Adjacent words are required together. Use double quotes for a phrase, uppercase `OR` for alternatives, a leading minus to exclude a condition, and parentheses to group conditions. Uppercase `AND` and `NOT` can replace the space and the minus: `zebra AND NOT leg` equals `zebra -leg`. Lowercase `and`, `or` and `not` are ordinary words. Quote an uppercase word to search for it: `"NOT"`. A word searches title, description, author, tag and source tokens with Unicode61 prefix matching. For a phrase the final token is a prefix. Words and phrases also match whole category segments case-insensitively. From three Unicode code points onward, the same input matches substrings of file names, original archive names and input entry names. Shorter terms skip the name index. Unicode61 folds diacritics and the trigram name index retains them. Both FTS indexes ignore case.

| Filter | Meaning and examples |
|---|---|
| `tag:`, `format:`, `health:` | Confirmed tag (case and extra whitespace are ignored), case-insensitive file TypeID, or `ok`, `warn`, `corrupt`, `unsupported`, `missing`. |
| `attention:marked` | A personal mark exists. Use `-attention:marked` for unmarked assets. Text searches ignore notes. Read-only v1 user databases have no marks. |
| `review:pending` | At least one suggestion for an asset, group or file remains open on its current basis (`suggestion_count > 0`). Use `-review:pending` to exclude such assets. |
| `category:` (`cat:`) | Category subtree. Separate segments with `/`, escape a literal slash as `\/`. |
| `source:` (`src:`), `name:` | Source metadata name, or substring in any indexed file/archive/entry name. |
| `collection:`, `field:` | Collection ID, asset-level custom field ID, or exact stored field text, e.g. `field:user:<uuid>=blue`. `-field:user:<uuid>` selects assets lacking that field. |
| `size:`, `files:` | Content bytes or current file count. Supports `=`, `<`, `<=`, `>`, `>=` and inclusive `a..b`. Size units are B, KB, MB, GB, KiB, MiB and GiB. Fractions must resolve to whole bytes in uint64 range. |
| `added:`, `modified:` | Creation of the logical asset or its last manifest modification. Same comparison operators. A calendar date covers the UTC day. An RFC 3339 timestamp specifies an instant, retaining fractional precision. |
| `in:trash`, `trash:include` | Trash only or active plus trash. Use once in the outer conjunction. |

Quote values containing spaces, parentheses or quotes, starting with a minus, or equal to `OR`. Inside quotes escape a literal quote or backslash with a backslash. Unknown prefixes remain words. Parse errors carry a zero-based Unicode code-point position in the error detail. Query limits are eight levels and 256 nodes. Filters on an unverified asset can only use the summary projected by the indexer.

**Pages.** Sort keys are `relevance`, `added`, `modified`, `title`, `size`, and `files`. The default is descending relevance with positive words, otherwise newest creation first. Relevance tiers are all positive terms in the title, all in full-text metadata, then all remaining matches. Within a tier, newer creation comes first. Ties use library ID followed by asset ID, both in the selected direction. NULL values sort last. Title sorting uses SQLite NOCASE (ASCII folding). Size comparisons retain the full unsigned 64-bit range. A sort override without a direction uses ascending title or descending for the other keys. Explicit relevance without positive words falls back to newest creation first.

Pages default to 100 rows (range 1–1000). Pass the returned `next_cursor` unchanged with the same query and library. A changed query, replaced index or changed index generation gives `am.query.cursor_stale`. Restart from the first page. Attention marks, collection membership and dismissed suggestions are read anew on each page. A complete traversal assumes user data stays stable. A change to the set of libraries or to any library’s availability also invalidates the cursor. Use `--also` or `--all-libraries` to run a saved `scope: "all"` query. Without either option it can be printed, but execution reports `am.query.scope_unsupported`.

**Totals.** `--count` and `--facets` can be combined and exclude `--after`. Facet counts use distinct assets for tag, full category path, format, source, health, review or attention. The `attention` facet returns `marked` even at zero. Both Review counts ignore simple conditions, exclusions and alternatives within the pair `review` and `attention`. The `review` facet returns one value, `pending`, including when its count is zero. For example, `--facets review` with `health:warn` counts assets that match `health:warn review:pending`. The command returns up to 50 values per field, ordered by count descending then value in binary UTF-8 order. Each count drops that facet’s simple conditions, negations and same-field alternatives from the outer conjunction. A mixed group such as `tag:red OR format:stl` stays intact. The service accepts a per-field limit of 1–1000. Counts across libraries are added before applying the limit. Tags share a normalized key. The most frequent spelling on active assets wins, with ties resolved in UTF-8 byte order. Aliases and synonyms apply only within their own library. Collection and field IDs without a local match select no assets there.

**Versions.** Input accepts [query.v1](../../schemas/query.v1.schema.json), [query.v2](../../schemas/query.v2.schema.json) and [query.v3](../../schemas/query.v3.schema.json). The condition `{"field":"attention","op":"eq","value":"marked"}` requires `"v":3`. Otherwise the minimum version applies. The condition `{"field":"review","op":"eq","value":"pending"}` requires `"v":2`. A query with neither condition normalizes to `"v":1`, even for a v2 or v3 input. A saved v1 word `{"word":"review:pending"}` stays a word. Its printed form has `expressible: false` because the same text now denotes a condition.

A v3 query or the `attention` facet selects [find-result.v4](../../schemas/find-result.v4.schema.json) for the whole stream, including execution errors. The header contains `index_generation` for one library or `libraries` for several. Requesting a facet leaves the embedded query at its minimum version. Asset records contain no private notes.

Without attention, single-library streams use [find-result.v2](../../schemas/find-result.v2.schema.json) when the normalized query uses v2 or the requested facets include `review`. A request for that facet alone keeps a v1 query in the v2 header. Other single-library searches use [find-result.v1](../../schemas/find-result.v1.schema.json).

With multiple libraries and no attention condition or facet, the whole stream uses [find-result.v3](../../schemas/find-result.v3.schema.json). The header lists each requested library. Only `available` entries have an index generation. A skipped entry has a diagnostic ID and one of the states `offline`, `wrong_library`, `damaged`, `unsupported_version` or `index_unusable`. An unreadable explicit path may have a null ID. An empty name means that no name is known. Asset fields match v2.

For example, a count with an offline second library returns exit code 3 and these records.

```jsonl
{"format":"am-find-result","version":3,"type":"header","query":{"v":1,"where":null,"scope":"all","trash":"exclude","sort":{"key":"added","dir":"desc"}},"libraries":[{"library_id":"01900000-0000-7000-8000-000000000001","name":"Prints","path":"/mnt/prints","state":"available","index_generation":1,"message_id":null},{"library_id":null,"name":"","path":"/mnt/backup","state":"offline","index_generation":null,"message_id":"am.library.not_found"}]}
{"format":"am-find-result","version":3,"type":"summary","count":1,"next_cursor":null}
```

**JSON Lines.** A page starts with a header and ends with a summary. An empty page has just these two records. A nonempty page adds one asset record for each result between them. The cursor is null on the last page. Source names are original input names (first volume for a volume set), limited to three with the full count alongside. The suggestion count is the number of distinct candidates with no dismissal for the current basis.

```jsonl
{"format":"am-find-result","version":1,"type":"header","index_generation":1,"query":{"v":1,"where":null,"scope":"library","trash":"exclude","sort":{"key":"added","dir":"desc"}}}
{"format":"am-find-result","version":1,"type":"asset","library_id":"01900000-0000-7000-8000-000000000001","asset_id":"10000000-0000-4000-8000-000000000001","revision":1,"title":"Dragon","formats":["stl"],"file_count":1,"content_bytes":"512","created_at":"2026-12-15T12:00:00Z","health":"ok","in_trash":false,"incomplete":false,"primary_preview":null,"sources":["dragon.zip"],"source_count":1,"suggestion_count":0}
{"format":"am-find-result","version":1,"type":"summary","next_cursor":null}
```

For an empty page, totals, a print-only structure that includes a non-default scope, and an execution error, the following are examples of the terminal record of each invocation. A totals invocation also emits a header.

```jsonl
{"format":"am-find-result","version":1,"type":"summary","next_cursor":null}
{"format":"am-find-result","version":1,"type":"summary","count":1,"facets":{"format":[{"value":"stl","count":1}]},"next_cursor":null}
{"format":"am-find-result","version":1,"type":"query","query":{"v":1,"where":null,"scope":"all","trash":"exclude","sort":{"key":"added","dir":"desc"}},"expressible":false,"text":null}
{"format":"am-find-result","version":1,"type":"error","error":{"code":"am.unsupported","message_id":"am.query.scope_unsupported","detail":""}}
```

## Read catalog details and thumbnails

```text
am library show LIBRARY ASSET_ID... --json
am thumbnail LIBRARY ASSET_ID --size 256|512 [--out FILE] [--json]
```

Use the lowercase asset UUIDs returned by `am find`. Both commands include the trash and work while another process owns the library writer lock.

`library show` reads the index and user data for 1–500 IDs without opening asset ZIPs. The [asset-view.v1](../../schemas/asset-view.v1.schema.json) stream starts with a library and index generation header. Each requested ID produces an `asset` or `not_found` record in order, including duplicates. A summary counts both kinds. A missing ID is a successful lookup with no match. An invalid request produces an `error` record.

`tags` preserves confirmed spellings. `suggested_tags` lists pending asset tags separately. Category paths are arrays of segments. An empty list means no values. A null list means the index could only supply summary data, for example for a newer manifest version.

`thumbnail` selects the primary preview if supported, then tries the largest supported image by file size. It recognizes JPEG, PNG, BMP, GIF, TGA and WebP by content. The long edge is at most the requested size. Small images keep their original dimensions. Use `--out` to save a new WebP file outside the library. Existing files are never overwritten.

```sh
am library show ./library 10000000-0000-4000-8000-000000000001 --json
am thumbnail ./library 10000000-0000-4000-8000-000000000001 --size 256 --out dragon.webp --json
```

The JSON object identifies the library, asset, requested size, source `file_id`, cache `key` and `cache_hit`. On success with an image, `reason` is null. If no thumbnail can be produced, the command succeeds without writing an output file and reports `no_image`, `unsupported`, `too_large` or `decode_failed`. An unknown asset ID or an unreadable ZIP is an error. A writable library can store disposable WebP files under `.am/cache/thumbs/` even during read-only catalog access.

## Asset sources

Use `am source list` to get the SourceID for the asset you want to edit. The following examples use a Telegram channel and a website.

```text
am source list <library> <asset-id> --json
am source add <library> <asset-id> --kind telegram_channel --name "Prints"
am source add <library> <asset-id> --kind website --url https://example.org/model
am source set <library> <asset-id> <source-id> --name "New name" --expected-rev 3
am source confirm <library> <asset-id> <source-id>
am source remove <library> <asset-id> <source-id>
```

The read-only list follows ZIP order. With `--json`, it returns one `asset-sources.v1` object with the library and asset IDs, revision and `sources`. Missing names, URLs and timestamps are `null`. An asset with no sources has an empty array. A source inferred from a directory has `unconfirmed: true` until a user confirms or edits it. Confirmation keeps the original inference alongside the review.

For `add`, choose a nonempty `--kind`. You can use a custom kind. Provide `--name`, `--url` or both. The name keeps its spelling and internal spacing. Surrounding whitespace is trimmed. The URL must be an absolute URI and is checked offline. With `set`, omitted fields keep their values. Pass an empty argument such as `--url ""` to clear a field. Keep at least one of the name and URL.

Matching uses the exact kind and URL and the Unicode search key for the name. Adding a match leaves it unchanged, including its confirmation state. Changing the spelling of a name on the same source is an edit. Changing a source to match a different one fails. Removing a source also removes its ID from all import input references. If another claim still cites it, the command reports the owner and field and leaves the ZIP unchanged.

All four writes support `--json` (`metadata-edit-result.v1`), `--expected-rev` and the optional `--expected-manifest-sha256` for that revision. Changes to separate SourceIDs can be combined. A concurrent change to the same SourceID causes a revision conflict.

## Edit metadata and organize a library

Each command takes the library directory immediately after the subcommand. Add `--json` to print one UTF-8 object. Asset commands take an AssetID from `am find`. All changes apply to a single library.

```text
am tag add|remove <library> <asset-id> <tag>
am tag rename <library> <asset-id> <old-tag> <new-tag>
am tag replace <library> <asset-id> --value-json '["PETG","blue"]' --yes
am category add|remove <library> <asset-id> --segment Figures --segment Anime
am category replace <library> <asset-id> --value-json '[["Figures","Anime"],["Terrain"]]' --yes
am meta cover set <library> <asset-id> <file-id>
am meta set <library> <asset-id> title --value-json '"Blue dragon"'
am meta clear <library> <asset-id> <field> --yes
am field set <library> <asset-id> <field-id> --value-json <json> [--unit <unit>]
am field clear <library> <asset-id> <field-id> --yes
```

Pass the JSON literal as one argument according to your shell. Standard fields are `title`, `description`, `authors`, `license`, `links` and `dates`. For category assignment or a tree entry, `--value-json '["Figures","Anime"]'` is equivalent to the two segments above. A slash inside a segment is literal. Replacement lists preserve the given order. An empty replacement clears a nonempty assignment. Adding an existing entry or removing an absent entry leaves the revision unchanged. Repeated entries in a replacement list are invalid. Renaming a tag to one already on the asset merges the two.

Use `am meta cover set` with the FileID of a current image in the asset. It reuses the preview entry or adds one if needed. Selecting the current cover leaves the revision unchanged. With `--json` the command returns the same `metadata-edit-result.v1` object as other asset edits.

Single-asset commands compare tag spellings exactly and keep the text you enter. The editor warns if two spellings share a search key. A `tag:pla` search matches `PLA`, `Pla` and `pla`, dictionary aliases and accepted synonyms. Keys use Unicode 17.0.0 NFKC and locale-independent case folding, then trim and collapse whitespace. Free-text searches still use the original spellings.

The tag facet counts each matching asset once per key. Its label is the dictionary display name or the most frequent spelling across active assets. Binary UTF-8 order breaks ties. The ZIP and its revision stay unchanged when the dictionary or index is rebuilt.

Use `--expected-rev R` on any asset edit to submit an operation based on revision R. Optionally pass the SHA-256 of the manifest bytes in that same snapshot with `--expected-manifest-sha256 HEX`. The repository may rebase independent edits. A conflict returns the current revision, manifest digest and field value under `current`. The `value` key is omitted for an absent field. Without an explicit base, adding or removing a tag or category retries against the updated list on a revision conflict. A library owned by another writer reports a lock error. Restore a trashed asset before editing it.

```text
am tag dict-set <library> <tag> [--display <name>] [--color <color> | --clear-color]
am tag dict-list <library>
am tag dict-remove <library> <tag>
am tag merge <library> <main-tag> <other-tag> [<other-tag> ...]
am tag alias-add|alias-remove <library> <canonical-tag> <alias>
am category tree-set <library> --value-json <path> [--display <name>] [--position N]
am category tree-list <library>
am category tree-remove <library> --value-json <path>
am field define <library> --value-json '{"name":"Printable","type":"boolean","scopes":["asset"]}'
am field update <library> <field-id> --value-json <definition>
am field list <library>
am field undefine <library> <field-id>
am saved-search add <library> <name> --value-json '{"v":1,"where":null}'
am saved-search rename <library> <search-id> <name>
am saved-search set <library> <search-id> --value-json <query>
am saved-search remove <library> <search-id>
am saved-search list <library>
```

These library operations leave Asset ZIPs unchanged. For example, `am tag merge ./library Wood Timber Lumber --json` puts Wood in the dictionary, transfers synonyms from Timber and Lumber, and makes both names aliases of Wood in one transaction. Search includes all linked names. Use `alias-remove` to unlink a pair or `dict-remove` to remove an entry and its links.

`category tree-remove` removes one exact path, leaving descendants in place. Supply an array of segments or repeat `--segment`. `field undefine` leaves embedded definitions and values in the Assets. These commands return `metadata-edit-result.v1` with `--json`.

For a new entry, `am tag dict-set ./library PLA` uses `PLA` as the display name. The dictionary stores keys for tags and aliases. On the first dictionary write, equivalent old entries merge into the earliest one and a warning reports the count. If an alias would point to different tags, the command lists the conflict and leaves the dictionary unchanged. Read-only searches also recognize old spellings.

To resolve a conflict, use `am tag alias-remove <library> <tag> <alias>` for the unwanted link. Both arguments match by key. For example, if `pla` is both a dictionary tag and an alias of `Other`, run `am tag alias-remove ./library Other pla`. Each removal lists the remaining conflicts. The last one completes the dictionary update. Full restore keeps a valid dictionary with conflicting aliases and reports a warning so that you can repair it after restoring.

`field define` assigns a user FieldID and starts the definition at revision 1. `field update` accepts the entire definition. Pass the JSON value appropriate to its type to `field set`, for example `false` for a boolean. Integer fields take a quoted, signed 64-bit integer string, including `"9223372036854775807"`. Decimal fields take a quoted decimal string without an exponent. Objects in `--value-json` require unique keys. The first assignment copies the library definition into the ZIP. Later edits use the embedded definition. A library definition update leaves existing ZIPs on their own definition revision. Creating definitions, updating them and editing values in the generic editor all require one of the eleven base types. For plugin types, `field list` shows the library summary and omits the plugin's opaque defaults and constraints. References from claims or plugin dependencies can prevent editing a selected value.

```text
am collection add <library> <name> [--parent <collection-id>]
am collection list <library> [<collection-id>]
am collection rename <library> <collection-id> <name>
am collection remove <library> <collection-id>
am collection move <library> <collection-id> [--parent <parent-id>] [--position N]
am collection order <library> <collection-id> --position N
am collection add-assets|remove-assets <library> <collection-id> <asset-id>...
am collection order-assets <library> <collection-id> <asset-id>...
am collection clear <library> <collection-id>
```

`list` shows all collections or the members of one collection. `move` without a parent moves the collection to the root. Positions start at zero. `order-assets` takes all current member IDs in the desired order. Removing a collection removes its descendants and their membership records. The assets remain in the library. Use `favorites` as the collection ID for membership operations on Favorites. Adding its first member creates it.

The successful `metadata-edit-result.v1` object identifies the library and edited object. A changed ZIP has a revision and a UUIDv4 `op_id` matching its history entry. A changed library record has a UUIDv7 `op_id`. Lists return `items`. Lists and unchanged edits return `no_op: true` and omit `op_id`. Each warning includes a `message_id` and an `args` object. If verification is partial, or a follow-up action such as the index or log update fails after commit, the command reports a warning and exit code 3. The operation ID identifies the committed edit.

```json
{"format":"am-metadata-edit-result","version":1,"library_id":"01900000-0000-7000-8000-000000000001","object":{"kind":"asset","id":"10000000-0000-4000-8000-000000000001"},"asset_id":"10000000-0000-4000-8000-000000000001","revision":2,"op_id":"10000000-0000-4000-8000-000000000002","no_op":false,"warnings":[]}
```

## Edit a selection and review suggestions

```text
am meta bulk <action> <library> [arguments] (--ids-from FILE | --query JSON) [--enqueue | --dry-run] [--json]
am suggestion list <library> <asset-id> [--json]
am suggestion confirm|dismiss|reject <library> <asset-id> (--id N ... | --all) [--json]
am library trash|restore <library> (--ids-from FILE | <asset-id>...) [--enqueue] [--json]
am library purge <library> (--ids-from FILE | <asset-id>... | --all) --yes [--enqueue] [--json]
```

Put one canonical asset UUID per line in a UTF-8 file. Duplicate IDs are invalid. Pass a `query.v1`, `query.v2` or `query.v3` object as one argument to `--query`. The job saves the ordered selection when queued. Assets added later are excluded. Each asset uses its own current revision when its turn arrives.

| Action | Arguments after the library |
|---|---|
| `tag.add`, `tag.remove` | A tag and optional `--by-key` |
| `category.add`, `category.remove` | Repeat `--segment NAME` or pass a path with `--value-json` |
| `tag.replace`, `category.replace` | `--value-json ARRAY --yes` for a full list. To replace one tag, use `--value-json '"old"' --to NEW --yes` with optional `--by-key` |
| `meta.set`, `field.set` | Field name or ID, then `--value-json VALUE`. Custom fields also accept `--unit UNIT`. |
| `meta.clear`, `field.clear` | Field name or ID, then `--yes` |
| `field.propagate` | Field ID. Copy the definition saved at enqueue time to ZIPs that already define it, including those with no selected value. A changed definition needs a higher schema revision. |
| `suggestion.confirm`, `suggestion.dismiss`, `suggestion.reject` | Repeat `--id N` or use `--all` for open suggestions. |

To move a branch, pass its segment array as `--value-json` and the destination as `--branch-to-json`. For example, review the plan below and omit `--dry-run` to apply it.

```text
am meta bulk category.replace ./library --ids-from assets.txt --value-json '["Sci-fi"]' --branch-to-json '["Models","Sci-fi"]' --yes --dry-run --json
```

The source must match whole segments, including case. Children keep their suffixes. The destination cannot be the same branch or one of its descendants. Existing paths merge and the first occurrence keeps its position. Assets missing the source are skipped. The command changes assignments only. To update the library tree separately, use `tree-set` and `tree-remove`.

With `--by-key`, adding an existing spelling variant leaves the asset unchanged. Removal deletes all variants. Item replacement writes the requested spelling once at the first match and merges any existing destination variants. The flag does not expand aliases or synonyms.

```sh
am meta bulk tag.add ./library PETG --ids-from assets.txt --json
am meta bulk tag.replace ./library --value-json '"pla"' --to PLA --by-key --ids-from assets.txt --yes
am meta bulk meta.set ./library title --value-json '"Sample"' --query '{"v":1,"where":null,"scope":"library"}' --enqueue
am jobs run ./library --json
am suggestion list ./library 10000000-0000-4000-8000-000000000001 --json
am library trash ./library --ids-from assets.txt --enqueue
```

The list returns a `suggestions.v1` object. Each item includes the local row ID, owner, target, proposed value, handler, basis, keys, confidence and time. The state is `open` or `dismissed`. The independent `applied` flag indicates a matching selected value or an array containing every proposed element. An empty list is normal when no producer has populated the index. IDs can change after an index rebuild.

Confirm writes the selected value and supporting claim together. It merges arrays in order, keeping exact spellings and skipping exact duplicates. Conflicting scalar proposals for one field are reported together. Dismiss records a local decision for this candidate and basis without changing the ZIP. Reject also records the rejected value and review time in the ZIP. Explicit IDs allow confirmation or rejection after dismissal. The local decision remains. Only asset fields supported by the editor can be confirmed or rejected.

On a protected standard or custom field, use `--drop-claims` with set, clear or confirm to remove blocking supporting claims in the same revision. This also works on single-asset edits. Plugin dependencies still apply. Alternative and rejected claims allow edits. A supported tag, category or link list keeps an empty array when its last member is removed.

With `--enqueue`, the response is a queued summary and the job ID. Otherwise the command runs only its own job tree. Cancellation takes effect between assets and during metadata rewrites before ZIP replacement. After replacement the job finishes recording that asset. Resume interrupted jobs with `am jobs run <library>`. Each ZIP commits independently. Trash commands retain their original response and exit codes unless you use `--ids-from` or `--enqueue`. Purge permanently deletes files and always requires `--yes`.

For sources, pass one object with `kind` and a `name`, a `url` or both. Omitted name or URL means absent. Use the same triple to add a source, confirm all matching guesses or remove all matches. Each asset gets its own SourceID on addition. A blocked removal leaves all matches on that asset intact and reports a failed row. Other assets can still change.

```text
am meta bulk meta.set ./library sources --add-json '{"kind":"telegram_channel","name":"Prints"}' --ids-from assets.txt --dry-run --json
am meta bulk meta.set ./library sources --confirm-json '{"kind":"telegram_channel","name":"Prints"}' --ids-from assets.txt
am meta bulk meta.set ./library sources --remove-json '{"kind":"telegram_channel","name":"Prints"}' --ids-from assets.txt
```

For `meta bulk meta.set` on `links` or `authors`, pass `--add-json` or `--remove-json` with one object instead of `--value-json`. For example, `am meta bulk meta.set ./library links --add-json '{"url":"https://example.org/","rel":"source"}' --ids-from assets.txt --dry-run` checks the addition of a source link. Repeating an addition or removing a missing entry leaves the Asset unchanged. An author specified only by name matches the first author with that name.

Use `--dry-run` with any `am meta bulk` action to check the selection without queuing a job or writing to the library. For example, `am meta bulk tag.add ./library PETG --ids-from assets.txt --dry-run --json` emits `metadata-bulk-plan.v1` JSON Lines. Each planned asset has an outcome (`change`, `no_op`, `skipped` or `error`), changed fields and a message ID for problems. The summary counts assets once, including when several suggestions were selected. Errors take precedence over skips, then changes. An unsupported format is a plan error even though the job skips it. Exit code 3 indicates errors or skips.

The plan reflects content at inspection time. Execution checks each asset again and verifies file checksums. The plan cannot predict later edits, busy files, storage failures, insufficient space or cancellation.

The new mutation commands emit `metadata-bulk-result.v1` JSON Lines with `--json`. An asset or suggestion row contains its identifiers, outcome, warnings, revision when known and an error message ID for a problem. A final summary includes the job ID, outcome and exit code. A completed pass returns 0 for `changed` and `no_op` only. Any `conflict`, `failed` or `skipped` row gives `completed_with_errors` and exit code 3, including through `jobs run`. The job state for both completed passes is `succeeded`. Use `am jobs show <library> <job-id> --json` to inspect a queued job's results.
