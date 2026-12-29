#pragma once

#include <string>

#include "am/storage/asset_zip/sha256.hpp"

namespace am::application::detail {
inline std::string hex(const asset_zip::Sha256Digest& digest) {
  constexpr char digits[] = "0123456789abcdef";
  std::string text;
  for (auto b : digest) {
    auto n = std::to_integer<unsigned>(b);
    text += digits[n >> 4];
    text += digits[n & 15];
  }
  return text;
}
}  // namespace am::application::detail
