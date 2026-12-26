#pragma once
#include <filesystem>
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
};
struct OpenPolicy {
  std::chrono::milliseconds timeout{10000};  // Hypothesis, shared by all paths.
  // Runs on the worker and must own any captured state, even after timeout.
  std::function<void(const LibraryRef&, std::stop_token)> before_open{};
  // Report completed opens immediately on the requesting thread.
  std::function<void(const OpenedLibrary&)> on_ready{};
};
Result<std::vector<OpenedLibrary>> open_libraries(const std::vector<LibraryRef>&,
                                                 std::stop_token = {}, const OpenPolicy& = {});
}  // namespace am::catalog::query
