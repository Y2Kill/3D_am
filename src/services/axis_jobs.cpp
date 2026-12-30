#include "am/services/axis_jobs.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <new>
#include <set>
#include <stop_token>
#include <string_view>
#include <utility>
#include <vector>

#include "am/domain/file_types.hpp"
#include "am/foundation/uuid.hpp"
#include "am/storage/db/sqlite.hpp"

namespace am::model_axis {
namespace {
using Catalog = catalog::Catalog;
using U64 = std::uint64_t;
using Snapshot = repository::AssetSnapshot;
constexpr char invalid[] = "am.model.axis_invalid";

template<class T> T take(Result<T> r) {
  if (!r) throw r.error();
  return std::move(r).value();
}
void take(Result<void> r) { if (!r) throw r.error(); }
Error problem(std::string id, Errc code = Errc::invalid_argument, std::string detail = {}) {
  return Error::make(code,"Model orientation operation failed",std::move(detail))
      .id(std::move(id)).in("services.model_axis");
}
template<class T, class F> Result<T> guarded(F&& fn) {
  try { return fn(); }
  catch (const Error& e) { return e; }
  catch (const std::bad_alloc&) { return problem("am.repo.out_of_memory",Errc::resource_exhausted); }
  catch (...) { return problem(invalid); }
}
bool uuid(std::string_view s) {
  auto id = Uuid::parse_canonical(s);
  return id && id->version() == 4;
}
std::string str(const Json& o, std::string_view k) { return o.at(k).get<std::string>(); }
[[noreturn]] void stale() { throw problem("am.repo.revision_conflict",Errc::conflict); }
[[noreturn]] void uncertain() { throw problem("am.files.uncertain",Errc::conflict); }

struct Plan {
  repository::ChangeRequest change;
  Json targets = Json::array(), rows = Json::array();
};

// Freeze even unchanged targets. They participate in conflict detection and in the
// result, but the repository emits history only for the values that actually change.
Plan plan(Catalog& catalog, const Request& request, const Snapshot& snap) {
  const auto& doc = snap.manifest().known();
  if (snap.in_trash()) throw problem("am.metadata.in_trash",Errc::conflict);
  if (!snap.writable()) throw problem("am.repo.write_unsupported_version",Errc::unsupported);
  if (!known(request.axis) || !request.expected_rev || request.all != request.file_ids.empty())
    throw problem(invalid);
  if (request.expected_rev > snap.revision() || (request.expected_manifest_sha256 &&
      (request.expected_rev != snap.revision() || *request.expected_manifest_sha256 != snap.base().manifest_sha256)))
    stale();
  if (!matches(doc)) throw problem(conflict,Errc::conflict);
  Plan out;
  auto& r = out.change;
  r.ref = {catalog.library().config().library_id,request.asset_id};
  r.expected_rev = request.expected_rev;
  const bool reset = request.axis == "z";
  bool defined = false;
  if (doc.contains("field_definitions"))
    for (const auto& d : doc.at("field_definitions")) if (d.at("id") == field_id) defined = true;
  if (!defined && !reset) r.ops.emplace_back(repository::SetFieldDefinition{definition()});
  std::set<std::string> wanted(request.file_ids.begin(),request.file_ids.end());
  if (wanted.size() != request.file_ids.size()) throw problem(invalid);
  std::size_t different = 0;
  for (const auto& file : doc.at("files")) {
    if (!model(file)) continue;
    auto id = str(file,"id");
    if (!request.all && !wanted.erase(id)) continue;
    const auto old = value(file);
    if (old && *old != request.axis) ++different;
    const bool changed = reset ? old.has_value() : old != request.axis;
    out.targets.push_back({{"file_id",id},{"sha256",file.at("sha256")},{"saved",old ? Json(*old) : Json(nullptr)}});
    out.rows.push_back({{"file_id",id},{"status",changed ? "changed" : "unchanged"}});
    repository::SetCustomValue edit{field_id,{},id};
    if (!reset) edit.value = Json{{"field_id",field_id},{"value",request.axis}};
    r.ops.emplace_back(std::move(edit));
  }
  if (request.expected_rev < snap.revision()) {
    // Added models are already covered by rebase on each selected file. Removed
    // files survive only in historical_files, including their last storage path.
    if (doc.contains("historical_files")) for (const auto& f : doc.at("historical_files")) {
      if (f.at("removed_at_revision") > request.expected_rev &&
          (wanted.contains(str(f,"id")) || (request.all &&
            (!f.contains("last_known_storage_path") || supports(file_types::from_path(str(f,"last_known_storage_path")))))))
        stale();
    }
    if (!out.targets.empty()) take(catalog.library().assets().check_metadata(r));
  }
  if (!wanted.empty()) throw problem(invalid);
  if (out.targets.empty()) throw problem("am.model.axis_empty");
  if (request.all && different && !request.yes)
    throw problem("am.model.axis_replace",Errc::invalid_argument,std::to_string(different));
  // Commit precisely the snapshot just checked, including membership for "all".
  r.expected_rev = snap.revision();
  r.expected_manifest_sha256 = snap.base().manifest_sha256;
  r.exact_base = true;
  return out;
}

bool pending(Catalog& catalog, const std::string& id) {
  auto connection = db::Connection::borrow(catalog.library().database(library::DatabaseKind::state));
  auto q = take(connection.prepare("SELECT 1 FROM pending_ops WHERE op_id=?"));
  take(q.bind(1,id));
  return take(q.step()) == db::Step::row;
}
bool recorded(const Snapshot& snap, const Json& p, const Json& saved) {
  const auto& doc = snap.manifest().known();
  const auto& history = doc.at("history");
  for (const auto& entry : history.at("entries")) {
    if (entry.at("operation_id") != p.at("op_id")) continue;
    if (saved.empty() || saved.at("revision") != entry.at("revision") || saved.at("op_id") != p.at("op_id") ||
        !axis_edits(doc,snap.manifest_text()).contains(str(entry,"operation_id"))) uncertain();
    std::vector<std::string> expected, actual;
    for (const auto& row : saved.at("models"))
      if (row.at("status") == "changed") expected.push_back("file:" + str(row,"file_id"));
    for (const auto& edit : entry.at("changes"))
      if (edit.at("kind") == "metadata_set") actual.push_back(str(edit,"target"));
    if (actual != expected) uncertain();
    return true;
  }
  if (!saved.empty() && history.contains("compacted_ranges"))
    for (const auto& range : history.at("compacted_ranges"))
      if (range.at("to_revision") >= saved.at("revision")) uncertain();
  return false;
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
    const auto& library = catalog_.library().config().library_id;
    Request request;
    auto done = guarded<Json>([&]() -> Json {
      const auto p = Json::parse(job.params_json);
      const auto op = str(p,"op_id");
      request.asset_id = str(p,"asset_id");
      request.axis = str(p,"axis");
      if (p.at("version") != 1 || p.at("library_id") != library || !uuid(op) ||
          !uuid(request.asset_id) || !known(request.axis) || p.at("targets").empty()) throw problem(invalid);
      request.expected_rev = p.at("revision").get<U64>();
      if (p.contains("manifest_sha256")) request.expected_manifest_sha256 = str(p,"manifest_sha256");
      request.all = p.at("all").get<bool>();
      request.yes = p.at("yes").get<bool>();
      if (!request.all)
        for (const auto& row : p.at("targets")) request.file_ids.push_back(str(row,"file_id"));
      if (pending(catalog_,op)) uncertain();
      Json saved;
      if (job.result_json) {
        const auto cp = Json::parse(*job.result_json).at("checkpoint");
        saved = cp.at("result");
        if (cp.at("version") != 1 || cp.at("op_id") != op || saved.at("job_id") != job.job_id ||
            saved.at("axis") != request.axis || saved.at("asset_id") != request.asset_id ||
            saved.at("library_id") != library || saved.at("models") != p.at("rows")) uncertain();
        if (saved.at("outcome") == "no_op" && !saved.contains("op_id")) return saved;
        if (saved.at("outcome") != "changed" || saved.at("op_id") != op) uncertain();
      }
      const std::array resources{jobs::ResourceRequest{jobs::ResourceKind::write,device_},
                                 jobs::ResourceRequest{jobs::ResourceKind::cpu,{},true}};
      auto lease = take(ctx.acquire(resources));
      const repository::AssetRef ref{library,request.asset_id};
      const auto snap = take(catalog_.library().assets().snapshot(ref,true));
      if (recorded(snap,p,saved)) return saved;
      auto current = plan(catalog_,request,snap);
      // Older --all plans may exclude newly supported formats. Never expand a queued edit.
      if (current.targets != p.at("targets") || current.rows != p.at("rows")) stale();
      auto& r = current.change;
      r.op_id = op;
      r.stop = ctx.stop();
      r.cpu_slots = lease.cpu_slots();
      r.file_write.job_id = job.job_id;
      r.file_write.test_hooks = hooks_;
      U64 bytes = 0;
      r.file_write.progress = [&](std::string_view stage,std::string_view,U64 delta,bool) {
        bytes += delta;
        ctx.report({bytes,{},"bytes",std::string(stage)});
      };
      r.file_write.progress("reading",{},0,false);
      r.file_write.checkpoint = [&](const Json&,bool,U64 revision,bool noop) {
        saved = outcome(request,library,job.job_id);
        saved["outcome"] = noop ? "no_op" : "changed";
        saved["revision"] = revision;
        if (!noop) saved["op_id"] = op;
        saved["models"] = current.rows;
        return ctx.checkpoint(Json{{"checkpoint",{{"version",1},{"op_id",op},{"result",saved}}}}.dump());
      };
      auto written = catalog_.change(r);
      if (!written) {
        if (written.error().code == Errc::cancelled || !pending(catalog_,op)) throw written.error();
        auto now = catalog_.library().assets().snapshot(ref,true);
        if (!now || !recorded(*now,p,saved)) uncertain();
        saved["exit_code"] = 3;
        saved["warnings"].push_back(written.error().message_id);
        return saved;
      }
      for (const auto& w : written->warnings) saved["warnings"].push_back(w.message_id);
      if (!written->warnings.empty() || (!written->change.no_op &&
          written->change.verification.container_verification != repository::ContainerVerification::full))
        saved["exit_code"] = 3;
      return saved;
    });
    if (done) return jobs::JobOutcome::success(done->dump());
    auto e = done.error();
    if (e.code == Errc::cancelled) return jobs::JobOutcome::interrupted();
    if (e.code == Errc::io_error || e.message_id.starts_with("am.zip.")) e = problem(e.message_id,e.code);
    auto failed = jobs::JobOutcome::failure(e);
    if (e.message_id == "am.files.uncertain") failed.kind = jobs::OutcomeKind::cannot_continue_safely;
    failed.result_json = failure(outcome(request,library,job.job_id),e).dump();
    return failed;
  }
};
}  // namespace

Json outcome(const Request& r, std::string_view library, std::string_view job) {
  return {{"format","am-model-up-axis"},{"version",1},{"action","set"},
          {"axis",known(r.axis) ? Json(r.axis) : Json(nullptr)},{"outcome","queued"},{"exit_code",0},
          {"library_id",library.empty() ? Json(nullptr) : Json(library)},
          {"asset_id",uuid(r.asset_id) ? Json(r.asset_id) : Json(nullptr)},
          {"job_id",job.empty() ? Json(nullptr) : Json(job)},{"warnings",Json::array()},{"error",nullptr}};
}
Json failure(Json result, const Error& e) {
  const bool attention = result.at("action") == "set" && e.message_id == "am.files.uncertain";
  result["outcome"] = attention ? "attention" : "failed";
  result["exit_code"] = attention ? 3 : e.code == Errc::corrupt_data ? 1 :
      e.message_id == invalid || e.message_id == "am.model.axis_replace" ? 2 : 4;
  result["error"] = {{"code",errc_name(e.code)},{"message_id",e.message_id.empty() ? invalid : e.message_id},
                     {"detail",e.ctx.detail}};
  return result;
}

Result<Json> list(Catalog& catalog, const std::string& asset) {
  return guarded<Json>([&] {
    if (!uuid(asset)) throw problem(invalid);
    const auto& library = catalog.library().config().library_id;
    auto snap = take(catalog.library().assets().snapshot({library,asset},true));
    const auto& doc = snap.manifest().known();
    const bool valid = matches(doc);
    Json result{{"format","am-model-up-axis"},{"version",1},{"action","list"},{"asset_id",asset},
                {"library_id",library},{"revision",snap.revision()},{"manifest_sha256",snap.base().manifest_sha256},
                {"warnings",Json::array()},{"models",Json::array()}};
    if (!valid) result["warnings"].push_back(conflict);
    for (const auto& f : doc.at("files")) {
      if (!model(f)) continue;
      const auto axis = resolve(valid,valid ? value(f) : std::nullopt);
      if (axis.warning == unknown && result.at("warnings").empty()) result["warnings"].push_back(unknown);
      result["models"].push_back({{"file_id",f.at("id")},{"path",f.at("storage_path")},{"sha256",f.at("sha256")},
                                  {"saved_axis",axis.saved ? Json(*axis.saved) : Json(nullptr)},
                                  {"effective_axis",axis.effective}});
    }
    return result;
  });
}

Result<contracts::JobSpec> prepare(Catalog& catalog, const Request& request) {
  return guarded<contracts::JobSpec>([&] {
    if (catalog.library().mode() != library::Mode::read_write)
      throw problem("am.library.storage_read_only",Errc::read_only);
    if (!uuid(request.asset_id)) throw problem(invalid);
    const auto& library = catalog.library().config().library_id;
    const auto snap = take(catalog.library().assets().snapshot({library,request.asset_id},true));
    auto prepared = plan(catalog,request,snap);
    Json p{{"version",1},{"library_id",library},{"asset_id",request.asset_id},{"axis",request.axis},
           {"revision",snap.revision()},{"op_id",Uuid::v4().to_string()},{"all",request.all},{"yes",request.yes},
           {"targets",std::move(prepared.targets)},{"rows",std::move(prepared.rows)}};
    if (request.expected_manifest_sha256) p["manifest_sha256"] = *request.expected_manifest_sha256;
    contracts::JobSpec spec;
    spec.type = job_type;
    spec.params_json = p.dump();
    return spec;
  });
}
Result<void> register_jobs(jobs::HandlerRegistry& registry, Catalog& catalog, std::string device,
                           std::optional<commit::FaultHooks> hooks) {
  return registry.add(job_type,[&catalog,device,hooks](const auto&) {
    return std::make_unique<Handler>(catalog,device,hooks);
  });
}
}  // namespace am::model_axis
