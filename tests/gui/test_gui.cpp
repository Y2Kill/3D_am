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
#include <QStandardPaths>
#include <QtTest>

class GuiTest final : public QObject {
  Q_OBJECT
private slots:
  void initTestCase() {
#ifdef Q_OS_WIN
    // The offscreen plugin has no native Windows font database.
    const auto font = QStandardPaths::locate(QStandardPaths::FontsLocation, QStringLiteral("segoeui.ttf"));
    const int id = QFontDatabase::addApplicationFont(font);
    const auto families = QFontDatabase::applicationFontFamilies(id);
    if (!families.isEmpty()) QApplication::setFont(QFont(families.first(), 10));
#endif
  }

  void windowLayout() {
    MainWindow window;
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
    QCOMPARE(menus.size(), 1);
    QCOMPARE(menus.first()->text(), QStringLiteral("&File"));
    auto* menu = menus.first()->menu();
    QVERIFY(menu);
    QCOMPARE(menu->actions().size(), 1);
    auto* exit = menu->actions().first();
    QCOMPARE(exit->text(), QStringLiteral("E&xit"));
    const QString path = qEnvironmentVariable("AM_GUI_SCREENSHOT");
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QVERIFY(window.grab().save(path));
    exit->trigger();
    QVERIFY(!window.isVisible());
  }

  void selftest() {
    QProcess child;
    child.start(qEnvironmentVariable("AM_GUI_EXE"), {"--selftest"});
    QVERIFY(child.waitForFinished());
    QCOMPARE(child.exitStatus(), QProcess::NormalExit);
    QCOMPARE(child.exitCode(), 0);
    QCOMPARE(child.readAllStandardOutput().trimmed(), QByteArray("selftest=ok panels=3 qm_loaded=1"));
  }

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
QTEST_MAIN(GuiTest)
#include "test_gui.moc"
