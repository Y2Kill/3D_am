#include "am/application/window_owner.hpp"

#include <condition_variable>
#include <deque>
#include <mutex>

namespace am::application {
namespace {
Error stopped() { return Error::make(Errc::cancelled, "Window closing").id("am.cancelled"); }
Error read_only() { return Error::make(Errc::read_only, "Window is read-only").id("am.read_only"); }

template<class F> Result<void> guarded(F&& f) {
  try {
    return f();
  } catch (const Error& e) {
    return e;
  } catch (const std::exception& e) {
    return Error::make(Errc::internal, e.what()).id("am.jobs.executor_error");
  } catch (...) {
    return Error::make(Errc::internal, "Window job failed").id("am.jobs.executor_error");
  }
}

Result<void> protect_purge(JobService& service) {
  using contracts::JobState;
  contracts::JobFilter filter;
  filter.states = {JobState::queued, JobState::waiting_resources};
  auto jobs = service.store().list(filter);
  if (!jobs) return jobs.error();
  for (const auto& job : *jobs) {
    if (job.type != "metadata.bulk") continue;
    auto params = Json::parse(job.params_json, nullptr, false);
    if (!params.is_object() || params.value("action", "") != "purge") continue;
    if (job.state == JobState::waiting_resources) {
      auto resume = service.control("resume", job.job_id);
      if (!resume) return resume;
    }
    auto pause = service.control("pause", job.job_id);
    if (!pause) return pause;
  }
  return {};
}
}  // namespace

struct WindowOwner::Impl {
  const std::filesystem::path root;
  const std::string library;
  Options options;
  std::stop_source closing;
  std::mutex mutex;
  std::condition_variable_any changed;
  std::optional<JobService> service;
  size_t users = 0, barriers = 0;
  bool isolated = false, drafts = false;
  struct Work {
    Batch execute;
    std::promise<Result<void>> done;
  };
  std::deque<Work> pending;
  std::thread executor;

  Impl(std::filesystem::path path, std::string id, Options config)
      : root(std::move(path)), library(std::move(id)), options(std::move(config)) {
    options.jobs.poll_backup_schedule = false;
    auto check = std::move(options.storage.before_write);
    options.storage.before_write = [this, check](library::Library& before) -> Result<void> {
      if (before.config().library_id != library)
        return Error::make(Errc::conflict, "Library changed").id("am.library.config_invalid");
      return check ? check(before) : Result<void>{};
    };
  }
  bool writable() const { return !options.safe && options.storage.mode == library::Mode::read_write; }

  // The last user closes under the same lock as the next open. Never hold
  // this lock during an edit, run, or a wait for an executor result.
  Result<void> acquire(bool job) {
    if (!writable()) return read_only();
    std::unique_lock lock(mutex);
    if ((barriers || isolated) && options.waiting_for_index) options.waiting_for_index();
    changed.wait(lock, [&] { return (!barriers && !isolated) || (job && closing.stop_requested()); });
    if (job && closing.stop_requested()) return stopped();
    if (!service) {
      auto opened = JobService::open(root, options.jobs, options.storage);
      if (!opened) return opened.error();
      if (options.mode == Mode::all) {
        auto safe = protect_purge(*opened);
        if (!safe) return safe;
      }
      service.emplace(std::move(*opened));
    }
    ++users;
    return {};
  }
  void release() {
    const std::lock_guard lock(mutex);
    if (!--users) {
      if (!drafts || barriers) service.reset();
      changed.notify_all();
    }
  }
  struct Use {
    Impl& owner;
    ~Use() { owner.release(); }
  };

  // A queued command owns one use from admission through completion, including
  // the gap between an idle run and the next wait. Notifications need no history.
  Result<void> schedule(Batch task, std::future<Result<void>>& result) {
    const std::lock_guard lock(mutex);
    if (closing.stop_requested()) return stopped();
    if (!executor.joinable()) executor = std::thread([this] { loop(); });
    auto& work = pending.emplace_back();
    work.execute = std::move(task);
    result = work.done.get_future();
    ++users;
    changed.notify_all();
    return {};
  }
  void loop() {
    for (;;) {
      Work work;
      {
        std::unique_lock lock(mutex);
        changed.wait(lock, closing.get_token(), [&] { return !pending.empty(); });
        if (pending.empty()) return;
        work = std::move(pending.front());
        pending.pop_front();
      }
      auto result = guarded([&] {
        auto done = work.execute(*service, closing.get_token());
        if (options.after_run) options.after_run();
        return done;
      });
      release();
      work.done.set_value(std::move(result));
    }
  }
};

WindowOwner::WindowOwner(std::filesystem::path root, std::string library, Options options)
    : impl_(std::make_unique<Impl>(std::move(root), std::move(library), std::move(options))) {}
WindowOwner::~WindowOwner() {
  stop();
  wait();
}
const std::string& WindowOwner::library_id() const noexcept { return impl_->library; }

Result<WindowOwner::Submission> WindowOwner::enqueue(const contracts::JobSpec& spec) {
  Submission ticket;
  auto& p = *impl_;
  auto queued = guarded([&]() -> Result<void> {
    auto access = p.acquire(true);
    if (!access) return access;
    Impl::Use use{p};
    auto row = p.service->enqueue(spec);
    if (!row) return row.error();
    ticket.id = row->job_id;
    return p.schedule([root = p.options.mode == Mode::own ? ticket.id : std::string{}]
                      (JobService& service, std::stop_token stop) -> Result<void> {
      if (stop.stop_requested()) return {};
      auto ran = service.run(stop, jobs::RunMode::finish_session, root);
      if (!ran) return ran.error();
      return {};
    }, ticket.finished);
  });
  if (!queued) return queued.error();
  return ticket;
}

Result<void> WindowOwner::run_queue() {
  if (impl_->options.mode != Mode::all) return {};
  return batch([](JobService& service, std::stop_token stop) -> Result<void> {
    auto ran = service.run(stop, jobs::RunMode::finish_session);
    if (!ran) return ran.error();
    return {};
  });
}

Result<void> WindowOwner::batch(Batch task) {
  auto& p = *impl_;
  return guarded([&]() -> Result<void> {
    std::future<Result<void>> done;
    {
      auto access = p.acquire(true);
      if (!access) return access;
      Impl::Use use{p};
      auto queued = p.schedule(std::move(task), done);
      if (!queued) return queued;
    }
    return done.get();
  });
}

Result<void> WindowOwner::write(const std::function<Result<void>(catalog::Catalog&)>& edit) {
  return guarded([&]() -> Result<void> {
    auto access = impl_->acquire(false);
    if (!access) return access;
    Impl::Use use{*impl_};
    return edit(impl_->service->catalog());
  });
}

void WindowOwner::drafts_pending(bool pending) {
  const std::lock_guard lock(impl_->mutex);
  impl_->drafts = pending;
  if (!pending && !impl_->users) impl_->service.reset();
}

Result<void> WindowOwner::exclusive(const std::function<Result<void>()>& operation) {
  auto& p = *impl_;
  if (!p.writable()) return read_only();
  {
    std::unique_lock lock(p.mutex);
    ++p.barriers;
    p.changed.wait(lock, [&] { return !p.users && !p.isolated; });
    --p.barriers;
    p.service.reset();
    p.isolated = true;
  }
  auto result = guarded(operation);
  const std::lock_guard lock(p.mutex);
  p.isolated = false;
  p.changed.notify_all();
  return result;
}

void WindowOwner::stop() noexcept {
  impl_->closing.request_stop();
  impl_->changed.notify_all();
}
void WindowOwner::wait() {
  auto& p = *impl_;
  std::unique_lock lock(p.mutex);
  p.changed.wait(lock, [&] { return !p.users && !p.isolated && !p.barriers; });
  lock.unlock();
  if (p.closing.stop_requested() && p.executor.joinable()) p.executor.join();
}
}  // namespace am::application
