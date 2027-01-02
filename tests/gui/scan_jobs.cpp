#include "import_dialog.hpp"
#include "../unit/zip_builder.hpp"
#include "job_center.hpp"
#include "palette.hpp"
#include "restore_dialog.hpp"
#include "window.hpp"
#include "window_rules.hpp"
#include "am/storage/library/library.hpp"
#include <QtTest>
#include <QAccessible>
#include <QAction>
#include <QCheckBox>
#include <QDockWidget>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QSemaphore>
#include <QTableView>
#include <QTreeWidget>

bool storageWritable(const QString&);
namespace {
constexpr int timeout = 90000;
const auto root = qEnvironmentVariable("AM_IMPORT_ROOT");
void put(const QString& path) {
  QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write(QByteArray(256 * 1024, 'a')), 256 * 1024);
}
void open(MainWindow& w, const QString& lib) {
  w.show();
  QTRY_VERIFY2_WITH_TIMEOUT(w.ready(), "Waiting for the start page", timeout);
  w.openLibrary(lib);
  QTRY_VERIFY2_WITH_TIMEOUT(w.hasLibrary(), qPrintable(w.windowTitle()), timeout);
  w.findChild<QAction*>("view.pending")->trigger();
  w.findChild<QAction*>("file.import")->trigger();
}
void press(QPushButton* b) {
  QVERIFY(b);
  QTRY_VERIFY2_WITH_TIMEOUT(b->isVisible() && b->isEnabled(), qPrintable(b->objectName() + b->toolTip()), timeout);
  b->window()->activateWindow();
  b->setFocus();
  QTRY_VERIFY2_WITH_TIMEOUT(b->hasFocus(), qPrintable(b->objectName()), timeout);
  QTest::keyClick(b, Qt::Key_Space);
}
void capture(QWidget* widget, QString name) {
  if (!qEnvironmentVariableIsSet("AM_SCAN_SHOTS")) return;
  QApplication::processEvents();
  QVERIFY(widget->grab().save(qEnvironmentVariable("AM_SCAN_SHOTS") + "/" + name + ".png"));
}
}  // namespace

void exerciseScanJobs() {
  QTemporaryDir dir(root + "/scan-XXXXXX");
  const auto lib = dir.filePath("library");
  QVERIFY(am::library::Library::init(lib.toStdU16String()));
  const auto source = dir.filePath("Folder A/part.obj");
  put(source);
  QSemaphore paused, resume;
  WindowOptions options{dir.path(), dir.filePath("config"), true, {}, {}};
  options.configureImport = [&](auto& r) {
    r.on_progress = [&, observe = r.on_progress, stop = r.stop](const auto& p) {
      observe(p);
      if (p.stage != am::import::ScanStage::hashes || p.hashed_bytes != 65536) return;
      paused.release();
      std::stop_callback release(stop, [&] { resume.release(); });
      resume.acquire();
    };
  };
  MainWindow window(options);
  open(window, lib);
  auto* dialog = window.findChild<ImportDialog*>();
  QVERIFY(dialog);
  auto* jobs = window.findChild<JobCenter*>();
  auto* dock = window.findChild<QDockWidget*>("jobs");
  auto* row = dock->findChild<QWidget*>("importScanRow");
  auto* center = jobs->findChild<QWidget*>("importScanRow");
  auto* detail = row->findChild<QLabel*>("scanDetail");
  auto* title = row->findChild<QLabel*>("scanHeading");
  auto* scan = dialog->findChild<QPushButton*>("importScan");
  auto* empty = dock->findChild<QLabel*>("noActiveJobs");
  auto state = [&] { return title->text() + " " + detail->text() + " " + jobs->activity(); };
  dialog->addSources({dir.filePath("gone")});
  press(scan);
  QTRY_VERIFY2_WITH_TIMEOUT(row->isVisible() && title->text() == "Import scan failed", qPrintable(state()), timeout);
  QCOMPARE(detail->text(), dialog->findChild<QLabel*>("importNotice")->text());
  dialog->hide();
  press(row->findChild<QPushButton*>("showImportScan"));
  QVERIFY(dialog->isVisible());
  dialog->findChild<QListWidget*>("importSources")->clear();
  QVERIFY(!row->isVisible());
  dialog->addSources({source});
  dialog->findChild<QCheckBox*>("importHashes")->setChecked(true);
  for (int pass = 0; pass < 3; ++pass) {
    press(scan);
    dialog->hide();
    QTRY_VERIFY2_WITH_TIMEOUT(paused.available() && detail->text().contains("25%"), qPrintable(state()), timeout);
    paused.acquire();
    QVERIFY(row->isVisible() && !empty->isVisible() && !jobs->hasWork() && jobs->drained());
    QCOMPARE(jobs->activityPercent(), -1);
    QCOMPARE(title->text(), "Preparing import");
    QVERIFY(!row->toolTip().isEmpty());
    QCOMPARE(row->findChild<QProgressBar*>()->value(), 25);
    QCOMPARE(dialog->findChild<QProgressBar*>("scanProgress")->value(), 25);
    jobs->openCenter();
    auto* table = jobs->findChild<QTreeWidget*>("jobTable");
    QCOMPARE(table->topLevelItemCount(), 0);
    for (int filter : {4, 2, 3, 1, 0}) {
      jobs->findChild<QAbstractButton*>("jobFilter" + QString::number(filter))->click();
      QCOMPARE(center->isVisible(), filter <= 1);
    }
    auto* show = center->findChild<QPushButton*>("showImportScan");
    auto* stop = center->findChild<QPushButton*>("stopImportScan");
    QVERIFY(!QAccessible::queryAccessibleInterface(stop)->text(QAccessible::Name).isEmpty());
    jobs->activateWindow();
    show->setFocus();
    QTRY_VERIFY2_WITH_TIMEOUT(show->hasFocus(), qPrintable(state()), timeout);
    QTest::keyClick(show, Qt::Key_Tab);
    QVERIFY(stop->hasFocus());
    QTest::keyClick(stop, Qt::Key_Tab);
    QVERIFY(table->hasFocus());
    if (!pass) {
      capture(jobs, "scanning");
      capture(dock, "panel");
    }
    if (pass == 2) break;
    press(pass ? row->findChild<QPushButton*>("stopImportScan") : stop);
    QCOMPARE(detail->text(), "Stopping…");
    QTRY_VERIFY2_WITH_TIMEOUT(!row->isVisible() && empty->isVisible(), qPrintable(state()), timeout);
    QVERIFY(dialog->findChild<QLabel*>("importNotice")->text().contains("cancelled"));
    dialog->addSources({source});  // Already listed: the old notice goes, the list stays.
    QVERIFY(dialog->findChild<QLabel*>("importNotice")->text().isEmpty());
    window.findChild<QAction*>("file.import")->trigger();
  }
  resume.release();
  QTRY_VERIFY2_WITH_TIMEOUT(title->text() == "Import plan is ready", qPrintable(state()), timeout);
  press(center->findChild<QPushButton*>("showImportScan"));
  QVERIFY(dialog->isVisible());
  QVERIFY(!dialog->findChild<QPushButton*>("runImport")->isEnabled());
  auto* next = dialog->findChild<QPushButton*>("newScan");
  auto replace = [&] {
    next->setFocus();
    QTRY_VERIFY2_WITH_TIMEOUT(next->hasFocus(), qPrintable(state()), timeout);
    QTimer accept;
    QObject::connect(&accept, &QTimer::timeout, [&] {
      auto* ask = QApplication::activeModalWidget();
      if (!ask || ask->objectName() != "discardImport") return;
      accept.stop();
      auto* action = ask->findChild<QPushButton*>("questionAction");
      QVERIFY(action && action->isEnabled());
      action->setFocus();
      QTest::keyClick(action, Qt::Key_Space);
    });
    accept.start(10);
    QTest::keyClick(next, Qt::Key_Space);
  };
  replace();
  QVERIFY(!row->isVisible());
  const auto blank = dir.filePath("Empty");
  QVERIFY(QDir().mkpath(blank));
  dialog->addSources({blank});
  press(scan);
  dialog->hide();
  QTRY_VERIFY2_WITH_TIMEOUT(row->isVisible() && detail->text() == "Nothing to import", qPrintable(state()), timeout);
  press(row->findChild<QPushButton*>("showImportScan"));
  QTRY_VERIFY2_WITH_TIMEOUT(dialog->isVisible() && !row->isVisible(), qPrintable(state()), timeout);
  replace();
  const auto other = dir.filePath("second");
  QVERIFY(am::library::Library::init(other.toStdU16String()));
  dialog->addSources({source});
  press(scan);
  QTRY_VERIFY2_WITH_TIMEOUT(paused.available(), qPrintable(state()), timeout);
  window.openLibrary(other);
  QTRY_VERIFY2_WITH_TIMEOUT(window.hasLibrary() && !window.findChild<ImportDialog*>() && !row->isVisible(),
                            qPrintable(state()), timeout);
}

void exerciseScanHandoff() {
  QTemporaryDir dir(root + "/handoff-XXXXXX");
  const auto lib = dir.filePath("library");
  QVERIFY(am::library::Library::init(lib.toStdU16String()));
  if (!storageWritable(lib)) return;
  const auto folder = dir.filePath("Folder A");
  put(folder + "/part.obj");
  put(folder + "/other.stl");
  const auto single = dir.filePath("single.obj");
  put(single);
  const auto archive = dir.filePath("pack.zip");
  zip_test::Entry mesh;
  mesh.name = "mesh.stl";
  mesh.data = "solid specimen";
  const auto bytes = zip_test::build({mesh}).bytes;
  QFile pack(archive);
  QVERIFY(pack.open(QIODevice::WriteOnly));
  QCOMPARE(pack.write(reinterpret_cast<const char*>(bytes.data()), qint64(bytes.size())), qint64(bytes.size()));
  pack.close();
  const auto volumes = dir.filePath("Set B");
  QVERIFY(QDir().mkpath(volumes));
  const QDir parts(QString(AM_ARCHIVE_FIXTURES) + "/7z-split");
  for (const auto& part : parts.entryList(QDir::Files))
    QVERIFY(QFile::copy(parts.filePath(part), volumes + "/" + part));
  QString library;
  {
    auto catalog = am::catalog::Catalog::open(lib.toStdU16String());
    QVERIFY(catalog);
    library = QString::fromStdString(catalog->library().config().library_id);
  }
  QSemaphore entered, release;
  WindowOptions options{dir.path(), dir.filePath("config"), false, {}, {}};
  options.beforeImport = [&](std::stop_token token) {
    entered.release();
    std::stop_callback unblock(token, [&] { release.release(); });
    release.acquire();
  };
  MainWindow window(options);
  auto unlock = qScopeGuard([&] { release.release(4); });
  open(window, lib);
  auto* dialog = window.findChild<ImportDialog*>();
  QVERIFY(dialog);
  auto* jobs = window.findChild<JobCenter*>();
  auto* dock = window.findChild<QDockWidget*>("jobs");
  auto* row = dock->findChild<QWidget*>("importScanRow");
  auto* list = dock->findChild<QTreeWidget*>("activeJobs");
  auto* empty = dock->findChild<QLabel*>("noActiveJobs");
  auto* run = dialog->findChild<QPushButton*>("runImport");
  auto state = [&] { return jobs->activity() + " " + dialog->findChild<QLabel*>("importNotice")->text()
      + " " + row->findChild<QLabel*>("scanDetail")->text() + " " + run->toolTip(); };
  dialog->addSources({folder, volumes, single, archive});
  press(dialog->findChild<QPushButton*>("importScan"));
  QTRY_VERIFY2_WITH_TIMEOUT(run->isVisible() && run->isEnabled(), qPrintable(state()), timeout);
  QCOMPARE(row->findChild<QLabel*>("scanDetail")->text(), "4 assets remaining · 0 questions");
  QVERIFY(!jobs->hasWork());
  auto before = readJobs(lib.toStdU16String(), library, false, {});
  QVERIFY(before && (*before)->entries.isEmpty());
  bool gap = false;
  QTimer observer;
  QObject::connect(&observer, &QTimer::timeout, [&] { gap |= empty->isVisible(); });
  observer.start(1);
  press(run);
  QTRY_VERIFY2_WITH_TIMEOUT(entered.available() && list->topLevelItemCount() && !row->isVisible(), qPrintable(state()), timeout);
  observer.stop();
  QVERIFY(!gap);
  jobs->openCenter();
  auto* table = jobs->findChild<QTreeWidget*>("jobTable");
  auto child = [&](const QString& name) {
    return table->findItems(QString("Import “%1”").arg(name), Qt::MatchExactly | Qt::MatchRecursive).value(0);
  };
  QMap<QString, QString> keys;
  for (const auto* name : {"Folder A", "set.7z", "single.obj", "pack.zip"}) {
    QTRY_VERIFY2_WITH_TIMEOUT(child(name), qPrintable(state() + " waiting for " + name), timeout);
    keys.insert(name, child(name)->data(0, Qt::UserRole).toString());
  }
  QString renamed;
  auto observeNames = [&] {
    for (auto it = keys.cbegin(); it != keys.cend(); ++it)
      if (!child(it.key()) || child(it.key())->data(0, Qt::UserRole).toString() != it.value()) renamed = it.key();
  };
  QTimer namesTimer;
  QObject::connect(&namesTimer, &QTimer::timeout, observeNames);
  namesTimer.start(10);
  release.release(4);
  QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork(), qPrintable(state()), timeout);
  namesTimer.stop();
  QVERIFY2(renamed.isEmpty(), qPrintable(renamed));
  jobs->findChild<QAbstractButton*>("jobFilter4")->click();
  for (auto it = keys.cbegin(); it != keys.cend(); ++it) {
    QVERIFY2(child(it.key()), qPrintable(it.key()));
    QCOMPARE(child(it.key())->data(0, Qt::UserRole).toString(), it.value());
    QCOMPARE(child(it.key())->text(1), "Succeeded");
  }
  auto reopened = readJobs(lib.toStdU16String(), library, false, {});
  QVERIFY(reopened && (*reopened)->namesPending);
  auto polled = readJobs(lib.toStdU16String(), library, false, (*reopened)->sources);
  QVERIFY(polled);
  for (auto it = keys.cbegin(); it != keys.cend(); ++it)
    QCOMPARE((*polled)->entries.value(it.value()).title, it.key());
  const auto record = (*polled)->entries.value(keys.value("Folder A"));
  const auto plan = record.params["plan_path"].toString();
  QVERIFY(QFileInfo(plan).absoluteFilePath().startsWith(dir.path() + "/"));
  QVERIFY(QFile::remove(plan));
  reopened = readJobs(lib.toStdU16String(), library, false, {});
  QVERIFY(reopened);
  polled = readJobs(lib.toStdU16String(), library, false, (*reopened)->sources);
  QVERIFY(polled);
  for (auto it = keys.cbegin(); it != keys.cend(); ++it) {
    const auto rowAfter = (*polled)->entries.value(it.value());
    const auto asset = rowAfter.result["asset_id"].toString();
    QVERIFY(!(*polled)->assets.titles.value(asset).isEmpty());
    QCOMPARE(rowAfter.title, (*polled)->assets.titles.value(asset));
    QCOMPARE((*polled)->assets.originals.contains(asset), it.key() == "pack.zip" || it.key() == "single.obj");
  }
}

void exerciseScanColors() {
  QTemporaryDir dir(root + "/colors-XXXXXX");
  QSemaphore gate;
  std::atomic_bool first = true, held = false;
  WindowOptions options{dir.path(), dir.filePath("config"), false, {}, {}};
  options.beforeInspect = [&] {
    if (first.exchange(false)) return;
    held = true;
    gate.acquire();
    gate.release();
  };
  const auto lib = dir.filePath("library");
  QVERIFY(am::library::Library::init(lib.toStdU16String()));
  MainWindow window(options);
  auto unlock = qScopeGuard([&] { gate.release(); });
  open(window, lib);
  QTRY_VERIFY2_WITH_TIMEOUT(held, qPrintable(window.windowTitle()), timeout);
  QApplication::processEvents();
  auto* jobs = window.findChild<JobCenter*>();
  auto* dock = window.findChild<QDockWidget*>("jobs");
  jobs->openCenter();
  RestoreDialog restore(&window);
  auto* table = jobs->findChild<QTreeWidget*>("jobTable");
  Snapshot data;
  data.jobs = std::make_shared<JobSnapshot>();
  for (int percent : {0, 1, 50, 100}) {
    am::contracts::JobRecord job;
    job.type = "library.verify";
    job.params_json = "{}";
    job.job_id = std::to_string(percent);
    job.state = am::contracts::JobState::running;
    job.progress = {static_cast<std::uint64_t>(percent), 100, "files", ""};
    const auto key = QString::number(percent);
    data.jobs->order << key;
    data.jobs->entries.insert(key, describeJob(job));
  }
  jobs->apply(data, true);
  QCOMPARE(table->topLevelItemCount(), 4);
  const auto blue = QColor(10, 35, 85);
  for (const QString theme : {"dark", "light"}) {
    window.findChild<QAction*>("theme." + theme)->trigger();
    auto palette = QApplication::palette();
    // Preserve resolved application roles when injecting a platform tint.
    for (auto role : {QPalette::Base, QPalette::Text, QPalette::Window, QPalette::WindowText})
      for (auto group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled})
        palette.setColor(group, role, palette.color(group, role));
    palette.setColor(QPalette::AlternateBase, blue);
    QApplication::setPalette(palette);
    rules::refreshViews();
    for (const auto* id : {"table", "activeJobs", "jobTable", "sourceTree", "importContents", "importMatches",
                           "restoreIssues", "restoreAssets", "restoreDamage", "restorePlan", "restoreResults"}) {
      auto* view = window.findChild<QAbstractItemView*>(id);
      QVERIFY2(view && view->alternatingRowColors(), id);
      view->ensurePolished();
      for (auto group : {QPalette::Active, QPalette::Inactive}) {
        auto colors = view->palette();
        colors.setCurrentColorGroup(group);
        const auto other = colors.alternateBase().color();
        QVERIFY2(other.red() == other.green() && other.green() == other.blue(), id);
        QVERIFY2(other != colors.base().color() && other != colors.highlight().color(), id);
        QVERIFY2(contrastRatio(other, colors.text().color()) >= 4.5,
                 qPrintable(QString("%1 %2: text %3 base %4 alternate %5").arg(theme, id,
                            colors.text().color().name(), colors.base().color().name(), other.name())));
        for (bool selected : {false, true}) for (bool alternate : {false, true}) {
          const auto stroke = rules::progressColors(colors, selected, alternate);
          const auto paper = selected ? colors.highlight().color() : alternate ? other : colors.base().color();
          QCOMPARE(stroke.fill, selected ? colors.highlightedText().color() : colors.accent().color());
          QVERIFY2(contrastRatio(paper, stroke.fill) >= 3, id);
          QVERIFY2(contrastRatio(stroke.track, stroke.fill) >= 3, id);
          QVERIFY2(stroke.track != paper, id);
        }
      }
    }
    QCOMPARE(window.findChild<QAbstractItemView*>("cards")->palette().alternateBase().color(), blue);
    for (int i = 0; i < 4; ++i) {
      auto* item = table->topLevelItem(i);
      table->setCurrentItem(item);
      QCOMPARE(item->data(1, Qt::UserRole).toInt(), item->data(0, Qt::UserRole).toString().toInt());
      capture(jobs, theme + QString::number(i));
    }
    capture(dock, theme + "-panel");
  }
  auto* search = jobs->findChild<QLineEdit*>("jobSearch");
  search->setText("Verify");
  const auto key = table->currentItem()->data(0, Qt::UserRole);
  QSignalSpy records(jobs, &JobCenter::recordsChanged);
  jobs->setImportActivity({"Preparing import", "Computing hashes", "Show", {}, true, 0});
  for (int value = 1; value <= 100; ++value)
    jobs->setImportActivity({"Preparing import", "Computing hashes", "Show", {}, true, value});
  QCOMPARE(records.size(), 0);
  QCOMPARE(table->currentItem()->data(0, Qt::UserRole), key);
  QCOMPARE(search->text(), "Verify");
  if (qEnvironmentVariableIsSet("AM_SCAN_MEASURE")) {
    data.jobs = std::make_shared<JobSnapshot>();
    for (int i = 0; i < 10000; ++i) {
      am::contracts::JobRecord job;
      job.type = "library.verify";
      job.params_json = "{}";
      job.job_id = std::to_string(i);
      job.state = am::contracts::JobState::succeeded;
      const auto id = QString::number(i);
      data.jobs->order << id;
      data.jobs->entries.insert(id, describeJob(job));
    }
    jobs->apply(data, true);
    for (bool visible : {true, false}) {
      jobs->setVisible(visible);
      QApplication::processEvents();
      records.clear();
      QElapsedTimer timer;
      timer.start();
      for (int i = 0; i < 100; ++i) {
        jobs->setImportActivity({"Preparing import", "Computing hashes", "Show", {}, true, i});
        QApplication::processEvents();
      }
      qInfo() << "10,000 jobs, center visible" << visible << "100 updates, ms" << timer.elapsed()
              << "recordsChanged" << records.size();
      QCOMPARE(records.size(), 0);
    }
  }
  jobs->setImportActivity({});
  data.jobs = std::make_shared<JobSnapshot>();
  jobs->apply(data, true);
  QVERIFY(!jobs->hasWork());
}
