#include "am/application/metadata_service.hpp"
#include "am/storage/db/sqlite.hpp"
#include "am/application/job_service.hpp"
#include <iostream>
#include <QCoreApplication>

// Test-process entry points. Only these synthetic libraries bypass production
// volume classification so the same writer tests run on Linux.
int libraryFixture(const QString& mode, const QString& path, const QString& asset) {
  am::library::OpenOptions options;
  options.capabilities.emplace();
  options.capabilities->mode = am::repository::StorageMode::full;
  options.capabilities->filesystem = "synthetic test volume";
  if (mode == "--raw-owner") {
    // Lock without opening Catalog, which would refresh the projection.
    auto lib = am::library::Library::open(path.toStdU16String(), options);
    if (!lib) return 1;
    std::cout << "locked" << std::endl;
    std::cin.get();
    return 0;
  }
  auto service = am::application::JobService::open(path.toStdU16String(), {}, options);
  if (!service) return 1;
  if (mode == "--trash-fixture") {
    auto& catalog = service->catalog();
    const auto moved = catalog.trash({catalog.library().config().library_id, asset.toStdString()});
    return moved && moved->warnings.empty() ? 0 : 4;
  }
  if (mode == "--owner") {
    std::cout << "locked" << std::endl;
    std::cin.get();
    return 0;
  }
  am::contracts::JobSpec probe;
  probe.type = "dev.probe";
  probe.params_json = R"({"ask":true,"steps":1})";
  if (!service->enqueue(probe)) return 2;
  return service->run() ? 0 : 3;
}

bool storageWritable(const QString& path) {
  auto lib = am::library::Library::open(path.toStdU16String());
  return lib || lib.error().message_id != "am.library.storage_read_only";
}
bool outdateFormats(const QString& path) {
  auto lib = am::library::Library::open(path.toStdU16String());
  if (!lib) return false;
  auto db = am::db::Connection::borrow(lib->database(am::library::DatabaseKind::index));
  return bool(
      db.exec("UPDATE meta SET value='0' WHERE key='file_types_version'; "
              "UPDATE assets SET formats='[]'; DELETE FROM asset_formats;"));
}
QString makeCollection(const QString& path, const QString& asset) {
  am::metadata::Request req;
  req.group = "collection";
  req.action = "add-assets";
  req.id = "favorites";
  req.args["assets"] = am::metadata::Json::array({asset.toStdString()});
  auto r = am::application::edit_metadata(path.toStdU16String(), req);
  return r ? QString::fromStdString(r->at("object").at("id").get<std::string>()) : QString();
}

bool rejectsWrongLibrary(const QString& path) {
  am::metadata::Request req;
  req.group = "saved-search";
  req.action = "add";
  req.args["name"] = "Wrong library";
  req.args["value"] = {{"v", 1}, {"where", nullptr}};
  const auto root = path.toStdU16String();
  auto save = am::application::edit_metadata(root, req, nullptr, "unexpected");
  auto formats = am::application::update_library_formats(root, "unexpected");
  return !save && !formats && save.error().message_id == "am.library.config_invalid" &&
         formats.error().message_id == "am.library.config_invalid";
}
