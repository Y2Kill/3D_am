#include "am/services/import/project_3mf.hpp"

#include <optional>
#include <pugixml.hpp>

#include "am/foundation/log.hpp"

namespace am::import {
namespace {
bool ascii_equal(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    auto x = static_cast<unsigned char>(a[i]), y = static_cast<unsigned char>(b[i]);
    if (x >= 'A' && x <= 'Z') x = static_cast<unsigned char>(x + 32);
    if (y >= 'A' && y <= 'Z') y = static_cast<unsigned char>(y + 32);
    if (x != y) return false;
  }
  return true;
}
std::string_view local_name(const char* name) noexcept {
  const std::string_view text(name);
  const auto colon = text.rfind(':');
  return colon == std::string_view::npos ? text : text.substr(colon + 1);
}
}  // namespace

Result<Project3mf> detect_project_3mf(std::span<const Project3mfEntry> entries, const Project3mfReader& read) {
  auto find = [&](std::string_view name) -> std::optional<std::size_t> {
    for (std::size_t i = 0; i < entries.size(); ++i)
      if (entries[i].regular && ascii_equal(entries[i].name, name)) return i;
    return std::nullopt;
  };
  Project3mf result;
  auto fallback = [&](std::string reason) {
    result.reason = std::move(reason);
    // The T-028 rule: the conventional model part name, now without ASCII case.
    if (find("3D/3dmodel.model")) result.basis = Project3mfBasis::name;
    return result;
  };
  const auto rels = find("_rels/.rels");
  if (!rels) return fallback("no_rels");
  if (entries[*rels].size > project_3mf_rels_limit) return fallback("rels_too_large");
  auto text = read(*rels, project_3mf_rels_limit);
  if (!text) {
    const auto& e = text.error();
    if (e.message_id == "am.import.project_3mf_rels_too_large") return fallback("rels_too_large");
    if (e.code == Errc::cancelled || e.code == Errc::resource_exhausted || e.code == Errc::insufficient_space) return e;
    return fallback("rels_invalid");
  }
  // pugixml never loads DTDs or external entities; only the five predefined
  // entities and character references are expanded.
  pugi::xml_document document;
  if (!document.load_buffer(text->data(), text->size(), pugi::parse_default, pugi::encoding_auto)) return fallback("rels_invalid");
  const auto root = document.document_element();
  if (!root || local_name(root.name()) != "Relationships") return fallback("rels_invalid");
  bool related = false;
  for (const auto relationship : root.children()) {
    if (relationship.type() != pugi::node_element || local_name(relationship.name()) != "Relationship") continue;
    if (std::string_view(relationship.attribute("Type").value()) != project_3mf_model_type) continue;
    related = true;
    std::string_view target = relationship.attribute("Target").value();
    // Package-root relationships name parts by absolute part name.
    while (target.starts_with('/')) target.remove_prefix(1);
    if (!target.empty() && find(target)) {
      result.basis = Project3mfBasis::opc;
      result.reason.clear();
      return result;
    }
  }
  return fallback(related ? "model_missing" : "no_model_relationship");
}
bool project_3mf(const Result<Project3mf>& found) {
  if (!found) {
    if (found.error().code == Errc::cancelled) throw found.error();
    // Budget or space exhaustion while reading the relationship part leaves the
    // limit to the archive reader that charged it; the record stays an archive.
    return false;
  }
  if (found->basis == Project3mfBasis::name)
    AM_LOG(info, "import", "import.scan.project_3mf", "3MF recognized by its model part name",
           {{"reason", std::string("project_3mf_by_name")}, {"opc", found->reason}});
  return found->project();
}
}  // namespace am::import
