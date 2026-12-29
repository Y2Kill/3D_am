#include "detail.hpp"
#include "am/foundation/unicode.hpp"
#include "am/foundation/uuid.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <stop_token>
#include <string_view>
#include <vector>
#include <iomanip>
#include <sstream>

namespace am::backup::detail {
namespace {
bool network(const Path& path) {
  auto text = u8(path);
  for (auto& c : text) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
  return text.starts_with("//?/unc/") || text.starts_with("//./") ||
         (text.starts_with("//") && !text.starts_with("//?/"));
}
std::shared_ptr<const asset_zip::RandomAccessSource> source(const Path& path, const CommonOptions& options) {
  stop(options);
  if (!safe_regular(path)) throw error(Errc::corrupt_data, "am.backup.path_invalid", u8(path));
  if (options.hooks.on_open) options.hooks.on_open(path, false);
  return take(asset_zip::file_source(path));
}
FileDigest hash(const asset_zip::RandomAccessSource& input, const CommonOptions& options) {
  auto digest = take(asset_zip::Sha256::create());
  std::array<std::byte, 65536> block{}; // bounded streaming buffer, not a format limit
  for (U64 offset = 0; offset < input.size();) {
    stop(options);
    const auto size = static_cast<std::size_t>(std::min<U64>(block.size(), input.size() - offset));
    const auto count = take(input.read_at(offset, std::span(block).first(size)));
    if (!count || count > size) throw error(Errc::io_error, "am.backup.io_error", "Unexpected EOF");
    take(digest.update(std::span(block).first(count))); offset += count;
  }
  stop(options);
  return {input.size(), hex(take(digest.finish()))};
}
} // namespace
std::string hex(const asset_zip::Sha256Digest& value) {
  constexpr char digits[] = "0123456789abcdef";
  std::string text;
  for (const auto byte : value) {
    const auto number = std::to_integer<unsigned>(byte);
    text += digits[number >> 4]; text += digits[number & 15];
  }
  return text;
}
bool safe_regular(const Path& path) {
  const auto info = paths::node_info(path);
  return info && info->kind == paths::NodeKind::file && !info->cloud_placeholder;
}
FileDigest hash_source(const asset_zip::RandomAccessSource& input, const CommonOptions& options) {
  return hash(input,options);
}
FileDigest hash_file(const Path& path, const CommonOptions& options) { return hash(*source(path, options), options); }
FileDigest copy_source(const std::shared_ptr<const asset_zip::RandomAccessSource>& input, const Path& output,
                         const CommonOptions& options, bool* source_failed) {
  stop(options);
  if (source_failed) *source_failed = false;
  if (!input) throw error(Errc::invalid_argument, "am.backup.io_error", "Missing retained source");
  if (options.hooks.on_open) options.hooks.on_open(output, true);
  auto sink = options.hooks.create_sink ? take(options.hooks.create_sink(output)) : take(asset_zip::file_sink(output));
  if (!sink) throw error(Errc::invalid_argument, "am.backup.io_error", "Missing output sink");
  try {
    auto digest = take(asset_zip::Sha256::create());
    std::array<std::byte, 65536> block{};
    for (U64 offset = 0; offset < input->size();) {
      stop(options);
      const auto wanted = static_cast<std::size_t>(std::min<U64>(block.size(), input->size() - offset));
      const auto read = input->read_at(offset, std::span(block).first(wanted));
      if (!read || !*read || *read > wanted) {
        if (source_failed) *source_failed = true;
        if (!read) throw read.error();
        throw error(Errc::io_error, "am.backup.io_error", "Unexpected source EOF");
      }
      const auto bytes = std::span<const std::byte>(block).first(*read);
      take(digest.update(bytes)); take(sink->write_at(offset, bytes)); offset += *read;
      hit(options, Point::zip_block, output, offset);
      if(options.hooks.progress)options.hooks.progress("copy_bytes",offset,input->size());
    }
    take(sink->flush()); take(sink->close());
    const FileDigest written{input->size(), hex(take(digest.finish()))};
    const auto checked = hash_file(output, options);
    if (checked.size != written.size || checked.sha256 != written.sha256)
      throw error(Errc::io_error, "am.backup.check_failed", "Written file differs from retained source");
    return written;
  } catch (...) { (void)sink->discard(); throw; }
}
std::string read_text(const Path& path, std::size_t max_bytes, const CommonOptions& options) {
  auto input = source(path, options);
  if (input->size() > max_bytes) throw error(Errc::corrupt_data, "am.backup.manifest_invalid", "Manifest byte limit");
  std::string text(static_cast<std::size_t>(input->size()), '\0');
  for (std::size_t offset = 0; offset < text.size();) {
    stop(options);
    const auto read = take(input->read_at(offset, std::as_writable_bytes(std::span(text)).subspan(offset)));
    if (!read || read > text.size() - offset) throw error(Errc::io_error, "am.backup.io_error", "Unexpected text EOF");
    offset += read;
  }
  return text;
}
void write_text(const Path& path, std::string_view text, const CommonOptions& options) {
  stop(options);
  if (options.hooks.on_open) options.hooks.on_open(path, true);
  auto sink = options.hooks.create_sink ? take(options.hooks.create_sink(path)) : take(asset_zip::file_sink(path));
  if (!sink) throw error(Errc::invalid_argument, "am.backup.io_error", "Missing output sink");
  try {
    take(sink->write_at(0, std::as_bytes(std::span(text))));
    take(sink->flush()); take(sink->close());
    auto expected = take(asset_zip::Sha256::create());
    take(expected.update(std::as_bytes(std::span(text))));
    const auto reread = hash_file(path,options);
    if (reread.size != text.size() || reread.sha256 != hex(take(expected.finish())))
      throw error(Errc::io_error,"am.backup.check_failed","Written text differs from source");
  } catch (...) { (void)sink->discard(); throw; }
}
static std::string format_timestamp(std::chrono::system_clock::time_point now, bool filename) {
  const auto seconds = std::chrono::floor<std::chrono::seconds>(now);
  const auto value = std::chrono::system_clock::to_time_t(seconds);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &value);
#else
  gmtime_r(&value, &tm);
#endif
  std::ostringstream text;
  text << std::put_time(&tm, filename ? "%Y%m%dT%H%M%SZ" : "%Y-%m-%dT%H:%M:%S");
  if (!filename) text << '.' << std::setw(3) << std::setfill('0') << std::chrono::duration_cast<std::chrono::milliseconds>(now - seconds).count() << 'Z';
  return text.str();
}
std::string timestamp(const CommonOptions& options, bool filename) {
  return format_timestamp(options.hooks.clock ? options.hooks.clock() : std::chrono::system_clock::now(), filename);
}
bool within(const Path& child, const Path& parent) {
  auto left = child.begin(), right = parent.begin();
  for (; left != child.end() && right != parent.end(); ++left, ++right) {
#ifdef _WIN32
    if (unicode::path_collision_key(u8(*left)) != unicode::path_collision_key(u8(*right))) return false;
#else
    if (*left != *right) return false;
#endif
  }
  return right == parent.end();
}
void validate_destination(const Path& source_root, const Path& destination, bool existing_directory) {
  if (network(destination)) throw error(Errc::invalid_argument, "am.backup.target_invalid");
  const auto info = paths::node_info(destination);
  if (info && (info->kind != paths::NodeKind::directory || info->cloud_placeholder))
    throw error(Errc::invalid_argument, "am.backup.target_invalid");
  if (existing_directory && !info) throw error(Errc::invalid_argument, "am.backup.target_invalid");
  const auto normalized = fs::weakly_canonical(fs::absolute(destination));
  const auto source = fs::weakly_canonical(fs::absolute(source_root));
  if (within(normalized, source) || within(source, normalized)) throw error(Errc::invalid_argument, "am.backup.target_invalid");
  const auto parent = existing_directory ? normalized : normalized.parent_path();
  if (!fs::is_directory(paths::native(parent))) throw error(Errc::invalid_argument, "am.backup.target_invalid");
  const auto capabilities = take(repository::detect_storage_capabilities(parent));
  if (capabilities.remote) throw error(Errc::invalid_argument, "am.backup.target_invalid");
}
void validate_tree(const Path& root, const CommonOptions& options) {
  const auto top = paths::node_info(root);
  if (!top || top->kind != paths::NodeKind::directory || top->cloud_placeholder)
    throw error(Errc::corrupt_data, "am.backup.path_invalid", u8(root));
  for (const auto& entry : fs::recursive_directory_iterator(paths::native(root))) {
    stop(options);
    const auto info = take(paths::node_info(entry.path()));
    if ((info.kind != paths::NodeKind::file && info.kind != paths::NodeKind::directory) || info.cloud_placeholder)
      throw error(Errc::corrupt_data, "am.backup.path_invalid", u8(entry.path()));
  }
}
std::size_t clean_orphans(const Path& destination, const CommonOptions& options) {
  const auto now = fs::file_time_type::clock::now();
  std::size_t cleaned = 0;
  for (const auto& entry : fs::directory_iterator(paths::native(destination))) {
    stop(options);
    const auto name = u8(entry.path().filename());
    constexpr std::string_view prefix = ".am-backup-", suffix = ".partial";
    if (name.size() != prefix.size() + 36 + suffix.size() || !name.starts_with(prefix) || !name.ends_with(suffix) ||
        !Uuid::parse_canonical(std::string_view(name).substr(prefix.size(), 36))) continue;
    const auto info = paths::node_info(entry.path());
    if (!info || info->kind != paths::NodeKind::directory || info->cloud_placeholder) continue;
    std::error_code ec;
    const auto modified = fs::last_write_time(entry.path(), ec);
    if (ec || modified > now || now - modified <= options.hooks.orphan_age) continue;
    auto lease = library::lease_backup_directory(entry.path(), true);
    if (!lease) continue; // Active or inaccessible is never evidence of an orphan.
    try { validate_tree(entry.path(), options); } catch (const Error& value) {
      if (value.code == Errc::cancelled) throw;
      continue;
    }
    fs::remove_all(entry.path(), ec);
    if (!ec) ++cleaned;
  }
  return cleaned;
}
Json load_manifest(const Path& root, const CommonOptions& options, bool whole_tree) {
  const auto info = paths::node_info(root);
  if (!info) throw error(Errc::not_found,"am.backup.io_error",u8(root));
  if (info->kind != paths::NodeKind::directory || info->cloud_placeholder)
    throw error(Errc::corrupt_data, "am.backup.path_invalid", u8(root));
  if (!paths::node_info(root / "backup-manifest.json")) throw error(Errc::not_found,"am.backup.io_error",u8(root / "backup-manifest.json"));
  auto manifest = take(parse_manifest(read_text(root / "backup-manifest.json", options.max_manifest_bytes, options), options.max_manifest_bytes));
  if (manifest["mode"] != "full") throw error(Errc::unsupported, "am.backup.manifest_invalid", "/mode");
  // Selective restore checks every component of each selected path instead.
  if (whole_tree) validate_tree(root, options);
  return manifest;
}
} // namespace am::backup::detail

namespace am::backup {
std::vector<RestoreNotice> possible_restore_folders(const std::filesystem::path& destination,
                                                   std::stop_token stop) noexcept {
  using namespace detail;
  std::vector<RestoreNotice> found;
  try {
    if (destination.empty() || network(destination)) return {};
    auto target = fs::absolute(destination).lexically_normal();
    if (!target.has_filename()) target = target.parent_path();
    const auto parent = target.parent_path();
    // Pin the parent, inspect only direct entries and never open their contents.
    const auto listed = paths::visit_directory(parent, [&](const Path& leaf) {
      if (stop.stop_requested()) throw error(Errc::cancelled, "am.backup.cancelled");
      constexpr std::string_view prefix = ".am-restore-";
      const auto name = u8(leaf);
      if (!name.starts_with(prefix) || !Uuid::parse_canonical(std::string_view(name).substr(prefix.size()))) return;
      const auto path = parent / leaf;
      const auto node = paths::node_info(path);
      if (!node || node->kind != paths::NodeKind::directory || node->reparse_tag ||
          node->cloud_placeholder || !node->mtime_ns) return;
      const auto modified = std::chrono::duration_cast<std::chrono::system_clock::duration>(
          std::chrono::nanoseconds(*node->mtime_ns));
      found.push_back({path, format_timestamp(std::chrono::system_clock::time_point(modified), false)});
    });
    if (!listed) return {};
    std::sort(found.begin(), found.end(), [](const RestoreNotice& a, const RestoreNotice& b) {
      return a.path < b.path;
    });
  } catch (...) {
    return {}; // A failed advisory scan must not prevent restoration.
  }
  return found;
}

Result<void> probe_directory_publication(const std::filesystem::path& directory, const CommonOptions& options) {
  return detail::guard<void>([&] {
    using namespace detail;
    stop(options);
    const auto info = take(paths::node_info(directory));
    if (info.kind != paths::NodeKind::directory || info.cloud_placeholder)
      throw error(Errc::invalid_argument,"am.backup.target_invalid");
    Temporary probe{fs::absolute(directory) / (".am-backup-probe-" + Uuid::v4().to_string()),false};
    if (!fs::create_directory(paths::native(probe.path))) throw error(Errc::conflict,"am.backup.target_exists");
    probe.owned = true;
    const auto source = probe.path / "empty", target = probe.path / "published";
    fs::create_directory(paths::native(source));
    // The probe only checks that directory publication is supported; it is removed.
    (void)publication(storage::fs::publish_no_replace(source,target));
    stop(options);
  });
}
} // namespace am::backup
