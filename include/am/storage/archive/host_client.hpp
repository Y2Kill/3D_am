#pragma once
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

#include "am/foundation/result.hpp"

namespace am::archive {
struct HostLimits {
  std::uint64_t max_entries = 100000;                             // hypothesis, O-17; same as ZipLimits
  std::uint64_t max_name_bytes = 4096;                            // hypothesis, O-17
  std::uint64_t max_directory_bytes = 64ULL * 1024 * 1024;        // hypothesis, O-17
  std::uint64_t max_unpacked_bytes = 64ULL * 1024 * 1024 * 1024;  // hypothesis, O-17
  std::uint64_t max_entry_bytes = 64ULL * 1024 * 1024 * 1024;     // hypothesis, O-17
  double max_ratio = 200;                                         // hypothesis, O-17
  std::chrono::milliseconds max_seconds_per_container{3600000};   // hypothesis, O-17
  std::uint64_t memory_bytes = 2ULL * 1024 * 1024 * 1024;         // hypothesis, O-17
};
struct ArchiveEngine {
  unsigned protocol = 1;
  std::string engine, version, sha256;
};
struct HostEntry {
  std::uint32_t index = 0;
  std::string path, path_problem, method_name;
  std::optional<std::uint64_t> size, packed, mtime;
  std::optional<std::uint32_t> crc32;
  bool is_dir = false, encrypted = false, unsafe_path = false, path_invalid = false, is_link = false, is_special = false;
};
struct HostVolume {
  std::size_t index = 0;
  std::optional<std::uint64_t> size;
  bool used = false;
  std::optional<bool> first, last;
};
struct HostArchive {
  std::string format;
  bool solid = false;
  std::vector<HostEntry> entries;
  std::vector<HostVolume> volumes;
  std::size_t used_volumes = 0;
  std::size_t unused_volumes = 0;
  std::uint64_t tail_bytes = 0;
};
struct HostEntryResult {
  std::uint32_t index = 0;
  std::uint64_t bytes = 0;
  std::string result;
  std::optional<Error> problem;
};
struct HostExtractReport {
  std::vector<HostEntryResult> entries;
  bool success() const noexcept;
};
struct HostOptions {
  HostLimits limits;
  // Request-local test/fault injection. Not a plugin extension or a CLI option.
  std::filesystem::path executable;
  std::function<void(std::string_view)> debug_log;
  std::function<void(int)> on_process_delta;
  std::function<std::chrono::steady_clock::time_point()> clock;
};
// One process and one archive per client. Serialized calls; no engine headers
// or libraries in the client, including minimal builds.
class ArchiveHostClient {
 public:
  static Result<ArchiveHostClient> start(HostOptions = {}, std::stop_token = {});
  static Result<ArchiveEngine> engine(HostOptions = {}, std::stop_token = {});
  ArchiveHostClient(ArchiveHostClient&&) noexcept;
  ArchiveHostClient& operator=(ArchiveHostClient&&) noexcept;
  ~ArchiveHostClient();
  const ArchiveEngine& engine_info() const noexcept;
  const HostLimits& limits() const noexcept;
  const HostArchive& archive() const noexcept;
  Result<HostArchive> open(const std::vector<std::filesystem::path>& volumes, std::stop_token = {});
  // Sink receives untrusted bytes before the final CRC/size verdict. A caller
  // must not publish them until the corresponding entry has no problem.
  using Sink = std::function<Result<void>(std::uint32_t, std::span<const std::byte>)>;
  Result<HostExtractReport> extract(std::vector<std::uint32_t> indices, Sink, std::stop_token = {});
  void close() noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  explicit ArchiveHostClient(std::unique_ptr<Impl>);
};
}  // namespace am::archive
