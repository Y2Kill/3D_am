#include <algorithm>
#include <array>
#include <bit>
#include <map>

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
const auto& masks() {
  static const auto result = [] {
    std::array<std::vector<unsigned>, 17> out;
    for (unsigned n = 0; n < 65536; ++n)
      for (unsigned r = std::popcount(n); r < 17; ++r) out[r].push_back(n);
    return out;
  }();
  return result;
}
void cancel(const Options& o) {
  if (o.stop.stop_requested() || (o.cancelled && o.cancelled()))
    throw Error::make(Errc::cancelled, "Matching cancelled").id("am.match.cancelled");
}
}  // namespace
Result<std::map<std::string, Json>> visual_matches(sqlite3* raw,
                                                   const std::vector<std::pair<std::string, std::uint64_t>>& images,
                                                   const Options& options, std::string_view source_asset,
                                                   bool external) {
  try {
    auto db = db::Connection::borrow(raw);
    std::map<std::uint64_t, std::vector<std::string>> own;
    for (const auto& [ref, hash] : images) own[hash].push_back(ref);
    for (auto& [hash, refs] : own) {
      (void)hash;
      std::sort(refs.begin(), refs.end());
      refs.erase(std::unique(refs.begin(), refs.end()), refs.end());
    }
    std::map<std::string, Json> out;
    const std::string joins =
        " FROM image_hashes i JOIN assets a ON a.asset_id=i.asset_id JOIN files f ON f.asset_id=i.asset_id AND "
        "f.file_id=i.ref AND f.sha256=i.sha256 WHERE i.algo_ver=1 AND a.in_trash=0 AND a.health IN ('ok','warn')";
    for (const auto& [hash, refs] : own) {
      std::set<std::pair<std::string, std::int64_t>> seen;
      for (unsigned band = 0; band < 4; ++band) {
        const auto part = unsigned((hash >> (band * 16)) & 65535);
        const auto& values = masks()[static_cast<std::size_t>(options.similar_max / 4)];
        for (std::size_t offset = 0; offset < values.size(); offset += 512) {
          cancel(options);
          const auto count = std::min<std::size_t>(512, values.size() - offset);
          std::string sql = "SELECT i.asset_id,i.phash,count(*)" + joins + " AND i.ph" + std::to_string(band) + " IN (";
          for (std::size_t n = 0; n < count; ++n) sql += (n ? ",?" : "?");
          sql += ") GROUP BY i.asset_id,i.phash ORDER BY i.asset_id,i.phash";
          auto query = take(db.prepare(sql));
          for (std::size_t n = 0; n < count; ++n)
            take(query.bind(static_cast<int>(n + 1), static_cast<std::int64_t>(part ^ values[offset + n])));
          while (take(query.step()) == db::Step::row) {
            cancel(options);
            const auto asset = take(query.text(0));
            const auto peer = query.integer(1);
            if (asset == source_asset || !seen.emplace(asset, peer).second) continue;
            const auto distance = std::popcount(hash ^ std::bit_cast<std::uint64_t>(peer));
            if (distance > options.similar_max) continue;
            auto& e = out[asset];
            if (e.is_null())
              e = {{"method", "image_phash"},
                   {"exact", false},
                   {"details", {{"distance", 64}, {"file_pairs", 0}, {"files", Json::array()}}}};
            auto& d = e["details"];
            d["distance"] = std::min(distance, d["distance"].get<int>());
            e["kind"] = d["distance"].get<int>() <= options.identical_max ? "image_identical" : "image_similar";
            const auto old = d["file_pairs"].get<std::uint64_t>(), peers = static_cast<std::uint64_t>(query.integer(2));
            if (peers && refs.size() > (UINT64_MAX - old) / peers)
              return Error::make(Errc::resource_exhausted, "Match count overflow").id("am.match.count_overflow");
            d["file_pairs"] = old + refs.size() * peers;
            auto r =
                take(db.prepare("SELECT i.ref" + joins + " AND i.asset_id=? AND i.phash=? ORDER BY i.ref LIMIT 20"));
            take(r.bind(1, asset));
            take(r.bind(2, peer));
            std::vector<std::string> target;
            while (take(r.step()) == db::Step::row) target.push_back(take(r.text(0)));
            for (std::size_t n = 0; n < std::min<std::size_t>(20, refs.size()); ++n)
              for (const auto& other : target) {
                if (external)
                  d["files"].push_back({{"source_ref", refs[n]}, {"file_ref", other}});
                else
                  d["files"].push_back({{"a_ref", source_asset < asset ? refs[n] : other},
                                        {"b_ref", source_asset < asset ? other : refs[n]}});
              }
            const auto left = external ? "source_ref" : "a_ref", right = external ? "file_ref" : "b_ref";
            auto& examples = d["files"];
            std::sort(examples.begin(), examples.end(), [&](const Json& a, const Json& b) {
              return std::pair(a[left].get<std::string>(), a[right].get<std::string>()) <
                     std::pair(b[left].get<std::string>(), b[right].get<std::string>());
            });
            while (examples.size() > 20) examples.erase(examples.end() - 1);
          }
        }
      }
    }
    return out;
  } catch (const Error& e) {
    return e;
  } catch (...) {
    return Error::make(Errc::resource_exhausted, "Visual matching failed").id("am.features.failed");
  }
}
}  // namespace am::match
