#include <gtest/gtest.h>
#include <atomic>
#include <semaphore>
#include "am/application/window_owner.hpp"
#include "am/services/metadata/bulk.hpp"
#include "fault_world.hpp"

namespace {
using namespace am;
using namespace fault_test;
using Owner = application::WindowOwner;
using State = contracts::JobState;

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
  auto disk() {
    return std::array{hash(w.zip()), hash(w.root / ".am/library.lock"), hash(w.root / ".am/state.sqlite"),
                      hash(w.root / ".am/index.sqlite"), hash(w.root / ".am/userdata.sqlite")};
  }
};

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
}  // namespace
