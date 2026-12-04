#include "../support/scratch.hpp"
#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <nlohmann/json.hpp>
#include <numeric>
#include <set>

#include "../../src/storage/archive/host_process.hpp"
#include "am/foundation/paths.hpp"
#include "am/storage/archive/host_client.hpp"
#include "am/storage/asset_zip/sha256.hpp"
#ifdef _WIN32
#include <windows.h>
#endif
namespace {
using namespace am;
using namespace am::archive;
namespace fs = std::filesystem;
using Json = nlohmann::json;
std::string sha(const std::vector<std::byte>& bytes) {
  auto h = asset_zip::Sha256::create();
  if (!h || !h->update(bytes)) throw std::runtime_error("SHA failed");
  auto digest = h->finish();
  if (!digest) throw std::runtime_error("SHA failed");
  std::string out;
  constexpr char hex[] = "0123456789abcdef";
  for (auto b : *digest) {
    auto n = std::to_integer<unsigned>(b);
    out += hex[n >> 4];
    out += hex[n & 15];
  }
  return out;
}
Json cases() {
  std::ifstream in(fs::path(AM_ARCHIVE_FIXTURES) / "cases.json");
  return Json::parse(in).at("cases");
}
std::vector<fs::path> volumes(const Json& c) {
  std::vector<fs::path> out;
  for (const auto& path : c.at("volumes"))
    out.push_back(fs::path(AM_ARCHIVE_FIXTURES) / fs::path(std::u8string(reinterpret_cast<const char8_t*>(
                                                      path.get_ref<const std::string&>().c_str()))));
  return out;
}
TEST(ArchiveEngine, HandshakeIdentifiesTheBuiltLibrary) {
  RecordProperty("req", "ADR-0040|K-32");
  auto info = ArchiveHostClient::engine();
  ASSERT_TRUE(info) << to_log_string(info.error());
  EXPECT_EQ(info->protocol, 1);
  EXPECT_EQ(info->engine, "7-zip");
  EXPECT_EQ(info->version, "26.04");
  EXPECT_EQ(info->sha256.size(), 64);
}
TEST(ArchiveEngine, Rar5UsedVolumeNumbersRejectGapsRepeatsAndReverseOrder) {
  RecordProperty("req", "SC-6|SC-13|ADR-0040");
  const auto root=fs::path(AM_ARCHIVE_FIXTURES)/"t044-copy-set";
  const std::vector<fs::path> all{root/"X.rar",root/"X (2).rar",root/"X (3).rar"};
  for(const auto& [paths,id]:std::vector<std::pair<std::vector<fs::path>,std::string>>{
        {{all[0],all[2]},"am.archive.volume_missing"},
        {{all[1],all[0],all[2]},"am.archive.volume_order"},
        {{all[0],all[0],all[2]},"am.archive.volume_order"}}) {
    auto client=ArchiveHostClient::start();ASSERT_TRUE(client);
    auto result=client->open(paths);ASSERT_FALSE(result);
    EXPECT_EQ(result.error().message_id,id);
  }
  auto client=ArchiveHostClient::start();ASSERT_TRUE(client);
  auto result=client->open(all);ASSERT_TRUE(result)<<to_log_string(result.error());
  EXPECT_EQ(result->used_volumes,3u);
}
TEST(ArchiveEngine, OpenLimitsCarryTheirExactNames) {
  RecordProperty("req", "ADR-0040|K-37");
  for(const bool names:{false,true}) {
    HostOptions options;
    if(names) options.limits.max_name_bytes=1; else options.limits.max_entries=1;
    auto client=ArchiveHostClient::start(options);ASSERT_TRUE(client);
    auto opened=client->open({fs::path(AM_ARCHIVE_FIXTURES)/"7z-solid/set.7z"});
    ASSERT_FALSE(opened);
    EXPECT_EQ(opened.error().message_id,"am.import.limit_exceeded");
    EXPECT_EQ(opened.error().ctx.detail,names?"max_name_bytes":"max_entries");
  }
}
TEST(ArchiveEngine, StartHeaderCrcIsCheckedBeforeExtentAndSixteenByteFirstVolumeStillOpens) {
  RecordProperty("req", "ADR-0040|K-37|K-38");
  const auto work = test_scratch::directory(AM_ARCHIVE_TEST_ROOT);
  fs::create_directories(work);
  std::ifstream input(fs::path(AM_ARCHIVE_FIXTURES) / "7z-solid/set.7z", std::ios::binary);
  const std::string bytes((std::istreambuf_iterator<char>(input)), {});
  ASSERT_GT(bytes.size(), 32);
  auto corrupt = bytes;
  corrupt[12] ^= 0x40;
  const auto damaged = work / "start-crc.7z";
  { std::ofstream out(damaged, std::ios::binary); out.write(corrupt.data(), static_cast<std::streamsize>(corrupt.size())); }
  auto bad = ArchiveHostClient::start();
  ASSERT_TRUE(bad);
  auto opened = bad->open({damaged});
  ASSERT_FALSE(opened);
  EXPECT_EQ(opened.error().message_id, "am.archive.corrupt");
  const auto first = work / "short.7z.001", rest = work / "short.7z.002";
  { std::ofstream out(first, std::ios::binary); out.write(bytes.data(), 16); }
  { std::ofstream out(rest, std::ios::binary); out.write(bytes.data() + 16, static_cast<std::streamsize>(bytes.size() - 16)); }
  auto good = ArchiveHostClient::start();
  ASSERT_TRUE(good);
  auto valid = good->open({first, rest});
  ASSERT_TRUE(valid) << to_log_string(valid.error());
  ASSERT_EQ(valid->volumes.size(), 2);
  EXPECT_EQ(valid->used_volumes, 2);
  EXPECT_EQ(valid->volumes[0].size, 16);
  std::vector<std::uint32_t> indices;
  for (const auto& entry : valid->entries) if (!entry.is_dir) indices.push_back(entry.index);
  auto extracted = good->extract(indices, [](auto, auto) -> Result<void> { return {}; });
  ASSERT_TRUE(extracted);
  EXPECT_TRUE(extracted->success());
}
TEST(ArchiveEngine, EveryWholeFixtureHasExactInputNamesSizesAndSha256) {
  RecordProperty("req", "ADR-0040|K-32|K-33|K-37|K-38");
  for (const auto& c : cases()) {
    if (c.at("expect") != "ok") continue;
    SCOPED_TRACE(c.at("name").get<std::string>());
    auto client = ArchiveHostClient::start();
    ASSERT_TRUE(client) << to_log_string(client.error());
    auto opened = client->open(volumes(c));
    ASSERT_TRUE(opened) << to_log_string(opened.error());
    if (c.contains("tail_bytes")) {
      EXPECT_EQ(opened->tail_bytes, c.at("tail_bytes").get<std::uint64_t>());
    }
    for (const auto& volume : opened->volumes)
      if (opened->format == "7z") {
        EXPECT_FALSE(volume.first);
        EXPECT_FALSE(volume.last);
      }
    std::vector<std::uint32_t> indices;
    std::set<std::string> directories;
    std::map<std::uint32_t, std::vector<std::byte>> bytes;
    for (const auto& e : opened->entries)
      if (!e.is_dir) {
        indices.push_back(e.index);
        bytes[e.index];
      } else {
        auto path = e.path;
        std::replace(path.begin(), path.end(), '\\', '/');
        directories.insert(path);
      }
    EXPECT_EQ(directories, c.at("directories").get<std::set<std::string>>());
    EXPECT_EQ(opened->entries.size(), c.at("directories").size() + c.at("files").size());
    auto extracted = client->extract(indices, [&](auto i, auto chunk) -> Result<void> {
      bytes[i].insert(bytes[i].end(), chunk.begin(), chunk.end());
      return {};
    });
    ASSERT_TRUE(extracted) << to_log_string(extracted.error());
    ASSERT_TRUE(extracted->success());
    ASSERT_EQ(bytes.size(), c.at("files").size());
    for (auto i : indices) {
      auto path = opened->entries[i].path;
      std::replace(path.begin(), path.end(), '\\', '/');
      ASSERT_TRUE(c.at("files").contains(path)) << path;
      const auto& want = c.at("files").at(path);
      EXPECT_EQ(bytes[i].size(), want.at("size").get<std::size_t>());
      EXPECT_EQ(sha(bytes[i]), want.at("sha256").get<std::string>());
    }
  }
}
TEST(ArchiveEngine, EveryDamagedMissingMisorderedAndEncryptedFixtureExplicitlyFails) {
  RecordProperty("req", "ADR-0040|K-37|K-38");
  for (const auto& c : cases()) {
    if (c.at("expect") != "error") continue;
    SCOPED_TRACE(c.at("name").get<std::string>());
    auto client = ArchiveHostClient::start();
    ASSERT_TRUE(client);
    std::vector<std::string> ids;
    auto opened = client->open(volumes(c));
    if (!opened)
      ids.push_back(opened.error().message_id);
    else {
      std::vector<std::uint32_t> indices;
      for (const auto& e : opened->entries)
        if (!e.is_dir) indices.push_back(e.index);
      auto report = client->extract(indices, [](auto, auto) -> Result<void> { return {}; });
      if (!report)
        ids.push_back(report.error().message_id);
      else {
        EXPECT_FALSE(report->success());
        for (const auto& e : report->entries)
          if (e.problem) ids.push_back(e.problem->message_id);
      }
    }
    ASSERT_FALSE(ids.empty()) << "damaged fixture returned success";
    for (const auto& id : ids)
      EXPECT_NE(std::find(c.at("errors").begin(), c.at("errors").end(), id), c.at("errors").end()) << id;
  }
}
TEST(ArchiveEngine, LimitsCountActualOutputAndStopTheChild) {
  RecordProperty("req", "ADR-0040|K-37");
  for (auto limit :
       {"max_entries", "max_unpacked_bytes", "max_ratio", "max_entry_bytes", "max_name_bytes", "max_directory_bytes"}) {
    SCOPED_TRACE(limit);
    HostOptions options;
    if (std::string_view(limit) == "max_entries") options.limits.max_entries = 1;
    if (std::string_view(limit) == "max_unpacked_bytes") options.limits.max_unpacked_bytes = 1;
    if (std::string_view(limit) == "max_ratio") options.limits.max_ratio = 0.000001;
    if (std::string_view(limit) == "max_entry_bytes") options.limits.max_entry_bytes = 1;
    if (std::string_view(limit) == "max_name_bytes") options.limits.max_name_bytes = 1;
    if (std::string_view(limit) == "max_directory_bytes") options.limits.max_directory_bytes = 1;
    auto client = ArchiveHostClient::start(options);
    ASSERT_TRUE(client);
    auto opened = client->open({fs::path(AM_ARCHIVE_FIXTURES) / "rar5/set.rar"});
    if (!opened) {
      EXPECT_EQ(opened.error().message_id, "am.import.limit_exceeded");
      continue;
    }
    std::vector<std::uint32_t> indices;
    for (const auto& e : opened->entries)
      if (!e.is_dir) indices.push_back(e.index);
    auto report = client->extract(indices, [](auto, auto) -> Result<void> { return {}; });
    ASSERT_FALSE(report);
    EXPECT_EQ(report.error().message_id, "am.import.limit_exceeded");
  }
}
TEST(ArchiveEngine, ExtraVolumeIsUnusedAndTheHostCreatesNoFiles) {
  RecordProperty("req", "ADR-0040|K-38");
  const auto root = fs::path(AM_ARCHIVE_FIXTURES);
  std::map<std::string, std::uintmax_t> before;
  for (const auto& e : fs::recursive_directory_iterator(root))
    if (e.is_regular_file()) before[e.path().string()] = e.file_size();
  auto client = ArchiveHostClient::start();
  ASSERT_TRUE(client);
  auto opened = client->open({root / "rar5/set.rar", root / "7z-solid/set.7z"});
  ASSERT_TRUE(opened);
  EXPECT_EQ(opened->unused_volumes, 1);
  ASSERT_EQ(opened->volumes.size(), 2);
  EXPECT_EQ(opened->used_volumes, 1);
  EXPECT_TRUE(opened->volumes[0].used);
  EXPECT_FALSE(opened->volumes[1].used);
  EXPECT_EQ(opened->volumes[0].size, fs::file_size(root / "rar5/set.rar"));
  EXPECT_EQ(opened->volumes[1].size, fs::file_size(root / "7z-solid/set.7z"));
  std::vector<std::uint32_t> indices;
  for (const auto& e : opened->entries)
    if (!e.is_dir) indices.push_back(e.index);
  auto extracted = client->extract(indices, [](auto, auto) -> Result<void> { return {}; });
  ASSERT_TRUE(extracted);
  EXPECT_TRUE(extracted->success());
  client->close();
  std::map<std::string, std::uintmax_t> after;
  for (const auto& e : fs::recursive_directory_iterator(root))
    if (e.is_regular_file()) after[e.path().string()] = e.file_size();
  EXPECT_EQ(before, after);
}
TEST(ArchiveEngine, ReadOnlySourcesDoNotRequireWriteAccess) {
  RecordProperty("req", "ADR-0040|K-37");
  const auto source = fs::path(AM_ARCHIVE_FIXTURES) / "rar5/set.rar";
  const auto copy = fs::path(test_scratch::directory(AM_ARCHIVE_TEST_ROOT)) / "read-only.rar";
  fs::create_directories(copy.parent_path());
  std::error_code ec;
  if (fs::exists(copy)) fs::permissions(copy, fs::perms::owner_all, fs::perm_options::replace, ec);
  fs::copy_file(source, copy, fs::copy_options::overwrite_existing);
  struct Cleanup {
    fs::path path;
    ~Cleanup() {
      std::error_code error;
      fs::permissions(path, fs::perms::owner_all, fs::perm_options::replace, error);
      fs::remove(path, error);
    }
  } cleanup{copy};
  fs::permissions(copy, fs::perms::owner_read, fs::perm_options::replace);
#ifdef _WIN32
  auto raw = CreateFileW(paths::native(copy).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  ASSERT_NE(raw, INVALID_HANDLE_VALUE);
  std::unique_ptr<void, decltype(&CloseHandle)> locked(raw, &CloseHandle);
#endif
  auto client = ArchiveHostClient::start();
  ASSERT_TRUE(client);
  auto opened = client->open({copy});
  ASSERT_TRUE(opened);
  std::vector<std::uint32_t> indices;
  for (const auto& e : opened->entries)
    if (!e.is_dir) indices.push_back(e.index);
  auto report = client->extract(indices, [](auto, auto) -> Result<void> { return {}; });
  ASSERT_TRUE(report);
  EXPECT_TRUE(report->success());
}
TEST(ArchiveEngine, RepeatedExtractionConsumesTheSameActualByteBudget) {
  RecordProperty("req", "ADR-0040|K-37");
  HostOptions options;
  const auto size = cases()[0].at("files").at("model.stl").at("size").get<std::uint64_t>();
  options.limits.max_unpacked_bytes = size + size / 2;
  auto client = ArchiveHostClient::start(options);
  ASSERT_TRUE(client);
  auto opened = client->open({fs::path(AM_ARCHIVE_FIXTURES) / "rar5/set.rar"});
  ASSERT_TRUE(opened);
  const auto it = std::find_if(opened->entries.begin(), opened->entries.end(),
                               [](const auto& entry) { return entry.path == "model.stl"; });
  ASSERT_NE(it, opened->entries.end());
  auto first = client->extract({it->index}, [](auto, auto) -> Result<void> { return {}; });
  ASSERT_TRUE(first);
  ASSERT_TRUE(first->success());
  auto again = client->extract({it->index}, [](auto, auto) -> Result<void> { return {}; });
  ASSERT_FALSE(again);
  EXPECT_EQ(again.error().message_id, "am.import.limit_exceeded");
}
TEST(ArchiveEngine, ExtraneousVolumesDoNotIncreaseTheCompressionBudget) {
  RecordProperty("req", "ADR-0040|K-37|K-38");
  const auto extra = fs::path(test_scratch::directory(AM_ARCHIVE_TEST_ROOT)) / "unused.bin";
  fs::create_directories(extra.parent_path());
  {
    std::ofstream out(extra, std::ios::binary);
    out << std::string(1024 * 1024, 'x');
  }
  HostOptions options;
  options.limits.max_ratio = 0.1;
  auto client = ArchiveHostClient::start(options);
  ASSERT_TRUE(client);
  auto opened = client->open({fs::path(AM_ARCHIVE_FIXTURES) / "7z-solid/set.7z", extra});
  ASSERT_TRUE(opened);
  EXPECT_EQ(opened->unused_volumes, 1);
  std::vector<std::uint32_t> indices;
  for (const auto& e : opened->entries)
    if (!e.is_dir && !e.packed && e.size && *e.size) indices.push_back(e.index);
  ASSERT_FALSE(indices.empty());
  auto report = client->extract(indices, [](auto, auto) -> Result<void> { return {}; });
  ASSERT_FALSE(report);
  EXPECT_EQ(report.error().message_id, "am.import.limit_exceeded");
  EXPECT_EQ(report.error().ctx.detail, "max_ratio");
  client->close();
  fs::remove(extra);
}
TEST(ArchiveEngine, RawSplitIsExplicitlyUnsupportedBeforeOpeningAnyVolume) {
  RecordProperty("req", "ADR-0040|K-37");
  auto child = wire::Process::start({});
  ASSERT_TRUE(child);
  auto hello = (**child).receive({});
  ASSERT_TRUE(hello);
  ASSERT_EQ(hello->type, wire::hello);
  ASSERT_TRUE((**child).send(wire::open, "{\"format\":\"split\",\"volumes\":[]}", {}));
  auto reply = (**child).receive({});
  ASSERT_TRUE(reply);
  ASSERT_EQ(reply->type, wire::error);
  wire::Json body(std::string(reinterpret_cast<const char*>(reply->body.data()), reply->body.size()));
  EXPECT_EQ(body.str("message_id"), "am.archive.unsupported_split");
}
TEST(ArchiveEngine, ShortenedSevenZipSetIsExplicitlyMissingAndLastPartTailIsReported) {
  RecordProperty("req", "ADR-0040|K-37|K-38");
  const auto all = cases();
  const auto found = std::find_if(all.begin(), all.end(), [](const auto& c) { return c.at("name") == "7z-split"; });
  ASSERT_NE(found, all.end());
  auto parts = volumes(*found);
  ASSERT_GT(parts.size(), 1);
  parts.pop_back();
  auto client = ArchiveHostClient::start();
  ASSERT_TRUE(client);
  auto missing = client->open(parts);
  ASSERT_FALSE(missing);
  EXPECT_EQ(missing.error().message_id, "am.archive.volume_missing");
  const auto tail_case = std::find_if(all.begin(), all.end(), [](const auto& c) { return c.at("name") == "7z-tail"; });
  ASSERT_NE(tail_case, all.end());
  auto reader = ArchiveHostClient::start();
  ASSERT_TRUE(reader);
  auto opened = reader->open(volumes(*tail_case));
  ASSERT_TRUE(opened);
  EXPECT_EQ(opened->tail_bytes, tail_case->at("tail_bytes").template get<std::uint64_t>());
  std::uint64_t sum = 0;
  for (const auto& v : opened->volumes)
    if (v.used) {
      ASSERT_TRUE(v.size);
      sum += *v.size;
      EXPECT_FALSE(v.first);
      EXPECT_FALSE(v.last);
    }
  EXPECT_GT(sum, opened->tail_bytes);
}
TEST(ArchiveEngine, SevenZipTailDoesNotIncreaseTheCompressionBudget) {
  RecordProperty("req", "ADR-0040|K-37|K-38");
  const auto all = cases();
  const auto found = std::find_if(all.begin(), all.end(), [](const auto& c) { return c.at("name") == "7z-tail"; });
  ASSERT_NE(found, all.end());
  HostOptions options;
  options.limits.max_ratio = 0.1;
  auto client = ArchiveHostClient::start(options);
  ASSERT_TRUE(client);
  auto opened = client->open(volumes(*found));
  ASSERT_TRUE(opened);
  std::vector<std::uint32_t> indices;
  for (const auto& e : opened->entries)
    if (!e.is_dir && !e.packed && e.size && *e.size) indices.push_back(e.index);
  ASSERT_FALSE(indices.empty());
  auto report = client->extract(indices, [](auto, auto) -> Result<void> { return {}; });
  ASSERT_FALSE(report);
  EXPECT_EQ(report.error().message_id, "am.import.limit_exceeded");
  EXPECT_EQ(report.error().ctx.detail, "max_ratio");
}
}  // namespace

namespace {
TEST(ArchiveEngine, PosixFifoHeaderIsSpecialRatherThanALinkOrRegularFile) {
  RecordProperty("req","ADR-0040|K-37");
  auto client=ArchiveHostClient::start();ASSERT_TRUE(client);auto opened=client->open({fs::path(AM_ARCHIVE_FIXTURES)/"t043-special-fifo/set.7z"});ASSERT_TRUE(opened)<<to_log_string(opened.error());
  ASSERT_EQ(opened->entries.size(),1u);const auto& entry=opened->entries[0];EXPECT_EQ(entry.path,"pipe");EXPECT_TRUE(entry.is_special);EXPECT_FALSE(entry.is_link);EXPECT_FALSE(entry.is_dir);EXPECT_EQ(entry.size,0u);
}
}
