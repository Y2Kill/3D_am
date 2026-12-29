#pragma once
#include "am/application/job_service.hpp"
#include "am/services/match/image_features.hpp"
namespace am::application {
Result<AssetOutcome> features_library(const std::filesystem::path&, bool build, const match::FeatureOptions& = {},
                                      const JobServiceOptions& = {});
}
