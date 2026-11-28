#include <gtest/gtest.h>
#include "fault_world.hpp"

namespace {
using namespace fault_test;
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
    if (!second) EXPECT_EQ(second.error().message_id, "am.library.locked");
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
  EXPECT_TRUE(reader.library().owner().locked);
  EXPECT_TRUE(fs::exists(orphan));
  EXPECT_TRUE(reader.open_report().recovered.empty());
}
TEST(WriterOwner, UnclosedSessionWithoutOwnerStillRequiresRecovery) {
  RecordProperty("req", "K-123|ADR-0031");
  World w; w.unclose();
  auto options = writable(); options.mode = am::library::Mode::read_only;
  auto reader = take(am::catalog::Catalog::open(w.root, options));
  bool pending = false;
  for (const auto& warning : reader.open_report().warnings) {
    EXPECT_NE(warning.message_id, "am.library.writer_active");
    pending |= warning.message_id == "am.library.recovery_pending";
  }
  EXPECT_TRUE(pending);
}
} // namespace
