#include "copy_store.hpp"
#include "am/services/asset_files/service.hpp"

#include <algorithm>
#include <condition_variable>
#include <mutex>

namespace am::application::copies {
namespace detail {
Tree stable(const Store& store, const Options& options, const std::string& id, std::stop_token stop,
            const Tree* unchanged) {
  using Clock = std::chrono::steady_clock;
  auto until = Clock::now() + options.timeout;
  std::optional<Tree> prior;
  std::mutex mutex;
  std::condition_variable_any wake;
  std::unique_lock lock(mutex);
  for (;;) {
    check(stop);
    auto scan = guard<Tree>([&] { return store.scan(id); });
    if (scan) {
      if (unchanged && *unchanged == *scan) return std::move(*scan);
      if (prior && *prior == *scan) return std::move(*scan);
      prior = std::move(*scan);
    } else {
      if (scan.error().code == Errc::permission_denied) throw scan.error();
      prior.reset();
    }
    point(options,"sample");
    unchanged = nullptr;
    auto next = Clock::now() + options.quiet;
    if (next > until || Clock::now() >= until) busy();
    wake.wait_until(lock,stop,next,[] { return false; });
  }
}
namespace {
[[noreturn]] void uncertain() { throw problem(Errc::conflict,"am.files.uncertain"); }
Json current(const Store& store, catalog::Catalog& catalog, const std::string& id, bool persist_move) {
  auto& lib = catalog.library();
  if (lib.mode() != library::Mode::read_write)
    throw problem(Errc::read_only,"am.library.storage_read_only");
  auto j = store.read(id);
  if (lib.config().library_id != text(j,"library")) changed();
  if (lib.root() != path(text(j,"root"))) {
    auto moved = store.find(lib.root(),{text(j,"library"),text(j,"asset")},text(j,"file"));
    if (!moved || text(*moved,"id") != id) changed();
    j = std::move(*moved);
    if (persist_move) store.save(j);
  }
  return j;
}

Identity source_identity(const Json& row) {
  return {std::stoull(text(row,"volume")),std::stoull(text(row,"file")),
          std::stoull(text(row,"size_bytes")),std::stoll(text(row,"mtime_ns"))};
}
void accept(Json& j, const Json& revision, Identity info) {
  const auto& pending = j.at("pending");
  auto& main = j.at("files").front();
  if (pending.at("action") == "replace" && pending.at("path") == main.at("path")) {
    main["sha256"] = pending.at("sha256");
    main["identity"] = stamp(info);
    j["revision"] = revision;
  } else if (pending.at("action") == "add") {
    j["accepted"].push_back({{"path",pending.at("path")},{"sha256",pending.at("sha256")},{"identity",stamp(info)}});
  } else uncertain();
}

// A job can disappear both before enqueue and after the user clears history.
// Only the operation in the asset proves that these bytes were accepted.
void resolve_missing(catalog::Catalog& catalog, Json& j) {
  const auto& pending = j.at("pending");
  auto snap = take(catalog.library().assets().snapshot({text(j,"library"),text(j,"asset")},true));
  const auto& doc = snap.manifest().known();
  const auto& main = j.at("files").front();
  for (const auto& entry : doc.at("history").at("entries")) {
    if (entry.at("operation_id") != pending.at("operation")) continue;
    if (entry.at("operation") != "files_changed") uncertain();
    for (const auto& change : entry.at("changes")) {
      if (pending.at("action") == "replace") {
        if (change.at("kind") != "file_replace" || change.at("target") != j.at("file")) continue;
        if (change.at("old_sha256") != main.at("sha256") ||
            change.at("new_sha256") != pending.at("sha256")) uncertain();
      } else {
        if (change.at("kind") != "file_add") continue;
        if (pending.contains("added_file") && change.at("target") != pending.at("added_file")) uncertain();
      }
      // Older records carry only the digest. Unknown metadata forces a full check.
      accept(j,entry.at("revision"),pending.contains("identity") ? identity(pending.at("identity")) : Identity{});
      return;
    }
    uncertain();
  }
  for (const auto& f : doc.at("files"))
    if (f.at("id") == j.at("file") && f.at("sha256") == main.at("sha256")) return;
  uncertain();
}

asset_files::Request request(const Store& store, const Options& options,
                             const Json& j, const Return& r, std::stop_token stop) {
  require_write(options);
  if (!j.at("pending").is_null() || j.at("phase") != "ready") busy();
  if (!safe(r.relative) || !digest(r.sha256)) unsafe();
  auto copy = store.describe(j);
  asset_files::Request req;
  req.asset_id = copy.asset.asset_id;
  req.action = r.action == Action::replace ? "replace" : "add";
  req.paths = {copy.directory / path(r.relative)};
  req.keep_duplicates = r.keep_duplicates;
  req.source_sha256 = r.sha256;
  req.yes = r.confirmed;
  if (r.action == Action::replace) {
    if (r.relative != copy.files.front().relative) unsafe();
    req.target = copy.base;
  }
  auto tree = stable(store,options,r.id,stop);
  if (!tree.files.contains(r.relative)) changed();
  if (r.confirmed) {
    auto source = take(paths::open_source(req.paths.front(),false));
    if (tree.files.at(r.relative) != source->identity() || hash(*source,stop) != r.sha256 ||
        take(paths::open_source(req.paths.front(),false))->identity() != source->identity()) changed();
  }
  return req;
}
}
}  // namespace detail

using namespace detail;
Result<Copy> inspect(const Options& options, std::string id, Scan mode, std::stop_token stop) {
  return guard<Copy>([&] {
    Store store(options,false);
    auto j = store.read(id);
    if (j.at("phase") != "ready") busy();
    if (mode == Scan::full) {
      auto tree = stable(store,options,id,stop);
      return detail::inspect(store,j,stop,false,&tree);
    }
    check(stop);
    auto c = store.describe(j);
    auto tree = store.scan(id);
    for (auto& f : c.files) {
      if (!tree.files.contains(f.relative)) c.warnings.push_back(f.relative);
    }
    auto plan = expected(j);
    c.files.clear();
    for (const auto& [name, info] : tree.files) {
      std::string role = "neighbor";
      for (const auto& row : j.at("files"))
        if (text(row,"path") == name) role = text(row,"role");
      bool different = !plan.files.contains(name) || plan.files.at(name) != info;
      for (const auto& row : j.at("accepted"))
        if (text(row,"path") == name && identity(row.at("identity")) == info) different = false;
      c.files.push_back({name,role,{},info,different});
    }
    return c;
  });
}
Result<Json> preview(const Options& options, catalog::Catalog& catalog, const Return& r, std::stop_token stop) {
  return guard<Json>([&] {
    Store store(options,false);
    auto j = current(store,catalog,r.id,false);
    auto input = request(store,options,j,r,stop);
    return take(asset_files::preview(catalog,input,stop));
  });
}
Result<contracts::JobSpec> prepare(const Options& options, catalog::Catalog& catalog,
                                    const Return& r, std::stop_token stop) {
  return guard<contracts::JobSpec>([&] {
    if (!r.confirmed) throw problem(Errc::needs_decision,"am.files.invalid");
    Store store(options,true);
    auto j = current(store,catalog,r.id,false);
    auto input = request(store,options,j,r,stop);
    auto spec = take(asset_files::prepare(catalog,input));
    auto p = Json::parse(spec.params_json);
    spec.job_id = Uuid::v4().to_string();
    const auto& source = p.at("sources").front();
    j["pending"] = {{"identity",stamp(source_identity(source))},{"job",*spec.job_id},{"operation",p.at("op_id")},{"action",p.at("action")},
                    {"path",r.relative},{"sha256",r.sha256}};
    if (r.action == Action::add) j["pending"]["added_file"] = source.at("file_id");
    check(stop);
    store.save(j);
    point(options,"pending");
    return spec;
  });
}
Result<Copy> reconcile(const Options& options, catalog::Catalog& catalog, std::string id) {
  return guard<Copy>([&] {
    Store store(options,true);
    auto j = current(store,catalog,id,true);
    const auto& pending = j.at("pending");
    if (pending.is_null()) return store.describe(j);
    auto name = text(pending,"path");
    auto sha = text(pending,"sha256");
    if (!safe(name) || !digest(sha)) uncertain();
    auto job = take(catalog.job_store().get(text(pending,"job")));
    if (!job) {
      resolve_missing(catalog,j);
    } else {
      auto p = Json::parse(job->params_json);
      const auto& row = p.at("sources").at(0);
      if (p.at("asset_id") != j.at("asset") || p.at("op_id") != pending.at("operation") ||
          p.at("action") != pending.at("action") || text(row,"sha256") != sha ||
          path(text(row,"path")) != store.folder(id) / path(name)) uncertain();
      // While the job is alive, its journal row and history entry appear one after
      // another. That is progress; only a stopped job can contradict itself.
      const bool stopped = contracts::job_finished(job->state) ||
          job->state == contracts::JobState::cannot_continue_safely;
      auto evidence = asset_files::completed(catalog,*job);
      if (!evidence && !stopped && evidence.error().message_id == "am.files.uncertain") return store.describe(j);
      auto result = take(std::move(evidence));
      if (!result) {
        if (!contracts::job_finished(job->state)) return store.describe(j);
        if (job->state == contracts::JobState::succeeded ||
            job->error_json.value_or("").find("am.files.uncertain") != std::string::npos) uncertain();
      } else if (result->at("outcome") == "changed") {
        const auto& item = result->at("files").at(0);
        if (p.at("action") == "replace") {
          if (item.at("status") != "replaced" || item.at("file_id") != j.at("file") ||
              p.at("target").at("sha256") != j.at("files").front().at("sha256")) uncertain();
        } else if (item.at("status") != "added") uncertain();
        accept(j,result->at("revision"),source_identity(row));
      }
    }
    j.at("pending") = nullptr;
    point(options,"before_accept");
    store.save(j);
    point(options,"accepted");
    return store.describe(j);
  });
}
Result<Copy> clear_pending(const Options& options, std::string id, std::string expected_job, bool confirmed) {
  return guard<Copy>([&] {
    if (!confirmed) throw problem(Errc::needs_decision,"am.files.uncertain");
    Store store(options,true);
    auto j = store.read(id);
    if (j.at("pending").is_null() || text(j.at("pending"),"job") != expected_job) changed();
    j.at("pending") = nullptr;
    store.save(j);
    return store.describe(j);
  });
}
}  // namespace am::application::copies
