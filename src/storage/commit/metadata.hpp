#pragma once
#include "am/storage/commit/protocol.hpp"
#include "../asset_zip/metadata_edit.hpp"

namespace am::commit {
Result<CommitResult> commit_metadata(const CommitRequest&, asset_zip::detail::MetadataEdit&);
}  // namespace am::commit
