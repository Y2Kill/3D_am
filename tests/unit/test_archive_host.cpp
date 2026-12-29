#include "../support/scratch.hpp"
#include <gtest/gtest.h>

#include <array>
#include <fstream>
#include <mutex>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

#include "am/storage/archive/host_client.hpp"
#include "../../src/storage/archive/host_process.hpp"
#if defined(AM_ARCHIVE_FIXTURES) && defined(AM_IMPORT_SCAN_ROOT)
#include "am/application/import_service.hpp"
#endif

namespace {
namespace fs = std::filesystem;
using namespace am;
using namespace am::archive;
HostOptions fake(std::string_view mode) {
  const auto root = fs::path(test_scratch::directory(AM_ARCHIVE_TEST_ROOT)) / mode;
  fs::create_directories(root);
  const auto source = fs::path(AM_ARCHIVE_FAKE_PATH);
  const auto target = root / (std::string(mode) + source.extension().string());
  fs::copy_file(source, target, fs::copy_options::overwrite_existing);
  HostOptions options;
  options.executable = target;
  options.limits.max_seconds_per_container = std::chrono::seconds(30);
  return options;
}
fs::path source(bool rar = false) {
  const auto path = fs::path(test_scratch::directory(AM_ARCHIVE_TEST_ROOT)) / (rar ? "source.rar" : "source.7z");
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary);
  const std::array<unsigned char, 8> signature =
      rar ? std::array<unsigned char, 8>{'R', 'a', 'r', '!', 0x1a, 7, 1, 0}
          : std::array<unsigned char, 8>{'7', 'z', 0xbc, 0xaf, 0x27, 0x1c, 0, 4};
  out.write(reinterpret_cast<const char*>(signature.data()), signature.size());
  return path;
}
#if defined(AM_ARCHIVE_FIXTURES) && defined(AM_IMPORT_SCAN_ROOT)
// A tiny synthetic solid 7z archive.
// LZMA:27 requests a 128 MiB dictionary only at Extract. The .3mf suffix
// selects this non-container payload for sampling during a plain import scan.
fs::path memory_fixture() {
  constexpr unsigned char bytes[] = {
      0x37, 0x7a, 0xbc, 0xaf, 0x27, 0x1c, 0x00, 0x04, 0x7d, 0xb5, 0x9f, 0x01, 0x16, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x39, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x25, 0x07, 0x65, 0x93,
      0x00, 0x2a, 0x0c, 0x02, 0xc3, 0x7b, 0xb2, 0x8a, 0x98, 0x31, 0xbb, 0xe9, 0x13, 0x7b, 0x8a, 0xe3,
      0xff, 0xff, 0xe0, 0xe2, 0x00, 0x00, 0x01, 0x04, 0x06, 0x00, 0x01, 0x09, 0x16, 0x00, 0x07, 0x0b,
      0x01, 0x00, 0x01, 0x23, 0x03, 0x01, 0x01, 0x05, 0x5d, 0x00, 0x00, 0x00, 0x08, 0x0c, 0x0b, 0x00,
      0x08, 0x0d, 0x01, 0x09, 0x0a, 0x01, 0xcf, 0x97, 0x61, 0xd4, 0x00, 0x00, 0x05, 0x01, 0x11, 0x0d,
      0x00, 0x78, 0x00, 0x2e, 0x00, 0x33, 0x00, 0x6d, 0x00, 0x66, 0x00, 0x00, 0x00, 0x00, 0x00};
  const auto path = fs::path(test_scratch::directory(AM_ARCHIVE_TEST_ROOT)) / "dictionary.7z";
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
  out.close();
  if (!out) throw std::runtime_error("Cannot create memory fixture");
  return path;
}

#ifdef _WIN32
TEST(ArchiveHost, InsufficientStartupMemoryIsAnExplicitHostFailure) {
  RecordProperty("req", "ADR-0040|K-37");
  HostOptions options;
  options.limits.memory_bytes = 1;
  auto client = ArchiveHostClient::start(options);
  ASSERT_FALSE(client);
  EXPECT_EQ(client.error().message_id, "am.archive.host_failed");
}
#endif

TEST(ArchiveHost, DecoderMemoryFailureDoesNotMarkAnIntactArchiveAsDamaged) {
  RecordProperty("req", "ADR-0040|K-37|SC-4");
  const auto path = memory_fixture();
  for (const bool limited : {false, true}) {
    HostOptions options;
    // Fault injection below the dictionary size, above the host's startup needs.
    if (limited) options.limits.memory_bytes = 64ULL << 20;
    auto client = ArchiveHostClient::start(options);
    ASSERT_TRUE(client) << to_log_string(client.error());
    auto opened = client->open({path});
    ASSERT_TRUE(opened) << to_log_string(opened.error());
    ASSERT_EQ(opened->entries.size(), 1u);
    EXPECT_EQ(opened->entries.front().method_name, "LZMA:27");
    std::string output;
    auto read = client->extract({0}, [&](auto, auto chunk) -> Result<void> {
      output.append(reinterpret_cast<const char*>(chunk.data()), chunk.size());
      return {};
    });
    if (limited) {
      EXPECT_FALSE(read) << (read->success() ? "Unexpected success" : read->entries.at(0).result);
      if (!read) {
        EXPECT_EQ(read.error().code, Errc::io_error);
        EXPECT_EQ(read.error().message_id, "am.archive.host_failed");
      }
    } else {
      ASSERT_TRUE(read) << to_log_string(read.error());
      EXPECT_TRUE(read->success());
      EXPECT_EQ(output, "T065 sample");
    }
    client->close();
    am::import::ScanRequest request;
    request.roots = {path};
    request.hooks.archive_host = options;
    auto profile = am::application::load_import_profile();
    ASSERT_TRUE(profile);
    request.profile = std::move(*profile);
    auto plan = am::import::scan(request);
    if (limited) {
      ASSERT_FALSE(plan) << plan->value["archive_entries"].dump();
      EXPECT_EQ(plan.error().code, Errc::io_error);
      EXPECT_EQ(plan.error().message_id, "am.archive.host_failed");
    } else {
      ASSERT_TRUE(plan) << to_log_string(plan.error());
      EXPECT_EQ(plan->value["scan"]["completeness"], "complete");
      const auto& entry = plan->value.at("archive_entries").at(0);
      EXPECT_EQ(entry.at("status"), "available");
      EXPECT_FALSE(entry.contains("problem"));
    }
  }
}
#endif

TEST(ArchiveHost, MissingHostIsExplicitAndMinimalClientHasNoEngineDependency) {
  RecordProperty("req", "ADR-0040|K-37");
  HostOptions options;
  options.executable = fs::path(test_scratch::directory(AM_ARCHIVE_TEST_ROOT)) / "does-not-exist";
  auto client = ArchiveHostClient::start(options);
  ASSERT_FALSE(client);
  EXPECT_EQ(client.error().message_id, "am.archive.host_unavailable");
}
TEST(ArchiveHost, CrashHangBadLengthAndBadJsonAreNeverSuccess) {
  RecordProperty("req", "ADR-0040|K-37");
  for (auto mode : {"crash", "hang", "garbage", "json"}) {
    SCOPED_TRACE(mode);
    const bool hang = mode == std::string_view("hang");
    auto options = fake(mode);
    // D-2: measure silence after spawn, excluding only OS process creation.
    using Clock = std::chrono::steady_clock;
    std::optional<Clock::time_point> started;
    if (hang) {
      options.limits.max_seconds_per_container = std::chrono::milliseconds(500);
      options.on_process_delta = [&](int delta) { if (delta > 0) started = Clock::now(); };
      options.clock = [&] { return started ? Clock::time_point{} + (Clock::now()-*started) : Clock::time_point{}; };
    }
    auto client = ArchiveHostClient::start(options);
    ASSERT_FALSE(client);
    EXPECT_EQ(client.error().message_id, hang ? "am.import.limit_exceeded" : "am.archive.host_failed");
    if (hang) {
      EXPECT_EQ(client.error().code, Errc::unsupported);
      EXPECT_EQ(client.error().ctx.detail, "max_seconds_per_container");
      ASSERT_TRUE(started);
      EXPECT_GE(Clock::now() - *started, std::chrono::milliseconds(500));
      EXPECT_LT(Clock::now() - *started, std::chrono::seconds(5));
    }
  }
}
// A3-006 / B3-006: a non-reading peer blocks a write larger than the pipe.
TEST(ArchiveHost, AuditSendDeadlineIsAContainerLimit) {
  RecordProperty("req","ADR-0040|K-37");
  auto options=fake("send-hang");
  using Clock=std::chrono::steady_clock;
  const auto initial=Clock::now();
  std::optional<Clock::time_point> sending;
  options.clock=[&] {
    if(!sending) return Clock::now();
    return initial+std::chrono::milliseconds(29500)+(Clock::now()-*sending);
  };
  auto process=wire::Process::start(options);
  ASSERT_TRUE(process);
  ASSERT_TRUE((*process)->receive({}));
  sending=Clock::now();
  auto result=(*process)->send(wire::open,std::string(1024*1024,'x'),{});
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id,"am.import.limit_exceeded");
  EXPECT_EQ(result.error().ctx.detail,"max_seconds_per_container");
}
#ifndef _WIN32
// A3-014: protocol 1 has no raw POSIX path field.
TEST(ArchiveHost, AuditInvalidUtf8VolumeRejectedLocally) {
  RecordProperty("req","ADR-0040|ADR-0012");
  auto client=ArchiveHostClient::start(fake("short"));
  ASSERT_TRUE(client);
  auto result=client->open({source(),fs::path("bad-\xff.002")});
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id,"am.archive.volume_name_invalid_utf8");
}
#endif
// B3-005: detect replacement even if size and mtime did not change.
TEST(ArchiveHost, AuditChecksIdentityAfterHostReply) {
  RecordProperty("req","ADR-0012|ADR-0040");
  const auto path=source();
  const auto stamp=fs::last_write_time(path);
  auto client=ArchiveHostClient::start(fake("short"));
  ASSERT_TRUE(client);
  ASSERT_TRUE(client->open({path}));
  bool replaced=false;
  auto result=client->extract({0},[&](auto,auto)->Result<void>{
    if (!replaced) {
      fs::rename(path,path.parent_path()/"original.7z");
      source();
      fs::last_write_time(path,stamp);
      replaced=true;
    }
    return {};
  });
  ASSERT_TRUE(replaced);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id,"am.import.source_changed");
}
TEST(ArchiveHost, ProtocolMismatchIsExplicit) {
  RecordProperty("req", "ADR-0040");
  auto client = ArchiveHostClient::start(fake("protocol"));
  ASSERT_FALSE(client);
  EXPECT_EQ(client.error().message_id, "am.archive.host_incompatible");
}
TEST(ArchiveHost, OptionalRemoteLimitIsClosedTypedAndLegacyCompatible) {
  RecordProperty("req", "ADR-0040|K-37");
  for(const auto mode:{"error-limit-unknown","error-limit-type","error-limit-other","error-limit-legacy","error-limit-valid"}) {
    SCOPED_TRACE(mode);
    auto client=ArchiveHostClient::start(fake(mode));ASSERT_TRUE(client);
    auto opened=client->open({source()});ASSERT_FALSE(opened);
    const auto known=std::string_view(mode)=="error-limit-legacy" || std::string_view(mode)=="error-limit-valid";
    EXPECT_EQ(opened.error().message_id,known?"am.import.limit_exceeded":"am.archive.host_failed");
    if(std::string_view(mode)=="error-limit-valid") {EXPECT_EQ(opened.error().ctx.detail,"max_entries");}
    if(std::string_view(mode)=="error-limit-legacy") {EXPECT_TRUE(opened.error().ctx.detail.empty());}
  }
}
TEST(ArchiveHost, InvalidUnicodeAffectsOneEntryAndOptionalMetadataSurvives) {
  RecordProperty("req", "ADR-0040|ADR-0012|K-37");
  auto client = ArchiveHostClient::start(fake("invalid-path"));
  ASSERT_TRUE(client);
  auto opened = client->open({source()});
  ASSERT_TRUE(opened);
  ASSERT_EQ(opened->entries.size(), 2);
  const auto& bad = opened->entries[0];
  EXPECT_EQ(bad.path, "bad-\xef\xbf\xbd");
  EXPECT_TRUE(bad.path_invalid);
  EXPECT_TRUE(bad.unsafe_path);
  EXPECT_EQ(bad.path_problem, "name_invalid_unicode");
  EXPECT_EQ(bad.method_name, "Copy");
  EXPECT_FALSE(bad.is_link);
  const auto& good = opened->entries[1];
  EXPECT_EQ(good.path, "good.stl");
  EXPECT_FALSE(good.path_invalid);
  EXPECT_FALSE(good.unsafe_path);
  EXPECT_EQ(good.method_name, "LZMA2:24");
  EXPECT_TRUE(good.is_link);
}
TEST(ArchiveHost, KnownLastVolumeFlagsAreCheckedAgainstTheSuppliedOrder) {
  RecordProperty("req", "ADR-0040|K-37|K-38");
  auto client = ArchiveHostClient::start(fake("bad-last"));
  ASSERT_TRUE(client);
  auto result = client->open({source(true)});
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.archive.volume_missing");
}
TEST(ArchiveHost, ShortEntryWithOkResultIsStillTruncatedAndUnsafeNameIsUnchanged) {
  RecordProperty("req", "ADR-0040|K-37");
  auto options = fake("short");
  std::string debug;
  std::mutex mutex;
  options.debug_log = [&](std::string_view s) {
    std::lock_guard lock(mutex);
    debug += s;
  };
  auto client = ArchiveHostClient::start(options);
  ASSERT_TRUE(client);
  auto opened = client->open({source()});
  ASSERT_TRUE(opened);
  ASSERT_EQ(opened->entries.size(), 1);
  EXPECT_EQ(opened->entries[0].path, "../bad");
  EXPECT_TRUE(opened->entries[0].unsafe_path);
  auto result = client->extract({0}, [](auto, auto) -> Result<void> { return {}; });
  ASSERT_TRUE(result);
  ASSERT_FALSE(result->success());
  ASSERT_TRUE(result->entries[0].problem);
  EXPECT_EQ(result->entries[0].problem->message_id, "am.archive.entry_truncated");
  client->close();
  std::lock_guard lock(mutex);
  EXPECT_NE(debug.find("private debug only"), std::string::npos);
}
TEST(ArchiveHost, CancellationKillsAnUnresponsiveExtractor) {
  RecordProperty("req", "ADR-0040|K-37");
  auto client = ArchiveHostClient::start(fake("extract-hang"));
  ASSERT_TRUE(client);
  ASSERT_TRUE(client->open({source()}));
  std::stop_source stop;
  std::jthread timer([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    stop.request_stop();
  });
  const auto started = std::chrono::steady_clock::now();
  auto result = client->extract({0}, [](auto, auto) -> Result<void> { return {}; }, stop.get_token());
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().code, Errc::cancelled);
  EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(5));
}
TEST(ArchiveHost, ContinuousFramesStillRespectTheContainerDeadline) {
  RecordProperty("req", "ADR-0040|K-37");
  auto options = fake("flood");
  options.limits.max_ratio = 1e12;
  bool received=false;
  options.clock=[&] { return std::chrono::steady_clock::now()+(received?std::chrono::seconds(31):std::chrono::seconds(0)); };
  auto client = ArchiveHostClient::start(options);
  ASSERT_TRUE(client);
  ASSERT_TRUE(client->open({source()}));
  auto result = client->extract({0}, [&](auto, auto) -> Result<void> { received=true; return {}; });
  EXPECT_TRUE(received);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.import.limit_exceeded");
  EXPECT_EQ(result.error().ctx.detail, "max_seconds_per_container");
}
TEST(ArchiveHost, KnownEntryPackedSizeConstrainsActualOutputIndependentlyOfOtherBytes) {
  RecordProperty("req", "ADR-0040|K-37");
  auto options = fake("short");
  options.limits.max_ratio = 0.5;
  auto client = ArchiveHostClient::start(options);
  ASSERT_TRUE(client);
  ASSERT_TRUE(client->open({source()}));
  auto result = client->extract({0}, [](auto, auto) -> Result<void> { return {}; });
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message_id, "am.import.limit_exceeded");
  EXPECT_EQ(result.error().ctx.detail, "max_ratio");
}
TEST(ArchiveHost, RepeatedChildFailuresReleaseAllParentHandles) {
  RecordProperty("req", "ADR-0040|K-37");
  auto options = fake("crash");
  for (int i = 0; i < 2; ++i) ASSERT_FALSE(ArchiveHostClient::start(options));
  const auto count = []() -> std::size_t {
#ifdef _WIN32
    DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    return handles;
#else
    return static_cast<std::size_t>(
        std::distance(std::filesystem::directory_iterator("/proc/self/fd"), std::filesystem::directory_iterator{}));
#endif
  };
  const auto before = count();
  for (int i = 0; i < 12; ++i) ASSERT_FALSE(ArchiveHostClient::start(options));
  EXPECT_EQ(count(), before);
}
}  // namespace

namespace {
TEST(ArchiveHost, SpecialKindsAreTypedExclusiveAndOptionalInLegacyFrames) {
  RecordProperty("req","ADR-0040|K-37");
  for(const auto mode:{"special-conflict-link","special-conflict-directory","special-type","special-entry"}) {
    auto client=ArchiveHostClient::start(fake(mode));ASSERT_TRUE(client);auto opened=client->open({source()});
    if(std::string_view(mode)=="special-entry") {ASSERT_TRUE(opened);ASSERT_EQ(opened->entries.size(),1u);EXPECT_TRUE(opened->entries[0].is_special);EXPECT_FALSE(opened->entries[0].is_link);EXPECT_FALSE(opened->entries[0].is_dir);}
    else {ASSERT_FALSE(opened);EXPECT_EQ(opened.error().message_id,"am.archive.host_failed");}
  }
  auto client=ArchiveHostClient::start(fake("invalid-path"));ASSERT_TRUE(client);auto old=client->open({source()});ASSERT_TRUE(old);for(const auto& e:old->entries) {EXPECT_FALSE(e.is_special);}
}
}

namespace {
TEST(ArchiveHost, LargePositiveDeadlineDoesNotWrapTheNativeClock) {
  RecordProperty("req","ADR-0040|K-37");
  auto options=fake("invalid-path");options.limits.max_seconds_per_container=std::chrono::milliseconds::max();
  auto client=ArchiveHostClient::start(options);ASSERT_TRUE(client)<<to_log_string(client.error());auto opened=client->open({source()});ASSERT_TRUE(opened)<<to_log_string(opened.error());
}
}
