# Library backup (T-038)

MUST means required, MUST NOT means prohibited, SHOULD means recommended and MAY means permitted.

`backup.v1` was published at T-038 acceptance (ADR-0030). The sole authority for its structure
is `schemas/backup.v1.schema.json`. T-039 leaves this schema unchanged. Asset ZIP format 1.0
stays unchanged. T-040 adds the operational table backup_schedule, migrating state.sqlite from
1 → 2 with a restore point and verification of the result. T-133 adds attention_marks
to userdata.sqlite (1 → 2, ADR-0066). The backup manifest format stays at v1.
Its userdata.schema_version MUST match the snapshot's PRAGMA user_version.
Versions 1 and 2 are supported. Check the original digest and schema before any upgrade.
Full restore migrates the destination on writable open. Selective restore upgrades
only a verified staging copy of v1 for the merge. Never change the backup itself.

## Consistent snapshot

`library backup` holds Catalog write ownership throughout the operation, including normal
recovery on open and publication. Other writers get locked/open_read_only. Readers see
writer_active. Within the process, T-040 pauses new commits, waits for active ones to finish,
opens lightweight ZIP sources and copies userdata via the SQLite Backup API under a write
reservation. Once the pause ends, commits proceed alongside ZIP copying. During the pause the
application parses neither ZIPs nor their central directories. It later obtains the revision
and manifest SHA from the retained handle without consulting the index or the former file
name. It checks size and file identity after reading the handle. If too many sources need
retaining or too few handles are available, the T-038 fallback pauses commits for the entire
copy and reports am.backup.epoch_unavailable as information. RAII releases the pause on every
exit.

The initial limit of `backup_epoch_source_limit_hypothesis = 100000` sources is the highest
point tested in M-1 T-040 (SSD/NTFS). It imposes no format limit. A system with fewer
available handles falls back sooner. The measurements of pause duration and memory in
nfr_measurement_plan.md can be repeated to revise the limit without changing the backup
format.

A backup includes the exact `am-library.toml`, active ZIPs, ZIPs in the trash by default and
`userdata.sqlite`. All paths start with `library/`. Active Assets use
`assets/<last two hex digits of AssetID>/<AssetID>.zip` and the trash uses
`trash/<AssetID>.zip`. Exclude the index, state, queue, locks, logs and temporary files.
`--no-trash` excludes the trash and records that choice. Sort assets deterministically by
placement, then AssetID.

Read each ZIP byte for byte through the retained AssetSnapshot. Compute SHA-256 during
copying, then close and reread the file to check SHA and size. Copy SQLite only through the
Online Backup API from a live connection, including committed WAL pages. Check integrity_check
and user_version on the closed copy. Writers MUST NOT copy live main/WAL files through the
filesystem.

By default the source skips V4 (decision B-2). `--verify-source` enables V1–V4 on the same
retained snapshot. Each assets[] entry has a source_check value.

| Value | Meaning | Command exit code |
|---|---|---|
| not_checked | Only snapshot opening and copy fidelity checked | 0 |
| passed | All verifiable levels and streams passed | 0 |
| partial | Newer minor version or limited verification. Includes source_check_code | 0 |
| failed | Known source damage. Includes source_check_code | 3 |

Preserve damaged payloads **byte for byte** to avoid losing intact streams. Report warning
am.backup.source_damaged and keep completeness at complete. If a snapshot cannot be opened or a ZIP
cannot be read, omit the Asset, record the code in failed[], set completeness=partial and
reason=unreadable_assets, and exit with 3. Configuration or userdata errors, destination write
failures, memory exhaustion and cancellation stop the operation without publication.

## Publication and cleanup

The destination MUST be an existing local directory. The destination MUST NOT contain the
library or lie inside it. Compare canonical paths including parents. The last component MUST
NOT be a link. UNC and remote destinations are prohibited. Before creating files, check the
combined size of ZIPs, configuration and userdata pages, available space and the filesystem's
file size limit.

Before opening databases for writing or starting the copy, probe publication on the target
filesystem. Rename a private empty directory without replacement, then immediately remove it
and its wrapper. For restore, run the probe beside the target before the content pass. If the
primitive is unavailable, report am.backup.target_unsupported with
cause=am.storage.publish_unsupported and errno, then exit with 4. POSIX directories use
neither plain rename nor a check followed by rename. The link fallback for files stays
unchanged. A later failure also removes the private temporary directory. On Linux the
application's storage_read_only refusal takes precedence when library writes are prohibited.
WSL drvfs is unsupported as a backup or restore destination (observed renameat2 → EINVAL and
directory link → EPERM).

Positive tests skip only on an unsupported result from this same probe, with errno in the
reason. Early refusal and data integrity tests run without SKIP. CI does not allow these
skips. Keep tests/ci_allowed_skips.json unchanged. On ext4 in the regular linux-cli job,
positive cases MUST run or check_skips fails. This is a local exception for criterion 3 under
T-038 decision B-3.

Write to `.am-backup-<UUID>.partial`. Write the manifest last and run content before
publication. A single publish_no_replace renames the directory to
`am-backup-<LibraryID>-YYYYMMDDTHHMMSSZ`, with suffixes `-2`…`-99` on collision. Never replace
existing entries. Late cancellation after publication leaves the result in place. Before
publication, normal failure removes the temporary directory and a killed process leaves a
private orphan. Earlier backups remain unchanged.

Clean up only directories named exactly `.am-backup-<UUID>.partial`, with no links or reparse
points inside and older than 24 hours (hypothesis). A retained directory handle (Windows) or
directory flock (Linux) protects active writes without a marker file inside the backup.
Refresh the timestamp and release the lease before publication. Keep young directories,
unknown names and published backups. There is no retention policy. Question 43, encryption,
incremental backups, network support and extended remain open.

Append one code=backup row to op_log with LibraryID, Asset count, completeness and outcome.
Only detail_json contains the destination. Catalog handles session markers and normal recovery
on open as usual.

## Verifying an untrusted backup

The manifest limit is 64 MiB (hypothesis). The schema is closed. Before opening listed data,
reject duplicate keys or AssetIDs, invalid paths, placements or UUIDs, absolute paths,
traversal via .., links and reparse points. Sizes are exact canonical uint64 strings. The
revision is an exact uint64 integer. Never convert through double.

| Level | Cumulative checks |
|---|---|
| copied | Schema, presence and size of all listed files. Warn about extra files |
| structure | ZIP V1 and readable manifest.json with matching ID/revision. Check userdata integrity_check, user_version and structure, TOML and LibraryID |
| content (default) | SHA-256 of all listed files |
| trial | Content, restore of available data to an explicitly specified empty or absent work directory, full verify and removal of the temporary library |

Never restore extra files. In particular, open the SQLite snapshot as immutable so unlisted
WAL/journal files are ignored. Keep the backup read-only. Trial reports source_check=failed as
known source damage (exit 3) and an unexpected failure as a verification error (1). A partial
backup that passes returns 3. An inability to read returns 4. mode=extended remains
unsupported.

## Full restore

Run content before writing. A partial backup requires --allow-partial. List unrestored Assets
in the result. The new library keeps its LibraryID and exact TOML bytes. The destination MUST
be absent or empty. There is no merge. Create the new library in `.am-restore-<UUID>` under
the same parent. Accept each ZIP through a separate AssetRepository::restore_backup operation
checking V1–V3, both hashes, ID, revision and size. Keep the usual add-ready checks. Use the
standard repository operation for trash placement without changing ZIP bytes. After closing
connections, restore userdata via the SQLite API. Recreate state and rebuild the index in full
with rebuild_required=false. Publish the directory with one publish_no_replace. Never replace
a nonempty destination.

The Linux storage_read_only policy stays unchanged. Write tests use request-local capabilities
without application flags, mounts or classifier changes.

## Selective restore (T-039)

`restore-assets` and `restore-userdata` operate on an existing library under the write owner.
Before planning, check only the requested files at content level (T-113). Check the entire
backup manifest. The plan lists every action and conflict. Any unresolved conflict blocks
writes. `--dry-run` returns the plan without applying it. A different LibraryID requires
`--allow-other-library`. The registry marks both commands modify/dangerous.

Classify Assets by AssetID and both hashes (ZIP and manifest.json) as absent, identical or
conflict. For conflicts show both revisions, manifest hashes, sizes, locations and
target_newer. The default requires a decision. skip keeps the target. replace requires --yes.
copy creates an independent Asset at revision 1 with a new AssetID (T-021). The repository
rechecks the expected revision, manifest SHA and location before replacement. For replace,
keep the target's current location. For absent, use the location in the backup. Users SHOULD
make a backup before replace because confirmed replacement of a readable target discards the
old ZIP.

AssetRepository commits each ZIP separately. The batch is not atomic. The result and the
restore_backup entry in op_log show actions and outcomes. Retrying absent or replace
classifies an already restored ZIP as identical. Each explicit retry of copy creates another
independent copy (B-3). The index's manifest_json already contains T-021 provenance.
existing_copies lists copies found and comes with the informational message
am.backup.copy_exists. The index schema stays unchanged. The source MUST pass V1–V3. Skip
Assets that fail with asset_damaged. Known damage limited to the payload allows byte-for-byte
restore with an explicit warning.

An unreadable target is a conflict marked `current_unreadable` with null revision and manifest
SHA. If the OS can read its bytes, the plan supplies whole-file size and SHA and offers
`replace`, `skip` and `copy`. `replace --yes` rechecks size, mtime and whole-file SHA under
AssetLock without opening the damaged ZIP. The target remains in its current assets/trash
location. Preserve the damaged bytes in `.am/damaged/<AssetID>.<OpID>.zip`. Try a hard link
first. Only an explicit unsupported-link error permits a flushed, verified copy. The plan's
`preserve` gives the expected method. The result reports the actual method. If the OS cannot
read the bytes, replacement fails with `am.backup.current_unreadable` and exit 4 before
writing an Asset. Replacements with readable manifests keep the revision and manifest SHA
checks and discard the previous ZIP.

The replacement is the backup ZIP byte for byte, with the backup revision even
when it is lower. ZIP history is unchanged. The local operation log records
`asset.preserved_unreadable` before verified publication and idempotent
`asset.replaced_unreadable` on completion, including old whole-file evidence,
new revision, preservation method and relative path. The preliminary record
retains the method across a process failure without changing the state schema.
The result includes `result: replaced`, `replaced_unreadable: true`, and `preserved`.

Recovery rolls back prepared attempts. Verified attempts complete only if the temporary or new
file and the whole-file base match the recorded evidence. The new SHA identifies an already
replaced target. Rollback removes a preserved duplicate only while the target still holds the
old bytes. Indexing and backup exclude preserved files. Verification and diagnostics report
aggregate counts and bytes. Diagnostics redact preserved file names. The owner removes these
files manually after inspection. There is no automatic retention or cleanup command.

Full restore-backup checks V1–V3 on all Assets before creating a temporary library. The rules
for accepting losses appear below. Trial uses the internal restore path for a verified backup
without repeating the content pass. It hashes each listed file exactly once on the backup side
and still rereads the new library.

Opening a v1 target for writing creates a restore point and migrates it even for
a dry run. A dry run applies no planned changes to Assets or user rows.

Merge userdata by primary key and keep rows found only in the target. Schema versions MUST
match. Select all tables by default. --table restricts selection and the plan adds missing
parents automatically. Insert absent rows, leave identical rows unchanged and require keep or
backup for conflicts. The backup choice requires --yes and uses UPDATE on non-key columns
only. Never use INSERT OR REPLACE or DELETE+INSERT because of ON DELETE CASCADE. A secondary
UNIQUE collision gives key_collision and exit 3. Perform the merge in one transaction. Run
foreign_key_check before COMMIT and roll back the entire transaction on failure. Append one
restore_userdata row to op_log.

The attention_marks table uses asset_id as its primary key and supports --table,
keep and backup. Skip marks when LibraryIDs differ, even with --allow-other-library.
For a new copy identity, skip marks even within one library. Report not_transferred
with reason other_library or copy_identity respectively, without note text.
These rows do not contribute to decisions_not_transferred.

--with-userdata limits rows to restored or identical Assets. Transfer relations only when both
endpoints exist in the target. For copy, collection_items receives the new AssetID. Relations
and analyzer decisions do not transfer to an independent copy. Report decisions as
not_transferred with reason copy_identity and an informational row count. This alone leaves
exit code 0 unchanged (T-039 decision B-2).

Skip foreign files in assets/trash with warning foreign_file. If all Assets were copied, this
warning leaves the successful backup exit code unchanged. Retention and question 43 remain
open.

## Damage after backup creation (T-113, ADR-0030)

The on-disk format remains backup.v1. The fields below belong to the operation result.
Manifest completeness describes the backup at creation. Verification continues after a local
failure. The copied level checks presence and size. The structure level reads the structure.
The content level also checks both SHA-256 hashes and whether the Asset passes V1–V3 for
restore.

| reason | Observation |
|---|---|
| `missing` | File absent |
| `size_mismatch` | Size differs from the recorded value |
| `hash_mismatch` | SHA-256 mismatch for the ZIP or its manifest |
| `unreadable` | Cannot read the file or its structure |
| `source_damaged` | Bytes match the backup but the Asset failed structural validation |

For a damaged backup, verify-backup returns exit 1, `verified=false`, the first error in
`message_id` and `detail`, a `damaged_assets` list with `asset_id`, `message_id` and `reason`,
and the `config_damaged` and `userdata_damaged` flags. Trial creates no library in this case.
CLI results stay unchanged for healthy backups, partial backups and damage confined to the
source. Known payload damage with a valid structure allows exact restore with a warning.

An invalid manifest, loss of directory or manifest access, cancellation, memory exhaustion or
failure to write the private SQLite snapshot stops the operation. A new library requires valid
TOML. Each permission below is independent.

| Condition | Consent | Result |
|---|---|---|
| Manifest says partial | `--allow-partial` | Original `failed` list |
| Damaged ZIPs | `--skip-damaged` | `skipped_damaged`, exit 3. Without consent, `am.backup.asset_damaged` and the complete list of losses |
| Damaged database | `--without-userdata` | Empty database, exit 3. With a healthy database, argument error and exit 2 |

If backup damage removes the last usable ZIP, do not publish a new library. The previous
behavior still applies when all damage is source_damaged. A healthy database keeps rows for
skipped Assets. Restoring the same AssetID from another backup preserves collection
membership. A change in losses invalidates the plan approved in the window. If a ZIP changes
after verification, the repository refuses publication. The operation reports the AssetID and
removes the temporary library.

For restore-assets, check path components for selected ZIPs without traversing other
directories. `--all` selects every ZIP. TOML is unnecessary. Without `--with-userdata`, leave
the database closed and warn about a missing file or size mismatch based on file metadata.
With `--with-userdata` or for restore-userdata, a healthy database is required.
Restore-userdata reads no ZIPs. The repository still checks both SHA-256 hashes of the bytes
it publishes.

## Job and schedule (T-040)

`library.backup` runs under the existing jobs run owner and uses its repository. Parameters
are to, include_trash, verify_source and scheduled. Request the destination drive via
ResourceRequest. Pausing or stopping removes the private staging directory. Resuming starts a
new epoch. Cancellation ends the job as cancelled.

Before atomic publication, save result_json with a single checkpoint key containing
kind=backup.publish, phase=prepared, target name, manifest SHA and size, and the result. Set
phase to published immediately after publication. The preliminary record covers crashes
between publication and acknowledgment. A retry checks the manifest and content of the
published backup and returns the previous result without publishing again. The final result
replaces the checkpoint. On retry before publication, remove only the job's own
`.am-backup-<JobID>.partial` under a verified directory lease. Other orphans keep the T-038
age rule.

The schedule occupies one state.backup_schedule row outside the committed backup data. Jobs
run checks the due time at startup and after each completed job. It queues one scheduled job
without accumulating missed intervals or duplicating an unfinished job. A destination error
appears in show. Failed attempts also start the next interval to prevent a retry loop. A
manual retry of the same scheduled job counts by attempt number. It updates the start time and
a new success clears the earlier error code. Polling a recorded completion again leaves the
success or failure time unchanged.
`last_success` stores the time of the last complete backup without source errors. Publication
with omissions (`partial`) keeps the previous `last_success` and updates `last_failure` and
`last_error` with code `am.backup.partial`. The same rule applies to a complete backup with
`source_check=failed`, using code `am.backup.source_damaged`. In both cases the job retains
state `succeeded` and command exit code 3.

In `backup-schedule show`, `last_completeness` gives `complete` or `partial` from the latest
job result. `last_outcome` reports the job state, refined to `partial` for omissions or
`source_damaged` for a complete backup with a source error. Missing data give `null` in the
corresponding field. For older results without completeness, success requires `succeeded` and
a zero command exit code. If the code is absent, use the state alone.

A restored library gets a fresh state database at the current version (see
[versioning.md](versioning.md)) without a schedule. The application creates no background
service, OS tasks or retention policy. op_log.backup records job_id, scheduled and pause
duration. The destination path stays in detail only. After confirming publication on retry,
set `epoch.pause_complete=true`. If a crash interrupted saving the final measurement, the
result and new log record show `epoch.pause_ns=null`.
