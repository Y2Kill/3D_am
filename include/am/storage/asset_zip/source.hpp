#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>
#include "am/foundation/result.hpp"

namespace am::paths { struct FileIdentity; }
namespace am::asset_zip {
class RandomAccessSource {
 public:
  virtual ~RandomAccessSource() = default;
  virtual std::uint64_t size() const noexcept = 0;
  // File sources capture both size and modification time from their handle at open.
  virtual std::optional<std::int64_t> file_mtime_ns() const noexcept { return {}; }
  // May return a short read; 0 is EOF. Never writes outside the supplied span.
  virtual Result<std::size_t> read_at(std::uint64_t offset, std::span<std::byte> output) const = 0;
};
// Owns its bytes. Concurrent reads are safe; the buffer is not mutable via API.
Result<std::shared_ptr<const RandomAccessSource>> memory_source(std::vector<std::byte> bytes);
// Read-only, shared-read file; cached initial size. Uses native long paths.
Result<std::shared_ptr<const RandomAccessSource>> file_source(const std::filesystem::path& path);
// Allows an open reader to keep the old file alive across atomic replacement.
Result<std::shared_ptr<const RandomAccessSource>> file_source(const std::filesystem::path& path, bool share_delete);
// Capture identity from the very handle used for the reads, including malformed archives.
Result<std::shared_ptr<const RandomAccessSource>> file_source(const std::filesystem::path&, bool share_delete,
                                                              paths::FileIdentity&);
// For source trees selected for import. Reject links during the entire walk.
Result<std::shared_ptr<const RandomAccessSource>> import_source(const std::filesystem::path&, bool share_delete=false);
}  // namespace am::asset_zip
