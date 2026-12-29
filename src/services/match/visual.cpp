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
struct VisualMatch {
  int distance = 64;
  std::uint64_t pairs = 0;
  std::vector<std::pair<std::string, std::string>> files;

  void add_examples(const std::vector<std::string>& left, const std::vector<std::string>& right) {
    // Both inputs are sorted. Later products from this group cannot be among
    // the first 20 globally, even when several hashes match the same asset.
    const auto previous = files.size();
    for (const auto& a : left) {
      for (const auto& b : right) {
        files.emplace_back(a, b);
        if (files.size() == previous + 20) break;
      }
      if (files.size() == previous + 20) break;
    }
    if (previous) std::inplace_merge(files.begin(), files.begin() + static_cast<std::ptrdiff_t>(previous), files.end());
    if (files.size() > 20) files.resize(20);
  }
};
}  // namespace
Result<std::map<std::string, Json>> VisualQueries::matches(
    const std::vector<std::pair<std::string, std::uint64_t>>& images, const Options& options,
    std::string_view source_asset, bool external) {
  try {
    std::map<std::uint64_t, std::vector<std::string>> own;
    for (const auto& [ref, hash] : images) own[hash].push_back(ref);
    for (auto& [hash, refs] : own) {
      (void)hash;
      std::sort(refs.begin(), refs.end());
      refs.erase(std::unique(refs.begin(), refs.end()), refs.end());
    }
    std::map<std::string, VisualMatch> matches;
    static const std::string joins =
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
          const auto key = std::pair(band, count);
          auto found = candidates_.find(key);
          if (found == candidates_.end()) {
            std::string sql = "SELECT i.asset_id,i.phash,count(*)" + joins + " AND i.ph" + std::to_string(band) + " IN (";
            for (std::size_t n = 0; n < count; ++n) sql += (n ? ",?" : "?");
            sql += ") GROUP BY i.asset_id,i.phash ORDER BY i.asset_id,i.phash";
            found = candidates_.emplace(key, take(db_.prepare(sql))).first;
          }
          auto& query = found->second;
          take(query.reset());
          for (std::size_t n = 0; n < count; ++n)
            take(query.bind(static_cast<int>(n + 1), static_cast<std::int64_t>(part ^ values[offset + n])));
          while (take(query.step()) == db::Step::row) {
            cancel(options);
            const auto asset = take(query.text(0));
            const auto peer = query.integer(1);
            if (asset == source_asset || !seen.emplace(asset, peer).second) continue;
            const auto distance = std::popcount(hash ^ std::bit_cast<std::uint64_t>(peer));
            if (distance > options.similar_max) continue;
            auto& match = matches[asset];
            match.distance = std::min(distance, match.distance);
            const auto peers = static_cast<std::uint64_t>(query.integer(2));
            if (peers && refs.size() > (UINT64_MAX - match.pairs) / peers)
              return Error::make(Errc::resource_exhausted, "Match count overflow").id("am.match.count_overflow");
            match.pairs += refs.size() * peers;
            if (!examples_)
              examples_.emplace(take(db_.prepare("SELECT i.ref" + joins +
                                                  " AND i.asset_id=? AND i.phash=? ORDER BY i.ref LIMIT 20")));
            auto& r = *examples_;
            take(r.reset());
            take(r.bind(1, asset));
            take(r.bind(2, peer));
            std::vector<std::string> target;
            while (take(r.step()) == db::Step::row) target.push_back(take(r.text(0)));
            if (external || source_asset < asset)
              match.add_examples(refs, target);
            else
              match.add_examples(target, refs);
          }
        }
      }
    }
    std::map<std::string, Json> out;
    for (const auto& [asset, match] : matches) {
      cancel(options);
      Json files = Json::array();
      for (const auto& [a, b] : match.files)
        files.push_back({{external ? "source_ref" : "a_ref", a}, {external ? "file_ref" : "b_ref", b}});
      out[asset] = {{"method", "image_phash"},
                    {"exact", false},
                    {"kind", match.distance <= options.identical_max ? "image_identical" : "image_similar"},
                    {"details", {{"distance", match.distance}, {"file_pairs", match.pairs}, {"files", std::move(files)}}}};
    }
    return out;
  } catch (const Error& e) {
    return e;
  } catch (...) {
    return Error::make(Errc::resource_exhausted, "Visual matching failed").id("am.features.failed");
  }
}
Result<std::map<std::string, Json>> visual_matches(sqlite3* raw,
                                                   const std::vector<std::pair<std::string, std::uint64_t>>& images,
                                                   const Options& options, std::string_view source_asset,
                                                   bool external) {
  try {
    return VisualQueries(raw).matches(images, options, source_asset, external);
  } catch (...) {
    return Error::make(Errc::resource_exhausted, "Visual matching failed").id("am.features.failed");
  }
}
}  // namespace am::match
