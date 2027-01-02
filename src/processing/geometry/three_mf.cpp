#include "am/processing/geometry/three_mf.hpp"

#include <cmath>
#include <exception>
#include <map>
#include <set>
#include <utility>
#include <expat_config.h>
#include <expat.h>

#include "mesh_reader.hpp"

namespace am::geometry {
namespace {
using namespace detail::mesh_reader;
using Text = std::string_view;
using String = std::pmr::string;
using Triangle = std::array<Index,3>;
constexpr Diagnostics errors{"Invalid 3MF package","am.model.invalid_3mf","3MF budget exhausted",
                             "3MF cancelled","Empty 3MF","", ""};
constexpr Text core = "http://schemas.microsoft.com/3dmanufacturing/core/2015/02|";
constexpr Text production = "http://schemas.microsoft.com/3dmanufacturing/production/2015/06";
constexpr Text materials = "http://schemas.microsoft.com/3dmanufacturing/material/2015/02";
constexpr Text relationships = "http://schemas.openxmlformats.org/package/2006/relationships|";
constexpr Text model_type = "http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel";
// Hypotheses for untrusted packages. The relationship limit matches the import probe.
constexpr Size rels_limit = 64 * 1024, token_limit = 1 << 20;
constexpr unsigned xml_depth = 128, component_depth = 64;

[[noreturn]] void empty_model() {
  throw Error::make(Errc::unsupported,"No 3MF geometry").id("am.model.no_model_3mf");
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + ('a'-'A')) : c; }
String path(Text name, Budget& budget) {
  if (name.starts_with('/')) name.remove_prefix(1);
  if (name.empty() || name.find_first_of("\\:?#") != Text::npos) errors.invalid();
  for (auto rest = name;;) {
    auto slash = rest.find('/');
    auto part = rest.substr(0,slash);
    if (part.empty() || part == "." || part == "..") errors.invalid();
    if (slash == Text::npos) break;
    rest.remove_prefix(slash+1);
  }
  String result(name,&budget);
  for (auto& c : result) c = lower(c);
  return result;
}

Text word(Text& list) {
  const auto first = list.find_first_not_of(" \r\n\t");
  if (first == Text::npos) return {};
  list.remove_prefix(first);
  auto value = list.substr(0,list.find_first_of(" \r\n\t"));
  list.remove_prefix(value.size());
  return value;
}

struct Attributes {
  const char** entries;
  Text get(Text name, Text fallback = {}) const {
    for (auto p = entries; *p; p += 2)
      if (name == *p) return p[1];
    return fallback;
  }
};

template<class T> T number(Text value) {
  if (value.size() > number_limit) errors.limit();
  const auto n = parse<T>(value,errors);
  if constexpr (std::is_floating_point_v<T>) if (!std::isfinite(n)) errors.invalid();
  return n;
}

double mm(Text unit) {
  if (unit == "millimeter") return 1;
  if (unit == "micron") return 0.001;
  if (unit == "centimeter") return 10;
  if (unit == "inch") return 25.4;
  if (unit == "foot") return 304.8;
  if (unit == "meter") return 1000;
  errors.invalid();
}

Point finite(Point p) {
  for (double x : p) if (!std::isfinite(x)) errors.invalid();
  return p;
}

// Core stores four rows of three numbers. Points are row vectors, and the
// fourth row is a translation in the units of the containing part.
struct Transform {
  Point x{1,0,0}, y{0,1,0}, z{0,0,1}, t{};
  Point linear(Point p) const {
    Point q;
    for (int j=0; j<3; ++j) q[j] = p[0]*x[j] + p[1]*y[j] + p[2]*z[j];
    return finite(q);
  }
  Point apply(Point p) const {
    auto q = linear(p);
    for (int j=0; j<3; ++j) q[j] += t[j];
    return finite(q);
  }
  Transform then(const Transform& outer) const {
    return {outer.linear(x),outer.linear(y),outer.linear(z),outer.apply(t)};
  }
  bool mirrored() const {
    const double det = x[0]*(y[1]*z[2]-y[2]*z[1]) - x[1]*(y[0]*z[2]-y[2]*z[0])
                     + x[2]*(y[0]*z[1]-y[1]*z[0]);
    if (!std::isfinite(det) || det == 0) errors.invalid();
    return det < 0;
  }
};

Transform transform(Text value, double scale) {
  Transform m;
  if (!value.data()) return m;
  for (auto row : {&m.x,&m.y,&m.z,&m.t})
    for (auto& x : *row) x = number<double>(word(value));
  if (!word(value).empty()) errors.invalid();
  for (auto& x : m.t) x *= scale;
  finite(m.t);
  m.mirrored();
  return m;
}

struct Object;
struct Link {
  Transform matrix;
  String part;
  Index id;
  Object* target;
};

struct Cost {
  Size vertices = 0, triangles = 0, visits = 1;
  unsigned depth = 1;
  void add(const Cost& cost, const ModelLimits& limits) {
    // No sum can wrap: each operand was bounded on the preceding step.
    vertices += cost.vertices;
    triangles += cost.triangles;
    visits += cost.visits;
    depth = std::max(depth,1+cost.depth);
    if (vertices > UINT32_MAX || triangles > INT32_MAX/3 ||
        vertices*sizeof(Point) + triangles*sizeof(Triangle) > limits.working_bytes ||
        triangles > limits.buffer_bytes/sizeof(Triangle) ||
        visits > limits.working_bytes/sizeof(Link)) errors.limit();
  }
};

struct Object {
  explicit Object(Budget& b) : vertices(&b), faces(&b), links(&b) {}
  std::pmr::vector<Point> vertices;
  std::pmr::vector<Triangle> faces;
  std::pmr::vector<Link> links;
  bool hidden = false, mesh = false, components = false;
  bool has_vertices = false, has_triangles = false;
  std::optional<Cost> cost;
};

struct Part {
  explicit Part(Budget& b) : objects(&b), items(&b) {}
  std::pmr::map<Index,Object> objects;
  std::pmr::vector<Link> items;

  Object* find(Index id) {
    auto it = objects.find(id);
    if (it == objects.end()) errors.invalid();
    return &it->second;
  }
};

// Expat's allocator has no context argument. Each synchronous parse binds
// the calling thread's budget, restoring the previous one on nested reads.
struct XmlMemory {
  static thread_local XmlMemory* active;
  Budget& budget;
  XmlMemory* previous;
  std::exception_ptr failure;
  explicit XmlMemory(Budget& b) : budget(b), previous(std::exchange(active,this)) {}
  ~XmlMemory() { active = previous; }

  struct alignas(std::max_align_t) Header { std::size_t size; };
  static void* allocate(std::size_t bytes) noexcept {
    try {
      if (bytes > SIZE_MAX-sizeof(Header)) errors.limit();
      auto* h = static_cast<Header*>(active->budget.allocate(bytes+sizeof(Header)));
      h->size = bytes;
      return h+1;
    } catch (...) {
      active->failure = std::current_exception();
      return nullptr;
    }
  }
  static void release(void* p) noexcept {
    if (!p) return;
    auto* h = static_cast<Header*>(p)-1;
    active->budget.deallocate(h,h->size+sizeof(Header));
  }
  static void* resize(void* p, std::size_t bytes) noexcept {
    auto* q = allocate(bytes);
    if (q && p) {
      std::memcpy(q,p,std::min(bytes,(static_cast<Header*>(p)-1)->size));
      release(p);
    }
    return q;
  }
};
thread_local XmlMemory* XmlMemory::active = nullptr;

enum class Element { ignore, model, resources, object, mesh, vertices, triangles, components, build, rels };

class Xml {
 public:
  Xml(Budget& b, std::stop_token stop, Part* part, bool root)
      : target(&b), budget_(b), stop_(stop), part_(part), root_(root), prefixes_(&b) {}

  String target;
  std::vector<std::string>* thumbnails = nullptr;
  void read(const PartStream& stream) {
    XmlMemory memory(budget_);
    const XML_Memory_Handling_Suite allocator{XmlMemory::allocate,XmlMemory::resize,XmlMemory::release};
    parser_ = XML_ParserCreate_MM("UTF-8",&allocator,"|");
    std::unique_ptr<XML_ParserStruct,decltype(&XML_ParserFree)> guard(parser_,XML_ParserFree);
    if (memory.failure) std::rethrow_exception(memory.failure);
    if (!parser_) errors.limit();
    XML_SetUserData(parser_,this);
    XML_SetStartDoctypeDeclHandler(parser_,[](void* p,const char*,const char*,const char*,int) {
      self(p).reject();
    });
    XML_SetEntityDeclHandler(parser_,[](void* p,const char*,int,const char*,int,const char*,const char*,
                                       const char*,const char*) { self(p).reject(); });
    XML_SetXmlDeclHandler(parser_,[](void* p,const char*,const char* enc,int) {
      if (enc && (std::strlen(enc) != 5 ||
          !std::equal(enc,enc+5,"utf-8",[](char a,char b){return lower(a)==b;}))) self(p).reject();
    });
    // Entity expansion is disabled. Keep a nonzero activation threshold for
    // allocation amplification: even an empty document needs parser state.
    if (!XML_SetParamEntityParsing(parser_,XML_PARAM_ENTITY_PARSING_NEVER) ||
        !XML_SetBillionLaughsAttackProtectionMaximumAmplification(parser_,1.0f) ||
        !XML_SetBillionLaughsAttackProtectionActivationThreshold(parser_,0) ||
        !XML_SetAllocTrackerActivationThreshold(parser_,token_limit) ||
        !XML_SetReparseDeferralEnabled(parser_,XML_TRUE)) errors.invalid();

    XML_SetStartNamespaceDeclHandler(parser_,[](void* p,const char* prefix,const char* uri) {
      auto& x = self(p);
      if (x.depth_ == 0 && prefix && uri) x.callback([&] {
        x.prefixes_.try_emplace(prefix,Text(uri)==production || Text(uri)==materials);
      });
    });
    XML_SetElementHandler(parser_,[](void* p,const char* tag,const char** attrs) {
      auto& x = self(p);
      x.callback([&] {
        if (x.depth_ == xml_depth) errors.limit();
        auto next = x.start(tag,{attrs});
        x.stack_[x.depth_++] = next;
      });
    },[](void* p,const char*) {
      auto& x = self(p);
      x.callback([&] {
        if (x.stack_[--x.depth_] == Element::object) {
          if (x.object_->mesh == x.object_->components) errors.invalid();
          x.object_ = nullptr;
        }
      });
    });
    XML_SetDefaultHandler(parser_,[](void* p,const char*,int length) {
      if (length > int(token_limit)) self(p).callback([] { errors.limit(); });
    });

    Size supplied = 0;
    for (;;) {
      errors.check(stop_);
      auto* bytes = static_cast<std::uint8_t*>(XML_GetBuffer(parser_,int(block_size)));
      if (memory.failure) std::rethrow_exception(memory.failure);
      if (!bytes) errors.limit();
      auto n = stream({bytes,block_size});
      if (!n) throw n.error();
      if (*n > block_size) errors.invalid();
      supplied += *n;
      if (!part_ && supplied > rels_limit) errors.limit();
      // Refuse UTF-16 even when XML starts with an auto-detected BOM.
      if (std::memchr(bytes,0,*n)) errors.invalid();
      auto ok = XML_ParseBuffer(parser_,int(*n),!*n);
      if (memory.failure) std::rethrow_exception(memory.failure);
      if (failure_) std::rethrow_exception(failure_);
      if (!ok) errors.invalid();
      const auto consumed = XML_GetCurrentByteIndex64(parser_);
      if (supplied - Size(std::max<std::int64_t>(consumed,0)) > token_limit) errors.limit();
      if (!*n) break;
    }
    errors.check(stop_);
  }

 private:
  Budget& budget_;
  std::stop_token stop_;
  Part* part_;
  bool root_;
  std::pmr::map<String,bool,std::less<>> prefixes_;
  XML_Parser parser_{};
  std::exception_ptr failure_;
  std::array<Element,xml_depth> stack_{};
  unsigned depth_ = 0;
  Object* object_ = nullptr;
  double scale_ = 1;
  bool resources_ = false, build_ = false;

  static Xml& self(void* p) { return *static_cast<Xml*>(p); }
  void reject() noexcept { XML_StopParser(parser_,XML_FALSE); }
  template<class F> void callback(F fn) noexcept {
    if (failure_) return;
    try {
      if (XML_GetCurrentByteCount64(parser_) > token_limit) errors.limit();
      fn();
    } catch (...) {
      failure_ = std::current_exception();
      reject();
    }
  }

  void required(Text list) {
    while (true) {
      auto prefix = word(list);
      if (prefix.empty()) return;
      auto it = prefixes_.find(prefix);
      if (it == prefixes_.end()) errors.invalid();
      if (!it->second)
        throw Error::make(Errc::unsupported,"Required 3MF extension").id("am.model.required_extension_3mf");
    }
  }

  Link link(Attributes a) {
    auto id = number<Index>(a.get("objectid"));
    auto external = a.get("http://schemas.microsoft.com/3dmanufacturing/production/2015/06|path");
    if (external.data() && (!root_ || !external.starts_with('/'))) errors.invalid();
    auto* local = external.data() ? nullptr : part_->find(id);
    if (!id || (local && local == object_)) errors.invalid();
    return {transform(a.get("transform"),scale_),external.data() ? path(external,budget_) : String(&budget_),id,local};
  }

  Element start(Text tag, Attributes a) {
    using enum Element;
    const auto parent = depth_ ? stack_[depth_-1] : ignore;
    if (depth_ && parent == ignore) return ignore;
    if (!part_) {
      if (tag.starts_with(relationships)) tag.remove_prefix(relationships.size());
      if (!depth_) {
        if (tag != "Relationships") errors.invalid();
        return rels;
      }
      if (thumbnails) {
        constexpr Text thumbnail = "http://schemas.openxmlformats.org/package/2006/relationships/metadata/thumbnail";
        if (parent == rels && tag == "Relationship" && a.get("Type") == thumbnail &&
            a.get("TargetMode","Internal") == "Internal" && thumbnails->size() < image::PictureLimits::candidates) {
          try {
            thumbnails->emplace_back(path(a.get("Target"),budget_));
          } catch (const Error& error) {
            if (error.code != Errc::corrupt_data) throw;
          }
        }
        return ignore;
      }
      if (parent == rels && tag == "Relationship" && a.get("Type") == model_type) {
        if (!target.empty() || a.get("TargetMode","Internal") != "Internal") errors.invalid();
        target = path(a.get("Target"),budget_);
      }
      return ignore;
    }
    if (!tag.starts_with(core)) {
      if (!depth_) errors.invalid();
      return ignore;
    }
    tag.remove_prefix(core.size());
    if (!depth_) {
      if (tag != "model") errors.invalid();
      required(a.get("requiredextensions"));
      scale_ = mm(a.get("unit","millimeter"));
      return model;
    }
    if (parent == vertices && tag == "vertex") {
      auto coord = [&](Text name) { return number<double>(a.get(name))*scale_; };
      object_->vertices.push_back(finite({coord("x"),coord("y"),coord("z")}));
    } else if (parent == triangles && tag == "triangle") {
      Triangle face{number<Index>(a.get("v1")),number<Index>(a.get("v2")),number<Index>(a.get("v3"))};
      for (auto index : face) if (index >= object_->vertices.size()) errors.invalid();
      object_->faces.push_back(face);
    } else if (parent == model && tag == "resources") {
      if (std::exchange(resources_,true)) errors.invalid();
      return resources;
    } else if (parent == model && tag == "build" && root_) {
      if (std::exchange(build_,true)) errors.invalid();
      return build;
    } else if (parent == resources && tag == "object") {
      auto id = number<Index>(a.get("id"));
      auto [it,inserted] = part_->objects.try_emplace(id,budget_);
      if (!id || !inserted) errors.invalid();
      object_ = &it->second;
      auto type = a.get("type","model");
      object_->hidden = type == "support" || type == "other";
      return object;
    } else if (parent == object && tag == "mesh") {
      if (std::exchange(object_->mesh,true)) errors.invalid();
      return mesh;
    } else if (parent == mesh && tag == "vertices") {
      if (std::exchange(object_->has_vertices,true)) errors.invalid();
      return vertices;
    } else if (parent == mesh && tag == "triangles") {
      if (std::exchange(object_->has_triangles,true)) errors.invalid();
      return triangles;
    } else if (parent == object && tag == "components") {
      if (std::exchange(object_->components,true)) errors.invalid();
      return components;
    } else if (parent == components && tag == "component") {
      object_->links.push_back(link(a));
    } else if (parent == build && tag == "item") {
      part_->items.push_back(link(a));
    }
    return ignore;
  }
};

class Assembly {
 public:
  Assembly(const OpenPart& open, ModelLimits limits, std::stop_token stop)
      : open_(open), limits_(limits), stop_(stop), budget_(limits.working_bytes,errors), parts_(&budget_) {}

  Mesh read() {
    errors.check(stop_);
    String main(&budget_);
    auto rels = open_("_rels/.rels");
    if (rels) {
      Xml document(budget_,stop_,nullptr,true);
      document.read(*rels);
      main = std::move(document.target);
    } else if (rels.error().code != Errc::not_found) throw rels.error();
    const bool fallback = main.empty();
    if (fallback) main = "3d/3dmodel.model";
    auto& root = load(main,true,fallback);
    Cost total;
    for (auto& item : root.items) total.add(measure(item,1),limits_);
    if (!total.triangles) empty_model();

    Builder builder(budget_,limits_.buffer_bytes,stop_);
    for (const auto& item : root.items) emit(builder,*item.target,item.matrix);
    auto mesh = builder.finish();
    mesh.units_known = true;
    return mesh;
  }

 private:
  const OpenPart& open_;
  ModelLimits limits_;
  std::stop_token stop_;
  Budget budget_;
  std::pmr::map<String,Part> parts_;

  Part& load(const String& name, bool root, bool fallback) {
    auto [it,inserted] = parts_.try_emplace(name,budget_);
    if (!inserted) {
      if (&it->second == root_) errors.invalid();
      return it->second;
    }
    if (root) root_ = &it->second;
    auto stream = open_(name);
    if (!stream) {
      if (stream.error().code != Errc::not_found) throw stream.error();
      if (fallback) empty_model();
      errors.invalid();
    }
    Xml(budget_,stop_,&it->second,root).read(*stream);
    return it->second;
  }
  Part* root_ = nullptr;

  // Local edges always point backwards; external edges can only leave the
  // root. Memoize counts, not transformed geometry, for shared subassemblies.
  Cost measure(Link& link, unsigned level) {
    errors.check(stop_);
    if (level > component_depth) errors.limit();
    if (!link.target) link.target = load(link.part,false,false).find(link.id);
    auto& obj = *link.target;
    if (!obj.cost) {
      Cost cost;
      if (obj.components) {
        for (auto& child : obj.links) cost.add(measure(child,level+1),limits_);
      } else if (!obj.hidden && !obj.faces.empty()) {
        cost.vertices = obj.vertices.size();
        cost.triangles = obj.faces.size();
      }
      obj.cost = cost;
    }
    if (obj.cost->depth > component_depth-level+1) errors.limit();
    return *obj.cost;
  }

  void emit(Builder& builder, const Object& object, const Transform& m) {
    errors.check(stop_);
    if (!object.cost->triangles) return;
    const bool reverse = m.mirrored();
    if (object.components) {
      for (const auto& child : object.links) emit(builder,*child.target,child.matrix.then(m));
      return;
    }
    auto offset = static_cast<Index>(builder.vertices());
    for (auto p : object.vertices) {
      errors.check(stop_);
      builder.vertex(m.apply(p));
    }
    for (auto face : object.faces) {
      errors.check(stop_);
      if (reverse) std::swap(face[1],face[2]);
      for (auto index : face) builder.index(offset+index);
      builder.end_face(false);
    }
  }
};
}  // namespace

#ifdef AM_PROJECT_PICTURES
Result<image::Reduced> picture_3mf(const OpenPart& open, std::span<const std::string_view> names,
                                    image::Limits bounds, std::stop_token stop) {
  using P = image::PictureLimits;
  try {
    errors.check(stop);
    std::vector<std::string> targets;
    auto rels = open("_rels/.rels");
    if (rels) {
      Budget budget(P::encoded,errors);
      Xml document(budget,stop,nullptr,true);
      document.thumbnails = &targets;
      document.read(*rels);
    } else if (rels.error().code != Errc::not_found) throw rels.error();

    // Keep the lowest numbered plates even when a package contains many more.
    using Rank = std::pair<int,std::uint32_t>;
    std::set<std::pair<Rank,std::string>> ranked;
    for (auto name : names) {
      errors.check(stop);
      if (name.size() > 64) continue;  // Fixed names or a decimal plate number.
      std::string key(name);
      std::transform(key.begin(),key.end(),key.begin(),lower);
      Rank rank{1,0};
      if (key != "metadata/thumbnail.png") {
        Text rest(key);
        constexpr Text prefix = "metadata/plate_";
        if (!rest.starts_with(prefix)) continue;
        rest.remove_prefix(prefix.size());
        const auto r = std::from_chars(rest.data(),rest.data()+rest.size(),rank.second);
        if (r.ec != std::errc{}) continue;
        rest.remove_prefix(static_cast<std::size_t>(r.ptr-rest.data()));
        if (rest != ".png" && rest != "_small.png") continue;
        rank.first = rest == ".png" ? 0 : 2;
      }
      ranked.emplace(rank,key);
      if (ranked.size() > P::candidates) ranked.erase(std::prev(ranked.end()));
    }
    for (const auto& entry : ranked) {
      errors.check(stop);
      if (targets.size() == P::candidates) break;
      const auto& name = entry.second;
      if (std::find(targets.begin(),targets.end(),name) == targets.end()) targets.push_back(name);
    }
    image::Reduced result{{},"no_image"};
    auto left = P::total;
    std::vector<std::uint8_t> block(P::block);
    for (const auto& name : targets) {
      errors.check(stop);
      auto part = open(name);
      if (!part) {
        if (part.error().code != Errc::not_found) throw part.error();
        result.reason = "decode_failed";
        continue;
      }
      std::vector<std::uint8_t> data;
      for (;;) {
        errors.check(stop);
        auto n = (*part)(block);
        if (!n) throw n.error();
        if (!*n) break;
        if (*n > block.size()) errors.invalid();
        if (*n > left) errors.limit();
        left -= *n;
        if (*n > P::encoded-data.size()) {
          result.reason = "too_large";
          data.clear();
          break;
        }
        data.insert(data.end(),block.data(),block.data()+*n);
      }
      if (data.empty()) {
        if (result.reason == "no_image") result.reason = "decode_failed";
        continue;
      }
      auto decoded = image::encoded_picture(data,bounds,stop);
      if (!decoded) return decoded.error();
      if (decoded->reason.empty()) return decoded;
      result.reason = decoded->reason;
    }
    return result;
  } catch (const Error& error) {
    if (error.code == Errc::corrupt_data) return image::Reduced{{},"decode_failed"};
    if (error.ctx.operation == "model.limit") return image::Reduced{{},"too_large"};
    return error;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted,"3MF allocation failed").id("am.model.too_large");
  } catch (...) {
    return Error::make(Errc::io_error,"3MF picture read failed").id("am.io_error");
  }
}
#endif

Result<Mesh> read_3mf(const OpenPart& open, const ModelLimits& limits, std::stop_token stop) {
  try {
    return Assembly(open,limits,stop).read();
  } catch (const Error& error) {
    if (error.message_id == "am.model.no_surface")
      return Error::make(Errc::unsupported,"No 3MF geometry").id("am.model.no_model_3mf");
    return error;
  } catch (const std::bad_alloc&) {
    return Error::make(Errc::resource_exhausted,"3MF allocation failed").id("am.model.too_large");
  } catch (...) {
    return Error::make(Errc::io_error,"3MF read failed").id("am.io_error");
  }
}
}  // namespace am::geometry
