#pragma once
#include <filesystem>
#include "am/services/metadata/service.hpp"

namespace am::application {
Result<metadata::Json> edit_metadata(const std::filesystem::path&, const metadata::Request&,
                                    metadata::Json* current = nullptr);
}
