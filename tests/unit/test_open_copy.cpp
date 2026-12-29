#include <gtest/gtest.h>
#include "fault_world.hpp"
#include "am/application/open_copy.hpp"
#include "am/application/job_service.hpp"
#include "am/application/user_config.hpp"
#include "../../src/application/common/copy_internal.hpp"

namespace {
using namespace fault_test;
namespace cp = am::application::copies;
namespace d = cp::detail;
using Version = am::repository::FileVersion;

struct OpenCopy : testing::Test {
  fs::path work = test_scratch::directory(AM_COPY_ROOT) / am::Uuid::v4().to_string();
  fs::path root = work / "library", config = work / "config";
  am::repository::AssetRef ref;
  Version version;
  void SetUp() override {
    RecordProperty("req", "ADR-0064");
    fs::create_directories(config);
    take(am::library::Library::init(root));
  }
  am::repository::AssetSnapshot create(std::string name = "part.stl", std::string content = "original",
                                      const std::map<std::string, std::string>& extra = {}) {
    auto q = request(work / "source");
    auto& files = q.files.front().files;
    files.front().path = name;
    write(files.front().source, content);
    for (const auto& [key, data] : extra) {
      am::repository::FileInput input;
      input.source = work / "input" / d::path(key);
      input.path = key;
      write(input.source, data);
      files.push_back(input);
    }
    auto catalog = take(am::catalog::Catalog::open(root, writable()));
    ref = take(catalog.create(q)).change.ref;
    auto snap = take(catalog.library().assets().snapshot(ref, true));
    for (const auto& f : snap.manifest().known().at("files"))
      if (f.at("storage_path").get<std::string>().ends_with("/" + name))
        version = {f.at("id").get<std::string>(), f.at("sha256").get<std::string>()};
    return snap;
  }
};
TEST_F(OpenCopy, ObjMaterialAndRelativeTexture) {
  auto snap = create("mesh/a.obj", "\xef\xbb\xbfmtllib \"a b.mtl\" other.mtl # note\r\nf 1//1 2//1 3//1\n",
                     {{"mesh/a b.mtl", "map_Kd -s 1 2 3 -clamp on \"images/a b.png\"\r\nbump -bm .3 bad.jpg"},
                      {"mesh/images/a b.png", "texture"}, {"mesh/other.mtl", "map_Ka ../outside.png\n"
                       "map_Kd C:\\test.bmp\nmap_Ks /abs.png\nmap_Bump -unknown foo.bmp\n"},
                      {"mesh/unrelated.bmp", "not referenced"}});
  auto plan = d::plan(snap, version, {});
  ASSERT_EQ(plan.files.size(), 4u);
  EXPECT_EQ(plan.warnings.size(), 5u);
  for (const auto& member : plan.files) {
    auto target = work / "out" / d::path(member.relative);
    fs::create_directories(target.parent_path());
    auto identity = d::extract(snap, member, *plan.budget, config, target, {});
    EXPECT_EQ(identity.size, member.size);
    EXPECT_EQ(d::hex(hash(target)), member.sha);
  }
  EXPECT_EQ(bytes(work / "out/mesh/images/a b.png"), "texture");
}
TEST_F(OpenCopy, RefuseNetworkInMaterial) {
  auto snap = create("a.obj", "mtllib a.mtl", {{"a.mtl", "map_Kd -s 1 2 \\\\server\\share\\x.png"}});
  EXPECT_THROW(d::plan(snap, version, {}), am::Error);
}
TEST_F(OpenCopy, RefuseUriAndWarnOnMissing) {
  auto snap = create("a.obj", "mtllib missing.mtl");
  EXPECT_EQ(d::plan(snap, version, {}).warnings.size(), 1u);
  write(work / "edited", "mtllib https://example.invalid/x.mtl");
  auto file = take(am::paths::open_source(work / "edited"));
  EXPECT_THROW(d::check_references(*file, "a.obj", {}), am::Error);
}
TEST_F(OpenCopy, PublishVerifiedBytesOnlyAndNeverReplace) {
  auto snap = create();
  auto plan = d::plan(snap, version, {});
  auto member = plan.files.front();
  auto target = work / "out.stl";
  auto attempt = [&] { d::extract(snap, member, *plan.budget, config, target, {}); };
  member.sha = std::string(64, '0');
  EXPECT_THROW(attempt(), am::Error);
  member = plan.files.front();
  member.size = UINT64_MAX;
  EXPECT_THROW(attempt(), am::Error);
  member = plan.files.front();
  std::stop_source stop;
  EXPECT_THROW(d::extract(snap, member, *plan.budget, config, target, stop.get_token(),
                          [&](auto) { stop.request_stop(); }), am::Error);
  EXPECT_FALSE(fs::exists(target));
  write(target, "only copy");
  EXPECT_THROW(attempt(), am::Error);
  EXPECT_EQ(bytes(target), "only copy");
  EXPECT_TRUE(fs::is_empty(config));
}

TEST_F(OpenCopy, ReadOnlyForeignAndTrashNeverChangeTheAsset) {
  (void)create("mesh/part.stl","original");
  auto opts = writable();
  opts.mode = am::library::Mode::read_only;
  cp::Options options{config};
  EXPECT_EQ(take(am::application::default_state_dir({},config)),config);
  EXPECT_EQ(take(am::application::default_log_dir({},config)),config / "logs");
  auto test = [&](const auto& zip) {
    auto lib = take(am::library::Library::open(root,opts));
    auto before = hash(zip);
    am::db::IndexStore index(lib.database(am::library::DatabaseKind::index));
    auto rows = take(index.sync_state(ref.asset_id));
    ASSERT_EQ(rows.size(),1u);
    auto copy = take(cp::open(options,lib,ref,version,"test"));
    auto file = copy.directory / "mesh/part.stl";
    EXPECT_EQ(bytes(file),"original");
    write(file,"only edit");
    auto second = take(cp::open(options,lib,ref,version,"second"));
    EXPECT_EQ(second.id,copy.id);
    EXPECT_EQ(bytes(file),"only edit");
    ASSERT_EQ(second.files.size(),1u);
    EXPECT_TRUE(second.files.front().changed);
    EXPECT_EQ(take(index.sync_state(ref.asset_id)),rows);
    EXPECT_EQ(hash(zip),before);
    EXPECT_EQ(take(lib.assets().snapshot(ref,true)).revision(),copy.revision);
    options.safe_mode = true;
    EXPECT_FALSE(cp::open(options,lib,ref,version,"test"));
    EXPECT_FALSE(cp::discard(options,copy.id,"mesh/part.stl",d::hex(hash(file))));
    EXPECT_FALSE(cp::cleanup(options));
    EXPECT_EQ(take(cp::list(options)).size(),1u);
    options.safe_mode = false;
    take(cp::discard(options,copy.id,"mesh/part.stl",d::hex(hash(file))));
    EXPECT_TRUE(take(cp::list(options)).empty());
  };
  test(asset_path(root,ref.asset_id));
  {
    auto cat = take(am::catalog::Catalog::open(root,writable()));
    take(cat.trash(ref));
  }
  test(root / "trash" / (ref.asset_id + ".zip"));
}
TEST_F(OpenCopy, CleanupNeedsEveryFileAndExclusiveAccess) {
  (void)create("mesh/part.obj","mtllib part.mtl",{{"mesh/part.mtl","newmtl known"}});
  auto lib = take(am::library::Library::open(root,writable()));
  cp::Options options{config};
  auto copy = take(cp::open(options,lib,ref,version,"test"));
  auto main = copy.directory / "mesh/part.obj", dep = copy.directory / "mesh/part.mtl";
  ASSERT_EQ(take(cp::cleanup(options)),0u);
  options.retention = std::chrono::seconds(0);
  write(dep,"newmtl edits");
  EXPECT_EQ(take(cp::cleanup(options)),0u);
  EXPECT_EQ(bytes(main),"mtllib part.mtl");
  write(dep,"newmtl known");
#ifdef _WIN32
  {
    auto reader = take(am::paths::open_source(dep));
    EXPECT_EQ(take(cp::cleanup(options)),0u);
    EXPECT_FALSE(cp::discard(options,copy.id,"mesh/part.mtl",d::hex(hash(dep))));
    EXPECT_TRUE(fs::exists(main));
  }
#endif
  fs::create_hard_link(main,work / "outside");
  EXPECT_EQ(take(cp::cleanup(options)),0u);
  fs::remove(work / "outside");
  auto side = copy.directory / "copy.json";
  write(side,"neighbor");
  EXPECT_EQ(take(cp::cleanup(options)),0u);
  auto confirmed = d::hex(hash(side));
  write(side,"new work");
  EXPECT_FALSE(cp::discard(options,copy.id,"copy.json",confirmed));
  EXPECT_FALSE(cp::discard(options,copy.id,"../part.obj",confirmed));
  EXPECT_EQ(bytes(side),"new work");
  take(cp::discard(options,copy.id,"copy.json",d::hex(hash(side))));
  EXPECT_TRUE(fs::exists(main));
  EXPECT_EQ(take(cp::cleanup(options)),1u);
  EXPECT_FALSE(fs::exists(copy.directory));
  EXPECT_TRUE(take(cp::list(options)).empty());
}
TEST_F(OpenCopy, MissingCorruptOrSwappedRecordKeepsFolder) {
  (void)create();
  auto lib = take(am::library::Library::open(root,writable()));
  cp::Options opts{config};
  opts.retention = std::chrono::seconds(0);
  auto copy = take(cp::open(opts,lib,ref,version,"test"));
  auto record = config / "open/records" / (copy.id + ".json");
  auto stale = bytes(record);
  write(record,"{");
  write(copy.directory.parent_path() / am::Uuid::v4().to_string() / "part.stl","original");
  auto all = take(cp::list(opts));
  ASSERT_EQ(all.size(),2u);
  EXPECT_TRUE(all.front().issue && all.back().issue);
  EXPECT_EQ(take(cp::cleanup(opts)),0u);
  write(record,stale);
  fs::rename(copy.directory,work / "saved");
  write(copy.directory / "part.stl","original");
  EXPECT_EQ(take(cp::cleanup(opts)),0u);
  EXPECT_EQ(bytes(copy.directory / "part.stl"),"original");
  EXPECT_EQ(bytes(work / "saved/part.stl"),"original");
}
TEST_F(OpenCopy, LinkOutsideAndNewNeighborAreNeverRemoved) {
  (void)create();
  auto lib = take(am::library::Library::open(root,writable()));
  cp::Options opts{config};
  opts.retention = std::chrono::seconds(0);
  auto copy = take(cp::open(opts,lib,ref,version,"test"));
  auto outside = work / "outside/part.stl";
  write(outside,"private");
  std::error_code ec;
  fs::create_directory_symlink(outside.parent_path(),copy.directory / "link",ec);
#ifdef _WIN32
  if (ec) fs::create_hard_link(outside,copy.directory / "link");
#else
  ASSERT_FALSE(ec);
#endif
  EXPECT_EQ(take(cp::cleanup(opts)),0u);
  EXPECT_FALSE(cp::discard(opts,copy.id,"link/part.stl",d::hex(hash(outside))));
  EXPECT_EQ(bytes(outside),"private");
  EXPECT_EQ(bytes(copy.directory / "part.stl"),"original");
}
TEST_F(OpenCopy, DiscardOnlyShownFile) {
  (void)create();
  cp::Options opts{config};
  auto lib = take(am::library::Library::open(root,writable()));
  auto copy = take(cp::open(opts,lib,ref,version,"test"));
  auto side = copy.directory / "saved-as.stl";
  auto main = copy.directory / "part.stl";
  write(side,"unique");
  write(main,"edit");
  take(cp::discard(opts,copy.id,"part.stl",d::hex(hash(main))));
  EXPECT_FALSE(fs::exists(main));
  auto before = hash(side);
  EXPECT_EQ(take(cp::open(opts,lib,ref,version,"test")).id,copy.id);
  EXPECT_EQ(bytes(main),"original");
  EXPECT_EQ(hash(side),before);
  EXPECT_EQ(bytes(side),"unique");
  EXPECT_EQ(take(cp::list(opts)).size(),1u);
}

TEST_F(OpenCopy, ConcurrentWindowCannotPublishAndCancelKeepsNothingInFiles) {
  (void)create();
  cp::Options opts{config};
  auto lib = take(am::library::Library::open(root,writable()));
  std::stop_source cancel;
  opts.point = [&](std::string_view step) {
    if (step != "before_publish") return;
    EXPECT_FALSE(cp::open(cp::Options{config},lib,ref,version,"another"));
    cancel.request_stop();
  };
  auto first = cp::open(opts,lib,ref,version,"first",cancel.get_token());
  ASSERT_FALSE(first);
  EXPECT_EQ(first.error().code,am::Errc::cancelled);
  auto all = take(cp::list(opts));
  ASSERT_EQ(all.size(),1u);
  EXPECT_EQ(all.front().phase,"preparing");
  EXPECT_TRUE(fs::is_empty(all.front().directory));
  opts.point = {};
  auto retry = take(cp::open(opts,lib,ref,version,"retry"));
  EXPECT_EQ(retry.id,all.front().id);
  EXPECT_EQ(bytes(retry.directory / "part.stl"),"original");
}
TEST_F(OpenCopy, BrokenTextureIsNotPublished) {
  std::uint64_t offset = 0;
  {
    auto snap = create("a.obj","mtllib a.mtl",{{"a.mtl","map_Kd map.png"},{"map.png","texture bytes"}});
    for (const auto& entry : snap.archive().entries()) if (entry.raw_name.ends_with("/map.png")) offset = entry.data_offset;
  }
  ASSERT_NE(offset,0u);
  {
    std::fstream zip(asset_path(root,ref.asset_id),std::ios::in | std::ios::out | std::ios::binary);
    zip.seekg(static_cast<std::streamoff>(offset));
    int first = zip.get();
    zip.seekp(static_cast<std::streamoff>(offset));
    zip.put(static_cast<char>(first ^ 0x40));
    ASSERT_TRUE(zip);
  }
  auto lib = take(am::library::Library::open(root,writable()));
  auto c = take(cp::open(cp::Options{config},lib,ref,version,"test"));
  EXPECT_EQ(c.warnings.size(),1u);
  EXPECT_EQ(c.files.size(),2u);
  EXPECT_FALSE(fs::exists(c.directory / "map.png"));
}

using am::application::JobService;
using am::application::JobServiceOptions;
struct OpenCopyReturn : OpenCopy {
  cp::Options opts{config};
  std::optional<JobService> owner;
  cp::Copy copy;
  fs::path main;
  void SetUp() override {
    OpenCopy::SetUp();
    opts.quiet = std::chrono::milliseconds(1);
    opts.timeout = std::chrono::seconds(2);
    (void)create();
    JobServiceOptions o;
    o.poll_backup_schedule = false;
    o.auto_retries = 0;
    owner.emplace(take(JobService::open(root,o,writable())));
    copy = take(cp::open(opts,cat().library(),ref,version,"test"));
    main = copy.directory / "part.stl";
  }
  am::catalog::Catalog& cat() { return owner->catalog(); }
  cp::Copy check(cp::Scan mode = cp::Scan::full) {
    return take(cp::inspect(opts,copy.id,mode));
  }
  cp::Return edit(cp::Action action = cp::Action::replace, std::string relative = "part.stl") {
    return {copy.id,relative,d::hex(hash(copy.directory / relative)),action,false,true};
  }
  am::contracts::JobRecord run(am::contracts::JobSpec spec) {
    auto id = take(owner->enqueue(spec)).job_id;
    take(owner->run({},am::jobs::RunMode::keep_session,id));
    return take(owner->store().get(id)).value();
  }
  cp::Copy settle() { return take(cp::reconcile(opts,cat(),copy.id)); }
  void external(std::string data) {
    am::asset_files::Request req;
    req.asset_id = ref.asset_id;
    req.action = data.empty() ? "remove" : "replace";
    req.yes = true;
    req.target.file_id = version.file_id;
    if (!data.empty()) {
      auto file = work / "other/part.stl";
      write(file,data);
      req.paths = {file};
    }
    auto done = run(take(am::asset_files::prepare(cat(),req)));
    ASSERT_EQ(done.state,am::contracts::JobState::succeeded) << done.error_json.value_or("");
  }
};
TEST_F(OpenCopyReturn, IdenticalStatRenameAndIncompleteSave) {
  // DrvFS can read subsecond timestamps but round explicit timestamp writes
  // to whole seconds. Start with a real confirmed base it can reproduce.
  write(main,"baseline");
  auto initial = std::chrono::time_point_cast<std::chrono::seconds>(fs::last_write_time(main));
  fs::last_write_time(main,initial);
  ASSERT_EQ(run(take(cp::prepare(opts,cat(),edit()))).state,am::contracts::JobState::succeeded);
  auto base = settle().files.front().identity;
  write(main,"modified");
  fs::last_write_time(main,initial);
  auto fast = check(cp::Scan::metadata);
  ASSERT_EQ(fast.files.front().identity,base);
  EXPECT_FALSE(fast.files.front().changed);
  EXPECT_TRUE(fast.files.front().sha256.empty());
  auto full = check();
  EXPECT_TRUE(full.files.front().changed);
  EXPECT_EQ(full.files.front().sha256,d::hex(hash(main)));
  auto tmp = copy.directory / "temp";
  write(tmp,"baseline");
  fs::last_write_time(tmp,initial);
  fs::rename(tmp,main);
  auto renamed = check(cp::Scan::metadata);
  ASSERT_EQ(renamed.files.front().identity.size,base.size);
  ASSERT_EQ(renamed.files.front().identity.mtime_ns,base.mtime_ns);
  ASSERT_NE(renamed.files.front().identity.file,base.file);
  EXPECT_TRUE(renamed.files.front().changed);
  EXPECT_FALSE(check().files.front().changed);
  int samples = 0;
  opts.point = [&](auto step) {
    if (step == "sample" && ++samples == 1) {
      write(tmp,"final");
      fs::rename(tmp,main);
    }
  };
  EXPECT_TRUE(check().files.front().changed);
  EXPECT_GE(samples,2);
  auto r = edit();
  opts.timeout = std::chrono::milliseconds(40);
  opts.point = [&](auto step) {
    if (step == "sample") write(main,std::string(++samples,'x'));
  };
  EXPECT_FALSE(cp::prepare(opts,cat(),r));
  EXPECT_FALSE(cp::inspect(opts,copy.id,cp::Scan::full));
  EXPECT_TRUE(take(cp::list(opts)).front().pending_job.empty());
  std::stop_source cancel;
  opts.timeout = std::chrono::seconds(2);
  opts.point = [&](auto) { cancel.request_stop(); };
  auto stopped = cp::inspect(opts,copy.id,cp::Scan::full,cancel.get_token());
  ASSERT_FALSE(stopped);
  EXPECT_EQ(stopped.error().code,am::Errc::cancelled);
}
TEST_F(OpenCopyReturn, LateSaveStaysChangedAndConfirmedReplaceAdvancesBase) {
  write(main,"accepted");
  auto r = edit();
  EXPECT_TRUE(cp::preview(opts,cat(),r));
  auto job = take(cp::prepare(opts,cat(),r));
  EXPECT_FALSE(cp::prepare(opts,cat(),r));
  auto result = run(job);
  ASSERT_EQ(result.state,am::contracts::JobState::succeeded) << result.error_json.value_or("");
  write(main,"new work");
  auto updated = settle();
  EXPECT_EQ(updated.base.sha256,r.sha256);
  EXPECT_EQ(updated.revision,2u);
  EXPECT_TRUE(updated.pending_job.empty());
  EXPECT_TRUE(check().files.front().changed);
  EXPECT_EQ(bytes(main),"new work");
  ASSERT_EQ(run(take(cp::prepare(opts,cat(),edit()))).state,am::contracts::JobState::succeeded);
  EXPECT_EQ(settle().revision,3u);
  EXPECT_FALSE(check().files.front().changed);
  write(main,"another save");
  EXPECT_TRUE(check().files.front().changed);
}
TEST_F(OpenCopyReturn, RequireConsentAndRememberAddedBytesPerPath) {
  auto other = copy.directory / "new.stl";
  write(other,"save as");
  auto r = edit(cp::Action::add,"new.stl");
  r.confirmed = false;
  EXPECT_TRUE(cp::preview(opts,cat(),r));
  EXPECT_FALSE(cp::prepare(opts,cat(),r));
  r.confirmed = true;
  EXPECT_FALSE(cp::prepare(opts,cat(),edit(cp::Action::replace,"new.stl")));
  auto spec = take(cp::prepare(opts,cat(),r));
  auto result = run(spec);
  ASSERT_EQ(result.state,am::contracts::JobState::succeeded) << result.error_json.value_or("");
  EXPECT_EQ(settle().base.sha256,version.sha256);
  auto checked = check();
  ASSERT_EQ(checked.files.size(),2u);
  for (const auto& f : checked.files) EXPECT_FALSE(f.changed);
  opts.retention = std::chrono::seconds(0);
  EXPECT_EQ(take(cp::cleanup(opts)),0u);
  EXPECT_EQ(bytes(other),"save as");
  write(other,"new contents");
  EXPECT_TRUE(check().files.front().changed);
  write(main,"save as");
  auto skip = edit(cp::Action::add);
  ASSERT_EQ(run(take(cp::prepare(opts,cat(),skip))).state,am::contracts::JobState::succeeded);
  (void)settle();
  EXPECT_TRUE(check().files.back().changed);
  skip.keep_duplicates = true;
  ASSERT_EQ(run(take(cp::prepare(opts,cat(),skip))).state,am::contracts::JobState::succeeded);
  (void)settle();
  EXPECT_FALSE(check().files.back().changed);
  take(cp::discard(opts,copy.id,"new.stl",d::hex(hash(other))));
  EXPECT_EQ(take(cp::cleanup(opts)),1u);
}
TEST_F(OpenCopyReturn, ChangedOrDeletedTargetOnlyAllowsAddButSameBaseIsValid) {
  write(main,"wanted");
  auto r = edit();
  external("other");
  EXPECT_FALSE(cp::preview(opts,cat(),r));
  EXPECT_FALSE(cp::prepare(opts,cat(),r));
  EXPECT_TRUE(take(cp::open(opts,cat().library(),ref,version,"test")).conflict);
  EXPECT_TRUE(cp::preview(opts,cat(),edit(cp::Action::add)));
  external("original");
  EXPECT_TRUE(cp::preview(opts,cat(),r));
  external("");
  EXPECT_FALSE(cp::prepare(opts,cat(),r));
  EXPECT_TRUE(cp::preview(opts,cat(),edit(cp::Action::add)));
  EXPECT_EQ(bytes(main),"wanted");
}
TEST_F(OpenCopyReturn, ConfirmationRaceAndAssetRaceLeaveBothEdits) {
  write(main,"first");
  auto r = edit();
  write(main,"later");
  EXPECT_FALSE(cp::prepare(opts,cat(),r));
  auto job = take(cp::prepare(opts,cat(),edit()));
  external("elsewhere");
  EXPECT_EQ(run(job).state,am::contracts::JobState::failed);
  EXPECT_EQ(settle().base.sha256,version.sha256);
  EXPECT_TRUE(check().files.front().changed);
  EXPECT_EQ(bytes(main),"later");
  auto snap = take(cat().library().assets().snapshot(ref));
  EXPECT_EQ(snap.revision(),2u);
}
TEST_F(OpenCopyReturn, ForeignReadOnlyTrashAndSafeModeRefuseReturn) {
  write(main,"edit");
  auto r = edit(cp::Action::add);
  opts.safe_mode = true;
  EXPECT_FALSE(cp::prepare(opts,cat(),r));
  opts.safe_mode = false;
  auto other = work / "foreign";
  take(am::library::Library::init(other));
  auto foreign = take(am::catalog::Catalog::open(other,writable()));
  EXPECT_FALSE(cp::prepare(opts,foreign,r));
  take(cat().trash(ref));
  EXPECT_FALSE(cp::prepare(opts,cat(),r));
  take(cat().restore(ref));
  owner.reset();
  auto o = writable();
  o.mode = am::library::Mode::read_only;
  auto ro = take(am::catalog::Catalog::open(root,o));
  EXPECT_FALSE(cp::prepare(opts,ro,r));
  EXPECT_EQ(bytes(main),"edit");
}

TEST_F(OpenCopyReturn, ReworkRefreshesStaleMainAndPreservesEdits) {
  external("current");
  Version now{version.file_id,d::hex(hash(work / "other/part.stl"))};
  auto fresh = take(cp::open(opts,cat().library(),ref,now,"test"));
  EXPECT_EQ(fresh.base.sha256,now.sha256);
  EXPECT_EQ(fresh.revision,2u);
  EXPECT_FALSE(fresh.conflict);
  EXPECT_EQ(bytes(main),"current");
  write(main,"unique edit");
  auto before = hash(main);
  external("again");
  auto edited = take(cp::open(opts,cat().library(),ref,version,"test"));
  EXPECT_TRUE(edited.conflict);
  EXPECT_EQ(hash(main),before);
}
TEST_F(OpenCopyReturn, ReworkOpenAfterAddingMain) {
  write(main,"another version");
  auto added = edit(cp::Action::add);
  ASSERT_EQ(run(take(cp::prepare(opts,cat(),added))).state,am::contracts::JobState::succeeded);
  (void)settle();
  auto reopened = take(cp::open(opts,cat().library(),ref,version,"test"));
  EXPECT_EQ(bytes(main),"original");
  EXPECT_FALSE(reopened.conflict);
  auto snap = take(cat().library().assets().snapshot(ref));
  const auto& rows = snap.manifest().known().at("files");
  EXPECT_TRUE(std::any_of(rows.begin(),rows.end(),[&](const auto& f) { return f.at("sha256") == added.sha256; }));
}
TEST_F(OpenCopyReturn, ReworkMissingMainUsesLatestVersion) {
  auto side = copy.directory / "side.stl";
  write(side,"unpublished");
  auto before = hash(side);
  fs::remove(main);
  external("new base");
  auto result = cp::open(opts,cat().library(),ref,version,"test");
  EXPECT_EQ(hash(side),before);
  ASSERT_TRUE(result);
  EXPECT_EQ(bytes(main),"new base");
  EXPECT_EQ(result->base.sha256,d::hex(hash(main)));
  EXPECT_EQ(result->revision,2u);
  EXPECT_FALSE(result->conflict);
}
TEST_F(OpenCopy, ReworkRepairsMissingMembersOnly) {
  (void)create("mesh.obj","mtllib a.mtl",{{"a.mtl","map_Kd tex.png"},{"tex.png","base texture"}});
  cp::Options options{config};
  options.quiet = std::chrono::milliseconds(1);
  auto lib = take(am::library::Library::open(root,writable()));
  auto c = take(cp::open(options,lib,ref,version,"test"));
  auto obj = c.directory / "mesh.obj", mtl = c.directory / "a.mtl", tex = c.directory / "tex.png";
  write(mtl,"map_Kd tex.png # local change");
  auto before = hash(mtl);
  fs::remove(tex);
  EXPECT_TRUE(cp::open(options,lib,ref,version,"test"));
  EXPECT_EQ(bytes(tex),"base texture");
  EXPECT_EQ(hash(mtl),before);
  write(obj,"local edit");
  take(cp::discard(options,c.id,"mesh.obj",d::hex(hash(obj))));
  auto result = cp::open(options,lib,ref,version,"test");
  EXPECT_EQ(hash(mtl),before);
  ASSERT_TRUE(result);
  EXPECT_EQ(bytes(obj),"mtllib a.mtl");
  EXPECT_EQ(bytes(tex),"base texture");
}
TEST_F(OpenCopyReturn, ReworkMovedRootReusesEdit) {
  write(main,"edit before move");
  auto before = hash(main);
  owner.reset();
  auto moved = work / "moved";
  fs::rename(root,moved);
  auto other = take(am::catalog::Catalog::open(moved,writable()));
  auto result = cp::open(opts,other.library(),ref,version,"test");
  EXPECT_EQ(hash(main),before);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->id,copy.id);
  EXPECT_EQ(result->library_root,moved);
  EXPECT_EQ(take(cp::list(opts)).front().library_root,moved);
  EXPECT_TRUE(cp::preview(opts,other,edit()));
}
TEST_F(OpenCopyReturn, ReworkTwoLiveRootsHaveSeparateCopies) {
  write(main,"independent");
  auto before = hash(main);
  owner.reset();
  auto clone = work / "clone";
  fs::copy(root,clone,fs::copy_options::recursive);
  auto other = take(am::catalog::Catalog::open(clone,writable()));
  auto result = cp::open(opts,other.library(),ref,version,"test");
  EXPECT_EQ(hash(main),before);
  ASSERT_TRUE(result);
  EXPECT_NE(result->id,copy.id);
  EXPECT_EQ(bytes(result->directory / "part.stl"),"original");
  EXPECT_FALSE(cp::prepare(opts,other,edit()));
  auto lib = take(am::library::Library::open(root,writable()));
  EXPECT_EQ(take(cp::open(opts,lib,ref,version,"test")).id,copy.id);
  EXPECT_EQ(take(cp::list(opts)).size(),2u);
  EXPECT_EQ(hash(main),before);
}
TEST_F(OpenCopyReturn, ReworkUnqueuedReturnCanBePreparedAgain) {
  write(main,"only edit");
  auto before = hash(main);
  (void)take(cp::prepare(opts,cat(),edit()));
  auto result = cp::reconcile(opts,cat(),copy.id);
  EXPECT_EQ(hash(main),before);
  ASSERT_TRUE(result);
  EXPECT_TRUE(result->pending_job.empty());
  EXPECT_TRUE(check().files.front().changed);
  EXPECT_TRUE(cp::prepare(opts,cat(),edit()));
  EXPECT_EQ(take(cat().library().assets().snapshot(ref)).revision(),1u);
}
TEST_F(OpenCopyReturn, ReworkRemovedCompletedJobUsesHistory) {
  write(main,"returned");
  auto r = edit();
  auto job = run(take(cp::prepare(opts,cat(),r)));
  ASSERT_EQ(job.state,am::contracts::JobState::succeeded);
  take(owner->store().remove(job.job_id));
  write(main,"new edit");
  auto before = hash(main);
  auto result = cp::reconcile(opts,cat(),copy.id);
  EXPECT_EQ(hash(main),before);
  ASSERT_TRUE(result);
  EXPECT_TRUE(result->pending_job.empty());
  EXPECT_EQ(result->base.sha256,r.sha256);
  EXPECT_EQ(result->revision,2u);
  EXPECT_TRUE(check().files.front().changed);
}
// The window checks a return while its job is still publishing the archive.
TEST_F(OpenCopyReturn, RunningJobIsPendingRatherThanUncertain) {
  write(main,"returned");
  auto spec = take(cp::prepare(opts,cat(),edit()));
  auto job = run(spec);
  ASSERT_EQ(job.state,am::contracts::JobState::succeeded);
  const auto op = nlohmann::ordered_json::parse(job.params_json).at("op_id").get<std::string>();
  auto db = am::db::Connection::borrow(cat().library().database(am::library::DatabaseKind::state));
  auto put = [&](std::string_view state, const std::string& result) {
    auto stmt = take(db.prepare("UPDATE jobs SET state=?,result_json=? WHERE job_id=?"));
    take(stmt.bind(1,state));
    take(stmt.bind(2,result));
    take(stmt.bind(3,job.job_id));
    ASSERT_EQ(take(stmt.step()),am::db::Step::done);
  };
  // Archive replaced, journal not finished yet.
  const auto checkpoint = "{\"checkpoint\":{\"version\":1,\"op_id\":\"" + op + "\",\"no_op\":false,\"result\":" + *job.result_json + "}}";
  put("running",checkpoint);
  take(db.exec("INSERT INTO pending_ops(op_id,asset_id,kind,target_path,state,started_at,updated_at) VALUES('" + op +
                  "','" + ref.asset_id + "','update','x','committed','x','x')"));
  auto during = cp::reconcile(opts,cat(),copy.id);
  ASSERT_TRUE(during) << during.error().message_id;
  EXPECT_EQ(during->pending_job,job.job_id);
  // The same evidence after the job has stopped is a real contradiction.
  put("cannot_continue_safely",checkpoint);
  auto stopped = cp::reconcile(opts,cat(),copy.id);
  ASSERT_FALSE(stopped);
  EXPECT_EQ(stopped.error().message_id,"am.files.uncertain");
  take(db.exec("DELETE FROM pending_ops"));
  put("succeeded",*job.result_json);
  EXPECT_TRUE(settle().pending_job.empty());
}
TEST_F(OpenCopyReturn, ReworkMovedLibraryWithPendingAdd) {
  write(main,"returned separately");
  auto r = edit(cp::Action::add);
  auto job = run(take(cp::prepare(opts,cat(),r)));
  ASSERT_EQ(job.state,am::contracts::JobState::succeeded);
  take(owner->store().remove(job.job_id));
  auto before = hash(main);
  owner.reset();
  auto moved = work / "moved";
  fs::rename(root,moved);
  auto other = take(am::catalog::Catalog::open(moved,writable()));
  auto result = cp::reconcile(opts,other,copy.id);
  EXPECT_EQ(hash(main),before);
  ASSERT_TRUE(result);
  EXPECT_TRUE(result->pending_job.empty());
  EXPECT_EQ(result->library_root,moved);
  EXPECT_EQ(result->base.sha256,version.sha256);
  EXPECT_FALSE(check().files.front().changed);
  EXPECT_EQ(hash(main),before);
}
TEST_F(OpenCopyReturn, ReworkCollectsPrivateTempsOnly) {
  auto records = config / "open/records";
  auto name = [] { return am::Uuid::v4().to_string(); };
  auto part = records / (name()+".part"), temp = records / (name()+".tmp");
  auto neighbor = copy.directory / (name()+".part"), other = records / "user.tmp";
  auto link = records / (name()+".tmp"), dir = records / (name()+".part");
  write(part,"staging");
  write(temp,"metadata");
  write(neighbor,"unique");
  write(other,"unrelated");
  fs::create_hard_link(neighbor,link);
  fs::create_directory(dir);
  opts.safe_mode = true;
  EXPECT_FALSE(cp::cleanup(opts));
  ASSERT_TRUE(fs::exists(part));
  opts.safe_mode = false;
  EXPECT_EQ(take(cp::cleanup(opts)),0u);
  EXPECT_FALSE(fs::exists(part));
  EXPECT_FALSE(fs::exists(temp));
  EXPECT_EQ(bytes(link),"unique");
  EXPECT_EQ(bytes(neighbor),"unique");
  EXPECT_EQ(bytes(other),"unrelated");
  EXPECT_TRUE(fs::is_directory(dir));
}
TEST_F(OpenCopy, ReworkStreamsLongFacesAndComments) {
  auto snap = create("a.obj",std::string(90000,' ') + "#" + std::string(100000,'x') + "\nf " +
                     std::string(130000,'1') + "\r\nmtllib a.mtl\n",
                     {{"a.mtl","newmtl " + std::string(120000,'y') + "\nmap_Kd tex.png"},{"tex.png","tex"}});
  auto plan = d::guard<d::Plan>([&]{return d::plan(snap,version,{});});
  ASSERT_TRUE(plan);
  EXPECT_EQ(plan->files.size(),3u);
}
TEST_F(OpenCopy, ReworkHashInsideTextureName) {
  auto snap = create("a.obj","mtllib a#2.mtl # comment",{{"a#2.mtl","map_Kd tex#1.png # text"},{"tex#1.png","tex"}});
  auto plan = d::plan(snap,version,{});
  ASSERT_EQ(plan.files.size(),3u);
  EXPECT_EQ(plan.files.back().relative,"tex#1.png");
}
TEST_F(OpenCopyReturn, ReworkUnchangedMetadataStillChecksBytesWithoutWaiting) {
  write(main,"baseline");
  auto initial = std::chrono::time_point_cast<std::chrono::seconds>(fs::last_write_time(main));
  fs::last_write_time(main,initial);
  ASSERT_EQ(run(take(cp::prepare(opts,cat(),edit()))).state,am::contracts::JobState::succeeded);
  auto base = settle().files.front().identity;
  write(main,"modified");
  fs::last_write_time(main,initial);
  ASSERT_EQ(take(am::paths::open_source(main))->identity(),base);
  int samples = 0;
  opts.point = [&](auto step) { if (step == "sample") ++samples; };
  auto c = take(cp::open(opts,cat().library(),ref,version,"test"));
  EXPECT_EQ(samples,0);
  EXPECT_TRUE(c.files.front().changed);
  EXPECT_EQ(c.files.front().sha256,d::hex(hash(main)));
}

TEST_F(OpenCopyReturn, ReworkExplicitResolutionBindsConfirmationToJob) {
  auto side = copy.directory / "draft.stl";
  write(main,"new work");
  write(side,"private");
  auto before = hash(main), other = hash(side);
  auto spec = take(cp::prepare(opts,cat(),edit()));
  external("changed in asset");
  EXPECT_FALSE(cp::reconcile(opts,cat(),copy.id));
  EXPECT_FALSE(cp::clear_pending(opts,copy.id,*spec.job_id,false));
  EXPECT_FALSE(cp::clear_pending(opts,copy.id,am::Uuid::v4().to_string(),true));
  opts.safe_mode = true;
  EXPECT_FALSE(cp::clear_pending(opts,copy.id,*spec.job_id,true));
  opts.safe_mode = false;
  EXPECT_EQ(take(cp::list(opts)).front().pending_job,*spec.job_id);
  auto result = take(cp::clear_pending(opts,copy.id,*spec.job_id,true));
  EXPECT_TRUE(result.pending_job.empty());
  EXPECT_EQ(result.base.sha256,version.sha256);
  EXPECT_EQ(hash(main),before);
  EXPECT_EQ(hash(side),other);
  EXPECT_TRUE(cp::prepare(opts,cat(),edit(cp::Action::add)));
}
TEST_F(OpenCopyReturn, ReworkMovedRootWithCompletedJobAndLaterSave) {
  write(main,"confirmed");
  auto r = edit();
  auto job = run(take(cp::prepare(opts,cat(),r)));
  ASSERT_EQ(job.state,am::contracts::JobState::succeeded);
  write(main,"later");
  auto before = hash(main);
  owner.reset();
  auto moved = work / "moved";
  fs::rename(root,moved);
  take(am::library::Library::init(root)); // A different library now uses the old path.
  auto other = take(am::catalog::Catalog::open(moved,writable()));
  auto result = take(cp::reconcile(opts,other,copy.id));
  EXPECT_EQ(result.library_root,moved);
  EXPECT_EQ(result.base.sha256,r.sha256);
  EXPECT_TRUE(result.pending_job.empty());
  EXPECT_TRUE(check().files.front().changed);
  EXPECT_EQ(hash(main),before);
}
TEST_F(OpenCopyReturn, ReworkStaleRefreshNeverRetiresLateSave) {
  external("fresh");
  auto side = copy.directory / "side.stl";
  write(side,"neighbor");
  auto before = hash(side);
  auto kept = take(cp::open(opts,cat().library(),ref,version,"test"));
  EXPECT_TRUE(kept.conflict);
  EXPECT_EQ(bytes(main),"original");
  EXPECT_EQ(hash(side),before);
  take(cp::discard(opts,copy.id,"side.stl",d::hex(before)));
  opts.point = [&](auto step) {
    if (step == "before_publish") write(main,"late work");
  };
  EXPECT_FALSE(cp::open(opts,cat().library(),ref,version,"test"));
  EXPECT_EQ(bytes(main),"late work");
  EXPECT_EQ(take(cp::list(opts)).front().base.sha256,version.sha256);
}
#ifdef _WIN32
TEST_F(OpenCopyReturn, ReworkBusyStaleMainIsMarkedAndRetried) {
  external("fresh");
  auto before = hash(main);
  {
    auto reader = take(am::paths::open_source(main,false));
    auto result = take(cp::open(opts,cat().library(),ref,version,"test"));
    ASSERT_TRUE(result.issue);
    EXPECT_EQ(result.issue->code,am::Errc::locked);
    EXPECT_EQ(hash(main),before);
  }
  EXPECT_FALSE(take(cp::open(opts,cat().library(),ref,version,"test")).issue);
  EXPECT_EQ(bytes(main),"fresh");
}
#endif
TEST_F(OpenCopyReturn, ReworkMissingMainNeverClobbersReappearingFile) {
  fs::remove(main);
  opts.point = [&](auto step) {
    if (step == "before_publish") write(main,"appeared");
  };
  EXPECT_FALSE(cp::open(opts,cat().library(),ref,version,"test"));
  EXPECT_EQ(bytes(main),"appeared");
}
TEST_F(OpenCopy, ReworkOnlyReferenceDirectivesAreBounded) {
  auto file = work / "input";
  for (const auto& prefix : {"mtllib ","map_Kd ","bump "}) {
    write(file,std::string(prefix)+std::string(70000,'x'));
    auto source = take(am::paths::open_source(file));
    EXPECT_THROW(d::check_references(*source,std::string_view(prefix) == "mtllib " ? "a.obj" : "a.mtl",{}),am::Error);
  }
  write(file,"mtllib a.mtl # " + std::string(100000,'x') + "\nmtllib file://host/share/x.mtl");
  auto source = take(am::paths::open_source(file));
  EXPECT_THROW(d::check_references(*source,"a.obj",{}),am::Error);
}
}  // namespace
