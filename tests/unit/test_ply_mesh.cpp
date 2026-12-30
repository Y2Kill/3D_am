#include <gtest/gtest.h>

#include "am/processing/geometry/model.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <random>
#include <stdexcept>

#include "am/foundation/log.hpp"

namespace {
using namespace am::geometry;
using am::Errc;
using Bytes = std::span<std::uint8_t>;
using std::string;
using std::string_view;

am::formats::ReadFn chunks(string_view s, std::size_t step = SIZE_MAX) {
  return [s,step](Bytes b) mutable {
    auto n = std::min({step,s.size(),b.size()});
    if (n) std::memcpy(b.data(),s.data(),n);
    s.remove_prefix(n);
    return n;
  };
}
auto decode(string_view s, std::size_t step = SIZE_MAX, ModelLimits limits = {}) {
  return read_model("ply",chunks(s,step),s.size(),limits);
}
const string head = "ply\nformat ascii 1.0\n";
const string xyz = "\nproperty double x\nproperty double y\nproperty double z\n";
const string lists = "\nproperty list uint int vertex_indices\nend_header\n";
string ascii(string points = "0 0 0 1 0 0 0 1 0", string faces = "3 0 1 2", int n = 3, int m = 1) {
  return head + "element vertex " + std::to_string(n) + xyz + "element face " + std::to_string(m)
      + lists + points + " " + faces;
}

string binary(bool big, bool aliases, bool early, double offset = 1e12) {
  auto put = [big](auto value) {
    auto bytes = std::bit_cast<std::array<char,sizeof(value)>>(value);
    if (big == (std::endian::native == std::endian::little)) std::reverse(bytes.begin(),bytes.end());
    return string(bytes.data(),bytes.size());
  };
  const string vertex = aliases ?
      "element vertex 3\nproperty int8 z\nproperty uint8 red\nproperty float64 x\nproperty float32 y\n" :
      "element vertex 3\nproperty char z\nproperty uchar red\nproperty double x\nproperty float y\n";
  const string face = aliases ?
      "element face 1\nproperty int16 tag\nproperty list uint16 int32 vertex_index\nproperty uint32 extra\n" :
      "element face 1\nproperty short tag\nproperty list ushort int vertex_indices\nproperty uint extra\n";
  string points;
  for (int i = 0; i < 3; ++i)
    points += put(std::int8_t{-2}) + put(std::uint8_t{255}) + put(offset + (i == 1 ? .25 : 0))
        + put(i == 2 ? 2.f : 0.f);
  auto indices = put(std::int16_t{-1}) + put(std::uint16_t{3}) + put(0) + put(1) + put(2) + put(UINT32_MAX);
  return string("ply\nformat binary_") + (big ? "big" : "little") + "_endian 1.0\n"
      + (early ? face + vertex : vertex + face) + "end_header\n" + (early ? indices + points : points + indices);
}

TEST(PlyMesh, BinaryTypesOrderOffsetAndOneByteReads) {
  RecordProperty("req","ADR-0065");
  for (bool big : {false,true}) for (bool aliases : {false,true}) for (bool early : {false,true}) {
    const auto input = binary(big,aliases,early);
    auto mesh = decode(input);
    ASSERT_TRUE(mesh);
    EXPECT_EQ(mesh->bounds.extent(0),.25);
    EXPECT_EQ(mesh->bounds.extent(1),2);
    EXPECT_EQ(mesh->bounds.min[2],-2);
    EXPECT_EQ(mesh->positions,(std::vector<Position>{{-.125f,-1,0},{.125f,-1,0},{-.125f,1,0}}));
    EXPECT_EQ(mesh->indices,(std::vector<std::uint32_t>{0,1,2}));
    auto split = read_model("ply",chunks(input,1),std::nullopt);
    ASSERT_TRUE(split);
    EXPECT_EQ(split->positions,mesh->positions);
    EXPECT_EQ(split->indices,mesh->indices);
    EXPECT_EQ(split->bounds.min,mesh->bounds.min);
    EXPECT_EQ(split->bounds.max,mesh->bounds.max);
  }
}

TEST(PlyMesh, ExtraListsEmptyElementsLongBodyTrailingBytes) {
  RecordProperty("req","ADR-0065");
  const auto data = head + "comment scan\r\nobj_info test\nelement vacuum 18446744073709551615\n"
      "element face 1\nproperty list uchar int custom\nproperty list int8 uint8 vertex_index\n"
      "element edge 2\nproperty list short double weights\n"
      "element vertex 4\nproperty list uchar char data\nproperty int z\nproperty float64 y\nproperty ushort x\n"
      "end_header\r\n2 -12 15 3 0\n1 2 0 1 +2.5e-5 0 0 0 0 1 -128 0 0 20 0 0 "
      + string(70000,' ') + "+4 0 0 99 99 99" + string(80000,'!');
  auto input = data;
  input.insert(input.find('!')," ");
  for (auto step : {1,7,65536}) {
    auto mesh = decode(input,step);
    ASSERT_TRUE(mesh);
    EXPECT_EQ(mesh->positions.size(),3u);
    EXPECT_EQ(mesh->triangles(),1u);
    EXPECT_EQ(mesh->bounds.max,(std::array<double,3>{20,4,0}));
  }
  EXPECT_FALSE(read_model("ply",chunks(input),input.size()+1));
  EXPECT_FALSE(read_model("ply",chunks(input),input.size()-1));
}

TEST(PlyMesh, UnusedAndTinyValuesDoNotRejectTheModel) {
  RecordProperty("req","ADR-0065");
  const auto vertex = head + "element vertex 3\nproperty float x\nproperty float y\nproperty float z\n"
      "property float nx\nproperty list uchar double weights\nelement face 1" + lists;
  const string tail = " 3 0 1 2";
  auto mesh = decode(vertex + "0 0 1e-60 nan 1 inf 1 0 -1E-400 -nan(ind) 0 0 1 0 1e999 1 nan" + tail, 1);
  ASSERT_TRUE(mesh);
  EXPECT_EQ(mesh->triangles(),1u);
  EXPECT_EQ(mesh->bounds.extent(2),0);
  EXPECT_FALSE(decode(vertex + "0 0 1e60 0 0 1 0 0 0 0 0 1 0 0 0" + tail));
  auto data = binary(false,false,false);
  const auto at = data.find("property uchar red");
  data.replace(at,18,"property float red");
  // Widen the one-byte color of each 14-byte vertex to a NaN float.
  const auto nan = std::bit_cast<std::array<char,4>>(std::numeric_limits<float>::quiet_NaN());
  const auto body = data.find("end_header\n") + 11;
  for (int i = 2; i >= 0; --i) data.replace(body+i*14+1,1,string(nan.data(),4));
  auto colored = decode(data,3);
  ASSERT_TRUE(colored);
  EXPECT_EQ(colored->bounds.extent(1),2);
}

TEST(PlyMesh, ConcaveCutsPreserveAreaAndWinding) {
  RecordProperty("req","ADR-0057|ADR-0065");
  auto area = [](const string& data, std::size_t triangles, double expected) {
    auto m = decode(data,1);
    ASSERT_TRUE(m);
    ASSERT_EQ(m->triangles(),triangles);
    double sum = 0;
    for (std::size_t i = 0; i < m->indices.size(); i += 3) {
      auto a = m->positions.at(m->indices[i]), b = m->positions.at(m->indices[i+1]),
           c = m->positions.at(m->indices[i+2]);
      const double signed_area = ((b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]))*.5;
      EXPECT_GT(signed_area * expected,0);
      sum += signed_area;
    }
    EXPECT_EQ(sum,expected);
  };
  area(ascii("4 0 0 1 1 0 0 4 0 0 0 0","4 0 1 2 3",4),2,4);
  const string l = "0 0 0 3 0 0 3 1 0 1 1 0 1 3 0 0 3 0";
  area(ascii(l,"6 1 2 3 4 5 0",6),4,5);
  area(ascii(l,"6 5 4 3 2 1 0",6),4,-5);
  area(ascii(l,"8 1 2 2 3 4 5 0 1",6),4,5);
}

TEST(PlyMesh, LargePolygonsCrossingsAndBridgeWarnOnce) {
  RecordProperty("req","ADR-0065");
  struct Warnings final : am::log::Sink {
    int count = 0;
    am::log::Level min_level() const noexcept override { return am::log::Level::warning; }
    void write(const am::log::Record& r) noexcept override { if (r.event == "ply_fan_fallback") ++count; }
  };
  const auto warnings = std::make_shared<Warnings>();
  am::log::set_sink(warnings);
  auto crossed = decode(ascii("0 0 0 2 2 0 2 0 0 0 2 0","4 0 1 2 3 5 0 1 2 1 3",4,2));
  EXPECT_EQ(warnings->count,1);
  string points, ids;
  constexpr int n = 50000;
  for (int i = 0; i < n; ++i) {
    points += std::to_string(i)+" "+std::to_string(1LL*i*i)+" 0 ";
    ids += " "+std::to_string(i);
  }
  auto convex = decode(ascii(points,std::to_string(n)+ids,n));
  EXPECT_EQ(warnings->count,1);
  points += "25000 800000000 0";
  auto concave = decode(ascii(points,std::to_string(n+1)+ids+" 50000",n+1));
  am::log::set_sink(nullptr);
  EXPECT_EQ(warnings->count,2);
  ASSERT_TRUE(crossed);
  EXPECT_GT(crossed->triangles(),2u);
  ASSERT_TRUE(convex);
  EXPECT_EQ(convex->triangles(),n-2u);
  ASSERT_TRUE(concave);
  EXPECT_EQ(concave->triangles(),n-1u);
}

TEST(PlyMesh, SurfaceAndStripDiagnostics) {
  RecordProperty("req","ADR-0065");
  for (auto data : {head+"element vertex 1"+xyz+"end_header\n0 0 0",
                    ascii("0 0 0 1 0 0 2 0 0","0 2 1 2 3 0 0 1 3 0 1 2",3,4),
                    ascii("","",0,0)}) {
    auto result = decode(data);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().message_id,"am.model.no_surface");
  }
  auto data = ascii();
  data.insert(data.find("end_header"),"element tristrips 1\nproperty list uchar int vertex_indices\n");
  auto result = decode(data+" 3 0 1 2");
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id,"am.model.unsupported_faces");
}

TEST(PlyMesh, EveryTruncatedPrefixAndCorruptValues) {
  RecordProperty("req","ADR-0065");
  for (const auto& input : {ascii(),binary(true,true,true),binary(false,false,false)}) {
    for (std::size_t i = 0; i < input.size(); ++i) {
      const auto result = decode(string_view(input).substr(0,i),1);
      ASSERT_FALSE(result) << i;
      EXPECT_EQ(result.error().message_id,"am.model.invalid_ply") << i;
    }
  }
  for (const auto& input : {ascii("0 0 0 1 0 0 0 1 0","3 0 1 3"),ascii("0 0 0 1 0 0 0 1 0","2 0 -1"),
        ascii("0 0 0 1 0 0 0 1 0","3.5 0 1 2"),ascii("0 0 0 1 0 0 0 1 0","4294967295 0 1 2"),
        ascii("0 nan 0 1 0 0 0 1 0"),ascii("0 -inf 0 1 0 0 0 1 0"),ascii(string(300,'1')),
        binary(true,false,false,std::numeric_limits<double>::infinity()),
        binary(false,true,true,std::numeric_limits<double>::quiet_NaN()),
        head+"element vertex 18446744073709551615"+xyz+"end_header\n0",
        head+"comment "+string(65536,'x')+"\n"+ascii().substr(head.size())}) {
    const auto result = decode(input);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().message_id,"am.model.invalid_ply");
  }
  for (const auto& property : {"list float int vertex_index","list uchar float vertex_indices",
                                "int vertex_index","list short int vertex_index\nproperty list short int vertex_indices"}) {
    auto input = ascii();
    input.replace(input.find("list"),string("list uint int vertex_indices").size(),property);
    EXPECT_FALSE(decode(input));
  }
}

TEST(PlyMesh, BudgetsCancellationAndBadReaders) {
  RecordProperty("req","ADR-0065");
  const auto input = ascii();
  ModelLimits limits;
  limits.source_bytes = input.size()-1;
  EXPECT_FALSE(read_model("ply",chunks(input,2),std::nullopt,limits));
  limits.source_bytes++;
  limits.buffer_bytes = 47;
  auto denied = decode(input,3,limits);
  ASSERT_FALSE(denied);
  EXPECT_EQ(denied.error().ctx.operation,"model.limit");
  ++limits.buffer_bytes;
  EXPECT_TRUE(decode(input,1,limits));
  limits = {};
  limits.working_bytes = 65536;
  EXPECT_FALSE(decode(input,1,limits));
  limits.working_bytes += 2048;
  auto early = head+"element face 2000\nproperty list uchar int vertex_index\nelement vertex 3"
      +xyz+"end_header\n"+string(4000,'0');
  for (std::size_t i = early.size()-4000; i < early.size(); i += 2) early[i] = ' ';
  auto bounded = decode(early,16,limits);
  ASSERT_FALSE(bounded);
  EXPECT_EQ(bounded.error().message_id,"am.model.too_large");
  EXPECT_FALSE(read_model("ply",[](Bytes b){return b.size()+1;},std::nullopt));
  EXPECT_FALSE(read_model("ply",[](Bytes) -> std::size_t {throw std::runtime_error("I/O");},std::nullopt));
  for (auto after : {0,4}) {
    std::stop_source stop;
    int calls = 0;
    if (!after) stop.request_stop();
    auto reader = chunks(input,1);
    auto result = read_model("ply",[&](Bytes b) {
      if (++calls == after) stop.request_stop();
      return reader(b);
    },input.size(),{},stop.get_token());
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code,Errc::cancelled);
    EXPECT_EQ(calls,after);
  }
}

TEST(PlyMesh, SeededDamage) {
  RecordProperty("req","ADR-0065");
  std::mt19937 rng(1350);
  ModelLimits limits{1<<20,1<<18,1<<16};
  for (auto seed : {ascii(),binary(false,true,false),binary(true,false,true)}) {
    for (int i = 0; i < 1000; ++i) {
      auto data = seed;
      auto at = rng()%data.size(), length = 1+rng()%(data.size()-at);
      switch (i%4) {
        case 0: data[at] ^= char(1u << (rng()%8)); break;
        case 1: data.erase(at,length); break;
        case 2: data.insert(at,data.substr(at,length)); break;
        default: for (auto j = at; j < at+length; ++j) data[j] = char(rng()); break;
      }
      auto mesh = decode(data,1+rng()%23,limits);
      if (!mesh) continue;
      ASSERT_FALSE(mesh->positions.empty());
      ASSERT_FALSE(mesh->indices.empty());
      ASSERT_EQ(mesh->indices.size()%3,0u);
      ASSERT_LE(mesh->positions.size()*12+mesh->indices.size()*4,limits.buffer_bytes);
      for (auto id : mesh->indices) ASSERT_LT(id,mesh->positions.size());
      for (auto point : mesh->positions) for (auto v : point) ASSERT_TRUE(std::isfinite(v));
    }
  }
}
}  // namespace
