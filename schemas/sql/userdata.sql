-- userdata.sqlite: IRREPLACEABLE user data of the library (ADR-0007).
-- Included in backups (VACUUM INTO). Cannot be rebuilt from the ZIPs.
PRAGMA journal_mode = WAL;
PRAGMA synchronous = FULL;
PRAGMA foreign_keys = ON;
PRAGMA user_version = 2;

-- Registry of relations between assets and of conclusions
CREATE TABLE relations (
  rel_id      TEXT PRIMARY KEY,                   -- UUIDv7 (outside the ZIP, ADR-0035 item 4)
  a_asset     TEXT NOT NULL, a_rev INTEGER NOT NULL, a_ref TEXT,   -- ref: NULL=asset | FileID | GroupID (UUIDv4)
  b_asset     TEXT NOT NULL, b_rev INTEGER NOT NULL, b_ref TEXT,
  kind        TEXT NOT NULL,                      -- duplicate | related | not_duplicate | deferred | scale_of | variant_of | addon_of
  status      TEXT NOT NULL DEFAULT 'current',    -- current | stale (the revision has changed)
  note        TEXT,
  evidence    TEXT,                               -- JSON: methods and scores at the time of the decision
  created_at  TEXT NOT NULL,
  updated_at  TEXT NOT NULL,
  CHECK (a_asset < b_asset OR (a_asset = b_asset AND ifnull(a_ref,'') < ifnull(b_ref,'')))
);
CREATE UNIQUE INDEX relations_pair ON relations(a_asset, ifnull(a_ref,''), b_asset, ifnull(b_ref,''), kind);
CREATE INDEX relations_b ON relations(b_asset);

-- Virtual collections and favorites
CREATE TABLE collections (
  coll_id    TEXT PRIMARY KEY,
  name       TEXT NOT NULL,
  parent_id  TEXT REFERENCES collections(coll_id) ON DELETE CASCADE,
  kind       TEXT NOT NULL DEFAULT 'manual',      -- manual | favorites
  sort_order INTEGER NOT NULL DEFAULT 0,
  created_at TEXT NOT NULL
);
CREATE TABLE collection_items (
  coll_id  TEXT NOT NULL REFERENCES collections(coll_id) ON DELETE CASCADE,
  asset_id TEXT NOT NULL,                         -- no FK: the asset may be in the trash or temporarily missing
  added_at TEXT NOT NULL,
  position INTEGER,
  PRIMARY KEY (coll_id, asset_id)
);

-- Personal flags survive trash and temporary absence, like collection items.
CREATE TABLE attention_marks (
  asset_id   TEXT PRIMARY KEY NOT NULL,
  note       TEXT,
  created_at TEXT NOT NULL,
  updated_at TEXT NOT NULL
);

-- Saved searches
CREATE TABLE saved_searches (
  search_id  TEXT PRIMARY KEY,
  name       TEXT NOT NULL,
  query_json TEXT NOT NULL,                       -- conditions, filters, scope, sorting, view
  created_at TEXT NOT NULL,
  updated_at TEXT NOT NULL
);

-- Tag dictionary, synonyms
CREATE TABLE tag_dict (
  tag        TEXT PRIMARY KEY,                    -- canonical normalized form
  display    TEXT NOT NULL,
  color      TEXT,
  created_at TEXT NOT NULL
);
CREATE TABLE tag_aliases (
  alias TEXT PRIMARY KEY,
  tag   TEXT NOT NULL REFERENCES tag_dict(tag) ON UPDATE CASCADE ON DELETE CASCADE
);

-- Semantic tag relations (ADR-0028): applied only after the user decides.
CREATE TABLE tag_relations (
  tag_a    TEXT NOT NULL REFERENCES tag_dict(tag) ON UPDATE CASCADE ON DELETE CASCADE,
  tag_b    TEXT NOT NULL REFERENCES tag_dict(tag) ON UPDATE CASCADE ON DELETE CASCADE,
  kind     TEXT NOT NULL,                         -- synonym | related | parent (tag_a is the parent of tag_b)
  status   TEXT NOT NULL DEFAULT 'proposed',      -- proposed | accepted | rejected
  source   TEXT,                                  -- user | handler id
  created_at TEXT NOT NULL,
  PRIMARY KEY (tag_a, tag_b, kind)
);

-- Category catalog of the library
CREATE TABLE category_tree (
  path        TEXT PRIMARY KEY,                   -- Canonical JSON array of path segments; legacy paths use '/'.
  display     TEXT NOT NULL,
  sort_order  INTEGER NOT NULL DEFAULT 0
);

-- Catalog of user field definitions of the library (ADR-0035 item 9).
-- The portable definition lives in the ZIP (field_definitions[]); this is a catalog for the GUI.
CREATE TABLE field_defs (
  field_id        TEXT PRIMARY KEY,               -- user:<uuid> | plugin:<id>:<key>
  schema_revision INTEGER NOT NULL,
  name            TEXT NOT NULL,
  type            TEXT NOT NULL,                  -- one of 11 built-in types | plugin:<PluginID>:<TypeKey> (ADR-0036 item 6)
  scopes          TEXT NOT NULL,                  -- JSON: ["asset","group","file"]
  dimension       TEXT,
  unit            TEXT,
  options_json    TEXT,                           -- [{id, label, deprecated?}]
  definition_json TEXT NOT NULL,                  -- full definition as in the manifest
  created_at      TEXT NOT NULL,
  updated_at      TEXT NOT NULL
);

-- User decisions on analyzer suggestions (ADR-0036 item 3, R-06). DRAFT CONTRACT.
-- Source of truth for Dismiss: survives a rebuild of index.sqlite and is part of the backup.
-- Does not refer to index.sqlite (including suggestions.id, which is a rebuildable rowid).
-- The candidate_key/basis_key algorithms and value canonicalization are open (O-03, O-04), so
-- the keys have no uniqueness constraints; decisions are looked up by the index below.
CREATE TABLE suggestion_decisions (
  decision_id   TEXT PRIMARY KEY,                 -- UUIDv7 (an ID outside the ZIP, ADR-0035 item 4)
  asset_id      TEXT NOT NULL,                    -- AssetID; the decision stays if the ZIP is temporarily unavailable
  owner_scope   TEXT NOT NULL,                    -- asset | group | file: owner of the target metadata
  owner_id      TEXT NOT NULL,                    -- AssetID | GroupID | FileID
  target_json   TEXT NOT NULL,                    -- typed target claims.target (ADR-0036 item 1)
  value_json    TEXT,                             -- the rejected typed value (NULL for scope = asset_field_value)
  candidate_key TEXT NOT NULL,                    -- hash of (AssetID, target, value); algorithm: O-03
  basis_key     TEXT,                             -- hash of the basis (input data); algorithm: O-03; NULL for asset_field_value
  decision      TEXT NOT NULL DEFAULT 'dismissed', -- dismissed (other decisions when the model grows)
  scope         TEXT NOT NULL DEFAULT 'current_basis', -- current_basis | asset_field_value
  handler       TEXT,                             -- analyzer and version, for diagnostics only, not part of the key
  handler_version TEXT,
  created_at    TEXT NOT NULL,
  note          TEXT
);
CREATE INDEX suggestion_decisions_lookup ON suggestion_decisions(asset_id, candidate_key);

-- Saved state of the duplicate review
CREATE TABLE dedup_reviews (
  review_id  TEXT PRIMARY KEY,
  name       TEXT,
  params     TEXT NOT NULL,
  cursor     TEXT,
  created_at TEXT NOT NULL,
  updated_at TEXT NOT NULL
);
