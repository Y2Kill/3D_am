#include "result.hpp"

namespace am::metadata {
Json edit_result(catalog::Catalog& catalog, std::string_view kind, std::string_view id, bool no_op) {
  return {
      {"format", "am-metadata-edit-result"},    {"version", 1},   {"library_id", catalog.library().config().library_id},
      {"object", {{"kind", kind}, {"id", id}}}, {"no_op", no_op}, {"warnings", Json::array()}};
}

void warn(Json& result, std::string_view message_id, Json args) {
  result.at("warnings").push_back({{"message_id", message_id}, {"args", std::move(args)}});
}

void log_edit(catalog::Catalog& catalog, Json& result, std::string_view operation, const std::string& op_id) {
  result["op_id"] = op_id;
  db::LogEntry entry;
  entry.code = "metadata." + std::string(operation);
  entry.message = "Metadata edit committed";
  entry.level = result.at("warnings").empty() ? "info" : "warn";
  if (result.contains("asset_id")) entry.asset_id = result.at("asset_id").get<std::string>();
  entry.detail_json = Json{{"object", result.at("object")}, {"op_id", op_id}}.dump();
  if (auto logged = catalog.operation_log().append(entry); !logged)
    warn(result, "metadata.op_log_failed", {{"cause", logged.error().message_id}});
}
}  // namespace am::metadata
