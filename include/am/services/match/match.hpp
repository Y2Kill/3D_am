#pragma once
#include <functional>
#include <nlohmann/json.hpp>
#include <set>
#include <stop_token>

#include "am/storage/db/sqlite.hpp"

namespace am::match {
using Json = nlohmann::json;
struct Options {
  // Hypotheses, not product limits; emitted with every summary.
  double min_jaccard = 0.3, near_jaccard = 0.9;
  std::uint64_t max_file_fanout = 50;
  bool include_weak = false;
  std::set<std::string> group_by{"set_equal", "set_near", "same_input"};
  std::stop_token stop;
  std::function<void(std::uint64_t, std::uint64_t)> progress;
};
using Sink = std::function<Result<void>(const Json&)>;
const std::set<std::string>& kinds();
Result<void> validate(const Options&);
class Service {
 public:
  // Borrowed index connection. The caller retains a consistent read transaction.
  explicit Service(sqlite3* database) : database_(database) {}
  Result<Json> run_library(const Options&, const Sink&) const;
  Result<std::vector<Json>> find_for_asset(std::string_view, const Options&) const;

 private:
  sqlite3* database_;
};
}  // namespace am::match
