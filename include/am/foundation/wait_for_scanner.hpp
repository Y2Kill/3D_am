#pragma once
#include "am/foundation/result.hpp"
#include <chrono>
#include <filesystem>
#include <thread>

namespace am {
// Antivirus software and indexers briefly open a file that was just written,
// without FILE_SHARE_DELETE. Our own temporary file is worth a short wait: giving
// up at once also defeats its cleanup and leaves the operation unresolved.
enum class ScannerWait { sharing, replace };

template<class Action>
auto wait_for_scanner(ScannerWait policy, Action action) {
#ifdef _WIN32
  constexpr auto limit = std::chrono::seconds(2);  // Bounds the wait only; a longer hold fails as before.
  const auto start = std::chrono::steady_clock::now();
  for (;;) {
    try {
      return action();
    } catch (const Error& e) {
      if (e.code != Errc::locked || std::chrono::steady_clock::now() - start >= limit) throw;
    } catch (const std::filesystem::filesystem_error& e) {
      // Windows reports access denied when a reader holds the replacement target.
      constexpr int sharingViolation = 32, accessDenied = 5;
      const auto code = e.code().value();
      if ((code != sharingViolation && !(policy == ScannerWait::replace && code == accessDenied)) || std::chrono::steady_clock::now() - start >= limit) throw;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
#else
  (void)policy;
  return action();
#endif
}
}  // namespace am
