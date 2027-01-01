#include <gtest/gtest.h>
#include <algorithm>
#include <atomic>
#include <semaphore>
#include "am/application/window_owner.hpp"
#include "am/application/window_bulk.hpp"
#include "am/application/edit_draft.hpp"
#include "am/application/metadata_service.hpp"
#include "am/services/metadata/bulk.hpp"
#include "fault_world.hpp"

namespace {
using namespace am;
using namespace fault_test;
using Owner = application::WindowOwner;
using State = contracts::JobState;
// Failure guard only. All ordering below is by rendezvous, never by elapsed time.
constexpr auto guard_timeout = std::chrono::minutes(2);

struct WindowOwner : testing::Test {
  World w;
  std::string library = w.asset.ref.library_id;
  Owner::Options options;
  std::atomic_int opens = 0;
  WindowOwner() {
    options.storage = writable();
    options.storage.before_write = [&](library::Library&) -> Result<void> {
      ++opens;
      return {};
    };
  }
  static contracts::JobSpec probe(std::string params = "{}") {
    contracts::JobSpec spec;
    spec.type = "dev.probe";
    spec.params_json = std::move(params);
    return spec;
  }
  auto reader() {
    auto config = writable();
    config.mode = library::Mode::read_only;
    return take(catalog::Catalog::open(w.root, config));
  }
  auto record(const std::string& id) { return take(reader().job_store().get(id)).value(); }
  metadata::Batch draft(repository::AssetRef ref, std::string title) {
    auto cat = reader();
    auto snap = take(cat.library().assets().snapshot(ref, true));
    return {ref.asset_id, snap.revision(), snap.base().manifest_sha256,
            {{"meta", "set", ref.asset_id, {{"field", "title"}, {"value", title}}, {}, {}}}};
  }
  auto write_title(Owner& owner, const metadata::Batch& batch) {
    application::EditDraft current;
    std::vector<metadata::Outcome> outcomes;
    return application::write_draft(owner, batch, outcomes, current);
  }
  Json metadata_of(const repository::AssetRef& ref) {
    auto cat = reader();
    return take(cat.library().assets().snapshot(ref, true)).manifest().known().at("asset").at("metadata");
  }
  auto disk() {
    return std::array{hash(w.zip()), hash(w.root / ".am/library.lock"), hash(w.root / ".am/state.sqlite"),
                      hash(w.root / ".am/index.sqlite"), hash(w.root / ".am/userdata.sqlite")};
  }
};

TEST_F(WindowOwner, SourceDraftProjectionIsLimitedToSourceEdits) {
  RecordProperty("req", "ADR-0049|ADR-0056");
  Owner owner(w.root, library, options);
  auto title = draft(w.asset.ref, "Pending title");
  auto sources = title;
  sources.actions = {{"source","add",title.id,{{"kind","channel"},{"name","Prints"}},{},{}}};
  application::EditDraft current;
  std::vector<metadata::Outcome> outcomes;
  take(application::write_draft(owner, sources, outcomes, current));
  ASSERT_EQ(current.base.at("origin").at("sources").size(), 1u);
  auto stale = application::write_draft(owner, title, outcomes, current);
  ASSERT_FALSE(stale);
  EXPECT_EQ(stale.error().message_id, "am.repo.revision_conflict");
  EXPECT_FALSE(current.base.contains("origin"));
  EXPECT_TRUE(current.base.contains("metadata"));
}

TEST_F(WindowOwner, SafeReadOnlyAndChangedIdentityNeverWrite) {
  RecordProperty("req", "ADR-0031|ADR-0054");
  auto before = disk();
  for (int i = 0; i < 3; ++i) {
    options.safe = i == 0;
    options.mode = Owner::Mode::all;
    options.storage.mode = i == 1 ? library::Mode::read_only : library::Mode::read_write;
    Owner owner(w.root, i == 2 ? Uuid::v4().to_string() : library, options);
    EXPECT_FALSE(owner.enqueue(probe()));
    EXPECT_FALSE(owner.run_queue());
    EXPECT_FALSE(owner.write([](auto&) -> Result<void> { return {}; }));
    EXPECT_EQ(opens, 0);
    EXPECT_EQ(before, disk());
  }
}

TEST_F(WindowOwner, WriterEpochDistinguishesOwnLock) {
  RecordProperty("req", "ADR-0031|ADR-0054");
  Owner owner(w.root, library, options);
  EXPECT_EQ(owner.writer_epoch(), 0u);
  take(owner.write([&](auto&) -> Result<void> {
    EXPECT_EQ(owner.writer_epoch() % 2, 1u);
    EXPECT_TRUE(reader().library().owner().locked);
    return {};
  }));
  const auto idle = owner.writer_epoch();
  EXPECT_NE(idle, 0u);
  EXPECT_EQ(idle % 2, 0u);
  EXPECT_FALSE(reader().library().owner().locked);
  // An exclusive index operation opens the library past the owner's service.
  take(owner.exclusive([&]() -> Result<void> {
    auto writer = take(catalog::Catalog::open(w.root, writable()));
    EXPECT_EQ(owner.writer_epoch() % 2, 1u);
    EXPECT_TRUE(reader().library().owner().locked);
    return {};
  }));
  EXPECT_GT(owner.writer_epoch(), idle);
  EXPECT_EQ(owner.writer_epoch() % 2, 0u);
  EXPECT_FALSE(reader().library().owner().locked);
  const auto after = owner.writer_epoch();
  // A refused open also counts, and leaves the value even.
  auto other = take(catalog::Catalog::open(w.root, writable()));
  EXPECT_FALSE(owner.write([](auto&) -> Result<void> { return {}; }));
  EXPECT_GT(owner.writer_epoch(), after);
  EXPECT_EQ(owner.writer_epoch() % 2, 0u);
}

TEST_F(WindowOwner, IdleObservationDoesNotChangeOwnership) {
  RecordProperty("req", "ADR-0054");
  std::binary_semaphore reached(0), release(0);
  options.jobs.on_event = [&](const jobs::JobEvent& event) {
    if (event.kind == jobs::EventKind::started) {
      reached.release();
      release.acquire();
    }
  };
  Owner owner(w.root, library, options);
  EXPECT_TRUE(owner.idle());
  take(owner.exclusive([&]() -> Result<void> {
    EXPECT_FALSE(owner.idle());
    return {};
  }));
  owner.drafts_pending(true);
  take(owner.write([&](auto&) -> Result<void> {
    EXPECT_FALSE(owner.idle());
    return {};
  }));
  EXPECT_TRUE(owner.idle());
  EXPECT_TRUE(reader().library().owner().locked);
  owner.drafts_pending(false);
  auto ticket = take(owner.enqueue(probe()));
  const auto started = reached.try_acquire_for(guard_timeout);
  EXPECT_FALSE(owner.idle());
  release.release();
  ASSERT_TRUE(started);
  take(ticket.finished.get());
  owner.wait();
  EXPECT_TRUE(owner.idle());
  EXPECT_EQ(record(ticket.id).state, State::succeeded);
}

TEST_F(WindowOwner, EnqueueAtIdleBoundary) {
  RecordProperty("req", "ADR-0054");
  std::binary_semaphore returned(0), next(0);
  options.after_run = [&] {
    returned.release();
    next.acquire();
  };
  Owner owner(w.root, library, options);
  std::vector<Owner::Submission> tickets;
  tickets.push_back(take(owner.enqueue(probe())));
  for (int i = 0; i < 200; ++i) {
    returned.acquire();
    auto more = owner.enqueue(probe());
    next.release();
    tickets.push_back(take(std::move(more)));
  }
  returned.acquire();
  next.release();
  for (auto& t : tickets) take(t.finished.get());
  EXPECT_EQ(opens, 1);
  auto other = take(catalog::Catalog::open(w.root, writable()));
  auto records = take(other.job_store().list());
  ASSERT_EQ(records.size(), tickets.size());
  for (const auto& r : records) {
    EXPECT_EQ(r.state, State::succeeded);
    EXPECT_EQ(r.attempt, 1);
  }
}

TEST_F(WindowOwner, OwnWorkLeavesForeignQueueAndAllPausesOldPurge) {
  RecordProperty("req", "ADR-0031|ADR-0054");
  std::string foreign, purge;
  {
    auto cli = take(application::JobService::open(w.root, {}, writable()));
    take(cli.catalog().trash(w.asset.ref));
    auto spec = take(metadata::prepare_bulk(cli.catalog(), {{"action","purge"}, {"yes",true},
                                                            {"ids",{w.asset.ref.asset_id}}}));
    purge = take(cli.enqueue(spec)).job_id;
    foreign = take(cli.enqueue(probe())).job_id;
  }
  Owner window(w.root, library, options);
  take(window.run_queue());
  EXPECT_EQ(opens, 0);
  for (auto params : {R"({"ask":true})", R"({"fail":"am.catalog.error"})", "{}"}) {
    auto t = take(window.enqueue(probe(params)));
    take(t.finished.get());
    auto other = take(catalog::Catalog::open(w.root, writable()));
    EXPECT_EQ(take(other.job_store().get(foreign))->state, State::queued);
    EXPECT_EQ(take(other.job_store().get(purge))->state, State::queued);
  }
  options.mode = Owner::Mode::all;
  Owner next(w.root, library, options);
  take(next.run_queue());
  auto other = take(catalog::Catalog::open(w.root, writable()));
  EXPECT_EQ(take(other.job_store().get(foreign))->state, State::succeeded);
  EXPECT_EQ(take(other.job_store().get(purge))->state, State::paused);
  EXPECT_EQ(take(other.job_store().get(purge))->attempt, 0);
  EXPECT_TRUE(take(other.library().assets().snapshot(w.asset.ref, true)).in_trash());
}

TEST_F(WindowOwner, DraftsFollowOnlyTheirOwnFields) {
  RecordProperty("req", "ADR-0049|ADR-0054");
  repository::AssetRef second, third;
  {
    auto cat = take(catalog::Catalog::open(w.root, writable()));
    second = take(cat.create(repository::CreateRequest{})).change.ref;
    third = take(cat.create(repository::CreateRequest{})).change.ref;
  }
  auto pending = draft(w.asset.ref, "After my last field");
  auto free = draft(third, "During bulk");
  application::WindowBulk request;
  request.ids = {w.asset.ref.asset_id, second.asset_id};
  request.action = "tag.add";
  request.args = {{"value","One"}};
  auto& other = request.additional.emplace_back();
  other.action = "tag.add";
  other.args = {{"value","Two"}};
  application::BulkTargets targets(request);
  std::binary_semaphore paused(0), proceed(0);
  options.jobs.bulk_step = [&](const metadata::BulkStep& step) {
    if (step.completed) targets.completed(step.asset, step.revision);
    else if (step.index == 1) {
      paused.release();
      EXPECT_TRUE(proceed.try_acquire_for(guard_timeout));
    }
  };
  Owner owner(w.root, library, options);
  auto work = std::async(std::launch::async, [&] {
    return application::run_bulk(owner, request, {}, {}, [&](auto actual) { targets = std::move(actual); });
  });
  ASSERT_TRUE(paused.try_acquire_for(guard_timeout));
  EXPECT_TRUE(targets.waiting(pending.id));
  EXPECT_FALSE(targets.waiting(free.id));
  auto written = write_title(owner, free);
  EXPECT_TRUE(written);
  EXPECT_EQ(metadata_of(third).at("title"), "During bulk");
  proceed.release();
  ASSERT_TRUE(paused.try_acquire_for(guard_timeout));
  EXPECT_FALSE(targets.waiting(pending.id));
  EXPECT_TRUE(targets.waiting(second.asset_id));
  targets.follow(pending);
  auto after = write_title(owner, pending);
  EXPECT_TRUE(after);
  EXPECT_EQ(opens, 1);
  proceed.release();
  EXPECT_EQ(take(work.get()).state, "succeeded");
  auto saved = metadata_of(w.asset.ref);
  EXPECT_EQ(saved.at("title"), "After my last field");
  EXPECT_EQ(saved.at("tags"), Json::array({"One", "Two"}));
}

TEST_F(WindowOwner, InteractiveEditFinishesDuringBackgroundPass) {
  RecordProperty("req", "K-68|ADR-0054");
  options.mode = Owner::Mode::all;
  options.jobs.parallel_jobs = 1;
  std::binary_semaphore running(0), finish(0);
  options.jobs.before_probe = [&](std::stop_token) {
    running.release();
    EXPECT_TRUE(finish.try_acquire_for(guard_timeout));
  };
  std::string background;
  application::WindowBulk edit;
  {
    auto cli = take(application::JobService::open(w.root, {}, writable()));
    background = take(cli.enqueue(probe())).job_id;
    edit.ids = {take(cli.catalog().create(repository::CreateRequest{})).change.ref.asset_id};
  }
  edit.action = "tag.add";
  edit.args = {{"value", "First"}};
  auto& second = edit.additional.emplace_back();
  second.action = "tag.add";
  second.args = {{"value", "Second"}};
  Owner owner(w.root, library, options);
  auto pass = std::async(std::launch::async, [&] { return owner.run_queue(); });
  ASSERT_TRUE(running.try_acquire_for(guard_timeout));
  auto work = std::async(std::launch::async, [&] {
    return application::run_bulk(owner, edit, {}, {}, [&](auto) {
      EXPECT_TRUE(owner.bulk_pending(edit.ids.front()));
      const auto queue = take(reader().job_store().list());
      EXPECT_EQ(queue.size(), 3u);
      for (const auto& row : queue) {
        if (row.job_id == background) continue;
        EXPECT_EQ(row.state, State::queued);
        EXPECT_EQ(row.priority, jobs::interactive_priority);
      }
    });
  });
  const auto completed = work.wait_for(guard_timeout);
  EXPECT_EQ(record(background).state, State::running);
  finish.release();
  EXPECT_EQ(completed, std::future_status::ready);
  const auto result = take(work.get());
  EXPECT_EQ(result.state, "succeeded");
  EXPECT_EQ(result.rows.size(), 1u);
  EXPECT_TRUE(result.remaining.empty());
  EXPECT_EQ(metadata_of({library, edit.ids.front()}).at("tags"), Json::array({"First", "Second"}));
  take(pass.get());
  EXPECT_EQ(opens, 1);
}

TEST_F(WindowOwner, VerifyContinuesWhileBulkDraftAndDictionaryFinish) {
  RecordProperty("req", "K-22|K-68|ADR-0054");
  options.mode = Owner::Mode::all;
  options.jobs.parallel_jobs = 1;
  options.jobs.report_interval = std::chrono::milliseconds::zero();
  std::binary_semaphore reading(0), proceed(0);
  std::atomic_bool first = true;
  options.jobs.on_event = [&](const jobs::JobEvent& event) {
    if (event.job.type == "library.verify" && event.kind == jobs::EventKind::progress &&
        event.job.progress.done == 1 && first.exchange(false)) {
      reading.release();
      EXPECT_TRUE(proceed.try_acquire_for(guard_timeout));
    }
  };
  std::string verify;
  {
    auto cli = take(application::JobService::open(w.root, {}, writable()));
    take(cli.catalog().create(repository::CreateRequest{}));
    contracts::JobSpec spec;
    spec.type = "library.verify";
    verify = take(cli.enqueue(spec)).job_id;
  }
  application::WindowBulk edit;
  edit.ids = {w.asset.ref.asset_id};
  edit.action = "tag.add";
  edit.args = {{"value", "Interactive"}};
  Owner owner(w.root, library, options);
  auto events = take(owner.subscribe({}));
  auto pass = std::async(std::launch::async, [&] { return owner.run_queue(); });
  ASSERT_TRUE(reading.try_acquire_for(guard_timeout));
  auto writes = std::async(std::launch::async, [&] {
    auto result = take(application::run_bulk(owner, edit, {}, {}, {}));
    EXPECT_EQ(result.state, "succeeded");
    take(write_title(owner, draft(w.asset.ref, "During Verify")));
    take(application::edit_metadata(owner, {"tag","dict-set","oak",{{"display","Oak"}}, {}, {}}));
  });
  const auto completed = writes.wait_for(guard_timeout);
  EXPECT_EQ(record(verify).state, State::running);
  proceed.release();
  EXPECT_EQ(completed, std::future_status::ready);
  writes.get();
  take(pass.get());
  owner.wait();
  std::vector<std::pair<std::string, State>> finished;
  int starts = 0;
  for (const auto& event : events->drain()) {
    if (event.kind == jobs::EventKind::started && event.job.job_id == verify) ++starts;
    if (event.kind == jobs::EventKind::finished) finished.emplace_back(event.job.type, event.job.state);
  }
  const decltype(finished) expected{{"metadata.bulk", State::succeeded}, {"library.verify", State::succeeded}};
  EXPECT_EQ(finished, expected);
  EXPECT_EQ(starts, 1);
  const auto job = record(verify);
  EXPECT_EQ(job.attempt, 1);
  ASSERT_TRUE(job.result_json);
  const auto result = Json::parse(*job.result_json);
  EXPECT_EQ(result.at("checked"), 2);
  EXPECT_EQ(result.at("total"), 2);
  EXPECT_EQ(result.at("corrupt"), 0);
  EXPECT_EQ(result.at("unreadable"), 0);
  EXPECT_EQ(opens, 1);
  const auto metadata = metadata_of(w.asset.ref);
  EXPECT_EQ(metadata.at("tags"), Json::array({"Interactive"}));
  EXPECT_EQ(metadata.at("title"), "During Verify");
  const auto rows = take(application::edit_metadata(w.root, {"tag","dict-list",{},Json::object(),{},{}}, nullptr, library));
  EXPECT_TRUE(std::ranges::any_of(rows.at("items"), [](const auto& row) { return row.at("display") == "Oak"; }));
}

TEST_F(WindowOwner, ClosingDuringInteractiveEditQueuesBothWorkers) {
  RecordProperty("req", "K-68|ADR-0054");
  options.mode = Owner::Mode::all;
  options.jobs.parallel_jobs = 1;
  std::binary_semaphore running(0), editing(0), stop_probe(0), stop_edit(0);
  options.jobs.before_probe = [&](std::stop_token stop) {
    std::stop_callback wake(stop, [&] { stop_probe.release(); });
    running.release();
    EXPECT_TRUE(stop_probe.try_acquire_for(guard_timeout));
  };
  options.jobs.bulk_step = [&](const metadata::BulkStep& step) {
    if (step.completed) return;
    std::stop_callback wake(step.stop, [&] { stop_edit.release(); });
    editing.release();
    EXPECT_TRUE(stop_edit.try_acquire_for(guard_timeout));
  };
  {
    auto cli = take(application::JobService::open(w.root, {}, writable()));
    take(cli.enqueue(probe()));
  }
  application::WindowBulk edit;
  edit.ids = {w.asset.ref.asset_id};
  edit.action = "tag.add";
  edit.args = {{"value", "Later"}};
  Owner owner(w.root, library, options);
  auto pass = std::async(std::launch::async, [&] { return owner.run_queue(); });
  ASSERT_TRUE(running.try_acquire_for(guard_timeout));
  auto work = std::async(std::launch::async, [&] { return application::run_bulk(owner, edit, {}, {}); });
  EXPECT_TRUE(editing.try_acquire_for(guard_timeout));
  EXPECT_TRUE(owner.bulk_pending(w.asset.ref.asset_id));
  owner.stop();
  owner.wait();
  take(pass.get());
  EXPECT_EQ(take(work.get()).state, "queued");
  const auto rows = take(reader().job_store().list());
  ASSERT_EQ(rows.size(), 2u);
  for (const auto& row : rows) {
    EXPECT_EQ(row.state, State::queued);
    EXPECT_EQ(row.attempt, 0);
  }
}

TEST_F(WindowOwner, CommandsWhileRunningAndWakeAtIdle) {
  RecordProperty("req", "ADR-0054|K-68");
  options.mode = Owner::Mode::all;
  std::binary_semaphore started(0), proceed(0);
  options.jobs.on_event = [&](const jobs::JobEvent& e) {
    if (e.kind == jobs::EventKind::started && e.job.params_json == "{}" && e.job.attempt == 1) {
      started.release();
      EXPECT_TRUE(proceed.try_acquire_for(guard_timeout));
    }
  };
  Owner owner(w.root, library, options);
  auto ask = [&] {
    auto t = take(owner.enqueue(probe(R"({"ask":true})")));
    take(t.finished.get());
    return t.id;
  };
  auto one = ask(), two = ask();
  auto active = take(owner.enqueue(probe()));
  ASSERT_TRUE(started.try_acquire_for(guard_timeout));
  auto answer = owner.answer(one, "continue");
  auto pause = owner.control("pause", active.id);
  EXPECT_EQ(record(two).state, State::needs_decision);
  proceed.release();
  take(answer);
  take(pause);
  take(active.finished.get());
  owner.wait();
  EXPECT_EQ(record(active.id).state, State::paused);
  EXPECT_EQ(record(one).state, State::succeeded);
  auto other = take(owner.enqueue(probe()));
  ASSERT_TRUE(started.try_acquire_for(guard_timeout));
  auto cancel = owner.control("cancel", other.id);
  proceed.release();
  take(cancel);
  take(other.finished.get());
  EXPECT_EQ(record(other.id).state, State::cancelled);
  take(owner.control("resume", active.id));
  owner.wait();
  EXPECT_EQ(record(active.id).state, State::succeeded);
  EXPECT_EQ(record(two).state, State::needs_decision);
}

TEST_F(WindowOwner, AutomaticResumeTracksOnlyRemainingAssets) {
  RecordProperty("req", "ADR-0049|ADR-0054");
  repository::AssetRef second;
  {
    auto cat = take(catalog::Catalog::open(w.root, writable()));
    second = take(cat.create(repository::CreateRequest{})).change.ref;
  }
  application::WindowBulk edit;
  edit.ids = {w.asset.ref.asset_id, second.asset_id};
  edit.action = "tag.add";
  edit.args = {{"value","Resumed"}};
  std::binary_semaphore paused(0), go(0);
  options.jobs.bulk_step = [&](const metadata::BulkStep& step) {
    if (step.index != 1 || step.completed) return;
    std::stop_callback wake(step.stop, [&] { go.release(); });
    paused.release();
    EXPECT_TRUE(go.try_acquire_for(guard_timeout));
  };
  {
    Owner first(w.root, library, options);
    auto work = std::async(std::launch::async, [&] { return application::run_bulk(first, edit, {}, {}); });
    ASSERT_TRUE(paused.try_acquire_for(guard_timeout));
    first.stop();
    EXPECT_EQ(take(work.get()).state, "queued");
  }
  options.mode = Owner::Mode::all;
  Owner next(w.root, library, options);
  auto work = std::async(std::launch::async, [&] { return next.run_queue(); });
  ASSERT_TRUE(paused.try_acquire_for(guard_timeout));
  EXPECT_FALSE(next.bulk_pending(w.asset.ref.asset_id));
  EXPECT_TRUE(next.bulk_pending(second.asset_id));
  auto change = draft(second, "After resume");
  go.release();
  take(work.get());
  EXPECT_FALSE(next.bulk_pending(second.asset_id));
  next.follow_bulk(change);
  take(write_title(next, change));
  EXPECT_EQ(metadata_of(second).at("title"), "After resume");
  EXPECT_EQ(metadata_of(second).at("tags"), Json::array({"Resumed"}));
}

TEST_F(WindowOwner, ControlMatrixPersistsAndRetryLeavesCompletedChildrenAlone) {
  RecordProperty("req", "K-68|ADR-0054");
  Owner owner(w.root, library, options);
  auto stage = [&](State state, contracts::JobSpec spec) {
    auto service = take(application::JobService::open(w.root, {}, writable()));
    auto& store = service.store();
    auto id = take(store.enqueue(spec)).job_id;
    if (state == State::queued) return id;
    take(store.transition(id, State::queued, State::running));
    take(store.transition(id, State::running, state));
    return id;
  };
  auto first = stage(State::queued, probe()), next = stage(State::queued, probe());
  take(owner.control("pause", first));
  EXPECT_EQ(record(first).state, State::paused);
  take(owner.move(next, first));
  EXPECT_LT(record(next).position, record(first).position);
  take(owner.move(next, std::nullopt));
  EXPECT_GT(record(next).position, record(first).position);
  for (auto& id : {first, next}) {
    EXPECT_FALSE(owner.remove(id));
    take(owner.control("cancel", id));
    EXPECT_EQ(record(id).state, State::cancelled);
    take(owner.remove(id));
    EXPECT_FALSE(take(reader().job_store().get(id)));
  }
  for (auto state : {State::resource_error, State::cannot_continue_safely, State::waiting_resources, State::failed}) {
    auto id = stage(state, probe());
    take(owner.control(state == State::waiting_resources ? "resume" : "retry", id));
    owner.wait();
    EXPECT_EQ(record(id).state, State::succeeded);
    take(owner.remove(id));
    EXPECT_FALSE(take(reader().job_store().get(id)));
  }
  auto spec = probe(R"({"plan_path":"missing","plan_sha256":""})");
  spec.type = "import.run";
  auto parent = stage(State::failed, spec);
  auto part = probe();
  part.parent_id = parent;
  auto done = stage(State::succeeded, part);
  auto failed = stage(State::failed, part);
  auto sibling = stage(State::queued, part);
  EXPECT_FALSE(owner.move(sibling, std::nullopt));
  {
    auto service = take(application::JobService::open(w.root, {}, writable()));
    take(service.store().transition(sibling, State::queued, State::running));
    take(service.store().transition(sibling, State::running, State::failed));
  }
  take(owner.control("retry", failed));
  owner.wait();
  EXPECT_EQ(record(failed).state, State::succeeded);
  EXPECT_EQ(record(sibling).state, State::failed);
  EXPECT_EQ(record(sibling).attempt, 1);
  take(owner.control("retry", parent));
  owner.wait();
  EXPECT_EQ(record(done).attempt, 1);
  EXPECT_EQ(record(failed).state, State::succeeded);
  EXPECT_EQ(record(failed).attempt, 2);
  EXPECT_EQ(record(sibling).state, State::succeeded);
  EXPECT_EQ(record(sibling).attempt, 2);
  EXPECT_EQ(record(parent).state, State::failed);  // Missing plan.
  take(owner.remove(parent));
  EXPECT_FALSE(take(reader().job_store().get(done)));
}

TEST_F(WindowOwner, CleanupOnceOnWriteOrKeepAll) {
  RecordProperty("req", "K-68|ADR-0054");
  int checks = 0;
  bool keep = true;
  options.history_before = [&] {
    ++checks;
    return keep ? std::string{} : std::string("9999-12-31T23:59:59Z");
  };
  std::string id;
  {
    Owner first(w.root, library, options);
    auto ticket = take(first.enqueue(probe()));
    take(ticket.finished.get());
    id = ticket.id;
  }
  auto edit = [](catalog::Catalog&) -> Result<void> { return {}; };
  Owner second(w.root, library, options);
  take(second.write(edit));
  EXPECT_EQ(record(id).state, State::succeeded);
  EXPECT_EQ(checks, 2);
  keep = false;
  Owner third(w.root, library, options);
  auto snapshot = take(third.subscribe({}));
  EXPECT_EQ(snapshot->snapshot.size(), 1u);
  EXPECT_EQ(checks, 2);
  std::vector<std::string> preview;
  EXPECT_EQ(take(third.clear_history(preview, true)), 1u);
  EXPECT_EQ(checks, 2);
  EXPECT_EQ(record(id).state, State::succeeded);
  take(third.write(edit));
  EXPECT_TRUE(take(reader().job_store().list()).empty());
  auto ticket = take(third.enqueue(probe()));
  take(ticket.finished.get());
  take(third.write(edit));
  EXPECT_EQ(checks, 3);
  EXPECT_EQ(record(ticket.id).state, State::succeeded);
  EXPECT_EQ(take(third.clear_history(preview, false)), 0u);
  EXPECT_EQ(record(ticket.id).state, State::succeeded);
  Owner fourth(w.root, library, options);
  take(fourth.remove(ticket.id));
  EXPECT_FALSE(take(reader().job_store().get(ticket.id)));
  EXPECT_EQ(checks, 3);
}

TEST_F(WindowOwner, DraftWaitsForBackupSnapshot) {
  RecordProperty("req", "ADR-0030|ADR-0054");
  auto before = bytes(w.zip());
  auto change = draft(w.asset.ref, "After snapshot");
  auto destination = w.work / "backups";
  fs::create_directory(destination);
  backup::CommonOptions checking;
  checking.storage = writable();
  const auto probe = backup::probe_directory_publication(destination, checking);
  if (!probe && probe.error().message_id == "am.backup.target_unsupported") GTEST_SKIP() << to_log_string(probe.error());
  take(probe);
  options.jobs.backup.storage = writable();
  options.jobs.backup.hooks.identity_follows_name = [] { return Result<bool>(true); };
  std::binary_semaphore snapshot(0), writing(0);
  options.jobs.backup.hooks.point = [&](backup::Point point, const fs::path&, std::uint64_t) -> Result<void> {
    if (point == backup::Point::epoch_opened) {
      snapshot.release();
      EXPECT_TRUE(writing.try_acquire_for(guard_timeout));
    }
    return {};
  };
  Owner owner(w.root, library, options);
  contracts::JobSpec job;
  job.type = "library.backup";
  job.params_json = Json{{"to",destination.generic_string()},{"include_trash",true},
                         {"verify_source",false},{"scheduled",false}}.dump();
  auto t = take(owner.enqueue(job));
  ASSERT_TRUE(snapshot.try_acquire_for(guard_timeout));
  auto written = owner.write([&](catalog::Catalog&) {
    writing.release();
    return write_title(owner, change);
  });
  take(t.finished.get());
  take(written);
  auto job_row = record(t.id);
  ASSERT_EQ(job_row.state, State::succeeded) << job_row.error_json.value_or("");
  auto path = fs::path(Json::parse(*job_row.result_json).at("path").get<std::string>());
  auto manifest = Json::parse(bytes(path / "backup-manifest.json"));
  ASSERT_EQ(manifest.at("assets").size(), 1u);
  const auto& item = manifest.at("assets").at(0);
  EXPECT_EQ(item.at("revision"), 1);
  EXPECT_EQ(bytes(path / item.at("path").get<std::string>()), before);
  EXPECT_EQ(metadata_of(w.asset.ref).at("title"), "After snapshot");
  EXPECT_EQ(opens, 1);
}

TEST_F(WindowOwner, JobDraftAndDictionaryShareOneOpen) {
  RecordProperty("req", "ADR-0054|K-66");
  auto change = draft(w.asset.ref, "Three writers");
  std::binary_semaphore active(0), release(0), entered(0), commit(0);
  options.jobs.on_event = [&](const jobs::JobEvent& event) {
    if (event.kind != jobs::EventKind::started) return;
    active.release();
    EXPECT_TRUE(release.try_acquire_for(guard_timeout));
  };
  options.storage.on_indexed = [&](const repository::IndexedEvent& event) {
    if (event.ref.asset_id != change.id) return;
    entered.release();
    EXPECT_TRUE(commit.try_acquire_for(guard_timeout));
  };
  Owner owner(w.root, library, options);
  auto ticket = take(owner.enqueue(probe()));
  ASSERT_TRUE(active.try_acquire_for(guard_timeout));
  auto writer = std::async(std::launch::async, [&] { return write_title(owner, change); });
  ASSERT_TRUE(entered.try_acquire_for(guard_timeout));
  auto edited = application::edit_metadata(owner, {"tag","dict-set","oak",{{"display","Oak"}}, {}, {}});
  commit.release();
  release.release();
  take(ticket.finished.get());
  take(writer.get());
  take(edited);
  EXPECT_EQ(opens, 1);
  EXPECT_EQ(metadata_of(w.asset.ref).at("title"), "Three writers");
  auto rows = take(application::edit_metadata(w.root, {"tag","dict-list",{},Json::object(),{},{}}, nullptr, library));
  ASSERT_EQ(rows.at("items").size(), 1u);
  EXPECT_EQ(rows.at("items").at(0).at("display"), "Oak");
  EXPECT_EQ(record(ticket.id).state, State::succeeded);
  EXPECT_TRUE(catalog::Catalog::open(w.root, writable()));
}

TEST_F(WindowOwner, RebuildBetweenQueuedDrafts) {
  RecordProperty("req", "ADR-0054|K-7");
  std::binary_semaphore rebuilding(0), submitted(0);
  options.waiting_for_index = [&] { submitted.release(); };
  auto first = draft(w.asset.ref, "Before rebuild");
  Owner owner(w.root, library, options);
  owner.drafts_pending(true);
  take(write_title(owner, first));
  auto second = draft(w.asset.ref, "After rebuild");
  const auto before = hash(w.zip());
  auto exclusive = std::async(std::launch::async, [&] {
    return owner.exclusive([&]() -> Result<void> {
      auto rebuilt = catalog::Catalog::open(w.root, writable(), {}, catalog::IndexPass::rebuild,
        {{}, [&](std::size_t n, std::size_t) {
          if (n == 1) {
            rebuilding.release();
            EXPECT_TRUE(submitted.try_acquire_for(guard_timeout));
          }
        }});
      EXPECT_EQ(hash(w.zip()), before);
      if (!rebuilt) return rebuilt.error();
      return {};
    });
  });
  ASSERT_TRUE(rebuilding.try_acquire_for(guard_timeout));
  auto after = write_title(owner, second);
  owner.drafts_pending(false);
  take(exclusive.get());
  take(after);
  EXPECT_EQ(opens, 2);
  EXPECT_EQ(metadata_of(w.asset.ref).at("title"), "After rebuild");
}

TEST_F(WindowOwner, SnapshotPrecedesCoalescedProgressAndCompletion) {
  RecordProperty("req", "ADR-0054");
  std::binary_semaphore progress(0), next(0);
  options.jobs.report_interval = std::chrono::milliseconds::zero();
  options.jobs.on_event = [&](const jobs::JobEvent& event) {
    if (event.kind == jobs::EventKind::progress && event.job.progress.done == 3) {
      progress.release();
      EXPECT_TRUE(next.try_acquire_for(guard_timeout));
    }
  };
  Owner owner(w.root, library, options);
  std::atomic_int wakes = 0;
  auto early = take(owner.subscribe([&] { ++wakes; }));
  EXPECT_TRUE(early->snapshot.empty());
  EXPECT_EQ(opens, 0);
  auto ticket = take(owner.enqueue(probe(R"({"steps":10})")));
  ASSERT_TRUE(progress.try_acquire_for(guard_timeout));
  auto late = take(owner.subscribe({}));
  EXPECT_EQ(late->snapshot.size(), 1u);
  EXPECT_EQ(late->snapshot.front().progress.done, 3u);
  EXPECT_TRUE(late->drain().empty());
  next.release();
  take(ticket.finished.get());
  EXPECT_EQ(wakes, 1);
  auto before = early->drain();
  auto after = late->drain();
  ASSERT_EQ(before.size(), 5u);
  EXPECT_EQ(before[0].job.state, State::queued);
  EXPECT_EQ(before[1].kind, jobs::EventKind::started);
  ASSERT_EQ(after.size(), 3u);
  for (size_t i = 0; i < after.size(); ++i) EXPECT_EQ(before[i + 2].kind, after[i].kind);
  EXPECT_EQ(after[0].kind, jobs::EventKind::progress);
  EXPECT_EQ(after[0].job.progress.done, 10u);
  EXPECT_EQ(after[1].kind, jobs::EventKind::state_changed);
  EXPECT_EQ(after[1].job.state, State::succeeded);
  EXPECT_EQ(after[2].kind, jobs::EventKind::finished);
  EXPECT_EQ(after[2].job.job_id, ticket.id);
  EXPECT_TRUE(early->drain().empty());
  auto idle = take(owner.subscribe({}));
  EXPECT_EQ(idle->snapshot.at(0).state, State::succeeded);
  EXPECT_TRUE(idle->drain().empty());
  EXPECT_EQ(opens, 1);
}

TEST_F(WindowOwner, StopPreservesCheckpointAndResumeMatchesUninterrupted) {
  RecordProperty("req", "ADR-0054|K-68");
  auto add = [](World& world) {
    auto cat = take(catalog::Catalog::open(world.root, writable()));
    return take(cat.create(repository::CreateRequest{})).change.ref;
  };
  auto edit = [](const World& world, const repository::AssetRef& second) {
    application::WindowBulk edit;
    edit.action = "tag.add";
    edit.args = {{"value","Committed once"}};
    edit.ids = {world.asset.ref.asset_id, second.asset_id};
    return edit;
  };
  World control;
  auto reference = add(control);
  Owner baseline(control.root, control.asset.ref.library_id, options);
  auto normal = take(application::run_bulk(baseline, edit(control, reference), {}, {}));
  ASSERT_EQ(normal.state, "succeeded");
  auto second = add(w);
  auto unchanged = hash(asset_path(w.root, second.asset_id));
  std::binary_semaphore started(0), stopping(0);
  options.jobs.bulk_step = [&](const metadata::BulkStep& step) {
    if (step.completed || step.index != 1) return;
    std::stop_callback wake(step.stop, [&] { stopping.release(); });
    started.release();
    EXPECT_TRUE(stopping.try_acquire_for(guard_timeout));
  };
  Owner window(w.root, library, options);
  auto result = std::async(std::launch::async, [&] {
    return application::run_bulk(window, edit(w, second), {}, {});
  });
  ASSERT_TRUE(started.try_acquire_for(guard_timeout));
  window.stop();
  EXPECT_FALSE(window.enqueue(probe()));
  window.wait();
  EXPECT_EQ(take(result.get()).state, "queued");
  auto pending = take(application::pending_bulk(w.root, library));
  EXPECT_EQ(pending.ids, std::vector{second.asset_id});
  auto saved = record(pending.job);
  ASSERT_EQ(saved.state, State::queued);
  EXPECT_EQ(saved.attempt, 0);
  ASSERT_TRUE(saved.result_json);
  auto checkpoint = Json::parse(*saved.result_json).at("checkpoint");
  EXPECT_EQ(checkpoint.at("next"), 1);
  ASSERT_EQ(checkpoint.at("rows").size(), 1u);
  EXPECT_EQ(hash(asset_path(w.root, second.asset_id)), unchanged);
  auto committed = hash(w.zip());
  options.jobs.bulk_step = {};
  Owner next(w.root, library, options);
  auto resumed = take(application::run_bulk(next, pending, {}, {}));
  EXPECT_EQ(resumed.state, normal.state);
  EXPECT_EQ(resumed.rows.size(), normal.rows.size());
  EXPECT_EQ(hash(w.zip()), committed);
  EXPECT_EQ(record(pending.job).state, State::succeeded);
  window.reopen();
  auto accepted = take(window.enqueue(probe()));
  take(accepted.finished.get());
  EXPECT_EQ(record(accepted.id).state, State::succeeded);
  auto actual = reader();
  auto expected = take(catalog::Catalog::open(control.root, writable()));
  for (const auto& [ref, other] : {std::pair{w.asset.ref, control.asset.ref}, std::pair{second, reference}}) {
    auto a = take(actual.library().assets().snapshot(ref));
    auto b = take(expected.library().assets().snapshot(other));
    EXPECT_EQ(a.revision(), b.revision());
    EXPECT_EQ(a.manifest().known().at("asset").at("metadata"), b.manifest().known().at("asset").at("metadata"));
  }
}
}  // namespace
