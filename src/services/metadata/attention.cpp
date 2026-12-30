#include "am/services/metadata/attention.hpp"

#include <set>

#include "am/foundation/unicode.hpp"
#include "am/foundation/uuid.hpp"
#include "userdata_access.hpp"

namespace am::metadata {
namespace {
bool valid_note(std::string_view text) {
  if (!unicode::is_valid_utf8(text) || text.find_first_of("\r\n\v\f\0", 0, 5) != text.npos ||
      text.find("\u0085") != text.npos || text.find("\u2028") != text.npos || text.find("\u2029") != text.npos)
    return false;
  // Match the default QLineEdit limit used by single-line user fields, including surrogate pairs.
  std::size_t units = 0;
  for (unsigned char c : text)
    if ((c & 0xc0) != 0x80) units += c >= 0xf0 ? 2 : 1;
  return units <= 32767;
}
}  // namespace

Result<Json> attention(catalog::Catalog& catalog, const AttentionRequest& r) {
  using namespace userdata;
  return guarded<Json>([&] {
    const bool list = r.action == "list";
    if ((!list && (r.ids.empty() || (r.action != "set" && r.action != "clear"))) ||
        (r.note && (r.action != "set" || !valid_note(*r.note))))
      fail("am.metadata.invalid_value");
    auto check = [&] {
      if (r.stop.stop_requested()) fail("am.cancelled", Errc::cancelled);
    };
    std::set<std::string> ids;
    for (const auto& id : r.ids) {
      check();
      auto uuid = Uuid::parse_canonical(id);
      if (!uuid || uuid->version() != 4 || (uuid->bytes()[8] & 0xc0) != 0x80 ||
          (!ids.insert(id).second && !list))
        fail("am.metadata.invalid_value");
    }
    auto& lib = catalog.library();
    if (!list && lib.mode() != library::Mode::read_write) fail("am.library.storage_read_only", Errc::read_only);
    const auto& idx = lib.database_info(library::DatabaseKind::index);
    if (idx.state != library::DatabaseState::ok ||
        (idx.rebuild_required.value_or(true) &&
         (lib.mode() != library::Mode::read_write || take(lib.index_requires_rebuild()))))
      fail("am.match.index_rebuild_required", Errc::incomplete);
    auto index = take(db::Connection::open_readonly(lib.root() / ".am/index.sqlite", idx.read_mode == "immutable"));
    take(index.exec("BEGIN"));
    auto lookup = take(index.prepare("SELECT 1 FROM assets WHERE asset_id=?"));
    auto present = [&](const std::string& id) {
      take(lookup.reset());
      take(lookup.bind(1, id));
      return take(lookup.step()) == db::Step::row;
    };
    Json result{{"command", "attention " + r.action}, {"library_id", lib.config().library_id}};
    auto* raw = lib.database(library::DatabaseKind::userdata);
    UserdataLock lock(raw);
    auto db = db::Connection::borrow(raw);
    if (list) {
      auto& items = result["items"] = Json::array();
      if (scalar(db, "PRAGMA user_version", {}) == "1") return result;
      auto marks = take(db.prepare("SELECT asset_id,note,created_at,updated_at FROM attention_marks ORDER BY asset_id"));
      while (take(marks.step()) == db::Step::row) {
        check();
        auto id = take(marks.text(0));
        if ((!ids.empty() && !ids.contains(id)) || !present(id)) continue;
        items.push_back({{"asset_id", id}, {"note", marks.is_null(1) ? Json(nullptr) : Json(take(marks.text(1)))},
                         {"created_at", take(marks.text(2))}, {"updated_at", take(marks.text(3))}});
      }
      return result;
    }

    auto tx = take(db::Transaction::begin(db));
    std::string sql = "DELETE FROM attention_marks WHERE asset_id=?";
    if (r.action == "set") {
      sql = "INSERT INTO attention_marks(asset_id,note,created_at,updated_at) "
            "VALUES(?,?,strftime('%Y-%m-%dT%H:%M:%fZ','now'),strftime('%Y-%m-%dT%H:%M:%fZ','now')) "
            "ON CONFLICT(asset_id) DO ";
      sql += r.note ? "UPDATE SET note=excluded.note,updated_at=excluded.updated_at "
                      "WHERE attention_marks.note IS NOT excluded.note"
                    : "NOTHING";
    }
    auto change = take(db.prepare(sql));
    std::size_t changed = 0;
    for (const auto& id : ids) {
      check();
      if (!present(id)) fail("am.repo.asset_not_found", Errc::not_found);
      take(change.reset());
      take(change.bind(1, id));
      if (r.action == "set") {
        if (!r.note || r.note->empty())
          take(change.bind_null(2));
        else
          take(change.bind(2, *r.note));
      }
      take(change.step());
      changed += sqlite3_changes(raw);
      if (r.on_progress) r.on_progress();
    }
    result["changed"] = changed;
    check();
    take(tx.commit());
    return result;
  });
}
}  // namespace am::metadata
