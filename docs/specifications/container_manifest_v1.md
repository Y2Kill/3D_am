# Asset container and manifest — format 1.0 (non-normative implementation guide)

MUST means required, MUST NOT means prohibited, SHOULD means recommended and MAY means permitted.

**Sources.** Requirements v1.8 §19.4 (MF-01…MF-12), approved clarifications R-01…R-09 and decision log v0.11 (108 principles) with answers K-1…K-10. See ADR-0035, ADR-0036, ADR-0037 and reports 05, 06, 07.

**Status**
- This guide describes how to implement the agreed principles in §19.4.
- **Format 1.0 was published on 2026-11-14** (§19.6.4, ADR-0035 item 1, ADR-0039). It met all three conditions.
  - Normative JSON Schema [`schemas/manifest-1.0.schema.json`](../../schemas/manifest-1.0.schema.json) (`$id` `urn:uuid:0d40b3a5-39ae-48e6-a8e8-da18b1b8c128:manifest:1.0`).
  - V1–V4 validator (T-006, T-010…T-012, T-014).
  - Positive and negative golden ZIPs in [`tests/fixtures/golden/`](../../tests/fixtures/golden/README.md) (T-013).
- In case of conflict, the schema and golden ZIPs take precedence over this guide. The published 1.0 schema and corpus are immutable (versioning.md). See [`schemas/examples/manifest-1.0.example.json`](../../schemas/examples/manifest-1.0.example.json).

**How to read this guide**
- References to §19.x indicate project owner approval.
- R-n, ADR-0036, ADR-0037 and decision log IDs (O-01, X-01, …) mark approved clarifications to ADR-0035. **O-n** marks an open question from R-01…R-09. Only the agreed part applies.
- **[PROPOSAL]** marks details that §19.5 originally left open. ADR-0039 approved all of these on 2026-11-12. After publication of 1.0, a format change requires a new `minor` or `major` version and an ADR.

ADR-0035 superseded the earlier draft (marker `am-asset`, short IDs `i001`/`f00001`, array `history[]`). Its history is in git.

## 1. Container layout

```text
<AssetID>.zip
├── manifest.json                       # exactly one at the root, UTF-8 JSON (§19.4.1.1)
├── content/<InputID>/<safe-path>       # original payload files, bytes unchanged
├── generated/<…>                       # persistent derived files registered in files[]
└── extensions/<ExtensionID>/<…>        # extension binaries registered in attachments[]
```

1. **`manifest.json`** MUST use UTF-8 without a BOM or duplicate keys. Parsers enforce depth and size limits (§19.4.7.2, §19.4.17.8).
   - **Writer rule.** Write `manifest.json` as the **first** ZIP entry (ADR-0035 item 2) when the hashes of new data are known in advance. Otherwise write the manifest last. The container remains valid.
   - Readers MUST NOT rely on this order.
2. **Recognizing an Asset ZIP (§19.4.14.2)** requires all of the following.
   - A valid ZIP.
   - One `manifest.json` at the root.
   - A matching `format.id`.
   - A compatible or explicitly unsupported version.

   If the JSON is damaged but the first entry contains the FormatID, report a damaged Asset (`Errc::corrupt_data`). Do not classify it as a foreign ZIP.
3. **No arbitrary files at the root** (§19.4.14.7). **Entry classes** (O-15, ADR-0037 item 9)
   - `registered` — a stream listed in `files[]` or `extensions.*.attachments[]`.
   - `known_structural` — **`manifest.json` only**. ADR-0035 item 2 removed the `am-asset` marker. Treat any `am-asset` entry as `opaque`.
   - `opaque` — an entry the current version does not interpret.

   A **new** 1.0 container MUST NOT contain opaque entries under `content/`, `generated/`, `extensions/` or at the root. Writers MUST NOT silently drop safe unknown entries from **existing** containers, older or newer.
   - Use a raw copy (ADR-0006). This optimization still requires checking the CRC of the **uncompressed** stream and comparing the local header with the central directory.
   - Preserve unknown extra fields and comments only when demonstrably safe. Never copy them blindly into modified headers.
   - If preservation is impossible, open the container read-only (§19.4.16.5). Writers MUST NOT downgrade it or discard data.

   Duplicate entries, path collisions, traversal, encryption, ZIP bombs and other security violations get no exception for `opaque`. If external attributes identify anything other than a regular file (symlink, device, FIFO via Unix mode in `external_attr` when `create_system = 3`), V3 reports `zip_entry_kind` for **every** entry class, including `opaque` and `registered` (T-013 decision B-3, 2026-11-13). Under ADR-0039 item 7, the 1.0 writer emits only extra field `0x0001` (ZIP64). Readers accept all well-formed extra fields, interpret only `0x0001` and ignore the rest. They MUST NOT carry the others into modified headers. The name comes from the main field with mandatory bit 11, never from `0x7075`. There are no legacy formats. 1.0 is the first version.
4. **Outer archives** (ZIP/RAR/7z used for import) MUST NOT be embedded whole (§19.4.1.5).
   - A nested archive MAY be a payload file only with an explicit `preserve` decision in `inputs[].entries[]`.
5. **ZIP entries**
   - Use Stored or Deflate. Use Stored for data known to be compressed (ADR-0005).
   - Use ZIP64 as needed.
   - Set bit 11 (UTF-8 names).
   - No encryption (§19.4.17.7).
   - No data descriptor (ADR-0005).
6. **Paths** in all namespaces (`content`, `generated`, `extensions`)
   - Use `/` as the separator.
   - No absolute paths, `.`, `..` or empty components.
   - Exclude control characters, Windows device names, trailing periods and spaces, and the characters &lt; &gt; : &quot; &#124; ? &#42; and backslash (ADR-0012).
   - The **entire path MUST fit in 200 UTF-8 bytes**, including `content/<InputID>/`.
   - Paths that match after NFC and Unicode simple case folding collide (ADR-0035 item 8).
   - Rename with the suffix `~<8hex>`. Keep the original name in `inputs[].entries[]`.

## 2. Manifest root (§19.4.19)

| Key | Type | Required | Section |
|---|---|---|---|
| `format` | object | **yes** | §3 |
| `asset` | object | **yes** | §4 |
| `origin` | object `{sources[]}` | no | §5 |
| `inputs` | array | no | §5 |
| `files` | array, MAY be `[]` | **yes** | §6 |
| `historical_files` | array | no | §6 |
| `groups` | array | no | §7 |
| `previews` | object `{primary_id?, items[]}` | no | §7 |
| `field_definitions` | array | no | §8 |
| `extensions` | object keyed by ExtensionID | no | §10 |
| `history` | object `{entries[], compacted_ranges?[]}` | **yes** | §11 |

**General rules**
- **Omit absent optional fields instead of writing `null`** (§19.4.19.1). Do not invent placeholder values.
- **Key order** does not matter. Array order matters only where explicitly stated (§19.4.19.13).
- **Identifiers** (§19.4.8)
  - All object IDs MUST be canonical lowercase UUIDv4 strings matching `^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$`.
  - IDs are independent of names, paths, positions and content.
  - IDs MUST NOT be reused.
- **Numbers** (§19.4.9)
  - Byte counts are `uint64` strings matching `^(0|[1-9][0-9]*)$`, at most 18446744073709551615.
  - `revision` and `format.version.*` are JSON integers up to 2^53−1.
- **Times** use RFC 3339 in UTC with `Z`.
  - Writers use canonical `YYYY-MM-DDTHH:MM:SS.sssZ` (milliseconds, ADR-0039 item 10). Readers accept any fractional precision.
- **Hashes** use SHA-256 with 64 lowercase hex digits.
- **Strictness**
  - Known versions enforce strict core keys (`additionalProperties: false`).
  - Only explicitly designated locations allow opaque content. These are `extensions.<id>.data`, plugin type values and their `default`/`constraints`, `generation.params`, `history.entries[].details` and extra keys in `changes[]` (all except `kind`, `target` and the fields listed for the base kind in §11). The exact number guarantee applies here (§10, ADR-0037 item 4).
  - Readers preserve unknown core keys from a newer `minor`. The capability matrix ([`versioning.md`](versioning.md)) prohibits writing.

## 3. `format`

```json
"format": { "id": "urn:uuid:0d40b3a5-39ae-48e6-a8e8-da18b1b8c128", "version": { "major": 1, "minor": 0 } }
```

- `id` is the permanent FormatID (§19.4.14.1).
- `version` is independent of the application version, AssetID and revision.
- `major` denotes incompatible changes and `minor` denotes compatible ones. A `minor` change **does not guarantee** write access for older applications (§19.4.18.1).

## 4. `asset`

| Field | Type | Required | Rule |
|---|---|---|---|
| `id` | UUIDv4 | yes | Stable across transfers, renames, exports, edits and migrations. An independent copy gets a new ID (§19.4.2.2) |
| `revision` | integer ≥ 1 | yes | +1 for each successful commit that changes persistent data, including migration and compaction. No change for no-ops, repacking, caching or reindexing (§19.4.2.3, 6) |
| `created_at` | RFC 3339 | yes | Creation time of the logical Asset, independent of the current ZIP. Equals the `timestamp` of revision 1 (O-14). Repacking preserves it |
| `modified_at` | RFC 3339 | yes | Equals the `timestamp` of the last `history` entry (O-14). Updated on every new revision commit. Unchanged on no-op, reindexing, export, repacking, backup, failure or rollback. Revision determines the order of changes even if timestamps disagree |
| `metadata` | object | no | §9 |

- The ZIP MUST NOT include `LibraryID` (§19.4.2.5).
- Equal IDs and revisions do not prove identical content (§19.4.2.4).

## 5. `origin` and `inputs` (§19.4.3)

**`origin.sources[]`** lists distribution sources. Do not infer authorship from them.

| Field | Required | Description |
|---|---|---|
| `id` | yes | SourceID, UUIDv4 |
| `kind` | yes | Extensible string (X-01) such as `website`, `telegram_channel`, `marketplace`, `person`, `local_collection`, `unknown` |
| `name`, `url`, `published_at`, `retrieved_at` | no | Source description. `url` is an absolute URI without network checks |
| `claims` | no | How the source was identified (§9.3), e.g. `directory_inference`. The separate registry (O-02 item 7) allows `standard` targets for `kind`, `name`, `url`, `published_at` and `retrieved_at`. It also allows `self`. `custom` and `standard_item` are prohibited |

A distribution source does not imply authorship (X-01 item 1).

**`inputs[]`** lists input sets. Each set represents one import or addition.

| Field | Required | Description |
|---|---|---|
| `id` | yes | InputID, UUIDv4. Directory name in `content/<InputID>/` |
| `source_refs` | no | SourceIDs associated with this set |
| `imported_at` | yes | Time of the operation |
| `mode` | yes | `strict` (default) or `partial` only with explicit permission (§19.4.3.6) |
| `completeness` | yes | Actual completeness of the operation (X-01 item 2, ADR-0037 item 6). Values are `complete`, `incomplete`, `unknown`. Distinct from `mode`. There is no normative `asset.flags.incomplete` |
| `objects[]` | yes | Original input objects |
| `entries[]` | yes | All discovered entries and their outcomes |

**`inputs[].objects[]`** (X-01)

| Field | Description |
|---|---|
| `id` | InputObjectID |
| `kind` | `file`, `directory`, `archive`, `multivolume_archive` |
| `name` | Original name (§5.1 below) |
| `relative_path` | Path relative to the root selected at import. Writers **MUST NOT store absolute local paths** (§19.4.3.7) |
| `size_bytes`, `sha256` | For files and archives |
| `container` | Optional, only for `archive`/`multivolume_archive`. Container type **detected by signature** (`zip`, `rar4`, `rar5`, `7z`…, ADR-0011). Omit if unknown. Does not express nesting (ADR-0037 item 6, K-6) |
| `volumes[]` | For multivolume archives, `{index, name, size_bytes?, sha256?, missing?}` lists all known volumes, including missing ones (`missing: true`). `index` is the unique position in the set **starting at 0**, independent of the number in the name. Include size and SHA only if known reliably |
| `parent_object_id`, `parent_entry_id` | For nested archives |
| `nested_action` | `extract`, `preserve` or `exclude` |
| `name_encoding` | Optional common decoding method for **entry names inside the object**, e.g. `utf-8(bit11)` or `cp866(heuristic)` (ADR-0012). Keep the individual entry's `path_raw` and the object's own `name_raw.encoding_guess`. Omit the method if unknown (K-6) |

V3 checks nesting. The parent MUST exist in the same Input, `parent_object_id` and `parent_entry_id` MUST agree and cycles are prohibited. `preserve` keeps the nested archive as a payload file only under an explicit policy. `exclude` creates no FileID.

**`extract` in the parent entry (2026-11-25, T-032 item 6, unchanged 1.0 schema).** Record the entry expanded as a nested archive with `entry_kind: file`, `result: excluded` and `exclusion: {rule: "nested_extract", by: profile|user}`, omitting `file_id`. The container bytes did not enter the Asset (§6.4.1). The archive object has `kind: archive`, `container`, `name`, `size_bytes`, `sha256`, `parent_object_id`, `parent_entry_id` and `nested_action: extract`, with no `relative_path`. Nested entries reference this object via `object_id`. Their `path` is relative to the nested archive.

**`inputs[].entries[]`** (X-01) lists all **discovered** entries. Do not invent entries missed because processing stopped. SourceEntryID is independent of the path. Different entries MAY share a path.

| Field | Description |
|---|---|
| `id` | SourceEntryID |
| `object_id` | InputObjectID of the object containing this entry |
| `entry_kind` | **Required** (ADR-0037 item 6). Either `file` or `directory`. Directories have no FileID. For a directory, `included` preserves the structure. `excluded` covers all descendants, each still listed separately as `excluded`. `included_renamed` renames the directory itself. Descendants use the new name in `storage_path` and the original in `path`. A directory marked `excluded` with any descendant other than `excluded` is a V3 error (ADR-0039 item 9) |
| `path` | Original logical path inside the object, separated by `/` (§5.1). Distinct from `files[].storage_path`. Keep unsafe paths for audit only. Never extract to them |
| `size_bytes`, `crc32`, `modified_at_raw` | As in the source. Preserve times without a time zone as given. Do not assume UTC (§19.4.11.1) |
| `result` | `included`, `included_renamed`, `excluded`, `unavailable` (entry or volume unavailable), `failed` (available but reading or decoding failed), `not_processed` (operation never ran) |
| `file_id` | For `included*` with `entry_kind = file`, the FileID that received the content. **Historical**. Keep it after replacement or removal (§19.4.13.2). V3 resolves it against `files ∪ historical_files` |
| `rename_reason` | For `included_renamed`, one of `path_too_long`, `invalid_chars`, `encoding`, `collision`, `reserved_name`. A `..` component or drive prefix (`C:`) in the original path gives `invalid_chars`. Make the path safe and retain the original in `path` (2026-11-10, T-001) |
| `exclusion` | For `excluded`, the structure is `{rule, rules_version, by: auto\|user\|profile}`. The schema makes rules_version optional |
| `problem` | For `unavailable`/`failed`, use `{code, message_id}` (ADR-0032) |

### 5.1. Original names (X-01 items 9–10)

- Store a name or path decoded correctly into Unicode as a string without normalization.
- If the original bytes have no unambiguous decoding, also store `name_raw`/`path_raw: {encoding_guess?, base64}` using strict RFC 4648 Base64 without line breaks. This replaces `name_raw_b64` from ADR-0012. Writers **MUST NOT reconstruct** missing bytes from guessed text. The size limit remains open (O-17).
- `modified_at_raw` preserves the original time, even without a time zone. Do not assume UTC. `imported_at`/`retrieved_at` are separate known UTC times.
- V3 resolves `source_refs` against `origin.sources`, `entries.object_id` against an object in the same Input, `claims.evidence` against SourceID/InputObjectID/SourceEntryID and FileID against `files ∪ historical_files`. Keep the import facts unchanged. To correct an erroneous source, remove it and all its `source_refs` in one revision. Refuse removal if evidence outside the source refers to it (ADR-0056).

## 6. `files` and `historical_files` (§19.4.4, §19.4.13)

Manual file edits use a single commit per kind of change (ADR-0058). Record additions in input order, then any preview addition and primary selection. For removal, record the file first, its previews in item order and affected groups in group order. For replacement, record the FileID and both hashes.

**`files[]`** is the **only** registry of current payload files.

| Field | Required | Rule |
|---|---|---|
| `id` | yes | FileID, UUIDv4. Stable across moves and explicit content replacement. Two files with identical bytes have different FileIDs |
| `storage_path` | yes | Unique safe path under `content/` or `generated/` |
| `size_bytes` | yes | Exact uncompressed stream size as a `uint64` string, including `"0"` |
| `sha256` | yes | SHA-256 of the uncompressed bytes |
| `origin_kind` | yes | `imported`, `user_added` or `generated` describes how the file was created, independently of its type |
| `type` | no | `{id: "mesh.stl.binary", by: "signature"\|"extension"\|"user"}` (ADR-0039 item 10). `id` is an open string matching `^[a-z0-9]+(\.[a-z0-9_-]+)*$`. The value registry belongs to the file detection documentation, outside the format |
| `derived_from` | no | `[{file_id, sha256}]` identifies source versions. A reference MAY point to a removed FileID |
| `generation` | **required** for `generated`, **absent** for `imported`/`user_added` | `{tool, tool_version?, params?}` (O-14 items 5–6). `tool` is a stable handler ID, `core:<FieldKey>` or `plugin:<PluginID>:<FieldKey>` (ADR-0039 item 8). `tool_version` is any nonempty string. `params` is a JSON object containing data only. Known parameters do not prove bitwise reproducibility. Numbers in `params` have the §10 guarantee. `derived_from` is separate. An empty `derived_from` is allowed (§19.4.5.5) |
| `metadata` | no | §9 |

- The dependency state of a derived file (`current`, `stale`, `unverifiable`, `source_missing`) is **computed** outside the ZIP (§19.4.13.5).
- **Removing a file** removes its record from `files[]` and adds a record to `historical_files[]` (§19.4.19.6).
  - Required fields are `id` and `removed_at_revision`.
  - Include `last_known_sha256`, `last_known_size_bytes` and `last_known_storage_path` when known.
- An ID in `historical_files` MUST NOT match any current file ID.
- Adding the same bytes again after removal gives a **new** FileID (§19.4.13.6).
- Update the hash and size in `files[]` atomically with the bytes (O-14 item 9). Do not recompute them for unchanged bytes. Keep old hashes in `derived_from` to detect `stale`.
- History compaction leaves `historical_files` intact (O-18 item 8).

## 7. `groups` and `previews` (§19.4.5)

**`groups[]`**
- Fields are `id` (GroupID), `name`, `type`, `parent_id?`, `file_refs[]` and `metadata?`.
- For `file_refs` (ADR-0036 item 7), readers treat an absent field as `[]`. **Writers MUST always emit an array**, even when empty.
- `type` uses an open vocabulary (ADR-0039 item 10). Known values are `variant`, `scale`, `part_set`, `version`, `supports` and `custom`. Preserve unknown nonempty strings.
- A group has at most one parent. Cycles are prohibited. Root groups omit `parent_id`.
- `file_refs` lists direct members only. Order does not matter.
- A file MAY belong to multiple groups.

**`previews`**
- `{primary_id?, items[{id, file_id, group_refs?[]}]}`.
- `file_id` is a current FileID.
- `primary_id` MUST exist in `items`.
- An Asset MAY have no preview.
- Original images stay in `content/`. Generated images appear in `files[]` with `origin_kind=generated` under `generated/`.
- Store catalog thumbnails outside the ZIP.

Format 1.0 excludes scenes (ADR-0035 item 13).

## 8. `field_definitions` (§19.4.10, §19.4.11)

| Field | Required | Rule |
|---|---|---|
| `id` | yes | FieldID is `user:<UUIDv4>` or `plugin:<PluginID>:<FieldKey>` (O-11). `core:` is reserved |
| `schema_revision` | yes | Integer ≥ 1. Increases when the definition changes |
| `name` | yes | Display name only. Does not determine identity |
| `type` | yes | One of 11 base types (`string`, `text`, `integer`, `decimal`, `boolean`, `date`, `datetime`, `enum`, `multi_enum`, `url`, `file_ref`) **or** a plugin TypeID `plugin:<PluginID>:<TypeKey>` (R-09.2). TypeID ≠ FieldID. An unqualified plugin type (`vector3`) is a structural error in 1.0. A stable TypeID retains its meaning. Incompatible changes require a new TypeKey and explicit migration. TypeID does not encode a version (O-11) |
| `scopes` | yes | Subset of `asset`, `group`, `file` |
| `description`, `dimension`, `unit`, `constraints`, `options[{id, label, deprecated?}]`, `default` | no | See X-02 below. `options[].id` is a stable, unique OptionID |

**Identifier grammars (O-11, K-7, K-8, ASCII, bytewise comparison)**

```text
LABEL       = [a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?
PluginID    = LABEL ("." LABEL)+          ; 3..96 bytes, ExtensionID = PluginID
FieldKey    = [a-z][a-z0-9_]*(?:[.-][a-z0-9_]+)*   ; 1..64 bytes
TypeKey     = RelKey = FieldKey             ; same syntax, different roles
TypeID      = "plugin:" PluginID ":" TypeKey
FieldID     = "user:" UUIDv4 | "plugin:" PluginID ":" FieldKey
```

- `-` and `.` are internal separators only. `_` is allowed anywhere except first (`a_` and `a__b` are valid).
- No Unicode or case normalization. No new reserved PluginID prefixes. A PluginID conveys no trust. SDK capability IDs (`metadata.extract`) are separate.
- Check the `storage_path` limit (200 bytes) separately. A longer ExtensionID leaves less room for the attachment path.

**Units and constraints (X-02)**
- Three layers apply. `dimension` gives the physical meaning of the field. The definition's `unit` recommends a display unit. The value's `unit` (§9.2) identifies the stored unit. UI settings leave the ZIP unchanged.
- Do not infer `dimension` from the field name. The base keys are `dimensionless`, `length`, `area`, `volume`, `mass`, `time`, `temperature`, `temperature_interval`, `speed`, `acceleration`, `force`, `pressure`, `energy`, `power`, `frequency` and `angle`. Preserve valid unknown keys without conversion (V3 reports `unverifiable`). The grammar (ADR-0039 item 1) accepts a base key `^[a-z][a-z0-9_]{0,63}$` or `plugin:<PluginID>:<FieldKey>`. The registry of 16 keys defines conversion semantics. Extending it requires a minor version.
- `constraints` is a closed structure specific to each type.
  - `integer`/`decimal` use inclusive `minimum?` and `maximum?` of the form `{value, unit?}`, where `value` is a string of the field type. A physical bound MUST specify `unit` (V3). The recommended `unit` in the definition is never implicit.
  - `string`/`text` use nonnegative integers `min_length?` and `max_length?` counting Unicode code points without normalization.
  - `date`/`datetime` express `minimum?` and `maximum?` in the type's own format.
  - `multi_enum` uses `min_items?` and `max_items?` to count unique OptionIDs.
  - `boolean`, `url`, `file_ref` and `enum` have no `constraints`.
  - A plugin TypeID uses opaque plugin JSON (R-09, §10). The core does not validate it.
- Core 1.0 excludes regular expressions, scripts and business rules.
- `default` is a recommendation. It passes the same type, option and constraint checks as a value. For `integer`/`decimal`, `default` is a string of that type or `{value, unit}`. A physical `dimension` (other than `dimensionless`) requires `{value, unit}` (ADR-0039 item 2, checked by V3).
- Changing the type, dimension, bounds or options increases `schema_revision` and triggers validation of existing values.
- `deprecated` leaves previously used OptionIDs valid. Compare `multi_enum` as a set.

**Value representations by type (§19.4.11)**

| Type | Value |
|---|---|
| `integer` | int64 string |
| `decimal` | String without an exponent |
| `date` | `YYYY-MM-DD` |
| `datetime` | RFC 3339 with `Z` |
| `enum` | OptionID |
| `multi_enum` | Array of unique OptionIDs |
| `file_ref` | Current FileID |
| plugin TypeID | Any JSON value under the extension contract (R-09.3). The core neither interprets it nor coerces it to a base type |

- An absent value, `""`, `"0"`, `false` and `[]` are **distinct** states.
- `default` never becomes a confirmed value automatically.

**Plugin values without a handler (R-09.4, R-09.5)**
- The manifest remains valid for the core. Validation reports unchecked plugin semantics instead of `invalid`.
- Users MAY view the value, export raw JSON and save it **unchanged**. The generic editor MUST NOT change its structure.
- Users MAY edit adjacent data subject to the value's dependencies (§10).
- Preserve numbers exactly (§10, R-09.8).

## 9. `metadata` (asset / group / file, §19.4.6, §19.4.19.3)

### 9.1. Standard fields

All fields are optional.
- `title` and `description` are strings.
- **One** set of standard fields applies to `asset`, `groups[]` and `files[]` (O-02 item 1). Values **do not propagate** between levels. A missing file license or author does not take the Asset's value.
- `authors[]` contains `{id?, name, role?}`. The `role` vocabulary is open (ADR-0039 item 10). Known values are `author`, `sculptor`, `designer`, `photographer` and `other`. Preserve unknown strings. `id` is a UUIDv4 (R-03). It is optional unless a claim refers to the author, in which case it is **required**. Reordering and editing the name leave the reference intact.
- `publisher` uses `{name, url?}` (ADR-0036 item 7). `name` is a nonempty string and `url` is a URL. This clarifies a structure left unspecified in requirements v1.8.
- `license` uses `{name?, spdx?, url?, notice?, file_ref?}` with at least one field and nonempty text fields (O-14 items 2–3). `url` is an absolute URI. `file_ref` is a current FileID (V3). `spdx` is an SPDX license expression, including `LicenseRef-…` (V3 checks syntax). Do not convert `name`/`notice` to SPDX automatically. An absent license does **not** imply free use. A license field alone does not establish legal validity.
- `tags[]` stores strings exactly as the user wrote them (R-08.1). The serializer MUST NOT substitute synonyms or change case, Unicode, spaces or punctuation. An exact duplicate is an error. Variants like `PETG`/`petg` are valid (the V3 warning for matching search keys is deferred). Normalize only in the library index and dictionary (ADR-0036 item 5).
- `categories[]` contains `{path: ["Figures", "Anime"]}`.
- `links[]` uses `{url, rel}`. Both fields are required (§19.4.19.3). `rel` is an exact, case-sensitive identifier matching `^[a-z][a-z0-9_-]{0,63}$` or `plugin:<PluginID>:<RelKey>` (O-14 item 4). The open vocabulary includes `source`, `homepage`, `documentation`, `download`, `license`, `author`, `publisher`, `mirror`, `related` and `preview`. Preserve valid unknown values.
- `dates` uses `{published?, acquired?}` in strict `YYYY-MM-DD` format (O-02 item 3). `acquired` records the first acquisition of the object, independently of when the ZIP joined the library. V3 checks calendar validity.

### 9.2. `custom_values[]`

- Each record has the form `{field_id, value, unit?, dependencies?}`. `field_id` MUST resolve in `field_definitions`.
- For `integer`/`decimal` with a physical `dimension` (excluding dimensionless), the value MUST specify `unit` even if the definition gives a unit (§19.4.11.2, X-02 item 4).
- Units are exact case-sensitive UCUM codes (`mm`, `cm`, `g`, `kg`, `Cel`). Preserve an unknown unit as the original nonempty string without conversion and mark it `unverifiable`. Do not correct spelling (X-02 item 2). Conversion is an implementation feature outside the format (ADR-0039 item 3). Without a conversion engine, different units give `unverifiable`.
- Compare and convert only known compatible dimensions using exact decimal or rational arithmetic. Distinguish absolute temperature from a temperature interval. Keep the original `unit` unless the user changes it (X-02 item 5).
- Only plugin type values can have `dependencies` (§10, O-12).

### 9.3. `claims[]` (§19.4.12, §19.4.19.10)

| Field | Required | Rule |
|---|---|---|
| `id` | yes | ClaimID, UUIDv4 |
| `target` | yes | Typed target (R-01, R-02) owned by the `metadata` containing the claim.<br>`{kind: "standard", field}` addresses a standard field in §9.1.<br>`{kind: "standard_item", field: "authors", item_id}` addresses one author (R-03).<br>`{kind: "custom", field_id}` addresses a value in `custom_values[]`.<br>`{kind: "self"}` addresses the entire owner (the source itself for `origin.sources[]`).<br>**Do not use** JSON Pointer strings (`/title`, `/authors/0`). `standard` addresses the **whole** field (`license.spdx` and `dates.published` are invalid). `standard_item` applies only to `authors[]` (O-02). `origin.sources[].claims` uses a separate registry (§5) |
| `relation` | yes | `supports_selected` supports the current value **without** duplicating it. `alternative` proposes an unselected `value`. `rejected` records user rejection |
| `unit` | see rule | Unit of `value` (ADR-0039 item 4). **Required** if the target is a `custom` value of an `integer`/`decimal` field with a physical `dimension` and the claim includes `value`. Prohibited otherwise (V3). Unit codes follow §9.2 |
| `value` | for `alternative`/`rejected` | Use the **specific** field's representation. `publisher` takes an object, `authors` an array of authors and `custom` the defined type (§8, O-02 item 8). Omit for `supports_selected` (R-04). Plugin types use opaque JSON with the §10 guarantee |
| `method` | yes | `user_input`, `file_metadata`, `document_extraction`, `filename_inference`, `directory_inference`, `content_analysis`, `geometric_measurement`, `external_metadata`, `ai_inference`, `imported_metadata`, `unknown` (extensible) |
| `evidence[]` | no | References `{file_id?, sha256?, source_entry_id?, input_object_id?, source_id?, note?}` without copying objects |
| `handler` | no | Analyzer `{id, version}` |
| `confidence` | no | Decimal string `0..1`. No universal probability interpretation |
| `review` | **yes** for `rejected`, optional otherwise | `{at}` records explicit user review and its time (O-01). No `state` field, user name, email or OS (§19.4.12.6) |
| `created_at` | yes | Time of the claim |

**Allowed combinations (O-01, O-02)**

| `relation` | `value` | `review` | `target.kind` |
|---|---|---|---|
| `supports_selected` | prohibited. The selected value or target object MUST exist (V3) | optional | `standard`, `standard_item`, `custom`, `self` |
| `alternative` | required, field type | optional | `standard`, `custom` |
| `rejected` | required, field type | **required** | `standard`, `custom` |

- In 1.0, `self` and `standard_item` allow only `supports_selected`. Use `standard`/`authors` with an array value for an alternative to the entire author list.
- A claim about a whole array (`authors`, `tags`, `links`) does not prove the provenance of each item.
- `claims` MUST NOT duplicate the selected value. Its only source is a standard field or `custom_values[]` (R-04).
- Suggestions from **later** analysis stay outside the ZIP in `index.sqlite: suggestions` without changing the revision (ADR-0028 item 3).
- **Dismiss** (R-06) records a local decision in `userdata.sqlite: suggestion_decisions`. The ZIP and revision remain unchanged.
- **Record rejection** explicitly creates a claim with `relation = rejected` and the rejected value, a new revision and `changes[].kind = claim_add`.
- **Accept** writes the selected value and applicable supporting claims in a single commit.
- The ZIP stores these forms of provenance.
  - Supporting claims.
  - Inferences made when creating the Asset (provenance).
  - Explicitly saved alternatives.

**Application field.** `user:e3a7b61f-d21d-4a9a-ae19-16d3b165d566` (`enum`, scope `file`) stores the model up axis as `z`, `y`, `x`, `neg_z`, `neg_y` or `neg_x`. The validator treats it like any other field. The application recognizes this ID only with the exact type and scope, all six codes and no default, dependencies or constraints (ADR-0061). It displays Z up for an absent value, an unknown code or an incompatible definition. It warns in the last two cases and refuses to write an incompatible definition. Setting Z up removes the value and keeps the definition.

## 10. `extensions` (§19.4.14, §19.4.16)

```json
"extensions": {
  "org.example.slicer": {
    "schema_version": "2",
    "data": { "…": "any JSON, preserved without loss, including numbers > 2^53" },
    "attachments": [ { "id": "<UUIDv4>", "path": "extensions/org.example.slicer/cache.bin",
                       "size_bytes": "1048576", "sha256": "…" } ],
    "dependencies": { "state": "declared", "refs": [ { "kind": "file", "file_id": "<UUIDv4>", "sha256": "…" } ] }
  }
}
```

- **ExtensionID** = PluginID (O-11, §8). Use reverse domain notation, 3..96 bytes. This proves neither authorship nor trust. A TypeID MAY appear without a corresponding `extensions[PluginID]` section.
- **`schema_version`** is a **required** nonempty string (O-14 item 7). It versions the extension data contract independently of the plugin and ZIP. Examples include `"1"`, `"2"` and `"2.1"`. Do not convert to a number or assume SemVer. The handler defines comparison and migration. Preserve unknown versions and block unsafe writes.
- **`attachments[]`**
  - Each attachment has one owner.
  - Paths MUST stay within `extensions/<own ExtensionID>/`.
  - Full verification includes attachments.
- **Strict envelope** (R-09.9). Only `schema_version`, `data`, `attachments` and `dependencies` are allowed. Only `data` accepts arbitrary plugin JSON. An unknown envelope key in 1.0 is a structural error. Apply the capability matrix to newer minor data (R-09.10). Never discard it to fit the 1.0 schema.
- **`dependencies`** (O-12, ADR-0037 item 3) uses the same form `{state, refs?}` for `extensions.<id>` (all of `data` and `attachments`) and for `custom_values[]` with a plugin TypeID.
  - `none` confirms no dependencies, with `refs` absent or empty. `declared` gives a complete, verifiable, nonempty list. `unknown` means completeness is uncertain and `refs` MAY contain a partial list. An absent object means `unknown` (§19.4.16.3).
  - Each reference is an object selected by `kind`, either `file{file_id, sha256?}`, `group{group_id}` or `field_value{owner_scope, owner_id, field_id}`. Only objects inside the Asset are allowed. No external paths or structural duplicates.
  - Writers sort `refs` by `file < group < field_value`, then bytewise by ID (`file_id` / `group_id` / `(owner_scope, owner_id, field_id)`), then by `sha256`. Readers accept any order (K-9).
  - V2 checks structure and combinations. V3 resolves IDs and hashes (a historical FileID gives `stale`/`source_missing` instead of a current file). V4 checks physical files.
  - Block removal, replacement or remapping of a referenced object for `unknown` or an unverified remapping. Preserve unknown data. `none`/`declared` are source declarations. They provide neither core verification nor proof that cloning is safe (O-07).
  - `derived_from` and `claims.evidence` remain separate mechanisms. Dependencies do not replace them.
- **Without a handler**, writers MUST preserve extension data. If safe preservation is impossible, they MUST NOT write.
- **Number precision** (R-09.8, O-13, ADR-0037 item 4). **All** opaque JSON locations (§2) share this guarantee. They include at least `extensions.*.data`, `custom_values[].value` with a plugin TypeID, `files[].generation.params`, `claims[].value` targeting a plugin TypeID, `field_definitions[].default`/`constraints` for plugin types, `history.entries[].details` and extra keys in `changes[]` (§11).
  - Preserve each number's position and original token, including sign, exponent and trailing zeros. Writers MUST NOT convert a number to a string or `double`. The entire `manifest.json` need not be byte-identical.
  - **S7** established the mechanism (ADR-0038). A strict custom parser builds a DOM for known content and keeps opaque subtrees as original fragments. It revalidates them on output. Before commit, compare all opaque values and number tokens by owner keys. If comparison fails, block writing but allow reading and export. Do not report this limitation as ZIP corruption.

## 11. `history` (§19.4.15)

```json
"history": {
  "entries": [
    { "revision": 1, "operation_id": "<UUIDv4>", "timestamp": "…", "operation": "asset_created",
      "tool": { "application_version": "0.1.0", "profile": { "id": "telegram", "version": 1, "sha256": "…" },
                "handlers": { "archive": "libarchive 3.8.1" }, "exclusion_rules_version": 1 },
      "changes": [ { "kind": "file_add", "target": "<FileID>" } ] }
  ]
}
```

- **Each commit produces one `entries[]` record** with `revision` and `operation_id`.
  - `operation_id` matches `pending_ops.op_id` (ADR-0006, ADR-0015).
  - List changes within the transaction in `changes[]`.
- **Revision 1** includes `asset_created` and `tool`. Record only applicable versions in `tool`. Never invent placeholders.
- Store **operation parameters** in `details` (opaque JSON, §2).
- **Independent copy** (R-07, ADR-0036 item 4). Revision 1 uses `asset_created` with `details = {"creation_kind": "independent_copy", "source_asset": {"asset_id": …, "revision": 12}}`. This entry MUST NOT be compacted. The original ZIP need not remain available. Copying the ZIP file itself leaves the AssetID and revision intact.
- The **base `operation` vocabulary** (O-18 item 4) includes `asset_created{creation_kind?: import|user|independent_copy, source_asset?}`, `files_changed`, `metadata_changed`, `groups_changed`, `previews_changed`, `provenance_changed`, `field_definitions_changed`, `extension_data_changed`, `format_migrated{from, to, steps[]}`, `history_compacted` and `session_committed`. Preserve other valid names as opaque. The core cannot interpret other names matching `^[a-z][a-z0-9_]{0,63}$` or plugin names matching `plugin:<PluginID>:<Key>`. Protect these entries from compaction (ADR-0039 item 6).
- The **`changes[].kind` vocabulary** (ADR-0039 item 5) includes `file_add`, `file_remove`, `file_replace{old_sha256, new_sha256}`, `file_move{old_path}`, `metadata_set`, `group_add`, `group_remove`, `group_change`, `preview_add`, `preview_remove`, `claim_add`, `claim_remove`, `claim_change`, `field_definition_change` and `extension_change`. Preserve other names matching the grammar of `operation` and `plugin:<PluginID>:<Key>` with unknown semantics. Their entries MUST NOT be compacted. Extending this vocabulary requires a minor version.
  - **Known and extra keys in `changes[]`** (ADR-0039 item 5, T-014 B-1). Known keys are `kind` and `target`, plus named base fields when their values are JSON strings. These are `old_sha256` and `new_sha256` for `file_replace`, and `old_path` for `file_move`. The codec reads them into the DOM and V3 checks them (`change_kind_fields`). All other fields, including extra fields of unknown and plugin kinds and non-string values of named fields, are opaque and preserved under §10. V3 rejects a non-string named field as a missing string without exposing the fragment.
  - **Source edits (T-118).** The application records the net changes to each source with `kind = metadata_set` and `target = source:<SourceID>`. `field` remains an extra key. Source-only edits use `provenance_changed` and mixed edits use `session_committed`. History omits previous names and URLs. Adding and removing a source in the same draft leaves no record.

    | Action | Values of `field` in separate `changes[]` records |
    |---|---|
    | Add | `self`, then `kind` and any supplied `name` and `url` |
    | Edit | Only changed fields among `kind`, `name` and `url` |
    | Confirm without editing | `claims` |
    | Remove | `self` only |

- Importing a ready Asset leaves its revision unchanged. The library log records the operation outside the ZIP.
- **Coverage (O-18).** Every revision in `1..asset.revision` MUST appear **exactly once**, either in `entries[]` or in one `compacted_ranges[]` range. No gaps, overlaps or duplicates. Sort both arrays by starting revision. Always keep individual entries for revision 1 (`asset_created`) and the last revision (`revision = asset.revision`, `timestamp = asset.modified_at`).
- **`compacted_ranges[]`** uses `{from_revision, to_revision, summary: {revision_count, operation_counts?}}` with `revision_count = to − from + 1`. `operation_counts` gives exact counts of known operations totaling `revision_count`. A summary cannot replace the original history. Never invent details, operation IDs or timestamps for removed entries.
- **Protect from compaction** `asset_created`, `format_migrated`, `provenance_changed`, `history_compacted`, entries with an unknown `operation`, and entries with `file_remove` or other historical facts whose preservation in `historical_files`, `origin` or `inputs` is unproven. For `session_committed` check every item in `changes[]`.
- Compact only adjacent eligible entries. Never merge previously compacted ranges with new ones. Compaction creates a **separate revision** `history_compacted` with new `operation_id` and `modified_at`. File bytes stay unchanged.
- **1.0 criterion (ADR-0039 item 6).** The Asset MUST have no `extensions` and the entries to compact MUST have no opaque `details` or extra keys in `changes[]`.
- Block compaction if unknown extensions could reference an OperationID, an operation is unfinished or recovery relies on individual `operation_id` values.
- P0 **does not perform compaction**. It supports reading and validating the structure.
- Errors and failed jobs stay out of history.

### 11.1. Independent copy (R-07)

- Assign new UUIDv4 values to FileID, GroupID, PreviewID, InputID, InputObjectID, SourceEntryID, SourceID, AttachmentID, ClaimID and OperationID. Keep FieldID and ExtensionID.
- Remap all normative references (`file_refs`, `previews`, `derived_from`, `file_ref` values, `license.file_ref`, `claims.evidence`, `authors[].id`/`item_id`, `inputs` references and attachment dependencies) using the `old→new` mapping. Run full V1–V4 validation before registration.
- Copy current files, metadata, groups, previews, applicable provenance and safely transferable extensions. Omit old `history.entries`.
- **Refuse** if `historical_files`/`derived_from` cannot be represented faithfully (O-05, O-06) or safe remapping of unknown extensions is unproven (O-07). Never fabricate history. An ordinary ZIP copy remains an alternative.
- Preserve payload bytes and SHA-256. Leave the source unchanged. Do not inherit `userdata.sqlite` data (annotations, collections or Dismiss decisions).

## 12. Validation (§19.4.7)

| Level | Checks |
|---|---|
| V1 | ZIP structure, a single `manifest.json`, JSON syntax and parsing limits |
| V2 | JSON Schema for `format.version` |
| V3 | Semantics (ADR-0037, §§4–11) including claims, `origin`/`inputs`, dependencies, units, constraints, history coverage and times. IDs and paths are unique. Active references resolve (`file_refs`, `previews`, `file_ref`, `primary_id`, `custom_values.field_id`). Groups have no cycles. Check `inputs`↔`origin` links and `historical_files` ∩ `files` = ∅. History includes revision 1, ends at `asset.revision` and has no overlapping ranges. **Claims (R-05)** require a resolvable target. The scope allows the standard field, the defined FieldID allows the scope and `item_id` exists in `authors[]` as applicable. `value` matches the field type and unit. For `supports_selected` a selected value exists. **Tags** have a deferred warning for matching search keys. **Types** require `custom_values` to match base type definitions |
| V4 | Physical checks. Each `files`/`attachments` entry exists and matches its size, CRC and SHA-256. New containers have no opaque entries (§1). Report a status **per stream** of `verified_sha256`, `verified_crc_size_only`, `unverifiable`, `unsupported` or `failed` (O-15) |

- The `quick`, `selective` and `full` modes select V4 coverage independently of the V1–V4 levels.
- **Before committing** a new or modified ZIP, writers MUST run full V1–V4 validation on all registered streams (ADR-0035 item 7).
- Report the levels actually checked **separately** as V1/V2 (structure), V3 (semantics), V4 (physical data) and **plugin-validation** (R-09.7). Without an installed handler, never claim to have verified plugin type or extension semantics.
- **V4 summary (O-15, K-10)**
  - `failed` (measured size, CRC or SHA mismatch, read error or directory conflict) → `Errc::corrupt_data`.
  - `unsupported` (compression method, encryption or unsafe flags) → `Errc::unsupported`.
  - `verified_crc_size_only` and `unverifiable` yield `container_verification = partial` without an error. Potentially unsafe writes remain prohibited.
  - `full` requires every registered stream to be `verified_sha256`, successful structural checks and no opaque streams. `manifest.json` undergoes structural and ZIP checks. It needs no self-hash.
- Error codes
  - `invalid` → `Errc::corrupt_data`.
  - `unsupported` → `Errc::unsupported`.
  - `incomplete` → `Errc::incomplete`.
  - Details use a `message_id` of the form `am.manifest.<code>`.

## 13. Minimal valid manifest

This matches the example in §19.4.19.

```json
{
  "format": { "id": "urn:uuid:0d40b3a5-39ae-48e6-a8e8-da18b1b8c128", "version": { "major": 1, "minor": 0 } },
  "asset": { "id": "550e8400-e29b-41d4-a716-446655440000", "revision": 1,
             "created_at": "2026-11-06T12:00:00Z", "modified_at": "2026-11-06T12:00:00Z" },
  "files": [],
  "history": { "entries": [ { "revision": 1, "operation_id": "550e8400-e29b-41d4-a716-446655440001",
      "timestamp": "2026-11-06T12:00:00Z", "operation": "asset_created",
      "tool": { "application_version": "0.1.0-dev" } } ] }
}
```

The extended example in [`schemas/examples/manifest-1.0.example.json`](../../schemas/examples/manifest-1.0.example.json) shows a RAR import with an excluded entry and a renamed entry, a group, a generated preview, a custom field and a claim.

## 14. Open items before publication of 1.0 (§19.5)

ADR-0037 resolved ID grammars (O-11), `origin`/`inputs` and original names (X-01), the `review` model and target registries (O-01, O-02), unified `dependencies` (O-12), `license`/`links`/`generation`/`schema_version`/`modified_at` (O-14), history structure (O-18), entry classes and V4 (O-15).

ADR-0039 (report 08, 2026-11-12) resolved X-02 details (`dimension`, physical `default`, conversion outside the format), `claims[].unit`, O-18 (`changes[].kind`, plugin `operation`, compaction criterion), O-15 (root, extra fields, legacy), O-14 (`generation.tool`), X-01 (directories) and all [PROPOSAL] items. O-03…O-10 and O-17 fall outside format 1.0 (ADR-0039 item 11).

The remaining steps at that point were as follows.
- Implement V3 rules for ADR-0039 items 2, 4, 5 and 9.
- Build golden ZIPs against the candidate schema (T-013).
- Test the codec and corpus in Windows/Linux CI (T-005, also addressing O-13).
- At publication, rename the schema to `manifest-1.0.schema.json` and add a row to `versioning.md`.
