#pragma once
#include <fstream>

#include "am/application/import_service.hpp"
#include "am/services/import/run.hpp"
#include "am/storage/asset_zip/sha256.hpp"
#include "zip_builder.hpp"

namespace lookup_test {
namespace fs = std::filesystem;
using J = am::import::PlanJson;
struct Entry : zip_test::Entry {
  Entry(std::string entry_name, std::string bytes, std::uint16_t compression = 0) {
    name = std::move(entry_name);
    data = std::move(bytes);
    method = compression;
  }
  Entry(const zip_test::Entry& other) : zip_test::Entry(other) {}
};
inline zip_test::Built build(const std::vector<Entry>& entries) {
  std::vector<zip_test::Entry> values;
  values.reserve(entries.size());
  for (const auto& entry : entries) values.push_back(entry);
  return zip_test::build(values);
}
template <class T>
T take(am::Result<T> value) {
  if (!value) throw std::runtime_error(am::to_log_string(value.error()));
  return std::move(*value);
}
inline void take(am::Result<void> value) {
  if (!value) throw std::runtime_error(am::to_log_string(value.error()));
}
inline void write(const fs::path& path, std::string_view bytes) {
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary);
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  if (!out) throw std::runtime_error("Fixture write failed");
}
inline fs::path zip(const fs::path& path, const std::vector<Entry>& entries) {
  const auto built = build(entries);
  write(path, {reinterpret_cast<const char*>(built.bytes.data()), built.bytes.size()});
  return path;
}
inline std::string sha(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  auto hash = take(am::asset_zip::Sha256::create());
  std::array<char, 65536> bytes{};
  while (in) {
    in.read(bytes.data(), bytes.size());
    take(hash.update(std::as_bytes(std::span(bytes.data(), static_cast<std::size_t>(in.gcount())))));
  }
  std::string text;
  constexpr char digits[] = "0123456789abcdef";
  for (auto byte : take(hash.finish())) {
    auto n = std::to_integer<unsigned>(byte);
    text += digits[n >> 4];
    text += digits[n & 15];
  }
  return text;
}
struct Fixture {
  fs::path work, source, library, workspace;
  std::optional<am::catalog::Catalog> catalog;
  explicit Fixture(fs::path root)
      : work(std::move(root)), source(work / "inputs"), library(work / "library"), workspace(work / "workspace") {
    fs::create_directories(source);
    fs::create_directories(workspace);
    take(am::library::Library::init(library));
    am::library::OpenOptions options;
    options.capabilities.emplace();
    options.capabilities->mode = am::repository::StorageMode::full;
    catalog.emplace(take(am::catalog::Catalog::open(library, options)));
  }
  J import(const fs::path& path) {
    am::import::ScanRequest request;
    request.roots = {path};
    request.hash_inputs = true;
    request.library = library;
    request.profile = take(am::application::load_import_profile());
    auto plan = take(am::import::scan(request));
    for (auto& c : plan.value["candidates"]) {
      c["action"] = "import";
      for (auto& entry : c["entries"])
        if (entry["decision"] == "ask") entry["decision"] = "include";
    }
    const auto file = work / "plan.json";
    write(file, am::import::serialize_plan(plan));
    auto queued = take(am::import::enqueue_run(*catalog, file));
    am::jobs::HandlerRegistry handlers;
    take(am::import::register_import_jobs(handlers, *catalog, "lookup-test"));
    am::jobs::ExecutorOptions options;
    am::jobs::ResourceManager resources(options.limits);
    am::jobs::Executor jobs(catalog->job_store(), resources, handlers, options);
    take(jobs.run_until_idle());
    auto result = take(am::import::run_summary(*catalog, queued))["candidates"][0];
    if (result["status"] != "created") throw std::runtime_error(result.dump());
    return result;
  }
  fs::path asset_path(const std::string& asset) {
    auto db = am::db::Connection::borrow(catalog->library().database(am::library::DatabaseKind::index));
    auto q = take(db.prepare("SELECT rel_path FROM assets WHERE asset_id=?"));
    take(q.bind(1, asset));
    take(q.step());
    return library / take(q.text(0));
  }
};
}  // namespace lookup_test
