#pragma once
#include "am/application/job_service.hpp"

#include <future>

namespace am::application {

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

  // A batch stages all fields on the same service and drives them in order.
  using Batch = std::function<Result<void>(JobService&, std::stop_token)>;
  Result<void> batch(Batch);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace am::application
