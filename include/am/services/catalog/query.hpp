#pragma once

#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <stop_token>
#include <vector>

#include "am/storage/db/sqlite.hpp"

namespace am::library {
class Library;
}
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
  // Internal navigation needs an identity even when display is a different word.
  bool include_tag_keys = false;
};

// Editor-only snapshot. Category segments retain literal slashes.
struct EditorValue {
  std::string key, display;
  std::vector<std::string> path, keys, aliases, synonyms;
  std::int64_t count = 0;
  bool dictionary = false;
};
struct EditorValues {
  std::vector<EditorValue> tags, categories;
  std::string instance;
  std::int64_t generation = 0;
  // Only an own spelling or an alias can be substituted on Enter.
  struct Match { std::size_t index; bool exact; };
  Result<std::vector<Match>> filter(bool category, std::string_view input, std::size_t limit) const;
};

struct SourceFile {
  std::string id, path, sha256;
};
struct PreviewSources {
  std::string manifest_sha256;
  std::vector<SourceFile> files;
};

// One reusable reader per caller. Each request owns its transaction.
class Service {
 public:
  static Result<Service> open(const std::filesystem::path& library);
  static Result<Service> open(const library::Library&);
  Result<Json> editor_selection(const std::vector<std::string>& ids, const Execution& = {});
  Result<EditorValues> editor_values(const Execution& = {});
  Result<Json> info(const Execution& = {});
  Result<Json> view(const std::vector<std::string>& ids, const Execution& = {});
  Result<PreviewSources> preview_sources(std::string_view id, const Execution& = {});
  Result<Json> page(const Json&, int limit = 100, std::string_view after = {}, const Execution& = {});
  Result<Json> count(const Json&, const Execution& = {});
  Result<Json> facets(const Json&, const std::vector<std::string>& fields, int limit_per_field = 50,
                      const Execution& = {});

 private:
  Service(db::Connection db, std::string library_id, std::string name)
      : db_(std::move(db)), library_id_(std::move(library_id)), name_(std::move(name)) {}
  db::Connection db_;
  std::string library_id_, name_;
};
}  // namespace am::catalog::query
