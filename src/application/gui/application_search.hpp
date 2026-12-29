#pragma once
#include <QStringList>
#include <QList>
#include <functional>
#include <stop_token>

namespace programs {
struct Match {
  QString name, path;
  QStringList types;
};
struct Sources {
  std::function<QStringList(QString, std::stop_token)> handlers;
  std::function<QStringList(QString)> registered;
  QStringList roots;
};
using Search = std::function<QList<Match>(QString type, std::stop_token)>;
bool executable(const QString&);
QList<Match> discover(const Sources&, QString type, std::stop_token);
QList<Match> installed(QString type, std::stop_token);
}  // namespace programs
