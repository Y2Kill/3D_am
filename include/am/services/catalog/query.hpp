#pragma once

#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <stop_token>
#include <vector>

#include "am/storage/db/sqlite.hpp"

namespace am::catalog::query {

using Json = nlohmann::json;
Result<Json> parse(std::string_view text);
Result<Json> normalize(const Json& query);
Result<Json> print(const Json& query);

struct Execution {
  std::stop_token stop;
  // A request-local progress observer; may request cancellation.
  std::function<void()> on_progress;
  // Optional diagnostics for an actual page range, with the same parameters and reader snapshot.
  std::function<void(const std::vector<std::string>&)> on_page_plan{};
};

// One reusable reader per caller. A page, count, or facet request owns its transaction.
class Service {
 public:
  static Result<Service> open(const std::filesystem::path& library);
  Result<Json> page(const Json&, int limit = 100, std::string_view after = {}, const Execution& = {});
  Result<Json> count(const Json&, const Execution& = {});
  Result<Json> facets(const Json&, const std::vector<std::string>& fields, int limit_per_field = 50,
                      const Execution& = {});

 private:
  Service(db::Connection db, std::string library_id) : db_(std::move(db)), library_id_(std::move(library_id)) {}
  db::Connection db_;
  std::string library_id_;
};
}  // namespace am::catalog::query
