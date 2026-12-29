#include "../support/scratch.hpp"
#include <gtest/gtest.h>

#include <atomic>
#include <barrier>
#include <condition_variable>
#include <future>
#include <random>
#include <thread>

#include "am/jobs/executor.hpp"
#include "job_test_store.hpp"
#ifdef AM_JOBS_STORAGE_TESTS
#include "am/storage/db/job_store.hpp"
#include "am/storage/db/sqlite.hpp"
#include "am/storage/library/library.hpp"
#endif

namespace {
namespace j = am::jobs;
namespace c = am::contracts;
using S = c::JobState;
template <class T>
T value(am::Result<T> r) {
  if (!r) throw std::runtime_error(am::to_log_string(r.error()));
  return std::move(*r);
}
void value(am::Result<void> r) {
  if (!r) throw std::runtime_error(am::to_log_string(r.error()));
}
struct Gate {
  std::mutex mutex;
  std::condition_variable changed;
  unsigned count = 0;
  void signal() {
    const std::lock_guard lock(mutex);
    ++count;
    changed.notify_all();
  }
  bool wait(unsigned n = 1) {
    std::unique_lock lock(mutex);
    return changed.wait_for(lock, std::chrono::seconds(15), [&] { return count >= n; });
  }
};
j::ResourceLimits limits(unsigned jobs = 1) { return {jobs, 1, 1, 1, 1, 1, 1, 1}; }
std::array<j::ResourceRequest, 1> cpu{{{j::ResourceKind::cpu, ""}}};
struct FunctionHandler final : j::JobHandler {
  std::function<j::JobOutcome(j::JobContext&)> function;
  explicit FunctionHandler(std::function<j::JobOutcome(j::JobContext&)> f) : function(std::move(f)) {}
  j::JobOutcome run(j::JobContext& context) override { return function(context); }
};
void add(j::HandlerRegistry& registry, const std::string& type, std::function<j::JobOutcome(j::JobContext&)> function) {
  value(registry.add(
      type, [function = std::move(function)](const auto&) { return std::make_unique<FunctionHandler>(function); }));
}
struct Observer final : j::JobObserver {
  std::function<void(const j::JobEvent&)> callback;
  std::mutex mutex;
  std::vector<j::JobEvent> events;
  bool threw = false;
  void on_event(const j::JobEvent& event) noexcept override {
    try {
      {
        const std::lock_guard lock(mutex);
        events.push_back(event);
      }
      if (callback) callback(event);
    } catch (...) {
      threw = true;
    }
  }
};
class JobsExecutor : public testing::TestWithParam<bool> {
 protected:
#ifdef AM_JOBS_STORAGE_TESTS
  std::optional<am::library::Library> library;
#endif
  std::unique_ptr<c::IJobStore> backing;
  std::unique_ptr<job_tests::CountingStore> store;
  void SetUp() override {
#ifdef AM_JOBS_STORAGE_TESTS
    if (GetParam()) {
      const auto root = std::filesystem::path(test_scratch::directory(AM_LIBRARY_TEST_ROOT)) / am::Uuid::v4().to_string();
      value(am::library::Library::init(root));
      am::library::OpenOptions options;
      options.capabilities.emplace();
      options.capabilities->mode = am::repository::StorageMode::full;
      library.emplace(value(am::library::Library::open(root, options)));
      backing = std::make_unique<am::db::StateJobStore>(library->database(am::library::DatabaseKind::state));
    } else
#endif
      backing = std::make_unique<job_tests::MemoryStore>();
    store = std::make_unique<job_tests::CountingStore>(*backing);
  }
  c::JobRecord enqueue(std::string type = "test.ok", int priority = 0, std::string params = "{}",
                       std::optional<std::string> parent = {}) {
    c::JobSpec spec;
    spec.type = std::move(type);
    spec.priority = priority;
    spec.params_json = std::move(params);
    spec.parent_id = std::move(parent);
    return value(store->enqueue(spec));
  }
  c::JobRecord get(const std::string& id) { return *value(store->get(id)); }
  j::ExecutorOptions options(unsigned jobs = 1) {
    j::ExecutorOptions out;
    out.limits = limits(jobs);
    out.retry_interval = std::chrono::milliseconds(0);
    return out;
  }
};
}  // namespace
#ifdef AM_JOBS_STORAGE_TESTS
namespace {
// A6-004. The scheduler starts the third job only after both earlier threads have exited.
// At the next collection both are joinable, and the first result write fails.
void check_batch_completion() {
  const auto root = std::filesystem::path(test_scratch::directory(AM_LIBRARY_TEST_ROOT)) / am::Uuid::v4().to_string();
  value(am::library::Library::init(root));
  am::library::OpenOptions opening;
  opening.capabilities.emplace();
  opening.capabilities->mode = am::repository::StorageMode::full;
  auto library = value(am::library::Library::open(root, opening));
  auto raw = library.database(am::library::DatabaseKind::state);
  am::db::StateJobStore store(raw);
  c::JobSpec spec;
  spec.type = "test.batch";
  const auto first = value(store.enqueue(spec)).job_id;
  const auto second = value(store.enqueue(spec)).job_id;
  const auto last = value(store.enqueue(spec)).job_id;
  const auto& failing = std::min(first, second);
  auto connection = am::db::Connection::borrow(raw);
  value(connection.exec("CREATE TRIGGER reject_result BEFORE UPDATE OF state ON jobs WHEN NEW.state='succeeded' "
                        "AND NEW.job_id='" + failing + "' BEGIN SELECT RAISE(ABORT,'batch result rejected'); END"));

  std::promise<void> first_exit, second_exit;
  auto first_done = first_exit.get_future();
  auto second_done = second_exit.get_future();
  j::HandlerRegistry registry;
  add(registry, spec.type, [&](auto& context) {
    const auto& id = context.record().job_id;
    if (id == first) first_exit.set_value_at_thread_exit();
    if (id == second) second_exit.set_value_at_thread_exit();
    return j::JobOutcome::success();
  });
  Observer observer;
  observer.callback = [&](const auto& event) {
    if (event.kind == j::EventKind::started && event.job.job_id == last) {
      EXPECT_EQ(first_done.wait_for(std::chrono::seconds(10)), std::future_status::ready);
      EXPECT_EQ(second_done.wait_for(std::chrono::seconds(10)), std::future_status::ready);
    }
  };
  j::ExecutorOptions config;
  config.limits = limits(3);
  j::ResourceManager resources(config.limits);
  j::Executor executor(store, resources, registry, config, &observer);
  const auto result = executor.run_until_idle();
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.db.step");
  EXPECT_EQ(value(store.get(failing))->state, S::running);
  EXPECT_EQ(value(store.get(std::max(first, second)))->state, S::succeeded);
  EXPECT_EQ(value(store.get(last))->state, S::succeeded);
  EXPECT_EQ(value(store.recover_running()).requeued, std::vector<std::string>{failing});
  EXPECT_EQ(value(store.get(failing))->state, S::queued);
}
} // namespace
TEST(JobsBatchDeathTest, FailedResultPreservesNeighbourAndReturnsFirstStoreError) {
  RecordProperty("req", "NFR-14.4.3");
  ASSERT_EXIT({
    std::set_terminate([] { std::_Exit(42); });
    check_batch_completion();
    test_scratch::finish(!::testing::Test::HasFailure());
    std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
  }, ::testing::ExitedWithCode(0), "");
}
#endif
TEST(JobsResources, ProfilesAreHypothesesAndHardwareZeroIsSupported) {
  RecordProperty("req", "K-115");
  const auto economy = j::profile_limits(j::Profile::economy, 8), balanced = j::profile_limits(j::Profile::balanced, 8),
             performance = j::profile_limits(j::Profile::performance, 8);
  EXPECT_EQ(economy.jobs, 1u);
  EXPECT_EQ(economy.cpu, 1u);
  EXPECT_EQ(economy.external_process, 1u);
  EXPECT_EQ(economy.io_ssd, 1u);
  EXPECT_EQ(balanced.jobs, 2u);
  EXPECT_EQ(balanced.cpu, 4u);
  EXPECT_EQ(balanced.external_process, 1u);
  EXPECT_EQ(balanced.io_ssd, 2u);
  EXPECT_EQ(performance.jobs, 4u);
  EXPECT_EQ(performance.cpu, 7u);
  EXPECT_EQ(performance.external_process, 2u);
  EXPECT_EQ(performance.io_ssd, 4u);
  for (const auto profile : {j::Profile::economy, j::Profile::balanced, j::Profile::performance, j::Profile::custom}) {
    const auto l = j::profile_limits(profile, 0);
    EXPECT_GE(l.jobs, 1u);
    EXPECT_GE(l.cpu, 1u);
    EXPECT_EQ(l.io_hdd, 1u);
    EXPECT_EQ(l.io_removable, 1u);
  }
  EXPECT_EQ(j::profile_limits(j::Profile::custom, 8).cpu, balanced.cpu);
  EXPECT_EQ(performance.io_network, 2u);
  EXPECT_EQ(performance.io_unknown, 2u);
}
TEST(JobsResources, ImportCpuShareIsAtomicAndIncludesCaller) {
  RecordProperty("req", "K-115|NFR-14.9.13");
  auto config = limits();
  config.cpu = 5;
  config.jobs = 2;
  const unsigned limit = std::min(config.cpu, std::max(1u, std::thread::hardware_concurrency()));
  j::ResourceManager manager(config);
  const std::array<j::ResourceRequest, 1> share{{{j::ResourceKind::cpu, "", true}}};
  {
    auto first = manager.acquire(share, false, 0);
    ASSERT_TRUE(first);
    EXPECT_EQ(first->cpu_slots(), (limit + 1) / 2);
    if (limit > 1) {
      auto second = std::async(std::launch::async, [&] { return manager.acquire(share, false, 0); }).get();
      ASSERT_TRUE(second);
      EXPECT_EQ(first->cpu_slots() + second->cpu_slots(), limit);
      EXPECT_EQ(manager.snapshot().usage.front().occupied, limit);
    }
  }
  EXPECT_EQ(manager.snapshot().usage.front().occupied, 0u);
  auto ordinary = manager.acquire(cpu, false, 0);
  ASSERT_TRUE(ordinary);
  EXPECT_EQ(ordinary->cpu_slots(), 1u);
}
TEST(JobsResources, EveryZeroLimitIsRejected) {
  RecordProperty("req", "K-115");
  for (unsigned i = 0; i < 8; ++i) {
    auto l = limits();
    std::array<unsigned*, 8> fields{&l.jobs,   &l.cpu,        &l.external_process, &l.io_hdd,
                                    &l.io_ssd, &l.io_network, &l.io_removable,     &l.io_unknown};
    *fields[i] = 0;
    j::ResourceManager resources(l);
    auto lease = resources.acquire(cpu, false, 0);
    ASSERT_FALSE(lease);
    EXPECT_EQ(lease.error().message_id, "am.jobs.limits_invalid");
  }
}
TEST(JobsResources, WaitingOrderIsInteractiveThenPriorityThenFifo) {
  RecordProperty("req", "K-115");
  Gate registered;
  std::mutex mutex;
  std::vector<int> order;
  j::ResourceManager resources(limits(), [&] { registered.signal(); });
  std::optional<j::Lease> held(value(resources.acquire(cpu, false, 0)));
  std::vector<std::jthread> workers;
  auto start = [&](int id, bool interactive, int priority) {
    workers.emplace_back([&, id, interactive, priority](std::stop_token stop) {
      auto lease = resources.acquire(cpu, interactive, priority, stop);
      if (lease) {
        const std::lock_guard lock(mutex);
        order.push_back(id);
      }
    });
  };
  start(1, false, 1);
  ASSERT_TRUE(registered.wait(2));
  start(2, false, 9);
  ASSERT_TRUE(registered.wait(3));
  start(3, true, -1);
  ASSERT_TRUE(registered.wait(4));
  start(4, false, 9);
  ASSERT_TRUE(registered.wait(5));
  const auto snapshot = resources.snapshot();
  ASSERT_EQ(snapshot.waiting.size(), 4u);
  EXPECT_TRUE(snapshot.waiting.front().interactive);
  held.reset();
  for (auto& worker : workers) worker.join();
  EXPECT_EQ(order, (std::vector<int>{3, 2, 4, 1}));
}
TEST(JobsResources, DevicesAndReadWritePoolsAreIndependent) {
  RecordProperty("req", "K-115");
  Gate registered;
  j::ResourceManager resources(limits(), [&] { registered.signal(); });
  resources.set_media("A", j::MediaKind::hdd);
  resources.set_media("B", j::MediaKind::ssd);
  const std::array<j::ResourceRequest, 1> readA{{{j::ResourceKind::read, "A"}}};
  std::optional<j::Lease> first(value(resources.acquire(readA, false, 0)));
  Gate entered, release, acquired;
  std::jthread worker([&](std::stop_token stop) {
    const std::array<j::ResourceRequest, 2> request{{{j::ResourceKind::read, "B"}, {j::ResourceKind::write, "A"}}};
    auto second = resources.acquire(request, false, 0, stop);
    if (second) {
      entered.signal();
      (void)release.wait();
    }
  });
  ASSERT_TRUE(entered.wait());
  const auto snapshot = resources.snapshot();
  unsigned occupied = 0;
  for (const auto& usage : snapshot.usage) occupied += usage.occupied;
  EXPECT_EQ(occupied, 3u);
  std::jthread waiter([&](std::stop_token stop) {
    auto lease = resources.acquire(readA, false, 0, stop);
    if (lease) acquired.signal();
  });
  ASSERT_TRUE(registered.wait(3));
  EXPECT_EQ(resources.snapshot().waiting.size(), 1u);
  first.reset();
  EXPECT_TRUE(acquired.wait());
  waiter.join();
  release.signal();
  worker.join();
}
TEST(JobsResources, AtomicSetsCannotDeadlockEvenInOppositeOrder) {
  RecordProperty("req", "K-115");
  j::ResourceManager resources(limits());
  std::atomic<unsigned> completed = 0;
  Gate finished;
  std::barrier start(7);
  std::vector<std::jthread> workers;
  for (unsigned i = 0; i < 6; ++i)
    workers.emplace_back([&, i](std::stop_token stop) {
      std::mt19937 random(42 + i);
      start.arrive_and_wait();
      for (unsigned n = 0; n < 32; ++n) {
        std::array<j::ResourceRequest, 2> request{{{j::ResourceKind::read, "A"}, {j::ResourceKind::write, "B"}}};
        if (random() & 1) std::swap(request[0], request[1]);
        auto lease = resources.acquire(request, false, 0, stop);
        if (!lease) return;
        ++completed;
        finished.signal();
      }
    });
  start.arrive_and_wait();
  const bool complete = finished.wait(192);
  if (!complete)
    for (auto& worker : workers) worker.request_stop();
  for (auto& worker : workers) worker.join();
  EXPECT_TRUE(complete);
  EXPECT_EQ(completed, 192u);
  for (const auto& usage : resources.snapshot().usage) EXPECT_EQ(usage.occupied, 0u);
}
// A6-007. A waiter reserves its place on shared keys, not on unrelated devices.
TEST(JobsResources, IndependentWaiterPassesWhileOlderSharedKeysKeepTheirPlace) {
  RecordProperty("req", "K-115");
  Gate registered;
  j::ResourceManager resources(limits(), [&] { registered.signal(); });
  const std::array<j::ResourceRequest, 1> a{{{j::ResourceKind::read, "A"}}}, b{{{j::ResourceKind::read, "B"}}};
  const std::array<j::ResourceRequest, 2> shared{{a.front(), cpu.front()}};
  std::optional<j::Lease> held(value(resources.acquire(a, false, 0)));
  std::atomic<unsigned> order{0};
  std::jthread older([&] {
    auto lease = value(resources.acquire(shared, false, 0));
    EXPECT_EQ(order.fetch_add(1), 0u);
  });
  EXPECT_TRUE(registered.wait(2));
  std::vector<std::jthread> younger;
  for (unsigned i = 0; i < 5; ++i) {
    younger.emplace_back([&] {
      auto lease = value(resources.acquire(cpu, false, 0));
      ++order;
    });
    EXPECT_TRUE(registered.wait(3+i));
  }
  std::promise<void> granted;
  auto ready = granted.get_future();
  std::jthread independent([&] {
    auto lease = value(resources.acquire(b, false, 0));
    granted.set_value();
  });
  EXPECT_TRUE(registered.wait(8));
  EXPECT_EQ(ready.wait_for(std::chrono::seconds(2)), std::future_status::ready);
  EXPECT_EQ(order.load(), 0u);
  held.reset();
}
TEST(JobsResources, CancelledWaitHasNoPartialLeaseAndNestedKindIsRejected) {
  RecordProperty("req", "K-115");
  Gate registered;
  j::ResourceManager resources(limits(), [&] { registered.signal(); });
  std::optional<j::Lease> held(value(resources.acquire(cpu, false, 0)));
  auto nested = resources.acquire(cpu, false, 0);
  ASSERT_FALSE(nested);
  EXPECT_EQ(nested.error().message_id, "am.jobs.lease_nested");
  std::optional<am::Result<j::Lease>> result;
  std::jthread worker([&](std::stop_token stop) {
    std::array<j::ResourceRequest, 2> requests{{{j::ResourceKind::cpu, ""}, {j::ResourceKind::read, "A"}}};
    result.emplace(resources.acquire(requests, false, 0, stop));
  });
  ASSERT_TRUE(registered.wait(2));
  worker.request_stop();
  worker.join();
  ASSERT_TRUE(result);
  ASSERT_FALSE(*result);
  EXPECT_EQ(result->error().code, am::Errc::cancelled);
  for (const auto& usage : resources.snapshot().usage) {
    if (usage.kind == j::ResourceKind::read) {
      EXPECT_EQ(usage.occupied, 0u);
    }
  }
  held.reset();
  auto again = resources.acquire(cpu, false, 0);
  ASSERT_TRUE(again);
}
TEST_P(JobsExecutor, SuccessPriorityPositionAndDuplicateRegistration) {
  RecordProperty("req", "K-121|NFR-14.4.3");
  j::HandlerRegistry handlers;
  add(handlers, "test.ok", [](auto&) { return j::JobOutcome::success("{\"answer\":42}"); });
  auto duplicate = handlers.add("test.ok", [](const auto&) {
    return std::make_unique<FunctionHandler>([](auto&) { return j::JobOutcome::success(); });
  });
  ASSERT_FALSE(duplicate);
  EXPECT_EQ(duplicate.error().message_id, "am.jobs.type_duplicate");
  const auto a = enqueue(), b = enqueue("test.ok", 5), cjob = enqueue("test.ok", 5);
  value(store->move_before(cjob.job_id, b.job_id));
  Observer observer;
  auto config = options();
  j::ResourceManager resources(config.limits);
  j::Executor executor(*store, resources, handlers, config, &observer);
  const auto summary = value(executor.run_until_idle());
  EXPECT_EQ(summary.processed, 3u);
  EXPECT_EQ(summary.succeeded, 3u);
  EXPECT_EQ(summary.failed, 0u);
  std::vector<std::string> starts;
  for (const auto& event : observer.events)
    if (event.kind == j::EventKind::started) starts.push_back(event.job.job_id);
  EXPECT_EQ(starts, (std::vector<std::string>{cjob.job_id, b.job_id, a.job_id}));
  EXPECT_EQ(get(a.job_id).result_json, std::optional<std::string>("{\"answer\":42}"));
}
TEST_P(JobsExecutor, UnknownTypeExceptionAndFailureAreIsolated) {
  RecordProperty("req", "K-121");
  j::HandlerRegistry handlers;
  add(handlers, "test.throw", [](auto&) -> j::JobOutcome { throw std::runtime_error("injected failure"); });
  add(handlers, "test.fail",
      [](auto&) { return j::JobOutcome::failure(am::Error::make(am::Errc::io_error, "Injected").id("test.failed")); });
  add(handlers, "test.ok", [](auto&) { return j::JobOutcome::success(); });
  const auto unknown = enqueue("test.unknown"), thrown = enqueue("test.throw"), failed = enqueue("test.fail"),
             good = enqueue();
  auto config = options(2);
  j::ResourceManager resources(config.limits);
  j::Executor executor(*store, resources, handlers, config);
  const auto summary = value(executor.run_until_idle());
  EXPECT_EQ(summary.failed, 3u);
  EXPECT_EQ(get(good.job_id).state, S::succeeded);
  EXPECT_NE(get(unknown.job_id).error_json->find("am.jobs.type_unknown"), std::string::npos);
  EXPECT_NE(get(thrown.job_id).error_json->find("am.jobs.handler_exception"), std::string::npos);
  EXPECT_NE(get(failed.job_id).error_json->find("test.failed"), std::string::npos);
}
TEST_P(JobsExecutor, InteractiveReserveStartsWhileBackgroundSlotsAreOccupied) {
  RecordProperty("req", "K-115");
  Gate background, interactive, release;
  std::atomic<unsigned> active = 0, maximum = 0;
  j::HandlerRegistry handlers;
  add(handlers, "test.block", [&](auto&) {
    const auto n = ++active;
    auto previous = maximum.load();
    while (n > previous && !maximum.compare_exchange_weak(previous, n)) {
    }
    background.signal();
    const bool ready = release.wait();
    --active;
    return ready ? j::JobOutcome::success() : j::JobOutcome::failure(job_tests::error("test.timeout"));
  });
  add(handlers, "test.interactive", [&](auto&) {
    interactive.signal();
    return j::JobOutcome::success();
  });
  for (unsigned n = 0; n < 8; ++n) enqueue("test.block");
  auto config = options(2);
  j::ResourceManager resources(config.limits);
  j::Executor executor(*store, resources, handlers, config);
  std::optional<am::Result<j::RunSummary>> result;
  std::jthread run([&] { result.emplace(executor.run_until_idle()); });
  ASSERT_TRUE(background.wait(2));
  const auto foreground = enqueue("test.interactive", j::interactive_priority);
  executor.wake();
  ASSERT_TRUE(interactive.wait());
  EXPECT_EQ(maximum, 2u);
  release.signal();
  run.join();
  ASSERT_TRUE(result);
  ASSERT_TRUE(*result);
  EXPECT_EQ(maximum, 2u);
  EXPECT_EQ(get(foreground.job_id).state, S::succeeded);
}
TEST_P(JobsExecutor, PauseCancelAndShutdownWaitForSafePointAndReleaseAttempt) {
  RecordProperty("req", "K-115|NFR-14.4.3");
  for (const auto reason : {j::StopReason::pause, j::StopReason::cancel, j::StopReason::shutdown}) {
    Gate entered, release;
    j::HandlerRegistry handlers;
    add(handlers, "test.safe", [&](auto& context) {
      entered.signal();
      if (!release.wait()) return j::JobOutcome::failure(job_tests::error("test.timeout"));
      std::mutex mutex;
      std::condition_variable_any stopped;
      std::unique_lock lock(mutex);
      stopped.wait_until(lock, context.stop(), std::chrono::steady_clock::now() + std::chrono::seconds(15),
                         [] { return false; });
      if (!context.stop().stop_requested()) {
        ADD_FAILURE() << "Executor did not deliver the stop request before the test deadline";
        return j::JobOutcome::failure(job_tests::error("test.stop_timeout"));
      }
      return j::JobOutcome::interrupted();
    });
    const auto job = enqueue("test.safe");
    auto config = options();
    j::ResourceManager resources(config.limits);
    j::Executor executor(*store, resources, handlers, config);
    std::stop_source stop;
    std::optional<am::Result<j::RunSummary>> result;
    std::jthread run([&] { result.emplace(executor.run_until_idle(stop.get_token())); });
    ASSERT_TRUE(entered.wait());
    if (reason == j::StopReason::pause)
      value(executor.pause(job.job_id));
    else if (reason == j::StopReason::cancel)
      value(executor.cancel(job.job_id));
    else
      stop.request_stop();
    EXPECT_EQ(get(job.job_id).state, S::running);
    release.signal();
    run.join();
    ASSERT_TRUE(result);
    ASSERT_TRUE(*result);
    EXPECT_EQ(get(job.job_id).state, reason == j::StopReason::pause    ? S::paused
                                     : reason == j::StopReason::cancel ? S::cancelled
                                                                       : S::queued);
    EXPECT_EQ(get(job.job_id).attempt, reason == j::StopReason::shutdown ? 0 : 1);
    if (reason == j::StopReason::shutdown) {
      EXPECT_TRUE((*result)->interrupted);
      value(executor.cancel(job.job_id));
    }
  }
}
TEST_P(JobsExecutor, CompletedWorkWinsOverLateShutdown) {
  RecordProperty("req", "NFR-14.4.3");
  Gate entered, release;
  j::HandlerRegistry handlers;
  add(handlers, "test.safe", [&](auto&) {
    entered.signal();
    (void)release.wait();
    return j::JobOutcome::success();
  });
  const auto job = enqueue("test.safe");
  auto config = options();
  j::ResourceManager resources(config.limits);
  j::Executor executor(*store, resources, handlers, config);
  std::stop_source stop;
  std::jthread run([&] { value(executor.run_until_idle(stop.get_token())); });
  ASSERT_TRUE(entered.wait());
  stop.request_stop();
  release.signal();
  run.join();
  EXPECT_EQ(get(job.job_id).state, S::succeeded);
}
TEST_P(JobsExecutor, DecisionAnswerSurvivesRestartAndInvalidChoiceDoesNotWrite) {
  RecordProperty("req", "NFR-14.4.3|K-121");
  j::HandlerRegistry handlers;
  std::string answer;
  add(handlers, "test.ask", [&](auto& context) {
    auto selected = context.answer();
    if (!selected) return j::JobOutcome::ask({"question", {"continue", "stop"}, "{\"n\":1e9999}"});
    answer = *selected;
    return j::JobOutcome::success();
  });
  const auto job = enqueue("test.ask");
  auto config = options();
  j::ResourceManager resources(config.limits);
  j::Executor executor(*store, resources, handlers, config);
  EXPECT_EQ(value(executor.run_until_idle()).attention, 1u);
  auto invalid = executor.answer(job.job_id, "other");
  ASSERT_FALSE(invalid);
  EXPECT_EQ(invalid.error().message_id, "am.jobs.answer_invalid");
  EXPECT_EQ(get(job.job_id).state, S::needs_decision);
  value(executor.answer(job.job_id, "continue"));
  EXPECT_NE(get(job.job_id).decision_json->find("1e9999"), std::string::npos);
  EXPECT_EQ(value(executor.run_until_idle()).succeeded, 1u);
  EXPECT_EQ(answer, "continue");
  EXPECT_FALSE(get(job.job_id).decision_json);
}
TEST_P(JobsExecutor, BoundedAutomaticRetriesBecomeResourceError) {
  RecordProperty("req", "K-115|K-121");
  j::HandlerRegistry handlers;
  unsigned calls = 0;
  add(handlers, "test.wait", [&](auto&) {
    ++calls;
    return j::JobOutcome::failure(am::Error::make(am::Errc::insufficient_space, "Injected").id("test.space"));
  });
  const auto job = enqueue("test.wait");
  auto config = options();
  config.auto_retries = 3;
  j::ResourceManager resources(config.limits);
  j::Executor executor(*store, resources, handlers, config);
  EXPECT_EQ(value(executor.run_until_idle()).attention, 1u);
  EXPECT_EQ(calls, 4u);
  EXPECT_EQ(get(job.job_id).state, S::resource_error);
  EXPECT_EQ(get(job.job_id).attempt, 4);
  value(executor.retry(job.job_id));
  value(executor.cancel(job.job_id));
}
TEST_P(JobsExecutor, ObserverCanPauseWithoutExecutorLocks) {
  RecordProperty("req", "K-115");
  j::HandlerRegistry handlers;
  add(handlers, "test.safe", [](auto& context) {
    return context.stop().stop_requested() ? j::JobOutcome::interrupted() : j::JobOutcome::success();
  });
  const auto job = enqueue("test.safe");
  auto config = options();
  j::ResourceManager resources(config.limits);
  Observer observer;
  j::Executor executor(*store, resources, handlers, config, &observer);
  observer.callback = [&](const auto& event) {
    if (event.kind == j::EventKind::started) value(executor.pause(event.job.job_id));
  };
  value(executor.run_until_idle());
  EXPECT_FALSE(observer.threw);
  EXPECT_EQ(get(job.job_id).state, S::paused);
}
TEST_P(JobsExecutor, ProgressThrottleStageAndFinalFlushUseInjectedClock) {
  RecordProperty("req", "NFR-14.4.3");
  j::HandlerRegistry handlers;
  std::atomic<int> ticks = 0;
  Observer observer;
  add(handlers, "test.report", [&](auto& context) {
    context.report({0, 10, "files", "read"});
    for (unsigned n = 1; n <= 8; ++n) {
      ticks = static_cast<int>(n);
      context.report({n, 10, "files", "read"});
    }
    context.report({9, 10, "files", "write"});
    ticks = 10;
    context.report({10, 10, "files", "write"});
    ticks = 12; // A6-008. The final flush is later than the last measurement.
    return j::JobOutcome::success();
  });
  const auto job = enqueue("test.report");
  auto config = options();
  config.report_interval = std::chrono::milliseconds(100);
  config.clock = [&] { return std::chrono::steady_clock::time_point{} + std::chrono::milliseconds(ticks.load()); };
  j::ResourceManager resources(config.limits);
  j::Executor executor(*store, resources, handlers, config, &observer);
  value(executor.run_until_idle());
  EXPECT_EQ(store->reports, 3u);
  EXPECT_EQ(get(job.job_id).progress.done, 10u);
  EXPECT_EQ(get(job.job_id).progress.stage, "write");
  bool rate = false;
  for (const auto& event : observer.events)
    if (event.kind == j::EventKind::progress && event.rate) rate = true;
  EXPECT_TRUE(rate);
  const auto last = std::find_if(observer.events.rbegin(), observer.events.rend(),
                                 [](const auto& e) { return e.kind == j::EventKind::progress; });
  ASSERT_NE(last, observer.events.rend());
  ASSERT_TRUE(last->rate);
  EXPECT_DOUBLE_EQ(*last->rate, 500.0);
}
TEST_P(JobsExecutor, ThreeGracefulShutdownsDoNotExhaustCrashRecovery) {
  RecordProperty("req", "NFR-14.4.3");
  j::HandlerRegistry handlers;
  add(handlers, "test.stop", [](auto& context) {
    std::mutex mutex;
    std::condition_variable_any changed;
    std::unique_lock lock(mutex);
    changed.wait_until(lock, context.stop(), std::chrono::steady_clock::now() + std::chrono::seconds(15),
                       [] { return false; });
    return context.stop().stop_requested() ? j::JobOutcome::interrupted()
                                           : j::JobOutcome::failure(job_tests::error("test.timeout"));
  });
  const auto job = enqueue("test.stop");
  auto config = options();
  j::ResourceManager resources(config.limits);
  Observer observer;
  j::Executor executor(*store, resources, handlers, config, &observer);
  for (unsigned n = 0; n < 3; ++n) {
    std::stop_source stop;
    observer.callback = [&](const auto& event) {
      if (event.kind == j::EventKind::started) stop.request_stop();
    };
    const auto result = value(executor.run_until_idle(stop.get_token()));
    EXPECT_TRUE(result.interrupted);
    EXPECT_EQ(get(job.job_id).state, S::queued);
    EXPECT_EQ(get(job.job_id).attempt, 0);
  }
  value(store->transition(job.job_id, S::queued, S::running));
#ifdef AM_JOBS_STORAGE_TESTS
  if (GetParam()) {
    auto& persistent = dynamic_cast<am::db::StateJobStore&>(*backing);
    const auto recovered = value(persistent.recover_running());
    EXPECT_EQ(recovered.requeued, (std::vector<std::string>{job.job_id}));
    EXPECT_TRUE(recovered.failed.empty());
  } else
#endif
    value(store->transition(job.job_id, S::running, S::queued));
  EXPECT_EQ(get(job.job_id).attempt, 1);
  EXPECT_EQ(get(job.job_id).state, S::queued);
}
TEST_P(JobsExecutor, StartupWaitingResourceCountsAsFirstRetry) {
  RecordProperty("req", "K-115|NFR-14.4.3");
  const auto job = enqueue("test.wait");
  value(store->transition(job.job_id, S::queued, S::running));
  value(store->transition(job.job_id, S::running, S::waiting_resources));
  unsigned calls = 0;
  j::HandlerRegistry handlers;
  add(handlers, "test.wait", [&](auto&) {
    ++calls;
    j::JobOutcome result;
    result.kind = j::OutcomeKind::waiting_resources;
    result.error = am::Error::make(am::Errc::insufficient_space, "Injected").id("test.space");
    return result;
  });
  auto config = options();
  j::ResourceManager resources(config.limits);
  j::Executor executor(*store, resources, handlers, config);
  value(executor.run_until_idle());
  EXPECT_EQ(calls, 3u);
  EXPECT_EQ(get(job.job_id).state, S::resource_error);
}
TEST_P(JobsExecutor, ControlDuringAnAttemptOutlivesAWaitingOutcome) {
  RecordProperty("req", "K-115|NFR-14.4.3");
  for (const std::string command : {"cancel", "pause"}) {
    const auto job = enqueue("test.wait");
    unsigned calls = 0;
    j::Executor* running = nullptr;
    j::HandlerRegistry handlers;
    add(handlers, "test.wait", [&](auto&) {
      ++calls;
      // The request arrives after the handler's last look at its stop token.
      value(command == "cancel" ? running->cancel(job.job_id) : running->pause(job.job_id));
      j::JobOutcome result;
      result.kind = j::OutcomeKind::waiting_resources;
      result.error = am::Error::make(am::Errc::io_error, "Injected").id("test.source");
      return result;
    });
    auto config = options();
    j::ResourceManager resources(config.limits);
    j::Executor executor(*store, resources, handlers, config);
    running = &executor;
    value(executor.run_until_idle());
    EXPECT_EQ(calls, 1u);
    EXPECT_EQ(get(job.job_id).state, command == "cancel" ? S::cancelled : S::paused);
  }
}
TEST_P(JobsExecutor, ErrorCodesAndExplicitOutcomesHaveRequiredPrecedence) {
  RecordProperty("req", "K-115|K-121");
  for (const auto code : {am::Errc::io_error, am::Errc::insufficient_space, am::Errc::resource_exhausted,
                          am::Errc::read_only, am::Errc::locked, am::Errc::cancelled}) {
    j::HandlerRegistry handlers;
    add(handlers, "test.error",
        [=](auto&) { return j::JobOutcome::failure(am::Error::make(code, "Injected").id("test.error")); });
    const auto job = enqueue("test.error");
    auto config = options();
    config.auto_retries = 0;
    j::ResourceManager resources(config.limits);
    j::Executor executor(*store, resources, handlers, config);
    value(executor.run_until_idle());
    const auto expected = code == am::Errc::read_only || code == am::Errc::locked ? S::cannot_continue_safely
                          : code == am::Errc::cancelled                           ? S::cancelled
                          : code == am::Errc::insufficient_space || code == am::Errc::resource_exhausted
                              ? S::resource_error
                              : S::failed;
    EXPECT_EQ(get(job.job_id).state, expected);
  }
  j::HandlerRegistry handlers;
  add(handlers, "test.explicit", [](auto&) {
    j::JobOutcome result;
    result.kind = j::OutcomeKind::resource_error;
    result.error = am::Error::make(am::Errc::locked, "Explicit");
    return result;
  });
  const auto job = enqueue("test.explicit");
  auto config = options();
  j::ResourceManager resources(config.limits);
  j::Executor executor(*store, resources, handlers, config);
  value(executor.run_until_idle());
  EXPECT_EQ(get(job.job_id).state, S::resource_error);
}
TEST_P(JobsExecutor, JobProfileDoesNotReplaceExecutorLimitsAndUnknownTotalStaysUnknown) {
  RecordProperty("req", "K-115|NFR-14.4.3");
  j::HandlerRegistry handlers;
  j::Profile selected = j::Profile::balanced;
  j::ResourceManager* manager = nullptr;
  unsigned observed_limit = 0;
  add(handlers, "test.profile", [&](auto& context) {
    selected = context.profile();
    auto lease = value(context.acquire(cpu));
    for (const auto& usage : manager->snapshot().usage)
      if (usage.kind == j::ResourceKind::cpu) observed_limit = usage.limit;
    context.report({1, {}, "items", "work"});
    return j::JobOutcome::success();
  });
  const auto job = enqueue("test.profile", 0, "{\"resource_profile\":\"performance\"}");
  auto config = options();
  config.profile = j::Profile::economy;
  j::ResourceManager resources(config.limits);
  manager = &resources;
  j::Executor executor(*store, resources, handlers, config);
  value(executor.run_until_idle());
  EXPECT_EQ(selected, j::Profile::performance);
  EXPECT_EQ(observed_limit, 1u);
  EXPECT_FALSE(get(job.job_id).progress.total);
  EXPECT_EQ(get(job.job_id).progress.done, 1u);
  const auto invalid = enqueue("test.profile", 0, "{\"resource_profile\":\"invalid\"}");
  value(executor.run_until_idle());
  EXPECT_EQ(get(invalid.job_id).state, S::failed);
  EXPECT_NE(get(invalid.job_id).error_json->find("am.jobs.params_invalid"), std::string::npos);
}
TEST_P(JobsExecutor, ParentReleasesSlotAndReentersAfterAllChildrenSettle) {
  RecordProperty("req", "K-121|NFR-14.4.3");
  unsigned parent_calls = 0;
  j::HandlerRegistry handlers;
  add(handlers, "test.child", [](auto& context) {
    return context.record().params_json == "{\"fail\":true}"
               ? j::JobOutcome::failure(job_tests::error("test.child_failed"))
               : j::JobOutcome::success();
  });
  add(handlers, "test.parent", [&](auto& context) {
    ++parent_calls;
    const auto children = context.children();
    if (children.records.empty()) {
      for (unsigned n = 0; n < 3; ++n) {
        c::JobSpec spec;
        spec.type = "test.child";
        spec.params_json = n == 1 ? "{\"fail\":true}" : "{}";
        value(context.enqueue_child(spec));
      }
      return j::JobOutcome::await_children();
    }
    EXPECT_TRUE(children.settled());
    return j::JobOutcome::success("{\"children\":3}");
  });
  const auto parent = enqueue("test.parent");
  auto config = options();
  j::ResourceManager resources(config.limits);
  Observer observer;
  j::Executor executor(*store, resources, handlers, config, &observer);
  const auto result = value(executor.run_until_idle());
  EXPECT_EQ(parent_calls, 2u);
  EXPECT_EQ(result.processed, 4u);
  EXPECT_EQ(result.succeeded, 3u);
  EXPECT_EQ(result.failed, 1u);
  EXPECT_EQ(get(parent.job_id).attempt, 1);
  EXPECT_EQ(get(parent.job_id).state, S::succeeded);
  unsigned parent_starts = 0;
  for (const auto& event : observer.events)
    if (event.kind == j::EventKind::started && event.job.job_id == parent.job_id) ++parent_starts;
  EXPECT_EQ(parent_starts, 1u);
}
TEST_P(JobsExecutor, ChildDecisionHoldsParentAndRestartIsIdempotent) {
  RecordProperty("req", "NFR-14.4.3|K-121");
  j::HandlerRegistry handlers;
  add(handlers, "test.ask", [](auto& context) {
    return context.answer() ? j::JobOutcome::success() : j::JobOutcome::ask({"choice", {"continue"}, "{}"});
  });
  add(handlers, "test.parent", [](auto& context) {
    const auto children = context.children();
    if (children.records.empty()) {
      c::JobSpec child;
      child.type = "test.ask";
      value(context.enqueue_child(child));
      return j::JobOutcome::await_children();
    }
    return children.settled() ? j::JobOutcome::success() : j::JobOutcome::await_children();
  });
  const auto parent = enqueue("test.parent");
  auto config = options();
  j::ResourceManager resources(config.limits);
  j::Executor executor(*store, resources, handlers, config);
  EXPECT_EQ(value(executor.run_until_idle()).attention, 1u);
  EXPECT_EQ(get(parent.job_id).state, S::running);
  c::JobFilter filter;
  filter.parent_id = parent.job_id;
  auto children = value(store->list(filter));
  ASSERT_EQ(children.size(), 1u);
  value(executor.answer(children[0].job_id, "continue"));
  value(executor.run_until_idle());
  EXPECT_EQ(value(store->list(filter)).size(), 1u);
  EXPECT_EQ(get(parent.job_id).state, S::succeeded);
}
// A6-005. The last shutdown notification runs after requeueing the waiting parent.
TEST_P(JobsExecutor, ConcurrentRunIsRejectedUntilShutdownSummaryIsComplete) {
  RecordProperty("req", "NFR-14.4.3");
  j::HandlerRegistry handlers;
  add(handlers, "test.parent", [&](auto& context) {
    if (context.children().records.empty()) {
      c::JobSpec child;
      child.type = "test.ask";
      value(context.enqueue_child(child));
    }
    return j::JobOutcome::await_children();
  });
  add(handlers, "test.ask", [](auto&) { return j::JobOutcome::ask({"choice", {"continue"}, "{}"}); });
  const auto parent = enqueue("test.parent");
  auto config = options();
  j::ResourceManager resources(config.limits);
  Observer observer;
  j::Executor executor(*store, resources, handlers, config, &observer);
  EXPECT_EQ(value(executor.run_until_idle()).attention, 1u);
  std::optional<am::Result<j::RunSummary>> concurrent;
  observer.callback = [&](const auto& event) {
    if (event.kind == j::EventKind::finished && event.job.job_id == parent.job_id && event.job.state == S::queued) {
      std::jthread other([&] { concurrent.emplace(executor.run_until_idle()); });
    }
  };
  std::stop_source stopped;
  stopped.request_stop();
  const auto result = value(executor.run_until_idle(stopped.get_token()));
  observer.callback = {};
  EXPECT_TRUE(result.interrupted);
  ASSERT_TRUE(concurrent);
  ASSERT_FALSE(*concurrent);
  EXPECT_EQ(concurrent->error().message_id, "am.jobs.state_conflict");
  EXPECT_EQ(get(parent.job_id).state, S::queued);
}
TEST_P(JobsExecutor, ParentPauseResumeAndCancelCascadeAtSafePoints) {
  RecordProperty("req", "NFR-14.4.3|K-121");
  for (const bool cancel : {false, true}) {
    Gate entered, release;
    j::HandlerRegistry handlers;
    add(handlers, "test.child", [&](auto& context) {
      entered.signal();
      if (!release.wait()) return j::JobOutcome::failure(job_tests::error("test.timeout"));
      return context.stop().stop_requested() ? j::JobOutcome::interrupted() : j::JobOutcome::success();
    });
    add(handlers, "test.parent", [](auto& context) {
      auto children = context.children();
      if (children.records.empty()) {
        for (unsigned n = 0; n < 2; ++n) {
          c::JobSpec child;
          child.type = "test.child";
          value(context.enqueue_child(child));
        }
        return j::JobOutcome::await_children();
      }
      return children.settled() ? j::JobOutcome::success() : j::JobOutcome::await_children();
    });
    const auto parent = enqueue("test.parent");
    auto config = options();
    j::ResourceManager resources(config.limits);
    j::Executor executor(*store, resources, handlers, config);
    std::optional<am::Result<j::RunSummary>> result;
    std::jthread run([&] { result.emplace(executor.run_until_idle()); });
    ASSERT_TRUE(entered.wait());
    if (cancel)
      value(executor.cancel(parent.job_id));
    else
      value(executor.pause(parent.job_id));
    release.signal();
    run.join();
    ASSERT_TRUE(result);
    ASSERT_TRUE(*result);
    c::JobFilter filter;
    filter.parent_id = parent.job_id;
    for (const auto& child : value(store->list(filter))) EXPECT_EQ(child.state, cancel ? S::cancelled : S::paused);
    EXPECT_EQ(get(parent.job_id).state, cancel ? S::cancelled : S::paused);
    if (!cancel) {
      value(executor.resume(parent.job_id));
      value(executor.run_until_idle());
      EXPECT_EQ(get(parent.job_id).state, S::succeeded);
      EXPECT_EQ(value(store->list(filter)).size(), 2u);
    }
  }
}
TEST_P(JobsExecutor, ParentRetryRetriesFailedChildrenWithoutDuplicatingSuccessfulOnes) {
  RecordProperty("req", "K-121|NFR-14.4.3");
  bool fail = true;
  j::HandlerRegistry handlers;
  add(handlers, "test.child",
      [&](auto&) { return fail ? j::JobOutcome::failure(job_tests::error("test.failed")) : j::JobOutcome::success(); });
  add(handlers, "test.ok", [](auto&) { return j::JobOutcome::success(); });
  add(handlers, "test.parent", [](auto& context) {
    auto children = context.children();
    if (children.records.empty()) {
      for (const auto* type : {"test.child", "test.ok"}) {
        c::JobSpec child;
        child.type = type;
        value(context.enqueue_child(child));
      }
      return j::JobOutcome::await_children();
    }
    if (!children.settled()) return j::JobOutcome::await_children();
    return children.counts[S::failed] ? j::JobOutcome::failure(job_tests::error("test.failed"))
                                      : j::JobOutcome::success();
  });
  const auto parent = enqueue("test.parent");
  auto config = options();
  j::ResourceManager resources(config.limits);
  j::Executor executor(*store, resources, handlers, config);
  value(executor.run_until_idle());
  EXPECT_EQ(get(parent.job_id).state, S::failed);
  fail = false;
  value(executor.retry(parent.job_id));
  value(executor.run_until_idle());
  EXPECT_EQ(get(parent.job_id).state, S::succeeded);
  c::JobFilter filter;
  filter.parent_id = parent.job_id;
  const auto children = value(store->list(filter));
  EXPECT_EQ(children.size(), 2u);
  for (const auto& child : children) {
    EXPECT_EQ(child.state, S::succeeded);
    EXPECT_EQ(child.attempt, child.type == "test.ok" ? 1 : 2);
  }
}
TEST_P(JobsExecutor, RecoveredParentUsesExistingChildrenAndNestedChildCreationIsRejected) {
  RecordProperty("req", "NFR-14.4.3");
  j::HandlerRegistry handlers;
  const auto parent = enqueue("test.parent");
  const auto child = enqueue("test.child", 0, "{}", parent.job_id);
  value(store->transition(parent.job_id, S::queued, S::running));
  value(store->transition(parent.job_id, S::running, S::queued));
  add(handlers, "test.child", [](auto& context) {
    c::JobSpec nested;
    nested.type = "test.child";
    auto rejected = context.enqueue_child(nested);
    EXPECT_FALSE(rejected);
    return j::JobOutcome::success();
  });
  add(handlers, "test.parent", [](auto& context) {
    return context.children().settled() ? j::JobOutcome::success() : j::JobOutcome::await_children();
  });
  auto config = options();
  j::ResourceManager resources(config.limits);
  j::Executor executor(*store, resources, handlers, config);
  value(executor.run_until_idle());
  EXPECT_EQ(get(parent.job_id).state, S::succeeded);
  EXPECT_EQ(get(child.job_id).state, S::succeeded);
  EXPECT_EQ(value(store->list()).size(), 2u);
}
TEST_P(JobsExecutor, LateChildCreatedAfterCancelIsAlsoCancelled) {
  RecordProperty("req", "K-121|NFR-14.4.3");
  Gate entered, release;
  j::HandlerRegistry handlers;
  add(handlers, "test.parent", [&](auto& context) {
    entered.signal();
    (void)release.wait();
    c::JobSpec child;
    child.type = "test.ok";
    value(context.enqueue_child(child));
    return j::JobOutcome::await_children();
  });
  const auto parent = enqueue("test.parent");
  auto config = options();
  j::ResourceManager resources(config.limits);
  j::Executor executor(*store, resources, handlers, config);
  std::optional<am::Result<j::RunSummary>> result;
  std::jthread run([&] { result.emplace(executor.run_until_idle()); });
  ASSERT_TRUE(entered.wait());
  value(executor.cancel(parent.job_id));
  release.signal();
  run.join();
  ASSERT_TRUE(result);
  ASSERT_TRUE(*result);
  c::JobFilter filter;
  filter.parent_id = parent.job_id;
  const auto children = value(store->list(filter));
  ASSERT_EQ(children.size(), 1u);
  EXPECT_EQ(children[0].state, S::cancelled);
}
#ifdef AM_JOBS_STORAGE_TESTS
INSTANTIATE_TEST_SUITE_P(Stores, JobsExecutor, testing::Values(false, true));
#else
INSTANTIATE_TEST_SUITE_P(Stores, JobsExecutor, testing::Values(false));
#endif

TEST_P(JobsExecutor, FailedAndDecisionResultsBelongToTheirAttempt) {
  RecordProperty("req","K-121|NFR-14.4.3");
  j::HandlerRegistry registry;
  add(registry,"test.result",[](j::JobContext& ctx){
    if(ctx.record().attempt>1) { EXPECT_FALSE(ctx.record().result_json);return j::JobOutcome::success("{\"fresh\":true}"); }
    auto out=j::JobOutcome::failure(am::Error::make(am::Errc::io_error,"Test failed").id("test.failed"));out.result_json="{\"asset_id\":\"trashed\"}";return out;
  });
  add(registry,"test.noresult",[](auto&){return j::JobOutcome::failure(am::Error::make(am::Errc::io_error,"Test failed").id("test.failed"));});
  add(registry,"test.decisionresult",[](j::JobContext& ctx){
    if(ctx.record().attempt>1){EXPECT_FALSE(ctx.record().result_json);return j::JobOutcome::success();}
    auto out=j::JobOutcome::ask({"test.decide",{"continue"},"{}"});out.result_json="{\"summary\":1}";return out;
  });
  j::ResourceManager resources(limits());j::Executor executor(*store,resources,registry,options());
  const auto failed=enqueue("test.result"),empty=enqueue("test.noresult"),decision=enqueue("test.decisionresult");value(executor.run_until_idle());
  EXPECT_EQ(get(failed.job_id).result_json,std::optional<std::string>("{\"asset_id\":\"trashed\"}"));EXPECT_TRUE(get(failed.job_id).error_json);
  EXPECT_FALSE(get(empty.job_id).result_json);EXPECT_TRUE(get(empty.job_id).error_json);
  EXPECT_EQ(get(decision.job_id).result_json,std::optional<std::string>("{\"summary\":1}"));EXPECT_TRUE(get(decision.job_id).decision_json);
  value(executor.retry(failed.job_id));value(executor.answer(decision.job_id,"continue"));value(executor.run_until_idle());
  EXPECT_EQ(get(failed.job_id).state,S::succeeded);EXPECT_EQ(get(failed.job_id).attempt,2);EXPECT_EQ(get(decision.job_id).state,S::succeeded);
  // Every retry/resume path enters running only through queued -> running.
  for(const auto intermediate:{S::failed,S::needs_decision,S::waiting_resources}) {
    const auto job=enqueue("test.ok");value(store->transition(job.job_id,S::queued,S::running));c::JobPatch patch;patch.result_json="{\"old\":true}";
    if(intermediate==S::needs_decision)patch.decision_json="{\"kind\":\"test\",\"options\":[\"continue\"]}";
    value(store->transition(job.job_id,S::running,intermediate,patch));value(store->transition(job.job_id,intermediate,S::queued));
    EXPECT_FALSE(value(store->transition(job.job_id,S::queued,S::running)).result_json);
    value(store->transition(job.job_id,S::running,S::succeeded));
  }
}
namespace {
class SelectionStore final:public c::IJobStore {
 public:
  c::IJobStore& base;std::size_t queries=0,rows=0;bool unfiltered=false;
  explicit SelectionStore(c::IJobStore& b):base(b){}
  am::Result<c::JobRecord> enqueue(const c::JobSpec& s)override{return base.enqueue(s);}
  am::Result<std::optional<c::JobRecord>> get(std::string_view id)override{++queries;auto r=base.get(id);if(r&&*r)++rows;return r;}
  am::Result<std::vector<c::JobRecord>> list(const c::JobFilter& f={})override{++queries;unfiltered=unfiltered||(f.states.empty()&&!f.parent_id);auto r=base.list(f);if(r)rows+=r->size();return r;}
  am::Result<c::JobRecord> transition(std::string_view id,S a,S b,const c::JobPatch& p={})override{return base.transition(id,a,b,p);}
  am::Result<void> report(std::string_view id,const c::JobProgress& p)override{return base.report(id,p);}
  am::Result<void> checkpoint(std::string_view id,std::string_view json)override{return base.checkpoint(id,json);}
  am::Result<void> move_before(std::string_view id,std::optional<std::string_view> b)override{return base.move_before(id,b);}
  am::Result<void> remove(std::string_view id) override { return base.remove(id); }
  am::Result<std::size_t> remove_finished(std::string_view at, am::contracts::HistoryPolicy policy) override {
    return base.remove_finished(at, policy);
  }
};
}
TEST_P(JobsExecutor, IdleSchedulingSelectsSameRowsWithTenThousandCompletedJobs) {
  RecordProperty("req","K-115|NFR-14.3.1");
  SelectionStore selected(*store);j::ResourceManager resources(limits());j::HandlerRegistry registry;j::Executor executor(selected,resources,registry,options());
  const auto paused=enqueue();value(store->transition(paused.job_id,S::queued,S::paused));
  value(executor.run_until_idle());const auto queries=selected.queries,rows=selected.rows;EXPECT_FALSE(selected.unfiltered);
  // T-084 D-1: reproduce enqueue + running + succeeded in one durable transaction.
  // The fixture is idle. The paused row supplies the same defaults and a valid clock tick.
#ifdef AM_JOBS_STORAGE_TESTS
  if (library) {
    auto db = am::db::Connection::borrow(library->database(am::library::DatabaseKind::state));
    auto tx = value(am::db::Transaction::begin(db));
    auto insert = value(db.prepare(
        "INSERT INTO jobs(job_id,type,params_json,state,priority,position,attempt,created_at,started_at,finished_at) "
        "VALUES(?1,?2,?3,'succeeded',?4,?5,1,?6,?6,?6)"));
    for (std::int64_t i = 1; i <= 10000; ++i) {
      value(insert.bind(1, am::Uuid::v4().to_string()));
      value(insert.bind(2, paused.type));
      value(insert.bind(3, paused.params_json));
      value(insert.bind(4, static_cast<std::int64_t>(paused.priority)));
      value(insert.bind(5, paused.position + i));
      value(insert.bind(6, paused.created_at));
      value(insert.step());
      value(insert.reset());
    }
    value(tx.commit());
    auto count = value(db.prepare("SELECT count(*) FROM jobs WHERE state='succeeded' AND attempt=1"));
    ASSERT_EQ(value(count.step()), am::db::Step::row);
    ASSERT_EQ(count.integer(0), 10000);
  } else
#endif
  {
    for (unsigned i = 0; i < 10000; ++i) {
      const auto job = enqueue();
      value(store->transition(job.job_id, S::queued, S::running));
      value(store->transition(job.job_id, S::running, S::succeeded));
    }
  }
  selected.queries=selected.rows=0;selected.unfiltered=false;value(executor.run_until_idle());
  EXPECT_EQ(selected.queries,queries);EXPECT_EQ(selected.rows,rows);EXPECT_FALSE(selected.unfiltered);
}
TEST_P(JobsExecutor, CheckpointSurvivesRecoveryReleaseAndRetryThroughEveryStoreWrapper) {
  RecordProperty("req","K-121|NFR-14.4.3");
  SelectionStore delegated(*store);
  const auto job = enqueue("test.checkpoint");
  const std::string checkpoint = R"({"checkpoint":{"kind":"export.publish","size":42}})";
  auto invalid_state = delegated.checkpoint(job.job_id,checkpoint);
  ASSERT_FALSE(invalid_state); EXPECT_EQ(invalid_state.error().code,am::Errc::conflict);
  value(delegated.transition(job.job_id,S::queued,S::running));
  for (std::string invalid : {"{}","null",R"({"checkpoint":[]})",R"({"checkpoint":{},"extra":0})","[{}]"}) {
    auto rejected = delegated.checkpoint(job.job_id,invalid);
    ASSERT_FALSE(rejected); EXPECT_EQ(rejected.error().code,am::Errc::invalid_argument);
  }
  value(delegated.checkpoint(job.job_id,checkpoint));
  value(delegated.report(job.job_id,{1,2,"files","copying"}));
#ifdef AM_JOBS_STORAGE_TESTS
  if (auto* disk = dynamic_cast<am::db::StateJobStore*>(backing.get())) value(disk->recover_running());
  else
#endif
    value(delegated.transition(job.job_id,S::running,S::queued));
  EXPECT_EQ(get(job.job_id).result_json,checkpoint);
  c::JobPatch start; start.result_json = R"({"ignored_start_patch":true})";
  value(delegated.transition(job.job_id,S::queued,S::running,start));
  EXPECT_EQ(get(job.job_id).result_json,checkpoint);
  c::JobPatch release; release.release_attempt = true;
  value(delegated.transition(job.job_id,S::running,S::queued,release));
  value(delegated.transition(job.job_id,S::queued,S::running));
  value(delegated.transition(job.job_id,S::running,S::failed));
  value(delegated.transition(job.job_id,S::failed,S::queued));
  value(delegated.transition(job.job_id,S::queued,S::running));
  EXPECT_EQ(get(job.job_id).result_json,checkpoint);
  c::JobPatch done; done.result_json = R"({"exported":true})";
  value(delegated.transition(job.job_id,S::running,S::succeeded,done));
  EXPECT_EQ(get(job.job_id).result_json,done.result_json);
}
TEST_P(JobsExecutor, DelayedProgressCannotReplaceCheckpointAndDoneReplacesIt) {
  RecordProperty("req","K-121|NFR-14.4.3");
  j::HandlerRegistry registry;
  bool retry = false;
  const std::string checkpoint = R"({"checkpoint":{"kind":"export.publish"}})";
  add(registry,"test.checkpoint",[&](auto& context) {
    if (retry) {
      EXPECT_EQ(context.record().result_json,checkpoint);
      return j::JobOutcome::success(R"({"exported":true})");
    }
    context.report({1,2,"files","copying"});
    context.report({2,2,"files","copying"});
    value(context.checkpoint(checkpoint));
    return j::JobOutcome::failure(job_tests::error("test.failure_after_publish"));
  });
  auto config = options(); config.report_interval = std::chrono::hours(1);
  j::ResourceManager resources(config.limits); j::Executor executor(*store,resources,registry,config);
  const auto job = enqueue("test.checkpoint"); value(executor.run_until_idle());
  EXPECT_EQ(get(job.job_id).result_json,checkpoint);
  EXPECT_EQ(get(job.job_id).progress.done,2u);
  retry = true; value(executor.retry(job.job_id)); value(executor.run_until_idle());
  EXPECT_EQ(get(job.job_id).state,S::succeeded);
  EXPECT_EQ(get(job.job_id).result_json,R"({"exported":true})");
}
