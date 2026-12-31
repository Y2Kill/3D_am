#pragma once

#include <functional>
#include <span>
#include "am/processing/geometry/model.hpp"

namespace am::geometry {
// Each call opens a new stream by ASCII-folded, package-relative part name.
// A missing part returns not_found. A successful zero-byte read verifies EOF.
using PartStream = std::function<Result<std::size_t>(std::span<std::uint8_t>)>;
using OpenPart = std::function<Result<PartStream>(std::string_view)>;

Result<Mesh> read_3mf(const OpenPart& open, const ModelLimits& limits = {}, std::stop_token stop = {});
}  // namespace am::geometry
