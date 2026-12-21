#pragma once

#include "am/services/catalog/indexer.hpp"

namespace am::metadata {
using Json = repository::Json;

struct Request {
  std::string group, action, id;
  Json args = Json::object();
  std::optional<std::uint64_t> expected_rev;
  std::optional<std::string> expected_manifest_sha256;
  bool drop_supporting_claims = false;
  std::optional<std::string> op_id = {};
  std::stop_token stop{};
  unsigned cpu_slots = 0;
};

class Service {
 public:
  explicit Service(catalog::Catalog& catalog) : catalog_(catalog) {}
  Result<Json> execute(const Request&, Json* current = nullptr);
  // A previously retained read snapshot can supply the first optimistic attempt.
  // Explicit client expectations still control retries independently of its age.
  Result<Json> edit_snapshot(const Request&, repository::AssetSnapshot, Json* current = nullptr);

 private:
  Result<Json> edit(const Request&, std::optional<repository::AssetSnapshot>, Json*);
  catalog::Catalog& catalog_;
};
}  // namespace am::metadata
