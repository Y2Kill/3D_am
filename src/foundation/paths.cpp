#include "am/foundation/paths.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <limits>
#include <new>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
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

MappedPath ZipPathMapper::map(std::string_view source_path) {
  const std::string norm = normalize_source_path(source_path);
  RenameReason reason = RenameReason::none;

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
