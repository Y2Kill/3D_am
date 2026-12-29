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

// Internal draft API. The base and cancellation token belong to the whole edit.
struct Batch {
  std::string id;
  std::uint64_t revision;
  std::string manifest_sha256;
  std::vector<Request> actions;
  std::stop_token stop{};
  // A draft created during the window's own bulk write follows that one revision.
  std::optional<std::uint64_t> preceding_bulk_revision = {};
};
struct Outcome {
  std::string state, message_id;
};

// Apply one action to a display projection (metadata, origin.sources and primary_preview).
// No disk access. Returns whether the projected value changed.
Result<bool> project(Json& projection, const Request&);

class Service {
 public:
  explicit Service(catalog::Catalog& catalog) : catalog_(catalog) {}
  Result<Json> apply(const Batch&, std::vector<Outcome>&);
  Result<Json> execute(const Request&, Json* current = nullptr);
  // A previously retained read snapshot can supply the first optimistic attempt.
  // Explicit client expectations still control retries independently of its age.
  Result<Json> edit_snapshot(const Request&, repository::AssetSnapshot, Json* current = nullptr);

 private:
  Result<Json> edit(const Request&, std::optional<repository::AssetSnapshot>, Json*);
  catalog::Catalog& catalog_;
};
}  // namespace am::metadata
