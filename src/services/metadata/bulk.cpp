#include <algorithm>
#include <array>
#include <set>

#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/catalog/query.hpp"
#include "bulk_internal.hpp"

namespace am::metadata {
namespace bulk {
namespace {
using Catalog = catalog::Catalog;
bool lifecycle(std::string_view a) { return a == "trash" || a == "restore" || a == "purge"; }
void valid_id(const std::string& id) {
  auto uuid = Uuid::parse_canonical(id);
  if (!uuid || uuid->version() != 4 || (uuid->bytes()[8] & 0xc0) != 0x80) fail("am.metadata.invalid_argument");
}
void validate(const Json& p) {
  static const std::set<std::string> allowed{"tag.add",
                                             "tag.remove",
                                             "tag.replace",
                                             "category.add",
                                             "category.remove",
                                             "category.replace",
                                             "meta.set",
                                             "meta.clear",
                                             "field.set",
                                             "field.clear",
                                             "field.propagate",
                                             "suggestion.confirm",
                                             "suggestion.dismiss",
                                             "suggestion.reject",
                                             "trash",
                                             "restore",
                                             "purge"};
  const auto action = required_text(p, "action");
  if (!allowed.contains(action)) fail("am.metadata.invalid_argument");
  if (p.contains("args") && p.at("args").value("field", "") == "sources") {
    if (action != "meta.set" || p.value("drop_supporting_claims", false)) fail("am.metadata.invalid_argument");
    // Validate before freezing even when the query matched no assets.
    source_operations(p.at("args"), Json::object());
  } else if (p.contains("args") && p.at("args").contains("confirm")) fail("am.metadata.invalid_argument");
  if (p.contains("args") && p.at("args").contains("by_key")) {
    const auto& args = p.at("args");
    if (!action.starts_with("tag.") || !args.at("by_key").is_boolean() ||
        (action == "tag.replace" && args.at("by_key") == true && !args.contains("to")))
      fail("am.metadata.invalid_argument");
  }
  if (p.contains("args") && p.at("args").contains("branch_to")) {
    auto valid = [](const Json& path) {
      return path.is_array() && !path.empty() && std::all_of(path.begin(), path.end(), [](const Json& part) {
        return part.is_string() && !part.get_ref<const std::string&>().empty();
      });
    };
    const auto& from = p.at("args").at("value");
    const auto& to = p.at("args").at("branch_to");
    if (action != "category.replace" || !valid(from) || !valid(to) ||
        (to.size() >= from.size() && std::equal(from.begin(), from.end(), to.begin())))
      fail("am.metadata.invalid_argument");
  }
  if (action == "purge" && !p.value("yes", false)) fail("am.cli.purge_confirmation_required");
  if (!p.at("items").is_array()) fail("am.metadata.invalid_argument");
  std::set<std::string> ids;
  for (const auto& x : p.at("items")) {
    auto id = required_text(x, "asset_id");
    valid_id(id);
    if (!ids.insert(id).second) fail("am.metadata.invalid_argument");
    if (action.starts_with("suggestion.") && !x.at("selected").is_array()) fail("am.metadata.invalid_argument");
  }
}
Json selection(Catalog& cat, const Json& p) {
  if (!p.contains("query")) return p.at("ids");
  if (p.contains("ids")) fail("am.metadata.invalid_argument");
  auto reader = take(catalog::query::Service::open(cat.library()));
  auto q = take(catalog::query::normalize(nlohmann::json(p.at("query"))));
  Json ids = Json::array();
  std::string cursor;
  do {
    auto page = take(reader.page(q, 1000, cursor));
    for (const auto& r : page.at("rows")) ids.push_back(r.at("asset_id").get<std::string>());
    if (page.at("next_cursor").is_null()) break;
    cursor = page.at("next_cursor").get<std::string>();
  } while (!cursor.empty());
  return ids;
}
Json freeze(Catalog& cat, const Json& input) {
  auto action = required_text(input, "action");
  auto args = input.value("args", Json::object());
  if (action == "field.propagate") {
    auto def = take(lookup_definition(cat, required_text(args, "field")));
    if (!def) fail("am.metadata.value_not_found", Errc::not_found);
    args["definition"] = *def;
  }
  auto ids = selection(cat, input);
  if (!ids.is_array()) fail("am.metadata.invalid_argument");
  Json items = Json::array();
  auto wanted = input.value("suggestion_ids", Json::array());
  std::set<std::int64_t> remaining;
  if (action.starts_with("suggestion.")) {
    if (input.value("all", false) != wanted.empty()) fail("am.metadata.invalid_argument");
    for (auto& id : wanted)
      if (!id.is_number_integer() || !remaining.insert(id.get<std::int64_t>()).second)
        fail("am.metadata.invalid_argument");
  }
  std::set<std::string> seen;
  for (const auto& id : ids) {
    auto asset = id.get<std::string>();
    valid_id(asset);
    if (!seen.insert(asset).second) fail("am.metadata.invalid_argument");
    Json item = {{"asset_id", asset}};
    if (action.starts_with("suggestion.")) {
      Json selected = Json::array();
      for (auto& s : select(cat, asset)) {
        if (wanted.empty()) {
          if (s.at("state") != "open") continue;
        } else if (!remaining.erase(s.at("id").get<std::int64_t>()))
          continue;
        selected.push_back(s);
      }
      if (ids.size() == 1)
        for (auto n : remaining) selected.push_back({{"id", n}});
      if (selected.empty()) continue;
      item["selected"] = std::move(selected);
    }
    items.push_back(std::move(item));
  }
  if (ids.size() != 1 && !remaining.empty()) fail("am.suggestion.not_found", Errc::not_found);
  Json p = {{"action", action},
            {"args", args},
            {"items", items},
            {"yes", input.value("yes", false)},
            {"drop_supporting_claims", input.value("drop_supporting_claims", false)}};
  validate(p);
  return p;
}
std::uint64_t recorded(Catalog& cat, const repository::AssetRef& ref, const Json& pending) {
  auto snap = cat.library().assets().snapshot(ref, true);
  if (!snap) return 0;
  for (const auto& e : snap->manifest().known().at("history").at("entries"))
    if (e.at("operation_id") == pending.at("op_id")) return e.at("revision").get<std::uint64_t>();
  return 0;
}
bool already_done(Catalog& cat, const repository::AssetRef& ref, const std::string& action) {
  const auto& root = cat.library().root();
  const auto name = ref.asset_id + ".zip";
  std::error_code ec;
  auto exists = [&](const auto& path) {
    bool found = std::filesystem::exists(paths::native(path), ec);
    if (ec) fail("am.metadata.ambiguous", Errc::locked);
    return found;
  };
  bool active = exists(root / "assets" / ref.asset_id.substr(34) / name), trashed = exists(root / "trash" / name);
  if ((active && trashed) || (!active && !trashed && action != "purge") || (action == "purge" && active))
    fail("am.metadata.ambiguous", Errc::locked);
  return action == "purge" ? !trashed : action == "trash" ? trashed : active;
}
Json new_pending(const Json& item) {
  Json decisions = Json::array();
  if (item.contains("selected"))
    for (size_t k = 0; k < item.at("selected").size(); ++k) decisions.push_back(Uuid::v7().to_string());
  return {{"op_id", Uuid::v4().to_string()}, {"decisions", decisions}};
}
Request asset_request(const Json& params, const std::string& id, const Json& pending, std::stop_token stop,
                      unsigned slots) {
  const auto action = required_text(params, "action");
  const auto dot = action.find('.');
  return {action.substr(0, dot), action.substr(dot + 1), id, params.at("args"), {}, {},
          params.value("drop_supporting_claims", false), pending.at("op_id").get<std::string>(), stop, slots};
}

class Handler final : public jobs::JobHandler {
  Catalog& cat;
  BulkHook hook;
  BulkObserver observer;

 public:
  Handler(Catalog& c, BulkHook h, BulkObserver o) : cat(c), hook(std::move(h)), observer(std::move(o)) {}
  jobs::JobOutcome run(jobs::JobContext& ctx) override {
    try {
      auto p = Json::parse(ctx.record().params_json);
      validate(p);
      auto action = required_text(p, "action");
      const auto& items = p.at("items");
      Json cp = {{"next", 0}, {"rows", Json::array()}, {"total", items.size()}};
      if (ctx.record().result_json) cp = Json::parse(*ctx.record().result_json).at("checkpoint");
      auto save = [&] { take(ctx.checkpoint(Json{{"checkpoint", cp}}.dump())); };
      for (auto n = cp.at("next").get<size_t>(); n < items.size(); ++n) {
        if (ctx.stop().stop_requested()) return jobs::JobOutcome::interrupted();
        const auto& item = items.at(n);
        auto id = required_text(item, "asset_id");
        repository::AssetRef ref{cat.library().config().library_id, id};
        auto event = [&](std::string_view e) {
          if (hook) hook(e, n);
        };
        BulkStep step{id, n, items.size(), ctx.stop()};
        if (observer) { step.job = ctx.record().job_id; observer(step); }
        event("starting");
        if (ctx.stop().stop_requested()) return jobs::JobOutcome::interrupted();
        bool resume = cp.contains("pending");
        // The pending UUID must be durable before the first write. Progress
        // events may be throttled and cannot be used to identify a commit.
        if (!resume) {
          cp["pending"] = new_pending(item);
          save();
        }
        auto& pending = cp.at("pending");
        auto recovered = resume && !lifecycle(action) ? recorded(cat, ref, pending) : 0;
        auto committed = [&] { event("committed"); };
        // Lease before acquiring the asset lock. Recovery and local-only
        // actions do not need a ZIP verifier.
        std::optional<jobs::Lease> lease;
        if (!recovered && !pending.contains("post_commit") && !lifecycle(action) && action != "suggestion.dismiss") {
          const std::array resources{jobs::ResourceRequest{jobs::ResourceKind::cpu,{},true}};
          event("acquiring");
          lease.emplace(take(ctx.acquire(resources)));
          event("acquired");
          if (ctx.stop().stop_requested()) return jobs::JobOutcome::interrupted();
        }
        const auto slots = lease ? lease->cpu_slots() : 1u;
        Json batch = Json::array();
        if (action.starts_with("suggestion.")) {
          batch = apply_selected(cat, p, item, pending, save, committed, recovered, ctx.stop(), slots);
        } else {
          Json r = row(id);
          if (lifecycle(action)) {
            if (resume && already_done(cat, ref, action)) {
              r["outcome"] = "changed";
            } else {
              auto moved = action == "trash" ? cat.trash(ref) : action == "restore" ? cat.restore(ref) : cat.purge(ref);
              if (!moved)
                problem(r, moved.error().message_id);
              else {
                r["outcome"] = "changed";
                for (const auto& w : moved->warnings) warn(r, w.message_id);
                committed();
              }
            }
          } else if (recovered) {
            r["outcome"] = "changed";
            r["revision"] = recovered;
          } else {
            auto req = asset_request(p, id, pending, ctx.stop(), slots);
            Service editor(cat);
            auto edit = [&]() -> Result<Json> {
              if (!hook) return editor.execute(req);
              auto snap = cat.library().assets().snapshot(ref, true);
              if (!snap) return snap.error();
              event("snapshot");
              return editor.edit_snapshot(req, std::move(*snap));
            }();
            if (!edit && edit.error().code == Errc::cancelled && ctx.stop().stop_requested())
              return jobs::JobOutcome::interrupted();
            if (!edit)
              problem(r, edit.error().message_id);
            else {
              if (!edit->at("no_op").get<bool>()) {
                r["outcome"] = "changed";
                committed();
              }
              r["revision"] = edit->at("revision");
              r["warnings"] = edit->at("warnings");
            }
          }
          batch.push_back(r);
        }
        if (recovered) {
          auto db = db::Connection::borrow(cat.library().database(library::DatabaseKind::state));
          auto check = guard<bool>([&] {
            return scalar(db, "SELECT 1 FROM op_log WHERE asset_id=? AND json_extract(detail,'$.op_id')=? LIMIT 1",
                          {id, pending.at("op_id")})
                .has_value();
          });
          if (!check || !*check)
            for (auto& r : batch)
              if (r.at("outcome") == "changed") warn(r, "metadata.op_log_failed");
        }
        for (auto& r : batch) {
          if (observer && r.at("outcome") == "changed") {
            step.purged = action == "purge";
            if (r.contains("revision")) step.revision = r.at("revision").get<std::uint64_t>();
          }
          cp.at("rows").push_back(std::move(r));
        }
        cp.erase("pending");
        cp["next"] = n + 1;
        save();
        step.completed = true;
        if (observer) observer(step);
        ctx.report({n + 1, items.size(), "assets", action});
        event("checkpoint");
      }
      bool partial = false;
      for (const auto& r : cp.at("rows"))
        if (r.at("outcome") != "changed" && r.at("outcome") != "no_op") partial = true;
      cp["outcome"] = partial ? "completed_with_errors" : "completed";
      cp["exit_code"] = partial ? 3 : 0;
      return jobs::JobOutcome::success(cp.dump());
    } catch (const Error& e) {
      if (e.code == Errc::cancelled && ctx.stop().stop_requested()) return jobs::JobOutcome::interrupted();
      return jobs::JobOutcome::failure(e);
    } catch (const std::bad_alloc&) {
      return jobs::JobOutcome::failure(
          Error::make(Errc::resource_exhausted, "Bulk allocation failed").id("am.db.out_of_memory"));
    } catch (const std::exception& e) {
      return jobs::JobOutcome::failure(
          Error::make(Errc::invalid_argument, "Invalid job parameters", e.what()).id("am.metadata.invalid_argument"));
    }
  }
};
}  // namespace
}  // namespace bulk
Result<contracts::JobSpec> prepare_bulk(catalog::Catalog& c, Json p) {
  return bulk::guard<contracts::JobSpec>([&] {
    contracts::JobSpec spec;
    spec.type = "metadata.bulk";
    spec.params_json = bulk::freeze(c, p).dump();
    return spec;
  });
}
Result<Json> plan_bulk(catalog::Catalog& cat, Json input, std::stop_token stop) {
  using namespace bulk;
  return guard<Json>([&] {
    const bool window = input.erase("window_preview") != 0;
    auto spec = take(prepare_bulk(cat, std::move(input)));
    auto params = Json::parse(spec.params_json);
    const auto action = required_text(params, "action");
    if (lifecycle(action)) fail("am.metadata.invalid_argument");
    const auto& library = cat.library().config().library_id;
    Json summary{{"format", "am-metadata-bulk-plan"}, {"version", 1}, {"library_id", library}, {"type", "summary"},
                 {"count", params.at("items").size()}, {"change", 0}, {"no_op", 0}, {"skipped", 0}, {"error", 0}};
    Json lines = Json::array();
    for (const auto& item : params.at("items")) {
      if (stop.stop_requested()) fail("am.cancelled", Errc::cancelled);
      auto id = required_text(item, "asset_id");
      auto pending = new_pending(item);
      Json decisions = Json::array(), values = Json::array();
      std::set<std::string> fields;
      if (action.starts_with("suggestion.")) {
        decisions = apply_selected(cat, params, item, pending, {}, {}, 0, stop, 1, true, window ? &values : nullptr);
        for (size_t i = 0; i < decisions.size(); ++i) {
          if (decisions[i].at("outcome") != "changed") continue;
          auto target = Json::parse(required_text(item.at("selected")[i], "target_json"), nullptr, false);
          fields.insert(target.is_object() ? target.value("field", target.value("field_id", "suggestions")) : "suggestions");
        }
      } else {
        auto req = asset_request(params, id, pending, stop, 1);
        auto edit = run_edit(cat, req, {}, nullptr, true);
        auto r = row(id);
        if (!edit) problem(r, edit.error().message_id);
        else if (!edit->at("no_op").get<bool>()) {
          r["outcome"] = "changed";
          if (window) values = std::move(edit->at("values"));
          fields.insert(req.group == "tag" ? "tags" : req.group == "category" ? "categories" :
                        required_text(req.args, "field"));
        }
        decisions.push_back(std::move(r));
      }
      if (stop.stop_requested()) fail("am.cancelled", Errc::cancelled);
      Json line{{"format", "am-metadata-bulk-plan"}, {"version", 1}, {"library_id", library},
                {"type", "asset"}, {"asset_id", id}, {"fields", fields}};
      std::string outcome = fields.empty() ? "no_op" : "change";
      for (const auto& r : decisions) {
        if (!r.contains("message_id")) continue;
        // A read-only handle is fine. A newer format is a content error.
        const bool skipped = r.at("outcome") == "skipped" && r.at("message_id") != "am.repo.write_unsupported_version";
        if (skipped && outcome == "error") continue;
        outcome = skipped ? "skipped" : "error";
        line["message_id"] = r.at("message_id");
      }
      if (window) {
        if (values.empty() && outcome == "change") values.push_back({{"action", action}});
        line["values"] = std::move(values);
      }
      line["outcome"] = outcome;
      summary[outcome] = summary.at(outcome).get<size_t>() + 1;
      lines.push_back(std::move(line));
    }
    lines.push_back(std::move(summary));
    return lines;
  });
}
Result<void> validate_bulk(const contracts::JobSpec& spec) {
  return bulk::guard<void>([&]() -> Result<void> {
    bulk::validate(Json::parse(spec.params_json));
    return {};
  });
}
Result<void> register_bulk(jobs::HandlerRegistry& reg, catalog::Catalog& cat, BulkHook hook, BulkObserver observer) {
  return reg.add("metadata.bulk", [&cat, hook, observer](const auto&) {
    return std::make_unique<bulk::Handler>(cat, hook, observer);
  });
}
}  // namespace am::metadata
