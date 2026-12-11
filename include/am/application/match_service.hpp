#pragma once
#include "am/application/asset_service.hpp"
#include "am/services/match/match.hpp"
#include "am/storage/fs/publish.hpp"

namespace am::application {
struct DedupOptions {
  match::Options matching;
  std::optional<std::filesystem::path> output;
  storage::fs::PublishOptions publication;
};
// Streams records to the presenter or to an atomically published JSONL file.
Result<AssetOutcome> dedup_library(const std::filesystem::path&, const DedupOptions&, const match::Sink&);
}  // namespace am::application
