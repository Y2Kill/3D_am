#pragma once
#include "am/application/user_config.hpp"
#include <QList>
#include <QString>
#include <map>
#include <memory>
struct JobSnapshot;

namespace app = am::application;
using File = app::ConfigFile;

struct Settings {
  app::ConfigLocation location;
  app::UserConfig data;
  std::map<File, QString> problems;
  std::map<File, bool> newer;
  QString displayPath, source;
  bool writable = false;
  bool canSave(File file) const { return writable && !newer.contains(file); }
};
struct Question {
  QString id, type, text, kind;
};
struct Snapshot {
  enum class Index { ready, rebuild, locked, readOnly, newer, unavailable };
  Index index = Index::ready;
  bool readOnly = false, locked = false;
  std::shared_ptr<JobSnapshot> jobs;
  QString id, name, error, details, warning;
  QList<Question> questions;
  std::int64_t assets = -1;
  std::string messageId;
};

Settings readSettings(const QString& exe, const QString& requested, bool safe = false);
QString writeSettings(const Settings&, File);
Snapshot inspect(const QString& path, bool poll, const QString& expectedId);
QString configName(File file);
