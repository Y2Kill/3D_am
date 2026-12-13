#include "am/storage/db/feature_cache.hpp"

#include <charconv>
#include <iomanip>
#include <sstream>

namespace am::db {
namespace {
template <class T>
T take(Result<T> r) {
  if (!r) throw r.error();
  return std::move(*r);
}
void take(Result<void> r) {
  if (!r) throw r.error();
}
Error failure() { return Error::make(Errc::corrupt_data, "Invalid feature cache").id("am.features.cache_invalid"); }
std::string hex(std::uint64_t n) {
  std::ostringstream s;
  s << std::hex << std::setfill('0') << std::setw(16) << n;
  return s.str();
}
}  // namespace
Result<FeatureCache> FeatureCache::open(const std::filesystem::path& path, bool writable) {
  try {
    if (writable) std::filesystem::create_directories(path.parent_path());
    auto db = take(Connection::open(path, !writable));
    auto version = take(db.prepare("PRAGMA user_version"));
    take(version.step());
    const auto v = version.integer(0);
    take(version.step());
    if (v != 1) {
      if (!writable) return failure();
      auto tx = take(Transaction::begin(db));
      take(db.exec("DROP TABLE IF EXISTS features"));
      take(
          db.exec("CREATE TABLE features(sha256 TEXT NOT NULL,algo TEXT NOT NULL,algo_ver INTEGER NOT NULL,value "
                  "BLOB,w INTEGER,h INTEGER,status TEXT NOT NULL,PRIMARY KEY(sha256,algo,algo_ver))"));
      take(db.exec("PRAGMA user_version=1"));
      take(tx.commit());
    }
    return FeatureCache(std::move(db));
  } catch (const Error& e) {
    return e;
  } catch (...) {
    return failure();
  }
}
Result<std::optional<ImageFeature>> FeatureCache::get(std::string_view sha) const {
  try {
    auto q =
        take(db_.prepare("SELECT algo,hex(value),w,h,status FROM features WHERE sha256=? AND algo_ver=1 AND algo IN "
                         "('phash','dhash') ORDER BY algo"));
    take(q.bind(1, sha));
    ImageFeature out;
    out.sha256 = sha;
    unsigned count = 0;
    while (take(q.step()) == Step::row) {
      const auto algo = take(q.text(0)), text = take(q.text(1)), status = take(q.text(4));
      if (count && (out.status != status || out.w != q.integer(2) || out.h != q.integer(3))) return failure();
      out.status = status;
      out.w = q.integer(2);
      out.h = q.integer(3);
      if (status != "ok" && status != "unsupported" && status != "limit_exceeded" && status != "corrupt")
        return failure();
      if (status == "ok") {
        std::uint64_t n = 0;
        const auto r = std::from_chars(text.data(), text.data() + text.size(), n, 16);
        if (text.size() != 16 || r.ec != std::errc{} || r.ptr != text.data() + text.size()) return failure();
        (algo == "phash" ? out.phash : out.dhash) = n;
      }
      ++count;
    }
    return count == 2 ? std::optional(std::move(out)) : std::nullopt;
  } catch (const Error& e) {
    return e;
  } catch (...) {
    return failure();
  }
}
Result<std::vector<ImageFeature>> FeatureCache::ok_rows() const {
  try {
    auto q = take(db_.prepare(
        "SELECT sha256,algo,hex(value),w,h FROM features WHERE algo_ver=1 AND status='ok' AND algo IN "
        "('phash','dhash') ORDER BY sha256,algo"));
    std::vector<ImageFeature> out;
    ImageFeature current;
    unsigned parts = 0;
    auto close = [&] {
      if (parts == 2) out.push_back(std::move(current));
      current = {};
      parts = 0;
    };
    while (take(q.step()) == Step::row) {
      const auto sha = take(q.text(0)), algo = take(q.text(1)), text = take(q.text(2));
      if (parts && (sha != current.sha256 || q.integer(3) != current.w || q.integer(4) != current.h)) close();
      std::uint64_t n = 0;
      const auto r = std::from_chars(text.data(), text.data() + text.size(), n, 16);
      if (text.size() != 16 || r.ec != std::errc{} || r.ptr != text.data() + text.size()) continue;
      current.sha256 = sha;
      current.status = "ok";
      current.w = q.integer(3);
      current.h = q.integer(4);
      (algo == "phash" ? current.phash : current.dhash) = n;
      ++parts;
    }
    close();
    return out;
  } catch (const Error& e) {
    return e;
  } catch (...) {
    return failure();
  }
}
Result<void> FeatureCache::put(const std::vector<ImageFeature>& rows) {
  try {
    auto transaction = take(Transaction::begin(db_));
    for (const auto& r : rows)
      for (const auto* algo : {"phash", "dhash"}) {
        const auto value =
            r.status == "ok" ? "X'" + hex(std::string_view(algo) == "phash" ? r.phash : r.dhash) + "'" : "NULL";
        auto q = take(db_.prepare("INSERT INTO features(sha256,algo,algo_ver,value,w,h,status) VALUES(?,?,1," + value +
                                  ",?,?,?) ON CONFLICT(sha256,algo,algo_ver) DO UPDATE SET "
                                  "value=excluded.value,w=excluded.w,h=excluded.h,status=excluded.status"));
        take(q.bind(1, r.sha256));
        take(q.bind(2, algo));
        take(q.bind(3, r.w));
        take(q.bind(4, r.h));
        take(q.bind(5, r.status));
        take(q.step());
      }
    return transaction.commit();
  } catch (const Error& e) {
    return e;
  } catch (...) {
    return failure();
  }
}
}  // namespace am::db
