#pragma once

#include "am/services/metadata/service.hpp"

namespace am::metadata {
void drop_support(std::vector<repository::ChangeOperation>&, const Json&, const std::string&, bool, const Json&);
void tag_warnings(Json&, const Json&);
Json edit_result(catalog::Catalog&, std::string_view kind, std::string_view id, bool no_op);
void warn(Json& result, std::string_view message_id, Json args = Json::object());
void log_edit(catalog::Catalog&, Json& result, std::string_view operation, const std::string& op_id);
}  // namespace am::metadata
