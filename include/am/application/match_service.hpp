#pragma once
#include "am/application/asset_service.hpp"
#include "am/services/match/match.hpp"
#include "am/services/match/relations.hpp"
#include "am/storage/fs/publish.hpp"

namespace am::application {
struct DedupOptions {
  match::Options matching;
  std::optional<std::filesystem::path> output;
  storage::fs::PublishOptions publication;
  std::string review_name, review_id;
};
// Streams records to the presenter or to an atomically published JSONL file.
Result<AssetOutcome> dedup_library(const std::filesystem::path&, const DedupOptions&, const match::Sink&);
Result<AssetOutcome> relations_library(const std::filesystem::path&, const match::RelationsOptions&, const match::Sink&,
                                       const std::optional<std::filesystem::path>& output = {},
                                       library::OpenOptions = {}, storage::fs::PublishOptions = {});
Result<AssetOutcome> review_library(const std::filesystem::path&, const match::ReviewOptions&, const match::Sink&,
                                    library::OpenOptions = {});
}  // namespace am::application
