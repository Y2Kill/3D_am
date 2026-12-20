#pragma once

#include "am/foundation/signature.hpp"

#include <array>
#include <string_view>

namespace am::file_types {
inline constexpr unsigned version = 1;
enum class Class { mesh, cad, slicer, image, video, doc, other };
struct Type {
  std::string_view id;
  Class group;
  std::array<std::string_view, 2> aliases{};
};
inline constexpr Type registry[] = {
    {"3mf", Class::mesh}, {"blend", Class::mesh, {"blend1"}}, {"fbx", Class::mesh},
    {"obj", Class::mesh}, {"ply", Class::mesh}, {"stl", Class::mesh},
    {"step", Class::cad, {"stp"}},
    {"chitubox", Class::slicer}, {"ctb", Class::slicer}, {"gcode", Class::slicer},
    {"lys", Class::slicer}, {"lyt", Class::slicer},
    {"bmp", Class::image}, {"gif", Class::image}, {"jpeg", Class::image, {"jpg", "jpe"}},
    {"png", Class::image}, {"tiff", Class::image, {"tif"}}, {"webp", Class::image},
    {"mp4", Class::video}, {"pdf", Class::doc}, {"txt", Class::doc},
    {"mtl", Class::other}, {"url", Class::other}};

constexpr const Type* lookup(std::string_view extension) noexcept {
  if (extension.empty()) return nullptr;
  for (const auto& type : registry)
    if (type.id == extension || type.aliases[0] == extension || type.aliases[1] == extension) return &type;
  return nullptr;
}

constexpr std::string_view from_path(std::string_view path) noexcept {
  const auto name = path.substr(path.find_last_of("/\\") + 1);
  const auto dot = name.rfind('.');
  if (dot == 0 || dot == name.npos) return {};
  const auto ext = name.substr(dot + 1);
  char lower[sizeof("chitubox")]{};
  if (ext.size() >= sizeof(lower)) return {};
  for (std::size_t i = 0; i < ext.size(); ++i)
    lower[i] = ext[i] >= 'A' && ext[i] <= 'Z' ? static_cast<char>(ext[i] + ('a' - 'A')) : ext[i];
  const auto* type = lookup({lower, ext.size()});
  return type ? type->id : std::string_view{};
}

// Classify stored IDs without normalizing their spelling in a facet.
constexpr Class group(std::string_view id) noexcept {
  if (const auto* type = lookup(id)) return type->group;
  if (id.starts_with("mesh.") || id == "project.blend" || id == "project.3mf") return Class::mesh;
  if (id.starts_with("image.")) return Class::image;
  if (id.starts_with("slice.")) return Class::slicer;
  if (id.starts_with("doc.")) return Class::doc;
  return Class::other;
}
constexpr std::string_view signature_id(FileKind kind) noexcept {
  switch (kind) {
    case FileKind::jpeg: return "jpeg";
    case FileKind::png: return "png";
    case FileKind::webp: return "webp";
    case FileKind::gif: return "gif";
    case FileKind::pdf: return "pdf";
    case FileKind::blend: return "blend";
    case FileKind::ctb: return "ctb";
    case FileKind::mp4: return "mp4";
    case FileKind::stl_binary:
    case FileKind::stl_ascii: return "stl";
    default: return {};
  }
}

struct Less {
  constexpr bool operator()(std::string_view a, std::string_view b) const noexcept {
    const auto x = group(a), y = group(b);
    return x == y ? a < b : x < y;
  }
};
}  // namespace am::file_types
