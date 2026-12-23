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
#include <regex>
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
  static bool active(const fs::path& marker) {
    const auto path = paths::native(marker);
#ifdef _WIN32
    // The owner has no share flags and its marker disappears when its process exits.
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES || GetLastError() != ERROR_FILE_NOT_FOUND;
#else
    const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return errno != ENOENT;
    const bool inactive = ::flock(fd, LOCK_EX | LOCK_NB) == 0;
    if (inactive) {
      std::array<char, lock_signature.size() + 1> signature{};
      const auto n = ::read(fd, signature.data(), signature.size());
      if (n == static_cast<ssize_t>(lock_signature.size()) &&
          std::string_view(signature.data(), lock_signature.size()) == lock_signature)
        unlink_same_regular(fd, path);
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
  std::error_code error;
  return fs::remove(paths::native(path), error);
#else
  const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return false;
  const bool removed = ::flock(fd, LOCK_EX | LOCK_NB) == 0 && unlink_same_regular(fd, path);
  ::close(fd);
  return removed;
#endif
}
void quota(const LoggingOptions& options) {
  std::error_code error;
  const auto root = fs::weakly_canonical(paths::native(options.directory), error);
  if (error) return;
  const std::regex pattern(R"(^am-[0-9]{8}T[0-9]{6}Z-([0-9]+)(\.[0-9]+)?\.jsonl$)");
  struct Item {
    fs::path path;
    std::uint64_t size;
    std::string name;
    bool own;
    fs::file_time_type modified;
  };
  std::vector<Item> files;
  std::uint64_t total = 0;
  const fs::directory_iterator end;
  fs::directory_iterator cursor(paths::native(root), error);
  for (; !error && cursor != end; cursor.increment(error)) {
    const auto status = cursor->symlink_status(error);
    if (error) {
      error.clear();
      continue;
    }
    if (!fs::is_regular_file(status)) continue;
    const auto encoded = cursor->path().filename().u8string();
    const std::string name(encoded.begin(), encoded.end());
    std::smatch match;
    if (!std::regex_match(name, match, pattern)) continue;
    const auto size = cursor->file_size(error);
    if (error) {
      error.clear();
      continue;
    }
    const auto modified = cursor->last_write_time(error);
    if (error) {
      error.clear();
      continue;
    }
    total = size > (std::numeric_limits<std::uint64_t>::max)() - total ? (std::numeric_limits<std::uint64_t>::max)()
                                                                       : total + size;
    files.push_back({cursor->path(), size, name, match[1].str() == std::to_string(process_id()), modified});
  }
  std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
    return a.modified == b.modified ? a.name < b.name : a.modified < b.modified;
  });
  for (const auto& file : files) {
    if (total <= options.max_total_bytes) break;
    if (file.own) continue;
    const auto checked = fs::weakly_canonical(paths::native(file.path), error);
    if (error || checked.parent_path() != root) {
      error.clear();
      continue;
    }
    const auto status = fs::symlink_status(paths::native(file.path), error);
    if (error || fs::is_symlink(status)) {
      error.clear();
      continue;
    }
    if (options.before_remove && !options.before_remove(checked)) continue;
    const auto family = file.name.substr(0, file.name.find('.')) + ".jsonl.lock";
    if (!LogFamily::active(root / family) && remove_inactive_log(checked)) total -= std::min(total, file.size);
    error.clear();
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
        !options.max_total_bytes || options.flush_interval.count() <= 0 ||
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
