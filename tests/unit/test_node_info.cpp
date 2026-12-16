#include "../support/scratch.hpp"
#include <gtest/gtest.h>

#include <fstream>
#include <vector>
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#include <winioctl.h>
#endif

#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"

namespace {
namespace paths = am::paths;
namespace fs = std::filesystem;
struct Case {
  const char* name;
  std::uint32_t attributes, tag;
  paths::NodeKind kind;
  bool placeholder;
};
class NodeInfo : public testing::TestWithParam<Case> {};
TEST_P(NodeInfo, MapsRawMetadataWithoutReadingFileData) {
  RecordProperty("req", "SC-3|K-130");
  const auto c = GetParam();
  const auto info = paths::classify_windows_node({c.attributes, c.tag, 123, 456});
  EXPECT_EQ(info.kind, c.kind);
  EXPECT_EQ(info.cloud_placeholder, c.placeholder);
  EXPECT_EQ(info.size, 123u);
  EXPECT_EQ(info.mtime_ns, 456);
  EXPECT_EQ(info.reparse_tag.has_value(), (c.attributes & 0x400) != 0);
  if (info.reparse_tag) {
    EXPECT_EQ(*info.reparse_tag, c.tag);
  }
}
INSTANTIATE_TEST_SUITE_P(WindowsMetadata, NodeInfo,
                         testing::Values(Case{"NoTag", 0, 0, paths::NodeKind::file, false},
                                         Case{"Directory", 0x10, 0, paths::NodeKind::directory, false},
                                         Case{"Symlink", 0x400, 0xa000000c, paths::NodeKind::link, false},
                                         Case{"MountPoint", 0x410, 0xa0000003, paths::NodeKind::link, false},
                                         Case{"LxSymlink", 0x400, 0xa000001d, paths::NodeKind::link, false},
                                         Case{"Cloud", 0x400, 0x9000001a, paths::NodeKind::file, false},
                                         Case{"CloudOne", 0x400, 0x9000101a, paths::NodeKind::file, false},
                                         Case{"CloudF", 0x400, 0x9000f01a, paths::NodeKind::file, false},
                                         Case{"Dedup", 0x400, 0x80000013, paths::NodeKind::file, false},
                                         Case{"Wci", 0x400, 0x80000018, paths::NodeKind::file, false},
                                         Case{"WciOne", 0x410, 0x90001018, paths::NodeKind::directory, false},
                                         Case{"WciLink", 0x400, 0xa0000027, paths::NodeKind::file, false},
                                         Case{"UnknownTag", 0x400, 0x8000abcd, paths::NodeKind::file, false},
                                         Case{"UnknownDirectory", 0x410, 0x8000abcd, paths::NodeKind::directory, false},
                                         Case{"RecallData", 0x400000, 0, paths::NodeKind::file, true},
                                         Case{"RecallOpen", 0x40000, 0, paths::NodeKind::file, true},
                                         Case{"Offline", 0x1000, 0, paths::NodeKind::file, true},
                                         Case{"RecallCloud", 0x400400, 0x9000001a, paths::NodeKind::file, true},
                                         Case{"RecallDirectory", 0x400010, 0, paths::NodeKind::directory, false},
                                         Case{"OfflineDirectory", 0x1010, 0, paths::NodeKind::directory, false}),
                         [](const auto& case_info) { return case_info.param.name; });

namespace {
// REPARSE_DATA_BUFFER for IO_REPARSE_TAG_MOUNT_POINT with the given substitute
// and print names, as FSCTL_GET_REPARSE_POINT returns it.
std::vector<std::byte> mount_buffer(std::u16string_view substitute, std::u16string_view print) {
  std::vector<std::byte> out;
  auto u16 = [&](std::uint16_t v) { out.push_back(std::byte(v & 0xff)); out.push_back(std::byte(v >> 8)); };
  const auto sub = static_cast<std::uint16_t>(substitute.size() * 2), pr = static_cast<std::uint16_t>(print.size() * 2);
  u16(0x0003); u16(0xa000);
  u16(static_cast<std::uint16_t>(8 + sub + 2 + pr + 2)); u16(0);
  u16(0); u16(sub); u16(static_cast<std::uint16_t>(sub + 2)); u16(pr);
  for (const auto c : substitute) u16(c);
  u16(0);
  for (const auto c : print) u16(c);
  u16(0);
  return out;
}
}  // namespace
TEST(NodeInfoMountPoint, VolumeGuidTargetIsADirectoryAndOtherTargetsAreJunctions) {
  RecordProperty("req", "SC-3|K-130");
  // T-054 item 6: both forms share tag 0xA0000003 and differ only by target.
  const std::u16string volume = u"\\??\\Volume{0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1f0}\\";
  const std::u16string junction = u"\\??\\D:\\data\\target";
  const auto parsed_volume = paths::mount_point_target(mount_buffer(volume, u""));
  ASSERT_TRUE(parsed_volume);
  EXPECT_EQ(*parsed_volume, volume);
  EXPECT_TRUE(paths::is_volume_guid_target(*parsed_volume));
  const auto parsed_junction = paths::mount_point_target(mount_buffer(junction, u"D:\\data\\target"));
  ASSERT_TRUE(parsed_junction);
  EXPECT_EQ(*parsed_junction, junction);
  EXPECT_FALSE(paths::is_volume_guid_target(*parsed_junction));
  for (const auto bad : {u"\\??\\Volume{0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1f0}", u"\\??\\Volume{0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1fg}\\",
                         u"\\??\\Volume{0f1e2d3c+4b5a-6978-8796-a5b4c3d2e1f0}\\", u"\\??\\D:\\"})
    EXPECT_FALSE(paths::is_volume_guid_target(bad));
  // Truncated or foreign buffers are not mount-point data.
  auto truncated = mount_buffer(volume, u"");
  truncated.resize(20);
  EXPECT_FALSE(paths::mount_point_target(truncated));
  auto symlink = mount_buffer(volume, u"");
  symlink[0] = std::byte{0x0c};
  EXPECT_FALSE(paths::mount_point_target(symlink));
  EXPECT_FALSE(paths::mount_point_target({}));

  paths::WindowsNodeData mounted{0x410, 0xa0000003, 0, 0};
  mounted.volume_mount_point = true;
  const auto as_volume = paths::classify_windows_node(mounted);
  EXPECT_EQ(as_volume.kind, paths::NodeKind::directory);
  EXPECT_TRUE(as_volume.volume_mount_point);
  mounted.volume_mount_point = false;
  const auto as_junction = paths::classify_windows_node(mounted);
  EXPECT_EQ(as_junction.kind, paths::NodeKind::link);
  EXPECT_FALSE(as_junction.volume_mount_point);
  // The flag alone never turns another tag into a mounted volume.
  paths::WindowsNodeData symlinked{0x410, 0xa000000c, 0, 0};
  symlinked.volume_mount_point = true;
  EXPECT_EQ(paths::classify_windows_node(symlinked).kind, paths::NodeKind::link);
}
TEST(NodeInfoNative, ReadsOnlyMetadataAndReportsMissingNodes) {
  RecordProperty("req", "SC-3|K-130");
  const auto root = fs::path(test_scratch::directory(AM_NODE_INFO_ROOT)) / am::Uuid::v4().to_string();
  fs::create_directories(am::paths::native(root));
  const auto file = root / "metadata.bin";
  {
    std::ofstream out(am::paths::native(file), std::ios::binary);
    out << "hello";
  }
  const auto info = paths::node_info(file);
  ASSERT_TRUE(info);
  EXPECT_EQ(info->kind, paths::NodeKind::file);
  EXPECT_EQ(info->size, 5u);
  EXPECT_TRUE(info->mtime_ns.has_value());
  EXPECT_FALSE(info->cloud_placeholder);
  const auto directory = paths::node_info(root);
  ASSERT_TRUE(directory);
  EXPECT_EQ(directory->kind, paths::NodeKind::directory);
  EXPECT_FALSE(paths::node_info(root / "absent"));
#ifndef _WIN32
  const auto link = root / "link";
  fs::create_symlink(file, link);
  const auto linked = paths::node_info(link);
  ASSERT_TRUE(linked);
  EXPECT_EQ(linked->kind, paths::NodeKind::link);
#endif
}
#if defined(_MSC_VER) && defined(_DEBUG)
// A6-012. Fail the allocation used for FSCTL_GET_REPARSE_POINT on a real junction.
TEST(NodeInfoNative, ReparseBufferAllocationFailureReleasesHandle) {
  RecordProperty("req", "SC-3|K-130");
  const auto root = test_scratch::directory(AM_NODE_INFO_ROOT) / am::Uuid::v4().to_string();
  const auto junction = root / "junction", target = root / "target";
  fs::create_directories(target);
  fs::create_directory(junction);
  auto data = mount_buffer(u"\\??\\" + target.u16string(), target.u16string());
  const auto handle = CreateFileW(junction.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                  FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  ASSERT_NE(handle, INVALID_HANDLE_VALUE);
  DWORD size = 0;
  const auto created = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, data.data(), static_cast<DWORD>(data.size()),
                                       nullptr, 0, &size, nullptr);
  CloseHandle(handle);
  ASSERT_TRUE(created);
  ASSERT_TRUE(paths::node_info(junction));
  DWORD before = 0, after = 0;
  const auto previous = _CrtSetAllocHook([](int kind, void*, size_t bytes, int, long, const unsigned char*, int) {
    // MSVC may round a large vector allocation up to its SIMD alignment.
    return static_cast<int>(kind != _HOOK_ALLOC || bytes < MAXIMUM_REPARSE_DATA_BUFFER_SIZE ||
                            bytes > MAXIMUM_REPARSE_DATA_BUFFER_SIZE + 128);
  });
  // Warm the CRT's failure-reporting path before comparing handle counts.
  (void)paths::node_info(junction);
  const auto counted = GetProcessHandleCount(GetCurrentProcess(), &before);
  auto failed = paths::node_info(junction);
  _CrtSetAllocHook(previous);
  ASSERT_TRUE(counted);
  ASSERT_TRUE(GetProcessHandleCount(GetCurrentProcess(), &after));
  EXPECT_FALSE(failed);
  EXPECT_EQ(after, before);
}
#endif
}  // namespace

// T-080 acceptance: a pinned directory must not be renamable while a checked
// open or an enumeration is in progress (B3-005). An attribute-only handle
// does not record a share mode on NTFS, so the rename would succeed.
TEST(NodeInfoNative, VisitDirectoryPinsTheDirectoryAgainstRename) {
  RecordProperty("req", "ADR-0012|SC-1");
  const auto root = fs::path(test_scratch::directory(AM_NODE_INFO_ROOT)) / am::Uuid::v4().to_string();
  const auto pinned = root / "pinned";
  fs::create_directories(am::paths::native(pinned));
  { std::ofstream out(am::paths::native(pinned / "child.bin"), std::ios::binary); out << "x"; }
  bool visited = false;
  std::error_code renamed;
  const auto result = paths::visit_directory(pinned, [&](const fs::path&) {
    visited = true;
    fs::rename(am::paths::native(pinned), am::paths::native(root / "moved"), renamed);
  });
  ASSERT_TRUE(result);
  EXPECT_TRUE(visited);
#ifdef _WIN32
  EXPECT_TRUE(renamed) << "pinned directory was renamed during enumeration";
  EXPECT_TRUE(fs::exists(am::paths::native(pinned)));
#else
  // POSIX enumerates through the opened descriptor; a rename cannot redirect it.
  (void)renamed;
#endif
  std::error_code ignored;
  fs::remove_all(am::paths::native(root), ignored);
}
