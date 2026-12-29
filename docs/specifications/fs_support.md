# Filesystem mode matrix (ADR-0031 item 4)

MUST means required, MUST NOT means prohibited, SHOULD means recommended and MAY means permitted.

**Version 0.2 (2026-11-12).** The NTFS tests in S5/S5+ ran on an internal drive in T-009. Those tests covered no other filesystems or media.

**v0.2** separates NTFS by volume type. The `full` mode applies only to fixed drives (`DRIVE_FIXED`). Removable media and RAM disks provisionally use `read_only_default` (T-010 review item 3, fixed in T-011).

This document defines `StorageCapabilities` by filesystem (ADR-0031 item 3). Use **the table** to select capabilities. A create/rename probe when opening a library checks only write permission (§14.5.12).

## 1. Properties under test

Test each property separately (ADR-0031, §14.5.3).

| Property | Meaning | Evidence |
|---|---|---|
| Atomic visibility | Anyone opening a file by name sees either the entire old ZIP or the entire new ZIP, with no intermediate state | A concurrent observer checks CRC and SHA-256 for every entry during replacement. Each read matches one expected version byte for byte |
| Recoverability | After process termination at any point in the ADR-0006 commit protocol, `recover()` restores the old or new verified Asset version and leaves the journal and `.am-tmp` empty | Kill tests use `TerminateProcess` without destructors at 10 points, 3 runs each |
| Durability | An acknowledged commit survives power loss or controller and cache failure | Only a power loss test can establish this. Without one, the highest rating is `assumed` |
| Reader snapshots (ADR-0025) | A reader already open can finish reading the old version after replacement | Keep a handle open with `FILE_SHARE_DELETE` during replacement |
| Asset locking | An interprocess lock on `.am/locks/<AssetID>.lock` excludes concurrent writers. The OS releases it on process exit | Acquire a lock in another process, then kill that process |

The `durability` rating is `verified` after a successful power loss test. It is `assumed` when the protocol flushes to disk (`FlushFileBuffers`, SQLite `synchronous=FULL`, `MOVEFILE_WRITE_THROUGH` or directory `fsync`) but power loss remains untested. `unknown` means no tests ran.

## 2. Modes

| Mode | Meaning |
|---|---|
| `full` | Writes allowed under the full ADR-0006 commit protocol |
| `write_with_limits` | Writes allowed with documented limits, such as a file size cap or generations in place of replacement while readers are open |
| `read_only_default` | Open the library read-only by default (`LibraryMode::read_only`). Allow writes only after the configuration is marked verified |

## 3. Matrix

| Filesystem | Mode | `posix_rename` | `replace_file` | `locks_reliable` | `durability` | `max_file_size` | Test status |
|---|---|---|---|---|---|---|---|
| **NTFS, fixed local drive** (`DRIVE_FIXED`) | `full` | yes | yes (unused) | yes | `assumed` | no limit | S5/S5+ (NTFS) in T-009, see §4 |
| NTFS, removable drive (`DRIVE_REMOVABLE`) or RAM disk | `read_only_default` (provisional) | — | — | — | `unknown` | no limit | Untested. Removal during commit and USB drive write caches require separate tests |
| ext4 | `read_only_default` (provisional) | — | — | — | `unknown` | — | Untested at the time of the matrix. The POSIX branch of `commit_zip` had been written but had yet to be built on Linux |
| exFAT | `read_only_default` (provisional) | — | — | — | `unknown` | — | Untested |
| FAT32 | `read_only_default` (provisional) | — | — | — | `unknown` | 4 GiB − 1 | Untested |
| XFS, Btrfs | `read_only_default` (provisional) | — | — | — | `unknown` | — | Untested |
| SMB, NFS | `read_only_default` | — | — | — | `unknown` | — | Untested. Network filesystems default to read-only under ADR-0031 item 4. Keep SQLite WAL off them |

A **provisional mode** disables writes by default until testing. This conservative default implies no conclusion about the filesystem. Review each row after its own S5/S5+ tests. The first planned test was ext4 with Linux CI (T-005).

A dash (—) means the value is unset. `StorageCapabilities` reports it as unknown.

## 4. NTFS results from T-009

**Environment.** Windows 10 Pro build 19045, NTFS on local volume `D:\`, MSVC 14.44 and Windows SDK 10.0.26100.0. Test libraries were in `.cache/commit-tests/` on that volume. The reviewer repeated the original measurements during acceptance (logs `.cache/mgr_t009_*.log`).

**Replacement.** Use `SetFileInformationByHandle(FileRenameInfoEx)` with `FILE_RENAME_FLAG_POSIX_SEMANTICS | FILE_RENAME_FLAG_REPLACE_IF_EXISTS` on the same handle used to hash and verify the temporary file. The handle shares only read and delete access, preventing writes between verification and rename. The `MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)` fallback is allowed only for an unsupported operation (`ERROR_INVALID_PARAMETER`, `ERROR_NOT_SUPPORTED`, `ERROR_INVALID_FUNCTION`). After fallback, check the target's whole-file SHA-256. The protocol uses neither `ReplaceFileW` nor `.am-bak` backups.

| Property | Result | Evidence |
|---|---|---|
| Atomic visibility | **Confirmed experimentally** | Over three replacements with different versions, the observer took 577 readings in the CLI run and 441 offline. Intermediate, missing or damaged ZIPs totaled 0 |
| Recoverability | **Confirmed** for process termination | 10 points × 3 repetitions per full run. Before recording `verified`, roll back to the old target. Afterwards, complete the commit to the new target (T-009 outcomes). Whole-file SHA-256 detects substitution of the temporary file or target after a crash |
| Durability | **`assumed`** | `FlushFileBuffers` on the temporary file and SQLite WAL with `synchronous=FULL`. Power loss and controller cache failures remain untested |
| Reader snapshots | **Confirmed** with `FILE_SHARE_DELETE` | A handle opened with `FILE_SHARE_DELETE` reads all old entries with correct CRC and SHA-256. New opens see the new version, even after a kill immediately after replacement. A reader **without** `FILE_SHARE_DELETE` blocks replacement with `am.commit.replace_failed`. Rollback keeps the old file intact |
| Asset locking | **Confirmed** | `LockFileEx` from another process gives `am.commit.locked`. The OS releases the lock when the holding process is killed |

**Reader requirement.** All code opening live library ZIPs MUST use `FILE_SHARE_DELETE` (`asset_zip::file_source(path, true)`). Otherwise it blocks commits. This is part of the `AssetRepository`/`AssetSnapshot` contract.

**Cost (measurement only, O-17).** Committing and verifying 1 GiB of zeros took about 31 s with a peak working set of about 15 MB. The extra whole-file SHA-256 pass was measured only on a compressed ZIP of about 1 MB. This cannot predict performance on large incompressible files. Measurements on incompressible data are planned (`docs/architecture/nfr_measurement_plan.md`).

The **free space reserve** of `max(⌈5 %⌉, 256 MiB)` based on estimated size remains a hypothesis (O-17).

## 5. Open filesystem questions

Under T-041, unreadable targets are preserved under `.am/damaged/` before replacement.
Hardlinks are attempted on the same volume. Only EXDEV, EPERM, ENOTSUP (POSIX)
or ERROR_NOT_SAME_DEVICE, ERROR_INVALID_FUNCTION, ERROR_NOT_SUPPORTED (Windows)
permit a copy fallback. Other errors fail explicitly. The fallback writes a
`.partial`, flushes it, publishes without replacement and checks size/whole-file
SHA-256. POSIX also flushes the directory. ENOSPC leaves the target unchanged
and removes the partial copy. The actual method is recorded in the local log.
Rollback removes a duplicate only if the target still has the old whole-file
evidence. Otherwise the preserved bytes remain for manual inspection.

- **NTFS.** A power loss test is needed to raise `durability` to `verified`. Third-party readers such as antivirus software, Explorer or indexers can open files without `FILE_SHARE_DELETE`. Such a handle on the target blocks replacement and triggers rollback; its frequency in practice is unknown. A handle on our own just written temporary file was observed under load on 2026-12-29: opening and cleaning it up now wait up to two seconds, after which the commit fails and the journal entry waits for recovery.
- **ext4.** Test `rename` with directory `fsync`, process termination and power loss (Linux CLI, T-005).
- **exFAT, FAT32.** Is replacement atomic with a reader open? If it is not, do we need generations (ADR-0025, S5+)? Check the FAT32 file size limit before committing.
- **SMB, NFS.** Replacement, locks and disconnections need testing. Use read-only mode until the configuration is verified.

## 6. Clarifications from T-054

**Publication without replacement and directory durability.** All outputs from `application` and `services` go through a single function, `storage::fs::publish_no_replace`. These include Asset creation and extraction, diagnostic exports, import plans, `am analyze` reports, exports, backups and restores. POSIX flushes the directory after rename. If the rename succeeds but the flush fails, publication still succeeds. All file bytes were flushed before rename. Only the durability of the directory entry remains uncertain. The caller returns success with warning `am.storage.publish_not_durable`. Previously a failure here made retries under the `fail` policy collide with an already published file. Windows uses `MOVEFILE_WRITE_THROUGH` without a separate directory flush.

**Retained handles and backup on WSL drvfs.** On drvfs, `fstat` on an open descriptor follows the file name. After replacement it reports the new size. After a rename it gives `ENOENT` even though `pread` reads the old bytes (T-040). A retained descriptor cannot prove identity. At the start of a backup epoch, a probe in `.am/.am-tmp/` replaces a file by name with its descriptor open, then checks the descriptor's identity. If that identity changes or the probe fails, the epoch uses `owner_lock`. Commits stay paused until all Assets have been copied. The report shows `epoch.mode = owner_lock` and warning `am.backup.owner_lock_mode`. NTFS and ext4 keep `retained_sources`. Always remove the probe files.

**Opening a descriptor during replacement on WSL drvfs (T-054 item 7).** Repeated runs reproduced a sporadic `CommitProtocol.ConcurrentReaders` failure on drvfs (T-047). With `--repeat until-fail:200` it failed on run 9, then on runs 22 and 75 in later attempts, with about 100 reader observations per run. At open, the descriptor reported 4431 bytes (version 0) but returned data from the next version, length 4437. The EOCD signature was at offset 4415 = 4437 − 22. A descriptor opened during rename got the old size and new contents. The reader gets the length from the descriptor (`lseek(SEEK_END)`) without reopening by name. The commit protocol replaces the file in one rename. The test passed in all three Windows runs on NTFS and in CI on ext4. The behavior is specific to drvfs. Sequential replacement with an open descriptor keeps the old bytes on drvfs, so stepping through cannot reproduce the race. A deterministic signal is that `fstat` on a retained descriptor follows the name, as described above. POSIX uses this probe to skip the test. It skipped 200 of 200 runs on drvfs. On ext4 the probe does not trigger and the test runs. Reading a drvfs library (a Windows folder from WSL) during a commit can fail at open with `am.zip.invalid_structure`. Reopening sees a complete version. Use a native filesystem for supported access (NTFS from Windows, ext4 from Linux).

## 7. Directory flushes and limits of the guarantees (T-078, 2026-12-14)

**POSIX flush rule.** Every creation, rename or removal in the library tree requires `fsync` on each directory where a name changed. After `mkdir`, also flush the new directory's parent. Flushes are part of each commit journal step. The journal MUST NOT advance (`committed`, `indexed` or row removal) until all flushes for the step succeed. If `recover` finds the file already renamed, it repeats the flush before advancing. Output files follow §6 and return success with warning `am.storage.publish_not_durable`.

**Windows (NTFS).** No separate directory flush. Rename by handle and use `MOVEFILE_WRITE_THROUGH` on the fallback path (§4). Durability is `assumed`.

**Asset creation** MUST publish without replacement. If the name is taken, creation fails with `am.commit.target_exists` and preserves both files.

**Asset update.** Before and after a name-based rename, compare the file identity (`st_dev`/`st_ino` or the volume file identifier) with that of the verified handle.

**Limits of the guarantees.** The protocol covers process failures and participants that honor application locks. Only the write owner writes to the library tree (ADR-0031). Two cases fall outside these guarantees.
- An external process substitutes the target or temporary file between the last identity check and the system call.
- On POSIX an external program reads a library file without `flock`. Orphan cleanup can remove that file. Application readers and writers (`asset_zip::file_source`/`file_sink`) hold a shared `flock`.
