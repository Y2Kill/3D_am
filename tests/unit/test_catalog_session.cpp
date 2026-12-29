#include <gtest/gtest.h>

#include "../performance/gen_library/plan.hpp"
#include "../support/scratch.hpp"
#include "am/application/catalog_session.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/metadata/bulk.hpp"

namespace {
using am::application::CatalogSession;
using perf::take;
namespace fs = std::filesystem;

struct World {
  fs::path root = test_scratch::directory(AM_QUERY_TEST_ROOT) / am::Uuid::v4().to_string();
  std::string library = take(am::library::Library::init(root)).library_id;
  std::vector<std::string> ids;
  World() {
    auto catalog = take(am::catalog::Catalog::open(root, perf::options(true)));
    take(catalog.indexer().rebuild());
    for (unsigned i = 0; i < 3; ++i) {
      auto a = perf::asset({}, i);
      a.metadata["tags"] = perf::Json::array({"petg", "PETG", "Case Preserved"});
      perf::create(catalog, a, root / "scratch");
      ids.push_back(a.id);
    }
    take(catalog.trash({library, ids[2]}));
  }
};

TEST(CatalogSession, ReusableSnapshotsAndCancellation) {
  RecordProperty("req", "K-15|K-61|ADR-0044|ADR-0052");
  World w;
  auto session = take(CatalogSession::open(w.root));
  auto info = take(session.info());
  EXPECT_EQ(info["count"], 2);
  EXPECT_EQ(info["library_id"], w.library);
  auto query = take(am::catalog::query::parse(""));
  EXPECT_EQ(take(session.count(query))["count"], 2);
  auto page = take(session.page(query, 1));
  auto cursor = page.at("next_cursor").get<std::string>();
  EXPECT_EQ(take(session.page(query, 1, cursor))["rows"].size(), 1u);
  auto tags = take(session.facets(query, {"tag"}))["facets"]["tag"];
  ASSERT_EQ(tags.size(), 2u);
  EXPECT_EQ(tags[1]["value"], "PETG");
  EXPECT_EQ(tags[1]["count"], 2);
  auto rows = take(session.view(w.ids)).at("rows");
  EXPECT_EQ(rows.at(0).at("tags"), CatalogSession::Document::array({"Case Preserved", "PETG", "petg"}));
  EXPECT_EQ(rows.at(2).at("in_trash"), true);
  EXPECT_EQ(take(session.view(std::vector<std::string>(500, w.ids[0])))["rows"].size(), 500u);
  EXPECT_FALSE(session.view(std::vector<std::string>(501, w.ids[0])));
  EXPECT_FALSE(session.view({}));
  EXPECT_FALSE(session.view({w.library}));
  std::stop_source cancel;
  cancel.request_stop();
  auto stop = cancel.get_token();
  EXPECT_FALSE(CatalogSession::open(w.root, {}, stop));
  EXPECT_FALSE(session.info(stop));
  EXPECT_FALSE(session.count(query, stop));
  EXPECT_FALSE(session.page(query, 1, cursor, stop));
  EXPECT_FALSE(session.facets(query, {"tag"}, 50, stop));
  EXPECT_FALSE(session.view(w.ids, stop));
  EXPECT_FALSE(session.thumbnail(w.ids[0], 256, stop));
  EXPECT_EQ(info, take(session.info()));
  if (!am::image::available()) {
    auto r = session.thumbnail(w.ids[0], 256);
    ASSERT_FALSE(r);
    EXPECT_EQ(r.error().message_id, "am.features.unsupported_build");
  }
  {
    auto writer = take(am::catalog::Catalog::open(w.root, perf::options(true)));
    EXPECT_TRUE(CatalogSession::open(w.root));
    take(writer.indexer().rebuild());
  }
  EXPECT_NE(take(session.info())["index_instance"], info.at("index_instance"));
  auto stale = session.page(query, 1, cursor);
  ASSERT_FALSE(stale);
  EXPECT_EQ(stale.error().message_id, "am.query.cursor_stale");
  EXPECT_EQ(take(session.count(query))["count"], 2);
}
// T-084: a details read keeps its verified version when deriving suggestions.
TEST(CatalogSession, DetailsReuseVerifiedSnapshotAndSkipPreviewRows) {
  RecordProperty("req", "K-61|ADR-0044");
  World w;
  const auto& id = w.ids.front();
  auto catalog = take(am::catalog::Catalog::open(w.root, perf::options(true)));
  auto reader = take(am::catalog::query::Service::open(catalog.library()));
  auto previews = take(reader.preview_sources(id));
  auto identity = take(reader.preview_sources(id, {}, am::catalog::query::PreviewSelection::manifest_only));
  ASSERT_FALSE(previews.files.empty());
  EXPECT_TRUE(identity.files.empty());
  EXPECT_EQ(identity.manifest_sha256, previews.manifest_sha256);
  auto& repo = catalog.library().assets();
  auto snap = take(repo.snapshot({w.library, id}, true));
  const auto expected = take(am::metadata::draft_suggestions(catalog, id));
  const auto path = w.root / "assets" / id.substr(34) / (id + ".zip");
  fs::rename(path, w.root / "held.zip");
  ASSERT_FALSE(repo.snapshot({w.library, id}, true));
  EXPECT_EQ(take(am::metadata::draft_suggestions(catalog, snap)), expected);
}

TEST(CatalogSessionViewer, FileLimitNeverSubstitutesCover) {
  RecordProperty("req", "K-61|ADR-0044");
  if (!am::image::available()) return;
#ifdef AM_IMAGE_FIXTURES
  World w;
  auto asset = perf::asset({}, 5);
  std::ifstream file(fs::path(AM_IMAGE_FIXTURES) / "base.jpg", std::ios::binary);
  std::string jpg{std::istreambuf_iterator<char>(file), {}};
  ASSERT_FALSE(jpg.empty());
  auto id = am::Uuid::v4().to_string();
  asset.files = {{"photo.jpg", id, jpg}, {"big.jpg", am::Uuid::v4().to_string(), jpg + "padding"}};
  {
    auto writer = take(am::catalog::Catalog::open(w.root, perf::options(true)));
    perf::create(writer, asset, w.root / "scratch");
  }
  am::application::CatalogOptions opts;
  opts.limits.max_bytes = jpg.size();
  auto limited = take(CatalogSession::open(w.root, opts));
  auto normal = take(CatalogSession::open(w.root));
  auto big = asset.files[1].id;
  EXPECT_EQ(take(limited.file_thumbnail(asset.id, big)).reason, "too_large");
  EXPECT_EQ(take(limited.thumbnail(asset.id, 512)).file_id, id);
  EXPECT_EQ(take(normal.file_thumbnail(asset.id, big)).file_id, big);
  EXPECT_TRUE(take(limited.file_thumbnail(asset.id, big)).cache_hit);
  EXPECT_EQ(take(limited.image_file(asset.id, big, 2048)).reason, "too_large");
  EXPECT_EQ(take(normal.image_file(asset.id, id, 2048)).pixels.width, 128);
  EXPECT_EQ(take(normal.image_file(asset.id, id, 64)).pixels.width, 64);
  EXPECT_EQ(take(normal.details(asset.id)).at("files").size(), 2u);
#endif
}
}  // namespace
