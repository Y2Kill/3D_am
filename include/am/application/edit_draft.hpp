#pragma once
#include "am/services/metadata/service.hpp"

namespace am::application {
struct EditDraft {
  metadata::Batch batch{};
  // Only the editable projection is retained for folding, never the ZIP.
  metadata::Json base = metadata::Json::object();
  // Edits appended during a write must not inherit the committed operation ID.
  std::size_t submitted = 0;
};
Result<metadata::Json> projected(const EditDraft&);
Result<EditDraft> fold(EditDraft, const metadata::Request&, size_t frozen = 0);

class DraftStore {
 public:
  DraftStore(std::filesystem::path directory, std::string library)
      : path_(std::move(directory) / "drafts.sqlite"), library_(std::move(library)) {}
  Result<std::vector<EditDraft>> load() const;
  Result<void> save(const EditDraft&) const;

 private:
  std::filesystem::path path_;
  std::string library_;
};

class WindowOwner;
Result<void> write_draft(WindowOwner&, const metadata::Batch&, std::vector<metadata::Outcome>&, EditDraft& current);
}  // namespace am::application
