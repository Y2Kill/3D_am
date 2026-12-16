#include "am/processing/image/image.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <limits>
#include <memory>

#include "dct_basis.hpp"
#if AM_IMAGES_ENABLED
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_ONLY_TGA
#define STBI_NO_STDIO
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#include <webp/decode.h>
#endif

namespace am::image {
namespace {
Error failure() { return Error::make(Errc::resource_exhausted, "Image allocation failed").id("am.features.failed"); }
unsigned u(std::byte b) { return std::to_integer<unsigned>(b); }
bool prefix(std::span<const std::byte> b, std::initializer_list<unsigned> p) {
  return b.size() >= p.size() && std::equal(p.begin(), p.end(), b.begin(), [](auto a, auto c) { return a == u(c); });
}
bool webp(std::span<const std::byte> b) {
  return prefix(b, {'R', 'I', 'F', 'F'}) && b.size() >= 12 && u(b[8]) == 'W' && u(b[9]) == 'E' && u(b[10]) == 'B' &&
         u(b[11]) == 'P';
}
bool unsupported(std::span<const std::byte> b) {
  return prefix(b, {'I', 'I', 42, 0}) || prefix(b, {'M', 'M', 0, 42}) || prefix(b, {'8', 'B', 'P', 'S'});
}
// Scatter in source row order. Each cell must see exactly the v1 sequence
// of additions, including the order of the two overlap multiplications.
template <int Width, int Height>
class AreaGrid {
  double xs_[Width + 1], ys_[Height + 1], overlap_[Height];
  int left_ = 0, top_ = 0, bottom_ = 0;
  std::array<double, Width * Height> sums_{};

 public:
  AreaGrid(int w, int h) {
    for (int i = 0; i <= Width; ++i) xs_[i] = double(i) * w / Width;
    for (int i = 0; i <= Height; ++i) ys_[i] = double(i) * h / Height;
  }
  void begin_row(int y) {
    left_ = 0;
    while (ys_[top_ + 1] <= y) ++top_;
    bottom_ = top_;
    while (bottom_ < Height && ys_[bottom_] < y + 1) {
      overlap_[bottom_] = std::min(ys_[bottom_ + 1], double(y + 1)) - std::max(ys_[bottom_], double(y));
      ++bottom_;
    }
  }
  void add(int x, double gray) {
    while (xs_[left_ + 1] <= x) ++left_;
    for (int i = left_; i < Width && xs_[i] < x + 1; ++i) {
      const double dx = std::min(xs_[i + 1], double(x + 1)) - std::max(xs_[i], double(x));
      for (int j = top_; j < bottom_; ++j) sums_[j * Width + i] += gray * dx * overlap_[j];
    }
  }
  const auto& finish() {
    for (int y = 0; y < Height; ++y)
      for (int x = 0; x < Width; ++x)
        sums_[y * Width + x] /= (xs_[x + 1] - xs_[x]) * (ys_[y + 1] - ys_[y]);
    return sums_;
  }
};
}  // namespace
bool available() noexcept { return AM_IMAGES_ENABLED != 0; }
bool recognizes(std::span<const std::byte> b) noexcept {
  if (prefix(b, {137, 'P', 'N', 'G', 13, 10, 26, 10}) || prefix(b, {255, 216, 255}) ||
      prefix(b, {'G', 'I', 'F', '8'}) || prefix(b, {'B', 'M'}) || webp(b) || unsupported(b))
    return true;
  // TGA has no magic. Validate the fixed header, including reserved fields.
  if (b.size() < 18 || u(b[1]) > 1 || (u(b[17]) & 192)) return false;
  const auto type = u(b[2]), depth = u(b[16]);
  const auto w = u(b[12]) + (u(b[13]) << 8), h = u(b[14]) + (u(b[15]) << 8);
  return w && h &&
         ((type == 2 || type == 10)   ? u(b[1]) == 0 && (depth == 16 || depth == 24 || depth == 32)
          : (type == 3 || type == 11) ? u(b[1]) == 0 && (depth == 8 || depth == 16)
                                      : (type == 1 || type == 9) && u(b[1]) == 1 && (depth == 8 || depth == 16));
}
Result<Features> hash_rgba(std::span<const std::byte> rgba, int w, int h) {
  try {
    if (w <= 0 || h <= 0 || std::uint64_t(w) * std::uint64_t(h) > rgba.size() / 4)
      return Error::make(Errc::invalid_argument, "Invalid image dimensions").id("am.features.options_invalid");
    AreaGrid<32, 32> phash(w, h);
    AreaGrid<9, 8> dhash(w, h);
    std::size_t i = 0;
    for (int y = 0; y < h; ++y) {
      phash.begin_row(y);
      dhash.begin_row(y);
      for (int x = 0; x < w; ++x, i += 4) {
        const double a = u(rgba[i + 3]);
        auto channel = [&](std::size_t n) { return (u(rgba[i + n]) * a + 255.0 * (255.0 - a)) / 255.0; };
        const double gray = 0.299 * channel(0) + 0.587 * channel(1) + 0.114 * channel(2);
        phash.add(x, gray);
        dhash.add(x, gray);
      }
    }
    const auto& small = phash.finish();
    const auto& cosines = detail::dct_basis;
    std::array<double, 64> coefficients{};
    for (int row = 0; row < 8; ++row)
      for (int col = 0; col < 8; ++col) {
        double value = 0;
        for (int y = 0; y < 32; ++y) {
          double horizontal = 0;
          for (int x = 0; x < 32; ++x) horizontal += small[static_cast<std::size_t>(y * 32 + x)] * cosines[col][x];
          value += horizontal * cosines[row][y];
        }
        coefficients[static_cast<std::size_t>(8 * row + col)] = value;
      }
    auto sorted = coefficients;
    std::sort(sorted.begin(), sorted.end());
    const double median = (sorted[31] + sorted[32]) / 2;
    Features out;
    out.recognized = true;
    out.status = "ok";
    out.w = w;
    out.h = h;
    for (auto c : coefficients) out.phash = (out.phash << 1) | std::uint64_t(c > median);
    const auto& difference = dhash.finish();
    for (int y = 0; y < 8; ++y)
      for (int x = 0; x < 8; ++x)
        out.dhash = (out.dhash << 1) | std::uint64_t(difference[static_cast<std::size_t>(y * 9 + x + 1)] >
                                                     difference[static_cast<std::size_t>(y * 9 + x)]);
    return out;
  } catch (...) {
    return failure();
  }
}
Result<Features> decode(std::span<const std::byte> bytes, Limits limits) {
  try {
    Features out;
    out.recognized = recognizes(bytes);
    if (!out.recognized) return out;
    if (!available())
      return Error::make(Errc::unsupported, "Image decoder unavailable").id("am.features.unsupported_build");
    if (bytes.size() > limits.max_bytes || bytes.size() > INT_MAX) {
      out.status = "limit_exceeded";
      return out;
    }
    if (unsupported(bytes)) return out;
#if AM_IMAGES_ENABLED
    const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
    const auto length = static_cast<int>(bytes.size());
    int channels = 0;
    const bool is_webp = webp(bytes);
    const bool valid = is_webp ? WebPGetInfo(data, bytes.size(), &out.w, &out.h) != 0
                               : stbi_info_from_memory(data, length, &out.w, &out.h, &channels) != 0;
    if (!valid || out.w <= 0 || out.h <= 0) {
      out.status = "corrupt";
      return out;
    }
    if (std::uint64_t(out.w) > limits.max_pixels / std::uint64_t(out.h)) {
      out.status = "limit_exceeded";
      return out;
    }
    unsigned char* pixels = is_webp ? WebPDecodeRGBA(data, bytes.size(), &out.w, &out.h)
                                    : stbi_load_from_memory(data, length, &out.w, &out.h, &channels, 4);
    if (!pixels) {
      out.status = "corrupt";
      return out;
    }
    const auto deleter = [is_webp](unsigned char* p) {
      if (is_webp)
        WebPFree(p);
      else
        stbi_image_free(p);
    };
    const std::unique_ptr<unsigned char, decltype(deleter)> owner(pixels, deleter);
    return hash_rgba(std::as_bytes(std::span(pixels, static_cast<std::size_t>(out.w) * out.h * 4)), out.w, out.h);
#else
    (void)limits;
    return out;
#endif
  } catch (...) {
    return failure();
  }
}
Result<void> Stream::write(std::span<const std::byte> chunk) {
  try {
    if (!classified_) {
      const auto n = std::min(chunk.size(), 128 - bytes_.size());
      bytes_.insert(bytes_.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(n));
      chunk = chunk.subspan(n);
      if (bytes_.size() < 128) return {};
      classified_ = true;
      recognized_ = recognizes(bytes_);
    }
    if (recognized_ && !oversized_) {
      if (bytes_.size() > limits_.max_bytes || chunk.size() > limits_.max_bytes - bytes_.size())
        oversized_ = true;
      else
        bytes_.insert(bytes_.end(), chunk.begin(), chunk.end());
    }
    return {};
  } catch (...) {
    return failure();
  }
}
Result<Features> Stream::finish() {
  if (oversized_) {
    if (!available())
      return Error::make(Errc::unsupported, "Image decoder unavailable").id("am.features.unsupported_build");
    Features out;
    out.recognized = true;
    out.status = "limit_exceeded";
    return out;
  }
  return decode(bytes_, limits_);
}
}  // namespace am::image
