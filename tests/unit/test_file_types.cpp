#include <gtest/gtest.h>

#include <regex>
#include <set>
#include <string>
#include <vector>

#include "am/domain/file_types.hpp"

namespace {
using namespace am::file_types;
using namespace std::string_view_literals;
std::string_view detect(std::string_view data) {
  return signature_id(am::manifest_signature(std::as_bytes(std::span(data)), data.size()));
}
TEST(FileTypes, RegistryIsUnambiguousAndInDisplayOrder) {
  RecordProperty("req", "ADR-0039");
  const std::regex pattern(R"(^[a-z0-9]+(\.[a-z0-9_-]+)*$)");
  std::set<std::string_view> extensions;
  std::string_view previous;
  for (const auto& type : registry) {
    EXPECT_TRUE(std::regex_match(std::string(type.id), pattern));
    if (!previous.empty()) EXPECT_TRUE(Less{}(previous, type.id));
    previous = type.id;
    for (auto ext : {type.id, type.aliases[0], type.aliases[1]}) {
      if (ext.empty()) continue;
      EXPECT_TRUE(extensions.insert(ext).second);
      EXPECT_EQ(from_path("dir.x/file." + std::string(ext)), type.id);
      EXPECT_EQ(group(ext), type.group);
    }
  }
  EXPECT_EQ(std::size(registry), 23u);
  EXPECT_EQ(extensions.size(), 28u);
  EXPECT_EQ(from_path("x.JpG"), "jpeg");
  for (auto path : {"a.stl/b", ".stl", "a.", "a.zip", ""}) EXPECT_TRUE(from_path(path).empty());
  std::set<std::string_view, Less> sorted{"jpg","image.png","custom","doc.txt","slice.a","step","mesh.obj","mp4"};
  EXPECT_EQ(std::vector<std::string_view>(sorted.begin(), sorted.end()),
            (std::vector<std::string_view>{"mesh.obj","step","slice.a","image.png","jpg","mp4","doc.txt","custom"}));
}
TEST(FileTypes, StrictSignaturesAndTruncation) {
  RecordProperty("req", "ADR-0039");
  EXPECT_EQ(detect("\xff\xd8\xff"), "jpeg");
  EXPECT_EQ(detect("\x89PNG\r\n\x1a\n"), "png");
  EXPECT_EQ(detect("GIF87a"), "gif");
  EXPECT_EQ(detect("GIF89a"), "gif");
  EXPECT_EQ(detect("RIFF\0\0\0\0WEBP"sv), "webp");
  EXPECT_EQ(detect("%PDF-"), "pdf");
  EXPECT_EQ(detect("BLENDER"), "blend");
  EXPECT_EQ(detect("\x86\0\xfd\x12"sv), "ctb");
  EXPECT_EQ(detect("\x06\x01\xfd\x12"), "ctb");
  EXPECT_EQ(detect("\x10\x08\x22\xff"), "ctb");
  EXPECT_EQ(detect("solid cube\nfacet normal"), "stl");
  std::string binary(134, '\0');
  binary.replace(0, 5, "solid");
  binary[80] = 1;
  EXPECT_EQ(detect(binary), "stl");
  binary.pop_back();
  EXPECT_TRUE(detect(binary).empty());
  for (auto bytes : {"", "GIF8", "\xff\xd8", "solid", "G28", "v 0 1 2", "BMabcdefghijklm"})
    EXPECT_TRUE(detect(bytes).empty());
}
TEST(FileTypes, Mp4ChecksBoxLengthAndSkipsMinorVersion) {
  RecordProperty("req", "ADR-0039");
  EXPECT_EQ(detect("\0\0\0\x10" "ftypmp42xxxx"sv), "mp4");
  EXPECT_EQ(detect("\0\0\0\x14" "ftypisomxxxxmp41"sv), "mp4");
  EXPECT_TRUE(detect("\0\0\0\x10" "ftypavifmp42"sv).empty());
  EXPECT_TRUE(detect("\0\0\0\x10" "ftypheicxxxxmp42"sv).empty());
  EXPECT_TRUE(detect("\0\0\0\x14" "ftypmp42xxxx"sv).empty());
  EXPECT_TRUE(detect("\0\0\0\x0f" "ftypmp42xxxx"sv).empty());
}
}  // namespace
