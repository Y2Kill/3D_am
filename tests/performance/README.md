# Synthetic catalog scale measurements (K-112)

These tools collect data for the [measurement plan](../../docs/architecture/nfr_measurement_plan.md).
`run_scale.py --operations version,info,list,sync` selects operations; the default remains all six (`version,info,list,sync,verify,rebuild`), and omitted operations are recorded as `not_requested`.
They set no performance thresholds. K-112 remains partial: search, filtering, GUI first results,
GUI memory and cold OS caches are not measured yet.

## Build and generate

The CLI test configuration builds `am_gen_library` alongside `am`. No new dependencies are needed.
Use a Release or RelWithDebInfo CLI build for published measurements. Keep generated libraries,
source scratch files and build caches under the project's `.cache/perf/`; never commit them.

```text
am_gen_library --out .cache/perf/example --count 100 --seed 1 --json
am_gen_library --out .cache/perf/example --count 100 --seed 1 --plan-only --json
```

Options: `--out DIR`, `--count N` (1..250000), `--seed S` (uint64, default 1),
`--trash-fraction F` (0..1, up to six decimal places, default 0.01),
`--content-scale K` (positive integer, default 1), `--plan-only`, `--json`,
`--assume-capabilities`, and the test interruption option `--stop-after K`.
The task's scale starts at 100; smaller counts support targeted local checks.

Each asset is written through public `Catalog::create`; trash uses `Catalog::trash`.
ZIP commits, validation and synchronization are enabled throughout.
The generator stores semantic parameters in `DIR.gen.json`, checks them before opening the library,
and refuses mismatches without modifying the library or descriptor. A nonempty unmarked directory
is refused. A matching rerun creates only missing assets and completes planned trash moves.
`DIR.sources/` contains reusable synthetic source files outside the library; it is not measured as
library disk usage. Resume requires the same count, seed, fraction and content scale.

On Linux/WSL use `--assume-capabilities` for synthetic generation. It injects the existing test
capabilities; output always records `assume_capabilities` explicitly. Published Windows results use
a verified fixed NTFS volume without this override. The production `am` CLI has no such override.

## Deterministic logical plan

Plan version 1 uses splitmix64 with unsigned 64-bit arithmetic and explicit rejection mapping
`threshold = (0-n) % n; accept x >= threshold; x % n`. Each zero-based asset index has its own
stream, initialized by `seed XOR ((index+1)*0xd1342543de82ef95)`. UUID bytes consume the low byte
of successive outputs, with RFC UUIDv4 version and variant bits set. Increasing count preserves
all earlier assets. The trash flag changes at each increment of `floor((index+1)*fraction)`.

The canonical plan is compact UTF-8 JSON, in the explicitly constructed insertion order in
`Asset::canonical()`, followed by LF for each asset. Keys: `asset_id`, `op_id`, `input_id`,
`metadata`, `trash`, `files`; each file has `path`, `file_id`, integer `size`, and lowercase
`sha256`. JSON whitespace and escaping follow the existing ordered JSON library.
The SHA-256 for seed 1 / count 100 / default fraction and scale is:

```text
ff6dad951f904b063f1388ad1fa39b3c0764bfb75ec26af3b4ddf6ab5f23f767
```

`--plan-only` performs no writes and additionally returns each asset's canonical SHA-256.
System timestamps, library UUID, physical ZIP bytes and the service `trash` operation ID in
`op_log` are excluded from logical determinism (owner decision V-3). Creation/history operation
IDs, input/file/asset IDs, metadata, paths, payloads and trash selection are deterministic.
Payloads have a unique little-endian `(seed,index,file_index)` prefix, followed by stream bytes.

File count uses a small-skew discrete distribution (1..50, median 4). File sizes default to
64..16384 bytes. Tags use a 500-word integer harmonic CDF (Zipf), categories use 100 paths,
and metadata includes Latin, Cyrillic, CJK, spaces and punctuation. Payload extensions describe
synthetic bytes, not valid model/image files. Previews and custom_values are omitted because
public repository operations for them are not yet available.

## Run measurements

```text
python -I tests/performance/run_scale.py --am BUILD/bin/am.exe --generator BUILD/bin/am_gen_library.exe --root .cache/perf/run-unique --storage nvme-ssd --build-type Release --output tests/performance/results/YYYY-MM-DD-windows-release-nvme.json
```

Use a fresh root for every published run. Counts default to 100, 1000, 10000, 50000, 100000,
250000; `--counts` selects an ascending subset. Mandatory first-run counts are 100/1000/10000.
For each larger volume, the generator rate at 10000 estimates its generation time; a value over
3 hours causes an explicit unmeasured entry, never an unapproved long generation.
`--repeat` defaults to 5 (total runs). `--seed` defaults to 1.
The storage label is supplied by the operator (`nvme-ssd`, `sata-ssd`, `hdd`, etc.); it is never
guessed. Filesystem, CPU, logical cores, physical RAM and OS version are read without collecting
hostname, username or serial numbers. GPU is null when not detected.

`--library DIR --generation-report FILE --counts N` measures an already generated library using
its generator JSON. This is useful for smoke checks or a resumed measurement; the descriptor must
match the report. Its generation timing describes the supplied generation invocation, not an
invented uninterrupted duration.
Already generated volumes do not need a generation-time estimate or a 10000-asset pilot.
For these volumes, `assume_capabilities` is taken from the supplied generator report.

Operations run as separate processes: `version`, library `info`, `list --json`, unchanged stat
`sync`, quick `verify`, and finally `rebuild`. The first sample of each operation is recorded as
`first_after_generation`; this label does not claim a cold cache. Remaining samples provide
median, nearest-rank P95, minimum and maximum child peak memory. When the P95 rank selects the
maximum, `p95_method` is `maximum_small_sample`. With repeat 1 statistics is null.
Windows reads `PeakWorkingSetSize` with GetProcessMemoryInfo before closing the process handle;
Linux uses the specific child's wait4 ru_maxrss in bytes. Output is spooled to cache files so
large list output neither blocks pipes nor contaminates child memory with parent buffers.
A nonzero exit fails measurement and creates no sample. On Linux, sync/rebuild are explicitly
`not_measured` with reason `storage_read_only` (owner decision V-2); all remaining operations run.

## Result format: am.perf.scale.v1

Results under `results/YYYY-MM-DD-config.json` contain:

- `schema`, UTC `date`, `program` (version, source commit, build_type), `repeat`,
  `environment` (os/os_version/cpu/logical_cores/ram_bytes/gpu/storage/filesystem/assume_capabilities),
  and `cold_cache: "not_measured"`.
- `version_baseline` with seconds and child peak_memory_bytes for startup context.
- `volumes[]`: status, assets, generator parameters, files, trash, plan_sha256,
  generation_seconds, assets_per_second, library_bytes (allocated file storage),
  library_file_bytes (logical file lengths), and operations. Directory-entry storage is excluded.
- Each measured operation has first_after_generation and statistics (or null); each sample has
  seconds and peak_memory_bytes. Unmeasured operations/volumes contain a reason and no invented data.
- estimated_generation_seconds for larger volumes and estimated_250000_generation_seconds after
  the 10000 baseline. Libraries are independent per volume; results are saved incrementally.

No hostname, username, absolute paths, command lines or hardware serial numbers are persisted.
Measurement errors are failures, never performance thresholds.

## Tests

`perf_gen_smoke` runs in normal Windows/Linux CLI testing without SKIP. It checks the plan hash
and prefix, full verification of 100 assets, all unique payloads, metadata/index samples, interrupted
resume, parameter mismatch immutability, result shape/privacy, statistics and child failure.
`ScaleOpen.TwoHundredAssetsCleanOpenAndListReadNoZip` checks clean RW/RO open/list with before_read=0.
After touching one ZIP it first confirms clean open still reads zero, then marks writer_session=open
via the existing public IndexStore API and observes exactly one ZIP read (owner decision V-1).

`perf_scale` is labelled `periodic`; CI explicitly excludes that label. For routine full validation:

```text
tools\build_cli.cmd --ci -LE periodic
tools\build_cli.cmd --offline --ci -LE periodic
tools/build_linux.sh cli --ci -LE periodic
```

A periodic measurement still needs an explicit storage label and an appropriate optimized build;
the CTest registration uses `unspecified` and writes only to `.cache/perf/scale-result.json`.

`operator_notes` optionally records observed execution conditions (for example, operator-reported laptop sleep). These annotations do not alter raw samples; affected wall-clock statistics must be interpreted with that limitation.

## Second measurement: T-025

[The second Windows Release NVMe measurement](results/2026-11-20-windows-release-nvme.json)
was collected on 2026-11-20–21 using source commit `e70c51c`, the same storage class,
and the unchanged runner. All six volumes (100, 1000, 10000, 50000, 100000, 250000)
contain five process samples for each operation. The first sample is separate from
the four-sample warm statistics; cold caches and performance thresholds remain unmeasured.

The first five volumes reuse T-024 ZIPs. `zip_reuse` records matching before/after
SHA-256 fingerprints of all ZIP contents and relative names. `index_upgrade` separately
measures the first writable sync, including the automatic version-2 index rebuild.
Allocated/logical library bytes include the preserved stale index files. For reused
volumes, generation fields retain their original T-024 meaning; they are not new
creation timings. `fresh_generation` records new 10000- and 50000-asset generations.

The fresh 50000 rate estimated 250000 generation at 18667.613 seconds, below the
T-025 six-hour budget. Generation of 250000 actually took 16954.256 seconds; its
volume was then measured with the same five-process protocol. See the
[executor report](../../docs/tasks/T-025-scale-fixes.md) for before/after tables,
per-asset costs, validation and the final read-only compatibility warning fix.
K-112 remains partial.

## Measurement after T-057

[The 2026-12-09 Windows Release NVMe measurement](results/2026-12-09-windows-release-nvme.json)
uses source commit `a9b10fd`, the unchanged runner and the six existing volumes
(descriptors matched their generation reports; no generation for this series).
All six operations were requested. T-057 caches the compiled manifest schema, so
`verify` dropped to 0.11–0.16 and `rebuild` to 0.17–0.27 of the T-025 medians;
other operations stayed within earlier spread. Generation fields are historical.
See section 10 of the [measurement plan](../../docs/architecture/nfr_measurement_plan.md).
K-112 remains partial.

## Reference libraries and Linux to Windows transfer (T-089)

Use only synthetic `query-v1` libraries. Keep the reference on the Linux server
under `~/projects/3d_am/libs/`, outside `work/` (the latter is replaced by
`sync.sh`). Use `query-v1-<count>[-img<fraction>]-s<seed>` with the decimal
fraction passed to `--images`. Keep the default trash fraction of 0.01 and
content scale of 1. The generator runs sequentially, once per reference.
The server's HDD array is slower than the Windows NVMe for durable commits
(about 128 versus 840 assets/min per process in the manager's observation).
Background generation leaves the workstation available. Two independent
generators writing different libraries on the server nearly doubled combined
throughput in that observation.

### Create a reference

Use Python 3.10+ with the standard library and a Release CLI build. Build
`am_gen_library` and, on Linux, the test-only `am_store_check` target.
Set `BIN` to the build's executable directory. Run in the generator's source
checkout. Use the actual generator commit if the checkout has since changed.

```sh
BIN=build/linux-cli/bin
lib="$HOME/projects/3d_am/libs/query-v1-250000-img0.1-s1"
mkdir -p "$HOME/projects/3d_am/libs"
"$BIN/am_gen_library" --out "$lib" --profile query-v1 --count 250000 --seed 1 \
  --images 0.1 --assume-capabilities --json > "$lib.report.json" &&
python3 -I tools/perf/library_transfer.py store "$lib" --report "$lib.report.json" \
  --commit "$(git rev-parse HEAD)" --helper "$BIN/am_store_check"
```

The generator report must come from a completed run with the matching
`<lib>.gen.json`. For a resumed run, use the final report. On Windows, omit
`--assume-capabilities` during generation and replace `--helper ...` with
`--am PATH_TO_AM_EXE` for `store`. Redirect the JSON report from `cmd.exe`.
On Linux the tool invokes the helper with explicit `--assume-capabilities`
for the synthetic writer only. Production Linux storage policy stays in effect.

Close all readers and writers throughout preparation. Run `store` once.
It rounds ZIP mtimes down to 100 ns, checks the exact number of updates in
a normal sync, requires a second sync with every asset unchanged and runs
full verification including trash. It checks the closed index read-only and
rounds the remaining files to the same precision. The sibling
`<lib>.store.json` records UTC creation time, parameters, generator commit,
plan hash, counts, logical bytes, index generation and instance, directories,
and each file's relative path, length, SHA-256 and nanosecond mtime.
The script refuses an existing store manifest. If interrupted during
normalization, discard the unfinished synthetic reference and regenerate
from the same plan if its index is out of sync. Never delete SQLite sidecars
to force a pass. Leave the sealed reference closed, including for searches.
Even a read can create WAL/SHM files. Open only disposable copies.

### Transfer a closed reference

Use trusted SSH endpoints. The server operator runs the network transfer.
`pack` requires the sibling manifest, holds the native writer lock throughout,
refuses WAL/SHM and checks the tree and payloads against the manifest.
The archive contains only the library and its inventory, including empty
directories. Generator sources and the generation descriptor stay on the server.
The binary stream carries a SHA-256 checked JSON header, uncompressed files
in inventory order and an end marker. Hashes detect damage. Use a trusted
source manifest when checking provenance.

Run the pipeline in **cmd.exe**. Windows PowerShell 5.1 can corrupt a binary
pipeline or redirection. Replace `HOST` and the remote checkout path as needed.

```bat
set NAME=query-v1-250000-img0.1-s1
set DEST=.cache\t071\%NAME%
ssh HOST "python3 -I ~/projects/3d_am/work/tools/perf/library_transfer.py pack ~/projects/3d_am/libs/%NAME%" | python -I tools/perf/library_transfer.py unpack "%DEST%"
python -I tools/perf/library_transfer.py verify "%DEST%" "%DEST%.store.json"
```

Alternatively use a new file on each end and allow space for both archive
and unpacked library. On the server:

```sh
python3 -I tools/perf/library_transfer.py pack "$lib" --out "$lib.amstore"
```

On Windows, with the same variables and a **new** destination:

```bat
scp HOST:~/projects/3d_am/libs/%NAME%.amstore .cache\%NAME%.amstore
python -I tools/perf/library_transfer.py unpack "%DEST%" --in .cache\%NAME%.amstore
python -I tools/perf/library_transfer.py verify "%DEST%" "%DEST%.store.json"
```

Stop on any nonzero exit. `unpack` refuses an existing destination or sibling
manifest. It checks each restored file, writes the original manifest alongside
the copy and publishes `am-library.toml` last. A failed transfer leaves
`.transfer-incomplete` in the new directory. Discard partial output and retry
with a fresh name. Always run transfer `verify` **before** opening a copy.
It requires exact size, SHA-256, mtime and tree equality. Opening the copy
can change lock records, databases and timestamps.

### Check the copy

```bat
am library info "%DEST%" --json
am library sync "%DEST%" --json
am library verify "%DEST%" --full --json
```

Expect `databases.index.rebuild_required=false`, `unchanged` equal to all
assets including trash, no updates, additions, missing or skipped assets,
and every asset verified OK. Check `meta.index_generation` and
`meta.index_instance` against the manifest before comparing cursors.

For the 1,000-asset cross-platform check use two verified copies of the
same archive. On Linux record the T-087 queries and errors with
`python3 -I tests/performance/test_library_transfer.py --am PATH_TO_AM --library COPY --root .cache/t089/find --find record`.
Make that output directory available on Windows, then run the same script
with Windows paths and `--find compare`. Each Windows line must end in CRLF
and contain no other CR. Only these separators become LF for byte comparison.
All pages, cursors, error records and exit codes must match. The query suite
uses `tests/cli/compare_find.py` and its 100-page guard. Use the small
library for this check. CTest `perf_library_transfer` covers both transport
modes and refusal cases on each OS.

On the tested WSL project mount (v9fs), stat exposes fractional seconds but
`os.utime` discarded them. The test probes that behavior and requires refusal
of unrepresentable times for both file and stream input. For the WSL-to-Windows
check, run `store` and `pack` in WSL and `unpack` and `verify` with native
Windows Python. WSL can read a separate restored copy for `--find record`.
The ext4-to-NTFS check uses the actual Linux server.

For local measurements use three trials per 10,000-asset plan, seed 1,
first without images and then with `--images 0.1`. Time `store`, file
`pack` and `unpack`, and the complete streaming pipeline. For each transport
time transfer verification, first `info`, `sync` and full library verification
separately. See section 16 of the [measurement plan](../../docs/architecture/nfr_measurement_plan.md).
