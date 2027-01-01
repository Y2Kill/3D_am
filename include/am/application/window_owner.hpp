#pragma once
#include "am/application/job_service.hpp"

#include <future>

namespace am::metadata { struct Batch; }
namespace am::application {

// The snapshot and subsequent mailbox are installed together. Consumers
// drain on their own thread; the wake callback only posts a notification.
class WindowUpdates {
 public:
  using Records = std::vector<contracts::JobRecord>;
  explicit WindowUpdates(std::function<void()> wake);
  ~WindowUpdates();
  Records snapshot;
  std::vector<jobs::JobEvent> drain();
 private:
  friend class WindowOwner;
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// One per open window library. All disk operations run on callers' background
// threads. Only the owner's executor thread calls JobService::run.
class WindowOwner {
 public:
  enum class Mode { own, all };
  struct Options {
    std::function<void()> targets_changed{};
    std::function<std::string()> history_before{};
    std::function<void(const Error&)> history_warning{};
    Mode mode = Mode::own;
    bool safe = false;
    library::OpenOptions storage{};
    JobServiceOptions jobs{};
    std::function<void()> waiting_for_index{};
    std::function<void()> after_run{};  // Test boundary before retiring a run.
  };
  struct Submission {
    std::string id;
    std::future<Result<void>> finished;
  };

  WindowOwner(std::filesystem::path root, std::string library, Options);
  ~WindowOwner();
  WindowOwner(const WindowOwner&) = delete;
  WindowOwner& operator=(const WindowOwner&) = delete;
  const std::string& library_id() const noexcept;
  Result<std::shared_ptr<WindowUpdates>> subscribe(std::function<void()> wake);
  Result<Submission> enqueue(const contracts::JobSpec&);
  // Explicit start for previously queued work. Never called by the window in own mode.
  Result<void> run_queue();
  // A read-only check precedes admission. True means this poll queued a job.
  Result<bool> poll_backup();
  Result<void> control(std::string_view command, std::string_view id);
  Result<void> answer(std::string_view id, std::string_view option);
  Result<std::size_t> clear_history(std::vector<std::string>& selection, bool preview);
  Result<void> remove(std::string_view id);
  Result<void> move(std::string_view id, std::optional<std::string_view> before);
  bool bulk_pending(const std::string& asset) const;
  void follow_bulk(metadata::Batch&) const;
  // Odd while this window holds, takes or releases the write lock. A reader
  // that saw a lock can tell whose it was only if the value stayed even and
  // unchanged from before the read until after it.
  std::uint64_t writer_epoch() const noexcept;
  Result<void> write(const std::function<Result<void>(catalog::Catalog&)>&);
  // The window has a single draft FIFO. Retain the service across saves
  // between its writes, but yield to an exclusive index operation.
  void drafts_pending(bool);
  Result<void> exclusive(const std::function<Result<void>()>&);
  void stop() noexcept;
  // Same predicate as wait(). A retained draft connection alone is idle.
  bool idle() const;
  void wait();
  // After a veto in the draft dialog, keep the existing subscriptions.
  // Only called by the window after stop + wait with no submitters.
  void reopen();

  // Reserve all IDs before enqueue. The caller stages the fields on its
  // background thread, then releases one field at a time to the executor.
  using Drive = std::function<Result<void>(const std::string&, std::stop_token)>;
  using Edit = std::function<Result<void>(JobService&, std::stop_token, const Drive&)>;
  Result<void> edit(const std::vector<std::string>& ids, Edit);

 private:
  using Batch = std::function<Result<void>(JobService&, std::stop_token)>;
  Result<void> batch(Batch);
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace am::application
