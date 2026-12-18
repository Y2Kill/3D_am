#pragma once
#include "am/application/user_config.hpp"
#include <QList>
#include <QString>
#include <map>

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
  QString id, name, error, details, warning;
  qint64 count = -1;
  QList<Question> questions;
};

Settings readSettings(const QString& exe, const QString& requested);
QString writeSettings(const Settings&, File);
Snapshot inspect(const QString& path, bool poll, const QString& expectedId);
QString configName(File file);
