#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace am::geometry {
using Position = std::array<float, 3>;

struct Bounds {
  Position min{}, max{};
  double extent(std::size_t axis) const noexcept { return double(max[axis]) - min[axis]; }
  double center(std::size_t axis) const noexcept { return (double(min[axis]) + max[axis]) * 0.5; }
};

struct Mesh {
  Bounds bounds;                    // File coordinates, before centering.
  std::vector<Position> positions;   // Relative to bounds.center(), ready for upload.
  std::vector<std::uint32_t> indices;
  std::size_t triangles() const noexcept { return indices.size() / 3; }
};

// Right-handed, Z up. Angles in radians, pan in the camera plane.
struct Camera {
  double azimuth = 0, elevation = 0, zoom = 1;
  std::array<double, 2> pan{};
};

struct DirectionalLight {
  Position direction;  // Toward the source in camera space.
  std::array<float, 3> color;
};
}  // namespace am::geometry
