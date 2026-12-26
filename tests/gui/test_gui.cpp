#include "window.hpp"
#include <QAction>
#include <QApplication>
#include <QSplitter>
#include <QDir>
#include <QDockWidget>
#include <QPainter>
#include <QFileInfo>
#include <QFormLayout>
#include <QPlainTextEdit>
#include <QFontDatabase>
#include <QMenuBar>
#include <QProcess>
#include <QScrollArea>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QtTest>

#ifdef AM_GUI_CONTAINER
#include "catalog.hpp"
#include "connections.hpp"
#include "import_dialog.hpp"
#include <QTabWidget>
#include "help.hpp"
#include "translations.hpp"
#include <QResource>
#include "palette.hpp"
#include <QDesktopServices>
#include <QTextBrowser>
#include <QTextBlock>
#include <QListView>
#include "inspector.hpp"
#include "draft_queue.hpp"
#include "bulk_controller.hpp"
#include "job_updates.hpp"
#include "job_center.hpp"
#include "am/storage/db/sqlite.hpp"
#include "tag_manager.hpp"
#include <QCryptographicHash>
#include <QDirIterator>
#include <QTabBar>
#include "am/application/catalog_session.hpp"
bool supportTitle(const QString&, const QString&);
bool viewerFixture(const QString&, const QString&, bool interleave = false, bool proposals = false, bool large = false, bool editor = false, bool extended = false);
#include "search.hpp"
#include "am/services/catalog/indexer.hpp"
#include "am/services/catalog/query.hpp"
#include <QCompleter>
#include <QJsonArray>
#include <QCheckBox>
#include <QAccessible>
#include <QHelpEvent>
#include <QToolTip>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QHeaderView>
#include <QScrollBar>
#include <QTableView>
#include <QClipboard>
#include <QComboBox>
#include <QDateEdit>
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
#include <cmath>

bool setFixtureIndex(const QString&, const char*);
bool savedSearchFixture(const QString&);
bool outdateFormats(const QString&);
bool storageWritable(const QString&);
void captureQueuedImport(MainWindow&);
void exerciseImportArchives();
void exerciseImportRun();
void exerciseImportRematch();
void exerciseImportMatches();
void exerciseImportLimit();
void exerciseImportScale();
void exerciseNewLibrary();
void exerciseImportPlan();
void exerciseImportSources();
void exerciseRestore();
void exerciseBackupOutcomes();
void exerciseBackupPause();
void exerciseBackupFailures();
void exerciseRestoreSafety();
void exerciseRestoreLosses();
void exerciseRestoreEmpty();
void captureBackup(MainWindow&, QWidget&, const QString&);
bool rejectsWrongLibrary(const QString&);
QString makeCollection(const QString&, const QString&);
int libraryFixture(const QString&, const QString&, const QString& = {});
namespace {
const auto root = qEnvironmentVariable("AM_GUI_TEST_ROOT");
WindowOptions startup(const QString& dir) {
  return {dir, dir + "/config", false, {}, {}};
}
QAction* action(MainWindow& window, const char* id) {
  return window.findChild<QAction*>(QString::fromLatin1(id));
}
QString bulkShots() { return qEnvironmentVariable("AM_BULK_SHOTS"); }
void chooseRow(Catalog* c, int row, bool extend = false) {
  auto flags = (extend ? QItemSelectionModel::Select : QItemSelectionModel::ClearAndSelect) | QItemSelectionModel::Rows;
  c->selection->setCurrentIndex(c->model->index(row, 0), flags);
}
void manualMode(MainWindow& w) {
  QTimer::singleShot(0, &w, [] {
    auto* dialog = QApplication::activeModalWidget();
    dialog->findChild<QComboBox*>("writeTiming")->setCurrentIndex(1);
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
  });
  action(w, "file.settings")->trigger();
  QCOMPARE(w.settings().data.write_changes, "manual");
}
void editSelection(MainWindow& w, QString field, QString op, QString value, QString answer = {}, std::function<void(QWidget*)> inspectPlan = {}) {
  QVERIFY(action(w, "asset.bulk")->isEnabled());
  QTimer::singleShot(0, &w, [&, field, op, value, answer] {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QVERIFY(dialog);
    auto guard = qScopeGuard([dialog] { dialog->reject(); });
    QCOMPARE(dialog->objectName(), "bulkEdit");
    auto* pick = dialog->findChild<QComboBox*>("editField");
    pick->setCurrentIndex(pick->findData(field));
    auto* operation = dialog->findChild<QComboBox*>("editAction");
    operation->setCurrentIndex(operation->findData(op));
    QCOMPARE(operation->currentData().toString(), op);
    dialog->findChild<QLineEdit*>("editValue")->setText(value);
    if (op == "add" && value == "Workshop") QVERIFY(dialog->grab().save(bulkShots() + "/bulk.png"));
    if (op == "clear") QTimer::singleShot(0, &w, [] {
      auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      QVERIFY(box);
      QCOMPARE(box->defaultButton(), box->button(QMessageBox::Cancel));
      QVERIFY(box->text().contains("selected assets"));
      box->button(QMessageBox::Ok)->click();
    });
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    guard.dismiss();
    if (!answer.isEmpty()) QTimer::singleShot(0, &w, [answer] {
      auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      QVERIFY(box);
      for (auto* b : box->buttons())
        if (b->text().remove('&') == answer) { b->click(); return; }
      box->reject();
      QFAIL("Missing manual write choice");
    });
  });
  action(w, "asset.bulk")->trigger();
  if (answer == "Cancel") return;
  auto* start = [&] { return w.findChild<QPushButton*>("startBulk"); }();
  QTRY_VERIFY_WITH_TIMEOUT((start = w.findChild<QPushButton*>("startBulk")) && start->isEnabled(), 30000);
  auto* plan = w.findChild<QDialog*>("bulkPlan");
  QVERIFY(plan && plan->isVisible());
  QVERIFY(plan->findChild<QLabel*>("planTotals")->text().contains("will change"));
  if (inspectPlan) inspectPlan(start);
  start->click();
}

void draftShot(MainWindow& w, const QString& destination) {
  auto* dock = w.findChild<QDockWidget*>("details");
  w.resizeDocks({dock}, {360}, Qt::Horizontal);
  w.resizeDocks({w.findChild<QDockWidget*>("preview"), w.findChild<QDockWidget*>("files"), dock},
                {186, 140, 500}, Qt::Vertical);
  QApplication::processEvents();
  // An external commit can rebuild the pane between layout events.
  auto laidOut = [&] {
    const auto* label = dock->findChild<QLabel*>("draftSummary");
    return label && label->isVisible() && label->width() > 0 &&
           label->height() >= label->heightForWidth(label->width());
  };
  QTRY_VERIFY_WITH_TIMEOUT(laidOut(), 30000);
  QVERIFY(w.grab().save(destination));
}

void editTitle(MainWindow& w, QString text) {
  auto* target = w.findChild<QWidget*>("row-title");
  QVERIFY(target);
  QTest::keyClick(target, Qt::Key_F2);
  auto* edit = w.findChild<QLineEdit*>("inlineTitle");
  QVERIFY(edit);
  edit->setText(text);
  QTest::keyClick(edit, Qt::Key_Return);
}

void answerDraft(QWidget& window, QString answer, QString shotName = {}) {
  QTimer::singleShot(0, &window, [answer, shotName] {
    auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    QVERIFY(box);
    if (!shotName.isEmpty()) box->grab().save(qEnvironmentVariable("AM_EDIT_SHOTS") + "/" + shotName + ".png");
    for (auto* button : box->buttons())
      if (button->text().remove('&') == answer) { button->click(); return; }
    box->reject();
    QFAIL("Missing draft decision");
  });
}

void loadHanFont() {
#ifdef Q_OS_WIN
  if (QApplication::platformName() == "offscreen") {
    // The offscreen plugin does not enumerate Windows fallback fonts.
    const auto path = QStandardPaths::locate(QStandardPaths::FontsLocation, QStringLiteral("msyh.ttc"));
    if (!path.isEmpty()) {
      const auto id = QFontDatabase::addApplicationFont(path);
      for (const auto& family : QFontDatabase::applicationFontFamilies(id))
        QFontDatabase::addApplicationFallbackFontFamily(QChar::Script_Han, family);
    }
  }
#endif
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
void catalogShot(QWidget& widget, const QString& name) {
  QApplication::processEvents();
  QVERIFY(widget.grab().save(qEnvironmentVariable("AM_CATALOG_SHOTS") + "/" + name + ".png"));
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
    // Settings are read-only in safe mode, but the process log remains active.
    if (!library && (name == "logs" || name.startsWith("logs/"))) continue;
    if (library && name.contains(QRegularExpression("^(index|state|userdata)\\.sqlite-(wal|shm)$"))) continue;
    result[name] = item.isDir() ? QByteArray("dir") :
      QByteArray::number(item.lastModified().toMSecsSinceEpoch()) + ':' + QByteArray::number(item.size()) + ':' +
      QCryptographicHash::hash(read(item.filePath()), QCryptographicHash::Sha256);
  }
  return result;
}
}  // namespace
#endif

#ifdef AM_GUI_CONTAINER
class UrlReceiver final : public QObject {
  Q_OBJECT
public:
  QList<QUrl> opened;
public slots:
  void record(const QUrl& url) { opened.append(url); }
};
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
#ifdef AM_GUI_CONTAINER
    QCOMPARE(window.findChildren<QDockWidget*>().size(), 5);
#else
    QCOMPARE(window.findChildren<QDockWidget*>().size(), 3);
#endif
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
    QVERIFY(line.startsWith("selftest=ok panels=5 qm_loaded=1 menu=1 config=1 indicator=1 source=explicit path="));
    QVERIFY(line.contains(QDir(dir.path()).dirName().toUtf8()));
    QVERIFY(line.contains(" theme=dark safe=1 "));
#else
    QCOMPARE(child.readAllStandardOutput().trimmed(), QByteArray("selftest=ok panels=3 qm_loaded=1"));
#endif
  }

#ifdef AM_GUI_CONTAINER
  void translations() {
    QTemporaryDir dir(root + "/language-XXXXXX");
    QVERIFY(dir.isValid());
    auto options = startup(dir.path());
    const auto folder = options.configDir + "/translations";
    const auto ui = options.configDir + "/ui.toml";
    QVERIFY(QDir().mkpath(folder));
    // The test executable has no embedded resources. Register the actual English build.
    const auto bundle = dir.filePath("test.rcc");
    const auto qrc = dir.filePath("test.qrc");
    QVERIFY(write(qrc, "<RCC><qresource prefix=\"/i18n\"><file alias=\"am_gui_en.qm\">" +
                  qEnvironmentVariable("AM_EN_QM").toHtmlEscaped().toUtf8() + "</file></qresource></RCC>"));
    QCOMPARE(QProcess::execute(qEnvironmentVariable("AM_RCC"), {"-binary", qrc, "-o", bundle}), 0);
    QVERIFY(QResource::registerResource(bundle));
    const auto unregister = qScopeGuard([&] { QResource::unregisterResource(bundle); });
    const auto compile = [&](QString file, QByteArray xml) {
      const auto ts = dir.filePath("test.ts");
      return write(ts, "<TS version=\"2.1\" language=\"en\">" + xml + "</TS>") &&
             QProcess::execute(qEnvironmentVariable("AM_LRELEASE"), {ts, "-qm", file}) == 0;
    };
    const auto qm = folder + "/am_gui_xx.qm";
    QVERIFY(compile(qm, R"(<context><name>WindowCommands</name>
        <message><source>&amp;File</source><translation>&amp;Synthetic</translation></message></context>
        <context><name>Messages</name><message><source>The file operation could not be completed.</source>
        <comment>am.io_error</comment><translation>Test failure</translation></message>
        <message><source>Skipped {count} unavailable source(s): {reason}.</source>
        <comment>am.diag.skipped</comment><translation>{reason} / {count}</translation></message></context>)"));
    QVERIFY(compile(folder + "/qtbase_xx.qm", R"(<context><name>QPlatformTheme</name>
        <message><source>Cancel</source><translation>Test cancel</translation></message></context>)"));
    {
      GuiTranslations translations(options);
      QVERIFY(translations.loaded);
      MainWindow window(options);
      window.show();
      QTRY_VERIFY(window.ready());
      QCOMPARE(window.settings().data.language, "en");
      QCOMPARE(BulkController::tr("%n selected assets have unwritten changes.", nullptr, 1),
               "1 selected asset has unwritten changes.");
      QCOMPARE(BulkController::tr("%n assets have unwritten changes that will be discarded.", nullptr, 3),
               "3 assets have unwritten changes that will be discarded.");
      QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        auto close = qScopeGuard([dialog] { dialog->reject(); });
        auto* box = dialog->findChild<QComboBox*>("language");
        QVERIFY(box && box->currentText().contains("built-in"));
        box->setCurrentIndex(box->findData("xx"));
        QVERIFY(box->currentText().contains("external"));
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QVERIFY(buttons->button(QDialogButtonBox::Apply)->isEnabled());
        buttons->button(QDialogButtonBox::Ok)->click();
        close.dismiss();
      });
      action(window, "file.settings")->trigger();
      QTRY_VERIFY(window.ready());
      QCOMPARE(window.statusBar()->currentMessage(), "Restart am-gui to apply");
      QCOMPARE(window.menuBar()->actions().first()->text(), "&File");
      QCOMPARE(readSettings(dir.path(), options.configDir).data.language, "xx");
    }
    {
      GuiTranslations translations(options);
      MainWindow window(options);
      QTRY_VERIFY(window.ready());
      QCOMPARE(options.language, "xx");
      QCOMPARE(window.menuBar()->actions().first()->text(), "&Synthetic");
      QCOMPARE(action(window, "file.exit")->text(), "E&xit");
      QCOMPARE(guiMessage(am::Error::make(am::Errc::io_error, "detail").id("am.io_error")), "Test failure");
      QCOMPARE(guiMessage("am.diag.skipped", {{"reason", "{count}"}, {"count", "2"}}), "{count} / 2");
      QCOMPARE(guiMessage("unknown.id"), "unknown.id");
      QCOMPARE(QCoreApplication::translate("QPlatformTheme", "Cancel"), "Test cancel");
      QVERIFY(window.findChild<QLabel*>("warning")->text().isEmpty());
    }
    const auto select = [&](QByteArray tag) {
      return write(ui, "version=1\ntheme='light'\nworkspace='Default'\nlibrary_id=''\nlanguage='" + tag + "'\n");
    };
    QVERIFY(QFile::copy(qm, folder + "/am_gui_en.qm"));
    QVERIFY(select("en"));
    {
      GuiTranslations translations(options);
      QCOMPARE(guiMessage("am.io_error"), "Test failure");
    }
    QVERIFY(select("xx"));
    options.safe = true;
    {
      GuiTranslations translations(options);
      MainWindow window(options);
      QTRY_VERIFY(window.ready());
      QCOMPARE(options.language, "en");
      QCOMPARE(window.settings().data.language, "en");
      QCOMPARE(window.menuBar()->actions().first()->text(), "&File");
      QCOMPARE(guiMessage("am.io_error"), "The file operation could not be completed.");
      QVERIFY(options.languageWarning.isEmpty());
      QCOMPARE(languages(window.settings().location, true).size(), 1);
    }
    options.safe = false;
    const auto failed = [&] {
      GuiTranslations translations(options);
      MainWindow window(options);
      QTRY_VERIFY(window.ready());
      QCOMPARE(options.language, "en");
      QCOMPARE(window.menuBar()->actions().first()->text(), "&File");
      QCOMPARE(window.findChild<QLabel*>("warning")->text(), guiMessage("am.gui.translation_failed"));
      QCOMPARE(QCoreApplication::translate("QPlatformTheme", "Cancel"), "Cancel");
    };
    QVERIFY(write(folder + "/qtbase_xx.qm", "bad"));
    failed();
    QVERIFY(QFile::remove(folder + "/qtbase_xx.qm"));
    QVERIFY(write(qm, "corrupt"));
    failed();
    QVERIFY(write(qm, {}));
    failed();
    QVERIFY(select("missing"));
    failed();
    const QDir logs(options.configDir + "/logs");
    const auto files = logs.entryList({"*.jsonl"}, QDir::Files);
    QVERIFY(!files.isEmpty());
    QFile log(logs.filePath(files.last()));
    QVERIFY(log.open(QIODevice::ReadOnly));
    QVERIFY(log.readAll().contains("am.gui.translation_failed"));
#ifdef Q_OS_WIN
    // Directory junctions work without the symbolic-link creation privilege.
    QVERIFY(QDir().rename(folder, options.configDir + "/original"));
    QCOMPARE(QProcess::execute("cmd.exe", {"/d", "/c", "mklink", "/J", QDir::toNativeSeparators(folder),
                              QDir::toNativeSeparators(options.configDir + "/original")}), 0);
    QVERIFY(select("en"));
    {
      GuiTranslations translations(options);
      QCOMPARE(guiMessage("am.io_error"), "The file operation could not be completed.");
    }
    QVERIFY(QDir().rmdir(folder));
#else
    QVERIFY(QFile::link(folder + "/am_gui_en.qm", folder + "/am_gui_missing.qm"));
    failed();
#endif
  }

  void localizedHelp() {
    QTemporaryDir dir(root + "/localized-XXXXXX");
    QVERIFY(dir.isValid());
    for (const auto& sub : {"gui", "xx/gui", "yy/gui"}) QVERIFY(QDir().mkpath(dir.filePath(sub)));
    QVERIFY(write(dir.filePath("gui/index.md"), "# English\n\n[Next](next.md#next)"));
    QVERIFY(write(dir.filePath("gui/next.md"), "# Next\n\nEnglish fallback"));
    QVERIFY(write(dir.filePath("xx/gui/index.md"), "# Synthetic\n\n[Next](next.md#next)"));
    QVERIFY(write(dir.filePath("yy/gui/next.md"), "# Wrong language"));
    qputenv("AM_GUI_HELP_TEST_ROOT", dir.path().toUtf8());
    HelpWindow help(nullptr, "xx");
    qunsetenv("AM_GUI_HELP_TEST_ROOT");
    auto* browser = help.findChild<QTextBrowser*>();
    help.visit("gui/index.md");
    QTRY_VERIFY(browser->toPlainText().contains("Synthetic"));
    browser->anchorClicked(QUrl("next.md#next"));
    QCOMPARE(help.location(), "gui/next.md#next");
    QVERIFY(browser->toPlainText().contains("English fallback"));
    help.findChild<QLineEdit*>()->setText("Wrong language");
    QCOMPARE(help.findChild<QListWidget*>()->item(0)->text(), "No matching pages");
  }

  void helpViewer() {
    QTemporaryDir dir(root + "/help-XXXXXX");
    const auto options = startup(dir.path());
    const auto base = QCoreApplication::applicationDirPath() + "/help/";
    QVERIFY(QFile::exists(base + "gui/index.md"));
    QVERIFY(!QFile::exists(base + "build-gui.md"));
    const auto shots = qEnvironmentVariable("AM_HELP_SHOTS");
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY(window.ready());
      auto* menu = submenu(window.menuBar(), "Help");
      QVERIFY(menu);
      QCOMPARE(entries(menu), QStringList({"User Guide", "Keyboard Shortcuts…", "What's New", "Message History…", "Export Diagnostics…", "About…"}));
      action(window, "theme.light")->trigger();
      action(window, "help.guide")->trigger();
      auto* help = window.findChild<HelpWindow*>();
      QVERIFY(help && help->isVisible() && !help->isModal());
      auto* browser = help->findChild<QTextBrowser*>();
      auto* list = help->findChild<QListWidget*>();
      auto* input = help->findChild<QLineEdit*>();
      QTRY_COMPARE(help->location(), "gui/index.md");
      QCOMPARE(list->item(1)->text(), "Quick start");
      QVERIFY(browser->toPlainText().contains("User Guide"));
      const auto capture = [&](QString name) {
        QApplication::processEvents();
        QVERIFY(help->grab().save(shots + "/" + name + ".png"));
      };
      const auto contrast = [&] {
        const auto palette = browser->palette();
        QVERIFY(contrastRatio(palette.base().color(), palette.link().color()) >= 4.5);
        QVERIFY(contrastRatio(palette.base().color(), palette.text().color()) >= 4.5);
      };
      contrast();
      capture("light");
      const auto click = [&](const QString& text) {
        auto cursor = browser->document()->find(text);
        QVERIFY(!cursor.isNull());
        cursor.setPosition(cursor.selectionStart() + 1);
        const auto point = browser->cursorRect(cursor).center();
        QVERIFY(!browser->anchorAt(point).isEmpty());
        QTest::mouseClick(browser->viewport(), Qt::LeftButton, {}, point);
      };
      click("Quick start");
      QCOMPARE(help->location(), "gui/quick-start.md");
      click("Saved Search");
      QCOMPARE(help->location(), "gui/quick-start.md#save-the-search");
      QTRY_VERIFY(browser->verticalScrollBar()->maximum() > 0);
      QTRY_VERIFY(browser->verticalScrollBar()->value() > 0);
      const auto buttons = help->findChildren<QPushButton*>();
      QCOMPARE(buttons.size(), 2);
      buttons[0]->click();
      QCOMPARE(help->location(), "gui/quick-start.md");
      buttons[0]->click();
      QCOMPARE(help->location(), "gui/index.md");
      buttons[1]->click();
      QCOMPARE(help->location(), "gui/quick-start.md");
      action(window, "help.guide")->trigger();
      QCOMPARE(help->location(), "gui/index.md");
      QVERIFY(!buttons[1]->isEnabled());
      QCOMPARE(window.findChildren<HelpWindow*>(), QList<HelpWindow*>{help});
      input->setText("Checkerboard");
      QVERIFY(list->count() >= 2);
      QVERIFY(list->item(0)->text().contains("Preview"));
      QVERIFY(list->item(0)->text().contains("Checkerboard"));
      capture("search");
      QTest::keyClick(input, Qt::Key_Return);
      QCOMPARE(help->location(), "gui/preview.md");
      QVERIFY(browser->textCursor().hasSelection());
      input->setText("expected-manifest-sha256");
      QCOMPARE(list->item(0)->data(Qt::UserRole).toString(), "cli.md");
      input->setText("not-in-the-guide-xyz");
      QVERIFY(!list->item(0)->flags().testFlag(Qt::ItemIsEnabled));
      input->clear();
      action(window, "help.changelog")->trigger();
      QCOMPARE(help->location(), "gui/changelog.md");
      action(window, "theme.dark")->trigger();
      QTRY_VERIFY(browser->palette().base().color().lightness() < browser->palette().text().color().lightness());
      action(window, "help.guide")->trigger();
      QCOMPARE(browser->document()->find("Quick start").charFormat().foreground(), browser->palette().link());
      contrast();
      capture("dark");
      help->visit("gui/catalog.md");
      QVERIFY(browser->document()->resource(QTextDocument::ImageResource, QUrl("images/catalog.png"))
                  .value<QImage>().width() > 1);
      capture("image");
      help->resize(650, 420);
      help->close();
      QTRY_VERIFY(window.ready());
      QVERIFY(!readSettings(dir.path(), options.configDir).data.help_geometry.empty());
    }
    const auto saved = read(options.configDir + "/ui.toml");
    QVERIFY(saved.contains("help_geometry"));
    auto safe = options;
    safe.safe = true;
    {
      MainWindow window(safe);
      window.show();
      QTRY_VERIFY(window.ready());
      QTest::keyClick(&window, Qt::Key_F1);
      auto* help = window.findChild<HelpWindow*>();
      QVERIFY(help);
      QTRY_COMPARE(help->location(), "gui/index.md");
      QVERIFY(help->size() != QSize(650, 420));
      help->resize(580, 350);
      help->close();
      window.close();
    }
    QCOMPARE(read(options.configDir + "/ui.toml"), saved);
    MainWindow restored(options);
    restored.show();
    QTRY_VERIFY(restored.ready());
    action(restored, "help.guide")->trigger();
    QCOMPARE(restored.findChild<HelpWindow*>()->size(), QSize(650, 420));
  }

  void helpLinks() {
    QTemporaryDir dir(root + "/links-XXXXXX");
    QVERIFY(dir.isValid());
    QVERIFY(QDir().mkpath(dir.filePath("gui")));
    QVERIFY(write(dir.filePath("gui/index.md"),
                  "# Test\n\n![Missing](missing.png)\n\n[Visit](https://example.org/guide)\n\n"
                  "[Local](file:///outside.md)\n\n[Mail](mailto:test@example.org)\n\nEnd of page\n"));
    UrlReceiver receiver;
    for (const auto& scheme : {"https", "file", "mailto"}) QDesktopServices::setUrlHandler(scheme, &receiver, "record");
    auto cleanup = qScopeGuard([] {
      for (const auto& scheme : {"https", "file", "mailto"}) QDesktopServices::unsetUrlHandler(scheme);
    });
    qputenv("AM_GUI_HELP_TEST_ROOT", dir.path().toUtf8());
    HelpWindow help(nullptr);
    qunsetenv("AM_GUI_HELP_TEST_ROOT");
    help.visit("gui/index.md");
    help.show();
    auto* browser = help.findChild<QTextBrowser*>();
    QTRY_VERIFY(browser->toPlainText().contains("End of page"));
    auto link = browser->document()->find("Visit");
    QCOMPARE(link.charFormat().toolTip(), "https://example.org/guide");
    link.setPosition(link.selectionStart() + 1);
    const auto point = browser->cursorRect(link).center();
    QTest::mouseMove(browser->viewport(), point);
    browser->anchorClicked(QUrl("file:///outside.md"));
    browser->anchorClicked(QUrl("mailto:test@example.org"));
    browser->anchorClicked(QUrl("../../outside.md"));
    QCOMPARE(help.location(), "gui/index.md");
    QVERIFY(receiver.opened.empty());
    QTest::mouseClick(browser->viewport(), Qt::LeftButton, {}, point);
    QCOMPARE(receiver.opened, QList<QUrl>{QUrl("https://example.org/guide")});
  }

  void helpPlaces() {
    loadHanFont();
    const auto shots = qEnvironmentVariable("AM_HELP_SHOTS");
    QTemporaryDir dir(shots + "/places-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QProcess gen;
    gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out", lib, "--profile", "query-v1", "--count", "36",
                                                   "--images", "0.5", "--assume-capabilities", "--json"});
    QVERIFY(gen.waitForFinished(300000));
    QCOMPARE(gen.exitCode(), 0);
    MainWindow window(startup(dir.path()));
    window.resize(1180, 760);
    window.show();
    QTRY_VERIFY(window.ready());
    action(window, "theme.light")->trigger();
    QSet<QString> visited;
    const auto check = [&](const QString& place, QWidget* target) {
      QVERIFY(target);
      auto entry = std::ranges::find_if(helpTopics, [&](const auto& item) { return place == item.place; });
      QVERIFY(entry != std::end(helpTopics));
      target->window()->activateWindow();
      target->setFocus();
      QTest::keyClick(target, Qt::Key_F1);
      auto* help = window.findChild<HelpWindow*>();
      QVERIFY(help && help->isVisible());
      QTRY_COMPARE(help->location(), QString::fromLatin1(entry->target));
      auto* doc = help->findChild<QTextBrowser*>()->document();
      const auto anchor = help->location().section('#', 1);
      bool found = false;
      for (auto block = doc->begin(); block.isValid(); block = block.next())
        for (auto it = block.begin(); !it.atEnd(); ++it)
          found |= it.fragment().charFormat().anchorNames().contains(anchor);
      QVERIFY2(found, entry->target);
      visited.insert(place);
      help->close();
    };
    check("newLibrary", window.findChild<QToolButton*>("newLibrary"));
    action(window, "library.new")->trigger();
    auto* create = window.findChild<QDialog*>("newLibraryDialog");
    QVERIFY(create);
    check("newLibraryDialog", create->findChild<QLineEdit*>("newLibraryName"));
    create->reject();
    check("openLibrary", window.findChild<QToolButton*>("openLibrary"));
    check("restoreLibrary", window.findChild<QToolButton*>("restoreLibrary"));
    action(window, "library.restore")->trigger();
    auto* restore = window.findChild<QDialog*>("restoreDialog");
    QVERIFY(restore);
    check("restoreDialog", restore->findChild<QLineEdit*>("restoreSource"));
    restore->findChild<QStackedWidget*>("restoreSteps")->setCurrentIndex(1);
    check("restoreIssues", restore->findChild<QTreeWidget*>("restoreIssues"));
    restore->close();
    QVERIFY(setFixtureIndex(lib, "PRAGMA user_version=6"));
    window.openLibrary(lib);
    auto* update = window.findChild<QWidget*>("indexUpdate");
    QTRY_VERIFY_WITH_TIMEOUT(update && update->isVisible(), 30000);
    QVERIFY(window.findChild<QLabel*>("indexHint")->text().contains("newer"));
    check("indexUpdate", update);
    QVERIFY(setFixtureIndex(lib, "PRAGMA user_version=5"));
    action(window, "help.history")->trigger();
    auto* history = window.findChild<QDialog*>("messageHistory");
    QVERIFY(history);
    check("messageHistory", history->findChild<QListWidget*>());
    history->close();
    action(window, "help.diagnostics")->trigger();
    auto* exportDialog = window.findChild<QDialog*>("exportDiagnostics");
    QVERIFY(exportDialog);
    check("exportDiagnostics", exportDialog->findChild<QLineEdit*>());
    exportDialog->close();
    for (const auto* name : {"preview", "files", "details"}) {
      auto* host = window.findChild<QDockWidget*>(name);
      check(name, host->findChild<QPushButton*>("panelHelp"));
    }
    window.openLibrary(lib);
    auto* catalog = window.findChild<Catalog*>();
    QTRY_VERIFY_WITH_TIMEOUT(catalog->model->rowCount(), 30000);
    QTRY_VERIFY_WITH_TIMEOUT(catalog->searchBar->navigationReady, 30000);
    auto* search = catalog->searchBar->edit;
    search->setText("missing_asset_help_test");
    QTest::keyClick(search, Qt::Key_Return);
    auto* clear = window.findChild<QPushButton*>("clearFilters");
    QTRY_VERIFY_WITH_TIMEOUT(clear->isVisible(), 30000);
    check("clearFilters", clear);
    clear->click();
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 36, 30000);
    const auto last = catalog->visibleRange().second;
    int selected = -1;
    for (int i = 0; i <= last; ++i) {
      QTRY_VERIFY_WITH_TIMEOUT(catalog->model->cover(i), 30000);
      if (selected < 0 && !catalog->model->cover(i)->image.isNull()) selected = i;
    }
    const bool hasImage = selected >= 0;
    if (!hasImage) selected = 0;
    // Widen Details before an asset fills it: the content must follow the dock,
    // not keep the width it had while empty.
    window.resize(1800, 1000);
    for (QWidget* d = window.findChild<QLabel*>("assetDetails"); d; d = d->parentWidget())
      if (auto* dock = qobject_cast<QDockWidget*>(d)) { window.resizeDocks({dock}, {900}, Qt::Horizontal); break; }
    QApplication::processEvents();
    QSignalSpy preview(catalog->inspector, &Inspector::imageReady);
    catalog->selection->setCurrentIndex(catalog->model->index(selected, 0), QItemSelectionModel::ClearAndSelect);
    QTRY_VERIFY_WITH_TIMEOUT(catalog->inspector->files->topLevelItemCount() > 0, 30000);
    if (hasImage) QTRY_VERIFY_WITH_TIMEOUT(!preview.isEmpty(), 30000);
    auto* navigation = catalog->searchBar->tree;
    const auto formats = navigation->findItems("Formats", Qt::MatchRecursive | Qt::MatchExactly);
    QVERIFY(!formats.isEmpty());
    formats.first()->setExpanded(true);
    QTRY_VERIFY_WITH_TIMEOUT(!catalog->searchBar->counting, 30000);
    QTRY_VERIFY(!window.findChild<QLabel*>("assetDetails")->text().isEmpty());
    // T-093 regression: Details content must fill the dock width (a pinned
    // hint left it narrow), yet keep its minimum height so a long draft scrolls.
    const auto detailsFill = [&](const char* state) {
      QWidget* area = window.findChild<QLabel*>("assetDetails")->parentWidget();
      while (area && !qobject_cast<QScrollArea*>(area)) area = area->parentWidget();
      auto* details = qobject_cast<QScrollArea*>(area);
      QVERIFY(details && details->widget());
      QApplication::processEvents();
      const auto widths = QString("%1: viewport=%2 content=%3 hint=%4 max=%5").arg(state).arg(details->viewport()->width())
          .arg(details->widget()->width()).arg(details->widget()->sizeHint().width()).arg(details->widget()->maximumWidth());
      QVERIFY2(details->widget()->width() == details->viewport()->width(), qPrintable(widths));
      QVERIFY(details->widget()->height() >= details->widget()->minimumSizeHint().height());
    };
    detailsFill("selected");
    const auto capture = [&](QString name) {
      QApplication::processEvents();
      auto shot = window.grab();
      if (shot.width() > 1200) shot = shot.scaledToWidth(1200, Qt::SmoothTransformation);
      QVERIFY(shot.save(shots + "/" + name + ".png"));
    };
    capture("quick-start");
    check("catalogView", catalog->cards);
    check("libraryScope", catalog->searchBar->scope);
    navigation->customContextMenuRequested(navigation->visualItemRect(navigation->topLevelItem(0)).center());
    check("libraryNodeMenu", qobject_cast<QMenu*>(QApplication::activePopupWidget()));
    action(window, "library.properties")->trigger();
    auto* properties = window.findChild<QMessageBox*>("libraryProperties");
    QVERIFY(properties);
    check("libraryProperties", properties);
    properties->close();
    for (const auto* name : {"Asset", "Library"}) {
      auto* menu = submenu(window.menuBar(), name);
      QVERIFY(menu);
      menu->popup(window.mapToGlobal(QPoint(80, 20)));
      QVERIFY(menu->grab().save(bulkShots() + "/" + menu->objectName() + ".png"));
      check(menu->objectName(), menu);
      QVERIFY(!menu->isVisible());
    }
    catalog->setTable(true);
    QTRY_VERIFY_WITH_TIMEOUT(catalog->model->details(0), 30000);
    capture("catalog");
    check("catalogView", catalog->table);
    check("navigation", catalog->searchBar->tree);
    check("searchBar", catalog->searchBar->edit);
    check("facets", window.findChild<QToolButton*>("facet_format"));
    check("facet_tag", window.findChild<QToolButton*>("facet_tag"));
    auto* state = window.findChild<QToolButton*>("facet_state");
    QTRY_VERIFY_WITH_TIMEOUT(state && state->isEnabled(), 30000);
    check("facet_state", state);
    state->menu()->popup(state->mapToGlobal(QPoint(0, state->height())));
    check("facet_state", state->menu());
    catalog->searchBar->setMaximumWidth(240);
    auto* more = window.findChild<QToolButton*>("facetMore");
    QTRY_VERIFY(more && more->isVisible());
    check("facetMore", more);
    catalog->searchBar->setMaximumWidth(QWIDGETSIZE_MAX);
    QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QWidget*>("row-title"), 30000);
    check("details", window.findChild<QPushButton*>("editDetails"));
    check("row-title", window.findChild<QWidget*>("row-title"));
    check("classificationEditor", window.findChild<QWidget*>("row-tags"));
    check("section-missing", window.findChild<QToolButton*>("section-missing"));
    action(window, "library.manage")->trigger();
    auto* manager = window.findChild<TagManager*>();
    QVERIFY(manager);
    check("tagManager", manager->findChild<QLineEdit*>("managerSearch"));
    manager->close();
    QTRY_VERIFY(!window.findChild<TagManager*>());
    QTRY_VERIFY(window.findChild<QPushButton*>("editDetails") && window.findChild<QPushButton*>("editDetails")->isEnabled());
    QVERIFY(action(window, "asset.edit_details")->isEnabled());
    action(window, "asset.edit_details")->trigger();
    auto* detailWindow = window.findChild<QWidget*>("detailsWindow");
    QVERIFY(detailWindow);
    check("detailsWindow", detailWindow->findChild<QPushButton*>("editorClose"));
    check("editorSection-authors", detailWindow->findChild<QWidget*>("editorSection-authors"));
    check("editorSection-fields", detailWindow->findChild<QWidget*>("editorSection-fields"));
    check("classificationEditor", detailWindow->findChild<QLineEdit*>("tagInput"));
    QVERIFY(detailWindow->close());
    editTitle(window, "Help test");
    auto* drafts = window.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->saving(), 30000);
    QVERIFY(drafts->hasChanges());
    detailsFill("draft");
    QTimer::singleShot(0, &window, [&] {
      auto* decision = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      QVERIFY(decision);
      check("draftDecision", decision->button(QMessageBox::Cancel));
      decision->reject();
    });
    QVERIFY(!window.close());
    action(window, "edit.discard")->trigger();
    check("preview", window.findChild<QToolButton*>("previewOptions"));
    check("previewImages", catalog->inspector->preview->findChild<QComboBox*>("pictures"));
    check("files", window.findChild<QComboBox*>("fileFilter"));
    check("fileList", window.findChild<QTreeWidget*>("fileList"));
    check("jobs", window.findChild<QDockWidget*>("jobs")->widget());
    action(window, "library.backup")->trigger();
    auto* backup = window.findChild<QDialog*>("backupDialog");
    QVERIFY(backup);
    check("backupDialog", backup->findChild<QLineEdit*>("backupFolder"));
    backup->close();
    action(window, "library.jobs")->trigger();
    auto* jobs = window.findChild<JobCenter*>();
    QVERIFY(jobs && jobs->isVisible());
    check("jobCenter", jobs->findChild<QTreeWidget*>("jobTable"));
    jobs->close();
    {
      JobWaitDialog waiting(&window);
      waiting.setActivity("Verify library");
      waiting.show();
      check("waitJobs", waiting.findChild<QPushButton*>("pauseAndClose"));
      waiting.accept();
    }
    for (auto id : {"asset.open", "asset.new_window"}) {
      action(window, id)->trigger();
      const auto name = QString::fromLatin1(id) == "asset.open" ? "viewer" : "separateViewer";
      auto* viewer = window.findChild<QWidget*>(name);
      QVERIFY(viewer);
      check(name, viewer);
      check("viewerImages", viewer->findChild<QComboBox*>("pictures"));
      viewer->close();
    }
    for (auto id : {"search.build", "tools.palette", "file.settings"}) {
      QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        auto close = qScopeGuard([dialog] { dialog->reject(); });
        if (dialog->objectName() == "settingsDialog") {
          auto* pages = dialog->findChild<QListWidget*>();
          auto* stack = dialog->findChild<QStackedWidget*>();
          for (int i = 0; i < pages->count(); ++i) {
            pages->setCurrentRow(i);
            check(stack->currentWidget()->objectName(), pages);
            if (auto* language = stack->currentWidget()->findChild<QComboBox*>("language"))
              check("language", language);
            if (auto* timing = stack->currentWidget()->findChild<QComboBox*>("writeTiming"))
              check("writeTiming", timing);
            if (auto* layout = stack->currentWidget()->findChild<QWidget*>("dockLayout"))
              check("dockLayout", layout->findChild<QCheckBox*>());
            if (auto* rows = stack->currentWidget()->findChild<QWidget*>("rowHeights"))
              check("rowHeights", rows->findChild<QSpinBox*>());
          }
        } else {
          check(dialog->objectName(), dialog->findChild<QLineEdit*>());
        }
      });
      action(window, id)->trigger();
    }
    auto sample = dir.filePath("sample");
    QVERIFY(viewerFixture(sample, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    window.openLibrary(sample);
    QTRY_VERIFY_WITH_TIMEOUT(catalog->model->rowCount() == 4 && drafts->editable(), 30000);
    int suggested = 0;
    while (suggested < 4 && !catalog->model->row(suggested).suggestions) ++suggested;
    QVERIFY(suggested < 4);
    chooseRow(catalog, suggested);
    QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QPushButton*>("confirmAll"), 30000);
    check("suggestions", window.findChild<QPushButton*>("confirmAll"));
    auto* files = catalog->inspector->files;
    auto* picture = files->findItems("side.png", Qt::MatchExactly).value(0);
    QVERIFY(picture);
    files->setCurrentItem(picture);
    auto* cover = catalog->inspector->preview->findChild<QPushButton*>("setCover");
    QTRY_VERIFY(cover && cover->isEnabled());
    check("setCover", cover);
    files->scrollToItem(picture);
    emit files->customContextMenuRequested(files->visualItemRect(picture).center());
    check("fileMenu", qobject_cast<QMenu*>(QApplication::activePopupWidget()));
    chooseRow(catalog, (suggested + 1) % 4, true);
    QTimer::singleShot(0, &window, [&] {
      auto* editor = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(editor);
      check("bulkEdit", editor->findChild<QComboBox*>("editField"));
      editor->reject();
    });
    action(window, "asset.bulk")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QWidget*>("mixedEditor"), 30000);
    check("mixedEditor", window.findChild<QLineEdit*>("tagInput"));
    editSelection(window, "tags", "add", "sample", {}, [&](QWidget* start) {
      check("bulkPlan", start);
      QVERIFY(start->window()->grab().save(bulkShots() + "/review.png"));
    });
    auto* bulk = window.findChild<BulkController*>();
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), 120000);
    check("bulkProgress", window.findChild<QPushButton*>("bulkCancel"));
    window.findChild<QDialog*>("bulkProgress")->close();
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 4, 30000);
    auto asset = catalog->model->row(0).id;
    QCOMPARE(libraryFixture("--trash-fixture", sample, asset), 0);
    QTRY_VERIFY_WITH_TIMEOUT(catalog->searchBar->navigationReady, 30000);
    auto items = navigation->findItems("Trash", Qt::MatchRecursive | Qt::MatchExactly);
    QVERIFY(!items.isEmpty());
    QVERIFY(action(window, "library.show_trash")->isEnabled());
    QVERIFY(!action(window, "library.empty_trash")->isEnabled());
    action(window, "library.show_trash")->trigger();
    QCOMPARE(navigation->currentItem(), items.first());
    QCOMPARE(catalog->searchBar->edit->text(), "in:trash");
    QTRY_VERIFY_WITH_TIMEOUT(catalog->model->rowCount() == 1 && action(window, "library.empty_trash")->isEnabled(), 30000);
    action(window, "library.empty_trash")->trigger();
    QTimer poll;
    bool checked = false;
    connect(&poll, &QTimer::timeout, &window, [&] {
      auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      if (!box || box->objectName() != "trashConfirm") return;
      poll.stop();
      check("trashConfirm", box->button(QMessageBox::Cancel));
      box->reject();
      checked = true;
    });
    poll.start(10);
    QTRY_VERIFY_WITH_TIMEOUT(checked, 30000);
    const auto emptyLib = dir.filePath("empty");
    initLibrary(emptyLib);
    window.openLibrary(emptyLib);
    auto* emptyImport = window.findChild<QPushButton*>("emptyImport");
    QTRY_VERIFY_WITH_TIMEOUT(emptyImport && emptyImport->isVisible(), 30000);
    check("emptyImport", emptyImport);
    emptyImport->click();
    auto* importing = window.findChild<ImportDialog*>();
    QVERIFY(importing);
    check("importDialog", importing->findChild<QListWidget*>("importSources"));
    QFile source(dir.filePath("gear.obj"));
    QVERIFY(source.open(QIODevice::WriteOnly));
    source.write("v 1 2 3");
    source.close();
    importing->addSources({source.fileName()});
    importing->findChild<QPushButton*>("importScan")->click();
    auto* sources = importing->findChild<QTreeWidget*>("sourceTree");
    QTRY_VERIFY_WITH_TIMEOUT(sources->isVisible(), 30000);
    check("importReview", sources);
    importing->findChild<QTabWidget*>("importTabs")->setCurrentIndex(4);
    check("importIssues", importing->findChild<QPlainTextEdit*>("importIssues"));
    QTimer::singleShot(0, &window, [&] {
      auto* question = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      QVERIFY(question);
      check("discardImport", question->defaultButton());
      question->reject();
    });
    importing->findChild<QPushButton*>("newScan")->click();
    importing->hide();
    QCOMPARE(visited.size(), std::size(helpTopics));
    QCOMPARE(window.findChildren<HelpWindow*>().size(), 1);
  }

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
      add("test.copy", "Test/Copy", "Copy ID", Context::asset);
      add("test.other", "Test/Copy", "Other", Context::file);
      add("test.global", "Asset/Copy", "Global", Context::global);
      add("test.hidden", "Hidden", "Hidden", Context::asset);
    };
    MainWindow window(options);
    window.show();
    QTRY_VERIFY(window.ready());
    const MenuPlace item{Context::asset, {"test.open", "Missing", "&Test/Copy", "Asset/Remove"}};
    auto* target = window.centralWidget();
    window.bindContextMenu(target, item);
    const QPoint point(20, 40);
    QContextMenuEvent event(QContextMenuEvent::Mouse, point, target->mapToGlobal(point));
    QApplication::sendEvent(target, &event);
    auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(menu);
    QCOMPARE(entries(menu), QStringList({"Open", "Copy", "Remove"}));
    QVERIFY(submenu(menu, "Copy") && submenu(menu, "Remove"));
    QCOMPARE(entries(submenu(menu, "Copy")), QStringList({"Copy ID"}));
    QCOMPARE(entries(submenu(menu, "Remove")), QStringList({"Move to Trash"}));
    shellShot(*menu, "asset");
    submenu(menu, "Copy")->actions().first()->trigger();
    menu->close();
    QCOMPARE(invoked, std::string("test.copy"));
    std::unique_ptr<QMenu> other(window.contextMenu(&window, {Context::file, item.groups}));
    QVERIFY(other);
    QVERIFY(submenu(other.get(), "Copy"));
    QCOMPARE(entries(submenu(other.get(), "Copy")), QStringList({"Other"}));
    QVERIFY(!window.contextMenu(&window, {Context::asset, {}}));
    QVERIFY(!window.contextMenu(&window, {Context::global | Context::library,
      {"File", "View/Panels", "View/Toolbars", "View/Theme", "Workspace", "Help", "File/Settings", "Asset/Copy"}}));
  }

  void viewMenu() {
    QTemporaryDir dir(root + "/view-XXXXXX");
    for (bool extend : {false, true}) {
      auto options = startup(dir.path());
      if (extend) options.addCommands = [](auto& registry) {
        am::contracts::Command extra;
        extra.id = "test.panel";
        extra.title = "Extra";
        extra.group = "View/Panels";
        extra.run = [](const auto&) -> am::Result<std::string> { return std::string("{}"); };
        QVERIFY(registry.add(std::move(extra)));
      };
      MainWindow window(options);
      window.show();
      QTRY_VERIFY(window.ready());
      QCOMPARE(entries(window.menuBar()),
               QStringList({"File", "Edit", "View", "Library", "Asset", "Workspace", "Search", "Help"}));
      auto* edit = submenu(window.menuBar(), "Edit");
      auto* library = submenu(window.menuBar(), "Library");
      auto* asset = submenu(window.menuBar(), "Asset");
      QVERIFY(edit && library && asset);
      QCOMPARE(entries(edit), QStringList({"Write Changes", "Discard Changes"}));
      QCOMPARE(entries(library), QStringList({"New Library…", "Connect Library…", "Rename…", "Properties", "Job Center…", "Verify", "Back Up Library…", "Restore…",
                                              "Manage Tags  Categories…", "---", "Show Trash", "Empty Trash…"}));
      QCOMPARE(entries(asset), QStringList({"Open", "Open in New Window", "Edit Details…", "Make Library Current and Edit", "Edit Selected Assets…",
                                            "Copy ID", "Export Selected Assets…", "---", "Move to Trash", "Restore",
                                            "Delete Permanently…"}));
      QVERIFY(window.QWidget::actions().contains(action(window, "asset.set_cover")));
      for (auto* menu : {edit, library, asset})
        for (auto* item : menu->actions())
          if (!item->isSeparator()) {
            QCOMPARE(item->isVisible(), item != action(window, "asset.switch_edit"));
            QCOMPARE(item->isEnabled(), item == action(window, "library.new") || item == action(window, "library.connect") || item == action(window, "library.restore"));
          }
      auto* file = submenu(window.menuBar(), "File");
      QVERIFY(file && file->actions().contains(action(window, "file.settings")));
      QVERIFY(file->actions().contains(action(window, "file.import")));
      QVERIFY(!action(window, "file.import")->isEnabled());
      auto* view = submenu(window.menuBar(), "View");
      QVERIFY(view);
      QCOMPARE(entries(view), QStringList({"Panels", "Toolbars", "---", "Cards", "Table", "Show tags on cards",
                                           "Card Fields", "Thumbnail Size", "Sort By", "Command Palette…",
                                           "Show Pending Decisions", "---", "Theme"}));
      auto* panels = submenu(view, "Panels");
      auto* toolbars = submenu(view, "Toolbars");
      auto* theme = submenu(view, "Theme");
      QVERIFY(panels && toolbars && theme);
      QStringList expected{"Navigation", "Preview", "Files", "Details", "Jobs"};
      if (extend) expected << "Extra";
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

  void diagnosticLog() {
    QTemporaryDir dir(root + "/logging-XXXXXX");
    QVERIFY(dir.isValid());
    auto options = startup(dir.path());
    const QDir logs(options.configDir + "/logs");
    auto run = [&](QStringList args) {
      QProcess child;
      child.start(qEnvironmentVariable("AM_GUI_EXE"), args + QStringList{"--selftest", "--config-dir", options.configDir});
      QVERIFY(child.waitForFinished());
      QCOMPARE(child.exitCode(), 0);
    };
    run({"--no-log", "--log-dir", logs.path()});
    QVERIFY(!logs.exists());
    run({});
    const auto files = logs.entryList({"am-*.jsonl"}, QDir::Files);
    QCOMPARE(files.size(), 1);
    auto content = read(logs.filePath(files.first()));
    QVERIFY(content.contains("app.start") && content.contains("app.exit") && content.contains("duration_ms"));
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY(window.ready());
      QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        const auto close = qScopeGuard([dialog] { dialog->reject(); });
        auto* enabled = dialog->findChild<QCheckBox*>("loggingEnabled");
        auto* debug = dialog->findChild<QCheckBox*>("loggingDetailed");
        auto* apply = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Apply);
        QVERIFY(enabled && debug && apply);
        QVERIFY(enabled->isChecked() && !debug->isChecked() && !am::log::enabled(am::log::Level::debug));
        debug->setChecked(true);
        apply->click();
        QVERIFY(am::log::enabled(am::log::Level::debug));
        enabled->setChecked(false);
        QVERIFY(!debug->isEnabled());
        apply->click();
        QVERIFY(!am::log::enabled(am::log::Level::critical));
      });
      action(window, "file.settings")->trigger();
      QTRY_VERIFY(window.ready());
      QVERIFY(!readSettings(dir.path(), options.configDir).data.logging_enabled);
      action(window, "help.history")->trigger();
      auto* history = window.findChild<QDialog*>("messageHistory");
      QVERIFY(history && !history->isModal());
      for (int i = 0; i < 501; ++i) window.statusBar()->showMessage(QString("History entry %1").arg(i));
      auto* list = history->findChild<QListWidget*>();
      QCOMPARE(list->count(), 500);
      QVERIFY(list->item(0)->text().endsWith("info  History entry 1"));
      list->setCurrentRow(499);
      history->findChild<QPushButton*>("copyMessages")->click();
      QVERIFY(QApplication::clipboard()->text().endsWith("History entry 500"));
      action(window, "help.diagnostics")->trigger();
      auto* dialog = window.findChild<QDialog*>("exportDiagnostics");
      QVERIFY(dialog);
      const auto zip = dir.filePath("report.zip");
      dialog->findChild<QLineEdit*>()->setText(zip);
      auto* buttons = dialog->findChild<QDialogButtonBox*>();
      buttons->button(QDialogButtonBox::Cancel)->click();
      QVERIFY(!QFile::exists(zip));
      action(window, "help.diagnostics")->trigger();
      buttons->button(QDialogButtonBox::Save)->click();
      auto* result = dialog->findChild<QLabel*>("diagnosticResult");
      QTRY_VERIFY_WITH_TIMEOUT(result->text().startsWith("ZIP saved."), 30000);
      QVERIFY(read(zip).startsWith("PK"));
    }
    const auto before = logs.entryList();
    run({"--safe-mode"});
    QCOMPARE(logs.entryList(), before);
    const auto overrideDir = dir.filePath("override");
    run({"--safe-mode", "--log-dir", overrideDir});
    QCOMPARE(QDir(overrideDir).entryList({"*.jsonl"}, QDir::Files).size(), 1);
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
        QVERIFY(pages && pages->count() == 6);
        QCOMPARE(pages->currentItem()->text(), "Appearance");
        auto* theme = dialog->findChild<QStackedWidget*>()->currentWidget()->findChild<QComboBox*>();
        QVERIFY(theme && theme->isVisible() && theme->isEnabled());
        QCOMPARE(theme->currentData().toString(), cancel ? "light" : "system");
        theme->setCurrentIndex(theme->findData("dark"));
        shellShot(*dialog, "appearance");
        pages->setCurrentRow(3);
        QVERIFY(dialog->findChild<QKeySequenceEdit*>()->isVisible());
        dialog->findChild<QDialogButtonBox*>()->button(cancel ? QDialogButtonBox::Cancel : QDialogButtonBox::Ok)->click();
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
      filter->setText("Help / Keyboard");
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
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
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

  void dockCorners() {
    QTemporaryDir dir(root + "/corners-XXXXXX");
    QVERIFY(dir.isValid());
    const auto options = startup(dir.path());
    const auto shots = qEnvironmentVariable("AM_LAYOUT_SHOTS");
    {
      MainWindow legacy(options);
      legacy.show();
      QTRY_VERIFY(legacy.ready());
      // Reproduce the pre-T-098 layout with both corners assigned to Jobs.
      legacy.setCorner(Qt::BottomRightCorner, Qt::BottomDockWidgetArea);
      legacy.findChild<QToolBar*>("mainToolbar")->hide();
      input("Legacy");
      action(legacy, "workspace.save")->trigger();
      QTRY_VERIFY(legacy.ready());
      QVERIFY(legacy.close());
    }
    QVERIFY(write(options.configDir + "/ui.toml",
                  "version=1\ntheme='light'\nworkspace='Legacy'\nlibrary_id=''\n"));
    MainWindow win(options);
    win.resize(1120, 760);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    auto* jobs = win.findChild<QDockWidget*>("jobs");
    auto* nav = win.findChild<QDockWidget*>("navigation");
    auto* right = win.findChild<QDockWidget*>("details");
    auto* bar = win.findChild<QToolBar*>("mainToolbar");
    const auto verify = [&](bool left, bool side) {
      QCOMPARE(win.corner(Qt::BottomLeftCorner), left ? Qt::LeftDockWidgetArea : Qt::BottomDockWidgetArea);
      QCOMPARE(win.corner(Qt::BottomRightCorner), side ? Qt::RightDockWidgetArea : Qt::BottomDockWidgetArea);
      QTRY_COMPARE(jobs->geometry().left(), left ? win.centralWidget()->geometry().left() : nav->geometry().left());
      QTRY_COMPARE(jobs->geometry().right(), side ? win.centralWidget()->geometry().right() : right->geometry().right());
      QCOMPARE(nav->geometry().bottom(), left ? jobs->geometry().bottom() : win.centralWidget()->geometry().bottom());
      QCOMPARE(right->geometry().bottom(), side ? jobs->geometry().bottom() : win.centralWidget()->geometry().bottom());
    };
    verify(false, true);
    QVERIFY(!bar->isVisible());
    for (bool left : {false, true}) {
      for (bool side : {false, true}) {
        QTimer::singleShot(0, [&] {
          auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
          QVERIFY(dialog);
          const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
          auto boxes = dialog->findChild<QWidget*>("dockLayout")->findChildren<QCheckBox*>();
          QCOMPARE(boxes.size(), 2);
          boxes[0]->setChecked(left);
          boxes[1]->setChecked(side);
          auto* buttons = dialog->findChild<QDialogButtonBox*>();
          buttons->button(side ? QDialogButtonBox::Ok : QDialogButtonBox::Apply)->click();
          verify(left, side);
        });
        action(win, "file.settings")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
        bar->show();
        action(win, "workspace.reset")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
        verify(left, side);
        QVERIFY(!bar->isVisible());
        QVERIFY(win.grab().save(shots + QString("/docks-%1-%2.png").arg(left).arg(side)));
      }
    }
    QVERIFY(win.close());
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    const auto saved = readSettings(dir.path(), options.configDir).data;
    QVERIFY(saved.navigation_to_bottom && saved.side_panels_to_bottom);
    QCOMPARE(saved.active, "Legacy");
  }

  void startupDocks() {
    for (bool maximized : {false, true}) {
      QTemporaryDir dir(root + "/docks-XXXXXX");
      QVERIFY(dir.isValid());
      const auto options = startup(dir.path());
      int savedWidth = 0;
      {
        MainWindow window(options);
        window.showOnStartup();
        QTRY_VERIFY(window.ready() && window.isVisible());
        if (maximized) {
          window.showMaximized();
          QTRY_VERIFY(window.isMaximized());
        }
        auto* dock = window.findChild<QDockWidget*>("navigation");
        const auto original = dock->width();
        window.resizeDocks({dock}, {original + 74}, Qt::Horizontal);
        QTRY_VERIFY(dock->width() > original + 10);
        input("Dock test");
        action(window, "workspace.save")->trigger();
        QTRY_VERIFY(window.ready());
        savedWidth = dock->width();
        QVERIFY(window.close());
      }
      MainWindow next(options);
      next.showOnStartup();
      QTRY_VERIFY(next.ready() && next.isVisible());
      QCOMPARE(next.isMaximized(), maximized);
      const auto* dock = next.findChild<QDockWidget*>("navigation");
      qInfo() << "Maximized" << maximized << "saved" << savedWidth << "restored" << dock->width();
      QTRY_VERIFY(qAbs(dock->width() - savedWidth) <= 2);
      auto* changed = next.findChild<QDockWidget*>("navigation");
      next.resizeDocks({changed}, {savedWidth - 40}, Qt::Horizontal);
      QTRY_VERIFY(changed->width() < savedWidth - 10);
      const int unsaved = changed->width();
      QVERIFY(next.close());
      QTRY_VERIFY(next.ready());
      MainWindow again(options);
      again.showOnStartup();
      QTRY_VERIFY(again.ready());
      const auto* restored = again.findChild<QDockWidget*>("navigation");
      QTRY_VERIFY(qAbs(restored->width() - unsaved) <= 2);
      action(again, "workspace.reset")->trigger();
      QTRY_VERIFY(qAbs(restored->width() - savedWidth) <= 2);
    }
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
    QCOMPARE(after.remove("app/data/logs"), 1);
    const auto portableLogs = QDir(data + "/logs").entryList({"am-*.jsonl"}, QDir::Files);
    QCOMPARE(portableLogs.size(), 1);
    after.remove("app/data/logs/" + portableLogs.first());
    QCOMPARE(before, after);
    auto s = readSettings(exe, {});
    s.data.library_id = "test";
    s.data.library_path = library.toStdU16String();
    QVERIFY(writeSettings(s, File::libraries).isEmpty());
    QVERIFY(read(data + "/libraries.toml").contains("../library"));
    QVERIFY(writeSettings(s, File::ui).isEmpty());
    QCOMPARE(readSettings(exe, {}).data.library_path.generic_string(), std::string("../library"));
  }

  void selectionConfig() {
    app::UserConfig config;
    const std::string legacy = "version=1\ntheme='system'\nworkspace='Default'\nlibrary_id='A'\n";
    QVERIFY(app::parse_config(File::ui, legacy + "[selected_assets]\nA='unknown'\nB='other'\n", config));
    QCOMPARE(config.selected_assets.size(), size_t(2));
    QCOMPARE(config.selected_assets.at("A"), "unknown");
    config.selected_assets.erase("A");
    auto encoded = app::format_config(File::ui, config, legacy + "[selected_assets]\nA='old'\n");
    QVERIFY(encoded);
    app::UserConfig result;
    QVERIFY(app::parse_config(File::ui, *encoded, result));
    QVERIFY(result.selected_assets == config.selected_assets);
    QVERIFY(app::parse_config(File::ui, *encoded, result, true));
    QVERIFY(result.selected_assets.empty());
    QVERIFY(app::parse_config(File::ui, legacy, config));
    QVERIFY(config.selected_assets.empty());
    auto cleared = app::format_config(File::ui, config, *encoded + "\nextra_setting = 42\n");
    QVERIFY(cleared && cleared->find("selected_assets") == std::string::npos &&
            cleared->find("extra_setting = 42") != std::string::npos);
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

  void legacyHeader() {
    using M = AssetListModel;
    QTemporaryDir dir(root + "/header-XXXXXX");
    MainWindow window(startup(dir.path()));
    window.show();
    QTRY_VERIFY(window.ready());
    auto* panel = window.findChild<Catalog*>();
    QStandardItemModel oldModel(0, 11);
    QTableView old;
    old.setModel(&oldModel);
    auto* previous = old.horizontalHeader();
    previous->setSectionsMovable(true);
    previous->resizeSection(M::Title, 317);
    previous->resizeSection(M::Files, 117);
    previous->hideSection(M::Files);
    previous->moveSection(0, 4);
    app::Workspace space;
    space.table_header = previous->saveState().toBase64().toStdString();
    QVERIFY(panel->restore(space, true));
    auto* header = panel->table->horizontalHeader();
    QCOMPARE(header->count(), int(M::Columns));
    QCOMPARE(header->visualIndex(M::Thumbnail), 0);
    QVERIFY(header->isSectionHidden(M::Thumbnail));
    for (int i = 0; i < 11; ++i) {
      QCOMPARE(header->visualIndex(i), previous->visualIndex(i) + 1);
      QCOMPARE(header->isSectionHidden(i), previous->isSectionHidden(i));
      QCOMPARE(header->sectionSize(i), previous->sectionSize(i));
    }
    panel->showThumbnails(true);
    header->moveSection(0, 3);
    header->resizeSection(M::Thumbnail, 137);
    panel->capture(space);
    space.table_thumbnail = false;
    QVERIFY(panel->restore(space, true));
    QVERIFY(header->isSectionHidden(M::Thumbnail));
    panel->showThumbnails(true);
    QCOMPARE(header->visualIndex(M::Thumbnail), 3);
    QCOMPARE(header->sectionSize(M::Thumbnail), 137);
    header->showSection(M::Files);
    QCOMPARE(header->sectionSize(M::Files), 117);

    // The last single-library release included Changes, without Library.
    oldModel.setColumnCount(M::Library);
    previous->resizeSection(M::Changes, 167);
    space.table_header = previous->saveState().toBase64().toStdString();
    QVERIFY(panel->restore(space, true));
    QVERIFY(header->isSectionHidden(M::Library));
    QCOMPARE(header->sectionSize(M::Changes), 167);
    QCOMPARE(header->sectionSize(M::Title), 317);
  }

  void rowHeights() {
    app::UserConfig config;
    const app::RowHeights custom{110, 160, 210};
    const std::string base = "version=1\ntheme='light'\nworkspace='Default'\nlibrary_id=''\n";
    for (auto bad : {"[23, 150, 300]", "[96, 150, 385]", "[128, 128, 288]", "[150, 140, 288]",
                     "[128, 192]", "[128, 192.0, 288]", "true"}) {
      QVERIFY(app::parse_config(File::ui, base + "table_row_heights=" + bad, config));
      QVERIFY(config.invalid_heights && config.table_row_heights == app::table_heights);
    }
    QVERIFY(app::parse_config(File::ui, base + "table_row_heights=[110,160,210]", config));
    QVERIFY(!config.invalid_heights && config.table_row_heights == custom);
    QVERIFY(app::parse_config(File::ui, base + "table_row_heights=[24,40,384]", config));
    QVERIFY(!config.invalid_heights && (config.table_row_heights == app::RowHeights{24, 40, 384}));
    QVERIFY(app::parse_config(File::ui, base + "table_row_heights=[110,160,210]", config));
    for (int pixels : {32, 64, 96, 110, 160, 210, 141, 135, 900}) {
      config.spaces["Old"] = {"AQ==", "table"};
      config.spaces["Old"].table_row_height = pixels;
      config.last_layout = config.spaces["Old"];
      const auto spaces = app::format_config(File::workspaces, config);
      const auto ui = app::format_config(File::ui, config);
      QVERIFY(spaces && ui);
      app::UserConfig loaded;
      QVERIFY(app::parse_config(File::ui, *ui, loaded));
      QVERIFY(app::parse_config(File::workspaces, *spaces, loaded));
      QVERIFY(loaded.last_layout && !loaded.invalid_layout);
      const int expected = pixels == 141 ? 160 : pixels == 135 ? 110 : pixels == 900 ? 210 : pixels;
      for (const auto* space : {&loaded.spaces.at("Old"), &*loaded.last_layout}) {
        QCOMPARE(space->table_row_height, expected);
        QCOMPARE(space->adjusted, pixels != expected);
      }
    }
    QTemporaryDir dir(root + "/heights-XXXXXX");
    QVERIFY(dir.isValid());
    const auto options = startup(dir.path());
    MainWindow win(options);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    auto* catalog = win.findChild<Catalog*>();
    const auto lib = dir.filePath("library");
    QProcess gen;
    gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out", lib, "--profile", "query-v1", "--count", "3",
                                                   "--assume-capabilities", "--json"});
    QVERIFY(gen.waitForFinished(300000));
    QCOMPARE(gen.exitCode(), 0);
    win.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 3, 30000);
    catalog->setTable(true);
    catalog->chooseSize(1);
    QTimer::singleShot(0, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
      dialog->findChild<QListWidget*>()->setCurrentRow(1);
      auto* group = dialog->findChild<QWidget*>("rowHeights");
      QVERIFY(group);
      const auto boxes = group->findChildren<QSpinBox*>();
      QCOMPARE(boxes.size(), 3);
      auto* combo = group->findChild<QComboBox*>();
      QCOMPARE(combo->currentIndex(), 1);
      auto* buttons = dialog->findChild<QDialogButtonBox*>();
      auto* apply = buttons->button(QDialogButtonBox::Apply);
      auto* ok = buttons->button(QDialogButtonBox::Ok);
      boxes[0]->setValue(96);
      QVERIFY(!ok->isEnabled() && !apply->isEnabled());
      boxes[1]->setValue(96);
      boxes[2]->setValue(210);
      QVERIFY(!ok->isEnabled() && !apply->isEnabled());
      for (int i = 0; i < 3; ++i) boxes[i]->setValue(custom[i]);
      QCOMPARE(combo->currentText(), "Medium (160 px)");
      QVERIFY(apply->isEnabled());
      apply->click();
      QCOMPARE(catalog->rowHeight(), 160);
      QCOMPARE(catalog->table->rowHeight(0), 160);
      QVERIFY(!apply->isEnabled());
      QApplication::processEvents();
      QVERIFY(dialog->grab().save(qEnvironmentVariable("AM_LAYOUT_SHOTS") + "/catalog.png"));
      group->findChild<QPushButton*>()->click();
      for (int i = 0; i < 3; ++i) QCOMPARE(boxes[i]->value(), app::table_heights[i]);
      apply->click();
      QCOMPARE(catalog->rowHeight(), 64);
      for (int i = 0; i < 3; ++i) boxes[i]->setValue(custom[i]);
      ok->click();
    });
    action(win, "file.settings")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    const auto saved = readSettings(dir.path(), options.configDir).data;
    QVERIFY(saved.table_row_heights == custom && saved.last_layout);
    QCOMPARE(saved.last_layout->table_row_height, 160);
    auto* sizes = catalog->findChild<QComboBox*>("thumbnailSize");
    QCOMPARE(sizes->currentData().toInt(), 160);
    QVERIFY(action(win, "size.medium")->isChecked());
    QVERIFY(action(win, "size.large")->isEnabled());
    action(win, "size.large")->trigger();
    QCOMPARE(catalog->table->rowHeight(0), 210);
    catalog->columns(win.mapToGlobal(QPoint(20, 20)));
    auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(menu);
    auto* rows = submenu(menu, "Row height");
    QVERIFY(rows && rows->actions().last()->isChecked());
    rows->actions().first()->trigger();
    menu->close();
    QCOMPARE(catalog->rowHeight(), 110);
  }

  void catalogPage() {
    QTemporaryDir dir(root + "/catalog-page-XXXXXX");
    auto options = startup(dir.path());
    app::UserConfig config;
    config.theme = "dark";
    const auto ui = app::format_config(File::ui, config);
    QVERIFY(ui);
    for (auto bad : {"[95, 150, 300]", "[96, 150, 385]", "[128, 128, 288]", "[150, 140, 288]",
                     "[128, 192]", "[128, 192.0, 288]", "true"}) {
      std::string data = *ui;
      auto pos = data.find("thumbnail_sizes");
      QVERIFY(pos != std::string::npos);
      data.replace(pos, data.find('\n', pos) - pos, std::string("thumbnail_sizes = ") + bad);
      QVERIFY(app::parse_config(File::ui, data, config));
      QVERIFY(config.invalid_sizes && config.thumbnail_sizes == app::default_thumbnail_sizes);
      QCOMPARE(config.theme, std::string("dark"));
    }
    {
      MainWindow win(options);
      win.show();
      QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
      auto* c = win.findChild<Catalog*>();
      for (bool dark : {false, true}) {
        action(win, dark ? "theme.dark" : "theme.light")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
        QTimer::singleShot(0, [dark] {
          auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
          QVERIFY(dialog);
          const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
          auto* pages = dialog->findChild<QListWidget*>();
          pages->setCurrentRow(1);
          QCOMPARE(pages->currentItem()->text(), "Catalog");
          auto* page = dialog->findChild<QStackedWidget*>()->currentWidget();
          auto spins = page->findChild<QWidget*>("thumbnailSizes")->findChildren<QSpinBox*>();
          QCOMPARE(spins.size(), 3);
          for (auto* spin : spins) {
            QCOMPARE(spin->minimum(), 96);
            QCOMPARE(spin->maximum(), 384);
          }
          auto* sample = page->findChild<QLabel*>("sampleCard");
          QVERIFY(sample && sample->isVisible());
          catalogShot(*dialog, dark ? "catalog-dark" : "catalog-light");
          auto before = sample->pixmap().toImage();
          QVERIFY(before.width() >= 192);
          spins[0]->setValue(192);
          auto* save = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
          QVERIFY(!save->isEnabled());
          spins[1]->setValue(300);
          QVERIFY(!save->isEnabled());
          spins[2]->setValue(384);
          QVERIFY(save->isEnabled());
          QVERIFY(before != sample->pixmap().toImage());
          page->findChild<QPushButton*>()->click();
          for (int i = 0; i < 3; ++i) QCOMPARE(spins[i]->value(), app::default_thumbnail_sizes[i]);
          spins[0]->setValue(96);
          spins[1]->setValue(208);
          spins[2]->setValue(384);
          before = sample->pixmap().toImage();
          for (auto* box : page->findChildren<QCheckBox*>()) box->click();
          QVERIFY(before != sample->pixmap().toImage());
          page->findChild<QComboBox*>()->setCurrentIndex(1);
          if (dark) save->click();
          else dialog->reject();
        });
        action(win, "file.settings")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
        QCOMPARE(c->cardFields().title, !dark);
        QCOMPARE(c->thumbnailSize(), 192);
      }
      QCOMPARE(c->findChild<QComboBox*>("thumbnailSize")->currentText(), "192 px");
      win.close();
      QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    }
    MainWindow win(options);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    auto* c = win.findChild<Catalog*>();
    const app::ThumbnailSizes expected{96, 208, 384};
    QVERIFY(win.settings().data.thumbnail_sizes == expected);
    const auto fields = c->cardFields();
    QVERIFY(!fields.title && !fields.formats && !fields.file_count && fields.size && !fields.tooltips);
    QCOMPARE(c->rowHeight(), 64);
    QCOMPARE(c->thumbnailSize(), 192);
    action(win, "workspace.default")->trigger();
    QCOMPARE(c->thumbnailSize(), 208);
    QVERIFY(c->cardFields().title && c->cardFields().tooltips && !c->cardFields().size);
  }

  void catalogSettings() {
    const auto data = R"(version=1
[workspaces.My]
state='AQ=='
toolbar=true
catalog_view='table'
sort_key='unknown'
sort_dir='bad'
thumbnail_size=500
show_tags_on_cards=true
future={feature=42}
)";
    app::UserConfig config;
    QVERIFY(app::parse_config(File::workspaces, data, config));
    auto& space = config.spaces.at("My");
    QVERIFY(space.adjusted);
    QCOMPARE(space.sort_key, "added");
    QCOMPARE(space.sort_dir, "desc");
    QCOMPARE(space.thumbnail_size, 384);
    QVERIFY(space.cards.title && space.cards.formats && space.cards.file_count && space.cards.tooltips);
    QVERIFY(!space.cards.size && !space.table_thumbnail && space.table_row_height == 32);
    QVERIFY(space.show_tags_on_cards);
    QVERIFY(space.facets_visible && space.navigation_expanded.empty());
    space.facets_visible = false;
    space.navigation_expanded = {"category", "collection/42"};
    space.thumbnail_size = 157;
    auto node = config.spaces.extract("My");
    node.key() = "New";
    config.spaces.insert(std::move(node));
    auto encoded = app::format_config(File::workspaces, config, data);
    QVERIFY(encoded && encoded->find("feature") != std::string::npos);
    QVERIFY(app::parse_config(File::workspaces, *encoded, config));
    QCOMPARE(config.spaces.at("New").thumbnail_size, 157);
    QVERIFY(!config.spaces.at("New").facets_visible);
    QCOMPARE(config.spaces.at("New").navigation_expanded.size(), size_t(2));
    QVERIFY(!config.spaces.at("New").adjusted);
    QVERIFY(config.spaces.at("New").extensions.find("42") != std::string::npos);
    QTemporaryDir dir(root + "/catalog-settings-XXXXXX");
    auto options = startup(dir.path());
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY(window.ready());
      auto* panel = window.findChild<Catalog*>();
      QVERIFY(!action(window, "workspace.save_current")->isEnabled());
      QVERIFY(!panel->isTable() && !panel->tagsVisible());
      input("Studio");
      action(window, "workspace.save")->trigger();
      QTRY_VERIFY(window.ready());
      QVERIFY(action(window, "workspace.save_current")->isEnabled());
      panel->setTable(true);
      panel->setSize(157);
      panel->showTags(true);
      panel->setSort(AssetListModel::Size, Qt::AscendingOrder);
      panel->table->setColumnHidden(AssetListModel::Source, true);
      panel->table->setColumnWidth(AssetListModel::Title, 319);
      auto* columns = panel->table->horizontalHeader();
      columns->moveSection(columns->visualIndex(AssetListModel::Title), 2);
      panel->setRowHeight(96);
      panel->showThumbnails(true);
      auto fields = panel->cardFields();
      fields.formats = fields.tooltips = false;
      fields.size = true;
      panel->setCardFields(fields);
      action(window, "view.details")->trigger();
      action(window, "workspace.save_current")->trigger();
      QTRY_VERIFY(window.ready());
      switchTo(window, "Default");
      QVERIFY(!panel->isTable());
      switchTo(window, "Studio");
      QVERIFY(panel->isTable());
      QVERIFY(!panel->cardFields().formats && !panel->cardFields().tooltips && panel->cardFields().size);
      QVERIFY(window.findChild<QDockWidget*>("details")->isHidden());
      panel->setTable(false);
      panel->setSize(288);
      window.close();
      QTRY_VERIFY(window.ready());
    }
    MainWindow reopened(options);
    reopened.show();
    QTRY_VERIFY(reopened.ready());
    auto* panel = reopened.findChild<Catalog*>();
    QVERIFY(!panel->isTable());
    QVERIFY(panel->tagsVisible());
    QCOMPARE(panel->thumbnailSize(), 288);
    QVERIFY(action(reopened, "size.large")->isChecked());
    QVERIFY(action(reopened, "view.cards")->isChecked());
    QVERIFY(action(reopened, "sort.size")->isChecked());
    QVERIFY(action(reopened, "sort.asc")->isChecked());
    auto* header = panel->table->horizontalHeader();
    QCOMPARE(header->visualIndex(AssetListModel::Title), 2);
    QVERIFY(!header->isSectionHidden(AssetListModel::Thumbnail));
    QCOMPARE(panel->rowHeight(), 96);
    QCOMPARE(header->sectionSize(0), 319);
    QVERIFY(header->isSectionHidden(AssetListModel::Source));
    QCOMPARE(header->sortIndicatorSection(), int(AssetListModel::Size));
    QCOMPARE(header->sortIndicatorOrder(), Qt::AscendingOrder);
    action(reopened, "workspace.reset")->trigger();
    QVERIFY(panel->isTable());
    QCOMPARE(panel->thumbnailSize(), 157);
    QVERIFY(action(reopened, "size.large")->isChecked());
    QVERIFY(action(reopened, "view.table")->isChecked());
    panel->setSize(288);
    switchTo(reopened, "Default");
    switchTo(reopened, "Studio");
    QCOMPARE(panel->thumbnailSize(), 157);
    QTRY_VERIFY(reopened.ready());
    QVERIFY(!read(options.configDir + "/ui.toml").contains("last_layout"));
    AssetRow large;
    large.bytes = "18446744073709551615";
    QCOMPARE(large.sizeText(), QLocale().toString(std::numeric_limits<qulonglong>::max()) + " bytes");
    large.bytes.clear();
    QCOMPARE(large.sizeText(), "—");
  }

  void lastLayout() {
    QTemporaryDir dir(root + "/last-XXXXXX");
    auto options = startup(dir.path());
    const auto ui = options.configDir + "/ui.toml";
    int width = 0;
    {
      MainWindow window(options);
      window.showOnStartup();
      QTRY_VERIFY(window.ready());
      auto* dock = window.findChild<QDockWidget*>("navigation");
      const int original = dock->width();
      window.resizeDocks({dock}, {original + 50}, Qt::Horizontal);
      QTRY_VERIFY(dock->width() > original + 10);
      width = dock->width();
      window.findChild<Catalog*>()->setSize(128);
      action(window, "view.toolbar")->trigger();
      QVERIFY(window.close());
    }
    const auto bytes = read(ui);
    QVERIFY(bytes.contains("[last_layout]") && !bytes.contains("last_catalog_view"));
    app::UserConfig config;
    QVERIFY(app::parse_config(File::ui, bytes.toStdString(), config, true));
    QVERIFY(!config.last_layout && !config.invalid_layout);
    {
      MainWindow window(options);
      window.showOnStartup();
      QTRY_VERIFY(window.ready());
      auto* dock = window.findChild<QDockWidget*>("navigation");
      auto* panel = window.findChild<Catalog*>();
      QTRY_VERIFY(qAbs(dock->width() - width) <= 2);
      QCOMPARE(panel->thumbnailSize(), 128);
      QVERIFY(window.findChild<QToolBar*>()->isHidden());
      QVERIFY(window.settings().data.spaces.empty());
      action(window, "workspace.default")->trigger();
      QTRY_VERIFY(dock->width() < width - 10);
      QCOMPARE(panel->thumbnailSize(), 192);
      QVERIFY(!window.findChild<QToolBar*>()->isHidden());
      QTRY_VERIFY(window.ready());
    }
    QVERIFY(app::parse_config(File::ui, bytes.toStdString(), config));
    QVERIFY(config.last_layout);
    config.last_layout->table_header = "invalid!";
    auto bad = app::format_config(File::ui, config);
    QVERIFY(bad && write(ui, QByteArray::fromStdString(*bad)));
    MainWindow broken(options);
    broken.showOnStartup();
    QTRY_VERIFY(broken.ready());
    QCOMPARE(broken.findChild<Catalog*>()->thumbnailSize(), 192);
    QVERIFY(broken.findChild<QLabel*>("warning")->text().contains("last layout"));
    config.last_layout->thumbnail_size = 800;
    bad = app::format_config(File::ui, config);
    QVERIFY(bad && app::parse_config(File::ui, *bad, config));
    QVERIFY(config.invalid_layout && !config.last_layout);
  }

  void queryBuilder() {
    namespace core = am::catalog::query;
    // T-067 GrammarAndFixedSeedRoundTrip, including quoting and non-ASCII.
    for (const auto& text :
         QStringList{"", "blue OR tag:red", "tag:a tag:b -tag:c", "(tag:a OR tag:b) -format:stl", "in:trash",
                     "category:A\\/B/C", "name:\"cool part.stl\"", "tag:\"-x\"", "tag:\"OR\"", "cat:日本",
                     "src:\"A B\"", "\"two words\"", "unknown:literal", "size:1.5KiB..2MB", "files:>=3",
                     "modified:2026-01-02", "added:>=2026-01-01T00:00:00.00100Z",
                     "field:user:00000000-0000-4000-8000-000000000001", "health:ok", "review:pending", "-review:pending"}) {
      auto parsed = core::parse(text.toStdString());
      QVERIFY(parsed);
      (*parsed)["sort"] = {{"key", "title"}, {"dir", "asc"}};
      QTimer::singleShot(0, [] { qobject_cast<QDialog*>(QApplication::activeModalWidget())->accept(); });
      auto built = search::build(nullptr, *parsed);
      QVERIFY(built && *built == *parsed);
      auto roundTrip = core::parse(search::expression(*built).toStdString());
      QVERIFY(roundTrip);
      (*roundTrip)["sort"] = built->at("sort");
      QVERIFY(*roundTrip == *built);
    }
  }

  void savedSearchVersions() {
    QTemporaryDir dir(qEnvironmentVariable("AM_STATE_ROOT") + "/saved-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QProcess gen;
    gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out", lib, "--count", "3", "--assume-capabilities", "--json"});
    QVERIFY(gen.waitForFinished(300000));
    QCOMPARE(gen.exitCode(), 0);
    if (!storageWritable(lib)) return;
    QVERIFY(savedSearchFixture(lib));
    MainWindow win(startup(dir.path()));
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    win.openLibrary(lib);
    auto* bar = win.findChild<Catalog*>()->searchBar;
    auto* tree = bar->tree;
    auto item = [&](QString name) { return tree->findItems(name, Qt::MatchRecursive).value(0); };
    QTRY_VERIFY_WITH_TIMEOUT(bar->navigationReady && item("Saved searches"), 30000);
    tree->expandItem(item("Saved searches"));
    QTRY_VERIFY_WITH_TIMEOUT(item("Old") && item("Old")->text(1) == "3", 30000);
    QTRY_VERIFY_WITH_TIMEOUT(item("Pending") && item("Pending")->text(1) == "0", 30000);
    bar->activate(item("Pending"), false);
    QCOMPARE(bar->edit->text(), "review:pending");
    bar->activate(item("Old"), true);
    QCOMPARE(bar->edit->text(), "review:pending health:ok");
    bar->activate(item("Old"), false);
    QCOMPARE(bar->edit->text(), "health:ok");
    for (const auto name : {"Future", "Broken"}) {
      QTRY_VERIFY_WITH_TIMEOUT(bar->navigationReady && item(name), 30000);
      QVERIFY(item(name)->text(1).isEmpty());
      tree->setCurrentItem(item(name));
      bar->activate(item(name), true);
      QCOMPARE(bar->edit->text(), "health:ok");
      QVERIFY(win.findChild<QLabel*>("writeError")->text().contains("unsupported version"));
      QVERIFY(!bar->enabled("search.set") && bar->enabled("search.rename"));
      input("Renamed");
      bar->execute("search.rename");
      QTRY_VERIFY_WITH_TIMEOUT(bar->navigationReady && item("Renamed") && !item(name), 30000);
      tree->setCurrentItem(item("Renamed"));
      QTimer::singleShot(0, [] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(box);
        box->button(QMessageBox::Yes)->click();
      });
      bar->execute("search.remove");
      QTRY_VERIFY_WITH_TIMEOUT(bar->navigationReady && !item("Renamed"), 30000);
    }
    QTRY_VERIFY_WITH_TIMEOUT(item("Old") && item("Old")->text(1) == "3", 30000);
  }

  void searchNavigation() {
    loadHanFont();
    const auto shots = qEnvironmentVariable("AM_SEARCH_ROOT");
    QTemporaryDir dir(shots + "/search-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QProcess gen;
    gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out", lib, "--profile", "query-v1", "--count", "36",
                                                   "--images", "0.3", "--assume-capabilities", "--json"});
    QVERIFY(gen.waitForFinished(300000));
    QCOMPARE(gen.exitCode(), 0);
    auto options = startup(dir.path());
    const auto grab = [&](QWidget& w, QString name) {
      QApplication::processEvents();
      QVERIFY(w.grab().save(shots + "/" + name + ".png"));
    };
    if (!storageWritable(lib))
      QSKIP("Window writes need a writable storage mode; this filesystem opens read-only by default "
            "(docs/specifications/fs_support.md)");
    QVERIFY(outdateFormats(lib));
    QVERIFY(rejectsWrongLibrary(lib));
    options.safe = true;
    {
      MainWindow safe(options);
      safe.resize(1260, 760);
      safe.show();
      QTRY_VERIFY_WITH_TIMEOUT(safe.ready(), 30000);
      safe.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(safe.findChild<QLabel*>("formatsState")->isVisible(), 30000);
      QVERIFY(!action(safe, "search.save")->isEnabled());
      QVERIFY(!action(safe, "search.formats")->isEnabled());
      grab(safe, "outdated");
    }
    options.safe = false;
    // Either the retry or any other writer, such as an import, updates the formats and clears the error.
    for (const bool external : {false, true}) {
      if (external) QVERIFY(outdateFormats(lib));
      QProcess owner;
      owner.start(QCoreApplication::applicationFilePath(), {"--raw-owner", lib});
      QVERIFY(owner.waitForReadyRead(30000));
      QCOMPARE(owner.readLine().trimmed(), "locked");
      MainWindow locked(options);
      locked.show();
      QTRY_VERIFY_WITH_TIMEOUT(locked.ready(), 30000);
      locked.openLibrary(lib);
      auto* retry = action(locked, "search.formats");
      auto* notice = locked.findChild<QLabel*>("formatsState");
      QTRY_VERIFY_WITH_TIMEOUT(locked.findChild<QLabel*>("writeError")->text().contains("locked"), 30000);
      // The message and the retry state may settle in different event loop turns; report both if they never do.
      const auto state = [&] {
        const auto* error = locked.findChild<QLabel*>("writeError");
        return QString("external=%1 retry=%2 notice=%3 '%4' error=%5 '%6'")
            .arg(external).arg(retry->isEnabled()).arg(notice->isVisible()).arg(notice->text())
            .arg(error->isVisible()).arg(error->text());
      };
      QTRY_VERIFY2_WITH_TIMEOUT(retry->isEnabled() && notice->isVisible(), qPrintable(state()), 30000);
      auto* rows = locked.findChild<Catalog*>()->model;
      QTRY_VERIFY_WITH_TIMEOUT(rows->rowCount() && rows->row(0).formats.isEmpty(), 30000);
      owner.write("\n");
      QVERIFY(owner.waitForFinished());
      if (external) QVERIFY(am::catalog::Catalog::open(lib.toStdU16String()));
      else retry->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(!notice->isVisible() && locked.findChild<QLabel*>("writeError")->isHidden(), 30000);
      QTRY_VERIFY_WITH_TIMEOUT(!notice->isVisible() && rows->rowCount() && !rows->row(0).formats.isEmpty(), 30000);
    }
    QVERIFY(outdateFormats(lib));
    std::atomic_bool background{true}, hold{false}, started{false}, cancelled{false};
    MainWindow win(options);
    win.resize(1320, 810);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    auto* c = win.findChild<Catalog*>();
    auto* m = c->model;
    auto* edit = win.findChild<QLineEdit*>("searchText");
    auto* tree = win.findChild<QTreeWidget*>("navigationTree");
    auto* tag = win.findChild<QToolButton*>("facet_tag");
    auto* format = win.findChild<QToolButton*>("facet_format");
    QVERIFY(edit && tree && tag && format);
    m->beforeRead = [&](QString kind, std::stop_token stop) {
      if (QThread::currentThread() == qApp->thread()) background = false;
      if (kind == "facets" && hold) {
        started = true;
        while (hold && !stop.stop_requested()) QThread::msleep(2);
        if (stop.stop_requested()) cancelled = true;
      }
    };
    win.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(m->rowCount() && !m->row(0).formats.isEmpty(), 30000);
    QCOMPARE(m->index(0, AssetListModel::Formats).data().toString(), m->row(0).formats);
    QTRY_VERIFY_WITH_TIMEOUT(format->isEnabled() && !format->menu()->isEmpty(), 30000);
    QTRY_VERIFY_WITH_TIMEOUT(tree->findItems("Tags", Qt::MatchRecursive).size(), 30000);
    auto group = [&](QString title) { return tree->findItems(title, Qt::MatchRecursive).value(0); };
    auto run = [&](QString text) {
      edit->setText(text);
      QTest::keyClick(edit, Qt::Key_Return);
    };
    auto ready = [&] { return !m->busy() && tag->isEnabled(); };
    // The first tree can predate the background format update, so wait for its reload.
    QTRY_VERIFY_WITH_TIMEOUT(group("Tags")->childCount() && group("Formats")->childCount(), 30000);
    tree->expandItem(group("Tags"));
    auto* toggle = win.findChild<QToolButton*>("facetToggle");
    QVERIFY(toggle && toggle->isChecked());
    toggle->click();
    app::Workspace layout;
    c->capture(layout);
    QVERIFY(!layout.facets_visible);
    tree->collapseItem(group("Tags"));
    toggle->click();
    c->restore(layout);
    QVERIFY(!toggle->isChecked() && group("Tags")->isExpanded());
    toggle->click();
    auto* first = group("Tags")->child(0);
    QVERIFY(!first->text(1).isEmpty());
    auto click = [&](QTreeWidgetItem* item, Qt::KeyboardModifiers mods = {}) {
      tree->scrollToItem(item);
      QTest::mouseClick(tree->viewport(), Qt::LeftButton, mods, tree->visualItemRect(item).center());
    };
    click(first);
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    QVERIFY(edit->text().contains("tag:"));
    grab(win, "navigation");
    tree->expandItem(group("Formats"));
    click(group("Formats")->child(0), Qt::ControlModifier);
    QVERIFY(edit->text().contains("tag:") && edit->text().contains("format:"));
    run("");
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    hold = true;
    run("format:stl");
    QTRY_VERIFY_WITH_TIMEOUT(started, 30000);
    QVERIFY(!tag->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(!m->busy() && m->rowCount(), 30000);
    QVERIFY(win.findChild<QLabel*>("facetStatus")->text().contains("counting"));
    run("tag:\"Model 0\"");
    QTRY_VERIFY_WITH_TIMEOUT(cancelled, 30000);
    hold = false;
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    QVERIFY(m->rowCount());
    run("tag:\"MODEL   0\"");
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    QVERIFY(std::ranges::any_of(tag->menu()->actions(), [](auto* a) { return a->text().startsWith("+  Model 0   "); }));
    QCOMPARE(std::ranges::count_if(tag->menu()->actions(), [](auto* a) { return a->text().startsWith("+"); }), 1);
    const auto old = m->epoch();
    run("tag:\"");
    QCOMPARE(m->epoch(), old);
    QVERIFY(win.findChild<QLabel*>("queryError")->text().contains("query not applied"));
    grab(win, "error");
    run("");
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    edit->setFocus();
    const auto beforeTyping = m->epoch();
    QTest::keyClicks(edit, "format:stl ");
    auto* completion = win.findChild<QCompleter*>();
    QVERIFY(completion);
    completion->popup()->hide();
    QTRY_VERIFY_WITH_TIMEOUT(m->epoch() > beforeTyping, 30000);
    QTest::keyClicks(edit, "tag:");
    QTRY_VERIFY_WITH_TIMEOUT(completion->completionCount() > 0, 30000);
    const auto choice = completion->completionModel()->index(0, 0).data().toString();
    QVERIFY(choice.startsWith("tag:"));
    QTest::keyClick(completion->popup(), Qt::Key_Down);
    QTest::keyClick(completion->popup(), Qt::Key_Return);
    QCOMPARE(edit->text(), "format:stl " + choice);
    run("");
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    for (int n = 0; n < 3; ++n) {
      tag->menu()->actions().first()->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
      if (n < 2)
        QCOMPARE(edit->text().startsWith("-"), n == 1);
      else
        QVERIFY(edit->text().isEmpty());
      auto* menu = tag->menu();
      menu->popup(tag->mapToGlobal(tag->rect().bottomLeft()));
      grab(*menu, QString("facet-menu-%1").arg(n));
      menu->hide();
      grab(win, QString("facet-%1").arg(n));
    }
    run("tag:a tag:b");
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    QVERIFY(tag->menu()->actions().size() >= 2);
    auto facet = [&](int index) { tag->menu()->actions().at(index)->trigger(); };
    facet(0);
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    facet(1);
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    QVERIFY(edit->text().startsWith("tag:a tag:b ("));
    QVERIFY(edit->text().contains(" OR "));
    facet(0);
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    QVERIFY(edit->text().startsWith("tag:a tag:b "));
    QVERIFY(edit->text().contains("-tag:"));
    run("Model");
    QCOMPARE(c->searchBar->query.at("sort").at("key").get<std::string>(), std::string("relevance"));
    action(win, "sort.asc")->trigger();
    QVERIFY(c->searchBar->query.at("sort").at("key") == "relevance");
    QVERIFY(c->searchBar->query.at("sort").at("dir") == "asc");
    app::Workspace ranked;
    c->capture(ranked);
    QVERIFY(ranked.sort_key != "relevance");
    run("tag:\"Model 0\"");
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    auto* chip = win.findChild<QToolButton*>("token");
    QVERIFY(chip);
    chip->click();
    QTRY_VERIFY_WITH_TIMEOUT(edit->text().isEmpty() && ready(), 30000);
    auto save = [&](QString name) {
      input(name);
      action(win, "search.save")->trigger();
    };
    QProcess owner;
    owner.start(QCoreApplication::applicationFilePath(), {"--owner", lib});
    QVERIFY(owner.waitForReadyRead(30000));
    save("Locked");
    QTRY_VERIFY_WITH_TIMEOUT(win.findChild<QLabel*>("writeError")->text().contains("locked"), 10000);
    owner.write("\n");
    QVERIFY(owner.waitForFinished());
    save("Initial");
    QTRY_VERIFY_WITH_TIMEOUT(group("Saved searches")->childCount() == 1, 30000);
    auto selectSearch = [&] {
      auto* groupItem = group("Saved searches");
      tree->expandItem(groupItem);
      tree->setCurrentItem(groupItem->child(0));
    };
    selectSearch();
    auto* saved = tree->currentItem();
    auto pt = tree->visualItemRect(saved).center();
    emit tree->customContextMenuRequested(pt);
    auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(popup);
    QCOMPARE(entries(popup),
             QStringList({"Copy query", "---", "Rename", "---", "Update with current query", "---", "Delete"}));
    popup->hide();
    input("Renamed");
    action(win, "search.rename")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(group("Renamed"), 30000);
    selectSearch();
    run("format:stl");
    action(win, "search.set")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(action(win, "search.save")->isEnabled() && c->searchBar->navigationReady, 30000);
    run("");
    QTRY_VERIFY_WITH_TIMEOUT(group("Renamed"), 30000);
    tree->expandItem(group("Saved searches"));
    run("in:trash");
    click(group("Renamed"), Qt::ControlModifier);
    QCOMPARE(edit->text(), "in:trash");
    QVERIFY(win.findChild<QLabel*>("writeError")->text().contains("different scope or trash"));
    run("tag:other");
    click(group("Renamed"), Qt::ControlModifier);
    QCOMPARE(edit->text(), "tag:other format:stl");
    click(group("Renamed"));
    QCOMPARE(edit->text(), "format:stl");
    QTimer::singleShot(0, [] {
      auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      QVERIFY(box);
      box->button(QMessageBox::Yes)->click();
    });
    action(win, "search.remove")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!group("Renamed"), 30000);
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    QTRY_VERIFY_WITH_TIMEOUT(ready() && m->rowCount(), 30000);
    const auto collection = makeCollection(lib, m->row(0).id);
    QVERIFY(!collection.isEmpty());
    c->searchBar->refreshIndex();
    QTRY_VERIFY_WITH_TIMEOUT(c->searchBar->navigationReady, 30000);
    QCOMPARE(group("Collections")->childCount(), 1);
    QCOMPARE(group("Collections")->child(0)->text(0), "Favorites");
    tree->expandItem(group("Collections"));
    click(group("Collections")->child(0));
    QCOMPARE(edit->text(), "collection:" + collection);
    QTRY_VERIFY_WITH_TIMEOUT(ready() && m->rowCount() == 1, 30000);
    auto* category = group("Categories");
    QVERIFY(category && category->childCount());
    do {
      category = category->child(0);
    } while (category->childCount());
    c->searchBar->activate(category, false);
    const auto categoryText = edit->text();
    QVERIFY(categoryText.startsWith("category:"));
    for (const auto& text : QStringList{"tag:\"Model 0\"", "-format:obj", "format:stl OR format:obj",
                                        categoryText, "collection:" + collection}) {
      run(text);
      QTRY_VERIFY_WITH_TIMEOUT(!m->busy(), 30000);
      QProcess find;
      find.start(qEnvironmentVariable("AM_CLI_EXE"), {"find", lib, text, "--json"});
      QVERIFY(find.waitForFinished());
      QCOMPARE(find.exitCode(), 0);
      QStringList expected, actual;
      for (const auto& line : find.readAllStandardOutput().split('\n')) {
        auto row = QJsonDocument::fromJson(line).object();
        if (row.contains("asset_id")) expected << row["asset_id"].toString();
      }
      for (int i = 0; i < m->rowCount(); ++i) actual << m->row(i).id;
      qInfo() << "am find" << text << "page IDs:" << expected.size();
      QVERIFY(!expected.isEmpty());
      QCOMPARE(actual, expected);
    }
    run("(tag:a OR tag:b) -format:stl");
    QTimer::singleShot(0, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      grab(*dialog, "builder");
      dialog->accept();
    });
    action(win, "search.build")->trigger();
    QCOMPARE(edit->text(), "(tag:a OR tag:b) -format:stl");
    run("");
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    action(win, "theme.dark")->trigger();
    grab(win, "dark");
    c->setSize(288);
    win.resizeDocks({win.findChild<QDockWidget*>("navigation"), win.findChild<QDockWidget*>("details")},
                    {555, 555}, Qt::Horizontal);
    QTest::qWait(150);
    QVERIFY(c->cards->width() < 314);
    grab(win, "narrow");
    qInfo() << "Narrow" << c->width() << c->cards->width() << c->cards->viewport()->size() << c->cards->gridSize()
            << c->cards->visualRect(m->index(0, 0));
    QTRY_COMPARE(c->cards->horizontalScrollBar()->maximum(), 0);
    QVERIFY(background);
  }

  void gridBoundary() {
    QTemporaryDir dir(root + "/boundary-XXXXXX");
    MainWindow win(startup(dir.path()));
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    auto* c = win.findChild<Catalog*>();
    auto* list = c->cards;
    auto* m = c->model;
    qobject_cast<QStackedWidget*>(win.centralWidget())->setCurrentWidget(c);
    c->setSize(128);
    const int threshold = 4 * 154 + 2 + 2 * list->frameWidth();
    list->setFixedSize(threshold + 4, list->gridSize().height() * 2 + 20);
    auto populate = [&](int n) {
      m->beginResetModel();
      m->rows.resize(n);
      m->endResetModel();
      QTest::qWait(80);
    };
    populate(6);
    auto grid = list->gridSize();
    int changes = 0;
    for (int rows : {9, 6, 9, 6}) {
      populate(rows);
      if (list->gridSize() != grid) ++changes;
      grid = list->gridSize();
    }
    qInfo() << "Grid changes at fixed width:" << changes;
    QCOMPARE(changes, 0);
    list->setFixedWidth(185);
    c->setSize(288);
    QTRY_COMPARE(list->horizontalScrollBar()->maximum(), 0);
    QTRY_VERIFY(list->visualRect(m->index(0, 0)).width() <= list->viewport()->width());
    QVERIFY(list->visualRect(m->index(1, 0)).top() > list->visualRect(m->index(0, 0)).top());
    const auto width = c->width();
    c->setTable(true);
    QTRY_COMPARE(c->width(), width);
    c->setTable(false);
    QTRY_COMPARE(c->width(), width);
  }

  void settingsApply() {
    const auto shots = qEnvironmentVariable("AM_VIEWER_ROOT");
    QTemporaryDir dir(shots + "/apply-XXXXXX");
    QVERIFY(dir.isValid());
    auto options = startup(dir.path());
    MainWindow win(options);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    auto* catalog = win.findChild<Catalog*>();
    QVERIFY(win.settings().data.show_tooltips);
    auto* combo = catalog->findChild<QComboBox*>("thumbnailSize");
    auto* button = win.findChild<QToolButton*>("previewOptions");
    auto* panel = win.findChild<QDockWidget*>("details");
    QVERIFY(combo && button && panel);
    auto* menu = win.menuBar()->actions().at(0)->menu();
    QVERIFY(menu);
    QList<QWidget*> targets{button, combo, panel, menu, catalog->cards->viewport()};
    struct Probe : QObject {
      int received = 0;
      bool eventFilter(QObject*, QEvent* event) override {
        if (event->type() != QEvent::ToolTip) return false;
        ++received;
        return true;
      }
    } probe;
    const auto accessible = [&] {
      QStringList result;
      for (auto* target : targets) {
        auto* iface = QAccessible::queryAccessibleInterface(target);
        if (!iface) continue;
        result << iface->text(QAccessible::Name) << iface->text(QAccessible::Description);
      }
      return result;
    };
    const auto sendTips = [&] {
      probe.received = 0;
      for (auto* target : targets) {
        QHelpEvent event(QEvent::ToolTip, QPoint(1,1), target->mapToGlobal(QPoint(1,1)));
        QApplication::sendEvent(target, &event);
      }
      return probe.received;
    };
    for (auto* widget : targets) widget->installEventFilter(&probe);
    QCOMPARE(sendTips(), 4);  // The card viewport has its own application filter.
    const auto initial = accessible();
    QVERIFY(initial.size() >= 6 && !initial.join(QString()).isEmpty());
    QTimer::singleShot(0, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
      auto* pages = dialog->findChild<QListWidget*>();
      auto* global = dialog->findChild<QCheckBox*>("showTooltips");
      auto* local = dialog->findChild<QCheckBox*>("cardTooltips");
      auto* buttons = dialog->findChild<QDialogButtonBox*>();
      auto* apply = buttons->button(QDialogButtonBox::Apply);
      QVERIFY(global && local && apply && !apply->isEnabled());
      auto* retention = dialog->findChild<QSpinBox*>("jobHistoryDays");
      QVERIFY(retention && retention->value()==30);
      retention->setValue(0);
      QVERIFY(apply->isEnabled());
      QCOMPARE(retention->text(),"Keep all");
      apply->click();
      QCOMPARE(win.settings().data.job_history_days,0);
      QCOMPARE(local->text(), "Card tooltips");
      global->click();
      QVERIFY(!local->isEnabled() && local->isChecked() && apply->isEnabled());
      global->click();
      QVERIFY(local->isEnabled() && !apply->isEnabled());
      global->click();
      QVERIFY(dialog->grab().save(shots + "/appearance-disabled.png"));
      pages->setCurrentRow(1);
      auto* page = dialog->findChild<QStackedWidget*>()->currentWidget();
      auto* rowHeight = page->findChild<QComboBox*>();
      auto* small = page->findChild<QSpinBox*>();
      small->setValue(192);
      QVERIFY(!apply->isEnabled() && !buttons->button(QDialogButtonBox::Ok)->isEnabled());
      small->setValue(128);
      rowHeight->setCurrentIndex(1);
      QVERIFY(apply->isEnabled());
      QVERIFY(dialog->grab().save(shots + "/catalog-disabled.png"));
      apply->click();
      QVERIFY(dialog->isVisible() && !apply->isEnabled());
      QCOMPARE(catalog->rowHeight(), 64);
      QVERIFY(!win.settings().data.show_tooltips);
      QVERIFY(!action(win, "card.tooltips")->isEnabled());
      QCOMPARE(sendTips(), 0);
      QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
      const auto saved = readSettings(dir.path(), options.configDir).data;
      QVERIFY(!saved.show_tooltips && saved.last_layout && saved.last_layout->cards.tooltips);
      QCOMPARE(saved.last_layout->table_row_height, 64);
      QVERIFY(dialog->grab().save(shots + "/settings-applied.png"));
      rowHeight->setCurrentIndex(2);
      global->click();
      QVERIFY(apply->isEnabled());
      buttons->button(QDialogButtonBox::Cancel)->click();
    });
    action(win, "file.settings")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    QCOMPARE(accessible(), initial);
    QCOMPARE(sendTips(), 0);
    QCOMPARE(catalog->rowHeight(), 64);
    const auto saved = readSettings(dir.path(), options.configDir).data;
    QVERIFY(!saved.show_tooltips && saved.last_layout);
    QCOMPARE(saved.last_layout->table_row_height, 64);
    QTimer::singleShot(0, [] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
      auto* global = dialog->findChild<QCheckBox*>("showTooltips");
      QVERIFY(!global->isChecked());
      global->click();
      dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    });
    action(win, "file.settings")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    QVERIFY(readSettings(dir.path(), options.configDir).data.show_tooltips);
    QCOMPARE(sendTips(), 4);
    app::UserConfig legacy;
    legacy.show_tooltips = false;
    QVERIFY(app::parse_config(File::ui, "version=1\ntheme='system'\nworkspace='Default'\nlibrary_id=''\n", legacy));
    QVERIFY(legacy.show_tooltips);
  }

  void cardZones() {
    using Z = CardLayout;
    using M = AssetListModel;
    AssetRow row;
    row.health = "corrupt";
    row.incomplete = row.suggestions = row.trashed = true;
    row.title = QString(200, 'A');
    row.formats = "OBJ, PNG, STEP";
    row.bytes = "1024";
    row.files = 3;
    AssetDetails details;
    details.tags = "Wood\nFurniture " + QString(300, 'X');
    app::CardFields fields;
    fields.size = true;
    const auto font = QApplication::font();
    for (int edge : app::default_thumbnail_sizes) {
      const QRect cell(7, 15, edge + 26, edge + 32 + 4 * (QFontMetrics(font).height() + 3));
      Z zones(cell, font, row, fields, edge, true);
      QCOMPARE(zones.hit(zones.preview.center()).part, Z::None);
      QCOMPARE(zones.hit(zones.tags.center()).part, Z::None);
      QCOMPARE(zones.hit(cell.topLeft()).part, Z::None);
      const auto check = [&](QRect box, Z::Part part) {
        const auto hit = zones.hit(box.center());
        QCOMPARE(hit.part, part);
        QCOMPARE(hit.box, box);
        QVERIFY(!zones.tooltip(part, row, &details).isEmpty());
      };
      check(zones.info, Z::Info);
      check(zones.title, Z::Title);
      check(zones.count, Z::Count);
      check(zones.size, Z::Size);
      QCOMPARE(zones.tooltip(Z::Title, row, &details), row.title);
      auto brief = zones.tooltip(Z::Info, row, &details);
      QCOMPARE(brief.count('\n'), 5);
      QVERIFY(brief.contains("Wood Furniture") && !brief.contains(row.title));
      row.title = "Short";
      QVERIFY(zones.tooltip(Z::Title, row, &details).isEmpty());
      row.title = QString(200, 'A');
      QSet<Z::Part> found;
      for (auto& badge : zones.badges) {
        check(badge.box, badge.part);
        found.insert(badge.part);
        QVERIFY(!zones.info.intersects(badge.box) && !zones.count.intersects(badge.box));
        if (badge.part == Z::Format) QVERIFY(zones.tooltip(badge.part, row, nullptr).contains(row.formats));
      }
      for (auto part : {Z::Health, Z::Incomplete, Z::Suggestions, Z::Trash, Z::Format}) QVERIFY(found.contains(part));
      auto hidden = fields;
      hidden.title = hidden.formats = hidden.file_count = hidden.size = false;
      Z minimal(cell, font, row, hidden, edge, false);
      QVERIFY(minimal.title.isEmpty() && minimal.count.isEmpty() && minimal.size.isEmpty());
      QCOMPARE(minimal.badges.size(), 4);
    }
    const auto shots = qEnvironmentVariable("AM_VIEWER_ROOT");
    QTemporaryDir dir(shots + "/card-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow win(startup(dir.path()));
    win.resize(1280, 800);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    auto* c = win.findChild<Catalog*>();
    auto* m = c->model;
    auto* dock = win.findChild<QDockWidget*>("details");
    auto* viewport = c->cards->viewport();
    win.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(m->rowCount(), 4, 30000);
    dock->hide();
    c->setCardFields(fields);
    c->setSize(192);
    QTRY_VERIFY(m->cover(0));
    const auto idx = m->index(0, 0);
    auto& first = m->rows[0];
    first.health = "corrupt";
    first.incomplete = first.trashed = first.suggestions = true;
    first.title = "Long title for the wooden studio chair with an adjustable backrest";
    const auto role = idx.data(Qt::AccessibleTextRole);
    const auto tip = [&](QPoint point) {
      QTest::mouseMove(viewport, point);
      QHelpEvent event(QEvent::ToolTip, point, viewport->mapToGlobal(point));
      QApplication::sendEvent(viewport, &event);
    };
    QTRY_VERIFY(!c->cards->visualRect(idx).isEmpty());
    const Z z(c->cards->visualRect(idx), c->cards->font(), first, fields, 192, false);
    QTest::mouseMove(viewport, QPoint(1, 1));
    QApplication::processEvents();
    const auto plain = viewport->grab(z.info).toImage();
    QVERIFY(viewport->grab(z.card).save(shots + "/card-idle.png"));
    tip(z.info.center());
    QTRY_VERIFY(QToolTip::isVisible());
    QTRY_VERIFY(viewport->grab(z.info).toImage() != plain);
    // Sample inside the opaque disc, excluding the outline and the photograph.
    const auto icon = viewport->grab(z.info).toImage();
    double low = 1, high = 0;
    const auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v+.055)/1.055, 2.4); };
    for (int y = icon.height()/4; y < 3*icon.height()/4; ++y) {
      for (int x = icon.width()/4; x < 3*icon.width()/4; ++x) {
        const auto p = icon.pixelColor(x, y);
        const double l = .2126*linear(p.redF()) + .7152*linear(p.greenF()) + .0722*linear(p.blueF());
        high = std::max(l, high);
        low = std::min(l, low);
      }
    }
    QVERIFY((high+.05) / (low+.05) >= 3.);
    QTRY_VERIFY_WITH_TIMEOUT(m->details(0), 30000);
    QTRY_VERIFY(QToolTip::text().contains("Tags:") && !QToolTip::text().contains("Tags: …"));
    QVERIFY(QToolTip::text().contains("Long title") && QToolTip::text().contains("Wood"));
    QVERIFY(viewport->grab(z.card).save(shots + "/card-hover.png"));
    for (auto* widget : QApplication::topLevelWidgets())
      if (widget->windowType() == Qt::ToolTip && widget->isVisible())
        QVERIFY(widget->grab().save(shots + "/info-summary.png"));
    for (auto& badge : z.badges) {
      tip(badge.box.center());
      QCOMPARE(QToolTip::text(), z.tooltip(badge.part, first, nullptr));
    }
    tip(z.preview.center());
    QTRY_VERIFY(!QToolTip::isVisible());
    action(win, "card.tooltips")->trigger();
    tip(z.info.center());
    QVERIFY(!QToolTip::isVisible());
    QCOMPARE(idx.data(Qt::AccessibleTextRole), role);
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, z.info.center());
    QTRY_VERIFY(dock->isVisible());
    QCOMPARE(c->selection->currentIndex(), idx);
    QCOMPARE(c->selectionCount(), 1);
    QTest::mouseMove(viewport, QPoint(1,1));
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    QVERIFY(viewport->grab(c->cards->visualRect(idx)).save(shots + "/card-selected.png"));
    c->setTable(true);
    c->showThumbnails(true);
    for (int height : app::table_heights) {
      c->setRowHeight(height);
      for (int column : {M::Title, M::Size, M::Files, M::Thumbnail}) {
        const auto cell = m->index(0, column);
        const auto point = c->table->visualRect(cell).center();
        const auto hit = c->table->indexAt(point);
        QCOMPARE(hit, cell);
        const auto text = hit.data(Qt::ToolTipRole);
        if (column == M::Title) QVERIFY(text.toString().contains("Long title"));
        else if (column == M::Size) QVERIFY(text.toString().contains(first.bytes));
        else if (column == M::Files) QCOMPARE(text, hit.data(Qt::DisplayRole));
        else QVERIFY(!text.isValid());
      }
    }
    QVERIFY(m->headerData(M::Added, Qt::Horizontal, Qt::ToolTipRole).isValid());
    win.close();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
  }

  void stateFilter() {
    const auto shots = qEnvironmentVariable("AM_STATE_ROOT");
    QTemporaryDir dir(shots + "/filters-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    QVERIFY(setFixtureIndex(lib, "UPDATE assets SET health='warn' WHERE title='Chair 1'"));
    MainWindow w(startup(dir.path()));
    w.resize(1500, 850);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), 30000);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* bar = c->searchBar;
    auto* edit = bar->edit;
    auto* state = bar->findChild<QToolButton*>("facet_state");
    auto* more = bar->findChild<QToolButton*>("facetMore");
    QVERIFY(state && more && !bar->findChild<QToolButton*>("facet_health"));
    QCOMPARE(state->toolTip(), "Asset state: file health and pending review");
    auto* menu = state->menu();
    auto ready = [&] { return state->isEnabled() && !bar->counting && !c->model->busy(); };
    auto entry = [&](QString label) -> QAction* {
      for (auto* a : menu->actions()) if (a->text().contains(label)) return a;
      return nullptr;
    };
    auto chip = [&](QString label) {
      for (auto* b : bar->findChildren<QToolButton*>("token"))
        if (b->isVisible() && b->text().startsWith(label)) return true;
      return false;
    };
    QTRY_VERIFY_WITH_TIMEOUT(ready() && c->model->rowCount() == 4 && entry("Needs review"), 30000);
    QVERIFY(state->isVisible() && state->x() > bar->findChild<QToolButton*>("facet_source")->x());
    QCOMPARE(menu->actions().first()->text(), "Files");
    QVERIFY(entry("Warning") && entry("Corrupt") && entry("OK") && !entry("Missing"));
    QCOMPARE(menu->actions().at(menu->actions().size() - 2)->text(), "Review");
    QCOMPARE(entry("Needs review")->text().simplified(), "Review · Needs review 1");
    state->setFocus();
    QTimer::singleShot(0, menu, [&] {
      auto guard = qScopeGuard([&] { menu->close(); });
      QVERIFY(menu->isVisible());
      auto* accessible = QAccessible::queryAccessibleInterface(menu);
      QVERIFY(accessible);
      auto* item = accessible->child(accessible->childCount() - 1);
      QVERIFY(item && item->role() == QAccessible::MenuItem);
      QCOMPARE(item->text(QAccessible::Name).simplified(), "Review · Needs review 1");
      QVERIFY(accessible->child(1)->text(QAccessible::Name).startsWith("Files"));
      QVERIFY(menu->grab().save(shots + "/state-menu.png"));
      for (int i = 0; i < menu->actions().size() && menu->activeAction() != entry("Needs review"); ++i)
        QTest::keyClick(menu, Qt::Key_Down);
      QCOMPARE(menu->activeAction(), entry("Needs review"));
      QTest::keyClick(menu, Qt::Key_Return);
    });
    QTest::keyClick(state, Qt::Key_Space);
    QTRY_VERIFY_WITH_TIMEOUT(ready() && edit->text() == "review:pending" && c->model->rowCount() == 1, 30000);
    QVERIFY(chip("Needs review") && entry("OK") && !entry("Warning"));
    QTRY_VERIFY_WITH_TIMEOUT(bar->navigationReady && c->model->cover(0), 30000);
    QVERIFY(w.grab().save(shots + "/state-filter.png"));
    entry("Needs review")->trigger();
    QVERIFY(chip(QStringLiteral("− Needs review")));  // Without returning to the event loop.
    QTRY_VERIFY_WITH_TIMEOUT(ready() && edit->text() == "-review:pending" && c->model->rowCount() == 3, 30000);
    entry("Needs review")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(ready() && edit->text().isEmpty() && entry("Warning"), 30000);
    entry("Warning")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(ready() && chip("Warning") && c->model->rowCount() == 1, 30000);
    QVERIFY(!entry("Needs review")->isEnabled());
    entry("OK")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(ready() && edit->text().contains(" OR ") && c->model->rowCount() == 3, 30000);
    entry("Needs review")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(ready() && chip("Needs review") && c->model->rowCount() == 1, 30000);
    edit->setText("health:warn review:pending");
    QTest::keyClick(edit, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(ready() && !c->model->rowCount(), 30000);
    QCOMPARE(w.findChild<QLabel*>("emptyCatalog")->text(), "No assets match the current filters.");
    QVERIFY(entry("Needs review")->isEnabled() && entry("Needs review")->text().endsWith('0'));
    entry("Needs review")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(ready() && edit->text() == "health:warn -review:pending", 30000);
    entry("Needs review")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(ready() && edit->text() == "health:warn", 30000);
    bar->setFixedWidth(240);
    QTRY_VERIFY(more->isVisible() && !state->isVisible());
    QCOMPARE(submenu(more->menu(), "State"), menu);
    QVERIFY(!submenu(more->menu(), "Health"));
    edit->clear();
    edit->setFocus();
    QTest::keyClicks(edit, "revi");
    auto* completion = bar->findChild<QCompleter*>();
    QVERIFY(completion);
    auto choice = [&] { return completion->completionModel()->index(0, 0).data().toString(); };
    QCOMPARE(choice(), "review:");
    QTest::keyClicks(edit, "ew:p");
    QCOMPARE(choice(), "review:pending");
    completion->popup()->hide();
    edit->setText("");
    QTest::keyClick(edit, Qt::Key_Return);
    QTimer::singleShot(0, &w, [] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto guard = qScopeGuard([dialog] { dialog->reject(); });
      dialog->findChild<QComboBox*>("conditionField")->setCurrentText("review");
      QCOMPARE(dialog->findChild<QLineEdit*>("conditionValue")->text(), "pending");
      for (auto* b : dialog->findChildren<QPushButton*>()) if (b->text() == "Add condition") b->click();
      dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
      guard.dismiss();
    });
    bar->execute("search.build");
    QCOMPARE(edit->text(), "review:pending");
  }

  void stateReview() {
    QTemporaryDir dir(qEnvironmentVariable("AM_STATE_ROOT") + "/review-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    QVERIFY(setFixtureIndex(lib, R"sql(UPDATE assets SET health='ok',stream_damage=0;
      INSERT INTO suggestions
      (asset_id,owner_scope,owner_id,target_json,value_json,handler,handler_version,basis,confidence,
       content_key,candidate_key,basis_key,created_at)
      SELECT a.asset_id,'asset',a.asset_id,s.target_json,s.value_json,s.handler,s.handler_version,s.basis,
             s.confidence,s.content_key,a.asset_id,s.basis_key,s.created_at
      FROM assets a JOIN suggestions s ON s.id=1 WHERE a.health='ok' AND a.asset_id<>s.asset_id)sql"));
    MainWindow w(startup(dir.path()));
    w.resize(1400, 920);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), 30000);
    manualMode(w);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* bar = c->searchBar;
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), 30000);
    auto* state = bar->findChild<QToolButton*>("facet_state");
    auto counted = [&](int n) {
      return state->isEnabled() && !bar->counting && !state->menu()->isEmpty() &&
             state->menu()->actions().last()->text().endsWith(QString::number(n)) &&
             !c->model->busy() && c->model->rowCount() == n && c->model->total() == n;
    };
    bar->edit->setText("review:pending");
    QTest::keyClick(bar->edit, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(counted(4), 30000);
    const auto first = c->model->row(0).id, second = c->model->row(1).id;
    const auto third = c->model->row(2).id, last = c->model->row(3).id;
    auto button = [&](const char* name) { return w.findChild<QPushButton*>(name); };
    auto selected = [&](const QString& id) {
      return c->selectedAsset() == id && c->inspector->editedAsset() == id &&
             button("dismissSuggestion") && button("dismissSuggestion")->isEnabled();
    };
    chooseRow(c, 1);
    QTRY_VERIFY_WITH_TIMEOUT(selected(second) && button("confirmSuggestion"), 30000);
    button("confirmSuggestion")->click();
    QTRY_VERIFY_WITH_TIMEOUT(drafts->changeCount(second) && action(w, "edit.write")->isEnabled(), 30000);
    QTRY_VERIFY_WITH_TIMEOUT(counted(4), 30000);
    action(w, "edit.write")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(counted(3) && selected(third) && !drafts->hasChanges(), 30000);
    button("dismissSuggestion")->click();
    QTRY_VERIFY_WITH_TIMEOUT(counted(2) && selected(last) && !drafts->hasChanges(), 30000);
    editTitle(w, "Keep this draft");
    QTRY_VERIFY_WITH_TIMEOUT(drafts->changeCount(last) && selected(last), 30000);
    button("dismissSuggestion")->click();
    QTRY_VERIFY_WITH_TIMEOUT(counted(1) && selected(first), 30000);
    QTRY_VERIFY_WITH_TIMEOUT(drafts->summary(last).contains("Keep this draft"), 30000);
    drafts->discard(last);
    button("dismissSuggestion")->click();
    QTRY_VERIFY_WITH_TIMEOUT(counted(0) && !drafts->hasChanges(), 30000);
    QCOMPARE(w.findChild<QLabel*>("emptyCatalog")->text(), "Nothing needs review.");
    QVERIFY(state->menu()->actions().last()->isEnabled());
  }

  void reviewSuggestions() {
    QTemporaryDir dir(bulkShots() + "/review-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES"), false, true));
    MainWindow w(startup(dir.path()));
    w.resize(1240, 940);
    w.show();
    QTRY_VERIFY(w.ready());
    manualMode(w);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), 30000);
    int row = 0;
    while (row < 4 && !c->model->row(row).suggestions) ++row;
    QVERIFY(row < 4);
    const auto id = c->model->row(row).id;
    chooseRow(c, row);
    auto buttons = [&](const char* name) { return w.findChildren<QPushButton*>(name); };
    QTRY_COMPARE_WITH_TIMEOUT(buttons("dismissSuggestion").size(), 5, 30000);
    QCOMPARE(buttons("confirmSuggestion").size(), 3);
    QCOMPARE(buttons("rejectSuggestion").size(), 3);
    QVERIFY(buttons("dismissSuggestion").at(3)->toolTip().contains("unit"));
    QVERIFY(buttons("dismissSuggestion").at(4)->toolTip().contains("dismissed"));
    auto* confirm = buttons("confirmSuggestion").at(1);
    auto* accessible = QAccessible::queryAccessibleInterface(confirm);
    QVERIFY(accessible && accessible->role() == QAccessible::Button);
    QCOMPARE(accessible->text(QAccessible::Name), "Confirm");
    confirm->setFocus();
    QTest::keyClick(confirm, Qt::Key_Space);
    QTRY_VERIFY(c->inspector->heading->text().contains("Suggested chair"));
    draftShot(w, bulkShots() + "/suggestions.png");
    buttons("rejectSuggestion").at(1)->click();
    QTRY_VERIFY(!c->inspector->heading->text().contains("Suggested chair"));
    QVERIFY(drafts->summary(id).contains("Record rejection"));
    if (!storageWritable(lib)) return;
    buttons("dismissSuggestion").at(1)->click();
    QTRY_COMPARE_WITH_TIMEOUT(buttons("dismissSuggestion").size(), 4, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    buttons("confirmAll").first()->click();
    QTRY_VERIFY(drafts->summary(id).contains("Handmade"));
    QVERIFY(drafts->summary(id).contains("Proposed description"));
    buttons("rejectSuggestion").last()->click();
    action(w, "edit.write")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    QTRY_COMPARE_WITH_TIMEOUT(buttons("dismissSuggestion").size(), 2, 30000);
    QVERIFY(buttons("confirmSuggestion").empty());
    buttons("dismissAll").first()->click();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges() && buttons("dismissSuggestion").empty(), 30000);
    auto session = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto doc = session->details(id.toStdString());
    QVERIFY(doc);
    QVERIFY(doc->at("suggestions").empty());
    auto m = doc->at("asset").at("metadata");
    QVERIFY(m.at("tags").back() == "Handmade");
    QVERIFY(m.at("claims").back().at("relation") == "rejected");
  }

  void editFields() {
    QTemporaryDir dir(root + "/fields-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable() && !drafts->definitions.empty(), 30000);
    const auto custom = QString::fromStdString(drafts->definitions.at(0).at("id").get<std::string>());
    const auto values = [](QComboBox* box) {
      QStringList ids;
      for (int i = 0; i < box->count(); ++i) ids << box->itemData(i).toString();
      return ids;
    };
    chooseRow(c, 0);
    QTRY_VERIFY_WITH_TIMEOUT(action(w, "asset.edit_details")->isEnabled(), 30000);
    action(w, "asset.edit_details")->trigger();
    auto* editor = w.findChild<QWidget*>("detailsWindow");
    QVERIFY(editor && !editor->findChild<QComboBox*>("editField"));
    QVERIFY(editor->findChild<QLineEdit*>("link-0") && editor->findChild<QLineEdit*>("rel-0"));
    QVERIFY(editor->findChild<QDateEdit*>("inline-dates.published"));
    QVERIFY(editor->findChild<QLineEdit*>("field-" + custom) ||
            editor->findChild<QPushButton*>("addValue-field-" + custom));
    const auto first = c->model->row(0).id;
    auto reader = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(reader);
    auto original = reader->details(first.toStdString());
    QVERIFY(original);
    const auto replace = [&w](bool bulk) {
      QTimer::singleShot(0, &w, [&w, bulk] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        auto guard = qScopeGuard([dialog] { dialog->reject(); });
        auto* form = qobject_cast<QFormLayout*>(dialog->layout());
        QVERIFY(form);
        auto* field = dialog->findChild<QComboBox*>("editField");
        field->setCurrentIndex(field->findData("tags"));
        auto* ops = dialog->findChild<QComboBox*>("editAction");
        auto* from = dialog->findChild<QLineEdit*>("editValue");
        auto* to = dialog->findChild<QLineEdit*>("replacement");
        QCOMPARE(qobject_cast<QLabel*>(form->labelForField(from))->text(), "&Value");
        ops->setCurrentIndex(ops->findData("replace_item"));
        form->activate();
        QCOMPARE(qobject_cast<QLabel*>(form->labelForField(from))->text(), "&Replace");
        QCOMPARE(qobject_cast<QLabel*>(form->labelForField(to))->text(), "&With");
        QVERIFY(from->isVisible() && to->isVisible() && from->y() < to->y());
        from->setText("Wood");
        from->setFocus();
        QTest::keyClick(from, Qt::Key_Tab);
        QCOMPARE(dialog->focusWidget(), to);
        to->setText("Timber");
        if (bulk) QTimer::singleShot(0, &w, [] {
          auto* message = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
          QVERIFY(message);
          message->button(QMessageBox::Ok)->click();
        });
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        QCOMPARE(dialog->result(), QDialog::Accepted);
        guard.dismiss();
      });
    };
    if (storageWritable(lib)) {
      auto* tags = editor->findChild<QLineEdit*>("tagInput");
      QVERIFY(tags && tags->isEnabled());
      auto* chips = editor->findChild<QWidget*>("tagChips");
      QVERIFY(chips);
      for (auto* remove : chips->findChildren<QPushButton*>("chipAction"))
        if (remove->accessibleName() == "Remove Wood") remove->click();
      bool removed = false;
      for (auto* chip : chips->findChildren<QLabel*>())
        if (chip->text() == "Wood" && chip->font().strikeOut()) removed = true;
      QVERIFY(removed);
      tags->setText("Timber");
      QTest::keyClick(tags, Qt::Key_Return);
      QVERIFY(editor->close());
      auto changed = drafts->overlay(*original).at("asset").at("metadata").at("tags");
      QVERIFY(std::find(changed.begin(), changed.end(), "Timber") != changed.end());
      QVERIFY(std::find(changed.begin(), changed.end(), "Wood") == changed.end());
    } else {
      // Unverified storage, as in Linux test folders: visible but disabled.
      QTRY_VERIFY_WITH_TIMEOUT(!editor->findChild<QLineEdit*>("tagInput")->isEnabled(), 30000);
      QCOMPARE(editor->findChild<QLabel*>("editorReason")->text(), "The library is read-only.");
      QVERIFY(editor->close());
    }
    drafts->discard(first);
    chooseRow(c, 1, true);
    QVERIFY(action(w, "asset.bulk")->isEnabled());
    QTimer::singleShot(0, &w, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto guard = qScopeGuard([dialog] { dialog->reject(); });
      auto* fields = dialog->findChild<QComboBox*>("editField");
      auto* ops = dialog->findChild<QComboBox*>("editAction");
      QCOMPARE(values(fields), QStringList({"tags", "categories", "authors", "license", "links", "suggestion", custom}));
      for (const auto& key : values(fields)) {
        fields->setCurrentIndex(fields->findData(key));
        if (key == "tags" || key == "categories") {
          QCOMPARE(values(ops), QStringList({"add", "remove", "replace_item", "replace"}));
        } else if (key == "links" || key == "authors") {
          QCOMPARE(values(ops), QStringList({"add", "remove"}));
        } else if (key == "suggestion") {
          QCOMPARE(values(ops), QStringList({"confirm", "dismiss", "reject"}));
        } else {
          QCOMPARE(values(ops), QStringList({"set", "clear"}));
        }
      }
    });
    action(w, "asset.bulk")->trigger();
    app::WindowBulk request;
    request.ids = {first.toStdString(), c->model->row(1).id.toStdString()};
    replace(true);
    QVERIFY(c->inspector->editBulk(request));
    QCOMPARE(request.action, "tag.replace");
    QVERIFY(request.args.at("value") == "Wood" && request.args.at("to") == "Timber");
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
  }

  void bulkSelection() {
    QTemporaryDir dir(bulkShots() + "/selection-XXXXXX");
    auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    QSemaphore proceed;
    auto options = startup(dir.path());
    std::atomic_bool pause = true;
    options.beforeBulk = [&](size_t n, std::stop_token stop) {
      if (n != 1 || !pause.exchange(false)) return;
      std::stop_callback wake(stop, [&] { proceed.release(); });
      proceed.acquire();
    };
    MainWindow w(options);
    auto release = qScopeGuard([&] { proceed.release(); });
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* bulk = w.findChild<BulkController*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), 30000);
    chooseRow(c, 0);
    QVERIFY(!action(w, "asset.bulk")->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"), 30000);
    auto first = c->model->row(0).id;
    editTitle(w, "Write before bulk");
    chooseRow(c, 1, true);
    QTRY_VERIFY_WITH_TIMEOUT(action(w, "asset.bulk")->isEnabled(), 30000);
    QCOMPARE(action(w, "asset.bulk")->text(), "Edit 2 Assets…");
    QVERIFY(!action(w, "asset.edit_details")->isEnabled());
    QVERIFY(!action(w, "asset.set_cover")->isEnabled());
    QVERIFY(action(w, "asset.copy_id")->isEnabled());
    editSelection(w, "tags", "add", "Workshop");
    auto* status = w.findChild<QLabel*>("bulkStatus");
    QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("2 of 2"), 30000);
    auto* progress = w.findChild<QDialog*>("bulkProgress");
    QVERIFY(progress->isVisible() && !progress->isModal());
    QVERIFY(progress->grab().save(bulkShots() + "/progress.png"));
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && !c->traversing(), 30000);
    chooseRow(c, 3);
    auto other = c->model->row(3).id;
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"), 30000);
    auto* updates = w.observeJobs();
    QVERIFY(updates);
    bool snapshotSeen = false;
    std::vector<am::contracts::JobState> states, finished;
    connect(updates, &JobUpdates::snapshot, &w, [&](const auto& records) {
      QCOMPARE(QThread::currentThread(), w.thread());
      QVERIFY(!snapshotSeen);
      QCOMPARE(records.size(), 1u);
      QVERIFY(records.front().state == am::contracts::JobState::running);
      snapshotSeen = true;
    });
    connect(updates, &JobUpdates::jobEvent, &w, [&](const auto& event) {
      QCOMPARE(QThread::currentThread(), w.thread());
      QVERIFY(snapshotSeen);
      QVERIFY(event.kind != am::jobs::EventKind::started);
      if (event.kind == am::jobs::EventKind::state_changed) states.push_back(event.job.state);
      if (event.kind == am::jobs::EventKind::finished) finished.push_back(event.job.state);
    });
    QTRY_VERIFY_WITH_TIMEOUT(snapshotSeen, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!action(w, "search.save")->isEnabled(), 30000);
    const auto blocked = status->text().section(QStringLiteral(" · "), -1);
    QVERIFY(!blocked.isEmpty() && other != blocked);
    auto original = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(original);
    auto entry = original->details(blocked.toStdString());
    QVERIFY(entry);
    QVERIFY(drafts->add(*entry, {"meta", "set", {}, {{"field","title"},{"value","After cancellation"}}, {}, {}}).isEmpty());
    drafts->leave(blocked);
    QTRY_VERIFY_WITH_TIMEOUT(drafts->summary(blocked).contains("Waiting for bulk edit"), 30000);
    // The first committed asset makes the catalog reread its page. Until then F2 has no row to edit.
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && !c->traversing() && w.findChild<QWidget*>("edit-title"), 30000);
    editTitle(w, "Written during job");
    QTRY_VERIFY_WITH_TIMEOUT(drafts->changeCount(other) != 0, 30000);
    chooseRow(c, 2);
    QTRY_VERIFY_WITH_TIMEOUT(drafts->changeCount(other) == 0 && !drafts->saving(), 30000);
    QVERIFY(bulk->busy());
    QVERIFY(drafts->summary(blocked).contains("Waiting for bulk edit"));
    auto during = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(during);
    auto committed = during->details(other.toStdString());
    QVERIFY(committed && committed->at("asset").at("metadata").at("title") == "Written during job");
    std::optional<QString> saved;
    QVERIFY(bulk->editLibrary({"tag","dict-set","oak",{{"display","Oak"}}, {}, {}},
                              [&](QString error) { saved = error; }));
    QTRY_VERIFY_WITH_TIMEOUT(saved.has_value(), 30000);
    QVERIFY2(saved->isEmpty(), qPrintable(*saved));
    QVERIFY(bulk->busy());
    w.findChild<QPushButton*>("bulkCancel")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy() && !drafts->hasChanges(), 30000);
    // Cancel stops the run at a checkpoint, then cancels the queued remainder.
    const std::vector expected{am::contracts::JobState::queued, am::contracts::JobState::cancelled};
    QTRY_VERIFY_WITH_TIMEOUT(finished == expected, 30000);
    QVERIFY(states == expected);
    delete updates;
    QVERIFY2(status->text().contains("Cancelled"), qPrintable(status->text()));
    QVERIFY2(status->text().contains("1 remaining"), qPrintable(status->text()));
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && !c->traversing(), 30000);
    auto session = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto a = session->details(first.toStdString());
    QVERIFY(a);
    QVERIFY(a->at("asset").at("metadata").at("title") == "Write before bulk");
    QVERIFY(a->at("asset").at("metadata").at("tags").back() == "Workshop");
    auto b = session->details(other.toStdString());
    QVERIFY(b);
    QVERIFY(b->at("asset").at("metadata").at("title") == "Written during job");
    auto resumed = session->details(blocked.toStdString());
    QVERIFY(resumed && resumed->at("asset").at("metadata").at("title") == "After cancellation");
    c->selectEverything();
    editSelection(w, "license", "clear", {});
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), 30000);
    QVERIFY(w.findChild<QLabel*>("bulkSummary")->text().contains("Changed 4"));

    // Two partial tags plus one new tag affect four distinct owners.
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && !c->traversing(), 30000);
    c->selectEverything();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("addMissing") &&
                             w.findChild<QPushButton*>("addMissing")->isEnabled(), 30000);
    auto* editor = w.findChild<QWidget*>("mixedEditor");
    QVERIFY(editor);
    const auto labels = editor->findChildren<QLabel*>();
    QVERIFY(std::ranges::any_of(labels, [](QLabel* l) { return l->text().contains("Mixed (2 values)"); }));
    QVERIFY(std::ranges::any_of(labels, [](QLabel* l) { return l->text().contains("Furniture / Seats 4/4"); }));
    auto* review = editor->findChild<QPushButton*>("reviewChanges");
    QVERIFY(!review->isEnabled());
    for (auto* add : editor->findChildren<QPushButton*>("addMissing"))
      if (add->text().startsWith("Brown ") || add->text().startsWith("Oak ")) add->click();
    auto* total = editor->findChild<QLabel*>("selectionChanges");
    QCOMPARE(total->text(), "4 of 4 will change");
    auto* input = editor->findChild<QLineEdit*>("tagInput");
    input->setText("Indoor");
    QTest::keyClick(input, Qt::Key_Return);
    QCOMPARE(total->text(), "4 of 4 will change");
    auto* license = editor->findChild<QLineEdit*>("bulk-license");
    license->setText("Office");
    editor->findChild<QPushButton*>("licenseSet")->click();
    QCOMPARE(total->text(), "Up to 4 of 4 will change");
    const auto before = snapshot(lib + "/assets");
    review->click();
    auto* plan = w.findChild<QDialog*>("bulkPlan");
    QVERIFY(plan);
    QTRY_VERIFY_WITH_TIMEOUT(plan->findChild<QPushButton*>("startBulk")->isEnabled(), 30000);
    QVERIFY(plan->findChild<QLabel*>("planTotals")->text().contains("4 of 4 will change"));
    QCOMPARE(plan->findChild<QListWidget*>()->count(), 4);
    for (int i = 0; i < 4; ++i) {
      auto fields = plan->findChild<QListWidget*>()->item(i)->text();
      QVERIFY(fields.contains("tags") && fields.contains("license"));
    }
    plan->reject();
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy() && !w.findChild<QDialog*>("bulkPlan"), 30000);
    QCOMPARE(snapshot(lib + "/assets"), before);
    QVERIFY(review->isEnabled());
    review->click();
    auto* start = w.findChild<QPushButton*>("startBulk");
    QVERIFY(start);
    QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), 30000);
    start->click();
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), 60000);
    // The summary keeps its previous text when the job reports an error.
    QVERIFY2(status->text().contains("Finished"), qPrintable(status->text()));
    QVERIFY(w.findChild<QLabel*>("bulkSummary")->text().contains("Changed 4"));
    auto after = session->details(first.toStdString());
    QVERIFY(after);
    const auto& metadata = after->at("asset").at("metadata");
    QVERIFY(metadata.at("license").at("name") == "Office");
    const auto& tags = metadata.at("tags");
    for (auto tag : {"Oak", "Brown", "Indoor"})
      QVERIFY2(std::find(tags.begin(), tags.end(), tag) != tags.end(), (tag + (" is missing in " + tags.dump())).c_str());
  }

  void bulkDrafts() {
    QTemporaryDir dir(bulkShots() + "/drafts-XXXXXX");
    auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY(w.ready());
    manualMode(w);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* bulk = w.findChild<BulkController*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), 30000);
    chooseRow(c, 0);
    const auto id = c->model->row(0).id;
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"), 30000);
    editTitle(w, "Mine");
    chooseRow(c, 1);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"), 30000);
    editTitle(w, "Second chair");
    chooseRow(c, 0, true);
    editSelection(w, "tags", "add", "Set", "Cancel");
    QVERIFY(!bulk->busy() && drafts->hasChanges());
    QVERIFY(supportTitle(lib, id));
    QTRY_VERIFY_WITH_TIMEOUT(action(w, "asset.bulk")->isEnabled(), 30000);
    editSelection(w, "tags", "add", "Set", "Write and continue");
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), 30000);
    auto summary = w.findChild<QLabel*>("bulkSummary")->text();
    QVERIFY2(summary.contains("Changed 1") && summary.contains("Skipped 1"), qPrintable(summary));
    auto* list = w.findChild<QListWidget*>("bulkFailures");
    QCOMPARE(list->count(), 1);
    QVERIFY(list->item(0)->text().contains("unwritten changes"));
    QVERIFY(w.findChild<QDialog*>("bulkProgress")->grab().save(bulkShots() + "/results.png"));
    w.findChild<QPushButton*>("selectFailures")->click();
    QTRY_VERIFY_WITH_TIMEOUT(c->selectionCount() == 1 && !c->traversing(), 30000);
    QCOMPARE(c->model->row(c->selection->currentIndex().row()).id, id);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("draftRetry"), 30000);
    drafts->discard(id);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
  }

  void emptyStates() {
    const auto shots = qEnvironmentVariable("AM_SELECTION_SHOTS");
    QTemporaryDir dir(shots + "/empty-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow w(startup(dir.path()));
    w.resize(1180, 760);
    w.show();
    QTRY_VERIFY(w.ready());
    auto* c = w.findChild<Catalog*>();
    auto* open = w.findChild<QToolButton*>("openLibrary");
    QCOMPARE(w.findChild<QLabel*>("catalog")->text(), "Open a library to start.");
    QVERIFY(open && open->isVisible() && open->defaultAction() == action(w, "file.open"));
    const auto prompts = [&] {
      for (const auto* name : {"preview", "details", "files"}) {
        auto* host = w.findChild<QDockWidget*>(name);
        const auto hint = QString("Select an asset to see its %1.").arg(name);
        QCOMPARE(host->accessibleDescription(), hint + " Press F1 for help.");
        auto* button = host->findChild<QPushButton*>("panelHelp");
        QVERIFY(button && button->isVisible());
        QCOMPARE(button->text(), "Press F1 for help.");
        const auto palette = button->palette();
        QVERIFY(contrastRatio(palette.window().color(), palette.windowText().color()) >= 4.5);
        QVERIFY(contrastRatio(palette.window().color(), palette.buttonText().color()) >= 4.5);
        auto* label = button->parentWidget()->findChild<QLabel*>();
        QVERIFY(label && label->isVisible() && label->alignment() == Qt::AlignCenter);
        QCOMPARE(label->text(), hint);
      }
    };
    for (const auto* theme : {"theme.dark", "theme.light"}) {
      action(w, theme)->trigger();
      QTRY_VERIFY(w.ready());
      prompts();
      QVERIFY(w.grab().save(shots + "/" + theme + ".png"));
    }
    auto* helpButton = w.findChild<QDockWidget*>("preview")->findChild<QPushButton*>("panelHelp");
    helpButton->click();
    auto* help = w.findChild<HelpWindow*>();
    QVERIFY(help && help->isVisible());
    QTRY_COMPARE(help->location(), "gui/preview.md#preview");
    help->close();
    QTimer::singleShot(0, &w, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      dialog->findChild<QLineEdit*>()->setText(lib);
      dialog->accept();
    });
    open->click();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
    QVERIFY(!open->isVisible());
    prompts();
    chooseRow(c, 0);
    for (const auto* name : {"preview", "details", "files"}) {
      auto* host = w.findChild<QDockWidget*>(name);
      QVERIFY(host->accessibleDescription().isEmpty());
      QVERIFY(!host->findChild<QPushButton*>("panelHelp")->isVisible());
    }
    auto* edit = c->searchBar->edit;
    edit->setText("tag:unmatched");
    QTest::keyClick(edit, Qt::Key_Return);
    auto* clear = c->findChild<QPushButton*>("clearFilters");
    QTRY_VERIFY_WITH_TIMEOUT(clear->isVisible(), 30000);
    QCOMPARE(clear->text(), "Clear Filters");
    QCOMPARE(c->findChild<QLabel*>("emptyCatalog")->text(), "No assets match the current filters.");
    prompts();
    QVERIFY(w.grab().save(shots + "/filtered.png"));
    clear->setFocus();
    QTest::keyClick(clear, Qt::Key_Space);
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
    QVERIFY(edit->text().isEmpty() && !clear->isVisible());
    QCOMPARE(c->selectionCount(), 0);
    auto* libraryName = w.findChild<QLabel*>("libraryName");
    const auto name = libraryName->text();
    QVERIFY(libraryName->isVisible() && !name.isEmpty());
    edit->setText("in:trash tag:unmatched");
    QTest::keyClick(edit, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(clear->isVisible(), 30000);
    QCOMPARE(c->findChild<QLabel*>("emptyCatalog")->text(), "No assets match the current filters.");
    QTRY_COMPARE_WITH_TIMEOUT(c->status->text(), "Trash · 0 assets", 30000);
    QVERIFY(!libraryName->isVisible());
    clear->click();
    QTRY_COMPARE_WITH_TIMEOUT(c->findChild<QLabel*>("emptyCatalog")->text(), "Trash is empty.", 30000);
    QVERIFY(!clear->isVisible());
    QTRY_COMPARE_WITH_TIMEOUT(c->status->text(), "Trash · 0 assets", 30000);
    c->searchBar->showScope(false);
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
    QTRY_COMPARE_WITH_TIMEOUT(c->status->text(), "4 assets", 30000);
    QVERIFY(libraryName->isVisible());
    QCOMPARE(libraryName->text(), name);
  }

  void selectionRestore() {
    QTemporaryDir dir(root + "/restore-XXXXXX");
    const auto first = dir.filePath("first"), other = dir.filePath("other");
    for (const auto& lib : {first, other}) QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    auto options = startup(dir.path());
    const auto ui = options.configDir + "/ui.toml";
    QString id, title;
    {
      MainWindow w(options);
      w.show();
      QTRY_VERIFY(w.ready());
      w.openLibrary(first);
      auto* c = w.findChild<Catalog*>();
      QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->model->rowCount() == 4, 30000);
      QCOMPARE(c->selectionCount(), 0);
      const auto original = read(ui);
      chooseRow(c, 3);
      id = c->model->row(3).id;
      title = c->model->row(3).title;
      QCOMPARE(read(ui), original);
      QVERIFY(w.close());
    }
    const auto saved = read(ui);
    QVERIFY(saved.contains(id.toUtf8()));
    {
      options.safe = true;
      MainWindow w(options);
      w.showOnStartup();
      auto* c = w.findChild<Catalog*>();
      QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
      QCOMPARE(c->selectionCount(), 0);
      QVERIFY(w.close());
      options.safe = false;
    }
    QCOMPARE(read(ui), saved);
    auto session = app::CatalogSession::open(first.toStdU16String());
    QVERIFY(session);
    auto before = session->details(id.toStdString());
    QVERIFY(before);
    {
      MainWindow w(options);
      auto* c = w.findChild<Catalog*>();
      auto* pane = c->inspector;
      QSignalSpy image(pane, &Inspector::imageReady);
      w.showOnStartup();
      QTRY_VERIFY_WITH_TIMEOUT(!image.isEmpty() && image.last().at(0).toBool(), 30000);
      QCOMPARE(c->selectionCount(), 1);
      QCOMPARE(c->selectedAsset(), id);
      QCOMPARE(pane->heading->text(), title);
      QCOMPARE(pane->files->topLevelItemCount(), 4);
      QCOMPARE(c->selection->currentIndex().row(), 3);
      QTRY_VERIFY(c->cards->viewport()->rect().intersects(c->cards->visualRect(c->selection->currentIndex())));
      QVERIFY(w.grab().save(qEnvironmentVariable("AM_SELECTION_SHOTS") + "/restored.png"));
      chooseRow(c, 1);
      const auto next = c->model->row(1).id;
      QVERIFY(!w.findChild<DraftQueue*>()->hasChanges());
      w.openLibrary(other);
      QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->model->rowCount() == 4, 30000);
      QCOMPARE(c->selectionCount(), 0);
      chooseRow(c, 2);
      const auto otherId = c->model->row(2).id;
      w.openLibrary(first);
      QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->selectionCount() == 1, 30000);
      QCOMPARE(c->selectedAsset(), next);
      chooseRow(c, 3);
      w.openLibrary(other);
      QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->selectionCount() == 1, 30000);
      QCOMPARE(c->selectedAsset(), otherId);
      w.openLibrary(first);
      QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->selectionCount() == 1, 30000);
      QCOMPARE(c->selectedAsset(), id);
      QVERIFY(w.close());
    }
    auto after = app::CatalogSession::open(first.toStdU16String());
    QVERIFY(after);
    auto details = after->details(id.toStdString());
    QVERIFY(details);
    QVERIFY(details->at("revision") == before->at("revision"));
    {
      // A hidden viewport cannot trigger normal scroll prefetch.
      std::atomic_int pages{0};
      MainWindow w(options);
      auto* c = w.findChild<Catalog*>();
      QTRY_COMPARE_WITH_TIMEOUT(c->selectionCount(), 1, 30000);
      c->model->pageSize = 1;
      c->model->beforeRead = [&](QString kind, std::stop_token) { if (kind == "page") ++pages; };
      w.openLibrary(first);
      QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->model->more() && !c->model->busy(), 30000);
      QCOMPARE(pages.load(), 1);
      QCOMPARE(c->selectionCount(), 0);
      QVERIFY(!c->traversing() && !c->status->text().contains("deselected"));
      c->model->fetch(true);
      QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
      QCOMPARE(c->selectionCount(), 0);
    }
    QCOMPARE(libraryFixture("--trash-fixture", first, id), 0);
    MainWindow w(options);
    w.showOnStartup();
    auto* c = w.findChild<Catalog*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 3, 30000);
    QCOMPARE(c->selectionCount(), 0);
    QVERIFY(!c->status->text().contains("deselected"));
    QVERIFY(w.findChild<QLabel*>("warning")->text().isEmpty());
    QVERIFY(w.close());
  }

  void reloadSelection() {
    QTemporaryDir dir(root + "/reload-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    std::atomic_int pages{0};
    std::atomic_bool hold{true};
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
    chooseRow(c, 3);
    c->model->pageSize = 1;
    c->model->beforeRead = [&](QString kind, std::stop_token stop) {
      if (kind == "page" && ++pages == 2)
        while (hold && !stop.stop_requested()) QThread::msleep(2);
    };
    c->reload();
    QTRY_VERIFY_WITH_TIMEOUT(pages == 2 && c->traversing() && c->model->rowCount() == 1, 30000);
    chooseRow(c, 0);
    const auto id = c->model->row(0).id;
    hold = false;
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
    QCOMPARE(c->selectionCount(), 1);
    QCOMPARE(c->selectedAsset(), id);
    // Reapplying the same filter after a refresh must retain the new selection.
    QTest::keyClick(c->searchBar->edit, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(!c->model->busy() && !c->traversing(), 30000);
    QCOMPARE(c->selectionCount(), 1);
    QCOMPARE(c->selectedAsset(), id);
  }

  void trashActions() {
    QTemporaryDir dir(bulkShots() + "/trash-XXXXXX");
    auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.resize(1200, 800);
    w.show();
    QTRY_VERIFY(w.ready());
    manualMode(w);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* bulk = w.findChild<BulkController*>();
    auto* drafts = w.findChild<DraftQueue*>();
    auto waitRows = [&](int n) {
      QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy() && drafts->editable() && !c->traversing() &&
                               !c->model->busy() && c->model->rowCount() == n, 30000);
    };
    waitRows(4);
    w.activateWindow();
    QTRY_VERIFY(w.isActiveWindow());
    chooseRow(c, 0);
    QTRY_VERIFY(action(w, "asset.trash")->isEnabled());
    QCOMPARE(action(w, "asset.trash")->shortcut(), QKeySequence(Qt::Key_Delete));
    auto* input = c->searchBar->edit;
    input->setFocus();
    QTRY_VERIFY(input->hasFocus());
    input->setText("x");
    input->setCursorPosition(0);
    QTest::keyClick(input, Qt::Key_Delete);
    QCOMPARE(input->text(), "");
    QVERIFY(!bulk->busy());
    c->cards->setFocus();
    QTRY_VERIFY(c->cards->hasFocus());
    QTest::keyClick(c->cards, Qt::Key_Delete);
    QVERIFY(bulk->busy());
    auto* undo = w.findChild<QPushButton*>("undoTrash");
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), 30000);
    QVERIFY2(undo->isVisible(), qPrintable(w.findChild<QLabel*>("bulkStatus")->text()));
    waitRows(3);
    QCOMPARE(undo->text(), "Undo");
    QCOMPARE(w.findChild<QLabel*>("trashStatus")->text(), "Moved 1 to Trash");
    auto* tree = c->searchBar->tree;
    const auto trashCount = [tree] {
      auto items = tree->findItems("Trash", Qt::MatchRecursive | Qt::MatchExactly);
      return items.empty() ? QString{} : items.first()->text(1);
    };
    QTRY_COMPARE_WITH_TIMEOUT(trashCount(), "1", 30000);
    auto hold = std::make_shared<std::atomic_bool>(true);
    c->model->beforeRead = [hold](QString kind, std::stop_token stop) {
      if (kind == "navigation")
        while (*hold && !stop.stop_requested()) QThread::msleep(2);
    };
    undo->click();
    waitRows(4);
    QVERIFY(undo->isHidden());
    QVERIFY(!c->searchBar->navigationReady);
    chooseRow(c, 0);
    auto id = c->model->row(0).id;
    *hold = false;
    QTRY_COMPARE_WITH_TIMEOUT(trashCount(), "0", 30000);
    waitRows(4);
    QCOMPARE(c->selectionCount(), 1);
    QCOMPARE(c->selectedAsset(), id);
    QTRY_VERIFY2_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"),
        qPrintable(QString("sel=%1 cur=%2 rows=%3 busy=%4 trav=%5 editable=%6 details=%7")
            .arg(c->selectionCount()).arg(c->selection->currentIndex().row()).arg(c->model->rowCount())
            .arg(c->model->busy()).arg(c->traversing()).arg(drafts->editable())
            .arg(w.findChild<QLabel*>("assetDetails")->text().left(60))), 30000);
    auto* files = c->inspector->files;
    auto pictures = files->findItems("side.png", Qt::MatchExactly);
    QCOMPARE(pictures.size(), 1);
    files->setCurrentItem(pictures.first());
    auto* setCover = action(w, "asset.set_cover");
    QTRY_VERIFY(setCover->isEnabled());
    QTimer::singleShot(0, &w, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto reject = qScopeGuard([dialog] { dialog->reject(); });
      dialog->findChild<QLineEdit*>()->setText("Set as Cover");
      auto* selected = dialog->findChild<QTreeWidget*>()->currentItem();
      QVERIFY(selected);
      QCOMPARE(selected->data(0, Qt::UserRole).toString(), "asset.set_cover");
      reject.dismiss();
      dialog->accept();
    });
    action(w, "tools.palette")->trigger();
    QVERIFY(drafts->summary(id).contains("Cover"));
    QVERIFY(!setCover->isEnabled());
    editTitle(w, "Pending");
    QTRY_VERIFY(!drafts->saving());
    QCOMPARE(libraryFixture("--trash-fixture", lib, id), 0);
    drafts->writeAll();
    QTRY_VERIFY_WITH_TIMEOUT(drafts->summary(id).contains("Restore"), 30000);
    waitRows(3);
    chooseRow(c, 0);
    chooseRow(c, 1, true);
    action(w, "asset.trash")->trigger();
    waitRows(1);
    QTRY_COMPARE_WITH_TIMEOUT(trashCount(), "3", 30000);
    auto items = tree->findItems("Trash", Qt::MatchRecursive | Qt::MatchExactly);
    QVERIFY(!items.isEmpty());
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualItemRect(items.front()).center());
    waitRows(3);
    QCOMPARE(input->text(), "in:trash");
    QTRY_COMPARE_WITH_TIMEOUT(c->status->text(), "Trash · 3 assets", 30000);
    QVERIFY(!w.findChild<QLabel*>("libraryName")->isVisible());
    auto chooseDirty = [&] {
      for (int i = 0; i < c->model->rowCount(); ++i)
        if (c->model->row(i).id == id) { chooseRow(c, i); return; }
      QFAIL("Draft asset missing");
    };
    chooseDirty();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("draftRetry"), 30000);
    auto* edit = w.findChild<QPushButton*>("editDetails");
    QVERIFY(edit->isEnabled() && edit->toolTip().contains("Restore"));
    auto* cover = w.findChild<QPushButton*>("detailsCover");
    QVERIFY(!cover->isEnabled() && cover->toolTip().contains("Restore"));
    QVERIFY(action(w, "asset.edit_details")->isEnabled() && !setCover->isEnabled());
    edit->click();
    auto* readOnly = w.findChild<QWidget*>("detailsWindow");
    QVERIFY(readOnly && readOnly->findChild<QLabel*>("editorReason")->text().contains("Restore"));
    QVERIFY(!readOnly->findChild<QLineEdit*>("inlineTitle")->isEnabled());
    QVERIFY(readOnly->close());
    QCOMPARE(action(w, "asset.edit_details")->toolTip(), edit->toolTip());
    QCOMPARE(setCover->toolTip(), cover->toolTip());
    QVERIFY(!action(w, "asset.trash")->isEnabled());
    QVERIFY(action(w, "asset.restore")->isEnabled() && action(w, "asset.purge")->isEnabled());
    QVERIFY(w.grab().save(bulkShots() + "/trash.png"));
    auto purge = [&](const char* command, bool accept, int count, bool dirty) {
      bool shown = false;
      QTimer poll;
      connect(&poll, &QTimer::timeout, &w, [&] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!box) return;
        poll.stop();
        auto guard = qScopeGuard([&] { box->reject(); });
        QCOMPARE(box->objectName(), "trashConfirm");
        QVERIFY(box->text().contains(QString("delete %1 asset").arg(count)));
        QVERIFY(box->text().contains("bytes") && box->text().contains("This cannot be undone"));
        QCOMPARE(box->text().contains("unwritten changes"), dirty);
        QCOMPARE(box->defaultButton(), box->button(QMessageBox::Cancel));
        if (dirty) QVERIFY(box->grab().save(bulkShots() + "/delete.png"));
        shown = true;
        guard.dismiss();
        if (!accept) { QTest::keyClick(box, Qt::Key_Return); return; }
        for (auto* b : box->buttons())
          if (box->buttonRole(b) == QMessageBox::DestructiveRole) { b->click(); return; }
        box->reject();
        QFAIL("Missing delete button");
      });
      poll.start(10);
      QVERIFY(action(w, command)->isEnabled());
      action(w, command)->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(shown && !bulk->busy(), 30000);
    };
    purge("asset.purge", false, 1, true);
    waitRows(3);
    QVERIFY(drafts->hasChanges());
    purge("asset.purge", true, 1, true);
    waitRows(2);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    chooseRow(c, 0);
    action(w, "asset.restore")->trigger();
    waitRows(1);
    QTRY_COMPARE_WITH_TIMEOUT(trashCount(), "1", 30000);
    purge("library.empty_trash", false, 1, false);
    waitRows(1);
    purge("library.empty_trash", true, 1, false);
    waitRows(0);
    QTRY_COMPARE_WITH_TIMEOUT(trashCount(), "0", 30000);
    QTRY_COMPARE_WITH_TIMEOUT(c->status->text(), "Trash · 0 assets", 30000);
    auto* empty = c->findChild<QLabel*>("emptyCatalog");
    QVERIFY(empty->isVisible());
    QCOMPARE(empty->text(), "Trash is empty.");
    QVERIFY(!c->findChild<QPushButton*>("clearFilters")->isVisible());
    QVERIFY(w.grab().save(qEnvironmentVariable("AM_SELECTION_SHOTS") + "/empty-trash.png"));
  }

  void bulkResume() {
    const auto shots = qEnvironmentVariable("AM_JOB_SHOTS");
    QTemporaryDir dir(shots + "/resume-XXXXXX");
    auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    auto options = startup(dir.path());
    QSemaphore gate, reached;
    options.beforeBulk = [&](size_t n, std::stop_token stop) {
      if (n != 1) return;
      std::stop_callback wake(stop, [&] { gate.release(); });
      reached.release();
      gate.acquire();
    };
    auto waitAndClose = [&](MainWindow& w, bool pause, bool foreground) {
      QTimer shown, guard;
      bool handled = false;
      connect(&shown, &QTimer::timeout, &w, [&] {
        auto* dialog = w.findChild<JobWaitDialog*>("waitJobs");
        if (!dialog || !dialog->isVisible() || dialog->size().isEmpty()) return;
        shown.stop();
        auto* button = dialog->findChild<QPushButton*>("pauseAndClose");
        auto* progress = dialog->findChild<QLabel*>("closingActivity");
        const auto description = progress ? progress->text() : QString{};
        const auto saved = !foreground || dialog->grab().save(shots + (pause ? "/wait-light.png" : "/wait-dark.png"));
        handled = true;
        if (pause && button) button->click();
        else gate.release();
        QVERIFY(button && saved && !description.isEmpty());
        if (foreground) QVERIFY2(description.contains("2 of 4"), qPrintable(description));
      });
      // A missing dialog must fail the test without stranding the worker.
      guard.setSingleShot(true);
      connect(&guard, &QTimer::timeout, &w, [&] { gate.release(); QFAIL("Close progress did not finish"); });
      guard.start(30000);
      shown.start();
      answerDraft(w, "Wait and close");
      QVERIFY(w.close());
      QVERIFY(handled);
    };
    enum class Choice { pause, wait, change };
    for (auto choice : {Choice::pause, Choice::wait, Choice::change}) {
      const bool wait = choice == Choice::wait;
      {
        MainWindow w(options);
        auto release = qScopeGuard([&] { gate.release(); });
        w.show();
        QTRY_VERIFY(w.ready());
        if (!w.hasLibrary()) w.openLibrary(lib);
        auto* c = w.findChild<Catalog*>();
        QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && w.findChild<DraftQueue*>()->editable(), 30000);
        c->selectEverything();
        editSelection(w, "tags", "add", wait ? "Wait" : choice == Choice::change ? "Pause" : "Resume");
        QTRY_COMPARE_WITH_TIMEOUT(reached.available(), 1, 30000);
        reached.acquire();
        QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QLabel*>("bulkStatus")->text().contains("2 of 4"), 30000);
        if (choice != Choice::change) for (QString theme : {QString("light"), QString("dark")}) {
          action(w, qPrintable("theme." + theme))->trigger();
          w.resize(wait ? QSize(640, 480) : QSize(1000, 680));
          QTimer::singleShot(0, &w, [&] {
            auto* box = w.findChild<QMessageBox*>("closeJobs");
            QVERIFY(box);
            auto saved = box->grab().save(shots + "/close-" + theme + (wait ? "-640" : "") + ".png");
            auto caption = box->defaultButton()->text().remove('&');
            box->reject();
            QVERIFY(saved);
            QCOMPARE(caption, "Pause and continue next time");
          });
          QVERIFY(!w.close());
        }
        if (choice == Choice::pause) {
          answerDraft(w, "Pause and continue next time");
          QVERIFY(w.close());
        } else {
          action(w, wait ? "theme.dark" : "theme.light")->trigger();
          waitAndClose(w, !wait, true);
        }
        release.dismiss();
      }
      auto state = [&] {
        auto db = am::db::Connection::open((lib + "/.am/state.sqlite").toStdU16String());
        if (!db) return QString{};
        auto query = db->prepare("SELECT state FROM jobs WHERE type='metadata.bulk' ORDER BY position DESC LIMIT 1");
        if (!query) return QString{};
        auto step = query->step();
        if (!step || *step != am::db::Step::row) return QString{};
        auto value = query->text(0);
        return value ? QString::fromStdString(*value) : QString{};
      };
      QCOMPARE(state(), wait ? "succeeded" : "queued");
      if (choice == Choice::change) {
        // The resumed worker has no foreground bulk dialog.
        MainWindow resumed(options);
        auto release = qScopeGuard([&] { gate.release(); });
        resumed.show();
        QTRY_VERIFY(resumed.ready());
        if (!resumed.hasLibrary()) resumed.openLibrary(lib);
        QTRY_COMPARE_WITH_TIMEOUT(reached.available(), 1, 30000);
        reached.acquire();
        QTRY_VERIFY_WITH_TIMEOUT(resumed.hasLibrary() && state() == "running", 30000);
        QTRY_VERIFY_WITH_TIMEOUT(resumed.findChild<JobCenter*>()->hasWork(), 30000);
        QVERIFY(!resumed.findChild<BulkController*>()->hasJob());
        waitAndClose(resumed, true, false);
        release.dismiss();
        QCOMPARE(state(), "queued");
      }
      MainWindow next(startup(dir.path()));
      next.show();
      QTRY_VERIFY(next.ready());
      if (!next.hasLibrary()) next.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(next.hasLibrary(), 30000);
      action(next, "library.jobs")->trigger();
      auto* jobs = next.findChild<JobCenter*>();
      QTRY_VERIFY_WITH_TIMEOUT(!jobs->hasWork() && state() == "succeeded", 30000);
      auto* tree = jobs->findChild<QTreeWidget*>("jobTable");
      QTRY_VERIFY(tree->topLevelItemCount() > 0);
      QVERIFY(tree->topLevelItem(0)->text(1).contains("4 assets"));
      QVERIFY(next.close());
    }
  }

  void managerTags() {
    const auto shots = qEnvironmentVariable("AM_MANAGER_SHOTS");
    QTemporaryDir dir(shots + "/tags-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    auto canWrite = storageWritable(lib);
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    auto* bulk = w.findChild<BulkController*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && c->searchBar->navigationReady, 30000);
    chooseRow(c, 0);
    auto* manage = action(w, "library.manage");
    QVERIFY(manage && manage->isEnabled());
    manage->trigger();
    auto* m = w.findChild<TagManager*>();
    QVERIFY(m && !m->isModal());
    auto* list = m->findChild<QTreeView*>("managerList");
    auto* search = m->findChild<QLineEdit*>("managerSearch");
    auto* filter = m->findChild<QComboBox*>("managerFilter");
    auto* tabs = m->findChild<QTabBar*>();
    auto current = [&] {
      auto rows = list->selectionModel()->selectedRows();
      return rows.size() == 1 ? rows.first().data().toString() : QString();
    };
    auto* model = list->model();
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 3, 30000);
    filter->setCurrentIndex(4);
    search->setText("missing");
    QCOMPARE(model->rowCount(), 0);
    auto* nav = c->searchBar->tree;
    auto fromMenu = [&](QWidget* widget, QPoint position, QString command) {
      widget->customContextMenuRequested(position);
      auto* menu = widget->findChild<QMenu*>("", Qt::FindDirectChildrenOnly);
      QVERIFY(menu && menu->isVisible());
      auto cmds = entries(menu);
      QCOMPARE(cmds.last(), command);
      QVERIFY(!cmds.contains("Exit"));
      if (widget == nav) {
        QCOMPARE(cmds.size(), 3);
        QCOMPARE(cmds[1], "---");
        QVERIFY(menu->grab().save(shots + "/manage-menu.png"));
      } else QCOMPARE(cmds.size(), 1);
      menu->actions().last()->trigger();
      menu->close();
      QTRY_VERIFY(!widget->findChild<QMenu*>("", Qt::FindDirectChildrenOnly));
    };
    auto navigate = [&](QString label, QString title) {
      auto nodes = nav->findItems(label, Qt::MatchRecursive | Qt::MatchExactly);
      QVERIFY(!nodes.isEmpty());
      auto* node = nodes.first();
      for (auto* p = node->parent(); p; p = p->parent()) p->setExpanded(true);
      nav->scrollToItem(node);
      fromMenu(nav, nav->visualItemRect(node).center(), title);
    };
    navigate("Wood", "Manage Tags…");
    QTRY_COMPARE(current(), "Wood");
    QCOMPARE(filter->currentIndex(), 0);
    QVERIFY(search->text().isEmpty());
    QCOMPARE(model->index(list->currentIndex().row(), 2).data().toString(), "4");
    QTimer::singleShot(0, &w, [] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto* input = dialog->findChild<QLineEdit*>();
      input->setText("Manage Tags");
      dialog->accept();
    });
    action(w, "tools.palette")->trigger();
    QCOMPARE(w.findChildren<TagManager*>().size(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("tagChips"), 30000);
    auto chip = [&](const char* name, QString title) {
      auto* host = w.findChild<QWidget*>(name);
      QVERIFY(host && host->findChild<QLabel*>());
      fromMenu(host->findChild<QLabel*>(), {}, title);
    };
    chip("categoryChips", "Manage Categories…");
    QCOMPARE(tabs->currentIndex(), 1);
    chip("tagChips", "Manage Tags…");
    QCOMPARE(tabs->currentIndex(), 0);
    QTRY_COMPARE(current(), "Wood");
    if (!canWrite) {
      QVERIFY(!m->findChild<QPushButton*>("tagAdd")->isEnabled());
      return;
    }
    QTRY_VERIFY_WITH_TIMEOUT(drafts->editable(), 30000);
    auto* add = m->findChild<QPushButton*>("tagAdd");
    QTRY_VERIFY(add->isEnabled());
    add->click();
    QTRY_VERIFY_WITH_TIMEOUT(current() == "Wood" &&
                             model->index(list->selectionModel()->selectedRows().first().row(), 1).data() == "In dictionary", 30000);
    auto oak = model->match(model->index(0, 0), Qt::DisplayRole, "Oak").first();
    list->selectionModel()->select(oak, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    QTRY_VERIFY_WITH_TIMEOUT(m->findChild<QLabel*>("managerOwners")->text().contains("4 distinct"), 30000);
    QVERIFY(m->grab().save(shots + "/tags.png"));
    search->setText("Oak");
    list->setCurrentIndex(model->index(0, 0));
    QTRY_COMPARE(current(), "Oak");
    m->findChild<QLineEdit*>("tagDestination")->setText("Timber");
    m->reload();
    QVERIFY(!m->findChild<QPushButton*>("replaceTags")->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(m->findChild<QPushButton*>("replaceTags")->isEnabled(), 30000);
    QCOMPARE(m->findChild<QLineEdit*>("tagDestination")->text(), "Timber");
    m->findChild<QPushButton*>("replaceTags")->click();
    auto* start = w.findChild<QPushButton*>("startBulk");
    QTRY_VERIFY_WITH_TIMEOUT((start = w.findChild<QPushButton*>("startBulk")) && start->isEnabled(), 30000);
    QVERIFY(w.findChild<QLabel*>("planTotals")->text().contains("Rewrites 1 asset files"));
    QVERIFY(w.findChild<QLabel*>("planTotals")->text().contains("0 assets in Trash"));
    start->click();
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), 30000);
    QTRY_VERIFY_WITH_TIMEOUT(model->index(0, 1).data().toString().startsWith("Synonym of"), 30000);
    m->findChild<QPushButton*>("showAssets")->click();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->total(), 1, 30000);
    QVERIFY(m->close());
    QTRY_VERIFY(!w.findChild<TagManager*>());
    QVERIFY(w.close());
  }

  void managerCategories() {
    const auto shots = qEnvironmentVariable("AM_MANAGER_SHOTS");
    QTemporaryDir dir(shots + "/categories-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* bulk = w.findChild<BulkController*>();
    auto* nav = c->searchBar->tree;
    const auto seats = [&] { return nav->findItems("Seats", Qt::MatchRecursive | Qt::MatchExactly); };
    QTRY_VERIFY_WITH_TIMEOUT(c->searchBar->navigationReady && !seats().empty() &&
                             w.findChild<DraftQueue*>()->editable(), 30000);
    auto* item = seats().first();
    for (auto* p = item->parent(); p; p = p->parent()) p->setExpanded(true);
    nav->scrollToItem(item);
    nav->customContextMenuRequested(nav->visualItemRect(item).center());
    auto* menu = nav->findChild<QMenu*>("", Qt::FindDirectChildrenOnly);
    QVERIFY(menu);
    QCOMPARE(entries(menu).last(), "Manage Categories…");
    menu->actions().last()->trigger();
    menu->close();
    auto* m = w.findChild<TagManager*>();
    QVERIFY(m);
    auto* list = m->findChild<QTreeView*>("managerList");
    auto* model = list->model();
    QTRY_COMPARE_WITH_TIMEOUT(list->currentIndex().data().toString(), "Seats", 30000);
    QCOMPARE(list->currentIndex().siblingAtColumn(2).data().toString(), "4");
    QCOMPARE(model->index(0, 3).data().toString(), "4");
    auto click = [&](const char* id) { m->findChild<QPushButton*>(id)->click(); };
    QTimer::singleShot(0, m, [] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      dialog->findChild<QPlainTextEdit*>("categoryPath")->setPlainText("Other");
      dialog->findChild<QLineEdit*>("categoryDisplay")->setText("Destination");
      dialog->findChild<QSpinBox*>("categoryOrder")->setValue(1);
      dialog->accept();
    });
    click("categoryAdd");
    QTRY_COMPARE_WITH_TIMEOUT(list->currentIndex().data().toString(), "Destination", 30000);
    list->setCurrentIndex(model->index(0, 0));
    QCOMPARE(list->currentIndex().data().toString(), "Furniture");
    QVERIFY(m->grab().save(shots + "/categories.png"));
    auto move = [&](QString path) {
      QTimer::singleShot(0, m, [path] {
        auto* input = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
        input->setTextValue(path);
        input->accept();
      });
      click("categoryMove");
    };
    move("Furniture\nNew");
    QVERIFY(m->findChild<QLabel*>("managerStatus")->text().contains("descendant"));
    QVERIFY(!bulk->busy());
    bool warned = false;
    QTimer::singleShot(0, m, [&] {
      QTimer::singleShot(0, m, [&] {
        auto* warning = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!warning) return;
        warned = warning->text().contains("0 assets");
        warning->button(QMessageBox::Yes)->click();
      });
    });
    move("Other");
    QVERIFY(warned);
    QPushButton* start = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((start = w.findChild<QPushButton*>("startBulk")) && start->isEnabled(), 30000);
    start->click();
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy() && model->rowCount() == 1 &&
                             model->index(0, 3).data().toString() == "4", 30000);
    QCOMPARE(model->index(0, 0).data().toString(), "Destination");
    QCOMPARE(model->index(0, 0, model->index(0, 0)).data().toString(), "Seats");
    click("categoryRemove");
    QTRY_COMPARE_WITH_TIMEOUT(model->index(0, 0).data().toString(), "Other", 30000);
    // Losing the library closes the manager even while its own dialog is open.
    QTRY_VERIFY_WITH_TIMEOUT(m->findChild<QPushButton*>("categoryEdit")->isEnabled(), 30000);
    QPointer<TagManager> alive = m;
    QTimer::singleShot(0, m, [m] {
      QVERIFY(QApplication::activeModalWidget());
      m->close();
    });
    click("categoryEdit");
    QVERIFY(alive);
    QTRY_VERIFY(!alive);
    QVERIFY(w.close());
  }

  void managerFields() {
    auto shots = qEnvironmentVariable("AM_MANAGER_SHOTS");
    QTemporaryDir dir(shots + "/fields-XXXXXX");
    auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* bulk = w.findChild<BulkController*>();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<DraftQueue*>()->editable(), 30000);
    action(w, "library.manage")->trigger();
    auto* m = w.findChild<TagManager*>();
    QVERIFY(m);
    m->findChild<QTabBar*>()->setCurrentIndex(2);
    auto* list = m->findChild<QTreeView*>("managerList");
    auto* model = list->model();
    auto click = [&](const char* name) { m->findChild<QPushButton*>(name)->click(); };
    auto waitPlan = [&] {
      QPushButton* start = nullptr;
      QTRY_VERIFY_WITH_TIMEOUT((start = w.findChild<QPushButton*>("startBulk")) && start->isEnabled(), 30000);
      QVERIFY(w.findChild<QLabel*>("planTotals")->text().contains("1 of 1"));
      start->click();
      QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy() && !w.findChild<QPushButton*>("startBulk"), 30000);
      QTRY_VERIFY_WITH_TIMEOUT(m->findChild<QPushButton*>("renameField")->isEnabled(), 30000);
    };
    QTRY_COMPARE_WITH_TIMEOUT(model->index(0, 4).data().toString(), "1", 30000);
    QCOMPARE(model->index(0, 0).data().toString(), "Height");
    QTimer::singleShot(0, m, [] {
      auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
      dialog->setTextValue("Length");
      dialog->accept();
    });
    click("renameField");
    QTRY_COMPARE_WITH_TIMEOUT(model->index(0, 0).data().toString(), "Length", 30000);
    click("propagateField");
    waitPlan();
    click("clearField");
    waitPlan();
    QTRY_COMPARE_WITH_TIMEOUT(model->index(0, 4).data().toString(), "0", 30000);
    QTimer::singleShot(0, m, [] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      dialog->findChild<QLineEdit*>("fieldName")->setText("Color");
      dialog->findChild<QComboBox*>("fieldType")->setCurrentText("enum");
      dialog->findChild<QLineEdit*>("firstOption")->setText("Red");
      dialog->accept();
    });
    click("defineField");
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 2, 30000);
    list->setCurrentIndex(model->index(0, 0));
    QTimer::singleShot(0, m, [] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      dialog->findChild<QLineEdit*>("optionId")->setText("Blue");
      dialog->accept();
    });
    click("addOption");
    auto* detail = m->findChild<QLabel*>("managerDetails");
    QTRY_VERIFY_WITH_TIMEOUT(detail->text().contains("Blue"), 30000);
    QTimer::singleShot(0, m, [] { qobject_cast<QInputDialog*>(QApplication::activeModalWidget())->accept(); });
    click("deprecateOption");
    QTRY_VERIFY_WITH_TIMEOUT(detail->text().contains("Red (deprecated)"), 30000);
    QVERIFY(m->grab().save(shots + "/fields.png"));
    QTimer::singleShot(0, m, [] {
      qobject_cast<QMessageBox*>(QApplication::activeModalWidget())->button(QMessageBox::Yes)->click();
    });
    click("undefineField");
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 1, 30000);
    QCOMPARE(model->index(0, 0).data().toString(), "Length");
    QVERIFY(w.close());
  }

  void managerNewTag() {
    const auto shots = qEnvironmentVariable("AM_MANAGER_SHOTS");
    QTemporaryDir dir(shots + "/new-tag-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<DraftQueue*>()->editable(), 30000);
    action(w, "library.manage")->trigger();
    auto* m = w.findChild<TagManager*>();
    QVERIFY(m);
    auto* list = m->findChild<QTreeView*>("managerList");
    auto* model = list->model();
    auto* search = m->findChild<QLineEdit*>("managerSearch");
    auto* filter = m->findChild<QComboBox*>("managerFilter");
    auto* add = m->findChild<QPushButton*>("newTag");
    auto* hidden = m->findChild<QLabel*>("hiddenTag");
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 3, 30000);
    auto reader = am::catalog::query::Service::open(lib.toStdU16String());
    QVERIFY(reader);
    auto revisions = [&] {
      std::vector<std::string> result;
      auto files = QDirIterator(lib, {"*.zip"}, QDir::Files, QDirIterator::Subdirectories);
      while (files.hasNext()) {
        QFile file(files.next());
        if (file.open(QIODevice::ReadOnly))
          result.push_back(QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex().toStdString());
      }
      std::ranges::sort(result);
      return result;
    };
    const auto before = revisions();
    QVERIFY(!before.empty());
    QCOMPARE(search->placeholderText(), "Search or add a tag");
    QVERIFY(!add->isEnabled() && hidden->isHidden());
    // A known tag is found in any case and cannot be added twice.
    search->setText(" WOOD ");
    QCOMPARE(model->rowCount(), 1);
    QVERIFY(!add->isEnabled() && hidden->isHidden());
    filter->setCurrentIndex(3);
    QCOMPARE(model->rowCount(), 0);
    QVERIFY(!add->isEnabled() && !hidden->isHidden());
    QVERIFY(hidden->text().contains("Wood"));
    filter->setCurrentIndex(0);
    QVERIFY(hidden->isHidden());
    // Similar rows stay in the list and do not block a new tag. Enter only searches.
    search->setText("woo");
    QCOMPARE(model->rowCount(), 1);
    QVERIFY(add->isEnabled());
    m->activateWindow();
    search->setFocus();
    QTest::keyClick(search, Qt::Key_Return);
    QCOMPARE(search->text(), "woo");
    auto values = reader->manager_values();
    QVERIFY(values && !values->tags.contains("woo"));
    // The hidden note takes no space.
    QTRY_VERIFY(list->mapTo(m, QPoint()).y() - add->geometry().bottom() < 20);
    QVERIFY(m->grab().save(shots + "/new-tag.png"));
    search->setText(" Fan Art ");
    QCOMPARE(model->rowCount(), 0);
    add->click();
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 4, 30000);
    QVERIFY(search->text().isEmpty());
    auto rows = list->selectionModel()->selectedRows();
    QCOMPARE(rows.size(), 1);
    QCOMPARE(rows.first().data().toString(), "Fan Art");
    QCOMPARE(model->index(rows.first().row(), 1).data().toString(), "In dictionary");
    QCOMPARE(model->index(rows.first().row(), 2).data().toString(), "0");
    values = reader->manager_values();
    QVERIFY(values && values->tags.size() == 4);
    QCOMPARE(revisions(), before);
    // Categories and Fields keep a plain search.
    m->findChild<QTabBar*>("managerTabs")->setCurrentIndex(1);
    QVERIFY(add->isHidden());
    QCOMPARE(search->placeholderText(), "Search this list");
    QVERIFY(w.close());
  }

  void managerSelection() {
    auto shots = qEnvironmentVariable("AM_MANAGER_SHOTS");
    QTemporaryDir dir(shots + "/selection-XXXXXX");
    auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    {
      auto options = startup(dir.path());
      options.safe = true;
      MainWindow w(options);
      w.show();
      QTRY_VERIFY(w.ready());
      w.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(w.hasLibrary(), 30000);
      action(w, "library.manage")->trigger();
      auto* m = w.findChild<TagManager*>();
      QVERIFY(m);
      QTRY_VERIFY_WITH_TIMEOUT(m->findChild<QLabel*>("managerStatus")->text().contains("Safe mode"), 30000);
      QVERIFY(m->findChild<QPushButton*>("showAssets")->isEnabled());
      QVERIFY(!m->findChild<QPushButton*>("tagAdd")->isEnabled());
      m->findChild<QLineEdit*>("managerSearch")->setText("Brand new");
      QVERIFY(!m->findChild<QPushButton*>("newTag")->isEnabled());
      QVERIFY(!m->findChild<QPushButton*>("replaceTags")->isEnabled());
      QVERIFY(!m->findChild<QPushButton*>("defineField")->isEnabled());
      QVERIFY(!m->findChild<QPushButton*>("categoryAdd")->isEnabled());
      QVERIFY(w.close());
    }
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* bulk = w.findChild<BulkController*>();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<DraftQueue*>()->editable(), 30000);
    action(w, "library.manage")->trigger();
    auto* m = w.findChild<TagManager*>();
    QVERIFY(m);
    auto* list = m->findChild<QTreeView*>("managerList");
    QTRY_COMPARE_WITH_TIMEOUT(list->model()->rowCount(), 3, 30000);
    list->selectAll();
    auto* main = m->findChild<QComboBox*>("mainTag");
    main->setCurrentIndex(main->findData("wood"));
    QCOMPARE(main->currentData().toString(), "wood");
    QTRY_VERIFY_WITH_TIMEOUT(m->findChild<QLabel*>("managerOwners")->text().contains("4 distinct"), 30000);
    auto preview = [&] {
      m->findChild<QPushButton*>("replaceTags")->click();
      QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("startBulk") &&
                               w.findChild<QPushButton*>("startBulk")->isEnabled(), 30000);
      QVERIFY(w.findChild<QLabel*>("planTotals")->text().contains("4 of 4"));
    };
    preview();
    w.findChild<QDialog*>("bulkPlan")->reject();
    QTRY_VERIFY(!w.findChild<QDialog*>("bulkPlan"));
    auto reader = am::catalog::query::Service::open(lib.toStdU16String());
    QVERIFY(reader);
    auto before = reader->manager_values();
    QVERIFY(before && !before->tags.at("wood").dictionary);
    preview();
    w.findChild<QPushButton*>("startBulk")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), 60000);
    QTRY_VERIFY_WITH_TIMEOUT(list->model()->index(0, 1).data().toString().contains("Synonym of Wood"), 30000);
    auto result = reader->manager_values();
    QVERIFY(result);
    QCOMPARE(result->tags.at("brown").owners.active, 0);
    QCOMPARE(result->tags.at("oak").owners.active, 0);
    QCOMPARE(result->tags.at("wood").owners.active, 4);
    QVERIFY(w.findChild<QLabel*>("bulkSummary")->text().contains("Changed 4"));
    QVERIFY(w.close());
  }

  void managerOpen() {
    const auto shots = qEnvironmentVariable("AM_MANAGER_SHOTS");
    if (shots.isEmpty() || !QFile::exists(shots + "/query10k/am-library.toml")) return;
    QTemporaryDir dir(shots + "/measure-XXXXXX");
    auto options = startup(dir.path());
    QElapsedTimer timer;
    qint64 counted = 0;
    options.mark = [&](const char* event) {
      if (std::string_view(event) == "manager.counts") counted = timer.nsecsElapsed();
    };
    MainWindow w(options);
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(shots + "/query10k");
    QTRY_VERIFY_WITH_TIMEOUT(w.hasLibrary() && w.findChild<Catalog*>()->searchBar->navigationReady, 120000);
    for (int i = 0; i < 20; ++i) {
      counted = 0;
      timer.start();
      action(w, "library.manage")->trigger();
      auto opened = timer.nsecsElapsed();
      auto* manager = w.findChild<TagManager*>();
      QVERIFY(manager && manager->isVisible());
      auto* list = manager->findChild<QTreeView*>("managerList");
      QVERIFY(QTest::qWaitFor([&] { return counted > 0; }, 120000));
      qInfo() << "manager_ns" << opened << counted << list->model()->rowCount();
      QVERIFY(manager->close());
      QTRY_VERIFY(!w.findChild<TagManager*>());
    }
    QVERIFY(w.close());
  }

  void sharedEditor() {
    QTemporaryDir dir(qEnvironmentVariable("AM_DETAILS_SHOTS") + "/shared-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    auto options = startup(dir.path());
    MainWindow w(options);
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable() && !drafts->definitions.empty(), 30000);
    manualMode(w);
    const auto a = c->model->row(0).id, b = c->model->row(1).id;
    auto session = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto before = session->details(b.toStdString());
    QVERIFY(before);
    auto* dock = w.findChild<QDockWidget*>("details");
    auto begin = [dock](QString key) {
      QTRY_VERIFY_WITH_TIMEOUT(dock->findChild<QWidget*>("row-" + key), 30000);
      QTest::keyClick(dock->findChild<QWidget*>("row-" + key), Qt::Key_F2);
    };
    chooseRow(c, 0);
    begin("title");
    dock->findChild<QLineEdit*>("inlineTitle")->setText("First title");
    chooseRow(c, 1);
    QTRY_COMPARE(drafts->changeCount(a), size_t(1));
    QTRY_VERIFY_WITH_TIMEOUT(dock->findChild<QWidget*>("row-tags"), 30000);
    QSignalSpy saved(drafts, &DraftQueue::committed);
    drafts->writeAll();
    w.activateWindow();
    begin("tags");
    auto* tags = dock->findChild<QLineEdit*>("tagInput");
    QVERIFY(tags);
    QTest::keyClicks(tags, "woo");
    tags->setSelection(2, -1);
    QTRY_VERIFY_WITH_TIMEOUT(!saved.empty(), 60000);
    QCOMPARE(saved.first().first().toString(), a);
    QSignalSpy details(c->inspector, &Inspector::detailsReady);
    c->model->stale();
    QTRY_VERIFY_WITH_TIMEOUT(!details.empty(), 30000);
    QCOMPARE(tags, dock->findChild<QLineEdit*>("tagInput"));
    QCOMPARE(tags->selectedText(), "o");
    QCOMPARE(tags->cursorPosition(), 1);
    QVERIFY(tags->hasFocus());
    QVERIFY(!dock->findChild<QListWidget*>("tagChoices")->isHidden());
    QTest::keyClick(tags, Qt::Key_Escape);
    QTRY_VERIFY(!dock->findChild<QLineEdit*>("tagInput"));
    const auto number = "field-" + QString::fromStdString(drafts->definitions[0]["id"].get<std::string>());
    if (auto* add = dock->findChild<QPushButton*>("fill-" + number)) add->click();
    else begin(number);
    auto* invalid = dock->findChild<QLineEdit*>(number);
    QVERIFY(invalid);
    invalid->setText("abc");
    QTest::keyClick(invalid, Qt::Key_Return);
    QVERIFY(!dock->findChild<QLabel*>(number + "Error")->isHidden());
    action(w, "asset.edit_details")->trigger();
    QVERIFY(!w.findChild<QWidget*>("detailsWindow"));
    chooseRow(c, 0);
    QCOMPARE(c->selectedAsset(), b);
    dock->hide();
    QVERIFY(!w.close());
    QVERIFY(dock->isVisible());
    QVERIFY(w.findChild<QLabel*>("warning")->text().contains("cannot be saved"));
    QCOMPARE(invalid->text(), "abc");
    QTest::keyClick(invalid, Qt::Key_Escape);
    QTRY_VERIFY(!dock->findChild<QLineEdit*>(number));
    begin("description");
    dock->findChild<QPlainTextEdit*>("inlineDescription")->setPlainText("From the dock");
    action(w, "asset.edit_details")->trigger();
    auto* editor = w.findChild<QWidget*>("detailsWindow");
    QVERIFY(editor && editor->isVisible());
    QTRY_VERIFY(!dock->findChild<QPlainTextEdit*>("inlineDescription"));
    QCOMPARE(editor->findChild<QPlainTextEdit*>("inlineDescription")->toPlainText(), "From the dock");
    begin("title");
    auto* title = editor->findChild<QLineEdit*>("inlineTitle");
    QTRY_VERIFY(title->hasFocus());
    QVERIFY(!dock->findChild<QLineEdit*>("inlineTitle"));
    title->setText("From the window");
    QTest::keyClick(title, Qt::Key_Return);
    QTRY_COMPARE(dock->findChild<QLabel*>("value-title")->text(), "From the window");
    QTRY_COMPARE(drafts->changeCount(b), size_t(2));
    editor->findChild<QPushButton*>("previousAsset")->click();
    QTRY_VERIFY_WITH_TIMEOUT(c->selectedAsset() == a && editor->findChild<QLineEdit*>("inlineTitle"), 30000);
    QCOMPARE(drafts->changeCount(b), size_t(2));
    editor->findChild<QPushButton*>("nextAsset")->click();
    QTRY_VERIFY_WITH_TIMEOUT(c->selectedAsset() == b && editor->findChild<QLineEdit*>("inlineTitle"), 30000);
    QCOMPARE(editor->findChild<QLineEdit*>("inlineTitle")->text(), "From the window");
    editor->findChild<QLineEdit*>("inlineLicense")->setText("Kept on close");
    editor->resize(710, 550);
    editor->findChild<QPushButton*>("editorClose")->click();
    QTRY_COMPARE(drafts->changeCount(b), size_t(3));
    QVERIFY(!editor->isVisible());
    drafts->writeAll();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 60000);
    auto after = session->details(b.toStdString());
    QVERIFY(after);
    QCOMPARE(after->at("revision").get<int>(), before->at("revision").get<int>() + 1);
    const auto& m = after->at("asset").at("metadata");
    QVERIFY(m.at("title") == "From the window" && m.at("description") == "From the dock");
    QVERIFY(m.at("license").at("name") == "Kept on close");
    QVERIFY(w.close());
    QTRY_VERIFY(w.ready());
    MainWindow again(options);
    again.show();
    QTRY_VERIFY(again.ready());
    again.openLibrary(lib);
    c = again.findChild<Catalog*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
    chooseRow(c, 0);
    QTRY_VERIFY_WITH_TIMEOUT(again.findChild<QPushButton*>("editDetails"), 30000);
    again.findChild<QPushButton*>("editDetails")->click();
    editor = again.findChild<QWidget*>("detailsWindow");
    QVERIFY(editor);
    QCOMPARE(editor->size(), QSize(710, 550));
    auto* queue = again.findChild<DraftQueue*>();
    QTRY_VERIFY(queue->editable());
    auto* next = editor->findChild<QPushButton*>("nextAsset");
    const auto origin = c->selectedAsset();
    auto* url = editor->findChild<QLineEdit*>("link-0");
    QVERIFY(url && next);
    url->setText("relative");
    next->click();
    QCOMPARE(c->selectedAsset(), origin);
    QCOMPARE(url->text(), "relative");
    QTest::keyClick(url, Qt::Key_Escape);
    editor->findChild<QLineEdit*>("inlineTitle")->setText("Automatic");
    QSignalSpy committed(queue, &DraftQueue::committed);
    if (again.settings().data.write_changes == "manual") {
      QTimer::singleShot(0, &again, [] {
        auto* dialog = QApplication::activeModalWidget();
        dialog->findChild<QComboBox*>("writeTiming")->setCurrentIndex(0);
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
      });
      action(again, "file.settings")->trigger();
    }
    QCOMPARE(again.settings().data.write_changes, "on_leave");
    next->click();
    QTRY_VERIFY_WITH_TIMEOUT(!committed.isEmpty(), 60000);
    QCOMPARE(committed.first().first().toString(), origin);
    QTRY_VERIFY_WITH_TIMEOUT(!queue->hasChanges() && c->model->rowCount() == 4 && c->selectedAsset() != origin, 60000);
    chooseRow(c, 0);
    chooseRow(c, 1, true);
    QTRY_VERIFY(!editor->findChild<QLineEdit*>("inlineTitle"));
    QTRY_VERIFY(editor->findChild<QLabel*>("editorReason")->text().contains("Select one"));
    c->selection->clearSelection();
    QTRY_VERIFY(editor->findChild<QLabel*>("editorReason")->isVisible());
    QVERIFY(again.close());
  }

  // Choosing a suggestion adds that tag only, not the typed part of it.
  void editorTagChoice() {
    using J = nlohmann::json;
    QTemporaryDir dir(qEnvironmentVariable("AM_DETAILS_SHOTS") + "/choice-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES"), false, false, false, true, true));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->definitions.size() == 11, 30000);
    chooseRow(c, 0);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("row-title"), 30000);
    const auto id = c->selectedAsset().toStdString();
    auto session = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto before = session->details(id);
    QVERIFY(before);
    auto tags = [&] {
      const auto shown = drafts->overlay(*before);
      return shown.at("asset").at("metadata").value("tags", J::array());
    };
    const auto original = tags();
    std::vector<std::string> fresh;
    for (const auto& t : drafts->choices.tags)
      if (t.display.size() > 2 && std::ranges::find(original, J(t.display)) == original.end()) fresh.push_back(t.display);
    QVERIFY(!fresh.empty());
    auto choose = [&](QWidget* form, const std::string& tag, bool mouse) {
      auto* input = form->findChild<QLineEdit*>("tagInput");
      input->setFocus();
      QTRY_VERIFY(input->hasFocus());
      QTest::keyClicks(input, QString::fromStdString(tag).left(2));
      auto* list = form->findChild<QListWidget*>("tagChoices");
      QTRY_VERIFY(list->isVisible());
      int row = 0;
      while (row < list->count() && list->item(row)->data(Qt::UserRole).toString().toStdString() != tag) ++row;
      QVERIFY(row < list->count());
      if (mouse) {
        // Until the form is laid out the list has no height and a click misses it.
        auto at = [&] { return list->visualItemRect(list->item(row)).center(); };
        QTRY_VERIFY(list->viewport()->height() > 0);
        list->scrollToItem(list->item(row));
        QTRY_VERIFY(list->viewport()->rect().contains(at()));
        QTRY_COMPARE(form->childAt(list->viewport()->mapTo(form, at())), list->viewport());
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, at());
      } else {
        QTest::keyClick(input, Qt::Key_Down);
        list->setCurrentRow(row);
        QTest::keyClick(list, Qt::Key_Return);
      }
      QTRY_VERIFY(list->isHidden());
      QVERIFY(form->findChild<QLineEdit*>("tagInput")->text().isEmpty());
      QVERIFY(form->findChild<QLineEdit*>("tagInput")->hasFocus());
    };
    auto expected = original;
    expected.push_back(fresh.front());
    action(w, "asset.edit_details")->trigger();
    auto* editor = w.findChild<QWidget*>("detailsWindow");
    QVERIFY(editor);
    editor->activateWindow();
    for (bool mouse : {true, false}) {
      choose(editor, fresh.front(), mouse);
      if (QTest::currentTestFailed()) return;
      QTRY_COMPARE(tags(), expected);
      // Leaving the field afterwards must not add anything either.
      editor->findChild<QLineEdit*>("inlineTitle")->setFocus();
      QApplication::processEvents();
      QCOMPARE(tags(), expected);
      drafts->discard(QString::fromStdString(id));
      QTRY_COMPARE(tags(), original);
      QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    }
    QVERIFY(editor->close());
  }
  void editorWindow() {
    using J = nlohmann::json;
    const auto shots = qEnvironmentVariable("AM_DETAILS_SHOTS");
    QTemporaryDir dir(shots + "/window-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES"), false, false, false, true, true));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->definitions.size() == 11, 30000);
    int index = 0;
    while (index < 4 && c->model->row(index).title != "Chair 0") ++index;
    QVERIFY(index < 4);
    chooseRow(c, index);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("row-title"), 30000);
    const auto id = c->selectedAsset().toStdString();
    auto session = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto before = session->details(id);
    QVERIFY(before);
    action(w, "asset.edit_details")->trigger();
    auto* editor = w.findChild<QWidget*>("detailsWindow");
    QVERIFY(editor && editor->isWindow() && !editor->isModal());
    QCOMPARE(editor->size(), QSize(900, 700));
    w.findChild<QPushButton*>("editDetails")->click();
    QCOMPARE(w.findChildren<QWidget*>("detailsWindow").size(), 1);
    auto shot = [&](QString name) {
      QApplication::processEvents();
      QVERIFY(editor->grab().save(shots + "/" + name + ".png"));
    };
    action(w, "theme.light")->trigger();
    QTRY_VERIFY(w.ready());
    shot("light");
    // The form takes the height that its actual width needs, without gaps.
    auto* tagRow = editor->findChild<QWidget*>("tagChips");
    QCOMPARE(tagRow->height(), tagRow->heightForWidth(tagRow->width()));
    action(w, "theme.dark")->trigger();
    QTRY_VERIFY(w.ready());
    shot("dark");
    editor->resize(640, 480);
    QCOMPARE(editor->size(), QSize(640, 480));
    shot("small");
    auto line = [&](QString key) { return editor->findChild<QLineEdit*>(key); };
    auto add = [&](QString key) {
      auto* b = editor->findChild<QPushButton*>("addValue-" + key);
      QVERIFY2(b, qPrintable(key));
      b->click();
    };
    line("inlineTitle")->setText("Edited chair");
    editor->findChild<QPlainTextEdit*>("inlineDescription")->setPlainText("");
    line("author-0")->setText("Ann");
    line("role-0")->setText("Artist");
    line("inlineLicense")->setText("Studio license");
    line("inline-license.spdx")->setText("Apache-2.0");
    line("inline-license.url")->setText("https://example.invalid/license");
    editor->findChild<QPlainTextEdit*>("inline-license.notice")->setPlainText("Two\nlines");
    auto* files = editor->findChild<QComboBox*>("inline-license.file_ref");
    QVERIFY(files && files->findText("side.png") > 0);
    files->setCurrentIndex(files->findText("side.png"));
    const auto ref = files->currentData().toString().toStdString();
    line("link-0")->setText("https://example.invalid/new");
    line("rel-0")->setText("bad key");
    editor->findChild<QDateEdit*>("inline-dates.published")->setDate(QDate(2025, 3, 4));
    add("dates.acquired");
    editor->findChild<QDateEdit*>("inline-dates.acquired")->setDate(QDate(2025, 6, 7));
    editor->findChild<QPushButton*>("editorWrite")->click();
    QTRY_VERIFY(!editor->findChild<QPushButton*>("fieldError")->isHidden());
    QVERIFY(!editor->close());
    editor->findChild<QPushButton*>("fieldError")->click();
    QTRY_VERIFY(line("rel-0")->hasFocus());
    line("rel-0")->setText("project-page");
    auto* tags = line("tagInput");
    tags->setFocus();
    tags->setText("Fresh");
    QTest::keyClick(tags, Qt::Key_Return);
    QTRY_VERIFY(editor->findChild<QPushButton*>("undo-tags") && editor->findChild<QPushButton*>("undo-tags")->isVisible());
    QCOMPARE(line("tagInput"), tags);
    QVERIFY(tags->hasFocus());
    auto* tree = editor->findChild<QTreeWidget*>("categoryTree");
    QVERIFY(tree && tree->topLevelItemCount());
    tree->topLevelItem(0)->setCheckState(0, Qt::Checked);
    QTRY_VERIFY(editor->findChild<QPushButton*>("undo-categories") && editor->findChild<QPushButton*>("undo-categories")->isVisible());
    QCOMPARE(editor->findChild<QTreeWidget*>("categoryTree"), tree);
    std::map<std::string, J> expected;
    for (const auto& def : drafts->definitions) {
      const auto name = def.at("id").get<std::string>();
      const auto type = def.at("type").get<std::string>();
      const auto key = "field-" + QString::fromStdString(name);
      if (type != "decimal") add(key);
      auto& value = expected[name];
      if (type == "date") {
        editor->findChild<QDateEdit*>(key)->setDate(QDate(2027, 4, 5));
        value = "2027-04-05";
      } else if (type == "text") {
        editor->findChild<QPlainTextEdit*>(key)->setPlainText("First\nSecond");
        value = "First\nSecond";
      } else if (type == "multi_enum") {
        editor->findChild<QListWidget*>(key)->item(1)->setCheckState(Qt::Checked);
        value = J::array({"wood"});
      } else if (type == "enum" || type == "boolean" || type == "file_ref") {
        auto* combo = editor->findChild<QComboBox*>(key);
        QVERIFY(combo);
        combo->setCurrentIndex(type == "boolean" ? 2 : type == "enum" ? 1 : combo->findText("side.png"));
        value = type == "boolean" ? J(false) : type == "enum" ? J("resin") : J(ref);
      } else {
        value = type == "integer" ? "0" : type == "decimal" ? "320.5" : type == "url" ? "https://example.invalid/" :
                type == "datetime" ? "2026-01-01T12:30:00Z" : "Caption";
        QVERIFY(line(key));
        if (type == "datetime") {
          line(key)->setText("2026-01-01T12:30:00");
          QTest::keyClick(line(key), Qt::Key_Return);
          QTRY_VERIFY(editor->findChild<QPushButton*>("fieldError")->isVisible());
          QVERIFY(!editor->close());
          QCOMPARE(line(key)->text(), "2026-01-01T12:30:00");
        }
        line(key)->setText(QString::fromStdString(value.get<std::string>()));
      }
    }
    editor->activateWindow();
    QTRY_VERIFY(editor->isActiveWindow());
    QTest::keyClick(editor, Qt::Key_S, Qt::ControlModifier);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 60000);
    auto after = session->details(id);
    QVERIFY(after);
    QCOMPARE(after->at("revision").get<int>(), before->at("revision").get<int>() + 1);
    const auto& m = after->at("asset").at("metadata");
    QVERIFY(m.at("title") == "Edited chair" && m.at("description") == "");
    QVERIFY(m.at("authors")[0].at("id") == before->at("asset").at("metadata").at("authors")[0].at("id"));
    QVERIFY(m.at("authors")[0].at("name") == "Ann" && m.at("authors")[0].at("role") == "Artist");
    const J license{{"name", "Studio license"}, {"spdx", "Apache-2.0"}, {"notice", "Two\nlines"},
                    {"url", "https://example.invalid/license"}, {"file_ref", ref}};
    QVERIFY(m.at("license") == license);
    QVERIFY(m.at("dates").at("published") == "2025-03-04" && m.at("dates").at("acquired") == "2025-06-07");
    QVERIFY(m.at("links")[0].at("rel") == "project-page" && m.at("links")[0].at("url") == "https://example.invalid/new");
    QVERIFY(m.at("tags").back() == "Fresh" && m.at("categories").size() == 2);
    QCOMPARE(m.at("custom_values").size(), expected.size());
    for (const auto& value : m.at("custom_values")) {
      const auto fieldId = value.at("field_id").get<std::string>();
      QVERIFY2(expected.at(fieldId) == value.at("value"), fieldId.c_str());
      const auto key = "value-field-" + QString::fromStdString(fieldId);
      if (value.at("value") == false || value.at("value") == "0") {
        QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QLabel*>(key), 30000);
        QCOMPARE(w.findChild<QLabel*>(key)->text(), value.at("value") == false ? "False" : "0");
      }
    }
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QLabel*>("value-description") &&
                             w.findChild<QLabel*>("value-description")->text() == "Empty string", 30000);
    // Writing the field under the cursor must not replace its control.
    auto* title = line("inlineTitle");
    editor->activateWindow();
    title->setFocus();
    QTRY_VERIFY(title->hasFocus());
    title->setText("Keep typing");
    title->setCursorPosition(4);
    // The catalog may still be reading the previous write.
    QTRY_VERIFY_WITH_TIMEOUT(editor->findChild<QPushButton*>("editorWrite")->isEnabled(), 30000);
    QTest::keyClick(title, Qt::Key_S, Qt::ControlModifier);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 60000);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QLabel*>("value-title") &&
                             w.findChild<QLabel*>("value-title")->text() == "Keep typing" &&
                             !editor->findChild<QPushButton*>("undo-title")->isVisible(), 30000);
    QCOMPARE(line("inlineTitle"), title);
    QVERIFY(title->hasFocus());
    QCOMPARE(title->cursorPosition(), 4);
    QVERIFY(editor->close());
    // A missing date already shows today, so confirming it stores today.
    auto* panel = w.findChild<QDockWidget*>("details");
    // Rows ignore F2 while the catalog looks up the selection after a write.
    auto opened = [&] {
      if (!panel->findChild<QDateEdit*>("inline-dates.acquired"))
        if (auto* target = panel->findChild<QWidget*>("row-dates.acquired")) QTest::keyClick(target, Qt::Key_F2);
      return panel->findChild<QDateEdit*>("inline-dates.acquired") != nullptr;
    };
    auto edit = [&] { QTRY_VERIFY_WITH_TIMEOUT(opened(), 30000); };
    edit();
    panel->findChild<QPushButton*>("inline-dates.acquiredClear")->click();
    QTRY_VERIFY(panel->findChild<QLabel*>("value-dates.acquired") &&
                panel->findChild<QLabel*>("value-dates.acquired")->text() == "Not set");
    edit();
    const auto today = panel->findChild<QDateEdit*>("inline-dates.acquired")->date();
    QTest::keyClick(panel->findChild<QDateEdit*>("inline-dates.acquired"), Qt::Key_Return);
    QTRY_VERIFY(panel->findChild<QLabel*>("value-dates.acquired") &&
                panel->findChild<QLabel*>("value-dates.acquired")->text() == today.toString(Qt::ISODate));
    drafts->discard(QString::fromStdString(id));
    QVERIFY(w.close());
    QTRY_VERIFY(w.ready());
    app::UserConfig normal, safe;
    const auto settings = read(dir.filePath("config/ui.toml")).toStdString();
    QVERIFY(app::parse_config(File::ui, settings, normal) && !normal.editor_geometry.empty());
    QVERIFY(app::parse_config(File::ui, settings, safe, true) && safe.editor_geometry.empty());
    for (const auto safeMode : {true, false}) {
      const auto path = dir.filePath("config/ui.toml");
      if (!safeMode) {
        auto damaged = QByteArray::fromStdString(settings);
        damaged.replace(QByteArray::fromStdString(normal.editor_geometry), "invalid geometry");
        QVERIFY(write(path, damaged));
      }
      auto options = startup(dir.path());
      options.safe = safeMode;
      MainWindow reopened(options);
      reopened.show();
      QTRY_VERIFY(reopened.ready());
      if (!reopened.hasLibrary()) reopened.openLibrary(lib);
      auto* catalog = reopened.findChild<Catalog*>();
      QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 4, 30000);
      chooseRow(catalog, 0);
      QTRY_VERIFY_WITH_TIMEOUT(reopened.findChild<QPushButton*>("editDetails"), 30000);
      reopened.findChild<QPushButton*>("editDetails")->click();
      auto* form = reopened.findChild<QWidget*>("detailsWindow");
      QVERIFY(form && form->findChild<QLineEdit*>("inlineTitle"));
      QCOMPARE(form->size(), QSize(900, 700));
      if (safeMode) {
        QVERIFY(!form->findChild<QLineEdit*>("inlineTitle")->isEnabled());
        QVERIFY(form->findChild<QLabel*>("editorReason")->text().contains("Safe mode"));
        QVERIFY(!form->findChild<QPushButton*>("editorWrite")->isEnabled());
      }
      QVERIFY(form->close());
      QVERIFY(reopened.close());
      QTRY_VERIFY(reopened.ready());
      if (safeMode) QCOMPARE(read(path), QByteArray::fromStdString(settings));
    }
  }

  void detailRows() {
    const auto shots = qEnvironmentVariable("AM_DETAILS_SHOTS");
    QTemporaryDir dir(shots + "/rows-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES"), false, false, false, true, true));
    MainWindow w(startup(dir.path()));
    w.resize(1280, 900);
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), 30000);
    auto* dock = w.findChild<QDockWidget*>("details");
    w.resizeDocks({dock}, {380}, Qt::Horizontal);
    auto* area = dock->findChild<QScrollArea*>();
    auto find = [&](QString k) { return dock->findChild<QWidget*>("row-" + k); };
    auto shot = [&](QString name) {
      QApplication::processEvents();
      QVERIFY(area->widget()->grab().save(shots + "/" + name + ".png"));
    };
    auto selectChair = [c](QString title) {
      for (int n = 0; n < c->model->rowCount(); ++n)
        if (c->model->row(n).title == title) { chooseRow(c, n); return; }
      QFAIL("Missing fixture");
    };
    selectChair("Chair 0");
    QTRY_VERIFY_WITH_TIMEOUT(find("description"), 30000);
    shot("filled");
    auto rows = dock->findChildren<QWidget*>(QRegularExpression("^row-"));
    QVERIFY(rows.size() >= 10);
    for (auto* r : rows) {
      QVERIFY(!r->accessibleName().isEmpty());
      QTest::mouseClick(r, Qt::LeftButton);
      QTest::keyClicks(r, "random");
      QWheelEvent wheel({}, {}, {}, QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
      QApplication::sendEvent(r, &wheel);
    }
    QVERIFY(dock->findChildren<QLineEdit*>().empty());
    QVERIFY(dock->findChildren<QPlainTextEdit*>().empty());
    QVERIFY(dock->findChildren<QComboBox*>().empty());
    QVERIFY(dock->findChildren<QListWidget*>().empty());
    QVERIFY(dock->findChildren<QTreeWidget*>().empty());
    QVERIFY(!drafts->hasChanges());
    w.activateWindow();
    QTRY_VERIFY(w.isActiveWindow());
    find("title")->setFocus();
    QTest::keyClick(find("title"), Qt::Key_Down);
    QTRY_VERIFY(find("tags")->hasFocus());
    QTest::mouseDClick(dock->findChild<QLabel*>("value-title"), Qt::LeftButton);
    auto* title = dock->findChild<QLineEdit*>("inlineTitle");
    QVERIFY(title);
    title->setText("Pending");
    shot("row");
    QTRY_VERIFY(title->hasFocus());
    find("tags")->setFocus();
    QTRY_VERIFY(dock->findChild<QPushButton*>("undo-title"));
    dock->findChild<QPushButton*>("undo-title")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    selectChair("Chair 1");
    QTRY_VERIFY_WITH_TIMEOUT(find("title") && !find("description"), 30000);
    QVERIFY(!dock->findChild<QToolButton*>("section-description"));
    auto* toggle = dock->findChild<QToolButton*>("section-missing");
    QVERIFY(toggle && toggle->arrowType() == Qt::RightArrow);
    toggle->click();
    shot("sparse");
    auto* add = dock->findChild<QPushButton*>("fill-description");
    QVERIFY(add && add->isVisible());
    add->click();
    auto* text = dock->findChild<QPlainTextEdit*>("inlineDescription");
    QVERIFY(text && text->isVisible());
    text->setPlainText("Cancel this");
    QTest::keyClick(text, Qt::Key_Escape);
    QTRY_VERIFY(!dock->findChild<QToolButton*>("section-description"));
    QVERIFY(!drafts->hasChanges());
    dock->findChild<QPushButton*>("fill-description")->click();
    text = dock->findChild<QPlainTextEdit*>("inlineDescription");
    QVERIFY(text);
    QTest::keyClicks(text, "One");
    QTest::keyClick(text, Qt::Key_Return, Qt::ShiftModifier);
    QTest::keyClicks(text, "Two");
    QTest::keyClick(text, Qt::Key_Return);
    QTRY_VERIFY(dock->findChild<QLabel*>("value-description"));
    QCOMPARE(dock->findChild<QLabel*>("value-description")->text(), "One\nTwo");
    QVERIFY(find("description")->accessibleName().contains("Not written"));
    auto* undo = dock->findChild<QPushButton*>("undo-description");
    QVERIFY(undo);
    undo->click();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges() && !find("description"), 30000);
    find("tags")->setFocus();
    auto* pencil = dock->findChild<QToolButton*>("edit-tags");
    QTRY_VERIFY(pencil->isVisible());
    pencil->click();
    auto* tags = dock->findChild<QLineEdit*>("tagInput");
    QVERIFY(tags);
    tags->setText("New,Spare");
    QTest::keyClick(tags, Qt::Key_Return);
    QTest::keyClick(tags, Qt::Key_Escape);
    QTRY_VERIFY(!dock->findChild<QLineEdit*>("tagInput"));
    QVERIFY(!drafts->hasChanges());
    selectChair("Chair 0");
    QTRY_VERIFY_WITH_TIMEOUT(find("description") && dock->findChild<QWidget*>("tagChips"), 30000);
    auto* tagRow = find("tags");
    tagRow->customContextMenuRequested({});
    auto* popup = tagRow->findChild<QMenu*>();
    QVERIFY(popup);
    QCOMPARE(entries(popup), QStringList{"Copy value"});
    popup->close();
    QTRY_VERIFY(!QApplication::activePopupWidget());
    QVERIFY(!drafts->hasChanges());
    QVERIFY(w.close());
  }

  void editorChips() {
    const auto shots = qEnvironmentVariable("AM_EDITOR_SHOTS");
    QTemporaryDir dir(shots + "/chips-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES"), false, false, false, true));
    MainWindow w(startup(dir.path()));
    w.resize(1320, 930);
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), 30000);
    int row = 0;
    while (row < 4 && c->model->row(row).title != "Chair 2") ++row;
    QVERIFY(row < 4);
    const auto id = c->model->row(row).id;
    chooseRow(c, row);
    auto* dock = w.findChild<QDockWidget*>("details");
    auto tags = [&] { return dock->findChild<QWidget*>("tagChips"); };
    auto rows = [&](int expected) {
      if (!tags() || tags()->width() < 2) return 0;
      auto* layout = tags()->layout();
      if (layout->count() != expected) return 0;
      QSet<int> tops;
      for (int i = 0; i < layout->count(); ++i) {
        auto* item = layout->itemAt(i)->widget();
        if (!tags()->rect().contains(item->geometry()) || !item->isVisible()) return 0;
        tops.insert(item->y());
        for (auto* b : item->findChildren<QPushButton*>())
          if (b->accessibleName().isEmpty() || !item->rect().contains(b->geometry())) return 0;
      }
      return int(tops.size());
    };
    w.resizeDocks({dock}, {390}, Qt::Horizontal);
    QTRY_VERIFY_WITH_TIMEOUT(rows(20) > 1 && rows(20) < 20, 30000);
    const int normal = rows(20);
    auto shot = [&](QString name) {
      auto* group = dock->findChild<QWidget*>("classificationEditor");
      QVERIFY(group && group->grab().save(shots + "/chips-" + name + ".png"));
    };
    shot("normal");
    w.resizeDocks({dock}, {210}, Qt::Horizontal);
    QTRY_VERIFY(rows(20) > normal && rows(20) < 20);
    shot("narrow");
    QTest::keyClick(dock->findChild<QWidget*>("row-tags"), Qt::Key_F2);
    QTRY_VERIFY(rows(20) > normal);
    auto* first = tags()->findChild<QLabel*>();
    QVERIFY(first && !first->accessibleName().isEmpty());
    first->setFocus();
    QTest::keyClick(first, Qt::Key_Delete);
    QCOMPARE(drafts->changeCount(id), size_t(0));
    dock->findChild<QPushButton*>("confirmRow")->click();
    QTRY_COMPARE(drafts->changeCount(id), size_t(1));
    drafts->discard(id);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    w.resizeDocks({dock}, {420}, Qt::Horizontal);
    c->selectEverything();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("mixedEditor") && rows(21) > 1 && rows(21) < 21, 30000);
    auto* partial = tags()->findChild<QPushButton*>("addMissing");
    QVERIFY(partial && partial->accessibleName().contains("missing"));
    partial->setFocus();
    QTest::keyClick(partial, Qt::Key_Delete);
    auto* undo = w.findChild<QPushButton*>("undoDecision");
    QVERIFY(undo && undo->text().contains("Remove from all"));
    QVERIFY(w.close());
  }

  void editorSelection() {
    QTemporaryDir dir(qEnvironmentVariable("AM_EDITOR_SHOTS") + "/mixed-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY(w.ready());
    manualMode(w);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), 30000);
    auto session = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto a = session->details(c->model->row(0).id.toStdString());
    auto b = session->details(c->model->row(1).id.toStdString());
    QVERIFY(a && b);
    const am::metadata::Request brass{"tag", "add", {}, {{"value", "Brass"}}, {}, {}};
    QVERIFY(drafts->add(*a, brass).isEmpty());
    c->selectEverything();
    auto review = [&] { return w.findChild<QPushButton*>("reviewChanges"); };
    auto total = [&] { return w.findChild<QLabel*>("selectionChanges")->text(); };
    auto author = [&] { return w.findChild<QLineEdit*>("bulk-authors"); };
    auto tag = [&] { return w.findChild<QLineEdit*>("tagInput"); };
    auto count = [&](const QString& fraction) {
      for (auto* add : w.findChildren<QPushButton*>("addMissing"))
        if (add->text().startsWith("Brass " + fraction)) return true;
      return false;
    };
    QTRY_VERIFY_WITH_TIMEOUT(review() && tag()->isEnabled(), 30000);
    tag()->setText("Brass");
    QTest::keyClick(tag(), Qt::Key_Return);
    QCOMPARE(total(), "4 of 4 will change");
    author()->setText("Unfinished author");
    tag()->setText("New tag");
    QTimer::singleShot(0, &w, [&] {
      auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      QVERIFY(box);
      for (auto* button : box->buttons())
        if (button->text() == "Write and continue") { button->click(); return; }
      box->reject();
      QFAIL("Missing draft confirmation");
    });
    review()->click();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("startBulk") &&
                             w.findChild<QPushButton*>("startBulk")->isEnabled(), 30000);
    w.findChild<QDialog*>("bulkPlan")->reject();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    c->model->stale();
    QTRY_VERIFY_WITH_TIMEOUT(count("1/4"), 30000);
    QCOMPARE(total(), "3 of 4 will change");
    QCOMPARE(author()->text(), "Unfinished author");
    QCOMPARE(tag()->text(), "New tag");
    QVERIFY(review()->isEnabled());
    QVERIFY(drafts->add(*b, brass).isEmpty());
    drafts->writeAll();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    c->model->stale();
    QTRY_VERIFY_WITH_TIMEOUT(count("2/4"), 30000);
    QCOMPARE(total(), "2 of 4 will change");
    QCOMPARE(tag()->text(), "New tag");
    QCOMPARE(author()->text(), "Unfinished author");
    QCOMPARE(w.findChildren<QPushButton*>("undoDecision").size(), 1);
    c->selection->select(c->model->index(0, 0), QItemSelectionModel::Deselect | QItemSelectionModel::Rows);
    QTRY_VERIFY_WITH_TIMEOUT(review() && total() == "0 of 3 will change", 30000);
    QVERIFY(!review()->isEnabled());
    QVERIFY(tag()->text().isEmpty() && author()->text().isEmpty());
    QVERIFY(w.close());
  }

  void editorInput() {
    QTemporaryDir dir(qEnvironmentVariable("AM_EDITOR_SHOTS") + "/input-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES"), false, false, false, true));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.resize(1280, 850);
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(drafts->editable() && drafts->definitions.size() == 2, 30000);
    manualMode(w);
    w.activateWindow();
    auto description = [&] { return w.findChild<QPlainTextEdit*>("inlineDescription"); };
    auto line = [&](QString id) { return w.findChild<QLineEdit*>(id); };
    auto edit = [&](const QString& value) {
      description()->setFocus();
      description()->setPlainText(value);
      auto cursor = description()->textCursor();
      cursor.setPosition(6);
      cursor.setPosition(2, QTextCursor::KeepAnchor);
      description()->setTextCursor(cursor);
    };
    const auto a = c->model->row(0).id, b = c->model->row(1).id;
    chooseRow(c, 0);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"), 30000);
    w.findChild<QPushButton*>("editDetails")->click();
    auto* editor = w.findChild<QWidget*>("detailsWindow");
    QVERIFY(editor && description());
    QTRY_VERIFY(editor->isActiveWindow());
    QString deadline;
    for (const auto& def : drafts->definitions)
      if (def.at("type") == "date") deadline = "field-" + QString::fromStdString(def.at("id").get<std::string>());
    auto* addDate = editor->findChild<QPushButton*>("addValue-" + deadline);
    QVERIFY(addDate);
    addDate->click();
    auto* date = editor->findChild<QDateEdit*>(deadline);
    QVERIFY(date);
    date->setFocus();
    QCOMPARE(date->date(), QDate::currentDate());
    line("inlineTitle")->setFocus();
    QVERIFY(!drafts->hasChanges());
    edit("First description");
    chooseRow(c, 1);
    QTRY_COMPARE(drafts->changeCount(a), size_t(1));
    QTRY_VERIFY_WITH_TIMEOUT(description() && c->selectedAsset() == b, 30000);
    QCOMPARE(description()->toPlainText(), "Oak dining chair");
    // Start A's real write, then type in B before processing its completion.
    bool written = false, reloaded = false;
    connect(drafts, &DraftQueue::committed, this, [&](QString id) { written |= id == a; });
    connect(drafts, &DraftQueue::changed, this, [&](QString id) { if (written && id.isEmpty()) reloaded = true; });
    drafts->writeAll();
    edit("Second description");
    QTRY_VERIFY_WITH_TIMEOUT(reloaded, 30000);
    QCoreApplication::processEvents();
    QTRY_VERIFY(description() && description()->hasFocus());
    QCOMPARE(description()->toPlainText(), "Second description");
    QCOMPARE(description()->textCursor().position(), 2);
    QCOMPARE(description()->textCursor().anchor(), 6);
    QTRY_COMPARE(drafts->changeCount(b), size_t(0));
    // Send a separate action without first leaving the description.
    line("tagInput")->setText("Handmade");
    QTest::keyClick(line("tagInput"), Qt::Key_Return);
    QTRY_VERIFY(w.findChild<QLabel*>("draftSummary"));
    QCOMPARE(description()->toPlainText(), "Second description");
    line("tagInput")->setFocus();
    QTRY_COMPARE(drafts->changeCount(b), size_t(2));
    QTest::keyClicks(line("tagInput"), "woo");
    line("tagInput")->setSelection(2, -1);
    QSignalSpy ready(c->inspector, &Inspector::detailsReady);
    c->model->stale();
    QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty(), 30000);
    QCOMPARE(line("tagInput")->text(), "woo");
    QCOMPARE(line("tagInput")->selectedText(), "o");
    QCOMPARE(line("tagInput")->cursorPosition(), 1);
    QVERIFY(line("tagInput")->hasFocus());
    QVERIFY(!w.findChild<QListWidget*>("tagChoices")->isHidden());
    QTest::keyClick(line("tagInput"), Qt::Key_Escape);
    editor->findChild<QPushButton*>("add-authors")->click();
    auto* author = line("author-1");
    QVERIFY(author);
    author->setFocus();
    author->setText("Jo");
    author->setCursorPosition(1);
    reloaded = false;
    drafts->reloadValues();
    QTRY_VERIFY_WITH_TIMEOUT(reloaded, 30000);
    QCoreApplication::processEvents();
    QVERIFY(line("author-1") && line("author-1")->hasFocus());
    QCOMPARE(line("author-1")->text(), "Jo");
    QCOMPARE(line("author-1")->cursorPosition(), 1);
    line("author-0")->setFocus();
    line("author-0")->setText("Anna");
    line("inlineTitle")->setFocus();
    QTRY_VERIFY(line("author-1") && line("author-1")->text() == "Jo");
    QCOMPARE(line("author-0")->text(), "Anna");

    QString number;
    for (const auto& def : drafts->definitions)
      if (def.at("type") == "decimal") number = "field-" + QString::fromStdString(def.at("id").get<std::string>());
    auto startNumber = [&] {
      if (auto* add = editor->findChild<QPushButton*>("addValue-" + number)) add->click();
      QTRY_VERIFY(line(number) && line(number)->isVisible());
    };
    startNumber();
    const auto count = drafts->changeCount(b);
    line(number)->setFocus();
    QTRY_VERIFY(line(number)->hasFocus());
    line(number)->setText("abc");
    line(number + "Unit")->setFocus();
    line(number + "Unit")->setText("cm");
    QTRY_COMPARE(drafts->changeCount(b), count);
    line("inlineTitle")->setFocus();
    QTRY_VERIFY(!w.findChild<QLabel*>(number + "Error")->isHidden());
    QCOMPARE(line(number)->text(), "abc");
    chooseRow(c, 0);
    QCOMPARE(c->selectedAsset(), b);
    QVERIFY(!editor->close());
    QVERIFY(!w.close());
    QVERIFY(editor->isVisible() && !editor->findChild<QPushButton*>("fieldError")->isHidden());
    QCOMPARE(line(number)->text(), "abc");
    QTest::keyClick(line(number), Qt::Key_Escape);
    startNumber();
    QTRY_COMPARE(drafts->changeCount(b), count);
    line(number)->setFocus();
    line(number)->setText("57");
    line(number + "Unit")->setFocus();
    line(number + "Unit")->setText("mm");
    QTRY_COMPARE(drafts->changeCount(b), count);
    line("inlineTitle")->setFocus();
    QTRY_COMPARE(drafts->changeCount(b), count + 1);
    edit("Written with cursor in field");
    QTRY_VERIFY(action(w, "edit.write")->isEnabled());
    action(w, "edit.write")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    auto session = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto first = session->details(a.toStdString()), second = session->details(b.toStdString());
    QVERIFY(first && second);
    QVERIFY(first->at("asset").at("metadata").at("description") == "First description");
    const auto& m = second->at("asset").at("metadata");
    QVERIFY(m.at("description") == "Written with cursor in field");
    QVERIFY(m.at("authors").at(1).at("name") == "Jo");
    QVERIFY(m.at("custom_values").at(0).at("value") == "57");
    QVERIFY(m.at("custom_values").at(0).at("unit") == "mm");
    QCOMPARE(m.at("custom_values").size(), size_t(1));

    QTRY_VERIFY_WITH_TIMEOUT(c->selectedAsset() == b && c->inspector->canEdit() && description(), 30000);
    edit("Close with focus");
    QTRY_VERIFY_WITH_TIMEOUT(editor->findChild<QPushButton*>("editorWrite")->isEnabled(), 30000);
    QTimer answer;
    connect(&answer, &QTimer::timeout, &w, [&] {
      if (auto* prompt = w.findChild<QMessageBox*>("draftDecision")) {
        answer.stop();
        prompt->reject();
      }
    });
    answer.start(10);
    QVERIFY(!w.close());
    QTRY_COMPARE(drafts->changeCount(b), size_t(1));
    drafts->discard(b);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    QVERIFY(w.close());
  }

  void editorLicense() {
    QTemporaryDir dir(qEnvironmentVariable("AM_EDITOR_SHOTS") + "/license-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES"), false, false, false, true));
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY(w.ready());
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
    chooseRow(c, 0);
    const auto id = c->model->row(0).id;
    QTRY_VERIFY_WITH_TIMEOUT(drafts->editable() && w.findChild<QWidget*>("row-license.name"), 30000);
    auto detail = [&](QString k) { return w.findChild<QLabel*>("value-license." + k)->text(); };
    QCOMPARE(detail("spdx"), "MIT");
    QCOMPARE(detail("notice"), "Studio");
    QCOMPARE(detail("url"), "https://example.invalid/terms");
    QCOMPARE(detail("file_ref"), "chair.obj");
    auto start = [&] {
      QTest::keyClick(w.findChild<QWidget*>("row-license.name"), Qt::Key_F2);
      return w.findChild<QLineEdit*>("inlineLicense");
    };
    auto* edit = start();
    QVERIFY(edit);
    edit->selectAll();
    QTest::keyClicks(edit, "MIT");
    QTest::keyClick(edit, Qt::Key_Return);
    QTRY_VERIFY(!w.findChild<QLineEdit*>("inlineLicense"));
    QVERIFY(!drafts->hasChanges());
    edit = start();
    QVERIFY(edit);
    edit->selectAll();
    QTest::keyClicks(edit, "CC BY 4.0");
    QTest::keyClick(edit, Qt::Key_Return);
    auto session = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto original = session->details(id.toStdString());
    QVERIFY(original);
    const auto license = drafts->overlay(*original).at("asset").at("metadata").at("license");
    QCOMPARE(license.size(), size_t(5));
    QVERIFY(license.at("notice") == "Studio" && license.at("spdx") == "MIT");
    QVERIFY(license.at("name") == "CC BY 4.0");
    QTRY_VERIFY(w.findChild<QLabel*>("value-license.name"));
    QCOMPARE(detail("name"), "CC BY 4.0");
    QVERIFY(!w.findChild<QLabel*>("licenseWarning"));
    drafts->discard(id);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    QVERIFY(w.close());
  }

  void editDraft() {
    struct Events final : am::log::Sink {
      std::atomic_int opened{}, reads{}, cancelled{}, writes{};
      am::log::Level min_level() const noexcept override { return am::log::Level::info; }
      void write(const am::log::Record& event) noexcept override {
        if (event.event == "library.open") {
          if (event.component == "gui") ++opened;
          for (const auto& f : event.fields)
            if (auto* mode = std::get_if<std::string>(&f.value); f.key == "mode" && mode && *mode == "read_only") ++reads;
        }
        if ((event.event == "asset.error" || event.event == "catalog.error") && event.error &&
            event.error->message_id == "am.cancelled") ++cancelled;
        if (event.event == "draft.write")
          for (const auto& f : event.fields)
            if (auto* bytes = std::get_if<std::uint64_t>(&f.value); f.key == "zip_bytes" && bytes && *bytes) ++writes;
      }
    };
    auto events = std::make_shared<Events>();
    const auto shots = qEnvironmentVariable("AM_EDIT_SHOTS");
    QTemporaryDir dir(shots + "/draft-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    auto options = startup(dir.path());
    std::atomic_int polls{};
    options.beforeInspect = [&] { ++polls; };
    MainWindow w(options);
    w.resize(1320, 880);
    w.show();
    QTRY_VERIFY(w.ready());
    am::log::set_sink(events);
    auto restoreSink = qScopeGuard([] { am::log::set_sink({}); });
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    auto* pane = c->inspector;
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
    QSignalSpy ready(pane, &Inspector::imageReady);
    c->selection->setCurrentIndex(c->model->index(0, 0), QItemSelectionModel::ClearAndSelect);
    QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty() && drafts->editable(), 30000);
    const auto id = c->model->row(0).id;
    auto before = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(before);
    auto baseline = before->details(id.toStdString());
    QVERIFY(baseline);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->choices.tags.empty() && w.findChild<QWidget*>("row-title"), 30000);
    auto begin = [&](QString k) {
      if (auto* add = w.findChild<QPushButton*>("fill-" + k)) {
        auto* toggle = w.findChild<QToolButton*>("section-missing");
        if (toggle->arrowType() == Qt::RightArrow) toggle->click();
        add->click();
        return;
      }
      QTRY_VERIFY(w.findChild<QWidget*>("row-" + k));
      auto* target = w.findChild<QWidget*>("row-" + k);
      QVERIFY(target);
      QTest::keyClick(target, Qt::Key_F2);
    };
    begin("title");
    auto* title = w.findChild<QLineEdit*>("inlineTitle");
    title->setFocus();
    QTest::keyClick(title, Qt::Key_F2);
    QCOMPARE(title->selectedText(), title->text());
    const auto previousTitle = title->text();
    QTest::keyClicks(title, "Unconfirmed");
    QTest::keyClick(title, Qt::Key_Escape);
    QTRY_VERIFY(!w.findChild<QLineEdit*>("inlineTitle"));
    QCOMPARE(w.findChild<QLabel*>("value-title")->text(), previousTitle);
    begin("tags");
    QVERIFY(!drafts->hasChanges());
    auto* tags = w.findChild<QLineEdit*>("tagInput");
    QVERIFY(tags);
    QTest::keyClicks(tags, "wood");
    auto* choices = w.findChild<QListWidget*>("tagChoices");
    QVERIFY(choices && choices->count() >= 2);
    QVERIFY(choices->item(0)->text().contains("Wood") && choices->item(0)->text().contains("not in dictionary"));
    QVERIFY(choices->item(1)->text().contains("Keep"));
    QVERIFY(w.findChild<QWidget*>("classificationEditor")->grab().save(shots + "/classification.png"));
    tags->setText("Alpha,Beta,Alpha");
    QTest::keyClick(tags, Qt::Key_Return);
    QCOMPARE(drafts->changeCount(id), size_t(0));
    QTest::keyClick(tags, Qt::Key_Return);
    QTRY_COMPARE(drafts->changeCount(id), size_t(2));
    begin("tags");
    auto chip = [&]() -> QPushButton* {
      for (auto* b : w.findChildren<QPushButton*>("chipAction"))
        if (b->accessibleName() == "Undo Alpha") return b;
      return nullptr;
    };
    QTRY_VERIFY(chip());
    chip()->setFocus();
    QTest::keyClick(chip(), Qt::Key_Delete);
    QTRY_VERIFY(!chip());
    w.findChild<QPushButton*>("confirmRow")->click();
    QTRY_COMPARE(drafts->changeCount(id), size_t(1));
    begin("categories");
    auto* tree = w.findChild<QTreeWidget*>("categoryTree");
    QVERIFY(tree && tree->topLevelItemCount() > 0);
    auto* parent = tree->topLevelItem(0);
    QCOMPARE(parent->checkState(0), Qt::Unchecked);
    QVERIFY(parent->childCount() > 0);
    QCOMPARE(parent->child(0)->checkState(0), Qt::Checked);
    parent->child(0)->setCheckState(0, Qt::Unchecked);
    w.findChild<QPushButton*>("confirmRow")->click();
    QTRY_COMPARE(drafts->changeCount(id), size_t(2));
    drafts->discard(id);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    auto* cover = pane->preview->findChild<QPushButton*>("setCover");
    QTRY_VERIFY(cover->isEnabled());
    cover->click();
    QVERIFY(!cover->isEnabled());
    QCOMPARE(c->model->row(0).edit, AssetRow::Dirty);
    auto layout = CardLayout(QRect(0, 0, 220, 250), w.font(), c->model->row(0), {}, 192, false);
    auto mark = std::ranges::find_if(layout.badges, [](const auto& b) { return b.part == CardLayout::Changes; });
    QVERIFY(mark != layout.badges.end());
    QCOMPARE(layout.hit(mark->box.center()).part, CardLayout::Changes);
    QVERIFY(layout.tooltip(mark->part, c->model->row(0), nullptr).contains("Unsaved"));
    QTRY_VERIFY(w.findChild<QLabel*>("draftSummary"));
    begin("description");
    auto* description = w.findChild<QPlainTextEdit*>("inlineDescription");
    QVERIFY(description);
    description->setPlainText("Oak");
    description->moveCursor(QTextCursor::End);
    QTest::keyClick(description, Qt::Key_Return, Qt::ShiftModifier);
    QTest::keyClicks(description, "Chair");
    QTest::keyClick(description, Qt::Key_Return);
    QVERIFY(drafts->overlay(*baseline).at("asset").at("metadata").at("description") == "Oak\nChair");
    const auto height = QString::fromStdString(drafts->definitions.at(0).at("id").get<std::string>());
    begin("field-" + height);
    auto* number = w.findChild<QLineEdit*>("field-" + height);
    QVERIFY(number);
    auto* unit = w.findChild<QLineEdit*>("field-" + height + "Unit");
    QVERIFY(unit);
    unit->setText("mm");
    number->setText("0");
    QTest::keyClick(number, Qt::Key_Return);
    const auto pendingHeight = drafts->overlay(*baseline).at("asset").at("metadata").at("custom_values").at(0);
    QVERIFY(pendingHeight.at("value") == "0" && pendingHeight.at("unit") == "mm");
    QTRY_VERIFY(!w.findChild<QLineEdit*>("field-" + height));
    editTitle(w, "Draft chair");
    QTRY_VERIFY(pane->heading->text().contains("Draft chair"));
    draftShot(w, shots + "/details.png");
    const auto draftSummary = w.findChild<QLabel*>("draftSummary")->text();
    QVERIFY(draftSummary.contains("Set Height to 0 mm"));
    QVERIFY(draftSummary.contains("Cover · " + pane->files->currentItem()->text(0)));
    c->setSort(AssetListModel::Title, Qt::AscendingOrder);
    QTRY_VERIFY_WITH_TIMEOUT(c->selectionCount() == 1 && w.findChild<QLabel*>("draftSummary"), 30000);
    const int row = c->selection->currentIndex().row();
    QCOMPARE(c->model->row(row).id, id);
    QCOMPARE(c->model->row(row).edit, AssetRow::Dirty);
    QTRY_VERIFY(pane->files->currentItem());
    if (!storageWritable(lib)) {
      action(w, "edit.discard")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
      return;
    }
    QTRY_VERIFY_WITH_TIMEOUT(polls.load() >= 3, 30000);
    QCOMPARE(events->opened.load(), 1);
    QCOMPARE(events->reads.load(), 0);
    QProcess owner;
    owner.start(QCoreApplication::applicationFilePath(), {"--owner", lib});
    QVERIFY(owner.waitForReadyRead(30000));
    QCOMPARE(owner.readLine().trimmed(), "locked");
    c->selection->setCurrentIndex(c->model->index((row + 1) % 4, 0), QItemSelectionModel::ClearAndSelect);
    QTRY_VERIFY_WITH_TIMEOUT(drafts->waiting, 30000);
    QVERIFY(w.findChild<QLabel*>("draftStatus")->text().contains("Waiting for the library"));
    QCOMPARE(c->model->row(row).edit, AssetRow::Writing);
    c->selection->setCurrentIndex(c->model->index(row, 0), QItemSelectionModel::ClearAndSelect);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"), 30000);
    editTitle(w, "Next revision");
    draftShot(w, shots + "/waiting.png");
    owner.write("\n");
    QVERIFY(owner.waitForFinished());
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    auto session = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto data = session->details(id.toStdString());
    QVERIFY(data);
    QVERIFY(data->at("asset").at("metadata").at("title") == "Next revision");
    QVERIFY(w.hasLibrary());
    QCOMPARE(QProcess::execute(qEnvironmentVariable("AM_CLI_EXE"),
                               {"--no-log","tag","dict-set",lib,"external","--json"}), 0);
    QVERIFY(data->contains("primary_preview"));
    QVERIFY(data->at("asset").at("metadata").at("description") == "Oak\nChair");
    QVERIFY(data->at("asset").at("metadata").at("custom_values").at(0).at("value") == "0");
    QVERIFY(events->writes.load() > 0);
    QCOMPARE(events->cancelled.load(), 0);
    QCOMPARE(data->at("revision").get<int>(), baseline->at("revision").get<int>() + 2);
    QTRY_VERIFY_WITH_TIMEOUT(c->selectionCount() == 1 && pane->heading->text().contains("Next revision"), 30000);
    auto thumbnail = [&]() -> QImage {
      for (int n = 0; n < c->model->rowCount(); ++n)
        if (c->model->row(n).id == id && c->model->cover(n)) return c->model->cover(n)->image;
      return {};
    };
    QTRY_VERIFY_WITH_TIMEOUT(!thumbnail().isNull(), 30000);
    const auto previous = thumbnail();
    pane->open(false);
    QTRY_VERIFY(pane->viewer);
    QPointer<Inspector> full = pane->viewer->findChild<Inspector*>();
    QTRY_VERIFY_WITH_TIMEOUT(full && full->files->currentItem(), 30000);
    auto* button = full->preview->findChild<QPushButton*>("setCover");
    QSignalSpy decoded(full, &Inspector::imageReady);
    const auto side = full->files->findItems("side.png", Qt::MatchExactly);
    QCOMPARE(side.size(), 1);
    full->files->setCurrentItem(side.first());
    QTRY_VERIFY_WITH_TIMEOUT(!decoded.isEmpty() && button->isEnabled(), 30000);
    button->click();
    QVERIFY(!button->isEnabled());
    QApplication::processEvents();
    QVERIFY(pane->viewer && pane->viewer->grab().save(shots + "/viewer.png"));
    pane->viewer->close();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    auto latest = session->details(id.toStdString());
    QVERIFY(latest);
    QVERIFY(latest->at("primary_preview") != data->at("primary_preview"));
    QTRY_VERIFY_WITH_TIMEOUT(!thumbnail().isNull() && thumbnail() != previous, 30000);
  }

  void editConflict() {
    const auto shots = qEnvironmentVariable("AM_EDIT_SHOTS");
    QTemporaryDir dir(shots + "/conflict-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow w(startup(dir.path()));
    w.resize(1280, 820);
    w.show();
    QTRY_VERIFY(w.ready());
    QTimer::singleShot(0, &w, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      dialog->findChild<QComboBox*>("writeTiming")->setCurrentIndex(1);
      dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    });
    action(w, "file.settings")->trigger();
    QCOMPARE(w.settings().data.write_changes, "manual");
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
    auto choose = [&](int i) {
      c->selection->setCurrentIndex(c->model->index(i, 0), QItemSelectionModel::ClearAndSelect);
      QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails") && drafts->editable(), 30000);
    };
    choose(0);
    auto id = c->model->row(0).id;
    editTitle(w, "Replacement");
    choose(1);
    QCOMPARE(c->model->row(0).edit, AssetRow::Dirty);
    choose(0);
    if (!storageWritable(lib)) {
      action(w, "edit.discard")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
      return;
    }
    QVERIFY(supportTitle(lib, id));
    action(w, "edit.write")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("draftRetry"), 30000);
    QCOMPARE(c->model->row(0).edit, AssetRow::Failed);
    draftShot(w, shots + "/conflict.png");
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("draftRetry"), 30000);
    w.findChild<QPushButton*>("draftRetry")->click();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() && c->model->row(0).edit == AssetRow::Failed &&
                             w.findChild<QPushButton*>("draftRetry"), 30000);
    answerDraft(w, "Replace and remove the supporting claim", "claim");
    w.findChild<QPushButton*>("draftRetry")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    auto session = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto details = session->details(id.toStdString());
    QVERIFY(details);
    const auto& m = details->at("asset").at("metadata");
    QVERIFY(m.at("title") == "Replacement");
    QVERIFY(m.at("claims").empty());
  }

  void editRecovery() {
    const auto shots = qEnvironmentVariable("AM_EDIT_SHOTS");
    QTemporaryDir dir(shots + "/recovery-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    const auto options = startup(dir.path());
    {
      MainWindow w(options);
      w.show();
      QTRY_VERIFY(w.ready());
      w.openLibrary(lib);
      auto* c = w.findChild<Catalog*>();
      QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
      c->selection->setCurrentIndex(c->model->index(0, 0), QItemSelectionModel::ClearAndSelect);
      QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails") && w.findChild<DraftQueue*>()->editable(), 30000);
      editTitle(w, "Recovered chair");
      QTRY_VERIFY_WITH_TIMEOUT(!w.findChild<DraftQueue*>()->saving(), 30000);
      QVERIFY(QFileInfo::exists(options.configDir + "/drafts.sqlite"));
      QTRY_VERIFY(w.findChild<DraftQueue*>()->canDiscard());
      QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QLabel*>("draftSummary"), 30000);
      answerDraft(w, "Cancel", "close");
      QVERIFY(!w.close());
      // Destroy without accepting closeEvent, as if the process had gone away.
    }
    {
      auto safe = options;
      safe.safe = true;
      MainWindow w(safe);
      w.show();
      QTRY_VERIFY(w.ready());
      if (!w.hasLibrary()) w.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(w.findChild<DraftQueue*>()->hasChanges(), 30000);
      QVERIFY(!action(w, "edit.write")->isEnabled());
      QVERIFY(action(w, "edit.write")->toolTip().contains("Safe mode"));
      QVERIFY(w.close());
    }
    MainWindow w(options);
    w.show();
    bool prompted = false;
    QTimer timer;
    connect(&timer, &QTimer::timeout, &w, [&] {
      if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
        prompted = true;
        box->grab().save(shots + "/recovery.png");
        box->reject();
        timer.stop();
      }
    });
    timer.start(15);
    QTRY_VERIFY(w.ready());
    if (!w.hasLibrary()) w.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(prompted, 30000);
    QVERIFY(w.findChild<DraftQueue*>()->hasChanges());
    answerDraft(w, "Discard");
    QVERIFY(w.close());
    QVERIFY(!w.findChild<DraftQueue*>()->hasChanges());
  }

  void imageNavigation() {
    const auto shots = qEnvironmentVariable("AM_LAYOUT_SHOTS");
    QTemporaryDir dir(shots + "/images-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES"), true));
    MainWindow win(startup(dir.path()));
    win.resize(1200, 840);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    auto* catalog = win.findChild<Catalog*>();
    auto* inspector = catalog->inspector;
    win.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 4, 30000);
    const auto assets = snapshot(lib + "/assets");
    const auto index = read(lib + "/.am/index.sqlite");
    const QString raw = QStringLiteral("<b>деталь🔥\n\u202e.jpg");
    const QString shown = QStringLiteral("<b>деталь🔥U+000AU+202E.jpg");
    QSignalSpy ready(inspector, &Inspector::imageReady);
    catalog->selection->setCurrentIndex(catalog->model->index(0, 0), QItemSelectionModel::ClearAndSelect);
    QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty(), 30000);
    const auto check = [&](Inspector* pane) {
      QVERIFY(pane);
      auto* files = pane->files;
      auto* pictures = pane->preview->findChild<QComboBox*>("pictures");
      auto* filter = files->parentWidget()->findChild<QComboBox*>("fileFilter");
      auto buttons = pane->preview->findChildren<QToolButton*>();
      QCOMPARE(buttons.size(), 2);
      auto* prev = buttons.first();
      auto* next = buttons.last();
      for (auto* button : buttons) {
        auto* iface = QAccessible::queryAccessibleInterface(button);
        QVERIFY(iface && iface->role() == QAccessible::Button);
        QCOMPARE(iface->text(QAccessible::Name), button == prev ? "Previous image" : "Next image");
        QCOMPARE(button->toolTip(), button->accessibleName());
        QVERIFY(button->focusPolicy() & Qt::TabFocus);
      }
      QTRY_COMPARE_WITH_TIMEOUT(pictures->count(), 3, 30000);
      QList<QTreeWidgetItem*> images;
      QTreeWidgetItem* model = nullptr;
      for (int i = 0; i < files->topLevelItemCount(); ++i) {
        auto* item = files->topLevelItem(i);
        if (item->text(0).endsWith(".obj")) model = item;
        else images.append(item);
      }
      QCOMPARE(images.size(), 3);
      QVERIFY(model && files->indexOfTopLevelItem(model) > 0 && files->indexOfTopLevelItem(model) < 3);
      QCOMPARE(images[0]->text(0), shown);
      QCOMPARE(pictures->itemText(0), shown);
      const auto tip = images[0]->toolTip(0);
      QVERIFY(tip.contains(QString(205, 'p') + "/" + shown.toHtmlEscaped()));
      QVERIFY(tip.contains("other/alias.jpg"));
      QVERIFY(!tip.contains("<b>") && !tip.contains("content/") && !tip.contains("~12345678"));
      const auto selected = [&](int index) {
        QCOMPARE(files->currentItem(), images[index]);
        QCOMPARE(pictures->currentIndex(), index);
        QCOMPARE(pictures->currentText(), images[index]->text(0));
        QCOMPARE(prev->isEnabled(), index > 0);
        QCOMPARE(next->isEnabled(), index < 2);
      };
      files->setCurrentItem(images[0]);
      selected(0);
      pane->preview->setFocus();
      QTest::keyClick(pane->preview, Qt::Key_Left);
      selected(0);
      next->click();
      selected(1);
      next->click();
      selected(2);
      pictures->setFocus();
      QTest::keyClick(pictures, Qt::Key_Right);
      selected(2);
      prev->click();
      selected(1);
      QTest::keyClick(pictures, Qt::Key_Left);
      selected(0);
      QTest::keyClick(pane->preview, Qt::Key_Right);
      selected(1);
      filter->setCurrentIndex(1);
      files->setCurrentItem(model);
      QCOMPARE(pictures->currentIndex(), -1);
      QVERIFY(prev->isEnabled() && next->isEnabled());
      next->click();
      QCOMPARE(filter->currentIndex(), 0);
      selected(files->indexOfTopLevelItem(model));
      QSignalSpy loaded(pane, &Inspector::imageReady);
      emit pictures->activated(0);
      selected(0);
      QTRY_VERIFY_WITH_TIMEOUT(!loaded.isEmpty(), 30000);
      selected(0);
    };
    check(inspector);
    for (int n : {1, 2}) {
      auto* files = inspector->files;
      emit files->customContextMenuRequested(files->visualItemRect(files->currentItem()).center());
      auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      QVERIFY(popup && popup->actions().size() > n);
      auto* copy = popup->actions()[n];
      QCOMPARE(copy->text(), n == 1 ? "Copy name" : "Copy path");
      copy->trigger();
      QCOMPARE(QApplication::clipboard()->text(), n == 1 ? raw : QString(205, 'p') + "/" + raw);
      popup->close();
    }
    QVERIFY(inspector->preview->grab().save(shots + "/preview.png"));
    for (bool external : {false, true}) {
      inspector->open(external);
      auto host = external ? inspector->separate : inspector->viewer;
      QVERIFY(host);
      check(host->findChild<Inspector*>());
      QVERIFY(host->grab().save(shots + (external ? "/separate.png" : "/viewer.png")));
      host->close();
      QTRY_VERIFY(!host);
    }
    QCOMPARE(snapshot(lib + "/assets"), assets);
    QCOMPARE(read(lib + "/.am/index.sqlite"), index);
    QTRY_VERIFY_WITH_TIMEOUT(inspector->canSetCover(), 30000);
    inspector->setCurrentCover();
    auto coverShown = [&] {
      for (auto* label : win.findChild<QDockWidget*>("details")->findChildren<QLabel*>())
        if (label->text() == shown && label->textFormat() == Qt::PlainText) return true;
      return false;
    };
    QTRY_VERIFY(coverShown());
    action(win, "edit.discard")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!win.findChild<DraftQueue*>()->hasChanges(), 30000);
  }

  // Manual measurement, from selection through the last Files row (ADR-0044).
  void filesTiming() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/timing-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES"), false, false, true));
    MainWindow win(startup(dir.path()));
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    auto* c = win.findChild<Catalog*>();
    win.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
    for (int i = 0; i < 4; ++i) {
      if (c->model->row(i).title != "Chair 0") continue;
      QElapsedTimer timer;
      qint64 elapsed = -1;
      QObject lifetime;
      connect(c->inspector, &Inspector::filesReady, &lifetime, [&] {
        if (c->inspector->files->topLevelItemCount() == 10000) elapsed = timer.elapsed();
      });
      timer.start();
      c->selection->setCurrentIndex(c->model->index(i, 0), QItemSelectionModel::ClearAndSelect);
      QTRY_VERIFY_WITH_TIMEOUT(elapsed >= 0, 600000);
      qInfo() << "Files 10000:" << elapsed << "ms";
      return;
    }
    QFAIL("Missing timing asset");
  }

  void viewer() {
    const auto shots = qEnvironmentVariable("AM_VIEWER_ROOT");
    QTemporaryDir dir(shots + "/viewer-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    const auto shot = [&](QWidget* widget, QString name) {
      QApplication::processEvents();
      QVERIFY(widget->grab().save(shots + "/" + name + ".png"));
    };
    auto options = startup(dir.path());
    MainWindow win(options);
    win.resize(1280, 900);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    auto* c = win.findChild<Catalog*>();
    auto* inspector = c->inspector;
    auto* files = inspector->files;
    auto* details = win.findChild<QDockWidget*>("details");
    auto* preview = win.findChild<QDockWidget*>("preview");
    auto* list = win.findChild<QDockWidget*>("files");
    auto* reason = preview->findChild<QLabel*>("previewReason");
    auto background = std::make_shared<std::atomic_bool>(true);
    inspector->beforeRead = [background] { if (QThread::currentThread() == qApp->thread()) *background = false; };
    inspector->imageLimit = 100000;
    QSignalSpy ready(inspector, &Inspector::detailsReady);
    QSignalSpy image(inspector, &Inspector::imageReady);
    win.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, 30000);
    auto index = [&](int n) {
      for (int i=0; i<4; ++i)
        if (c->model->row(i).title == QString("Chair %1").arg(n)) return c->model->index(i,0);
      return QModelIndex{};
    };
    auto choose = [&](int n) { c->selection->setCurrentIndex(index(n), QItemSelectionModel::ClearAndSelect); };
    choose(2);
    choose(0);
    QTRY_VERIFY_WITH_TIMEOUT(image.count() >= 2, 30000);
    QCOMPARE(inspector->heading->text(), "Chair 0");
    QVERIFY(ready.count() && image.last().at(0).toBool());
    QCOMPARE(files->topLevelItemCount(), 4);
    auto contains = [details](QString text) {
      for (auto* label : details->findChildren<QLabel*>()) if (label->text().contains(text)) return true;
      return false;
    };
    for (auto text : {"Handmade","? ","Wood","Ada","designer","Studio","chair.zip","automatic","Synthetic","2026-01-01"})
      QVERIFY2(contains(text),text);
    for (auto key : {"properties","description","fields","authors","links","cover","origin","missing"})
      QVERIFY(details->findChild<QToolButton*>("section-" + QString(key)));
    QVERIFY(!contains("Status: OK"));
    QVERIFY(contains("820 mm"));
    QVERIFY(details->findChildren<QLineEdit*>().empty());
    QVERIFY(details->findChildren<QPlainTextEdit*>().empty());
    QVERIFY(details->findChildren<QComboBox*>().empty());
    QVERIFY(details->findChildren<QPushButton*>("chipAction").empty());
    QVERIFY(details->findChild<QPushButton*>("fill-dates.acquired")->isHidden() ||
            !details->findChild<QPushButton*>("fill-dates.acquired")->isVisible());
    shot(&win, "default");
    win.resizeDocks({preview,list,details}, {170,125,500}, Qt::Vertical);
    shot(details, "suggestions");
    win.resizeDocks({details}, {166}, Qt::Horizontal);
    shot(details, "narrow");
    win.resizeDocks({details}, {470}, Qt::Horizontal);
    win.resizeDocks({preview,list,details}, {180,140,510}, Qt::Vertical);
    shot(details, "wide");
    auto* filter = list->findChild<QComboBox*>("fileFilter");
    auto find = [&](QString name) { return files->findItems(name, Qt::MatchEndsWith).value(0); };
    auto* model = find("chair.obj");
    auto* front = find("front.jpg");
    auto* big = find("large.jpg");
    QVERIFY(model && front && big);
    filter->setCurrentIndex(1);
    QVERIFY(!model->isHidden() && front->isHidden());
    files->setCurrentItem(model);
    QCOMPARE(reason->text(),"3D preview: M6a");
    filter->setCurrentIndex(2);
    QVERIFY(model->isHidden() && !front->isHidden());
    files->setCurrentItem(big);
    QTRY_VERIFY_WITH_TIMEOUT(reason->text().contains("limits"), 30000);
    image.clear();
    files->setCurrentItem(front);
    QTRY_COMPARE_WITH_TIMEOUT(image.count(),2,30000);
    QVERIFY(reason->text().isEmpty());
    auto menu = [&](QWidget* target, QPoint p, QStringList expected, QString name) {
      emit target->customContextMenuRequested(p);
      auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      QVERIFY(popup);
      QCOMPARE(entries(popup), expected);
      shot(popup, name);
      popup->close();
    };
    menu(files, files->visualItemRect(front).center(), {"Set as Cover","Copy name","Copy path","Copy SHA-256"}, "files-menu");
    menu(inspector->preview, {10,10}, {"Fit / 1:1","Background","---","Open"}, "preview-menu");
    for (auto* l : details->findChildren<QLabel*>()) if (l->text()=="820 mm")
      menu(l,{1,1},{"Copy value"},"details-menu");
    auto* hamburger = preview->findChild<QToolButton*>("previewOptions");
    hamburger->click();
    auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(popup);
    QCOMPARE(entries(popup),QStringList({"Fit / 1:1","Background","---","Preview Settings…"}));
    shot(popup,"options");
    popup->close();
    QTimer::singleShot(0,[&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      const auto close = qScopeGuard([dialog]{dialog->reject();});
      QCOMPARE(dialog->findChild<QListWidget*>()->currentItem()->text(), "Preview");
      shot(dialog,"settings");
    });
    popup->actions().last()->trigger();
    auto* box=c->findChild<QComboBox*>("thumbnailSize");
    c->setTable(true);
    const auto edge=c->thumbnailSize();
    QVERIFY(c->table->isColumnHidden(AssetListModel::Thumbnail));
    action(win,"size.large")->trigger();
    QCOMPARE(c->table->rowHeight(0),96);
    QVERIFY(!c->table->isColumnHidden(AssetListModel::Thumbnail));
    emit box->activated(1);
    QCOMPARE(c->rowHeight(),64);
    QCOMPARE(c->thumbnailSize(),edge);
    c->setTable(false);
    emit box->activated(0);
    QCOMPARE(c->thumbnailSize(),128);
    QCOMPARE(c->rowHeight(),64);
    const auto pos=c->cards->verticalScrollBar()->value();
    const auto current=c->selection->currentIndex();
    QTest::keyClick(c->cards,Qt::Key_Return);
    QVERIFY(inspector->viewer);
    auto* viewer=inspector->viewer.data();
    auto* browser=viewer->findChild<Inspector*>();
    QVERIFY(browser);
    QTRY_VERIFY_WITH_TIMEOUT(browser->files->currentItem(),30000);
    QCOMPARE(browser->files->currentItem()->text(0),front->text(0));
    auto* split = viewer->findChild<QSplitter*>("viewerSplit");
    QVERIFY(split);
    split->setSizes({500, 350});
    const int overlayWidth = split->sizes().last();
    shot(viewer,"viewer");
    menu(browser->preview,{2,2},{"Open in New Window","Close"},"viewer-menu");
    QTest::keyClick(viewer,Qt::Key_Down);
    QVERIFY(browser->files->currentItem()->text(0)!=front->text(0));
    QTest::keyClick(viewer,current.row()==3?Qt::Key_Left:Qt::Key_Right);
    QVERIFY(!browser->heading->text().startsWith("Chair 0"));
    QTest::keyClick(viewer,Qt::Key_Escape);
    QTRY_VERIFY(!inspector->viewer);
    QCOMPARE(c->selection->currentIndex(),current);
    QCOMPARE(c->cards->verticalScrollBar()->value(),pos);
    action(win,"asset.new_window")->trigger();
    QVERIFY(inspector->separate && inspector->separate->isWindow());
    inspector->separate->resize(690,480);
    auto* ext=inspector->separate->findChild<Inspector*>();
    QTRY_VERIFY_WITH_TIMEOUT(ext->files->currentItem(),30000);
    auto* detached = inspector->separate->findChild<QSplitter*>("viewerSplit");
    QVERIFY(detached);
    detached->setSizes({450, 190});
    const int detachedWidth = detached->sizes().last();
    QVERIFY(detachedWidth != overlayWidth);
    shot(inspector->separate,"separate");
    inspector->separate->close();
    QTRY_VERIFY(!inspector->separate);
    QVERIFY(!win.settings().data.viewer_geometry.empty());
    action(win,"asset.new_window")->trigger();
    QCOMPARE(inspector->separate->size(),QSize(690,480));
    QTRY_COMPARE(inspector->separate->findChild<QSplitter*>("viewerSplit")->sizes().last(), detachedWidth);
    inspector->separate->close();
    ready.clear();
    c->selection->select(index(1),QItemSelectionModel::Select);
    QTRY_VERIFY_WITH_TIMEOUT(!ready.empty(),30000);
    QCOMPARE(inspector->heading->text(),"2 assets selected");
    QVERIFY(contains("Wood 2/2") && !contains("Handmade"));
    auto* addMissing = details->findChild<QPushButton*>("addMissing");
    auto* review = details->findChild<QPushButton*>("reviewChanges");
    QVERIFY(addMissing && addMissing->text().contains("1/2"));
    QVERIFY(review && !review->isEnabled());
    addMissing->click();
    QVERIFY(review->isEnabled());
    QCOMPARE(details->findChild<QLabel*>("selectionChanges")->text(), "1 of 2 will change");
    details->findChild<QPushButton*>("undoDecision")->click();
    QVERIFY(!review->isEnabled());
    shot(details,"multiple");
    emit c->cards->doubleClicked(current);
    QVERIFY(inspector->viewer);
    QTRY_COMPARE(inspector->viewer->findChild<QSplitter*>("viewerSplit")->sizes().last(), overlayWidth);
    auto* multi = inspector->viewer->findChild<Inspector*>();
    QVERIFY(multi);
    QTest::keyClick(inspector->viewer, index(0).row()<index(1).row() ? Qt::Key_Right : Qt::Key_Left);
    QVERIFY(multi->heading->text().startsWith("Chair 1"));
    QTest::keyClick(inspector->viewer, Qt::Key_Escape);
    QTRY_VERIFY(!inspector->viewer);
    QCOMPARE(c->selectionCount(),2);
    image.clear();
    choose(3);
    QTRY_VERIFY_WITH_TIMEOUT(contains("Corrupt") && image.size() >= 2,30000);
    shot(details,"damaged");
    win.tabifyDockWidget(details,list);
    list->raise();
    shot(&win,"files-tab");
    action(win,"theme.dark")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    shot(&win,"dark");
    details->raise();
    auto* toggle = details->findChild<QToolButton*>("section-properties");
    QVERIFY(toggle);
    toggle->click();
    inspector->appearance("checkerboard",false);
    QVERIFY(*background);
    win.close();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    const auto saved = read(options.configDir+"/ui.toml");
    QVERIFY(saved.contains("viewer_geometry"));
    app::UserConfig restored;
    QVERIFY(app::parse_config(File::ui,saved.toStdString(),restored));
    QVERIFY(restored.last_layout);
    QVERIFY(restored.viewer_split.ends_with("," + std::to_string(overlayWidth)));
    QVERIFY(restored.separate_viewer_split.ends_with("," + std::to_string(detachedWidth)));
    QCOMPARE(restored.last_layout->preview_background,"checkerboard");
    QVERIFY(!restored.last_layout->preview_fit);
    QVERIFY(restored.last_layout->details_collapsed == std::vector<std::string>{"properties"});
    app::UserConfig safe;
    QVERIFY(app::parse_config(File::ui, saved.toStdString(), safe, true));
    QVERIFY(safe.viewer_split.empty() && safe.separate_viewer_split.empty());
    MainWindow again(options);
    again.show();
    auto* next = again.findChild<Catalog*>();
    QTRY_VERIFY_WITH_TIMEOUT(again.ready() && next->model->rowCount() == 4, 30000);
    chooseRow(next, 0);
    next->inspector->open(false);
    QTRY_VERIFY(next->inspector->viewer);
    QTRY_COMPARE(next->inspector->viewer->findChild<QSplitter*>("viewerSplit")->sizes().last(), overlayWidth);
    next->inspector->viewer->close();
    next->inspector->open(true);
    QTRY_VERIFY(next->inspector->separate);
    QTRY_COMPARE(next->inspector->separate->findChild<QSplitter*>("viewerSplit")->sizes().last(), detachedWidth);
    next->inspector->separate->close();
  }

  void catalogView() {
    using M = AssetListModel;
    const auto shots = qEnvironmentVariable("AM_CATALOG_ROOT");
    QVERIFY(QDir().mkpath(shots));
    const auto grab = [&](QWidget& widget, const QString& name) {
      QApplication::processEvents();
      QVERIFY(widget.grab().save(shots + "/" + name + ".png"));
    };
    QTemporaryDir dir(shots + "/test-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QProcess gen;
    gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out",lib,"--profile","query-v1","--count","48",
      "--images","0.5","--assume-capabilities","--json"});
    QVERIFY(gen.waitForFinished(300000));
    QCOMPARE(gen.exitCode(), 0);
    auto options = startup(dir.path());
    options.safe = true;
    const auto before = snapshot(lib + "/.am", true);
    {
      MainWindow safe(options);
      safe.show();
      QTRY_VERIFY(safe.ready());
      auto* c = safe.findChild<Catalog*>();
      c->setTable(true);
      QVERIFY(c->table->isColumnHidden(M::Thumbnail));
      safe.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() && c->model->details(0), 30000);
      QCOMPARE(c->model->requests, 0);
      c->model->beforeRead = [](const QString& kind, std::stop_token stop) {
        while (kind == "thumbnail" && !stop.stop_requested()) QThread::msleep(2);
      };
      c->showThumbnails(true);
      QTRY_VERIFY(c->model->requests > 0);
      c->showThumbnails(false);
      QCOMPARE(c->model->cancellations, c->model->requests);
      c->model->beforeRead = {};
      c->setTable(false);
      QTRY_VERIFY_WITH_TIMEOUT(c->model->cover(0), 30000);
      QVERIFY(!action(safe, "workspace.save_current")->isEnabled());
      grab(safe, "safe");
    }
    QCOMPARE(snapshot(lib + "/.am", true), before);
    options.safe = false;
    bool injected = false;
    options.addCommands = [&](auto& registry) {
      am::contracts::Command command;
      command.id = "test.catalog";
      command.contexts = am::contracts::CommandContext::asset;
      command.group = "Asset/Copy";
      command.title = "Test selection";
      command.run = [&](const auto&) -> am::Result<std::string> { injected = true; return std::string("{}"); };
      QVERIFY(registry.add(std::move(command)));
    };
    std::atomic_bool background{true}, holdCount{true}, holdPage{true}, holdImages{true};
    std::atomic_int pages{0};
    MainWindow win(options);
    win.resize(1150, 720);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
    auto* c = win.findChild<Catalog*>();
    auto* m = c->model;
    auto* sel = c->selection;
    m->pageSize = 12;
    m->beforeRead = [&](const QString& kind, std::stop_token stop) {
      if (QThread::currentThread() == qApp->thread()) background = false;
      if (kind == "page") ++pages;
      while (!stop.stop_requested() && ((kind == "count" && holdCount) || (kind == "page" && holdPage) ||
                                        (kind == "thumbnail" && holdImages))) QThread::msleep(2);
    };
    win.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(pages > 0, 30000);
    const auto epoch = m->epoch();
    c->setSort(M::Title, Qt::AscendingOrder);
    holdPage = false;
    QTRY_VERIFY_WITH_TIMEOUT(m->rowCount() >= 12, 30000);
    QVERIFY(m->epoch() > epoch && pages >= 2 && m->more());
    QVERIFY(background);
    QCOMPARE(c->status->text(), "counting…");
    grab(win, "counting");
    holdCount = false;
    QTRY_COMPARE(m->total(), 48);
    QCOMPARE(c->cards->model(), c->table->model());
    QCOMPARE(c->cards->selectionModel(), c->table->selectionModel());
    QTRY_VERIFY(m->requests > 0);
    auto [first, last] = c->visibleRange();
    QVERIFY(m->requests <= 2 * (last-first+1));
    QCOMPARE(first, 0);
    sel->setCurrentIndex(m->index(1,0), QItemSelectionModel::ClearAndSelect);
    const auto id = m->row(1).id;
    holdPage = true;
    QTest::keyClick(c->cards, Qt::Key_A, Qt::ControlModifier);
    QVERIFY(c->traversing() && c->status->text().contains("Selecting"));
    QTest::keyClick(c->cards, Qt::Key_Escape);
    QVERIFY(!c->traversing());
    QCOMPARE(c->selectionCount(), 1);
    holdPage = false;
    QTRY_VERIFY_WITH_TIMEOUT(!m->busy(), 30000);
    QCOMPARE(c->selectionCount(), 1);
    // Start again with a blocked last page. No partial selection may be
    // published, including when the viewport paints during the wait.
    c->reload();
    QTRY_VERIFY_WITH_TIMEOUT(!m->busy() && !c->traversing() && m->more(), 30000);
    holdPage = true;
    const auto beforeSelect = pages.load();
    QSignalSpy selectionChanges(sel, &QItemSelectionModel::selectionChanged);
    QSignalSpy completed(c, &Catalog::traversalDone);
    QTest::keyClick(c->cards, Qt::Key_A, Qt::ControlModifier);
    QTRY_VERIFY_WITH_TIMEOUT(pages > beforeSelect, 30000);
    c->cards->viewport()->repaint();
    QVERIFY(c->traversing());
    QCOMPARE(c->selectionCount(), 1);
    QCOMPARE(selectionChanges.count(), 0);
    holdPage = false;
    QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 30000);
    QCOMPARE(selectionChanges.count(), 1);
    QCOMPARE(c->selectionCount(), 48);
    QVERIFY(!m->more());
    action(win, "help.history")->trigger();
    auto* history = win.findChild<QDialog*>("messageHistory");
    QVERIFY(history->findChild<QListWidget*>()->findItems("Selecting", Qt::MatchContains).isEmpty());
    history->close();
    c->cards->verticalScrollBar()->setValue(c->cards->verticalScrollBar()->maximum());
    QTRY_VERIFY(m->cancellations > 0);
    holdImages = false;
    QTest::keyClick(c->cards, Qt::Key_End);
    QTRY_VERIFY_WITH_TIMEOUT(!c->traversing(), 30000);
    QCOMPARE(m->rowCount(), 48);
    QCOMPARE(sel->currentIndex().row(), 47);
    QTest::keyClick(c->cards, Qt::Key_A, Qt::ControlModifier);
    QCOMPARE(c->selectionCount(), 48);
    QCOMPARE(c->details->text(), "48 assets selected");
    QTest::keyClick(c->cards, Qt::Key_Home);
    c->setSize(128);
    auto ready = [&] {
      auto [from, to] = c->visibleRange();
      for (int i = from; i <= to; ++i) if (!m->cover(i)) return false;
      return to >= from;
    };
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    grab(win, "small");
    const auto clickCard = [&](int row, Qt::KeyboardModifiers modifiers) {
      const auto pos = c->cards->visualRect(m->index(row, 0)).center();
      QTest::mouseClick(c->cards->viewport(), Qt::LeftButton, modifiers, pos);
    };
    clickCard(0, {});
    clickCard(2, Qt::ShiftModifier);
    QCOMPARE(c->selectionCount(), 3);
    clickCard(1, Qt::ControlModifier);
    QCOMPARE(c->selectionCount(), 2);
    clickCard(0, {});
    bool missing = false, image = false;
    for (int i = 0; i < m->rowCount(); ++i) {
      if (auto* result = m->cover(i)) {
        if (!result->reason.isEmpty()) {
          missing = true;
          QVERIFY(m->index(i,0).data(Qt::ToolTipRole).toString().contains(result->reason));
        } else image |= !result->image.isNull();
      }
    }
    QVERIFY(missing && image);
    // Exercise unavailable query states with a synthetic row, without changing the index.
    auto original = m->rows[0];
    auto& sample = m->rows[0];
    sample.formats = "STL, 3MF";
    sample.incomplete = sample.suggestions = sample.trashed = true;
    for (auto health : {"warn", "corrupt", "missing", "unsupported"}) {
      sample.health = health;
      const auto summary = m->index(0,0).data(Qt::AccessibleTextRole).toString();
      for (const auto* label : {"STL", "3MF", "Incomplete", "Suggestions", "In trash", health})
        QVERIFY(summary.contains(label, Qt::CaseInsensitive));
    }
    sample.health = "corrupt";
    emit m->detailsReady();
    grab(win, "statuses");
    catalogShot(win, "cards-default");
    action(win, "card.title")->trigger();
    action(win, "card.size")->trigger();
    action(win, "card.tooltips")->trigger();
    QVERIFY(!c->cardFields().title && c->cardFields().size && !c->cardFields().tooltips);
    QVERIFY(m->index(0, 0).data(Qt::AccessibleTextRole).toString().contains("Incomplete"));
    catalogShot(win, "cards-size");
    for (auto name : {"card.title", "card.size", "card.tooltips"}) action(win, name)->trigger();
    sample = original;
    emit m->detailsReady();
    c->setSize(288);
    QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
    grab(win, "large");
    action(win, "theme.dark")->trigger();
    const auto verifyContrast = [&] {
      const auto& palette = c->cards->palette();
      const auto light = [](QColor color) {
        const auto linear = [](double x) { return x <= .04045 ? x / 12.92 : std::pow((x+.055)/1.055, 2.4); };
        return .2126*linear(color.redF()) + .7152*linear(color.greenF()) + .0722*linear(color.blueF());
      };
      const auto ink = light(Catalog::frameColor(palette));
      for (auto role : {QPalette::Base, QPalette::Window, QPalette::AlternateBase}) {
        const auto bg = light(palette.color(role));
        QVERIFY((std::max(ink, bg)+.05)/(std::min(ink, bg)+.05) >= 1.5);
      }
    };
    grab(win, "dark");
    verifyContrast();
    action(win, "theme.light")->trigger();
    grab(win, "light");
    verifyContrast();
    c->setSize(128);
    sel->setCurrentIndex(m->index(1,0), QItemSelectionModel::ClearAndSelect);
    sel->select(m->index(2,0), QItemSelectionModel::Select);
    auto* list = c->cards;
    const int chrome = 2 * list->frameWidth() + list->verticalScrollBar()->width();
    for (int span : {255, 531, 618, 617}) {
      const int columns = (span - 2) / 154;
      list->setFixedWidth(span + chrome);
      QTRY_COMPARE(list->gridSize().width(), (span - 2) / columns);
      const auto rect = [list, m](int row) { return list->visualRect(m->index(row, 0)); };
      QTRY_COMPARE(rect(columns).left(), rect(0).left());
      QVERIFY(rect(columns).top() > rect(0).top());
      const auto left = list->viewport()->x() + rect(0).x() - list->frameWidth();
      const auto right = span - (list->viewport()->x() - list->frameWidth() + rect(columns-1).right() + 1);
      QVERIFY2(qAbs(left-right) <= 1, qPrintable(QString("%1: %2 / %3").arg(span).arg(left).arg(right)));
      QCOMPARE(rect(0).width(), 154);
      for (int i = 1; i < columns; ++i)
        QCOMPARE(rect(i).left() - rect(i-1).left(), (span - 2) / columns);
      QCOMPARE(c->selectionCount(), 2);
      QCOMPARE(sel->currentIndex().row(), 1);
    }
    list->setMinimumWidth(0);
    list->setMaximumWidth(QWIDGETSIZE_MAX);
    auto* toggle = action(win, "view.toggle_catalog");
    QCOMPARE(toggle->shortcut(), QKeySequence("Ctrl+Shift+T"));
    QVERIFY(action(win, "asset.open")->isEnabled());
    toggle->trigger();
    QVERIFY(c->isTable());
    QCOMPARE(c->selectionCount(), 2);
    QTRY_VERIFY(c->table->viewport()->rect().intersects(c->table->visualRect(sel->currentIndex())));
    auto* h = c->table->horizontalHeader();
    for (int i = 0; i < M::Columns; ++i) QCOMPARE(h->isSectionHidden(i), i >= M::Description);
    h->hideSection(M::Title);
    toggle->trigger();
    toggle->trigger();
    QCOMPARE(c->selectionCount(), 2);
    QCOMPARE(sel->currentIndex().column(), int(M::Formats));
    QCOMPARE(m->row(sel->currentIndex().row()).id, id);
    h->showSection(M::Title);
    const auto click = [&](int col) {
      c->table->scrollTo(m->index(0, col));
      const int x = h->sectionViewportPosition(col) + h->sectionSize(col)/2;
      QTest::mouseClick(h->viewport(), Qt::LeftButton, {}, QPoint(x, h->height()/2));
    };
    const auto old = m->epoch();
    click(M::Files);
    QTRY_VERIFY_WITH_TIMEOUT(m->epoch() != old && !m->busy() && !c->traversing(), 30000);
    QCOMPARE(c->selectionCount(), 2);
    QCOMPARE(m->row(sel->currentIndex().row()).id, id);
    const auto fresh = m->epoch();
    click(M::Formats);
    QCOMPARE(m->epoch(), fresh);
    QCOMPARE(h->sortIndicatorSection(), int(M::Files));
    QProcess find;
    find.start(qEnvironmentVariable("AM_CLI_EXE"), {"find",lib,"--sort","files:desc","--limit","12","--json"});
    QVERIFY(find.waitForFinished());
    QCOMPARE(find.exitCode(), 0);
    int compared = 0;
    for (const auto& line : find.readAllStandardOutput().split('\n')) {
      auto entry = QJsonDocument::fromJson(line).object();
      if (entry.value("type") == "asset") QCOMPARE(m->row(compared++).id, entry.value("asset_id").toString());
    }
    QCOMPARE(compared, 12);
    QTRY_VERIFY(m->details(sel->currentIndex().row()));
    grab(win, "table");
    const auto offRequests = m->requests;
    const auto ordinaryHeight = c->table->rowHeight(0);
    c->table->scrollToBottom();
    QTest::qWait(100);
    QCOMPARE(m->requests, offRequests);
    c->table->scrollToTop();
    c->columns(win.mapToGlobal(QPoint(20, 20)));
    auto* picker = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(picker);
    auto* heights = submenu(picker, "Row height");
    QVERIFY(heights);
    QCOMPARE(entries(heights), QStringList({"Small", "Medium", "Large"}));
    auto* thumbnail = picker->actions().at(M::Thumbnail);
    QCOMPARE(thumbnail->text(), "Thumbnail");
    QVERIFY(!thumbnail->isChecked());
    thumbnail->trigger();
    picker->hide();
    QTRY_VERIFY(m->requests > offRequests);
    for (int n = 0; n < 3; ++n) {
      c->columns(win.mapToGlobal(QPoint(20, 20)));
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      QVERIFY(menu);
      submenu(menu, "Row height")->actions()[n]->trigger();
      menu->close();
      const int height = app::table_heights[n];
      QTRY_COMPARE(c->table->rowHeight(0), height);
      QCOMPARE(c->table->rowHeight(1), height);
      QTRY_VERIFY_WITH_TIMEOUT(ready(), 30000);
      catalogShot(win, QString("table-%1").arg(height));
    }
    c->showThumbnails(false);
    QCOMPARE(c->table->rowHeight(0), ordinaryHeight);
    QCOMPARE(c->rowHeight(), 96);
    c->table->scrollTo(sel->currentIndex());
    const auto popup = [&](QAbstractItemView* v, QPoint point) {
      QContextMenuEvent event(QContextMenuEvent::Mouse, point, v->viewport()->mapToGlobal(point));
      QApplication::sendEvent(v->viewport(), &event);
      return qobject_cast<QMenu*>(QApplication::activePopupWidget());
    };
    auto* item = popup(c->table, c->table->visualRect(sel->currentIndex()).center());
    QVERIFY(item);
    auto* asset = submenu(win.menuBar(), "Asset");
    QVERIFY(asset);
    QCOMPARE(entries(asset), QStringList({"Open", "Open in New Window", "Edit Details…", "Make Library Current and Edit", "Edit 2 Assets…",
                                         "Copy ID", "Export Selected Assets…", "Copy", "---", "Move to Trash", "Restore",
                                         "Delete Permanently…"}));
    QCOMPARE(item->actions(), asset->actions());
    auto* copy = submenu(item, "Copy");
    QVERIFY(copy);
    QCOMPARE(entries(copy), QStringList({"Test selection"}));
    action(win, "asset.copy_id")->trigger();
    QCOMPARE(QApplication::clipboard()->text().split('\n').size(), 2);
    copy->actions().first()->trigger();
    QVERIFY(injected);
    grab(*item, "menu-table");
    item->close();
    toggle->trigger();
    auto* card = popup(c->cards, c->cards->visualRect(sel->currentIndex()).center());
    QVERIFY(card);
    QCOMPARE(card->actions(), asset->actions());
    grab(*card, "menu-card");
    card->close();
    auto* blank = popup(c->cards, QPoint(c->cards->viewport()->width()-1, 5));
    QVERIFY(blank);
    QCOMPARE(blank->actions(), asset->actions());
    grab(*blank, "menu-empty");
    catalogShot(*blank, "menu-empty");
    blank->close();

    auto* mainView = submenu(win.menuBar(), "View");
    QVERIFY(mainView);
    auto* sizes = submenu(mainView, "Thumbnail Size");
    auto* sorts = submenu(mainView, "Sort By");
    QVERIFY(sizes && sorts);
    QCOMPARE(entries(sizes), QStringList({"Small", "Medium", "Large"}));
    QCOMPARE(entries(sorts), QStringList({"Title", "Size", "Files", "Added", "Modified", "---",
                                          "Ascending", "Descending"}));
    QVERIFY(action(win, "view.cards")->isChecked());
    QVERIFY(sizes->actions()[0]->isChecked());
    action(win, "view.table")->trigger();
    QVERIFY(c->isTable() && action(win, "view.table")->isChecked());
    toggle->trigger();
    QVERIFY(action(win, "view.cards")->isChecked());
    sizes->actions()[1]->trigger();
    QVERIFY(sizes->actions()[1]->isChecked() && !sizes->actions()[0]->isChecked());
    auto* sizeBox = c->findChild<QComboBox*>("thumbnailSize");
    emit sizeBox->activated(0);
    QVERIFY(sizes->actions()[0]->isChecked());
    auto* fields = submenu(mainView, "Card Fields");
    QVERIFY(fields);
    QCOMPARE(entries(fields), QStringList({"Title", "Formats", "File count", "Size", "Tooltips"}));
    fields->actions()[3]->trigger();
    QVERIFY(c->cardFields().size);
    QCOMPARE(QProcess::execute(qEnvironmentVariable("AM_REBUILD_EXE"), {"rebuild",lib}), 0);
    c->model->checkIndex();
    QTRY_VERIFY_WITH_TIMEOUT(m->epoch() != fresh && !m->busy() && !c->traversing(), 30000);
    QCOMPARE(c->selectionCount(), 2);
    QCOMPARE(m->row(sel->currentIndex().row()).id, id);
    for (const auto& index : sel->selectedRows()) {
      auto other = m->row(index.row()).id;
      if (other == id) continue;
      QCOMPARE(QProcess::execute(QCoreApplication::applicationFilePath(), {"--trash-fixture", lib, other}), 0);
    }
    c->reload();
    QTRY_VERIFY_WITH_TIMEOUT(!m->busy() && !c->traversing(), 30000);
    QCOMPARE(c->selectionCount(), 1);
    QCOMPARE(m->row(sel->currentIndex().row()).id, id);
    QVERIFY(c->status->text().contains("1 deselected"));
    QVERIFY(background);
    const auto empty = dir.filePath("empty");
    initLibrary(empty);
    win.openLibrary(empty);
    QTRY_VERIFY_WITH_TIMEOUT(win.ready() && !m->busy() && m->total() == 0, 30000);
    QCOMPARE(c->selectionCount(), 0);
    grab(win, "empty");
    auto* label = c->findChild<QLabel*>("emptyCatalog");
    QVERIFY(label && label->isVisible());
    emit label->customContextMenuRequested(label->rect().center());
    auto* emptyMenu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(emptyMenu);
    QCOMPARE(emptyMenu->actions(), asset->actions());
    QVERIFY(!action(win, "asset.open")->isEnabled() && !action(win, "asset.trash")->isEnabled());
    emptyMenu->close();
    auto* sortMenu = submenu(mainView, "Sort By");
    QVERIFY(sortMenu);
    sortMenu->actions()[6]->trigger();
    QTRY_VERIFY(!m->busy());
    sortMenu->actions()[1]->trigger();
    QTRY_VERIFY(!m->busy());
    QVERIFY(action(win, "sort.size")->isChecked() && action(win, "sort.asc")->isChecked());
    action(win, "sort.desc")->trigger();
    QTRY_VERIFY(!m->busy());
    action(win, "sort.title")->trigger();
    QTRY_VERIFY(!m->busy());
    QVERIFY(sortMenu->actions()[7]->isChecked() && sortMenu->actions()[0]->isChecked());
    c->sortBy(M::Title);
    QVERIFY(sortMenu->actions()[6]->isChecked() && !sortMenu->actions()[7]->isChecked());
  }

  void indexUpdate() {
    QTemporaryDir dir(qEnvironmentVariable("AM_INDEX_ROOT") + "/update-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QProcess gen;
    gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out", lib, "--profile", "query-v1", "--count", "8",
                                                  "--assume-capabilities", "--json"});
    QVERIFY(gen.waitForFinished(300000));
    QCOMPARE(gen.exitCode(), 0);
    const auto assets = snapshot(lib + "/assets");
    const auto trash = snapshot(lib + "/trash");
    QVERIFY(!assets.isEmpty());
    const bool writable = storageWritable(lib);
    auto options = startup(dir.path());
    options.initialLibrary = lib;
    std::atomic_int starts = 0;
    std::atomic_bool onMainThread = false;
    options.indexProgress = [&](std::size_t n, std::stop_token) {
      if (QThread::isMainThread()) onMainThread = true;
      if (!n) ++starts;
    };
    QVERIFY(setFixtureIndex(lib, "PRAGMA user_version=6"));
    const auto newer = snapshot(lib + "/.am", true);
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
      QVERIFY(!window.hasLibrary());
      QVERIFY(window.findChild<QLabel*>("indexHint")->text().contains("newer"));
      QVERIFY(!window.findChild<QToolButton*>("indexRetry")->isVisible());
    }
    QCOMPARE(snapshot(lib + "/.am", true), newer);
    QVERIFY(setFixtureIndex(lib, "DROP INDEX asset_tags_key; ALTER TABLE asset_tags DROP COLUMN tag_key;"
                                "CREATE INDEX asset_tags_tag ON asset_tags(tag); PRAGMA user_version=4"));
    const auto legacy = snapshot(lib + "/.am", true);
    {
      auto safe = options;
      safe.safe = true;
      MainWindow window(safe);
      window.show();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
      QVERIFY(!window.hasLibrary());
      QVERIFY(window.findChild<QLabel*>("indexHint")->text().contains("Safe mode"));
      QVERIFY(!window.findChild<QToolButton*>("indexRetry")->isVisible());
    }
    QCOMPARE(snapshot(lib + "/.am", true), legacy);
    QCOMPARE(starts.load(), 0);
    {
      MainWindow window(options);
      window.show();
      QSignalSpy ready(&window, &MainWindow::libraryReady);
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
      if (!writable) {
        QVERIFY(window.findChild<QLabel*>("indexHint")->text().contains("read-only"));
        QVERIFY(window.findChild<QToolButton*>("indexRetry")->isVisible());
        QCOMPARE(starts.load(), 0);
        return;
      }
      QTRY_VERIFY_WITH_TIMEOUT(window.findChild<Catalog*>()->model->rowCount(), 30000);
      QCOMPARE(ready.count(), 1);
      QCOMPARE(starts.load(), 1);
      QVERIFY(!onMainThread.load());
      action(window, "help.history")->trigger();
      auto* history = window.findChild<QDialog*>("messageHistory");
      QVERIFY(history);
      auto* list = history->findChild<QListWidget*>();
      QCOMPARE(list->findItems("Library index update", Qt::MatchContains).size(), 2);
      QVERIFY(list->findItems("Updating the library index", Qt::MatchContains).isEmpty());
      history->close();
    }
    QCOMPARE(snapshot(lib + "/assets"), assets);
    QCOMPARE(snapshot(lib + "/trash"), trash);
    QVERIFY(setFixtureIndex(lib, "UPDATE meta SET value='1' WHERE key='rebuild_required'"));
    {
      QProcess owner;
      owner.start(QCoreApplication::applicationFilePath(), {"--raw-owner", lib});
      QVERIFY(owner.waitForReadyRead(30000));
      QCOMPARE(owner.readLine().trimmed(), "locked");
      MainWindow window(options);
      window.show();
      auto* retry = window.findChild<QToolButton*>("indexRetry");
      QTRY_VERIFY_WITH_TIMEOUT(retry->isVisible(), 30000);
      QVERIFY(window.findChild<QLabel*>("indexHint")->text().contains("locked"));
      QCOMPARE(starts.load(), 1);
      owner.write("\n");
      QVERIFY(owner.waitForFinished());
      retry->click();
      QTRY_VERIFY_WITH_TIMEOUT(window.findChild<Catalog*>()->model->rowCount(), 30000);
      QCOMPARE(starts.load(), 2);
    }
    QVERIFY(QFile::remove(lib + "/.am/index.sqlite"));
    const auto other = dir.filePath("other");
    initLibrary(other);
    for (bool closing : {true, false}) {
      auto delayed = options;
      std::atomic_bool stopped = false;
      delayed.indexProgress = [&](std::size_t n, std::stop_token stop) {
        if (n != 1) return;
        // Hold the write transaction open until the GUI cancels the request.
        QSemaphore cancel;
        std::stop_callback wake(stop, [&] { cancel.release(); });
        cancel.acquire();
        stopped = true;
      };
      MainWindow window(delayed);
      window.show();
      QSignalSpy ready(&window, &MainWindow::libraryReady);
      auto* label = window.findChild<QLabel*>("indexStatus");
      QTRY_VERIFY_WITH_TIMEOUT(label->isVisible() && label->text().contains("1 of 8"), 30000);
      QVERIFY(!window.ready() && !window.hasLibrary());
      QVERIFY(!action(window, "search.focus")->isEnabled());
      QVERIFY(action(window, "file.open")->isEnabled());
      QVERIFY(window.findChild<QLabel*>("indexHint")->text().contains("Asset files are not changed."));
      if (closing) {
        QVERIFY(window.close());
        QTRY_VERIFY(stopped.load());
        QCOMPARE(ready.count(), 0);
      } else {
        window.openLibrary(other);
        QTRY_VERIFY_WITH_TIMEOUT(stopped.load() && window.hasLibrary(), 30000);
        QCOMPARE(ready.count(), 1);
        QVERIFY(window.findChild<QLabel*>("libraryName")->text().contains("Sample library"));
      }
    }
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY_WITH_TIMEOUT(window.findChild<Catalog*>()->model->rowCount(), 30000);
      QCOMPARE(starts.load(), 3);
    }
    QCOMPARE(snapshot(lib + "/assets"), assets);
    QCOMPARE(snapshot(lib + "/trash"), trash);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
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
      auto* empty = jobs->findChild<QLabel*>("noActiveJobs");
      QVERIFY(empty && empty->isVisible());
      QCOMPARE(empty->text(), "No active jobs");
      QVERIFY(!jobs->findChild<QTreeWidget*>()->isVisible());
      QVERIFY(!action(window, "file.error")->isEnabled());
      auto* center = window.findChild<QLabel*>("catalog");
      QVERIFY(window.findChild<QLabel*>("libraryName")->text().contains("Sample library"));
      QTRY_COMPARE(window.findChild<QLabel*>("assetCount")->text(), "0 assets");
      QTRY_VERIFY(window.findChild<QLabel*>("emptyCatalog")->isVisible());
      shot(window, "library");
      window.openLibrary(dir.filePath("missing"));
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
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
      QTRY_VERIFY_WITH_TIMEOUT(reopened.ready(), 30000);
      QVERIFY(reopened.hasLibrary());
    }
    {
      QSemaphore started, resume;
      auto delayed = options;
      delayed.beforeInspect = [&] { started.release(); resume.acquire(); };
      MainWindow closing(delayed);
      auto unblock = qScopeGuard([&] { resume.release(); });
      closing.showOnStartup();
      QSignalSpy received(&closing, &MainWindow::libraryReady);
      // Hold the startup read, but let independent discovery finish before
      // moving the directory. Its OS open can outlive a cancelled request.
      QTRY_VERIFY_WITH_TIMEOUT(started.available() && closing.isVisible() &&
                               closing.findChild<Connections*>()->available().refs.size() == 1, 30000);
      QVERIFY(!closing.ready());
      QVERIFY(closing.close());
      resume.release();
      unblock.dismiss();
      QApplication::processEvents();
      QCOMPARE(received.count(), 0);
    }
    QVERIFY(QDir().rename(lib, dir.filePath("offline")));
    {
      MainWindow offline(options);
      QTRY_VERIFY_WITH_TIMEOUT(offline.ready(), 30000);
      QVERIFY(!offline.hasLibrary());
      QVERIFY(offline.findChild<QLabel*>("catalog")->text().contains("unavailable"));
    }
    initLibrary(lib);
    MainWindow different(options);
    QTRY_VERIFY_WITH_TIMEOUT(different.ready(), 30000);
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
          for (int row : {0, 1, 2}) {
            pages->setCurrentRow(row);
            bool explained = false;
            for (auto* label : dialog->findChildren<QLabel*>())
              if (label->isVisible() && label->text() == "Safe mode: settings are read-only") explained = true;
            QVERIFY(explained);
          }
          for (auto* spin : dialog->findChildren<QSpinBox*>()) QVERIFY(!spin->isEnabled());
          for (auto* box : dialog->findChildren<QCheckBox*>()) QVERIFY(!box->isEnabled());
          for (auto* combo : dialog->findChildren<QComboBox*>()) QVERIFY(!combo->isEnabled());
          QVERIFY(!dialog->findChild<QKeySequenceEdit*>()->isEnabled());
          for (auto* button : dialog->findChildren<QPushButton*>())
            if (button->text() == "Assign" || button->text() == "Reset") QVERIFY(!button->isEnabled());
          auto* save = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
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
      action(safe,"library.jobs")->trigger();
      auto* jobs = safe.findChild<JobCenter*>();
      QVERIFY(!action(safe,"library.verify")->isEnabled());
      QVERIFY(!jobs->writable() && jobs->findChild<QLabel*>("jobNotice")->text().contains("Safe mode"));
      jobs->close();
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
    if (!storageWritable(lib)) return;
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
    action(window,"library.jobs")->trigger();
    auto* center = window.findChild<JobCenter*>();
    QVERIFY(!action(window,"library.verify")->isEnabled());
    QVERIFY(!center->writable() && center->findChild<QLabel*>("jobNotice")->text().contains("Another process"));
    QVERIFY(!center->findChild<QPushButton*>("clearJobs")->isEnabled());
    owner.write("\n");
    QVERIFY(owner.waitForFinished());
    QCOMPARE(locked(), "free");
    QTRY_VERIFY_WITH_TIMEOUT(center->writable(),30000);
  }

  void jobCenter() {
    const auto shots = qEnvironmentVariable("AM_JOB_SHOTS");
    QTemporaryDir dir(shots + "/center-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    {
      auto db = am::db::Connection::open((lib + "/.am/state.sqlite").toStdU16String());
      QVERIFY(db);
      QVERIFY(db->exec(R"(WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n+1 FROM seq WHERE n<2000)
        INSERT INTO jobs(job_id,type,params_json,position,state,created_at,finished_at)
        SELECT printf('00000000-0000-4000-8000-%012d',n),'library.verify','{"source":"Shelf '||n||'"}',n,
               'succeeded','2026-11-03T00:00:00Z','2026-11-03T00:00:01Z' FROM seq)"));
      QVERIFY(db->exec(R"(INSERT INTO jobs(job_id,type,params_json,position,state,created_at,decision_json) VALUES
        ('10000000-0000-4000-8000-000000000001','dev.probe','{"ask":true}',2001,'needs_decision','2026-11-04',
        '{"kind":"extension.choice","context":{"source":"Sculpture"},"options":["continue","stop","retry"]}'),
        ('10000000-0000-4000-8000-000000000002','library.verify','{bad',2002,'paused','2026-11-04',NULL),
        ('10000000-0000-4000-8000-000000000003','import.asset','{"original_name":"River Mill.zip"}',2003,
         'needs_decision','2026-11-04','{"kind":"am.import.run.asset_in_trash","options":["retry","skip"]}'))"));
    }
    MainWindow window(startup(dir.path()));
    window.show();
    QTRY_VERIFY(window.ready());
    QElapsedTimer elapsed;
    elapsed.start();
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
    action(window, "library.jobs")->trigger();
    auto* center = window.findChild<JobCenter*>();
    QVERIFY(center && center->isVisible() && !center->isModal());
    auto* tree = center->findChild<QTreeWidget*>("jobTable");
    QTRY_VERIFY(tree->isVisible() && tree->width() > 0 && tree->height() > 0);
    auto* filters = center->findChild<QListWidget*>("jobFilters");
    auto* search = center->findChild<QLineEdit*>("jobSearch");
    QVERIFY(!tree->accessibleName().isEmpty());
    filters->setCurrentRow(4);
    QCOMPARE(center->findChild<QLabel*>("jobCount")->text(), "2000 jobs shown");
    QCOMPARE(tree->topLevelItemCount(), 100);
    auto* bar = tree->verticalScrollBar();
    QTRY_VERIFY(bar->maximum() > 0);
    bar->setValue(bar->maximum());
    QTRY_VERIFY(tree->topLevelItemCount() > 100);
    tree->setCurrentItem(tree->topLevelItem(95));
    const auto scroll = bar->value();
    const auto id = tree->currentItem()->data(0, Qt::UserRole).toString();
    auto* events = window.findChild<JobUpdates*>();
    QVERIFY(events);
    am::contracts::JobRecord tick;
    tick.job_id = "10000000-0000-4000-8000-000000000002";
    tick.state = am::contracts::JobState::running;
    tick.progress = {23, 41, "assets", "verify"};
    emit events->jobEvent({am::jobs::EventKind::progress, tick, 2.0});
    QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toString(), id);
    QCOMPARE(bar->value(), scroll);
    center->activateWindow();
    tree->setFocus();
    QTRY_VERIFY(tree->hasFocus());
    QTest::keyClick(tree, Qt::Key_F, Qt::ControlModifier);
    QTRY_VERIFY(search->hasFocus());
    search->setText("shelf 1234");
    QCOMPARE(tree->topLevelItemCount(), 1);
    qInfo() << "2000 history records, open, scroll and search (ms)" << elapsed.elapsed();
    search->clear();
    filters->setCurrentRow(1);
    QCOMPARE(tree->topLevelItemCount(), 3);
    tree->setCurrentItem(tree->topLevelItem(1));
    QVERIFY(center->findChild<QPushButton*>("jobresume"));
    QVERIFY(!center->findChild<QPushButton*>("jobretry"));
    center->findChild<QPushButton*>("jobtechnical")->click();
    auto* tech = center->findChild<QDialog*>("jobTechnical");
    QVERIFY(tech && tech->findChild<QPlainTextEdit*>()->toPlainText().contains("{bad"));
    tech->close();
    filters->setCurrentRow(2);
    QCOMPARE(tree->topLevelItemCount(), 2);
    tree->setCurrentItem(tree->topLevelItem(0));
    QCOMPARE(center->findChild<QLabel*>("jobQuestion")->text(), "extension.choice");
    auto* unknown = center->findChild<QPushButton*>("jobAnswer_retry");
    QVERIFY(unknown && unknown->text() == "retry");
    auto* answer = center->findChild<QPushButton*>("jobAnswer_continue");
    QVERIFY(answer && answer->isEnabled());
    answer->click();
    QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(center->findChild<QPushButton*>("jobAnswer_skip"), 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!center->hasWork(), 30000);
    QVERIFY(window.close());
  }

  void backupOutcomes() { exerciseBackupOutcomes(); }
  void backupFailures() { exerciseBackupFailures(); }
  void restoreLosses() { loadHanFont(); exerciseRestoreLosses(); }
  void restoreEmpty() { exerciseRestoreEmpty(); }
  void restoreSafety() { exerciseRestoreSafety(); }
  void backupPause() { exerciseBackupPause(); }
  void importArchives() { exerciseImportArchives(); }
  void importConcurrent() {
    QTemporaryDir dir(qEnvironmentVariable("AM_IMPORT_ROOT") + "/concurrent-XXXXXX");
    QProcess gen;
    const auto sample = dir.filePath("seed");
    gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out", sample, "--count", "1", "--assume-capabilities", "--json"});
    QVERIFY(gen.waitForFinished(300000));
    QCOMPARE(gen.exitCode(), 0);
    if (!storageWritable(sample)) return;
    QSemaphore arrived, resume;
    auto options = startup(dir.path());
    options.beforeImport = [&](std::stop_token token) {
      std::stop_callback release(token, [&] { resume.release(); });
      arrived.release();
      resume.acquire();
    };
    MainWindow w(options);
    auto release = qScopeGuard([&] { resume.release(); });
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), 30000);
    w.openLibrary(sample);
    auto* catalog = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(catalog->model->rowCount() == 1 && drafts->editable(), 30000);
    manualMode(w);
    chooseRow(catalog, 0);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("row-title"), 30000);
    QFile input(dir.filePath("different.obj"));
    QVERIFY(input.open(QIODevice::WriteOnly));
    input.write("v 3 7 9\n");
    input.close();
    action(w, "file.import")->trigger();
    w.findChild<ImportDialog*>()->addSources({input.fileName()});
    w.findChild<QPushButton*>("importScan")->click();
    auto* run = w.findChild<QPushButton*>("runImport");
    QTRY_VERIFY_WITH_TIMEOUT(run->isVisible() && run->isEnabled(), 30000);
    run->click();
    QTRY_VERIFY_WITH_TIMEOUT(arrived.available(), 30000);
    auto* tree = w.findChild<QTreeWidget*>("sourceTree");
    QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItem(0)->text(4), "Queued", 30000);
    captureQueuedImport(w);
    w.findChild<QDialog*>("importDialog")->hide();
    editTitle(w, "Edited while importing");
    QSignalSpy saved(drafts, &DraftQueue::committed);
    drafts->writeAll();
    QTRY_VERIFY_WITH_TIMEOUT(!saved.empty(), 30000);
    resume.release();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("showImported")->isVisibleTo(w.findChild<QDialog*>("importDialog")), 30000);
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 2, 30000);
    QVERIFY(catalog->model->row(0).title == "Edited while importing" ||
            catalog->model->row(1).title == "Edited while importing");
  }
  void importMatches() { exerciseImportMatches(); }
  void importLimit() { exerciseImportLimit(); }
  void importScale() { if (qEnvironmentVariableIsSet("AM_IMPORT_SCALE")) exerciseImportScale(); }
  void switchJobs() {
    QTemporaryDir dir(root + "/switch-jobs-XXXXXX");
    const auto first = dir.filePath("Studio"), other = dir.filePath("Workshop");
    QVERIFY(viewerFixture(first, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(first)) return;
    initLibrary(other);
    auto options = startup(dir.path());
    options.initialLibrary = first;
    QSemaphore reached, release;
    std::atomic_bool blocked = false;
    options.beforeBulk = [&](size_t n, std::stop_token stop) {
      if (n != 1 || blocked.exchange(true)) return;
      std::stop_callback wake(stop, [&] { release.release(); });
      reached.release();
      release.acquire();
    };
    MainWindow win(options);
    auto guard = qScopeGuard([&] { release.release(); });
    win.show();
    auto* c = win.findChild<Catalog*>();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready() && c->model->rowCount() == 4 && win.findChild<DraftQueue*>()->editable(), 30000);
    const auto original = win.libraryId;
    win.connectLibrary({}, other);
    QTRY_VERIFY_WITH_TIMEOUT(win.ready() && win.connections->available().refs.size() == 2, 30000);
    QCOMPARE(win.libraryId, original);
    c->selectEverything();
    editSelection(win, "tags", "add", "Switch");
    QTRY_VERIFY_WITH_TIMEOUT(reached.available(), 30000);
    const auto count = c->selectionCount();
    auto change = [&](QString choice) {
      QTimer prompt;
      connect(&prompt, &QTimer::timeout, &win, [&] {
        auto* question = win.findChild<QMessageBox*>("closeJobs");
        if (!question || !question->isVisible()) return;
        prompt.stop();
        for (auto* button : question->buttons()) {
          if (button->text().remove('&') != choice) continue;
          button->click();
          return;
        }
        question->reject();
        QFAIL("Missing job choice");
      });
      prompt.start();
      win.openLibrary(other);
      QTRY_VERIFY_WITH_TIMEOUT(!prompt.isActive() && win.ready(), 30000);
    };
    change("Stay");
    QCOMPARE(win.libraryId, original);
    QCOMPARE(c->selectionCount(), count);
    change("Pause and continue next time");
    QVERIFY(win.hasLibrary() && win.libraryId != original);
    using State = am::contracts::JobState;
    auto recorded = [&](State state) {
      auto jobs = inspect(first, true, original, true).jobs;
      if (jobs) for (const auto& entry : jobs->entries)
        if (entry.job.type == "metadata.bulk" && entry.job.state == state) return true;
      return false;
    };
    QVERIFY(recorded(State::queued));
    win.openLibrary(first);
    // A durable terminal state precedes delivery of the executor completion
    // to the GUI. Closing earlier can still raise the active-jobs question.
    auto* jobs = win.findChild<JobCenter*>();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready() && win.libraryId == original && !jobs->hasWork(), 30000);
    QVERIFY(recorded(State::succeeded));
  }

  void librarySettings() {
    QTemporaryDir dir(root + "/preferences-XXXXXX");
    auto opt = startup(dir.path());
    auto profile = readSettings(opt.executableDir, opt.configDir);
    for (const auto* name : {"Studio", "Textures", "Models"}) {
      const auto path = dir.filePath(name);
      QCOMPARE(QProcess::execute(qEnvironmentVariable("AM_CLI_EXE"),
                                {"library", "init", path, "--name", name, "--json"}), 0);
      am::library::OpenOptions flags;
      flags.mode = am::library::Mode::read_only;
      auto lib = am::library::Library::open(path.toStdU16String(), flags);
      QVERIFY(lib && profile.libraries.connect(*lib));
    }
    const auto id = profile.libraries.entries.back().library_id;
    QVERIFY(writeSettings(profile, File::libraries).isEmpty());
    profile.data.last_id = profile.libraries.entries.front().library_id;
    QVERIFY(writeSettings(profile, File::ui).isEmpty());
    const auto shots = qEnvironmentVariable("AM_LIBRARY_SHOTS");
    {
      MainWindow win(opt);
      win.show();
      auto* pool = win.findChild<Connections*>();
      QTRY_VERIFY_WITH_TIMEOUT(win.ready() && pool->available().refs.size() == 3, 30000);
      for (QString theme : {"light", "dark"}) {
        action(win, qPrintable("theme." + theme))->trigger();
        QTimer::singleShot(0, &win, [&] {
          auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
          QVERIFY(dlg);
          auto close = qScopeGuard([dlg] { if (dlg->isVisible()) dlg->reject(); });
          auto* pages = dlg->findChild<QListWidget*>();
          pages->setCurrentRow(pages->count() - 1);
          QCOMPARE(pages->currentItem()->text(), "Libraries");
          auto* list = dlg->findChild<QListWidget*>("connectedLibraries");
          QCOMPARE(list->count(), 3);
          if (theme == "light") {
            list->setCurrentRow(2);
            dlg->findChild<QPushButton*>("libraryUp")->click();
          }
          QCOMPARE(list->item(1)->data(Qt::UserRole).toString().toStdString(), id);
          auto* startup = dlg->findChild<QComboBox*>("startupLibrary");
          startup->setCurrentIndex(startup->findData(QString::fromStdString(id)));
          dlg->resize(640, 480);
          QApplication::processEvents();
          QCOMPARE(dlg->size(), QSize(640, 480));
          QVERIFY(dlg->grab().save(shots + "/libraries-" + theme + ".png"));
          dlg->accept();
        });
        action(win, "file.settings")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
      }
      QVERIFY(win.close());
    }
    const auto saved = readSettings(opt.executableDir, opt.configDir);
    QCOMPARE(saved.data.startup_library, id);
    QCOMPARE(saved.libraries.entries.at(1).library_id, id);
    MainWindow next(opt);
    QTRY_VERIFY_WITH_TIMEOUT(next.ready() && next.hasLibrary(), 30000);
    QCOMPARE(next.settings().libraries.entries.front().library_id, id);
  }

  void allLibraries() {
    QTemporaryDir dir(root + "/all-XXXXXX");
    auto options = startup(dir.path());
    const auto first = dir.filePath("Studio"), other = dir.filePath("Workshop");
    auto profile = readSettings(options.executableDir, options.configDir);
    for (const auto& path : {first, other}) {
      QVERIFY(viewerFixture(path, qEnvironmentVariable("AM_VIEWER_IMAGES")));
      am::library::OpenOptions flags;
      flags.mode = am::library::Mode::read_only;
      auto lib = am::library::Library::open(path.toStdU16String(), flags);
      QVERIFY(lib && profile.libraries.connect(*lib));
    }
    const auto secondId = profile.libraries.entries.back().library_id;
    QVERIFY(writeSettings(profile, File::libraries).isEmpty());
    options.initialLibrary = first;
    auto contents = [&] {
      auto files = snapshot(other, true);
      files.removeIf([&](auto it) {
        return it.key().endsWith("-shm") || (it.key().endsWith("-wal") && !QFileInfo(other + "/" + it.key()).size());
      });
      return files;
    };
    auto before = contents();
    auto gate = std::make_shared<QSemaphore>();
    options.discovery.timeout = std::chrono::seconds(90);
    options.discovery.open = [gate, secondId](const auto& ref, std::stop_token stop) -> query::OpenPolicy::Reader {
      if (ref.library_id == secondId) {
        std::stop_callback cancel(stop, [gate] { gate->release(); });
        gate->acquire();
      }
      return {};
    };
    MainWindow win(options);
    win.show();
    auto* c = win.findChild<Catalog*>();
    auto* pool = win.findChild<Connections*>();
    auto* m = c->model;
    QTRY_VERIFY_WITH_TIMEOUT(win.ready() && m->rowCount() == 4 && pool->available().refs.size() == 1, 30000);
    c->searchBar->scope->setCurrentIndex(1);
    QTRY_VERIFY_WITH_TIMEOUT(m->total() == 4 && m->rowCount() == 4 && !m->busy(), 30000);
    QVERIFY(c->searchBar->skipped->isVisible());
    chooseRow(c, 0);
    const auto selection = c->selectedAsset();
    gate->release();
    QTRY_VERIFY_WITH_TIMEOUT(c->searchBar->includeReady->isVisible(), 30000);
    QCOMPARE(c->selectedAsset(), selection);
    QCOMPARE(m->total(), 4);
    QTRY_VERIFY_WITH_TIMEOUT(c->searchBar->navigationReady, 30000);
    const auto shots = qEnvironmentVariable("AM_LIBRARY_SHOTS");
    win.findChild<QDockWidget*>("jobs")->hide();
    win.resize(640, 480);
    for (QString theme : {"light", "dark"}) {
      action(win, qPrintable("theme." + theme))->trigger();
      QApplication::processEvents();
      QTRY_VERIFY_WITH_TIMEOUT(c->searchBar->scope->height() >= c->searchBar->scope->minimumSizeHint().height(), 30000);
      QCOMPARE(win.size(), QSize(640, 480));
      QVERIFY(win.grab().save(shots + "/refresh-" + theme + ".png"));
    }
    c->searchBar->includeReady->click();
    QTRY_VERIFY_WITH_TIMEOUT(m->total() == 8 && m->rowCount() == 8 && !c->searchBar->counting, 30000);
    QVERIFY(!c->table->isColumnHidden(AssetListModel::Library));
    auto* edit = c->searchBar->edit;
    edit->setText("Chair");
    QTest::keyClick(edit, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(m->total() == 8 && m->rowCount() == 8 && !m->busy(), 30000);
    QVERIFY(c->searchBar->query.at("scope") == "all");
    int n = 0;
    while (n < m->rowCount() && m->row(n).library.toStdString() != secondId) ++n;
    QVERIFY(n < m->rowCount());
    QCOMPARE(m->row(n).libraryName, "Workshop");
    // A mixed page alternates between libraries. One reader per library stays
    // open, and another search over the same libraries reuses it.
    auto opened = std::make_shared<std::atomic<int>>(0);
    m->beforeOpen = [opened](QString kind) { if (kind == "view") ++*opened; };
    auto visit = [&](const QString& text) {
      edit->setText(text);
      QTest::keyClick(edit, Qt::Key_Return);
      if (!QTest::qWaitFor([&] { return m->rowCount() == 8 && !m->busy(); }, 30000)) return false;
      for (int i = 0; i < m->rowCount(); ++i) {
        chooseRow(c, i);
        if (!QTest::qWaitFor([&] { return m->details(i) != nullptr; }, 30000)) return false;
      }
      return true;
    };
    QVERIFY(visit({}));
    QVERIFY(opened->load() <= 2);
    opened->store(0);
    QVERIFY(visit("Chair"));
    QCOMPARE(opened->load(), 0);
    m->beforeOpen = {};
    n = 0;
    while (n < m->rowCount() && m->row(n).library.toStdString() != secondId) ++n;
    QVERIFY(n < m->rowCount());
    chooseRow(c, n);
    QTRY_VERIFY_WITH_TIMEOUT(c->inspector->files->topLevelItemCount() && m->details(n), 30000);
    QVERIFY(!c->inspector->canEdit());
    QVERIFY(!action(win, "asset.trash")->isEnabled());
    QCOMPARE(before, contents());
    auto capture = [&](QWidget* popup, QString name) {
      auto frame = win.grab();
      if (popup) {
        QPainter painter(&frame);
        painter.drawPixmap(win.mapFromGlobal(popup->mapToGlobal(QPoint())), popup->grab());
      }
      return frame.size() == QSize(640, 480) && frame.save(shots + "/" + name + ".png");
    };
    for (QString theme : {"light", "dark"}) {
      action(win, qPrintable("theme." + theme))->trigger();
      QApplication::processEvents();
      QVERIFY(capture(nullptr, "search-" + theme));
      auto* tree = c->searchBar->tree;
      tree->customContextMenuRequested(tree->visualItemRect(tree->topLevelItem(1)).center());
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      QVERIFY(menu);
      QVERIFY(capture(menu, "menu-" + theme));
      menu->close();
      action(win, "library.properties")->trigger();
      auto* box = win.findChild<QMessageBox*>("libraryProperties");
      QVERIFY(box);
      QTRY_VERIFY_WITH_TIMEOUT(box->informativeText().contains("Assets:"), 30000);
      QVERIFY(capture(box, "properties-" + theme));
      box->close();
      QTRY_VERIFY_WITH_TIMEOUT(!win.findChild<QMessageBox*>("libraryProperties"), 30000);
    }
    const auto layout = win.saveState();
    for (auto* panel : {"preview", "files", "details"}) win.findChild<QDockWidget*>(panel)->hide();
    c->setTable(true);
    for (QString theme : {"light", "dark"}) {
      action(win, qPrintable("theme." + theme))->trigger();
      QApplication::processEvents();
      QVERIFY(capture(nullptr, "table-" + theme));
    }
    c->setTable(false);
    QVERIFY(win.restoreState(layout));
    const auto chosen = m->row(n).id;
    int local = 0;
    while (local < m->rowCount() && m->row(local).library.toStdString() == secondId) ++local;
    QVERIFY(local < m->rowCount());
    c->selection->select(m->index(local, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    QVERIFY(!action(win, "asset.bulk")->isEnabled());
    QVERIFY(action(win, "asset.export")->isEnabled());
    QVERIFY(action(win, "asset.copy_id")->isEnabled());
    if (storageWritable(first)) {
      manualMode(win);
      chooseRow(c, local);
      auto* drafts = win.findChild<DraftQueue*>();
      QTRY_VERIFY_WITH_TIMEOUT(drafts->editable() && c->inspector->canEdit() && win.findChild<QWidget*>("row-title"), 30000);
      editTitle(win, "Chair pending");
      QTRY_VERIFY_WITH_TIMEOUT(drafts->hasChanges() && !drafts->saving(), 30000);
      const auto previous = c->selectedAsset();
      QTimer cancel;
      bool answered = false;
      connect(&cancel, &QTimer::timeout, &win, [&] {
        auto* box = win.findChild<QMessageBox*>("draftDecision");
        if (!box || !box->isVisible()) return;
        answered = true;
        cancel.stop();
        box->reject();
      });
      cancel.start();
      win.openLibrary(other);
      QTRY_VERIFY_WITH_TIMEOUT(answered && win.ready(), 30000);
      QCOMPARE(c->selectedAsset(), previous);
      QVERIFY(!c->foreignSelection() && drafts->hasChanges());
      action(win, "edit.discard")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 30000);
    }
    chooseRow(c, n);
    if (storageWritable(other)) {
      auto* change = action(win, "asset.switch_edit");
      QTRY_VERIFY_WITH_TIMEOUT(change->isEnabled(), 30000);
      QProcess writer;
      writer.start(QCoreApplication::applicationFilePath(), {"--owner", other});
      QVERIFY(writer.waitForReadyRead(30000));
      change->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(win.ready(), 30000);
      QVERIFY(c->foreignSelection());
      QCOMPARE(c->selectedAsset(), chosen);
      writer.write("stop\n");
      writer.closeWriteChannel();
      QVERIFY(writer.waitForFinished(30000));
      change->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(win.ready() && win.settings().data.library_id == secondId, 30000);
      QCOMPARE(edit->text(), "Chair");
      QTRY_VERIFY_WITH_TIMEOUT(c->selectedAsset() == chosen && !c->foreignSelection(), 30000);
      auto* queue = win.findChild<DraftQueue*>();
      QTRY_VERIFY_WITH_TIMEOUT(queue->editable() && win.findChild<QWidget*>("detailsWindow"), 30000);
      auto* editor = win.findChild<QWidget*>("detailsWindow");
      QTRY_VERIFY_WITH_TIMEOUT(editor->findChild<QLineEdit*>("inlineTitle"), 30000);
      editor->findChild<QLineEdit*>("inlineTitle")->setText("Chair revised");
      QSignalSpy saved(queue, &DraftQueue::committed);
      action(win, "edit.write")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(!saved.empty(), 30000);
      auto session = app::CatalogSession::open(other.toStdU16String());
      QVERIFY(session);
      auto doc = session->details(chosen.toStdString());
      QVERIFY(doc && doc->at("asset").at("metadata").at("title") == "Chair revised");
      editor->close();
    }
    c->searchBar->scope->setCurrentIndex(0);
    QTRY_COMPARE_WITH_TIMEOUT(m->total(), 4, 30000);
  }

  void libraryRecovery() {
    QTemporaryDir dir(root + "/recovery-XXXXXX");
    auto options = startup(dir.path());
    auto profile = readSettings(options.executableDir, options.configDir);
    const auto studio = dir.filePath("Studio"), drive = dir.filePath("old"), moved = dir.filePath("new");
    for (auto path : {studio, drive}) {
      initLibrary(path);
      am::library::OpenOptions read;
      read.mode = am::library::Mode::read_only;
      auto lib = am::library::Library::open(path.toStdU16String(), read);
      QVERIFY(lib && profile.libraries.connect(*lib));
    }
    profile.data.last_id = profile.libraries.entries.front().library_id;
    const auto id = profile.libraries.entries.back().library_id;
    QVERIFY(writeSettings(profile, File::libraries).isEmpty());
    QVERIFY(writeSettings(profile, File::ui).isEmpty());
    QVERIFY(QDir().rename(drive, moved));
    MainWindow w(options);
    w.show();
    auto* pool = w.findChild<Connections*>();
    auto* tree = w.findChild<QTreeWidget*>("navigationTree");
    QTRY_VERIFY_WITH_TIMEOUT(w.ready() && w.hasLibrary() && pool->available().refs.size() == 1 &&
                             tree->topLevelItemCount() == 2 && pool->reason(id) == guiMessage("am.library.not_found"), 30000);
    auto* node = tree->topLevelItem(1);
    QVERIFY(node->text(0).contains("Locate"));
    tree->customContextMenuRequested(tree->visualItemRect(node).center());
    auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(menu);
    QVERIFY(entries(menu).contains("Retry") && entries(menu).contains("Locate…"));
    menu->close();
    initLibrary(drive);
    pool->retry(id);
    QTRY_COMPARE_WITH_TIMEOUT(pool->reason(id), guiMessage("am.query.wrong_library"), 30000);
    w.connectLibrary({}, moved);
    QTRY_VERIFY_WITH_TIMEOUT(w.warning->text().contains(guiMessage("am.query.duplicate_library")), 30000);
    QCOMPARE(w.settings().libraries.entries.size(), 2u);
    w.connectLibrary(id, moved);
    QTRY_VERIFY_WITH_TIMEOUT(w.ready() && pool->available().refs.size() == 2, 30000);
    QCOMPARE(readSettings(options.executableDir, options.configDir).libraries.entries.back().path,
             std::filesystem::path(moved.toStdU16String()));
    std::weak_ptr<const am::library::Library> reader = pool->available().handles.at(id);
    QTimer::singleShot(0, &w, [] {
      auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      QVERIFY(box);
      box->button(QMessageBox::Yes)->click();
    });
    w.disconnectLibrary(id);
    QTRY_VERIFY_WITH_TIMEOUT(w.ready() && reader.expired(), 30000);
    QCOMPARE(readSettings(options.executableDir, options.configDir).libraries.entries.size(), 1u);
    QVERIFY(QFile::exists(moved + "/am-library.toml"));

    // Another spelling of the same folder is the same library.
    auto spelling = studio + "/";
#ifdef Q_OS_WIN
    spelling = spelling.toUpper();
#endif
    w.openLibrary(spelling);
    QTRY_VERIFY_WITH_TIMEOUT(w.ready() && w.hasLibrary(), 30000);
    QCOMPARE(w.settings().libraries.entries.size(), 1u);
    auto* drafts = w.findChild<DraftQueue*>();
    if (storageWritable(studio)) QTRY_VERIFY_WITH_TIMEOUT(drafts->editable(), 30000);
    action(w, "library.manage")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(w.manager && w.manager->isVisible(), 30000);
    QTimer::singleShot(0, &w, [] {
      auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      QVERIFY(box);
      box->button(QMessageBox::Yes)->click();
    });
    w.disconnectLibrary(w.settings().libraries.entries.front().library_id);
    QTRY_VERIFY_WITH_TIMEOUT(w.ready() && !w.hasLibrary(), 30000);
    QVERIFY(!w.manager || !w.manager->isVisible());
    QVERIFY(w.settings().libraries.entries.empty());
    QVERIFY(QFile::exists(studio + "/am-library.toml"));
  }

  void libraryNodes() {
    QTemporaryDir dir(root + "/nodes-XXXXXX");
    auto opt = startup(dir.path());
    const auto lib = dir.filePath("main");
    initLibrary(lib);
    opt.initialLibrary = lib;
    MainWindow window(opt);
    window.show();
    auto* tree = window.findChild<QTreeWidget*>("navigationTree");
    QTRY_VERIFY_WITH_TIMEOUT(window.ready() && tree->topLevelItemCount() && tree->topLevelItem(0)->childCount(), 30000);
    auto* item = tree->topLevelItem(0);
    QVERIFY(item->font(0).bold());
    QVERIFY(item->text(0).contains("Sample library (current)"));
    QCOMPARE(item->data(0, Qt::AccessibleTextRole).toString(), item->text(0));
    tree->setCurrentItem(item);
    tree->setFocus();
    QTest::keyClick(tree, Qt::Key_F10, Qt::ShiftModifier);
    auto* menu = tree->findChild<QMenu*>("libraryNodeMenu");
    QVERIFY(menu);
    QCOMPARE(entries(menu), QStringList({"Make Current", "Rename…", "Properties", "Show in Folder", "---", "Disconnect"}));
    menu->close();
    if (!storageWritable(lib)) return;
    QTRY_VERIFY_WITH_TIMEOUT(action(window, "library.rename")->isEnabled(), 30000);
    QTimer::singleShot(0, [] {
      auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      dialog->setTextValue("New name");
      dialog->accept();
    });
    action(window, "library.rename")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(tree->topLevelItem(0)->text(0).contains("New name"), 30000);
    QCOMPARE(QProcess::execute(qEnvironmentVariable("AM_CLI_EXE"),
                               {"library", "rename", lib, "--name", "External", "--json"}), 0);
    QTRY_VERIFY_WITH_TIMEOUT(tree->topLevelItem(0)->text(0).contains("External"), 30000);
  }

  void connectedReaders() {
    QTemporaryDir dir(root + "/connected-XXXXXX");
    app::LibraryList list;
    for (int i = 0; i < 5; ++i) {
      const auto path = dir.filePath(QString::number(i));
      if (i < 2) {
        QVERIFY(viewerFixture(path, qEnvironmentVariable("AM_VIEWER_IMAGES")));
      } else initLibrary(path);
      am::library::OpenOptions flags;
      flags.mode = am::library::Mode::read_only;
      auto lib = am::library::Library::open(path.toStdU16String(), flags);
      QVERIFY(lib && list.connect(*lib));
    }
    auto gate = std::make_shared<QSemaphore>();
    auto calls = std::make_shared<std::atomic_int>(0);
    Connections pool;
    pool.policy.timeout = std::chrono::seconds(90);  // Guard only. The semaphore controls completion.
    pool.policy.open = [calls, gate](const auto& ref, std::stop_token token) -> query::OpenPolicy::Reader {
      ++*calls;
      if (ref.path.filename() == "4") {
        std::stop_callback unblock(token, [gate] { gate->release(); });
        gate->acquire();
      }
      return {};
    };
    pool.sync(list);
    QTRY_COMPARE_WITH_TIMEOUT(pool.available().refs.size(), 4u, 30000);
    auto set = pool.available();
    auto q = query::parse("");
    QVERIFY(q);
    query::MultiQuery request;
    request.limit = 2;
    for (int i = 0; i < 4; ++i) {
      auto page = set.run(request, *q, {});
      QVERIFY(page);
      QCOMPARE(page->at("rows").size(), 2u);
      QCOMPARE(page->at("next_cursor").is_null(), i == 3);
      if (i < 3) request.after = page->at("next_cursor").get<std::string>();
    }
    query::MultiQuery totals;
    totals.count = true;
    totals.facets = {"tag"};
    auto summary = set.run(totals, *q, {});
    QVERIFY(summary);
    QCOMPARE(summary->at("count").get<int>(), 8);
    QVERIFY(!summary->at("facets").empty());
    QCOMPARE(pool.available().refs.size(), 4u);
    gate->release();
    QTRY_COMPARE_WITH_TIMEOUT(pool.available().refs.size(), 5u, 30000);
    QCOMPARE(calls->load(), 5);
    QCOMPARE(set.refs.size(), 4u);
    const auto id = list.entries.back().library_id;
    const auto file = dir.filePath("4/am-library.toml");
    QVERIFY(QFile::rename(file, file + ".away"));
    pool.poll();
    QTRY_COMPARE_WITH_TIMEOUT(pool.available().refs.size(), 4u, 30000);
    QVERIFY(QFile::rename(file + ".away", file));
    pool.poll();
    QVERIFY(!pool.reason(id).isEmpty());
    pool.retry(id);
    gate->release();
    QTRY_COMPARE_WITH_TIMEOUT(pool.available().refs.size(), 5u, 30000);
    QCOMPARE(calls->load(), 6);
    std::weak_ptr<const am::library::Library> handle = pool.available().handles.at(id);
    QVERIFY(list.disconnect(id));
    pool.sync(list);
    QVERIFY(handle.expired());
  }

  void newLibrary() { exerciseNewLibrary(); }
  void importRun() { exerciseImportRun(); }
  void importRematch() { exerciseImportRematch(); }
  void importPlan() { exerciseImportPlan(); }
  void importSources() { exerciseImportSources(); }
  void restoreWindow() { exerciseRestore(); }

  void backupSchedule() {
    QTemporaryDir dir(qEnvironmentVariable("AM_BACKUP_ROOT") + "/schedule-XXXXXX");
    const auto lib = dir.filePath("library"), dest = dir.filePath("backups");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    QVERIFY(QDir().mkpath(dest));
    auto options = startup(dir.path());
    std::atomic<qint64> now = 1700000000;
    options.configureBackup = [&](am::backup::CommonOptions& settings) {
      settings.hooks.clock = [&] { return std::chrono::system_clock::time_point{std::chrono::seconds{now.load()}}; };
    };
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
      window.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
      action(window, "library.backup")->trigger();
      auto* dialog = window.findChild<QDialog*>("backupDialog");
      dialog->findChild<QLineEdit*>("backupFolder")->setText(dest);
      dialog->findChild<QComboBox*>("backupUnits")->setCurrentIndex(1);
      auto* save = dialog->findChild<QPushButton*>("saveSchedule");
      QTRY_VERIFY_WITH_TIMEOUT(save->isEnabled(), 30000);
      save->click();
      QTRY_COMPARE_WITH_TIMEOUT(QDir(dest).entryList({"am-backup-*"}, QDir::Dirs).size(), 1, 30000);
      action(window, "library.jobs")->trigger();
      auto* tree = window.findChild<QTreeWidget*>("jobTable");
      QTRY_VERIFY_WITH_TIMEOUT(tree->topLevelItemCount() && tree->topLevelItem(0)->text(0) == "Complete", 30000);
    }
    now += 36000;
    QVERIFY(QDir().rename(dest, dest + "-offline"));
    MainWindow window(options);
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
    QSignalSpy messages(window.statusBar(), &QStatusBar::messageChanged);
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
    QTRY_VERIFY_WITH_TIMEOUT(std::any_of(messages.begin(), messages.end(), [](const auto& m) { return m.front().toString() == "Scheduled backup started"; }), 30000);
    auto* dock = window.findChild<QTreeWidget*>("activeJobs");
    QVERIFY(dock);
    QTRY_VERIFY_WITH_TIMEOUT(dock->topLevelItemCount() && dock->topLevelItem(0)->text(0) == "Failed", 30000);
    action(window, "library.backup")->trigger();
    auto* history = window.findChild<QLabel*>("backupHistory");
    QVERIFY(history->text().contains("outside"));
  }

  void backupWindow() {
    QTemporaryDir dir(qEnvironmentVariable("AM_BACKUP_ROOT") + "/manual-XXXXXX");
    const auto lib = dir.filePath("library"), dest = dir.filePath("copies");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    QVERIFY(QDir().mkpath(dest));
    MainWindow window(startup(dir.path()));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
    action(window, "library.backup")->trigger();
    auto* dialog = window.findChild<QDialog*>("backupDialog");
    QVERIFY(dialog);
    auto* folder = dialog->findChild<QLineEdit*>("backupFolder");
    auto* now = dialog->findChild<QPushButton*>("backupNow");
    auto* estimate = dialog->findChild<QLabel*>("backupSpace");
    QVERIFY(dialog->findChild<QCheckBox*>("backupTrash")->isChecked());
    QVERIFY(!dialog->findChild<QCheckBox*>("backupCheck")->isChecked());
    folder->setText(lib + "/assets");
    QTRY_VERIFY_WITH_TIMEOUT(estimate->text().contains("outside"), 30000);
    QVERIFY(!now->isEnabled());
    folder->setText(dest);
    QTRY_VERIFY_WITH_TIMEOUT(now->isEnabled(), 30000);
    QVERIFY(estimate->text().contains("free"));
    captureBackup(window, *dialog, "backup");
    QTest::keyClick(now, Qt::Key_Space);
    auto* tree = window.findChild<QTreeWidget*>("jobTable");
    QTRY_VERIFY_WITH_TIMEOUT(tree->topLevelItemCount() && tree->topLevelItem(0)->text(0) == "Complete", 30000);
    QCOMPARE(window.settings().data.backup_folder, dest.toStdString());
    auto copies = QDir(dest).entryList({"am-backup-*"}, QDir::Dirs);
    QCOMPARE(copies.size(), 1);
    QVERIFY(QFileInfo::exists(dest + "/" + copies.front() + "/backup-manifest.json"));
  }

  void jobVerify() {
    QTemporaryDir dir(qEnvironmentVariable("AM_JOB_SHOTS") + "/verify-XXXXXX");
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    MainWindow window(startup(dir.path()));
    window.show();
    QTRY_VERIFY(window.ready());
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
    auto* verify = action(window, "library.verify");
    QVERIFY(verify && verify->isEnabled());
    verify->trigger();
    auto* center = window.findChild<JobCenter*>();
    auto* tree = center->findChild<QTreeWidget*>("jobTable");
    QTRY_VERIFY_WITH_TIMEOUT(tree->topLevelItemCount() && tree->topLevelItem(0)->text(0) == "Succeeded", 30000);
    QCOMPARE(tree->topLevelItem(0)->text(1), "Verify library");
    auto* show = center->findChild<QPushButton*>("jobresult");
    QVERIFY(show);
    show->click();
    QVERIFY(!center->isVisible());
    const auto& query = window.findChild<Catalog*>()->searchBar->query;
    QVERIFY(query.at("trash") == "include" && query.at("where").at("any").size() == 3);
    action(window, "library.jobs")->trigger();
    auto* clear = center->findChild<QPushButton*>("clearJobs");
    QTRY_VERIFY(clear->isEnabled());
    bool counted = false;
    QString question;
    // Failed once in public CI (Release, 2026-12-25) without naming the step.
    const auto explain = qScopeGuard([&] {
      if (!QTest::currentTestFailed()) return;
      qWarning() << "question:" << question << "rows:" << tree->topLevelItemCount()
                 << "clear enabled:" << clear->isEnabled()
                 << "warning:" << window.findChild<QLabel*>("warning")->text();
    });
    QTimer respond;
    connect(&respond, &QTimer::timeout, &window, [&] {
      auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      if (!box) return;
      question = box->text();
      counted = question.contains("1 finished job");
      respond.stop();
      if (auto* yes = box->button(QMessageBox::Yes))
        yes->click();
      else
        box->reject();
    });
    respond.start(0);
    clear->click();
    QTRY_VERIFY_WITH_TIMEOUT(counted && tree->topLevelItemCount() == 0, 30000);
    QVERIFY(window.close());
  }

  void jobPresentation() {
    const auto shots = qEnvironmentVariable("AM_JOB_SHOTS");
    QTemporaryDir dir(shots + "/display-XXXXXX");
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    JobSourceNames names;
    int reads = 0;
    auto plan = [&]() -> std::optional<JobSourceNames::Names> {
      ++reads;
      return JobSourceNames::Names{{"mill", "Mill.zip"}, {"tower", "Tower.zip"}};
    };
    auto missing = [&]() -> std::optional<JobSourceNames::Names> {
      ++reads;
      return {};
    };
    QCOMPARE(names.lookup("plan", "mill", plan), "Mill.zip");
    QCOMPARE(names.lookup("plan", "tower", missing), "Tower.zip");
    QVERIFY(names.lookup("missing", "tower", missing).isEmpty());
    QVERIFY(names.lookup("missing", "tower", plan).isEmpty());
    QCOMPARE(reads, 2);
    JobSourceNames reopened;
    QCOMPARE(reopened.lookup("missing", "tower", plan), "Tower.zip");
    QCOMPARE(reads, 3);
    // Plans can be large: the opening read must not touch them.
    {
      QFile file(dir.filePath("plan.json"));
      QVERIFY(file.open(QIODevice::WriteOnly));
      const QByteArray content = R"({"nodes":[{"id":"n1","name":"Mill.zip"}],"candidates":[
          {"id":"c1","title_hint":"Mill","inputs":[{"objects":[{"node":"n1"}]}]}]})";
      file.write(content);
      file.close();
      const QJsonObject params{{"plan_path", file.fileName()}, {"candidate_id", "c1"},
          {"plan_sha256", QString(QCryptographicHash::hash(content, QCryptographicHash::Sha256).toHex())}};
      QString id, job;
      {
        auto catalog = am::catalog::Catalog::open(lib.toStdU16String());
        QVERIFY(catalog);
        id = QString::fromStdString(catalog->library().config().library_id);
        auto record = catalog->job_store().enqueue(
            {"import.asset", QJsonDocument(params).toJson(QJsonDocument::Compact).toStdString()});
        QVERIFY(record);
        job = QString::fromStdString(record->job_id);
        QVERIFY(catalog->job_store().transition(record->job_id, am::contracts::JobState::queued,
                                                am::contracts::JobState::cancelled));
      }
      auto opened = readJobs(lib.toStdU16String(), id, false, {});
      QVERIFY(opened);
      QVERIFY((*opened)->namesPending);
      QCOMPARE((*opened)->entries[job].source, file.fileName());
      auto polled = readJobs(lib.toStdU16String(), id, false, (*opened)->sources);
      QVERIFY(polled);
      QVERIFY(!(*polled)->namesPending);
      QCOMPARE((*polled)->entries[job].source, "Mill.zip");
    }
    // The view receives synthetic snapshots below. Hold real polling
    // until those checks have finished, including on a slow renderer.
    QSemaphore polls;
    std::atomic_bool initial = true;
    auto options = startup(dir.path());
    options.beforeInspect = [&] {
      if (initial.exchange(false)) return;
      polls.acquire();
      polls.release();
    };
    MainWindow window(options);
    auto unblock = qScopeGuard([&] { polls.release(); });
    window.show();
    QTRY_VERIFY(window.ready());
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
    action(window, "view.pending")->trigger();
    action(window, "library.jobs")->trigger();
    auto* center = window.findChild<JobCenter*>();
    auto* tree = center->findChild<QTreeWidget*>("jobTable");
    auto* dock = window.findChild<QDockWidget*>("jobs");
    QTRY_VERIFY(tree->isVisible() && !tree->size().isEmpty() && dock->isVisible());
    auto* filters = center->findChild<QListWidget*>("jobFilters");
    using State = am::contracts::JobState;
    Snapshot data;
    data.jobs = std::make_shared<JobSnapshot>();
    auto add = [&](std::string id, std::string type, State state, std::string params = "{}",
                   std::optional<std::string> parent = {}) {
      am::contracts::JobRecord job;
      job.type = type;
      job.job_id = id;
      job.state = state;
      job.parent_id = parent;
      job.params_json = params;
      if (state != State::queued) job.started_at = "2026-12-24T09:15:00Z";
      if (job_finished(state)) job.finished_at = "2026-12-24T09:17:00Z";
      if (state == State::needs_decision)
        job.decision_json = R"({"kind":"am.import.run.asset_in_trash","options":["retry","skip"]})";
      auto key = QString::fromStdString(id);
      data.jobs->order.append(key);
      data.jobs->entries.insert(key, describeJob(job));
    };
    add("a", "library.backup", State::paused);
    add("b", "library.verify", State::queued);
    add("c", "features.build", State::queued);
    auto check = [&](State state, QStringList expected) {
      data.jobs->entries["b"].job.state = state;
      auto& row = data.jobs->entries["b"];
      if (state == State::needs_decision) row.decision = {{"kind", "probe"}, { "options", QJsonArray{"continue"} }};
      center->apply(data, true);
      center->openCenter("b");
      for (QString name : {"pause", "cancel", "up", "down", "resume", "Answer_continue", "retry", "remove", "result"}) {
        auto* button = center->findChild<QPushButton*>("job" + name);
        QVERIFY2(bool(button) == expected.contains(name), qPrintable(name));
        if (button) QVERIFY(button->isEnabled() && !button->accessibleName().isEmpty());
      }
    };
    check(State::queued, {"pause", "cancel", "up", "down"});
    check(State::running, {"pause", "cancel"});
    auto* pause = center->findChild<QPushButton*>("jobpause");
    auto* list = dock->findChild<QTreeWidget*>();
    QVERIFY(pause && list && list->topLevelItemCount());
    auto* details = list->itemWidget(list->topLevelItem(0), 3);
    QVERIFY(details);
    pause->setFocus();
    QTRY_COMPARE(center->focusWidget(), pause);
    center->apply(data, true);
    QCOMPARE(center->findChild<QPushButton*>("jobpause"), pause);
    QCOMPARE(list->itemWidget(list->topLevelItem(0), 3), details);
    QCOMPARE(center->focusWidget(), pause);
    const auto iconMatches = [&](QIcon::Mode mode, QPalette::ColorRole role) {
      const auto pix = tree->currentItem()->icon(0).pixmap(16, 16, mode).toImage();
      for (int y = 0; y < pix.height(); ++y)
        for (int x = 0; x < pix.width(); ++x)
          if (pix.pixelColor(x, y).alpha() == 255)
            return pix.pixelColor(x, y).rgb() == center->palette().color(role).rgb();
      return false;
    };
    for (QString theme : {QString("light"), QString("dark")}) {
      action(window, qPrintable("theme." + theme))->trigger();
      QTRY_COMPARE(center->palette().window().color().lightness() < 128, theme == "dark");
      QTRY_VERIFY(iconMatches(QIcon::Normal, QPalette::Text));
      QTRY_VERIFY(iconMatches(QIcon::Selected, QPalette::HighlightedText));
      QCOMPARE(center->findChild<QPushButton*>("jobpause"), pause);
    }
    data.jobs->entries["a"].job.state = State::cancelled;
    center->apply(data, true);
    QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toString(), "b");
    QTRY_COMPARE(center->focusWidget(), center->findChild<QPushButton*>("jobpause"));
    data.jobs->entries["a"].job.state = State::paused;
    check(State::paused, {"resume", "cancel", "up", "down"});
    check(State::needs_decision, {"Answer_continue", "cancel"});
    check(State::waiting_resources, {"resume", "cancel"});
    check(State::resource_error, {"retry", "cancel"});
    check(State::cannot_continue_safely, {"retry", "cancel"});
    check(State::failed, {"retry", "remove"});
    check(State::succeeded, {"result", "remove"});
    check(State::cancelled, {"remove"});
    data.readOnly = true;
    center->apply(data, true);
    QVERIFY(!center->findChild<QPushButton*>("jobremove")->isEnabled());
    QVERIFY(center->findChild<QLabel*>("jobNotice")->isVisible());
    data.readOnly = false;
    // A lock seen while this window was using the library is not a foreign
    // owner, and does not prove that a known foreign owner has left.
    data.locked = data.ownLock = true;
    center->apply(data, true);
    QVERIFY(center->writable() && center->findChild<QPushButton*>("jobremove")->isEnabled());
    data.ownLock = false;
    center->apply(data, true);
    QVERIFY(!center->writable() && !center->findChild<QPushButton*>("jobremove")->isEnabled());
    data.ownLock = true;
    center->apply(data, true);
    QVERIFY(!center->writable());
    data.locked = data.ownLock = false;
    center->apply(data, true);
    QVERIFY(center->writable());
    data.jobs = std::make_shared<JobSnapshot>();
    add("import", "import.run", State::running, R"({"source":"Architecture / Village"} )");
    add("mill", "import.asset", State::succeeded, R"({"original_name":"Water Mill.zip"})", "import");
    add("bridge", "import.asset", State::succeeded, R"({"original_name":"Stone Bridge.zip"})", "import");
    add("barn", "import.asset", State::needs_decision, R"({"original_name":"Old Barn.zip"})", "import");
    add("tower", "import.asset", State::running, R"({"original_name":"Bell Tower.zip"})", "import");
    add("verify", "library.verify", State::queued);
    add("backup", "library.backup", State::paused);
    add("tags", "metadata.bulk", State::succeeded,
        R"({"window_group":"edit","action":"tag.add","items":[{"asset_id":"1"},{"asset_id":"2"}]})");
    add("license", "metadata.bulk", State::succeeded,
        R"({"window_group":"edit","action":"meta.set","args":{"field":"license"},"items":[{"asset_id":"1"}]})");
    add("previous", "import.run", State::succeeded);
    data.jobs->entries["previous"].job.finished_at = "2001-01-01T00:00:00Z";
    auto* events = window.findChild<JobUpdates*>();
    QVERIFY(events);
    auto tick = data.jobs->entries["tower"].job;
    tick.progress = {23, 41, "files", "reading"};
    for (auto size : {QSize(1000, 680), QSize(640, 480)}) {
      for (QString theme : {QString("light"), QString("dark")}) {
        action(window, qPrintable("theme." + theme))->trigger();
        window.resize(size);
        QTRY_COMPARE(center->palette().window().color().lightness() < 128, theme == "dark");
        center->resize(size);
        window.resizeDocks({dock}, {170}, Qt::Vertical);
        center->apply(data, true);
        center->openCenter("tower");
        QTRY_VERIFY(center->findChild<QPushButton*>("jobpause") &&
                    center->findChild<QPushButton*>("jobpause")->isVisible());
        auto* item = tree->currentItem();
        QVERIFY(item->parent() && item->parent()->isExpanded());
        const int pos = tree->verticalScrollBar()->value();
        emit events->jobEvent({am::jobs::EventKind::progress, tick, 2.0});
        QCOMPARE(item, tree->currentItem());
        QCOMPARE(pos, tree->verticalScrollBar()->value());
        QVERIFY(item->parent()->isExpanded());
        QVERIFY(item->text(2).contains("23 of 41") && item->text(2).contains("≈ 9 s"));
        QCOMPARE(tree->topLevelItem(3)->text(1), "Edit 2 assets · Tags, License");
        const auto suffix = "-" + theme + (size.width() == 640 ? "-640" : "") + ".png";
        QCOMPARE(center->size(), size);
        QVERIFY(center->grab().save(shots + "/center" + suffix));
        QVERIFY(window.grab().save(shots + "/dock" + suffix));
        center->openCenter("barn", true);
        QTRY_VERIFY(center->findChild<QPushButton*>("jobAnswer_skip") &&
                    center->findChild<QPushButton*>("jobAnswer_skip")->isVisible());
        QCOMPARE(center->findChild<QPushButton*>("jobAnswer_skip")->text(), "Skip");
        QCOMPARE(center->findChild<QPushButton*>("jobAnswer_retry")->text(), "Retry");
        auto* question = center->findChild<QLabel*>("jobQuestion");
        QVERIFY(question);
        QTRY_VERIFY(question->height() >= question->heightForWidth(question->width()));
        QCOMPARE(tree->currentItem()->text(1), "Old Barn.zip");
        QVERIFY(center->grab().save(shots + "/question" + suffix));
      }
    }
    filters->setCurrentRow(4);
    QCOMPARE(tree->topLevelItemCount(), 1);
    auto* older = center->findChild<QCheckBox*>();
    QVERIFY(older && older->isVisible());
    older->setChecked(true);
    QCOMPARE(tree->topLevelItemCount(), 2);
    data.jobs = std::make_shared<JobSnapshot>();
    add("slow", "library.verify", State::running);
    center->apply(data, true);
    center->openCenter("slow");
    QVERIFY(center->hasWork());
    data.jobRevision = center->revision();
    auto done = data.jobs->entries["slow"].job;
    done.state = State::succeeded;
    emit events->jobEvent({am::jobs::EventKind::finished, done, {}});
    center->apply(data, true);
    QTRY_COMPARE(tree->currentItem()->text(0), "Succeeded");
    QVERIFY(!center->hasWork());
    // A later read is authoritative, even if identical to the previous read.
    data.jobRevision = center->revision();
    center->apply(data, true);
    QCOMPARE(tree->currentItem()->text(0), "Running");
    QVERIFY(center->hasWork());
    data.jobs = std::make_shared<JobSnapshot>();
    add("failed", "import.run", State::failed);
    data.jobs->entries["failed"].decision = {{"kind", "am.import.run.child_decision"},
                                              {"options", QJsonArray{"retry", "inspect"}}};
    add("part", "import.asset", State::failed, R"({"original_name":"Wheel.zip"})", "failed");
    center->apply(data, true);
    center->openCenter("failed");
    QCOMPARE(center->findChild<QPushButton*>("jobretry")->text(), "Retry failed");
    QCOMPARE(center->findChild<QLabel*>("jobPastQuestion")->text(), "A child import job requires a decision.");
    QCOMPARE(center->findChild<QLabel*>("jobPastOptions")->text(), "Retry, inspect");
    QVERIFY(!center->findChild<QPushButton*>("jobAnswer_retry"));
    QVERIFY(!window.findChild<QToolButton*>("decisions")->isVisible());
    polls.release();
    unblock.dismiss();
    QVERIFY(window.close());
  }

  void decisions() {
    QTemporaryDir dir(root + "/decisions-XXXXXX");
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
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
    QTRY_VERIFY(indicator->isVisible() && !indicator->size().isEmpty());
    QTest::mouseClick(indicator, Qt::LeftButton);
    auto* center = window.findChild<JobCenter*>();
    QTRY_VERIFY(center->isVisible());
    QCOMPARE(center->findChild<QListWidget*>("jobFilters")->currentRow(), 2);
    QCOMPARE(center->findChild<QLabel*>("jobQuestion")->text(), "Continue the test job?");
    center->close();
    action(window,"view.pending")->trigger();
    auto* jobs = window.findChild<QDockWidget*>("jobs");
    auto* tree = jobs->findChild<QTreeWidget*>("activeJobs");
    QTRY_VERIFY(tree->isVisible());
    QCOMPARE(tree->topLevelItemCount(), 1);
    QCOMPARE(tree->topLevelItem(0)->text(0), "Needs decision");
    QCOMPARE(tree->topLevelItem(0)->text(1), "Test job");
    QVERIFY(qobject_cast<QPushButton*>(tree->itemWidget(tree->topLevelItem(0),3)));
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
  // Without a console Qt for Windows sends test results to the debugger only,
  // so a failure in CI would leave an empty log.
  qputenv("QT_FORCE_STDERR_LOGGING", "1");
  QApplication application(argc, argv);
#ifdef AM_GUI_CONTAINER
  const auto args = application.arguments();
  if (args.size() == 4 && args.at(1) == "--trash-fixture" &&
      QFile::exists(args.at(2) + ".gen.json") && args.at(2).startsWith(qEnvironmentVariable("AM_CATALOG_ROOT") + "/test-"))
    return libraryFixture(args.at(1), args.at(2), args.at(3));
  if (args.size() == 3 && (args.at(1) == "--owner" || args.at(1) == "--raw-owner" || args.at(1) == "--question"))
    return libraryFixture(args.at(1), args.at(2));
#endif
  GuiTest test;
  return QTest::qExec(&test, argc, argv);
}
#include "test_gui.moc"
