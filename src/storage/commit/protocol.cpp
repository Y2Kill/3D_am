#include "am/foundation/log.hpp"
#include "am/storage/commit/protocol.hpp"
#include "metadata.hpp"
#include "am/storage/asset_zip/probe.hpp"
#include "am/storage/fs/publish.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <mutex>
#include <set>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace am::commit {
namespace {
using U64 = std::uint64_t;
using Path = std::filesystem::path;
Error error(Errc c, std::string_view id, std::string detail) {
  auto result = Error::make(c, "ZIP commit operation failed", std::move(detail)).in("storage.commit").op("zip.commit").id(std::string(id));
  if (c == Errc::insufficient_space) result.actions = {ErrorAction::free_space,ErrorAction::abort};
  return result;
}
[[noreturn]] void fail(Errc c, std::string_view id, std::string detail) { throw error(c, id, std::move(detail)); }
Error oom() { return error(Errc::resource_exhausted, "am.commit.out_of_memory", "Allocation failed"); }
Error io(std::string detail) { return error(Errc::io_error, "am.commit.io_error", std::move(detail)); }
void log_aborted(std::string_view op_id, bool changed, Errc code, std::string_view detail) noexcept {
  if (changed || !log::enabled(log::Level::warning)) return;
  try {
    auto cause = error(code, code == Errc::resource_exhausted ? "am.commit.out_of_memory" : "am.commit.io_error",
                       std::string(detail));
    log::write(log::Level::warning, "storage.commit", "commit.aborted", "Commit aborted",
               {{"op_id", std::string(op_id)}}, &cause);
  } catch (...) {
  }
}
Error base_changed() { return error(Errc::conflict, "am.commit.base_changed", "Target no longer matches the expected file"); }
template<class T> T take(Result<T> result) { if (!result) throw result.error(); return std::move(result).value(); }
void take(Result<void> result) { if (!result) throw result.error(); }
void hit(const FaultHooks& hooks, FaultPoint point) { if (hooks.point) take(hooks.point(point)); }
bool uuid4(std::string_view id) { auto value = Uuid::parse_canonical(id); return value && value->version() == 4; }
bool component_equal(const Path& a, const Path& b) {
#ifdef _WIN32
  auto x = a.wstring(), y = b.wstring();
  return CompareStringOrdinal(x.c_str(), static_cast<int>(x.size()), y.c_str(), static_cast<int>(y.size()), TRUE) == CSTR_EQUAL;
#else
  return a == b;
#endif
}
bool inside(const Path& root, const Path& p) {
  auto a = root.begin(), b = p.begin();
  for (; a != root.end(); ++a, ++b) if (b == p.end() || !component_equal(*a, *b)) return false;
  return b != p.end();
}
Path normalized(const Path& p) {
  auto result = std::filesystem::weakly_canonical(std::filesystem::absolute(p));
#ifdef _WIN32
  auto value = result.wstring();
  if (value.starts_with(L"\\\\?\\UNC\\")) result = Path(L"\\\\" + value.substr(8));
  else if (value.starts_with(L"\\\\?\\")) result = Path(value.substr(4));
#endif
  return result;
}
struct PathLess {
  bool operator()(const Path& a, const Path& b) const {
#ifdef _WIN32
    const auto& x = a.native(); const auto& y = b.native();
    return CompareStringOrdinal(x.c_str(), static_cast<int>(x.size()), y.c_str(), static_cast<int>(y.size()), TRUE) == CSTR_LESS_THAN;
#else
    return a < b;
#endif
  }
};
struct Layout { Path root, target, temp_dir, temp; };
void sync_directory(const Path& directory, const FaultHooks& hooks, bool shard_may_be_gone = false) {
  (void)shard_may_be_gone;
#ifdef _WIN32
  (void)directory;
  (void)hooks;
#else
  if (hooks.before_directory_sync) take(hooks.before_directory_sync(directory));
  const int fd = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  // Another completed trash operation may have removed our now-empty source directory.
  if (fd < 0 && errno == ENOENT && shard_may_be_gone) return sync_directory(directory.parent_path(), hooks);
  if (fd < 0) throw io("Open directory for fsync failed: " + directory.string());
  int status;
  do { status = ::fsync(fd); } while (status < 0 && errno == EINTR);
  ::close(fd);
  if (status < 0) throw io("Directory fsync failed: " + directory.string());
#endif
}
void ensure_directory(const Path& root, const Path& directory, const FaultHooks& hooks) {
  std::filesystem::create_directories(am::paths::native(directory));
#ifndef _WIN32
  // A preceding attempt may have made the directory but failed to flush its parent.
  for (auto p = directory; inside(root, p); p = p.parent_path()) sync_directory(p.parent_path(), hooks);
#else
  (void)root;
  (void)hooks;
#endif
}
void sync_directories(const Path& source_dir, const Path& target_dir, const FaultHooks& hooks,
                      bool source_shard = false) {
  sync_directory(target_dir, hooks);
  if (!component_equal(source_dir, target_dir)) sync_directory(source_dir, hooks, source_shard);
}
Layout layout(const Path& root, const Path& target, std::string_view asset, std::string_view op, const FaultHooks& hooks) {
  if (!uuid4(asset) || !uuid4(op)) fail(Errc::invalid_argument, "am.commit.invalid_path", "AssetID and OpID must be canonical UUIDv4");
  Layout paths; paths.root = normalized(root); paths.target = normalized(target.is_absolute() ? target : paths.root / target);
  paths.temp_dir = normalized(paths.root / ".am/.am-tmp");
  if (!inside(paths.root, paths.target) || !inside(paths.root, paths.temp_dir) || paths.target == paths.temp_dir)
    fail(Errc::invalid_argument, "am.commit.invalid_path", "Target or temporary directory is outside library");
  paths.temp = paths.temp_dir / (std::string(asset) + "." + std::string(op) + ".zip");
  if (component_equal(paths.temp, paths.target)) fail(Errc::invalid_argument, "am.commit.invalid_path", "Target equals temporary file");
  ensure_directory(paths.root, paths.temp_dir, hooks);
  ensure_directory(paths.root, paths.target.parent_path(), hooks);
#ifdef _WIN32
  auto volume = [](const Path& path) {
    std::array<wchar_t, 32768> out{};
    if (!GetVolumePathNameW(am::paths::native(path).c_str(), out.data(), static_cast<DWORD>(out.size()))) throw io("GetVolumePathNameW error=" + std::to_string(GetLastError()));
    std::array<wchar_t, 32768> name{};
    if (!GetVolumeNameForVolumeMountPointW(out.data(), name.data(), static_cast<DWORD>(name.size()))) throw io("GetVolumeNameForVolumeMountPointW error=" + std::to_string(GetLastError()));
    return std::wstring(name.data());
  };
  if (volume(paths.target.parent_path()) != volume(paths.temp_dir)) fail(Errc::invalid_argument, "am.commit.invalid_path", "Target and temporary directory are on different volumes");
#else
  struct stat a{}, b{};
  if (::stat(paths.target.parent_path().c_str(), &a) || ::stat(paths.temp_dir.c_str(), &b)) throw io("stat volume failed");
  if (a.st_dev != b.st_dev) fail(Errc::invalid_argument, "am.commit.invalid_path", "Target and temporary directory are on different volumes");
#endif
  return paths;
}
bool file_exists(const Path& p) { return std::filesystem::exists(am::paths::native(p)); }
void remove_file(const Path& p) { std::filesystem::remove(am::paths::native(p)); }
// Antivirus software and indexers briefly open a file that was just written,
// without FILE_SHARE_DELETE. Our own temporary file is worth a short wait: giving
// up at once also defeats its cleanup and leaves the operation unresolved.
template<class Action>
auto wait_for_scanner(Action action) {
#ifdef _WIN32
  constexpr auto limit = std::chrono::seconds(2);  // Bounds the wait only; a longer hold fails as before.
  const auto start = std::chrono::steady_clock::now();
  for (;;) {
    try {
      return action();
    } catch (const Error& e) {
      if (e.code != Errc::locked || std::chrono::steady_clock::now() - start >= limit) throw;
    } catch (const std::filesystem::filesystem_error& e) {
      if (e.code().value() != ERROR_SHARING_VIOLATION || std::chrono::steady_clock::now() - start >= limit) throw;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
#else
  return action();
#endif
}
std::string hex(const asset_zip::Sha256Digest& value) {
  constexpr char digits[] = "0123456789abcdef"; std::string out;
  for (auto byte : value) { auto v = std::to_integer<unsigned>(byte); out += digits[v >> 4]; out += digits[v & 15]; } return out;
}
class NativeFile final : public asset_zip::RandomAccessSource {
 public:
  Path path;
  U64 length = 0;
  std::array<U64,2> identity{};
  std::int64_t mtime_ns = 0;
  mutable std::mutex mutex;
#ifdef _WIN32
  HANDLE handle = INVALID_HANDLE_VALUE;
  ~NativeFile() override { close(); }
  void close() { if (handle != INVALID_HANDLE_VALUE) { CloseHandle(handle); handle = INVALID_HANDLE_VALUE; } }
#else
  int handle = -1;
  ~NativeFile() override { close(); }
  void close() { if (handle != -1) { ::close(handle); handle = -1; } }
#endif
  static std::shared_ptr<NativeFile> open(const Path& path, bool deletion = false, bool exclusive = false) {
    auto file = std::make_shared<NativeFile>(); file->path = path;
#ifdef _WIN32
    file->handle = CreateFileW(am::paths::native(path).c_str(), GENERIC_READ | (deletion ? DELETE : 0), exclusive ? 0 : FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, nullptr);
    if (file->handle == INVALID_HANDLE_VALUE) {
      auto code = GetLastError();
      throw error(code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND ? Errc::not_found : code == ERROR_SHARING_VIOLATION ? Errc::locked : Errc::io_error,
          "am.commit.io_error", "CreateFileW error=" + std::to_string(code));
    }
    LARGE_INTEGER size{}; FILE_BASIC_INFO basic{};
    if (!GetFileSizeEx(file->handle, &size) || size.QuadPart < 0 || !GetFileInformationByHandleEx(file->handle, FileBasicInfo, &basic, sizeof(basic))) throw io("File information query failed");
    file->length = static_cast<U64>(size.QuadPart);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file->handle,&info)) throw io("GetFileInformationByHandle failed");
    file->identity = {info.dwVolumeSerialNumber, (U64(info.nFileIndexHigh) << 32) | info.nFileIndexLow};
    constexpr auto epoch = 116444736000000000LL;
    const auto ticks = basic.LastWriteTime.QuadPart - epoch;
    if (ticks > INT64_MAX / 100 || ticks < INT64_MIN / 100) throw io("File timestamp exceeds nanosecond representation");
    file->mtime_ns = ticks * 100;
#else
    (void)deletion;
    file->handle = ::open(path.c_str(), O_RDONLY);
    if (file->handle < 0) throw error(errno == ENOENT ? Errc::not_found : Errc::io_error, "am.commit.io_error", "open error=" + std::to_string(errno));
    if (exclusive && ::flock(file->handle, LOCK_EX | LOCK_NB)) throw error(Errc::locked, "am.commit.io_error", "File is busy");
    struct stat info{}; if (::fstat(file->handle, &info)) throw io("fstat failed"); file->length = static_cast<U64>(info.st_size);
    file->identity = {static_cast<U64>(info.st_dev), static_cast<U64>(info.st_ino)};
    file->mtime_ns = static_cast<std::int64_t>(info.st_mtim.tv_sec) * 1000000000 + info.st_mtim.tv_nsec;
#endif
    return file;
  }
  U64 size() const noexcept override { return length; }
  Result<std::size_t> read_at(U64 offset, std::span<std::byte> bytes) const override {
    try {
      std::lock_guard lock(mutex); if (offset >= length || bytes.empty()) return std::size_t{0};
      const auto n = static_cast<std::size_t>(std::min<U64>({length - offset, bytes.size(), 0xffffffffULL}));
#ifdef _WIN32
      LARGE_INTEGER position{}; position.QuadPart = static_cast<LONGLONG>(offset);
      if (!SetFilePointerEx(handle, position, nullptr, FILE_BEGIN)) throw io("SetFilePointerEx failed");
      DWORD count = 0; if (!ReadFile(handle, bytes.data(), static_cast<DWORD>(n), &count, nullptr)) throw io("ReadFile failed"); return static_cast<std::size_t>(count);
#else
      const auto count = ::pread(handle, bytes.data(), n, static_cast<off_t>(offset)); if (count < 0) throw io("pread failed"); return static_cast<std::size_t>(count);
#endif
    } catch (const Error& e) { return e; } catch (const std::bad_alloc&) { return oom(); } catch (const std::exception& e) { return io(e.what()); }
  }
};
std::string file_hash(const std::shared_ptr<NativeFile>& source, std::stop_token stop = {}) {
  auto hash = take(asset_zip::Sha256::create()); std::array<std::byte, 65536> buffer{};
  for (U64 offset = 0; offset < source->size();) {
    if (stop.stop_requested()) throw asset_zip::detail::MetadataEdit::cancelled();
    auto n = take(source->read_at(offset, buffer)); if (!n) throw io("Unexpected EOF while hashing file");
    take(hash.update(std::span(buffer).first(n))); offset += n;
  }
  return hex(take(hash.finish()));
}
std::string manifest_hash(const std::shared_ptr<NativeFile>& source, asset_zip::ReadBudget& budget, const asset_zip::ZipLimits& limits) {
  auto archive = take(asset_zip::ZipArchive::open(source, limits));
  auto item = std::find_if(archive.entries().begin(), archive.entries().end(), [](const auto& e) { return e.raw_name == "manifest.json"; });
  if (item == archive.entries().end()) fail(Errc::corrupt_data, "am.commit.verification_failed", "Root manifest.json is missing");
  return hex(*take(archive.verify_entry(item->index, budget, true)).sha256);
}
bool matches_base(const Path& target, const std::optional<db::BaseSnapshot>& base, asset_zip::ReadBudget& budget, const asset_zip::ZipLimits& limits) {
  if (!base) return !file_exists(target);
  if (!file_exists(target)) return false;
  auto source = NativeFile::open(target);
  if (source->size() != base->size || source->mtime_ns != base->mtime_ns) return false;
  if (base->file_sha256) return file_hash(source) == *base->file_sha256;
  return manifest_hash(source, budget, limits) == base->manifest_sha256;
}
bool identical(const std::shared_ptr<NativeFile>& source, const db::NewFileEvidence& expected) {
  return source->size() == expected.size && file_hash(source) == expected.file_sha256;
}
Path preserved_path(const Path& root, const db::PendingOperation& row) {
  const auto directory = normalized(root / ".am/damaged");
  if (!inside(normalized(root), directory))
    fail(Errc::invalid_argument, "am.commit.invalid_path", "Preservation directory is outside library");
  return directory / (row.asset_id + "." + row.op_id + ".zip");
}
bool matches_file_base(const Path& path, const db::BaseSnapshot& base) {
  if (!file_exists(path)) return false;
  auto source = NativeFile::open(path);
  return source->size() == base.size && base.file_sha256 && file_hash(source) == *base.file_sha256;
}
void cleanup_preserved(const Path& root, const db::PendingOperation& row, const FaultHooks& hooks) {
  if (!row.base || !row.base->file_sha256) return;
  const auto saved = preserved_path(root, row);
  const auto partial = Path(saved.native() + Path(".partial").native());
  if (file_exists(partial)) remove_file(partial);
  // Never discard the last surviving damaged bytes after an external change.
  if (file_exists(saved) && matches_file_base(row.target_path, *row.base)) remove_file(saved);
  if (file_exists(saved.parent_path())) {
    sync_directory(saved.parent_path(), hooks);
    sync_directory(saved.parent_path().parent_path(), hooks);
  }
}
std::string preserve_file(const Path& root, const db::PendingOperation& row, const FaultHooks& hooks, std::stop_token stop) {
  const auto saved = preserved_path(root, row);
  ensure_directory(normalized(root), saved.parent_path(), hooks);
  std::error_code ec;
  if (hooks.preserve_link_error) ec = std::error_code(*hooks.preserve_link_error, std::system_category());
  else std::filesystem::create_hard_link(am::paths::native(row.target_path), am::paths::native(saved), ec);
  std::string kind = "hardlink";
  if (ec) {
#ifdef _WIN32
    const bool unsupported = ec.value() == ERROR_NOT_SAME_DEVICE || ec.value() == ERROR_INVALID_FUNCTION || ec.value() == ERROR_NOT_SUPPORTED;
#else
    const bool unsupported = ec.value() == EXDEV || ec.value() == EPERM || ec.value() == ENOTSUP;
#endif
    if (!unsupported) throw io("Preservation hardlink error=" + std::to_string(ec.value()));
    kind = "copy";
    const auto partial = Path(saved.native() + Path(".partial").native());
    std::shared_ptr<asset_zip::RandomAccessSink> sink;
    try {
      sink = hooks.create_preserve_sink ? take(hooks.create_preserve_sink(partial)) : take(asset_zip::file_sink(partial));
      auto source = NativeFile::open(row.target_path);
      std::array<std::byte, 65536> buffer{};
      for (U64 offset = 0; offset < source->size();) {
        if (stop.stop_requested()) fail(Errc::cancelled, "am.commit.cancelled", "Preservation cancelled");
        const auto n = take(source->read_at(offset, buffer));
        if (!n) throw io("Unexpected EOF preserving damaged file");
        take(sink->write_at(offset, std::span(buffer).first(n))); offset += n;
      }
      take(sink->flush()); take(sink->close()); sink.reset();
      const auto published = take(storage::fs::publish_no_replace(partial, saved));
      if (published.cleanup_warning) remove_file(partial);
    } catch (const Error& e) {
      if (sink) { (void)sink->discard(); sink.reset(); }
      if (file_exists(partial)) remove_file(partial);
      if (e.code == Errc::insufficient_space)
        throw error(Errc::insufficient_space, "am.storage.insufficient_space", "Damaged-file preservation needs free space").caused_by(e);
      throw;
    } catch (...) {
      if (sink) { (void)sink->discard(); sink.reset(); }
      if (file_exists(partial)) remove_file(partial);
      throw;
    }
  }
  sync_directory(saved.parent_path(), hooks);
  if (!matches_file_base(saved, *row.base)) {
    remove_file(saved); throw base_changed();
  }
  return kind;
}
Error target_exists() { return error(Errc::conflict,"am.commit.target_exists","Destination name already exists"); }
bool same_named_identity(const NativeFile& source, const Path& name) {
#ifdef _WIN32
  return NativeFile::open(name)->identity == source.identity;
#else
  struct stat info{};
  if (::lstat(name.c_str(), &info) != 0) throw io("lstat of named file failed");
  return S_ISREG(info.st_mode) && static_cast<U64>(info.st_dev) == source.identity[0] &&
         static_cast<U64>(info.st_ino) == source.identity[1];
#endif
}
void check_named_identity(const NativeFile& source, const Path& name) {
  if (!same_named_identity(source, name))
    fail(Errc::io_error, "am.commit.replace_failed", "Named file differs from the verified file");
}
// Publication normally takes no extra lock. Only a retry after losing the empty
// directory must exclude another cleanup between mkdir and atomic publication.
std::mutex shard_cleanup;
template<class Publish>
auto publish_with_retry(const Path& root, const Path& target, const FaultHooks& hooks,
                        bool creating, bool& moved, Publish publish) {
  try {
    return publish();
  } catch (const Error& e) {
    if (!creating || moved || e.code != Errc::io_error) throw;
    const auto directory = target.parent_path();
    if (!component_equal(directory.parent_path(), root / "assets")) throw;
    const std::lock_guard lock(shard_cleanup);
    // The directory may already have been recreated by a second publisher.
    if (!component_equal(normalized(directory), directory)) throw;
    ensure_directory(root, directory, hooks);
    return publish();
  }
}
Replacement replace_file(const std::shared_ptr<NativeFile>& source, const Path& target, const db::NewFileEvidence& expected,
                         bool replace, const FaultHooks& hooks, bool& moved) {
#ifdef _WIN32
  DWORD code = hooks.rename_ex_error.value_or(0);
  if (!code) {
    const auto name = am::paths::native(target).wstring(); const auto bytes = name.size() * sizeof(wchar_t);
    // Win32's DOS-path conversion also reads the terminator, independently of FileNameLength.
    std::vector<std::byte> storage(offsetof(FILE_RENAME_INFO, FileName) + bytes + sizeof(wchar_t));
    auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(storage.data());
    rename->Flags = FILE_RENAME_FLAG_POSIX_SEMANTICS | (replace ? FILE_RENAME_FLAG_REPLACE_IF_EXISTS : 0);
    rename->RootDirectory = nullptr; rename->FileNameLength = static_cast<DWORD>(bytes); std::memcpy(rename->FileName, name.data(), bytes);
    if (SetFileInformationByHandle(source->handle, FileRenameInfoEx, rename, static_cast<DWORD>(storage.size()))) {
      moved = true; check_named_identity(*source,target); return Replacement::posix_rename;
    }
    code = GetLastError();
  }
  if (!replace && (code == ERROR_ALREADY_EXISTS || code == ERROR_FILE_EXISTS)) throw target_exists();
  if (code != ERROR_INVALID_PARAMETER && code != ERROR_NOT_SUPPORTED && code != ERROR_INVALID_FUNCTION)
    fail(Errc::io_error, "am.commit.replace_failed", "POSIX rename OS error=" + std::to_string(code));
  if (!replace) fail(Errc::unsupported,"am.storage.publish_unsupported","No supported handle-based create");
  source->close();
  if (hooks.before_fallback) take(hooks.before_fallback(source->path));
  check_named_identity(*source,source->path);
  if (!MoveFileExW(am::paths::native(source->path).c_str(), am::paths::native(target).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    const auto next = GetLastError();
    fail(next == ERROR_INVALID_PARAMETER || next == ERROR_NOT_SUPPORTED || next == ERROR_INVALID_FUNCTION ? Errc::unsupported : Errc::io_error,
         next == ERROR_INVALID_PARAMETER || next == ERROR_NOT_SUPPORTED || next == ERROR_INVALID_FUNCTION ? "am.commit.replace_unsupported" : "am.commit.replace_failed", "MoveFileExW OS error=" + std::to_string(next));
  }
  moved = true; auto result = NativeFile::open(target);
  if (result->identity != source->identity || !identical(result, expected)) fail(Errc::io_error, "am.commit.replace_failed", "Moved file differs from verified file");
  return Replacement::move_file_ex;
#else
  (void)hooks; (void)expected;
  check_named_identity(*source,source->path);
  source->close();
  if (replace) {
    if (::rename(source->path.c_str(), target.c_str())) fail(Errc::io_error, "am.commit.replace_failed", "rename failed");
  } else {
#ifdef SYS_renameat2
    if (::syscall(SYS_renameat2, AT_FDCWD, source->path.c_str(), AT_FDCWD, target.c_str(), 1U) == 0) moved = true;
    else if (errno == EEXIST) throw target_exists();
    else if (errno != ENOSYS && errno != EINVAL && errno != EOPNOTSUPP) throw io("renameat2 failed");
#endif
    if (!moved) {
      if (::link(source->path.c_str(), target.c_str())) {
        if (errno == EEXIST) throw target_exists();
        if (errno == EOPNOTSUPP || errno == EPERM || errno == ENOSYS)
          fail(Errc::unsupported, "am.storage.publish_unsupported", "Atomic no-replace publication is unavailable");
        throw io("Hard-link publication failed");
      }
      moved = true;
      if (::unlink(source->path.c_str())) throw io("Temporary name removal failed");
    }
  }
  moved = true;
  check_named_identity(*source,target);
  return Replacement::rename;
#endif
}
std::shared_ptr<db::CommitJournal> journal_for(const Path& root, std::shared_ptr<db::CommitJournal> value) { return value ? value : take(db::StateJournal::open(root)); }
U64 free_space(const Path& directory) {
#ifdef _WIN32
  ULARGE_INTEGER free{}; if (!GetDiskFreeSpaceExW(am::paths::native(directory).c_str(), &free, nullptr, nullptr)) throw io("GetDiskFreeSpaceExW failed"); return free.QuadPart;
#else
  return std::filesystem::space(directory).available;
#endif
}
class HookSink final : public asset_zip::RandomAccessSink {
 public:
  std::shared_ptr<asset_zip::RandomAccessSink> inner;
  const FaultHooks* hooks = nullptr;
  U64 high = 0, threshold = 0;
  bool producer_active = true, fired = false;
  Result<void> write_at(U64 offset, std::span<const std::byte> bytes) override {
    auto result = inner->write_at(offset, bytes); if (!result) return result;
    high = std::max(high, offset + bytes.size());
    if (producer_active && !fired && high >= threshold) { fired = true; hit(*hooks, FaultPoint::mid_write); }
    return {};
  }
  Result<void> flush() override { return inner->flush(); }
  Result<void> close() override { return inner->close(); }
  Result<void> discard() override { return inner->discard(); }
  U64 size() const noexcept override { return inner->size(); }
};
Error verification_error(const Error& cause) { return Error::make(Errc::corrupt_data, "New ZIP verification failed", cause.ctx.detail).in("storage.commit").id("am.commit.verification_failed").caused_by(cause); }
}
std::string_view point_name(FaultPoint p) noexcept {
  switch (p) {
    case FaultPoint::after_lock: return "after_lock"; case FaultPoint::after_prepared: return "after_prepared"; case FaultPoint::mid_write: return "mid_write";
    case FaultPoint::after_finish: return "after_finish"; case FaultPoint::after_verify: return "after_verify"; case FaultPoint::after_verified_journal: return "after_verified_journal";
    case FaultPoint::before_replace: return "before_replace"; case FaultPoint::after_replace: return "after_replace"; case FaultPoint::after_committed_journal: return "after_committed_journal";
    case FaultPoint::after_indexed_journal: return "after_indexed_journal";
    case FaultPoint::after_preserve: return "after_preserve";
  } return "";
}
std::string_view replacement_name(Replacement v) noexcept { switch (v) { case Replacement::posix_rename: return "posix_rename"; case Replacement::move_file_ex: return "move_file_ex"; case Replacement::rename: return "rename"; } return ""; }
std::string_view outcome_name(RecoveryOutcome v) noexcept {
  switch (v) { case RecoveryOutcome::rolled_back: return "rolled_back"; case RecoveryOutcome::completed: return "completed"; case RecoveryOutcome::already_committed: return "already_committed";
    case RecoveryOutcome::cleaned: return "cleaned"; case RecoveryOutcome::skipped_locked: return "skipped_locked"; case RecoveryOutcome::skipped: return "skipped"; case RecoveryOutcome::failed: return "failed"; } return "";
}
struct AssetLock::Impl {
#ifdef _WIN32
  HANDLE handle = INVALID_HANDLE_VALUE;
  ~Impl() { if (handle != INVALID_HANDLE_VALUE) { OVERLAPPED overlap{}; UnlockFileEx(handle, 0, 1, 0, &overlap); CloseHandle(handle); } }
#else
  int handle = -1;
  ~Impl() { if (handle >= 0) { ::flock(handle, LOCK_UN); ::close(handle); } }
#endif
};
AssetLock::AssetLock(std::unique_ptr<Impl> value) : impl_(std::move(value)) {}
AssetLock::AssetLock(AssetLock&&) noexcept = default;
AssetLock& AssetLock::operator=(AssetLock&&) noexcept = default;
AssetLock::~AssetLock() = default;
Result<AssetLock> AssetLock::acquire(const Path& root, std::string_view id, std::chrono::milliseconds timeout) {
  try {
    if (!uuid4(id)) return error(Errc::invalid_argument, "am.commit.invalid_path", "AssetID must be canonical UUIDv4");
    const auto canonical_root = normalized(root), directory = normalized(canonical_root / ".am/locks");
    if (!inside(canonical_root, directory)) return error(Errc::invalid_argument, "am.commit.invalid_path", "Lock directory is outside library");
    ensure_directory(canonical_root, directory, {});
    const auto file = am::paths::native(directory / (std::string(id) + ".lock")); auto impl = std::make_unique<Impl>();
#ifdef _WIN32
    impl->handle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (impl->handle == INVALID_HANDLE_VALUE) throw io("Create lock file failed");
#else
    impl->handle = ::open(file.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0666); if (impl->handle < 0) throw io("Open lock file failed");
    sync_directory(directory, {});
#endif
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    do {
#ifdef _WIN32
      OVERLAPPED overlap{};
      if (LockFileEx(impl->handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &overlap)) return AssetLock(std::move(impl));
      if (GetLastError() != ERROR_LOCK_VIOLATION) throw io("LockFileEx failed");
#else
      if (::flock(impl->handle, LOCK_EX | LOCK_NB) == 0) return AssetLock(std::move(impl));
      if (errno != EWOULDBLOCK && errno != EAGAIN) throw io("flock failed");
#endif
      if (std::chrono::steady_clock::now() >= deadline) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(1)); // Polling granularity, not a policy timeout.
    } while (true);
    return error(Errc::locked, "am.commit.locked", "Asset lock is busy");
  } catch (const Error& e) { return e; } catch (const std::bad_alloc&) { return oom(); } catch (const std::exception& e) { return io(e.what()); }
}
Result<db::BaseSnapshot> inspect_zip(const Path& path, asset_zip::ReadBudget& budget, const asset_zip::ZipLimits& limits) {
  try { auto source = NativeFile::open(normalized(path)); return db::BaseSnapshot{source->size(), source->mtime_ns, manifest_hash(source, budget, limits), {}}; }
  catch (const Error& e) { return e; } catch (const std::bad_alloc&) { return oom(); } catch (const std::exception& e) { return io(e.what()); }
}
Result<db::BaseSnapshot> inspect_copy_source(const Path& path, bool hash_file) {
  try {
    auto source = NativeFile::open(normalized(path));
    db::BaseSnapshot result{source->size(), source->mtime_ns, {}, {}};
    if (hash_file) result.file_sha256 = file_hash(source);
    return result;
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return oom();
  } catch (const std::exception& e) {
    return io(e.what());
  }
}
Result<PreservedSummary> inspect_preserved(const Path& root) {
  try {
    PreservedSummary result;
    const auto directory = normalized(root / ".am/damaged");
    if (!inside(normalized(root), directory)) throw io("Preservation directory is outside library");
    if (!file_exists(directory)) return result;
    for (const auto& entry : std::filesystem::directory_iterator(am::paths::native(directory))) {
      if (entry.symlink_status().type() != std::filesystem::file_type::regular || entry.path().extension() != ".zip") continue;
      const auto size = entry.file_size();
      if (result.files == UINT64_MAX || size > UINT64_MAX - result.bytes) throw oom();
      ++result.files; result.bytes += size;
    }
    return result;
  } catch (const Error& e) { return e; } catch (const std::bad_alloc&) { return oom(); }
  catch (const std::exception& e) { return io(e.what()); }
}
static Result<CommitResult> commit_zip_impl(const CommitRequest& r, asset_zip::detail::MetadataEdit* edit) {
  log::Scope scope({r.job_id, r.asset_id, {}, std::string("zip.commit")});
  std::shared_ptr<db::CommitJournal> journal; db::PendingOperation row; bool inserted = false, moved = false; std::shared_ptr<NativeFile> protected_file;
  bool temp_owned = false;
  // This lock deliberately outlives cleanup and every journal transition.
  std::optional<AssetLock> lock;
  auto cleanup = [&](bool rollback_verified = false) {
    if (!moved && temp_owned && protected_file && file_exists(row.temp_path))
      temp_owned = same_named_identity(*protected_file, row.temp_path);
    protected_file.reset();
    if (inserted && !moved) {
      // A verified unreadable restoration is recoverable after an interrupted
      // attempt. Explicit cancellation or stale evidence still aborts it.
      if (!rollback_verified && row.base && row.base->file_sha256 && row.state == db::CommitState::verified) return;
      if (temp_owned) {
        wait_for_scanner([&] { remove_file(row.temp_path); });
        sync_directory(row.temp_path.parent_path(), r.hooks);
      }
      cleanup_preserved(r.library_root, row, r.hooks); take(journal->remove(row.op_id));
    }
  };
  auto cancelled = [&] { if (r.stop.stop_requested()) fail(Errc::cancelled, "am.commit.cancelled", "Commit cancelled before publication"); };
  try {
    cancelled();
    row.op_id = r.op_id.empty() ? Uuid::v4().to_string() : r.op_id; row.asset_id = r.asset_id; row.kind = r.kind; row.base = r.base; row.expected_rev = r.expected_rev; row.job_id = r.job_id;
    lock.emplace(take(AssetLock::acquire(r.library_root, r.asset_id, r.lock_timeout))); hit(r.hooks, FaultPoint::after_lock); cancelled();
    if (r.precondition) take(r.precondition());
    const auto paths = layout(r.library_root, r.target_path, r.asset_id, row.op_id, r.hooks); row.target_path = paths.target; row.temp_path = paths.temp;
    if (!r.producer && !r.copy_source) throw io("Producer is missing");
    if (r.producer && r.copy_source)
      fail(Errc::invalid_argument, "am.repo.invalid_operation", "Exactly one commit content source is required");
    if (r.copy_source && r.copy_source->prepare) row.base = take(r.copy_source->prepare());
    if (row.base && row.base->file_sha256 &&
        (r.kind != "restore_backup" || !r.allow_unreadable_restore ||
         !row.base->manifest_sha256.empty() || row.base->revision))
      fail(Errc::invalid_argument, "am.commit.invalid_operation", "Whole-file base requires explicit unreadable backup restoration");
    if (row.base && row.base->file_sha256 && (!r.copy_source || !r.copy_source->prepare) &&
        !matches_base(paths.target, row.base, r.budget, r.zip_limits)) throw base_changed();
    if (!r.copy_source && !matches_base(paths.target, r.base, r.budget, r.zip_limits))
      throw r.base ? base_changed() : target_exists();
    const auto available = r.hooks.free_space ? take(r.hooks.free_space(paths.temp_dir)) : free_space(paths.temp_dir);
    const auto margin = std::max<U64>(r.estimated_size / 20 + (r.estimated_size % 20 != 0 ? 1 : 0), 256ULL * 1024 * 1024); // hypothesis, O-17
    if (r.estimated_size > UINT64_MAX - margin || available < r.estimated_size + margin) fail(Errc::insufficient_space, "am.commit.insufficient_space", "Free space is below estimate plus hypothesis reserve");
    journal = journal_for(paths.root, r.journal);
    take(journal->insert(row));
    inserted = true;
    AM_LOG(debug, "storage.commit", "commit.phase", "Commit phase",
           {{"op_id", row.op_id}, {"phase", std::string("prepared")}});
    hit(r.hooks, FaultPoint::after_prepared); cancelled();
    auto opened = r.hooks.create_sink ? r.hooks.create_sink(paths.temp) : asset_zip::file_sink(paths.temp);
    if (!opened && opened.error().message_id == "am.zip.write.target_exists")
      fail(Errc::conflict, "am.commit.temp_exists", "The operation's temporary name is already occupied");
    auto sink = take(std::move(opened));
    temp_owned = true;
    auto hooked = std::make_shared<HookSink>(); hooked->inner = sink; hooked->hooks = &r.hooks; hooked->threshold = r.hooks.mid_write_after_bytes.value_or(std::max<U64>(1, r.estimated_size / 2));
    asset_zip::WriteSummary summary;
    std::optional<std::string> copied_hash;
    if (r.copy_source) {
      const auto& take_source = r.copy_source->take_source;
      std::shared_ptr<NativeFile> native_source;
      std::shared_ptr<const asset_zip::RandomAccessSource> source;
      if (take_source) {
        source = take_source();
        if (!source || !source->file_mtime_ns()) throw io("Missing checked copy source");
      } else {
        native_source = NativeFile::open(normalized(r.copy_source->path));
        source = native_source;
      }
      const auto initial_size = source->size();
      const auto initial_mtime = native_source ? native_source->mtime_ns : *source->file_mtime_ns();
      auto changed_source = [] {
        return error(Errc::conflict, "am.repo.import_source_changed", "Import source changed while copying");
      };
      if (r.copy_source->expected &&
          (initial_size != r.copy_source->expected->size || initial_mtime != r.copy_source->expected->mtime_ns))
        throw changed_source();
      if (initial_size > r.capabilities.max_file_size)
        fail(Errc::insufficient_space, "am.repo.file_too_large", "Import exceeds destination file size limit");
      auto hash = take(asset_zip::Sha256::create());
      std::array<std::byte, 65536> buffer{};
      for (U64 offset = 0; offset < initial_size;) {
        cancelled();
        const auto n = take(source->read_at(offset, buffer));
        if (!n) throw changed_source();
        const auto block = std::span(buffer).first(n);
        take(hash.update(block));
        take(hooked->write_at(offset, block));
        offset += n;
        if (r.progress) r.progress("reading", {}, n, offset == initial_size);
      }
      copied_hash = hex(take(hash.finish()));
      summary.file_size = initial_size;
      summary.zip_limits = r.zip_limits;
      hooked->producer_active = false;
      take(hooked->flush());
      take(hooked->close());
      source.reset();
      native_source.reset();
      hit(r.hooks, FaultPoint::after_finish); cancelled();
      if (take_source) {
        auto after=asset_zip::import_source(r.copy_source->path,true);
        if (!after || (*after)->size()!=initial_size || (*after)->file_mtime_ns()!=initial_mtime) throw changed_source();
      } else {
        auto after = inspect_copy_source(r.copy_source->path);
        if (!after || after->size != initial_size || after->mtime_ns != initial_mtime) throw changed_source();
      }
    } else {
      asset_zip::WriterOptions writer_options;
      writer_options.zip_limits = r.zip_limits;
      writer_options.cpu_slots = r.cpu_slots;
      writer_options.limits.max_file_size = r.capabilities.max_file_size;
      auto writer = take(asset_zip::ZipWriter::create(hooked, writer_options));
      take(r.producer(writer));
      hooked->producer_active = false;
      summary = take(writer.finish());
      hit(r.hooks, FaultPoint::after_finish); cancelled();
    }
    sync_directory(paths.temp_dir, r.hooks);
    if (r.progress) r.progress("verifying", {}, 0, false);
    protected_file = wait_for_scanner([&] { return NativeFile::open(paths.temp, true); });
    const auto hash_start = std::chrono::steady_clock::now(); const auto digest = file_hash(protected_file,(edit || r.verification_checkpoint) ? r.stop : std::stop_token{});
    const auto hash_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - hash_start).count();
    std::string manifest;
    try {
      if (r.copy_source) {
        if (protected_file->size() != summary.file_size || !copied_hash || digest != *copied_hash)
          fail(Errc::corrupt_data, "am.repo.import_invalid", "Temporary copy differs from copied bytes");
      } else if (edit) {
        take(edit->verify_layout(protected_file,summary,r.budget));
      } else
        take(asset_zip::verify_written(protected_file, summary, r.budget, r.verification_checkpoint));
      auto probe = take(asset_zip::probe_container(protected_file, r.zip_limits));
      if (probe.outcome != asset_zip::ProbeOutcome::own) { if (probe.error) throw *probe.error; throw error(Errc::corrupt_data, "am.commit.verification_failed", "Container probe is not own"); }
      auto archive = take(asset_zip::ZipArchive::open(protected_file, r.zip_limits));
      if (edit) take(edit->verify_payload(archive,r.budget));
      if (r.verifier) take(r.verifier(archive));
      if (edit) take(edit->finish(summary));
      manifest = manifest_hash(protected_file, r.budget, r.zip_limits);
    } catch (const Error& e) {
      if ((edit || r.verification_checkpoint) && e.code == Errc::cancelled && e.message_id == "am.commit.cancelled") throw;
      if (edit && e.code == Errc::resource_exhausted && e.message_id.starts_with("am.zip.")) throw;
      throw verification_error(e);
    }
    catch (const std::bad_alloc&) { throw verification_error(oom()); }
    catch (const std::exception& e) { throw verification_error(io(e.what())); }
    catch (...) { throw verification_error(io("Unknown verifier exception")); }
    cancelled();
    hit(r.hooks, FaultPoint::after_verify); cancelled();
    if (r.progress) r.progress("committing", {}, 0, false);
    db::NewFileEvidence evidence{protected_file->size(), digest, manifest};
    if (r.copy_source && r.copy_source->publish && !take(r.copy_source->publish(evidence))) {
      cleanup();
      inserted = false;
      CommitResult result;
      result.no_op = true;
      return result;
    }
    std::string preserve_kind, preserved;
    if (row.base && row.base->file_sha256) {
      preserve_kind = preserve_file(paths.root, row, r.hooks, r.stop);
      if (r.on_preserved) take(r.on_preserved(row, preserve_kind));
      hit(r.hooks, FaultPoint::after_preserve); cancelled();
      const auto saved = preserved_path(paths.root, row);
      if (!matches_file_base(saved, *row.base)) { remove_file(saved); throw base_changed(); }
      preserved = saved.lexically_relative(paths.root).generic_string();
    }
    take(journal->advance(row.op_id, db::CommitState::prepared, db::CommitState::verified, evidence)); row.state = db::CommitState::verified; row.verified = evidence;
    AM_LOG(debug, "storage.commit", "commit.phase", "Commit phase",
           {{"op_id", row.op_id}, {"phase", std::string("verified")}});
    hit(r.hooks, FaultPoint::after_verified_journal); cancelled();
    if (row.base && !matches_base(paths.target, row.base, r.budget, r.zip_limits)) throw base_changed();
    hit(r.hooks, FaultPoint::before_replace); cancelled();
    if (r.copy_source && row.base && !matches_base(paths.target, row.base, r.budget, r.zip_limits)) throw base_changed();
    cancelled();
    const auto method = publish_with_retry(paths.root, paths.target, r.hooks, !row.base, moved, [&] {
      return replace_file(protected_file, paths.target, evidence, row.base.has_value(), r.hooks, moved);
    });
    sync_directories(paths.temp_dir, paths.target.parent_path(), r.hooks);
    hit(r.hooks, FaultPoint::after_replace);
    take(journal->advance(row.op_id, db::CommitState::verified, db::CommitState::committed));
    row.state = db::CommitState::committed;
    AM_LOG(debug, "storage.commit", "commit.phase", "Commit phase",
           {{"op_id", row.op_id}, {"phase", std::string("committed")}});
    hit(r.hooks, FaultPoint::after_committed_journal);
    if (r.on_committed) take(r.on_committed(row));
    take(journal->advance(row.op_id, db::CommitState::committed, db::CommitState::indexed));
    AM_LOG(debug, "storage.commit", "commit.phase", "Commit phase",
           {{"op_id", row.op_id}, {"phase", std::string("indexed")}});
    hit(r.hooks, FaultPoint::after_indexed_journal);
    take(journal->remove(row.op_id));
    auto actual = NativeFile::open(paths.target);
    CommitResult result{row.op_id, evidence.size, manifest, actual->mtime_ns, method, std::move(summary), hash_seconds};
    result.preserve_kind = std::move(preserve_kind); result.preserved = std::move(preserved);
    return result;
  } catch (const Error& e) {
    if (!moved) AM_LOG(warning, "storage.commit", "commit.aborted", "Commit aborted", {{"op_id", row.op_id}}, &e);
    if (e.message_id == "am.commit.target_exists") temp_owned = false;
    try {
      cleanup(e.code == Errc::cancelled || e.message_id == "am.commit.base_changed");
    } catch (...) {
    }
    return e;
  } catch (const std::bad_alloc&) {
    log_aborted(row.op_id, moved, Errc::resource_exhausted, "Allocation failed");
    try {
      cleanup();
    } catch (...) {
    }
    return oom();
  } catch (const std::exception& e) {
    log_aborted(row.op_id, moved, Errc::io_error, e.what());
    try {
      cleanup();
    } catch (...) {
    }
    return io(e.what());
  } catch (...) {
    log_aborted(row.op_id, moved, Errc::io_error, "Unknown commit callback exception");
    try {
      cleanup();
    } catch (...) {
    }
    return io("Unknown commit callback exception");
  }
}
Result<CommitResult> commit_zip(const CommitRequest& r) {
  return commit_zip_impl(r,nullptr);
}
Result<CommitResult> commit_metadata(const CommitRequest& r, asset_zip::detail::MetadataEdit& edit) {
  if (r.copy_source || !r.verifier || !r.base) return io("Incomplete metadata commit request");
  return commit_zip_impl(r,&edit);
}
namespace {
bool lifecycle_kind(std::string_view kind) { return kind == "trash" || kind == "restore" || kind == "purge"; }
struct LifecyclePaths {
  Path source, target, asset;
};
LifecyclePaths lifecycle_paths(const Path& library, std::string_view asset, std::string_view kind) {
  const auto id = Uuid::parse_canonical(asset);
  if (!id || id->version() != 4 || (id->bytes()[8] & 0xc0) != 0x80 || !lifecycle_kind(kind))
    fail(Errc::invalid_argument, "am.commit.invalid_path", "Invalid lifecycle operation or AssetID");
  const auto root = normalized(library);
  const auto active = root / "assets" / std::string(asset.substr(34)) / (std::string(asset) + ".zip");
  const auto trash = root / "trash" / (std::string(asset) + ".zip");
  LifecyclePaths out{kind == "trash" ? active : trash, kind == "restore" ? active : trash, active};
  for (const auto& p : {out.source, out.target})
    if (!inside(root, p) || !component_equal(normalized(p.parent_path()), p.parent_path()))
      fail(Errc::invalid_argument, "am.commit.invalid_path", "Lifecycle parent is outside the library or is a symlink");
  return out;
}
bool location_exists(const Path& p) {
  return std::filesystem::symlink_status(paths::native(p)).type() != std::filesystem::file_type::not_found;
}
db::BaseSnapshot location_stat(const Path& p) {
  if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(paths::native(p))))
    fail(Errc::not_found, "am.repo.asset_not_found", "Source is not a regular asset file");
  db::BaseSnapshot out;
#ifdef _WIN32
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (!GetFileAttributesExW(paths::native(p).c_str(), GetFileExInfoStandard, &data)) throw io("Lifecycle stat failed");
  out.size = (U64(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
  const auto ticks = (U64(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
  out.mtime_ns = (static_cast<std::int64_t>(ticks) - 116444736000000000LL) * 100;
#else
  struct stat data{};
  if (::lstat(p.c_str(), &data) || !S_ISREG(data.st_mode)) throw io("Lifecycle stat failed");
  out.size = static_cast<U64>(data.st_size);
  out.mtime_ns = static_cast<std::int64_t>(data.st_mtim.tv_sec) * 1000000000LL + data.st_mtim.tv_nsec;
#endif
  return out;
}
void lifecycle_conflict(std::string_view kind) {
  fail(Errc::conflict, kind == "trash" ? "am.repo.trash_conflict" : "am.repo.restore_conflict",
       "Destination already exists");
}
void move_no_replace(const LifecyclePaths& p, std::string_view kind, bool& changed) {
#ifdef _WIN32
  if (!MoveFileExW(paths::native(p.source).c_str(), paths::native(p.target).c_str(), MOVEFILE_WRITE_THROUGH)) {
    const auto code = GetLastError();
    if (code == ERROR_ALREADY_EXISTS || code == ERROR_FILE_EXISTS) lifecycle_conflict(kind);
    throw io("MoveFileExW without replacement error=" + std::to_string(code));
  }
  changed = true;
#else
#ifdef SYS_renameat2
  if (::syscall(SYS_renameat2, AT_FDCWD, p.source.c_str(), AT_FDCWD, p.target.c_str(), 1U) == 0) {
    changed = true;
    return;
  }
  if (errno == EEXIST) lifecycle_conflict(kind);
  if (errno != ENOSYS && errno != EINVAL && errno != EOPNOTSUPP) throw io("renameat2 without replacement failed");
#endif
  if (::link(p.source.c_str(), p.target.c_str())) {
    if (errno == EEXIST) lifecycle_conflict(kind);
    throw io("link without replacement failed");
  }
  changed = true;  // A crash before unlink is the explicit two-files recovery case.
  if (::unlink(p.source.c_str())) throw io("unlink after link failed");
#endif
}
RecoveryItem recover_lifecycle(const Path& root, db::PendingOperation row, db::CommitJournal& journal,
                               const RecoveryOptions& options) {
  RecoveryItem item;
  item.op_id = row.op_id;
  item.path = row.target_path;
  const auto p = lifecycle_paths(root, row.asset_id, row.kind);
  auto normalized_target = row.target_path.lexically_normal();
  normalized_target.make_preferred();
  auto source_path = row.temp_path.lexically_normal();
  source_path.make_preferred();
  if (!component_equal(normalized_target, p.target) ||
      (row.kind == "purge" ? !row.temp_path.empty() : !component_equal(source_path, p.source)))
    fail(Errc::invalid_argument, "am.commit.invalid_path",
         "Lifecycle journal paths do not match AssetID and operation");
  if (row.state == db::CommitState::failed) {
    item.outcome = RecoveryOutcome::failed;
    item.detail = "Lifecycle operation requires manual examination";
    return item;
  }
  const bool source = location_exists(p.source);
  const bool target = location_exists(p.target);
  if ((row.kind == "purge" && target) || (row.kind != "purge" && source && !target)) {
    take(journal.remove(row.op_id));
    item.outcome = RecoveryOutcome::rolled_back;
    return item;
  }
  if (row.kind != "purge" && source == target) {
    take(journal.advance(row.op_id, row.state, db::CommitState::failed));
    item.outcome = RecoveryOutcome::failed;
    item.error = base_changed();
    item.detail = source ? "Both lifecycle paths exist; files left untouched"
                         : "Neither lifecycle path exists; files left untouched";
    return item;
  }
  if (row.state == db::CommitState::prepared) {
    auto source_dir = p.source.parent_path();
#ifndef _WIN32
    // The whole empty shard may already be gone. Persist its absence in
    // the nearest surviving parent before accepting the target-only state.
    const auto library_root = normalized(root);
    while (inside(library_root, source_dir) && !file_exists(source_dir))
      source_dir = source_dir.parent_path();
#endif
    sync_directories(source_dir, p.target.parent_path(), options.hooks, row.kind == "trash" && source_dir == p.source.parent_path());
    take(journal.advance(row.op_id, row.state, db::CommitState::committed));
    row.state = db::CommitState::committed;
  }
  // Notifications may repeat after a crash. Index updates/removals are idempotent.
  if (options.on_committed) take(options.on_committed(row));
  if (row.state == db::CommitState::committed)
    take(journal.advance(row.op_id, row.state, db::CommitState::indexed));
  else if (row.state != db::CommitState::indexed)
    throw io("Unexpected lifecycle journal state");
  take(journal.remove(row.op_id));
  item.outcome = RecoveryOutcome::completed;
  return item;
}
// Directory-only OS primitives: never unlink a regular file, even after a race.
// The library owner sweeps old shards on writable open; lifecycle operations
// only try the shard belonging to their own asset.
void remove_empty_shard(const Path& assets, const Path& name) noexcept {
  try {
    const auto& s = name.native();
    if (s.size() != 2 || !std::all_of(s.begin(), s.end(), [](auto c) {
          return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        })) return;
    const std::lock_guard lock(shard_cleanup);
#ifdef _WIN32
    const auto directory = paths::native(assets / name);
    const auto attributes = GetFileAttributesW(directory.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) {
      if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != FILE_ATTRIBUTE_DIRECTORY)
        return;
      if (RemoveDirectoryW(directory.c_str())) return;
    }
    const auto code = GetLastError();
    if (code == ERROR_DIR_NOT_EMPTY || code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return;
#else
    const int fd = ::open(assets.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd >= 0) {
      const int removed = ::unlinkat(fd, name.c_str(), AT_REMOVEDIR);
      const int code = errno;
      int flushed = 0;
      if (removed == 0) {
        do { flushed = ::fsync(fd); } while (flushed < 0 && errno == EINTR);
      }
      ::close(fd);
      if (removed == 0 && flushed == 0) return;
      if (removed != 0 && (code == ENOTEMPTY || code == EEXIST || code == ENOENT || code == ENOTDIR)) return;
    }
#endif
    AM_LOG(debug, "storage.commit", "shard.cleanup", "Asset directory cleanup skipped");
  } catch (...) {
    AM_LOG(debug, "storage.commit", "shard.cleanup", "Asset directory cleanup failed");
  }
}
}  // namespace

void cleanup_asset_directories(const Path& root, std::string_view asset_id) noexcept {
  try {
    const auto assets = root / "assets";
#ifdef _WIN32
    // Pin the parent while enumerating and removing children. Never traverse a junction.
    struct Parent {
      HANDLE handle;
      ~Parent() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    } parent{CreateFileW(paths::native(assets).c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    BY_HANDLE_FILE_INFORMATION info{};
    if (parent.handle == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(parent.handle, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
      AM_LOG(debug, "storage.commit", "shard.cleanup", "Asset directory parent unavailable");
      return;
    }
#else
    if (!std::filesystem::is_directory(std::filesystem::symlink_status(assets))) return;
#endif
    if (!asset_id.empty()) {
      remove_empty_shard(assets, std::string(asset_id.substr(34)));
    } else {
      for (const auto& entry : std::filesystem::directory_iterator(paths::native(assets)))
        remove_empty_shard(assets, entry.path().filename());
    }
  } catch (...) {
    AM_LOG(debug, "storage.commit", "shard.cleanup", "Asset directory sweep failed");
  }
}

Result<std::string> commit_lifecycle(const LifecycleRequest& r) {
  log::Scope scope({{}, r.asset_id, {}, std::string("asset.lifecycle")});
  auto journal = r.journal;
  db::PendingOperation row;
  bool inserted = false, changed = false;
  std::optional<AssetLock> lock;
  auto cleanup = [&] {
    if (inserted && !changed) take(journal->remove(row.op_id));
  };
  try {
    lock.emplace(take(AssetLock::acquire(r.library_root, r.asset_id, r.lock_timeout)));
    hit(r.hooks, FaultPoint::after_lock);
    const auto p = lifecycle_paths(r.library_root, r.asset_id, r.kind);
    if (!location_exists(p.source)) {
      if (r.kind == "purge" && location_exists(p.asset))
        fail(Errc::not_found, "am.repo.not_in_trash", "Asset is outside trash");
      fail(Errc::not_found, "am.repo.asset_not_found", "Source asset does not exist");
    }
    if (r.kind != "purge" && location_exists(p.target)) lifecycle_conflict(r.kind);
    row.op_id = Uuid::v4().to_string();
    row.asset_id = r.asset_id;
    row.kind = r.kind;
    row.target_path = p.target;
    if (r.kind != "purge") row.temp_path = p.source;
    row.base = location_stat(p.source);
    if (r.kind == "restore") ensure_directory(normalized(r.library_root), p.target.parent_path(), r.hooks);
    journal = journal_for(normalized(r.library_root), journal);
    take(journal->insert(row));
    inserted = true;
    AM_LOG(debug, "storage.commit", "commit.phase", "Commit phase",
           {{"op_id", row.op_id}, {"phase", std::string("prepared")}});
    hit(r.hooks, FaultPoint::after_prepared);
    hit(r.hooks, FaultPoint::before_replace);
    db::BaseSnapshot actual;
    try {
      actual = location_stat(p.source);
    } catch (const Error& e) {
      if (e.code == Errc::not_found) throw base_changed();
      throw;
    }
    if (actual.size != row.base->size || actual.mtime_ns != row.base->mtime_ns) throw base_changed();
    if (r.kind == "purge") {
#ifdef _WIN32
      if (!DeleteFileW(paths::native(p.source).c_str())) throw io("DeleteFileW from trash failed");
#else
      if (::unlink(p.source.c_str())) throw io("unlink from trash failed");
#endif
      changed = true;
    } else {
      publish_with_retry(normalized(r.library_root), p.target, r.hooks, r.kind == "restore", changed, [&] {
        move_no_replace(p, r.kind, changed);
      });
    }
    sync_directories(p.source.parent_path(), p.target.parent_path(), r.hooks, r.kind == "trash");
    hit(r.hooks, FaultPoint::after_replace);
    take(journal->advance(row.op_id, db::CommitState::prepared, db::CommitState::committed));
    row.state = db::CommitState::committed;
    AM_LOG(debug, "storage.commit", "commit.phase", "Commit phase",
           {{"op_id", row.op_id}, {"phase", std::string("committed")}});
    hit(r.hooks, FaultPoint::after_committed_journal);
    if (r.on_committed) take(r.on_committed(row));
    take(journal->advance(row.op_id, db::CommitState::committed, db::CommitState::indexed));
    AM_LOG(debug, "storage.commit", "commit.phase", "Commit phase",
           {{"op_id", row.op_id}, {"phase", std::string("indexed")}});
    hit(r.hooks, FaultPoint::after_indexed_journal);
    take(journal->remove(row.op_id));
    if (r.kind != "restore") cleanup_asset_directories(r.library_root, r.asset_id);
    return row.op_id;
  } catch (const Error& e) {
    if (!changed) AM_LOG(warning, "storage.commit", "commit.aborted", "Commit aborted", {{"op_id", row.op_id}}, &e);
    try {
      cleanup();
    } catch (...) {
    }
    return e;
  } catch (const std::bad_alloc&) {
    log_aborted(row.op_id,changed,Errc::resource_exhausted,"Allocation failed");
    try {
      cleanup();
    } catch (...) {
    }
    return oom();
  } catch (const std::exception& e) {
    log_aborted(row.op_id,changed,Errc::io_error,e.what());
    try {
      cleanup();
    } catch (...) {
    }
    return io(e.what());
  } catch (...) {
    log_aborted(row.op_id,changed,Errc::io_error,"Unknown lifecycle callback exception");
    try {
      cleanup();
    } catch (...) {
    }
    return io("Unknown lifecycle callback exception");
  }
}
Result<std::vector<RecoveryItem>> recover(const Path& root, const RecoveryOptions& options) {
  try {
    auto journal = journal_for(normalized(root), options.journal); auto rows = take(journal->list()); std::vector<RecoveryItem> report;
    std::set<Path, PathLess> active;
    for (auto row : rows) {
      log::Scope scope({row.job_id, row.asset_id, {}, std::string("zip.recover")});
      RecoveryItem item; item.op_id = row.op_id; item.path = row.target_path;
      try {
        auto locked = AssetLock::acquire(root, row.asset_id, options.lock_timeout);
        if (!locked) { if (locked.error().code == Errc::locked) { item.outcome = RecoveryOutcome::skipped_locked; report.push_back(std::move(item)); continue; } throw locked.error(); }
        auto lock = std::move(locked).value();
        if (row.target_path.empty() || (row.kind != "purge" && row.temp_path.empty()))
          fail(Errc::invalid_argument, "am.commit.invalid_path", "Journal paths cannot be resolved in this library");
        if (lifecycle_kind(row.kind)) {
          report.push_back(recover_lifecycle(root, row, *journal, options));
          AM_LOG(info, "storage.commit", "commit.recovered", "Commit recovered",
                 {{"op_id", row.op_id}, {"outcome", std::string(outcome_name(report.back().outcome))}});
          continue;
        }
        const auto paths = layout(root, row.target_path, row.asset_id, row.op_id, options.hooks);
        if (!component_equal(normalized(row.temp_path), paths.temp)) fail(Errc::invalid_argument, "am.commit.invalid_path", "Journal temporary path does not match operation");
        auto rollback = [&] {
          remove_file(paths.temp);
          sync_directory(paths.temp_dir, options.hooks);
          cleanup_preserved(root, row, options.hooks);
          take(journal->remove(row.op_id));
          item.outcome = RecoveryOutcome::rolled_back;
        };
        auto finish = [&](db::CommitState state) {
          if (state == db::CommitState::verified) {
            sync_directories(paths.temp_dir, paths.target.parent_path(), options.hooks);
            take(journal->advance(row.op_id, state, db::CommitState::committed));
            state = db::CommitState::committed;
          }
          if (state == db::CommitState::committed) { row.state = state; if (options.on_committed) take(options.on_committed(row)); take(journal->advance(row.op_id, state, db::CommitState::indexed)); }
          take(journal->remove(row.op_id));
        };
        if (row.state == db::CommitState::prepared) rollback();
        // An indexed replacement is complete in both base forms; a later external
        // change of the target is ordinary drift for sync, not a recovery case (T-054).
        else if (row.state == db::CommitState::indexed) { finish(row.state); item.outcome = RecoveryOutcome::cleaned; }
        else {
          if (!row.verified) throw io("Verified evidence is missing");
          if (row.state == db::CommitState::committed) {
            if (file_exists(paths.target) && identical(NativeFile::open(paths.target), *row.verified)) { finish(row.state); item.outcome = RecoveryOutcome::completed; }
            else {
              // The replacement already happened, so nothing is rolled back: both base
              // forms report the externally changed target the same way (T-054).
              rollback();
              item.outcome = RecoveryOutcome::failed; item.error = base_changed(); item.detail = "Committed target changed; target left untouched";
            }
          } else if (file_exists(paths.temp)) {
            auto source = wait_for_scanner([&] { return NativeFile::open(paths.temp, true); }); asset_zip::ReadBudget budget(UINT64_MAX);
            if (identical(source, *row.verified) && (!row.base || matches_base(paths.target, row.base, budget, options.zip_limits)) &&
                (!row.base || !row.base->file_sha256 || matches_file_base(preserved_path(root, row), *row.base))) {
              if (!row.base && file_exists(paths.target) && std::filesystem::equivalent(paths.temp,paths.target)) {
                source->close(); remove_file(paths.temp);
              } else {
                bool moved = false;
                try {
                  publish_with_retry(paths.root, paths.target, options.hooks, !row.base, moved, [&] {
                    return replace_file(source, paths.target, *row.verified, row.base.has_value(), options.hooks, moved);
                  });
                }
                catch (const Error& e) {
                  if (e.message_id != "am.commit.target_exists") throw;
                  active.insert(paths.temp);
                  take(journal->remove(row.op_id));
                  item.error = e; item.outcome = RecoveryOutcome::rolled_back;
                  report.push_back(std::move(item));
                  continue;
                }
              }
              finish(row.state); item.outcome = RecoveryOutcome::completed;
            } else { source.reset(); item.detail = "Temporary file identity or base differs; target left untouched"; rollback(); }
          } else if (file_exists(paths.target) && identical(NativeFile::open(paths.target), *row.verified)) { finish(row.state); item.outcome = RecoveryOutcome::already_committed; }
          else { item.detail = "Target is not the verified new file; target left untouched"; rollback(); }
        }
      } catch (const Error& e) { item.outcome = RecoveryOutcome::failed; item.error = e; }
      catch (const std::bad_alloc&) { item.outcome = RecoveryOutcome::failed; item.error = oom(); }
      catch (const std::exception& e) { item.outcome = RecoveryOutcome::failed; item.error = io(e.what()); }
      catch (...) { item.outcome = RecoveryOutcome::failed; item.error = io("Unknown recovery callback exception"); }
      AM_LOG(info, "storage.commit", "commit.recovered", "Commit recovered",
             {{"op_id", item.op_id}, {"outcome", std::string(outcome_name(item.outcome))}});
      report.push_back(std::move(item));
    }
    const auto directory = normalized(root / ".am/.am-tmp");
    if (!inside(normalized(root), directory)) fail(Errc::invalid_argument, "am.commit.invalid_path", "Temporary directory is outside library");
    for (const auto& row : take(journal->list())) {
      if (!lifecycle_kind(row.kind) && uuid4(row.asset_id) && uuid4(row.op_id))
        active.insert(directory / (row.asset_id + "." + row.op_id + ".zip"));
    }
    std::vector<std::filesystem::directory_entry> restore_inputs;
    if (file_exists(directory)) for (const auto& entry : std::filesystem::directory_iterator(am::paths::native(directory))) {
      constexpr std::u8string_view prefix = u8"restore-input-";
      const auto name = entry.path().filename().u8string();
      if (name.starts_with(prefix) && uuid4(std::string(name.begin()+prefix.size(),name.end()))) {
        restore_inputs.push_back(entry);
        continue;
      }
      if (entry.path().extension() != ".zip" || active.contains(normalized(entry.path()))) continue;
      RecoveryItem item; item.path = entry.path();
      try {
        auto file = NativeFile::open(entry.path(), true, true);
        const auto modified = std::chrono::system_clock::time_point(std::chrono::duration_cast<std::chrono::system_clock::duration>(std::chrono::nanoseconds(file->mtime_ns)));
        if (options.preserve_orphans) { item.outcome = RecoveryOutcome::skipped; item.detail = options.orphan_reason; }
        else if (options.now - modified < options.orphan_age) { item.outcome = RecoveryOutcome::skipped; item.detail = "Orphan is younger than retention age"; }
        else {
#ifdef _WIN32
          FILE_DISPOSITION_INFO disposition{TRUE}; if (!SetFileInformationByHandle(file->handle, FileDispositionInfo, &disposition, sizeof(disposition))) throw io("Delete orphan failed"); file->close();
#else
          remove_file(entry.path());
          sync_directory(directory, options.hooks);
#endif
          item.outcome = RecoveryOutcome::cleaned;
        }
      } catch (const Error& e) { item.outcome = e.code == Errc::locked ? RecoveryOutcome::skipped : RecoveryOutcome::failed; item.error = e; }
      catch (const std::exception& e) { item.outcome = RecoveryOutcome::failed; item.error = io(e.what()); }
      report.push_back(std::move(item));
    }
    auto recover_area = [&](const std::filesystem::directory_entry& area, bool restore_input) {
      // Links and junctions are never followed: cleanup must stay inside the library.
      if (area.symlink_status().type() != std::filesystem::file_type::directory) return;
      RecoveryItem item; item.path = area.path();
      try {
        if (restore_input) {
          const auto node = take(paths::node_info(area.path()));
          if (node.kind != paths::NodeKind::directory || node.reparse_tag || node.cloud_placeholder) return;
        }
        // Probe the lease before inspecting a live tree. Keep the exclusive
        // flock through removal on POSIX. Legacy areas have no marker.
        const auto marker = area.path() / ".lease";
        std::shared_ptr<NativeFile> lease;
        if (std::filesystem::symlink_status(marker).type() == std::filesystem::file_type::regular) {
          try { lease = NativeFile::open(marker, true, true); }
          catch (const Error& e) {
            // Selective restore opens its own catalog with this lease held.
            // A live input is not an orphan or an incomplete recovery.
            if (restore_input && e.code == Errc::locked) return;
            throw;
          }
#ifdef _WIN32
          lease->close();
#endif
        }
        // Age is measured from the newest entry; the shift keeps options.now authoritative without clock_cast.
        auto newest = std::filesystem::last_write_time(area.path());
        std::vector<Path> files;
        for (const auto& e : std::filesystem::recursive_directory_iterator(area.path())) {
          if (restore_input) {
            if (e.path() != marker && e.path().filename() != "userdata.sqlite") return;
            const auto node = take(paths::node_info(e.path()));
            if (node.kind != paths::NodeKind::file || node.reparse_tag || node.cloud_placeholder) return;
          }
          newest = (std::max)(newest, e.last_write_time());
          if (e.is_regular_file() && (!lease || e.path()!=marker)) files.push_back(e.path());
        }
        const auto age = std::chrono::duration_cast<std::chrono::seconds>(std::filesystem::file_time_type::clock::now() - newest) +
                         std::chrono::duration_cast<std::chrono::seconds>(options.now - std::chrono::system_clock::now());
        if (options.preserve_orphans) { item.outcome = RecoveryOutcome::skipped; item.detail = options.orphan_reason; }
        else if (age < options.orphan_age) { item.outcome = RecoveryOutcome::skipped; item.detail = "Orphan is younger than retention age"; }
        else {
#ifdef _WIN32
          // A reader opened after this probe will still deny deletion by name.
          for (const auto& file : files) NativeFile::open(file, true, true)->close();
#else
          // POSIX unlink ignores flock. Exclude cooperating readers until removal completes.
          std::vector<std::shared_ptr<NativeFile>> held;
          held.reserve(files.size());
          for (const auto& file : files) held.push_back(NativeFile::open(file, true, true));
#endif
          std::error_code failed; std::filesystem::remove_all(area.path(), failed);
          if (failed) throw io("Remove orphan temporary area failed: " + failed.message());
          sync_directory(area.path().parent_path(), options.hooks);
          item.outcome = RecoveryOutcome::cleaned;
        }
      } catch (const Error& e) { item.outcome = e.code == Errc::locked ? RecoveryOutcome::skipped : RecoveryOutcome::failed; item.error = e; }
      catch (const std::exception& e) { item.outcome = RecoveryOutcome::failed; item.error = io(e.what()); }
      report.push_back(std::move(item));
    };
    for (const auto& area : restore_inputs) recover_area(area, true);
    // T-032: import scans and attempts keep nested-archive temporaries in .am-tmp/import/<uuid>/.
    const auto areas = directory / "import";
    if (file_exists(areas)) for (const auto& area : std::filesystem::directory_iterator(am::paths::native(areas)))
      recover_area(area, false);
    return report;
  } catch (const Error& e) { return e; } catch (const std::bad_alloc&) { return oom(); } catch (const std::exception& e) { return io(e.what()); }
  catch (...) { return io("Unknown recovery journal exception"); }
}
}  // namespace am::commit
