#include "am/storage/asset_zip/source.hpp"
#include "am/foundation/paths.hpp"
#include <algorithm>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
namespace am::asset_zip {
namespace {
Error error(std::string detail, bool oom = false) {
  return Error::make(oom ? Errc::resource_exhausted : Errc::io_error, "ZIP source access failed", std::move(detail))
      .in("storage.asset_zip").op("zip.source").id(oom ? "am.zip.out_of_memory" : "am.zip.io_error");
}
struct MemorySource final : RandomAccessSource {
  std::vector<std::byte> bytes;
  explicit MemorySource(std::vector<std::byte> data) : bytes(std::move(data)) {}
  std::uint64_t size() const noexcept override { return bytes.size(); }
  Result<std::size_t> read_at(std::uint64_t offset, std::span<std::byte> out) const override {
    if (offset >= bytes.size()) return std::size_t{0};
    const auto n = std::min(out.size(), bytes.size() - static_cast<std::size_t>(offset));
    if (n) std::memcpy(out.data(), bytes.data() + static_cast<std::size_t>(offset), n);
    return n;
  }
};
struct ImportSource final : RandomAccessSource {
  std::shared_ptr<const paths::OpenedFile> file;
  std::uint64_t size() const noexcept override { return file->identity().size; }
  std::optional<std::int64_t> file_mtime_ns() const noexcept override { return file->identity().mtime_ns; }
  Result<std::size_t> read_at(std::uint64_t offset,std::span<std::byte> out) const override {
#ifdef AM_T090
    t090::Scope timer(t090::read);
#endif
    auto result=file->read_at(offset,out);
#ifdef AM_T090
    if (result && t090::current) t090::current->cells[t090::current->step][t090::read].bytes += *result;
#endif
    if (!result) return error("Read failed").caused_by(result.error());
    return result;
  }
};
struct FileSource final : RandomAccessSource {
  std::uint64_t length = 0;
  std::int64_t modified_ns = 0;
  mutable std::mutex mutex;
#ifdef _WIN32
  HANDLE handle = INVALID_HANDLE_VALUE;
  ~FileSource() override { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
#else
  int handle = -1;
  ~FileSource() override { if (handle != -1) ::close(handle); }
#endif
  std::uint64_t size() const noexcept override { return length; }
  std::optional<std::int64_t> file_mtime_ns() const noexcept override { return modified_ns; }
  Result<std::size_t> read_at(std::uint64_t offset, std::span<std::byte> out) const override {
    try {
#ifdef AM_T094
      t094::Scope waiting(t094::wait);
#endif
      std::lock_guard lock(mutex);
#ifdef AM_T094
      t094::Scope reading(t094::read, out.size());
#endif
      if (offset >= length || out.empty()) return std::size_t{0};
#ifdef _WIN32
      if (offset > static_cast<std::uint64_t>(std::numeric_limits<LONGLONG>::max())) return error("File offset is not representable");
      LARGE_INTEGER position{}; position.QuadPart = static_cast<LONGLONG>(offset);
      if (!SetFilePointerEx(handle, position, nullptr, FILE_BEGIN)) return error("SetFilePointerEx error=" + std::to_string(GetLastError()));
      const auto count = static_cast<DWORD>(std::min<std::uint64_t>({out.size(), length - offset, MAXDWORD}));
#ifdef AM_T090
      t090::Scope timer(t090::read, count);
#endif
      DWORD done = 0;
      if (!ReadFile(handle, out.data(), count, &done, nullptr)) return error("ReadFile error=" + std::to_string(GetLastError()));
      return static_cast<std::size_t>(done);
#else
      const auto count = std::min<std::uint64_t>({out.size(), length - offset, std::numeric_limits<ssize_t>::max()});
      ssize_t done;
      do { done = ::pread(handle, out.data(), count, static_cast<off_t>(offset)); } while (done < 0 && errno == EINTR);
      if (done < 0) return error("pread error=" + std::to_string(errno));
      return static_cast<std::size_t>(done);
#endif
    } catch (const std::bad_alloc&) { return error("Allocation failed", true); }
    catch (const std::exception& e) { return error(e.what()); }
  }
};
}
Result<std::shared_ptr<const RandomAccessSource>> memory_source(std::vector<std::byte> bytes) {
  try {
    std::shared_ptr<const RandomAccessSource> source = std::make_shared<MemorySource>(std::move(bytes));
    return source;
  } catch (const std::bad_alloc&) { return error("Allocation failed", true); }
}
Result<std::shared_ptr<const RandomAccessSource>> import_source(const std::filesystem::path& path,bool share_delete) {
  try {
    auto file=paths::open_source(path,share_delete);
    if (!file) return error("Cannot open import source").caused_by(file.error());
    auto input=std::make_shared<ImportSource>();
    input->file=std::move(*file);
    std::shared_ptr<const RandomAccessSource> result=std::move(input);
    return result;
  } catch (const std::bad_alloc&) { return error("Allocation failed",true); }
}
Result<std::shared_ptr<const RandomAccessSource>> file_source(const std::filesystem::path& path) {
  return file_source(path, false);
}
Result<std::shared_ptr<const RandomAccessSource>> file_source(const std::filesystem::path& path, bool share_delete) {
  paths::FileIdentity ignored;
  return file_source(path, share_delete, ignored);
}
Result<std::shared_ptr<const RandomAccessSource>> file_source(const std::filesystem::path& path, bool share_delete,
                                                              paths::FileIdentity& identity) {
  try {
    auto source = std::make_shared<FileSource>();
    const auto native = paths::native(std::filesystem::absolute(path));
#ifdef _WIN32
    source->handle = CreateFileW(native.c_str(), GENERIC_READ, FILE_SHARE_READ | (share_delete ? FILE_SHARE_DELETE : 0), nullptr, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, nullptr);
    if (source->handle == INVALID_HANDLE_VALUE) return error("CreateFileW error=" + std::to_string(GetLastError()));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(source->handle, &info)) return error("GetFileInformationByHandle failed");
    source->length = (std::uint64_t{info.nFileSizeHigh} << 32) | info.nFileSizeLow;
    const auto time = (std::uint64_t{info.ftLastWriteTime.dwHighDateTime} << 32) | info.ftLastWriteTime.dwLowDateTime;
    source->modified_ns = static_cast<std::int64_t>((time - 116444736000000000ULL) * 100);
    identity = {info.dwVolumeSerialNumber, (std::uint64_t{info.nFileIndexHigh} << 32) | info.nFileIndexLow,
                source->length, source->modified_ns};
#else
    (void)share_delete;
    source->handle = ::open(native.c_str(), O_RDONLY | O_CLOEXEC);
    if (source->handle < 0) return error("open error=" + std::to_string(errno));
    if (::flock(source->handle, LOCK_SH | LOCK_NB) != 0) return error("flock error=" + std::to_string(errno));
    struct stat info{};
    if (::fstat(source->handle, &info) || info.st_size < 0) return error("fstat failed");
    source->length = static_cast<std::uint64_t>(info.st_size);
    source->modified_ns = static_cast<std::int64_t>(info.st_mtim.tv_sec) * 1000000000 + info.st_mtim.tv_nsec;
    identity = {static_cast<std::uint64_t>(info.st_dev), static_cast<std::uint64_t>(info.st_ino),
                source->length, source->modified_ns};
#endif
    std::shared_ptr<const RandomAccessSource> result = std::move(source);
    return result;
  } catch (const std::bad_alloc&) { return error("Allocation failed", true); }
  catch (const std::exception& e) { return error(e.what()); }
}
}  // namespace am::asset_zip
