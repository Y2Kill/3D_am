#include "window_rules.hpp"
#include "asset_model.hpp"
#include "source_input.hpp"
#include "separate_window.hpp"
#include "translations.hpp"
#include "bulk_controller.hpp"
#include "window.hpp"
#include "catalog.hpp"
#include "draft_queue.hpp"
#include "inspector.hpp"
#include "search.hpp"
#include "am/application/asset_service.hpp"
#include "am/application/window_owner.hpp"

#include <QDialog>
#include <QCheckBox>
#include <QTimer>
#include <QTextDocument>
#include "am/application/catalog_session.hpp"
#include "am/application/metadata_service.hpp"
#include <QEventLoop>
#include <QItemSelectionModel>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QStatusBar>
#include <QVBoxLayout>
#include <algorithm>
#include <set>
#include <utility>

namespace {
QString text(const std::string& str) { return QString::fromStdString(str); }
QString problem(const std::string& id) { return guiMessage(id); }
using Json = am::metadata::Json;

QSet<QString> selectionIds(const app::WindowBulk& request) {
  QSet<QString> ids;
  for (const auto& id : request.ids) ids.insert(text(id));
  for (const auto& id : request.skipped) ids.insert(text(id));
  for (const auto& part : request.additional)
    for (const auto& id : part.ids) ids.insert(text(id));
  return ids;
}

QString displayValue(const Json& value, const QString& separator = ", ") {
  if (value.is_null()) return QStringLiteral("—");
  if (value.is_string()) return text(value.get<std::string>());
  if (value.is_array()) {
    QStringList entries;
    for (const auto& entry : value) entries << displayValue(entry);
    return entries.isEmpty() ? QStringLiteral("—") : entries.join(separator);
  }
  if (value.is_object()) {
    if (value.contains("path")) return displayValue(value.at("path"), " / ");
    if (value.contains("value"))
      return displayValue(value.at("value")) + (value.contains("unit") ? " " + displayValue(value.at("unit")) : QString{});
    QStringList members;
    for (const auto& [key, item] : value.items())
      if (key != "id" && key != "field_id") members << displayValue(item);
    return members.join(" · ");
  }
  return text(value.dump());
}

QString describeValue(const Json& change) {
  if (change.contains("action")) {
    const auto action = change.at("action");
    if (action == "field.propagate") return BulkController::tr("Update field definition");
    if (action == "suggestion.confirm") return BulkController::tr("Confirm suggestions");
    if (action == "suggestion.reject") return BulkController::tr("Reject suggestions");
    return BulkController::tr("Dismiss suggestions");
  }
  auto field = text(change.at("field").get<std::string>()).replace('_', ' ');
  if (field == "categories") field = BulkController::tr("Category");
  if (!field.isEmpty()) field[0] = field[0].toUpper();
  const auto& before = change.at("before");
  const auto& after = change.at("after");
  if (change.at("field") == "sources" && before.is_array() && after.is_array()) {
    QStringList lines;
    auto find = [](const Json& items, const Json& row) {
      return std::find_if(items.begin(), items.end(), [&](const Json& other) { return row.at("id") == other.at("id"); });
    };
    for (const auto& row : before)
      if (find(after, row) == after.end()) lines << BulkController::tr("Remove source · %1").arg(sourceText(row));
    for (const auto& row : after) {
      auto old = find(before, row);
      if (old == before.end()) lines << BulkController::tr("Add source · %1").arg(sourceText(row));
      else if (*old != row) lines << BulkController::tr("Confirm source · %1").arg(sourceText(row));
    }
    return lines.join(", ");
  }
  const auto prefix = field + ": ";
  if ((before.is_array() || before.is_null()) && (after.is_array() || after.is_null())) {
    auto difference = [](const Json& list, const Json& other) {
      QStringList entries;
      for (const auto& value : list)
        if (std::find(other.begin(), other.end(), value) == other.end()) entries << displayValue(value);
      return entries.join(", ");
    };
    const auto added = difference(after, before), removed = difference(before, after);
    if (removed.isEmpty() && !added.isEmpty()) return prefix + "+ " + added;
    if (added.isEmpty() && !removed.isEmpty()) return prefix + "− " + removed;
    if (!added.isEmpty() && !removed.isEmpty()) return prefix + removed + " → " + added;
  }
  return prefix + displayValue(before) + " → " + displayValue(after);
}

void addEntry(QListWidget* list, const AssetNames& names, const QString& id, const QString& detail) {
  const auto full = names.display(id);
  const auto metrics = list->fontMetrics();
  const auto title = metrics.elidedText(full, Qt::ElideMiddle, 260);
  auto* item = new QListWidgetItem(title + " · " + metrics.elidedText(detail, Qt::ElideRight, 640), list);
  item->setToolTip(Qt::convertFromPlainText(full + " · " + detail + "\n" + id));
}
bool flushFirst(const app::WindowBulk& r) {
  return r.job.empty() && r.action != "purge" && r.action != "restore";
}
}  // namespace

int renderBulkPlan(QListWidget* list, QLabel* totals, const AssetNames& names, const am::metadata::Json& rows) {
  int changes = 0, same = 0, failed = 0, omitted = 0;
  for (const auto& row : rows) {
    const auto id = text(row.at("asset_id").get<std::string>());
    if (row.at("outcome") == "change") {
      if (++changes > 200) { ++omitted; continue; }
      QStringList fields;
      for (const auto& value : row.at("values")) fields << describeValue(value);
      addEntry(list, names, id, fields.join(" · "));
    } else if (row.at("outcome") == "no_op") ++same;
    else {
      ++failed;
      addEntry(list, names, id, problem(row.at("message_id").get<std::string>()));
    }
  }
  if (omitted) list->addItem(BulkController::tr("%1 more assets").arg(omitted));
  totals->setText(BulkController::tr("%1 of %2 will change, %3 unchanged, %4 errors or skips")
                      .arg(changes).arg(rows.size()).arg(same).arg(failed));
  return changes;
}

BulkController::BulkController(MainWindow* w) : QObject(w), window(w), drafts(w->drafts) {
  dialog = new QDialog(w);
  dialog->setObjectName("bulkProgress");
  dialog->setWindowTitle(tr("Bulk edit"));
  auto* layout = new QVBoxLayout(dialog);
  status = new QLabel;
  status->setObjectName("bulkStatus");
  status->setTextFormat(Qt::PlainText);
  status->setWordWrap(true);
  status->setMinimumWidth(status->fontMetrics().horizontalAdvance(tr("Unsuccessful and unprocessed assets")));
  layout->addWidget(status);
  bar = new QProgressBar;
  bar->setAccessibleName(tr("Assets processed"));
  layout->addWidget(bar);
  summary = new QLabel;
  summary->setObjectName("bulkSummary");
  summary->setTextFormat(Qt::PlainText);
  summary->setWordWrap(true);
  layout->addWidget(summary);
  errors = new QListWidget;
  errors->setObjectName("bulkFailures");
  errors->setAccessibleName(tr("Unsuccessful and unprocessed assets"));
  errors->setWordWrap(true);
  layout->addWidget(errors, 1);
  layout->addStretch();
  auto* buttons = new QHBoxLayout;
  layout->addLayout(buttons);
  selectButton = new QPushButton(tr("Select these"));
  selectButton->setObjectName("selectFailures");
  buttons->addWidget(selectButton);
  buttons->addStretch();
  cancelButton = new QPushButton(tr("Cancel"));
  cancelButton->setObjectName("bulkCancel");
  buttons->addWidget(cancelButton);
  connect(selectButton, &QPushButton::clicked, this, [this] {
    window->catalog->selectIds(unsuccessful, current.action == "restore" || current.action == "purge");
    dialog->close();
  });
  connect(cancelButton, &QPushButton::clicked, this, [this] {
    if (!busy()) { dialog->close(); return; }
    cancel.request_stop();
    stop.request_stop();
    cancelButton->setEnabled(false);
    status->setText(tr("Cancelling…"));
  });
  auto button = [&](QString label, QString name) {
    auto* b = new QPushButton(label);
    b->setObjectName(name);
    b->hide();
    w->statusBar()->addPermanentWidget(b);
    return b;
  };
  showButton = button(tr("Show progress"), "showBulk");
  trashStatus = new QLabel;
  trashStatus->setObjectName("trashStatus");
  trashStatus->hide();
  w->statusBar()->addPermanentWidget(trashStatus);
  undoButton = button(tr("Undo"), "undoTrash");
  connect(showButton, &QPushButton::clicked, dialog, [this] {
    bringForward(dialog);
  });
  connect(undoButton, &QPushButton::clicked, this, [this] {
    if (busy() || undo.empty()) return;
    app::WindowBulk r;
    r.action = "restore";
    r.ids = undo;
    begin(std::move(r));
  });
  connect(drafts, &DraftQueue::progress, this, &BulkController::launch, Qt::QueuedConnection);
}

BulkController::~BulkController() {
  stop.request_stop();
  worker.waitForDone();
}

void BulkController::reset() {
  dialog->hide();
  for (auto* b : {undoButton, showButton}) b->hide();
  trashStatus->hide();
  undo.clear();
  unsuccessful.clear();
}

bool BulkController::available(std::string_view id) const {
  if (busy() || !drafts->editable() || window->catalog->traversing()) return false;
  auto* catalog = window->catalog;
  const auto scope = catalog->searchBar->query.value("trash", "exclude");
  const bool trash = scope == "only";
  if (id == "library.empty_trash") return trash && catalog->searchBar->query.value("scope", "library") == "library";
  if (catalog->foreignSelection()) return false;
  const int count = catalog->selectionCount();
  if (scope == "include") {
    for (const auto& index : catalog->selection->selectedRows())
      if (catalog->model->row(index.row()).trashed) return false;
  }
  if (id == "asset.bulk") return !trash && count >= 2;
  if (id == "asset.trash") return !trash && count > 0;
  return (id == "asset.restore" || id == "asset.purge") && trash && count > 0;
}

void BulkController::review(app::WindowBulk request, std::function<void()> accepted) {
  if (available("asset.bulk")) begin(std::move(request), std::move(accepted));
}

void BulkController::reviewManager(app::WindowBulk request) {
  if (busy() || !drafts->editable() || !window->catalog->inspector->flushInputs()) return;
  begin(std::move(request));
}

bool BulkController::editLibrary(am::metadata::Request request, std::function<void(QString)> done) {
  if (editing || closing || window->finishing || !drafts->editable()) return false;
  editing = true;
  window->refresh();
  window->libraryWorker.start([this, owner = window->owner, request = std::move(request), done = std::move(done)] {
    auto result = app::edit_metadata(*owner, request);
    QMetaObject::invokeMethod(this, [this, done, result = std::move(result)] {
      editing = false;
      if (result) {
        drafts->reloadValues();
        window->catalog->reload();
        window->catalog->searchBar->refreshIndex();
      }
      window->refresh();
      done(result ? QString() : problem(result.error().message_id));
      if (!busy()) emit finished();
    });
  });
  return true;
}

void BulkController::execute(std::string_view id) {
  if (!available(id)) return;
  auto* catalog = window->catalog;
  app::WindowBulk r;
  if (id != "library.empty_trash")
    for (const auto& index : catalog->selection->selectedRows())
      r.ids.push_back(catalog->model->row(index.row()).id.toStdString());
  if (id != "library.empty_trash" && r.ids.empty()) return;
  if (id == "asset.bulk") {
    if (!catalog->inspector->editBulk(r)) return;
  } else if (id == "asset.trash") r.action = "trash";
  else if (id == "asset.restore") r.action = "restore";
  else { inspect(std::move(r)); return; }
  begin(std::move(r));
}

int BulkController::dirtyCount(const app::WindowBulk& r) const {
  return static_cast<int>(std::count_if(r.ids.begin(), r.ids.end(),
      [&](const auto& id) { return drafts->entries.contains(text(id)); }));
}

void BulkController::inspect(app::WindowBulk request) {
  if (busy()) return;
  inspecting = true;
  window->refresh();
  window->libraryWorker.start([this, root = window->libraryPath.toStdU16String(),
                               library = window->libraryId.toStdString(), request] {
    auto contents = app::inspect_trash(root, library, request.ids);
    QMetaObject::invokeMethod(this, [this, request, contents = std::move(contents)]() mutable {
      inspecting = false;
      window->refresh();
      if (!contents) { window->warn(problem(contents.error().message_id), contents.error().message_id); return; }
      auto r = std::move(*contents);
      if (r.ids.empty()) { window->statusBar()->showMessage(tr("Trash is empty.")); return; }
      auto title = request.ids.empty() ? tr("Empty Trash") : tr("Delete Permanently");
      if (!request.job.empty()) {
        r.job = request.job;
        r.skipped = request.skipped;
        r.ids = request.ids;
      }
      const auto bytes = dataSizeText(double(r.bytes)) + ", " + QLocale().toString(static_cast<qulonglong>(r.bytes));
      QStringList notes;
      if (const int n = dirtyCount(r))
        notes << tr("Unwritten changes to %Ln assets will be discarded.", nullptr, n);
      notes << tr("This cannot be undone.");
      rules::Question box(window, "trashConfirm", title,
          tr("Permanently delete %Ln assets (%1 bytes)?", nullptr, int(r.ids.size())).arg(bytes), notes, title);
      if (!box.exec()) return;
      r.confirmed = true;
      begin(std::move(r));
    });
  });
}

void BulkController::begin(app::WindowBulk request, std::function<void()> accepted) {
  if (busy() || window->finishing || !drafts->editable()) return;
  const int dirty = flushFirst(request) && window->config.data.write_changes == "manual" ? dirtyCount(request) : 0;
  if (request.action == "trash" && request.job.empty() && window->config.data.ask_before_trash) {
    const int count = int(request.ids.size());
    const auto title = window->catalog->model->row(window->catalog->selection->selectedRows().first().row()).title;
    QStringList notes{count == 1 ? tr("You can restore it from Trash.") : tr("You can restore them from Trash.")};
    if (dirty) {
      notes << tr("Changes to %Ln assets will be written first.", nullptr, dirty)
            << tr("Assets whose changes cannot be written will be skipped.");
    }
    rules::Question question(window, "moveToTrash", tr("Move to Trash"),
        count == 1 ? tr("Move “%1” to Trash?").arg(title.isEmpty() ? tr("Untitled asset") : title)
                   : tr("Move %Ln assets to Trash?", nullptr, count),
        notes, dirty ? tr("Write and Move to Trash") : tr("Move to Trash"), {},
        dirty ? rules::Question::Cancel : rules::Question::Primary);
    auto* skip = !window->options.safe && window->config.canSave(File::ui)
        ? question.addCheckBox(tr("Don't ask again")) : nullptr;
    if (!question.exec()) return;
    if (skip && skip->isChecked()) {
      window->config.data.ask_before_trash = false;
      window->save(File::ui);
    }
  } else if (dirty) {
    if (!rules::ask(window, "bulkEdit", tr("Unwritten Changes"),
          tr("Write changes to %Ln selected assets before continuing?", nullptr, dirty),
          tr("Assets whose changes cannot be written will be skipped."), tr("Write and Continue"))) return;
  }
  preparing = true;
  onAccept = std::move(accepted);
  current = std::move(request);
  if (current.action == "trash" || current.action == "restore" || current.action == "purge") {
    undo.clear();
    undoButton->hide();
    trashStatus->hide();
  }
  stop = {};
  cancel = {};
  unsuccessful.clear();
  errors->clear();
  errors->hide();
  summary->hide();
  selectButton->hide();
  status->setText(current.ids.size() == 1 ? tr("Preparing 1 asset…") :
                                           tr("Preparing %1 assets…").arg(current.ids.size()));
  bar->setRange(0, 0);
  bar->show();
  cancelButton->setText(tr("Cancel"));
  cancelButton->setEnabled(true);
  showButton->setText(tr("Show progress"));
  showButton->show();
  dialog->setWindowTitle(current.action == "trash" ? tr("Move to Trash") :
                         current.action == "restore" ? tr("Restore") :
                         current.action == "purge" ? tr("Delete Permanently") : tr("Bulk edit"));
  dialog->resize(450, dialog->sizeHint().height());
  dialog->show();
  window->refresh();
  if (flushFirst(current))
    for (const auto& id : current.ids) drafts->enqueue(text(id));
  launch();
}

void BulkController::launch() {
  if (!preparing || !drafts->drained()) return;
  preparing = false;
  names = {};
  haveNames = false;
  status->setToolTip({});
  if (flushFirst(current)) {
    std::erase_if(current.ids, [&](const auto& id) {
      if (!drafts->entries.contains(text(id))) return false;
      current.skipped.push_back(id);
      return true;
    });
  }
  if (current.job.empty() && current.action.find('.') != std::string::npos) {
    if (stop.stop_requested()) {
      dialog->hide();
      window->refresh();
      if (!busy()) emit finished();
      return;
    }
    showPlan();
    return;
  }
  startJob();
}

void BulkController::showPlan() {
  inspecting = true;
  dialog->hide();
  showButton->hide();
  auto* review = new QDialog(window);
  review->setAttribute(Qt::WA_DeleteOnClose);
  review->setWindowModality(Qt::WindowModal);
  review->setObjectName("bulkPlan");
  review->setWindowTitle(tr("Review changes"));
  auto* layout = new QVBoxLayout(review);
  auto* totals = new QLabel(tr("Checking selected assets…"));
  totals->setObjectName("planTotals");
  totals->setTextFormat(Qt::PlainText);
  totals->setWordWrap(true);
  layout->addWidget(totals);
  auto* list = new QListWidget;
  list->setAccessibleName(tr("Planned changes and errors"));
  list->setWordWrap(true);
  layout->addWidget(list);
  auto* note = new QLabel(tr("The job checks each asset again. File checksums and storage errors are checked during writing."));
  note->setWordWrap(true);
  layout->addWidget(note);
  auto* start = new QPushButton(tr("Start changes"));
  start->setObjectName("startBulk");
  start->setEnabled(false);
  auto* back = new QPushButton(tr("Cancel"));
  back->setDefault(true);
  auto* buttons = new QHBoxLayout;
  layout->addLayout(buttons);
  buttons->addStretch();
  buttons->addWidget(start);
  buttons->addWidget(back);
  connect(back, &QPushButton::clicked, review, &QDialog::reject);
  connect(start, &QPushButton::clicked, review, &QDialog::accept);
  connect(review, &QDialog::finished, this, [this](int answer) {
    inspecting = false;
    auto accepted = std::exchange(onAccept, {});
    if (answer == QDialog::Accepted) {
      auto remember = [this](const app::WindowBulk& part) {
        if (part.action != "meta.set" || part.args.value("field", "") != "sources" || !part.args.contains("add")) return;
        drafts->rememberSourceKind(part.args.at("add").value("kind", ""));
      };
      remember(current);
      for (const auto& part : current.additional) remember(part);
      if (accepted) accepted();
      dialog->show();
      showButton->show();
      startJob();
    } else {
      stop.request_stop();
      window->refresh();
    }
  });
  review->resize(540, 420);
  review->open();
  auto root = window->libraryPath.toStdU16String();
  auto library = window->libraryId.toStdString();
  auto token = stop.get_token();
  auto guard = QPointer<QDialog>(review);
  window->libraryWorker.start([=, this, request = current] {
    auto result = app::review_bulk(root, library, request, token);
    auto loaded = readAssetNames(root, library, selectionIds(request));
    QMetaObject::invokeMethod(this, [=, this, plan = std::move(result)] {
      if (!guard || token.stop_requested()) return;
      if (!plan) { totals->setText(problem(plan.error().message_id)); return; }
      names = loaded;
      haveNames = true;
      const int changes = renderBulkPlan(list, totals, names, plan->rows);
      if (request.keptInTrash) {
        auto message = tr("Rewrites %1 asset files. No undo.").arg(changes) + "\n" +
                       tr("%1 assets in Trash keep the old value").arg(*request.keptInTrash);
        if (request.link) message += "\n" + tr("Synonyms are linked before the job starts.");
        totals->setText(totals->text() + "\n" + message);
      }
      start->setEnabled(changes > 0);
      auto* timer = new QTimer(guard);
      auto check = [=, this, instance = plan->instance, generation = plan->generation] {
        timer->stop();
        window->libraryWorker.start([=, this] {
          auto reader = app::CatalogSession::open(root, {}, token);
          bool stale = true;
          if (reader && reader->library_id() == library) {
            auto info = reader->info(token);
            stale = !info || info->at("index_instance") != instance || info->at("index_generation") != generation;
          }
          QMetaObject::invokeMethod(this, [=] {
            if (!guard || token.stop_requested()) return;
            if (stale) note->setText(tr("Library changed since this plan. Cancel and review again for updated counts."));
            else timer->start(1000);
          });
        });
      };
      connect(timer, &QTimer::timeout, guard, check);
      check();
    });
  });
}

am::metadata::BulkObserver BulkController::observer() {
  return [this, hook = window->options.beforeBulk](const am::metadata::BulkStep& step) {
    if (step.completed) {
      QMetaObject::invokeMethod(this, [this, step] {
        // Never pump a queued draft into an asset that was just purged.
        if (step.purged) drafts->discard(text(step.asset));
        if (drafts->ownsBulkJob(step.job)) {
          if (outstanding.waiting(step.asset)) {
            outstanding.completed(step.asset, step.revision);
            if (!outstanding.waiting(step.asset)) {
              ++completed;
              bar->setRange(0, static_cast<int>(assetCount));
              bar->setValue(static_cast<int>(completed));
            }
          }
          drafts->completed(step.asset, step.revision);
        }
        else drafts->pump();
      });
      return;
    }
    {
      const std::lock_guard lock(progressMutex);
      latest = step;
      waiting = false;
      postProgress();
    }
    if (hook) hook(step.index, step.stop);
  };
}

am::metadata::BulkHook BulkController::resourceHook() {
  return [this](std::string_view stage, size_t) {
    if (stage != "acquiring" && stage != "acquired") return;
    // serial_bulk guarantees that only one handler can own this step.
    const std::lock_guard lock(progressMutex);
    waiting = stage == "acquiring";
    postProgress();
  };
}

void BulkController::postProgress() {
  if (std::exchange(posted, true)) return;
  QMetaObject::invokeMethod(this, [this] {
    std::optional<am::metadata::BulkStep> step;
    bool pending;
    {
      const std::lock_guard lock(progressMutex);
      step = latest;
      pending = waiting;
      posted = false;
    }
    if (!step || !drafts->ownsBulkJob(step->job)) return;
    if (pending) showWaiting();
    else updateProgress(step->index, step->total, text(step->asset));
  });
}

void BulkController::showWaiting() {
  if (!running || stop.stop_requested()) return;
  status->setText(tr("Waiting for resources…"));
  bar->setRange(0, 0);
  emit activityChanged();
}

void BulkController::startJob() {
  running = true;
  outstanding = app::BulkTargets(current);
  completed = 0;
  assetCount = outstanding.size();
  drafts->setBulk(true, outstanding);
  window->refresh();
  worker.start([this, owner = window->owner, request = current, token = stop.get_token(), abandon = cancel.get_token(),
                lookup = !haveNames, root = window->libraryPath.toStdU16String()] {
    const auto& library = owner->library_id();
    if (lookup) {
      auto labels = readAssetNames(root, library, selectionIds(request));
      QMetaObject::invokeMethod(this, [this, labels = std::move(labels)] { names = labels; });
    }
    QElapsedTimer elapsed;
    elapsed.start();
    const auto count = std::uint64_t(request.ids.size() + request.skipped.size());
    AM_LOG(info, "gui", "job.start", "Job started",
           {{"kind", request.action}, {"assets", count}, {"library_id", library}});
    auto result = app::run_bulk(*owner, request, token, abandon, [this](app::BulkTargets targets) {
      QMetaObject::invokeMethod(this, [this, targets = std::move(targets)]() mutable {
        drafts->setBulk(true, std::move(targets));
        showWaiting();
      });
    });
    AM_LOG(info, "gui", "job.finish", "Job finished",
           {{"kind", request.action}, {"assets", count}, {"library_id", library},
            {"outcome", result ? result->state : std::string("failed")}, {"duration_ms", std::int64_t(elapsed.elapsed())}},
           result ? nullptr : &result.error());
    QMetaObject::invokeMethod(this, [this, result = std::move(result)]() mutable { complete(std::move(result)); });
  });
}

void BulkController::updateProgress(size_t n, size_t total, const QString& id) {
  if (!running || stop.stop_requested()) return;
  const auto title = names.display(id);
  status->setText(tr("%1 of %2 · %3").arg(n + 1).arg(total).arg(status->fontMetrics().elidedText(title, Qt::ElideMiddle, 340)));
  status->setToolTip(Qt::convertFromPlainText(title + "\n" + id));
  bar->setRange(0, static_cast<int>(assetCount));
  bar->setValue(static_cast<int>(completed));
  emit activityChanged();
}

void BulkController::report(const app::BulkResult& result) {
  QMap<QString, int> counts;
  // A resumed job's checkpoint also includes earlier runs.
  const std::set<std::string> submitted(current.ids.begin(), current.ids.end());
  std::set<std::string> changed;
  for (const auto& row : result.rows) {
    auto id = row.at("asset_id").get<std::string>();
    auto state = text(row.at("outcome").get<std::string>());
    ++counts[state];
    if (state == "changed") {
      changed.insert(id);
      if (current.action == "trash") undo.push_back(id);
      if (!submitted.contains(id)) continue;
      if (current.action == "purge") drafts->discard(text(id));
    } else if (state != "no_op") {
      unsuccessful.insert(text(id));
      const auto code = row.value("message_id", "am.catalog.error");
      const auto item = names.display(text(id)) + "\n" + problem(code);
      addEntry(errors, names, text(id), problem(code));
      window->recordMessage(item, am::log::Level::warning, code);
    }
  }
  for (const auto& id : result.remaining) {
    unsuccessful.insert(text(id));
    addEntry(errors, names, text(id), changed.contains(id) ? tr("Some changes were not written") : tr("Not processed"));
  }
  const bool failed = result.state == "failed";
  status->setText(tr("%1 · %2 remaining")
      .arg(result.state == "cancelled" ? tr("Cancelled") : result.state == "succeeded" ? tr("Finished") :
           failed ? tr("Job failed") : tr("Stopped")).arg(result.remaining.size()));
  if (failed && !result.message_id.empty()) status->setText(status->text() + "\n" + problem(result.message_id));
  window->recordMessage(status->text(), failed ? am::log::Level::error : am::log::Level::info);
  summary->setText(tr("Changed %1 · No change %2 · Skipped %3 · Conflict %4 · Failed %5")
                   .arg(counts["changed"]).arg(counts["no_op"]).arg(counts["skipped"])
                   .arg(counts["conflict"]).arg(counts["failed"]));
  summary->show();
  if (!unsuccessful.isEmpty()) {
    errors->show();
    selectButton->show();
    dialog->resize(540, 340);
  }
  if (current.action == "trash" && !undo.empty()) {
    window->setStatus(trashStatus, tr("Moved %1 to Trash").arg(undo.size()));
    trashStatus->show();
    undoButton->show();
  }
  if (unsuccessful.empty() && result.state == "succeeded" &&
      (current.action == "trash" || current.action == "restore" || current.action == "purge")) dialog->hide();
}

void BulkController::complete(am::Result<app::BulkResult> result) {
  bar->hide();
  status->setToolTip({});
  cancelButton->setText(tr("Close"));
  cancelButton->setEnabled(true);
  showButton->setText(tr("Show results"));
  if (result) report(*result);
  else {
    status->setText(problem(result.error().message_id));
    window->recordMessage(status->text(), am::log::Level::error, result.error().message_id);
    dialog->show();
  }
  running = false;
  emit activityChanged();
  drafts->setBulk(false);
  drafts->reloadValues();
  window->catalog->reload();
  window->catalog->searchBar->refreshIndex();
  window->refresh();
  if (!busy()) emit finished();
}

QString BulkController::activity() const {
  const auto progress = running && bar->maximum() > 0
      ? tr("%1 of %2").arg(bar->value() + 1).arg(bar->maximum()) : status->text();
  return dialog->windowTitle() + " · " + progress;
}

bool BulkController::finish(bool wait) {
  if (closing || inspecting) return false;
  if (editing && !preparing && !running) {
    QEventLoop loop;
    connect(this, &BulkController::finished, &loop, &QEventLoop::quit);
    loop.exec(wait ? QEventLoop::AllEvents : QEventLoop::ExcludeUserInputEvents);
  }
  if (!busy()) return true;
  closing = true;
  if (wait && running) {
    QEventLoop loop;
    connect(this, &BulkController::finished, &loop, &QEventLoop::quit);
    loop.exec(wait ? QEventLoop::AllEvents : QEventLoop::ExcludeUserInputEvents);
  }
  if (busy()) {
    window->owner->stop();
    stop.request_stop();
    if (preparing) {
      preparing = false;
      dialog->hide();
      if (!editing) { closing = false; return true; }
    }
    cancelButton->setEnabled(false);
    QEventLoop loop;
    connect(this, &BulkController::finished, &loop, &QEventLoop::quit);
    loop.exec(wait ? QEventLoop::AllEvents : QEventLoop::ExcludeUserInputEvents);
  }
  closing = false;
  return true;
}
