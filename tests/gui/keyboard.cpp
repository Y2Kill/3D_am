#include "window.hpp"
#include "catalog.hpp"
#include "draft_queue.hpp"
#include "search.hpp"
#include "import_dialog.hpp"
#include "job_center.hpp"
#include "restore_dialog.hpp"
#include <QtTest>
#include <QClipboard>
#include <QDateTimeEdit>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QStackedWidget>
#include <QTreeWidget>

bool storageWritable(const QString&);

namespace {
void press(Qt::Key key, Qt::KeyboardModifiers modifiers = {}) {
  QVERIFY(QApplication::activeWindow());
  auto* focus = QApplication::focusWidget();
  qInfo() << key << (focus ? focus->objectName() : QString("window"));
  QTest::keyClick(focus ? focus : QApplication::activeWindow(), key, modifiers);
}
// Send keys to the actual focus owner. Never give a destination focus to
// simulate reaching it. Date fields have several internal Tab stops.
bool reach(QWidget* target, bool reverse = false) {
  if (!target || !target->isEnabled() || !target->isVisible()) return false;
  QSet<QPair<QWidget*, int>> visited;
  while (auto* focus = QApplication::focusWidget()) {
    if (focus == target) {
      QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
      if (focus->visibleRegion().isEmpty()) qWarning() << "Focus outside viewport" << focus;
      return !focus->visibleRegion().isEmpty();
    }
    auto* date = qobject_cast<QDateTimeEdit*>(focus);
    auto stop = qMakePair(focus, date ? date->currentSectionIndex() : -1);
    if (visited.contains(stop) || focus->window() != target->window()) break;
    visited.insert(stop);
    QTest::keyClick(focus, Qt::Key_Tab, reverse ? Qt::ShiftModifier : Qt::NoModifier);
  }
  qWarning() << "Tab did not reach" << target << "from" << QApplication::focusWidget();
  return false;
}
// Every Tab must move on, and the whole circle must lead back to the start.
void circle(QWidget* top) {
  auto* start = QApplication::focusWidget();
  QVERIFY(start && start->window() == top);
  auto* focus = start;
  for (int i = 0; i < 100; ++i) {
    QTest::keyClick(focus, Qt::Key_Tab);
    auto* next = QApplication::focusWidget();
    QVERIFY2(next && next != focus, qPrintable("Tab is trapped at " + focus->objectName()));
    focus = next;
    if (focus == start) return;
  }
  QFAIL("Tab does not return to the start");
}
void paste(QString text) {
  QApplication::clipboard()->setText(text);
  press(Qt::Key_A, Qt::ControlModifier);
  press(Qt::Key_V, Qt::ControlModifier);
}
void command(MainWindow& w, QString name) {
  bool found = false;
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(&timer, &QTimer::timeout, &w, [&] {
    auto* popup = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QVERIFY(popup);
    auto guard = qScopeGuard([&] { popup->reject(); });
    QCOMPARE(popup->objectName(), "commandPalette");
    QTRY_VERIFY_WITH_TIMEOUT(popup->findChild<QLineEdit*>()->hasFocus(), 30000);
    QTest::keyClicks(QApplication::focusWidget(), name);
    auto* current = popup->findChild<QTreeWidget*>()->currentItem();
    QVERIFY2(current && current->text(0).contains(name), qPrintable(name));
    found = true;
    press(Qt::Key_Return);
    guard.dismiss();
  });
  timer.start(0);
  press(Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
  QVERIFY2(found, qPrintable(name));
}
}  // namespace

void exerciseKeys() {
  QTemporaryDir dir(qEnvironmentVariable("AM_SCREEN_ROOT") + "/keys-XXXXXX");
  QVERIFY(dir.isValid());
  {
    MainWindow empty({dir.path(), dir.filePath("empty"), false, {}, {}});
    empty.show();
    QTRY_VERIFY_WITH_TIMEOUT(empty.ready() && empty.isActiveWindow(), 30000);
    auto* open = empty.findChild<QWidget*>("openLibrary");
    QVERIFY(open && open->isVisible());
    open->setFocus();
    QTRY_VERIFY_WITH_TIMEOUT(open->hasFocus(), 30000);
    circle(&empty);
    if (QTest::currentTestFailed()) return;
  }
  const auto lib = dir.filePath("Studio");
  QProcess gen;
  gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out", lib, "--profile", "query-v1", "--count", "6",
                                                "--assume-capabilities", "--json"});
  QVERIFY(gen.waitForFinished(300000));
  QCOMPARE(gen.exitCode(), 0);
  const bool writable = storageWritable(lib);
  if (writable) QCOMPARE(QProcess::execute(QCoreApplication::applicationFilePath(), {"--question", lib}), 0);
  MainWindow w({dir.path(), dir.filePath("config"), false, {}, {}});
  w.resize(1440, 900);
  w.show();
  QTRY_VERIFY_WITH_TIMEOUT(w.ready() && w.isActiveWindow(), 30000);
  QTimer::singleShot(0, &w, [&] {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QVERIFY(dialog);
    auto guard = qScopeGuard([&] { dialog->reject(); });
    QTRY_VERIFY_WITH_TIMEOUT(dialog->isActiveWindow(), 30000);
    QVERIFY(reach(dialog->findChild<QLineEdit*>()));
    paste(lib);
    press(Qt::Key_Return);
    guard.dismiss();
  });
  press(Qt::Key_O, Qt::ControlModifier);
  auto* c = w.findChild<Catalog*>();
  QTRY_VERIFY_WITH_TIMEOUT(w.hasLibrary() && c->model->rowCount() == 6, 30000);
  // Offscreen has no window manager to reactivate a parent after a dialog.
  w.activateWindow();
  QTRY_VERIFY_WITH_TIMEOUT(w.isActiveWindow(), 30000);
  auto* navigation = w.findChild<QTreeWidget*>("navigationTree");
  QVERIFY(navigation && navigation->isVisible());
  QVERIFY(reach(navigation));
  press(Qt::Key_F, Qt::ControlModifier);
  auto* search = c->searchBar->edit;
  QTRY_VERIFY_WITH_TIMEOUT(search->hasFocus(), 30000);
  paste("tag:\"Model 0\"");
  auto epoch = c->model->epoch();
  press(Qt::Key_Return);
  QTRY_VERIFY_WITH_TIMEOUT(c->model->epoch() > epoch && !c->model->busy() && c->model->rowCount(), 30000);
  QVERIFY(reach(c->cards));
  press(Qt::Key_Home);
  QTRY_VERIFY_WITH_TIMEOUT(c->selectionCount() == 1, 30000);
  press(Qt::Key_Return);
  QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("viewer") && w.findChild<QWidget*>("viewer")->isVisible(), 30000);
  press(Qt::Key_Escape);
  QTRY_VERIFY_WITH_TIMEOUT(c->cards->hasFocus(), 30000);
  if (!writable) {
    qInfo() << "Read-only storage: write scenarios not exercised";
    return;
  }
  QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QAction*>("asset.edit_details")->isEnabled(), 30000);
  command(w, "Edit Details");
  auto* editor = w.findChild<QWidget*>("detailsWindow");
  QTRY_VERIFY_WITH_TIMEOUT(editor && editor->isActiveWindow() && editor->findChild<QLineEdit*>("inlineTitle"), 30000);
  QVERIFY(reach(editor->findChild<QLineEdit*>("inlineTitle")));
  paste("Oak chair");
  press(Qt::Key_Return);
  auto* drafts = w.findChild<DraftQueue*>();
  QTRY_VERIFY_WITH_TIMEOUT(drafts->canWrite(), 30000);
  press(Qt::Key_S, Qt::ControlModifier);
  QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges() && !drafts->saving(), 30000);
  auto changed = [&] {
    for (int i = 0; i < c->model->rowCount(); ++i)
      if (c->model->row(i).title == "Oak chair") return true;
    return false;
  };
  QTRY_VERIFY_WITH_TIMEOUT(changed(), 30000);
  QVERIFY(reach(editor->findChild<QPushButton*>("editorClose"), true));
  press(Qt::Key_Space);
  w.activateWindow();
  QTRY_VERIFY_WITH_TIMEOUT(w.isActiveWindow(), 30000);
  press(Qt::Key_J, Qt::ControlModifier);
  auto* active = w.findChild<QTreeWidget*>("activeJobs");
  QTRY_VERIFY_WITH_TIMEOUT(active->hasFocus() && active->topLevelItemCount(), 30000);
  press(Qt::Key_Home);
  press(Qt::Key_Return);
  auto* jobs = w.findChild<JobCenter*>();
  QTRY_VERIFY_WITH_TIMEOUT(jobs && jobs->isActiveWindow() && jobs->findChild<QPushButton*>("jobAnswer_continue"), 30000);
  QVERIFY(reach(jobs->findChild<QPushButton*>("jobAnswer_continue")));
  press(Qt::Key_Space);
  QTRY_VERIFY_WITH_TIMEOUT(!jobs->findChild<QPushButton*>("jobAnswer_continue"), 30000);
  press(Qt::Key_Escape);
  w.activateWindow();
  QTRY_VERIFY_WITH_TIMEOUT(w.isActiveWindow(), 30000);
  command(w, "File / Import");
  auto* importing = w.findChild<ImportDialog*>();
  QTRY_VERIFY_WITH_TIMEOUT(importing && importing->isActiveWindow(), 30000);
  // The native chooser is outside the application. Supply its result.
  QFile source(dir.filePath("Desk lamp.obj"));
  QVERIFY(source.open(QIODevice::WriteOnly));
  source.write("v 0 1 2\n");
  source.close();
  importing->addSources({source.fileName()});
  QVERIFY(reach(importing->findChild<QPushButton*>("importScan")));
  press(Qt::Key_Space);
  auto* run = importing->findChild<QPushButton*>("runImport");
  QTRY_VERIFY_WITH_TIMEOUT(run && run->isVisible() && run->isEnabled(), 30000);
  QVERIFY(reach(run));
  press(Qt::Key_Space);
  auto* imported = importing->findChild<QPushButton*>("showImported");
  QTRY_VERIFY_WITH_TIMEOUT(imported->isVisible(), 30000);
  if (jobs->isActiveWindow()) press(Qt::Key_Escape);
  importing->activateWindow();
  QTRY_VERIFY_WITH_TIMEOUT(importing->isActiveWindow(), 30000);
  QVERIFY(reach(imported));
  press(Qt::Key_Space);
  w.activateWindow();
  QTRY_VERIFY_WITH_TIMEOUT(w.isActiveWindow(), 30000);
  command(w, "Back Up Library");
  auto* backup = w.findChild<QDialog*>("backupDialog");
  QTRY_VERIFY_WITH_TIMEOUT(backup && backup->isActiveWindow(), 30000);
  const auto dest = dir.filePath("copies");
  QVERIFY(QDir().mkpath(dest));
  QVERIFY(reach(backup->findChild<QLineEdit*>("backupFolder")));
  paste(dest);
  auto* now = backup->findChild<QPushButton*>("backupNow");
  QTRY_VERIFY_WITH_TIMEOUT(now->isEnabled(), 30000);
  QVERIFY(reach(now));
  press(Qt::Key_Space);
  auto copies = [&] { return QDir(dest).entryList({"am-backup-*"}, QDir::Dirs); };
  QTRY_VERIFY_WITH_TIMEOUT(jobs->isActiveWindow() && copies().size() == 1, 30000);
  press(Qt::Key_Escape);
  w.activateWindow();
  QTRY_VERIFY_WITH_TIMEOUT(w.isActiveWindow(), 30000);
  command(w, "Library / Restore");
  auto* restore = w.findChild<RestoreDialog*>();
  QTRY_VERIFY_WITH_TIMEOUT(restore && restore->isActiveWindow(), 30000);
  auto* next = restore->findChild<QPushButton*>("restoreNext");
  auto* pages = restore->findChild<QStackedWidget*>("restoreSteps");
  QVERIFY(reach(restore->findChild<QLineEdit*>("restoreSource")));
  paste(dest + "/" + copies().front());
  auto* verify = restore->findChild<QPushButton*>("verifyBackup");
  QTRY_VERIFY2_WITH_TIMEOUT(verify->isEnabled(), qPrintable(verify->toolTip()), 90000);
  QVERIFY(reach(verify));
  press(Qt::Key_Space);
  for (int i = 1; i <= 3; ++i) {
    if (i == 2) {
      QVERIFY(reach(restore->findChild<QLineEdit*>("restoreDestination")));
      paste(dir.filePath("Restored"));
    }
    QTRY_VERIFY_WITH_TIMEOUT(next->isEnabled(), 30000);
    QVERIFY(reach(next));
    press(Qt::Key_Space);
    QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), i, 30000);
  }
  QVERIFY(QDir(dir.filePath("Restored/assets")).exists());
  QVERIFY(reach(restore->findChild<QPushButton*>("restoreCancel")));
  press(Qt::Key_Space);
  w.activateWindow();
  QTRY_VERIFY_WITH_TIMEOUT(w.isActiveWindow(), 30000);
  press(Qt::Key_Q, Qt::ControlModifier);
  QTRY_VERIFY_WITH_TIMEOUT(!w.isVisible(), 30000);
}
