# Exporting Assets and current files (T-033)

MUST means required, MUST NOT means prohibited, SHOULD means recommended and MAY means permitted.<br>A full export copies one `AssetSnapshot` revision byte for byte and preserves the AssetID. A selective export creates a plain ZIP without a root `manifest.json` or Asset marker. Neither mode transfers user annotations, collections or decisions from `userdata.sqlite`. Selective export in Asset format depends on O-05/O-06 and is unavailable in T-033.

## Names

Use `asset.metadata.title` as the base name. Fall back to the AssetID if the title is absent or empty after sanitization. Full export uses `<base>.zip` and selective export uses `<base> (<presets>).zip`. For FileIDs alone, use the suffix `files`. List each preset once in the order `3d`, `3d_preview`, `slicer`, `all`, joined by `+`.

Replace `<>:"/\\|?*`, U+0000–U+001F, DEL and C1 with `_`. Strip trailing periods and spaces. Prefix Windows device names CON/PRN/AUX/NUL/COM1–9/LPT1–9 with `_`, including superscript ¹²³, ignoring case and recognizing names before a period. The final name with extension and suffixes MUST fit in 255 UTF-8 bytes and 255 UTF-16 code units. Truncate only between code points. Do not normalize Unicode. `name_sanitized` reports a change to the base name.

Validate an explicit `--name` without sanitizing it. Append `.zip` if missing. Invalid names give `am.export.name_invalid`. Users MAY specify a name and FileIDs only for a single Asset. Collisions give `am.export.target_exists` by default. `rename` tries ` (2)`…` (99)` before the extension. The upper bound of 99 is a hypothesis.

## Categories in `export_categories`, version 1

Use only `files[].type.id` when present. Otherwise use the extension of the last `storage_path` component, ignoring case.

| Category | TypeID | Extensions when TypeID is absent |
|---|---|---|
| model | `mesh.*` | stl, obj, mtl, 3mf, ply, amf, fbx, gltf, glb, dae, off, 3ds, step, stp, iges, igs, blend |
| image | `image.*` | png, jpg, jpeg, webp, gif, bmp, tif, tiff |
| slicer | `mesh.stl.*`, `mesh.obj`, `slice.*`, `gcode` | stl, 3mf, obj, lys, chitubox, ctb, gcode |

`3d` selects models. `3d_preview` selects models, images and current FileIDs from `previews.items`. `slicer` selects the slicer category. `all` selects all current `files[]`. Combine explicit FileIDs with presets in `files[]` order. Unknown or historical FileIDs give `am.export.file_unknown` and an empty selection gives `am.export.selection_empty`. The exporter does not resolve OBJ/MTL/texture dependencies automatically. Changing the table requires a new list version.

<a id="export-v2"></a>
### Version 2 (T-091)

All version 1 rules still apply. The TypeID column also accepts exact short IDs from [registry 1](file_types.md).

| Category | New and previously supported short IDs |
|---|---|
| model | `stl`, `obj`, `mtl`, `3mf`, `ply`, `fbx`, `step`, `blend` |
| image | `jpeg`, `png`, `webp`, `gif`, `bmp`, `tiff` |
| slicer | `stl`, `obj`, `3mf`, `lys`, `lyt`, `chitubox`, `ctb`, `gcode` |

A stored ID always takes precedence, even if unknown. Untyped files use version 1 extensions. Inferred index values have no effect on export.

## Paths and streams

The root folder in a selective ZIP matches the output name without `.zip`. Since T-106, selective export and `am asset extract --names original` (the default) use the first `inputs[].entries[]` entry in manifest order with the given FileID and result `included` or `included_renamed`. Use `path` without decoding `path_raw` again. For expanded nested archives, prepend parent entry paths without their final extensions, from outermost to innermost. If no entry matches, take `storage_path`, stripping `content/<InputID>/` but keeping `generated/`.

Treat source paths as untrusted. Apply import sanitization to each component without the 200-byte limit. Normalize separators to `/`, remove root and drive components, replace `..` with `__up__` and replace invalid characters including DEL and C1 with `_`. Prefix reserved names with `_`. Each component including suffixes MUST fit in 255 UTF-8 bytes and 255 UTF-16 code units. Keep the extension when truncating if it fits. Check the entire path set before writing.

`am asset extract --names stored` preserves full ZIP paths. Extraction writes to a new or empty folder without the export root folder. With `--manifest`, reserve `manifest.json` for the original manifest. Record the actual path in `extracted[].path`.

Detect collisions with `unicode::path_collision_key`. For the second and later paths, insert ` (2)`, ` (3)`… before the last component's extension. Selective export lists all path changes, including sanitization and truncation, in `renamed[]: {file_id,path}`.

Reserve all directories needed by the selected files before writing. Directories take precedence in any manifest order. If a file and a directory share a path key, suffix the file. For example, `samples` and `samples/part.bin` produce `samples (2)` and `samples/part.bin` in either order. Skip names already taken.

The `plain` path profile drops the NFC requirement and 200-byte limit of `asset`. Entry names are limited to 65535 bytes. Relative path, component, control character and reserved name checks still apply. The strict Asset profile remains the default. `ZipWriter::copy_raw` copies compressed streams without recompression, preserving CRC and method. Write names as UTF-8 with bit 11 set.

## Verification and publication

Full export reads the held snapshot source without reopening the active ZIP by name. The source always undergoes V1–V4. Compute SHA-256 over the entire ZIP while streaming the copy. Reread the temporary file from disk to verify its size, SHA-256 and V1–V3. `--verify quick` is the default. `full` also checks V4 on the temporary ZIP.

For a byte-for-byte full export of a newer minor version, V2 = not_applicable_newer_minor is acceptable, as are partial or inapplicable V3/V4 results without failed (T-035 B-3). V1 MUST pass. A validation error or unknown major version still blocks export. Preserve unknown keys along with every ZIP byte. Check the size and SHA-256 of the reread temporary file as usual. Selective export of a newer minor version fails with am.export.source_invalid because it interprets files[] and types whose compatibility is uncertain.

Selective export checks the source at V1–V3. During raw copy, verify selected streams by CRC, size and SHA-256 from `files[]`. Recheck all temporary ZIP entries regardless of `--verify`. Do not read unselected source streams.

The destination MUST be an existing directory outside the library. Its final component MUST NOT be a link. Check free space and any known filesystem file size limit before writing. Create `.am-export-<UUID>.tmp` exclusively in the destination directory. Write, flush to storage, verify, save a job checkpoint and publish without replacement. Windows uses MoveFileExW with WRITE_THROUGH and without REPLACE_EXISTING. Linux uses renameat2 NOREPLACE with a link/unlink fallback, then fsync on the directory. Delete the temporary file on error or cancellation.

Cleanup removes only idle regular files matching `.am-export-<UUID>.tmp` exactly and older than `orphan_age` (24 hours is a hypothesis). Keep younger files, links and near matches.

Each active temporary file holds a separate lease until publication finishes. On Windows a read handle allows writes and renames but prevents exclusive opening by cleanup. Linux holds `flock`. Protection continues after the writer closes, through verification and checkpointing. Even after a long sleep, cleanup recognizes an active file.

## Queue and retry

With write access, create one `export.run` job with an `export.asset` child for each AssetID. Failure of one Asset does not interrupt the others. `detect_media` identifies read and write devices and ResourceManager grants leases. Read-only mode performs the same export without persisting jobs or log entries. It reports `queued:false` and rejects `--enqueue-only` with `am.export.queue_unavailable`.

Export leaves library data unchanged. Catalog manages session markers and normal recovery on opening for writes (B-6). Only `meta.writer_session` is exempt from index comparisons. On a clean open, compare all ZIPs, userdata and configuration byte for byte and all index tables row by row with that single exception. In read-only mode compare all three databases without exceptions, including `writer_session`. SQLite `-wal/-shm` files appearing on disk do not by themselves indicate a data change.

Before publication, `JobContext::checkpoint` synchronously saves `{"checkpoint":{"kind":"export.publish","target_name":…, "sha256":…, "size":…, "result":…}}` in `result_json`. A failed checkpoint blocks publication. On retry, if the existing file matches the name, size and SHA-256, return the saved revision result without rewriting. Otherwise apply the collision policy. The final result replaces the checkpoint. Progress remains a separate text `stage`.

When `op_log` is writable, append an `export` record with the AssetID, revision, mode, presets, file count and outcome. Only `detail` contains the target path. Diagnostic redaction removes it. CLI exit codes are 0 for all Assets exported or queued, 4 for any unexported Assets and 2 for invalid arguments.
