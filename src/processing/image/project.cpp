#include "am/processing/image/project.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <zlib-ng.h>

namespace am::image {
namespace {
using P = PictureLimits;
using Byte = std::uint8_t;
using Bytes = std::span<const Byte>;
using Buffer = std::vector<Byte>;
using Text = std::string_view;
struct Reject { const char* reason; };
[[noreturn]] void bad() { throw Reject{"decode_failed"}; }
[[noreturn]] void limit() { throw Reject{"too_large"}; }
[[noreturn]] void absent() { throw Reject{"no_image"}; }
void check(std::stop_token stop) {
  if (stop.stop_requested()) throw Error::make(Errc::cancelled,"Picture cancelled").id("am.cancelled");
}
std::uint32_t number(Bytes b, bool little = false) {
  if (b.size() < 4) bad();
  const auto *p = b.data();
  return little ? p[0] | (p[1]<<8) | (p[2]<<16) | (std::uint32_t(p[3])<<24)
                : p[3] | (p[2]<<8) | (p[1]<<16) | (std::uint32_t(p[0])<<24);
}
Text text(Bytes bytes) {
  return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};
}
struct Size {
  std::uint32_t w = 0, h = 0;
  std::uint64_t area() const { return std::uint64_t(w)*h; }
  void validate(Limits bounds) const {
    if (!w || !h) bad();
    if (area() > std::min(bounds.max_pixels,P::pixels)) limit();
  }
};

// Compact only after consuming a block. A failed PNG probe can resume one
// byte past its signature, including inside a truncated, overlong chunk.
class Input {
 public:
  Input(const PictureStream& read, std::stop_token stop) : read_(read), stop_(stop) {}
  Bytes peek(std::size_t count) {
    if (count > P::encoded) limit();
    while (!eof_ && data_.size()-offset_ < count) {
      check(stop_);
      if (offset_ >= P::block) {
        data_.erase(data_.begin(),data_.begin()+static_cast<std::ptrdiff_t>(offset_));
        offset_ = 0;
      }
      const auto size = data_.size();
      data_.resize(size+P::block);
      auto n = read_(std::span(data_).subspan(size));
      if (!n) throw n.error();
      if (*n > P::block) bad();
      if (*n > P::manual-total_) limit();
      total_ += *n;
      data_.resize(size+*n);
      eof_ = !*n;
    }
    return Bytes(data_).subspan(offset_);
  }
  Bytes take(std::size_t count) {
    auto bytes = peek(count);
    if (bytes.size() < count) bad();
    offset_ += count;
    return bytes.first(count);
  }
  void skip(std::size_t count) {
    while (count) {
      check(stop_);
      const auto n = std::min(count,P::block);
      take(n);
      count -= n;
    }
  }
  void finish() {
    for (;;) {
      check(stop_);
      const auto bytes = peek(1);
      if (bytes.empty()) return;
      offset_ += bytes.size();
    }
  }
 private:
  const PictureStream& read_;
  std::stop_token stop_;
  Buffer data_;
  std::size_t offset_ = 0;
  std::uint64_t total_ = 0;
  bool eof_ = false;
};

struct Inflate {
  zng_stream stream{};
  explicit Inflate(int window) {
    if (zng_inflateInit2(&stream,window) != Z_OK) throw std::bad_alloc{};
  }
  ~Inflate() { zng_inflateEnd(&stream); }
  bool run(Bytes in, std::span<Byte> out) {
    stream.next_in = in.data();
    stream.avail_in = static_cast<std::uint32_t>(in.size());
    stream.next_out = out.data();
    stream.avail_out = static_cast<std::uint32_t>(out.size());
    const auto status = zng_inflate(&stream,Z_NO_FLUSH);
    if (status == Z_MEM_ERROR) throw std::bad_alloc{};
    if (status == Z_STREAM_END) return true;
    if (status != Z_OK || (stream.avail_in == in.size() && stream.avail_out == out.size())) bad();
    return false;
  }
};

// Check the zlib stream before stb expands it. Even an image with a tiny
// IHDR can otherwise request arbitrary amounts of decompression memory.
struct PngData {
  Inflate decoder{15};
  Buffer scratch = Buffer(P::block);
  std::uint64_t remaining = 0;
  bool ended = false;
  void write(Bytes chunk, std::stop_token stop) {
    while (!chunk.empty()) {
      check(stop);
      if (ended) bad();
      const auto block = chunk.first(std::min(P::block,chunk.size()));
      ended = decoder.run(block,scratch);
      const auto produced = scratch.size()-decoder.stream.avail_out;
      if (produced > remaining) bad();
      remaining -= produced;
      chunk = chunk.subspan(block.size()-decoder.stream.avail_in);
    }
  }
};

constexpr Text png_magic = "\x89PNG\r\n\x1a\n";
struct Picture { Size size; std::size_t length; };
Picture png(auto peek, Limits bounds, std::size_t& remaining, std::stop_token stop) {
  std::size_t pos = png_magic.size();
  Size size;
  bool idat = false, after = false, palette = false;
  PngData data;
  for (std::size_t i = 0; i < P::chunks; ++i) {
    check(stop);
    if (pos > P::encoded-12) limit();
    auto header = peek(pos+8);
    if (header.size() < pos+8) bad();
    auto length = number(header.subspan(pos));
    if (length > P::encoded-pos-12 || remaining < length+12) limit();
    const auto end = pos+12+length;
    auto bytes = peek(end);
    if (bytes.size() < end) bad();
    remaining -= length+12;
    auto covered = bytes.subspan(pos+4,4+length);
    const auto type = text(covered.first(4));
    for (char c : type) {
      check(stop);
      if (!(c >= 'A' && c <= 'Z') && !(c >= 'a' && c <= 'z')) bad();
    }
    std::uint32_t crc = 0;
    for (auto part = covered; !part.empty();) {
      check(stop);
      auto block = part.first(std::min(part.size(),P::block));
      crc = zng_crc32_z(crc,block.data(),block.size());
      part = part.subspan(block.size());
    }
    if (crc != number(bytes.subspan(end-4))) bad();
    const auto payload = covered.subspan(4);
    if (!i) {
      if (type != "IHDR" || length != 13) bad();
      size = {number(payload),number(payload.subspan(4))};
      size.validate(bounds);
      if (payload[10] || payload[11] || payload[12] > 1) bad();
      // At most 16 bits per channel, four channels and one filter per pass row.
      data.remaining = size.area()*8 + std::uint64_t(size.h)*7;
    } else if (type == "IDAT") {
      if (after) bad();
      idat = true;
      data.write(payload,stop);
    } else if (type == "IEND") {
      if (length || !idat || !data.ended) bad();
      return {size,end};
    } else if (type == "PLTE") {
      if (palette || idat || !length || length%3 || length > 768) bad();
      palette = true;
    } else {
      if (type[0] < 'a') bad();
      if (idat) after = true;
    }
    pos = end;
  }
  limit();
}

Size jpeg(Bytes bytes, Limits bounds, std::stop_token stop) {
  if (bytes.size() < 4 || bytes[0] != 255 || bytes[1] != 216) bad();
  Size size;
  bool scan = false;
  std::size_t at = 2;
  for (std::size_t i = 0; at < bytes.size() && i < P::chunks; ++i) {
    check(stop);
    if (bytes[at++] != 255) bad();
    while (at < bytes.size() && bytes[at] == 255) { check(stop); ++at; }
    if (at == bytes.size()) bad();
    const auto marker = bytes[at++];
    if (marker == 217 && scan && at == bytes.size()) return size;
    if (marker == 216 || marker == 217 || !marker || bytes.size()-at < 2) bad();
    const auto n = std::size_t(bytes[at])*256+bytes[at+1];
    if (n < 2 || n > bytes.size()-at) bad();
    if (marker == 192 || marker == 193 || marker == 194) {
      if (size.w || n < 8) bad();
      size = {bytes[at+5]*256u + bytes[at+6],bytes[at+3]*256u + bytes[at+4]};
      size.validate(bounds);
    }
    at += n;
    if (marker == 218) {
      if (!size.w) bad();
      scan = true;
      while (at < bytes.size()) {
        check(stop);
        if (bytes[at] != 255) { ++at; continue; }
        if (at+1 == bytes.size()) bad();
        const auto code = bytes[at+1];
        if (code != 0 && (code < 208 || code > 215)) break;
        at += 2;
      }
    }
  }
  bad();
}
Reduced decode(Bytes bytes, Limits bounds, std::stop_token stop) {
  check(stop);
  bounds.max_pixels = std::min(bounds.max_pixels,P::pixels);
  auto result = raster(std::as_bytes(bytes),512,bounds,stop);
  if (!result) throw result.error();
  if (!result->reason.empty()) bad();
  return std::move(*result);
}
Reduced encoded(Bytes bytes, Limits bounds, Size expected, std::stop_token stop) {
  if (bytes.size() > bounds.max_bytes || bytes.size() > P::encoded) limit();
  Size size;
  if (text(bytes).starts_with(png_magic)) {
    auto budget = P::total;
    const auto image = png([&](auto) { return bytes; },bounds,budget,stop);
    if (image.length != bytes.size()) bad();
    size = image.size;
  } else size = jpeg(bytes,bounds,stop);
  if (expected.w && (expected.w != size.w || expected.h != size.h)) bad();
  return decode(bytes,bounds,stop);
}

Reduced lychee(Input& input, Limits bounds, std::stop_token stop) {
  std::size_t count = 0, budget = P::total;
  Reduced result{{},"no_image"};
  for (;;) {
    check(stop);
    auto bytes = input.peek(png_magic.size());
    if (bytes.size() < png_magic.size()) return result;
    const auto length = std::min(P::block,bytes.size()-png_magic.size()+1);
    const auto offset = text(bytes.first(length)).find(png_magic.front());
    if (offset != 0) {
      input.skip(offset == Text::npos ? length : offset);
      continue;
    }
    if (text(bytes).starts_with(png_magic)) {
      if (++count > P::candidates) limit();
      try {
        auto image = png([&](auto n) { return input.peek(n); },bounds,budget,stop);
        if (image.length > bounds.max_bytes) limit();
        return decode(input.peek(image.length).first(image.length),bounds,stop);
      } catch (Reject e) {
        result.reason = e.reason;
      }
    }
    input.skip(1);
  }
}

Text trim(Text t) {
  const auto first = t.find_first_not_of(" \t\r");
  if (first == Text::npos) return {};
  return t.substr(first,t.find_last_not_of(" \t\r")-first+1);
}
bool decimal(Text& t, std::uint32_t& v) {
  if (t.empty()) return false;
  auto r = std::from_chars(t.data(),t.data()+t.size(),v);
  if (r.ec != std::errc{}) return false;
  t.remove_prefix(static_cast<std::size_t>(r.ptr-t.data()));
  return v != 0;
}
struct Base64 {
  Buffer bytes;
  unsigned acc = 0, bits = 0, padding = 0;
  std::size_t count = 0;
  void append(Text t, std::size_t expected, std::stop_token stop) {
    constexpr Text alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (char c : t) {
      check(stop);
      if (c == ' ' || c == '\t') continue;
      if (++count > expected) bad();
      if (c == '=') {
        if (++padding > 2) bad();
        continue;
      }
      const auto n = alphabet.find(c);
      if (n == Text::npos || padding) bad();
      acc = (acc<<6) | static_cast<unsigned>(n);
      bits += 6;
      if (bits >= 8) {
        if (bytes.size() == P::encoded) limit();
        bits -= 8;
        bytes.push_back(static_cast<Byte>(acc>>bits));
        acc &= (1u<<bits)-1;
      }
    }
  }
};
Reduced gcode(Input& input, Limits bounds, std::stop_token stop) {
  Reduced best{{},"no_image"};
  std::uint64_t area = 0;
  std::size_t count = 0, remaining = P::total;
  Size declared;
  std::uint32_t length = 0;
  Base64 code;
  Text end;
  auto line = [&](Text s) {
    s = trim(s);
    if (!s.starts_with(';')) {
      if (!end.empty()) bad();
      return;
    }
    s = trim(s.substr(1));
    if (s.starts_with("thumbnail begin ") || s.starts_with("thumbnail_JPG begin ")) {
      if (++count > P::candidates) limit();
      const bool jpg = s.starts_with("thumbnail_JPG");
      s = trim(s.substr(s.find("begin ")+6));
      if (!decimal(s,declared.w) || !s.starts_with('x')) bad();
      s.remove_prefix(1);
      if (!decimal(s,declared.h) || s.empty() || (s.front() != ' ' && s.front() != '\t')) bad();
      declared.validate(bounds);
      s = trim(s);
      if (!decimal(s,length) || !s.empty() || length%4) bad();
      const auto maximum = std::size_t(length/4)*3;
      if (maximum > P::encoded+2 || maximum > remaining) limit();
      remaining -= maximum;
      code = {};
      end = jpg ? "thumbnail_JPG end" : "thumbnail end";
    } else if (!end.empty()) {
      if (s != end) return code.append(s,length,stop);
      end = {};
      if (code.count != length || code.acc || code.bits != code.padding*2) bad();
      if (declared.area() > area) {
        best = encoded(code.bytes,bounds,declared,stop);
        area = declared.area();
      }
    }
  };
  std::string pending;
  bool overflow = false;
  for (;;) {
    check(stop);
    auto chunk = input.peek(1);
    if (chunk.empty() && pending.empty()) break;
    const auto n = text(chunk).find('\n');
    const auto len = n == Text::npos ? chunk.size() : n;
    overflow |= len > P::line-pending.size();
    if (!overflow) pending.append(text(chunk).substr(0,len));
    input.skip(len+(n!=Text::npos));
    if (n == Text::npos && !chunk.empty()) continue;
    try {
      if (overflow) limit();
      line(pending);
    } catch (Reject e) {
      end = {};
      if (!area) best.reason = e.reason;
      if (count > P::candidates) break;
    }
    pending.clear();
    overflow = false;
  }
  if (!area && !end.empty()) bad();
  return best;
}

Reduced blend_blocks(Input& input, Limits bounds, std::stop_token stop) {
  auto header = text(input.take(12));
  if (!header.starts_with("BLENDER") || (header[7] != '_' && header[7] != '-') ||
      (header[8] != 'v' && header[8] != 'V') || header.substr(9).find_first_not_of("0123456789") != Text::npos)
    bad();
  const auto block = header[7] == '_' ? 20u : 24u;
  const bool little = header[8] == 'v';
  for (std::size_t i = 0; i < P::chunks; ++i) {
    check(stop);
    auto b = input.take(block);
    auto code = text(b.first(4));
    auto n = number(b.subspan(4),little);
    if (n > INT32_MAX) bad();
    if (code == "REND") {
      input.skip(n);
      continue;
    }
    if (code != "TEST") absent();
    if (n < 8) bad();
    if (n > P::encoded || n > bounds.max_bytes) limit();
    auto dims = input.take(8);
    Size size{number(dims,little),number(dims.subspan(4),little)};
    size.validate(bounds);
    if (size.area()*4 != n-8) bad();
    Raster src{static_cast<int>(size.w),static_cast<int>(size.h),{}};
    src.rgba.resize(n-8);
    const auto stride = size.w*4;
    for (auto row = size.h; row; --row) {
      check(stop);
      auto line = input.take(stride);
      std::memcpy(src.rgba.data()+(row-1)*stride,line.data(),stride);
    }
    auto result = fit_picture(src,512,stop);
    if (!result) throw result.error();
    return {std::move(*result),{}};
  }
  limit();
}

Reduced blender(Input& input, Limits bounds, std::stop_token stop) {
  if (!text(input.peek(2)).starts_with("\x1f\x8b")) return blend_blocks(input,bounds,stop);
  Inflate gzip(15+16);
  bool done = false;
  std::uint64_t left = P::inflated;
  PictureStream inflate = [&](std::span<Byte> out) -> Result<std::size_t> {
    while (!done) {
      check(stop);
      auto data = input.peek(1);
      if (data.empty()) bad();
      done = gzip.run(data,out);
      input.skip(data.size()-gzip.stream.avail_in);
      const auto n = out.size()-gzip.stream.avail_out;
      if (n > left) limit();
      left -= n;
      if (done && !input.peek(1).empty()) bad();
      if (n) return n;
    }
    return std::size_t{};
  };
  Input unpacked(inflate,stop);
  Reduced result;
  try {
    result = blend_blocks(unpacked,bounds,stop);
  } catch (Reject e) {
    if (Text(e.reason) != "no_image") throw;
    result.reason = e.reason;
  }
  unpacked.finish();
  return result;
}
Result<Reduced> guarded(auto fn) {
  try {
    return fn();
  } catch (Reject e) {
    return Reduced{{},e.reason};
  } catch (const Error& err) {
    return err;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted,"Picture allocation failed").id("am.catalog.out_of_memory");
  } catch (...) {
    return Error::make(Errc::internal,"Picture read failed").id("am.catalog.error");
  }
}
}  // namespace

Result<Reduced> encoded_picture(Bytes bytes, Limits bounds, std::stop_token stop) {
  return guarded([&] { check(stop); return encoded(bytes,bounds,{},stop); });
}

Result<Reduced> project_picture(Project type, const PictureStream& read, Limits bounds, std::stop_token stop) {
  return guarded([&] {
    check(stop);
    Input input(read,stop);
    Reduced result;
    try {
      switch (type) {
        case Project::lychee: result = lychee(input,bounds,stop); break;
        case Project::blender: result = blender(input,bounds,stop); break;
        case Project::gcode: result = gcode(input,bounds,stop); break;
        default: bad();
      }
    } catch (Reject e) { result.reason = e.reason; }
    input.finish();
    check(stop);
    return result;
  });
}
}  // namespace am::image
