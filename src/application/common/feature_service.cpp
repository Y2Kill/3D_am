#include "am/application/feature_service.hpp"
namespace am::application {
namespace {
template <class T>
T take(Result<T> r) {
  if (!r) throw r.error();
  return std::move(*r);
}
}  // namespace
Result<AssetOutcome> features_library(const std::filesystem::path& path, bool build,
                                      const match::FeatureOptions& options, const JobServiceOptions& execution) {
  try {
    AssetOutcome out;
    if (!build) {
      library::OpenOptions opening;
      opening.mode = library::Mode::read_only;
      auto lib = take(library::Library::open(path, opening));
      out.value = Json(take(match::feature_status(lib)));
      return out;
    }
    if (!image::available())
      return Error::make(Errc::unsupported, "Image decoder unavailable").id("am.features.unsupported_build");
    auto service = take(JobService::open(path, execution));
    contracts::JobSpec spec;
    spec.type = "features.build";
    spec.params_json = Json{{"assets", options.assets},
                            {"max_image_bytes", options.limits.max_bytes},
                            {"max_image_pixels", options.limits.max_pixels},
                            {"retry_failed", options.retry_failed}}
                           .dump();
    const auto submitted = take(service.enqueue(spec));
    take(service.run(options.stop));
    const auto result = take(service.store().get(submitted.job_id));
    out.value = {{"job_id", submitted.job_id},
                 {"state", result ? contracts::job_state_name(result->state) : "unknown"}};
    if (result && result->result_json) out.value["result"] = Json::parse(*result->result_json);
    if (result && result->error_json) out.value["error"] = Json::parse(*result->error_json);
    if (!result || result->state != contracts::JobState::succeeded)
      out.status = options.stop.stop_requested() ? ExitCode::partial : ExitCode::operation_failed;
    out.diagnostics = service.diagnostics();
    return out;
  } catch (const Error& e) {
    return e;
  } catch (...) {
    return Error::make(Errc::io_error, "Feature command failed").id("am.features.failed");
  }
}
}  // namespace am::application
