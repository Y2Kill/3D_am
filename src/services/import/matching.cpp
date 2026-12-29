#include "matching.hpp"

#include <algorithm>
#include <cmath>
#include <charconv>
#include <map>
#include <set>

#include "am/services/catalog/indexer.hpp"
#include "am/services/match/lookup.hpp"
#include "detail.hpp"

namespace am::import {
namespace {
using namespace detail;
catalog::Catalog open_index(const std::filesystem::path& path, const ScanHooks& observers) {
  library::OpenOptions open;
  open.mode = library::Mode::read_only;
  catalog::IndexerHooks hooks;
  hooks.before_read = [observe = observers.on_library_asset_read](const auto& asset) -> Result<void> {
    if (observe) observe(asset);
    return {};
  };
  auto catalog = take(catalog::Catalog::open(path, open, hooks));
  auto* database = catalog.library().database(library::DatabaseKind::index);
  if (!database) throw error("am.import.library_unavailable", {}, Errc::io_error);
  const auto& info = catalog.library().database_info(library::DatabaseKind::index);
  if (info.state != library::DatabaseState::ok || info.rebuild_required.value_or(true))
    throw error("am.match.index_rebuild_required", {}, Errc::incomplete);
  return catalog;
}
MatchStamp read_stamp(catalog::Catalog& catalog, db::Connection& connection) {
  MatchStamp stamp;
  stamp.library_id = catalog.library().config().library_id;
  auto query = take(connection.prepare(
      "SELECT key,value FROM meta WHERE key IN ('index_generation','index_instance','rebuild_required')"));
  std::string version;
  bool usable = false;
  while (take(query.step()) == db::Step::row) {
    const auto key = take(query.text(0));
    if (key == "index_generation") version = take(query.text(1));
    if (key == "index_instance") stamp.index_instance = take(query.text(1));
    if (key == "rebuild_required") usable = take(query.text(1)) == "0";
  }
  const auto end = version.data() + version.size();
  const auto parsed = std::from_chars(version.data(), end, stamp.index_generation);
  if (!usable || stamp.index_instance.empty() || parsed.ec != std::errc{} || parsed.ptr != end ||
      stamp.index_generation < 0) throw error("am.match.index_rebuild_required", {}, Errc::incomplete);
  return stamp;
}
}  // namespace

Result<MatchStamp> current_match_stamp(const std::filesystem::path& path) {
  try {
    auto catalog = open_index(path, {});
    auto connection = db::Connection::borrow(catalog.library().database(library::DatabaseKind::index));
    return read_stamp(catalog, connection);
  } catch (const Error& e) {
    return e;
  } catch (...) {
    return detail::error("am.import.library_unavailable", {}, Errc::io_error);
  }
}

Result<void> match_candidates(SourceInventory& inventory, const ScanRequest& request, MatchStamp* stamp) {
  try {
    using namespace detail;
    auto options = request.matching;
    options.include_weak = true;
    options.stop = request.stop;
    options.cancelled = request.cancelled;
    take(match::validate(options));
    if (!std::isfinite(request.min_crc_overlap) || !std::isfinite(request.near_crc_overlap) ||
        request.min_crc_overlap <= 0 || request.min_crc_overlap > request.near_crc_overlap ||
        request.near_crc_overlap > 1)
      throw error("am.match.options_invalid");
    PlanJson counts = {{"sha256_input", 0}, {"sha256_file", 0}, {"name_size", 0}, {"crc32_size", 0}};
    inventory.value["scan"]["matching"] = {
      {"params", {{"min_jaccard", options.min_jaccard}, {"near_jaccard", options.near_jaccard},
        {"max_file_fanout", options.max_file_fanout}, {"min_crc_overlap", request.min_crc_overlap},
        {"near_crc_overlap", request.near_crc_overlap}, {"include_weak", true}}},
      {"fanout_skipped", counts}};
    if (!request.library) return {};
    if (request.on_progress) {
      const auto& totals = inventory.value.at("scan").at("counts");
      request.on_progress({totals.at("nodes"), totals.at("files"), ScanStage::matching, *request.library});
      if (request.stop.stop_requested() || (request.cancelled && request.cancelled()))
        throw error("am.import.cancelled", {}, Errc::cancelled);
    }
    auto catalog = open_index(*request.library, request.hooks);
    auto* database = catalog.library().database(library::DatabaseKind::index);
    auto connection = db::Connection::borrow(database);
    take(connection.exec("BEGIN"));
    struct ReadTransaction {
      db::Connection& db;
      ~ReadTransaction() { (void)db.exec("ROLLBACK"); }
    } transaction{connection};
    // The stamp and every match must describe the same SQLite snapshot.
    if (stamp) *stamp = read_stamp(catalog, connection);
    match::Service service(database);
    std::map<std::string, const PlanJson*> nodes, entries, archives;
    for (const auto& n : inventory.value["nodes"]) nodes.emplace(n.at("id"), &n);
    for (const auto& e : inventory.value["archive_entries"]) entries.emplace(e.at("id"), &e);
    for (const auto& a : inventory.value["archives"])
      archives.emplace(a.value("node", a.value("entry", a.value("volume_set", std::string{}))), &a);
    const bool confirm_loose = request.profile.uses_payload_dir();
    for (auto& c : inventory.value["candidates"]) {
      if (request.stop.stop_requested() || (request.cancelled && request.cancelled()))
        throw error("am.import.cancelled", {}, Errc::cancelled);
      match::LookupObject object;
      object.id = c.at("id");
      std::set<std::string> added;
      auto append = [&](const std::string& id, const PlanJson& n, bool archived, const std::string& decision) {
        if (!added.insert(id).second) return;
        if (n.at("kind") != "file") {
          if (n.at("status") == "unavailable") object.complete_set = false;
          return;
        }
        match::LookupEntry f;
        f.id = id;
        f.path = n.value("path", std::string{});
        f.name = n.value("name", f.path.substr(f.path.find_last_of('/') == std::string::npos ? 0 : f.path.find_last_of('/') + 1));
        if (n.contains("name_raw") && n.value("raw_encoding", std::string{}) == "posix") {
          f.name.clear();
          const auto raw = n.at("name_raw").get<std::string>();
          auto digit = [](char v) { return v <= '9' ? v - '0' : v - 'a' + 10; };
          for (std::size_t i = 0; i + 1 < raw.size(); i += 2)
            f.name += static_cast<char>((digit(raw[i]) << 4) | digit(raw[i + 1]));
        }
        f.size = n.value("size", std::string("0"));
        f.excluded = decision == "exclude" || decision == "skip";
        // Only expanded packaging is absent from the final files. A preserved
        // archive entry is useful content and its missing SHA makes the set incomplete.
        f.set_member = decision != "expand" &&
                       (archived || !n.value("detected", std::string{}).starts_with("archive."));
        if ((decision == "expand" || (!archived && n.value("detected", std::string{}).starts_with("archive."))) && !f.excluded &&
            (!archives.contains(id) || archives.at(id)->at("status") != "listed")) object.complete_set = false;
        if (n.contains("sha256")) f.sha256 = n.at("sha256").get<std::string>();
        if (n.contains("_import_asset")) {
          object.asset = n.at("_import_asset");
          f.set_member = false;
          object.complete_set = false;
        }
        const bool available = n.at("status") == "available" && !n.contains("problem");
        if (!available && !f.excluded) {
          object.complete_set = false;
          f.sha256.reset();
        }
        if (archived && available && !f.excluded && decision != "expand" && n.contains("crc32"))
          f.crc32 = n.at("crc32").get<std::string>();
        if (archived && decision == "expand") f.visual_only = true;
        if (!f.excluded && f.set_member && f.size != "0" && !f.sha256) object.complete_set = false;
        object.files.push_back(std::move(f));
      };
      for (const auto& e : c["entries"]) {
        if (e.contains("node")) append(e.at("node"), *nodes.at(e.at("node")), false, e.at("decision"));
        else if (e.contains("archive_entry"))
          append(e.at("archive_entry"), *entries.at(e.at("archive_entry")), true, e.at("decision"));
      }
      std::vector<std::string> input_nodes;
      for (const auto& input : c["inputs"]) for (const auto& source : input["objects"]) {
        if (source.contains("node")) input_nodes.push_back(source.at("node"));
        else for (const auto& v : c["volume_sets"]) if (v["id"] == source["volume_set"]) {
          if (!v.value("confirmed", false)) object.complete_set = false;
          for (const auto& member : v["members"]) input_nodes.push_back(member);
        }
      }
      for (const auto& id : input_nodes) append(id, *nodes.at(id), false, "include");
      for (const auto& limit : inventory.value["scan"]["limits_hit"])
        if (limit == "max_entries") object.complete_set = false;
      std::set<std::string> exact_inputs;
      std::string last_asset;
      auto emit = [&](std::string_view asset, PlanJson evidence) -> Result<void> {
        if (evidence.contains("node") && !nodes.contains(evidence.at("node"))) evidence.erase("node");
        if (evidence.at("method") == "sha256_input" && evidence.contains("node"))
          exact_inputs.insert(evidence.at("node"));
        if (last_asset != asset) {
          c["matches"].push_back({{"asset_id", asset}, {"evidence", PlanJson::array()}});
          last_asset = asset;
        }
        c["matches"].back()["evidence"].push_back(std::move(evidence));
        return {};
      };
      const auto statistics = take(service.find_for_object(object, options, true, [&](const auto& row) -> Result<void> {
        for (auto e : row.at("evidence")) {
          const auto method = e.at("method").template get<std::string>();
          if (method == "sha256_input" || method == "sha256_file" || method == "name_size") continue;
          e.erase("details");
          if (method == "crc32_size") {
            const auto score = e.at("score").template get<double>();
            if (score < request.min_crc_overlap) continue;
            e["kind"] = score >= request.near_crc_overlap ? "set_near_weak" : "set_overlap_weak";
          }
          if (method == "same_asset_id") e["relation"] = e.at("kind");
          take(emit(row.at("asset").at("asset").template get<std::string>(), std::move(e)));
        }
        return {};
      }, [&](std::string_view asset, const auto& e) { return emit(asset, e); }));
      for (auto it = counts.begin(); it != counts.end(); ++it)
        it.value() = it.value().get<std::uint64_t>() + statistics.at("fanout_skipped").at(it.key()).get<std::uint64_t>();
      if (!c["matches"].empty()) c["action"] = "ask";
      const auto& reasons = c.at("reasons");
      const bool boundary_ask = confirm_loose && c.at("confidence") == "low";
      if (!boundary_ask && request.skip_identical && !input_nodes.empty() &&
          std::all_of(input_nodes.begin(), input_nodes.end(), [&](const auto& id) { return exact_inputs.contains(id); }) &&
          std::find(reasons.begin(), reasons.end(), "ready_asset_exclusion_conflict") == reasons.end())
        c["action"] = "skip";
    }
    inventory.value["scan"]["matching"]["fanout_skipped"] = std::move(counts);
    return {};
  } catch (const Error& e) {
    if (e.code == Errc::cancelled && e.message_id != "am.import.cancelled")
      return detail::error("am.import.cancelled", {}, Errc::cancelled).caused_by(e);
    return e;
  }
  catch (const std::bad_alloc&) { return detail::error("am.import.out_of_memory", {}, Errc::resource_exhausted); }
  catch (...) { return detail::error("am.import.scan_failed", {}, Errc::io_error); }
}
}  // namespace am::import
