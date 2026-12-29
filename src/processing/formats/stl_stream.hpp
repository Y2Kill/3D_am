#pragma once

#include <stop_token>

#include "am/processing/formats/stl_probe.hpp"

namespace am::formats::detail {
using Face = std::array<std::array<float, 3>, 3>;
inline constexpr std::size_t block_bytes = 64 * 1024;

// Both consumers use the same grammar, original bounds and facet order.
// Without a visitor the probe computes area and volume in constant space.
Result<StlStats> read_triangles(const ReadFn&, std::optional<std::uint64_t>, std::stop_token,
                                const std::function<void(const Face&)>&);
}  // namespace am::formats::detail
