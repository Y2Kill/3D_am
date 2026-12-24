#pragma once
#include <array>
#include <optional>
#include "am/foundation/result.hpp"
#include "am/foundation/json_text.hpp"

namespace am::contracts {
enum class JobState { queued, running, paused, needs_decision, waiting_resources, resource_error,
                      cannot_continue_safely, succeeded, failed, cancelled };
inline constexpr std::array<std::string_view,10> job_state_names{
  "queued","running","paused","needs_decision","waiting_resources","resource_error",
  "cannot_continue_safely","succeeded","failed","cancelled"};
inline std::string_view job_state_name(JobState state) noexcept {
  const auto i = static_cast<std::size_t>(state);
  return i < job_state_names.size() ? job_state_names[i] : std::string_view{};
}
inline std::optional<JobState> parse_job_state(std::string_view name) noexcept {
  for (std::size_t i = 0; i < job_state_names.size(); ++i)
    if (job_state_names[i] == name) return static_cast<JobState>(i);
  return {};
}
constexpr bool job_terminal(JobState state) noexcept { return state == JobState::succeeded || state == JobState::cancelled; }
constexpr bool job_transition_allowed(JobState from, JobState to) noexcept {
  using enum JobState;
  switch (from) {
    case queued: return to == running || to == paused || to == cancelled;
    case running: return to == paused || to == needs_decision || to == waiting_resources || to == resource_error ||
      to == cannot_continue_safely || to == succeeded || to == failed || to == cancelled || to == queued;
    case paused: case needs_decision: case waiting_resources: case cannot_continue_safely:
      return to == queued || to == cancelled;
    case resource_error: return to == queued || to == failed || to == cancelled;
    case failed: return to == queued;
    default: return false;
  }
}
constexpr bool job_finished(JobState state) noexcept { return job_terminal(state) || state == JobState::failed; }

// UI verbs and executor controls share one state table. Hierarchy and
// neighbour checks are applied to the actual records at the point of use.
constexpr bool job_action_allowed(JobState state, std::string_view verb) noexcept {
  using enum JobState;
  if (verb == "pause") return job_transition_allowed(state, paused);
  if (verb == "cancel") return job_transition_allowed(state, cancelled);
  if (verb == "resume") return state == paused || state == waiting_resources;
  if (verb == "retry") return state == failed || state == resource_error || state == cannot_continue_safely;
  if (verb == "answer") return state == needs_decision;
  if (verb == "move") return state == queued || state == paused;
  if (verb == "remove") return job_finished(state);
  return verb == "result" && state == succeeded;
}
enum class HistoryPolicy { all, clean, preview };
struct JobProgress { std::optional<std::uint64_t> done, total; std::string unit, stage; };
struct JobSpec {
  std::string type, params_json = "{}";
  std::optional<std::string> parent_id, job_id;
  int priority = 0;
};
struct JobRecord {
  std::string job_id, type, params_json;
  std::optional<std::string> parent_id;
  JobState state = JobState::queued;
  int priority = 0;
  std::int64_t position = 0;
  int attempt = 0;
  JobProgress progress;
  std::optional<std::string> decision_json, result_json, error_json;
  std::string created_at;
  std::optional<std::string> started_at, finished_at;
};
// Errors embedded in a successful result (or a cancelled checkpoint) still
// require attention. Unreadable results are retained for inspection.
inline bool job_result_has_errors(const JobRecord& job) {
  if (!job.result_json) return false;
  const auto& text = *job.result_json;
  const auto tree = json::parse_strict(text);
  if (!tree) return true;
  for (const auto& n : tree->nodes) {
    if (n.edge == "outcome" && (n.decoded == "completed_with_errors" || n.decoded == "failed" ||
        n.decoded == "conflict" || n.decoded == "error" || n.decoded == "partial")) return true;
    if (n.edge == "status" && n.decoded == "failed") return true;
    if (n.edge == "completeness" && n.decoded == "partial") return true;
    if ((n.edge == "failed" || n.edge == "known_source_damage") && !n.children.empty()) return true;
    if (n.kind == json::Kind::number && (n.edge == "exit_code" || n.edge == "corrupt" || n.edge == "failed" ||
        n.edge == "unreadable" || n.edge == "unsupported" || n.edge == "known_source_damage") &&
        std::string_view(text).substr(n.begin, n.end - n.begin) != "0") return true;
  }
  return false;
}
// queued -> running consumes an attempt. A cooperative shutdown may release it
// only on running -> queued; crash recovery keeps the previous attempt count.
// A decision answer is the original question plus {"answer":{"option":"..."}}.
// A final result belongs to the last attempt and is cleared at queued -> running.
// The exact wrapper {"checkpoint": <object>} is a durable handler checkpoint:
// it survives recovery and the beginning of another attempt until replaced by
// a final result. A missing JobPatch.result_json leaves the stored value intact.
struct JobPatch {
  std::optional<std::string> decision_json, result_json, error_json;
  bool clear_decision = false, release_attempt = false;
};
struct JobFilter { std::vector<JobState> states; std::optional<std::string> parent_id; bool top_level_only = false; };
inline Result<bool> is_job_checkpoint(std::string_view text) {
  auto parsed = json::parse_strict(text);
  if (!parsed) return parsed.error();
  const auto& root = parsed->nodes.front();
  if (root.kind != json::Kind::object || root.children.size() != 1) return false;
  const auto& child = parsed->nodes[root.children.front()];
  return child.edge == "checkpoint" && child.kind == json::Kind::object;
}
inline Result<void> validate_job_checkpoint(std::string_view text) {
  auto valid = is_job_checkpoint(text);
  if (!valid && valid.error().code == Errc::resource_exhausted) return valid.error();
  if (!valid || !*valid)
    return Error::make(Errc::invalid_argument, "Invalid job checkpoint wrapper")
        .in("contracts.jobs").id("am.jobs.checkpoint_invalid");
  return {};
}
class IJobStore {
 public:
  virtual ~IJobStore() = default;
  virtual Result<JobRecord> enqueue(const JobSpec&) = 0;
  virtual Result<std::optional<JobRecord>> get(std::string_view) = 0;
  virtual Result<std::vector<JobRecord>> list(const JobFilter& = {}) = 0;
  virtual Result<JobRecord> transition(std::string_view, JobState, JobState, const JobPatch& = {}) = 0;
  virtual Result<void> report(std::string_view, const JobProgress&) = 0;
  // Synchronous, running-only durable replacement of result_json. Never
  // throttled and independent of progress reports; other states give conflict.
  virtual Result<void> checkpoint(std::string_view job_id, std::string_view json) = 0;
  virtual Result<void> move_before(std::string_view, std::optional<std::string_view>) = 0;
  virtual Result<void> remove(std::string_view) = 0;
  // all preserves the original count of rows. clean and preview count roots.
  virtual Result<std::size_t> remove_finished(std::string_view, HistoryPolicy = HistoryPolicy::all) = 0;
};
} // namespace am::contracts
