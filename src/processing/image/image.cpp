#include "am/processing/image/image.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <limits>
#include <memory>

#include "am/processing/image/project.hpp"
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
#include <webp/encode.h>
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
      for (int x = 0; x < Width; ++x) sums_[y * Width + x] /= (xs_[x + 1] - xs_[x]) * (ys_[y + 1] - ys_[y]);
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
namespace {
template <class Consumer>
Result<Features> decode_pixels(std::span<const std::byte> bytes, Limits limits, Consumer consume) {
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
    return consume(std::as_bytes(std::span(pixels, static_cast<std::size_t>(out.w) * out.h * 4)), out.w, out.h);
#else
    (void)limits;
    (void)consume;
    return out;
#endif
  } catch (...) {
    return failure();
  }
}
Error invalid_image() { return Error::make(Errc::corrupt_data, "Invalid thumbnail").id("am.features.failed"); }
Error cancelled() { return Error::make(Errc::cancelled, "Thumbnail cancelled").id("am.cancelled"); }

// Integer overlap weights in units of 1/destination_dimension. Accumulate
// premultiplied color so transparent texels cannot introduce color fringes.
Result<Features> resample(std::span<const std::byte> src, int w, int h, Raster& out, int size, std::stop_token stop) {
  const auto longest = std::max(w, h);
  const auto dimension = [&](std::int64_t n) {
    return longest <= size ? static_cast<int>(n) : std::max(1, static_cast<int>((n * size + longest / 2) / longest));
  };
  const int dw = out.width = dimension(w), dh = out.height = dimension(h);
  if (longest <= size) {
    out.rgba.assign(src.begin(), src.end());
    return Features{};
  }
  out.rgba.resize(static_cast<std::size_t>(dw) * dh * 4);
  const auto area = std::uint64_t(w) * h;
  for (int y = 0; y < dh; ++y) {
    const auto y0 = std::int64_t(y) * h, y1 = y0 + h;
    for (int x = 0; x < dw; ++x) {
      const auto x0 = std::int64_t(x) * w, x1 = x0 + w;
      std::uint64_t sum[4]{};
      for (auto j = y0 / dh; j * dh < y1; ++j) {
        if (stop.stop_requested()) return cancelled();
        const auto dy = std::min(y1, (j + 1) * dh) - std::max(y0, j * dh);
        for (auto i = x0 / dw; i * dw < x1; ++i) {
          const auto dx = std::min(x1, (i + 1) * dw) - std::max(x0, i * dw);
          const auto* p = src.data() + (j * w + i) * 4;
          const auto weight = std::uint64_t(dx * dy) * u(p[3]);
          for (int c = 0; c < 3; ++c) sum[c] += weight * u(p[c]);
          sum[3] += weight;
        }
      }
      auto* p = out.rgba.data() + (y * dw + x) * 4;
      if (sum[3])
        for (int c = 0; c < 3; ++c) p[c] = std::byte((sum[c] + sum[3] / 2) / sum[3]);
      p[3] = std::byte((sum[3] + area / 2) / area);
    }
  }
  return Features{};
}
}  // namespace

Result<Raster> fit_picture(const Raster& src, int edge, std::stop_token stop) {
  try {
    if (edge <= 0 || src.width <= 0 || src.height <= 0 ||
        std::uint64_t(src.width) * src.height * 4 != src.rgba.size()) return invalid_image();
    Raster result;
    auto status = resample(src.rgba,src.width,src.height,result,edge,stop);
    if (!status) return status.error();
    return result;
  } catch (...) { return failure(); }
}

Result<Features> decode(std::span<const std::byte> bytes, Limits limits) {
  return decode_pixels(bytes, limits, hash_rgba);
}
bool supports_thumbnail(std::span<const std::byte> header) noexcept {
  return recognizes(header) && !unsupported(header);
}
Result<Reduced> reduce(std::span<const std::byte> source, int size, Limits limits, std::stop_token stop) {
  if (size != 256 && size != 512) return invalid_image();
  return raster(source, size, limits, stop);
}
Result<Reduced> raster(std::span<const std::byte> source, int size, Limits limits, std::stop_token stop) {
  try {
    if (size <= 0) return invalid_image();
    if (stop.stop_requested()) return cancelled();
    Reduced out;
    auto status = decode_pixels(
        source, limits, [&](auto bytes, int w, int h) { return resample(bytes, w, h, out.pixels, size, stop); });
    if (!status) return status.error();
    if (out.pixels.rgba.empty())
      out.reason = status->status == "limit_exceeded" ? "too_large"
                   : status->status == "unsupported"  ? "unsupported"
                                                      : "decode_failed";
    return out;
  } catch (...) {
    return failure();
  }
}
Result<std::vector<std::byte>> encode_thumbnail(const Raster& r) {
#if AM_IMAGES_ENABLED
  try {
    if (r.width < 1 || r.height < 1 || r.width > 512 || r.height > 512 ||
        r.rgba.size() != static_cast<std::size_t>(r.width) * r.height * 4)
      return invalid_image();
    std::uint8_t* data = nullptr;
    const auto n = WebPEncodeRGBA(reinterpret_cast<const std::uint8_t*>(r.rgba.data()), r.width, r.height, r.width * 4,
                                  80.0f, &data);
    const std::unique_ptr<std::uint8_t, decltype(&WebPFree)> owner(data, WebPFree);
    if (!n || !data) return failure();
    const auto bytes = std::as_bytes(std::span(data, n));
    return std::vector<std::byte>(bytes.begin(), bytes.end());
  } catch (...) {
    return failure();
  }
#else
  (void)r;
  return Error::make(Errc::unsupported, "Image encoder unavailable").id("am.features.unsupported_build");
#endif
}
Result<Raster> read_thumbnail(std::span<const std::byte> bytes, int size) {
  if (!webp(bytes) || (size != 256 && size != 512)) return invalid_image();
#if AM_IMAGES_ENABLED
  try {
    Raster r;
    const auto* input = reinterpret_cast<const std::uint8_t*>(bytes.data());
    WebPBitstreamFeatures info{};
    if (WebPGetFeatures(input, bytes.size(), &info) != VP8_STATUS_OK || info.has_animation || info.width < 1 ||
        info.height < 1 || info.width > size || info.height > size)
      return invalid_image();
    r.width = info.width;
    r.height = info.height;
    r.rgba.resize(static_cast<std::size_t>(r.width) * r.height * 4);
    if (!WebPDecodeRGBAInto(input, bytes.size(), reinterpret_cast<std::uint8_t*>(r.rgba.data()), r.rgba.size(),
                            r.width * 4))
      return invalid_image();
    return r;
  } catch (...) {
    return failure();
  }
#else
  return Error::make(Errc::unsupported, "Image decoder unavailable").id("am.features.unsupported_build");
#endif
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
