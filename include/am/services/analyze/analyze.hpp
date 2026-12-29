#pragma once
#include <map>

#include "am/services/import/research.hpp"
#include "am/services/import/scan.hpp"

namespace am::analyze {
using Json = import::PlanJson;
struct Request {
  import::ScanRequest scan;
  import::ResearchLevel level = import::ResearchLevel::structure;
  std::filesystem::path output;
  std::optional<std::filesystem::path> reuse;
  bool redact = false;
  // Request-local version replacement for cache invalidation tests only.
  std::map<std::string, std::string> handler_versions;
  std::function<Result<std::uint64_t>(const std::filesystem::path&)> free_space;
};
Result<Json> run(const Request&);
// Removes the result's "warnings" (published reports whose directory flush failed,
// T-054) and returns them as warning diagnostics for the caller to report.
std::vector<Error> take_warnings(Json& result);
Json handlers(const Request&);
std::string_view schema_text() noexcept;
Result<void> validate_report(std::string_view);
}  // namespace am::analyze
