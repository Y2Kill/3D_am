#include "obj.hpp"

#include <cmath>

#include "mesh_reader.hpp"

namespace am::geometry::detail {
namespace {
using namespace mesh_reader;
constexpr Diagnostics errors{
    "Invalid OBJ data", "am.model.invalid_obj", "OBJ budget exceeded", "OBJ read cancelled",
    "OBJ has no surface", "obj_fan_fallback", "Approximating OBJ polygons with a triangle fan"};

// Keep only a directive or the used part of one number, never an entire
// logical line. curv2 is the longest directive of interest.
class ObjInput final : public Input {
 public:
  using Input::Input;

  void start() {
    if (ensure(3) && block_[0] == 0xef && block_[1] == 0xbb && block_[2] == 0xbf) at_ += 3;
    advance();
  }
  bool more() const { return c_ != eof; }

  std::string_view directive() {
    if (!word()) return {};
    std::size_t n = 0;
    while (part()) {
      if (n == 5) return {};
      if (!c_ && n == 1 && (token_[0] == 'v' || token_[0] == 'f')) errors.invalid();
      token_[n++] = static_cast<char>(c_);
      advance();
    }
    return {token_.data(), n};
  }

  bool word() {
    while (!end() && space(static_cast<char>(c_))) advance();
    return !end();
  }
  double coordinate() {
    if (!word()) errors.invalid();
    const auto value = parse<double>(number(false),errors);
    if (!std::isfinite(value)) errors.invalid();
    return value;
  }
  Index index(std::size_t vertices) {
    const auto id = parse<std::int64_t>(number(true),errors);
    // Texture and normal indices need not be valid or even numeric.
    while (part()) {
      if (!c_) errors.invalid();
      advance();
    }
    if (!id || id > UINT32_MAX || id < -static_cast<std::int64_t>(vertices)) errors.invalid();
    return static_cast<Index>(id < 0 ? static_cast<std::int64_t>(vertices) + id : id - 1);
  }

  void rest(bool geometry) {
    while (c_ != eof && c_ != '\n') {
      if (!c_ && geometry) errors.invalid();
      if (c_ == '#') {
        // A trailing backslash in a comment never joins the next line.
        while (ensure(1) && block_[at_] != '\r' && block_[at_] != '\n') {
          if (geometry && !block_[at_]) errors.invalid();
          ++at_;
        }
      }
      advance();
    }
    if (c_ == '\n') advance();
  }

 private:
  static constexpr int eof = -1;
  int c_ = eof;
  std::array<char,number_limit> token_;

  bool end() const { return c_ == eof || c_ == '\n' || c_ == '#'; }
  bool part() const { return !end() && !space(static_cast<char>(c_)); }

  void advance() {
    if (!ensure(1)) {
      c_ = eof;
      return;
    }
    c_ = block_[at_++];
    const bool join = c_ == '\\' && ensure(1) && (block_[at_] == '\r' || block_[at_] == '\n');
    if (join) c_ = block_[at_++];
    if (c_ == '\r') {
      if (ensure(1) && block_[at_] == '\n') ++at_;
      c_ = '\n';
    }
    if (join) c_ = ' ';
  }

  std::string_view number(bool index_only) {
    std::size_t n = 0;
    while (part() && !(index_only && c_ == '/')) {
      if (!c_ || n == token_.size()) errors.invalid();
      token_[n++] = static_cast<char>(c_);
      advance();
    }
    return {token_.data(),n};
  }
};

Mesh decode(const formats::ReadFn& read, std::optional<Size> size, const ModelLimits& limits, std::stop_token stop) {
  Budget budget(limits.working_bytes,errors);
  ObjInput in(budget,read,size,limits.source_bytes,stop);
  Builder builder(budget,limits.buffer_bytes,stop);
  bool defer = false, faces = false, curved = false;
  for (in.start(); in.more();) {
    errors.check(stop);
    const auto key = in.directive();
    if (key == "v") {
      builder.vertex({in.coordinate(),in.coordinate(),in.coordinate()});
      in.rest(true);
    } else if (key == "f") {
      faces = true;
      while (in.word()) {
        const auto id = in.index(builder.vertices());
        // Once a forward reference occurs, queue the rest in file order.
        if (id >= builder.vertices()) defer = true;
        builder.index(id);
      }
      builder.end_face(defer);
      in.rest(true);
    } else {
      if (key == "curv" || key == "curv2" || key == "surf") curved = true;
      in.rest(false);
    }
  }
  in.finish();
  if (!builder.vertices()) errors.invalid();
  if (curved && !faces)
    throw Error::make(Errc::unsupported, "OBJ curved surfaces").id("am.model.obj_unsupported_faces");
  return builder.finish();
}
}  // namespace

Result<Mesh> read_obj(const formats::ReadFn& read, std::optional<Size> size, const ModelLimits& limits,
                      std::stop_token stop) {
  try {
    return decode(read,size,limits,stop);
  } catch (const Error& error) {
    return error;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted, "OBJ allocation failed").id("am.model.too_large");
  } catch (...) {
    return Error::make(Errc::io_error, "OBJ read failed").id("am.io_error");
  }
}
}  // namespace am::geometry::detail
