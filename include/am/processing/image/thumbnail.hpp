#pragma once

#include <stop_token>

#include "am/processing/image/image.hpp"

namespace am::image {
struct Raster {
  int width = 0, height = 0;
  std::vector<std::byte> rgba;
};

struct Reduced {
  Raster pixels;
  std::string reason;
};

// Distinguish recognized but unsupported signatures (TIFF and PSD).
bool supports_thumbnail(std::span<const std::byte> header) noexcept;
Result<Reduced> raster(std::span<const std::byte> source, int longest, Limits limits, std::stop_token stop = {});
Result<Reduced> reduce(std::span<const std::byte> source, int size, Limits limits, std::stop_token stop = {});
Result<std::vector<std::byte>> encode_thumbnail(const Raster&);
Result<Raster> read_thumbnail(std::span<const std::byte> webp, int size);
}  // namespace am::image
