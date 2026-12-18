#pragma once
#include <QMainWindow>
#ifdef AM_GUI_CONTAINER
#include "session.hpp"
#include "am/automation/command_registry.hpp"
#include <QKeySequence>
#include <QThreadPool>
#include <QTimer>
class QTreeWidget;
class QStackedWidget;
class QLabel;
class QToolButton;

struct WindowOptions {
  QString executableDir, configDir;
  bool safe = false;
  std::function<void()> beforeInspect;
  std::function<void(am::automation::CommandRegistry&)> addCommands;
};
struct Binding {
  QKeySequence assigned, effective;
  bool custom = false, conflict = false;
};
using Bindings = std::map<std::string, Binding>;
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
  void openLibrary(const QString& path, const QString& expectedId = {});
  bool ready() const { return loaded && !opening && pendingWrites == 0; }
  bool hasLibrary() const { return !libraryId.isEmpty(); }
  const Settings& settings() const { return config; }
  const am::automation::CommandRegistry& registry() const { return commands; }
  QMenu* createPopupMenu() override;
  QMenu* contextMenu(QWidget* parent);
signals:
  void initialized();
  void libraryReady();
private:
  void closeEvent(QCloseEvent* event) override;
  void registerCommands();
  void buildActions();
  void refresh();
  void paletteDialog();
  void shortcutDialog();
  void chooseLibrary();
  void rememberLibrary();
  void applyTheme();
  void save(File file);
  void warn(const QString& message);
  void showJobs();
  void readLibrary(bool poll);
  void applySnapshot(const Snapshot& result, bool poll);
  void updateQuestions(const QList<Question>& questions);
  app::Workspace capture() const;
  void restore(const std::string& name);
  void changeWorkspace(const std::string& operation);
  bool available(std::string_view id) const;
  WindowOptions options;
  Settings config;
  app::Workspace defaults;
  std::string view = "cards";
  QString libraryPath, libraryId, expected, errorText, errorDetails;
  bool loaded = false, opening = false, polling = false;
  int pendingWrites = 0;
  quint64 generation = 0;
  am::automation::CommandRegistry commands;
  std::vector<std::string> commandOrder;
  std::map<std::string, QAction*> actions;
  QTimer timer;
  QToolBar* toolbar = nullptr;
  QStackedWidget* jobPages = nullptr;
  QTreeWidget* questions = nullptr;
  QToolButton* indicator = nullptr;
  QLabel *placeholder = nullptr, *libraryLabel = nullptr, *warning = nullptr;
  QThreadPool settingsWorker, libraryWorker;
#endif
};
