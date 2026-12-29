#include "../support/scratch.hpp"
#include <gtest/gtest.h>
#include <sqlite3.h>

#include <algorithm>
#include <condition_variable>
#include <fstream>
#include <thread>

#include "am/application/job_service.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/catalog/verify_job.hpp"
#include "am/services/match/image_features.hpp"

namespace {
namespace fs = std::filesystem;
namespace app = am::application;
namespace j = am::jobs;
namespace c = am::contracts;
namespace cat = am::catalog;
namespace repo = am::repository;
template <class T>
T value(am::Result<T> r) {
  if (!r) throw std::runtime_error(am::to_log_string(r.error()));
  return std::move(*r);
}
void value(am::Result<void> r) {
  if (!r) throw std::runtime_error(am::to_log_string(r.error()));
}
fs::path fresh() {
  const auto root = fs::path(test_scratch::directory(AM_LIBRARY_TEST_ROOT)) / am::Uuid::v4().to_string();
  value(am::library::Library::init(root));
  return root;
}
am::library::OpenOptions options() {
  am::library::OpenOptions o;
  o.capabilities.emplace();
  o.capabilities->mode = repo::StorageMode::full;
  return o;
}
void write(const fs::path& path, std::string_view data) {
  fs::create_directories(path.parent_path());
  std::ofstream f(am::paths::native(path), std::ios::binary);
  f << data;
  if (!f) throw std::runtime_error("Fixture write failed");
}
struct Gate {
  std::mutex mutex;
  std::condition_variable changed;
  bool ready = false;
  void signal() {
    const std::lock_guard lock(mutex);
    ready = true;
    changed.notify_all();
  }
  bool wait() {
    std::unique_lock lock(mutex);
    return changed.wait_for(lock, std::chrono::seconds(15), [&] { return ready; });
  }
};
std::string create(cat::Catalog& catalog) {
  repo::CreateRequest request;
  request.metadata = repo::Json{{"title", "Verification fixture"}};
  return value(catalog.create(request)).change.ref.asset_id;
}
class StopWrapper final : public j::JobHandler {
 public:
  StopWrapper(std::unique_ptr<j::JobHandler> handler, Gate& stopped)
      : handler_(std::move(handler)), stopped_(stopped) {}
  j::JobOutcome run(j::JobContext& context) override {
    std::stop_callback callback(context.stop(), [&] { stopped_.signal(); });
    return handler_->run(context);
  }

 private:
  std::unique_ptr<j::JobHandler> handler_;
  Gate& stopped_;
};
struct ProgressBlock final : j::JobObserver {
  Gate entered, release;
  void on_event(const j::JobEvent& event) noexcept override {
    if (event.kind == j::EventKind::progress && event.job.progress.done == 0) {
      entered.signal();
      (void)release.wait();
    }
  }
};
}  // namespace
// A6-001. A failure reserving the second slot must not invent the first outcome.
TEST(JobsAudit, FailedReservationReturnsUnstartedJobWithoutACompletionEvent) {
  RecordProperty("req", "NFR-14.4.3");
  std::atomic<unsigned> events{0};
  app::JobServiceOptions config;
  config.parallel_jobs = 2;
  config.on_event = [&](const auto&) { ++events; };
  auto service = value(app::JobService::open(fresh(), config, options()));
  c::JobSpec spec;
  spec.type = "dev.probe";
  auto first = value(service.enqueue(spec));
  auto second = value(service.enqueue(spec));
  auto db = am::db::Connection::borrow(service.catalog().library().database(am::library::DatabaseKind::state));
  value(db.exec("CREATE TRIGGER decline BEFORE UPDATE OF state ON jobs WHEN NEW.state='running' AND NEW.job_id='" +
                second.job_id + "' BEGIN SELECT RAISE(ABORT,'dispatch rejected'); END"));
  const auto result = service.run();
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.db.step");
  EXPECT_EQ(events.load(), 0u);
  for (const auto& id : {first.job_id, second.job_id}) {
    const auto job = *value(service.store().get(id));
    EXPECT_EQ(job.state, c::JobState::queued);
    EXPECT_EQ(job.attempt, 0);
    EXPECT_FALSE(job.result_json);
  }
  value(db.exec("DROP TRIGGER decline"));
  EXPECT_EQ(value(service.run()).succeeded, 2u);
}
// A6-002. Stop exactly while features.build is waiting for its CPU lease.
TEST(JobsAudit, FeatureLeaseInterruptionFollowsStopReason) {
  RecordProperty("req", "NFR-14.4.3|K-121");
  for (const auto reason : {j::StopReason::pause, j::StopReason::cancel, j::StopReason::shutdown}) {
    auto catalog = value(cat::Catalog::open(fresh(), options()));
    j::HandlerRegistry registry;
    value(am::match::register_feature_job(registry, catalog, "disk"));
    c::JobSpec spec;
    spec.type = "features.build";
    auto job = value(catalog.job_store().enqueue(spec));
    std::stop_source stop;
    j::ExecutorOptions config;
    config.limits.cpu = 1;
    unsigned requests = 0;
    j::Executor* active = nullptr;
    j::ResourceManager resources(config.limits, [&] {
      if (++requests != 2) return;
      if (reason == j::StopReason::shutdown) stop.request_stop();
      else if (reason == j::StopReason::pause) value(active->pause(job.job_id));
      else value(active->cancel(job.job_id));
    });
    std::array<j::ResourceRequest, 1> cpu{{{j::ResourceKind::cpu, {}}}};
    std::optional<j::Lease> held(value(resources.acquire(cpu, false, 0)));
    j::Executor executor(catalog.job_store(), resources, registry, config);
    active = &executor;
    value(executor.run_until_idle(stop.get_token()));
    const auto saved = *value(catalog.job_store().get(job.job_id));
    EXPECT_EQ(saved.state, reason == j::StopReason::pause ? c::JobState::paused :
                           reason == j::StopReason::cancel ? c::JobState::cancelled : c::JobState::queued);
    EXPECT_EQ(saved.attempt, reason == j::StopReason::shutdown ? 0 : 1);
    if (reason == j::StopReason::pause && saved.state == c::JobState::paused) {
      held.reset();
      value(executor.resume(job.job_id));
      EXPECT_EQ(value(catalog.job_store().get(job.job_id))->state, c::JobState::queued);
      if (am::image::available()) {
        EXPECT_EQ(value(executor.run_until_idle()).succeeded, 1u);
      }
    }
  }
}
// A6-003. Storage fails after cancelling the root and an earlier sibling.
TEST(JobsAudit, RepeatedCancelRepairsPartialCascadeAndDeliversCommittedEvents) {
  RecordProperty("req", "NFR-14.4.3|K-121");
  std::vector<std::string> finished;
  app::JobServiceOptions config;
  config.on_event = [&](const auto& event) {
    if (event.kind == j::EventKind::finished) finished.push_back(event.job.job_id);
  };
  auto service = value(app::JobService::open(fresh(), config, options()));
  c::JobSpec spec;
  spec.type = "dev.probe";
  const auto root = value(service.enqueue(spec)).job_id;
  spec.parent_id = root;
  const auto first = value(service.enqueue(spec)).job_id;
  const auto second = value(service.enqueue(spec)).job_id;
  auto db = am::db::Connection::borrow(service.catalog().library().database(am::library::DatabaseKind::state));
  value(db.exec("CREATE TRIGGER decline BEFORE UPDATE OF state ON jobs WHEN NEW.job_id='" + second +
                "' BEGIN SELECT RAISE(ABORT,'cancel rejected'); END"));
  const auto result = service.control("cancel", root);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.db.step");
  EXPECT_EQ(finished, (std::vector<std::string>{root, first}));
  value(db.exec("DROP TRIGGER decline"));
  value(service.control("cancel", root));
  value(service.control("cancel", root));
  EXPECT_EQ(finished, (std::vector<std::string>{root, first, second}));
  EXPECT_EQ(value(service.store().get(second))->state, c::JobState::cancelled);
}
// A6-006. Use a synthetic writable SQLite library on either platform.
TEST(JobsAudit, OneShotSummaryReadsPersistedStatesAndReportsReleaseFailure) {
  RecordProperty("req", "NFR-14.4.3|K-121");
  for (bool reject : {false, true}) {
    auto service = value(app::JobService::open(fresh(), {}, options()));
    c::JobSpec spec;
    spec.type = "import.run";
    spec.params_json = app::Json{{"plan_path", "absent"}, {"plan_sha256", std::string(64, '0')}}.dump();
    const auto parent = value(service.enqueue(spec)).job_id;
    spec.parent_id = parent;
    spec.type = "dev.probe";
    spec.params_json = R"({"ask":true})";
    const auto child = value(service.enqueue(spec)).job_id;
    if (reject) {
      auto db = am::db::Connection::borrow(service.catalog().library().database(am::library::DatabaseKind::state));
      value(db.exec("CREATE TRIGGER decline BEFORE UPDATE OF state ON jobs WHEN NEW.state='queued' "
                    "BEGIN SELECT RAISE(ABORT,'release rejected'); END"));
    }
    auto result = service.run({}, j::RunMode::finish_session);
    if (reject) {
      ASSERT_FALSE(result);
      EXPECT_EQ(result.error().message_id, "am.db.step");
    } else {
      ASSERT_TRUE(result);
      EXPECT_EQ(result->attention, 1u);
      ASSERT_EQ(result->jobs.size(), 2u);
      for (const auto& row : result->jobs)
        EXPECT_EQ(row.state, value(service.store().get(row.job_id))->state);
      EXPECT_EQ(value(service.store().get(parent))->state, c::JobState::queued);
      EXPECT_EQ(value(service.store().get(child))->state, c::JobState::needs_decision);
    }
  }
}
TEST(StorageMedia, FakeSysfsSupportsDiskPartitionRemovableAndMissingData) {
  RecordProperty("req", "K-115");
  const auto root = fs::path(test_scratch::directory(AM_LIBRARY_TEST_ROOT)) / am::Uuid::v4().to_string();
  const auto disk = root / "devices/disk";
  const auto partition = disk / "part1";
  fs::create_directories(partition);
  write(partition / "partition", "1");
  write(disk / "queue/rotational", "0");
  write(disk / "removable", "0");
  EXPECT_EQ(repo::detail::media_from_sysfs(root, partition), repo::MediaKind::ssd);
  write(disk / "queue/rotational", "1");
  EXPECT_EQ(repo::detail::media_from_sysfs(root, partition), repo::MediaKind::hdd);
  write(disk / "removable", "1");
  EXPECT_EQ(repo::detail::media_from_sysfs(root, partition), repo::MediaKind::removable);
  write(partition / "queue/rotational", "0");
  EXPECT_EQ(repo::detail::media_from_sysfs(root, partition), repo::MediaKind::removable);
  fs::remove(partition / "queue/rotational");
  write(disk / "removable", "0");
  write(disk / "queue/rotational", "invalid");
  EXPECT_EQ(repo::detail::media_from_sysfs(root, partition), repo::MediaKind::unknown);
  EXPECT_EQ(repo::detail::media_from_sysfs(root, root / "absent"), repo::MediaKind::unknown);
  EXPECT_EQ(repo::detail::media_from_sysfs(partition, disk), repo::MediaKind::unknown);
}
TEST(StorageMedia, NativeDetectionOnBuildFixtureHasADeviceIdentity) {
  RecordProperty("req", "K-115");
  const auto root = fresh();
  const auto result = repo::detect_media(root);
  EXPECT_FALSE(result.device_id.empty());
  EXPECT_GE(static_cast<int>(result.kind), 0);
  EXPECT_LE(static_cast<int>(result.kind), 4);
}
TEST(VerifyJob, CorruptZipSucceedsWithCountersAndCatalogLog) {
  RecordProperty("req", "K-121|NFR-14.4.3");
  const auto root = fresh();
  auto service = value(app::JobService::open(root, {}, options()));
  const auto asset = create(service.catalog());
  write(root / "assets" / asset.substr(34) / (asset + ".zip"), "broken ZIP");
  c::JobSpec spec;
  spec.type = "library.verify";
  spec.params_json = "{\"level\":\"quick\",\"include_trash\":true}";
  const auto job = value(service.enqueue(spec));
  const auto result = value(service.run());
  EXPECT_EQ(result.succeeded, 1u);
  const auto record = *value(service.store().get(job.job_id));
  EXPECT_EQ(record.state, c::JobState::succeeded);
  ASSERT_TRUE(record.result_json);
  EXPECT_EQ(app::Json::parse(*record.result_json)["corrupt"], 1);
  am::db::LogQuery query;
  query.limit = 100;
  const auto entries = value(service.catalog().operation_log().query(query));
  for (const auto* code : {"job.started", "library.verify", "job.finished"})
    EXPECT_TRUE(std::any_of(entries.begin(), entries.end(), [&](const auto& entry) { return entry.code == code; }));
}
TEST(OnlineRebuild, OnlyEarlierRequestsAreSupersededAfterPublication) {
  RecordProperty("req", "K-112|ADR-0054");
  const auto root = fresh();
  auto owner = value(cat::Catalog::open(root, options()));
  create(owner);
  auto& jobs = owner.job_store();
  const auto previous = value(jobs.enqueue({"library.rebuild"})).job_id;
  const auto paused = value(jobs.enqueue({"library.rebuild"})).job_id;
  value(jobs.transition(paused, c::JobState::queued, c::JobState::paused));
  const auto other = value(jobs.enqueue({"library.verify"})).job_id;
  const auto failed = value(jobs.enqueue({"library.rebuild"})).job_id;
  value(jobs.transition(failed, c::JobState::queued, c::JobState::running));
  value(jobs.transition(failed, c::JobState::running, c::JobState::failed));
  std::stop_source cancel;
  cat::OnlineRebuildOptions run;
  run.stop = cancel.get_token();
  run.checkpoint = [&](std::string_view stage) {
    if (stage == "publishing") cancel.request_stop();
  };
  EXPECT_FALSE(owner.rebuild_online(run));
  EXPECT_EQ(value(jobs.get(previous))->state, c::JobState::queued);
  EXPECT_EQ(value(jobs.get(paused))->state, c::JobState::paused);
  std::string later;
  run.stop = {};
  run.checkpoint = [&](std::string_view stage) {
    if (stage != "start") return;
    later = value(jobs.enqueue({"library.rebuild"})).job_id;
    value(jobs.move_before(later, previous));
    auto concurrent = owner.rebuild_online();
    ASSERT_FALSE(concurrent);
    EXPECT_EQ(concurrent.error().code, am::Errc::conflict);
  };
  value(owner.rebuild_online(run));
  for (const auto& id : {previous, paused}) {
    const auto job = *value(jobs.get(id));
    EXPECT_EQ(job.state, c::JobState::cancelled);
    EXPECT_EQ(job.attempt, 0);
    EXPECT_TRUE(job.finished_at);
    EXPECT_EQ(app::Json::parse(job.result_json.value())["message_id"], "am.jobs.rebuild_superseded");
  }
  EXPECT_EQ(value(jobs.get(later))->state, c::JobState::queued);
  EXPECT_EQ(value(jobs.get(failed))->state, c::JobState::failed);
  EXPECT_EQ(value(jobs.get(other))->state, c::JobState::queued);
}

TEST(OnlineRebuild, InterruptedAndQueuedJobsDoNotRunAfterAnotherSuccess) {
  RecordProperty("req", "K-61|K-112|ADR-0054");
  for (const bool automatic : {false, true}) {
    const auto root = fresh();
    std::string interrupted, queued;
    {
      auto owner = value(cat::Catalog::open(root, options()));
      create(owner);
      auto& jobs = owner.job_store();
      interrupted = value(jobs.enqueue({"library.rebuild"})).job_id;
      value(jobs.transition(interrupted, c::JobState::queued, c::JobState::running));
      queued = value(jobs.enqueue({"library.rebuild"})).job_id;
    }
    if (automatic) {
      auto owner = value(cat::Catalog::open(root, options(), {}, cat::IndexPass::rebuild));
      ASSERT_TRUE(owner.open_report().rebuild);
    } else {
      app::JobServiceOptions config;
      config.parallel_jobs = 3;
      auto service = value(app::JobService::open(root, config, options()));
      c::JobSpec spec;
      spec.type = "library.rebuild";
      spec.priority = 1;
      const auto winner = value(service.enqueue(spec)).job_id;
      const auto summary = value(service.run());
      EXPECT_EQ(summary.processed, 1u);
      EXPECT_EQ(value(service.store().get(winner))->state, c::JobState::succeeded);
    }
    auto reopened = value(app::JobService::open(root, {}, options()));
    EXPECT_EQ(value(reopened.run()).processed, 0u);
    EXPECT_EQ(value(reopened.catalog().indexer().count()), 1);
    for (const auto& id : {interrupted, queued}) {
      const auto job = *value(reopened.store().get(id));
      EXPECT_EQ(job.state, c::JobState::cancelled);
      EXPECT_EQ(job.attempt, id == interrupted ? 1 : 0);
      EXPECT_EQ(app::Json::parse(job.result_json.value())["message_id"], "am.jobs.rebuild_superseded");
    }
  }
}

TEST(OnlineRebuild, FailureToRetireEarlierJobsKeepsThePublishedIndex) {
  RecordProperty("req", "K-61|K-112");
  const auto root = fresh();
  auto owner = value(cat::Catalog::open(root, options()));
  create(owner);
  const auto id = value(owner.job_store().enqueue({"library.rebuild"})).job_id;
  auto* state = owner.library().database(am::library::DatabaseKind::state);
  ASSERT_EQ(sqlite3_exec(state,
                         "CREATE TEMP TRIGGER refuse BEFORE UPDATE ON main.jobs WHEN NEW.state='cancelled' "
                         "BEGIN SELECT RAISE(ABORT,'refused'); END",
                         nullptr, nullptr, nullptr),
            SQLITE_OK);
  EXPECT_EQ(value(owner.rebuild_online()).indexed, 1u);
  EXPECT_EQ(value(owner.indexer().rebuild()).indexed, 1u);
  EXPECT_EQ(value(owner.job_store().get(id))->state, c::JobState::queued);
  ASSERT_EQ(sqlite3_exec(state, "DROP TRIGGER refuse", nullptr, nullptr, nullptr), SQLITE_OK);
  EXPECT_EQ(value(owner.rebuild_online()).indexed, 1u);
  EXPECT_EQ(value(owner.job_store().get(id))->state, c::JobState::cancelled);
}

TEST(OnlineRebuild, JobPauseResumeAndCancelAtReadBarrier) {
  RecordProperty("req", "K-68|K-112");
  for (const bool cancel : {false, true}) {
    Gate entered, release;
    cat::IndexerHooks hooks;
    hooks.before_read = [&](const fs::path&) -> am::Result<void> {
      entered.signal();
      if (!release.wait()) return am::Error::make(am::Errc::internal, "Read barrier timed out");
      return {};
    };
    const auto root = fresh();
    {
      auto owner = value(cat::Catalog::open(root, options()));
      create(owner);
    }
    app::JobServiceOptions config;
    config.poll_backup_schedule = false;
    auto service = value(app::JobService::open(root, config, options(), hooks));
    am::db::IndexStore index(service.catalog().library().database(am::library::DatabaseKind::index));
    const auto initial = value(index.get_meta("index_instance"));
    c::JobSpec spec;
    spec.type = "library.rebuild";
    const auto id = value(service.enqueue(spec)).job_id;
    std::optional<am::Result<j::RunSummary>> summary;
    std::jthread worker([&] { summary.emplace(service.run()); });
    const auto ready = entered.wait();
    auto control = service.control(cancel ? "cancel" : "pause", id);
    release.signal();
    worker.join();
    ASSERT_TRUE(ready);
    ASSERT_TRUE(control);
    ASSERT_TRUE(summary && *summary);
    auto record = value(service.store().get(id)).value();
    EXPECT_EQ(record.state, cancel ? c::JobState::cancelled : c::JobState::paused);
    EXPECT_EQ(value(index.get_meta("index_instance")), initial);
    EXPECT_FALSE(value(index.rebuild_required()));
    if (cancel) continue;
    value(service.control("resume", id));
    value(service.run());
    record = value(service.store().get(id)).value();
    ASSERT_EQ(record.state, c::JobState::succeeded) << record.error_json.value_or("");
    EXPECT_EQ(record.progress.done, 1u);
    EXPECT_EQ(record.progress.total, 1u);
    EXPECT_EQ(app::Json::parse(record.result_json.value())["indexed"], 1);
    EXPECT_NE(value(index.get_meta("index_instance")), initial);
  }
}

TEST(VerifyJob, CancelAndShutdownAtBoundaryPreserveRequiredAttemptSemantics) {
  RecordProperty("req", "NFR-14.4.3|K-121");
  for (const bool shutdown : {false, true}) {
    const auto root = fresh();
    auto catalog = value(cat::Catalog::open(root, options()));
    create(catalog);
    j::HandlerRegistry original;
    value(cat::register_verify_job(original, catalog, "test-device"));
    const auto factory = *original.find("library.verify");
    Gate stopped;
    j::HandlerRegistry registry;
    value(registry.add("library.verify",
                       [&](const auto& record) { return std::make_unique<StopWrapper>(factory(record), stopped); }));
    c::JobSpec spec;
    spec.type = "library.verify";
    const auto job = value(catalog.job_store().enqueue(spec));
    j::ExecutorOptions config;
    config.limits.jobs = 1;
    j::ResourceManager resources(config.limits);
    ProgressBlock observer;
    j::Executor executor(catalog.job_store(), resources, registry, config, &observer);
    std::stop_source stop;
    std::optional<am::Result<j::RunSummary>> result;
    std::jthread run([&] { result.emplace(executor.run_until_idle(stop.get_token())); });
    ASSERT_TRUE(observer.entered.wait());
    if (shutdown)
      stop.request_stop();
    else
      value(executor.cancel(job.job_id));
    ASSERT_TRUE(stopped.wait());
    observer.release.signal();
    run.join();
    ASSERT_TRUE(result);
    ASSERT_TRUE(*result);
    const auto record = *value(catalog.job_store().get(job.job_id));
    EXPECT_EQ(record.state, shutdown ? c::JobState::queued : c::JobState::cancelled);
    EXPECT_EQ(record.attempt, shutdown ? 0 : 1);
  }
}
TEST(VerifyJob, InvalidParametersFailWithoutStoppingValidNeighbour) {
  RecordProperty("req", "K-121");
  const auto root = fresh();
  auto service = value(app::JobService::open(root, {}, options()));
  std::vector<std::string> ids;
  for (const auto* params : {"[]", "{\"level\":\"invalid\"}", "{\"include_trash\":0}", "{\"unknown\":true}"}) {
    c::JobSpec spec;
    spec.type = "library.verify";
    spec.params_json = params;
    ids.push_back(value(service.enqueue(spec)).job_id);
  }
  c::JobSpec good;
  good.type = "library.verify";
  const auto healthy = value(service.enqueue(good));
  const auto result = value(service.run());
  EXPECT_EQ(result.failed, 4u);
  EXPECT_EQ(result.succeeded, 1u);
  for (const auto& id : ids) {
    const auto record = *value(service.store().get(id));
    EXPECT_EQ(record.state, c::JobState::failed);
    EXPECT_NE(record.error_json->find("am.jobs.params_invalid"), std::string::npos);
  }
  EXPECT_EQ(value(service.store().get(healthy.job_id))->state, c::JobState::succeeded);
}
TEST(VerifyJob, JobLogFailureWarnsWithoutChangingSuccess) {
  RecordProperty("req", "K-121");
  const auto root = fresh();
  auto service = value(app::JobService::open(root, {}, options()));
  auto connection = am::db::Connection::borrow(service.catalog().library().database(am::library::DatabaseKind::state));
  value(
      connection.exec("CREATE TRIGGER reject_job_log BEFORE INSERT ON op_log WHEN NEW.code LIKE 'job.%' BEGIN SELECT "
                      "RAISE(FAIL,'injected'); END"));
  c::JobSpec spec;
  spec.type = "library.verify";
  const auto job = value(service.enqueue(spec));
  const auto result = value(service.run());
  EXPECT_EQ(result.succeeded, 1u);
  EXPECT_EQ(value(service.store().get(job.job_id))->state, c::JobState::succeeded);
  const auto warnings = service.diagnostics();
  EXPECT_TRUE(std::any_of(warnings.begin(), warnings.end(),
                          [](const auto& e) { return e.message_id == "am.catalog.log_failed"; }));
}
TEST(StateJobs, CooperativeRequeuePatchIsRestrictedAndFlooredAtZero) {
  RecordProperty("req", "NFR-14.4.3");
  const auto root = fresh();
  auto catalog = value(cat::Catalog::open(root, options()));
  auto& store = catalog.job_store();
  c::JobSpec spec;
  spec.type = "dev.probe";
  auto job = value(store.enqueue(spec));
  c::JobPatch release;
  release.release_attempt = true;
  auto invalid = store.transition(job.job_id, c::JobState::queued, c::JobState::paused, release);
  ASSERT_FALSE(invalid);
  EXPECT_EQ(invalid.error().message_id, "am.jobs.transition_invalid");
  value(store.transition(job.job_id, c::JobState::queued, c::JobState::running));
  EXPECT_EQ(value(store.transition(job.job_id, c::JobState::running, c::JobState::queued, release)).attempt, 0);
  auto connection = am::db::Connection::borrow(catalog.library().database(am::library::DatabaseKind::state));
  value(connection.exec("UPDATE jobs SET state='running',attempt=0 WHERE job_id='" + job.job_id + "'"));
  EXPECT_EQ(value(store.transition(job.job_id, c::JobState::running, c::JobState::queued, release)).attempt, 0);
  value(store.transition(job.job_id, c::JobState::queued, c::JobState::running));
  c::JobPatch question;
  question.decision_json = "{\"kind\":\"test\",\"options\":[\"yes\"]}";
  value(store.transition(job.job_id, c::JobState::running, c::JobState::needs_decision, question));
  c::JobPatch answer;
  answer.decision_json = "{\"kind\":\"test\",\"options\":[\"yes\"],\"answer\":{\"option\":\"yes\"}}";
  EXPECT_EQ(value(store.transition(job.job_id, c::JobState::needs_decision, c::JobState::queued, answer)).decision_json,
            answer.decision_json);
  value(store.transition(job.job_id, c::JobState::queued, c::JobState::running));
  c::JobPatch finished;
  finished.clear_decision = true;
  EXPECT_FALSE(value(store.transition(job.job_id, c::JobState::running, c::JobState::failed, finished)).decision_json);
}
