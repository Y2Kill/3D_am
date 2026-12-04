#include "../support/scratch.hpp"
#include <gtest/gtest.h>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>
#include <algorithm>
#include "zip_builder.hpp"
#include "am/storage/archive/host_input.hpp"

namespace {
using namespace am;
namespace fs=std::filesystem;
using namespace am::archive;
using J=nlohmann::json;
template<class T> T value(Result<T> r) {if(!r) throw std::runtime_error(to_log_string(r.error()));return std::move(*r);}
void value(Result<void> r) {if(!r) throw std::runtime_error(to_log_string(r.error()));}
J fixture(std::string_view name) {
  std::ifstream file(fs::path(AM_ARCHIVE_FIXTURES)/"cases.json");
  const auto cases=J::parse(file);
  for(const auto& item:cases.at("cases")) if(item.at("name").get<std::string>()==name)return item;
  throw std::runtime_error("Missing archive input fixture");
}
std::vector<fs::path> inputs(const J& c) {
  std::vector<fs::path> out;
  for(const auto& p:c.at("volumes"))out.push_back(fs::path(AM_ARCHIVE_FIXTURES)/p.get<std::string>());
  return out;
}
TEST(ArchiveInput, SamplesChargeAllSelectedBytesOnceAndLeaveOrdinaryEntriesAlone) {
  RecordProperty("req","ADR-0040|K-37|SC-4");
  auto job=std::make_shared<ZipInputJob>();
  auto input=value(HostInput::open(inputs(fixture("rar5-solid")),job));
  std::vector<std::uint32_t> selected;
  for(const auto& e:input.entries()) {
    EXPECT_EQ(e.name_encoding,"utf-8(rar5)");EXPECT_TRUE(e.encoding_exact);EXPECT_TRUE(e.raw_path.empty());
    if(e.path.ends_with(".txt") && e.info.size==6500)selected.push_back(e.info.index);
    if(!e.info.is_dir) {EXPECT_FALSE(e.info.method_name.empty());}
  }
  ASSERT_EQ(selected.size(),1);
  const auto before=job->remaining();
  auto samples=value(input.samples(selected,96));
  ASSERT_EQ(samples.size(),1);ASSERT_EQ(samples.at(selected[0]).size(),96);
  const std::string text(reinterpret_cast<const char*>(samples.at(selected[0]).data()),96);
  EXPECT_TRUE(text.starts_with("vertex 1 2 3\n"));
  EXPECT_EQ(before-job->remaining(),6500);
}
TEST(ArchiveInput, HostAndZipUseOneStickyUnpackedBudget) {
  RecordProperty("req","ADR-0040|K-37|SC-4");
  ZipInputLimits limits;limits.max_unpacked_bytes=16400;
  auto job=std::make_shared<ZipInputJob>(limits);
  const auto path=test_scratch::directory(AM_ARCHIVE_TEST_ROOT)/"budget.zip";
  zip_test::Entry seed;seed.name="seed.bin";seed.data=std::string(100,'x');
  const auto built=zip_test::build({seed});
  {std::ofstream out(path,std::ios::binary);out.write(reinterpret_cast<const char*>(built.bytes.data()),static_cast<std::streamsize>(built.bytes.size()));}
  auto zip=value(ZipInput::open(path,job));
  EXPECT_EQ(value(zip.sample(0,100)).size(),100);
  EXPECT_EQ(job->remaining(),16300);
  auto input=value(HostInput::open(inputs(fixture("rar5")),job));
  const auto found=std::find_if(input.entries().begin(),input.entries().end(),[](const auto& e){return e.path=="model.stl";});
  ASSERT_NE(found,input.entries().end());
  auto samples=input.samples({found->info.index},96);
  ASSERT_FALSE(samples);EXPECT_EQ(samples.error().code,Errc::unsupported);
  EXPECT_EQ(job->exceeded_limit(),"max_unpacked_bytes");
  auto again=job->charge_archive(input.volumes()[0],0,0);
  ASSERT_FALSE(again);EXPECT_EQ(again.error().message_id,"am.import.archive.limit_exceeded");
}
TEST(ArchiveInput, NumericTemporaryFileHasExactQuotaHashAndScopedCleanup) {
  RecordProperty("req","ADR-0040|K-37|NFR-14.4.3");
  const auto work=test_scratch::directory(AM_ARCHIVE_TEST_ROOT);
  ZipInputLimits limits;limits.max_temp_bytes=4;
  auto job=std::make_shared<ZipInputJob>(limits);
  fs::path path;
  {
    auto file=value(ArchiveTempFile::create(work,41,job));path=file->path();
    EXPECT_EQ(path.filename(),"41.bin");
    const std::string bytes="abcd";
    value(file->write(std::as_bytes(std::span(bytes.data(),bytes.size()))));value(file->finish());
    EXPECT_EQ(file->size(),4);EXPECT_EQ(job->temporary_remaining(),0);
    EXPECT_EQ(file->sha256(),"88d4266fd4e6338d13b845fcf289579d209c897823b9217da3e161936f031589");
    EXPECT_TRUE(fs::exists(path));
  }
  EXPECT_FALSE(fs::exists(path));EXPECT_EQ(job->temporary_remaining(),4);
}
TEST(ArchiveInput, TemporaryLimitOneByteOverKeepsTheLimitStickyAndRemovesTheFile) {
  RecordProperty("req","ADR-0040|K-37|NFR-14.4.3");
  const auto work=test_scratch::directory(AM_ARCHIVE_TEST_ROOT);
  ZipInputLimits limits;limits.max_temp_bytes=3;
  auto job=std::make_shared<ZipInputJob>(limits);fs::path path;
  {
    auto file=value(ArchiveTempFile::create(work,0,job));path=file->path();const std::string bytes="abcd";
    auto write=file->write(std::as_bytes(std::span(bytes.data(),bytes.size())));
    ASSERT_FALSE(write);EXPECT_EQ(write.error().code,Errc::unsupported);
    EXPECT_EQ(job->exceeded_limit(),"max_temp_bytes");
  }
  EXPECT_FALSE(fs::exists(path));EXPECT_EQ(job->temporary_remaining(),3);
}
TEST(ArchiveInput, InjectedAllocationFailureRemainsAResourceError) {
  RecordProperty("req","ADR-0040|K-37|NFR-14.4.3");
  ZipInputHooks hooks;hooks.before_read=[](auto,auto)->Result<void>{throw std::bad_alloc();};
  auto job=std::make_shared<ZipInputJob>(ZipInputLimits{},std::move(hooks));
  auto input=value(HostInput::open(inputs(fixture("rar5")),job));
  const auto at=std::find_if(input.entries().begin(),input.entries().end(),[](const auto& e){return e.path=="model.stl";});
  ASSERT_NE(at,input.entries().end());
  auto read=input.samples({at->info.index},96);
  ASSERT_FALSE(read);EXPECT_EQ(read.error().code,Errc::resource_exhausted);
  EXPECT_TRUE(job->exceeded_limit().empty());
}
} // namespace
