#include "file_actions.hpp"
#include "am/application/catalog_session.hpp"
#include "am/application/window_owner.hpp"
#include "am/services/asset_files/service.hpp"
#include "am/services/axis_jobs.hpp"
#ifdef AM_WITH_RENDER3D
#include "model_panel.hpp"
#endif
#include "catalog.hpp"
#include "draft_queue.hpp"
#include "inspector.hpp"
#include "job_center.hpp"
#include "search.hpp"
#include "translations.hpp"
#include "window.hpp"

#include <QApplication>
#include <QDragEnterEvent>
#include <QDockWidget>
#include <QTreeWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QMimeData>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>
#include <cstdint>
#include <utility>

namespace {
using Json = nlohmann::json;
namespace af = am::asset_files;
QString q(const std::string& value) { return QString::fromStdString(value); }
QString name(const Json& doc) {
  auto it = doc.at("asset").find("metadata");
  const auto title = it == doc.at("asset").end() ? QString() : q(it->value("title",""));
  return title.isEmpty() ? FileActions::tr("Untitled asset") : title;
}
QStringList localFiles(const QMimeData* mime) {
  QStringList paths;
  for (const auto& url : mime->urls())
    if (url.isLocalFile()) paths << QDir::cleanPath(url.toLocalFile());
  return paths;
}

class DropHint final : public QLabel {
 public:
  using QLabel::QLabel;
 private:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.fillRect(rect(), palette().base());
    painter.setPen(QPen(palette().highlight(), 2, Qt::DashLine));
    painter.drawRect(rect().adjusted(1, 1, -1, -1));
    painter.setPen(palette().text().color());
    painter.drawText(rect().adjusted(6, 4, -6, -4), Qt::AlignCenter | Qt::TextWordWrap, text());
  }
};

class FileDrop final : public QObject {
 public:
  FileDrop(QWidget* area, std::function<QString()> prompt, std::function<void(QStringList)> accept)
      : QObject(area), hint(std::move(prompt)), drop(std::move(accept)), overlay(new DropHint(area)) {
    area->setAcceptDrops(true);
    area->installEventFilter(this);
    if (auto* view = qobject_cast<QTreeWidget*>(area)) {
      view->viewport()->setAcceptDrops(true);
      view->viewport()->installEventFilter(this);
    }
    overlay->setAttribute(Qt::WA_TransparentForMouseEvents);
    overlay->setObjectName("filesDrop");
    overlay->setTextFormat(Qt::PlainText);
    overlay->setWordWrap(true);
    overlay->setAlignment(Qt::AlignCenter);
    overlay->hide();
  }
 private:
  bool eventFilter(QObject*, QEvent* event) override {
    if (event->type() == QEvent::DragLeave) overlay->hide();
    if (event->type() != QEvent::DragEnter && event->type() != QEvent::DragMove &&
        event->type() != QEvent::Drop) return false;
    auto* e = static_cast<QDropEvent*>(event);
    const auto paths = localFiles(e->mimeData());
    if (paths.isEmpty()) return false;
    e->setDropAction(Qt::CopyAction);
    e->accept();
    if (event->type() == QEvent::Drop) {
      overlay->hide();
      drop(paths);
    } else {
      auto* area = overlay->parentWidget();
      const auto text = hint();
      if (text != overlay->text()) overlay->setText(text);
      auto* dock = qobject_cast<QDockWidget*>(area);
      overlay->setGeometry(dock && dock->widget() ? dock->widget()->geometry() : area->rect());
      overlay->raise();
      overlay->show();
    }
    return true;
  }
  std::function<QString()> hint;
  std::function<void(QStringList)> drop;
  QLabel* overlay;
};

Json identities(const am::contracts::JobSpec& spec) {
  auto sources = Json::parse(spec.params_json).at("sources");
  for (auto& entry : sources)
    for (auto* key : {"object_id", "entry_id", "file_id"}) entry.erase(key);
  return sources;
}
}  // namespace

struct FileActions::Operation {
  af::Request request;
  QString key, title, fileName, draftCover, job;
  QPointer<NewAsset> dialog;
  QPointer<QWidget> progress;
  Json sources, preview, doc;
  bool mayChange = false;
  quint64 selection = 0;
  std::stop_source cancel;
};

FileActions::FileActions(MainWindow* w) : QObject(w), window(w) {
  hidden = new QLabel;
  hidden->setTextFormat(Qt::PlainText);
  hidden->setText(tr("New asset hidden by filters."));
  show = new QPushButton(tr("Show"));
  show->setObjectName("showCreated");
  for (auto* control : {static_cast<QWidget*>(hidden), static_cast<QWidget*>(show)}) {
    window->statusBar()->addPermanentWidget(control);
    control->hide();
  }
  connect(w->catalog, &Catalog::hiddenAsset, this, [this](QString id) {
    hiddenId = id;
    show->show();
    hidden->show();
  });
  connect(show, &QPushButton::clicked, this, [this] {
    show->hide();
    hidden->hide();
    window->catalog->selectIds({hiddenId}, false);
  });
  connect(w, &MainWindow::libraryReady, this, &FileActions::refresh);
}

void FileActions::reset() {
  show->hide();
  hidden->hide();
  creations.clear();
  window->catalog->postponed.clear();
  window->catalog->seeking.clear();
  observed.clear();
  submitted.clear();
  originalNames.clear();
}

Inspector* FileActions::activePane() const {
  auto* main = window->catalog->inspector;
  if (main->separate && main->separate->isActiveWindow())
    if (auto* pane = main->separate->findChild<Inspector*>()) return pane;
  if (main->viewer && main->viewer->isVisible())
    if (auto* pane = main->viewer->findChild<Inspector*>()) return pane;
  return main;
}

void FileActions::watch(QWidget* area, Inspector* pane, std::function<void(QStringList)> accept) {
  if (!pane) {
    new FileDrop(area, [] { return tr("Drop files here"); }, std::move(accept));
    return;
  }
  new FileDrop(area, [this, pane] {
    const auto why = reason(pane);
    return why.isEmpty() ? tr("Add to “%1”").arg(name(window->drafts->overlay(pane->data))) : why;
  }, [this, pane](QStringList files) { start("add", pane, {}, files); });
}

bool FileActions::busy(QString asset, QString except) const {
  if (checking.contains(asset) || !submitted.key(asset).isEmpty()) return true;
  for (const auto& row : std::as_const(window->jobsWindow->rows.entries))
    if ((row.job.type == "asset.files" || row.job.type == "asset.create" || row.job.type == am::model_axis::job_type) &&
        row.params["asset_id"].toString() == asset && q(row.job.job_id) != except &&
        !job_finished(row.job.state)) return true;
  return false;
}

QString FileActions::reason(const Inspector* pane) const {
  if (!window->hasLibrary() || !window->owner || window->finishing) return tr("Open a library first.");
  if (window->options.safe) return tr("Safe mode: library changes are disabled.");
  const auto* catalog = window->catalog;
  if (!pane) {
    if (catalog->searchBar->query.value("trash", "") == "only") return tr("Leave Trash to create an asset.");
  } else {
    if (pane->row < 0 || pane->row >= catalog->model->rowCount() || pane->data.empty())
      return tr("Select one asset.");
    if (q(pane->data.value("library_id", "")) != window->libraryId)
      return tr("Choose Make Library Current and Edit first.");
    if (pane->data.value("in_trash", false) || catalog->model->row(pane->row).trashed)
      return tr("Restore this asset from Trash to edit it.");
    if (busy(q(pane->data.at("asset").at("id")))) return tr("A file change is already in progress.");
  }
  if (catalog->inspector->storageReadOnly) return tr("This library is read-only.");
  if (!window->jobsWindow->writable()) return window->jobsWindow->blocked.isEmpty()
      ? tr("The library is not ready.") : window->jobsWindow->blocked;
  return {};
}

void FileActions::refresh() {
  if (window->closed || !window->jobsWindow) return;
  records();
  auto* main = window->catalog->inspector;
  main->refreshFiles();
  for (auto* host : {main->viewer.data(), main->separate.data()})
    if (host)
      if (auto* pane = host->findChild<Inspector*>()) pane->refreshFiles();
  window->refresh();
}

void FileActions::records() {
  const auto& entries = window->jobsWindow->rows.entries;
  for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
    const bool axis = it->job.type == am::model_axis::job_type;
    if (it->job.type != "asset.files" && it->job.type != "asset.create" && !axis) continue;
    const auto& id = it.key();
    if (!job_finished(it->job.state)) {
      observed.insert(id);
      continue;
    }
    if (!observed.remove(id) && !submitted.contains(id)) continue;
    submitted.remove(id);
#ifdef AM_WITH_RENDER3D
    if (axis && saving.contains(id) && (it->result["outcome"] == "changed" || it->result["outcome"] == "no_op")) {
      const auto cutoff = saving.take(id);
      for (const auto& item : it->params["targets"].toArray()) {
        const auto f = item.toObject();
        const model::Key key{it->params["library_id"].toString(),it->params["asset_id"].toString(),
                             f["file_id"].toString(),f["sha256"].toString()};
        auto choice = choices.find(key.identity());
        if (choice == choices.end() || choice->sequence > cutoff) continue;
        choices.erase(choice);
        if (it->result["outcome"] == "no_op") emit orientationChanged(key.identity());
      }
    }
#endif
    const bool select = creations.contains(id) && creations.take(id) == window->catalog->selectionVersion;
    if (it->result["outcome"] != "changed") continue;
    const auto asset = it->params["asset_id"].toString();
    if (select) window->catalog->revealCreated(asset);
    else window->catalog->refreshFiles(asset, it->params["target"].toObject()["file_id"].toString());
  }
}

QStringList FileActions::pick(bool replace) {
  if (window->options.chooseAssetFiles) return window->options.chooseAssetFiles(replace);
  auto* parent = QApplication::activeModalWidget();
  if (!parent) parent = window;
  if (!replace) return QFileDialog::getOpenFileNames(parent, tr("Add Files"));
  const auto path = QFileDialog::getOpenFileName(parent, tr("Replace File"));
  return path.isEmpty() ? QStringList{} : QStringList{path};
}

void FileActions::start(QString action, Inspector* pane, QString file, QStringList paths) {
  warn({});
  if (const auto why = reason(pane); !why.isEmpty()) return warn(why);
  if (!pane) {
    (new NewAsset(this))->open();
    return;
  }
  auto op = std::make_shared<Operation>();
  op->doc = pane->data;
  op->key = q(op->doc.at("asset").at("id"));
  const auto shown = window->drafts->overlay(op->doc);
  op->title = name(shown);
  if (shown.contains("primary_preview") && shown.at("primary_preview").is_string())
    op->draftCover = q(shown.at("primary_preview"));
  auto& request = op->request;
  request.action = action.toStdString();
  request.asset_id = op->key.toStdString();
  request.yes = true;
  if (action != "add") {
    if (file.isEmpty()) file = pane->file;
    const int index = pane->fileIndexById(file);
    if (index < 0) return;
    op->fileName = pane->originalName(file);
    request.target = {file.toStdString(), op->doc.at("files").at(index).at("sha256").get<std::string>()};
  }
  if (action != "remove") {
    const auto generation = window->generation;
    if (paths.isEmpty()) paths = pick(action == "replace");
    if (paths.isEmpty() || window->generation != generation || busy(op->key)) return;
    for (const auto& path : paths) request.paths.emplace_back(path.toStdU16String());
  }
  auto* panel = new QWidget;
  op->progress = panel;
  auto* layout = new QHBoxLayout(panel);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(new QLabel(tr("Checking files…")));
  auto* stopButton = new QPushButton(tr("Cancel"));
  stopButton->setObjectName("stopCheckingFiles");
  connect(stopButton, &QPushButton::clicked, panel, [op] { op->cancel.request_stop(); });
  layout->addWidget(stopButton);
  window->statusBar()->addPermanentWidget(panel);
  check(op, false);
}

void FileActions::create(NewAsset* dialog) {
  auto op = std::make_shared<Operation>();
  op->dialog = dialog;
  op->selection = window->catalog->selectionVersion;
  auto& r = op->request;
  r.action = "create";
  r.title = dialog->title->text().trimmed().toStdString();
  r.tags = dialog->tags.get<decltype(r.tags)>();
  r.categories = dialog->categories.get<decltype(r.categories)>();
  for (const auto& path : dialog->paths) r.paths.emplace_back(path.toStdU16String());
  dialog->checking(true);
  check(op, false);
}

void FileActions::cancel(bool creationOnly) {
  for (auto& op : checking)
    if (!creationOnly || op->dialog) op->cancel.request_stop();
}
void FileActions::stop() {
  cancel();
  workers.waitForDone();
}

std::optional<QStringList> FileActions::groupNames(const Json& doc, const std::string& file, const Json& expected) {
  Json ids = Json::array();
  QStringList names;
  if (doc.contains("file_groups"))
    for (const auto& group : doc.at("file_groups")) {
      const auto& refs = group.at("file_refs");
      if (std::find(refs.begin(), refs.end(), file) == refs.end()) continue;
      ids.push_back(group.at("id"));
      const auto label = q(group.value("name",""));
      names << (label.isEmpty() ? tr("Unnamed group") : label);
    }
  if (ids != expected) return std::nullopt;
  return names;
}

QString FileActions::failure(const std::string& message, const std::string& detail, const Json& doc) {
  const auto text = guiMessage(message);
  if (message == "am.files.duplicate_names") {
    QStringList list{text};
    for (const auto& item : Json::parse(detail, nullptr, false))
      if (item.is_object()) list << tr("%1. %2").arg(item.value("position", 0)).arg(q(item.value("name","")));
    return list.join('\n');
  }
  if (message == "am.files.source") return text + " " + tr("Use Import for folders.");
  if (message != "am.files.referenced" && message != "am.repo.extension_dependency" &&
      message != "am.files.draft_reference") return text;
  const auto path = q(detail);
  QString label;
  if (message == "am.files.draft_reference") label = path;
  else {
    static const QRegularExpression address(
        R"(\([a-f0-9-]{36}\) (?:field_definitions/([^/]+)/default|(?:asset|groups|files)/[a-f0-9-]{36}/metadata/(?:claims/[a-f0-9-]{36}/|custom_values/)?(license/file_ref|[^/]+))$)");
    const auto match = address.match(path);
    if (match.hasMatch()) label = match.captured(1).isEmpty() ? match.captured(2) : match.captured(1);
    else if (message == "am.repo.extension_dependency") return tr("Extension data") + " — " + text;
  }
  const bool proposal = path.contains("/metadata/claims/");
  if (label == "license/file_ref" || label == "license")
    return (proposal ? tr("Suggestion for %1").arg(tr("License")) : tr("License")) + " — " + text;
  if (doc.contains("field_definitions"))
    for (const auto& def : doc.at("field_definitions")) {
      if (q(def.value("id","")) != label) continue;
      auto title = q(def.value("name",""));
      if (path.endsWith("/default")) title = tr("Default value of %1").arg(title);
      else if (proposal) title = tr("Suggestion for %1").arg(title);
      return title + " — " + text;
    }
  return text;
}

QStringList FileActions::warnings(const JobRow& row) const {
  auto lines = row.warnings;
  const auto problem = row.result["error"].toObject();
  const auto message = problem["message_id"].toString().toStdString();
  if (row.job.type != "asset.files" || (message != "am.files.referenced" &&
      message != "am.repo.extension_dependency" && message != "am.files.draft_reference")) return lines;
  const auto target = row.params["target"].toObject()["file_id"].toString();
  const auto& doc = window->catalog->inspector->data;
  const bool current = !doc.empty() && q(doc.at("asset").at("id")) == row.params["asset_id"].toString() &&
                       q(doc.value("library_id", "")) == window->libraryId;
  const auto detail = problem["detail"].toString().toStdString();
  const auto reason = current ? failure(message, detail, doc)
      : failure(message, detail, Json{{"field_definitions", window->drafts->definitions}});
  const auto file = originalNames.value(q(row.job.job_id),
                                         current ? window->catalog->inspector->originalName(target) : QString{});
  lines.removeAll(guiMessage(message));
  lines << (file.isEmpty() ? reason : file + " — " + reason);
  return lines;
}

#ifdef AM_WITH_RENDER3D
void FileActions::turn(QString key, QString code) {
  choices.insert(key,Choice{code,++sequence});
  emit orientationChanged(key);
}
QString FileActions::orientation(const QString& key, const QString& fallback) const {
  const auto it = choices.constFind(key);
  return it == choices.cend() ? fallback : it->code;
}
void FileActions::saveAxis(Inspector* pane, bool all) {
  namespace axis = am::model_axis;
  const auto why = reason(pane);
  if (!why.isEmpty()) return warn(why);
  auto* panel = pane->modelPanel.data();
  const auto key = panel->selection();
  auto op = std::make_shared<Operation>();
  op->key = key.asset;
  op->selection = sequence;
  axis::Request request;
  request.asset_id = key.asset.toStdString();
  request.axis = panel->code().toStdString();
  request.all = request.yes = all;
  request.expected_rev = pane->data.at("revision").get<std::uint64_t>();
  if (!all) request.file_ids.push_back(key.file.toStdString());
  auto startJob = [this,op,request,key,guard = QPointer<Inspector>(pane)] {
    if (!guard || guard->modelPanel->selection() != key || !reason(guard).isEmpty()) return;
    checking.insert(op->key,op);
    refresh();
    workers.start([this,op,request,source = window->owner] {
      am::contracts::JobSpec spec;
      QString error;
      auto access = source->write([&](am::catalog::Catalog& catalog) -> am::Result<void> {
        auto prepared = am::model_axis::prepare(catalog,request);
        if (!prepared) return prepared.error();
        spec = std::move(*prepared);
        return {};
      });
      if (!access) error = guiMessage(access.error());
      else if (!op->cancel.stop_requested()) {
        auto ticket = source->enqueue(spec);
        if (ticket) op->job = q(ticket->id);
        else error = guiMessage(ticket.error());
      }
      QMetaObject::invokeMethod(this,[this,op,error] {
        if (!op->job.isEmpty()) saving.insert(op->job,op->selection);
        finish(op,error);
      });
    });
  };
  if (!all) return startJob();
  int total = 0, different = 0;
  for (const auto& f : pane->data.at("files")) {
    if (!f.contains("up_axis")) continue;
    ++total;
    if (f.contains("saved_axis") && f.at("saved_axis") != request.axis) ++different;
  }
  const auto label = tr("%1 up").arg(panel->label());
  const auto title = name(pane->data);
  const auto question = total == 1 ? tr("Save “%1” for the model in “%2”?").arg(label,title)
      : tr("Save “%1” for all %2 models in “%3”?").arg(label,QString::number(total),title);
  QStringList notes;
  if (different == 1) notes << tr("1 model already has a different saved orientation. It will be replaced.");
  else if (different) notes << tr("%1 models already have a different saved orientation. It will be replaced.").arg(different);
  notes << tr("The model files are not changed.");
  auto* dialog = confirmation(panel,tr("Save Orientation"),question,notes,tr("Save"));
  dialog->setObjectName("saveOrientation");
  dialog->resize(400,145);
  auto* accept = dialog->findChild<QPushButton*>("confirmFileChange");
  accept->setDefault(true);
  accept->setFocus();
  connect(dialog,&QDialog::accepted,this,startJob);
  dialog->open();
}
#endif

void FileActions::check(Work op, bool confirmed) {
  checking.insert(op->key, op);
  refresh();
  workers.start([this, op, confirmed, source = window->owner, root = window->libraryPath.toStdU16String(),
                 hook = window->options.beforeFileCheck] {
    const auto token = op->cancel.get_token();
    auto& request = op->request;
    QString error;
    try {
      if (!confirmed && hook) hook(token);
      if (token.stop_requested()) throw QString{};
      const auto checkResult = [&](auto result) {
        if (!result) throw result.error();
        return std::move(result).value();
      };
      const auto changed = [] { return guiMessage("am.files.version_changed"); };
      if (!confirmed && request.action != "create") {
        auto session = checkResult(app::CatalogSession::open(root, {}, token));
        if (session.library_id() != source->library_id()) throw changed();
        auto current = checkResult(session.details(request.asset_id, token));
        if (current.at("manifest_sha256") != op->doc.at("manifest_sha256")) throw changed();
        if (request.action != "replace" && !current.contains("primary_preview") && !current.at("files").empty()) {
          auto cover = checkResult(session.thumbnail(request.asset_id, 512, token));
          if (cover.reason.empty()) {
            for (const auto& f : current.at("files")) {
              if (f.at("id") != cover.file_id) continue;
              if (request.action == "remove") op->doc["automatic"] = cover.file_id;
              else if (f.at("kind") == "image") request.cover = {cover.file_id, f.at("sha256").get<std::string>()};
              else op->mayChange = true;
            }
          }
        }
      }
      am::contracts::JobSpec spec;
      // Each write scope ends before asking the user or entering the job queue.
      auto access = source->write([&](am::catalog::Catalog& catalog) -> am::Result<void> {
        auto prepared = af::prepare(catalog, request);
        if (!prepared) return prepared.error();
        spec = std::move(*prepared);
        if (!confirmed) {
          op->sources = identities(spec);
          if (!request.paths.empty() || request.action != "create") {
            auto preview = af::preview(catalog, request, token);
            if (!preview) return preview.error();
            op->preview = std::move(*preview);
          } else op->preview = {{"files", Json::array()}};
        }
        return {};
      });
      if (!access) throw access.error();
      if (identities(spec) != op->sources)
        throw guiMessage("am.repo.source_changed") + " " + tr("Check the source files and try again.");
      if (request.action != "create" &&
          Json::parse(spec.params_json).at("expected_manifest_sha256") != op->doc.at("manifest_sha256"))
        throw changed();
      if (confirmed && !token.stop_requested()) {
        auto ticket = checkResult(source->enqueue(spec));
        op->job = q(ticket.id);
      }
    } catch (const am::Error& e) {
      error = failure(e.message_id, e.ctx.detail, op->doc);
      if (!op->fileName.isEmpty()) error = op->fileName + " — " + error;
    } catch (const QString& why) {
      error = why;
    } catch (...) {
      error = tr("Could not check the files.");
    }
    QMetaObject::invokeMethod(this, [this, op, confirmed, error] { complete(op, confirmed, error); });
  });
}

void FileActions::finish(Work op, QString error) {
  checking.remove(op->key);
  if (op->progress) {
    window->statusBar()->removeWidget(op->progress);
    op->progress->deleteLater();
  }
  if (!op->job.isEmpty()) {
    submitted.insert(op->job, op->key);
    if (!op->fileName.isEmpty()) originalNames.insert(op->job, op->fileName);
    if (op->dialog) {
      creations.insert(op->job, op->selection);
      op->dialog->accept();
    }
  } else if (op->dialog) op->dialog->checking(false, error);
  else if (!error.isEmpty()) warn(error);
  refresh();
  if (window->closeAfterCheck && checking.isEmpty()) {
    window->closeAfterCheck = false;
    QTimer::singleShot(0, window, &QWidget::close);
  }
}

// Status messages stay until the program exits. Drop the previous refusal so
// that a new attempt shows its own outcome, even if the text is the same.
void FileActions::warn(const QString& message) {
  if (!lastProblem.isEmpty()) {
    window->warning->setText(window->warning->text().remove(lastProblem).trimmed());
    window->warning->setToolTip(window->warning->text());
  }
  lastProblem = window->warning->text().contains(message) ? QString{} : message;
  window->warn(message);
}

void FileActions::complete(Work op, bool confirmed, QString error) {
  if (window->closed) return;
  if (op->cancel.stop_requested() || confirmed || !error.isEmpty())
    return finish(op, op->cancel.stop_requested() ? QString{} : error);
  const auto& r = op->request;
  const bool remove = r.action == "remove", replace = r.action == "replace";
  QString caption, question;
  QStringList notes, duplicates, same;
  auto acceptText = tr("Add Files");
  if (remove || replace) {
    caption = remove ? tr("Remove File") : tr("Replace File");
    acceptText = remove ? tr("Remove") : tr("Replace");
    question = (remove ? tr("Remove “%1” from “%2”?") : tr("Replace “%1” in “%2”?")).arg(op->fileName, op->title);
    if (remove) {
      if (op->preview.at("cover") == r.target.file_id || op->doc.value("automatic","") == r.target.file_id)
        notes << tr("This file is the asset cover. Another image will be used if there is one.");
      if (op->draftCover == q(r.target.file_id) && op->preview.at("cover") != r.target.file_id)
        notes << tr("The draft uses this file as its cover.");
      const auto names = groupNames(op->doc, r.target.file_id, op->preview.at("groups"));
      if (!names) return finish(op, guiMessage("am.files.version_changed"));
      if (!names->isEmpty()) notes << tr("This file belongs to %1.").arg(names->join(", "));
    } else {
      if (op->preview.at("files").at(0).at("status") == "unchanged")
        return finish(op, tr("The file is unchanged."));
      const auto& file = op->sources.at(0);
      notes << tr("New content: %1, %2. The file keeps its name in the asset.")
                   .arg(q(file.at("name")), dataSizeText(q(file.at("size_bytes")).toDouble()));
    }
    notes << tr("This cannot be undone.");
  } else {
    for (const auto& file : op->preview.at("files")) {
      const auto input = q(file.at("name"));
      if (file.at("status") == "skipped_duplicate") duplicates << input;
      if (!op->doc.contains("files")) continue;
      for (const auto& old : op->doc.at("files"))
        if (!q(old.at("original_name")).compare(input, Qt::CaseInsensitive)) { same << input; break; }
    }
    if (!same.isEmpty()) notes << tr("Names already in the asset: %1. Adding keeps both files.").arg(same.join(", "));
    if (!duplicates.isEmpty()) notes << tr("Duplicate content: %1").arg(duplicates.join(", "));
    if (op->mayChange) notes << tr("The cover may change after adding these files.");
    if (notes.isEmpty()) return check(op, true);
    caption = op->dialog ? tr("New Asset") : tr("Add Files");
    question = op->dialog ? tr("Create the asset with these files?") : tr("Add files to “%1”?").arg(op->title);
  }
  auto* dialog = confirmation(op->dialog ? static_cast<QWidget*>(op->dialog.data()) : window,
                              caption, question, notes, acceptText, !duplicates.isEmpty());
  connect(dialog, &QDialog::finished, this, [this, op](int result) {
    if (!result || op->cancel.stop_requested()) return finish(op);
    op->request.keep_duplicates = result == 2;
    check(op, true);
  });
  dialog->open();
}

QDialog* FileActions::confirmation(QWidget* parent, QString caption, QString question,
                                    const QStringList& notes, QString acceptText, bool duplicates) {
  auto* dialog = new QDialog(parent);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setObjectName("fileConfirmation");
  dialog->setWindowTitle(caption);
  auto* layout = new QVBoxLayout(dialog);
  layout->setContentsMargins(12, 12, 12, 12);
  auto* scroll = new QScrollArea;
  scroll->setAccessibleName(caption);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);
  auto* body = new QWidget;
  auto* text = new QVBoxLayout(body);
  text->setContentsMargins(0, 0, 0, 0);
  text->setSpacing(8);
  auto label = [text](QString message, bool bold) {
    auto* line = new QLabel;
    line->setTextFormat(Qt::PlainText);
    line->setWordWrap(true);
    line->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    line->setText(message);
    auto font = line->font();
    font.setBold(bold);
    line->setFont(font);
    text->addWidget(line);
  };
  label(question, true);
  for (const auto& message : notes) label(message, false);
  text->addStretch();
  scroll->setWidget(body);
  layout->addWidget(scroll);
  auto* row = new QHBoxLayout;
  layout->addLayout(row);
  row->addStretch();
  auto button = [dialog, row](QString title, QString id, int result) {
    auto* b = new QPushButton(title);
    b->setObjectName(id);
    b->setAutoDefault(false);
    row->addWidget(b);
    connect(b, &QPushButton::clicked, dialog, [dialog, result] { dialog->done(result); });
    return b;
  };
  auto* initial = button(tr("Cancel"), "cancelFileChange", 0);
  if (duplicates) {
    initial = button(tr("Skip duplicates"), "skipDuplicates", 1);
    acceptText = tr("Keep all");
  }
  button(acceptText, "confirmFileChange", duplicates ? 2 : 1);
  initial->setDefault(true);
  initial->setFocus();
  dialog->resize(390, 190);
  return dialog;
}
