#include <gtest/gtest.h>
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
}  // namespace
