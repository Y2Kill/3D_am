#include <gtest/gtest.h>
#include <algorithm>
#include <cstring>
#include <map>

#include "am/processing/image/project.hpp"
#include "../support/project_pictures.hpp"
#ifdef AM_WITH_RENDER3D
#include "am/processing/geometry/three_mf.hpp"
#endif

namespace {
using namespace pictures_test;
using am::image::Project;
using am::image::Reduced;
am::image::PictureStream stream(Text data, std::size_t step = 4096) {
  return [data,step](std::span<std::uint8_t> dest) mutable -> am::Result<std::size_t> {
    auto n = std::min({data.size(),dest.size(),step});
    if (n) std::memcpy(dest.data(),data.data(),n);
    data.remove_prefix(n);
    return n;
  };
}
Reduced read_picture(Project type, Text data, std::size_t step = 4096) {
  auto result = am::image::project_picture(type,stream(data,step),{});
  if (!result) throw std::runtime_error(result.error().message_id);
  return std::move(*result);
}
TEST(ProjectPicture, LycheeStructureAndBoundaries) {
  RecordProperty("req","ADR-0018");
  auto fake = png();
  fake.back() ^= 1;
  const auto valid = png();
  const auto file = string(65532,'x')+fake+valid+png(9);
  EXPECT_EQ(read_picture(Project::lychee,file).pixels.width,3);
  EXPECT_EQ(read_picture(Project::lychee,valid,1).pixels.width,3);
  EXPECT_EQ(read_picture(Project::lychee,"junk").reason,"no_image");
  EXPECT_EQ(read_picture(Project::lychee,fake).reason,"decode_failed");
  EXPECT_EQ(read_picture(Project::lychee,png(UINT32_MAX)).reason,"too_large");
  EXPECT_EQ(read_picture(Project::lychee,valid.substr(0,33)+word(90000)+"IDAT"+valid).pixels.width,3);
  auto broken = valid;
  broken[45] ^= 1;
  EXPECT_TRUE(read_picture(Project::lychee,broken).pixels.rgba.empty());
  std::stop_source stop;
  unsigned reads = 0;
  auto result = am::image::project_picture(Project::lychee,[&](std::span<std::uint8_t> dst) -> am::Result<std::size_t> {
    if (++reads == 2) stop.request_stop();
    std::memcpy(dst.data(),valid.data(),valid.size());
    return valid.size();
  },{},stop.get_token());
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().code,am::Errc::cancelled);
  EXPECT_EQ(reads,2u);
}

TEST(ProjectPicture, GcodeCommentsSizeAndFormat) {
  RecordProperty("req","ADR-0018");
  auto valid = gcode(png());
  auto jpg = gcode(jpeg(),1,"thumbnail_JPG");
  EXPECT_EQ(read_picture(Project::gcode,jpg,2).pixels.width,1);
  EXPECT_EQ(read_picture(Project::gcode,gcode(jpeg(),1)).pixels.width,1);
  EXPECT_EQ(read_picture(Project::gcode,gcode(png(),3,"thumbnail_JPG")).pixels.width,3);
  EXPECT_EQ(read_picture(Project::gcode,jpg+valid+jpg).pixels.width,3);
  EXPECT_EQ(read_picture(Project::gcode,gcode(png(),3,"thumbnail_QOI")).reason,"no_image");
  EXPECT_EQ(read_picture(Project::gcode,"G1 X5\n"+png()).reason,"no_image");
  EXPECT_EQ(read_picture(Project::gcode,gcode(png(),7)).reason,"decode_failed");
  EXPECT_EQ(read_picture(Project::gcode,"; thumbnail begin 100000x100000 20\n").reason,"too_large");
  auto corrupt = png();
  corrupt.back() ^= 1;
  EXPECT_EQ(read_picture(Project::gcode,gcode(corrupt)).reason,"decode_failed");
  EXPECT_EQ(read_picture(Project::gcode,gcode(corrupt)+valid).pixels.width,3);
  auto short_jpg = jpeg();
  short_jpg.pop_back();
  EXPECT_EQ(read_picture(Project::gcode,gcode(short_jpg,1)).reason,"decode_failed");
  valid[valid.find("\n; ")+3] = '!';
  EXPECT_EQ(read_picture(Project::gcode,valid).reason,"decode_failed");
}

TEST(ProjectPicture, BlenderBlockOrderEndianAndGzipTrailer) {
  RecordProperty("req","ADR-0018");
  for (bool little : {true,false}) for (bool wide : {true,false}) {
    auto file = blend(little,wide);
    for (const auto& input : {file,gzip(file)}) {
      auto result = read_picture(Project::blender,input,3);
      ASSERT_EQ(result.pixels.rgba.size(),8u);
      EXPECT_EQ(result.pixels.rgba[0],std::byte{255});
      EXPECT_EQ(result.pixels.rgba[4],std::byte{0});
    }
  }
  auto data = blend();
  auto at = data.find("TEST");
  EXPECT_EQ(read_picture(Project::blender,data.substr(0,at)+data.substr(at)+data.substr(at)).pixels.height,2);
  data.replace(at+24,4,word(UINT32_MAX));
  EXPECT_EQ(read_picture(Project::blender,data).reason,"too_large");
  EXPECT_EQ(read_picture(Project::blender,blend(true,true,false)+"TEST").reason,"no_image");
  auto compressed = gzip(blend());
  compressed[compressed.size()-8] ^= 1;
  EXPECT_EQ(read_picture(Project::blender,compressed).reason,"decode_failed");
  EXPECT_EQ(read_picture(Project::blender,"\x28\xb5\x2f\xfd"+blend()).reason,"decode_failed");
  EXPECT_EQ(read_picture(Project::blender,"BLENDER17-5000000"+blend()).reason,"decode_failed");
}

#ifdef AM_WITH_RENDER3D
using Parts = std::map<string,string>;
Reduced package_picture(const Parts& files) {
  std::vector<Text> names;
  for (const auto& p : files) names.push_back(p.first);
  auto result = am::geometry::picture_3mf([&](Text name) -> am::Result<am::geometry::PartStream> {
    auto at = files.find(string(name));
    if (at == files.end()) return am::Error::make(am::Errc::not_found,"No part");
    return stream(at->second,3);
  },names,{},{});
  if (!result) throw std::runtime_error(result.error().message_id);
  return std::move(*result);
}
TEST(ProjectPicture, PackageRelationshipsAndNumberedFallback) {
  RecordProperty("req","ADR-0068");
  Parts parts{{"metadata/plate_10.png",png(10)},{"metadata/plate_2.png",png(2)},
              {"metadata/thumbnail.png",png(5)},{"other.png",png(7)}};
  EXPECT_EQ(package_picture(parts).pixels.width,2);
  auto& xml = parts["_rels/.rels"];
  xml = relationships("/OTHER.PNG");
  EXPECT_EQ(package_picture(parts).pixels.width,7);
  for (auto target : {"../other.png","missing.png","https://invalid/image.png"}) {
    xml = relationships(target);
    EXPECT_EQ(package_picture(parts).pixels.width,2);
  }
  xml = relationships("/other.png",true);
  EXPECT_EQ(package_picture(parts).pixels.width,2);
  xml = relationships("/other.png");
  parts["other.png"].back() ^= 1;
  parts["metadata/plate_2.png"] = png(UINT32_MAX);
  EXPECT_EQ(package_picture(parts).pixels.width,10);
  xml = "<!DOCTYPE test><Relationships/>";
  EXPECT_EQ(package_picture(parts).reason,"decode_failed");
  EXPECT_EQ(package_picture({{"metadata/top_1.png",png()}}).reason,"no_image");
  EXPECT_EQ(package_picture({{"metadata/plate_1_small.png",png()}}).pixels.width,3);
}
#endif

TEST(ProjectPicture, TruncationsAndByteMutations) {
  RecordProperty("req","ADR-0029");
  for (auto [type,s] : std::vector<std::pair<Project,string>>{
        {Project::lychee,png()},{Project::blender,gzip(blend())},{Project::blender,blend()},
        {Project::gcode,gcode(png())},{Project::gcode,gcode(jpeg(),1)}}) {
    for (std::size_t i = 0; i < s.size(); ++i) {
      const auto short_file = read_picture(type,Text(s).substr(0,i));
      if (type == Project::lychee || (type == Project::blender && s[0] != 'B')) {
        ASSERT_TRUE(short_file.pixels.rgba.empty()) << i;
      }
      for (int bit = 0; bit < 8; ++bit) {
        s[i] ^= char(1<<bit);
        auto value = read_picture(type,s);
        ASSERT_EQ(value.reason.empty(),!value.pixels.rgba.empty());
        s[i] ^= char(1<<bit);
      }
    }
  }
#ifdef AM_WITH_RENDER3D
  for (auto [key,s] : Parts{{"_rels/.rels",relationships("/foo.png")},{"metadata/plate_1.png",png()}}) {
    for (std::size_t i = 0; i < s.size(); ++i) {
      EXPECT_TRUE(package_picture({{key,s.substr(0,i)}}).pixels.rgba.empty());
      s[i] ^= '\xff';
      (void)package_picture({{key,s}});
      s[i] ^= '\xff';
    }
  }
#endif
}
}  // namespace
