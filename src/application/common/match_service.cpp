#include "am/application/match_service.hpp"

#include <iomanip>
#include <sstream>

#include "am/foundation/paths.hpp"
#include "am/foundation/uuid.hpp"
#include "am/services/match/image_features.hpp"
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
    auto requested = o.matching;
    auto db = db::Connection::borrow(library.database(library::DatabaseKind::index));
    take(db.exec("BEGIN"));
    struct ReadTransaction {
      db::Connection& db;
      ~ReadTransaction() { (void)db.exec("ROLLBACK"); }
    } read{db};
    if (requested.deep || !o.review_name.empty() || !o.review_id.empty())
      requested.images_without_features =
          take(match::feature_status(library)).at("without_features").get<std::uint64_t>();
    auto userdata = db::Connection::borrow(library.database(library::DatabaseKind::userdata));
    take(userdata.exec("BEGIN"));
    ReadTransaction user_read{userdata};
    match::Relations relations(library);
    auto matching = requested;
    matching.verdict = [&](const match::Endpoint& a, const match::Endpoint& b) { return relations.verdict(a, b); };
    bool index_changed = false;
    if (!o.review_name.empty() || !o.review_id.empty())
      index_changed = take(relations.resume(matching, o.review_name, o.review_id));
    if (matching.deep) matching.images_without_features = requested.images_without_features;
    if (o.output) output.file = take(asset_zip::file_sink(temporary));
    auto summary = take(match::Service(library.database(library::DatabaseKind::index))
                            .run_library(matching, [&](const match::Json& row) -> Result<void> {
                              if (!output.file) return sink(row);
                              const auto encoded = row.dump() + "\n";
                              return output.file->write_at(output.file->size(),
                                                           std::as_bytes(std::span(encoded.data(), encoded.size())));
                            }));
    AssetOutcome result;
    result.value = Json(summary);
    if (index_changed) result.diagnostics.push_back(error(Errc::incomplete, "am.dedup.review_index_changed"));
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
Result<AssetOutcome> relations_library(const std::filesystem::path& root, const match::RelationsOptions& options,
                                       const match::Sink& sink, const std::optional<std::filesystem::path>& target,
                                       library::OpenOptions opening, storage::fs::PublishOptions publication) {
  try {
    opening.mode =
        options.action == "list" || options.action == "export" ? library::Mode::read_only : library::Mode::read_write;
    auto lib = take(library::Library::open(root, opening));
    Output output;
    std::filesystem::path temporary;
    auto write = [&](std::string_view text) {
      take(output.file->write_at(output.file->size(), std::as_bytes(std::span(text.data(), text.size()))));
    };
    if (options.action == "export") {
      if (!target) return error(Errc::invalid_argument, "am.relations.output_required");
      const auto destination = std::filesystem::weakly_canonical(std::filesystem::absolute(*target));
      const auto library_path = std::filesystem::weakly_canonical(std::filesystem::absolute(root));
      auto a = library_path.begin(), b = destination.begin();
      for (; a != library_path.end() && b != destination.end() && *a == *b; ++a, ++b) {
      }
      if (a == library_path.end()) return error(Errc::invalid_argument, "am.match.output_inside_library");
      if (paths::node_info(destination)) return error(Errc::conflict, "am.match.output_exists");
      temporary = destination.parent_path() / (".am-relations-" + Uuid::v7().to_string() + ".tmp");
      output.file = take(asset_zip::file_sink(temporary));
      const auto time = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
      std::tm tm{};
#ifdef _WIN32
      gmtime_s(&tm, &time);
#else
      gmtime_r(&time, &tm);
#endif
      std::ostringstream stamp;
      stamp << std::put_time(&tm, "%Y-%m-%dT%H:%M:%SZ");
      auto header = Json{
          {"format", "am-relations"},
          {"version", 1},
          {"library_id", lib.config().library_id},
          {"created_at",
           stamp.str()}}.dump();
      header.pop_back();
      write(header);
      write(",\"relations\":[");
    }
    bool first = true;
    auto result = take(match::Relations(lib).run(options, [&](const match::Json& row) -> Result<void> {
      if (!output.file) return sink ? sink(row) : Result<void>{};
      if (!first) write(",");
      first = false;
      write(row.dump());
      return {};
    }));
    AssetOutcome out;
    out.value = Json(result.summary);
    out.diagnostics = std::move(result.warnings);
    if (output.file) {
      write("]}\n");
      take(output.file->flush());
      take(output.file->close());
      const auto published = take(storage::fs::publish_no_replace(temporary, *target, publication));
      output.published = true;
      if (!published.durable) out.diagnostics.push_back(storage::fs::publish_not_durable_warning(*target));
    }
    return out;
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return error(Errc::resource_exhausted, "am.db.out_of_memory");
  } catch (...) {
    return error(Errc::io_error, "am.relations.output_failed");
  }
}
Result<AssetOutcome> review_library(const std::filesystem::path& root, const match::ReviewOptions& options,
                                    const match::Sink& sink, library::OpenOptions opening) {
  try {
    opening.mode = options.action == "list" ? library::Mode::read_only : library::Mode::read_write;
    auto lib = take(library::Library::open(root, opening));
    auto result = take(match::Relations(lib).review(options, sink));
    AssetOutcome out;
    out.value = Json(result.summary);
    out.diagnostics = std::move(result.warnings);
    return out;
  } catch (const Error& e) {
    return e;
  } catch (const std::bad_alloc&) {
    return error(Errc::resource_exhausted, "am.db.out_of_memory");
  } catch (...) {
    return error(Errc::internal, "am.internal");
  }
}
}  // namespace am::application
