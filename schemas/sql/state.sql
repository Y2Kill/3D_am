-- state.sqlite: OPERATIONAL state of the library: commit journal, job queue, sessions (ADR-0006, 0015).
PRAGMA journal_mode = WAL;
PRAGMA synchronous = FULL;
PRAGMA foreign_keys = ON;
PRAGMA user_version = 3;

-- Journal of unfinished ZIP write operations (ADR-0006 protocol)
CREATE TABLE pending_ops (
  op_id        TEXT PRIMARY KEY,                  -- UUIDv4 = history.entries[].operation_id (ADR-0035 item 4)
  asset_id     TEXT NOT NULL,
  kind         TEXT NOT NULL,                     -- create | update | trash | restore | purge | import_ready | move (ADR-0025)
  target_path  TEXT NOT NULL,
  temp_path    TEXT,
  backup_path  TEXT,
  base_rev     INTEGER,
  base_size    INTEGER, base_mtime_ns INTEGER, base_manifest_sha256 TEXT,
  state        TEXT NOT NULL,                     -- prepared | verified | committed | indexed;
                                                  -- move: copying | copied | verified | registered | source_removed
  target_library_id TEXT,                         -- only for move (ADR-0025 item 9)
  expected_rev INTEGER,                           -- ChangeRequest.expected_rev (ADR-0025 item 5)
  started_at   TEXT NOT NULL,
  updated_at   TEXT NOT NULL,
  job_id       TEXT,
  base_file_sha256 TEXT
);

-- Verified replacement evidence used by the commit journal (ADR-0006).
CREATE TABLE pending_ops_new (
  op_id TEXT PRIMARY KEY REFERENCES pending_ops(op_id) ON DELETE CASCADE,
  new_size INTEGER NOT NULL,
  new_file_sha256 TEXT NOT NULL,
  new_manifest_sha256 TEXT NOT NULL
);

-- Active read snapshots for the "generations" mode (ADR-0025 item 3): the old revision
-- .am/gen/<uuid>.<rev>.zip is deleted once no snapshot uses it. On startup the table
-- is cleared (the reader processes have ended) and unneeded generations are deleted.
CREATE TABLE snapshots (
  asset_id   TEXT NOT NULL,
  revision   INTEGER NOT NULL,
  gen_path   TEXT,                                  -- NULL = the current <uuid>.zip is being read
  holders    INTEGER NOT NULL DEFAULT 0,
  pid        INTEGER NOT NULL,
  opened_at  TEXT NOT NULL,
  PRIMARY KEY (asset_id, revision, pid)
);

-- Background job queue
CREATE TABLE jobs (
  job_id        TEXT PRIMARY KEY,
  parent_id     TEXT REFERENCES jobs(job_id) ON DELETE CASCADE,   -- batch -> subtasks
  type          TEXT NOT NULL,                    -- import.scan | import.asset | convert | thumbs | verify | reanalyze | bulk.meta | ...
  params_json   TEXT NOT NULL,
  state         TEXT NOT NULL,                    -- queued | running | paused | needs_decision | waiting_resources | resource_error | cannot_continue_safely | succeeded | failed | cancelled (ADR-0033)
  priority      INTEGER NOT NULL DEFAULT 0,
  position      INTEGER NOT NULL,
  attempt       INTEGER NOT NULL DEFAULT 0,
  progress_done INTEGER, progress_total INTEGER, progress_unit TEXT,   -- NULL total = indeterminate progress
  stage         TEXT,
  decision_json TEXT,                             -- question to the user and the options (needs_decision)
  result_json   TEXT,                             -- created/updated asset_id, warnings
  error_json    TEXT,
  created_at    TEXT NOT NULL,
  started_at    TEXT, finished_at TEXT
);
CREATE INDEX jobs_state ON jobs(state, priority DESC, position);
CREATE INDEX jobs_parent ON jobs(parent_id);

-- Journal of processing operations (not the same as history inside the ZIP)
CREATE TABLE op_log (
  seq       INTEGER PRIMARY KEY AUTOINCREMENT,
  at        TEXT NOT NULL,
  level     TEXT NOT NULL,                        -- info | warn | error
  job_id    TEXT,
  asset_id  TEXT,
  code      TEXT,
  message   TEXT NOT NULL,
  detail    TEXT
);
CREATE INDEX op_log_job ON op_log(job_id);

-- External editing sessions
CREATE TABLE edit_sessions (
  session_id   TEXT PRIMARY KEY,
  asset_id     TEXT NOT NULL,
  base_rev     INTEGER NOT NULL,
  workdir      TEXT NOT NULL,                     -- <lib>/.am/sessions/<8hex>
  state        TEXT NOT NULL,                     -- active | reviewing | committed | abandoned
  app_hint     TEXT,
  created_at   TEXT NOT NULL,
  updated_at   TEXT NOT NULL
);
CREATE TABLE edit_session_files (
  session_id TEXT NOT NULL REFERENCES edit_sessions(session_id) ON DELETE CASCADE,
  rel_path   TEXT NOT NULL,                       -- path inside workdir
  file_id    TEXT,                                -- FileID (UUIDv4); NULL for files added by hand
  size       INTEGER NOT NULL,
  mtime_ns   INTEGER NOT NULL,
  sha256     TEXT NOT NULL,
  PRIMARY KEY (session_id, rel_path)
);

-- Library-local operational setting; excluded from ordinary backup/restore.
CREATE TABLE backup_schedule (
  singleton INTEGER PRIMARY KEY CHECK(singleton = 1),
  target_path TEXT NOT NULL,
  interval_seconds INTEGER NOT NULL CHECK(interval_seconds >= 3600),
  include_trash INTEGER NOT NULL CHECK(include_trash IN (0,1)),
  verify_source INTEGER NOT NULL CHECK(verify_source IN (0,1)),
  last_run INTEGER,
  last_success INTEGER,
  last_failure INTEGER,
  last_error TEXT,
  last_job_id TEXT,
  last_finished_attempt INTEGER
);
