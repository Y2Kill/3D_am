#include "am/services/asset_files/service.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <map>
#include <set>

#include "am/foundation/paths.hpp"
#include "am/foundation/unicode.hpp"
#include "am/foundation/uuid.hpp"
#include "am/storage/db/sqlite.hpp"

namespace am::asset_files {
namespace {
using Catalog = catalog::Catalog;
using U64 = std::uint64_t;
using Path = std::filesystem::path;

template<class T> T take(Result<T> r) {
  if (!r) throw r.error();
  return std::move(r).value();
}
void take(Result<void> r) { if (!r) throw r.error(); }
Error problem(std::string id, std::string detail = {}, Errc code = Errc::invalid_argument) {
  return Error::make(code,"Asset file operation failed",std::move(detail)).id(std::move(id)).in("services.asset_files");
}
template<class T, class F> Result<T> guarded(F&& fn) {
  try { return fn(); }
  catch (const Error& e) { return e; }
  catch (const std::bad_alloc&) { return problem("am.repo.out_of_memory",{},Errc::resource_exhausted); }
  catch (...) { return problem("am.files.invalid"); }
}
std::string uuid() { return Uuid::v4().to_string(); }
Path path_from_utf8(const std::string& s) { return Path(std::u8string(s.begin(),s.end())); }
std::string utf8(const Path& path) {
  const auto bytes = path.u8string();
  return {bytes.begin(),bytes.end()};
}
std::string str(const Json& obj, std::string_view key) {
  return obj.at(key).get<std::string>();
}
std::string utc(std::time_t time) {
  std::tm tm{};
#ifdef _WIN32
  if (gmtime_s(&tm,&time)) return {};
#else
  if (!gmtime_r(&time,&tm)) return {};
#endif
  char text[32]{};
  std::strftime(text,sizeof text,"%Y-%m-%dT%H:%M:%SZ",&tm);
  return text;
}
void valid(bool ok, std::string detail = {}) {
  if (!ok) throw problem("am.files.invalid",std::move(detail));
}
void valid_id(const std::string& value) {
  const auto parsed = Uuid::parse_canonical(value);
  valid(parsed && parsed->version() == 4,"UUID");
}
void writable(Catalog& catalog) {
  if (catalog.library().mode() != library::Mode::read_write)
    throw problem("am.library.storage_read_only",{},Errc::read_only);
}
void editable(const repository::AssetSnapshot& snap) {
  if (snap.in_trash()) throw problem("am.metadata.in_trash",{},Errc::conflict);
  if (!snap.writable()) throw problem("am.repo.write_unsupported_version",{},Errc::unsupported);
}
std::string cover_id(const Json& doc) {
  if (doc.contains("previews")) {
    const auto& previews = doc.at("previews");
    for (const auto& item : previews.at("items"))
      if (item.at("id") == previews.value("primary_id","")) return str(item,"file_id");
  }
  return {};
}
Json version(const Json& doc, const repository::FileVersion& target, bool replace) {
  valid_id(target.file_id);
  for (const auto& file : doc.at("files")) {
    if (file.at("id") != target.file_id) continue;
    if (!target.sha256.empty() && file.at("sha256") != target.sha256) break;
    if (replace && file.at("origin_kind") == "generated") throw problem("am.files.generated",target.file_id);
    return Json{{"file_id",target.file_id},{"sha256",file.at("sha256")}};
  }
  throw problem("am.files.version_changed",target.file_id,Errc::conflict);
}
Json sources(const Request& request) {
  Json result = Json::array(), conflicts = Json::array();
  std::map<std::string,std::vector<std::size_t>> positions;
  for (const auto& path : request.paths) {
    auto name = utf8(path.filename());
    valid(!name.empty() && unicode::is_valid_utf8(name),"File name");
    positions[unicode::path_collision_key(name)].push_back(result.size());
    result.push_back({{"name",name}});
  }
  for (const auto& [key,indices] : positions) {
    (void)key;
    if (indices.size() > 1) for (auto i : indices)
      conflicts.push_back({{"name",result[i].at("name")},{"position",i+1}});
  }
  if (!conflicts.empty()) throw problem("am.files.duplicate_names",conflicts.dump());
  for (std::size_t i = 0; i < result.size(); ++i) {
    const auto path = std::filesystem::absolute(request.paths[i]);
    auto f = paths::open_source(path,false);
    if (!f) throw problem("am.files.source",std::to_string(i+1),Errc::io_error);
    const auto identity = (*f)->identity();
    auto& row = result[i];
    row["path"] = utf8(path);
    if (request.source_sha256) row["sha256"] = *request.source_sha256;
    row["volume"] = std::to_string(identity.volume);
    row["file"] = std::to_string(identity.file);
    row["size_bytes"] = std::to_string(identity.size);
    row["mtime_ns"] = std::to_string(identity.mtime_ns);
    if (request.action != "replace") {
      row["object_id"] = uuid();
      row["entry_id"] = uuid();
      row["file_id"] = uuid();
    }
  }
  return result;
}
Json freeze(Catalog& catalog, const Request& r) {
  writable(catalog);
  const bool create = r.action == "create", add = r.action == "add", replace = r.action == "replace";
  valid(create || add || replace || r.action == "remove","action");
  valid(create || (add && !r.paths.empty()) || (replace && r.paths.size() == 1) ||
        (r.action == "remove" && r.paths.empty()),"files");
  valid(add || r.cover.file_id.empty(),"cover");
  if (r.source_sha256)
    valid((add || replace) && r.yes && r.paths.size() == 1 && r.source_sha256->size() == 64 &&
          r.source_sha256->find_first_not_of("0123456789abcdef") == std::string::npos,"source SHA-256");
  valid(create || add || r.yes,"--yes");
  Json p{{"version",1},{"action",r.action},{"op_id",uuid()},
         {"library_id",catalog.library().config().library_id},{"asset_id",create ? uuid() : r.asset_id}};
  if (create) {
    const auto first = r.title.find_first_not_of(" \t\n\r\f\v"), last = r.title.find_last_not_of(" \t\n\r\f\v");
    valid(first != std::string::npos,"title");
    p["title"] = r.title.substr(first,last-first+1);
    std::set<std::string> tags;
    for (const auto& item : r.tags) valid(!item.empty() && tags.insert(item).second,"tag");
    std::set<std::vector<std::string>> categories;
    for (const auto& path : r.categories)
      valid(!path.empty() && std::none_of(path.begin(),path.end(),[](const auto& s){return s.empty();}) &&
            categories.insert(path).second,"category");
    p["tags"] = r.tags;
    p["categories"] = r.categories;
  } else {
    valid_id(r.asset_id);
    const auto snap = take(catalog.library().assets().snapshot({str(p,"library_id"),r.asset_id},true));
    editable(snap);
    p["expected_rev"] = snap.revision();
    p["expected_manifest_sha256"] = snap.base().manifest_sha256;
    const auto& doc = snap.manifest().known();
    if (!add) {
      p["target"] = version(doc,r.target,replace);
      p["yes"] = true;
    }
    if (!r.cover.file_id.empty()) p["cover"] = version(doc,r.cover,false);
  }
  if (create || add) {
    p["keep_duplicates"] = r.keep_duplicates;
    if (!r.paths.empty()) p["input_id"] = uuid();
  }
  p["sources"] = sources(r);
  return p;
}
paths::FileIdentity identity(const Json& row) {
  return {std::stoull(str(row,"volume")),std::stoull(str(row,"file")),
          std::stoull(str(row,"size_bytes")),std::stoll(str(row,"mtime_ns"))};
}
repository::FileVersion target(const Json& v) {
  return {str(v,"file_id"),str(v,"sha256")};
}
std::optional<std::string> expected(const Json& saved, const Json& row, std::size_t i) {
  std::optional<std::string> sha;
  if (row.contains("sha256")) sha = str(row,"sha256");
  if (saved.empty()) return sha;
  auto prior = str(saved.at("result").at("files").at(i),"sha256");
  if (sha && *sha != prior) throw problem("am.files.uncertain",{},Errc::conflict);
  return prior;
}

repository::AddFiles addition(const Json& p, const Json& saved) {
  repository::AddFiles add;
  const auto id = str(p,"input_id");
  auto mapper = take(paths::ZipPathMapper::create("content/"+id));
  add.skip_duplicates = !p.at("keep_duplicates").get<bool>();
  if (p.contains("cover")) add.cover = target(p.at("cover"));
  auto& input = add.input;
  input = {{"id",id},{"imported_at",utc(std::time(nullptr))},{"mode","strict"},{"completeness","complete"},
           {"objects",Json::array()},{"entries",Json::array()}};
  for (const auto& row : p.at("sources")) {
    const auto name = str(row,"name");
    repository::FileInput file;
    const auto mapped = mapper.map(name);
    file.path = mapped.zip_path.substr(mapper.root().size());
    file.source = path_from_utf8(str(row,"path"));
    file.file_id = str(row,"file_id");
    file.identity = identity(row);
    file.expected_sha256 = expected(saved,row,add.files.size());
    file.recognize(name,repository::TypeProbe::signature);
    input["objects"].push_back({{"id",row.at("object_id")},{"kind","file"},{"name",name},
                                {"size_bytes",row.at("size_bytes")}});
    Json entry{{"id",row.at("entry_id")},{"object_id",row.at("object_id")},{"entry_kind","file"},
               {"path",name},{"file_id",*file.file_id},{"result","included"},{"size_bytes",row.at("size_bytes")}};
    const auto time = utc(static_cast<std::time_t>(file.identity->mtime_ns/1000000000));
    if (!time.empty()) entry["modified_at_raw"] = time;
    if (mapped.reason != paths::RenameReason::none) {
      entry["result"] = "included_renamed";
      entry["rename_reason"] = paths::to_string(mapped.reason);
    }
    input["entries"].push_back(std::move(entry));
    add.files.push_back(std::move(file));
  }
  return add;
}
repository::ChangeRequest change(const Json& p, const Json& saved, std::stop_token stop) {
  repository::ChangeRequest r;
  r.ref = {str(p,"library_id"),str(p,"asset_id")};
  r.op_id = str(p,"op_id");
  r.stop = stop;
  r.expected_rev = p.value("expected_rev",U64{});
  if (p.contains("expected_manifest_sha256")) r.expected_manifest_sha256 = str(p,"expected_manifest_sha256");
  if (p.at("action") == "create" || p.at("action") == "add") {
    if (!p.at("sources").empty()) r.ops.emplace_back(addition(p,saved));
  } else {
    valid(p.at("yes") == true,"--yes");
    const auto v = target(p.at("target"));
    if (p.at("action") == "remove") r.ops.emplace_back(repository::RemoveFile{v.file_id,v.sha256});
    else {
      valid(p.at("action") == "replace" && p.at("sources").size() == 1);
      const auto& source = p.at("sources").at(0);
      r.ops.emplace_back(repository::ReplaceFileContent{v.file_id,path_from_utf8(str(source,"path")),
                                                        v.sha256,identity(source),expected(saved,source,0)});
    }
  }
  return r;
}
repository::CreateRequest creation(const Json& p, repository::ChangeRequest r) {
  repository::CreateRequest create;
  create.asset_id = r.ref.asset_id;
  create.op_id = r.op_id;
  create.stop = r.stop;
  create.cpu_slots = r.cpu_slots;
  create.file_write = std::move(r.file_write);
  Json metadata{{"title",p.at("title")}};
  if (!p.at("tags").empty()) metadata["tags"] = p.at("tags");
  for (const auto& path : p.at("categories")) metadata["categories"].push_back({{"path",path}});
  create.metadata = std::move(metadata);
  for (auto& op : r.ops) create.files.push_back(std::move(std::get<repository::AddFiles>(op)));
  return create;
}

bool unresolved(Catalog& catalog, const std::string& op) {
  auto connection = db::Connection::borrow(catalog.library().database(library::DatabaseKind::state));
  auto stmt = take(connection.prepare("SELECT 1 FROM pending_ops WHERE op_id=?"));
  take(stmt.bind(1,op));
  return take(stmt.step()) == db::Step::row;
}
[[noreturn]] void ambiguous() {
  throw problem("am.files.uncertain",{},Errc::conflict);
}
void check_history(const Json& entry, const Json& p, const Json& result) {
  const auto action = str(p,"action");
  if (entry.at("operation") != (action == "create" ? "asset_created" : "files_changed") ||
      entry.at("revision") != result.at("revision") || result.at("asset_id") != p.at("asset_id") ||
      result.at("op_id") != p.at("op_id") || result.at("action") != action) ambiguous();
  std::vector<std::string> ids, recorded;
  for (const auto& file : result.at("files"))
    if (file.at("status") != "skipped_duplicate") ids.push_back(str(file,"file_id"));
  const std::string kind = action == "create" ? "file_add" : "file_"+action;
  for (const auto& edit : entry.at("changes")) {
    if (!str(edit,"kind").starts_with("file_")) continue;
    if (edit.at("kind") != kind) ambiguous();
    recorded.push_back(str(edit,"target"));
  }
  if (ids != recorded) ambiguous();
  if (action == "add" || action == "create") {
    const auto& rows = result.at("files");
    if (rows.size() != p.at("sources").size()) ambiguous();
    for (std::size_t i = 0; i < rows.size(); ++i)
      if (rows[i].at("status") != "skipped_duplicate" && rows[i].at("file_id") != p.at("sources")[i].at("file_id"))
        ambiguous();
  }
  if (p.contains("target") && ids != std::vector<std::string>{str(p.at("target"),"file_id")}) ambiguous();
}

// Resolve the journal/history before opening any source. A later edit or trash
// move must not hide the revision that actually completed this job.
std::optional<Json> recorded(Catalog& catalog, const Json& p, const Json& saved) {
  if (unresolved(catalog,str(p,"op_id"))) ambiguous();
  if (!saved.empty()) {
    const auto& result = saved.at("result");
    if (result.at("asset_id") != p.at("asset_id") || result.at("library_id") != p.at("library_id") ||
        result.at("action") != p.at("action") || result.at("version") != 1) ambiguous();
    if (saved.at("no_op") == true) {
      if (result.at("outcome") != "no_op" || result.contains("op_id")) ambiguous();
      return std::make_optional(result);
    }
    if (result.at("op_id") != p.at("op_id") || result.at("outcome") != "changed") ambiguous();
  }
  const bool create = p.at("action") == "create";
  auto snap = catalog.library().assets().snapshot({str(p,"library_id"),str(p,"asset_id")},true);
  if (!snap) {
    if (create && snap.error().code == Errc::not_found) return {};
    throw snap.error();
  }
  const auto& history = snap->manifest().known().at("history");
  for (const auto& entry : history.at("entries")) {
    if (entry.at("operation_id") != p.at("op_id")) continue;
    if (saved.empty()) ambiguous();
    check_history(entry,p,saved.at("result"));
    return std::make_optional(saved.at("result"));
  }
  if (create) throw problem("am.repo.asset_id_exists",str(p,"asset_id"),Errc::conflict);
  if (!saved.empty() && history.contains("compacted_ranges"))
    for (const auto& range : history.at("compacted_ranges"))
      if (range.at("to_revision") >= saved.at("result").at("revision")) ambiguous();
  editable(*snap);
  return {};
}
class Handler final : public jobs::JobHandler {
  Catalog& catalog_;
  std::string device_;
  std::optional<commit::FaultHooks> hooks_;
 public:
  Handler(Catalog& catalog, std::string device, std::optional<commit::FaultHooks> hooks)
      : catalog_(catalog), device_(std::move(device)), hooks_(std::move(hooks)) {}
  jobs::JobOutcome run(jobs::JobContext& ctx) override {
    const auto& job = ctx.record();
    Json p, saved;
    auto result = outcome(job.type == "asset.create" ? "create" : "add","failed",4,
                          catalog_.library().config().library_id,{},job.job_id);
    auto done = guarded<Json>([&]() -> Json {
      p = Json::parse(job.params_json);
      valid(p.at("version") == 1 && p.at("library_id") == result.at("library_id"));
      valid((p.at("action") == "create") == (job.type == "asset.create"));
      valid_id(str(p,"op_id"));
      valid_id(str(p,"asset_id"));
      result["asset_id"] = p.at("asset_id");
      result["action"] = p.at("action");
      writable(catalog_);
      if (job.result_json) {
        saved = Json::parse(*job.result_json).at("checkpoint");
        if (saved.at("version") != 1 || saved.at("op_id") != p.at("op_id") ||
            saved.at("result").at("job_id") != job.job_id) ambiguous();
      }
      if (auto prior = recorded(catalog_,p,saved)) return *prior;
      const std::array resources{jobs::ResourceRequest{jobs::ResourceKind::write,device_},
                                 jobs::ResourceRequest{jobs::ResourceKind::cpu,{},true}};
      auto lease = take(ctx.acquire(resources));
      auto r = change(p,saved,ctx.stop());
      r.cpu_slots = lease.cpu_slots();
      r.file_write.job_id = job.job_id;
      r.file_write.test_hooks = hooks_;
      U64 bytes = 0;
      r.file_write.progress = [&](std::string_view stage,std::string_view,U64 delta,bool) {
        bytes += delta;
        ctx.report({bytes,{},"bytes",std::string(stage)});
      };
      r.file_write.progress("reading",{},0,false);
      r.file_write.checkpoint = [&](const Json& rows,bool preserved,U64 revision,bool noop) {
        result = outcome(str(p,"action"),noop ? "no_op" : "changed",0,r.ref.library_id,r.ref.asset_id,job.job_id);
        result["revision"] = revision;
        if (!noop) result["op_id"] = p.at("op_id");
        result["files"] = rows;
        if (preserved) result["warnings"].push_back("am.files.cover_preserved");
        saved = {{"version",1},{"op_id",p.at("op_id")},{"no_op",noop},{"result",result}};
        return ctx.checkpoint(Json{{"checkpoint",saved}}.dump());
      };
      auto written = p.at("action") == "create" ? catalog_.create(creation(p,r)) : catalog_.change(r);
      if (!written) {
        if (written.error().code != Errc::cancelled && unresolved(catalog_,*r.op_id)) {
          // A failure after publication does not make it safe to write again.
          auto current = catalog_.library().assets().snapshot(r.ref,true);
          if (current && !saved.empty()) {
            for (const auto& e : current->manifest().known().at("history").at("entries")) {
              if (e.at("operation_id") != *r.op_id) continue;
              check_history(e,p,result);
              result["exit_code"] = 3;
              result["warnings"].push_back(written.error().message_id);
              return result;
            }
          }
          ambiguous();
        }
        throw written.error();
      }
      for (const auto& warning : written->warnings) result["warnings"].push_back(warning.message_id);
      if (!written->warnings.empty() || (!written->change.no_op &&
          written->change.verification.container_verification != repository::ContainerVerification::full))
        result["exit_code"] = 3;
      return result;
    });
    if (done) return jobs::JobOutcome::success(done->dump());
    auto error = done.error();
    if (error.code == Errc::cancelled) return jobs::JobOutcome::interrupted();
    // Native I/O diagnostics may include absolute paths. Keep job errors local and path-free.
    if (error.message_id == "am.paths.node_unavailable" || error.message_id.starts_with("am.zip.") ||
        error.message_id == "am.repo.io_error") error = problem(error.message_id,{},error.code);
    auto failed = jobs::JobOutcome::failure(error);
    if (error.message_id == "am.files.uncertain") failed.kind = jobs::OutcomeKind::cannot_continue_safely;
    failed.result_json = failure(result,error).dump();
    return failed;
  }
};
}  // namespace

Json outcome(std::string_view action, std::string_view state, int code, std::string_view library,
             std::string_view asset, std::string_view job) {
  auto id = [](std::string_view value) { return value.empty() ? Json(nullptr) : Json(value); };
  return {{"format","am-asset-files-result"},{"version",1},{"action",action},{"outcome",state},{"exit_code",code},
          {"library_id",id(library)},{"asset_id",id(asset)},{"job_id",id(job)},{"warnings",Json::array()},{"error",nullptr}};
}
Json failure(Json result, const Error& e) {
  const int code = e.code == Errc::corrupt_data ? 1 : e.message_id == "am.files.invalid" ? 2 :
                   e.code == Errc::cancelled || e.message_id == "am.files.uncertain" ? 3 : 4;
  result["outcome"] = code == 3 ? "attention" : "failed";
  result["exit_code"] = code;
  result.erase("revision");
  result.erase("op_id");
  result.erase("files");
  result["error"] = {{"code",errc_name(e.code)},{"message_id",e.message_id},{"detail",e.ctx.detail}};
  if (e.message_id == "am.files.duplicate_names") result["conflicts"] = Json::parse(e.ctx.detail);
  return result;
}
Result<Json> list(Catalog& catalog, const std::string& asset) {
  return guarded<Json>([&] {
    valid_id(asset);
    const auto& library_id = catalog.library().config().library_id;
    const auto snap = take(catalog.library().assets().snapshot({library_id,asset},true));
    const auto& doc = snap.manifest().known();
    const auto cover = cover_id(doc);
    Json result{{"format","am-asset-files"},{"version",1},{"library_id",library_id},{"asset_id",asset},
                {"revision",snap.revision()},{"files",Json::array()}};
    std::map<std::string,const Json*> files;
    for (const auto& f : doc.at("files")) files.emplace(str(f,"storage_path"),&f);
    for (const auto& entry : snap.archive().entries()) {
      auto match = files.find(entry.raw_name);
      if (match == files.end()) continue;
      const auto& f = *match->second;
      result["files"].push_back({{"file_id",f.at("id")},{"path",entry.raw_name},{"size_bytes",f.at("size_bytes")},
                                 {"sha256",f.at("sha256")},{"type",f.contains("type") ? f.at("type").at("id") : Json(nullptr)},
                                 {"cover",f.at("id") == cover}});
      files.erase(match);
    }
    if (!files.empty()) throw problem("am.manifest.missing_stream",{},Errc::corrupt_data);
    return result;
  });
}
Result<contracts::JobSpec> prepare(Catalog& catalog, const Request& request) {
  return guarded<contracts::JobSpec>([&] {
    contracts::JobSpec spec;
    spec.type = request.action == "create" ? "asset.create" : "asset.files";
    spec.params_json = freeze(catalog,request).dump();
    return spec;
  });
}
Result<Json> preview(Catalog& catalog, Request request, std::stop_token stop) {
  return guarded<Json>([&] {
    request.yes = true;
    auto p = freeze(catalog,request);
    auto r = change(p,{},stop);
    Json doc{{"files",Json::array()}};
    if (request.action != "create") {
      auto snap = take(catalog.library().assets().snapshot(r.ref,true));
      editable(snap);
      doc = snap.manifest().known();
    }
    auto result = take(repository::preview_files(doc,r));
    result["groups"] = Json::array();
    result["cover"] = cover_id(doc);
    if (!request.target.file_id.empty() && doc.contains("groups"))
      for (const auto& group : doc.at("groups")) {
        if (!group.contains("file_refs")) continue;
        const auto& ids = group.at("file_refs");
        if (std::find(ids.begin(),ids.end(),request.target.file_id) != ids.end())
          result["groups"].push_back(group.at("id"));
      }
    return result;
  });
}
Result<std::optional<Json>> completed(Catalog& catalog, const contracts::JobRecord& job) {
  return guarded<std::optional<Json>>([&]() -> std::optional<Json> {
    auto p = Json::parse(job.params_json);
    if (job.type != "asset.files" || p.at("library_id") != catalog.library().config().library_id ||
        p.at("version") != 1 || p.at("sources").size() != 1) ambiguous();
    if (!job.result_json) return {};
    auto data = Json::parse(*job.result_json);
    Json saved;
    if (data.contains("checkpoint")) saved = data.at("checkpoint");
    else if (job.state == contracts::JobState::succeeded)
      saved = {{"version",1},{"op_id",p.at("op_id")},{"no_op",data.at("outcome") == "no_op"},{"result",data}};
    else return {};
    const auto& result = saved.at("result");
    if (saved.at("version") != 1 || saved.at("op_id") != p.at("op_id") ||
        result.at("job_id") != job.job_id || result.at("files").size() != 1 ||
        result.at("files").front().at("sha256") != p.at("sources").front().at("sha256")) ambiguous();
    return recorded(catalog,p,saved);
  });
}
Result<void> register_jobs(jobs::HandlerRegistry& registry, Catalog& catalog, std::string device,
                           std::optional<commit::FaultHooks> hooks) {
  auto factory = [&catalog,device,hooks](const auto&) { return std::make_unique<Handler>(catalog,device,hooks); };
  auto first = registry.add("asset.create",factory);
  if (!first) return first.error();
  return registry.add("asset.files",factory);
}
}  // namespace am::asset_files
