// Test-only child: request-local capabilities and barriers never enter am CLI.
#include <chrono>
#include <cstring>
#include <iostream>
#include <thread>
#include "fault_world.hpp"
#include "am/application/job_service.hpp"
#include "am/services/asset_files/service.hpp"
#include "am/application/window_owner.hpp"
#include "am/application/edit_draft.hpp"
#include "am/application/metadata_service.hpp"
#include "am/services/catalog/verify_job.hpp"
#include "am/services/metadata/bulk.hpp"
#include "am/application/import_service.hpp"
#include "am/services/import/run.hpp"
#include <sqlite3.h>

namespace {
using namespace fault_test;
fs::path marker;
void barrier() noexcept {
  try {
    write(marker, "ready");
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(120); // hypothesis: child guard
    while (!fs::exists(marker.string() + ".release")) {
      if (std::chrono::steady_clock::now() >= until) std::_Exit(98);
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  } catch (...) { std::_Exit(97); } // Also used by a SQLite C callback.
}
fs::path path(const char* s) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s))); }
am::contracts::JobSpec probe(std::uint64_t steps) {
  am::contracts::JobSpec spec; spec.type = "dev.probe";
  spec.params_json = Json{{"steps", steps}}.dump(); return spec;
}
Json failure(const am::Error& e) {
  Json actions = Json::array();
  if (e.allows(am::ErrorAction::open_read_only)) actions.push_back("open_read_only");
  return {{"error", e.message_id}, {"detail", e.ctx.detail}, {"actions", actions}};
}
Json run(std::string mode, const fs::path& root, int count) {
  if (mode == "window" || mode == "hold_pipe" || mode == "dict_set") {
    auto sync = [](const std::string& outcome) {
      std::cout << outcome << std::endl;
      std::string line;
      if (!std::getline(std::cin, line) || line != "next") throw std::runtime_error("Lost test parent");
    };
    if (mode == "hold_pipe") {
      auto locked = take(am::catalog::Catalog::open(root, writable()));
      sync("locked");
      return {{"held", true}};
    }
    auto read = writable();
    read.mode = am::library::Mode::read_only;
    auto reader = take(am::catalog::Catalog::open(root, read));
    const auto library = reader.library().config().library_id;
    if (mode == "dict_set") {
      auto cat = take(am::catalog::Catalog::open(root, writable()));
      return take(am::metadata::Service(cat).execute({"tag","dict-set","external",Json::object(),{}, {}}));
    }
    auto id = take(reader.indexer().list(false)).at(0).asset_id;
    auto snap = take(reader.library().assets().snapshot({library, id}, true));
    am::metadata::Batch draft{id, snap.revision(), snap.base().manifest_sha256,
                              {{"meta","set",id,{{"field","title"},{"value","After lock"}},{},{}}}};
    am::application::WindowOwner::Options config;
    config.storage = writable();
    am::application::WindowOwner owner(root, library, std::move(config));
    am::application::EditDraft current;
    std::vector<am::metadata::Outcome> outcomes;
    auto attempt = [&] { return am::application::write_draft(owner, draft, outcomes, current); };
    auto locked = attempt();
    if (locked) throw std::runtime_error("Unexpected second writer");
    sync(locked.error().message_id);
    take(attempt());
    sync("idle");
    auto dict = take(am::application::edit_metadata(root, {"tag","dict-list",{},Json::object(),{},{}}, nullptr, library));
    return {{"revision",current.batch.revision}, {"items",dict.at("items")}};
  }
  if (mode == "bulk_committed" || mode == "bulk_checkpoint" || mode == "bulk_reject" || mode == "bulk_resume") {
    am::application::JobServiceOptions options;
    options.parallel_jobs = 1;
    options.bulk_hook = [&](std::string_view phase, std::size_t n) {
      if (n == 1 && ("bulk_" + std::string(phase) == mode || (mode == "bulk_reject" && phase == "committed"))) barrier();
    };
    auto owner = take(am::application::JobService::open(root, options, writable()));
    std::string job;
    if (mode != "bulk_resume") {
      Json ids = Json::array();
      for (const auto& r : take(owner.catalog().indexer().list(false))) ids.push_back(r.asset_id);
      Json params = {{"action", "tag.add"}, {"ids", ids}, {"args", {{"value", "checkpoint"}}}};
      if (mode == "bulk_reject") {
        params = {{"action", "suggestion.reject"}, {"ids", ids}, {"all", true}};
        auto index = am::db::Connection::borrow(owner.catalog().library().database(am::library::DatabaseKind::index));
        take(index.exec(R"sql(INSERT INTO suggestions(asset_id,owner_scope,owner_id,target_json,value_json,handler,
          handler_version,content_key,candidate_key,basis_key,created_at)
          SELECT asset_id,'asset',asset_id,'{"kind":"standard","field":"title"}','"Rejected"','test','1',
          'content','candidate','basis','2026' FROM assets)sql"));
      }
      auto spec = take(am::metadata::prepare_bulk(owner.catalog(),params));
      job = take(owner.enqueue(spec)).job_id;
    } else {
      for (const auto& r : take(owner.store().list())) if (r.type == "metadata.bulk") job = r.job_id;
    }
    if (job.empty()) throw std::runtime_error("Missing bulk job");
    take(owner.run({}, am::jobs::RunMode::keep_session, job));
    return Json::parse(*take(owner.store().get(job))->result_json);
  }
  if (mode == "metadata_add") {
    auto snapshot = [&] {
      am::library::OpenOptions options;
      options.mode = am::library::Mode::read_only;
      auto reader = take(am::library::Library::open(root, options));
      for (const auto& entry : fs::recursive_directory_iterator(root / "assets"))
        if (entry.is_regular_file() && entry.path().extension() == ".zip")
          return take(reader.assets().snapshot({reader.config().library_id, entry.path().stem().string()}));
      throw std::runtime_error("Expected a seeded asset");
    }();
    const auto revision = snapshot.revision();
    am::metadata::Request edit;
    edit.group = "tag";
    edit.action = "add";
    edit.id = snapshot.ref().asset_id;
    edit.args = {{"value", "worker-" + std::to_string(count)}};
    barrier(); // Both readers hold revision R before either writer acquires the library.
    auto owner = take(am::catalog::Catalog::open(root, writable()));
    am::metadata::Service service(owner);
    return {{"base", revision}, {"edit", take(service.edit_snapshot(edit, std::move(snapshot)))}};
  }
  if (mode == "files_later") {
    auto catalog = take(am::catalog::Catalog::open(root,writable()));
    am::repository::ChangeRequest edit;
    edit.ref = {catalog.library().config().library_id,marker.string()};
    edit.expected_rev = 2;
    edit.ops.emplace_back(am::repository::SetMetadata{"asset","title",Json("Later"),true});
    take(catalog.change(edit));
    take(catalog.trash(edit.ref));
    return {{"ok",true}};
  }
  if (mode.starts_with("files_")) {
    am::application::JobServiceOptions options;
    options.poll_backup_schedule = false;
    const bool resume = mode == "files_resume";
    if (!resume) {
      take(am::library::Library::init(root));
      auto& hooks = options.file_test_hooks.emplace();
      hooks.mid_write_after_bytes = 1;
      hooks.point = [&](am::commit::FaultPoint point) -> am::Result<void> {
        if (mode == "files_" + std::string(am::commit::point_name(point))) std::_Exit(85);
        return {};
      };
    }
    auto owner = take(am::application::JobService::open(root,options,writable()));
    if (!resume) {
      am::asset_files::Request input;
      input.title = "Crash recovery";
      input.action = "create";
      if (count) {
        input.asset_id = take(owner.catalog().create({})).change.ref.asset_id;
        input.action = "add";
        input.paths = {marker};
        input.keep_duplicates = true;
      }
      take(owner.enqueue(take(am::asset_files::prepare(owner.catalog(),input))));
    }
    auto summary = take(owner.run());
    return {{"succeeded",summary.succeeded},{"failed",summary.failed}};
  }
  if (mode == "seed") {
    take(am::library::Library::init(root));
    auto catalog = take(am::catalog::Catalog::open(root, writable()));
    const auto source = root.parent_path() / "source.stl";
    write(source, "solid test\nendsolid test\n");
    Json ids = Json::array();
    for (int i = 0; i < count; ++i) ids.push_back(take(catalog.create(request(source))).change.ref.asset_id);
    auto spec = probe(1000000000000ULL);
    auto job = take(catalog.job_store().enqueue(spec));
    return {{"assets", ids}, {"job_id", job.job_id}};
  }
  auto options = writable();
  if (mode == "busy_change") options.sqlite_busy_wait = std::chrono::milliseconds(count);
  options.application_version = mode == "try" ? "writer-test-B" : "writer-test-A";
#ifndef AM_WRITER_BASELINE
  if (mode == "preflight") options.before_write = [](am::library::Library&) -> am::Result<void> { barrier(); return {}; };
#endif
  // This existing observer also works on the unmodified T-036 implementation.
  if (mode == "check_window") options.on_database_check = [](auto, auto) { barrier(); };
  if (mode == "recover_transaction") {
    auto library = take(am::library::Library::open(root, options));
    sqlite3_update_hook(library.database(am::library::DatabaseKind::state),
      [](void*, int, const char*, const char* table, sqlite3_int64) {
        if (std::string_view(table) == "jobs") barrier();
      }, nullptr);
    am::db::StateJobStore store(library.database(am::library::DatabaseKind::state));
    take(store.recover_running()); return {{"recovered", true}};
  }
  if (mode == "run" || mode == "run_barrier") {
    am::application::JobServiceOptions jobs;
    jobs.parallel_jobs = 1; jobs.report_interval = std::chrono::milliseconds(0); jobs.auto_retries = 0;
    jobs.on_event = [mode](const am::jobs::JobEvent& event) {
      if (event.kind == am::jobs::EventKind::started) std::cerr << "Job started:\n";
      if (mode == "run_barrier" && event.kind == am::jobs::EventKind::progress) barrier();
    };
    auto service = take(am::application::JobService::open(root, jobs, options));
    take(service.run());
    return {{"ran", true}, {"jobs", take(service.store().list()).size()}};
  }
  auto opened = am::catalog::Catalog::open(root, options);
  if (!opened) return failure(opened.error());
  auto catalog = std::move(*opened);
  if (mode == "busy_change") {
    barrier(); // The parent acquires SQLite's writer lock only after Catalog is open.
    std::string identifier;
    for (const auto& entry : fs::recursive_directory_iterator(root / "assets"))
      if (entry.is_regular_file() && entry.path().extension() == ".zip") {
        if (!identifier.empty()) throw std::runtime_error("Busy fixture requires one asset");
        identifier = entry.path().stem().string();
      }
    am::repository::ChangeRequest request;
    request.ref = {catalog.library().config().library_id, identifier}; request.expected_rev = 1;
    request.ops.push_back(am::repository::SetMetadata{"asset", "title", std::optional<Json>{std::in_place, "After SQLite contention"}});
    auto changed = catalog.change(request);
    if (!changed) return {{"error", changed.error().message_id},
                         {"code", std::string(am::errc_name(changed.error().code))}, {"detail", changed.error().ctx.detail}};
    return {{"revision", changed->change.revision}, {"asset_id", identifier}};
  }
  if (mode == "expand_fixture") {
    // Q-3 exercises actual Deflate nesting, without altering the T-036 fixture.
    am::import::ScanRequest scan;
    scan.profile = take(am::application::load_import_profile());
    scan.roots = {root.parent_path() / "import-source/source.zip"};
    scan.library = root;
    auto plan = take(am::import::scan(scan));
    if (plan.value.at("archives").size() < 2) throw std::runtime_error("Nested archive was not listed");
    for (auto& candidate : plan.value["candidates"]) {
      candidate["action"] = "import";
      for (auto& entry : candidate["entries"]) {
        if (entry.value("explanation_id", "") == "nested_archive_expandable") entry["decision"] = "expand";
        else if (entry["decision"] == "ask") entry["decision"] = "include";
      }
    }
    const auto plan_path = root.parent_path() / "import-plan.json";
    write(plan_path, am::import::serialize_plan(plan));
    auto state = am::db::Connection::borrow(catalog.library().database(am::library::DatabaseKind::state));
    take(state.exec("DELETE FROM jobs"));
    const auto queued = take(am::import::enqueue_run(catalog, plan_path));
    const auto fixture_path = root.parent_path() / "fixture.json";
    auto fixture = Json::parse(bytes(fixture_path));
    fixture["job_id"] = queued.job_id; fixture["plan_sha"] = queued.plan_sha256;
    write(fixture_path, fixture.dump());
    return {{"expanded", true}};
  }
  if (mode == "hold" || mode == "preflight" || mode == "check_window") { barrier(); return {{"held", true}}; }
  if (mode == "try") return {{"opened", true}, {"requeued", catalog.open_report().jobs_requeued}, {"failed", catalog.open_report().jobs_failed}};
  if (mode == "trash" || mode == "restore") {
    am::repository::AssetRef ref{catalog.library().config().library_id, marker.string()};
    if (mode == "trash") take(catalog.trash(ref)); else take(catalog.restore(ref));
    return {{"changed", true}};
  }
  if (mode == "add-ready") {
    take(catalog.import_ready({marker, {}, {}})); return {{"added", true}};
  }
  if (mode == "verify_job") {
    am::contracts::JobSpec spec; spec.type = "library.verify"; spec.params_json = R"({"level":"full","include_trash":true})";
    return {{"job_id", take(catalog.job_store().enqueue(spec)).job_id}};
  }
  if (mode == "verify") {
    am::catalog::LibraryVerifyOptions verify; verify.level = am::catalog::LibraryVerifyLevel::full;
    const auto result = take(catalog.verify(verify));
    if (result.corrupt || result.unreadable || result.database_failed) throw std::runtime_error("Full verify failed");
    return {{"verified", result.checked}};
  }
  if (mode == "rebuild") { take(catalog.indexer().rebuild()); return {{"rebuilt", true}}; }
  if (mode == "sync") {
    const auto result = take(catalog.sync());
    return {{"added", result.added}, {"updated", result.updated}, {"unchanged", result.unchanged},
            {"missing", result.missing}, {"skipped", result.skipped.size()}};
  }
  throw std::runtime_error("Unknown helper operation");
}
} // namespace
int main(int argc, char** argv) {
  if (argc < 3) return 2;
  try {
    if (argc > 3) marker = path(argv[3]);
    const auto result = run(argv[1], path(argv[2]), argc > 4 ? std::stoi(argv[4]) : 4);
    std::cout << result.dump() << '\n';
    return result.contains("error") ? 4 : 0;
  } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
