#pragma once

#include <array>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "am/domain/file_types.hpp"
#include "am/processing/geometry/model.hpp"

namespace am::model_axis {
using Json = nlohmann::ordered_json;
inline constexpr char field_id[] = "user:e3a7b61f-d21d-4a9a-ae19-16d3b165d566";
inline constexpr std::array<std::string_view,6> codes{"z","y","x","neg_z","neg_y","neg_x"};
inline constexpr char conflict[] = "am.model.axis_definition";
inline constexpr char unknown[] = "am.model.axis_unknown";

constexpr std::string_view inferred_type(std::string_view path) noexcept {
  const auto type = file_types::from_path(path);
  if (type == "3mf" && !path.starts_with("content/")) return {};
  return type;
}
constexpr bool supports(std::string_view type) noexcept {
  return geometry::model_format(type) != geometry::ModelFormat::unsupported;
}
constexpr bool known(std::string_view code) noexcept {
  for (auto name : codes) if (name == code) return true;
  return false;
}

struct Orientation {
  std::optional<std::string> saved;
  std::string effective = "z";
  std::string warning;
};
Json definition();
bool compatible(const Json& definition);
bool matches(const Json& manifest);
bool model(const Json& file);
std::optional<std::string> value(const Json& file);
Orientation resolve(bool compatible_definition, const std::optional<std::string>& code);
// Only a complete, unambiguous history entry may advance a pending details draft.
std::set<std::string> axis_edits(const Json& manifest, std::string_view text);
}  // namespace am::model_axis
