#include "am/application/window_bulk.hpp"
#include "am/application/window_owner.hpp"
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
    WindowBulk found;
    std::string group;
    for (const auto& job : take(cat.job_store().list(filter))) {
      if (job.type != "metadata.bulk") continue;
      auto params = Json::parse(job.params_json, nullptr, false);
      if (!params.is_object() || params.value("window_library", "") != library) continue;
      const auto edit = params.value("window_group", "");
      if (found.job.empty()) {
        found = unpack(job, params);
        group = edit;
      } else if (!group.empty() && edit == group) {
        found.additional.push_back(unpack(job, params));
      }
    }
    return found;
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
  if (row.contains("values"))
    for (auto& value : row.at("values")) previous["values"].push_back(std::move(value));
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
      auto input = parameters(edit);
      input["window_preview"] = true;
      auto lines = take(metadata::plan_bulk(cat, std::move(input), stop));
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

BulkTargets::BulkTargets(const WindowBulk& request) {
  auto count = [&](const WindowBulk& part) {
    if (!part.job.empty()) jobs_.insert(part.job);
    const auto& selection = request.job.empty() ? request.ids : part.ids;
    for (const auto& id : selection)
      if (!part.owners || std::binary_search(part.owners->begin(), part.owners->end(), id))
        ++assets_[id].pending;
  };
  count(request);
  for (const auto& part : request.additional) count(part);
}

void BulkTargets::track(const contracts::JobRecord& row) {
  if (row.type != "metadata.bulk" || pending_.contains(row.job_id)) return;
  const auto params = Json::parse(row.params_json, nullptr, false);
  if (!params.is_object() || !params.contains("items") || !params["items"].is_array()) return;
  const auto result = Json::parse(row.result_json.value_or("{}"), nullptr, false);
  size_t first = 0;
  if (result.contains("checkpoint")) {
    const auto& cp = result["checkpoint"];
    if (cp.contains("next") && cp["next"].is_number_unsigned()) first = cp["next"].get<size_t>();
  }
  auto& remaining = pending_[row.job_id];
  const auto& items = params["items"];
  for (size_t i = first; i < items.size(); ++i) {
    const auto& item = items[i];
    if (!item.contains("asset_id") || !item["asset_id"].is_string()) continue;
    const auto id = item["asset_id"].get<std::string>();
    if (remaining.insert(id).second) ++assets_[id].pending;
  }
}

void BulkTargets::release(const std::string& job) {
  auto it = pending_.find(job);
  if (it == pending_.end()) return;
  for (const auto& id : it->second) completed(id, {});
  pending_.erase(it);
}

void BulkTargets::completed(const metadata::BulkStep& step) {
  auto it = pending_.find(step.job);
  if (it != pending_.end() && it->second.erase(step.asset)) completed(step.asset, step.revision);
}

void BulkTargets::completed(const std::string& id, std::optional<std::uint64_t> revision) {
  auto it = assets_.find(id);
  if (it == assets_.end() || !it->second.pending) return;
  auto& asset = it->second;
  --asset.pending;
  if (!revision) return;
  if (!asset.first || asset.last + 1 != *revision) asset.first = *revision;
  asset.last = *revision;
}

bool BulkTargets::waiting(const std::string& id) const {
  auto it = assets_.find(id);
  return it != assets_.end() && it->second.pending;
}

void BulkTargets::follow(metadata::Batch& batch) const {
  auto it = assets_.find(batch.id);
  if (it == assets_.end()) return;
  const auto& asset = it->second;
  if (!asset.first || batch.revision < asset.first - 1 || batch.revision >= asset.last) return;
  // Only a contiguous chain of this window's own commits can bridge the
  // draft base. Service::apply still checks the actual last revision.
  batch.revision = asset.last - 1;
  batch.preceding_bulk_revision = asset.last;
}

namespace {
Result<BulkResult> execute(JobService& owner, const std::string& library, WindowBulk request,
                           std::stop_token stop, std::stop_token cancel, const Prepared& prepared,
                           const std::vector<std::string>& ids, const WindowOwner::Drive& drive) {
  return guarded<BulkResult>([&] {
    auto& cat = owner.catalog();
    require(cat.library().config().library_id == library);
    auto control = [&](std::string_view command, const std::string& id) {
      auto done = owner.control(command, id);
      if (!done) throw done.error();
    };
    auto record = [&](const std::string& id) {
      auto job = take(owner.store().get(id));
      require(job && job->type == "metadata.bulk");
      return *job;
    };
    const bool fresh = request.job.empty();
    const auto selection = request.ids;
    const auto skipped = request.skipped;
    const auto link = request.link;
    auto parts = std::move(request.additional);
    parts.insert(parts.begin(), std::move(request));
    if (parts.front().action == "purge" && !cancel.stop_requested()) {
      auto& purge = parts.front();
      require(purge.confirmed);
      if (!purge.ids.empty()) require(trash(cat.library().root(), purge.ids).bytes == purge.bytes);
    }
    if (fresh) {
      // Every field is validated and queued before the first write. An error
      // changes nothing, and a restart finds the fields that are still waiting.
      std::vector<contracts::JobSpec> specs;
      const auto group = Uuid::v4().to_string();
      for (auto& part : parts) {
        part.ids = selection;
        restrict_owners(part);
        auto spec = take(metadata::prepare_bulk(cat, parameters(part)));
        auto data = Json::parse(spec.params_json);
        // Private job parameters survive a restart. Public result rows stay unchanged.
        data["window_library"] = library;
        data["window_skipped"] = skipped;
        if (parts.size() > 1) data["window_group"] = group;
        spec.params_json = data.dump();
        spec.job_id = ids[specs.size()];
        spec.priority = jobs::interactive_priority;
        specs.push_back(std::move(spec));
      }
      if (link && !stop.stop_requested() && !cancel.stop_requested())
        take(metadata::Service(cat).execute(*link));
      for (size_t i = 0; i < parts.size(); ++i) parts[i].job = take(owner.enqueue(specs[i])).job_id;
    } else {
      for (const auto& part : parts) {
        auto job = record(part.job);
        auto data = Json::parse(job.params_json);
        require(data.at("window_library") == library && data.at("action") == part.action &&
                unpack(job, data).ids == part.ids && !contracts::job_terminal(job.state));
      }
    }
    if (prepared) {
      // Freezing a suggestion selection can omit assets with no proposals.
      auto first = record(parts.front().job);
      auto exact = unpack(first, Json::parse(first.params_json));
      for (size_t i = 1; i < parts.size(); ++i) {
        auto row = record(parts[i].job);
        exact.additional.push_back(unpack(row, Json::parse(row.params_json)));
      }
      prepared(BulkTargets(exact));
    }
    for (const auto& part : parts) {
      if (cancel.stop_requested() || stop.stop_requested()) break;
      auto job = record(part.job);
      // The user may have paused or cancelled a later part in Job Center.
      if (fresh && job.state != JobState::queued) break;
      if (job.state != JobState::queued)
        control(job.state == JobState::failed || job.state == JobState::resource_error ? "retry" : "resume", part.job);
      auto ran = drive(part.job, stop);
      if (!ran) throw ran.error();
      if (record(part.job).state != JobState::succeeded) break;
    }
    BulkResult result;
    std::map<std::string, Json> rows;
    std::set<std::string> remaining;
    for (const auto& part : parts) {
      auto job = record(part.job);
      // Shutdown preserves a resumable checkpoint. Explicit Cancel makes it terminal.
      if (cancel.stop_requested() && !contracts::job_terminal(job.state)) {
        // A failed job can only be queued again, and a queued one cancelled.
        if (job.state == JobState::failed) control("retry", part.job);
        control("cancel", part.job);
        job = record(part.job);
      }
      // The first unfinished field describes the whole edit.
      if (result.state.empty() || result.state == "succeeded") {
        result.state = contracts::job_state_name(job.state);
        if (job.error_json)
          if (auto problem = Json::parse(*job.error_json); problem.is_object())
            result.message_id = problem.value("message_id", "");
      }
      auto lines = checkpoint(job).value("rows", Json::array());
      for (auto& row : lines) {
        // One suggestion action reports several rows for an asset.
        if (parts.size() > 1) merge(rows, std::move(row));
        else result.rows.push_back(std::move(row));
      }
      auto left = unpack(job, Json::parse(job.params_json)).ids;
      remaining.insert(left.begin(), left.end());
    }
    for (auto& [_, row] : rows) result.rows.push_back(std::move(row));
    result.remaining.assign(remaining.begin(), remaining.end());
    for (const auto& id : skipped)
      result.rows.push_back({{"asset_id", id}, {"outcome", "skipped"}, {"message_id", "am.metadata.unwritten_changes"}});
    return result;
  });
}
}  // namespace

Result<BulkResult> run_bulk(WindowOwner& window, WindowBulk request, std::stop_token stop, std::stop_token cancel,
                            Prepared prepared) {
  BulkResult result;
  std::vector<std::string> ids;
  auto reserve = [&](const WindowBulk& part) {
    ids.push_back(request.job.empty() ? Uuid::v4().to_string() : part.job);
  };
  reserve(request);
  for (const auto& part : request.additional) reserve(part);
  auto done = window.edit(ids, [&](JobService& owner, std::stop_token closing,
                                   const WindowOwner::Drive& drive) -> Result<void> {
    std::stop_source combined;
    std::stop_callback shutdown(closing, [&] { combined.request_stop(); });
    std::stop_callback interrupt(stop, [&] { combined.request_stop(); });
    std::stop_callback abandon(cancel, [&] { combined.request_stop(); });
    auto ran = execute(owner, window.library_id(), std::move(request), combined.get_token(), cancel, prepared,
                       ids, drive);
    if (!ran) return ran.error();
    result = std::move(*ran);
    return {};
  });
  if (!done) return done.error();
  return result;
}
}  // namespace am::application
