#pragma once
#include "am/storage/archive/host_input.hpp"

namespace am::archive {
struct InputArchiveEntry : ZipInputEntry {
  std::string method_name;
  bool compressed_size_known=true, crc32_known=true;
  std::optional<Error> read_problem;
};
// Backend-neutral input reader. The SDK is confined to the child process.
class InputArchive {
 public:
  static Result<InputArchive> open(std::vector<std::filesystem::path>,std::shared_ptr<ZipInputJob>,
                                  HostOptions = {},std::stop_token = {});
  const std::vector<InputArchiveEntry>& entries() const noexcept;
  const std::string& container() const noexcept;
  bool host() const noexcept;
  const asset_zip::ArchiveSummary& summary() const noexcept;
  const HostArchive* host_summary() const noexcept;
  // Retain exactly the used prefix from this opening, without reopening or reading.
  Result<void> narrow_to_used(std::size_t);
  const std::filesystem::path& label() const noexcept;
  const std::filesystem::path& physical_path() const noexcept;
  bool temporary() const noexcept;
  std::uint64_t size() const noexcept;
  bool multiple() const noexcept;
  std::vector<ZipInputIdentity> identity() const;
  Result<std::string> sha256(std::stop_token = {}) const;
  Result<std::map<std::size_t,std::string>> volume_hashes(std::stop_token = {}) const;
  // Host samples are extracted in one ordered call; ordinary records are never sampled.
  Result<void> prepare_samples(std::stop_token = {});
  Result<std::vector<std::byte>> sample(std::size_t,std::size_t) const;
  // Existing ZIP stream, sharing this opening and its job. Host archives refuse it.
  Result<ZipInputStream> open_entry(std::size_t index,bool sha256 = false) const;
  // Verified extraction to a caller sink, without materialization. Bytes remain
  // untrusted until the corresponding entry result has no problem.
  Result<HostExtractReport> read_entries(std::vector<std::uint32_t>, ArchiveHostClient::Sink, std::stop_token = {});
  Result<InputArchive> open_nested(std::size_t,const std::filesystem::path&,std::stop_token = {},
                                   std::string_view expected_container = {}) const;
  Result<ArchiveFiles> materialize(std::vector<std::uint32_t>,const std::filesystem::path&,
                                  ArchiveSpace = {},std::stop_token = {});
  std::shared_ptr<ArchiveTempFile> temporary_file(std::size_t) const;
 private:
  struct Impl;
  std::shared_ptr<Impl> impl_;
  explicit InputArchive(std::shared_ptr<Impl>);
};
} // namespace am::archive
