#include "icons.hpp"
#include "window_rules.hpp"
#include "asset_model.hpp"
#include "source_input.hpp"
#include "tag_manager.hpp"
#include "separate_window.hpp"
#include "translations.hpp"
#include "bulk_controller.hpp"
#include "window.hpp"
#include "catalog.hpp"
#include "draft_queue.hpp"
#include "file_actions.hpp"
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
#include <QHeaderView>
#include <QTableWidget>
#include <QDialogButtonBox>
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
    for (const auto& [key, item] : value.items()) {
      if (key == "id" || key == "field_id") continue;
      members << (key == "file_ref" ? fieldTypeLabel("file_ref") : displayValue(item));
    }
    return members.join(" · ");
  }
  return text(value.dump());
}

QString describeValue(const Json& change, const QSet<QString>& fileFields) {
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
  auto describe = [&](const Json& value) {
    // A string that happens to look like a UUID is still user text.
    if (value.contains("field_id") && fileFields.contains(text(value.value("field_id", ""))))
      return fieldTypeLabel("file_ref");
    return displayValue(value);
  };
  return prefix + describe(before) + " → " + describe(after);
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
QString retryDescription(const app::WindowBulk& part) {
  const auto& a = part.action;
  const auto& args = part.args;
  const auto field = args.value("field", "");
  auto name = text(field);
  if (a.starts_with("field.")) {
    const auto defs = part.frozen.value("window_definitions", Json::object());
    name = text(defs.value(field, args.value("definition", Json::object())).value("name", field));
  }
  if (a.starts_with("tag.")) name = BulkController::tr("Tags");
  if (a.starts_with("category.")) name = BulkController::tr("Categories");
  if (!name.isEmpty() && !a.starts_with("field.")) name = (name.left(1).toUpper() + name.mid(1)).replace('_', ' ');
  auto value = [&](const char* key) {
    return displayValue(args.value(key, Json(nullptr)), a.starts_with("category.") ? " / " : ", ");
  };
  QString change;
  bool replaces = false;
  if (a.starts_with("suggestion.")) {
    change = describeValue({{"action", a}}, {});
    if (a == "suggestion.confirm")
      for (const auto& item : part.frozen.at("items"))
        for (const auto& entry : item.at("selected")) {
          auto target = Json::parse(entry.value("target_json", ""), nullptr, false);
          if (!target.is_object()) continue;
          const auto key = target.value("field", "");
          replaces |= key != "tags" && key != "authors" && key != "links" && key != "categories";
        }
  } else if (a == "restore") change = BulkController::tr("Restore from Trash");
  else if (a == "field.propagate") {
    change = BulkController::tr("Update the embedded definition of “%1”").arg(name);
    replaces = true;
  } else if (a.ends_with(".clear")) change = BulkController::tr("Clear “%1”, including newer values").arg(name);
  else if (args.contains("confirm")) change = BulkController::tr("Confirm source · %1").arg(value("confirm"));
  else if (a.ends_with(".add") || args.contains("add"))
    change = BulkController::tr("%1 · Add “%2”").arg(name, value(args.contains("add") ? "add" : "value"));
  else if (a.ends_with(".remove") || args.contains("remove"))
    change = BulkController::tr("%1 · Remove “%2”").arg(name, value(args.contains("remove") ? "remove" : "value"));
  else if (args.contains("to") || args.contains("branch_to"))
    change = BulkController::tr("%1 · Replace matching “%2” with “%3”")
        .arg(name, value("value"), value(args.contains("to") ? "to" : "branch_to"));
  else {
    auto next = value("value");
    if (args.contains("unit")) next += " " + value("unit");
    change = a.ends_with(".replace") && args.at("value").empty()
                 ? BulkController::tr("Clear “%1”, including newer values").arg(name)
                 : BulkController::tr("Set “%1” to “%2”").arg(name, next);
    replaces = !a.ends_with(".replace") || !args.at("value").empty();
  }
  const auto n = part.owners->size();
  change = n == 1 ? BulkController::tr("%1 · 1 asset").arg(change)
                  : BulkController::tr("%1 · %2 assets").arg(change, QString::number(n));
  if (replaces) change += "\n" + BulkController::tr("This replaces newer values for the affected fields.");
  return change;
}
}  // namespace

int renderBulkPlan(QTableWidget* table, QLabel* totals, const AssetNames& names, const Json& rows,
                   QString verb, const QSet<QString>& fileFields) {
  table->setColumnCount(2);
  table->setHorizontalHeaderLabels({BulkController::tr("Asset"), BulkController::tr("Change")});
  table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  table->verticalHeader()->hide();
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setWordWrap(false);
  rules::styleView(table);
  auto add = [&](QString name, QString detail, QString id, bool warning) {
    int n = table->rowCount();
    table->insertRow(n);
    auto* title = new QTableWidgetItem(name);
    auto* change = new QTableWidgetItem(detail);
    const auto tip = plainTip(name + "\n" + detail + "\n" + id);
    title->setToolTip(tip);
    change->setToolTip(tip);
    if (warning) {
      change->setIcon(icons::get(icons::Name::TriangleAlert));
      change->setForeground(rules::warningColor(table->palette()));
    }
    table->setItem(n, 0, title);
    table->setItem(n, 1, change);
  };
  int same = 0, changes = 0, failed = 0;
  for (const auto& row : rows) {
    if (row.at("outcome") == "no_op") { ++same; continue; }
    if (row.at("outcome") == "change") { ++changes; continue; }
    ++failed;
    const auto id = text(row.value("asset_id", ""));
    QStringList fields{problem(row.value("message_id", ""))};
    if (row.contains("values"))
      for (const auto& v : row.at("values")) fields << describeValue(v, fileFields);
    add(names.display(id), fields.join(" · "), id, true);
  }
  int shown = 0;
  for (const auto& row : rows) {
    if (shown == 200) break;
    if (row.at("outcome") != "change") continue;
    ++shown;
    const auto id = text(row.value("asset_id", ""));
    QStringList fields;
    for (const auto& v : row.at("values")) fields << describeValue(v, fileFields);
    add(names.display(id), fields.join(" · "), id, false);
  }
  if (changes > shown) add(BulkController::tr("%1 more assets").arg(changes - shown), {}, {}, false);
  QStringList notes;
  if (same) {
    if (verb == "remove") notes << BulkController::tr("%1 already absent").arg(same);
    else if (verb == "clear") notes << BulkController::tr("%1 already empty").arg(same);
    else if (verb != "add" && verb != "set")
      // Replacing one value also skips the assets that never had it.
      notes << (same == 1 ? BulkController::tr("1 needs no change") : BulkController::tr("%1 need no change").arg(same));
    else notes << (same == 1 ? BulkController::tr("1 already has it") : BulkController::tr("%1 already have it").arg(same));
  }
  if (failed) notes << BulkController::tr("%1 cannot be changed").arg(failed);
  auto headline = !changes ? BulkController::tr("No assets will change") : changes == 1 ? BulkController::tr("1 asset will change") : BulkController::tr("%1 assets will change").arg(changes);
  totals->setText(notes.empty() ? headline : headline + "\n" + notes.join(" · "));
  return changes;
}

BulkController::BulkController(MainWindow* w) : QObject(w), window(w), drafts(w->drafts) {
  dialog = new QDialog(w);
  dialog->setObjectName("bulkProgress");
  dialog->setWindowTitle(tr("Bulk Edit"));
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
  errors->setMinimumHeight(errors->fontMetrics().height() * 5);
  layout->addWidget(errors, 1);
  rules::applySpacing(layout);
  auto* buttons = new QHBoxLayout;
  layout->addLayout(buttons);
  retryButton = new QPushButton(tr("Retry Failed"));
  retryButton->setObjectName("bulkRetryFailed");
  retryButton->setAccessibleName(retryButton->text());
  retryButton->setAutoDefault(false);
  buttons->addWidget(retryButton);
  retryButton->hide();
  connect(retryButton, &QPushButton::clicked, this, [this] { retry(resultJobs, false); });
  selectButton = new QPushButton(tr("Select These"));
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
  showButton = button(tr("Show Progress"), "showBulk");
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
  connect(drafts, &DraftQueue::progress, this, &BulkController::refreshRetry, Qt::QueuedConnection);
}

BulkController::~BulkController() {
  stop.request_stop();
  worker.waitForDone();
}

void BulkController::reset() {
  resultJobs.clear();
  resultState.clear();
  retryButton->hide();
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

void BulkController::reviewManager(app::WindowBulk request, Return resume) {
  if (busy() || !drafts->editable() || !window->catalog->inspector->flushInputs()) return;
  begin(std::move(request), {}, std::move(resume));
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
    return edit(r, catalog->inspector->bulkForm(r.ids.size()));
  } else if (id == "asset.trash") r.action = "trash";
  else if (id == "asset.restore") r.action = "restore";
  else { inspect(std::move(r)); return; }
  begin(std::move(r));
}

int BulkController::dirtyCount(const app::WindowBulk& r) const {
  return static_cast<int>(std::count_if(r.ids.begin(), r.ids.end(),
      [&](const auto& id) { return drafts->entries.contains(text(id)); }));
}

QString BulkController::retryReason(const app::WindowBulk& request) const {
  auto* center = window->jobsWindow;
  if (request.missing_definition) return tr("This job has no saved field definition. Review the assets in the catalog.");
  if (!center->writable()) return center->blocked.isEmpty() ? tr("This library is read-only.") : center->blocked;
  if (!drafts->editable() || busy() || center->pending || window->finishing)
    return tr("Wait for the current operation to finish.");
  for (const auto& id : request.ids)
    if (drafts->bulkPending(id) || drafts->reviewing(text(id)) || window->fileActions->busy(text(id)))
      return tr("Another operation is working on one of these assets.");
  return {};
}

void BulkController::refreshRetry() {
  if (resultJobs.empty()) return;
  // Parsing the original jobs is slow for large selections. Repeat it only
  // after a part appears in the history or is retried.
  const auto state = window->jobsWindow->retryState(resultJobs);
  if (state != resultState) {
    resultState = state;
    resultRetry = window->jobsWindow->retryFor(resultJobs);
  }
  const auto& request = resultRetry;
  retryButton->setVisible(!request.retry_of.empty());
  if (request.retry_of.empty()) return;
  const auto reason = retryReason(request);
  retryButton->setEnabled(reason.isEmpty());
  retryButton->setToolTip(reason);
}

void BulkController::retry(QStringList jobs, bool fromCenter) {
  auto request = window->jobsWindow->retryFor(jobs);
  if (request.retry_of.empty() || !retryReason(request).isEmpty()) return;
  if (!window->catalog->inspector->flushInputs()) return;
  if (request.action == "purge") return inspect(std::move(request));
  begin(std::move(request), {}, {}, fromCenter);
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
      if (r.ids.empty()) { window->statusBar()->showMessage(tr("Trash is empty."), rules::notificationMs); return; }
      auto title = request.ids.empty() ? tr("Empty Trash") : tr("Delete Permanently");
      if (!request.retry_of.empty() || !request.job.empty()) {
        request.bytes = r.bytes;
        r = std::move(request);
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

void BulkController::edit(app::WindowBulk original, std::function<bool(app::WindowBulk&)> form) {
  if (!form(original)) return;
  begin(original, {}, [this, original, form](bool) { edit(original, form); });
}

void BulkController::begin(app::WindowBulk request, std::function<void()> accepted, Return resume, bool fromCenter) {
  if (busy() || window->finishing || !drafts->editable()) return;
  const int dirty = flushFirst(request) && window->config.data.write_changes == "manual" ? dirtyCount(request) : 0;
  if (request.action == "trash" && request.job.empty() && window->config.data.ask_before_trash) {
    const int count = int(request.ids.size());
    const auto title = request.retry_of.empty()
        ? window->catalog->model->row(window->catalog->selection->selectedRows().first().row()).title
        : window->jobsWindow->rows.assets.display(text(request.ids.front()));
    QStringList notes{count == 1 ? tr("You can restore it from Trash.") : tr("You can restore them from Trash.")};
    if (dirty) {
      notes << tr("Changes to %Ln assets will be written first.", nullptr, dirty)
            << tr("Assets whose changes cannot be written will be skipped.");
    }
    rules::Question question(window, "moveToTrash", tr("Move to Trash"),
        count == 1 ? tr("Move “%1” to Trash?").arg(title.isEmpty() ? tr("Untitled asset") : title)
                   : tr("Move %Ln assets to Trash?", nullptr, count),
        notes, dirty ? tr("Write and Move to Trash") : tr("Move to Trash"), {},
        dirty || !request.retry_of.empty() ? rules::Question::Cancel : rules::Question::Primary);
    auto* skip = !window->options.safe && window->config.canSave(File::ui)
        ? question.addCheckBox(tr("Don't ask again")) : nullptr;
    if (!question.exec()) return;
    if (skip && skip->isChecked()) {
      window->config.data.ask_before_trash = false;
      window->save(File::ui);
    }
  } else if (fromCenter && request.action != "trash") {
    QStringList notes{retryDescription(request)};
    for (const auto& part : request.additional) notes << retryDescription(part);
    if (dirty)
      notes << tr("Changes to %Ln assets will be written first.", nullptr, dirty)
            << tr("Assets whose changes cannot be written will be skipped.");
    rules::Question question(window->jobsWindow, "bulkRetryQuestion", tr("Retry Failed"),
        request.ids.size() == 1 ? tr("Retry changes on 1 asset?") :
                                  tr("Retry changes on %1 assets?").arg(request.ids.size()),
        notes, dirty ? tr("Write and Retry") : tr("Retry Failed"));
    if (!question.exec()) return;
  } else if (dirty) {
    if (!rules::ask(window, "bulkEdit", tr("Unwritten Changes"),
          tr("Write changes to %Ln selected assets before continuing?", nullptr, dirty),
          tr("Assets whose changes cannot be written will be skipped."), tr("Write and Continue"))) return;
  }
  if (!request.retry_of.empty() && !retryReason(request).isEmpty()) return;
  resultJobs.clear();
  resultState.clear();
  retryButton->hide();
  preparing = true;
  onAccept = std::move(accepted);
  returnToForm = std::move(resume);
  originalIds = request.ids;
  current = std::move(request);
  emit activityChanged();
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
  cancelButton->setDefault(false);
  cancelButton->setEnabled(true);
  showButton->setText(tr("Show Progress"));
  showButton->show();
  dialog->setWindowTitle(current.action == "trash" ? tr("Move to Trash") :
                         current.action == "restore" ? tr("Restore") :
                         current.action == "purge" ? tr("Delete Permanently") : tr("Bulk Edit"));
  dialog->layout()->activate();
  rules::sizeToContents(*dialog);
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
  if (current.retry_of.empty() && current.job.empty() && current.action.find('.') != std::string::npos) {
    if (stop.stop_requested()) {
      dialog->hide();
      showButton->hide();
      returnToForm = {};
      onAccept = {};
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
  review->setWindowTitle(tr("Review Changes"));
  auto* layout = new QVBoxLayout(review);
  rules::applySpacing(layout);
  auto verbOf = [](const app::WindowBulk& part) -> QString {
    if (part.args.contains("remove") || part.action.ends_with(".remove")) return "remove";
    if (part.args.contains("add") || part.action.ends_with(".add")) return "add";
    if (part.action.ends_with(".clear")) return "clear";
    if (part.action.ends_with(".set") && !part.args.contains("confirm")) return "set";
    return "other";
  };
  auto verb = verbOf(current);
  bool safe = verb == "add" || verb == "set";
  for (const auto& part : current.additional) {
    const auto op = verbOf(part);
    if (op != verb) verb = "mixed";
    if (op != "add" && op != "set") safe = false;
  }
  auto* totals = new QLabel(tr("Checking selected assets…"));
  totals->setObjectName("planTotals");
  totals->setTextFormat(Qt::PlainText);
  totals->setWordWrap(true);
  layout->addWidget(totals);
  auto* list = new QTableWidget;
  list->setObjectName("planChanges");
  list->setMinimumHeight(7 * list->fontMetrics().height());
  list->setAccessibleName(tr("Planned changes and errors"));
  list->setWordWrap(true);
  layout->addWidget(list);
  auto* note = new QLabel(tr("The job checks each asset again. File checksums and storage errors are checked during writing."));
  note->setWordWrap(true);
  layout->addWidget(note);
  auto* again = new QPushButton(tr("Check Again"));
  again->setObjectName("checkAgain");
  again->setAutoDefault(false);
  again->hide();
  layout->addWidget(again, 0, Qt::AlignLeft);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
  auto* start = buttons->addButton(tr("Change Assets"), QDialogButtonBox::AcceptRole);
  start->setObjectName("startBulk");
  start->setEnabled(false);
  start->setAutoDefault(false);
  auto* cancelPlan = buttons->button(QDialogButtonBox::Cancel);
  cancelPlan->setDefault(true);
  auto* back = new QPushButton(tr("Back"));
  back->setObjectName("planBack");
  back->setAutoDefault(false);
  auto* footer = new QHBoxLayout;
  layout->addLayout(footer);
  footer->addWidget(back);
  back->setVisible(bool(returnToForm));
  footer->addStretch();
  footer->addWidget(buttons);
  connect(back, &QPushButton::clicked, review, [review] { review->done(2); });
  connect(again, &QPushButton::clicked, review, [review] { review->done(3); });
  connect(buttons, &QDialogButtonBox::rejected, review, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, review, &QDialog::accept);
  connect(review, &QDialog::finished, this, [this](int answer) {
    inspecting = false;
    auto accepted = std::exchange(onAccept, {});
    auto resume = std::exchange(returnToForm, {});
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
      emit activityChanged();
      window->refresh();
      if (answer == 2 || answer == 3) {
        auto request = current;
        request.ids = originalIds;
        request.skipped.clear();
        QTimer::singleShot(0, this, [this, request, answer, resume, accepted] {
          if (window->finishing || busy()) return;
          if (resume && (answer == 2 || request.keptInTrash)) resume(answer == 3);
          else begin(request, accepted, resume);
        });
      }
    }
  });
  review->resize(rules::formWidth, 420);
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
      if (!plan) { totals->setText(problem(plan.error().message_id)); start->setToolTip(totals->text()); return; }
      names = loaded;
      haveNames = true;
      QSet<QString> fileFields;
      for (const auto& def : drafts->definitions)
        if (def.value("type", "") == "file_ref") fileFields.insert(text(def.value("id", "")));
      const int changes = renderBulkPlan(list, totals, names, plan->rows, verb, fileFields);
      list->setVisible(list->rowCount() > 0);
      start->setText(verb == "clear" ? (changes == 1 ? tr("Clear on 1 Asset") : tr("Clear on %1 Assets").arg(changes)) :
                     verb == "remove" ? (changes == 1 ? tr("Remove from 1 Asset") : tr("Remove from %1 Assets").arg(changes)) :
                     changes == 1 ? tr("Change 1 Asset") : tr("Change %1 Assets").arg(changes));
      // QDialogButtonBox caches the width of the initial, shorter caption.
      start->setMinimumWidth(start->sizeHint().width());
      buttons->setMinimumWidth(start->sizeHint().width() + cancelPlan->sizeHint().width() + 2 * rules::gap);
      layout->activate();
      if (!changes) start->setToolTip(tr("There are no changes to write."));
      if (safe && changes) start->setDefault(true);
      if (!request.keptInTrash && changes) totals->setText(totals->text() + "\n" + tr("This cannot be undone."));
      if (request.keptInTrash) {
        auto message = tr("Rewrites %1 asset files. No undo.").arg(changes) + "\n" +
                       tr("%1 assets in Trash keep the old value").arg(*request.keptInTrash);
        if (request.link) message += "\n" + tr("Synonyms are linked before the job starts.");
        totals->setText(totals->text() + "\n" + message);
      }
      start->setEnabled(changes > 0);
      if (list->isHidden()) {
        // Recalculate after Qt has removed the hidden table's minimum height.
        QTimer::singleShot(0, guard, [guard, layout] {
          layout->invalidate();
          layout->activate();
          rules::sizeToContents(*guard);
        });
      }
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
            if (stale) { note->setText(tr("Library changed since this plan.")); again->show(); }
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
  if (result.state == "succeeded")
    for (const auto& job : result.jobs) resultJobs.append(text(job));
  QSet<QString> unchanged;
  // A resumed job's checkpoint also includes earlier runs.
  const std::set<std::string> submitted(current.ids.begin(), current.ids.end());
  std::set<std::string> changed;
  for (const auto& row : result.rows) {
    auto id = row.at("asset_id").get<std::string>();
    auto state = text(row.at("outcome").get<std::string>());
    if (state == "no_op") unchanged.insert(text(id));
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
  const bool failed = result.state == "failed" || result.state == "resource_error";
  QStringList notes;
  if (result.state != "succeeded") {
    notes << (result.state == "cancelled" ? tr("Cancelled") : failed ? tr("Job failed") : tr("Stopped"));
    notes << tr("%1 remaining").arg(result.remaining.size());
    if (!result.message_id.empty()) notes << problem(result.message_id);
  }
  int partial = 0;
  unchanged.subtract(unsuccessful);
  for (const auto& id : changed) {
    unchanged.remove(text(id));
    if (unsuccessful.contains(text(id))) ++partial;
  }
  const auto count = changed.size();
  QString headline;
  if (current.action == "trash") headline = count == 1 ? tr("1 asset moved to Trash") : tr("%1 assets moved to Trash").arg(count);
  else if (current.action == "restore") headline = count == 1 ? tr("1 asset restored") : tr("%1 assets restored").arg(count);
  else if (current.action == "purge") headline = count == 1 ? tr("1 asset deleted") : tr("%1 assets deleted").arg(count);
  else headline = count == 1 ? tr("1 asset changed") : tr("%1 assets changed").arg(count);
  if (partial) notes << tr("%1 partially changed").arg(partial);
  if (unsuccessful.size() > partial) notes << tr("%1 not changed").arg(unsuccessful.size() - partial);
  if (!unchanged.empty()) notes << tr("%1 needed no changes").arg(unchanged.size());
  status->setText(headline);
  summary->setText(notes.join(" · "));
  summary->setVisible(!notes.empty());
  window->recordMessage(headline + " " + summary->text(), failed ? am::log::Level::error : am::log::Level::info);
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
  cancelButton->setDefault(true);
  cancelButton->setEnabled(true);
  showButton->setText(tr("Show Results"));
  if (result) report(*result);
  else if (result.error().message_id == "am.bulk.field_removed" ||
           result.error().message_id == "am.bulk.field_changed") {
    status->setText(result.error().message_id == "am.bulk.field_removed"
        ? tr("Field “%1” was removed from the library.").arg(text(result.error().ctx.detail))
        : tr("The definition of “%1” has changed.").arg(text(result.error().ctx.detail)));
    summary->setText(tr("No bulk changes were applied. Review the fields in the catalog."));
    summary->show();
    dialog->show();
  } else {
    status->setText(tr("Job failed") + " · " + problem(result.error().message_id));
    summary->setText(tr("The job stopped early. Some assets may not have been processed."));
    summary->show();
    window->recordMessage(status->text(), am::log::Level::error, result.error().message_id);
    dialog->show();
  }
  dialog->layout()->activate();
  if (errors->isHidden()) rules::sizeToContents(*dialog);
  running = false;
  refreshRetry();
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
