#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace pictures_test {
using std::string;
using Text = std::string_view;
inline string word(std::uint32_t n, bool le = false) {
  const char a = char(n), b = char(n>>8), c = char(n>>16), d = char(n>>24);
  return le ? string{a,b,c,d} : string{d,c,b,a};
}
inline std::uint32_t crc(Text data) {
  std::uint32_t c = UINT32_MAX;
  for (unsigned char v : data) {
    c ^= v;
    for (int i = 0; i < 8; ++i) c = (c>>1) ^ (c&1 ? 0xedb88320u : 0);
  }
  return ~c;
}
inline string stored(Text data) {
  auto n = static_cast<std::uint32_t>(data.size());
  return "\1"+word(n | ((~n&65535)<<16),true)+string(data);
}
inline string gzip(Text data) {
  return string("\x1f\x8b\x08",3)+string(7,'\0')+stored(data)+word(crc(data),true)+
         word(static_cast<std::uint32_t>(data.size()),true);
}
inline string chunk(string type, string data) {
  return word(static_cast<std::uint32_t>(data.size()))+type+data+word(crc(type+data));
}
inline string png(std::uint32_t w = 3, unsigned char red = 200) {
  string pixels(1,'\0');
  if (w < 1024) for (std::uint32_t i = 0; i < w; ++i) pixels += string{char(red),char(55),char(14)};
  std::uint32_t a = 1,b = 0;
  for (unsigned char c : pixels) { a = (a+c)%65521; b = (b+a)%65521; }
  return "\x89PNG\r\n\x1a\n"+chunk("IHDR",word(w)+word(1)+string("\x08\x02\0\0\0",5))+
         chunk("IDAT","\x78\x01"+stored(pixels)+word(a | (b<<16)))+chunk("IEND","");
}
// Baseline grayscale, one constant block with single-symbol DC and AC tables.
inline string jpeg() {
  auto marker = [](int code, string payload) {
    return string{'\xff',char(code),0,char(payload.size()+2)}+payload;
  };
  return string("\xff\xd8")+marker(219,string(1,0)+string(64,1))+
    marker(192,string{8,0,1,0,1,1,1,17,0})+
    marker(196,string{0,1}+string(16,0)+string{16,1}+string(16,0))+
    marker(218,string{1,1,0,0,63,0})+"\x3f\xff\xd9";
}
inline string gcode(Text data, int width = 3, const string& marker = "thumbnail") {
  constexpr Text alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  string encoded;
  unsigned acc = 0, bits = 0;
  for (unsigned char c : data) {
    acc = (acc<<8) | c;
    bits += 8;
    while (bits >= 6) {
      bits -= 6;
      encoded += alphabet[(acc>>bits)&63];
    }
  }
  if (bits) encoded += alphabet[(acc<<(6-bits))&63];
  while (encoded.size()%4) encoded += '=';
  return "; "+marker+" begin "+std::to_string(width)+"x1 "+std::to_string(encoded.size())+
      "\r\n; "+encoded.substr(0,12)+"\r\n; "+encoded.substr(12)+"\r\n; "+marker+" end\r\n";
}
inline string blend(bool little = true, bool wide = true, bool picture = true) {
  auto block = [&](Text code, string data) {
    return string(code)+word(static_cast<std::uint32_t>(data.size()),little)+string(wide ? 16 : 12,0)+data;
  };
  auto file = string("BLENDER")+(wide ? "-" : "_")+(little ? "v" : "V")+"305"+block("REND",string(72,0));
  if (picture) file += block("TEST",word(1,little)+word(2,little)+string("\0\0\xff\xff\xff\0\0\xff",8));
  return file+block("ENDB","");
}
inline string relationships(const string& target, bool external = false) {
  return R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)"
         R"(<Relationship Type="http://schemas.openxmlformats.org/package/2006/relationships/metadata/thumbnail" Id="a" Target=")"
         +target+(external ? "\" TargetMode=\"External" : "")+"\"/></Relationships>";
}
}  // namespace pictures_test
