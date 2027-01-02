#include <gtest/gtest.h>

#include <vector>

#include "am/foundation/text_encoding.hpp"

using namespace am::text;

namespace {
std::vector<std::uint8_t> bytes(std::initializer_list<int> v) {
  std::vector<std::uint8_t> r;
  for (int x : v) r.push_back(static_cast<std::uint8_t>(x));
  return r;
}
std::vector<std::uint8_t> bytes(std::string_view s) { return {s.begin(), s.end()}; }
}  // namespace

TEST(TextEncoding, Utf8Validation) {
  EXPECT_TRUE(is_valid_utf8(std::string_view("plain ascii")));
  EXPECT_TRUE(is_valid_utf8(std::string_view("Example – Dragon ✧ 武僧")));
  EXPECT_FALSE(is_valid_utf8(bytes({0xC0, 0xAF})));              // overlong '/'
  EXPECT_FALSE(is_valid_utf8(bytes({0xED, 0xA0, 0x80})));        // surrogate
  EXPECT_FALSE(is_valid_utf8(bytes({0xE2, 0x80})));              // truncated
  EXPECT_FALSE(is_valid_utf8(bytes({0xAF, 0xE0, 0xA8})));        // CP866 bytes
}

// UTF-8 bytes shown as CP437, as produced by tools that ignore the encoding.
TEST(TextEncoding, RepairCp437Mojibake) {
  EXPECT_EQ(repair_cp437_mojibake("Example ΓÇô Dragon ΓÇô Large Base"), "Example – Dragon – Large Base");
  EXPECT_EQ(repair_cp437_mojibake("plain"), "plain");
  EXPECT_EQ(repair_cp437_mojibake("Café"), "Café");  // 'é' is CP437 0x82: not valid UTF-8 alone -> unchanged
}

TEST(TextEncoding, GuessPrefersValidUtf8) {
  auto g = guess_name_encoding(bytes("Модель – 1_6.stl"));
  EXPECT_TRUE(g.exact);
  EXPECT_EQ(g.codepage, Codepage::utf8);
  EXPECT_EQ(g.utf8, "Модель – 1_6.stl");
}

TEST(TextEncoding, GuessCp866) {
  // "привет.stl" in CP866
  auto g = guess_name_encoding(bytes({0xAF, 0xE0, 0xA8, 0xA2, 0xA5, 0xE2, '.', 's', 't', 'l'}));
  EXPECT_FALSE(g.exact);
  EXPECT_EQ(g.codepage, Codepage::cp866);
  EXPECT_EQ(g.utf8, "привет.stl");
}

TEST(TextEncoding, GuessCp1251) {
  // "привет.stl" in CP1251
  auto g = guess_name_encoding(bytes({0xEF, 0xF0, 0xE8, 0xE2, 0xE5, 0xF2, '.', 's', 't', 'l'}));
  EXPECT_EQ(g.codepage, Codepage::cp1251);
  EXPECT_EQ(g.utf8, "привет.stl");
}

TEST(TextEncoding, AmbiguousShortNameUsesVowels) {
  // "мир" in CP1251 = EC E8 F0 — every byte is also a CP866 letter ("ьшЁ")
  auto g = guess_name_encoding(bytes({0xEC, 0xE8, 0xF0}));
  EXPECT_EQ(g.codepage, Codepage::cp1251);
  EXPECT_EQ(g.utf8, "мир");
  EXPECT_LT(g.confidence, 0.8);
}

TEST(TextEncoding, EncodeDecodeRoundTrip) {
  std::string out;
  ASSERT_TRUE(encode("Привет", Codepage::cp866, out));
  auto span = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(out.data()), out.size());
  EXPECT_EQ(decode(span, Codepage::cp866), "Привет");
  EXPECT_FALSE(encode("武", Codepage::cp1251, out));
}

TEST(TextEncoding, Base64) {
  EXPECT_EQ(to_base64(bytes("")), "");
  EXPECT_EQ(to_base64(bytes("f")), "Zg==");
  EXPECT_EQ(to_base64(bytes("fo")), "Zm8=");
  EXPECT_EQ(to_base64(bytes("foo")), "Zm9v");
  EXPECT_EQ(to_base64(bytes("foobar")), "Zm9vYmFy");
}
// A6-011. The replacement character in the compatibility table marks an undefined byte.
TEST(TextEncoding, Cp1251CannotEncodeReplacementCharacter) {
  RecordProperty("req", "ADR-0041");
  std::string out;
  EXPECT_FALSE(encode("\xef\xbf\xbd", Codepage::cp1251, out));
}

TEST(TextEncoding, Preview) {
  RecordProperty("req", "K-63");
  EXPECT_EQ(decode_preview({}, false), "");
  EXPECT_EQ(decode_preview(bytes("Plain\nТекст"), false), "Plain\nТекст");
  EXPECT_EQ(decode_preview(bytes({0xef,0xbb,0xbf,'A'}), false), "A");
  EXPECT_EQ(decode_preview(bytes({0xff,0xfe,0x3d,0xd8,0x00,0xde}), false), "😀");
  EXPECT_EQ(decode_preview(bytes({0xfe,0xff,0,65}), false), "A");
  EXPECT_EQ(decode_preview(bytes({0xef,0xf0,0xe8,0xe2,0xe5,0xf2}), false), "привет");
  EXPECT_EQ(decode_preview(bytes("Page 1\n\fPage 2"), false), "Page 1\n\fPage 2");
  EXPECT_FALSE(decode_preview(bytes({0,'A'}), false));
  EXPECT_FALSE(decode_preview(bytes({0xef,0xbb,0xbf,0xc1,0xa1}), false));
  EXPECT_FALSE(decode_preview(bytes({0x98,0xff}), false));
  EXPECT_FALSE(decode_preview(bytes({0xff,0xfe,0,0xdc}), true));
  for (auto input : {bytes({'A',0xf0,0x9f,0x98}), bytes({0xfe,0xff,0,65,0xd8,0x3d})}) {
    EXPECT_FALSE(decode_preview(input, false));
    EXPECT_EQ(decode_preview(input, true), "A");
  }
}
