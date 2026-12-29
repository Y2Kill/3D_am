#pragma once
#include <stop_token>
#include <chrono>
#include <compare>
#include <functional>
#include <variant>
#include <limits>
#include <mutex>
#include "am/domain/manifest/codec.hpp"
#include "am/domain/manifest/semantics.hpp"
#include "am/storage/commit/protocol.hpp"
#include "am/storage/repository/media.hpp"

namespace am::archive { struct ZipInputSnapshot; }
namespace am::library { class Library; }
namespace am::test { class ScopedRepositoryCallbacks; }
namespace am::repository {
using Json = nlohmann::ordered_json;
using StorageCapabilities = commit::StorageCapabilities;
using StorageMode = commit::StorageMode;
using Durability = commit::Durability;
struct AssetRef {
  std::string library_id, asset_id;
  auto operator<=>(const AssetRef&) const = default;
};
enum class LibraryMode { read_write, read_only };
enum class FormatSupport { supported, newer_minor, unknown };
enum class CheckStatus { not_performed, passed, partial, failed, not_applicable_newer_minor };
enum class StreamStatus { verified_sha256, verified_crc_size_only, unverifiable, unsupported, failed };
enum class ContainerVerification { full, partial };
enum class VerifyLevel { quick, selective, full };
struct StreamReport { std::string id, path; StreamStatus status = StreamStatus::unverifiable; std::optional<Error> error; };
struct VerificationReport {
  FormatSupport format_support = FormatSupport::unknown;
  CheckStatus v1 = CheckStatus::not_performed, v2 = CheckStatus::not_performed, v3 = CheckStatus::not_performed;
  std::vector<std::string> v3_rules;
  bool v3_complete = false;
  std::vector<manifest::Finding> v3_findings;
  std::vector<manifest::DeferredRule> v3_deferred_rules;
  std::vector<Error> violations;
  std::vector<StreamReport> v4;
  CheckStatus plugin_validation = CheckStatus::not_performed;
  ContainerVerification container_verification = ContainerVerification::partial;
  std::optional<Error> error;
};
Result<Json> verification_json(const VerificationReport& report);
struct SemanticContext { AssetRef ref; std::optional<std::string> new_operation_id; };
struct SemanticResult : manifest::SemanticReport { std::vector<Error> violations; };
class SemanticValidator {
 public:
  virtual ~SemanticValidator() = default;
  virtual Result<SemanticResult> validate(const manifest::ManifestDocument&, const asset_zip::ZipArchive&, const SemanticContext&) const = 0;
};
// Test-only partial validator. Production defaults include domain semantics.
Result<std::shared_ptr<const SemanticValidator>> repository_invariants();
struct ContainerVerifyOptions {
  VerifyLevel level = VerifyLevel::full;
  std::vector<std::string> file_ids;
  bool streams = true;
  bool semantics = true; // inspect requests V1/V2 only.
  std::uint64_t read_budget = 64ULL * 1024 * 1024 * 1024; // hypothesis, O-17
  asset_zip::ZipLimits zip_limits;
  manifest::CodecLimits codec_limits;
  std::shared_ptr<const SemanticValidator> semantic_validator;
  // Optional retained input, shared decompression budget and per-chunk checks.
  asset_zip::VerificationRead read;
};
// Optional retained read view: consumers use the same open ZIP and job budget.
struct ContainerContents {
  std::optional<asset_zip::ZipArchive> archive;
  std::optional<manifest::ManifestDocument> document;
  std::string manifest_text;
  std::shared_ptr<asset_zip::ReadBudget> budget;
};
Result<VerificationReport> verify_container(const std::filesystem::path&, const ContainerVerifyOptions& = {},
                                           ContainerContents* contents = nullptr);
enum class DriveKind { unknown, fixed, removable, ramdisk, remote, optical };
Result<StorageCapabilities> classify_storage_capabilities(DriveKind drive, std::string_view filesystem);
Result<StorageCapabilities> detect_storage_capabilities(const std::filesystem::path& root);

class AssetSnapshot {
 public:
  AssetSnapshot(AssetSnapshot&&) noexcept;
  AssetSnapshot& operator=(AssetSnapshot&&) noexcept;
  ~AssetSnapshot();
  AssetSnapshot(const AssetSnapshot&) = delete;
  AssetSnapshot& operator=(const AssetSnapshot&) = delete;
  const AssetRef& ref() const noexcept;
  const asset_zip::ZipArchive& archive() const noexcept;
  const manifest::ManifestDocument& manifest() const noexcept;
  const std::string& manifest_text() const noexcept;
  const db::BaseSnapshot& base() const noexcept;
  std::uint64_t revision() const noexcept;
  FormatSupport format_support() const noexcept;
  bool writable() const noexcept;
  bool in_trash() const noexcept;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  explicit AssetSnapshot(std::unique_ptr<Impl>);
  friend class AssetRepository;
};
// Verify the already retained generation, never its former filesystem name.
Result<VerificationReport> verify_snapshot(const AssetSnapshot&, const ContainerVerifyOptions& = {},
                                           std::stop_token = {}, asset_zip::ReadBudget* = nullptr);
struct SourceFailure {
  std::string file_id;
  Error error;
  bool read_failure = true;
};
struct ArchiveEntryInput {
  std::shared_ptr<const archive::ZipInputSnapshot> archive;
  std::size_t index=0;
};
enum class TypeProbe { none, signature, project_3mf };
struct TypeMismatch { std::string file_id, extension_id, signature_id; };
struct FileInput {
  std::string path;
  std::filesystem::path source;
  std::string origin_kind = "user_added";
  std::optional<std::string> file_id;
  std::optional<Json> metadata;
  std::optional<std::string> expected_sha256;
  // Exactly one content source: a filesystem path or an archive record.
  std::optional<ArchiveEntryInput> archive_entry{};
  std::optional<Json> type{};
  TypeProbe probe = TypeProbe::none;
  std::optional<paths::FileIdentity> identity{};
  void recognize(std::string_view original_name, TypeProbe mode);
};
struct FileVersion { std::string file_id, sha256; };
struct AddFiles {
  Json input;
  std::vector<FileInput> files;
  std::optional<FileVersion> cover{};
  bool skip_duplicates = false;
};
struct RemoveFile { std::string file_id; std::optional<std::string> expected_sha256{}; };
struct ReplaceFileContent {
  std::string file_id;
  std::filesystem::path source;
  std::optional<std::string> expected_sha256{};
  std::optional<paths::FileIdentity> identity{};
  std::optional<std::string> source_sha256{};
};
struct FileWrite {
  std::string job_id;
  commit::ImportProgress progress{};
  std::optional<commit::FaultHooks> test_hooks{};
  // Persist the disposition of each input before the journal can publish this plan.
  std::function<Result<void>(const Json& rows, bool cover_preserved, std::uint64_t revision, bool no_op)> checkpoint{};
};
struct SetMetadata {
  std::string scope = "asset", field;
  std::optional<Json> value;
  bool protect_references = false;
};
struct SetFieldDefinition { Json definition; };
struct SetCustomValue {
  std::string field_id;
  // Complete metadata.custom_values entry. An absent entry clears it.
  std::optional<Json> value;
  std::optional<std::string> file_id{};  // Absent for asset metadata.
};
struct AddClaim { Json claim; };
struct RemoveClaim { std::string id; };
struct EditSource {
  enum class Action { add, set, confirm, remove };
  Action action;
  std::string source_id;
  // A missing field on set retains its old value. An empty string clears an optional field.
  std::optional<std::string> kind{}, name{}, url{};
};
bool unconfirmed_source(const Json& source);
// The editor uses the same reduction as the writer. Projected support has no persistent ID or time.
Result<bool> project_source(Json& projection, const EditSource&);
using ChangeOperation = std::variant<AddFiles, RemoveFile, ReplaceFileContent, SetMetadata, SetFieldDefinition, SetCustomValue, AddClaim, RemoveClaim, EditSource>;
struct ChangeRequest {
  AssetRef ref;
  std::uint64_t expected_rev = 0;
  std::vector<ChangeOperation> ops;
  std::optional<std::string> op_id, reason;
  std::optional<std::string> expected_manifest_sha256 = {};
  // Rewrite controls. Zero slots selects the machine limit for direct calls.
  std::stop_token stop{};
  unsigned cpu_slots = 0;
  FileWrite file_write{};
  bool exact_base = false;
};
// Evaluate the file plan against a retained snapshot without writing a ZIP or journal.
Result<Json> preview_files(const Json& manifest, const ChangeRequest&);
struct CreateRequest {
  std::optional<std::string> asset_id, op_id;
  std::string creation_kind = "user";
  std::optional<Json> metadata;
  std::vector<AddFiles> files;
  std::optional<Json> origin;
  std::stop_token stop{};
  // Set only for source errors, never for destination failures.
  // read_failure permits bounded partial retries; source changes never do.
  std::optional<SourceFailure>* source_failure = nullptr;
  unsigned cpu_slots = 1;
  commit::ImportProgress progress{};
  FileWrite file_write{};
};
struct IndexedEvent { AssetRef ref; std::uint64_t revision; std::string op_id, kind; };
// Test-only fault injection. Empty in normal use. Mutators run before writing;
// verifier_barrier runs within the protected-file verifier, after all checks.
struct RepositoryTestHooks {
  commit::FaultHooks commit;
  std::function<void()> after_preflight;
  std::function<void(manifest::ManifestDocument&)> mutate_manifest;
  std::function<void()> verifier_barrier;
  // May be called concurrently from metadata verification workers.
  asset_zip::ReadCheckpoint edit_checkpoint{};
};
struct RepositoryOptions {
  std::chrono::milliseconds sqlite_busy_wait = db::default_busy_wait;
  std::string library_id, application_version;
  LibraryMode mode = LibraryMode::read_write;
  // Test/diagnostic override, not a declaration that an FS was verified (M2).
  std::optional<StorageCapabilities> capabilities;
  std::function<std::chrono::system_clock::time_point()> clock = [] { return std::chrono::system_clock::now(); };
  std::uint64_t read_budget = 64ULL * 1024 * 1024 * 1024; // hypothesis, O-17
  asset_zip::ZipLimits zip_limits;
  manifest::CodecLimits codec_limits;
  std::chrono::milliseconds lock_timeout{};
  std::function<void(const IndexedEvent&)> on_indexed;
  std::shared_ptr<const SemanticValidator> semantic_validator;
  RepositoryTestHooks test_hooks;
  // Hypothesis pending ADR-0045. Additional workers per metadata operation.
  std::uint64_t edit_worker_bytes = 6ULL * 1024 * 1024;
};
struct ChangeResult {
  AssetRef ref;
  std::uint64_t revision = 0;
  std::string op_id;
  bool no_op = false;
  std::optional<std::uint64_t> rebased_from;
  VerificationReport verification;
  std::vector<manifest::OpaqueKey> removed_opaque_owners;
  std::optional<commit::CommitResult> commit;
  std::vector<TypeMismatch> type_mismatches{};
};
struct LifecycleResult {
  AssetRef ref;
  std::string op_id;
};
struct CopyRequest {
  AssetRef source;
  std::optional<std::string> new_asset_id, op_id;
};
struct CopyResult {
  AssetRef ref;
  std::uint64_t source_revision = 0;
  ChangeResult change;
};
struct ImportReadyRequest {
  std::filesystem::path source;
  std::optional<std::string> replace_expected;
  std::stop_token stop{};
  commit::ImportProgress progress{};
  std::optional<std::string> op_id{};
};
// Restore only a new identity from a content-checked library backup. Known
// payload damage is preserved; the whole ZIP digest and V1-V3 are mandatory.
struct FileEvidence {
  std::uint64_t size = 0;
  std::string sha256;
};
struct RestoreBackupRequest {
  std::filesystem::path source;
  std::string asset_id, sha256, manifest_sha256;
  std::uint64_t revision = 0, size = 0;
  std::stop_token stop{};
  // Explicit compare-and-replace; defaults retain the T-038 absent-only contract.
  std::optional<std::uint64_t> expected_revision;
  std::optional<std::string> expected_manifest_sha256;
  std::optional<FileEvidence> expected_unreadable;
  bool target_in_trash = false;
};
struct ImportAssetInfo {
  std::string zip_size;
  std::optional<std::uint64_t> revision, format_minor;
  std::optional<std::string> manifest_sha256;
};
struct ImportReadyResult {
  std::string classification = "unknown", status = "failed";
  AssetRef ref;
  std::optional<std::string> op_id;
  std::optional<ImportAssetInfo> incoming, current;
  std::optional<bool> zip_bytes_identical;
  std::optional<VerificationReport> verification;
  std::optional<Error> error;
  std::vector<Error> warnings;
};
struct BackupSource {
  AssetRef ref;
  std::string placement;
  std::shared_ptr<const asset_zip::RandomAccessSource> source;
  std::shared_ptr<const Error> error;
  // Rechecks the retained handle, never the former filesystem name. Failures
  // allocate their error separately so healthy entries stay descriptor-sized.
  Result<void> check_identity() const;
 private:
  std::function<Result<void>()> identity_check_;
  const asset_zip::RandomAccessSource* identity_source_ = nullptr;
  friend class AssetRepository;
};
// Hypothesis from T-040 M-1: 100k retained sources completed on SSD/NTFS.
// Higher counts retain the full-operation pause; native handle exhaustion can
// select that fallback earlier on systems with a lower process limit.
inline constexpr std::size_t backup_epoch_source_limit_hypothesis = 100'000;
struct BackupEpochOptions {
  bool include_trash = true;
  std::stop_token stop;
  // Request-local override for E-4/M-1, not a CLI/plugin setting.
  std::size_t max_sources = backup_epoch_source_limit_hypothesis;
  // Request-local test injection replacing the retained-identity probe (T-054):
  // true means fstat of an open file follows its name. Empty in normal operation.
  std::function<Result<bool>()> identity_follows_name;
};
// Why an epoch keeps the commit pause through copying instead of retaining sources.
enum class BackupEpochFallback { none, source_limit, handle_limit, identity_follows_name };
class BackupEpoch {
 public:
  BackupEpoch(BackupEpoch&&) noexcept;
  BackupEpoch& operator=(BackupEpoch&&) noexcept;
  ~BackupEpoch();
  BackupEpoch(const BackupEpoch&) = delete;
  BackupEpoch& operator=(const BackupEpoch&) = delete;
  const std::vector<BackupSource>& sources() const noexcept;
  const std::vector<std::filesystem::path>& foreign_files() const noexcept;
  bool fallback() const noexcept;
  BackupEpochFallback fallback_reason() const noexcept;
  std::size_t retained_sources() const noexcept;
  std::int64_t pause_nanoseconds() const noexcept;
  // Retained sources survive release. In fallback mode the caller deliberately
  // keeps the pause through copying; destroying the epoch always releases it.
  void release() noexcept;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  explicit BackupEpoch(std::unique_ptr<Impl>);
  friend class AssetRepository;
};
// Synchronous import scopes for trash and ready-copy. Serialize their
// catalog work only after the writer gate and the per-asset lease. Keep
// the lock through the caller's operation-log update, including unwinding.
class ImportSerialization {
 public:
  explicit ImportSerialization(std::mutex& mutex) : lock_(mutex, std::defer_lock) { pending_ = this; }
  ~ImportSerialization() { pending_ = previous_; }
  ImportSerialization(const ImportSerialization&) = delete;
  ImportSerialization& operator=(const ImportSerialization&) = delete;

 private:
  friend class AssetRepository;
  inline static thread_local ImportSerialization* pending_ = nullptr;
  ImportSerialization* previous_ = pending_;
  std::unique_lock<std::mutex> lock_;
  static void after_lease() {
    if (pending_ && !pending_->lock_.owns_lock()) pending_->lock_.lock();
  }
};
class AssetRepository {
 public:
  static Result<AssetRepository> open_isolated(const std::filesystem::path&, RepositoryOptions);
  AssetRepository(AssetRepository&&) noexcept;
  AssetRepository& operator=(AssetRepository&&) noexcept;
  ~AssetRepository();
  // Opt-in trash snapshots are read-only; simultaneous locations are a conflict.
  Result<AssetSnapshot> snapshot(const AssetRef&, bool include_trash = false) const;
  Result<AssetSnapshot> snapshot(const BackupSource&) const;
  // Resolve and pin the current ZIP under the per-asset writer mutex. No parsing under the mutex.
  Result<std::shared_ptr<const asset_zip::RandomAccessSource>> open_for_verify(
      const AssetRef&, bool& in_trash, paths::FileIdentity&) const;
  Result<BackupEpoch> begin_backup_epoch(const BackupEpochOptions& = {});
  // Optional output receives the actual verification report even on failure.
  Result<ChangeResult> create(const CreateRequest&, VerificationReport* failure_report = nullptr);
  // Metadata preflight on a read snapshot. Never leases the writer or commits.
  Result<ChangeResult> check_metadata(const ChangeRequest&);
  Result<ChangeResult> change(const ChangeRequest&, VerificationReport* failure_report = nullptr);
  Result<CopyResult> copy_independent(const CopyRequest&);
  Result<LifecycleResult> trash(const AssetRef&);
  Result<LifecycleResult> restore(const AssetRef&);
  Result<LifecycleResult> purge(const AssetRef&);
  // Like create/change, optional failure details retain the verification report.
  Result<ImportReadyResult> import_ready(const ImportReadyRequest&, ImportReadyResult* failure_details = nullptr);
  Result<ChangeResult> restore_backup(const RestoreBackupRequest&);
  Result<CopyResult> copy_backup(const RestoreBackupRequest&, std::optional<std::string> new_asset_id = {});
  Result<VerificationReport> verify(const AssetRef&, VerifyLevel = VerifyLevel::full, const std::vector<std::string>& file_ids = {}) const;
  Result<std::vector<commit::RecoveryItem>> recover(bool preserve_orphans = false,
                                                  std::string orphan_reason = "journal_recreated");
 private:
  friend class am::library::Library;
  friend class am::test::ScopedRepositoryCallbacks;
  static Result<AssetRepository> open(const std::filesystem::path&, RepositoryOptions, std::shared_ptr<void> owner);
  void swap_test_callbacks(RepositoryOptions&);
  struct Impl;
  std::shared_ptr<Impl> impl_;
  explicit AssetRepository(std::shared_ptr<Impl>);
  Result<ChangeResult> prepare_change(const ChangeRequest&, VerificationReport*, bool preview);
  Result<AssetSnapshot> load(const AssetRef&, bool require_v2, bool include_trash = false) const;
  Result<LifecycleResult> lifecycle(const AssetRef&, std::string_view kind);
  Result<CopyResult> copy_from_snapshot(AssetSnapshot, const CopyRequest&, std::stop_token = {});
};
}  // namespace am::repository
