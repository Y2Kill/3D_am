#pragma once
#include "am/services/backup/backup.hpp"
#include "am/foundation/paths.hpp"
#include "am/storage/library/backup.hpp"
#include "am/services/catalog/indexer.hpp"
#include "am/storage/fs/publish.hpp"
#include <limits>
#include <type_traits>

namespace am::backup::detail {
namespace fs = std::filesystem;
using Path = fs::path;
using U64 = std::uint64_t;
inline Error error(Errc code, std::string_view id, std::string text = {}) {
  auto out = Error::make(code, "Library backup operation failed", std::move(text)).in("services.backup").id(std::string(id));
  if (code == Errc::insufficient_space) out.actions = {ErrorAction::free_space, ErrorAction::abort};
  return out;
}
template<class T> T take(Result<T> value) { if (!value) throw value.error(); return std::move(*value); }
inline void take(Result<void> value) { if (!value) throw value.error(); }
inline storage::fs::Published publication(Result<storage::fs::Published> value) {
  if (!value && value.error().message_id == "am.storage.publish_unsupported")
    throw error(Errc::unsupported,"am.backup.target_unsupported",value.error().ctx.detail).caused_by(value.error());
  return take(std::move(value));
}
template<class T, class F> Result<T> guard(F&& fn) {
  try { if constexpr (std::is_void_v<std::invoke_result_t<F>>) { fn(); return {}; } else return fn(); }
  catch (const Error& value) { return value; }
  catch (const std::bad_alloc&) { return error(Errc::resource_exhausted, "am.backup.out_of_memory"); }
  catch (const fs::filesystem_error& value) {
    return error(value.code() == std::errc::no_space_on_device ? Errc::insufficient_space : Errc::io_error,
                 value.code() == std::errc::no_space_on_device ? "am.backup.insufficient_space" : "am.backup.io_error", value.what());
  }
  catch (const std::exception& value) { return error(Errc::io_error, "am.backup.io_error", value.what()); }
  catch (...) { return error(Errc::internal, "am.backup.internal"); }
}
inline void stop(const CommonOptions& options) {
  if (options.stop.stop_requested()) throw error(Errc::cancelled, "am.backup.cancelled");
}
inline void mark(const CommonOptions& options, std::string_view stage) { if (options.hooks.stage) options.hooks.stage(stage); }
inline void hit(const CommonOptions& options, Point point, const Path& path, U64 bytes = 0) {
  stop(options);
  if (options.hooks.point) take(options.hooks.point(point, path, bytes));
  stop(options);
}
inline std::string u8(const Path& value) { const auto text = value.generic_u8string(); return {text.begin(), text.end()}; }
inline Path from_u8(std::string_view value) { return Path(std::u8string(value.begin(),value.end())); }
inline U64 number(const Json& value) {
  const auto& text = value.get_ref<const std::string&>();
  U64 result = 0;
  for (const auto byte : text) {
    if (byte < '0' || byte > '9' || result > (std::numeric_limits<U64>::max() - static_cast<unsigned>(byte - '0')) / 10)
      throw error(Errc::corrupt_data, "am.backup.manifest_invalid", "uint64 range");
    result = result * 10 + static_cast<unsigned>(byte - '0');
  }
  if (text.empty() || std::to_string(result) != text) throw error(Errc::corrupt_data, "am.backup.manifest_invalid", "uint64 syntax");
  return result;
}
struct FileDigest { U64 size = 0; std::string sha256; };
std::string hex(const asset_zip::Sha256Digest&);
FileDigest hash_file(const Path&, const CommonOptions&);
FileDigest hash_source(const asset_zip::RandomAccessSource&, const CommonOptions&);
FileDigest copy_source(const std::shared_ptr<const asset_zip::RandomAccessSource>&, const Path&,
                         const CommonOptions&, bool* source_failed = nullptr);
std::string read_text(const Path&, std::size_t max_bytes, const CommonOptions&);
void write_text(const Path&, std::string_view, const CommonOptions&);
std::string timestamp(const CommonOptions&, bool filename = false);
bool within(const Path& child, const Path& parent);
bool safe_regular(const Path&);
void validate_destination(const Path& source, const Path& destination, bool existing_directory);
void validate_tree(const Path& root, const CommonOptions&);
std::size_t clean_orphans(const Path&, const CommonOptions&);
Path asset_path(std::string_view asset_id, std::string_view placement);
Json load_manifest(const Path&, const CommonOptions&, bool whole_tree = true);
std::string manifest_digest(const Json&);
void known_damage(Outcome&, const Json& manifest);

// Acquire at the original CLI boundary, after checking the backup and selection.
inline catalog::Catalog& writable_target(const Path& path, catalog::Catalog* owner,
                                         std::optional<catalog::Catalog>& opened, const CommonOptions& options) {
  if (!owner) {
    auto opening = options.storage;
    opening.mode = library::Mode::read_write;
    return opened.emplace(take(catalog::Catalog::open(path, opening)));
  }
  if (owner->library().mode() != library::Mode::read_write)
    throw error(Errc::read_only, "am.library.storage_read_only");
  return *owner;
}
void refuse(Outcome&, Error, bool arguments = false);
void merge_result(Outcome&, library::UserdataMergeResult&);
void log_merge(catalog::Catalog&, Outcome&, const Path&, const library::UserdataMergeResult&);
struct Temporary {
  Path path;
  bool owned = true;
  ~Temporary() { if (owned && !path.empty()) { std::error_code ignored; fs::remove_all(paths::native(path), ignored); } }
};
// Lifetime spans preflight, planning, and application. Only a closed
// userdata snapshot is staged, never the live database or its sidecars.
struct CheckedBackup {
  Json manifest;
  std::string config;
  Temporary stage{{},false};
  // Release the recovery marker before Temporary removes the directory.
  std::shared_ptr<asset_zip::RandomAccessSink> stage_lease;
  Path database;
  Json damaged = Json::array();
  std::optional<Error> userdata_error, config_error;
  bool copy_damage = false;
  bool initial_directory = false;
};
Outcome check_for_restore(const Path&, const Path&, const VerifyOptions&, CheckedBackup&,
                          const RestoreAssetsOptions* selection = nullptr, bool userdata_only = false);
Result<Outcome> restore_checked(const Path&, const Path&, const RestoreOptions&, CheckedBackup&);
} // namespace am::backup::detail
