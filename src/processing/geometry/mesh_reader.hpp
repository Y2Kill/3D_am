#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <memory_resource>
#include <type_traits>

#include "am/processing/geometry/model.hpp"

namespace am::geometry::detail::mesh_reader {
using Index = std::uint32_t;
using Point = std::array<double, 3>;
using Size = std::uint64_t;
using Face = std::span<const Index>;
// Hypotheses for untrusted streams.
constexpr std::size_t block_size = 64 * 1024, number_limit = 256;

struct Diagnostics {
  const char *invalid_data, *invalid_id, *over_budget, *cancelled, *no_surface, *fan_event, *fan_message;

  [[noreturn]] void invalid() const {
    throw Error::make(Errc::corrupt_data, invalid_data).id(invalid_id);
  }
  [[noreturn]] void limit() const {
    throw Error::make(Errc::resource_exhausted, over_budget).op("model.limit").id("am.model.too_large");
  }
  void check(const std::stop_token& stop) const {
    if (stop.stop_requested()) throw Error::make(Errc::cancelled, cancelled).id("am.cancelled");
  }
};

// Temporary vectors charge their actual allocations, including both buffers
// during growth. Mesh owns ordinary std::vectors which outlive this resource.
class Budget final : public std::pmr::memory_resource {
 public:
  Budget(Size bytes, const Diagnostics& diag) : errors(diag), free_(bytes) {}
  const Diagnostics& errors;
  template<class T>
  void grow(std::vector<T>& v, std::size_t extra) {
    if (extra <= v.capacity() - v.size()) return;
    const auto n = std::max<std::size_t>(16, std::max(v.size() + extra, 2 * v.capacity()));
    if (n > free_ / sizeof(T)) errors.limit();
    const auto old = v.capacity();
    v.reserve(n);
    free_ -= (v.capacity() - old) * sizeof(T);
  }

 private:
  Size free_;
  void* do_allocate(std::size_t n, std::size_t align) override {
    if (n > free_) errors.limit();
    free_ -= n;
    return std::pmr::new_delete_resource()->allocate(n, align);
  }
  void do_deallocate(void* p, std::size_t n, std::size_t align) override {
    free_ += n;
    std::pmr::new_delete_resource()->deallocate(p, n, align);
  }
  bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }
};

inline bool space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

template<class T>
T parse(std::string_view text, const Diagnostics& errors) {
  if (text.starts_with('+')) {
    text.remove_prefix(1);
    if (text.starts_with('-')) errors.invalid();
  }
  if (text.empty()) errors.invalid();
  T value{};
  const auto end = text.data() + text.size();
  const auto result = std::from_chars(text.data(), end, value);
  // A tiny value is a valid zero. Only a negative exponent can underflow
  // within number_limit characters.
  if constexpr (std::is_floating_point_v<T>)
    if (result.ec == std::errc::result_out_of_range && result.ptr == end &&
        (text.find("e-") != text.npos || text.find("E-") != text.npos)) return 0;
  if (result.ec != std::errc{} || result.ptr != end) errors.invalid();
  return value;
}

class Input {
 public:
  Input(Budget& budget, const formats::ReadFn& read, std::optional<Size> size, Size max, std::stop_token stop)
      : errors_(budget.errors), block_(&budget), read_(read), size_(size), max_(max), stop_(stop) {
    errors_.check(stop_);
    if (size && *size > max) errors_.limit();
    block_.resize(block_size);
  }

  // Every property or list item consumes at least one byte. With no
  // declared stream length, ensure() proves availability as we advance.
  void require(Size n, Size width = 1) const {
    const auto used = received_ - (end_ - at_);
    if (size_ && n > (*size_ - used) / width) errors_.invalid();
    if (n > (max_ - used) / width) errors_.limit();
  }
  void finish() {
    do { at_ = end_; } while (ensure(1));
    if (size_ && *size_ != received_) errors_.invalid();
    errors_.check(stop_);
  }

 protected:
  bool ensure(std::size_t n) { return end_ - at_ >= n || refill(n); }

  const Diagnostics& errors_;
  std::pmr::vector<std::uint8_t> block_;
  std::size_t at_ = 0, end_ = 0;

 private:
  bool refill(std::size_t n);
  const formats::ReadFn& read_;
  std::optional<Size> size_;
  Size max_, received_ = 0;
  std::stop_token stop_;
  bool eof_ = false;
};

class Builder {
 public:
  Builder(Budget& budget, Size buffers, std::stop_token stop)
      : budget_(budget), buffers_(buffers), stop_(stop), points(&budget), face_(&budget), deferred_(&budget) {}

  std::size_t vertices() const { return points.size(); }
  void vertex(Point p) {
    if (points.size() == UINT32_MAX) budget_.errors.limit();
    points.push_back(p);
  }
  void index(Index id) {
    if (face_.empty() || id != face_.back()) face_.push_back(id);
  }
  void end_face(bool defer);
  Mesh finish();

 private:
  void face(Face ids);
  void triangle(Index a, Index b, Index c);
  double turn(Index a, Index b, Index c) const;
  bool convex(Face f) const;
  bool intersects(Index a, Index b, Index c, Index d) const;
  bool clip(Face f);

  Budget& budget_;
  Size buffers_;
  std::stop_token stop_;
  std::pmr::vector<Point> points;
  std::pmr::vector<Index> face_, deferred_;
  Mesh mesh_;
  std::size_t x_ = 0, y_ = 1;
  double sign_ = 1;
  bool warned_ = false;
};
}  // namespace am::geometry::detail::mesh_reader
