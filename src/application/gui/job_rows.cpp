
#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>

#include "am/services/import/run.hpp"
#include "am/storage/db/sqlite.hpp"
#include "job_center.hpp"
#include "translations.hpp"

namespace {
using State = am::contracts::JobState;
QString text(const std::string& s) { return QString::fromStdString(s); }
QJsonObject object(const std::optional<std::string>& data) {
  return data ? QJsonDocument::fromJson(QByteArray::fromStdString(*data)).object() : QJsonObject{};
}
QString fieldName(const QJsonObject& p) {
  auto action = p["action"].toString();
  auto name = p["args"].toObject()["field"].toString();
  if (action.startsWith("tag.")) return QCoreApplication::translate("JobCenter", "Tags");
  if (action.startsWith("category.")) return QCoreApplication::translate("JobCenter", "Categories");
  if (action.startsWith("suggestion.")) return QCoreApplication::translate("JobCenter", "Suggestions");
  if (name.isEmpty()) name = action.section('.', 0, 0);
  if (!name.isEmpty()) name[0] = name[0].toUpper();
  return name.replace('_', ' ');
}
QString displayTitle(const JobRow& row) {
  const auto& type = row.job.type;
  if (type == "library.verify") return QCoreApplication::translate("JobCenter", "Verify library");
  if (type == "library.rebuild") return QCoreApplication::translate("JobCenter", "Rebuild index");
  if (type == "library.backup") return QCoreApplication::translate("JobCenter", "Back up library");
  if (type == "features.build") return QCoreApplication::translate("JobCenter", "Build image features");
  if (type == "metadata.bulk") return fieldName(row.params);
  if (type == "dev.probe") return QCoreApplication::translate("JobCenter", "Test job");
  if (type == "import.run") return QCoreApplication::translate("JobCenter", "Import assets");
  if (type == "export.run") return QCoreApplication::translate("JobCenter", "Export assets");
  if (type == "import.asset" || type == "export.asset") {
    if (!row.source.isEmpty() && row.source != row.params["plan_path"].toString())
      return QDir::fromNativeSeparators(row.source).section('/', -1);
    return QCoreApplication::translate("JobCenter", "Asset");
  }
  return text(type);
}
void addIssue(JobRow& row, const QJsonValue& v) {
  const auto id = v.isString() ? v.toString() : v.toObject()["message_id"].toString();
  if (!id.isEmpty()) row.warnings << guiMessage(id.toStdString());
}
}  // namespace
JobRow describeJob(const am::contracts::JobRecord& record, QString source) {
  JobRow row;
  row.job = record;
  auto doc = QJsonDocument::fromJson(QByteArray::fromStdString(record.params_json));
  row.invalid = !doc.isObject();
  row.params = doc.object();
  row.result = object(record.result_json);
  row.decision = object(record.decision_json);
  row.attention = record.state == State::failed || record.state == State::resource_error ||
                  record.state == State::cannot_continue_safely || record.state == State::waiting_resources ||
                  job_result_has_errors(record);
  if (record.type == "library.backup") {
    if (record.state == State::failed) row.backupResult = JobCenter::tr("Failed");
    if (record.state == State::succeeded) {
      if (row.result["completeness"] == "partial" || !row.result["failed"].toArray().isEmpty()) {
        row.backupResult = JobCenter::tr("Incomplete");
        row.attention = true;
      } else if (!row.result["known_source_damage"].toArray().isEmpty() ||
                 (row.result["completeness"] == "complete" && row.result["exit_code"].toInt() != 0)) {
        row.backupResult = JobCenter::tr("Complete · source damage");
        row.attention = true;
      } else if (row.result["completeness"] == "complete") {
        row.backupResult = JobCenter::tr("Complete");
      }
    }
  }
  if (record.type == "metadata.bulk") row.group = row.params["window_group"].toString();
  if (source.isEmpty())
    for (const auto* key : {"original_name", "source", "name", "plan_path", "target_dir", "to"}) {
      source = row.params[key].toString();
      if (!source.isEmpty()) break;
    }
  row.source = source;
  row.title = displayTitle(row);
  if (row.invalid) addIssue(row, QStringLiteral("am.jobs.params_invalid"));
  if (row.attention) addIssue(row, object(record.error_json));
  for (const auto* key : {"warnings", "diagnostics"})
    for (const auto& w : row.result[key].toArray()) addIssue(row, w);
  addIssue(row, row.result["warning_message_id"]);
  const auto output = row.result.contains("checkpoint") ? row.result["checkpoint"].toObject() : row.result;
  for (const auto* key : {"rows", "assets", "candidates", "failed"}) {
    for (const auto& value : output[key].toArray()) {
      const auto r = value.toObject();
      const auto id = r["asset_id"].toString();
      const auto outcome = r["outcome"].toString(r["status"].toString());
      if (outcome == "failed" || outcome == "error" || outcome == "conflict" ||
          (record.type == "metadata.bulk" && outcome == "skipped") || r["error"].isObject() ||
          QString(key) == "failed") {
        if (!id.isEmpty()) row.errors.insert(id);
        addIssue(row, r);
        addIssue(row, r["error"]);
      } else if (!id.isEmpty() && outcome != "skipped" && outcome != "cancelled")
        row.assets.insert(id);
      for (const auto& w : r["warnings"].toArray()) addIssue(row, w);
    }
  }
  auto asset = output["asset_id"].toString(row.params["asset_id"].toString());
  if (!asset.isEmpty()) {
    if (record.state == State::failed)
      row.errors.insert(asset);
    else if (record.state == State::succeeded && output["status"].toString() != "skipped")
      row.assets.insert(asset);
  }
  row.warnings.removeDuplicates();
  return row;
}

am::Result<std::shared_ptr<JobSnapshot>> readJobs(const std::filesystem::path& root, const QString& expected,
                                                  bool safe, std::shared_ptr<JobSourceNames> sources) {
  am::library::OpenOptions opts;
  opts.mode = am::library::Mode::read_only;
  auto cat = am::catalog::Catalog::open(root, opts);
  if (!cat) return cat.error();
  if (text(cat->library().config().library_id) != expected)
    return am::Error::make(am::Errc::conflict, "Library changed").id("am.library.config_invalid");
  auto records = cat->job_store().list();
  if (!records) return records.error();
  auto result = std::make_shared<JobSnapshot>();
  if (auto* state = cat->library().database(am::library::DatabaseKind::state)) {
    auto schedule = am::library::backup_schedule(state);
    if (schedule) result->schedule = std::move(*schedule);
  }
  auto index = am::db::Connection::borrow(cat->library().database(am::library::DatabaseKind::index));
  auto names = index.prepare(
      "SELECT coalesce((SELECT original_name FROM input_objects WHERE asset_id=?1 "
      "AND volume_index<=0 ORDER BY input_id,volume_index,object_id LIMIT 1),title) "
      "FROM assets WHERE asset_id=?1");
  const bool opening = !sources;
  result->sources = sources ? std::move(sources) : std::make_shared<JobSourceNames>();
  for (const auto& record : *records) {
    const auto id = text(record.job_id);
    auto row = describeJob(record);
    auto asset = row.result["asset_id"].toString(row.params["asset_id"].toString());
    if (record.parent_id && !asset.isEmpty() && names && names->reset() && names->bind(1, asset.toStdString())) {
      auto next = names->step();
      if (next && *next == am::db::Step::row && !names->is_null(0)) {
        auto original = names->text(0);
        if (original && !original->empty()) row.title = row.source = text(*original);
      }
    }
    if (!safe && record.type == "import.asset" && row.params.contains("plan_path") &&
        row.source == row.params["plan_path"].toString()) {
      if (opening) {
        result->namesPending = true;
        result->order.append(id);
        result->entries.insert(id, std::move(row));
        continue;
      }
      const auto digest = row.params["plan_sha256"].toString().toStdString();
      const auto candidate = row.params["candidate_id"].toString().toStdString();
      const auto original = result->sources->lookup(digest, candidate, [&] {
        return am::import::job_source_names(row.source.toStdU16String(), digest);
      });
      if (!original.isEmpty()) row.title = row.source = original;
    }
    result->order.append(id);
    result->entries.insert(id, std::move(row));
  }
  return result;
}
