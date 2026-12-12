#pragma once
#include "am/services/import/scan.hpp"
#include "am/services/match/match.hpp"

namespace am::match {
struct LookupRequest {
  import::ScanRequest scan;
  Options matching;
  std::string mode = "fast";
  std::optional<std::filesystem::path> work;
  // Hypothesis from O-17, overridable by the caller/CLI.
  std::uint64_t max_object_hash_bytes = UINT64_C(4) * 1024 * 1024 * 1024;
};
struct LookupEntry {
  std::string id, name, size, path;
  std::optional<std::string> sha256, crc32;
  bool set_member = true, name_usable = true, excluded = false, probable_exclusion = false;
};
struct LookupObject {
  std::string id, kind;
  Json paths = Json::array(), entries = Json::array();
  std::vector<LookupEntry> files;
  std::optional<Json> asset;
  std::set<std::string> reasons;
  bool complete_set = true;
  std::uint64_t hash_skipped = 0, excluded = 0, probable = 0, legacy = 0;
};
// The application owns a consistent read transaction on the borrowed index.
Result<Json> lookup_sources(sqlite3*, const LookupRequest&, const Sink&);
}  // namespace am::match
