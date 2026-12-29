#include <gtest/gtest.h>

#include "../performance/gen_library/plan.hpp"
#include "../support/scratch.hpp"
#include "am/application/catalog_session.hpp"
#include "am/application/job_service.hpp"
#include "am/services/asset_files/service.hpp"
#include "am/foundation/uuid.hpp"

namespace {
namespace fs = std::filesystem;
using am::application::CatalogOptions;
using am::application::CatalogSession;
using perf::take;
std::string fixture(std::string_view name) {
  std::ifstream file(fs::path(AM_IMAGE_FIXTURES) / name, std::ios::binary);
  if (!file) throw std::runtime_error("Image fixture unavailable");
  return {std::istreambuf_iterator<char>(file), {}};
}
struct Images {
  fs::path root = test_scratch::directory(AM_QUERY_TEST_ROOT) / am::Uuid::v4().to_string();
  fs::path cache = root / ".am/cache/thumbs";
  std::string library = take(am::library::Library::init(root)).library_id;
  std::vector<perf::Asset> assets;
  explicit Images(std::vector<std::vector<std::string>> data) {
    auto writer = take(am::catalog::Catalog::open(root, perf::options(true)));
    take(writer.indexer().rebuild());
    for (auto& files : data) {
      auto a = perf::asset({}, assets.size());
      a.files.clear();
      for (auto& bytes : files) {
        auto path = std::to_string(files.size() - a.files.size()) + ".dat";
        a.files.push_back({path, am::Uuid::v4().to_string(), std::move(bytes)});
      }
      perf::create(writer, a, root / "scratch");
      assets.push_back(std::move(a));
    }
  }
  fs::path path(const std::string& key) const { return cache / key.substr(0, 2) / (key + ".webp"); }
};

TEST(CatalogThumbnail, OwnFileReplacementChangesPixelsWithoutChangingCoverIdentity) {
  RecordProperty("req","ADR-0058|K-61");
  Images w({});
  auto writer = take(am::application::JobService::open(w.root,{},perf::options(true)));
  am::asset_files::Request request;
  auto run = [&] {
    auto job = take(writer.enqueue(take(am::asset_files::prepare(writer.catalog(),request))));
    auto summary = take(writer.run({},am::jobs::RunMode::keep_session,job.job_id));
    EXPECT_EQ(summary.succeeded,1u);
    return perf::Json::parse(take(writer.store().get(job.job_id))->result_json.value());
  };
  request.title = "Own asset";
  request.action = "create";
  request.asset_id = run().at("asset_id").get<std::string>();
  auto thumbnail = [&] {
    auto session = take(CatalogSession::open(w.root));
    return take(session.thumbnail(request.asset_id,256));
  };
  EXPECT_EQ(thumbnail().reason,"no_image");
  request.action = "add";
  request.paths = {fs::path(AM_IMAGE_FIXTURES)/"reference-0.png"};
  const auto file = run().at("files").front().at("file_id").get<std::string>();
  request.paths = {fs::path(AM_IMAGE_FIXTURES)/"reference-2.png"};
  request.cover.file_id = file;
  run();
  const auto old = thumbnail();
  EXPECT_EQ(old.file_id,file);
  request.cover = {};
  request.action = "replace";
  request.yes = true;
  request.target.file_id = file;
  request.paths = {fs::path(AM_IMAGE_FIXTURES)/"reference-1.png"};
  run();
  const auto current = thumbnail();
  EXPECT_EQ(current.file_id,file);
  EXPECT_NE(current.key,old.key);
  EXPECT_NE(current.pixels.rgba,old.pixels.rgba);
}

TEST(CatalogThumbnail, SignaturePriorityLimitsDamageAndTrash) {
  RecordProperty("req", "K-61|ADR-0044");
  auto jpg = fixture("base.jpg"), png = fixture("reference-0.png");
  const auto large = png + std::string(jpg.size(), 'x');
  Images w({{jpg, large},
            {jpg, jpg},
            {"no raster"},
            {fixture("unsupported.psd")},
            {fixture("corrupt.jpg")},
            {jpg, large},
            {fixture("unsupported.tiff"), jpg},
            {large},
            {large, png},
            {fixture("corrupt.jpg"), png},
            {large, fixture("corrupt.jpg"), fixture("unsupported.psd")}});
  const auto& a = w.assets;
  {
    auto writer = take(am::catalog::Catalog::open(w.root, perf::options(true)));
    take(writer.trash({w.library, a[6].id}));
    auto db = am::db::Connection::borrow(writer.library().database(am::library::DatabaseKind::index));
    for (auto i : {5, 9})
      take(db.exec("UPDATE assets SET primary_preview='" + a[i].files[0].id + "' WHERE asset_id='" + a[i].id + "'"));
  }
  CatalogOptions opts;
  opts.disk_cache = false;
  auto s = take(CatalogSession::open(w.root, opts));
  auto thumbnail = [&](std::size_t i) { return take(s.thumbnail(a[i].id, 256)); };
  EXPECT_EQ(thumbnail(0).file_id, a[0].files[1].id);
  EXPECT_EQ(thumbnail(1).file_id, a[1].files[1].id);
  EXPECT_EQ(thumbnail(2).reason, "no_image");
  EXPECT_EQ(thumbnail(3).reason, "unsupported");
  EXPECT_EQ(thumbnail(4).reason, "decode_failed");
  EXPECT_EQ(thumbnail(5).file_id, a[5].files[0].id);
  EXPECT_EQ(thumbnail(6).file_id, a[6].files[1].id);
  EXPECT_FALSE(s.thumbnail(a[1].id, 128));
  EXPECT_FALSE(s.thumbnail(am::Uuid::v4().to_string(), 256));
  EXPECT_FALSE(fs::exists(w.cache));
  opts.limits.max_pixels = 128 * 96 - 1;
  auto pixels = take(CatalogSession::open(w.root, opts));
  EXPECT_EQ(take(pixels.thumbnail(a[0].id, 256)).reason, "too_large");
  opts.limits.max_pixels = 128 * 96;
  opts.limits.max_bytes = large.size() - 1;
  auto bytes = take(CatalogSession::open(w.root, opts));
  const auto fallback = take(bytes.thumbnail(a[0].id, 256));
  EXPECT_TRUE(fallback.reason.empty());
  EXPECT_EQ(fallback.file_id, a[0].files[0].id);
  EXPECT_EQ(fallback.key, thumbnail(5).key);
  EXPECT_EQ(take(bytes.thumbnail(a[7].id, 256)).reason, "too_large");
  EXPECT_EQ(take(bytes.thumbnail(a[8].id, 256)).file_id, a[8].files[1].id);
  EXPECT_EQ(thumbnail(9).file_id, a[9].files[1].id);
  const auto failed = take(bytes.thumbnail(a[10].id, 256));
  EXPECT_EQ(failed.reason, "decode_failed");
  EXPECT_EQ(failed.key, thumbnail(0).key);
  EXPECT_TRUE(take(bytes.thumbnail(a[5].id, 256)).reason.empty());
  auto db = take(am::db::Connection::open(w.root / ".am/index.sqlite"));
  take(db.exec("UPDATE assets SET manifest_sha256='wrong' WHERE asset_id='" + a[5].id + "'"));
  auto changed = s.thumbnail(a[5].id, 256);
  ASSERT_FALSE(changed);
  EXPECT_EQ(changed.error().code, am::Errc::conflict);
}

TEST(CatalogThumbnail, CacheIdentityEvictionAndMemoryOnly) {
  RecordProperty("req", "K-61|ADR-0025|ADR-0033");
  Images w({{fixture("reference-0.png")}, {fixture("reference-1.png")}, {fixture("reference-2.png")}});
  auto s = take(CatalogSession::open(w.root));
  auto first = take(s.thumbnail(w.assets[0].id, 256));
  ASSERT_FALSE(first.cache_hit);
  EXPECT_EQ(first.pixels.width, 128);
  EXPECT_EQ(first.pixels.height, 96);
  EXPECT_EQ(first.pixels.rgba.size(), 128u * 96 * 4);
  const auto path = w.path(first.key);
  ASSERT_TRUE(fs::exists(path));
  auto again = take(s.thumbnail(w.assets[0].id, 256));
  EXPECT_TRUE(again.cache_hit);
  EXPECT_EQ(first.pixels.rgba, again.pixels.rgba);
  perf::write(path, "broken");
  auto repaired = take(s.thumbnail(w.assets[0].id, 256));
  EXPECT_FALSE(repaired.cache_hit);
  EXPECT_EQ(first.webp, repaired.webp);
  EXPECT_TRUE(take(s.thumbnail(w.assets[0].id, 256)).cache_hit);
  auto second = take(s.thumbnail(w.assets[1].id, 256));
  auto foreign = path.parent_path() / "foreign.tmp";
  perf::write(foreign, "pending");
  auto unrelated = path.parent_path() / "unrelated.webp";
  perf::write(unrelated, "untouched");
  fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::hours(2));
  fs::last_write_time(w.path(second.key), fs::file_time_type::clock::now() - std::chrono::hours(1));
  EXPECT_TRUE(take(s.thumbnail(w.assets[0].id, 256)).cache_hit);
  CatalogOptions opts;
  opts.disk_bytes = first.webp.size() * 2;
  auto small = take(CatalogSession::open(w.root, opts));
  auto third = take(small.thumbnail(w.assets[0].id, 512));
  EXPECT_NE(first.key, third.key);
  EXPECT_EQ(first.webp, third.webp);
  EXPECT_TRUE(fs::exists(w.path(third.key)));
  EXPECT_FALSE(fs::exists(w.path(second.key)));
  EXPECT_TRUE(fs::exists(foreign));
  EXPECT_TRUE(fs::exists(unrelated));
  opts.disk_cache = false;
  auto safe = take(CatalogSession::open(w.root, opts));
  auto mem = take(safe.thumbnail(w.assets[0].id, 512));
  EXPECT_FALSE(mem.cache_hit);
  EXPECT_TRUE(take(safe.thumbnail(w.assets[0].id, 512)).cache_hit);
  mem = take(safe.thumbnail(w.assets[2].id, 256));
  EXPECT_FALSE(fs::exists(w.path(mem.key)));
  EXPECT_TRUE(take(safe.thumbnail(w.assets[2].id, 256)).cache_hit);
  opts.memory_bytes = 0;
  auto disabled = take(CatalogSession::open(w.root, opts));
  EXPECT_FALSE(take(disabled.thumbnail(w.assets[0].id, 256)).cache_hit);
  EXPECT_FALSE(take(disabled.thumbnail(w.assets[0].id, 256)).cache_hit);
}

TEST(CatalogThumbnail, UnavailableCacheDirectoryAndSourceErrors) {
  RecordProperty("req", "K-61|ADR-0044");
  Images w({{fixture("base.webp")}});
  fs::create_directories(w.cache.parent_path());
  perf::write(w.cache, "occupied");
  auto s = take(CatalogSession::open(w.root));
  const auto& id = w.assets[0].id;
  EXPECT_FALSE(take(s.thumbnail(id, 256)).cache_hit);
  EXPECT_TRUE(take(s.thumbnail(id, 256)).cache_hit);
  EXPECT_TRUE(fs::is_regular_file(w.cache));
  fs::remove(w.root / "assets" / id.substr(34) / (id + ".zip"));
  EXPECT_FALSE(s.thumbnail(id, 256));
}

TEST(CatalogThumbnail, AreaReductionWeightsAlphaAndRoundsTheShortEdge) {
  RecordProperty("req", "K-61|ADR-0018");
  // Uncompressed BGRA TGA. Each pair contains opaque red and transparent blue.
  std::vector<std::byte> bytes(18 + 512 * 3 * 4);
  bytes[2] = std::byte{2};
  bytes[13] = std::byte{2};
  bytes[14] = std::byte{3};
  bytes[16] = std::byte{32};
  bytes[17] = std::byte{40};
  for (std::size_t i = 18; i < bytes.size(); i += 8) {
    bytes[i + 2] = bytes[i + 3] = bytes[i + 4] = std::byte{255};
  }
  auto r = take(am::image::reduce(bytes, 256, {}));
  ASSERT_TRUE(r.reason.empty());
  EXPECT_EQ(r.pixels.width, 256);
  EXPECT_EQ(r.pixels.height, 2);
  for (std::size_t i = 0; i < r.pixels.rgba.size(); i += 4) {
    EXPECT_EQ(r.pixels.rgba[i], std::byte{255});
    EXPECT_EQ(r.pixels.rgba[i + 2], std::byte{0});
    EXPECT_EQ(r.pixels.rgba[i + 3], std::byte{128});
  }
  bytes[14] = std::byte{1};
  EXPECT_EQ(take(am::image::reduce(bytes, 256, {})).pixels.height, 1);
}
}  // namespace
