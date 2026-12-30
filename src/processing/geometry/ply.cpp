#include "ply.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory_resource>
#include <type_traits>
#include <utility>

#include "am/foundation/log.hpp"

namespace am::geometry::detail {
namespace {
using Index = std::uint32_t;
using Point = std::array<double, 3>;
using Size = std::uint64_t;
// Hypotheses for untrusted streams. The face threshold only selects an algorithm.
constexpr std::size_t block_size = 64 * 1024, header_limit = 1024 * 1024, line_limit = 64 * 1024;
constexpr std::size_t number_limit = 256, ear_limit = 512;

[[noreturn]] void invalid() {
  throw Error::make(Errc::corrupt_data, "Invalid PLY data").id("am.model.invalid_ply");
}
[[noreturn]] void limit() {
  throw Error::make(Errc::resource_exhausted, "PLY budget exceeded").op("model.limit").id("am.model.too_large");
}
void check(std::stop_token stop) {
  if (stop.stop_requested()) throw Error::make(Errc::cancelled, "PLY read cancelled").id("am.cancelled");
}

// Temporary vectors charge their actual allocations, including both buffers
// during growth. Mesh owns ordinary std::vectors which outlive this resource.
class Budget final : public std::pmr::memory_resource {
 public:
  explicit Budget(Size bytes) : free_(bytes) {}
  template<class T>
  void grow(std::vector<T>& v, std::size_t extra) {
    if (extra <= v.capacity() - v.size()) return;
    const auto n = std::max<std::size_t>(16, std::max(v.size() + extra, 2 * v.capacity()));
    if (n > free_ / sizeof(T)) limit();
    const auto old = v.capacity();
    v.reserve(n);
    free_ -= (v.capacity() - old) * sizeof(T);
  }

 private:
  Size free_;
  void* do_allocate(std::size_t n, std::size_t align) override {
    if (n > free_) limit();
    free_ -= n;
    return std::pmr::new_delete_resource()->allocate(n, align);
  }
  void do_deallocate(void* p, std::size_t n, std::size_t align) override {
    free_ += n;
    std::pmr::new_delete_resource()->deallocate(p, n, align);
  }
  bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }
};

bool space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

template<class T>
T parse(std::string_view text) {
  if (text.starts_with('+')) {
    text.remove_prefix(1);
    if (text.starts_with('-')) invalid();
  }
  if (text.empty()) invalid();
  T value{};
  const auto end = text.data() + text.size();
  const auto result = std::from_chars(text.data(), end, value);
  // A tiny value is a valid zero. Only a negative exponent can underflow
  // within number_limit characters.
  if constexpr (std::is_floating_point_v<T>)
    if (result.ec == std::errc::result_out_of_range && result.ptr == end &&
        (text.find("e-") != text.npos || text.find("E-") != text.npos)) return 0;
  if (result.ec != std::errc{} || result.ptr != end) invalid();
  return value;
}

enum class Type { i8, u8, i16, u16, i32, u32, f32, f64, none };
Type type_of(std::string_view id) {
  constexpr std::array names{"char","uchar","short","ushort","int","uint","float","double"};
  constexpr std::array sized{"int8","uint8","int16","uint16","int32","uint32","float32","float64"};
  for (std::size_t i = 0; i < names.size(); ++i)
    if (id == names[i] || id == sized[i]) return static_cast<Type>(i);
  invalid();
}

class Input {
 public:
  Input(Budget& budget, const formats::ReadFn& read, std::optional<Size> size, Size max, std::stop_token stop)
      : block_(&budget), read_(read), size_(size), max_(max), stop_(stop) {
    check(stop_);
    if (size && *size > max) limit();
    block_.resize(block_size);
  }

  void encoding(std::string_view name) {
    ascii_ = name == "ascii";
    if (!ascii_ && name != "binary_little_endian" && name != "binary_big_endian") invalid();
    swap_ = !ascii_ && (name == "binary_little_endian") != (std::endian::native == std::endian::little);
  }

  void line(std::pmr::string& out) {
    out.clear();
    for (;;) {
      if (!ensure(1) || ++header_bytes_ > header_limit) invalid();
      const auto c = block_[at_++];
      if (c == '\n') return;
      if (c == '\r') {
        if (!cr_only_ && ensure(1) && block_[at_] == '\n') {
          if (++header_bytes_ > header_limit) invalid();
          ++at_;
        } else cr_only_ = true;
        return;
      }
      if (!c || out.size() == line_limit) invalid();
      out.push_back(static_cast<char>(c));
    }
  }

  double number(Type type) {
    double value;
    switch (type) {
      case Type::i8: return scalar<std::int8_t>();
      case Type::u8: return scalar<std::uint8_t>();
      case Type::i16: return scalar<std::int16_t>();
      case Type::u16: return scalar<std::uint16_t>();
      case Type::i32: return scalar<std::int32_t>();
      case Type::u32: return scalar<std::uint32_t>();
      case Type::f32: value = scalar<float>(); break;
      case Type::f64: value = scalar<double>(); break;
      default: invalid();
    }
    if (!std::isfinite(value)) invalid();
    return value;
  }

  // Values the viewer does not use must not reject the model: scans often
  // store NaN normals. The stream still has to contain the value.
  void skip(Type type) {
    if (ascii_) {
      if (token().empty()) invalid();
      return;
    }
    constexpr std::array<std::size_t, 8> widths{1,1,2,2,4,4,4,8};
    const auto n = widths[static_cast<std::size_t>(type)];
    if (!ensure(n)) invalid();
    at_ += n;
  }

  Index count(Type type) {
    const double value = number(type);
    if (value < 0) invalid();
    return static_cast<Index>(value);  // Only integer types reach here.
  }

  // Every property or list item consumes at least one byte. With no
  // declared stream length, ensure() proves availability as we advance.
  void require(Size n, Size width = 1) const {
    const auto used = received_ - (end_ - at_);
    if (size_ && n > (*size_ - used) / width) invalid();
    if (n > (max_ - used) / width) limit();
  }
  void finish() {
    do { at_ = end_; } while (ensure(1));
    if (size_ && *size_ != received_) invalid();
    check(stop_);
  }

 private:
  bool ensure(std::size_t n) {
    if (end_ - at_ >= n) return true;
    if (eof_) return false;
    end_ -= at_;
    if (end_) std::memmove(block_.data(), block_.data() + at_, end_);
    at_ = 0;
    while (end_ < n) {
      check(stop_);
      auto dest = std::span(block_).subspan(end_);
      auto amount = read_(dest);
      check(stop_);
      if (!amount) {
        eof_ = true;
        return false;
      }
      if (amount > dest.size() || (size_ && amount > *size_ - received_)) invalid();
      if (amount > max_ - received_) limit();
      received_ += amount;
      end_ += amount;
    }
    return true;
  }

  std::string_view token() {
    while (ensure(1) && space(static_cast<char>(block_[at_]))) ++at_;
    std::size_t n = 0;
    while (ensure(1) && !space(static_cast<char>(block_[at_]))) {
      if (n == token_.size()) invalid();
      token_[n++] = static_cast<char>(block_[at_++]);
    }
    return {token_.data(), n};
  }
  template<class T>
  T scalar() {
    if (ascii_) return parse<T>(token());
    if (!ensure(sizeof(T))) invalid();
    T result;
    std::memcpy(&result, block_.data() + at_, sizeof(T));
    at_ += sizeof(T);
    if constexpr (sizeof(T) > 1) {
      if (swap_) {
        auto bytes = std::bit_cast<std::array<std::uint8_t, sizeof(T)>>(result);
        std::reverse(bytes.begin(), bytes.end());
        result = std::bit_cast<T>(bytes);
      }
    }
    return result;
  }

  std::pmr::vector<std::uint8_t> block_;
  const formats::ReadFn& read_;
  std::optional<Size> size_;
  Size max_, received_ = 0;
  std::stop_token stop_;
  std::array<char, number_limit> token_;
  std::size_t at_ = 0, end_ = 0, header_bytes_ = 0;
  bool ascii_ = false, swap_ = false, eof_ = false, cr_only_ = false;
};

struct Words {
  std::string_view rest;
  std::string_view next() {
    while (!rest.empty() && space(rest.front())) rest.remove_prefix(1);
    auto word = rest.substr(0, rest.find_first_of(" \t\r\n\v\f"));
    rest.remove_prefix(word.size());
    return word;
  }
  void done() { if (!next().empty()) invalid(); }
};

enum class Kind { vertex, face, other };
struct Property {
  Type type, count;
  int axis = -1;
  bool indices = false;
};
struct Element {
  Kind kind;
  Size rows;
  std::size_t begin, end;
};
struct Header {
  std::pmr::vector<Element> elements;
  std::pmr::vector<Property> props;
  bool strips = false;

  Header(Input& in, Budget& budget) : elements(&budget), props(&budget) {
    std::pmr::string line(&budget);
    in.line(line);
    if (line != "ply") invalid();
    bool format = false, vertices = false, faces = false, indices = false;
    std::array<bool,3> coords{};
    for (;;) {
      in.line(line);
      Words words{line};
      const auto key = words.next();
      if (key.empty() || key == "comment" || key == "obj_info") continue;
      if (key == "format" && !format) {
        in.encoding(words.next());
        if (words.next() != "1.0") invalid();
        format = true;
      } else if (!format) {
        invalid();
      } else if (key == "element") {
        auto name = words.next();
        const auto rows = parse<Size>(words.next());
        auto kind = Kind::other;
        if (name == "vertex") {
          if (std::exchange(vertices, true)) invalid();
          kind = Kind::vertex;
        } else if (name == "face") {
          if (std::exchange(faces, true)) invalid();
          kind = Kind::face;
        } else if (name == "tristrips" && rows) strips = true;
        elements.push_back({kind, rows, props.size(), props.size()});
      } else if (key == "property" && !elements.empty()) {
        auto& element = elements.back();
        const auto type = words.next();
        Type count = Type::none;
        if (type == "list") {
          count = type_of(words.next());
          if (count >= Type::f32) invalid();
        }
        Property p{type_of(count == Type::none ? type : words.next()), count};
        const auto name = words.next();
        if (name.empty()) invalid();
        if (element.kind == Kind::vertex && (name == "x" || name == "y" || name == "z")) {
          p.axis = name.front() - 'x';
          if (count != Type::none || std::exchange(coords[p.axis], true)) invalid();
        }
        if (element.kind == Kind::face && (name == "vertex_indices" || name == "vertex_index")) {
          if (count == Type::none || p.type >= Type::f32 || std::exchange(indices, true)) invalid();
          p.indices = true;
        }
        props.push_back(p);
        ++element.end;
      } else if (key == "end_header") {
        words.done();
        break;
      } else invalid();
      words.done();
    }
    for (const auto& e : elements) {
      if (!e.rows) continue;
      if (e.kind == Kind::vertex && !(coords[0] && coords[1] && coords[2])) invalid();
      if (e.kind == Kind::face && !indices) invalid();
    }
    if (!vertices && !strips) invalid();
  }
};

// Work in local double coordinates. Projection along the largest normal
// component preserves a simple planar contour's winding (including CW).
Point difference(const Point& a, const Point& b) {
  return {a[0]-b[0], a[1]-b[1], a[2]-b[2]};
}
Point cross(const Point& a, const Point& b) {
  return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
}
using Face = std::span<const Index>;
class Builder {
 public:
  Builder(Budget& budget, Size buffers, std::stop_token stop)
      : points(&budget), budget_(budget), buffers_(buffers), stop_(stop) {}
  std::pmr::vector<Point> points;

  void face(Face ids) {
    for (const auto id : ids) {
      check(stop_);
      if (id >= points.size()) invalid();
    }
    if (ids.size() < 3) return;
    if (ids.size() == 3) return triangle(ids[0], ids[1], ids[2]);
    Point normal{};
    const auto& base = points[ids[0]];
    for (std::size_t i = 2; i < ids.size(); ++i) {
      check(stop_);
      const auto n = cross(difference(points[ids[i-1]], base), difference(points[ids[i]], base));
      for (int j = 0; j < 3; ++j) normal[j] += n[j];
    }
    const auto major = std::max_element(normal.begin(), normal.end(),
        [](double a, double b) { return std::abs(a) < std::abs(b); });
    x_ = (major - normal.begin() + 1) % 3;
    y_ = (x_ + 1) % 3;
    sign_ = *major < 0 ? -1 : 1;
    if (*major == 0 || !convex(ids)) {
      const auto start = mesh_.indices.size();
      if (*major != 0 && ids.size() <= ear_limit && clip(ids)) return;
      mesh_.indices.resize(start);
      if (!std::exchange(warned_, true))
        AM_LOG(warning, "processing.geometry", "ply_fan_fallback", "Approximating PLY polygons with a triangle fan");
    }
    for (std::size_t i = 2; i < ids.size(); ++i) {
      check(stop_);
      triangle(ids[0],ids[i-1],ids[i]);
    }
  }

  Mesh finish() {
    if (mesh_.indices.empty())
      throw Error::make(Errc::unsupported, "PLY has no surface").id("am.model.no_surface");
    std::pmr::vector<Index> mapping(&budget_);
    // Only actual vertices read from the stream determine this allocation.
    for (std::size_t i = 0; i < points.size(); ++i) {
      check(stop_);
      mapping.push_back(UINT32_MAX);
    }
    auto& bounds = mesh_.bounds;
    bounds.min = bounds.max = points[mesh_.indices.front()];
    for (auto i : mesh_.indices) {
      check(stop_);
      if (mapping[i] != UINT32_MAX) continue;
      mapping[i] = 0;
      for (int j = 0; j < 3; ++j) {
        bounds.min[j] = std::min(bounds.min[j],points[i][j]);
        bounds.max[j] = std::max(bounds.max[j],points[i][j]);
      }
    }
    const Point center{bounds.center(0),bounds.center(1),bounds.center(2)};
    for (std::size_t i = 0; i < points.size(); ++i) {
      check(stop_);
      if (mapping[i] == UINT32_MAX) continue;
      Position point;
      for (int j = 0; j < 3; ++j) {
        const auto v = points[i][j] - center[j];
        if (std::abs(v) > std::numeric_limits<float>::max()) invalid();
        point[j] = static_cast<float>(v);
      }
      if (sizeof(Position) * (mesh_.positions.size()+1) + sizeof(Index) * mesh_.indices.size() > buffers_) limit();
      mapping[i] = static_cast<Index>(mesh_.positions.size());
      budget_.grow(mesh_.positions, 1);
      mesh_.positions.push_back(point);
    }
    for (auto& id : mesh_.indices) {
      check(stop_);
      id = mapping[id];
    }
    return std::move(mesh_);
  }

 private:
  void triangle(Index a, Index b, Index c) {
    if (cross(difference(points[b],points[a]), difference(points[c],points[a])) == Point{}) return;
    if (mesh_.indices.size() > INT32_MAX - 3 || (mesh_.indices.size()+3)*sizeof(Index) > buffers_) limit();
    budget_.grow(mesh_.indices, 3);
    mesh_.indices.push_back(a);
    mesh_.indices.push_back(b);
    mesh_.indices.push_back(c);
  }

  double turn(Index a, Index b, Index c) const {
    const auto& p = points[a];
    const auto& q = points[b];
    const auto& r = points[c];
    return sign_ * ((q[x_] - p[x_]) * (r[y_] - p[y_]) - (q[y_] - p[y_]) * (r[x_] - p[x_]));
  }

  bool convex(Face f) const {
    // Consistent local turns alone also admit stars. Edge directions must
    // make exactly one revolution, crossing the horizontal twice.
    int changes = 0;
    auto upper = [&](Index a, Index b) {
      return points[b][y_] == points[a][y_] ? points[b][x_] > points[a][x_] : points[b][y_] > points[a][y_];
    };
    auto a = f[f.size()-2], b = f.back();
    for (auto c : f) {
      check(stop_);
      if (turn(a,b,c) < 0) return false;
      if (upper(a,b) != upper(b,c)) ++changes;
      a = b;
      b = c;
    }
    return changes == 2;
  }

  bool intersects(Index a, Index b, Index c, Index d) const {
    for (auto axis : {x_,y_}) {
      const auto [lo,hi] = std::minmax(points[a][axis],points[b][axis]);
      if (std::max(points[c][axis],points[d][axis]) < lo || std::min(points[c][axis],points[d][axis]) > hi)
        return false;
    }
    const auto same = [](double u, double v) { return (u > 0 && v > 0) || (u < 0 && v < 0); };
    return !same(turn(a,b,c),turn(a,b,d)) && !same(turn(c,d,a),turn(c,d,b));
  }

  // Only bounded, non-convex faces reach this path. Keep the number of
  // blocking vertices for each ear so each cut costs linear time.
  bool clip(Face f) {
    struct Node { std::size_t prev, next; int blockers; };
    std::pmr::vector<Node> ring(&budget_);
    const auto n = f.size();
    for (std::size_t i = 0; i < n; ++i) {
      check(stop_);
      ring.push_back({(i+n-1)%n,(i+1)%n,0});
      for (auto j = i+2; j < n; ++j) {
        if ((j+1)%n == i) continue;
        if (intersects(f[i],f[(i+1)%n],f[j],f[(j+1)%n])) return false;
      }
    }
    auto inside = [&](std::size_t i, std::size_t k) {
      const auto a = f[ring[i].prev], b = f[i], c = f[ring[i].next], p = f[k];
      return turn(a,b,p) >= 0 && turn(b,c,p) >= 0 && turn(c,a,p) >= 0;
    };
    auto update = [&](std::size_t i) {
      auto& node = ring[i];
      node.blockers = -1;
      if (turn(f[node.prev],f[i],f[node.next]) <= 0) return;
      node.blockers = 0;
      for (auto j = ring[node.next].next; j != node.prev; j = ring[j].next) {
        check(stop_);
        if (inside(i,j)) ++node.blockers;
      }
    };
    for (std::size_t i = 0; i < n; ++i) update(i);
    std::size_t ear = 0;
    for (auto left = n; left > 3; --left) {
      const auto start = ear;
      while (ring[ear].blockers != 0) {
        ear = ring[ear].next;
        if (ear == start) return false;
      }
      const auto a = ring[ear].prev, b = ring[ear].next;
      triangle(f[a],f[ear],f[b]);
      ring[a].next = b;
      ring[b].prev = a;
      for (auto i = ring[b].next; i != a; i = ring[i].next) {
        check(stop_);
        if (ring[i].blockers > 0 && inside(i,ear)) --ring[i].blockers;
      }
      ear = b;
      if (left > 4) {
        update(a);
        update(b);
      }
    }
    triangle(f[ring[ear].prev],f[ear],f[ring[ear].next]);
    return true;
  }
  Budget& budget_;
  Size buffers_;
  std::stop_token stop_;
  Mesh mesh_;
  std::size_t x_ = 0, y_ = 1;
  double sign_ = 1;
  bool warned_ = false;
};

Mesh decode(const formats::ReadFn& read, std::optional<Size> size, const ModelLimits& limits, std::stop_token stop) {
  Budget budget(limits.working_bytes);
  Input in(budget,read,size,limits.source_bytes,stop);
  Header header(in,budget);
  if (header.strips)
    throw Error::make(Errc::unsupported, "PLY triangle strips").id("am.model.unsupported_faces");

  Builder builder(budget,limits.buffer_bytes,stop);
  std::pmr::vector<Index> face(&budget), deferred(&budget);
  bool have_vertices = false;
  for (const auto& e : header.elements) {
    check(stop);
    if (e.begin == e.end) continue;
    in.require(e.rows, e.end - e.begin);
    for (Size row = 0; row < e.rows; ++row) {
      check(stop);
      Point point{};
      for (std::size_t i = e.begin; i < e.end; ++i) {
        const auto& p = header.props[i];
        if (p.count == Type::none) {
          if (p.axis >= 0) point[p.axis] = in.number(p.type);
          else in.skip(p.type);
          continue;
        }
        const auto n = in.count(p.count);
        in.require(n);
        if (p.indices) face.clear();
        for (Index j = 0; j < n; ++j) {
          check(stop);
          if (!p.indices) {
            in.skip(p.type);
            continue;
          }
          auto id = in.count(p.type);
          if (face.empty() || id != face.back()) face.push_back(id);
        }
        if (!p.indices) continue;
        if (face.size() > 1 && face.front() == face.back()) face.pop_back();
        if (have_vertices) builder.face(face);
        else {
          deferred.push_back(static_cast<Index>(face.size()));
          for (auto id : face) {
            check(stop);
            deferred.push_back(id);
          }
        }
      }
      if (e.kind == Kind::vertex) {
        if (builder.points.size() == UINT32_MAX) limit();
        builder.points.push_back(point);
      }
    }
    if (e.kind == Kind::vertex) have_vertices = true;
  }
  in.finish();  // Include even unused trailing bytes in the caller's digest.
  auto pending = Face(deferred);
  while (!pending.empty()) {
    check(stop);
    const auto n = pending.front();
    builder.face(pending.subspan(1,n));
    pending = pending.subspan(1ull+n);
  }
  return builder.finish();
}
}  // namespace

Result<Mesh> read_ply(const formats::ReadFn& read, std::optional<Size> size, const ModelLimits& limits,
                      std::stop_token stop) {
  try {
    return decode(read,size,limits,stop);
  } catch (const Error& error) {
    return error;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "PLY allocation failed").id("am.model.too_large");
  } catch (...) {
    return Error::make(Errc::io_error, "PLY read failed").id("am.io_error");
  }
}
}  // namespace am::geometry::detail
