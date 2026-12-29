#pragma once

#include "am/services/metadata/service.hpp"

namespace am::metadata {
Result<Json> edit_userdata(catalog::Catalog&, const Request&);
Result<std::optional<Json>> lookup_definition(catalog::Catalog&, std::string_view id);
Result<Json> register_definition(catalog::Catalog&, const Json& definition);
}  // namespace am::metadata
