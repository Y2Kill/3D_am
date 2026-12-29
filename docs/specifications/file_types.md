# File types · registry 1

MUST means required, MUST NOT means prohibited, SHOULD means recommended and MAY means permitted.

The registry defines import detection and the order of formats in the catalog (T-091). [Manifest 1.0](container_manifest_v1.md#6-files-and-historical_files-1944-19413) has an open vocabulary. Stored IDs MAY be absent from the registry.

## Extensions and classes

Every ID also serves as an extension. The table lists all additional aliases in version 1. Use the suffix after the last period in the final component of the original name. Ignore ASCII case. An empty base name or suffix yields no type.

| Class in display order | Canonical IDs | Additional aliases |
|---|---|---|
| mesh | `3mf`, `blend`, `fbx`, `obj`, `ply`, `stl` | [blend1 → blend](https://docs.blender.org/manual/en/latest/troubleshooting/recover.html) |
| cad | `step` | [stp → step](https://thangs.com/resources/help-center) |
| slicer | `chitubox`, `ctb`, `gcode`, `lys`, `lyt` | — |
| image | `bmp`, `gif`, `jpeg`, `png`, `tiff`, `webp` | [jpg and jpe → jpeg, tif → tiff](https://github.com/apple/cups/blob/master/conf/mime.types) |
| video | `mp4` | — |
| doc | `pdf`, `txt` | — |
| other | `mtl`, `url` | — |

Class determines display order only. [Selective export](export.md#export-v2) has separate criteria.

## Detection when creating an Asset

For a disk file or ZIP entry, use the total size and the first 64 KiB of uncompressed data, or the whole file if shorter. Take the sample while hashing without an extra read. Check the following signatures in order and stop at the first match. Offsets start at the beginning of the file. A signature match does not guarantee file integrity.

| ID | Signature | Source |
|---|---|---|
| png | `89 50 4E 47 0D 0A 1A 0A` | [WHATWG](https://mimesniff.spec.whatwg.org/#matching-an-image-type-pattern) |
| jpeg | `FF D8 FF` | [WHATWG](https://mimesniff.spec.whatwg.org/#matching-an-image-type-pattern) |
| gif | `GIF87a` or `GIF89a` | [WHATWG](https://mimesniff.spec.whatwg.org/#matching-an-image-type-pattern) |
| webp | `RIFF`, four arbitrary bytes, `WEBP` | [WebP RIFF](https://developers.google.com/speed/webp/docs/riff_container) |
| pdf | `%PDF-` | [WHATWG](https://mimesniff.spec.whatwg.org/) |
| blend | `BLENDER` | [Blender](https://github.com/blender/blender/blob/main/source/blender/blenloader_core/BLO_core_blend_header.hh) |
| mp4 | Sample of at least 12 bytes. The first uint32 BE gives the box length, a multiple of four within the sample. Offset 4 MUST contain `ftyp`. The `mp4` prefix MUST appear in the major brand at offset 8 or a compatible brand in the box starting at offset 16 in steps of 4. Skip the version field. Neither `avif` nor `heic` alone matches. | [WHATWG §6.2.1](https://mimesniff.spec.whatwg.org/#signature-for-mp4), [MP4RA](https://mp4ra.org/registered-types/brands) |
| ctb | First uint32 LE equals `0x12FD0086`, `0x12FD0106` or `0xFF220810` | [UVtools](https://github.com/sn4k3/UVtools/blob/master/UVtools.Core/FileFormats/ChituboxFile.cs#L32-L64) |
| stl | Binary, including headers starting with `solid`. At least 84 bytes available. Size equals 84 + 50 × N, where N is the uint32 LE at offset 80. | [Library of Congress](https://www.loc.gov/preservation/digital/formats/fdd/fdd000505.shtml) |
| stl | ASCII starting with `solid` and containing `facet` in the sample. The substring match ignores ASCII case. | [Library of Congress](https://www.loc.gov/preservation/digital/formats/fdd/fdd000506.shtml) |

A separate rule for [3MF](https://github.com/3MFConsortium/spec_core/blob/master/3MF%20Core%20Specification.md) uses scan confirmation. Check for an OPC relationship to an existing model part, falling back to the `3D/3dmodel.model` part. A confirmed package yields `3mf` by signature without reopening. A ZIP header alone is insufficient.

- Use only the extension for 7z and RAR entries at any nesting depth, including non-solid archives. This takes precedence even for a confirmed 3MF inside such archives.
- Otherwise a signature match gives `by: signature`. If the extension identifies a different known ID, the result's `candidates[].warnings[]` receives `file_type_mismatch` with `message_id = am.import.run.file_type_mismatch`, `file_id`, `extension_id` and `signature_id`. Import continues.
- Without a match, a known extension gives `by: extension`. For example, registry 1 has no signatures for [CHITUBOX projects](https://docs.chitubox.com/en-US/chitubox-basic/latest/introduction) or [Lychee scenes](https://support.mango3d.io/support/solutions/articles/79000151876-lys-and-lyt-scene-files-what-s-the-difference-). Omit the field if neither method identifies a type.
- Import never assigns `by: user`. A ready Asset ZIP keeps its original manifest.

## Catalog and existing libraries

Option B preserves any stored `files[].type.id`. Only when `type` is absent and `storage_path` starts with `content/` does the index infer an ID from that path's extension. Untyped files under `generated/` and `extensions/` do not participate. `files.type_id` contains only the stored ID.

Each exact ID occurs once in `assets.formats`. Sort by class in table order, then by ID in byte order. Stored aliases keep their spelling and the canonical ID's class, so `jpg` and `jpeg` can be separate facet values. Legacy IDs use mesh for `mesh.*`, `project.blend` and `project.3mf`, image for `image.*`, slicer for `slice.*` and doc for `doc.*`. Assign all other unknown IDs to other. The set of IDs in `asset_formats` matches the array. The index does not store the origin of an inferred value separately.

On the first writable open of a healthy index (this rule arrived with index v4), a missing or outdated `file_types_version` key in `meta` triggers recomputation from `assets.manifest_json` in one transaction. This reads no ZIPs. If results change, increment the index generation once. A full rebuild sets the version in its own transaction. Readers see the existing projection. Opening a newer version does not downgrade it.

An older v4 writer can later update individual rows under the old rules without resetting the key. To restore consistency, run `am library rebuild` with the current application version.
