#pragma once
#include <memory>
#include <span>
#include "am/services/import/scan.hpp"

namespace am::import {
enum class BoundaryEdit { merge, split, attach_to_parent };
enum class DraftAction { import, skip };
enum class EntryEdit { include, exclude, expand };
// Presentation of existing match evidence. A hash for one file alone
// cannot establish the identity of a multi-file asset.
enum class MatchKind { existing_asset, duplicate, possible, name_size };
MatchKind match_kind(const PlanJson& candidate, const PlanJson& match);
struct BoundaryChange {
  std::vector<std::string> created, removed;
  // Decisions that could not follow a stable identity.
  std::vector<std::string> reset_candidates, reset_entries;
};

struct MatchStamp {
  std::string library_id, index_instance;
  std::int64_t index_generation = 0;
  bool operator==(const MatchStamp&) const = default;
};
struct RematchResult {
  std::vector<std::string> new_matches, exact_after_decision;
};

// Single-owner, in-memory review session. IDs refer to the current inventory,
// never to display paths. Only create() reads the sources.
class ImportDraft {
 public:
  static Result<ImportDraft> create(const ScanRequest&);
  ImportDraft(ImportDraft&&) noexcept;
  ImportDraft& operator=(ImportDraft&&) noexcept;
  ~ImportDraft();

  // Native scan parent indices, in inventory order. Roots point to themselves.
  std::span<const std::size_t> parents() const noexcept;
  const SourceInventory& inventory() const noexcept;
  Result<BoundaryChange> change_boundaries(BoundaryEdit, std::span<const std::string> directory_nodes);
  Result<void> rename(std::string_view candidate, std::string_view title);
  // Each batch is one atomic, undoable edit. Duplicate IDs select a candidate once.
  Result<void> set_action(std::span<const std::string> candidates, DraftAction);
  Result<void> confirm_boundary(std::span<const std::string> candidates);
  Result<void> set_action(std::string_view candidate, DraftAction);
  Result<void> confirm_boundary(std::string_view candidate);
  // Include keeps a nested archive as a file. Expand needs its cached listing.
  Result<void> set_entry(std::string_view candidate, std::string_view node_or_entry, EntryEdit);
  // Archive key is the owning node, volume set or parent entry ID.
  Result<PlanJson> encoding_options(std::string_view archive) const;
  Result<void> choose_encoding(std::string_view archive, std::string_view encoding);
  Result<void> undo();
  Result<ImportPlan> plan() const;

  // Use the library selected for create(). No scan hooks or borrowed callbacks are retained.
  const std::optional<MatchStamp>& matched_at() const noexcept;
  Result<bool> matches_current() const;
  Result<RematchResult> rematch(std::stop_token stop = {});

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  explicit ImportDraft(std::unique_ptr<Impl>);
};
}  // namespace am::import
