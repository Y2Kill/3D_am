#include "window_rules.hpp"
#ifdef AM_GUI_CONTAINER
#include "inspector.hpp"
#include "draft_queue.hpp"
#include "bulk_controller.hpp"
#include "job_center.hpp"
#include "restore_dialog.hpp"
#include "import_dialog.hpp"
#include "tag_manager.hpp"
#endif
#include "window.hpp"
#include <QListWidget>
#include <QAction>
#include <QDockWidget>
#include <QKeySequence>
#include <QMenuBar>
#include <QStatusBar>

#ifdef AM_GUI_CONTAINER
#include "catalog.hpp"
#include "palette.hpp"
#include "connections.hpp"
#include "help.hpp"
#include "translations.hpp"
#include "am/application/library_service.hpp"
#include "am/application/window_owner.hpp"
#include "am/services/metadata/attention.hpp"
#include "file_actions.hpp"
#include "working_copies.hpp"
#include "search.hpp"
#include <QApplication>
#include <QCloseEvent>
#include <QEventLoop>
#include <QScopedValueRollback>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include "folder_picker.hpp"
#include <QStyledItemDelegate>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleHints>
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
#include <QAccessibilityHints>
#endif
#include <QToolBar>
#include <QToolButton>
#include <QScreen>
#include <QCheckBox>
#include <QRadioButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTableView>
#include <QTreeView>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWindow>

namespace {
class LibraryList final : public QListWidget {
 public:
  using QListWidget::QListWidget;
  QSize sizeHint() const override { return {rules::formWidth, QListWidget::sizeHint().height()}; }
};

class LibraryDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override {
    QStyledItemDelegate::initStyleOption(option, index);
    const auto reason = index.data(Qt::UserRole + 2).toString();
    const auto path = QDir::toNativeSeparators(index.data(Qt::UserRole).toString());
    const auto width = qMax(1, option->rect.width() - 2 * rules::gap);
    const auto suffix = option->fontMetrics.elidedText(reason, Qt::ElideRight, width * 2 / 3);
    option->text = option->fontMetrics.elidedText(index.data().toString().section('\n', 0, 0), Qt::ElideRight, width)
        + QChar(QChar::LineSeparator) + rules::elideMiddle(path, option->font, width - option->fontMetrics.horizontalAdvance(suffix)) + suffix;
  }
  QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
    return {1, 2 * option.fontMetrics.lineSpacing() + rules::gap};
  }
};

QByteArray decode(const std::string& encoded) {
  return QByteArray::fromBase64(QByteArray::fromStdString(encoded), QByteArray::AbortOnBase64DecodingErrors);
}

void applyScheme(Qt::ColorScheme scheme) {
  static const auto platformStyle = QApplication::style()->name();
  if (rules::highContrast()) {
    QApplication::setStyle(platformStyle);
    QApplication::setPalette(QPalette());
    rules::refreshViews();
    return;
  }
  const bool dark = scheme == Qt::ColorScheme::Dark;
  // Windows 10 accepts the dark hint, but its native controls still paint light.
  const bool vista = platformStyle.compare("windowsvista", Qt::CaseInsensitive) == 0;
  const bool fusion = platformStyle.compare("fusion", Qt::CaseInsensitive) == 0;
  if (fusion || (vista && dark)) rules::useFusion();
  else if (rules::usesFusion()) QApplication::setStyle(platformStyle);
  // Roles set explicitly outlive a theme change. Drop the ones adjusted for the previous theme first.
  QApplication::setPalette(QPalette());
  auto palette = QApplication::palette();
  if (scheme != Qt::ColorScheme::Unknown &&
      (palette.window().color().lightness() < palette.windowText().color().lightness()) != dark)
    QApplication::setPalette(QPalette(dark ? QColor(50, 52, 56) : QColor(240, 240, 240)));
  // Check the palette after the platform style has polished its colors.
  palette = QApplication::palette();

  for (auto group : {QPalette::Active, QPalette::Inactive}) {
    const auto selection = palette.color(group, QPalette::Highlight);
    if (contrastRatio(selection, palette.color(group, QPalette::HighlightedText)) < 4.5)
      palette.setColor(group, QPalette::HighlightedText,
                       contrastRatio(selection, Qt::white) >= 4.5 ? Qt::white : Qt::black);
    // Hints are also used for field names on the window background.
    auto hint = palette.color(group, QPalette::PlaceholderText);
    for (auto role : {QPalette::Base, QPalette::Window}) {
      const auto bg = palette.color(group, role);
      while (hint.alpha() < 255) {
        const auto blend = [&](int ink, int paper) {
          return (ink * hint.alpha() + paper * (255 - hint.alpha()) + 127) / 255;
        };
        const QColor visible(blend(hint.red(), bg.red()), blend(hint.green(), bg.green()),
                             blend(hint.blue(), bg.blue()));
        if (contrastRatio(visible, bg) >= 4.5) break;
        hint.setAlpha(hint.alpha() + 1);
      }
    }
    palette.setColor(group, QPalette::PlaceholderText, hint);
  }
  // The synthetic dark palette otherwise derives disabled ink from a dark button.
  if (dark && contrastRatio(palette.color(QPalette::Disabled, QPalette::Text), palette.window().color()) < 4.5)
    for (auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText})
      palette.setColor(QPalette::Disabled, role, QColor(165, 168, 173));
  QApplication::setPalette(palette);
  rules::refreshViews();
}
}  // namespace

MainWindow::MainWindow(WindowOptions startup)
    : MainWindow(startup, AssetListModel::prepare(startup)) {}

MainWindow::MainWindow(WindowOptions startup, std::unique_ptr<AssetListModel> model)
    : options(std::move(startup)) {
  options.record("window_body");
#else
MainWindow::MainWindow() {
#endif
  setWindowTitle(tr("Asset Catalog"));
  resize(880, 560);
#ifndef AM_GUI_CONTAINER
  setCentralWidget(new QWidget(this));
#endif
  const auto addPanel = [this](const char* name, const QString& title, Qt::DockWidgetArea area) {
    auto* dock = new QDockWidget(title, this);
    dock->setObjectName(QString::fromLatin1(name));
    dock->setWidget(new QWidget(dock));
    addDockWidget(area, dock);
    return dock;
  };
  auto* navigation = addPanel("navigation", tr("Navigation"), Qt::LeftDockWidgetArea);
#ifdef AM_GUI_CONTAINER
  auto* preview = addPanel("preview", tr("Preview"), Qt::RightDockWidgetArea);
  auto* files = addPanel("files", tr("Files"), Qt::RightDockWidgetArea);
#endif
  auto* details = addPanel("details", tr("Details"), Qt::RightDockWidgetArea);
  auto* jobs = addPanel("jobs", tr("Jobs"), Qt::BottomDockWidgetArea);
  setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
  resizeDocks({navigation, details}, {width() / 4, width() / 4}, Qt::Horizontal);
  resizeDocks({jobs}, {height() / 5}, Qt::Vertical);
  statusBar();
#ifdef AM_GUI_CONTAINER
  sessionTime.start();
  openTime.start();
  connect(statusBar(), &QStatusBar::messageChanged, this, [this](const QString& text) { recordMessage(text); });
  options.record("docks_ready");
  setAcceptDrops(true);
  startPage = new QWidget(this);
  auto* startLayout = new QVBoxLayout(startPage);
  startLayout->addStretch();
  placeholder = new QLabel(startPage);
  placeholder->setTextFormat(Qt::PlainText);
  startPage->setBackgroundRole(QPalette::Base);
  startPage->setAutoFillBackground(true);
  placeholder->setForegroundRole(QPalette::Text);
  auto heading = placeholder->font();
  heading.setPointSizeF(heading.pointSizeF() * 1.35);
  heading.setWeight(QFont::DemiBold);
  placeholder->setFont(heading);
  placeholder->setAlignment(Qt::AlignCenter);
  placeholder->setWordWrap(true);
  placeholder->setObjectName("catalog");
  startLayout->addWidget(placeholder);
  errorButton = new QToolButton(startPage);
  errorButton->setObjectName("openErrorDetails");
  errorButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  startLayout->addWidget(errorButton, 0, Qt::AlignHCenter);
  openButton = new QToolButton(startPage);
  openButton->setObjectName("openLibrary");
  openButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  newButton = new QToolButton(startPage);
  newButton->setObjectName("newLibrary");
  newButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  restoreButton = new QToolButton(startPage);
  restoreButton->setObjectName("restoreLibrary");
  restoreButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  librariesHeading = new QLabel(tr("Libraries"), startPage);
  librariesHeading->setForegroundRole(QPalette::Text);
  startLayout->addWidget(librariesHeading, 0, Qt::AlignHCenter);
  startLibraries = new LibraryList(startPage);
  startLibraries->setObjectName("startLibraries");
  startLibraries->setAccessibleName(librariesHeading->text());
  startLibraries->setItemDelegate(new LibraryDelegate(startLibraries));
  startLibraries->setMaximumWidth(rules::formWidth);
  startLibraries->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  startLayout->addWidget(startLibraries, 0, Qt::AlignHCenter);
  startOpen = new QPushButton(tr("Open"), startPage);
  startOpen->setObjectName("startOpen");
  startOpen->setDefault(true);
  startActions = new QHBoxLayout;
  startActions->setAlignment(Qt::AlignCenter);
  startLayout->addLayout(startActions);
  for (auto* b : QList<QWidget*>{startOpen, openButton, newButton, restoreButton}) {
    b->setFocusPolicy(Qt::StrongFocus);
    startActions->addWidget(b);
  }
  setTabOrder({startLibraries, startOpen, openButton, newButton, restoreButton});
  connect(startOpen, &QPushButton::clicked, this, [this] {
    if (auto* item = startLibraries->currentItem())
      openLibrary(item->data(Qt::UserRole).toString(), item->data(Qt::UserRole + 1).toString());
  });
  connect(startLibraries, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
    const auto path = item->data(Qt::UserRole).toString();
    const auto id = item->data(Qt::UserRole + 1).toString();
    openLibrary(path, id);
  });
  startLayout->addStretch();
  center = new QStackedWidget(this);
  catalog = new Catalog(this, model.release());
  options.record("catalog_ready");
  center->addWidget(startPage);
  indexPage = new QWidget(center);
  indexPage->setObjectName("indexUpdate");
  indexPage->setFocusPolicy(Qt::StrongFocus);
  auto* indexLayout = new QVBoxLayout(indexPage);
  indexLayout->addStretch();
  indexStatus = new QLabel(indexPage);
  indexStatus->setObjectName("indexStatus");
  indexStatus->setFont(heading);
  indexHint = new QLabel(indexPage);
  indexHint->setObjectName("indexHint");
  for (auto* line : {indexStatus, indexHint}) {
    line->setTextFormat(Qt::PlainText);
    line->setWordWrap(true);
    line->setAlignment(Qt::AlignCenter);
    indexLayout->addWidget(line);
  }
  indexRetry = new QToolButton(indexPage);
  indexRetry->setObjectName("indexRetry");
  indexRetry->setText(tr("Retry"));
  connect(indexRetry, &QToolButton::clicked, this, [this] { openLibrary(libraryPath, expected); });
  indexLayout->addWidget(indexRetry, 0, Qt::AlignHCenter);
  indexLayout->addStretch();
  center->addWidget(indexPage);
  center->addWidget(catalog);
  showStartPage(tr("Open a library to start."));
  setCentralWidget(center);
  drafts = new DraftQueue(this);
  fileActions = new FileActions(this);
  workingCopies = new WorkingCopies(this);
  catalog->inspector = new Inspector(catalog, this, preview, files, details);
  catalog->details = catalog->inspector->heading;
  resizeDocks({preview, files, details}, {150, 131, 175}, Qt::Vertical);
  navigation->setWidget(catalog->searchBar->tree);
  toolbar = addToolBar(tr("Main toolbar"));
  toolbar->setObjectName("mainToolbar");
  toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  libraryLabel = new QLabel(this);
  libraryLabel->setTextFormat(Qt::PlainText);
  warning = new QLabel(this);
  warning->setObjectName("warning");
  warning->setTextFormat(Qt::PlainText);
  warning->setMinimumWidth(0);
  libraryLabel->setObjectName("libraryName");
  statusBar()->addWidget(libraryLabel);
  connect(statusBar(), &QStatusBar::messageChanged, this, &MainWindow::updateLibraryLabel);
  statusBar()->addWidget(catalog->status);
  statusBar()->addWidget(catalog->searchBar->progress);
  statusBar()->addWidget(warning, 1);
  statusBar()->addPermanentWidget(catalog->searchBar->formats);
  statusBar()->addPermanentWidget(catalog->searchBar->retry);
  indicator = new QToolButton(this);
  indicator->setObjectName("decisions");
  indicator->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  statusBar()->addPermanentWidget(indicator);
  if (options.safe) statusBar()->addPermanentWidget(new QLabel(tr("Safe mode"), this));
  if (options.safe) setWindowTitle(tr("Asset Catalog — Safe Mode"));
  options.record("widgets_ready");
  registerCommands();
  // Reserve built-in IDs before offering the registry to optional extensions.
  if (!options.safe && options.addCommands) options.addCommands(commands);
  buildActions();
  errorButton->setDefaultAction(actions.at("file.error"));
  openButton->setDefaultAction(actions.at("file.open"));
  newButton->setDefaultAction(actions.at("library.new"));
  restoreButton->setDefaultAction(actions.at("library.restore"));
  const int buttonWidth = std::max({openButton->sizeHint().width(), newButton->sizeHint().width(),
                                    restoreButton->sizeHint().width()});
  for (auto* button : {openButton, newButton, restoreButton}) button->setFixedWidth(buttonWidth);
  bulk = new BulkController(this);
  jobsWindow = new JobCenter(this);
  jobsWindow->installDock(jobs);
  connect(jobsWindow, &JobCenter::recordsChanged, fileActions, &FileActions::refresh);
  connect(jobsWindow,&JobCenter::recordsChanged,workingCopies,&WorkingCopies::jobsChanged);
  drafts->bind();
  rules::trackFocus();
  qApp->installEventFilter(this);
  catalog->bind();
  options.record("menus_ready");
  connect(catalog, &Catalog::changed, this, &MainWindow::refresh);
  connect(catalog->inspector, &Inspector::editActionsChanged, this, &MainWindow::refresh);
  using Context = am::contracts::CommandContext;
  bindContextMenu(navigation, {Context::none, {}});
  bindContextMenu(details, {Context::none, {}});
  bindContextMenu(jobs, {Context::none, {}});
  defaults = capture();
  defaults.automatic_docks = true;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
  connect(QGuiApplication::styleHints()->accessibility(), &QAccessibilityHints::contrastPreferenceChanged,
          this, [this] { if (loaded) applyTheme(); }, Qt::QueuedConnection);
#endif
  // Queued: the signal arrives before Qt installs the palette of the new scheme.
  connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
    if (loaded && config.data.theme == "system") applyScheme(QGuiApplication::styleHints()->colorScheme());
  }, Qt::QueuedConnection);
  refresh();
  connect(catalog->inspector, &Inspector::detailsReady, this, [this] {
    if (editAfterSwitch.isEmpty()) return;
    const auto id = std::exchange(editAfterSwitch, {});
    if (!catalog->foreignSelection() && catalog->selectedAsset() == id && catalog->inspector->editedAsset() == id)
      catalog->inspector->openEditor();
  });
  connections = new Connections(this);
  connections->policy = options.discovery;
  connect(connections, &Connections::changed, this, [this] {
    if (closed) return;
    for (const auto& updated : connections->available().refs) {
      auto it = std::ranges::find(config.libraries.entries, updated.library_id, &am::catalog::query::LibraryRef::library_id);
      if (it == config.libraries.entries.end() || updated.name.empty() || it->name == updated.name) continue;
      it->name = updated.name;
      if (libraryId.toStdString() == updated.library_id) setStatus(libraryLabel, QString::fromStdString(updated.name));
    }
    if (!hasLibrary()) refreshStartList();
    catalog->searchBar->libraryNodes();
    catalog->searchBar->membership();
  });
  timer.setInterval(5000);  // Hypothesis: poll only while a library is connected.
  connect(&timer, &QTimer::timeout, this, [this] { if (!polling && hasLibrary()) readLibrary(true); });
  copyQueue.setMaxThreadCount(1);
  settingsWorker.setMaxThreadCount(1);
  libraryWorker.setMaxThreadCount(1);
  connect(catalog->model, &AssetListModel::startupChanged, this, &MainWindow::acceptStartup);
  // The worker can finish even before construction of QMainWindow.
  if (catalog->model->initialSettings) QTimer::singleShot(0, this, &MainWindow::acceptStartup);
#else
  auto* exit = menuBar()->addMenu(tr("&File"))->addAction(tr("E&xit"));
  exit->setObjectName("file.exit");
  exit->setShortcut(QKeySequence::Quit);
  connect(exit, &QAction::triggered, this, &QWidget::close);
#endif
}

bool MainWindow::hasPanels() const {
#ifdef AM_GUI_CONTAINER
  for (const char* name : {"preview", "files"})
    if (!findChild<QDockWidget*>(QString::fromLatin1(name))) return false;
#endif
  for (const char* name : {"navigation", "details", "jobs"}) {
    if (!findChild<QDockWidget*>(QString::fromLatin1(name))) return false;
  }
  return true;
}

#ifdef AM_GUI_CONTAINER
void MainWindow::acceptStartup() {
  if (closed || restoring) return;
  auto* model = catalog->model;
  if (!loaded) {
    if (!model->initialSettings) return;
    restoring = true;
    config = std::move(*model->initialSettings);
    model->initialSettings.reset();
    catalog->applySensitive();
    for (const auto& problem : config.libraries.warnings) warn(guiMessage(problem), problem.message_id);
    connections->sync(config.libraries);
    logDirectory = options.logDir;
    if (logDirectory.isEmpty()) {
      auto path = app::default_log_dir(options.executableDir.toStdU16String(), options.configDir.toStdU16String());
      if (path) logDirectory = QString::fromStdU16String(path->u16string());
    } else logDirectory = QDir(logDirectory).absolutePath();
    configureLog();
    if (options.safe) recordMessage(tr("Safe mode"));
    warn(options.languageWarning, "am.gui.translation_failed");
    if (config.data.invalid_sizes) warn(tr("Invalid thumbnail sizes. Using defaults."));
    if (config.data.invalid_heights) warn(tr("Invalid table row heights. Using defaults."));
    defaults.table_row_height = config.data.table_row_heights.front();
    applyCorners();
    defaults.thumbnail_size = config.data.thumbnail_sizes[1];
    catalog->updatePresets();
    libraryPath = model->initialPath;
    expected = model->expectedId;
    opening = !libraryPath.isEmpty();
    if (opening) showStartPage(tr("Opening library…"));
    if (!config.writable) warn(tr("Settings are read-only."));
    for (const auto& [file, problem] : config.problems) warn(problem);
    options.record("theme_begin");
    applyTheme();
    options.record("theme_end");
    if (!options.safe && !config.data.window_geometry.empty() && !restoreGeometry(decode(config.data.window_geometry))) {
      const auto message = tr("Cannot restore the window geometry.");
      config.problems[File::ui] = message;
      warn(message);
    }
    options.record("geometry_ready");
    if (showRequested) {
      if (options.probeShow) options.probeShow(*this);
      options.record("show_begin");
      show();
    }
    options.record("show_return");
    if (showRequested) emit shown();
    // Let the platform apply maximization before restoring dock sizes.
    QTimer::singleShot(0, this, [this] {
      if (closed) return;
      options.record("layout_begin");
      if (!options.safe) {
        const auto active = config.data.active;
        restore(active);
        const auto& last = config.data.last_layout;
        if (config.data.active == active && last &&
            (!restoreState(decode(last->state), app::config_version) || !catalog->restore(*last, true))) {
          restore(active);
          config.data.invalid_layout = true;
        } else if (config.data.active == active && last) {
          restoreSizing(*last);
        }
        if (config.data.invalid_layout) warn(tr("Cannot restore the last layout. Using the saved workspace."));
        config.data.last_layout.reset();
      }
      applyCorners();
      options.record("layout_end");
      loaded = true;
      sizeDefaultDocks();
      hideLibraryPanels();
      refreshStartList();
      if (!startLibraries->isHidden()) startLibraries->setFocus();
      restoring = false;
      refresh();
      emit initialized();
      acceptStartup();
    });
    return;
  }
  if (generation == 0 && model->initialSnapshot) {
    const auto result = std::move(*model->initialSnapshot);
    model->initialSnapshot.reset();
    applySnapshot(result, false);
  }
}

MainWindow::~MainWindow() {
  // Keep the receiver alive until queued file commits and outstanding reads finish.
  closed = true;
  if (attentionWrite) attentionWrite->request_stop();
  workingCopies->stop();
  fileActions->stop();
  delete std::exchange(importing, nullptr);
  if (owner) owner->stop();
  jobsWindow->join();
  if (owner) owner->wait();
  if (manager) manager->close();
  cancelIndexUpdate();
  qApp->removeEventFilter(this);
  timer.stop();
  catalog->inspector->reset();
  catalog->inspector->pool->clear();
  catalog->inspector->pool->waitForDone();
  libraryWorker.clear();
  libraryWorker.waitForDone();
  settingsWorker.waitForDone();
  diagnosticWorker.waitForDone();
  logLibraryClose();
  AM_LOG(info, "gui", "app.exit", "GUI exited", {{"duration_ms", std::int64_t(sessionTime.elapsed())}});
  am::log::set_sink(nullptr);
}

void MainWindow::changeAttention(bool mark, const QString& asset, const QString& note) {
  if (!owner || finishing || closed || attentionWrite || !jobsWindow->writable() || !drafts->editable()) return;
  am::metadata::AttentionRequest request;
  request.action = mark ? "set" : "clear";
  if (!asset.isEmpty()) {
    request.ids.push_back(asset.toStdString());
    request.note = note.toStdString();
  } else {
    if (catalog->traversing() || catalog->foreignSelection()) return;
    for (const auto& range : catalog->selection->selection())
      for (int i = range.top(); i <= range.bottom(); ++i)
        request.ids.push_back(catalog->model->row(i).id.toStdString());
  }
  if (request.ids.empty()) return;
  request.stop = attentionWrite.emplace().get_token();
  if (options.attentionProgress)
    request.on_progress = [hook = options.attentionProgress, stop = request.stop] { hook(stop); };
  auto* cancel = new QToolButton(this);
  cancel->setObjectName("cancelAttention");
  cancel->setText(tr("Cancel Attention Changes"));
  statusBar()->addPermanentWidget(cancel);
  connect(cancel, &QToolButton::clicked, this, [cancel, source = *attentionWrite]() mutable {
    cancel->setEnabled(false);
    source.request_stop();
  });
  if (auto* input = findChild<QLineEdit*>("attentionNote")) input->setReadOnly(true);
  refresh();
  const auto identity = libraryId + "/" + asset;
  libraryWorker.start([this, cancel, source = owner, request = std::move(request), identity, note] {
    auto result = source->write([&](am::catalog::Catalog& cat) -> am::Result<void> {
      auto updated = am::metadata::attention(cat, request);
      if (!updated) return updated.error();
      return {};
    });
    QMetaObject::invokeMethod(this, [this, cancel, source, result = std::move(result), identity, note,
                                     typed = request.note.has_value()] {
      statusBar()->removeWidget(cancel);
      cancel->deleteLater();
      attentionWrite.reset();
      if (!closed && owner == source) {
        if (result) {
          catalog->reload();
          catalog->searchBar->refreshIndex();
        } else {
          if (auto* input = findChild<QLineEdit*>("attentionNote"))
            input->setReadOnly(!jobsWindow->writable() || !drafts->editable() || catalog->foreignSelection());
          if (typed) {
            noteFailed = true;
            catalog->inspector->keepNote(identity, note);
          }
          if (result.error().code != am::Errc::cancelled)
            warn(guiMessage(result.error()), result.error().message_id);
        }
        refresh();
      }
      emit attentionFinished();
    }, Qt::QueuedConnection);
  });
}

bool MainWindow::finishLibrary(Leave intent) {
  if (finishing) return false;
  if (fileActions->preparing()) {
    fileActions->cancel();
    if (!closeAfterCheck) fileActions->warn(FileActions::tr("A file change is already in progress."));
    return false;
  }
  if (restoringBackup && restoringBackup->isVisible() && !restoringBackup->closeForWindow()) return false;
  noteFailed = false;
  bool writingNote = false;
  if (auto* note = findChild<QLineEdit*>("attentionNote"); note && note->hasFocus() && note->isModified()) {
    if (!attentionWrite) {
      note->clearFocus();  // Leaving the field saves it.
      writingNote = attentionWrite.has_value();
    }
  }
  QScopedValueRollback guard(finishing, true);
  if (attentionWrite) {
    QEventLoop loop;
    connect(this, &MainWindow::attentionFinished, &loop, &QEventLoop::quit);
    if (!writingNote) attentionWrite->request_stop();
    loop.exec(QEventLoop::ExcludeUserInputEvents);
  }
  // The warning and the typed text are on screen. A second attempt closes.
  if (writingNote && noteFailed) return false;
  if (importing && !importing->allowClose()) return false;
  if (owner && (bulk->hasJob() || jobsWindow->hasWork())) {
    const auto pause = intent == Leave::change ? tr("Pause and Switch") :
                       intent == Leave::disconnect ? tr("Pause and Disconnect") : tr("Pause and Close");
    const auto wait = intent == Leave::change ? tr("Wait and Switch") :
                      intent == Leave::disconnect ? tr("Wait and Disconnect") : tr("Wait and Close");
    QStringList notes{tr("Paused work returns to the queue next time you open the library for writing. Changes already saved stay in place.")};
    if (jobsWindow->copying())
      notes << tr("After a pause, copying starts over from a new snapshot. Published backups stay intact.");
    rules::Question box(this, "closeJobs", tr("Active Jobs"),
        jobsWindow->closingSummary(libraryLabel->text(), bulk->hasJob()), notes,
        pause, tr("Stay"), rules::Question::Primary, wait);
    auto stay = [this] {
      QTimer::singleShot(0, this, [this, epoch = generation] {
        if (closed || finishing || epoch != generation || !owner) return;
        readLibrary(true);
        jobsWindow->pollBackup();
      });
      return false;
    };
    const int answer = box.exec();
    if (!answer) return stay();
    if (answer == 2) {
      const auto title = intent == Leave::change ? tr("Switching When Jobs Finish") :
                         intent == Leave::disconnect ? tr("Disconnecting When Jobs Finish") : tr("Closing When Jobs Finish");
      JobWaitDialog waiting(this, title, pause);
      const auto update = [&] {
        if (bulk->hasJob()) waiting.setActivity(bulk->activity(), bulk->activityPercent());
        else waiting.setActivity(jobsWindow->activity(), jobsWindow->activityPercent());
      };
      connect(jobsWindow, &JobCenter::activityChanged, &waiting, update);
      connect(bulk, &BulkController::activityChanged, &waiting, update);
      update();
      // No worker or stack-bound completion outlives this modal observation.
      // Let already posted input win before committing to the close.
      QTimer poll;
      const auto idle = [this] { return !bulk->hasJob() && jobsWindow->drained() && owner->idle(); };
      connect(&poll, &QTimer::timeout, &waiting, [&] {
        if (idle()) QTimer::singleShot(0, &waiting, [&waiting, idle] {
          if (waiting.isVisible() && idle()) waiting.accept();
        });
      });
      poll.start(50);  // Hypothesis: idle observation cadence while waiting.
      if (!waiting.exec()) return stay();
    }
  }
  if (!bulk->finish(false)) return false;
  if (!owner) return true;
  workingCopies->stop();
  owner->stop();
  cancelIndexUpdate();
  const bool leave = drafts->finish();
  catalog->searchBar->finishWrite();
  // Also covers an index task already submitted to the serial library worker.
  // The GUI continues to dispatch completions while the executor joins.
  QEventLoop loop;
  libraryWorker.start([this, source = owner, &loop] {
    jobsWindow->join();
    source->wait();
    QMetaObject::invokeMethod(&loop, &QEventLoop::quit, Qt::QueuedConnection);
  });
  loop.exec(QEventLoop::ExcludeUserInputEvents);
  if (!leave) {
    owner->reopen();
    QTimer::singleShot(0, workingCopies, [this] { workingCopies->scan(); });
    jobsWindow->startQueue();
    return false;
  }
  delete std::exchange(importing, nullptr);
  fileActions->reset();
  jobsWindow->reset();
  owner.reset();
  return true;
}

void MainWindow::closeEvent(QCloseEvent* event) {
  // The window closes by itself once the stopped file check has returned.
  closeAfterCheck = fileActions->preparing();
  if (!finishLibrary(Leave::close)) { event->ignore(); return; }
  QMainWindow::closeEvent(event);
  if (!event->isAccepted()) return;
  closed = true;
  if (attentionWrite) attentionWrite->request_stop();
  workingCopies->stop();
  if (manager) manager->close();
  cancelIndexUpdate();
  timer.stop();
  if (help && help->isVisible()) help->close();
  if (historyDialog) historyDialog->close();
  if (exportDialog) exportDialog->close();
  catalog->inspector->saveGeometry();
  catalog->inspector->reset();
  catalog->model->cancelStartup();
#ifdef AM_WITH_RENDER3D
  catalog->model->prioritizeView(this, true);
#endif
  if (!loaded || options.safe || !config.canSave(File::ui) ||
      config.problems.contains(File::ui)) return;
  rememberSelection();
  config.data.last_layout = capture();
  config.data.window_geometry = saveGeometry().toBase64().toStdString();
  save(File::ui);
}

void MainWindow::warn(const QString& message, const std::string& id) {
  if (message.isEmpty()) return;
  recordMessage(message, am::log::Level::warning, id);
  if (!warning->text().contains(message))
    warning->setText(warning->text().isEmpty() ? message : warning->text() + "  " + message);
  warning->setToolTip(warning->text());
}

void MainWindow::save(File file) {
  if (options.safe || !config.canSave(file)) return;
  ++pendingWrites;
  settingsWorker.start([this, copy = config, file] {
    auto error = writeSettings(copy, file);
    QMetaObject::invokeMethod(this, [this, file, error] {
      --pendingWrites;
      if (error.isEmpty()) {
        if (config.problems.contains(file)) {
          warning->setText(warning->text().remove(config.problems.at(file)).trimmed());
          config.problems.erase(file);
        }
      } else warn(error);
    });
  });
}

void MainWindow::applyTheme() {
  const auto& theme = config.data.theme;
  auto* hints = QGuiApplication::styleHints();
  const auto requested = theme == "dark" ? Qt::ColorScheme::Dark :
                         theme == "light" ? Qt::ColorScheme::Light : Qt::ColorScheme::Unknown;
  hints->setColorScheme(requested);
  applyScheme(requested == Qt::ColorScheme::Unknown ? hints->colorScheme() : requested);
}

app::Workspace MainWindow::capture() const {
  app::Workspace result;
  result.state = (suspendedLayout.isEmpty() ? saveState(app::config_version) : suspendedLayout).toBase64().toStdString();
  result.toolbar = !toolbar->isHidden();
  result.active_jobs_height = activeJobsHeight;
  auto* nav = findChild<QDockWidget*>("navigation");
  auto* preview = findChild<QDockWidget*>("preview");
  result.automatic_docks = automaticDocks && !nav->isFloating() && !preview->isFloating() &&
      (defaultColumnSizes.isEmpty() || defaultColumnSizes == QSize(nav->width(), preview->height()));
  catalog->capture(result);
  return result;
}

void MainWindow::resizeEvent(QResizeEvent* event) {
  QMainWindow::resizeEvent(event);
  arrangeStart();
  if (loaded && automaticDocks) sizeDefaultDocks();
  if (loaded) QTimer::singleShot(0, jobsWindow, &JobCenter::sizeDock);
}

void MainWindow::restoreSizing(const app::Workspace& space) {
  automaticDocks = space.automatic_docks;
  activeJobsHeight = space.active_jobs_height;
  defaultColumnSizes = {};
}
namespace {
int rowsHeight(QAbstractItemView* view) {
  auto* table = qobject_cast<QTableView*>(view);
  auto* tree = qobject_cast<QTreeView*>(view);
  auto* header = table ? table->horizontalHeader() : tree ? tree->header() : nullptr;
  int height = 2 * view->frameWidth();
  if (header && !header->isHidden()) height += qMax(header->sizeHint().height(), view->fontMetrics().height() + 2 * view->frameWidth());
  if (view->horizontalScrollBarPolicy() != Qt::ScrollBarAlwaysOff)
    height += view->horizontalScrollBar()->sizeHint().height();
  int fallback = table ? table->verticalHeader()->defaultSectionSize() : view->fontMetrics().height();
  for (int row = 0; row < 3; ++row) {
    int h = row < view->model()->rowCount(view->rootIndex()) ? view->sizeHintForRow(row) : 0;
    if (table && row < table->model()->rowCount()) h = table->rowHeight(row);
    if (auto* list = qobject_cast<QListView*>(view); list && list->wordWrap())
      h = qMax(h, view->visualRect(view->model()->index(row, 0, view->rootIndex())).height());
    if (h > 0) fallback = h;
    height += fallback;
    if (auto* list = qobject_cast<QListView*>(view)) height += 2 * list->spacing();
  }
  return height;
}
}  // namespace

void MainWindow::fitContent(QWidget* widget) {
  if (widget == catalog) {
    const int gap = catalog->layout()->spacing();
    // Keep room for results even when the current filters match nothing.
    // The empty page alone can be shorter than the wrapped filter controls.
    const int content = catalog->isTable() ? rowsHeight(catalog->table) :
        catalog->cards->gridSize().height() + 2 * catalog->cards->frameWidth();
    const auto bar = catalog->searchBar->minimumSizeHint();
    catalog->setMinimumSize(bar.width(), content + bar.height() + gap);
    return;
  }
  if (auto* view = qobject_cast<QAbstractItemView*>(widget)) {
    if (!view->model() || qobject_cast<QHeaderView*>(view) || view->window()->windowType() == Qt::Popup ||
        view == catalog->cards || view == catalog->table) return;
    for (auto* parent = view->parentWidget(); parent && !parent->isWindow(); parent = parent->parentWidget())
      if (qobject_cast<QAbstractItemView*>(parent) || qobject_cast<QComboBox*>(parent) ||
          (qobject_cast<QScrollArea*>(parent) && view->window()->objectName() != "restoreDialog")) return;
    if (view->objectName() == "newFiles") return;  // NewAsset grows the list with the file count.
    if (view->objectName() == "activeJobs") return;  // JobCenter::sizeDock fits this list to its rows.
    int needed = rowsHeight(view);
    if (view->objectName() == "jobTable")
      needed = qMax(needed, 3 * QPushButton(tr("Open")).sizeHint().height() + 2 * view->frameWidth());
    view->setMinimumHeight(qMin(needed, view->maximumHeight()));
    return;
  }
  if (!widget->isWindow() || widget->windowType() == Qt::Popup || !widget->layout() ||
      qobject_cast<QMessageBox*>(widget)) return;
  auto* layout = widget->layout();
  // Leave room for the title bar and borders, or the bottom row ends below the screen.
  const auto* handle = widget->windowHandle();
  const auto edges = handle ? handle->frameMargins() : QMargins();
  const auto available = widget->screen()->availableGeometry().marginsRemoved(edges).size();
  auto minimum = layout->totalMinimumSize();
  if (widget->property("scrollingForm").toBool()) return;
  if (widget == this) {
    minimum.setWidth(qMax(minimum.width(), menuBar()->sizeHint().width()));
    if (toolbar->isVisible()) minimum.setWidth(qMax(minimum.width(), toolbar->sizeHint().width()));
  }
  if (qobject_cast<rules::Question*>(widget) || qobject_cast<rules::NameDialog*>(widget)) {
    minimum.setWidth(qMax(minimum.width(), qMin(rules::questionWidth, available.width())));
  }
  if (widget->objectName() == "restoreDialog" || widget->objectName() == "bulkProgress" ||
      widget->objectName() == "newLibraryDialog" || widget->objectName() == "bulkPlan") {
    minimum.setWidth(qMax(minimum.width(), widget->sizeHint().width()));
  }
  if (widget->objectName() == "newAsset")
    minimum.setWidth(qMax(minimum.width(), qMin(rules::formWidth, available.width())));
  if (widget != this && layout->hasHeightForWidth()) {
    // A wizard page scrolls independently. Its preferred height must not
    // prevent the dialog from shrinking to the controls and three rows.
    const int height = widget->objectName() == "restoreDialog"
        ? layout->totalMinimumHeightForWidth(minimum.width()) : layout->totalHeightForWidth(minimum.width());
    minimum.setHeight(qMax(minimum.height(), height));
  }
  if (widget == this) {
    // Keep Qt's dynamic dock minimum, including the collapsed empty Jobs panel.
    // A row of query chips must not raise the initial 880 x 560 window's
    // minimum height when the last column of cards grows to fill the width.
    const bool initialSize = width() <= 880 && minimum.height() > 560;
    if (centralWidget() == center && (minimum != minimum.boundedTo(available) || initialSize)) {
      auto* area = new QScrollArea;
      area->setFrameShape(QFrame::NoFrame);
      area->setWidgetResizable(true);
      area->setAccessibleName(tr("Catalog"));
      auto* nav = findChild<QDockWidget*>("navigation");
      auto* label = nav->titleBarWidget()->findChild<QLabel*>();
      label->setToolTip(nav->windowTitle());
      label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
      nav->widget()->setMinimumWidth(nav->titleBarWidget()->minimumSizeHint().width());
      area->setWidget(takeCentralWidget());
      setCentralWidget(area);
      area->show();
      center->show();
    }
    if (auto* area = qobject_cast<QScrollArea*>(centralWidget())) {
      // Size changes to Row Height in table mode. Reserve one scrollbar
      // and keep the widest compact control fully accessible.
      const int width = catalog->searchBar->minimumSizeHint().width() +
                        area->verticalScrollBar()->sizeHint().width();
      if (area->minimumWidth() != width) {
        area->setMinimumWidth(width);
        minimum = minimum.expandedTo(layout->totalMinimumSize());
      }
    }
    const auto target = minimum.boundedTo(available);
    if (minimumSize() != target) setMinimumSize(target);
    return;
  }
  if (minimum.width() > available.width() || minimum.height() > available.height()) {
    // On a small screen scroll the form, leaving the dialog actions outside.
    if (auto* box = qobject_cast<QVBoxLayout*>(layout); box && box->count() &&
        !widget->property("scrollingForm").toBool()) {
      widget->setProperty("scrollingForm", true);
      // Qt moves the focus away from a control that gets another parent.
      const QPointer<QWidget> focus = widget->focusWidget();
      auto* body = new QWidget;
      body->setLayout(box);
      auto* outer = new QVBoxLayout(widget);
      if (widget->objectName() == "settingsDialog") {
        // Keep a single inset after moving the pages into the scroll area.
        rules::applySpacing(outer);
        box->setContentsMargins(0, 0, 0, 0);
      }
      auto* area = new QScrollArea;
      area->setFrameShape(QFrame::NoFrame);
      area->setWidgetResizable(true);
      area->setAccessibleName(widget->windowTitle());
      area->setWidget(body);
      for (auto* control : body->findChildren<QAbstractButton*>())
        if (qobject_cast<QCheckBox*>(control) || qobject_cast<QRadioButton*>(control))
          control->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
      outer->addWidget(area, 1);
      auto* last = box->itemAt(box->count() - 1);
      if (qobject_cast<QDialogButtonBox*>(last->widget()) || qobject_cast<QPushButton*>(last->widget())) {
        auto* buttons = last->widget();
        box->removeWidget(buttons);
        outer->addWidget(buttons);
      } else if (auto* row = qobject_cast<QHBoxLayout*>(last->layout())) {
        box->removeItem(row);
        outer->addLayout(row);
      }
      area->show();
      outer->activate();
      if (focus && focus != widget) {
        focus->show();  // A control of the button row is shown again only later.
        focus->setFocus();
      }
    }
  }
  if (widget->minimumSize() != minimum.boundedTo(available))
    widget->setMinimumSize(minimum.boundedTo(available));
}

QList<QSize> MainWindow::dockSizes() const {
  QList<QSize> result;
  for (const auto* name : {"navigation", "preview", "files", "details", "jobs"})
    if (const auto* dock = findChild<QDockWidget*>(name)) result.append(dock->size());
  return result;
}
void MainWindow::sizeDefaultDocks() {
  if (!automaticDocks) return;
  auto* nav = findChild<QDockWidget*>("navigation");
  auto* preview = findChild<QDockWidget*>("preview");
  auto* files = findChild<QDockWidget*>("files");
  auto* details = findChild<QDockWidget*>("details");
  if (preview->isFloating() || preview->isHidden()) return;
  constexpr double sideFraction = .17;  // Hypothesis for wide windows.
  constexpr int sideLimit = 360;         // Hypothesis in logical pixels.
  const int side = std::clamp(qRound(width() * sideFraction), 220, sideLimit);
  if (!nav->isFloating() && !nav->isHidden()) resizeDocks({nav, preview}, {side, side}, Qt::Horizontal);
  else resizeDocks({preview}, {side}, Qt::Horizontal);
  if (files->isFloating() || details->isFloating() || files->isHidden() || details->isHidden()) return;
  // Heights are meaningful only for the default column, not for panels that the user stacked as tabs.
  for (auto* dock : {preview, files, details})
    if (!tabifiedDockWidgets(dock).isEmpty()) return;
  auto* controls = preview->findChild<QWidget*>("previewImages");
  // The header is still hidden before the first selection. Measure its image action directly.
  const auto* header = preview->findChild<QPushButton*>("setCover");
  const auto* strip = preview->findChild<QWidget*>("previewHeader");
  const int headerHeight = strip->isHidden() ? header->sizeHint().height()
                                             : std::max(header->sizeHint().height(),strip->sizeHint().height());
  const int chrome = preview->titleBarWidget()->sizeHint().height() + controls->sizeHint().height() +
                     headerHeight + 2 * controls->parentWidget()->layout()->spacing() + 4;
  const int target = (side - 6) * 3 / 4 + chrome;
  const int fileHeight = std::max(files->minimumSizeHint().height(), files->fontMetrics().height() * 7);
  const int total = preview->height() + files->height() + details->height();
  resizeDocks({preview, files, details}, {target, fileHeight, std::max(1, total - target - fileHeight)}, Qt::Vertical);
  // Snapshot the applied split, after Qt has accounted for each panel minimum.
  layout()->activate();
  defaultColumnSizes = QSize(nav->width(), preview->height());
}

void MainWindow::applyCorners() {
  // Global preferences take precedence over any corners restored by Qt.
  setCorner(Qt::BottomLeftCorner, config.data.navigation_to_bottom ? Qt::LeftDockWidgetArea : Qt::BottomDockWidgetArea);
  setCorner(Qt::BottomRightCorner, config.data.side_panels_to_bottom ? Qt::RightDockWidgetArea : Qt::BottomDockWidgetArea);
}

void MainWindow::restore(const std::string& name) {
  AM_LOG(debug, "gui", "workspace.restore", "Restoring workspace", {{"workspace", name, am::log::FieldKind::path}});
  const auto apply = [this](const app::Workspace& space) {
    if (!restoreState(decode(space.state), app::config_version)) return false;
    restoreSizing(space);
    toolbar->setVisible(space.toolbar);
    catalog->restore(space);
    return true;
  };
  if (name != "Default" && config.data.spaces.contains(name) && apply(config.data.spaces.at(name))) {
    config.data.active = name;
  } else {
    if (name != "Default") warn(tr("Cannot restore the workspace. Using Default."));
    apply(defaults);
    config.data.active = "Default";
  }
  applyCorners();
  if (loaded) {
    suspendedLayout.clear();
    sizeDefaultDocks();
#ifdef AM_GUI_CONTAINER
    jobsWindow->dockRestored();
#endif
    if (!hasLibrary()) hideLibraryPanels();
  }
  refresh();
}

void MainWindow::changeWorkspace(const std::string& operation) {
  AM_LOG(debug, "gui", "workspace.change", "Workspace action", {{"operation", operation}});
  auto& settingsData = config.data;
  const auto current = settingsData.active;
  if (operation == "save_current") {
    auto& space = settingsData.spaces.at(current);
    auto updated = capture();
    updated.extensions = space.extensions;
    space = std::move(updated);
    save(File::workspaces);
    return;
  }
  if (operation == "reset") {
    restore(current);
    settingsData.last_layout.reset();
    save(File::ui);
    return;
  }
  if (operation == "default") restore("Default");
  else if (operation == "switch") {
    QDialog dialog(this);
    dialog.setObjectName("switchWorkspace");
    dialog.setWindowTitle(tr("Switch Workspace"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* choices = new QComboBox(&dialog);
    choices->setAccessibleName(tr("Workspace"));
    choices->addItem(tr("Default"), QStringLiteral("Default"));
    for (const auto& [name, space] : settingsData.spaces) {
      const auto key = QString::fromStdString(name);
      choices->addItem(key, key);
    }
    choices->setCurrentIndex(choices->findData(QString::fromStdString(current)));
    layout->addWidget(new QLabel(tr("Workspace"), &dialog));
    layout->addWidget(choices);
    rules::applySpacing(layout);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* apply = buttons->addButton(tr("Switch"), QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    const auto update = [choices, apply, active = choices->currentIndex()] {
      const bool same = choices->currentIndex() == active;
      apply->setEnabled(!same);
      apply->setToolTip(same ? tr("This workspace is already active.") : QString());
    };
    connect(choices, &QComboBox::currentIndexChanged, &dialog, update);
    update();
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    apply->setDefault(true);
    choices->setFocus();
    rules::sizeToContents(dialog);
    if (dialog.exec() != QDialog::Accepted || !apply->isEnabled()) return;
    restore(choices->currentData().toString().toStdString());
  } else {
    if (operation == "delete") {
      if (!rules::ask(this, "deleteWorkspace", tr("Delete Workspace"),
                      tr("Delete workspace “%1”?").arg(QString::fromStdString(current)),
                      tr("Its layout will be removed. Libraries and assets stay as they are."), tr("Delete"))) return;
      settingsData.spaces.erase(current);
      restore("Default");
    } else {
      const bool adding = operation == "save";
      QStringList taken{"Default"};
      for (const auto& entry : settingsData.spaces)
        if (adding || entry.first != current) taken << QString::fromStdString(entry.first);
      const auto name = rules::requestName(this, adding ? "saveWorkspace" : "renameWorkspace",
          adding ? tr("Save Workspace As") : tr("Rename Workspace"), tr("Workspace name"),
          adding ? tr("Save") : tr("Rename"), adding ? QString() : QString::fromStdString(current),
          taken, tr("This workspace name is already in use.")).toStdString();
      if (name.empty()) return;
      if (operation == "save") settingsData.spaces.emplace(name, capture());
      else {
        settingsData.spaces.emplace(name, settingsData.spaces.at(current));
        settingsData.spaces.erase(current);
      }
      settingsData.active = name;
    }
    save(File::workspaces);
  }
  // A settings snapshot belongs to the previously active workspace.
  settingsData.last_layout.reset();
  save(File::ui);
  refresh();
}

void MainWindow::hideLibraryPanels() {
  if (!loaded || !suspendedLayout.isEmpty()) return;
  // A temporary start page must never replace the user's saved dock visibility.
  suspendedLayout = saveState(app::config_version);
  for (auto* dock : findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly)) dock->hide();
}

void MainWindow::arrangeStart() {
  if (!startActions) return;
  const auto needed = 3 * openButton->width() + (startOpen->isHidden() ? 0 : startOpen->sizeHint().width()) +
                      3 * startActions->spacing() + 2 * rules::margin;
  startActions->setDirection(width() < needed ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
}

void MainWindow::refreshStartList() {
  const int selected = startLibraries->currentRow();
  startLibraries->clear();
  if (!opening) {
    for (const auto& ref : config.libraries.entries) {
      const auto path = QString::fromStdU16String(ref.path.u16string());
      auto title = ref.name.empty() ? path : QString::fromStdString(ref.name);
      auto issue = connections->reason(ref.library_id);
      if (!issue.isEmpty()) issue.prepend(" — ");
      const auto full = title + "\n" + QDir::toNativeSeparators(path) + issue;
      auto* item = new QListWidgetItem(full, startLibraries);
      item->setData(Qt::UserRole + 2, issue);
      item->setToolTip(plainTip(full));
      item->setData(Qt::UserRole, path);
      item->setData(Qt::UserRole + 1, QString::fromStdString(ref.library_id));
    }
  }
  const bool any = startLibraries->count() > 0;
  if (any) startLibraries->setCurrentRow(std::clamp(selected, 0, startLibraries->count() - 1));
  librariesHeading->setVisible(any);
  startLibraries->setVisible(any);
  startOpen->setVisible(any);
  placeholder->setVisible(!any || !errorText.isEmpty());
  arrangeStart();
}

void MainWindow::showStartPage(const QString& text) {
  hideLibraryPanels();
  refreshStartList();
  placeholder->setToolTip({});
  placeholder->setText(text);
  startPage->setAccessibleDescription(text);
  errorButton->setVisible(!opening && !errorText.isEmpty());
  openButton->setVisible(!opening);
  newButton->setVisible(!opening);
  restoreButton->setVisible(!opening);
  center->setCurrentWidget(startPage);
  if (!opening && !startLibraries->isHidden()) startLibraries->setFocus();
}

void MainWindow::updateLibraryLabel() {
  libraryLabel->setVisible(statusBar()->currentMessage().isEmpty() &&
                           catalog->searchBar->query.value("trash", "exclude") != "only");
}

void MainWindow::showErrorDetails(QWidget* parent) {
  rules::Question info(parent, "libraryErrorDetails", tr("Cannot Open Library"), tr("Error Details"), {}, {}, tr("Close"));
  info.addDetails(errorDetails.isEmpty() ? errorText : errorText + "\n" + errorDetails);
  recordMessage(errorText, am::log::Level::warning);
  info.exec();
}

void MainWindow::showOpenError(const Snapshot& result, const QString& path) {
  const auto full = QDir::toNativeSeparators(path);
  QStringList notes{rules::elideMiddle(full, font(), rules::questionWidth - 2 * rules::margin)};
  if (result.notLibrary) notes << tr("Choose a library folder, or create a new library.");
  auto* box = new rules::Question(this, "openLibraryError", tr("Cannot Open Library"), result.error, notes,
                                  tr("Open Another…"), tr("Close"), rules::Question::Primary, tr("Details…"));
  box->setAttribute(Qt::WA_DeleteOnClose);
  auto* location = box->findChildren<QLabel*>().at(1);
  location->setToolTip(plainTip(full));
  location->setAccessibleName(full);
  // Details is a child dialog. Keep the recovery choices available afterwards.
  disconnect(box->alternative, &QPushButton::clicked, box, nullptr);
  connect(box->alternative, &QPushButton::clicked, box, [this, box] { showErrorDetails(box); });
  connect(box, &QDialog::accepted, this, &MainWindow::chooseLibrary, Qt::QueuedConnection);
  box->open();
}

void MainWindow::chooseLibrary() {
  const auto path = pickLibraryFolder(this, tr("Open Library"), hasLibrary() ? libraryPath : QString(),
                                      qEnvironmentVariable("AM_GUI_TEST_ROOT"));
  if (!path.isEmpty()) openLibrary(path);
}

void MainWindow::openLibrary(const QString& path, const QString& expectedId) {
  if (switching) return;
  for (const auto& item : config.libraries.entries)
    if (hasLibrary() && item.library_id != libraryId.toStdString() &&
        sameFolder(item.path, path.toStdU16String()))
      return makeCurrent(item.library_id);
  if (!finishLibrary(Leave::change)) return;
  if (hasLibrary() && !options.safe && config.canSave(File::ui) && !config.problems.contains(File::ui)) {
    rememberSelection();
    save(File::ui);
  }
  cancelIndexUpdate();
  logLibraryClose();
  openTime.restart();
  if (manager) manager->close();
  bulk->reset();
  drafts->reset();
  ++generation;
  timer.stop();
  polling = false;
  opening = true;
  libraryPath = path;
  expected = expectedId;
  libraryId.clear();
  libraryLabel->clear();
  errorText.clear();
  showStartPage(tr("Opening library…"));
  catalog->open({}, {});
  refresh();
  readLibrary(false);
}

void MainWindow::readLibrary(bool poll) {
  polling = poll;
  libraryWorker.start([this, epoch = generation, path = libraryPath, poll, revision = jobsWindow->revision(),
                       names = poll ? jobsWindow->sourceNames() : nullptr,
                       id = poll ? libraryId : expected, hook = options.beforeInspect, source = owner] {
    const auto epoch0 = source ? source->writer_epoch() : 0;
    if (hook) hook();
    auto result = inspect(path, poll, id, options.safe, names);
    result.ownLock = source && (epoch0 % 2 || source->writer_epoch() != epoch0);
    if (poll) result.jobRevision = revision;
    QMetaObject::invokeMethod(this, [this, epoch, result, poll] {
      if (closed || epoch != generation) return;
      applySnapshot(result, poll);
    });
  });
}

void MainWindow::showIndexProblem(const QString& reason, bool retry, bool check) {
  opening = false;
  errorText = reason;
  errorDetails.clear();
  indexStatus->setText(check ? tr("The library check could not finish.") : tr("The library index needs an update."));
  indexHint->setText(reason);
  indexRetry->setVisible(retry);
  center->setCurrentWidget(indexPage);
  if (retry) indexRetry->setFocus();
  else indexPage->setFocus();
  refresh();
}

void MainWindow::cancelIndexUpdate() {
  if (!indexUpdate) return;
  indexUpdate->request_stop();
  indexUpdate.reset();
  recordMessage((checkingSession ? tr("Library check cancelled after %1 ms.")
                                 : tr("Library index update cancelled after %1 ms.")).arg(indexTime.elapsed()));
}

void MainWindow::updateIndex(const Snapshot& result) {
  // No active library, catalog reader or poll until the writer has closed.
  using Index = Snapshot::Index;
  if (result.index == Index::newer)
    return showIndexProblem(tr("This index was created by a newer version. Open it with a newer application."), false);
  if (options.safe)
    return showIndexProblem(tr("Safe mode cannot update the index. Reopen the library in normal mode."), false);
  if (result.index == Index::locked)
    return showIndexProblem(tr("The library is locked by another process. Close it there and retry."), true);
  if (result.index == Index::readOnly)
    return showIndexProblem(tr("The library is read-only. Restore write access and retry."), true);
  if (result.index == Index::unavailable)
    return showIndexProblem(tr("The index is unavailable. Check access to the library and retry."), true);

  opening = true;
  // Cancelling discovery does not join its OS open. Wait for this reader
  // before releasing it: Windows cannot rename an open index. Queue the
  // continuation so the discovery callback has dropped its own handle.
  if (connections->opening(result.id.toStdString())) {
    connect(connections, &Connections::changed, this, [this, epoch = generation, result] {
      if (!closed && generation == epoch) updateIndex(result);
    }, Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
    return;
  }
  auto background = config.libraries;
  if (background.disconnect(result.id.toStdString())) connections->sync(background);
  indexTime.restart();
  const auto stop = indexUpdate.emplace().get_token();
  checkingSession = result.index == Index::check;
  if (checkingSession) {
    indexStatus->setText(tr("Checking the library after an interruption…"));
    indexHint->setText(tr("Asset files are not changed."));
    indexRetry->hide();
    center->setCurrentWidget(indexPage);
    indexPage->setFocus();
  } else {
    // Recovery and WAL maintenance precede the first rebuild progress event.
    showStartPage(tr("Opening library…"));
  }
  refresh();
  libraryWorker.start([this, owner = owner, epoch = generation, path = libraryPath, id = result.id, stop,
                       check = checkingSession, hook = options.indexProgress, changed = options.syncChange] {
    QElapsedTimer last;
    last.start();
    auto progress = [&](std::size_t done, std::size_t total) {
      // Hypothesis: refresh at most ten times per second between endpoints.
      if (done <= 1 || done == total || last.elapsed() >= 100) {
        last.restart();
        QMetaObject::invokeMethod(this, [this, epoch, done, total] {
          if (closed || epoch != generation || !indexUpdate) return;
          if (done == 0) {
            checkingSession = false;
            indexHint->setText(tr("This happens once after an update. Asset files are not changed."));
            indexRetry->hide();
            center->setCurrentWidget(indexPage);
            indexPage->setFocus();
            recordMessage(tr("Library index update started."));
          }
          indexStatus->setText(done ? tr("Updating the library index… %1 of %2").arg(done).arg(total)
                                    : tr("Updating the library index…"));
        }, Qt::QueuedConnection);
      }
      if (hook) hook(done, stop);
    };
    if (stop.stop_requested()) return;
    auto updated = owner->exclusive([&]() -> am::Result<void> {
      if (check) {
        return app::reconcile_library(path.toStdU16String(), id.toStdString(), stop, progress,
                                      [&](std::size_t n) { return changed ? changed(n, stop) : am::Result<void>{}; });
      }
      auto result = app::rebuild_library(path.toStdU16String(), id.toStdString(), stop, progress);
      if (!result) return result.error();
      return {};
    });
    if (stop.stop_requested()) return;
    Snapshot next;
    if (updated) next = inspect(path, false, id, options.safe);
    else {
      next.error = guiMessage(updated.error());
      next.messageId = updated.error().message_id;
    }
    QMetaObject::invokeMethod(this, [this, epoch, next] {
      if (closed || epoch != generation || !indexUpdate) return;
      indexUpdate.reset();
      // Do not loop if the fresh inspection still cannot use the index.
      if (!next.error.isEmpty() || next.index != Snapshot::Index::ready) {
        const auto reason = next.error.isEmpty() ? tr("The updated index is unavailable.") : next.error;
        const auto message = checkingSession ? tr("Library check failed after %1 ms. %2")
                                             : tr("Library index update failed after %1 ms. %2");
        recordMessage(message.arg(indexTime.elapsed()).arg(reason), am::log::Level::error, next.messageId);
        showIndexProblem(reason, true, checkingSession);
        return;
      }
      recordMessage((checkingSession ? tr("Library checked in %1 ms.")
                                     : tr("Library index updated in %1 ms.")).arg(indexTime.elapsed()));
      applySnapshot(next, false);
    }, Qt::QueuedConnection);
  });
}

void MainWindow::applySnapshot(const Snapshot& result, bool poll) {
  polling = false;
  if (poll && finishing) return;
  if (!poll) opening = false;
  if (!poll && result.error.isEmpty()) {
    // File > Open and explicit startup paths must obey the same identity
    // checks as Connect. Only Locate may change an existing entry's path.
    const auto path = std::filesystem::absolute(libraryPath.toStdU16String()).lexically_normal();
    for (const auto& ref : config.libraries.entries) {
      const bool sameId = ref.library_id == result.id.toStdString();
      if (sameId == sameFolder(ref.path, path)) continue;
      Snapshot failure;
      failure.messageId = sameId ? "am.query.duplicate_library" : "am.query.wrong_library";
      failure.error = guiMessage(failure.messageId);
      failure.details = QString::fromStdU16String(ref.path.u16string()) + "\n" + libraryPath;
      applySnapshot(failure, false);
      return;
    }
  }
  if (!result.error.isEmpty()) {
    if (poll && (importing || drafts->hasChanges() || bulk->busy())) { warn(result.error, result.messageId); return; }
    logLibraryClose();
    recordMessage(result.error, am::log::Level::error, result.messageId);
    errorText = result.error;
    errorDetails = result.details;
    libraryLabel->clear();
    if (manager) manager->close();
    libraryId.clear();
    timer.stop();
    jobsWindow->reset();
    const bool manual = !poll && generation != 0;
    const auto path = QDir::toNativeSeparators(libraryPath);
    const auto reason = !manual && !expected.isEmpty() ? tr("Last library unavailable.") + " " + errorText : errorText;
    showStartPage(reason + "\n" + rules::elideMiddle(path, placeholder->font(), rules::formWidth) +
                  (result.notLibrary ? "\n" + tr("Choose a library folder, or create a new library.") : QString()));
    placeholder->setToolTip(plainTip(path));
    errorDetails = path + "\n" + errorDetails;
    if (manual) showOpenError(result, libraryPath);
    catalog->open({}, {});
    refresh();
    return;
  }
  if (!poll) {
    app::WindowOwner::Options policy;
    policy.safe = options.safe;
    policy.mode = app::WindowOwner::Mode::all;
    jobsWindow->retentionChanged(config.data.job_history_days);
    policy.history_before = jobsWindow->cutoff();
    policy.history_warning = [this, epoch = generation](const am::Error& error) {
      QMetaObject::invokeMethod(this, [this, epoch, error] {
        if (!closed && generation == epoch) warn(guiMessage(error), error.message_id);
      });
    };
    if (result.readOnly) policy.storage.mode = am::library::Mode::read_only;
    if (options.configureBackup) options.configureBackup(policy.jobs.backup);
    policy.jobs.before_import = options.beforeImport;
    policy.jobs.rebuild_progress = options.indexProgress;
    policy.jobs.configure_import_run = options.configureImportRun;
    policy.jobs.bulk_step = bulk->observer();
    policy.jobs.bulk_hook = bulk->resourceHook();
    policy.targets_changed = [this, epoch = generation] {
      QMetaObject::invokeMethod(this, [this, epoch] {
        if (owner && generation == epoch) drafts->pump();
      });
    };
    owner = std::make_shared<app::WindowOwner>(libraryPath.toStdU16String(), result.id.toStdString(), std::move(policy));
  }
  if (!poll && result.index != Snapshot::Index::ready) {
    updateIndex(result);
    return;
  }
  warn(result.warning, result.messageId);
  if (poll) {
    catalog->model->checkIndex();
    if (result.jobs) {
      const bool writable = jobsWindow->writable();
      jobsWindow->apply(result, true);
#ifdef AM_WITH_RENDER3D
      catalog->model->modelCacheWritable(jobsWindow->writable());
#endif
      if (writable != jobsWindow->writable()) refresh();
    }
    return;
  }
  libraryId = result.id;
  libraryAssets = result.assets;
  AM_LOG(info, "gui", "library.open", "Library opened",
         {{"library_id", libraryId.toStdString()}, {"path", libraryPath.toStdString(), am::log::FieldKind::path},
          {"assets", libraryAssets}, {"duration_ms", std::int64_t(openTime.elapsed())}});
  auto& refs = config.libraries.entries;
  const auto current = libraryId.toStdString();
  const auto path = std::filesystem::absolute(libraryPath.toStdU16String()).lexically_normal();
  std::erase_if(refs, [&](const auto& ref) { return ref.library_id == current || sameFolder(ref.path, path); });
  refs.insert(refs.begin(), {current, path, result.name.toStdString()});
  connections->sync(config.libraries);
  setStatus(libraryLabel, result.name);
  if (!suspendedLayout.isEmpty()) {
    const bool toolbarVisible = !toolbar->isHidden();
    restoreState(suspendedLayout, app::config_version);
    suspendedLayout.clear();
    toolbar->setVisible(toolbarVisible);
    applyCorners();
  }
  center->setCurrentWidget(catalog);
  catalog->model->openingReader = result.openingReader;
  catalog->open(libraryPath, libraryId);
  drafts->open();
  bulk->reset();
  catalog->setTable(catalog->isTable());
  // Measure the default split after the catalog has replaced the start page.
  layout()->activate();
  sizeDefaultDocks();
  if ((expected.isEmpty() || config.data.library_id != current) && !options.safe && config.canSave(File::libraries) && config.canSave(File::ui) &&
      !config.problems.contains(File::libraries) && !config.problems.contains(File::ui)) {
    rememberLibrary();
  }
  jobsWindow->apply(result, false);
#ifdef AM_WITH_RENDER3D
  catalog->model->modelCacheWritable(jobsWindow->writable());
#endif
  jobsWindow->startQueue();
  timer.start();
  // Source names come from import plans, which can be large: never before the catalog.
  if (result.jobs && result.jobs->namesPending)
    QTimer::singleShot(0, this, [this, epoch = generation] {
      if (epoch == generation && !closed && !polling && hasLibrary()) readLibrary(true);
    });
  refresh();
  emit libraryReady();
}

void MainWindow::rememberSelection() {
  if (!hasLibrary()) return;
  if (catalog->foreignSelection()) return;
  const auto id = catalog->selectedAsset();
  const auto key = libraryId.toStdString();
  if (id.isEmpty()) config.data.selected_assets.erase(key);
  else config.data.selected_assets[key] = id.toStdString();
}

void MainWindow::rememberLibrary() {
  config.data.library_id = config.data.last_id = libraryId.toStdString();
  config.data.library_path = libraryPath.toStdU16String();
  save(File::libraries);
  save(File::ui);
}

void MainWindow::showJobs() {
  auto* dock = findChild<QDockWidget*>("jobs");
  dock->show();
  dock->raise();
  // The list is hidden without jobs. A focus proxy to it would trap Tab before the panel.
  auto* list = dock->findChild<QTreeWidget*>("activeJobs");
  (list->isHidden() ? dock->findChild<QWidget*>("openJobCenter") : list)->setFocus();
}
#endif
