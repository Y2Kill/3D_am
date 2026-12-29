#pragma once

#include <cstdint>
#include <optional>
#include <stop_token>

#include "am/processing/formats/stl_probe.hpp"
#include "am/processing/geometry/scene.hpp"

namespace am::geometry {
struct ModelLimits {
  // Hypotheses per view: parser scratch, mesh and indexing temporaries;
  // separately, the payload of the static GPU buffers.
  std::uint64_t working_bytes = 2ULL << 30;
  std::uint64_t buffer_bytes = 768ULL << 20;
  std::uint64_t source_bytes = UINT64_MAX;
};

Result<Mesh> read_stl(const formats::ReadFn& read, std::optional<std::uint64_t> total_size,
                      const ModelLimits& limits = {}, std::stop_token stop = {});
}  // namespace am::geometry
