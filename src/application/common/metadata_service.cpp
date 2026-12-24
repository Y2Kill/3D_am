#include "am/application/metadata_service.hpp"

#include <algorithm>

#include "am/application/window_owner.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/catalog/indexer.hpp"
#include "am/services/metadata/bulk.hpp"

namespace am::application {
namespace {
Result<metadata::Json> apply_metadata(catalog::Catalog& cat, const metadata::Request& request,
                                      metadata::Json* current) {
  if (request.group == "suggestion" && request.action == "dismiss") {
    if (!request.args.contains("snapshots") || !request.args.at("snapshots").is_array())
      return Error::make(Errc::invalid_argument, "Expected snapshots").id("am.metadata.invalid_argument");
    auto done = metadata::dismiss_suggestions(cat, request.id, request.args.at("snapshots"));
    if (!done) return done.error();
    return metadata::Json::object();
  }
  return metadata::Service(cat).execute(request, current);
}
}  // namespace

Result<void> edit_metadata(WindowOwner& window, const metadata::Request& request) {
  return window.write([&](catalog::Catalog& cat) -> Result<void> {
    auto edited = apply_metadata(cat, request, nullptr);
    if (!edited) return edited.error();
    return {};
  });
}

Result<metadata::Json> edit_metadata(const std::filesystem::path& root, const metadata::Request& request,
                                     metadata::Json* current, std::string_view expected_library) {
  library::OpenOptions options;
  if (!expected_library.empty()) {
    options.before_write = [expected_library](library::Library& lib) -> Result<void> {
      if (lib.config().library_id != expected_library)
        return Error::make(Errc::conflict, "Library changed").id("am.library.config_invalid");
      return {};
    };
  }
  if (request.action == "list" || request.action == "dict-list" || request.action == "tree-list")
    options.mode = library::Mode::read_only;
  auto catalog = catalog::Catalog::open(root, options);
  if (!catalog) return catalog.error();
  if (!expected_library.empty() && catalog->library().config().library_id != expected_library)
    return Error::make(Errc::conflict, "Library changed").id("am.library.config_invalid");
  return apply_metadata(*catalog, request, current);
}

Result<void> update_library_formats(const std::filesystem::path& root, std::string_view expected_library) {
  return catalog::update_formats(root, expected_library);
}

Result<metadata::Json> bulk_metadata(const std::filesystem::path& root, metadata::Json input, std::stop_token stop) {
  using J = metadata::Json;
  try {
    const auto action = input.at("action").get<std::string>();
    if (action == "suggestion.list" || input.value("dry_run", false)) {
      library::OpenOptions opts;
      opts.mode = library::Mode::read_only;
      auto c = catalog::Catalog::open(root, opts);
      if (!c) return c.error();
      if (input.value("dry_run", false)) return metadata::plan_bulk(*c, std::move(input), stop);
      return metadata::suggestions(*c, input.at("ids").at(0).get<std::string>());
    }
    if (action == "purge" && !input.value("yes", false))
      return Error::make(Errc::invalid_argument, "Confirmation required").id("am.cli.purge_confirmation_required");
    JobServiceOptions opts;
    opts.poll_backup_schedule = false;
    auto service = JobService::open(root, opts);
    if (!service) return service.error();
    if (action == "purge" && input.value("all", false)) {
      std::vector<std::string> ids;
      const auto trash = paths::native(root / "trash");
      if (std::filesystem::exists(trash))
        for (const auto& e : std::filesystem::directory_iterator(trash)) {
          if (e.is_symlink() || !e.is_regular_file() || e.path().extension() != ".zip") continue;
          auto name = e.path().stem().u8string();
          std::string id(name.begin(), name.end());
          auto uuid = Uuid::parse_canonical(id);
          if (uuid && uuid->version() == 4 && (uuid->bytes()[8] & 0xc0) == 0x80) ids.push_back(id);
        }
      std::sort(ids.begin(), ids.end());
      input["ids"] = ids;
    }
    bool queued = input.value("enqueue", false);
    auto spec = metadata::prepare_bulk(service->catalog(), std::move(input));
    if (!spec) return spec.error();
    auto job = service->enqueue(*spec);
    if (!job) return job.error();
    J common = {{"format", "am-metadata-bulk-result"},
                {"version", 1},
                {"library_id", service->catalog().library().config().library_id},
                {"job_id", job->job_id},
                {"action", action}};
    J summary = common;
    summary["type"] = "summary";
    summary["outcome"] = "queued";
    summary["exit_code"] = 0;
    J lines = J::array();
    if (!queued) {
      auto ran = service->run(stop, jobs::RunMode::keep_session, job->job_id);
      if (!ran) return ran.error();
      auto record = service->store().get(job->job_id);
      if (!record) return record.error();
      if (!*record) return Error::make(Errc::not_found, "Job not found").id("am.metadata.invalid_argument");
      const auto& rec = **record;
      J result = J::parse(rec.result_json.value_or("{}"));
      if (result.contains("checkpoint")) result = J(result.at("checkpoint"));
      if (result.contains("rows"))
        for (auto& r : result.at("rows")) {
          r.update(common);
          lines.push_back(std::move(r));
        }
      summary["outcome"] = result.value("outcome", std::string(contracts::job_state_name(rec.state)));
      summary["exit_code"] = result.value("exit_code", rec.state == contracts::JobState::failed ? 4 : 3);
      summary["remaining"] = (result.contains("total") ? result.at("total").get<size_t>()
                                                       : J::parse(job->params_json).at("items").size()) -
                             result.value("next", size_t{0});
      summary["count"] = lines.size();
    }
    lines.push_back(summary);
    return lines;
  } catch (const std::filesystem::filesystem_error& e) {
    return Error::make(Errc::io_error, e.what()).id("am.catalog.error");
  } catch (const std::exception& e) {
    return Error::make(Errc::invalid_argument, e.what()).id("am.metadata.invalid_argument");
  }
}
}  // namespace am::application
