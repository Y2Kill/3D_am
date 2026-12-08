#include "detail.hpp"
#include "backup_schema.hpp"
#include "am/foundation/json_text.hpp"
#include "am/foundation/uuid.hpp"
#include <jsoncons/json.hpp>
#include <jsoncons_ext/jsonschema/jsonschema.hpp>
#include <array>
#include <charconv>
#include <set>
#include <utility>

namespace am::backup {
namespace {
using namespace detail;
[[noreturn]] void invalid(const std::string& pointer) {
  throw error(Errc::corrupt_data, "am.backup.manifest_invalid", pointer);
}
bool timestamp_valid(std::string_view value) {
  if (value.size() < 20 || value.back() != 'Z') return false;
  for (std::size_t i = 0; i < 19; ++i) {
    const char expected = i == 4 || i == 7 ? '-' : i == 10 ? 'T' : i == 13 || i == 16 ? ':' : 0;
    if (expected ? value[i] != expected : value[i] < '0' || value[i] > '9') return false;
  }
  if (value.size() != 20) {
    if (value.size() < 22 || value[19] != '.') return false;
    for (std::size_t i = 20; i + 1 < value.size(); ++i) if (value[i] < '0' || value[i] > '9') return false;
  }
  auto integer = [&](std::size_t offset, std::size_t size) {
    unsigned result = 0;
    for (std::size_t i = offset; i < offset + size; ++i) result = result * 10 + static_cast<unsigned>(value[i] - '0');
    return result;
  };
  using namespace std::chrono;
  const year_month_day date{year{static_cast<int>(integer(0, 4))}, month{integer(5, 2)}, day{integer(8, 2)}};
  return date.ok() && integer(0, 4) != 0 && integer(11, 2) < 24 && integer(14, 2) < 60 && integer(17, 2) < 60;
}
void identity(const Json& value, int version, const std::string& pointer) {
  const auto id = Uuid::parse_canonical(value.get_ref<const std::string&>());
  if (!id || id->version() != version || (id->bytes()[8] & 0xc0) != 0x80) invalid(pointer);
}
void digest(const Json& value, const std::string& pointer) {
  const auto& text = value.get_ref<const std::string&>();
  if (text.size() != 64) invalid(pointer);
  for (const auto c : text) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) invalid(pointer);
}
void size(const Json& value, const std::string& pointer) {
  try { (void)number(value); } catch (const Error&) { invalid(pointer); }
}
std::string unsigned_integer(std::string_view token, const std::string& pointer) {
  // Normalize mathematical JSON integers without ever passing through double.
  // Exponent saturation follows from this token's length and uint64's 20 digits.
  if (token.empty() || token.front() == '-') invalid(pointer);
  std::string digits;
  std::size_t at = 0, fraction = 0;
  bool decimal = false;
  for (; at < token.size() && token[at] != 'e' && token[at] != 'E'; ++at) {
    if (token[at] == '.') { decimal = true; continue; }
    digits += token[at]; if (decimal) ++fraction;
  }
  std::int64_t exponent = 0;
  if (at < token.size()) {
    ++at; bool negative = false;
    if (at < token.size() && (token[at] == '+' || token[at] == '-')) negative = token[at++] == '-';
    const auto bound = static_cast<std::int64_t>(token.size() + 20);
    for (; at < token.size(); ++at) exponent = std::min(bound, exponent * 10 + token[at] - '0');
    if (negative) exponent = -exponent;
  }
  const auto first = digits.find_first_not_of('0');
  if (first == std::string::npos) return "0";
  digits.erase(0, first);
  const auto power = exponent - static_cast<std::int64_t>(fraction);
  if (power >= 0) {
    if (power > 20 || digits.size() > 20 - static_cast<std::size_t>(power)) invalid(pointer);
    digits.append(static_cast<std::size_t>(power), '0');
  } else {
    const auto remove = static_cast<std::uint64_t>(-power);
    if (remove >= digits.size()) invalid(pointer);
    for (std::size_t i = digits.size() - static_cast<std::size_t>(remove); i < digits.size(); ++i)
      if (digits[i] != '0') invalid(pointer);
    digits.resize(digits.size() - static_cast<std::size_t>(remove));
  }
  std::uint64_t value = 0;
  const auto result = std::from_chars(digits.data(), digits.data() + digits.size(), value);
  if (result.ec != std::errc{} || result.ptr != digits.data() + digits.size()) invalid(pointer);
  return std::to_string(value);
}
std::string known_numbers(std::string_view source, const am::json::Tree& tree) {
  std::string result; std::size_t start = 0;
  for (const auto& node : tree.nodes) {
    if (node.kind != am::json::Kind::number || node.parent == am::json::no_node) continue;
    const auto& parent = tree.nodes[node.parent];
    std::string pointer;
    if (node.parent == 0 && node.edge == "version") pointer = "/version";
    else if (parent.parent == 0 && parent.edge == "userdata" && node.edge == "schema_version") pointer = "/userdata/schema_version";
    else if (node.edge == "revision" && parent.parent != am::json::no_node) {
      const auto& array = tree.nodes[parent.parent];
      if (array.parent == 0 && array.edge == "assets") pointer = "/assets/" + std::to_string(parent.index) + "/revision";
    }
    if (pointer.empty()) continue;
    result.append(source.substr(start, node.begin - start));
    result += unsigned_integer(source.substr(node.begin, node.end - node.begin), pointer);
    start = node.end;
  }
  result.append(source.substr(start)); return result;
}
} // namespace

std::string_view schema_text() noexcept { return backup_schema; }
std::string_view level_name(Level value) noexcept {
  constexpr std::array names{"copied", "structure", "content", "trial"};
  const auto index = static_cast<std::size_t>(value);
  return index < names.size() ? names[index] : "unknown";
}
std::string_view point_name(Point value) noexcept {
  constexpr std::array names{"temporary_created", "zip_block", "userdata_step", "manifest_written", "before_publish", "after_publish",
                            "restore_temporary_created", "restore_asset", "restore_before_publish", "restore_after_publish",
                            "epoch_opened", "epoch_released"};
  const auto index = static_cast<std::size_t>(value);
  return index < names.size() ? names[index] : "unknown";
}
Result<Json> parse_manifest(std::string_view text, std::size_t max_bytes) {
  try {
    if (!max_bytes || text.size() > max_bytes) invalid("");
    // Three container levels are the complete closed v1 grammar, not a new
    // workload limit. Reject invalid deep input before recursive DOM/schema code.
    // T-056: each intermediate form lives only as long as it is needed (the
    // strict tree and the normalized text end with the parse).
    Json value;
    {
      auto tree = am::json::parse_strict(text, {3, max_bytes});
      if (!tree) throw error(Errc::corrupt_data, "am.backup.manifest_invalid", tree.error().ctx.detail).caused_by(tree.error());
      value = Json::parse(known_numbers(text, *tree), nullptr, false);
    }
    if (value.is_discarded() || !value.is_object()) invalid("");
    // The schema validates the document with a compacted created_at. This is
    // equivalent to the timestamp constraints and avoids platform regex stack
    // limits on fractions. The value is swapped in place for the dump and put
    // back (the key keeps its position), so the validated text is the one the
    // former validation copy produced, without a second document (T-056).
    std::string instance;
    if (value.contains("created_at") && value["created_at"].is_string()) {
      if (!timestamp_valid(value["created_at"].get_ref<const std::string&>())) invalid("/created_at");
      auto created = std::exchange(value["created_at"], Json("2000-01-01T00:00:00Z"));
      instance = value.dump();
      value["created_at"] = std::move(created);
    } else {
      instance = value.dump();
    }
    static const auto schema = jsoncons::jsonschema::make_json_schema(jsoncons::json::parse(backup_schema));
    std::optional<std::string> problem;
    {
      auto document = jsoncons::json::parse(instance);
      std::string().swap(instance);
      schema.validate(document, [&](const jsoncons::jsonschema::validation_message& message) {
        problem = message.instance_location().string(); return jsoncons::jsonschema::walk_state::abort;
      });
    }
    if (problem) invalid(*problem);
    if (!value["version"].is_number_integer() || value["version"] != 1) invalid("/version");
    identity(value["library_id"], 7, "/library_id");
    const auto& schema_version = value["userdata"]["schema_version"];
    if (!schema_version.is_number_integer()) invalid("/userdata/schema_version");
    std::set<std::string> identities;
    for (const auto group : {"assets", "failed"}) {
      for (std::size_t i = 0; i < value[group].size(); ++i) {
        const auto& asset = value[group][i];
        const auto pointer = std::string("/") + group + "/" + std::to_string(i);
        identity(asset["asset_id"], 4, pointer + "/asset_id");
        const auto id = asset["asset_id"].get<std::string>();
        if (!identities.insert(id).second) invalid(pointer + "/asset_id");
        const auto placement = asset["placement"].get<std::string>();
        if (placement == "trash" && !value["trash_included"].get<bool>()) invalid(pointer + "/placement");
        if (std::string_view(group) == "assets") {
          if (asset["path"] != u8(asset_path(id, placement))) invalid(pointer + "/path");
          if (!asset["revision"].is_number_integer()) invalid(pointer + "/revision");
          size(asset["size"], pointer + "/size");
          digest(asset["sha256"], pointer + "/sha256");
          digest(asset["manifest_sha256"], pointer + "/manifest_sha256");
        }
      }
    }
    for (const auto key : {"userdata", "config"}) {
      size(value[key]["size"], std::string("/") + key + "/size");
      digest(value[key]["sha256"], std::string("/") + key + "/sha256");
    }
    return value;
  } catch (const Error& value) { return value; }
  catch (const std::bad_alloc&) { return error(Errc::resource_exhausted, "am.backup.out_of_memory"); }
  catch (const std::exception& value) { return error(Errc::corrupt_data, "am.backup.manifest_invalid", value.what()); }
  catch (...) { return error(Errc::internal, "am.backup.internal"); }
}
namespace detail {
Path asset_path(std::string_view id, std::string_view placement) {
  if (id.size() != 36 || (placement != "assets" && placement != "trash")) invalid("/assets");
  Path path = Path("library") / std::string(placement);
  if (placement == "assets") path /= id.substr(34);
  return path / (std::string(id) + ".zip");
}
void known_damage(Outcome& outcome, const Json& manifest) {
  Json damaged = Json::array();
  for (const auto& asset : manifest["assets"]) if (asset["source_check"] == "failed") {
    const auto id = asset["asset_id"].get<std::string>();
    damaged.push_back(id);
    outcome.diagnostics.push_back(error(Errc::corrupt_data, "am.backup.source_damaged", id).with_severity(Severity::warning));
  }
  if (!damaged.empty()) {
    outcome.value["known_source_damage"] = std::move(damaged);
    if (outcome.status != Status::check_failed) outcome.status = Status::partial;
  }
}
} // namespace detail
} // namespace am::backup
