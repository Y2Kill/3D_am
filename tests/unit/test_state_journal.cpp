#include "../support/scratch.hpp"
#include <gtest/gtest.h>
#include "am/storage/db/commit_journal.hpp"
#include "am/foundation/uuid.hpp"
#include <sqlite3.h>
#include <algorithm>
#include <filesystem>
#include <set>

using namespace am::db;
namespace {
std::filesystem::path fresh() { auto p = std::filesystem::path(test_scratch::directory(AM_COMMIT_TEST_ROOT)) / ("journal-" + am::Uuid::v4().to_string()); std::filesystem::create_directories(p); return p; }
PendingOperation row(const std::filesystem::path& root) {
  PendingOperation p; p.op_id = am::Uuid::v4().to_string(); p.asset_id = am::Uuid::v4().to_string(); p.kind = "update";
  p.target_path = root / "asset.zip"; p.temp_path = root / ".am/.am-tmp" / (p.asset_id + "." + p.op_id + ".zip");
  p.base = BaseSnapshot{123, 987654321, std::string(64, 'a'), 7}; p.expected_rev = 7; p.job_id = "job-42"; return p;
}
struct RawDb {
  sqlite3* db = nullptr;
  explicit RawDb(const std::filesystem::path& p) { if (sqlite3_open((p / ".am/state.sqlite").string().c_str(), &db) != SQLITE_OK) throw std::runtime_error("Open test SQLite failed"); }
  ~RawDb() { sqlite3_close(db); }
  int integer(const char* sql) { sqlite3_stmt* s = nullptr; if (sqlite3_prepare_v2(db, sql, -1, &s, nullptr) != SQLITE_OK) throw std::runtime_error(sqlite3_errmsg(db)); const auto code = sqlite3_step(s); const auto result = code == SQLITE_ROW ? sqlite3_column_int(s, 0) : -1; sqlite3_finalize(s); return result; }
};
}
TEST(StateJournal, SchemaVersionTablesAndDurableTransitionsAcrossConnections) {
  RecordProperty("req", "ADR-0006");
  const auto root = fresh(); auto journal = StateJournal::open(root); ASSERT_TRUE(journal) << journal.error().ctx.detail;
  RawDb raw(root); EXPECT_EQ(raw.integer("PRAGMA user_version"), 3);
  for (const auto table : {"pending_ops", "snapshots", "jobs", "op_log", "edit_sessions", "edit_session_files", "pending_ops_new"}) {
    const auto sql = "SELECT count(*) FROM sqlite_master WHERE type='table' AND name='" + std::string(table) + "'"; EXPECT_EQ(raw.integer(sql.c_str()), 1) << table;
  }
  auto p = row(root); ASSERT_TRUE((*journal)->insert(p)); auto another = StateJournal::open(root); ASSERT_TRUE(another);
  auto found = (*another)->find(p.op_id); ASSERT_TRUE(found); ASSERT_TRUE(found->has_value()); EXPECT_EQ((**found).base->size, 123u); EXPECT_EQ((**found).base->mtime_ns, 987654321);
  EXPECT_EQ((**found).job_id, p.job_id); EXPECT_EQ((**found).expected_rev, p.expected_rev); EXPECT_TRUE((**found).started_at.ends_with('Z'));
  NewFileEvidence evidence{321, std::string(64, 'b'), std::string(64, 'c')};
  ASSERT_TRUE((*journal)->advance(p.op_id, CommitState::prepared, CommitState::verified, evidence));
  found = (*another)->find(p.op_id); ASSERT_TRUE(found); ASSERT_TRUE(found->has_value()); EXPECT_EQ((**found).state, CommitState::verified); ASSERT_TRUE((**found).verified);
  EXPECT_EQ((**found).verified->file_sha256, evidence.file_sha256); EXPECT_EQ((**found).verified->manifest_sha256, evidence.manifest_sha256);
  EXPECT_EQ(raw.integer("SELECT count(*) FROM pending_ops_new"), 1); EXPECT_EQ(raw.integer("SELECT count(*) FROM pending_ops WHERE backup_path IS NOT NULL"), 0);
  ASSERT_TRUE((*journal)->advance(p.op_id, CommitState::verified, CommitState::committed)); ASSERT_TRUE((*journal)->advance(p.op_id, CommitState::committed, CommitState::indexed));
  found = (*another)->find(p.op_id); ASSERT_TRUE(found); EXPECT_EQ((**found).state, CommitState::indexed);
  ASSERT_TRUE((*journal)->remove(p.op_id)); auto all = (*another)->list(); ASSERT_TRUE(all); EXPECT_TRUE(all->empty()); EXPECT_EQ(raw.integer("SELECT count(*) FROM pending_ops_new"), 0);
}
// A1-002: legacy paths are data from the source OS, even after a cross-platform move.
TEST(StateJournal, LegacyPathsRecognizeForeignRootsAndAnUnmovedCustomTarget) {
  RecordProperty("req", "ADR-0006");
  const auto root = fresh();
  auto journal = StateJournal::open(root);
  ASSERT_TRUE(journal);
  auto p = row(root);
  ASSERT_TRUE((*journal)->insert(p));
  const auto target = std::filesystem::path("assets") / p.asset_id.substr(34) / (p.asset_id + ".zip");
  const auto temp = p.temp_path.lexically_relative(root);
  RawDb db(root);
  for (const std::string origin : {"/old/library/", "Q:/old/library/", "//host/share/library/", ""}) {
    SCOPED_TRACE(origin);
    std::string stored_target = origin.empty() ? p.target_path.generic_string() : origin + target.generic_string();
    std::string stored_temp = origin.empty() ? p.temp_path.generic_string() : origin + temp.generic_string();
    if (origin.starts_with("Q:") || origin.starts_with("//")) {
      std::replace(stored_target.begin(), stored_target.end(), '/', '\\');
      std::replace(stored_temp.begin(), stored_temp.end(), '/', '\\');
    }
    sqlite3_stmt* update = nullptr;
    ASSERT_EQ(sqlite3_prepare_v2(db.db, "UPDATE pending_ops SET target_path=?,temp_path=?", -1, &update, nullptr), SQLITE_OK);
    sqlite3_bind_text(update, 1, stored_target.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(update, 2, stored_temp.c_str(), -1, SQLITE_TRANSIENT);
    const auto status = sqlite3_step(update);
    sqlite3_finalize(update);
    ASSERT_EQ(status, SQLITE_DONE);
    const auto found = (*journal)->find(p.op_id);
    ASSERT_TRUE(found && found->has_value());
    EXPECT_EQ((**found).temp_path, p.temp_path);
    EXPECT_EQ((**found).target_path, origin.empty() ? p.target_path : root / target);
  }
}
TEST(StateJournal, InvalidTransitionAndVersionDoNotModifyRows) {
  RecordProperty("req", "ADR-0006");
  const auto root = fresh(); auto journal = StateJournal::open(root); ASSERT_TRUE(journal); auto p = row(root); ASSERT_TRUE((*journal)->insert(p));
  for (const auto& states : {std::pair{CommitState::prepared, CommitState::committed}, std::pair{CommitState::verified, CommitState::committed}, std::pair{CommitState::prepared, CommitState::verified}}) {
    auto bad = (*journal)->advance(p.op_id, states.first, states.second); ASSERT_FALSE(bad); EXPECT_EQ(bad.error().code, am::Errc::conflict); EXPECT_EQ(bad.error().message_id, "am.commit.journal_error");
  }
  auto found = (*journal)->find(p.op_id); ASSERT_TRUE(found); EXPECT_EQ((**found).state, CommitState::prepared);
  RawDb raw(root); ASSERT_EQ(sqlite3_exec(raw.db, "PRAGMA user_version=4", nullptr, nullptr, nullptr), SQLITE_OK);
  auto unsupported = StateJournal::open(root); ASSERT_FALSE(unsupported); EXPECT_EQ(unsupported.error().message_id, "am.commit.journal_version"); EXPECT_EQ(unsupported.error().code, am::Errc::unsupported);
  EXPECT_EQ(raw.integer("PRAGMA user_version"), 4);
}
TEST(StateJournal, WholeFileBaseRoundTripsAndOldFormRemainsNull) {
  RecordProperty("req", "K-119|K-120|ADR-0030|ADR-0006");
  const auto root = fresh(); auto journal = StateJournal::open(root); ASSERT_TRUE(journal);
  auto old = row(root); ASSERT_TRUE((*journal)->insert(old));
  auto whole = row(root); whole.kind = "restore_backup"; whole.base->revision.reset();
  whole.base->manifest_sha256.clear(); whole.base->file_sha256 = std::string(64, 'd');
  ASSERT_TRUE((*journal)->insert(whole));
  auto another = StateJournal::open(root); ASSERT_TRUE(another);
  auto found = (*another)->find(whole.op_id); ASSERT_TRUE(found); ASSERT_TRUE(*found);
  EXPECT_EQ((**found).base->file_sha256, whole.base->file_sha256);
  EXPECT_EQ((**found).base->size, whole.base->size);
  EXPECT_EQ((**found).base->mtime_ns, whole.base->mtime_ns);
  EXPECT_TRUE((**found).base->manifest_sha256.empty()); EXPECT_FALSE((**found).base->revision);
  found = (*another)->find(old.op_id); ASSERT_TRUE(found); ASSERT_TRUE(*found);
  EXPECT_FALSE((**found).base->file_sha256); EXPECT_EQ((**found).base->manifest_sha256, old.base->manifest_sha256);
  RawDb raw(root); EXPECT_EQ(raw.integer("SELECT count(*) FROM pending_ops WHERE base_file_sha256 IS NULL"), 1);
}
TEST(StateJournal, EvidenceFailureRollsBackTheStateTransition) {
  RecordProperty("req", "ADR-0006");
  const auto root = fresh(); auto journal = StateJournal::open(root); ASSERT_TRUE(journal); auto p = row(root); ASSERT_TRUE((*journal)->insert(p));
  RawDb raw(root);
  ASSERT_EQ(sqlite3_exec(raw.db, "CREATE TRIGGER reject_evidence BEFORE INSERT ON pending_ops_new BEGIN SELECT RAISE(ABORT,'injected evidence failure'); END", nullptr, nullptr, nullptr), SQLITE_OK);
  NewFileEvidence evidence{321, std::string(64, 'b'), std::string(64, 'c')};
  auto failed = (*journal)->advance(p.op_id, CommitState::prepared, CommitState::verified, evidence);
  ASSERT_FALSE(failed); EXPECT_EQ(failed.error().code, am::Errc::io_error); EXPECT_EQ(failed.error().message_id, "am.commit.journal_error");
  EXPECT_NE(failed.error().ctx.detail.find("injected evidence failure"), std::string::npos);
  auto another = StateJournal::open(root); ASSERT_TRUE(another); auto found = (*another)->find(p.op_id); ASSERT_TRUE(found); ASSERT_TRUE(found->has_value());
  EXPECT_EQ((**found).state, CommitState::prepared); EXPECT_FALSE((**found).verified); EXPECT_EQ(raw.integer("SELECT count(*) FROM pending_ops_new"), 0);
}

TEST(StateJournal, OnlyUnpublishedCreationCanResumeAfterBusyCleanup) {
  RecordProperty("req", "ADR-0025|K-68");
  using namespace std::chrono_literals;
  const auto root = fresh();
  auto opened = StateJournal::open(root, 20ms);
  ASSERT_TRUE(opened);
  auto& journal = **opened;
  auto op = row(root);
  op.kind = "create";
  op.base.reset();
  op.expected_rev.reset();
  ASSERT_TRUE(journal.insert(op));
  RawDb holder(root);
  ASSERT_EQ(sqlite3_exec(holder.db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr), SQLITE_OK);
  NewFileEvidence evidence{5, std::string(64, 'a'), std::string(64, 'b')};
  auto blocked = journal.advance(op.op_id, CommitState::prepared, CommitState::verified, evidence);
  ASSERT_FALSE(blocked);
  EXPECT_EQ(blocked.error().ctx.operation, "journal.before_publish");
  EXPECT_FALSE(journal.remove(op.op_id));
  ASSERT_EQ(sqlite3_exec(holder.db, "ROLLBACK", nullptr, nullptr, nullptr), SQLITE_OK);
  auto other = op;
  other.asset_id = am::Uuid::v4().to_string();
  EXPECT_FALSE(journal.insert(other));
  ASSERT_TRUE(journal.insert(op));
  ASSERT_TRUE(journal.advance(op.op_id, CommitState::prepared, CommitState::verified, evidence));
  EXPECT_FALSE(journal.insert(op));
  ASSERT_EQ(sqlite3_exec(holder.db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr), SQLITE_OK);
  blocked = journal.advance(op.op_id, CommitState::verified, CommitState::committed);
  ASSERT_FALSE(blocked);
  EXPECT_EQ(blocked.error().code, am::Errc::locked);
  EXPECT_TRUE(blocked.error().ctx.operation.empty());
}
