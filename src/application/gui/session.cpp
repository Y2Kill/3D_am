#include "translations.hpp"
#include "am/application/job_service.hpp"
#include "am/application/library_service.hpp"
#include "session.hpp"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QSaveFile>
#include <QTemporaryFile>

namespace {
QString text(std::string_view value) {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}
QString failure(const am::Error& error) {
  return guiMessage(error);
}
QString displayPath(const app::ConfigLocation& loc) {
  if (loc.source == app::ConfigSource::portable) return QStringLiteral("<exe-dir>/data");
  const auto dir = QString::fromStdU16String(loc.directory.u16string());
  const auto relative = QDir(QDir::homePath()).relativeFilePath(QDir::fromNativeSeparators(dir));
  if (!QDir::isAbsolutePath(relative) && relative != ".." && !relative.startsWith("../"))
    return relative == "." ? QStringLiteral("~") : "~/" + relative;
  return QStringLiteral("<exe-dir>/") +
         QDir(QString::fromStdU16String(loc.executable_dir.u16string())).relativeFilePath(dir);
}
QString filePath(const Settings& s, File file) {
  return QDir(QString::fromStdU16String(s.location.directory.u16string())).filePath(configName(file));
}
bool validKeys(const app::UserConfig& data) {
  for (const auto& [key, value] : data.keys) {
    const auto seq = QKeySequence::fromString(text(value), QKeySequence::PortableText);
    if (!value.empty() && (seq.isEmpty() || seq.toString(QKeySequence::PortableText).isEmpty())) return false;
  }
  return true;
}
}  // namespace

QString configName(File file) {
  switch (file) {
    case File::ui: return QStringLiteral("ui.toml");
    case File::libraries: return QStringLiteral("libraries.toml");
    case File::workspaces: return QStringLiteral("workspaces.toml");
    case File::keybindings: return QStringLiteral("keybindings.toml");
  }
  return {};
}

Settings readSettings(const QString& exe, const QString& requested, bool safe) {
  Settings s;
  auto location = app::user_config_dir(exe.toStdU16String(), requested.toStdU16String());
  if (!location) return s;
  s.location = *location;
  s.displayPath = displayPath(*location);
  switch (location->source) {
    case app::ConfigSource::explicit_dir: s.source = "explicit"; break;
    case app::ConfigSource::portable: s.source = "portable.flag"; break;
    case app::ConfigSource::system: s.source = "system"; break;
  }
  QDir dir(QString::fromStdU16String(location->directory.u16string()));
  QTemporaryFile probe(dir.filePath(".write-XXXXXX"));
  s.writable = dir.mkpath(".") && probe.open();
  for (auto file : {File::ui, File::libraries, File::workspaces, File::keybindings}) {
    QFile input(filePath(s, file));
    if (!input.exists()) continue;
    if (input.open(QIODevice::ReadOnly)) {
      const auto bytes = input.readAll();
      if (input.error() == QFileDevice::NoError) {
        auto parsed = app::parse_config(file, bytes.toStdString(), s.data, safe);
        if (parsed) {
          if (file != File::keybindings || validKeys(s.data)) continue;
          s.data.keys.clear();
        } else if (parsed.error().code == am::Errc::unsupported) {
          s.newer[file] = true;
          s.problems[file] = QCoreApplication::translate("Settings", "%1 is newer. Saving is disabled.").arg(configName(file));
          continue;
        }
      }
    }
    s.problems[file] = QCoreApplication::translate("Settings", "Cannot read %1. Using defaults.").arg(configName(file));
  }
  return s;
}

// Serialized by the settings worker. Check the file again before replacing it.
QString writeSettings(const Settings& s, File file) {
  const auto path = filePath(s, file);
  const auto failed = QCoreApplication::translate("Settings", "Could not save %1.").arg(configName(file));
  if (!s.canSave(file)) return failed;
  auto data = s.data;
  if (file == File::libraries) {
    auto stored = app::stored_library_path(s.location, data.library_path);
    if (!stored) return failed;
    data.library_path = *stored;
  }
  std::string previous;
  QFile original(path);
  if (original.exists()) {
    if (!original.open(QIODevice::ReadOnly)) return failed;
    app::UserConfig current;
    previous = original.readAll().toStdString();
    auto parsed = app::parse_config(file, previous, current);
    if (original.error() != QFileDevice::NoError || (!parsed && parsed.error().code == am::Errc::unsupported))
      return failed;
    original.close();
    if (!parsed || (file == File::keybindings && !validKeys(current))) {
      if (!s.problems.contains(file) ||
          !original.copy(path + ".broken-" + QString::number(QDateTime::currentMSecsSinceEpoch()))) return failed;
      previous.clear();
    }
  }
  auto encoded = app::format_config(file, data, previous);
  if (!encoded) return failed;
  QSaveFile output(path);
  output.setDirectWriteFallback(false);
  const auto bytes = QByteArray::fromStdString(*encoded);
  if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) return failed;
  return {};
}

Snapshot inspect(const QString& path, bool poll, const QString& expectedId) {
  Snapshot result;
  auto fail = [&](const am::Error& error) {
    result.messageId = error.message_id;
    result.error = failure(error);
    result.details = text(error.message_id) + "\n" + text(am::to_log_string(error));
    return result;
  };
  const std::filesystem::path root(path.toStdU16String());
  auto info = app::inspect_library(root);
  if (!info) return fail(info.error());
  result.id = text(info->value.value("library_id", ""));
  if (!expectedId.isEmpty() && expectedId != result.id) {
    result.id.clear();
    result.error = QCoreApplication::translate("Library", "The library at this location has changed.");
    return result;
  }
  if (!poll) {
    if (info->value.contains("indexed_assets") && info->value["indexed_assets"].is_number_integer())
      result.assets = info->value["indexed_assets"].get<std::int64_t>();
    result.name = text(info->value.value("name", ""));
    if (result.name.isEmpty()) result.name = QDir(path).dirName();
    const auto reason = info->value.value("write_unavailable_reason", "");
    result.readOnly = reason == "storage_read_only" || reason == "not_writable";
    const auto& index = info->value.at("databases").at("index");
    if (index.at("rebuild_required").get<bool>()) {
      if (index.value("reason", "") == "newer" || index.at("state") == "newer")
        result.index = Snapshot::Index::newer;
      else if (reason == "locked") result.index = Snapshot::Index::locked;
      else if (!reason.empty()) result.index = Snapshot::Index::readOnly;
      else if (index.at("state") == "unavailable") result.index = Snapshot::Index::unavailable;
      else result.index = Snapshot::Index::rebuild;
      return result;
    }
  }
  am::contracts::JobFilter filter;
  filter.states = {am::contracts::JobState::needs_decision};
  auto jobs = app::list_jobs(root, filter, true);
  if (!jobs || jobs->status != app::ExitCode::success) {
    if (!jobs || !jobs->diagnostics.empty()) {
      const auto& error = !jobs ? jobs.error() : jobs->diagnostics.front();
      result.warning = failure(error);
      result.messageId = error.message_id;
    }
    return result;
  }
  for (const auto& record : jobs->records) {
    const auto decision = QJsonDocument::fromJson(QByteArray::fromStdString(record.decision_json.value_or(""))).object();
    const auto kind = decision.value("kind").toString();
    QString question = guiMessage(kind.toStdString());
    if (kind == "probe") question = QCoreApplication::translate("Library", "Continue the test job?");
    else if (question == kind) question = QCoreApplication::translate("Library", "Review this job to continue.");
    result.questions.append({text(record.job_id), text(record.type), question, kind});
  }
  return result;
}
