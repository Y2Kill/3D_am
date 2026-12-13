#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "am/foundation/result.hpp"

namespace am::image {
inline constexpr int algorithm_version = 1;
struct Limits {
  // Hypotheses; callers may override both before decoding.
  std::uint64_t max_bytes = 64ULL * 1024 * 1024, max_pixels = 100000000;
};
struct Features {
  bool recognized = false;
  std::string status = "unsupported";
  int w = 0, h = 0;
  std::uint64_t phash = 0, dhash = 0;
};
bool available() noexcept;
bool recognizes(std::span<const std::byte>) noexcept;
Result<Features> decode(std::span<const std::byte>, Limits = {});
// Hash already decoded pixels, also available in dependency-free builds.
Result<Features> hash_rgba(std::span<const std::byte>, int width, int height);
class Stream {
 public:
  explicit Stream(Limits limits = {}) : limits_(limits) {}
  Result<void> write(std::span<const std::byte>);
  Result<Features> finish();

 private:
  Limits limits_;
  std::vector<std::byte> bytes_;
  bool classified_ = false, recognized_ = false, oversized_ = false;
};
}  // namespace am::image
