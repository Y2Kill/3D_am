#include "am/foundation/paths.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <limits>
#include <mutex>
#include <new>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#else
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "am/foundation/unicode.hpp"

namespace am::paths {
namespace {

std::vector<std::string> split(std::string_view s) {
  std::vector<std::string> parts;
  std::size_t start = 0;
  for (std::size_t i = 0; i <= s.size(); ++i) {
    if (i == s.size() || s[i] == '/') {
      if (i > start) parts.emplace_back(s.substr(start, i - start));
      start = i + 1;
    }
  }
  return parts;
}

// NFC + Unicode simple case folding for collision comparison (ADR-0035 p.8).
std::string fold(std::string_view s) {
  return unicode::path_collision_key(s);
}

bool forbidden_filename_byte(char ch) {
  return static_cast<unsigned char>(ch) < 0x20 || ch == '<' || ch == '>' || ch == ':' ||
         ch == '"' || ch == '|' || ch == '?' || ch == '*' || ch == '\\';
}

bool sanitize_component(std::string& c) {
  bool changed = false;
  for (auto& ch : c) {
    if (forbidden_filename_byte(ch)) {
      ch = '_';
      changed = true;
    }
  }
  // Windows silently strips trailing dots/spaces ("STL Files for 3D Printing "
  // exists in the reference collection!) — make them explicit.
  while (!c.empty() && (c.back() == ' ' || c.back() == '.')) {
    c.pop_back();
    changed = true;
  }
  if (c.empty()) {
    c = "_";
    changed = true;
  }
  return changed;
}

std::string hex8(std::uint64_t v) {
  std::array<char, 9> buf{};
  std::snprintf(buf.data(), buf.size(), "%08x", static_cast<unsigned>(v & 0xFFFFFFFFu));
  return std::string(buf.data(), 8);
}

std::pair<std::string, std::string> split_ext(const std::string& name) {
  auto dot = name.rfind('.');
  auto slash = name.rfind('/');
  if (dot == std::string::npos || dot == 0 || name.size() - dot > 16 ||
      (slash != std::string::npos && dot < slash + 2))
    return {name, {}};
  return {name.substr(0, dot), name.substr(dot)};
}

// create() guarantees room for the tag and at least one byte of stem.
std::size_t stem_budget(std::size_t root_bytes, std::string& stem, std::string& ext) {
  const auto available = ZipPathMapper::kMaxZipPathBytes - root_bytes - ZipPathMapper::kCollisionTagBytes;
  if (ext.size() >= available) {
    stem += ext;
    ext.clear();
  }
  return available - ext.size();
}

void shorten_stem(std::string& stem, std::size_t budget) {
  stem = truncate_utf8(stem, budget);
  while (!stem.empty() && (stem.back() == '/' || stem.back() == ' ' || stem.back() == '.')) stem.pop_back();
  if (stem.empty()) stem = "_";
}

}  // namespace

std::filesystem::path native(const std::filesystem::path& p) {
#ifdef _WIN32
  std::wstring s = p.wstring();
  if (s.rfind(L"\\\\?\\", 0) == 0) return p;
  std::replace(s.begin(), s.end(), L'/', L'\\');
  if (s.rfind(L"\\\\", 0) == 0) return std::filesystem::path(L"\\\\?\\UNC\\" + s.substr(2));
  if (s.size() >= 3 && s[1] == L':' && s[2] == L'\\') return std::filesystem::path(L"\\\\?\\" + s);
  return std::filesystem::path(s);  // relative: caller must absolutize first
#else
  return p;
#endif
}

std::optional<std::u16string> mount_point_target(std::span<const std::byte> data) noexcept {
  try {
    // REPARSE_DATA_BUFFER: tag(4) length(2) reserved(2), then MountPointReparseBuffer:
    // substitute offset/length, print offset/length (2 bytes each), PathBuffer.
    auto u16 = [&](std::size_t at) {
      return static_cast<std::uint16_t>(std::to_integer<unsigned>(data[at]) | (std::to_integer<unsigned>(data[at + 1]) << 8));
    };
    constexpr std::size_t header = 8, path_buffer = 16;
    if (data.size() < path_buffer) return std::nullopt;
    const auto tag = static_cast<std::uint32_t>(u16(0)) | (static_cast<std::uint32_t>(u16(2)) << 16);
    if (tag != 0xa0000003u || header + u16(4) > data.size()) return std::nullopt;
    const std::size_t offset = u16(8), length = u16(10);
    if (offset % 2 || length % 2 || path_buffer + offset + length > header + u16(4)) return std::nullopt;
    std::u16string result;
    for (std::size_t i = 0; i < length; i += 2) result.push_back(static_cast<char16_t>(u16(path_buffer + offset + i)));
    return result;
  } catch (...) {
    return std::nullopt;
  }
}
bool is_volume_guid_target(std::u16string_view target) noexcept {
  constexpr std::u16string_view prefix = u"\\??\\Volume{";
  if (target.size() != prefix.size() + 36 + 2 || !target.starts_with(prefix) || !target.ends_with(u"}\\")) return false;
  const auto guid = target.substr(prefix.size(), 36);
  for (std::size_t i = 0; i < guid.size(); ++i) {
    const auto c = guid[i];
    const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
    const bool hex = (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f') || (c >= u'A' && c <= u'F');
    if (dash ? c != u'-' : !hex) return false;
  }
  return true;
}
NodeInfo classify_windows_node(const WindowsNodeData& data) noexcept {
  // Win32 constants are kept numeric so the pure mapping is portable.
  constexpr std::uint32_t directory = 0x10, reparse = 0x400;
  constexpr std::uint32_t recall_data = 0x400000, recall_open = 0x40000, offline = 0x1000;
  const bool mounted = (data.attributes & reparse) && (data.attributes & directory) &&
                       data.reparse_tag == 0xa0000003u && data.volume_mount_point;
  const bool link = !mounted && (data.attributes & reparse) && (data.reparse_tag == 0xa000000cu ||
                                                    data.reparse_tag == 0xa0000003u || data.reparse_tag == 0xa000001du);
  NodeInfo result;
  result.kind = link ? NodeKind::link : (data.attributes & directory) ? NodeKind::directory : NodeKind::file;
  result.volume_mount_point = mounted;
  if (data.attributes & reparse) result.reparse_tag = data.reparse_tag;
  result.cloud_placeholder =
      result.kind == NodeKind::file && (data.attributes & (recall_data | recall_open | offline)) != 0;
  result.size = data.size;
  result.mtime_ns = data.mtime_ns;
  return result;
}
Result<WindowsNodeData> windows_node_data(const std::filesystem::path& path) {
#ifdef _WIN32
  try {
    auto failure = [](DWORD code) {
      return Error::make(
                 code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND ? Errc::not_found : Errc::io_error,
                 "Node metadata unavailable", std::to_string(code))
          .in("foundation.paths")
          .id("am.paths.node_unavailable");
    };
    WIN32_FIND_DATAW found{};
    const auto query = FindFirstFileW(native(path).c_str(), &found);
    if (query != INVALID_HANDLE_VALUE) {
      FindClose(query);
    } else {
      // FindFirstFile does not accept volume roots. A metadata-only handle also supports them.
      const auto handle =
          CreateFileW(native(path).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                      OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
      if (handle == INVALID_HANDLE_VALUE) return failure(GetLastError());
      BY_HANDLE_FILE_INFORMATION basic{};
      FILE_ATTRIBUTE_TAG_INFO tag{};
      const bool ok = GetFileInformationByHandle(handle, &basic) &&
                      GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &tag, sizeof(tag));
      const auto code = GetLastError();
      CloseHandle(handle);
      if (!ok) return failure(code);
      found.dwFileAttributes = tag.FileAttributes;
      found.dwReserved0 = tag.ReparseTag;
      found.nFileSizeHigh = basic.nFileSizeHigh;
      found.nFileSizeLow = basic.nFileSizeLow;
      found.ftLastWriteTime = basic.ftLastWriteTime;
    }
    WindowsNodeData result;
    result.attributes = found.dwFileAttributes;
    result.reparse_tag = found.dwReserved0;
    if ((result.attributes & FILE_ATTRIBUTE_REPARSE_POINT) && result.reparse_tag == IO_REPARSE_TAG_MOUNT_POINT) {
      // Junctions and volume mount points share one tag; only the target differs.
      std::vector<std::byte> buffer(MAXIMUM_REPARSE_DATA_BUFFER_SIZE);
      const auto handle =
          CreateFileW(native(path).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                      OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
      if (handle != INVALID_HANDLE_VALUE) {
        DWORD returned = 0;
        const bool ok = DeviceIoControl(handle, FSCTL_GET_REPARSE_POINT, nullptr, 0, buffer.data(),
                                        static_cast<DWORD>(buffer.size()), &returned, nullptr);
        CloseHandle(handle);
        if (ok) {
          const auto target = mount_point_target(std::span(buffer.data(), returned));
          result.volume_mount_point = target && is_volume_guid_target(*target);
        }
      }
      // An unreadable target stays a junction: the conservative classification.
    }
    result.size = (static_cast<std::uint64_t>(found.nFileSizeHigh) << 32) | found.nFileSizeLow;
    const auto ticks =
        (static_cast<std::uint64_t>(found.ftLastWriteTime.dwHighDateTime) << 32) | found.ftLastWriteTime.dwLowDateTime;
    constexpr std::uint64_t epoch = 116444736000000000ull;
    const auto magnitude = ticks >= epoch ? ticks - epoch : epoch - ticks;
    if (magnitude <= static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)() / 100))
      result.mtime_ns =
          ticks >= epoch ? static_cast<std::int64_t>(magnitude * 100) : -static_cast<std::int64_t>(magnitude * 100);
    return result;
  } catch (...) {
    return Error::make(Errc::io_error, "Node metadata unavailable")
        .in("foundation.paths")
        .id("am.paths.node_unavailable");
  }
#else
  (void)path;
  return Error::make(Errc::unsupported, "Windows node metadata is unavailable on this platform")
      .in("foundation.paths")
      .id("am.paths.node_unavailable");
#endif
}
namespace {
using Path = std::filesystem::path;
Error source_error() {
  return Error::make(Errc::io_error,"Cannot safely access source").in("foundation.paths").id("am.paths.node_unavailable");
}
#ifdef _WIN32
struct CloseNative {
  void operator()(void* handle) const noexcept { CloseHandle(handle); }
};
using Handle=std::unique_ptr<void,CloseNative>;
Handle checked_handle(const Path& path, bool directory, bool share_delete=false) {
  // NTFS records the share mode only for data or delete access. An attribute-only
  // directory handle would not stop a rename, so pins request FILE_LIST_DIRECTORY
  // and leave out FILE_SHARE_DELETE. Writers may still add entries.
  auto raw=CreateFileW(native(path).c_str(),directory?FILE_LIST_DIRECTORY|FILE_READ_ATTRIBUTES:GENERIC_READ,
      FILE_SHARE_READ | (directory?FILE_SHARE_WRITE:0) | (share_delete?FILE_SHARE_DELETE:0),nullptr,OPEN_EXISTING,
      FILE_FLAG_OPEN_REPARSE_POINT | (directory?FILE_FLAG_BACKUP_SEMANTICS:FILE_FLAG_RANDOM_ACCESS),nullptr);
  if (raw==INVALID_HANDLE_VALUE) throw source_error();
  Handle handle(raw);
  FILE_ATTRIBUTE_TAG_INFO tag{};
  if (GetFileType(raw)!=FILE_TYPE_DISK || !GetFileInformationByHandleEx(raw,FileAttributeTagInfo,&tag,sizeof(tag)))
    throw source_error();
  WindowsNodeData data;
  data.attributes=tag.FileAttributes;
  data.reparse_tag=tag.ReparseTag;
  if ((tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && tag.ReparseTag==IO_REPARSE_TAG_MOUNT_POINT) {
    std::array<std::byte,MAXIMUM_REPARSE_DATA_BUFFER_SIZE> buffer{};
    DWORD count=0;
    if (DeviceIoControl(raw,FSCTL_GET_REPARSE_POINT,nullptr,0,buffer.data(),static_cast<DWORD>(buffer.size()),&count,nullptr)) {
      const auto target=mount_point_target(std::span(buffer).first(count));
      data.volume_mount_point=target && is_volume_guid_target(*target);
    }
  }
  const auto info=classify_windows_node(data);
  if (info.kind!=(directory?NodeKind::directory:NodeKind::file) || info.cloud_placeholder ||
      ((tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(tag.ReparseTag) &&
       !info.volume_mount_point)) throw source_error();
  return handle;
}
Path absolute_source(const Path& path) {
  auto full=std::filesystem::absolute(path).make_preferred().native();
  if (full.starts_with(L"\\\\?\\UNC\\")) full=L"\\\\"+full.substr(8);
  else if (full.starts_with(L"\\\\?\\")) full.erase(0,4);
  return Path(full);
}
// A non-delete-sharing handle pins each checked component until the leaf
// has been opened, or until directory enumeration has ended.
auto pin_directory(const Path& path) {
  std::vector<Handle> pins;
  auto current=path.root_path();
  for (const auto& component:path.relative_path()) {
    if (component.empty()) continue;
    if (component=="." || component=="..") throw source_error();
    current/=component;
    pins.push_back(checked_handle(current,true));
  }
  return pins;
}
#else
struct Handle {
  int fd=-1;
  explicit Handle(int value) : fd(value) { if (fd<0) throw source_error(); }
  Handle(Handle&& other) noexcept : fd(other.fd) { other.fd=-1; }
  Handle(const Handle&)=delete;
  ~Handle() { if(fd>=0) ::close(fd); }
};
Path absolute_source(const Path& path) { return std::filesystem::absolute(path); }
Handle pin_directory(const Path& path) {
  constexpr int flags=O_CLOEXEC|O_DIRECTORY|O_NOFOLLOW|
#ifdef O_PATH
      O_PATH;
#else
      O_RDONLY;
#endif
  Handle current(::open("/",flags));
  for (const auto& component:path.relative_path()) {
    if (component.empty()) continue;
    if (component=="." || component=="..") throw source_error();
    Handle child(::openat(current.fd,component.c_str(),flags));
    std::swap(current.fd,child.fd);
  }
  return current;
}
#endif
class Source final : public OpenedFile {
  Handle handle_;
  FileIdentity identity_;
#ifdef _WIN32
  mutable std::mutex mutex_;
#endif
 public:
  explicit Source(Handle handle) : handle_(std::move(handle)) {
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle_.get(),&info)) throw source_error();
    identity_.volume=info.dwVolumeSerialNumber;
    identity_.file=(std::uint64_t{info.nFileIndexHigh}<<32)|info.nFileIndexLow;
    identity_.size=(std::uint64_t{info.nFileSizeHigh}<<32)|info.nFileSizeLow;
    const auto ticks=(std::uint64_t{info.ftLastWriteTime.dwHighDateTime}<<32)|info.ftLastWriteTime.dwLowDateTime;
    identity_.mtime_ns=static_cast<std::int64_t>((ticks-116444736000000000ULL)*100);
#else
    struct stat info{};
    if (::fstat(handle_.fd,&info) || !S_ISREG(info.st_mode) || info.st_size<0 ||
        ::flock(handle_.fd,LOCK_SH|LOCK_NB)) throw source_error();
    identity_.volume=info.st_dev;
    identity_.file=info.st_ino;
    identity_.size=static_cast<std::uint64_t>(info.st_size);
    identity_.mtime_ns=static_cast<std::int64_t>(static_cast<std::uint64_t>(info.st_mtim.tv_sec)*1000000000ULL+
                                                static_cast<std::uint64_t>(info.st_mtim.tv_nsec));
#endif
  }
  FileIdentity identity() const noexcept override { return identity_; }
  Result<std::size_t> read_at(std::uint64_t offset,std::span<std::byte> output) const override {
    if (offset>=identity_.size || output.empty()) return std::size_t{0};
    const auto size=(std::min<std::uint64_t>)(identity_.size-offset,output.size());
#ifdef _WIN32
    std::lock_guard lock(mutex_);
    LARGE_INTEGER pos{};
    pos.QuadPart=static_cast<LONGLONG>(offset);
    DWORD count=0;
    if (!SetFilePointerEx(handle_.get(),pos,nullptr,FILE_BEGIN) ||
        !ReadFile(handle_.get(),output.data(),static_cast<DWORD>((std::min<std::uint64_t>)(size,MAXDWORD)),&count,nullptr))
      return source_error();
#else
    ssize_t count;
    do { count=::pread(handle_.fd,output.data(),size,static_cast<off_t>(offset)); } while (count<0 && errno==EINTR);
    if (count<0) return source_error();
#endif
    return static_cast<std::size_t>(count);
  }
};
} // namespace
Result<std::shared_ptr<const OpenedFile>> open_source(const Path& path,bool share_delete) {
  try {
    const auto file=absolute_source(path);
    auto parents=pin_directory(file.parent_path());
#ifdef _WIN32
    auto handle=checked_handle(file,false,share_delete);
#else
    (void)share_delete;
    Handle handle(::openat(parents.fd,file.filename().c_str(),O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW));
#endif
    std::shared_ptr<const OpenedFile> source=std::make_shared<Source>(std::move(handle));
    return source;
  } catch (const Error& e) { return e; }
  catch (...) { return source_error(); }
}
Result<void> visit_directory(const Path& path,const std::function<void(const Path&)>& visit) {
  try {
    const auto directory=absolute_source(path);
    auto pins=pin_directory(directory);
#ifdef _WIN32
    for (const auto& entry:std::filesystem::directory_iterator(native(directory))) visit(entry.path().filename());
#else
    Handle fd(::openat(pins.fd,".",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW));
    const auto close=[](DIR* d){ ::closedir(d); };
    std::unique_ptr<DIR,decltype(close)> stream(::fdopendir(fd.fd));
    if (!stream) return source_error();
    fd.fd=-1;
    for (;;) {
      errno=0;
      const auto entry=::readdir(stream.get());
      if (!entry) {
        if (errno) return source_error();
        break;
      }
      const std::string_view name(entry->d_name);
      if (name!="." && name!="..") visit(Path(name));
    }
#endif
    return {};
  } catch (const Error& e) { return e; }
  catch (...) { return source_error(); }
}

Result<NodeInfo> node_info(const std::filesystem::path& path) {
#ifdef _WIN32
  auto data = windows_node_data(path);
  if (!data) return data.error();
  return classify_windows_node(*data);
#else
  try {
    std::error_code error;
    const auto status = std::filesystem::symlink_status(path, error);
    if (error || !std::filesystem::exists(status))
      return Error::make(Errc::io_error, "Node metadata unavailable", error.message())
          .in("foundation.paths")
          .id("am.paths.node_unavailable");
    NodeInfo result;
    result.kind = std::filesystem::is_symlink(status)        ? NodeKind::link
                  : std::filesystem::is_directory(status)    ? NodeKind::directory
                  : std::filesystem::is_regular_file(status) ? NodeKind::file
                                                             : NodeKind::other;
    if (result.kind != NodeKind::link) {
      const auto modified = std::filesystem::last_write_time(path, error);
      if (error)
        return Error::make(Errc::io_error, "Node metadata unavailable", error.message())
            .in("foundation.paths")
            .id("am.paths.node_unavailable");
      result.mtime_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::filesystem::file_time_type::clock::to_sys(modified).time_since_epoch())
                            .count();
      if (result.kind == NodeKind::file) {
        result.size = std::filesystem::file_size(path, error);
        if (error)
          return Error::make(Errc::io_error, "Node metadata unavailable", error.message())
              .in("foundation.paths")
              .id("am.paths.node_unavailable");
      }
    }
    return result;
  } catch (...) {
    return Error::make(Errc::io_error, "Node metadata unavailable")
        .in("foundation.paths")
        .id("am.paths.node_unavailable");
  }
#endif
}

std::string normalize_source_path(std::string_view original) {
  std::string s(original);
  std::replace(s.begin(), s.end(), '\\', '/');
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    if (c == '/' && (out.empty() || out.back() == '/')) continue;
    out.push_back(c);
  }
  while (out.rfind("./", 0) == 0) out.erase(0, 2);
  if (!out.empty() && out.back() == '/') out.pop_back();
  return out;
}

Result<void> check_container_path(std::string_view path) {
  return check_container_path(path, ContainerPathProfile::asset);
}
Result<void> check_container_path(std::string_view path, ContainerPathProfile profile) {
  try {
    auto invalid = [](std::string detail) -> Result<void> {
      return Error::make(Errc::invalid_argument, "Invalid container path", std::move(detail))
          .in("foundation.paths").id("am.paths.invalid_container_path");
    };
    if (profile == ContainerPathProfile::asset) {
      if (path.empty() || path.size() > ZipPathMapper::kMaxZipPathBytes) return invalid("Empty path or path exceeds 200 bytes");
    } else if (path.empty() || path.size() > 65535) return invalid("Empty path or path exceeds ZIP name field");
    if (!unicode::is_valid_utf8(path)) return invalid("Path is not valid UTF-8");
    if (profile == ContainerPathProfile::asset) {
      auto normalized = unicode::nfc(path);
      if (!normalized) return normalized.error();
      if (*normalized != path) return invalid("Path is not NFC");
    }
    for (std::size_t start = 0; start <= path.size();) {
      const auto slash = path.find('/', start);
      const auto stop = slash == std::string_view::npos ? path.size() : slash;
      const auto part = path.substr(start, stop - start);
      if (part.empty() || part == "." || part == "..") return invalid("Empty, dot or parent component");
      for (std::size_t i = 0; i < part.size(); ++i) {
        // The mapper's byte policy is shared. The strict reader additionally
        // rejects DEL/C1 controls without changing historical import mapping.
        if (forbidden_filename_byte(part[i]) || part[i] == '\x7f' ||
            (static_cast<unsigned char>(part[i]) == 0xc2 && i + 1 < part.size() &&
             static_cast<unsigned char>(part[i + 1]) >= 0x80 && static_cast<unsigned char>(part[i + 1]) <= 0x9f))
          return invalid("Forbidden filename character or control");
      }
      if (part.back() == '.' || part.back() == ' ') return invalid("Trailing dot or space");
      if (is_reserved_windows_name(part)) return invalid("Reserved Windows name");
      if (slash == std::string_view::npos) break;
      start = slash + 1;
    }
    return {};
  } catch (const std::bad_alloc&) {
    Error error;
    error.code = Errc::resource_exhausted;
    error.component = "foundation.paths";
    error.message_id = "am.paths.out_of_memory";
    return error;
  }
}

std::string_view to_string(RenameReason r) {
  switch (r) {
    case RenameReason::none: return "none";
    case RenameReason::path_too_long: return "path_too_long";
    case RenameReason::invalid_chars: return "invalid_chars";
    case RenameReason::reserved_name: return "reserved_name";
    case RenameReason::collision: return "collision";
    case RenameReason::encoding: return "encoding";
  }
  return "none";
}

bool is_reserved_windows_name(std::string_view component) {
  auto stem = component.substr(0, component.find('.'));
  std::string u = fold(stem);
  static constexpr std::array<std::string_view, 4> kPlain = {"con", "prn", "aux", "nul"};
  if (std::find(kPlain.begin(), kPlain.end(), u) != kPlain.end()) return true;
  if (u.size() == 4 && (u.rfind("com", 0) == 0 || u.rfind("lpt", 0) == 0) && u[3] >= '1' && u[3] <= '9')
    return true;
  return false;
}

std::string truncate_utf8(std::string_view s, std::size_t max_bytes) {
  if (s.size() <= max_bytes) return std::string(s);
  std::size_t n = max_bytes;
  // Step back over UTF-8 continuation bytes so we never split a code point.
  while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
  return std::string(s.substr(0, n));
}

std::uint64_t fnv1a64(std::string_view s) {
  std::uint64_t h = 1469598103934665603ull;
  for (unsigned char c : s) {
    h ^= c;
    h *= 1099511628211ull;
  }
  return h;
}

ZipPathMapper::ZipPathMapper(std::string root) : root_(std::move(root)) {}

Result<ZipPathMapper> ZipPathMapper::create(std::string root) {
  try {
    if (root.empty() || root.size() > kMaxRootBytes ||
        (root.size() == kMaxRootBytes && root.back() != '/')) {
      return Error::make(Errc::invalid_argument, "Invalid ZIP path root")
          .in("foundation.paths").id("paths.invalid_root");
    }
    if (root.back() != '/') root.push_back('/');
    return ZipPathMapper(std::move(root));
  } catch (const std::bad_alloc&) {
    Error error;
    error.code = Errc::resource_exhausted;
    return error;
  }
}

static std::vector<std::string> sanitize_parts(std::string_view norm, RenameReason& reason) {
  std::vector<std::string> parts;
  for (auto& c : split(norm)) {
    if (c == "." ) { continue; }
    if (c == "..") {  // zip-slip: never climb out of the input root
      if (reason == RenameReason::none) reason = RenameReason::invalid_chars;
      parts.emplace_back("__up__");
      continue;
    }
    if (c.size() == 2 && c[1] == ':') {  // "C:" drive prefix inside archive
      if (reason == RenameReason::none) reason = RenameReason::invalid_chars;
      continue;
    }
    if (sanitize_component(c) && reason == RenameReason::none) reason = RenameReason::invalid_chars;
    if (is_reserved_windows_name(c)) {
      c.insert(0, "_");
      if (reason == RenameReason::none) reason = RenameReason::reserved_name;
    }
    parts.push_back(std::move(c));
  }
  if (parts.empty()) {
    parts.emplace_back("_");
    reason = RenameReason::invalid_chars;
  }

  return parts;
}

std::vector<std::string> sanitized_components(std::string_view original) {
  auto reason = RenameReason::none;
  return sanitize_parts(normalize_source_path(original), reason);
}

MappedPath ZipPathMapper::map(std::string_view source_path) {
  const std::string norm = normalize_source_path(source_path);
  RenameReason reason = RenameReason::none;

  const auto parts = sanitize_parts(norm, reason);
  std::string rel;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (i) rel.push_back('/');
    rel += parts[i];
  }

  const std::string tag = "~" + hex8(fnv1a64(norm));
  if (rel.size() > kMaxZipPathBytes - root_.size()) {
    // Keep the file extension and as much of the leading path as fits, then a
    // stable hash of the ORIGINAL path so different long paths stay distinct.
    auto [stem, ext] = split_ext(parts.back());
    stem = rel.substr(0, rel.size() - parts.back().size()) + stem;
    const auto budget = stem_budget(root_.size(), stem, ext);
    shorten_stem(stem, budget);
    rel = stem + tag + ext;
    reason = RenameReason::path_too_long;
  }

  std::string full = root_ + rel;
  if (!used_folded_.insert(fold(full)).second) {
    auto [stem, ext] = split_ext(rel);
    const auto budget = stem_budget(root_.size(), stem, ext);
    if (stem.size() > budget) {
      shorten_stem(stem, budget);
      reason = RenameReason::path_too_long;
    }
    for (std::uint64_t k = 0;; ++k) {
      const auto suffix = k == 0 ? tag : "~" + hex8(fnv1a64(norm + '\x1f' + std::to_string(k)));
      std::string candidate = root_ + stem + suffix + ext;
      if (used_folded_.insert(fold(candidate)).second) {
        full = std::move(candidate);
        break;
      }
    }
    if (reason == RenameReason::none) reason = RenameReason::collision;
  }
  return {std::move(full), reason};
}

}  // namespace am::paths
