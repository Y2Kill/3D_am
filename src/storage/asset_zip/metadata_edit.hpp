#pragma once
#include "am/storage/asset_zip/writer.hpp"
#include <stop_token>

namespace am::asset_zip::detail {
// One retained snapshot, one writer and one protected temporary ZIP. Only
// commit_metadata may publish the deferred copies, after V4 consumes them.
class MetadataEdit {
 public:
  MetadataEdit(const ZipArchive& source, std::stop_token stop, unsigned slots, std::uint64_t extra_bytes,
               ReadCheckpoint checkpoint)
      : source_(source), stop_(stop), slots_(slots), extra_bytes_(extra_bytes), checkpoint_(std::move(checkpoint)) {}
  bool stopping() const noexcept { return stop_.stop_requested(); }
  static Error cancelled();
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
  std::stop_token stop_;
  unsigned slots_;
  std::uint64_t extra_bytes_;
  ReadCheckpoint checkpoint_;
  std::vector<Copy> copies_;
  std::size_t concurrency(const ZipArchive&, const ReadBudget&) const;
  const ZipArchive* verified_ = nullptr;
  Result<EntryVerification> decode(const ZipArchive&, std::size_t index, ReadBudget&) const;
  bool unchanged(const ZipArchive&, std::size_t index) const;
};
}  // namespace am::asset_zip::detail
