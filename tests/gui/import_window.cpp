#include "import_dialog.hpp"
#include "../unit/zip_builder.hpp"
#include <QPlainTextEdit>
#include "window.hpp"
#include "am/storage/library/library.hpp"
#include <QtTest>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QTabWidget>
#include <QTreeWidget>
#include <QListWidget>
#include <QMimeData>
#include <QPushButton>
#include <QSemaphore>
#include <QTemporaryDir>

bool storageWritable(const QString&);
namespace {
const auto root = qEnvironmentVariable("AM_IMPORT_ROOT");
void put(const QString& file, const QByteArray& contents = "solid Test\nendsolid Test\n") {
  QVERIFY(QDir().mkpath(QFileInfo(file).absolutePath()));
  QFile output(file);
  QVERIFY(output.open(QIODevice::WriteOnly));
  QCOMPARE(output.write(contents), contents.size());
}
void drop(MainWindow& window, const QStringList& paths) {
  QMimeData data;
  QList<QUrl> urls;
  for (const auto& path : paths) urls << QUrl::fromLocalFile(path);
  data.setUrls(urls);
  QDragEnterEvent enter({}, Qt::CopyAction, &data, Qt::LeftButton, {});
  QApplication::sendEvent(&window, &enter);
  QVERIFY(enter.isAccepted());
  QDropEvent event({}, Qt::CopyAction, &data, Qt::LeftButton, {});
  QApplication::sendEvent(&window, &event);
  QVERIFY(event.isAccepted());
}
}  // namespace

void exerciseImportSources() {
  QTemporaryDir dir(root + "/sources-XXXXXX");
  const auto lib = dir.filePath("library"), path = dir.filePath("Models");
  QVERIFY(am::library::Library::init(lib.toStdU16String()));
  if (!storageWritable(lib)) return;
  put(path + "/A/shell.stl");
  put(dir.filePath("base.obj"));
  QSemaphore reading;
  WindowOptions options{dir.path(), dir.filePath("config"), false, {}, {}};
  options.configureImport = [&](auto& r) {
    const auto observe = r.on_progress;
    r.on_progress = [&, observe, token = r.stop](const auto& p) {
      observe(p);
      reading.release();
      QSemaphore resume;
      std::stop_callback release(token, [&] { resume.release(); });
      resume.acquire();
    };
  };
  MainWindow window(options);
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
  auto* action = window.findChild<QAction*>("file.import");
  QVERIFY(action && !action->isEnabled());
  window.openLibrary(lib);
  QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QPushButton*>("emptyImport")->isVisible(), 30000);
  QTest::keyClick(window.findChild<QPushButton*>("emptyImport"), Qt::Key_Space);
  auto* dialog = window.findChild<ImportDialog*>();
  QVERIFY(dialog && dialog->isVisible() && !dialog->isModal());
  dialog->close();
  action->trigger();
  QCOMPARE(window.findChildren<ImportDialog*>().size(), 1);
  QVERIFY(dialog->isVisible());
  auto* list = dialog->findChild<QListWidget*>("importSources");
  auto* profile = dialog->findChild<QComboBox*>("importProfile");
  QCOMPARE(profile->currentData().toString(), "folders");
  QCOMPARE(profile->count(), 3);
  auto* start = dialog->findChild<QPushButton*>("importScan");
  auto* notice = dialog->findChild<QLabel*>("importNotice");
  for (const auto& invalid : {lib + "/assets", dir.path(), dir.filePath("gone")}) {
    drop(window, {invalid});
    start->click();
    QTRY_VERIFY_WITH_TIMEOUT(start->isVisible() && notice->isVisible(), 30000);
    QVERIFY(!notice->text().isEmpty());
    list->clear();
  }
  drop(window, {path, dir.filePath("base.obj")});
  QCOMPARE(list->count(), 2);
  start->click();
  QTRY_VERIFY_WITH_TIMEOUT(reading.available(), 30000);
  auto* cancel = dialog->findChild<QPushButton*>("cancelScan");
  QTest::keyClick(cancel, Qt::Key_Space);
  QTRY_VERIFY_WITH_TIMEOUT(start->isVisible(), 30000);
  QVERIFY(notice->text().contains("cancelled"));
}

void exerciseImportPlan() {
  QTemporaryDir dir(root + "/plan-XXXXXX");
  const auto lib = dir.filePath("library"), path = dir.filePath("Models");
  QVERIFY(am::library::Library::init(lib.toStdU16String()));
  if (!storageWritable(lib)) return;
  put(path + "/A/shell.stl");
  put(path + "/B/body.stl");
  put(path + "/loose.stl");
  MainWindow window({dir.path(), dir.filePath("config"), false, {}, {}});
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
  window.openLibrary(lib);
  QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
  drop(window, {path});
  auto* dialog = window.findChild<ImportDialog*>();
  auto click = [&](const char* key) { dialog->findChild<QPushButton*>(key)->click(); };
  click("importScan");
  auto* tree = dialog->findChild<QTreeWidget*>("sourceTree");
  auto* review = dialog->findChild<QWidget*>("importReview");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isVisible() && tree->topLevelItemCount() == 1, 30000);
  QCOMPARE(tree->topLevelItem(0)->childCount(), 3);
  click("summary2");
  QCOMPARE(tree->currentItem()->text(0), "loose.stl");
  click("confirmBoundary");
  QTRY_VERIFY_WITH_TIMEOUT(review->isEnabled(), 30000);
  click("summary0");
  click("undoImport");
  QTRY_VERIFY_WITH_TIMEOUT(review->isEnabled(), 30000);
  tree->setCurrentItem(tree->topLevelItem(0));
  click("applyBoundary");
  QTRY_VERIFY_WITH_TIMEOUT(review->isEnabled(), 30000);
  QCOMPARE(tree->currentItem()->text(1), "3");
  QCOMPARE(tree->currentItem()->text(4), "Import");
  auto* title = dialog->findChild<QLineEdit*>("importTitle");
  title->setFocus();
  title->selectAll();
  QTest::keyClicks(title, "Kit");
  QTest::keyClick(title, Qt::Key_Return);
  QTRY_VERIFY_WITH_TIMEOUT(review->isEnabled(), 30000);
  QCOMPARE(title->text(), "Kit");
  auto* tabs = dialog->findChild<QTabWidget*>("importTabs");
  QCOMPARE(tabs->count(), 5);
  tabs->setCurrentIndex(1);
  QCOMPARE(dialog->findChild<QTreeWidget*>("importContents")->topLevelItemCount(), 3);
  click("excludeFile");
  QTRY_VERIFY_WITH_TIMEOUT(review->isEnabled(), 30000);
  QCOMPARE(dialog->findChild<QTreeWidget*>("importContents")->currentItem()->text(1), "exclude");
}

namespace {
QByteArray pack(zip_test::Entry entry) {
  const auto bytes = zip_test::build({entry}).bytes;
  return {reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())};
}
QTreeWidgetItem* findRow(QTreeWidget* tree, const QString& source) {
  return tree->findItems(source, Qt::MatchExactly | Qt::MatchRecursive).value(0);
}
}  // namespace
void exerciseImportArchives() {
  QTemporaryDir dir(root + "/archives-XXXXXX");
  const auto lib = dir.filePath("library"), path = dir.filePath("Packs");
  QVERIFY(am::library::Library::init(lib.toStdU16String()));
  if (!storageWritable(lib)) return;
  zip_test::Entry legacy;
  legacy.name = "\xe9.stl";
  legacy.flags = 0;
  put(path + "/Alphabet/text.zip", pack(legacy));
  zip_test::Entry password;
  password.name = "locked.obj";
  password.flags |= 1;
  put(path + "/Secret/locked.zip", pack(password));
  put(path + "/Damaged/model.zip", QByteArray("PK\x03\x04", 4) + QByteArray(110, 'x'));
  for (auto part : {"1", "3"}) put(path + "/Volumes/body.part" + part + ".rar", QByteArray("Rar!\x1a\x07\0", 7));
  put(path + "/Unreadable/body.obj");
  put(path + "/Unreadable/private/part.obj");
  WindowOptions options{dir.path(), dir.filePath("config"), false, {}, {}};
  options.configureImport = [](auto& request) {
    request.hooks.before_io = [](const auto& p, auto io) -> am::Result<void> {
      if (io == am::import::ScanIo::enumerate && p.filename() == "private")
        return am::Error::make(am::Errc::io_error, "Unavailable").id("am.import.node_unavailable");
      return {};
    };
  };
  MainWindow window(options);
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
  window.openLibrary(lib);
  QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
  drop(window, {path});
  auto* dialog = window.findChild<ImportDialog*>();
  auto click = [&](const char* key) { dialog->findChild<QPushButton*>(key)->click(); };
  click("importScan");
  auto* tree = dialog->findChild<QTreeWidget*>("sourceTree");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isVisible(), 30000);
  QVERIFY(dialog->findChild<QLabel*>("incompleteScan")->text().contains("private"));
  auto* tabs = dialog->findChild<QTabWidget*>("importTabs");
  tabs->setCurrentIndex(4);
  auto* issues = dialog->findChild<QPlainTextEdit*>("importIssues");
  for (const auto& source : {"Secret", "Volumes", "Damaged", "Alphabet"}) {
    auto* item = findRow(tree, source);
    QVERIFY2(item, source);
    tree->setCurrentItem(item);
    QCOMPARE(item->text(4), "Needs decision");
    qInfo() << source << issues->toPlainText();
    if (item->text(0) == "Secret") QVERIFY(issues->toPlainText().contains("Password"));
    if (item->text(0) == "Volumes") QVERIFY(issues->toPlainText().contains("missing", Qt::CaseInsensitive));
  }
  auto* encoding = dialog->findChild<QComboBox*>("archiveEncoding");
  QVERIFY(encoding->isVisible() && encoding->count() > 1);
  click("chooseEncoding");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  QCOMPARE(tree->currentItem()->text(4), "Import");
  tree->setCurrentItem(findRow(tree, "Secret"));
  click("skipImport");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  QCOMPARE(tree->currentItem()->text(4), "Skip");
}
