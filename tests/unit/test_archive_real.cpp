#include <gtest/gtest.h>

#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <numeric>

#include "am/foundation/paths.hpp"
#include "am/storage/archive/host_client.hpp"
#include "am/storage/asset_zip/sha256.hpp"
namespace {
using namespace am;
namespace fs = std::filesystem;
std::string file_sha(const fs::path& path) {
  auto sha = asset_zip::Sha256::create();
  if (!sha) throw std::runtime_error("SHA allocation failed");
  std::ifstream in(paths::native(path), std::ios::binary);
  if (!in) throw std::runtime_error("Source unavailable");
  std::array<std::byte, 65536> bytes{};
  while (in) {
    in.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
    if (!sha->update(std::span(bytes.data(), static_cast<std::size_t>(in.gcount()))))
      throw std::runtime_error("SHA update failed");
  }
  if (!in.eof()) throw std::runtime_error("Source read failed");
  auto digest = sha->finish();
  if (!digest) throw std::runtime_error("SHA failed");
  std::string out;
  constexpr char hex[] = "0123456789abcdef";
  for (auto b : *digest) {
    auto n = std::to_integer<unsigned>(b);
    out += hex[n >> 4];
    out += hex[n & 15];
  }
  return out;
}
fs::path path(const std::string& p) { return fs::path(std::u8string(p.begin(), p.end())); }
void real(std::string_view id) {
  ::testing::Test::RecordProperty("req", "ADR-0040|K-32|K-37|K-38");
  std::ifstream registry_file(AM_ARCHIVE_REAL_REGISTRY);
  ASSERT_TRUE(registry_file);
  const auto registry = nlohmann::json::parse(registry_file);
  for (const auto& entry : registry.at("entries")) {
    if (entry.at("id").get<std::string>() != id) continue;
    const auto root = path(registry.at("roots").at(entry.at("root").get<std::string>()).get<std::string>());
    if (!root.is_absolute() || !fs::is_directory(root))
      GTEST_SKIP() << "Registered real collection is unavailable; original archives are not copied";
    std::vector<fs::path> volumes;
    std::vector<fs::file_time_type> mtimes;
    for (const auto& volume : entry.at("volumes")) {
      const auto relative = path(volume.at("path").get<std::string>());
      ASSERT_FALSE(relative.is_absolute());
      for (const auto& component : relative) ASSERT_NE(component, "..");
      const auto p = root / relative;
      std::error_code ec;
      auto size = fs::file_size(paths::native(p), ec);
      if (ec) GTEST_SKIP() << "Registered real collection volume is unavailable; originals are not copied";
      if (size != volume.at("size_bytes").get<std::uint64_t>()) GTEST_SKIP() << "Registered source size changed";
      if (file_sha(p) != volume.at("sha256").get<std::string>()) GTEST_SKIP() << "Registered source SHA-256 changed";
      volumes.push_back(p);
      mtimes.push_back(fs::last_write_time(paths::native(p)));
    }
    auto client = archive::ArchiveHostClient::start();
    ASSERT_TRUE(client) << to_log_string(client.error());
    auto opened = client->open(volumes);
    ASSERT_TRUE(opened) << to_log_string(opened.error());
    EXPECT_EQ(opened->entries.size(), entry.at("expected").at("entries").get<std::size_t>());
    std::vector<std::uint32_t> selected;
    std::uint64_t declared = 0, received = 0;
    for (const auto& e : opened->entries)
      if (!e.is_dir) {
        selected.push_back(e.index);
        ASSERT_TRUE(e.size);
        declared += *e.size;
      }
    EXPECT_EQ(selected.size(), entry.at("expected").at("files").get<std::size_t>());
    EXPECT_EQ(declared, entry.at("expected").at("declared_bytes").get<std::uint64_t>());
    auto extracted = client->extract(selected, [&](auto, auto bytes) -> Result<void> {
      received += bytes.size();
      return {};
    });
    ASSERT_TRUE(extracted) << to_log_string(extracted.error());
    EXPECT_TRUE(extracted->success());
    EXPECT_EQ(received, declared);
    for (std::size_t i = 0; i < volumes.size(); ++i)
      EXPECT_EQ(fs::last_write_time(paths::native(volumes[i])), mtimes[i]);
    ::testing::Test::RecordProperty("unpacked_bytes", std::to_string(received));
    std::cout << "H-6 " << id << ": entries=" << opened->entries.size() << " files=" << selected.size()
              << " bytes=" << received << " used_volumes=" << opened->used_volumes << '\n';
    return;
  }
  FAIL() << "Missing H-6 registry entry";
}
TEST(ArchiveReal, Rar5ElevenVolumes) { real("s1-rar5-eleven-volumes"); }
TEST(ArchiveReal, Rar5StoredZipTail) { real("s1-rar5-zip-tail"); }
TEST(ArchiveReal, SevenZipSplit) { real("s1-sevenzip-split"); }
TEST(ArchiveReal, Rar4) { real("s1-rar4"); }
}  // namespace
