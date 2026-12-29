#pragma once
#include "am/foundation/paths.hpp"
#include "am/storage/asset_zip/reader.hpp"
#include "am/storage/repository/repository.hpp"
#include "am/storage/asset_zip/sha256.hpp"
#include "am/foundation/uuid.hpp"

namespace am::application::copies {
namespace fs = std::filesystem;
using Path = fs::path;
using Json = repository::Json;
using Identity = paths::FileIdentity;
using U64 = std::uint64_t;
using Bytes = std::span<const std::byte>;

namespace detail {
template <class T> T take(Result<T> result) {
  if (!result) throw result.error();
  return std::move(*result);
}
inline void take(Result<void> result) { if (!result) throw result.error(); }
inline Error problem(Errc code, std::string id) {
  return Error::make(code, "Working copy operation failed").in("application.copies").id(std::move(id));
}
[[noreturn]] inline void invalid() { throw problem(Errc::corrupt_data, "am.corrupt_data"); }
[[noreturn]] inline void unsafe() { throw problem(Errc::permission_denied, "am.app.unsafe_extract_path"); }
[[noreturn]] inline void changed() { throw problem(Errc::conflict, "am.repo.source_changed"); }
[[noreturn]] inline void busy() { throw problem(Errc::locked, "am.locked"); }
inline void check(std::stop_token stop) {
  if (stop.stop_requested()) throw problem(Errc::cancelled, "am.cancelled");
}
template<class T, class F> Result<T> guard(F&& run) {
  try { return run(); }
  catch (const Error& e) { return e; }
  catch (const std::bad_alloc&) { return problem(Errc::resource_exhausted, "am.app.out_of_memory"); }
  catch (const Json::exception&) { return problem(Errc::corrupt_data, "am.corrupt_data"); }
  catch (...) { return problem(Errc::io_error, "am.app.io_error"); }
}
inline Path path(std::string_view text) { return Path(std::u8string(text.begin(), text.end())); }
inline std::string utf8(const Path& file) {
  const auto s = file.generic_u8string();
  return {s.begin(), s.end()};
}
inline bool safe(std::string_view relative) {
  return bool(paths::check_container_path(relative, paths::ContainerPathProfile::plain));
}
std::string hex(const asset_zip::Sha256Digest&);
void verified(const asset_zip::ZipArchive&, std::size_t index, const Json&, asset_zip::ReadBudget&,
              std::stop_token, const std::function<void(Bytes)>&);
using Observer = std::function<void(Bytes)>;
std::string hash(const paths::OpenedFile&, std::stop_token, const Observer& observe = {});

struct Member {
  std::string role, relative, id, sha;
  U64 size;
  std::size_t index;
};
struct Plan {
  std::vector<Member> files;
  std::vector<std::string> warnings;
  std::shared_ptr<asset_zip::ReadBudget> budget = std::make_shared<asset_zip::ReadBudget>(repository::ContainerVerifyOptions{}.read_budget);
};
using Hook = std::function<void(std::string_view)>;
Plan plan(const repository::AssetSnapshot&, const repository::FileVersion&, std::stop_token);
Identity extract(const repository::AssetSnapshot&, const Member&, asset_zip::ReadBudget&,
                 const Path& staging, const Path& target, std::stop_token, const Hook& = {});
// Recheck references after the editor has saved a new version.
std::string check_references(const paths::OpenedFile&, std::string_view relative, std::stop_token);
}  // namespace detail
}  // namespace am::application::copies
