#pragma once
#include "am/services/asset_files/service.hpp"

#include <chrono>
#include <functional>
#include <stop_token>

namespace am::application::copies {
struct Options {
  std::filesystem::path state;  // default_state_dir(), independent of the log directory
  bool safe_mode = false;
  std::chrono::seconds retention{std::chrono::days(7)};  // hypothesis
  std::chrono::milliseconds quiet{2000}, timeout{30000};  // hypotheses
  // Test observer, never persisted.
  std::function<void(std::string_view)> point{};
};
struct File {
  std::string relative, role, sha256;
  paths::FileIdentity identity;
  bool changed = false;
};
struct Copy {
  std::string id, phase, application_id;
  std::filesystem::path directory, library_root;
  repository::AssetRef asset;
  repository::FileVersion base;
  std::uint64_t revision = 0;
  std::int64_t opened = 0;
  std::vector<File> files;
  std::vector<std::string> warnings;
  std::string pending_job, pending_action, pending_path;
  bool conflict = false;
  std::optional<Error> issue;
};
// All disk operations run on a worker. No launch or automatic write-back.
Result<Copy> open(const Options&, library::Library&, const repository::AssetRef&,
                  const repository::FileVersion&, std::string application_id, std::stop_token = {});
// Check the whole selection before issuing any files. The index identifies
// the first failure. A retry can reuse one still-current, undelivered batch.
struct BatchCheck {
  std::size_t index = 0;
  bool reuse = false;
};
Result<void> check_batch(const Options&, library::Library&, const repository::AssetRef&,
                         const std::vector<repository::FileVersion>&, const std::vector<Copy>& previous,
                         BatchCheck&, std::stop_token = {},
                         std::optional<std::uintmax_t> available = {});
// Includes unrecognized folders, broken records and incomplete publications.
Result<std::vector<Copy>> list(const Options&);
Result<Copy> recover(const Options&, std::string id, std::stop_token = {});
Result<std::size_t> cleanup(const Options&, std::stop_token = {});
// Only after confirmation of this exact path and digest.
Result<void> discard(const Options&, std::string id, std::string relative,
                     std::string confirmed_sha256, std::stop_token = {});
// Startup/focus use metadata only. Check Now compares complete byte streams.
// A candidate from the fast scan needs Check Now before showing a digest.
enum class Scan { metadata, full };
Result<Copy> inspect(const Options&, std::string id, Scan, std::stop_token = {});

enum class Action { add, replace };
struct Return {
  std::string id, relative, sha256;
  Action action = Action::add;
  bool keep_duplicates = false;
  bool confirmed = false;
};
// Preview never schedules work. Confirm both Add and Replace for exactly the
// displayed bytes. Persist the job and operation IDs before giving the spec
// to the regular owner queue.
Result<repository::Json> preview(const Options&, catalog::Catalog&, const Return&, std::stop_token = {});
Result<contracts::JobSpec> prepare(const Options&, catalog::Catalog&, const Return&, std::stop_token = {});
// Read-only with respect to the library. Never runs or requeues a job.
Result<Copy> reconcile(const Options&, catalog::Catalog&, std::string id);
// Forget only the displayed pending return. Does not cancel a job or touch working files.
Result<Copy> clear_pending(const Options&, std::string id, std::string expected_job, bool confirmed);
}  // namespace am::application::copies
