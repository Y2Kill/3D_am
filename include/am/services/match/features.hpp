#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "am/foundation/result.hpp"

namespace am::match {
inline constexpr std::string_view minhash_algorithm = "minhash-v1;k=128;bands=32x4;mix=splitmix64;key=sha256be8";
inline constexpr std::string_view name_key_algorithm = "simple-casefold;unicode=17.0.0";
struct SetFeatures {
  std::optional<std::string> sha256;
  std::vector<std::byte> signature;
  std::array<std::int64_t, 32> buckets{};
};
std::string name_key(std::string_view);
Result<SetFeatures> set_features(std::vector<std::string> hashes);
}  // namespace am::match
