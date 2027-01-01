#include "window_rules.hpp"
#include "restore_dialog.hpp"
#include <QUuid>

#include "catalog.hpp"
#include "am/application/catalog_session.hpp"
#include <QClipboard>
#include <QApplication>
#include <QShortcut>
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
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyle>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <filesystem>
#include <string>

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
  tree->header()->setStretchLastSection(false);
  tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
  tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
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
// Use the same read-only catalog lookup as the asset table, including
// off-screen rows and Trash. Never trust titles from a failed ZIP.
QHash<QString, QString> lossTitles(const backup::Json& data, const std::u16string& path,
                                   const std::string& library, std::stop_token stop) {
  QHash<QString, QString> names;
  std::vector<std::string> ids;
  const auto& plan = data.contains("plan") ? data.at("plan") : data;
  for (const auto* key : {"damaged_assets", "damaged", "failed", "assets"}) {
    if (!plan.contains(key) || !plan.at(key).is_array()) continue;
    for (const auto& row : plan.at(key)) {
      if (std::string_view(key) == "assets" && row.value("class", "") != "damaged") continue;
      auto id = row.at("asset_id").get<std::string>();
      names.insert(text(id), QString{});
      ids.push_back(std::move(id));
    }
  }
  if (ids.empty() || path.empty() || stop.stop_requested()) return names;
  auto session = app::CatalogSession::open(path, {}, stop);
  if (!session || session->library_id() != library) return names;
  // Service::view accepts up to 500 IDs per call.
  for (std::size_t i = 0; i < ids.size() && !stop.stop_requested(); i += 500) {
    const auto end = std::min(ids.size(), i + 500);
    auto view = session->view({ids.begin() + i, ids.begin() + end}, stop);
    if (!view) break;
    for (const auto& row : view->at("rows"))
      if (row.contains("title") && row.at("title").is_string())
        names[text(row.at("asset_id").get<std::string>())] = text(row.at("title").get<std::string>());
  }
  return names;
}
}  // namespace

QVBoxLayout* RestoreDialog::page() {
  auto* scroll = new QScrollArea;
  scroll->setAccessibleName(windowTitle());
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
  resize(rules::formWidth, 520);
  auto* layout = new QVBoxLayout(this);
  rules::applySpacing(layout);
  heading = note();
  heading->setTextFormat(Qt::RichText);
  layout->addWidget(heading);
  pages = new QStackedWidget;
  pages->setObjectName("restoreSteps");
  layout->addWidget(pages, 1);
  auto* first = page();
  source = pathField(first, tr("Backup &folder"), "restoreSource");
  rules::displayPath(source);
  info = note();
  info->setFrameShape(QFrame::StyledPanel);
  info->setMargin(rules::gap);
  info->setObjectName("restoreInfo");
  info->setTextInteractionFlags(Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
  first->addWidget(info);

  level = new QComboBox;
  level->setObjectName("restoreLevel");
  level->setAccessibleName(tr("Verification level"));
  auto addLevel = [&](QString name, backup::Level depth, QString description) {
    level->addItem(name, static_cast<int>(depth));
    level->setItemData(level->count() - 1, description, Qt::ToolTipRole);
  };
  addLevel(tr("File contents (recommended)"), backup::Level::content, tr("Check file hashes against the backup manifest."));
  addLevel(tr("File sizes only (fastest)"), backup::Level::copied, tr("Check for missing files and size changes."));
  addLevel(tr("Sizes and ZIP structure"), backup::Level::structure, tr("Check sizes and read ZIP manifests."));
  addLevel(tr("Trial restore (slowest)"), backup::Level::trial, tr("Build and verify a temporary library."));
  auto* verification = new QHBoxLayout;
  auto* levelLabel = new QLabel(tr("&Check"));
  levelLabel->setBuddy(level);
  verification->addWidget(levelLabel);
  level->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  level->setMinimumContentsLength(int(level->currentText().size()));
  verification->addWidget(level, 1);
  verifyButton = new QPushButton(tr("Check &Backup"));
  verifyButton->setObjectName("verifyBackup");
  verifyButton->setAutoDefault(false);
  first->addLayout(verification);
  issues = table(tr("Verification findings"), {tr("Asset"), tr("Finding")}, "restoreIssues");
  first->addWidget(issues, 1);
  first->addStretch(1);
  pages->setMinimumSize(verification->sizeHint().width() + 2 * level->fontMetrics().height(),
                        verification->sizeHint().height() + issues->minimumHeight() +
                        5 * level->fontMetrics().height());
  connect(level, &QComboBox::currentIndexChanged, this, [this] {
    verified = false;
    review.approved = Json();
    review.conflicts.clear();
    damaged.clear();
    assets->clear();
    issues->clear();
    status->clear();
    refresh();
  });
  connect(verifyButton, &QPushButton::clicked, this, &RestoreDialog::verify);

  auto* third = page();
  third->setAlignment(Qt::AlignTop);
  fresh = new QRadioButton(tr("Everything, as a &new library"));
  fresh->setObjectName("restoreNew");
  fresh->setChecked(true);
  third->addWidget(fresh);
  newPanel = new QWidget;
  auto* path = new QVBoxLayout(newPanel);
  destination = pathField(path, tr("New or empty &destination folder"), "restoreDestination");
  rules::displayPath(destination);
  third->addWidget(newPanel);
  selected = new QRadioButton(w->hasLibrary() ? tr("&Selected assets, into “%1”").arg(w->libraryLabel->text().replace("&", "&&")) : tr("&Selected assets"));
  selected->setObjectName("restoreSelected");
  third->addWidget(selected);
  access = note();
  third->addWidget(access);
  selectionPanel = new QWidget;
  auto* selection = new QVBoxLayout(selectionPanel);
  assets = table(tr("Assets to restore"), {tr("Asset"), tr("Location")}, "restoreAssets");
  selection->addWidget(assets, 1);
  auto* conflicts = new QHBoxLayout;
  auto* all = new QPushButton(tr("Select All"));
  all->setObjectName("restoreSelectAll");
  conflicts->addWidget(all);
  connect(all, &QPushButton::clicked, this, [this] {
    QSignalBlocker block(assets);
    for (int i = 0; i < assets->topLevelItemCount(); ++i) {
      auto* item = assets->topLevelItem(i);
      if (item->flags().testFlag(Qt::ItemIsUserCheckable)) item->setCheckState(0, Qt::Checked);
    }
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
  auto* frame = new QFrame;
  frame->setFrameShape(QFrame::StyledPanel);
  damageBox = frame;
  auto* lossesLayout = new QVBoxLayout(frame);
  rules::applySpacing(lossesLayout, rules::gap);
  damageText = note();
  auto* problemLine = new QHBoxLayout;
  auto* warning = new QLabel;
  warning->setPixmap(style()->standardIcon(QStyle::SP_MessageBoxWarning).pixmap(style()->pixelMetric(QStyle::PM_SmallIconSize)));
  problemLine->addWidget(warning, 0, Qt::AlignTop);
  problemLine->addWidget(damageText, 1);
  lossesLayout->addLayout(problemLine);
  showDamage = new QPushButton(tr("Show List"));
  showDamage->setObjectName("showDamaged");
  showDamage->setCheckable(true);
  lossesLayout->addWidget(showDamage, 0, Qt::AlignLeft);
  damageList = table(tr("Damaged assets"), {tr("Asset"), tr("Finding")}, "restoreDamage");
  lossesLayout->addWidget(damageList);
  connect(showDamage, &QPushButton::toggled, this, [this](bool visible) {
    damageList->setVisible(visible);
    showDamage->setText(visible ? tr("Hide List") : tr("Show List"));
  });
  third->addWidget(frame);
  third->addStretch();
  connect(selected, &QRadioButton::toggled, this, &RestoreDialog::refresh);
  connect(assets, &QTreeWidget::itemChanged, this, &RestoreDialog::refresh);
  connect(destination, &QLineEdit::textChanged, this, &RestoreDialog::refresh);

  auto* fourth = page();
  summary = note();
  summary->setObjectName("restoreSummary");
  fourth->addWidget(summary);
  folderNotice = new QWidget;
  folderNotice->setObjectName("restoreFolderNotice");
  auto* noticeLayout = new QVBoxLayout(folderNotice);
  noticeLayout->setContentsMargins(0, 0, 0, 0);
  noticeLayout->addWidget(note(tr("A previous restore may have been interrupted. Before deleting a folder yourself, check that no other restore is running.")));
  auto* folderRow = new QHBoxLayout;
  possibleFolders = new QComboBox;
  possibleFolders->setAccessibleName(tr("Possible restore folders and modification dates"));
  possibleFolders->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  folderRow->addWidget(possibleFolders, 1);
  auto* copyPath = new QPushButton(tr("Copy Path"));
  copyPath->setObjectName("copyRestorePath");
  connect(copyPath, &QPushButton::clicked, this, [this] {
    QApplication::clipboard()->setText(possibleFolders->currentData().toString());
  });
  connect(possibleFolders, &QComboBox::currentIndexChanged, this, [this] {
    possibleFolders->setToolTip(possibleFolders->currentData().toString());
  });
  folderRow->addWidget(copyPath);
  noticeLayout->addLayout(folderRow);
  fourth->addWidget(folderNotice);
  folderNotice->hide();
  planRows = table(tr("Restore plan"), {tr("Asset"), tr("Comparison"), tr("Action")}, "restorePlan");
  fourth->addWidget(planRows, 1);
  recalculate = new QPushButton(tr("Update Plan"));
  recalculate->setObjectName("updateRestorePlan");
  fourth->addWidget(recalculate, 0, Qt::AlignLeft);
  connect(recalculate, &QPushButton::clicked, this, [this] { runRestore(false); });
  partial = consent(fourth, tr("I accept the missing assets in this incomplete backup"), "allowPartial");
  skip = consent(fourth, tr("Skip the listed damaged assets"), "skipDamaged");
  withoutUserdata = consent(fourth, tr("Restore without collections and saved searches. They are damaged in this backup"),
                            "withoutUserdata");
  foreign = consent(fourth, tr("I confirm this backup is from another library"), "confirmForeign");
  replace = consent(fourth, tr("I confirm replacement of the listed assets"), "confirmReplace");
  for (auto* box : {partial, skip, withoutUserdata, foreign, replace}) connect(box, &QCheckBox::toggled, this, &RestoreDialog::refresh);

  auto* last = page();
  receipt = note();
  receipt->setObjectName("restoreReceipt");
  last->addWidget(receipt);
  results = table(tr("Restore details"), {tr("Asset"), tr("Result")}, "restoreResults");
  last->addWidget(results, 1);
  copyLosses = new QPushButton(tr("Copy &Losses"));
  copyLosses->setObjectName("copyRestoreLosses");
  last->addWidget(copyLosses, 0, Qt::AlignLeft);
  connect(copyLosses, &QPushButton::clicked, this, [this] {
    QApplication::clipboard()->setText(losses.join('\n'));
    status->setText(tr("Loss list copied."));
  });
  auto* shortcut = new QShortcut(QKeySequence::Copy, results);
  shortcut->setContext(Qt::WidgetShortcut);
  connect(shortcut, &QShortcut::activated, copyLosses, &QPushButton::click);
  selectTrash = new QPushButton(tr("Select in Trash"));
  last->addWidget(selectTrash, 0, Qt::AlignLeft);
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

  buttons->addStretch();
  back = new QPushButton(tr("&Back"));
  back->setObjectName("restoreBack");
  buttons->addWidget(back);
  next = new QPushButton;
  next->setObjectName("restoreNext");
  next->setDefault(true);
  for (auto* control : findChildren<QPushButton*>()) control->setAutoDefault(false);
  back->setAutoDefault(false);
  next->setAutoDefault(false);
  buttons->addWidget(verifyButton);
  buttons->addWidget(next);
  buttons->addWidget(cancel);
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
    damaged.clear();
    issues->clear();
    assets->clear();
    fresh->setEnabled(true);
    fresh->setChecked(true);
    userdata->setChecked(false);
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
  QStringList names{tr("1. Backup"), tr("2. What to Restore"), tr("3. Review"), tr("4. Result")};
  names[step] = "<b><u>" + names[step].toHtmlEscaped() + "</u></b>";
  pages->setCurrentIndex(step);
  heading->setText(names.join("  ›  "));
  if (step == Choose) showDamageSummary();
  status->clear();
  back->setVisible(step != Folder && step != Finish);
  next->setText(step == Plan ? tr("&Restore") : step == Finish ?
                (fresh->isChecked() ? tr("&Open Library") : tr("&Select in Catalog")) : tr("&Next"));
  cancel->setText(step == Finish ? tr("Close") : tr("Cancel"));
  refresh();
  QWidget* focus[] = {source, fresh->isEnabled() ? fresh : selected, planRows, next};
  focus[step]->setFocus();
}

void RestoreDialog::refresh() {
  bool busy = operation.has_value();
  const int step = pages->currentIndex();
  pages->setEnabled(!busy);
  back->setEnabled(!busy);
  progress->setVisible(busy);
  selected->setEnabled(window->hasLibrary() && window->jobsWindow->writable());
  // A running operation disables the pages. That says nothing about the backup.
  const bool canCreate = fresh->isEnabledTo(pages);
  access->setText(!window->hasLibrary() ? tr("Open a writable library to restore selected assets.")
                                        : window->options.safe ? tr("Safe mode. Selected restore is disabled.")
                                        : !window->jobsWindow->writable() ? tr("The open library is read-only.") : QString{});
  if (!canCreate) {
    access->setText(tr("Damaged library settings. Only selected assets can be restored to a writable library."));
    if (selected->isEnabled()) selected->setChecked(true);
  }
  access->setVisible(!access->text().isEmpty());
  newPanel->setVisible(fresh->isChecked() && canCreate);
  selectionPanel->setVisible(selected->isChecked());
  bool allow = false;
  info->setVisible(!copy.is_null());
  verifyButton->setVisible(step == Folder);
  verifyButton->setEnabled(!busy && !copy.is_null());
  verifyButton->setToolTip(copy.is_null() ? tr("Choose a valid backup folder first.") : QString{});
  const bool findings = issues->topLevelItemCount() > 0;
  issues->setVisible(findings);
  auto* first = static_cast<QVBoxLayout*>(issues->parentWidget()->layout());
  first->setStretch(first->count() - 1, findings ? 0 : 1);
  level->setToolTip(level->currentData(Qt::ToolTipRole).toString());
  if (step == Folder) allow = verified;
  verifyButton->setDefault(step == Folder && !verified);
  next->setDefault(step != Folder || verified);
  next->setToolTip(step == Folder && !verified ? tr("Check the backup first.") : QString{});
  if (step == Choose) {
    if (fresh->isChecked()) allow = fresh->isEnabled() && QDir::isAbsolutePath(destination->text());
    else if (selected->isEnabled())
      for (int i = 0; !allow && i < assets->topLevelItemCount(); ++i)
        allow = assets->topLevelItem(i)->checkState(0) == Qt::Checked;
  }
  if (step == Plan) {
    allow = canApply && !stale && (fresh->isChecked() || selected->isEnabled());
    for (auto* box : {partial, skip, withoutUserdata, foreign, replace}) allow &= box->isHidden() || box->isChecked();
    recalculate->setVisible(stale);
  }
  if (step == Finish) allow = fresh->isChecked() || !restored.isEmpty();
  next->setVisible(step != Finish || allow);
  next->setEnabled(!busy && allow);
}

void RestoreDialog::advance() {
  switch (pages->currentIndex()) {
    case Folder: go(Choose); break;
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
  const auto library = copy.is_object() ? copy.value("library_id", "") : std::string{};
  const auto path = window->hasLibrary() && window->libraryId == text(library)
                        ? window->libraryPath.toStdU16String() : std::u16string{};
  worker.start([this, task = std::move(work), state = review, common, path, library, done = std::move(done)]() mutable {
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
    QHash<QString, QString> names;
    if (result && !library.empty() && (result->value.contains("titles") || result->value.value("dry_run", false))) {
      names = lossTitles(result->value, path, library, common.stop);
      if (common.stop.stop_requested()) result = am::Error::make(am::Errc::cancelled, "Cancelled").id("am.backup.cancelled");
    }
    QMetaObject::invokeMethod(this, [this, state = std::move(state), result = std::move(result),
                                     names = std::move(names), done = std::move(done)] {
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
      if (result->value.contains("titles")) titles = result->value.at("titles");
      for (auto it = names.cbegin(); it != names.cend(); ++it)
        titles[it.key().toStdString()] = it.value().toStdString();
      done(*result);
      refresh();
      if (next->isEnabled()) next->setFocus();
      else if (pages->currentIndex() == Folder && verifyButton->isEnabled()) verifyButton->setFocus();
    });
  });
}

bool RestoreDialog::confirmStop() {
  if (closeAfter) return true;
  if (!rules::ask(this, "stopRestore", tr("Stop and Close"),
      tr("Stop the current restore operation at the next safe point?"),
      tr("Individual assets already restored will stay in the library."), tr("Stop and Close"), tr("Stay"))) return false;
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
    if (!copy.contains("name")) library = tr("Library name unavailable");
    else if (library.isEmpty()) library = tr("Unnamed library");
    info->setToolTip(text(copy["library_id"].get<std::string>()) + "\n" +
                     localTime(text(copy["created_at"].get<std::string>()), true));
    info->setText(tr("Library   %1\nCreated   %2\n%3 · %4 assets · %5 missing")
                  .arg(library, localTime(text(copy["created_at"].get<std::string>())),
                       copy["completeness"] == "complete" ? tr("Complete") : tr("Incomplete"))
                  .arg(copy["assets"].size()).arg(copy["failed"].size()));
  });
}

QString RestoreDialog::name(const std::string& id) const {
  const auto title = titles.is_object() ? text(titles.value(id, "")) : QString{};
  return title.isEmpty() && !QUuid::fromString(text(id)).isNull() ? tr("Unknown asset · %1").arg(text(id))
                                                                  : title.isEmpty() ? text(id) : title;
}
QString RestoreDialog::reason(const Json& loss) const {
  const auto why = loss.value("reason", "");
  if (why == "missing") return tr("File missing");
  if (why == "size_mismatch") return tr("Size mismatch");
  if (why == "hash_mismatch") return tr("SHA-256 mismatch");
  if (why == "source_damaged") return tr("Damaged in source");
  return tr("Cannot read file");
}

void RestoreDialog::markDamaged(const Json& loss) {
  const auto id = text(loss.at("asset_id").get<std::string>());
  damaged.insert(id, reason(loss));
}

void RestoreDialog::showDamageSummary() {
  damageBox->setVisible(!damaged.empty());
  showDamage->setChecked(false);
  damageList->hide();
  damageList->clear();
  if (damaged.empty()) return;
  const auto count = copy.at("assets").size();
  const auto message = damaged.size() == 1 ? tr("1 of %1 assets is damaged").arg(count)
      : tr("%1 of %2 assets are damaged").arg(damaged.size()).arg(count);
  damageText->setText(message + "\n" + tr("Damaged assets cannot be restored from this backup."));
  for (auto it = damaged.cbegin(); it != damaged.cend(); ++it) {
    auto* item = new QTreeWidgetItem(damageList, {name(it.key().toStdString()), it.value()});
    item->setToolTip(0, it.key());
  }
}

void RestoreDialog::verify() {
  if (operation || copy.is_null()) return;
  verified = false;
  issues->clear();
  status->setText(tr("Checking backup…"));
  launch([root = source->text().toStdU16String(), depth = level->currentData().toInt()](const auto& options, Review&) -> Result {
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
    damaged.clear();
    auto issue = [&](const std::string& id, const QString& detail) {
      auto* row = new QTreeWidgetItem(issues, {name(id), detail});
      row->setToolTip(0, text(id));
    };
    if (data.contains("damaged_assets")) {
      for (const auto& loss : data.at("damaged_assets")) {
        markDamaged(loss);
        issue(loss.at("asset_id"), reason(loss));
      }
    }
    for (const auto& r : copy.at("failed")) issue(r["asset_id"], tr("Missing from backup"));
    const bool badUser = data.value("userdata_damaged", false);
    const bool badConfig = data.value("config_damaged", false);
    if (badUser) issue(tr("User data").toStdString(), tr("Collections and saved searches unavailable"));
    if (badConfig) issue(tr("Library settings").toStdString(), tr("Cannot create a new library"));
    if (data.contains("known_source_damage"))
      for (const auto& id : data["known_source_damage"])
        if (!damaged.contains(text(id))) issue(id, tr("Source damage"));
    if (data.contains("extra_files"))
      for (const auto& path : data["extra_files"]) issue(path, tr("Extra file · ignored"));
    const auto count = copy.at("assets").size();
    const auto available = count - static_cast<std::size_t>(damaged.size());
    verified = available > 0 || count == 0;  // An empty library still has collections and searches.
    if (!verified) {
      status->setText(tr("No restorable assets in this backup."));
      return;
    }
    fresh->setEnabled(!badConfig);
    userdata->setEnabled(!badUser);
    if (badUser) userdata->setChecked(false);
    status->setText(tr("%1 of %2 assets can be restored").arg(available).arg(count + copy.at("failed").size()));
    const bool showPassed = issues->topLevelItemCount() == 0;
    QSignalBlocker block(assets);
    assets->clear();
    for (const auto& r : copy.at("assets")) {
      const auto id = r.at("asset_id").get<std::string>();
      if (showPassed) issue(id, tr("Passed"));
      auto* item = new QTreeWidgetItem(assets, {name(id), r["placement"] == "trash" ? tr("Trash") : tr("Library")});
      item->setData(0, Qt::UserRole, text(id));
      item->setToolTip(0, text(id));
      if (damaged.contains(text(id))) {
        item->setText(1, damaged.value(text(id)));
        item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
      } else item->setCheckState(0, Qt::Unchecked);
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
      auto id = item->data(0, Qt::UserRole).toString();
      if (!item->flags().testFlag(Qt::ItemIsUserCheckable) || item->checkState(0) != Qt::Checked) continue;
      chosen.asset_ids.push_back(id.toStdString());
      auto conflict = review.conflicts.try_emplace(id.toStdString(), action(policy->currentIndex())).first;
      if (writing && conflict->second == "replace" &&
          (window->drafts->changeCount(id) || window->owner->bulk_pending(id.toStdString()))) {
        status->setText(tr("Finish editing %1 before replacing it, or choose Keep both.").arg(name(id.toStdString())));
        return;
      }
    }
  }
  // A newly failed selection is disabled in the list, but remains in the
  // approved plan until the user goes back. Recheck that exact set of IDs.
  if (!whole && writing) {
    chosen.asset_ids.clear();
    for (const auto& row : review.approved.at("assets"))
      chosen.asset_ids.push_back(row.at("asset_id").get<std::string>());
  }
  backup::RestoreOptions freshOptions;
  freshOptions.allow_partial = partial->isChecked();
  freshOptions.skip_damaged = skip->isChecked();
  freshOptions.without_userdata = writing && withoutUserdata->isChecked();
  if (!writing) review.approved = Json();
  status->setText(writing ? tr("Rechecking the plan…") : tr("Preparing the plan…"));
  launch([root = source->text().toStdU16String(), target = destination->text().toStdU16String(), owner = window->owner,
          chosen, whole, freshOptions](const backup::CommonOptions& options, Review& state) mutable -> Result {
    if (whole) {
      static_cast<backup::CommonOptions&>(freshOptions) = options;
      // Scan before verification creates its own private userdata folder.
      const auto folders = backup::possible_restore_folders(target, options.stop);
      auto result = backup::restore_reviewed(root, target, freshOptions, state);
      if (result && result->value.value("dry_run", false)) {
        for (const auto& folder : folders) {
          const auto path = folder.path.generic_u8string();
          result->value["possible_folders"].push_back({{"path", std::string(path.begin(), path.end())},
                                                       {"modified", folder.modified_utc}});
        }
      }
      return result;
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
  possibleFolders->clear();
  if (whole && document.contains("possible_folders")) {
    for (const auto& folder : document.at("possible_folders")) {
      const auto path = text(folder.at("path").get<std::string>());
      const auto modified = localTime(text(folder.at("modified").get<std::string>()), true);
      possibleFolders->addItem(modified + " · " + path.section('/', -1), QDir::toNativeSeparators(path));
    }
  }
  folderNotice->setVisible(possibleFolders->count() > 0);
  planRows->clear();
  stale = false;
  int add = 0, replaced = 0, skipped = 0;
  bool hasDamage = false;
  canApply = false;
  withoutUserdata->setVisible(whole && review.approved.value("userdata_damaged", false));
  auto row = [&](const std::string& id, const QString& reason, const QString& what) {
    auto* item = new QTreeWidgetItem(planRows, {name(id), reason, what});
    item->setToolTip(0, text(id));
    return item;
  };
  if (whole) {
    const auto& plan = review.approved;
    add = plan.at("add").get<int>();
    canApply = add > 0 || copy.at("assets").empty();
    damaged.clear();
    for (const auto& missing : plan.at("failed")) {
      row(missing["asset_id"], tr("Missing"), tr("Skip"));
      ++skipped;
    }
    QSet<QString> omitted;
    for (const auto& loss : plan.at("damaged")) {
      markDamaged(loss);
      omitted.insert(text(loss["asset_id"]));
      row(loss["asset_id"], reason(loss), tr("Skip"));
      ++skipped;
    }
    for (const auto& asset : copy.at("assets")) {
      const auto id = asset.at("asset_id").get<std::string>();
      if (!omitted.contains(text(id))) row(id, asset["placement"] == "trash" ? tr("Trash") : tr("Library"), tr("Add"));
    }
    partial->setVisible(copy.at("completeness") == "partial");
    hasDamage = !plan.at("damaged").empty();
  } else {
    partial->hide();

    for (const auto& r : document.at("assets")) {
      const auto id = r.at("asset_id").get<std::string>();
      const auto decision = r.at("action").get<std::string>();
      const bool conflict = r.at("class") == "conflict";
      if (r.at("class") == "damaged") {
        hasDamage = true;
        markDamaged(r);
        row(id, reason(r), tr("Skip"));
        ++skipped;
        continue;
      }
      canApply = true;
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
  skip->setVisible(hasDamage);
  {
    QSignalBlocker block(assets);
    for (int i = 0; i < assets->topLevelItemCount(); ++i) {
      auto* item = assets->topLevelItem(i);
      const auto id = item->data(0, Qt::UserRole).toString();
      if (!damaged.contains(id)) continue;
      item->setText(0, name(id.toStdString()));
      item->setText(1, damaged.value(id));
      item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
      item->setData(0, Qt::CheckStateRole, {});
    }
  }
  planRows->setHeaderLabels({tr("Asset"), hasDamage ? tr("Finding") : whole ? tr("Location") : tr("Comparison"), tr("Action")});
  planRows->setVisible(planRows->topLevelItemCount() > 0);
  // A new library never touches the open one, so its origin needs no consent.
  foreign->setVisible(!whole && window->hasLibrary() && text(copy.at("library_id").get<std::string>()) != window->libraryId);
  replace->setVisible(replaced != 0);
  for (auto* box : {replace, foreign, skip, partial, withoutUserdata}) box->setChecked(false);
  auto message = tr("Add %1   ·   Replace %2   ·   Skip %3").arg(add).arg(replaced).arg(skipped);
  if (whole) {
    message += tr("\nNew library in %1").arg(QDir::toNativeSeparators(destination->text()));
    message += review.approved.value("userdata_damaged", false) ? tr("\nThe new library will have empty user data.")
                                                               : tr("\nUser data will be restored.");
  }
  else if (document.contains("userdata")) {
    const auto count = document.at("userdata").at("inserted").get<int>();
    message += count == 1 ? tr("\nUser data · add one row, keep existing values")
                          : tr("\nUser data · add %1 rows, keep existing values").arg(count);
  }
  summary->setText(message);
  go(Plan);
  if (!canApply) status->setText(tr("No restorable assets in this selection."));
  else if (changed) status->setText(tr("The backup or library changed. Review the new plan before restoring."));
}

void RestoreDialog::showResult(const backup::Outcome& outcome) {
  const auto& document = outcome.value;
  losses.clear();
  results->clear();
  auto loss = [&](const QString& asset, const QString& id, const QString& detail) {
    auto* item = new QTreeWidgetItem(results, {asset, detail});
    item->setToolTip(0, id);
    losses.append((asset == id ? id : asset + " (" + id + ")") + " — " + detail);
  };
  auto message = outcome.status == backup::Status::success ? tr("Restore complete") : tr("Restore incomplete");
  if (fresh->isChecked()) {
    message += tr("\n%1 assets restored to %2").arg(document.at("restored").get<int>()).arg(QDir::toNativeSeparators(destination->text()));
    if (document.value("without_userdata", false))
      loss(tr("User data"), tr("User data"), tr("Collections and saved searches omitted"));
    for (int i = 0; i < planRows->topLevelItemCount(); ++i) {
      auto* entry = planRows->topLevelItem(i);
      if (entry->text(2) == tr("Add")) new QTreeWidgetItem(results, {entry->text(0), tr("Restored")});
      else loss(entry->text(0), entry->toolTip(0), entry->text(1));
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
      if (row.at("class") == "damaged") loss(name(id), text(id), reason(row));
      else if (result == "failed" || result == "cancelled") loss(name(id), text(id), detail);
      else new QTreeWidgetItem(results, {name(id), detail});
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
  copyLosses->setVisible(!losses.isEmpty());
  receipt->setText(message);
  results->setVisible(results->topLevelItemCount() > 0);
  selectTrash->setVisible(!trashed.isEmpty());
  go(Finish);
}
