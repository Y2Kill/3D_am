#pragma once

#include "am/storage/db/sqlite.hpp"
#include "userdata.hpp"

namespace am::metadata::userdata {
template <class T>
T take(Result<T> r) {
  if (!r) throw r.error();
  return std::move(*r);
}
inline void take(Result<void> r) {
  if (!r) throw r.error();
}
[[noreturn]] void fail(std::string id, Errc code = Errc::invalid_argument);
using Params = std::vector<Json>;
db::Statement statement(db::Connection&, std::string_view sql, const Params& params);
bool write(db::Connection&, std::string_view sql, const Params& params);
std::optional<std::string> scalar(db::Connection&, std::string_view sql, const Params& params);
Json rows(db::Connection&, std::string_view sql, const Params& params = {});
std::string required_text(const Json&, std::string_view key);
const Json& required(const Json&, std::string_view key);
struct Editor {
  db::Connection& db;
  const Request& req;
  std::string id;
  Json items = nullptr;
  Json warnings = Json::array();
  bool collection();
  bool tag();
  bool category();
  bool field(bool imported = false);
  bool saved_search();
};
}  // namespace am::metadata::userdata
