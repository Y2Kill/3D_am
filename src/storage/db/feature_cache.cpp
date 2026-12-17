#include "am/storage/db/feature_cache.hpp"

#include <array>
#include <charconv>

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
std::array<std::byte, 8> big_endian(std::uint64_t n) {
  std::array<std::byte, 8> bytes;
  for (auto i = bytes.rbegin(); i != bytes.rend(); ++i, n >>= 8) *i = static_cast<std::byte>(n & 255);
  return bytes;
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
    if (!writable && v != 1 && v != 2) return failure();
    if (writable && v != 2) {
      auto tx = take(Transaction::begin(db));
      if (v != 1) {
        take(db.exec("DROP TABLE IF EXISTS features"));
        take(db.exec("DROP TABLE IF EXISTS non_images"));
        take(db.exec("CREATE TABLE features(sha256 TEXT NOT NULL,algo TEXT NOT NULL,algo_ver INTEGER NOT NULL,value "
                     "BLOB,w INTEGER,h INTEGER,status TEXT NOT NULL,PRIMARY KEY(sha256,algo,algo_ver))"));
      }
      take(db.exec("CREATE TABLE non_images(sha256 TEXT PRIMARY KEY) WITHOUT ROWID"));
      take(db.exec("PRAGMA user_version=2"));
      take(tx.commit());
    }
    std::string sql = "SELECT algo,hex(value),w,h,status FROM features WHERE sha256=?1 AND algo_ver=1 "
                      "AND algo IN ('phash','dhash')";
    if (writable || v == 2)
      sql += " UNION ALL SELECT 'not_image','',0,0,'not_image' FROM non_images WHERE sha256=?1";
    auto lookup = take(db.prepare(sql));
    return FeatureCache(std::move(db), std::move(lookup));
  } catch (const Error& e) {
    return e;
  } catch (...) {
    return failure();
  }
}
Result<std::optional<ImageFeature>> FeatureCache::get(std::string_view sha) const {
  try {
    auto& q = lookup_;
    take(q.reset());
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
      if (algo == "not_image") {
        if (count || take(q.step()) != Step::done) return failure();
        return std::optional(std::move(out));
      }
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
    auto bind_sha = [&](std::optional<Statement>& slot, std::string_view sql, std::string_view sha) -> Statement& {
      if (!slot) slot.emplace(take(db_.prepare(sql)));
      take(slot->reset());
      take(slot->bind(1, sha));
      return *slot;
    };
    for (const auto& r : rows) {
      if (r.status == "not_image") {
        take(bind_sha(erase_image_, "DELETE FROM features WHERE sha256=? AND algo_ver=1", r.sha256).step());
        take(bind_sha(non_image_, "INSERT OR IGNORE INTO non_images(sha256) VALUES(?)", r.sha256).step());
        continue;
      }
      take(bind_sha(erase_non_image_, "DELETE FROM non_images WHERE sha256=?", r.sha256).step());
      for (const auto* algo : {"phash", "dhash"}) {
        auto& q = bind_sha(image_,
                           "INSERT INTO features(sha256,algo,algo_ver,value,w,h,status) VALUES(?,?,1,?,?,?,?) "
                           "ON CONFLICT(sha256,algo,algo_ver) DO UPDATE SET "
                           "value=excluded.value,w=excluded.w,h=excluded.h,status=excluded.status",
                           r.sha256);
        take(q.bind(2, algo));
        if (r.status == "ok")
          take(q.bind_blob(3, big_endian(std::string_view(algo) == "phash" ? r.phash : r.dhash)));
        else
          take(q.bind_null(3));
        take(q.bind(4, r.w));
        take(q.bind(5, r.h));
        take(q.bind(6, r.status));
        take(q.step());
      }
    }
    return transaction.commit();
  } catch (const Error& e) {
    return e;
  } catch (...) {
    return failure();
  }
}
}  // namespace am::db
