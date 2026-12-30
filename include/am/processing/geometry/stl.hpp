#pragma once

#include "am/processing/geometry/model.hpp"

namespace am::geometry {
Result<Mesh> read_stl(const formats::ReadFn& read, std::optional<std::uint64_t> total_size,
                      const ModelLimits& limits = {}, std::stop_token stop = {});
}  // namespace am::geometry
