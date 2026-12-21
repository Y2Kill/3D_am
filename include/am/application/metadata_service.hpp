#pragma once
#include <filesystem>
#include <stop_token>
#include "am/services/metadata/service.hpp"

namespace am::application {
Result<metadata::Json> bulk_metadata(const std::filesystem::path&,metadata::Json,std::stop_token = {});
Result<metadata::Json> edit_metadata(const std::filesystem::path&, const metadata::Request&,
                                    metadata::Json* current = nullptr);
}
