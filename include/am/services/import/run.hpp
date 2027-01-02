#pragma once
#include <chrono>
#include "am/jobs/executor.hpp"
#include "am/services/catalog/indexer.hpp"
#include "am/services/import/plan_view.hpp"
#include "am/services/import/scan.hpp"

namespace am::import {
struct RunHooks {
  // Per-registration tests/fault injection, not plugin extension points.
  paths::NodeDataHook node_data;
  std::function<void(const std::filesystem::path&)> on_open;
  std::function<void(repository::CreateRequest&)> before_attempt;
  std::function<Result<void>(std::string_view)> after_created;
  std::function<std::chrono::steady_clock::time_point()> archive_clock;
  std::function<Result<void>(const std::filesystem::path&, std::size_t)> before_archive_read;
  archive::HostOptions archive_host;
  std::function<Result<std::uint64_t>(const std::filesystem::path&)> archive_space;
  std::function<void(std::uint64_t)> on_archive_temporary;
  std::function<void()> on_plan_parsed;
  std::function<void(const Error&)> on_create_error;
  std::function<bool(const std::filesystem::path&)> root_available;
  std::function<Result<void>(const std::filesystem::path&)> before_source_read;
  // Hypotheses for checking a disconnected source and ending automatic checks.
  std::chrono::milliseconds source_interval{2000}, source_maximum{120000};
};
struct QueuedRun {
  std::string job_id, plan_sha256;
  bool reused = false;
};
Result<QueuedRun> enqueue_run(catalog::Catalog&, const std::filesystem::path& plan);
class CheckedRun {
  PlanView plan_;
  std::filesystem::path file_;
  std::string sha_;
  CheckedRun(PlanView view,std::filesystem::path file,std::string sha)
      : plan_(std::move(view)),file_(std::move(file)),sha_(std::move(sha)) {}
  friend Result<CheckedRun> validate_run_plan(const std::filesystem::path&,const std::filesystem::path&);
  friend Result<QueuedRun> enqueue_run(catalog::Catalog&,const CheckedRun&);
};
Result<QueuedRun> enqueue_run(catalog::Catalog&,const CheckedRun&);
Result<std::map<std::string, std::string>> job_source_names(const ImportPlan&);
// Display names for queued children, before they have an index entry.
// Reads the matching plan only, never the source Assets.
Result<std::map<std::string, std::string>> job_source_names(const std::filesystem::path& plan, std::string_view sha);
// Returns one row per candidate, including candidates without a child job.
Result<PlanJson> run_summary(catalog::Catalog&, const QueuedRun&);
Result<void> register_import_jobs(jobs::HandlerRegistry&, catalog::Catalog&, std::string device, RunHooks = {});
// Validates the plan and overlap before opening a writable library.
Result<CheckedRun> validate_run_plan(const std::filesystem::path& plan, const std::filesystem::path& library);
}  // namespace am::import
