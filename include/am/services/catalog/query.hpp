#pragma once

#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>
#include <map>
#include <set>
#include <optional>
#include <stop_token>
#include <vector>

#include "am/storage/db/sqlite.hpp"
#include "am/services/model_axis.hpp"

namespace am::library {
class Library;
}
namespace am::catalog::query {

using Json = nlohmann::json;
Result<Json> parse(std::string_view text);
Result<Json> normalize(const Json& query);
Result<Json> print(const Json& query);

struct AssetName {
  std::string id, title, first_source;
  std::int64_t sources;
  bool single_file;
};
Result<std::vector<AssetName>> asset_names(library::Library&, const std::vector<std::string>& ids);

struct IndexStamp;
struct Execution {
  std::stop_token stop;
  // A request-local progress observer; may request cancellation.
  std::function<void()> on_progress;
  // Optional diagnostics for an actual page range, with the same parameters and reader snapshot.
  std::function<void(const std::vector<std::string>&)> on_page_plan{};
  // Internal navigation needs an identity even when display is a different word.
  bool include_tag_keys = false;
  // When composing requests, verify the observed stamp inside each transaction.
  const IndexStamp* expected = nullptr;
  // Private GUI projection. Never include personal notes in find-result records.
  bool include_attention = false;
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

// Internal manager projections, never serialized as query or find documents.
struct Counts {
  std::int64_t active = 0, trash = 0;
};
struct ManagedTag {
  std::string display, canonical;
  bool dictionary = false;
  Counts owners;
  std::map<std::string, Counts> spellings;
  std::vector<std::string> links;
};
using CategoryPath = std::vector<std::string>;
struct ManagedCategory {
  std::string display;
  bool dictionary = false;
  std::int64_t position = 0;
  Counts direct, branch;
};
struct ManagedField {
  Json definition;
  Counts values;
};
struct ManagerValues {
  std::string library;
  bool writable = false;
  std::map<std::string, ManagedTag> tags;
  std::map<CategoryPath, ManagedCategory> categories;
  std::map<std::string, ManagedField> fields;
};
struct ManagerFilter {
  enum class Kind { tags, spelling, other_spellings, branch, values, definitions };
  Kind kind = Kind::tags;
  std::vector<std::string> keys;  // Tag keys, path segments or one field ID.
  std::string spelling{};
};
struct ManagerAssets {
  std::vector<std::string> active, trash;
};
struct SourceFile {
  std::string id, path, sha256;
};
enum class PreviewSelection { all, manifest_only };
struct PreviewSources {
  std::string manifest_sha256;
  std::vector<SourceFile> files;
};
struct ModelSource {
  std::string id, path, sha256, size_bytes, type;
  model_axis::Orientation axis;
};
struct ModelSources {
  std::string manifest_sha256;
  std::vector<ModelSource> files;  // By format preference, then largest first, then storage path.
};

struct IndexStamp {
  std::int64_t generation = 0;
  std::string instance;
  bool operator==(const IndexStamp&) const = default;
};

// Internal editor hints. An empty name or URL denotes a missing value.
struct SourceHint {
  std::string kind, name, url;
  std::int64_t assets;
  bool operator==(const SourceHint&) const = default;
};
struct SourceHints {
  IndexStamp stamp;
  std::vector<SourceHint> rows;
  bool more = false;
};

// One reusable reader per caller. Each request owns its transaction.
class Service {
 public:
  static Result<Service> open(const std::filesystem::path& library);
  static Result<Service> open(const library::Library&);
  Result<ManagerValues> manager_values(const Execution& = {});
  Result<ManagerAssets> manager_assets(const ManagerFilter&, const Execution& = {});
  Result<Json> editor_selection(const std::vector<std::string>& ids, const Execution& = {});
  Result<std::set<std::string>> tag_keys(const std::vector<std::string>& tags, const Execution& = {});
  Result<EditorValues> editor_values(const Execution& = {});
  // The editor consumes the whole vocabulary in one snapshot.
  Result<SourceHints> all_source_hints(const Execution& = {});
  // Pass the first page's stamp in Execution::expected for subsequent pages.
  Result<SourceHints> source_hints(int limit, std::int64_t offset, const Execution& = {});
  Result<IndexStamp> stamp(const Execution& = {});
  Result<Json> info(const Execution& = {});
  Result<Json> view(const std::vector<std::string>& ids, const Execution& = {});
  Result<ModelSources> model_sources(std::string_view id, const Execution& = {});
  Result<PreviewSources> preview_sources(std::string_view id, const Execution& = {},
                                         PreviewSelection = PreviewSelection::all);
  Result<Json> page(const Json&, int limit = 100, std::string_view after = {}, const Execution& = {});
  Result<Json> count(const Json&, const Execution& = {});
  Result<Json> facets(const Json&, const std::vector<std::string>& fields, int limit_per_field = 50,
                      const Execution& = {});

 private:
  friend struct MultiQuery;
  Result<Json> page_impl(const Json&, int, std::string_view, const Execution&, Json* positions);
  Result<Json> facets_impl(const Json&, const std::vector<std::string>&, int, const Execution&,
                           struct FacetTotals* totals);
  Service(db::Connection db, std::string library_id, std::string name)
      : db_(std::move(db)), library_id_(std::move(library_id)), name_(std::move(name)) {}
  db::Connection db_;
  bool writable_ = false;
  std::string library_id_, name_;
};
}  // namespace am::catalog::query
