# Changelog

All notable user-visible changes are recorded here.

## [Unreleased]

- Cards and Table can show a thumbnail of the largest STL when an Asset has no usable picture. The **3D** badge identifies these thumbnails on cards. Saving a new up axis updates the thumbnail.

- Choose which end of an STL model points up in Preview or the viewer. Save the orientation for one model or all STL models in the Asset. The model files and their dimensions stay unchanged. The CLI provides `am model up-axis list` and `am model up-axis set`.

- Reports created with `am analyze --redact` no longer contain original archive entry names in Base64.

- Restore warns about possible folders from interrupted restores. You can copy a folder path from the review step. Restoring leaves those folders untouched.
- Links trims spaces around pasted addresses. The CLI summarizes independent copies, explains refusals involving deleted files, identifies unreadable inputs by name and position, and suggests how to search when no library is available.

- Large libraries show the first page of common format searches sooner. Filter menus become available as their counts finish. End, Ctrl+A and source suggestions also load faster.

- Use New Asset and Add Files in the Asset menu. Drop files on Files, replace or remove individual files and follow changes in Jobs. Adding files preserves the automatic cover when possible.

- Create a library asset with just a title or a batch of files using `am library create-asset`. Use `am library files list/add/replace/remove` to manage its contents. Replacement and removal require `--yes` and discard the old bytes.

- View and copy source links in Details. Edit sources, expand Telegram addresses and move links in Edit details. Add, remove or confirm sources across a selection. Section jumps now follow layout changes until you scroll.

- Use `am source` to list, add, edit, confirm or remove asset sources. A channel name alone is enough. Bulk edits can add, confirm or remove matching sources across a selection.

- Edit details adapts field labels to the available width. Preview settings are now in Catalog. New Library starts in Name and Navigation marks the current library in bold.
- Restore, Import and bulk editing keep actions together. Use the Size heading in Import to cycle through largest first, smallest first and plan order.
- Dialogs reserve space for controls and list rows. Field types and query conditions have readable names, and option codes are assigned automatically. Windows and their title bars fit on small screens. File, Library, Workspace and Search menus group related commands.

- The start page lists known libraries. Cards fill each row, filters wrap beside a sort menu, and the default layout leaves more room for Details. Idle Jobs collapses to one line.
- Files sorts by byte count. Sizes include units and timestamps follow regional settings. Search marks an invalid character and keeps the previous results.

### Added

- [Job Center](docs/user/gui/jobs.md#select-several-jobs) supports multi-selection and a single result for group actions. Imports wait for missing sources and retry a busy journal before publication. The Jobs panel shows progress and transfer sizes.
- [Review changes](docs/user/gui/bulk-edit.md#review-changes) shows Asset names, additions, removals and replacements. Backup results use Asset names when available.
- Startup now limits both the number and size of process logs and clears old logs in batches.

- [Connect libraries](docs/user/gui/libraries.md), search across them and switch to an asset’s library to edit it. Rename a library from the Library menu or with `am library rename`.

- [Search multiple libraries](docs/user/cli.md#search-the-catalog) with `am find --all-libraries` or repeated `--also` options. Results include a shared page order, combined facet counts and reasons for skipped libraries.

- Create a library from the start page or Library menu. Drop files and folders on the catalog, review proposed assets and library matches, and queue the ready items. Reopen **File → Import…** to finish the remaining decisions.

- [Recover intact Assets from a damaged backup](docs/user/gui/backup.md#recover-from-a-damaged-backup). Review and copy the loss list in Restore. The CLI checks only selected ZIPs during selective restore and asks for separate consent to start with empty user data.

- [Backup and Restore](docs/user/gui/backup.md) in the Library menu. Schedule backups while the application is open, verify a copy, recover a new library or restore selected Assets after reviewing a plan.

- `am import scan --profile folders` groups models by folder contents,
  reports confidence counts and shows how many files fall outside the plan.
  Model, CAD and slicer extensions help identify files with unknown signatures
  or generic OLE headers. Loose inputs wait for review in any `payload_dir`
  profile. The CLI still defaults to one candidate per selected source.
- **Library → Job Center…** shows progress, questions, controls and job history.
  The Jobs dock lists unfinished work. **Library → Verify** queues a quick check.
  Queued work resumes when the library reopens for writing. Set the history
  period in **File → Settings → General**.
- Bulk edits can run alongside background jobs. Verify keeps its progress
  while you edit Assets or tags. Job Center keeps the selected
  action focused during refresh and adapts status icons to the current theme.
  **Wait and close** shows progress and offers **Pause and close**.
- `am jobs remove <dir> <job-id>...` removes finished jobs with their children.
  Removing an import forgets the plan and can lead to duplicate Assets on rerun.

- **Details** opens in reading mode. Double-click a row, press **F2** or use
  its pencil to edit it. Expand **Not filled in** to add missing fields.
  **Asset → Edit Details…** opens a separate editor with typed controls,
  per-field undo and **Previous** / **Next**. Both views share one draft.

- `library rebuild` now runs as a job. The previous index stays available for
  reading until the new one replaces it in one step, and cancelling leaves it
  unchanged. Suggestions and verified damage marks for unchanged ZIPs are kept.

- **Library → Manage Tags & Categories…** shows tag spellings, synonyms, category
  branches and custom fields. Review changes to active Assets before writing.
  Type a new tag in the search field and choose **Add Tag** to define it.
  The CLI adds `tag merge`, `tag dict-remove`, `category tree-remove`,
  `field undefine` and branch moves with `category.replace`.

- **State** replaces Health and groups file health with **Needs review**.
  Use `review:pending` or `am find --facets review` to find pending suggestions.
  Earlier versions cannot run saved searches that use `review`.
- Details edits metadata in place: title, description, authors, license,
  custom fields, tag chips with suggestions, and a category tree. With several
  Assets selected it shows shared and mixed values, and **Review changes…**
  lists the exact changes before anything is written.
- `am meta bulk --dry-run` prints the same plan as `metadata-bulk-plan.v1`
  without writing to the library.
- The viewer remembers its divider position separately for the overlay and
  the window. **Clear Filters** in Trash stays in Trash.

- Files, Preview, the viewer and Cover show original file names. Copy the
  name or source path from Files. Selective ZIP export and `am asset extract`
  restore the original folder structure with safe names. Use `--names stored`
  for the previous extraction layout.

- Tag filters group spelling variants by Unicode key. Search follows aliases
  and accepted synonyms. The window and optional bulk `--by-key` edits use
  the same key. The window updates the index to v5 in the background with
  progress and Retry. Each ZIP keeps its original spelling. Removing and
  re-adding a tag with different capitalization now preserves the edit.
- Full restore keeps an intact dictionary with conflicting aliases and warns
  about the conflict. Use `am tag alias-remove` to resolve one link at a time.

- Import plan v6 reuses indexed matching, preserves full per-asset evidence,
  and distinguishes equal/overlapping file sets from heuristic CRC archive
  repackaging. Matching thresholds and fanout counts are explicit. Any v6
  candidate can be manually skipped without opening its source; automatic
  skip still requires an identical stored input for every object and volume.
  Plans v1-v5 remain readable with their historical execution rules.
- Dedup CRC hints now consider only included or renamed file entries;
  excluded, failed, unavailable and directory entries cannot link assets.

- Cached pHash/dHash image features with resumable `am features build` jobs,
  status counts and explicit decode limits. Deep dedup and lookup add visual
  image evidence, including previews and streamed archive entries; visual
  similarity remains heuristic. Index rebuilds reuse the cache without decoding.

- `am lookup` checks external files, ZIP/RAR/7z archives, volume sets and
  directories without importing them. Fast evidence stays distinct from
  streamed deep hashes and exact set similarity; incomplete searches and
  ambiguous names are explicit in text and versioned JSON Lines output.

- Pair verdicts (`am relations`) survive index rebuild and library backup,
  become stale after asset edits, and can be exchanged with `am-relations` v1.
  Matching can hide current decided pairs; named reviews save options and a
  pair cursor for resuming, with warnings when the index changes.

- Import plan v5 chooses one name encoding per ZIP, including nested ZIPs,
  with portable CP850, GBK/CP936, CP932 and CP949 tables. Ambiguous legacy
  names defer import until an archive-level user choice; plans v1–v4 retain
  their historical decoding. Plans also report the informational 3MF model
  name fallback with `project_3mf_by_name`.

- `am analyze` inspects sources at inventory, structure and deep levels without
  a library or asset creation. It publishes Markdown and versioned JSON reports,
  records explicit limits and unavailable handlers, supports redacted output and
  stat-based selective reuse, and shares the import readers and volume rules.

- Telegram copy-suffix hints are partitioned into real volume sets and standalone
  archives from their headers. Numbered-volume copies remain separate inputs.

- Import plan v4 lists and imports RAR4, RAR5 and 7z through the isolated archive
  host, confirms volume sets from headers and expands nested ZIP/RAR/7z inputs.
  Strict and partial imports verify selected streams, record used-volume hashes
  and remove managed temporary files. Plans v1–v3 keep their earlier behavior.

- Backup epochs retain native ZIP sources and a consistent userdata snapshot
  during a commit pause, then let other jobs commit while copying continues.
  `library backup --enqueue-only` queues `library.backup`; publication checkpoints
  prevent duplicate copies after a crash. Library-local `backup-schedule`
  settings use state schema 2 and are checked by `jobs run`.
- `library restore-assets` and `library restore-userdata` plan selective restores
  into an existing library, resolve identity and row conflicts, and require
  `--yes` before replacing existing data. User data merges preserve target-only
  rows and use one SQLite transaction. Independent copies retain collection
  membership without inventing new analyzer decision identities.
- `library restore-backup --skip-damaged` explicitly restores the usable assets
  when a backup contains known structural damage.

- `library backup`, `library verify-backup` and `library restore-backup` preserve
  library identity, exact asset ZIPs, trash and a consistent SQLite userdata snapshot.
  Backups publish atomically without replacing earlier copies. Optional
  `--verify-source` reports existing stream damage while preserving the original bytes.

### Changed

- Search accepts uppercase `AND` and `NOT` alongside `OR`: `zebra AND NOT leg` equals `zebra -leg`. Lowercase forms remain ordinary words. Quote `"AND"` or `"NOT"` to search for the word itself.
- Separate windows such as Import, Job Center and Edit details have taskbar buttons on Windows, and their commands restore them when minimized. The status bar shows a running import scan or an open import plan.
- **Add Folder…** in the import window accepts several folders at once with Ctrl or Shift.
- The Jobs panel is as tall as its rows, up to the height set by dragging its border.
- An import job for a folder with several files shows the asset title instead of the first file name.
- Navigation lists Categories, Tags, Sources and Formats in alphabetical order. A category position set in the CLI goes first.
- Panel sizes changed by dragging a border no longer return to automatic values when the window is resized or maximized. Tabbed panels keep their height.
- **Open Job Center…** in the Jobs panel has a button frame.
- During a bulk edit, drafts for other Assets can now be written before the job ends.
  A draft waits only while the job still has work queued for that Asset.

- `library restore-assets` checks backup containers several times faster: the
  published manifest schema is compiled once per process instead of once per
  ZIP. Restore and export container checks give the same results.
- Restore text tables align columns by characters, so non-ASCII values no longer
  shift them.
- `library restore-assets` and `library restore-userdata` hold one copy of the
  restore plan: the asset plan, the selected backup records and the dry-run
  user-data plan are no longer duplicated, and the CLI writes `--json` without
  copying or re-parsing the result. Output is unchanged.
- 3MF projects are recognized by the model part named in `_rels/.rels`, with
  part names compared without ASCII case. Packages recognized earlier by the
  `3D/3dmodel.model` name remain 3MF projects.
- Backups on filesystems where an open file cannot prove its identity (WSL drvfs)
  keep the commit pause until all assets are copied and warn with
  `am.backup.owner_lock_mode` instead of failing on a concurrent commit.
- Outputs whose directory entry could not be flushed after publication succeed
  with the warning `am.storage.publish_not_durable` instead of failing.
- Copy-suffix volume naming is disabled in the default import profile. Custom
  profiles without `[volumes]` inherit this setting; Telegram keeps it enabled.
- `restore-userdata` and `restore-assets --with-userdata` stream rows instead of
  copying the target database into memory; `restore-assets` plans from a usable
  library index without reopening every ZIP. Text output of both restore
  commands is a readable table with totals, folded after 50 rows unless
  `--verbose` is given. JSON output is unchanged.

### Fixed

- After a writer stops unexpectedly, the window [checks the library](docs/user/gui/quick-start.md#checking-and-updating-the-library-index)
  for changes and keeps a usable index. Closing the window during the check
  leaves it scheduled for the next writable open.
- Opening a library after an interrupted index rebuild reads the journal once
  during startup and reclaims space when readers allow it. A successful rebuild
  cancels older pending rebuilds. [Job Center](docs/user/gui/jobs.md#filter-jobs-and-review-history) explains why.

- Opening a library with large import plans in its history no longer waits for
  those plans to be checked again. An import checks its plan once, not once per
  asset.
- Job Center no longer takes the window's own index update for another process.
  Its controls were briefly disabled, and a confirmed command could be dropped.

- The Files panel reuses the verified asset snapshot when loading details
  and avoids sorting the entire file list to check the manifest hash.

- Trashing or purging assets now removes empty asset directories. Opening a
  library for writing also cleans up empty directories left by older versions.

- Ready assets with UTF-8 entry names and ZIP bit 11 unset now work with
  `features build` and thumbnail loading, including non-ASCII paths.

- A rotated log no longer invalidates the diagnostic archive. The command still
  reports missing logs. Mixed ready imports identify the failing input.
- Verification distinguishes an unrecognized format. Extraction keeps its report
  and empty file lists when verification fails before writing.
- Import and duplicate review commands print job or review IDs. Streaming help
  describes JSON Lines. A file or title named `--version` is handled as data.

- Selective verification reports missing FileIDs and returns a partial result.
- CLI commands return exit code 4 if the result cannot be written to stdout.
  JSON and JSON Lines use LF on Windows as well as Linux.

- Bulk edits of several fields queue all fields before the first write. An
  error in a later field no longer hides what was already written, and
  **Continue** after a restart runs all remaining fields.
- Opening a library for reading no longer makes a simultaneous write report a
  busy library.
- Choosing a suggested tag in the details editor no longer adds the partly
  typed text as a second tag.

- With a compatible index, `library restore-assets --with-userdata` no longer
  treats an asset whose ZIP was deleted outside the program as present: its
  relations are not transferred, as when the plan walks the disk.

- `am.backup.source_changed` is a retryable conflict. Recovery of a whole-file
  restore whose target changed after replacement reports the same outcome as
  other replacements instead of a rollback.
- Diagnostic export accepts local volumes mounted into folders and skips log
  files removed after listing.

- The archive host checks the 7z start-header CRC before its declared extent,
  isolates invalid Unicode names to their entry, and reports container deadlines
  and named directory limits explicitly.

- Unrecognized files in library asset directories warn without aborting a backup.
  Trial verification hashes backup files once rather than repeating content
  verification during its internal restore.

- Library recovery decisions are made while retaining the write-owner lock.
  Read-only inspection reports an active writer instead of pending recovery,
  and CLI errors retain the actions offered to the caller.
- SQLite contention during writable library opening reports locked write access
  with read-only guidance and preserves the original database failure as its cause.
- Missing library state databases are recreated with a persistent warning and
  historical timestamp. Recovery retains orphan files for one opening when the
  journal was recreated or may have lost its WAL. Corrupt state is not recreated.
- SQLite disk-full failures report insufficient space with recovery actions;
  a confirmed ZIP survives a failed index update.
- Library initialization reports disk-full configuration writes and removes
  the unconfirmed temporary configuration.
- A newly initialized library has a complete empty index and can synchronize
  without an initial rebuild. Recreated missing or damaged indexes still require one.
- Full export preserves assets from newer format 1.x minor versions byte for byte;
  selective export continues to require a supported manifest version.
- Explicit asset IDs cannot be reused while the original asset is in the trash.
  Retrying an import in this state asks for a decision and preserves its IDs.
- Format 1.0 validation accepts long original names and dotted file type IDs on
  Windows, using schema-equivalent linear checks for the affected patterns.
- Disabled logging avoids shared-pointer loads, and log quota cleanup tolerates files held by other processes.
- Import scanning distinguishes links from other Windows reparse tags, skips online-only file reads, and asks about conflicting service filenames and content signatures.
- Diagnostic exports report skipped cloud placeholders without reading them.
- Library opening avoids full database scans during clean sessions. Verification
  checks all three databases; unclosed writer sessions check integrity before recovery.
- FTS row deletion uses indexed ownership keys. Index schema version 2 is rebuilt
  from unchanged ZIPs, avoiding full FTS scans during writes and rebuilds.

### Added

- End-to-end CLI tests cover isolated library transfers, index reconstruction,
  independent copies, trash round trips and selective exports. A Windows bundle
  checks ZIP and library read portability on Linux.
- A generated import regression corpus covers all sixteen scenario IDs through
  the real CLI, with declarative expectations, source preservation checks and
  explicit filesystem restrictions on Linux.

- `am export` copies a retained asset revision byte for byte or exports selected
  current files as an ordinary ZIP. Portable names, publication without replacement,
  resumable export jobs and direct export from read-only libraries are supported.

- Import expands ZIP archives nested inside ZIP inputs (plan version 3). Stored
  nested archives are read in place; compressed ones are unpacked into the
  library's temporary area. Depth, temporary space and total unpacked bytes are
  limited, and the original nested archive is recorded but not stored.
- A 3MF inside a ZIP input is checked for its `3D/3dmodel.model` part: verified
  files are included with certainty, others ask whether to keep or expand them.
  Opening a library removes import temporary areas older than the orphan age.
- Ordinary ZIP inputs can be scanned into editable version 2 import plans and
  imported without temporary extraction, with original names, per-record outcomes,
  archive hashes, shared limits, and source freshness checks. Version 1 plans remain readable.
- Nested archives can be preserved as files or excluded; expansion remains deferred.
- Durable `am import run` for edited file/directory plans and ready assets, with
  source freshness checks, partial import, resumable jobs, and explicit deferred outcomes.

- Read-only `am import scan` with versioned profiles, editable import plans,
  suggested boundaries, exclusions and volume hints, separate ready assets,
  optional library matches, and safe cancellation and plan publication.
- Explicitly enabled JSON Lines process logs with rotation, job and library
  context, and local diagnostic ZIP export with per-export path tokens and
  identity redaction. Logging failures do not change command results.
- Cooperative background job execution, bounded resource profiles, safe pause and
  shutdown, decisions, parent jobs, and isolated failures. `am jobs` manages the
  queue; `am library verify --enqueue` schedules verification and `am media`
  reports the detected storage type.
- Deterministic synthetic library generation and process-based catalog scale measurements,
  with resumable public-API writes and checks for ZIP-free clean catalog startup.

- Persistent job storage with validated transitions, exact JSON, progress,
  decisions, queue ordering, and recovery after interrupted writer sessions.
- Library operation logging and read-only `am library log` with filtering and
  sequence-based pagination. Log failures warn without undoing completed operations.
- `am library verify` with quick and full checks, optional trash exclusion,
  per-asset reports, read-only fallback, and atomic corruption updates in the index.
- Automatic recovery when opening a library for writing, affected-asset indexing,
  and stat-based sync after an unclosed writer session.
- `am library copy` for independent assets with new instance IDs, remapped
  references, revision-one source history, and unchanged compressed payloads.
  Unsupported extension, plugin-value, historical, or opaque references are refused.
- `am library add-ready` for verified byte-preserving asset imports, explicit
  manifest-hash replacement, ID conflict reports, and unchanged newer-minor storage.
- Library `trash`, `restore`, and confirmed `purge` commands, with recovery
  journaling, per-asset results, preserved ZIP bytes on moves, and indexed trash size.
- Incremental `am library sync` with stat-based change detection, retained missing
  and unreadable asset summaries, atomic updates, and `--full` rereading.
- Transactional library index rebuilds with `am library rebuild`, read-only
  `am library list`, indexed-asset counts in `info`, and post-commit indexing.
- Exact byte-size totals and preserved custom-field JSON in the disposable index.
- Summary indexing of schema-valid, semantically corrupt assets without projecting
  inconsistent child records; unvalidated manifests are reported as skipped.
- `am library init` and read-only `am library info`, including JSON database
  versions, rebuild status, storage capabilities, and write-owner diagnostics.
- Library storage foundation with a lifetime write-owner lock, three versioned
  SQLite databases, migration backups, and disposable-index recreation.

- Asset format 1.0 is published: normative schema
  [`schemas/manifest-1.0.schema.json`](schemas/manifest-1.0.schema.json) and the
  golden ZIP corpus in [`tests/fixtures/golden/`](tests/fixtures/golden).
  Published 1.0 cases are immutable; future changes require a new format version.
- `am asset create` for new standalone asset ZIPs, with optional titles and safe
  publication without overwriting an existing file.
- `am asset inspect`, `validate`, and `verify` for manifest summaries and V1–V4
  verification, including selective FileID checks.
- `am asset extract` for verified extraction of current files and optional original
  manifest bytes into a new or empty directory.
- UTF-8 JSON output, stable exit codes 0–4, and an embedded English message catalog.
- Command help and the [CLI guide](docs/user/cli.md).

### Changed

- `am library purge --all --yes` succeeds with an empty selection when the trash
  directory is absent.
- Newer minor asset formats are indexed as warning summaries without projecting
  unverified child records or filename search entries.
- Duplicate manifest IDs no longer fail V2 schema validation; V3 reports them,
  while rewriting documents with ambiguous opaque owners remains blocked.
- Asset checks reject ZIP entries marked as symbolic links or other non-regular files.
- Invalid or unsupported ZIP structure is reported as a failed V1 check with exit
  code 1; missing inputs and I/O failures remain operation errors with exit code 4.
- Assets with foreign ZIP extra fields or entry comments can now be changed;
  rewritten headers omit that metadata while preserving compressed payload bytes.
- Manifest V3 checks physical defaults and claim units, required fields of base
  history changes, and excluded input directories.
- Command parsing uses CLI11, including UTF-8 Windows arguments. Existing
  development commands remain available in a separate help group.
- ZIP-path findings now identify the offending entry in technical details.


### Library matching

- Added read-only `am dedup run --mode fast` with aggregated evidence, connected
  groups, streamed JSONL publication, cancellation and configurable hypothesis thresholds.
- Index v3 stores deterministic MinHash/LSH, exact set digests and Unicode 17 name keys;
  incompatible index metadata requires a rebuild. Added the matching v1 schema,
  including reserved verdict and image fields, without changing asset/import/backup formats.
