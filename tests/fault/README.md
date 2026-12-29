# Fault tests (T-036)

The internal matrix is `docs/plan/fault_matrix.md`. These checks extend existing kill, space
and recovery tests. The published T-034/T-035 corpora stay unchanged.

`FaultState.*` checks state recreation, historical reason/time in info, damaged page reads,
rollback and orphan policies. Opening after a clean session stays inexpensive. `FaultSqlite.*`
uses a test VFS that delegates all operations to the real SQLite engine except the selected
xWrite → SQLITE_FULL. `FaultProcess.*` kills a child with TerminateProcess/SIGKILL, bypassing
destructors. Each applicable point runs three times. After normal recovery,
`run_fault_process.py` and `run_fault_unit.py` use index_snapshot from T-035 to compare all
logical tables and FTS against a rebuild, including ZIP mtime and rebuild_required.

The internal create_sink hooks for export and diagnostics allow injection only in tests. They
are inaccessible through am, the environment, configuration and plugins. All temporary data
stay under .cache/. Test volume limits, wait timeouts and filler sizes are hypotheses for
guarding test runs.

## Small NTFS volume for manual use by the owner only

The test operator does not request UAC elevation or run Create/Remove as administrator. The
owner opens **PowerShell as administrator** and runs these commands from the project root.

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/test_volume/small_volume.ps1 -Create
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/test_volume/small_volume.ps1 -Status
$env:AM_SMALL_VOLUME = Join-Path (Get-Location) '.cache/small-volume/mnt'
ctest --test-dir build/win-cli -L small_volume --output-on-failure
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/test_volume/small_volume.ps1 -Remove
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/test_volume/small_volume.ps1 -Status
Remove-Item Env:AM_SMALL_VOLUME
```

`-ExecutionPolicy Bypass` applies only to the PowerShell process being started. It leaves
system execution policy unchanged. The owner might need to specify it explicitly if .ps1
execution is blocked. Hyper-V/New-VHD support is unnecessary. Built-in DiskPart creates the
VHDX and Storage cmdlets attach it without a drive letter and mount it in a project folder.
The size is 64 MiB (hypothesis). An owner.json record binds operations to the exact file and
folder. The script never formats or removes an unknown image. Remove first removes the access
path, then detaches the image and deletes only the known file and empty folder. It never
recursively deletes folder contents.

Repeating Create reuses the image. Repeating Remove with no image succeeds. If creation stops
before owner.json is written, the owner needs to inspect the unknown image manually. The
script will not assume that formatting it is safe.

Without AM_SMALL_VOLUME the Windows test returns SKIP 77 with a reason. The real classifier
stays unchanged and reports its result separately. Library tests use injected capabilities and
real files.

## WSL / Linux

Use a small tmpfs only in a separate mount namespace via
`unshare --user --map-root-user --mount`, without sudo or global mount changes. If the
namespace or mount is unavailable, return SKIP 77 with a reason. R runs at unit level with
injected capabilities and leaves read_only_default unchanged. The namespace and mount
disappear on process exit. The `periodic;small_volume` label excludes these checks from
regular runs.

After building, run `ctest --preset linux-cli -L small_volume --output-on-failure`. A separate
step of the existing linux-cli job runs the same label without adding CI jobs. The driver
checks unshare, mounts a 32 MiB tmpfs only in the child namespace and unmounts it in finally.
If unavailable, it reports an explicit SKIP. The Windows driver never attaches the volume or
elevates privileges itself.

The eight R scenarios cover change space estimation, an actual interrupted change write, full
export, temporary ZIP creation during import, index SQLITE_FULL, diagnostics, best-effort
application logging and writing the init configuration. Each ends by checking committed data
and comparing the complete index after sync with a rebuild. The actual classifier result
appears separately. Test capabilities leave Linux read_only_default unchanged.

On NTFS mounted through a folder, DiagnosticExportFull checks explicit am.diag.local_only and
data integrity, marking R as NOT_APPLICABLE. On NTFS, InitConfigurationFull accepts a clean
insufficient_space failure or a fully valid library because a small TOML file can occupy no
clusters. See init_configuration_outcome. Both checks still require ENOSPC on tmpfs. The
driver runs all cases and prints a passed / not_applicable / failed summary. Details go to
summary.json in the run directory. Each case directory is removed even on failure, including a
timeout before XML appears. Logs and XML remain on the main drive. The Windows driver leaves
the owner's volume attached.

K scenarios run three times per point. Three independent libraries can run concurrently (a
hypothesis about runner parallelism). Steps within one library always run sequentially. The
oracle retains the verified SHA of the new revision through the second recovery kill. Removing
an already processed journal row cannot turn that revision back into the old one.

These tests exclude power loss and controller durability. After replace, a derived index
failure leaves the committed ZIP in place. The warning keeps insufficient_space as its cause.
The tests check recovery after space is freed (clarification O-3 for B-6).
