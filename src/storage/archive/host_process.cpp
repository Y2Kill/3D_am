#include "host_process.hpp"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <limits>
#include <mutex>
#include <thread>

#include "am/foundation/paths.hpp"
#ifdef _WIN32
#include <windows.h>
#ifdef AM_ARCHIVE_HOST_PROBES
#include <psapi.h>
#include <cstdio>
#endif
#else
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
extern char** environ;
#endif

namespace am::archive::wire {
namespace {
#ifdef _WIN32
using Pipe = HANDLE;
const Pipe invalid = INVALID_HANDLE_VALUE;
void release(Pipe& h) {
  if (h != invalid && h != nullptr) CloseHandle(h);
  h = invalid;
}
bool read_pipe(Pipe h, void* p, std::size_t n) {
  auto* out = static_cast<char*>(p);
  while (n) {
    DWORD got = 0;
    if (!ReadFile(h, out, static_cast<DWORD>(n), &got, nullptr) || !got) return false;
    out += got;
    n -= got;
  }
  return true;
}
bool write_pipe(Pipe h, const void* p, std::size_t n) {
  auto* in = static_cast<const char*>(p);
  while (n) {
    DWORD got = 0;
    if (!WriteFile(h, in, static_cast<DWORD>(n), &got, nullptr) || !got) return false;
    in += got;
    n -= got;
  }
  return true;
}
#else
using Pipe = int;
constexpr Pipe invalid = -1;
void release(Pipe& h) {
  if (h >= 0) ::close(h);
  h = -1;
}
bool read_pipe(Pipe h, void* p, std::size_t n) {
  auto* out = static_cast<char*>(p);
  while (n) {
    auto got = ::read(h, out, n);
    if (got < 0 && errno == EINTR) continue;
    if (got <= 0) return false;
    out += got;
    n -= static_cast<std::size_t>(got);
  }
  return true;
}
bool write_pipe(Pipe h, const void* p, std::size_t n) {
  // Block SIGPIPE only in this writer; never change the embedding application's
  // signal policy. Consume our pending signal before restoring its mask.
  sigset_t set, old;
  sigemptyset(&set);
  sigaddset(&set, SIGPIPE);
  pthread_sigmask(SIG_BLOCK, &set, &old);
  bool good = true;
  auto* in = static_cast<const char*>(p);
  while (n) {
    auto got = ::write(h, in, n);
    if (got < 0 && errno == EINTR) continue;
    if (got <= 0) {
      good = false;
      break;
    }
    in += got;
    n -= static_cast<std::size_t>(got);
  }
  if (!good && errno == EPIPE && !sigismember(&old, SIGPIPE)) {
    timespec zero{};
    sigtimedwait(&set, nullptr, &zero);
  }
  pthread_sigmask(SIG_SETMASK, &old, nullptr);
  return good;
}
#endif
std::array<std::byte, 8> header(Type type, std::uint32_t size) {
  std::array<std::byte, 8> h{};
  for (unsigned i = 0; i < 4; ++i) {
    h[i] = std::byte((static_cast<std::uint32_t>(type) >> (8 * i)) & 255);
    h[i + 4] = std::byte((size >> (8 * i)) & 255);
  }
  return h;
}
std::uint32_t integer(const std::byte* b) {
  std::uint32_t v = 0;
  for (unsigned i = 0; i < 4; ++i) v |= std::to_integer<std::uint32_t>(b[i]) << (8 * i);
  return v;
}
}  // namespace
struct Process::Impl {
  Pipe input = invalid, output = invalid, diagnostic = invalid;
  Pipe child_input = invalid, child_output = invalid, child_error = invalid;
#ifdef _WIN32
  HANDLE process = nullptr, job = nullptr;
#else
  pid_t pid = -1;
#endif
  HostOptions options;
  std::chrono::steady_clock::time_point deadline;
  auto now() const { return options.clock ? options.clock() : std::chrono::steady_clock::now(); }
  std::mutex mutex;
  std::condition_variable ready;
  std::deque<Frame> frames;
  bool stopped = false, eof = false;
  bool directory_limit = false;
  std::thread reader, logger;
  bool observed = false;
  ~Impl() {
    shutdown();
    if (observed) try { options.on_process_delta(-1); } catch (...) {}
  }
  void stop_child() noexcept {
    {
      std::lock_guard lock(mutex);
      stopped = true;
      ready.notify_all();
    }
#ifdef _WIN32
    if (process) {
      TerminateProcess(process, 1);
      WaitForSingleObject(process, 5000);
#ifdef AM_ARCHIVE_HOST_PROBES
      // The job record closes this PID's measurements, including buffered stderr.
      if (logger.joinable()) logger.join();
      JOBOBJECT_EXTENDED_LIMIT_INFORMATION usage{};
      PROCESS_MEMORY_COUNTERS memory{};
      if (QueryInformationJobObject(job, JobObjectExtendedLimitInformation, &usage, sizeof(usage), nullptr) &&
          GetProcessMemoryInfo(process, &memory, sizeof(memory))) {
        std::fprintf(stderr, "T065 {\"pid\":%lu,\"job\":%zu,\"process\":%zu,\"working_set\":%zu}\n",
                     GetProcessId(process), usage.PeakJobMemoryUsed, usage.PeakProcessMemoryUsed,
                     memory.PeakWorkingSetSize);
        std::fflush(stderr);
      }
#endif
      CloseHandle(process);
      process = nullptr;
    }
    if (job) {
      CloseHandle(job);
      job = nullptr;
    }
#else
    if (pid > 0) {
      kill(-pid, SIGKILL);
      while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {
      }
      pid = -1;
    }
#endif
  }
  void shutdown() noexcept {
    stop_child();
    if (reader.joinable()) reader.join();
    if (logger.joinable()) logger.join();
    frames.clear();
    release(input);
    release(output);
    release(diagnostic);
    release(child_input);
    release(child_output);
    release(child_error);
  }
  void readers() {
    reader = std::thread([this] {
      try {
        for (;;) {
          std::array<std::byte, 8> h{};
          if (!read_pipe(output, h.data(), h.size())) break;
          const auto t = integer(h.data()), size = integer(h.data() + 4);
          if (t < hello || t > error || size > (t == data ? data_limit : control_limit)) break;
          if (t == opened && size > options.limits.max_directory_bytes) {
            std::lock_guard lock(mutex);
            directory_limit = true;
            break;
          }
          Frame frame{static_cast<Type>(t), std::vector<std::byte>(size)};
          if (!read_pipe(output, frame.body.data(), size)) break;
          std::unique_lock lock(mutex);
          ready.wait(lock, [this] { return stopped || frames.size() < 4; });
          if (stopped) break;
          frames.push_back(std::move(frame));
          ready.notify_all();
        }
      } catch (...) {
      }
      std::lock_guard lock(mutex);
      eof = true;
      ready.notify_all();
    });
    logger = std::thread([this] {
      std::array<char, 4096> buffer{};
#if defined(AM_ARCHIVE_HOST_PROBES) || defined(AM_T090)
      std::string pending;
#endif
      for (;;) {
#ifdef _WIN32
        DWORD n = 0;
        if (!ReadFile(diagnostic, buffer.data(), static_cast<DWORD>(buffer.size()), &n, nullptr) || !n) break;
#else
        auto n = ::read(diagnostic, buffer.data(), buffer.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
#endif
#if defined(AM_ARCHIVE_HOST_PROBES) || defined(AM_T090)
        // Pipe reads need not coincide with the host's diagnostic lines.
        for (const char c : std::string_view(buffer.data(), static_cast<std::size_t>(n))) {
          if (c == '\n') {
#ifdef AM_T090
            if (pending.starts_with("T090H ") && pending.find_first_not_of("0123456789 \r", 6) == std::string::npos)
              std::fprintf(stderr, "%s\n", pending.c_str());
#endif
#ifdef AM_ARCHIVE_HOST_PROBES
            if (pending.starts_with("T065 {")) std::fprintf(stderr, "%s\n", pending.c_str());
#endif
            pending.clear();
          } else if (pending.size() < buffer.size()) pending += c;
        }
#endif
        if (options.debug_log) try {
            options.debug_log(std::string_view(buffer.data(), static_cast<std::size_t>(n)));
          } catch (...) {
          }
      }
    });
  }
};
std::filesystem::path host_path() {
#ifdef _WIN32
  std::wstring p(32768, L'\0');
  auto n = GetModuleFileNameW(nullptr, p.data(), static_cast<DWORD>(p.size()));
  if (!n || n == p.size()) return {};
  p.resize(n);
  return std::filesystem::path(p).parent_path() / L"am-archive-host.exe";
#else
  std::array<char, 65536> p{};
  auto n = readlink("/proc/self/exe", p.data(), p.size());
  if (n <= 0 || static_cast<std::size_t>(n) == p.size()) return {};
  return std::filesystem::path(std::string(p.data(), static_cast<std::size_t>(n))).parent_path() / "am-archive-host";
#endif
}
Process::Process(std::unique_ptr<Impl> p) : impl_(std::move(p)) {}
Process::~Process() = default;
Result<std::unique_ptr<Process>> Process::start(const HostOptions& options) {
  try {
    auto p = std::make_unique<Impl>();
    p->options = options;
    const auto now=p->now();
    const auto remaining=std::chrono::steady_clock::time_point::max()-now;
    // Saturate representation only; large valid plan durations must not wrap the native clock.
    p->deadline=options.limits.max_seconds_per_container>=std::chrono::duration_cast<std::chrono::milliseconds>(remaining)?
      std::chrono::steady_clock::time_point::max():now+options.limits.max_seconds_per_container;
    auto exe = options.executable.empty() ? host_path() : std::filesystem::absolute(options.executable);
    std::error_code ec;
    if (exe.empty() || !std::filesystem::is_regular_file(exe, ec))
      return failure(Errc::not_found, "am.archive.host_unavailable");
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    auto& childIn = p->child_input;
    auto& childOut = p->child_output;
    auto& childErr = p->child_error;
    if (!CreatePipe(&childIn, &p->input, &sa, 0) || !CreatePipe(&p->output, &childOut, &sa, 0) ||
        !CreatePipe(&p->diagnostic, &childErr, &sa, 0)) {
      release(childIn);
      release(childOut);
      release(childErr);
      return failure(Errc::resource_exhausted, "am.archive.host_failed");
    }
    SetHandleInformation(p->input, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(p->output, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(p->diagnostic, HANDLE_FLAG_INHERIT, 0);
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<std::byte> attributes(size);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &size)) {
      release(childIn);
      release(childOut);
      release(childErr);
      return failure(Errc::resource_exhausted, "am.archive.host_failed");
    }
    HANDLE inherited[]{childIn, childOut, childErr};
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = childIn;
    startup.StartupInfo.hStdOutput = childOut;
    startup.StartupInfo.hStdError = childErr;
    startup.lpAttributeList = list;
    PROCESS_INFORMATION info{};
    auto cmd = L"\"" + exe.wstring() + L"\" --memory-bytes " + std::to_wstring(options.limits.memory_bytes);
    const bool attrs = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                                 sizeof(inherited), nullptr, nullptr) != 0;
    const bool created = attrs && CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                                 CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
                                                 nullptr, nullptr, &startup.StartupInfo, &info);
    DeleteProcThreadAttributeList(list);
    release(childIn);
    release(childOut);
    release(childErr);
    if (!created) return failure(Errc::io_error, "am.archive.host_unavailable");
    p->process = info.hProcess;
#ifdef AM_T090
    if (t090::current) std::fprintf(stderr, "T090P %lld %lu\n", t090::current->start, info.dwProcessId);
#endif
    p->job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_JOB_MEMORY;
    limit.ProcessMemoryLimit = static_cast<SIZE_T>(options.limits.memory_bytes);
    limit.JobMemoryLimit = limit.ProcessMemoryLimit;
    if (!p->job || !SetInformationJobObject(p->job, JobObjectExtendedLimitInformation, &limit, sizeof(limit)) ||
        !AssignProcessToJobObject(p->job, p->process)) {
      CloseHandle(info.hThread);
      return failure(Errc::resource_exhausted, "am.archive.host_failed");
    }
    ResumeThread(info.hThread);
    CloseHandle(info.hThread);
#else
    int in[2]{-1, -1}, out[2]{-1, -1}, err[2]{-1, -1};
    if (pipe2(in, O_CLOEXEC) || pipe2(out, O_CLOEXEC) || pipe2(err, O_CLOEXEC)) {
      for (auto* pair : {in, out, err})
        for (int i = 0; i < 2; ++i) release(pair[i]);
      return failure(Errc::resource_exhausted, "am.archive.host_failed");
    }
    p->input = in[1];
    p->output = out[0];
    p->diagnostic = err[0];
    p->child_input = in[0];
    p->child_output = out[1];
    p->child_error = err[1];
    auto path = exe.string(), memory = std::to_string(options.limits.memory_bytes);
    posix_spawn_file_actions_t actions;
    auto release_child = [&] {
      release(p->child_input);
      release(p->child_output);
      release(p->child_error);
    };
    if (posix_spawn_file_actions_init(&actions) != 0) {
      release_child();
      return failure(Errc::resource_exhausted, "am.archive.host_failed");
    }
    const bool file_actions = posix_spawn_file_actions_adddup2(&actions, in[0], STDIN_FILENO) == 0 &&
                              posix_spawn_file_actions_adddup2(&actions, out[1], STDOUT_FILENO) == 0 &&
                              posix_spawn_file_actions_adddup2(&actions, err[1], STDERR_FILENO) == 0 &&
                              posix_spawn_file_actions_addclosefrom_np(&actions, 3) == 0;
    posix_spawnattr_t attributes;
    if (posix_spawnattr_init(&attributes) != 0) {
      posix_spawn_file_actions_destroy(&actions);
      release_child();
      return failure(Errc::resource_exhausted, "am.archive.host_failed");
    }
    const bool isolated = file_actions && posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP) == 0 &&
                          posix_spawnattr_setpgroup(&attributes, 0) == 0;
    char* args[]{path.data(), const_cast<char*>("--memory-bytes"), memory.data(), nullptr};
    const auto status = isolated ? posix_spawn(&p->pid, path.c_str(), &actions, &attributes, args, environ) : ENOMEM;
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    release_child();
    if (status != 0) {
      p->pid = -1;
      return failure(Errc::io_error, "am.archive.host_unavailable");
    }
#endif
    p->readers();
    if (options.on_process_delta) {
      options.on_process_delta(1);
      p->observed = true;
    }
    return std::unique_ptr<Process>(new Process(std::move(p)));
  } catch (const std::bad_alloc&) {
    return failure(Errc::resource_exhausted, "am.archive.host_failed");
  } catch (...) {
    return failure(Errc::internal, "am.archive.host_failed");
  }
}
void Process::terminate() noexcept { impl_->shutdown(); }
Result<void> Process::send(Type type, std::string_view text, std::stop_token stop) {
  if (text.size() > control_limit) return failure(Errc::invalid_argument, "am.archive.host_failed");
  std::atomic<bool> finished{false};
  bool ok = false;
  auto h = header(type, static_cast<std::uint32_t>(text.size()));
  std::thread writer([&] {
    ok = write_pipe(impl_->input, h.data(), h.size()) && write_pipe(impl_->input, text.data(), text.size());
    finished = true;
  });
  while (!finished && !stop.stop_requested() && impl_->now() < impl_->deadline)
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  const bool interrupted = !finished;
  if (interrupted) impl_->stop_child();
  writer.join();
  if (interrupted || stop.stop_requested() || impl_->now() >= impl_->deadline) {
    terminate();
    if (stop.stop_requested()) return failure(Errc::cancelled, "am.archive.cancelled");
    return failure(Errc::unsupported, "am.import.limit_exceeded", "max_seconds_per_container");
  }
  if (!ok) return failure(Errc::io_error, "am.archive.host_failed");
  return {};
}
Result<Frame> Process::receive(std::stop_token stop) {
#ifdef AM_T090
  t090::Scope timer(t090::pipe);
#endif
  auto& p = *impl_;
  std::unique_lock lock(p.mutex);
  while (p.frames.empty() && !p.eof && !stop.stop_requested() && p.now() < p.deadline)
    p.ready.wait_for(lock, std::chrono::milliseconds(20));
  if (stop.stop_requested()) {
    lock.unlock();
    auto h = header(cancel, 0);
    std::thread writer([&] { write_pipe(p.input, h.data(), h.size()); });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    p.stop_child();
    writer.join();
    terminate();
    return failure(Errc::cancelled, "am.archive.cancelled");
  }
  if (p.now() >= p.deadline) {
    lock.unlock();
    terminate();
    return failure(Errc::unsupported, "am.import.limit_exceeded", "max_seconds_per_container");
  }
  if (p.directory_limit) {
    lock.unlock();
    terminate();
    return failure(Errc::unsupported, "am.import.limit_exceeded", "max_directory_bytes");
  }
  if (p.frames.empty()) {
    lock.unlock();
    terminate();
    return failure(Errc::io_error, "am.archive.host_failed");
  }
  auto frame = std::move(p.frames.front());
  p.frames.pop_front();
  p.ready.notify_all();
  return frame;
}
}  // namespace am::archive::wire
