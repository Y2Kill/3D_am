#include "window.hpp"
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QFontDatabase>
#include <QMenuBar>
#include <QProcess>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QtTest>

#ifdef AM_GUI_CONTAINER
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QScopeGuard>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleHints>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QSemaphore>
#include <atomic>

int libraryFixture(const QString&, const QString&);
namespace {
const auto root = qEnvironmentVariable("AM_GUI_TEST_ROOT");
WindowOptions startup(const QString& dir) {
  return {dir, dir + "/config", false, {}, {}};
}
QAction* action(MainWindow& window, const char* id) {
  return window.findChild<QAction*>(QString::fromLatin1(id));
}
void input(const QString& name) {
  QTimer::singleShot(0, [name] {
    auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
    QVERIFY(dialog);
    dialog->setTextValue(name);
    dialog->accept();
  });
}
void switchTo(MainWindow& window, const QString& name, bool accept = true) {
  QTimer::singleShot(0, [name, accept] {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QVERIFY(dialog);
    auto* choices = dialog->findChild<QComboBox*>();
    if (!choices || choices->findData(name) < 0) {
      dialog->reject();
      QFAIL("Missing workspace");
    }
    choices->setCurrentIndex(choices->findData(name));
    dialog->done(accept ? QDialog::Accepted : QDialog::Rejected);
  });
  action(window, "workspace.switch")->trigger();
}
QByteArray read(const QString& file) {
  QFile f(file);
  if (!f.open(QIODevice::ReadOnly)) return {};
  return f.readAll();
}
bool write(const QString& file, const QByteArray& bytes) {
  QFile f(file);
  return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}
void shot(QWidget& widget, const QString& name) {
  QApplication::processEvents();
  QVERIFY(widget.grab().save(root + "/" + name + ".png"));
}
void shellShot(QWidget& widget, const QString& name) {
  QApplication::processEvents();
  QVERIFY(widget.grab().save(qEnvironmentVariable("AM_SHELL_SHOTS") + "/" + name + ".png"));
}
QStringList entries(const QWidget* widget) {
  QStringList result;
  for (const auto* item : widget->actions())
    result << (item->isSeparator() ? QStringLiteral("---") : item->text().remove('&'));
  return result;
}
QMenu* submenu(const QWidget* widget, const QString& title) {
  for (auto* item : widget->actions())
    if (item->text().remove('&') == title) return item->menu();
  return nullptr;
}
void initLibrary(const QString& path) {
  QCOMPARE(QProcess::execute(qEnvironmentVariable("AM_CLI_EXE"),
                            {"library", "init", path, "--name", "Sample library", "--json"}), 0);
}
QMap<QString, QByteArray> snapshot(const QString& dir, bool library = false) {
  QMap<QString, QByteArray> result;
  QDirIterator it(dir, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
  while (it.hasNext()) {
    const auto item = it.nextFileInfo();
    const auto name = QDir(dir).relativeFilePath(item.filePath());
    if (library && name.contains(QRegularExpression("^(index|state|userdata)\\.sqlite-(wal|shm)$"))) continue;
    result[name] = item.isDir() ? QByteArray("dir") :
      QByteArray::number(item.lastModified().toMSecsSinceEpoch()) + ':' + QByteArray::number(item.size()) + ':' +
      QCryptographicHash::hash(read(item.filePath()), QCryptographicHash::Sha256);
  }
  return result;
}
}  // namespace
#endif

class GuiTest final : public QObject {
  Q_OBJECT
private slots:
  void initTestCase() {
#ifdef Q_OS_WIN
    // The offscreen plugin has no native Windows font database.
    if (QApplication::platformName() != "offscreen") return;
    const auto font = QStandardPaths::locate(QStandardPaths::FontsLocation, QStringLiteral("segoeui.ttf"));
    const int id = QFontDatabase::addApplicationFont(font);
    const auto families = QFontDatabase::applicationFontFamilies(id);
    if (!families.isEmpty()) QApplication::setFont(QFont(families.first(), 10));
#endif
  }

  void windowLayout() {
#ifdef AM_GUI_CONTAINER
    QTemporaryDir dir(qEnvironmentVariable("AM_GUI_TEST_ROOT") + "/layout-XXXXXX");
    QVERIFY(dir.isValid());
    MainWindow window({QCoreApplication::applicationDirPath(), dir.path(), false, {}, {}});
    QTRY_VERIFY(window.ready());
#else
    MainWindow window;
#endif
    window.show();
    QApplication::processEvents();
    QVERIFY(window.isVisible());
    QVERIFY(window.centralWidget());
    QVERIFY(window.findChild<QStatusBar*>());
    QCOMPARE(window.findChildren<QDockWidget*>().size(), 3);
    QVERIFY(window.hasPanels());
    QCOMPARE(window.dockWidgetArea(window.findChild<QDockWidget*>("navigation")), Qt::LeftDockWidgetArea);
    QCOMPARE(window.dockWidgetArea(window.findChild<QDockWidget*>("details")), Qt::RightDockWidgetArea);
    QCOMPARE(window.dockWidgetArea(window.findChild<QDockWidget*>("jobs")), Qt::BottomDockWidgetArea);
    const auto menus = window.menuBar()->actions();
    QVERIFY(!menus.empty());
    QCOMPARE(menus.first()->text(), QStringLiteral("&File"));
    auto* menu = menus.first()->menu();
    QVERIFY(menu);
    auto* exit = window.findChild<QAction*>("file.exit");
    QVERIFY(exit && menu->actions().contains(exit));
    QCOMPARE(exit->text(), QStringLiteral("E&xit"));
    const QString path = qEnvironmentVariable("AM_GUI_SCREENSHOT");
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QVERIFY(window.grab().save(path));
#ifdef AM_GUI_CONTAINER
    shot(window, "empty");
    QTimer::singleShot(0, [] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      shot(*dialog, "palette");
      dialog->reject();
    });
    action(window, "tools.palette")->trigger();
#endif
    exit->trigger();
    QVERIFY(!window.isVisible());
  }

  void selftest() {
    QProcess child;
    QTemporaryDir dir(qEnvironmentVariable("AM_GUI_TEST_ROOT") + "/self-XXXXXX");
    QVERIFY(dir.isValid());
#ifdef AM_GUI_CONTAINER
    QVERIFY(write(dir.filePath("ui.toml"), "version=1\ntheme='dark'\nworkspace='Default'\nlibrary_id=''\n"));
#endif
    child.start(qEnvironmentVariable("AM_GUI_EXE"), {"--selftest", "--safe-mode", "--config-dir", dir.path()});
    QVERIFY(child.waitForFinished());
    QCOMPARE(child.exitStatus(), QProcess::NormalExit);
    QCOMPARE(child.exitCode(), 0);
#ifdef AM_GUI_CONTAINER
    const auto line = child.readAllStandardOutput();
    QVERIFY(line.startsWith("selftest=ok panels=3 qm_loaded=1 menu=1 config=1 indicator=1 source=explicit path="));
    QVERIFY(line.contains(QDir(dir.path()).dirName().toUtf8()));
    QVERIFY(line.contains(" theme=dark safe=1 "));
#else
    QCOMPARE(child.readAllStandardOutput().trimmed(), QByteArray("selftest=ok panels=3 qm_loaded=1"));
#endif
  }

#ifdef AM_GUI_CONTAINER
  void registry() {
    QTemporaryDir dir(root + "/registry-XXXXXX");
    auto options = startup(dir.path());
    bool invoked = false;
    options.addCommands = [&](auto& registry) {
      am::contracts::Command extra;
      extra.id = "test.extra";
      extra.title = "New Action";
      extra.group = "Extra";
      extra.scriptable = false;
      extra.run = [&](const auto&) -> am::Result<std::string> { invoked = true; return std::string("{}"); };
      QVERIFY(registry.add(std::move(extra)));
    };
    MainWindow window(options);
    window.show();
    QTRY_VERIFY(window.ready());
    auto* extra = action(window, "test.extra");
    QVERIFY(extra);
    QVERIFY(window.menuBar()->actions().last()->menu()->actions().contains(extra));
    QVERIFY(!window.createPopupMenu());
    for (const auto* name : {"navigation", "details", "jobs"}) {
      auto* dock = window.findChild<QDockWidget*>(name);
      QVERIFY(dock);
      QContextMenuEvent event(QContextMenuEvent::Mouse, dock->rect().center(), dock->mapToGlobal(dock->rect().center()));
      QApplication::sendEvent(dock, &event);
      QVERIFY(!QApplication::activePopupWidget());
    }
    QVERIFY(!action(window, "view.pending")->isEnabled());
    QCOMPARE(action(window, "file.open")->shortcut(), QKeySequence(QKeySequence::Open));
    QCOMPARE(action(window, "file.open")->shortcut().toString(QKeySequence::PortableText), "Ctrl+O");
    for (const auto* cmd : window.registry().all()) QVERIFY(!cmd->scriptable);
    for (const auto& [id, binding] : resolveKeys(window.registry().all(), {})) QVERIFY(!binding.conflict);
    auto* toolbar = window.findChild<QToolBar*>();
    QCOMPARE(toolbar->actions(), QList<QAction*>({action(window, "file.open"), action(window, "workspace.switch"),
                                                 action(window, "tools.palette")}));
    for (const auto* tool : toolbar->actions())
      QVERIFY(window.registry().find(tool->objectName().toStdString()));
    QTimer::singleShot(0, [] {
      auto* dialog = QApplication::activeModalWidget();
      auto* filter = dialog->findChild<QLineEdit*>();
      filter->setText("extra / new");
      QTest::keyClick(filter, Qt::Key_Return);
    });
    action(window, "tools.palette")->trigger();
    QVERIFY(invoked);
  }

  void contextMenus() {
    using Context = am::contracts::CommandContext;
    QTemporaryDir dir(root + "/menu-XXXXXX");
    auto options = startup(dir.path());
    std::string invoked;
    options.addCommands = [&](auto& registry) {
      const auto add = [&](const char* id, const char* group, const char* title, Context context) {
        am::contracts::Command command;
        command.id = id;
        command.group = group;
        command.title = title;
        command.contexts = context;
        command.run = [&, id](const auto&) -> am::Result<std::string> { invoked = id; return std::string("{}"); };
        QVERIFY(registry.add(std::move(command)));
      };
      add("test.delete", "Asset/Remove", "Move to Trash", Context::asset);
      add("test.open", "Asset", "Open", Context::asset);
      add("test.copy", "Asset/Copy", "Copy ID", Context::asset);
      add("test.other", "Asset/Copy", "Other", Context::file);
      add("test.global", "Asset/Copy", "Global", Context::global);
      add("test.hidden", "Hidden", "Hidden", Context::asset);
    };
    MainWindow window(options);
    window.show();
    QTRY_VERIFY(window.ready());
    const MenuPlace item{Context::asset, {"test.open", "Missing", "&Asset/Copy", "Asset/Remove", "Asset"}};
    auto* target = window.centralWidget();
    window.bindContextMenu(target, item);
    const QPoint point(20, 40);
    QContextMenuEvent event(QContextMenuEvent::Mouse, point, target->mapToGlobal(point));
    QApplication::sendEvent(target, &event);
    auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(menu);
    QCOMPARE(entries(menu), QStringList({"Open", "---", "Copy ID", "---", "Move to Trash"}));
    shellShot(*menu, "asset");
    menu->actions().at(2)->trigger();
    menu->close();
    QCOMPARE(invoked, std::string("test.copy"));
    std::unique_ptr<QMenu> other(window.contextMenu(&window, {Context::file, item.groups}));
    QVERIFY(other);
    QCOMPARE(entries(other.get()), QStringList({"Other"}));
    QVERIFY(!window.contextMenu(&window, {Context::asset, {}}));
    QVERIFY(!window.contextMenu(&window, {Context::global | Context::library,
      {"File", "View", "View/Panels", "View/Toolbars", "View/Theme", "Workspace", "Help", "File/Settings", "Asset/Copy"}}));
  }

  void viewMenu() {
    QTemporaryDir dir(root + "/view-XXXXXX");
    for (bool extend : {false, true}) {
      auto options = startup(dir.path());
      if (extend) options.addCommands = [](auto& registry) {
        am::contracts::Command extra;
        extra.id = "test.panel";
        extra.title = "Preview";
        extra.group = "View/Panels";
        extra.run = [](const auto&) -> am::Result<std::string> { return std::string("{}"); };
        QVERIFY(registry.add(std::move(extra)));
      };
      MainWindow window(options);
      window.show();
      QTRY_VERIFY(window.ready());
      QCOMPARE(entries(window.menuBar()), QStringList({"File", "View", "Workspace", "Help"}));
      auto* file = submenu(window.menuBar(), "File");
      QVERIFY(file && file->actions().contains(action(window, "file.settings")));
      auto* view = submenu(window.menuBar(), "View");
      QVERIFY(view);
      QCOMPARE(entries(view), QStringList({"Panels", "Toolbars", "---", "Command Palette…",
                                           "Show Pending Decisions", "---", "Theme"}));
      auto* panels = submenu(view, "Panels");
      auto* toolbars = submenu(view, "Toolbars");
      auto* theme = submenu(view, "Theme");
      QVERIFY(panels && toolbars && theme);
      QStringList expected{"Navigation", "Details", "Jobs"};
      if (extend) expected << "Preview";
      QCOMPARE(entries(panels), expected);
      QCOMPARE(entries(toolbars), QStringList({"Main Toolbar"}));
      QCOMPARE(entries(theme), QStringList({"System", "Light", "Dark"}));
      if (!extend) {
        view->popup(window.mapToGlobal(QPoint(30, 20)));
        shellShot(*view, "view");
        panels->popup(view->mapToGlobal(QPoint(view->width(), 0)));
        shellShot(*panels, "panels");
        panels->hide();
        view->hide();
      }
    }
  }

  void settingsDialog() {
    QTemporaryDir dir(root + "/dialog-XXXXXX");
    const auto options = startup(dir.path());
    MainWindow window(options);
    window.show();
    QTRY_VERIFY(window.ready());
    auto* settings = action(window, "file.settings");
    QVERIFY(settings);
#ifdef Q_OS_WIN
    QCOMPARE(settings->shortcut(), QKeySequence("Ctrl+,"));
#endif
    for (const bool cancel : {false, true}) {
      QTimer::singleShot(0, [cancel] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
        QCOMPARE(dialog->windowTitle(), "Settings");
        auto* pages = dialog->findChild<QListWidget*>();
        QVERIFY(pages && pages->count() == 2);
        QCOMPARE(pages->currentItem()->text(), "Appearance");
        auto* theme = dialog->findChild<QComboBox*>();
        QVERIFY(theme && theme->isVisible() && theme->isEnabled());
        QCOMPARE(theme->currentData().toString(), cancel ? "light" : "system");
        theme->setCurrentIndex(theme->findData("dark"));
        shellShot(*dialog, "appearance");
        pages->setCurrentRow(1);
        QVERIFY(dialog->findChild<QKeySequenceEdit*>()->isVisible());
        dialog->findChild<QDialogButtonBox*>()->button(cancel ? QDialogButtonBox::Cancel : QDialogButtonBox::Save)->click();
      });
      settings->trigger();
      QTRY_VERIFY(window.ready());
      QVERIFY(action(window, cancel ? "theme.light" : "theme.dark")->isChecked());
      QCOMPARE(readSettings(dir.path(), options.configDir).data.theme, std::string(cancel ? "light" : "dark"));
      action(window, "theme.light")->trigger();
      QTRY_VERIFY(window.ready());
    }
    bool opened = false;
    QTimer::singleShot(0, &window, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto* filter = dialog->findChild<QLineEdit*>();
      filter->setText("File / Settings / Keyboard");
      QTimer::singleShot(0, &window, [&] {
        auto* settingsWindow = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(settingsWindow);
        auto* pages = settingsWindow->findChild<QListWidget*>();
        settingsWindow->reject();
        QVERIFY(pages);
        QCOMPARE(pages->currentItem()->text(), "Keyboard");
        opened = true;
      });
      QTest::keyClick(filter, Qt::Key_Return);
    });
    action(window, "tools.palette")->trigger();
    QVERIFY(opened);
  }

  void shortcuts() {
    am::contracts::Command a, b, c;
    a.id = "a"; b.id = "b"; c.id = "c";
    a.default_shortcut = "Ctrl+X";
    b.default_shortcut = c.default_shortcut = "Ctrl+Y";
    for (bool reverse : {false, true}) {
      std::vector<const am::contracts::Command*> all{&a, &b, &c};
      if (reverse) std::reverse(all.begin(), all.end());
      auto keys = resolveKeys(all, {});
      QCOMPARE(keys["a"].effective, QKeySequence("Ctrl+X"));
      QVERIFY(keys["b"].conflict && keys["c"].conflict);
      keys = resolveKeys(all, {{"b","Ctrl+X"}});
      QVERIFY(keys["a"].conflict && keys["a"].effective.isEmpty());
      QCOMPARE(keys["b"].effective, QKeySequence("Ctrl+X"));
      keys = resolveKeys(all, {{"b","Ctrl+X"}, {"c","Ctrl+X"}});
      for (auto& [id, key] : keys) QVERIFY(key.conflict && key.effective.isEmpty());
    }
    QTemporaryDir dir(root + "/keys-XXXXXX");
    MainWindow window(startup(dir.path()));
    window.show();
    QTRY_VERIFY(window.ready());
    for (const bool reset : {false, true}) {
      QTimer::singleShot(0, [reset] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
        QCOMPARE(dialog->findChild<QListWidget*>()->currentItem()->text(), "Keyboard");
        auto* tree = dialog->findChild<QTreeWidget*>();
        QVERIFY(tree && tree->isVisible());
        QCOMPARE(tree->findItems("View / Panels / Details", Qt::MatchExactly).size(), 1);
        QCOMPARE(tree->findItems("View / Toolbars / Main Toolbar", Qt::MatchExactly).size(), 1);
        for (int i = 0; i < tree->topLevelItemCount(); ++i)
          if (tree->topLevelItem(i)->data(0, Qt::UserRole) == "file.open") tree->setCurrentItem(tree->topLevelItem(i));
        if (!reset) dialog->findChild<QKeySequenceEdit*>()->setKeySequence(QKeySequence("Ctrl+Q"));
        for (auto* button : dialog->findChildren<QPushButton*>())
          if (button->text() == (reset ? "Reset" : "Assign")) button->click();
        if (!reset) {
          shot(*dialog, "shortcuts");
          shellShot(*dialog, "keyboard");
        }
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
      });
      action(window, "tools.shortcuts")->trigger();
      QTRY_VERIFY(window.ready());
      QCOMPARE(action(window, "file.open")->shortcut(), QKeySequence(reset ? "Ctrl+O" : "Ctrl+Q"));
      QCOMPARE(action(window, "file.exit")->shortcut().isEmpty(), !reset);
      QTimer::singleShot(0, [&window] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        auto* tree = dialog->findChild<QTreeWidget*>();
        dialog->reject();
        QVERIFY(tree);
        QCOMPARE(tree->findItems("View / Theme / Dark", Qt::MatchExactly).size(), 1);
        QCOMPARE(tree->findItems("View / Panels / Details", Qt::MatchExactly).size(), 1);
        QCOMPARE(tree->findItems("View / Toolbars / Main Toolbar", Qt::MatchExactly).size(), 1);
        QCOMPARE(tree->findItems("View / Command Palette…", Qt::MatchExactly).size(), 1);
        for (const char* id : {"file.open", "file.exit"}) {
          auto* command = action(window, id);
          const auto rows = tree->findItems("File / " + command->text().remove('&'), Qt::MatchExactly);
          QCOMPARE(rows.size(), 1);
          QCOMPARE(rows.first()->text(1), command->shortcut().toString(QKeySequence::NativeText));
        }
      });
      action(window, "tools.palette")->trigger();
      Settings saved = readSettings(dir.path(), startup(dir.path()).configDir);
      QCOMPARE(saved.data.keys.contains("file.open"), !reset);
    }
  }

  void workspaces() {
    QTemporaryDir dir(root + "/spaces-XXXXXX");
    const auto options = startup(dir.path());
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY(window.ready());
      QVERIFY(!action(window, "workspace.delete")->isEnabled());
      auto* navigation = window.findChild<QDockWidget*>("navigation");
      navigation->setFloating(true);
      action(window, "view.details")->trigger();
      action(window, "view.toolbar")->trigger();
      input("Studio");
      action(window, "workspace.save")->trigger();
      QTRY_VERIFY(window.ready());
      const auto file = options.configDir + "/workspaces.toml";
      QVERIFY(!read(file).contains("geometry"));
      QVERIFY(write(file, read(file) + "\ngeometry = 'obsolete'\nextra = 42\n"));
      QVERIFY(writeSettings(window.settings(), File::workspaces).isEmpty());
      QVERIFY(!read(file).contains("geometry"));
      QVERIFY(read(file).contains("extra = 42"));
      window.setGeometry(40, 50, 720, 480);
      const auto bounds = window.geometry();
      navigation->setFloating(false);
      action(window, "view.details")->trigger();
      const auto before = snapshot(options.configDir);
      switchTo(window, "Studio", false);
      QTRY_VERIFY(window.ready());
      QCOMPARE(window.geometry(), bounds);
      QCOMPARE(snapshot(options.configDir), before);
      QVERIFY(!navigation->isFloating());
      QVERIFY(window.findChild<QDockWidget*>("details")->isVisible());
      action(window, "workspace.reset")->trigger();
      QCOMPARE(window.geometry(), bounds);
      QVERIFY(navigation->isFloating());
      QVERIFY(window.findChild<QDockWidget*>("details")->isHidden());
      action(window, "workspace.default")->trigger();
      QCOMPARE(window.geometry(), bounds);
      QVERIFY(!navigation->isFloating());
      QVERIFY(!window.findChild<QDockWidget*>("details")->isHidden());
      switchTo(window, "Studio");
      QCOMPARE(window.geometry(), bounds);
      QVERIFY(navigation->isFloating());
      QVERIFY(window.findChild<QDockWidget*>("details")->isHidden());
      switchTo(window, "Default");
      QCOMPARE(window.settings().data.active, std::string("Default"));
      switchTo(window, "Studio");
      input("Studio 2");
      action(window, "workspace.rename")->trigger();
      QTRY_VERIFY(window.ready());
    }
    MainWindow window(options);
    window.show();
    QTRY_VERIFY(window.ready());
    QCOMPARE(window.settings().data.active, std::string("Studio 2"));
    QVERIFY(window.findChild<QDockWidget*>("navigation")->isFloating());
    QVERIFY(window.findChild<QDockWidget*>("details")->isHidden());
    QVERIFY(window.findChild<QToolBar*>()->isHidden());
    QTimer::singleShot(0, [] {
      auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      box->button(QMessageBox::Yes)->click();
    });
    action(window, "workspace.delete")->trigger();
    QTRY_VERIFY(window.ready());
    QVERIFY(window.settings().data.spaces.empty());
    QVERIFY(!action(window, "workspace.delete")->isEnabled());
    auto settings = window.settings();
    settings.data.active = "Bad";
    settings.data.spaces.emplace("Bad", app::Workspace{"AAAA", "cards", true});
    QVERIFY(writeSettings(settings, File::workspaces).isEmpty());
    QVERIFY(writeSettings(settings, File::ui).isEmpty());
    MainWindow broken(options);
    QTRY_VERIFY(broken.ready());
    QCOMPARE(broken.settings().data.active, std::string("Default"));
    QVERIFY(broken.settings().data.spaces.contains("Bad"));
    QVERIFY(!broken.findChild<QLabel*>("warning")->text().isEmpty());
  }

  void windowGeometry() {
    QTemporaryDir dir(root + "/geometry-XXXXXX");
    QVERIFY(dir.isValid());
    auto options = startup(dir.path());
    const auto screen = QApplication::primaryScreen()->availableGeometry();
    const QRect normal(screen.topLeft() + QPoint(40, 60), QSize(680, 420));
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY(window.ready());
      window.setGeometry(normal);
      QTRY_COMPARE(window.geometry(), normal);
      QVERIFY(window.close());
    }
    const auto ui = options.configDir + "/ui.toml";
    QVERIFY(read(ui).contains("window_geometry"));
    {
      MainWindow next(options);
      next.show();
      QTRY_VERIFY(next.ready());
      QTRY_COMPARE(next.geometry(), normal);
      next.showMaximized();
      QTRY_VERIFY(next.isMaximized());
      QVERIFY(next.close());
    }
    const auto saved = snapshot(options.configDir);
    {
      options.safe = true;
      MainWindow safe(options);
      safe.show();
      QTRY_VERIFY(safe.ready());
      QVERIFY(!safe.isMaximized());
      QVERIFY(safe.geometry() != normal);
      QVERIFY(safe.close());
      options.safe = false;
    }
    QCOMPARE(snapshot(options.configDir), saved);
    {
      MainWindow next(options);
      next.show();
      QTRY_VERIFY(next.ready());
      QTRY_VERIFY(next.isMaximized());
      next.showNormal();
      QTRY_COMPARE(next.geometry(), normal);
      next.move(QApplication::primaryScreen()->virtualGeometry().bottomRight() + QPoint(100, 100));
      QVERIFY(!screen.intersects(next.frameGeometry()));
      QVERIFY(next.close());
    }
    MainWindow visible(options);
    visible.show();
    QTRY_VERIFY(visible.ready());
    QTRY_VERIFY(screen.contains(visible.frameGeometry().center()));
    QVERIFY(visible.findChild<QLabel*>("warning")->text().isEmpty());
    qInfo() << "Available screen" << screen << "restored frame" << visible.frameGeometry();
  }

  void theme() {
    QTemporaryDir dir(root + "/theme-XXXXXX");
    auto options = startup(dir.path());
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY(window.ready());
      action(window, "theme.dark")->trigger();
      QTRY_VERIFY(window.ready());
      QTRY_VERIFY(window.palette().window().color().lightness() < window.palette().windowText().color().lightness());
      shot(window, "dark");
    }
    MainWindow next(options);
    QTRY_VERIFY(next.ready());
    QVERIFY(action(next, "theme.dark")->isChecked());
    action(next, "theme.light")->trigger();
    QTRY_VERIFY(next.palette().window().color().lightness() > next.palette().windowText().color().lightness());
    action(next, "theme.system")->trigger();
    QTRY_VERIFY(next.ready());
    QCOMPARE(readSettings(dir.path(), options.configDir).data.theme, std::string("system"));
  }
#ifdef Q_OS_WIN
  void windowsTheme() {
    QCOMPARE(QApplication::platformName(), "windows");
    const auto native = QApplication::style()->name();
    const auto system = QApplication::styleHints()->colorScheme();
    QTemporaryDir dir(root + "/native-XXXXXX");
    QVERIFY(dir.isValid());
    MainWindow window(startup(dir.path()));
    window.show();
    QTRY_VERIFY(window.ready());
    const auto color = [] { return QApplication::palette().color(QPalette::Window); };
    const auto style = [] { return QApplication::style()->name().toLower(); };
    const bool vista = native.toLower() == "windowsvista";
    const auto systemColor = color();
    const auto systemStyle = style();
    action(window, "theme.light")->trigger();
    QTRY_VERIFY(window.ready());
    QCOMPARE(style(), native.toLower());
    const auto light = color();
    qInfo() << "Light" << style() << light.name();
    shot(window, "light-windows");
    action(window, "theme.dark")->trigger();
    QTRY_VERIFY(window.ready());
    qInfo() << "Dark" << style() << color().name();
    shot(window, "dark-windows");
    QVERIFY(color().lightness() < light.lightness());
    QVERIFY(color().lightness() < QApplication::palette().windowText().color().lightness());
    if (vista) QCOMPARE(style(), "fusion");
    action(window, "theme.system")->trigger();
    QTRY_VERIFY(window.ready());
    qInfo() << "System" << system << style() << color().name();
    QTRY_COMPARE(QApplication::styleHints()->colorScheme(), system);
    QTRY_COMPARE(style(), systemStyle);
    QTRY_COMPARE(color(), systemColor);
    if (vista) QCOMPARE(style(), system == Qt::ColorScheme::Dark ? "fusion" : "windowsvista");
  }
#endif
  // Installation and portable paths: specification 3.7 and 14.7 item 2.
  void portable() {
    QTemporaryDir dir(root + "/portable-XXXXXX");
    QVERIFY(dir.isValid());
    const auto exe = dir.filePath("app");
    const auto data = exe + "/data";
    const auto library = dir.filePath("library");
    QVERIFY(QDir().mkpath(exe));
    QVERIFY(QDir().mkpath(library));
    const auto loc = app::user_config_dir(exe.toStdU16String());
    QVERIFY(loc && loc->source == app::ConfigSource::system);
    QVERIFY(write(exe + "/portable.flag", {}));
    auto portable = app::user_config_dir(exe.toStdU16String());
    QVERIFY(portable && portable->source == app::ConfigSource::portable);
    auto explicitLoc = app::user_config_dir(exe.toStdU16String(), library.toStdU16String());
    QVERIFY(explicitLoc && explicitLoc->source == app::ConfigSource::explicit_dir);
    auto stored = app::stored_library_path(*portable, library.toStdU16String());
    QVERIFY(stored && stored->generic_string() == "../library");
#ifdef Q_OS_WIN
    auto other = app::stored_library_path(*portable, exe.startsWith("C:", Qt::CaseInsensitive) ? "D:/lib" : "C:/lib");
#else
    auto other = app::stored_library_path(*portable, "/proc");
#endif
    QVERIFY(other && other->is_absolute());
    QVERIFY(write(data, "not a directory"));
    WindowOptions options{exe, {}, false, {}, {}};
    {
      MainWindow window(options);
      QTRY_VERIFY(window.ready());
      QVERIFY(!window.settings().writable);
      QCOMPARE(window.settings().source, "portable.flag");
      QVERIFY(!window.findChild<QLabel*>("warning")->text().isEmpty());
    }
    QVERIFY(QFile::remove(data));
    auto env = QProcessEnvironment::systemEnvironment();
    for (auto* key : {"APPDATA", "XDG_CONFIG_HOME", "HOME", "USERPROFILE", "LOCALAPPDATA"}) {
      const auto location = dir.filePath(key);
      QVERIFY(QDir().mkpath(location));
      env.insert(key, location);
    }
    env.insert("AM_GUI_TEST_EXE_DIR", exe);
    const auto before = snapshot(dir.path());
    QProcess child;
    child.setProcessEnvironment(env);
    child.setWorkingDirectory(dir.path());
    child.start(qEnvironmentVariable("AM_GUI_EXE"), {"--selftest"});
    QVERIFY(child.waitForFinished());
    QCOMPARE(child.exitCode(), 0);
    QVERIFY(child.readAllStandardOutput().contains("source=portable.flag path=<exe-dir>/data"));
    QVERIFY(QFileInfo(data).isDir());
    auto after = snapshot(dir.path());
    after.remove("app/data");
    QCOMPARE(before, after);
    auto s = readSettings(exe, {});
    s.data.library_id = "test";
    s.data.library_path = library.toStdU16String();
    QVERIFY(writeSettings(s, File::libraries).isEmpty());
    QVERIFY(read(data + "/libraries.toml").contains("../library"));
    QVERIFY(writeSettings(s, File::ui).isEmpty());
    QCOMPARE(readSettings(exe, {}).data.library_path.generic_string(), std::string("../library"));
  }

  void settingsFiles() {
    QTemporaryDir dir(root + "/files-XXXXXX");
    auto options = startup(dir.path());
    QVERIFY(QDir().mkpath(options.configDir));
    const auto ui = options.configDir + "/ui.toml";
    const auto spaces = options.configDir + "/workspaces.toml";
    QVERIFY(write(ui, "bad ["));
    QVERIFY(write(spaces, "version = 9\n"));
    {
      MainWindow damaged(options);
      damaged.show();
      QTRY_VERIFY(damaged.ready());
      QVERIFY(damaged.close());
    }
    QCOMPARE(read(ui), "bad [");
    QVERIFY(QDir(options.configDir).entryList({"ui.toml.broken-*"}).isEmpty());
    MainWindow window(options);
    QTRY_VERIFY(window.ready());
    QVERIFY(!window.findChild<QLabel*>("warning")->text().isEmpty());
    QCOMPARE(read(ui), "bad [");
    QVERIFY(!action(window, "workspace.save")->isEnabled());
    QVERIFY(!writeSettings(window.settings(), File::workspaces).isEmpty());
    QCOMPARE(read(spaces), "version = 9\n");
    action(window, "theme.light")->trigger();
    QTRY_VERIFY(window.ready());
    const auto backups = QDir(options.configDir).entryList({"ui.toml.broken-*"});
    QCOMPARE(backups.size(), 1);
    QCOMPARE(read(options.configDir + "/" + backups.first()), "bad [");
    QCOMPARE(readSettings(dir.path(), options.configDir).data.theme, std::string("light"));
    QVERIFY(write(ui, read(ui) + "\nextra_setting = 42\n"));
    // A link to the old inode retains its bytes across atomic replacement.
    const auto previous = dir.filePath("previous");
    std::error_code ec;
    std::filesystem::create_hard_link(ui.toStdU16String(), previous.toStdU16String(), ec);
    QVERIFY(!ec);
    const auto original = read(ui);
    action(window, "theme.dark")->trigger();
    QTRY_VERIFY(window.ready());
    QCOMPARE(read(previous), original);
    QVERIFY(read(ui) != original);
    QVERIFY(read(ui).contains("extra_setting = 42"));
    QVERIFY(write(ui, "version = 99\n"));
    action(window, "theme.system")->trigger();
    QTRY_VERIFY(window.ready());
    QCOMPARE(read(ui), "version = 99\n");
    MainWindow newer(options);
    QTRY_VERIFY(newer.ready());
    QVERIFY(!action(newer, "theme.light")->isEnabled());
  }

  void library() {
    QTemporaryDir dir(root + "/library-XXXXXX");
    auto options = startup(dir.path());
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    QSemaphore gate;
    std::atomic_bool called = false, background = false;
    options.beforeInspect = [&] {
      background = !QThread::isMainThread();
      if (!called.exchange(true)) gate.tryAcquire(1, 5000); // Hypothesis: guard failed test.
    };
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY(window.ready());
      window.openLibrary(dir.filePath("missing"));
      QTRY_VERIFY(called.load());
      QVERIFY(background.load());
      QVERIFY(!window.ready());
      window.openLibrary(lib);
      gate.release();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
      QVERIFY(window.hasLibrary());
      QVERIFY(action(window, "view.pending")->isEnabled());
      auto* jobs = window.findChild<QDockWidget*>("jobs");
      jobs->hide();
      action(window, "view.pending")->trigger();
      QVERIFY(jobs->isVisible());
      auto* empty = jobs->findChild<QLabel*>();
      QVERIFY(empty && empty->isVisible());
      QCOMPARE(empty->text(), "No pending decisions");
      QVERIFY(!jobs->findChild<QTreeWidget*>()->isVisible());
      QVERIFY(!action(window, "file.error")->isEnabled());
      auto* center = window.findChild<QLabel*>("catalog");
      QVERIFY(center->text().contains("Sample library"));
      QVERIFY(center->text().contains("Assets: 0"));
      shot(window, "library");
      window.openLibrary(dir.filePath("missing"));
      QTRY_VERIFY(window.ready());
      QVERIFY(!window.hasLibrary());
      QVERIFY(!action(window, "view.pending")->isEnabled());
      QVERIFY(action(window, "file.error")->isEnabled());
      QVERIFY(!center->text().isEmpty());
      QTimer::singleShot(0, [] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        const auto details = box->detailedText();
        box->accept();
        QVERIFY(details.contains("am."));
      });
      action(window, "file.error")->trigger();
    }
    {
      MainWindow reopened(options);
      QTRY_VERIFY(reopened.ready());
      QVERIFY(reopened.hasLibrary());
    }
    QVERIFY(QDir().rename(lib, dir.filePath("offline")));
    {
      MainWindow offline(options);
      QTRY_VERIFY(offline.ready());
      QVERIFY(!offline.hasLibrary());
      QVERIFY(offline.findChild<QLabel*>("catalog")->text().contains("unavailable"));
    }
    initLibrary(lib);
    MainWindow different(options);
    QTRY_VERIFY(different.ready());
    QVERIFY(!different.hasLibrary());
  }

  void safeMode() {
    QTemporaryDir dir(root + "/safe-XXXXXX");
    auto options = startup(dir.path());
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY(window.ready());
      action(window, "view.details")->trigger();
      input("Custom");
      action(window, "workspace.save")->trigger();
      QTRY_VERIFY(window.ready());
    }
    const auto configBefore = snapshot(options.configDir);
    const auto before = snapshot(lib + "/.am", true);
    options.safe = true;
    bool extension = false;
    options.addCommands = [&](auto&) { extension = true; };
    {
      MainWindow safe(options);
      safe.show();
      QTRY_VERIFY(safe.ready());
      QVERIFY(!extension);
      QVERIFY(!safe.findChild<QDockWidget*>("details")->isHidden());
      QVERIFY(!action(safe, "workspace.save")->isEnabled());
      QVERIFY(safe.windowTitle().contains("Safe mode"));
      const auto originalTheme = safe.settings().data.theme;
      for (const auto* id : {"theme.light", "theme.dark", "theme.system"}) {
        auto* theme = action(safe, id);
        QVERIFY(!theme->isEnabled());
        QCOMPARE(theme->toolTip(), "Safe mode: settings are read-only");
        theme->trigger();
      }
      for (const auto* id : {"file.settings", "tools.shortcuts"}) {
        QVERIFY(action(safe, id)->isEnabled());
        QTimer::singleShot(0, [] {
          auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
          QVERIFY(dialog);
          const auto close = qScopeGuard([dialog] { dialog->reject(); });
          auto* pages = dialog->findChild<QListWidget*>();
          for (int row : {0, 1}) {
            pages->setCurrentRow(row);
            bool explained = false;
            for (auto* label : dialog->findChildren<QLabel*>())
              if (label->isVisible() && label->text() == "Safe mode: settings are read-only") explained = true;
            QVERIFY(explained);
          }
          QVERIFY(!dialog->findChild<QComboBox*>()->isEnabled());
          QVERIFY(!dialog->findChild<QKeySequenceEdit*>()->isEnabled());
          for (auto* button : dialog->findChildren<QPushButton*>())
            if (button->text() == "Assign" || button->text() == "Reset") QVERIFY(!button->isEnabled());
          auto* save = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save);
          QVERIFY(!save->isEnabled());
          save->click();
          shellShot(*dialog, "safe-settings");
        });
        action(safe, id)->trigger();
      }
      QTRY_VERIFY(safe.ready());
      QCOMPARE(safe.settings().data.theme, originalTheme);
      QCOMPARE(snapshot(options.configDir), configBefore);
      safe.openLibrary(lib);
      QTRY_VERIFY(safe.ready());
      QVERIFY(safe.hasLibrary());
      QVERIFY(!QFileInfo::exists(lib + "/.am/library.lock"));
      QCOMPARE(snapshot(lib + "/.am", true), before);
      shot(safe, "safe");
    }
    QCOMPARE(snapshot(options.configDir), configBefore);
    QCOMPARE(snapshot(lib + "/.am", true), before);
  }

  void writerOwner() {
    QTemporaryDir dir(root + "/owner-XXXXXX");
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    QProcess owner;
    owner.start(QCoreApplication::applicationFilePath(), {"--owner", lib});
    QVERIFY(owner.waitForReadyRead());
    QCOMPARE(owner.readLine().trimmed(), "locked");
    auto locked = [&] {
      QProcess cli;
      cli.start(qEnvironmentVariable("AM_CLI_EXE"), {"library", "info", lib, "--json"});
      if (!cli.waitForFinished()) return QString();
      return QJsonDocument::fromJson(cli.readAllStandardOutput()).object().value("owner").toString();
    };
    QCOMPARE(locked(), "locked");
    MainWindow window(startup(dir.path()));
    QTRY_VERIFY(window.ready());
    window.openLibrary(lib);
    QTRY_VERIFY(window.ready());
    QVERIFY(window.hasLibrary());
    QCOMPARE(locked(), "locked");
    owner.write("\n");
    QVERIFY(owner.waitForFinished());
    QCOMPARE(locked(), "free");
  }

  void decisions() {
    QTemporaryDir dir(root + "/decisions-XXXXXX");
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    QCOMPARE(QProcess::execute(QCoreApplication::applicationFilePath(), {"--question", lib}), 0);
    MainWindow window(startup(dir.path()));
    window.show();
    QTRY_VERIFY(window.ready());
    action(window, "view.jobs")->trigger();
    window.openLibrary(lib);
    QTRY_VERIFY(window.ready());
    auto* indicator = window.findChild<QToolButton*>("decisions");
    QVERIFY(indicator->isVisible());
    QCOMPARE(indicator->text(), "Needs decision: 1");
    QTest::mouseClick(indicator, Qt::LeftButton);
    auto* jobs = window.findChild<QDockWidget*>("jobs");
    QVERIFY(jobs->isVisible());
    auto* tree = jobs->findChild<QTreeWidget*>();
    QVERIFY(tree->isVisible());
    QVERIFY(!jobs->findChild<QLabel*>()->isVisible());
    QCOMPARE(tree->topLevelItemCount(), 1);
    QCOMPARE(tree->topLevelItem(0)->text(1), "dev.probe");
    QCOMPARE(tree->topLevelItem(0)->text(2), "Continue the test job?");
    shot(window, "decisions");
    // The window stays open while another process enqueues a second decision.
    QCOMPARE(QProcess::execute(QCoreApplication::applicationFilePath(), {"--question", lib}), 0);
    QTRY_COMPARE_WITH_TIMEOUT(indicator->text(), QString("Needs decision: 2"), 20000);
    QCOMPARE(tree->topLevelItemCount(), 2);
  }
#endif

  void version() {
    QByteArray versions[2];
    int i = 0;
    for (const auto* variable : {"AM_CLI_EXE", "AM_GUI_EXE"}) {
      QProcess child;
      child.start(qEnvironmentVariable(variable), {"--version"});
      QVERIFY(child.waitForFinished());
      QCOMPARE(child.exitStatus(), QProcess::NormalExit);
      QCOMPARE(child.exitCode(), 0);
      versions[i++] = child.readAllStandardOutput();
    }
    QVERIFY(!versions[0].isEmpty());
    QCOMPARE(versions[0], versions[1]);
  }
};
int main(int argc, char** argv) {
  QApplication application(argc, argv);
#ifdef AM_GUI_CONTAINER
  const auto args = application.arguments();
  if (args.size() == 3 && (args.at(1) == "--owner" || args.at(1) == "--question"))
    return libraryFixture(args.at(1), args.at(2));
#endif
  GuiTest test;
  return QTest::qExec(&test, argc, argv);
}
#include "test_gui.moc"
