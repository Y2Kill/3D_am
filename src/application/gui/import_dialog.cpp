#include "import_dialog.hpp"
#include "window.hpp"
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
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace imp = am::import;
namespace {
QStringList localPaths(const QMimeData* mime) {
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
  importing->showNormal();
  importing->raise();
  importing->activateWindow();
  if (!paths.isEmpty()) importing->addSources(paths);
}
void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
  if (hasLibrary() && !localPaths(event->mimeData()).isEmpty()) event->acceptProposedAction();
}
void MainWindow::dropEvent(QDropEvent* event) {
  const auto list = localPaths(event->mimeData());
  if (hasLibrary() && !list.isEmpty()) {
    showImport(list);
    event->acceptProposedAction();
  }
}
void ImportDialog::dragEnterEvent(QDragEnterEvent* event) {
  if (pages->currentWidget() != scanning && !localPaths(event->mimeData()).isEmpty()) event->acceptProposedAction();
}
void ImportDialog::dropEvent(QDropEvent* event) {
  addSources(localPaths(event->mimeData()));
  event->acceptProposedAction();
}

ImportDialog::ImportDialog(MainWindow* owner) : QDialog(owner), window(owner) {
  setObjectName("importDialog");
  setWindowTitle(tr("Import Assets"));
  setAcceptDrops(true);
  resize(1000, 680);
  auto* outer = new QVBoxLayout(this);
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
  auto* title = new QLabel(tr("Sources"), sources);
  auto font = title->font();
  font.setBold(true);
  font.setPointSizeF(font.pointSizeF() * 1.4);
  title->setFont(font);
  form->addWidget(title);
  form->addWidget(plain(tr("Drop folders and files here. Scanning checks the open library and leaves sources unchanged."), sources));
  auto* actions = new QHBoxLayout;
  auto* folder = new QPushButton(tr("Add &Folder…"), sources);
  auto* files = new QPushButton(tr("Add F&iles…"), sources);
  auto* remove = new QPushButton(tr("&Remove"), sources);
  actions->addWidget(folder);
  actions->addWidget(files);
  actions->addStretch();
  actions->addWidget(remove);
  form->addLayout(actions);
  paths = new QListWidget(sources);
  paths->setAccessibleName(tr("Source paths"));
  paths->setObjectName("importSources");
  paths->setSelectionMode(QAbstractItemView::ExtendedSelection);
  paths->setTextElideMode(Qt::ElideMiddle);
  form->addWidget(paths, 1);
  auto* options = new QHBoxLayout;
  auto* label = new QLabel(tr("&Group folders"), sources);
  profile = new QComboBox(sources);
  profile->setObjectName("importProfile");
  profile->addItem(tr("By content"), "folders");
  profile->addItem(tr("One asset per source"), "default");
  profile->addItem(tr("Channel → models"), "telegram");
  label->setBuddy(profile);
  options->addWidget(label);
  options->addWidget(profile);
  options->addStretch();
  form->addLayout(options);
  hashes = new QCheckBox(tr("Compute hashes to find exact duplicates (slower)"), sources);
  hashes->setObjectName("importHashes");
  form->addWidget(hashes);
  auto* bottom = new QHBoxLayout;
  auto* close = new QPushButton(tr("Close"), sources);
  scan = new QPushButton(tr("&Scan sources"), sources);
  scan->setObjectName("importScan");
  scan->setEnabled(false);
  bottom->addStretch();
  bottom->addWidget(close);
  bottom->addWidget(scan);
  form->addLayout(bottom);
  connect(close, &QPushButton::clicked, this, &QWidget::hide);
  connect(folder, &QPushButton::clicked, this, [this] {
    auto path = QFileDialog::getExistingDirectory(this, tr("Add Folder"));
    if (!path.isEmpty()) addSources({path});
  });
  connect(files, &QPushButton::clicked, this, [this] { addSources(QFileDialog::getOpenFileNames(this, tr("Add Files"))); });
  remove->setEnabled(false);
  connect(paths, &QListWidget::itemSelectionChanged, this, [this, remove] {
    remove->setEnabled(!paths->selectedItems().isEmpty());
  });
  connect(remove, &QPushButton::clicked, this, [this] {
    qDeleteAll(paths->selectedItems());
    scan->setEnabled(paths->count() > 0);
    report({});
  });
  connect(scan, &QPushButton::clicked, this, &ImportDialog::start);

  scanning = new QWidget(pages);
  pages->addWidget(scanning);
  auto* layout = new QVBoxLayout(scanning);
  layout->addStretch();
  stage = plain({}, scanning);
  stage->setObjectName("scanStage");
  stage->setFont(font);
  layout->addWidget(stage);
  auto* bar = new QProgressBar(scanning);
  bar->setRange(0, 0);
  bar->setAccessibleName(tr("Scanning sources"));
  layout->addWidget(bar);
  location = plain({}, scanning);
  layout->addWidget(location);
  cancel = new QPushButton(tr("Cancel"), scanning);
  cancel->setObjectName("cancelScan");
  layout->addWidget(cancel, 0, Qt::AlignRight);
  layout->addStretch();
  connect(cancel, &QPushButton::clicked, this, [this] {
    stop.request_stop();
    cancel->setEnabled(false);
    stage->setText(tr("Stopping…"));
  });
  // Sample the most recent callback instead of posting an event for each file.
  connect(&progressTimer, &QTimer::timeout, this, [this] {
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
    stage->setText(tr("%1 · %2 files").arg(operation).arg(p.files));
    location->setText(QDir::toNativeSeparators(QString::fromStdString(imp::describe_source_path(p.current).at("path").get<std::string>())));
  });
  review = new ImportReview(this);
  review->setObjectName("importReview");
  pages->addWidget(review);
  for (auto* button : findChildren<QPushButton*>()) button->setAutoDefault(false);
}
ImportDialog::~ImportDialog() {
  stop.request_stop();
  worker.waitForDone();
}
void ImportDialog::report(const QString& text) {
  notice->setText(text);
  notice->setVisible(!text.isEmpty());
}
void ImportDialog::addSources(const QStringList& list) {
  if (list.isEmpty() || pages->currentWidget() == scanning) return;
  if (pages->currentWidget() == review && !newScan()) return;
  report({});
  for (const auto& path : list) {
    if (!paths->findItems(path, Qt::MatchFixedString | Qt::MatchCaseSensitive).isEmpty()) continue;
    auto* item = new QListWidgetItem(path, paths);
    item->setToolTip(path);
  }
  scan->setEnabled(paths->count() > 0);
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
  pages->setCurrentWidget(scanning);
  cancel->setFocus();
  progressTimer.start(100);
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
    });
  });
}
bool ImportDialog::discard(bool replace) {
  const int count = review->remaining();
  if (!count && !replace) return true;
  QMessageBox question(QMessageBox::Question, replace ? tr("Replace import plan?") : tr("Discard import plan?"),
      count == 0 ? tr("All assets have been submitted or skipped. Start a new scan?") :
      count == 1 ? tr("One asset has not been imported. Your decisions for it will be lost.") :
      tr("%1 assets have not been imported. Your decisions for the remaining assets will be lost.").arg(count),
      QMessageBox::NoButton, replace ? static_cast<QWidget*>(this) : static_cast<QWidget*>(window));
  question.setObjectName("discardImport");
  question.setInformativeText(tr("Queued jobs keep their plans. You can follow them in Job Center."));
  auto* discardPlan = question.addButton(replace ? tr("Replace plan") : tr("Discard plan"), QMessageBox::DestructiveRole);
  auto* stay = question.addButton(tr("Stay"), QMessageBox::RejectRole);
  question.setDefaultButton(stay);
  question.setEscapeButton(stay);
  question.exec();
  return question.clickedButton() == discardPlan;
}
bool ImportDialog::newScan() {
  if (review->busy() || !discard(true)) return false;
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
