#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>
#include "am/processing/geometry/three_mf.hpp"
#include "../support/three_mf.hpp"

namespace {
using namespace three_mf_test;
using namespace am::geometry;
using std::string_view;
using Result = am::Result<Mesh>;

Result read(const Parts& parts, std::size_t step = SIZE_MAX, ModelLimits limits = {},
            std::vector<string>* opened = nullptr, std::stop_source* cancel = nullptr) {
  return read_3mf([&](string_view name) -> am::Result<PartStream> {
    if (opened) opened->emplace_back(name);
    for (const auto& [key,xml] : parts) {
      if (key != name) continue;
      return PartStream([&,s=string_view(xml)](std::span<std::uint8_t> block) mutable {
        auto n = std::min({block.size(),step,s.size()});
        if (n) std::memcpy(block.data(),s.data(),n);
        s.remove_prefix(n);
        if (cancel && s.empty()) cancel->request_stop();
        return n;
      });
    }
    return am::Error::make(am::Errc::not_found,"No part");
  },limits,cancel ? cancel->get_token() : std::stop_token{});
}
Result decode(const string& xml, std::size_t step = SIZE_MAX, ModelLimits limits = {}) {
  return read({{root,xml}},step,limits);
}
string change(string data, const string& from, const string& to) {
  return data.replace(data.find(from),from.size(),to);
}
void reject(const Result& result, string_view id = "am.model.invalid_3mf") {
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id,id);
}
constexpr auto empty_id = "am.model.no_model_3mf";
constexpr auto limit_id = "am.model.too_large";
constexpr auto extension_id = "am.model.required_extension_3mf";

TEST(ThreeMf, SmallDocumentUnitsAndReferencedGeometry) {
  RecordProperty("req","ADR-0068|ADR-0057");
  const auto minimal = decode(model(),1);
  ASSERT_TRUE(minimal);
  EXPECT_TRUE(minimal->units_known);
  EXPECT_EQ(minimal->triangles(),1u);
  EXPECT_EQ(minimal->bounds.extent(1),2);
  for (auto [unit,factor] : std::vector<std::pair<string,double>>{
      {"micron",.001},{"millimeter",1},{"centimeter",10},{"inch",25.4},{"foot",304.8},{"meter",1000}}) {
    auto r = decode(model(object(1) + object(2),item(1,R"( transform="1 0 0 0 1 0 0 0 1 3 0 0")"),
                          " unit=\"" + unit + "\""),7);
    ASSERT_TRUE(r);
    EXPECT_EQ(r->triangles(),1u);
    EXPECT_DOUBLE_EQ(r->bounds.min[0],factor*3);
    EXPECT_DOUBLE_EQ(r->bounds.max[0],factor*4);
    EXPECT_DOUBLE_EQ(r->bounds.extent(1),factor*2);
  }
  reject(decode(model(object(1),item(1)," unit=\"furlong\"")));
}

TEST(ThreeMf, ComponentsCompositionMirrorsAndLeafTypes) {
  RecordProperty("req","ADR-0068");
  auto resources = object(1,triangle,"surface") + object(2,triangle,"solidsupport") +
      object(3,triangle,"other") + object(4,triangle,"support") +
      object(5,R"(<components><component objectid="1" transform="-2 0 0 0 1 0 0 0 1 3 0 0"/></components>)","support") +
      object(6,R"(<components><component objectid="5" transform="0 1 0 -1 0 0 0 0 1 0 0 0"/></components>)");
  auto r = decode(model(resources,item(6) + item(6,R"( transform="-1 0 0 0 1 0 0 0 1 5 0 0")") +
                        item(2)+item(3)+item(4)));
  ASSERT_TRUE(r);
  EXPECT_EQ(r->indices,(std::vector<std::uint32_t>{0,2,1,3,4,5,6,7,8}));
  EXPECT_EQ(r->bounds.min[0],-2);
  EXPECT_EQ(r->bounds.max[0],7);
  EXPECT_EQ(r->bounds.max[1],3);
  reject(decode(model(resources,item(3)+item(4))),empty_id);
  reject(decode(model(resources,"")),empty_id);
  reject(decode(model(object(1,change(triangle,"v3=\"2\"","v3=\"1\"")))),empty_id);
}

TEST(ThreeMf, ProductionPartsOnceAcrossBeds) {
  RecordProperty("req","ADR-0068|SC-10");
  auto attrs = required + R"( xmlns:s="urn:slicer")";
  auto components = object(1,R"(<components><component objectid="1" p:path="/3D/Objects/A.model" )"
      R"(transform="1e-16 1 0 -1 1e-16 0 0 0 1 0 0 0"/></components>)");
  auto unused = object(2,R"(<components><component objectid="7" p:path="/3D/bad.model"/></components>)");
  auto items = item(1," printable=\"0\"") + item(1,R"( transform="1 0 0 0 1 0 0 0 1 10 0 0")") +
      item(1,R"( transform="1 0 0 0 1 0 0 0 1 250 0 0")") + item(1,R"( transform="1 0 0 0 1 0 0 0 1 260 0 0")");
  Parts package{{"_rels/.rels",rels("/3D/Main.model")},{"3d/main.model",model(components+unused,items,attrs)},
                {"3d/objects/a.model",model(object(1),item(999),attrs)},{"3d/bad.model","<model/>"},
                {"3d/empty.model",model("","")}};
  std::vector<string> opened;
  auto r = read(package,11,{},&opened);
  ASSERT_TRUE(r);
  EXPECT_EQ(r->triangles(),4u);
  EXPECT_EQ(opened,(std::vector<string>{"_rels/.rels","3d/main.model","3d/objects/a.model"}));
  EXPECT_DOUBLE_EQ(r->bounds.extent(0),262);
  EXPECT_NEAR(r->bounds.extent(1),1,1e-14);
  const auto main = model("",item(1,R"( p:path="/child" transform="1 0 0 0 1 0 0 0 1 2 0 0")"),
                          required + " unit=\"centimeter\"");
  auto child = model(object(1),item(77),required+" unit=\"inch\"");
  r = read({{root,main},{"child",child}});
  ASSERT_TRUE(r);
  EXPECT_DOUBLE_EQ(r->bounds.min[0],20);
  EXPECT_DOUBLE_EQ(r->bounds.max[0],45.4);
  reject(read({{root,main},{"child",model(components,"",attrs)}}));
  reject(read({{root,main},{"child",model(object(1),""," xmlns:q=\"urn:no\" requiredextensions=\"q\"")}}),extension_id);
}

TEST(ThreeMf, NamespacesRelationshipsAndUnsafeReferences) {
  RecordProperty("req","ADR-0068");
  auto extension = R"( xmlns:q="urn:alternatives")";
  auto ignored = model("<q:shape>"+object(1)+"</q:shape>"+object(1),item(1),extension);
  EXPECT_TRUE(decode(ignored));
  const auto known = change(required,"=\"p\"","=\"p m\"") +
      R"( xmlns:m="http://schemas.microsoft.com/3dmanufacturing/material/2015/02")";
  EXPECT_TRUE(decode(model(object(1),item(1),known)));
  reject(decode(model(object(1),item(1)," requiredextensions=\"x\"")));
  reject(decode(model(object(1),item(1),string(extension)+" requiredextensions=\"q\"")),extension_id);
  reject(read({}),empty_id);
  reject(read({{"_rels/.rels","<Relationships/>"}}),empty_id);
  reject(read({{"_rels/.rels","<bad"}}));
  reject(read({{"_rels/.rels",rels("/missing")},{root,model()}}));
  reject(read({{"_rels/.rels",change(rels(root),"Id=","TargetMode=\"External\" Id=")},{root,model()}}));
  reject(read({{"_rels/.rels",string(65537,' ')}}),limit_id);
  for (auto name : {"relative","/../a","//a","/a/./b","/a\\b","/http://host","/a?b","/a#b","/3D/3dmodel.model","/missing"})
    reject(decode(model(object(1),item(1," p:path=\""+string(name)+"\""),required)));
}

TEST(ThreeMf, InvalidObjectsNumbersAndXml) {
  RecordProperty("req","ADR-0068");
  reject(decode(model(object(1)+object(1))));
  reject(decode(model(object(1,""))));
  reject(decode(model(object(1,triangle+"<components/>"))));
  reject(decode(model(object(1),item(2))));
  auto forward = object(1,R"(<components><component objectid="2"/></components>)");
  reject(decode(model(forward+object(2))));
  reject(decode(model(forward+object(2,R"(<components><component objectid="1"/></components>)"))));
  reject(decode(model(object(1,R"(<components><component objectid="1"/></components>)"))));
  for (auto n : {"-1","3","1.2","4294967296","inf",""})
    reject(decode(change(model(),"v2=\"1\"","v2=\""+string(n)+"\"")));
  for (auto n : {"nan","INF","-inf","1e555","", "1a"})
    reject(decode(change(model(),"x=\"1\"","x=\""+string(n)+"\"")));
  for (auto m : {"","1 0 0","1 0 0 0 0 0 0 0 1 0 0 0","1 0 0 0 1 0 0 0 1 nan 0 0","1 0 0 0 1 0 0 0 1 1 2 3 4"})
    reject(decode(model(object(1),item(1," transform=\""+string(m)+"\""))));
  for (auto pre : {"<!DOCTYPE model>","<!DOCTYPE model SYSTEM 'file:///absent'>",
                   "<!DOCTYPE model [<!ENTITY q 'x'>]>","<?xml version='1.0' encoding='iso-8859-1'?>"})
    reject(decode(pre+model(),1));
  reject(decode(string("\xff\xfe<\0",4)+model()));
  reject(decode("<!DOCTYPE model [<!ENTITY e '1'>]>"+change(model(),"x=\"1\"","x=\"&e;\"")));
  reject(decode(change(model(),"x=\"1\"","x=\"&no;\"")));
  reject(read({{"_rels/.rels","<!DOCTYPE Relationships>"+rels(root)},{root,model()}}));
  EXPECT_TRUE(decode("\xef\xbb\xbf<?xml version='1.0' encoding='utf-8'?>"+model(),1));
}

TEST(ThreeMf, ExpansionAndParserBudgets) {
  RecordProperty("req","ADR-0068");
  auto nested = [](int depth, int count) {
    string objects = object(1);
    for (int i=1; i<depth; ++i) {
      string links;
      for (int k=0; k<count; ++k) links += "<component objectid=\""+std::to_string(i)+"\"/>";
      objects += object(i+1,"<components>"+links+"</components>");
    }
    return model(objects,item(depth));
  };
  auto repeated = decode(nested(10,2));
  ASSERT_TRUE(repeated);
  EXPECT_EQ(repeated->triangles(),512u);
  reject(decode(nested(32,2)),limit_id);
  EXPECT_TRUE(decode(nested(64,1)));
  reject(decode(nested(65,1)),limit_id);
  auto xml = model();
  ModelLimits limits;
  limits.buffer_bytes = 47;
  reject(decode(xml,1,limits),limit_id);
  limits.buffer_bytes = 48;
  EXPECT_TRUE(decode(xml,1,limits));
  limits.working_bytes = 4096;
  reject(decode(xml,1,limits),limit_id);
  reject(decode(change(xml,"x=\"1\"","x=\""+string(257,'0')+"\"")),limit_id);
  reject(decode(change(xml,"<resources>","<resources><x a=\""+string(2<<20,'a')+"\"/>")),limit_id);
  string deep;
  for (int i=0;i<140;++i) deep += "<x>";
  reject(decode(change(xml,"<resources>","<resources>"+deep)),limit_id);
  std::stop_source stop;
  reject(read({{root,xml}},5,{},nullptr,&stop),"am.cancelled");
  auto failure = read_3mf([](string_view) -> am::Result<PartStream> {
    return PartStream([](auto) -> am::Result<std::size_t> { return am::Error::make(am::Errc::io_error,"read").id("test"); });
  });
  reject(failure,"test");
}

TEST(ThreeMf, TruncationAndSeededDamage) {
  RecordProperty("req","ADR-0068");
  const auto xml = model();
  for (std::size_t length=0; length<xml.size(); ++length)
    EXPECT_FALSE(decode(xml.substr(0,length))) << length;
  std::mt19937 rng(138);
  for (int i=0; i<3000; ++i) {
    auto data = xml;
    data[rng()%data.size()] ^= char(1+rng()%255);
    auto a = decode(data), b = decode(data,1);
    ASSERT_EQ(a.ok(),b.ok()) << i;
    if (!a) {
      ASSERT_EQ(a.error().message_id,b.error().message_id);
      continue;
    }
    EXPECT_EQ(a->indices,b->indices);
    EXPECT_EQ(a->positions,b->positions);
    for (auto index : a->indices) ASSERT_LT(index,a->positions.size());
    for (auto p : a->positions) for (auto x : p) EXPECT_TRUE(std::isfinite(x));
  }
}
}  // namespace
