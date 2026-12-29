#include <gtest/gtest.h>
#include <optional>
#include "fault_world.hpp"
#include "am/foundation/log.hpp"
#include "am/application/library_service.hpp"

namespace {
using namespace fault_test;
struct WriterInfoSink final : am::log::Sink {
  bool seen = false, recovery = false;
  std::optional<am::log::Level> opened;
  am::log::Level min_level() const noexcept override { return am::log::Level::trace; }
  void write(const am::log::Record& record) noexcept override {
    if (record.event == "library.open" && record.component == "catalog") opened = record.level;
    if (record.error && record.error->message_id == "am.library.writer_active") seen = true;
    if (record.error && record.error->message_id == "am.library.recovery_pending")
      recovery = record.level == am::log::Level::warning;
  }
};
struct ResetSink { ~ResetSink() { am::log::set_sink(nullptr); } };
// A1-010: a standalone writer may not bypass the live library's owner lock.
TEST(WriterOwner, StandaloneRepositoryRefusesLibraryAndDescendants) {
  RecordProperty("req","K-123|ADR-0031");
  World w;
  auto library = take(am::library::Library::open(w.root,writable()));
  am::repository::RepositoryOptions o;
  o.capabilities = *writable().capabilities;
  o.library_id = library.config().library_id;
  for (const auto& path : {w.root, w.root / ".am/.am-tmp/standalone"}) {
    auto opened = am::repository::AssetRepository::open_isolated(path,o);
    EXPECT_FALSE(opened);
  }
  EXPECT_FALSE(fs::exists(w.root / ".am/.am-tmp/standalone"));
}
TEST(WriterOwner, PreflightHoldsOwnerAndFailurePreservesDiagnosticsAndDatabases) {
  RecordProperty("req", "K-123|ADR-0031");
  World w;
  const auto diagnostic = bytes(w.root / ".am/library.lock");
  const auto state = hash(w.root / ".am/state.sqlite");
  const auto index = hash(w.root / ".am/index.sqlite");
  const auto user = hash(w.root / ".am/userdata.sqlite");
  bool called = false;
  auto options = writable();
  options.before_write = [&](am::library::Library& before) -> am::Result<void> {
    called = true;
    EXPECT_EQ(before.mode(), am::library::Mode::read_only);
    auto second = am::library::Library::open(w.root, writable());
    EXPECT_FALSE(second);
    if (!second) { EXPECT_EQ(second.error().message_id, "am.library.locked"); }
    EXPECT_EQ(bytes(w.root / ".am/library.lock"), diagnostic);
    return am::Error::make(am::Errc::corrupt_data, "Preflight injection").id("test.preflight");
  };
  auto opened = am::catalog::Catalog::open(w.root, options);
  EXPECT_FALSE(opened);
  EXPECT_TRUE(called);
  EXPECT_EQ(bytes(w.root / ".am/library.lock"), diagnostic);
  EXPECT_EQ(hash(w.root / ".am/state.sqlite"), state);
  EXPECT_EQ(hash(w.root / ".am/index.sqlite"), index);
  EXPECT_EQ(hash(w.root / ".am/userdata.sqlite"), user);
  EXPECT_TRUE(am::catalog::Catalog::open(w.root, writable()));
}
TEST(WriterOwner, LiveReaderReportsInformationWithoutRecoveringOrphansOrJobs) {
  RecordProperty("req", "K-123|ADR-0031");
  World w;
  auto owner = take(am::catalog::Catalog::open(w.root, writable()));
  const auto orphan = w.orphan();
  auto sink = std::make_shared<WriterInfoSink>();
  am::log::set_sink(sink);
  ResetSink reset;
  auto options = writable(); options.mode = am::library::Mode::read_only;
  auto reader = take(am::catalog::Catalog::open(w.root, options));
  bool active = false;
  for (const auto& warning : reader.open_report().warnings) {
    EXPECT_NE(warning.message_id, "am.library.recovery_pending");
    EXPECT_NE(warning.message_id, "am.jobs.recovery_pending");
    if (warning.message_id == "am.library.writer_active") {
      active = true;
      EXPECT_EQ(warning.severity, am::Severity::info);
    }
  }
  EXPECT_TRUE(active);
  // Keep the diagnostic for callers, but do not log our own writer.
  EXPECT_FALSE(sink->seen);
  EXPECT_EQ(sink->opened, am::log::Level::debug);
  EXPECT_TRUE(reader.library().owner().locked);
  EXPECT_TRUE(fs::exists(orphan));
  EXPECT_TRUE(reader.open_report().recovered.empty());
}
TEST(WriterOwner, UnclosedSessionWithoutOwnerStillRequiresRecovery) {
  RecordProperty("req", "K-123|ADR-0031");
  World w; w.unclose();
  auto sink = std::make_shared<WriterInfoSink>();
  am::log::set_sink(sink);
  ResetSink reset;
  auto options = writable(); options.mode = am::library::Mode::read_only;
  auto reader = take(am::catalog::Catalog::open(w.root, options));
  bool pending = false;
  for (const auto& warning : reader.open_report().warnings) {
    EXPECT_NE(warning.message_id, "am.library.writer_active");
    pending |= warning.message_id == "am.library.recovery_pending";
  }
  EXPECT_TRUE(pending);
  EXPECT_TRUE(sink->recovery);
  EXPECT_EQ(sink->opened, am::log::Level::info);
}
TEST(WriterOwner, InformationDoesNotPrecedeExistingLibraryWarnings) {
  RecordProperty("req", "K-123|ADR-0031|K-3");
  World w;
  auto owner = take(am::catalog::Catalog::open(w.root, writable()));
  auto information = take(am::application::inspect_library(w.root));
  ASSERT_EQ(information.diagnostics.size(), 1);
  EXPECT_EQ(information.diagnostics.front().message_id, "am.library.writer_active");
  EXPECT_EQ(information.diagnostics.front().severity, am::Severity::info);
  take(owner.indexer().mark_rebuild_required());
  auto warning = take(am::application::inspect_library(w.root));
  ASSERT_EQ(warning.diagnostics.size(), 2);
  EXPECT_EQ(warning.diagnostics.front().message_id, "am.catalog.rebuild_required");
  EXPECT_EQ(warning.diagnostics.front().severity, am::Severity::warning);
  EXPECT_EQ(warning.diagnostics.back().message_id, "am.library.writer_active");
  EXPECT_EQ(warning.diagnostics.back().severity, am::Severity::info);
}
TEST(WriterOwner, SqliteWriterContentionOffersReadOnlyAndPreservesCause) {
  RecordProperty("req", "K-123|ADR-0031|K-122");
  World w;
  const auto zip = hash(w.zip());
  const auto diagnostic = bytes(w.root / ".am/library.lock");
  auto holder = take(am::db::Connection::open(w.root / ".am/state.sqlite"));
  auto transaction = take(am::db::Transaction::begin(holder));
  auto opened = am::catalog::Catalog::open(w.root, writable());
  ASSERT_FALSE(opened);
  EXPECT_EQ(opened.error().code, am::Errc::locked);
  EXPECT_EQ(opened.error().message_id, "am.library.locked");
  EXPECT_TRUE(opened.error().allows(am::ErrorAction::open_read_only));
  ASSERT_TRUE(opened.error().cause);
  EXPECT_EQ(opened.error().cause->message_id, "am.library.db_error");
  EXPECT_EQ(opened.error().cause->code, am::Errc::locked);
  EXPECT_EQ(hash(w.zip()), zip);
  EXPECT_EQ(bytes(w.root / ".am/library.lock"), diagnostic);
}
} // namespace
