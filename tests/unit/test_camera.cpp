#include <gtest/gtest.h>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include "am/processing/geometry/camera.hpp"

namespace {
using namespace am::geometry;
TEST(ModelCamera, FileUpIsVerticalAndOrbitPreservesHandedness) {
  RecordProperty("req","K-15|K-66");
  const std::array axes{UpAxis::z,UpAxis::y,UpAxis::x,UpAxis::neg_z,UpAxis::neg_y,UpAxis::neg_x};
  const Bounds b{{-5,-7,-1},{5,7,1}};
  for (std::size_t i = 0; i < axes.size(); ++i) {
    auto c = preset(View::front);
    auto p = project(c,b,320,200,axes[i]);
    Position up{};
    up[2-i%3] = i < 3 ? 1.f : -1.f;
    EXPECT_EQ(p.up,up);
    orbit(c,.37,-.21);
    const auto q = project(c,b,320,200,axes[i]);
    EXPECT_NE(q.up,p.up);
    EXPECT_EQ(q.diameter,p.diameter);
    for (std::size_t j = 0; j < 3; ++j) {
      const auto a = (j+1)%3, d = (j+2)%3;
      EXPECT_NEAR(q.right[a]*q.up[d]-q.right[d]*q.up[a],q.toward[j],1e-6);
    }
  }
}
TEST(ModelCamera, FitShapesAndPresets) {
  RecordProperty("req", "ADR-0057");
  for (const auto& b : {Bounds{}, Bounds{{0,0,0}, {5,3,0}}, Bounds{{-5,-7,0}, {5,7,3}}}) {
    for (auto view : {View::front, View::side, View::top, View::isometric}) {
      auto c = preset(view);
      auto p = project(c, b, 100, 400);
      ASSERT_GT(p.diameter, 0);
      EXPECT_EQ(p.scale[0], 4 * p.scale[1]);
      for (int corner = 0; corner < 8; ++corner) {
        double x = 0, y = 0;
        for (unsigned i = 0; i < 3; ++i) {
          const double v = ((corner >> i) & 1 ? b.max[i] : b.min[i]) - b.center(i);
          x += v * p.right[i];
          y += v * p.up[i];
        }
        EXPECT_LT(std::abs(x * p.scale[0] / p.diameter), 1);
        EXPECT_LT(std::abs(y * p.scale[1] / p.diameter), 1);
      }
    }
  }
  EXPECT_EQ(project(preset(View::front), {}, 1, 1).up[2], 1);
  EXPECT_EQ(project(preset(View::side), {}, 1, 1).toward[0], 1);
  EXPECT_EQ(project(preset(View::top), {}, 1, 1).toward[2], 1);
}
TEST(ModelCamera, ThroughPoleAndCursorZoom) {
  RecordProperty("req", "ADR-0057");
  Camera c;
  orbit(c, 0, std::numbers::pi / 2 - 0.001);
  const auto a = project(c, {}, 1, 1);
  orbit(c, 0, 0.002);
  const auto b = project(c, {}, 1, 1);
  EXPECT_LT(a.toward[1], 0);
  EXPECT_GT(b.toward[1], 0);
  EXPECT_EQ(a.right, b.right);
  EXPECT_NEAR(a.up[1], b.up[1], 1e-6);
  shift(c, 0.1, -0.15);
  magnify(c, 2, 0.3, 0.2);
  EXPECT_NEAR((0.3 - c.pan[0]) / c.zoom, 0.2, 1e-9);
  EXPECT_NEAR((0.2 - c.pan[1]) / c.zoom, 0.35, 1e-9);
  magnify(c, 1e20);
  EXPECT_LT(c.zoom, 1000);
  magnify(c, 0);
  EXPECT_GT(c.zoom, 0);
  shift(c, 1e20, -1e20);
  EXPECT_LT(std::hypot(c.pan[0], c.pan[1]), 1);
  c = preset(View::isometric);
  EXPECT_EQ(c.zoom, 1);
  EXPECT_EQ(c.pan[0], 0);
}
}  // namespace
