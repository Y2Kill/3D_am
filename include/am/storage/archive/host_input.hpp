#pragma once
#include <map>
#include "am/storage/archive/host_client.hpp"
#include "am/storage/archive/zip_input.hpp"

namespace am::archive {
struct HostInputEntry {
  HostEntry info;
  std::string path, raw_path, name_encoding, path_problem;
  bool encoding_exact = true;
  std::optional<Error> problem;
};
// Owns one numeric temporary file; no archive name is ever a filesystem path.
class ArchiveTempFile {
 public:
  static Result<std::shared_ptr<ArchiveTempFile>> create(const std::filesystem::path& directory,
      std::uint32_t index,std::shared_ptr<ZipInputJob>);
  ~ArchiveTempFile();
  Result<void> write(std::span<const std::byte>);
  Result<void> finish();
  const std::filesystem::path& path() const noexcept;
  std::uint64_t size() const noexcept;
  const std::string& sha256() const noexcept;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  explicit ArchiveTempFile(std::unique_ptr<Impl>);
};
class HostInput {
 public:
  static Result<HostInput> open(std::vector<std::filesystem::path>,std::shared_ptr<ZipInputJob>,
      HostOptions = {},std::stop_token = {});
  HostInput(HostInput&&) noexcept;
  HostInput& operator=(HostInput&&) noexcept;
  ~HostInput();
  const HostArchive& summary() const noexcept;
  std::span<const HostInputEntry> entries() const noexcept;
  const std::vector<std::filesystem::path>& volumes() const noexcept;
  Result<HostExtractReport> extract(std::vector<std::uint32_t>,ArchiveHostClient::Sink,std::stop_token = {});
  Result<std::map<std::uint32_t,std::vector<std::byte>>> samples(std::vector<std::uint32_t>,std::size_t,
      std::stop_token = {});
  // Reads source volumes, never SDK streams. Unused trailing volumes have no digest.
  Result<std::map<std::size_t,std::string>> volume_hashes(std::stop_token = {}) const;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  explicit HostInput(std::unique_ptr<Impl>);
};
Result<std::string> hash_archive_file(const std::filesystem::path&,std::stop_token = {},
    std::function<Result<void>()> check = {});
using ArchiveSpace = std::function<Result<std::uint64_t>(const std::filesystem::path&)>;
struct ArchiveFiles {
  std::map<std::uint32_t,std::shared_ptr<ArchiveTempFile>> files;
  HostExtractReport report;
};
Result<ArchiveFiles> materialize_host_entries(HostInput&,std::vector<std::uint32_t>,
    const std::filesystem::path&,std::shared_ptr<ZipInputJob>,ArchiveSpace = {},std::stop_token = {});
Result<std::shared_ptr<ArchiveTempFile>> materialize_zip_entry(const ZipInput&,std::uint32_t,
    const std::filesystem::path&,std::shared_ptr<ZipInputJob>,std::stop_token = {});
} // namespace am::archive
