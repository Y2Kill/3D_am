#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "am/foundation/result.hpp"
#include "am/storage/db/index_algorithms.hpp"

namespace am::match {
using db::minhash_algorithm;
using db::name_key_algorithm;
struct SetFeatures {
  std::optional<std::string> sha256;
  std::vector<std::byte> signature;
  std::array<std::int64_t, 32> buckets{};
};
std::string name_key(std::string_view);
Result<SetFeatures> set_features(std::vector<std::string> hashes);
}  // namespace am::match
