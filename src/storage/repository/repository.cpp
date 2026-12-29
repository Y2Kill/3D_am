#include "am/domain/file_types.hpp"
#include "am/storage/repository/repository.hpp"
#include "../commit/metadata.hpp"
#include "am/storage/asset_zip/probe.hpp"
#include "am/storage/archive/zip_input.hpp"
#include "am/storage/db/sqlite.hpp"
#include "am/foundation/json_text.hpp"
#include "am/foundation/paths.hpp"
#include "am/foundation/unicode.hpp"
#include "am/foundation/tag_key.hpp"
#include "am/foundation/uuid.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <fstream>
#include <condition_variable>
#include <cerrno>
#include <tuple>
#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/sysmacros.h>
#endif

// Shared V3 absolute URI syntax, also used for offline draft validation.
namespace am::manifest::semantic_detail {
bool uri(std::string_view);
}

namespace am::repository {
namespace {
using U64 = std::uint64_t;
using Path = std::filesystem::path;
bool is_independent_copy(const AssetSnapshot&, const manifest::CodecLimits&);
void check_stop(std::stop_token);
constexpr std::string_view format_id = "urn:uuid:0d40b3a5-39ae-48e6-a8e8-da18b1b8c128";
Error error(Errc code, std::string id, std::string detail) {
  auto result = Error::make(code, "Asset repository operation failed", std::move(detail)).in("storage.repository").op("asset.repository").id(std::move(id));
  if (code == Errc::insufficient_space) result.actions = {ErrorAction::free_space,ErrorAction::abort};
  // A source that changed while it was being copied is a retryable conflict (ADR-0032).
  if (result.message_id == "am.backup.source_changed") result.actions = {ErrorAction::retry,ErrorAction::abort};
  return result;
}
std::string diagnostic_name(std::string_view name) {
  if(unicode::is_valid_utf8(name))return std::string(name);
  // Preserve invalid ZIP-name bytes in a diagnostic that remains valid UTF-8.
  std::string out;constexpr char hex[]="0123456789ABCDEF";
  for(unsigned char byte:name) {
    if(byte>=0x20&&byte<0x7f&&byte!='\\')out+=static_cast<char>(byte);
    else {out+="\\x";out+=hex[byte>>4];out+=hex[byte&15];}
  }
  return out;
}
[[noreturn]] void fail(Errc code, std::string id, std::string detail) { throw error(code, std::move(id), std::move(detail)); }
template<class T> T take(Result<T> r) { if (!r) throw r.error(); return std::move(r).value(); }
void take(Result<void> r) { if (!r) throw r.error(); }
template<class T, class F> Result<T> guard(F&& f, bool edit_cancellation = false) {
  try { return f(); } catch (const Error& e) {
    const auto& id = e.message_id;
    if (edit_cancellation && e.code == Errc::cancelled) {
      if (id == "am.commit.cancelled") return e;
      if (id == "am.backup.cancelled") return asset_zip::detail::MetadataEdit::cancelled();
    }
    std::string mapped;
    if (id == "am.commit.locked" || id == "am.commit.journal_locked") mapped = "am.repo.locked";
    else if (id == "am.commit.insufficient_space") mapped = "am.repo.insufficient_space";
    else if (id.starts_with("am.zip.") && e.code == Errc::insufficient_space) mapped = "am.repo.insufficient_space";
    else if (id == "am.commit.replace_failed") mapped = "am.repo.target_in_use";
    else if (id == "am.commit.journal_error" || id == "am.commit.journal_version") mapped = "am.repo.journal_error";
    else if (id == "am.commit.out_of_memory" || (id.starts_with("am.zip.") && e.code == Errc::resource_exhausted)) mapped = "am.repo.limit_exceeded";
    else if (id.starts_with("am.zip.") && e.code == Errc::corrupt_data) mapped = "am.repo.corrupt_container";
    else if (id.starts_with("am.zip.") && e.code == Errc::unsupported) mapped = "am.repo.unsupported_container";
    else if (id.starts_with("am.zip.") || (id.starts_with("am.commit.") && id != "am.commit.base_changed" &&
             id != "am.commit.verification_failed" && id != "am.commit.target_exists" && id != "am.commit.temp_exists")) mapped = "am.repo.io_error";
    if (!mapped.empty()) return error(e.code,std::move(mapped),e.ctx.detail).caused_by(e);
    return e;
  }
  catch (const std::bad_alloc&) { return error(Errc::resource_exhausted, "am.repo.out_of_memory", "Allocation failed"); }
  catch (const std::exception& e) { return error(Errc::io_error, "am.repo.io_error", e.what()); }
  catch (...) { return error(Errc::internal, "am.repo.callback_failed", "Unknown callback exception"); }
}
bool uuid4(std::string_view s) { auto id = Uuid::parse_canonical(s); return id && id->version() == 4; }
std::string identifier(const std::optional<std::string>& s) {
  auto value = s.value_or(Uuid::v4().to_string()); if (!uuid4(value)) fail(Errc::invalid_argument, "am.repo.invalid_operation", "Identifier must be UUIDv4"); return value;
}
const Json& empty_array() { static const Json value = Json::array(); return value; }
const Json& array(const Json& j, std::string_view key) {
  const auto it = j.find(std::string(key)); return it != j.end() && it->is_array() ? *it : empty_array();
}
std::string string(const Json& j, std::string_view key) { auto it = j.find(std::string(key)); return it != j.end() && it->is_string() ? it->get<std::string>() : std::string{}; }
std::optional<U64> number(const Json& j) {
  if (j.is_number_unsigned()) return j.get<U64>();
  if (j.is_number_integer() && j.get<std::int64_t>() >= 0) return static_cast<U64>(j.get<std::int64_t>());
  return {};
}
std::optional<U64> decimal(const Json& j, std::string_view key) {
  auto text = string(j, key); U64 out = 0; auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
  if (text.empty() || ec != std::errc{} || end != text.data() + text.size()) return {}; return out;
}
U64 revision(const Json& j) { if (!j.contains("asset") || !j["asset"].is_object() || !j["asset"].contains("revision")) return 0; return number(j["asset"]["revision"]).value_or(0); }
std::string hex(const asset_zip::Sha256Digest& digest) {
  constexpr char chars[] = "0123456789abcdef"; std::string out;
  for (auto b : digest) { auto n = std::to_integer<unsigned>(b); out += chars[n >> 4]; out += chars[n & 15]; } return out;
}
std::string hash_text(std::string_view text) { auto sha = take(asset_zip::Sha256::create()); take(sha.update(std::as_bytes(std::span(text)))); return hex(take(sha.finish())); }
std::string timestamp(std::chrono::system_clock::time_point now) {
  const auto rounded = std::chrono::floor<std::chrono::seconds>(now); const auto seconds = std::chrono::system_clock::to_time_t(rounded); std::tm time{};
#ifdef _WIN32
  gmtime_s(&time, &seconds);
#else
  gmtime_r(&seconds, &time);
#endif
  std::ostringstream out; out << std::put_time(&time, "%Y-%m-%dT%H:%M:%S") << '.' << std::setw(3) << std::setfill('0') << std::chrono::duration_cast<std::chrono::milliseconds>(now - rounded).count() << 'Z'; return out.str();
}
struct ManifestRead { std::string text; manifest::ManifestDocument document; };
ManifestRead read_manifest(const asset_zip::ZipArchive& zip, const manifest::CodecLimits& limits, asset_zip::ReadBudget& budget,
                           const asset_zip::ReadCheckpoint& checkpoint = {}) {
  const asset_zip::EntryInfo* found = nullptr;
  for (const auto& e : zip.entries()) if (e.raw_name == "manifest.json") { if (found) fail(Errc::corrupt_data, "am.manifest.manifest_count", "Multiple root manifests"); found = &e; }
  if (!found) fail(Errc::corrupt_data, "am.manifest.manifest_count", "Root manifest missing");
  if (found->uncompressed_size > limits.max_bytes) fail(Errc::resource_exhausted, "am.manifest.limit_exceeded", "Manifest exceeds codec byte limit");
  if (checkpoint) take(checkpoint(*found,0));
  auto stream = take(zip.open_entry(found->index, budget, true)); std::array<std::byte, 65536> buffer{}; std::string text;
  for (;;) {
    auto count = take(stream.read(buffer));
    if (!count) break;
    text.append(reinterpret_cast<const char*>(buffer.data()), count);
    if (checkpoint) take(checkpoint(*found,text.size()));
  }
  auto doc = take(manifest::parse_manifest(text, limits)); return {std::move(text), std::move(doc)};
}
FormatSupport classify(const Json& j) {
  if (!j.contains("format") || !j["format"].is_object()) fail(Errc::corrupt_data, "am.manifest.invalid_format", "Missing format");
  const auto& f = j["format"];
  if (string(f, "id") != format_id || !f.contains("version") || !f["version"].is_object()) fail(Errc::unsupported, "am.repo.unsupported_version", "Unknown container format");
  const auto& v = f["version"];
  if (!v.contains("major") || !v.contains("minor") || number(v["major"]) != 1 || !number(v["minor"])) fail(Errc::unsupported, "am.repo.unsupported_version", "Unsupported container version");
  return *number(v["minor"]) == 0 ? FormatSupport::supported : FormatSupport::newer_minor;
}
struct Registered { std::string id, path, sha; std::optional<U64> size; bool attachment = false; };
std::vector<Registered> registered(const Json& j) {
  std::vector<Registered> out;
  for (const auto& f : array(j, "files")) out.push_back({string(f,"id"), string(f,"storage_path"), string(f,"sha256"), decimal(f,"size_bytes")});
  if (j.contains("extensions") && j["extensions"].is_object()) for (const auto& ext : j["extensions"])
    for (const auto& f : array(ext, "attachments")) out.push_back({string(f,"id"), string(f,"path"), string(f,"sha256"), decimal(f,"size_bytes"), true});
  return out;
}
std::set<std::string> opaque_paths(const Json& j, const asset_zip::ZipArchive& zip) {
  std::set<std::string> names{"manifest.json"}; for (const auto& f : registered(j)) names.insert(f.path);
  std::set<std::string> out; for (const auto& e : zip.entries()) if (!names.contains(e.raw_name)) out.insert(e.raw_name); return out;
}
class Invariants final : public SemanticValidator {
 public:
  explicit Invariants(bool full = false) : full_(full) {}
  Result<SemanticResult> validate(const manifest::ManifestDocument& doc, const asset_zip::ZipArchive& zip, const SemanticContext& context) const override {
    return guard<SemanticResult>([&] {
      SemanticResult result;
      if (full_) static_cast<manifest::SemanticReport&>(result) = take(manifest::validate_semantics(doc));
      const auto& j = doc.known();
      auto check = [&](bool passed, std::string_view rule, std::string pointer, std::string detail = "Repository invariant failed") {
        if (!passed) result.findings.push_back({std::string(rule),manifest::FindingSeverity::error,std::move(pointer),"am.manifest."+std::string(rule),std::move(detail)});
      };
      if (!context.ref.asset_id.empty()) {
      result.checked_rules.push_back("format_asset_identity");
      check(classify(j) == FormatSupport::supported && j.contains("asset") && string(j["asset"],"id") == context.ref.asset_id,"format_asset_identity","/asset/id");
      }
      result.checked_rules.push_back("zip_paths");
      result.checked_rules.push_back("zip_entry_kind");
      std::set<std::string> used;
      for (const auto& e : zip.entries()) {
        check(e.raw_name.size() <= 200 && paths::check_container_path(e.raw_name).ok() && used.insert(unicode::path_collision_key(e.raw_name)).second,"zip_paths","",diagnostic_name(e.raw_name));
        const char* kind = e.kind == asset_zip::EntryKind::symlink ? "symlink" :
            e.kind == asset_zip::EntryKind::directory ? "directory" : "special";
        check(e.kind == asset_zip::EntryKind::regular,"zip_entry_kind","",diagnostic_name(e.raw_name)+" ("+kind+")");
      }
      if (context.new_operation_id) {
        result.checked_rules.push_back("history_operation_id");
        const auto& h = j.contains("history") ? array(j["history"],"entries") : empty_array();
        check(!h.empty() && string(h.back(),"operation_id") == *context.new_operation_id,"history_operation_id","/history/entries");
      }
      return result;
    });
  }
 private:
  bool full_;
};
const char* severity_name(manifest::FindingSeverity s) {
  switch (s) { case manifest::FindingSeverity::error:return "error";case manifest::FindingSeverity::warning:return "warning";default:return "unverifiable"; }
}
const char* status_name(CheckStatus s) { switch(s) { case CheckStatus::passed:return "passed"; case CheckStatus::partial:return "partial"; case CheckStatus::failed:return "failed"; case CheckStatus::not_applicable_newer_minor:return "not_applicable_newer_minor"; default:return "not_performed"; } }
const char* stream_name(StreamStatus s) { switch(s) { case StreamStatus::verified_sha256:return "verified_sha256"; case StreamStatus::verified_crc_size_only:return "verified_crc_size_only"; case StreamStatus::unverifiable:return "unverifiable"; case StreamStatus::unsupported:return "unsupported"; default:return "failed"; } }
} // namespace
Result<std::shared_ptr<const SemanticValidator>> repository_invariants() { return guard<std::shared_ptr<const SemanticValidator>>([] { return std::shared_ptr<const SemanticValidator>(std::make_shared<Invariants>()); }); }
Result<Json> verification_json(const VerificationReport& r) {
  return guard<Json>([&] { Json out{{"format_support", r.format_support == FormatSupport::supported ? "supported" :
      r.format_support == FormatSupport::newer_minor ? "newer_minor" : "unknown"},{"v1",status_name(r.v1)},{"v2",status_name(r.v2)},{"v3",status_name(r.v3)},{"v3_rules",r.v3_rules},{"v3_complete",r.v3_complete},{"v3_findings",Json::array()},{"v3_deferred_rules",Json::array()},{"plugin_validation",status_name(r.plugin_validation)},{"container_verification",r.container_verification == ContainerVerification::full ? "full" : "partial"},{"v4",Json::array()}};
    for (const auto& f : r.v3_findings) out["v3_findings"].push_back({{"rule",f.rule},{"severity",severity_name(f.severity)},{"pointer",f.pointer},{"message_id",f.message_id},{"detail",f.detail}});
    for (const auto& d : r.v3_deferred_rules) out["v3_deferred_rules"].push_back({{"rule",d.rule},{"reason",d.reason}});
    for (const auto& s : r.v4) out["v4"].push_back({{"id",s.id},{"path",diagnostic_name(s.path)},{"status",stream_name(s.status)}}); if (r.error) out["error"] = r.error->message_id; return out; });
}
Result<StorageCapabilities> classify_storage_capabilities(DriveKind drive, std::string_view filesystem) {
  return guard<StorageCapabilities>([&] {
    StorageCapabilities caps; caps.filesystem = filesystem; caps.remote = drive == DriveKind::remote;
    if (filesystem == "FAT32") caps.max_file_size = 0xffffffffULL;
    if (drive == DriveKind::fixed && filesystem == "NTFS") {
      caps.mode = StorageMode::full; caps.posix_rename = true; caps.replace_file = true;
      caps.locks_reliable = true; caps.durability = Durability::assumed;
    }
    return caps;
  });
}
Result<StorageCapabilities> detect_storage_capabilities(const Path& root) {
  return guard<StorageCapabilities>([&] {
    StorageCapabilities caps;
#ifdef _WIN32
    std::array<wchar_t,32768> volume{}; std::array<wchar_t,64> fs{};
    const auto path = paths::native(std::filesystem::absolute(root));
    if (!GetVolumePathNameW(path.c_str(),volume.data(),static_cast<DWORD>(volume.size())) || !GetVolumeInformationW(volume.data(),nullptr,0,nullptr,nullptr,nullptr,fs.data(),static_cast<DWORD>(fs.size()))) fail(Errc::io_error,"am.repo.io_error","Volume information query failed");
    const auto drive_type = GetDriveTypeW(volume.data()); caps.remote = drive_type == DRIVE_REMOTE; const std::wstring name(fs.data());
    const auto bytes = WideCharToMultiByte(CP_UTF8,0,name.data(),static_cast<int>(name.size()),nullptr,0,nullptr,nullptr);
    if (bytes <= 0) fail(Errc::io_error,"am.repo.io_error","Filesystem name conversion failed"); caps.filesystem.resize(static_cast<std::size_t>(bytes));
    if (!WideCharToMultiByte(CP_UTF8,0,name.data(),static_cast<int>(name.size()),caps.filesystem.data(),bytes,nullptr,nullptr)) fail(Errc::io_error,"am.repo.io_error","Filesystem name conversion failed");
    DriveKind drive = DriveKind::unknown;
    switch (drive_type) {
      case DRIVE_FIXED:drive=DriveKind::fixed;break;case DRIVE_REMOTE:drive=DriveKind::remote;break;
      case DRIVE_REMOVABLE:drive=DriveKind::removable;break;case DRIVE_RAMDISK:drive=DriveKind::ramdisk;break;
      case DRIVE_CDROM:drive=DriveKind::optical;break;default:break;
    }
    caps = take(classify_storage_capabilities(drive,caps.filesystem));
#else
    (void)root; // No non-Windows FS has been verified yet.
#endif
    return caps;
  });
}

namespace detail {
MediaKind media_from_sysfs(const std::filesystem::path& sysfs_root, const std::filesystem::path& entry) noexcept {
  try {
    const auto boundary = std::filesystem::weakly_canonical(sysfs_root);
    auto current = std::filesystem::weakly_canonical(entry);
    auto detected = MediaKind::unknown;
    if (!std::filesystem::exists(current)) return MediaKind::unknown;
    auto read = [](const std::filesystem::path& p) {
      std::ifstream input(paths::native(p));
      std::string value;
      input >> value;
      return value;
    };
    for (;;) {
      const auto relative = current.lexically_relative(boundary);
      if (relative.empty() || *relative.begin() == "..") break;
      if (read(current / "removable") == "1") return MediaKind::removable;
      const auto rotational = read(current / "queue/rotational");
      if (detected == MediaKind::unknown) {
        if (rotational == "1") detected = MediaKind::hdd;
        if (rotational == "0") detected = MediaKind::ssd;
      }
      if (current == boundary || current == current.parent_path()) break;
      current = current.parent_path();
    }
    return detected;
  } catch (...) {
  }
  return MediaKind::unknown;
}
}  // namespace detail
MediaInfo detect_media(const std::filesystem::path& root) noexcept {
  MediaInfo result;
  try {
    const auto absolute = paths::native(std::filesystem::absolute(root));
#ifdef _WIN32
    std::vector<wchar_t> volume(absolute.native().size() + MAX_PATH + 1), name(MAX_PATH + 1);
    if (!GetVolumePathNameW(absolute.c_str(), volume.data(), static_cast<DWORD>(volume.size()))) return result;
    auto utf8 = [](const wchar_t* text) {
      const auto p = std::filesystem::path(text).u8string();
      return std::string(p.begin(), p.end());
    };
    result.device_id = utf8(volume.data());
    if (GetVolumeNameForVolumeMountPointW(volume.data(), name.data(), static_cast<DWORD>(name.size())))
      result.device_id = utf8(name.data());
    const auto drive = GetDriveTypeW(volume.data());
    if (drive == DRIVE_REMOTE) {
      result.kind = MediaKind::network;
      return result;
    }
    if (drive == DRIVE_REMOVABLE) {
      result.kind = MediaKind::removable;
      return result;
    }
    if (drive != DRIVE_FIXED) return result;
    std::wstring device = name[0] ? name.data() : volume.data();
    if (!device.empty() && device.back() == L'\\') device.pop_back();
    const auto handle = CreateFileW(device.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return result;
    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceSeekPenaltyProperty;
    query.QueryType = PropertyStandardQuery;
    DEVICE_SEEK_PENALTY_DESCRIPTOR descriptor{};
    DWORD returned = 0;
    const auto ok = DeviceIoControl(handle, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &descriptor,
                                    sizeof(descriptor), &returned, nullptr);
    CloseHandle(handle);
    if (ok && returned >= sizeof(descriptor))
      result.kind = descriptor.IncursSeekPenalty ? MediaKind::hdd : MediaKind::ssd;
#else
    struct stat device{};
    if (::stat(absolute.c_str(), &device) != 0) return result;
    result.device_id = std::to_string(major(device.st_dev)) + ":" + std::to_string(minor(device.st_dev));
    struct statfs filesystem{};
    if (::statfs(absolute.c_str(), &filesystem) == 0) {
      const auto type = static_cast<unsigned long>(filesystem.f_type);
      if (type == 0x6969UL || type == 0xff534d42UL || type == 0xfe534d42UL) {
        result.kind = MediaKind::network;
        return result;
      }
      if (type == 0x65735546UL) {
        std::ifstream mounts("/proc/self/mountinfo");
        std::string line;
        while (std::getline(mounts, line)) {
          std::istringstream input(line);
          std::string id, parent, mount_device, mount_root, mount_point;
          input >> id >> parent >> mount_device >> mount_root >> mount_point;
          if (mount_device != result.device_id) continue;
          const auto separator = line.find(" - ");
          if (separator == std::string::npos) continue;
          std::istringstream suffix(line.substr(separator + 3));
          std::string kind;
          suffix >> kind;
          if (kind == "fuse.sshfs" || kind == "fuse.rclone" || kind == "fuse.gvfsd-fuse") {
            result.kind = MediaKind::network;
            return result;
          }
        }
      }
    }
    result.kind = detail::media_from_sysfs("/sys", std::filesystem::path("/sys/dev/block") / result.device_id);
#endif
  } catch (...) {
    result.kind = MediaKind::unknown;
  }
  return result;
}

namespace {
manifest::SchemaValidator container_schema() {
  std::string schema;for(const auto part:manifest::published_schema_parts())schema+=part;
  return take(manifest::SchemaValidator::create(schema));
}
// The published schema is immutable, so free-standing container checks compile
// it once per process instead of once per ZIP (T-057: it dominated restore
// planning). Callers obtain it before the check, so a failure to build it stays
// an operation error and is never reported as a V2 failure of the container.
// Validation is serialized like the repository's own schema.
struct SharedSchema {
  const manifest::SchemaValidator& validator;
  void validate(const manifest::ManifestDocument& document) const {
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    take(validator.validate(document));
  }
};
SharedSchema shared_container_schema() {
  static const manifest::SchemaValidator schema = container_schema();
  return {schema};
}
VerificationReport check_container(const asset_zip::ZipArchive& zip, const manifest::ManifestDocument& doc,
    const ContainerVerifyOptions& options, const SemanticContext& context, asset_zip::ReadBudget& budget,
    const std::function<void()>& validate_v2, const std::optional<std::set<std::string>>& allowed_opaque = {},
    asset_zip::detail::MetadataEdit* edit = nullptr) {
    VerificationReport report; report.v1 = CheckStatus::passed; report.format_support = classify(doc.known());
    auto record_error = [&](const Error& e) { if (!report.error) report.error = e; };
    if (report.format_support == FormatSupport::supported) {
      auto valid = guard<void>([&]() -> Result<void> { validate_v2(); return {}; });
      report.v2 = valid ? CheckStatus::passed : CheckStatus::failed; if (!valid) record_error(valid.error());
      if (options.semantics) {
      auto semantic = options.semantic_validator->validate(doc,zip,context);
      if (semantic) {
        report.v3_rules = semantic->checked_rules; report.violations = semantic->violations;
        report.v3_complete = semantic->complete; report.v3_findings = semantic->findings;
        report.v3_deferred_rules = semantic->deferred_rules;
        report.v3 = semantic->complete ? CheckStatus::passed : CheckStatus::partial;
        for (const auto& f : report.v3_findings) {
          if (f.severity == manifest::FindingSeverity::error) {
            report.v3 = CheckStatus::failed;
            record_error(error(Errc::corrupt_data,f.message_id,f.detail));
          } else if (f.severity == manifest::FindingSeverity::unverifiable && report.v3 == CheckStatus::passed) report.v3 = CheckStatus::partial;
        }
        for (const auto& e : report.violations) { report.v3 = CheckStatus::failed; record_error(e); }
      } else { report.v3 = CheckStatus::failed; record_error(semantic.error()); }
      }
    } else { report.v2 = CheckStatus::not_applicable_newer_minor; report.v3 = CheckStatus::not_performed; }
    if (!options.streams) return report;
    auto verify_stream = [&](std::size_t index, bool registered_stream) {
      if (edit) return edit->consume(zip,index,registered_stream);
      return zip.verify_entry(index,budget,registered_stream,options.read.checkpoint);
    };
    std::map<std::string,const asset_zip::EntryInfo*> entries;
    for (const auto& e : zip.entries()) entries.emplace(e.raw_name,&e);
    std::set<std::string> registered_paths{"manifest.json"}, selected(options.file_ids.begin(),options.file_ids.end());
    for (const auto& f : registered(doc.known())) {
      registered_paths.insert(f.path); StreamReport item{f.id,f.path,StreamStatus::unverifiable,{}};
      const bool wanted = options.level == VerifyLevel::full ||
          (options.level == VerifyLevel::selective && !f.attachment && selected.erase(f.id) != 0);
      if (wanted && f.size && !f.id.empty() && !f.path.empty() && f.sha.size() == 64) {
        auto result = guard<asset_zip::EntryVerification>([&]() -> Result<asset_zip::EntryVerification> {
          auto it = entries.find(f.path); if (it == entries.end()) return error(Errc::corrupt_data,"am.manifest.missing_stream",f.path);
          auto verified = take(verify_stream(it->second->index,true));
          if (verified.size != *f.size || !verified.sha256 || hex(*verified.sha256) != f.sha) return error(Errc::corrupt_data,"am.manifest.stream_mismatch",f.path);
          return verified;
        });
        if (!result && options.read.checkpoint && (result.error().code==Errc::cancelled ||
            result.error().message_id=="am.import.archive.limit_exceeded")) throw result.error();
        if (result) item.status = StreamStatus::verified_sha256;
        else {
          item.status = result.error().code == Errc::unsupported ? StreamStatus::unsupported : StreamStatus::failed;
          item.error = result.error(); record_error(result.error());
        }
      }
      report.v4.push_back(std::move(item));
    }
    for (const auto& e : zip.entries()) if (!registered_paths.contains(e.raw_name)) {
      StreamReport item{"",e.raw_name,StreamStatus::unverifiable,{}};
      if (allowed_opaque && !allowed_opaque->contains(e.raw_name)) {
        item.status = StreamStatus::failed; item.error = error(Errc::corrupt_data,"am.manifest.unregistered_stream",e.raw_name); record_error(*item.error);
      } else if (options.level == VerifyLevel::full) {
        auto verified = guard<asset_zip::EntryVerification>([&] { return take(verify_stream(e.index,false)); });
        if (!verified && options.read.checkpoint && (verified.error().code==Errc::cancelled ||
            verified.error().message_id=="am.import.archive.limit_exceeded")) throw verified.error();
        if (verified) item.status = StreamStatus::verified_crc_size_only;
        else { item.status = verified.error().code == Errc::unsupported ? StreamStatus::unsupported : StreamStatus::failed; item.error = verified.error(); record_error(verified.error()); }
      }
      report.v4.push_back(std::move(item));
    }
    if (options.level == VerifyLevel::selective)
      for (const auto& id : selected)
        report.v4.push_back({id, "", StreamStatus::unverifiable, {}});
    bool full = report.v1 == CheckStatus::passed && report.v2 == CheckStatus::passed && !report.error;
    for (const auto& s : report.v4) if (s.status != StreamStatus::verified_sha256) full = false;
    report.container_verification = full ? ContainerVerification::full : ContainerVerification::partial; return report;
}
} // namespace
Result<VerificationReport> verify_container(const Path& path,const ContainerVerifyOptions& supplied,ContainerContents* output) {
  if(output)*output={};
  return guard<VerificationReport>([&] {
    ContainerContents contents;
    contents.budget=supplied.read.budget ? supplied.read.budget : std::make_shared<asset_zip::ReadBudget>(supplied.read_budget);
    auto opened=asset_zip::ZipArchive::open(supplied.read.source ? supplied.read.source :
        take(asset_zip::file_source(path,true)),supplied.zip_limits);
    if(!opened && (opened.error().code==Errc::corrupt_data || opened.error().code==Errc::unsupported)) {
      VerificationReport report;report.v1=CheckStatus::failed;report.error=opened.error();
      if(output)*output=std::move(contents);
      return report;
    }
    contents.archive=take(std::move(opened));
    auto parsed=guard<ManifestRead>([&]{return read_manifest(*contents.archive,supplied.codec_limits,*contents.budget,supplied.read.checkpoint);});
    if(!parsed){VerificationReport report;report.v1=CheckStatus::failed;report.error=parsed.error();if(output)*output=std::move(contents);return report;}
    contents.manifest_text=std::move(parsed->text);contents.document=std::move(parsed->document);
    auto options=supplied;if(!options.semantic_validator)options.semantic_validator=std::make_shared<Invariants>(true);
    const auto schema=shared_container_schema();
    auto report=check_container(*contents.archive,*contents.document,options,{},*contents.budget,[&]{schema.validate(*contents.document);});
    if(output)*output=std::move(contents);
    return report;
  });
}

struct AssetSnapshot::Impl {
  AssetRef ref;
  asset_zip::ZipArchive zip;
  std::string text;
  manifest::ManifestDocument document;
  db::BaseSnapshot base;
  FormatSupport support;
  bool can_write;
  bool trashed;
  Impl(AssetRef r, asset_zip::ZipArchive z, ManifestRead m, db::BaseSnapshot b, FormatSupport s, bool writable, bool in_trash = false)
      : ref(std::move(r)), zip(std::move(z)), text(std::move(m.text)), document(std::move(m.document)), base(std::move(b)), support(s), can_write(writable), trashed(in_trash) {}
};
AssetSnapshot::AssetSnapshot(std::unique_ptr<Impl> p) : impl_(std::move(p)) {}
AssetSnapshot::AssetSnapshot(AssetSnapshot&&) noexcept = default;
AssetSnapshot& AssetSnapshot::operator=(AssetSnapshot&&) noexcept = default;
AssetSnapshot::~AssetSnapshot() = default;
const AssetRef& AssetSnapshot::ref() const noexcept { return impl_->ref; }
const asset_zip::ZipArchive& AssetSnapshot::archive() const noexcept { return impl_->zip; }
const manifest::ManifestDocument& AssetSnapshot::manifest() const noexcept { return impl_->document; }
const std::string& AssetSnapshot::manifest_text() const noexcept { return impl_->text; }
const db::BaseSnapshot& AssetSnapshot::base() const noexcept { return impl_->base; }
U64 AssetSnapshot::revision() const noexcept { return repository::revision(impl_->document.known()); }
FormatSupport AssetSnapshot::format_support() const noexcept { return impl_->support; }
bool AssetSnapshot::writable() const noexcept { return impl_->can_write; }
bool AssetSnapshot::in_trash() const noexcept { return impl_->trashed; }

namespace {
void unreadable_log(const Path& root, const db::PendingOperation& row,
                    std::optional<std::string_view> method, U64 new_revision,
                    std::chrono::milliseconds wait) {
  auto connection = take(db::Connection::open(root / ".am/state.sqlite", false, wait));
  take(connection.exec("PRAGMA synchronous=FULL"));
  auto transaction = take(db::Transaction::begin(connection));
  const auto code = method ? "asset.preserved_unreadable" : "asset.replaced_unreadable";
  auto previous = take(connection.prepare("SELECT detail FROM op_log WHERE code=? AND asset_id=? AND json_extract(detail,'$.op_id')=? ORDER BY seq DESC LIMIT 1"));
  take(previous.bind(1, code)); take(previous.bind(2, row.asset_id)); take(previous.bind(3, row.op_id));
  if (take(previous.step()) == db::Step::row) { take(transaction.commit()); return; }
  Json detail;
  if (method) {
    detail = {{"asset_id",row.asset_id},{"op_id",row.op_id},{"old_size",std::to_string(row.base->size)},
      {"old_file_sha256",*row.base->file_sha256},{"preserve",*method},
      {"preserved",".am/damaged/" + row.asset_id + "." + row.op_id + ".zip"}};
  } else {
    auto preserved = take(connection.prepare("SELECT detail FROM op_log WHERE code='asset.preserved_unreadable' AND asset_id=? AND json_extract(detail,'$.op_id')=? ORDER BY seq DESC LIMIT 1"));
    take(preserved.bind(1,row.asset_id)); take(preserved.bind(2,row.op_id));
    if (take(preserved.step()) != db::Step::row) fail(Errc::io_error,"am.commit.io_error","Preservation audit record is missing");
    detail = Json::parse(take(preserved.text(0))); detail["new_revision"] = new_revision;
  }
  auto insert = take(connection.prepare("INSERT INTO op_log(at,level,asset_id,code,message,detail) VALUES(?,'info',?,?,?,?)"));
  take(insert.bind(1,timestamp(std::chrono::system_clock::now()))); take(insert.bind(2,row.asset_id));
  take(insert.bind(3,code)); take(insert.bind(4,method ? "Unreadable asset bytes preserved" : "Unreadable asset replaced from backup"));
  take(insert.bind(5,detail.dump())); take(insert.step()); take(transaction.commit());
}
}
struct AssetRepository::Impl {
  // The write lock must also outlive a moved repository or a retained backup epoch.
  std::shared_ptr<void> owner_lock;
  Path root;
  RepositoryOptions options;
  StorageCapabilities capabilities;
  manifest::SchemaValidator schema;
  std::shared_ptr<db::CommitJournal> journal;
  mutable std::mutex schema_mutex, table_mutex;
  std::mutex epoch_mutex;
  std::condition_variable_any epoch_changed;
  bool backup_paused = false;
  std::size_t active_writers = 0;
  std::map<AssetRef,std::weak_ptr<std::mutex>> mutexes;
  Impl(Path r, RepositoryOptions o, StorageCapabilities c, manifest::SchemaValidator s)
      : root(std::move(r)), options(std::move(o)), capabilities(std::move(c)), schema(std::move(s)) {}
  Path path(const AssetRef& ref) const {
    if (ref.library_id != options.library_id || !uuid4(ref.asset_id)) fail(Errc::invalid_argument,"am.repo.invalid_operation","Invalid AssetRef");
    return root / "assets" / ref.asset_id.substr(ref.asset_id.size()-2) / (ref.asset_id + ".zip");
  }
  void require_write() const { if (options.mode == LibraryMode::read_only) fail(Errc::read_only,"am.repo.read_only","Library is read-only"); }
  void require_absent(const AssetRef& ref) const {
    if (std::filesystem::exists(paths::native(path(ref))) ||
        std::filesystem::exists(paths::native(root / "trash" / (ref.asset_id+".zip"))))
      fail(Errc::conflict,"am.repo.asset_id_exists","AssetID already exists in assets or trash");
  }
  void validate(const manifest::ManifestDocument& doc) const { std::lock_guard lock(schema_mutex); take(schema.validate(doc)); }
  struct WriterLease {
    Impl& owner;
    WriterLease(Impl& o, std::stop_token stop = {}) : owner(o) {
      std::unique_lock gate(o.epoch_mutex);
      if (!o.epoch_changed.wait(gate,stop,[&]{return !o.backup_paused;}))
        fail(Errc::cancelled,"am.backup.cancelled","Commit wait cancelled");
      ++o.active_writers;
    }
    ~WriterLease() {
      { std::lock_guard gate(owner.epoch_mutex); --owner.active_writers; }
      owner.epoch_changed.notify_all();
    }
  };
  struct AssetGuard {
    Impl* owner; AssetRef ref; std::shared_ptr<std::mutex> mutex; std::unique_lock<std::mutex> lock;
    AssetGuard(Impl& o, const AssetRef& r) : owner(&o), ref(r) {
      { std::lock_guard table(o.table_mutex); auto& weak = o.mutexes[r]; mutex = weak.lock(); if (!mutex) { mutex = std::make_shared<std::mutex>(); weak = mutex; } }
      lock = std::unique_lock<std::mutex>(*mutex);
    }
    ~AssetGuard() {
      lock.unlock(); mutex.reset();
      { std::lock_guard table(owner->table_mutex);
        auto it = owner->mutexes.find(ref); if (it != owner->mutexes.end() && it->second.expired()) owner->mutexes.erase(it); }
    }
  };
  struct Lease {
    WriterLease writer;
    AssetGuard asset;
    Lease(Impl& o, const AssetRef& r, std::stop_token stop = {}) : writer(o,stop), asset(o,r) {}
  };
  VerificationReport check(const AssetRef& ref, const asset_zip::ZipArchive& zip, const manifest::ManifestDocument& doc,
                           VerifyLevel level, const std::vector<std::string>& ids, asset_zip::ReadBudget& budget,
                           const std::optional<std::set<std::string>>& allowed_opaque = {}, const std::optional<std::string>& op = {},
                           asset_zip::detail::MetadataEdit* edit = nullptr,
                           const asset_zip::ReadCheckpoint& checkpoint = {}) const {
    ContainerVerifyOptions settings;settings.read.checkpoint=checkpoint;settings.level=level;settings.file_ids=ids;
    settings.semantic_validator=options.semantic_validator;
    return check_container(zip,doc,settings,{ref,op},budget,[&]{validate(doc);},allowed_opaque,edit);
  }
};
namespace {
// One native read handle and fixed-size metadata; no ZIP parsing or buffering.
class HeldBackupFile final : public asset_zip::RandomAccessSource {
  mutable std::mutex mutex_;
  std::array<U64,3> identity_{};
#ifdef _WIN32
  HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
  int handle_ = -1;
#endif
  [[noreturn]] static void native_error() {
#ifdef _WIN32
    const auto code=GetLastError();
    const bool exhausted=code==ERROR_TOO_MANY_OPEN_FILES||code==ERROR_NOT_ENOUGH_MEMORY||code==ERROR_OUTOFMEMORY;
#else
    const auto code=errno;const bool exhausted=code==EMFILE||code==ENFILE||code==ENOMEM;
#endif
    fail(exhausted?Errc::resource_exhausted:Errc::io_error,"am.backup.io_error","Retained source OS error="+std::to_string(code));
  }
  std::array<U64,3> identity() const {
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(handle_,&info))native_error();
    if(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))
      fail(Errc::unsupported,"am.backup.path_invalid","Retained source is not a regular file");
    return {info.dwVolumeSerialNumber,(static_cast<U64>(info.nFileIndexHigh)<<32)|info.nFileIndexLow,
      (static_cast<U64>(info.nFileSizeHigh)<<32)|info.nFileSizeLow};
#else
    struct stat info{};if(::fstat(handle_,&info))native_error();
    if(!S_ISREG(info.st_mode)||info.st_size<0)fail(Errc::unsupported,"am.backup.path_invalid","Retained source is not a regular file");
    return {static_cast<U64>(info.st_dev),static_cast<U64>(info.st_ino),static_cast<U64>(info.st_size)};
#endif
  }
 public:
  ~HeldBackupFile() override {
#ifdef _WIN32
    if(handle_!=INVALID_HANDLE_VALUE)CloseHandle(handle_);
#else
    if(handle_!=-1)::close(handle_);
#endif
  }
  static std::shared_ptr<HeldBackupFile> open(const Path& path) {
    auto result=std::make_shared<HeldBackupFile>();
#ifdef _WIN32
    result->handle_=CreateFileW(paths::native(path).c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
      nullptr,OPEN_EXISTING,FILE_FLAG_RANDOM_ACCESS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(result->handle_==INVALID_HANDLE_VALUE)native_error();
#else
    result->handle_=::open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(result->handle_==-1)native_error();
#endif
    result->identity_=result->identity();return result;
  }
  U64 size() const noexcept override {return identity_[2];}
  Result<void> check() const {
    return guard<void>([&]() -> Result<void> {
      std::lock_guard lock(mutex_);
      if(identity()!=identity_)fail(Errc::conflict,"am.backup.source_changed","Retained source identity or size changed");
      return {};
    });
  }
  Result<std::size_t> read_at(U64 offset,std::span<std::byte> out) const override {
    return guard<std::size_t>([&]() -> std::size_t {
      std::lock_guard lock(mutex_);if(offset>=size()||out.empty())return 0;
      const auto wanted=static_cast<std::size_t>(std::min<U64>({size()-offset,out.size(),0xffffffffULL}));
#ifdef _WIN32
      if(offset>static_cast<U64>(INT64_MAX))fail(Errc::io_error,"am.backup.io_error","Retained source offset exceeds native range");
      LARGE_INTEGER position{};position.QuadPart=static_cast<LONGLONG>(offset);
      if(!SetFilePointerEx(handle_,position,nullptr,FILE_BEGIN))native_error();
      DWORD read=0;if(!ReadFile(handle_,out.data(),static_cast<DWORD>(wanted),&read,nullptr))native_error();return read;
#else
      if(offset>static_cast<U64>((std::numeric_limits<off_t>::max)()))fail(Errc::io_error,"am.backup.io_error","Retained source offset exceeds native range");
      const auto read=::pread(handle_,out.data(),wanted,static_cast<off_t>(offset));if(read<0)native_error();return static_cast<std::size_t>(read);
#endif
    });
  }
};
}
// T-054 item 4: on WSL drvfs fstat of an open descriptor answers by its current
// name, so a retained descriptor cannot prove its identity. The probe replaces a
// file by name while one descriptor stays open and compares that descriptor's
// identity. Any probe failure selects the owner-lock mode (the safe side).
bool identity_follows_name(const Path& root) {
  const auto directory=root/".am/.am-tmp";
  const auto stem="backup-probe-"+Uuid::v4().to_string();
  const auto name=directory/(stem+".bin"),next=directory/(stem+".next"),old=directory/(stem+".old");
  auto cleanup=[&]{for(const auto& path:{name,next,old}){std::error_code ignored;std::filesystem::remove(paths::native(path),ignored);}};
  try {
    std::filesystem::create_directories(paths::native(directory));
    {std::ofstream(paths::native(name),std::ios::binary)<<"a";std::ofstream(paths::native(next),std::ios::binary)<<"bb";}
    bool follows=true;
    {
      auto held=HeldBackupFile::open(name);
      std::filesystem::rename(paths::native(name),paths::native(old));
      std::filesystem::rename(paths::native(next),paths::native(name));
      follows=!held->check();
    }
    cleanup();return follows;
  } catch(...) {cleanup();return true;}
}
struct BackupEpoch::Impl {
  std::vector<BackupSource> sources;
  std::vector<Path> foreign;
  std::function<void()> unpause;
  bool active=false, fallback=false;
  BackupEpochFallback reason=BackupEpochFallback::none;
  std::chrono::steady_clock::time_point started;
  std::int64_t pause_ns=0;
  void release() noexcept {
    if(!active)return;
    pause_ns=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count();
    active=false;unpause();
  }
  ~Impl(){release();}
};
BackupEpoch::BackupEpoch(std::unique_ptr<Impl> p):impl_(std::move(p)){}
BackupEpoch::BackupEpoch(BackupEpoch&&) noexcept=default;
BackupEpoch& BackupEpoch::operator=(BackupEpoch&&) noexcept=default;
BackupEpoch::~BackupEpoch()=default;
const std::vector<BackupSource>& BackupEpoch::sources() const noexcept{return impl_->sources;}
const std::vector<Path>& BackupEpoch::foreign_files() const noexcept{return impl_->foreign;}
bool BackupEpoch::fallback() const noexcept{return impl_->fallback;}
BackupEpochFallback BackupEpoch::fallback_reason() const noexcept{return impl_->reason;}
std::size_t BackupEpoch::retained_sources() const noexcept {
  return static_cast<std::size_t>(std::count_if(impl_->sources.begin(),impl_->sources.end(),[](const auto& s){return bool(s.source);}));
}
std::int64_t BackupEpoch::pause_nanoseconds() const noexcept {
  return impl_->active?std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-impl_->started).count():impl_->pause_ns;
}
void BackupEpoch::release() noexcept{if(impl_)impl_->release();}
Result<void> BackupSource::check_identity() const {
  if(!identity_check_||source.get()!=identity_source_)return Error::make(Errc::invalid_argument,"Missing retained source identity").id("am.backup.source_changed");
  return identity_check_();
}
AssetRepository::AssetRepository(std::shared_ptr<Impl> p) : impl_(std::move(p)) {}
AssetRepository::AssetRepository(AssetRepository&&) noexcept = default;
AssetRepository& AssetRepository::operator=(AssetRepository&&) noexcept = default;
AssetRepository::~AssetRepository() = default;
Result<BackupEpoch> AssetRepository::begin_backup_epoch(const BackupEpochOptions& options) {
  return guard<BackupEpoch>([&] {
    impl_->require_write();auto epoch=std::make_unique<BackupEpoch::Impl>();
    // Allocate the release closure before changing the gate: allocation failure
    // must never leave the repository paused without an RAII owner.
    epoch->unpause=[owner=impl_] {
      {std::lock_guard lock(owner->epoch_mutex);owner->backup_paused=false;}
      owner->epoch_changed.notify_all();
    };
    {
      std::unique_lock lock(impl_->epoch_mutex);
      if(!impl_->epoch_changed.wait(lock,options.stop,[&]{return !impl_->backup_paused;}))
        fail(Errc::cancelled,"am.backup.cancelled","Epoch wait cancelled");
      impl_->backup_paused=true;epoch->active=true;epoch->started=std::chrono::steady_clock::now();
      if(!impl_->epoch_changed.wait(lock,options.stop,[&]{return impl_->active_writers==0;}))
        fail(Errc::cancelled,"am.backup.cancelled","Epoch wait cancelled");
    }
    for(const auto placement:{"assets","trash"}) {
      if(std::string_view(placement)=="trash"&&!options.include_trash)continue;
      for(const auto& entry:std::filesystem::recursive_directory_iterator(paths::native(impl_->root/placement))) {
        check_stop(options.stop);
        if(entry.is_directory())continue;
        const auto raw_id=entry.path().stem().u8string();const std::string id(raw_id.begin(),raw_id.end());
        const auto expected=std::string_view(placement)=="assets"&&uuid4(id)?impl_->path({impl_->options.library_id,id}):impl_->root/"trash"/(id+".zip");
        if(entry.path().extension()!=".zip"||!uuid4(id)||entry.path().lexically_normal()!=paths::native(expected).lexically_normal()) {
          epoch->foreign.push_back(entry.path());continue;
        }
        BackupSource source;source.ref={impl_->options.library_id,id};source.placement=placement;epoch->sources.push_back(std::move(source));
      }
    }
    std::sort(epoch->sources.begin(),epoch->sources.end(),[](const auto& a,const auto& b){return std::tie(a.placement,a.ref)<std::tie(b.placement,b.ref);});
    epoch->fallback=epoch->sources.size()>options.max_sources;
    if(epoch->fallback)epoch->reason=BackupEpochFallback::source_limit;
    else if(!epoch->sources.empty()) {
      bool follows=true;
      if(options.identity_follows_name) {
        const auto injected=options.identity_follows_name();
        follows=!injected||*injected;
      } else follows=identity_follows_name(impl_->root);
      if(follows){epoch->fallback=true;epoch->reason=BackupEpochFallback::identity_follows_name;}
    }
    if(!epoch->fallback)for(auto& source:epoch->sources) {
      check_stop(options.stop);
      const auto path=source.placement=="assets"?impl_->path(source.ref):impl_->root/"trash"/(source.ref.asset_id+".zip");
      try {
        const auto node=paths::node_info(path);
        if(!node)throw node.error();
        if(node->kind!=paths::NodeKind::file||node->cloud_placeholder)
          fail(Errc::io_error,"am.backup.path_invalid","Backup source is not an available regular file");
        auto held=HeldBackupFile::open(path);source.source=held;source.identity_source_=held.get();source.identity_check_=[held]{return held->check();};
      } catch(const Error& e) {
        if(e.code==Errc::resource_exhausted){epoch->fallback=true;epoch->reason=BackupEpochFallback::handle_limit;break;}
        source.error=std::make_shared<Error>(e);
      }
    }
    if(epoch->fallback)for(auto& source:epoch->sources){source.source.reset();source.identity_check_={};source.error.reset();}
    return BackupEpoch(std::move(epoch));
  });
}
Result<AssetRepository> AssetRepository::open_isolated(const Path& root, RepositoryOptions options) {
  return guard<AssetRepository>([&]() -> Result<AssetRepository> {
    if (root.empty()) return error(Errc::invalid_argument,"am.repo.invalid_operation","Isolated root is missing");
    const auto absolute = std::filesystem::weakly_canonical(std::filesystem::absolute(root));
    for (auto ancestor = absolute; ; ancestor = ancestor.parent_path()) {
      if (std::filesystem::symlink_status(paths::native(ancestor/"am-library.toml")).type() != std::filesystem::file_type::not_found)
        return error(Errc::invalid_argument,"am.repo.invalid_operation","Open a library through Library::open");
      if (ancestor == ancestor.root_path()) break;
    }
    return open(absolute,std::move(options),{});
  });
}
void AssetRepository::swap_test_callbacks(RepositoryOptions& settings) {
  std::swap(impl_->options.test_hooks,settings.test_hooks);
  std::swap(impl_->options.on_indexed,settings.on_indexed);
  if (settings.semantic_validator) std::swap(impl_->options.semantic_validator,settings.semantic_validator);
}
Result<AssetRepository> AssetRepository::open(const Path& root, RepositoryOptions options, std::shared_ptr<void> owner) {
  return guard<AssetRepository>([&] {
    if (options.sqlite_busy_wait.count() <= 0)
      fail(Errc::invalid_argument, "am.db.busy_wait_invalid", "SQLite busy wait must be positive");
    if (options.library_id.empty()) fail(Errc::invalid_argument,"am.repo.invalid_operation","LibraryID is missing");
    auto caps = options.capabilities ? *options.capabilities : take(detect_storage_capabilities(root));
    if (options.mode == LibraryMode::read_write && caps.mode == StorageMode::read_only_default)
      throw Error::make(Errc::read_only,"Storage is read-only by default",caps.filesystem).in("storage.repository").id("am.repo.storage_read_only").allow(ErrorAction::open_read_only);
    if (!options.clock) fail(Errc::invalid_argument,"am.repo.invalid_operation","Clock is missing");
    if (!options.semantic_validator) options.semantic_validator = std::make_shared<Invariants>(true);
    std::string schema; for (const auto part : manifest::published_schema_parts()) schema += part;
    auto state = std::make_shared<Impl>(std::filesystem::weakly_canonical(std::filesystem::absolute(root)),std::move(options),std::move(caps),take(manifest::SchemaValidator::create(schema)));
    state->owner_lock = std::move(owner);
    if (state->options.mode == LibraryMode::read_write) state->journal = take(db::StateJournal::open(state->root, state->options.sqlite_busy_wait));
    return AssetRepository(std::move(state));
  });
}
Result<std::shared_ptr<const asset_zip::RandomAccessSource>> AssetRepository::open_for_verify(
    const AssetRef& ref, bool& in_trash, paths::FileIdentity& identity) const {
  return guard<std::shared_ptr<const asset_zip::RandomAccessSource>>([&] {
    auto path = impl_->path(ref);
    Impl::AssetGuard asset(*impl_, ref);
    // Same precedence and regular-file policy as library enumeration.
    in_trash = !std::filesystem::is_regular_file(std::filesystem::symlink_status(paths::native(path)));
    if (in_trash) {
      path = impl_->root / "trash" / (ref.asset_id + ".zip");
      if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(paths::native(path))))
        fail(Errc::not_found,"am.repo.not_found","Asset does not exist");
    }
    return take(asset_zip::file_source(path, true, identity));
  });
}
Result<AssetSnapshot> AssetRepository::load(const AssetRef& ref, bool require_v2, bool include_trash) const {
  return guard<AssetSnapshot>([&] {
    auto path = impl_->path(ref);
    bool trashed = false;
    if (include_trash) {
      const auto trash = impl_->root / "trash" / (ref.asset_id+".zip");
      const bool active_exists = std::filesystem::exists(paths::native(path));
      if (std::filesystem::exists(paths::native(trash))) {
        if (active_exists) fail(Errc::conflict,"am.repo.asset_id_exists","AssetID exists in both assets and trash");
        path = trash;
        trashed = true;
      }
    }
    if (!std::filesystem::exists(paths::native(path))) fail(Errc::not_found,"am.repo.not_found","Asset does not exist");
    // Keep the source handle open. If replacement raced the metadata query,
    // retry rather than combine a manifest and base from different versions.
    for (int attempt = 0; attempt < 2; ++attempt) {
      asset_zip::ReadBudget budget(impl_->options.read_budget);
      auto base = take(commit::inspect_zip(path,budget,impl_->options.zip_limits));
      auto source = take(asset_zip::file_source(path,true)); auto zip = take(asset_zip::ZipArchive::open(source,impl_->options.zip_limits));
      auto manifest = read_manifest(zip,impl_->options.codec_limits,budget); const auto support = classify(manifest.document.known());
      if (source->size() != base.size || hash_text(manifest.text) != base.manifest_sha256) continue;
      if (require_v2 && support == FormatSupport::supported) impl_->validate(manifest.document);
      base.revision = static_cast<std::int64_t>(repository::revision(manifest.document.known()));
      return AssetSnapshot(std::make_unique<AssetSnapshot::Impl>(ref,std::move(zip),std::move(manifest),std::move(base),support,support == FormatSupport::supported && impl_->options.mode == LibraryMode::read_write && !trashed,trashed));
    }
    fail(Errc::conflict,"am.repo.revision_conflict","Snapshot changed during acquisition");
  });
}
Result<AssetSnapshot> AssetRepository::snapshot(const AssetRef& ref, bool include_trash) const { return load(ref,true,include_trash); }
Result<AssetSnapshot> AssetRepository::snapshot(const BackupSource& source) const {
  return guard<AssetSnapshot>([&] {
    (void)impl_->path(source.ref);
    if(source.error)throw *source.error;
    if(!source.source)fail(Errc::invalid_argument,"am.backup.epoch_unavailable","Missing retained source");
    take(source.check_identity());
    asset_zip::ReadBudget budget(impl_->options.read_budget);
    auto zip=take(asset_zip::ZipArchive::open(source.source,impl_->options.zip_limits));
    auto manifest=read_manifest(zip,impl_->options.codec_limits,budget);
    if(string(manifest.document.known().at("asset"),"id")!=source.ref.asset_id)
      fail(Errc::conflict,"am.backup.source_changed","Retained asset identity differs from its path");
    const auto support=classify(manifest.document.known());
    if(support==FormatSupport::supported)impl_->validate(manifest.document);
    db::BaseSnapshot base;base.size=source.source->size();base.manifest_sha256=hash_text(manifest.text);
    base.revision=static_cast<std::int64_t>(repository::revision(manifest.document.known()));
    take(source.check_identity());
    return AssetSnapshot(std::make_unique<AssetSnapshot::Impl>(source.ref,std::move(zip),std::move(manifest),std::move(base),support,false,source.placement=="trash"));
  });
}
Result<VerificationReport> verify_snapshot(const AssetSnapshot& snapshot, const ContainerVerifyOptions& supplied,
                                           std::stop_token stop, asset_zip::ReadBudget* shared_budget) {
  return guard<VerificationReport>([&] {
    class StoppableSource final : public asset_zip::RandomAccessSource {
     public:
      std::shared_ptr<const asset_zip::RandomAccessSource> retained;
      std::stop_token stop;
      StoppableSource(std::shared_ptr<const asset_zip::RandomAccessSource> source, std::stop_token token)
          : retained(std::move(source)), stop(token) {}
      std::uint64_t size() const noexcept override { return retained->size(); }
      Result<std::size_t> read_at(std::uint64_t offset, std::span<std::byte> bytes) const override {
        if (stop.stop_requested()) return error(Errc::cancelled,"am.export.cancelled",{});
        return retained->read_at(offset, bytes);
      }
    };
    auto options = supplied;
    if (!options.semantic_validator) options.semantic_validator = std::make_shared<Invariants>(true);
    auto source = std::make_shared<StoppableSource>(snapshot.archive().source(), stop);
    auto archive = take(asset_zip::ZipArchive::open(source, options.zip_limits));
    asset_zip::ReadBudget budget(options.read_budget);
    const auto schema = shared_container_schema();
    return check_container(archive, snapshot.manifest(), options, {snapshot.ref(), {}}, shared_budget ? *shared_budget : budget,
                           [&] { schema.validate(snapshot.manifest()); });
  });
}
Result<VerificationReport> AssetRepository::verify(const AssetRef& ref, VerifyLevel level, const std::vector<std::string>& ids) const {
  return guard<VerificationReport>([&] {
    auto snap = take(load(ref,false)); asset_zip::ReadBudget budget(impl_->options.read_budget);
    return impl_->check(ref,snap.archive(),snap.manifest(),level,ids,budget);
  });
}
Result<std::vector<commit::RecoveryItem>> AssetRepository::recover(bool preserve_orphans, std::string orphan_reason) {
  return guard<std::vector<commit::RecoveryItem>>([&]() -> Result<std::vector<commit::RecoveryItem>> {
    impl_->require_write();
    Impl::WriterLease writer(*impl_);
    commit::RecoveryOptions options;
    options.preserve_orphans = preserve_orphans;
    options.orphan_reason = std::move(orphan_reason);
    options.journal = impl_->journal;
    options.lock_timeout = impl_->options.lock_timeout;
    options.zip_limits = impl_->options.zip_limits;
    options.on_committed = [&](const db::PendingOperation& row) -> Result<void> {
      if (row.kind == "restore_backup" && row.base && row.base->file_sha256) {
        auto snap = take(load({impl_->options.library_id,row.asset_id},false,true));
        unreadable_log(impl_->root,row,{},snap.revision(),impl_->options.sqlite_busy_wait);
        if (impl_->options.on_indexed) {
          try { impl_->options.on_indexed({snap.ref(),snap.revision(),row.op_id,snap.in_trash() ? "trash" : row.kind}); } catch (...) {}
        }
      }
      if (row.kind == "create" && impl_->options.on_indexed) {
        auto snap = take(load({impl_->options.library_id,row.asset_id},false));
        if (is_independent_copy(snap,impl_->options.codec_limits)) {
          try { impl_->options.on_indexed({snap.ref(),snap.revision(),row.op_id,"create"}); } catch (...) {}
        }
      }
      if (row.kind == "import_ready" && impl_->options.on_indexed) {
        auto snap = take(load({impl_->options.library_id, row.asset_id}, false));
        try {
          impl_->options.on_indexed({snap.ref(), snap.revision(), row.op_id, row.kind});
        } catch (...) {
        }
      }
      if ((row.kind == "trash" || row.kind == "restore" || row.kind == "purge") && impl_->options.on_indexed) {
        try {
          impl_->options.on_indexed({{impl_->options.library_id, row.asset_id}, 0, row.op_id, row.kind});
        } catch (...) {
        }
      }
      return {};
    };
    const auto before = take(impl_->journal->list());
    auto recovered = take(commit::recover(impl_->root, options));
    // The shared FSM only cleans an already-indexed row. An import can crash
    // before its repository notification, so replay that new-kind notification.
    for (auto& item : recovered)
      if (item.outcome == commit::RecoveryOutcome::cleaned) {
        for (const auto& row : before)
          if (row.op_id == item.op_id && row.kind == "import_ready" && row.state == db::CommitState::indexed) {
            auto notified = options.on_committed(row);
            if (!notified) {
              item.outcome = commit::RecoveryOutcome::failed;
              item.error = notified.error();
            }
          }
      }
    return recovered;
  });
}
Result<LifecycleResult> AssetRepository::lifecycle(const AssetRef& ref, std::string_view kind) {
  return guard<LifecycleResult>([&]() -> Result<LifecycleResult> {
    impl_->require_write();
    (void)impl_->path(ref);
    Impl::Lease lease(*impl_, ref);
    ImportSerialization::after_lease();
    commit::LifecycleRequest request;
    request.library_root = impl_->root;
    request.asset_id = ref.asset_id;
    request.kind = kind;
    request.journal = impl_->journal;
    request.lock_timeout = impl_->options.lock_timeout;
    request.hooks = impl_->options.test_hooks.commit;
    request.on_committed = [&](const db::PendingOperation& row) -> Result<void> {
      // Location events carry no manifest revision: even unreadable ZIPs can move.
      if (impl_->options.on_indexed) {
        try {
          impl_->options.on_indexed({ref, 0, row.op_id, row.kind});
        } catch (...) {
        }
      }
      return {};
    };
    return LifecycleResult{ref, take(commit::commit_lifecycle(request))};
  });
}
Result<LifecycleResult> AssetRepository::trash(const AssetRef& ref) { return lifecycle(ref, "trash"); }
Result<LifecycleResult> AssetRepository::restore(const AssetRef& ref) { return lifecycle(ref, "restore"); }
Result<LifecycleResult> AssetRepository::purge(const AssetRef& ref) { return lifecycle(ref, "purge"); }

namespace {
Path import_path(const Path& path) {
  auto result = std::filesystem::weakly_canonical(std::filesystem::absolute(path));
#ifdef _WIN32
  auto text = result.wstring();
  if (text.starts_with(L"\\\\?\\UNC\\"))
    result = Path(L"\\\\" + text.substr(8));
  else if (text.starts_with(L"\\\\?\\"))
    result = Path(text.substr(4));
#endif
  return result;
}
bool import_inside(const Path& root, const Path& source) {
  auto a = root.begin(), b = source.begin();
  for (; a != root.end(); ++a, ++b) {
    if (b == source.end()) return false;
#ifdef _WIN32
    const auto x = a->wstring(), y = b->wstring();
    if (CompareStringOrdinal(x.c_str(), static_cast<int>(x.size()), y.c_str(), static_cast<int>(y.size()), TRUE) !=
        CSTR_EQUAL)
      return false;
#else
    if (*a != *b) return false;
#endif
  }
  return true;
}
ImportAssetInfo import_info(const ManifestRead& manifest, U64 size) {
  const auto& j = manifest.document.known();
  const auto asset = j.find("asset"), format = j.find("format");
  if (asset == j.end() || !asset->is_object() || format == j.end() || !format->is_object())
    fail(Errc::corrupt_data, "am.repo.import_invalid", "Required asset identity is unavailable");
  const auto rev = revision(j);
  const auto version = format->find("version");
  const auto id = Uuid::parse_canonical(string(*asset, "id"));
  if (!rev || !id || id->version() != 4 || (id->bytes()[8] & 0xc0) != 0x80 || version == format->end() ||
      !version->is_object() || !version->contains("minor") || !number((*version)["minor"]))
    fail(Errc::corrupt_data, "am.repo.import_invalid", "Required asset identity or version is unavailable");
  return {std::to_string(size), rev, number((*version)["minor"]), hash_text(manifest.text)};
}
std::string import_file_hash(const std::shared_ptr<const asset_zip::RandomAccessSource>& source,
                              std::stop_token stop = {}) {
  auto sha = take(asset_zip::Sha256::create());
  std::array<std::byte, 65536> buffer{};
  for (U64 offset = 0; offset < source->size();) {
    if (stop.stop_requested()) fail(Errc::cancelled, "am.commit.cancelled", "Restore digest cancelled");
    const auto count = take(source->read_at(offset, buffer));
    if (!count) fail(Errc::conflict, "am.repo.import_current_changed", "Unexpected current file EOF");
    take(sha.update(std::span(buffer).first(count)));
    offset += count;
  }
  return hex(take(sha.finish()));
}
}  // namespace
Result<ImportReadyResult> AssetRepository::import_ready(const ImportReadyRequest& incoming,
                                                        ImportReadyResult* failure) {
  if (failure) *failure = {};
  return guard<ImportReadyResult>([&]() -> Result<ImportReadyResult> {
    ImportReadyResult out;
    out.ref.library_id = impl_->options.library_id;
    auto operation = guard<void>([&]() -> Result<void> {
      impl_->require_write();
      if(incoming.stop.stop_requested()) fail(Errc::cancelled,"am.commit.cancelled","Import cancelled before publication");
      const auto source_path = std::filesystem::absolute(incoming.source), root = import_path(impl_->root);
      if (import_inside(root, import_path(source_path)))
        fail(Errc::invalid_argument, "am.repo.import_source_inside_library", "Source is inside destination library");
      auto source = take(asset_zip::import_source(source_path,true));
      const db::BaseSnapshot source_base{source->size(),*source->file_mtime_ns(),{},{}};
      {
        const auto probe =
            take(asset_zip::probe_container(source, impl_->options.zip_limits, impl_->options.codec_limits));
        if (probe.outcome != asset_zip::ProbeOutcome::own) {
          if (probe.outcome == asset_zip::ProbeOutcome::own_unsupported_version) {
            out.classification = "unsupported_version";
            fail(Errc::unsupported, "am.repo.import_unsupported_version",
                 "Incoming major format version is unsupported");
          }
          if (probe.outcome == asset_zip::ProbeOutcome::own_corrupt) {
            out.classification = "invalid";
            out.verification.emplace();
            out.verification->v1 = CheckStatus::failed;
            out.verification->error = probe.error;
            fail(Errc::corrupt_data, "am.repo.import_invalid", "Incoming own container is corrupt");
          }
          out.classification = "not_own";
          fail(Errc::unsupported, "am.repo.not_own_format", "Source is not an own asset ZIP");
        }
        auto archive = take(asset_zip::ZipArchive::open(source, impl_->options.zip_limits));
        asset_zip::ReadBudget budget(impl_->options.read_budget);
        const auto manifest = read_manifest(archive, impl_->options.codec_limits, budget);
        auto info = guard<ImportAssetInfo>([&] { return import_info(manifest, source_base.size); });
        if (!info) { out.classification = "invalid"; throw info.error(); }
        out.incoming = std::move(*info);
        out.ref.asset_id = string(manifest.document.known()["asset"], "id");
      }
      (void)impl_->path(out.ref);
      Impl::Lease lease(*impl_, out.ref, incoming.stop);
      ImportSerialization::after_lease();
      bool publish = false;
      std::string current_zip_hash;
      asset_zip::ReadBudget budget(impl_->options.read_budget);
      commit::CommitRequest request(budget);
      request.stop = incoming.stop;
      request.library_root = impl_->root;
      request.target_path = impl_->path(out.ref);
      request.asset_id = out.ref.asset_id;
      request.kind = "import_ready";
      if (incoming.op_id) request.op_id = identifier(incoming.op_id);
      request.progress = incoming.progress;
      request.estimated_size = source_base.size;
      request.capabilities = impl_->capabilities;
      request.zip_limits = impl_->options.zip_limits;
      request.journal = impl_->journal;
      request.lock_timeout = impl_->options.lock_timeout;
      request.hooks = impl_->options.test_hooks.commit;
      request.copy_source.emplace();
      request.copy_source->path = source_path;
      request.copy_source->take_source = [&source] { return std::move(source); };
      request.copy_source->expected = source_base;
      request.copy_source->prepare = [&]() -> Result<std::optional<db::BaseSnapshot>> {
        return guard<std::optional<db::BaseSnapshot>>([&]() -> Result<std::optional<db::BaseSnapshot>> {
          const auto target = impl_->path(out.ref), trash = impl_->root / "trash" / (out.ref.asset_id + ".zip");
          const bool in_trash = std::filesystem::exists(paths::native(trash));
          const auto current_path = in_trash ? trash : target;
          std::optional<db::BaseSnapshot> base;
          if (std::filesystem::exists(paths::native(current_path))) {
            out.current =
                ImportAssetInfo{std::to_string(std::filesystem::file_size(paths::native(current_path))), {}, {}, {}};
            auto readable = guard<void>([&]() -> Result<void> {
              auto input = take(asset_zip::file_source(current_path, true));
              auto archive = take(asset_zip::ZipArchive::open(input, impl_->options.zip_limits));
              const auto manifest = read_manifest(archive, impl_->options.codec_limits, budget);
              const auto info = import_info(manifest, input->size());
              if (string(manifest.document.known()["asset"], "id") != out.ref.asset_id)
                fail(Errc::corrupt_data, "am.repo.import_invalid", "Current asset identity differs from path");
              current_zip_hash = import_file_hash(input);
              out.current = info;
              base = take(commit::inspect_zip(current_path, budget, impl_->options.zip_limits));
              if (base->manifest_sha256 != *info.manifest_sha256)
                fail(Errc::conflict, "am.repo.import_current_changed", "Current manifest changed during acquisition");
              return {};
            });
            if (!readable) {
              if (readable.error().code == Errc::resource_exhausted ||
                  readable.error().message_id == "am.repo.import_current_changed")
                throw readable.error();
              out.current = ImportAssetInfo{out.current->zip_size, {}, {}, {}};
              base.reset();
            }
          }
          if (in_trash)
            out.classification = "in_trash";
          else if (!out.current)
            out.classification = "new";
          else if (!out.current->manifest_sha256)
            out.classification = "current_unreadable";
          else if (out.current->manifest_sha256 == out.incoming->manifest_sha256)
            out.classification = "identical";
          else if (*out.incoming->revision > *out.current->revision)
            out.classification = "newer_revision";
          else if (*out.incoming->revision < *out.current->revision)
            out.classification = "older_revision";
          else
            out.classification = "same_revision_different";
          const bool replaceable = out.classification == "newer_revision" || out.classification == "older_revision" ||
                                   out.classification == "same_revision_different";
          if (incoming.replace_expected) {
            if (!replaceable)
              fail(Errc::invalid_argument, "am.repo.import_replace_not_applicable",
                   "Replacement is not applicable to this classification");
            if (*incoming.replace_expected != *out.current->manifest_sha256)
              fail(Errc::conflict, "am.repo.import_current_changed",
                   "Current manifest no longer equals the observed manifest");
          }
          publish = out.classification == "new" || (replaceable && incoming.replace_expected.has_value());
          if (!publish) {
            out.status = out.classification == "identical" ? "identical" : "conflict";
            if (out.status == "conflict")
              out.error = error(Errc::conflict, "am.repo.import_conflict", out.classification);
          }
          return in_trash ? std::nullopt : base;
        });
      };
      request.verifier = [&](const asset_zip::ZipArchive& zip) -> Result<void> {
        return guard<void>([&]() -> Result<void> {
          const auto actual = read_manifest(zip, impl_->options.codec_limits, budget);
          if (hash_text(actual.text) != *out.incoming->manifest_sha256)
            fail(Errc::conflict, "am.repo.import_source_changed", "Incoming manifest changed before copying");
          out.verification = impl_->check(out.ref, zip, actual.document, VerifyLevel::full, {}, budget);
          const auto& v = *out.verification;
          bool valid = v.v1 == CheckStatus::passed &&
                       (v.v2 == CheckStatus::passed || v.v2 == CheckStatus::not_applicable_newer_minor) &&
                       (v.v3 == CheckStatus::passed || v.v3 == CheckStatus::partial ||
                        (v.format_support == FormatSupport::newer_minor && v.v3 == CheckStatus::not_performed));
          for (const auto& stream : v.v4)
            if (stream.status != StreamStatus::verified_sha256 && stream.status != StreamStatus::verified_crc_size_only)
              valid = false;
          if (!valid || v.error) {
            auto e = error(Errc::corrupt_data, "am.repo.import_invalid", "Incoming copy failed required verification");
            if (v.error) e = std::move(e).caused_by(*v.error);
            throw e;
          }
          if (v.format_support == FormatSupport::newer_minor)
            out.warnings.push_back(
                error(Errc::unsupported, "am.repo.import_newer_minor", "Incoming minor version is newer")
                    .with_severity(Severity::warning));
          return {};
        });
      };
      request.copy_source->publish = [&](const db::NewFileEvidence& evidence) -> Result<bool> {
        if (out.classification == "identical") out.zip_bytes_identical = current_zip_hash == evidence.file_sha256;
        return publish;
      };
      auto committed = commit::commit_zip(request);
      if (!committed) {
        if (committed.error().message_id == "am.commit.verification_failed") {
          for (const Error* cause = &committed.error(); cause; cause = cause->cause.get())
            if (cause->message_id == "am.repo.import_source_changed") return *cause;
          if (!out.verification) {
            out.verification.emplace();
            out.verification->v1 = CheckStatus::failed;
            out.verification->error = committed.error();
          }
          return error(Errc::corrupt_data, "am.repo.import_invalid", "Temporary import verification failed")
              .caused_by(committed.error());
        }
        return committed.error();
      }
      if (!committed->no_op) {
        out.op_id = committed->op_id;
        out.status = out.classification == "new" ? "imported" : "replaced";
        if (out.classification == "older_revision")
          out.warnings.push_back(
              error(Errc::conflict, "am.repo.import_older_revision", "Explicit replacement uses an older revision")
                  .with_severity(Severity::warning));
        if (impl_->options.on_indexed) {
          try {
            impl_->options.on_indexed({out.ref, *out.incoming->revision, *out.op_id, "import_ready"});
          } catch (...) {
          }
        }
      }
      return {};
    });
    if (!operation) {
      out.status = "failed";
      out.error = operation.error();
      if (failure) *failure = out;
      return operation.error();
    }
    return out;
  });
}

Result<ChangeResult> AssetRepository::restore_backup(const RestoreBackupRequest& incoming) {
  return guard<ChangeResult>([&]() -> Result<ChangeResult> {
    impl_->require_write();
    auto digest = [](std::string_view value) {
      return value.size() == 64 && std::all_of(value.begin(), value.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
      });
    };
    if (!incoming.revision || !digest(incoming.sha256) || !digest(incoming.manifest_sha256))
      fail(Errc::invalid_argument, "am.repo.invalid_operation", "Invalid backup evidence");
    const AssetRef ref{impl_->options.library_id, incoming.asset_id};
    if (incoming.expected_revision.has_value() != incoming.expected_manifest_sha256.has_value())
      fail(Errc::invalid_argument,"am.repo.invalid_operation","Incomplete replacement evidence");
    if (incoming.expected_unreadable && (incoming.expected_revision || incoming.expected_manifest_sha256 || !digest(incoming.expected_unreadable->sha256)))
      fail(Errc::invalid_argument,"am.repo.invalid_operation","Unreadable and manifest replacement evidence are mutually exclusive");
    const auto active = impl_->path(ref), trash = impl_->root / "trash" / (ref.asset_id + ".zip");
    const auto target = incoming.target_in_trash ? trash : active;
    const auto source = import_path(incoming.source);
    if (import_inside(import_path(impl_->root), source))
      fail(Errc::invalid_argument, "am.repo.import_source_inside_library", "Backup source is inside destination library");
    const auto source_base = take(commit::inspect_copy_source(source));
    if (source_base.size != incoming.size)
      fail(Errc::conflict, "am.repo.restore_backup_invalid", "Backup ZIP size differs from manifest");
    Impl::Lease lease(*impl_, ref, incoming.stop);
    asset_zip::ReadBudget budget(impl_->options.read_budget);
    commit::CommitRequest request(budget);
    request.library_root = impl_->root; request.target_path = target;
    request.asset_id = ref.asset_id; request.kind = "restore_backup";
    request.stop = incoming.stop; request.estimated_size = incoming.size;
    request.capabilities = impl_->capabilities; request.zip_limits = impl_->options.zip_limits;
    request.journal = impl_->journal; request.lock_timeout = impl_->options.lock_timeout;
    request.hooks = impl_->options.test_hooks.commit;
    request.allow_unreadable_restore = incoming.expected_unreadable.has_value();
    request.precondition = [&]() -> Result<void> {
      return guard<void>([&]() -> Result<void> {
        if (!incoming.expected_revision && !incoming.expected_unreadable) impl_->require_absent(ref);
        else if (!std::filesystem::exists(paths::native(target)) || std::filesystem::exists(paths::native(incoming.target_in_trash ? active : trash)))
          fail(Errc::conflict,"am.repo.import_current_changed","Target placement changed");
        return {};
      });
    };
    request.copy_source.emplace();
    request.copy_source->path = source;
    request.copy_source->expected = source_base;
    if (incoming.expected_unreadable) {
      request.copy_source->prepare = [&]() -> Result<std::optional<db::BaseSnapshot>> {
        return guard<std::optional<db::BaseSnapshot>>([&]() -> Result<std::optional<db::BaseSnapshot>> {
          auto inspected = commit::inspect_copy_source(target,true);
          if (!inspected && inspected.error().code == Errc::not_found)
            return error(Errc::conflict,"am.repo.import_current_changed","Unreadable target disappeared after planning").caused_by(inspected.error());
          auto base = take(std::move(inspected));
          if (base.size != incoming.expected_unreadable->size || base.file_sha256 != incoming.expected_unreadable->sha256)
            fail(Errc::conflict,"am.repo.import_current_changed","Unreadable target bytes changed after planning");
          return std::optional<db::BaseSnapshot>(std::move(base));
        });
      };
      request.on_preserved = [&](const db::PendingOperation& row, std::string_view method) -> Result<void> {
        return guard<void>([&]() -> Result<void> { unreadable_log(impl_->root,row,method,0,impl_->options.sqlite_busy_wait); return {}; });
      };
      request.on_committed = [&](const db::PendingOperation& row) -> Result<void> {
        return guard<void>([&]() -> Result<void> {
          unreadable_log(impl_->root,row,{},incoming.revision,impl_->options.sqlite_busy_wait);
          if (impl_->options.on_indexed) {
            try { impl_->options.on_indexed({ref,incoming.revision,row.op_id,incoming.target_in_trash ? "trash" : "restore_backup"}); } catch (...) {}
          }
          return {};
        });
      };
    }
    if (incoming.expected_revision) request.copy_source->prepare = [&]() -> Result<std::optional<db::BaseSnapshot>> {
      return guard<std::optional<db::BaseSnapshot>>([&]() -> Result<std::optional<db::BaseSnapshot>> {
        auto loaded = load(ref,false,true);
        if (!loaded) {
          const auto& cause = loaded.error();
          if (cause.code == Errc::corrupt_data || cause.code == Errc::unsupported ||
              cause.code == Errc::not_found || cause.code == Errc::conflict)
            return error(Errc::conflict,"am.repo.import_current_changed","Target became unreadable or changed after planning").caused_by(cause);
          return cause;
        }
        const auto& current = *loaded;
        if (current.revision() != *incoming.expected_revision || current.in_trash() != incoming.target_in_trash ||
            current.base().manifest_sha256 != *incoming.expected_manifest_sha256)
          fail(Errc::conflict,"am.repo.import_current_changed","Target revision, placement or manifest changed");
        return std::optional<db::BaseSnapshot>(current.base());
      });
    };
    ChangeResult result; result.ref = ref; result.revision = incoming.revision;
    request.verifier = [&](const asset_zip::ZipArchive& zip) -> Result<void> {
      return guard<void>([&]() -> Result<void> {
        const auto manifest = read_manifest(zip, impl_->options.codec_limits, budget);
        const auto info = import_info(manifest, zip.source()->size());
        if (string(manifest.document.known()["asset"], "id") != incoming.asset_id ||
            info.revision != incoming.revision || info.manifest_sha256 != incoming.manifest_sha256 ||
            import_file_hash(zip.source(), incoming.stop) != incoming.sha256)
          fail(Errc::conflict, "am.repo.restore_backup_invalid", "Backup identity or digest differs from manifest");
        result.verification = impl_->check(ref, zip, manifest.document, VerifyLevel::quick, {}, budget);
        const auto& report = result.verification;
        if (report.error || report.v1 != CheckStatus::passed ||
            (report.v2 != CheckStatus::passed && report.v2 != CheckStatus::not_applicable_newer_minor) ||
            report.v3 == CheckStatus::failed)
          fail(Errc::corrupt_data, "am.repo.restore_backup_invalid", "Backup ZIP failed structural verification");
        return {};
      });
    };
    auto committed = commit::commit_zip(request);
    if (!committed && (incoming.expected_revision || incoming.expected_unreadable) && committed.error().message_id == "am.commit.base_changed")
      fail(Errc::conflict,"am.repo.import_current_changed","Target changed before replacement");
    result.commit = take(std::move(committed));
    result.op_id = result.commit->op_id;
    if (impl_->options.on_indexed && !incoming.expected_unreadable) {
      try { impl_->options.on_indexed({ref, result.revision, result.op_id, incoming.target_in_trash ? "trash" : "restore_backup"}); } catch (...) {}
    }
    return result;
  });
}

namespace {
struct ArchivePassState {
  std::shared_ptr<const archive::ZipInputSnapshot> expected;
  std::shared_ptr<archive::ZipInputJob> job;
  std::optional<archive::ZipInput> preflight, packing;
  std::optional<std::string> sha256;
};
// Retain only the first 64 KiB of one input. Preserve the original first-read
// length for compression, even when a ZIP stream returns short reads.
struct Sample {
  std::vector<std::byte> bytes;
  std::size_t first = 0;
  void append(std::span<const std::byte> block, bool probe) {
    if (bytes.empty()) first = block.size();
    else if (!probe) return;
    const auto part = block.first(std::min(block.size(), 65536 - bytes.size()));
    bytes.insert(bytes.end(), part.begin(), part.end());
  }
  std::span<const std::byte> compression() const { return std::span(bytes).first(first); }
};
struct NewSource {
  Path path; U64 size; std::string sha;
  asset_zip::CompressionMethod method;
  std::stop_token stop;
  std::optional<std::string> expected_sha256;
  std::string file_id;
  std::optional<SourceFailure>* failure = nullptr;
  std::shared_ptr<ArchivePassState> archive{};
  std::size_t archive_index=0;
  bool imported=false;
  FileKind signature = FileKind::unknown;
  std::optional<paths::FileIdentity> identity{};
};
void check_stop(std::stop_token stop) {
  if (stop.stop_requested()) fail(Errc::cancelled,"am.commit.cancelled","Import cancelled before publication");
}
template<class T> T read_source(Result<T> result, const std::string& id, std::optional<SourceFailure>* failure) {
  if (!result && failure && (result.error().code == Errc::io_error || result.error().code == Errc::not_found))
    *failure = SourceFailure{id,result.error()};
  return take(std::move(result));
}
[[noreturn]] void changed_source(const std::string& id, std::optional<SourceFailure>* failure, const char* detail) {
  auto cause=error(Errc::conflict,"am.repo.source_changed",detail);
  if(failure) *failure=SourceFailure{id,cause,false};
  throw cause;
}
template<class T> T read_archive(Result<T> result,const std::string& id,std::optional<SourceFailure>* failure) {
  if(!result && failure && (result.error().code==Errc::io_error || result.error().code==Errc::not_found || result.error().code==Errc::corrupt_data))
    *failure=SourceFailure{id,result.error(),true};
  return take(std::move(result));
}
archive::ZipInput& archive_pass(ArchivePassState& state,bool packing,std::stop_token stop,
                               const std::string& id,std::optional<SourceFailure>* failure) {
  auto& current=packing?state.packing:state.preflight;
  if(!current) {
    check_stop(stop);
    auto attempt=archive::open_snapshot(*state.expected,state.job,stop);
    if(!attempt) {
      // Reopening a nested archive reads bytes, so a sticky input limit may fire here; it is not a source change.
      if((!state.job || state.job->exceeded_limit().empty()) &&(state.sha256 || state.expected->sha256) && (attempt.error().code==Errc::corrupt_data || attempt.error().code==Errc::unsupported || attempt.error().code==Errc::not_found))
        changed_source(id,failure,"Archive became unreadable after its snapshot");
      throw attempt.error(); // Whole-container failures must not become per-record retries.
    }
    auto opened=take(std::move(attempt));
    if(opened.identity()!=state.expected->entries) changed_source(id,failure,"Archive listing differs from its snapshot");
    auto digest=take(opened.sha256(stop));
    if((state.expected->sha256 && digest!=*state.expected->sha256) || (state.sha256 && digest!=*state.sha256))
      changed_source(id,failure,"Archive SHA-256 changed between passes");
    state.sha256=digest; current=std::move(opened);
  }
  return *current;
}
NewSource preflight_archive(std::shared_ptr<ArchivePassState> state,std::size_t index,std::string_view name,
                             std::stop_token stop,const std::string& id,std::optional<SourceFailure>* failure,bool probe) {
  auto& zip=archive_pass(*state,false,stop,id,failure);
  if(index>=zip.entries().size()) changed_source(id,failure,"Archive index changed");
  auto stream=read_archive(zip.open_entry(index),id,failure);
  auto hash=take(asset_zip::Sha256::create());
  std::array<std::byte,65536> bytes{}; Sample sample;
  U64 size=0;
  for(;;) {
    check_stop(stop);
    const auto n=read_archive(stream.read(bytes),id,failure); if(!n) break;
    sample.append(std::span(bytes).first(n), probe);
    take(hash.update(std::span(bytes).first(n))); size+=n;
  }
  NewSource source{state->expected->path,size,hex(take(hash.finish())),take(asset_zip::choose_method(name,sample.compression())),stop,{},id,failure};
  if (probe) source.signature = manifest_signature(sample.bytes, size);
  source.archive=std::move(state); source.archive_index=index;
  return source;
}
void validate_source(const Path& path, const std::optional<paths::FileIdentity>& expected) {
  if (!expected) return;
  auto current = paths::open_source(path,false);
  if (!current || (*current)->identity() != *expected)
    fail(Errc::conflict,"am.repo.source_changed","Source is missing or changed since enqueue");
}
// The identity must come from the same no-follow handle that supplies the bytes.
// Rechecking the path at EOF also detects replacement of a still-open POSIX inode.
class CheckedInput final : public asset_zip::RandomAccessSource {
  std::shared_ptr<const paths::OpenedFile> source_;
 public:
  CheckedInput(const Path& path, const paths::FileIdentity& expected) {
    auto opened = paths::open_source(path,false);
    if (!opened || (*opened)->identity() != expected)
      fail(Errc::conflict,"am.repo.source_changed","Source is missing or changed since enqueue");
    source_ = std::move(*opened);
  }
  U64 size() const noexcept override { return source_->identity().size; }
  Result<std::size_t> read_at(U64 offset, std::span<std::byte> data) const override {
    return source_->read_at(offset,data);
  }
};
std::shared_ptr<const asset_zip::RandomAccessSource> open_input(const Path& path, bool imported,
    const std::optional<paths::FileIdentity>& identity, const std::string& id, std::optional<SourceFailure>* failure) {
  if (identity) return std::make_shared<CheckedInput>(path,*identity);
  return read_source(imported ? asset_zip::import_source(path) : asset_zip::file_source(path),id,failure);
}
NewSource preflight(const Path& path, std::string_view name, std::stop_token stop = {},
                    const std::string& id = {}, std::optional<SourceFailure>* failure = nullptr, bool imported=false, bool probe=false,
                    const std::optional<paths::FileIdentity>& identity = {}, const commit::ImportProgress& progress = {}) {
  check_stop(stop);
  auto source = open_input(path,imported,identity,id,failure);
  auto hash = take(asset_zip::Sha256::create());
  std::array<std::byte,65536> bytes{}; Sample sample;
  for (U64 offset = 0; offset < source->size();) {
    check_stop(stop);
    const auto count = read_source(source->read_at(offset,bytes),id,failure); if (!count) fail(Errc::conflict,"am.repo.source_changed","Unexpected source EOF");
    sample.append(std::span(bytes).first(count), probe);
    take(hash.update(std::span(bytes).first(count))); offset += count;
    if (progress) progress("reading",{},count,false);
  }
  validate_source(path,identity);
  NewSource result{path,source->size(),hex(take(hash.finish())),take(asset_zip::choose_method(name,sample.compression())),stop,{},id,failure};
  if (probe) result.signature = manifest_signature(sample.bytes, result.size);
  result.imported=imported;
  result.identity=identity;
  return result;
}
struct Plan {
  FileWrite job;
  Json rows = Json::array();
  bool cover_preserved = false;
  std::function<Result<void>()> precondition;
  bool metadata_edit = false;
  std::vector<TypeMismatch> mismatches;
  commit::ImportProgress progress;
  unsigned cpu_slots = 1;
  std::stop_token stop; std::optional<SourceFailure>* failure = nullptr;
  std::map<std::string,NewSource> sources; std::set<std::string> removed_ids; Json changes = Json::array();
  std::map<Path,std::shared_ptr<ArchivePassState>> archives;
};
Json& file(Json& j, const std::string& id) {
  if (j.contains("files")) for (auto& f : j["files"]) if (string(f,"id") == id) return f;
  fail(Errc::invalid_argument,"am.repo.invalid_operation","Unknown FileID: " + id);
}
std::string base_name(const Json& f) {
  const auto path = string(f,"storage_path");
  return path.substr(path.rfind('/') + 1);
}
bool contains_file(const Json& group, const std::string& id) {
  const auto& refs = array(group,"file_refs");
  return std::find(refs.begin(),refs.end(),id) != refs.end();
}
void dependency_check(const Json& j, const Json& target, const std::set<std::string>& removed, bool removing) {
  const auto id = string(target,"id");
  const auto name = base_name(target) + " (" + id + ") ";
  std::set<std::string> groups;
  if (removing) for (const auto& group : array(j,"groups"))
    if (contains_file(group,id)) groups.insert(string(group,"id"));
  auto dependencies = [&](const Json& entry, const std::string& field) {
    const auto deps = entry.find("dependencies");
    bool blocked = deps == entry.end() || string(*deps,"state") == "unknown";
    if (!blocked) for (const auto& ref : array(*deps,"refs")) {
      const auto kind = string(ref,"kind");
      blocked |= kind == "file" && string(ref,"file_id") == id;
      if (removing) {
        blocked |= kind == "group" && groups.contains(string(ref,"group_id"));
        blocked |= kind == "field_value" && string(ref,"owner_scope") == "file" && string(ref,"owner_id") == id;
      }
    }
    if (blocked) throw Error::make(Errc::needs_decision,"Extension dependency prevents changing file",name+field)
        .in("storage.repository").id("am.repo.extension_dependency").allow(ErrorAction::decide);
  };
  auto referenced = [&](const std::string& field) {
    fail(Errc::needs_decision,"am.files.referenced",name+field);
  };
  if (j.contains("extensions")) for (const auto& [key,value] : j.at("extensions").items())
    dependencies(value,"extensions/"+key);
  std::set<std::string> refs, plugins;
  for (const auto& def : array(j,"field_definitions")) {
    const auto field = string(def,"id"), type = string(def,"type");
    if (type.starts_with("plugin:")) plugins.insert(field);
    if (type != "file_ref") continue;
    refs.insert(field);
    if (removing && string(def,"default") == id) referenced("field_definitions/"+field+"/default");
  }
  auto inspect = [&](const Json& owner, const std::string& scope) {
    if (!owner.contains("metadata")) return;
    const auto& meta = owner.at("metadata");
    const auto prefix = scope+"/"+string(owner,"id")+"/metadata/";
    if (removing && meta.contains("license") && string(meta.at("license"),"file_ref") == id)
      referenced(prefix+"license/file_ref");
    for (const auto& row : array(meta,"custom_values")) {
      const auto field = string(row,"field_id");
      if (plugins.contains(field)) dependencies(row,prefix+"custom_values/"+field);
      if (removing && refs.contains(field) && string(row,"value") == id) referenced(prefix+"custom_values/"+field);
    }
    if (removing) for (const auto& claim : array(meta,"claims")) {
      if (!claim.contains("value")) continue;
      const auto& t = claim.at("target");
      const auto path = prefix+"claims/"+string(claim,"id")+"/";
      if (string(t,"kind") == "standard" && string(t,"field") == "license" &&
          string(claim.at("value"),"file_ref") == id) referenced(path+"license/file_ref");
      if (string(t,"kind") == "custom" && refs.contains(string(t,"field_id")) && string(claim,"value") == id)
        referenced(path+string(t,"field_id"));
    }
  };
  inspect(j.at("asset"),"asset");
  for (const auto& g : array(j,"groups")) inspect(g,"groups");
  for (const auto& f : array(j,"files")) if (!removed.contains(string(f,"id"))) inspect(f,"files");
}

void check_targets(const Json& doc, const ChangeRequest& request) {
  auto check = [&](const std::string& id, const std::string& hash, bool cover) {
    for (const auto& f : array(doc,"files")) if (string(f,"id") == id && string(f,"sha256") == hash) {
      if (cover) {
        const auto type = f.contains("type") ? string(f.at("type"),"id") :
            std::string(file_types::from_path(string(f,"storage_path")));
        if (file_types::group(type) != file_types::Class::image)
          fail(Errc::invalid_argument,"am.metadata.cover_not_image",id);
      }
      return;
    }
    fail(Errc::conflict,"am.files.version_changed",id);
  };
  for (const auto& op : request.ops) {
    if (const auto* add = std::get_if<AddFiles>(&op); add && add->cover)
      check(add->cover->file_id,add->cover->sha256,true);
    if (const auto* remove = std::get_if<RemoveFile>(&op); remove && remove->expected_sha256)
      check(remove->file_id,*remove->expected_sha256,false);
    if (const auto* replace = std::get_if<ReplaceFileContent>(&op); replace && replace->expected_sha256)
      check(replace->file_id,*replace->expected_sha256,false);
  }
}

void detach_file(Json& doc, Plan& plan, const std::string& id) {
  if (doc.contains("previews")) {
    auto& previews = doc.at("previews");
    auto& items = previews.at("items");
    for (auto i = items.begin(); i != items.end();) {
      if (string(*i,"file_id") != id) { ++i; continue; }
      const auto preview = string(*i,"id");
      plan.changes.push_back({{"kind","preview_remove"},{"target",preview}});
      i = items.erase(i);
    }
    // Erasing a member of an ordered object can invalidate the items reference.
    if (previews.contains("primary_id") && std::none_of(items.begin(),items.end(),[&](const Json& row) {
          return string(row,"id") == string(previews,"primary_id");
        })) previews.erase("primary_id");
  }
  if (doc.contains("groups")) for (auto& group : doc.at("groups")) {
    if (!group.contains("file_refs")) group["file_refs"] = Json::array();
    if (!contains_file(group,id)) continue;
    auto& refs = group.at("file_refs");
    refs.erase(std::remove(refs.begin(),refs.end(),Json(id)),refs.end());
    plan.changes.push_back({{"kind","group_change"},{"target",group.at("id")}});
  }
}
std::string extension(std::string name) {
  const auto dot = name.rfind('.');
  if (dot == std::string::npos || dot == 0) return {};
  name.erase(0,dot);
  for (auto& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a'-'A'));
  return name;
}
void update_type(Json& f, const NewSource& source) {
  auto group = [](std::string_view type) {
    using C = file_types::Class;
    const auto c = file_types::group(type);
    return c == C::mesh || c == C::cad ? C::mesh : c == C::image ? C::image : C::other;
  };
  const auto path = string(f,"storage_path");
  const auto old = f.contains("type") ? string(f.at("type"),"id") :
      std::string(path.starts_with("content/") ? file_types::from_path(path) : std::string_view{});
  const auto raw = source.path.filename().u8string();
  const std::string name(raw.begin(),raw.end());
  const auto signature = file_types::signature_id(source.signature);
  const auto next = signature.empty() ? file_types::from_path(name) : signature;
  const auto a = extension(base_name(f)), b = extension(name);
  if (a != b || group(old) != group(next))
    fail(Errc::invalid_argument,"am.files.incompatible",base_name(f)+" ("+a+") -> "+name+" ("+b+")");
  if (next.empty()) f.erase("type");
  else f["type"] = {{"id",next},{"by",signature.empty() ? "extension" : "signature"}};
}
void set_cover(Json&,Plan&,const SetMetadata&);
void collision_check(const Json& j, const std::set<std::string>& opaque) {
  std::set<std::string> used{unicode::path_collision_key("manifest.json")};
  auto add = [&](std::string_view name) {
    if (!used.insert(unicode::path_collision_key(name)).second) fail(Errc::conflict,"am.repo.path_collision",std::string(name));
    if (name.size() > 200 || !paths::check_container_path(name)) fail(Errc::invalid_argument,"am.repo.invalid_operation","Unsafe or oversized container path");
  };
  for (const auto& f : registered(j)) add(f.path); for (const auto& p : opaque) add(p);
}
void add_files(Json& j, Plan& plan, const AddFiles& add, const std::set<std::string>& opaque) {
  const auto input_id = string(add.input,"id"); if (!uuid4(input_id)) fail(Errc::invalid_argument,"am.repo.invalid_operation","InputID must be UUIDv4");
  const bool own = !add.files.empty() && add.files.front().identity.has_value();
  Json input = add.input;
  std::map<std::pair<std::string,std::string>,std::string> seen;
  if (own) {
    input["objects"] = Json::array();
    input["entries"] = Json::array();
    for (const auto& f : array(j,"files"))
      seen.try_emplace(std::make_pair(string(f,"size_bytes"),string(f,"sha256")),string(f,"id"));
  }
  std::size_t index = 0;
  std::set<std::string> ids; for (const auto& f : array(j,"files")) ids.insert(string(f,"id")); for (const auto& f : array(j,"historical_files")) ids.insert(string(f,"id"));
  std::set<std::string> used{unicode::path_collision_key("manifest.json")};
  for (const auto& record : registered(j)) used.insert(unicode::path_collision_key(record.path));
  for (const auto& name : opaque) used.insert(unicode::path_collision_key(name));
  for (const auto& f : add.files) {
    const auto path = "content/"+input_id+"/"+f.path;
    if (!used.insert(unicode::path_collision_key(path)).second) fail(Errc::conflict,"am.repo.path_collision",path);
    if (path.size()>200 || !paths::check_container_path(path)) fail(Errc::invalid_argument,"am.repo.invalid_operation","Unsafe or oversized container path");
  }
  for (const auto& f : add.files) {
    if (f.origin_kind != "imported" && f.origin_kind != "user_added") fail(Errc::invalid_argument,"am.repo.invalid_operation","AddFiles origin must be imported or user_added");
    const auto id = identifier(f.file_id), path = "content/" + input_id + "/" + f.path;
    if (!ids.insert(id).second) fail(Errc::conflict,"am.repo.path_collision","FileID already exists: " + id);
    const bool probe = f.probe == TypeProbe::signature;
    auto source = [&] {
      if(!f.archive_entry) return preflight(f.source,path,plan.stop,id,plan.failure,f.origin_kind=="imported",probe,f.identity,plan.job.progress);
      if(!f.source.empty() || !f.archive_entry->archive)
        fail(Errc::invalid_argument,"am.repo.invalid_operation","Archive input requires exactly one content source");
      const auto& expected=f.archive_entry->archive;
      const auto key=std::filesystem::absolute(expected->path).lexically_normal();
      auto& state=plan.archives[key];
      if(!state) {
        state=std::make_shared<ArchivePassState>(); state->expected=expected;
        if(expected->job) state->job=expected->job;
        else {
          archive::ZipInputHooks hooks;
          hooks.cancelled=[stop=plan.stop] { return stop.stop_requested(); };
          state->job=std::make_shared<archive::ZipInputJob>(archive::ZipInputLimits{},std::move(hooks));
        }
      } else if(state->expected.get()!=expected.get() &&
          (state->expected->entries!=expected->entries || state->expected->sha256!=expected->sha256))
        changed_source(id,plan.failure,"Conflicting archive snapshots in one request");
      return preflight_archive(state,f.archive_entry->index,path,plan.stop,id,plan.failure,probe);
    }();
    source.expected_sha256 = f.expected_sha256;
    if (f.expected_sha256 && source.sha != *f.expected_sha256)
      changed_source(id,plan.failure,"Source differs from expected SHA-256");
    if (own) {
      auto object = add.input.at("objects").at(index);
      const auto& entry = add.input.at("entries").at(index++);
      object["sha256"] = source.sha;
      const auto [match,first] = seen.try_emplace(std::make_pair(std::to_string(source.size),source.sha),id);
      const bool skip = add.skip_duplicates && !first;
      plan.rows.push_back({{"name",object.at("name")},{"file_id",skip ? match->second : id},
                           {"sha256",source.sha},{"status",skip ? "skipped_duplicate" : "added"}});
      if (skip) continue;
      input["objects"].push_back(std::move(object));
      input["entries"].push_back(entry);
    }
    Json record{{"id",id},{"storage_path",path},{"size_bytes",std::to_string(source.size)},{"sha256",source.sha},{"origin_kind",f.origin_kind}};
    if (f.metadata) record["metadata"] = *f.metadata;
    const auto signature = f.probe == TypeProbe::project_3mf ? std::string_view("3mf")
                                                            : file_types::signature_id(source.signature);
    if (!signature.empty()) {
      if (f.type && f.type->at("id").get_ref<const std::string&>() != signature)
        plan.mismatches.push_back({id, f.type->at("id").get<std::string>(), std::string(signature)});
      record["type"] = {{"id", signature}, {"by", "signature"}};
    } else if (f.type) record["type"] = *f.type;
    j["files"].push_back(record); plan.sources.emplace(path,std::move(source)); plan.changes.push_back({{"kind","file_add"},{"target",id}});
  }
  if (own && input.at("objects").empty()) return;
  if (add.cover) {
    if (j.contains("previews") && j.at("previews").contains("primary_id")) plan.cover_preserved = true;
    else set_cover(j,plan,{"previews","primary_id",Json(add.cover->file_id),true});
  }
  collision_check(j,opaque);
  if (!j.contains("inputs")) j["inputs"] = Json::array();
  for (const auto& i : j["inputs"]) if (string(i,"id") == input_id) fail(Errc::invalid_argument,"am.repo.invalid_operation","InputID already exists");
  j["inputs"].push_back(std::move(input));
}
void precheck_add_paths(const Json& j, const std::vector<ChangeOperation>& operations, const std::set<std::string>& opaque) {
  std::map<std::string,std::string> current;
  std::set<std::string> used{unicode::path_collision_key("manifest.json")};
  for (const auto& f : registered(j)) { auto key=unicode::path_collision_key(f.path); current.emplace(f.id,key); used.insert(key); }
  for (const auto& p : opaque) used.insert(unicode::path_collision_key(p));
  for (const auto& op : operations) {
    if (const auto* remove=std::get_if<RemoveFile>(&op)) {
      auto found=current.find(remove->file_id); if (found!=current.end()) { used.erase(found->second); current.erase(found); }
    }
    if (const auto* add=std::get_if<AddFiles>(&op)) for (const auto& f : add->files) {
      const auto path="content/"+string(add->input,"id")+"/"+f.path;
      auto key=unicode::path_collision_key(path);
      if (!used.insert(key).second) fail(Errc::conflict,"am.repo.path_collision",path);
      if (path.size()>200 || !paths::check_container_path(path)) fail(Errc::invalid_argument,"am.repo.invalid_operation","Unsafe or oversized container path");
      if (f.file_id) current.emplace(*f.file_id,std::move(key));
    }
  }
}
auto find_record(const Json& records, std::string_view key, const std::string& id) {
  return std::find_if(records.begin(),records.end(),[&](const Json& record) { return string(record,key) == id; });
}

// The manifest DOM retains object member order. Edits compare JSON values
// without treating a different ordering of object members as new metadata.
bool same_metadata(const Json& left, const Json& right) {
  return left == right || nlohmann::json(left) == nlohmann::json(right);
}

// The active value and its references must come from the same locked snapshot.
void check_value_references(const Json& j, const Json& owner, const std::string& scope,
                            const std::string& field, bool custom, const std::optional<Json>& replacement) {
  auto referenced = [&] { fail(Errc::needs_decision,"am.metadata.value_referenced",field); };
  const auto& metadata = owner.at("metadata");
  for (const auto& claim : array(metadata,"claims")) {
    if (string(claim,"relation") != "supports_selected") continue;
    const auto& target = claim.at("target");
    const auto kind = string(target,"kind");
    if (custom && kind == "custom" && string(target,"field_id") == field) referenced();
    if (custom || string(target,"field") != field) continue;
    if (kind == "standard" && field != "tags" && field != "categories" && field != "links") referenced();
    if (kind == "standard_item" && field == "authors") {
      const auto id = string(target,"item_id");
      const auto& before = array(metadata,"authors");
      const auto& after = replacement && replacement->is_array() ? *replacement : empty_array();
      const auto old_author = find_record(before,"id",id);
      const auto new_author = find_record(after,"id",id);
      if (old_author == before.end() || new_author == after.end() || !same_metadata(*old_author,*new_author)) referenced();
    }
  }
  auto dependencies = [&](const Json& source) {
    const auto it = source.find("dependencies");
    if (it == source.end() || string(*it,"state") == "unknown") referenced();
    for (const auto& ref : array(*it,"refs"))
      if (custom && string(ref,"kind") == "field_value" && string(ref,"owner_scope") == scope &&
          string(ref,"owner_id") == string(owner,"id") && string(ref,"field_id") == field) referenced();
  };
  if (j.contains("extensions")) for (const auto& extension : j.at("extensions")) dependencies(extension);
  std::set<std::string> plugin_fields;
  for (const auto& definition : array(j,"field_definitions"))
    if (string(definition,"type").starts_with("plugin:")) plugin_fields.insert(string(definition,"id"));
  if (plugin_fields.empty()) return;
  auto inspect_values = [&](const Json& container) {
    if (!container.contains("metadata")) return;
    for (const auto& entry : array(container.at("metadata"),"custom_values"))
      if (plugin_fields.contains(string(entry,"field_id"))) dependencies(entry);
  };
  inspect_values(j.at("asset"));
  for (const auto& group : array(j,"groups")) inspect_values(group);
  for (const auto& f : array(j,"files")) inspect_values(f);
}

// The protected previews scope uses a current FileID as input. Resolve it under
// the same lease as the other edits and keep the existing preview identity.
void set_cover(Json& j, Plan& plan, const SetMetadata& op) {
  if (op.field != "primary_id" || !op.protect_references || !op.value || !op.value->is_string())
    fail(Errc::invalid_argument,"am.repo.invalid_operation","Expected a cover file");
  const auto id = op.value->get<std::string>();
  const auto& files = array(j,"files");
  const auto found = find_record(files,"id",id);
  if (found == files.end()) fail(Errc::conflict,"am.metadata.cover_missing",id);
  const auto type = found->contains("type") ? string(found->at("type"),"id") :
      std::string(file_types::from_path(string(*found,"storage_path")));
  if (file_types::group(type) != file_types::Class::image)
    fail(Errc::invalid_argument,"am.metadata.cover_not_image",id);
  auto& previews = j["previews"];
  auto& items = previews["items"];
  std::string primary;
  for (const auto& item : items) {
    if (string(item,"file_id") != id) continue;
    if (string(item,"id") == string(previews,"primary_id")) return;
    if (primary.empty()) primary = string(item,"id");
  }
  if (primary.empty()) {
    primary = Uuid::v4().to_string();
    items.push_back({{"id",primary},{"file_id",id}});
    plan.changes.push_back({{"kind","preview_add"},{"target",primary}});
  }
  previews["primary_id"] = primary;
  plan.changes.push_back({{"kind","metadata_set"},{"target","previews"},{"field","primary_id"}});
}

void set_definition(Json& j, Plan& plan, const SetFieldDefinition& op) {
  const auto id = string(op.definition,"id");
  if (id.empty()) fail(Errc::invalid_argument,"am.repo.invalid_operation","Missing FieldID");
  auto& definitions = j["field_definitions"];
  const auto found = find_record(definitions,"id",id);
  if (string(op.definition,"type").starts_with("plugin:") ||
      (found != definitions.cend() && string(*found,"type").starts_with("plugin:")))
    fail(Errc::unsupported,"am.metadata.unsupported_type",id);
  if (found == definitions.cend()) definitions.push_back(op.definition);
  else {
    if (same_metadata(*found,op.definition)) return;
    if (!op.definition.contains("schema_revision") ||
        number(op.definition.at("schema_revision")).value_or(0) <= number(found->at("schema_revision")).value_or(0))
      fail(Errc::invalid_argument,"am.repo.invalid_operation","Changed field definition requires a newer schema revision");
    const auto index = std::distance(definitions.cbegin(),found);
    definitions[static_cast<Json::size_type>(index)] = op.definition;
  }
  plan.changes.push_back({{"kind","field_definition_change"},{"target",id}});
}

bool same_custom_value(const Json& old, const Json& next, const Json& definition) {
  if (same_metadata(old,next)) return true;
  // Option IDs are a set in format 1.0. Retain the original ordering on a no-op.
  if (string(definition,"type") != "multi_enum" || !next.contains("value") ||
      !old.at("value").is_array() || !next.at("value").is_array()) return false;
  auto before = old, after = next;
  std::sort(before["value"].begin(),before["value"].end());
  std::sort(after["value"].begin(),after["value"].end());
  return same_metadata(before,after);
}

void set_custom_value(Json& j, Plan& plan, const SetCustomValue& op, Json& owner) {
  if (op.field_id.empty() || (op.value && (string(*op.value,"field_id") != op.field_id || !op.value->contains("value"))))
    fail(Errc::invalid_argument,"am.repo.invalid_operation","Custom value requires a matching FieldID and value");
  const auto& definitions = array(j,"field_definitions");
  const auto definition = find_record(definitions,"id",op.field_id);
  const auto& values = owner.contains("metadata") ? array(owner.at("metadata"),"custom_values") : empty_array();
  const auto old = find_record(values,"field_id",op.field_id);
  if (definition == definitions.end()) {
    if (!op.value && old == values.end()) return;
    fail(Errc::invalid_argument,"am.repo.invalid_operation","Unknown FieldID: " + op.field_id);
  }
  if (string(*definition,"type").starts_with("plugin:")) fail(Errc::unsupported,"am.metadata.unsupported_type",op.field_id);
  if (old == values.end()) {
    if (!op.value) return;
    owner["metadata"]["custom_values"].push_back(*op.value);
  } else {
    if (op.value && same_custom_value(*old,*op.value,*definition)) return;
    check_value_references(j,owner,op.file_id ? "file" : "asset",op.field_id,true,op.value);
    auto& entries = owner.at("metadata").at("custom_values");
    if (op.value) entries[static_cast<Json::size_type>(std::distance(values.begin(),old))] = *op.value;
    else entries.erase(old);
  }
  plan.changes.push_back({{"kind","metadata_set"},{"target",op.file_id ? "file:" + *op.file_id : "asset"},
                          {"field",op.field_id}});
}

std::string trim_name(std::string_view text) {
  // Unicode White_Space, preserving the exact bytes between the edges.
  static constexpr std::string_view spaces[] = {
      " ", "\t", "\n", "\v", "\f", "\r", "\u0085", "\u00A0", "\u1680", "\u2000", "\u2001",
      "\u2002", "\u2003", "\u2004", "\u2005", "\u2006", "\u2007", "\u2008", "\u2009",
      "\u200A", "\u2028", "\u2029", "\u202F", "\u205F", "\u3000"};
  for (;;) {
    const auto size = text.size();
    for (auto space : spaces) {
      if (text.starts_with(space)) text.remove_prefix(space.size());
      if (text.ends_with(space)) text.remove_suffix(space.size());
    }
    if (text.size() == size) return std::string(text);
  }
}
bool has_method(const Json& source, std::string_view method) {
  const auto& claims = array(source, "claims");
  return std::any_of(claims.begin(), claims.end(), [&](const Json& c) { return string(c, "method") == method; });
}
const Json& source_rows(const Json& doc) {
  return doc.contains("origin") ? array(doc.at("origin"), "sources") : empty_array();
}
using SourceAction = EditSource::Action;
// Stage editable fields first. Claims and input links are derived once from the net change.
void stage_source(Json& rows, const EditSource& op, std::set<std::string>& confirmed) {
  auto invalid = [] { fail(Errc::invalid_argument, "am.metadata.invalid_argument", "Invalid source fields"); };
  if (!uuid4(op.source_id) || std::string_view("89ab").find(op.source_id[19]) == std::string_view::npos) invalid();
  auto it = std::find_if(rows.begin(), rows.end(), [&](const Json& row) { return row.at("id") == op.source_id; });
  const bool add = op.action == SourceAction::add;
  if (!add && it == rows.end()) fail(Errc::not_found, "am.metadata.value_not_found", op.source_id);
  if (op.action == SourceAction::remove || op.action == SourceAction::confirm) {
    if (op.kind || op.name || op.url) invalid();
    if (op.action == SourceAction::remove) rows.erase(it);
    else confirmed.insert(op.source_id);
    return;
  }
  Json next = add ? Json{{"id", op.source_id}} : *it;
  if (op.kind) next["kind"] = *op.kind;
  if (op.name) {
    auto name = trim_name(*op.name);
    if (name.empty()) next.erase("name");
    else next["name"] = std::move(name);
  }
  if (op.url) {
    if (op.url->empty()) next.erase("url");
    else next["url"] = *op.url;
  }
  const auto kind = string(next, "kind"), url = string(next, "url");
  const auto key = take(unicode::tag_search_key(string(next, "name")));
  if (kind.empty() || !unicode::is_valid_utf8(kind) || (key.empty() && url.empty()) ||
      (!url.empty() && (url.find(':') == url.size() - 1 || !manifest::semantic_detail::uri(url)))) invalid();
  if (!add && *it == next) return;
  for (const auto& row : rows) {
    if (!add && row.at("id") == op.source_id) continue;
    if (string(row, "kind") == kind && string(row, "url") == url &&
        take(unicode::tag_search_key(string(row, "name"))) == key) {
      if (add) return;
      fail(Errc::conflict, "am.metadata.source_duplicate", string(row, "id"));
    }
  }
  if (add) {
    if (it != rows.end()) invalid();
    rows.push_back(std::move(next));
  } else *it = std::move(next);
}

void detach_sources(Json& doc, const std::set<std::string>& removed) {
  auto inspect = [&](const Json& owner, std::string_view scope, const Json& metadata) {
    for (const auto& claim : array(metadata, "claims")) {
      for (const auto& evidence : array(claim, "evidence")) {
        if (!removed.contains(string(evidence, "source_id"))) continue;
        const auto& target = claim.at("target");
        auto field = target.value("field", target.value("field_id", "self"));
        throw error(Errc::needs_decision, "am.metadata.source_referenced",
                    std::string(scope) + ":" + string(owner, "id") + "/" + field).allow(ErrorAction::decide);
      }
    }
  };
  auto metadata = [&](const Json& owner, std::string_view scope) {
    if (owner.contains("metadata")) inspect(owner, scope, owner.at("metadata"));
  };
  metadata(doc.at("asset"), "asset");
  for (const auto& file : array(doc, "files")) metadata(file, "file");
  for (const auto& group : array(doc, "groups")) metadata(group, "group");
  for (const auto& source : source_rows(doc)) inspect(source, "source", source);
  if (doc.contains("inputs")) for (auto& input : doc.at("inputs")) {
    if (!input.contains("source_refs")) continue;
    auto& refs = input.at("source_refs");
    refs.erase(std::remove_if(refs.begin(), refs.end(), [&](const Json& id) {
      return removed.contains(id.get_ref<const std::string&>());
    }), refs.end());
  }
}

bool reduce_sources(Json& doc, const std::vector<EditSource>& edits, Json& changes, const std::string& now) {
  const auto& before = source_rows(doc);
  Json rows = before;
  std::set<std::string> confirmed, removed;
  std::map<std::string, const Json*> originals;
  for (const auto& source : before) originals.emplace(string(source, "id"), &source);
  for (const auto& op : edits) {
    if (removed.contains(op.source_id))
      fail(Errc::invalid_argument, "am.metadata.invalid_argument", "Source already removed");
    stage_source(rows, op, confirmed);
    if (op.action == SourceAction::remove && originals.contains(op.source_id)) removed.insert(op.source_id);
  }
  auto record = [&](const std::string& id, const std::string& field) {
    changes.push_back({{"kind", "metadata_set"}, {"target", "source:" + id}, {"field", field}});
  };
  for (const auto& original : before) {
    const auto id = string(original, "id");
    if (removed.contains(id)) record(id, "self");
  }
  for (auto& row : rows) {
    const auto id = string(row, "id");
    auto original = originals.find(id);
    const bool added = original == originals.end();
    const Json* old = added ? nullptr : original->second;
    if (!added && row == *old && !confirmed.contains(id)) continue;
    if (added) record(id, "self");
    std::set<std::string> fields;
    for (auto f : {"kind", "name", "url"}) {
      if (added ? !row.contains(f) : (old->contains(f) == row.contains(f) && string(*old, f) == string(row, f)))
        continue;
      fields.insert(f);
      record(id, f);
    }
    const bool confirm = fields.empty() && confirmed.contains(id) && !has_method(row, "user_input");
    if (fields.empty() && !confirm) continue;
    if (confirm) record(id, "claims");
    auto& claims = row["claims"];
    if (claims.is_null()) claims = Json::array();
    if (!confirm) {
      claims.erase(std::remove_if(claims.begin(), claims.end(), [&](const Json& claim) {
        const auto& t = claim.at("target");
        return claim.at("relation") == "supports_selected" &&
               (t.at("kind") == "self" || fields.contains(string(t, "field")));
      }), claims.end());
    }
    auto support = [&](Json target) {
      Json claim{{"target", std::move(target)}, {"relation", "supports_selected"}, {"method", "user_input"}};
      if (!now.empty()) {
        claim["id"] = Uuid::v4().to_string();
        claim["created_at"] = now;
        claim["review"] = {{"at", now}};
      }
      claims.push_back(std::move(claim));
    };
    support({{"kind", "self"}});
    if (!added) for (const auto& f : fields)
      if (row.contains(f)) support({{"kind", "standard"}, {"field", f}});
  }
  if (rows == before) return false;
  doc["origin"]["sources"] = std::move(rows);
  if (!removed.empty() && !now.empty()) detach_sources(doc, removed);
  return true;
}

void apply(Json& j, Plan& plan, const std::vector<ChangeOperation>& operations, U64 new_revision,
           const std::set<std::string>& opaque, const std::string& now) {
  std::vector<EditSource> sources;
  precheck_add_paths(j,operations,opaque);
  // Metadata and file edits are mutually exclusive, so indices stay valid.
  std::map<std::string,Json::size_type> owners;
  std::set<std::string> removing;
  for (const auto& op : operations)
    if (const auto* r = std::get_if<RemoveFile>(&op)) removing.insert(r->file_id);
  static const std::set<std::string> fields{"title","description","authors","publisher","license","tags","categories","links","dates"};
  for (const auto& operation : operations) std::visit([&](const auto& op) {
    using T = std::decay_t<decltype(op)>;
    if constexpr (std::is_same_v<T,AddFiles>) add_files(j,plan,op,opaque);
    if constexpr (std::is_same_v<T,EditSource>) sources.push_back(op);
    if constexpr (std::is_same_v<T,AddClaim>) {
      auto& claims = j["asset"]["metadata"]["claims"];
      claims.push_back(op.claim);
      plan.changes.push_back({{"kind","claim_add"},{"target",op.claim.at("id")}});
    }
    if constexpr (std::is_same_v<T,RemoveClaim>) {
      auto& claims = j["asset"]["metadata"]["claims"];
      const auto found = find_record(claims,"id",op.id);
      if (found == claims.end() || string(*found,"relation") != "supports_selected")
        fail(Errc::invalid_argument,"am.repo.invalid_operation","Expected a supporting claim");
      claims.erase(found);
      plan.changes.push_back({{"kind","claim_remove"},{"target",op.id}});
    }
    if constexpr (std::is_same_v<T,SetMetadata>) {
      if (op.scope == "previews") return set_cover(j,plan,op);
      if (!fields.contains(op.field)) fail(Errc::invalid_argument,"am.repo.invalid_operation","Field is not standard metadata");
      Json* owner = nullptr;
      if (op.scope == "asset") owner = &j["asset"];
      else if (op.scope.starts_with("file:")) owner = &file(j,op.scope.substr(5));
      else fail(Errc::invalid_argument,"am.repo.invalid_operation","Invalid metadata scope");
      const bool exists = owner->contains("metadata") && owner->at("metadata").contains(op.field);
      auto replacement = op.value;
      if (exists && !replacement && (op.field == "tags" || op.field == "categories" || op.field == "links")) {
        for (const auto& c : array(owner->at("metadata"),"claims")) {
          const auto& t = c.at("target");
          if (string(c,"relation") == "supports_selected" && string(t,"kind") == "standard" &&
              string(t,"field") == op.field) replacement = Json::array();
        }
      }
      if (exists && replacement) {
        const auto& current = owner->at("metadata").at(op.field);
        if (op.protect_references ? same_metadata(current,*replacement) : current == *replacement) return;
      }
      if (!exists && !replacement) return;
      if (exists && op.protect_references)
        check_value_references(j,*owner,op.scope == "asset" ? "asset" : "file",op.field,false,replacement);
      if (replacement) (*owner)["metadata"][op.field] = *replacement;
      else owner->at("metadata").erase(op.field);
      plan.changes.push_back({{"kind","metadata_set"},{"target",op.scope},{"field",op.field}});
    }
    if constexpr (std::is_same_v<T,SetFieldDefinition>) set_definition(j,plan,op);
    if constexpr (std::is_same_v<T,SetCustomValue>) {
      if (!op.file_id) return set_custom_value(j,plan,op,j.at("asset"));
      auto& files = j.at("files");
      if (owners.empty())
        for (Json::size_type i = 0; i < files.size(); ++i) owners.emplace(string(files[i],"id"),i);
      const auto found = owners.find(*op.file_id);
      if (found == owners.end()) fail(Errc::conflict,"am.files.version_changed",*op.file_id);
      set_custom_value(j,plan,op,files.at(found->second));
    }
    if constexpr (std::is_same_v<T,RemoveFile>) {
      const auto old = file(j,op.file_id);
      dependency_check(j,old,removing,true);
      plan.rows.push_back({{"name",base_name(old)},{"file_id",op.file_id},{"sha256",old.at("sha256")},{"status","removed"}});
      if (!j.contains("historical_files")) j["historical_files"] = Json::array();
      j["historical_files"].push_back({{"id",op.file_id},{"removed_at_revision",new_revision},{"last_known_sha256",old["sha256"]},{"last_known_size_bytes",old["size_bytes"]},{"last_known_storage_path",old["storage_path"]}});
      auto& files = j["files"]; files.erase(std::remove_if(files.begin(),files.end(),[&](const auto& f) { return string(f,"id") == op.file_id; }),files.end());
      plan.sources.erase(string(old,"storage_path")); plan.removed_ids.insert(op.file_id); plan.changes.push_back({{"kind","file_remove"},{"target",op.file_id}});
      detach_file(j,plan,op.file_id);
    }
    if constexpr (std::is_same_v<T,ReplaceFileContent>) {
      auto& f = file(j,op.file_id); if (string(f,"origin_kind") == "generated") fail(Errc::invalid_argument,"am.repo.invalid_operation","Generated content must be recreated by its handler");
      const auto path = string(f,"storage_path");
      auto source = preflight(op.source,path,plan.stop,op.file_id,nullptr,true,true,op.identity,plan.job.progress);
      if (op.source_sha256 && source.sha != *op.source_sha256)
        changed_source(op.file_id,nullptr,"Source differs from checkpoint");
      const bool same = source.sha == string(f,"sha256") && source.size == decimal(f,"size_bytes");
      plan.rows.push_back({{"name",base_name(f)},{"file_id",op.file_id},{"sha256",source.sha},
                           {"status",same ? "unchanged" : "replaced"}});
      if (same) return;
      dependency_check(j,f,removing,false);
      update_type(f,source);
      plan.changes.push_back({{"kind","file_replace"},{"target",op.file_id},{"old_sha256",f["sha256"]},{"new_sha256",source.sha}});
      f["sha256"] = source.sha; f["size_bytes"] = std::to_string(source.size); plan.sources.insert_or_assign(path,std::move(source));
    }
  },operation);
  if (!sources.empty()) reduce_sources(j, sources, plan.changes, now);
}
[[noreturn]] void revision_conflict(U64 current) {
  throw Error::make(Errc::conflict,"Asset revision conflict","current_revision=" + std::to_string(current)).in("storage.repository").id("am.repo.revision_conflict").allow(ErrorAction::decide);
}
// Read only the small, typed history coordinates from the strict token tree.
// Parsing the complete JSON through a numeric DOM would lose O-13 lexemes.
void rebase(const AssetSnapshot& snap, const ChangeRequest& request, const manifest::CodecLimits& limits) {
  if (request.expected_rev == snap.revision()) {
    if (request.expected_manifest_sha256 && *request.expected_manifest_sha256 != snap.base().manifest_sha256)
      revision_conflict(snap.revision());
    return;
  }
  if (request.exact_base || request.expected_rev == 0 || request.expected_rev > snap.revision()) revision_conflict(snap.revision());
  for (const auto& op : request.ops) if ((std::holds_alternative<RemoveFile>(op) && !std::get<RemoveFile>(op).expected_sha256) ||
      (std::holds_alternative<ReplaceFileContent>(op) && !std::get<ReplaceFileContent>(op).expected_sha256) ||
      std::holds_alternative<AddClaim>(op) || std::holds_alternative<RemoveClaim>(op)) revision_conflict(snap.revision());
  const auto& j = snap.manifest().known();
  for (const auto& r : array(j["history"],"compacted_ranges")) if (number(r["to_revision"]).value_or(0) > request.expected_rev) revision_conflict(snap.revision());
  auto tree = take(am::json::parse_strict(snap.manifest_text(),{limits.max_depth,limits.max_bytes}));
  auto child = [&](std::size_t node, std::string_view name) { if (node != am::json::no_node) for (auto c : tree.nodes[node].children) if (tree.nodes[c].edge == name) return c; return am::json::no_node; };
  auto text = [&](std::size_t node, std::string_view name) { const auto c = child(node,name); return c != am::json::no_node && tree.nodes[c].kind == am::json::Kind::string ? tree.nodes[c].decoded : std::string{}; };
  auto entries = child(child(0,"history"),"entries"); if (entries == am::json::no_node) revision_conflict(snap.revision());
  const std::set<std::string> vocabulary{"asset_created","files_changed","metadata_changed","groups_changed","previews_changed","provenance_changed","field_definitions_changed","extension_data_changed","format_migrated","history_compacted","session_committed"};
  static constexpr std::string_view change_kinds[]{"file_add","file_remove","file_replace","file_move","metadata_set",
    "group_add","group_remove","group_change","preview_add","preview_remove","claim_add","claim_remove",
    "claim_change","field_definition_change","extension_change"};
  auto previous = request.expected_rev;
  for (auto e : tree.nodes[entries].children) {
    const auto rev = child(e,"revision"); if (rev == am::json::no_node) revision_conflict(snap.revision());
    U64 value = 0; auto raw = snap.manifest_text().substr(tree.nodes[rev].begin,tree.nodes[rev].end-tree.nodes[rev].begin); auto parsed = std::from_chars(raw.data(),raw.data()+raw.size(),value);
    if (parsed.ec != std::errc{} || parsed.ptr != raw.data()+raw.size()) revision_conflict(snap.revision());
    if (value <= request.expected_rev) continue;
    if (value != previous+1) revision_conflict(snap.revision());
    previous = value;
    auto changes = child(e,"changes"); if (!vocabulary.contains(text(e,"operation")) || changes == am::json::no_node || tree.nodes[changes].kind != am::json::Kind::array) revision_conflict(snap.revision());
    for (auto c : tree.nodes[changes].children) {
      const auto kind = text(c,"kind"), target = text(c,"target"), field_name = text(c,"field");
      if (tree.nodes[c].kind != am::json::Kind::object || target.empty() ||
          std::find(std::begin(change_kinds),std::end(change_kinds),kind) == std::end(change_kinds) ||
          (kind == "metadata_set" && field_name.empty())) revision_conflict(snap.revision());
      for (const auto& op : request.ops) {
        if (const auto* source = std::get_if<EditSource>(&op)) {
          if (kind == "metadata_set" && target == "source:" + source->source_id) revision_conflict(snap.revision());
        } else if (const auto* metadata = std::get_if<SetMetadata>(&op)) {
          if (metadata->scope == "previews") revision_conflict(snap.revision());
          if ((kind == "metadata_set" && target == metadata->scope && field_name == metadata->field) ||
              (kind == "file_remove" && metadata->scope == "file:" + target)) revision_conflict(snap.revision());
        } else if (const auto* value_op = std::get_if<SetCustomValue>(&op)) {
          const auto& id = value_op->file_id;
          if ((id && target == *id && (kind == "file_remove" || kind == "file_replace" || kind == "file_add")) ||
              (kind == "metadata_set" && target == (id ? "file:" + *id : "asset") && field_name == value_op->field_id) ||
              (kind == "field_definition_change" && target == value_op->field_id)) revision_conflict(snap.revision());
        } else if (const auto* definition = std::get_if<SetFieldDefinition>(&op)) {
          const auto field_id = string(definition->definition,"id");
          if ((kind == "field_definition_change" && target == field_id) ||
              (kind == "metadata_set" && field_name == field_id)) revision_conflict(snap.revision());
        }
      }
    }
  }
  if (previous != snap.revision()) revision_conflict(snap.revision());
}
void append_history(manifest::ManifestDocument& doc, const std::string& op_id, const std::string& kind, const std::string& now,
                    const std::string& app, Json changes, const Json& details) {
  for (auto& change : changes) {
    const auto change_kind = string(change,"kind");
    for (auto i = change.begin(); i != change.end(); ++i) {
      const bool named_string = i.value().is_string() && manifest::is_named_change_field(change_kind,i.key());
      if (i.key() != "kind" && i.key() != "target" && !named_string)
        i.value() = take(doc.make_opaque(i.value().dump()));
    }
  }
  auto& j = doc.known(); j["history"]["entries"].push_back({{"revision",j["asset"]["revision"]},{"operation_id",op_id},{"timestamp",now},{"operation",kind},{"tool",{{"application_version",app}}},{"changes",std::move(changes)},{"details",take(doc.make_opaque(details.dump()))}});
}
manifest::IntendedChanges intended_changes(const std::vector<manifest::OpaqueKey>& before, const manifest::ManifestDocument& after,
                                         const std::string& op, const std::set<std::string>& removed, std::vector<manifest::OpaqueKey>& removed_owners) {
  const auto next = after.opaque_keys(); std::set<manifest::OpaqueKey> old(before.begin(),before.end()), current(next.begin(),next.end()); manifest::IntendedChanges intended;
  const auto history_scope = "/history/" + op + "/";
  for (const auto& key : current) if (!old.contains(key)) {
    if (!key.value.starts_with(history_scope)) fail(Errc::internal,"am.repo.unexpected_opaque_change","New owner outside new history entry: " + key.value);
    intended.owners.insert(key);
  }
  for (const auto& key : old) if (!current.contains(key)) {
    bool allowed = false; for (const auto& id : removed) if (key.value.starts_with("/files/" + id + "/")) allowed = true;
    if (!allowed) fail(Errc::internal,"am.repo.unexpected_opaque_change","Lost owner outside removed files: " + key.value);
    intended.owners.insert(key); removed_owners.push_back(key);
  }
  return intended;
}
U64 estimate(const Json& j, const std::string& manifest, const Plan& plan, const asset_zip::ZipArchive* old, const std::set<std::string>& opaque) {
  U64 total = 98 + manifest.size() + 128 + 26;
  std::map<std::string,U64> compressed_sizes; if (old) for (const auto& e : old->entries()) compressed_sizes.emplace(e.raw_name,e.compressed_size);
  std::vector<std::string> names; for (const auto& f : registered(j)) names.push_back(f.path); for (const auto& p : opaque) names.push_back(p);
  for (const auto& name : names) {
    U64 size = 0; auto found = plan.sources.find(name);
    if (found != plan.sources.end()) size = found->second.size;
    else if (old) { auto e = compressed_sizes.find(name); if (e == compressed_sizes.end()) fail(Errc::corrupt_data,"am.manifest.missing_stream",name); size = e->second; }
    if (size > UINT64_MAX - total || 128 + 2*name.size() > UINT64_MAX-total-size) fail(Errc::insufficient_space,"am.repo.file_too_large","Estimated size overflow");
    total += size + 128 + 2*name.size();
  }
  return total;
}
void write_text(asset_zip::ZipWriter& writer, const std::string& text) {
  asset_zip::EntryOptions options; options.uncompressed_size = text.size(); auto entry = take(writer.begin_entry("manifest.json",options)); take(entry.write(std::as_bytes(std::span(text)))); take(entry.finish());
}
void write_source(asset_zip::ZipWriter& writer, const std::string& name, const NewSource& fresh,
                  const commit::ImportProgress& progress) {
  const auto relative = std::string_view(name).substr(name.find('/', sizeof("content/") - 1) + 1);
  if (progress) progress("compressing", relative, 0, false);
  check_stop(fresh.stop);
  if(fresh.archive) {
    auto& zip=archive_pass(*fresh.archive,true,fresh.stop,fresh.file_id,fresh.failure);
    auto stream=read_archive(zip.open_entry(fresh.archive_index),fresh.file_id,fresh.failure);
    asset_zip::EntryOptions options; options.uncompressed_size=fresh.size; options.method=fresh.method;
    auto entry=take(writer.begin_entry(name,options)); std::array<std::byte,65536> bytes{};
    for(;;) {
      check_stop(fresh.stop);
      const auto n=read_archive(stream.read(bytes),fresh.file_id,fresh.failure); if(!n) break;
      take(entry.write(std::span(bytes).first(n)));
      if (progress) progress("compressing", relative, n, false);
    }
    const auto actual=take(entry.finish());
    if(actual.uncompressed_size!=fresh.size || !actual.sha256 || hex(*actual.sha256)!=fresh.sha ||
        (fresh.expected_sha256 && hex(*actual.sha256)!=*fresh.expected_sha256))
      changed_source(fresh.file_id,fresh.failure,"Archive record SHA-256 changed between passes");
    return;
  }
  auto source = open_input(fresh.path,fresh.imported,fresh.identity,fresh.file_id,fresh.failure);
  if (source->size() != fresh.size) changed_source(fresh.file_id,fresh.failure,"Source size changed between passes");
  asset_zip::EntryOptions options; options.uncompressed_size = fresh.size; options.method = fresh.method;
  auto entry = take(writer.begin_entry(name,options)); std::array<std::byte,65536> bytes{};
  for (U64 offset = 0; offset < source->size();) {
    check_stop(fresh.stop);
    auto n = read_source(source->read_at(offset,bytes),fresh.file_id,fresh.failure); if (!n) changed_source(fresh.file_id,fresh.failure,"Source EOF changed between passes"); take(entry.write(std::span(bytes).first(n))); offset += n;
    if (progress) progress("compressing", relative, n, false);
  }
  auto actual = take(entry.finish());
  validate_source(fresh.path,fresh.identity);
  if (actual.uncompressed_size != fresh.size || !actual.sha256 || hex(*actual.sha256) != fresh.sha || (fresh.expected_sha256 && hex(*actual.sha256) != *fresh.expected_sha256)) changed_source(fresh.file_id,fresh.failure,"Source SHA-256 changed between passes");
}
// Edit only schema-defined string tokens. Opaque numeric lexemes never enter a
// floating-point DOM, including core-typed values stored behind codec handles.
struct CopyRemap {
  std::string text;
  json::Tree tree;
  std::map<std::string,std::string> ids, field_types;
  std::vector<std::size_t> references, identities, storage_paths;
  explicit CopyRemap(std::string source, const manifest::CodecLimits& limits)
      : text(std::move(source)), tree(take(json::parse_strict(text,{limits.max_depth,limits.max_bytes}))) {}
  std::size_t member(std::size_t node, std::string_view key) const {
    if (node == json::no_node || tree.nodes[node].kind != json::Kind::object) return json::no_node;
    for (auto i : tree.nodes[node].children) if (tree.nodes[i].edge == key) return i;
    return json::no_node;
  }
  std::string value(std::size_t node) const { return node == json::no_node ? std::string{} : tree.nodes[node].decoded; }
  template<class F> void each(std::size_t node, F f) {
    if (node != json::no_node && tree.nodes[node].kind == json::Kind::array)
      for (auto i : tree.nodes[node].children) f(i);
  }
  void ref(std::size_t node) { if (node != json::no_node) references.push_back(node); }
  void ref(std::size_t node, std::string_view key) { ref(member(node,key)); }
  void identity(std::size_t node) {
    const auto id = member(node,"id");
    if (id != json::no_node) { identities.push_back(id); ids.emplace(value(id),std::string{}); }
  }
  void dependencies(std::size_t node) {
    each(member(node,"refs"),[&](auto r) { ref(r,"file_id"); ref(r,"group_id"); ref(r,"owner_id"); });
  }
  void authors(std::size_t node) { each(node,[&](auto a) { identity(a); }); }
  void claims(std::size_t node) {
    each(node,[&](auto c) {
      identity(c);
      const auto target = member(c,"target"); ref(target,"item_id");
      each(member(c,"evidence"),[&](auto e) {
        for (auto key : {"file_id","source_id","input_object_id","source_entry_id"}) ref(e,key);
      });
      const auto v = member(c,"value");
      const auto kind = value(member(target,"kind")), field = value(member(target,"field"));
      if (kind == "standard" && field == "authors") authors(v);
      if (kind == "standard" && field == "license") ref(v,"file_ref");
      if (kind == "custom" && field_types[value(member(target,"field_id"))] == "file_ref") ref(v);
    });
  }
  void metadata(std::size_t owner) {
    const auto m = member(owner,"metadata");
    authors(member(m,"authors")); ref(member(m,"license"),"file_ref");
    each(member(m,"custom_values"),[&](auto v) {
      const auto type = field_types[value(member(v,"field_id"))];
      if (type.starts_with("plugin:")) fail(Errc::unsupported,"am.repo.copy_plugin_values_unsupported","Plugin field value cannot be remapped");
      if (type == "file_ref") ref(v,"value");
      dependencies(member(v,"dependencies"));
    });
    // A plugin claim is also a value of that field.
    each(member(m,"claims"),[&](auto c) {
      const auto target = member(c,"target");
      if (value(member(target,"kind")) == "custom" && member(c,"value") != json::no_node &&
          field_types[value(member(target,"field_id"))].starts_with("plugin:"))
        fail(Errc::unsupported,"am.repo.copy_plugin_values_unsupported","Plugin claim value cannot be remapped");
    });
    claims(member(m,"claims"));
  }
  void collect() {
    each(member(0,"field_definitions"),[&](auto d) {
      const auto type = value(member(d,"type")); field_types[value(member(d,"id"))] = type;
      if (type == "file_ref") ref(d,"default");
      if (type.starts_with("plugin:") && member(d,"default") != json::no_node)
        fail(Errc::unsupported,"am.repo.copy_plugin_values_unsupported","Plugin default value cannot be remapped");
    });
    const auto asset = member(0,"asset"); identity(asset); metadata(asset);
    each(member(0,"files"),[&](auto f) {
      identity(f); metadata(f); storage_paths.push_back(member(f,"storage_path"));
      each(member(f,"derived_from"),[&](auto r) { ref(r,"file_id"); });
    });
    each(member(0,"groups"),[&](auto g) {
      identity(g); metadata(g); ref(g,"parent_id"); each(member(g,"file_refs"),[&](auto r) { ref(r); });
    });
    const auto previews = member(0,"previews"); ref(previews,"primary_id");
    each(member(previews,"items"),[&](auto p) {
      identity(p); ref(p,"file_id"); each(member(p,"group_refs"),[&](auto r) { ref(r); });
    });
    each(member(member(0,"origin"),"sources"),[&](auto s) { identity(s); claims(member(s,"claims")); });
    each(member(0,"inputs"),[&](auto input) {
      identity(input); each(member(input,"source_refs"),[&](auto r) { ref(r); });
      each(member(input,"objects"),[&](auto o) { identity(o); ref(o,"parent_object_id"); ref(o,"parent_entry_id"); });
      each(member(input,"entries"),[&](auto e) { identity(e); ref(e,"object_id"); ref(e,"file_id"); });
    });
  }
  std::string render(const std::string& source_id, const std::string& new_id) {
    std::set<std::string> used;
    for (const auto& [old,next] : ids) { (void)next; used.insert(old); }
    if (used.contains(new_id)) fail(Errc::invalid_argument,"am.repo.invalid_operation","New AssetID must differ from source instance IDs");
    used.insert(new_id);
    for (auto& [old,next] : ids) {
      if (old == source_id) next = new_id;
      else { do { next = Uuid::v4().to_string(); } while (!used.insert(next).second); }
    }
    std::map<std::size_t,std::string> edits;
    auto replace = [&](std::size_t node) {
      const auto found = ids.find(value(node));
      if (found == ids.end()) fail(Errc::unsupported,"am.repo.copy_remap_incomplete","Reference has no current instance");
      edits[node] = Json(found->second).dump();
    };
    for (auto node : identities) replace(node);
    for (auto node : references) replace(node);
    // Only InputID prefixes are rewritten; generated/ paths are retained.
    each(member(0,"inputs"),[&](auto input) {
      const auto old = value(member(input,"id"));
      const auto prefix = "content/" + old + "/";
      for (auto node : storage_paths) {
        const auto path = value(node);
        if (path.starts_with(prefix)) edits[node] = Json("content/"+ids.at(old)+"/"+path.substr(prefix.size())).dump();
      }
    });
    std::string out; std::size_t position = 0;
    // Token indices are in source order; edited nodes are scalar and disjoint.
    for (const auto& [node,replacement] : edits) {
      const auto& n = tree.nodes[node]; out.append(text,position,n.begin-position); out += replacement; position = n.end;
    }
    out.append(text,position,std::string::npos); return out;
  }
};
std::string copy_pointer(const json::Tree& tree, std::size_t node) {
  std::vector<std::string> parts;
  while (tree.nodes[node].parent != json::no_node) {
    const auto& n = tree.nodes[node]; const auto& parent = tree.nodes[n.parent];
    std::string part = parent.kind == json::Kind::array ? std::to_string(n.index) : n.edge;
    std::string escaped; for (char c : part) { if (c == '~') escaped += "~0"; else if (c == '/') escaped += "~1"; else escaped += c; }
    parts.push_back(std::move(escaped)); node = n.parent;
  }
  std::string out; for (auto i = parts.rbegin(); i != parts.rend(); ++i) out += "/"+*i; return out;
}
void check_copy_remap(const std::string& output, const std::map<std::string,std::string>& ids,
                      const std::string& source_id, const manifest::CodecLimits& limits) {
  const auto tree = take(json::parse_strict(output,{limits.max_depth,limits.max_bytes}));
  for (std::size_t i = 0; i < tree.nodes.size(); ++i) {
    const auto& n = tree.nodes[i];
    for (const auto& [old,next] : ids) {
      (void)next;
      const bool in_key = n.edge.find(old) != std::string::npos;
      const bool in_value = n.kind == json::Kind::string && n.decoded.find(old) != std::string::npos;
      if (!in_key && !in_value) continue;
      const auto pointer = copy_pointer(tree,i);
      if (!in_key && old == source_id && n.decoded == old && pointer == "/history/entries/0/details/source_asset/asset_id") continue;
      throw error(Errc::unsupported,"am.repo.copy_remap_incomplete",pointer);
    }
  }
}
struct IndependentCopy {
  const AssetSnapshot& source;
  std::map<std::string,std::string> ids;
  std::map<std::string,std::size_t> entries;
};
bool is_independent_copy(const AssetSnapshot& snapshot, const manifest::CodecLimits& limits) {
  CopyRemap text(snapshot.manifest_text(),limits);
  const auto entries = text.member(text.member(0,"history"),"entries");
  bool found = false;
  text.each(entries,[&](auto entry) {
    const auto details = text.member(entry,"details");
    found = found || (text.value(text.member(entry,"operation")) == "asset_created" &&
                     text.value(text.member(details,"creation_kind")) == "independent_copy");
  });
  return found;
}
template<class Repo> ChangeResult commit_update(Repo& repo, const AssetRef& ref, manifest::ManifestDocument doc, Plan plan,
                                               const AssetSnapshot* old, const std::string& op, const std::string& kind,
                                               const Json& details, VerificationReport* failure_report,
                                               const IndependentCopy* copy = nullptr, bool guard_identity = false, bool preview = false) {
  ChangeResult result; result.ref = ref; result.op_id = op; result.revision = repository::revision(doc.known());
  const auto allowed = old ? opaque_paths(old->manifest().known(),old->archive()) : std::set<std::string>{};
  const auto old_keys = old ? old->manifest().opaque_keys() : std::vector<manifest::OpaqueKey>{};
  append_history(doc,op,kind,string(doc.known()["asset"],"modified_at"),repo.options.application_version,plan.changes,details);
  if (repo.options.test_hooks.mutate_manifest) repo.options.test_hooks.mutate_manifest(doc);
  // Render first so invalid handles produce the codec's structured error.
  const auto output = take(manifest::write_manifest(doc));
  auto intended = copy ? manifest::IntendedChanges{} : intended_changes(old_keys,doc,op,plan.removed_ids,result.removed_opaque_owners);
  if (copy) check_copy_remap(output,copy->ids,copy->source.ref().asset_id,repo.options.codec_limits);
  if (old) take(manifest::verify_preserved(old->manifest_text(),output,intended,repo.options.codec_limits));
  else {
    // Creation has no old document; its only opaque owners are the new history.
    (void)intended;
  }
  try { repo.validate(doc); }
  catch (const Error& e) { if (failure_report) { failure_report->v1 = CheckStatus::passed; failure_report->v2 = CheckStatus::failed; failure_report->error = e; } throw; }
  collision_check(doc.known(),allowed);
  const auto estimated = copy ? estimate(copy->source.manifest().known(),output,plan,&copy->source.archive(),allowed)
                              : estimate(doc.known(),output,plan,old ? &old->archive() : nullptr,allowed);
  if (estimated > repo.capabilities.max_file_size) fail(Errc::insufficient_space,"am.repo.file_too_large","Estimate exceeds storage maximum file size");
  if (preview) {
    // A metadata edit retains the same payload entries. Validate the candidate
    // against their directory without producing or checksumming another ZIP.
    asset_zip::ReadBudget budget(repo.options.read_budget);
    result.verification = repo.check(ref,old->archive(),doc,VerifyLevel::quick,{},budget,allowed,op);
    if (result.verification.error) throw *result.verification.error;
    if (!result.verification.v3_complete)
      fail(Errc::corrupt_data,"am.manifest.incomplete","Semantic validation did not complete");
    return result;
  }
  // Release preflight handles so the packing pass reopens and checks a fresh snapshot.
  for(auto& [path,state]:plan.archives) { (void)path; state->preflight.reset(); }
  if (repo.options.test_hooks.after_preflight) repo.options.test_hooks.after_preflight();
  asset_zip::ReadBudget budget(repo.options.read_budget); commit::CommitRequest request(budget);
  request.library_root = repo.root; request.asset_id = ref.asset_id; request.target_path = repo.path(ref); request.op_id = op;
  std::optional<asset_zip::detail::MetadataEdit> edit;
  if (plan.metadata_edit && old && !copy)
    edit.emplace(old->archive(),plan.stop,plan.cpu_slots,repo.options.edit_worker_bytes,repo.options.test_hooks.edit_checkpoint);
  request.stop = plan.stop;
  request.cpu_slots = edit ? 1u : plan.cpu_slots;
  request.progress = plan.progress;
  request.precondition = plan.precondition;
  if (!plan.job.job_id.empty()) {
    request.job_id = plan.job.job_id;
    request.verification_checkpoint = [&,last=U64{},index=std::size_t{}](const asset_zip::EntryInfo& entry,U64 n) mutable -> Result<void> {
      if (entry.index != index || n < last) last = 0;
      if (plan.progress) plan.progress("verifying",{},n-last,false);
      last = n;
      index = entry.index;
      if (plan.stop.stop_requested()) return asset_zip::detail::MetadataEdit::cancelled();
      return {};
    };
  }
  if (guard_identity) request.precondition = [&repo,ref]() -> Result<void> {
    return guard<void>([&]() -> Result<void> { repo.require_absent(ref); return {}; });
  };
  request.kind = old ? "update" : "create"; if (old) { request.base = old->base(); request.expected_rev = static_cast<std::int64_t>(old->revision()); }
  request.estimated_size = estimated; request.capabilities = repo.capabilities; request.zip_limits = repo.options.zip_limits; request.lock_timeout = repo.options.lock_timeout; request.journal = repo.journal; request.hooks = plan.job.test_hooks.value_or(repo.options.test_hooks.commit);
  std::map<std::string,std::size_t> original_indices; if (old) for (const auto& e : old->archive().entries()) original_indices.emplace(e.raw_name,e.index);
  request.producer = [&](asset_zip::ZipWriter& writer) -> Result<void> {
    return guard<void>([&]() -> Result<void> {
      write_text(writer,output);
      auto emit = [&](const std::string& name) {
        if (copy) {
          asset_zip::RawCopyOptions options; options.drop_unlisted = true; options.target_name = name;
          take(writer.copy_raw(copy->source.archive(),copy->entries.at(name),budget,options)); return;
        }
        auto fresh = plan.sources.find(name);
        if (fresh != plan.sources.end()) {
          write_source(writer, name, fresh->second, plan.progress);
          if (plan.progress) plan.progress("compressing", {}, 0, true);
          return;
        }
        if (!old) fail(Errc::corrupt_data,"am.manifest.missing_stream",name);
        auto index = original_indices.find(name); if (index == original_indices.end()) fail(Errc::corrupt_data,"am.manifest.missing_stream",name);
        asset_zip::RawCopyOptions raw_options;
        raw_options.drop_unlisted = true;
        if (!plan.job.job_id.empty()) raw_options.checkpoint =
            [&,last=U64{}](const asset_zip::EntryInfo&,U64 n) mutable -> Result<void> {
          if (plan.progress) plan.progress("compressing",{},n-last,false);
          last = n;
          if (plan.stop.stop_requested()) return asset_zip::detail::MetadataEdit::cancelled();
          return {};
        };
        if (edit) take(edit->copy(writer,index->second,budget,raw_options,allowed.contains(name)));
        else take(writer.copy_raw(old->archive(),index->second,budget,raw_options));
      };
      for (const auto& f : registered(doc.known())) emit(f.path);
      if (old) for (const auto& e : old->archive().entries()) if (allowed.contains(e.raw_name)) emit(e.raw_name);
      return {};
    },edit.has_value() || !plan.job.job_id.empty());
  };
  if (copy) request.on_committed = [&](const db::PendingOperation&) -> Result<void> {
    if (repo.options.on_indexed) { try { repo.options.on_indexed({ref,result.revision,op,"create"}); } catch (...) {} }
    return {};
  };
  request.verifier = [&](const asset_zip::ZipArchive& zip) -> Result<void> {
    return guard<void>([&]() -> Result<void> {
      auto actual = read_manifest(zip,repo.options.codec_limits,budget);
      result.verification = repo.check(ref,zip,actual.document,VerifyLevel::full,{},budget,allowed,op,edit ? &*edit : nullptr,request.verification_checkpoint);
      if (!result.verification.error && !result.verification.v3_complete)
        result.verification.error = error(Errc::corrupt_data,"am.manifest.incomplete","Semantic validation did not complete");
      if (failure_report) *failure_report = result.verification;
      if (result.verification.error) return *result.verification.error;
      if (repo.options.test_hooks.verifier_barrier) repo.options.test_hooks.verifier_barrier(); return {};
    });
  };
  auto committed = edit ? commit::commit_metadata(request,*edit) : commit::commit_zip(request);
  if (!committed) {
    if (result.verification.error) throw *result.verification.error;
    const auto& e = committed.error();
    if (e.message_id == "am.commit.verification_failed") {
      auto cause = error(e.code,"am.manifest.stream_mismatch",e.ctx.detail).caused_by(e);
      if (failure_report) { failure_report->error = cause; failure_report->v4.push_back({"","temporary ZIP",StreamStatus::failed,cause}); }
      throw cause;
    }
    throw e;
  }
  result.commit = std::move(committed).value();
  if (!copy && repo.options.on_indexed) { try { repo.options.on_indexed({ref,result.revision,op,kind}); } catch (...) { /* Observers cannot undo an indexed commit. */ } }
  return result;
}
} // namespace

Result<Json> preview_files(const Json& manifest, const ChangeRequest& request) {
  return guard<Json>([&] {
    check_targets(manifest,request);
    Json candidate = manifest;
    Plan plan;
    plan.stop = request.stop;
    plan.job = request.file_write;
    apply(candidate,plan,request.ops,request.expected_rev+1,{},"");
    return Json{{"files",plan.rows},{"cover_preserved",plan.cover_preserved}};
  },true);
}
bool unconfirmed_source(const Json& source) {
  return has_method(source, "directory_inference") && !has_method(source, "user_input");
}
Result<bool> project_source(Json& projection, const EditSource& op) {
  return guard<bool>([&] {
    auto changes = Json::array();
    return reduce_sources(projection, {op}, changes, {});
  });
}
void FileInput::recognize(std::string_view original_name, TypeProbe mode) {
  probe = mode;
  const auto id = file_types::from_path(original_name);
  if (!id.empty()) type = Json{{"id", id}, {"by", "extension"}};
}

Result<ChangeResult> AssetRepository::create(const CreateRequest& request, VerificationReport* failure_report) {
  if (failure_report) *failure_report = {};
  return guard<ChangeResult>([&] {
    if(request.source_failure) request.source_failure->reset();
    check_stop(request.stop);
    impl_->require_write(); AssetRef ref{impl_->options.library_id,identifier(request.asset_id)}; Impl::Lease lock(*impl_,ref,request.stop);
    if (request.asset_id) impl_->require_absent(ref);
    if (std::filesystem::exists(paths::native(impl_->path(ref)))) {
      if (request.op_id) {
        auto old = take(snapshot(ref));
        for (const auto& entry : array(old.manifest().known()["history"],"entries"))
          if (string(entry,"operation_id") == *request.op_id) fail(Errc::conflict,"am.repo.duplicate_operation_id","OperationID already exists in history");
      }
      fail(Errc::conflict,"am.repo.asset_exists","Asset already exists");
    }
    if (request.creation_kind != "user" && request.creation_kind != "import") fail(Errc::invalid_argument,"am.repo.invalid_operation","Invalid creation kind");
    const auto now = timestamp(impl_->options.clock()), op = identifier(request.op_id);
    Json j{{"format",{{"id",format_id},{"version",{{"major",1},{"minor",0}}}}},{"asset",{{"id",ref.asset_id},{"revision",1},{"created_at",now},{"modified_at",now}}},{"files",Json::array()},{"history",{{"entries",Json::array()}}}};
    if (request.metadata) j["asset"]["metadata"] = *request.metadata;
    std::vector<ChangeOperation> paths_to_check; for (const auto& add : request.files) paths_to_check.emplace_back(add);
    precheck_add_paths(j,paths_to_check,{});
    Plan plan; plan.progress = request.progress; plan.cpu_slots = request.cpu_slots; plan.stop = request.stop; plan.failure = request.source_failure;
    plan.job = request.file_write;
    if (plan.job.progress) plan.progress = plan.job.progress;
    if (plan.failure) plan.failure->reset();
    if (request.origin) j["origin"] = *request.origin;
    for (const auto& add : request.files) add_files(j,plan,add,{});
    if (plan.job.checkpoint) take(plan.job.checkpoint(plan.rows,false,1,false));
    auto mismatches = std::move(plan.mismatches);
    auto doc = take(manifest::parse_manifest(j.dump(),impl_->options.codec_limits));
    auto result = guard<ChangeResult>([&] { return commit_update(*impl_,ref,std::move(doc),std::move(plan),nullptr,op,"asset_created",Json{{"creation_kind",request.creation_kind}},failure_report,nullptr,request.asset_id.has_value()); },!request.file_write.job_id.empty());
    if (!result && result.error().message_id == "am.commit.base_changed") fail(Errc::conflict,request.asset_id ? "am.repo.asset_id_exists" : "am.repo.asset_exists","Asset appeared during creation");
    if (result) result->type_mismatches = std::move(mismatches);
    return take(std::move(result));
  },!request.file_write.job_id.empty());
}
Result<CopyResult> AssetRepository::copy_independent(const CopyRequest& request) {
  return guard<CopyResult>([&]() -> Result<CopyResult> {
    impl_->require_write();
    return copy_from_snapshot(take(snapshot(request.source)),request);
  });
}
Result<CopyResult> AssetRepository::copy_backup(const RestoreBackupRequest& incoming, std::optional<std::string> new_id) {
  return guard<CopyResult>([&]() -> Result<CopyResult> {
    impl_->require_write();
    const auto path=import_path(incoming.source);
    if(import_inside(import_path(impl_->root),path))fail(Errc::invalid_argument,"am.repo.import_source_inside_library","Backup source is inside destination");
    asset_zip::ReadBudget budget(impl_->options.read_budget);
    auto input=take(asset_zip::file_source(path,true));
    if(input->size()!=incoming.size || import_file_hash(input,incoming.stop)!=incoming.sha256)
      fail(Errc::conflict,"am.repo.restore_backup_invalid","Backup ZIP digest mismatch");
    auto zip=take(asset_zip::ZipArchive::open(input,impl_->options.zip_limits));
    auto manifest=read_manifest(zip,impl_->options.codec_limits,budget);
    const auto support=classify(manifest.document.known());
    if(string(manifest.document.known()["asset"],"id")!=incoming.asset_id || repository::revision(manifest.document.known())!=incoming.revision || hash_text(manifest.text)!=incoming.manifest_sha256)
      fail(Errc::conflict,"am.repo.restore_backup_invalid","Backup identity mismatch");
    if(support==FormatSupport::supported)impl_->validate(manifest.document);
    db::BaseSnapshot base;base.size=input->size();base.revision=static_cast<std::int64_t>(incoming.revision);base.manifest_sha256=incoming.manifest_sha256;
    const AssetRef ref{impl_->options.library_id,incoming.asset_id};
    AssetSnapshot source(std::make_unique<AssetSnapshot::Impl>(ref,std::move(zip),std::move(manifest),std::move(base),support,support==FormatSupport::supported));
    CopyRequest request;request.source=ref;request.new_asset_id=std::move(new_id);
    return copy_from_snapshot(std::move(source),request,incoming.stop);
  });
}
Result<CopyResult> AssetRepository::copy_from_snapshot(AssetSnapshot source, const CopyRequest& request, std::stop_token stop) {
  return guard<CopyResult>([&] {
    check_stop(stop);
    if (!source.writable()) fail(Errc::unsupported,"am.repo.write_unsupported_version","Format is read-only");
    const auto& current = source.manifest().known();
    if (current.contains("extensions") && !current["extensions"].empty())
      fail(Errc::unsupported,"am.repo.copy_extensions_unsupported","Extension clone contracts are unavailable");
    if (!array(current,"historical_files").empty())
      fail(Errc::unsupported,"am.repo.copy_history_unsupported","Historical files cannot be retained in revision one");
    std::set<std::string> files;
    for (const auto& f : array(current,"files")) files.insert(string(f,"id"));
    for (const auto& f : array(current,"files")) for (const auto& r : array(f,"derived_from"))
      if (!files.contains(string(r,"file_id")))
        fail(Errc::unsupported,"am.repo.copy_history_unsupported","Derived file is not current");
    if (!opaque_paths(current,source.archive()).empty())
      fail(Errc::unsupported,"am.repo.copy_opaque_entries","Unregistered ZIP entries cannot be remapped");
    const AssetRef ref{impl_->options.library_id,identifier(request.new_asset_id)};
    Impl::Lease lock(*impl_,ref,stop);
    if (request.new_asset_id) impl_->require_absent(ref);
    if (std::filesystem::exists(paths::native(impl_->path(ref))) ||
        std::filesystem::exists(paths::native(impl_->root / "trash" / (ref.asset_id+".zip"))))
      fail(Errc::conflict,"am.repo.asset_exists","Asset already exists");
    const auto op = identifier(request.op_id), now = timestamp(impl_->options.clock());
    auto document = take(manifest::parse_manifest(source.manifest_text(),impl_->options.codec_limits));
    auto& j = document.known();
    j["history"] = {{"entries",Json::array()}};
    j["asset"]["revision"] = 1; j["asset"]["created_at"] = now; j["asset"]["modified_at"] = now;
    // Readers accept omitted membership; new writers always emit the array.
    if (auto groups = j.find("groups"); groups != j.end())
      for (auto& group : *groups) if (!group.contains("file_refs")) group["file_refs"] = Json::array();
    CopyRemap remap(take(manifest::write_manifest(document)),impl_->options.codec_limits);
    remap.collect();
    // Removed history IDs still participate in the completeness check.
    for (const auto& h : array(current["history"],"entries")) remap.ids.emplace(string(h,"operation_id"),std::string{});
    auto copy_doc = take(manifest::parse_manifest(remap.render(request.source.asset_id,ref.asset_id),impl_->options.codec_limits));
    IndependentCopy copy{source,std::move(remap.ids),{}};
    const auto old_files = registered(current), new_files = registered(copy_doc.known());
    for (std::size_t i = 0; i < old_files.size(); ++i) {
      const auto& name = old_files[i].path;
      auto found = std::find_if(source.archive().entries().begin(),source.archive().entries().end(),[&](const auto& e) { return e.raw_name == name; });
      if (found == source.archive().entries().end()) fail(Errc::corrupt_data,"am.manifest.missing_stream",name);
      copy.entries.emplace(new_files[i].path,found->index);
    }
    const Json details{{"creation_kind","independent_copy"},{"source_asset",{{"asset_id",request.source.asset_id},{"revision",source.revision()}}}};
    auto result = guard<ChangeResult>([&] {
      Plan plan;
      plan.stop = stop;
      return commit_update(*impl_,ref,std::move(copy_doc),std::move(plan),nullptr,op,"asset_created",details,nullptr,&copy,request.new_asset_id.has_value());
    });
    if (!result && result.error().message_id == "am.commit.base_changed")
      fail(Errc::conflict,request.new_asset_id ? "am.repo.asset_id_exists" : "am.repo.asset_exists","Asset appeared during creation");
    return CopyResult{ref,source.revision(),take(std::move(result))};
  });
}
Result<ChangeResult> AssetRepository::check_metadata(const ChangeRequest& request) {
  return prepare_change(request,nullptr,true);
}
Result<ChangeResult> AssetRepository::change(const ChangeRequest& request, VerificationReport* failure_report) {
  return prepare_change(request,failure_report,false);
}
Result<ChangeResult> AssetRepository::prepare_change(const ChangeRequest& request, VerificationReport* failure_report, bool preview) {
  if (failure_report) *failure_report = {};
  return guard<ChangeResult>([&] {
    if (!preview) impl_->require_write();
    (void)impl_->path(request.ref);
    bool metadata = false, files = false, protected_edit = false;
    for (const auto& op : request.ops) {
      if (const auto* standard = std::get_if<SetMetadata>(&op)) {
        metadata = true;
        protected_edit |= standard->protect_references;
      } else if (std::holds_alternative<SetCustomValue>(op) || std::holds_alternative<SetFieldDefinition>(op) ||
                 std::holds_alternative<AddClaim>(op) || std::holds_alternative<RemoveClaim>(op) ||
                 std::holds_alternative<EditSource>(op)) {
        metadata = true;
        protected_edit = true;
      } else files = true;
    }
    if (metadata && request.stop.stop_requested()) throw asset_zip::detail::MetadataEdit::cancelled();
    std::optional<Impl::Lease> lock;
    if (!preview) lock.emplace(*impl_,request.ref,request.stop);
    else if (files) fail(Errc::invalid_argument,"am.repo.invalid_operation","Expected metadata operations");
    if (metadata && files) fail(Errc::invalid_argument,"am.repo.mixed_operations","A transaction must have one operation category");
    const auto op = identifier(request.op_id);
    for (int attempt = 0; attempt < 2; ++attempt) {
      auto old = take(snapshot(request.ref)); if (preview ? old.format_support() != FormatSupport::supported : !old.writable()) fail(Errc::unsupported,"am.repo.write_unsupported_version","Format is read-only");
      if (request.op_id) for (const auto& entry : array(old.manifest().known()["history"],"entries"))
        if (string(entry,"operation_id") == op) fail(Errc::conflict,"am.repo.duplicate_operation_id","OperationID already exists in history");
      check_targets(old.manifest().known(),request);
      rebase(old,request,impl_->options.codec_limits);
      auto doc = take(manifest::parse_manifest(old.manifest_text(),impl_->options.codec_limits)); Plan plan;
      plan.metadata_edit = metadata;
      plan.stop = request.stop;
      plan.cpu_slots = request.cpu_slots;
      if (!preview) {
        plan.job = request.file_write;
        plan.progress = plan.job.progress;
      }
      if (files) {
        plan.precondition = [&] {
          return guard<void>([&]() -> Result<void> {
            check_targets(take(snapshot(request.ref)).manifest().known(),request);
            return {};
          });
        };
      }
      const auto now = timestamp(impl_->options.clock());
      apply(doc.known(),plan,request.ops,old.revision()+1,opaque_paths(old.manifest().known(),old.archive()),now);
      if (doc.known() == old.manifest().known() && plan.sources.empty()) {
        ChangeResult result; result.ref = request.ref; result.revision = old.revision(); result.no_op = true;
        asset_zip::ReadBudget budget(impl_->options.read_budget);
        result.verification = impl_->check(request.ref,old.archive(),old.manifest(),VerifyLevel::quick,{},budget);
        if ((protected_edit || plan.job.checkpoint) && result.verification.error) throw *result.verification.error;
        check_stop(plan.stop);
        if (plan.job.checkpoint) take(plan.job.checkpoint(plan.rows,false,old.revision(),true));
        return result;
      }
      if (plan.job.checkpoint) take(plan.job.checkpoint(plan.rows,plan.cover_preserved,old.revision()+1,false));
      doc.known()["asset"]["revision"] = old.revision()+1; doc.known()["asset"]["modified_at"] = now;
      Json details = Json::object(); if (request.reason) details["reason"] = *request.reason;
      std::string kind = metadata ? "metadata_changed" : "files_changed";
      if (metadata) {
        const auto definitions = std::count_if(plan.changes.cbegin(),plan.changes.cend(),
            [](const Json& change) { return change.at("kind") == "field_definition_change"; });
        if (definitions != 0)
          kind = static_cast<Json::size_type>(definitions) == plan.changes.size() ? "field_definitions_changed" : "session_committed";
        const auto previews = std::count_if(plan.changes.cbegin(),plan.changes.cend(),[](const Json& change) {
          return change.at("kind") == "preview_add" || change.at("target") == "previews";
        });
        if (previews != 0)
          kind = static_cast<Json::size_type>(previews) == plan.changes.size() ? "previews_changed" : "session_committed";
        const auto sources = std::count_if(plan.changes.cbegin(),plan.changes.cend(),[](const Json& change) {
          return string(change,"target").starts_with("source:");
        });
        if (sources != 0)
          kind = static_cast<Json::size_type>(sources) == plan.changes.size() ? "provenance_changed" : "session_committed";
      }
      auto result = guard<ChangeResult>([&] { return commit_update(*impl_,request.ref,std::move(doc),std::move(plan),&old,op,kind,details,failure_report,nullptr,false,preview); },metadata || !request.file_write.job_id.empty());
      if (result) { if (request.expected_rev < old.revision()) result->rebased_from = request.expected_rev; return std::move(result).value(); }
      if (result.error().message_id != "am.commit.base_changed") throw result.error();
      if (attempt == 1) revision_conflict(old.revision());
    }
    fail(Errc::internal,"am.repo.invalid_operation","Retry exhausted");
  },request.stop.stop_possible());
}
} // namespace am::repository
