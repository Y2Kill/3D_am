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
  options.limits.max_seconds_per_container = std::chrono::milliseconds(500);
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
    const auto started = std::chrono::steady_clock::now();
    auto client = ArchiveHostClient::start(fake(mode));
    ASSERT_FALSE(client);
    EXPECT_EQ(client.error().message_id, "am.archive.host_failed");
    EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(5));
  }
}
TEST(ArchiveHost, ProtocolMismatchIsExplicit) {
  RecordProperty("req", "ADR-0040");
  auto client = ArchiveHostClient::start(fake("protocol"));
  ASSERT_FALSE(client);
  EXPECT_EQ(client.error().message_id, "am.archive.host_incompatible");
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
  auto client = ArchiveHostClient::start(options);
  ASSERT_TRUE(client);
  ASSERT_TRUE(client->open({source()}));
  auto result = client->extract({0}, [](auto, auto) -> Result<void> { return {}; });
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
