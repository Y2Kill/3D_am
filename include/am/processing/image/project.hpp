#pragma once

#include <functional>
#include <string_view>
#include "am/processing/image/thumbnail.hpp"

namespace am::image {
enum class Project { none, lychee, blender, gcode, three_mf };
constexpr Project project_type(std::string_view type) {
  if (type == "lys" || type == "slice.lys") return Project::lychee;
  if (type == "blend" || type == "blend1" || type == "project.blend") return Project::blender;
  if (type == "gcode" || type == "slice.gcode") return Project::gcode;
  if (type == "3mf" || type == "project.3mf" || type == "mesh.3mf") return Project::three_mf;
  return Project::none;
}

// Execution hypotheses for untrusted previews. Limit source, decoded work and
// retained candidates separately, including false starts in a binary stream.
struct PictureLimits {
  static constexpr std::uint64_t manual = 2ULL << 30, automatic = 512ULL << 20,
      package = 512ULL << 20, card_package = 128ULL << 20, inflated = 512ULL << 20;
  static constexpr std::size_t block = 65536, line = 65536, chunks = 65536,
      candidates = 32, encoded = 16 << 20, total = 64 << 20, projects = 8;
  static constexpr std::uint64_t pixels = 16000000;
};
using PictureStream = std::function<Result<std::size_t>(std::span<std::uint8_t>)>;
// A missing picture or an unsupported variant is a normal Reduced::reason.
// The caller verifies the complete outer stream before publishing any result.
Result<Reduced> project_picture(Project, const PictureStream&, Limits, std::stop_token = {});
Result<Reduced> encoded_picture(std::span<const std::uint8_t>, Limits, std::stop_token);
Result<Raster> fit_picture(const Raster&, int edge, std::stop_token);
}  // namespace am::image
