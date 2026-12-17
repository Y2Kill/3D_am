#pragma once

#ifdef AM_IMPORT_STAGE_PROBES
#include <chrono>
#include <cstdio>
#include <cstdint>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace am::import::probe {
// Emit only fixed stage names and numbers. Never log the plan, paths or user data.
inline void mark(const char* stage) noexcept {
  const auto elapsed = std::chrono::steady_clock::now().time_since_epoch();
  const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
  unsigned long long current = 0, peak = 0;
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS counters{};
  if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) {
    current = counters.WorkingSetSize;
    peak = counters.PeakWorkingSetSize;
  }
#else
  rusage usage{};
  if (getrusage(RUSAGE_SELF, &usage) == 0) peak = static_cast<unsigned long long>(usage.ru_maxrss) * 1024;
  if (auto* file = std::fopen("/proc/self/statm", "r")) {
    unsigned long long pages = 0;
    const auto page_size = sysconf(_SC_PAGESIZE);
    if (std::fscanf(file, "%*s %llu", &pages) == 1 && page_size > 0)
      current = pages * static_cast<unsigned long long>(page_size);
    std::fclose(file);
  }
#endif
  std::fprintf(stderr, "{\"stage\":\"%s\",\"ns\":%lld,\"rss\":%llu,\"peak\":%llu}\n",
               stage, static_cast<long long>(ns), current, peak);
}
}  // namespace am::import::probe
#endif
