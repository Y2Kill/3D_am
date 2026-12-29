#pragma once
#include "am/services/import/run.hpp"
#include "am/services/import/zip_support.hpp"
#include "am/storage/archive/input_archive.hpp"

namespace am::import {
// Attempt-local IDs and shared archive budgets never enter durable job parameters.
struct ZipExecution {
  // Destroy handles/files before their enclosing attempt directory.
  std::shared_ptr<TempArea> temp;
  std::vector<std::size_t> archives;
  std::map<std::size_t, PlanJson> ids;
  std::map<std::size_t, PlanProblem> failed;
  std::map<std::size_t, std::shared_ptr<archive::ZipInputSnapshot>> snapshots;
  std::shared_ptr<archive::ZipInputJob> job;
  std::map<std::size_t,std::shared_ptr<archive::ArchiveTempFile>> host_files;
  std::map<std::size_t,std::map<std::size_t,std::string>> volume_hashes;
  std::map<std::size_t,std::string> archive_hashes;
  archive::HostOptions host_options;
  archive::ArchiveSpace space;
};
PlanEntry archive_node_decision(const PlanCandidate&, std::size_t node);
PlanEntry archive_entry_decision(const PlanView&, const PlanCandidate&, std::size_t entry);
ZipExecution zip_execution(const PlanView&, const PlanCandidate&, const RunHooks&, std::stop_token,
                           const std::filesystem::path& library);
Result<void> prepare_zip_execution(ZipExecution&, const PlanView&, const PlanCandidate&, std::stop_token);
void append_zip_execution(ZipExecution&, const PlanView&, const PlanCandidate&, const PlanJson& params,
                         PlanJson& input, repository::AddFiles&, paths::ZipPathMapper&,
                         const std::map<std::size_t, std::string>& prefixes);
} // namespace am::import
