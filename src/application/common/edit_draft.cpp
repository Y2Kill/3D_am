#include "am/application/edit_draft.hpp"
#include "am/application/window_owner.hpp"
#include "am/foundation/uuid.hpp"
#include "am/foundation/tag_key.hpp"
#include "am/storage/db/sqlite.hpp"

#include <algorithm>

namespace am::application {
namespace {
using metadata::Json;
using metadata::Request;
template<class T> T take(Result<T> r) {
  if (!r) throw r.error();
  return std::move(r).value();
}
void take(Result<void> r) {
  if (!r) throw r.error();
}

template<class T, class F> Result<T> guarded(F f) {
  try {
    return f();
  } catch (const Error& e) {
    return e;
  } catch (const std::exception& e) {
    return Error::make(Errc::invalid_argument, e.what()).id("am.metadata.invalid_argument");
  }
}

bool same_target(const Request& a, const Request& b) {
  if (a.group != b.group) return false;
  if (a.group == "cover") return true;
  if (a.group == "suggestion") return a.args.at("snapshot").at("id") == b.args.at("snapshot").at("id");
  if (a.group == "tag" && a.args.value("by_key", false) && b.args.value("by_key", false))
    return take(unicode::tag_search_key(a.args.at("value").get_ref<const std::string&>())) ==
           take(unicode::tag_search_key(b.args.at("value").get_ref<const std::string&>()));
  const auto* key = a.group == "tag" || a.group == "category" ? "value" : "field";
  return a.args.at(key) == b.args.at(key);
}

db::Connection open_store(const std::filesystem::path& file) {
  auto db = take(db::Connection::open(file));
  auto mode = take(db.prepare("PRAGMA journal_mode=WAL"));
  if (take(mode.step()) != db::Step::row || take(mode.text(0)) != "wal")
    throw Error::make(Errc::io_error, "Cannot enable WAL").id("am.db.error");
  take(mode.step());
  take(db.exec("PRAGMA synchronous=FULL"));
  take(db.exec("CREATE TABLE IF NOT EXISTS drafts("
               "library_id TEXT NOT NULL, asset_id TEXT NOT NULL, revision INTEGER NOT NULL,"
               "manifest_sha256 TEXT NOT NULL, base TEXT NOT NULL, actions TEXT NOT NULL,"
               "modified TEXT NOT NULL, PRIMARY KEY(library_id,asset_id))"));
  return db;
}
}  // namespace

Result<Json> projected(const EditDraft& draft) {
  return guarded<Json>([&] {
    auto state = draft.base;
    for (const auto& action : draft.batch.actions) take(metadata::project(state, action));
    return state;
  });
}

namespace {
void fold_source(EditDraft& draft, Request action, size_t frozen) {
  if (action.action == "add" && !action.args.contains("source_id"))
    action.args["source_id"] = Uuid::v4().to_string();
  auto state = take(projected(draft));
  if (!take(metadata::project(state, action))) return;
  auto& actions = draft.batch.actions;
  for (size_t i = actions.size(); i > frozen; --i) {
    auto& old = actions[i - 1];
    if (old.group != "source") continue;
    // Keep order across other sources: each step may free a previously occupied triple.
    if (old.args.at("source_id") != action.args.at("source_id")) break;
    if (action.action == "remove") {
      if (old.action == "add") actions.erase(actions.begin() + static_cast<std::ptrdiff_t>(i - 1));
      else old = std::move(action);
      return;
    }
    if (action.action == "set" && (old.action == "add" || old.action == "set")) {
      old.args.update(action.args);
      if (old.action == "set") {
        auto merged = std::move(old);
        actions.erase(actions.begin() + static_cast<std::ptrdiff_t>(i - 1));
        auto base = take(projected(draft));
        if (take(metadata::project(base, merged))) actions.push_back(std::move(merged));
      }
      return;
    }
    break;
  }
  actions.push_back(std::move(action));
}
}  // namespace

Result<EditDraft> fold(EditDraft draft, const Request& action, size_t frozen) {
  return guarded<EditDraft>([&] {
    auto& actions = draft.batch.actions;
    if (action.id != draft.batch.id || frozen > actions.size())
      throw Error::make(Errc::invalid_argument, "Draft mismatch").id("am.metadata.invalid_argument");
    if (action.group == "source") {
      fold_source(draft, action, frozen);
    } else if (action.action != "replace") {
      // Never simplify across a replacement of this list or a submitted prefix.
      for (auto i = actions.size(); i > frozen; --i) {
        const auto& old = actions[i - 1];
        if (old.group == action.group && old.action == "replace") break;
        if (same_target(old, action)) {
          // A second Add preserves the first spelling. Removing and adding
          // a different spelling is an intentional change, even for one key.
          if (action.group == "tag" && action.action == "add" && action.args.value("by_key", false) &&
              (old.action == "add" || (old.action == "remove" && old.args.at("value") != action.args.at("value"))))
            break;
          actions.erase(actions.begin() + static_cast<std::ptrdiff_t>(i - 1));
          break;
        }
      }
    }
    if (action.group != "source") {
      auto state = take(projected(draft));
      if (take(metadata::project(state, action)) || action.action == "replace") actions.push_back(action);
    }
    // Each mutable suffix gets a fresh identity. The submitted prefix
    // retains its ID until ZIP and local decisions have both succeeded.
    std::optional<std::string> op;
    for (size_t i = frozen; i < actions.size(); ++i) {
      if (actions[i].group != "suggestion") continue;
      if (!op) op = Uuid::v4().to_string();
      actions[i].op_id = op;
    }
    return std::move(draft);
  });
}

Result<void> DraftStore::save(const EditDraft& draft) const {
  return guarded<void>([&]() -> Result<void> {
    const auto& batch = draft.batch;
    auto db = open_store(path_);
    auto tx = take(db::Transaction::begin(db));
    auto stmt = take(db.prepare(batch.actions.empty() ?
        "DELETE FROM drafts WHERE library_id=? AND asset_id=?" :
        "INSERT OR REPLACE INTO drafts(library_id,asset_id,revision,manifest_sha256,base,actions,modified)"
        " VALUES(?,?,?,?,?,?,strftime('%Y-%m-%dT%H:%M:%fZ','now'))"));
    take(stmt.bind(1, library_));
    take(stmt.bind(2, batch.id));
    if (!batch.actions.empty()) {
      Json actions = Json::array();
      for (const auto& a : batch.actions)
        actions.push_back({{"group", a.group}, {"action", a.action}, {"args", a.args},
                           {"drop_supporting_claims", a.drop_supporting_claims}, {"op", a.op_id.value_or("")}});
      if (draft.submitted) actions.front()["submitted"] = draft.submitted;
      take(stmt.bind(3, static_cast<std::int64_t>(batch.revision)));
      take(stmt.bind(4, batch.manifest_sha256));
      take(stmt.bind(5, draft.base.dump()));
      take(stmt.bind(6, actions.dump()));
    }
    take(stmt.step());
    return tx.commit();
  });
}

Result<std::vector<EditDraft>> DraftStore::load() const {
  return guarded<std::vector<EditDraft>>([&] {
    std::vector<EditDraft> rows;
    if (!std::filesystem::exists(path_)) return rows;
    auto db = take(db::Connection::open(path_, true));
    auto stmt = take(db.prepare("SELECT asset_id,revision,manifest_sha256,base,actions FROM drafts "
                                "WHERE library_id=? ORDER BY modified,rowid"));
    take(stmt.bind(1, library_));
    while (take(stmt.step()) == db::Step::row) {
      auto& draft = rows.emplace_back();
      auto& batch = draft.batch;
      batch.id = take(stmt.text(0));
      batch.revision = static_cast<std::uint64_t>(stmt.integer(1));
      batch.manifest_sha256 = take(stmt.text(2));
      draft.base = Json::parse(take(stmt.text(3)));
      const auto actions = Json::parse(take(stmt.text(4)));
      draft.submitted = actions.front().value("submitted", size_t{});
      if (draft.submitted > actions.size())
        throw Error::make(Errc::invalid_argument, "Invalid draft prefix").id("am.metadata.invalid_argument");
      for (const auto& a : actions) {
        batch.actions.push_back({a.at("group").get<std::string>(), a.at("action").get<std::string>(), batch.id,
                                 a.at("args"), {}, {}, a.at("drop_supporting_claims").get<bool>()});
        if (auto op = a.value("op", ""); !op.empty()) batch.actions.back().op_id = op;
      }
      take(projected(draft));
    }
    return rows;
  });
}

Result<void> write_draft(WindowOwner& owner, const metadata::Batch& batch,
                         std::vector<metadata::Outcome>& outcomes, EditDraft& current) {
  return owner.write([&](catalog::Catalog& catalog) -> Result<void> {
    auto& lib = catalog.library();
    auto result = metadata::Service(catalog).apply(batch, outcomes);
    auto snap = lib.assets().snapshot({owner.library_id(), batch.id}, true);
    if (snap) {
      const auto& doc = snap->manifest().known();
      current.batch = {batch.id, snap->revision(), snap->base().manifest_sha256, {}};
      if (!result) {
        for (const auto& r : batch.actions) {
          if (r.group != "suggestion" || !r.op_id) continue;
          for (const auto& entry : doc.at("history").at("entries"))
            if (entry.at("operation_id") == *r.op_id) current.submitted = batch.actions.size();
          break;
        }
      }
      current.base["zip_bytes"] = snap->base().size;
      current.base["metadata"] = doc.at("asset").value("metadata", Json::object());
      // Conflict summaries compare this projection with the original draft.
      // Unrelated drafts do not carry origin and must not expose source IDs.
      if (std::any_of(batch.actions.begin(), batch.actions.end(), [](const auto& r) { return r.group == "source"; }))
        current.base["origin"] = doc.value("origin", Json::object());
      else
        current.base.erase("origin");
      if (doc.contains("previews")) {
        const auto& previews = doc.at("previews");
        for (const auto& item : previews.at("items"))
          if (item.at("id") == previews.value("primary_id", "")) current.base["primary_preview"] = item.at("file_id");
      }
    }
    if (!result) return result.error();
    if (!snap) return snap.error();
    return {};
  });
}
}  // namespace am::application
