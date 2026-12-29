#include <gtest/gtest.h>

#include <bit>
#include <filesystem>
#include <fstream>

#include "../fixtures/images/reference.hpp"
#include "am/processing/image/image.hpp"
namespace {
std::vector<std::byte> image_bytes(const std::string& name) {
  std::ifstream input(std::filesystem::path(AM_IMAGE_FIXTURES) / name, std::ios::binary);
  const std::vector<char> chars{std::istreambuf_iterator<char>(input), {}};
  std::vector<std::byte> out;
  for (char c : chars) out.push_back(static_cast<std::byte>(c));
  return out;
}
TEST(Image, IndependentReferenceAndAlphaAreDeterministic) {
  RecordProperty("req", "K-40|K-41|K-70|K-84");
  for (std::size_t n = 0; n < 3; ++n) {
    const auto raw = image_bytes("reference-" + std::to_string(n) + ".rgba");
    ASSERT_EQ(raw.size(), 128u * 96u * 4u);
    auto result = am::image::hash_rgba(raw, 128, 96);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->phash, image_reference[n][0]);
    EXPECT_EQ(result->dhash, image_reference[n][1]);
  }
  std::vector<std::byte> transparent(32 * 32 * 4), white(32 * 32 * 4, std::byte{255});
  EXPECT_EQ(am::image::hash_rgba(transparent, 32, 32)->phash, am::image::hash_rgba(white, 32, 32)->phash);
  EXPECT_EQ(am::image::hash_rgba(transparent, 32, 32)->dhash, am::image::hash_rgba(white, 32, 32)->dhash);
}
TEST(Image, FormatsDamageLimitsAndDecoderStub) {
  RecordProperty("req", "K-40|K-41|K-70|K-84");
  if (!am::image::available()) {
    const auto result = am::image::decode(image_bytes("reference-0.png"));
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().message_id, "am.features.unsupported_build");
    return;
  }
  for (const auto* name : {"reference-0.png", "base.jpg", "base.bmp", "base.tga", "base.webp", "animated.gif"}) {
    const auto result = am::image::decode(image_bytes(name));
    ASSERT_TRUE(result) << name;
    EXPECT_EQ(result->status, "ok") << name;
    EXPECT_EQ(result->w, 128);
    EXPECT_EQ(result->h, 96);
  }
  for (const auto* name : {"truncated.png", "corrupt.jpg"}) {
    auto r = am::image::decode(image_bytes(name));
    ASSERT_TRUE(r);
    EXPECT_EQ(r->status, "corrupt");
  }
  for (const auto* name : {"unsupported.psd", "unsupported.tiff"}) {
    auto r = am::image::decode(image_bytes(name));
    ASSERT_TRUE(r);
    EXPECT_EQ(r->status, "unsupported");
  }
  const auto bytes = image_bytes("reference-0.png");
  am::image::Limits limits;
  limits.max_pixels = 100;
  EXPECT_EQ(am::image::decode(bytes, limits)->status, "limit_exceeded");
  limits.max_pixels = 100000000;
  limits.max_bytes = 16;
  EXPECT_EQ(am::image::decode(bytes, limits)->status, "limit_exceeded");
  EXPECT_EQ(am::image::decode(image_bytes("animated.gif"))->phash,
            am::image::decode(image_bytes("gif-first.png"))->phash);
  for (std::size_t n = 0; n < 3; ++n) {
    auto r = am::image::decode(image_bytes("reference-" + std::to_string(n) + ".png"));
    ASSERT_TRUE(r);
    EXPECT_EQ(r->phash, image_reference[n][0]);
    EXPECT_EQ(r->dhash, image_reference[n][1]);
  }
  const auto original = am::image::decode(bytes)->phash;
  EXPECT_LE(std::popcount(original ^ am::image::decode(image_bytes("base.jpg"))->phash), 6);
  EXPECT_LE(std::popcount(original ^ am::image::decode(image_bytes("half.jpg"))->phash), 6);
  EXPECT_GE(std::popcount(original ^ am::image::decode(image_bytes("reference-1.png"))->phash), 15);
  EXPECT_GE(std::popcount(original ^ am::image::decode(image_bytes("reference-2.png"))->phash), 15);
}
}  // namespace
