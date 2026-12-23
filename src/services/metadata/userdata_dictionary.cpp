#include <algorithm>

#include "userdata_internal.hpp"
#include "am/foundation/tag_key.hpp"
#include "../../storage/db/tag_dictionary.hpp"

namespace am::metadata::userdata {
namespace {
[[noreturn]] void alias_conflict(const std::string& alias, const std::string& current, const std::string& requested) {
  auto detail = alias + " -> " + current;
  if (current != requested) detail += ", " + requested;
  throw Error::make(Errc::invalid_argument, "Conflicting tag alias", std::move(detail)).id("am.metadata.alias_conflict");
}
bool valid_path(const Json& path) {
  return path.is_array() && !path.empty() && std::all_of(path.begin(), path.end(), [](const Json& s) {
           return s.is_string() && !s.get_ref<const std::string&>().empty();
         });
}
Json unpack_path(const std::string& raw, Json& warnings) {
  auto parsed = Json::parse(raw, nullptr, false);
  if (parsed.is_array() && std::all_of(parsed.begin(), parsed.end(), [](const Json& s) { return s.is_string(); }))
    return parsed;
  Json path = Json::array();
  std::size_t start = 0, slash;
  while ((slash = raw.find('/', start)) != std::string::npos) {
    path.push_back(raw.substr(start, slash - start));
    start = slash + 1;
  }
  path.push_back(raw.substr(start));
  warnings.push_back({{"message_id", "metadata.legacy_category_path"}, {"args", {{"path", raw}}}});
  return path;
}
}  // namespace
bool Editor::tag() {
  const auto& action = req.action;
  if (action == "dict-list") {
    items = rows(
        db,
        "WITH entries AS (SELECT am_tag_key(tag) k,display,color,"
        "row_number() OVER (PARTITION BY am_tag_key(tag) ORDER BY created_at,tag) pos FROM tag_dict),"
        " aliases AS MATERIALIZED (SELECT DISTINCT am_tag_key(alias) a,am_tag_key(tag) k FROM tag_aliases) "
        "SELECT json_object('tag',k,'display',display,'color',color,'aliases',"
        "json((SELECT json_group_array(a) FROM (SELECT a FROM aliases WHERE k=d.k AND a<>k ORDER BY a)))) "
        "FROM entries d WHERE pos=1 ORDER BY display,k");
    return false;
  }
  id = take(unicode::tag_search_key(req.id));
  if (id.empty()) fail("am.metadata.invalid_value");
  const bool removing = action == "alias-remove";
  bool removed = false;
  if (removing) {
    // A legacy dictionary can only be repaired by removing a specific edge
    // before validation. Never delete another destination of the same alias.
    const auto alias = take(unicode::tag_search_key(required_text(req.args, "alias")));
    if (alias.empty()) fail("am.metadata.invalid_value");
    if (!scalar(db, "SELECT 1 FROM tag_dict WHERE am_tag_key(tag)=?", {id}))
      fail("am.metadata.value_not_found", Errc::not_found);
    removed = write(db, "DELETE FROM tag_aliases WHERE am_tag_key(alias)=? AND am_tag_key(tag)=?", {alias, id});
  }
  db::TagDictionary dictionary(db);
  auto staged = dictionary.stage();
  if (!staged) {
    if (!removing || staged.error().message_id != "am.metadata.alias_conflict") throw staged.error();
    warnings.push_back({{"message_id", "metadata.alias_conflicts_remaining"},
                        {"args", {{"detail", staged.error().ctx.detail}}}});
    return removed;
  }
  take(dictionary.apply());
  if (dictionary.merged())
    warnings.push_back({{"message_id", "metadata.tag_keys_merged"}, {"args", {{"count", dictionary.merged()}}}});
  if (removing) return removed;
  if (action == "dict-set") {
    if (auto target = scalar(db, "SELECT tag FROM tag_aliases WHERE alias=?", {id})) alias_conflict(id, *target, id);
    const auto current =
        rows(db, "SELECT json_object('display',display,'color',color) FROM tag_dict WHERE tag=?", {id});
    std::string display = current.empty() ? req.id : current[0].at("display").get<std::string>();
    if (req.args.contains("display")) display = required_text(req.args, "display");
    Json color = current.empty() ? Json(nullptr) : current[0].at("color");
    if (req.args.contains("color")) color = req.args.at("color");
    if (!color.is_null() && !color.is_string()) fail("am.metadata.invalid_value");
    return write(
        db,
        "INSERT INTO tag_dict(tag,display,color,created_at) VALUES(?,?,?,strftime('%Y-%m-%dT%H:%M:%fZ','now')) "
        "ON CONFLICT(tag) DO UPDATE SET display=excluded.display,color=excluded.color "
        "WHERE display<>excluded.display OR color IS NOT excluded.color",
        {id, display, color});
  }
  if (!scalar(db, "SELECT 1 FROM tag_dict WHERE tag=?", {id})) fail("am.metadata.value_not_found", Errc::not_found);
  auto alias = take(unicode::tag_search_key(required_text(req.args, "alias")));
  if (alias.empty()) fail("am.metadata.invalid_value");
  if (action != "alias-add") fail("am.metadata.invalid_value");
  if (scalar(db, "SELECT 1 FROM tag_dict WHERE tag=?", {alias})) alias_conflict(alias, alias, id);
  auto prior = scalar(db, "SELECT tag FROM tag_aliases WHERE alias=?", {alias});
  if (prior && *prior != id) alias_conflict(alias, *prior, id);
  if (prior) return false;
  return write(db, "INSERT INTO tag_aliases(alias,tag) VALUES(?,?)", {alias, id});
}
bool Editor::category() {
  if (req.action == "tree-list") {
    items = rows(db,
                 "SELECT json_object('path',path,'display',display,'position',sort_order) "
                 "FROM category_tree ORDER BY sort_order,path");
    for (auto& row : items) row["path"] = unpack_path(row.at("path").get<std::string>(), warnings);
    return false;
  }
  if (req.action != "tree-set") fail("am.metadata.invalid_value");
  const auto& path = required(req.args, "path");
  if (!valid_path(path)) fail("am.metadata.invalid_value");
  id = path.dump();
  // Look up the indexed, canonical key first. Old unescaped slash paths can
  // only represent segments without a slash and must decode to this exact path.
  auto legacy = std::string{};
  bool representable = true;
  for (const auto& segment : path) {
    auto& s = segment.get_ref<const std::string&>();
    if (s.find('/') != std::string::npos) representable = false;
    if (!legacy.empty()) legacy.push_back('/');
    legacy += s;
  }
  std::string lookup = id;
  auto current =
      rows(db, "SELECT json_object('display',display,'position',sort_order) FROM category_tree WHERE path=?", {id});
  if (current.empty() && representable) {
    current = rows(db, "SELECT json_object('display',display,'position',sort_order) FROM category_tree WHERE path=?",
                   {legacy});
    if (!current.empty()) {
      if (unpack_path(legacy, warnings) == path)
        lookup = legacy;
      else
        current = Json::array();
    }
  }
  const auto display = req.args.contains("display") ? required_text(req.args, "display")
                       : current.empty()            ? path.back().get<std::string>()
                                                    : current[0].at("display").get<std::string>();
  Json pos = req.args.value("position", current.empty() ? Json(0) : current[0].at("position"));
  if (!pos.is_number_integer() || pos.get<std::int64_t>() < 0) fail("am.metadata.invalid_value");
  if (lookup != id) write(db, "UPDATE category_tree SET path=? WHERE path=?", {id, lookup});
  return write(db,
               "INSERT INTO category_tree(path,display,sort_order) VALUES(?,?,?) ON CONFLICT(path) DO UPDATE "
               "SET display=excluded.display,sort_order=excluded.sort_order WHERE display<>excluded.display OR "
               "sort_order<>excluded.sort_order",
               {id, display, pos}) ||
         lookup != id;
}
}  // namespace am::metadata::userdata
