#include <gtest/gtest.h>
#include <set>
#include <stop_token>

#include "fault_world.hpp"
#include "am/application/job_service.hpp"
#include "am/services/asset_files/service.hpp"
#include "am/services/axis_jobs.hpp"
#include "am/services/catalog/query.hpp"
#include "am/services/model_axis.hpp"
#include "am/services/metadata/service.hpp"

namespace {
using namespace fault_test;
namespace files = am::asset_files;
using am::application::JobService;
using am::application::JobServiceOptions;

class AssetFiles : public ::testing::Test {
 protected:
  const fs::path work = fs::path(test_scratch::directory(AM_FAULT_TEST_ROOT))/am::Uuid::v4().to_string();
  const fs::path root = work/"library";
  std::optional<JobService> owner;
  std::string asset;
  void SetUp() override {
    RecordProperty("req","ADR-0058|ADR-0025");
    fs::create_directories(work);
    take(am::library::Library::init(root));
    open();
  }
  void open(JobServiceOptions options = {}) {
    owner.reset();
    options.poll_backup_schedule = false;
    owner.emplace(take(JobService::open(root,options,writable())));
  }
  fs::path source(const std::string& name, const std::string& data) {
    const auto f = work/"private-sources"/fs::path(std::u8string(name.begin(),name.end()));
    write(f,data);
    return f;
  }
  files::Request action(std::string name, std::vector<fs::path> sources = {}, std::string id = {}) {
    files::Request input;
    input.action = std::move(name);
    input.title = "  Test  ";
    input.asset_id = asset;
    input.target.file_id = std::move(id);
    input.yes = true;
    input.paths = std::move(sources);
    return input;
  }
  std::string queue(const files::Request& r) {
    auto spec = take(files::prepare(owner->catalog(),r));
    if (r.action == "create") asset = Json::parse(spec.params_json).at("asset_id").get<std::string>();
    return take(owner->enqueue(spec)).job_id;
  }
  am::contracts::JobRecord run(const std::string& id, std::stop_token stop = {}) {
    take(owner->run(stop,am::jobs::RunMode::keep_session,id));
    return take(owner->store().get(id)).value();
  }
  Json finish(const std::string& job) {
    const auto done = run(job);
    EXPECT_EQ(done.state,am::contracts::JobState::succeeded) << done.error_json.value_or("");
    return Json::parse(done.result_json.value());
  }
  Json execute(const files::Request& r) { return finish(queue(r)); }
  am::repository::AssetRef ref() { return {owner->catalog().library().config().library_id,asset}; }
  auto snapshot() { return take(owner->catalog().library().assets().snapshot(ref())); }
  Json manifest() { return Json::parse(snapshot().manifest_text()); }
  Json list() { return take(files::list(owner->catalog(),asset)).at("files"); }
  void verify() {
    auto report = take(owner->catalog().library().assets().verify(ref(),am::repository::VerifyLevel::full));
    ASSERT_FALSE(report.error) << am::to_log_string(*report.error);
    EXPECT_EQ(report.container_verification,am::repository::ContainerVerification::full);
    EXPECT_TRUE(report.v3_complete);
    const auto temp = root/".am"/".am-tmp";
    EXPECT_TRUE(!fs::exists(temp) || fs::is_empty(temp));
  }
};

TEST_F(AssetFiles, ModelAxisRecoveryAndCancellation) {
  RecordProperty("req","K-15|K-66");
  namespace axis = am::model_axis;
  execute(action("create",{source("part.stl","part")}));
  axis::Request request;
  request.asset_id = asset;
  request.axis = "neg_x";
  request.all = true;
  request.expected_rev = 1;
  auto enqueue = [&] {
    return take(owner->enqueue(take(axis::prepare(owner->catalog(),request)))).job_id;
  };
  std::stop_source stop;
  JobServiceOptions options;
  options.file_test_hooks.emplace().point = [&](auto point) -> am::Result<void> {
    if (point == am::commit::FaultPoint::after_prepared) stop.request_stop();
    return {};
  };
  open(options);
  const auto cancelled = run(enqueue(),stop.get_token());
  EXPECT_TRUE(stop.stop_requested());
  EXPECT_NE(cancelled.state,am::contracts::JobState::succeeded);
  EXPECT_EQ(snapshot().revision(),1u);
  verify();
  options.file_test_hooks.emplace().point = [](auto point) -> am::Result<void> {
    if (point == am::commit::FaultPoint::after_replace)
      return am::Error::make(am::Errc::io_error,"Injected journal failure").id("am.commit.journal_error");
    return {};
  };
  open(options);
  const auto job = enqueue();
  auto result = finish(job);
  EXPECT_EQ(result.at("exit_code"),3);
  open();
  const auto params = Json::parse(take(owner->store().get(job))->params_json);
  EXPECT_EQ(snapshot().revision(),2u);
  execute(action("add",{source("later.txt","text")}));
  result["exit_code"] = 0;
  result["warnings"] = Json::array();
  {
    Json cp{{"checkpoint",{{"version",1},{"op_id",params.at("op_id")},{"result",result}}}};
    auto db = am::db::Connection::borrow(owner->catalog().library().database(am::library::DatabaseKind::state));
    auto update = take(db.prepare("UPDATE jobs SET state='running',result_json=? WHERE job_id=?"));
    take(update.bind(1,cp.dump()));
    take(update.bind(2,job));
    take(update.step());
  }
  open();
  EXPECT_EQ(finish(job),result);
  EXPECT_EQ(snapshot().revision(),3u);
  verify();
}

TEST_F(AssetFiles, ModelAxisLegacyAllCannotExpandToPly) {
  RecordProperty("req","ADR-0061|K-66");
  namespace axis = am::model_axis;
  execute(action("create",{source("one.stl","part"), source("two.PLY","ply")}));
  axis::Request request;
  request.asset_id = asset;
  request.expected_rev = 1;
  request.axis = "y";
  request.all = true;
  auto spec = take(axis::prepare(owner->catalog(),request));
  auto params = Json::parse(spec.params_json);
  ASSERT_EQ(params.at("targets").size(),2u);
  // Reproduce a v1 beta job: the PLY already existed but was not selected.
  const auto models = take(axis::list(owner->catalog(),asset)).at("models");
  const int ply = models[0].at("path").get<std::string>().ends_with(".stl") ? 1 : 0;
  for (auto field : {"targets","rows"}) params.at(field).erase(static_cast<std::size_t>(ply));
  spec.params_json = params.dump();
  const auto before = snapshot().base().manifest_sha256;
  const auto job = run(take(owner->enqueue(spec)).job_id);
  ASSERT_EQ(job.state,am::contracts::JobState::failed);
  EXPECT_EQ(Json::parse(job.result_json.value()).at("error").at("message_id"),"am.repo.revision_conflict");
  EXPECT_EQ(snapshot().base().manifest_sha256,before);
  EXPECT_EQ(take(axis::list(owner->catalog(),asset)).at("models"),models);
  verify();
}

TEST_F(AssetFiles, ModelAxisLegacyAllCannotExpandToObj) {
  RecordProperty("req","ADR-0061|K-66");
  namespace axis = am::model_axis;
  execute(action("create",{source("one.stl","part"),source("two.PLY","ply"),source("three.obj","v 0 0 0")}));
  axis::Request request;
  request.asset_id = asset;
  request.expected_rev = 1;
  request.axis = "y";
  request.all = true;
  auto spec = take(axis::prepare(owner->catalog(),request));
  auto params = Json::parse(spec.params_json);
  auto models = take(axis::list(owner->catalog(),asset)).at("models");
  ASSERT_EQ(models.size(),3u);
  // Simulate a queued command from the STL + PLY version.
  for (std::size_t i=0; i<models.size(); ++i)
    if (models[i].at("path").get<std::string>().ends_with(".obj"))
      for (auto field : {"targets","rows"}) params.at(field).erase(i);
  ASSERT_EQ(params.at("targets").size(),2u);
  spec.params_json = params.dump();
  const auto before = snapshot().base().manifest_sha256;
  const auto job = run(take(owner->enqueue(spec)).job_id);
  ASSERT_EQ(job.state,am::contracts::JobState::failed);
  EXPECT_EQ(Json::parse(job.result_json.value()).at("error").at("message_id"),"am.repo.revision_conflict");
  EXPECT_EQ(snapshot().base().manifest_sha256,before);
  EXPECT_EQ(take(axis::list(owner->catalog(),asset)).at("models"),models);
  verify();
}

TEST_F(AssetFiles, ModelAxisThreeMfTypeAndPath) {
  RecordProperty("req","ADR-0061|ADR-0068");
  namespace axis = am::model_axis;
  axis::Json file{{"storage_path","content/plate.gcode.3MF"}};
  EXPECT_TRUE(axis::model(file));
  file["type"] = {{"id","fbx"}};
  EXPECT_FALSE(axis::model(file));
  file.erase("type");
  file["storage_path"] = "generated/plate.3mf";
  EXPECT_FALSE(axis::model(file));
  for (auto id : {"project.3mf","mesh.3mf","3mf"}) {
    file["type"] = {{"id",id}};
    EXPECT_TRUE(axis::model(file));
  }
}

TEST_F(AssetFiles, ModelAxisLegacyAllCannotExpandToThreeMf) {
  RecordProperty("req","ADR-0061|K-66");
  namespace axis = am::model_axis;
  execute(action("create",{source("one.stl","part"),source("two.PLY","ply"),source("three.obj","v 0 0 0"),
                           source("four.3MF","project")}));
  axis::Request request;
  request.asset_id = asset;
  request.expected_rev = 1;
  request.axis = "y";
  request.all = true;
  auto spec = take(axis::prepare(owner->catalog(),request));
  auto params = Json::parse(spec.params_json);
  auto models = take(axis::list(owner->catalog(),asset)).at("models");
  ASSERT_EQ(models.size(),4u);
  // Simulate a queued command from the STL + PLY + OBJ version.
  for (std::size_t i=0; i<models.size(); ++i)
    if (models[i].at("path").get<std::string>().ends_with(".3MF"))
      for (auto field : {"targets","rows"}) params.at(field).erase(i);
  ASSERT_EQ(params.at("targets").size(),3u);
  spec.params_json = params.dump();
  const auto before = snapshot().base().manifest_sha256;
  const auto job = run(take(owner->enqueue(spec)).job_id);
  ASSERT_EQ(job.state,am::contracts::JobState::failed);
  EXPECT_EQ(Json::parse(job.result_json.value()).at("error").at("message_id"),"am.repo.revision_conflict");
  EXPECT_EQ(snapshot().base().manifest_sha256,before);
  EXPECT_EQ(take(axis::list(owner->catalog(),asset)).at("models"),models);
  verify();
}

TEST_F(AssetFiles, ModelAxisRebaseAndFrozenTargets) {
  RecordProperty("req","K-15|K-66");
  namespace axis = am::model_axis;
  execute(action("create",{source("part.stl","part")}));
  const auto id = list()[0].at("file_id").get<std::string>();
  axis::Request request;
  request.asset_id = asset;
  request.axis = "x";
  request.all = true;
  request.expected_rev = 1;
  auto prepare = [&] { return axis::prepare(owner->catalog(),request); };
  auto enqueue = [&] { return take(owner->enqueue(take(prepare()))).job_id; };
  auto job = enqueue();
  execute(action("add",{source("readme.txt","text")}));
  EXPECT_EQ(finish(job).at("revision"),3);
  EXPECT_FALSE(prepare());
  request.expected_rev = 3;
  request.axis = "neg_z";
  request.yes = true;
  job = enqueue();
  execute(action("add",{source("second.stl","more")}));
  EXPECT_EQ(run(job).state,am::contracts::JobState::failed);
  EXPECT_FALSE(prepare());
  request.all = false;
  request.file_ids = {id};
  job = enqueue();
  execute(action("replace",{source("new.stl","other")},id));
  EXPECT_EQ(run(job).state,am::contracts::JobState::failed);
  EXPECT_FALSE(prepare());
  EXPECT_EQ(take(axis::list(owner->catalog(),asset)).at("models")[0].at("saved_axis"),"x");
  request.expected_rev = 5;
  EXPECT_EQ(finish(enqueue()).at("revision"),6);
  EXPECT_FALSE(prepare());
  execute(action("remove",{},id));
  EXPECT_FALSE(prepare());
  verify();
}

TEST_F(AssetFiles, ModelAxisForeignFieldRemainsIntact) {
  RecordProperty("req","K-15|K-66");
  namespace axis = am::model_axis;
  execute(action("create",{source("part.stl","part")}));
  auto def = axis::definition();
  def["options"].erase(0);
  am::repository::ChangeRequest r;
  r.ref = ref();
  r.expected_rev = 1;
  r.ops.emplace_back(am::repository::SetFieldDefinition{def});
  take(owner->catalog().change(r));
  const auto before = snapshot().base().manifest_sha256;
  const auto result = take(axis::list(owner->catalog(),asset));
  EXPECT_EQ(result.at("warnings")[0],axis::conflict);
  EXPECT_EQ(result.at("models")[0].at("effective_axis"),"z");
  axis::Request request;
  request.asset_id = asset;
  request.axis = "x";
  request.expected_rev = 2;
  request.all = true;
  auto spec = axis::prepare(owner->catalog(),request);
  ASSERT_FALSE(spec);
  EXPECT_EQ(spec.error().message_id,axis::conflict);
  EXPECT_EQ(snapshot().base().manifest_sha256,before);
  verify();
}

TEST_F(AssetFiles, ModelAxisIndexAndPendingDetails) {
  RecordProperty("req","K-15|K-66");
  namespace axis = am::model_axis;
  execute(action("create",{source("part.stl","body"),source("other.stl","baseplate"),source("readme.txt","text")}));
  const auto before = snapshot();
  auto query = take(am::catalog::query::Service::open(owner->catalog().library()));
  const auto original = take(query.model_sources(asset));
  ASSERT_EQ(original.files.size(),2u);
  EXPECT_EQ(original.files.front().size_bytes,"9");
  EXPECT_FALSE(original.files.front().axis.saved);
  auto def = axis::definition();
  def["name"] = "Custom label";
  def["options"][0]["label"] = "Vertical";
  def["options"].push_back({{"id","future"},{"label","Future"}});
  ASSERT_TRUE(axis::compatible(def));
  for (const auto* key : {"default","dependencies","constraints"}) {
    auto foreign = def;
    foreign[key] = "z";
    EXPECT_FALSE(axis::compatible(foreign));
  }
  auto other = def;
  other["options"].erase(0);
  EXPECT_FALSE(axis::compatible(other));
  am::repository::ChangeRequest r;
  r.ref = ref();
  r.expected_rev = 1;
  r.ops.emplace_back(am::repository::SetFieldDefinition{def});
  for (const auto& f : original.files)
    r.ops.emplace_back(am::repository::SetCustomValue{axis::field_id,
        Json{{"field_id",axis::field_id},{"value",f.id == original.files.front().id ? "neg_y" : "future"}},f.id});
  EXPECT_EQ(take(owner->catalog().change(r)).change.revision,2u);
  const auto updated = take(query.model_sources(asset));
  ASSERT_EQ(updated.files.size(),2u);
  EXPECT_EQ(updated.manifest_sha256,snapshot().base().manifest_sha256);
  EXPECT_EQ(updated.files.front().axis.effective,"neg_y");
  EXPECT_EQ(updated.files.back().axis.effective,"z");
  EXPECT_EQ(updated.files.back().axis.warning,axis::unknown);
  EXPECT_FALSE(take(query.manager_values()).fields.contains(axis::field_id));
  am::metadata::Batch draft{asset,1,before.base().manifest_sha256,
      {{"meta","set",asset,{{"field","title"},{"value","Later"}},{},{}}}};
  am::metadata::Service service(owner->catalog());
  std::vector<am::metadata::Outcome> outcomes;
  EXPECT_EQ(take(service.apply(draft,outcomes)).at("revision"),3);
  verify();
}

TEST_F(AssetFiles, CustomValuesHaveIndependentFileOwners) {
  RecordProperty("req","K-15|K-66");
  execute(action("create",{source("one.stl","first"),source("two.stl","second")}));
  const auto files = manifest().at("files");
  const auto first = files[0].at("id").get<std::string>();
  const auto second = files[1].at("id").get<std::string>();
  const auto id = "user:" + am::Uuid::v4().to_string();
  am::repository::ChangeRequest r;
  r.ref = ref();
  r.expected_rev = 1;
  r.ops.emplace_back(am::repository::SetFieldDefinition{
      {{"id",id},{"name","Part"},{"type","string"},{"schema_revision",1},{"scopes",{"file"}}}});
  auto set = [&](const std::string& file, const std::string& name) {
    return am::repository::SetCustomValue{id,am::repository::Json{{"field_id",id},{"value",name}},file};
  };
  r.ops.emplace_back(set(first,"Left"));
  r.ops.emplace_back(set(second,"Right"));
  auto change = [&] { return owner->catalog().change(r); };
  EXPECT_EQ(take(change()).change.revision,2u);
  const auto doc = manifest();
  const auto& history = doc.at("history").at("entries").back();
  EXPECT_EQ(history.at("operation"),"session_committed");
  ASSERT_EQ(history.at("changes").size(),3u);
  EXPECT_EQ(history.at("changes")[2].at("target"),"file:" + second);
  EXPECT_EQ(history.at("changes")[1].at("field"),id);
  EXPECT_FALSE(doc.at("asset").at("metadata").contains("custom_values"));
  r.expected_rev = 2;
  r.ops = {am::repository::SetCustomValue{id,{},first}};
  EXPECT_EQ(take(change()).change.revision,3u);
  auto stale = change();
  ASSERT_FALSE(stale);
  EXPECT_EQ(stale.error().message_id,"am.repo.revision_conflict");
  r.ops = {set(second,"Other")};
  EXPECT_EQ(take(change()).change.revision,4u);
  r.expected_rev = 4;
  EXPECT_TRUE(take(change()).change.no_op);
  r.ops = {set(first,"Reset"),set(am::Uuid::v4().to_string(),"Missing")};
  EXPECT_FALSE(change());
  EXPECT_TRUE(manifest().at("files")[0].at("metadata").at("custom_values").empty());
  verify();
}

TEST_F(AssetFiles, EmptyThenTwoHundredIncludingUnicodeAndLongNames) {
  auto create = action("create");
  create.tags = {"wood","red"};
  create.categories = {{"A","B/C"}};
  auto created = execute(create);
  EXPECT_EQ(created.at("revision"),1);
  EXPECT_TRUE(list().empty());
  EXPECT_FALSE(manifest().contains("inputs"));
  EXPECT_EQ(manifest().at("asset").at("metadata").at("title"),"Test");
  verify();
  auto add = action("add");
  add.paths.push_back(source("模型.obj","mesh"));
  add.paths.push_back(source(std::string(180,'a')+".txt","long"));
#ifndef _WIN32
  add.paths.push_back(source("NUL.txt","device name"));
#endif
  for (auto i = add.paths.size(); i < 200; ++i)
    add.paths.push_back(source(std::to_string(i)+".bin",std::to_string(i)));
  auto result = execute(add);
  EXPECT_EQ(result.at("revision"),2);
  ASSERT_EQ(list().size(),200u);
  const auto doc = manifest();
  const auto& input = doc.at("inputs").at(0);
  EXPECT_EQ(input.at("objects").size(),200u);
  EXPECT_EQ(input.at("entries").at(1).at("result"),"included_renamed");
#ifndef _WIN32
  EXPECT_EQ(input.at("entries").at(2).at("result"),"included_renamed");
#endif
  EXPECT_EQ(input.at("objects").at(0).at("name"),"模型.obj");
  EXPECT_EQ(input.at("entries").at(0).at("modified_at_raw").get<std::string>().back(),'Z');
  EXPECT_EQ(doc.dump().find("private-sources"),std::string::npos);
  EXPECT_EQ(result.dump().find("private-sources"),std::string::npos);
  for (const auto& file : doc.at("files")) {
    const auto path = file.at("storage_path").get<std::string>();
    EXPECT_EQ(std::count(path.begin(),path.end(),'/'),2);
    EXPECT_LE(path.size(),200u);
    EXPECT_EQ(file.at("origin_kind"),"user_added");
  }
  verify();
}

TEST_F(AssetFiles, PreviewAndCommitCheckNamesBeforeContentAndOnlyIncludeAcceptedInputs) {
  auto input = action("create",{source("one/É.txt",""),source("two/é.TXT",""),source("three/é.txt","")});
  const auto duplicate = files::preview(owner->catalog(),input);
  ASSERT_FALSE(duplicate);
  EXPECT_EQ(Json::parse(duplicate.error().ctx.detail).size(),3u);
  input.keep_duplicates = true;
  EXPECT_FALSE(files::prepare(owner->catalog(),input));
  input = action("create",{source("a.zip",""),source("b.txt",""),source("c.zip","archive")});
  const auto preview = take(files::preview(owner->catalog(),input));
  EXPECT_EQ(preview.at("files").at(1).at("status"),"skipped_duplicate");
  const auto created = execute(input);
  const auto doc = manifest();
  auto& rows = created.at("files");
  EXPECT_EQ(rows.at(1).at("file_id"),rows.at(0).at("file_id"));
  EXPECT_EQ(doc.at("inputs").at(0).at("objects").size(),2u);
  EXPECT_EQ(doc.at("inputs").at(0).at("objects").at(1).at("kind"),"file");
  EXPECT_EQ(doc.at("inputs").at(0).at("objects").at(1).at("sha256"),rows.at(2).at("sha256"));
  auto add = action("add",input.paths);
  const auto before = hash(asset_path(root,asset));
  EXPECT_EQ(execute(add).at("outcome"),"no_op");
  EXPECT_EQ(hash(asset_path(root,asset)),before);
  add.keep_duplicates = true;
  EXPECT_EQ(execute(add).at("revision"),2);
  EXPECT_EQ(list().size(),5u);
  EXPECT_EQ(manifest().at("inputs").size(),2u);
  verify();
}

TEST_F(AssetFiles, FileVersionsAreFrozenButMetadataAndUnrelatedFileChangesCommute) {
  execute(action("create",{source("a.png","A"),source("b.png","B")}));
  const auto a = list().at(0).at("file_id").get<std::string>();
  const auto b = list().at(1).at("file_id").get<std::string>();
  auto add = action("add",{source("c.txt","C")});
  add.cover.file_id = b;
  auto queued = queue(add);
  add.cover.file_id = a;
  EXPECT_EQ(execute(add).at("revision"),2);
  auto other = action("add",{source("d.txt","D")});
  other.cover.file_id = b;
  const auto preserved = execute(other);
  EXPECT_EQ(preserved.at("warnings").at(0),"am.files.cover_preserved");
  EXPECT_TRUE(list().at(0).at("cover"));
  EXPECT_EQ(finish(queued).at("outcome"),"no_op");
  auto replacement = action("replace",{source("new.PNG","GIF89a-image")},a);
  const auto rep = queue(replacement);
  const auto stale = queue(action("remove",{},a));
  const auto stale_cover = queue(add);
  auto base = snapshot();
  am::metadata::Service service(owner->catalog());
  am::metadata::Request title{"meta","set",asset,{{"field","title"},{"value","Updated"}},{},{}};
  take(service.execute(title));
  auto before = manifest();
  auto draft_source = snapshot();
  EXPECT_EQ(finish(rep).at("revision"),5);
  EXPECT_EQ(list().at(0).at("file_id"),a);
  EXPECT_EQ(list().at(0).at("type"),"gif");
  EXPECT_TRUE(list().at(0).at("cover"));
  EXPECT_EQ(manifest().at("inputs"),before.at("inputs"));
  EXPECT_EQ(run(stale).state,am::contracts::JobState::failed);
  EXPECT_EQ(run(stale_cover).state,am::contracts::JobState::failed);
  std::vector<am::metadata::Outcome> outcomes;
  title.args["value"] = "Draft";
  am::metadata::Batch draft{asset,draft_source.revision(),draft_source.base().manifest_sha256,{title}};
  EXPECT_EQ(take(service.apply(draft,outcomes)).at("revision"),6);
  draft.revision = base.revision();
  draft.manifest_sha256 = base.base().manifest_sha256;
  EXPECT_FALSE(service.apply(draft,outcomes));
  auto remove = action("remove",{},a);
  const auto first = queue(remove), second = queue(remove);
  auto current = snapshot();
  EXPECT_EQ(finish(first).at("revision"),7);
  EXPECT_EQ(run(second).state,am::contracts::JobState::failed);
  draft.revision = current.revision();
  draft.manifest_sha256 = current.base().manifest_sha256;
  draft.actions = {{"cover","set",asset,{{"value",a}},{},{}}};
  auto missing = service.apply(draft,outcomes);
  ASSERT_FALSE(missing);
  EXPECT_EQ(missing.error().message_id,"am.metadata.cover_missing");
  draft.actions = {{"meta","set",asset,{{"field","license"},{"value",{{"file_ref",a}}}},{},{}}};
  auto lost = service.apply(draft,outcomes);
  ASSERT_FALSE(lost);
  EXPECT_EQ(lost.error().message_id,"am.files.draft_reference");
  EXPECT_EQ(lost.error().ctx.detail,"license");
  EXPECT_EQ(snapshot().revision(),7u);
  verify();
}

TEST_F(AssetFiles, RejectsChangedSourceReadOnlyTrashAndUnsupportedParams) {
  auto src = source("model.stl","old");
  execute(action("create"));
  auto add = action("add",{src});
  const auto a = queue(add);
  write(src,"different length");
  EXPECT_EQ(run(a).state,am::contracts::JobState::failed);
  auto b = queue(add);
  fs::remove(src);
  const auto failed = run(b);
  EXPECT_EQ(failed.state,am::contracts::JobState::failed);
  EXPECT_EQ(failed.result_json.value_or("").find("private-sources"),std::string::npos);
  EXPECT_FALSE(files::prepare(owner->catalog(),action("add",{work})));
#ifndef _WIN32
  fs::create_symlink(work/"library",work/"link");
  EXPECT_FALSE(files::prepare(owner->catalog(),action("add",{work/"link"})));
#endif
  auto spec = take(files::prepare(owner->catalog(),action("create")));
  auto p = Json::parse(spec.params_json);
  p["version"] = 2;
  spec.params_json = p.dump();
  EXPECT_EQ(run(take(owner->enqueue(spec)).job_id).state,am::contracts::JobState::failed);
  take(owner->catalog().trash(ref()));
  auto refused = files::prepare(owner->catalog(),add);
  ASSERT_FALSE(refused);
  EXPECT_EQ(refused.error().message_id,"am.metadata.in_trash");
  EXPECT_TRUE(list().empty());
  owner.reset();
  am::library::OpenOptions read;
  read.mode = am::library::Mode::read_only;
  auto reader = take(am::catalog::Catalog::open(root,read));
  EXPECT_EQ(files::prepare(reader,add).error().code,am::Errc::read_only);
  EXPECT_TRUE(take(files::list(reader,asset)).at("files").empty());
}
TEST_F(AssetFiles, NoOpCheckpointSurvivesRestartWithoutSourceAndDoesNotPinCover) {
  auto source_file = source("image.jpg","same");
  execute(action("create",{source_file}));
  const auto file = list().at(0).at("file_id").get<std::string>();
  auto replace = action("replace",{source("different.jpeg","new")},file);
  const auto rejected = files::preview(owner->catalog(),replace);
  ASSERT_FALSE(rejected);
  EXPECT_NE(rejected.error().ctx.detail.find(".jpg"),std::string::npos);
  EXPECT_NE(rejected.error().ctx.detail.find(".jpeg"),std::string::npos);
  auto add = action("add",{source_file});
  add.cover.file_id = file;
  auto job = queue(add);
  const auto original = finish(job);
  EXPECT_EQ(original.at("outcome"),"no_op");
  EXPECT_FALSE(original.contains("op_id"));
  EXPECT_FALSE(manifest().contains("previews"));
  auto params = Json::parse(take(owner->store().get(job))->params_json);
  Json checkpoint{{"checkpoint",{{"version",1},{"op_id",params.at("op_id")},{"result",original},{"no_op",true}}}};
  {
    auto db = am::db::Connection::borrow(owner->catalog().library().database(am::library::DatabaseKind::state));
    auto update = take(db.prepare("UPDATE jobs SET state='running',result_json=? WHERE job_id=?"));
    take(update.bind(1,checkpoint.dump()));
    take(update.bind(2,job));
    take(update.step());
  }
  fs::remove(source_file);
  open();
  EXPECT_EQ(finish(job),original);
  EXPECT_EQ(snapshot().revision(),1u);
  verify();
}

TEST_F(AssetFiles, CleanRollbackAndLateJournalFailureHaveDistinctResults) {
  execute(action("create"));
  const auto f = source("big.bin",std::string(262144,'x'));
  JobServiceOptions options;
  options.auto_retries = 0;
  options.file_test_hooks.emplace().free_space = [](const auto&) -> am::Result<std::uint64_t> { return 0u; };
  open(options);
  const auto waiting = run(queue(action("add",{f})));
  EXPECT_EQ(waiting.state,am::contracts::JobState::resource_error);
  EXPECT_EQ(snapshot().revision(),1u);
  verify();
  options.file_test_hooks.emplace().point = [&](auto point) -> am::Result<void> {
    if (point == am::commit::FaultPoint::after_lock) write(f,"changed during preflight");
    return {};
  };
  open(options);
  EXPECT_EQ(run(queue(action("add",{f}))).state,am::contracts::JobState::failed);
  EXPECT_EQ(snapshot().revision(),1u);
  verify();
  options.file_test_hooks.emplace().point = [](auto point) -> am::Result<void> {
    if (point == am::commit::FaultPoint::after_replace)
      return am::Error::make(am::Errc::io_error,"Injected journal failure").id("am.commit.journal_error");
    return {};
  };
  open(options);
  auto partial = execute(action("add",{f}));
  EXPECT_EQ(partial.at("exit_code"),3);
  EXPECT_EQ(partial.at("revision"),2);
  open();
  EXPECT_EQ(snapshot().revision(),2u);
  verify();
}

TEST_F(AssetFiles, DraftFieldAndVersionedReplacementValidateAgainstFreshSnapshot) {
  execute(action("create",{source("model.stl","mesh")}));
  auto field = "user:"+am::Uuid::v4().to_string();
  am::repository::ChangeRequest def;
  def.ref = ref();
  def.expected_rev = 1;
  def.ops.emplace_back(am::repository::SetFieldDefinition{Json{{"id",field},{"schema_revision",1},
      {"name","Mesh"},{"type","file_ref"},{"scopes",Json::array({"asset"})}}});
  take(owner->catalog().change(def));
  const auto file = list().at(0).at("file_id").get<std::string>();
  auto before = snapshot();
  auto replace = action("replace",{source("image.stl","GIF89a-pixels")},file);
  auto wrong = files::preview(owner->catalog(),replace);
  ASSERT_FALSE(wrong);
  EXPECT_EQ(wrong.error().message_id,"am.files.incompatible");
  replace.target.sha256 = std::string(64,'0');
  EXPECT_EQ(files::prepare(owner->catalog(),replace).error().message_id,"am.files.version_changed");
  execute(action("remove",{},file));
  am::metadata::Batch draft{asset,2,before.base().manifest_sha256,
      {{"field","set",asset,{{"field",field},{"value",file}},{},{}}}};
  am::metadata::Service service(owner->catalog());
  std::vector<am::metadata::Outcome> outcomes;
  const auto result = service.apply(draft,outcomes);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id,"am.files.draft_reference");
  EXPECT_EQ(result.error().ctx.detail,field);
  EXPECT_EQ(draft.actions.front().args.at("value"),file);
  EXPECT_EQ(snapshot().revision(),3u);
  verify();
}

TEST(OpenCopyService, FirstAttemptPinsBothDigestsAndLegacyJobsStillRun) {
  RecordProperty("req","ADR-0064");
  auto work = test_scratch::directory(AM_COPY_ROOT) / am::Uuid::v4().to_string();
  auto root = work / "library", source = work / "part.stl";
  write(source,"base");
  take(am::library::Library::init(root));
  JobServiceOptions options;
  options.poll_backup_schedule = false;
  auto owner = take(JobService::open(root,options,writable()));
  auto& catalog = owner.catalog();
  auto ref = take(catalog.create(request(source))).change.ref;
  auto snap = take(catalog.library().assets().snapshot(ref));
  const auto& f = snap.manifest().known().at("files").front();
  auto run = [&](const auto& spec) {
    auto id = take(owner.enqueue(spec)).job_id;
    take(owner.run({},am::jobs::RunMode::keep_session,id));
    return take(owner.store().get(id)).value();
  };
  files::Request input;
  input.asset_id = ref.asset_id;
  input.yes = true;
  input.paths = {source};
  for (std::string action : {"replace","add"}) {
    write(source,"first");
    fs::last_write_time(source,std::chrono::time_point_cast<std::chrono::seconds>(fs::last_write_time(source)));
    input.action = action;
    if (action == "replace") input.target = {f.at("id").get<std::string>(),f.at("sha256").get<std::string>()};
    else input.target = {};
    input.source_sha256.reset();
    auto preview = take(files::preview(catalog,input));
    input.source_sha256 = preview.at("files").front().at("sha256").get<std::string>();
    auto pinned = take(files::prepare(catalog,input));
    const auto time = fs::last_write_time(source);
    const auto before = take(am::paths::open_source(source))->identity();
    write(source,"later");
    fs::last_write_time(source,time);
    ASSERT_EQ(take(am::paths::open_source(source))->identity(),before);
    EXPECT_FALSE(files::preview(catalog,input));
    auto job = run(pinned);
    EXPECT_EQ(job.state,am::contracts::JobState::failed);
    EXPECT_EQ(take(catalog.library().assets().snapshot(ref)).revision(),1u);
    EXPECT_EQ(bytes(source),"later");
  }
  input.source_sha256.reset();
  auto legacy = take(files::prepare(catalog,input));
  EXPECT_FALSE(Json::parse(legacy.params_json).at("sources").front().contains("sha256"));
  EXPECT_EQ(run(legacy).state,am::contracts::JobState::succeeded);
  EXPECT_EQ(take(catalog.library().assets().snapshot(ref)).revision(),2u);
}
}  // namespace
