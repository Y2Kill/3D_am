#pragma once
#include <array>
#include "am/processing/geometry/scene.hpp"

namespace am::geometry {
enum class View { front, side, top, isometric };
enum class UpAxis { z, y, x, neg_z, neg_y, neg_x };
Camera preset(View);
void orbit(Camera&, double horizontal, double vertical);
// Screen coordinates relative to the viewport center in units of its short side, Y down.
void shift(Camera&, double x, double y);
void magnify(Camera&, double factor, double x = 0, double y = 0);
struct Projection {
  Position right, up, toward;
  double diameter;
  std::array<double, 2> scale, offset;
};
Projection project(const Camera&, const Bounds&, double width, double height, UpAxis = UpAxis::z);
}  // namespace am::geometry
