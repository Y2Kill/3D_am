#pragma once
#include "am/application/library_list.hpp"
#include <QList>
#include <QString>
#include <map>
#include <memory>
#include <optional>
struct JobSnapshot;
class JobSourceNames;

namespace app = am::application;
using File = app::ConfigFile;

struct Settings {
  app::ConfigLocation location;
  app::UserConfig data;
  app::LibraryList libraries;
  std::map<File, QString> problems;
  std::map<File, bool> newer;
  QString displayPath, source;
  bool writable = false;
  bool canSave(File file) const { return writable && !newer.contains(file); }
};
struct Snapshot {
  enum class Index { ready, check, rebuild, locked, readOnly, newer, unavailable };
  Index index = Index::ready;
  bool readOnly = false, locked = false, notLibrary = false;
  // The window took or released its own lock during the read, so the lock
  // above says nothing about other processes.
  bool ownLock = false;
  std::shared_ptr<JobSnapshot> jobs;
  std::shared_ptr<am::library::Library> openingReader;
  std::optional<quint64> jobRevision;
  QString id, name, error, details, warning;
  std::int64_t assets = -1;
  std::string messageId;
};

Settings readSettings(const QString& exe, const QString& requested, bool safe = false);
QString writeSettings(const Settings&, File);
Snapshot inspect(const QString& path, bool poll, const QString& expectedId, bool safe,
                 std::shared_ptr<JobSourceNames> names = {});
QString configName(File file);
