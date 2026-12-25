#include "window.hpp"
#include "job_center.hpp"
#include "draft_queue.hpp"
#include "am/application/catalog_session.hpp"
#include "restore_dialog.hpp"
#include "am/storage/db/sqlite.hpp"
#include <QtTest>
#include <QAccessible>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>

bool storageWritable(const QString&);
bool supportTitle(const QString&, const QString&);
bool savedSearchFixture(const QString&);

namespace {
const auto root = qEnvironmentVariable("AM_BACKUP_ROOT");
QByteArray bytes(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return {};
  return file.readAll();
}
void accessible(QWidget* w) {
  auto* iface = QAccessible::queryAccessibleInterface(w);
  QVERIFY(iface);
  QVERIFY(iface->role() != QAccessible::NoRole);
  QVERIFY2(!iface->text(QAccessible::Name).isEmpty(), qPrintable(w->objectName()));
}
}  // namespace

void captureBackup(MainWindow& window, QWidget& dialog, const QString& page) {
  const auto original = dialog.size();
  for (auto theme : {QString("light"), QString("dark")}) {
    window.findChild<QAction*>("theme." + theme)->trigger();
    for (const auto size : {QSize(1000, 680), QSize(640, 480)}) {
      dialog.resize(size);
      QApplication::processEvents();
      auto image = dialog.grab();
      QCOMPARE(image.deviceIndependentSize().toSize(), size);
      auto file = root + "/" + page + "-" + theme + "-" + QString::number(size.width()) + "x" +
                  QString::number(size.height()) + ".png";
      QVERIFY(image.save(file));
    }
  }
  dialog.resize(original);
}

void exerciseRestore() {
  QTemporaryDir dir(root + "/restore-XXXXXX");
  QVERIFY(dir.isValid());
  const auto lib = dir.filePath("Model shelf"), dest = dir.filePath("Restored shelf");
  QProcess gen;
  gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out", lib, "--count", "3", "--assume-capabilities", "--json"});
  QVERIFY(gen.waitForFinished(300000));
  QCOMPARE(gen.exitCode(), 0);
  if (!storageWritable(lib)) return;
  QVERIFY(savedSearchFixture(lib));
  QVERIFY(QDir().mkpath(dir.filePath("copies")));
  auto copy = am::backup::create(lib.toStdU16String(), dir.filePath("copies").toStdU16String());
  QVERIFY2(copy, copy ? "" : copy.error().message_id.c_str());
  auto folder = QString::fromStdString(copy->value.at("path").get<std::string>());
  MainWindow window({dir.path(), dir.filePath("config"), false, {}, {}});
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
  auto* start = window.findChild<QToolButton*>("restoreLibrary");
  QVERIFY(start && start->isEnabled());
  QTest::keyClick(start, Qt::Key_Space);
  QPointer<RestoreDialog> wizard = window.findChild<RestoreDialog*>();
  QVERIFY(wizard);
  auto* source = wizard->findChild<QLineEdit*>("restoreSource");
  auto* next = wizard->findChild<QPushButton*>("restoreNext");
  auto* pages = wizard->findChild<QStackedWidget*>("restoreSteps");
  source->setText(folder);
  QTRY_VERIFY_WITH_TIMEOUT(next->isEnabled(), 30000);
  accessible(source);
  accessible(next);
  captureBackup(window, *wizard, "restore-1-folder");
  QTest::keyClick(next, Qt::Key_Space);
  QTRY_VERIFY_WITH_TIMEOUT(next->isEnabled(), 30000);
  QCOMPARE(pages->currentIndex(), 1);
  auto* level = wizard->findChild<QComboBox*>("restoreLevel");
  QCOMPARE(level->currentIndex(), 2);
  accessible(level);
  captureBackup(window, *wizard, "restore-2-verify");
  next->click();
  QVERIFY(!wizard->findChild<QRadioButton*>("restoreSelected")->isEnabled());
  auto* target = wizard->findChild<QLineEdit*>("restoreDestination");
  target->setText(dest);
  accessible(target);
  captureBackup(window, *wizard, "restore-3-new");
  next->click();
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 3, 30000);
  QVERIFY(!QFileInfo::exists(dest));
  captureBackup(window, *wizard, "restore-4-plan");
  next->click();
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 4, 30000);
  captureBackup(window, *wizard, "restore-5-result");
  QDirIterator zips(lib + "/assets", {"*.zip"}, QDir::Files, QDirIterator::Subdirectories);
  int count = 0;
  while (zips.hasNext()) {
    auto path = zips.next();
    QVERIFY(!bytes(path).isEmpty());
    QCOMPARE(bytes(path), bytes(dest + path.mid(lib.size())));
    ++count;
  }
  QCOMPARE(count, 3);
  {
    auto db = am::db::Connection::open((dest + "/.am/userdata.sqlite").toStdU16String(), true);
    QVERIFY(db);
    auto query = db->prepare("SELECT name FROM saved_searches WHERE search_id='s1'");
    QVERIFY(query && query->step() && query->text(0));
    QCOMPARE(*query->text(0), std::string("Old"));
  }
  next->click();
  QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary() && !wizard, 30000);
  window.findChild<QAction*>("library.restore")->trigger();
  wizard = window.findChild<RestoreDialog*>();
  QVERIFY(wizard);
  next = wizard->findChild<QPushButton*>("restoreNext");
  pages = wizard->findChild<QStackedWidget*>("restoreSteps");
  wizard->findChild<QLineEdit*>("restoreSource")->setText(folder);
  QTRY_VERIFY_WITH_TIMEOUT(next->isEnabled(), 30000);
  next->click();
  QTRY_VERIFY_WITH_TIMEOUT(next->isEnabled(), 30000);
  next->click();
  wizard->findChild<QRadioButton*>("restoreSelected")->click();
  auto* assets = wizard->findChild<QTreeWidget*>("restoreAssets");
  QCOMPARE(assets->topLevelItemCount(), 3);
  for (int i = 0; i < 3; ++i) assets->topLevelItem(i)->setCheckState(0, Qt::Checked);
  wizard->findChild<QCheckBox*>("restoreUserdata")->setChecked(true);
  accessible(assets);
  captureBackup(window, *wizard, "restore-3-selected");
  next->click();
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 3, 30000);
  auto* plan = wizard->findChild<QTreeWidget*>("restorePlan");
  QCOMPARE(plan->topLevelItem(0)->text(1), "Identical");
  // Change every selected ZIP between review and apply. No replaced bytes
  // until a second, explicit approval with a policy for each conflict.
  QStringList ids;
  for (int i = 0; i < 3; ++i) {
    ids << plan->topLevelItem(i)->toolTip(0);
    QVERIFY(supportTitle(dest, ids.back()));
  }
  auto zip = [](const QString& path, const QString& id) {
    return path + "/assets/" + id.right(2) + "/" + id + ".zip";
  };
  auto saved = bytes(zip(dest, ids[0]));
  QVERIFY(!saved.isEmpty());
  next->click();
  QTRY_VERIFY_WITH_TIMEOUT(next->isEnabled() && plan->topLevelItem(0)->text(1) == "Conflict", 30000);
  QCOMPARE(bytes(zip(dest, ids[0])), saved);
  QVERIFY(wizard->findChild<QLabel*>("restoreStatus")->text().contains("changed"));
  qobject_cast<QComboBox*>(plan->itemWidget(plan->topLevelItem(0), 2))->setCurrentIndex(1);
  qobject_cast<QComboBox*>(plan->itemWidget(plan->topLevelItem(1), 2))->setCurrentIndex(2);
  QVERIFY(!next->isEnabled());
  wizard->findChild<QPushButton*>("updateRestorePlan")->click();
  auto* confirm = wizard->findChild<QCheckBox*>("confirmReplace");
  QTRY_VERIFY_WITH_TIMEOUT(confirm->isVisible() && confirm->isEnabled(), 30000);
  QVERIFY(!next->isEnabled());
  confirm->setChecked(true);
  captureBackup(window, *wizard, "restore-4-selected");
  auto* drafts = window.findChild<DraftQueue*>();
  auto session = app::CatalogSession::open(dest.toStdU16String());
  QVERIFY(session);
  auto entry = session->details(ids[0].toStdString());
  QVERIFY(entry);
  QVERIFY(drafts->add(*entry, {"meta", "set", {}, {{"field","title"},{"value","My unsaved edit"}}, {}, {}}).isEmpty());
  next->click();
  QVERIFY(wizard->findChild<QLabel*>("restoreStatus")->text().contains("Finish editing"));
  QVERIFY(drafts->changeCount(ids[0]));
  QCOMPARE(bytes(zip(dest, ids[0])), saved);
  drafts->discard(ids[0]);
  QTRY_VERIFY_WITH_TIMEOUT(!drafts->changeCount(ids[0]) && !drafts->saving(), 30000);
  const auto skipped = bytes(zip(dest, ids[2]));
  next->click();
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 4, 30000);
  QCOMPARE(bytes(zip(dest, ids[0])), bytes(zip(lib, ids[0])));
  QCOMPARE(bytes(zip(dest, ids[2])), skipped);
  QDirIterator finalZips(dest + "/assets", {"*.zip"}, QDir::Files, QDirIterator::Subdirectories);
  int after = 0;
  while (finalZips.hasNext()) { finalZips.next(); ++after; }
  QCOMPARE(after, 4);
  captureBackup(window, *wizard, "restore-5-selected");
  next->click();
  QTRY_VERIFY_WITH_TIMEOUT(!wizard, 30000);
}
