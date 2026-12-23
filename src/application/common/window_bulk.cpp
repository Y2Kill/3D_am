#include "am/application/window_bulk.hpp"
#include "am/application/job_service.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/metadata/bulk.hpp"

#include <algorithm>
#include <set>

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

Result<BulkResult> run_bulk(const fs::path& root, const std::string& library, WindowBulk request,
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
      if (request.action.starts_with("tag.") && (request.action != "tag.replace" || request.args.contains("to")))
        request.args["by_key"] = true;
      auto spec = take(metadata::prepare_bulk(cat, {{"action", request.action}, {"ids", request.ids},
          {"args", request.args}, {"yes", request.confirmed}, {"all", request.action.starts_with("suggestion.")}}));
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
}  // namespace am::application
