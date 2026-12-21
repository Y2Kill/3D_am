#pragma once
#include "am/storage/asset_zip/writer.hpp"

namespace am::asset_zip::detail {
// One retained snapshot, one writer and one protected temporary ZIP. Only
// commit_metadata may publish the deferred copies, after V4 consumes them.
class MetadataEdit {
 public:
  explicit MetadataEdit(const ZipArchive& source) : source_(source) {}
  Result<WrittenEntry> copy(ZipWriter&, std::size_t index, ReadBudget&, const RawCopyOptions&, bool opaque);
  Result<void> verify_layout(std::shared_ptr<const RandomAccessSource>, const WriteSummary&, ReadBudget&);
  Result<void> verify_payload(const ZipArchive&, ReadBudget&);
  Result<EntryVerification> consume(const ZipArchive&, std::size_t index, bool registered);
  Result<void> finish(WriteSummary&) const;

 private:
  struct Copy {
    std::size_t original;
    std::optional<Sha256Digest> compressed;
    std::optional<Result<EntryVerification>> result;
    bool consumed = false;
  };
  const ZipArchive& source_;
  std::vector<Copy> copies_;
  const ZipArchive* verified_ = nullptr;
  Result<EntryVerification> decode(const ZipArchive&, std::size_t index, ReadBudget&) const;
  bool unchanged(const ZipArchive&, std::size_t index) const;
};
}  // namespace am::asset_zip::detail
