#include "window.hpp"
#include "job_center.hpp"
#include "draft_queue.hpp"
#include "am/application/catalog_session.hpp"
#include "restore_dialog.hpp"
#include "am/storage/db/sqlite.hpp"
#include <QtTest>
#include <QAccessible>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include "window_rules.hpp"
#include <QListWidget>
#include <QSemaphore>
#include <QScopeGuard>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QHeaderView>

bool storageWritable(const QString&);
bool supportTitle(const QString&, const QString&);
bool savedSearchFixture(const QString&);
QString makeCollection(const QString&, const QString&);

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
  if (page == "schedule-error") {
    auto* space = dialog.findChild<QLabel*>("backupSpace");
    QTRY_VERIFY2_WITH_TIMEOUT(space->text().contains("outside"), qPrintable(space->text()), 90000);
  }
  const auto output = qEnvironmentVariable("AM_DAMAGE_ROOT", root);
  for (auto theme : {QString("light"), QString("dark")}) {
    window.findChild<QAction*>("theme." + theme)->trigger();
    for (const auto size : {QSize(1000, 680), QSize(640, 480), QSize(1, 1)}) {
      if (size.width() == 1 && !qEnvironmentVariableIsSet("AM_T146_SHOTS")) continue;
      dialog.resize(size);
      QApplication::processEvents();
      // Resizing a splitter posts a new layout request when actions wrap.
      QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
      dialog.resize(size);
      QApplication::processEvents();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
      if (page == "multiple" && size.width() == 640) {
        auto* more = dialog.findChild<QToolButton*>("jobMore");
        QVERIFY(more);
        QTRY_VERIFY2_WITH_TIMEOUT(!more->visibleRegion().isEmpty(),
            qPrintable(QString("More y %1, available %2").arg(more->y()).arg(more->parentWidget()->height())), 90000);
      }
      const auto expected = size.expandedTo(dialog.minimumSize());
      auto image = dialog.grab();
      QCOMPARE(image.deviceIndependentSize().toSize(), expected);
      auto file = output + "/" + page + "-" + theme + "-" + QString::number(expected.width()) + "x" +
                  QString::number(expected.height()) + ".png";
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
  QDirIterator input(lib + "/assets", {"*.zip"}, QDir::Files, QDirIterator::Subdirectories);
  while (input.hasNext()) {
    input.next();
    QVERIFY(!makeCollection(lib, input.fileInfo().completeBaseName()).isEmpty());
  }
  QVERIFY(QDir().mkpath(dir.filePath("copies")));
  am::backup::BackupOptions settings;
  settings.storage.capabilities.emplace();
  settings.storage.capabilities->mode = am::repository::StorageMode::full;
  auto copy = am::backup::create(lib.toStdU16String(), dir.filePath("copies").toStdU16String(), settings);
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
  QTRY_VERIFY_WITH_TIMEOUT(wizard->findChild<QPushButton*>("verifyBackup")->isEnabled(), 30000);
  accessible(source);
  accessible(next);
  QVERIFY(!wizard->findChild<QLabel*>("restoreInfo")->text().contains(QRegularExpression("\\dT\\d")));
  captureBackup(window, *wizard, "restore-1-folder");
  QTest::keyClick(wizard->findChild<QPushButton*>("verifyBackup"), Qt::Key_Space);
  QTRY_VERIFY_WITH_TIMEOUT(next->isEnabled(), 30000);
  QCOMPARE(pages->currentIndex(), 0);
  auto* level = wizard->findChild<QComboBox*>("restoreLevel");
  QCOMPARE(level->currentData().toInt(), int(am::backup::Level::content));
  for (const auto depth : {am::backup::Level::copied, am::backup::Level::structure,
                           am::backup::Level::trial, am::backup::Level::content}) {
    level->setCurrentIndex(level->findData(int(depth)));
    QVERIFY(!next->isEnabled());
    QTest::keyClick(wizard->findChild<QPushButton*>("verifyBackup"), Qt::Key_Space);
    auto* status = wizard->findChild<QLabel*>("restoreStatus");
    QTRY_VERIFY2_WITH_TIMEOUT(next->isEnabled(), qPrintable(level->currentText() + status->text()), 90000);
  }
  source->setText(folder + "/missing");
  QVERIFY(!next->isEnabled());
  source->setText(folder);
  QTRY_VERIFY2_WITH_TIMEOUT(wizard->findChild<QPushButton*>("verifyBackup")->isEnabled(), qPrintable(source->text()), 90000);
  QTest::keyClick(wizard->findChild<QPushButton*>("verifyBackup"), Qt::Key_Space);
  QTRY_VERIFY2_WITH_TIMEOUT(next->isEnabled(), qPrintable(wizard->findChild<QLabel*>("restoreStatus")->text()), 90000);
  accessible(level);
  auto* verify = wizard->findChild<QPushButton*>("verifyBackup");
  QVERIFY(qAbs(verify->mapTo(wizard, verify->rect().center()).y() - next->mapTo(wizard, next->rect().center()).y()) <= 1);
  auto* header = wizard->findChild<QTreeWidget*>("restoreIssues")->header();
  QCOMPARE(header->sectionResizeMode(0), QHeaderView::Stretch);
  QCOMPARE(header->sectionResizeMode(1), QHeaderView::ResizeToContents);
  captureBackup(window, *wizard, "restore-2-verify");
  next->click();
  QVERIFY(!wizard->findChild<QRadioButton*>("restoreSelected")->isEnabled());
  auto* target = wizard->findChild<QLineEdit*>("restoreDestination");
  target->setText(dest);
  accessible(target);
  captureBackup(window, *wizard, "restore-3-new");
  const auto leftover = dir.filePath(".am-restore-a7f50431-b212-42bf-9534-1704fb931763");
  QVERIFY(QDir().mkpath(leftover));
  QVERIFY(QDir().mkpath(dir.filePath(".am-restore-personal")));
  next->click();
  // Checking disables the page. The healthy backup must not be called damaged.
  QVERIFY(!pages->isEnabled() && target->isVisible());
  for (auto* label : wizard->findChildren<QLabel*>())
    QVERIFY2(!label->isVisible() || !label->text().contains("Damaged"), qPrintable(label->text()));
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 2, 30000);
  QVERIFY(!QFileInfo::exists(dest));
  QVERIFY(next->isDefault());
  for (auto* b : wizard->findChildren<QPushButton*>())
    if (b->isVisible() && b != next) QVERIFY(!b->isDefault() && !b->autoDefault());
  auto* notice = wizard->findChild<QWidget*>("restoreFolderNotice");
  QVERIFY(notice && notice->isVisible() && next->isEnabled());
  auto* folders = notice->findChild<QComboBox*>();
  QVERIFY(folders);
  accessible(folders);
  QCOMPARE(folders->count(), 1);
  QVERIFY(folders->currentText().contains(QFileInfo(leftover).fileName()));
  QCOMPARE(folders->toolTip(), QDir::toNativeSeparators(leftover));
  notice->findChild<QPushButton*>("copyRestorePath")->click();
  QCOMPARE(QApplication::clipboard()->text(), QDir::toNativeSeparators(leftover));
  captureBackup(window, *wizard, "restore-4-plan");
  next->click();
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 3, 30000);
  QVERIFY(QFileInfo(leftover).isDir());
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
  QTRY_VERIFY_WITH_TIMEOUT(wizard->findChild<QPushButton*>("verifyBackup")->isEnabled(), 30000);
  QTest::keyClick(wizard->findChild<QPushButton*>("verifyBackup"), Qt::Key_Space);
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
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 2, 30000);
  auto* plan = wizard->findChild<QTreeWidget*>("restorePlan");
  QVERIFY(!wizard->findChild<QWidget*>("restoreFolderNotice")->isVisible());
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
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 3, 30000);
  QCOMPARE(bytes(zip(dest, ids[0])), bytes(zip(lib, ids[0])));
  QCOMPARE(bytes(zip(dest, ids[2])), skipped);
  QDirIterator finalZips(dest + "/assets", {"*.zip"}, QDir::Files, QDirIterator::Subdirectories);
  int after = 0;
  while (finalZips.hasNext()) { finalZips.next(); ++after; }
  QCOMPARE(after, 4);
  {
    auto db = am::db::Connection::open((dest + "/.am/userdata.sqlite").toStdU16String(), true);
    QVERIFY(db);
    auto query = db->prepare("SELECT count(DISTINCT asset_id) FROM collection_items");
    QVERIFY(query && query->step());
    QCOMPARE(query->integer(0), 4);  // Keep both added the copy to its source collection.
  }
  captureBackup(window, *wizard, "restore-5-selected");
  next->click();
  QTRY_VERIFY_WITH_TIMEOUT(!wizard, 30000);
}

void exerciseBackupOutcomes() {
  QTemporaryDir dir(root + "/outcomes-XXXXXX");
  auto lib = dir.filePath("library");
  QCOMPARE(QProcess::execute(qEnvironmentVariable("AM_CLI_EXE"), {"library", "init", lib, "--json"}), 0);
  if (!storageWritable(lib)) return;
  MainWindow window({dir.path(), dir.filePath("config"), false, {}, {}});
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
  window.openLibrary(lib);
  QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
  auto* center = window.findChild<JobCenter*>();
  auto* tree = center->findChild<QTreeWidget*>("jobTable");
  auto* updates = window.findChild<JobUpdates*>();
  QVERIFY(updates);
  const QStringList labels{"Complete", "Complete · source damage", "Incomplete", "Failed"};
  const QStringList names{"complete", "source-damage", "incomplete", "failed"};
  for (int i = 0; i < 4; ++i) {
    am::contracts::JobRecord job;
    job.job_id = "copy-" + std::to_string(i);
    job.type = "library.backup";
    job.state = i == 3 ? am::contracts::JobState::failed : am::contracts::JobState::succeeded;
    job.params_json = R"({"to":"E:/Backups/Models","scheduled":false})";
    job.started_at = job.created_at = "2026-12-25T10:00:00Z";
    job.finished_at = "2026-12-25T10:04:00Z";
    am::backup::Json result{{"assets", i == 2 ? 16 : 17}, {"path", "E:/Backups/Models/am-backup-shelf-20261225"},
                            {"completeness", i == 2 ? "partial" : "complete"}, {"exit_code", i ? 3 : 0}};
    if (i == 1) result["known_source_damage"] = {"01000000-1234-4000-8000-000000000001"};
    if (i == 2) result["failed"] = {{{"asset_id", "01000000-1234-4000-8000-000000000002"}, {"code", "io_error"}}};
    if (i == 3) job.error_json = R"({"message_id":"am.backup.target_invalid"})";
    else job.result_json = result.dump();
    emit updates->jobEvent({am::jobs::EventKind::finished, job, {}});
    center->openCenter(QString::fromStdString(job.job_id));
    auto* outcome = center->findChild<QLabel*>("backupOutcome");
    QVERIFY(outcome);
    QCOMPARE(outcome->text(), labels[i]);
    QCOMPARE(tree->currentItem()->text(1), labels[i]);
    QVERIFY(!tree->currentItem()->icon(1).isNull());
    if (i == 1 || i == 2) {
      auto* losses = center->findChild<QListWidget*>("backupLosses");
      QVERIFY(losses && losses->count() == 1);
      QVERIFY(losses->item(0)->text().contains("Unknown asset"));
      QVERIFY(losses->item(0)->toolTip().startsWith("01000000-1234"));
    }
    captureBackup(window, *center, "outcome-" + names[i]);
  }
}

void exerciseBackupPause() {
  QTemporaryDir dir(root + "/pause-XXXXXX");
  const auto lib = dir.filePath("models"), dest = dir.filePath("copies");
  QCOMPARE(QProcess::execute(qEnvironmentVariable("AM_CLI_EXE"), {"library", "init", lib, "--json"}), 0);
  if (!storageWritable(lib)) return;
  QVERIFY(QDir().mkpath(dest));
  am::backup::BackupOptions settings;
  settings.storage.capabilities.emplace();
  settings.storage.capabilities->mode = am::repository::StorageMode::full;
  QVERIFY(am::backup::set_schedule(lib.toStdU16String(), dest.toStdU16String(), "1h", settings));
  QSemaphore reached, release;
  WindowOptions options{dir.path(), dir.filePath("config"), false, {}, {}};
  options.configureBackup = [&](am::backup::CommonOptions& config) {
    config.hooks.point = [&](auto point, const auto&, auto) -> am::Result<void> {
      if (point == am::backup::Point::temporary_created) {
        reached.release();
        release.acquire();
      }
      return {};
    };
  };
  MainWindow window(options);
  auto unblock = qScopeGuard([&] { release.release(2); });
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
  window.openLibrary(lib);
  QTRY_VERIFY_WITH_TIMEOUT(reached.available(), 30000);
  auto* dock = window.findChild<QTreeWidget*>("activeJobs");
  QTRY_VERIFY_WITH_TIMEOUT(dock->topLevelItemCount() && dock->itemWidget(dock->topLevelItem(0), 2), 30000);
  bool asked = false;
  QTimer::singleShot(0, &window, [&] {
    auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
    if (!box) return;
    auto stay = qScopeGuard([&] { QTest::keyClick(box, Qt::Key_Escape); });
    asked = box->text().contains("new snapshot");
    for (QString theme : {QString("light"), QString("dark")}) {
      window.findChild<QAction*>("theme." + theme)->trigger();
      for (QSize size : {QSize(1000, 680), QSize(640, 480)}) {
        window.resize(size);
        QApplication::processEvents();
        const auto expected = size.expandedTo(window.minimumSize());
        window.resize(size);
        // Offscreen top-level dialogs have their own backing store.
        auto image = window.grab();
        auto prompt = box->grab();
        QPainter painter(&image);
        painter.drawPixmap((window.width() - box->width()) / 2, (window.height() - box->height()) / 2, prompt);
        painter.end();
        QCOMPARE(image.deviceIndependentSize().toSize(), expected);
        QVERIFY(image.save(root + "/close-backup-" + theme + "-" + QString::number(expected.width()) +
                           "x" + QString::number(expected.height()) + ".png"));
      }
    }
  });
  QTRY_VERIFY_WITH_TIMEOUT(window.isActiveWindow(), 30000);
  QTest::keyClick(&window, Qt::Key_Q, Qt::ControlModifier);
  QVERIFY(window.isVisible());
  QVERIFY(asked);
  QTimer wait;
  QObject::connect(&wait, &QTimer::timeout, &window, [&] {
    if (auto* dialog = window.findChild<JobWaitDialog*>(); dialog && dialog->isVisible()) {
      wait.stop();
      QTest::keyClick(dialog, Qt::Key_Escape);
    } else if (auto* question = window.findChild<rules::Question*>("closeJobs"); question && question->isVisible()) {
      QTest::mouseClick(question->alternative, Qt::LeftButton);
    }
  });
  wait.start();
  QVERIFY(!window.close());
  QVERIFY(!wait.isActive());
  auto* center = window.findChild<JobCenter*>();
  center->openCenter();
  auto* pause = center->findChild<QPushButton*>("jobpause");
  QVERIFY(pause && pause->isEnabled());
  auto yes = [] {
    auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
    if (box) box->primary->click();
  };
  QTimer::singleShot(0, &window, yes);
  QTest::mouseClick(pause, Qt::LeftButton);
  auto* clear = center->findChild<QPushButton*>("clearJobs");
  // A pending command blocks Cancel. Clear stays disabled for a running job.
  QTRY_VERIFY2_WITH_TIMEOUT(center->canApply("cancel"), qPrintable(center->activity() + " / " + clear->toolTip()), 90000);
  QVERIFY(!clear->isEnabled());
  QCOMPARE(clear->toolTip(), "There are no finished jobs to clear.");
  release.release();
  QTRY_VERIFY_WITH_TIMEOUT(dock->topLevelItemCount() && dock->topLevelItem(0)->text(1) == "Paused", 30000);
  center->close();
  window.findChild<QAction*>("library.backup")->trigger();
  auto* dialog = window.findChild<QDialog*>("backupDialog");
  QVERIFY(dialog->findChild<QPushButton*>("resumeBackup")->isVisible());
  auto* cancel = dialog->findChild<QPushButton*>("cancelBackup");
  QVERIFY(cancel->isEnabled());
  if (qEnvironmentVariableIsSet("AM_T146_SHOTS")) captureBackup(window, *dialog, "backup-held");
  QTimer::singleShot(0, &window, yes);
  cancel->click();
  QTRY_VERIFY_WITH_TIMEOUT(cancel->isHidden(), 30000);
  dialog->close();
  center->openCenter();
  auto* tree = center->findChild<QTreeWidget*>("jobTable");
  auto state = [&] {
    return QString("rows=%1 state=%2 active=%3").arg(tree->topLevelItemCount())
        .arg(tree->topLevelItemCount() ? tree->topLevelItem(0)->text(1) : QString(), center->activity());
  };
  QTRY_VERIFY2_WITH_TIMEOUT(!center->hasWork() && tree->topLevelItemCount() &&
                            tree->topLevelItem(0)->text(1) == "Cancelled", qPrintable(state()), 90000);
  QVERIFY(QDir(dest).entryList({"am-backup-*"}, QDir::Dirs).isEmpty());
}

void exerciseBackupFailures() {
  QTemporaryDir dir(root + "/fail-XXXXXX");
  const auto lib = dir.filePath("library"), dest = dir.filePath("copies");
  QProcess gen;
  gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out", lib, "--count", "2", "--assume-capabilities", "--json"});
  QVERIFY(gen.waitForFinished(300000));
  QCOMPARE(gen.exitCode(), 0);
  if (!storageWritable(lib)) return;
  QVERIFY(QDir().mkpath(dest));
  for (bool low : {true, false}) {
    std::atomic<bool> fault = false;
    WindowOptions options{dir.path(), dir.filePath("config"), false, {}, {}};
    options.configureBackup = [&](am::backup::CommonOptions& config) {
      if (low) config.hooks.available_space = [&](const auto&) { fault = true; return 0u; };
      else config.hooks.point = [&](auto point, const auto&, auto) -> am::Result<void> {
        if (point != am::backup::Point::zip_block) return {};
        fault = true;
        return am::Error::make(am::Errc::io_error, "Disconnected").id("am.backup.io_error");
      };
    };
    MainWindow window(options);
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
    window.findChild<QAction*>("library.backup")->trigger();
    auto* dialog = window.findChild<QDialog*>("backupDialog");
    dialog->findChild<QLineEdit*>("backupFolder")->setText(dest);
    auto* start = dialog->findChild<QPushButton*>("backupNow");
    QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), 30000);
    QCOMPARE(dialog->findChild<QLabel*>("backupSpace")->text().contains("Low space"), low);
    if (low && qEnvironmentVariableIsSet("AM_T146_SHOTS")) captureBackup(window, *dialog, "backup-low");
    start->click();
    auto* tree = window.findChild<QTreeWidget*>("jobTable");
    const auto expected = low ? QString("Waiting for resources") : QString("Failed");
    QTRY_VERIFY_WITH_TIMEOUT(fault.load() && tree->topLevelItemCount() == (low ? 1 : 2) &&
                              tree->currentItem() && tree->currentItem()->text(1) == expected, 30000);
    if (low) {
      // A space shortage waits for resources. Cancel before the executor's retry.
      auto* cancel = window.findChild<QPushButton*>("jobcancel");
      QVERIFY(cancel && cancel->isEnabled());
      QTimer::singleShot(0, &window, [] {
        auto* question = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
        if (question) question->primary->click();
      });
      QTest::mouseClick(cancel, Qt::LeftButton);
      QTRY_VERIFY_WITH_TIMEOUT(tree->currentItem() && tree->currentItem()->text(1) == "Cancelled", 30000);
    }
    QVERIFY(QDir(dest).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
  }
}

void exerciseRestoreSafety() {
  QTemporaryDir dir(root + "/safety-XXXXXX");
  const auto lib = dir.filePath("source"), other = dir.filePath("other"), target = dir.filePath("target");
  QProcess gen;
  gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out", lib, "--count", "2", "--assume-capabilities", "--json"});
  QVERIFY(gen.waitForFinished(300000));
  QCOMPARE(gen.exitCode(), 0);
  if (!storageWritable(lib)) return;
  QCOMPARE(QProcess::execute(qEnvironmentVariable("AM_CLI_EXE"), {"library", "init", other, "--json"}), 0);
  if (!storageWritable(other)) return;
  QDirIterator zips(lib + "/assets", {"*.zip"}, QDir::Files, QDirIterator::Subdirectories);
  QVERIFY(zips.hasNext());
  QFile broken(zips.next());
  QVERIFY(broken.open(QIODevice::WriteOnly));
  QCOMPARE(broken.write("broken"), 6);
  broken.close();
  QVERIFY(QDir().mkpath(dir.filePath("copies")));
  am::backup::BackupOptions settings;
  settings.storage.capabilities.emplace();
  settings.storage.capabilities->mode = am::repository::StorageMode::full;
  auto copy = am::backup::create(lib.toStdU16String(), dir.filePath("copies").toStdU16String(), settings);
  QVERIFY(copy && copy->status == am::backup::Status::partial);
  auto folder = QString::fromStdString(copy->value.at("path").get<std::string>());
  QSemaphore reached;
  auto awaitStop = [&](std::stop_token token) {
    QSemaphore done;
    std::stop_callback callback(token, [&] { done.release(); });
    reached.release();
    done.acquire();
  };
  bool interruptRead = false;
  WindowOptions options{dir.path(), dir.filePath("config"), false, {}, {}};
  options.configureBackup = [&](am::backup::CommonOptions& common) {
    if (!common.stop.stop_possible()) return;
    if (interruptRead) {
      common.hooks.on_open = [&, stop = common.stop](const auto& path, bool) {
        if (path.filename() == "backup-manifest.json") awaitStop(stop);
      };
    }
    common.hooks.point = [&, stop = common.stop](auto p, const auto&, auto) -> am::Result<void> {
      if (p == am::backup::Point::restore_before_publish) awaitStop(stop);
      return {};
    };
  };
  MainWindow window(options);
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
  window.openLibrary(other);
  QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
  window.findChild<QAction*>("library.restore")->trigger();
  QPointer<RestoreDialog> wizard = window.findChild<RestoreDialog*>();
  auto* next = wizard->findChild<QPushButton*>("restoreNext");
  auto* pages = wizard->findChild<QStackedWidget*>("restoreSteps");
  auto* source = wizard->findChild<QLineEdit*>("restoreSource");
  auto* cancel = wizard->findChild<QPushButton*>("restoreCancel");
  auto* status = wizard->findChild<QLabel*>("restoreStatus");
  auto cancelRead = [&](int step) {
    QTRY_VERIFY_WITH_TIMEOUT(reached.available(), 30000);
    reached.acquire();
    interruptRead = false;
    cancel->click();
    QTRY_VERIFY_WITH_TIMEOUT(cancel->isEnabled() && status->text() == "Cancelled", 30000);
    QCOMPARE(pages->currentIndex(), step);
    QVERIFY(!QFileInfo::exists(target));
  };
  interruptRead = true;
  source->setText(folder);
  cancelRead(0);
  QTest::keyClick(source, Qt::Key_Return);
  QTRY_VERIFY_WITH_TIMEOUT(wizard->findChild<QPushButton*>("verifyBackup")->isEnabled(), 30000);
  interruptRead = true;
  QTest::keyClick(wizard->findChild<QPushButton*>("verifyBackup"), Qt::Key_Space);
  cancelRead(0);
  wizard->findChild<QPushButton*>("verifyBackup")->click();
  QTRY_VERIFY_WITH_TIMEOUT(next->isEnabled(), 30000);
  QCOMPARE(wizard->findChild<QTreeWidget*>("restoreIssues")->topLevelItemCount(), 1);
  next->click();
  wizard->findChild<QLineEdit*>("restoreDestination")->setText(target);
  interruptRead = true;
  next->click();
  cancelRead(1);
  next->click();
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 2, 30000);
  auto* partial = wizard->findChild<QCheckBox*>("allowPartial");
  auto* foreign = wizard->findChild<QCheckBox*>("confirmForeign");
  QVERIFY(foreign->isHidden() && partial->isVisible() && !next->isEnabled());
  auto* back = wizard->findChild<QPushButton*>("restoreBack");
  back->click();
  wizard->findChild<QRadioButton*>("restoreSelected")->click();
  auto* assets = wizard->findChild<QTreeWidget*>("restoreAssets");
  QCOMPARE(assets->topLevelItemCount(), 1);
  assets->topLevelItem(0)->setCheckState(0, Qt::Checked);
  next->click();
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 2, 30000);
  QVERIFY(foreign->isVisible() && partial->isHidden() && !next->isEnabled());
  foreign->click();
  QVERIFY(next->isEnabled());
  back->click();
  wizard->findChild<QRadioButton*>("restoreNew")->click();
  next->click();
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 2, 30000);
  QVERIFY(foreign->isHidden() && !next->isEnabled());
  partial->click();
  QVERIFY(next->isEnabled());
  next->click();
  QTRY_VERIFY_WITH_TIMEOUT(reached.available(), 30000);
  auto respond = [&](const QString& choice) {
    QTimer::singleShot(0, wizard, [choice] {
      auto* question = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      if (!question) return;
      for (auto* button : question->choices->buttons())
        if (button->text().remove('&') == choice) { button->click(); return; }
      question->reject();
    });
    wizard->close();
  };
  respond("Stay");
  QVERIFY(wizard && wizard->isVisible() && !QFileInfo::exists(target));
  respond("Stop and Close");
  QTRY_VERIFY_WITH_TIMEOUT(!wizard, 30000);
  QVERIFY(!QFileInfo::exists(target));
  QVERIFY(QDir(dir.path()).entryList({".am-restore-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
  QDirIterator copied(folder + "/library/assets", {"*.zip"}, QDir::Files, QDirIterator::Subdirectories);
  QVERIFY(copied.hasNext());
  QFile zip(copied.next());
  QVERIFY(zip.open(QIODevice::Append));
  QCOMPARE(zip.write("extra"), 5);
  zip.close();
  window.findChild<QAction*>("library.restore")->trigger();
  wizard = window.findChild<RestoreDialog*>();
  next = wizard->findChild<QPushButton*>("restoreNext");
  wizard->findChild<QLineEdit*>("restoreSource")->setText(folder);
  QTRY_VERIFY_WITH_TIMEOUT(wizard->findChild<QPushButton*>("verifyBackup")->isEnabled(), 30000);
  QTest::keyClick(wizard->findChild<QPushButton*>("verifyBackup"), Qt::Key_Space);
  auto* issues = wizard->findChild<QTreeWidget*>("restoreIssues");
  QTRY_COMPARE_WITH_TIMEOUT(issues->topLevelItemCount(), 2, 30000);
  QVERIFY(!next->isEnabled());
}

void exerciseRestoreEmpty() {
  QTemporaryDir dir(root + "/empty-XXXXXX");
  const auto lib = dir.filePath("source"), target = dir.filePath("target");
  QCOMPARE(QProcess::execute(qEnvironmentVariable("AM_CLI_EXE"), {"library", "init", lib, "--json"}), 0);
  if (!storageWritable(lib)) return;
  QVERIFY(QDir().mkpath(dir.filePath("copies")));
  am::backup::BackupOptions settings;
  settings.storage.capabilities.emplace();
  settings.storage.capabilities->mode = am::repository::StorageMode::full;
  auto copy = am::backup::create(lib.toStdU16String(), dir.filePath("copies").toStdU16String(), settings);
  QVERIFY(copy);
  MainWindow window({dir.path(), dir.filePath("config"), false, {}, {}});
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
  window.findChild<QAction*>("library.restore")->trigger();
  auto* wizard = window.findChild<RestoreDialog*>();
  QVERIFY(wizard);
  auto* next = wizard->findChild<QPushButton*>("restoreNext");
  auto* pages = wizard->findChild<QStackedWidget*>("restoreSteps");
  wizard->findChild<QLineEdit*>("restoreSource")->setText(QString::fromStdString(copy->value.at("path").get<std::string>()));
  QTRY_VERIFY_WITH_TIMEOUT(wizard->findChild<QPushButton*>("verifyBackup")->isEnabled(), 30000);
  QTest::keyClick(wizard->findChild<QPushButton*>("verifyBackup"), Qt::Key_Space);
  QTRY_VERIFY_WITH_TIMEOUT(pages->currentIndex() == 0 && next->isEnabled(), 30000);
  next->click();
  wizard->findChild<QLineEdit*>("restoreDestination")->setText(target);
  next->click();
  QTRY_VERIFY_WITH_TIMEOUT(pages->currentIndex() == 2 && next->isEnabled(), 30000);
  next->click();
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 3, 30000);
  QVERIFY(QFileInfo::exists(target + "/.am/userdata.sqlite"));
  const auto folder = QString::fromStdString(copy->value.at("path").get<std::string>());
  QVERIFY(wizard->findChild<QLabel*>("restoreInfo")->text().contains("Unnamed library"));
  wizard->close();
  QTRY_VERIFY(!window.findChild<RestoreDialog*>());
  for (const auto* file : {"/library/am-library.toml", "/backup-manifest.json"}) {
    QFile damaged(folder + file);
    QVERIFY(damaged.open(QIODevice::WriteOnly | QIODevice::Truncate));
    damaged.write("broken");
    damaged.close();
    window.findChild<QAction*>("library.restore")->trigger();
    wizard = window.findChild<RestoreDialog*>();
    auto* advance = wizard->findChild<QPushButton*>("restoreNext");
    wizard->findChild<QLineEdit*>("restoreSource")->setText(folder);
    if (QString(file).contains("toml")) {
      QTRY_VERIFY_WITH_TIMEOUT(wizard->findChild<QPushButton*>("verifyBackup")->isEnabled(), 30000);
      QVERIFY(wizard->findChild<QLabel*>("restoreInfo")->text().contains("Library name unavailable"));
      QTest::keyClick(wizard->findChild<QPushButton*>("verifyBackup"), Qt::Key_Space);
      QTRY_VERIFY_WITH_TIMEOUT(advance->isEnabled(), 30000);
      QVERIFY(!wizard->findChild<QRadioButton*>("restoreNew")->isEnabled());
    } else {
      auto* status = wizard->findChild<QLabel*>("restoreStatus");
      QTRY_VERIFY_WITH_TIMEOUT(!status->text().isEmpty() && status->text() != "Reading backup…", 30000);
      QVERIFY(!advance->isEnabled());
    }
    wizard->close();
    QTRY_VERIFY(!window.findChild<RestoreDialog*>());
  }
}
void exerciseRestoreLosses() {
  QTemporaryDir dir(qEnvironmentVariable("AM_DAMAGE_ROOT") + "/losses-XXXXXX");
  QVERIFY(dir.isValid());
  const auto lib = dir.filePath("shelf"), target = dir.filePath("Recovered");
  QProcess gen;
  gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out", lib, "--count", "6", "--assume-capabilities", "--json"});
  QVERIFY(gen.waitForFinished(300000));
  QCOMPARE(gen.exitCode(), 0);
  if (!storageWritable(lib)) return;
  QVERIFY(savedSearchFixture(lib));
  QVERIFY(QDir().mkpath(dir.filePath("copies")));
  am::backup::BackupOptions settings;
  settings.storage.capabilities.emplace();
  settings.storage.capabilities->mode = am::repository::StorageMode::full;
  auto made = am::backup::create(lib.toStdU16String(), dir.filePath("copies").toStdU16String(), settings);
  QVERIFY(made);
  auto folder = QString::fromStdString(made->value.at("path").get<std::string>());
  auto manifest = am::backup::Json::parse(bytes(folder + "/backup-manifest.json").toStdString());
  auto file = [&](int index) { return folder + "/" + QString::fromStdString(manifest["assets"][index]["path"].get<std::string>()); };
  const auto missing = QFileInfo(file(0)).completeBaseName();
  QVERIFY(QFile::remove(file(0)));
  QVERIFY(QFile::resize(file(1), 23));
  auto flip = [](const QString& path) {
    QFile asset(path);
    QVERIFY(asset.open(QIODevice::ReadWrite));
    const auto offset = asset.size() / 2;
    QVERIFY(asset.seek(offset));
    char value;
    QVERIFY(asset.getChar(&value));
    QVERIFY(asset.seek(offset));
    QVERIFY(asset.putChar(value ^ 1));
  };
  flip(file(2));
  QVERIFY(QFile::resize(folder + "/library/.am/userdata.sqlite", 6));
  MainWindow window({dir.path(), dir.filePath("config"), false, {}, {}});
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
  window.openLibrary(lib);
  QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
  window.findChild<QAction*>("library.restore")->trigger();
  auto* wizard = window.findChild<RestoreDialog*>();
  QVERIFY(wizard);
  auto* next = wizard->findChild<QPushButton*>("restoreNext");
  auto* pages = wizard->findChild<QStackedWidget*>("restoreSteps");
  auto* status = wizard->findChild<QLabel*>("restoreStatus");
  wizard->findChild<QLineEdit*>("restoreSource")->setText(folder);
  QTRY_VERIFY_WITH_TIMEOUT(wizard->findChild<QPushButton*>("verifyBackup")->isEnabled(), 30000);
  QTest::keyClick(wizard->findChild<QPushButton*>("verifyBackup"), Qt::Key_Space);
  QTRY_VERIFY_WITH_TIMEOUT(next->isEnabled(), 30000);
  QCOMPARE(status->text(), "3 of 6 assets can be restored");
  auto* issues = wizard->findChild<QTreeWidget*>("restoreIssues");
  QCOMPARE(issues->topLevelItemCount(), 4);
  QCOMPARE(issues->topLevelItem(0)->text(1), "File missing");
  QVERIFY(issues->topLevelItem(0)->text(0) != missing);
  accessible(issues);
  captureBackup(window, *wizard, "losses-1-check");
  next->click();
  QTest::keyClick(wizard->findChild<QPushButton*>("showDamaged"), Qt::Key_Space);
  QVERIFY(wizard->findChild<QTreeWidget*>("restoreDamage")->isVisible());
  wizard->findChild<QRadioButton*>("restoreSelected")->click();
  auto* all = wizard->findChild<QPushButton*>("restoreSelectAll");
  accessible(all);
  QTest::keyClick(all, Qt::Key_Space);
  auto* assets = wizard->findChild<QTreeWidget*>("restoreAssets");
  QCOMPARE(assets->topLevelItemCount(), 6);
  for (int i = 0; i < 6; ++i) {
    auto* row = assets->topLevelItem(i);
    QCOMPARE(row->flags().testFlag(Qt::ItemIsUserCheckable), i >= 3);
    QCOMPARE(row->checkState(0) == Qt::Checked, i >= 3);
  }
  QVERIFY(!wizard->findChild<QCheckBox*>("restoreUserdata")->isEnabled());
  captureBackup(window, *wizard, "losses-2-selection");
  wizard->findChild<QRadioButton*>("restoreNew")->click();
  wizard->findChild<QLineEdit*>("restoreDestination")->setText(target);
  next->click();
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 2, 30000);
  auto* skip = wizard->findChild<QCheckBox*>("skipDamaged");
  auto* without = wizard->findChild<QCheckBox*>("withoutUserdata");
  accessible(skip);
  accessible(without);
  QVERIFY(skip->isVisible() && without->isVisible());
  QTest::keyClick(skip, Qt::Key_Space);
  QVERIFY(!next->isEnabled());
  QTest::keyClick(without, Qt::Key_Space);
  QVERIFY(next->isEnabled());
  captureBackup(window, *wizard, "losses-3-plan");
  // Shallow checks can miss a same-size change. The content plan must
  // rediscover it, even when the user starts at Copied or Structure.
  for (int depth : {0, 1}) {
    auto* back = wizard->findChild<QPushButton*>("restoreBack");
    back->click();
    back->click();
    QCOMPARE(pages->currentIndex(), 0);
    auto* level = wizard->findChild<QComboBox*>("restoreLevel");
    level->setCurrentIndex(level->findData(depth));
    wizard->findChild<QPushButton*>("verifyBackup")->click();
    QTRY_VERIFY_WITH_TIMEOUT(next->isEnabled(), 30000);
    if (!depth) QCOMPARE(status->text(), "4 of 6 assets can be restored");
    next->click();
    next->click();
    QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 2, 30000);
    auto* plan = wizard->findChild<QTreeWidget*>("restorePlan");
    QCOMPARE(plan->topLevelItem(2)->text(1), "SHA-256 mismatch");
    QVERIFY(!skip->isChecked() && !without->isChecked() && !next->isEnabled());
    skip->click();
    without->click();
  }
  flip(file(3));
  next->click();
  QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("changed"), 30000);
  QVERIFY(!next->isEnabled() && !skip->isChecked() && !without->isChecked());
  QVERIFY(!QFileInfo::exists(target));
  without->click();
  QVERIFY(!next->isEnabled());
  skip->click();
  next->click();
  QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), 3, 30000);
  QVERIFY(wizard->findChild<QLabel*>("restoreReceipt")->text().startsWith("Restore incomplete"));
  auto* copy = wizard->findChild<QPushButton*>("copyRestoreLosses");
  accessible(copy);
  QTest::keyClick(copy, Qt::Key_Space);
  const auto list = QApplication::clipboard()->text();
  QVERIFY(list.contains(missing) && list.contains("User data") && list.contains("SHA-256 mismatch"));
  captureBackup(window, *wizard, "losses-4-result");
}
