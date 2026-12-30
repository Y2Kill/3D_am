#include "am/processing/geometry/stl.hpp"

#include <algorithm>
#include <bit>

#include "../formats/stl_stream.hpp"

namespace am::geometry {
namespace {
static_assert(sizeof(Position) == 3 * sizeof(float));

[[noreturn]] void too_large() {
  throw Error::make(Errc::resource_exhausted, "STL mesh budget exceeded")
      .op("model.limit").id("am.model.too_large");
}
void check(std::stop_token stop) {
  if (stop.stop_requested()) throw Error::make(Errc::cancelled, "STL load cancelled").id("am.cancelled");
}

// Hash original float values. The sign of zero must not affect equality.
std::uint32_t hash_position(const Position& p) {
  std::uint32_t h = 0;
  for (float x : p) {
    const auto bits = x == 0 ? 0u : std::bit_cast<std::uint32_t>(x);
    h = std::rotl(h ^ bits, 11) * 0x9e3779b1u;
  }
  h ^= h >> 16;
  h *= 0x85ebca6bu;
  return h ^ (h >> 13);
}

// Open addressing stores only indices. A collision never evicts a position.
class Builder {
 public:
  Builder(ModelLimits limits, std::stop_token stop) : limits_(limits), stop_(stop) {}

  void preflight(std::optional<std::uint64_t> bytes) const {
    check(stop_);
    // Hypothesis: estimate index storage using a dense 50-byte record.
    // ASCII, padding and vertex sharing make this only an initial estimate.
    const auto records = bytes && *bytes > 84 ? (*bytes - 84) / 50 : 0;
    if (limits_.working_bytes < formats::detail::block_bytes ||
        records > (limits_.working_bytes - formats::detail::block_bytes) / (3 * sizeof(std::uint32_t)))
      too_large();
  }

  void append(const formats::detail::Face& face) {
    for (const auto& point : face) {
      const auto id = index(point);
      if (mesh_.indices.size() == INT32_MAX) too_large();  // GLsizei
      const auto payload = mesh_.positions.size() * sizeof(Position) +
                           (mesh_.indices.size() + 1) * sizeof(std::uint32_t);
      if (payload > limits_.buffer_bytes) too_large();
      grow(mesh_.indices);
      mesh_.indices.push_back(id);
    }
  }

  Mesh finish(const formats::StlStats& stats) {
    for (std::size_t i = 0; i < 3; ++i) {
      mesh_.bounds.min[i] = stats.min[i];
      mesh_.bounds.max[i] = stats.max[i];
    }
    const auto& bounds = mesh_.bounds;
    const std::array center{bounds.center(0), bounds.center(1), bounds.center(2)};
    for (auto& point : mesh_.positions) {
      check(stop_);
      for (std::size_t i = 0; i < point.size(); ++i)
        point[i] = static_cast<float>(double(point[i]) - center[i]);
    }
    check(stop_);
    return std::move(mesh_);
  }

 private:
  void allow(std::size_t extra) const {
    // During growth both the old and the new allocations are live.
    const auto used = formats::detail::block_bytes + mesh_.positions.capacity() * sizeof(Position) +
                      (mesh_.indices.capacity() + slots_.capacity()) * sizeof(std::uint32_t);
    if (used > limits_.working_bytes || extra > limits_.working_bytes - used) too_large();
  }
  template<class T>
  void grow(std::vector<T>& values) const {
    if (values.size() < values.capacity()) return;
    const auto next = std::max<std::size_t>(16, 2 * values.capacity());
    allow(next * sizeof(T));
    values.reserve(next);
  }
  std::size_t slot(const Position& point, const std::vector<std::uint32_t>& table) const {
    auto i = hash_position(point) & (table.size() - 1);
    while (table[i] != empty && mesh_.positions[table[i]] != point) {
      check(stop_);
      i = (i + 1) & (table.size() - 1);
    }
    return i;
  }
  std::uint32_t index(const Position& point) {
    if (mesh_.positions.size() * 3 >= slots_.size() * 2) {
      const auto count = std::max<std::size_t>(16, 2 * slots_.size());
      allow(count * sizeof(std::uint32_t));
      std::vector<std::uint32_t> next(count, empty);
      for (std::uint32_t id = 0; id < mesh_.positions.size(); ++id) {
        check(stop_);
        next[slot(mesh_.positions[id], next)] = id;
      }
      slots_.swap(next);
    }
    auto& id = slots_[slot(point, slots_)];
    if (id == empty) {
      grow(mesh_.positions);
      id = static_cast<std::uint32_t>(mesh_.positions.size());
      mesh_.positions.push_back(point);
    }
    return id;
  }

  static constexpr auto empty = UINT32_MAX;
  ModelLimits limits_;
  std::stop_token stop_;
  Mesh mesh_;
  std::vector<std::uint32_t> slots_;
};
}  // namespace

Result<Mesh> read_stl(const formats::ReadFn& read, std::optional<std::uint64_t> total_size,
                      const ModelLimits& limits, std::stop_token stop) {
  try {
    Builder builder(limits, stop);
    builder.preflight(total_size);
    auto stats = formats::detail::read_triangles(read, total_size, stop,
        [&](const formats::detail::Face& face) { builder.append(face); });
    if (!stats) return stats.error();
    return builder.finish(*stats);
  } catch (const Error& error) {
    return error;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "STL allocation failed").id("am.model.too_large");
  } catch (...) {
    return Error::make(Errc::internal, "STL mesh construction failed").id("am.internal");
  }
}
}  // namespace am::geometry
