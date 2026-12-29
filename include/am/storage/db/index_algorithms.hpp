#pragma once
#include <string_view>

namespace am::db {
inline constexpr std::string_view minhash_algorithm = "minhash-v1;k=128;bands=32x4;mix=splitmix64;key=sha256be8";
inline constexpr std::string_view name_key_algorithm = "simple-casefold;unicode=17.0.0";
}  // namespace am::db
