#include <QStyleOptionButton>
#include <QRadioButton>
#include <QProxyStyle>
#include <QTableWidget>
#ifdef _WIN32
#include <share.h>
#endif
#include "window.hpp"
#include "icons.hpp"

namespace { constexpr int waitMs = 90000; }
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
#include <QActionGroup>
#include <QProcess>
#include <QScrollArea>
#include <QStatusBar>
#include <QUrlQuery>
#include <QOperatingSystemVersion>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QtTest>
#include <QProgressBar>
#include <QRegularExpression>
#include <QTreeWidget>
#include <QListWidget>
#include <QLabel>

#ifdef AM_GUI_CONTAINER
#include "catalog.hpp"
void checkApplicationSearch();
void checkApplicationLaunch();
void checkApplicationPage();
void checkCopies(QString scenario);
void checkDrag(QString scenario);
#include "connections.hpp"
#include "import_dialog.hpp"
#include "am/services/import/run.hpp"
#include <QTabWidget>
#include "help.hpp"
#include "am/foundation/version.hpp"
#include "translations.hpp"
#include <QResource>
#include "palette.hpp"
#include <QDesktopServices>
#include <QTextBrowser>
#include <QTextBlock>
#include <QListView>
#include "inspector.hpp"
#include "file_actions.hpp"
#include <condition_variable>
#include <QMimeData>
#ifdef AM_WITH_RENDER3D
#include "model_panel.hpp"
#include <atomic>
#include <QPointer>
#include <utility>
#include <QElapsedTimer>
#include <algorithm>
#include <cstdint>
bool thumbnailGrid(const QString&, std::uint32_t);
bool thumbnailFixture(const QString&, const QString&);
bool projectFixture(const QString&, bool sensitive = false);
bool surfaceFixture(const QString&, bool obj, bool threeMf);
#include <QWindow>
struct Frames final : model::Renderer {
  int thumbnails = 0;
  am::geometry::UpAxis thumbnailAxis = am::geometry::UpAxis::z;
  void bind(const void*, const model::Scene&) override {}
  void draw(model::Request r, model::Done done) override {
    if (r.thumbnail) {
      ++thumbnails;
      thumbnailAxis = r.axis;
    }
    QTimer::singleShot(0, qApp, [r, done] {
      QImage image(r.pixels, QImage::Format_RGB32);
      image.setDevicePixelRatio(r.ratio);
      image.fill(Qt::darkGray);
      done({image, model::Failure::none, {}});
    });
  }
};
#endif
bool modelFixture(const QString&, const QString&);
QString textFixture(const QString&, const QString&, bool other = false, bool damage = false);
#include "draft_queue.hpp"
#include "source_input.hpp"
bool sourcesFixture(const QString&, const QString&);
#include "bulk_controller.hpp"
#include "job_updates.hpp"
#include "am/application/logging.hpp"
#include "am/application/window_owner.hpp"
#include "job_center.hpp"
#include "am/storage/db/sqlite.hpp"
#include "../unit/fault_vfs.hpp"
#include "tag_manager.hpp"
#include <QCryptographicHash>
#include <QDirIterator>
#include <QTabBar>
#include "am/application/catalog_session.hpp"
bool supportTitle(const QString&, const QString&);
bool previewShapesFixture(const QString&, const QString&);
bool untypedImageFixture(const QString&, const QString&);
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
#include "window_rules.hpp"
#include <QMenu>
#include <QDialog>
#include <QSignalSpy>
#include <QTimer>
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
#include <mutex>
#include <cmath>

bool setFixtureIndex(const QString&, const char*);
bool attentionFixture(const QString&, bool);
QString attentionNoteFixture(const QString&);
bool savedSearchFixture(const QString&);
bool outdateFormats(const QString&);
QString seedFavorites(const QString&);
bool storageWritable(const QString&);
void captureQueuedImport(MainWindow&);
void exerciseImportArchives();
void exerciseIntakeDecisions();
void exerciseIntakeJobs();
void exerciseImportRun();
void exerciseImportRematch();
void exerciseImportMatches();
void exerciseImportLimit();
void exerciseNewLibrary();
void exerciseImportPlan();
void exerciseImportSources();
void exerciseScanJobs();
void exerciseScanHandoff();
void exerciseScanColors();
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
// Compare premultiplied channels even on strokes with no fully opaque pixels.
bool matchesInk(const QImage& image, QColor color) {
  int peak = 0;
  const auto data = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
  for (int y = 0; y < data.height(); ++y)
    for (int x = 0; x < data.width(); ++x) {
      const auto pixel = data.pixel(x, y);
      const int alpha = qAlpha(pixel);
      peak = qMax(peak, alpha);
      if (!alpha) continue;
      color.setAlpha(alpha);
      const auto expected = qPremultiply(color.rgba());
      if (qAbs(qRed(pixel) - qRed(expected)) > 1 || qAbs(qGreen(pixel) - qGreen(expected)) > 1 ||
          qAbs(qBlue(pixel) - qBlue(expected)) > 1) return false;
    }
  return peak >= 128;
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
    if (field == "sources") dialog->findChild<QLineEdit*>("sourceUrl")->setText(value);
    else if (op != "clear") dialog->findChild<QLineEdit*>("editValue")->setText(value);
    if (op == "add" && value == "Workshop") QVERIFY(dialog->grab().save(bulkShots() + "/bulk.png"));
    dialog->findChild<QPushButton*>("formSubmit")->click();
    guard.dismiss();
    if (!answer.isEmpty()) QTimer::singleShot(0, &w, [answer] {
      auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      QVERIFY(box);
      for (auto* b : box->choices->buttons())
        if (b->text().remove('&') == answer) { b->click(); return; }
      box->reject();
      QFAIL("Missing manual write choice");
    });
  });
  action(w, "asset.bulk")->trigger();
  if (answer == "Cancel") return;
  auto* start = [&] { return w.findChild<QPushButton*>("startBulk"); }();
  QTRY_VERIFY_WITH_TIMEOUT((start = w.findChild<QPushButton*>("startBulk")) && start->isEnabled(), waitMs);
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
  QTRY_VERIFY_WITH_TIMEOUT(laidOut(), waitMs);
  QVERIFY(w.grab().save(destination));
}

void editTitle(MainWindow& w, QString text) {
  // The row may still be drawn from before editing became available.
  QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QToolButton*>("edit-title"), waitMs);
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
    auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
    QVERIFY(box);
    if (!shotName.isEmpty()) box->grab().save(qEnvironmentVariable("AM_EDIT_SHOTS") + "/" + shotName + ".png");
    for (auto* button : box->choices->buttons())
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
    auto* dialog = qobject_cast<rules::NameDialog*>(QApplication::activeModalWidget());
    QVERIFY(dialog);
    auto* edit = dialog->findChild<QLineEdit*>("nameInput");
    if (!edit->text().isEmpty()) QCOMPARE(edit->selectedText(), edit->text());
    edit->setText(name);
    dialog->findChild<QPushButton*>("nameAction")->click();
  });
}
void checkDividers(QWidget* form) {
  int count = 0;
  for (auto* frame : form->findChildren<QFrame*>()) {
    if (frame->frameShape() != QFrame::HLine) continue;
    QCOMPARE(frame->foregroundRole(), QPalette::Mid);
    ++count;
  }
  QVERIFY(count > 0);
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
    auto guard = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
    QCOMPARE(dialog->objectName(), "switchWorkspace");
    auto* apply = dialog->findChild<QDialogButtonBox*>()->buttons().first();
    if (apply->text() != "Switch") apply = dialog->findChild<QDialogButtonBox*>()->buttons().last();
    QCOMPARE(apply->text(), "Switch");
    QVERIFY(!apply->isEnabled());
    QCOMPARE(apply->toolTip(), "This workspace is already active.");
    dialog->activateWindow();
    QTRY_VERIFY2_WITH_TIMEOUT(choices->hasFocus(), qPrintable(choices->currentText()), waitMs);
    QTest::keyClick(choices, Qt::Key_Return);
    QVERIFY(dialog->isVisible());
    const int index = choices->findData(name);
    const int steps = index - choices->currentIndex();
    for (int i = 0; i < qAbs(steps); ++i) QTest::keyClick(choices, steps > 0 ? Qt::Key_Down : Qt::Key_Up);
    QCOMPARE(choices->currentIndex(), index);
    QCOMPARE(apply->isEnabled(), steps != 0);
    QTest::keyClick(choices, accept && steps ? Qt::Key_Return : Qt::Key_Escape);
    QVERIFY(!dialog->isVisible());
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
#ifdef AM_WITH_RENDER3D
  struct SurfaceWindow {
    explicit SurfaceWindow(bool useObj = false, bool useThreeMf = false) : obj(useObj), threeMf(useThreeMf) {}
    const bool obj, threeMf;
    const int rows = threeMf ? 5 : obj ? 4 : 3;
    QTemporaryDir dir{qEnvironmentVariable("AM_VIEWER_ROOT") + "/surface-XXXXXX"};
    QString lib = dir.filePath("library");
    Frames frames;
    MainWindow window{startup(dir.path())};
    Catalog* catalog = window.findChild<Catalog*>();
    Inspector* pane = catalog->inspector;
    ModelPanel* panel = pane->preview->findChild<ModelPanel*>();
    ModelView* view = panel->view;
    QLabel* status = panel->findChild<QLabel*>("modelStatus");

    bool open(bool real = false) {
      if (!dir.isValid() || !surfaceFixture(lib,obj,threeMf)) return false;
      if (!real) {
        view->useRenderer(&frames);
        catalog->model->thumbnailRenderer = &frames;
      }
      window.resize(1300,880);
      window.show();
      if (!QTest::qWaitFor([&] { return window.ready(); },90000)) return false;
      window.openLibrary(lib);
      if (!QTest::qWaitFor([&] { return catalog->model->rowCount() == rows; },90000)) return false;
      catalog->setSort(AssetListModel::Title,Qt::AscendingOrder);
      catalog->setSize(192);
      return QTest::qWaitFor([&] { return catalog->model->rowCount() == rows &&
          catalog->model->row(0).title == "A Fluted vessel" &&
          catalog->model->row(2).title == (threeMf ? "C Invalid" : obj ? "C Curves" : "C Point cloud"); },90000);
    }
    QString state() const {
      return QString("ready=%1 rows=%2 file=%3 triangles=%4 status=%5 axis=%6 thumbs=%7")
          .arg(window.ready()).arg(catalog->model->rowCount()).arg(panel->models->currentText())
          .arg(view->scene() ? view->scene()->triangles() : 0).arg(status->text()).arg(panel->code()).arg(frames.thumbnails);
    }
    bool select(int row, const QString& name) {
      chooseRow(catalog,row);
      return QTest::qWaitFor([&] {
        return panel->showModel->isVisible() && panel->models->currentText() == name;
      },90000);
    }
  };
#endif

  bool eventFilter(QObject* watched, QEvent* event) override {
#ifdef AM_GUI_CONTAINER
    if (event->type() == QEvent::Show) {
      if (auto* prompt = qobject_cast<rules::Question*>(watched)) {
        const auto id = prompt->objectName();
        const bool file = id == "fileConfirmation";
        if (id == "openLibraryError") {
          if (!prompt->primary->isDefault()) QTest::qFail("Expected Open Another", __FILE__, __LINE__);
        } else if (!file && id != "moveToTrash" && id != "closeJobs" && id != "saveOrientation" && !prompt->cancelButton->isDefault())
          QTest::qFail(qPrintable("Unsafe initial choice: " + id), __FILE__, __LINE__);
      }
      if (auto* dialog = qobject_cast<QDialog*>(watched); dialog &&
          (qobject_cast<rules::Question*>(dialog) || qobject_cast<rules::NameDialog*>(dialog))) {
        QTimer::singleShot(waitMs, dialog, [dialog] {
          if (!dialog->isVisible()) return;
          QStringList state{dialog->objectName(), dialog->windowTitle()};
          for (auto* label : dialog->findChildren<QLabel*>()) state << label->text();
          for (auto* button : dialog->findChildren<QPushButton*>())
            state << button->text() + (button->isEnabled() ? " enabled" : " disabled");
          QTest::qFail(qPrintable(state.join(" | ")), __FILE__, __LINE__);
          dialog->reject();
        });
      }
    }
#endif
    if (event->type() != QEvent::Paint) return false;
    auto* widget = qobject_cast<QWidget*>(watched);
    if (!widget || !widget->isVisible() || widget->window()->objectName() == "jobTechnical" ||
        widget->window()->windowType() == Qt::ToolTip) return false;
    auto check = [widget](const QString& value) {
      if (value.size() < 36) return;
      static const QRegularExpression uuid(
          "[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}", QRegularExpression::CaseInsensitiveOption);
      auto matches = uuid.globalMatch(value);
      while (matches.hasNext()) {
        const auto match = matches.next();
        if (value.left(match.capturedStart()).endsWith("Unknown asset · ")) continue;
        // The middle-elided path mirrors the actual backup directory name.
        if (auto* path = qobject_cast<QLineEdit*>(widget->parentWidget());
            path && path->objectName() == "restoreSource" && path->text().contains("am-backup-" + match.captured())) continue;
        QString context;
        for (auto* ancestor = widget; ancestor; ancestor = ancestor->parentWidget())
          context += QString::fromLatin1(ancestor->metaObject()->className()) + ":" + ancestor->objectName() + " / ";
        context += value.left(180);
        QTest::qFail(qPrintable(context), __FILE__, __LINE__);
        break;
      }
    };
    if (widget->isWindow()) check(widget->windowTitle());
    if (auto* label = qobject_cast<QLabel*>(widget)) check(label->text());
    if (auto* button = qobject_cast<QAbstractButton*>(widget)) check(button->text());
    if (auto* view = qobject_cast<QAbstractItemView*>(widget->parentWidget());
        view && view->viewport() == widget && view->model()) {
      // Visit painted cells only. Do not load additional catalog pages.
      for (int y = 0; y < widget->height();) {
        int next = y + 12;
        for (int x = 0; x < widget->width();) {
          const auto index = view->indexAt({x, y});
          if (!index.isValid()) { x += 24; continue; }
          const auto rect = view->visualRect(index);
          check(index.data(Qt::DisplayRole).toString());
          x = std::max(x + 1, rect.right() + 1);
          next = std::max(y + 1, rect.bottom() + 1);
        }
        y = next;
      }
    }
    return false;
  }
private slots:
  void initTestCase() {
    qApp->installEventFilter(this);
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
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
  void windowQuestions() {
    using rules::Question;
    const auto name = QString("<b>") + QString(193, 'a') + "</b>";
    for (const auto& id : {"deleteWorkspace", "deleteSearch", "disconnect", "merge", "removeTag",
                           "removeField", "jobCancel", "jobWarning", "clearHistory", "trashConfirm",
                           "closeJobs", "bulkEdit", "draftDecision", "discardImport", "discardAsset",
                           "stopRestore", "fileConfirmation", "saveOrientation"}) {
      const QString key(id);
      const bool safe = key == "closeJobs" || key == "saveOrientation";
      for (int choice = 0; choice < 5; ++choice) {
        Question question(nullptr, key, "Test", QString("Apply to “%1”?").arg(name),
                          {"This cannot be undone."}, "Apply", "Cancel",
                          safe ? Question::Primary : Question::Cancel, "Other");
        question.show();
        QCoreApplication::processEvents();
        auto* label = question.findChild<QLabel*>("questionText");
        QCOMPARE(label->textFormat(), Qt::PlainText);
        QVERIFY(label->text().contains("<b>") && label->text().contains("</b>"));
        QVERIFY(label->text().contains(QChar(0x2026)));
        QVERIFY(label->toolTip().contains(name.toHtmlEscaped()));
        QCOMPARE(label->accessibleName(), QString("Apply to “%1”?").arg(name));
        QCOMPARE(question.defaultButton(), safe ? question.primary : question.cancelButton);
        if (choice == 0) QTest::keyClick(&question, Qt::Key_Return);
        if (choice == 1) QTest::keyClick(&question, Qt::Key_Escape);
        if (choice == 2) question.close();
        if (choice == 3) question.primary->click();
        if (choice == 4) question.alternative->click();
        QVERIFY2(!question.isVisible(), id);
        QCOMPARE(question.result(), choice >= 3 ? choice - 2 : int(choice == 0 && safe));
      }
    }
    // File prompts use the asynchronous production factory and can have a third answer.
    for (const auto& action : {QString("Remove"), QString("Replace"), QString("Open"),
                               QString("Discard Changes"), QString("Clear Pending Return"),
                               QString("Create Asset"), QString("Add Files"), QString("Add"), QString("Save")}) {
      const bool safe = action == "Create Asset" || action == "Add Files" || action == "Add" || action == "Save";
      for (bool duplicate : {false, true}) {
        if (duplicate && (!safe || action == "Save")) continue;
        for (int choice = 0; choice < (duplicate ? 5 : 4); ++choice) {
          auto* prompt = qobject_cast<Question*>(FileActions::confirmation(
              nullptr, action, QString("File “%1”?").arg(name), {"Consequence"}, action, duplicate, safe));
          QVERIFY(prompt);
          int result = -1;
          connect(prompt, &QDialog::finished, this, [&](int answer) { result = answer; });
          prompt->open();
          QCOMPARE(prompt->defaultButton(), safe ? prompt->primary : prompt->cancelButton);
          QCOMPARE(prompt->primary->text(), duplicate ? QString("Skip Duplicates") : action);
          if (choice == 0) QTest::keyClick(prompt, Qt::Key_Return);
          if (choice == 1) QTest::keyClick(prompt, Qt::Key_Escape);
          if (choice == 2) prompt->close();
          if (choice == 3) prompt->primary->click();
          if (choice == 4) prompt->alternative->click();
          QCOMPARE(result, choice >= 3 ? choice - 2 : int(choice == 0 && safe));
        }
      }
    }
  }

  void dialogKeys() {
    // Enter follows the highlighted button, also after the focus moves.
    for (bool alternative : {false, true}) {
      rules::Question question(nullptr, "closeJobs", "Test", "Pause?", {}, "Pause", "Stay",
                               rules::Question::Primary, "Wait");
      question.show();
      QVERIFY(QTest::qWaitForWindowActive(&question));
      const auto highlighted = [&] {
        QStringList names;
        for (auto* b : question.findChildren<QPushButton*>()) if (b->isDefault()) names << b->text();
        return names;
      };
      QCOMPARE(highlighted(), QStringList{"Pause"});
      auto* target = alternative ? question.alternative : question.cancelButton;
      for (int i = 0; i < 3 && QApplication::focusWidget() != target; ++i) QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
      QCOMPARE(QApplication::focusWidget(), target);
      QCOMPARE(highlighted(), QStringList{target->text()});
      QTest::keyClick(target, Qt::Key_Return);
      QVERIFY(!question.isVisible());
      QCOMPARE(question.result(), alternative ? 2 : 0);
    }
    rules::Question wide(nullptr, "closeJobs", "Test", "Pause?", {}, QString(200, 'W'), "Stay",
                         rules::Question::Primary, "Wait");
    QCOMPARE(wide.choices->orientation(), Qt::Vertical);
    rules::NameDialog form(nullptr, "rename", "Rename", "Name", "Rename", "Old", {}, {}, false, false, {});
    form.show();
    QVERIFY(QTest::qWaitForWindowActive(&form));
    auto* edit = form.findChild<QLineEdit*>("nameInput");
    QVERIFY(form.findChild<QPushButton*>("nameAction")->isDefault());
    QTest::keyClicks(edit, "New");
    QTest::keyClick(edit, Qt::Key_Return);
    QVERIFY(!form.isVisible());
    QCOMPARE(form.result(), int(QDialog::Accepted));
    QCOMPARE(edit->text(), "New");
  }

  void nameForms() {
    for (bool strict : {false, true}) {
      rules::NameDialog form(nullptr, "rename", "Rename", "Name", "Rename", "Old", {"Taken"},
                             "Duplicate", strict, false, {});
      form.show();
      auto* edit = form.findChild<QLineEdit*>("nameInput");
      auto* reason = form.findChild<QLabel*>("nameMessage");
      auto* button = form.findChild<QPushButton*>("nameAction");
      QCOMPARE(edit->selectedText(), "Old");
      edit->setText("   ");
      QVERIFY(!button->isEnabled() && !reason->text().isEmpty());
      edit->setText("Taken");
      QCOMPARE(button->isEnabled(), !strict);
      QCOMPARE(reason->text(), "Duplicate");
      QCOMPARE(edit->text(), "Taken");
      edit->setText("Old");
      button->click();
      QVERIFY(!form.isVisible() && form.result() == QDialog::Rejected);
      form.show();
      form.activateWindow();
      QTRY_VERIFY(edit->hasFocus());
      QVERIFY(button->isDefault());
      edit->setText("New");
      QTest::keyClick(edit, Qt::Key_Return);
      QVERIFY(!form.isVisible());
      QCOMPARE(form.result(), int(QDialog::Accepted));
    }
  }

  void windowSettings() {
    QTemporaryDir dir(root + "/preferences-XXXXXX");
    auto options = startup(dir.path());
    MainWindow w(options);
    w.show();
    QTRY_VERIFY2_WITH_TIMEOUT(w.ready(), qPrintable(w.windowTitle()), waitMs);
    for (int step = 0; step < 3; ++step) {
      QTimer::singleShot(0, &w, [step] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        auto guard = qScopeGuard([dialog] { dialog->reject(); });
        auto* general = dialog->findChild<QWidget*>("settingsGeneral");
        auto* timing = general->findChild<QComboBox*>("writeTiming");
        auto* ask = general->findChild<QCheckBox*>("askBeforeTrash");
        QVERIFY(timing && ask);
        QCOMPARE(ask->isChecked(), step != 2);
        auto* pages = dialog->findChild<QListWidget*>();
        pages->setCurrentItem(pages->findItems("General", Qt::MatchExactly).value(0));
        dialog->activateWindow();
        ask->setFocus();
        QTRY_VERIFY2_WITH_TIMEOUT(ask->hasFocus(), qPrintable(dialog->windowTitle()), waitMs);
        QTest::keyClick(ask, Qt::Key_Space);
        QCOMPARE(ask->isChecked(), step == 2);
        QCOMPARE(timing->currentData().toString(), step == 2 ? "manual" : "on_leave");
        timing->setCurrentIndex(step == 2 ? 0 : 1);
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        if (step == 1) {
          auto* apply = buttons->button(QDialogButtonBox::Apply);
          QVERIFY(apply->isEnabled());
          apply->setFocus();
          QTRY_VERIFY2_WITH_TIMEOUT(apply->hasFocus(), qPrintable(dialog->windowTitle()), waitMs);
          QTest::keyClick(apply, Qt::Key_Space);
        }
      });
      action(w, "file.settings")->trigger();
      QCOMPARE(w.settings().data.write_changes, std::string(step ? "manual" : "on_leave"));
      QTRY_VERIFY2_WITH_TIMEOUT(w.ready(), qPrintable(w.windowTitle()), waitMs);
    }
    QVERIFY(!readSettings(dir.path(), options.configDir).data.ask_before_trash);
    QCOMPARE(readSettings(dir.path(), options.configDir).data.write_changes, std::string("manual"));
  }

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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      QCOMPARE(window.settings().data.language, "en");
      QCOMPARE(BulkController::tr("Write changes to %Ln selected assets before continuing?", nullptr, 1),
               "Write changes to 1 selected asset before continuing?");
      QCOMPARE(BulkController::tr("Unwritten changes to %Ln assets will be discarded.", nullptr, 3),
               "Unwritten changes to 3 assets will be discarded.");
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      QCOMPARE(window.statusBar()->currentMessage(), "Restart the program to apply");
      QCOMPARE(window.menuBar()->actions().first()->text(), "&File");
      QCOMPARE(readSettings(dir.path(), options.configDir).data.language, "xx");
    }
    {
      GuiTranslations translations(options);
      MainWindow window(options);
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      auto* menu = submenu(window.menuBar(), "Help");
      QVERIFY(menu);
      QCOMPARE(entries(menu), QStringList({"User Guide", "Keyboard Shortcuts…", "Command Palette…", "What's New",
               "---", "Report a Bug…", "Suggest a Feature…", "Copy Report Template", "---",
               "Message History…", "Export Diagnostics…", "---", "About…"}));
      // Intercept the complete URL before the platform can launch a browser.
      UrlReceiver receiver;
      QDesktopServices::setUrlHandler("https", &receiver, "record");
      const auto reset = qScopeGuard([] { QDesktopServices::unsetUrlHandler("https"); });
      const auto invoke = [&](const QString& name) {
        QTest::keyClick(&window, Qt::Key_H, Qt::AltModifier);
        QTRY_VERIFY(menu->isVisible());
        auto* accessible = QAccessible::queryAccessibleInterface(menu);
        QVERIFY(accessible);
        bool found = false;
        for (int i = 0; i < accessible->childCount(); ++i) {
          auto* child = accessible->child(i);
          if (child && child->role() == QAccessible::MenuItem && child->text(QAccessible::Name) == name)
            found = true;
        }
        QVERIFY2(found, qPrintable(name));
        for (int i = 0; i < menu->actions().size(); ++i) {
          if (menu->activeAction() && menu->activeAction()->text().remove('&') == name) break;
          QTest::keyClick(menu, Qt::Key_Down);
        }
        QVERIFY(menu->activeAction());
        QCOMPARE(menu->activeAction()->text().remove('&'), name);
        QTest::keyClick(menu, Qt::Key_Return);
        QTRY_VERIFY(!menu->isVisible());
      };
      invoke("Report a Bug…");
      invoke("Suggest a Feature…");
      invoke("Copy Report Template");
      QCOMPARE(receiver.opened.size(), 2);
      QString os = "Unknown";
#ifdef Q_OS_WIN
      const auto build = QOperatingSystemVersion::current().microVersion();
      QVERIFY(build > 0);
      os = (build >= 22000 ? "Windows 11 (" : "Windows 10 (") + QString::number(build) + ")";
#elif defined(Q_OS_LINUX)
      os = "Linux";
#endif
      const auto version = QString::fromLatin1(am::kAppVersion);
      for (int i = 0; i < 2; ++i) {
        const auto& url = receiver.opened[i];
        QCOMPARE(url.adjusted(QUrl::RemoveQuery), QUrl("https://github.com/Y2Kill/3D_am/issues/new"));
        const auto fields = QUrlQuery(url).queryItems(QUrl::FullyDecoded);
        QCOMPARE(fields.size(), 3);
        QCOMPARE(fields.value(0), qMakePair(QString("template"), QString(i ? "feature.yml" : "bug.yml")));
        QCOMPARE(fields.value(1), qMakePair(QString("version"), version));
        QCOMPARE(fields.value(2), qMakePair(QString("os"), os));
      }
      QCOMPARE(QApplication::clipboard()->text(),
               QString("AM version: %1\nOS: %2\n\nSteps:\n\nExpected:\n\nActual:\n").arg(version, os));
      QCOMPARE(window.statusBar()->currentMessage(), "Report copied to the clipboard.");
      action(window, "theme.light")->trigger();
      action(window, "help.guide")->trigger();
      auto* help = window.findChild<HelpWindow*>();
      QVERIFY(help && help->isVisible() && !help->isModal());
      auto* browser = help->findChild<QTextBrowser*>();
      auto* list = help->findChild<QListWidget*>();
      auto* input = help->findChild<QLineEdit*>();
      QTRY_COMPARE(help->location(), "gui/index.md");
      QCOMPARE(list->item(1)->text(), "Start");
      QVERIFY(!(list->item(1)->flags() & Qt::ItemIsSelectable));
      QCOMPARE(list->item(2)->text(), "Quick start");
      QSet<QString> paths;
      for (int row = 0; row < list->count(); ++row) {
        const auto path = list->item(row)->data(Qt::UserRole).toString();
        if (path.isEmpty()) continue;
        QVERIFY(!paths.contains(path));
        paths.insert(path);
      }
      for (const auto& file : QDir(base + "gui").entryList({"*.md"}, QDir::Files))
        QVERIFY2(paths.contains("gui/" + file), qPrintable(file));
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      QVERIFY(!readSettings(dir.path(), options.configDir).data.help_geometry.empty());
    }
    const auto saved = read(options.configDir + "/ui.toml");
    QVERIFY(saved.contains("help_geometry"));
    auto safe = options;
    safe.safe = true;
    {
      MainWindow window(safe);
      window.show();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(restored.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
      if (qobject_cast<rules::NameDialog*>(target->window()) || qobject_cast<rules::Question*>(target->window()))
        QCOMPARE(target->window()->focusWidget(), target);
    };
    for (const char* place : {"moveToTrash", "closeJobs", "clearHistory", "jobCancel", "jobWarning", "bulkRetryQuestion", "discardAsset",
                              "stopRestore", "deleteWorkspace", "deleteSearch", "disconnect", "removeTag",
                              "merge", "removeField", "editorDiscardQuestion"}) {
      rules::Question prompt(&window, place, "Question", "Continue?", {}, "Continue");
      prompt.open();
      check(place, prompt.cancelButton);
      prompt.reject();
    }
    for (const char* place : {"saveWorkspace", "renameWorkspace", "saveSearch", "renameSearch",
                              "renameLibrary", "spelling", "renameField"}) {
      rules::NameDialog form(&window, place, "Name", "Name", "Save", {}, {}, {}, false, false, {});
      form.open();
      check(place, form.findChild<QLineEdit*>("nameInput"));
      form.reject();
    }
    window.openLibrary(dir.filePath("missing"));
    QTRY_VERIFY2_WITH_TIMEOUT(window.ready() && window.errorButton->isVisible(),
                              qPrintable(window.errorText), waitMs);
    auto* openingError = window.findChild<rules::Question*>("openLibraryError");
    QVERIFY(openingError);
    check("openLibraryError", openingError->primary);
    QTimer::singleShot(0, openingError, [&] {
      auto* info = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      QVERIFY(info);
      check("libraryErrorDetails", info->cancelButton);
      info->reject();
    });
    QTest::mouseClick(openingError->alternative, Qt::LeftButton);
    QTest::keyClick(openingError, Qt::Key_Escape);
    check("openErrorDetails", window.errorButton);
    for (auto id : {"folderMissing", "noMatches"}) {
      rules::Question info(&window, id, "Job Center", "Unavailable", {}, {}, "Close");
      info.open();
      QCOMPARE(info.findChildren<QPushButton*>().size(), 1);
      check(id, info.cancelButton);
      QTest::keyClick(info.cancelButton, Qt::Key_Escape);
    }
    QTimer::singleShot(0, &window, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      check("switchWorkspace", dialog->findChild<QComboBox*>());
      dialog->reject();
    });
    action(window, "workspace.switch")->trigger();
    window.config.libraries.entries.push_back({"offline", dir.filePath("missing").toStdU16String(), "Unavailable"});
    window.refreshStartList();
    check("startLibraries", window.startLibraries);
    check("startOpen", window.startOpen);
    {
      programs::Hooks hooks;
      hooks.search = [](QString,std::stop_token) { return QList<programs::Match>{}; };
      programs::Picker picker(&window,hooks);
      picker.show();
      check("applicationPicker",picker.findChild<QAbstractItemView*>());
      picker.hide();
      programs::Types types(&window,{},"test");
      types.show();
      check("applicationTypes",types.findChild<QTreeWidget*>());
      rules::Question replace(&types, "replaceFirst", "Change First Application", "Replace?", {}, "Replace");
      replace.show();
      check("replaceFirst", replace.primary);
    }
    QVERIFY(window.startLibraries->item(0)->text().startsWith("Unavailable\n"));
    window.config.libraries.entries.clear();
    window.refreshStartList();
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
    restore->findChild<QStackedWidget*>("restoreSteps")->setCurrentIndex(0);
    restore->findChild<QTreeWidget*>("restoreIssues")->show();
    check("restoreIssues", restore->findChild<QTreeWidget*>("restoreIssues"));
    restore->findChild<QStackedWidget*>("restoreSteps")->setCurrentIndex(1);
    check("showDamaged", restore->findChild<QPushButton*>("showDamaged"));
    restore->findChild<QStackedWidget*>("restoreSteps")->setCurrentIndex(2);
    restore->findChild<QWidget*>("restoreFolderNotice")->show();
    check("restoreFolderNotice", restore->findChild<QPushButton*>("copyRestorePath"));
    restore->close();
    QVERIFY(setFixtureIndex(lib, "PRAGMA user_version=6"));
    window.openLibrary(lib);
    auto* update = window.findChild<QWidget*>("indexUpdate");
    QTRY_VERIFY_WITH_TIMEOUT(update && update->isVisible(), waitMs);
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
    check("exportDiagnostics", exportDialog->findChild<QLineEdit*>("diagnosticFind"));
    exportDialog->close();
    window.openLibrary(lib);
    auto* catalog = window.findChild<Catalog*>();
    QTRY_VERIFY_WITH_TIMEOUT(catalog->model->rowCount(), waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(catalog->searchBar->navigationReady, waitMs);
    auto* assetForm = new NewAsset(window.findChild<FileActions*>());
    assetForm->open();
    check("newAsset", assetForm->title);
    assetForm->reject();
    auto* confirmation = FileActions::confirmation(&window, "Remove File", "Remove this file?", {}, "Remove");
    confirmation->open();
    check("fileConfirmation", confirmation->findChild<QPushButton*>("cancelFileChange"));
    confirmation->reject();
    for (const auto* name : {"preview", "files", "details"}) {
      auto* host = window.findChild<QDockWidget*>(name);
      auto* target = name == QStringLiteral("preview") ? static_cast<QWidget*>(host->findChild<QPushButton*>("panelHelp"))
                                                       : static_cast<QStackedWidget*>(host->widget())->currentWidget();
      check(name, target);
    }
    auto* search = catalog->searchBar->edit;
    search->setText("missing_asset_help_test");
    QTest::keyClick(search, Qt::Key_Return);
    auto* clear = window.findChild<QPushButton*>("clearFilters");
    QTRY_VERIFY_WITH_TIMEOUT(clear->isVisible(), waitMs);
    check("clearFilters", clear);
    clear->click();
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 36, waitMs);
    const auto last = catalog->visibleRange().second;
    int selected = -1;
    for (int i = 0; i <= last; ++i) {
      QTRY_VERIFY_WITH_TIMEOUT(catalog->model->cover(i), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(catalog->inspector->files->topLevelItemCount() > 0, waitMs);
    if (hasImage) {
      QTRY_VERIFY_WITH_TIMEOUT(!preview.isEmpty(), waitMs);
      QTRY_VERIFY2_WITH_TIMEOUT(catalog->model->details(selected), qPrintable(QString::number(selected)), waitMs);
      const auto tag = catalog->model->details(selected)->tags.section(", ", 0, 0);
      QVERIFY(!tag.isEmpty());
      catalog->model->configurePictures({tag.toStdString()});
      auto* show = catalog->inspector->preview->findChild<QWidget*>("imageCanvas")->findChild<QPushButton*>("showSensitive");
      QTRY_VERIFY2_WITH_TIMEOUT(show->isVisible(), qPrintable(tag + window.windowTitle()), waitMs);
      check("showSensitive", show);
      catalog->model->configurePictures({});
    }
    auto* navigation = catalog->searchBar->tree;
    const auto formats = navigation->findItems("Formats", Qt::MatchRecursive | Qt::MatchExactly);
    QVERIFY(!formats.isEmpty());
    formats.first()->setExpanded(true);
    QTRY_VERIFY_WITH_TIMEOUT(!catalog->searchBar->counting, waitMs);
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
    check("catalogCards", catalog->findChild<QToolButton*>("catalogCards"));
    check("catalogTable", catalog->findChild<QToolButton*>("catalogTable"));
    check("thumbnailSize", catalog->findChild<QToolButton*>("thumbnailSize"));
    check("catalogView", catalog->cards);
    check("libraryScope", catalog->searchBar->scope);
    navigation->customContextMenuRequested(navigation->visualItemRect(navigation->topLevelItem(0)).center());
    check("libraryNodeMenu", qobject_cast<QMenu*>(QApplication::activePopupWidget()));
    action(window, "library.properties")->trigger();
    auto* properties = window.findChild<QDialog*>("libraryProperties");
    QVERIFY(properties);
    check("libraryProperties", properties);
    properties->close();
    for (const auto* name : {"Asset", "Library", "Jobs", "Help"}) {
      auto* menu = submenu(window.menuBar(), name);
      QVERIFY(menu);
      menu->popup(window.mapToGlobal(QPoint(80, 20)));
      QVERIFY(menu->grab().save(bulkShots() + "/" + menu->objectName() + ".png"));
      check(menu->objectName(), menu);
      QVERIFY(!menu->isVisible());
    }
    catalog->setTable(true);
    QTRY_VERIFY_WITH_TIMEOUT(catalog->model->details(0), waitMs);
    capture("catalog");
    check("catalogView", catalog->table);
    check("navigation", catalog->searchBar->tree);
    check("searchBar", catalog->searchBar->edit);
    check("facets", window.findChild<QToolButton*>("facet_format"));
    check("facet_tag", window.findChild<QToolButton*>("facet_tag"));
    auto* state = window.findChild<QToolButton*>("facet_state");
    QTRY_VERIFY_WITH_TIMEOUT(state && state->isEnabled(), waitMs);
    check("facet_state", state);
    state->menu()->popup(state->mapToGlobal(QPoint(0, state->height())));
    check("facet_state", state->menu());
    catalog->searchBar->setMaximumWidth(240);
    auto* more = window.findChild<QToolButton*>("facetMore");
    QTRY_VERIFY(more && more->isVisible());
    check("facetMore", more);
    check("sortButton", window.findChild<QToolButton*>("sortButton"));
    catalog->searchBar->setMaximumWidth(QWIDGETSIZE_MAX);
    QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QWidget*>("row-title"), waitMs);
    check("details", window.findChild<QPushButton*>("editDetails"));
    check("row-title", window.findChild<QWidget*>("row-title"));
    check("classificationEditor", window.findChild<QWidget*>("row-tags"));
    check("section-sources", window.findChild<QToolButton*>("section-sources"));
    check("sourceDetails", window.findChild<QWidget*>("sourceDetails"));
    check("section-missing", window.findChild<QToolButton*>("section-missing"));
    action(window, "library.manage")->trigger();
    auto* manager = window.findChild<TagManager*>();
    QVERIFY(manager);
    check("tagManager", manager->findChild<QLineEdit*>("managerSearch"));
    for (const char* id : {"replaceTag", "unifySpelling", "unlink", "category", "editCategory", "chooseInside",
                           "move", "addField", "addOption", "deprecate", "bulkCategoryPicker", "suggestionMenu"}) {
      QDialog dialog(manager);
      dialog.setObjectName(id);
      QLineEdit input(&dialog);
      dialog.open();
      check(id, &input);
      dialog.reject();
    }
    manager->close();
    QTRY_VERIFY(!window.findChild<TagManager*>());
    QTRY_VERIFY(window.findChild<QPushButton*>("editDetails") && window.findChild<QPushButton*>("editDetails")->isEnabled());
    QVERIFY(action(window, "asset.edit_details")->isEnabled());
    action(window, "asset.edit_details")->trigger();
    auto* detailWindow = window.findChild<QWidget*>("detailsWindow");
    QVERIFY(detailWindow);
    check("detailsWindow", detailWindow->findChild<QPushButton*>("editorClose"));
    check("editorSection-authors", detailWindow->findChild<QWidget*>("editorSection-authors"));
    check("editorSection-sources", detailWindow->findChild<QPushButton*>("addSource"));
    check("editorSection-fields", detailWindow->findChild<QWidget*>("editorSection-fields"));
    check("classificationEditor", detailWindow->findChild<QLineEdit*>("tagInput"));
    QVERIFY(detailWindow->close());
    editTitle(window, "Help test");
    auto* drafts = window.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->saving(), waitMs);
    QVERIFY(drafts->hasChanges());
    detailsFill("draft");
    QTimer::singleShot(0, &window, [&] {
      auto* decision = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      QVERIFY(decision);
      check("draftDecision", decision->cancelButton);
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
    checkDividers(backup);
    check("backupDialog", backup->findChild<QLineEdit*>("backupFolder"));
    check("backupAutomatic", backup->findChild<QCheckBox*>("backupAutomatic"));
    backup->close();
    action(window, "library.jobs")->trigger();
    auto* jobs = window.findChild<JobCenter*>();
    QVERIFY(jobs && jobs->isVisible());
    check("jobCenter", jobs->findChild<QLineEdit*>("jobSearch"));
    check("jobFilters", jobs->findChild<QToolButton*>("jobFilter0"));
    check("jobTable", jobs->findChild<QTreeWidget*>("jobTable"));
    // A filesystem without write support opens the library read-only, so a
    // real job cannot run there. Help needs only a selected row.
    window.timer.stop();
    QTRY_VERIFY_WITH_TIMEOUT(!window.polling, waitMs);
    Snapshot finishedJob;
    finishedJob.readOnly = !jobs->writable();
    finishedJob.jobs = std::make_shared<JobSnapshot>();
    am::contracts::JobRecord done;
    done.job_id = "help";
    done.type = "library.verify";
    done.state = am::contracts::JobState::succeeded;
    finishedJob.jobs->order.append("help");
    finishedJob.jobs->entries.insert("help", describeJob(done));
    jobs->apply(finishedJob, true);
    jobs->openCenter("help");
    check("jobMore", jobs->findChild<QToolButton*>("jobMore"));
    jobs->close();
    window.timer.start();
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
      for (auto idButton : {"previousAsset","nextAsset","addFiles"})
        check(idButton,viewer->findChild<QToolButton*>(idButton));
      if (!viewer->isWindow()) check("backToCatalog",viewer->findChild<QPushButton*>("backToCatalog"));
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
            check(static_cast<QScrollArea*>(stack->currentWidget())->widget()->objectName(), pages);
            if (auto* language = stack->currentWidget()->findChild<QComboBox*>("language"))
              check("language", language);
            if (auto* timing = stack->currentWidget()->findChild<QComboBox*>("writeTiming"))
              check("writeTiming", timing);
            if (auto* layout = stack->currentWidget()->findChild<QWidget*>("dockLayout"))
              check("dockLayout", layout->findChild<QCheckBox*>());
            if (auto* blur = stack->currentWidget()->findChild<QCheckBox*>("blurSensitive"))
              check("sensitiveAssets", blur);
            if (auto* preview = stack->currentWidget()->findChild<QWidget*>("settingsPreview"))
              check("settingsPreview", preview->findChild<QComboBox*>());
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
    QVERIFY(attentionFixture(sample, true));
    window.openLibrary(sample);
    QTRY_VERIFY_WITH_TIMEOUT(catalog->model->rowCount() == 4 && drafts->editable(), waitMs);
    int suggested = 0;
    while (suggested < 4 && !catalog->model->row(suggested).suggestions) ++suggested;
    QVERIFY(suggested < 4);
    chooseRow(catalog, suggested);
    QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QPushButton*>("confirmAll"), waitMs);
    check("suggestions", window.findChild<QPushButton*>("confirmAll"));
    check("attentionNote", window.findChild<QLineEdit*>("attentionNote"));
    auto* files = catalog->inspector->files;
    auto* picture = files->findItems("side.png", Qt::MatchExactly).value(0);
    QVERIFY(picture);
    files->setCurrentItem(picture);
    auto* cover = catalog->inspector->preview->findChild<QPushButton*>("setCover");
    // Read-only storage offers no cover change, yet its help stays reachable.
    QTRY_VERIFY(cover && cover->isEnabled() == storageWritable(sample));
    check("setCover", cover);
    files->scrollToItem(picture);
    emit files->customContextMenuRequested(files->visualItemRect(picture).center());
    check("fileMenu", qobject_cast<QMenu*>(QApplication::activePopupWidget()));
    window.findChild<QToolButton*>("copyOptions")->click();
    check("copyMenu", qobject_cast<QMenu*>(QApplication::activePopupWidget()));
    chooseRow(catalog, (suggested + 1) % 4, true);
    QTimer::singleShot(0, &window, [&] {
      auto* editor = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(editor);
      check("bulkEdit", editor->findChild<QComboBox*>("editField"));
      editor->reject();
    });
    action(window, "asset.bulk")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QWidget*>("mixedEditor"), waitMs);
    check("mixedEditor", window.findChild<QLineEdit*>("tagInput"));
    check("bulkSource", window.findChild<QWidget*>("bulkSource")->findChild<QLineEdit*>("sourceName"));
    editSelection(window, "tags", "add", "sample", {}, [&](QWidget* start) {
      check("bulkPlan", start);
      QVERIFY(start->window()->grab().save(bulkShots() + "/review.png"));
    });
    auto* bulk = window.findChild<BulkController*>();
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), 120000);
    check("bulkProgress", window.findChild<QPushButton*>("bulkCancel"));
    window.findChild<QDialog*>("bulkProgress")->close();
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 4, waitMs);
    auto asset = catalog->model->row(0).id;
    QCOMPARE(libraryFixture("--trash-fixture", sample, asset), 0);
    QTRY_VERIFY_WITH_TIMEOUT(catalog->searchBar->navigationReady, waitMs);
    auto items = navigation->findItems("Trash", Qt::MatchRecursive | Qt::MatchExactly);
    QVERIFY(!items.isEmpty());
    QVERIFY(action(window, "library.show_trash")->isEnabled());
    QVERIFY(!action(window, "library.empty_trash")->isEnabled());
    action(window, "library.show_trash")->trigger();
    QCOMPARE(navigation->currentItem(), items.first());
    QCOMPARE(catalog->searchBar->edit->text(), "in:trash");
    QTRY_VERIFY_WITH_TIMEOUT(catalog->model->rowCount() == 1 && action(window, "library.empty_trash")->isEnabled(), waitMs);
    action(window, "library.empty_trash")->trigger();
    QTimer poll;
    bool checked = false;
    connect(&poll, &QTimer::timeout, &window, [&] {
      auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      if (!box || box->objectName() != "trashConfirm") return;
      poll.stop();
      check("trashConfirm", box->cancelButton);
      box->reject();
      checked = true;
    });
    poll.start(10);
    QTRY_VERIFY_WITH_TIMEOUT(checked, waitMs);
#ifdef AM_WITH_RENDER3D
    const auto models = dir.filePath("model-library");
    QVERIFY(modelFixture(models, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    // Keep the fake renderer alive until after the test window closes.
    static Frames frames;
    catalog->model->thumbnailRenderer = &frames;
    window.openLibrary(models);
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 2, waitMs);
    chooseRow(catalog, catalog->model->row(0).title == "Spare part" ? 0 : 1);
    auto* panel = catalog->inspector->preview->findChild<ModelPanel*>();
    QTRY_VERIFY_WITH_TIMEOUT(panel->showModel->isVisible(), waitMs);
    panel->view->useRenderer(&frames);
    panel->showModel->click();
    check("modelPanel", panel->models);
    auto* up = panel->actions->findChild<QToolButton*>("modelUp");
    QTRY_VERIFY_WITH_TIMEOUT(up->isEnabled(), waitMs);
    check("modelUp", up);
    check("fitModel", panel->actions->findChild<QToolButton*>("fitModel"));
#endif
    const auto notes = dir.filePath("notes");
    QVERIFY(!textFixture(notes,qEnvironmentVariable("AM_VIEWER_IMAGES")).isEmpty());
    window.openLibrary(notes);
    QTRY_VERIFY2_WITH_TIMEOUT(catalog->model->rowCount() == 2 &&
                              (catalog->model->row(0).title == "Workshop helmet" ||
                               catalog->model->row(1).title == "Workshop helmet"),
                              qPrintable(QString::number(catalog->model->rowCount())),waitMs);
    chooseRow(catalog,catalog->model->row(0).title == "Workshop helmet" ? 0 : 1);
    auto* notesPane = catalog->inspector;
    auto* reader = notesPane->preview->findChild<QPlainTextEdit*>("textReader");
    QTRY_COMPARE_WITH_TIMEOUT(notesPane->files->topLevelItemCount(),10,waitMs);
    notesPane->files->setCurrentItem(notesPane->files->findItems("README.txt",Qt::MatchExactly).value(0));
    QTRY_VERIFY2_WITH_TIMEOUT(!reader->toPlainText().isEmpty(),qPrintable(notesPane->heading->text()),waitMs);
    check("textReader",reader);
    check("modeText",notesPane->preview->findChild<QToolButton*>("modeText"));
    check("textControls",notesPane->preview->findChild<QComboBox*>("texts"));
    notesPane->files->setCurrentItem(notesPane->files->findItems("saved.lys",Qt::MatchExactly).value(0));
    auto* savedCaption = notesPane->preview->findChild<QLabel*>("projectCaption");
    QTRY_VERIFY2_WITH_TIMEOUT(savedCaption->isVisible(),qPrintable(notesPane->heading->text()),waitMs);
    check("projectCaption",savedCaption);
    notesPane->files->setCurrentItem(notesPane->files->findItems("assembly.pdf",Qt::MatchExactly).value(0));
    check("previewOpen",notesPane->preview->findChild<QPushButton*>("previewOpen"));
    const auto emptyLib = dir.filePath("empty");
    initLibrary(emptyLib);
    window.openLibrary(emptyLib);
    auto* emptyImport = window.findChild<QPushButton*>("emptyImport");
    QTRY_VERIFY_WITH_TIMEOUT(emptyImport && emptyImport->isVisible(), waitMs);
    check("emptyImport", emptyImport);
    emptyImport->click();
    auto* importing = window.findChild<ImportDialog*>();
    QVERIFY(importing);
    check("importDialog", importing->findChild<QPushButton*>("addFolders"));
    QFile source(dir.filePath("gear.obj"));
    QVERIFY(source.open(QIODevice::WriteOnly));
    source.write("v 1 2 3");
    source.close();
    importing->addSources({source.fileName()});
    importing->findChild<QPushButton*>("importScan")->click();
    auto* sources = importing->findChild<QTreeWidget*>("sourceTree");
    QTRY_VERIFY_WITH_TIMEOUT(sources->isVisible(), waitMs);
    auto* scanDock = window.findChild<QDockWidget*>("jobs");
    scanDock->show();
    scanDock->raise();
    check("importScanRow", scanDock->findChild<QPushButton*>("showImportScan"));
    check("importReview", sources);
    check("importDecision", importing->findChild<QPushButton*>("skipImport"));
    auto* scanMore = importing->findChild<QPushButton*>("scanDetails");
    scanMore->show();
    check("scanDetails", scanMore);
    scanMore->hide();
    QTimer::singleShot(0, &window, [&] {
      auto* question = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      QVERIFY(question);
      check("discardImport", question->defaultButton());
      question->reject();
    });
    importing->findChild<QPushButton*>("newScan")->click();
    importing->hide();
    QTimer::singleShot(0, &window, [&] {
      auto* about = window.findChild<QDialog*>("aboutDialog");
      QVERIFY(about);
      const auto close = qScopeGuard([about] { about->reject(); });
      auto* summary = about->findChild<QLabel*>("aboutSummary");
      auto* licenses = about->findChild<QPushButton*>("aboutLicenses");
      auto* notices = about->findChild<QTextBrowser*>("aboutNotices");
      QVERIFY(summary && licenses && notices);
      QVERIFY(summary->text().contains(QString::fromLatin1(am::kAppVersion)));
      QVERIFY(summary->text().contains(QString::fromLatin1(qVersion())));
      QVERIFY(summary->text().contains("GPL-3.0-only") && summary->text().contains("without warranty"));
      QVERIFY(summary->text().contains(QDir::toNativeSeparators(window.settings().displayPath)));
      QVERIFY(summary->textInteractionFlags().testFlag(Qt::TextSelectableByMouse));
      QVERIFY(about->grab().save(shots + "/about.png"));
      QTest::keyClick(about->findChild<QPushButton*>("copyAbout"), Qt::Key_Space);
      const auto copied = QApplication::clipboard()->text();
      QVERIFY(copied.contains("OS:") && copied.contains(qVersion()) && !copied.contains("Settings:"));
      check("aboutDialog", licenses);
      licenses->click();
      QVERIFY(notices->isVisible() && !notices->toPlainText().isEmpty());
    });
    action(window, "help.about")->trigger();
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
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
    const auto tools = toolbar->actions();
    QCOMPARE(tools.size(), 5);
    QVERIFY(tools[2]->isSeparator());
    QCOMPARE(tools, QList<QAction*>({action(window, "file.import"), action(window, "asset.new"), tools[2],
                                     action(window, "workspace.switch"), action(window, "tools.palette")}));
    for (const auto* tool : tools)
      if (!tool->isSeparator()) QVERIFY(window.registry().find(tool->objectName().toStdString()));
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
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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

  void sensitiveSettings() {
    app::UserConfig data;
    const std::string old = "version=1\ntheme='light'\nworkspace='Default'\nlibrary_id=''\n";
    QVERIFY(app::parse_config(File::ui, old, data));
    QVERIFY(!data.blur_sensitive && data.sensitive_tags == std::vector<std::string>{"nsfw"});
    QVERIFY(app::parse_config(File::ui, old + "[sensitive_assets]\nblur='yes'\ntags=[4]", data));
    QVERIFY(!data.blur_sensitive && data.sensitive_tags == std::vector<std::string>{"nsfw"});
    const auto custom = old + "[sensitive_assets]\nblur=true\ntags=['ＮＳＦＷ','  nsfw ','  ']\nextra=42";
    QVERIFY(app::parse_config(File::ui, custom, data, true));
    QVERIFY(data.blur_sensitive && data.sensitive_tags == std::vector<std::string>{"ＮＳＦＷ"});
    data.sensitive_tags.clear();
    auto serialized = app::format_config(File::ui, data, custom);
    QVERIFY(serialized && serialized->find("extra = 42") != std::string::npos);
    QVERIFY(app::parse_config(File::ui, *serialized, data) && data.sensitive_tags.empty());
    QTemporaryDir dir(root + "/sensitive-settings-XXXXXX");
    auto options = startup(dir.path());
    MainWindow w(options);
    w.show();
    QTRY_VERIFY2_WITH_TIMEOUT(w.ready(), qPrintable(w.windowTitle()), waitMs);
    auto* toggle = action(w, "view.blur_sensitive");
    QVERIFY(toggle && toggle->isEnabled() && toggle->isCheckable() && !toggle->isChecked() && toggle->shortcut().isEmpty());
    QTimer::singleShot(0, &w, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto close = qScopeGuard([dialog] { dialog->reject(); });
      auto* nav = dialog->findChild<QListWidget*>();
      nav->setCurrentRow(2);
      auto* section = dialog->findChild<QWidget*>("sensitiveAssets");
      QVERIFY(section && section->isVisible());
      auto* edit = section->findChild<QLineEdit*>("tagInput");
      auto* apply = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Apply);
      auto* blur = section->findChild<QCheckBox*>("blurSensitive");
      QTest::keyClick(blur, Qt::Key_Space);
      auto* remove = section->findChild<QPushButton*>("chipAction");
      QVERIFY(remove);
      QCOMPARE(remove->parentWidget()->parentWidget(), edit->parentWidget());
      QTest::keyClick(remove, Qt::Key_Space);
      QVERIFY(section->findChild<QLabel*>("noSensitiveTags")->isVisible());
      edit->setFocus();
      QTest::keyClicks(edit, "Wood");
      QTest::keyClick(edit, Qt::Key_Return);
      QVERIFY(edit->text().isEmpty() && dialog->isVisible() && !toggle->isChecked());
      QTest::keyClicks(edit, "oak");
      QVERIFY(apply->isEnabled());
      QTest::keyClick(apply, Qt::Key_Space);
      QVERIFY(toggle->isChecked());
      QTest::keyClick(blur, Qt::Key_Space);
    });
    action(w, "file.settings")->trigger();
    QVERIFY(toggle->isChecked());
    const std::vector<std::string> expected{"Wood","oak"};
    QCOMPARE(w.settings().data.sensitive_tags, expected);
    toggle->trigger();
    QVERIFY(!w.settings().data.blur_sensitive);
    // On Windows an open reader can prevent QSaveFile from replacing ui.toml.
    QTRY_VERIFY2_WITH_TIMEOUT(w.ready(), qPrintable(w.windowTitle() + " " + options.configDir), waitMs);
    const auto saved = readSettings(options.executableDir, options.configDir);
    QCOMPARE(saved.data.sensitive_tags, expected);
    QVERIFY(!saved.data.blur_sensitive);
  }

  void viewMenu() {
    QTemporaryDir dir(root + "/view-XXXXXX");
    for (bool extend : {false, true}) {
      auto options = startup(dir.path());
      if (extend) options.addCommands = [](auto& registry) {
        am::contracts::Command extra;
        extra.id = "test.search";
        extra.title = "Extension";
        extra.group = "Search";
        extra.run = [](const auto&) -> am::Result<std::string> { return std::string("{}"); };
        QVERIFY(registry.add(extra));
        extra.id = "test.panel";
        extra.title = "Extra";
        extra.group = "View/Panels";
        extra.run = [](const auto&) -> am::Result<std::string> { return std::string("{}"); };
        QVERIFY(registry.add(std::move(extra)));
      };
      MainWindow window(options);
      window.show();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      QCOMPARE(entries(window.menuBar()),
               QStringList({"File", "Edit", "View", "Library", "Asset", "Jobs", "Workspace", "Search", "Help"}));
      auto* edit = submenu(window.menuBar(), "Edit");
      auto* library = submenu(window.menuBar(), "Library");
      auto* asset = submenu(window.menuBar(), "Asset");
      auto* file = submenu(window.menuBar(), "File");
      auto* view = submenu(window.menuBar(), "View");
      QVERIFY(edit && library && asset && file && view);
      QCOMPARE(entries(edit), QStringList({"Edit Details…", "Make Library Current and Edit", "Edit Selected Assets…",
               "---", "Mark for Attention", "Clear Attention Mark", "Copy ID", "---", "Write Changes", "Discard Changes"}));
      QCOMPARE(entries(library), QStringList({"Connect Library…", "Rename…", "Properties", "---",
               "Manage Tags  Categories…", "---", "Verify", "Back Up Library…", "Restore…", "---", "Show Trash", "Empty Trash…"}));
      QCOMPARE(entries(asset), QStringList({"New Asset…", "---", "Open", "Open in New Window",
               "---", "Add Files…", "Export Selected Assets…", "---", "Move to Trash"}));
      QCOMPARE(entries(submenu(window.menuBar(), "Jobs")), QStringList({"Job Center…", "Show Pending Decisions"}));
      QVERIFY(window.QWidget::actions().contains(action(window, "asset.set_cover")));
      for (auto* menu : {edit, library, asset})
        for (auto* item : menu->actions())
          if (!item->isSeparator()) {
            QCOMPARE(item->isVisible(), item != action(window, "asset.switch_edit") && item != action(window, "asset.clear_mark") &&
                                         item != action(window, "asset.bulk"));
            QCOMPARE(item->isEnabled(), item == action(window, "library.connect") || item == action(window, "library.restore"));
          }
      QVERIFY(!action(window, "file.import")->isEnabled());
      QCOMPARE(entries(view), QStringList({"Cards", "Table", "---", "Card Fields", "Columns…", "Thumbnail Size",
                                           "Sort By", "Blur Sensitive Assets", "---", "Panels", "Toolbar", "Theme"}));
      auto* panels = submenu(view, "Panels");
      auto* theme = submenu(view, "Theme");
      QVERIFY(panels && theme);
      QStringList expected{"Navigation", "Preview", "Files", "Details", "Jobs"};
      if (extend) expected << "Extra";
      QCOMPARE(entries(panels), expected);
      QCOMPARE(entries(theme), QStringList({"System", "Light", "Dark"}));
      auto* choices = theme->actions().first()->actionGroup();
      QVERIFY(choices && choices->isExclusive() && choices->checkedAction());
      for (auto* item : theme->actions()) QCOMPARE(item->actionGroup(), choices);
      auto ids = [](QMenu* menu) {
        QStringList items;
        for (const auto* entry : menu->actions()) items << (entry->isSeparator() ? "|" : entry->objectName());
        return items;
      };
      QCOMPARE(ids(file), QStringList({"library.new", "file.open", "|", "file.import", "|", "file.settings", "|", "file.exit"}));
      QCOMPARE(ids(submenu(window.menuBar(), "Workspace")), QStringList({"workspace.switch", "|", "workspace.save_current",
               "workspace.save", "workspace.rename", "workspace.delete", "|", "workspace.reset", "workspace.default"}));
      QStringList search{"search.focus", "search.build", "search.copy", "|", "search.save", "search.set",
                         "search.rename", "search.remove"};
      if (extend) search << "test.search";
      QCOMPARE(ids(submenu(window.menuBar(), "Search")), search);
      QCOMPARE(action(window, "search.formats")->text().remove('&'), "Update Format Data");
      QSet<QAction*> visible;
      auto collect = [&](auto&& self, QWidget* parent) -> void {
        for (auto* a : parent->actions()) {
          if (a->menu()) self(self, a->menu());
          else if (!a->isSeparator()) { QVERIFY(!visible.contains(a)); visible.insert(a); }
        }
      };
      collect(collect, window.menuBar());
      for (const auto* command : window.registry().all()) {
        auto* a = action(window, command->id.c_str());
        QVERIFY2(a && (visible.contains(a) || window.QWidget::actions().contains(a)), command->id.c_str());
      }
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

  void diagnosticPreview() {
    QTemporaryDir dir(qEnvironmentVariable("AM_DIAGNOSTIC_ROOT") + "/preview-XXXXXX");
    QVERIFY(dir.isValid());
    auto options = startup(dir.path());
    options.noLog = true;
#ifdef Q_OS_WIN
    QFontDatabase::addApplicationFont(QStandardPaths::locate(QStandardPaths::FontsLocation, "consola.ttf"));
#endif
    options.logDir = dir.filePath("logs");
    QVERIFY(QDir().mkpath(options.logDir));
    const auto log = options.logDir + "/am-20261229T091500Z-4120.jsonl";
    const auto user = qgetenv("USER");
    const auto host = qgetenv("HOSTNAME");
    const auto restore = qScopeGuard([=] {
      if (user.isNull()) qunsetenv("USER");
      else qputenv("USER", user);
      if (host.isNull()) qunsetenv("HOSTNAME");
      else qputenv("HOSTNAME", host);
    });
    qputenv("USER", "UserCanary");
    qputenv("HOSTNAME", "HostCanary");
    const auto now = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toUtf8();
    const auto prefix = QByteArray("{\"ts\":\"") + now + "\",\"level\":\"info\",\"event\":\"";
    QVERIFY(write(log, prefix + "app.start\",\"component\":\"UserCanary HostCanary\",\"path\":\"C:/PrivateCanary/item\"}\n" +
                       prefix + "library.open\",\"title\":\"NameCanary\"}\nbroken\n"));
    MainWindow window(options);
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 60000);
    action(window, "help.diagnostics")->trigger();
    auto* dialog = window.findChild<QDialog*>("exportDiagnostics");
    QVERIFY(dialog);
    auto* files = dialog->findChild<QListWidget*>("diagnosticFiles");
    auto* text = dialog->findChild<QListView*>("diagnosticText");
    auto* find = dialog->findChild<QLineEdit*>("diagnosticFind");
    auto* period = dialog->findChild<QComboBox*>("diagnosticPeriod");
    auto* status = dialog->findChild<QLabel*>("diagnosticResult");
    auto* save = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save);
    auto* next = dialog->findChild<QPushButton*>("diagnosticNext");
    auto* library = dialog->findChild<QCheckBox*>("diagnosticLibrary");
    QVERIFY(files && text && find && period && status && save && next && library);
    auto state = [&] {
      return QString("Result=%1 files=%2 lines=%3 save=%4 next=%5").arg(status->text())
          .arg(files->count()).arg(text->model()->rowCount()).arg(save->isEnabled()).arg(next->isEnabled());
    };
    QTRY_VERIFY2_WITH_TIMEOUT(dialog->isActiveWindow(), qPrintable(state()), 60000);
    QCOMPARE(period->currentIndex(), 2);
    QVERIFY(!library->isChecked() && !library->isEnabled());
    period->setCurrentIndex(3);
    period->setCurrentIndex(0);
    const auto target = dir.filePath("result.zip");
    QString choice;
    window.options.chooseDiagnosticZip = [&](QString) { return choice; };
    find->setText("library.open");
    QVERIFY(!save->isEnabled());
    QTRY_VERIFY2_WITH_TIMEOUT(save->isEnabled(), qPrintable(state()), 60000);
    QCOMPARE(files->count(), 1);
    QCOMPARE(find->text(), "library.open");
    QVERIFY(!QFileInfo::exists(target));
    period->setCurrentIndex(2);
    find->setFocus();
    find->selectAll();
    QTRY_VERIFY2_WITH_TIMEOUT(files->count() == 2, qPrintable(state()), 60000);
    QCOMPARE(find->selectedText(), "library.open");
    files->setCurrentRow(1);
    QCOMPARE(text->model()->rowCount(), 2);
    QVERIFY(!files->item(1)->text().contains("Canary"));
    QTest::keyClick(find, Qt::Key_Return);
    QTRY_VERIFY2_WITH_TIMEOUT(next->isEnabled() && text->currentIndex().row() == 1, qPrintable(state()), 60000);
    text->setFocus();
    QTest::keyClick(text, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(text, Qt::Key_C, Qt::ControlModifier);
    const auto copied = QApplication::clipboard()->text();
    QVERIFY2(copied.contains("app.start") && copied.contains("library.open"), qPrintable(copied));
    QVERIFY(!copied.contains("Canary"));
    QVERIFY(copied.contains("<user>") && copied.contains("<host>"));
    QVERIFY(copied.contains("<path:") && copied.contains("<name:"));
    find->setText("Canary");
    next->click();
    QTRY_VERIFY2_WITH_TIMEOUT(next->isEnabled(), qPrintable(state()), 60000);
    QCOMPARE(text->selectionModel()->selectedRows().size(), 2);
    find->clear();
    QToolTip::hideText();
    text->clearSelection();
    text->horizontalScrollBar()->setValue(0);
    QVERIFY(!QFileInfo::exists(target));
    save->click();
    QVERIFY(!QFileInfo::exists(target));
    const auto originalSize = dialog->size();
    dialog->resize(dialog->minimumSizeHint());
    QCoreApplication::processEvents();
    qInfo() << "Diagnostic minimum" << dialog->size();
    QVERIFY(text->viewport()->height() >= text->fontMetrics().height());
    QVERIFY(files->viewport()->width() > 0);
    dialog->resize(originalSize);
    for (const auto& theme : {"light", "dark"}) {
      action(window, theme == QString("light") ? "theme.light" : "theme.dark")->trigger();
      QCoreApplication::processEvents();
      QCOMPARE(dialog->palette().window().color().lightness() < 128, theme == QString("dark"));
      QVERIFY(dialog->grab().save(qEnvironmentVariable("AM_DIAGNOSTIC_ROOT") + "/" + theme + ".png"));
    }
    choice = target;
    QCOMPARE(files->currentRow(), 1);
    dialog->findChild<QPushButton*>("diagnosticRefresh")->click();
    QTRY_VERIFY2_WITH_TIMEOUT(save->isEnabled(), qPrintable(state()), 60000);
    QCOMPARE(files->currentRow(), 1);
    QCOMPARE(text->model()->rowCount(), 2);
    QVERIFY(QFile::remove(log));
    save->click();
    QTRY_VERIFY2_WITH_TIMEOUT(status->text().startsWith("ZIP saved."), qPrintable(state()), 60000);
    const auto saved = read(target);
    QVERIFY(saved.startsWith("PK"));
    QVERIFY(write(target, "old"));
    save->click();
    QTRY_VERIFY2_WITH_TIMEOUT(save->isEnabled(), qPrintable(state()), 60000);
    QVERIFY2(status->text().startsWith("ZIP saved."), qPrintable(state()));
    QCOMPARE(read(target), saved);
    choice = dir.filePath("missing/bad.zip");
    save->click();
    QTRY_VERIFY2_WITH_TIMEOUT(save->isEnabled(), qPrintable(state()), 60000);
    QVERIFY(!status->text().startsWith("ZIP saved."));
    dialog->close();
  }

  void diagnosticReplacement() {
    QTemporaryDir dir(root + "/replace-XXXXXX");
    QVERIFY(dir.isValid());
    const auto zip = dir.filePath("report.zip");
    app::DiagnosticPackage package;
    package.files["diagnostics.json"] = "{}";
    app::DiagnosticOptions options;
    options.output = zip.toStdU16String();
    for (int step = 0; step < 5; ++step) {
      QVERIFY(write(zip, "original"));
      auto snapshot = app::diagnostic_replacement(options);
      QVERIFY(snapshot);
      options.replacement = *snapshot;
      options.before_publish = [&](const auto& temporary) {
        if (step == 0) throw std::runtime_error("Before publication");
        if (step == 1) QVERIFY(write(zip, "changed contents"));
        if (step == 2) QVERIFY(QFile::remove(zip));
        if (step == 3) QVERIFY(QFile::remove(QString::fromStdU16String(temporary.u16string())));
        if (step == 4) {
          QVERIFY(QFile::rename(zip, dir.filePath("moved")));
          QVERIFY(write(zip, "replaced"));
        }
      };
      QVERIFY(!app::save_diagnostics(package, options));
      if (step == 2) QVERIFY(!QFile::exists(zip));
      else QCOMPARE(read(zip), QByteArray(step == 1 ? "changed contents" : step == 4 ? "replaced" : "original"));
      QVERIFY(QDir(dir.path()).entryList({".am-diag-*"}, QDir::Files | QDir::Hidden).isEmpty());
    }
    options.log_directory = dir.path().toStdU16String();
    QVERIFY(!app::diagnostic_replacement(options));
    options.log_directory.reset();
    QVERIFY(write(dir.filePath("am-library.toml"), "synthetic"));
    QVERIFY(!app::diagnostic_replacement(options));
  }

  void diagnosticLibrary() {
    QTemporaryDir dir(qEnvironmentVariable("AM_DIAGNOSTIC_ROOT") + "/library-XXXXXX");
    QVERIFY(dir.isValid());
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("library");
    QVERIFY(am::library::Library::init(options.initialLibrary.toStdU16String()));
    MainWindow window(options);
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready() && window.hasLibrary(), 60000);
    action(window, "help.diagnostics")->trigger();
    auto* dialog = window.findChild<QDialog*>("exportDiagnostics");
    QVERIFY(dialog);
    auto* files = dialog->findChild<QListWidget*>("diagnosticFiles");
    auto* library = dialog->findChild<QCheckBox*>("diagnosticLibrary");
    auto* status = dialog->findChild<QLabel*>("diagnosticResult");
    auto* save = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save);
    window.options.chooseDiagnosticZip = [&](QString) { return dir.filePath("archive.zip"); };
    QVERIFY(library->isChecked());
    QTRY_VERIFY2_WITH_TIMEOUT(save->isEnabled(), qPrintable(status->text()), 60000);
    QVERIFY(files->item(1)->text().contains("library.json"));
    window.openLibrary(dir.filePath("missing"));
    QTRY_VERIFY2_WITH_TIMEOUT(window.findChild<rules::Question*>("openLibraryError"), qPrintable(window.errorText), waitMs);
    QTest::keyClick(window.findChild<rules::Question*>("openLibraryError"), Qt::Key_Escape);
    QTRY_VERIFY2_WITH_TIMEOUT(!save->isEnabled() && status->text().contains("Refresh"),
                              qPrintable(status->text()), 60000);
    QVERIFY(files->item(1)->text().contains("library.json"));
    library->click();
    QTRY_VERIFY2_WITH_TIMEOUT(save->isEnabled(), qPrintable(status->text()), 60000);
    QVERIFY(files->findItems("library.json", Qt::MatchContains).isEmpty());
    save->click();
    dialog->close();
    QTRY_VERIFY2_WITH_TIMEOUT(QFileInfo::exists(dir.filePath("archive.zip")),
                              qPrintable(window.statusBar()->currentMessage()), 60000);
  }

  void diagnosticLargeFile() {
    const auto base = qEnvironmentVariable("AM_DIAGNOSTIC_ROOT");
    QTemporaryDir dir(base + "/large-XXXXXX");
    QVERIFY(dir.isValid());
    auto options = startup(dir.path());
    options.noLog = true;
    options.safe = true;
    const bool measure = qEnvironmentVariableIsSet("AM_DIAG_MEASURE");
    options.logDir = measure ? base + "/logs" : dir.path();
    if (!measure) {
      const auto huge = QByteArray(512 * 1024, 'x');
      QVERIFY(write(dir.filePath("am-20261229T091500Z-4120.jsonl"),
                    "{\"ts\":\"2099-01-01T00:00:00Z\",\"event\":\"" + huge + "lastX\"}\n"));
    }
    MainWindow window(options);
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), 60000);
    QElapsedTimer timer;
    timer.start();
    qint64 previous = 0, longest = 0;
    QTimer pulse;
    auto tick = [&] {
      const auto now = timer.elapsed();
      longest = std::max(longest, now - previous);
      previous = now;
    };
    connect(&pulse, &QTimer::timeout, &window, tick);
    pulse.start(10);
    action(window, "help.diagnostics")->trigger();
    auto* dialog = window.findChild<QDialog*>("exportDiagnostics");
    QVERIFY(dialog);
    auto* files = dialog->findChild<QListWidget*>("diagnosticFiles");
    auto* view = dialog->findChild<QListView*>("diagnosticText");
    auto* status = dialog->findChild<QLabel*>("diagnosticResult");
    auto* next = dialog->findChild<QPushButton*>("diagnosticNext");
    auto state = [&] {
      return QString("Result=%1 files=%2 lines=%3 next=%4").arg(status->text()).arg(files->count())
          .arg(view->model()->rowCount()).arg(next->isEnabled());
    };
    QTRY_VERIFY2_WITH_TIMEOUT(files->count() > 1, qPrintable(state()), 180000);
    const auto prepared = timer.elapsed();
    files->setCurrentRow(1);
    QCoreApplication::processEvents();
    tick();
    const auto opened = timer.elapsed();
    dialog->findChild<QLineEdit*>("diagnosticFind")->setText("lastX");
    next->click();
    QTRY_VERIFY2_WITH_TIMEOUT(next->isEnabled() && view->currentIndex().isValid(), qPrintable(state()), 60000);
    QCOMPARE(view->currentIndex().row(), view->model()->rowCount() - 1);
    QVERIFY(view->horizontalScrollBar()->value() > 0);
    const auto searched = timer.elapsed();
    for (int i = 0; i <= 20; ++i) {
      auto* scroll = measure ? view->verticalScrollBar() : view->horizontalScrollBar();
      scroll->setValue(int(qint64(scroll->maximum()) * i / 20));
      view->viewport()->repaint();
      QCoreApplication::processEvents();
      tick();
    }
    qInfo() << "Diagnostics ms: prepare" << prepared << "open" << opened - prepared
            << "search" << searched - opened << "scroll" << timer.elapsed() - searched << "max gap" << longest;
    dialog->close();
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      QVERIFY(!readSettings(dir.path(), options.configDir).data.logging_enabled);
      action(window, "help.history")->trigger();
      auto* history = window.findChild<QDialog*>("messageHistory");
      QVERIFY(history && !history->isModal());
      for (int i = 0; i < 501; ++i) window.statusBar()->showMessage(QString("History entry %1").arg(i));
      auto* list = history->findChild<QListWidget*>();
      QCOMPARE(list->count(), 500);
      QVERIFY(list->item(499)->text().endsWith("info  History entry 1"));
      list->setCurrentRow(0);
      history->findChild<QPushButton*>("copyMessages")->click();
      QVERIFY(QApplication::clipboard()->text().endsWith("History entry 500"));
      list->scrollToItem(list->item(100), QAbstractItemView::PositionAtTop);
      const auto old = list->itemAt(2, 2);
      QVERIFY(old);
      window.statusBar()->showMessage("More");
      QCOMPARE(list->itemAt(2, 2), old);
      QCOMPARE(list->count(), 500);
      action(window, "help.diagnostics")->trigger();
      auto* dialog = window.findChild<QDialog*>("exportDiagnostics");
      QVERIFY(dialog);
      const auto zip = dir.filePath("report.zip");
      window.options.chooseDiagnosticZip = [zip](QString) { return zip; };
      auto* buttons = dialog->findChild<QDialogButtonBox*>();
      buttons->button(QDialogButtonBox::Close)->click();
      QVERIFY(!QFile::exists(zip));
      action(window, "help.diagnostics")->trigger();
      dialog = window.findChild<QDialog*>("exportDiagnostics");
      QVERIFY(dialog);
      window.options.chooseDiagnosticZip = [zip](QString) { return zip; };
      auto* result = dialog->findChild<QLabel*>("diagnosticResult");
      auto* save = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save);
      QTRY_VERIFY2_WITH_TIMEOUT(save->isEnabled(), qPrintable(result->text()), 60000);
      save->click();
      QTRY_VERIFY2_WITH_TIMEOUT(result->text().startsWith("ZIP saved."), qPrintable(result->text()), 60000);
      QVERIFY(read(zip).startsWith("PK"));
    }
    const auto before = logs.entryList();
    run({"--safe-mode"});
    QCOMPARE(logs.entryList(), before);
    const auto overrideDir = dir.filePath("override");
    run({"--safe-mode", "--log-dir", overrideDir});
    QCOMPARE(QDir(overrideDir).entryList({"*.jsonl"}, QDir::Files).size(), 1);
  }

  void applicationSearch() { checkApplicationSearch(); }
  void applicationLaunch() { checkApplicationLaunch(); }
  void applicationPage() { checkApplicationPage(); }
  void dragSelection() { checkDrag("selection"); }
  void dragFiles() { checkDrag("files"); }
  void dragCancel() { checkDrag("cancel"); }
  void dragReturn() { checkDrag("return"); }
  void dragRefusal() { checkDrag("refusal"); }
  void dragLarge() { checkDrag("large"); }
  void copyMenu() { checkCopies("copyMenu"); }
  void copyReplace() { checkCopies("copyReplace"); }
  void copyAdd() { checkCopies("copyAdd"); }
  void copyPending() { checkCopies("copyPending"); }
  void copyRestart() { checkCopies("copyRestart"); }
  void copyConflict() { checkCopies("copyConflict"); }
  void copyModes() { checkCopies("copyModes"); }
  void copyCrash() { checkCopies("copyCrash"); }
  void copySecurity() { checkCopies("copySecurity"); }
  void copyChecks() { checkCopies("copyChecks"); }
  void copyForeign() { checkCopies("copyForeign"); }
  void copyConfig() { checkCopies("copyConfig"); }
  void copyWriting() { checkCopies("copyWriting"); }
  void serviceWindows() {
    QTemporaryDir dir(root + "/service-XXXXXX");
    QVERIFY(dir.isValid());
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("PrivateCanary");
    QVERIFY(am::library::Library::init(options.initialLibrary.toStdU16String()));
    MainWindow window(options);
    window.show();
    QTRY_VERIFY2_WITH_TIMEOUT(window.ready() && window.hasLibrary(), qPrintable(window.windowTitle()), waitMs);
    const auto shots = qEnvironmentVariable("AM_SERVICE_SHOTS");
    const auto original = QApplication::font();
    auto restore = qScopeGuard([&] { QApplication::setFont(original); });
    for (bool large : {false, true}) {
      auto font = original;
      if (large) font.setPointSizeF(font.pointSizeF() > 0 ? font.pointSizeF() * 1.5 : 18.);
      QApplication::setFont(font);
      QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        auto close = qScopeGuard([dialog] { dialog->reject(); });
        auto* nav = dialog->findChild<QListWidget*>();
        const auto normal = dialog->size();
        for (bool minimum : {false, true}) {
          if (minimum) dialog->resize(1, 1);
          nav->setFocus();
          QTest::keyClick(nav, Qt::Key_Home);
          QApplication::processEvents();
          const auto width = dialog->width();
          for (int i = 0; i < nav->count(); ++i) {
            if (i) QTest::keyClick(nav, Qt::Key_Down);
            QApplication::processEvents();
            QCOMPARE(nav->currentRow(), i);
            const auto name = nav->currentItem()->text();
            QCOMPARE(dialog->width(), width);
            for (auto* area : dialog->findChildren<QAbstractScrollArea*>()) {
              if (area->window() != dialog || !area->isVisible()) continue;
              auto* bar = area->horizontalScrollBar();
              const auto state = QString("%1 %2 wide, %3 %4 pixels hidden, font %5")
                  .arg(name).arg(width).arg(area->metaObject()->className()).arg(bar->maximum()).arg(font.pointSizeF());
              QVERIFY2(!bar->maximum(), qPrintable(state));
            }
            if (!shots.isEmpty()) {
              const auto file = shots + "/" + name + (large ? "-large" : "") + (minimum ? "-min" : "") + ".png";
              QVERIFY(dialog->grab().save(file));
            }
          }
          auto* search = dialog->findChild<QLineEdit*>("commandSearch");
          search->setFocus();
          QTest::keyClicks(search, "xyzzy");
          dialog->resize(normal);
          QApplication::processEvents();
          QCOMPARE(search->text(), "xyzzy");
          QVERIFY(search->hasFocus());
          search->clear();
        }
      });
      action(window, "file.settings")->trigger();
    }
    QApplication::setFont(original);
    const auto id = window.libraryId.toStdString();
    window.libraryProperties(id);
    auto* box = window.findChild<QDialog*>("libraryProperties");
    QVERIFY(box);
    box->close();
    QTRY_VERIFY2_WITH_TIMEOUT(!window.findChild<QDialog*>("libraryProperties"), "Properties still open", waitMs);
    window.config.libraries.entries.push_back({"offline", dir.filePath("PrivatePath").toStdU16String(), "PrivateName"});
    window.connections->sync(window.config.libraries);
    QTRY_VERIFY2_WITH_TIMEOUT(!window.connections->opening("offline"),
                              qPrintable(window.connections->reason("offline")), waitMs);
    const auto reason = window.connections->reason("offline");
    QVERIFY(!reason.isEmpty());
    window.libraryProperties("offline");
    box = window.findChild<QDialog*>("libraryProperties");
    QVERIFY(box);
    QTest::keyClick(box->findChild<QPushButton*>("copyProperties"), Qt::Key_Space);
    const auto copied = QApplication::clipboard()->text();
    QCOMPARE(copied, "Access: " + reason);
    QVERIFY(!copied.contains("Private") && !copied.contains(dir.path()));
    box->close();
    window.config.libraries.entries.pop_back();
    window.connections->sync(window.config.libraries);

    auto checkAccess = [&](MainWindow& owner, const QString& expected) {
      QTRY_VERIFY2_WITH_TIMEOUT(!owner.findChild<QDialog*>("libraryProperties") && !owner.jobsWindow->hasWork(),
                                qPrintable(owner.windowTitle()), waitMs);
      owner.libraryProperties(id);
      auto* dialog = owner.findChild<QDialog*>("libraryProperties");
      QVERIFY(dialog);
      auto* access = dialog->findChild<QLabel*>("libraryAccess");
      auto* size = dialog->findChild<QLabel*>("librarySize");
      QTRY_VERIFY2_WITH_TIMEOUT(size->property("complete").toBool(), qPrintable(access->text() + " " + size->text()), waitMs);
      QCOMPARE(access->text(), expected);
      QTest::keyClick(dialog->findChild<QPushButton*>("copyProperties"), Qt::Key_Space);
      const auto details = QApplication::clipboard()->text();
      QVERIFY(details.contains("Access: " + expected) && !details.contains("Private") && !details.contains(dir.path()));
      dialog->close();
    };
    options.safe = true;
    {
      MainWindow safe(options);
      safe.show();
      QTRY_VERIFY2_WITH_TIMEOUT(safe.ready() && safe.hasLibrary(), qPrintable(safe.windowTitle()), waitMs);
      checkAccess(safe, "Read-only");
    }
    if (storageWritable(options.initialLibrary)) {
      am::library::OpenOptions opts;
      opts.mode = am::library::Mode::read_write;
      opts.capabilities.emplace().mode = am::repository::StorageMode::full;
      auto writer = am::library::Library::open(options.initialLibrary.toStdU16String(), opts);
      QVERIFY(writer);
      checkAccess(window, "Busy");
    }
  }

  void settingsDialog() {
    QTemporaryDir dir(root + "/dialog-XXXXXX");
    const auto options = startup(dir.path());
    MainWindow window(options);
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
        QCOMPARE(pages->currentItem()->text(), cancel ? "Keyboard" : "General");
        pages->setCurrentItem(pages->findItems("Appearance", Qt::MatchExactly).first());
        auto* theme = dialog->findChild<QStackedWidget*>()->currentWidget()->findChild<QComboBox*>();
        QVERIFY(theme && theme->isVisible() && theme->isEnabled());
        QCOMPARE(theme->currentData().toString(), cancel ? "light" : "system");
        theme->setCurrentIndex(theme->findData("dark"));
        shellShot(*dialog, "appearance");
        QVERIFY(theme->width() <= theme->sizeHint().width());
        pages->setCurrentItem(pages->findItems("Libraries",Qt::MatchExactly).value(0));
        QVERIFY(dialog->findChild<QLabel*>("emptyLibraries")->isVisible());
        pages->setCurrentItem(pages->findItems("Keyboard",Qt::MatchExactly).value(0));
        QVERIFY(dialog->findChild<QKeySequenceEdit*>()->isVisible());
        dialog->findChild<QDialogButtonBox*>()->button(cancel ? QDialogButtonBox::Cancel : QDialogButtonBox::Ok)->click();
      });
      settings->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      QVERIFY(action(window, cancel ? "theme.light" : "theme.dark")->isChecked());
      QCOMPARE(readSettings(dir.path(), options.configDir).data.theme, std::string(cancel ? "light" : "dark"));
      action(window, "theme.light")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.ready() && window.hasLibrary(), waitMs);
    for (const bool reset : {false, true}) {
      QTimer::singleShot(0, [reset] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
        QCOMPARE(dialog->findChild<QListWidget*>()->currentItem()->text(), "Keyboard");
        auto* page = dialog->findChild<QWidget*>("settingsKeyboard");
        QVERIFY(page && page->isVisible());
        auto* tree = page->findChild<QTreeWidget*>();
        QVERIFY(tree && tree->isVisible());
        QCOMPARE(tree->findItems("View / Panels / Details", Qt::MatchExactly).size(), 1);
        QCOMPARE(tree->findItems("View / Toolbar", Qt::MatchExactly).size(), 1);
        for (int i = 0; i < tree->topLevelItemCount(); ++i)
          if (tree->topLevelItem(i)->data(0, Qt::UserRole) == "file.open") tree->setCurrentItem(tree->topLevelItem(i));
        auto* search = page->findChild<QLineEdit*>("commandSearch");
        search->setFocus();
        QTest::keyClick(search, Qt::Key_Q, Qt::ControlModifier);
        QCOMPARE(search->text(), "Ctrl+Q");
        QTest::keyClick(search, Qt::Key_Return);
        QVERIFY(dialog->isVisible());
        search->clear();
        for (int i = 0; i < tree->topLevelItemCount(); ++i)
          if (tree->topLevelItem(i)->data(0, Qt::UserRole) == "file.open") tree->setCurrentItem(tree->topLevelItem(i));
        if (!reset) {
          auto* input = dialog->findChild<QKeySequenceEdit*>();
          input->setFocus();
          QTest::keyClick(input, Qt::Key_Q, Qt::ControlModifier);
        }
        for (auto* button : dialog->findChildren<QPushButton*>())
          if (button->text() == (reset ? "Reset" : "Assign")) button->click();
        if (!reset) {
          QVERIFY(tree->currentItem()->text(2).contains("Also used by"));
          QVERIFY(!tree->findItems("Not active. Used by", Qt::MatchContains, 2).isEmpty());
          shot(*dialog, "shortcuts");
          shellShot(*dialog, "keyboard");
        }
        dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
      });
      action(window, "tools.shortcuts")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
        QCOMPARE(tree->findItems("View / Toolbar", Qt::MatchExactly).size(), 1);
        QCOMPARE(tree->findItems("Help / Command Palette…", Qt::MatchExactly).size(), 1);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      const auto lib = dir.filePath("library");
      initLibrary(lib);
      window.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(window.ready() && window.hasLibrary(), waitMs);
      QVERIFY(!action(window, "workspace.delete")->isEnabled());
      QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QLabel*>("emptyCatalog")->isVisible(), waitMs);
      // Use bounds that accommodate Default with its toolbar and all docks.
      const auto workspaceSize = QSize(720, 720).expandedTo(window.minimumSize());
      auto* navigation = window.findChild<QDockWidget*>("navigation");
      navigation->setFloating(true);
      action(window, "view.details")->trigger();
      action(window, "view.toolbar")->trigger();
      input("Studio");
      action(window, "workspace.save")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      const auto file = options.configDir + "/workspaces.toml";
      QVERIFY(!read(file).contains("geometry"));
      QVERIFY(write(file, read(file) + "\ngeometry = 'obsolete'\nextra = 42\n"));
      QVERIFY(writeSettings(window.settings(), File::workspaces).isEmpty());
      QVERIFY(!read(file).contains("geometry"));
      QVERIFY(read(file).contains("extra = 42"));
      window.setGeometry(QRect(QPoint(40, 50), workspaceSize));
      const auto bounds = window.geometry();
      navigation->setFloating(false);
      action(window, "view.details")->trigger();
      const auto before = snapshot(options.configDir);
      switchTo(window, "Studio", false);
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    }
    MainWindow window(options);
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    QCOMPARE(window.settings().data.active, std::string("Studio 2"));
    QVERIFY(window.findChild<QDockWidget*>("navigation")->isFloating());
    QVERIFY(window.findChild<QDockWidget*>("details")->isHidden());
    QVERIFY(window.findChild<QToolBar*>()->isHidden());
    QTimer::singleShot(0, [] {
      auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      box->primary->click();
    });
    action(window, "workspace.delete")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    QVERIFY(window.settings().data.spaces.empty());
    QVERIFY(!action(window, "workspace.delete")->isEnabled());
    auto settings = window.settings();
    settings.data.active = "Bad";
    settings.data.spaces.emplace("Bad", app::Workspace{"AAAA", "cards", true});
    QVERIFY(writeSettings(settings, File::workspaces).isEmpty());
    QVERIFY(writeSettings(settings, File::ui).isEmpty());
    MainWindow broken(options);
    QTRY_VERIFY_WITH_TIMEOUT(broken.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(legacy.ready(), waitMs);
      const auto lib = dir.filePath("library");
      initLibrary(lib);
      legacy.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(legacy.ready() && legacy.hasLibrary(), waitMs);
      // Reproduce the pre-T-098 layout with both corners assigned to Jobs.
      legacy.setCorner(Qt::BottomRightCorner, Qt::BottomDockWidgetArea);
      legacy.findChild<QToolBar*>("mainToolbar")->hide();
      input("Legacy");
      action(legacy, "workspace.save")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(legacy.ready(), waitMs);
      QVERIFY(legacy.close());
    }
    QVERIFY(write(options.configDir + "/ui.toml",
                  "version=1\ntheme='light'\nworkspace='Legacy'\nlibrary_id=''\n"));
    MainWindow win(options);
    win.resize(1120, 760);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    win.openLibrary(dir.filePath("library"));
    QTRY_VERIFY_WITH_TIMEOUT(win.ready() && win.hasLibrary(), waitMs);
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
        QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
        bar->show();
        action(win, "workspace.reset")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
        verify(left, side);
        QVERIFY(!bar->isVisible());
        QVERIFY(win.grab().save(shots + QString("/docks-%1-%2.png").arg(left).arg(side)));
      }
    }
    QVERIFY(win.close());
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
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
        const auto lib = dir.filePath("library");
        initLibrary(lib);
        window.openLibrary(lib);
        QTRY_VERIFY_WITH_TIMEOUT(window.ready() && window.hasLibrary(), waitMs);
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QLabel*>("emptyCatalog")->isVisible(), waitMs);
        if (maximized) {
          window.showMaximized();
          QTRY_VERIFY(window.isMaximized());
          QCoreApplication::processEvents();
        }
        auto* dock = window.findChild<QDockWidget*>("navigation");
        const auto original = dock->width();
        window.resizeDocks({dock}, {original + 74}, Qt::Horizontal);
        QTRY_VERIFY(dock->width() > original + 10);
        input("Dock test");
        action(window, "workspace.save")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(next.ready(), waitMs);
      MainWindow again(options);
      again.showOnStartup();
      QTRY_VERIFY_WITH_TIMEOUT(again.ready(), waitMs);
      const auto* restored = again.findChild<QDockWidget*>("navigation");
      QTRY_VERIFY(qAbs(restored->width() - unsaved) <= 2);
      action(again, "workspace.reset")->trigger();
      QTRY_VERIFY(qAbs(restored->width() - savedWidth) <= 2);
    }
  }

  void userDockSizes() {
    for (const bool tabs : {false, true}) {
      QTemporaryDir dir(root + "/user-docks-XXXXXX");
      QVERIFY(dir.isValid());
      const auto options = startup(dir.path());
      const auto lib = dir.filePath("library");
      initLibrary(lib);
      MainWindow window(options);
      window.resize(1100, 700);
      window.show();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      window.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(window.ready() && window.hasLibrary(), waitMs);
      auto* nav = window.findChild<QDockWidget*>("navigation");
      auto* preview = window.findChild<QDockWidget*>("preview");
      auto* files = window.findChild<QDockWidget*>("files");
      auto* details = window.findChild<QDockWidget*>("details");
      auto report = [&](const char* step) {
        qInfo() << (tabs ? "tabs" : "column") << step << "window" << window.size() << "nav" << nav->width()
                << "right" << preview->size() << files->size() << details->size() << "automatic" << window.automaticDocks;
      };
      window.showMaximized();
      QTRY_VERIFY(window.isMaximized());
      QTest::qWait(200);
      report("maximized");
      if (tabs) {
        window.tabifyDockWidget(preview, files);
        window.tabifyDockWidget(preview, details);
        preview->raise();
        QTest::qWait(50);
        report("tabbed");
      }
      window.showNormal();
      QTRY_VERIFY(!window.isMaximized());
      QTest::qWait(200);
      report("normal");
      const auto drag = [&](QPoint from, int dx) {
        // No hover first: a quick press comes before the cursor changes its shape.
        qInfo() << "cursor" << window.cursor().shape();
        QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, from);
        QMouseEvent move(QEvent::MouseMove, from + QPoint(dx, 0), window.mapToGlobal(from + QPoint(dx, 0)),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &move);
        QTest::qWait(50);
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, from + QPoint(dx, 0));
        QTest::qWait(50);
      };
      drag({nav->geometry().right() + 3, nav->geometry().center().y()}, 60);
      report("left dragged");
      drag({preview->geometry().left() - 3, preview->geometry().center().y()}, -50);
      report("right dragged");
      const int left = nav->width(), right = preview->width();
      window.showMaximized();
      QTRY_VERIFY(window.isMaximized());
      QTest::qWait(200);
      report("maximized again");
      QVERIFY(qAbs(nav->width() - left) <= 2 && qAbs(preview->width() - right) <= 2);
      window.showNormal();
      QTest::qWait(200);
      report("normal again");
      window.resize(window.width() + 170, window.height() + 40);
      QTest::qWait(200);
      report("resized");
      QVERIFY(qAbs(nav->width() - left) <= 2 && qAbs(preview->width() - right) <= 2);
      QVERIFY(!window.capture().automatic_docks);
    }
  }

  void windowGeometry() {
    QTemporaryDir dir(root + "/geometry-XXXXXX");
    QVERIFY(dir.isValid());
    auto options = startup(dir.path());
    const auto screen = QApplication::primaryScreen()->availableGeometry();
    {
      MainWindow small(options);
      small.show();
      QTRY_VERIFY_WITH_TIMEOUT(small.ready(), waitMs);
      small.setMinimumSize(1, 1);
      small.resize(2, 2);
      QVERIFY(small.close());
      MainWindow enlarged(options);
      enlarged.show();
      QTRY_VERIFY_WITH_TIMEOUT(enlarged.ready(), waitMs);
      QTRY_VERIFY(enlarged.width() >= enlarged.menuBar()->sizeHint().width());
      QVERIFY(enlarged.height() >= enlarged.findChild<QToolButton*>("openLibrary")->sizeHint().height() * 3);
      QVERIFY(enlarged.close());
    }
    const QRect normal(screen.topLeft() + QPoint(40, 60), QSize(680, 420));
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      window.setGeometry(normal);
      QTRY_COMPARE(window.geometry(), normal);
      QVERIFY(window.close());
    }
    const auto ui = options.configDir + "/ui.toml";
    QVERIFY(read(ui).contains("window_geometry"));
    {
      MainWindow next(options);
      next.show();
      QTRY_VERIFY_WITH_TIMEOUT(next.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(safe.ready(), waitMs);
      QVERIFY(!safe.isMaximized());
      QVERIFY(safe.geometry() != normal);
      QVERIFY(safe.close());
      options.safe = false;
    }
    QCOMPARE(snapshot(options.configDir), saved);
    {
      MainWindow next(options);
      next.show();
      QTRY_VERIFY_WITH_TIMEOUT(next.ready(), waitMs);
      QTRY_VERIFY(next.isMaximized());
      next.showNormal();
      QTRY_COMPARE(next.geometry(), normal);
      next.move(QApplication::primaryScreen()->virtualGeometry().bottomRight() + QPoint(100, 100));
      QVERIFY(!screen.intersects(next.frameGeometry()));
      QVERIFY(next.close());
    }
    MainWindow visible(options);
    visible.show();
    QTRY_VERIFY_WITH_TIMEOUT(visible.ready(), waitMs);
    QTRY_VERIFY(screen.contains(visible.frameGeometry().center()));
    QVERIFY(visible.findChild<QLabel*>("warning")->text().isEmpty());
    qInfo() << "Available screen" << screen << "restored frame" << visible.frameGeometry();
  }

  void keyboardJourney() {
    extern void exerciseKeys();
    exerciseKeys();
  }
  void editAssetScreens() {
    extern void exerciseAssetEdits(bool);
    exerciseAssetEdits(false);
  }
  void editAssetPlans() {
    extern void exerciseAssetEdits(bool);
    exerciseAssetEdits(true);
  }
  void managerScreens() {
    loadHanFont();
    extern void exerciseManager();
    exerciseManager();
  }
  void historyEligibility() {
    QTemporaryDir dir(root + "/eligibility-XXXXXX");
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    auto catalog = am::catalog::Catalog::open(lib.toStdU16String());
    QVERIFY(catalog);
    auto& store = catalog->job_store();
    using State = am::contracts::JobState;
    auto compare = [&](bool expected) {
      auto all = store.list();
      QVERIFY(all);
      JobSnapshot snapshot;
      for (const auto& record : *all)
        snapshot.entries.insert(QString::fromStdString(record.job_id), describeJob(record));
      std::vector<std::string> ids;
      auto preview = store.clean_history(am::contracts::HistoryPolicy::preview, &ids);
      QVERIFY(preview);
      QCOMPARE(!ids.empty(), expected);
      QCOMPARE(hasClearableJobs(snapshot), !ids.empty());
    };
    compare(false);
    auto excluded = store.enqueue({"import.run"});
    QVERIFY(excluded && store.transition(excluded->job_id, State::queued, State::cancelled));
    compare(false);
    auto bad = store.enqueue({"library.verify"});
    am::contracts::JobPatch patch;
    patch.result_json = R"({"corrupt":1})";
    QVERIFY(bad && store.transition(bad->job_id, State::queued, State::running));
    QVERIFY(store.transition(bad->job_id, State::running, State::succeeded, patch));
    compare(false);
    auto parent = store.enqueue({"library.verify"});
    QVERIFY(parent);
    auto child = store.enqueue({"library.verify", "{}", parent->job_id});
    QVERIFY(child);
    QVERIFY(store.transition(parent->job_id, State::queued, State::running));
    QVERIFY(store.transition(parent->job_id, State::running, State::succeeded));
    compare(false);
    QVERIFY(store.transition(child->job_id, State::queued, State::cancelled));
    compare(true);
  }

  void generalPass() {
    QTemporaryDir dir(root + "/general-XXXXXX");
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("library");
    QVERIFY(viewerFixture(options.initialLibrary, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow w(options);
    w.show();
    auto* c = w.catalog;
    auto* bar = w.statusBar();
    auto* label = w.findChild<QLabel*>("libraryName");
    auto state = [&] {
      return QString("rows=%1 status=%2 label=%3 visible=%4").arg(c->model->rowCount())
              .arg(bar->currentMessage(), label->text()).arg(label->isVisible());
    };
    QTRY_VERIFY2_WITH_TIMEOUT(w.ready() && c->model->rowCount() == 4 && label->isVisible(), qPrintable(state()), waitMs);
    bar->showMessage("First", rules::instructionMs);
    emit c->model->countChanged();
    QVERIFY(!label->isVisible());
    c->searchBar->query["trash"] = "only";
    emit c->model->countChanged();
    bar->clearMessage();
    QVERIFY(!label->isVisible());
    bar->showMessage("Second", rules::instructionMs);
    c->searchBar->query["trash"] = "exclude";
    emit c->model->countChanged();
    bar->showMessage("Third", rules::notificationMs);
    QVERIFY(!label->isVisible());
    bar->clearMessage();
    QVERIFY(label->isVisible());
    action(w, "help.copyReport")->trigger();
    QVERIFY(!bar->currentMessage().isEmpty());
    QTRY_VERIFY2_WITH_TIMEOUT(bar->currentMessage().isEmpty() && label->isVisible(), qPrintable(state()), waitMs);

    c->setTable(true);
    auto* h = c->table->horizontalHeader();
    chooseRow(c, 0);
    QVERIFY(!h->highlightSections() && h->defaultAlignment().testFlag(Qt::AlignLeft) && h->isSortIndicatorShown());
    QVERIFY(!action(w, "asset.bulk")->isVisible());
    chooseRow(c, 1, true);
    QVERIFY(action(w, "asset.bulk")->isVisible());
    for (auto theme : {"theme.light", "theme.dark"}) {
      action(w, theme)->trigger();
      QTRY_VERIFY2_WITH_TIMEOUT(w.ready(), qPrintable(state()), waitMs);
      for (QSize size : {QSize(640, 480), QSize(1280, 720), QSize(1, 1), QSize(1920, 1080)}) {
        w.resize(size);
        QCoreApplication::processEvents();
        if (size.width() == 1920) {
          QTRY_VERIFY2_WITH_TIMEOUT(h->length() == c->table->viewport()->width(),
              qPrintable(QString("header=%1 viewport=%2").arg(h->length()).arg(c->table->viewport()->width())), waitMs);
          QCOMPARE(w.size(), size);
          QVERIFY(w.capture().table_header.empty());
        }
      }
    }
    QTimer::singleShot(0, &w, [&] {
      auto* dialog = w.findChild<QDialog*>("commandPalette");
      QVERIFY(dialog);
      auto close = qScopeGuard([dialog] { dialog->reject(); });
      auto* list = dialog->findChild<QTreeWidget*>();
      QStringList paths;
      for (int i = 0; i < list->topLevelItemCount(); ++i) paths << list->topLevelItem(i)->text(0);
      QCOMPARE(paths.first(), "File / New Library…");
      QVERIFY(paths.indexOf("View / Table") > paths.indexOf("Edit / Copy ID"));
      QVERIFY(paths.indexOf("Asset / Open") > paths.indexOf("View / Table"));
      QVERIFY(paths.indexOf("Help / About…") > paths.indexOf("Asset / Open"));
    });
    action(w, "tools.palette")->trigger();
    QTRY_VERIFY2_WITH_TIMEOUT(!w.jobsWindow->hasWork(), qPrintable(state()), waitMs);
    QVERIFY(w.close());
  }

  void generalForms() {
    QTemporaryDir dir(root + "/forms-XXXXXX");
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY2_WITH_TIMEOUT(w.ready(), qPrintable(w.windowTitle()), waitMs);
    const auto screen = w.screen()->availableGeometry().size();
    qInfo() << "Available screen" << screen;
    for (auto theme : {"theme.light", "theme.dark"}) {
      action(w, theme)->trigger();
      QTRY_VERIFY2_WITH_TIMEOUT(w.ready(), qPrintable(w.windowTitle()), waitMs);
      QTimer::singleShot(0, &w, [&] {
        auto* dialog = w.findChild<QDialog*>("settingsDialog");
        QVERIFY(dialog);
        auto close = qScopeGuard([dialog] { dialog->reject(); });
        auto* pages = dialog->findChild<QListWidget*>();
        QCoreApplication::processEvents();
        QVERIFY(dialog->height() <= screen.height());
        const auto opening = dialog->size();
        for (auto size : {opening, QSize(640,480), QSize(1280,720), QSize(1920,1080)}) {
          dialog->resize(size);
          QCoreApplication::processEvents();
          const auto actual = dialog->size();
          for (int i = 0; i < pages->count(); ++i) {
            pages->setCurrentRow(i);
            QCoreApplication::processEvents();
            QCOMPARE(dialog->size(), actual);
          }
        }
        auto* keys = dialog->findChild<QWidget*>("settingsKeyboard")->findChild<QTreeWidget*>();
        QCOMPARE(keys->topLevelItem(0)->data(0, Qt::UserRole).toString(), "library.new");
        QCOMPARE(keys->topLevelItem(1)->data(0, Qt::UserRole).toString(), "file.open");
      });
      action(w, "file.settings")->trigger();
      auto* form = new NewAsset(w.findChild<FileActions*>());
      form->open();
      QCoreApplication::processEvents();
      const auto initial = form->height();
      auto* files = form->findChild<QTreeWidget*>("newFiles");
      QVERIFY(!files->header()->highlightSections());
      for (int i = 0; i < 8; ++i) new QTreeWidgetItem(files, {QString::number(i)});
      auto state = [&] {
        return QString("screen=%1 initial=%2 current=%3 list=%4").arg(screen.height())
            .arg(initial).arg(form->height()).arg(files->height());
      };
      QTRY_VERIFY2_WITH_TIMEOUT(form->height() > initial || form->property("scrollingForm").toBool(), qPrintable(state()), waitMs);
      const int beforeError = form->height();
      form->checking(false, "The selected file is unavailable.");
      QTRY_VERIFY2_WITH_TIMEOUT(form->height() > beforeError || form->property("scrollingForm").toBool(), qPrintable(state()), waitMs);
      QVERIFY2(form->height() <= screen.height(), qPrintable(state()));
      form->reject();
    }
  }

  void screenTour() {
    loadHanFont();
    extern void exerciseScreens();
    exerciseScreens();
  }
  void commandIcons() {
    QTemporaryDir dir(root + "/icons-XXXXXX");
    QVERIFY(dir.isValid());
    MainWindow window(startup(dir.path()));
    window.show();
    QTRY_VERIFY2_WITH_TIMEOUT(window.ready(), qPrintable(window.errorText), waitMs);
    QCOMPARE(window.windowIcon().availableSizes().size(), 8);
    QVERIFY(!window.windowIcon().pixmap(32).isNull());
    for (auto* a : window.findChildren<QAction*>())
      if (a->isCheckable()) QVERIFY2(a->icon().isNull(), qPrintable(a->text()));
    for (auto id : {"file.import", "asset.new", "workspace.switch", "tools.palette", "asset.open",
                    "asset.new_window", "asset.mark", "asset.clear_mark", "asset.edit_details", "asset.bulk",
                    "asset.add_files", "asset.copy_id", "asset.export", "asset.trash", "asset.restore",
                    "file.settings", "library.jobs", "library.backup", "library.restore", "library.empty_trash",
                    "search.focus", "search.build", "help.bug", "help.guide", "view.pending"})
      QVERIFY2(action(window, id) && !action(window, id)->icon().isNull(), id);
    for (auto name : {"catalogCards", "catalogTable", "facetToggle"}) {
      auto* button = window.findChild<QToolButton*>(name);
      QVERIFY2(button && !button->icon().isNull() && !button->text().isEmpty(), name);
      QCOMPARE(button->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
    }
    std::unique_ptr<QMenu> menu(window.contextMenu(&window, {am::contracts::CommandContext::library, {"search.copy"}}));
    QVERIFY(menu);
    const auto icon = action(window, "search.copy")->icon();
    QVERIFY(!icon.isNull());
    QCOMPARE(menu->actions().first()->icon().cacheKey(), icon.cacheKey());
    // Rows without a drawing keep the indent in lists, but menus keep their usual empty column.
    QVERIFY(icons::command("file.exit").isNull() && !icons::aligned({}).isNull());
    for (auto theme : {"theme.dark", "theme.light"}) {
      action(window, theme)->trigger();
      QTRY_VERIFY2_WITH_TIMEOUT(window.ready() && isDark() == (QByteArray(theme) == "theme.dark"), theme, waitMs);
      for (const auto mode : {QIcon::Normal, QIcon::Disabled, QIcon::Selected}) {
        const auto color = qApp->palette().color(mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active,
                                                mode == QIcon::Selected ? QPalette::HighlightedText : QPalette::Text);
        for (qreal scale : {1., 1.25, 1.5, 2.}) {
          const auto image = icon.pixmap(QSize(16, 16), scale, mode).toImage();
          QCOMPARE(image.size(), QSize(16, 16) * scale);
          QVERIFY2(matchesInk(image, color), theme);
        }
      }
    }
  }

  void paletteContrast() {
    QTemporaryDir dir(root + "/palette-XXXXXX");
    MainWindow window(startup(dir.path()));
    window.show();
    QStringList failures;
    for (auto theme : {"theme.dark", "theme.light"}) {
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      action(window, theme)->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      QCOMPARE(isDark(), QByteArray(theme) == "theme.dark");
      failures << contrastFailures(theme);
      const auto* view = window.findChild<QListView*>("cards");
      QVERIFY(view);
      const auto colors = view->palette();
      for (auto group : {QPalette::Active, QPalette::Inactive}) {
        const auto bg = colors.color(group, QPalette::Highlight);
        QCOMPARE(colors.color(group, QPalette::HighlightedText), colors.color(group, QPalette::Text));
        QVERIFY(contrastRatio(bg, colors.color(group, QPalette::Text)) >= 4.5);
        QVERIFY(contrastRatio(bg, colors.color(group, QPalette::Accent)) >= 3);
        QVERIFY(contrastRatio(colors.color(group, QPalette::Base), colors.color(group, QPalette::Accent)) >= 3);
      }
      QCOMPARE(window.findChild<QLineEdit*>("searchText")->palette().highlight(), qApp->palette().highlight());
      for (const auto& [name, color] : {std::pair{icons::Name::TriangleAlert, rules::warningColor(colors)},
                                        std::pair{icons::Name::CircleX, rules::errorColor(colors)},
                                        std::pair{icons::Name::CircleCheck, rules::successColor(colors)},
                                        std::pair{icons::Name::CircleHelp, rules::questionColor(colors)}}) {
        for (const auto& back : {colors.base().color(), colors.window().color(), colors.highlight().color()})
          QVERIFY2(contrastRatio(color, back) >= 4.5, qPrintable(QString("%1: %2 on %3").arg(theme, color.name(), back.name())));
        QVERIFY(matchesInk(icons::get(name).pixmap(16, 16).toImage(), color));
        QVERIFY(matchesInk(icons::get(name).pixmap(16, 16, QIcon::Selected).toImage(), qApp->palette().highlightedText().color()));
      }
      QVERIFY(matchesInk(icons::command("help.guide").pixmap(16, 16).toImage(), colors.text().color()));
      if (isDark()) {
        // An empty box must be visible without its check mark, in windows and in menus.
        QCheckBox box;
        QRadioButton radio;
        QMenu menu;
        const auto outline = [&](QStyle::PrimitiveElement element, const QWidget* widget, bool enabled) {
          QImage image(13, 13, QImage::Format_ARGB32_Premultiplied);
          QStyleOptionButton option;
          option.rect = image.rect();
          option.palette = qApp->palette();
          option.state = enabled ? QStyle::State_Enabled : QStyle::State_None;
          image.fill(option.palette.window().color());
          QPainter painter(&image);
          QApplication::style()->drawPrimitive(element, &option, &painter, widget);
          painter.end();
          return contrastRatio(image.pixelColor(6, 0), option.palette.window().color());
        };
        for (auto element : {QStyle::PE_IndicatorCheckBox, QStyle::PE_IndicatorRadioButton}) {
          const QWidget* control = element == QStyle::PE_IndicatorCheckBox ? static_cast<QWidget*>(&box) : &radio;
          QVERIFY2(outline(element, control, true) >= 3, qPrintable(QString::number(outline(element, control, true))));
          QVERIFY(outline(element, control, false) >= 2);
          QVERIFY(outline(element, control, false) < outline(element, control, true));
        }
        QVERIFY(outline(QStyle::PE_IndicatorCheckBox, &menu, false) >= 3);
      }
      auto* options = window.findChild<QToolButton*>("previewOptions");
      QVERIFY(options);
      int icons = 0;
      for (auto* dock : window.findChildren<QDockWidget*>()) {
        QVERIFY(dock->titleBarWidget());
        for (auto* button : dock->titleBarWidget()->findChildren<QToolButton*>()) {
          const auto picture = button->icon().pixmap(16, 16).toImage();
          const auto ink = button->palette().color(QPalette::Text);
          QVERIFY2(matchesInk(picture, ink), qPrintable(button->accessibleName()));
          for (auto role : {QPalette::Window, QPalette::Button}) {
            const auto ratio = contrastRatio(ink, button->palette().color(role));
            QVERIFY2(ratio >= 3, qPrintable(QString("%1: %2 / %3 icon %4")
                .arg(theme, dock->objectName(), button->accessibleName()).arg(ratio)));
          }
          ++icons;
        }
      }
      QCOMPARE(icons, 13);  // Float and Close on five panels, Preview options, Add Files and File options.
      auto* bar = window.findChild<QDockWidget*>("files")->titleBarWidget();
      auto* add = bar->findChild<QToolButton*>("addFiles");
      QVERIFY(add && add->accessibleName() == "Add Files…");
      QCOMPARE(bar->layout()->itemAt(1)->widget(), add);
      for (auto* button : bar->findChildren<QToolButton*>()) {
        QCOMPARE(button->iconSize(), add->iconSize());
        QCOMPARE(button->size(), add->size());
      }
    }
    QVERIFY2(failures.isEmpty(), qPrintable(failures.join('\n')));
  }

 private:
  static bool isDark() {
    const auto p = QApplication::palette();
    return p.window().color().lightness() < p.windowText().color().lightness();
  }
  static QStringList contrastFailures(const char* theme, bool native = false) {
    QStringList failures;
    auto p = QApplication::palette();
    for (auto group : {QPalette::Active, QPalette::Inactive}) {
      p.setCurrentColorGroup(group);
      auto check = [&](const char* role, QColor fg, QColor bg, double minimum = 4.5) {
        QImage surface(1, 1, QImage::Format_RGB32);
        surface.fill(bg);
        QPainter(&surface).fillRect(surface.rect(), fg);
        const auto ratio = contrastRatio(surface.pixelColor(0, 0), bg);
        if (ratio < minimum)
          failures << QString("%1/%2 %3 %4 on %5 = %6").arg(theme).arg(int(group)).arg(role)
                      .arg(fg.name(QColor::HexArgb), bg.name()).arg(ratio);
      };
      if (p.window().color().lightness() < 128)
        check("disabled menu", p.color(QPalette::Disabled, QPalette::Text), p.window().color());
      check("window", p.windowText().color(), p.window().color());
      check("button", p.buttonText().color(), p.button().color());
      check("field", p.text().color(), p.base().color());
      check("hint", p.placeholderText().color(), p.base().color());
      check("detail", p.placeholderText().color(), p.window().color());
      check("selection", p.highlightedText().color(), p.highlight().color());
      // Windows itself paints the selection of an inactive window this faintly.
      if (!native || group == QPalette::Active)
        check("selection boundary", p.highlight().color(), p.base().color(), 3);
      check("tooltip", p.toolTipText().color(), p.toolTipBase().color());
      check("card focus", p.text().color(), p.base().color(), 3);
      check("selected focus", p.highlightedText().color(), p.highlight().color(), 3);
      check("format", p.text().color(), p.alternateBase().color());
      check("warning", badgeInk, warningBadge);
      check("trash", badgeInk, warningBadge, 3);
      check("attention", badgeInk, warningBadge, 3);
      check("info", badgeInk, infoBadge);
    }
    return failures;
  }

#ifdef AM_WITH_RENDER3D
  // Opt-in Release probe. Run generate, cold and warm in separate processes.
  // Use a fresh synthetic directory for rotate. Never reuse an installed profile.
  void measureThumbnails(const QString& mode) {
    const auto path = qEnvironmentVariable("AM_VIEWER_ROOT");
    const auto lib = path + "/grid";
    if (mode == "generate") {
      const auto faces = qEnvironmentVariableIntValue("AM_GRID_FACES");
      QVERIFY(faces > 0 && faces <= 3000000);
      QVERIFY(!QDir(lib).exists() && thumbnailGrid(lib, std::uint32_t(faces)));
      return;
    }
    QVERIFY(mode == "first" || mode == "rotate" || mode == "viewer" || mode == "cold" || mode == "warm");
    QTemporaryDir profile(path + "/profile-XXXXXX");
    QVERIFY(profile.isValid());
    const auto size = qEnvironmentVariableIntValue("AM_GRID_EDGE");
    QVERIFY(size == 256 || size == 512);
    std::atomic_int reads{0};
    struct Probe final : QObject, model::Renderer {
      QElapsedTimer time;
      QList<qint64> draws;
      void bind(const void*, const model::Scene&) override {}
      void draw(model::Request r, model::Done done) override {
        time.start();
        model::renderer().draw(std::move(r), [guard = QPointer<Probe>(this), done = std::move(done)](model::Frame frame) {
          if (!guard) return;
          guard->draws.append(guard->time.elapsed());
          done(std::move(frame));
        });
      }
    } probe;
    MainWindow w(startup(profile.path()));
    w.resize(1650, 980);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(),waitMs);
    auto* c = w.findChild<Catalog*>();
    auto* m = c->model;
    // Calibration must also cover inputs above the automatic cutoff.
    m->thumbnailLimits = {512ULL << 20, 128ULL << 20, 128ULL << 20};
    m->thumbnailRenderer = &probe;
    m->beforeRead = [&](QString kind, std::stop_token) { if (kind == "modelMesh") ++reads; };
    m->prioritizeView(this,true);
    w.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(m->rowCount(),4,waitMs);
    c->setSort(AssetListModel::Title, Qt::AscendingOrder);
    c->setSize(size == 256 ? 120 : 288);
    const auto pending = [&] {
      if (m->rowCount() != 4 || m->row(0).title != "Grid 0" || m->pixels != size) return false;
      for (int n = 0; n < 4; ++n)
        if (!m->cover(n) || m->cover(n)->kind != Cover::PendingModel) return false;
      return true;
    };
    QTRY_VERIFY_WITH_TIMEOUT(pending(),waitMs);
    QElapsedTimer clock;
    QTimer rotate;
    rotate.setTimerType(Qt::PreciseTimer);
    QList<qint64> gaps, ready;
    qint64 last = -1;
    const auto report = [&](const char* label) {
      if (gaps.isEmpty()) return;
      std::sort(gaps.begin(), gaps.end());
      qInfo() << label << "intervals" << gaps.size() << "p50 p95 max (ms)"
              << gaps[gaps.size()/2] << gaps[(gaps.size()-1)*95/100] << gaps.back();
      gaps.clear();
    };
    QObject scope;
    const auto shots = qEnvironmentVariable("AM_ORGANIZER");
    if (mode == "first" || mode == "rotate" || mode == "viewer") {
      chooseRow(c, 1);
      auto* panel = c->inspector->preview->findChild<ModelPanel*>();
      auto* view = panel->view;
      QTRY_VERIFY_WITH_TIMEOUT(panel->showModel->isVisible(),waitMs);
      QSignalSpy first(view,&ModelView::rendered);
      if (mode == "first") {
        connect(view, &ModelView::rendered, &scope, [&] {
          qInfo() << "First frame (ms)" << clock.elapsed();
        }, Qt::SingleShotConnection);
        clock.start();
      }
      panel->showModel->click();
      QTRY_VERIFY2_WITH_TIMEOUT(!first.isEmpty(), qPrintable(panel->findChild<QLabel*>("modelStatus")->text()), 90000);
      if (mode == "first") return;
      if (mode == "viewer") {
        c->inspector->open(true);
        QTRY_VERIFY(c->inspector->separate);
        view = c->inspector->separate->findChild<ModelView*>();
        QTRY_VERIFY_WITH_TIMEOUT(view && view->scene(),waitMs);
      }
      view->window()->activateWindow();
      view->setFocus();
      QTRY_VERIFY(view->hasFocus());
      connect(view, &ModelView::rendered, &scope, [&] {
        const auto now = clock.elapsed();
        if (last >= 0) gaps.append(now - last);
        last = now;
      });
      connect(&rotate, &QTimer::timeout, &scope, [view] { QTest::keyClick(view, Qt::Key_Right); });
      qInfo() << "view" << view->size() * view->devicePixelRatioF();
      clock.start();
      rotate.start(16);
      QTest::qWait(1600);
      QVERIFY(!gaps.isEmpty());
      report("baseline");
    } else clock.start();
    const auto start = clock.elapsed();
    connect(m, &AssetListModel::coverReady, &scope, [&](int n) {
      if (m->cover(n) && m->cover(n)->isModel()) ready.append(clock.elapsed() - start);
    });
    m->prioritizeView(this,false);
    QTRY_VERIFY_WITH_TIMEOUT(ready.size() >= 4, 90000);
    rotate.stop();
    report("rotating with thumbnails");
    qInfo() << mode << "edge" << m->pixels << "four completions (ms)" << ready << "reads" << reads.load();
    qInfo() << "render incl. upload and readback (ms)" << probe.draws;
    if (!shots.isEmpty()) {
      chooseRow(c, 0);
      auto* panel = c->inspector->preview->findChild<ModelPanel*>();
      QTRY_VERIFY2_WITH_TIMEOUT(panel->showModel->isVisible(), qPrintable(c->inspector->heading->text()), 90000);
      QSignalSpy first(panel->view,&ModelView::rendered);
      QTest::mouseClick(panel->showModel, Qt::LeftButton);
      QTRY_VERIFY2_WITH_TIMEOUT(!first.isEmpty(), qPrintable(panel->findChild<QLabel*>("modelStatus")->text()), 90000);
      QVERIFY(w.grab().save(shots + "/organizer.png"));
    }
    QCOMPARE(probe.draws.size(), mode == "warm" ? 0 : 4);
    QCOMPARE(reads.load(), mode == "warm" ? 0 : 4);
    for (int n = 0; n < 4; ++n) QCOMPARE(m->cover(n)->hit, mode == "warm");
  }
#endif

 private slots:
  void theme() {
    QTemporaryDir dir(root + "/theme-XXXXXX");
    auto options = startup(dir.path());
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      action(window, "theme.dark")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      QTRY_VERIFY(window.palette().window().color().lightness() < window.palette().windowText().color().lightness());
      shot(window, "dark");
    }
    MainWindow next(options);
    QTRY_VERIFY_WITH_TIMEOUT(next.ready(), waitMs);
    QVERIFY(action(next, "theme.dark")->isChecked());
    action(next, "theme.light")->trigger();
    QTRY_VERIFY(next.palette().window().color().lightness() > next.palette().windowText().color().lightness());
    action(next, "theme.system")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(next.ready(), waitMs);
    QCOMPARE(readSettings(dir.path(), options.configDir).data.theme, std::string("system"));
  }
#ifdef Q_OS_WIN
  void windowsTheme() {
    QCOMPARE(QApplication::platformName(), "windows");
    // The program wraps Fusion, and a proxy style has no name of its own.
    const auto styleName = [] {
      const auto* proxy = qobject_cast<QProxyStyle*>(QApplication::style());
      return (proxy ? proxy->baseStyle() : QApplication::style())->name();
    };
    const auto native = styleName();
    const auto system = QApplication::styleHints()->colorScheme();
    QTemporaryDir dir(root + "/native-XXXXXX");
    QVERIFY(dir.isValid());
    MainWindow window(startup(dir.path()));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    const auto color = [] { return QApplication::palette().color(QPalette::Window); };
    const auto style = [&] { return styleName().toLower(); };
    const bool vista = native.toLower() == "windowsvista";
    const auto systemColor = color();
    const auto systemStyle = style();
    action(window, "theme.light")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    QCOMPARE(style(), native.toLower());
    const auto light = color();
    qInfo() << "Light" << style() << light.name();
    shot(window, "light-windows");
    action(window, "theme.dark")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    qInfo() << "Dark" << style() << color().name();
    shot(window, "dark-windows");
    for (auto* view : window.findChildren<QAbstractItemView*>()) {
      if (!view->alternatingRowColors() || rules::highContrast()) continue;
      view->ensurePolished();
      const auto alternate = view->palette().alternateBase().color();
      qInfo() << view->objectName() << view->palette().base().color() << alternate << view->palette().highlight().color();
      QVERIFY2(alternate.red() == alternate.green() && alternate.green() == alternate.blue(), qPrintable(view->objectName()));
    }
    auto* editMenu = submenu(window.menuBar(), "Edit");
    QVERIFY(editMenu);
    QVERIFY(editMenu->grab().save(root + "/dark-windows-edit.png"));
    QVERIFY(color().lightness() < light.lightness());
    QVERIFY(color().lightness() < QApplication::palette().windowText().color().lightness());
    if (vista) QCOMPARE(style(), "fusion");
    action(window, "theme.system")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    qInfo() << "System" << system << style() << color().name();
    QTRY_COMPARE(QApplication::styleHints()->colorScheme(), system);
    QTRY_COMPARE(style(), systemStyle);
    QTRY_COMPARE(color(), systemColor);
    if (vista) QCOMPARE(style(), system == Qt::ColorScheme::Dark ? "fusion" : "windowsvista");
    // Colors adjusted for one theme must not survive into the next one,
    // whether the user or the system switches it.
    QStringList failures;
    for (auto theme : {"theme.light", "theme.dark", "theme.light", "theme.dark"}) {
      action(window, theme)->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      QCOMPARE(isDark(), QByteArray(theme) == "theme.dark");
      failures << contrastFailures(theme, true);
    }
    action(window, "theme.system")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    for (auto scheme : {Qt::ColorScheme::Light, Qt::ColorScheme::Dark, Qt::ColorScheme::Light, Qt::ColorScheme::Dark}) {
      const bool dark = scheme == Qt::ColorScheme::Dark;
      QApplication::styleHints()->setColorScheme(scheme);
      QTRY_COMPARE(isDark(), dark);
      QCoreApplication::sendPostedEvents();
      failures << contrastFailures(dark ? "system dark" : "system light", true);
    }
    QApplication::styleHints()->unsetColorScheme();
    QVERIFY2(failures.isEmpty(), qPrintable(failures.join('\n')));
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(damaged.ready(), waitMs);
      QVERIFY(damaged.close());
    }
    QCOMPARE(read(ui), "bad [");
    QVERIFY(QDir(options.configDir).entryList({"ui.toml.broken-*"}).isEmpty());
    MainWindow window(options);
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    QVERIFY(!window.findChild<QLabel*>("warning")->text().isEmpty());
    QCOMPARE(read(ui), "bad [");
    QVERIFY(!action(window, "workspace.save")->isEnabled());
    QVERIFY(!writeSettings(window.settings(), File::workspaces).isEmpty());
    QCOMPARE(read(spaces), "version = 9\n");
    action(window, "theme.light")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    QCOMPARE(read(previous), original);
    QVERIFY(read(ui) != original);
    QVERIFY(read(ui).contains("extra_setting = 42"));
    QVERIFY(write(ui, "version = 99\n"));
    action(window, "theme.system")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    QCOMPARE(read(ui), "version = 99\n");
    MainWindow newer(options);
    QTRY_VERIFY_WITH_TIMEOUT(newer.ready(), waitMs);
    QVERIFY(!action(newer, "theme.light")->isEnabled());
  }

  void legacyHeader() {
    using M = AssetListModel;
    QTemporaryDir dir(root + "/header-XXXXXX");
    MainWindow window(startup(dir.path()));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    auto* catalog = win.findChild<Catalog*>();
    const auto lib = dir.filePath("library");
    QProcess gen;
    gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out", lib, "--profile", "query-v1", "--count", "3",
                                                   "--assume-capabilities", "--json"});
    QVERIFY(gen.waitForFinished(300000));
    QCOMPARE(gen.exitCode(), 0);
    win.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 3, waitMs);
    catalog->setTable(true);
    catalog->chooseSize(1);
    QTimer::singleShot(0, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
      dialog->findChild<QListWidget*>()->setCurrentRow(2);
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
      dialog->findChild<QPushButton*>("restoreSizes")->click();
      for (int i = 0; i < 3; ++i) QCOMPARE(boxes[i]->value(), app::table_heights[i]);
      apply->click();
      QCOMPARE(catalog->rowHeight(), 64);
      for (int i = 0; i < 3; ++i) boxes[i]->setValue(custom[i]);
      ok->click();
    });
    action(win, "file.settings")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    const auto saved = readSettings(dir.path(), options.configDir).data;
    QVERIFY(saved.table_row_heights == custom && saved.last_layout);
    QCOMPARE(saved.last_layout->table_row_height, 160);
    auto* sizes = catalog->findChild<QToolButton*>("thumbnailSize");
    QCOMPARE(sizes->text(), "Row Height: Medium");
    QVERIFY(action(win, "size.medium")->isChecked());
    QVERIFY(action(win, "size.large")->isEnabled());
    action(win, "size.large")->trigger();
    QCOMPARE(catalog->table->rowHeight(0), 210);
    catalog->columns(win.mapToGlobal(QPoint(20, 20)));
    auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(menu);
    auto* rows = submenu(menu, "Row Height");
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
      QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
      auto* c = win.findChild<Catalog*>();
      for (bool dark : {false, true}) {
        action(win, dark ? "theme.dark" : "theme.light")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
        QTimer::singleShot(0, [dark] {
          auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
          QVERIFY(dialog);
          const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
          auto* pages = dialog->findChild<QListWidget*>();
          pages->setCurrentItem(pages->findItems("Catalog", Qt::MatchExactly).first());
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
        QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
        QCOMPARE(c->cardFields().title, !dark);
        QCOMPARE(c->thumbnailSize(), 192);
      }
      QCOMPARE(c->findChild<QToolButton*>("thumbnailSize")->text(), "Size: 192 px");
      win.close();
      QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    }
    MainWindow win(options);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      const auto lib = dir.filePath("library");
      initLibrary(lib);
      window.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(window.ready() && window.hasLibrary(), waitMs);
      auto* panel = window.findChild<Catalog*>();
      QVERIFY(!action(window, "workspace.save_current")->isEnabled());
      QVERIFY(!panel->isTable() && !panel->tagsVisible());
      input("Studio");
      action(window, "workspace.save")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      switchTo(window, "Default");
      QVERIFY(!panel->isTable());
      switchTo(window, "Studio");
      QVERIFY(panel->isTable());
      QVERIFY(!panel->cardFields().formats && !panel->cardFields().tooltips && panel->cardFields().size);
      QVERIFY(window.findChild<QDockWidget*>("details")->isHidden());
      panel->setTable(false);
      panel->setSize(288);
      window.close();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    }
    MainWindow reopened(options);
    reopened.show();
    QTRY_VERIFY_WITH_TIMEOUT(reopened.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(reopened.ready(), waitMs);
    QVERIFY(!read(options.configDir + "/ui.toml").contains("last_layout"));
    AssetRow large;
    large.bytes = "18446744073709551615";
    QVERIFY(large.sizeText().endsWith(" GB"));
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      const auto lib = dir.filePath("library");
      initLibrary(lib);
      window.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(window.ready() && window.hasLibrary(), waitMs);
      auto* dock = window.findChild<QDockWidget*>("navigation");
      const int original = dock->width();
      // Drag the border: only a user drag stops the default sizes from following the window.
      const QPoint from(dock->geometry().right() + 3, dock->geometry().center().y()), to = from + QPoint(50, 0);
      QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, from);
      QMouseEvent move(QEvent::MouseMove, to, window.mapToGlobal(to), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
      QCoreApplication::sendEvent(&window, &move);
      QTest::qWait(50);
      QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, to);
      QTRY_VERIFY(dock->width() > original + 10 && !window.automaticDocks);
      width = dock->width();
      // The window can still grow while the library loads.
      window.resize(window.width(), window.height() + 20);
      QTest::qWait(50);
      QCOMPARE(dock->width(), width);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    }
    QVERIFY(app::parse_config(File::ui, bytes.toStdString(), config));
    QVERIFY(config.last_layout);
    QVERIFY(!config.last_layout->automatic_docks);
    config.last_layout->table_header = "invalid!";
    auto bad = app::format_config(File::ui, config);
    QVERIFY(bad && write(ui, QByteArray::fromStdString(*bad)));
    MainWindow broken(options);
    broken.showOnStartup();
    QTRY_VERIFY_WITH_TIMEOUT(broken.ready(), waitMs);
    QCOMPARE(broken.findChild<Catalog*>()->thumbnailSize(), 192);
    QVERIFY(broken.findChild<QLabel*>("warning")->text().contains("last layout"));
    config.last_layout->thumbnail_size = 800;
    bad = app::format_config(File::ui, config);
    QVERIFY(bad && app::parse_config(File::ui, *bad, config));
    QVERIFY(config.invalid_layout && !config.last_layout);
  }

  void builderKeys() {
    QTimer::singleShot(0, [] {
      auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dlg);
      auto guard = qScopeGuard([dlg] { if (dlg->isVisible()) dlg->reject(); });
      auto* input = dlg->findChild<QLineEdit*>("conditionValue");
      auto* tree = dlg->findChild<QTreeWidget*>();
      auto* search = dlg->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
      auto* add = dlg->findChild<QPushButton*>("addCondition");
      QVERIFY(input && tree && add && search);
      auto* top = tree->topLevelItem(0);
      QTest::mouseClick(input, Qt::LeftButton);
      QVERIFY2(QTest::qWaitFor([&] { return input->hasFocus(); }, waitMs),
               qPrintable(QString("active=%1 focus=%2").arg(dlg->isActiveWindow())
                              .arg(dlg->focusWidget() ? dlg->focusWidget()->objectName() : "-")));
      QTest::keyClick(input, Qt::Key_Return);
      QCOMPARE(top->childCount(), 0);
      QTest::keyClicks(input, "Oak");
      QTest::mouseClick(search, Qt::LeftButton);
      QVERIFY(dlg->isVisible() && add->hasFocus());
      QTest::keyClick(add, Qt::Key_Space);
      QCOMPARE(top->childCount(), 1);
      QTest::mouseClick(input, Qt::LeftButton);
      QTest::keyClick(input, Qt::Key_A, Qt::ControlModifier);
      QTest::keyClicks(input, "Maple");
      QTest::keyClick(input, Qt::Key_Enter);
      QCOMPARE(top->childCount(), 2);
      QVERIFY(dlg->isVisible());
      auto* field = dlg->findChild<QComboBox*>("conditionField");
      auto* op = dlg->findChild<QComboBox*>("conditionOperator");
      auto* high = dlg->findChild<QLineEdit*>("conditionHigh");
      field->setCurrentIndex(field->findData("files"));
      op->setCurrentIndex(op->findData("between"));
      QVERIFY(high && high->isVisible());
      QTest::mouseClick(input, Qt::LeftButton);
      QTest::keyClick(input, Qt::Key_A, Qt::ControlModifier);
      QTest::keyClicks(input, "1");
      QTest::keyClick(input, Qt::Key_Return);
      QVERIFY(high->hasFocus());
      QTest::keyClicks(high, "4");
      QTest::keyClick(high, Qt::Key_Return);
      QCOMPARE(top->childCount(), 3);
      QTest::mouseClick(search, Qt::LeftButton);
      QCOMPARE(dlg->result(), int(QDialog::Accepted));
    });
    const auto result = search::build(nullptr, {{"v", 3}, {"where", nullptr}});
    QVERIFY(result && result->at("where").at("all").size() == 3);
  }

  void queryBuilder() {
    namespace core = am::catalog::query;
    using J = nlohmann::json;
    const std::string userField = "user:00000000-0000-4000-8000-000000000001";
    J conditions = J::array({J{{"word", "zebra"}}, J{{"phrase", "zebra leg"}}});
    for (const auto* key : {"tag", "format", "source", "collection", "name", "health", "review"})
      conditions.push_back({{"field", key}, {"op", "eq"}, {"value", std::string(key) == "review" ? "pending" : "ok"}});
    conditions.push_back({{"field", "category"}, {"op", "eq"}, {"value", {"Models", "Cars"}}});
    conditions.push_back({{"field", "field"}, {"id", userField}, {"op", "exists"}});
    conditions.push_back({{"field", "field"}, {"id", userField}, {"op", "eq"}, {"value", "雪"}});
    for (std::string k : {"size", "files", "added", "modified"}) {
      const bool date = k == "added" || k == "modified";
      for (std::string op : {"eq", "lt", "le", "gt", "ge", "between"}) {
        J v = date ? "2026-01-01" : "1";
        if (op == "between") v = J::array({v, date ? "2026-02-01" : "2"});
        conditions.push_back({{"field", k}, {"op", op}, {"value", v}});
      }
    }
    auto expected = core::normalize({{"v", 2}, {"where", {{"all", conditions}}}});
    QVERIFY(expected);
    QTimer::singleShot(0, [] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
      auto* kind = dialog->findChild<QComboBox*>("conditionField");
      auto* op = dialog->findChild<QComboBox*>("conditionOperator");
      QCOMPARE(kind->itemText(kind->findData("word")), "Word");
      QCOMPARE(kind->itemText(kind->findData("phrase")), "Phrase");
      QCOMPARE(kind->itemText(kind->findData("tag")), "Tag");
      QCOMPARE(kind->itemText(kind->findData("category")), "Category");
      QCOMPARE(kind->itemText(kind->findData("format")), "Format");
      QCOMPARE(kind->itemText(kind->findData("source")), "Source");
      QCOMPARE(kind->itemText(kind->findData("collection")), "Collection");
      QCOMPARE(kind->itemText(kind->findData("name")), "File name");
      QCOMPARE(kind->itemText(kind->findData("health")), "Health");
      QCOMPARE(kind->itemText(kind->findData("review")), "Review");
      QCOMPARE(kind->itemText(kind->findData("size")), "Size");
      QCOMPARE(kind->itemText(kind->findData("files")), "File count");
      QCOMPARE(kind->itemText(kind->findData("added")), "Date added");
      QCOMPARE(kind->itemText(kind->findData("modified")), "Date modified");
      QCOMPARE(kind->itemText(kind->findData("field")), "Custom field");
      kind->setCurrentIndex(kind->findData("size"));
      QCOMPARE(op->itemText(op->findData("eq")), "is");
      QCOMPARE(op->itemText(op->findData("lt")), "is less than");
      QCOMPARE(op->itemText(op->findData("le")), "is at most");
      QCOMPARE(op->itemText(op->findData("gt")), "is greater than");
      QCOMPARE(op->itemText(op->findData("ge")), "is at least");
      QCOMPARE(op->itemText(op->findData("between")), "is between");
      kind->setCurrentIndex(kind->findData("field"));
      QCOMPARE(op->itemText(op->findData("exists")), "exists");
      auto* tree = dialog->findChild<QTreeWidget*>();
      auto* conditionRoot = tree->topLevelItem(0);
      QCOMPARE(conditionRoot->text(0), "All of");
      for (int i = 0; i < conditionRoot->childCount(); ++i) {
        tree->setCurrentItem(conditionRoot->child(i));
        QVERIFY(conditionRoot->child(i)->text(0).startsWith(kind->currentText()));
        for (auto* button : dialog->findChildren<QPushButton*>())
          if (button->text() == "Replace Selected") button->click();
      }
      dialog->accept();
    });
    const auto edited = search::build(nullptr, *expected);
    QVERIFY(edited && *edited == *expected);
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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    win.openLibrary(lib);
    auto* bar = win.findChild<Catalog*>()->searchBar;
    auto* tree = bar->tree;
    auto item = [&](QString name) { return tree->findItems(name, Qt::MatchRecursive).value(0); };
    QTRY_VERIFY_WITH_TIMEOUT(bar->navigationReady && item("Saved searches"), waitMs);
    tree->expandItem(item("Saved searches"));
    QTRY_VERIFY_WITH_TIMEOUT(item("Old") && item("Old")->text(1) == "3", waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(item("Pending") && item("Pending")->text(1) == "0", waitMs);
    bar->activate(item("Pending"), false);
    QCOMPARE(bar->edit->text(), "review:pending");
    bar->activate(item("Old"), true);
    QCOMPARE(bar->edit->text(), "review:pending health:ok");
    bar->activate(item("Old"), false);
    QCOMPARE(bar->edit->text(), "health:ok");
    for (const auto name : {"Future", "Broken"}) {
      QTRY_VERIFY_WITH_TIMEOUT(bar->navigationReady && item(name), waitMs);
      QVERIFY(item(name)->text(1).isEmpty());
      tree->setCurrentItem(item(name));
      bar->activate(item(name), true);
      QCOMPARE(bar->edit->text(), "health:ok");
      QVERIFY(win.findChild<QLabel*>("writeError")->text().contains("unsupported version"));
      QVERIFY(!bar->enabled("search.set") && bar->enabled("search.rename"));
      input("Renamed");
      bar->execute("search.rename");
      QTRY_VERIFY_WITH_TIMEOUT(bar->navigationReady && item("Renamed") && !item(name), waitMs);
      tree->setCurrentItem(item("Renamed"));
      QTimer::singleShot(0, [] {
        auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
        QVERIFY(box);
        box->primary->click();
      });
      bar->execute("search.remove");
      QTRY_VERIFY_WITH_TIMEOUT(bar->navigationReady && !item("Renamed"), waitMs);
    }
    QTRY_VERIFY_WITH_TIMEOUT(item("Old") && item("Old")->text(1) == "3", waitMs);
  }

  void searchNavigation() { searchScenario(false); }
  void searchNavigationWrites() { searchScenario(true); }

 private:
  void searchScenario(bool writes) {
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
    QString collection;
    if (writes) {
      if (!storageWritable(lib)) {
        qInfo() << "Read-only storage: writer scenario not exercised";
        return;
      }
      QVERIFY(outdateFormats(lib));
      QVERIFY(rejectsWrongLibrary(lib));
      options.safe = true;
      {
        MainWindow safe(options);
        safe.resize(1260, 760);
        safe.show();
        QTRY_VERIFY_WITH_TIMEOUT(safe.ready(), waitMs);
        safe.openLibrary(lib);
        QTRY_VERIFY_WITH_TIMEOUT(safe.findChild<QLabel*>("formatsState")->isVisible(), waitMs);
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
        QVERIFY(owner.waitForReadyRead(waitMs));
        QCOMPARE(owner.readLine().trimmed(), "locked");
        MainWindow locked(options);
        locked.show();
        QTRY_VERIFY_WITH_TIMEOUT(locked.ready(), waitMs);
        locked.openLibrary(lib);
        auto* retry = action(locked, "search.formats");
        auto* notice = locked.findChild<QLabel*>("formatsState");
        QTRY_VERIFY_WITH_TIMEOUT(locked.findChild<QLabel*>("writeError")->text().contains("locked"), waitMs);
        // The message and the retry state may settle in different event loop turns; report both if they never do.
        const auto state = [&] {
          const auto* error = locked.findChild<QLabel*>("writeError");
          return QString("external=%1 retry=%2 notice=%3 '%4' error=%5 '%6'")
              .arg(external).arg(retry->isEnabled()).arg(notice->isVisible()).arg(notice->text())
              .arg(error->isVisible()).arg(error->text());
        };
        QTRY_VERIFY2_WITH_TIMEOUT(retry->isEnabled() && notice->isVisible(), qPrintable(state()), waitMs);
        auto* rows = locked.findChild<Catalog*>()->model;
        QTRY_VERIFY_WITH_TIMEOUT(rows->rowCount() && rows->row(0).formats.isEmpty(), waitMs);
        owner.write("\n");
        QVERIFY(owner.waitForFinished());
        if (external) {
          am::library::OpenOptions opening;
          opening.capabilities.emplace();
          opening.capabilities->mode = am::repository::StorageMode::full;
          QVERIFY(am::catalog::Catalog::open(lib.toStdU16String(), opening));
        }
        else retry->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!notice->isVisible() && locked.findChild<QLabel*>("writeError")->isHidden(), waitMs);
        QTRY_VERIFY_WITH_TIMEOUT(!notice->isVisible() && rows->rowCount() && !rows->row(0).formats.isEmpty(), waitMs);
      }
      QVERIFY(outdateFormats(lib));
    } else {
      // Seed the collection before the read-only window opens.
      collection = seedFavorites(lib);
      QVERIFY(!collection.isEmpty());
      options.safe = true;
    }
    std::atomic_bool background{true}, hold{false}, started{false}, cancelled{false};
    std::atomic_bool holdState{false}, stateStarted{false}, stateCancelled{false};
    std::atomic_bool churn{false}, churnFailed{false};
    std::atomic_int churned{0};
    std::mutex churnMutex;
    MainWindow win(options);
    win.resize(1320, 810);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    auto* c = win.findChild<Catalog*>();
    auto* m = c->model;
    auto* edit = win.findChild<QLineEdit*>("searchText");
    auto* tree = win.findChild<QTreeWidget*>("navigationTree");
    auto* tag = win.findChild<QToolButton*>("facet_tag");
    auto* format = win.findChild<QToolButton*>("facet_format");
    QVERIFY(edit && tree && tag && format);
    m->beforeRead = [&](QString kind, std::stop_token stop) {
      if (QThread::currentThread() == qApp->thread()) background = false;
      if (kind.startsWith("facet.") && churn) {
        std::lock_guard lock(churnMutex);
        ++churned;
        auto db = am::db::Connection::open((lib + "/.am/index.sqlite").toStdU16String());
        if (!db || !db->exec("UPDATE meta SET value=value+1 WHERE key='index_generation'")) churnFailed = true;
      }
      if (kind == "facet.health" && holdState) {
        stateStarted = true;
        while (holdState && !stop.stop_requested()) QThread::msleep(2);
        if (stop.stop_requested()) stateCancelled = true;
      }
      if (kind == "facets" && hold) {
        started = true;
        while (hold && !stop.stop_requested()) QThread::msleep(2);
        if (stop.stop_requested()) cancelled = true;
      }
    };
    win.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(m->rowCount() && !m->row(0).formats.isEmpty(), waitMs);
    QCOMPARE(m->index(0, AssetListModel::Formats).data().toString(), m->row(0).formats);
    QTRY_VERIFY_WITH_TIMEOUT(format->isEnabled() && !format->menu()->isEmpty(), waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(tree->findItems("Tags", Qt::MatchRecursive).size(), waitMs);
    auto group = [&](QString title) { return tree->findItems(title, Qt::MatchRecursive).value(0); };
    auto run = [&](QString text) {
      edit->setText(text);
      QTest::keyClick(edit, Qt::Key_Return);
    };
    auto ready = [&] { return !m->busy() && tag->isEnabled(); };
    // The first tree can predate the background format update, so wait for its reload.
    QTRY_VERIFY_WITH_TIMEOUT(group("Tags") && group("Formats") && group("Tags")->childCount() && group("Formats")->childCount(), waitMs);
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
    if (writes) {
      auto save = [&](QString name) {
        input(name);
        action(win, "search.save")->trigger();
      };
      QProcess owner;
      owner.start(QCoreApplication::applicationFilePath(), {"--owner", lib});
      QVERIFY(owner.waitForReadyRead(waitMs));
      QTimer detectError;
      connect(&detectError, &QTimer::timeout, &win, [&] {
        auto* dialog = win.findChild<rules::NameDialog*>("saveSearch");
        // The form opens with a hint about the empty name; the answer comes after the name is entered.
        if (!dialog || !dialog->isEnabled() || dialog->findChild<QLineEdit*>("nameInput")->text().isEmpty()) return;
        const auto reason = dialog->findChild<QLabel*>("nameMessage")->text();
        if (reason.isEmpty()) return;
        detectError.stop();
        dialog->reject();
        QVERIFY2(reason.contains("locked"), qPrintable(reason));
        QCOMPARE(dialog->findChild<QLineEdit*>("nameInput")->text(), "Locked");
      });
      detectError.start(10);
      save("Locked");
      QVERIFY(!detectError.isActive());
      QTRY_VERIFY_WITH_TIMEOUT(win.findChild<QLabel*>("writeError")->text().contains("locked"), waitMs);
      owner.write("\n");
      QVERIFY(owner.waitForFinished());
      QVERIFY(!group("Saved searches"));
      save("Initial");
      QTRY_VERIFY2_WITH_TIMEOUT(group("Saved searches") && group("Saved searches")->childCount() == 1,
                                qPrintable(win.findChild<QLabel*>("writeError")->text()), waitMs);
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
               QStringList({"Copy Query", "---", "Rename Saved Search…", "---", "Update Saved Search", "---", "Delete Saved Search…"}));
      popup->hide();
      input("Renamed");
      action(win, "search.rename")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(group("Renamed"), waitMs);
      selectSearch();
      run("format:stl");
      QTRY_VERIFY2_WITH_TIMEOUT(std::ranges::any_of(win.findChildren<QToolButton*>("token"), [](auto* token) {
        return token->isVisible() && token->text().contains("Format: STL");
      }), qPrintable(edit->text()), waitMs);
      auto matchingIds = [&] {
        QStringList ids;
        for (int i = 0; i < m->rowCount(); ++i) ids << m->row(i).id;
        ids.sort();
        return ids;
      };
      auto loaded = [&] { return ready() && !c->searchBar->counting && m->rowCount() && m->rowCount() == m->total(); };
      auto queryState = [&] {
        return QString("%1 rows=%2 total=%3 busy=%4 counting=%5").arg(edit->text()).arg(m->rowCount())
               .arg(m->total()).arg(m->busy()).arg(c->searchBar->counting);
      };
      QTRY_VERIFY2_WITH_TIMEOUT(loaded(), qPrintable(queryState()), waitMs);
      const auto expectedIds = matchingIds();
      QVERIFY(std::ranges::any_of(format->menu()->actions(), [](auto* a) { return a->text().contains("STL"); }));
      action(win, "search.set")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(action(win, "search.save")->isEnabled() && c->searchBar->navigationReady, waitMs);
      run("");
      QTRY_VERIFY_WITH_TIMEOUT(group("Renamed"), waitMs);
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
      QTRY_VERIFY2_WITH_TIMEOUT(loaded(), qPrintable(queryState()), waitMs);
      QCOMPARE(matchingIds(), expectedIds);
      QTimer::singleShot(0, [] {
        auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
        QVERIFY(box);
        box->primary->click();
      });
      action(win, "search.remove")->trigger();
      win.activateWindow();
      const auto deleted = [&] {
        return !group("Renamed") && !group("Saved searches") &&
               tree->currentItem() == tree->topLevelItem(0) && tree->hasFocus();
      };
      QVERIFY2(QTest::qWaitFor(deleted, waitMs),
               qPrintable(QString("active=%1 focus=%2 current=%3 saved=%4 error=%5")
                   .arg(win.isActiveWindow()).arg(QApplication::focusWidget() ? QApplication::focusWidget()->objectName() : QString(),
                                         tree->currentItem() ? tree->currentItem()->text(0) : QString())
                   .arg(group("Saved searches") != nullptr).arg(win.findChild<QLabel*>("writeError")->text())));
      QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
      QTRY_VERIFY_WITH_TIMEOUT(ready() && m->rowCount(), waitMs);
      const auto created = makeCollection(lib, m->row(0).id);
      QVERIFY(!created.isEmpty());
      c->searchBar->refreshIndex();
      QTRY_VERIFY_WITH_TIMEOUT(c->searchBar->navigationReady && group("Collections") &&
                               group("Collections")->childCount() == 1, waitMs);
      // A write between two partial answers must replace the published
      // menu, even when the request text and the visible counts stay equal.
      if (!storageWritable(lib)) return;
      QTRY_VERIFY_WITH_TIMEOUT(!c->searchBar->counting, waitMs);
      holdState = true;
      run("health:ok");
      QTRY_VERIFY_WITH_TIMEOUT(stateStarted && tag->isEnabled() && !tag->menu()->isEmpty(), waitMs);
      QPointer<QAction> previous(tag->menu()->actions().first());
      {
        auto db = am::db::Connection::open((lib + "/.am/index.sqlite").toStdU16String());
        QVERIFY(db);
        QVERIFY(db->exec("UPDATE meta SET value=value+1 WHERE key='index_generation'"));
      }
      holdState = false;
      QTRY_VERIFY_WITH_TIMEOUT(previous.isNull() && !c->searchBar->counting && tag->isEnabled(), waitMs);
      // An import may write before every partial answer. The menus must still
      // arrive, from a single snapshot, instead of restarting forever.
      churn = true;
      run("format:stl");
      QTRY_VERIFY_WITH_TIMEOUT(churned > 0 && !c->searchBar->counting, waitMs);
      churn = false;
      QVERIFY(!churnFailed);
      for (auto name : {"facet_tag", "facet_format", "facet_category", "facet_source", "facet_state"})
        QVERIFY2(win.findChild<QToolButton*>(name)->isEnabled(), name);
      QVERIFY(!format->menu()->isEmpty());
      action(win, "theme.dark")->trigger();
      grab(win, "dark");
      return;
    }
    click(first);
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
    QVERIFY(edit->text().contains("tag:"));
    grab(win, "navigation");
    tree->expandItem(group("Formats"));
    click(group("Formats")->child(0), Qt::ControlModifier);
    QVERIFY(edit->text().contains("tag:") && edit->text().contains("format:"));
    run("");
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
    // A blocked pair must not delay other menus or publish a partial State.
    auto* state = win.findChild<QToolButton*>("facet_state");
    QVERIFY(state);
    QTRY_VERIFY_WITH_TIMEOUT(!c->searchBar->counting, waitMs);
    QSignalSpy finished(c->searchBar, &Search::facetsReady);
    holdState = true;
    run("health:ok");
    QTRY_VERIFY_WITH_TIMEOUT(stateStarted && tag->isEnabled() && format->isEnabled(), waitMs);
    QVERIFY(!m->busy() && m->rowCount());
    QVERIFY(!state->isEnabled() && !state->menu()->menuAction()->isEnabled());
    QVERIFY(c->searchBar->counting && finished.empty());
    hold = true;
    run("format:stl");
    QTRY_VERIFY_WITH_TIMEOUT(stateCancelled, waitMs);
    holdState = false;
    QTRY_VERIFY_WITH_TIMEOUT(started, waitMs);
    QVERIFY(!tag->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(!m->busy() && m->rowCount(), waitMs);
    auto* loading = win.findChild<QLabel*>("facetStatus");
    QVERIFY(loading->isVisible() && loading->text() == "Loading filters…");
    QTRY_VERIFY_WITH_TIMEOUT(m->total() == m->rowCount(), waitMs);
    QTest::qWait(50);
    QVERIFY(loading->width() >= loading->fontMetrics().horizontalAdvance(loading->text()));
    const auto cardsArea = [&] {
      auto* view = c->cards->viewport();
      return QRect(view->mapToGlobal(QPoint()), view->size());
    };
    const auto place = cardsArea();
    run("tag:\"Model 0\"");
    QTRY_VERIFY_WITH_TIMEOUT(cancelled, waitMs);
    hold = false;
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
    QTRY_VERIFY(!loading->isVisible());
    QTest::qWait(50);
    // The cards must stay under the pointer when the filters arrive.
    QCOMPARE(cardsArea(), place);
    QCOMPARE(finished.size(), 1);
    QVERIFY(state->isEnabled() && !c->searchBar->counting);
    QVERIFY(m->rowCount());
    run("tag:\"MODEL   0\"");
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
    QVERIFY(std::ranges::any_of(tag->menu()->actions(), [](auto* a) { return a->text().startsWith("+  Model 0   "); }));
    QCOMPARE(std::ranges::count_if(tag->menu()->actions(), [](auto* a) { return a->text().startsWith("+"); }), 1);
    const auto old = m->epoch();
    run("tag:\"");
    QCOMPARE(m->epoch(), old);
    auto* queryError = win.findChild<QLabel*>("queryError");
    QCOMPARE(queryError->text(), "Can't read the search text at character 5. Showing the previous results.");
    QCOMPARE(edit->property("errorOffset").toInt(), 4);
    grab(win, "error");
    run("🌲 tag:\"");
    QCOMPARE(m->epoch(), old);
    QVERIFY(queryError->text().contains("character 7."));
    QCOMPARE(edit->property("errorOffset").toInt(), 7);
    run("");
    QVERIFY(!edit->property("errorOffset").isValid());
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
    edit->setFocus();
    const auto beforeTyping = m->epoch();
    QTest::keyClicks(edit, "format:stl ");
    auto* completion = win.findChild<QCompleter*>();
    QVERIFY(completion);
    completion->popup()->hide();
    QTRY_VERIFY_WITH_TIMEOUT(m->epoch() > beforeTyping, waitMs);
    QTest::keyClicks(edit, "tag:");
    QTRY_VERIFY_WITH_TIMEOUT(completion->completionCount() > 0, waitMs);
    const auto choice = completion->completionModel()->index(0, 0).data().toString();
    QVERIFY(choice.startsWith("tag:"));
    QTest::keyClick(completion->popup(), Qt::Key_Down);
    QTest::keyClick(completion->popup(), Qt::Key_Return);
    QCOMPARE(edit->text(), "format:stl " + choice);
    run("");
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
    for (int n = 0; n < 3; ++n) {
      tag->menu()->actions().first()->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
    QVERIFY(tag->menu()->actions().size() >= 2);
    auto facet = [&](int index) { tag->menu()->actions().at(index)->trigger(); };
    facet(0);
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
    facet(1);
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
    QVERIFY(edit->text().startsWith("tag:a tag:b ("));
    QVERIFY(edit->text().contains(" OR "));
    facet(0);
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
    auto* sort = win.findChild<QToolButton*>("sortButton");
    QVERIFY(sort && sort->isVisible() && sort->menu()->actions().contains(action(win, "sort.desc")));
    auto* chip = win.findChild<QToolButton*>("token");
    QVERIFY(chip);
    chip->click();
    QTRY_VERIFY_WITH_TIMEOUT(edit->text().isEmpty() && ready(), waitMs);
    QVERIFY(group("Collections"));
    QCOMPARE(group("Collections")->childCount(), 1);
    QCOMPARE(group("Collections")->child(0)->text(0), "Favorites");
    tree->expandItem(group("Collections"));
    click(group("Collections")->child(0));
    QCOMPARE(edit->text(), "collection:" + collection);
    QTRY_VERIFY_WITH_TIMEOUT(ready() && m->rowCount() == 1, waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(!m->busy(), waitMs);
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
    auto* sorting = sort->menu();
    QTimer::singleShot(0, sorting, [&, sorting] {
      QTest::mouseClick(sorting, Qt::LeftButton, Qt::NoModifier,
                        sorting->actionGeometry(action(win, "sort.size")).center());
    });
    QTest::mouseClick(sort, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(action(win, "sort.size")->isChecked() && ready(), waitMs);
    sort->setFocus();
    QTimer::singleShot(0, sorting, [&, sorting] {
      sorting->setActiveAction(action(win, "sort.asc"));
      QTest::keyClick(sorting, Qt::Key_Return);
    });
    QTest::keyClick(sort, Qt::Key_Space);
    QTRY_VERIFY_WITH_TIMEOUT(action(win, "sort.asc")->isChecked() && ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
    c->setSize(288);
    win.resizeDocks({win.findChild<QDockWidget*>("navigation"), win.findChild<QDockWidget*>("details")},
                    {555, 555}, Qt::Horizontal);
    QTRY_VERIFY_WITH_TIMEOUT(c->cards->width() < 314, waitMs);
    grab(win, "narrow");
    qInfo() << "Narrow" << c->width() << c->cards->width() << c->cards->viewport()->size() << c->cards->gridSize()
            << c->cards->visualRect(m->index(0, 0));
    QTRY_COMPARE(c->cards->horizontalScrollBar()->maximum(), 0);
    QVERIFY(background);
    const auto other = dir.filePath("other");
    initLibrary(other);
    stateStarted = stateCancelled = false;
    holdState = true;
    run("format:stl");
    QTRY_VERIFY_WITH_TIMEOUT(stateStarted, waitMs);
    win.openLibrary(other);
    QTRY_VERIFY_WITH_TIMEOUT(stateCancelled, waitMs);
    holdState = false;
    QTRY_VERIFY_WITH_TIMEOUT(!c->searchBar->counting && tag->isEnabled() && tag->menu()->isEmpty(), waitMs);
    // Destruction must request the token before joining the worker pool.
    stateStarted = false;
    holdState = true;
    run("health:ok");
    QTRY_VERIFY_WITH_TIMEOUT(stateStarted, waitMs);
  }

 private slots:
  void gridBoundary() {
    QTemporaryDir dir(root + "/boundary-XXXXXX");
    MainWindow win(startup(dir.path()));
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    auto* c = win.findChild<Catalog*>();
    auto* list = c->cards;
    auto* m = c->model;
    auto* stack = qobject_cast<QStackedWidget*>(c->parentWidget());
    QVERIFY(stack);
    stack->setCurrentWidget(c);
    c->setSize(128);
    const int threshold = 4 * 154 + 2 + 2 * list->frameWidth();
    list->setFixedSize(threshold + 4, list->gridSize().height() * 2 + 20);
    auto populate = [&](int n) {
      m->beginResetModel();
      m->rows.resize(n);
      m->endResetModel();
      list->doItemsLayout();
      QCoreApplication::processEvents();
    };
    populate(0);
    populate(1);
    const auto single = list->visualRect(m->index(0, 0));
    populate(2);
    QCOMPARE(list->visualRect(m->index(0, 0)), single);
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
    populate(150);
    for (int edge : {96, 128, 192, 288, 157, 384}) {
      c->setSize(edge);
      const int chrome = 2 * list->frameWidth() + list->verticalScrollBar()->sizeHint().width();
      for (int boundary = edge + 28; boundary <= 2560; boundary += edge + 26)
        for (int span : {boundary - 1, boundary, boundary + 1}) {
          list->setFixedWidth(span + chrome);
          c->setSize(edge);
          const int cols = std::max(1, (span - 2) / (edge + 26));
          const auto first = list->visualRect(m->index(0, 0));
          const auto last = list->visualRect(m->index(cols - 1, 0));
          QCOMPARE(first.width(), (span - 2) / cols);
          QCOMPARE(last.y(), first.y());
          QVERIFY(list->visualRect(m->index(cols, 0)).y() > first.y());
          QCOMPARE(list->horizontalScrollBar()->maximum(), 0);
        }
    }
    list->scrollTo(m->index(68, 0), QAbstractItemView::PositionAtTop);
    const auto anchor = list->indexAt(QPoint(5, 5));
    QVERIFY(anchor.isValid());
    list->setFixedWidth(760);
    c->setSize(384);
    QVERIFY(list->viewport()->rect().intersects(list->visualRect(anchor)));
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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    auto* catalog = win.findChild<Catalog*>();
    QVERIFY(win.settings().data.show_tooltips);
    auto* combo = catalog->findChild<QToolButton*>("thumbnailSize");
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
      auto* keep = dialog->findChild<QComboBox*>("jobRetention");
      keep->setFocus();
      QTest::keyClick(keep, Qt::Key_End);
      QVERIFY(apply->isEnabled());
      QVERIFY(retention->isHidden());
      pages->setCurrentRow(1);
      apply->click();
      QCOMPARE(win.settings().data.job_history_days,0);
      QCOMPARE(local->text(), "Tooltips");
      global->click();
      QVERIFY(!local->isEnabled() && local->isChecked() && apply->isEnabled());
      global->click();
      QVERIFY(local->isEnabled() && !apply->isEnabled());
      global->click();
      QVERIFY(dialog->grab().save(shots + "/appearance-disabled.png"));
      pages->setCurrentItem(pages->findItems("Catalog", Qt::MatchExactly).first());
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
      QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    auto* c = win.findChild<Catalog*>();
    auto* m = c->model;
    auto* dock = win.findChild<QDockWidget*>("details");
    auto* viewport = c->cards->viewport();
    win.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(m->rowCount(), 4, waitMs);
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
    // The first cell now includes the top-left corner of the viewport.
    const auto other = c->cards->visualRect(m->index(1, 0)).center();
    QVERIFY(viewport->rect().contains(other));
    QTest::mouseMove(viewport, other);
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
    QTRY_VERIFY_WITH_TIMEOUT(m->details(0), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
  }

private:
  static bool waitAttention(MainWindow& w, const std::function<bool()>& ready) {
    if (QTest::qWaitFor(ready, 90000)) return true;
    auto* c = w.catalog;
    auto* warning = w.findChild<QLabel*>("warning");
    auto* note = w.findChild<QLineEdit*>("attentionNote");
    qWarning() << "Note visible" << (note && note->isVisible()) << "focused" << (note && note->hasFocus())
               << "modified" << (note && note->isModified()) << "editor length" << (note ? note->text().size() : -1)
               << "stored length" << (c->model->rowCount() ? c->model->row(0).note.size() : -1);
    qWarning() << "Attention timeout. Status" << w.statusBar()->currentMessage()
               << "notification" << (warning ? warning->text() : QString())
               << "write" << (w.attentionWrite ? (w.attentionWrite->stop_requested() ? "cancelling" : "running") : "idle")
               << "error" << w.errorText << w.errorDetails << "rows" << c->model->rowCount()
               << "selected" << c->selectionCount() << "busy" << c->model->busy()
               << "traversing" << c->traversing() << "filters" << c->searchBar->counting
               << "query" << c->searchBar->edit->text();
    return false;
  }

  void interruptAttention(bool close) {
    QTemporaryDir dir(root + "/attention-interrupt-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    auto options = startup(dir.path());
    options.initialLibrary = lib;
    QSemaphore release;
    std::atomic_bool reached = false;
    options.attentionProgress = [&](std::stop_token stop) {
      std::stop_callback wake(stop, [&] { release.release(); });
      reached = true;
      release.acquire();
    };
    MainWindow w(options);
    auto guard = qScopeGuard([&] { release.release(4); });
    w.show();
    auto* c = w.catalog;
    QVERIFY(waitAttention(w, [&] { return w.ready() && c->model->rowCount() == 4 && w.drafts->editable(); }));
    c->selectEverything();
    QVERIFY(waitAttention(w, [&] { return c->selectionCount() == 4 && action(w, "asset.mark")->isEnabled(); }));
    action(w, "asset.mark")->trigger();
    QVERIFY(waitAttention(w, [&] { return reached.load(); }));
    if (close) {
      QVERIFY(w.close());
      QVERIFY(!w.attentionWrite);
    } else {
      auto* button = w.findChild<QToolButton*>("cancelAttention");
      QVERIFY(button && button->isVisible());
      button->click();
      QVERIFY(waitAttention(w, [&] { return !w.attentionWrite && action(w, "asset.mark")->isEnabled(); }));
      for (int i = 0; i < 4; ++i) QVERIFY(!c->model->row(i).marked);
    }
    QVERIFY(attentionFixture(lib, false));
  }

private slots:
  void attentionCancel() { interruptAttention(false); }
  void attentionClose() { interruptAttention(true); }

  void attentionBatch() {
    QTemporaryDir dir(root + "/attention-batch-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    // Extend the four real fixture rows at the index boundary. Marking needs only catalog IDs.
    QVERIFY(setFixtureIndex(lib, R"sql(
      WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n+1 FROM seq WHERE n<2044),
      ids(n,id) AS (SELECT n, printf('00000000-0000-4000-8000-%012x', n) FROM seq)
      INSERT INTO assets(asset_id,revision,rel_path,zip_size,zip_mtime_ns,manifest_sha256,
                         format_major,format_minor,title,created_at,modified_at,manifest_json)
      SELECT id,1,'assets/'||substr(id,-2)||'/'||id||'.zip','0',0,'',1,0,'Asset '||n,
             '2026-01-01T00:00:00Z','2026-01-01T00:00:00Z','{}' FROM ids)sql"));
    auto options = startup(dir.path());
    options.initialLibrary = lib;
    std::atomic_int changed = 0;
    options.attentionProgress = [&](std::stop_token) { ++changed; };
    MainWindow w(options);
    w.show();
    auto* c = w.catalog;
    QVERIFY(waitAttention(w, [&] { return w.ready() && c->model->rowCount() && w.drafts->editable(); }));
    c->selectEverything();
    QVERIFY(waitAttention(w, [&] { return c->selectionCount() == 2048 && action(w, "asset.mark")->isEnabled(); }));
    QSignalSpy completed(&w, &MainWindow::attentionFinished);
    action(w, "asset.mark")->trigger();
    QVERIFY(waitAttention(w, [&] { return completed.count() && !c->traversing() && c->model->rowCount() == 2048; }));
    QCOMPARE(completed.count(), 1);
    QCOMPARE(changed.load(), 2048);
    for (int i = 0; i < 2048; ++i) QVERIFY(c->model->row(i).marked);
  }

  void attentionDetails() {
    QTemporaryDir dir(root + "/attention-details-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    auto options = startup(dir.path());
    options.initialLibrary = lib;
    MainWindow w(options);
    w.resize(1420, 860);
    w.show();
    auto* c = w.catalog;
    auto* mark = action(w, "asset.mark");
    auto* clear = action(w, "asset.clear_mark");
    auto input = [&] { return w.findChild<QLineEdit*>("attentionNote"); };
    auto ready = [&] { return w.ready() && !w.attentionWrite && !c->traversing() &&
                              c->model->rowCount() == 4 && !c->model->busy() && w.drafts->editable(); };
    QVERIFY(waitAttention(w, ready));
    c->setTable(false);
    chooseRow(c, 0);
    c->cards->setFocus();
    QVERIFY(waitAttention(w, [&] { return mark->isEnabled() && !clear->isVisible(); }));
    QTest::keyClick(c->cards, Qt::Key_M, Qt::ControlModifier);
    QVERIFY(waitAttention(w, [&] { return ready() && input() && !mark->isVisible() && clear->isEnabled(); }));
    w.findChild<QDockWidget*>("details")->raise();
    QCOMPARE(input()->maxLength(), 32767);
    auto focusNote = [&] {
      if (!waitAttention(w, [&] { return input() && input()->isVisible() && !input()->isReadOnly(); })) return false;
      input()->setFocus();
      return waitAttention(w, [&] { return input() && input()->hasFocus(); });
    };
    QVERIFY(focusNote());
    QTest::keyClicks(input(), "Discard");
    QTest::keyClick(input(), Qt::Key_Escape);
    QVERIFY(input() && input()->text().isEmpty() && !w.attentionWrite);
    QVERIFY(focusNote());
    QTest::keyClicks(input(), "Inspect");
    QTest::keyClick(input(), Qt::Key_Return);
    auto committed = [&](QString note) {
      return ready() && c->model->row(0).note == note && input() && input()->text() == note;
    };
    QVERIFY(waitAttention(w, [&] { return committed("Inspect"); }));
    QVERIFY(focusNote());
    input()->end(false);
    QTest::keyClicks(input(), " the base");
    c->cards->setFocus();
    QVERIFY(waitAttention(w, [&] { return committed("Inspect the base"); }));
    QVERIFY(!w.drafts->hasChanges());
    const auto title = c->model->index(0, AssetListModel::Title);
    const auto description = title.data(Qt::AccessibleTextRole).toString();
    QVERIFY(description.contains("Marked for attention"));
    QVERIFY(description.contains("Inspect the base"));
    QCOMPARE(title.data(Qt::ToolTipRole).toString(), plainTip(description));
    const auto& row = c->model->row(0);
    const CardLayout layout(QRect(0, 0, 220, 320), c->font(), row, c->cardFields(), 200, false);
    QVERIFY(layout.tooltip(CardLayout::Attention, row, nullptr).contains("Inspect the base"));
    QVERIFY(std::ranges::any_of(layout.badges, [](const auto& b) { return b.part == CardLayout::Attention; }));
    for (auto theme : {"light", "dark"}) {
      action(w, theme == QString("light") ? "theme.light" : "theme.dark")->trigger();
      for (bool table : {false, true}) {
        c->setTable(table);
        QApplication::processEvents();
        const auto path = qEnvironmentVariable("AM_STATE_ROOT") + "/attention-" + theme +
                          (table ? "-table.png" : "-cards.png");
        QVERIFY(w.grab().save(path));
      }
    }
    chooseRow(c, 1, true);
    QVERIFY(waitAttention(w, [&] { return mark->isVisible() && clear->isVisible() && mark->isEnabled() && clear->isEnabled(); }));
    mark->trigger();
    QVERIFY(waitAttention(w, [&] { return ready() && c->model->row(1).marked && clear->isEnabled(); }));
    QCOMPARE(c->model->row(0).note, "Inspect the base");
    c->table->setFocus();
    QTest::keyClick(c->table, Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
    QVERIFY(waitAttention(w, [&] { return ready() && !c->model->row(0).marked && !c->model->row(1).marked; }));
    QVERIFY(attentionFixture(lib, false));
  }

  // Unfinished text survives a refresh and a failed write, and closing saves it.
  void attentionNoteKept() {
    QTemporaryDir dir(root + "/attention-note-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    auto options = startup(dir.path());
    options.initialLibrary = lib;
    MainWindow* window = nullptr;
    std::atomic_bool fail = false;
    std::atomic_int writes = 0;
    options.attentionProgress = [&](std::stop_token) {
      ++writes;
      if (fail) window->attentionWrite->request_stop();
    };
    {
      MainWindow w(options);
      window = &w;
      w.resize(1420, 860);
      w.show();
      auto* c = w.catalog;
      auto input = [&] { return w.findChild<QLineEdit*>("attentionNote"); };
      auto ready = [&] { return w.ready() && !w.attentionWrite && !c->traversing() && c->model->rowCount() == 4 &&
                                !c->model->busy() && w.drafts->editable(); };
      QVERIFY(waitAttention(w, ready));
      chooseRow(c, 0);
      QVERIFY(waitAttention(w, [&] { return action(w, "asset.mark")->isEnabled(); }));
      action(w, "asset.mark")->trigger();
      QVERIFY(waitAttention(w, [&] { return ready() && input() && !input()->isReadOnly(); }));
      QCOMPARE(writes.load(), 1);
      w.findChild<QDockWidget*>("details")->raise();
      input()->setFocus();
      QVERIFY(waitAttention(w, [&] { return input() && input()->hasFocus(); }));
      QTest::keyClicks(input(), "Halfway");
      input()->setCursorPosition(4);
      QPointer<QLineEdit> before = input();
      c->reload();
      QVERIFY(waitAttention(w, [&] { return ready() && !before && input() && input()->isVisible(); }));
      QCOMPARE(input()->text(), "Halfway");
      QVERIFY(input()->isModified());
      QCOMPARE(writes.load(), 1);
      input()->setFocus();
      fail = true;
      QTest::keyClick(input(), Qt::Key_Return);
      QVERIFY(waitAttention(w, [&] { return writes == 2 && ready() && !input()->isReadOnly(); }));
      QCOMPARE(input()->text(), "Halfway");
      QVERIFY(c->model->row(0).note.isEmpty());
      fail = false;
      input()->setFocus();
      QVERIFY(waitAttention(w, [&] { return input()->hasFocus(); }));
      input()->end(false);
      QTest::keyClicks(input(), " done");
      QVERIFY(w.close());
      QCOMPARE(writes.load(), 3);
    }
    QCOMPARE(attentionNoteFixture(lib), "Halfway done");
  }

  void attentionFilters() {
    QTemporaryDir dir(root + "/attention-filters-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    auto options = startup(dir.path());
    options.initialLibrary = lib;
    MainWindow w(options);
    w.show();
    auto* c = w.catalog;
    auto* bar = c->searchBar;
    auto* state = bar->findChild<QToolButton*>("facet_state");
    auto entry = [&](QString label) -> QAction* {
      for (auto* item : state->menu()->actions()) if (item->text().contains(label)) return item;
      return nullptr;
    };
    auto ready = [&](int count) {
      return w.ready() && !w.attentionWrite && !c->traversing() && !bar->counting && state->isEnabled() &&
             !c->model->busy() && c->model->rowCount() == count && entry("Needs review") && entry("Marked for attention");
    };
    QVERIFY(waitAttention(w, [&] { return ready(4) && w.drafts->editable(); }));
    QVERIFY(!entry("Marked for attention")->isEnabled());
    chooseRow(c, c->model->row(0).suggestions ? 1 : 0);
    action(w, "asset.mark")->trigger();
    QVERIFY(waitAttention(w, [&] { return ready(4) && entry("Marked for attention")->text().endsWith('1'); }));
    entry("Needs review")->trigger();
    QVERIFY(waitAttention(w, [&] { return ready(1) && entry("Marked for attention")->isEnabled(); }));
    entry("Marked for attention")->trigger();
    QVERIFY(waitAttention(w, [&] { return ready(2) && bar->query.at("where").contains("any"); }));
    QCOMPARE(bar->query.at("v").get<int>(), 3);
    entry("Needs review")->trigger();
    QVERIFY(waitAttention(w, [&] { return ready(1) && bar->edit->text().contains("-review:pending"); }));
    chooseRow(c, 0);
    action(w, "asset.clear_mark")->trigger();
    QVERIFY(waitAttention(w, [&] { return ready(0) && entry("Marked for attention")->text().endsWith('0'); }));
    QVERIFY(entry("Marked for attention")->isEnabled());
  }

  void catalogControls() {
    QTemporaryDir dir(root + "/controls-XXXXXX");
    auto opt = startup(dir.path());
    opt.initialLibrary = dir.filePath("Studio");
    QVERIFY(viewerFixture(opt.initialLibrary, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow w(opt);
    w.resize(1920, 900);
    w.show();
    w.activateWindow();
    auto* c = w.catalog;
    auto* bar = c->searchBar;
    auto* edit = bar->edit;
    auto get = [&](const char* name) { return bar->findChild<QToolButton*>(name); };
    auto* save = get("saveQuery");
    auto* sizes = get("thumbnailSize");
    auto* cards = get("catalogCards");
    auto* table = get("catalogTable");
    auto debug = [&] {
      return QString("ready=%1 rows=%2 width=%3 focus=%4 query=%5 error=%6")
          .arg(w.ready()).arg(c->model->rowCount()).arg(bar->width())
          .arg(QApplication::focusWidget() ? QApplication::focusWidget()->objectName() : QString(),
               edit->text(), w.errorText);
    };
    QTRY_VERIFY2_WITH_TIMEOUT(w.ready() && bar->navigationReady && c->model->rowCount() == 4 &&
                              !bar->counting && w.isActiveWindow(), qPrintable(debug()), waitMs);
    QVERIFY(save && !save->isVisible() && cards && cards->isChecked() && table && sizes);
    // The current view must stand out from its neighbour in both themes.
    for (auto theme : {"theme.dark", "theme.light"}) {
      action(w, theme)->trigger();
      QTRY_VERIFY2_WITH_TIMEOUT(w.ready() && isDark() == (QByteArray(theme) == "theme.dark"), theme, waitMs);
      const auto edge = [](QToolButton* b) { return b->grab().toImage().pixelColor(b->width() / 2, 0); };
      QVERIFY2(contrastRatio(edge(cards), qApp->palette().window().color()) >= 3, theme);
      QVERIFY2(edge(cards) != edge(table), theme);
    }
    QTest::keyClick(&w, Qt::Key_F, Qt::ControlModifier);
    QTRY_VERIFY2_WITH_TIMEOUT(edit->hasFocus(), qPrintable(debug()), waitMs);
    auto key = [](Qt::Key k) { QTest::keyClick(QApplication::focusWidget(), k); };
    for (auto* target : QList<QWidget*>{bar->scope, get("facetToggle"), cards}) {
      key(Qt::Key_Tab);
      QVERIFY2(target->hasFocus(), qPrintable(debug()));
    }
    key(Qt::Key_Right);
    QVERIFY2(table->hasFocus() && table->isChecked() && c->isTable(), qPrintable(debug()));
    QVERIFY(sizes->text().startsWith("Row Height:"));
    key(Qt::Key_Left);
    key(Qt::Key_Space);
    QVERIFY2(cards->hasFocus() && cards->isChecked() && !c->isTable(), qPrintable(debug()));
    for (auto* name : {"facet_tag", "facet_format", "facet_category", "facet_source", "facet_state",
                       "buildQuery", "sortButton", "thumbnailSize"}) {
      auto* target = get(name);
      if (!target->isEnabled()) continue;
      key(Qt::Key_Tab);
      QVERIFY2(target->hasFocus(), qPrintable(debug() + " expected " + name));
    }
    QTimer::singleShot(0, sizes, [sizes] {
      auto* menu = sizes->menu();
      auto guard = qScopeGuard([menu] { menu->close(); });
      QVERIFY(menu->isVisible());
      if (!menu->activeAction()) QTest::keyClick(menu, Qt::Key_Down);
      if (menu->activeAction() != menu->actions().first()) QTest::keyClick(menu, Qt::Key_Up);
      QCOMPARE(menu->activeAction(), menu->actions().first());
      QTest::keyClick(menu, Qt::Key_Return);
    });
    key(Qt::Key_Space);
    QCOMPARE(sizes->text(), "Size: Small");
    QTest::mouseClick(table, Qt::LeftButton);
    QVERIFY(c->isTable());
    w.activateWindow();
    QVERIFY2(QTest::qWaitFor([&] { return w.isActiveWindow() && table->hasFocus(); }, waitMs), qPrintable(debug()));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
    QVERIFY2(!c->isTable() && cards->isChecked(), qPrintable(debug()));
    auto run = [&](QString text) {
      QTest::mouseClick(edit, Qt::LeftButton);
      QTest::keyClick(edit, Qt::Key_A, Qt::ControlModifier);
      QTest::keyClick(edit, Qt::Key_Backspace);
      QTest::keyClicks(edit, text);
      QTest::keyClick(edit, Qt::Key_Return);
    };
    run("Chair");
    QVERIFY(save->isVisible());
    QTest::keyClicks(edit, "s");
    QVERIFY(!save->isEnabled() && save->toolTip().contains("Waiting"));
    run("in:trash");
    QVERIFY(save->isVisible() && !get("clearAll")->isVisible());
    run("");
    QVERIFY(!save->isVisible());
    run("tag:Maple");
    QVERIFY(save->isVisible() && get("clearAll")->isVisible());
    QTest::mouseClick(get("facetToggle"), Qt::LeftButton);
    QVERIFY(!get("facet_tag")->isVisible() && sizes->isVisible() && get("sortButton")->isVisible());
    QTest::mouseClick(get("facetToggle"), Qt::LeftButton);
    for (int width : {1920, 1280, 880}) {
      w.resize(width, width == 880 ? 560 : 800);
      QCoreApplication::processEvents();
      QVERIFY2(edit->isVisible() && edit->width() >= edit->minimumSizeHint().width(), qPrintable(debug()));
      for (auto* item : {cards, table, sizes, get("sortButton"), get("facetMore")})
        if (item->isVisible()) QVERIFY2(bar->rect().contains(QRect(item->mapTo(bar, QPoint()), item->size())),
                                        qPrintable(debug() + " " + item->objectName()));
    }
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* bar = c->searchBar;
    auto* edit = bar->edit;
    auto* state = bar->findChild<QToolButton*>("facet_state");
    auto* more = bar->findChild<QToolButton*>("facetMore");
    QVERIFY(state && more && !bar->findChild<QToolButton*>("facet_health"));
    QCOMPARE(state->toolTip(), "Asset state: file health, pending review and attention marks");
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
    QTRY_VERIFY_WITH_TIMEOUT(ready() && c->model->rowCount() == 4 && entry("Needs review"), waitMs);
    QVERIFY(state->isVisible() && state->x() > bar->findChild<QToolButton*>("facet_source")->x());
    QCOMPARE(menu->actions().first()->text(), "Files");
    QVERIFY(entry("Warning") && entry("Corrupt") && entry("OK") && !entry("Missing"));
    QCOMPARE(menu->actions().at(menu->actions().size() - 3)->text(), "Review");
    QCOMPARE(entry("Needs review")->text().simplified(), "Review · Needs review 1");
    state->setFocus();
    QTimer::singleShot(0, menu, [&] {
      auto guard = qScopeGuard([&] { menu->close(); });
      QVERIFY(menu->isVisible());
      auto* accessible = QAccessible::queryAccessibleInterface(menu);
      QVERIFY(accessible);
      auto* item = accessible->child(accessible->childCount() - 2);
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
    QTRY_VERIFY_WITH_TIMEOUT(ready() && edit->text() == "review:pending" && c->model->rowCount() == 1, waitMs);
    QVERIFY(chip("Needs review") && entry("OK") && !entry("Warning"));
    QTRY_VERIFY_WITH_TIMEOUT(bar->navigationReady && c->model->cover(0), waitMs);
    QVERIFY(w.grab().save(shots + "/state-filter.png"));
    entry("Needs review")->trigger();
    QVERIFY(chip(QStringLiteral("Does not need review")));  // Without returning to the event loop.
    QTRY_VERIFY_WITH_TIMEOUT(ready() && edit->text() == "-review:pending" && c->model->rowCount() == 3, waitMs);
    entry("Needs review")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(ready() && edit->text().isEmpty() && entry("Warning"), waitMs);
    entry("Warning")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(ready() && chip("Warning") && c->model->rowCount() == 1, waitMs);
    QVERIFY(!entry("Needs review")->isEnabled());
    entry("OK")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(ready() && edit->text().contains(" OR ") && c->model->rowCount() == 3, waitMs);
    entry("Needs review")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(ready() && chip("Needs review") && c->model->rowCount() == 1, waitMs);
    edit->setText("health:warn review:pending");
    QTest::keyClick(edit, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(ready() && !c->model->rowCount(), waitMs);
    QCOMPARE(w.findChild<QLabel*>("emptyCatalog")->text(), "No assets match the current filters.");
    QVERIFY(entry("Needs review")->isEnabled() && entry("Needs review")->text().endsWith('0'));
    entry("Needs review")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(ready() && edit->text() == "health:warn -review:pending", waitMs);
    entry("Needs review")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(ready() && edit->text() == "health:warn", waitMs);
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
      auto* field = dialog->findChild<QComboBox*>("conditionField");
      field->setCurrentIndex(field->findData("attention"));
      QCOMPARE(dialog->findChild<QLineEdit*>("conditionValue")->text(), "marked");
      QVERIFY(dialog->findChild<QLineEdit*>("conditionValue")->isReadOnly());
      field->setCurrentIndex(field->findData("review"));
      QCOMPARE(dialog->findChild<QLineEdit*>("conditionValue")->text(), "pending");
      for (auto* b : dialog->findChildren<QPushButton*>()) if (b->text() == "Add Condition") b->click();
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    manualMode(w);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* bar = c->searchBar;
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), waitMs);
    auto* state = bar->findChild<QToolButton*>("facet_state");
    auto counted = [&](int n) {
      return state->isEnabled() && !bar->counting && !state->menu()->isEmpty() &&
             state->menu()->actions().at(state->menu()->actions().size() - 2)->text().endsWith(QString::number(n)) &&
             !c->model->busy() && c->model->rowCount() == n && c->model->total() == n;
    };
    bar->edit->setText("review:pending");
    QTest::keyClick(bar->edit, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(counted(4), waitMs);
    const auto first = c->model->row(0).id, second = c->model->row(1).id;
    const auto third = c->model->row(2).id, last = c->model->row(3).id;
    auto button = [&](const char* name) { return w.findChild<QPushButton*>(name); };
    auto selected = [&](const QString& id) {
      return c->selectedAsset() == id && c->inspector->editedAsset() == id &&
             button("dismissSuggestion") && button("dismissSuggestion")->isEnabled();
    };
    chooseRow(c, 1);
    QTRY_VERIFY_WITH_TIMEOUT(selected(second) && button("confirmSuggestion"), waitMs);
    button("confirmSuggestion")->click();
    QTRY_VERIFY_WITH_TIMEOUT(drafts->changeCount(second) && action(w, "edit.write")->isEnabled(), waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(counted(4), waitMs);
    action(w, "edit.write")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(counted(3) && selected(third) && !drafts->hasChanges(), waitMs);
    button("dismissSuggestion")->click();
    QTRY_VERIFY_WITH_TIMEOUT(counted(2) && selected(last) && !drafts->hasChanges(), waitMs);
    editTitle(w, "Keep this draft");
    QTRY_VERIFY_WITH_TIMEOUT(drafts->changeCount(last) && selected(last), waitMs);
    button("dismissSuggestion")->click();
    QTRY_VERIFY_WITH_TIMEOUT(counted(1) && selected(first), waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(drafts->summary(last).contains("Keep this draft"), waitMs);
    drafts->discard(last);
    button("dismissSuggestion")->click();
    QTRY_VERIFY_WITH_TIMEOUT(counted(0) && !drafts->hasChanges(), waitMs);
    QCOMPARE(w.findChild<QLabel*>("emptyCatalog")->text(), "Nothing needs review.");
    QVERIFY(state->menu()->actions().at(state->menu()->actions().size() - 2)->isEnabled());
  }

  void reviewSuggestions() {
    for (const auto& empty : QStringList{"", "null", "   ", "{}", "[]", "\" \""})
      QVERIFY(suggestionBasis(empty).isEmpty());
    QCOMPARE(suggestionBasis("  written note  "), "written note");
    QCOMPARE(suggestionBasis(R"({"evidence":[{"source_id":"internal-id"}]})"), "Source");
    QCOMPARE(suggestionBasis(R"({"method":"content_analysis","evidence":[{"note":"oak"}]})"),
             "Content analysis · Note · oak");
    QCOMPARE(suggestionBasis(R"({"other":{"new":"pine"}})"), "Other evidence · pine");
    QTemporaryDir dir(bulkShots() + "/review-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES"), false, true));
    MainWindow w(startup(dir.path()));
    w.resize(1240, 940);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    manualMode(w);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), waitMs);
    int row = 0;
    while (row < 4 && !c->model->row(row).suggestions) ++row;
    QVERIFY(row < 4);
    const auto id = c->model->row(row).id;
    chooseRow(c, row);
    auto buttons = [&](const char* name) { return w.findChildren<QPushButton*>(name); };
    QTRY_COMPARE_WITH_TIMEOUT(buttons("dismissSuggestion").size(), 5, waitMs);
    QCOMPARE(buttons("confirmSuggestion").size(), 3);
    bool plainBasis = false;
    for (const auto* label : w.findChildren<QLabel*>())
      if (label->text().contains("Confidence")) {
        QVERIFY(!label->text().contains("{"));
        if (label->text().contains("0.7")) {
          QVERIFY(!label->text().contains("Basis"));
          plainBasis = true;
        }
      }
    QVERIFY(plainBasis);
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
    QTRY_COMPARE_WITH_TIMEOUT(buttons("dismissSuggestion").size(), 4, waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    buttons("confirmAll").first()->click();
    QTRY_VERIFY(drafts->summary(id).contains("Handmade"));
    QVERIFY(drafts->summary(id).contains("Proposed description"));
    buttons("rejectSuggestion").last()->click();
    action(w, "edit.write")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    QTRY_COMPARE_WITH_TIMEOUT(buttons("dismissSuggestion").size(), 2, waitMs);
    QVERIFY(buttons("confirmSuggestion").empty());
    action(w, "asset.edit_details")->trigger();
    auto* editor = w.findChild<QWidget*>("detailsWindow");
    QTRY_VERIFY_WITH_TIMEOUT(editor->findChild<QPushButton*>("confirmAll") &&
                             editor->findChild<QPushButton*>("confirmAll")->isVisible(), waitMs);
    auto* all = editor->findChild<QPushButton*>("confirmAll");
    QVERIFY(all && all->isVisible() && !all->isEnabled() && !all->toolTip().isEmpty());
    QVERIFY(editor->findChild<QPushButton*>("dismissAll")->isEnabled());
    QVERIFY(editor->close());
    buttons("dismissAll").first()->click();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges() && buttons("dismissSuggestion").empty(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable() && !drafts->definitions.empty(), waitMs);
    const auto custom = QString::fromStdString(drafts->definitions.at(0).at("id").get<std::string>());
    const auto values = [](QComboBox* box) {
      QStringList ids;
      for (int i = 0; i < box->count(); ++i) ids << box->itemData(i).toString();
      return ids;
    };
    chooseRow(c, 0);
    QTRY_VERIFY_WITH_TIMEOUT(action(w, "asset.edit_details")->isEnabled(), waitMs);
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
    const auto replace = [&w] {
      QTimer::singleShot(0, &w, [] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        auto guard = qScopeGuard([dialog] { dialog->reject(); });
        auto* field = dialog->findChild<QComboBox*>("editField");
        field->setCurrentIndex(field->findData("tags"));
        auto* ops = dialog->findChild<QComboBox*>("editAction");
        auto* from = dialog->findChild<QLineEdit*>("editValue");
        auto* to = dialog->findChild<QLineEdit*>("replacement");
        ops->setCurrentIndex(ops->findData("replace_item"));
        dialog->layout()->activate();
        QVERIFY(from->isVisible() && to->isVisible() && from->y() < to->y());
        from->setText("Wood");
        from->setFocus();
        QTest::keyClick(from, Qt::Key_Tab);
        QCOMPARE(dialog->focusWidget(), to);
        to->setText("Timber");
        dialog->findChild<QPushButton*>("formSubmit")->click();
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
      QTRY_VERIFY_WITH_TIMEOUT(!editor->findChild<QLineEdit*>("tagInput")->isEnabled(), waitMs);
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
      QCOMPARE(values(fields), QStringList({"tags", "categories", "authors", "license", "links", "sources", "suggestion", custom}));
      for (const auto& key : values(fields)) {
        fields->setCurrentIndex(fields->findData(key));
        if (key == "tags" || key == "categories") {
          QCOMPARE(values(ops), QStringList({"add", "remove", "replace_item", "replace"}));
        } else if (key == "sources") {
          QCOMPARE(values(ops), QStringList({"add", "remove", "confirm"}));
          QVERIFY(dialog->findChild<QWidget*>("bulkSource")->isVisible());
          QVERIFY(!dialog->findChild<QPlainTextEdit*>("editText"));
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
    replace();
    QVERIFY(c->inspector->bulkForm(request.ids.size())(request));
    QCOMPARE(request.action, "tag.replace");
    QVERIFY(request.args.at("value") == "Wood" && request.args.at("to") == "Timber");
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
  }

  void bulkNames() {
    QTemporaryDir dir(bulkShots() + "/names-XXXXXX");
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    std::string library;
    {
      am::library::OpenOptions options;
      options.mode = am::library::Mode::read_only;
      auto handle = am::library::Library::open(lib.toStdU16String(), options);
      QVERIFY(handle);
      library = handle->config().library_id;
    }
    {
      auto db = am::db::Connection::open((lib + "/.am/index.sqlite").toStdU16String());
      QVERIFY(db);
      QVERIFY(db->exec(R"(WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n+1 FROM seq WHERE n<203)
        INSERT INTO assets(asset_id,revision,rel_path,zip_size,zip_mtime_ns,manifest_sha256,format_major,
                           format_minor,title,created_at,modified_at,manifest_json,in_trash)
        SELECT n,1,n,'0',0,'',1,0,CASE WHEN n<=2 THEN '橋 · Міст' WHEN n=3 THEN '' ELSE 'Asset '||n END,
               '2026-12-01','2026-12-01','{}',n=2 FROM seq)"));
      QVERIFY(db->exec(R"(INSERT INTO input_objects(asset_id,object_id,input_id,kind,original_name,name_key)
        SELECT asset_id,'a','b','file','Source '||asset_id,'source' FROM assets)"));
    }
    using Json = am::metadata::Json;
    QSet<QString> ids;
    Json rows = Json::array();
    for (int i = 1; i <= 203; ++i) {
      ids.insert(QString::number(i));
      Json value{{"field", "categories"}, {"before", Json::array({"Figures"})},
                 {"after", Json::array({i == 4 ? std::string(500, 'X') + "tail" : "Characters"})}};
      rows.push_back({{"asset_id", std::to_string(i)}, {"outcome", "change"}, {"values", Json::array({value})}});
    }
    rows.push_back({{"asset_id", "204"}, {"outcome", "error"}, {"message_id", "am.repo.not_found"}});
    const auto names = readAssetNames(lib.toStdU16String(), library, ids);
    QCOMPARE(names.display("1"), "橋 · Міст · Source 1");
    QCOMPARE(names.display("2"), "橋 · Міст · Source 2");
    QCOMPARE(names.display("3"), "Unknown asset · 3");
    QTableWidget list;
    QLabel totals;
    QCOMPARE(renderBulkPlan(&list, &totals, names, rows), 203);
    QCOMPARE(list.rowCount(), 202);
    QVERIFY(list.item(0, 0)->text().startsWith("Unknown asset · 204"));
    QVERIFY(list.item(1, 1)->text().contains("Category: Figures → Characters"));
    QVERIFY(list.item(4, 1)->toolTip().contains("tail"));
    QCOMPARE(list.item(201, 0)->text(), "3 more assets");
    const Json same = Json::array({{{"asset_id", "1"}, {"outcome", "no_op"}}});
    for (auto [verb, note] : {std::pair{"add", "1 already has it"}, {"remove", "1 already absent"},
                              {"clear", "1 already empty"}, {"other", "1 needs no change"}}) {
      QCOMPARE(renderBulkPlan(&list, &totals, names, same, verb), 0);
      QCOMPARE(totals.text(), QString("No assets will change\n") + note);
    }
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* bulk = w.findChild<BulkController*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), waitMs);
    chooseRow(c, 0);
    QVERIFY(!action(w, "asset.bulk")->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"), waitMs);
    auto first = c->model->row(0).id;
    editTitle(w, "Write before bulk");
    chooseRow(c, 1, true);
    QTRY_VERIFY_WITH_TIMEOUT(action(w, "asset.bulk")->isEnabled(), waitMs);
    QCOMPARE(action(w, "asset.bulk")->text().remove('&'), "Edit 2 Assets…");
    QVERIFY(!action(w, "asset.edit_details")->isEnabled());
    QVERIFY(!action(w, "asset.set_cover")->isEnabled());
    QVERIFY(action(w, "asset.copy_id")->isEnabled());
    editSelection(w, "tags", "add", "Workshop", {}, [&](QWidget* start) {
      auto* plan = start->window();
      auto* list = plan->findChild<QTableWidget*>();
      QCOMPARE(list->rowCount(), 2);
      QVERIFY(list->item(0, 1)->text().contains("Tags: + Workshop"));
      QVERIFY(list->item(0, 1)->toolTip().contains(first) || list->item(1, 1)->toolTip().contains(first));
      for (const QString theme : {QString("light"), QString("dark")}) {
        action(w, qPrintable("theme." + theme))->trigger();
        QTRY_COMPARE(plan->palette().window().color().lightness() < 128, theme == "dark");
        QVERIFY(plan->grab().save(bulkShots() + "/plan-" + theme + ".png"));
      }
    });
    auto* status = w.findChild<QLabel*>("bulkStatus");
    QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("2 of 2"), waitMs);
    auto* progress = w.findChild<QDialog*>("bulkProgress");
    QVERIFY(progress->isVisible() && !progress->isModal());
    QVERIFY(progress->grab().save(bulkShots() + "/progress.png"));
    auto* processed = progress->findChild<QProgressBar*>();
    QVERIFY(processed->y() - status->geometry().bottom() <= progress->layout()->spacing() + 1);
    QCOMPARE(processed->maximum(), 2);
    QCOMPARE(processed->value(), 1);
    QVERIFY(!status->toolTip().isEmpty());
    for (const QString theme : {QString("light"), QString("dark")}) {
      action(w, qPrintable("theme." + theme))->trigger();
      QTRY_COMPARE(progress->palette().window().color().lightness() < 128, theme == "dark");
      QVERIFY(progress->grab().save(bulkShots() + "/progress-" + theme + ".png"));
    }
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && !c->traversing(), waitMs);
    chooseRow(c, 3);
    auto other = c->model->row(3).id;
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(snapshotSeen, waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(!action(w, "search.save")->isEnabled(), waitMs);
    const auto blocked = QRegularExpression("[0-9a-f-]{36}").match(status->toolTip()).captured();
    QVERIFY(!status->text().contains(blocked));
    QVERIFY(!blocked.isEmpty() && other != blocked);
    auto original = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(original);
    auto entry = original->details(blocked.toStdString());
    QVERIFY(entry);
    QVERIFY(drafts->add(*entry, {"meta", "set", {}, {{"field","title"},{"value","After cancellation"}}, {}, {}}).isEmpty());
    drafts->leave(blocked);
    QTRY_VERIFY_WITH_TIMEOUT(drafts->summary(blocked).contains("Waiting for bulk edit"), waitMs);
    // The first committed asset makes the catalog reread its page. Until then F2 has no row to edit.
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && !c->traversing() && w.findChild<QWidget*>("edit-title"), waitMs);
    editTitle(w, "Written during job");
    QTRY_VERIFY_WITH_TIMEOUT(drafts->changeCount(other) != 0, waitMs);
    chooseRow(c, 2);
    QTRY_VERIFY_WITH_TIMEOUT(drafts->changeCount(other) == 0 && !drafts->saving(), waitMs);
    QVERIFY(bulk->busy());
    QVERIFY(drafts->summary(blocked).contains("Waiting for bulk edit"));
    auto during = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(during);
    auto committed = during->details(other.toStdString());
    QVERIFY(committed && committed->at("asset").at("metadata").at("title") == "Written during job");
    std::optional<QString> saved;
    QVERIFY(bulk->editLibrary({"tag","dict-set","oak",{{"display","Oak"}}, {}, {}},
                              [&](QString error) { saved = error; }));
    QTRY_VERIFY_WITH_TIMEOUT(saved.has_value(), waitMs);
    QVERIFY2(saved->isEmpty(), qPrintable(*saved));
    QVERIFY(bulk->busy());
    w.findChild<QPushButton*>("bulkCancel")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy() && !drafts->hasChanges(), waitMs);
    // Cancel stops the run at a checkpoint, then cancels the queued remainder.
    const std::vector expected{am::contracts::JobState::queued, am::contracts::JobState::cancelled};
    QTRY_VERIFY_WITH_TIMEOUT(finished == expected, waitMs);
    QVERIFY(states == expected);
    delete updates;
    status = w.findChild<QLabel*>("bulkSummary");
    QVERIFY2(status->text().contains("Cancelled"), qPrintable(status->text()));
    QVERIFY2(status->text().contains("1 remaining"), qPrintable(status->text()));
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && !c->traversing(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), waitMs);
    QVERIFY(w.findChild<QLabel*>("bulkStatus")->text().contains("4 assets changed"));

    // Two partial tags plus one new tag affect four distinct owners.
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && !c->traversing(), waitMs);
    c->selectEverything();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("addMissing") &&
                             w.findChild<QPushButton*>("addMissing")->isEnabled(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(plan->findChild<QPushButton*>("startBulk")->isEnabled(), waitMs);
    QVERIFY(plan->findChild<QLabel*>("planTotals")->text().contains("4 assets will change"));
    auto* startChanges = plan->findChild<QPushButton*>("startBulk");
    QVERIFY(startChanges->width() <= startChanges->sizeHint().width());
    for (auto* control : plan->findChildren<QPushButton*>())
      if (control->text() == "Cancel") QVERIFY(control->x() > startChanges->x());
    QCOMPARE(plan->findChild<QTableWidget*>()->rowCount(), 4);
    for (int i = 0; i < 4; ++i) {
      auto fields = plan->findChild<QTableWidget*>()->item(i, 1)->text();
      QVERIFY2(fields.contains("Tags:") && fields.contains("License:") && fields.contains("Office"), qPrintable(fields));
    }
    plan->reject();
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy() && !w.findChild<QDialog*>("bulkPlan"), waitMs);
    QCOMPARE(snapshot(lib + "/assets"), before);
    QVERIFY(review->isEnabled());
    review->click();
    auto* start = w.findChild<QPushButton*>("startBulk");
    QVERIFY(start);
    QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), waitMs);
    start->click();
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), 60000);
    QVERIFY2(status->isHidden(), qPrintable(status->text()));
    QVERIFY(w.findChild<QLabel*>("bulkStatus")->text().contains("4 assets changed"));
    auto after = session->details(first.toStdString());
    QVERIFY(after);
    const auto& metadata = after->at("asset").at("metadata");
    QVERIFY(metadata.at("license").at("name") == "Office");
    const auto& tags = metadata.at("tags");
    for (auto tag : {"Oak", "Brown", "Indoor"})
      QVERIFY2(std::find(tags.begin(), tags.end(), tag) != tags.end(), (tag + (" is missing in " + tags.dump())).c_str());
  }

  void bulkRetry() {
    QTemporaryDir dir(bulkShots() + "/retry-XXXXXX");
    auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    manualMode(w);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* bulk = w.findChild<BulkController*>();
    auto* drafts = w.findChild<DraftQueue*>();
    auto* jobs = w.findChild<JobCenter*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), waitMs);
    chooseRow(c, 0);
    const auto id = c->model->row(0).id;
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"), waitMs);
    editTitle(w, "Unwritten");
    chooseRow(c, 1, true);
    QVERIFY(supportTitle(lib, id));
    QTRY_VERIFY_WITH_TIMEOUT(action(w, "asset.bulk")->isEnabled(), waitMs);
    editSelection(w, "tags", "add", "Retry sample", "Write and Continue");
    auto* dialog = w.findChild<QDialog*>("bulkProgress");
    auto* retry = dialog->findChild<QPushButton*>("bulkRetryFailed");
    auto* status = dialog->findChild<QLabel*>("bulkStatus");
    auto* summary = dialog->findChild<QLabel*>("bulkSummary");
    auto idle = [&] { return !bulk->busy() && !jobs->hasWork(); };
    auto state = [&] { return status->text() + " / " + summary->text() + " / " + retry->toolTip(); };
    QTRY_VERIFY2_WITH_TIMEOUT(idle() && retry->isVisible() && retry->isEnabled(), qPrintable(state()), waitMs);
    QCOMPARE(retry->accessibleName(), "Retry Failed");
    dialog->activateWindow();
    QTRY_VERIFY_WITH_TIMEOUT(dialog->isActiveWindow(), waitMs);
    for (int i = 0; i < 10 && !retry->hasFocus(); ++i) QTest::keyClick(dialog, Qt::Key_Tab);
    QVERIFY(retry->hasFocus());
    answerDraft(w, "Cancel");
    QTest::keyClick(retry, Qt::Key_Space);
    QVERIFY(idle() && drafts->hasChanges());
    answerDraft(w, "Write and Continue");
    QTest::keyClick(retry, Qt::Key_Space);
    QTRY_VERIFY2_WITH_TIMEOUT(idle() && retry->isVisible() && retry->isEnabled() &&
                              status->text().contains("0 assets changed"), qPrintable(state()), waitMs);
    QVERIFY(summary->text().contains("1 not changed"));
    drafts->discard(id);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    QTest::keyClick(retry, Qt::Key_Space);
    QTRY_VERIFY2_WITH_TIMEOUT(idle() && retry->isHidden() && status->text().contains("1 asset changed"),
                              qPrintable(state()), waitMs);
    QVERIFY(w.close());
  }

  void bulkRetryHistory() {
    QTemporaryDir dir(bulkShots() + "/history-XXXXXX");
    const auto lib = dir.filePath("library");
    QProcess gen;
    gen.start(qEnvironmentVariable("AM_GEN_EXE"), {"--out", lib, "--profile", "query-v1", "--count", "5",
                                                   "--assume-capabilities", "--json"});
    QVERIFY2(gen.waitForFinished(300000) && gen.exitCode() == 0, gen.readAllStandardError().constData());
    if (!storageWritable(lib)) return;
    const auto folder = bulkShots() + "/retry-" + qEnvironmentVariable("QT_SCALE_FACTOR", "1");
    QVERIFY(QDir().mkpath(folder));
    auto capture = [&](QWidget* target, QString key, QString theme) {
      const auto original = target->size();
      for (bool small : {false, true}) {
        target->resize(small ? target->minimumSizeHint().expandedTo(target->minimumSize()) : original);
        QApplication::processEvents();
        QVERIFY(target->grab().save(folder + "/" + key + "-" + theme + (small ? "-min" : "") + ".png"));
        if (small && (key == "center" || key == "retried")) {
          auto* select = target->findChild<QPushButton*>("jobselect");
          QVERIFY(select);
          // At high scale the whole form can scroll as well as its details.
          for (auto* parent = select->parentWidget(); parent && parent != target; parent = parent->parentWidget())
            if (auto* area = qobject_cast<QScrollArea*>(parent)) area->ensureWidgetVisible(select, 4, 4);
          QVERIFY(target->grab().save(folder + "/" + key + "-" + theme + "-actions.png"));
          for (auto* area : target->findChildren<QScrollArea*>())
            if (area->isAncestorOf(select)) {
              area->verticalScrollBar()->setValue(0);
              area->horizontalScrollBar()->setValue(0);
            }
        }
      }
      target->resize(original);
    };
    auto revisions = [&]() {
      QMap<QString, quint64> values;
      am::library::OpenOptions opts;
      opts.mode = am::library::Mode::read_only;
      auto library = am::library::Library::open(lib.toStdU16String(), opts);
      if (!library) return values;
      for (const auto& bucket : QDir(lib + "/assets").entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        for (const auto& file : QDir(lib + "/assets/" + bucket).entryList({"*.zip"}, QDir::Files)) {
          const auto id = file.chopped(4);
          auto snap = library->assets().snapshot({library->config().library_id, id.toStdString()});
          if (snap) values.insert(id, snap->revision());
        }
      return values;
    };
    auto before = revisions();
    QCOMPARE(before.size(), 5);
    const auto id = before.firstKey();
    const auto path = lib + "/assets/" + id.right(2) + "/" + id + ".zip";
    QString job;
    {
      MainWindow w(startup(dir.path()));
      w.show();
      QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
      w.openLibrary(lib);
      auto* c = w.findChild<Catalog*>();
      auto* bulk = w.findChild<BulkController*>();
      auto* jobs = w.findChild<JobCenter*>();
      QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 5 && w.findChild<DraftQueue*>()->editable(), waitMs);
      c->selectEverything();
      QTRY_VERIFY_WITH_TIMEOUT(c->selectionCount() == 5 && action(w, "asset.bulk")->isEnabled(), waitMs);
#ifdef _WIN32
      std::unique_ptr<FILE, decltype(&fclose)> lock(nullptr, &fclose);
#endif
      editSelection(w, "tags", "add", "Workshop retry", {}, [&](QWidget*) {
#ifdef _WIN32
        lock.reset(_wfsopen(path.toStdWString().c_str(), L"rb", _SH_DENYRW));
        QVERIFY(lock);
#else
        QVERIFY(QFile::rename(path, path + ".held"));
#endif
      });
      auto* button = w.findChild<QPushButton*>("bulkRetryFailed");
      auto* status = w.findChild<QLabel*>("bulkStatus");
      QTRY_VERIFY2_WITH_TIMEOUT(!bulk->busy() && !jobs->hasWork() && button->isVisible(),
                                qPrintable(status->text()), waitMs);
#ifdef _WIN32
      lock.reset();
#else
      QVERIFY(QFile::rename(path + ".held", path));
#endif
      QCOMPARE(status->text(), "4 assets changed");
      auto partial = before;
      for (auto it = partial.begin(); it != partial.end(); ++it) if (it.key() != id) ++it.value();
      QCOMPARE(revisions(), partial);
      for (auto theme : {QString("light"), QString("dark")}) {
        action(w, qPrintable("theme." + theme))->trigger();
        capture(button->window(), "result", theme);
      }
      QVERIFY(!jobs->hasWork());
      QVERIFY(w.close());
    }
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    if (!w.hasLibrary()) w.openLibrary(lib);
    auto* jobs = w.findChild<JobCenter*>();
    auto* bulk = w.findChild<BulkController*>();
    QTRY_VERIFY_WITH_TIMEOUT(w.hasLibrary() && w.findChild<DraftQueue*>()->editable() && !jobs->hasWork(), waitMs);
    jobs->openCenter();
    auto* tree = jobs->findChild<QTreeWidget*>("jobTable");
    QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(), 1, waitMs);
    tree->setCurrentItem(tree->topLevelItem(0));
    job = tree->currentItem()->data(0, Qt::UserRole).toString();
    auto retry = [&] { return jobs->findChild<QPushButton*>("jobretryBulk"); };
    QTRY_VERIFY2_WITH_TIMEOUT(retry() && retry()->isEnabled(), qPrintable(tree->currentItem()->text(1)), waitMs);
    QCOMPARE(retry()->accessibleName(), "Retry Failed");
    for (auto theme : {QString("light"), QString("dark")}) {
      action(w, qPrintable("theme." + theme))->trigger();
      jobs->resize(1000, 680);
      capture(jobs, "center", theme);
      jobs->activateWindow();
      QTRY_VERIFY_WITH_TIMEOUT(jobs->isActiveWindow(), waitMs);
      tree->setFocus();
      for (int n = 0; n < 40 && !retry()->hasFocus(); ++n) QTest::keyClick(jobs, Qt::Key_Tab);
      QVERIFY(retry()->hasFocus());
      bool shown = false;
      QTimer::singleShot(0, jobs, [&] {
        auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
        QVERIFY(box);
        auto guard = qScopeGuard([&] { box->reject(); });
        QCOMPARE(box->defaultButton(), box->cancelButton);
        QVERIFY(box->text().contains("1 asset") && box->text().contains("Workshop retry"));
        capture(box, "question", theme);
        shown = true;
        guard.dismiss();
        QTest::keyClick(box, Qt::Key_Return);
      });
      QTest::keyClick(retry(), Qt::Key_Space);
      QVERIFY(shown && !bulk->busy());
    }
    QTimer::singleShot(0, jobs, [&] {
      auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      QVERIFY(box);
      QTest::keyClick(box->primary, Qt::Key_Space);
    });
    QTest::keyClick(retry(), Qt::Key_Space);
    if (retry()) QTest::keyClick(retry(), Qt::Key_Space);
    auto* status = w.findChild<QLabel*>("bulkStatus");
    QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork() && !bulk->busy() && tree->topLevelItemCount() == 2 &&
                              status->text() == "1 asset changed", qPrintable(status->text()), waitMs);
    for (auto& rev : before) ++rev;
    QCOMPARE(revisions(), before);
    jobs->openCenter(job);
    QVERIFY(!retry());
    QCOMPARE(jobs->findChild<QToolButton*>("jobFilter3")->text(), "Problems 0");
    auto retried = [&] {
      for (auto* label : jobs->findChildren<QLabel*>())
        if (label->isVisible() && label->text().contains("Retried in a later job.")) return true;
      return false;
    };
    QTRY_VERIFY_WITH_TIMEOUT(retried(), waitMs);
    for (auto theme : {QString("light"), QString("dark")}) {
      action(w, qPrintable("theme." + theme))->trigger();
      capture(jobs, "retried", theme);
    }
    // Removing just the new record restores the original action and problem.
    const auto first = tree->topLevelItem(0)->data(0, Qt::UserRole).toString();
    jobs->openCenter(first == job ? tree->topLevelItem(1)->data(0, Qt::UserRole).toString() : first);
    auto* remove = jobs->findChild<QAction*>("jobremove");
    QVERIFY(remove && remove->isEnabled());
    QTimer::singleShot(0, jobs, [] {
      auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      QVERIFY(box);
      QTest::keyClick(box->primary, Qt::Key_Space);
    });
    remove->trigger();
    auto* problems = jobs->findChild<QToolButton*>("jobFilter3");
    QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork() && tree->topLevelItemCount() == 1 &&
                              problems->text() == "Problems 1", qPrintable(problems->text()), waitMs);
    jobs->openCenter(job);
    QTRY_VERIFY2_WITH_TIMEOUT(retry() && retry()->isEnabled(), qPrintable(problems->text()), waitMs);
    QVERIFY(!retried());
    QCOMPARE(revisions(), before);
    QVERIFY(!jobs->hasWork());
    QVERIFY(w.close());
  }

  void bulkRetryTrash() {
    QTemporaryDir dir(bulkShots() + "/retry-trash-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    auto options = startup(dir.path());
    QString hide;
    std::atomic_bool block{false};
    options.beforeBulk = [&](size_t, std::stop_token) {
      if (block.exchange(false)) QFile::rename(hide, hide + ".held");
    };
    MainWindow w(options);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* jobs = w.findChild<JobCenter*>();
    auto* bulk = w.findChild<BulkController*>();
    auto* button = w.findChild<QPushButton*>("bulkRetryFailed");
    auto* status = w.findChild<QLabel*>("bulkStatus");
    auto idle = [&] { return !bulk->busy() && !jobs->hasWork(); };
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && w.findChild<DraftQueue*>()->editable(), waitMs);
    chooseRow(c, 0);
    const auto id = c->model->row(0).id;
    const auto active = lib + "/assets/" + id.right(2) + "/" + id + ".zip";
    const auto trash = lib + "/trash/" + id + ".zip";
    auto fail = [&](QString file, QString command) {
      hide = file;
      block = true;
      QTRY_VERIFY2_WITH_TIMEOUT(action(w, qPrintable(command))->isEnabled(), qPrintable(command), waitMs);
      action(w, qPrintable(command))->trigger();
      QTRY_VERIFY2_WITH_TIMEOUT(idle() && button->isVisible() && button->isEnabled(),
                                qPrintable(command + " / " + status->text()), waitMs);
      QVERIFY(QFile::rename(file + ".held", file));
    };
    w.config.data.ask_before_trash = false;
    fail(active, "asset.trash");
    w.config.data.ask_before_trash = true;
    QTimer::singleShot(0, &w, [&] {
      auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      QVERIFY(box);
      QTest::keyClick(box, Qt::Key_Escape);
      QCOMPARE(box->objectName(), "moveToTrash");
    });
    QTest::keyClick(button, Qt::Key_Space);
    QVERIFY(idle() && QFile::exists(active));
    w.config.data.ask_before_trash = false;
    QTest::keyClick(button, Qt::Key_Space);
    QTRY_VERIFY2_WITH_TIMEOUT(idle() && QFile::exists(trash), qPrintable(status->text()), waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(c->searchBar->navigationReady && action(w, "library.show_trash")->isEnabled(), waitMs);
    action(w, "library.show_trash")->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 1, waitMs);
    chooseRow(c, 0);
    fail(trash, "asset.restore");
    QTest::keyClick(button, Qt::Key_Space);
    QTRY_VERIFY2_WITH_TIMEOUT(idle() && QFile::exists(active), qPrintable(status->text()), waitMs);
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 0, waitMs);
    QCOMPARE(libraryFixture("--trash-fixture", lib, id), 0);
    c->reload();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 1, waitMs);
    chooseRow(c, 0);
    int prompts = 0;
    QTimer answer;
    connect(&answer, &QTimer::timeout, &w, [&] {
      auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      if (!box || box->objectName() != "trashConfirm") return;
      ++prompts;
      const auto bytes = QLocale().toString(static_cast<qulonglong>(QFileInfo(trash).size()));
      const auto content = box->text();
      QTest::keyClick(box->primary, Qt::Key_Space);
      QVERIFY2(content.contains(bytes), qPrintable(content));
    });
    answer.start(20);
    fail(trash, "asset.purge");
    QCOMPARE(prompts, 1);
    QTest::keyClick(button, Qt::Key_Space);
    QTRY_VERIFY2_WITH_TIMEOUT(idle() && !QFile::exists(trash), qPrintable(status->text()), waitMs);
    QCOMPARE(prompts, 2);
    QVERIFY(w.close());
  }

  void bulkDrafts() {
    QTemporaryDir dir(bulkShots() + "/drafts-XXXXXX");
    auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    manualMode(w);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* bulk = w.findChild<BulkController*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), waitMs);
    chooseRow(c, 0);
    const auto id = c->model->row(0).id;
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"), waitMs);
    editTitle(w, "Mine");
    chooseRow(c, 1);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"), waitMs);
    editTitle(w, "Second chair");
    chooseRow(c, 0, true);
    editSelection(w, "tags", "add", "Set", "Cancel");
    QVERIFY(!bulk->busy() && drafts->hasChanges());
    QVERIFY(supportTitle(lib, id));
    QTRY_VERIFY_WITH_TIMEOUT(action(w, "asset.bulk")->isEnabled(), waitMs);
    editSelection(w, "tags", "add", "Set", "Write and Continue");
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), waitMs);
    auto summary = w.findChild<QLabel*>("bulkSummary")->text();
    QVERIFY2(w.findChild<QLabel*>("bulkStatus")->text().contains("1 asset changed") && summary.contains("1 not changed"), qPrintable(summary));
    auto* list = w.findChild<QListWidget*>("bulkFailures");
    QCOMPARE(list->count(), 1);
    QVERIFY(list->item(0)->text().contains("unwritten changes"));
    QVERIFY(list->item(0)->toolTip().contains(id) && !list->item(0)->text().contains(id));
    QVERIFY(w.findChild<QDialog*>("bulkProgress")->grab().save(bulkShots() + "/results.png"));
    w.findChild<QPushButton*>("selectFailures")->click();
    QTRY_VERIFY_WITH_TIMEOUT(c->selectionCount() == 1 && !c->traversing(), waitMs);
    QCOMPARE(c->model->row(c->selection->currentIndex().row()).id, id);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("draftRetry"), waitMs);
    drafts->discard(id);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
  }

  void emptyStates() {
    const auto shots = qEnvironmentVariable("AM_SELECTION_SHOTS");
    QTemporaryDir dir(shots + "/empty-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow w(startup(dir.path()));
    w.resize(1180, 760);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    auto* c = w.findChild<Catalog*>();
    auto* open = w.findChild<QToolButton*>("openLibrary");
    QCOMPARE(w.findChild<QLabel*>("catalog")->text(), "Open a library to start.");
    QVERIFY(open && open->isVisible() && open->defaultAction() == action(w, "file.open"));
    QCOMPARE(open->width(), w.findChild<QToolButton*>("newLibrary")->width());
    QCOMPARE(open->width(), w.findChild<QToolButton*>("restoreLibrary")->width());
    for (auto* dock : w.findChildren<QDockWidget*>()) {
      QVERIFY(dock->isHidden());
      const auto id = "view." + dock->objectName().toLatin1();
      QVERIFY(!action(w, id.constData())->isEnabled());
      QVERIFY(action(w, id.constData())->toolTip().contains("library"));
    }
    QTimer::singleShot(0, &w, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      dialog->findChild<QLineEdit*>()->setText(lib);
      dialog->accept();
    });
    open->click();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    QVERIFY(!open->isVisible());
    const auto prompts = [&] {
      for (const auto* name : {"preview", "details", "files"}) {
        auto* host = w.findChild<QDockWidget*>(name);
        const auto hint = QString("Select an asset to see its %1.").arg(name);
        QCOMPARE(host->accessibleDescription(), hint + " Press F1 for help.");
        auto* button = host->findChild<QPushButton*>("panelHelp");
        auto* page = static_cast<QStackedWidget*>(host->widget())->currentWidget();
        auto* label = page->findChild<QLabel*>();
        QVERIFY(label && label->isVisible() && label->alignment() == Qt::AlignCenter);
        QCOMPARE(label->text(), hint);
        if (hint != "Select an asset to see its preview.") {
          QVERIFY(!button);
          continue;
        }
        QVERIFY(button && button->isVisible());
        QCOMPARE(button->text(), "Press F1 for help.");
        const auto palette = button->palette();
        QVERIFY(contrastRatio(palette.window().color(), palette.windowText().color()) >= 4.5);
        QVERIFY(contrastRatio(palette.window().color(), palette.buttonText().color()) >= 4.5);
      }
    };
    for (const auto* theme : {"theme.dark", "theme.light"}) {
      action(w, theme)->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
      prompts();
      QVERIFY(w.grab().save(shots + "/" + theme + ".png"));
    }
    auto* helpButton = w.findChild<QDockWidget*>("preview")->findChild<QPushButton*>("panelHelp");
    helpButton->click();
    auto* help = w.findChild<HelpWindow*>();
    QVERIFY(help && help->isVisible());
    QTRY_COMPARE(help->location(), "gui/preview.md#preview");
    help->close();
    prompts();
    chooseRow(c, 0);
    for (const auto* name : {"preview", "details", "files"}) {
      auto* host = w.findChild<QDockWidget*>(name);
      QVERIFY(host->accessibleDescription().isEmpty());
      if (auto* button = host->findChild<QPushButton*>("panelHelp")) QVERIFY(!button->isVisible());
    }
    auto* edit = c->searchBar->edit;
    edit->setText("tag:unmatched");
    QTest::keyClick(edit, Qt::Key_Return);
    auto* clear = c->findChild<QPushButton*>("clearFilters");
    QTRY_VERIFY_WITH_TIMEOUT(clear->isVisible(), waitMs);
    QCOMPARE(clear->text(), "Clear Filters");
    QCOMPARE(c->findChild<QLabel*>("emptyCatalog")->text(), "No assets match the current filters.");
    prompts();
    QVERIFY(w.grab().save(shots + "/filtered.png"));
    edit->setText("tag:\"");
    QTest::keyClick(edit, Qt::Key_Return);
    QCOMPARE(w.findChild<QLabel*>("queryError")->text(), "Can't read the search text at character 5.");
    QVERIFY(c->findChild<QLabel*>("emptyCatalog")->text().isEmpty());
    QVERIFY(!clear->isVisible());
    edit->setText("tag:unmatched");
    QTest::keyClick(edit, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(clear->isVisible(), waitMs);
    clear->setFocus();
    QTest::keyClick(clear, Qt::Key_Space);
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    QVERIFY(edit->text().isEmpty() && !clear->isVisible());
    QCOMPARE(c->selectionCount(), 0);
    auto* libraryName = w.findChild<QLabel*>("libraryName");
    const auto name = libraryName->text();
    QVERIFY(libraryName->isVisible() && !name.isEmpty());
    QStringList conditions;
    for (int i = 0; i < 30; ++i) conditions << QString("tag:condition%1").arg(i);
    edit->setText("in:trash -" + conditions.join(' ') + " tag:" + QString(160, 'x'));
    QTest::keyClick(edit, Qt::Key_Return);
    auto* reset = w.findChild<QToolButton*>("clearAll");
    QVERIFY(reset && reset->isVisible());
    QTRY_VERIFY(reset->parentWidget()->height() > reset->parentWidget()->parentWidget()->height());
    reset->click();
    QCOMPARE(edit->text(), "in:trash");
    QVERIFY(reset->isHidden());
    edit->setText("in:trash tag:unmatched");
    QTest::keyClick(edit, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(clear->isVisible(), waitMs);
    QCOMPARE(c->findChild<QLabel*>("emptyCatalog")->text(), "No assets match the current filters.");
    QTRY_COMPARE_WITH_TIMEOUT(c->status->text(), "Trash · 0 assets", waitMs);
    QVERIFY(!libraryName->isVisible());
    clear->click();
    QTRY_COMPARE_WITH_TIMEOUT(c->findChild<QLabel*>("emptyCatalog")->text(), "Trash is empty.", waitMs);
    QVERIFY(!clear->isVisible());
    QTRY_COMPARE_WITH_TIMEOUT(c->status->text(), "Trash · 0 assets", waitMs);
    c->searchBar->showScope(false);
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    QTRY_COMPARE_WITH_TIMEOUT(c->status->text(), "4 assets", waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
      w.openLibrary(first);
      auto* c = w.findChild<Catalog*>();
      QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->model->rowCount() == 4, waitMs);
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
      QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(!image.isEmpty() && image.last().at(0).toBool(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->model->rowCount() == 4, waitMs);
      QCOMPARE(c->selectionCount(), 0);
      chooseRow(c, 2);
      const auto otherId = c->model->row(2).id;
      w.openLibrary(first);
      QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->selectionCount() == 1, waitMs);
      QCOMPARE(c->selectedAsset(), next);
      chooseRow(c, 3);
      w.openLibrary(other);
      QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->selectionCount() == 1, waitMs);
      QCOMPARE(c->selectedAsset(), otherId);
      w.openLibrary(first);
      QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->selectionCount() == 1, waitMs);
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
      QTRY_COMPARE_WITH_TIMEOUT(c->selectionCount(), 1, waitMs);
      c->model->pageSize = 1;
      c->model->beforeRead = [&](QString kind, std::stop_token) { if (kind == "page") ++pages; };
      w.openLibrary(first);
      QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->model->more() && !c->model->busy(), waitMs);
      QCOMPARE(pages.load(), 1);
      QCOMPARE(c->selectionCount(), 0);
      QVERIFY(!c->traversing() && !c->status->text().contains("deselected"));
      c->model->fetch(true);
      QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
      QCOMPARE(c->selectionCount(), 0);
    }
    QCOMPARE(libraryFixture("--trash-fixture", first, id), 0);
    MainWindow w(options);
    w.showOnStartup();
    auto* c = w.findChild<Catalog*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 3, waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    chooseRow(c, 3);
    c->model->pageSize = 1;
    c->model->beforeRead = [&](QString kind, std::stop_token stop) {
      if (kind == "page" && ++pages == 2)
        while (hold && !stop.stop_requested()) QThread::msleep(2);
    };
    c->reload();
    QTRY_VERIFY_WITH_TIMEOUT(pages == 2 && c->traversing() && c->model->rowCount() == 1, waitMs);
    chooseRow(c, 0);
    const auto id = c->model->row(0).id;
    hold = false;
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    QCOMPARE(c->selectionCount(), 1);
    QCOMPARE(c->selectedAsset(), id);
    // Reapplying the same filter after a refresh must retain the new selection.
    QTest::keyClick(c->searchBar->edit, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(!c->model->busy() && !c->traversing(), waitMs);
    QCOMPARE(c->selectionCount(), 1);
    QCOMPARE(c->selectedAsset(), id);
  }

 private:
  static QMap<QString, QByteArray> assetFiles(const QString& library) {
    QMap<QString, QByteArray> files;
    QDirIterator it(library, {"*.zip"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
      const auto path = it.next();
      files.insert(path, read(path));
    }
    return files;
  }

  static QString focusStateFor(MainWindow& w) {
    auto* focus = QApplication::focusWidget();
    return QString("focus=%1/%2 active=%3 rows=%4 selection=%5 busy=%6")
        .arg(focus ? focus->metaObject()->className() : "-", focus ? focus->objectName() : "-",
             QApplication::activeWindow() ? QApplication::activeWindow()->windowTitle() : "-")
        .arg(w.catalog->model->rowCount()).arg(w.catalog->selectionCount()).arg(w.bulk->busy());
  }

  static bool focusForKey(QWidget* target) {
    if (!target) return false;
    QPointer<QWidget> guard(target);
    target->window()->activateWindow();
    // A dialog or inline editor may still have a queued focus restore.
    QCoreApplication::processEvents();
    return QTest::qWaitFor([&] {
      if (!guard) return true;
      if (guard->window()->isActiveWindow()) guard->setFocus();
      return guard && guard->hasFocus();
    }, waitMs) && guard;
  }

  static void acceptTrash() {
    QTimer::singleShot(0, [] {
      auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      QVERIFY(box);
      auto guard = qScopeGuard([box] { if (box->isVisible()) box->reject(); });
      QCOMPARE(box->objectName(), "moveToTrash");
      QCOMPARE(box->defaultButton(), box->primary);
      QTest::keyClick(box, Qt::Key_Return);
    });
  }

 private slots:
  void deleteFocus() {
    QTemporaryDir dir(bulkShots() + "/focus-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    auto options = startup(dir.path());
    options.initialLibrary = lib;
    QVERIFY(QDir().mkpath(options.configDir));
    QVERIFY(write(options.configDir + "/keybindings.toml",
                  "version = 1\n[bindings]\n\"asset.trash\" = \"Ctrl+Del\"\n\"asset.copy_id\" = \"Ctrl+F8\"\n"));
    MainWindow w(options);
    w.resize(1280, 900);
    w.show();
    w.activateWindow();
    auto* c = w.catalog;
    QTRY_VERIFY2_WITH_TIMEOUT(w.ready() && c->model->rowCount() == 4 && w.drafts->editable(),
                              qPrintable(focusStateFor(w)), waitMs);
    chooseRow(c, 0);
    QTRY_VERIFY2_WITH_TIMEOUT(w.findChild<QWidget*>("row-title") && action(w, "asset.trash")->isEnabled(),
                              qPrintable(focusStateFor(w)), waitMs);
    const auto before = assetFiles(lib);
    QVERIFY(!before.isEmpty());
    auto press = [&](QWidget* target, bool expect, Qt::KeyboardModifiers modifiers = {}) {
      if (QTest::currentTestFailed()) return;
      QVERIFY(target);
      const auto name = target->objectName();
      QVERIFY2(focusForKey(target), qPrintable(name + " " + focusStateFor(w)));
      qInfo() << "Delete" << modifiers << focusStateFor(w);
      bool asked = false;
      QTimer answer;
      answer.setSingleShot(true);
      connect(&answer, &QTimer::timeout, &w, [&] {
        if (auto* box = w.findChild<rules::Question*>("moveToTrash")) {
          asked = true;
          QTest::keyClick(box, Qt::Key_Escape);
        }
      });
      answer.start(0);
      QTest::keyClick(QApplication::focusWidget(), Qt::Key_Delete, modifiers);
      answer.stop();
      QCOMPARE(asked, expect);
      QVERIFY(!w.bulk->busy());
      QCOMPARE(assetFiles(lib), before);
    };
    QCOMPARE(action(w, "asset.trash")->shortcut(), QKeySequence("Ctrl+Del"));
    QCOMPARE(action(w, "asset.copy_id")->shortcut(), QKeySequence("Ctrl+F8"));
    press(c->searchBar->tree, false, Qt::ControlModifier);
    press(c->cards, true, Qt::ControlModifier);
    if (QTest::currentTestFailed()) return;
    QVERIFY2(focusForKey(c->cards), qPrintable(focusStateFor(w)));
    QTest::keyClick(c->cards, Qt::Key_F8, Qt::ControlModifier);
    QCOMPARE(QApplication::clipboard()->text(), c->selectedAsset());
    w.config.data.keys.erase("asset.trash");
    w.refresh();
    press(c->searchBar->tree, false);
    press(c->inspector->preview, false);
    press(w.findChild<QWidget*>("row-title"), false);
    press(w.findChild<QWidget*>("openJobCenter"), false);
    press(w.toolbar->widgetForAction(action(w, "file.import")), false);
    press(c->cards, true);
    if (QTest::currentTestFailed()) return;
    QVERIFY2(focusForKey(c->cards), qPrintable(focusStateFor(w)));
    QTest::keyClick(c->cards, Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_VERIFY2_WITH_TIMEOUT(c->isTable(), qPrintable(focusStateFor(w)), waitMs);
    press(c->table, true);
    w.config.data.keys["asset.copy_id"] = "Del";
    w.refresh();
    QApplication::clipboard()->clear();
    press(c->table, false);
    QCOMPARE(QApplication::clipboard()->text(), c->selectedAsset());
  }

  void deleteFiles() {
    QTemporaryDir dir(bulkShots() + "/files-XXXXXX");
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("library");
    QVERIFY(viewerFixture(options.initialLibrary, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(options.initialLibrary)) return;
    MainWindow w(options);
    w.resize(1280, 900);
    w.show();
    auto* c = w.catalog;
    QTRY_VERIFY2_WITH_TIMEOUT(w.ready() && c->model->rowCount() == 4 && w.drafts->editable(),
                              qPrintable(focusStateFor(w)), waitMs);
    chooseRow(c, 0);
    const auto before = assetFiles(options.initialLibrary);
    QVERIFY(!before.empty());
    for (int mode : {0, 1, 2}) {
      if (mode) c->inspector->open(mode == 2);
      auto* host = mode == 0 ? static_cast<QWidget*>(&w) :
          (mode == 1 ? c->inspector->viewer.data() : c->inspector->separate.data());
      QVERIFY(host);
      auto* files = host->findChild<QTreeWidget*>("fileList");
      QVERIFY(files);
      QTRY_VERIFY2_WITH_TIMEOUT(files->isVisible() && files->topLevelItemCount() && w.fileActions->reason(
          mode ? host->findChild<Inspector*>() : c->inspector).isEmpty(), qPrintable(focusStateFor(w)), waitMs);
      auto focus = [&] {
        files->window()->activateWindow();
        files->setFocus();
        QTRY_VERIFY2_WITH_TIMEOUT(files->hasFocus(), qPrintable(focusStateFor(w)), waitMs);
      };
      focus();
      files->setCurrentItem(nullptr);
      QTest::keyClick(files, Qt::Key_Delete);
      QVERIFY(!w.findChild<rules::Question*>() && !w.bulk->busy());
      QCOMPARE(assetFiles(options.initialLibrary), before);
      auto* item = files->topLevelItem(0);
      const auto name = item->text(0);
      files->setCurrentItem(item);
      focus();
      w.options.safe = true;
      QTest::keyClick(files, Qt::Key_Delete);
      w.options.safe = false;
      QVERIFY(!w.findChild<rules::Question*>() && !w.bulk->busy());
      QCOMPARE(assetFiles(options.initialLibrary), before);
      QTest::keyClick(files, Qt::Key_Delete);
      auto question = [&] { return w.findChild<rules::Question*>("fileConfirmation"); };
      QTRY_VERIFY2_WITH_TIMEOUT(question() && question()->isVisible(), qPrintable(focusStateFor(w)), waitMs);
      auto* box = question();
      QCOMPARE(box->windowTitle(), "Remove File");
      QVERIFY2(box->text().contains(name), qPrintable(box->text()));
      QCOMPARE(box->defaultButton(), box->cancelButton);
      QTest::keyClick(box, Qt::Key_Return);
      QTRY_VERIFY2_WITH_TIMEOUT(!question(), qPrintable(focusStateFor(w)), waitMs);
      QCOMPARE(assetFiles(options.initialLibrary), before);
      if (mode) host->close();
    }
  }

  void deleteQuestion() {
    QTemporaryDir dir(bulkShots() + "/question-XXXXXX");
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("library");
    QVERIFY(viewerFixture(options.initialLibrary, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(options.initialLibrary)) return;
    MainWindow w(options);
    w.show();
    auto* c = w.catalog;
    QTRY_VERIFY2_WITH_TIMEOUT(w.ready() && c->model->rowCount() == 4 && w.drafts->editable(),
                              qPrintable(focusStateFor(w)), waitMs);
    chooseRow(c, 0);
    QTRY_VERIFY2_WITH_TIMEOUT(action(w, "asset.trash")->isEnabled(), qPrintable(focusStateFor(w)), waitMs);
    QTRY_VERIFY2_WITH_TIMEOUT(w.findChild<QToolButton*>("edit-title"), qPrintable(focusStateFor(w)), waitMs);
    const auto before = assetFiles(options.initialLibrary);
    for (int step : {0, 1, 2}) {
      QTimer timeout;
      timeout.setSingleShot(true);
      connect(&timeout, &QTimer::timeout, &w, [&] {
        const auto state = QString("step=%1 ").arg(step) + focusStateFor(w);
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) dialog->reject();
        QFAIL(qPrintable(state));
      });
      timeout.start(waitMs);
      if (step == 1) {
        w.config.data.write_changes = "manual";
        // Details may be rebuilding this row.
        QTRY_VERIFY2_WITH_TIMEOUT(focusForKey(w.findChild<QWidget*>("row-title")), qPrintable(focusStateFor(w)), waitMs);
        editTitle(w, "Draft");
        QTRY_VERIFY2_WITH_TIMEOUT(w.drafts->hasChanges(), qPrintable(focusStateFor(w)), waitMs);
      }
      if (step == 2) chooseRow(c, 1, true);
      bool seen = false;
      QTimer answer;
      answer.setSingleShot(true);
      connect(&answer, &QTimer::timeout, &w, [&] {
        auto* box = w.findChild<rules::Question*>("moveToTrash");
        QVERIFY(box);
        auto guard = qScopeGuard([box] { if (box->isVisible()) box->reject(); });
        seen = true;
        QCOMPARE(box->defaultButton(), step ? box->cancelButton : box->primary);
        QVERIFY(box->text().contains(step == 2 ? "You can restore them from Trash." : "You can restore it from Trash."));
        if (step == 2) QVERIFY(box->text().contains("Move 2 assets"));
        auto* check = box->findChild<QCheckBox*>();
        QVERIFY(check && !check->isChecked());
        check->setFocus();
        QTest::keyClick(check, Qt::Key_Space);
        QVERIFY(check->isChecked());
        if (step == 2) {
          box->primary->setFocus();
          QTest::keyClick(box->primary, Qt::Key_Return);
        } else QTest::keyClick(check, Qt::Key_Escape);
      });
      QVERIFY2(focusForKey(c->searchBar->tree), qPrintable(focusStateFor(w)));
      qInfo() << "Trash question" << step << focusStateFor(w);
      if (step == 1) {
        QTimer palette;
        palette.setSingleShot(true);
        connect(&palette, &QTimer::timeout, &w, [&] {
          auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
          QVERIFY(dialog);
          auto guard = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
          auto* filter = dialog->findChild<QLineEdit*>();
          QVERIFY2(focusForKey(filter), qPrintable(focusStateFor(w)));
          QTest::keyClicks(filter, "Move to Trash");
          answer.start(0);
          QTest::keyClick(filter, Qt::Key_Return);
        });
        palette.start(0);
        QTest::keyClick(c->searchBar->tree, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
      } else {
        if (!step) QTest::keyClick(c->searchBar->tree, Qt::Key_A, Qt::AltModifier);
        else c->cards->customContextMenuRequested(c->cards->visualRect(c->model->index(0, 0)).center());
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        QVERIFY(menu && menu->actions().contains(action(w, "asset.trash")));
        menu->setActiveAction(action(w, "asset.trash"));
        answer.start(0);
        QTest::keyClick(menu, Qt::Key_Return);
      }
      QVERIFY(seen);
      if (step < 2) {
        QVERIFY(w.config.data.ask_before_trash);
        QCOMPARE(assetFiles(options.initialLibrary), before);
      }
    }
    QTRY_VERIFY2_WITH_TIMEOUT(w.ready() && !w.bulk->busy() && c->model->rowCount() == 2,
                              qPrintable(focusStateFor(w)), waitMs);
    QVERIFY(!readSettings(dir.path(), options.configDir).data.ask_before_trash);
    chooseRow(c, 0);
    QVERIFY2(focusForKey(c->cards), qPrintable(focusStateFor(w)));
    QTRY_VERIFY2_WITH_TIMEOUT(c->cards->hasFocus() && action(w, "asset.trash")->isEnabled(),
                              qPrintable(focusStateFor(w)), waitMs);
    QTest::keyClick(c->cards, Qt::Key_Delete);
    QTRY_VERIFY2_WITH_TIMEOUT(c->model->rowCount() == 1 && !w.bulk->busy(), qPrintable(focusStateFor(w)), waitMs);
  }

  void menuStates() {
    QTemporaryDir dir(bulkShots() + "/menu-XXXXXX");
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("library");
    QVERIFY(viewerFixture(options.initialLibrary, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    for (bool safe : {false, true}) {
      options.safe = safe;
      MainWindow w(options);
      w.show();
      auto* c = w.catalog;
      QTRY_VERIFY2_WITH_TIMEOUT(w.ready() && c->model->rowCount() == 4, qPrintable(focusStateFor(w)), waitMs);
      QVERIFY(w.menuBar()->sizeHint().width() <= 880);
      auto visible = [](QMenu* menu) {
        QStringList names;
        for (auto* a : menu->actions())
          if (a->isVisible()) names << (a->isSeparator() ? "|" : a->text().remove('&'));
        return names;
      };
      auto checkKeys = [&](QWidget* menu) {
        QSet<int> used;
        for (auto* a : menu->actions()) {
          if (!a->isVisible() || a->isSeparator()) continue;
          const auto key = QKeySequence::mnemonic(a->text());
          QVERIFY2(!key.isEmpty(), qPrintable(a->text()));
          const int value = key[0].toCombined();
          QVERIFY2(!used.contains(value), qPrintable(a->text()));
          used.insert(value);
        }
      };
      // Include state-dependent paths even when the current selection hides the action.
      QSet<QString> paths;
      for (auto* command : w.registry().all()) {
        const auto id = QString::fromStdString(command->id);
        if (id == "view.toggle_catalog" || id.startsWith("jobs.")) continue;
        const auto* item = action(w, command->id.c_str());
        const bool conditional = id == "search.formats" || id == "asset.restore" ||
                                 id == "asset.purge" || id == "asset.trash";
        if (!conditional && !std::ranges::any_of(w.menus, [item](auto* menu) {
              return menu->actions().contains(item);
            })) continue;
        for (bool table : {true, false}) {
          auto path = commandPath(*command, table).replace(" / ", " → ");
          paths.insert(path);
          paths.insert(path.section(" → ", 0, 1));
        }
      }
      const QDir guide(QCoreApplication::applicationDirPath() + "/help/gui");
      const QRegularExpression link(R"(\*\*((?:File|Edit|View|Library|Asset|Jobs|Workspace|Search|Help) → [^*\n]+)\*\*)");
      for (const auto& page : guide.entryList({"*.md"})) {
        if (page == "changelog.md") continue;
        auto matches = link.globalMatch(QString::fromUtf8(read(guide.filePath(page))));
        while (matches.hasNext()) {
          auto path = matches.next().captured(1);
          if (path.startsWith("File → Settings… → ")) path = "File → Settings…";
          if (path == "Edit → Edit N Assets…") path = "Edit → Edit Selected Assets…";
          QVERIFY2(paths.contains(path), qPrintable(page + " / " + path));
        }
      }
      checkKeys(w.menuBar());
      for (auto* a : w.menuBar()->actions()) {
        w.activateWindow();
        QTRY_VERIFY2_WITH_TIMEOUT(w.isActiveWindow(), qPrintable(focusStateFor(w)), waitMs);
        QTest::keySequence(&w, QKeySequence::mnemonic(a->text()));
        QTRY_VERIFY2_WITH_TIMEOUT(a->menu()->isVisible(), qPrintable(a->text() + focusStateFor(w)), waitMs);
        QTest::keyClick(a->menu(), Qt::Key_Escape);
      }
      chooseRow(c, 0);
      for (bool rows : {false, true}) {
        c->setTable(rows);
        QCOMPARE(visible(w.menus.value("View")), QStringList({"Cards", "Table", "|",
                 rows ? "Columns…" : "Card Fields", rows ? "Row Height" : "Thumbnail Size",
                 "Sort By", "Blur Sensitive Assets", "|", "Panels", "Toolbar", "Theme"}));
        for (auto* menu : w.menus) checkKeys(menu);
      }
      c->searchBar->query["trash"] = "include";
      c->model->rows[0].trashed = true;
      w.refresh();
      auto* asset = w.menus.value("Asset");
      const QStringList prefix{"New Asset…", "|", "Open", "Open in New Window", "|", "Add Files…",
                               "Export Selected Assets…", "|"};
      QCOMPARE(visible(asset), prefix + QStringList({"Restore", "Delete Permanently…"}));
      chooseRow(c, 1, true);
      w.refresh();
      QCOMPARE(visible(asset), prefix + QStringList({"Move to Trash", "Restore", "Delete Permanently…"}));
      for (const char* id : {"asset.trash", "asset.restore", "asset.purge"}) QVERIFY(!action(w, id)->isEnabled());
      c->selection->clearSelection();
      w.refresh();
      QCOMPARE(visible(asset), prefix + QStringList({"Move to Trash"}));
      QVERIFY(!action(w, "asset.trash")->isEnabled());
    }
  }

  void trashActions() {
    QTemporaryDir dir(bulkShots() + "/trash-XXXXXX");
    auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.resize(1200, 800);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    manualMode(w);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* bulk = w.findChild<BulkController*>();
    auto* drafts = w.findChild<DraftQueue*>();
    auto waitRows = [&](int n) {
      QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy() && drafts->editable() && !c->traversing() &&
                               !c->model->busy() && c->model->rowCount() == n, waitMs);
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
    acceptTrash();
    QTest::keyClick(c->cards, Qt::Key_Delete);
    QVERIFY(bulk->busy());
    auto* undo = w.findChild<QPushButton*>("undoTrash");
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), waitMs);
    QVERIFY2(undo->isVisible(), qPrintable(w.findChild<QLabel*>("bulkStatus")->text()));
    waitRows(3);
    QCOMPARE(undo->text(), "Undo");
    QCOMPARE(w.findChild<QLabel*>("trashStatus")->text(), "Moved 1 to Trash");
    auto* tree = c->searchBar->tree;
    const auto trashCount = [tree] {
      auto items = tree->findItems("Trash", Qt::MatchRecursive | Qt::MatchExactly);
      return items.empty() ? QString{} : items.first()->text(1);
    };
    QTRY_COMPARE_WITH_TIMEOUT(trashCount(), "1", waitMs);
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
    QTRY_COMPARE_WITH_TIMEOUT(trashCount(), "0", waitMs);
    waitRows(4);
    QCOMPARE(c->selectionCount(), 1);
    QCOMPARE(c->selectedAsset(), id);
    QTRY_VERIFY2_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"),
        qPrintable(QString("sel=%1 cur=%2 rows=%3 busy=%4 trav=%5 editable=%6 details=%7")
            .arg(c->selectionCount()).arg(c->selection->currentIndex().row()).arg(c->model->rowCount())
            .arg(c->model->busy()).arg(c->traversing()).arg(drafts->editable())
            .arg(w.findChild<QLabel*>("assetDetails")->text().left(60))), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(drafts->summary(id).contains("Restore"), waitMs);
    waitRows(3);
    chooseRow(c, 0);
    chooseRow(c, 1, true);
    acceptTrash();
    action(w, "asset.trash")->trigger();
    waitRows(1);
    QTRY_COMPARE_WITH_TIMEOUT(trashCount(), "3", waitMs);
    auto items = tree->findItems("Trash", Qt::MatchRecursive | Qt::MatchExactly);
    QVERIFY(!items.isEmpty());
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualItemRect(items.front()).center());
    waitRows(3);
    QCOMPARE(input->text(), "in:trash");
    QTRY_COMPARE_WITH_TIMEOUT(c->status->text(), "Trash · 3 assets", waitMs);
    QVERIFY(!w.findChild<QLabel*>("libraryName")->isVisible());
    auto chooseDirty = [&] {
      for (int i = 0; i < c->model->rowCount(); ++i)
        if (c->model->row(i).id == id) { chooseRow(c, i); return; }
      QFAIL("Draft asset missing");
    };
    chooseDirty();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("draftRetry"), waitMs);
    auto* edit = w.findChild<QPushButton*>("editDetails");
    QVERIFY(edit->isEnabled() && edit->toolTip().contains("Restore"));
    auto* cover = w.findChild<QPushButton*>("detailsCover");
    QVERIFY(!cover->isEnabled() && cover->toolTip().contains("Restore"));
    QVERIFY(action(w, "asset.edit_details")->isEnabled() && !setCover->isEnabled());
    QVERIFY(!action(w, "asset.new")->isEnabled());
    QVERIFY(!action(w, "asset.add_files")->isEnabled());
    QVERIFY(action(w, "asset.add_files")->toolTip().contains("Restore"));
    edit->click();
    auto* readOnly = w.findChild<QWidget*>("detailsWindow");
    QVERIFY(readOnly && readOnly->findChild<QLabel*>("editorReason")->text().contains("Restore"));
    QVERIFY(!readOnly->findChild<QLineEdit*>("inlineTitle")->isEnabled());
    QVERIFY(readOnly->findChild<QPushButton*>("addSource") && !readOnly->findChild<QPushButton*>("addSource")->isEnabled());
    QVERIFY(w.findChild<QWidget*>("sourceDetails"));
    auto* sourceName = readOnly->findChild<QLineEdit*>("sourceName");
    QVERIFY(sourceName && sourceName->text() == "Studio" && !sourceName->isEnabled());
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
        auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
        if (!box) return;
        poll.stop();
        auto guard = qScopeGuard([&] { box->reject(); });
        QCOMPARE(box->objectName(), "trashConfirm");
        QVERIFY(box->text().contains(QString("delete %1 asset").arg(count)));
        QVERIFY(box->text().contains("bytes") && box->text().contains("This cannot be undone"));
        QCOMPARE(box->text().contains("Unwritten changes"), dirty);
        QCOMPARE(box->defaultButton(), box->cancelButton);
        if (dirty) QVERIFY(box->grab().save(bulkShots() + "/delete.png"));
        shown = true;
        guard.dismiss();
        if (!accept) { QTest::keyClick(box, Qt::Key_Return); return; }
        for (auto* b : box->choices->buttons())
          if (b == box->primary) { b->click(); return; }
        box->reject();
        QFAIL("Missing delete button");
      });
      poll.start(10);
      QVERIFY(action(w, command)->isEnabled());
      action(w, command)->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(shown && !bulk->busy(), waitMs);
    };
    purge("asset.purge", false, 1, true);
    waitRows(3);
    QVERIFY(drafts->hasChanges());
    purge("asset.purge", true, 1, true);
    waitRows(2);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    chooseRow(c, 0);
    action(w, "asset.restore")->trigger();
    waitRows(1);
    QTRY_COMPARE_WITH_TIMEOUT(trashCount(), "1", waitMs);
    purge("library.empty_trash", false, 1, false);
    waitRows(1);
    purge("library.empty_trash", true, 1, false);
    waitRows(0);
    QTRY_COMPARE_WITH_TIMEOUT(trashCount(), "0", waitMs);
    QTRY_COMPARE_WITH_TIMEOUT(c->status->text(), "Trash · 0 assets", waitMs);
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
      guard.start(waitMs);
      shown.start();
      answerDraft(w, "Wait and Close");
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
        QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
        if (!w.hasLibrary()) w.openLibrary(lib);
        auto* c = w.findChild<Catalog*>();
        QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && w.findChild<DraftQueue*>()->editable(), waitMs);
        c->selectEverything();
        editSelection(w, "tags", "add", wait ? "Wait" : choice == Choice::change ? "Pause" : "Resume");
        QTRY_COMPARE_WITH_TIMEOUT(reached.available(), 1, waitMs);
        reached.acquire();
        QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QLabel*>("bulkStatus")->text().contains("2 of 4"), waitMs);
        if (choice != Choice::change) for (QString theme : {QString("light"), QString("dark")}) {
          action(w, qPrintable("theme." + theme))->trigger();
          w.resize(wait ? QSize(640, 480) : QSize(1000, 680));
          QTimer::singleShot(0, &w, [&] {
            auto* box = w.findChild<rules::Question*>("closeJobs");
            QVERIFY(box);
            auto saved = box->grab().save(shots + "/close-" + theme + (wait ? "-640" : "") + ".png");
            auto caption = box->defaultButton()->text().remove('&');
            box->reject();
            QVERIFY(saved);
            QCOMPARE(caption, "Pause and Close");
          });
          QVERIFY(!w.close());
        }
        if (choice == Choice::pause) {
          answerDraft(w, "Pause and Close");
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
        QTRY_VERIFY_WITH_TIMEOUT(resumed.ready(), waitMs);
        if (!resumed.hasLibrary()) resumed.openLibrary(lib);
        QTRY_COMPARE_WITH_TIMEOUT(reached.available(), 1, waitMs);
        reached.acquire();
        QTRY_VERIFY_WITH_TIMEOUT(resumed.hasLibrary() && state() == "running", waitMs);
        QTRY_VERIFY_WITH_TIMEOUT(resumed.findChild<JobCenter*>()->hasWork(), waitMs);
        QVERIFY(!resumed.findChild<BulkController*>()->hasJob());
        waitAndClose(resumed, true, false);
        release.dismiss();
        QCOMPARE(state(), "queued");
      }
      MainWindow next(startup(dir.path()));
      next.show();
      QTRY_VERIFY_WITH_TIMEOUT(next.ready(), waitMs);
      if (!next.hasLibrary()) next.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(next.hasLibrary(), waitMs);
      action(next, "library.jobs")->trigger();
      auto* jobs = next.findChild<JobCenter*>();
      QTRY_VERIFY_WITH_TIMEOUT(!jobs->hasWork() && state() == "succeeded", waitMs);
      auto* tree = jobs->findChild<QTreeWidget*>("jobTable");
      QTRY_VERIFY(tree->topLevelItemCount() > 0);
      QVERIFY(tree->topLevelItem(0)->text(0).contains("4 assets"));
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    auto* bulk = w.findChild<BulkController*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && c->searchBar->navigationReady, waitMs);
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
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 3, waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("tagChips"), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(drafts->editable(), waitMs);
    auto* add = m->findChild<QPushButton*>("tagAdd");
    QTRY_VERIFY(add->isEnabled());
    add->click();
    QTRY_VERIFY_WITH_TIMEOUT(current() == "Wood" &&
                             m->findChild<QPushButton*>("tagDisplay")->isVisible(), waitMs);
    auto oak = model->match(model->index(0, 0), Qt::DisplayRole, "Oak").first();
    list->selectionModel()->select(oak, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    QTRY_VERIFY_WITH_TIMEOUT(m->findChild<QLabel*>("managerDetails")->text().contains("4 assets"), waitMs);
    QVERIFY(m->grab().save(shots + "/tags.png"));
    search->setText("Oak");
    list->setCurrentIndex(model->index(0, 0));
    QTRY_COMPARE(current(), "Oak");
    QTimer::singleShot(0, m, [m] {
      auto* form = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(form);
      auto close = qScopeGuard([form] { if (form->isVisible()) form->reject(); });
      auto* input = form->findChild<QLineEdit*>("tagDestination");
      QVERIFY(input);
      QTest::keyClicks(input, "Timber");
      m->reload();
      QVERIFY(!m->findChild<QPushButton*>("replaceTags")->isEnabled());
      QTRY_VERIFY2_WITH_TIMEOUT(m->findChild<QPushButton*>("replaceTags")->isEnabled(),
          qPrintable(m->findChild<QLabel*>("managerStatus")->text()), waitMs);
      QCOMPARE(input->text(), "Timber");
      QTest::keyClick(input, Qt::Key_Return);
    });
    QTest::keyClick(m->findChild<QPushButton*>("replaceTags"), Qt::Key_Space);
    auto* start = w.findChild<QPushButton*>("startBulk");
    QTRY_VERIFY_WITH_TIMEOUT((start = w.findChild<QPushButton*>("startBulk")) && start->isEnabled(), waitMs);
    QVERIFY(w.findChild<QLabel*>("planTotals")->text().contains("Rewrites 1 asset files"));
    QVERIFY(w.findChild<QLabel*>("planTotals")->text().contains("0 assets in Trash"));
    start->click();
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(model->index(0, 1).data().toString().startsWith("synonym of"), waitMs);
    m->findChild<QPushButton*>("showAssets")->click();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->total(), 1, waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* bulk = w.findChild<BulkController*>();
    auto* nav = c->searchBar->tree;
    const auto seats = [&] { return nav->findItems("Seats", Qt::MatchRecursive | Qt::MatchExactly); };
    QTRY_VERIFY_WITH_TIMEOUT(c->searchBar->navigationReady && !seats().empty() &&
                             w.findChild<DraftQueue*>()->editable(), waitMs);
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
    QTRY_COMPARE_WITH_TIMEOUT(list->currentIndex().data().toString(), "Seats", waitMs);
    QCOMPARE(list->currentIndex().siblingAtColumn(2).data().toString(), "4");
    QCOMPARE(model->index(0, 3).data().toString(), "4");
    // A late index change reloads the manager: the rows stay, the buttons are
    // unavailable for a moment, and a click would be lost.
    auto available = [&](const char* id) { return m->findChild<QPushButton*>(id)->isEnabled(); };
    auto click = [&](const char* id) { QVERIFY(available(id)); m->findChild<QPushButton*>(id)->click(); };
    QTRY_VERIFY_WITH_TIMEOUT(available("categoryAdd"), waitMs);
    QTimer::singleShot(0, m, [] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      dialog->findChild<QLineEdit*>("categoryName")->setText("Other");
      dialog->findChild<QLineEdit*>("categoryInside")->setText("Top level");
      QTest::keyClick(dialog->findChild<QPushButton*>("moreOptions"), Qt::Key_Space);
      dialog->findChild<QLineEdit*>("categoryDisplay")->setText("Destination");
      dialog->findChild<QSpinBox*>("categoryOrder")->setValue(1);
      QTest::keyClick(dialog, Qt::Key_Return);
    });
    click("categoryAdd");
    QTRY_COMPARE_WITH_TIMEOUT(list->currentIndex().data().toString(), "Other", waitMs);
    list->setCurrentIndex(model->index(0, 0));
    QCOMPARE(list->currentIndex().data().toString(), "Furniture");
    QVERIFY(m->grab().save(shots + "/categories.png"));
    auto move = [&](QString parent) {
      QTRY_VERIFY_WITH_TIMEOUT(available("categoryMove"), waitMs);
      QTimer::singleShot(0, m, [parent] {
        auto* input = QApplication::activeModalWidget();
        auto* name = input->findChild<QLineEdit*>("categoryName");
        auto* inside = input->findChild<QLineEdit*>("categoryInside");
        if (!parent.isEmpty()) {
          auto close = qScopeGuard([input] { input->close(); });
          QTest::keyClick(name, Qt::Key_Return);
          auto* error = input->findChild<QLabel*>("formError");
          QVERIFY(error->text().contains("not changed"));
          name->setText("New/Name");
          for (auto path : {parent, parent + " / Seats"}) {
            inside->setText(path);
            QTest::keyClick(name, Qt::Key_Return);
            QVERIFY(error->text().contains("descendant"));
            QCOMPARE(name->text(), "New/Name");
          }
          QTest::keyClick(input, Qt::Key_Escape);
          return;
        }
        name->setText("Other");
        QTest::keyClick(name, Qt::Key_Return);
      });
      click("categoryMove");
    };
    move("Furniture");
    QVERIFY(!bulk->busy());
    QTRY_VERIFY_WITH_TIMEOUT(available("categoryMove"), waitMs);
    bool warned = false;
    QTimer::singleShot(0, m, [&] {
      QTimer::singleShot(0, m, [&] {
        auto* warning = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
        if (!warning) return;
        warned = warning->text().contains("0 assets");
        warning->primary->click();
      });
    });
    move({});
    QVERIFY(warned);
    QPushButton* start = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((start = w.findChild<QPushButton*>("startBulk")) && start->isEnabled(), waitMs);
    start->click();
    QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy() && model->rowCount() == 1 &&
                             model->index(0, 3).data().toString() == "4", waitMs);
    QCOMPARE(model->index(0, 1).data().toString(), "shown as “Destination”");
    QCOMPARE(model->index(0, 0, model->index(0, 0)).data().toString(), "Seats");
    QTRY_VERIFY_WITH_TIMEOUT(available("categoryRemove"), waitMs);
    click("categoryRemove");
    QTRY_COMPARE_WITH_TIMEOUT(model->index(0, 1).data().toString(), "", waitMs);
    // Losing the library closes the manager even while its own dialog is open.
    QTRY_VERIFY_WITH_TIMEOUT(available("categoryEdit"), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* bulk = w.findChild<BulkController*>();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<DraftQueue*>()->editable(), waitMs);
    action(w, "library.manage")->trigger();
    auto* m = w.findChild<TagManager*>();
    QVERIFY(m);
    m->findChild<QTabBar*>()->setCurrentIndex(2);
    auto* list = m->findChild<QTreeView*>("managerList");
    auto* model = list->model();
    auto click = [&](const char* name) {
      auto* button = m->findChild<QPushButton*>(name);
      button->setFocus();
      QTest::keyClick(button, Qt::Key_Space);
    };
    auto waitPlan = [&] {
      QPushButton* start = nullptr;
      QTRY_VERIFY_WITH_TIMEOUT((start = w.findChild<QPushButton*>("startBulk")) && start->isEnabled(), waitMs);
      QVERIFY(w.findChild<QLabel*>("planTotals")->text().contains("1 asset will change"));
      start->click();
      QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy() && !w.findChild<QPushButton*>("startBulk"), waitMs);
      QTRY_VERIFY_WITH_TIMEOUT(m->findChild<QPushButton*>("renameField")->isEnabled(), waitMs);
    };
    QTRY_COMPARE_WITH_TIMEOUT(model->index(0, 3).data().toString(), "1", waitMs);
    QCOMPARE(model->index(0, 0).data().toString(), "Height");
    QTimer::singleShot(0, m, [] {
      auto* dialog = qobject_cast<rules::NameDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto* edit = dialog->findChild<QLineEdit*>("nameInput");
      if (!edit->text().isEmpty()) QCOMPARE(edit->selectedText(), edit->text());
      edit->setText("Length");
      dialog->findChild<QPushButton*>("nameAction")->click();
    });
    click("renameField");
    QTRY_COMPARE_WITH_TIMEOUT(model->index(0, 0).data().toString(), "Length", waitMs);
    click("propagateField");
    waitPlan();
    click("clearField");
    waitPlan();
    QTRY_COMPARE_WITH_TIMEOUT(model->index(0, 3).data().toString(), "0", waitMs);
    QVERIFY(w.close());
  }

  void managerOptions() {
    auto shots = qEnvironmentVariable("AM_MANAGER_SHOTS");
    QTemporaryDir dir(shots + "/fields-XXXXXX");
    auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<DraftQueue*>()->editable(), waitMs);
    action(w, "library.manage")->trigger();
    auto* m = w.findChild<TagManager*>();
    QVERIFY(m);
    m->findChild<QTabBar*>()->setCurrentIndex(2);
    auto* list = m->findChild<QTreeView*>("managerList");
    auto* model = list->model();
    auto click = [&](const char* name) {
      auto* button = m->findChild<QPushButton*>(name);
      button->setFocus();
      QTest::keyClick(button, Qt::Key_Space);
    };
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 1, waitMs);
    QTimer::singleShot(0, m, [] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      dialog->findChild<QLineEdit*>("fieldName")->setText("Color");
      auto* type = dialog->findChild<QComboBox*>("fieldType");
      auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
      QCOMPARE(type->itemText(type->findData("string")), "Short text");
      QCOMPARE(type->itemText(type->findData("text")), "Text");
      QCOMPARE(type->itemText(type->findData("integer")), "Whole number");
      QCOMPARE(type->itemText(type->findData("decimal")), "Decimal number");
      QCOMPARE(type->itemText(type->findData("boolean")), "Yes / No");
      QCOMPARE(type->itemText(type->findData("date")), "Date");
      QCOMPARE(type->itemText(type->findData("datetime")), "Date and time");
      QCOMPARE(type->itemText(type->findData("enum")), "List");
      QCOMPARE(type->itemText(type->findData("multi_enum")), "List with several choices");
      QCOMPARE(type->itemText(type->findData("url")), "Link");
      QCOMPARE(type->itemText(type->findData("file_ref")), "Attached file");
      auto* unit = dialog->findChild<QLineEdit*>("fieldUnit");
      auto* measures = dialog->findChild<QLineEdit*>("fieldMeasures");
      for (int i = 0; i < type->count(); ++i) {
        type->setCurrentIndex(i);
        const auto code = type->currentData().toString();
        QCOMPARE(unit->isVisible(), code == "integer" || code == "decimal");
        QCOMPARE(measures->isVisible(), unit->isVisible());
        QCOMPARE(dialog->findChild<QLineEdit*>("firstOption")->isVisible(), code.endsWith("enum"));
      }
      type->setCurrentIndex(type->findData("decimal"));
      measures->setText("Length");
      unit->setText("mm");
      type->setCurrentIndex(type->findData("enum"));
      QTest::keyClick(dialog, Qt::Key_Return);
      QCOMPARE(dialog->findChild<QLabel*>("formError")->text(), "Enter an option label.");
      QCOMPARE(dialog->findChild<QLineEdit*>("fieldName")->text(), "Color");
      dialog->findChild<QLineEdit*>("firstOption")->setText("Red");
      QTest::keyClick(dialog, Qt::Key_Return);
      QTRY_VERIFY2_WITH_TIMEOUT(!dialog->isVisible(), qPrintable(dialog->findChild<QLabel*>("formError")->text()), waitMs);
    });
    click("defineField");
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 2, waitMs);
    list->setCurrentIndex(model->index(0, 0));
    auto reader = am::catalog::query::Service::open(lib.toStdU16String());
    QVERIFY(reader);
    auto data = reader->manager_values();
    QVERIFY(data);
    for (const auto& [id, field] : data->fields) if (field.definition.at("name") == "Color") {
      QVERIFY(!field.definition.contains("unit"));
      QVERIFY(!field.definition.contains("dimension"));
    }
    auto* options = m->findChild<QListWidget*>("fieldOptions");
    auto enterOption = [&](QString label, QString error = {}) {
      QTimer::singleShot(0, m, [label, error] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
        QVERIFY(!dialog->findChild<QLineEdit*>("optionId"));
        auto* input = dialog->findChild<QLineEdit*>("optionLabel");
        input->setText(label);
        QTest::keyClick(input, Qt::Key_Return);
        auto* reason = dialog->findChild<QLabel*>("formError");
        if (error.isEmpty()) {
          QTRY_VERIFY2_WITH_TIMEOUT(!dialog->isVisible(), qPrintable(reason->text()), waitMs);
        } else {
          QCOMPARE(reason->text(), error);
          QCOMPARE(input->text(), label);
          QTest::keyClick(input, Qt::Key_Escape);
        }
      });
      click("addOption");
    };
    QCOMPARE(model->index(0, 1).data().toString(), "List");
    enterOption("  Blue  ");
    QTRY_COMPARE_WITH_TIMEOUT(options->count(), 2, waitMs);
    enterOption("   ", "Enter an option label.");
    enterOption("Blue", "An active option already has this label.");
    options->setFocus();
    QTest::keyClick(options, Qt::Key_Home);
    QTest::keyClick(options, Qt::Key_F10, Qt::ShiftModifier);
    auto* menu = options->findChild<QMenu*>();
    QVERIFY(menu && menu->isVisible());
    QTimer::singleShot(0, m, [] {
      auto* dialog = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
      QVERIFY(dialog->text().contains("Red"));
      QTest::keyClick(dialog->primary, Qt::Key_Space);
    });
    QTest::keyClick(menu, Qt::Key_Down);
    QTest::keyClick(menu, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(options->item(0)->text(), "Red (deprecated)", waitMs);
    for (const auto& label : QStringList{"Red", "Київ", "東京", "red"}) {
      enterOption(label);
      QTRY_VERIFY2_WITH_TIMEOUT(!options->findItems(label, Qt::MatchExactly).empty(), qPrintable(label), waitMs);
      auto* item = options->findItems(label, Qt::MatchExactly).front();
      const auto code = label == "Red" ? QString("Red-2") : label;
      QCOMPARE(item->data(Qt::UserRole).toString(), code);
      QCOMPARE(item->toolTip(), plainTip(code));
    }
    QVERIFY(m->grab().save(shots + "/fields.png"));
    QTimer::singleShot(0, m, [] {
      QTest::keyClick(qobject_cast<rules::Question*>(QApplication::activeModalWidget())->primary, Qt::Key_Space);
    });
    click("undefineField");
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 1, waitMs);
    QCOMPARE(model->index(0, 0).data().toString(), "Height");
    QTimer::singleShot(0, m, [] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
      auto* type = dialog->findChild<QComboBox*>("fieldType");
      type->setCurrentIndex(type->findData("decimal"));
      dialog->findChild<QLineEdit*>("fieldName")->setText("Width");
      dialog->findChild<QLineEdit*>("fieldMeasures")->setText("Length");
      auto* unit = dialog->findChild<QLineEdit*>("fieldUnit");
      unit->setText("mm");
      QTest::keyClick(unit, Qt::Key_Return);
      QTRY_VERIFY2_WITH_TIMEOUT(!dialog->isVisible(), qPrintable(dialog->findChild<QLabel*>("formError")->text()), waitMs);
    });
    click("defineField");
    QTRY_COMPARE_WITH_TIMEOUT(model->index(1, 2).data().toString(), "mm", waitMs);
    auto updated = reader->manager_values();
    QVERIFY(updated);
    bool found = false;
    for (const auto& [id, field] : updated->fields) if (field.definition.at("name") == "Width") {
      found = true;
      QVERIFY(field.definition.at("dimension") == "length");
      QVERIFY(field.definition.at("unit") == "mm");
      QVERIFY(!field.definition.contains("options"));
    }
    QVERIFY(found);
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<DraftQueue*>()->editable(), waitMs);
    action(w, "library.manage")->trigger();
    auto* m = w.findChild<TagManager*>();
    QVERIFY(m);
    auto* list = m->findChild<QTreeView*>("managerList");
    auto* model = list->model();
    auto* search = m->findChild<QLineEdit*>("managerSearch");
    auto* filter = m->findChild<QComboBox*>("managerFilter");
    auto* add = m->findChild<QPushButton*>("newTag");
    auto* hidden = m->findChild<QLabel*>("hiddenTag");
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 3, waitMs);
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
    QCOMPARE(search->placeholderText(), "Search or type a new tag");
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
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 4, waitMs);
    QVERIFY(search->text().isEmpty());
    auto rows = list->selectionModel()->selectedRows();
    QCOMPARE(rows.size(), 1);
    QCOMPARE(rows.first().data().toString(), "Fan Art");
    QCOMPARE(model->index(rows.first().row(), 1).data().toString(), "dictionary, no assets");
    QCOMPARE(model->index(rows.first().row(), 2).data().toString(), "0");
    values = reader->manager_values();
    QVERIFY(values && values->tags.size() == 4);
    QCOMPARE(revisions(), before);
    // Categories and Fields keep a plain search.
    m->findChild<QTabBar*>("managerTabs")->setCurrentIndex(1);
    QVERIFY(add->isHidden());
    QCOMPARE(search->placeholderText(), "Search categories");
    QVERIFY(w.close());
  }

  void managerSelection() {
    auto shots = qEnvironmentVariable("AM_MANAGER_SHOTS");
    QTemporaryDir dir(shots + "/selection-XXXXXX");
    auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    for (bool safe : {true, false}) {
      auto options = startup(dir.path());
      options.safe = safe;
      MainWindow w(options);
      w.show();
      QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
      w.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(w.hasLibrary(), waitMs);
      if (!safe) w.config.writable = false;
      action(w, "library.manage")->trigger();
      auto* m = w.findChild<TagManager*>();
      QVERIFY(m);
      auto* status = m->findChild<QLabel*>("managerStatus");
      const auto reason = safe ? "Safe mode" : "Read-only";
      QTRY_VERIFY2_WITH_TIMEOUT(status->text().contains(reason), qPrintable(status->text()), waitMs);
      QVERIFY(m->findChild<QPushButton*>("replaceTags")->toolTip().contains(reason));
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* bulk = w.findChild<BulkController*>();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<DraftQueue*>()->editable(), waitMs);
    action(w, "library.manage")->trigger();
    auto* m = w.findChild<TagManager*>();
    QVERIFY(m);
    auto* list = m->findChild<QTreeView*>("managerList");
    QTRY_COMPARE_WITH_TIMEOUT(list->model()->rowCount(), 3, waitMs);
    list->selectAll();
    auto* main = m->findChild<QComboBox*>("mainTag");
    main->setCurrentIndex(main->findData("wood"));
    QCOMPARE(main->currentData().toString(), "wood");
    QTRY_VERIFY_WITH_TIMEOUT(m->findChild<QLabel*>("managerDetails")->text().contains("4 assets"), waitMs);
    auto preview = [&] {
      auto* replace = m->findChild<QPushButton*>("replaceTags");
      QVERIFY2(replace->isEnabled(), qPrintable(replace->toolTip()));
      QTimer::singleShot(0, m, [] {
        auto* form = QApplication::activeModalWidget();
        QVERIFY(form);
        QTest::keyClick(form, Qt::Key_Return);
      });
      QTest::keyClick(replace, Qt::Key_Space);
      QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("startBulk") &&
                               w.findChild<QPushButton*>("startBulk")->isEnabled(), waitMs);
      QVERIFY(w.findChild<QLabel*>("planTotals")->text().contains("4 assets will change"));
    };
    preview();
    QVERIFY(!QTest::currentTestFailed());
    w.findChild<QDialog*>("bulkPlan")->reject();
    QTRY_VERIFY(!w.findChild<QDialog*>("bulkPlan"));
    auto reader = am::catalog::query::Service::open(lib.toStdU16String());
    QVERIFY(reader);
    auto before = reader->manager_values();
    QVERIFY(before && !before->tags.at("wood").dictionary);
    preview();
    QVERIFY(!QTest::currentTestFailed());
    w.findChild<QPushButton*>("startBulk")->click();
    auto* jobs = w.findChild<JobCenter*>();
    QTRY_VERIFY2_WITH_TIMEOUT(!bulk->busy() && !jobs->hasWork(), qPrintable(w.findChild<QLabel*>("bulkStatus")->text()), waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(list->model()->index(0, 1).data().toString().contains("synonym of Wood"), waitMs);
    auto result = reader->manager_values();
    QVERIFY(result);
    QCOMPARE(result->tags.at("brown").owners.active, 0);
    QCOMPARE(result->tags.at("oak").owners.active, 0);
    QCOMPARE(result->tags.at("wood").owners.active, 4);
    QVERIFY(w.findChild<QLabel*>("bulkStatus")->text().contains("4 assets changed"));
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable() && !drafts->definitions.empty(), waitMs);
    manualMode(w);
    const auto a = c->model->row(0).id, b = c->model->row(1).id;
    auto session = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto before = session->details(b.toStdString());
    QVERIFY(before);
    auto* dock = w.findChild<QDockWidget*>("details");
    auto begin = [dock](QString key) {
      QTRY_VERIFY_WITH_TIMEOUT(dock->findChild<QWidget*>("row-" + key), waitMs);
      QTest::keyClick(dock->findChild<QWidget*>("row-" + key), Qt::Key_F2);
    };
    chooseRow(c, 0);
    begin("title");
    dock->findChild<QLineEdit*>("inlineTitle")->setText("First title");
    chooseRow(c, 1);
    QTRY_COMPARE(drafts->changeCount(a), size_t(1));
    QTRY_VERIFY_WITH_TIMEOUT(dock->findChild<QWidget*>("row-tags"), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(!details.empty(), waitMs);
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
    QTest::keyClick(editor->findChild<QToolButton*>("editorPrevious"), Qt::Key_Space);
    QTRY_VERIFY_WITH_TIMEOUT(c->selectedAsset() == a && editor->findChild<QLineEdit*>("inlineTitle"), waitMs);
    QCOMPARE(drafts->changeCount(b), size_t(2));
    QTest::keyClick(editor->findChild<QToolButton*>("editorNext"), Qt::Key_Space);
    QTRY_VERIFY_WITH_TIMEOUT(c->selectedAsset() == b && editor->findChild<QLineEdit*>("inlineTitle"), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    MainWindow again(options);
    again.show();
    QTRY_VERIFY_WITH_TIMEOUT(again.ready(), waitMs);
    again.openLibrary(lib);
    c = again.findChild<Catalog*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    chooseRow(c, 0);
    QTRY_VERIFY_WITH_TIMEOUT(again.findChild<QPushButton*>("editDetails"), waitMs);
    again.findChild<QPushButton*>("editDetails")->click();
    editor = again.findChild<QWidget*>("detailsWindow");
    QVERIFY(editor);
    QCOMPARE(editor->size(), QSize(710, 550));
    auto* queue = again.findChild<DraftQueue*>();
    QTRY_VERIFY(queue->editable());
    auto* next = editor->findChild<QToolButton*>("editorNext");
    const auto origin = c->selectedAsset();
    auto* url = editor->findChild<QLineEdit*>("link-0");
    QVERIFY(url && next);
    url->setText("relative");
    next->click();
    QCOMPARE(c->selectedAsset(), origin);
    QCOMPARE(url->text(), "relative");
    QVERIFY(editor->findChild<QPushButton*>("fieldError")->text().contains("https://"));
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->definitions.size() == 11, waitMs);
    chooseRow(c, 0);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("row-title"), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    }
    QVERIFY(editor->close());
  }
  void sourceInput() {
    QTemporaryDir dir(root + "/sourceinput-XXXXXX");
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    auto* queue = w.drafts;
    SourceInput input(queue, "telegram_channel");
    QCOMPARE(input.kind->count(), 6);
    QCOMPARE(input.kind->currentText(), "Telegram channel");
    for (const auto& s : {"@имя","t.me/имя","https://t.me/имя","t.me/s/имя"}) {
      QCOMPARE(parseTelegram(s).name, QString::fromUtf8("имя"));
      QCOMPARE(parseTelegram(s).url, QString::fromUtf8("https://t.me/имя"));
    }
    for (QString s : {"t.me/c/41/92","t.me/+Private","t.me/joinchat/Invite"}) {
      QVERIFY(parseTelegram(s).name.isEmpty());
      QCOMPARE(parseTelegram(s).url, "https://" + s);
    }
    QCOMPARE(parseTelegram("t.me/prints/123").url, "https://t.me/prints/123");
    QVERIFY(!input.validate().isEmpty());
    input.name->setText("My studio");
    QVERIFY(input.validate().isEmpty() && input.url->text().isEmpty());
    input.url->setText("t.me/prints/123");
    QVERIFY(input.validate().isEmpty());
    QCOMPARE(input.name->text(), "My studio");
    QCOMPARE(input.url->text(), "https://t.me/prints/123");
    input.name->setText("t.me/another/45");
    QVERIFY(!input.validate().isEmpty());
    QCOMPARE(input.name->text(), "t.me/another/45");
    input.name->setText("t.me/c/10/1");
    QVERIFY(!input.validate().isEmpty());
    input.name->setText("@New");
    QVERIFY(input.validate().isEmpty());
    QCOMPARE(input.name->text(), "New");
    QCOMPARE(input.url->text(), "https://t.me/prints/123");
    input.kind->setCurrentIndex(1);
    input.name->clear();
    input.url->setText("t.me/s/Maker");
    QVERIFY(!input.validate().isEmpty());
    input.kind->setCurrentIndex(0);
    QCOMPARE(input.name->text(), "Maker");
    QCOMPARE(input.url->text(), "https://t.me/Maker");
    input.kind->setCurrentIndex(1);
    input.url->setText(" https://example.invalid/a ");
    QVERIFY(input.validate().isEmpty());
    QCOMPARE(input.value().at("url"), "https://example.invalid/a");
    QWheelEvent wheel({5, 5}, {5, 5}, {}, {0, -120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(input.kind, &wheel);
    QVERIFY(!wheel.isAccepted());
    QCOMPARE(input.kind->currentIndex(), 1);
    input.kind->setCurrentIndex(0);
    QCOMPARE(addressText("https://example.invalid/a"), "example.invalid");
    QCOMPARE(addressText("mailto:me@example.invalid"), "mailto:me@example.invalid");
    input.url->setText("https://");
    QVERIFY(!input.validate().isEmpty());
    input.url->setText("https://bad host");
    QVERIFY(!input.validate().isEmpty());
    input.url->clear();
    input.name->setText("t.me/+Invite");
    QVERIFY(input.validate().isEmpty() && input.name->text().isEmpty());
    QCOMPARE(input.url->text(), "https://t.me/+Invite");
    UrlReceiver receiver;
    for (auto scheme : {"http", "https", "file", "mailto"}) QDesktopServices::setUrlHandler(scheme, &receiver, "record");
    auto cleanup = qScopeGuard([] {
      for (auto scheme : {"http", "https", "file", "mailto"}) QDesktopServices::unsetUrlHandler(scheme);
    });
    for (QString url : {"http://example.invalid", "https://example.invalid", "file:///tmp/test", "mailto:me@example.invalid"}) {
      QWidget host;
      showAddress(new QVBoxLayout(&host), "Open", url);
      auto* open = host.findChild<QPushButton*>("openLink");
      QCOMPARE(open->toolTip(), url);
      QCOMPARE(open->isEnabled(), url.startsWith("http"));
      if (open->isEnabled()) open->click();
      host.findChild<QPushButton*>("copyLink")->click();
      QCOMPARE(QApplication::clipboard()->text(), url);
    }
    QCOMPARE(receiver.opened.size(), 2);
    for (auto type : app::source_kinds) {
      app::UserConfig config;
      config.last_source_kind = type;
      auto saved = app::format_config(File::ui, config);
      QVERIFY(saved);
      app::UserConfig loaded;
      QVERIFY(app::parse_config(File::ui, *saved, loaded));
      QVERIFY(loaded.last_source_kind == type);
    }
    for (std::string extra : {"", "last_source_kind = 1", "last_source_kind = \"future\""}) {
      app::UserConfig config;
      config.last_source_kind = "website";
      QVERIFY(app::parse_config(File::ui, "version=1\ntheme='system'\nworkspace='Default'\nlibrary_id=''\n" + extra, config));
      QCOMPARE(config.last_source_kind, "telegram_channel");
    }
  }

  void sourceHints() {
    QTemporaryDir dir(root + "/source-hints-XXXXXX");
    const auto empty = dir.filePath("empty"), full = dir.filePath("studio");
    initLibrary(empty);
    QVERIFY(sourcesFixture(full, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(full)) return;
    am::library::OpenOptions storage;
    storage.capabilities.emplace().mode = am::repository::StorageMode::full;
    {
      auto catalog = am::catalog::Catalog::open(full.toStdU16String(), storage);
      QVERIFY(catalog);
      QVERIFY(catalog->job_store().enqueue({"library.rebuild"}));
    }
    QSemaphore rebuilding, resume, reading, release;
    auto options = startup(dir.path());
    options.indexProgress = [&](std::size_t n, std::stop_token stop) {
      if (n != 1) return;
      std::stop_callback finish(stop, [&] { resume.release(); });
      rebuilding.release();
      resume.acquire();
    };
    MainWindow w(options);
    auto unblock = qScopeGuard([&] { resume.release(); release.release(); });
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    auto* q = w.drafts;
    w.openLibrary(empty);
    QTRY_VERIFY_WITH_TIMEOUT(q->editable(), waitMs);
    QSignalSpy refreshed(q, &DraftQueue::sourcesReady);
    q->reloadSources();
    QTRY_VERIFY_WITH_TIMEOUT(!refreshed.empty(), waitMs);
    QVERIFY(q->sources.empty());
    w.openLibrary(full);
    QTRY_VERIFY_WITH_TIMEOUT(rebuilding.available() && q->sources.size() == 82, 60000);
    SourceInput input(q, "telegram_channel");
    input.show();
    q->beforeSourceRead = [&](std::stop_token stop) {
      std::stop_callback finish(stop, [&] { release.release(); });
      reading.release();
      release.acquire();
    };
    q->reloadSources();
    QTRY_VERIFY_WITH_TIMEOUT(reading.available(), waitMs);
    QTest::keyClicks(input.name, "@Fresh");
    QVERIFY(input.validate().isEmpty());
    QCOMPARE(input.url->text(), "https://t.me/Fresh");
    QCOMPARE(reading.available(), 1);
    q->beforeSourceRead = {};
    resume.release();
    QTRY_VERIFY_WITH_TIMEOUT(!w.findChild<JobCenter*>()->hasWork(), 60000);
    release.release();
    refreshed.clear();
    q->reloadSources();
    QTRY_VERIFY_WITH_TIMEOUT(!refreshed.empty(), waitMs);
    QCOMPARE(input.name->completer()->model()->rowCount(), 82);
    QCOMPARE(input.name->text(), "Fresh");
    QVERIFY(w.close());
  }

  void sourceEditor() {
    const auto shots = qEnvironmentVariable("AM_SOURCE_SHOTS");
    QTemporaryDir dir(root + "/source-editor-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(sourcesFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    auto options = startup(dir.path());
    MainWindow w(options);
    w.resize(1280, 900);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    auto* queue = w.drafts;
    auto* c = w.catalog;
    manualMode(w);
    w.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(queue->editable() && c->model->rowCount() == 4 && queue->sources.size() == 82, 60000);
    int index = 0;
    while (index < 4 && c->model->row(index).title != "Chair 0") ++index;
    QVERIFY(index < 4);
    chooseRow(c, index);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("sourceDetails"), waitMs);
    const auto id = c->selectedAsset();
    auto session = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto before = session->details(id.toStdString());
    QVERIFY(before);
    auto& saved = before->at("origin").at("sources");
    QVERIFY(saved.size() == 2);
    // Showing a parentless button even briefly steals activation from the editor.
    struct Probe : QObject {
      bool separate = false;
      bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Show && watched->objectName() == "moveSource") {
          auto* widget = qobject_cast<QWidget*>(watched);
          if (widget && widget->isWindow()) separate = true;
        }
        return false;
      }
    } probe;
    qApp->installEventFilter(&probe);
    action(w, "asset.edit_details")->trigger();
    qApp->removeEventFilter(&probe);
    QVERIFY(!probe.separate);
    auto* form = w.findChild<QWidget*>("detailsWindow");
    QVERIFY(form);
    auto* section = form->findChild<QWidget*>("editorSection-sources");
    auto* navigation = form->findChild<QListWidget*>("editorSections");
    auto* details = w.findChild<QDockWidget*>("details");
    w.resizeDocks({details}, {360}, Qt::Horizontal);
    auto* scroll = details->findChild<QScrollArea*>();
    auto inputs = [&] { return section->findChildren<SourceInput*>(); };
    QTRY_COMPARE(inputs().size(), 2);
    QTRY_VERIFY(inputs()[0]->name->isVisible() && inputs()[1]->url->isVisible());
    QTRY_VERIFY(details->width() >= 340 && details->findChild<QToolButton*>("section-sources")->isVisible());
    QCOMPARE(inputs()[0]->kind->currentText(), "archive");
    for (auto* button : details->findChildren<QPushButton*>()) {
      QVERIFY(button->text() != "Copy source ID");
      for (const auto& source : saved)
        QVERIFY(!button->toolTip().contains(QString::fromStdString(source.at("id").get<std::string>())));
    }
    for (QString theme : {"light", "dark"}) {
      action(w, qPrintable("theme." + theme))->trigger();
      QTRY_COMPARE(form->palette().window().color().lightness() < 128, theme == "dark");
      navigation->setCurrentRow(0);
      navigation->setCurrentRow(6);
      QTRY_VERIFY(!section->findChild<QPushButton*>("addSource")->visibleRegion().isEmpty());
      QTRY_VERIFY(!inputs()[0]->name->visibleRegion().isEmpty());
      QVERIFY(form->grab().save(shots + "/editor-" + theme + ".png"));
      auto* body = details->findChild<QWidget*>("sourceDetails");
      QVERIFY(body);
      scroll->ensureWidgetVisible(body);
      QTRY_VERIFY(!body->visibleRegion().isEmpty());
      QVERIFY(details->grab().save(shots + "/details-" + theme + ".png"));
    }
    form->resize(640, 480);
    QTRY_COMPARE(form->size(), QSize(640, 480));
    for (auto* edit : inputs()) {
      QVERIFY(!edit->name->accessibleName().isEmpty() && !edit->url->accessibleName().isEmpty());
      QVERIFY(edit->name->width() > 0 && edit->url->width() > 0);
    }
    // A draft can temporarily empty Sources. Undo restores the saved row,
    // not its pending rename. An independent tag stays in the draft.
    QVERIFY(queue->add(*before, {"tag","add",{},{{"value","Retained"}},{},{}}).isEmpty());
    QPointer<SourceInput> oldRow(inputs()[0]);
    inputs()[0]->name->setText("Renamed");
    QTest::keyClick(inputs()[0]->name, Qt::Key_Return);
    QTRY_COMPARE(queue->changeCount(id), size_t(2));
    QTRY_VERIFY(!oldRow);
    QCOMPARE(inputs()[0]->name->text(), "Renamed");
    section->findChildren<QPushButton*>("removeSource").first()->click();
    QTRY_COMPARE(section->findChildren<QPushButton*>("undoSource").size(), 1);
    section->findChild<QPushButton*>("removeSource")->click();
    QTRY_VERIFY(!details->findChild<QWidget*>("sourceDetails"));
    QTRY_COMPARE(section->findChildren<QPushButton*>("undoSource").size(), 2);
    section->findChildren<QPushButton*>("undoSource").first()->click();
    QTRY_VERIFY(inputs()[0]->name->isEnabled());
    QCOMPARE(inputs()[0]->name->text(), "Studio");
    section->findChild<QPushButton*>("undoSource")->click();
    QTRY_COMPARE(queue->changeCount(id), size_t(1));
    QVERIFY(queue->summary(id).contains("Retained"));
    queue->discard(id);
    QTRY_VERIFY_WITH_TIMEOUT(!queue->hasChanges(), waitMs);
    section->findChild<QPushButton*>("confirmSource")->click();
    QTRY_VERIFY(!section->findChild<QPushButton*>("confirmSource"));
    QVERIFY(!am::repository::unconfirmed_source(am::metadata::Json(queue->overlay(*before)["origin"]["sources"][1])));
    queue->discard(id);
    QTRY_VERIFY(section->findChild<QPushButton*>("confirmSource"));
    section->findChildren<QPushButton*>("removeSource").last()->click();
    QTRY_VERIFY(section->findChild<QPushButton*>("undoSource"));
    queue->writeAll();
    QTRY_VERIFY_WITH_TIMEOUT(details->findChild<QPushButton*>("draftRetry"), 60000);
    QVERIFY(details->findChild<QLabel*>("draftSummary")->text().contains("evidence"));
    QVERIFY(!details->findChild<QLabel*>("draftSummary")->text().contains("requires a decision"));
    section->findChild<QPushButton*>("undoSource")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!queue->hasChanges() && section->findChild<QPushButton*>("confirmSource"), waitMs);
    QVERIFY(queue->overlay(*before)["origin"]["sources"] == saved);
    auto* move = form->findChild<QPushButton*>("moveSource");
    QVERIFY(move && !move->isHidden());
    move->click();
    QTRY_COMPARE(inputs().size(), 3);
    QCOMPARE(inputs().last()->kind->currentText(), "Website");
    QVERIFY(!queue->overlay(*before)["asset"]["metadata"].contains("links"));
    queue->discard(id);
    QTRY_COMPARE(inputs().size(), 2);
    auto* link = form->findChild<QLineEdit*>("link-0");
    QVERIFY(link);
    link->setText("   ");
    QVERIFY(form->findChild<QPushButton*>("moveSource")->isHidden());
    link->setText("bad link");
    form->findChild<QPushButton*>("moveSource")->click();
    QCOMPARE(queue->changeCount(id), size_t(0));
    QVERIFY(!link->isHidden());
    link->setText("https://t.me/PrintLab");
    form->findChild<QPushButton*>("moveSource")->click();
    QCOMPARE(queue->changeCount(id), size_t(1));
    QVERIFY(queue->overlay(*before)["origin"]["sources"] == saved);
    queue->discard(id);
    QTRY_VERIFY_WITH_TIMEOUT(!queue->hasChanges(), waitMs);
    link = form->findChild<QLineEdit*>("link-0");
    QVERIFY(link);
    link->setText("  https://t.me/Model/43  ");
    form->findChild<QPushButton*>("moveSource")->click();
    QTRY_COMPARE(inputs().size(), 3);
    QCOMPARE(inputs().last()->name->text(), "Model");
    QCOMPARE(inputs().last()->url->text(), "https://t.me/Model/43");
    section->findChildren<QPushButton*>("removeSource").last()->click();
    QTRY_COMPARE(inputs().size(), 2);
    queue->discard(id);
    QTRY_VERIFY_WITH_TIMEOUT(!queue->hasChanges(), waitMs);
    section->findChild<QPushButton*>("addSource")->click();
    QCOMPARE(inputs().size(), 3);
    QPointer<SourceInput> fresh(inputs().last());
    QTRY_VERIFY(fresh && fresh->name->hasFocus());
    QCOMPARE(fresh->name->completer()->model()->rowCount(), 82);
    fresh->kind->setCurrentIndex(1);
    QTest::keyClicks(fresh->name, "PrintLa");
    auto* popup = fresh->name->completer()->popup();
    QTRY_VERIFY(popup->isVisible());
    QTest::keyClick(popup, Qt::Key_Down);
    QTest::keyClick(popup, Qt::Key_Return);
    QTRY_VERIFY(fresh && fresh->name->text() == "PrintLab");
    QCOMPARE(queue->changeCount(id), size_t(0));
    QCOMPARE(fresh->kind->currentIndex(), 0);
    QCOMPARE(fresh->url->text(), "https://t.me/PrintLab");
    fresh->url->clear();
    fresh->name->setText("@Workshop");
    QTest::keyClick(fresh->name, Qt::Key_Return);
    QTRY_COMPARE(queue->changeCount(id), size_t(1));
    QTRY_COMPARE(inputs().last()->url->text(), "https://t.me/Workshop");
    QVERIFY(queue->add(*before, {"tag","add",{},{{"value","Mixed"}},{},{}}).isEmpty());
    queue->writeAll();
    QTRY_VERIFY_WITH_TIMEOUT(!queue->hasChanges(), 60000);
    auto after = session->details(id.toStdString());
    QVERIFY(after);
    QCOMPARE(after->at("revision").get<int>(), before->at("revision").get<int>() + 1);
    QCOMPARE(after->at("origin").at("sources").size(), size_t(3));
    QVERIFY(after->at("asset").at("metadata").at("tags").back() == "Mixed");
    QVERIFY(queue->add(*after, {"tag","add",{},{{"value","Next"}},{},{}}).isEmpty());
    bool appended = false;
    auto connection = connect(queue, &DraftQueue::changed, &w, [&](QString changed) {
      if (changed != id || appended || !queue->reviewing(id)) return;
      appended = true;
      QVERIFY(queue->add(*after, {"source","set",{},{{"source_id",saved[0]["id"]},{"name","New studio"}},{},{}}).isEmpty());
    });
    QSignalSpy commits(queue, &DraftQueue::committed);
    queue->writeAll();
    QTRY_VERIFY_WITH_TIMEOUT(appended && commits.size() == 2 && !queue->hasChanges(), 60000);
    disconnect(connection);
    auto written = session->details(id.toStdString());
    QVERIFY(written && written->at("origin").at("sources")[0].at("name") == "New studio");
    QCOMPARE(written->at("revision").get<int>(), after->at("revision").get<int>() + 2);
    QVERIFY(written->at("origin").at("sources")[0].at("kind") == "archive");
    // A second edit from the older snapshot conflicts on this very source.
    QVERIFY(queue->add(*after, {"source","set",{},{{"source_id",saved[0]["id"]},{"name","Old studio"}},{},{}}).isEmpty());
    queue->writeAll();
    QTRY_VERIFY_WITH_TIMEOUT(queue->summary(id).contains("The sources for this asset changed."), 60000);
    QVERIFY(!queue->summary(id).contains(QString::fromStdString(saved[0].at("id").get<std::string>())));
    queue->discard(id);
    QTRY_VERIFY_WITH_TIMEOUT(!queue->hasChanges(), waitMs);
    QVERIFY(queue->add(*written, {"source","add",{},{{"kind","person"},{"name","Alex"}},{},{}}).isEmpty());
    auto added = queue->overlay(*written)["origin"]["sources"].back()["id"];
    QVERIFY(queue->add(*written, {"source","confirm",{},{{"source_id",saved[1]["id"]}},{},{}}).isEmpty());
    QVERIFY(queue->add(*written, {"source","remove",{},{{"source_id",added}},{},{}}).isEmpty());
    QCOMPARE(queue->changeCount(id), size_t(1));
    queue->discard(id);
    QTRY_VERIFY_WITH_TIMEOUT(!queue->hasChanges(), waitMs);
    QVERIFY(w.close());
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    MainWindow reopened(options);
    reopened.show();
    QTRY_VERIFY_WITH_TIMEOUT(reopened.ready(), waitMs);
    QCOMPARE(reopened.settings().data.last_source_kind, "person");
    QVERIFY(reopened.close());
  }

  void sourceGroup() {
    QTemporaryDir dir(root + "/source-group-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(sourcesFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.catalog;
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && w.drafts->editable(), waitMs);
    c->selectEverything();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("bulkSource") && action(w,"asset.bulk")->isEnabled(), waitMs);
    auto* source = w.findChild<SourceInput*>("bulkSource");
    QVERIFY(source);
    source->url->setText("t.me/PrintLab");
    QVERIFY(source->validate().isEmpty());
    auto* dock = w.findChild<QDockWidget*>("details");
    auto* scroll = dock->findChild<QScrollArea*>();
    QTRY_VERIFY(source->name->height() >= source->name->minimumSizeHint().height());
    QTRY_VERIFY(source->url->height() >= source->url->minimumSizeHint().height());
    w.resize(1280, 900);
    w.resizeDocks({dock}, {360}, Qt::Horizontal);
    QTRY_VERIFY(dock->height() > 300 && dock->width() >= 340);
    auto* confirm = dock->findChild<QPushButton*>("source-confirm");
    for (QString theme : {"light", "dark"}) {
      action(w, qPrintable("theme." + theme))->trigger();
      QTRY_COMPARE(dock->palette().window().color().lightness() < 128, theme == "dark");
      QTRY_VERIFY(confirm->isVisible() && source->url->isVisible());
      scroll->ensureWidgetVisible(source);
      scroll->ensureWidgetVisible(confirm);
      QTRY_VERIFY(confirm->visibleRegion().contains(confirm->rect()) &&
                  source->kind->visibleRegion().contains(source->kind->rect()));
      QVERIFY(dock->grab().save(qEnvironmentVariable("AM_SOURCE_SHOTS") + "/selection-" + theme + ".png"));
    }
    confirm->click();
    QVERIFY(w.findChild<QPushButton*>("undoDecision")->text().contains("Confirm Source"));
    w.findChild<QPushButton*>("reviewChanges")->click();
    auto* plan = w.findChild<QDialog*>("bulkPlan");
    QVERIFY(plan);
    QTRY_VERIFY_WITH_TIMEOUT(plan->findChild<QPushButton*>("startBulk")->isEnabled(), 60000);
    auto* list = plan->findChild<QTableWidget*>();
    QCOMPARE(list->rowCount(), 2);
    QVERIFY(list->item(0, 1)->text().contains("Confirm source · Telegram channel · PrintLab"));
    for (QString theme : {"light","dark"}) {
      action(w, qPrintable("theme." + theme))->trigger();
      QTRY_COMPARE(plan->palette().window().color().lightness() < 128, theme == "dark");
      QVERIFY(plan->grab().save(qEnvironmentVariable("AM_SOURCE_SHOTS") + "/group-" + theme + ".png"));
    }
    plan->findChild<QPushButton*>("startBulk")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!w.bulk->busy(), 60000);
    w.findChild<QDialog*>("bulkProgress")->close();
    QTRY_VERIFY_WITH_TIMEOUT(!c->model->busy() && c->model->rowCount() == 4, waitMs);
    c->selectEverything();
    QTRY_VERIFY_WITH_TIMEOUT(action(w, "asset.bulk")->isEnabled(), waitMs);
    editSelection(w, "sources", "remove", "t.me/PrintLab", {}, [&](QWidget* start) {
      const auto totals = start->window()->findChild<QLabel*>("planTotals")->text();
      QVERIFY2(totals.contains("1 asset will change") && totals.contains("2 already absent") && totals.contains("1 cannot be changed"), qPrintable(totals));
    });
    QTRY_VERIFY_WITH_TIMEOUT(!w.bulk->busy(), 60000);
    QVERIFY(w.findChild<QLabel*>("bulkSummary")->text().contains("1 not changed"));
    w.findChild<QDialog*>("bulkProgress")->close();
    QTRY_VERIFY_WITH_TIMEOUT(!c->model->busy() && c->model->rowCount() == 4, waitMs);
    c->selectEverything();
    QTRY_VERIFY_WITH_TIMEOUT(action(w, "asset.bulk")->isEnabled(), waitMs);
    editSelection(w, "sources", "add", "t.me/Shared", {}, [&](QWidget* start) {
      const auto totals = start->window()->findChild<QLabel*>("planTotals")->text();
      QVERIFY2(totals.contains("4 assets will change"), qPrintable(totals));
    });
    QTRY_VERIFY_WITH_TIMEOUT(!w.bulk->busy(), 60000);
    QTRY_VERIFY_WITH_TIMEOUT(std::any_of(w.drafts->sources.begin(), w.drafts->sources.end(),
        [](const auto& s) { return s.name == "Shared" && s.url == "https://t.me/Shared"; }), waitMs);
    w.findChild<QDialog*>("bulkProgress")->close();
    QVERIFY(w.close());
  }

  void editorLongFields() {
    {
      QTemporaryDir temp(root + "/wide-fields-XXXXXX");
      const auto path = temp.filePath("library");
      QVERIFY(viewerFixture(path, qEnvironmentVariable("AM_VIEWER_IMAGES"), false, true, false, true, true));
      MainWindow host(startup(temp.path()));
      host.show();
      QTRY_VERIFY_WITH_TIMEOUT(host.ready(), waitMs);
      host.openLibrary(path);
      auto* catalog = host.findChild<Catalog*>();
      QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 4, waitMs);
      auto select = [&](QString title) {
        for (int i = 0; i < 4; ++i) if (catalog->model->row(i).title == title) chooseRow(catalog, i);
      };
      select("Chair 0");
      QTRY_VERIFY_WITH_TIMEOUT(host.findChild<QPushButton*>("editDetails"), waitMs);
      host.findChild<QPushButton*>("editDetails")->click();
      auto* form = host.findChild<QWidget*>("detailsWindow");
      QVERIFY(form);
      QTRY_COMPARE_WITH_TIMEOUT(form->findChildren<QPushButton*>("dismissSuggestion").size(), 10, waitMs);
      QVERIFY(form->findChild<QPushButton*>("confirmAll"));
      auto* sections = form->findChild<QListWidget*>("editorSections");
      QCOMPARE(sections->count(), 8);
      QCOMPARE(sections->item(5)->data(Qt::UserRole).toString(), "links");
      QCOMPARE(sections->item(6)->data(Qt::UserRole).toString(), "sources");
      QCOMPARE(sections->item(7)->data(Qt::UserRole).toString(), "fields");
      auto jump = [sections](QString id) {
        for (int n = 0; n < sections->count(); ++n)
          if (sections->item(n)->data(Qt::UserRole) == id) sections->setCurrentRow(n);
      };
      auto* custom = form->findChild<QWidget*>("editorSection-fields");
      QTRY_COMPARE_WITH_TIMEOUT(custom->findChildren<QLabel*>("fieldCaption").size(), 20, waitMs);
      for (int width : {640, 900, 1600}) {
        form->resize(width, 700);
        QApplication::processEvents();
        sections->setCurrentRow(0);
        jump("fields");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        QApplication::processEvents();
        QVERIFY(!custom->visibleRegion().isEmpty());
        auto* earlier = form->findChild<QWidget*>("editorSection-links");
        auto* area = form->findChild<QScrollArea*>();
        auto* bar = area->verticalScrollBar();
        const int previousY = custom->y();
        earlier->setMinimumHeight(previousY + form->height());
        QTRY_VERIFY2_WITH_TIMEOUT(custom->y() > previousY + area->viewport()->height(),
            qPrintable(QString("field y=%1, previous=%2, viewport=%3").arg(custom->y()).arg(previousY)
                .arg(area->viewport()->height())), waitMs);
        QTRY_VERIFY(!custom->visibleRegion().isEmpty());
        bar->triggerAction(QAbstractSlider::SliderToMinimum);
        earlier->setMinimumHeight(0);
        QTRY_VERIFY(custom->y() < previousY + form->height());
        QCOMPARE(bar->value(), 0);
        sections->setCurrentRow(0);
        jump("fields");
        QVERIFY(form->grab().save(root + "/long-editor.png"));
        for (auto* name : custom->findChildren<QLabel*>("fieldCaption"))
          if (name->accessibleName().startsWith("Very long")) {
            QVERIFY(name->height() > name->fontMetrics().height());
            auto* add = name->parentWidget()->findChild<QPushButton*>();
            QVERIFY(add && !QRect(add->mapTo(form, QPoint()), add->size()).intersects(
                            QRect(name->mapTo(form, QPoint()), name->size())));
          }
      }
      select("Chair 1");
      QTRY_VERIFY_WITH_TIMEOUT(form->findChild<QPushButton*>("addValue-description"), waitMs);
      QVERIFY(!form->findChild<QPushButton*>("dismissSuggestion"));
      QVERIFY(form->close());
      QVERIFY(host.close());
    }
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->definitions.size() == 11, waitMs);
    int index = 0;
    while (index < 4 && c->model->row(index).title != "Chair 0") ++index;
    QVERIFY(index < 4);
    chooseRow(c, index);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("row-title"), waitMs);
    const auto id = c->selectedAsset().toStdString();
    auto session = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto before = session->details(id);
    QVERIFY(before);
    action(w, "asset.edit_details")->trigger();
    auto* editor = w.findChild<QWidget*>("detailsWindow");
    QVERIFY(editor && editor->isWindow() && !editor->isModal());
    checkDividers(editor);
    QCOMPARE(editor->size(), QSize(900, 700));
    auto* titleInput = editor->findChild<QLineEdit*>("inlineTitle");
    auto* caption = editor->findChild<QWidget*>("editorSection-title")->findChild<QLabel*>("fieldCaption");
    QVERIFY(caption && titleInput);
    QApplication::processEvents();
    QVERIFY(editor->grab().save(shots + "/initial.png"));
    QVERIFY2(caption->mapTo(editor, QPoint()).x() + caption->width() <= titleInput->mapTo(editor, QPoint()).x(),
             qPrintable(QString("label %1 + %2, input %3, row %4").arg(caption->mapTo(editor, QPoint()).x())
                            .arg(caption->width()).arg(titleInput->mapTo(editor, QPoint()).x()).arg(caption->parentWidget()->width())));
    QVERIFY(!editor->findChild<QLabel*>("editorCount")->isVisible());
    auto* navigation = editor->findChild<QListWidget*>("editorSections");
    QTRY_VERIFY(editor->isActiveWindow());
    navigation->setFocus();
    QTRY_VERIFY(navigation->hasFocus());
    QTest::keyClick(navigation, Qt::Key_Tab);
    QTRY_VERIFY(titleInput->hasFocus());
    QVERIFY(!editor->findChild<QPushButton*>("confirmAll"));
    auto* search = editor->findChild<QLineEdit*>("categorySearch");
    auto* choose = editor->findChild<QPushButton*>("chooseCategory");
    QVERIFY(qAbs(search->mapTo(editor, search->rect().center()).y() - choose->mapTo(editor, choose->rect().center()).y()) <= 1);
    QVERIFY(editor->findChild<QLineEdit*>("link-0")->placeholderText().startsWith("https://"));
    editor->resize(1600, 800);
    QTRY_VERIFY(editor->findChild<QPushButton*>("confirmSuggestion"));
    auto* accept = editor->findChild<QPushButton*>("confirmSuggestion");
    auto* more = editor->findChild<QPushButton*>("suggestionMore");
    QVERIFY(more && more->menu()->findChild<QAction*>("rejectSuggestion"));
    QVERIFY(accept->mapTo(editor, QPoint()).y() == more->mapTo(editor, QPoint()).y());
    QVERIFY(navigation->item(2)->text().contains("1"));
    editor->resize(900, 700);
    w.findChild<QPushButton*>("editDetails")->click();
    QCOMPARE(w.findChildren<QWidget*>("detailsWindow").size(), 1);
    auto shot = [&](QString name) {
      QApplication::processEvents();
      QVERIFY(editor->grab().save(shots + "/" + name + ".png"));
    };
    action(w, "theme.light")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    shot("light");
    // The form takes the height that its actual width needs, without gaps.
    auto* tagRow = editor->findChild<QWidget*>("tagChips");
    QCOMPARE(tagRow->height(), tagRow->heightForWidth(tagRow->width()));
    action(w, "theme.dark")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    shot("dark");
    editor->resize(640, 480);
    QCOMPARE(editor->size(), QSize(640, 480));
    QApplication::processEvents();
    QTRY_VERIFY(titleInput->visibleRegion().contains(titleInput->rect().bottomLeft()));
    QTRY_VERIFY(titleInput->mapTo(caption->parentWidget(), QPoint()).y() + titleInput->height()
                <= caption->parentWidget()->height());
    QTRY_VERIFY(search->mapTo(editor, QPoint()).y() + search->height() <=
                editor->findChild<QWidget*>("editorSection-suggestions")->mapTo(editor, QPoint()).y());
    shot("small");
    QVERIFY(caption->mapTo(editor, QPoint()).y() < titleInput->mapTo(editor, QPoint()).y());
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
    line("link-0")->setText("  https://example.invalid/new  ");
    line("rel-0")->setText("bad key");
    editor->findChild<QDateEdit*>("inline-dates.published")->setDate(QDate(2025, 3, 4));
    add("dates.acquired");
    editor->findChild<QDateEdit*>("inline-dates.acquired")->setDate(QDate(2025, 6, 7));
    editor->findChild<QPushButton*>("editorWrite")->click();
    QTRY_VERIFY(!editor->findChild<QPushButton*>("fieldError")->isHidden());
    QVERIFY(!editor->close());
    editor->findChild<QPushButton*>("fieldError")->click();
    QTRY_VERIFY(line("rel-0")->hasFocus());
    QVERIFY(editor->findChild<QLabel*>("editorCount")->isVisible());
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
        auto* optionItem = editor->findChild<QListWidget*>(key)->item(1);
        QCOMPARE(optionItem->toolTip(), plainTip("wood"));
        optionItem->setCheckState(Qt::Checked);
        value = J::array({"wood"});
      } else if (type == "enum" || type == "boolean" || type == "file_ref") {
        auto* combo = editor->findChild<QComboBox*>(key);
        QVERIFY(combo);
        if (type == "enum") QCOMPARE(combo->itemData(1, Qt::ToolTipRole).toString(), plainTip("resin"));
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
        QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QLabel*>(key), waitMs);
        QCOMPARE(w.findChild<QLabel*>(key)->text(), value.at("value") == false ? "False" : "0");
      }
    }
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QLabel*>("value-description") &&
                             w.findChild<QLabel*>("value-description")->text() == "Empty string", waitMs);
    // Writing the field under the cursor must not replace its control.
    auto* title = line("inlineTitle");
    editor->activateWindow();
    title->setFocus();
    QTRY_VERIFY(title->hasFocus());
    title->setText("Keep typing");
    title->setCursorPosition(4);
    // The catalog may still be reading the previous write.
    QTRY_VERIFY_WITH_TIMEOUT(editor->findChild<QPushButton*>("editorWrite")->isEnabled(), waitMs);
    QTest::keyClick(title, Qt::Key_S, Qt::ControlModifier);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), 60000);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QLabel*>("value-title") &&
                             w.findChild<QLabel*>("value-title")->text() == "Keep typing" &&
                             !editor->findChild<QPushButton*>("undo-title")->isVisible(), waitMs);
    QCOMPARE(line("inlineTitle"), title);
    QVERIFY(title->hasFocus());
    QCOMPARE(title->cursorPosition(), 4);
    // Exercise removal on saved values, including empty text, zero, False
    // and a physical value with a unit. Undo must restore each input.
    auto clearAndUndo = [&](QString key, QString name, bool cross) {
      auto input = [&] { return editor->findChild<QWidget*>(name); };
      auto diagnostic = [&] {
        return QString("%1, input=%2 changes=%3 error=%4").arg(key).arg(input() != nullptr)
            .arg(drafts->changeCount(QString::fromStdString(id))).arg(editor->findChild<QPushButton*>("fieldError")->text());
      };
      QTRY_VERIFY2_WITH_TIMEOUT(input() && input()->isVisible(), qPrintable(diagnostic()), waitMs);
      auto* remove = editor->findChild<QPushButton*>(name + "Clear");
      QCOMPARE(bool(remove), cross);
      if (remove) {
        QVERIFY(!remove->accessibleName().isEmpty());
        remove->setFocus();
        QTest::keyClick(remove, Qt::Key_Space);
      } else {
        input()->setFocus();
        QTest::keyClick(input(), Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(input(), Qt::Key_Delete);
        navigation->setFocus();
      }
      QTRY_VERIFY2_WITH_TIMEOUT(editor->findChild<QPushButton*>("addValue-" + key), qPrintable(diagnostic()), waitMs);
      auto* undo = editor->findChild<QPushButton*>("undo-" + key);
      QVERIFY2(undo, qPrintable(diagnostic()));
      undo->setFocus();
      QTest::keyClick(undo, Qt::Key_Space);
      QTRY_VERIFY2_WITH_TIMEOUT(input() && !drafts->hasChanges(), qPrintable(diagnostic()), waitMs);
    };
    clearAndUndo("title", "inlineTitle", true);
    clearAndUndo("description", "inlineDescription", true);
    clearAndUndo("license.name", "inlineLicense", false);
    for (QString part : {"license.spdx", "license.url", "license.notice", "license.file_ref", "dates.acquired", "dates.published"})
      clearAndUndo(part, "inline-" + part, part.startsWith("dates.") || part.endsWith("file_ref"));
    for (const auto& def : drafts->definitions) {
      auto key = "field-" + QString::fromStdString(def.value("id", ""));
      auto type = def.value("type", "");
      clearAndUndo(key, key, type != "integer" && type != "decimal" && type != "url" && type != "datetime");
      if (QTest::currentTestFailed()) return;
    }
    QVERIFY(editor->close());
    // A missing date already shows today, so confirming it stores today.
    auto* panel = w.findChild<QDockWidget*>("details");
    // Rows ignore F2 while the catalog looks up the selection after a write.
    auto opened = [&] {
      if (!panel->findChild<QDateEdit*>("inline-dates.acquired"))
        if (auto* target = panel->findChild<QWidget*>("row-dates.acquired")) QTest::keyClick(target, Qt::Key_F2);
      return panel->findChild<QDateEdit*>("inline-dates.acquired") != nullptr;
    };
    auto edit = [&] { QTRY_VERIFY_WITH_TIMEOUT(opened(), waitMs); };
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
  }

  void editorGeometry() {
    QTemporaryDir dir(root + "/editor-geometry-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow host(startup(dir.path()));
    host.show();
    QTRY_VERIFY_WITH_TIMEOUT(host.ready(), waitMs);
    host.openLibrary(lib);
    auto* c = host.findChild<Catalog*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    chooseRow(c, 0);
    QTRY_VERIFY_WITH_TIMEOUT(host.findChild<QPushButton*>("editDetails"), waitMs);
    host.findChild<QPushButton*>("editDetails")->click();
    auto* editor = host.findChild<QWidget*>("detailsWindow");
    QVERIFY(editor && editor->close());
    QVERIFY(host.close());
    QTRY_VERIFY_WITH_TIMEOUT(host.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(reopened.ready(), waitMs);
      if (!reopened.hasLibrary()) reopened.openLibrary(lib);
      auto* catalog = reopened.findChild<Catalog*>();
      QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 4, waitMs);
      chooseRow(catalog, 0);
      QTRY_VERIFY_WITH_TIMEOUT(reopened.findChild<QPushButton*>("editDetails"), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(reopened.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), waitMs);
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
    struct Rebuilds final : QObject {
      int count = 0;
      bool eventFilter(QObject* object, QEvent* event) override {
        if (event->type() == QEvent::Polish && object->objectName() == "row-title") ++count;
        return false;
      }
    } rebuilds;
    qApp->installEventFilter(&rebuilds);
    auto focusState = [&] {
      auto* focus = QApplication::focusWidget();
      auto* active = QApplication::activeWindow();
      return QString("active=%1 focus=%2/%3 rebuilds=%4 tags=%5")
          .arg(active ? active->windowTitle() : "-", focus ? focus->metaObject()->className() : "-",
               focus ? focus->objectName() : "-").arg(rebuilds.count).arg(find("tags") != nullptr);
    };
    selectChair("Chair 0");
    QTRY_VERIFY_WITH_TIMEOUT(find("description"), waitMs);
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
    QTRY_VERIFY2_WITH_TIMEOUT(find("tags") && find("tags")->hasFocus(), qPrintable(focusState()), waitMs);
    QTest::mouseDClick(dock->findChild<QLabel*>("value-title"), Qt::LeftButton);
    auto* title = dock->findChild<QLineEdit*>("inlineTitle");
    QVERIFY(title);
    title->setText("Pending");
    shot("row");
    QTRY_VERIFY(title->hasFocus());
    find("tags")->setFocus();
    QTRY_VERIFY(dock->findChild<QPushButton*>("undo-title"));
    dock->findChild<QPushButton*>("undo-title")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    selectChair("Chair 1");
    QTRY_VERIFY_WITH_TIMEOUT(find("title") && !find("description"), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges() && !find("description"), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(find("description") && dock->findChild<QWidget*>("tagChips"), waitMs);
    auto* tagRow = find("tags");
    tagRow->customContextMenuRequested({});
    auto* popup = tagRow->findChild<QMenu*>();
    QVERIFY(popup);
    QCOMPARE(entries(popup), QStringList{"Copy Value"});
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(rows(20) > 1 && rows(20) < 20, waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    w.resizeDocks({dock}, {420}, Qt::Horizontal);
    c->selectEverything();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("mixedEditor") && rows(21) > 1 && rows(21) < 21, waitMs);
    auto* partial = tags()->findChild<QPushButton*>("addMissing");
    QVERIFY(partial && partial->accessibleName().contains("missing"));
    partial->setFocus();
    QTest::keyClick(partial, Qt::Key_Delete);
    auto* undo = w.findChild<QPushButton*>("undoDecision");
    QVERIFY(undo && undo->text().contains("Remove from All"));
    QVERIFY(w.close());
  }

  void editorSelection() {
    QTemporaryDir dir(qEnvironmentVariable("AM_EDITOR_SHOTS") + "/mixed-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    manualMode(w);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->editable(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(review() && tag()->isEnabled(), waitMs);
    tag()->setText("Brass");
    QTest::keyClick(tag(), Qt::Key_Return);
    QCOMPARE(total(), "4 of 4 will change");
    author()->setText("Unfinished author");
    tag()->setText("New tag");
    QTimer::singleShot(0, &w, [&] {
      auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      QVERIFY(box);
      for (auto* button : box->choices->buttons())
        if (button->text() == "Write and Continue") { button->click(); return; }
      box->reject();
      QFAIL("Missing draft confirmation");
    });
    review()->click();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("startBulk") &&
                             w.findChild<QPushButton*>("startBulk")->isEnabled(), waitMs);
    w.findChild<QDialog*>("bulkPlan")->reject();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    c->model->stale();
    QTRY_VERIFY_WITH_TIMEOUT(count("1/4"), waitMs);
    QCOMPARE(total(), "3 of 4 will change");
    QCOMPARE(author()->text(), "Unfinished author");
    QCOMPARE(tag()->text(), "New tag");
    QVERIFY(review()->isEnabled());
    QVERIFY(drafts->add(*b, brass).isEmpty());
    drafts->writeAll();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    c->model->stale();
    QTRY_VERIFY_WITH_TIMEOUT(count("2/4"), waitMs);
    QCOMPARE(total(), "2 of 4 will change");
    QCOMPARE(tag()->text(), "New tag");
    QCOMPARE(author()->text(), "Unfinished author");
    QCOMPARE(w.findChildren<QPushButton*>("undoDecision").size(), 1);
    c->selection->select(c->model->index(0, 0), QItemSelectionModel::Deselect | QItemSelectionModel::Rows);
    QTRY_VERIFY_WITH_TIMEOUT(review() && total() == "0 of 3 will change", waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(drafts->editable() && drafts->definitions.size() == 2, waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(description() && c->selectedAsset() == b, waitMs);
    QCOMPARE(description()->toPlainText(), "Oak dining chair");
    // Start A's real write, then type in B before processing its completion.
    bool written = false, reloaded = false;
    connect(drafts, &DraftQueue::committed, this, [&](QString id) { written |= id == a; });
    connect(drafts, &DraftQueue::changed, this, [&](QString id) { if (written && id.isEmpty()) reloaded = true; });
    drafts->writeAll();
    edit("Second description");
    QTRY_VERIFY_WITH_TIMEOUT(reloaded, waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(reloaded, waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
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

    QTRY_VERIFY_WITH_TIMEOUT(c->selectedAsset() == b && c->inspector->canEdit() && description(), waitMs);
    edit("Close with focus");
    QTRY_VERIFY_WITH_TIMEOUT(editor->findChild<QPushButton*>("editorWrite")->isEnabled(), waitMs);
    QTimer answer;
    connect(&answer, &QTimer::timeout, &w, [&] {
      if (auto* prompt = w.findChild<rules::Question*>("draftDecision")) {
        answer.stop();
        prompt->reject();
      }
    });
    answer.start(10);
    QVERIFY(!w.close());
    QTRY_COMPARE(drafts->changeCount(b), size_t(1));
    drafts->discard(b);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    QVERIFY(w.close());
  }

  void editorLicense() {
    QTemporaryDir dir(qEnvironmentVariable("AM_EDITOR_SHOTS") + "/license-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES"), false, false, false, true));
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    chooseRow(c, 0);
    const auto id = c->model->row(0).id;
    QTRY_VERIFY_WITH_TIMEOUT(drafts->editable() && w.findChild<QWidget*>("row-license.name"), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    QVERIFY(w.close());
  }

  void fileMessages() {
    using Json = nlohmann::json;
    const std::string id = "ffb36d23-d1ec-4714-9395-e7753c1d4554";
    const std::string field = "a107b425-bd00-49dc-b213-10fa4aac46d7";
    const std::string prefix = "note.txt (" + id + ") ";
    const auto doc = Json{{"field_definitions", Json::array({{{"id",field},{"name","Instructions"}}})},
                          {"file_groups", Json::array({{{"id","a"},{"name","Kit"},{"file_refs",{id}}},
                                                      {{"id","b"},{"name","Other"},{"file_refs",{"else"}}},
                                                      {{"id","c"},{"name",""},{"file_refs",{id}}}})}};
    const auto groups = FileActions::groupNames(doc, id, {"a","c"});
    QVERIFY(groups);
    QCOMPARE(*groups, QStringList({"Kit", "Unnamed group"}));
    QVERIFY(!FileActions::groupNames(doc, id, {"a"}));
    auto reason = [&](std::string address) {
      return FileActions::failure("am.files.referenced", prefix + address, doc);
    };
    QVERIFY(reason("asset/" + id + "/metadata/custom_values/" + field).startsWith("Instructions"));
    QVERIFY(reason("field_definitions/" + field + "/default").startsWith("Default value of Instructions"));
    QVERIFY(reason("files/" + id + "/metadata/claims/" + id + "/" + field).startsWith("Suggestion for Instructions"));
    QVERIFY(!reason("unknown/" + field).contains(QString::fromStdString(field)));
    QVERIFY(FileActions::failure("am.repo.extension_dependency", prefix + "extensions/private", doc)
                .startsWith("Extension data"));
    QVERIFY(FileActions::failure("am.files.draft_reference", field, doc).startsWith("Instructions"));
    QVERIFY(FileActions::failure("am.files.draft_reference", "license", doc).startsWith("License"));
  }

  void ownAssets() {
    const auto shots = qEnvironmentVariable("AM_OWN_SHOTS");
    QTemporaryDir dir(shots + "/assets-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    QStringList picked;
    auto options = startup(dir.path());
    options.chooseAssetFiles = [&](bool) { return picked; };
    std::atomic_bool block{true}, entered{};
    options.beforeFileCheck = [&](std::stop_token token) {
      if (!block) return;
      std::mutex lock;
      std::condition_variable_any gate;
      std::unique_lock guard(lock);
      entered = true;
      gate.wait(guard, token, [] { return false; });
    };
    MainWindow w(options);
    w.resize(1240, 840);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    auto* c = w.findChild<Catalog*>();
    auto* pane = c->inspector;
    auto* dock = w.findChild<QDockWidget*>("files");
    auto* create = action(w, "asset.new");
    auto* add = action(w, "asset.add_files");
    QCOMPARE(create->shortcut(), QKeySequence("Ctrl+N"));
    QCOMPARE(add->shortcut(), QKeySequence("Ctrl+Shift+A"));
    QVERIFY(!create->isEnabled() && !add->isEnabled());
    w.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(create->isEnabled(), waitMs);
    QVERIFY(!add->isEnabled());
    const auto shot = [&](QWidget* widget, QString name) {
      for (auto theme : {QString("light"), QString("dark")}) {
        action(w, qPrintable("theme." + theme))->trigger();
        QApplication::processEvents();
        QVERIFY(widget->grab().save(shots + "/" + name + "-" + theme + ".png"));
      }
    };
    create->trigger();
    QPointer<NewAsset> dialog = w.findChild<NewAsset*>();
    QVERIFY(dialog);
    auto* ok = dialog->findChild<QPushButton*>("createAsset");
    auto* problem = dialog->findChild<QLabel*>("titleProblem");
    dialog->title->setText("  ");
    ok->click();
    QVERIFY(problem->isVisible() && ok->isEnabled());
    QVERIFY(!dialog->findChild<QLabel*>("assetProblem")->isVisible());
    dialog->title->setText("Cabinet");
    QVERIFY(!problem->isVisible());
    ok->click();
    QTRY_VERIFY_WITH_TIMEOUT(entered.load(), waitMs);
    auto* stop = dialog->findChild<QPushButton*>("stopCheckingFiles");
    QVERIFY(stop && stop->isVisible());
    stop->click();
    QTRY_VERIFY_WITH_TIMEOUT(ok->isEnabled(), waitMs);
    block = false;
    QCOMPARE(dialog->title->text(), "Cabinet");
    ok->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog, waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(add->isEnabled() && pane->heading->text() == "Cabinet", waitMs);
    dock->raise();
    auto* empty = dock->findChild<QPushButton*>("emptyAddFiles");
    QTRY_VERIFY(empty->isVisible());
    QVERIFY(pane->preview->findChild<QPushButton*>("emptyAddFiles")->isEnabled());
    auto* plus = dock->findChild<QToolButton*>("addFiles");
    QVERIFY(plus && plus->isVisible() && plus->accessibleName() == "Add Files…");
    shot(dock, "empty");
    const auto picture = [&](QString name, QColor color, int width) {
      QImage image(width, width, QImage::Format_RGB32);
      image.fill(color);
      return image.save(dir.filePath(name));
    };
    QVERIFY(picture("front.png", Qt::red, 64));
    QVERIFY(picture("large.png", Qt::blue, 256));
    QVERIFY(picture("new.png", Qt::green, 80));
    const auto front = dir.filePath("front.png"), large = dir.filePath("large.png");
    QMimeData data;
    data.setUrls({QUrl::fromLocalFile(front)});
    const auto drag = [&](QWidget* target, bool commit) {
      QDragEnterEvent enter(QPoint(5,5), Qt::CopyAction, &data, Qt::LeftButton, {});
      QApplication::sendEvent(target, &enter);
      QVERIFY(enter.isAccepted());
      auto* overlay = target->findChild<QLabel*>("filesDrop");
      QVERIFY(overlay && overlay->isVisible());
      if (target == dock) {
        QVERIFY(overlay->text().contains("Cabinet"));
        if (!commit) shot(dock, "drop");
      }
      if (commit) {
        QDropEvent event(QPointF(5,5), Qt::CopyAction, &data, Qt::LeftButton, {});
        QApplication::sendEvent(target, &event);
        QVERIFY(event.isAccepted());
      } else {
        QDragLeaveEvent leave;
        QApplication::sendEvent(target, &leave);
      }
      QVERIFY(!overlay->isVisible());
    };
    w.tabifyDockWidget(w.findChild<QDockWidget*>("details"), dock);
    dock->raise();
    QTRY_VERIFY(!dock->visibleRegion().isEmpty());
    drag(dock, false);
    dock->setFloating(true);
    QTRY_VERIFY(dock->isFloating() && dock->isVisible());
    drag(dock, true);
    auto* cover = pane->preview->findChild<QPushButton*>("setCover");
    QTRY_VERIFY_WITH_TIMEOUT(pane->files->topLevelItemCount() == 1 &&
                             cover->toolTip() == "This image is already the cover", waitMs);
    auto marked = [](QTreeWidgetItem* item) {
      return item && item->data(0,Qt::AccessibleTextRole).toString()==item->text(0)+" — Cover";
    };
    QVERIFY(marked(pane->files->currentItem()));
    QVERIFY(!cover->isEnabled() && !action(w, "asset.set_cover")->isEnabled());
    dock->setFloating(false);
    const auto id = c->model->row(0).id;
    auto details = [&] {
      auto session = app::CatalogSession::open(lib.toStdU16String());
      if (session) {
        auto doc = session->details(id.toStdString());
        if (doc) return *doc;
      }
      return nlohmann::json{};
    };
    auto before = details();
    QVERIFY(before.contains("files") && !before.contains("primary_preview"));
    const auto first = before["files"][0]["id"];
    auto* drafts = w.findChild<DraftQueue*>();
    picked = {large};
    QTRY_VERIFY_WITH_TIMEOUT(add->isEnabled() && drafts->editable(), waitMs);
    plus->click();
    QVERIFY(!add->isEnabled() && action(w, "asset.edit_details")->isEnabled());
    QVERIFY(drafts->add(before, {"meta", "set", {}, {{"field","description"},{"value","Keep this draft"}}, {}, {}}).isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(pane->files->topLevelItemCount(), 2, waitMs);
    auto after = details();
    QVERIFY(after["primary_preview"] == first);
    QVERIFY(marked(pane->files->findItems("front.png",Qt::MatchExactly).value(0)));
    QCOMPARE(drafts->changeCount(id), size_t(1));
    auto projected = drafts->overlay(after);
    QVERIFY(projected["primary_preview"] == first);
    QVERIFY(projected["asset"]["metadata"]["description"] == "Keep this draft");
    QVERIFY(!after["asset"]["metadata"].contains("description"));
    drafts->discard(id);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    QVERIFY(after["revision"] == before["revision"].get<int>() + 1);
    auto confirmation = [&] { return w.findChild<QDialog*>("fileConfirmation"); };
    QTRY_VERIFY_WITH_TIMEOUT(add->isEnabled(), waitMs);
    picked = {front, large};
    add->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(confirmation(), waitMs);
    auto* skip = confirmation()->findChild<QPushButton*>("skipDuplicates");
    QVERIFY(skip && skip->isDefault());
    QVERIFY(!add->isEnabled());
    shot(confirmation(), "duplicates");
    skip->click();
    QTRY_VERIFY_WITH_TIMEOUT(!confirmation() && add->isEnabled(), waitMs);
    QVERIFY(details()["revision"] == after["revision"]);
    picked = {dir.path(), large};
    add->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(w.warning->text().contains("Import for folders"), waitMs);
    QVERIFY(details()["revision"] == after["revision"]);
    pane->open(false);
    QTRY_VERIFY(pane->viewer);
    QPointer<Inspector> full = pane->viewer->findChild<Inspector*>();
    QTRY_VERIFY_WITH_TIMEOUT(full && full->files->currentItem() &&
                             full->files->currentItem()->text(0) == "front.png", waitMs);
    QVERIFY(!full->canSetCover());
    auto* actions = w.findChild<FileActions*>();
    picked = {front};
    actions->start("replace", full);
    QTRY_VERIFY_WITH_TIMEOUT(w.warning->text().contains("file is unchanged"), waitMs);
    QVERIFY(!confirmation() && !w.warning->text().contains("Import for folders"));
    // The next attempt clears the previous refusal before it reports again.
    actions->start("replace", full);
    QVERIFY(w.warning->text().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(w.warning->text().contains("file is unchanged"), waitMs);
    picked = {dir.filePath("new.png")};
    actions->start("replace", full);
    QTRY_VERIFY_WITH_TIMEOUT(confirmation(), waitMs);
    QVERIFY(picture("new.png", Qt::green, 123));
    confirmation()->findChild<QPushButton*>("confirmFileChange")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!confirmation() && w.warning->text().contains("input file changed"), waitMs);
    QVERIFY(details()["revision"] == after["revision"]);
    auto confirm = [&](QString operation, QString screen) {
      actions->start(operation, full);
      QTRY_VERIFY_WITH_TIMEOUT(confirmation(), waitMs);
      QVERIFY(confirmation()->findChild<QPushButton*>("cancelFileChange")->isDefault());
      QString text;
      for (auto* label : confirmation()->findChildren<QLabel*>()) text += label->text();
      QVERIFY(text.contains("Cabinet") && text.contains("This cannot be undone"));
      if (!screen.isEmpty()) shot(confirmation(), screen);
      confirmation()->findChild<QPushButton*>("confirmFileChange")->click();
      QTRY_VERIFY_WITH_TIMEOUT(!confirmation(), waitMs);
    };
    QSignalSpy images(full, &Inspector::imageReady);
    confirm("replace", "replace");
    QTRY_VERIFY_WITH_TIMEOUT(full && !images.isEmpty() && full->files->currentItem() &&
                             details()["files"][0]["sha256"] != after["files"][0]["sha256"], waitMs);
    QCOMPARE(full->files->currentItem()->text(0), "front.png");
    const auto currentColour = [&] {
      auto image = full->preview->findChild<QWidget*>("imageCanvas")->grab().toImage();
      return image.isNull() ? QColor{} : image.pixelColor(image.rect().center());
    };
    QTRY_VERIFY_WITH_TIMEOUT(full && currentColour() == QColor(Qt::green), waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(actions->reason(full).isEmpty(), waitMs);
    confirm("remove", "remove");
    QTRY_VERIFY_WITH_TIMEOUT(full && full->files->topLevelItemCount() == 1 && full->files->currentItem() &&
                             full->files->currentItem()->text(0) == "large.png", waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(full && currentColour() == QColor(Qt::blue), waitMs);
    QTRY_VERIFY2_WITH_TIMEOUT(marked(full->files->currentItem()),"New automatic cover not marked",waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(actions->reason(full).isEmpty(), waitMs);
    confirm("remove", {});
    QTRY_VERIFY_WITH_TIMEOUT(full && full->preview->findChild<QPushButton*>("emptyAddFiles")->isVisible(), waitMs);
    pane->viewer->close();
    QTRY_VERIFY_WITH_TIMEOUT(create->isEnabled(), waitMs);
    // Closing during a check stops it and needs no second attempt.
    QTRY_VERIFY_WITH_TIMEOUT(add->isEnabled(), waitMs);
    const auto last = details()["revision"];
    block = true;
    entered = false;
    picked = {front};
    add->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(entered.load(), waitMs);
    QVERIFY(!w.close());
    QTRY_VERIFY_WITH_TIMEOUT(!w.isVisible(), waitMs);
    QVERIFY(details()["revision"] == last);
  }

  void createWithFiles() {
    const auto shots = qEnvironmentVariable("AM_OWN_SHOTS");
    QTemporaryDir dir(shots + "/create-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES"), false, false, false, true));
    if (!storageWritable(lib)) return;
    QStringList picked;
    auto options = startup(dir.path());
    options.chooseAssetFiles = [&](bool) { return picked; };
    MainWindow w(options);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    chooseRow(c, 0);
    auto* pane = c->inspector;
    auto* actions = w.findChild<FileActions*>();
    QTRY_VERIFY_WITH_TIMEOUT(!pane->files->findItems("chair.obj", Qt::MatchExactly).empty() &&
                             actions->reason(pane).isEmpty(), waitMs);
    auto* model = pane->files->findItems("chair.obj", Qt::MatchExactly).first();
    pane->files->setCurrentItem(model);
    actions->start("remove", pane);
    QTRY_VERIFY_WITH_TIMEOUT(w.warning->text().contains("chair.obj — License"), waitMs);
    QVERIFY(!w.findChild<QDialog*>("fileConfirmation"));
    QVERIFY(!w.warning->text().contains(model->data(0, Qt::UserRole + 1).toString()));
    auto* search = c->searchBar->edit;
    QVERIFY(search);
    search->setText("chair");
    QTest::keyClick(search, Qt::Key_Return);
    auto* create = action(w, "asset.new");
    QTRY_VERIFY_WITH_TIMEOUT(create->isEnabled() && !c->model->busy() && c->model->rowCount() == 4, waitMs);
    chooseRow(c, 0);
    QTRY_VERIFY_WITH_TIMEOUT(pane->heading->text().startsWith("Chair"), waitMs);
    create->trigger();
    QPointer<NewAsset> dialog = w.findChild<NewAsset*>();
    QVERIFY(dialog);
    QTRY_VERIFY_WITH_TIMEOUT(dialog->title->hasFocus(), waitMs);
    QTest::keyClick(dialog->title, Qt::Key_Return);
    QVERIFY(dialog->findChild<QLabel*>("titleProblem")->isVisible());
    dialog->title->setText("Desk");
    const auto closeDialog = [&](bool discard) {
      const auto theme = discard ? QString("dark") : QString("light");
      action(w, qPrintable("theme." + theme))->trigger();
      QTimer::singleShot(0, dialog, [&] {
        auto* question = dialog->findChild<rules::Question*>("discardAsset");
        QVERIFY(question);
        auto cleanup = qScopeGuard([question] { if (question->isVisible()) question->reject(); });
        QCOMPARE(question->defaultButton()->text(), "Keep Editing");
        QVERIFY(question->grab().save(shots + "/discard-" + theme + ".png"));
        for (auto* b : question->choices->buttons())
          if (b->text() == (discard ? "Discard" : "Keep Editing")) b->click();
      });
      dialog->reject();
    };
    closeDialog(false);
    QVERIFY(dialog->isVisible());
    closeDialog(true);
    QTRY_VERIFY(!dialog);
    create->trigger();
    dialog = w.findChild<NewAsset*>();
    QVERIFY(dialog && dialog->title->text().isEmpty());
    dialog->title->setText("Desk");
    auto* tags = dialog->findChild<QLineEdit*>("tagInput");
    QVERIFY(tags);
    tags->setText("oak");
    QTest::keyClick(tags, Qt::Key_Return);
    QVERIFY(dialog && dialog->isVisible());
    QCOMPARE(dialog->tags.size(), size_t(1));
    auto* browse = dialog->findChild<QPushButton*>("chooseCategory");
    browse->click();
    auto* tree = dialog->findChild<QTreeWidget*>("categoryTree");
    QVERIFY(tree->isVisible() && tree->topLevelItemCount() > 0);
    tree->topLevelItem(0)->setCheckState(0, Qt::Checked);
    QCOMPARE(dialog->categories.size(), size_t(1));
    tree->topLevelItem(0)->setCheckState(0, Qt::Unchecked);
    QVERIFY(dialog->categories.empty());
    browse->click();
    auto* input = dialog->findChild<QTreeWidget*>("newFiles");
    auto* pick = dialog->findChild<QPushButton*>("pickFiles");
    auto* ok = dialog->findChild<QPushButton*>("createAsset");
    const auto a = dir.filePath("desk.stl"), b = dir.filePath("second.stl");
    QFile file(a);
    QVERIFY(file.open(QFile::WriteOnly));
    file.write("solid desk\nendsolid desk\n");
    file.close();
    QVERIFY(QFile::copy(a, b));
    picked = {a, a};
    pick->click();
    ok->click();
    auto* error = dialog->findChild<QLabel*>("assetProblem");
    QTRY_VERIFY_WITH_TIMEOUT(dialog && ok->isEnabled() && error->text().contains("2. desk.stl"), waitMs);
    QCOMPARE(dialog->title->text(), "Desk");
    input->setCurrentItem(input->topLevelItem(1));
    input->setFocus();
    QTest::keyClick(input, Qt::Key_Delete);
    QCOMPARE(dialog->paths.size(), 1);
    QMimeData data;
    data.setUrls({QUrl::fromLocalFile(b)});
    QDragEnterEvent enter(QPoint(8,8), Qt::CopyAction, &data, Qt::LeftButton, {});
    QApplication::sendEvent(input->viewport(), &enter);
    QVERIFY(enter.isAccepted());
    QDropEvent event(QPointF(8,8), Qt::CopyAction, &data, Qt::LeftButton, {});
    QApplication::sendEvent(input->viewport(), &event);
    QCOMPARE(dialog->paths.size(), 2);
    ok->click();
    QTRY_VERIFY_WITH_TIMEOUT(dialog && dialog->findChild<QPushButton*>("skipDuplicates"), waitMs);
    dialog->findChild<QPushButton*>("cancelFileChange")->click();
    QTRY_VERIFY(ok->isEnabled() && !dialog->findChild<QDialog*>("fileConfirmation"));
    for (auto theme : {QString("light"), QString("dark")}) {
      action(w, qPrintable("theme." + theme))->trigger();
      QApplication::processEvents();
      QVERIFY(dialog->grab().save(shots + "/new-" + theme + ".png"));
      const auto original = dialog->size();
      dialog->resize(dialog->minimumSizeHint());
      QApplication::processEvents();
      QVERIFY(dialog->grab().save(shots + "/new-min-" + theme + ".png"));
      dialog->resize(original);
    }
    ok->click();
    QTRY_VERIFY_WITH_TIMEOUT(dialog && dialog->findChild<QPushButton*>("skipDuplicates"), waitMs);
    dialog->findChild<QPushButton*>("confirmFileChange")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog, waitMs);
    auto* show = w.findChild<QPushButton*>("showCreated");
    QTRY_VERIFY_WITH_TIMEOUT(show->isVisible(), waitMs);
    QCOMPARE(search->text(), "chair");
    QTRY_VERIFY_WITH_TIMEOUT(c->selectionCount() == 1 && pane->heading->text().startsWith("Chair"), waitMs);
    show->click();
    QTRY_VERIFY_WITH_TIMEOUT(c->inspector->heading->text() == "Desk" &&
                             c->inspector->files->topLevelItemCount() == 2, waitMs);
    QVERIFY(search->text().isEmpty());

    w.close();
  }

  void untypedCover() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/legacy-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(untypedImageFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* pane = c->inspector;
    auto* actions = w.findChild<FileActions*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 1, waitMs);
    chooseRow(c, 0);
    QTRY_VERIFY_WITH_TIMEOUT(pane->files->currentItem() &&
                             pane->files->currentItem()->text(0) == "image.dat", waitMs);
    QCOMPARE(pane->files->currentItem()->data(0, Qt::UserRole).toInt(), 3);
    QVERIFY(pane->files->currentItem()->data(0,Qt::AccessibleDescriptionRole).toString().isEmpty());
    QCOMPARE(pane->preview->findChild<QComboBox*>("pictures")->currentText(),"image.dat");
    QFile note(dir.filePath("readme.txt"));
    QVERIFY(note.open(QFile::WriteOnly));
    note.write("New content");
    note.close();
    QTRY_VERIFY_WITH_TIMEOUT(actions->reason(pane).isEmpty(), waitMs);
    actions->start("add", pane, {}, {note.fileName()});
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QDialog*>("fileConfirmation"), waitMs);
    auto* warning = w.findChild<QDialog*>("fileConfirmation");
    bool mayChange = false;
    for (auto* line : warning->findChildren<QLabel*>()) mayChange |= line->text().contains("cover may change");
    QVERIFY(mayChange);
    for (auto theme : {QString("light"), QString("dark")}) {
      action(w, qPrintable("theme." + theme))->trigger();
      QApplication::processEvents();
      QVERIFY(warning->grab().save(qEnvironmentVariable("AM_OWN_SHOTS") + "/cover-" + theme + ".png"));
    }
    warning->findChild<QPushButton*>("confirmFileChange")->click();
    QTRY_COMPARE_WITH_TIMEOUT(pane->files->topLevelItemCount(), 2, 60000);
    w.close();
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    am::log::set_sink(events);
    auto restoreSink = qScopeGuard([] { am::log::set_sink({}); });
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    auto* pane = c->inspector;
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    QSignalSpy ready(pane, &Inspector::imageReady);
    c->selection->setCurrentIndex(c->model->index(0, 0), QItemSelectionModel::ClearAndSelect);
    QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty() && drafts->editable(), waitMs);
    const auto id = c->model->row(0).id;
    auto before = app::CatalogSession::open(lib.toStdU16String());
    QVERIFY(before);
    auto baseline = before->details(id.toStdString());
    QVERIFY(baseline);
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->choices.tags.empty() && w.findChild<QWidget*>("row-title"), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    auto* cover = pane->preview->findChild<QPushButton*>("setCover");
    QVERIFY(!cover->isEnabled());
    const bool writable = storageWritable(lib);
    QTRY_COMPARE(cover->toolTip(), writable ? "This image is already the cover" : "This library is read-only.");
    pane->files->setCurrentItem(pane->files->findItems("front.jpg", Qt::MatchExactly).first());
    if (writable) {
      QTRY_VERIFY(cover->isEnabled());
      cover->click();
    } else {
      nlohmann::json front;
      for (const auto& f : baseline->at("files"))
        if (f.value("original_name", "") == "front.jpg") front = f.at("id");
      QVERIFY(front.is_string() && !cover->isEnabled());
      QVERIFY(drafts->add(*baseline, {"cover", "set", {}, {{"value", front}}, {}, {}}).isEmpty());
    }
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
    QTRY_VERIFY_WITH_TIMEOUT(c->selectionCount() == 1 && w.findChild<QLabel*>("draftSummary"), waitMs);
    const int row = c->selection->currentIndex().row();
    QCOMPARE(c->model->row(row).id, id);
    QCOMPARE(c->model->row(row).edit, AssetRow::Dirty);
    QTRY_VERIFY(pane->files->currentItem());
    if (!storageWritable(lib)) {
      action(w, "edit.discard")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
      return;
    }
    QTRY_VERIFY_WITH_TIMEOUT(polls.load() >= 3, waitMs);
    QCOMPARE(events->opened.load(), 1);
    QCOMPARE(events->reads.load(), 0);
    QProcess owner;
    owner.start(QCoreApplication::applicationFilePath(), {"--owner", lib});
    QVERIFY(owner.waitForReadyRead(waitMs));
    QCOMPARE(owner.readLine().trimmed(), "locked");
    c->selection->setCurrentIndex(c->model->index((row + 1) % 4, 0), QItemSelectionModel::ClearAndSelect);
    QTRY_VERIFY_WITH_TIMEOUT(drafts->waiting, waitMs);
    QVERIFY(w.findChild<QLabel*>("draftStatus")->text().contains("Waiting for the library"));
    QCOMPARE(c->model->row(row).edit, AssetRow::Writing);
    c->selection->setCurrentIndex(c->model->index(row, 0), QItemSelectionModel::ClearAndSelect);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails"), waitMs);
    editTitle(w, "Next revision");
    draftShot(w, shots + "/waiting.png");
    owner.write("\n");
    QVERIFY(owner.waitForFinished());
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(c->selectionCount() == 1 && pane->heading->text().contains("Next revision"), waitMs);
    auto thumbnail = [&]() -> QImage {
      for (int n = 0; n < c->model->rowCount(); ++n)
        if (c->model->row(n).id == id && c->model->cover(n)) return c->model->cover(n)->image;
      return {};
    };
    QTRY_VERIFY_WITH_TIMEOUT(!thumbnail().isNull(), waitMs);
    const auto previous = thumbnail();
    pane->open(false);
    QTRY_VERIFY(pane->viewer);
    QPointer<Inspector> full = pane->viewer->findChild<Inspector*>();
    QTRY_VERIFY_WITH_TIMEOUT(full && full->files->currentItem(), waitMs);
    auto* button = full->preview->findChild<QPushButton*>("setCover");
    QSignalSpy decoded(full, &Inspector::imageReady);
    const auto side = full->files->findItems("side.png", Qt::MatchExactly);
    QCOMPARE(side.size(), 1);
    full->files->setCurrentItem(side.first());
    QTRY_VERIFY_WITH_TIMEOUT(!decoded.isEmpty() && button->isEnabled(), waitMs);
    QTest::mouseClick(button,Qt::LeftButton);
    QVERIFY(!button->isEnabled());
    QCOMPARE(side.first()->data(0,Qt::AccessibleTextRole).toString(),QStringLiteral("side.png — Cover"));
    QApplication::processEvents();
    QVERIFY(pane->viewer && pane->viewer->grab().save(shots + "/viewer.png"));
    pane->viewer->close();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    auto latest = session->details(id.toStdString());
    QVERIFY(latest);
    QVERIFY(latest->at("primary_preview") != data->at("primary_preview"));
    QTRY_VERIFY_WITH_TIMEOUT(!thumbnail().isNull() && thumbnail() != previous, waitMs);
  }

  void editConflict() {
    const auto shots = qEnvironmentVariable("AM_EDIT_SHOTS");
    QTemporaryDir dir(shots + "/conflict-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow w(startup(dir.path()));
    w.resize(1280, 820);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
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
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    auto choose = [&](int i) {
      c->selection->setCurrentIndex(c->model->index(i, 0), QItemSelectionModel::ClearAndSelect);
      QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails") && drafts->editable(), waitMs);
    };
    choose(0);
    auto id = c->model->row(0).id;
    editTitle(w, "Replacement");
    choose(1);
    QCOMPARE(c->model->row(0).edit, AssetRow::Dirty);
    choose(0);
    if (!storageWritable(lib)) {
      action(w, "edit.discard")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
      return;
    }
    QVERIFY(supportTitle(lib, id));
    action(w, "edit.write")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("draftRetry"), waitMs);
    // The list is empty for a moment while it reloads after a write.
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() && c->model->row(0).edit == AssetRow::Failed, waitMs);
    draftShot(w, shots + "/conflict.png");
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("draftRetry"), waitMs);
    w.findChild<QPushButton*>("draftRetry")->click();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() && c->model->row(0).edit == AssetRow::Failed &&
                             w.findChild<QPushButton*>("draftRetry"), waitMs);
    answerDraft(w, "Replace", "claim");
    w.findChild<QPushButton*>("draftRetry")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
      w.openLibrary(lib);
      auto* c = w.findChild<Catalog*>();
      QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
      c->selection->setCurrentIndex(c->model->index(0, 0), QItemSelectionModel::ClearAndSelect);
      QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("editDetails") && w.findChild<DraftQueue*>()->editable(), waitMs);
      editTitle(w, "Recovered chair");
      auto session = app::CatalogSession::open(lib.toStdU16String());
      QVERIFY(session);
      auto current = session->details(c->selectedAsset().toStdString());
      QVERIFY(current);
      QVERIFY(w.drafts->add(*current, {"source", "add", {}, {{"kind","website"},{"name","Saved source"}}, {}, {}}).isEmpty());
      QTRY_VERIFY_WITH_TIMEOUT(!w.findChild<DraftQueue*>()->saving(), waitMs);
      QVERIFY(QFileInfo::exists(options.configDir + "/drafts.sqlite"));
      QTRY_VERIFY(w.findChild<DraftQueue*>()->canDiscard());
      QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QLabel*>("draftSummary"), waitMs);
      answerDraft(w, "Cancel", "close");
      QVERIFY(!w.close());
      // Destroy without accepting closeEvent, as if the process had gone away.
    }
    {
      auto safe = options;
      safe.safe = true;
      MainWindow w(safe);
      w.show();
      QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
      if (!w.hasLibrary()) w.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(w.findChild<DraftQueue*>()->hasChanges(), waitMs);
      QVERIFY(!action(w, "edit.write")->isEnabled());
      QVERIFY(action(w, "edit.write")->toolTip().contains("Safe mode"));
      QVERIFY(w.close());
    }
    MainWindow w(options);
    w.show();
    bool prompted = false;
    QTimer timer;
    connect(&timer, &QTimer::timeout, &w, [&] {
      if (auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget())) {
        prompted = true;
        box->grab().save(shots + "/recovery.png");
        box->reject();
        timer.stop();
      }
    });
    timer.start(15);
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    if (!w.hasLibrary()) w.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(prompted, waitMs);
    QVERIFY(w.findChild<DraftQueue*>()->hasChanges());
    QTRY_COMPARE_WITH_TIMEOUT(w.findChild<Catalog*>()->model->rowCount(), 4, waitMs);
    chooseRow(w.findChild<Catalog*>(), 0);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QLabel*>("draftSummary") &&
                             w.findChild<QLabel*>("draftSummary")->text().contains("Saved source"), waitMs);
    answerDraft(w, "Discard");
    QVERIFY(w.close());
    QVERIFY(!w.findChild<DraftQueue*>()->hasChanges());
  }

#ifdef AM_WITH_RENDER3D
  void sensitiveSafe() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT")+"/sensitive-safe-XXXXXX");
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("library");
    options.safe = true;
    QVERIFY(dir.isValid() && previewShapesFixture(options.initialLibrary,qEnvironmentVariable("AM_VIEWER_IMAGES")));
    auto profile = readSettings(dir.path(),options.configDir);
    profile.data.blur_sensitive = true;
    profile.data.sensitive_tags = {"Wood"};
    QVERIFY(writeSettings(profile, File::ui).isEmpty());
    const auto before = read(options.configDir+"/ui.toml");
    MainWindow w(options);
    auto* c = w.findChild<Catalog*>();
    auto* m = c->model;
    w.show();
    QTRY_VERIFY2_WITH_TIMEOUT(m->rowCount()==4,qPrintable(w.windowTitle()),waitMs);
    auto* toggle = action(w,"view.blur_sensitive");
    QVERIFY(toggle->isChecked() && !toggle->isEnabled());
    auto* show = c->inspector->preview->findChild<QWidget*>("imageCanvas")->findChild<QPushButton*>("showSensitive");
    c->setSort(AssetListModel::Title,Qt::AscendingOrder);
    QTRY_VERIFY2_WITH_TIMEOUT(m->rowCount()==4 && m->row(0).title=="Chair 0",qPrintable(w.windowTitle()),waitMs);
    chooseRow(c,0);
    QTRY_VERIFY2_WITH_TIMEOUT(show->isVisible(),qPrintable(m->row(0).title),waitMs);
    QTest::keyClick(show,Qt::Key_Space);
    QVERIFY(!show->isVisible() && toggle->isChecked());
    m->configurePictures({});
    QCOMPARE(m->pictureState(0), PictureState::clear);
    m->configurePictures({"Wood"});
    QTRY_VERIFY2_WITH_TIMEOUT(show->isVisible(),qPrintable(m->row(0).title),waitMs);
    m->extra[0] = AssetDetails{};
    emit m->picturesChanged();
    QCOMPARE(m->pictureState(0), PictureState::unavailable);
    QVERIFY(show->isVisible());
    chooseRow(c,3);
    QTRY_VERIFY2_WITH_TIMEOUT(c->inspector->files->topLevelItemCount()==1,qPrintable(m->row(3).title),waitMs);
    QVERIFY(!show->isVisible());
    auto* jobs = w.findChild<JobCenter*>();
    QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork(),qPrintable(jobs->activity()),waitMs);
    QVERIFY(w.close());
    QCOMPARE(read(options.configDir+"/ui.toml"),before);
  }

  void sensitiveLibraries() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT")+"/sensitive-libs-XXXXXX");
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("one");
    const auto other = dir.filePath("two");
    auto profile = readSettings(dir.path(), options.configDir);
    profile.data.blur_sensitive = true;
    profile.data.sensitive_tags = {"Wood"};
    for (const auto& lib : {options.initialLibrary,other}) {
      QVERIFY(viewerFixture(lib,qEnvironmentVariable("AM_VIEWER_IMAGES"),false,false,false,true,lib == other));
      am::library::OpenOptions flags;
      flags.mode = am::library::Mode::read_only;
      auto handle = am::library::Library::open(lib.toStdU16String(),flags);
      QVERIFY(handle && profile.libraries.connect(*handle));
    }
    QVERIFY(writeSettings(profile,File::libraries).isEmpty());
    QVERIFY(writeSettings(profile,File::ui).isEmpty());
    MainWindow w(options);
    auto* c = w.findChild<Catalog*>();
    auto* m = c->model;
    auto* pool = w.findChild<Connections*>();
    w.resize(1300,900);
    w.show();
    QTRY_VERIFY2_WITH_TIMEOUT(pool->available().refs.size()==2 && m->rowCount()==4,qPrintable(w.windowTitle()),waitMs);
    c->searchBar->scope->setCurrentIndex(1);
    QTRY_VERIFY2_WITH_TIMEOUT(m->rowCount()==8,qPrintable(QString::number(m->rowCount())),waitMs);
    QSet<QString> ids;
    int checked = 0;
    for (int n=0; n<8; ++n) {
      if (m->row(n).title != "Chair 1") continue;
      ids.insert(m->row(n).id);
      chooseRow(c,n);
      const auto expected = c->foreignSelection() ? PictureState::clear : PictureState::hidden;
      QTRY_VERIFY2_WITH_TIMEOUT(m->pictureState(n)==expected, qPrintable(m->row(n).identity()),waitMs);
      ++checked;
    }
    QCOMPARE(checked,2);
    QCOMPARE(ids.size(),1);
    auto* jobs = w.findChild<JobCenter*>();
    QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork(),qPrintable(jobs->activity()),waitMs);
  }

  void sensitiveDraft() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT")+"/sensitive-draft-XXXXXX");
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("library");
    QVERIFY(viewerFixture(options.initialLibrary,qEnvironmentVariable("AM_VIEWER_IMAGES"),false,true));
    if (!storageWritable(options.initialLibrary)) return;
    auto profile = readSettings(dir.path(),options.configDir);
    profile.data.write_changes = "manual";
    profile.data.blur_sensitive = true;
    profile.data.sensitive_tags = {"Handmade","NSFW"};
    QVERIFY(writeSettings(profile,File::ui).isEmpty());
    MainWindow w(options);
    auto* c = w.findChild<Catalog*>();
    auto* m = c->model;
    auto* drafts = w.findChild<DraftQueue*>();
    auto* jobs = w.findChild<JobCenter*>();
    w.show();
    QTRY_VERIFY2_WITH_TIMEOUT(m->rowCount()==4 && drafts->editable(), qPrintable(w.windowTitle()), waitMs);
    c->setSort(AssetListModel::Title,Qt::AscendingOrder);
    QTRY_VERIFY2_WITH_TIMEOUT(m->rowCount()==4 && m->row(0).title=="Chair 0",qPrintable(w.windowTitle()),waitMs);
    chooseRow(c,0);
    const auto id = m->row(0).id;
    auto state = [&] { return QString("rows=%1 state=%2 busy=%3").arg(m->rowCount())
        .arg(int(m->pictureState(0))).arg(jobs->hasWork()); };
    QTRY_VERIFY2_WITH_TIMEOUT(m->pictureState(0)==PictureState::clear && m->details(0) &&
        m->details(0)->tags.contains("? Handmade"),qPrintable(state()),waitMs);
    for (const auto* op : {"add","remove"}) {
      auto session = app::CatalogSession::open(options.initialLibrary.toStdU16String());
      QVERIFY(session);
      auto entry = session->details(id.toStdString());
      QVERIFY(entry);
      QVERIFY(drafts->add(*entry,{"tag",op,{},{{"value","nSfW"}},{},{}}).isEmpty());
      QVERIFY(m->pictureState(0)==PictureState::hidden);
      QTRY_VERIFY2_WITH_TIMEOUT(drafts->canWrite(),qPrintable(state()),waitMs);
      drafts->writeAll();
      const auto expected = QString(op)=="add" ? PictureState::hidden : PictureState::clear;
      QTRY_VERIFY2_WITH_TIMEOUT(!drafts->hasChanges() && !jobs->hasWork() && m->rowCount()==4 &&
          m->pictureState(0)==expected,qPrintable(state()),waitMs);
    }
  }

  void sensitiveFrames() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/sensitive-XXXXXX");
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("library");
    QVERIFY(dir.isValid() && viewerFixture(options.initialLibrary, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    auto profile = readSettings(dir.path(), options.configDir);
    profile.data.blur_sensitive = true;
    profile.data.sensitive_tags = {" wOOD "};
    QVERIFY(writeSettings(profile, File::ui).isEmpty());
    std::set<PicturePlace> painted;
    bool leaked = false;
    observePicture = [&](PicturePlace place, const QImage& source, const QImage& displayed) {
      painted.insert(place);
      leaked |= source.cacheKey() == displayed.cacheKey() || displayed.width() > 8 || displayed.height() > 8;
    };
    auto reset = qScopeGuard([] { observePicture = {}; });
    MainWindow w(options);
    auto* c = w.findChild<Catalog*>();
    auto* m = c->model;
    auto* pane = c->inspector;
    auto gate = std::make_shared<std::atomic_bool>(true);
    m->beforeRead = [gate](QString kind, std::stop_token stop) {
      while (kind == "view" && *gate && !stop.stop_requested()) QThread::msleep(5);
    };
    auto unlock = qScopeGuard([gate] { *gate = false; });
    auto state = [&] { return QString("rows=%1 painted=%2 leaked=%3 current=%4")
        .arg(m->rowCount()).arg(painted.size()).arg(leaked).arg(c->selection->currentIndex().row()); };
    w.resize(980,680);
    w.show();
    QTRY_VERIFY2_WITH_TIMEOUT(m->rowCount() == 4 && painted.contains(PicturePlace::card), qPrintable(state()), waitMs);
    chooseRow(c,0);
    auto show = [](QWidget* area) {
      return area->findChild<QWidget*>("imageCanvas")->findChild<QPushButton*>("showSensitive");
    };
    QTRY_VERIFY2_WITH_TIMEOUT(painted.contains(PicturePlace::preview), qPrintable(state()), waitMs);
    QVERIFY(!leaked && !show(pane->preview)->isVisible());
    *gate = false;
    QTRY_VERIFY2_WITH_TIMEOUT(show(pane->preview)->isVisible(), qPrintable(state()), waitMs);
    for (auto theme : {"theme.dark","theme.light"}) {
      action(w,theme)->trigger();
      for (int edge : app::default_thumbnail_sizes) {
        c->setSize(edge);
        c->cards->scrollToBottom();
        c->cards->viewport()->repaint();
        c->cards->scrollToTop();
        w.resize(920 + edge,650 + edge);
        QApplication::processEvents();
      }
    }
    c->setTable(true);
    c->showThumbnails(true);
    QTRY_VERIFY2_WITH_TIMEOUT(painted.contains(PicturePlace::table), qPrintable(state()), waitMs);
    c->setTable(false);
    chooseRow(c,0);
    QTRY_VERIFY2_WITH_TIMEOUT(action(w,"asset.edit_details")->isEnabled() && m->cover(0), qPrintable(state()), waitMs);
    action(w,"asset.edit_details")->trigger();
    QTRY_VERIFY2_WITH_TIMEOUT(painted.contains(PicturePlace::editor), qPrintable(state()), waitMs);
    auto* editor = w.findChild<QWidget*>("detailsWindow");
    QVERIFY(editor);
    editor->close();
    for (bool external : {false,true}) {
      pane->open(external);
      auto* host = external ? pane->separate.data() : pane->viewer.data();
      QVERIFY(host);
      const auto place = external ? PicturePlace::separate : PicturePlace::viewer;
      QTRY_VERIFY2_WITH_TIMEOUT(painted.contains(place) && show(host)->isVisible(),qPrintable(state()),waitMs);
      QTest::keyClick(host,Qt::Key_Right);
      QTRY_VERIFY2_WITH_TIMEOUT(show(host)->isVisible(),qPrintable(state()),waitMs);
      QTest::keyClick(host,Qt::Key_Escape);
      QTRY_VERIFY2_WITH_TIMEOUT(!(external ? pane->separate : pane->viewer),qPrintable(state()),waitMs);
    }
    QVERIFY2(!leaked,qPrintable(state()));
    observePicture = {};
    w.activateWindow();
    auto* button = show(pane->preview);
    button->setFocus();
    QTRY_VERIFY2_WITH_TIMEOUT(button->hasFocus(),qPrintable(state()),waitMs);
    QTest::keyClick(button,Qt::Key_Space);
    QVERIFY(!button->isVisible() && action(w,"view.blur_sensitive")->isChecked());
    QVERIFY(m->pictureState(0) == PictureState::hidden);
    pane->open(false);
    QTRY_VERIFY2_WITH_TIMEOUT(pane->viewer && pane->viewer->isVisible(), qPrintable(state()),waitMs);
    QVERIFY(!show(pane->viewer)->isVisible());
    QTest::keyClick(pane->viewer, Qt::Key_Right);
    QTRY_VERIFY2_WITH_TIMEOUT(show(pane->viewer)->isVisible(),qPrintable(state()),waitMs);
    QTest::keyClick(pane->viewer, Qt::Key_Left);
    QTRY_VERIFY2_WITH_TIMEOUT(show(pane->viewer)->isVisible(),qPrintable(state()),waitMs);
    QTest::keyClick(pane->viewer, Qt::Key_Escape);
    chooseRow(c,1);
    chooseRow(c,0);
    QTRY_VERIFY2_WITH_TIMEOUT(button->isVisible(),qPrintable(state()),waitMs);
    auto* jobs = w.findChild<JobCenter*>();
    QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork(),qPrintable(jobs->activity()),waitMs);
  }

  void sensitiveModel() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT")+"/sensitive-model-XXXXXX");
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("library");
    QVERIFY(dir.isValid() && projectFixture(options.initialLibrary, true));
    Frames frames;
    MainWindow w(options);
    auto* c = w.findChild<Catalog*>();
    auto* pane = c->inspector;
    auto* panel = pane->preview->findChild<ModelPanel*>();
    panel->view->useRenderer(&frames);
    c->model->thumbnailRenderer = &frames;
    w.resize(1300,900);
    w.show();
    auto state = [&] { return QString("rows=%1 renders=%2 model=%3").arg(c->model->rowCount())
        .arg(frames.thumbnails).arg(panel->models->currentText()); };
    QTRY_VERIFY2_WITH_TIMEOUT(c->model->rowCount() == 5,qPrintable(state()),waitMs);
    action(w,"view.blur_sensitive")->trigger();
    c->setSort(AssetListModel::Title,Qt::AscendingOrder);
    QTRY_VERIFY2_WITH_TIMEOUT(c->model->rowCount()==5 && c->model->row(0).title=="A Mixed",qPrintable(state()),waitMs);
    chooseRow(c,0);
    auto* caption = pane->preview->findChild<QLabel*>("projectCaption");
    auto* canvas = pane->preview->findChild<QWidget*>("imageCanvas");
    QTRY_VERIFY2_WITH_TIMEOUT(!pane->files->findItems("stand.lys", Qt::MatchExactly).empty(),qPrintable(state()),waitMs);
    pane->files->setCurrentItem(pane->files->findItems("stand.lys", Qt::MatchExactly).front());
    QTRY_VERIFY2_WITH_TIMEOUT(caption->isVisible() && canvas->findChild<QPushButton*>("showSensitive")->isVisible(),
                              qPrintable(state()),waitMs);
    chooseRow(c,2);
    QTRY_VERIFY2_WITH_TIMEOUT(panel->showModel->isVisible(),qPrintable(state()),waitMs);
    QVERIFY(!canvas->findChild<QPushButton*>("showSensitive")->isVisible());
    auto* reveal = panel->view->findChild<QPushButton*>("showSensitive");
    QVERIFY(!reveal->isVisible());
    bool painted = false, leaked = false;
    observePicture = [&](PicturePlace place, const QImage& source, const QImage& image) {
      if (place == PicturePlace::model) {
        painted = true;
        leaked |= source.cacheKey() == image.cacheKey();
      }
    };
    auto reset = qScopeGuard([] { observePicture = {}; });
    QTest::keyClick(panel->showModel, Qt::Key_Space);
    QTRY_VERIFY2_WITH_TIMEOUT(painted && reveal->isVisible(),qPrintable(state()),waitMs);
    QVERIFY(!leaked && !panel->showModel->isVisible());
    observePicture = {};
    QTest::keyClick(reveal,Qt::Key_Space);
    QVERIFY(!panel->view->obscured && !reveal->isVisible());
    auto* jobs = w.findChild<JobCenter*>();
    QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork(),qPrintable(jobs->activity()),waitMs);
  }

  void projectViews() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT")+"/project-XXXXXX");
    QVERIFY(dir.isValid());
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("library");
    QVERIFY(projectFixture(options.initialLibrary));
    Frames frames;
    MainWindow w(options);
    auto* c = w.findChild<Catalog*>();
    auto* pane = c->inspector;
    auto* panel = pane->preview->findChild<ModelPanel*>();
    panel->view->useRenderer(&frames);
    c->model->thumbnailRenderer = &frames;
    w.resize(1240,880);
    w.show();
    QTRY_VERIFY2_WITH_TIMEOUT(c->model->rowCount() == 5,qPrintable(w.windowTitle()),waitMs);
    c->setSort(AssetListModel::Title,Qt::AscendingOrder);
    QTRY_VERIFY2_WITH_TIMEOUT(c->model->rowCount()==5 && c->model->row(0).title=="A Mixed",
                              qPrintable(QString::number(c->model->rowCount())),waitMs);
    chooseRow(c,0);
    auto* preview = pane->preview;
    auto* list = preview->findChild<QComboBox*>("pictures");
    auto* two = preview->findChild<QToolButton*>("mode2D");
    auto* three = preview->findChild<QToolButton*>("mode3D");
    auto* caption = preview->findChild<QLabel*>("projectCaption");
    auto* why = preview->findChild<QLabel*>("previewReason");
    auto* open = preview->findChild<QPushButton*>("previewOpen");
    auto* cover = preview->findChild<QPushButton*>("setCover");
    auto state = [&] { return pane->heading->text()+" "+list->currentText()+" "+caption->accessibleName()+
        " "+why->text()+" "+panel->findChild<QLabel*>("modelStatus")->text(); };
    auto choose = [&](QString name) {
      auto* item = pane->files->findItems(name,Qt::MatchExactly).value(0);
      QVERIFY2(item,qPrintable(state()));
      pane->files->setCurrentItem(item);
    };
    QTRY_VERIFY2_WITH_TIMEOUT(list->count()==2 && two->isChecked(),qPrintable(state()),waitMs);
    for (const char* name : {"model.blend1","part.gcode","stand.lys"}) {
      choose(name);
      QTRY_VERIFY2_WITH_TIMEOUT(caption->isVisible() && caption->accessibleName()==QString("Picture saved in ")+name,
                                qPrintable(state()),waitMs);
      QCOMPARE(list->accessibleDescription(),"3 of 3");
      QVERIFY(!cover->isVisible() && !open->isVisible());
      QVERIFY(two->isChecked());
    }
    w.activateWindow();
    list->setFocus();
    QTRY_VERIFY2_WITH_TIMEOUT(list->hasFocus(),qPrintable(state()),waitMs);
    QTest::keyClick(list,Qt::Key_Left);
    QTRY_VERIFY2_WITH_TIMEOUT(list->count()==2 && list->currentText()=="back.png" && cover->isVisible(),
                              qPrintable(state()),waitMs);
    choose("none.3mf");
    QTRY_VERIFY2_WITH_TIMEOUT(three->isChecked() && panel->view->scene(),qPrintable(state()),waitMs);
    QTest::mouseClick(two,Qt::LeftButton);
    QTRY_VERIFY2_WITH_TIMEOUT(two->isChecked() && list->currentText()=="back.png",qPrintable(state()),waitMs);
    choose("desk.3mf");
    QTRY_VERIFY2_WITH_TIMEOUT(three->isChecked() && panel->view->scene(),qPrintable(state()),waitMs);
    const auto scene = panel->view->scene();
    QTest::mouseClick(two,Qt::LeftButton);
    QTRY_VERIFY2_WITH_TIMEOUT(caption->isVisible() && list->currentText()=="desk.3mf",qPrintable(state()),waitMs);
    for (bool separate : {false,true}) {
      pane->open(separate);
      auto host = separate ? pane->separate : pane->viewer;
      QVERIFY(host);
      auto* label = host->findChild<QLabel*>("projectCaption");
      QTRY_VERIFY2_WITH_TIMEOUT(label->isVisible() && label->text()=="Picture saved in desk.3mf",
                                qPrintable(label->text()+" "+state()),waitMs);
      auto* selector = host->findChild<QComboBox*>("pictures");
      selector->setFocus();
      QTest::keyClick(selector,Qt::Key_Left);
      QTRY_VERIFY2_WITH_TIMEOUT(selector->currentText()=="back.png",qPrintable(selector->currentText()),waitMs);
      QTest::keyClick(selector,Qt::Key_Escape);
      QTRY_VERIFY2_WITH_TIMEOUT(!host,qPrintable(state()),waitMs);
    }
    QTest::mouseClick(three,Qt::LeftButton);
    QTRY_VERIFY2_WITH_TIMEOUT(three->isChecked() && panel->view->scene()==scene,qPrintable(state()),waitMs);
    choose("old.blend");
    QTRY_VERIFY2_WITH_TIMEOUT(open->isVisible() && why->text()=="This project's picture cannot be read.",
                              qPrintable(state()),waitMs);
    choose("empty.lys");
    QTRY_VERIFY2_WITH_TIMEOUT(open->isVisible() && why->text()=="No picture is saved in this project.",
                              qPrintable(state()),waitMs);
    QVERIFY(!two->isChecked() && !three->isChecked() && !caption->isVisible() && !list->isVisible());
    choose("stand.lys");
    choose("front.png");
    QTRY_VERIFY2_WITH_TIMEOUT(two->isChecked() && list->currentText()=="front.png" && !caption->isVisible(),
                              qPrintable(state()),waitMs);
    chooseRow(c,4);
    QTRY_VERIFY2_WITH_TIMEOUT(caption->isVisible() && list->currentText()=="first.lys",qPrintable(state()),waitMs);
    auto* jobs = w.findChild<JobCenter*>();
    QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork(),qPrintable(jobs->activity()),waitMs);
  }

  void projectCards() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT")+"/cards-XXXXXX");
    auto lib = dir.filePath("library");
    QVERIFY(dir.isValid() && projectFixture(lib));
    auto session = am::application::CatalogSession::open(lib.toStdU16String());
    QVERIFY(session);
    auto id = QString::fromStdString(session->library_id());
    Frames frames;
    for (bool safe : {false,true}) {
      std::atomic_int starts{0};
      AssetListModel model(safe,nullptr);
      model.thumbnailRenderer = &frames;
      model.modelCacheWritable(!safe);
      model.beforeRead = [&](QString kind,std::stop_token) { if (kind=="projectPicture") ++starts; };
      model.start(lib,id,"title","asc");
      QTRY_VERIFY2_WITH_TIMEOUT(model.rowCount()==5,qPrintable(QString::number(model.rowCount())),waitMs);
      auto state = [&] {
        QString summary = QString("starts %1 draws %2").arg(starts.load()).arg(frames.thumbnails);
        for (int i=0;i<5;++i) if (auto* cover = model.cover(i))
          summary += QString(" %1 %2 %3").arg(i).arg(cover->kind).arg(cover->reason);
        return summary;
      };
      model.visible(0,0,256,false,-1);
      QTRY_VERIFY2_WITH_TIMEOUT(model.cover(0) && model.cover(1),qPrintable(state()),waitMs);
      QCOMPARE(model.cover(1)->kind,Cover::PendingProject);
      QCOMPARE(starts.load(),0);
      const int before = frames.thumbnails;
      model.visible(0,4,256,false,-1);
      auto done = [&] {
        for (int i=0;i<5;++i) {
          auto* item = model.cover(i);
          if (!item || item->kind==Cover::PendingProject || item->kind==Cover::PendingModel) return false;
        }
        return true;
      };
      QTRY_VERIFY2_WITH_TIMEOUT(done(),qPrintable(state()),waitMs);
      QCOMPARE(model.cover(0)->image.width(),9);
      QCOMPARE(model.cover(1)->image.width(),6);
      QCOMPARE(model.cover(4)->image.width(),5);
      QVERIFY(!model.cover(1)->isModel() && !model.cover(4)->isModel());
      for (auto i : {2,3}) {
        QCOMPARE(model.cover(i)->isModel(),!safe);
        QCOMPARE(model.cover(i)->image.isNull(),safe);
      }
      if (safe) QCOMPARE(frames.thumbnails,before);
      QCOMPARE(starts.load(),4);
    }
  }

  void modelThumbnails() {
    const auto probe = qEnvironmentVariable("AM_THUMBNAIL_PROBE");
    if (!probe.isEmpty()) return measureThumbnails(probe);
    using M = AssetListModel;
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/thumbs-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(thumbnailFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    const auto shots = qEnvironmentVariable("AM_THUMBNAIL_SHOTS");
    Frames frames;
    MainWindow w(startup(dir.path()));
    w.resize(1500, 950);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    auto* c = w.findChild<Catalog*>();
    auto* m = c->model;
    m->thumbnailLimits.source_bytes = 1 << 20;
    if (shots.isEmpty()) m->thumbnailRenderer = &frames;
    w.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(m->rowCount(), 6, waitMs);
    c->setSort(M::Title, Qt::AscendingOrder);
    c->setSize(192);
    QTRY_VERIFY_WITH_TIMEOUT(m->rowCount() == 6 && m->row(0).title == "A Mountain", waitMs);
    const auto done = [m] {
      for (int i = 0; i < 6; ++i)
        if (!m->cover(i) || m->cover(i)->kind == Cover::PendingModel) return false;
      return true;
    };
    QTRY_VERIFY_WITH_TIMEOUT(done(), 60000);
    QVERIFY(!m->cover(0)->image.isNull() && !m->cover(0)->isModel());
    QVERIFY(m->cover(1)->isModel());
    QVERIFY(m->cover(2)->image.isNull() && m->cover(2)->reason == "Invalid model");
    QVERIFY(m->cover(3)->isModel());
    QVERIFY(m->cover(4)->reason.contains("too large"));
    QCOMPARE(m->cover(5)->reason, "No image");
    const auto index = m->index(1, 0);
    QVERIFY(index.data(Qt::AccessibleTextRole).toString().contains("3D model"));
    QVERIFY(index.data(Qt::AccessibleDescriptionRole).toString().contains("3D model"));
    QVERIFY(!m->index(0, 0).data(Qt::AccessibleTextRole).toString().contains("3D model"));
    const auto tip = [&](int n) {
      auto* viewport = c->cards->viewport();
      const CardLayout card(c->cards->visualRect(m->index(n,0)), c->cards->font(), m->row(n),
                            c->cardFields(), c->thumbnailSize(), c->tagsVisible());
      const auto pos = card.info.center();
      QTest::mouseMove(viewport, pos);
      QHelpEvent event(QEvent::ToolTip, pos, viewport->mapToGlobal(pos));
      QApplication::sendEvent(viewport, &event);
    };
    tip(1);
    QTRY_VERIFY(QToolTip::text().contains("3D model thumbnail"));
    tip(2);
    QTRY_VERIFY(QToolTip::text().contains("Invalid model"));
    QToolTip::hideText();
    const auto original = m->cover(1)->image;
    for (const auto* theme : {"light","dark"}) {
      action(w, qPrintable(QString("theme.") + theme))->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(w.ready() && done(), waitMs);
      QApplication::processEvents();
      QCOMPARE(m->cover(1)->image, original);
      if (!shots.isEmpty()) {
        QTest::mouseMove(c->cards->viewport(), QPoint(1,1));
        QApplication::processEvents();
        QVERIFY(w.grab().save(shots + "/cards-" + theme + ".png"));
      }
    }
    if (shots.isEmpty() && storageWritable(lib)) {
      auto* panel = c->inspector->preview->findChild<ModelPanel*>();
      panel->view->useRenderer(&frames);
      chooseRow(c, 1);
      QTRY_VERIFY_WITH_TIMEOUT(panel->showModel->isVisible(), waitMs);
      panel->showModel->click();
      const auto items = panel->axisMenu->actions();
      QTRY_VERIFY_WITH_TIMEOUT(panel->view->scene() && items[6]->isEnabled(), waitMs);
      const int rendered = frames.thumbnails;
      items[1]->trigger();
      QCOMPARE(panel->view->upAxis(), am::geometry::UpAxis::y);
      QCOMPARE(frames.thumbnails, rendered);
      QCOMPARE(frames.thumbnailAxis, am::geometry::UpAxis::z);
      items[6]->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(frames.thumbnails > rendered && frames.thumbnailAxis == am::geometry::UpAxis::y, waitMs);
      QTRY_VERIFY_WITH_TIMEOUT(done(), waitMs);
    }
    c->setTable(true);
    c->showThumbnails(true);
    QTRY_VERIFY_WITH_TIMEOUT(m->cover(1) && m->cover(1)->isModel(),waitMs);
    QVERIFY(m->index(1,M::Thumbnail).data(Qt::AccessibleDescriptionRole).toString().contains("3D"));
    if (!shots.isEmpty()) {
      for (const auto* theme : {"dark","light"}) {
        action(w, qPrintable(QString("theme.") + theme))->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(w.ready() && m->cover(1) && m->cover(1)->isModel(), waitMs);
        QApplication::processEvents();
        QVERIFY(w.grab().save(shots + "/table-" + theme + ".png"));
      }
    }
    c->setTable(false);
    c->searchBar->showScope(true);
    QTRY_VERIFY_WITH_TIMEOUT(m->rowCount() == 1 && m->cover(0) && m->cover(0)->isModel(), waitMs);
    QVERIFY(m->row(0).trashed);
  }

  void thumbnailScheduling() {
    struct Held : model::Renderer {
      int calls = 0;
      model::Done done;
      model::Request last{};
      void bind(const void*, const model::Scene&) override {}
      void draw(model::Request request, model::Done complete) override {
        QVERIFY(!done && request.thumbnail);
        last = std::move(request);
        done = std::move(complete);
        ++calls;
      }
      void deliver(model::Failure error = model::Failure::none) {
        QImage image(last.pixels, QImage::Format_RGBA8888_Premultiplied);
        image.fill(Qt::transparent);
        image.setPixelColor(1,1,QColor(150,150,150,128));
        auto finish = std::exchange(done, {});
        finish({std::move(image),error,{}});
      }
    } frames;
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/queue-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(thumbnailFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    const auto id = QString::fromStdString(am::application::CatalogSession::open(lib.toStdU16String())->library_id());
    std::atomic_int meshes{0};
    std::atomic_bool block{true}, entered{false}, cancelled{false};
    auto make = [&] {
      auto m = std::make_unique<AssetListModel>(false, nullptr);
      m->thumbnailRenderer = &frames;
      m->beforeRead = [&](QString kind, std::stop_token token) {
        if (kind != "modelMesh") return;
        if (block.exchange(false)) {
          QSemaphore gate;
          std::stop_callback release(token, [&] { gate.release(); });
          entered = true;
          cancelled = gate.tryAcquire(1, waitMs);
          return;
        }
        ++meshes;
      };
      m->modelCacheWritable(true);
      m->start(lib, id, "title", "asc");
      return m;
    };
    auto m = make();
    QTRY_COMPARE_WITH_TIMEOUT(m->rowCount(),6,waitMs);
    auto show = [&](int n) { m->visible(n, n, 256, false, -1); };
    show(0);
    QTRY_VERIFY_WITH_TIMEOUT(m->cover(0) && m->cover(1),waitMs);
    QCOMPARE(frames.calls,0);
    show(1);
    QTRY_VERIFY_WITH_TIMEOUT(entered.load(),waitMs);
    m->prioritizeView(this, true);
    QTRY_VERIFY_WITH_TIMEOUT(cancelled.load(),waitMs);
    QCOMPARE(frames.calls,0);
    m->prioritizeView(this, false);
    QTRY_VERIFY_WITH_TIMEOUT(bool(frames.done),waitMs);
    m->prioritizeView(this, true);
    QVERIFY(frames.last.stop.stop_requested());
    frames.deliver();
    QVERIFY(!m->cover(1)->isModel());
    m->prioritizeView(this, false);
    QTRY_VERIFY_WITH_TIMEOUT(bool(frames.done),waitMs);
    show(2);
    QVERIFY(frames.last.stop.stop_requested());
    frames.deliver();
    QTRY_VERIFY_WITH_TIMEOUT(m->cover(2) && m->cover(2)->kind == Cover::ModelIssue,waitMs);
    const auto reads = meshes.load();
    m->invalidateFiles(id,m->row(2).id);
    show(2);
    QTRY_VERIFY_WITH_TIMEOUT(m->cover(2) && m->cover(2)->kind == Cover::ModelIssue,waitMs);
    QCOMPARE(meshes.load(),reads);
    show(1);
    QTRY_VERIFY_WITH_TIMEOUT(bool(frames.done),waitMs);
    frames.deliver();
    QTRY_VERIFY_WITH_TIMEOUT(m->cover(1)->isModel(),waitMs);
    const auto image = m->cover(1)->image;
    QCOMPARE(image.pixelColor(1,1).alpha(),128);
    const int rendered = frames.calls;
    m.reset();
    m = make();
    QTRY_COMPARE_WITH_TIMEOUT(m->rowCount(),6,waitMs);
    show(1);
    QTRY_VERIFY_WITH_TIMEOUT(m->cover(1) && m->cover(1)->hit,waitMs);
    QCOMPARE(m->cover(1)->image,image);
    QCOMPARE(frames.calls,rendered);
    QCOMPARE(meshes.load(),reads + 1);
    QVERIFY(m->index(1,0).data(Qt::AccessibleDescriptionRole).toString().contains("3D"));
    show(3);
    QTRY_VERIFY_WITH_TIMEOUT(bool(frames.done),waitMs);
    frames.deliver(model::Failure::draw);
    QCOMPARE(m->cover(3)->kind, Cover::Retry);
    show(0);
    show(3);
    QTRY_VERIFY_WITH_TIMEOUT(bool(frames.done),waitMs);
    frames.deliver(model::Failure::unavailable);
    show(4);
    QTRY_VERIFY_WITH_TIMEOUT(m->cover(4) && m->cover(4)->kind == Cover::Image,waitMs);
    QCOMPARE(frames.calls,rendered + 2);
    m->invalidateFiles(id,m->row(1).id);
    show(1);
    QTRY_VERIFY_WITH_TIMEOUT(m->cover(1) && m->cover(1)->hit && m->cover(1)->isModel(),waitMs);
    m.reset();
    m = make();
    QTRY_COMPARE_WITH_TIMEOUT(m->rowCount(),6,waitMs);
    show(3);
    QTRY_VERIFY_WITH_TIMEOUT(bool(frames.done),waitMs);
    m.reset();
    QVERIFY(frames.last.stop.stop_requested());
    frames.deliver();
  }

  void modelSafe() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/safe-model-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(modelFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    auto options = startup(dir.path());
    options.safe = true;
    MainWindow win(options);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    auto* catalog = win.findChild<Catalog*>();
    win.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 2, waitMs);
    const int part = catalog->model->row(0).title == "Spare part" ? 0 : 1;
    chooseRow(catalog, part);
    QTRY_VERIFY_WITH_TIMEOUT(catalog->model->cover(part), waitMs);
    QCOMPARE(catalog->model->cover(part)->kind, Cover::Image);
    QVERIFY(catalog->model->cover(part)->image.isNull());
    auto* panel = catalog->inspector->preview->findChild<ModelPanel*>();
    QTRY_VERIFY_WITH_TIMEOUT(panel->showModel->isVisible(), waitMs);
    for (auto id : {"asset.new", "asset.add_files"}) {
      QVERIFY(!action(win, id)->isEnabled());
      QVERIFY(action(win, id)->toolTip().contains("Safe mode"));
    }
    panel->showModel->click();
    QCOMPARE(panel->findChild<QLabel*>("modelStatus")->text(), "3D view is off in safe mode.");
    QVERIFY(!panel->actions->findChild<QToolButton*>("modelUp")->isEnabled());
    QVERIFY(!panel->view->scene());
    QVERIFY(!panel->view->backend());
  }

  void modelAxisLibraries() {
    Frames frames;
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/orientation-XXXXXX");
    QVERIFY(dir.isValid());
    const auto first = dir.filePath("Studio"), other = dir.filePath("Workshop");
    auto options = startup(dir.path());
    auto profile = readSettings(options.executableDir,options.configDir);
    for (const auto& path : {first,other}) {
      QVERIFY(modelFixture(path,qEnvironmentVariable("AM_VIEWER_IMAGES")));
      am::library::OpenOptions flags;
      flags.mode = am::library::Mode::read_only;
      auto lib = am::library::Library::open(path.toStdU16String(),flags);
      QVERIFY(lib && profile.libraries.connect(*lib));
    }
    const auto foreign = profile.libraries.entries.back().library_id;
    QVERIFY(writeSettings(profile,File::libraries).isEmpty());
    options.initialLibrary = first;
    MainWindow w(options);
    w.show();
    auto* c = w.findChild<Catalog*>();
    auto* panel = c->inspector->preview->findChild<ModelPanel*>();
    panel->view->useRenderer(&frames);
    c->model->thumbnailRenderer = &frames;
    auto* pool = w.findChild<Connections*>();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready() && c->model->rowCount() == 2 && pool->available().refs.size() == 2,waitMs);
    c->searchBar->scope->setCurrentIndex(1);
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(),4,waitMs);
    int row = 0;
    for (int i = 0; i < 4; ++i)
      if (c->model->row(i).library.toStdString() == foreign && c->model->row(i).title == "Spare part") {
        QTRY_VERIFY_WITH_TIMEOUT(c->model->cover(i) && c->model->cover(i)->isModel(),waitMs);
        QVERIFY(!QDir(other + "/.am/cache/thumbs").exists());
      }
    while (row < 4 && (c->model->row(row).library.toStdString() != foreign ||
                       c->model->row(row).title != "Fluted vase")) ++row;
    QVERIFY(row < 4);
    chooseRow(c,row);
    auto* up = panel->actions->findChild<QToolButton*>("modelUp");
    QTRY_VERIFY_WITH_TIMEOUT(panel->parentWidget()->findChild<QWidget*>("previewModes")->isVisible(),waitMs);
    panel->parentWidget()->findChild<QToolButton*>("mode3D")->click();
    QTRY_VERIFY_WITH_TIMEOUT(up->isEnabled() && panel->view->scene(),waitMs);
    const auto items = panel->axisMenu->actions();
    items[2]->trigger();
    QCOMPARE(up->text(),"Up: X");
    QVERIFY(!items[6]->isEnabled() && !items[7]->isEnabled());
    QVERIFY(items.last()->isVisible() && items.last()->text().contains("Make Library Current"));
    QCOMPARE(up->toolTip(),items.last()->text());
    chooseRow(c,(row + 1) % 4,true);
    QVERIFY(c->foreignSelection() && !action(w,"asset.edit_details")->isEnabled());
    QCOMPARE(action(w,"asset.edit_details")->toolTip(),"Select assets from the current library only.");
  }

  void modelAxis() {
    using Axis = am::geometry::UpAxis;
    Frames frames;
    const auto shots = qEnvironmentVariable("AM_AXIS_SHOTS");
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/axis-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(modelFixture(lib,qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow w(startup(dir.path()));
    w.resize(1280,880);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(),waitMs);
    auto* c = w.findChild<Catalog*>();
    auto* pane = c->inspector;
    auto* panel = pane->preview->findChild<ModelPanel*>();
    auto* up = panel->actions->findChild<QToolButton*>("modelUp");
    auto* actions = w.findChild<FileActions*>();
    auto* view = panel->view;
    if (shots.isEmpty()) {
      // Keep creation of a native offscreen surface out of the keyboard focus test.
      c->model->thumbnailRenderer = &frames;
      view->useRenderer(&frames);
    }
    w.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(),2,waitMs);
    chooseRow(c,c->model->row(0).title == "Fluted vase" ? 0 : 1);
    QTRY_VERIFY_WITH_TIMEOUT(panel->parentWidget()->findChild<QWidget*>("previewModes")->isVisible(),waitMs);
    QSignalSpy ready(view,&ModelView::rendered);
    panel->parentWidget()->findChild<QToolButton*>("mode3D")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty() && up->isEnabled(),waitMs);
    QCOMPARE(up->text(),"Up: Z");
    QCOMPARE(up->accessibleName(),up->text());
    const auto dims = panel->findChild<QLabel*>("modelDimensions")->text();
    auto* menu = up->menu();
    QCOMPARE(helpTopic(menu),helpTopic(up));
    auto items = menu->actions();
    QCOMPARE(items[0]->text(),"Z Up");
    QCOMPARE(items[1]->text(),"Y Up");
    QCOMPARE(items[2]->text(),"X Up");
    QVERIFY(items[3]->isSeparator() && items[5]->isSeparator());
    QCOMPARE(items[4]->text(),"Upside Down");
    auto* axes = items[0]->actionGroup();
    QVERIFY(axes && axes->isExclusive() && axes->actions().size() == 3);
    QVERIFY(!items[4]->actionGroup() && items[4]->isCheckable());
    QCOMPARE(items[6]->text(),"Save for This Model");
    QCOMPARE(items[7]->text(),"Save for All Models in Asset…");
    w.activateWindow();
    up->setFocus();
    QTRY_VERIFY_WITH_TIMEOUT(up->hasFocus(),waitMs);
    QTimer::singleShot(50,menu,[menu,items] {
      if (!menu->isVisible()) return;
      menu->setActiveAction(items[0]);
      QTest::keyClick(menu,Qt::Key_Down);
      QTest::keyClick(menu,Qt::Key_Return);
      menu->close();
    });
    QTest::keyClick(up,Qt::Key_Space);
    QTRY_COMPARE_WITH_TIMEOUT(up->text(),"Up: Y",waitMs);
    QCOMPARE(view->upAxis(),Axis::y);
    items[4]->trigger();
    QCOMPARE(up->text(),"Up: -Y");
    QVERIFY(items[1]->isChecked() && items[4]->isChecked());
    QCOMPARE(panel->findChild<QLabel*>("modelDimensions")->text(),dims);
    view->setFocus();
    // A slow run delivers the activation of the menu after it has closed.
    QTRY_VERIFY_WITH_TIMEOUT((w.activateWindow(), view->hasFocus()),waitMs);
    QTest::keyClick(view,Qt::Key_Plus);
    QVERIFY(view->camera().zoom > 1);
    items[2]->trigger();
    QCOMPARE(view->camera().zoom,1.);
    QCOMPARE(view->upAxis(),Axis::x);
    QTest::mouseClick(view,Qt::RightButton);
    auto* context = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(context && context->actions().contains(menu->menuAction()));
    context->close();
    panel->step(1);
    QTRY_VERIFY_WITH_TIMEOUT(view->scene() && up->text() == "Up: Z",waitMs);
    panel->step(-1);
    QTRY_VERIFY_WITH_TIMEOUT(view->scene() && up->text() == "Up: X",waitMs);
    pane->open(false);
    QTRY_VERIFY(pane->viewer);
    auto* full = pane->viewer->findChild<ModelPanel*>();
    QTRY_VERIFY_WITH_TIMEOUT(full->view->scene(),waitMs);
    QCOMPARE(full->view->upAxis(),Axis::x);
    full->axisMenu->actions()[1]->trigger();
    QCOMPARE(view->upAxis(),Axis::y);
    if (!shots.isEmpty()) {
      for (const QString theme : {"light","dark"}) {
        QSignalSpy drawn(full->view,&ModelView::rendered);
        action(w,qPrintable("theme." + theme))->trigger();
        full->view->fit();
        QTRY_VERIFY_WITH_TIMEOUT(!drawn.isEmpty(),waitMs);
        QVERIFY(pane->viewer->grab().save(shots + "/viewer-" + theme + ".png"));
      }
    }
    pane->viewer->close();
    QTRY_VERIFY(!pane->viewer);
    if (!storageWritable(lib)) {
      QVERIFY(!items[6]->isEnabled());
      return;
    }
    QTRY_VERIFY_WITH_TIMEOUT(actions->reason(pane).isEmpty(),waitMs);
    auto* center = w.findChild<JobCenter*>();
    Snapshot readOnly;
    readOnly.jobs = std::make_shared<JobSnapshot>();
    readOnly.readOnly = true;
    center->apply(readOnly,true);
    actions->refresh();
    items[2]->trigger();
    QCOMPARE(view->upAxis(),Axis::x);
    QVERIFY(!items[6]->isEnabled() && !items[7]->isEnabled() && items.last()->text().contains("read-only"));
    readOnly.readOnly = false;
    center->apply(readOnly,true);
    actions->refresh();
    QTRY_VERIFY_WITH_TIMEOUT(items[6]->isEnabled(),waitMs);
    auto* drafts = w.findChild<DraftQueue*>();
    const auto asset = c->selectedAsset();
    editTitle(w,"Pending title");
    QTRY_VERIFY_WITH_TIMEOUT(drafts->changeCount(asset),waitMs);
    items[7]->trigger();
    auto dialog = [&] { return panel->findChild<QDialog*>("saveOrientation"); };
    QTRY_VERIFY(dialog());
    QCOMPARE(helpTopic(dialog()),helpTopic(up));
    QCOMPARE(dialog()->findChildren<QLabel*>().size(),2);
    dialog()->reject();
    QTRY_VERIFY(!dialog());
    auto mesh = view->scene();
    items[6]->trigger();
    QVERIFY(!dialog());
    items[1]->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(view->scene() && view->scene() != mesh && items[7]->isEnabled(),60000);
    QCOMPARE(view->upAxis(),Axis::y);
    QVERIFY(drafts->summary(asset).contains("Pending title"));
    for (const QString theme : {"light","dark"}) {
      ready.clear();
      action(w,qPrintable("theme." + theme))->trigger();
      view->fit();
      QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty(),waitMs);
      if (!shots.isEmpty()) {
        QVERIFY(w.grab().save(shots + "/preview-" + theme + ".png"));
        menu->popup(up->mapToGlobal(up->rect().bottomLeft()));
        QTRY_VERIFY(menu->isVisible());
        QVERIFY(menu->grab().save(shots + "/menu-" + theme + ".png"));
        menu->close();
      }
      items[7]->trigger();
      QTRY_VERIFY(dialog() && dialog()->isVisible());
      const auto lines = dialog()->findChildren<QLabel*>();
      QCOMPARE(lines.size(),3);
      QCOMPARE(lines[0]->text(),"Save “Y up” for all 20 models in “Fluted vase”?");
      QVERIFY(lines[1]->text().startsWith("1 model already"));
      QCOMPARE(lines[2]->text(),"The model files are not changed.");
      if (!shots.isEmpty()) QVERIFY(dialog()->grab().save(shots + "/save-" + theme + ".png"));
      mesh = view->scene();
      if (theme == "light") dialog()->reject();
      else dialog()->findChild<QPushButton*>("confirmFileChange")->click();
      QTRY_VERIFY(!dialog());
    }
    QTRY_VERIFY_WITH_TIMEOUT(view->scene() && view->scene() != mesh && items[7]->isEnabled(),60000);
    panel->step(1);
    QTRY_VERIFY_WITH_TIMEOUT(view->scene() && view->upAxis() == Axis::y,waitMs);
    QVERIFY(drafts->summary(asset).contains("Pending title"));
    action(w,"edit.write")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(),60000);
    QTRY_VERIFY_WITH_TIMEOUT(c->selectedAsset() == asset && action(w,"asset.trash")->isEnabled(),waitMs);
    acceptTrash();
    action(w,"asset.trash")->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(),1,waitMs);
    action(w,"library.show_trash")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 1 && c->model->row(0).trashed,waitMs);
    chooseRow(c,0);
    QTRY_VERIFY_WITH_TIMEOUT(panel->parentWidget()->findChild<QWidget*>("previewModes")->isVisible(),waitMs);
    panel->parentWidget()->findChild<QToolButton*>("mode3D")->click();
    QTRY_VERIFY_WITH_TIMEOUT(view->scene() && up->isEnabled(),waitMs);
    items[4]->trigger();
    QCOMPARE(up->text(),"Up: -Y");
    QVERIFY(!items[6]->isEnabled() && !items[7]->isEnabled());
    QVERIFY(items.last()->text().contains("Restore"));
    w.close();
  }

  void modelFileChanges() {
    Frames frames;
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/model-files-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(modelFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    auto* c = w.findChild<Catalog*>();
    c->model->thumbnailRenderer = &frames;
    w.openLibrary(lib);
    auto* pane = c->inspector;
    auto* actions = w.findChild<FileActions*>();
    auto* panel = pane->preview->findChild<ModelPanel*>();
    auto* view = panel->view;
    view->useRenderer(&frames);
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 2, waitMs);
    chooseRow(c, c->model->row(0).title == "Fluted vase" ? 0 : 1);
    QTRY_VERIFY_WITH_TIMEOUT(panel->parentWidget()->findChild<QWidget*>("previewModes")->isVisible() && actions->reason(pane).isEmpty(), waitMs);
    pane->preview->findChild<QToolButton*>("mode3D")->click();
    QTRY_VERIFY_WITH_TIMEOUT(view->scene() && view->scene()->triangles() == 4224, waitMs);
    view->setFocus();
    QTRY_VERIFY_WITH_TIMEOUT(view->hasFocus(), waitMs);
    QTest::keyClick(view, Qt::Key_Plus);
    const auto zoom = view->camera().zoom;
    QVERIFY(zoom > 1);
    QFile replacement(dir.filePath("triangle.stl"));
    QVERIFY(replacement.open(QFile::WriteOnly));
    replacement.write("solid a\nfacet normal 0 0 1 outer loop vertex 0 0 0 vertex 11 0 0 vertex 0 22 0 "
                      "endloop endfacet\nendsolid a\n");
    replacement.close();
    pane->open(false);
    QTRY_VERIFY(pane->viewer);
    QPointer<Inspector> full = pane->viewer->findChild<Inspector*>();
    auto* other = full->preview->findChild<ModelView*>();
    QTRY_VERIFY_WITH_TIMEOUT(other->scene() && full->files->currentItem(), waitMs);
    const auto first = other->scene();
    actions->start("add", full, {}, {dir.filePath("triangle.stl")});
    QTRY_VERIFY_WITH_TIMEOUT(full && full->files->topLevelItemCount() == 23 && other->scene() &&
                             other->scene() != first && actions->reason(full).isEmpty(), 60000);
    QCOMPARE(other->camera().zoom, zoom);
    auto accept = [&] {
      QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("confirmFileChange"), waitMs);
      w.findChild<QPushButton*>("confirmFileChange")->click();
      QTRY_VERIFY(!w.findChild<QDialog*>("fileConfirmation"));
    };
    actions->start("replace", full, {}, {replacement.fileName()});
    accept();
    QTRY_VERIFY_WITH_TIMEOUT(full && other->scene() && other->scene()->triangles() == 1, 60000);
    QCOMPARE(other->camera().zoom, 1.);
    QTRY_VERIFY_WITH_TIMEOUT(view->scene() && view->scene()->triangles() == 1, waitMs);
    actions->start("remove", full);
    accept();
    QTRY_VERIFY_WITH_TIMEOUT(full && !other->scene() && full->files->currentItem() &&
                             full->files->currentItem()->text(0) == "cover.jpg", 60000);
    pane->viewer->close();
    w.close();
  }

  void modelPlyViews() { surfaceViews(false); }
  void modelObjViews() { surfaceViews(true); }
  void modelPlyAxis() { surfaceAxis(false); }
  void modelObjAxis() { surfaceAxis(true); }
  void modelThreeMfViews() { surfaceViews(false,true); }
  void modelThreeMfAxis() { surfaceAxis(false,true); }

 private:
  void surfaceViews(bool obj, bool threeMf = false) {
    SurfaceWindow p(obj,threeMf);
    const auto shots = qEnvironmentVariable(threeMf ? "AM_3MF_SHOTS" : obj ? "AM_OBJ_SHOTS" : "AM_PLY_SHOTS");
    QVERIFY2(p.open(!shots.isEmpty()),qPrintable(p.state()));
    QVERIFY2(p.select(0,threeMf ? "vessel.3mf" : obj ? "vessel.obj" : "vessel.ply"),qPrintable(p.state()));
    QSignalSpy drawn(p.view,&ModelView::rendered);
    p.panel->showModel->click();
    QTRY_VERIFY2_WITH_TIMEOUT(!drawn.isEmpty() && p.view->scene(),qPrintable(p.state()),90000);
    QCOMPARE(p.view->scene()->triangles(),4224u);
    auto* dims = p.panel->findChild<QLabel*>("modelDimensions");
    QVERIFY(dims->text().contains("mm"));
    QCOMPARE(dims->text().contains("(assumed)"),!threeMf);
    QCOMPARE(dims->toolTip().isEmpty(),threeMf);
    p.pane->open(false);
    QTRY_VERIFY2_WITH_TIMEOUT(p.pane->viewer && p.pane->viewer->isVisible(),qPrintable(p.state()),90000);
    auto* full = p.pane->viewer->findChild<ModelView*>();
    QTRY_VERIFY2_WITH_TIMEOUT(full && full->scene() == p.view->scene(),qPrintable(p.state()),90000);
    if (!shots.isEmpty()) {
      for (const auto* theme : {"light","dark"}) {
        QSignalSpy frame(full,&ModelView::rendered);
        action(p.window,qPrintable(QString("theme.") + theme))->trigger();
        full->fit();
        QTRY_VERIFY2_WITH_TIMEOUT(!frame.isEmpty(),qPrintable(p.state()),90000);
        QVERIFY(p.pane->viewer->grab().save(shots + (threeMf ? "/3mf-" : obj ? "/obj-" : "/ply-") + theme + ".png"));
      }
    }
    for (auto* button : p.pane->viewer->findChildren<QPushButton*>())
      if (button->text() == "Open in New Window") button->click();
    QTRY_VERIFY2_WITH_TIMEOUT(p.pane->separate && p.pane->separate->isVisible(),qPrintable(p.state()),90000);
    auto* separate = p.pane->separate->findChild<ModelView*>();
    QTRY_VERIFY2_WITH_TIMEOUT(separate && separate->scene() == full->scene(),qPrintable(p.state()),90000);
    p.pane->separate->close();
    p.pane->viewer->close();
  }

  void surfaceAxis(bool obj, bool threeMf = false) {
    SurfaceWindow p(obj,threeMf);
    QVERIFY2(p.open(),qPrintable(p.state()));
    QVERIFY2(p.select(0,threeMf ? "vessel.3mf" : obj ? "vessel.obj" : "vessel.ply"),qPrintable(p.state()));
    p.panel->showModel->click();
    auto* up = p.panel->actions->findChild<QToolButton*>("modelUp");
    QTRY_VERIFY2_WITH_TIMEOUT(up->isEnabled() && p.view->scene(),qPrintable(p.state()),90000);
    QCOMPARE(p.view->upAxis(),am::geometry::UpAxis::z);
    const auto items = p.panel->axisMenu->actions();
    items[1]->trigger();
    QCOMPARE(p.view->upAxis(),am::geometry::UpAxis::y);
    if (!storageWritable(p.lib)) {
      QVERIFY(!items[6]->isEnabled());
      return;
    }
    QTRY_VERIFY2_WITH_TIMEOUT(items[6]->isEnabled(),qPrintable(p.state()),90000);
    const auto mesh = p.view->scene();
    const auto id = p.catalog->selectedAsset().toStdString();
    items[6]->trigger();
    QTRY_VERIFY2_WITH_TIMEOUT(p.view->scene() && p.view->scene() != mesh && items[6]->isEnabled(),
                              qPrintable(p.state()),90000);
    auto session = app::CatalogSession::open(p.lib.toStdU16String());
    QVERIFY(session);
    auto sources = session->model_sources(id);
    QVERIFY(sources && sources->files.size() == 1);
    QVERIFY(sources->files.front().axis.saved == "y");
    QCOMPARE(p.view->upAxis(),am::geometry::UpAxis::y);
  }

 private slots:
  void modelThreeMfChoice() {
    SurfaceWindow p(false,true);
    QVERIFY2(p.open(),qPrintable(p.state()));
    auto* list = p.catalog->model;
    QTRY_VERIFY2_WITH_TIMEOUT(list->cover(0) && list->cover(0)->isModel() &&
                              list->cover(1) && list->cover(1)->isModel(),qPrintable(p.state()),120000);
    QVERIFY2(p.select(1,"plate.obj"),qPrintable(p.state()));
    auto* dims = p.panel->findChild<QLabel*>("modelDimensions");
    p.panel->showModel->click();
    QTRY_VERIFY2_WITH_TIMEOUT(p.view->scene() && dims->text().contains("(assumed)"),qPrintable(p.state()),120000);
    const auto hint = dims->toolTip();
    QVERIFY(!hint.isEmpty());
    p.panel->step(-1);
    QTRY_VERIFY2_WITH_TIMEOUT(p.view->scene() && p.view->scene()->units_known,qPrintable(p.state()),120000);
    QCOMPARE(p.view->scene()->bounds.extent(1),20.);
    QVERIFY(dims->text().contains(QLocale().toString(20.,'f',1)));
    QVERIFY(!dims->text().contains("assumed") && dims->toolTip().isEmpty());
    p.panel->step(1);
    QTRY_VERIFY2_WITH_TIMEOUT(p.view->scene() && dims->text().contains("(assumed)"),qPrintable(p.state()),120000);
    QCOMPARE(dims->toolTip(),hint);
  }

  void modelThreeMfErrors() {
    SurfaceWindow p(false,true);
    QVERIFY2(p.open(),qPrintable(p.state()));
    auto* list = p.catalog->model;
    const QStringList names{"broken.3MF","empty.gcode.3mf","extension.3mf"};
    const QStringList messages{"The 3MF file is incomplete or invalid.","This 3MF file contains no model to display.",
                               "This 3MF file requires an unsupported extension."};
    for (int row=2; row<5; ++row) {
      const auto& expected = messages[row-2];
      const auto state = [&] {
        return p.state() + " expected=" + expected + " cover=" +
            (list->cover(row) ? list->cover(row)->reason : QString("pending"));
      };
      QVERIFY2(p.select(row,names[row-2]),qPrintable(state()));
      p.panel->showModel->click();
      QTRY_VERIFY2_WITH_TIMEOUT(p.status->isVisible() && p.status->text().contains(expected) &&
                                list->cover(row) && list->cover(row)->reason.contains(expected),
                                qPrintable(state()),120000);
      QVERIFY(!p.view->scene());
    }
  }

  void modelPlyChoice() {
    SurfaceWindow p;
    QVERIFY2(p.open(),qPrintable(p.state()));
    auto* list = p.catalog->model;
    QTRY_VERIFY2_WITH_TIMEOUT(list->cover(0) && list->cover(0)->isModel() &&
                              list->cover(1) && list->cover(1)->isModel() &&
                              list->cover(2) && list->cover(2)->reason.contains("no surface"),
                              qPrintable(p.state()),90000);
    // The PLY is first and largest but damaged. The two STLs have different sizes.
    QVERIFY2(p.select(1,"plate.stl"),qPrintable(p.state()));
    p.panel->showModel->click();
    QTRY_VERIFY2_WITH_TIMEOUT(p.view->scene() && p.view->scene()->triangles() == 1,qPrintable(p.state()),60000);
    p.panel->step(-1);
    QTRY_VERIFY2_WITH_TIMEOUT(p.status->isVisible() && p.status->text().contains("PLY"),qPrintable(p.state()),60000);
    QVERIFY2(p.select(2,"cloud.PLY"),qPrintable(p.state()));
    p.panel->showModel->click();
    QTRY_VERIFY2_WITH_TIMEOUT(p.status->isVisible() && p.status->text().contains("no surface"),
                              qPrintable(p.state()),60000);
    QVERIFY(!p.view->scene());
  }

  void modelObjChoice() {
    SurfaceWindow p(true);
    const bool real = !qEnvironmentVariableIsEmpty("AM_OBJ_SHOTS");
    QVERIFY2(p.open(real),qPrintable(p.state()));
    auto* list = p.catalog->model;
    QTRY_VERIFY2_WITH_TIMEOUT(list->cover(0) && list->cover(0)->isModel() &&
                              list->cover(1) && list->cover(1)->isModel() &&
                              list->cover(2) && list->cover(2)->reason.contains("curved surfaces"),
                              qPrintable(p.state()),120000);
    // The damaged OBJ precedes and outweighs the valid PLY.
    QVERIFY2(p.select(1,"plate.ply"),qPrintable(p.state()));
    p.panel->showModel->click();
    QTRY_VERIFY2_WITH_TIMEOUT(p.view->scene() && p.view->scene()->triangles() == 1,qPrintable(p.state()),90000);
    p.panel->step(-1);
    QTRY_VERIFY2_WITH_TIMEOUT(p.status->isVisible() && p.status->text().contains("OBJ"),qPrintable(p.state()),90000);
    QVERIFY2(p.select(2,"curve.OBJ"),qPrintable(p.state()));
    p.panel->showModel->click();
    QTRY_VERIFY2_WITH_TIMEOUT(p.status->isVisible() && p.status->text().contains("curved surfaces"),
                              qPrintable(p.state()),90000);
    QVERIFY(!p.view->scene());

    QVERIFY2(p.select(3,"plate.stl"),qPrintable(p.state()));
    QImage first;
    for (const auto* name : {"plate.stl","plate.ply","plate.obj"}) {
      QSignalSpy drawn(p.view,&ModelView::rendered);
      if (first.isNull()) p.panel->showModel->click();
      else p.panel->step(-1);
      QTRY_VERIFY2_WITH_TIMEOUT(!drawn.isEmpty() && p.view->scene() && p.panel->models->currentText() == name,
                                qPrintable(p.state()),90000);
      QCOMPARE(p.view->scene()->triangles(),1u);
      QCOMPARE(p.view->scene()->bounds.extent(0),1.);
      QCOMPARE(p.view->scene()->bounds.extent(1),1.);
      QCOMPARE(p.view->scene()->bounds.extent(2),0.);
      const auto frame = p.view->grab().toImage();
      QVERIFY(!frame.isNull());
      if (first.isNull()) first = frame;
      else if (real) QCOMPARE(frame,first);
    }
  }

  // Opt-in Windows/OpenGL tour, one process per theme and scale.
  void viewerScreens() {
    const auto folder = qEnvironmentVariable("AM_VIEWING_SHOTS");
    QVERIFY(!folder.isEmpty());
    if (qEnvironmentVariableIsSet("AM_LARGE_FONT")) {
      auto font = QApplication::font();
      font.setPointSize(15);
      QApplication::setFont(font);
    }
    QTemporaryDir dir(folder + "/screens-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(dir.isValid() && modelFixture(lib,qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow win(startup(dir.path()));
    win.resize(1280,900);
    win.show();
    QTRY_VERIFY2_WITH_TIMEOUT(win.ready(),"Window not ready",waitMs);
    action(win,folder.contains("dark") ? "theme.dark" : "theme.light")->trigger();
    win.openLibrary(lib);
    auto* c = win.findChild<Catalog*>();
    auto* pane = c->inspector;
    auto* panel = pane->preview->findChild<ModelPanel*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(),2,waitMs);
    QSignalSpy images(pane,&Inspector::imageReady);
    chooseRow(c,c->model->row(0).title=="Fluted vase" ? 0 : 1);
    QTRY_VERIFY2_WITH_TIMEOUT(!images.isEmpty() && images.last().first().toBool(),
                              qPrintable(pane->heading->text()),waitMs);
    auto* dock = win.findChild<QDockWidget*>("preview");
    auto shot = [&](QWidget* host,QString name) {
      QApplication::processEvents();
      qInfo() << name << host->size() << host->devicePixelRatioF() << dock->width() << host->windowTitle();
      QVERIFY(host->grab().save(folder+"/"+name+".png"));
    };
    for (bool narrow : {false,true}) {
      const auto prefix = narrow ? QString("minimum-") : QString("normal-");
      if (narrow) {
        win.resize(880,560);
        win.resizeDocks({dock},{181},Qt::Horizontal);
      }
      for (bool model : {false,true}) {
        const auto mode = prefix + (model ? "3d-" : "2d-");
        if (model) {
          QSignalSpy rendered(panel->view,&ModelView::rendered);
          QTest::mouseClick(panel->parentWidget()->findChild<QToolButton*>("mode3D"),Qt::LeftButton);
          QTRY_VERIFY2_WITH_TIMEOUT(!rendered.isEmpty(),qPrintable(panel->findChild<QLabel*>("modelStatus")->text()),waitMs);
        }
        shot(&win,mode+"catalog");
        for (bool external : {false,true}) {
          pane->open(external);
          auto host = external ? pane->separate : pane->viewer;
          QVERIFY(host);
          if (narrow && external) host->resize(1,1);
          auto* browser = host->findChild<Inspector*>();
          if (model) {
            auto* view = host->findChild<ModelView*>();
            QSignalSpy ready(view,&ModelView::rendered);
            view->fit();
            QTRY_VERIFY2_WITH_TIMEOUT(!ready.isEmpty(),qPrintable(browser->heading->text()),waitMs);
          }
          // A transferred image can paint before the automatic cover and
          // the wrapped header have settled in the new window.
          auto* header = host->findChild<QWidget*>("previewHeader");
          auto* actionButton = host->findChild<QPushButton*>("setCover");
          const auto readyForShot = [&] {
            return browser->files->currentItem() && !browser->files->property("markedCover").toString().isEmpty() &&
                   header->height() >= header->sizeHint().height() &&
                   (model || actionButton->height() >= actionButton->sizeHint().height());
          };
          QTRY_VERIFY2_WITH_TIMEOUT(readyForShot(),qPrintable(mode + QString(" cover %1 header %2/%3 button %4/%5")
              .arg(browser->files->property("markedCover").toString()).arg(header->height()).arg(header->sizeHint().height())
              .arg(actionButton->height()).arg(actionButton->sizeHint().height())),waitMs);
          shot(host,mode+(external ? "separate" : "viewer"));
          host->close();
          QTRY_VERIFY2_WITH_TIMEOUT(!host,qPrintable(mode),waitMs);
        }
        if (model) {
          images.clear();
          QTest::mouseClick(panel->parentWidget()->findChild<QToolButton*>("mode2D"),Qt::LeftButton);
          QTRY_VERIFY2_WITH_TIMEOUT(!images.isEmpty(),qPrintable(pane->heading->text()),waitMs);
        }
      }
    }
  }

  void modelPreview() {
    Frames frames;
    const auto shots = qEnvironmentVariable("AM_MODEL_SHOTS");
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/model-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(modelFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow win(startup(dir.path()));
    win.resize(1280, 880);
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    auto* catalog = win.findChild<Catalog*>();
    auto* inspector = catalog->inspector;
    auto* preview = inspector->preview;
    auto* panel = preview->findChild<ModelPanel*>();
    auto* files = inspector->files;
    auto* view = panel->view;
    if (shots.isEmpty()) {
      catalog->model->thumbnailRenderer = &frames;
      view->useRenderer(&frames);
    }
    const auto hwnd = win.winId();
    const auto surface = win.windowHandle()->surfaceType();
    win.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 2, waitMs);
    int vase = catalog->model->row(0).title == "Fluted vase" ? 0 : 1;
    QSignalSpy image(inspector, &Inspector::imageReady), rendered(view, &ModelView::rendered);
    chooseRow(catalog, vase);
    QTRY_VERIFY_WITH_TIMEOUT(!image.isEmpty() && image.last().at(0).toBool(), waitMs);
    QCOMPARE(files->topLevelItemCount(), 22);
    QCOMPARE(panel->models->count(), 20);
    QVERIFY(!view->scene());
    QVERIFY(panel->parentWidget()->findChild<QWidget*>("previewModes")->isVisible());
    QVERIFY(!panel->showModel->isVisible());
    auto* two = preview->findChild<QToolButton*>("mode2D");
    auto* three = preview->findChild<QToolButton*>("mode3D");
    files->sortByColumn(0, Qt::DescendingOrder);
    three->click();
    QTRY_VERIFY_WITH_TIMEOUT(!rendered.isEmpty(), waitMs);
    QCOMPARE(win.winId(), hwnd);
    QCOMPARE(win.windowHandle()->surfaceType(), surface);
    QVERIFY(!view->hasFocus());
    auto mesh = view->scene();
    QVERIFY(mesh);
    QCOMPARE(mesh->triangles(), 4224u);
    QCOMPARE(panel->models->currentText(), "fluted_vase.stl");
    auto* dims = panel->findChild<QLabel*>("modelDimensions");
    QVERIFY(dims->text().contains("mm (assumed)"));
    QVERIFY(dims->text().contains(QLocale().toString(4224)));
    QCOMPARE(dims->toolTip(), "This file does not specify units. Millimeters are assumed.");
    QVERIFY(!preview->findChild<QPushButton*>("setCover")->isVisible());
    QVERIFY(!panel->findChild<QProgressBar*>()->isVisible());
    if (!shots.isEmpty()) {
      inspector->open(false);
      auto* full = inspector->viewer->findChild<ModelView*>();
      for (auto theme : {"light", "dark"}) {
        QSignalSpy ready(full, &ModelView::rendered);
        action(win, qPrintable(QString("theme.") + theme))->trigger();
        full->fit();
        QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty(), waitMs);
        QVERIFY(inspector->viewer->grab().save(shots + "/viewer-" + theme + ".png"));
      }
      inspector->viewer->close();
      for (auto theme : {"light", "dark"}) {
        rendered.clear();
        action(win, qPrintable(QString("theme.") + theme))->trigger();
        view->fit();
        QTRY_VERIFY_WITH_TIMEOUT(!rendered.isEmpty(), waitMs);
        QVERIFY(win.grab().save(shots + "/preview-" + theme + ".png"));
      }
      return;
    }
    // Labels created under one theme follow the next one.
    for (auto theme : {"theme.dark", "theme.light"}) {
      action(win, theme)->trigger();
      QCOMPARE(isDark(), QByteArray(theme) == "theme.dark");
      // Qt posts the new palette to existing widgets.
      QTRY_COMPARE_WITH_TIMEOUT(view->palette().color(QPalette::Base), qApp->palette().color(QPalette::Base), waitMs);
      int badges = 0, names = 0;
      for (auto* label : win.findChildren<QLabel*>()) {
        if (label->text().startsWith("<span style='background:")) {
          ++badges;
          QVERIFY(label->text().contains(qApp->palette().color(QPalette::AlternateBase).name()));
        } else if (label->text() == "Revision") {
          ++names;
          QCOMPARE(label->palette().color(label->foregroundRole()), qApp->palette().color(QPalette::PlaceholderText));
        }
      }
      QCOMPARE(badges, 1);
      QCOMPARE(names, 1);
    }
    view->setFocus();
    QTRY_VERIFY_WITH_TIMEOUT(view->hasFocus(), waitMs);
    QTest::keyClick(view, Qt::Key_Right);
    QTest::keyClick(view, Qt::Key_Plus);
    const auto camera = view->camera();
    QVERIFY(camera.zoom > 1);
    QCOMPARE(panel->models->currentIndex(), 0);
    two->click();
    QTRY_VERIFY_WITH_TIMEOUT(preview->findChild<QWidget*>("imageCanvas")->isVisible(), waitMs);
    three->click();
    QCOMPARE(view->scene().get(), mesh.get());
    QCOMPARE(view->camera().zoom, camera.zoom);
    auto* dock = win.findChild<QDockWidget*>("preview");
    dock->setFloating(true);
    QVERIFY(dock->isFloating());
    dock->setFloating(false);
    dock->close();
    dock->show();
    QCOMPARE(view->scene().get(), mesh.get());
    QCOMPARE(win.winId(), hwnd);
    QTest::mouseDClick(view, Qt::LeftButton);
    QVERIFY(inspector->viewer);
    auto* browser = inspector->viewer->findChild<Inspector*>();
    auto* full = browser->preview->findChild<ModelView*>();
    QCOMPARE(full->scene().get(), mesh.get());
    QCOMPARE(full->camera().azimuth, camera.azimuth);
    QVERIFY(!full->hasFocus());
    full->setFocus();
    QTRY_VERIFY_WITH_TIMEOUT(full->hasFocus(), waitMs);
    QTest::keyClick(full, Qt::Key_Left);
    QVERIFY(full->camera().azimuth != view->camera().azimuth);
    auto* other = browser->preview->findChild<ModelPanel*>();
    other->models->setFocus();
    QTest::keyClick(other->models, Qt::Key_Right);
    QCOMPARE(other->models->currentIndex(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(full->scene() && full->scene()->triangles() == 1, waitMs);
    QVERIFY(!full->hasFocus());
    QCOMPARE(full->camera().zoom, 1.);
    for (auto* button : inspector->viewer->findChildren<QPushButton*>())
      if (button->text() == "Open in New Window") button->click();
    QVERIFY(inspector->separate);
    auto* separate = inspector->separate->findChild<ModelView*>();
    QCOMPARE(separate->scene().get(), full->scene().get());
    inspector->separate->close();
    inspector->viewer->close();
    QTRY_VERIFY_WITH_TIMEOUT(!inspector->viewer, waitMs);
    panel->step(1);
    QTRY_VERIFY_WITH_TIMEOUT(view->scene() && view->scene()->triangles() == 1, waitMs);
    const auto second = view->scene();
    image.clear();
    two->click();
    QTRY_VERIFY_WITH_TIMEOUT(!image.isEmpty() && image.last().at(0).toBool(), waitMs);
    QTest::mouseDClick(preview->findChild<QWidget*>("imageCanvas"), Qt::LeftButton);
    QVERIFY(inspector->viewer);
    inspector->viewer->findChild<QToolButton*>("mode3D")->click();
    QCOMPARE(inspector->viewer->findChild<ModelView*>()->scene().get(), second.get());
    inspector->viewer->close();
    three->click();
    QCOMPARE(view->scene().get(), second.get());
    auto entered = std::make_shared<QSemaphore>();
    auto release = std::make_shared<QSemaphore>();
    const auto unblock = qScopeGuard([release] { release->release(50); });
    inspector->beforeRead = [entered, release] {
      entered->release();
      release->tryAcquire(1, waitMs);
    };
    auto* cancel = panel->findChild<QPushButton*>("cancelModel");
    panel->step(1);
    QTRY_VERIFY_WITH_TIMEOUT(entered->available() && cancel->isVisible(), waitMs);
    cancel->click();
    QVERIFY(!cancel->isVisible());
    QVERIFY(!view->scene());
    panel->step(1);
    QTRY_VERIFY_WITH_TIMEOUT(entered->available() == 2, waitMs);
    dock->close();
    auto* message = panel->findChild<QLabel*>("modelStatus");
    QTRY_VERIFY_WITH_TIMEOUT(!message->isHidden() && message->text().contains("cancelled"), waitMs);
    dock->show();
    inspector->beforeRead = {};
    for (int i=0; i<20; ++i) {
      panel->models->setCurrentIndex(i);
      panel->step(0);
    }
    release->release(2);
    QTRY_VERIFY_WITH_TIMEOUT(view->scene() && view->scene()->triangles() == 1, waitMs);
    QCOMPARE(panel->models->currentText(), "base_20.stl");
    QCOMPARE(panel->models->accessibleDescription(), "20 of 20");
    QVERIFY(dims->text().contains("1 triangle"));
    QVERIFY(!panel->findChild<QToolButton*>("nextModel")->isEnabled());
    chooseRow(catalog, 1-vase);
    QTRY_VERIFY_WITH_TIMEOUT(panel->showModel->isVisible(), waitMs);
    QVERIFY(!panel->parentWidget()->findChild<QWidget*>("previewModes")->isVisible());
    QVERIFY(!view->scene());
    panel->showModel->click();
    QTRY_VERIFY_WITH_TIMEOUT(view->scene(), waitMs);
    panel->step(1);
    QTRY_VERIFY_WITH_TIMEOUT(message->isVisible(), waitMs);
    QCOMPARE(message->text(),"The model file is empty, incomplete or invalid.");
    QVERIFY(!message->text().contains(".zip"));
    inspector->reset();
    QVERIFY(!view->scene());
  }
#else
  void modelDisabled() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/no-model-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(modelFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow win(startup(dir.path()));
    win.show();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    auto* catalog = win.findChild<Catalog*>();
    win.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 2, waitMs);
    chooseRow(catalog, catalog->model->row(0).title == "Spare part" ? 0 : 1);
    auto* inspector = catalog->inspector;
    QTRY_COMPARE_WITH_TIMEOUT(inspector->files->topLevelItemCount(), 2, waitMs);
    inspector->files->setCurrentItem(inspector->files->topLevelItem(0));
    QCOMPARE(inspector->preview->findChild<QLabel*>("previewReason")->text(),
             "No built-in viewer for this file type.");
    QVERIFY(!inspector->preview->findChild<QWidget*>("modelPanel"));
  }
#endif
  void viewerText() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/reader-XXXXXX");
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("library");
    QVERIFY(dir.isValid() && !textFixture(options.initialLibrary,qEnvironmentVariable("AM_VIEWER_IMAGES"),false,true).isEmpty());
    MainWindow win(options);
    win.show();
    auto* c = win.findChild<Catalog*>();
    auto* pane = c->inspector;
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(),2,waitMs);
    chooseRow(c,c->model->row(0).title == "Instructions" ? 0 : 1);
    auto* reader = pane->preview->findChild<QPlainTextEdit*>("textReader");
    auto* reason = pane->preview->findChild<QLabel*>("previewReason");
    auto* list = pane->preview->findChild<QComboBox*>("texts");
    auto* open = pane->preview->findChild<QPushButton*>("previewOpen");
    QTRY_COMPARE_WITH_TIMEOUT(reader->toPlainText(),"First line",waitMs);
    QCOMPARE(list->accessibleDescription(),"1 of 8");
    QCOMPARE(list->currentText(),"README");
    list->setFocus();
    QTest::keyClick(list,Qt::Key_Right);
    QTRY_COMPARE_WITH_TIMEOUT(reader->toPlainText(),"A",waitMs);
    QTest::keyClick(list,Qt::Key_Right);
    QTRY_COMPARE_WITH_TIMEOUT(reader->toPlainText(),QStringLiteral("привет"),waitMs);
    QTest::keyClick(list,Qt::Key_Left);
    QTRY_COMPARE_WITH_TIMEOUT(reader->toPlainText(),"A",waitMs);
    auto select = [&](QString name) {
      auto* item = pane->files->findItems(name,Qt::MatchExactly).value(0);
      QVERIFY(item && item->data(0,Qt::AccessibleDescriptionRole).toString().isEmpty());
      pane->files->setCurrentItem(item);
    };
    select("empty.txt");
    QTRY_COMPARE_WITH_TIMEOUT(reason->text(),"This file is empty.",waitMs);
    QVERIFY(!open->isVisible());
    for (const auto* name : {"binary.txt","broken.txt"}) {
      select(name);
      QTRY_VERIFY2_WITH_TIMEOUT(open->isVisible(),qPrintable(list->currentText()+" "+reason->text()),waitMs);
      QVERIFY(reason->text().contains("encoding") && !reader->isVisible());
    }
    select("damaged.txt");
    QTRY_VERIFY2_WITH_TIMEOUT(!reason->text().isEmpty(),qPrintable(list->currentText()),waitMs);
    QVERIFY(!reader->isVisible() && !open->isVisible() && !reason->text().contains("encoding"));
    select("large.txt");
    QTRY_COMPARE_WITH_TIMEOUT(reason->text(),"Showing only the beginning of the file.",waitMs);
    reader->setFocus();
    QTest::keyClick(reader,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClick(reader,Qt::Key_C,Qt::ControlModifier);
    const auto copied = QApplication::clipboard()->text();
    QCOMPARE(copied.size(),1048575);
    QVERIFY(copied == QString(1048575,'a'));
    select("README");
    QTRY_COMPARE_WITH_TIMEOUT(reader->toPlainText(),"First line",waitMs);
    auto* jobs = win.findChild<JobCenter*>();
    QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork(),qPrintable(jobs->activity()),waitMs);
  }

  void viewerMarks() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/marks-XXXXXX");
    auto options = startup(dir.path());
    options.initialLibrary = dir.filePath("library");
    QVERIFY(dir.isValid() && !textFixture(options.initialLibrary,qEnvironmentVariable("AM_VIEWER_IMAGES")).isEmpty());
    QString opened;
    options.programHooks.system = [&](const QString& path) { opened = QFileInfo(path).fileName(); return true; };
    const auto shots = qEnvironmentVariable("AM_TEXT_SHOTS");
    if (qEnvironmentVariableIsSet("AM_LARGE_FONT")) {
      auto font = QApplication::font();
      font.setPointSize(15);
      QApplication::setFont(font);
    }
    MainWindow win(options);
    win.resize(1280,900);
    win.show();
    auto* c = win.findChild<Catalog*>();
    auto* pane = c->inspector;
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(),2,waitMs);
    action(win,shots.contains("dark") ? "theme.dark" : "theme.light")->trigger();
    chooseRow(c,c->model->row(0).title == "Workshop helmet" ? 0 : 1);
    auto* dock = win.findChild<QDockWidget*>("preview");
    auto* files = pane->files;
    auto* reason = pane->preview->findChild<QLabel*>("previewReason");
    auto* mode = pane->preview->findChild<QToolButton*>("modeText");
    auto* image = pane->preview->findChild<QToolButton*>("mode2D");
    auto* model = pane->preview->findChild<QToolButton*>("mode3D");
    auto* open = pane->preview->findChild<QPushButton*>("previewOpen");
    auto item = [&](QString name) { return files->findItems(name,Qt::MatchExactly).value(0); };
    auto shot = [&](QWidget* host,QString name) {
      if (shots.isEmpty()) return;
      QApplication::processEvents();
      qInfo() << name << host->devicePixelRatioF() << dock->width() << mode->parentWidget()->sizeHint();
      QVERIFY(host->grab().save(shots+"/"+name+".png"));
    };
    QTRY_VERIFY2_WITH_TIMEOUT(image->isChecked(),qPrintable(pane->heading->text()+" "+reason->text()),waitMs);
    QVERIFY(mode->isVisible() && !mode->accessibleName().isEmpty());
    QVERIFY(item("helmet.lys"));
    QVERIFY(item("helmet.lys")->data(0,Qt::AccessibleDescriptionRole).toString().isEmpty());
    QVERIFY(!item("helmet.lys")->toolTip(0).contains("No built-in viewer"));
    files->setCurrentItem(item("helmet.lys"));
    QTRY_VERIFY2_WITH_TIMEOUT(open->isVisible() && reason->text()=="No picture is saved in this project.",
                              qPrintable(reason->text()),waitMs);
    for (auto name : {"assembly.pdf","demo.mp4"}) {
      QVERIFY(item(name));
      const auto hint = item(name)->data(0,Qt::AccessibleDescriptionRole).toString();
      QCOMPARE(hint,"No built-in viewer. Double-click to open it in another application.");
      QVERIFY(item(name)->toolTip(0).contains(hint));
    }
    QVERIFY(item("example.url")->toolTip(0).contains("safely"));
    files->setCurrentItem(item("broken.jpg"));
    QTRY_COMPARE_WITH_TIMEOUT(reason->text(),"Cannot decode the image",waitMs);
    QVERIFY(image->isChecked() && !open->isVisible());
    QVERIFY(item("broken.jpg")->data(0,Qt::AccessibleDescriptionRole).toString().isEmpty());
    files->setCurrentItem(item("front.jpg"));
    auto* reader = pane->preview->findChild<QPlainTextEdit*>("textReader");
    QTest::mouseClick(mode,Qt::LeftButton);
    QTRY_VERIFY2_WITH_TIMEOUT(reader->toPlainText().startsWith("Workshop helmet"),qPrintable(reason->text()),waitMs);
    shot(&win,"text");
    files->setCurrentItem(item("LICENSE.MD"));
    auto check = [&](Inspector* current, QString name) {
      auto* edit = current->preview->findChild<QPlainTextEdit*>("textReader");
      auto* list = current->preview->findChild<QComboBox*>("texts");
      const auto raw = QStringLiteral("# License\n<b>plain</b> [link](https://example.invalid/)");
      QTRY_COMPARE_WITH_TIMEOUT(edit->toPlainText(),raw,waitMs);
      QVERIFY(edit->isReadOnly() && !edit->accessibleName().isEmpty());
      QCOMPARE(list->accessibleDescription(),"2 of 2");
      edit->window()->activateWindow();
      edit->setFocus();
      QTRY_VERIFY2_WITH_TIMEOUT(edit->hasFocus(),qPrintable(name+" "+list->currentText()),waitMs);
      QTest::keyClick(edit,Qt::Key_Left);
      QTest::keyClick(edit,Qt::Key_Right,Qt::ShiftModifier);
      QCOMPARE(edit->textCursor().selectedText(),"#");
      QTest::keyClick(edit,Qt::Key_A,Qt::ControlModifier);
      QTest::keyClick(edit,Qt::Key_C,Qt::ControlModifier);
      QCOMPARE(QApplication::clipboard()->text(),raw);
      QCOMPARE(list->currentText(),"LICENSE.MD");
      QTest::keyClick(edit,Qt::Key_Right);
      QTest::keyClick(edit,Qt::Key_Right);
      QCOMPARE(list->currentText(),"LICENSE.MD");
      shot(current == pane ? static_cast<QWidget*>(&win) : edit->window(),name);
    };
    check(pane,"markdown");
    for (bool separate : {false,true}) {
      pane->open(separate);
      auto host = separate ? pane->separate : pane->viewer;
      QVERIFY(host);
      auto* current = host->findChild<Inspector*>();
      check(current,separate ? "separate" : "full");
      QTest::keyClick(current->preview->findChild<QPlainTextEdit*>("textReader"),Qt::Key_Escape);
      QTRY_VERIFY2_WITH_TIMEOUT(!host,"Viewer did not close",waitMs);
    }
    win.resizeDocks({dock},{181},Qt::Horizontal);
    auto* header = mode->parentWidget()->parentWidget();
    QTRY_VERIFY2_WITH_TIMEOUT(mode->visibleRegion().boundingRect().width() >= mode->sizeHint().width(),
                              qPrintable(QString("button %1, header %2").arg(mode->width()).arg(header->width())),waitMs);
    shot(&win,"narrow");
    files->setCurrentItem(item("assembly.pdf"));
    QVERIFY(!mode->isChecked() && !model->isChecked() && !image->isChecked());
    QVERIFY(!reader->isVisible() && open->isVisible());
    shot(&win,"external");
    QTest::mouseClick(mode,Qt::LeftButton);
    QCOMPARE(files->currentItem(),item("LICENSE.MD"));
    QSignalSpy loaded(pane,&Inspector::imageReady);
    QTest::mouseClick(image,Qt::LeftButton);
    QTRY_VERIFY2_WITH_TIMEOUT(!loaded.isEmpty() && loaded.last().at(0).toBool(),
                              qPrintable(files->currentItem()->text(0)+" "+reason->text()),waitMs);
    QCOMPARE(files->currentItem(),item("front.jpg"));
    auto* cover = pane->preview->findChild<QPushButton*>("setCover");
    QTRY_VERIFY2_WITH_TIMEOUT(cover->isVisible() && header->height() >= header->sizeHint().height() &&
                              !cover->geometry().intersects(mode->parentWidget()->geometry()),
                              qPrintable(QString("header %1x%2").arg(header->width()).arg(header->height())),waitMs);
    shot(&win,"image");
#ifdef AM_WITH_RENDER3D
    QTest::mouseClick(model,Qt::LeftButton);
    QCOMPARE(files->currentItem(),item("helmet.stl"));
    QVERIFY(model->isChecked());
    auto* panel = pane->preview->findChild<ModelPanel*>();
    QTRY_VERIFY2_WITH_TIMEOUT(panel->view->scene(),qPrintable(panel->findChild<QLabel*>("modelStatus")->text()),waitMs);
    shot(&win,"model");
#endif
    if (shots.isEmpty()) {
      files->setCurrentItem(item("assembly.pdf"));
      QTRY_VERIFY2_WITH_TIMEOUT(open->isEnabled(),qPrintable(open->toolTip()),waitMs);
      QTest::mouseClick(open,Qt::LeftButton);
      QTRY_COMPARE_WITH_TIMEOUT(opened,"assembly.pdf",waitMs);
      auto* video = item("demo.mp4");
      files->scrollToItem(video);
      QTRY_VERIFY2_WITH_TIMEOUT(files->viewport()->rect().contains(files->visualItemRect(video).center()),
                                qPrintable(files->currentItem()->text(0)),waitMs);
      const auto point = files->visualItemRect(video).center();
      QTest::mouseClick(files->viewport(),Qt::LeftButton,{},point);
      QTest::mouseDClick(files->viewport(),Qt::LeftButton,{},point);
      QTRY_COMPARE_WITH_TIMEOUT(opened,"demo.mp4",waitMs);
    }
    auto* jobs = win.findChild<JobCenter*>();
    QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork(),qPrintable(jobs->activity()),waitMs);
  }

  void viewerTextLibraries() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/text-libs-XXXXXX");
    QVERIFY(dir.isValid());
    const auto first = dir.filePath("first"), other = dir.filePath("other");
    auto options = startup(dir.path());
    auto profile = readSettings(options.executableDir,options.configDir);
    for (const auto& path : {first,other}) {
      QVERIFY(!textFixture(path,qEnvironmentVariable("AM_VIEWER_IMAGES"),path == other).isEmpty());
      am::library::OpenOptions flags;
      flags.mode = am::library::Mode::read_only;
      auto lib = am::library::Library::open(path.toStdU16String(),flags);
      QVERIFY(lib && profile.libraries.connect(*lib));
    }
    QVERIFY(writeSettings(profile,File::libraries).isEmpty());
    options.initialLibrary = first;
    {
      MainWindow w(options);
      w.show();
      auto* c = w.findChild<Catalog*>();
      auto* pool = w.findChild<Connections*>();
      auto* edit = c->inspector->preview->findChild<QPlainTextEdit*>("textReader");
      QTRY_COMPARE_WITH_TIMEOUT(pool->available().refs.size(),2u,waitMs);
      QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(),2,waitMs);
      c->searchBar->scope->setCurrentIndex(1);
      QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(),4,waitMs);
      for (int i = 0; i < 4; ++i)
        if (c->model->row(i).title == "Instructions" &&
            c->model->row(i).library.toStdString() == profile.libraries.entries.back().library_id) chooseRow(c,i);
      QTRY_COMPARE_WITH_TIMEOUT(edit->toPlainText(),"Other library",waitMs);
      QVERIFY(c->foreignSelection());
      c->searchBar->scope->setCurrentIndex(0);
      QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(),2,waitMs);
      auto* trash = action(w,"library.show_trash");
      QTRY_VERIFY2_WITH_TIMEOUT(trash->isEnabled(),qPrintable(trash->toolTip()),waitMs);
      trash->trigger();
      QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(),1,waitMs);
      chooseRow(c,0);
      QTRY_COMPARE_WITH_TIMEOUT(edit->toPlainText(),"In Trash",waitMs);
      auto* jobs = w.findChild<JobCenter*>();
      QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork(),qPrintable(jobs->activity()),waitMs);
    }
    options.safe = true;
    options.configDir = dir.filePath("safe");
    MainWindow safe(options);
    safe.show();
    auto* c = safe.findChild<Catalog*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(),2,waitMs);
    chooseRow(c,c->model->row(0).title == "Workshop helmet" ? 0 : 1);
    auto* pane = c->inspector;
    QTRY_COMPARE_WITH_TIMEOUT(pane->files->topLevelItemCount(),10,waitMs);
    pane->files->setCurrentItem(pane->files->findItems("README.txt",Qt::MatchExactly).value(0));
    auto* edit = pane->preview->findChild<QPlainTextEdit*>("textReader");
    QTRY_VERIFY2_WITH_TIMEOUT(edit->toPlainText().contains("Workshop helmet"),qPrintable(pane->heading->text()),waitMs);
    auto* pdf = pane->files->findItems("assembly.pdf",Qt::MatchExactly).value(0);
    pane->files->setCurrentItem(pdf);
    QVERIFY(pdf && pdf->toolTip(0).contains("safe mode"));
    auto* open = pane->preview->findChild<QPushButton*>("previewOpen");
    QVERIFY(open->isVisible() && !open->isEnabled());
    auto* jobs = safe.findChild<JobCenter*>();
    QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork(),qPrintable(jobs->activity()),waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    auto* catalog = win.findChild<Catalog*>();
    auto* inspector = catalog->inspector;
    win.openLibrary(lib);
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 4, waitMs);
    const auto assets = snapshot(lib + "/assets");
    const auto index = read(lib + "/.am/index.sqlite");
    const QString raw = QStringLiteral("<b>деталь🔥\n\u202e.jpg");
    const QString shown = QStringLiteral("<b>деталь🔥U+000AU+202E.jpg");
    QSignalSpy ready(inspector, &Inspector::imageReady);
    catalog->selection->setCurrentIndex(catalog->model->index(0, 0), QItemSelectionModel::ClearAndSelect);
    QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty(), waitMs);
    const auto check = [&](Inspector* pane) {
      QVERIFY(pane);
      auto* files = pane->files;
      auto* pictures = pane->preview->findChild<QComboBox*>("pictures");
      auto* filter = files->parentWidget()->findChild<QComboBox*>("fileFilter");
      auto buttons = pictures->parentWidget()->findChildren<QToolButton*>();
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
      QTRY_COMPARE_WITH_TIMEOUT(pictures->count(), 3, waitMs);
      QList<QTreeWidgetItem*> images;
      QTreeWidgetItem* model = nullptr;
      for (int i = 0; i < files->topLevelItemCount(); ++i) {
        auto* item = files->topLevelItem(i);
        if (item->text(0).endsWith(".fbx")) model = item;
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
      filter->setCurrentIndex(filter->findData(1));
      files->setCurrentItem(model);
      QCOMPARE(pictures->currentIndex(), -1);
      QVERIFY(!pictures->isVisible());
      auto* back = pane->preview->findChild<QToolButton*>("mode2D");
      QVERIFY(back->isVisible() && !back->isChecked());
      QTest::mouseClick(back, Qt::LeftButton);
      QCOMPARE(filter->currentIndex(), 0);
      selected(1);
      QSignalSpy loaded(pane, &Inspector::imageReady);
      emit pictures->activated(0);
      selected(0);
      QTRY_VERIFY_WITH_TIMEOUT(!loaded.isEmpty(), waitMs);
      selected(0);
    };
    check(inspector);
    for (int n : {1, 2}) {
      auto* files = inspector->files;
      emit files->customContextMenuRequested(files->visualItemRect(files->currentItem()).center());
      auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      QVERIFY(popup && popup->actions().size() > n + 4);
      auto* copy = popup->actions()[n + 4];
      QCOMPARE(copy->text(), n == 1 ? "Copy Name" : "Copy Path");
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
    if (!storageWritable(lib)) {
      QTRY_COMPARE_WITH_TIMEOUT(inspector->coverHint(), "This library is read-only.", waitMs);
      QVERIFY(!inspector->canSetCover());
      return;
    }
    QTRY_VERIFY_WITH_TIMEOUT(inspector->canSetCover(), waitMs);
    inspector->setCurrentCover();
    auto coverShown = [&] {
      for (auto* label : win.findChild<QDockWidget*>("details")->findChildren<QLabel*>())
        if (label->text() == shown && label->textFormat() == Qt::PlainText) return true;
      return false;
    };
    QTRY_VERIFY(coverShown());
    action(win, "edit.discard")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!win.findChild<DraftQueue*>()->hasChanges(), waitMs);
  }

  void previewShapes() {
    QTemporaryDir dir(root + "/shapes-XXXXXX");
    QVERIFY(dir.isValid());
    const auto lib = dir.filePath("library");
    QVERIFY(previewShapesFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow w(startup(dir.path()));
    w.resize(1280, 800);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    auto* preview = w.findChild<QDockWidget*>("preview");
    auto* canvas = preview->findChild<QWidget*>("imageCanvas");
    auto geometry = [&] {
      return QList<QRect>{preview->geometry(), w.findChild<QDockWidget*>("files")->geometry(),
                          w.findChild<QDockWidget*>("details")->geometry()};
    };
    const auto panels = geometry();
    for (int n = 0; n < 4; ++n) {
      int row = 0;
      while (row < 4 && c->model->row(row).title != QString("Chair %1").arg(n)) ++row;
      QVERIFY(row < 4);
      QSignalSpy image(c->inspector, &Inspector::imageReady);
      chooseRow(c, row);
      if (n < 3) {
        QTRY_VERIFY_WITH_TIMEOUT(!image.isEmpty() && image.last().at(0).toBool(), waitMs);
        QVERIFY(qAbs(canvas->height() - canvas->width() * 3 / 4) <= 2);
        auto* files = c->inspector->files;
        QVERIFY(files->viewport()->height() >= 3 * files->fontMetrics().height());
        if (n == 0) {
          auto* details = w.findChild<QDockWidget*>("details");
          QTRY_VERIFY_WITH_TIMEOUT(details->findChild<QLabel*>("value-description"), waitMs);
          auto* description = details->findChild<QLabel*>("value-description");
          QVERIFY2(description->visibleRegion().boundingRect().height() >= description->fontMetrics().height(),
                   qPrintable(QString("Details %1, description at %2, visible %3").arg(details->height())
                   .arg(description->mapTo(details, QPoint()).y()).arg(description->visibleRegion().boundingRect().height())));
        }
      } else {
        QTRY_VERIFY_WITH_TIMEOUT(preview->findChild<QLabel*>("previewReason")->isVisible(), waitMs);
        QVERIFY(!preview->findChild<QWidget*>("previewImages")->isVisible());
      }
      QCOMPARE(geometry(), panels);
    }
    // Browsing alone must not turn the automatic layout into a custom one.
    QVERIFY(w.capture().automatic_docks);
  }

  void viewerPaging() {
    QTemporaryDir dir(qEnvironmentVariable("AM_VIEWER_ROOT") + "/paging-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(dir.isValid() && viewerFixture(lib,qEnvironmentVariable("AM_VIEWER_IMAGES")));
    MainWindow win(startup(dir.path()));
    win.show();
    auto* c = win.findChild<Catalog*>();
    auto* m = c->model;
    auto pages = std::make_shared<std::atomic_int>(0);
    auto gate = std::make_shared<QSemaphore>();
    auto state = [&] {
      return QString("rows %1 total %2 pages %3 busy %4 retry %5")
          .arg(m->rowCount()).arg(m->total()).arg(pages->load()).arg(m->busy()).arg(m->canRetryPage());
    };
    QTRY_VERIFY2_WITH_TIMEOUT(win.ready(),qPrintable(state()),waitMs);
    win.openLibrary(lib);
    QTRY_VERIFY2_WITH_TIMEOUT(m->rowCount()==4,qPrintable(state()),waitMs);
    c->setSort(AssetListModel::Title,Qt::AscendingOrder);
    QTRY_VERIFY2_WITH_TIMEOUT(m->rowCount()==4 && m->row(0).title=="Chair 0",qPrintable(state()),waitMs);
    QStringList expected;
    for (int i=0;i<4;++i) expected.append(m->row(i).identity());
    m->pageSize = 2;
    m->beforeRead = [pages,gate](QString kind,std::stop_token stop) {
      if (kind != "page") return;
      const int page = ++*pages;
      if (page == 2) throw std::runtime_error("Injected page failure");
      if (page == 3) {
        std::stop_callback unblock(stop,[gate]{ gate->release(); });
        if (!gate->tryAcquire(1,waitMs)) throw std::runtime_error("Retry gate timed out");
      }
    };
    c->reload();
    QTRY_VERIFY2_WITH_TIMEOUT(m->canRetryPage() && m->total()==4,qPrintable(state()),waitMs);
    QCOMPARE(m->rowCount(),2);
    QVERIFY(!m->more());
    c->cards->scrollToBottom();
    m->fetchBatch();
    m->fetch();
    chooseRow(c,1);
    c->inspector->open(false);
    auto* host = c->inspector->viewer.data();
    QVERIFY(host);
    auto* next = host->findChild<QToolButton*>("nextAsset");
    auto* previous = host->findChild<QToolButton*>("previousAsset");
    auto* pos = host->findChild<QLabel*>("assetPosition");
    QVERIFY(next && previous && pos && next->isEnabled());
    QCOMPARE(next->accessibleName(),"Next asset");
    QCOMPARE(previous->accessibleName(),"Previous asset");
    QCOMPARE(pos->text(),"2 of 4");
    win.activateWindow();
    host->setFocus();
    QTRY_VERIFY2_WITH_TIMEOUT(host->hasFocus(),qPrintable(state()),waitMs);
    QTest::keyClick(host,Qt::Key_Tab);
    QCOMPARE(QApplication::focusWidget(),host->findChild<QPushButton*>("backToCatalog"));
    QTest::keyClick(QApplication::focusWidget(),Qt::Key_Tab);
    QCOMPARE(QApplication::focusWidget(),previous);
    QTest::keyClick(previous,Qt::Key_Tab);
    QVERIFY(next->hasFocus());
    QCOMPARE(pages->load(),2);
    QTest::keyClick(next,Qt::Key_Space);
    QVERIFY(!next->isEnabled());
    QTest::keyClick(QApplication::focusWidget(),Qt::Key_Right);
    QCOMPARE(pos->text(),"2 of 4");
    gate->release();
    QTRY_VERIFY2_WITH_TIMEOUT(pos->text()=="3 of 4",qPrintable(state()+" "+pos->text()),waitMs);
    QCOMPARE(pages->load(),3);
    QVERIFY(!m->canRetryPage() && !m->more());
    QCOMPARE(m->rowCount(),4);
    for (int i=0;i<4;++i) QCOMPARE(m->row(i).identity(),expected[i]);
    QTest::mouseClick(next,Qt::LeftButton);
    QCOMPARE(pos->text(),"4 of 4");
    QVERIFY(!next->isEnabled());
    QTest::keyClick(QApplication::focusWidget(),Qt::Key_Right);
    QCOMPARE(pos->text(),"4 of 4");
    QTest::keyClick(QApplication::focusWidget(),Qt::Key_Left);
    QCOMPARE(pos->text(),"3 of 4");
    QTest::keyClick(QApplication::focusWidget(),Qt::Key_Escape);
    QTRY_VERIFY2_WITH_TIMEOUT(!c->inspector->viewer,qPrintable(state()),waitMs);
    c->selection->select(m->index(3,0),QItemSelectionModel::Select|QItemSelectionModel::Rows);
    c->inspector->open(true);
    auto* separate = c->inspector->separate.data();
    QVERIFY(separate);
    separate->activateWindow();
    separate->setFocus();
    QTRY_VERIFY2_WITH_TIMEOUT(separate->hasFocus(),qPrintable(state()),waitMs);
    pos = separate->findChild<QLabel*>("assetPosition");
    QCOMPARE(pos->text(),"1 of 2");
    QVERIFY(!separate->findChild<QToolButton*>("previousAsset")->isEnabled());
    QTest::keyClick(separate,Qt::Key_Left);
    QCOMPARE(pos->text(),"1 of 2");
    QTest::keyClick(separate,Qt::Key_Right);
    QCOMPARE(pos->text(),"2 of 2");
    QCOMPARE(separate->windowTitle(),QStringLiteral("Chair 3 — AM"));
    QTest::mouseClick(separate->findChild<QToolButton*>("previousAsset"),Qt::LeftButton);
    QCOMPARE(pos->text(),"1 of 2");
    QCOMPARE(separate->windowTitle(),QStringLiteral("Chair 1 — AM"));
    QTest::keyClick(QApplication::focusWidget(),Qt::Key_Escape);
    QTRY_VERIFY2_WITH_TIMEOUT(!c->inspector->separate,qPrintable(state()),waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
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
    QTRY_COMPARE_WITH_TIMEOUT(c->model->rowCount(), 4, waitMs);
    auto index = [&](int n) {
      for (int i=0; i<4; ++i)
        if (c->model->row(i).title == QString("Chair %1").arg(n)) return c->model->index(i,0);
      return QModelIndex{};
    };
    auto choose = [&](int n) { c->selection->setCurrentIndex(index(n), QItemSelectionModel::ClearAndSelect); };
    choose(2);
    choose(0);
    QTRY_VERIFY_WITH_TIMEOUT(image.count() >= 2, waitMs);
    QCOMPARE(inspector->heading->text(), "Chair 0");
    auto* combo = preview->findChild<QComboBox*>("pictures");
    QCOMPARE(combo->toolTip(), combo->currentText());
    QVERIFY(combo->accessibleDescription().endsWith(" of 3"));
    QVERIFY(combo->width() > preview->width() / 2);
    QVERIFY(ready.count() && image.last().at(0).toBool());
    QCOMPARE(files->topLevelItemCount(), 4);
    QVERIFY(files->isColumnHidden(1));
    auto* typeFilter = list->findChild<QComboBox*>("fileFilter");
    QCOMPARE(typeFilter->count(),3);
    QCOMPARE(typeFilter->currentText(),QStringLiteral("All — 4 files"));
    QCOMPARE(typeFilter->itemText(1),QStringLiteral("Models — 1"));
    QCOMPARE(typeFilter->itemText(2),QStringLiteral("Images — 3"));
    auto contains = [details](QString text) {
      for (auto* label : details->findChildren<QLabel*>()) if (label->text().contains(text)) return true;
      return false;
    };
    for (auto text : {"Handmade","? ","Wood","Ada","designer","Studio","chair.zip","automatic","Synthetic","2026-01-01"})
      QVERIFY2(contains(text),text);
    for (auto key : {"properties","description","fields","authors","links","sources","cover","origin","missing"})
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
    auto* model = find("chair.fbx");
    auto* front = find("front.jpg");
    auto* big = find("large.jpg");
    QVERIFY(model && front && big);
    files->sortByColumn(2, Qt::DescendingOrder);
    qulonglong lastSize = std::numeric_limits<qulonglong>::max();
    for (int i = 0; i < files->topLevelItemCount(); ++i) {
      auto* item = files->topLevelItem(i);
      const auto size = item->data(2, Qt::UserRole).toULongLong();
      QVERIFY(size <= lastSize);
      QCOMPARE(item->text(2), dataSizeText(double(size)));
      QCOMPARE(item->toolTip(2), QLocale().toString(size) + " bytes");
      lastSize = size;
    }
    filter->setCurrentIndex(filter->findData(1));
    QVERIFY(!model->isHidden() && front->isHidden());
    files->setCurrentItem(model);
    QCOMPARE(reason->text(),"No built-in viewer for this file type.");
    filter->setCurrentIndex(filter->findData(2));
    QVERIFY(model->isHidden() && !front->isHidden());
    files->setCurrentItem(big);
    QTRY_VERIFY_WITH_TIMEOUT(reason->text().contains("limits"), waitMs);
    // Subsequent assets can share a cached thumbnail with the oversized JPEG.
    inspector->imageLimit.reset();
    image.clear();
    files->setCurrentItem(front);
    QTRY_COMPARE_WITH_TIMEOUT(image.count(),2,waitMs);
    QVERIFY(reason->text().isEmpty());
    auto menu = [&](QWidget* target, QPoint p, QStringList expected, QString name) {
      emit target->customContextMenuRequested(p);
      auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      QVERIFY(popup);
      QCOMPARE(entries(popup), expected);
      shot(popup, name);
      popup->close();
    };
    menu(files, files->visualItemRect(front).center(), {"Open","Open With","---","Set as Cover","---",
          "Copy Name","Copy Path","Copy SHA-256","---",
          "Add Files…","Replace File…","Remove from Asset…"}, "files-menu");
    menu(inspector->preview, {10,10}, {"Fit / 1:1","Background","---","Open"}, "preview-menu");
    for (auto* l : details->findChildren<QLabel*>()) if (l->text()=="820 mm")
      menu(l,{1,1},{"Copy Value"},"details-menu");
    auto* hamburger = preview->findChild<QToolButton*>("previewOptions");
    hamburger->click();
    auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(popup);
    QCOMPARE(entries(popup),QStringList({"Fit / 1:1","Background","---","Preview Settings…"}));
    auto* colors = submenu(popup, "Background")->actions().first()->actionGroup();
    QVERIFY(colors && colors->isExclusive() && colors->actions().size() == 4 && colors->checkedAction());
    colors->checkedAction()->trigger();
    QVERIFY(colors->checkedAction());
    shot(popup,"options");
    popup->close();
    QTimer::singleShot(0,[&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      const auto close = qScopeGuard([dialog]{dialog->reject();});
      QCOMPARE(dialog->findChild<QListWidget*>()->currentItem()->text(), "Catalog");
      QVERIFY(dialog->findChild<QWidget*>("settingsPreview")->isVisible());
      shot(dialog,"settings");
    });
    popup->actions().last()->trigger();
    auto* box=c->findChild<QToolButton*>("thumbnailSize");
    c->setTable(true);
    const auto edge=c->thumbnailSize();
    QVERIFY(c->table->isColumnHidden(AssetListModel::Thumbnail));
    action(win,"size.large")->trigger();
    QCOMPARE(c->table->rowHeight(0),96);
    QVERIFY(!c->table->isColumnHidden(AssetListModel::Thumbnail));
    box->menu()->actions().at(1)->trigger();
    QCOMPARE(c->rowHeight(),64);
    QCOMPARE(c->thumbnailSize(),edge);
    c->setTable(false);
    box->menu()->actions().at(0)->trigger();
    QCOMPARE(c->thumbnailSize(),128);
    QCOMPARE(c->rowHeight(),64);
    const auto pos=c->cards->verticalScrollBar()->value();
    const auto current=c->selection->currentIndex();
    QTest::keyClick(c->cards,Qt::Key_Return);
    QVERIFY(inspector->viewer);
    auto* viewer=inspector->viewer.data();
    auto* browser=viewer->findChild<Inspector*>();
    QVERIFY(browser);
    QTRY_VERIFY_WITH_TIMEOUT(browser->files->currentItem(),waitMs);
    QCOMPARE(browser->files->currentItem()->text(0),front->text(0));
    QVERIFY(!browser->files->isColumnHidden(1));
    QVERIFY(viewer->findChild<QToolButton*>("addFiles")->isVisible());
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
    QTRY_VERIFY_WITH_TIMEOUT(ext->files->currentItem(),waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(!ready.empty(),waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(contains("Corrupt"), waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(image.size() >= 2, waitMs);
    shot(details,"damaged");
    win.tabifyDockWidget(details,list);
    list->raise();
    shot(&win,"files-tab");
    action(win,"theme.dark")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
    shot(&win,"dark");
    details->raise();
    auto* toggle = details->findChild<QToolButton*>("section-properties");
    QVERIFY(toggle);
    toggle->click();
    inspector->appearance("checkerboard",false);
    QVERIFY(*background);
    win.close();
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(again.ready() && next->model->rowCount() == 4, waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(safe.ready(), waitMs);
      auto* c = safe.findChild<Catalog*>();
      c->setTable(true);
      QVERIFY(c->table->isColumnHidden(M::Thumbnail));
      safe.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() && c->model->details(0), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(c->model->cover(0), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(pages > 0, waitMs);
    const auto epoch = m->epoch();
    c->setSort(M::Title, Qt::AscendingOrder);
    holdPage = false;
    QTRY_VERIFY_WITH_TIMEOUT(m->rowCount() >= 12, waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(!m->busy(), waitMs);
    QCOMPARE(c->selectionCount(), 1);
    // Exercise grouping with a small page limit on this same fixture.
    m->batchPageSize = 3;
    const auto published = m->rowCount();
    int atCancel = 0;
    auto abort = connect(m, &M::countChanged, c, [&] {
      if (m->loaded() <= m->rowCount() || !c->traversing()) return;
      atCancel = m->rowCount();
      c->cancel();
    });
    c->goToEnd();
    QTRY_VERIFY_WITH_TIMEOUT(atCancel > published && !m->busy(), waitMs);
    disconnect(abort);
    QCOMPARE(m->rowCount(), atCancel);
    QCOMPARE(m->loaded(), atCancel);
    QCOMPARE(c->selectionCount(), 1);
    QVERIFY(m->more());
    QSignalSpy inserts(m, &M::inserted);
    c->goToEnd();
    QTRY_VERIFY_WITH_TIMEOUT(!c->traversing(), waitMs);
    QCOMPARE(m->rowCount(), 48);
    QVERIFY(inserts.size() < (48 - atCancel + m->batchPageSize - 1) / m->batchPageSize);
    QSet<QString> identities;
    for (int i = 0; i < m->rowCount(); ++i) identities.insert(m->row(i).identity());
    QCOMPARE(identities.size(), 48);
    m->batchPageSize = 1000;
    sel->setCurrentIndex(m->index(1,0), QItemSelectionModel::ClearAndSelect);
    // Start again with a blocked last page. No partial selection may be
    // published, including when the viewport paints during the wait.
    c->reload();
    QTRY_VERIFY_WITH_TIMEOUT(!m->busy() && !c->traversing() && m->more(), waitMs);
    holdPage = true;
    const auto beforeSelect = pages.load();
    QSignalSpy selectionChanges(sel, &QItemSelectionModel::selectionChanged);
    QSignalSpy completed(c, &Catalog::traversalDone);
    QTest::keyClick(c->cards, Qt::Key_A, Qt::ControlModifier);
    QTRY_VERIFY_WITH_TIMEOUT(pages > beforeSelect, waitMs);
    c->cards->viewport()->repaint();
    QVERIFY(c->traversing());
    QCOMPARE(c->selectionCount(), 1);
    QCOMPARE(selectionChanges.count(), 0);
    holdPage = false;
    QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(!c->traversing(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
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
    sample.files = 1;
    QCOMPARE(CardLayout(QRect(0, 0, 220, 250), win.font(), sample, {}, 192, false).countText, "1 file");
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
    QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(m->cover(0), waitMs);
    for (int span = 208; span < 308; ++span) {
      list->setFixedWidth(span + chrome);
      c->setSize(128);
      const int expected = (list->gridSize().width() - 26) * list->devicePixelRatioF() > 256 ? 512 : 256;
      QCOMPARE(m->pixels, expected);
      QVERIFY(m->cover(0));
    }
    for (const auto& cacheKey : m->images.keys())
      QVERIFY(cacheKey.endsWith("256") || cacheKey.endsWith("512"));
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
      QCOMPARE(rect(0).width(), (span - 2) / columns);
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
    QTRY_VERIFY_WITH_TIMEOUT(m->epoch() != old && !m->busy() && !c->traversing(), waitMs);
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
    auto* heights = submenu(picker, "Row Height");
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
      submenu(menu, "Row Height")->actions()[n]->trigger();
      menu->close();
      const int height = app::table_heights[n];
      QTRY_COMPARE(c->table->rowHeight(0), height);
      QCOMPARE(c->table->rowHeight(1), height);
      QTRY_VERIFY_WITH_TIMEOUT(ready(), waitMs);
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
    QCOMPARE(entries(asset), QStringList({"New Asset…", "---", "Open", "Open in New Window", "---",
                                         "Add Files…", "Export Selected Assets…", "Copy", "---", "Move to Trash"}));
    const auto popupActions = item->actions();
    QCOMPARE(entries(item), QStringList({"Open", "Open in New Window", "Edit Details…",
        "Edit 2 Assets…", "Add Files…", "Mark for Attention", "Copy ID",
        "Export Selected Assets…", "Copy", "---", "Move to Trash"}));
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
    QCOMPARE(card->actions(), popupActions);
    grab(*card, "menu-card");
    card->close();
    auto* blank = popup(c->cards, QPoint(c->cards->viewport()->width()-1, 5));
    QVERIFY(blank);
    QCOMPARE(entries(blank), QStringList{"New Asset…"});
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
    auto* sizeBox = c->findChild<QToolButton*>("thumbnailSize");
    sizeBox->menu()->actions().at(0)->trigger();
    QVERIFY(sizes->actions()[0]->isChecked());
    auto* fields = submenu(mainView, "Card Fields");
    QVERIFY(fields);
    QCOMPARE(entries(fields), QStringList({"Title", "Formats", "File Count", "Size", "Tags", "Tooltips"}));
    fields->actions()[3]->trigger();
    QVERIFY(c->cardFields().size);
    QCOMPARE(QProcess::execute(qEnvironmentVariable("AM_REBUILD_EXE"), {"rebuild",lib}), 0);
    c->model->checkIndex();
    QTRY_VERIFY_WITH_TIMEOUT(m->epoch() != fresh && !m->busy() && !c->traversing(), waitMs);
    QCOMPARE(c->selectionCount(), 2);
    QCOMPARE(m->row(sel->currentIndex().row()).id, id);
    for (const auto& index : sel->selectedRows()) {
      auto other = m->row(index.row()).id;
      if (other == id) continue;
      QCOMPARE(QProcess::execute(QCoreApplication::applicationFilePath(), {"--trash-fixture", lib, other}), 0);
    }
    c->reload();
    QTRY_VERIFY_WITH_TIMEOUT(!m->busy() && !c->traversing(), waitMs);
    QCOMPARE(c->selectionCount(), 1);
    QCOMPARE(m->row(sel->currentIndex().row()).id, id);
    QVERIFY(c->status->text().contains("1 deselected"));
    QVERIFY(background);
    const auto empty = dir.filePath("empty");
    initLibrary(empty);
    win.openLibrary(empty);
    QTRY_VERIFY_WITH_TIMEOUT(win.ready() && !m->busy() && m->total() == 0, waitMs);
    QCOMPARE(c->selectionCount(), 0);
    grab(win, "empty");
    auto* label = c->findChild<QLabel*>("emptyCatalog");
    QVERIFY(label && label->isVisible());
    emit label->customContextMenuRequested(label->rect().center());
    auto* emptyMenu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(emptyMenu);
    QCOMPARE(emptyMenu->actions(), asset->actions().mid(0, 1));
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      if (!writable) {
        QVERIFY(window.findChild<QLabel*>("indexHint")->text().contains("read-only"));
        QVERIFY(window.findChild<QToolButton*>("indexRetry")->isVisible());
        QCOMPARE(starts.load(), 0);
        return;
      }
      QTRY_VERIFY_WITH_TIMEOUT(window.findChild<Catalog*>()->model->rowCount(), waitMs);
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
      QVERIFY(owner.waitForReadyRead(waitMs));
      QCOMPARE(owner.readLine().trimmed(), "locked");
      MainWindow window(options);
      window.show();
      auto* retry = window.findChild<QToolButton*>("indexRetry");
      QTRY_VERIFY_WITH_TIMEOUT(retry->isVisible(), waitMs);
      QVERIFY(window.findChild<QLabel*>("indexHint")->text().contains("locked"));
      QCOMPARE(starts.load(), 1);
      owner.write("\n");
      QVERIFY(owner.waitForFinished());
      retry->click();
      QTRY_VERIFY_WITH_TIMEOUT(window.findChild<Catalog*>()->model->rowCount(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(label->isVisible() && label->text().contains("1 of 8"), waitMs);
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
        QTRY_VERIFY_WITH_TIMEOUT(stopped.load() && window.hasLibrary(), waitMs);
        QCOMPARE(ready.count(), 1);
        QVERIFY(window.findChild<QLabel*>("libraryName")->text().contains("Sample library"));
      }
    }
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY_WITH_TIMEOUT(window.findChild<Catalog*>()->model->rowCount(), waitMs);
      QCOMPARE(starts.load(), 3);
    }
    QCOMPARE(snapshot(lib + "/assets"), assets);
    QCOMPARE(snapshot(lib + "/trash"), trash);
  }

  void openingChoices() {
    QTemporaryDir dir(root + "/open-XXXXXX");
    const auto lib = dir.filePath("Studio");
    initLibrary(lib);
    MainWindow w(startup(dir.path()));
    const auto state = [&] {
      const auto* focus = QApplication::focusWidget();
      const auto* modal = QApplication::activeModalWidget();
      return QString("ready=%1 active=%2 library=%3 focus=%4 modal=%5 error=%6")
          .arg(w.ready()).arg(w.isActiveWindow()).arg(w.hasLibrary())
          .arg(focus ? focus->objectName() : "-", modal ? modal->windowTitle() : "-", w.errorText);
    };
    w.show();
    w.activateWindow();
    QVERIFY2(QTest::qWaitFor([&] { return w.ready() && w.isActiveWindow(); }, waitMs), qPrintable(state()));
    w.openLibrary(lib);
    QVERIFY2(QTest::qWaitFor([&] { return w.ready() && w.hasLibrary(); }, waitMs), qPrintable(state()));
    const auto empty = dir.filePath("empty");
    QVERIFY(QDir().mkpath(empty));
    w.openLibrary(empty);
    auto problem = [&] { return w.findChild<rules::Question*>("openLibraryError"); };
    QVERIFY2(QTest::qWaitFor([&] { return problem() && problem()->primary->hasFocus(); }, waitMs), qPrintable(state()));
    QVERIFY(problem()->text().contains("This folder is not an AM library."));
    QVERIFY(problem()->text().contains("Choose a library folder, or create a new library."));
    QVERIFY(w.startOpen->isDefault() && w.startLibraries->count() == 1);
    QVERIFY(w.startLibraries->item(0)->text().contains("\n" + QDir::toNativeSeparators(lib)));
    QTimer::singleShot(0, &w, [&] {
      auto* child = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      QVERIFY(child);
      auto close = qScopeGuard([child] { child->reject(); });
      auto* view = child->findChild<QPlainTextEdit*>();
      QVERIFY(view && view->isReadOnly());
      QVERIFY(view->toPlainText().contains("am.library.not_found"));
      QVERIFY(view->toPlainText().contains(QDir::toNativeSeparators(empty)));
      auto* copy = child->choices->buttons().first();
      if (copy->text() != "Copy") copy = child->choices->buttons().last();
      QTest::mouseClick(copy, Qt::LeftButton);
      QVERIFY(child->isVisible());
      QCOMPARE(copy->text(), "Copied");
      QCOMPARE(QApplication::clipboard()->text(), view->toPlainText());
      QTest::keyClick(child, Qt::Key_Escape);
    });
    QTest::mouseClick(problem()->alternative, Qt::LeftButton);
    QVERIFY(problem() && problem()->isVisible());
    problem()->activateWindow();
    QVERIFY2(QTest::qWaitFor([&] { return problem() && problem()->isActiveWindow(); }, waitMs), qPrintable(state()));
    QTest::keyClick(problem(), Qt::Key_Escape);
    QVERIFY2(QTest::qWaitFor([&] { return !problem() && w.errorButton->isVisible(); }, waitMs), qPrintable(state()));
    w.activateWindow();
    QTest::mouseClick(w.startOpen, Qt::LeftButton);
    QVERIFY2(QTest::qWaitFor([&] { return w.ready() && w.hasLibrary(); }, waitMs), qPrintable(state()));
    w.openLibrary(empty);
    QVERIFY2(QTest::qWaitFor([&] { return problem() && problem()->primary->hasFocus(); }, waitMs), qPrintable(state()));
    bool picker = false;
    connect(problem(), &QDialog::accepted, &w, [&] {
      QTimer::singleShot(0, &w, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        picker = dialog->windowTitle() == "Open Library";
        QTest::keyClick(dialog, Qt::Key_Escape);
      });
    });
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
    QVERIFY2(QTest::qWaitFor([&] { return picker; }, waitMs), qPrintable(state()));
    w.activateWindow();
    auto* list = w.startLibraries;
    const auto point = list->visualItemRect(list->item(0)).center();
    QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, point);
    QTest::mouseDClick(list->viewport(), Qt::LeftButton, {}, point);
    QVERIFY2(QTest::qWaitFor([&] { return w.ready() && w.hasLibrary(); }, waitMs), qPrintable(state()));
    // Switching to an unavailable library must offer the same choices and keep the open one.
    const auto id = w.libraryId;
    const auto other = dir.filePath("Other");
    initLibrary(other);
    w.openLibrary(other);
    QVERIFY2(QTest::qWaitFor([&] { return w.ready() && w.hasLibrary() && w.libraryId != id; }, waitMs), qPrintable(state()));
    const auto missing = w.libraryId.toStdString();
    w.openLibrary(lib);
    QVERIFY2(QTest::qWaitFor([&] { return w.ready() && w.libraryId == id; }, waitMs), qPrintable(state()));
    QVERIFY2(QTest::qWaitFor([&] { return QFile::rename(other + "/am-library.toml", other + "/moved.toml"); }, waitMs), qPrintable(state()));
    w.makeCurrent(missing);
    QVERIFY2(QTest::qWaitFor([&] { return problem() && problem()->isVisible(); }, waitMs), qPrintable(state()));
    QCOMPARE(w.libraryId, id);
    QVERIFY(w.hasLibrary() && w.warning->text().isEmpty());
    QTest::keyClick(problem(), Qt::Key_Escape);
    QVERIFY2(QTest::qWaitFor([&] { return !problem(); }, waitMs), qPrintable(state()));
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      window.openLibrary(dir.filePath("missing"));
      QTRY_VERIFY(called.load());
      QVERIFY(background.load());
      QVERIFY(!window.ready());
      window.openLibrary(lib);
      gate.release();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      QVERIFY(window.hasLibrary());
      QVERIFY(action(window, "view.pending")->isEnabled());
      auto* jobs = window.findChild<QDockWidget*>("jobs");
      jobs->hide();
      action(window, "view.pending")->trigger();
      QVERIFY(jobs->isVisible());
      auto* empty = jobs->findChild<QLabel*>("noActiveJobs");
      QVERIFY(empty && empty->isVisible());
      QCOMPARE(empty->text(), "No active jobs");
      QTRY_COMPARE(QApplication::focusWidget(), jobs->findChild<QWidget*>("openJobCenter"));
      QVERIFY(jobs->widget()->maximumHeight() < 2 * empty->sizeHint().height());
      QVERIFY(!jobs->findChild<QTreeWidget*>()->isVisible());
      QVERIFY(!action(window, "file.error")->isEnabled());
      auto* center = window.findChild<QLabel*>("catalog");
      QVERIFY(window.findChild<QLabel*>("libraryName")->text().contains("Sample library"));
      QTRY_COMPARE(window.findChild<QLabel*>("assetCount")->text(), "0 assets");
      QTRY_VERIFY(window.findChild<QLabel*>("emptyCatalog")->isVisible());
      shot(window, "library");
      action(window, "view.files")->trigger();
      window.openLibrary(dir.filePath("missing"));
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      QVERIFY(!window.hasLibrary());
      QVERIFY(!action(window, "view.pending")->isEnabled());
      auto* problem = window.findChild<rules::Question*>("openLibraryError");
      QVERIFY(problem);
      QTest::keyClick(problem, Qt::Key_Escape);
      window.activateWindow();
      QTRY_VERIFY2_WITH_TIMEOUT(window.isActiveWindow(), qPrintable(window.errorText), waitMs);
      QVERIFY(action(window, "file.error")->isEnabled());
      QVERIFY(!center->text().isEmpty());
      auto* detailsButton = window.findChild<QToolButton*>("openErrorDetails");
      QVERIFY(detailsButton && detailsButton->isVisible());
      detailsButton->setFocus();
      QTRY_VERIFY2_WITH_TIMEOUT(detailsButton->hasFocus(), qPrintable(window.errorText), waitMs);
      QTimer::singleShot(0, [] {
        auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
        QVERIFY(box);
        const auto details = box->findChild<QPlainTextEdit*>()->toPlainText();
        box->accept();
        QVERIFY(details.contains("am."));
      });
      QTest::keyClick(detailsButton, Qt::Key_Space);
      auto* list = window.findChild<QListWidget*>("startLibraries");
      QTRY_VERIFY_WITH_TIMEOUT(list->isVisible() && list->count() == 1, waitMs);
      list->setFocus();
      QTest::keyClick(list, Qt::Key_Return);
      QTRY_VERIFY_WITH_TIMEOUT(window.ready() && window.hasLibrary(), waitMs);
      QVERIFY(jobs->isVisible() && window.findChild<QDockWidget*>("files")->isHidden());
      window.openLibrary(dir.filePath("missing"));
      QTRY_VERIFY_WITH_TIMEOUT(window.ready() && !window.hasLibrary(), waitMs);
      QVERIFY(jobs->isHidden());
      QVERIFY(window.close());
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    }
    {
      MainWindow reopened(options);
      reopened.show();
      QTRY_VERIFY_WITH_TIMEOUT(reopened.ready(), waitMs);
      QVERIFY(reopened.hasLibrary());
      QVERIFY(reopened.findChild<QDockWidget*>("jobs")->isVisible());
      QVERIFY(reopened.findChild<QDockWidget*>("files")->isHidden());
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
                               closing.findChild<Connections*>()->available().refs.size() == 1, waitMs);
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
      offline.show();
      QTRY_VERIFY_WITH_TIMEOUT(offline.ready(), waitMs);
      QVERIFY(!offline.hasLibrary());
      auto* list = offline.findChild<QListWidget*>("startLibraries");
      QTRY_VERIFY_WITH_TIMEOUT(list->count() == 1 && list->item(0)->text().contains(guiMessage("am.library.not_found")), waitMs);
      QVERIFY(offline.findChild<QLabel*>("catalog")->text().contains("unavailable"));
    }
    initLibrary(lib);
    MainWindow different(options);
    QTRY_VERIFY_WITH_TIMEOUT(different.ready(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      window.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(window.ready() && window.hasLibrary(), waitMs);
      action(window, "view.details")->trigger();
      input("Custom");
      action(window, "workspace.save")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    }
    const auto configBefore = snapshot(options.configDir);
    const auto before = snapshot(lib + "/.am", true);
    options.safe = true;
    bool extension = false;
    options.addCommands = [&](auto&) { extension = true; };
    {
      MainWindow safe(options);
      safe.show();
      QTRY_VERIFY_WITH_TIMEOUT(safe.ready(), waitMs);
      QVERIFY(!extension);
      QVERIFY(!action(safe, "workspace.save")->isEnabled());
      QCOMPARE(safe.windowTitle(), "Asset Catalog — Safe Mode");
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
          auto* find = dialog->findChild<QPushButton*>("findInstalled");
          QVERIFY(find && !find->isEnabled());
          for (int row = 0; row < pages->count(); ++row) {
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
      QTRY_VERIFY_WITH_TIMEOUT(safe.ready(), waitMs);
      QCOMPARE(safe.settings().data.theme, originalTheme);
      QCOMPARE(snapshot(options.configDir), configBefore);
      safe.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(safe.ready(), waitMs);
      QVERIFY(safe.hasLibrary());
      QVERIFY(!safe.findChild<QDockWidget*>("details")->isHidden());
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
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(center->writable(),waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    QElapsedTimer elapsed;
    elapsed.start();
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), waitMs);
    action(window, "library.jobs")->trigger();
    auto* center = window.findChild<JobCenter*>();
    QVERIFY(center && center->isVisible() && !center->isModal());
    auto* tree = center->findChild<QTreeWidget*>("jobTable");
    QTRY_VERIFY(tree->isVisible() && tree->width() > 0 && tree->height() > 0);
    auto* filters = center->findChild<QWidget*>("jobFilters");
    auto* search = center->findChild<QLineEdit*>("jobSearch");
    QVERIFY(!tree->accessibleName().isEmpty());
    filters->findChild<QToolButton*>("jobFilter4")->click();
    QCOMPARE(center->findChild<QLabel*>("jobCount")->text(), "2000 jobs shown");
    QCOMPARE(tree->topLevelItemCount(), 100);
    auto* bar = tree->verticalScrollBar();
    QTRY_VERIFY(bar->maximum() > 0);
    bar->setValue(bar->maximum());
    QTRY_VERIFY(tree->topLevelItemCount() > 100);
    tree->setCurrentItem(tree->topLevelItem(95), 0, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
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
    filters->findChild<QToolButton*>("jobFilter1")->click();
    QCOMPARE(tree->topLevelItemCount(), 3);
    tree->setCurrentItem(tree->topLevelItem(1), 0, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QVERIFY(center->findChild<QPushButton*>("jobresume"));
    QVERIFY(!center->findChild<QPushButton*>("jobretry"));
    QCOMPARE(tree->selectedItems().size(), 1);
    QVERIFY(center->findChild<QAction*>("jobtechnical"));
    center->findChild<QAction*>("jobtechnical")->trigger();
    auto* tech = center->findChild<QDialog*>("jobTechnical");
    QVERIFY(tech && tech->findChild<QPlainTextEdit*>()->toPlainText().contains("{bad"));
    tech->close();
    filters->findChild<QToolButton*>("jobFilter2")->click();
    QCOMPARE(tree->topLevelItemCount(), 2);
    tree->setCurrentItem(tree->topLevelItem(0), 0, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QCOMPARE(center->findChild<QLabel*>("jobQuestion")->text(), "extension.choice");
    auto* unknown = center->findChild<QPushButton*>("jobAnswer_retry");
    QVERIFY(unknown && unknown->text() == "retry");
    auto* answer = center->findChild<QPushButton*>("jobAnswer_continue");
    QVERIFY(answer && answer->isEnabled());
    QTest::mouseClick(answer, Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(), 1, waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(center->findChild<QPushButton*>("jobAnswer_skip"), waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(!center->hasWork(), waitMs);
    QVERIFY(window.close());
  }

  void backupOutcomes() { exerciseBackupOutcomes(); }
  void backupFailures() { exerciseBackupFailures(); }
  void restoreLosses() { loadHanFont(); exerciseRestoreLosses(); }
  void restoreEmpty() { exerciseRestoreEmpty(); }
  void restoreSafety() { exerciseRestoreSafety(); }
  void backupPause() { exerciseBackupPause(); }
  void importArchives() { exerciseImportArchives(); }
  void intakeDecisions() { exerciseIntakeDecisions(); }
  void intakeJobs() { exerciseIntakeJobs(); }

  // A form that outgrows the screen moves into a scroll area while in use.
  void formFocus() {
    QTemporaryDir dir;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    for (bool action : {false, true}) {
      QDialog form(&w);
      auto* box = new QVBoxLayout(&form);
      auto* page = new QWidget;
      box->addWidget(page);
      auto* edit = new QLineEdit;
      box->addWidget(edit);
      auto* footer = new QHBoxLayout;
      box->addLayout(footer);
      auto* submit = new QPushButton("Submit");
      footer->addWidget(submit);
      form.show();
      form.activateWindow();
      QWidget* target = action ? static_cast<QWidget*>(submit) : edit;
      target->setFocus();
      QTRY_VERIFY_WITH_TIMEOUT(target->hasFocus(), waitMs);
      page->setMinimumHeight(5000);
      QTRY_VERIFY_WITH_TIMEOUT(form.property("scrollingForm").toBool(), waitMs);
      QVERIFY2(target->hasFocus(), action ? "button" : "field");
    }
  }
  void focusFrame() {
    QTemporaryDir dir;
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    for (bool dark : {false, true}) {
      w.config.data.theme = dark ? "dark" : "light";
      w.applyTheme();
      QDialog form(&w);
      auto* box = new QHBoxLayout(&form);
      auto* list = new QListWidget;
      list->addItems({"One", "Two"});
      auto* table = new QTableWidget(2, 2);
      auto* toggle = new rules::ToggleButton;
      toggle->setText("Cards");
      toggle->setCheckable(true);
      toggle->setChecked(true);
      toggle->setFocusPolicy(Qt::StrongFocus);
      for (QWidget* view : std::initializer_list<QWidget*>{list, table, toggle}) box->addWidget(view);
      form.show();
      form.activateWindow();
      QTRY_VERIFY2_WITH_TIMEOUT(form.isActiveWindow(), qPrintable(focusStateFor(w)), waitMs);
      table->setCurrentCell(0, 0);
      list->setCurrentRow(0);
      QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(0)).center());
      QTRY_VERIFY2_WITH_TIMEOUT(list->hasFocus(), qPrintable(focusStateFor(w)), waitMs);
      QVERIFY(!rules::showFocus());
      // Selection stays, so only the frame can change the picture.
      for (QWidget* target : std::initializer_list<QWidget*>{list, table, toggle}) {
        target->setFocus(Qt::MouseFocusReason);
        QTRY_VERIFY2_WITH_TIMEOUT(target->hasFocus(), qPrintable(focusStateFor(w)), waitMs);
        QCoreApplication::processEvents();
        const auto mouse = target->grab().toImage();
        QTest::keyClick(target, Qt::Key_Home);
        QVERIFY(rules::showFocus());
        const auto keys = target->grab().toImage();
        QVERIFY2(mouse != keys, target->metaObject()->className());
        QTest::mouseClick(&form, Qt::LeftButton, {}, {1, 1});
        QVERIFY(!rules::showFocus());
        QVERIFY2(target->grab().toImage() == mouse, target->metaObject()->className());
      }
      QTest::keyClick(toggle, Qt::Key_Tab);
      QVERIFY(rules::showFocus());
      QTest::mouseClick(&form, Qt::LeftButton, {}, {1, 1});
    }
  }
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
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(sample);
    auto* catalog = w.findChild<Catalog*>();
    auto* drafts = w.findChild<DraftQueue*>();
    QTRY_VERIFY_WITH_TIMEOUT(catalog->model->rowCount() == 1 && drafts->editable(), waitMs);
    manualMode(w);
    chooseRow(catalog, 0);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("row-title"), waitMs);
    QFile input(dir.filePath("different.obj"));
    QVERIFY(input.open(QIODevice::WriteOnly));
    input.write("v 3 7 9\n");
    input.close();
    action(w, "file.import")->trigger();
    w.findChild<ImportDialog*>()->addSources({input.fileName()});
    w.findChild<QPushButton*>("importScan")->click();
    auto* run = w.findChild<QPushButton*>("runImport");
    QTRY_VERIFY_WITH_TIMEOUT(run->isVisible() && run->isEnabled(), waitMs);
    run->click();
    QTRY_VERIFY_WITH_TIMEOUT(arrived.available(), waitMs);
    auto* tree = w.findChild<QTreeWidget*>("sourceTree");
    QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItem(0)->text(3), "Importing", waitMs);
    captureQueuedImport(w);
    w.findChild<QDialog*>("importDialog")->hide();
    editTitle(w, "Edited while importing");
    QSignalSpy saved(drafts, &DraftQueue::committed);
    drafts->writeAll();
    QTRY_VERIFY_WITH_TIMEOUT(!saved.empty(), waitMs);
    resume.release();
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton*>("showImported")->isVisibleTo(w.findChild<QDialog*>("importDialog")), waitMs);
    QTRY_COMPARE_WITH_TIMEOUT(catalog->model->rowCount(), 2, waitMs);
    QVERIFY(catalog->model->row(0).title == "Edited while importing" ||
            catalog->model->row(1).title == "Edited while importing");
  }
  void importMatches() { exerciseImportMatches(); }
  void importLimit() { exerciseImportLimit(); }
  void interruptedWriter_data() {
    QTest::addColumn<QString>("command");
    QTest::newRow("commit") << QString("--interrupt-change");
    QTest::newRow("batch") << QString("--interrupt-batch");
    QTest::newRow("cancel") << QString("--interrupt-change");
    QTest::newRow("sync-error") << QString("--interrupt-change");
    QTest::newRow("connected") << QString("--interrupt-change");
  }

  void interruptedWriter() {
    QFETCH(QString, command);
    QTemporaryDir dir(root + "/writer-stop-XXXXXX");
    const auto lib = dir.filePath("Studio");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    QProcess child;
    child.start(QCoreApplication::applicationFilePath(), {command, lib});
    QVERIFY(child.waitForReadyRead(waitMs));
    QCOMPARE(child.readLine().trimmed(), "committed");
    child.kill();
    QVERIFY(child.waitForFinished(waitMs));
    auto session = [&]() -> QString {
      am::library::OpenOptions flags;
      flags.mode = am::library::Mode::read_only;
      auto reader = am::library::Library::open(lib.toStdU16String(), flags);
      if (!reader) return {};
      am::db::IndexStore store(reader->database(am::library::DatabaseKind::index));
      auto marker = store.get_meta("writer_session");
      return marker && *marker ? QString::fromStdString(**marker) : QString{};
    };
    QCOMPARE(session(), "open");
    auto options = startup(dir.path());
    options.initialLibrary = lib;
    std::atomic_int rebuilds = 0, changes = 0;
    options.indexProgress = [&](std::size_t n, std::stop_token) { if (!n) ++rebuilds; };
    const QByteArray scenario(QTest::currentDataTag());
    if (scenario == "cancel") {
      const auto other = dir.filePath("Other");
      initLibrary(other);
      for (bool closing : {true, false}) {
        QSemaphore reached, release;
        std::atomic_bool onMainThread = false;
        options.syncChange = [&](std::size_t, std::stop_token stop) -> am::Result<void> {
          onMainThread = QThread::isMainThread();
          std::stop_callback wake(stop, [&] { release.release(); });
          reached.release();
          release.acquire();
          return {};
        };
        MainWindow window(options);
        auto unblock = qScopeGuard([&] { release.release(); });
        window.show();
        QTRY_VERIFY_WITH_TIMEOUT(reached.available(), waitMs);
        QVERIFY(!onMainThread.load());
        auto* label = window.findChild<QLabel*>("indexStatus");
        QVERIFY(label->isVisible());
        QCOMPARE(label->text(), "Checking the library after an interruption…");
        QVERIFY(window.findChild<QLabel*>("indexHint")->text().contains("Asset files are not changed."));
        QVERIFY(!window.ready() && !window.hasLibrary());
        QVERIFY(action(window, "file.open")->isEnabled());
        if (closing) {
          QVERIFY(window.grab().save(qEnvironmentVariable("AM_JOB_SHOTS") + "/interrupted-check.png"));
          QVERIFY(window.close());
        } else {
          window.openLibrary(other);
          QTRY_VERIFY_WITH_TIMEOUT(window.ready() && window.hasLibrary(), waitMs);
          QVERIFY(window.findChild<QLabel*>("libraryName")->text().contains("Sample library"));
          QVERIFY(window.close());
        }
        QTRY_COMPARE_WITH_TIMEOUT(session(), "open", waitMs);
      }
    }
    if (scenario == "connected") {
      const auto other = dir.filePath("Other");
      initLibrary(other);
      auto profile = readSettings(options.executableDir, options.configDir);
      for (const auto& path : {other, lib}) {
        am::library::OpenOptions flags;
        flags.mode = am::library::Mode::read_only;
        auto reader = am::library::Library::open(path.toStdU16String(), flags);
        QVERIFY(reader && profile.libraries.connect(*reader));
      }
      QVERIFY(writeSettings(profile, File::libraries).isEmpty());
      options.initialLibrary = other;
    }
    options.syncChange = [&](std::size_t, std::stop_token) -> am::Result<void> {
      ++changes;
      if (scenario == "sync-error") return am::Error::make(am::Errc::io_error, "Injected sync failure");
      return {};
    };
    {
      MainWindow window(options);
      window.show();
      auto* model = window.findChild<Catalog*>()->model;
      if (scenario == "connected") {
        auto* connections = window.findChild<Connections*>();
        QTRY_VERIFY_WITH_TIMEOUT(window.ready() && window.hasLibrary() && connections->available().refs.size() == 2, waitMs);
        window.openLibrary(lib);
      }
      QTRY_VERIFY_WITH_TIMEOUT(window.ready() && model->rowCount() == 4, waitMs);
      bool recovered = false;
      for (int i = 0; i < model->rowCount(); ++i) recovered |= model->row(i).title == "Recovered chair";
      QVERIFY(recovered);
      QVERIFY(window.close());
    }
    QTRY_COMPARE_WITH_TIMEOUT(session(), "closed", waitMs);
    QCOMPARE(changes.load(), 1);
    QCOMPARE(rebuilds.load(), scenario == "sync-error" ? 1 : 0);
  }

  void interruptedQueuedRebuild() {
    QTemporaryDir dir(root + "/writer-stop-XXXXXX");
    const auto lib = dir.filePath("Studio");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    QProcess child;
    child.start(QCoreApplication::applicationFilePath(), {"--interrupt-job", lib});
    QVERIFY(child.waitForReadyRead(waitMs));
    const auto id = child.readLine().trimmed().toStdString();
    QVERIFY(!id.empty());
    child.kill();
    QVERIFY(child.waitForFinished(waitMs));
    auto state = [&] {
      am::library::OpenOptions flags;
      flags.mode = am::library::Mode::read_only;
      auto reader = am::catalog::Catalog::open(lib.toStdU16String(), flags);
      if (!reader) return std::string{};
      auto job = reader->job_store().get(id);
      return job && *job ? std::string(am::contracts::job_state_name((*job)->state)) : std::string{};
    };
    QCOMPARE(state(), "running");
    QSemaphore reached, release;
    auto options = startup(dir.path());
    options.initialLibrary = lib;
    options.indexProgress = [&](std::size_t n, std::stop_token stop) {
      if (n != 1) return;
      std::stop_callback wake(stop, [&] { release.release(); });
      reached.release();
      release.acquire();
    };
    MainWindow window(options);
    auto unblock = qScopeGuard([&] { release.release(); });
    window.show();
    auto* model = window.findChild<Catalog*>()->model;
    QTRY_VERIFY_WITH_TIMEOUT(reached.available() && window.ready() && model->rowCount() == 4, waitMs);
    QVERIFY(!window.findChild<QWidget*>("indexUpdate")->isVisible());
    QCOMPARE(state(), "running");
    release.release();
    auto* jobs = window.findChild<JobCenter*>();
    QTRY_VERIFY_WITH_TIMEOUT(!jobs->hasWork() && state() == "succeeded", waitMs);
    QVERIFY(window.close());
  }

  void indexFallback() {
    QTemporaryDir dir(root + "/writer-stop-XXXXXX");
    const auto lib = dir.filePath("Studio");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    auto options = startup(dir.path());
    options.initialLibrary = lib;
    const auto path = lib + "/.am/index.sqlite";
    for (int step = 0; step < 4; ++step) {
      if (step == 0 || step == 1) {
        QVERIFY(setFixtureIndex(lib, "UPDATE meta SET value='open' WHERE key='writer_session'"));
        QVERIFY(setFixtureIndex(lib, step == 0 ? "UPDATE meta SET value='1' WHERE key='rebuild_required'"
                                              : "INSERT OR REPLACE INTO meta VALUES('database_check_failed','1')"));
      } else if (step == 2) {
        QFile broken(path);
        QVERIFY(broken.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(broken.write("damaged index"), 13);
      } else {
        QVERIFY(QFile::remove(path));
      }
      std::atomic_int rebuilds = 0;
      options.indexProgress = [&](std::size_t n, std::stop_token) { if (!n) ++rebuilds; };
      MainWindow window(options);
      window.show();
      auto* model = window.findChild<Catalog*>()->model;
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      QVERIFY2(window.hasLibrary(), qPrintable(QString("Step %1: %2").arg(step).arg(window.findChild<QLabel*>("indexHint")->text())));
      QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 4, waitMs);
      QCOMPARE(rebuilds.load(), 1);
      QVERIFY(window.close());
    }
  }

  void openWal() {
    QTemporaryDir dir(root + "/open-wal-XXXXXX");
    const auto lib = dir.filePath("Studio");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    const auto wal = lib + "/.am/index.sqlite-wal";
    {
      am::library::OpenOptions opts;
      opts.mode = am::library::Mode::read_only;
      auto reader = am::library::Library::open(lib.toStdU16String(), opts);
      QVERIFY(reader);
      opts.mode = am::library::Mode::read_write;
      opts.capabilities.emplace().mode = am::repository::StorageMode::full;
      auto writer = am::library::Library::open(lib.toStdU16String(), opts);
      QVERIFY(writer);
      am::db::IndexStore store(writer->database(am::library::DatabaseKind::index));
      QVERIFY(store.create_shadow());
    }
    const auto before = read(wal);
    QVERIFY(!before.isEmpty());
    fault_test::FullVfs trace("index.sqlite");
    for (bool startupPath : {true, false}) {
      trace.wal_headers = 0;
      auto options = startup(dir.path());
      options.safe = true;
      if (startupPath) options.initialLibrary = lib;
      MainWindow window(options);
      window.show();
      if (!startupPath) {
        QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
        window.openLibrary(lib);
      }
      auto* model = window.findChild<Catalog*>()->model;
      QTRY_VERIFY_WITH_TIMEOUT(window.ready() && model->rowCount() == 4, waitMs);
      QCOMPARE(trace.wal_headers.load(), 1);
      QVERIFY(window.close());
      QVERIFY(read(wal) == before);
    }
  }

  void interruptedRebuild() {
    QTemporaryDir dir(root + "/rebuild-XXXXXX");
    const auto lib = dir.filePath("Studio");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    if (!storageWritable(lib)) return;
    using State = am::contracts::JobState;
    am::library::OpenOptions storage;
    storage.capabilities.emplace().mode = am::repository::StorageMode::full;
    QString library, job, superseded;
    {
      auto catalog = am::catalog::Catalog::open(lib.toStdU16String(), storage);
      QVERIFY(catalog);
      library = QString::fromStdString(catalog->library().config().library_id);
      auto old = catalog->job_store().enqueue({"library.rebuild"});
      QVERIFY(old);
      superseded = QString::fromStdString(old->job_id);
      QVERIFY(catalog->rebuild_online());
    }
    auto options = startup(dir.path());
    options.initialLibrary = lib;
    std::atomic_int starts = 0;
    options.indexProgress = [&](std::size_t n, std::stop_token) { if (!n) ++starts; };
    {
      MainWindow window(options);
      window.show();
      auto* catalog = window.findChild<Catalog*>();
      auto* jobs = window.findChild<JobCenter*>();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready() && catalog->model->rowCount() == 4, waitMs);
      QVERIFY(!jobs->hasWork());
      QCOMPARE(starts.load(), 0);
      jobs->openCenter(superseded);
      auto* tree = jobs->findChild<QTreeWidget*>("jobTable");
      QTRY_VERIFY_WITH_TIMEOUT(tree->isVisible() && tree->currentItem(), waitMs);
      QCOMPARE(tree->currentItem()->text(1), "Cancelled");
      QVERIFY(std::ranges::any_of(jobs->findChildren<QLabel*>(), [](auto* l) { return l->text() == "Another rebuild already updated the index."; }));
      QVERIFY(jobs->grab().save(qEnvironmentVariable("AM_JOB_SHOTS") + "/rebuild-superseded.png"));
      jobs->close();
      QVERIFY(window.close());
    }
    {
      auto catalog = am::catalog::Catalog::open(lib.toStdU16String(), storage);
      QVERIFY(catalog);
      auto queued = catalog->job_store().enqueue({"library.rebuild"});
      QVERIFY(queued);
      job = QString::fromStdString(queued->job_id);
    }
    auto recorded = [&](State state) {
      auto snapshot = readJobs(lib.toStdU16String(), library, true, {});
      return snapshot && (*snapshot)->entries.contains(job) && (*snapshot)->entries[job].job.state == state;
    };
    for (bool closing : {true, false}) {
      QSemaphore reached, release;
      std::atomic_bool onGuiThread = false;
      options.indexProgress = [&](std::size_t n, std::stop_token stop) {
        if (n != 1) return;
        onGuiThread = QThread::isMainThread();
        std::stop_callback wake(stop, [&] { release.release(); });
        reached.release();
        release.acquire();
      };
      MainWindow window(options);
      auto unblock = qScopeGuard([&] { release.release(); });
      window.show();
      auto* model = window.findChild<Catalog*>()->model;
      QTRY_VERIFY_WITH_TIMEOUT(reached.available() && window.ready() && model->rowCount() == 4, waitMs);
      QVERIFY(!onGuiThread.load());
      QVERIFY(!window.findChild<QWidget*>("indexUpdate")->isVisible());
      QVERIFY(recorded(State::running));
      if (closing) {
        QTimer prompt;
        connect(&prompt, &QTimer::timeout, &window, [&] {
          auto* question = window.findChild<rules::Question*>("closeJobs");
          if (!question || !question->isVisible()) return;
          prompt.stop();
          question->defaultButton()->click();
        });
        prompt.start();
        QVERIFY(window.close());
        QVERIFY(!prompt.isActive());
        QTRY_VERIFY_WITH_TIMEOUT(recorded(State::queued), waitMs);
      } else {
        auto* jobs = window.findChild<JobCenter*>();
        for (bool finish : {false, true}) {
          bool stayed = false;
          QTimer input;
          connect(&input, &QTimer::timeout, &window, [&] {
            auto* dialog = window.findChild<JobWaitDialog*>();
            if (!dialog || !dialog->isVisible()) return;
            input.stop();
            auto* stay = dialog->findChild<QPushButton*>("stayJobs");
            QVERIFY(stay->isDefault());
            QCOMPARE(dialog->focusWidget(), stay);
            if (!finish) {
              QTest::keyClick(dialog, Qt::Key_Escape);
              stayed = true;
              return;
            }
            // The worker can finish only now. Queue the click from the actual
            // completion event, before the next idle observation commits.
            connect(jobs, &JobCenter::recordsChanged, dialog, [&, stay] {
              if (stayed || !jobs->activity().isEmpty()) return;
              stayed = true;
              QTimer::singleShot(0, stay, [stay] { QTest::mouseClick(stay, Qt::LeftButton); });
            });
            release.release();
          });
          input.start();
          answerDraft(window, "Wait and Close");
          QVERIFY(!window.close());
          QVERIFY(stayed && window.isVisible() && !window.finishing);
          if (!finish) QVERIFY(jobs->hasWork());
        }
        QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork() && recorded(State::succeeded), qPrintable(jobs->activity()), waitMs);
        auto source = window.owner;
        auto write = std::async(std::launch::async, [source] {
          return source->write([](am::catalog::Catalog& catalog) -> am::Result<void> {
            auto created = catalog.create(am::repository::CreateRequest{});
            if (!created) return created.error();
            return {};
          });
        });
        QVERIFY(write.get());
        jobs->verify();
        auto* table = jobs->findChild<QTreeWidget*>("jobTable");
        QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork() && std::ranges::any_of(table->findItems("Verify library", Qt::MatchExactly),
            [](auto* item) { return item->text(1) == "Succeeded"; }), qPrintable(jobs->activity()), waitMs);
        QVERIFY(window.close());
      }
    }
  }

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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready() && c->model->rowCount() == 4 && win.findChild<DraftQueue*>()->editable(), waitMs);
    const auto original = win.libraryId;
    win.connectLibrary({}, other);
    QTRY_VERIFY_WITH_TIMEOUT(win.ready() && win.connections->available().refs.size() == 2, waitMs);
    QCOMPARE(win.libraryId, original);
    c->selectEverything();
    editSelection(win, "tags", "add", "Switch");
    QTRY_VERIFY_WITH_TIMEOUT(reached.available(), waitMs);
    // The first commit can reload the catalog while the second asset waits.
    QTRY_VERIFY_WITH_TIMEOUT(!c->traversing() && c->selectionCount() == 4, waitMs);
    const auto count = c->selectionCount();
    auto change = [&](QString choice) {
      QTimer prompt;
      connect(&prompt, &QTimer::timeout, &win, [&] {
        auto* question = win.findChild<rules::Question*>("closeJobs");
        if (!question || !question->isVisible()) return;
        prompt.stop();
        for (auto* button : question->choices->buttons()) {
          if (button->text().remove('&') != choice) continue;
          button->click();
          return;
        }
        question->reject();
        QFAIL("Missing job choice");
      });
      prompt.start();
      win.openLibrary(other);
      QTRY_VERIFY_WITH_TIMEOUT(!prompt.isActive() && win.ready(), waitMs);
    };
    change("Stay");
    QTimer cancelWait;
    connect(&cancelWait, &QTimer::timeout, &win, [&] {
      auto* waiting = win.findChild<JobWaitDialog*>();
      if (!waiting || !waiting->isVisible()) return;
      cancelWait.stop();
      QTest::keyClick(waiting, Qt::Key_Escape);
    });
    cancelWait.start();
    change("Wait and Switch");
    QVERIFY(!cancelWait.isActive() && win.bulk->hasJob());
    QCOMPARE(win.libraryId, original);
    QTRY_COMPARE_WITH_TIMEOUT(c->selectionCount(), count, waitMs);
    change("Pause and Switch");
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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready() && win.libraryId == original && !jobs->hasWork(), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(win.ready() && pool->available().refs.size() == 3, waitMs);
      for (QString theme : {"light", "dark"}) {
        action(win, qPrintable("theme." + theme))->trigger();
        QTimer::singleShot(0, &win, [&] {
          auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
          QVERIFY(dlg);
          auto close = qScopeGuard([dlg] { if (dlg->isVisible()) dlg->reject(); });
          auto* pages = dlg->findChild<QListWidget*>();
          pages->setCurrentItem(pages->findItems("Libraries",Qt::MatchExactly).value(0));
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
          // Let the new page replace the previous minimum before requesting a smaller size.
          QApplication::processEvents();
          dlg->resize(640, 480);
          QApplication::processEvents();
          QCOMPARE(dlg->size(), QSize(640, 480).expandedTo(dlg->minimumSize()));
          QVERIFY(dlg->grab().save(shots + "/libraries-" + theme + ".png"));
          dlg->accept();
        });
        action(win, "file.settings")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
      }
      QVERIFY(win.close());
    }
    const auto saved = readSettings(opt.executableDir, opt.configDir);
    QCOMPARE(saved.data.startup_library, id);
    QCOMPARE(saved.libraries.entries.at(1).library_id, id);
    MainWindow next(opt);
    QTRY_VERIFY_WITH_TIMEOUT(next.ready() && next.hasLibrary(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(win.ready() && m->rowCount() == 4 && pool->available().refs.size() == 1, waitMs);
    c->searchBar->scope->setCurrentIndex(1);
    QTRY_VERIFY_WITH_TIMEOUT(m->total() == 4 && m->rowCount() == 4 && !m->busy(), waitMs);
    QVERIFY(c->searchBar->skipped->isVisible());
    chooseRow(c, 0);
    const auto selection = c->selectedAsset();
    gate->release();
    QTRY_VERIFY_WITH_TIMEOUT(c->searchBar->includeReady->isVisible(), waitMs);
    QCOMPARE(c->selectedAsset(), selection);
    QCOMPARE(m->total(), 4);
    QTRY_VERIFY_WITH_TIMEOUT(c->searchBar->navigationReady, waitMs);
    const auto shots = qEnvironmentVariable("AM_LIBRARY_SHOTS");
    win.findChild<QDockWidget*>("jobs")->hide();
    win.resize(640, 480);
    for (QString theme : {"light", "dark"}) {
      action(win, qPrintable("theme." + theme))->trigger();
      QApplication::processEvents();
      QTRY_VERIFY_WITH_TIMEOUT(c->searchBar->scope->height() >= c->searchBar->scope->minimumSizeHint().height(), waitMs);
      win.resize(640, 480);
      QCOMPARE(win.size(), QSize(640, 480).expandedTo(win.minimumSize()));
      QVERIFY(win.grab().save(shots + "/refresh-" + theme + ".png"));
    }
    c->searchBar->includeReady->click();
    QTRY_VERIFY_WITH_TIMEOUT(m->total() == 8 && m->rowCount() == 8 && !c->searchBar->counting, waitMs);
    QVERIFY(!c->table->isColumnHidden(AssetListModel::Library));
    auto* edit = c->searchBar->edit;
    edit->setText("Chair");
    QTest::keyClick(edit, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(m->total() == 8 && m->rowCount() == 8 && !m->busy(), waitMs);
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
      if (!QTest::qWaitFor([&] { return m->rowCount() == 8 && !m->busy(); }, waitMs)) return false;
      for (int i = 0; i < m->rowCount(); ++i) {
        chooseRow(c, i);
        if (!QTest::qWaitFor([&] { return m->details(i) != nullptr; }, waitMs)) return false;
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
    QTRY_VERIFY_WITH_TIMEOUT(c->inspector->files->topLevelItemCount() && m->details(n), waitMs);
    QVERIFY(!c->inspector->canEdit());
    QVERIFY(!action(win, "asset.trash")->isEnabled());
    QCOMPARE(before, contents());
    // The current library can commit an asset with the very same UUID.
    const auto foreignTitle = c->inspector->heading->text();
    app::EditDraft notification;
    notification.base = {{"metadata", {{"title", "Different library"}}}, {"origin", {{"sources", nlohmann::json::array()}}}};
    emit win.drafts->committed(m->row(n).id, notification);
    emit win.drafts->changed(m->row(n).id);
    QCoreApplication::sendPostedEvents(c->inspector, QEvent::MetaCall);
    QCOMPARE(c->inspector->heading->text(), foreignTitle);
    QVERIFY(win.findChild<QWidget*>("sourceDetails"));
    auto capture = [&](QWidget* popup, QString name) {
      auto frame = win.grab();
      if (popup) {
        QPainter painter(&frame);
        painter.drawPixmap(win.mapFromGlobal(popup->mapToGlobal(QPoint())), popup->grab());
      }
      return frame.size() == win.size() && frame.save(shots + "/" + name + ".png");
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
      auto* box = win.findChild<QDialog*>("libraryProperties");
      QVERIFY(box);
      auto* size = box->findChild<QLabel*>("librarySize");
      QTRY_VERIFY2_WITH_TIMEOUT(size && size->property("complete").toBool(), qPrintable(box->windowTitle()), 90000);
      QTest::keyClick(box->findChild<QPushButton*>("copyProperties"), Qt::Key_Space);
      const auto copied = QApplication::clipboard()->text();
      QVERIFY(copied.contains("Assets:") && copied.contains("Size on disk:"));
      QVERIFY(!copied.contains("Name:") && !copied.contains("Folder:") && !copied.contains(dir.path()));
      QVERIFY(capture(box, "properties-" + theme));
      box->close();
      QTRY_VERIFY_WITH_TIMEOUT(!win.findChild<QDialog*>("libraryProperties"), waitMs);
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
      QTRY_VERIFY_WITH_TIMEOUT(drafts->editable() && c->inspector->canEdit() && win.findChild<QWidget*>("row-title"), waitMs);
      editTitle(win, "Chair pending");
      QTRY_VERIFY_WITH_TIMEOUT(drafts->hasChanges() && !drafts->saving(), waitMs);
      const auto previous = c->selectedAsset();
      QTimer cancel;
      bool answered = false;
      connect(&cancel, &QTimer::timeout, &win, [&] {
        auto* box = win.findChild<rules::Question*>("draftDecision");
        if (!box || !box->isVisible()) return;
        answered = true;
        cancel.stop();
        box->reject();
      });
      cancel.start();
      win.openLibrary(other);
      QTRY_VERIFY_WITH_TIMEOUT(answered && win.ready(), waitMs);
      QCOMPARE(c->selectedAsset(), previous);
      QVERIFY(!c->foreignSelection() && drafts->hasChanges());
      action(win, "edit.discard")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(!drafts->hasChanges(), waitMs);
    }
    chooseRow(c, n);
    if (storageWritable(other)) {
      auto* change = action(win, "asset.switch_edit");
      QTRY_VERIFY_WITH_TIMEOUT(change->isEnabled(), waitMs);
      QTRY_VERIFY_WITH_TIMEOUT(action(win, "asset.add_files")->toolTip().contains("Make Library Current"), waitMs);
      QVERIFY(!action(win, "asset.add_files")->isEnabled());
      QProcess writer;
      writer.start(QCoreApplication::applicationFilePath(), {"--owner", other});
      QVERIFY(writer.waitForReadyRead(waitMs));
      change->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(win.ready(), waitMs);
      QVERIFY(c->foreignSelection());
      QCOMPARE(c->selectedAsset(), chosen);
      writer.write("stop\n");
      writer.closeWriteChannel();
      QVERIFY(writer.waitForFinished(waitMs));
      change->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(win.ready() && win.settings().data.library_id == secondId, waitMs);
      QCOMPARE(edit->text(), "Chair");
      QTRY_VERIFY_WITH_TIMEOUT(c->selectedAsset() == chosen && !c->foreignSelection(), waitMs);
      auto* queue = win.findChild<DraftQueue*>();
      QTRY_VERIFY_WITH_TIMEOUT(queue->editable() && win.findChild<QWidget*>("detailsWindow"), waitMs);
      auto* editor = win.findChild<QWidget*>("detailsWindow");
      QTRY_VERIFY_WITH_TIMEOUT(editor->findChild<QLineEdit*>("inlineTitle"), waitMs);
      editor->findChild<QLineEdit*>("inlineTitle")->setText("Chair revised");
      QSignalSpy saved(queue, &DraftQueue::committed);
      action(win, "edit.write")->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(!saved.empty(), waitMs);
      auto session = app::CatalogSession::open(other.toStdU16String());
      QVERIFY(session);
      auto doc = session->details(chosen.toStdString());
      QVERIFY(doc && doc->at("asset").at("metadata").at("title") == "Chair revised");
      editor->close();
    }
    c->searchBar->scope->setCurrentIndex(0);
    QTRY_COMPARE_WITH_TIMEOUT(m->total(), 4, waitMs);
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
                             tree->topLevelItemCount() == 2 && pool->reason(id) == guiMessage("am.library.not_found"), waitMs);
    auto* node = tree->topLevelItem(1);
    QVERIFY(node->text(0).contains("Locate"));
    tree->customContextMenuRequested(tree->visualItemRect(node).center());
    auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY(menu);
    QVERIFY(entries(menu).contains("Retry") && entries(menu).contains("Locate…"));
    menu->close();
    initLibrary(drive);
    pool->retry(id);
    QTRY_COMPARE_WITH_TIMEOUT(pool->reason(id), guiMessage("am.query.wrong_library"), waitMs);
    w.connectLibrary({}, moved);
    QTRY_VERIFY_WITH_TIMEOUT(w.warning->text().contains(guiMessage("am.query.duplicate_library")), waitMs);
    QCOMPARE(w.settings().libraries.entries.size(), 2u);
    w.connectLibrary(id, moved);
    QTRY_VERIFY_WITH_TIMEOUT(w.ready() && pool->available().refs.size() == 2, waitMs);
    QCOMPARE(readSettings(options.executableDir, options.configDir).libraries.entries.back().path,
             std::filesystem::path(moved.toStdU16String()));
    std::weak_ptr<const am::library::Library> reader = pool->available().handles.at(id);
    QTimer::singleShot(0, &w, [] {
      auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      QVERIFY(box);
      box->primary->click();
    });
    w.disconnectLibrary(id);
    QTRY_VERIFY_WITH_TIMEOUT(w.ready() && reader.expired(), waitMs);
    QCOMPARE(readSettings(options.executableDir, options.configDir).libraries.entries.size(), 1u);
    QVERIFY(QFile::exists(moved + "/am-library.toml"));

    // Another spelling of the same folder is the same library.
    auto spelling = studio + "/";
#ifdef Q_OS_WIN
    spelling = spelling.toUpper();
#endif
    w.openLibrary(spelling);
    QTRY_VERIFY_WITH_TIMEOUT(w.ready() && w.hasLibrary(), waitMs);
    QCOMPARE(w.settings().libraries.entries.size(), 1u);
    auto* drafts = w.findChild<DraftQueue*>();
    if (storageWritable(studio)) QTRY_VERIFY_WITH_TIMEOUT(drafts->editable(), waitMs);
    action(w, "library.manage")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(w.manager && w.manager->isVisible(), waitMs);
    QTimer::singleShot(0, &w, [] {
      auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      QVERIFY(box);
      box->primary->click();
    });
    w.disconnectLibrary(w.settings().libraries.entries.front().library_id);
    QTRY_VERIFY_WITH_TIMEOUT(w.ready() && !w.hasLibrary(), waitMs);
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
    QTRY_VERIFY_WITH_TIMEOUT(window.ready() && tree->topLevelItemCount() && tree->topLevelItem(0)->childCount(), waitMs);
    auto* item = tree->topLevelItem(0);
    QVERIFY(item->font(0).bold());
    QCOMPARE(item->text(0), "Sample library");
    QVERIFY(item->font(0).bold() && item->toolTip(0).contains("(current)"));
    QCOMPARE(item->data(0, Qt::AccessibleTextRole).toString(), "Sample library (current)");
    tree->setCurrentItem(item);
    tree->setFocus();
    QTest::keyClick(tree, Qt::Key_F10, Qt::ShiftModifier);
    auto* menu = tree->findChild<QMenu*>("libraryNodeMenu");
    QVERIFY(menu);
    QCOMPARE(entries(menu), QStringList({"Make Current", "Rename…", "Properties", "Show in Folder", "---", "Disconnect…"}));
    menu->close();
    if (!storageWritable(lib)) return;
    QTRY_VERIFY_WITH_TIMEOUT(action(window, "library.rename")->isEnabled(), waitMs);
    QTimer::singleShot(0, [] {
      auto* dialog = qobject_cast<rules::NameDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      auto* edit = dialog->findChild<QLineEdit*>("nameInput");
      if (!edit->text().isEmpty()) QCOMPARE(edit->selectedText(), edit->text());
      edit->setText("New name");
      dialog->findChild<QPushButton*>("nameAction")->click();
    });
    action(window, "library.rename")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(tree->topLevelItem(0)->text(0).contains("New name"), waitMs);
    QCOMPARE(QProcess::execute(qEnvironmentVariable("AM_CLI_EXE"),
                               {"library", "rename", lib, "--name", "External", "--json"}), 0);
    QTRY_VERIFY_WITH_TIMEOUT(tree->topLevelItem(0)->text(0).contains("External"), waitMs);
  }

  void navigationOrder() {
    QTemporaryDir dir(root + "/order-XXXXXX");
    const auto lib = dir.filePath("library");
    QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES")));
    const auto put = [&](const QByteArray& path, const QString& position) {
      return QProcess::execute(qEnvironmentVariable("AM_CLI_EXE"),
                               {"category", "tree-set", lib, "--value-json", path, "--position", position, "--json"});
    };
    const bool writable = storageWritable(lib);
    if (writable) {
      for (const auto* path : {R"(["Zeta"])", R"(["Zeta","b"])", R"(["Zeta","A"])", R"(["beta 10"])", R"(["Beta 2"])"})
        QCOMPARE(put(path, "0"), 0);
      QCOMPARE(put(R"(["alpha"])", "7"), 0);
    }
    auto opt = startup(dir.path());
    opt.initialLibrary = lib;
    MainWindow window(opt);
    window.show();
    auto* tree = window.findChild<QTreeWidget*>("navigationTree");
    auto* search = window.findChild<Catalog*>()->searchBar;
    QTRY_VERIFY_WITH_TIMEOUT(window.ready() && search->navigationReady, waitMs);
    const auto section = [&](const QString& name) {
      auto* top = tree->topLevelItem(0);
      for (int i = 0; i < top->childCount(); ++i)
        if (top->child(i)->text(0) == name) return top->child(i);
      return static_cast<QTreeWidgetItem*>(nullptr);
    };
    const auto names = [](const QTreeWidgetItem* item) {
      QStringList result;
      for (int i = 0; item && i < item->childCount(); ++i) result += item->child(i)->text(0);
      return result;
    };
    for (const auto* name : {"Tags", "Sources", "Formats"}) {
      const auto actual = names(section(name));
      auto sorted = actual;
      std::ranges::sort(sorted, [](const auto& a, const auto& b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
      QCOMPARE(actual, sorted);
    }
    QVERIFY(names(section("Tags")).size() > 1 && names(section("Formats")).size() > 1);
    if (!writable) return;
    QCOMPARE(names(tree->topLevelItem(0)).last(), "Trash");
    QVERIFY(!section("Saved searches") && !section("Collections"));
    auto shown = names(section("Categories"));
    QCOMPARE(shown.last(), "alpha");  // An explicit position goes before the names.
    shown.removeLast();
    QVERIFY(shown.indexOf("Beta 2") < shown.indexOf("beta 10") && shown.indexOf("beta 10") < shown.indexOf("Zeta"));
    // A refresh rebuilds the tree and must keep the open entries open.
    const auto zeta = [&] {
      auto* parent = section("Categories");
      return parent->child(names(parent).indexOf("Zeta"));
    };
    section("Categories")->setExpanded(true);
    zeta()->setExpanded(true);
    search->finishWrite();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready() && search->navigationReady, waitMs);
    QVERIFY(section("Categories")->isExpanded() && zeta()->isExpanded());
    QCOMPARE(names(zeta()), QStringList({"A", "b"}));
    auto collection = [&](const QString& operation, const QString& value) {
      return QProcess::execute(qEnvironmentVariable("AM_CLI_EXE"), {"collection", operation, lib, value, "--json"});
    };
    auto state = [&] {
      return QString("ready=%1 sections=%2 error=%3").arg(search->navigationReady)
          .arg(names(tree->topLevelItem(0)).join(", "), window.errorText);
    };
    QCOMPARE(collection("add", "Workshop"), 0);
    search->refreshIndex();
    QTRY_VERIFY2_WITH_TIMEOUT(search->navigationReady && section("Collections") &&
                              section("Collections")->childCount() == 1, qPrintable(state()), waitMs);
    auto* workshop = section("Collections")->child(0);
    QCOMPARE(workshop->text(0), "Workshop");
    const auto id = workshop->data(0, Qt::UserRole + 1).toString().section('/', 1);
    QVERIFY(!id.isEmpty());
    QCOMPARE(collection("remove", id), 0);
    search->refreshIndex();
    QTRY_VERIFY2_WITH_TIMEOUT(search->navigationReady && !section("Collections"), qPrintable(state()), waitMs);
    QCOMPARE(names(tree->topLevelItem(0)).last(), "Trash");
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
    QTRY_COMPARE_WITH_TIMEOUT(pool.available().refs.size(), 4u, waitMs);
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
    QTRY_COMPARE_WITH_TIMEOUT(pool.available().refs.size(), 5u, waitMs);
    QCOMPARE(calls->load(), 5);
    QCOMPARE(set.refs.size(), 4u);
    const auto id = list.entries.back().library_id;
    const auto file = dir.filePath("4/am-library.toml");
    QVERIFY(QFile::rename(file, file + ".away"));
    pool.poll();
    QTRY_COMPARE_WITH_TIMEOUT(pool.available().refs.size(), 4u, waitMs);
    QVERIFY(QFile::rename(file + ".away", file));
    pool.poll();
    QVERIFY(!pool.reason(id).isEmpty());
    pool.retry(id);
    gate->release();
    QTRY_COMPARE_WITH_TIMEOUT(pool.available().refs.size(), 5u, waitMs);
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
  void scanJobs() { exerciseScanJobs(); }
  void scanHandoff() { exerciseScanHandoff(); }
  void scanColors() { exerciseScanColors(); }
  void importSources() { exerciseImportSources(); }
  void restoreWindow() { exerciseRestore(); }

  void backupExactInterval() {
    QTemporaryDir dir(root + "/exact-XXXXXX");
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    const auto dest = dir.filePath("copies");
    QVERIFY(QDir().mkpath(dest));
    {
      auto catalog = am::catalog::Catalog::open(lib.toStdU16String());
      QVERIFY(catalog);
      auto* db = catalog->library().database(am::library::DatabaseKind::state);
      am::library::BackupSchedule settings;
      settings.to = dest.toStdString();
      settings.interval_seconds = 5400;
      QVERIFY(am::library::set_backup_schedule(db, settings));
    }
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(w.hasLibrary(), waitMs);
    auto* jobs = w.findChild<JobCenter*>();
    QPointer<QDialog> dialog;
    // A poll that began before the save can bring the previous schedule
    // back for a moment. Open the window again until it shows the saved one.
    auto open = [&](bool automatic, bool verified) {
      action(w, "library.backup")->trigger();
      dialog = w.findChild<QDialog*>("backupDialog");
      if (dialog->findChild<QCheckBox*>("backupAutomatic")->isChecked() == automatic &&
          (!automatic || dialog->findChild<QCheckBox*>("backupCheck")->isChecked() == verified)) return true;
      dialog->reject();
      return false;
    };
    for (int i = 0; i < 3; ++i) {
      QTRY_VERIFY_WITH_TIMEOUT(open(true, i == 2), waitMs);
      auto* save = dialog->findChild<QPushButton*>("saveSchedule");
      auto* check = dialog->findChild<QCheckBox*>("backupCheck");
      auto* units = dialog->findChild<QComboBox*>("backupUnits");
      QCOMPARE(units->currentText(), "1 hour 30 minutes");
      QCOMPARE(check->isChecked(), i == 2);
      QVERIFY(!save->isEnabled());
      QTest::keyClick(i == 2 ? dialog->findChild<QCheckBox*>("backupAutomatic") : check, Qt::Key_Space);
      auto* hint = dialog->findChild<QLabel*>("scheduleUnsaved");
      QVERIFY(hint->isVisible());
      QTRY_VERIFY2_WITH_TIMEOUT(save->isEnabled(), qPrintable(save->toolTip()), waitMs);
      if (qEnvironmentVariableIsSet("AM_T146_SHOTS"))
        captureBackup(w, *dialog, i == 2 ? "schedule-disable" : "schedule-exact");
      if (i) QTest::mouseClick(save, Qt::LeftButton);
      else QTest::keyClick(dialog, Qt::Key_Escape);
      QTRY_VERIFY2_WITH_TIMEOUT(!dialog && !jobs->hasWork(), qPrintable(QString("pass %1, busy %2").arg(i).arg(jobs->hasWork())), waitMs);
    }
    QTRY_VERIFY_WITH_TIMEOUT(open(false, false), waitMs);
    dialog->reject();
    QVERIFY(w.close());
  }

  void backupSchedule() {
    QTemporaryDir dir(qEnvironmentVariable("AM_BACKUP_ROOT") + "/schedule-XXXXXX");
    const auto lib = dir.filePath("library"), dest = dir.filePath("backups");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    QVERIFY(QDir().mkpath(dest));
    auto options = startup(dir.path());
    std::atomic<qint64> now = QDateTime::currentSecsSinceEpoch();
    options.configureBackup = [&](am::backup::CommonOptions& settings) {
      settings.hooks.clock = [&] { return std::chrono::system_clock::time_point{std::chrono::seconds{now.load()}}; };
    };
    {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
      window.openLibrary(lib);
      QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), waitMs);
      action(window, "library.backup")->trigger();
      auto* dialog = window.findChild<QDialog*>("backupDialog");
      dialog->findChild<QLineEdit*>("backupFolder")->setText(dest);
      QTest::keyClick(dialog->findChild<QCheckBox*>("backupAutomatic"), Qt::Key_Space);
      auto* save = dialog->findChild<QPushButton*>("saveSchedule");
      QTRY_VERIFY_WITH_TIMEOUT(save->isEnabled(), waitMs);
      save->click();
      QTRY_COMPARE_WITH_TIMEOUT(QDir(dest).entryList({"am-backup-*"}, QDir::Dirs).size(), 1, waitMs);
      action(window, "library.jobs")->trigger();
      auto* tree = window.findChild<QTreeWidget*>("jobTable");
      QTRY_VERIFY_WITH_TIMEOUT(tree->topLevelItemCount() && tree->topLevelItem(0)->text(1) == "Complete", waitMs);
    }
    now += 36000;
    QVERIFY(QDir().rename(dest, dest + "-offline"));
    MainWindow window(options);
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    QSignalSpy messages(window.statusBar(), &QStatusBar::messageChanged);
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), waitMs);
    QTRY_VERIFY_WITH_TIMEOUT(std::any_of(messages.begin(), messages.end(), [](const auto& m) { return m.front().toString() == "Scheduled backup started"; }), waitMs);
    auto* dock = window.findChild<QTreeWidget*>("activeJobs");
    QVERIFY(dock);
    QTRY_VERIFY_WITH_TIMEOUT(dock->topLevelItemCount() && dock->topLevelItem(0)->text(1) == "Failed", waitMs);
    action(window, "library.backup")->trigger();
    auto* history = window.findChild<QLabel*>("backupProblem");
    QTRY_VERIFY2_WITH_TIMEOUT(history->isVisible() && history->text().contains("outside"),
                              qPrintable(history->text() + window.findChild<QLabel*>("backupHistory")->text()), waitMs);
    QVERIFY(window.findChild<QLabel*>("backupHistory")->text().contains("Last backup"));
    if (qEnvironmentVariableIsSet("AM_T146_SHOTS"))
      captureBackup(window, *window.findChild<QDialog*>("backupDialog"), "schedule-error");
  }

  void backupWindow() {
    QTemporaryDir dir(qEnvironmentVariable("AM_BACKUP_ROOT") + "/manual-XXXXXX");
    const auto lib = dir.filePath("library"), dest = dir.filePath("copies");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    QVERIFY(QDir().mkpath(dest));
    MainWindow window(startup(dir.path()));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), waitMs);
    action(window, "library.backup")->trigger();
    auto* dialog = window.findChild<QDialog*>("backupDialog");
    QVERIFY(dialog);
    auto* folder = dialog->findChild<QLineEdit*>("backupFolder");
    auto* now = dialog->findChild<QPushButton*>("backupNow");
    auto* estimate = dialog->findChild<QLabel*>("backupSpace");
    QVERIFY(dialog->findChild<QCheckBox*>("backupTrash")->isChecked());
    QVERIFY(!dialog->findChild<QCheckBox*>("backupCheck")->isChecked());
    folder->setText(lib + "/assets");
    QTRY_VERIFY_WITH_TIMEOUT(estimate->text().contains("outside"), waitMs);
    QVERIFY(!now->isEnabled());
    folder->setText(dest);
    QTRY_VERIFY_WITH_TIMEOUT(now->isEnabled(), waitMs);
    QVERIFY(estimate->text().contains("free"));
    QCOMPARE(dialog->findChild<QLabel*>("backupHistory")->text(), "No backups yet");
    captureBackup(window, *dialog, "backup");
    QTest::keyClick(dialog->findChild<QCheckBox*>("backupAutomatic"), Qt::Key_Space);
    QVERIFY(dialog->findChild<QLabel*>("scheduleUnsaved")->isVisible());
    QTest::keyClick(now, Qt::Key_Space);
    auto* tree = window.findChild<QTreeWidget*>("jobTable");
    QTRY_VERIFY_WITH_TIMEOUT(tree->topLevelItemCount() && tree->topLevelItem(0)->text(1) == "Complete", waitMs);
    auto* jobs = window.findChild<JobCenter*>();
    QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork(), qPrintable(tree->topLevelItem(0)->text(1)), waitMs);
    QCOMPARE(window.settings().data.backup_folder, dest.toStdString());
    auto copies = QDir(dest).entryList({"am-backup-*"}, QDir::Dirs);
    QCOMPARE(copies.size(), 1);
    QVERIFY(QFileInfo::exists(dest + "/" + copies.front() + "/backup-manifest.json"));
    jobs->close();
    action(window, "library.backup")->trigger();
    auto* reopened = window.findChild<QDialog*>("backupDialog");
    QVERIFY(!reopened->findChild<QCheckBox*>("backupAutomatic")->isChecked());
    QVERIFY(reopened->findChild<QLabel*>("backupHistory")->text().contains("Complete"));
    QVERIFY(reopened->findChild<QLabel*>("backupProblem")->isHidden());
    if (qEnvironmentVariableIsSet("AM_T146_SHOTS")) captureBackup(window, *reopened, "backup-success");
  }

  void jobVerify() {
    QTemporaryDir dir(qEnvironmentVariable("AM_JOB_SHOTS") + "/verify-XXXXXX");
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    MainWindow window(startup(dir.path()));
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), waitMs);
    auto* verify = action(window, "library.verify");
    QVERIFY(verify && verify->isEnabled());
    verify->trigger();
    auto* center = window.findChild<JobCenter*>();
    auto* tree = center->findChild<QTreeWidget*>("jobTable");
    QTRY_VERIFY_WITH_TIMEOUT(tree->topLevelItemCount() && tree->topLevelItem(0)->text(1) == "Succeeded", waitMs);
    QCOMPARE(tree->topLevelItem(0)->text(0), "Verify library");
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
      auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
      if (!box) return;
      question = box->text();
      counted = question.contains("1 finished job");
      respond.stop();
      if (auto* yes = box->primary)
        yes->click();
      else
        box->reject();
    });
    respond.start(0);
    clear->click();
    QTRY_VERIFY2_WITH_TIMEOUT(counted && tree->topLevelItemCount() == 0 && !center->hasWork() && !clear->isEnabled(),
                              qPrintable(question + clear->toolTip()), waitMs);
    QCOMPARE(clear->toolTip(), "There are no finished jobs to clear.");
    QVERIFY(window.close());
  }

  void sourceWait() {
    QTemporaryDir dir(root + "/source-wait-XXXXXX");
    const auto lib = dir.filePath("library");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    QFile file(dir.filePath("mesh.obj"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("v 0 1 2\n");
    file.close();
    const auto plan = dir.filePath("plan.json");
    const auto cli = qEnvironmentVariable("AM_CLI_EXE");
    QCOMPARE(QProcess::execute(cli, {"import", "scan", file.fileName(), "--plan", plan}), 0);
    QCOMPARE(QProcess::execute(cli, {"import", "run", "--plan", plan, "--library", lib, "--enqueue-only"}), 0);
    auto options = startup(dir.path());
    options.initialLibrary = lib;
    options.configureImportRun = [](am::import::RunHooks& hooks) {
      hooks.root_available = [](const auto&) { return false; };
      hooks.before_source_read = [](const auto&) -> am::Result<void> {
        return am::Error::make(am::Errc::io_error, "Test disconnect").id("am.import.run.source_unavailable");
      };
    };
    for (bool cancel : {false, true}) {
      MainWindow window(options);
      window.show();
      QTRY_VERIFY_WITH_TIMEOUT(window.ready() && window.hasLibrary(), waitMs);
      auto* center = window.findChild<JobCenter*>();
      center->openCenter();
      auto* tree = center->findChild<QTreeWidget*>("jobTable");
      auto child = [&]() -> QTreeWidgetItem* {
        return tree->topLevelItemCount() ? tree->topLevelItem(0)->child(0) : nullptr;
      };
      QTRY_VERIFY_WITH_TIMEOUT(child() && child()->text(1) == "Waiting for resources", waitMs);
      tree->topLevelItem(0)->setExpanded(true);
      tree->setCurrentItem(child());
      QVERIFY(center->findChild<QPushButton*>("jobresume"));
      bool pathShown = false;
      for (auto* label : center->findChildren<QLabel*>())
        pathShown |= label->isVisible() && label->text().contains("mesh.obj") && label->text().contains("Reconnect");
      QVERIFY(pathShown);
      QTimer reply;
      connect(&reply, &QTimer::timeout, &window, [&] {
        auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
        if (!box) return;
        // The queue may restart the job while the question is open. The
        // confirmed cancel must still reach it.
        if (cancel && box->objectName() == "jobCancel") {
          am::contracts::JobRecord job;
          job.job_id = child()->data(0, Qt::UserRole).toString().toStdString();
          job.parent_id = tree->topLevelItem(0)->data(0, Qt::UserRole).toString().toStdString();
          job.type = "import.asset";
          job.params_json = "{}";
          job.state = am::contracts::JobState::queued;
          emit window.findChild<JobUpdates*>()->jobEvent({am::jobs::EventKind::state_changed, job, {}});
        }
        for (auto* button : box->choices->buttons())
          if (button->text().remove('&') == "Pause and Close" ||
              (box->objectName() == "jobCancel" && button == box->primary)) {
            button->click();
            return;
          }
        box->reject();
      });
      reply.start();
      if (cancel) {
        QTest::mouseClick(center->findChild<QPushButton*>("jobcancel"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(child() && child()->text(1) == "Cancelled", waitMs);
      }
      QVERIFY(window.close());
    }
  }

  void jobCommands() {
    QTemporaryDir dir(root + "/job-commands-XXXXXX");
    auto lib = dir.filePath("library");
    initLibrary(lib);
    if (!storageWritable(lib)) return;
    QStringList ids;
    {
      auto catalog = am::catalog::Catalog::open(lib.toStdU16String());
      QVERIFY(catalog);
      using State = am::contracts::JobState;
      for (int i = 0; i < 3; ++i) {
        auto record = catalog->job_store().enqueue({"library.verify", R"({"level":"quick","include_trash":true})"});
        QVERIFY(record);
        ids << QString::fromStdString(record->job_id);
        auto& store = catalog->job_store();
        if (i == 2) {
          QVERIFY(store.transition(record->job_id, State::queued, State::running));
          QVERIFY(store.transition(record->job_id, State::running, State::failed));
        } else QVERIFY(store.transition(record->job_id, State::queued, State::paused));
      }
    }
    MainWindow w(startup(dir.path()));
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), waitMs);
    w.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(w.hasLibrary(), waitMs);
    auto* center = w.findChild<JobCenter*>();
    center->openCenter(ids[1]);
    auto* tree = center->findChild<QTreeWidget*>("jobTable");
    auto order = [&] {
      QStringList result;
      for (int i = 0; i < tree->topLevelItemCount(); ++i)
        result << tree->topLevelItem(i)->data(0, Qt::UserRole).toString();
      return result;
    };
    auto state = [&] { return order().join(", ") + w.findChild<QLabel*>("warning")->text(); };
    QTRY_VERIFY2_WITH_TIMEOUT(order() == ids && center->isActiveWindow(), qPrintable(state()), waitMs);
    // Enter in the search field has no button to press.
    for (auto* button : center->findChildren<QPushButton*>()) QVERIFY2(!button->autoDefault(), qPrintable(button->text()));
    for (int index : {0, 1}) {
      auto* more = center->findChild<QToolButton*>("jobMore");
      QVERIFY(more && more->menu());
      bool hit = false;
      QTimer::singleShot(0, more, [&] {
        auto* menu = more->menu();
        auto* item = menu->findChild<QAction*>(index ? "jobdown" : "jobup");
        hit = item && item->isEnabled() && menu->isVisible();
        if (hit) QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(item).center());
        else QTest::keyClick(menu, Qt::Key_Escape);
      });
      QTest::mouseClick(more, Qt::LeftButton);
      QVERIFY2(hit, qPrintable(QString::number(index) + " " + state()));
      ids.swapItemsAt(0, 1);
      QTRY_VERIFY2_WITH_TIMEOUT(!center->hasWork() && order() == ids, qPrintable(state()), waitMs);
    }
    center->openCenter(ids.last());
    auto* retry = center->findChild<QPushButton*>("jobretry");
    QVERIFY(retry);
    QTest::mouseClick(retry, Qt::LeftButton);
    QTRY_VERIFY2_WITH_TIMEOUT(!center->hasWork() && tree->currentItem() && tree->currentItem()->text(1) == "Succeeded",
                              qPrintable(state()), waitMs);
    tree->setFocus();
    QTest::keyClick(tree, Qt::Key_A, Qt::ControlModifier);
    QCOMPARE(tree->selectedItems().size(), 3);
    auto* cancel = center->findChild<QPushButton*>("jobcancel");
    QVERIFY(cancel && cancel->isEnabled());
    QCOMPARE(cancel->text(), "Cancel 2");
    QTimer::singleShot(0, center, [&] {
      auto* prompt = center->findChild<rules::Question*>("jobWarning");
      if (prompt) QTest::mouseClick(prompt->primary, Qt::LeftButton);
    });
    QTest::mouseClick(cancel, Qt::LeftButton);
    auto* report = center->findChild<QLabel*>("jobBatchResult");
    QTRY_VERIFY2_WITH_TIMEOUT(!center->hasWork() && report->text() == "2 completed · 0 failed" &&
        tree->findItems("Cancelled", Qt::MatchExactly, 1).size() == 2, qPrintable(state() + report->text()), waitMs);
    QVERIFY(w.close());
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
    QString removable;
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
        removable = job;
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
    std::atomic_bool initial = true, held = false;
    auto options = startup(dir.path());
    options.beforeInspect = [&] {
      if (initial.exchange(false)) return;
      held = true;
      polls.acquire();
      polls.release();
    };
    MainWindow window(options);
    auto unblock = qScopeGuard([&] { polls.release(); });
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.hasLibrary(), waitMs);
    // The library worker runs one task at a time, and the job subscription is queued
    // before the first poll. Once that poll is held, the initial subscription snapshot
    // has been posted: deliver it now, or it would rebuild the synthetic rows later.
    QTRY_VERIFY_WITH_TIMEOUT(held, waitMs);
    QApplication::processEvents();
    action(window, "view.pending")->trigger();
    action(window, "library.jobs")->trigger();
    auto* center = window.findChild<JobCenter*>();
    auto* tree = center->findChild<QTreeWidget*>("jobTable");
    auto* dock = window.findChild<QDockWidget*>("jobs");
    QTRY_VERIFY(tree->isVisible() && !tree->size().isEmpty() && dock->isVisible());
    auto* filters = center->findChild<QWidget*>("jobFilters");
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
    // Exercise the two result messages while the real subscription is held.
    auto resultNotice = [&](QString button, QString id, QString text, bool logged) {
      auto* command = center->findChild<QPushButton*>(button);
      QVERIFY2(command && command->isEnabled(), qPrintable(button));
      const auto before = window.messages.filter(text).size();
      bool seen = false;
      QObject lifetime;
      QTimer::singleShot(0, &lifetime, [&] {
        auto* notice = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
        QVERIFY(notice);
        auto close = qScopeGuard([notice] { if (notice->isVisible()) notice->reject(); });
        QCOMPARE(notice->objectName(), id);
        QCOMPARE(notice->text(), text);
        QCOMPARE(notice->choices->buttons().size(), 1);
        QCOMPARE(notice->cancelButton->text(), "Close");
        QTest::keyClick(notice->cancelButton, Qt::Key_Return);
        seen = !notice->isVisible();
      });
      QTest::mouseClick(command, Qt::LeftButton);
      QVERIFY(seen);
      QCOMPARE(window.messages.filter(text).size(), before + (logged ? 1 : 0));
    };
    add("missing", "library.backup", State::succeeded);
    center->apply(data, true);
    center->openCenter("missing");
    resultNotice("jobresult", "folderMissing", "The result folder is unavailable.", true);
    data.jobs = std::make_shared<JobSnapshot>();
    add("a", "library.backup", State::paused);
    add("b", "library.verify", State::queued);
    add("c", "features.build", State::queued);
    auto check = [&](State state, QStringList expected) {
      data.jobs->entries["b"].job.state = state;
      auto& row = data.jobs->entries["b"];
      if (state == State::needs_decision) row.decision = {{"kind", "probe"}, { "options", QJsonArray{"continue"} }};
      center->apply(data, true);
      center->openCenter("b");
      if (qEnvironmentVariableIsSet("AM_T146_SHOTS"))
        captureBackup(window, *center, "state-" + QString::number(int(state)));
      for (QString name : {"pause", "cancel", "up", "down", "resume", "Answer_continue", "retry", "remove", "result"}) {
        if (name == "up" || name == "down" || name == "remove") {
          auto* entry = center->findChild<QAction*>("job" + name);
          QCOMPARE(bool(entry), expected.contains(name));
          if (entry) QVERIFY(entry->isEnabled());
          continue;
        }
        auto* button = center->findChild<QPushButton*>("job" + name);
        QVERIFY2(bool(button) == expected.contains(name), qPrintable(name));
        if (button) QVERIFY(button->isEnabled() && !button->accessibleName().isEmpty());
      }
    };
    check(State::queued, {"pause", "cancel", "up", "down"});
    check(State::running, {"pause", "cancel"});
    bool stamped = false;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
      auto* item = tree->topLevelItem(i);
      if (item->data(0, Qt::UserRole) == "a")
        stamped = item->toolTip(2).contains(QRegularExpression(":\\d\\d:00"));
    }
    QVERIFY(stamped);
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
      const auto pix = tree->currentItem()->icon(1).pixmap(16, 16, mode).toImage();
      return matchesInk(pix, center->palette().color(role));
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
    QVERIFY(!center->findChild<QAction*>("jobremove")->isEnabled());
    QVERIFY(center->findChild<QLabel*>("jobNotice")->isVisible());
    data.readOnly = false;
    // A lock seen while this window was using the library is not a foreign
    // owner, and does not prove that a known foreign owner has left.
    data.locked = data.ownLock = true;
    center->apply(data, true);
    QVERIFY(center->writable() && center->findChild<QAction*>("jobremove")->isEnabled());
    data.ownLock = false;
    center->apply(data, true);
    QVERIFY(!center->writable() && !center->findChild<QAction*>("jobremove")->isEnabled());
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
    for (const auto& [bytes, unit] : std::vector<std::pair<double, QString>>{
             {0, "B"}, {9, "B"}, {999, "B"}, {1e3, "KB"}, {1e6, "MB"}, {1e9, "GB"}, {5e9, "GB"}}) {
      const auto label = dataSizeText(bytes);
      QVERIFY2(label.endsWith(unit) && !label.contains("e+", Qt::CaseInsensitive), qPrintable(label));
    }
    for (auto size : {QSize(1000, 680), QSize(640, 480)}) {
      for (QString theme : {QString("light"), QString("dark")}) {
        action(window, qPrintable("theme." + theme))->trigger();
        window.resize(size);
        QTRY_COMPARE(center->palette().window().color().lightness() < 128, theme == "dark");
        center->resize(size);
        window.resizeDocks({dock}, {170}, Qt::Vertical);
        center->apply(data, true);
        center->openCenter("tower");
        // Finish pending layout and palette changes before measuring the effect of a tick.
        QApplication::processEvents();
        QTRY_VERIFY(center->findChild<QPushButton*>("jobpause") &&
                    center->findChild<QPushButton*>("jobpause")->isVisible());
        auto* item = tree->currentItem();
        QVERIFY(item->parent() && item->parent()->isExpanded());
        const int pos = tree->verticalScrollBar()->value();
        emit events->jobEvent({am::jobs::EventKind::progress, tick, 2.0});
        QCOMPARE(item, tree->currentItem());
        QCOMPARE(pos, tree->verticalScrollBar()->value());
        QVERIFY(item->parent()->isExpanded());
        QCOMPARE(item->text(1), "23 of 41");
        QVERIFY(item->toolTip(1).contains("≈ 9 s"));
        auto* progressLabel = center->findChild<QLabel*>("jobProgressText");
        auto* more = center->findChild<QToolButton*>("jobMore");
        QVERIFY(progressLabel && more && more->menu());
        progressLabel->setSelection(3, 2);
        auto changed = tick;
        changed.progress.done = 24;
        emit events->jobEvent({am::jobs::EventKind::progress, changed, 2.0});
        QCOMPARE(progressLabel->selectedText(), "of");
        QCOMPARE(item->text(1), "24 of 41");
        auto* menu = more->menu();
        QString failure = "More did not open";
        QTimer probe;
        connect(&probe, &QTimer::timeout, menu, [&] {
          if (!menu->isVisible()) return;
          probe.stop();
          auto* before = tree->currentItem();
          const int offset = tree->verticalScrollBar()->value();
          emit events->jobEvent({am::jobs::EventKind::progress, tick, 2.0});
          if (!menu->isVisible()) failure = "More closed during the tick";
          else if (before != tree->currentItem() || before != item) failure = "Selection changed";
          else if (tree->verticalScrollBar()->value() != offset) failure = "Scroll changed during the tick";
          else if (item->text(1) != "23 of 41") failure = item->text(1);
          else failure.clear();
          QTest::keyClick(menu, Qt::Key_Escape);
        });
        probe.start();
        QTest::mouseClick(more, Qt::LeftButton);
        QVERIFY2(failure.isEmpty(), qPrintable(failure));
        progressLabel->setSelection(0, 0);
        QCOMPARE(tree->topLevelItem(3)->text(0), "Edit 2 assets · Tags, License");
        auto live = tick;
        for (const auto& [stage, caption] : std::vector<std::pair<std::string, QString>>{
                 {"compressing", "Writing"}, {"verifying", "Verifying"}, {"committing", "Finishing"}}) {
          live.progress = {1820000000, 1820000000, "bytes", stage};
          emit events->jobEvent({am::jobs::EventKind::progress, live, 3.7e7});
          QCOMPARE(item->text(1), caption);
        }
        live.progress = {380000000, 1820000000, "bytes", "reading"};
        emit events->jobEvent({am::jobs::EventKind::progress, live, 3.7e7});
        QVERIFY(item->text(1).startsWith("21% · ") && item->text(1).endsWith(" GB"));
        QVERIFY(item->toolTip(1).contains("MB/s") && !item->toolTip(1).contains("e+"));
        QTRY_VERIFY(tree->columnWidth(1) >= tree->fontMetrics().horizontalAdvance(item->text(1)));
        if (size.width() == 1000)
          QTRY_VERIFY(tree->columnViewportPosition(1) + tree->columnWidth(1) <= tree->viewport()->width());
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
        QCOMPARE(tree->currentItem()->text(0), "Import “Old Barn.zip”");
        QVERIFY(center->grab().save(shots + "/question" + suffix));
      }
    }
    if (qEnvironmentVariableIsSet("AM_T146_SHOTS")) {
      center->openCenter("tower");
      captureBackup(window, *center, "progress");
      captureBackup(window, window, "jobs-dock");
      center->openCenter("barn", true);
      captureBackup(window, *center, "answer");
    }
    filters->findChild<QToolButton*>("jobFilter4")->click();
    QCOMPARE(tree->topLevelItemCount(), 1);
    auto* older = center->findChild<QCheckBox*>();
    QVERIFY(older && older->isVisible());
    older->setChecked(true);
    QCOMPARE(tree->topLevelItemCount(), 2);
    if (qEnvironmentVariableIsSet("AM_T146_SHOTS")) captureBackup(window, *center, "history");
    auto& field = data.jobs->entries["license"];
    field.job.result_json = R"({"status":"completed_with_errors","rows":[{"asset_id":"1","outcome":"failed"}]})";
    field = describeJob(field.job);
    auto& tags = data.jobs->entries["tags"];
    tags.job.result_json = R"({"rows":[{"asset_id":"1","outcome":"changed"},{"asset_id":"2","outcome":"no_op"}]})";
    tags = describeJob(tags.job);
    center->apply(data, true);
    center->openCenter("@edit");
    QVERIFY(tree->currentItem()->text(1).contains("1 partially changed"));
    QVERIFY(!center->findChild<QPushButton*>("jobretry"));
    QVERIFY(center->findChild<QPushButton*>("jobselect")->isVisible());
    QVERIFY(center->findChild<QPushButton*>("jobresult")->isVisible());
    if (qEnvironmentVariableIsSet("AM_T146_SHOTS")) captureBackup(window, *center, "edit-problems");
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
    QTRY_COMPARE(tree->currentItem()->text(1), "Succeeded");
    QVERIFY(!center->hasWork());
    // A later read is authoritative, even if identical to the previous read.
    data.jobRevision = center->revision();
    center->apply(data, true);
    QCOMPARE(tree->currentItem()->text(1), "Running");
    QVERIFY(center->hasWork());
    data.jobs = std::make_shared<JobSnapshot>();
    add("failed", "import.run", State::failed);
    data.jobs->entries["failed"].decision = {{"kind", "am.import.run.child_decision"},
                                              {"options", QJsonArray{"retry", "inspect"}}};
    add("part", "import.asset", State::failed, R"({"original_name":"Wheel.zip"})", "failed");
    center->apply(data, true);
    center->openCenter("failed");
    QCOMPARE(center->findChild<QPushButton*>("jobretry")->text(), "Retry Failed");
    QCOMPARE(center->findChild<QLabel*>("jobPastQuestion")->text(), "A child import job requires a decision.");
    QCOMPARE(center->findChild<QLabel*>("jobPastOptions")->text(), "Retry, inspect");
    resultNotice("jobselect", "noMatches", "No matching assets are available in the catalog.", false);
    for (auto state : {State::queued, State::running}) {
      auto retry = data.jobs->entries["part"].job;
      retry.state = state;
      retry.attempt = state == State::running ? 2 : 1;
      retry.error_json = R"({"message_id":"am.import.source_changed","detail":"earlier failure"})";
      retry.result_json = R"({"status":"failed","warnings":["am.import.source_changed"]})";
      auto row = describeJob(retry);
      QVERIFY(!row.attention && row.warnings.isEmpty());
      data.jobs->entries["part"] = row;
      center->apply(data, true);
      center->openCenter("part");
      QVERIFY(!tree->currentItem()->toolTip(2).contains("Ended"));
      center->findChild<QAction*>("jobtechnical")->trigger();
      auto* tech = center->findChild<QDialog*>("jobTechnical");
      QVERIFY(tech);
      const auto content = tech->findChild<QPlainTextEdit*>()->toPlainText();
      QVERIFY(content.contains("Previous attempt 1") && content.contains("earlier failure"));
      tech->setObjectName({});
      tech->close();
    }
    data.jobs->entries["part"].job.state = State::cannot_continue_safely;
    add("another", "import.asset", State::failed, "{}", "failed");
    add("paused", "dev.probe", State::paused);
    add("waiting", "dev.probe", State::waiting_resources);
    add("done", "dev.probe", State::succeeded);
    center->apply(data, true);
    center->openCenter("part");
    QVERIFY(window.registry().find("jobs.retry"));
    QVERIFY(!center->findChild<QPushButton*>("retryImport"));
    tree->setFocus();
    QTest::keyClick(tree, Qt::Key_Down, Qt::ShiftModifier);
    QTRY_COMPARE(tree->selectedItems().size(), 2);
    auto* part = tree->currentItem();
    const auto hit = tree->visualItemRect(part).intersected(tree->viewport()->rect()).center();
    QCOMPARE(tree->itemAt(hit), part);
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::ControlModifier, hit);
    QTRY_COMPARE(tree->selectedItems().size(), 1);
    QTest::keyClick(tree, Qt::Key_A, Qt::ControlModifier);
    QTRY_COMPARE(tree->selectedItems().size(), 6);
    QCOMPARE(center->findChild<QPushButton*>("jobretry")->text(), "Retry 1");
    QCOMPARE(center->findChild<QPushButton*>("jobresume")->text(), "Resume 2");
    center->resize(640, 480);
    auto* cancelBatch = center->findChild<QPushButton*>("jobcancel");
    auto* moreBatch = center->findChild<QToolButton*>("jobMore");
    QVERIFY(cancelBatch && moreBatch);
    QTRY_VERIFY2_WITH_TIMEOUT(!cancelBatch->visibleRegion().isEmpty() && !moreBatch->visibleRegion().isEmpty(),
        qPrintable(QString("cancel y %1, More y %2, available %3").arg(cancelBatch->y()).arg(moreBatch->y())
                   .arg(cancelBatch->parentWidget()->height())), waitMs);
    if (qEnvironmentVariableIsSet("AM_T146_SHOTS")) captureBackup(window, *center, "multiple");
    QCOMPARE(center->findChild<QAction*>("jobremove")->text(), "Remove from History 1…");
    QStringList actions;
    QTimer::singleShot(0, tree, [&] {
      if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
        for (auto* entry : menu->actions())
          if (entry->isVisible() && entry->isEnabled()) actions << entry->text();
        menu->close();
      }
    });
    emit tree->customContextMenuRequested(hit);
    QVERIFY(actions.contains("Retry 1") && actions.contains("Resume 2"));
    int questions = 0;
    QTimer::singleShot(0, center, [&] {
      if (auto* question = qobject_cast<rules::Question*>(QApplication::activeModalWidget())) {
        ++questions;
        question->reject();
      }
    });
    QTest::mouseClick(center->findChild<QPushButton*>("jobcancel"), Qt::LeftButton);
    QCOMPARE(questions, 1);
    data.jobs->entries["paused"].job.priority = 10;
    center->apply(data, true);
    QCOMPARE(tree->selectedItems().size(), 6);
    center->openCenter("failed");
    QCOMPARE(center->findChild<QPushButton*>("jobretry")->text(), "Retry Failed");
    // The first selected row no longer exists. The second must still be removed.
    data.jobs = std::make_shared<JobSnapshot>();
    add("00000000-0000-4000-8000-000000009999", "dev.probe", State::cancelled);
    add(removable.toStdString(), "import.asset", State::cancelled);
    center->apply(data, true);
    tree->selectAll();
    auto* removeGroup = center->findChild<QAction*>("jobremove");
    QVERIFY(removeGroup);
    QCOMPARE(removeGroup->text(), "Remove from History 2…");
    QTimer confirm;
    connect(&confirm, &QTimer::timeout, center, [&] {
      if (auto* box = qobject_cast<rules::Question*>(QApplication::activeModalWidget())) {
        confirm.stop();
        box->primary->click();
      }
    });
    confirm.start();
    removeGroup->trigger();
    auto* summary = center->findChild<QLabel*>("jobBatchResult");
    QTRY_VERIFY_WITH_TIMEOUT(summary->text().contains("1 completed · 1 failed"), waitMs);
    QVERIFY(summary->text().contains('\n'));
    am::library::OpenOptions readOnly;
    readOnly.mode = am::library::Mode::read_only;
    auto library = am::catalog::Catalog::open(lib.toStdU16String(), readOnly);
    QVERIFY(library);
    auto removed = library->job_store().get(removable.toStdString());
    QVERIFY(removed && !*removed);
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
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    action(window, "view.jobs")->trigger();
    window.openLibrary(lib);
    QTRY_VERIFY_WITH_TIMEOUT(window.ready(), waitMs);
    auto* indicator = window.findChild<QToolButton*>("decisions");
    QVERIFY(indicator->isVisible());
    QCOMPARE(indicator->text(), "Needs an answer: 1");
    QTRY_VERIFY(indicator->isVisible() && !indicator->size().isEmpty());
    QTest::mouseClick(indicator, Qt::LeftButton);
    auto* center = window.findChild<JobCenter*>();
    QTRY_VERIFY(center->isVisible());
    QCOMPARE(center->findChild<QToolButton*>("jobFilter2")->isChecked(), true);
    QCOMPARE(center->findChild<QLabel*>("jobQuestion")->text(), "Continue the test job?");
    center->close();
    action(window,"view.pending")->trigger();
    auto* jobs = window.findChild<QDockWidget*>("jobs");
    auto* tree = jobs->findChild<QTreeWidget*>("activeJobs");
    QTRY_VERIFY(tree->isVisible());
    QCOMPARE(tree->topLevelItemCount(), 1);
    QCOMPARE(tree->topLevelItem(0)->text(1), "Continue the test job?");
    QVERIFY(tree->topLevelItem(0)->text(2).isEmpty());
    QVERIFY(jobs->titleBarWidget()->findChild<QPushButton*>("openJobCenter"));
    QCOMPARE(tree->topLevelItem(0)->text(0), "Test job");
    QVERIFY(qobject_cast<QPushButton*>(tree->itemWidget(tree->topLevelItem(0),3)));
    shot(window, "decisions");
    // The window stays open while another process enqueues a second decision.
    QCOMPARE(QProcess::execute(QCoreApplication::applicationFilePath(), {"--question", lib}), 0);
    QTRY_COMPARE_WITH_TIMEOUT(indicator->text(), QString("Needs an answer: 2"), 20000);
    QCOMPARE(tree->topLevelItemCount(), 2);
    // The panel fits its rows and grows with them up to the height set by dragging its border.
    window.resize(1200, 900);
    const auto fits = [&] { return tree->viewport()->height() >= tree->visualItemRect(tree->topLevelItem(tree->topLevelItemCount() - 1)).bottom(); };
    QTRY_VERIFY2_WITH_TIMEOUT(fits(), qPrintable(QString("viewport %1, rows %2, dock %3")
        .arg(tree->viewport()->height()).arg(tree->visualItemRect(tree->topLevelItem(1)).bottom()).arg(jobs->height())), waitMs);
    const int two = jobs->height();
    QVERIFY(two < 160);
    const auto drag = [&](int dy) {
      const QPoint from(jobs->geometry().center().x(), jobs->geometry().top() - 3), to = from + QPoint(0, dy);
      QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, from);
      QMouseEvent move(QEvent::MouseMove, to, window.mapToGlobal(to), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
      QCoreApplication::sendEvent(&window, &move);
      QTest::qWait(50);
      QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, to);
      QTest::qWait(50);
    };
    drag(-200);
    QCOMPARE(jobs->height(), two);  // There is nothing to show below the last row.
    QCOMPARE(QProcess::execute(QCoreApplication::applicationFilePath(), {"--question", lib}), 0);
    QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(), 3, 20000);
    QTRY_VERIFY(jobs->height() > two && fits());
    const int three = jobs->height();
    drag(three - two);
    QTRY_COMPARE(jobs->height(), two);
    QCOMPARE(QProcess::execute(QCoreApplication::applicationFilePath(), {"--question", lib}), 0);
    QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(), 4, 20000);
    QTest::qWait(100);
    QCOMPARE(jobs->height(), two);  // The user's height is the limit.
    qInfo() << "jobs panel" << two << three;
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
  application.setWindowIcon(icons::application());
#ifdef AM_GUI_CONTAINER
  const auto args = application.arguments();
  if (args.size() == 4 && args.at(1) == "--trash-fixture" &&
      QFile::exists(args.at(2) + ".gen.json") && args.at(2).startsWith(qEnvironmentVariable("AM_CATALOG_ROOT") + "/test-"))
    return libraryFixture(args.at(1), args.at(2), args.at(3));
  if (args.size() == 3 && (args.at(1) == "--interrupt-change" || args.at(1) == "--interrupt-batch" ||
                           args.at(1) == "--interrupt-job") &&
      args.at(2).startsWith(root + "/writer-stop-"))
    return libraryFixture(args.at(1), args.at(2));
  if (args.size() == 3 && (args.at(1) == "--owner" || args.at(1) == "--raw-owner" || args.at(1) == "--question"))
    return libraryFixture(args.at(1), args.at(2));
#endif
  GuiTest test;
  return QTest::qExec(&test, argc, argv);
}
#include "test_gui.moc"
