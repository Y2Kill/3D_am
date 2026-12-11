#include "am/application/match_service.hpp"

#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include "am/storage/asset_zip/sink.hpp"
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
struct Output {
  std::shared_ptr<asset_zip::RandomAccessSink> file;
  bool published = false;
  ~Output() {
    if (file && !published) (void)file->discard();
  }
};
Error error(Errc code, const char* id) { return Error::make(code, "Deduplication failed").id(id); }
}  // namespace
Result<AssetOutcome> dedup_library(const std::filesystem::path& root, const DedupOptions& o, const match::Sink& sink) {
  try {
    take(match::validate(o.matching));
    if (o.matching.stop.stop_requested()) return error(Errc::cancelled, "am.match.cancelled");
    std::filesystem::path temporary;
    Output output;
    if (o.output) {
      const auto target = std::filesystem::weakly_canonical(std::filesystem::absolute(*o.output));
      const auto library_path = std::filesystem::weakly_canonical(std::filesystem::absolute(root));
      auto a = library_path.begin(), b = target.begin();
      for (; a != library_path.end() && b != target.end() && *a == *b; ++a, ++b) {
      }
      if (a == library_path.end()) return error(Errc::invalid_argument, "am.match.output_inside_library");
      if (paths::node_info(target)) return error(Errc::conflict, "am.match.output_exists");
      temporary = target.parent_path() / (".am-dedup-" + Uuid::v7().to_string() + ".tmp");
    }
    library::OpenOptions opening;
    opening.mode = library::Mode::read_only;
    auto library = take(library::Library::open(root, opening));
    const auto& info = library.database_info(library::DatabaseKind::index);
    if (info.state != library::DatabaseState::ok || info.rebuild_required.value_or(true))
      return error(Errc::incomplete, "am.match.index_rebuild_required");
    auto db = db::Connection::borrow(library.database(library::DatabaseKind::index));
    take(db.exec("BEGIN"));
    struct ReadTransaction {
      db::Connection& db;
      ~ReadTransaction() { (void)db.exec("ROLLBACK"); }
    } read{db};
    if (o.output) output.file = take(asset_zip::file_sink(temporary));
    auto summary = take(match::Service(library.database(library::DatabaseKind::index))
                            .run_library(o.matching, [&](const match::Json& row) -> Result<void> {
                              if (!output.file) return sink(row);
                              const auto encoded = row.dump() + "\n";
                              return output.file->write_at(output.file->size(),
                                                           std::as_bytes(std::span(encoded.data(), encoded.size())));
                            }));
    AssetOutcome result;
    result.value = Json(summary);
    if (output.file) {
      take(output.file->flush());
      take(output.file->close());
      if (o.matching.stop.stop_requested()) return error(Errc::cancelled, "am.match.cancelled");
      const auto published = take(storage::fs::publish_no_replace(temporary, *o.output, o.publication));
      output.published = true;
      if (!published.durable) result.diagnostics.push_back(storage::fs::publish_not_durable_warning(*o.output));
    }
    return result;
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return error(Errc::resource_exhausted, "am.db.out_of_memory");
  } catch (...) {
    return error(Errc::io_error, "am.match.output_failed");
  }
}
}  // namespace am::application
