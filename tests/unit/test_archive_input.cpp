#include "../support/scratch.hpp"
#include <gtest/gtest.h>
#include <fstream>
#include <array>
#include <nlohmann/json.hpp>
#include <set>
#include <algorithm>
#include "zip_builder.hpp"
#include "am/storage/archive/host_input.hpp"
#include "am/storage/archive/input_archive.hpp"
#ifdef _WIN32
#include <windows.h>
#endif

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
TEST(ArchiveInput, NarrowedUsedPrefixEqualsFreshOpeningAndRejectsOtherSizes) {
  RecordProperty("req","SC-6|SC-13|ADR-0040");
  const auto root=fs::path(AM_ARCHIVE_FIXTURES);
  for(const unsigned scenario:{0u,1u,2u}) {
    const bool multiple=scenario==1;
    const auto folder=root/(multiple?"t044-copy-two-sets":"t044-copy-duplicates");
    std::vector<fs::path> paths{folder/"X.rar",folder/"X (2).rar"};
    if(multiple)for(const auto name:{"X (3).rar","X (4).rar","X (5).rar"})paths.push_back(folder/name);
    if(scenario==2)paths={root/"7z-solid/set.7z",folder/"X (2).rar"};
    auto job=std::make_shared<ZipInputJob>();
    auto input=value(InputArchive::open(paths,job));
    const auto used=multiple?3u:1u;
    ASSERT_EQ(input.host_summary()->used_volumes,used);
    const auto presented=input.host_summary()->volumes.size();
#ifdef _WIN32
    // No host stream may retain an unused volume, even before narrowing.
    const auto handle=CreateFileW(paths.back().c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    ASSERT_NE(handle,INVALID_HANDLE_VALUE);CloseHandle(handle);
#endif
    for(const auto invalid:{std::size_t{0},paths.size()+1,std::size_t(used-1),std::size_t(used+1)}) {
      auto result=input.narrow_to_used(invalid);ASSERT_FALSE(result);
      EXPECT_EQ(result.error().code,Errc::internal);EXPECT_EQ(result.error().message_id,"am.internal");
      EXPECT_EQ(input.host_summary()->volumes.size(),presented);
    }
    value(input.narrow_to_used(used));
    paths.resize(used);
    auto fresh=value(InputArchive::open(paths,std::make_shared<ZipInputJob>()));
    const auto& a=*input.host_summary();const auto& b=*fresh.host_summary();
    EXPECT_EQ(a.format,b.format);EXPECT_EQ(a.solid,b.solid);EXPECT_EQ(a.used_volumes,b.used_volumes);
    EXPECT_EQ(a.unused_volumes,b.unused_volumes);EXPECT_EQ(a.tail_bytes,b.tail_bytes);
    ASSERT_EQ(a.volumes.size(),b.volumes.size());
    for(std::size_t i=0;i<a.volumes.size();++i) {
      EXPECT_EQ(a.volumes[i].index,b.volumes[i].index);EXPECT_EQ(a.volumes[i].size,b.volumes[i].size);
      EXPECT_EQ(a.volumes[i].used,b.volumes[i].used);EXPECT_EQ(a.volumes[i].first,b.volumes[i].first);
      EXPECT_EQ(a.volumes[i].last,b.volumes[i].last);
    }
    EXPECT_EQ(input.multiple(),fresh.multiple());EXPECT_EQ(input.multiple(),multiple);
    EXPECT_EQ(input.size(),fresh.size());EXPECT_EQ(value(input.volume_hashes()),value(fresh.volume_hashes()));
    ASSERT_EQ(a.entries.size(),b.entries.size());
    for(std::size_t i=0;i<a.entries.size();++i) {
      const auto& x=a.entries[i];const auto& y=b.entries[i];
      EXPECT_EQ(x.index,y.index);EXPECT_EQ(x.path,y.path);EXPECT_EQ(x.path_problem,y.path_problem);
      EXPECT_EQ(x.method_name,y.method_name);EXPECT_EQ(x.size,y.size);EXPECT_EQ(x.packed,y.packed);
      EXPECT_EQ(x.mtime,y.mtime);EXPECT_EQ(x.crc32,y.crc32);EXPECT_EQ(x.is_dir,y.is_dir);
      EXPECT_EQ(x.encrypted,y.encrypted);EXPECT_EQ(x.unsafe_path,y.unsafe_path);
      EXPECT_EQ(x.path_invalid,y.path_invalid);EXPECT_EQ(x.is_link,y.is_link);EXPECT_EQ(x.is_special,y.is_special);
    }
    if(multiple) {EXPECT_FALSE(input.sha256());EXPECT_FALSE(fresh.sha256());}
    else EXPECT_EQ(value(input.sha256()),value(fresh.sha256()));
  }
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
TEST(ArchiveInput, ExistingZipOpeningStreamsVerifiedBytesWithTheSameBudget) {
  RecordProperty("req","ADR-0029|SC-4|K-37");
  const auto work=test_scratch::directory(AM_ARCHIVE_TEST_ROOT);
  const auto path=work/"analysis-stream.zip";
  zip_test::Entry entry;entry.name="part.bin";entry.data="abc";entry.method=8;
  const auto built=zip_test::build({entry});
  {std::ofstream out(path,std::ios::binary);out.write(reinterpret_cast<const char*>(built.bytes.data()),static_cast<std::streamsize>(built.bytes.size()));}
  unsigned opens=0,reads=0;
  ZipInputHooks hooks;hooks.on_open=[&](auto){++opens;};
  hooks.before_read=[&](auto,auto)->Result<void>{++reads;return {};};
  auto job=std::make_shared<ZipInputJob>(ZipInputLimits{},hooks);
  auto input=value(InputArchive::open({path},job));
  const auto opened=opens;const auto before=job->remaining();
  auto stream=value(input.open_entry(0,true));
  std::array<std::byte,2> bytes{};std::string content;
  for(;;) {const auto n=value(stream.read(bytes));if(!n)break;content.append(reinterpret_cast<const char*>(bytes.data()),n);}
  EXPECT_EQ(content,entry.data);
  const auto verification = stream.verification();  // INS-001: keep the digest alive throughout iteration.
  ASSERT_TRUE(verification);
  ASSERT_TRUE(verification->sha256);
  constexpr char digits[]="0123456789abcdef";std::string digest;
  for(const auto b:*verification->sha256) {const auto c=std::to_integer<unsigned>(b);digest+=digits[c>>4];digest+=digits[c&15];}
  EXPECT_EQ(digest,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  EXPECT_EQ(opens,opened);EXPECT_EQ(job->remaining(),before-entry.data.size());EXPECT_GT(reads,0);
}
TEST(ArchiveInput, ExistingZipStreamRejectsWrongCrcAndWrongUnpackedSize) {
  RecordProperty("req","ADR-0029|SC-4|SC-14|K-37");
  const auto work=test_scratch::directory(AM_ARCHIVE_TEST_ROOT);
  for(const bool wrong_size:{false,true}) {
    zip_test::Entry entry;entry.name="part.bin";entry.data="abc";entry.method=8;
    if(wrong_size)entry.declared_size=4;else entry.declared_crc=0;
    const auto built=zip_test::build({entry});const auto path=work/(wrong_size?"size.zip":"crc.zip");
    {std::ofstream out(path,std::ios::binary);out.write(reinterpret_cast<const char*>(built.bytes.data()),static_cast<std::streamsize>(built.bytes.size()));}
    auto input=value(InputArchive::open({path},std::make_shared<ZipInputJob>()));
    auto stream=value(input.open_entry(0,true));std::array<std::byte,16> bytes{};bool failed=false;
    for(;;) {auto read=stream.read(bytes);if(!read){failed=true;break;}if(!*read)break;}
    EXPECT_TRUE(failed);EXPECT_FALSE(stream.verification());
  }
}
TEST(ArchiveInput, ZipStreamRefusesInvalidIndicesNonFilesAndHostArchivesWithoutReading) {
  RecordProperty("req","ADR-0029|SC-4|SC-14|K-37");
  const auto work=test_scratch::directory(AM_ARCHIVE_TEST_ROOT);const auto path=work/"kinds.zip";
  zip_test::Entry directory;directory.name="folder/";directory.data="";directory.attributes=0x10;
  zip_test::Entry link;link.name="link";link.data="target";link.made_by=static_cast<std::uint16_t>((3u<<8)|20u);link.attributes=0120777u<<16;
  zip_test::Entry special;special.name="special";special.data="";special.made_by=link.made_by;special.attributes=0020600u<<16;
  const auto built=zip_test::build({directory,link,special});
  {std::ofstream out(path,std::ios::binary);out.write(reinterpret_cast<const char*>(built.bytes.data()),static_cast<std::streamsize>(built.bytes.size()));}
  unsigned reads=0;ZipInputHooks hooks;hooks.before_read=[&](auto,auto)->Result<void>{++reads;return {};};
  auto input=value(InputArchive::open({path},std::make_shared<ZipInputJob>(ZipInputLimits{},hooks)));
  for(const auto index:{0u,1u,2u,3u,999u}) {auto r=input.open_entry(index,true);ASSERT_FALSE(r);EXPECT_EQ(r.error().message_id,"am.archive.entry_unsupported");}
  EXPECT_EQ(reads,0);
  for(const auto name:{"rar5","7z-solid"}) {
    auto host=value(InputArchive::open(inputs(fixture(name)),std::make_shared<ZipInputJob>(ZipInputLimits{},hooks)));
    auto r=host.open_entry(0,true);ASSERT_FALSE(r);EXPECT_EQ(r.error().message_id,"am.archive.entry_unsupported");
  }
  EXPECT_EQ(reads,0);
}
} // namespace
