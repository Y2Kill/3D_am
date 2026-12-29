#pragma once
#include "am/application/asset_service.hpp"
#include "am/jobs/executor.hpp"
#include "am/services/catalog/indexer.hpp"
#include "am/services/backup/backup.hpp"
#include "am/services/export/run.hpp"

namespace am::metadata { struct BulkStep; }
namespace am::import { struct RunHooks; }
namespace am::application {
struct JobServiceOptions {
  jobs::Profile profile = jobs::Profile::balanced;
  std::optional<unsigned> parallel_jobs;
  std::optional<jobs::ResourceLimits> limits;
  // Hypotheses, matching ExecutorOptions; tests may use zero reporting/retry intervals.
  std::chrono::milliseconds report_interval{250}, retry_interval{30000};
  int auto_retries = 3;
  std::function<void(const jobs::JobEvent&)> on_event;
  // Request-local backup clocks/hooks for deterministic jobs and schedule tests.
  backup::BackupOptions backup;
  exporting::RunHooks export_hooks;
  bool poll_backup_schedule = true;
  std::optional<commit::FaultHooks> file_test_hooks{};
  std::function<void(std::string_view,std::size_t)> bulk_hook{};
  std::function<void(const metadata::BulkStep&)> bulk_step{};
  bool notify_enqueue = false;
  jobs::Admission admit{};
  std::function<void(std::stop_token)> before_probe{}, before_import{};
  std::function<void(import::RunHooks&)> configure_import_run{};
  std::function<void(std::size_t, std::stop_token)> rebuild_progress{};
};
class JobService {
 public:
  static Result<JobService> open(const std::filesystem::path&, const JobServiceOptions& = {}, library::OpenOptions = {},
                                 am::catalog::IndexerHooks = {});
  JobService(JobService&&) noexcept;
  JobService& operator=(JobService&&) noexcept;
  ~JobService();
  JobService(const JobService&) = delete;
  JobService& operator=(const JobService&) = delete;
  Result<contracts::JobRecord> enqueue(const contracts::JobSpec&);
  Result<jobs::RunSummary> run(std::stop_token = {}, jobs::RunMode = jobs::RunMode::keep_session,
                               std::string_view root_job = {});
  void wake() noexcept;
  Result<void> control(std::string_view command, std::string_view id);
  Result<void> answer(std::string_view id, std::string_view option);
  Result<void> move(std::string_view id, std::optional<std::string_view> before);
  contracts::IJobStore& store() noexcept;
  am::catalog::Catalog& catalog() noexcept;
  std::vector<Error> diagnostics() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  explicit JobService(std::unique_ptr<Impl>);
};
// Like LibraryLogOutcome, the encoded JSON preserves arbitrary numeric lexemes
// accepted by IJobStore. value/records support the text and future GUI presenters.
struct JobCommandOutcome {
  Json value = Json::object();
  std::string json;
  std::vector<contracts::JobRecord> records;
  std::vector<Error> diagnostics;
  ExitCode status = ExitCode::success;
};
Result<JobCommandOutcome> list_jobs(const std::filesystem::path&, const contracts::JobFilter& = {}, bool all = false);
Result<JobCommandOutcome> show_job(const std::filesystem::path&, std::string_view id);
Result<JobCommandOutcome> run_jobs(const std::filesystem::path&, const JobServiceOptions& = {}, std::stop_token = {});
Result<JobCommandOutcome> control_jobs(const std::filesystem::path&, std::string_view, const std::vector<std::string>&);
Result<JobCommandOutcome> answer_job(const std::filesystem::path&, std::string_view id, std::string_view option);
Result<JobCommandOutcome> move_job(const std::filesystem::path&, std::string_view id,
                                   std::optional<std::string_view> before);
Result<JobCommandOutcome> enqueue_verify(const std::filesystem::path&, bool full = false, bool include_trash = true);
Result<JobCommandOutcome> enqueue_probe(const std::filesystem::path&, std::uint64_t steps, bool ask,
                                        const std::optional<std::string>& failure = {});
Result<JobCommandOutcome> inspect_media(const std::filesystem::path&);
}  // namespace am::application
