#pragma once
#include <QMainWindow>
#ifdef AM_GUI_CONTAINER
#include "session.hpp"
#include "applications.hpp"
#include <stop_token>
#include <optional>
#include "am/foundation/log.hpp"
#include <QElapsedTimer>
class QListWidget;
class QPushButton;
class QHBoxLayout;
#include "am/automation/command_registry.hpp"
#include <QKeySequence>
#include <QMap>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
namespace am::application { class WindowOwner; }
namespace am::backup { struct CommonOptions; }
class FileActions;
class WorkingCopies;
class JobUpdates;
class JobCenter;
class RestoreDialog;
class ImportDialog;
namespace am::import { struct ScanRequest; struct RunHooks; }
class HelpWindow;
class DraftQueue;
class TagManager;
class BulkController;
class Connections;
class Catalog;
class AssetListModel;
class QTreeWidget;
class QStackedWidget;
class QLabel;
class QToolButton;

struct MenuPlace {
  am::contracts::CommandContext context;
  std::vector<std::string> groups;  // Ordered group paths or individual command IDs.
};

struct WindowOptions {
  QString executableDir, configDir;
  bool safe = false;
  std::function<void()> beforeInspect;
  std::function<void(am::automation::CommandRegistry&)> addCommands;
  std::function<QStringList(bool)> chooseAssetFiles{};
  std::function<void(std::stop_token)> beforeFileCheck{};
  QString initialLibrary{};
  std::function<void(const char*)> mark{};
  std::function<void(QWidget&)> probeShow{};
  std::function<void(size_t, std::stop_token)> beforeBulk{};
  QString language = "en", languageWarning{};
  QString logDir{}, logLevel{};
  bool noLog = false;
  std::function<void(std::size_t, std::stop_token)> indexProgress{};
  std::function<am::Result<void>(std::size_t, std::stop_token)> syncChange{};
  std::function<void(am::backup::CommonOptions&)> configureBackup{};
  std::function<void(am::import::ScanRequest&)> configureImport{};
  std::function<void(std::stop_token)> beforeImport{};
  std::function<void(am::import::RunHooks&)> configureImportRun{};
  am::catalog::query::OpenPolicy discovery{};
  programs::Hooks programHooks{};
  std::function<void(std::stop_token)> attentionProgress{};
  std::function<QString(QString)> chooseDiagnosticZip{};
  void record(const char* name) const { if (mark) mark(name); }
};
struct Binding {
  QKeySequence assigned, effective;
  bool custom = false, conflict = false;
};
using Bindings = std::map<std::string, Binding>;
std::vector<const am::contracts::Command*> menuOrder(std::vector<const am::contracts::Command*> commands, bool table);
QString commandPath(const am::contracts::Command& command, bool table, QString title = {});
Bindings resolveKeys(const std::vector<const am::contracts::Command*>& commands,
                     const std::map<std::string, std::string>& keys);
#endif

class MainWindow final : public QMainWindow {
  Q_OBJECT
public:
  bool hasPanels() const;
#ifndef AM_GUI_CONTAINER
  MainWindow();
#else
  explicit MainWindow(WindowOptions options);
  ~MainWindow() override;
  void showOnStartup() { showRequested = true; }
  void openLibrary(const QString& path, const QString& expectedId = {});
  bool ready() const { return loaded && !opening && !switching && pendingWrites == 0; }
  JobUpdates* observeJobs();
  bool hasLibrary() const { return !libraryId.isEmpty(); }
  const Settings& settings() const { return config; }
  const am::automation::CommandRegistry& registry() const { return commands; }
  QMenu* createPopupMenu() override;
  void bindContextMenu(QWidget* target, MenuPlace place);
  QMenu* contextMenu(QWidget* parent, const MenuPlace& place);
signals:
  void shown();
  void initialized();
  void libraryReady();
  void attentionFinished();
private:
  friend class FileActions;
  friend class programs::Page;
  QThreadPool copyQueue;
  friend class FileDrag;
  friend class WorkingCopies;
  WorkingCopies* workingCopies = nullptr;
  friend class NewAsset;
  FileActions* fileActions = nullptr;
  bool closeAfterCheck = false;
  friend class GuiTest;
  friend class ImportReview;
  friend class ImportDialog;
  ImportDialog* importing = nullptr;
  void showImport(const QStringList& paths = {});
  void dragEnterEvent(QDragEnterEvent*) override;
  void dropEvent(QDropEvent*) override;
  friend class RestoreDialog;
  QPointer<RestoreDialog> restoringBackup;
  QToolButton *newButton = nullptr, *restoreButton = nullptr;
  void newLibrary();
  friend class BackupDialog;
  friend class JobCenter;
  JobCenter* jobsWindow = nullptr;
  friend class Catalog;
  friend class Inspector;
  friend class DraftQueue;
  std::shared_ptr<app::WindowOwner> owner;
  DraftQueue* drafts = nullptr;
  friend class TagManager;
  QPointer<TagManager> manager;
  void manage(const std::string& tag = {}, const std::vector<std::string>& path = {});
  void manageMenu(QMenu*, const std::string& tag, const std::vector<std::string>& path);
  friend class BulkController;
  BulkController* bulk = nullptr;
  friend class Search;
  MainWindow(WindowOptions, std::unique_ptr<AssetListModel>);
  void acceptStartup();
  bool showRequested = false, restoring = false, closed = false;
  Catalog* catalog = nullptr;
  QStackedWidget* center = nullptr;
  QWidget* startPage = nullptr;
  QToolButton* errorButton = nullptr;
  QToolButton* openButton = nullptr;
  bool finishing = false;
  std::optional<std::stop_source> attentionWrite;
  bool noteFailed = false;
  void changeAttention(bool mark, const QString& asset = {}, const QString& note = {});
  enum class Leave { close, change, disconnect };
  bool finishLibrary(Leave);
  void closeEvent(QCloseEvent* event) override;
  QPointer<HelpWindow> help;
  void showHelp(const QString& target);
  bool eventFilter(QObject*, QEvent*) override;
  void registerCommands();
  void buildActions();
  void refresh();
  void paletteDialog();
  int lastSettingsPage = 0;
  void settingsDialog(bool keyboard, bool previewPage = false);
  void invoke(const std::string& id);
  void hideLibraryPanels();
  void refreshStartList();
  QByteArray suspendedLayout;
  QListWidget* startLibraries = nullptr;
  QPushButton* startOpen = nullptr;
  QHBoxLayout* startActions = nullptr;
  void arrangeStart();
  void showErrorDetails(QWidget* parent);
  void updateLibraryLabel();
  void showOpenError(const Snapshot&, const QString& path);
  QLabel* librariesHeading = nullptr;
  void showStartPage(const QString& text);
  void chooseLibrary();
  void connectLibrary(const std::string& expectedId = {}, QString path = {});
  void disconnectLibrary(std::string id);
  void libraryProperties(const std::string& id);
  void renameLibrary();
  void makeCurrent(std::string id, QString asset = {});
  void libraryMenu(QWidget*, QPoint, std::string id);
  void saveList();
  bool switching = false;
  QString editAfterSwitch;
  void editOther();
  void exportSelection();
  void rememberLibrary();
  void rememberSelection();
  void applyTheme();
  void applyCorners();
  bool automaticDocks = true;
  QList<QSize> draggedDocks;
  QList<QSize> dockSizes() const;
  int activeJobsHeight = 0;
  QSize defaultColumnSizes;
  void restoreSizing(const app::Workspace&);
  void sizeDefaultDocks();
  void fitContent(QWidget* widget);
  void resizeEvent(QResizeEvent*) override;
  void save(File file);
  void warn(const QString& message, const std::string& id = {});
  void recordMessage(const QString&, am::log::Level = am::log::Level::info, const std::string& id = {});
  void setStatus(QLabel*, const QString&);
  void configureLog();
  void logLibraryClose();
  void showHistory();
  void exportDiagnostics();
  QString logDirectory, diagnosticFolder;
  std::shared_ptr<am::log::Sink> fileLog;
  QElapsedTimer sessionTime, openTime;
  std::int64_t libraryAssets = -1;
  QStringList messages;
  QListWidget* historyList = nullptr;
  QDialog* historyDialog = nullptr;
  QDialog* exportDialog = nullptr;
  QThreadPool diagnosticWorker;
  void showJobs();
  void readLibrary(bool poll);
  void applySnapshot(const Snapshot& result, bool poll);
  void updateIndex(const Snapshot&);
  void cancelIndexUpdate();
  void showIndexProblem(const QString&, bool retry, bool check = false);
  QWidget* indexPage = nullptr;
  QLabel *indexStatus = nullptr, *indexHint = nullptr;
  QToolButton* indexRetry = nullptr;
  std::optional<std::stop_source> indexUpdate;
  bool checkingSession = false;
  QElapsedTimer indexTime;
  app::Workspace capture() const;
  void restore(const std::string& name);
  void changeWorkspace(const std::string& operation);
  bool available(std::string_view id) const;
  WindowOptions options;
  Connections* connections = nullptr;
  Settings config;
  app::Workspace defaults;
  QString libraryPath, libraryId, expected, errorText, errorDetails;
  bool loaded = false, opening = false, polling = false;
  int pendingWrites = 0;
  quint64 generation = 0;
  am::automation::CommandRegistry commands;
  std::map<std::string, QAction*> actions;
  QMap<QString, QMenu*> menus;
  QList<QAction*> catalogActions;
  QTimer timer;
  QToolBar* toolbar = nullptr;
  QToolButton* indicator = nullptr;
  QLabel *placeholder = nullptr, *libraryLabel = nullptr, *warning = nullptr;
  QThreadPool settingsWorker, libraryWorker;
#endif
};
