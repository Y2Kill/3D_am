#pragma once

#include "am/processing/geometry/model.hpp"

namespace am::geometry::detail {
Result<Mesh> read_obj(const formats::ReadFn&, std::optional<std::uint64_t>, const ModelLimits&, std::stop_token);
}  // namespace am::geometry::detail
