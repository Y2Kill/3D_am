#include <gtest/gtest.h>
#include <semaphore>
#include "../support/scratch.hpp"
#include "../performance/gen_library/plan.hpp"
#include "am/application/library_list.hpp"
#include "am/foundation/uuid.hpp"

namespace {
namespace fs = std::filesystem;
namespace app = am::application;
namespace query = am::catalog::query;
using am::library::Library;
using perf::take;

fs::path scratch() {
  return test_scratch::directory(test_scratch::project() / ".cache/t112") / am::Uuid::v4().to_string();
}
Library reader(const fs::path& path) {
  am::library::OpenOptions options;
  options.mode = am::library::Mode::read_only;
  return take(Library::open(path, options));
}

TEST(MultiLibrary, LegacyReaderWriterAndInvalidEntry) {
  RecordProperty("req", "K-62");
  const auto dir = scratch();
  app::ConfigLocation loc{dir, dir, app::ConfigSource::portable};
  fs::create_directories(dir);
  const auto first = take(Library::init(dir / "one"));
  const auto other = take(Library::init(dir / "two", {"Two"}));
  const auto legacy = "version=1\npath='one'\nlibrary_id='" + first.library_id + "'\nextra=37\n";
  auto list = take(app::parse_libraries(loc, legacy));
  ASSERT_EQ(list.entries.size(), 1u);
  EXPECT_EQ(list.entries.front().path, dir / "one");
  take(list.connect(reader(dir / "two")));
  auto text = take(app::format_libraries(loc, list, legacy));
  EXPECT_NE(text.find("[[connected]]"), text.npos);
  EXPECT_NE(text.find("extra"), text.npos);
  // Exercise the unchanged T-070 codec, which only knows the current library.
  app::UserConfig old;
  const auto file = app::ConfigFile::libraries;
  take(app::parse_config(file, text, old));
  EXPECT_EQ(old.library_id, first.library_id);
  old.library_path = "moved";
  auto saved = take(app::format_config(file, old, text));
  saved.insert(saved.find("[[connected]]"), "[[connected]]\npath=3\n");
  auto restored = take(app::parse_libraries(loc, saved));
  ASSERT_EQ(restored.warnings.size(), 1u);
  ASSERT_EQ(restored.entries.size(), 2u);
  EXPECT_EQ(restored.entries[0].path, dir / "moved");
  EXPECT_EQ(restored.entries[1].library_id, other.library_id);
  EXPECT_EQ(restored.entries[1].path, dir / "two");
  EXPECT_EQ(restored.entries[1].name, "Two");
  EXPECT_TRUE(restored.disconnect(other.library_id));
  EXPECT_EQ(take(app::format_libraries(loc, restored, saved)).find("connected"), std::string::npos);
}

TEST(MultiLibrary, DuplicateMoveAndWrongIdentity) {
  RecordProperty("req", "K-62");
  auto dir = scratch();
  fs::create_directories(dir);
  auto id = take(Library::init(dir / "one")).library_id;
  app::LibraryList list;
  take(list.connect(reader(dir / "one")));
  fs::copy(dir / "one", dir / "copy", fs::copy_options::recursive);
  auto duplicate = list.connect(reader(dir / "copy"));
  ASSERT_FALSE(duplicate);
  EXPECT_NE(duplicate.error().ctx.detail.find("/one"), std::string::npos);
  EXPECT_NE(duplicate.error().ctx.detail.find("/copy"), std::string::npos);
  fs::rename(dir / "one", dir / "new");
  take(Library::init(dir / "one"));
  EXPECT_FALSE(list.connect(reader(dir / "one")));
  EXPECT_FALSE(list.relocate(id, reader(dir / "one")));
  take(list.relocate(id, reader(dir / "new")));
  ASSERT_EQ(list.entries.size(), 1u);
  EXPECT_EQ(list.entries.front().path, dir / "new");
  EXPECT_TRUE(list.disconnect(id));
  EXPECT_TRUE(list.entries.empty());
}

query::LibraryRef create_library(const fs::path& root) {
  fs::create_directories(root.parent_path());
  const auto config = take(Library::init(root, {"Named"}));
  auto catalog = take(am::catalog::Catalog::open(root, perf::options(true)));
  take(catalog.indexer().rebuild());
  return {config.library_id, root, config.name};
}

TEST(MultiLibrary, StatesAndNoIndexRepair) {
  RecordProperty("req", "K-62");
  const auto root = scratch();
  auto good = create_library(root / "good");
  auto wrong = create_library(root / "wrong");
  wrong.library_id = am::Uuid::v7().to_string();
  auto missing = create_library(root / "missing");
  fs::remove(missing.path / ".am/index.sqlite");
  fs::create_directory(root / "bad");
  perf::write(root / "bad/am-library.toml", "broken");
  fs::create_directory(root / "new");
  perf::write(root / "new/am-library.toml", "format='am-library'\nschema_version=10\n");
  auto opened = take(query::open_libraries({good, wrong, missing, {{}, root / "absent", {}},
                                            {{}, root / "bad", {}}, {{}, root / "new", {}}}));
  ASSERT_EQ(opened.size(), 6u);
  EXPECT_TRUE(opened.front().reader);
  EXPECT_FALSE(opened.front().stamp.instance.empty());
  EXPECT_EQ(opened[1].ref.library_id, wrong.library_id);
  EXPECT_FALSE(fs::exists(missing.path / ".am/index.sqlite"));
  const char* expected[]{"available", "wrong_library", "index_unusable", "offline", "damaged", "unsupported_version"};
  for (std::size_t i = 0; i < opened.size(); ++i) {
    EXPECT_EQ(query::state_name(opened[i].state), expected[i]) << opened[i].message_id;
    EXPECT_EQ(opened[i].message_id.empty(), i == 0);
  }
}

TEST(MultiLibrary, SlowPathDoesNotDelayNotificationOrAllowConcurrentRetry) {
  RecordProperty("req", "K-62");
  using namespace std::chrono_literals;
  struct Block {
    std::binary_semaphore started{0}, release{0}, finished{0};
    std::atomic<int> calls{0};
  };
  auto block = std::make_shared<Block>();
  const auto root = scratch();
  const auto good = create_library(root / "good");
  const query::LibraryRef slow{{}, root / "slow", {}};
  query::OpenPolicy policy;
  policy.timeout = 30s;
  policy.before_open = [block, slow](const auto& ref, std::stop_token) {
    if (ref.path != slow.path) return;
    if (++block->calls == 1) {
      block->started.release();
      block->release.acquire();
      block->finished.release();
    }
  };
  std::stop_source stop;
  policy.on_ready = [&](const auto& opened) {
    EXPECT_TRUE(opened.reader);
    EXPECT_TRUE(block->started.try_acquire_for(30s));
    stop.request_stop();
  };
  auto cancelled = query::open_libraries({slow, good}, stop.get_token(), policy);
  EXPECT_FALSE(cancelled);
  policy.on_ready = {};
  policy.timeout = 50ms;
  auto retry = take(query::open_libraries({slow}, {}, policy));
  EXPECT_EQ(retry.front().state, query::LibraryState::offline);
  EXPECT_EQ(retry.front().message_id, "am.query.open_timeout");
  EXPECT_EQ(block->calls, 1);
  block->release.release();
  EXPECT_TRUE(block->finished.try_acquire_for(30s));
}

TEST(MultiLibrary, ProcessCanExitWithBlockedOpen) {
  RecordProperty("req", "K-62");
  EXPECT_EXIT({
    auto blocked = std::make_shared<std::binary_semaphore>(0);
    query::OpenPolicy policy;
    policy.timeout = std::chrono::milliseconds(100);
    policy.before_open = [blocked](const auto&, std::stop_token) { blocked->acquire(); };
    auto result = query::open_libraries({{{}, "blocked", {}}}, {}, policy);
    std::exit(result && result->front().state == query::LibraryState::offline ? 0 : 1);
  }, ::testing::ExitedWithCode(0), "");
}
}  // namespace
