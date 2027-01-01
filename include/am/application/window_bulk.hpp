#pragma once
#include "am/services/metadata/service.hpp"

#include <functional>
#include <map>
#include <set>

namespace am::metadata { struct BulkStep; }
namespace am::contracts { struct JobRecord; }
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
  std::string retry_of{};
  metadata::Json frozen{};
  bool missing_definition = false;
};
struct WindowPlan {
  metadata::Json rows;
  std::string instance;
  std::int64_t generation = 0;
};
struct BulkResult {
  std::vector<std::string> jobs;
  metadata::Json rows = metadata::Json::array();
  std::vector<std::string> remaining;
  // The state of the first unfinished field, and its error.
  std::string state, message_id;
};
class WindowOwner;
// Count fields per asset, including the unprocessed
// suffix of each resumed field. A no-op still consumes one outstanding field.
class BulkTargets {
 public:
  BulkTargets() = default;
  explicit BulkTargets(const WindowBulk&);
  void track(const contracts::JobRecord&);
  void release(const std::string& job);
  void completed(const metadata::BulkStep&);
  void completed(const std::string&, std::optional<std::uint64_t> revision);
  bool waiting(const std::string&) const;
  size_t size() const { return assets_.size(); }
  bool contains_job(const std::string& id) const { return jobs_.contains(id); }
  void follow(metadata::Batch&) const;
 private:
  struct Target { size_t pending = 0; std::uint64_t first = 0, last = 0; };
  std::set<std::string> jobs_;
  std::map<std::string, Target> assets_;
  std::map<std::string, std::set<std::string>> pending_;
};
using Prepared = std::function<void(BulkTargets)>;
// The caller supplies only parts not yet superseded in the current history.
Result<WindowBulk> retry_bulk(const std::vector<const contracts::JobRecord*>&, const std::string& library);
Result<WindowBulk> inspect_trash(const std::filesystem::path&, const std::string& library,
                                 const std::vector<std::string>& ids);
Result<WindowBulk> pending_bulk(const std::filesystem::path&, const std::string& library);
Result<WindowPlan> review_bulk(const std::filesystem::path&, const std::string&, WindowBulk, std::stop_token);
Result<BulkResult> run_bulk(WindowOwner&, WindowBulk, std::stop_token stop, std::stop_token cancel,
                            Prepared = {});
}  // namespace am::application
