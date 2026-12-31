#pragma once

#include <stop_token>
#include <string_view>

#include "am/processing/formats/stl_probe.hpp"
#include "am/processing/geometry/scene.hpp"

namespace am::geometry {
// Also available to the catalog and axis commands in builds without rendering.
// Declaration order is the preference order for automatic selection.
enum class ModelFormat { stl, ply, obj, three_mf, unsupported };
constexpr ModelFormat model_format(std::string_view type) noexcept {
  if (type == "stl" || type == "mesh.stl" || type == "mesh.stl.ascii" || type == "mesh.stl.binary")
    return ModelFormat::stl;
  if (type == "ply") return ModelFormat::ply;
  if (type == "obj" || type == "mesh.obj") return ModelFormat::obj;
  if (type == "3mf" || type == "project.3mf" || type == "mesh.3mf") return ModelFormat::three_mf;
  return ModelFormat::unsupported;
}

struct ModelLimits {
  // Hypotheses per view: parser scratch, mesh and indexing temporaries;
  // separately, the payload of the static GPU buffers.
  std::uint64_t working_bytes = 2ULL << 30;
  std::uint64_t buffer_bytes = 768ULL << 20;
  std::uint64_t source_bytes = UINT64_MAX;
};

Result<Mesh> read_model(std::string_view type, const formats::ReadFn& read,
                        std::optional<std::uint64_t> total_size, const ModelLimits& limits = {},
                        std::stop_token stop = {});
}  // namespace am::geometry
