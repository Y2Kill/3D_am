#pragma once
#include <filesystem>
#include <stop_token>
#include "am/services/metadata/service.hpp"

namespace am::application {
Result<metadata::Json> bulk_metadata(const std::filesystem::path&,metadata::Json,std::stop_token = {});
class WindowOwner;
Result<void> edit_metadata(WindowOwner&, const metadata::Request&);
Result<metadata::Json> edit_metadata(const std::filesystem::path&, const metadata::Request&,
                                    metadata::Json* current = nullptr, std::string_view expected_library = {});
Result<void> update_library_formats(const std::filesystem::path&, std::string_view expected_library);
}
