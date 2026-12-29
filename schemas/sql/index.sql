-- index.sqlite: REBUILDABLE library index (ADR-0007).
-- May be deleted at any time: `am library rebuild` restores it from the asset ZIPs.
-- Fields follow the asset manifest format 1.0 (ADR-0035, schemas/manifest-1.0.schema.json).
--
-- uint64 sizes (O-16, ADR-0037 item 10): canonical decimal TEXT COLLATE BINARY with a CHECK
-- (digits only, no leading zeros, at most 20 digits, not above 18446744073709551615).
-- NULL = unknown, '0' = known zero. Order and compare by (length(x), x);
-- CAST, SUM(), TOTAL() and double are forbidden: exact sums are computed in C++ with overflow checks.
-- Rebuilding the index after a schema change alters neither the ZIPs nor their revisions.
PRAGMA journal_mode = WAL;
PRAGMA foreign_keys = ON;
PRAGMA user_version = 5;

CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT NOT NULL);
INSERT INTO meta VALUES ('minhash_algo','minhash-v1;k=128;bands=32x4;mix=splitmix64;key=sha256be8');
INSERT INTO meta VALUES ('name_key_algo','simple-casefold;unicode=17.0.0');

-- One row per asset ZIP found in the library
CREATE TABLE assets (
  asset_id        TEXT PRIMARY KEY,               -- UUIDv4 (ADR-0035)
  revision        INTEGER NOT NULL,
  rel_path        TEXT NOT NULL UNIQUE,           -- assets/xx/<uuid>.zip or trash/<uuid>.zip
  in_trash        INTEGER NOT NULL DEFAULT 0,
  zip_size        TEXT COLLATE BINARY NOT NULL    -- ZIP size on the filesystem, uint64 (O-16)
                  CHECK (typeof(zip_size) = 'text' AND length(zip_size) BETWEEN 1 AND 20 AND zip_size NOT GLOB '*[^0-9]*'
                         AND (zip_size = '0' OR substr(zip_size, 1, 1) <> '0')
                         AND (length(zip_size) < 20 OR zip_size <= '18446744073709551615')),
  zip_mtime_ns    INTEGER NOT NULL,               -- quick change check
  manifest_sha256 TEXT NOT NULL,
  set_sha256      TEXT,
  format_major    INTEGER NOT NULL,
  format_minor    INTEGER NOT NULL,
  title           TEXT,
  description     TEXT,
  created_at      TEXT NOT NULL,
  modified_at     TEXT NOT NULL,
  incomplete      INTEGER NOT NULL DEFAULT 0,     -- derived: 1 if any Input has completeness IN ('incomplete','unknown') (X-01, K-2)
  health          TEXT NOT NULL DEFAULT 'ok',     -- ok | warn | corrupt | unsupported | missing
  health_detail   TEXT,                           -- diagnostics, for example content_bytes_overflow (K-3)
  stream_damage   INTEGER NOT NULL DEFAULT 0,     -- health_detail comes from a failed V4 stream check
  primary_preview TEXT,                           -- FileID of the previews.primary_id file
  file_count      INTEGER NOT NULL DEFAULT 0,
  content_bytes   TEXT COLLATE BINARY             -- sum of files[].size_bytes (K-3), computed in C++; NULL: unknown or beyond uint64 (+ diagnostic)
                  CHECK (content_bytes IS NULL OR (typeof(content_bytes) = 'text' AND length(content_bytes) BETWEEN 1 AND 20
                         AND content_bytes NOT GLOB '*[^0-9]*' AND (content_bytes = '0' OR substr(content_bytes, 1, 1) <> '0')
                         AND (length(content_bytes) < 20 OR content_bytes <= '18446744073709551615'))),
  size_len        INTEGER GENERATED ALWAYS AS (length(content_bytes)) VIRTUAL,
  formats         TEXT,                           -- JSON array of type ids
  manifest_json   TEXT NOT NULL                   -- full copy for json_extract queries
);
CREATE INDEX assets_set_sha256 ON assets(set_sha256);
CREATE INDEX assets_title ON assets(title COLLATE NOCASE, asset_id);
CREATE INDEX assets_size ON assets(size_len, content_bytes, asset_id);
CREATE INDEX assets_files ON assets(file_count, asset_id);
-- The reader uses these exact expressions from the embedded schema (index_date_key).
CREATE INDEX assets_created ON assets(
  (substr(created_at,1,19)||rtrim(rtrim(substr(created_at,20,length(created_at)-20),'0'),'.')), asset_id, in_trash);
CREATE INDEX assets_modified ON assets(
  (substr(modified_at,1,19)||rtrim(rtrim(substr(modified_at,20,length(modified_at)-20),'0'),'.')), asset_id);
CREATE INDEX assets_trash ON assets(in_trash, asset_id);

-- Binary uniqueness preserves case for facets. Only the filter folds ASCII case.
CREATE TABLE asset_formats (
  asset_id TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE,
  type_id  TEXT NOT NULL,
  PRIMARY KEY (asset_id, type_id)
) WITHOUT ROWID;
CREATE INDEX asset_formats_type ON asset_formats(type_id COLLATE NOCASE, asset_id);

-- Current files: only files[] of the manifest. The size is an exact uint64 string (O-16).
CREATE TABLE files (
  asset_id     TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE,
  file_id      TEXT NOT NULL,                     -- FileID, UUIDv4
  storage_path TEXT NOT NULL,
  name         TEXT NOT NULL,                     -- basename of storage_path (for search)
  size         TEXT COLLATE BINARY NOT NULL
               CHECK (typeof(size) = 'text' AND length(size) BETWEEN 1 AND 20 AND size NOT GLOB '*[^0-9]*'
                      AND (size = '0' OR substr(size, 1, 1) <> '0')
                      AND (length(size) < 20 OR size <= '18446744073709551615')),
  name_key     TEXT NOT NULL,
  sha256       TEXT NOT NULL,
  origin_kind  TEXT NOT NULL,                     -- imported | user_added | generated
  type_id      TEXT,
  PRIMARY KEY (asset_id, file_id)
);
CREATE INDEX files_sha ON files(sha256);
CREATE INDEX files_name_size ON files(name_key, length(size), size);

-- Import history: inputs[].entries[]: original names, CRC and the fate of every entry.
-- file_id is historical and may refer to a deleted file.
CREATE TABLE input_entries (
  asset_id   TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE,
  entry_id   TEXT NOT NULL,                       -- SourceEntryID, UUIDv4
  input_id   TEXT NOT NULL,
  object_id  TEXT NOT NULL,
  src_path   TEXT NOT NULL,
  src_name   TEXT NOT NULL,                       -- basename of the source path (for search)
  entry_kind TEXT NOT NULL,                       -- file | directory (X-01)
  size       TEXT COLLATE BINARY                  -- NULL = unknown size (O-16)
             CHECK (size IS NULL OR (typeof(size) = 'text' AND length(size) BETWEEN 1 AND 20 AND size NOT GLOB '*[^0-9]*'
                    AND (size = '0' OR substr(size, 1, 1) <> '0')
                    AND (length(size) < 20 OR size <= '18446744073709551615'))),
  crc32      TEXT,
  result     TEXT NOT NULL,                       -- included | included_renamed | excluded | unavailable | failed | not_processed
  file_id    TEXT,
  PRIMARY KEY (asset_id, entry_id)
);
CREATE INDEX input_entries_name_size ON input_entries(src_name COLLATE NOCASE, length(size), size);
CREATE INDEX input_entries_crc_size ON input_entries(crc32, length(size), size) WHERE crc32 IS NOT NULL;

-- Input objects (archives, volumes, files), to answer whether an archive was seen before: inputs[].objects[]
CREATE TABLE input_objects (
  asset_id      TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE,
  object_id     TEXT NOT NULL,                    -- InputObjectID, UUIDv4
  input_id      TEXT NOT NULL,
  kind          TEXT NOT NULL,                    -- file | directory | archive | multivolume_archive
  volume_index  INTEGER NOT NULL DEFAULT -1,      -- -1 = not a volume; otherwise volumes[].index (from 0, X-01)
  original_name TEXT NOT NULL,
  name_key      TEXT NOT NULL,
  size          TEXT COLLATE BINARY               -- NULL = unknown size (O-16)
                CHECK (size IS NULL OR (typeof(size) = 'text' AND length(size) BETWEEN 1 AND 20 AND size NOT GLOB '*[^0-9]*'
                       AND (size = '0' OR substr(size, 1, 1) <> '0')
                       AND (length(size) < 20 OR size <= '18446744073709551615'))),
  sha256        TEXT,
  PRIMARY KEY (asset_id, object_id, volume_index)
);
CREATE INDEX input_objects_sha ON input_objects(sha256);
CREATE INDEX input_objects_name_size ON input_objects(name_key, length(size), size);

CREATE TABLE sources (
  asset_id  TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE,
  source_id TEXT NOT NULL,
  kind      TEXT NOT NULL,
  name      TEXT,
  url       TEXT,
  PRIMARY KEY (asset_id, source_id)
);
CREATE INDEX sources_name ON sources(name COLLATE NOCASE);
CREATE INDEX sources_asset_name ON sources(asset_id, name);

CREATE TABLE asset_tags (
  asset_id  TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE,
  tag       TEXT NOT NULL,                        -- Original spelling from the manifest
  tag_key   TEXT NOT NULL,                        -- ADR-0052, Unicode 17.0.0
  PRIMARY KEY (asset_id, tag)
);
CREATE INDEX asset_tags_key ON asset_tags(tag_key,tag,asset_id);

CREATE TABLE asset_categories (
  asset_id TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE,
  path     TEXT NOT NULL,                         -- "Figures/Anime"
  PRIMARY KEY (asset_id, path)
);
CREATE INDEX asset_categories_path ON asset_categories(path);

-- custom_values[] (EAV for filters; a derived index)
CREATE TABLE asset_fields (
  asset_id   TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE,
  scope      TEXT NOT NULL,                       -- asset | group | file
  owner_id   TEXT NOT NULL,                       -- AssetID | GroupID | FileID
  field_id   TEXT NOT NULL,                       -- user:<uuid> | plugin:<id>:<key>
  type_id    TEXT,                                -- field type from field_definitions (built-in or plugin TypeID)
  num        REAL,                                -- for filters; the exact value is in txt. Not set for a plugin TypeID
  txt        TEXT,                                -- for a plugin TypeID: raw JSON for display only (ADR-0036 item 6)
  unit       TEXT,
  PRIMARY KEY (asset_id, scope, owner_id, field_id)
);
CREATE INDEX asset_fields_num ON asset_fields(field_id, num);
CREATE INDEX asset_fields_txt ON asset_fields(field_id, txt);

-- Full text: title, description, authors, tags, sources
-- FTS rowids are addressed directly. Multi-row FTS tables use indexed ownership maps.
-- Insert the owner first; use its fts_rowid for the corresponding FTS row.
CREATE TABLE fts_names_owner (
  fts_rowid INTEGER PRIMARY KEY,
  asset_id TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE
);
CREATE INDEX fts_names_owner_asset ON fts_names_owner(asset_id);
CREATE TABLE fts_docs_owner (
  fts_rowid INTEGER PRIMARY KEY,
  asset_id TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE
);
CREATE INDEX fts_docs_owner_asset ON fts_docs_owner(asset_id);

CREATE VIRTUAL TABLE fts_assets USING fts5(asset_id UNINDEXED, title, description, authors, tags, sources, tokenize = 'unicode61 remove_diacritics 2');
-- Substring search in file and archive names
CREATE VIRTUAL TABLE fts_names USING fts5(asset_id UNINDEXED, name, tokenize = 'trigram');
-- Document text (plugin)
CREATE VIRTUAL TABLE fts_docs USING fts5(asset_id UNINDEXED, file_id UNINDEXED, body, tokenize = 'unicode61 remove_diacritics 2');

-- Features for similarity search
CREATE TABLE image_hashes (
  asset_id TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE,
  ref      TEXT NOT NULL, -- FileID from files[]; previews also use FileID
  sha256   TEXT NOT NULL,
  algo_ver INTEGER NOT NULL,
  phash    INTEGER NOT NULL,                      -- 64 bits
  dhash    INTEGER NOT NULL,
  w INTEGER, h INTEGER,
  ph0 INTEGER GENERATED ALWAYS AS ((phash >>  0) & 65535) VIRTUAL,  -- multi-index hashing
  ph1 INTEGER GENERATED ALWAYS AS ((phash >> 16) & 65535) VIRTUAL,
  ph2 INTEGER GENERATED ALWAYS AS ((phash >> 32) & 65535) VIRTUAL,
  ph3 INTEGER GENERATED ALWAYS AS ((phash >> 48) & 65535) VIRTUAL,
  PRIMARY KEY (asset_id, ref)
);
CREATE INDEX ih0 ON image_hashes(ph0);
CREATE INDEX ih1 ON image_hashes(ph1);
CREATE INDEX ih2 ON image_hashes(ph2);
CREATE INDEX ih3 ON image_hashes(ph3);

CREATE TABLE mesh_features (
  asset_id   TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE,
  file_id    TEXT NOT NULL,
  sha256     TEXT NOT NULL,                       -- cache by content: no recomputation after a move
  triangles  INTEGER,
  area       REAL, volume REAL,
  ext_sorted TEXT,                                -- JSON [a,b,c]: extents after PCA, descending
  d2_hist    BLOB,                                -- 64 x uint8
  geom_fp    TEXT,                                -- hash of quantized geometry (independent of triangle order)
  algo_ver   INTEGER NOT NULL,
  PRIMARY KEY (asset_id, file_id)
);
CREATE INDEX mesh_fp ON mesh_features(geom_fp);

-- MinHash over the set of file sha256 of an asset (fast partial overlap of kits)
CREATE TABLE asset_lsh (
  band INTEGER NOT NULL,
  bucket INTEGER NOT NULL,
  asset_id TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE,
  PRIMARY KEY (band, bucket, asset_id)
);

CREATE INDEX asset_lsh_asset ON asset_lsh(asset_id);

CREATE TABLE asset_minhash (
  asset_id TEXT PRIMARY KEY REFERENCES assets(asset_id) ON DELETE CASCADE,
  sig      BLOB NOT NULL                          -- 128 x uint32
);

-- Suggestions of later analysis (ADR-0028): reproducible data, not part of the ZIP,
-- they do not change the revision. id is a local rowid and is never referenced from outside.
-- The Dismiss decision is stored in userdata.sqlite: suggestion_decisions (ADR-0036 item 3);
-- state here is a derived status, computed on display or reindexing.
CREATE TABLE suggestions (
  id              INTEGER PRIMARY KEY,
  asset_id        TEXT NOT NULL REFERENCES assets(asset_id) ON DELETE CASCADE,
  owner_scope     TEXT NOT NULL,                  -- asset | group | file
  owner_id        TEXT NOT NULL,                  -- AssetID | GroupID | FileID
  target_json     TEXT NOT NULL,                  -- typed claims.target: {"kind":"standard","field":"tags"} | {"kind":"custom","field_id":...}
  value_json      TEXT NOT NULL,
  handler         TEXT NOT NULL,
  handler_version TEXT NOT NULL,
  basis           TEXT,
  confidence      TEXT,                           -- decimal string 0..1, only for methods with a meaningful score
  content_key     TEXT NOT NULL,                  -- preimage of basis_key
  candidate_key   TEXT NOT NULL,                  -- (AssetID, target, value); algorithm: O-03
  basis_key       TEXT NOT NULL,                  -- basis; algorithm: O-03
  created_at      TEXT NOT NULL,
  state           TEXT NOT NULL DEFAULT 'open'    -- open | dismissed: DERIVED from userdata.suggestion_decisions
);
CREATE INDEX suggestions_asset ON suggestions(asset_id, owner_scope, owner_id);
CREATE INDEX suggestions_candidate ON suggestions(asset_id, candidate_key);
