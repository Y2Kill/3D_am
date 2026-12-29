#include "am/application/logging.hpp"

#include <spdlog/logger.h>
#include <spdlog/sinks/rotating_file_sink.h>

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <limits>
#include <mutex>
#include <string_view>
#include <system_error>
#include <thread>

#include "am/foundation/paths.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
namespace am::application {
namespace {
namespace fs = std::filesystem;
unsigned long process_id() {
#ifdef _WIN32
  return GetCurrentProcessId();
#else
  return static_cast<unsigned long>(::getpid());
#endif
}
std::string basename(std::time_t time) {
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &time);
#else
  gmtime_r(&time, &tm);
#endif
  char text[32]{};
  std::strftime(text, sizeof(text), "am-%Y%m%dT%H%M%SZ-", &tm);
  return std::string(text) + std::to_string(process_id()) + ".jsonl";
}
#ifndef _WIN32
constexpr std::string_view lock_signature = "am-log-family-v1\n";
bool unlink_same_regular(int fd, const fs::path& path) noexcept {
  struct stat opened{}, named{};
  return ::fstat(fd, &opened) == 0 && S_ISREG(opened.st_mode) && ::lstat(path.c_str(), &named) == 0 &&
         opened.st_dev == named.st_dev && opened.st_ino == named.st_ino && ::unlink(path.c_str()) == 0;
}
#endif
// Rotation closes and renames the current file. Hold a family lock across that interval.
class LogFamily {
 public:
  LogFamily() = default;
  LogFamily(const LogFamily&) = delete;
  LogFamily& operator=(const LogFamily&) = delete;
  bool create(const fs::path& path) {
    path_ = paths::native(path);
#ifdef _WIN32
    handle_ = CreateFileW(path_.c_str(), GENERIC_READ | DELETE, 0, nullptr, CREATE_NEW,
                          FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (handle_ != INVALID_HANDLE_VALUE) return true;
    const auto code = GetLastError();
    if (code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS || code == ERROR_SHARING_VIOLATION) return false;
    throw std::system_error(static_cast<int>(code), std::system_category());
#else
    fd_ = ::open(path_.c_str(), O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd_ < 0) {
      if (errno == EEXIST) return false;
      throw std::system_error(errno, std::generic_category());
    }
    if (::flock(fd_, LOCK_EX | LOCK_NB) != 0) throw std::system_error(errno, std::generic_category());
    if (::write(fd_, lock_signature.data(), lock_signature.size()) != static_cast<ssize_t>(lock_signature.size()))
      throw std::runtime_error("Cannot mark log family ownership");
    return true;
#endif
  }
  ~LogFamily() {
#ifdef _WIN32
    if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
#else
    if (fd_ >= 0) {
      unlink_same_regular(fd_, path_);
      ::close(fd_);
    }
#endif
  }
  static bool active(const fs::path& marker, bool* cleaned = nullptr) {
    const auto path = paths::native(marker);
#ifdef _WIN32
    (void)cleaned;
    // The owner has no share flags and its marker disappears when its process exits.
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES || GetLastError() != ERROR_FILE_NOT_FOUND;
#else
    const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return errno != ENOENT;
    const bool inactive = ::flock(fd, LOCK_EX | LOCK_NB) == 0;
    if (inactive && cleaned) {
      std::array<char, lock_signature.size() + 1> signature{};
      const auto n = ::read(fd, signature.data(), signature.size());
      if (n == static_cast<ssize_t>(lock_signature.size()) &&
          std::string_view(signature.data(), lock_signature.size()) == lock_signature)
        *cleaned = unlink_same_regular(fd, path);
    }
    ::close(fd);
    return !inactive;
#endif
  }
 private:
  fs::path path_;
#ifdef _WIN32
  HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
  int fd_ = -1;
#endif
};
bool remove_inactive_log(const fs::path& path) {
#ifdef _WIN32
  // Check the very handle marked for deletion, even if the directory entry
  // changed after enumeration. Never follow a junction or a symbolic link.
  HANDLE file = CreateFileW(paths::native(path).c_str(), DELETE | FILE_READ_ATTRIBUTES, 0, nullptr, OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  BY_HANDLE_FILE_INFORMATION info{};
  FILE_DISPOSITION_INFO disposition{TRUE};
  const bool removed = GetFileInformationByHandle(file, &info) &&
      !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
      SetFileInformationByHandle(file, FileDispositionInfo, &disposition, sizeof(disposition));
  CloseHandle(file);
  return removed;
#else
  const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return false;
  const bool removed = ::flock(fd, LOCK_EX | LOCK_NB) == 0 && unlink_same_regular(fd, path);
  ::close(fd);
  return removed;
#endif
}
// am-YYYYMMDDThhmmssZ-PID[.rotation].jsonl
std::string_view log_pid(std::string_view name) {
  auto digits = [](std::string_view part) {
    return !part.empty() && part.find_first_not_of("0123456789") == std::string_view::npos;
  };
  if (name.size() < 27 || !name.starts_with("am-") || name[11] != 'T' || name.substr(18, 2) != "Z-" ||
      !name.ends_with(".jsonl") || !digits(name.substr(3, 8)) || !digits(name.substr(12, 6))) return {};
  const auto suffix = name.substr(20, name.size() - 26);
  const auto dot = suffix.find('.');
  if (dot != suffix.npos && !digits(suffix.substr(dot + 1))) return {};
  const auto pid = suffix.substr(0, dot);
  return digits(pid) ? pid : std::string_view{};
}

void quota(const LoggingOptions& options) {
  std::error_code error;
  const auto root = fs::weakly_canonical(paths::native(options.directory), error);
  if (error) return;
  struct Item {
    std::uint64_t size;
    std::string name;
#ifdef _WIN32
    std::uint64_t modified;
#else
    fs::file_time_type modified;
#endif
  };
  std::vector<Item> files;
  const auto own = std::to_string(process_id());
  std::uint64_t total = 0;
  size_t count = 0;
  unsigned budget = options.max_cleanup_files;
  auto collect = [&](std::string_view name, std::uint64_t size, auto modified) {
    const auto pid = log_pid(name);
    if (pid.empty()) return;
    ++count;
    const auto limit = (std::numeric_limits<std::uint64_t>::max)();
    total += std::min(size, limit - total);
    if (pid != own) files.push_back({size, std::string(name), modified});
  };
#ifdef _WIN32
  // The directory record already contains both size and last write time.
  WIN32_FIND_DATAW data{};
  const auto search = FindFirstFileExW(paths::native(root / L"am-*.jsonl").c_str(), FindExInfoBasic, &data,
                                       FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
  if (search == INVALID_HANDLE_VALUE) return;
  const std::unique_ptr<void, decltype(&FindClose)> close(search, &FindClose);
  do {
    if (data.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) continue;
    std::string name;
    for (auto c : data.cFileName) {
      if (!c) break;
      if (c > 127) { name.clear(); break; }
      name.push_back(static_cast<char>(c));
    }
    collect(name, (std::uint64_t(data.nFileSizeHigh) << 32) | data.nFileSizeLow,
            (std::uint64_t(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime);
  } while (FindNextFileW(search, &data));
#else
  for (fs::directory_iterator cursor(root, error), end; !error && cursor != end; cursor.increment(error)) {
    const auto name = cursor->path().filename().native();
    if (!name.starts_with("am-")) continue;
    if (budget && name.ends_with(".jsonl.lock")) {
      auto base = std::string_view(name).substr(0, name.size() - 5);
      if (!log_pid(base).empty() && base.find('.') == base.size() - 6) {
        bool cleaned = false;
        LogFamily::active(cursor->path(), &cleaned);
        if (cleaned) --budget;
      }
      continue;
    }
    if (!fs::is_regular_file(cursor->symlink_status(error)) || error) { error.clear(); continue; }
    const auto size = cursor->file_size(error);
    if (error) { error.clear(); continue; }
    const auto modified = cursor->last_write_time(error);
    if (error) { error.clear(); continue; }
    collect(name, size, modified);
  }
#endif
  auto excess = [&] { return count >= options.max_total_files || total > options.max_total_bytes; };
  if (!excess() || !budget) return;
  // Heapify once, then order only the oldest candidates actually needed.
  auto later = [](const Item& a, const Item& b) {
    return a.modified == b.modified ? a.name > b.name : a.modified > b.modified;
  };
  std::make_heap(files.begin(), files.end(), later);
  while (budget && excess() && !files.empty()) {
    std::pop_heap(files.begin(), files.end(), later);
    auto file = std::move(files.back());
    files.pop_back();
    const auto path = root / file.name;
    if (options.before_remove && !options.before_remove(path)) continue;
    const auto family = file.name.substr(0, file.name.find('.')) + ".jsonl.lock";
    if (LogFamily::active(root / family) || !remove_inactive_log(path)) continue;
    --budget;
    --count;
    total -= std::min(total, file.size);
  }
}
class FileLog final : public log::Sink {
 public:
  LoggingOptions options;
  LogFamily family;
  std::shared_ptr<spdlog::logger> logger;
  std::mutex mutex;
  std::condition_variable changed;
  bool ending = false, failed = false;
  std::uint64_t dropped = 0;
  std::uint64_t failed_flushes = 0;
  std::thread timer;
  explicit FileLog(LoggingOptions value) : options(std::move(value)) {}
  ~FileLog() override {
    {
      const std::lock_guard lock(mutex);
      ending = true;
    }
    changed.notify_all();
    if (timer.joinable()) timer.join();
    try {
      const std::lock_guard lock(mutex);
      if (logger) {
        notice();
        flush_and_report();
      }
    } catch (...) {
    }
  }
  log::Level min_level() const noexcept override { return options.level; }
  bool emit(const log::Record& record) {
    if (options.before_write && !options.before_write()) return false;
    auto encoded = log::serialize(record);
    if (encoded.empty()) return false;
    encoded.pop_back();
    failed = false;
    logger->log(static_cast<spdlog::level::level_enum>(record.level),
                spdlog::string_view_t(encoded.data(), encoded.size()));
    return !failed;
  }
  bool notice() {
    if (!dropped) return true;
    const log::Field field{"count", dropped};
    const log::Record notice{
        log::Level::warning, "logging", "log.dropped", "Log records dropped", std::span(&field, 1), nullptr, {}};
    if (!emit(notice)) return false;
    dropped = 0;
    flush_and_report();
    return true;
  }
  bool flush() noexcept {
    try {
      failed = false;
      if (!options.before_flush || options.before_flush()) {
        logger->flush();
        if (!failed) return true;
      }
    } catch (...) {}
    ++failed_flushes;
    return false;
  }
  void flush_and_report() {
    if (!flush() || !failed_flushes) return;
    const log::Field field{"count", failed_flushes};
    const log::Record record{log::Level::warning, "logging", "log.flush_failed",
                             "Log flush failed", std::span(&field, 1), nullptr, {}};
    if (emit(record) && flush()) failed_flushes = 0;
  }
  void write(const log::Record& record) noexcept override {
    try {
      const std::lock_guard lock(mutex);
      if (!notice() || !emit(record)) ++dropped;
      else if (record.level >= log::Level::warning) flush_and_report();
    } catch (...) {
      try {
        const std::lock_guard lock(mutex);
        ++dropped;
      } catch (...) {
      }
    }
  }
};
}  // namespace
void flush_file_log(const std::shared_ptr<log::Sink>& sink) noexcept {
  if (auto* file = dynamic_cast<FileLog*>(sink.get())) {
    try {
      const std::lock_guard lock(file->mutex);
      file->flush_and_report();
    } catch (...) {}
  }
}

Result<std::shared_ptr<log::Sink>> open_file_log(const LoggingOptions& options) {
  try {
    if (options.directory.empty() || !options.max_file_bytes || !options.max_files_per_process ||
        !options.max_total_bytes || !options.max_total_files || !options.max_cleanup_files || options.flush_interval.count() <= 0 ||
        options.max_file_bytes > (std::numeric_limits<std::size_t>::max)())
      return Error::make(Errc::invalid_argument, "Invalid logging configuration").id("am.log.options_invalid");
    fs::create_directories(paths::native(options.directory));
    quota(options);
    auto time = std::time(nullptr);
    auto name = basename(time);
    auto target = std::make_shared<FileLog>(options);
    while (fs::exists(paths::native(options.directory / name)) ||
           !target->family.create(options.directory / (name + ".lock"))) name = basename(++time);
    const auto native = paths::native(options.directory / name);
    spdlog::file_event_handlers events;
#ifndef _WIN32
    events.after_open = [](const auto&, std::FILE* stream) {
      if (::flock(::fileno(stream), LOCK_SH | LOCK_NB) != 0) throw std::system_error(errno, std::generic_category());
    };
#endif
#ifdef SPDLOG_WCHAR_FILENAMES
    auto file = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
        native.wstring(), static_cast<std::size_t>(options.max_file_bytes), options.max_files_per_process - 1, false, events);
#else
    const auto utf8 = native.u8string();
    auto file = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(std::string(utf8.begin(), utf8.end()),
                                                                       static_cast<std::size_t>(options.max_file_bytes),
                                                                       options.max_files_per_process - 1, false, events);
#endif
    file->set_pattern("%v");
    target->logger = std::make_shared<spdlog::logger>("am-file", file);
    target->logger->set_level(spdlog::level::trace);
    auto* pointer = target.get();
    target->logger->set_error_handler([pointer](const std::string&) { pointer->failed = true; });
    target->timer = std::thread([pointer] {
      std::unique_lock lock(pointer->mutex);
      while (!pointer->changed.wait_for(lock, pointer->options.flush_interval, [&] { return pointer->ending; })) {
        try {
          pointer->flush_and_report();
        } catch (...) {
        }
      }
    });
    log::set_sink(target);
    return std::shared_ptr<log::Sink>(std::move(target));
  } catch (const std::exception& e) {
    return Error::make(Errc::io_error, "File logging unavailable", e.what())
        .with_severity(Severity::warning)
        .id("am.log.open_failed");
  } catch (...) {
    return Error::make(Errc::io_error, "File logging unavailable")
        .with_severity(Severity::warning)
        .id("am.log.open_failed");
  }
}
}  // namespace am::application
