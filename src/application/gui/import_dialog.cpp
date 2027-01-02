#include "window_rules.hpp"
#include "import_dialog.hpp"
#include "separate_window.hpp"
#include "folder_picker.hpp"
#include "window.hpp"
#include "asset_model.hpp"
#include <QShortcut>
#include <QScreen>
#include <QFrame>
#include <QPainter>
#include "import_review.hpp"
#include <QMessageBox>
#include "translations.hpp"
#include "am/application/import_service.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QEventLoop>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include "file_drag.hpp"
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QStatusBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace imp = am::import;
namespace {
// Draw only the border. A style sheet on the parent can keep the old
// palette on the hint and buttons after the application changes theme.
class DropArea final : public QFrame {
 public:
  using QFrame::QFrame;
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setPen(QPen(palette().mid(), 1, Qt::DashLine));
    painter.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 6, 6);
  }
};

QStringList localPaths(const QDropEvent* event) {
  if (FileDrag::own(event)) return {};
  const auto* mime = event->mimeData();
  QStringList result;
  for (const auto& url : mime->urls())
    if (url.isLocalFile()) result << QDir::cleanPath(url.toLocalFile());
  return result;
}
QLabel* plain(const QString& text, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setTextFormat(Qt::PlainText);
  label->setWordWrap(true);
  label->setMinimumWidth(0);
  label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  return label;
}
}  // namespace

void MainWindow::showImport(const QStringList& paths) {
  if (!hasLibrary() || finishing) return;
  if (!importing) importing = new ImportDialog(this);
  bringForward(importing);
  if (!paths.isEmpty()) importing->addSources(paths);
}
void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
  if (hasLibrary() && !localPaths(event).isEmpty()) event->acceptProposedAction();
}
void MainWindow::dropEvent(QDropEvent* event) {
  const auto list = localPaths(event);
  if (hasLibrary() && !list.isEmpty()) {
    showImport(list);
    event->acceptProposedAction();
  }
}
void ImportDialog::dragEnterEvent(QDragEnterEvent* event) {
  if (pages->currentWidget() != scanning && !localPaths(event).isEmpty()) event->acceptProposedAction();
}
void ImportDialog::dropEvent(QDropEvent* event) {
  const auto dropped = localPaths(event);
  if (dropped.isEmpty()) { event->ignore(); return; }
  addSources(dropped);
  event->acceptProposedAction();
}

ImportDialog::ImportDialog(MainWindow* owner) : QDialog(owner), window(owner) {
  setObjectName("importDialog");
  setWindowTitle(tr("Import Assets"));
  setAcceptDrops(true);

  auto* outer = new QVBoxLayout(this);
  rules::applySpacing(outer);
  notice = plain({}, this);
  notice->setObjectName("importNotice");
  notice->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
  notice->hide();
  outer->addWidget(notice);
  pages = new QStackedWidget(this);
  outer->addWidget(pages, 1);

  sources = new QWidget(pages);
  pages->addWidget(sources);
  auto* form = new QVBoxLayout(sources);
  rules::applySpacing(form, 0);
  auto* drop = new DropArea(sources);
  drop->setObjectName("importDrop");
  auto* inside = new QVBoxLayout(drop);
  inside->addStretch();
  auto* hint = new QLabel(tr("Drop folders or files here"));
  hint->setObjectName("dropHint");
  inside->addWidget(hint, 0, Qt::AlignCenter);
  auto* actions = new QHBoxLayout;
  auto* folder = new QPushButton(tr("Add &Folders…"));
  folder->setObjectName("addFolders");
  auto* files = new QPushButton(tr("Add F&iles…"));
  actions->addStretch();
  actions->addWidget(folder);
  actions->addWidget(files);
  actions->addStretch();
  inside->addLayout(actions);
  inside->addStretch();
  form->addWidget(drop);
  paths = new QListWidget(sources);
  paths->setAccessibleName(tr("Source paths"));
  paths->setObjectName("importSources");
  paths->setSelectionMode(QAbstractItemView::ExtendedSelection);
  paths->setTextElideMode(Qt::ElideMiddle);
  form->addWidget(paths, 1);
  auto update = [this, drop] {
    const bool any = paths->count() > 0;
    paths->setVisible(any);
    drop->setMinimumHeight((any ? 5 : 10) * fontMetrics().height());
    scan->setEnabled(any);
    scan->setToolTip(any ? tr("Check sources and prepare the plan.") : tr("Add a folder or file first."));
  };
  auto* del = new QShortcut(QKeySequence::Delete, paths);
  del->setContext(Qt::WidgetWithChildrenShortcut);
  connect(del, &QShortcut::activated, this, [this] {
    qDeleteAll(paths->selectedItems());
    report({});
  });
  auto* options = new QHBoxLayout;
  auto* label = new QLabel(tr("&Create assets"), sources);
  profile = new QComboBox(sources);
  profile->setObjectName("importProfile");
  profile->addItem(tr("Automatically, by content"), "folders");
  profile->addItem(tr("One for each source"), "default");
  profile->addItem(tr("From a Telegram channel export"), "telegram");
  profile->setItemData(0, tr("Group models by folder contents. Review loose files."), Qt::ToolTipRole);
  profile->setItemData(1, tr("Keep each source together as one asset."), Qt::ToolTipRole);
  profile->setItemData(2, tr("Group models by folder depth in a Telegram export."), Qt::ToolTipRole);
  auto explain = [this] { profile->setToolTip(profile->currentData(Qt::ToolTipRole).toString()); };
  connect(profile, &QComboBox::currentIndexChanged, this, explain);
  explain();
  label->setBuddy(profile);
  options->addWidget(label);
  options->addWidget(profile);
  options->addStretch();
  form->addLayout(options);
  hashes = new QCheckBox(tr("Compare file contents to find exact duplicates (slower)"), sources);
  hashes->setObjectName("importHashes");
  form->addWidget(hashes);
  auto* bottom = new QHBoxLayout;
  auto* close = new QPushButton(tr("Close"), sources);
  scan = new QPushButton(tr("&Scan"), sources);
  scan->setObjectName("importScan");
  scan->setEnabled(false);
  bottom->addStretch();
  bottom->addWidget(scan);
  bottom->addWidget(close);
  scan->setDefault(true);
  connect(paths->model(), &QAbstractItemModel::rowsInserted, this, update);
  connect(paths->model(), &QAbstractItemModel::rowsRemoved, this, update);
  connect(paths->model(), &QAbstractItemModel::modelReset, this, update);
  update();
  form->addLayout(bottom);
  connect(close, &QPushButton::clicked, this, &QWidget::hide);
  connect(folder, &QPushButton::clicked, this, [this] {
    addSources(pickFolders(this, tr("Add Folder")));
  });
  connect(files, &QPushButton::clicked, this, [this] { addSources(QFileDialog::getOpenFileNames(this, tr("Add Files"))); });
  connect(scan, &QPushButton::clicked, this, &ImportDialog::start);

  scanning = new QWidget(pages);
  pages->addWidget(scanning);
  auto* layout = new QVBoxLayout(scanning);
  rules::applySpacing(layout, 0);
  stage = plain({}, scanning);
  stage->setObjectName("scanStage");
  auto font = stage->font();
  font.setBold(true);
  stage->setFont(font);
  layout->addWidget(stage);
  auto* bar = new QProgressBar(scanning);
  bar->setRange(0, 0);
  bar->setAccessibleName(tr("Scanning sources"));
  layout->addWidget(bar);
  auto* count = plain({}, scanning);
  count->setObjectName("scanCount");
  layout->addWidget(count);
  location = plain({}, scanning);
  layout->addWidget(location);
  layout->addWidget(plain(tr("Your files stay where they are. You can close this window and keep working."), scanning));
  auto* line = new QHBoxLayout;
  layout->addLayout(line);
  line->addStretch();
  cancel = new QPushButton(tr("Cancel"), scanning);
  cancel->setObjectName("cancelScan");
  line->addWidget(cancel, 0, Qt::AlignTop);
  connect(cancel, &QPushButton::clicked, this, [this] {
    stop.request_stop();
    cancel->setEnabled(false);
    stage->setText(tr("Stopping…"));
  });
  // Sample the most recent callback instead of posting an event for each file.
  connect(&progressTimer, &QTimer::timeout, this, [this, count] {
    if (stop.stop_requested()) return;
    imp::ScanProgress p;
    { std::lock_guard lock(mutex); p = progress; }
    QString operation;
    switch (p.stage) {
      case imp::ScanStage::walk: operation = tr("Reading folders"); break;
      case imp::ScanStage::archives: operation = tr("Reading archives"); break;
      case imp::ScanStage::hashes: operation = tr("Computing hashes"); break;
      case imp::ScanStage::matching: operation = tr("Checking library matches"); break;
    }
    stage->setText(operation);
    count->setText(p.files == 1 ? tr("1 file found") : tr("%1 files found").arg(p.files));
    showActivity();
    const auto path = QDir::toNativeSeparators(QString::fromStdString(imp::describe_source_path(p.current).at("path").get<std::string>()));
    location->setToolTip(path.toHtmlEscaped());
    location->setText(rules::elideMiddle(path, location->font(), location->width()));
  });
  // The main window shows that a scan or a plan is waiting while this window is out of sight.
  activity = new QToolButton;
  activity->setObjectName("importActivity");
  activity->setAutoRaise(true);
  activity->setToolTip(tr("Show the import window"));
  activity->hide();
  connect(activity, &QToolButton::clicked, this, [this] { bringForward(this); });
  window->statusBar()->addPermanentWidget(activity);
  review = new ImportReview(this);
  review->setObjectName("importReview");
  pages->addWidget(review);
  review->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
  // MainWindow scrolls oversized forms. Keep the page's own minimum
  // inside that viewport, and bound only the native window to the screen.
  auto sizePage = [this, folder] {
    const bool plan = pages->currentWidget() == review;
    const bool scanPage = pages->currentWidget() == scanning;
    const auto available = screen()->availableGeometry().size() - QSize(8, 40);
    const auto margins = QSize(2 * rules::margin, 2 * rules::margin);
    const QSize minimum(plan ? rules::workWidth : rules::formWidth,
                        (plan ? 30 : scanPage ? 13 : 18) * fontMetrics().height());
    pages->setMinimumSize(minimum - margins);
    setMinimumSize(minimum.boundedTo(available));
    const auto preferred = plan ? planSize :
        QSize(rules::formWidth, scanPage ? scanning->sizeHint().height() + margins.height() : 360);
    resize(preferred.expandedTo(minimum).boundedTo(available));
    if (pages->currentWidget() == sources) folder->setFocus();
  };
  connect(pages, &QStackedWidget::currentChanged, this, sizePage);
  sizePage();
  for (auto* button : findChildren<QPushButton*>()) button->setAutoDefault(false);
}
ImportDialog::~ImportDialog() {
  paths->model()->disconnect(this);
  stop.request_stop();
  review->stopLookup();
  worker.waitForDone();
  delete activity;  // It lives in the status bar of the main window.
}
void ImportDialog::report(const QString& text) {
  notice->setText(text);
  notice->setVisible(!text.isEmpty());
  // Callers report before or after changing the page.
  QTimer::singleShot(0, this, &ImportDialog::showActivity);
}
void ImportDialog::showActivity() {
  QString text;
  if (pages->currentWidget() == scanning) text = tr("Import · %1").arg(stage->text());
  else if (const int count = pages->currentWidget() == review ? review->remaining() : 0)
    text = tr("Import plan · %1 remaining").arg(count);
  activity->setText(text);
  activity->setVisible(!text.isEmpty());
}
void ImportDialog::addSources(const QStringList& list) {
  if (list.isEmpty() || pages->currentWidget() == scanning) return;
  if (pages->currentWidget() == review && !newScan()) return;
  report({});
  for (const auto& path : list) {
    if (!paths->findItems(path, Qt::MatchFixedString | Qt::MatchCaseSensitive).isEmpty()) continue;
    auto* item = new QListWidgetItem(path, paths);
    const auto native = QDir::toNativeSeparators(path);
    item->setToolTip(native.toHtmlEscaped());
    auto* row = new QWidget;
    item->setData(Qt::ForegroundRole, QBrush(Qt::transparent));
    auto* line = new QHBoxLayout(row);
    rules::applySpacing(line, 0);
    auto* name = new QLabel;
    name->setTextFormat(Qt::PlainText);
    name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* kind = new QLabel(tr("Checking…"));
    kind->setObjectName("sourceKind");
    auto* remove = new QToolButton;
    remove->setObjectName("removeSource");
    remove->setText("×");
    remove->setAutoRaise(true);
    remove->setAccessibleName(tr("Remove %1").arg(native));
    line->addWidget(name, 1);
    line->addWidget(kind);
    line->addWidget(remove);
    item->setSizeHint({0, row->sizeHint().height()});
    paths->setItemWidget(item, row);
    const QPersistentModelIndex index(paths->indexFromItem(item));
    connect(remove, &QToolButton::clicked, this, [this, index] {
      if (index.isValid()) delete paths->takeItem(index.row());
      paths->setFocus();
      report({});
    });
    name->setObjectName("sourcePath");
    name->setProperty("path", native);
    name->installEventFilter(this);
    worker.start([this, path, index] {
      QFileInfo info(path);
      const auto description = info.isDir() ? tr("Folder") : info.isFile() ? dataSizeText(double(info.size())) : tr("Unavailable");
      QMetaObject::invokeMethod(this, [this, index, description] {
        if (index.isValid()) paths->itemWidget(paths->item(index.row()))->findChild<QLabel*>("sourceKind")->setText(description);
      });
    });
  }
  scan->setEnabled(paths->count() > 0);
  if (paths->count()) paths->setFocus();
}
bool ImportDialog::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::Resize && watched->objectName() == "sourcePath") {
    auto* name = static_cast<QLabel*>(watched);
    name->setText(rules::elideMiddle(name->property("path").toString(), name->font(), name->width()));
  }
  return QDialog::eventFilter(watched, event);
}
void ImportDialog::start() {
  imp::ScanRequest request;
  const auto settings = app::load_import_profile(profile->currentData().toString().toStdString());
  if (!settings) return report(guiMessage(settings.error()));
  request.profile = *settings;
  request.library = window->libraryPath.toStdU16String();
  for (int i = 0; i < paths->count(); ++i) request.roots.emplace_back(paths->item(i)->text().toStdU16String());
  request.hash_inputs = hashes->isChecked();
  stop = std::stop_source{};
  request.stop = stop.get_token();
  request.on_progress = [this](const auto& p) { std::lock_guard lock(mutex); progress = p; };
  if (window->options.configureImport) window->options.configureImport(request);
  progress = {};
  stage->setText(tr("Reading folders"));
  location->clear();
  report({});
  cancel->setEnabled(true);
  scanning->findChild<QLabel*>("scanCount")->clear();
  pages->setCurrentWidget(scanning);
  cancel->setFocus();
  progressTimer.start(100);
  showActivity();
  worker.start([this, request = std::move(request)] {
    auto result = imp::ImportDraft::create(request);
    ImportIndex index;
    if (result && !request.stop.stop_requested()) {
      index.build(*result);
      index.lookup(*result, *request.library, request.stop);
    }
    QMetaObject::invokeMethod(this, [this, result = std::move(result), index = std::move(index)]() mutable {
      progressTimer.stop();
      if (!result || stop.stop_requested()) {
        pages->setCurrentWidget(sources);
        report(stop.stop_requested() ? tr("Scan cancelled.") : guiMessage(result.error()));
        return;
      }
      pages->setCurrentWidget(review);
      review->reset(std::move(*result), std::move(index));
      auto* tree = review->findChild<QTreeWidget*>("sourceTree");
      tree->setFocus();
      showActivity();
    });
  });
}
bool ImportDialog::discard(bool replace) {
  const int count = review->remaining();
  if (!count && !replace) return true;
  rules::Question question(replace ? static_cast<QWidget*>(this) : static_cast<QWidget*>(window),
      "discardImport", replace ? tr("Replace Import Plan") : tr("Discard Import Plan"),
      replace ? tr("Replace the current import plan?") : tr("Discard the current import plan?"),
      {count == 0 ? tr("All assets have been submitted or skipped. You can start a new scan.") :
                    count == 1 ? tr("One asset has not been imported. Your decisions for it will be lost.") :
                    tr("%Ln assets have not been imported. Your decisions for them will be lost.", nullptr, count),
       tr("Queued jobs keep their plans. You can follow them in Job Center.")},
      replace ? tr("Replace Plan") : tr("Discard Plan"), tr("Stay"));
  return question.exec() == QDialog::Accepted;
}
bool ImportDialog::newScan() {
  if (review->busy() || !discard(true)) return false;
  planSize = size();
  review->clearPlan();
  report({});
  paths->clear();
  scan->setEnabled(false);
  pages->setCurrentWidget(sources);
  return true;
}
bool ImportDialog::allowClose() {
  // Finish admission first so the regular jobs question sees the queued run.
  if (review->busy()) {
    QEventLoop loop;
    connect(review, &ImportReview::idle, &loop, &QEventLoop::quit);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
  }
  return discard(false);
}
