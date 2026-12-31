#include <gtest/gtest.h>
#include <semaphore>
#include <thread>
#include "am/application/library_service.hpp"
#include <fstream>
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

#ifdef _WIN32
TEST(MultiLibrary, RenameWithReader) {
  RecordProperty("req", "K-62|ADR-0054");
  const auto dir = test_scratch::directory(test_scratch::project() / ".cache/t141") / am::Uuid::v4().to_string();
  fs::create_directories(dir);
  const auto config = take(Library::init(dir, {"Original"}));
  const auto file = dir / "am-library.toml";
  for (bool release : {true, false}) {
    std::jthread readerThread;
    HANDLE handle = INVALID_HANDLE_VALUE;
    auto hold = [&]() -> am::Result<void> {
      handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
      if (handle == INVALID_HANDLE_VALUE) return am::Error::make(am::Errc::io_error, "Reader failed");
      if (release) readerThread = std::jthread([handle] {
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        CloseHandle(handle);
      });
      return {};
    };
    const auto result = app::rename_library(dir, release ? "Changed" : "Blocked",
                                             config.library_id, perf::options(true), hold);
    ASSERT_NE(handle, INVALID_HANDLE_VALUE);
    if (release) {
      readerThread.join();
      ASSERT_TRUE(result);
    } else {
      CloseHandle(handle);
      ASSERT_FALSE(result);
      EXPECT_EQ(result.error().message_id, "am.library.io_error");
    }
    EXPECT_EQ(reader(dir).config().name, "Changed");
    for (const auto& item : fs::directory_iterator(dir / ".am/.am-tmp"))
      EXPECT_NE(item.path().extension(), ".toml");
  }
}
#endif

TEST(MultiLibrary, Rename) {
  RecordProperty("req", "K-62|ADR-0054");
  auto dir = scratch();
  fs::create_directories(dir);
  auto config = take(Library::init(dir, {"Original"}));
  const auto file = dir / "am-library.toml";
  std::ofstream(file, std::ios::app) << "\n[extension]\nkeep = 123\n";
  auto read = [&] { std::ifstream f(file); return std::string(std::istreambuf_iterator<char>(f), {}); };
  const auto before = read();
  auto options = perf::options(true);
  auto fail = []() -> am::Result<void> { return am::Error::make(am::Errc::io_error, "Injected failure"); };
  EXPECT_FALSE(app::rename_library(dir, "", {}, options));
  EXPECT_TRUE(app::rename_library(dir, "Original", {}, options, fail));
  EXPECT_FALSE(app::rename_library(dir, "Other", {}, options, fail));
  {
    auto locked = take(Library::open(dir, options));
    EXPECT_FALSE(app::rename_library(dir, "Other", {}, options));
  }
  auto ro = options;
  ro.capabilities->writable = false;
  EXPECT_FALSE(app::rename_library(dir, "Other", {}, ro));
  EXPECT_EQ(before, read());
  ASSERT_TRUE(app::rename_library(dir, "Київ", config.library_id, options));
  auto lib = reader(dir);
  EXPECT_EQ(lib.config().library_id, config.library_id);
  EXPECT_EQ(lib.config().name, "Київ");
  EXPECT_EQ(lib.config().created_at, config.created_at);
  EXPECT_NE(read().find("keep = 123"), std::string::npos);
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
  auto old = create_library(root / "old");
  {
    auto db = take(am::db::Connection::open(old.path / ".am/index.sqlite"));
    take(db.exec("PRAGMA user_version=1"));
  }
  auto missing = create_library(root / "missing");
  fs::remove(missing.path / ".am/index.sqlite");
  fs::create_directory(root / "bad");
  perf::write(root / "bad/am-library.toml", "broken");
  fs::create_directory(root / "new");
  perf::write(root / "new/am-library.toml", "format='am-library'\nschema_version=10\n");
  auto opened = take(query::open_libraries({good, wrong, missing, {{}, root / "absent", {}},
                                            {{}, root / "bad", {}}, {{}, root / "new", {}}, old}));
  ASSERT_EQ(opened.size(), 7u);
  EXPECT_TRUE(opened.front().reader);
  EXPECT_FALSE(opened.front().stamp.instance.empty());
  EXPECT_EQ(opened[1].ref.library_id, wrong.library_id);
  EXPECT_FALSE(fs::exists(missing.path / ".am/index.sqlite"));
  const char* expected[]{"available", "wrong_library", "index_unusable", "offline", "damaged", "unsupported_version", "index_unusable"};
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
  policy.open = [block, slow](const auto& ref, std::stop_token) -> query::OpenPolicy::Reader {
    if (ref.path != slow.path) return {};
    if (++block->calls == 1) {
      block->started.release();
      block->release.acquire();
      block->finished.release();
    }
    return {};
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
    policy.open = [blocked](const auto&, std::stop_token) -> query::OpenPolicy::Reader {
      blocked->acquire();
      return {};
    };
    auto result = query::open_libraries({{{}, "blocked", {}}}, {}, policy);
    std::exit(result && result->front().state == query::LibraryState::offline ? 0 : 1);
  }, ::testing::ExitedWithCode(0), "");
}

using query::Json;
using am::db::Connection;

query::LibraryRef populated(const fs::path& root, int number) {
  auto ref = create_library(root);
  auto db = take(Connection::open(root / ".am/index.sqlite"));
  // Deliberately repeat all asset IDs across libraries. Every tier includes
  // ties within a library and across the union.
  take(db.exec(R"sql(
    WITH RECURSIVE seq(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM seq WHERE i<10)
    INSERT INTO assets(asset_id,revision,rel_path,zip_size,zip_mtime_ns,manifest_sha256,format_major,format_minor,
                       title,created_at,modified_at,file_count,content_bytes,manifest_json)
    SELECT printf('00000000-0000-4000-8000-%012d',i),1,i,'1',0,'test',1,0,
           CASE i%7 WHEN 0 THEN 'Blue' WHEN 1 THEN 'blue' WHEN 2 THEN 'Бета' WHEN 3 THEN 'бета'
                    WHEN 4 THEN '' WHEN 5 THEN 'z' END,
           printf('2026-01-01T00:00:0%d.200Z',i%3),printf('2026-02-01T00:00:0%dZ',i%4),
           CASE i%3 WHEN 0 THEN 0 WHEN 1 THEN 11 ELSE 2 END,
           CASE i%5 WHEN 0 THEN '18446744073709551615' WHEN 1 THEN '2' WHEN 2 THEN '10' WHEN 3 THEN '0' END,
           '{}' FROM seq;
    INSERT INTO fts_assets(rowid,asset_id,title,description)
      SELECT rowid,asset_id,title,CASE WHEN rowid%2=0 THEN 'blue' END FROM assets;
    INSERT INTO asset_categories SELECT asset_id,'["A/B","C"]' FROM assets WHERE rowid<=4;
    INSERT INTO asset_formats SELECT asset_id,'stl' FROM assets WHERE rowid<=4;
    INSERT INTO sources SELECT asset_id,'s','test','Same',NULL FROM assets WHERE rowid<=4;
    INSERT INTO sources SELECT asset_id,'s2','test','Same',NULL FROM assets WHERE rowid<=4;
  )sql"));
  const auto local = "local" + std::to_string(number);
  take(db.exec("INSERT INTO asset_tags SELECT asset_id,'" + local + "','" + local + "' FROM assets WHERE rowid<=6"));
  const std::string spelling = number == 0 ? "Blue" : "blue";
  take(db.exec("INSERT INTO asset_tags SELECT asset_id,'" + spelling + "','blue' FROM assets WHERE rowid<=5"));
  if (!number) {
    take(db.exec("INSERT INTO asset_tags SELECT asset_id,'BLUE','blue' FROM assets WHERE rowid=1;"
                 "INSERT INTO asset_fields(asset_id,scope,owner_id,field_id,txt) SELECT asset_id,'asset',asset_id,"
                 "'user:00000000-0000-4000-8000-000000000001','test' FROM assets WHERE rowid=1"));
    auto ud = take(Connection::open(root / ".am/userdata.sqlite"));
    take(ud.exec("INSERT INTO tag_dict(tag,display,created_at) VALUES('blue','Other display','t'),('sky','Sky','t');"
                 "INSERT INTO tag_aliases(alias,tag) VALUES('ocean','blue');"
                 "INSERT INTO tag_relations(tag_a,tag_b,kind,status,created_at) "
                 "VALUES ('blue','sky','synonym','accepted','t');"
                 "INSERT INTO collections(coll_id,name,created_at) VALUES('chosen','Chosen','today');"
                 "INSERT INTO collection_items(coll_id,asset_id,added_at) "
                 "VALUES('chosen','00000000-0000-4000-8000-000000000000','today')"));
  }
  return ref;
}

auto contents(const fs::path& root) {
  std::map<fs::path, std::string> files;
  for (const auto& entry : fs::recursive_directory_iterator(root)) {
    if (!entry.is_regular_file()) continue;
    // A WAL reader may leave empty sidecars. Pending content would be a write.
    const auto name = entry.path().filename().string();
    if (name.ends_with(".sqlite-shm") || (name.ends_with(".sqlite-wal") && !entry.file_size())) continue;
    std::ifstream file(entry.path(), std::ios::binary);
    if (!file) throw std::runtime_error("Unreadable test file");
    files[entry.path()] = perf::sha(std::string(std::istreambuf_iterator<char>(file), {}));
  }
  return files;
}

TEST(MultiLibrary, EveryPageMatchesOneSQLiteOrderBy) {
  RecordProperty("req", "K-62|ADR-0044");
  auto root = scratch();
  fs::create_directories(root);
  auto oracle = take(Connection::open(root / "reference.sqlite"));
  take(oracle.exec("CREATE TABLE combined(lib,id,title,bytes,files,added,modified,rank)"));
  std::vector<query::LibraryRef> refs;
  for (int n = 0; n < 5; ++n) {
    auto ref = populated(root / "libs" / std::to_string(n), n);
    refs.push_back(ref);
    {
      auto attach = take(oracle.prepare("ATTACH DATABASE ? AS other"));
      // Connection::open uses native filenames, not SQLite URI mode.
      const auto filename = (ref.path / ".am/index.sqlite").u8string();
      take(attach.bind(1, std::string(filename.begin(), filename.end())));
      take(attach.step());
    }
    take(oracle.exec("INSERT INTO combined SELECT '" + ref.library_id + "',asset_id,title,content_bytes,"
                     "file_count,created_at,modified_at,CASE WHEN lower(title)='blue' THEN 3 "
                     "WHEN rowid%2=0 THEN 2 ELSE 1 END FROM other.assets; DETACH DATABASE other"));
    if (n != 1 && n != 4) continue;
    // These fixtures are frozen for the ordering oracle. Avoid compiling
    // the manifest validator at every page boundary in a debug build.
    std::map<std::string, query::OpenPolicy::Reader> readers;
    for (const auto& item : refs) {
      am::library::OpenOptions options;
      options.mode = am::library::Mode::read_only;
      options.capabilities.emplace().writable = false;
      readers[item.library_id] = std::make_shared<Library>(take(Library::open(item.path, options)));
    }
    query::OpenPolicy policy;
    policy.open = [readers](const auto& item, std::stop_token) { return readers.at(item.library_id); };
    const auto before = contents(root / "libs");
    for (const std::string key : {"title", "size", "files", "added", "modified", "relevance"}) {
      for (const std::string dir : {"asc", "desc"}) {
        const std::string order = " " + dir;
        std::string expr = key + order;
        if (key == "title") expr = "title COLLATE NOCASE" + order + " NULLS LAST";
        if (key == "size") expr = "length(bytes)" + order + " NULLS LAST,bytes" + order;
        if (key == "relevance") expr = "rank" + order + ",added DESC";
        auto stmt = take(oracle.prepare("SELECT lib,id FROM combined ORDER BY " + expr + ",lib" + order + ",id" + order));
        std::vector<std::string> expected;
        while (take(stmt.step()) == am::db::Step::row) expected.push_back(take(stmt.text(0)) + take(stmt.text(1)));
        ASSERT_EQ(expected.size(), refs.size() * 11);
        auto q = take(query::parse("blue OR health:ok"));
        q["scope"] = "all";
        q["sort"] = {{"key", key}, {"dir", dir}};
        for (int limit : {1, 7, 50}) {
          SCOPED_TRACE(key + order + " x " + std::to_string(limit) + " in " + std::to_string(refs.size()));
          query::MultiQuery request;
          request.limit = limit;
          std::vector<std::string> actual;
          do {
            auto page = take(request.run(refs, q, {}, policy));
            ASSERT_FALSE(page.at("rows").empty());
            for (const auto& row : page.at("rows"))
              actual.push_back(row.at("library_id").get<std::string>() + row.at("asset_id").get<std::string>());
            ASSERT_LE(actual.size(), expected.size());
            if (page.at("next_cursor").is_null()) break;
            ASSERT_EQ(page.at("rows").size(), static_cast<std::size_t>(limit));
            request.after = page.at("next_cursor").get<std::string>();
          } while (true);
          ASSERT_EQ(actual, expected);
        }
      }
    }
    EXPECT_EQ(contents(root / "libs"), before);
  }
}

TEST(MultiLibrary, AggregateBeforeLimitAndLocalDictionary) {
  RecordProperty("req", "K-62|ADR-0052");
  const auto root = scratch();
  std::vector refs{populated(root / "a", 0), populated(root / "b", 1)};
  const auto before = contents(root);
  query::MultiQuery request;
  request.count = true;
  request.facets = {"tag", "source", "category", "format", "review", "health"};
  request.facet_limit = 1;
  auto all = take(query::parse(""));
  all["scope"] = "all";
  std::string snapshot;
  request.on_snapshot = [&](std::string_view id) { snapshot = id; };
  auto totals = take(request.run(refs, all));
  ASSERT_FALSE(snapshot.empty());
  const auto first = snapshot;
  auto field = request;
  field.facets = {"tag"};
  EXPECT_EQ(take(field.run(refs, all)).at("facets").at("tag"), totals.at("facets").at("tag"));
  EXPECT_EQ(snapshot, first);
  EXPECT_TRUE(field.run(refs, take(query::parse("tag:sky"))));
  EXPECT_NE(snapshot, first);
  EXPECT_EQ(totals.at("count"), 22);
  auto groups = totals.at("facets");
  EXPECT_EQ(groups.at("tag"), Json::parse(R"([{"value":"Blue","count":10}])"));
  EXPECT_EQ(groups.at("source"), Json::parse(R"([{"value":"Same","count":8}])"));
  EXPECT_EQ(groups.at("category"), Json::parse(R"([{"value":["A/B","C"],"count":8}])"));
  EXPECT_EQ(groups.at("format")[0].at("count"), 8);
  EXPECT_EQ(groups.at("health")[0].at("count"), 22);
  EXPECT_EQ(groups.at("review")[0].at("count"), 0);
  request.facets.clear();
  auto count = [&](const std::string& text) { return take(request.run(refs, take(query::parse(text)))).at("count"); };
  EXPECT_EQ(count("tag:BLUE"), 10);
  EXPECT_EQ(count("tag:sky"), 5);
  EXPECT_EQ(count("tag:ocean"), 5);
  EXPECT_EQ(count("collection:chosen"), 1);
  EXPECT_EQ(count("-collection:chosen"), 21);
  EXPECT_EQ(count("field:user:00000000-0000-4000-8000-000000000001"), 1);
  EXPECT_EQ(contents(root), before);
  {
    auto db = take(Connection::open(refs.back().path / ".am/index.sqlite"));
    take(db.exec("UPDATE meta SET value=value+1 WHERE key='index_generation'"));
  }
  EXPECT_TRUE(field.run(refs, all));
  EXPECT_NE(snapshot, first);
  refs.push_back(populated(root / "c", 2));
  request.facets = {"tag"};
  auto filtered = take(request.run(refs, take(query::parse("collection:chosen"))));
  EXPECT_EQ(filtered.at("facets").at("tag")[0].at("value"), "blue");
}

TEST(MultiLibrary, WriteDuringSlowOpenIsVisible) {
  RecordProperty("req", "K-62");
  const auto root = scratch();
  const auto first = populated(root / "a", 0), second = populated(root / "b", 1);
  query::OpenPolicy policy;
  policy.on_ready = [&](const auto& opened) {
    if (opened.ref.library_id != first.library_id) return;
    auto db = take(Connection::open(first.path / ".am/index.sqlite"));
    take(db.exec("BEGIN;UPDATE assets SET in_trash=1 WHERE rowid<=4;"
                 "UPDATE meta SET value='321' WHERE key='index_generation';COMMIT;"
                 "PRAGMA wal_checkpoint(PASSIVE)"));
  };
  query::MultiQuery request;
  request.count = true;
  const auto result = take(request.run({first, second}, take(query::parse("")), {}, policy));
  EXPECT_EQ(result.at("count"), 18);
  EXPECT_EQ(result.at("libraries")[0].at("index_generation"), 321);
}

TEST(MultiLibrary, StaleMembershipGenerationAndInstance) {
  RecordProperty("req", "K-62");
  auto root = scratch();
  auto first = populated(root / "a", 0), second = populated(root / "b", 1);
  auto q = take(query::parse(""));
  query::MultiQuery request;
  request.limit = 1;
  auto all = q;
  all["scope"] = "all";
  auto single = take(request.run({first}, all));
  auto legacy = take(take(query::Service::open(first.path)).page(q, 1));
  EXPECT_EQ(single["rows"], legacy["rows"]);
  EXPECT_EQ(single["next_cursor"], legacy["next_cursor"]);
  auto start = [&] {
    request.after.clear();
    request.after = take(request.run({first, second}, q)).at("next_cursor").get<std::string>();
  };
  start();
  EXPECT_TRUE(request.run({second, first}, q));
  EXPECT_EQ(take(query::Service::open(first.path)).page(q, 1, request.after).error().message_id,
            "am.query.cursor_stale");
  EXPECT_EQ(request.run({first}, q).error().message_id, "am.query.cursor_stale");
  EXPECT_EQ(request.run({first, second}, take(query::parse("blue"))).error().message_id, "am.query.cursor_stale");
  for (auto change : {"index_generation", "index_instance"}) {
    start();
    auto db = take(Connection::open(second.path / ".am/index.sqlite"));
    take(db.exec(std::string("UPDATE meta SET value='321' WHERE key='") + change + "'"));
    EXPECT_EQ(request.run({first, second}, q).error().message_id, "am.query.cursor_stale");
  }
  start();
  fs::rename(second.path, root / "away");
  EXPECT_EQ(request.run({first, second}, q).error().message_id, "am.query.cursor_stale");
  start();
  fs::rename(root / "away", second.path);
  EXPECT_EQ(request.run({first, second}, q).error().message_id, "am.query.cursor_stale");
  request.after.clear();
  std::stop_source stop;
  query::Execution exec{stop.get_token(), {}, [&](const auto&) { stop.request_stop(); }};
  auto cancelled = request.run({first, second}, q, exec);
  ASSERT_FALSE(cancelled);
  EXPECT_EQ(cancelled.error().code, am::Errc::cancelled);
}
}  // namespace
