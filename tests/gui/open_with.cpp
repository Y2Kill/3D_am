#include "window_rules.hpp"
#include "window.hpp"
#include "catalog.hpp"
#include "search.hpp"
#include "connections.hpp"
#include <QComboBox>
#include "inspector.hpp"
#include "working_copies.hpp"
#include "job_center.hpp"
#include "file_actions.hpp"
#include "am/foundation/paths.hpp"
#include "help.hpp"
#include "am/application/job_service.hpp"
#include <QMenu>
#include <QLineEdit>
#include <QDockWidget>
#include <QPainter>
#include <QToolButton>
#include <atomic>
#include "application_search.hpp"
#include "application_launch.hpp"
#include "am/foundation/uuid.hpp"
#include <QtTest>
#include <QTableWidget>
#include <QTreeWidget>
#include <QDialogButtonBox>
#include <QListWidget>
#include <QPushButton>
#include <QLabel>
#include <QCheckBox>

void checkApplicationSearch() {
  QTemporaryDir dir(qEnvironmentVariable("AM_OPEN_ROOT") + "/settings-XXXXXX");
  QVERIFY(dir.isValid());
  const auto exe = QCoreApplication::applicationFilePath();
  const auto first = am::Uuid::v4().to_string(), second = am::Uuid::v4().to_string();
  auto settings = readSettings(dir.path(),dir.path());
  auto& apps = settings.data.applications;
  apps.programs = {{first,"Test 1",exe.toStdString()},{second,"Test 2",dir.filePath("absent.exe").toStdString()}};
  apps.assignments = {{"jpeg",{second,first}},{"xyz",{first}}};
  QCOMPARE(app::application_type(".JPG"),std::string("jpeg"));
  QCOMPARE(app::application_type("XYZ"),std::string("xyz"));
  const auto file = File::applications;
  QVERIFY(writeSettings(settings,file).isEmpty());
  QVERIFY(readSettings(dir.path(),dir.path()).data.applications == apps);
  auto encoded = app::format_config(file,settings.data,"version=1\nextra=45");
  QVERIFY(encoded && encoded->find("extra") != std::string::npos);
  apps.assignments["xyz"].push_back(first);
  QVERIFY(!app::format_config(file,settings.data));
  apps.assignments["xyz"] = {"missing"};
  QVERIFY(!app::format_config(file,settings.data));
  QFile input(dir.filePath("applications.toml"));
  QVERIFY(input.open(QIODevice::WriteOnly));
  input.write("version = 2\n");
  input.close();
  QVERIFY(!readSettings(dir.path(),dir.path()).canSave(file));
  QVERIFY(!writeSettings(settings,file).isEmpty());
  QVERIFY(input.open(QIODevice::WriteOnly));
  input.write("version = ?\n");
  input.close();
  settings = readSettings(dir.path(),dir.path());
  QVERIFY(settings.problems.contains(file));
  QVERIFY(writeSettings(settings,file).isEmpty());
  QCOMPARE(QDir(dir.path()).entryList({"applications.toml.broken-*"}).size(),1);
  settings.writable = false;
  QVERIFY(!writeSettings(settings,file).isEmpty());
  QStringList calls;
  programs::Sources sources{
    [&](QString ext, std::stop_token) {
      calls << ext;
      return ext == ".jpg" ? QStringList{exe} : QStringList{};
    },
    [&](QString binary) {
      calls << binary;
      return binary == "paintdotnet.exe" ? QStringList{exe} : QStringList{};
    },{dir.path()}};
  for (auto folder : {"Blender 3","Blender 4","Blender 5/sub","Unknown"}) {
    auto base = dir.filePath(QString("Blender Foundation/") + folder);
    QVERIFY(QDir().mkpath(base));
    QFile mock(base + "/blender.exe");
    QVERIFY(mock.open(QIODevice::WriteOnly));
    mock.close();
    QVERIFY(mock.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
  }
  const auto matches = programs::discover(sources,{},{});
  QCOMPARE(matches.size(),3);
  QCOMPARE(matches.front().path,exe);
  QCOMPARE(matches.front().types.count("jpeg"),1);
  QVERIFY(calls.indexOf(".jpg") < calls.indexOf("paintdotnet.exe"));
  QVERIFY(!programs::executable(dir.filePath("absent.exe")));
  std::stop_source cancel;
  sources.handlers = [&](QString, std::stop_token) { cancel.request_stop(); return QStringList{exe}; };
  QVERIFY(programs::discover(sources,"jpeg",cancel.get_token()).empty());
}

void checkApplicationLaunch() {
  using namespace programs;
  QTemporaryDir dir(qEnvironmentVariable("AM_OPEN_ROOT") + "/arguments-XXXXXX");
  QVERIFY(dir.isValid());
  auto editor = qEnvironmentVariable("AM_EDITOR_EXE");
  QVERIFY(!editor.isEmpty() && executable(editor));
  auto report = dir.filePath("argument");
  qputenv("AM_EDITOR_REPORT",report.toUtf8());
  qunsetenv("AM_EDITOR_MODE");
  auto base = dir.filePath(QString("folder with spaces/").repeated(15));
  QVERIFY(QDir().mkpath(base));
  QString name = "-башня 模型 & %1.stl";
#ifndef Q_OS_WIN
  name.prepend('"');
#else
  // Quotes are not legal Windows file names. Exercise the argument encoder separately.
  auto quoted = dir.filePath("a\"b");
  QCOMPARE(QProcess::execute(editor,{quoted}),0);
  QFile arg(report);
  QVERIFY(arg.open(QIODevice::ReadOnly));
  QCOMPARE(arg.readAll(),quoted.toUtf8());
  QVERIFY(arg.remove());
#endif
  QFile f(base + name);
  auto put = [&](QByteArray data) {
    QVERIFY(f.open(QIODevice::WriteOnly));
    QCOMPARE(f.write(data),data.size());
    f.close();
  };
  put("mesh");
  int calls = 0;
  auto run = [&](QString app, bool warn = false) {
    auto s = am::paths::open_source(f.fileName().toStdU16String(),false);
    if (!s) return Launch::changed;
    return launch(app,name,f.fileName(),(*s)->identity(),warn,[&](auto path) {
      ++calls;
      return path == f.fileName();
    });
  };
  QCOMPARE(run({}),Launch::started);
  QCOMPARE(run(dir.filePath("missing.exe")),Launch::missing);
  for (auto ext : QString("exe msi bat cmd ps1 vbs js lnk scr reg url com hta pif wsf cpl msp jar desktop sh py dll").split(' ')) {
    QVERIFY(blocked("part.stl." + ext));
    QVERIFY(blocked("part." + ext.toUpper() + ".stl"));
  }
  for (auto header : {"MZfake","\x7f" "ELF","#!/bin/sh"}) {
    put(header);
    QCOMPARE(run({}),Launch::blocked);
    QCOMPARE(run(editor),Launch::warning);
  }
  QCOMPARE(calls,1);
  QVERIFY(!QFile::exists(report));
  QCOMPARE(run(editor,true),Launch::started);
  QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(report),90000);
  QFile result(report);
  QVERIFY(result.open(QIODevice::ReadOnly));
  QCOMPARE(result.readAll(),f.fileName().toUtf8());
  qunsetenv("AM_EDITOR_REPORT");
}

namespace {
QString scratch() { return qEnvironmentVariable("AM_OPEN_ROOT"); }
bool shot(QWidget* widget, const QString& file) {
  QApplication::processEvents();
  return widget->grab().save(scratch()+"/"+file+".png");
}
}
void checkApplicationPage() {
  QTemporaryDir dir(scratch()+"/applications-XXXXXX");
  QVERIFY(dir.isValid());
  WindowOptions options{dir.path(),dir.filePath("config"),false,{},{}};
  options.programHooks.search = [](QString,std::stop_token) {
    return QList<programs::Match>{{"Slicer A","C:/Demo/Slicer A/slicer.exe",{"stl","3mf","obj"}},
      {"Mesh Editor","C:/Demo/Mesh Editor/mesh.exe",{"stl","obj"}},
      {"Resin Slicer","C:/Demo/Resin/resin.exe",{"lys"}}};
  };
  {
    app::Applications draft;
    draft.programs.push_back({"one", "First", "/demo/first"});
    draft.programs.push_back({"two", "Second", "/demo/second"});
    draft.assignments["obj"] = {"one", "two"};
    programs::Types types(nullptr, draft, "one");
    types.show();
    auto* tree = types.findChild<QTreeWidget*>();
    auto* item = tree->topLevelItem(0);
    QCOMPARE(item->text(0), "OBJ");
    QTest::keyClick(tree, Qt::Key_Space);
    QCOMPARE(item->text(1), "Second");
    auto* edit = types.findChild<QLineEdit*>();
    edit->setFocus();
    QTest::keyClicks(edit, "customtype");
    for (auto* button : types.findChildren<QPushButton*>())
      if (button->text() == "Add") QTest::keyClick(button, Qt::Key_Space);
    QCOMPARE(tree->currentItem()->text(0), "CUSTOMTYPE");
    QCOMPARE(tree->currentItem()->checkState(1), Qt::Checked);
    QTest::keyClick(&types, Qt::Key_Escape);
    QCOMPARE(draft.assignments.size(), 1u);
    QCOMPARE(draft.assignments.at("obj").front(), std::string("one"));
  }
  MainWindow w(options);
  w.show();
  QTRY_VERIFY_WITH_TIMEOUT(w.ready(),90000);
  for (QString theme : {"light","dark"}) {
    w.findChild<QAction*>("theme."+theme)->trigger();
    QTimer::singleShot(0,&w,[&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
      auto* navigation = dialog->findChild<QListWidget*>();
      navigation->setCurrentItem(navigation->findItems("Applications",Qt::MatchExactly).value(0));
      auto* page = dialog->findChild<programs::Page*>();
      QVERIFY(page && page->isVisible());
      dialog->resize(880,520);
      QTimer::singleShot(0,page,[&] {
        auto* picker = qobject_cast<programs::Picker*>(QApplication::activeModalWidget());
        QVERIFY(picker);
        auto dismiss = qScopeGuard([picker] { if (picker->isVisible()) picker->reject(); });
        auto* grid = picker->findChild<QTableWidget*>();
        QTRY_COMPARE_WITH_TIMEOUT(grid->rowCount(),3,90000);
        QVERIFY(picker->selected().isEmpty());
        grid->setCurrentCell(0,1);
        QTest::keyClick(grid,Qt::Key_Space);
        QCOMPARE(picker->selected().size(),1);
        grid->item(0,2)->setCheckState(Qt::Checked);
        grid->item(1,1)->setCheckState(Qt::Checked);
        grid->item(1,3)->setCheckState(Qt::Checked);
        grid->item(2,4)->setCheckState(Qt::Checked);
        QVERIFY(shot(picker,"search-"+theme));
        picker->accept();
      });
      page->findChild<QPushButton*>("findInstalled")->click();
      QCOMPARE(page->data.programs.size(),3u);
      auto* table = page->findChild<QTreeWidget*>();
      QVERIFY(table->itemWidget(table->topLevelItem(2),1));
      // Model two available test executables and one missing entry. Display only synthetic locations.
      for (int i = 0; i < 2; ++i) page->data.programs[i].path = QCoreApplication::applicationFilePath().toStdString();
      table->setCurrentItem(table->topLevelItem(1));
      QTimer::singleShot(0,page,[] {
        auto* types = qobject_cast<programs::Types*>(QApplication::activeModalWidget());
        QVERIFY(types);
        auto* list = types->findChild<QTreeWidget*>();
        auto* obj = list->findItems("OBJ",Qt::MatchExactly).value(0);
        QVERIFY(obj);
        list->setCurrentItem(obj, 0);
        if (obj->checkState(0) == Qt::Unchecked) QTest::keyClick(list, Qt::Key_Space);
        if (!obj->text(1).isEmpty()) {
          list->setCurrentItem(obj, 1);
          QTimer::singleShot(0, types, [] {
            auto* question = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
            QVERIFY(question);
            QTest::keyClick(question->primary, Qt::Key_Space);
          });
          QTest::keyClick(list, Qt::Key_Space);
        }
        QCOMPARE(obj->checkState(1), Qt::Checked);
        types->accept();
      });
      page->findChild<QPushButton*>("fileTypes")->click();
      for (int i = 0; i < 2; ++i)
        table->topLevelItem(i)->setText(0, table->topLevelItem(i)->text(0).section('\n', 0, 0) +
            "\n" + QDir::toNativeSeparators(options.programHooks.search({},{}).at(i).path));
#ifndef Q_OS_WIN
      page->data.programs[2].path = "/Demo/Resin/resin";
#endif
      table->setCurrentItem(table->topLevelItem(0));
      QTRY_VERIFY(!page->usage->text().contains("Checking"));
      QVERIFY(shot(dialog,"applications-"+theme));
      auto* box = dialog->findChild<QDialogButtonBox*>();
      QVERIFY(box->button(QDialogButtonBox::Apply)->isEnabled());
      box->button(theme == "light" ? QDialogButtonBox::Cancel : QDialogButtonBox::Ok)->click();
    });
    w.findChild<QAction*>("file.settings")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(),90000);
    QCOMPARE(readSettings(dir.path(),options.configDir).data.applications.programs.size(),theme == "light" ? 0u : 3u);
  }
  programs::Picker chooser(&w,options.programHooks,"stl");
  auto* table = chooser.findChild<QTableWidget*>();
  QTRY_COMPARE_WITH_TIMEOUT(table->rowCount(),3,90000);
  table->selectRow(0);
  QVERIFY(!chooser.remember());
  QCOMPARE(chooser.selected().size(),1);
  chooser.findChild<QCheckBox*>()->click();
  QVERIFY(chooser.remember());
}

QString copyFixture(const QString&,const QString&);
bool storageWritable(const QString&);
namespace {
QByteArray readFile(const QString& path) {
  if (path.isEmpty()) return {};
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
}
bool saveFile(const QString& path,const QByteArray& data) {
  QFile f(path);
  return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.flush();
}
QByteArray archives(const QString& library) {
  QDirIterator files(library,{"*.zip"},QDir::Files,QDirIterator::Subdirectories);
  QMap<QString,QByteArray> hashes;
  while (files.hasNext()) {
    const auto path = files.next();
    hashes[path] = QCryptographicHash::hash(readFile(path),QCryptographicHash::Sha256);
  }
  QByteArray all;
  for (const auto& hash : hashes) all += hash;
  return all;
}
QTreeWidgetItem* named(Inspector* pane,QString file) {
  return pane->files->findItems(file,Qt::MatchExactly).value(0);
}
QMenu* fileMenu(Inspector* pane,QString file) {
  auto* target = named(pane,file);
  if (!target) return nullptr;
  auto* files = pane->files;
  files->setCurrentItem(target);
  files->scrollToItem(target);
  emit files->customContextMenuRequested(files->visualItemRect(target).center());
  return qobject_cast<QMenu*>(QApplication::activePopupWidget());
}
QPushButton* visibleButton(QWidget* panel,QString name) {
  for (auto* b : panel->findChildren<QPushButton*>(name))
    if (b->isVisible() && b->isEnabled()) return b;
  return nullptr;
}
QDialog* prompt() {
  auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
  return d && d->objectName() == "fileConfirmation" ? d : nullptr;
}
void answer(bool yes) {
  QTRY_VERIFY_WITH_TIMEOUT(prompt(),90000);
  auto* b = visibleButton(prompt(),yes ? "confirmFileChange" : "cancelFileChange");
  QVERIFY(b);
  b->click();
  QTRY_VERIFY(!prompt());
  QApplication::processEvents();
}
void activate(MainWindow& w, const QString& file) {
  auto* c = w.findChild<Catalog*>();
  w.resize(1220,810);
  w.show();
  QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->model->rowCount() == 1,90000);
  c->selection->setCurrentIndex(c->model->index(0,0),QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
  QTRY_VERIFY_WITH_TIMEOUT(named(c->inspector,file),90000);
  c->inspector->files->setCurrentItem(named(c->inspector,file));
  w.activateWindow();
  c->inspector->files->setFocus();
  QTRY_VERIFY(w.isActiveWindow());
}
void optionsMenu(MainWindow& w, Inspector* pane, QString theme = {}) {
  auto* popup = fileMenu(pane,"tower.lys");
  QVERIFY(popup && popup->actions().size() >= 3);
  auto* sub = popup->actions().at(1)->menu();
  QVERIFY(sub);
  QCOMPARE(popup->actions().front()->text(),"Open");
  QCOMPARE(sub->title(),"Open With");
  QCOMPARE(sub->actions().size(),5);
  QCOMPARE(sub->actions()[0]->text(),"Slicer A (main)");
  QCOMPARE(sub->actions()[1]->text(),"Mesh Editor");
  QCOMPARE(sub->actions()[3]->text(),"Default Application");
  QCOMPARE(sub->actions()[4]->text(),"Choose Application…");
  if (!theme.isEmpty()) {
    popup->setActiveAction(popup->actions()[1]);
    sub->popup(popup->mapToGlobal(QPoint(popup->width(),popup->actionGeometry(popup->actions()[1]).top())));
    QTRY_VERIFY(sub->isVisible());
    const auto a = popup->grab(), b = sub->grab();
    const int y = popup->actionGeometry(popup->actions()[1]).top();
    QPixmap image(a.width()+b.width()+6,qMax(a.height(),b.height()+y));
    image.fill(w.palette().color(QPalette::Window));
    QPainter paint(&image);
    paint.drawPixmap(0,0,a);
    paint.drawPixmap(a.width()+6,y,b);
    paint.end();
    QVERIFY(image.save(scratch()+"/menu-"+theme+".png"));
    sub->close();
  }
  popup->close();
  auto* options = pane == w.findChild<Catalog*>()->inspector ? w.findChild<QToolButton*>("copyOptions") :
                  pane->parent()->findChild<QToolButton*>("copyOptions");
  QVERIFY(options && !options->accessibleName().isEmpty());
  options->click();
  popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
  QVERIFY(popup);
  QCOMPARE(popup->actions().first()->text(),"Check Now");
  QVERIFY(popup->actions().first()->isEnabled());
  popup->close();
}
}  // namespace

void checkCopies(QString scenario) {
  const auto child = scenario == "copyCrash" ? qEnvironmentVariable("AM_COPY_CHILD") : QString{};
  QTemporaryDir dir(scratch()+"/copies-XXXXXX");
  QVERIFY(dir.isValid());
  QVERIFY(child.isEmpty() || QDir::cleanPath(child).startsWith(QDir::cleanPath(scratch())+"/copies-"));
  const auto base = child.isEmpty() ? dir.path() : child;
  const auto lib = base+"/library", report = base+"/report", config = base+"/config";
  const auto file = QStringLiteral("tower.lys");
  const auto editor = qEnvironmentVariable("AM_EDITOR_EXE");
  const auto copyPath = [&] { return QString::fromUtf8(readFile(report)); };
  const auto original = QByteArray("original");
  qputenv("AM_EDITOR_REPORT",report.toUtf8());
  qputenv("AM_EDITOR_MODE",scenario == "copyAdd" ? "new" : scenario == "copyReplace" ? "rename" :
          scenario == "copyMenu" ? "same" : scenario == "copyChecks" ? "" : "edited");
  std::atomic_int calls{0};
  WindowOptions options{base,config,false,{},{}};
  options.initialLibrary = lib;
  options.chooseAssetFiles = [base](bool) { return QStringList{base+"/other.lys"}; };
  options.programHooks.system = [&](const QString& path) {
    if (QDir::fromNativeSeparators(path).startsWith(config+"/open/files/") && readFile(path) == original) ++calls;
    else calls = -100;
    return true;
  };
  options.programHooks.search = [editor](QString type,std::stop_token) {
    return QList<programs::Match>{{"Test editor",editor,{type,"obj"}}};
  };
  if (child.isEmpty()) {
    QVERIFY(!copyFixture(lib,qEnvironmentVariable("AM_VIEWER_IMAGES")).isEmpty());
    auto configData = readSettings(base,config);
    auto& apps = configData.data.applications;
    programs::assign(apps,{"Slicer A",editor,{"lys"}},true);
    programs::assign(apps,{"Mesh Editor",base+"/removed.exe",{"lys"}},false);
    QVERIFY(writeSettings(configData,File::applications).isEmpty());
    if (scenario == "copyConfig") QVERIFY(saveFile(config+"/applications.toml","version = ?"));
    if (scenario == "copyForeign") {
      const auto second = base+"/other";
      QVERIFY(!copyFixture(second,qEnvironmentVariable("AM_VIEWER_IMAGES")).isEmpty());
      for (const auto& root : {lib,second}) {
        am::library::OpenOptions flags;
        flags.mode = am::library::Mode::read_only;
        auto reader = am::library::Library::open(root.toStdU16String(),flags);
        QVERIFY(reader && configData.libraries.connect(*reader));
      }
      QVERIFY(writeSettings(configData,File::libraries).isEmpty());
    }
  }
  const auto zip = archives(lib);
  QVERIFY(!zip.isEmpty());
  if (scenario == "copyCrash" && child.isEmpty()) {
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("AM_COPY_CHILD",base);
    process.setProcessEnvironment(env);
    process.start(QCoreApplication::applicationFilePath(),{scenario});
    QVERIFY(process.waitForFinished(90000));
    QCOMPARE(process.exitCode(),42);
    QCOMPARE(readFile(copyPath()),"edited");
    QCOMPARE(archives(lib),zip);
  }
  const auto open = QStringLiteral("asset.open_copy");
  if (scenario == "copyCrash" && child.isEmpty()) {
    MainWindow restored(options);
    activate(restored,file);
    QTRY_VERIFY_WITH_TIMEOUT(visibleButton(&restored,"discardCopy"),90000);
    QCOMPARE(archives(lib),zip);
    return;
  }
  const bool writable = storageWritable(lib);
  auto window = std::make_unique<MainWindow>(options);
  auto& w = *window;
  activate(w,file);
  if (QTest::currentTestFailed()) return;
  auto* c = w.findChild<Catalog*>();
  auto* pane = c->inspector;
  auto* files = pane->files;
  auto* panel = files->parentWidget();
  auto* copies = w.findChild<WorkingCopies*>();
  QVERIFY(copies);
  auto* action = w.findChild<QAction*>(open);
  QTRY_VERIFY(action && action->isEnabled());
  QCOMPARE(action->shortcut(),QKeySequence("Ctrl+Shift+O"));
  QCOMPARE(w.findChild<QAction*>("asset.check_copy")->shortcut(),QKeySequence("Ctrl+F5"));
  auto* warning = w.findChild<QLabel*>("warning");
  auto* area = panel->findChild<QWidget*>("copyBanner");
  auto button = [&](const QString& name) { return visibleButton(area,name); };
  auto text = [&] {
    for (auto* label : area->findChildren<QLabel*>("copyNotice")) if (label->isVisible()) return label->text();
    return QString{};
  };
  auto focus = [&] { emit qApp->applicationStateChanged(Qt::ApplicationActive); };
  if (scenario == "copyMenu") {
    for (QString theme : {"light","dark"}) {
      w.findChild<QAction*>("theme."+theme)->trigger();
      optionsMenu(w,pane,theme);
    }
    for (bool separate : {false,true}) {
      pane->open(separate);
      auto host = separate ? pane->separate : pane->viewer;
      QVERIFY(host);
      auto* browser = host->findChild<Inspector*>();
      QTRY_VERIFY_WITH_TIMEOUT(named(browser,file),90000);
      optionsMenu(w,browser);
      host->close();
      QTRY_VERIFY(!host || !host->isVisible());
    }
    auto* popup = fileMenu(pane,file);
    QVERIFY(popup);
    popup->actions()[1]->menu()->actions()[3]->trigger();
    popup->close();
    QTRY_COMPARE_WITH_TIMEOUT(calls.load(),1,90000);
    popup = fileMenu(pane,file);
    QVERIFY(popup);
    popup->actions()[1]->menu()->actions()[1]->trigger();
    popup->close();
    QTRY_VERIFY_WITH_TIMEOUT(warning->text().contains("Application not found"),90000);
    QCOMPARE(calls.load(),1);
    popup = fileMenu(pane,file);
    QVERIFY(popup);
    popup->actions()[1]->menu()->actions()[4]->trigger();
    popup->close();
    auto* chooser = w.findChild<programs::Picker*>();
    QVERIFY(chooser);
    auto* table = chooser->findChild<QTableWidget*>();
    QTRY_COMPARE(table->rowCount(),1);
    table->selectRow(0);
    QVERIFY(!chooser->remember());
    chooser->accept();
    QTRY_VERIFY_WITH_TIMEOUT(!copyPath().isEmpty(),90000);
    QCOMPARE(readFile(copyPath()),original);
    QSignalSpy checked(copies,&WorkingCopies::refreshed);
    copies->check(pane);
    QTRY_VERIFY_WITH_TIMEOUT(checked.size(),90000);
    QVERIFY(!area->isVisible());
    QCOMPARE(archives(lib),zip);
    return;
  }
  if (scenario == "copySecurity") {
    auto* popup = fileMenu(pane,"example.cmd.lys");
    QVERIFY(popup);
    popup->actions()[0]->trigger();
    popup->close();
    QVERIFY(warning->text().contains("Export"));
    popup = fileMenu(pane,"example.lys");
    QVERIFY(popup);
    popup->actions()[1]->menu()->actions()[3]->trigger();
    popup->close();
    QTRY_VERIFY_WITH_TIMEOUT(warning->text().contains("This file cannot"),90000);
    QCOMPARE(calls.load(),0);
    action->trigger();
    answer(false);
    QVERIFY(copyPath().isEmpty());
    action->trigger();
    answer(true);
    QTRY_COMPARE_WITH_TIMEOUT(readFile(copyPath()),"edited",90000);
    QCOMPARE(calls.load(),0);
    return;
  }
  if (scenario == "copyConfig") {
    action->trigger();
    QVERIFY(warning->text().contains("Application settings cannot be read"));
    QCOMPARE(calls.load(),0);
    auto* popup = fileMenu(pane,file);
    QVERIFY(popup);
    popup->actions()[1]->menu()->actions().last()->trigger();
    popup->close();
    auto* picker = w.findChild<programs::Picker*>();
    QVERIFY(picker);
    QVERIFY(!picker->findChild<QCheckBox*>()->isEnabled());
    auto* table = picker->findChild<QTableWidget*>();
    QTRY_COMPARE(table->rowCount(),1);
    table->selectRow(0);
    picker->accept();
    QTRY_COMPARE_WITH_TIMEOUT(readFile(copyPath()),"edited",90000);
    focus();
    QTRY_VERIFY_WITH_TIMEOUT(text().contains("Test editor"),90000);
    QCOMPARE(readFile(config+"/applications.toml"),"version = ?");
    QCOMPARE(calls.load(),0);
    return;
  }
  if (scenario == "copyForeign") {
    auto* pool = w.findChild<Connections*>();
    QTRY_COMPARE_WITH_TIMEOUT(pool->available().refs.size(),2u,90000);
    const auto first = c->model->row(0).library;
    const auto before = archives(base+"/other");
    c->searchBar->scope->setCurrentIndex(1);
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 2 && !c->model->busy(),90000);
    const int row = c->model->row(0).library == first ? 1 : 0;
    c->selection->setCurrentIndex(c->model->index(row,0),QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
    QTRY_VERIFY_WITH_TIMEOUT(c->foreignSelection() && named(pane,file),90000);
    files->setCurrentItem(named(pane,file));
    QTRY_VERIFY(action->isEnabled());
    action->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(readFile(copyPath()),"edited",90000);
    focus();
    QTRY_VERIFY_WITH_TIMEOUT(text().contains("Make Library Current"),90000);
    QVERIFY(!button("replaceCopy") && !button("addCopy"));
    QCOMPARE(archives(lib),zip);
    QCOMPARE(archives(base+"/other"),before);
    return;
  }
  if (scenario == "copyModes") {
    w.findChild<QAction*>("library.show_trash")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() && c->model->row(0).title == "Old tower",90000);
    activate(w,"old.lys");
    if (QTest::currentTestFailed()) return;
    action->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(readFile(copyPath()),"edited",90000);
    focus();
    QTRY_VERIFY_WITH_TIMEOUT(text().contains("Trash"),90000);
    QVERIFY(!button("replaceCopy") && !button("addCopy"));
    QCOMPARE(archives(lib),zip);
    w.close();
    window.reset();
    options.safe = true;
    MainWindow safe(options);
    activate(safe,file);
    QVERIFY(!safe.findChild<QAction*>(open)->isEnabled());
    auto* popup = fileMenu(safe.findChild<Catalog*>()->inspector,file);
    QVERIFY(popup && !popup->actions()[0]->isEnabled() && !popup->actions()[1]->isEnabled());
    popup->close();
    QCOMPARE(readFile(copyPath()),"edited");
    return;
  }
  auto setReadOnly = [&](bool active) {
    Snapshot snapshot;
    snapshot.readOnly = active;
    w.findChild<JobCenter*>()->apply(snapshot,true);
    w.findChild<FileActions*>()->refresh();
  };
  if (scenario == "copyChecks") {
    setReadOnly(true);
    QVERIFY(action->isEnabled());
  }
  if (scenario == "copyRestart") {
    // Double-click before the asynchronous preview probe finishes.
    files->setCurrentItem(named(pane,"cover.jpg"));
    emit files->itemDoubleClicked(files->currentItem(),0);
    files->setCurrentItem(named(pane,file));
    QCOMPARE(files->currentItem()->text(0),file);
    const auto pos = files->visualItemRect(files->currentItem()).center();
    QTest::mouseClick(files->viewport(),Qt::LeftButton,{},pos);
    QTest::mouseDClick(files->viewport(),Qt::LeftButton,{},pos);
#ifdef AM_PROJECT_PICTURES
    auto* launch = pane->preview->findChild<QPushButton*>("previewOpen");
    auto* reason = pane->preview->findChild<QLabel*>("previewReason");
    QTRY_VERIFY2_WITH_TIMEOUT(launch->isVisible() && launch->isEnabled(),qPrintable(reason->text()),90000);
    QVERIFY(copyPath().isEmpty());
    QTest::mouseClick(launch,Qt::LeftButton);
#endif
  } else QTest::keyClick(files,Qt::Key_O,Qt::ControlModifier|Qt::ShiftModifier);
  QTRY_VERIFY_WITH_TIMEOUT(!copyPath().isEmpty(),90000);
  const auto path = copyPath();
  QVERIFY(path.startsWith(config+"/open/files/"));
  QCOMPARE(QFileInfo(path).fileName(),file);
  QCOMPARE(archives(lib),zip);
  if (scenario == "copyCrash") std::_Exit(42);
  if (scenario == "copyChecks") {
    QCOMPARE(readFile(path),original);
    const auto local = std::filesystem::path(path.toStdU16String());
    const auto time = std::filesystem::last_write_time(local);
    QVERIFY(saveFile(path,"modified"));
    std::filesystem::last_write_time(local,time);
    QSignalSpy checked(copies,&WorkingCopies::refreshed);
    focus();
    QTRY_VERIFY_WITH_TIMEOUT(!checked.isEmpty(),90000);
    if (std::filesystem::last_write_time(local) == time) QVERIFY(!area->isVisible());
    copies->check(pane);
    QTRY_VERIFY_WITH_TIMEOUT(button("laterCopy"),90000);
    // A real poll may already have restored write access to this synthetic library.
    setReadOnly(true);
    QTRY_VERIFY(text().contains("read-only"));
    QVERIFY(!button("replaceCopy") && !button("addCopy"));
    setReadOnly(false);
    QTRY_VERIFY(button("laterCopy"));
    button("laterCopy")->click();
    QVERIFY(saveFile(path,"different version"));
    focus();
    QTRY_VERIFY_WITH_TIMEOUT(button("discardCopy"),90000);
    button("discardCopy")->click();
    QTRY_VERIFY_WITH_TIMEOUT(prompt(),90000);
    QVERIFY(saveFile(path,"still saving"));
    answer(true);
    QTRY_VERIFY_WITH_TIMEOUT(text().contains("was changed") && button("discardCopy"),90000);
    QCOMPARE(readFile(path),"still saving");
#ifdef Q_OS_WIN
    {
      auto reader = am::paths::open_source(local,false);
      QVERIFY(reader);
      button("discardCopy")->click();
      answer(true);
      QTRY_VERIFY_WITH_TIMEOUT(warning->text().contains("busy"),90000);
    }
    QCOMPARE(readFile(path),"still saving");
#endif
    QCOMPARE(archives(lib),zip);
    return;
  }
  focus();
  QTRY_VERIFY_WITH_TIMEOUT(area->isVisible(),90000);
  QTRY_VERIFY_WITH_TIMEOUT(button("laterCopy"),90000);
  QCOMPARE(helpTopic(button("laterCopy")),"gui/files.md#working-copies");
  QVERIFY(text().contains("Slicer A"));
  QCOMPARE(named(pane,file)->text(3),"Edited copy");
  QCOMPARE(calls.load(),0);
  if (scenario == "copyRestart") {
    button("laterCopy")->click();
    QVERIFY(!area->isVisible());
    QCOMPARE(named(pane,file)->text(3),"Edited copy");
    focus();
    files->setFocus();
    QTest::keyClick(files,Qt::Key_F5,Qt::ControlModifier);
    QTRY_VERIFY_WITH_TIMEOUT(button("laterCopy"),90000);
    button("laterCopy")->click();
    QVERIFY(w.close());
    window.reset();
    MainWindow restored(options);
    activate(restored,file);
    QTRY_VERIFY_WITH_TIMEOUT(visibleButton(&restored,"discardCopy"),90000);
    visibleButton(&restored,"discardCopy")->click();
    answer(false);
    QCOMPARE(readFile(path),"edited");
    visibleButton(&restored,"discardCopy")->click();
    answer(true);
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(path),90000);
    QCOMPARE(archives(lib),zip);
    return;
  }
  if (!writable) {
    QVERIFY(!button("replaceCopy") && !button("addCopy"));
    QVERIFY(text().contains("read-only"));
    return;
  }
  if (scenario == "copyWriting") {
    QTRY_VERIFY_WITH_TIMEOUT(button("replaceCopy"),90000);
    button("replaceCopy")->click();
    QTRY_VERIFY_WITH_TIMEOUT(prompt(),90000);
    QVERIFY(saveFile(path,"intermediate"));
    QTimer save;
    QObject::connect(&save,&QTimer::timeout,&w,[&] {
      QFile output(path);
      if (output.open(QIODevice::Append)) output.write("X");
    });
    save.start(100);
    answer(true);
    QTest::qWait(2500);
    save.stop();
    QCOMPARE(archives(lib),zip);
    QTRY_VERIFY_WITH_TIMEOUT(button("replaceCopy"),90000);
    QCOMPARE(archives(lib),zip);
    return;
  }
  if (scenario == "copyPending") {
    QVERIFY(w.close());
    window.reset();
    auto record = config+"/open/records/"+QFileInfo(path).dir().dirName()+".json";
    // Lose the process after prepare but before enqueue. A different replacement
    // then makes the original result impossible to infer from the current asset.
    const auto id = QFileInfo(path).dir().dirName().toStdString();
    const std::string neighbor = "draft.lys";
    QVERIFY(saveFile(QFileInfo(path).dir().filePath("draft.lys"),"adjacent work"));
    app::copies::Options state{config.toStdU16String()};
    QString job;
    {
      auto service = app::JobService::open(lib.toStdU16String());
      QVERIFY(service);
      auto edited = app::copies::inspect(state,id,app::copies::Scan::full);
      if (!edited) QFAIL(edited.error().message_id.c_str());
      const auto side = std::find_if(edited->files.begin(),edited->files.end(),[&](const auto& entry) {
        return entry.relative == neighbor;
      });
      QVERIFY(side != edited->files.end());
      app::copies::Return request{id,neighbor,side->sha256,app::copies::Action::add,false,true};
      auto prepared = app::copies::prepare(state,service->catalog(),request);
      QVERIFY(prepared && prepared->job_id);
      job = QString::fromStdString(*prepared->job_id);
      am::asset_files::Request external;
      external.asset_id = edited->asset.asset_id;
      external.action = "replace";
      external.yes = true;
      external.target = edited->base;
      QVERIFY(saveFile(base+"/other.lys","independent"));
      external.paths.emplace_back((base+"/other.lys").toStdU16String());
      auto spec = am::asset_files::prepare(service->catalog(),external);
      QVERIFY(spec);
      auto queued = service->enqueue(*spec);
      QVERIFY(queued);
      QVERIFY(service->run({},am::jobs::RunMode::keep_session,queued->job_id));
    }
    const auto after = archives(lib);
    QVERIFY(after != zip);
    auto rows = app::copies::list(state);
    QVERIFY(rows);
    QCOMPARE(rows->size(),1u);
    QVERIFY(!rows->front().issue);
    QCOMPARE(rows->front().pending_job,job.toStdString());
    MainWindow restored(options);
    activate(restored,file);
    auto* banner = restored.findChild<QWidget*>("copyBanner");
    QVERIFY(banner);
    if (!QTest::qWaitFor([&] { return visibleButton(banner,"clearReturn") != nullptr; },90000)) {
      auto* notice = banner->findChild<QLabel*>("copyNotice");
      const auto reason = notice ? notice->text() : restored.findChild<QLabel*>("warning")->text();
      QFAIL(qPrintable("Missing Clear Pending Return. " + reason));
    }
    QVERIFY(!visibleButton(banner,"replaceCopy") && !visibleButton(banner,"addCopy") && !visibleButton(banner,"discardCopy"));
    QTRY_VERIFY(banner->findChild<QLabel*>("copyNotice")->text().contains("Return status unknown"));
    const auto pending = banner->findChild<QLabel*>("copyNotice")->text();
    QVERIFY(pending.contains("Add draft.lys") && pending.contains("tower.lys"));
    QTRY_COMPARE(banner->findChild<QLineEdit*>()->text(),job);
    restored.resizeDocks({restored.findChild<QDockWidget*>("files")},{460},Qt::Horizontal);
    for (QString theme : {"light","dark"}) {
      restored.findChild<QAction*>("theme."+theme)->trigger();
      QVERIFY(shot(restored.findChild<QDockWidget*>("files"),"pending-"+theme));
    }
    visibleButton(banner,"clearReturn")->click();
    answer(false);
    QCOMPARE(QJsonDocument::fromJson(readFile(record)).object()["pending"].toObject()["job"].toString(),job);
    visibleButton(banner,"clearReturn")->click();
    answer(true);
    QTRY_VERIFY_WITH_TIMEOUT(visibleButton(banner,"addCopy"),90000);
    QVERIFY(!visibleButton(banner,"replaceCopy"));
    QVERIFY(QJsonDocument::fromJson(readFile(record)).object()["pending"].isNull());
    QCOMPARE(readFile(path),"edited");
    QCOMPARE(readFile(QFileInfo(path).dir().filePath("draft.lys")),"adjacent work");
    QCOMPARE(archives(lib),after);
    return;
  }
  if (scenario == "copyConflict") {
    QVERIFY(saveFile(base+"/other.lys","independent"));
    w.findChild<QAction*>("asset.replace_file")->trigger();
    answer(true);
    QTRY_VERIFY_WITH_TIMEOUT(archives(lib) != zip,90000);
    if (!QTest::qWaitFor([&] { return text().contains("changed or removed"); },90000)) QFAIL(qPrintable("No conflict. " + text()));
    QVERIFY(!button("replaceCopy"));
    QTRY_VERIFY_WITH_TIMEOUT(button("addCopy"),90000);
    QCOMPARE(readFile(path),"edited");
    return;
  }
  if (scenario == "copyReplace") {
    QCOMPARE(readFile(path),"renamed");
    QTRY_VERIFY_WITH_TIMEOUT(button("replaceCopy"),90000);
    w.resizeDocks({w.findChild<QDockWidget*>("files")},{460},Qt::Horizontal);
    for (QString theme : {"light","dark"}) {
      w.findChild<QAction*>("theme."+theme)->trigger();
      QVERIFY(shot(w.findChild<QDockWidget*>("files"),"edit-"+theme));
      button("replaceCopy")->click();
      QTRY_VERIFY_WITH_TIMEOUT(prompt(),90000);
      QVERIFY(shot(prompt(),"return-"+theme));
      answer(false);
      QCOMPARE(archives(lib),zip);
    }
    button("replaceCopy")->click();
    answer(true);
    QTRY_VERIFY_WITH_TIMEOUT(archives(lib) != zip,90000);
    if (!QTest::qWaitFor([&] { return !area->isVisible(); },90000)) QFAIL(qPrintable("Return not settled. " + text()));
    QCOMPARE(readFile(path),"renamed");
    QVERIFY(saveFile(path,"later version"));
    focus();
    QTRY_VERIFY_WITH_TIMEOUT(button("replaceCopy"),90000);
    return;
  }
  QCOMPARE(scenario,"copyAdd");
  QCOMPARE(readFile(path),original);
  const auto other = QFileInfo(path).dir().filePath("adjacent.stl");
  QCOMPARE(readFile(other),"new");
  QVERIFY(!button("replaceCopy"));
  QVERIFY(text().contains("adjacent.stl"));
  QTRY_VERIFY_WITH_TIMEOUT(button("addCopy"),90000);
  button("addCopy")->click();
  answer(false);
  QCOMPARE(archives(lib),zip);
  QTRY_VERIFY_WITH_TIMEOUT(button("addCopy"),90000);
  button("addCopy")->click();
  answer(true);
  QTRY_VERIFY_WITH_TIMEOUT(named(pane,"adjacent.stl"),90000);
  QTRY_VERIFY_WITH_TIMEOUT(!area->isVisible(),90000);
  QVERIFY(saveFile(other,original));
  focus();
  QTRY_VERIFY_WITH_TIMEOUT(button("addCopy"),90000);
  button("addCopy")->click();
  QTRY_VERIFY_WITH_TIMEOUT(prompt(),90000);
  auto* skip = visibleButton(prompt(),"skipDuplicates");
  QVERIFY(skip);
  skip->click();
  QTRY_VERIFY(warning->text().contains("already in the asset"));
  QCOMPARE(readFile(other),original);
  QTRY_VERIFY_WITH_TIMEOUT(button("discardCopy"),90000);
}
