#include "am/application/lookup_service.hpp"

#include "am/foundation/paths.hpp"
#include "am/services/match/image_features.hpp"
#include "am/storage/library/library.hpp"

namespace am::application {
namespace {
template <class T>
T take(Result<T> r) {
  if (!r) throw r.error();
  return std::move(*r);
}
void take(Result<void> r) {
  if (!r) throw r.error();
}
Error error(Errc code, const char* id) { return Error::make(code, "Lookup failed").id(id); }
bool within(const std::filesystem::path& child, const std::filesystem::path& parent) {
  import::ScanRequest check;
  check.roots = {parent};
  return !import::validate_scan_paths(check, child);
}
}  // namespace
Result<AssetOutcome> lookup_library(const std::filesystem::path& root, const match::LookupRequest& request,
                                    const match::Sink& sink) {
  try {
    take(match::validate(request.matching));
    if (request.matching.stop.stop_requested()) return error(Errc::cancelled, "am.match.cancelled");
    auto preflight = request.scan;
    preflight.library = root;
    if (!import::validate_scan_paths(preflight)) return error(Errc::invalid_argument, "am.lookup.input_inside_library");
    if (request.work) {
      if (within(*request.work, root)) return error(Errc::invalid_argument, "am.lookup.work_overlap");
      for (const auto& input : request.scan.roots)
        if (within(*request.work, input)) return error(Errc::invalid_argument, "am.lookup.work_overlap");
    }
    // The implicit workspace must obey the same read-only boundary as --work.
    auto effective = request;
    if (!effective.work) effective.work = std::filesystem::temp_directory_path();
    if (within(*effective.work, root)) return error(Errc::invalid_argument, "am.lookup.work_overlap");
    for (const auto& input : request.scan.roots)
      if (within(*effective.work, input)) return error(Errc::invalid_argument, "am.lookup.work_overlap");
    library::OpenOptions opening;
    opening.mode = library::Mode::read_only;
    auto library = take(library::Library::open(root, opening));
    const auto& info = library.database_info(library::DatabaseKind::index);
    if (info.state != library::DatabaseState::ok || info.rebuild_required.value_or(true))
      return error(Errc::incomplete, "am.match.index_rebuild_required");
    auto input = take(match::prepare_lookup(effective));
    auto db = db::Connection::borrow(library.database(library::DatabaseKind::index));
    take(db.exec("BEGIN"));
    struct Read {
      db::Connection& connection;
      ~Read() { (void)connection.exec("ROLLBACK"); }
    } read{db};
    if (effective.mode == "deep")
      effective.matching.images_without_features =
          take(match::feature_status(library)).at("without_features").get<std::uint64_t>();
    auto summary =
        take(match::match_lookup(library.database(library::DatabaseKind::index), effective, std::move(input), sink));
    AssetOutcome result;
    result.value = Json(summary);
    return result;
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return error(Errc::resource_exhausted, "am.db.out_of_memory");
  } catch (...) {
    return error(Errc::io_error, "am.lookup.failed");
  }
}
}  // namespace am::application
