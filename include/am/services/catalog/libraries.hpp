#pragma once
#include <filesystem>
#include <memory>
#include <string>
#include "am/services/catalog/query.hpp"

namespace am::catalog::query {
struct LibraryRef {
  std::string library_id;  // Empty only for an explicit path without a saved identity.
  std::filesystem::path path;
  std::string name;
};

enum class LibraryState { available, offline, wrong_library, damaged, unsupported_version, index_unusable };
std::string_view state_name(LibraryState);
struct OpenedLibrary {
  LibraryRef ref;
  LibraryState state;
  std::string message_id;
  IndexStamp stamp;
  std::optional<Service> reader;
  std::shared_ptr<const library::Library> handle{};
};
struct OpenPolicy {
  std::chrono::milliseconds timeout{10000};  // Hypothesis, shared by all paths.
  // Optional substitute for opening a read-only library. An empty pointer
  // selects normal discovery. Captures must remain valid even after timeout.
  using Reader = std::shared_ptr<const library::Library>;
  std::function<Reader(const LibraryRef&, std::stop_token)> open{};
  // Report completed opens immediately on the requesting thread.
  std::function<void(const OpenedLibrary&)> on_ready{};
};
Result<std::vector<OpenedLibrary>> open_libraries(const std::vector<LibraryRef>&,
                                                 std::stop_token = {}, const OpenPolicy& = {});

struct MultiQuery {
  int limit = 100;
  std::string after;
  bool count = false;
  std::vector<std::string> facets;
  int facet_limit = 50;
  // Internal identity for composing partial answers. Includes the normalized
  // query, membership and every index instance/generation, never serialized.
  std::function<void(std::string_view)> on_snapshot{};
  // Each request rediscovers the libraries, including previously offline ones.
  // Count and facets share the same membership and index stamps.
  Result<Json> run(const std::vector<LibraryRef>&, const Json&, const Execution& = {},
                   const OpenPolicy& = {}) const;
};
}  // namespace am::catalog::query
