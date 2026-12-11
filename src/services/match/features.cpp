#include "am/services/match/features.hpp"

#include <algorithm>
#include <bit>
#include <limits>

#include "am/foundation/unicode.hpp"
#include "am/storage/asset_zip/sha256.hpp"

namespace am::match {
namespace {
std::uint64_t mix(std::uint64_t z) {
  z += UINT64_C(0x9e3779b97f4a7c15);
  z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
  z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
  return z ^ (z >> 31);
}
template <class T>
T take(Result<T> value) {
  if (!value) throw value.error();
  return std::move(*value);
}
void take(Result<void> value) {
  if (!value) throw value.error();
}
}  // namespace
std::string name_key(std::string_view text) {
  auto folded = unicode::simple_casefold(text);
  return folded ? std::move(*folded) : std::string(text);
}
Result<SetFeatures> set_features(std::vector<std::string> hashes) {
  try {
    SetFeatures out;
    std::sort(hashes.begin(), hashes.end());
    hashes.erase(std::unique(hashes.begin(), hashes.end()), hashes.end());
    if (hashes.empty()) return out;
    auto sha = take(asset_zip::Sha256::create());
    std::array<std::uint32_t, 128> signature;
    signature.fill(UINT32_MAX);
    for (const auto& hash : hashes) {
      if (hash.size() != 64 || hash.find_first_not_of("0123456789abcdef") != std::string::npos)
        return Error::make(Errc::corrupt_data, "Invalid set digest").id("am.match.invalid_digest");
      std::array<std::byte, 32> bytes{};
      auto digit = [](char c) { return static_cast<unsigned>(c <= '9' ? c - '0' : c - 'a' + 10); };
      std::uint64_t key = 0;
      for (std::size_t i = 0; i < bytes.size(); ++i) {
        const auto b = (digit(hash[2 * i]) << 4) | digit(hash[2 * i + 1]);
        bytes[i] = static_cast<std::byte>(b);
        if (i < 8) key = (key << 8) | b;
      }
      take(sha.update(bytes));
      for (std::size_t i = 0; i < signature.size(); ++i)
        signature[i] = std::min(signature[i], static_cast<std::uint32_t>(mix(key ^ mix(i)) >> 32));
    }
    const auto digest = take(sha.finish());
    constexpr char hex[] = "0123456789abcdef";
    std::string text;
    for (const auto b : digest) {
      const auto n = std::to_integer<unsigned>(b);
      text += hex[n >> 4];
      text += hex[n & 15];
    }
    out.sha256 = std::move(text);
    for (auto v : signature)
      for (unsigned shift = 0; shift < 32; shift += 8)
        out.signature.push_back(static_cast<std::byte>((v >> shift) & 255));
    for (std::size_t b = 0; b < out.buckets.size(); ++b) {
      auto k = mix(b);
      for (std::size_t r = 0; r < 4; ++r) k = mix(k ^ signature[4 * b + r]);
      out.buckets[b] = std::bit_cast<std::int64_t>(k);
    }
    return out;
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "Feature allocation failed").id("am.db.out_of_memory");
  } catch (...) {
    return Error::make(Errc::internal, "Feature computation failed").id("am.internal");
  }
}
}  // namespace am::match
