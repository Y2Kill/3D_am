#pragma once
#include <cstdint>

namespace am::asset_zip::detail {
// Conservative raw Deflate bound for windowBits=15, memLevel=8. Reserve
// 1/256 for expansion (including sync boundaries at >= 256 KiB) and a tail.
// Native zng_deflateBound returns a 32-bit unsigned long on Windows.
constexpr std::uint64_t deflate_bound(std::uint64_t size) noexcept {
  const auto overhead = (size >> 8) + 32;
  return size > UINT64_MAX - overhead ? UINT64_MAX : size + overhead;
}
}  // namespace am::asset_zip::detail
