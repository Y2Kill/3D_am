// Built only by t090_build.cmd test, with the same forced include as the profiler.
#include <gtest/gtest.h>
#include <thread>

TEST(ImportProfile, ExclusivePhasesRestoreParentAndCountBytes) {
  RecordProperty("req", "NFR-14.9.13");
  {
    t090::Job job;
    t090::step(t090::commit);
    {
      t090::Scope packing(t090::pack);
      t090::Scope compress(t090::deflate, 1024);
      {
        t090::Scope output(t090::write, 410);
        EXPECT_EQ(job.data.phase, t090::write);
      }
      EXPECT_EQ(job.data.phase, t090::deflate);
      EXPECT_EQ(job.data.step, t090::pack);
    }
    EXPECT_EQ(job.data.step, t090::commit);
    EXPECT_EQ(job.data.phase, t090::rest);
    EXPECT_EQ(job.data.cells[t090::pack][t090::write].bytes, 410);
    EXPECT_EQ(job.data.cells[t090::pack][t090::deflate].bytes, 1024);
    t090::Tick accounted = 0;
    for (const auto& row : job.data.cells)
      for (const auto& cell : row) accounted += cell.ns;
    EXPECT_EQ(accounted, job.data.last - job.data.start);
  }
  EXPECT_EQ(t090::current, nullptr);
}

TEST(ImportProfile, WorkersAndUnprofiledCallsAreIsolated) {
  RecordProperty("req", "NFR-14.9.13");
  t090::Job job;
  t090::step(t090::prepare);
  std::thread worker([] {
    EXPECT_EQ(t090::current, nullptr);
    { t090::Scope ignored(t090::sha, 100); }
    t090::Job other;
    t090::step(t090::prepare);
    { t090::Scope hash(t090::sha, 200); }
    EXPECT_EQ(other.data.cells[t090::prepare][t090::sha].bytes, 200);
  });
  { t090::Scope hash(t090::sha, 300); }
  worker.join();
  EXPECT_EQ(job.data.cells[t090::prepare][t090::sha].bytes, 300);
}

int main(int argc, char** argv) {
  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
