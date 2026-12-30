#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <limits>

#include "am/processing/geometry/stl.hpp"

namespace {
using am::formats::probe_stl;
using am::geometry::Position;
using am::geometry::read_stl;

am::formats::ReadFn chunks(std::string_view input, std::size_t step = 7) {
  return [input, step](std::span<std::uint8_t> out) mutable {
    const auto n = std::min({out.size(), step, input.size()});
    if (n) std::memcpy(out.data(), input.data(), n);
    input.remove_prefix(n);
    return n;
  };
}
std::string binary(std::uint32_t faces) {
  std::string bytes(84 + 50ull * faces, '\0');
  bytes.replace(0, 5, "solid");
  std::memcpy(bytes.data() + 80, &faces, 4);
  const float record[] = {std::numeric_limits<float>::quiet_NaN(), 0, 0, 0, 0, 0, 3, 0, 0, 0, 4, 0};
  for (std::uint32_t i = 0; i < faces; ++i) std::memcpy(bytes.data() + 84 + i * 50, record, sizeof record);
  return bytes;
}
const std::string ascii = "  SOLID a\r\n facet NORMAL nan 0 0 outer loop\n"
                          "vertex -0 0 0\tvertex +3 0 0\n vertex 0 4 0 endloop endfacet\nEndSolid a\n";

TEST(StlMesh, ProbeAndMeshAgreeAcrossBlockBoundaries) {
  RecordProperty("req", "ADR-0057");
  for (const auto& data : {binary(1), binary(2) + std::string(70001, 'x'), ascii, std::string(70000, ' ') + ascii + ascii}) {
    for (bool known : {true, false}) {
      auto size = known ? std::optional<std::uint64_t>(data.size()) : std::nullopt;
      const auto stats = probe_stl(chunks(data, 1), size);
      auto mesh = read_stl(chunks(data, 13), size);
      ASSERT_TRUE(stats);
      ASSERT_TRUE(mesh);
      EXPECT_EQ(stats->triangles, mesh->triangles());
      for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_EQ(stats->min[i], mesh->bounds.min[i]);
        EXPECT_EQ(stats->max[i], mesh->bounds.max[i]);
      }
      EXPECT_EQ(mesh->positions.size(), 3u);
      EXPECT_EQ(mesh->positions.front(), (Position{-1.5f, -2, 0}));
      EXPECT_EQ(mesh->bounds.extent(1), 4);
    }
  }
}

TEST(StlMesh, RejectsBrokenDataEvenAfterGoodFacets) {
  RecordProperty("req", "ADR-0057");
  auto nan = binary(2), inf = binary(2);
  const float bad = std::numeric_limits<float>::infinity();
  std::memcpy(inf.data() + 146, &bad, 4);
  std::memcpy(nan.data() + 146, nan.data() + 84, 4);
  for (const auto& data : {std::string{}, binary(0), binary(2).substr(0, 183), nan, inf,
                           ascii.substr(0, ascii.find("EndSolid")), ascii + "solid\nfacet normal 1 2 3\n",
                           ascii + "solid\nfacet normal 0 0 0 outer loop vertex 0 0 0 endloop endfacet endsolid\n"}) {
    EXPECT_FALSE(probe_stl(chunks(data), data.size()));
    auto result = read_stl(chunks(data), data.size());
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().message_id, "am.model.invalid_stl");
  }
}

TEST(StlMesh, IndexBeforeCenteringAndKeepDoubleMidpoint) {
  RecordProperty("req", "ADR-0057");
  auto bytes = binary(1);
  const float large[] = {16777216, 0, 0, 16777218, 0, 0, 16777216, 1, 0};
  std::memcpy(bytes.data() + 96, large, sizeof large);
  auto mesh = read_stl(chunks(bytes), bytes.size());
  ASSERT_TRUE(mesh);
  EXPECT_EQ(mesh->bounds.center(0), 16777217.0);
  EXPECT_EQ(mesh->positions[0][0], -1);
  EXPECT_EQ(mesh->positions[1][0], 1);

  // 0 and 1 round to the same centered float. Their original indices must stay distinct.
  const float wide[] = {0, 0, 0, 1, 0, 0, 1e20f, 0, 0};
  std::memcpy(bytes.data() + 96, wide, sizeof wide);
  auto distinct = read_stl(chunks(bytes), bytes.size());
  ASSERT_TRUE(distinct);
  EXPECT_EQ(distinct->indices, (std::vector<std::uint32_t>{0, 1, 2}));
}

TEST(StlMesh, RehashPreservesAllIndicesIncludingSignedZero) {
  RecordProperty("req", "ADR-0057");
  constexpr std::uint32_t count = 4096;
  auto bytes = binary(count * 2);
  for (std::uint32_t i = 0; i < 2 * count; ++i) {
    const float x = static_cast<float>(1 + i % count);
    const float record[] = {i < count ? -0.0f : 0.0f, 0, 0, x, 0, 0, 0, x, 0};
    std::memcpy(bytes.data() + 96 + 50 * i, record, sizeof record);
  }
  auto mesh = read_stl(chunks(bytes, 8191), bytes.size());
  ASSERT_TRUE(mesh);
  ASSERT_EQ(mesh->positions.size(), 1 + 2 * count);
  ASSERT_EQ(mesh->indices.size(), 6 * count);
  for (std::uint32_t i = 0; i < count * 2; ++i) {
    ASSERT_EQ(mesh->indices[i * 3], 0u);
    ASSERT_EQ(mesh->indices[i * 3 + 1], 1 + 2 * (i % count));
    ASSERT_EQ(mesh->indices[i * 3 + 2], 2 + 2 * (i % count));
  }
}

TEST(StlMesh, BudgetBeforeInputDuringGrowthAndOnUpload) {
  RecordProperty("req", "ADR-0057");
  am::geometry::ModelLimits limits;
  limits.working_bytes = 65536 + 128;
  int calls = 0;
  const auto data = binary(1);
  auto reader = chunks(data);
  auto read = [&](std::span<std::uint8_t> out) { ++calls; return reader(out); };
  auto too_big = read_stl(read, UINT64_MAX, limits);
  ASSERT_FALSE(too_big);
  EXPECT_EQ(too_big.error().message_id, "am.model.too_large");
  EXPECT_EQ(calls, 0);
  auto growth = read_stl(read, std::nullopt, limits);
  ASSERT_FALSE(growth);
  EXPECT_EQ(growth.error().code, am::Errc::resource_exhausted);
  EXPECT_GT(calls, 0);
  limits = {};
  limits.buffer_bytes = 47;
  EXPECT_FALSE(read_stl(chunks(data), data.size(), limits));
  limits.buffer_bytes = 48;
  EXPECT_TRUE(read_stl(chunks(data), data.size(), limits));
}

TEST(StlMesh, CancelBeforeAndDuringReads) {
  RecordProperty("req", "ADR-0057");
  const auto data = binary(4000);
  for (int after : {0, 2}) {
    std::stop_source stop;
    if (!after) stop.request_stop();
    int calls = 0;
    auto read = chunks(data, 65536);
    auto result = read_stl([&](std::span<std::uint8_t> out) {
      if (++calls == after) stop.request_stop();
      return read(out);
    }, data.size(), {}, stop.get_token());
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, am::Errc::cancelled);
    EXPECT_EQ(calls, after);
  }
}

TEST(StlMesh, MillionFacets) {
  RecordProperty("req", "ADR-0057");
  const auto data = binary(1000000);
  auto mesh = read_stl(chunks(data, 65536), data.size());
  ASSERT_TRUE(mesh);
  EXPECT_EQ(mesh->triangles(), 1000000u);
  EXPECT_EQ(mesh->positions.size(), 3u);
  EXPECT_EQ(mesh->indices.back(), 2u);
}
}  // namespace
