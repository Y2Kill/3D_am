#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "am/storage/db/sqlite.hpp"

namespace am::match {
using Json = nlohmann::json;
struct Endpoint {
  std::string asset;
  std::int64_t rev = 0;
};
struct Evidence {
  std::string method, kind;
  bool exact = false;
  std::optional<double> score;
  Json details = Json::object();
};
struct MatchResult {
  Endpoint a, b;
  std::string level;
  std::vector<Evidence> evidence;
};
struct Options {
  bool deep = false;
  int identical_max = 6, similar_max = 14;  // Hypotheses, Hamming distance in bits.
  std::uint64_t images_without_features = 0;
  // Hypotheses, not product limits; emitted with every summary.
  double min_jaccard = 0.3, near_jaccard = 0.9;
  std::uint64_t max_file_fanout = 50;
  bool include_weak = false;
  bool hide_decided = false;
  std::optional<std::array<std::string, 2>> after;
  std::function<Result<std::optional<Json>>(const Endpoint&, const Endpoint&)> verdict;
  std::set<std::string> group_by{"set_equal", "set_near", "same_input"};
  std::stop_token stop;
  // Preserve callback-based cancellation when import delegates an external query.
  std::function<bool()> cancelled;
  std::function<void(std::uint64_t, std::uint64_t)> progress;
};
using Sink = std::function<Result<void>(const Json&)>;
// Full external/source references for import plans; lookup keeps bounded examples.
using ObjectEvidenceSink = std::function<Result<void>(std::string_view asset, const Json&)>;
struct LookupObject;
const std::set<std::string>& kinds();
Result<void> validate(const Options&);
class Service {
 public:
  // Borrowed index connection. The caller retains a consistent read transaction.
  explicit Service(sqlite3* database) : database_(database) {}
  // Default fast evidence for a single canonical decision, or a manual marker.
  Result<Json> manual_evidence(const std::array<std::string, 2>& pair) const;
  Result<Json> run_library(const Options&, const Sink&) const;
  Result<std::vector<MatchResult>> find_for_asset(std::string_view, const Options&) const;
  // External facts are never inserted into the library index.
  Result<Json> find_for_object(const LookupObject&, const Options&, bool deep, const Sink&,
                               const ObjectEvidenceSink& = {}) const;

 private:
  sqlite3* database_;
};
}  // namespace am::match
