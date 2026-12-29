#include "am/processing/geometry/camera.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace am::geometry {
namespace {
constexpr double pi = std::numbers::pi;
// Hypotheses: margin around the bounding sphere and useful range relative to Fit.
constexpr double fill = 0.90, minimum = 0.05, maximum = 256;
}
Camera preset(View view) {
  Camera result;
  if (view == View::side) result.azimuth = pi / 2;
  if (view == View::top) result.elevation = pi / 2;
  if (view == View::isometric) {
    result.azimuth = pi / 4;
    result.elevation = std::asin(1 / std::sqrt(3.0));
  }
  return result;
}
void orbit(Camera& c, double horizontal, double vertical) {
  c.azimuth = std::remainder(c.azimuth + horizontal, 2 * pi);
  c.elevation = std::remainder(c.elevation + vertical, 2 * pi);
}
void shift(Camera& c, double x, double y) {
  // Keep part of the projected bounding sphere reachable even after a long drag.
  const double limit = 0.4 + 0.25 * fill * c.zoom;
  c.pan[0] = std::clamp(c.pan[0] + x, -limit, limit);
  c.pan[1] = std::clamp(c.pan[1] + y, -limit, limit);
}
void magnify(Camera& c, double factor, double x, double y) {
  const double old = c.zoom;
  c.zoom = std::clamp(old * factor, minimum, maximum);
  const double delta = 1 - c.zoom / old;
  shift(c, (x - c.pan[0]) * delta, (y - c.pan[1]) * delta);
}
Projection project(const Camera& c, const Bounds& b, double width, double height, UpAxis axis) {
  const auto ca = std::cos(c.azimuth), sa = std::sin(c.azimuth);
  const auto ce = std::cos(c.elevation), se = std::sin(c.elevation);
  const auto d = std::hypot(b.extent(0), b.extent(1), b.extent(2));
  width = std::max(1., width);
  height = std::max(1., height);
  const auto side = 2 * std::min(width, height);
  const auto span = side * fill * c.zoom;
  // Analytic axes remain continuous at both poles, including a top view.
  // dot(v, R * vertex) == dot(transpose(R) * v, vertex). Keep the mesh
  // and the bounds in file coordinates, including during free orbit.
  const auto basis = [axis](Position v) -> Position {
    const auto [x,y,z] = v;
    switch (axis) {
      case UpAxis::z: return v;
      case UpAxis::y: return {x,z,-y};
      case UpAxis::x: return {z,y,-x};
      case UpAxis::neg_z: return {-x,y,-z};
      case UpAxis::neg_y: return {-x,-z,-y};
      case UpAxis::neg_x: return {-z,y,x};
    }
    return v;
  };
  return {basis({float(ca), float(sa), 0}), basis({float(-sa * se), float(ca * se), float(ce)}),
          basis({float(sa * ce), float(-ca * ce), float(se)}), d > 0 ? d : 1.,
          {span / width, span / height}, {c.pan[0] * side / width, -c.pan[1] * side / height}};
}
}  // namespace am::geometry
