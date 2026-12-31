#include "import_dialog.hpp"
#include "../unit/zip_builder.hpp"
#include <QPlainTextEdit>
#include "window.hpp"
#include "catalog.hpp"
#include "asset_model.hpp"
#include "am/application/import_service.hpp"
#include <QMessageBox>
#include "window_rules.hpp"
#include "am/services/catalog/indexer.hpp"
#include "am/storage/library/library.hpp"
#include "am/storage/repository/repository.hpp"
#include <algorithm>
#include <QtTest>
#include <QAccessible>
#include <QPainter>
#include <QAction>
#include <QApplication>
#include <QDirIterator>
#include <QFileDialog>
#include <QTreeView>
#include <QTimer>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QToolButton>
#include <QLineEdit>
#include <QTabWidget>
#include <QTreeWidget>
#include <QHeaderView>
#include <QMenu>
#include <QListWidget>
#include <QMimeData>
#include <QPushButton>
#include <QSemaphore>
#include <QTemporaryDir>

bool supportTitle(const QString&, const QString&);
bool storageWritable(const QString&);
namespace {
const auto root = qEnvironmentVariable("AM_IMPORT_ROOT");
void capture(MainWindow& window, QWidget& widget, const QString& page, rules::Question* question = nullptr) {
  if (!qEnvironmentVariableIsSet("AM_IMPORT_SHOTS")) return;
  const auto original = widget.size();
  for (const auto& theme : {QString("light"), QString("dark")}) {
    window.findChild<QAction*>("theme." + theme)->trigger();
    for (const auto size : {QSize(1000, 680), QSize(960, 640)}) {
      widget.resize(size);
      QApplication::processEvents();
      auto image = widget.grab();
      QCOMPARE(image.deviceIndependentSize().toSize(), size);
      if (question) {
        const auto prompt = question->grab();
        QPainter painter(&image);
        painter.fillRect(widget.rect(), QColor(0, 0, 0, 80));
        const QPoint origin = widget.rect().center() - question->rect().center();
        painter.drawPixmap(origin, prompt);
      }
      const auto file = root + "/" + page + "-" + theme + "-" + QString::number(size.width()) + "x" +
                        QString::number(size.height()) + ".png";
      QVERIFY(image.save(file));
    }
  }
  widget.resize(original);
}
void accessible(QWidget* widget) {
  auto* iface = QAccessible::queryAccessibleInterface(widget);
  QVERIFY(iface && iface->role() != QAccessible::NoRole);
  QVERIFY2(!iface->text(QAccessible::Name).isEmpty(), qPrintable(widget->objectName()));
}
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

void captureQueuedImport(MainWindow& window) {
  capture(window, *window.findChild<ImportDialog*>(), "queued");
}

void exerciseImportSources() {
  QTemporaryDir dir(root + "/sources-XXXXXX");
  const auto lib = dir.filePath("library"), path = dir.filePath("Models");
  QVERIFY(am::library::Library::init(lib.toStdU16String()));
  if (!storageWritable(lib)) return;
  put(path + "/A/shell.stl");
  put(dir.filePath("base.obj"));
  zip_test::Entry mesh;
  mesh.name = "part.stl";
  const auto zip = zip_test::build({mesh}).bytes;
  put(path + "/Parts/pack.zip", {reinterpret_cast<const char*>(zip.data()), static_cast<qsizetype>(zip.size())});
  QSemaphore reading;
  using Stage = am::import::ScanStage;
  auto target = Stage::walk;
  WindowOptions options{dir.path(), dir.filePath("config"), false, {}, {}};
  options.configureImport = [&](auto& r) {
    const auto observe = r.on_progress;
    r.on_progress = [&, observe, target, token = r.stop](const auto& p) {
      observe(p);
      if (p.stage != target || token.stop_requested()) return;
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
  accessible(list);
  accessible(profile);
  auto* start = dialog->findChild<QPushButton*>("importScan");
  auto* notice = dialog->findChild<QLabel*>("importNotice");
  for (const auto& invalid : {lib + "/assets", dir.path(), dir.filePath("gone")}) {
    drop(window, {invalid});
    start->click();
    QTRY_VERIFY_WITH_TIMEOUT(start->isVisible() && notice->isVisible(), 30000);
    QVERIFY(!notice->text().isEmpty());
    list->clear();
    QVERIFY(dialog->findChild<QLabel*>("dropHint")->isVisible());
  }
  put(dir.filePath("Folders/one/a.stl"));
  put(dir.filePath("Folders/two/b.stl"));
  put(dir.filePath("Folders/three/c.stl"));
  const QStringList chosen{dir.filePath("Folders/one"), dir.filePath("Folders/two")};
  bool several = false;
  QTimer::singleShot(0, [&] {
    auto* picker = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
    if (!picker) return;
    picker->setDirectory(dir.filePath("Folders"));
    auto* view = picker->findChild<QTreeView*>("treeView");
    several = QTest::qWaitFor([&] { return view->model()->rowCount(view->rootIndex()) == 3; }, 10000);
    view->clearSelection();
    for (int i = 0; i < 3; ++i) {
      const auto index = view->model()->index(i, 0, view->rootIndex());
      if (index.data().toString() != "three")
        view->selectionModel()->select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
    several = several && picker->selectedFiles().size() == 2;
    static_cast<QDialog*>(picker)->accept();
  });
  for (auto* button : dialog->findChildren<QPushButton*>())
    if (button->text().remove('&').startsWith("Add Folder")) button->click();
  QVERIFY(several);
  QStringList added;
  for (int i = 0; i < list->count(); ++i) added << list->item(i)->text();
  added.sort();
  QCOMPARE(added, chosen);
  list->clear();
  drop(window, {path, dir.filePath("base.obj")});
  QCOMPARE(list->count(), 2);
  dialog->findChild<QCheckBox*>("importHashes")->setChecked(true);
  for (const auto& [stage, caption] : QList<QPair<Stage, QString>>{
           {Stage::walk, "Reading folders"}, {Stage::archives, "Reading archives"},
           {Stage::hashes, "Computing hashes"}, {Stage::matching, "Checking library matches"}}) {
    target = stage;
    start->click();
    QTRY_VERIFY_WITH_TIMEOUT(reading.available(), 30000);
    reading.acquire();
    auto* progress = dialog->findChild<QLabel*>("scanStage");
    QTRY_VERIFY_WITH_TIMEOUT(progress->text().contains(caption) && progress->text().contains("files"), 30000);
    QVERIFY(list->isVisible() && list->count() == 2 && !dialog->findChild<QPushButton*>("importScan")->isVisible());
    QVERIFY(progress->mapTo(dialog, QPoint()).y() < list->mapTo(dialog, QPoint()).y());
    QVERIFY(!dialog->findChild<QLabel*>("dropHint")->isVisible());
    capture(window, *dialog, stage == Stage::walk ? "scan" : "scan-" + caption);
    auto* activity = window.findChild<QToolButton*>("importActivity");
    QTRY_VERIFY(activity->isVisible() && activity->text().contains(caption));
    if (stage == Stage::walk) {
      for (const bool minimized : {true, false}) {
        if (minimized) dialog->showMinimized();
        else dialog->hide();
        QTRY_VERIFY(dialog->isMinimized() == minimized && dialog->isVisible() == minimized);
        activity->click();
        QTRY_VERIFY(dialog->isVisible() && !dialog->isMinimized());
      }
    }
    QTest::keyClick(dialog->findChild<QPushButton*>("cancelScan"), Qt::Key_Space);
    QTRY_VERIFY_WITH_TIMEOUT(start->isVisible(), 30000);
    QTRY_VERIFY(!activity->isVisible());
    QVERIFY(notice->text().contains("cancelled"));
  }
}

void exerciseImportPlan() {
  QTemporaryDir dir(root + "/plan-XXXXXX");
  const auto lib = dir.filePath("library"), path = dir.filePath("Models");
  QVERIFY(am::library::Library::init(lib.toStdU16String()));
  if (!storageWritable(lib)) return;
  put(path + "/A/shell.stl", "solid A");
  put(path + "/B/body.stl", "solid larger model");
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
  QTRY_COMPARE(window.findChild<QToolButton*>("importActivity")->text(), "Import plan · 3 remaining");
  QVERIFY(dialog->findChild<QLabel*>("importTotal"));
  QCOMPARE(dialog->findChild<QPushButton*>("acceptImport")->text(), "Include");
  auto* parent = tree->topLevelItem(0);
  auto* first = parent->child(0);
  auto size = [&](int i) { return parent->child(i)->data(2, Qt::UserRole).toULongLong(); };
  click("summary2");
  emit tree->header()->sectionClicked(2);
  QVERIFY(size(0) >= size(1) && size(1) >= size(2) && size(0) > size(2));
  QVERIFY(dialog->findChild<QPushButton*>("summary2")->isChecked());
  emit tree->customContextMenuRequested(QPoint());
  auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
  QVERIFY(popup && popup->actions().size() == 1);
  popup->actions().first()->trigger();
  popup->hide();
  QVERIFY(size(0) <= size(1) && size(1) <= size(2));
  emit tree->header()->sectionClicked(2);
  QCOMPARE(parent->child(0), first);
  QVERIFY(!tree->header()->isSortIndicatorShown());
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
  QCOMPARE(dialog->findChild<QTreeWidget*>("importContents")->currentItem()->text(1), "Exclude");
  click("undoImport");
  QTRY_VERIFY_WITH_TIMEOUT(review->isEnabled(), 30000);
  click("runImport");
  QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItem(0)->text(4), "Imported", 30000);
  click("showImported");
  auto* catalog = window.findChild<Catalog*>();
  QTRY_COMPARE_WITH_TIMEOUT(catalog->selectionCount(), 1, 30000);
  QCOMPARE(catalog->model->rowCount(), 1);
  QCOMPARE(catalog->model->row(0).title, "Kit");
  QDirIterator assets(lib + "/assets", {"*.zip"}, QDir::Files, QDirIterator::Subdirectories);
  QVERIFY(assets.hasNext());
  am::repository::ContainerContents container;
  QVERIFY(am::repository::verify_container(assets.next().toStdU16String(), {}, &container));
  const auto manifest = am::import::PlanJson::parse(container.manifest_text);
  QCOMPARE(manifest.at("files").size(), 3u);
  QVERIFY(!manifest.contains("previews") || !manifest.at("previews").contains("primary_id"));
  QStringList paths;
  for (const auto& input : manifest.at("inputs"))
    for (const auto& entry : input.at("entries"))
      if (entry.at("entry_kind") == "file") paths << QString::fromStdString(entry.at("path").get<std::string>());
  paths.sort();
  QCOMPARE(paths, QStringList({"A/shell.stl", "B/body.stl", "loose.stl"}));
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
  // Real archives need the separate host next to this executable.
  for (auto name : {"rar5/set.rar", "7z-solid/set.7z"}) {
    const auto target = path + "/" + QString(name).section('/', 0, 0) + "/" + QString(name).section('/', 1);
    QVERIFY(QDir().mkpath(QFileInfo(target).path()));
    QVERIFY(QFile::copy(QString(AM_ARCHIVE_FIXTURES) + "/" + name, target));
  }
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
    capture(window, *dialog, "issue-" + QString(source));
    if (item->text(0) == "Secret") QVERIFY(issues->toPlainText().contains("Password"));
    if (item->text(0) == "Volumes") QVERIFY(issues->toPlainText().contains("missing", Qt::CaseInsensitive));
  }
  for (const auto& source : {"rar5", "7z-solid"}) {
    auto* item = findRow(tree, source);
    QVERIFY2(item, source);
    tree->setCurrentItem(item);
    QVERIFY2(item->text(4) == "Import", qPrintable(item->text(4) + ": " + issues->toPlainText()));
  }
  tree->setCurrentItem(findRow(tree, "Alphabet"));
  auto* encoding = dialog->findChild<QComboBox*>("archiveEncoding");
  accessible(encoding);
  QVERIFY(encoding->isVisible() && encoding->count() > 1);
  click("chooseEncoding");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  QCOMPARE(tree->currentItem()->text(4), "Import");
  tree->setCurrentItem(findRow(tree, "Secret"));
  click("skipImport");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  QCOMPARE(tree->currentItem()->text(4), "Skip");
  click("runImport");
  QTRY_COMPARE_WITH_TIMEOUT(findRow(tree, "Alphabet")->text(4), "Imported", 30000);
  QTRY_COMPARE_WITH_TIMEOUT(findRow(tree, "rar5")->text(4), "Imported", 30000);
  QTRY_COMPARE_WITH_TIMEOUT(findRow(tree, "7z-solid")->text(4), "Imported", 30000);
  QCOMPARE(findRow(tree, "Secret")->text(4), "Skip");
  QCOMPARE(findRow(tree, "Volumes")->text(4), "Needs decision");
  QCOMPARE(findRow(tree, "Damaged")->text(4), "Needs decision");
}

namespace {
QByteArray readFile(const QString& path) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
}
void answerPlan(MainWindow& window, QString choice, QString scene = "replace") {
  QTimer::singleShot(0, &window, [choice, scene, &window] {
    auto* question = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
    QVERIFY(question);
    QCOMPARE(question->objectName(), "discardImport");
    auto* dialog = window.findChild<ImportDialog*>();
    if (dialog->isVisible()) capture(window, *dialog, scene, question);
    else capture(window, window, scene, question);
    for (auto* b : question->choices->buttons()) if (b->text() == choice) { b->click(); return; }
    question->reject();
    QFAIL("Plan button missing");
  });
}
void seed(const QString& path, const QString& lib) {
  am::library::OpenOptions options;
  options.capabilities.emplace();
  options.capabilities->mode = am::repository::StorageMode::full;
  auto service = app::JobService::open(lib.toStdU16String(), {}, options);
  QVERIFY(service);
  am::import::ScanRequest r;
  r.roots = {path.toStdU16String()};
  r.profile = *app::load_import_profile("folders");
  r.hash_inputs = true;
  auto plan = am::import::scan(r);
  QVERIFY(plan);
  std::set<std::string> ids;
  for (const auto& c : plan->value.at("candidates")) ids.insert(c.at("id").get<std::string>());
  auto run = app::queue_import(service->catalog(), std::move(*plan), ids);
  QVERIFY2(run, run ? "" : run.error().message_id.c_str());
  QVERIFY(service->run());
  auto summary = am::import::run_summary(service->catalog(), *run);
  QVERIFY(summary);
  for (const auto& c : summary->at("candidates")) QVERIFY2(c.at("status") == "created", c.dump().c_str());
}
}  // namespace
void exerciseImportRun() {
  QTemporaryDir dir(root + "/run-XXXXXX");
  const auto lib = dir.filePath("library"), path = dir.filePath("Models");
  QVERIFY(am::library::Library::init(lib.toStdU16String()));
  if (!storageWritable(lib)) return;
  const auto part = path + "/A/one.stl", other = path + "/B/two.obj", loose = path + "/loose.obj";
  put(part);
  put(other, "v 4 5 6\n");
  put(loose, "v 7 8 9\n");
  const auto a = readFile(part), b = readFile(other), c = readFile(loose);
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
  QTRY_VERIFY_WITH_TIMEOUT(tree->isVisible(), 30000);
  auto* run = dialog->findChild<QPushButton*>("runImport");
  QCOMPARE(run->text(), "Import 2 Assets");
  auto* title = dialog->findChild<QLineEdit*>("importTitle");
  // Collapsed folders and keyboard focus survive an edit.
  dialog->activateWindow();
  tree->topLevelItem(0)->setExpanded(false);
  tree->setCurrentItem(tree->topLevelItem(0));
  auto* skip = dialog->findChild<QPushButton*>("skipImport");
  findRow(tree, "A")->setSelected(true);
  QTRY_VERIFY_WITH_TIMEOUT(skip->isEnabled(), 30000);
  skip->setFocus();
  QTRY_VERIFY_WITH_TIMEOUT(skip->hasFocus(), 30000);
  skip->click();
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  QVERIFY(!tree->topLevelItem(0)->isExpanded());
  QVERIFY(skip->hasFocus());
  click("undoImport");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  tree->topLevelItem(0)->setExpanded(true);
  auto type = [&](const QString& value) {
    title->setFocus();
    title->selectAll();
    QTest::keyClicks(title, value);
  };
  // The click that ends title editing must also select the other row.
  tree->setCurrentItem(findRow(tree, "A"));
  type("Draft");
  QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualItemRect(findRow(tree, "B")).center());
  QCOMPARE(tree->currentItem()->text(0), "B");
  QCOMPARE(title->text(), "B");
  tree->setCurrentItem(findRow(tree, "A"));
  QCOMPARE(title->text(), "Draft");
  type("   ");
  QTest::keyClick(title, Qt::Key_Return);
  QCOMPARE(title->text(), "Draft");
  QVERIFY(dialog->findChild<QLabel*>("importNotice")->isVisible());
  // It must also press the import button.
  type("Hull");
  QTest::mouseClick(run, Qt::LeftButton);
  dialog->close();
  QVERIFY(!dialog->isVisible());
  window.findChild<QAction*>("file.import")->trigger();
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  auto status = [&](const QString& s) { return findRow(tree, s)->text(4); };
  QTRY_COMPARE_WITH_TIMEOUT(status("A"), "Imported", 30000);
  QTRY_COMPARE_WITH_TIMEOUT(status("B"), "Imported", 30000);
  QCOMPARE(status("loose.obj"), "Needs decision");
  capture(window, *dialog, "after-first-run");
  QVERIFY(!run->isEnabled());
  auto* catalog = window.findChild<Catalog*>();
  click("showImported");
  QTRY_COMPARE_WITH_TIMEOUT(catalog->selectionCount(), 2, 30000);
  QCOMPARE(catalog->model->rowCount(), 2);
  QVERIFY(catalog->model->row(0).title == "Hull" || catalog->model->row(1).title == "Hull");
  window.findChild<QAction*>("file.import")->trigger();
  tree->setCurrentItem(findRow(tree, "loose.obj"));
  click("confirmBoundary");
  QTRY_VERIFY_WITH_TIMEOUT(run->isEnabled(), 30000);
  QCOMPARE(run->text(), "Import 1 Asset");
  run->click();
  QTRY_COMPARE_WITH_TIMEOUT(status("loose.obj"), "Imported", 30000);
  click("showImported");
  QTRY_COMPARE_WITH_TIMEOUT(catalog->selectionCount(), 3, 30000);
  QCOMPARE(catalog->model->rowCount(), 3);
  const QDir plans(lib + "/.am");
  const auto files = plans.entryList({"import-*.json"}, QDir::Files);
  QCOMPARE(files.size(), 2);
  std::set<std::string> unique;
  for (const auto& file : files) {
    auto plan = am::import::parse_plan(readFile(plans.filePath(file)).toStdString());
    QVERIFY(plan);
    QCOMPARE(plan->value.at("version").get<int>(), 6);
    const auto& unapplied = plan->value.at("profile").at("not_applied");
    QVERIFY(std::find(unapplied.begin(), unapplied.end(), "previews") != unapplied.end());
    for (const auto& row : plan->value.at("candidates"))
      QVERIFY(unique.insert(row.at("id").get<std::string>()).second);
  }
  QCOMPARE(unique.size(), 3u);
  QCOMPARE(readFile(part), a);
  QCOMPARE(readFile(other), b);
  QCOMPARE(readFile(loose), c);

  // The registered source can disappear before the job reads it.
  const auto missing = dir.filePath("Later/gone.obj");
  put(missing, "v 20 30 40\n");
  window.findChild<QAction*>("file.import")->trigger();
  answerPlan(window, "Replace Plan", "replace-finished");
  click("newScan");
  dialog->addSources({dir.filePath("Later")});
  click("importScan");
  QTRY_VERIFY_WITH_TIMEOUT(run->isVisible() && run->isEnabled(), 30000);
  QVERIFY(QFile::remove(missing));
  run->click();
  QTRY_COMPARE_WITH_TIMEOUT(status("Later"), "Failed", 30000);
  QVERIFY(!run->isEnabled());
  capture(window, *dialog, "failed");
}
void exerciseImportRematch() {
  QTemporaryDir dir(root + "/rematch-XXXXXX");
  const auto lib = dir.filePath("library"), path = dir.filePath("Models");
  QVERIFY(am::library::Library::init(lib.toStdU16String()));
  if (!storageWritable(lib)) return;
  put(path + "/Model/one.stl");
  MainWindow window({dir.path(), dir.filePath("config"), false, {}, {}});
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
  window.openLibrary(lib);
  QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
  drop(window, {path});
  auto* dialog = window.findChild<ImportDialog*>();
  auto click = [&](const char* key) { dialog->findChild<QPushButton*>(key)->click(); };
  dialog->findChild<QCheckBox*>("importHashes")->setChecked(true);
  click("importScan");
  auto* tree = dialog->findChild<QTreeWidget*>("sourceTree");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isVisible(), 30000);
  click("acceptImport");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  seed(path, lib);
  click("runImport");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  auto* matches = dialog->findChild<QTreeWidget*>("importMatches");
  QVERIFY(matches->isVisible());
  QVERIFY(matches->topLevelItem(0)->text(0).contains("Exact duplicate"));
  QVERIFY(!dialog->findChild<QPushButton*>("runImport")->isEnabled());
  QCOMPARE(QDir(lib + "/.am").entryList({"import-*.json"}, QDir::Files).size(), 1);
  answerPlan(window, "Stay");
  click("newScan");
  QVERIFY(tree->isVisible());
  dialog->hide();
  answerPlan(window, "Stay", "close-program");
  QVERIFY(!window.close());
  const auto second = dir.filePath("second");
  QVERIFY(am::library::Library::init(second.toStdU16String()));
  answerPlan(window, "Stay", "close-library");
  window.openLibrary(second);
  window.findChild<QAction*>("file.import")->trigger();
  QVERIFY(matches->isVisible());
  click("skipExact");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  click("summary3");
  QCOMPARE(tree->currentItem()->text(4), "Skip");
  click("undoImport");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  answerPlan(window, "Discard Plan", "discard");
  window.openLibrary(second);
  QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
  QVERIFY(!window.findChild<ImportDialog*>());
}

void exerciseNewLibrary() {
  QTemporaryDir dir(root + "/new-XXXXXX");
  const auto lib = dir.filePath("library"), target = dir.filePath("New models");
  QVERIFY(am::library::Library::init(lib.toStdU16String()));
  MainWindow window({dir.path(), dir.filePath("config"), false, {}, {}});
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
  auto* start = window.findChild<QToolButton*>("newLibrary");
  QVERIFY(start && start->isEnabled());
  QTest::keyClick(start, Qt::Key_Space);
  auto* first = window.findChild<QDialog*>("newLibraryDialog");
  QVERIFY(first);
  QTRY_VERIFY_WITH_TIMEOUT(first->findChild<QLineEdit*>("newLibraryName")->hasFocus(), 30000);
  first->reject();
  window.openLibrary(lib);
  QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
  window.findChild<QAction*>("library.new")->trigger();
  auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
  QVERIFY(dialog && dialog->objectName() == "newLibraryDialog");
  auto* name = dialog->findChild<QLineEdit*>("newLibraryName");
  QTRY_VERIFY_WITH_TIMEOUT(name->hasFocus(), 30000);
  auto* folder = dialog->findChild<QLineEdit*>("newLibraryPath");
  auto* create = dialog->findChild<QPushButton*>("createLibrary");
  auto* status = dialog->findChild<QLabel*>("newLibraryStatus");
  QVERIFY(!create->isEnabled());
  name->setText("New models");
  for (const auto& [destination, reason] : QList<QPair<QString, QString>>{
           {dir.path(), "empty"}, {lib + "/assets/inside", "outside"}, {dir.filePath("absent/child"), "parent"}}) {
    folder->setText(destination);
    create->click();
    QTRY_VERIFY_WITH_TIMEOUT(dialog->isEnabled(), 30000);
    QVERIFY2(status->text().contains(reason), qPrintable(status->text()));
    QVERIFY(window.hasLibrary());
    QVERIFY(!QFileInfo::exists(destination + "/am-library.toml"));
  }
  folder->setText(target);
  capture(window, *dialog, "new-library");
  accessible(folder);
  accessible(name);
  const bool writable = storageWritable(lib);
  create->click();
  if (!writable) {
    QTRY_VERIFY_WITH_TIMEOUT(dialog->isEnabled(), 30000);
    QVERIFY(!QFileInfo::exists(target));
    QVERIFY(!status->text().isEmpty());
    return;
  }
  QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(target + "/am-library.toml"), 30000);
  QTRY_COMPARE_WITH_TIMEOUT(window.findChild<QLabel*>("libraryName")->text(), "New models", 30000);
  QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QPushButton*>("emptyImport")->isVisible(), 30000);
  // A new empty library is current and cleanly closed: nothing to update or recover.
  QVERIFY(window.findChild<QLabel*>("writeError")->isHidden());
  {
    am::library::OpenOptions options;
    options.mode = am::library::Mode::read_only;
    auto opened = am::catalog::Catalog::open(target.toStdU16String(), options);
    QVERIFY(opened);
    QVERIFY(!opened->open_report().previous_session_unclosed);
    QVERIFY(opened->open_report().warnings.empty());
  }
  window.findChild<QPushButton*>("emptyImport")->click();
  QVERIFY(window.findChild<ImportDialog*>()->isVisible());
}

void exerciseImportMatches() {
  QTemporaryDir dir(root + "/matches-XXXXXX");
  const auto lib = dir.filePath("Workshop"), path = dir.filePath("Incoming");
  QVERIFY(am::library::Library::init(lib.toStdU16String()));
  if (!storageWritable(lib)) return;
  const QByteArray mesh = "v 3 4 5\n";
  put(dir.filePath("Harbor/ship.obj"), mesh);
  seed(dir.filePath("Harbor"), lib);
  QDirIterator files(lib + "/assets", {"*.zip"}, QDir::Files, QDirIterator::Subdirectories);
  QVERIFY(files.hasNext());
  files.next();
  put(path + "/Original.zip", readFile(files.filePath()));
  QVERIFY(supportTitle(lib, files.fileInfo().completeBaseName()));
  put(path + "/Schooner/ship.obj", mesh);
  put(path + "/Flotilla/ship.obj", mesh);
  put(path + "/Flotilla/boat.stl");
  put(path + "/Freighter/ship.obj", "v 3 4 6\n");
  put(path + "/Docks/pier.obj", "v 0 0 0\n");
  put(path + "/Docks/artist.url", "[InternetShortcut]\r\nURL=https://example.org/port\r\n");
  put(path + "/anchor.obj", "v 6 3 1\n");
  MainWindow window({dir.path(), dir.filePath("config"), false, {}, {}});
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
  window.openLibrary(lib);
  QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
  drop(window, {path});
  auto* dialog = window.findChild<ImportDialog*>();
  auto click = [&](const char* key) { dialog->findChild<QPushButton*>(key)->click(); };
  dialog->findChild<QCheckBox*>("importHashes")->setChecked(true);
  capture(window, *dialog, "sources");
  click("importScan");
  auto* tree = dialog->findChild<QTreeWidget*>("sourceTree");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isVisible(), 30000);
  auto* tabs = dialog->findChild<QTabWidget*>("importTabs");
  auto* details = dialog->findChild<QTreeWidget*>("importMatches");
  accessible(tree);
  accessible(tabs);
  accessible(details);
  accessible(dialog->findChild<QLineEdit*>("importTitle"));
  for (int i = 0; i < 5; ++i) {
    auto* item = findRow(tree, i < 3 ? "Docks" : i == 3 ? "Flotilla" : "anchor.obj");
    QVERIFY(item);
    tree->setCurrentItem(item);
    tabs->setCurrentIndex(i);
    capture(window, *dialog, "plan-" + tabs->tabText(i));
  }
  tabs->setCurrentIndex(3);
  for (const auto& [source, label] : QList<QPair<QString, QString>>{
         {"Schooner", "Exact duplicate"}, {"Flotilla", "Possible duplicate"},
         {"Freighter", "Name and size only"}, {"Original.zip", "Already in the library"}}) {
    auto* item = findRow(tree, source);
    QVERIFY(item);
    tree->setCurrentItem(item);
    QCOMPARE(item->text(4), "Needs decision");
    auto* pair = details->topLevelItem(0);
    QVERIFY(pair);
    QVERIFY2(pair->text(0).contains(label), qPrintable(pair->text(0)));
    auto* assetButton = dialog->findChild<QPushButton*>("acceptImport");
    auto* fileButton = dialog->findChild<QPushButton*>("includeFile");
    QCOMPARE(assetButton->text(), source == "Schooner" ? "Include anyway" : "Include");
    QVERIFY(assetButton->accessibleName() != fileButton->accessibleName());
    QVERIFY(!fileButton->toolTip().isEmpty() && fileButton->toolTip() != assetButton->toolTip());
    if (source == "Original.zip") {
      QVERIFY(pair->text(0).contains("revision 1"));
      QVERIFY(pair->text(1).contains("revision 2"));
      QVERIFY(!dialog->findChild<QPushButton*>("acceptImport")->isEnabled());
    }
    capture(window, *dialog, "match-" + source);
  }
  tree->setCurrentItem(findRow(tree, "Schooner"));
  click("acceptImport");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  QCOMPARE(tree->currentItem()->text(4), "Import");
  click("skipExact");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  QCOMPARE(tree->currentItem()->text(4), "Skip");
  tree->setCurrentItem(findRow(tree, "Flotilla"));
  findRow(tree, "Freighter")->setSelected(true);
  click("acceptImport");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  QCOMPARE(findRow(tree, "Flotilla")->text(4), "Import");
  QCOMPARE(findRow(tree, "Freighter")->text(4), "Import");
  click("undoImport");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isEnabled(), 30000);
  QCOMPARE(findRow(tree, "Freighter")->text(4), "Needs decision");
  QCOMPARE(findRow(tree, "Flotilla")->text(4), "Needs decision");
  answerPlan(window, "Replace Plan");
  click("newScan");
  dialog->addSources({path + "/Schooner"});
  dialog->findChild<QCheckBox*>("importHashes")->setChecked(false);
  click("importScan");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isVisible(), 30000);
  QVERIFY(details->topLevelItem(0)->text(0).contains("Name and size only"));
  QVERIFY(!dialog->findChild<QPushButton*>("skipExact")->isEnabled());
}

void exerciseImportLimit() {
  QTemporaryDir dir(root + "/limit-XXXXXX");
  const auto lib = dir.filePath("library"), path = dir.filePath("Models");
  QVERIFY(am::library::Library::init(lib.toStdU16String()));
  if (!storageWritable(lib)) return;
  zip_test::Entry large;
  large.name = "scene.obj";
  large.method = 8;
  large.data = "v 1 2 3\n";
  put(path + "/scene.zip", pack(large));
  WindowOptions options{dir.path(), dir.filePath("config"), false, {}, {}};
  options.configureImport = [](auto& r) { r.profile.settings["limits"]["max_unpacked_bytes"] = 1; };
  MainWindow window(options);
  window.show();
  QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 30000);
  window.openLibrary(lib);
  QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), 30000);
  drop(window, {path});
  auto* dialog = window.findChild<ImportDialog*>();
  dialog->findChild<QPushButton*>("importScan")->click();
  auto* tree = dialog->findChild<QTreeWidget*>("sourceTree");
  QTRY_VERIFY_WITH_TIMEOUT(tree->isVisible(), 30000);
  dialog->findChild<QTabWidget*>("importTabs")->setCurrentIndex(4);
  capture(window, *dialog, "issue-limit");
  const auto message = dialog->findChild<QPlainTextEdit*>("importIssues")->toPlainText();
  QVERIFY2(message.contains("limit", Qt::CaseInsensitive), qPrintable(message));
  QVERIFY(!dialog->findChild<QPushButton*>("runImport")->isEnabled());
}
