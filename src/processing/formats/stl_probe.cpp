#include "stl_stream.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <vector>

#include "am/foundation/paths.hpp"

namespace am::formats {
namespace {
using detail::Face;
static_assert(std::endian::native == std::endian::little && sizeof(Face) == 36);

[[noreturn]] void corrupt(const char* detail) {
  throw Error::make(Errc::corrupt_data, detail).id("am.model.invalid_stl");
}
void check(std::stop_token stop) {
  if (stop.stop_requested()) throw Error::make(Errc::cancelled, "STL read cancelled").id("am.cancelled");
}
bool space(char ch) { return ch == ' ' || (ch >= '\t' && ch <= '\r'); }
char lower(char ch) { return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch; }

class Input {
 public:
  Input(const ReadFn& read, std::stop_token stop) : read_(read), stop_(stop), block_(detail::block_bytes) {}

  // Preserve an incomplete record across short reads, including the initial probe.
  bool ensure(std::size_t needed) {
    if (end_ - pos_ >= needed) return true;
    if (eof_) return false;
    end_ -= pos_;
    std::memmove(block_.data(), block_.data() + pos_, end_);
    pos_ = 0;
    while (end_ < needed) {
      check(stop_);
      auto target = std::span(block_).subspan(end_);
      const auto n = read_(target);
      check(stop_);
      if (!n) { eof_ = true; return false; }
      if (n > target.size() || n > UINT64_MAX - bytes_) corrupt("Invalid STL stream length");
      bytes_ += n;
      end_ += n;
    }
    return true;
  }
  std::string_view available() const {
    return {reinterpret_cast<const char*>(block_.data() + pos_), end_ - pos_};
  }
  void advance(std::size_t n) { pos_ += n; }
  std::uint64_t bytes() const { return bytes_; }

  // Only keywords and numeric tokens need buffering. Names can span any number of blocks.
  std::string_view token() {
    while (ensure(1) && space(current())) ++pos_;
    std::size_t n = 0;
    while (ensure(1) && !space(current())) {
      if (n == token_.size()) corrupt("STL token too long");
      token_[n++] = lower(current());
      ++pos_;
    }
    return {token_.data(), n};
  }
  void expect(std::string_view word) {
    if (token() != word) corrupt("Unexpected ASCII STL token");
  }
  std::string name() {
    std::string result;
    while (ensure(1) && current() != '\n' && current() != '\r') {
      const auto c = current();
      ++pos_;
      if (!c) corrupt("NUL in ASCII STL");
      if (result.empty() && space(c)) continue;
      if (result.size() < 80) result += c >= ' ' && c <= '~' ? c : '?';
    }
    while (!result.empty() && result.back() == ' ') result.pop_back();
    return result;
  }
  float coordinate() {
    auto text = token();
    if (text.starts_with('+')) {
      text.remove_prefix(1);
      if (text.starts_with('-')) corrupt("Invalid vertex sign");
    }
    float x = 0;
    const auto end = text.data() + text.size();
    const auto r = std::from_chars(text.data(), end, x);
    if (r.ec != std::errc{} || r.ptr != end) corrupt("Invalid vertex coordinate");
    return x;
  }

 private:
  char current() const { return static_cast<char>(block_[pos_]); }
  const ReadFn& read_;
  std::stop_token stop_;
  std::vector<std::uint8_t> block_;
  std::array<char, 256> token_{};  // Hypothesis: maximum length of an individual ASCII token.
  std::size_t pos_ = 0, end_ = 0;
  std::uint64_t bytes_ = 0;
  bool eof_ = false;
};

struct Accumulator {
  StlStats& stats;
  const std::function<void(const Face&)>& visit;
  std::stop_token stop;

  void triangle(const Face& face) {
    check(stop);
    if (!stats.triangles) stats.min = stats.max = face.front();
    for (const auto& point : face)
      for (std::size_t i = 0; i < point.size(); ++i) {
        if (!std::isfinite(point[i])) corrupt("Non-finite STL position");
        stats.min[i] = std::min(stats.min[i], point[i]);
        stats.max[i] = std::max(stats.max[i], point[i]);
      }
    ++stats.triangles;
    if (visit) {
      visit(face);
      return;
    }
    const auto& [a, b, c] = face;
    const double ax = double(b[0]) - a[0], ay = double(b[1]) - a[1], az = double(b[2]) - a[2];
    const double bx = double(c[0]) - a[0], by = double(c[1]) - a[1], bz = double(c[2]) - a[2];
    const double cx = ay * bz - az * by, cy = az * bx - ax * bz, cz = ax * by - ay * bx;
    const double twice_area = std::sqrt(cx * cx + cy * cy + cz * cz);
    if (twice_area < 1e-12) ++stats.degenerate;
    stats.area += 0.5 * twice_area;
    stats.volume += (a[0] * cx + a[1] * cy + a[2] * cz) / 6.0;
  }
};

bool ascii_header(std::string_view prefix) {
  if (prefix.find('\0') != prefix.npos) return false;
  while (!prefix.empty() && space(prefix.front())) prefix.remove_prefix(1);
  // A long run of whitespace may put the first keyword beyond the lookahead.
  if (prefix.size() < 5) return true;
  return std::equal(prefix.begin(), prefix.begin() + 5, "solid", [](char a, char b) { return lower(a) == b; });
}

void ascii(Input& input, Accumulator& acc) {
  acc.stats.binary = false;
  bool first = true;
  for (;;) {
    auto token = input.token();
    if (!first && token.empty()) break;
    if (token != "solid") corrupt("Expected solid");
    auto name = input.name();
    if (first) acc.stats.header = std::move(name);
    first = false;
    while ((token = input.token()) == "facet") {
      input.expect("normal");
      // Ignore the supplied normal, including NaNs on degenerate triangles.
      for (int i = 0; i < 3; ++i)
        if (input.token().empty()) corrupt("Incomplete STL normal");
      input.expect("outer");
      input.expect("loop");
      Face face;
      for (auto& point : face) {
        input.expect("vertex");
        for (auto& x : point) x = input.coordinate();
      }
      input.expect("endloop");
      input.expect("endfacet");
      acc.triangle(face);
    }
    if (token != "endsolid") corrupt("Expected endsolid");
    input.name();
  }
}

void binary(Input& input, Accumulator& acc, std::uint32_t count) {
  if (!count) corrupt("Binary STL without facets");
  for (char c : input.available().substr(0, 80)) {
    if (!c) break;
    acc.stats.header += c >= ' ' && c <= '~' ? c : '?';
  }
  auto& header = acc.stats.header;
  while (!header.empty() && header.back() == ' ') header.pop_back();
  input.advance(84);
  for (std::uint32_t i = 0; i < count; ++i) {
    if (!input.ensure(50)) corrupt("Truncated binary STL facet");
    Face face;
    std::memcpy(face.data(), input.available().data() + 12, sizeof face);
    input.advance(50);
    acc.triangle(face);
  }
  // Ignore vendor data after the declared facets, but consume it for ZIP verification.
  do { input.advance(input.available().size()); } while (input.ensure(1));
}
}  // namespace

Result<StlStats> detail::read_triangles(const ReadFn& read, std::optional<std::uint64_t> total_size,
                                        std::stop_token stop, const std::function<void(const Face&)>& visit) {
  try {
    check(stop);
    Input input(read, stop);
    input.ensure(1024);
    const auto prefix = input.available();
    std::uint32_t n = 0;
    if (prefix.size() >= 84) std::memcpy(&n, prefix.data() + 80, sizeof n);
    const auto expected = 84ull + 50ull * n;
    StlStats stats;
    Accumulator acc{stats, visit, stop};
    if ((prefix.size() < 84 || total_size != expected) && ascii_header(prefix.substr(0, 1024))) {
      ascii(input, acc);
    } else {
      if (prefix.size() < 84 || (total_size && *total_size < expected)) corrupt("Truncated binary STL");
      binary(input, acc, n);
    }
    if (!stats.triangles) corrupt("STL without facets");
    if (total_size && *total_size != input.bytes()) corrupt("STL length mismatch");
    check(stop);
    return stats;
  } catch (const Error& error) {
    return error;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "STL allocation failed").id("am.model.too_large");
  } catch (...) {
    return Error::make(Errc::io_error, "STL read failed").id("am.io_error");
  }
}

Result<StlStats> probe_stl(const ReadFn& read, std::optional<std::uint64_t> total_size) {
  return detail::read_triangles(read, total_size, {}, {});
}

Result<StlStats> probe_stl_file(const std::string& utf8_path) {
  namespace fs = std::filesystem;
  const fs::path p = paths::native(fs::absolute(fs::path(std::u8string(utf8_path.begin(), utf8_path.end()))));
  std::error_code ec;
  const auto size = fs::file_size(p, ec);
  if (ec) return Error::make(Errc::io_error, ec.message(), utf8_path);
  std::ifstream in(p, std::ios::binary);
  if (!in) return Error::make(Errc::io_error, "cannot open", utf8_path);
  ReadFn read = [&in](std::span<std::uint8_t> b) -> std::size_t {
    in.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(b.size()));
    return static_cast<std::size_t>(in.gcount());
  };
  return probe_stl(read, size);
}

}  // namespace am::formats
