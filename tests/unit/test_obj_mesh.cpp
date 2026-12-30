#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>
#include <stdexcept>

#include "am/foundation/log.hpp"
#include "am/processing/geometry/model.hpp"

namespace {
using namespace am::geometry;
using std::string;
using std::string_view;
using Bytes = std::span<std::uint8_t>;

am::formats::ReadFn chunks(string_view text, std::size_t step = SIZE_MAX) {
  return [text,step](Bytes out) mutable {
    const auto n = std::min({step,text.size(),out.size()});
    if (n) std::memcpy(out.data(),text.data(),n);
    text.remove_prefix(n);
    return n;
  };
}
auto decode(string_view text, std::size_t step = SIZE_MAX, ModelLimits limits = {}) {
  return read_model("obj",chunks(text,step),text.size(),limits);
}
const string vertices = "v 0 0 0\nv 3 0 0\nv 0 4 0\n";
const string triangle = vertices + "f 1 2 3";

void rejected(string_view text, string_view message = "am.model.invalid_obj") {
  auto result = decode(text,1);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id,message);
}
void same(const Mesh& a, const Mesh& b) {
  EXPECT_EQ(a.indices,b.indices);
  EXPECT_EQ(a.positions,b.positions);
  EXPECT_EQ(a.bounds.min,b.bounds.min);
  EXPECT_EQ(a.bounds.max,b.bounds.max);
}

TEST(ObjMesh, EquivalentSurfaces) {
  RecordProperty("req","ADR-0057|ADR-0065");
  const string stl = "solid a\nfacet normal 0 0 1 outer loop vertex 0 0 0 vertex 3 0 0 vertex 0 4 0 "
                     "endloop endfacet\nendsolid a\n";
  const string ply = "ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\nproperty float y\n"
                     "property float z\nelement face 1\nproperty list uchar int vertex_indices\nend_header\n"
                     "0 0 0 3 0 0 0 4 0 3 0 1 2\n";
  const auto mesh = read_model("mesh.obj",chunks(triangle,1),std::nullopt);
  const auto a = read_model("stl",chunks(stl),stl.size());
  const auto b = read_model("ply",chunks(ply),ply.size());
  ASSERT_TRUE(mesh && a && b);
  EXPECT_EQ(mesh->triangles(),1u);
  same(*mesh,*a);
  same(*mesh,*b);
}

TEST(ObjMesh, MixedLineEndingsContinuationsAndIgnoredFields) {
  RecordProperty("req","ADR-0065");
  const string text = "\xef\xbb\xbf# comment\\\r\n\tv\t+0\t-1e-9999 0 nan nan\r"
      "v 3 \\\r\n0 0 nan\rv 0 4 0\nvt nan\nvn inf nan\nmtllib missing.mtl\n"
      "o first\ng a\ns 1\nusemtl secret\nf 1 2/nan \\\r3//nan # comment\\\n"
      "g b\no second\ns off\nusemtl other\nf +1/nan/nan\\\n 2/-2/inf 3//-1\n"
      "l 0 42\np 999\nfo invalid\nunknown \\\nf 0 0 0\nsurf x\ncurv 0\n";
  auto whole = decode(text);
  auto bytes = decode(text,1);
  ASSERT_TRUE(whole && bytes);
  same(*whole,*bytes);
  EXPECT_EQ(whole->indices,(std::vector<std::uint32_t>{0,1,2,0,1,2}));
  EXPECT_EQ(whole->bounds.min,(std::array<double,3>{0,0,0}));
  EXPECT_EQ(whole->bounds.max,(std::array<double,3>{3,4,0}));
}

TEST(ObjMesh, RelativeIndicesUseTheVertexCountAtEachFace) {
  RecordProperty("req","ADR-0065");
  const string data = "v 0 0 0\nv 1 0 0\nf -2 -1 4\nv 1 1 0\nf -3 -2 -1\nv 0 1 0\nf -3 -2 -1";
  auto result = decode(data,1);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->indices,(std::vector<std::uint32_t>{0,1,3,0,1,2,1,2,3}));
  rejected("v 0 0 0\nf -2 2 3\nv 1 0 0\nv 0 1 0\n");
  rejected("f 1 2 4\n"+vertices);
  EXPECT_TRUE(decode("f 1 2 3\n"+vertices));
}

TEST(ObjMesh, OffsetConcavityWindingDegeneratesAndUnusedPoints) {
  RecordProperty("req","ADR-0065");
  const string data = "v 1000000000000 0 0\nv 1000000000003 0 0\nv 1000000000003 3 0\n"
      "v 1000000000001 1 0\nv 1000000000000 3 0\nv -1e30 0 0\nv 1000000000002 0 0\n"
      "f\nf 1\nf 1 2\nf 1 2 1\nf 1 2 7\nf 1 1 2 3 4 5 1\n";
  auto mesh = decode(data);
  ASSERT_TRUE(mesh);
  ASSERT_EQ(mesh->triangles(),3u);
  EXPECT_EQ(mesh->positions.size(),5u);
  EXPECT_EQ(mesh->bounds.extent(0),3);
  double area = 0;
  for (std::size_t i=0; i<mesh->indices.size(); i+=3) {
    const auto a = mesh->positions[mesh->indices[i]], b = mesh->positions[mesh->indices[i+1]],
               c = mesh->positions[mesh->indices[i+2]];
    const auto twice = (b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]);
    EXPECT_GT(twice,0);
    area += twice/2;
  }
  EXPECT_EQ(area,6);
}

TEST(ObjMesh, CrossingsWarnOnceWithoutNames) {
  RecordProperty("req","ADR-0065");
  struct Warnings final : am::log::Sink {
    int total = 0, fans = 0;
    am::log::Level min_level() const noexcept override { return am::log::Level::warning; }
    void write(const am::log::Record& r) noexcept override {
      ++total;
      if (r.event == "obj_fan_fallback" && r.message == "Approximating OBJ polygons with a triangle fan") ++fans;
    }
  };
  auto warnings = std::make_shared<Warnings>();
  am::log::set_sink(warnings);
  auto mesh = decode("mtllib private.mtl\ng secret\nusemtl hidden\nv 0 0 0\nv 2 2 0\nv 2 0 0\nv 0 2 0\n"
                     "f 1 2 3 4\nf 4 3 2 1\n");
  am::log::set_sink(nullptr);
  ASSERT_TRUE(mesh);
  EXPECT_EQ(mesh->triangles(),4u);
  EXPECT_EQ(warnings->total,1);
  EXPECT_EQ(warnings->fans,1);
}

TEST(ObjMesh, DiagnosticsAndInvalidNumbers) {
  RecordProperty("req","ADR-0065");
  for (auto text : {"", "g empty\n", "mtllib a\nf 1 2 3", "v 0 0", "v 0 nan 0", "v inf 0 0", "v 0 0 -inf",
                    "v 1e9999 0 0", "v 1,2 3 0", "v +-0 0 0"}) rejected(text);
  for (auto id : {"0", "-0", "-4", "4", "x", "/3", "1.0", "2abc", "4294967296", "-9223372036854775808",
                  "9223372036854775808"}) rejected(vertices+"f "+id);
  for (auto key : {"surf", "curv", "curv2"}) rejected(vertices+key+" 1 2 3","am.model.obj_unsupported_faces");
  rejected(vertices+"l 1 2\np 3\nfo 0\nf\nf 1 2\n","am.model.no_surface");
  rejected(string("v\0 \0",4)+triangle);
  rejected(vertices+"v 0 1 2 nan"+'\0');
  rejected(vertices+"f 1 2 3//"+'\0');
  rejected(triangle+" #"+'\0');
  EXPECT_TRUE(decode("g "+string(3,'\0')+"\n"+triangle));
}

TEST(ObjMesh, OnlyUsedNumbersAreBounded) {
  RecordProperty("req","ADR-0065");
  const string huge(200000,'7');
  rejected("v "+huge+" 0 0\n"+triangle);
  rejected(triangle+huge);
  const string text = "#"+huge+"\n"+huge+"\nmtllib "+huge+"\nv 0 0 0 "+huge+
      "\nv 1 0 0\nv 0 1 0\nf 1/"+huge+" 2 3";
  ModelLimits limits;
  limits.working_bytes = 70000;
  EXPECT_TRUE(decode(text,17,limits));
  string groups = vertices;
  for (int i=0; i<1000000; ++i) groups += "g a\n";
  const auto empty = decode(groups,65536,limits);
  ASSERT_FALSE(empty);
  EXPECT_EQ(empty.error().message_id,"am.model.no_surface");
}

TEST(ObjMesh, LimitsCancellationAndSourceErrors) {
  RecordProperty("req","ADR-0065");
  ModelLimits limits;
  limits.source_bytes = triangle.size()-1;
  EXPECT_FALSE(decode(triangle,1,limits));
  EXPECT_FALSE(read_model("obj",chunks(triangle),std::nullopt,limits));
  ++limits.source_bytes;
  limits.buffer_bytes = 47;
  auto denied = decode(triangle,1,limits);
  ASSERT_FALSE(denied);
  EXPECT_EQ(denied.error().ctx.operation,"model.limit");
  ++limits.buffer_bytes;
  EXPECT_TRUE(decode(triangle,1,limits));
  string pending;
  for (int i=0; i<5000; ++i) pending += "f 1 2 3\n";
  limits = {};
  limits.working_bytes = 70000;
  auto early = decode(pending+vertices,256,limits);
  ASSERT_FALSE(early);
  EXPECT_EQ(early.error().message_id,"am.model.too_large");
  EXPECT_FALSE(read_model("obj",chunks(triangle),triangle.size()+1));
  EXPECT_FALSE(read_model("obj",[](Bytes b){return b.size()+1;},std::nullopt));
  auto io = read_model("obj",[](Bytes)->std::size_t {throw std::runtime_error("read");},std::nullopt);
  ASSERT_FALSE(io);
  EXPECT_EQ(io.error().message_id,"am.io_error");
  for (auto after : {0,4}) {
    std::stop_source stop;
    int calls = 0;
    if (!after) stop.request_stop();
    auto source = chunks(pending,1);
    auto result = read_model("obj",[&](Bytes b) {
      if (++calls == after) stop.request_stop();
      return source(b);
    },pending.size(),{},stop.get_token());
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code,am::Errc::cancelled);
    EXPECT_EQ(calls,after);
  }
}

TEST(ObjMesh, PrefixesAndSeededDamage) {
  RecordProperty("req","ADR-0065");
  const auto seed = string("\xef\xbb\xbf")+vertices+"f -3/1 -2//1 \\\r\n-1/1/1 # done\r\n";
  for (std::size_t n=0; n<seed.size(); ++n) {
    auto prefix = string_view(seed).substr(0,n);
    auto mesh = decode(prefix,1);
    EXPECT_EQ(bool(mesh),n >= seed.find("-1/")+2) << n;
    if (mesh) { EXPECT_EQ(mesh->triangles(),1u); }
  }
  std::mt19937 rng(139);
  for (int i=0; i<3000; ++i) {
    auto data = seed;
    const auto pos = rng()%data.size(), len = 1+rng()%(data.size()-pos);
    switch (i%4) {
      case 0: data[pos] ^= char(1u << (rng()%8)); break;
      case 1: data.erase(pos,len); break;
      case 2: data.insert(pos,data.substr(pos,len)); break;
      default: for (auto j=pos; j<pos+len; ++j) data[j] = char(rng()); break;
    }
    auto whole = decode(data), single = decode(data,1);
    ASSERT_EQ(bool(whole),bool(single)) << i;
    if (!whole) {
      ASSERT_EQ(whole.error().message_id,single.error().message_id);
      continue;
    }
    same(*whole,*single);
    ASSERT_FALSE(whole->indices.empty());
    ASSERT_EQ(whole->indices.size()%3,0u);
    for (auto id : whole->indices) ASSERT_LT(id,whole->positions.size());
    for (auto p : whole->positions) for (auto v : p) ASSERT_TRUE(std::isfinite(v));
  }
}
}  // namespace
