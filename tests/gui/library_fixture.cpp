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
