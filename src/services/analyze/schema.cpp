#include <jsoncons/json.hpp>
#include <jsoncons_ext/jsonschema/jsonschema.hpp>
#include <set>

#include "am/services/analyze/analyze.hpp"
#include "schema_data.hpp"

namespace am::analyze {
std::string_view schema_text() noexcept { return analysis_schema; }
Result<void> validate_report(std::string_view text) {
  auto invalid = [] {
    return Error::make(Errc::invalid_argument, "Invalid analysis report").id("am.analyze.reuse_invalid");
  };
  try {
    static const auto schema = jsoncons::jsonschema::make_json_schema(jsoncons::json::parse(analysis_schema));
    bool valid = true;
    schema.validate(jsoncons::json::parse(text), [&](const jsoncons::jsonschema::validation_message&) {
      valid = false;
      return jsoncons::jsonschema::walk_state::abort;
    });
    if (!valid) {
      return invalid();
    }
    const auto value = Json::parse(text);
    std::set<std::string> roots, objects, handlers;
    for (const auto& r : value.at("roots")) {
      if (!roots.insert(r.at("id").get<std::string>()).second) {
        return invalid();
      }
    }
    for (const auto& h : value.at("handlers")) {
      if (!handlers.insert(h.at("id").get<std::string>()).second) {
        return invalid();
      }
    }
    for (const auto& o : value.at("objects")) {
      if (!objects.insert(o.at("id").get<std::string>()).second || !roots.contains(o.at("root").get<std::string>()) ||
          !handlers.contains(o.at("handler").get<std::string>())) {
        return invalid();
      }
      for (const auto& d : o.at("dependencies")) {
        if (!handlers.contains(d.get<std::string>())) {
          return invalid();
        }
      }
    }
    for (const auto& o : value.at("objects")) {
      if (o.contains("parent") && !objects.contains(o.at("parent").get<std::string>())) {
        return invalid();
      }
    }
    for (const auto& v : value.at("volume_sets")) {
      for (const auto& id : v.at("members")) {
        if (!objects.contains(id.get<std::string>())) {
          return invalid();
        }
      }
    }
    for (const auto& p : value.at("problems")) {
      for (const auto& id : p.at("objects")) {
        if (!objects.contains(id.get<std::string>())) {
          return invalid();
        }
      }
    }
    return {};
  } catch (...) {
    return invalid();
  }
}
}  // namespace am::analyze
