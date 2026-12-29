#pragma once
// Test-only ownership. This header is also usable by non-GTest child helpers.
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
// Toolhelp declarations require the Win32 types first.
// clang-format off
#include <windows.h>
#include <tlhelp32.h>
// clang-format on
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace test_scratch {
namespace fs = std::filesystem;
inline fs::path project() {
#ifdef AM_TEST_SCRATCH_PROJECT
  return fs::path(AM_TEST_SCRATCH_PROJECT).lexically_normal();
#else
  return fs::absolute(fs::path(__FILE__).parent_path().parent_path().parent_path()).lexically_normal();
#endif
}
inline fs::path native(const fs::path& path) {
#ifdef _WIN32
  auto value = fs::absolute(path).lexically_normal().wstring();
  if (value.starts_with(L"\\\\?\\")) return value;
  if (value.starts_with(L"\\\\")) return L"\\\\?\\UNC\\" + value.substr(2);
  return L"\\\\?\\" + value;
#else
  return path;
#endif
}
inline bool link(const fs::path& path, const fs::file_status& status) {
#ifdef _WIN32
  (void)status;
  const auto attributes = GetFileAttributesW(native(path).c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
  (void)path;
  return fs::is_symlink(status);
#endif
}
inline bool below(const fs::path& path, const fs::path& parent) {
  auto relative = path.lexically_relative(parent);
  return !relative.empty() && relative != "." && !relative.is_absolute() && *relative.begin() != "..";
}
inline fs::path checked(fs::path path) {
  path = fs::absolute(path).lexically_normal();
  const auto home = project();
  if (!below(path, home / ".cache") && !below(path, home / "build"))
    throw std::runtime_error("Scratch path escaped project work roots");
  for (auto parent = path.parent_path(); parent != home; parent = parent.parent_path()) {
    std::error_code error;
    const auto status = fs::symlink_status(native(parent), error);
    if (!error && link(parent, status)) throw std::runtime_error("Scratch ancestor is a link or reparse point");
    if (error && error != std::errc::no_such_file_or_directory)
      throw fs::filesystem_error("Scratch ancestor", parent, error);
  }
  return path;
}
inline void remove_tree(const fs::path& path) {
  std::error_code error;
  const auto status = fs::symlink_status(native(path), error);
  if (error == std::errc::no_such_file_or_directory || status.type() == fs::file_type::not_found) return;
  if (error) throw fs::filesystem_error("Scratch status", path, error);
  if (link(path, status)) {
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(native(path).c_str());
    const bool removed = attributes & FILE_ATTRIBUTE_DIRECTORY ? RemoveDirectoryW(native(path).c_str()) != 0
                                                               : DeleteFileW(native(path).c_str()) != 0;
    if (!removed)
      throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Remove scratch link");
#else
    fs::remove(path);
#endif
    return;
  }
  fs::permissions(native(path), fs::is_directory(status) ? fs::perms::owner_all : fs::perms::owner_write,
                  fs::perm_options::add);
  if (fs::is_directory(status)) {
    std::vector<fs::path> children;
    for (const auto& item : fs::directory_iterator(native(path))) children.push_back(item.path());
    for (const auto& child : children) remove_tree(child);
  }
  fs::remove(native(path));
}
inline void cleanup(const fs::path& path, bool success) noexcept {
  if (!success) {
    std::cerr << "Retained test scratch: " << path.generic_string() << '\n';
    return;
  }
  try {
    remove_tree(checked(path));
  } catch (const std::exception& error) {
    std::cerr << "Scratch cleanup failed: " << path.generic_string() << ": " << error.what() << '\n';
  }
}
inline std::string nonce() {
  static std::atomic<unsigned long long> sequence{0};
  std::random_device random;
  std::ostringstream out;
  out << std::hex << random() << random() << random() << ++sequence;
  return out.str();
}
inline std::string environment(const char* name) {
#ifdef _WIN32
  const auto key = fs::path(name).wstring();
  const auto count = GetEnvironmentVariableW(key.c_str(), nullptr, 0);
  if (!count) return {};
  std::wstring value(count, L'\0');
  const auto length = GetEnvironmentVariableW(key.c_str(), value.data(), count);
  if (!length || length >= count) return {};
  const auto bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(length), nullptr,
                                         0, nullptr, nullptr);
  if (!bytes) throw std::runtime_error("Invalid scratch environment Unicode");
  std::string result(static_cast<std::size_t>(bytes), '\0');
  if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(length), result.data(), bytes,
                          nullptr, nullptr) != bytes)
    throw std::runtime_error("Cannot read scratch environment");
  return result;
#else
  const auto* value = std::getenv(name);
  return value ? value : "";
#endif
}
inline fs::path base(const fs::path& usual) {
  if (const auto value = environment("AM_TEST_SCRATCH_PARENT"); !value.empty())
    return checked(fs::path(std::u8string(value.begin(), value.end())));
  return usual;
}
struct Owned {
  fs::path path;
  std::vector<fs::path> parents;
};
struct Owner {
  unsigned long long pid = 0;
  std::string birth;
  friend bool operator==(const Owner&, const Owner&) = default;
};
inline std::string platform() {
#ifdef _WIN32
  return "Windows";
#else
  return "Linux";
#endif
}
inline unsigned long long current_pid() {
#ifdef _WIN32
  return GetCurrentProcessId();
#else
  return static_cast<unsigned long long>(getpid());
#endif
}
inline std::string process_birth(unsigned long long pid) {
#ifdef _WIN32
  const auto handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
  if (!handle) return GetLastError() == ERROR_INVALID_PARAMETER ? "dead" : "unknown";
  DWORD code = 0;
  FILETIME creation{}, exit{}, kernel{}, user{};
  const bool alive = GetExitCodeProcess(handle, &code) && code == STILL_ACTIVE;
  const bool known = GetProcessTimes(handle, &creation, &exit, &kernel, &user) != 0;
  CloseHandle(handle);
  if (!alive) return "dead";
  return known
             ? std::to_string((static_cast<unsigned long long>(creation.dwHighDateTime) << 32) | creation.dwLowDateTime)
             : "unknown";
#else
  std::ifstream input("/proc/" + std::to_string(pid) + "/stat");
  std::string text;
  if (!std::getline(input, text)) return fs::exists("/proc/" + std::to_string(pid)) ? "unknown" : "dead";
  const auto end = text.rfind(')');
  if (end == std::string::npos) return "unknown";
  std::istringstream fields(text.substr(end + 2));
  std::string field;
  for (unsigned i = 0; i <= 19; ++i)
    if (!(fields >> field)) return "unknown";
  std::ifstream boot("/proc/sys/kernel/random/boot_id");
  std::string id;
  if (!std::getline(boot, id)) return "unknown";
  return id + ":" + field;
#endif
}
inline bool alive(const Owner& owner) {
  const auto actual = process_birth(owner.pid);
  return actual != "dead" && (actual == "unknown" || owner.birth == "unknown" || actual == owner.birth);
}
inline Owner run_owner() {
  if (const auto supplied = environment("AM_TEST_SCRATCH_OWNER"); !supplied.empty()) {
    std::istringstream input(supplied);
    Owner result;
    if (input >> result.pid >> result.birth) return result;
  }
  auto pid = current_pid();
#ifdef _WIN32
  const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot != INVALID_HANDLE_VALUE) {
    struct Item {
      DWORD pid, parent;
      std::wstring name;
    };
    std::vector<Item> processes;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) do {
        processes.push_back({entry.th32ProcessID, entry.th32ParentProcessID, entry.szExeFile});
      } while (Process32NextW(snapshot, &entry));
    CloseHandle(snapshot);
    for (unsigned depth = 0; depth < 64; ++depth) {
      const auto found =
          std::find_if(processes.begin(), processes.end(), [pid](const auto& item) { return item.pid == pid; });
      if (found == processes.end()) break;
      if (_wcsicmp(found->name.c_str(), L"ctest.exe") == 0) return {pid, process_birth(pid)};
      if (!found->parent || found->parent == pid) break;
      pid = found->parent;
    }
  }
#else
  for (unsigned depth = 0; pid > 1 && depth < 64; ++depth) {
    std::ifstream input("/proc/" + std::to_string(pid) + "/stat");
    std::string text;
    if (!std::getline(input, text)) break;
    const auto begin = text.find('('), end = text.rfind(')');
    if (end == std::string::npos || begin == std::string::npos) break;
    if (text.substr(begin + 1, end - begin - 1) == "ctest") return {pid, process_birth(pid)};
    std::istringstream fields(text.substr(end + 2));
    std::string state;
    unsigned long long parent = 0;
    if (!(fields >> state >> parent) || parent == pid) break;
    pid = parent;
  }
#endif
  pid = current_pid();
  return {pid, process_birth(pid)};
}
struct Artifact {
  fs::path path;
  std::string producer;
  Owner owner;
  bool created_base = false;
};
inline std::string key(std::string_view producer) {
  unsigned long long hash = 14695981039346656037ULL;
  for (const unsigned char value : platform() + ":" + std::string(producer)) hash = (hash ^ value) * 1099511628211ULL;
  std::ostringstream out;
  out << "artifact-" << std::hex << std::setfill('0') << std::setw(16) << hash << '-';
  return out.str();
}
inline void state(const Artifact& artifact, std::string_view value) {
  std::ofstream out(native(artifact.path / ".t047-artifact"), std::ios::binary | std::ios::trunc);
  out << "am-test-artifact-v1\n"
      << platform() << '\n'
      << artifact.producer << '\n'
      << artifact.owner.pid << '\n'
      << artifact.owner.birth << '\n'
      << value << '\n'
      << (artifact.created_base ? "1" : "0") << '\n';
  out.close();
  if (!out) throw std::runtime_error("Cannot write test artifact ownership");
}
inline bool claim_artifact(const fs::path& path) {
  const auto marker = path / ".t047-consuming";
#ifdef _WIN32
  const auto handle = CreateFileW(native(marker).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    if (GetLastError() == ERROR_FILE_EXISTS || GetLastError() == ERROR_ALREADY_EXISTS) return false;
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Claim test artifact");
  }
  CloseHandle(handle);
#else
  const auto descriptor = ::open(marker.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
  if (descriptor < 0) {
    if (errno == EEXIST) return false;
    throw std::system_error(errno, std::generic_category(), "Claim test artifact");
  }
  ::close(descriptor);
#endif
  return true;
}
inline Artifact create_artifact(fs::path root, const std::string& producer) {
  root = checked(root);
  std::error_code root_error;
  const auto root_status = fs::symlink_status(native(root), root_error);
  if (!root_error && link(root, root_status)) throw std::runtime_error("Artifact root is a link or reparse point");
  if (root_error && root_error != std::errc::no_such_file_or_directory) throw fs::filesystem_error("Artifact root", root, root_error);
  const bool made = fs::create_directories(native(root));
  const auto prefix = key(producer);
  for (const auto& entry : fs::directory_iterator(native(root))) {
    if (!entry.path().filename().string().starts_with(prefix)) continue;
    const auto candidate = root / entry.path().filename();
    std::error_code error;
    const auto status = fs::symlink_status(native(candidate), error);
    if (error || !fs::is_directory(status) || link(candidate, status)) continue;
    const auto marker = candidate / ".t047-artifact";
    const auto marker_status = fs::symlink_status(native(marker), error);
    if (error || !fs::is_regular_file(marker_status) || link(marker, marker_status)) continue;
    std::ifstream in(native(marker), std::ios::binary);
    std::array<std::string, 7> fields;
    for (auto& field : fields) std::getline(in, field);
    if (!in || fields[0] != "am-test-artifact-v1" || fields[1] != platform() || fields[2] != producer ||
        (fields[5] != "ready" && fields[5] != "checked"))
      continue;
    Owner owner;
    try {
      owner = {std::stoull(fields[3]), fields[4]};
    } catch (...) {
      continue;
    }
    in.close();  // Windows cannot delete the marker while this reader owns it.
    if (!alive(owner)) {
      try {
        if (claim_artifact(candidate)) {
          cleanup(candidate, true);
          // A failed deletion remains eligible for the next producer's retry.
          fs::remove(native(candidate / ".t047-consuming"), error);
        }
      } catch (const std::exception& failure) {
        std::cerr << "Scratch cleanup failed: " << candidate.generic_string() << ": " << failure.what() << '\n';
      }
    }
  }
  Artifact result{{}, producer, run_owner(), made};
  do {
    result.path = root / (prefix + nonce());
  } while (!fs::create_directory(native(result.path)));
  state(result, "preparing");
  return result;
}
struct Registry {
  std::mutex mutex;
  std::vector<Owned> paths;
  std::vector<Artifact> artifacts;
  std::map<fs::path, fs::path> roots;
  std::string producer;
};
inline Registry& registry() {
  static Registry instance;
  return instance;
}
inline fs::path directory(const fs::path& root) {
  auto& entries = registry();
  std::lock_guard lock(entries.mutex);
  const auto original = fs::absolute(root).lexically_normal();
  if (const auto found = entries.roots.find(original); found != entries.roots.end()) return found->second;
  const auto parent = checked(base(original));
  fs::create_directories(native(parent));
  fs::path path;
  do {
    path = checked(parent / ("scratch-" + nonce()));
  } while (!fs::create_directory(native(path)));
  if (environment("AM_TEST_SCRATCH_PARENT").empty()) {
    Owned owned{path, {}};
    entries.paths.push_back(std::move(owned));
  }
  entries.roots.emplace(original, path);
  return path;
}
inline fs::path track(fs::path path) {
  path = checked(path);
  // A Python oracle owns this subtree until it has checked the child's result.
  if (const auto parent = environment("AM_TEST_SCRATCH_PARENT");
      !parent.empty() && below(path, checked(fs::path(std::u8string(parent.begin(), parent.end())))))
    return path;
  Owned owned{path, {}};
  auto& entries = registry();
  std::lock_guard lock(entries.mutex);
  entries.paths.push_back(std::move(owned));
  return path;
}
inline fs::path artifact(const fs::path& root) {
  auto& entries = registry();
  std::lock_guard lock(entries.mutex);
  for (const auto& item : entries.artifacts)
    if (item.path.parent_path() == fs::absolute(root).lexically_normal()) return item.path;
  auto item = create_artifact(root, entries.producer);
  const auto path = item.path;
  entries.artifacts.push_back(std::move(item));
  return path;
}
inline void finish(bool success) noexcept {
  auto& entries = registry();
  std::lock_guard lock(entries.mutex);
  for (const auto& item : entries.artifacts) {
    try {
      state(item, success ? "ready" : "failed");
    } catch (const std::exception& error) {
      std::cerr << "Artifact ownership failed: " << error.what() << '\n';
    }
    if (!success) cleanup(item.path, false);
  }
  entries.artifacts.clear();
  for (auto it = entries.paths.rbegin(); it != entries.paths.rend(); ++it) {
    cleanup(it->path, success);
    if (success)
      for (const auto& parent : it->parents) {
        std::error_code error;
        fs::remove(native(parent), error);
      }
  }
  entries.paths.clear();
  entries.roots.clear();
}
}  // namespace test_scratch
