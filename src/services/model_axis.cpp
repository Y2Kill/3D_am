#include "am/services/model_axis.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <set>
#include <string>
#include <string_view>

#include "am/domain/file_types.hpp"
#include "am/foundation/json_text.hpp"
#include "am/foundation/uuid.hpp"

namespace am::model_axis {
Json definition() {
  constexpr std::array labels{"Z up","Y up","X up","-Z up","-Y up","-X up"};
  Json options = Json::array();
  for (std::size_t i = 0; i < codes.size(); ++i)
    options.push_back({{"id",codes[i]},{"label",labels[i]}});
  return {{"id",field_id},{"schema_revision",1},{"name","Model up axis"},{"type","enum"},
          {"scopes",Json::array({"file"})},{"options",options}};
}
bool compatible(const Json& def) {
  if (!def.is_object() || def.value("id","") != field_id || def.value("type","") != "enum" ||
      !def.contains("scopes") || def.at("scopes") != Json::array({"file"}) || !def.contains("options") ||
      def.contains("default") || def.contains("dependencies") || def.contains("constraints")) return false;
  const auto& options = def.at("options");
  for (auto c : codes)
    if (std::none_of(options.begin(), options.end(), [c](const Json& o) {
          return o.at("id").get_ref<const std::string&>() == c;
        })) return false;
  return true;
}
bool matches(const Json& manifest) {
  if (manifest.contains("field_definitions"))
    for (const auto& d : manifest.at("field_definitions"))
      if (d.at("id") == field_id) return compatible(d);
  return true;
}
bool model(const Json& file) {
  return file.contains("type") ? supports(file.at("type").at("id").get_ref<const std::string&>())
      : supports(file_types::from_path(file.at("storage_path").get_ref<const std::string&>()));
}
std::optional<std::string> value(const Json& file) {
  if (file.contains("metadata") && file.at("metadata").contains("custom_values"))
    for (const auto& v : file.at("metadata").at("custom_values"))
      if (v.at("field_id") == field_id) return v.at("value").get<std::string>();
  return {};
}
Orientation resolve(bool valid, const std::optional<std::string>& code) {
  if (!valid) return {{}, "z", conflict};
  if (!code) return {};
  if (!known(*code)) return {{}, "z", unknown};
  return {code, *code, {}};
}

std::set<std::string> axis_edits(const Json& doc, std::string_view text) {
  std::set<std::string> result;
  if (!doc.contains("field_definitions")) return result;
  const auto& defs = doc.at("field_definitions");
  if (std::none_of(defs.begin(),defs.end(),compatible)) return result;
  // Change.field is opaque in the manifest DOM. Inspect the original strings
  // without converting arbitrary numbers from other extensions to doubles.
  auto tree = json::parse_strict(text);
  if (!tree) return result;
  const auto child = [&](const json::Node& parent, std::string_view key) -> const json::Node& {
    static const json::Node missing;
    for (auto i : parent.children) if (tree->nodes[i].edge == key) return tree->nodes[i];
    return missing;
  };
  for (auto i : child(child(tree->nodes.front(),"history"),"entries").children) {
    const auto& entry = tree->nodes[i];
    const auto& operation = child(entry,"operation").decoded;
    if (operation != "metadata_changed" && operation != "session_committed") continue;
    bool added = false, valid = true;
    std::set<std::string> targets;
    for (auto j : child(entry,"changes").children) {
      const auto& row = tree->nodes[j];
      const auto& target = child(row,"target").decoded;
      const auto& kind = child(row,"kind").decoded;
      if (kind == "field_definition_change" && target == field_id && !added && targets.empty()) {
        added = true;
        continue;
      }
      if (kind != "metadata_set" || child(row,"field").decoded != field_id ||
          !target.starts_with("file:") || !Uuid::parse_canonical(target.substr(5)) || !targets.insert(target).second) {
        valid = false;
        break;
      }
    }
    if (valid && !targets.empty() && added == (operation == "session_committed"))
      result.insert(child(entry,"operation_id").decoded);
  }
  return result;
}
}  // namespace am::model_axis
