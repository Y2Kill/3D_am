#include <gtest/gtest.h>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <cstdint>
#include <stop_token>
#include <vector>
#include "am/services/model_axis.hpp"

#include "../performance/gen_library/plan.hpp"
#include "../support/scratch.hpp"
#include "../support/three_mf.hpp"
#include "../support/project_pictures.hpp"
#include "am/application/catalog_session.hpp"
#include "am/foundation/uuid.hpp"
#include "am/storage/asset_zip/writer.hpp"

namespace {
namespace fs = std::filesystem;
using am::application::CatalogOptions;
using am::application::CatalogSession;
using perf::take;

std::string uuid() { return am::Uuid::v4().to_string(); }
std::string bytes(const fs::path& path) {
  std::ifstream in(am::paths::native(path), std::ios::binary);
  if (!in) throw std::runtime_error("Missing test ZIP");
  return {std::istreambuf_iterator<char>(in), {}};
}
struct ModelSession : testing::Test {
  fs::path root = test_scratch::directory(AM_MODEL_TEST_ROOT) / uuid();
  std::string library = take(am::library::Library::init(root)).library_id;
  perf::Asset asset = perf::asset({}, 0);
  am::repository::AssetRef ref{library, asset.id};
  fs::path zip = root / "assets" / asset.id.substr(34) / (asset.id + ".zip");
  std::string file = uuid();
  std::string source = "solid a\nfacet normal 0 0 1 outer loop vertex 0 0 0 vertex 3 0 0 vertex 0 4 0 "
                       "endloop endfacet\nendsolid a\n" + std::string(140000, ' ');
  void SetUp() override {
    auto writer = take(am::catalog::Catalog::open(root, perf::options(true)));
    take(writer.indexer().rebuild());
    asset.files = {{"part.STL", file, source}, {"broken.stl", uuid(), "solid"}, {"other.fbx", uuid(), source}};
    perf::create(writer, asset, root / "scratch");
  }
  void TearDown() override { test_scratch::finish(!HasFailure()); }
};

TEST_F(ModelSession, ThumbnailLimitsDoNotReduceViewLimits) {
  RecordProperty("req", "K-61|K-15");
  auto s = take(CatalogSession::open(root));
  am::geometry::ModelLimits small;
  small.source_bytes = source.size() - 1;
  int reads = 0;
  const auto attempt = [&] { return s.model_file(ref, file, {}, [&](auto, auto) { ++reads; }, {}, {}, small); };
  const auto refused = attempt();
  ASSERT_FALSE(refused);
  EXPECT_EQ(refused.error().message_id, "am.model.too_large");
  EXPECT_EQ(refused.error().ctx.operation, "model.limit");
  EXPECT_EQ(reads, 0);
  ++small.source_bytes;
  ASSERT_TRUE(attempt());
  small.buffer_bytes = 1;
  const auto budget = attempt();
  ASSERT_FALSE(budget);
  EXPECT_EQ(budget.error().ctx.operation, "model.limit");
  EXPECT_TRUE(s.model_file(ref, file));
}

#ifdef AM_TEST_MODEL_IMAGES
TEST_F(ModelSession, ProjectPictureCacheAndOldRender) {
  RecordProperty("req","ADR-0018|ADR-0062|ADR-0068");
  namespace mf = three_mf_test;
  auto mixed = perf::asset({},1);
  auto plain = perf::asset({},2);
  const auto plate = mf::package({{"3D/3dmodel.model",mf::model()},
      {"Metadata/plate_1.png",pictures_test::png(6)},{"Metadata/plate_3.png",pictures_test::png(7)},
      {"_rels/.rels",pictures_test::relationships("/Metadata/plate_3.png")}});
  mixed.files = {{"project.3mf",uuid(),plate}};
  plain.files = {{"largest.lys",uuid(),std::string(300,'-')},{"example.BLEND1",uuid(),pictures_test::blend()},
                 {"sample.gcode",uuid(),pictures_test::gcode(pictures_test::png())}};
  {
    auto writer = take(am::catalog::Catalog::open(root,perf::options(true)));
    perf::create(writer,mixed,root/"scratch");
    perf::create(writer,plain,root/"scratch");
  }
  CatalogOptions options;
  options.disk_cache = false;
  auto session = take(CatalogSession::open(root,options));
  auto cache = am::application::make_project_cache();
  const auto before = bytes(root/"assets"/mixed.id.substr(34)/(mixed.id+".zip"));
  auto missing = take(session.gui_thumbnail(mixed.id,256,{}));
  ASSERT_TRUE(missing.has_projects && missing.reason == "no_image");
  const auto& manifest = missing.manifest_sha256;
  auto model = take(session.model_thumbnail(mixed.id,manifest,256));
  ASSERT_TRUE(model);
  am::image::Raster pixels{256,256,std::vector<std::byte>(256*256*4,std::byte{0xff})};
  auto old = take(session.store_model_thumbnail(*model,pixels));
  auto result = take(session.project_picture({library,mixed.id},{},manifest,256,*cache));
  ASSERT_TRUE(result.reason.empty()) << result.reason;
  EXPECT_EQ(result.pixels.width,7);
  EXPECT_NE(result.key,old.key);
  EXPECT_TRUE(take(session.model_thumbnail(mixed.id,manifest,256))->cached.cache_hit);
  auto fresh = take(CatalogSession::open(root,options));
  auto manual = take(fresh.project_picture({library,mixed.id},mixed.files[0].id,manifest,512,*cache));
  EXPECT_TRUE(manual.cache_hit);
  EXPECT_EQ(manual.pixels.width,7);
  EXPECT_FALSE(fresh.project_picture({library,mixed.id},{},"old",512,*cache));
  EXPECT_FALSE(fresh.project_picture({"wrong",mixed.id},{},manifest,512,*cache));
  EXPECT_EQ(before,bytes(root/"assets"/mixed.id.substr(34)/(mixed.id+".zip")));
  EXPECT_FALSE(fs::exists(root/".am/cache/thumbs") && !fs::is_empty(root/".am/cache/thumbs"));
  auto hash = take(fresh.gui_thumbnail(plain.id,256,{})).manifest_sha256;
  auto select = [&](const std::string& id) {
    return take(fresh.project_picture({library,plain.id},id,hash,512,*cache));
  };
  EXPECT_EQ(select({}).file_id,plain.files[1].id);
  EXPECT_TRUE(select(plain.files[0].id).cache_hit);
  EXPECT_EQ(select(plain.files[2].id).pixels.width,3);
  std::stop_source cancel;
  cancel.request_stop();
  EXPECT_FALSE(fresh.project_picture({library,mixed.id},{},manifest,512,*cache,cancel.get_token()));
  auto disk = take(CatalogSession::open(root));
  auto disk_cache = am::application::make_project_cache();
  EXPECT_EQ(take(disk.project_picture({library,mixed.id},{},manifest,512,*disk_cache)).pixels.width,7);
  if (fs::exists(root/".am/cache/thumbs")) {
    auto again = take(CatalogSession::open(root));
    auto other = am::application::make_project_cache();
    EXPECT_TRUE(take(again.project_picture({library,mixed.id},{},manifest,512,*other)).cache_hit);
  }
}

TEST_F(ModelSession, ProjectPictureSelectionAndUpdatedDigest) {
  RecordProperty("req","ADR-0018|ADR-0062");
  auto projects = perf::asset({},9);
  projects.files.clear();
  for (std::size_t i = 0; i < am::image::PictureLimits::projects; ++i)
    projects.files.push_back({std::to_string(i)+".lys",uuid(),std::string(300+i,'x')});
  projects.files.push_back({"last.lys",uuid(),pictures_test::png(4)});
  const am::repository::AssetRef target{library,projects.id};
  const auto& first = projects.files.front().id;
  auto cache = am::application::make_project_cache();
  CatalogOptions options;
  options.disk_cache = false;
  {
    auto writer = take(am::catalog::Catalog::open(root,perf::options(true)));
    perf::create(writer,projects,root/"scratch");
  }
  std::string previous;
  {
    auto session = take(CatalogSession::open(root,options));
    previous = take(session.gui_thumbnail(projects.id,256,{})).manifest_sha256;
    EXPECT_EQ(take(session.project_picture(target,{},previous,256,*cache)).reason,"no_image");
    EXPECT_TRUE(take(session.project_picture(target,first,previous,512,*cache)).cache_hit);
    auto last = take(session.project_picture(target,projects.files.back().id,previous,512,*cache));
    EXPECT_EQ(last.pixels.width,4);
  }
  {
    auto writer = take(am::catalog::Catalog::open(root,perf::options(true)));
    const auto path = root/"scratch"/"new-picture.lys";
    perf::write(path,std::string(400,'-')+pictures_test::png(11));
    am::repository::ChangeRequest change;
    change.ref = target;
    change.expected_rev = 1;
    change.ops.push_back(am::repository::ReplaceFileContent{first,path});
    take(writer.change(change));
  }
  auto fresh = take(CatalogSession::open(root,options));
  auto current = take(fresh.gui_thumbnail(projects.id,256,{})).manifest_sha256;
  ASSERT_NE(current,previous);
  EXPECT_FALSE(fresh.project_picture(target,first,previous,512,*cache));
  auto card = take(fresh.project_picture(target,{},current,256,*cache));
  ASSERT_EQ(card.file_id,first);
  EXPECT_EQ(card.pixels.width,11);
  EXPECT_TRUE(take(fresh.project_picture(target,first,current,512,*cache)).cache_hit);
}

TEST_F(ModelSession, ModelThumbnailIdentityAndAxis) {
  RecordProperty("req", "K-61|K-66");
  auto s = take(CatalogSession::open(root));
  auto before = bytes(zip);
  auto info = take(s.info());
  const auto image = take(s.thumbnail(asset.id, 256));
  ASSERT_EQ(image.reason, "no_image");
  auto request = take(s.model_thumbnail(asset.id, image.manifest_sha256, 256));
  ASSERT_TRUE(request);
  ASSERT_EQ(request->file.id, file);
  EXPECT_FALSE(request->cached.cache_hit);
  EXPECT_EQ(request->cached.key, perf::sha("model-thumb-v2:" + perf::sha(source) + ":z:256"));
  EXPECT_NE(request->cached.key, perf::sha("thumb-v1:" + perf::sha(source) + ":256"));
  EXPECT_FALSE(s.model_thumbnail(asset.id, image.manifest_sha256, 128));
  EXPECT_FALSE(s.model_thumbnail(asset.id, "old", 256));
  am::image::Raster pixels{256, 256, std::vector<std::byte>(256 * 256 * 4)};
  pixels.rgba[3] = std::byte{255};
  const auto first = take(s.store_model_thumbnail(*request, pixels));
  EXPECT_FALSE(first.cache_hit);
  auto other = take(CatalogSession::open(root));
  auto hit = take(other.model_thumbnail(asset.id, image.manifest_sha256, 256));
  ASSERT_TRUE(hit && hit->cached.cache_hit);
  EXPECT_EQ(first.pixels.rgba, hit->cached.pixels.rgba);
  EXPECT_EQ(hit->cached.pixels.rgba[7], std::byte{0});
  auto larger = take(other.model_thumbnail(asset.id, image.manifest_sha256, 512));
  ASSERT_TRUE(larger);
  EXPECT_NE(first.key, larger->cached.key);
  EXPECT_FALSE(s.store_model_thumbnail(*larger, pixels));
  const auto cache = root / ".am/cache/thumbs" / first.key.substr(0,2) / (first.key + ".webp");
  ASSERT_TRUE(fs::exists(cache));
  const auto oldKey = perf::sha("model-thumb-v1:" + perf::sha(source) + ":z:256");
  const auto old = root / ".am/cache/thumbs" / oldKey.substr(0,2) / (oldKey + ".webp");
  fs::create_directories(old.parent_path());
  fs::copy_file(cache, old);
  perf::write(cache, "broken");
  EXPECT_FALSE(take(other.model_thumbnail(asset.id, image.manifest_sha256, 256))->cached.cache_hit);
  take(s.store_model_thumbnail(*request, pixels));
  EXPECT_TRUE(fs::exists(old));
  EXPECT_TRUE(take(other.model_thumbnail(asset.id, image.manifest_sha256, 256))->cached.cache_hit);
  EXPECT_EQ(take(s.thumbnail(asset.id, 256)).reason, "no_image");
  EXPECT_EQ(bytes(zip), before);
  EXPECT_EQ(take(s.info()).at("index_generation"), info.at("index_generation"));

  auto writer = take(am::catalog::Catalog::open(root, perf::options(true)));
  am::repository::ChangeRequest change;
  change.ref = ref;
  change.expected_rev = 1;
  change.ops.emplace_back(am::repository::SetFieldDefinition{am::model_axis::definition()});
  change.ops.emplace_back(am::repository::SetCustomValue{am::model_axis::field_id,
      perf::Json{{"field_id", am::model_axis::field_id}, {"value", "neg_y"}}, file});
  take(writer.change(change));
  auto stale = s.store_model_thumbnail(*request, pixels);
  ASSERT_FALSE(stale);
  EXPECT_EQ(stale.error().code, am::Errc::conflict);
  EXPECT_FALSE(s.model_thumbnail(asset.id, image.manifest_sha256, 256));
  auto next = take(s.model_thumbnail(asset.id, take(s.thumbnail(asset.id, 256)).manifest_sha256, 256));
  ASSERT_TRUE(next);
  EXPECT_EQ(next->cached.key, perf::sha("model-thumb-v2:" + perf::sha(source) + ":neg_y:256"));
  EXPECT_FALSE(next->cached.cache_hit);
  EXPECT_TRUE(fs::exists(cache));
}

TEST_F(ModelSession, PlyThumbnailAndMixedFormatPriority) {
  RecordProperty("req","ADR-0062|ADR-0065");
  const std::string scan = "ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\nproperty float y\n"
      "property float z\nelement face 1\nproperty list uchar int vertex_indices\nend_header\n"
      "0 0 0 1 0 0 0 1 0 3 0 1 2\n" + std::string(160000,'x');
  auto single = perf::asset({},1), mixed = perf::asset({},2);
  single.files = {{"tiny.ply",uuid(),"ply"},{"z.ply",uuid(),scan},{"a.PLY",uuid(),scan}};
  mixed.files = {{"large.ply",uuid(),scan},{"tiny.stl",uuid(),"solid"},{"best.stl",uuid(),source}};
  {
    auto writer = take(am::catalog::Catalog::open(root,perf::options(true)));
    perf::create(writer,single,root / "scratch");
    perf::create(writer,mixed,root / "scratch");
  }
  auto s = take(CatalogSession::open(root));
  for (const auto* entry : {&single,&mixed}) {
    const auto sources = take(s.model_sources(entry->id));
    auto request = take(s.model_thumbnail(entry->id,sources.manifest_sha256,256));
    ASSERT_TRUE(request);
    EXPECT_EQ(request->file.id,entry->files[2].id);
    auto mesh = take(s.model_file(request->ref,request->file.id,{}, {},request->file.sha256,sources.manifest_sha256));
    EXPECT_EQ(mesh.triangles(),1u);
    EXPECT_EQ(mesh.bounds.extent(1),entry == &single ? 1 : 4);
    am::image::Raster pixels{256,256,std::vector<std::byte>(256*256*4)};
    take(s.store_model_thumbnail(*request,pixels));
    auto cached = take(s.model_thumbnail(entry->id,sources.manifest_sha256,256));
    ASSERT_TRUE(cached && cached->cached.cache_hit);
    EXPECT_EQ(cached->file.id,request->file.id);
  }
}

TEST_F(ModelSession, ObjThumbnailPriorityDigestAndCache) {
  RecordProperty("req","ADR-0062|ADR-0065");
  const std::string obj = "mtllib missing.mtl\nv 0 0 0\nv 2 0 0\nv 0 3 0\nf 1 2 3\n#" + std::string(160000,'x');
  auto single = perf::asset({},3), mixed = perf::asset({},4);
  single.files = {{"z.obj",uuid(),obj},{"small.obj",uuid(),"v 0 0 0"},{"a.OBJ",uuid(),obj}};
  mixed.files = {{"first.obj",uuid(),obj},{"tiny.ply",uuid(),"ply"},{"broken.stl",uuid(),"solid"}};
  {
    auto writer = take(am::catalog::Catalog::open(root,perf::options(true)));
    perf::create(writer,single,root / "scratch");
    perf::create(writer,mixed,root / "scratch");
  }
  auto s = take(CatalogSession::open(root));
  const auto order = take(s.model_sources(mixed.id));
  ASSERT_EQ(order.files.size(),3u);
  for (std::size_t i=0; i<3; ++i) EXPECT_EQ(order.files[i].id,mixed.files[2-i].id);
  const auto before = take(s.model_sources(single.id));
  auto request = take(s.model_thumbnail(single.id,before.manifest_sha256,256));
  ASSERT_TRUE(request);
  EXPECT_EQ(request->file.id,single.files[2].id);
  EXPECT_EQ(request->cached.key,perf::sha("model-thumb-v2:" + perf::sha(obj) + ":z:256"));
  auto mesh = take(s.model_file(request->ref,request->file.id,{}, {},request->file.sha256,before.manifest_sha256));
  EXPECT_EQ(mesh.triangles(),1u);
  EXPECT_EQ(mesh.bounds.extent(1),3);
  am::image::Raster pixels{256,256,std::vector<std::byte>(256*256*4)};
  take(s.store_model_thumbnail(*request,pixels));
  auto cached = take(s.model_thumbnail(single.id,before.manifest_sha256,256));
  ASSERT_TRUE(cached && cached->cached.cache_hit);
  EXPECT_EQ(cached->file.id,request->file.id);
}

TEST_F(ModelSession, ThreeMfPriorityDigestAndCache) {
  RecordProperty("req","ADR-0062|ADR-0068");
  namespace mf = three_mf_test;
  const auto package = mf::project(mf::model());
  auto single = perf::asset({},5), mixed = perf::asset({},6);
  single.files = {{"tiny.3mf",uuid(),"bad"},{"z.3mf",uuid(),package},{"a.3MF",uuid(),package}};
  mixed.files = {{"first.3mf",uuid(),package},{"tiny.obj",uuid(),"v"},{"small.ply",uuid(),"ply"},
                 {"broken.stl",uuid(),"solid"}};
  {
    auto writer = take(am::catalog::Catalog::open(root,perf::options(true)));
    perf::create(writer,single,root / "scratch");
    perf::create(writer,mixed,root / "scratch");
  }
  auto s = take(CatalogSession::open(root));
  const auto order = take(s.model_sources(mixed.id));
  ASSERT_EQ(order.files.size(),4u);
  for (std::size_t i=0; i<4; ++i) EXPECT_EQ(order.files[i].id,mixed.files[3-i].id);
  const auto before = take(s.model_sources(single.id));
  ASSERT_EQ(before.files.size(),3u);
  // Thumbnail candidates are ordered by descending size and then by binary path.
  for (std::size_t i=0; i<3; ++i) EXPECT_EQ(before.files[i].id,single.files[2-i].id);
  auto request = take(s.model_thumbnail(single.id,before.manifest_sha256,256));
  ASSERT_TRUE(request);
  EXPECT_EQ(request->file.id,single.files[2].id);
  EXPECT_EQ(request->cached.key,perf::sha("model-thumb-v2:" + perf::sha(package) + ":z:256"));
  auto mesh = take(s.model_file(request->ref,request->file.id,{}, {},request->file.sha256,before.manifest_sha256));
  EXPECT_TRUE(mesh.units_known);
  EXPECT_EQ(mesh.triangles(),1u);
  am::image::Raster pixels{256,256,std::vector<std::byte>(256*256*4)};
  take(s.store_model_thumbnail(*request,pixels));
  auto cached = take(s.model_thumbnail(single.id,before.manifest_sha256,256));
  ASSERT_TRUE(cached && cached->cached.cache_hit);
}

TEST_F(ModelSession, ModelThumbnailMemoryOnlyAndCancellation) {
  RecordProperty("req", "K-61|K-66");
  CatalogOptions opts;
  opts.disk_cache = false;
  auto s = take(CatalogSession::open(root, opts));
  const auto manifest = take(s.thumbnail(asset.id, 256)).manifest_sha256;
  auto request = take(s.model_thumbnail(asset.id, manifest, 256));
  ASSERT_TRUE(request);
  am::image::Raster pixels{256, 256, std::vector<std::byte>(256 * 256 * 4)};
  std::stop_source stop;
  stop.request_stop();
  EXPECT_FALSE(s.store_model_thumbnail(*request, pixels, stop.get_token()));
  EXPECT_FALSE(take(s.model_thumbnail(asset.id, manifest, 256))->cached.cache_hit);
  take(s.store_model_thumbnail(*request, pixels));
  EXPECT_TRUE(take(s.model_thumbnail(asset.id, manifest, 256))->cached.cache_hit);
  EXPECT_FALSE(fs::exists(root / ".am/cache/thumbs"));
}
#endif

TEST_F(ModelSession, ReadOnlyZipSelectionAndProgress) {
  RecordProperty("req", "ADR-0057");
  auto session = take(CatalogSession::open(root));
  const auto before = bytes(zip);
  const auto stamp = fs::last_write_time(zip);
  std::uint64_t previous = 0;
  int reports = 0;
  const auto mesh = take(session.model_file(ref, file, {}, [&](std::uint64_t done, std::uint64_t total) {
    EXPECT_EQ(total, source.size());
    EXPECT_GT(done, previous);
    EXPECT_LE(done, total);
    previous = done;
    ++reports;
  }, perf::sha(source)));
  EXPECT_GT(reports, 1);
  EXPECT_EQ(previous, source.size());
  EXPECT_EQ(mesh.triangles(), 1u);
  EXPECT_EQ(mesh.bounds.extent(1), 4);
  EXPECT_EQ(before, bytes(zip));
  EXPECT_EQ(stamp, fs::last_write_time(zip));
  EXPECT_FALSE(fs::exists(root / ".am/cache/models"));
  for (auto type : {"stl", "mesh.stl", "mesh.stl.ascii", "mesh.stl.binary", "ply", "obj", "mesh.obj",
                    "3mf", "project.3mf", "mesh.3mf"})
    EXPECT_TRUE(CatalogSession::supports_model(type));
  for (auto type : {"", "fbx", "mesh.obj.other", "mesh.stl.unknown", "mesh.ply", "mesh.3mf.extra"})
    EXPECT_FALSE(CatalogSession::supports_model(type));
  auto other = session.model_file(ref, asset.files[2].id);
  ASSERT_FALSE(other);
  EXPECT_EQ(other.error().code, am::Errc::unsupported);
  auto broken = session.model_file(ref, asset.files[1].id);
  ASSERT_FALSE(broken);
  EXPECT_EQ(broken.error().message_id, "am.model.invalid_stl");
  auto missing = session.model_file(ref, uuid());
  ASSERT_FALSE(missing);
  EXPECT_EQ(missing.error().code, am::Errc::not_found);
}

TEST_F(ModelSession, LibraryAndSelectionIdentityIncludingTrash) {
  RecordProperty("req", "ADR-0057");
  {
    auto writer = take(am::catalog::Catalog::open(root, perf::options(true)));
    take(writer.trash(ref));
  }
  auto session = take(CatalogSession::open(root));
  auto foreign = session.model_file({uuid(), ref.asset_id}, file);
  ASSERT_FALSE(foreign);
  EXPECT_EQ(foreign.error().code, am::Errc::conflict);
  auto stale = session.model_file(ref, file, {}, {}, perf::sha("old"));
  ASSERT_FALSE(stale);
  EXPECT_EQ(stale.error().code, am::Errc::conflict);
  EXPECT_EQ(take(session.model_file(ref, file)).triangles(), 1u);
}

TEST_F(ModelSession, DisconnectedStorageAndStaleIndex) {
  RecordProperty("req", "ADR-0057|K-15|K-66");
  auto session = take(CatalogSession::open(root));
  fs::rename(root / "assets", root / "disconnected");
  const auto sources = take(session.model_sources(asset.id));
  ASSERT_EQ(sources.files.size(),2u);
  const auto& part = sources.files.front();
  EXPECT_EQ(part.id,file);
  EXPECT_EQ(part.sha256,perf::sha(source));
  EXPECT_EQ(part.axis.effective,"z");
  EXPECT_FALSE(session.model_file(ref, file));
  fs::rename(root / "disconnected", root / "assets");
  EXPECT_TRUE(session.model_file(ref,file,{},{},part.sha256,sources.manifest_sha256));
  auto old = session.model_file(ref,file,{},{},part.sha256,perf::sha("old manifest"));
  ASSERT_FALSE(old);
  EXPECT_EQ(old.error().code,am::Errc::conflict);
  {
    auto writer = take(am::catalog::Catalog::open(root, perf::options(true)));
    auto db = am::db::Connection::borrow(writer.library().database(am::library::DatabaseKind::index));
    take(db.exec("UPDATE assets SET manifest_sha256='wrong' WHERE asset_id='" + asset.id + "'"));
  }
  auto stale = session.model_file(ref, file);
  ASSERT_FALSE(stale);
  EXPECT_EQ(stale.error().code, am::Errc::conflict);
}

TEST_F(ModelSession, ThreeMfPackageErrorsLimitsAndCancellation) {
  RecordProperty("req","ADR-0068");
  namespace mf = three_mf_test;
  auto a = perf::asset({},7);
  const auto package = mf::project(mf::model());
  auto collision = mf::package({{"3D/a.model",mf::model()},{"3D/b.model",mf::model()}});
  for (auto at = collision.find("3D/b.model"); at != std::string::npos; at = collision.find("3D/b.model"))
    collision[at+3] = 'A'; // Rename in both local and central records.
  a.files = {{"valid.3mf",uuid(),package},{"short.3mf",uuid(),package.substr(0,package.size()-1)},
             {"empty.gcode.3mf",uuid(),mf::package({})},
             {"missing.3mf",uuid(),mf::package({{"_rels/.rels",mf::rels("/missing.model")}})},
             {"bad.3mf",uuid(),mf::project(mf::model("",mf::item(1)))},{"collision.3mf",uuid(),collision}};
  {
    auto writer = take(am::catalog::Catalog::open(root,perf::options(true)));
    perf::create(writer,a,root / "scratch");
  }
  auto s = take(CatalogSession::open(root));
  am::repository::AssetRef target{library,a.id};
  for (std::size_t i=1; i<a.files.size(); ++i) {
    auto result = s.model_file(target,a.files[i].id);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().message_id,i==2 ? "am.model.no_model_3mf" : "am.model.invalid_3mf");
  }
  std::stop_source stop;
  auto progress = [&](auto,auto total) { EXPECT_EQ(total,package.size()); stop.request_stop(); };
  am::geometry::ModelLimits limits;
  limits.working_bytes = package.size()-1;
  auto refused = s.model_file(target,a.files[0].id,{},progress,{},{},limits);
  ASSERT_FALSE(refused);
  EXPECT_EQ(refused.error().ctx.operation,"model.limit");
  EXPECT_FALSE(stop.stop_requested());
  auto cancelled = s.model_file(target,a.files[0].id,stop.get_token(),progress);
  ASSERT_FALSE(cancelled);
  EXPECT_EQ(cancelled.error().code,am::Errc::cancelled);
}

TEST_F(ModelSession, ThreeMfStoredAndDeflatedVerifiedBeforeParsing) {
  RecordProperty("req","ADR-0068|ADR-0057");
  namespace mf = three_mf_test;
  namespace az = am::asset_zip;
  auto a = perf::asset({},8);
  auto data = mf::package({{"_rels/.rels",mf::rels("/3D/3dmodel.model")},{"3D/3dmodel.model",mf::model()},
                           {"Metadata/plate_1.png",pictures_test::png(8)}});
#ifdef AM_TEST_MODEL_IMAGES
  auto warm = am::application::make_project_cache();
#endif
  a.files = {{"part.3mf",uuid(),data}};
  {
    auto writer = take(am::catalog::Catalog::open(root,perf::options(true)));
    perf::create(writer,a,root / "scratch");
  }
  const am::repository::AssetRef target{library,a.id};
  const auto path = root / "assets" / a.id.substr(34) / (a.id + ".zip");
  for (int i=0; i<3; ++i) {
    {
      CatalogOptions options;
      options.disk_cache = false;
      auto s = take(CatalogSession::open(root,options));
#ifdef AM_TEST_MODEL_IMAGES
      const auto manifest = take(s.gui_thumbnail(a.id,256,{})).manifest_sha256;
      auto cold = am::application::make_project_cache();
      auto cached = take(s.project_picture(target,a.files[0].id,manifest,512,*warm));
      EXPECT_EQ(cached.cache_hit,i != 0);
      EXPECT_EQ(cached.pixels.width,8);
      auto other = take(CatalogSession::open(root,options));
      auto picture = other.project_picture(target,a.files[0].id,manifest,512,*cold);
      if (i == 2) {
        ASSERT_FALSE(picture);
        EXPECT_EQ(picture.error().message_id,"am.model.source_changed");
        EXPECT_FALSE(other.project_picture(target,a.files[0].id,manifest,512,*cold));
      } else {
        ASSERT_TRUE(picture);
        EXPECT_EQ(picture->pixels.width,8);
      }
#endif
      auto result = s.model_file(target,a.files[0].id);
      if (i == 2) {
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().message_id,"am.model.source_changed");
        break;
      }
      ASSERT_TRUE(result) << result.error().message_id;
      EXPECT_EQ(result->triangles(),1u);
    }
    auto sink = std::make_shared<az::MemorySink>();
    {
      auto lib = take(am::library::Library::open(root,perf::options(false,am::library::Mode::read_only)));
      auto snap = take(lib.assets().snapshot(target,true));
      auto writer = take(az::ZipWriter::create(sink));
      az::ReadBudget budget{UINT64_MAX};
      for (const auto& entry : snap.archive().entries()) {
        if (!entry.raw_name.ends_with(".3mf")) {
          take(writer.copy_raw(snap.archive(),entry.index,budget));
          continue;
        }
        EXPECT_EQ(entry.method,i == 0 ? 0 : 8);
        if (i == 1) data.assign(data.size(),'x'); // Correct outer CRC, wrong digest, invalid inner ZIP.
        az::EntryOptions opts;
        opts.uncompressed_size = data.size();
        auto out = take(writer.begin_entry(entry.raw_name,opts));
        take(out.write(std::as_bytes(std::span(data))));
        take(out.finish());
      }
      take(writer.finish());
    }
    perf::write(path,std::string(reinterpret_cast<const char*>(sink->bytes().data()),sink->bytes().size()));
  }
}

TEST_F(ModelSession, RejectsWrongDigestEvenWithValidZipCrc) {
  RecordProperty("req", "ADR-0057");
  // Keep the original manifest but write a different, valid STL of the same length.
  auto sink = std::make_shared<am::asset_zip::MemorySink>();
  std::size_t payload = 0;
  {
    auto lib = take(am::library::Library::open(root, perf::options(false, am::library::Mode::read_only)));
    auto snap = take(lib.assets().snapshot(ref, true));
    const auto path = snap.manifest().known().at("files").at(0).at("storage_path").get<std::string>();
    auto writer = take(am::asset_zip::ZipWriter::create(sink));
    am::asset_zip::ReadBudget budget{UINT64_MAX};
    for (const auto& entry : snap.archive().entries()) {
      if (entry.raw_name != path) {
        take(writer.copy_raw(snap.archive(), entry.index, budget));
        continue;
      }
      source[source.find("3 0 0")] = '2';
      am::asset_zip::EntryOptions opts;
      opts.method = am::asset_zip::CompressionMethod::stored;
      opts.uncompressed_size = source.size();
      auto out = take(writer.begin_entry(path, opts));
      take(out.write(std::as_bytes(std::span(source))));
      payload = static_cast<std::size_t>(take(out.finish()).data_offset);
    }
    take(writer.finish());
  }
  ASSERT_GT(payload, 0u);
  std::string data(reinterpret_cast<const char*>(sink->bytes().data()), sink->bytes().size());
  perf::write(zip, data);
  auto session = take(CatalogSession::open(root));
  auto mismatch = session.model_file(ref, file);
  ASSERT_FALSE(mismatch);
  EXPECT_EQ(mismatch.error().message_id, "am.model.source_changed");
  // Restore the original STL without updating the CRC of the rewritten entry.
  data[payload + source.find("2 0 0")] = '3';
  perf::write(zip, data);
  auto damaged = session.model_file(ref, file);
  ASSERT_FALSE(damaged);
  EXPECT_NE(damaged.error().message_id, "am.model.source_changed");
}

TEST_F(ModelSession, BudgetAndCancellationAtReadBoundary) {
  RecordProperty("req", "ADR-0057");
  CatalogOptions options;
  options.model_limits.working_bytes = 65536;
  auto limited = take(CatalogSession::open(root, options));
  int calls = 0;
  std::stop_source stop;
  auto progress = [&](std::uint64_t, std::uint64_t) { ++calls; stop.request_stop(); };
  auto refused = limited.model_file(ref, file, {}, progress);
  ASSERT_FALSE(refused);
  EXPECT_EQ(refused.error().message_id, "am.model.too_large");
  EXPECT_EQ(calls, 0);
  auto session = take(CatalogSession::open(root));
  auto cancelled = session.model_file(ref, file, stop.get_token(), progress);
  ASSERT_FALSE(cancelled);
  EXPECT_EQ(cancelled.error().code, am::Errc::cancelled);
  auto again = session.model_file(ref, file, stop.get_token(), progress);
  ASSERT_FALSE(again);
  EXPECT_EQ(again.error().code, am::Errc::cancelled);
  EXPECT_EQ(calls, 1);
}
}  // namespace
