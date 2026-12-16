#include <algorithm>
#include <set>

#include "am/foundation/uuid.hpp"
#include "userdata_internal.hpp"

namespace am::metadata::userdata {
namespace {
Json parent(db::Connection& db, const std::string& id) {
  auto value = scalar(db, "SELECT parent_id FROM collections WHERE coll_id=?", {id});
  return value ? Json(*value) : Json(nullptr);
}
std::vector<std::string> order(db::Connection& db, const Json& owner, bool members) {
  const auto sql =
      members
          ? "SELECT asset_id FROM collection_items WHERE coll_id=? ORDER BY position IS NULL,position,added_at,asset_id"
          : "SELECT coll_id FROM collections WHERE parent_id IS ? ORDER BY sort_order,created_at,coll_id";
  auto q = statement(db, sql, {owner});
  std::vector<std::string> out;
  while (take(q.step()) == db::Step::row) out.push_back(take(q.text(0)));
  return out;
}
bool save_order(db::Connection& db, const Json& owner, bool members, const std::vector<std::string>& ids) {
  auto sql = members ? "UPDATE collection_items SET position=?1 WHERE asset_id=?2 AND coll_id=?3 AND position IS NOT ?1"
                     : "UPDATE collections SET sort_order=?1 WHERE coll_id=?2 AND parent_id IS ?3 AND sort_order<>?1";
  bool changed = false;
  auto q = statement(db, sql, {});
  for (std::size_t i = 0; i < ids.size(); ++i) {
    take(q.bind(1, static_cast<std::int64_t>(i)));
    take(q.bind(2, ids[i]));
    if (owner.is_null())
      take(q.bind_null(3));
    else
      take(q.bind(3, owner.get_ref<const std::string&>()));
    take(q.step());
    if (!changed) changed = scalar(db, "SELECT changes()", {}).value() != "0";
    take(q.reset());
  }
  return changed;
}
void check_parent(db::Connection& db, const Json& p) {
  if (!p.is_null() && (!p.is_string() || !scalar(db, "SELECT coll_id FROM collections WHERE coll_id=?", {p})))
    fail("am.metadata.value_not_found", Errc::not_found);
}
void create(db::Connection& db, const std::string& id, const std::string& name, const Json& p, std::string_view kind) {
  check_parent(db, p);
  auto ids = order(db, p, false);
  write(db,
        "INSERT INTO collections(coll_id,name,parent_id,kind,sort_order,created_at) "
        "VALUES(?,?,?,?,?,strftime('%Y-%m-%dT%H:%M:%fZ','now'))",
        {id, name, p, std::string(kind), ids.size()});
  ids.push_back(id);
  save_order(db, p, false, ids);
}
std::size_t position(const Json& args, std::size_t last) {
  if (!args.contains("position")) return last;
  const auto& v = args.at("position");
  if (!v.is_number_integer() || v.get<std::int64_t>() < 0 || v.get<std::uint64_t>() > last)
    fail("am.metadata.invalid_value");
  return v.get<std::size_t>();
}
std::vector<std::string> asset_ids(const Json& args) {
  const auto& ids = required(args, "assets");
  if (!ids.is_array()) fail("am.metadata.invalid_value");
  std::vector<std::string> out;
  std::set<std::string> seen;
  for (const auto& v : ids) {
    if (!v.is_string()) fail("am.metadata.invalid_value");
    const auto& s = v.get_ref<const std::string&>();
    auto uuid = Uuid::parse_canonical(s);
    if (!uuid || uuid->version() != 4) fail("am.metadata.invalid_value");
    if (!seen.insert(s).second) fail("am.metadata.duplicate_value");
    out.push_back(s);
  }
  return out;
}
bool members(Editor& e) {
  auto& db = e.db;
  const auto& action = e.req.action;
  if (action == "clear") return write(db, "DELETE FROM collection_items WHERE coll_id=?", {e.id});
  auto ids = order(db, e.id, true);
  auto selected = asset_ids(e.req.args);
  if (action == "order-assets") {
    std::set<std::string> before(ids.begin(), ids.end()), after(selected.begin(), selected.end());
    if (before != after) fail("am.metadata.invalid_value");
    return save_order(db, e.id, true, selected);
  }
  if (selected.empty()) fail("am.metadata.invalid_value");
  bool changed = false;
  if (action == "add-assets") {
    std::set<std::string> existing(ids.begin(), ids.end());
    for (const auto& asset : selected)
      if (!existing.contains(asset)) {
        write(db,
              "INSERT INTO collection_items(coll_id,asset_id,added_at,position) "
              "VALUES(?,?,strftime('%Y-%m-%dT%H:%M:%fZ','now'),?)",
              {e.id, asset, ids.size()});
        ids.push_back(asset);
        changed = true;
      }
  } else if (action == "remove-assets") {
    for (const auto& asset : selected)
      if (write(db, "DELETE FROM collection_items WHERE coll_id=? AND asset_id=?", {e.id, asset})) changed = true;
    if (changed) ids = order(db, e.id, true);
  } else
    fail("am.metadata.invalid_value");
  if (changed) save_order(db, e.id, true, ids);
  return changed;
}
}  // namespace

bool Editor::collection() {
  const auto& action = req.action;
  const bool favorites = id == "favorites";
  if (favorites) {
    auto favorite =
        scalar(db, "SELECT coll_id FROM collections WHERE kind='favorites' ORDER BY created_at,coll_id LIMIT 1", {});
    if (favorite)
      id = *favorite;
    else if (action == "add-assets") {
      if (asset_ids(req.args).empty()) fail("am.metadata.invalid_value");
      id = Uuid::v7().to_string();
      create(db, id, "Favorites", nullptr, "favorites");
    } else if (action == "clear" || action == "remove-assets" || action == "list") {
      if (action == "remove-assets") asset_ids(req.args);
      if (action == "list") items = Json::array();
      return false;
    } else
      fail("am.metadata.favorites_protected");
  }
  if (action == "list" && id.empty()) {
    items = rows(db,
                 "SELECT json_object('id',coll_id,'name',name,'parent',parent_id,'kind',kind,'position',sort_order) "
                 "FROM collections ORDER BY parent_id,sort_order,created_at,coll_id");
    return false;
  }
  if (action == "add") {
    if (!id.empty()) fail("am.metadata.invalid_value");
    id = Uuid::v7().to_string();
    create(db, id, required_text(req.args, "name"), req.args.value("parent", Json(nullptr)), "manual");
    return true;
  }
  auto kind = scalar(db, "SELECT kind FROM collections WHERE coll_id=?", {id});
  if (!kind) fail("am.metadata.value_not_found", Errc::not_found);
  if (action == "list") {
    items = rows(db,
                 "SELECT json_object('asset_id',asset_id,'position',position) FROM collection_items "
                 "WHERE coll_id=? ORDER BY position IS NULL,position,added_at,asset_id",
                 {id});
    return false;
  }
  if (action == "add-assets" || action == "remove-assets" || action == "order-assets" || action == "clear")
    return members(*this);
  if (*kind == "favorites") fail("am.metadata.favorites_protected");
  const auto p = parent(db, id);
  bool changed = false;
  if (action == "rename") {
    changed = write(db, "UPDATE collections SET name=?1 WHERE coll_id=?2 AND name<>?1",
                    {required_text(req.args, "name"), id});
  } else if (action == "remove") {
    if (scalar(db,
               "WITH RECURSIVE subtree(id) AS (VALUES(?) UNION SELECT c.coll_id FROM collections c "
               "JOIN subtree s ON c.parent_id=s.id) SELECT 1 FROM collections WHERE kind='favorites' "
               "AND coll_id IN subtree",
               {id}))
      fail("am.metadata.favorites_protected");
    changed = write(db, "DELETE FROM collections WHERE coll_id=?", {id});
  } else if (action == "move" || action == "order") {
    const auto target = action == "order" ? p : req.args.value("parent", Json(nullptr));
    if (action == "order" && !req.args.contains("position")) fail("am.metadata.invalid_value");
    check_parent(db, target);
    if (target != p && !target.is_null() &&
        scalar(db,
               "WITH RECURSIVE ancestors(id) AS (VALUES(?) UNION SELECT c.parent_id FROM collections c "
               "JOIN ancestors a ON c.coll_id=a.id WHERE c.parent_id IS NOT NULL) SELECT 1 FROM ancestors WHERE id=?",
               {target, id}))
      fail("am.metadata.collection_cycle");
    if (target == p && action == "move" && !req.args.contains("position")) return false;
    auto siblings = order(db, target, false);
    std::erase(siblings, id);
    const auto pos = position(req.args, siblings.size());
    siblings.insert(siblings.begin() + static_cast<std::ptrdiff_t>(pos), id);
    if (target != p) {
      write(db, "UPDATE collections SET parent_id=? WHERE coll_id=?", {target, id});
      save_order(db, p, false, order(db, p, false));
      changed = true;
    }
    return save_order(db, target, false, siblings) || changed;
  } else
    fail("am.metadata.invalid_value");
  if (changed) save_order(db, p, false, order(db, p, false));
  return changed;
}
}  // namespace am::metadata::userdata
