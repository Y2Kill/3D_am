#include "am/services/match/match.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <map>
#include <numeric>

#include "am/services/match/image_features.hpp"

namespace am::match {
namespace {
template <class T>
T take(Result<T> r) {
  if (!r) throw r.error();
  return std::move(*r);
}
void take(Result<void> r) {
  if (!r) throw r.error();
}
Error failure(Errc code, std::string id) { return Error::make(code, "Matching operation failed").id(std::move(id)); }
void cancel(const Options& o) {
  if (o.stop.stop_requested() || (o.cancelled && o.cancelled()))
    throw failure(Errc::cancelled, "am.match.cancelled");
}
template <class T, class F>
Result<T> guard(F&& f) {
  try {
    return f();
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return failure(Errc::resource_exhausted, "am.db.out_of_memory");
  } catch (...) {
    return failure(Errc::internal, "am.internal");
  }
}
const std::string eligible = "a.in_trash=0 AND a.health IN ('ok','warn')";
const std::string useful = "f.size<>'0' AND f.origin_kind IN ('imported','user_added')";
std::string add_decimal(std::string a, const std::string& b) {
  std::string out;
  std::size_t i = a.size(), j = b.size();
  unsigned carry = 0;
  while (i || j || carry) {
    unsigned n = carry;
    if (i) n += static_cast<unsigned>(a[--i] - '0');
    if (j) n += static_cast<unsigned>(b[--j] - '0');
    out += static_cast<char>('0' + n % 10);
    carry = n / 10;
  }
  std::reverse(out.begin(), out.end());
  return out;
}
struct Asset {
  std::string id;
  std::int64_t revision;
  std::optional<std::string> set_hash;
};
struct Engine {
  db::Connection db;
  VisualQueries visual;
  std::optional<db::Statement> source_images;
  const Options& options;
  std::vector<Asset> assets;
  std::map<std::string, std::size_t> positions;
  std::map<std::string, std::set<std::string>> banned;
  // Asset positions are in canonical ID order. Only participating vertices need a component.
  std::vector<std::size_t> parent;
  std::vector<std::pair<std::size_t, std::size_t>> edges;
  bool local = false;
  Json excluded{{"trash", 0}, {"missing", 0}, {"corrupt", 0}, {"unsupported", 0}};
  std::uint64_t pair_count = 0;
  Engine(sqlite3* raw, const Options& o, const std::array<std::string, 2>* selected = nullptr)
      : db(db::Connection::borrow(raw)), visual(raw), options(o), local(selected != nullptr) {
    if (!raw) throw failure(Errc::invalid_argument, "am.match.index_rebuild_required");
    take(validate(o));
    const std::string where = local ? " WHERE asset_id IN (?,?)" : "";
    auto q = take(
        db.prepare("SELECT asset_id,revision,set_sha256,in_trash,health FROM assets" + where + " ORDER BY asset_id"));
    if (selected) {
      take(q.bind(1, (*selected)[0]));
      take(q.bind(2, (*selected)[1]));
    }
    while (take(q.step()) == db::Step::row) {
      cancel(o);
      auto health = take(q.text(4));
      if (q.integer(3))
        excluded["trash"] = excluded["trash"].get<std::uint64_t>() + 1;
      else if (health != "ok" && health != "warn") {
        if (excluded.contains(health)) excluded[health] = excluded[health].get<std::uint64_t>() + 1;
      } else {
        Asset a{take(q.text(0)), q.integer(1), {}};
        if (!q.is_null(2)) a.set_hash = take(q.text(2));
        positions[a.id] = assets.size();
        assets.push_back(std::move(a));
      }
    }
    if (local) return;
    count_fanout("sha256_file", "SELECT f.sha256 AS k FROM files f JOIN assets a USING(asset_id) WHERE " + eligible +
                                    " AND " + useful);
    count_fanout("sha256_input", "SELECT f.sha256 AS k FROM input_objects f JOIN assets a USING(asset_id) WHERE " +
                                     eligible + " AND f.size<>'0' AND f.sha256 IS NOT NULL");
    count_fanout("name_size", names());
    if (o.include_weak)
      count_fanout("crc32_size",
                   "SELECT f.crc32||char(0)||f.size AS k FROM input_entries f JOIN assets a USING(asset_id) WHERE " +
                       eligible +
                       " AND f.size<>'0' AND f.crc32 IS NOT NULL AND f.entry_kind='file' AND f.result IN "
                       "('included','included_renamed')");
  }
  std::string names() const {
    return "SELECT f.name_key||char(0)||f.size AS k FROM files f JOIN assets a USING(asset_id) WHERE " + eligible +
           " AND " + useful +
           " UNION ALL SELECT f.name_key||char(0)||f.size AS k FROM input_objects f JOIN assets a USING(asset_id) "
           "WHERE " +
           eligible + " AND f.size<>'0'";
  }
  void count_fanout(const std::string& method, std::string keys) {
    // Count owners, not file copies. SQLite performs the grouping; retain only suppressed keys.
    // Project the owner through both branches of the name union.
    std::string token = " AS k FROM";
    std::size_t at = 0;
    while ((at = keys.find(token, at)) != std::string::npos) {
      keys.replace(at, token.size(), " AS k,f.asset_id AS owner FROM");
      at += std::string_view(" AS k,f.asset_id AS owner FROM").size();
    }
    auto q = take(db.prepare("SELECT k FROM (" + keys + ") GROUP BY k HAVING count(DISTINCT owner)>?"));
    take(q.bind(1, static_cast<std::int64_t>(options.max_file_fanout)));
    while (take(q.step()) == db::Step::row) {
      cancel(options);
      banned[method].insert(take(q.text(0)));
    }
  }
  std::vector<std::string> strings(std::string sql, const std::vector<std::string>& parameters) {
    auto q = take(db.prepare(sql));
    int p = 0;
    for (const auto& v : parameters) take(q.bind(++p, v));
    std::vector<std::string> out;
    while (take(q.step()) == db::Step::row) {
      cancel(options);
      out.push_back(take(q.text(0)));
    }
    return out;
  }
  std::size_t root(std::size_t id) {
    while (parent[id] != id) {
      parent[id] = parent[parent[id]];
      id = parent[id];
    }
    return id;
  }
  void connect(const std::string& a, const std::string& b) {
    if (parent.empty()) {
      parent.resize(assets.size());
      std::iota(parent.begin(), parent.end(), std::size_t{0});
    }
    const auto i = positions.at(a), j = positions.at(b);
    const auto x = root(i), y = root(j);
    parent[std::max(x, y)] = std::min(x, y);
    edges.emplace_back(i, j);
  }
  // The owner queries already deduplicate by asset. Count only the source's keys
  // for a manual decision, but apply exactly the same library-wide fanout rule.
  std::string owners(std::string sql) const {
    if (!local) return sql;
    return "SELECT * FROM (SELECT *,count(*) OVER () AS owners FROM (" + sql +
           ")) WHERE owners <= " + std::to_string(options.max_file_fanout);
  }
  struct Pair {
    std::map<std::string, Json> evidence;
  };
  std::map<std::string, Pair> pairs(const Asset& source, bool all_neighbors) {
    std::map<std::string, Pair> out;
    auto accept = [&](const std::string& b) {
      return b != source.id && positions.contains(b) && (all_neighbors || b > source.id);
    };
    auto evidence = [&](const std::string& b, const std::string& method, const std::string& kind, bool exact) -> Json& {
      auto& e = out[b].evidence[method];
      if (e.is_null()) e = {{"method", method}, {"kind", kind}, {"exact", exact}, {"details", Json::object()}};
      return e;
    };
    // Current file evidence: one count per digest, full multiplicity, bounded examples.
    auto hashes = take(db.prepare("SELECT sha256,count(*),MIN(size) FROM files f WHERE asset_id=? AND " + useful +
                                  " GROUP BY sha256 ORDER BY sha256"));
    take(hashes.bind(1, source.id));
    while (take(hashes.step()) == db::Step::row) {
      cancel(options);
      const auto hash = take(hashes.text(0));
      if (banned["sha256_file"].contains(hash)) continue;
      auto peers = take(db.prepare(
          owners("SELECT f.asset_id,count(*) FROM files f JOIN assets a USING(asset_id) WHERE f.sha256=? AND " +
                 eligible + " AND " + useful + " GROUP BY f.asset_id ORDER BY f.asset_id")));
      take(peers.bind(1, hash));
      while (take(peers.step()) == db::Step::row) {
        const auto b = take(peers.text(0));
        if (!accept(b)) continue;
        auto& d = evidence(b, "sha256_file", "same_file", true)["details"];
        if (d.empty()) d = {{"shared_files", 0}, {"shared_bytes", "0"}, {"file_pairs", 0}, {"files", Json::array()}};
        d["shared_files"] = d["shared_files"].get<std::uint64_t>() + 1;
        d["shared_bytes"] = add_decimal(d["shared_bytes"].get<std::string>(), take(hashes.text(2)));
        const auto na = static_cast<std::uint64_t>(hashes.integer(1)),
                   nb = static_cast<std::uint64_t>(peers.integer(1));
        const auto old = d["file_pairs"].get<std::uint64_t>();
        if (nb && na > (UINT64_MAX - old) / nb) throw failure(Errc::resource_exhausted, "am.match.count_overflow");
        d["file_pairs"] = old + na * nb;
        if (d["files"].size() < 20) {
          auto aa = strings(
              "SELECT file_id FROM files f WHERE asset_id=? AND sha256=? AND " + useful + " ORDER BY file_id LIMIT 20",
              {source.id, hash});
          auto bb = strings(
              "SELECT file_id FROM files f WHERE asset_id=? AND sha256=? AND " + useful + " ORDER BY file_id LIMIT 20",
              {b, hash});
          if (source.id > b) std::swap(aa, bb);
          for (const auto& x : aa)
            for (const auto& y : bb)
              if (d["files"].size() < 20) d["files"].push_back({{"a_ref", x}, {"b_ref", y}});
        }
      }
    }
    // Historical input hashes and weak keys use indexed lookups, with one evidence per method.
    auto weak = [&](const std::string& method, std::string source_sql, std::string peer_sql, bool composite) {
      auto q = take(db.prepare(source_sql));
      take(q.bind(1, source.id));
      while (take(q.step()) == db::Step::row) {
        cancel(options);
        const auto key = take(q.text(0));
        const auto size = composite ? take(q.text(1)) : std::string{};
        if (banned[method].contains(composite ? key + '\0' + size : key)) continue;
        auto p = take(db.prepare(owners(peer_sql)));
        take(p.bind(1, key));
        if (composite) {
          take(p.bind(2, static_cast<std::int64_t>(size.size())));
          take(p.bind(3, size));
        }
        while (take(p.step()) == db::Step::row) {
          const auto b = take(p.text(0));
          if (!accept(b)) continue;
          auto& e = evidence(b, method, method == "sha256_input" ? "same_input" : method, method == "sha256_input");
          auto& d = e["details"];
          d["matched_keys"] = d.value("matched_keys", std::uint64_t{}) + 1;
          if (method == "sha256_input") {
            auto archive =
                take(db.prepare("SELECT 1 FROM input_objects WHERE asset_id IN (?1,?2) AND sha256=?3 AND size<>'0' AND "
                                "kind IN ('archive','multivolume_archive') LIMIT 1"));
            take(archive.bind(1, source.id));
            take(archive.bind(2, b));
            take(archive.bind(3, key));
            e["_asset_level"] = e.value("_asset_level", false) || take(archive.step()) == db::Step::row;
          }
        }
      }
    };
    weak("sha256_input",
         "SELECT DISTINCT sha256 FROM input_objects WHERE asset_id=? AND size<>'0' AND sha256 IS NOT NULL",
         "SELECT DISTINCT f.asset_id FROM input_objects f JOIN assets a USING(asset_id) WHERE f.sha256=? AND "
         "f.size<>'0' AND " +
             eligible,
         false);
    const auto file_names = "SELECT name_key,size FROM files f WHERE asset_id=?1 AND " + useful;
    const auto object_names = "SELECT name_key,size FROM input_objects WHERE asset_id=?1 AND size<>'0'";
    weak("name_size", file_names + " UNION " + object_names,
         "SELECT f.asset_id FROM files f JOIN assets a USING(asset_id) WHERE f.name_key=?1 AND length(f.size)=?2 AND "
         "f.size=?3 AND " +
             useful + " AND " + eligible +
             " UNION SELECT f.asset_id FROM input_objects f JOIN assets a USING(asset_id) WHERE f.name_key=?1 AND "
             "length(f.size)=?2 AND f.size=?3 AND f.size<>'0' AND " +
             eligible,
         true);
    if (options.include_weak)
      weak("crc32_size",
           "SELECT DISTINCT crc32,size FROM input_entries WHERE asset_id=? AND size<>'0' AND crc32 IS NOT NULL AND "
           "entry_kind='file' AND result IN ('included','included_renamed')",
           "SELECT DISTINCT f.asset_id FROM input_entries f JOIN assets a USING(asset_id) WHERE f.crc32=?1 AND "
           "length(f.size)=?2 AND f.size=?3 AND f.size<>'0' AND f.entry_kind='file' AND f.result IN "
           "('included','included_renamed') AND " +
               eligible,
           true);
    if (source.set_hash) {
      std::vector<std::string> candidates;
      if (local) {
        const auto& peer = assets.back();
        if (peer.set_hash == source.set_hash ||
            !strings("SELECT y.asset_id FROM asset_lsh x JOIN asset_lsh y ON x.band=y.band AND x.bucket=y.bucket "
                     "WHERE x.asset_id=? AND y.asset_id=? LIMIT 1",
                     {source.id, peer.id})
                 .empty())
          candidates.push_back(peer.id);
      } else {
        candidates = strings("SELECT asset_id FROM assets a WHERE set_sha256=?1 AND " + eligible +
                                 " UNION SELECT y.asset_id FROM asset_lsh x JOIN asset_lsh y ON x.band=y.band AND "
                                 "x.bucket=y.bucket JOIN assets a ON a.asset_id=y.asset_id WHERE x.asset_id=?2 AND " +
                                 eligible,
                             {*source.set_hash, source.id});
      }
      const auto own = strings(
          "SELECT DISTINCT sha256 FROM files f WHERE asset_id=? AND " + useful + " ORDER BY sha256", {source.id});
      for (const auto& b : candidates) {
        cancel(options);
        if (!accept(b)) continue;
        const auto& peer = assets[positions.at(b)];
        if (peer.set_hash == source.set_hash) {
          auto& e = evidence(b, "set_equal", "set_equal", true);
          e["score"] = 1.0;
          e["details"] = {{"intersection", own.size()}, {"union", own.size()}};
          continue;
        }
        const auto other =
            strings("SELECT DISTINCT sha256 FROM files f WHERE asset_id=? AND " + useful + " ORDER BY sha256", {b});
        std::size_t count = 0, i = 0, j = 0;
        while (i < own.size() && j < other.size()) {
          if (own[i] < other[j])
            ++i;
          else if (other[j] < own[i])
            ++j;
          else {
            ++i;
            ++j;
            ++count;
          }
        }
        const auto total = own.size() + other.size() - count;
        const auto score = total ? static_cast<double>(count) / static_cast<double>(total) : 0.0;
        if (score >= options.min_jaccard) {
          auto& e = evidence(b, "set_overlap", score >= options.near_jaccard ? "set_near" : "set_overlap", true);
          e["score"] = score;
          e["details"] = {{"intersection", count}, {"union", total}};
        }
      }
    }
    if (options.deep) {
      std::vector<std::pair<std::string, std::uint64_t>> images;
      if (!source_images)
        source_images.emplace(take(db.prepare(
            "SELECT i.ref,i.phash FROM image_hashes i JOIN files f ON f.asset_id=i.asset_id AND "
            "f.file_id=i.ref AND f.sha256=i.sha256 WHERE i.asset_id=? AND i.algo_ver=1 ORDER BY i.ref")));
      auto& q = *source_images;
      take(q.reset());
      take(q.bind(1, source.id));
      while (take(q.step()) == db::Step::row)
        images.emplace_back(take(q.text(0)), std::bit_cast<std::uint64_t>(q.integer(1)));
      for (auto& [asset, e] : take(visual.matches(images, options, source.id)))
        if (accept(asset)) out[asset].evidence["image_phash"] = std::move(e);
    }
    return out;
  }
  void emit(const Asset& a, const Sink& sink, bool all_neighbors) {
    auto found = pairs(a, all_neighbors);
    for (auto& [b, pair] : found) {
      cancel(options);
      const auto& other = assets[positions.at(b)];
      const auto& left = a.id < b ? a : other;
      const auto& right = a.id < b ? other : a;
      Json row{{"format", "am-match-result"},
               {"version", 1},
               {"type", "pair"},
               {"id", left.id + ":" + right.id},
               {"a", {{"asset", left.id}, {"rev", left.revision}}},
               {"b", {{"asset", right.id}, {"rev", right.revision}}},
               {"level", "file"},
               {"evidence", Json::array()}};
      bool edge = false;
      for (auto& [method, e] : pair.evidence) {
        if (method == "set_equal" || method == "set_overlap") row["level"] = "asset";
        if (e.value("_asset_level", false)) row["level"] = "asset";
        e.erase("_asset_level");
        edge = edge || options.group_by.contains(e["kind"].get<std::string>());
        row["evidence"].push_back(std::move(e));
      }
      if (options.verdict) {
        auto verdict = take(options.verdict({left.id, left.revision}, {right.id, right.revision}));
        if (verdict) {
          row["verdict"] = *verdict;
          if (options.hide_decided && (*verdict)["state"] == "current" &&
              ((*verdict)["kind"] == "duplicate" || (*verdict)["kind"] == "not_duplicate")) continue;
        }
      }
      if (edge) connect(left.id, right.id);
      if (options.after && std::array<std::string, 2>{left.id, right.id} <= *options.after) continue;
      take(sink(row));
      ++pair_count;
    }
  }
  Json run(const Sink& sink, const std::optional<std::string>& focus = {}) {
    std::uint64_t done = 0;
    if (focus) {
      if (!positions.contains(*focus)) throw failure(Errc::not_found, "am.match.asset_not_found");
      emit(assets[positions.at(*focus)], sink, true);
    } else
      for (const auto& a : assets) {
        cancel(options);
        emit(a, sink, false);
        if (options.progress) options.progress(++done, assets.size());
      }
    // Stable bucketing keeps the original edge order, including pre-cursor edges.
    std::map<std::size_t, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < parent.size(); ++i) {
      const auto r = root(i);
      parent[i] = r;
      if (i == r) continue;
      auto& members = groups[r];
      if (members.empty()) members.push_back(r);
      members.push_back(i);
    }
    std::stable_sort(edges.begin(), edges.end(),
                     [&](const auto& a, const auto& b) { return parent[a.first] < parent[b.first]; });
    auto edge = edges.begin();
    for (const auto& [id, members] : groups) {
      cancel(options);
      Json g{{"format", "am-match-result"}, {"version", 1},          {"type", "group"}, {"id", "g:" + assets[id].id},
             {"assets", Json::array()},     {"edges", Json::array()}};
      for (auto i : members) g["assets"].push_back(assets[i].id);
      while (edge != edges.end() && parent[edge->first] == id) {
        cancel(options);
        g["edges"].push_back(assets[edge->first].id + ":" + assets[edge->second].id);
        ++edge;
      }
      take(sink(g));
    }
    Json summary{{"format", "am-match-result"},
                 {"version", 1},
                 {"type", "summary"},
                 {"pairs", pair_count},
                 {"groups", groups.size()},
                 {"params",
                  {{"min_jaccard", options.min_jaccard},
                   {"near_jaccard", options.near_jaccard},
                   {"max_file_fanout", options.max_file_fanout},
                   {"include_weak", options.include_weak},
                   {"group_by", options.group_by}}},
                 {"fanout_skipped", Json::object()},
                 {"completeness", {{"assets_excluded", excluded}}}};
    for (const auto* method : {"sha256_file", "sha256_input", "name_size", "crc32_size"})
      summary["fanout_skipped"][method] = banned[method].size();
    if (options.deep) {
      summary["params"]["image"] = {{"identical_max", options.identical_max}, {"similar_max", options.similar_max}};
      summary["completeness"]["images_without_features"] = options.images_without_features;
    }
    cancel(options);
    take(sink(summary));
    return summary;
  }
};
}  // namespace
const std::set<std::string>& kinds() {
  static const std::set<std::string> value{"same_input",
                                           "same_file",
                                           "set_equal",
                                           "set_near",
                                           "set_overlap",
                                           "name_size",
                                           "crc32_size",
                                           "same_revision_same_content",
                                           "same_revision_different_content",
                                           "newer",
                                           "older",
                                           "image_identical",
                                           "image_similar"};
  return value;
}
Result<void> validate(const Options& o) {
  if (o.identical_max < 0 || o.identical_max > o.similar_max || o.similar_max > 64)
    return failure(Errc::invalid_argument, "am.features.options_invalid");
  if (o.deep && !image::available()) return failure(Errc::unsupported, "am.features.unsupported_build");
  if (!std::isfinite(o.min_jaccard) || !std::isfinite(o.near_jaccard) || o.min_jaccard < 0.3 ||
      o.min_jaccard > o.near_jaccard || o.near_jaccard > 1 || !o.max_file_fanout || o.max_file_fanout > INT64_MAX)
    return failure(Errc::invalid_argument, "am.match.options_invalid");
  for (const auto& kind : o.group_by)
    if (!kinds().contains(kind)) {
      auto e = failure(Errc::invalid_argument, "am.match.group_kind_invalid");
      for (const auto& allowed : kinds()) {
        if (!e.ctx.detail.empty()) e.ctx.detail += ",";
        e.ctx.detail += allowed;
      }
      return e;
    }
  return {};
}
Result<Json> Service::manual_evidence(const std::array<std::string, 2>& pair) const {
  return guard<Json>([&] {
    const Options options;
    Engine engine(database_, options, &pair);
    Json evidence{{"manual", true}};
    if (engine.assets.size() == 2)
      engine.emit(engine.assets.front(), [&](const Json& row) -> Result<void> {
        evidence = row.at("evidence");
        return {};
      }, false);
    return evidence;
  });
}
Result<Json> Service::run_library(const Options& o, const Sink& sink) const {
  return guard<Json>([&] { return Engine(database_, o).run(sink); });
}
Result<std::vector<MatchResult>> Service::find_for_asset(std::string_view id, const Options& o) const {
  return guard<std::vector<MatchResult>>([&] {
    std::vector<MatchResult> out;
    Engine(database_, o)
        .run(
            [&](const Json& row) -> Result<void> {
              if (row["type"] == "pair") {
                MatchResult pair;
                pair.a = {row["a"]["asset"], row["a"]["rev"]};
                pair.b = {row["b"]["asset"], row["b"]["rev"]};
                pair.level = row["level"];
                for (const auto& value : row["evidence"]) {
                  Evidence evidence;
                  evidence.method = value["method"];
                  evidence.kind = value["kind"];
                  evidence.exact = value["exact"];
                  if (value.contains("score")) evidence.score = value["score"].get<double>();
                  evidence.details = value["details"];
                  pair.evidence.push_back(std::move(evidence));
                }
                out.push_back(std::move(pair));
              }
              return {};
            },
            std::string(id));
    return out;
  });
}
}  // namespace am::match
