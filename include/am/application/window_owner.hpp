#pragma once
#include "am/application/job_service.hpp"

#include <future>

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
  Result<void> write(const std::function<Result<void>(catalog::Catalog&)>&);
  // The window has a single draft FIFO. Retain the service across saves
  // between its writes, but yield to an exclusive index operation.
  void drafts_pending(bool);
  Result<void> exclusive(const std::function<Result<void>()>&);
  void stop() noexcept;
  void wait();
  // After a veto in the draft dialog, keep the existing subscriptions.
  // Only called by the window after stop + wait with no submitters.
  void reopen();

  // A batch stages all fields on the same service and drives them in order.
  using Batch = std::function<Result<void>(JobService&, std::stop_token)>;
  Result<void> batch(Batch);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace am::application
