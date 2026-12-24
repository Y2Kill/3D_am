#include "am/application/window_bulk.hpp"
#include "am/application/job_service.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/metadata/bulk.hpp"

#include <algorithm>
#include <set>
#include "am/services/catalog/query.hpp"

namespace am::application {
namespace {
using metadata::Json;
using contracts::JobState;
namespace fs = std::filesystem;

template<class T> T take(Result<T> value) {
  if (!value) throw value.error();
  return std::move(value).value();
}
template<class T, class F> Result<T> guarded(F f) {
  try {
    return f();
  } catch (const Error& e) {
    return e;
  } catch (const fs::filesystem_error& e) {
    return Error::make(Errc::io_error, e.what()).id("am.catalog.error");
  } catch (const std::exception& e) {
    return Error::make(Errc::invalid_argument, e.what()).id("am.metadata.invalid_argument");
  }
}
void require(bool valid) {
  if (!valid) throw Error::make(Errc::conflict, "Selection changed").id("am.conflict");
}
WindowBulk trash(const fs::path& root, const std::vector<std::string>& selected) {
  WindowBulk result;
  result.action = "purge";
  std::set<std::string> wanted(selected.begin(), selected.end());
  auto dir = paths::native(root / "trash");
  if (!fs::exists(dir) && wanted.empty()) return result;
  require(!fs::is_symlink(dir));
  for (const auto& entry : fs::directory_iterator(dir)) {
    if (entry.is_symlink() || !entry.is_regular_file() || entry.path().extension() != ".zip") continue;
    auto stem = entry.path().stem().u8string();
    std::string id(stem.begin(), stem.end());
    if (!selected.empty() && !wanted.erase(id)) continue;
    auto uuid = Uuid::parse_canonical(id);
    if (!uuid || uuid->version() != 4 || (uuid->bytes()[8] & 0xc0) != 0x80) continue;
    result.ids.push_back(id);
    result.bytes += entry.file_size();
  }
  require(selected.empty() || selected.size() == result.ids.size());
  std::sort(result.ids.begin(), result.ids.end());
  return result;
}
Json checkpoint(const contracts::JobRecord& job) {
  auto data = Json::parse(job.result_json.value_or("{}"));
  if (data.contains("checkpoint")) return data.at("checkpoint");
  return data;
}
WindowBulk unpack(const contracts::JobRecord& job, const Json& params) {
  WindowBulk request;
  request.action = params.at("action").get<std::string>();
  request.job = job.job_id;
  request.skipped = params.at("window_skipped").get<std::vector<std::string>>();
  auto next = checkpoint(job).value("next", size_t{0});
  const auto& items = params.at("items");
  for (auto i = next; i < items.size(); ++i)
    request.ids.push_back(items.at(i).at("asset_id").get<std::string>());
  return request;
}
}  // namespace

Result<WindowBulk> inspect_trash(const fs::path& root, const std::string& library, const std::vector<std::string>& ids) {
  return guarded<WindowBulk>([&] {
    library::OpenOptions options;
    options.mode = library::Mode::read_only;
    auto lib = take(library::Library::open(root, options));
    require(lib.config().library_id == library);
    return trash(lib.root(), ids);
  });
}

Result<WindowBulk> pending_bulk(const fs::path& root, const std::string& library) {
  return guarded<WindowBulk>([&] {
    library::OpenOptions options;
    options.mode = library::Mode::read_only;
    auto cat = take(catalog::Catalog::open(root, options));
    require(cat.library().config().library_id == library);
    contracts::JobFilter filter;
    filter.states = {JobState::queued, JobState::paused, JobState::running, JobState::waiting_resources,
                     JobState::resource_error, JobState::failed};
    for (const auto& job : take(cat.job_store().list(filter))) {
      if (job.type != "metadata.bulk") continue;
      auto params = Json::parse(job.params_json, nullptr, false);
      if (params.is_object() && params.value("window_library", "") == library) return unpack(job, params);
    }
    return WindowBulk{};
  });
}

namespace {
void restrict_owners(WindowBulk& request) {
  if (!request.owners) return;
  const auto& owners = *request.owners;  // Sorted by the catalog reader.
  std::erase_if(request.ids, [&](const auto& id) {
    return !std::binary_search(owners.begin(), owners.end(), id);
  });
}
Json parameters(WindowBulk& request) {
  if (request.action.starts_with("tag.") && (request.action != "tag.replace" || request.args.contains("to")))
    request.args["by_key"] = true;
  return {{"action", request.action}, {"ids", request.ids}, {"args", request.args},
          {"yes", request.confirmed}, {"all", request.action.starts_with("suggestion.")}};
}
int priority(const Json& row) {
  const auto state = row.at("outcome");
  if (state == "failed" || state == "error" || state == "conflict") return 3;
  if (state == "skipped") return 2;
  return state == "no_op" ? 0 : 1;
}
void merge(std::map<std::string, Json>& rows, Json row) {
  auto& previous = rows[row.at("asset_id").get<std::string>()];
  if (previous.is_null()) {
    previous = std::move(row);
    return;
  }
  if (priority(row) >= priority(previous)) std::swap(previous, row);
  if (row.contains("fields"))
    for (const auto& field : row.at("fields")) {
      auto& fields = previous.at("fields");
      if (std::find(fields.begin(), fields.end(), field) == fields.end()) fields.push_back(field);
    }
}
}  // namespace

Result<WindowPlan> review_bulk(const fs::path& root, const std::string& library, WindowBulk request,
                               std::stop_token stop) {
  return guarded<WindowPlan>([&] {
    library::OpenOptions options;
    options.mode = library::Mode::read_only;
    auto cat = take(catalog::Catalog::open(root, options));
    require(cat.library().config().library_id == library);
    auto reader = take(catalog::query::Service::open(cat.library()));
    auto info = take(reader.info({stop, {}}));
    WindowPlan result{Json::array(), info.at("index_instance").get<std::string>(), info.at("index_generation").get<std::int64_t>()};
    std::map<std::string, Json> rows;
    auto plan = [&](WindowBulk& edit) {
      restrict_owners(edit);
      auto lines = take(metadata::plan_bulk(cat, parameters(edit), stop));
      lines.erase(lines.end() - 1);
      for (auto& line : lines) merge(rows, std::move(line));
    };
    const auto selection = request.ids;
    plan(request);
    for (auto& edit : request.additional) {
      edit.ids = selection;
      plan(edit);
    }
    for (const auto& id : selection) {
      if (rows.contains(id)) result.rows.push_back(std::move(rows.at(id)));
      else result.rows.push_back({{"asset_id", id}, {"outcome", "no_op"}, {"fields", Json::array()}});
    }
    for (const auto& id : request.skipped)
      result.rows.push_back({{"asset_id", id}, {"outcome", "skipped"}, {"fields", Json::array()},
                             {"message_id", "am.metadata.unwritten_changes"}});
    return result;
  });
}

static Result<BulkResult> run_one(const fs::path& root, const std::string& library, WindowBulk request,
                            std::stop_token stop, std::stop_token cancel, BulkProgress progress) {
  return guarded<BulkResult>([&] {
    library::OpenOptions options;
    options.before_write = [library](library::Library& lib) -> Result<void> {
      if (lib.config().library_id != library)
        return Error::make(Errc::conflict, "Library changed").id("am.library.config_invalid");
      return {};
    };
    Json params;
    JobServiceOptions execution;
    execution.poll_backup_schedule = false;
    execution.bulk_hook = [&](std::string_view phase, size_t n) {
      if (phase == "starting" && progress) {
        const auto& items = params.at("items");
        progress(n, items.size(), items.at(n).at("asset_id").get<std::string>());
      }
    };
    auto owner = take(JobService::open(root, execution, options));
    auto& cat = owner.catalog();
    require(cat.library().config().library_id == library);
    auto record = [&] {
      auto job = take(owner.store().get(request.job));
      require(job && job->type == "metadata.bulk");
      return *job;
    };
    if (request.action == "purge" && !cancel.stop_requested()) {
      require(request.confirmed);
      if (!request.ids.empty()) require(trash(cat.library().root(), request.ids).bytes == request.bytes);
    }
    if (request.job.empty()) {
      restrict_owners(request);
      auto spec = take(metadata::prepare_bulk(cat, parameters(request)));
      if (request.link && !stop.stop_requested() && !cancel.stop_requested())
        take(metadata::Service(cat).execute(*request.link));
      params = Json::parse(spec.params_json);
      // Private job parameters survive a restart. Public result rows stay unchanged.
      params["window_library"] = library;
      params["window_skipped"] = request.skipped;
      spec.params_json = params.dump();
      request.job = take(owner.enqueue(spec)).job_id;
    } else {
      auto job = record();
      params = Json::parse(job.params_json);
      require(params.at("window_library") == library && params.at("action") == request.action &&
              unpack(job, params).ids == request.ids && !contracts::job_terminal(job.state));
      if (!cancel.stop_requested() && job.state != JobState::queued) {
        auto resumed = owner.control(job.state == JobState::failed || job.state == JobState::resource_error ?
                                     "retry" : "resume", request.job);
        if (!resumed) throw resumed.error();
      }
    }
    if (!cancel.stop_requested()) take(owner.run(stop, jobs::RunMode::keep_session, request.job));
    auto job = record();
    // Shutdown preserves a resumable checkpoint. Explicit Cancel makes it terminal.
    if (cancel.stop_requested() && !contracts::job_terminal(job.state)) {
      auto cancelled = owner.control("cancel", request.job);
      if (!cancelled) throw cancelled.error();
      job = record();
    }
    BulkResult result;
    result.state = contracts::job_state_name(job.state);
    result.rows = checkpoint(job).value("rows", Json::array());
    result.remaining = unpack(job, params).ids;
    for (const auto& id : request.skipped)
      result.rows.push_back({{"asset_id", id}, {"outcome", "skipped"}, {"message_id", "am.metadata.unwritten_changes"}});
    return result;
  });
}
Result<BulkResult> run_bulk(const fs::path& root, const std::string& library, WindowBulk request,
                            std::stop_token stop, std::stop_token cancel, BulkProgress progress) {
  if (request.additional.empty())
    return run_one(root, library, std::move(request), stop, cancel, std::move(progress));
  return guarded<BulkResult>([&] {
    auto more = std::move(request.additional);
    auto ids = request.ids;
    auto result = take(run_one(root, library, std::move(request), stop, cancel, progress));
    std::map<std::string, Json> rows;
    for (auto& r : result.rows) merge(rows, std::move(r));
    for (auto& part : more) {
      if (result.state != "succeeded" || stop.stop_requested() || cancel.stop_requested()) {
        result.remaining = ids;
        if (result.state == "succeeded") result.state = "cancelled";
        break;
      }
      part.ids = ids;
      result = take(run_one(root, library, std::move(part), stop, cancel, progress));
      for (auto& r : result.rows) merge(rows, std::move(r));
    }
    result.rows = Json::array();
    for (auto& entry : rows) result.rows.push_back(std::move(entry.second));
    return result;
  });
}
}  // namespace am::application
