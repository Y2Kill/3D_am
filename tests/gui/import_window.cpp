#include "import_dialog.hpp"
#include "window.hpp"
#include "am/storage/library/library.hpp"
#include <QtTest>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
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
