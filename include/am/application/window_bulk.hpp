#pragma once
#include "am/services/metadata/service.hpp"

#include <functional>

namespace am::application {
struct WindowBulk {
  std::string action, job;
  std::vector<std::string> ids, skipped;
  metadata::Json args = metadata::Json::object();
  bool confirmed = false;
  std::uintmax_t bytes = 0;
  // Independent decisions use existing single-action jobs on the same selection.
  // They are queued together and run in this order.
  std::vector<WindowBulk> additional{};
  // The manager reviews the union, then limits each tag replacement to its owners.
  std::optional<std::vector<std::string>> owners{};
  std::optional<metadata::Request> link{};
  std::optional<size_t> keptInTrash{};
};
struct WindowPlan {
  metadata::Json rows;
  std::string instance;
  std::int64_t generation = 0;
};
struct BulkResult {
  metadata::Json rows = metadata::Json::array();
  std::vector<std::string> remaining;
  // The state of the first unfinished field, and its error.
  std::string state, message_id;
};
using BulkProgress = std::function<void(size_t, size_t, const std::string&)>;
Result<WindowBulk> inspect_trash(const std::filesystem::path&, const std::string& library,
                                 const std::vector<std::string>& ids);
Result<WindowBulk> pending_bulk(const std::filesystem::path&, const std::string& library);
Result<WindowPlan> review_bulk(const std::filesystem::path&, const std::string&, WindowBulk, std::stop_token);
Result<BulkResult> run_bulk(const std::filesystem::path&, const std::string& library, WindowBulk,
                            std::stop_token stop, std::stop_token cancel, BulkProgress,
                            library::OpenOptions = {});
}  // namespace am::application
