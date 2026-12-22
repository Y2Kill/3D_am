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
};
struct BulkResult {
  metadata::Json rows = metadata::Json::array();
  std::vector<std::string> remaining;
  std::string state;
};
using BulkProgress = std::function<void(size_t, size_t, const std::string&)>;
Result<WindowBulk> inspect_trash(const std::filesystem::path&, const std::string& library,
                                 const std::vector<std::string>& ids);
Result<WindowBulk> pending_bulk(const std::filesystem::path&, const std::string& library);
Result<BulkResult> run_bulk(const std::filesystem::path&, const std::string& library, WindowBulk,
                            std::stop_token stop, std::stop_token cancel, BulkProgress);
}  // namespace am::application
