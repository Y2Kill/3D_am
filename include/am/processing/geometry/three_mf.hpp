#pragma once

#include <functional>
#include "am/processing/image/project.hpp"
#include <span>
#include "am/processing/geometry/model.hpp"

namespace am::geometry {
// Each call opens a new stream by ASCII-folded, package-relative part name.
// A missing part returns not_found. A successful zero-byte read verifies EOF.
using PartStream = std::function<Result<std::size_t>(std::span<std::uint8_t>)>;
using OpenPart = std::function<Result<PartStream>(std::string_view)>;

Result<image::Reduced> picture_3mf(const OpenPart&, std::span<const std::string_view> names,
                                    image::Limits, std::stop_token);
Result<Mesh> read_3mf(const OpenPart& open, const ModelLimits& limits = {}, std::stop_token stop = {});
}  // namespace am::geometry
