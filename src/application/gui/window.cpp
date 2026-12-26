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
#include <QAction>
#include <QDockWidget>
#include <QKeySequence>
#include <QMenuBar>
#include <QStatusBar>

#ifdef AM_GUI_CONTAINER
#include "catalog.hpp"
#include "connections.hpp"
#include "help.hpp"
#include "translations.hpp"
#include "am/application/library_service.hpp"
#include "am/application/window_owner.hpp"
#include "search.hpp"
#include <QApplication>
#include <QCloseEvent>
#include <QEventLoop>
#include <QScopedValueRollback>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileSystemModel>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleHints>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
QByteArray decode(const std::string& encoded) {
  return QByteArray::fromBase64(QByteArray::fromStdString(encoded), QByteArray::AbortOnBase64DecodingErrors);
}

void applyScheme(Qt::ColorScheme scheme) {
  static const auto platformStyle = QApplication::style()->name();
  static const auto platformPalette = QApplication::palette();
  const bool dark = scheme == Qt::ColorScheme::Dark;
  // Windows 10 accepts the dark hint, but its native controls still paint light.
  if (platformStyle.compare("windowsvista", Qt::CaseInsensitive) == 0) {
    const auto style = dark ? QStringLiteral("Fusion") : platformStyle;
    if (style.compare(QApplication::style()->name(), Qt::CaseInsensitive) != 0)
      QApplication::setStyle(style);
  }
  if (scheme == Qt::ColorScheme::Unknown) {
    QApplication::setPalette(platformPalette);
    return;
  }
  const auto palette = QApplication::palette();
  if ((palette.window().color().lightness() < palette.windowText().color().lightness()) != dark) {
    // Let Qt generate all roles if the platform did not supply a matching palette.
    QApplication::setPalette(QPalette(dark ? QColor(50, 52, 56) : QColor(240, 240, 240)));
  }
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
  setWindowTitle(tr("Asset catalog"));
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
  openButton = new QToolButton(startPage);
  openButton->setObjectName("openLibrary");
  openButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  startLayout->addWidget(openButton, 0, Qt::AlignHCenter);
  newButton = new QToolButton(startPage);
  newButton->setObjectName("newLibrary");
  newButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  startLayout->addWidget(newButton, 0, Qt::AlignHCenter);
  restoreButton = new QToolButton(startPage);
  restoreButton->setObjectName("restoreLibrary");
  restoreButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  startLayout->addWidget(restoreButton, 0, Qt::AlignHCenter);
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
  statusBar()->addWidget(catalog->status);
  statusBar()->addWidget(warning, 1);
  statusBar()->addPermanentWidget(catalog->searchBar->formats);
  statusBar()->addPermanentWidget(catalog->searchBar->retry);
  indicator = new QToolButton(this);
  indicator->setObjectName("decisions");
  indicator->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  statusBar()->addPermanentWidget(indicator);
  statusBar()->addPermanentWidget(new QLabel(options.safe ? tr("Safe mode") : tr("Normal mode"), this));
  if (options.safe) setWindowTitle(tr("Asset catalog — Safe mode"));
  options.record("widgets_ready");
  registerCommands();
  // Reserve built-in IDs before offering the registry to optional extensions.
  if (!options.safe && options.addCommands) options.addCommands(commands);
  buildActions();
  openButton->setDefaultAction(actions.at("file.open"));
  newButton->setDefaultAction(actions.at("library.new"));
  restoreButton->setDefaultAction(actions.at("library.restore"));
  bulk = new BulkController(this);
  jobsWindow = new JobCenter(this);
  jobsWindow->installDock(jobs);
  drafts->bind();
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
    catalog->searchBar->libraryNodes();
    catalog->searchBar->membership();
  });
  timer.setInterval(5000);  // Hypothesis: poll only while a library is connected.
  connect(&timer, &QTimer::timeout, this, [this] { if (!polling && hasLibrary()) readLibrary(true); });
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
    for (const auto& problem : config.libraries.warnings) warn(guiMessage(problem), problem.message_id);
    connections->sync(config.libraries);
    logDirectory = options.logDir;
    if (logDirectory.isEmpty()) {
      auto path = app::default_log_dir(options.executableDir.toStdU16String(), options.configDir.toStdU16String());
      if (path) logDirectory = QString::fromStdU16String(path->u16string());
    } else logDirectory = QDir(logDirectory).absolutePath();
    configureLog();
    recordMessage(options.safe ? tr("Safe mode") : tr("Normal mode"));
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
        }
        if (config.data.invalid_layout) warn(tr("Cannot restore the last layout. Using the saved workspace."));
        config.data.last_layout.reset();
      }
      applyCorners();
      options.record("layout_end");
      loaded = true;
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

bool MainWindow::finishLibrary() {
  if (finishing) return false;
  if (restoringBackup && restoringBackup->isVisible() && !restoringBackup->closeForWindow()) return false;
  QScopedValueRollback guard(finishing, true);
  if (importing && !importing->allowClose()) return false;
  bool wait = false;
  if (owner && (bulk->hasJob() || jobsWindow->hasWork())) {
    QMessageBox box(QMessageBox::Question, tr("Jobs are still active"),
                    tr("Pause at the next safe point, or wait for the current work to finish? "
                       "Changes already saved will stay in place."), QMessageBox::NoButton, this);
    if (jobsWindow->copying())
      box.setInformativeText(tr("After a pause, copying starts over from a new snapshot. Published backups stay intact."));
    box.setObjectName("closeJobs");
    auto* pause = box.addButton(tr("Pause and continue next time"), QMessageBox::AcceptRole);
    auto* finish = box.addButton(tr("Wait and close"), QMessageBox::ActionRole);
    auto* stay = box.addButton(tr("Stay"), QMessageBox::RejectRole);
    box.setDefaultButton(pause);
    box.setEscapeButton(stay);
    box.exec();
    if (box.clickedButton() != pause && box.clickedButton() != finish) return false;
    wait = box.clickedButton() == finish;
  }
  if (wait) {
    JobWaitDialog waiting(this);
    const auto update = [&] { waiting.setActivity(bulk->hasJob() ? bulk->activity() : jobsWindow->activity()); };
    connect(jobsWindow, &JobCenter::activityChanged, &waiting, update);
    connect(bulk, &BulkController::activityChanged, &waiting, update);
    connect(&waiting, &JobWaitDialog::pauseRequested, &waiting, [source = owner] { source->stop(); });
    update();
    waiting.show();
    // Keep the modal dialog responsive through both the edit and the
    // remaining queue. Accept it explicitly so modal F1 help returns home.
    if (!bulk->finish(true)) {
      waiting.accept();
      return false;
    }
    QEventLoop loop;
    libraryWorker.start([this, source = owner, &loop] {
      jobsWindow->join();
      source->wait();
      QMetaObject::invokeMethod(&loop, &QEventLoop::quit, Qt::QueuedConnection);
    });
    loop.exec();
    waiting.accept();
  } else if (!bulk->finish(false)) return false;
  if (!owner) return true;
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
    jobsWindow->startQueue();
    return false;
  }
  delete std::exchange(importing, nullptr);
  jobsWindow->reset();
  owner.reset();
  return true;
}

void MainWindow::closeEvent(QCloseEvent* event) {
  if (!finishLibrary()) { event->ignore(); return; }
  QMainWindow::closeEvent(event);
  if (!event->isAccepted()) return;
  closed = true;
  if (manager) manager->close();
  cancelIndexUpdate();
  timer.stop();
  if (help && help->isVisible()) help->close();
  if (historyDialog) historyDialog->close();
  if (exportDialog) exportDialog->close();
  catalog->inspector->saveGeometry();
  catalog->inspector->reset();
  catalog->model->cancelStartup();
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
  result.state = saveState(app::config_version).toBase64().toStdString();
  result.toolbar = !toolbar->isHidden();
  catalog->capture(result);
  return result;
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
    dialog.setWindowTitle(tr("Switch Workspace"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* choices = new QComboBox(&dialog);
    choices->addItem(tr("Default"), QStringLiteral("Default"));
    for (const auto& [name, space] : settingsData.spaces) {
      const auto key = QString::fromStdString(name);
      choices->addItem(key, key);
    }
    choices->setCurrentIndex(choices->findData(QString::fromStdString(current)));
    layout->addWidget(new QLabel(tr("Workspace"), &dialog));
    layout->addWidget(choices);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) return;
    restore(choices->currentData().toString().toStdString());
  } else {
    if (operation == "delete") {
      if (QMessageBox::question(this, tr("Delete Workspace"), tr("Delete the current workspace?")) != QMessageBox::Yes)
        return;
      settingsData.spaces.erase(current);
      restore("Default");
    } else {
      const auto name = QInputDialog::getText(this, operation == "save" ? tr("Save Workspace As") : tr("Rename Workspace"),
                                             tr("Workspace name")).trimmed().toStdString();
      if (name.empty()) return;
      if (name == "Default" || settingsData.spaces.contains(name)) {
        warn(tr("This workspace name is already in use."));
        return;
      }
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

void MainWindow::showStartPage(const QString& text) {
  placeholder->setText(text);
  startPage->setAccessibleDescription(text);
  openButton->setVisible(!opening);
  newButton->setVisible(!opening);
  restoreButton->setVisible(!opening);
  center->setCurrentWidget(startPage);
}

void MainWindow::chooseLibrary() {
  // Avoid native dialog history and QFileDialog's persistent QSettings state.
  QDialog dialog(this);
  dialog.setWindowTitle(tr("Open Library"));
  dialog.resize(560, 440);
  auto* layout = new QVBoxLayout(&dialog);
  auto* path = new QLineEdit(libraryPath, &dialog);
  path->setPlaceholderText(tr("Library directory"));
  layout->addWidget(path);
  auto* tree = new QTreeView(&dialog);
  auto* model = new QFileSystemModel(tree);
  model->setFilter(QDir::AllDirs | QDir::NoDotAndDotDot | QDir::Drives);
  model->setOption(QFileSystemModel::DontUseCustomDirectoryIcons);
  model->setRootPath({});
  tree->setModel(model);
  for (int i = 1; i < model->columnCount(); ++i) tree->hideColumn(i);
  tree->setHeaderHidden(true);
  layout->addWidget(tree);
  connect(tree->selectionModel(), &QItemSelectionModel::currentChanged, path,
          [path, model](const QModelIndex& index) { path->setText(model->filePath(index)); });
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel, &dialog);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  layout->addWidget(buttons);
  if (dialog.exec() && !path->text().isEmpty()) openLibrary(QDir::cleanPath(path->text()));
}

void MainWindow::openLibrary(const QString& path, const QString& expectedId) {
  if (switching) return;
  for (const auto& item : config.libraries.entries)
    if (hasLibrary() && item.library_id != libraryId.toStdString() &&
        item.path == std::filesystem::absolute(path.toStdU16String()).lexically_normal())
      return makeCurrent(item.library_id);
  if (!finishLibrary()) return;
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

void MainWindow::showIndexProblem(const QString& reason, bool retry) {
  opening = false;
  errorText = reason;
  errorDetails.clear();
  indexStatus->setText(tr("The library index needs an update."));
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
  recordMessage(tr("Library index update cancelled after %1 ms.").arg(indexTime.elapsed()));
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
  indexTime.restart();
  const auto stop = indexUpdate.emplace().get_token();
  indexStatus->setText(tr("Updating the library index…"));
  indexHint->setText(tr("This happens once after an update. Asset files are not changed."));
  indexRetry->hide();
  center->setCurrentWidget(indexPage);
  indexPage->setFocus();
  recordMessage(tr("Library index update started."));
  refresh();
  libraryWorker.start([this, owner = owner, epoch = generation, path = libraryPath, id = result.id, stop, hook = options.indexProgress] {
    QElapsedTimer last;
    last.start();
    auto progress = [&](std::size_t done, std::size_t total) {
      // Hypothesis: refresh at most ten times per second between endpoints.
      if (done <= 1 || done == total || last.elapsed() >= 100) {
        last.restart();
        QMetaObject::invokeMethod(this, [this, epoch, done, total] {
          if (closed || epoch != generation || !indexUpdate) return;
          indexStatus->setText(tr("Updating the library index… %1 of %2").arg(done).arg(total));
        }, Qt::QueuedConnection);
      }
      if (hook) hook(done, stop);
    };
    if (stop.stop_requested()) return;
    auto rebuilt = owner->exclusive([&]() -> am::Result<void> {
      auto result = app::rebuild_library(path.toStdU16String(), id.toStdString(), stop, progress);
      if (!result) return result.error();
      return {};
    });
    if (stop.stop_requested()) return;
    Snapshot next;
    if (rebuilt) next = inspect(path, false, id, options.safe);
    else {
      next.error = guiMessage(rebuilt.error());
      next.messageId = rebuilt.error().message_id;
    }
    QMetaObject::invokeMethod(this, [this, epoch, next] {
      if (closed || epoch != generation || !indexUpdate) return;
      indexUpdate.reset();
      // Do not loop if the fresh inspection still cannot use the index.
      if (!next.error.isEmpty() || next.index != Snapshot::Index::ready) {
        const auto reason = next.error.isEmpty() ? tr("The updated index is unavailable.") : next.error;
        recordMessage(tr("Library index update failed after %1 ms. %2").arg(indexTime.elapsed()).arg(reason),
                      am::log::Level::error, next.messageId);
        showIndexProblem(reason, true);
        return;
      }
      recordMessage(tr("Library index updated in %1 ms.").arg(indexTime.elapsed()));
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
      if (sameId == (ref.path == path)) continue;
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
    showStartPage(expected.isEmpty() ? errorText : tr("Last library unavailable. Open a library."));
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
  std::erase_if(refs, [&](const auto& ref) { return ref.library_id == current || ref.path == path; });
  refs.insert(refs.begin(), {current, path, result.name.toStdString()});
  connections->sync(config.libraries);
  setStatus(libraryLabel, result.name);
  center->setCurrentWidget(catalog);
  catalog->open(libraryPath, libraryId);
  drafts->open();
  bulk->reset();
  catalog->setTable(catalog->isTable());
  if ((expected.isEmpty() || config.data.library_id != current) && !options.safe && config.canSave(File::libraries) && config.canSave(File::ui) &&
      !config.problems.contains(File::libraries) && !config.problems.contains(File::ui)) {
    rememberLibrary();
  }
  jobsWindow->apply(result, false);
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
  dock->widget()->setFocus();
}
#endif
