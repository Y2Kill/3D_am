#pragma once
#include "am/application/asset_service.hpp"
#include "am/services/match/lookup.hpp"

namespace am::application {
Result<AssetOutcome> lookup_library(const std::filesystem::path&, const match::LookupRequest&, const match::Sink&);
}  // namespace am::application
