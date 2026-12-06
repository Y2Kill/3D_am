#include "am/services/analyze/analyze.hpp"
#include "am/services/import/exclusion_rules.hpp"

namespace am::analyze {
Json handlers(const Request& request) {
  Json out = Json::array({{{"id", "filesystem"}, {"version", "1"}},
                          {{"id", "zip"}, {"version", "3"}},
                          {{"id", "archive_host"}, {"version", "3/1/unavailable"}},
                          {{"id", "volumes"}, {"version", "2"}},
                          {{"id", "exclusions"}, {"version", std::to_string(import::kExclusionRulesVersion)}},
                          {{"id", "3mf"}, {"version", "3"}},
                          {{"id", "ready_asset"}, {"version", "1"}}});
  auto engine = archive::ArchiveHostClient::engine(request.scan.hooks.archive_host, request.scan.stop);
  if (engine) {
    // Adapter revision followed by the verified host protocol and engine identity.
    out[2]["version"] =
        "3/" + std::to_string(engine->protocol) + "/" + engine->engine + "/" + engine->version + "/" + engine->sha256;
    out[2]["protocol"] = engine->protocol;
    out[2]["engine_version"] = engine->version;
    out[2]["engine_sha256"] = engine->sha256;
  }
  for (auto& handler : out) {
    if (const auto at = request.handler_versions.find(handler["id"].get<std::string>());
        at != request.handler_versions.end()) {
      handler["version"] = at->second;
    }
  }
  return out;
}
}  // namespace am::analyze
