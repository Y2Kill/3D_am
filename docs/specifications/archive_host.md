# Archive host protocol v1

`am-archive-host` is a separate, short-lived reader for RAR4, RAR5 and 7z.
The storage client is built even in minimal builds and has no dependency on
the engine or its SDK. The host is enabled by `AM_WITH_ARCHIVE_HOST`; CLI
presets enable the vcpkg feature `archive-7zip`. There is no automatic fallback.
The ZIP reader remains independent. T-043 uses this client for RAR/7z import.

## Engine identity

The host loads the adjacent vcpkg `7zip` shared library by its absolute path.
Its SHA-256 must match the digest embedded when the host was built. The check
precedes `LoadLibraryEx`/`dlopen`, including library constructors. Engine SDK
headers are confined to the host; the kernel never loads the engine.

The first frame is `hello`:

```json
{"protocol":1,"engine":"7-zip","engine_version":"26.04","engine_sha256":"<64 lowercase hexadecimal digits>"}
```

An incompatible protocol is `am.archive.host_incompatible`. An absent host or
unavailable/unverified engine is `am.archive.host_unavailable`. The same identity
is exposed by `am --version --json` in `archive_engine`.

## Transport and frames

Anonymous stdin/stdout pipes carry binary frames, with an eight-byte header:
little-endian unsigned `u32 type`, `u32 length`, then exactly `length` bytes.
Control bodies are strict UTF-8 JSON; data bodies are raw bytes. Data frames
are at most 1 MiB; control frames are capped at 64 MiB (hypothesis, O-17) and
directory responses are also constrained by the request's directory budget.
Malformed JSON, unknown frame types, bad lengths, unexpected indices, truncated
frames and premature EOF fail the operation and terminate the child.

| Type | Name | Direction / body |
|---|---|---|
| 1 | hello | host → client, engine identity |
| 2 | open | client → host, `volumes`, `format`, `max_entries`, `max_name_bytes` |
| 3 | opened | host → client, directory and volume facts |
| 4 | extract | client → host, sorted unique `indices` |
| 5 | entry_begin | host → client, `index` |
| 6 | data | host → client, raw bytes for the current entry |
| 7 | entry_end | host → client, `index`, `result` |
| 8 | done | host → client, boolean `ok` |
| 9 | cancel | client → host, empty body |
| 10 | close | client → host, empty body |
| 11 | error | host → client, `message_id`, optional `limit` (see limits) |

Stderr is drained separately into the client's debug log. It never becomes a
user-facing error detail; its untrusted text is marked as a path field for
diagnostic redaction. Stdout contains no progress text or diagnostics.

## Open and volumes

Protocol 1 carries UTF-8 paths only. The client rejects a non-UTF-8 POSIX
volume path before sending `open` and reports `am.archive.volume_name_invalid_utf8`.
It never replaces undecodable bytes with U+FFFD. The host opens regular files
without following a final link, using `O_NOFOLLOW` on POSIX or
`FILE_FLAG_OPEN_REPARSE_POINT` and handle metadata on Windows.

The client compares file identity, byte length and modification time before
the request and after the reply, including extraction. A mismatch produces
`am.import.source_changed`. Protocol 1 passes names across the process boundary.
An intermediate directory could be exchanged between the client's check and
the host's open and restored before the reply. The checks cannot establish
that both processes held the same underlying object throughout that interval.

The client detects the first volume's signature and selects exactly one handler:
`rar4` → Rar, `rar5` → Rar5, or `7z` → 7z. It does not try unrelated handlers
or use filename extensions to assert a format. `split` is reserved and explicitly
rejected with `am.archive.unsupported_split`; the client never sends it.

Only absolute paths supplied in `volumes` may be opened, always for reading.
The volume callback maps each new next-volume request to the next supplied
path, independently of its requested filename. Repeated requests for the same
name reuse the assigned index. Requests beyond the list fail. Standalone 7z
split sets are presented to the 7z handler as one seekable stream; their start
header determines the exact required extent, `32 + NextHeaderOffset + NextHeaderSize`.
The start-header CRC (bytes 8–11 against bytes 12–31) is checked before calculating that extent; an invalid CRC returns `am.archive.corrupt`. The header may span several short volumes.
A shorter set returns `am.archive.volume_missing`; extra trailing volumes stay unused.
Bytes past that extent within the last needed volume are reported as `tail_bytes`
and excluded from the logical stream and compression-ratio denominator. Reordering
7z parts is detected by the engine's CRC checks, not by first/last-volume flags.
No unpacked content is materialized on disk.

`opened` contains `format`, `solid`, `used_volumes`, `tail_bytes`, `volumes` and
`entries`. Every supplied volume has `index`, decimal-string `size` (null if
unavailable), and boolean `used`. Optional `first` and `last` header facts are
omitted when unavailable; 7z never supplies them. They are not inferred from
filenames. The client checks known facts against the supplied order and reports
the number of unused trailing volumes. Missing/misordered/corrupt inputs are
never accepted as complete data.

Entries have stable archive `index`, engine-supplied UTF-8 `path`, nullable
decimal-string `size`, `packed`, `crc32`, `mtime`, and booleans `is_dir`,
`encrypted`. Optional `method_name` is the unchanged engine kpidMethod string; optional `is_link` records engine link/reparse attributes. Invalid UTF-16 scalars in a path are replaced by U+FFFD and `path_invalid: true` affects that entry, not the entire directory. `mtime`, where present, is the SDK FILETIME integer (100 ns since
1601-01-01 UTC). The client preserves path bytes and reports `unsafe_path` and
`path_problem` using the existing non-repairing path checker. T-043 chooses
whether to include, rename or exclude an entry.

## Extraction and integrity

One `Extract` call handles the selected indices in archive order, including
solid blocks. Each requested entry receives begin/data/end frames. Result names
are `ok`, `data_error`, `crc_error`, `unexpected_end`, `unavailable`,
`unsupported`, `encrypted`, `other`. If a decoder aborts before requesting later
selected streams, those entries receive explicit failed results too.

The client accepts an entry only when its result is `ok`, it is not encrypted,
and its byte count equals the declared size when known. Otherwise its report
contains a problem (`am.archive.entry_corrupt`, `am.archive.entry_truncated`,
`am.archive.entry_unsupported`, or `am.archive.encrypted`). A failed entry makes `HostExtractReport::success()`
false. T-043 owns strict/partial import policy. Sink callbacks receive untrusted
bytes and must not publish them until this final verdict is known.

## Limits and process lifetime

Defaults follow the existing ZIP hypotheses (O-17): 100000 entries, 4096 bytes
per path, 64 MiB directory data, 64 GiB actual total output and single-entry
output, compression ratio 200, and one hour per container. Output accounting is
cumulative across extraction calls on the client. Compression ratio uses each
entry's meaningful known packed size and a container-wide ratio for each pass;
the latter denominator includes only used volumes, excluding the 7z tail. Exceeding policy limits returns
`am.import.limit_exceeded` and terminates the child. Values are configurable
measurement hypotheses, not performance guarantees.

Windows uses an explicit three-handle inheritance list and a Job Object with
`KILL_ON_JOB_CLOSE` and a process-memory limit (default 2 GiB, hypothesis O-17).
POSIX uses `posix_spawn`, duplicates only the three pipe endpoints and closes
other descriptors; the Linux host installs `RLIMIT_AS` and
`prctl(PR_SET_PDEATHSIG)`, with a parent-race check, before loading the engine.
This is process containment, not a claim of an OS permission sandbox.

A crash, framing failure or unexpected EOF is `am.archive.host_failed`.
One deadline covers startup, silence before `hello`, incomplete writes and
continuous replies. Expiry returns `am.import.limit_exceeded` with
`max_seconds_per_container`. Cancellation takes precedence over expiry.
Stop requests on receive send cancel and allow a short grace
period (100 ms hypothesis) before killing an unresponsive decoder. Destruction
also kills/reaps the child, joins the pipe readers and closes all owned handles.
The host only supplies read streams and pipe output; it creates no files or
directories. The caller owns any temporary output and its cleanup.


An error frame may contain `limit` only with `message_id = am.import.limit_exceeded`.
Its closed values are `max_entries` and `max_name_bytes` (the two limits checked
by the host from open). Missing limit remains valid for older frames. Unknown
values, non-string values, or limit on another message_id are protocol errors
and terminate the process. This optional internal addition retains protocol 1:
the paired host/client are distributed together and hello verifies the engine
identity. Client-side actual output, ratio and deadline limits retain their
structured names; a deadline always names max_seconds_per_container.


`is_special` is optional and defaults to false. FIFO, character/block device and
socket types come from kpidPosixAttrib / S_IFMT; symlink type means is_link.
If kpidPosixAttrib is absent and kpidAttrib has the Unix-extension flag 0x8000,
the high 16 bits supply the mode. Without either fact the entry is ordinary.
Nonempty kpidSymLink, kpidHardLink or kpidCopyLink marks a redirection as is_link;
RAR5 junctions and Windows symlinks are exposed by the SDK's kpidSymLink.
The client rejects is_special together with is_link or is_dir, and rejects
non-boolean is_special, as host_failed. Services skip special entries as other /
special_not_materialized without requesting their stream; this does not lower
scan completeness. These optional fields retain protocol 1.
