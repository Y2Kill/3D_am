#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "am/processing/formats/stl_probe.hpp"

using namespace am::formats;

namespace {

// Unit cube, 12 outward-facing triangles.
const float kCube[12][9] = {
    {0, 0, 0, 0, 1, 0, 1, 1, 0}, {0, 0, 0, 1, 1, 0, 1, 0, 0},  // z=0 (normal -z)
    {0, 0, 1, 1, 0, 1, 1, 1, 1}, {0, 0, 1, 1, 1, 1, 0, 1, 1},  // z=1
    {0, 0, 0, 1, 0, 0, 1, 0, 1}, {0, 0, 0, 1, 0, 1, 0, 0, 1},  // y=0
    {0, 1, 0, 0, 1, 1, 1, 1, 1}, {0, 1, 0, 1, 1, 1, 1, 1, 0},  // y=1
    {0, 0, 0, 0, 0, 1, 0, 1, 1}, {0, 0, 0, 0, 1, 1, 0, 1, 0},  // x=0
    {1, 0, 0, 1, 1, 0, 1, 1, 1}, {1, 0, 0, 1, 1, 1, 1, 0, 1},  // x=1
};

std::vector<std::uint8_t> binary_cube(std::string_view header) {
  std::vector<std::uint8_t> d(84 + 50 * 12, 0);
  std::memcpy(d.data(), header.data(), std::min<std::size_t>(header.size(), 80));
  std::uint32_t n = 12;
  std::memcpy(d.data() + 80, &n, 4);
  for (int t = 0; t < 12; ++t) std::memcpy(d.data() + 84 + t * 50 + 12, kCube[t], 36);
  return d;
}

std::string ascii_cube() {
  std::string s = "solid cube_test\n";
  for (auto& t : kCube) {
    s += "  facet normal 0 0 0\n    outer loop\n";
    for (int k = 0; k < 3; ++k)
      s += "      vertex " + std::to_string(t[k * 3]) + " " + std::to_string(t[k * 3 + 1]) + " " +
           std::to_string(t[k * 3 + 2]) + "\n";
    s += "    endloop\n  endfacet\n";
  }
  s += "endsolid cube_test\n";
  return s;
}

// Delivers data in small, odd-sized chunks to exercise buffer boundaries.
ReadFn chunked(const std::vector<std::uint8_t>& data, std::size_t chunk = 7) {
  auto pos = std::make_shared<std::size_t>(0);
  return [&data, pos, chunk](std::span<std::uint8_t> b) -> std::size_t {
    std::size_t n = std::min({b.size(), chunk, data.size() - *pos});
    std::memcpy(b.data(), data.data() + *pos, n);
    *pos += n;
    return n;
  };
}

}  // namespace

TEST(StlProbe, BinaryCube) {
  auto d = binary_cube("solid but actually binary");
  auto r = probe_stl(chunked(d), d.size());
  ASSERT_TRUE(r.ok()) << r.error().message;
  EXPECT_TRUE(r->binary);
  EXPECT_EQ(r->triangles, 12u);
  EXPECT_NEAR(r->area, 6.0, 1e-6);
  EXPECT_NEAR(std::abs(r->volume), 1.0, 1e-6);
  EXPECT_FLOAT_EQ(r->max[0] - r->min[0], 1.0f);
  EXPECT_EQ(r->header, "solid but actually binary");
}

TEST(StlProbe, AsciiCube) {
  auto s = ascii_cube();
  std::vector<std::uint8_t> d(s.begin(), s.end());
  auto r = probe_stl(chunked(d, 13), d.size());
  ASSERT_TRUE(r.ok()) << r.error().message;
  EXPECT_FALSE(r->binary);
  EXPECT_EQ(r->triangles, 12u);
  EXPECT_NEAR(r->area, 6.0, 1e-5);
  EXPECT_NEAR(std::abs(r->volume), 1.0, 1e-5);
  EXPECT_EQ(r->header, "cube_test");
}

TEST(StlProbe, TruncatedBinaryIsCorrupt) {
  auto d = binary_cube("x");
  d.resize(d.size() - 50);  // one triangle missing; declared count stays 12
  auto r = probe_stl(chunked(d), std::nullopt);
  EXPECT_FALSE(r.ok());
}

TEST(StlProbe, DeclaredFacetsIgnoreTrailingDataAndNormals) {
  RecordProperty("req", "ADR-0057");
  auto d = binary_cube("solid facet binary");
  const float nan = std::numeric_limits<float>::quiet_NaN();
  std::memcpy(d.data() + 84, &nan, 4);
  d.resize(d.size() + 51, 255);
  for (bool known : {false, true}) {
    auto r = probe_stl(chunked(d), known ? std::optional<std::uint64_t>(d.size()) : std::nullopt);
    ASSERT_TRUE(r.ok());
    EXPECT_TRUE(r->binary);
    EXPECT_EQ(r->triangles, 12u);
    EXPECT_DOUBLE_EQ(r->area, 6);
  }
}

TEST(StlProbe, RejectsZeroFacetsAndNonFinitePositions) {
  RecordProperty("req", "ADR-0057");
  std::vector<std::uint8_t> empty(84);
  EXPECT_FALSE(probe_stl(chunked(empty), empty.size()));
  for (float x : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
    auto d = binary_cube("test");
    std::memcpy(d.data() + 84 + 12, &x, 4);
    EXPECT_FALSE(probe_stl(chunked(d), d.size()));
  }
}

TEST(StlProbe, AsciiStructureAndMultipleSolids) {
  RecordProperty("req", "ADR-0057");
  const std::string start = "  SoLiD  first part\r\nFaCet\tNormal nan 0 0\n OUTER   LOOP\n";
  const std::string vertex = "  VErTeX  +1.25\t-2e1  3\r\n";
  const std::string end = "endloop\nENDFACET\nENDSOLID first part\n";
  auto parse = [](std::string text) {
    std::vector<std::uint8_t> d(text.begin(), text.end());
    return probe_stl(chunked(d, 1), d.size());
  };
  auto r = parse(start + vertex + vertex + vertex + end + ascii_cube());
  ASSERT_TRUE(r.ok());
  EXPECT_FALSE(r->binary);
  EXPECT_EQ(r->header, "first part");
  EXPECT_EQ(r->triangles, 13u);
  EXPECT_FLOAT_EQ(r->min[1], -20);
  EXPECT_FLOAT_EQ(r->max[0], 1.25f);
  auto cube = ascii_cube();
  EXPECT_FALSE(parse(cube.substr(0, cube.find("endsolid"))));
  EXPECT_FALSE(parse(cube + start + vertex + vertex + end));
  EXPECT_FALSE(parse(cube + start + vertex + vertex + "vertex nan 1 0\n" + end));
  EXPECT_FALSE(parse(cube + start + vertex + vertex + "vertex 1 inf 0\n" + end));
  EXPECT_FALSE(parse(cube + start + vertex + vertex + "vertex 1 2 3x\n" + end));
  EXPECT_FALSE(parse(cube + "vertex 1 2 3\n"));
  EXPECT_FALSE(parse("solid empty\nendsolid\n"));
}
