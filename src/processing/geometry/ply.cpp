#include "ply.hpp"

#include <bit>
#include <cmath>
#include <utility>

#include "mesh_reader.hpp"

namespace am::geometry::detail {
namespace {
using namespace mesh_reader;
constexpr Diagnostics errors{
    "Invalid PLY data", "am.model.invalid_ply", "PLY budget exceeded", "PLY read cancelled",
    "PLY has no surface", "ply_fan_fallback", "Approximating PLY polygons with a triangle fan"};
// Hypotheses for untrusted headers.
constexpr std::size_t header_limit = 1024 * 1024, line_limit = 64 * 1024;

enum class Type { i8, u8, i16, u16, i32, u32, f32, f64, none };
Type type_of(std::string_view id) {
  constexpr std::array names{"char","uchar","short","ushort","int","uint","float","double"};
  constexpr std::array sized{"int8","uint8","int16","uint16","int32","uint32","float32","float64"};
  for (std::size_t i = 0; i < names.size(); ++i)
    if (id == names[i] || id == sized[i]) return static_cast<Type>(i);
  errors.invalid();
}

class PlyInput final : public Input {
 public:
  using Input::Input;

  void encoding(std::string_view name) {
    ascii_ = name == "ascii";
    if (!ascii_ && name != "binary_little_endian" && name != "binary_big_endian") errors.invalid();
    swap_ = !ascii_ && (name == "binary_little_endian") != (std::endian::native == std::endian::little);
  }

  void line(std::pmr::string& out) {
    out.clear();
    for (;;) {
      if (!ensure(1) || ++header_bytes_ > header_limit) errors.invalid();
      const auto c = block_[at_++];
      if (c == '\n') return;
      if (c == '\r') {
        if (!cr_only_ && ensure(1) && block_[at_] == '\n') {
          if (++header_bytes_ > header_limit) errors.invalid();
          ++at_;
        } else cr_only_ = true;
        return;
      }
      if (!c || out.size() == line_limit) errors.invalid();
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
      default: errors.invalid();
    }
    if (!std::isfinite(value)) errors.invalid();
    return value;
  }

  // Values the viewer does not use must not reject the model: scans often
  // store NaN normals. The stream still has to contain the value.
  void skip(Type type) {
    if (ascii_) {
      if (token().empty()) errors.invalid();
      return;
    }
    constexpr std::array<std::size_t, 8> widths{1,1,2,2,4,4,4,8};
    const auto n = widths[static_cast<std::size_t>(type)];
    if (!ensure(n)) errors.invalid();
    at_ += n;
  }

  Index count(Type type) {
    const double value = number(type);
    if (value < 0) errors.invalid();
    return static_cast<Index>(value);  // Only integer types reach here.
  }

 private:
  std::string_view token() {
    while (ensure(1) && space(static_cast<char>(block_[at_]))) ++at_;
    // Most tokens lie entirely within a block. Only a split token needs a copy.
    std::size_t n = 0;
    while (ensure(1)) {
      const auto begin = at_;
      while (at_ < end_ && !space(static_cast<char>(block_[at_]))) ++at_;
      const auto len = at_ - begin;
      if (len > token_.size() - n) errors.invalid();
      const auto* data = reinterpret_cast<const char*>(block_.data() + begin);
      if (!n && at_ < end_) return {data,len};
      std::memcpy(token_.data()+n,data,len);
      n += len;
      if (at_ < end_) break;
    }
    return {token_.data(), n};
  }
  template<class T>
  T scalar() {
    if (ascii_) return parse<T>(token(),errors);
    if (!ensure(sizeof(T))) errors.invalid();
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

  std::array<char, number_limit> token_;
  std::size_t header_bytes_ = 0;
  bool ascii_ = false, swap_ = false, cr_only_ = false;
};

struct Words {
  std::string_view rest;
  std::string_view next() {
    while (!rest.empty() && space(rest.front())) rest.remove_prefix(1);
    auto word = rest.substr(0, rest.find_first_of(" \t\r\n\v\f"));
    rest.remove_prefix(word.size());
    return word;
  }
  void done() { if (!next().empty()) errors.invalid(); }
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

  Header(PlyInput& in, Budget& budget) : elements(&budget), props(&budget) {
    std::pmr::string line(&budget);
    in.line(line);
    if (line != "ply") errors.invalid();
    bool format = false, vertices = false, faces = false, indices = false;
    std::array<bool,3> coords{};
    for (;;) {
      in.line(line);
      Words words{line};
      const auto key = words.next();
      if (key.empty() || key == "comment" || key == "obj_info") continue;
      if (key == "format" && !format) {
        in.encoding(words.next());
        if (words.next() != "1.0") errors.invalid();
        format = true;
      } else if (!format) {
        errors.invalid();
      } else if (key == "element") {
        auto name = words.next();
        const auto rows = parse<Size>(words.next(),errors);
        auto kind = Kind::other;
        if (name == "vertex") {
          if (std::exchange(vertices, true)) errors.invalid();
          kind = Kind::vertex;
        } else if (name == "face") {
          if (std::exchange(faces, true)) errors.invalid();
          kind = Kind::face;
        } else if (name == "tristrips" && rows) strips = true;
        elements.push_back({kind, rows, props.size(), props.size()});
      } else if (key == "property" && !elements.empty()) {
        auto& element = elements.back();
        const auto type = words.next();
        Type count = Type::none;
        if (type == "list") {
          count = type_of(words.next());
          if (count >= Type::f32) errors.invalid();
        }
        Property p{type_of(count == Type::none ? type : words.next()), count};
        const auto name = words.next();
        if (name.empty()) errors.invalid();
        if (element.kind == Kind::vertex && (name == "x" || name == "y" || name == "z")) {
          p.axis = name.front() - 'x';
          if (count != Type::none || std::exchange(coords[p.axis], true)) errors.invalid();
        }
        if (element.kind == Kind::face && (name == "vertex_indices" || name == "vertex_index")) {
          if (count == Type::none || p.type >= Type::f32 || std::exchange(indices, true)) errors.invalid();
          p.indices = true;
        }
        props.push_back(p);
        ++element.end;
      } else if (key == "end_header") {
        words.done();
        break;
      } else errors.invalid();
      words.done();
    }
    for (const auto& e : elements) {
      if (!e.rows) continue;
      if (e.kind == Kind::vertex && !(coords[0] && coords[1] && coords[2])) errors.invalid();
      if (e.kind == Kind::face && !indices) errors.invalid();
    }
    if (!vertices && !strips) errors.invalid();
  }
};

Mesh decode(const formats::ReadFn& read, std::optional<Size> size, const ModelLimits& limits, std::stop_token stop) {
  Budget budget(limits.working_bytes,errors);
  PlyInput in(budget,read,size,limits.source_bytes,stop);
  Header header(in,budget);
  if (header.strips)
    throw Error::make(Errc::unsupported, "PLY triangle strips").id("am.model.unsupported_faces");

  Builder builder(budget,limits.buffer_bytes,stop);
  bool have_vertices = false;
  for (const auto& e : header.elements) {
    errors.check(stop);
    if (e.begin == e.end) continue;
    in.require(e.rows, e.end - e.begin);
    for (Size row = 0; row < e.rows; ++row) {
      errors.check(stop);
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
        for (Index j = 0; j < n; ++j) {
          errors.check(stop);
          if (!p.indices) {
            in.skip(p.type);
            continue;
          }
          builder.index(in.count(p.type));
        }
        if (p.indices) builder.end_face(!have_vertices);
      }
      if (e.kind == Kind::vertex) builder.vertex(point);
    }
    if (e.kind == Kind::vertex) have_vertices = true;
  }
  in.finish();  // Include even unused trailing bytes in the caller's digest.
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
