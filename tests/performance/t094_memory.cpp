// Windows Release calibration. Hold live Deflate, CRC and EVP state at a chunk boundary.
#include "am/storage/asset_zip/reader.hpp"
#include <windows.h>
#include <psapi.h>
#include <atomic>
#include <barrier>
#include <cstdio>
#include <thread>

namespace az = am::asset_zip;
PROCESS_MEMORY_COUNTERS_EX counters() {
  PROCESS_MEMORY_COUNTERS_EX p{};
  if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&p), sizeof(p)))
    std::terminate();
  return p;
}

int wmain(int argc, wchar_t** argv) {
  if (argc != 3) return 2;
  const int count = std::stoi(argv[2]);
  auto source = az::file_source(argv[1]);
  if (!source || count < 1 || static_cast<unsigned>(count) > std::thread::hardware_concurrency()) return 2;
  auto zip = az::ZipArchive::open(*source);
  if (!zip || zip->entries().size() != 2 || zip->entries()[1].method != 8) return 2;
  az::ReadBudget budget(UINT64_MAX);
  if (!zip->verify_entry(0, budget, true)) return 2;
  std::atomic<int> samples{};
  PROCESS_MEMORY_COUNTERS_EX sample{};
  std::barrier sync(count, [&]() noexcept { sample = counters(); });
  const auto before = counters();
  auto run = [&] {
    auto result = zip->verify_entry(1, budget, true, [&](const auto&, std::uint64_t done) -> am::Result<void> {
      if (done < 4 * 1024 * 1024) return {};
      ++samples;
      sync.arrive_and_wait();
      return am::Error::make(am::Errc::cancelled, "Sample collected");
    });
    if (result || result.error().code != am::Errc::cancelled) std::terminate();
  };
  std::vector<std::jthread> workers;
  for (int i = 1; i < count; ++i) workers.emplace_back(run);
  run();
  workers.clear();
  if (samples != count) return 1;
  std::printf("%d %zu %zu %zu %zu\n", count, before.PrivateUsage, sample.PrivateUsage,
              before.WorkingSetSize, sample.WorkingSetSize);
}
