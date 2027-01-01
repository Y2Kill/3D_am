#include "am/application/window_owner.hpp"

#include "am/application/window_bulk.hpp"
#include "am/storage/library/backup.hpp"
#include "am/services/metadata/bulk.hpp"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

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
    if (!params.is_object() || !params.contains("action") || params["action"] != "purge") continue;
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

struct WindowUpdates::Impl {
  std::function<void()> wake;
  std::mutex mutex;
  std::vector<jobs::JobEvent> pending;
  std::map<std::string, size_t> progress;
  // A transition can already be durable while its observer is still in
  // JobService's log append. Suppress that prefix for this subscriber only.
  struct Position {
    contracts::JobState state;
    int attempt;
    contracts::JobProgress value;
    bool matches(const contracts::JobRecord& row) const {
      return state == row.state && attempt == row.attempt && value.done == row.progress.done &&
             value.total == row.progress.total && value.unit == row.progress.unit && value.stage == row.progress.stage;
    }
  };
  std::map<std::string, Position> initial;

  bool append(const jobs::JobEvent& event) {
    const std::lock_guard lock(mutex);
    const auto& id = event.job.job_id;
    if (auto it = initial.find(id); it != initial.end()) {
      if (it->second.matches(event.job)) return false;
      initial.erase(it);
    }
    if (event.kind == jobs::EventKind::progress) {
      auto [it, fresh] = progress.try_emplace(id, pending.size());
      if (!fresh) {
        pending[it->second] = event;
        return false;
      }
    } else {
      progress.erase(id);
    }
    pending.push_back(event);
    return pending.size() == 1;
  }
};

WindowUpdates::WindowUpdates(std::function<void()> wake) : impl_(std::make_unique<Impl>()) {
  impl_->wake = std::move(wake);
}
WindowUpdates::~WindowUpdates() = default;
std::vector<jobs::JobEvent> WindowUpdates::drain() {
  const std::lock_guard lock(impl_->mutex);
  impl_->progress.clear();
  return std::exchange(impl_->pending, {});
}

struct WindowOwner::Impl {
  const std::filesystem::path root;
  const std::string library;
  Options options;
  std::mutex targets_mutex;
  BulkTargets targets;
  // Protected by targets_mutex. Reserved IDs are invisible to the active
  // scheduler until the editor has frozen and announced every field.
  struct Field {
    std::stop_token stop;
    bool ready = false, dispatched = false, done = false;
    Result<void> result;
  };
  std::map<std::string, std::shared_ptr<Field>> fields;
  std::condition_variable_any field_changed;
  std::atomic_uint64_t epoch{0};
  bool cleaned = false;
  std::mutex subscriptions;
  std::vector<std::weak_ptr<WindowUpdates>> listeners;
  void publish(const jobs::JobEvent& event) {
    std::vector<std::shared_ptr<WindowUpdates>> notify;
    {
      const std::lock_guard lock(subscriptions);
      std::erase_if(listeners, [&](auto& weak) {
        auto listener = weak.lock();
        if (!listener) return true;
        if (listener->impl_->append(event)) notify.push_back(std::move(listener));
        return false;
      });
    }
    for (const auto& listener : notify)
      if (listener->impl_->wake) listener->impl_->wake();
  }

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
    options.jobs.notify_enqueue = true;
    options.jobs.admit = [this](const contracts::JobRecord& job) -> std::optional<std::stop_token> {
      if (job.type != "metadata.bulk") return std::stop_token{};
      const std::lock_guard lock(targets_mutex);
      const auto it = fields.find(job.job_id);
      if (it == fields.end()) return std::stop_token{};
      auto& field = *it->second;
      if (!field.ready || field.done || field.stop.stop_requested()) return {};
      field.dispatched = true;
      return field.stop;
    };
    auto step = std::move(options.jobs.bulk_step);
    options.jobs.bulk_step = [this, step](const metadata::BulkStep& event) {
      if (event.completed) {
        const std::lock_guard lock(targets_mutex);
        targets.completed(event);
      }
      if (step) step(event);
    };
    auto observe = std::move(options.jobs.on_event);
    options.jobs.on_event = [this, observe](const jobs::JobEvent& event) {
      if (event.job.type == "library.backup" && job_finished(event.job.state) && service) {
        auto saved = library::finish_backup_schedule(
            service->catalog().library().database(library::DatabaseKind::state), backup_time());
        if (!saved && options.history_warning) options.history_warning(saved.error());
      }
      const bool bulk = event.job.type == "metadata.bulk";
      const bool queued = event.kind == jobs::EventKind::state_changed && event.job.state == contracts::JobState::queued;
      if (bulk && (queued || event.kind == jobs::EventKind::started)) {
        const std::lock_guard lock(targets_mutex);
        // started is sent synchronously before the handler can write.
        if (fields.contains(event.job.job_id) || !queued) targets.track(event.job);
      }
      // Publish the checkpoint before waking an editor that may immediately
      // cancel the queued remainder from another thread.
      publish(event);
      if (bulk && event.kind == jobs::EventKind::finished) {
        {
          const std::lock_guard lock(targets_mutex);
          auto it = fields.find(event.job.job_id);
          const bool retry = event.job.state == contracts::JobState::waiting_resources;
          if (it == fields.end() || !retry) targets.release(event.job.job_id);
          if (it != fields.end()) {
            it->second->dispatched = false;
            it->second->done = !retry;
            field_changed.notify_all();
          }
        }
        if (options.targets_changed) options.targets_changed();
      }
      if (observe) observe(event);
    };
    auto check = std::move(options.storage.before_write);
    options.storage.before_write = [this, check](library::Library& before) -> Result<void> {
      if (before.config().library_id != library)
        return Error::make(Errc::conflict, "Library changed").id("am.library.config_invalid");
      return check ? check(before) : Result<void>{};
    };
  }
  std::int64_t backup_time() const {
    const auto& clock = options.jobs.backup.hooks.clock;
    const auto now = clock ? clock() : std::chrono::system_clock::now();
    return std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
  }
  bool writable() const { return !options.safe && options.storage.mode == library::Mode::read_write; }

  // The last user closes under the same lock as the next open. Never hold
  // this lock during an edit, run, or a wait for an executor result.
  Result<void> acquire(bool job, bool auto_clean = true) {
    if (!writable()) return read_only();
    std::unique_lock lock(mutex);
    if ((barriers || isolated) && options.waiting_for_index) options.waiting_for_index();
    const auto permitted = [&] { return !barriers && !isolated; };
    if (job) changed.wait(lock, closing.get_token(), permitted);
    else changed.wait(lock, permitted);
    if (job && closing.stop_requested()) return stopped();
    if (!service) {
      // Declared before the service, so a failed open drops the lock first.
      struct Claim {
        std::atomic_uint64_t* epoch;
        ~Claim() { if (epoch) ++*epoch; }
      } claim{&epoch};
      ++epoch;
      auto opened = JobService::open(root, options.jobs, options.storage);
      if (!opened) return opened.error();
      if (options.mode == Mode::all) {
        auto safe = protect_purge(*opened);
        if (!safe) return safe;
      }
      if (job && closing.stop_requested()) return stopped();
      service.emplace(std::move(*opened));
      claim.epoch = nullptr;
    }
    // Never race a manual removal by cleaning the same row before its command.
    if (auto_clean && !cleaned && options.history_before) {
      cleaned = true;
      auto cutoff = options.history_before();
      if (!cutoff.empty()) {
        auto removed = service->store().remove_finished(cutoff, contracts::HistoryPolicy::clean);
        if (!removed && options.history_warning) options.history_warning(removed.error());
      }
    }
    ++users;
    return {};
  }
  void reset() {
    if (!service) return;
    service.reset();
    ++epoch;
  }
  void release() {
    const std::lock_guard lock(mutex);
    if (!--users) {
      if (!drafts || barriers) reset();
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
  Result<void> run(JobService& source, std::stop_token stop, const std::string& root_id = {}) {
    if (stop.stop_requested()) return {};
    contracts::JobFilter filter;
    filter.states = {contracts::JobState::queued, contracts::JobState::waiting_resources};
    auto queue = source.store().list(filter);
    if (!queue) return queue.error();
    {
      const std::lock_guard lock(targets_mutex);
      for (const auto& row : *queue)
        if (root_id.empty() || row.job_id == root_id) targets.track(row);
    }
    auto ran = source.run(stop, jobs::RunMode::finish_session, root_id);
    {
      const std::lock_guard lock(targets_mutex);
      for (const auto& row : *queue)
        if (!fields.contains(row.job_id)) targets.release(row.job_id);
    }
    if (options.targets_changed) options.targets_changed();
    if (!ran) return ran.error();
    return {};
  }

  Result<void> drive(const std::string& id, std::stop_token stop) {
    std::unique_lock lock(targets_mutex);
    auto field = fields.at(id);
    if (field->done || stop.stop_requested()) return {};
    field->stop = stop;
    field->ready = true;
    // Wake an active pass and cover its race with returning from idle. The
    // fallback owns its ticket, never a reference to the caller's stack.
    std::future<Result<void>> ignored;
    auto queued = schedule([this, field, id](JobService& source, std::stop_token closing) -> Result<void> {
      {
        const std::lock_guard check(targets_mutex);
        if (field->done || field->stop.stop_requested()) return {};
      }
      auto result = guarded([&] {
        return options.mode == Mode::own ? run(source, field->stop, id) : run(source, closing);
      });
      const std::lock_guard finish(targets_mutex);
      if (!field->done) {
        field->result = result;
        field->done = true;
        field_changed.notify_all();
      }
      return result;
    }, ignored);
    if (!queued) {
      field->ready = false;
      return stop.stop_requested() ? Result<void>{} : queued;
    }
    // An existing queued field may have had no enqueue notification here.
    lock.unlock();
    service->wake();
    lock.lock();
    field_changed.wait(lock, stop, [&] { return field->done; });
    // Once admitted, cancellation must wait for the checkpoint and final
    // transition before the caller reads results or cancels the remainder.
    field_changed.wait(lock, [&] { return !field->dispatched || field->done; });
    field->done = true;
    return field->result;
  }

  // Controls must never wait behind the worker they are stopping. Reserve
  // another pass after a wake to cover the race with run_until_idle returning.
  template<class F> Result<void> command(std::string_view id, bool wake, F action, bool auto_clean = true) {
    return guarded([&]() -> Result<void> {
      auto access = acquire(true, auto_clean);
      if (!access) return access;
      Use use{*this};
      std::string root_id;
      if (wake && options.mode == Mode::own) {
        auto row = service->store().get(id);
        if (!row) return row.error();
        if (*row) root_id = (*row)->parent_id.value_or((*row)->job_id);
      }
      auto result = action(*service);
      if (!result || !wake) return result;
      std::future<Result<void>> done;
      return schedule([this, root_id](JobService& s, std::stop_token stop) { return run(s, stop, root_id); }, done);
    });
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

Result<std::shared_ptr<WindowUpdates>> WindowOwner::subscribe(std::function<void()> wake) {
  auto& p = *impl_;
  std::shared_ptr<WindowUpdates> updates;
  auto ready = guarded([&]() -> Result<void> {
    library::OpenOptions read;
    read.mode = library::Mode::read_only;
    auto reader = catalog::Catalog::open(p.root, read);
    if (!reader) return reader.error();
    if (reader->library().config().library_id != p.library)
      return Error::make(Errc::conflict, "Library changed").id("am.library.config_invalid");
    const std::lock_guard lock(p.subscriptions);
    auto records = reader->job_store().list();
    if (!records) return records.error();
    updates = std::make_shared<WindowUpdates>(std::move(wake));
    for (const auto& row : *records)
      updates->impl_->initial.emplace(row.job_id, WindowUpdates::Impl::Position{row.state, row.attempt, row.progress});
    updates->snapshot = std::move(*records);
    p.listeners.push_back(updates);
    return {};
  });
  if (!ready) return ready.error();
  return updates;
}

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
    return p.schedule([&p, root = p.options.mode == Mode::own ? ticket.id : std::string{}]
                      (JobService& service, std::stop_token stop) -> Result<void> {
      return p.run(service, stop, root);
    }, ticket.finished);
  });
  if (!queued) return queued.error();
  return ticket;
}

Result<bool> WindowOwner::poll_backup() {
  auto& p = *impl_;
  if (!p.writable() || p.options.mode != Mode::all) return false;
  bool submitted = false;
  auto checked = guarded([&]() -> Result<void> {
    {
      auto reading = p.options.storage;
      reading.mode = library::Mode::read_only;
      auto library = library::Library::open(p.root, reading);
      if (!library) return library.error();
      if (library->config().library_id != p.library)
        return Error::make(Errc::conflict, "Library changed").id("am.library.config_invalid");
      auto* state = library->database(library::DatabaseKind::state);
      if (!state) return {};
      auto due = library::backup_due(state, p.backup_time());
      if (!due) return due.error();
      if (!*due) return {};
    }
    auto access = p.acquire(true);
    if (!access) return access;
    Impl::Use use{p};
    auto* state = p.service->catalog().library().database(library::DatabaseKind::state);
    auto queued = library::queue_backup_schedule(state, p.backup_time());
    if (!queued) return queued.error();
    if (!*queued) return {};
    auto row = p.service->store().get(**queued);
    if (!row) return row.error();
    if (*row) p.publish({jobs::EventKind::state_changed, **row, {}});
    submitted = true;
    p.service->wake();
    std::future<Result<void>> finished;
    return p.schedule([&p](JobService& s, std::stop_token stop) { return p.run(s, stop); }, finished);
  });
  if (!checked) return checked.error();
  return submitted;
}

Result<void> WindowOwner::run_queue() {
  if (impl_->options.mode != Mode::all) return {};
  return batch([this](JobService& service, std::stop_token stop) { return impl_->run(service, stop); });
}

Result<void> WindowOwner::control(std::string_view command, std::string_view id) {
  return impl_->command(id, command == "resume" || command == "retry", [&](JobService& service) -> Result<void> {
    if (command != "retry") return service.control(command, id);
    auto row = service.store().get(id);
    if (!row) return row.error();
    if (!*row || !(*row)->parent_id) return service.control(command, id);
    const auto& root = *(*row)->parent_id;
    auto parent = service.store().get(root);
    if (!parent) return parent.error();
    if (!*parent || contracts::job_terminal((*parent)->state))
      return Error::make(Errc::conflict, "Parent finished").id("am.jobs.transition_invalid");
    auto retried = service.control(command, id);
    if (!retried || (*parent)->state != contracts::JobState::failed) return retried;
    // Only a live parent can schedule this child. A recursive retry here
    // would also restart every other failed sibling.
    auto queued = service.store().transition(root, contracts::JobState::failed, contracts::JobState::queued);
    if (!queued) return queued.error();
    impl_->publish({jobs::EventKind::state_changed, *queued, {}});
    return {};
  });
}
Result<void> WindowOwner::answer(std::string_view id, std::string_view option) {
  return impl_->command(id, true, [&](JobService& service) { return service.answer(id, option); });
}
Result<std::size_t> WindowOwner::clear_history(std::vector<std::string>& selection, bool preview) {
  using contracts::HistoryPolicy;
  std::size_t count = 0;
  auto collect = [&](db::StateJobStore& store) -> Result<void> {
    auto removed = store.clean_history(preview ? HistoryPolicy::preview : HistoryPolicy::clean, &selection);
    if (!removed) return removed.error();
    count = *removed;
    return {};
  };
  auto done = guarded([&]() -> Result<void> {
    if (!impl_->writable()) return read_only();
    if (!preview) return impl_->command({}, false, [&](JobService& service) {
      return collect(service.catalog().job_store());
    }, false);
    library::OpenOptions read;
    read.mode = library::Mode::read_only;
    auto reader = catalog::Catalog::open(impl_->root, read);
    if (!reader) return reader.error();
    if (reader->library().config().library_id != impl_->library)
      return Error::make(Errc::conflict, "Library changed").id("am.library.config_invalid");
    return collect(reader->job_store());
  });
  if (!done) return done.error();
  return count;
}
Result<void> WindowOwner::remove(std::string_view id) {
  return impl_->command(id, false, [&](JobService& service) { return service.store().remove(id); }, false);
}
Result<void> WindowOwner::move(std::string_view id, std::optional<std::string_view> before) {
  return impl_->command(id, false, [&](JobService& service) -> Result<void> {
    auto moving = service.store().get(id);
    if (!moving) return moving.error();
    if (*moving && (*moving)->parent_id)
      return Error::make(Errc::conflict, "Only top-level jobs can move").id("am.jobs.parent_invalid");
    return service.move(id, before);
  });
}
bool WindowOwner::bulk_pending(const std::string& asset) const {
  const std::lock_guard lock(impl_->targets_mutex);
  return impl_->targets.waiting(asset);
}
void WindowOwner::follow_bulk(metadata::Batch& batch) const {
  const std::lock_guard lock(impl_->targets_mutex);
  impl_->targets.follow(batch);
}
std::uint64_t WindowOwner::writer_epoch() const noexcept { return impl_->epoch.load(); }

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

Result<void> WindowOwner::edit(const std::vector<std::string>& ids, Edit task) {
  auto& p = *impl_;
  return guarded([&]() -> Result<void> {
    auto access = p.acquire(true);
    if (!access) return access;
    Impl::Use use{p};
    {
      const std::lock_guard lock(p.targets_mutex);
      for (const auto& id : ids)
        if (p.fields.contains(id)) return Error::make(Errc::conflict, "Edit already active").id("am.conflict");
      for (const auto& id : ids) p.fields.emplace(id, std::make_shared<Impl::Field>());
    }
    auto result = guarded([&] {
      return task(*p.service, p.closing.get_token(),
                  [&p](const std::string& id, std::stop_token stop) { return p.drive(id, stop); });
    });
    {
      const std::lock_guard lock(p.targets_mutex);
      for (const auto& id : ids) {
        p.fields.erase(id);
        p.targets.release(id);
      }
    }
    if (p.options.targets_changed) p.options.targets_changed();
    return result;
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
  if (!pending && !impl_->users) impl_->reset();
}

Result<void> WindowOwner::exclusive(const std::function<Result<void>()>& operation) {
  auto& p = *impl_;
  if (!p.writable()) return read_only();
  {
    std::unique_lock lock(p.mutex);
    ++p.barriers;
    p.changed.wait(lock, [&] { return !p.users && !p.isolated; });
    --p.barriers;
    p.reset();
    p.isolated = true;
    ++p.epoch;  // The operation takes the write lock itself.
  }
  auto result = guarded(operation);
  const std::lock_guard lock(p.mutex);
  ++p.epoch;
  p.isolated = false;
  p.changed.notify_all();
  return result;
}

void WindowOwner::stop() noexcept {
  impl_->closing.request_stop();
  impl_->changed.notify_all();
}
bool WindowOwner::idle() const {
  const auto& p = *impl_;
  std::unique_lock lock(impl_->mutex, std::try_to_lock);
  return lock.owns_lock() && !p.users && !p.isolated && !p.barriers;
}
void WindowOwner::wait() {
  auto& p = *impl_;
  std::unique_lock lock(p.mutex);
  p.changed.wait(lock, [&] { return !p.users && !p.isolated && !p.barriers; });
  if (p.closing.stop_requested()) {
    p.drafts = false;
    p.reset();
  }
  lock.unlock();
  if (p.closing.stop_requested() && p.executor.joinable()) p.executor.join();
}
void WindowOwner::reopen() {
  const std::lock_guard lock(impl_->mutex);
  impl_->closing = std::stop_source{};
}
}  // namespace am::application
