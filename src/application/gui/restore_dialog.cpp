#include "restore_dialog.hpp"

#include "catalog.hpp"
#include "draft_queue.hpp"
#include "job_center.hpp"
#include "search.hpp"
#include "translations.hpp"
#include "window.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QCoreApplication>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
namespace backup = am::backup;
QString text(const std::string& value) { return QString::fromStdString(value); }
QLabel* note(QString value = {}) {
  auto* label = new QLabel(value);
  label->setWordWrap(true);
  label->setTextFormat(Qt::PlainText);
  return label;
}
QTreeWidget* table(QString title, QStringList headers, QString id) {
  auto* tree = new QTreeWidget;
  tree->setAccessibleName(title);
  tree->setObjectName(id);
  tree->setRootIsDecorated(false);
  tree->setAlternatingRowColors(true);
  tree->setHeaderLabels(headers);
  tree->header()->setSectionResizeMode(QHeaderView::Stretch);
  tree->setMinimumHeight(tree->fontMetrics().height() * 5);
  return tree;
}
QCheckBox* consent(QVBoxLayout* form, QString title, QString id) {
  auto* box = new QCheckBox(title);
  box->setObjectName(id);
  form->addWidget(box);
  return box;
}
QStringList policies() {
  return {QCoreApplication::translate("RestoreDialog", "Skip"), QCoreApplication::translate("RestoreDialog", "Replace"),
          QCoreApplication::translate("RestoreDialog", "Keep both")};
}
std::string action(int i) { return i == 1 ? "replace" : i == 2 ? "copy" : "skip"; }
}  // namespace

QVBoxLayout* RestoreDialog::page() {
  auto* scroll = new QScrollArea;
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  auto* body = new QWidget;
  scroll->setWidget(body);
  pages->addWidget(scroll);
  return new QVBoxLayout(body);
}
QLineEdit* RestoreDialog::pathField(QVBoxLayout* layout, QString label, QString id) {
  auto* buddy = new QLabel(label);
  layout->addWidget(buddy);
  auto* line = new QHBoxLayout;
  layout->addLayout(line);
  auto* edit = new QLineEdit;
  edit->setObjectName(id);
  buddy->setBuddy(edit);
  line->addWidget(edit);
  auto* browse = new QPushButton(tr("&Browse…"));
  browse->setAutoDefault(false);
  line->addWidget(browse);
  connect(browse, &QPushButton::clicked, this, [this, edit] {
    auto path = QFileDialog::getExistingDirectory(this, tr("Choose folder"), edit->text());
    if (!path.isEmpty()) edit->setText(path);
  });
  return edit;
}

RestoreDialog::RestoreDialog(MainWindow* w) : QDialog(w), window(w) {
  setObjectName("restoreDialog");
  setWindowTitle(tr("Restore"));
  setAttribute(Qt::WA_DeleteOnClose);
  resize(720, 520);
  auto* layout = new QVBoxLayout(this);
  heading = note();
  auto font = heading->font();
  font.setBold(true);
  font.setPointSizeF(font.pointSizeF() * 1.2);
  heading->setFont(font);
  layout->addWidget(heading);
  pages = new QStackedWidget;
  pages->setObjectName("restoreSteps");
  layout->addWidget(pages, 1);
  auto* first = page();
  source = pathField(first, tr("Backup &folder"), "restoreSource");
  first->addWidget(note(tr("Choose the folder containing backup-manifest.json.")));
  info = note();
  info->setObjectName("restoreInfo");
  info->setTextInteractionFlags(Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
  first->addWidget(info);
  first->addStretch();

  auto* second = page();
  level = new QComboBox;
  level->setObjectName("restoreLevel");
  level->setAccessibleName(tr("Verification level"));
  level->addItems({tr("Copied · check sizes"), tr("Structure · read ZIP manifests"),
                   tr("Content · check SHA-256 hashes"), tr("Trial restore · build and verify a temporary library")});
  level->setCurrentIndex(2);
  second->addWidget(level);
  verifyButton = new QPushButton(tr("&Verify backup"));
  verifyButton->setObjectName("verifyBackup");
  second->addWidget(verifyButton);
  issues = table(tr("Verification findings"), {tr("Asset"), tr("Finding")}, "restoreIssues");
  second->addWidget(issues, 1);
  connect(level, &QComboBox::currentIndexChanged, this, [this] {
    verified = false;
    issues->clear();
    status->clear();
    refresh();
  });
  connect(verifyButton, &QPushButton::clicked, this, &RestoreDialog::verify);

  auto* third = page();
  fresh = new QRadioButton(tr("Restore to a &New Library"));
  fresh->setObjectName("restoreNew");
  fresh->setChecked(true);
  third->addWidget(fresh);
  newPanel = new QWidget;
  auto* path = new QVBoxLayout(newPanel);
  destination = pathField(path, tr("New or empty &destination folder"), "restoreDestination");
  third->addWidget(newPanel);
  selected = new QRadioButton(tr("Restore &Selected Assets"));
  selected->setObjectName("restoreSelected");
  third->addWidget(selected);
  access = note();
  third->addWidget(access);
  selectionPanel = new QWidget;
  auto* selection = new QVBoxLayout(selectionPanel);
  assets = table(tr("Assets to restore"), {tr("Asset"), tr("Location")}, "restoreAssets");
  selection->addWidget(assets, 1);
  auto* conflicts = new QHBoxLayout;
  auto* all = new QPushButton(tr("Select all"));
  conflicts->addWidget(all);
  connect(all, &QPushButton::clicked, this, [this] {
    QSignalBlocker block(assets);
    for (int i = 0; i < assets->topLevelItemCount(); ++i) assets->topLevelItem(i)->setCheckState(0, Qt::Checked);
    refresh();
  });
  auto* label = new QLabel(tr("On &conflict"));
  conflicts->addWidget(label);
  policy = new QComboBox;
  policy->setObjectName("conflictPolicy");
  policy->addItems(policies());
  label->setBuddy(policy);
  conflicts->addWidget(policy);
  selection->addLayout(conflicts);
  userdata = consent(selection, tr("Include related &user data (keep existing values)"), "restoreUserdata");
  third->addWidget(selectionPanel, 1);
  third->addStretch();
  connect(selected, &QRadioButton::toggled, this, &RestoreDialog::refresh);
  connect(assets, &QTreeWidget::itemChanged, this, &RestoreDialog::refresh);
  connect(destination, &QLineEdit::textChanged, this, &RestoreDialog::refresh);

  auto* fourth = page();
  summary = note();
  summary->setObjectName("restoreSummary");
  fourth->addWidget(summary);
  planRows = table(tr("Restore plan"), {tr("Asset"), tr("Comparison"), tr("Action")}, "restorePlan");
  fourth->addWidget(planRows, 1);
  recalculate = new QPushButton(tr("Update plan"));
  recalculate->setObjectName("updateRestorePlan");
  fourth->addWidget(recalculate);
  connect(recalculate, &QPushButton::clicked, this, [this] { runRestore(false); });
  partial = consent(fourth, tr("I accept the missing assets in this incomplete backup"), "allowPartial");
  skip = consent(fourth, tr("Skip the listed damaged assets"), "skipDamaged");
  foreign = consent(fourth, tr("I confirm this backup is from another library"), "confirmForeign");
  replace = consent(fourth, tr("I confirm replacement of the listed assets"), "confirmReplace");
  for (auto* box : {partial, skip, foreign, replace}) connect(box, &QCheckBox::toggled, this, &RestoreDialog::refresh);

  auto* last = page();
  receipt = note();
  receipt->setObjectName("restoreReceipt");
  last->addWidget(receipt);
  results = table(tr("Restore details"), {tr("Asset"), tr("Result")}, "restoreResults");
  last->addWidget(results, 1);
  selectTrash = new QPushButton(tr("Select in Trash"));
  last->addWidget(selectTrash);
  connect(selectTrash, &QPushButton::clicked, this, [this] {
    accept();
    window->catalog->selectIds(trashed, true);
  });

  status = note();
  status->setObjectName("restoreStatus");
  layout->addWidget(status);
  progress = new QProgressBar;
  progress->setAccessibleName(tr("Restore progress"));
  progress->hide();
  layout->addWidget(progress);
  auto* buttons = new QHBoxLayout;
  layout->addLayout(buttons);
  cancel = new QPushButton(tr("Cancel"));
  cancel->setObjectName("restoreCancel");
  cancel->setAutoDefault(false);
  buttons->addWidget(cancel);
  buttons->addStretch();
  back = new QPushButton(tr("&Back"));
  back->setObjectName("restoreBack");
  buttons->addWidget(back);
  next = new QPushButton;
  next->setObjectName("restoreNext");
  next->setDefault(true);
  buttons->addWidget(next);
  connect(back, &QPushButton::clicked, this, [this] { go(static_cast<Page>(pages->currentIndex() - 1)); });
  connect(next, &QPushButton::clicked, this, &RestoreDialog::advance);
  connect(cancel, &QPushButton::clicked, this, [this] {
    if (!operation) reject();
    else {
      operation->request_stop();
      status->setText(tr("Stopping…"));
      cancel->setEnabled(false);
    }
  });
  debounce.setSingleShot(true);
  debounce.setInterval(200);  // Hypothesis: wait for a pause in typing before reading the manifest.
  connect(source, &QLineEdit::textChanged, this, [this] {
    info->clear();
    copy = titles = Json();
    verified = false;
    review = {};
    status->clear();
    refresh();
    debounce.start();
  });
  connect(&debounce, &QTimer::timeout, this, &RestoreDialog::inspect);
  // Finish handling Return in the line edit before moving focus to Cancel.
  connect(source, &QLineEdit::returnPressed, this, [this] {
    if (operation || !copy.is_null()) return;
    debounce.stop();
    QTimer::singleShot(0, this, [this] {
      if (!operation && copy.is_null() && !debounce.isActive() && isVisible()) inspect();
    });
  });
  connect(w->jobsWindow, &JobCenter::activityChanged, this, &RestoreDialog::refresh);
  go(Folder);
}

RestoreDialog::~RestoreDialog() {
  if (operation) operation->request_stop();
  worker.waitForDone();
}

void RestoreDialog::go(Page step) {
  const QStringList names{tr("Choose a backup"), tr("Verify backup"), tr("Choose what to restore"),
                          tr("Review the plan"), tr("Restore results")};
  pages->setCurrentIndex(step);
  heading->setText(tr("%1 of 5   %2").arg(step + 1).arg(names.at(step)));
  status->clear();
  back->setVisible(step != Folder && step != Finish);
  next->setText(step == Plan ? tr("&Restore") : step == Finish ?
                (fresh->isChecked() ? tr("&Open Library") : tr("&Select in catalog")) : tr("&Next"));
  cancel->setText(step == Finish ? tr("Close") : tr("Cancel"));
  refresh();
  QWidget* focus[] = {source, level, fresh, planRows, next};
  focus[step]->setFocus();
}

void RestoreDialog::refresh() {
  bool busy = operation.has_value();
  const int step = pages->currentIndex();
  pages->setEnabled(!busy);
  back->setEnabled(!busy);
  progress->setVisible(busy);
  selected->setEnabled(window->hasLibrary() && window->jobsWindow->writable());
  access->setText(!window->hasLibrary() ? tr("Open a writable library to restore selected assets.")
                                        : window->options.safe ? tr("Safe mode. Selected restore is disabled.")
                                        : !window->jobsWindow->writable() ? tr("The open library is read-only.") : QString{});
  access->setVisible(!access->text().isEmpty());
  newPanel->setVisible(fresh->isChecked());
  selectionPanel->setVisible(selected->isChecked());
  bool allow = false;
  if (step == Folder) allow = !copy.is_null();
  if (step == Verify) allow = verified;
  if (step == Choose) {
    if (fresh->isChecked()) allow = QDir::isAbsolutePath(destination->text());
    else if (selected->isEnabled())
      for (int i = 0; !allow && i < assets->topLevelItemCount(); ++i)
        allow = assets->topLevelItem(i)->checkState(0) == Qt::Checked;
  }
  if (step == Plan) {
    allow = !stale && (fresh->isChecked() || selected->isEnabled());
    for (auto* box : {partial, skip, foreign, replace}) allow &= box->isHidden() || box->isChecked();
    recalculate->setVisible(stale);
  }
  if (step == Finish) allow = fresh->isChecked() || !restored.isEmpty();
  next->setVisible(step != Finish || allow);
  next->setEnabled(!busy && allow);
}

void RestoreDialog::advance() {
  switch (pages->currentIndex()) {
    case Folder: go(Verify); if (!verified) verify(); break;
    case Verify: go(Choose); break;
    case Choose:
      review.conflicts.clear();
      runRestore(false);
      break;
    case Plan: runRestore(true); break;
    case Finish:
      accept();
      if (fresh->isChecked()) window->openLibrary(destination->text(), text(copy.at("library_id").get<std::string>()));
      else window->catalog->selectIds(restored, false);
      break;
  }
}

void RestoreDialog::launch(Work work, std::function<void(const backup::Outcome&)> done) {
  if (operation) return;
  operation.emplace();
  progress->setRange(0, 0);
  refresh();
  cancel->setFocus();
  backup::CommonOptions common;
  common.stop = operation->get_token();
  if (window->options.configureBackup) window->options.configureBackup(common);
  worker.start([this, task = std::move(work), state = review, common, done = std::move(done)]() mutable {
    QElapsedTimer last;
    last.start();
    common.hooks.progress = [this, &last](std::string_view stage, quint64 count, quint64 total) {
      if (!total || (count && count != total && last.elapsed() < 100)) return;  // Hypothesis: limit UI notifications.
      last.restart();
      QMetaObject::invokeMethod(this, [this, count, total, applying = stage == "restore"] {
        if (!operation || operation->stop_requested()) return;
        status->setText((applying ? tr("Restoring · %1 of %2") : tr("Checking · %1 of %2")).arg(count).arg(total));
        progress->setRange(0, 100);
        progress->setValue(static_cast<int>(100.0 * double(count) / double(total)));
      });
    };
    auto result = task(common, state);
    QMetaObject::invokeMethod(this, [this, state = std::move(state), result = std::move(result), done = std::move(done)] {
      operation.reset();
      cancel->setEnabled(true);
      if (closeAfter) {
        QDialog::reject();
        if (quitAfter) QTimer::singleShot(0, window, &QWidget::close);
        return;
      }
      review = std::move(state);
      refresh();
      if (!result) {
        status->setText(result.error().code == am::Errc::cancelled ? tr("Cancelled") : guiMessage(result.error()));
        if (pages->currentIndex() == Folder) source->setFocus();
        return;
      }
      if (result->status == backup::Status::refused || result->status == backup::Status::invalid_arguments) {
        status->setText(result->diagnostics.empty() ? tr("Cannot restore this selection.") : guiMessage(result->diagnostics.front()));
        return;
      }
      status->clear();
      done(*result);
      refresh();
      if (next->isEnabled()) next->setFocus();
    });
  });
}

bool RestoreDialog::confirmStop() {
  if (closeAfter) return true;
  QMessageBox box(QMessageBox::Question, tr("Stop and close?"),
                  tr("Stop at the next safe point? Already restored individual assets will stay in the library."),
                  QMessageBox::NoButton, this);
  box.setObjectName("stopRestore");
  auto* stop = box.addButton(tr("Stop and close"), QMessageBox::AcceptRole);
  auto* stay = box.addButton(tr("Stay"), QMessageBox::RejectRole);
  box.setDefaultButton(stay);
  box.setEscapeButton(stay);
  box.exec();
  if (box.clickedButton() != stop) return false;
  if (operation) {
    closeAfter = true;
    operation->request_stop();
    status->setText(tr("Stopping…"));
    cancel->setEnabled(false);
  }
  return true;
}
bool RestoreDialog::closeForWindow() {
  if (operation && !confirmStop()) return false;
  if (operation) {
    quitAfter = true;
    return false;
  }
  QDialog::reject();
  return true;
}
void RestoreDialog::reject() {
  if (operation && !confirmStop()) return;
  if (!operation) QDialog::reject();
}

void RestoreDialog::inspect() {
  if (source->text().isEmpty()) return;
  if (!QDir::isAbsolutePath(source->text())) {
    status->setText(tr("Enter an absolute folder path."));
    return;
  }
  status->setText(tr("Reading backup…"));
  launch([root = source->text().toStdU16String()](const auto& options, Review&) -> Result {
    auto value = backup::inspect_copy(root, options);
    if (!value) return value.error();
    backup::Outcome out;
    out.value = std::move(*value);
    return out;
  }, [this](const auto& out) {
    copy = out.value;
    review.manifest_digest = copy["manifest_digest"].get<std::string>();
    auto library = text(copy.value("name", ""));
    if (!library.isEmpty()) library += " · ";
    info->setText(tr("Library   %1\nCreated   %2\n%3 · %4 assets · %5 missing")
                  .arg(library + text(copy["library_id"].get<std::string>()), localTime(text(copy["created_at"].get<std::string>())),
                       copy["completeness"] == "complete" ? tr("Complete") : tr("Incomplete"))
                  .arg(copy["assets"].size()).arg(copy["failed"].size()));
  });
}

QString RestoreDialog::name(const std::string& id) const {
  const auto title = titles.is_object() ? text(titles.value(id, "")) : QString{};
  return title.isEmpty() ? text(id) : title;
}
void RestoreDialog::verify() {
  verified = false;
  issues->clear();
  status->setText(tr("Checking backup…"));
  launch([root = source->text().toStdU16String(), depth = level->currentIndex()](const auto& options, Review&) -> Result {
    backup::VerifyOptions checking;
    static_cast<backup::CommonOptions&>(checking) = options;
    checking.level = static_cast<backup::Level>(depth);
    if (checking.level != backup::Level::trial) return backup::verify_for_review(root, checking);
    QTemporaryDir temp;
    if (!temp.isValid()) return am::Error::make(am::Errc::io_error, "Temporary folder").id("am.backup.io_error");
    checking.work = temp.filePath("trial").toStdU16String();
    return backup::verify_for_review(root, checking);
  }, [this](const backup::Outcome& out) {
    const auto& data = out.value;
    if (data.value("manifest_digest", "") != review.manifest_digest) {
      status->setText(out.diagnostics.empty() ? tr("The backup changed. Choose the folder again.") : guiMessage(out.diagnostics.front()));
      return;
    }
    titles = data.value("titles", Json::object());
    auto issue = [&](const std::string& id, const QString& reason) {
      auto* row = new QTreeWidgetItem(issues, {name(id), reason});
      row->setToolTip(0, text(id));
    };
    for (const auto& r : copy.at("failed")) issue(r["asset_id"], tr("Missing from backup"));
    if (data.contains("known_source_damage"))
      for (const auto& id : data["known_source_damage"]) issue(id, tr("Source damage"));
    if (data.contains("damaged_assets"))
      for (const auto& id : data["damaged_assets"]) issue(id, tr("Backup damaged or missing"));
    if (data.contains("extra_files"))
      for (const auto& path : data["extra_files"]) issue(path, tr("Extra file · ignored"));
    verified = data.value("verified", false);
    if (!verified) {
      status->setText(tr("Verification failed. Choose an intact backup."));
      return;
    }
    status->setText(issues->topLevelItemCount() ? tr("Checked with findings. Review the list before continuing.")
                                               : tr("Verification passed."));
    const bool showPassed = issues->topLevelItemCount() == 0;
    QSignalBlocker block(assets);
    assets->clear();
    for (const auto& r : copy.at("assets")) {
      const auto id = r.at("asset_id").get<std::string>();
      if (showPassed) issue(id, tr("Passed"));
      auto* item = new QTreeWidgetItem(assets, {name(id), r["placement"] == "trash" ? tr("Trash") : tr("Library")});
      item->setCheckState(0, Qt::Unchecked);
      item->setData(0, Qt::UserRole, text(id));
      item->setToolTip(0, text(id));
    }
  });
}

void RestoreDialog::runRestore(bool writing) {
  const bool whole = fresh->isChecked();
  if (!whole && !window->jobsWindow->writable()) return;
  backup::RestoreAssetsOptions chosen;
  chosen.with_userdata = userdata->isChecked();
  chosen.on_conflict = "skip";  // Related user data never overwrites existing values.
  chosen.allow_other_library = !writing || foreign->isChecked();
  chosen.dry_run = !writing;
  chosen.yes = !writing || replace->isChecked();
  if (!whole) {
    for (int i = 0; i < assets->topLevelItemCount(); ++i) {
      auto* item = assets->topLevelItem(i);
      if (item->checkState(0) != Qt::Checked) continue;
      auto id = item->data(0, Qt::UserRole).toString();
      chosen.asset_ids.push_back(id.toStdString());
      auto conflict = review.conflicts.try_emplace(id.toStdString(), action(policy->currentIndex())).first;
      if (writing && conflict->second == "replace" &&
          (window->drafts->changeCount(id) || window->owner->bulk_pending(id.toStdString()))) {
        status->setText(tr("Finish editing %1 before replacing it, or choose Keep both.").arg(name(id.toStdString())));
        return;
      }
    }
  }
  backup::RestoreOptions freshOptions;
  freshOptions.allow_partial = partial->isChecked();
  freshOptions.skip_damaged = skip->isChecked();
  if (!writing) review.approved = Json();
  status->setText(writing ? tr("Rechecking the plan…") : tr("Preparing the plan…"));
  launch([root = source->text().toStdU16String(), target = destination->text().toStdU16String(), owner = window->owner,
          chosen, whole, freshOptions](const backup::CommonOptions& options, Review& state) mutable -> Result {
    if (whole) {
      static_cast<backup::CommonOptions&>(freshOptions) = options;
      return backup::restore_reviewed(root, target, freshOptions, state);
    }
    static_cast<backup::CommonOptions&>(chosen) = options;
    backup::Outcome output;
    auto saved = owner->write([&](am::catalog::Catalog& catalog) -> am::Result<void> {
      auto result = backup::restore_reviewed(root, catalog, chosen, state);
      if (!result) return result.error();
      output = std::move(*result);
      return {};
    });
    if (!saved) return saved.error();
    return output;
  }, [this, writing](const backup::Outcome& result) {
    if (result.value.value("dry_run", false)) showPlan(result.value, writing);
    else showResult(result);
  });
}

void RestoreDialog::showPlan(const Json& document, bool changed) {
  bool whole = fresh->isChecked();
  review.approved = whole ? document.at("plan") : document;
  planRows->clear();
  stale = false;
  int add = 0, replaced = 0, skipped = 0;
  auto row = [&](const std::string& id, const QString& reason, const QString& what) {
    auto* item = new QTreeWidgetItem(planRows, {name(id), reason, what});
    item->setToolTip(0, text(id));
    return item;
  };
  if (whole) {
    const auto& plan = review.approved;
    add = plan.at("add").get<int>();
    for (const auto& missing : plan.at("failed")) {
      row(missing["asset_id"], tr("Missing"), tr("Skip"));
      ++skipped;
    }
    QSet<QString> omitted;
    for (const auto& damaged : plan.at("damaged")) {
      omitted.insert(text(damaged["asset_id"]));
      row(damaged["asset_id"], tr("Damaged"), tr("Skip"));
      ++skipped;
    }
    for (const auto& asset : copy.at("assets")) {
      const auto id = asset.at("asset_id").get<std::string>();
      if (!omitted.contains(text(id))) row(id, asset["placement"] == "trash" ? tr("Trash") : tr("Library"), tr("Add"));
    }
    partial->setVisible(copy.at("completeness") == "partial");
    skip->setVisible(!plan.at("damaged").empty());
  } else {
    partial->hide();
    skip->hide();
    for (const auto& r : document.at("assets")) {
      const auto id = r.at("asset_id").get<std::string>();
      const auto decision = r.at("action").get<std::string>();
      const bool conflict = r.at("class") == "conflict";
      if (decision == "replace") ++replaced;
      else if (decision == "restore" || decision == "copy") ++add;
      else ++skipped;
      auto* item = row(id, conflict ? tr("Conflict") : decision == "none" ? tr("Identical") :
                     decision == "restore" ? tr("Absent") : tr("Damaged"),
                     conflict ? QString{} : decision == "restore" ? tr("Add") : tr("Skip"));
      if (!conflict) continue;
      auto* choice = new QComboBox;
      choice->addItems(policies());
      choice->setAccessibleName(tr("Conflict action for %1").arg(name(id)));
      choice->setCurrentIndex(decision == "replace" ? 1 : decision == "copy" ? 2 : 0);
      planRows->setItemWidget(item, 2, choice);
      connect(choice, &QComboBox::currentIndexChanged, this, [this, id](int index) {
        review.conflicts[id] = action(index);
        stale = true;
        refresh();
      });
    }
  }
  planRows->setHeaderLabels({tr("Asset"), whole ? tr("Location") : tr("Comparison"), tr("Action")});
  planRows->setVisible(planRows->topLevelItemCount() > 0);
  // A new library never touches the open one, so its origin needs no consent.
  foreign->setVisible(!whole && window->hasLibrary() && text(copy.at("library_id").get<std::string>()) != window->libraryId);
  replace->setVisible(replaced != 0);
  for (auto* box : {replace, foreign, skip, partial}) box->setChecked(false);
  auto message = tr("Add %1   ·   Replace %2   ·   Skip %3").arg(add).arg(replaced).arg(skipped);
  if (whole) message += tr("\nNew library in %1\nUser data will be restored.").arg(destination->text());
  else if (document.contains("userdata")) {
    const auto count = document.at("userdata").at("inserted").get<int>();
    message += count == 1 ? tr("\nUser data · add one row, keep existing values")
                          : tr("\nUser data · add %1 rows, keep existing values").arg(count);
  }
  summary->setText(message);
  go(Plan);
  if (changed) status->setText(tr("The library changed. Review the new plan before restoring."));
}

void RestoreDialog::showResult(const backup::Outcome& outcome) {
  const auto& document = outcome.value;
  auto message = outcome.status == backup::Status::success ? tr("Restore complete") : tr("Restore incomplete");
  if (fresh->isChecked()) {
    message += tr("\n%1 assets restored to %2").arg(document.at("restored").get<int>()).arg(destination->text());
    for (int i = 0; i < planRows->topLevelItemCount(); ++i) {
      auto* entry = planRows->topLevelItem(i);
      new QTreeWidgetItem(results, {entry->text(0), entry->text(2) == tr("Add") ? tr("Restored") : tr("Skipped")});
    }
  } else {
    for (const auto& row : document.at("assets")) {
      const auto result = row.at("result").get<std::string>();
      const auto id = row.at("asset_id").get<std::string>();
      if (row.contains("restored_asset_id") || result == "identical")
        (row.at("target_placement") == "trash" ? trashed : restored).insert(text(row.value("restored_asset_id", id)));
      auto detail = result == "restored" || result == "replaced"
                        ? (row["action"] == "replace" ? tr("Replaced") : row["action"] == "copy" ? tr("Restored as a copy") : tr("Restored"))
                        : result == "identical" ? tr("Identical") : result == "cancelled" ? tr("Cancelled") : tr("Skipped");
      if (row.contains("problem")) detail = guiMessage(row["problem"].value("message_id", ""));
      new QTreeWidgetItem(results, {name(id), detail});
    }
    if (document.contains("userdata_error")) message += "\n" + guiMessage(document.value("userdata_error", ""));
    else if (document.contains("userdata")) {
      const auto count = document.at("userdata").at("inserted").get<int>();
      message += count == 1 ? tr("\nUser data · one row added") : tr("\nUser data · %1 rows added").arg(count);
    }
    window->catalog->reload();
    window->catalog->searchBar->refreshIndex();
    window->drafts->reloadValues();
    window->readLibrary(true);
  }
  if (document.contains("known_source_damage")) message += tr("\nThe original library contained damaged assets.");
  receipt->setText(message);
  results->setVisible(results->topLevelItemCount() > 0);
  selectTrash->setVisible(!trashed.isEmpty());
  go(Finish);
}
