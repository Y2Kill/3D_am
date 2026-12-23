#include "translations.hpp"
#include "window.hpp"
#include "am/application/asset_service.hpp"
#include "am/foundation/log.hpp"
#include <QDateTime>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <limits>

namespace {
namespace app = am::application;
using Location = app::ConfigLocation;

QString directory(const Location& location) {
  if (location.directory.empty()) return {};
  QFileInfo folder(QString::fromStdU16String((location.directory / "translations").u16string()));
  if (folder.isSymLink() || folder.isJunction() || !folder.isDir()) return {};
  return folder.filePath();
}

void collect(QMap<QString, bool>& result, const QString& path, bool external) {
  if (path.isEmpty()) return;
  static const QRegularExpression pattern(R"(\Aam_gui_([a-zA-Z]+(?:[-_][a-zA-Z0-9]+)*)\.qm\z)");
  for (const auto& file : QDir(path).entryInfoList({"am_gui_*.qm"}, QDir::Files | QDir::NoSymLinks)) {
    const auto match = pattern.match(file.fileName());
    if (match.hasMatch() && !file.isJunction()) result.insert(match.captured(1), external);
  }
}

bool loadFile(QTranslator& translator, QByteArray& bytes, const QString& path) {
  QFileInfo info(path);
  if (info.isSymLink() || info.isJunction() || !info.isFile() ||
      info.size() > (std::numeric_limits<int>::max)()) return false;
  // File-name overloads can silently retry less specific file names.
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return false;
  bytes = file.readAll();
  return file.error() == QFileDevice::NoError && !bytes.isEmpty() &&
         bytes.size() <= (std::numeric_limits<int>::max)() &&
         translator.load(reinterpret_cast<const uchar*>(bytes.constData()), static_cast<int>(bytes.size())) &&
         !translator.isEmpty();
}

void logFailure(const Location& location, const std::string& id) {
  const auto error = am::Error::make(am::Errc::io_error, "Translation unavailable")
                         .with_severity(am::Severity::warning).id(id);
  const am::log::Record record{am::log::Level::warning, "gui", "translation.failed", error.message, {}, &error, {}};
  if (am::log::enabled(am::log::Level::critical)) {
    am::log::write(record);
    return;
  }
  // Before a GUI sink exists, emit one startup record using the T-027 format.
  // Do not link the rotating file sink into the Widgets-only distribution.
  auto path = qEnvironmentVariable("AM_LOG_DIR");
  if (path.isEmpty() && location.source != app::ConfigSource::system)
    path = QString::fromStdU16String((location.directory / "logs").u16string());
  if (path.isEmpty()) {
#ifdef Q_OS_WIN
    const auto state = qEnvironmentVariable("LOCALAPPDATA");
    if (!state.isEmpty()) path = state + "/AM/logs";
#else
    auto state = qEnvironmentVariable("XDG_STATE_HOME");
    if (!QDir::isAbsolutePath(state)) state = QDir::homePath() + "/.local/state";
    path = state + "/am/logs";
#endif
  }
  const auto stamp = QDateTime::currentDateTimeUtc().toString("yyyyMMdd'T'HHmmss'Z'");
  const auto name = "am-" + stamp + "-" + QString::number(QCoreApplication::applicationPid()) + ".jsonl";
  QFile file(QDir(path).filePath(name));
  const auto bytes = QByteArray::fromStdString(am::log::serialize(record));
  if (path.isEmpty() || bytes.isEmpty() || !QDir().mkpath(path) ||
      !file.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
      file.write(bytes) != bytes.size() || !file.flush())
    qWarning("%s", id.c_str());
}
}  // namespace

QString guiMessage(const std::string& id, const QMap<QString, QString>& values) {
  const auto english = app::message_text(id);
  if (english == id) return QString::fromStdString(id);
  auto text = QCoreApplication::translate("Messages", english.data(), id.c_str());
  if (values.isEmpty()) return text;
  // Never interpret the contents of a replacement as another placeholder.
  static const QRegularExpression token(R"(\{([A-Za-z_]\w*)\})");
  QString result;
  qsizetype offset = 0;
  for (const auto& match : token.globalMatch(text)) {
    result += text.mid(offset, match.capturedStart() - offset);
    result += values.value(match.captured(1), match.captured());
    offset = match.capturedEnd();
  }
  return result + text.mid(offset);
}

QString guiMessage(const am::Error& error) {
  if (app::message_text(error.message_id) == error.message_id)
    return QString::fromStdString(error.message.empty() ? error.message_id : error.message);
  return guiMessage(error.message_id);
}

QMap<QString, bool> languages(const Location& location, bool safe) {
  QMap<QString, bool> result{{"en", false}};
  if (!safe) {
    collect(result, ":/i18n", false);
    collect(result, directory(location), true);
  }
  return result;
}

GuiTranslations::GuiTranslations(WindowOptions& options) {
  loaded = english.load(":/i18n/am_gui_en.qm") && QCoreApplication::installTranslator(&english);
  options.language = "en";
  options.languageWarning.clear();
  if (options.safe) return;
  const auto location = app::user_config_dir(options.executableDir.toStdU16String(), options.configDir.toStdU16String());
  if (!location) return;
  // The normal settings worker runs concurrently with window construction.
  // Only ui.toml is needed before the first tr() and before starting that worker.
  app::UserConfig config;
  QFile ui(QString::fromStdU16String((location->directory / "ui.toml").u16string()));
  if (ui.open(QIODevice::ReadOnly)) {
    const auto bytes = ui.readAll();
    if (ui.error() == QFileDevice::NoError)
      (void)app::parse_config(app::ConfigFile::ui, bytes.toStdString(), config);
  }
  const auto tag = QString::fromStdString(config.language);
  const auto choices = languages(*location, false);
  const auto folder = directory(*location);
  const auto install = [&] {
    // Only use tags obtained from directory enumeration as path components.
    if (!choices.contains(tag)) return false;
    const bool external = choices.value(tag);
    const auto name = "/am_gui_" + tag + ".qm";
    const bool separate = external || tag != "en";
    if (external) {
      if (folder.isEmpty() || !loadFile(application, applicationBytes, folder + name)) return false;
    } else if (separate && !application.load(":/i18n" + name)) return false;
    if (!folder.isEmpty()) {
      const QFileInfo qt(folder + "/qtbase_" + tag + ".qm");
      if (!qt.isSymLink() && !qt.isJunction() && qt.exists()) {
        if (!loadFile(base, baseBytes, qt.filePath()) || !QCoreApplication::installTranslator(&base))
          return false;
      }
    }
    if (!separate || QCoreApplication::installTranslator(&application)) return true;
    QCoreApplication::removeTranslator(&base);
    return false;
  };
  if (install()) options.language = tag;
  else {
    const std::string id = "am.gui.translation_failed";
    options.languageWarning = guiMessage(id);
    logFailure(*location, id);
  }
}
