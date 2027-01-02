#include <QDateEdit>
#include "am/application/metadata_service.hpp"
#include "am/storage/db/sqlite.hpp"
#include "window.hpp"
#include "file_actions.hpp"
#include "album.hpp"
#include <utility>
#include <QSemaphore>
#include <QProgressBar>
#include "bulk_controller.hpp"
#include "restore_dialog.hpp"
#include "catalog.hpp"
#include "draft_queue.hpp"
#include "help.hpp"
#include "inspector.hpp"
#ifdef AM_WITH_RENDER3D
#include "model_panel.hpp"
#endif
#include "search.hpp"
#include "import_dialog.hpp"
#include "job_center.hpp"
#include "tag_manager.hpp"
#include <QtTest>
#include <QAccessible>
#include <QDialogButtonBox>
#include <QComboBox>
#include <QCheckBox>
#include <QDockWidget>
#include <QInputDialog>
#include <QLineEdit>
#include <QLayout>
#include <QHeaderView>
#include <QScopeGuard>
#include <QLabel>
#include <QListWidget>
#include <QMenuBar>
#include <QMenu>
#include <QMessageBox>
#include "window_rules.hpp"
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QTableView>
#include <QToolButton>
#include <QTranslator>
#include <QTreeWidget>
#include <QTextBrowser>

bool studioFixture(const QString&, const QString&);
bool storageWritable(const QString&);

namespace {
// Extend only the screen tour's synthetic library. Use distinct Maple owners
// so its synonym overlaps, and two owners have different spellings of PLA.
bool managerStudio(const QString& path) {
  if (!studioFixture(path, qEnvironmentVariable("AM_VIEWER_IMAGES"))) return false;
  const auto root = path.toStdU16String();
  using Filter = am::catalog::query::ManagerFilter;
  std::vector<std::string> ids;
  {
    auto reader = am::catalog::query::Service::open(root);
    if (!reader) return false;
    auto owners = reader->manager_assets({Filter::Kind::tags, {"maple"}});
    if (!owners || owners->active.size() < 3) return false;
    ids = std::move(owners->active);
  }
  am::library::OpenOptions options;
  options.capabilities.emplace();
  options.capabilities->mode = am::repository::StorageMode::full;
  options.capabilities->filesystem = "synthetic test volume";
  auto writer = am::catalog::Catalog::open(root, options);
  if (!writer) return false;
  am::metadata::Service service(*writer);
  auto add = [&](const std::string& id, const char* tag) {
    return service.execute({"tag", "add", id, {{"value", tag}}, {}, {}});
  };
  if (!add(ids[0], "Timber") || !add(ids[1], "PLA") || !add(ids[2], "pla") ||
      !service.execute({"tag", "merge", "Maple", {{"tags", {"Timber"}}}, {}, {}}) ||
      !service.execute({"category", "tree-set", "", {{"path", {"Furniture"}}}, {}, {}}) ||
      !service.execute({"tag", "dict-set", "Unused", {{"display", "Unused"}}, {}, {}})) return false;
  auto user = am::db::Connection::borrow(writer->library().database(am::library::DatabaseKind::userdata));
  return bool(user.exec(R"sql(INSERT INTO field_defs(field_id,schema_revision,name,type,scopes,definition_json,created_at,updated_at)
    VALUES('plugin:demo:shape',1,'Shape','plugin:demo:shape','["asset"]','{}','2026','2026'))sql"));
}

QString identity(QWidget* w) {
  return QString::fromLatin1(w->metaObject()->className()) + "/" + w->objectName();
}

struct Tour {
  Album album;
  const QString reviewTheme = qEnvironmentVariable("AM_MAIN_WINDOW_SHOTS");
  void snapshot(QWidget* widget, QString name) {
    if (reviewTheme.isEmpty()) return;
    QVERIFY(reviewTheme == "light" || reviewTheme == "dark");
    QDir folder(qEnvironmentVariable("AM_SCREEN_ROOT") + "/main-window/" + reviewTheme +
                QString::number(qRound(100 * widget->devicePixelRatioF())));
    QVERIFY(folder.mkpath("."));
    QVERIFY2(widget->grab().save(folder.filePath(name + ".png")), qPrintable(name));
  }
  void widths(MainWindow& w, const QString& name) {
    const auto old = w.size();
    const auto layout = w.saveState();
    for (auto size : {QSize(1920, 1080), QSize(1280, 800), QSize(880, 560)}) {
      w.resize(size);
      QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
      if (w.size() != size) w.resize(size);
      QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
      QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
      auto* bar = w.findChild<Catalog*>()->searchBar;
      const auto state = QString("%1 requested %2 actual %3 center %4 search %5 minimum %6")
          .arg(name).arg(size.width()).arg(w.width()).arg(bar->width()).arg(bar->edit->width())
          .arg(w.minimumWidth());
      // Large fonts raise the minimum height of the stacked side panels.
      const bool large = qEnvironmentVariableIsSet("AM_LARGE_FONT");
      const int height = large ? qMax(size.height(), w.minimumHeight()) : size.height();
      QVERIFY2(w.width() == size.width() && w.height() == height,
               qPrintable(state + QString(" height=%1 minimumHeight=%2").arg(w.height()).arg(w.minimumHeight())));
      if (large) qInfo() << "Large font" << name << w.size() << "search" << bar->edit->size();
      QVERIFY2(bar->edit->isVisible() && bar->edit->width() >= bar->edit->minimumSizeHint().width(), qPrintable(state));
      for (auto* b : bar->findChildren<QToolButton*>()) {
        if (!b->isVisible() || b->window() != &w || b->visibleRegion().isEmpty()) continue;
        const int x = b->mapTo(bar, QPoint()).x();
        QVERIFY2(x >= 0 && x + b->width() <= bar->width(), qPrintable(state + " " + b->objectName()));
      }
      snapshot(&w, name + QString::number(size.width()));
    }
    w.resize(old);
    w.restoreState(layout);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
  }
  QSet<QString> seen, captionIssues;
  void checkCaptions(QWidget* widget) {
    const auto check = [this](QString value) {
      value.remove('&');
      // The help link is a sentence. The separate viewer title is an asset name.
      if (value == "Press F1 for help." || value.endsWith(" — AM")) return;
      // Facet counters and review states after the dot are data.
      value = value.section(" · ", 0, 0).section(" — ", 0, 0).section(':', 0, 0);
      value.remove(QRegularExpression("“[^”]*”"));  // Names use the user's spelling.
      static const QSet<QString> minor{"to", "a", "in", "for", "of", "as", "from", "and", "or",
                                       "the", "an", "on", "with", "into"};
      static const QRegularExpression words("[A-Za-z]+(?:'[a-z]+)?");
      auto matches = words.globalMatch(value);
      bool first = true;
      while (matches.hasNext()) {
        const auto word = matches.next().captured();
        // "Any of", "All of" and "None of" introduce the conditions that follow.
        const bool lower = !first && (matches.hasNext() || word.compare("of", Qt::CaseInsensitive) == 0)
                           && minor.contains(word.toLower());
        if (word.front().isLower() != lower) captionIssues.insert(value);
        first = false;
      }
    };
    if (auto* menu = qobject_cast<QMenu*>(widget)) {
      for (auto* action : menu->actions())
        // The disabled reason in the axis menu is a sentence, not a command.
        if (action->isVisible() && !action->isSeparator() && action->objectName() != "axisReason") check(action->text());
    } else {
      if (widget->isWindow()) check(widget->windowTitle());
      if (auto* main = qobject_cast<QMainWindow*>(widget))
        for (auto* action : main->menuBar()->actions()) check(action->text());
      for (auto* b : widget->findChildren<QAbstractButton*>()) {
        if (b->window() != widget->window() || !b->isVisible()) continue;
        if (!qobject_cast<QPushButton*>(b) && !qobject_cast<QToolButton*>(b)) continue;
        // Query conditions, job state counters and arbitrary job answer keys are data.
        if (b->objectName() == "token" || b->objectName() == "decisions" ||
            b->objectName().startsWith("jobAnswer_")) continue;
        check(b->text());
      }
    }
  }
  QSet<QString> issues;
  int controls = 0, checkedButtons = 0, checkedLabels = 0;
  QSet<QString> layoutIssues;
  void geometry(QWidget* root, const QString& key) {
    int buttons = 0, labels = 0;
    for (QWidget* w : root->findChildren<QWidget*>()) {
      if (!w->isVisible() || w->window() != root->window() || w->visibleRegion().isEmpty()) continue;
      QString text;
      if (auto* b = qobject_cast<QAbstractButton*>(w)) {
        if (auto* tool = qobject_cast<QToolButton*>(b); tool && !tool->icon().isNull() &&
            tool->toolButtonStyle() == Qt::ToolButtonIconOnly) continue;
        text = b->text();
        if (text.isEmpty()) continue;
        ++buttons;
        const auto size = b->fontMetrics().size(Qt::TextShowMnemonic, text);
        if (b->width() < size.width() || b->height() < size.height())
          layoutIssues.insert(key + " button " + identity(b) + " " + text.left(48) +
                              QString(" needs %1x%2, has %3x%4").arg(size.width()).arg(size.height())
                                  .arg(b->width()).arg(b->height()));
      } else if (auto* label = qobject_cast<QLabel*>(w); label && !label->text().isEmpty()) {
        ++labels;
        const auto rect = label->contentsRect();
        if (rect.height() < label->fontMetrics().height() ||
            (label->wordWrap() && label->heightForWidth(label->width()) > label->height()) ||
            (!label->wordWrap() && label->textFormat() == Qt::PlainText &&
             label->fontMetrics().size(0, label->text()).width() > rect.width()))
          layoutIssues.insert(key + " label " + identity(label) + " " + label->text().left(48));
      }
    }
    checkedButtons += buttons;
    checkedLabels += labels;
  }


  void accessibility(QWidget* root, QString key) {
    // Include virtual children (menu actions, tabs and view cells) in the walk.
    QSet<QWidget*> exposed;
    QSet<QAccessibleInterface*> visited;
    auto walk = [&](auto&& self, QAccessibleInterface* node) -> void {
      if (!node || !node->isValid() || visited.contains(node) || node->state().invisible) return;
      visited.insert(node);
      auto* w = qobject_cast<QWidget*>(node->object());
      if (w && (w->window() != root->window() || !w->isVisible())) return;
      if (w) exposed.insert(w);
      const auto role = node->role();
      if (node->state().focusable || node->state().checkable || role == QAccessible::Button ||
          role == QAccessible::MenuItem || role == QAccessible::PageTab || role == QAccessible::EditableText) {
        ++controls;
        const auto id = key + " " + (w ? identity(w) : QString("virtual")) + " role=" + QString::number(int(role));
        if (role == QAccessible::NoRole) issues.insert(id + " no role");
        // Data cells may intentionally have an empty value. Check the view itself.
        if (role != QAccessible::StaticText && role != QAccessible::Cell && role != QAccessible::TreeItem && role != QAccessible::ListItem &&
            node->text(QAccessible::Name).trimmed().isEmpty())
          issues.insert(id + " unnamed");
      }
      for (int i = 0; i < node->childCount(); ++i) self(self, node->child(i));
    };
    walk(walk, QAccessible::queryAccessibleInterface(root));
    QVERIFY2(!visited.isEmpty(), qPrintable(key));
    QSet<QWidget*> chain;
    for (auto* w = root->nextInFocusChain(); w != root; w = w->nextInFocusChain()) {
      QVERIFY(!chain.contains(w));
      QCOMPARE(w->previousInFocusChain()->nextInFocusChain(), w);
      chain.insert(w);
    }
    for (auto* w : root->findChildren<QWidget*>()) {
      if (w->window() != root->window() || !w->isVisible() || !w->isEnabled() ||
          !(w->focusPolicy() & Qt::TabFocus) || w->focusProxy()) continue;
      QVERIFY2(chain.contains(w), qPrintable(identity(w)));
      if (!exposed.contains(w) && (w->property("jobId").isValid() || w->objectName() == "removeSource" ||
                                     w->objectName() == "removeAssetFile")) {
        // QTreeWidget exposes virtual cells in place of setItemWidget children.
        // Check the focusable button's own interface as well.
        walk(walk, QAccessible::queryAccessibleInterface(w));
        qInfo() << key << "cell button only exposed via direct query";
      }
      if (!exposed.contains(w)) issues.insert(key + " " + identity(w) + " absent");
    }
  }

  void visit(QWidget* w, QString key, QString state = "normal") {
    QVERIFY2(w && w->isVisible(), qPrintable(key));
    if (w->layout()) w->layout()->activate();
    checkCaptions(w);
    seen.insert(key);
    if (w->isWindow() && !qobject_cast<QDockWidget*>(w) && !qobject_cast<QMenu*>(w)) {
      w->activateWindow();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
      auto* initial = w->focusWidget();
      if (key == "new") QCOMPARE(initial, w->findChild<QLineEdit*>("newLibraryName"));
      if (key == "moveToTrash") QCOMPARE(initial, w->findChild<QPushButton*>("questionAction"));
      if (key == "restore" && state == "step 3")
        QVERIFY(initial != w->findChild<QPushButton*>("restoreCancel"));
      QWidget* first = nullptr;
      for (auto* t = w->nextInFocusChain(); t != w; t = t->nextInFocusChain()) {
        if (t->isVisible() && t->isEnabled() && (t->focusPolicy() & Qt::TabFocus) &&
            !t->focusProxy() && !t->visibleRegion().isEmpty()) { first = t; break; }
      }
      if (first) {
        first->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY2_WITH_TIMEOUT(first->hasFocus(), qPrintable(key), 30000);
        QVERIFY2(!first->visibleRegion().isEmpty(), qPrintable(key));
        const auto before = first->grab().toImage();
        QTest::keyClick(first, Qt::Key_Tab);
        auto* next = QApplication::focusWidget();
        QVERIFY2(next && next->window() == w && next->isVisible(), qPrintable(key));
        if (first != next && first->grab().toImage() == before)
          issues.insert(key + " no visible focus change " + identity(first));
        if (initial && (key == "new" || key == "restore" || key == "moveToTrash" || key == "openLibraryError"))
          initial->setFocus(Qt::TabFocusReason);
      }
    }
    accessibility(w, key);
    // A scroll area's viewport posts a second layout after the content changes.
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    geometry(w, key);
    if (QStringList{"start", "open", "openError", "openLibraryError", "builder", "groupMenu", "sizeMenu",
                    "sortMenu", "Facets", "safe", "navigation", "settingsGeneral", "Menu / Edit"}.contains(key))
      snapshot(w, QString(key).replace(" / ", "-") + "-" + state);
    album.capture(w, key, state);
  }

  void modal(QWidget& window, const char* command, QString key) {
    auto* action = window.findChild<QAction*>(command);
    auto* button = window.findChild<QPushButton*>(command);
    QVERIFY2((button && button->isEnabled()) || (action && action->isEnabled()), command);
    bool opened = false;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &window, [&] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      opened = true;
      if (key == "settings") {
        auto* pages = dialog->findChild<QListWidget*>();
        auto* stack = dialog->findChild<QStackedWidget*>();
        for (int i = 0; i < pages->count(); ++i) {
          pages->setCurrentRow(i);
          visit(dialog, static_cast<QScrollArea*>(stack->currentWidget())->widget()->objectName());
        }
      } else {
        visit(dialog, key);
        if (key == "builder") {
          auto* groups = dialog->findChild<QToolButton*>("addGroup");
          QVERIFY(groups && groups->menu());
          groups->menu()->popup(groups->mapToGlobal(QPoint()));
          visit(groups->menu(), "groupMenu");
          groups->menu()->close();
        }
      }
      if (key == "saveWorkspace" || key == "saveSearch") {
        dialog->findChild<QLineEdit*>("nameInput")->setText(key == "saveWorkspace" ? "Studio" : "Oak chairs");
        dialog->findChild<QPushButton*>("nameAction")->click();
      } else if (key == "bulk") {
        auto* field = dialog->findChild<QComboBox*>("editField");
        field->setCurrentIndex(field->findData("tags"));
        auto* op = dialog->findChild<QComboBox*>("editAction");
        op->setCurrentIndex(op->findData("add"));
        dialog->findChild<QLineEdit*>("editValue")->setText("Workshop");
        dialog->findChild<QPushButton*>("formSubmit")->click();
      } else dialog->reject();
    });
    timer.start(0);
    if (button) button->click(); else action->trigger();
    QVERIFY2(opened, command);
  }

  void submenus(QWidget* parent, QString prefix) {
    for (auto* action : parent->actions()) {
      auto* menu = action->menu();
      if (!menu || !action->isVisible()) continue;
      const auto path = prefix + " / " + action->text().remove('&');
      menu->popup(parent->mapToGlobal(QPoint()));
      if (!menu->isEmpty()) {
        QTRY_VERIFY_WITH_TIMEOUT(menu->isVisible(), 30000);
        visit(menu, path);
        submenus(menu, path);
      }
      menu->hide();
    }
  }

  void popup(QWidget* target, QPoint point, QString key, QStringList expected) {
    QVERIFY2(target, qPrintable(key));
    target->customContextMenuRequested(point);
    auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    QVERIFY2(menu, qPrintable(key));
    auto close = qScopeGuard([menu] { menu->hide(); });
    QStringList actual;
    for (auto* a : menu->actions()) {
      if (!a->isVisible()) continue;
      actual << (a->isSeparator() ? "|" : a->objectName().isEmpty() ? a->text() : a->objectName());
    }
    qInfo() << key << actual;
    QCOMPARE(actual, expected);
    visit(menu, "context-" + key);
    submenus(menu, "context-" + key);
  }

  void contextMenus(MainWindow& w, Catalog* c) {
    QTRY_VERIFY_WITH_TIMEOUT(c->searchBar->navigationReady && !c->searchBar->counting, 30000);
    const QStringList asset{"asset.open", "asset.new_window", "asset.edit_details",
                            "asset.add_files", "asset.mark", "asset.copy_id", "asset.export", "|", "asset.trash"};
    popup(c->table, c->table->visualRect(c->model->index(0, 0)).center(), "table", asset);
    auto* header = c->table->horizontalHeader();
    QStringList columns;
    for (int i = 0; i < AssetListModel::Columns; ++i)
      columns << c->model->headerData(i, Qt::Horizontal, Qt::DisplayRole).toString();
    columns << "Row Height";
    popup(header, {}, "columns", columns);
    c->setTable(false);
    QTRY_VERIFY_WITH_TIMEOUT(!c->cards->visualRect(c->model->index(0, 0)).isEmpty(), 30000);
    popup(c->cards, c->cards->visualRect(c->model->index(0, 0)).center(), "cards", asset);
    c->setTable(true);
    auto* files = c->inspector->files;
    for (int i = 0; i < files->topLevelItemCount(); ++i) {
      const auto type = files->topLevelItem(i)->text(1);
      QCOMPARE(type, type.toUpper());
    }
    QStringList copy{"Copy Name", "Copy Path", "Copy SHA-256"};
    if (files->topLevelItem(0)->data(0, Qt::UserRole).toInt() == 2) copy = QStringList{"Set as Cover", "|"} + copy;
    copy = QStringList{"asset.open_copy","Open With","|"} + copy;
    copy << "|" << "asset.add_files" << "asset.replace_file" << "asset.remove_file";
    auto* picture = files->currentItem();
    QVERIFY(picture);
    popup(files, files->visualItemRect(files->topLevelItem(0)).center(), "files", copy);
    // A context click outside the selection now also switches Preview.
    if (files->currentItem() != picture) {
      files->scrollToItem(picture);
      QTest::mouseClick(files->viewport(), Qt::LeftButton, {}, files->visualItemRect(picture).center());
      auto* canvas = c->inspector->preview->findChild<QWidget*>("imageCanvas");
      QVERIFY(canvas);
      QTRY_VERIFY2_WITH_TIMEOUT(files->currentItem() == picture && !canvas->isHidden(),
          qPrintable(QString("Preview after file menu, row %1, hidden %2")
                         .arg(files->currentIndex().row()).arg(canvas->isHidden())), 90000);
    }
    popup(w.findChild<QWidget*>("previewOptions"), {}, "previewTitle",
          {"Fit / 1:1", "Background", "|", "Preview Settings…"});
    popup(c->inspector->preview, {}, "preview", {"Fit / 1:1", "Background", "|", "asset.open"});
#ifdef AM_WITH_RENDER3D
    auto* panel = c->inspector->preview->findChild<ModelPanel*>();
    QVERIFY(panel);
    auto* axes = panel->axisMenu;
    // The image fixture has no active model. Exercise the popup as it appears
    // from an enabled axis button, then restore the fixture's disabled state.
    auto* axisButton = qobject_cast<QToolButton*>(axes->parentWidget());
    QVERIFY(axisButton);
    const bool enabled = axisButton->isEnabled();
    axisButton->setEnabled(true);
    auto restoreAxis = qScopeGuard([axisButton, enabled] { axisButton->setEnabled(enabled); });
    axes->popup(c->inspector->preview->mapToGlobal(QPoint()));
    QTRY_VERIFY_WITH_TIMEOUT(axes->isVisible(),30000);
    QVERIFY2(axes->isEnabled(), "Model axis popup is disabled");
    visit(axes,"context-preview","model up axis");
    axes->hide();
#endif
    popup(w.findChild<QWidget*>("assetDetails"), {}, "heading", {"Copy Value"});
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("row-title"), 30000);
    popup(w.findChild<QWidget*>("row-title"), {}, "field", {"Copy Value"});
    if (auto* tags = w.findChild<QWidget*>("row-tags")) {
      for (auto* chip : tags->findChildren<QLabel*>())
        if (chip->contextMenuPolicy() == Qt::CustomContextMenu) {
          popup(chip, {}, "chip", {"manageValue"});
          break;
        }
    }
    for (auto name : {"navigation", "details", "jobs"})
      QCOMPARE(w.findChild<QDockWidget*>(name)->contextMenuPolicy(), Qt::PreventContextMenu);
    auto* tree = c->searchBar->tree;
    auto* library = tree->topLevelItem(0);
    popup(tree, tree->visualItemRect(library).center(), "library",
          {"Make Current", "library.rename", "Properties", "Show in Folder", "|", "Disconnect…"});
    for (auto name : {"Tags", "Categories", "Formats"}) {
      auto* parent = tree->findItems(name, Qt::MatchRecursive | Qt::MatchExactly).value(0);
      QVERIFY(parent && parent->childCount());
      parent->setExpanded(true);
      auto* item = parent->child(0);
      tree->scrollToItem(item);
      if (QString(name) == "Formats") QCOMPARE(item->text(0), item->text(0).toUpper());
      QStringList actions{"search.copy"};
      if (QString(name) != "Formats") actions << "|" << "manageValue";
      popup(tree, tree->visualItemRect(item).center(), name, actions);
    }
  }

  void jobMenu(QTreeWidget* tree, QString key) {
    QTRY_VERIFY_WITH_TIMEOUT(tree->topLevelItemCount() && tree->isVisible(), 30000);
    auto* item = tree->topLevelItem(0);
    tree->scrollToItem(item);
    QTimer timer;
    timer.setSingleShot(true);
    bool shown = false;
    QObject::connect(&timer, &QTimer::timeout, tree, [&] {
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      QVERIFY(menu);
      auto close = qScopeGuard([menu] { menu->close(); });
      shown = true;
      QStringList entries;
      for (auto* a : menu->actions())
        if (a->isVisible() && !a->isSeparator()) entries << a->objectName();
      QCOMPARE(entries, QStringList{"jobs.cancel"});
      visit(menu, "context-" + key);
    });
    timer.start(0);
    tree->customContextMenuRequested(tree->visualItemRect(item).center());
    QVERIFY(shown);
  }
  void offlineHelp(MainWindow& w, HelpWindow* guide) {
    QFile coverage(QFINDTESTDATA("help_coverage.txt"));
    QVERIFY(coverage.open(QIODevice::ReadOnly));
    auto* browser = guide->findChild<QTextBrowser*>();
    QVERIFY(browser && !browser->openExternalLinks());
    QSet<QString> mapped;
    while (!coverage.atEnd()) {
      const auto fields = QString::fromUtf8(coverage.readLine()).trimmed().split('|');
      QCOMPARE(fields.size(), 3);
      const auto page = "gui/" + fields[0] + ".md";
      guide->visit(page);
      QCOMPARE(guide->location(), page);
      const auto body = browser->toPlainText();
      QVERIFY2(body.contains(fields[1], Qt::CaseInsensitive), qPrintable(page + " / " + fields[1]));
      if (fields[0] == "backup")
        for (auto term : {"Replace", "Keep both", "Skip", "Restore incomplete", "Copy Losses"})
          QVERIFY2(body.contains(term), term);
      if (fields[0] == "trash")
        for (auto term : {"Empty Trash", "Cancel", "permanent deletion", "backup"})
          QVERIFY2(body.contains(term), term);
      for (const auto& id : fields[2].split(' ', Qt::SkipEmptyParts)) {
        QVERIFY2(!mapped.contains(id), qPrintable(id));
        mapped.insert(id);
      }
    }
    for (const auto* cmd : w.registry().all())
      QVERIFY2(mapped.contains(QString::fromStdString(cmd->id)), cmd->id.c_str());
    QFile windows(QFINDTESTDATA("screens.tsv"));
    QVERIFY(windows.open(QIODevice::ReadOnly));
    while (!windows.atEnd()) {
      const auto key = QString::fromUtf8(windows.readLine()).section('\t', 0, 0);
      QVERIFY2(mapped.contains(key), qPrintable(key));
    }
    qInfo() << "Offline help:" << w.registry().all().size() << "commands";
  }

  void restore(MainWindow& w, const QTemporaryDir& dir, const QString& lib) {
    QVERIFY(QDir().mkpath(dir.filePath("copies")));
    am::backup::BackupOptions settings;
    settings.storage.capabilities.emplace();
    settings.storage.capabilities->mode = am::repository::StorageMode::full;
    auto copy = am::backup::create(lib.toStdU16String(), dir.filePath("copies").toStdU16String(), settings);
    QVERIFY2(copy, copy ? "" : copy.error().message_id.c_str());
    w.findChild<QAction*>("library.restore")->trigger();
    auto* wizard = w.findChild<RestoreDialog*>();
    QVERIFY(wizard);
    auto* next = wizard->findChild<QPushButton*>("restoreNext");
    auto* pages = wizard->findChild<QStackedWidget*>("restoreSteps");
    QCOMPARE(pages->count(), 4);
    visit(wizard, "restore", "empty");
    wizard->findChild<QLineEdit*>("restoreSource")->setText(QString::fromStdString(copy->value.at("path").get<std::string>()));
    for (int i = 0; i < pages->count(); ++i) {
      QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(), i, 30000);
      if (!i) {
        auto* check = wizard->findChild<QPushButton*>("verifyBackup");
        QTRY_VERIFY2_WITH_TIMEOUT(check->isEnabled(), qPrintable(check->toolTip()), 90000);
        visit(wizard, "restore", "before check");
        QTest::keyClick(check, Qt::Key_Space);
      }
      if (i == 1) wizard->findChild<QLineEdit*>("restoreDestination")->setText(dir.filePath("Restored"));
      QTRY_VERIFY_WITH_TIMEOUT(next->isEnabled(), 30000);
      if (!i) QVERIFY(wizard->findChild<QLabel*>("restoreInfo")->text().contains("Design studio"));
      visit(wizard, "restore", QString("step %1").arg(i + 1));
      if (i + 1 < pages->count()) next->click();
    }
    wizard->findChild<QPushButton*>("restoreCancel")->click();
  }

  void dictionary(TagManager* manager, const QString& tab) {
    auto* tree = manager->findChild<QTreeView*>("managerList");
    auto* model = tree->model();
    auto status = [&] { return manager->findChild<QLabel*>("managerStatus")->text(); };
    QTRY_VERIFY2_WITH_TIMEOUT(model->rowCount() > 0, qPrintable(tab + " " + status()), 90000);
    auto select = [&](QString label) {
      auto items = model->match(model->index(0, 0), Qt::DisplayRole, label, 1, Qt::MatchExactly);
      QVERIFY2(!items.empty(), qPrintable(tab + " " + label));
      tree->setCurrentIndex(items.first());
    };
    if (tab == "Tags") select("Maple");
    if (tab == "Categories") { select("Furniture"); tree->expandAll(); }
    if (tab == "Fields") {
      for (int i = 1; i < model->rowCount(); ++i) {
        auto a = model->index(i - 1, 0).data().toString();
        auto b = model->index(i, 0).data().toString();
        const int order = a.compare(b, Qt::CaseInsensitive);
        QVERIFY2(order < 0 || (!order && a <= b), qPrintable(a + " / " + b));
      }
      select("Shape");
      QVERIFY(manager->findChild<QLabel*>("managerOwners")->text().contains("view only"));
      QVERIFY(!manager->findChild<QPushButton*>("renameField")->isVisible());
      visit(manager, tab, "plugin");
      select("enum");
    }
    if (QTest::currentTestFailed()) return;
    auto* show = manager->findChild<QPushButton*>("showAssets");
    if (tab == "Tags") {
      // Timber and Maple share one owner. Adding direct counts would give seven.
      QTRY_COMPARE_WITH_TIMEOUT(show->text(), "Show 6 Assets", 90000);
    }
    visit(manager, tab);
    auto menuFor = [&](QWidget* view, QString key) {
      view->setFocus();
      QTest::keyClick(view, Qt::Key_F10, Qt::ShiftModifier);
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      QVERIFY2(menu, qPrintable(key));
      visit(menu, key);
      QTest::keyClick(menu, Qt::Key_Escape);
    };
    menuFor(tree, "managerMenu-" + tab);
    auto* more = manager->findChild<QPushButton*>(tab == "Tags" ? "tagMore" :
                                                tab == "Categories" ? "categoryMore" : "fieldMore");
    QVERIFY(more && more->isVisible() && more->menu());
    more->setFocus();
    QTest::keyClick(more, Qt::Key_Down);
    QTRY_VERIFY2_WITH_TIMEOUT(more->menu()->isVisible(), qPrintable(tab + status()), 30000);
    visit(more->menu(), "more-" + tab);
    QTest::keyClick(more->menu(), Qt::Key_Escape);
    auto* search = manager->findChild<QLineEdit*>("managerSearch");
    QVERIFY2(tree->width() * 5 >= manager->width() * 2, qPrintable(tab + " " +
             QString::number(tree->width()) + "/" + QString::number(manager->width())));
    search->setFocus();
    auto form = [&](const char* command, QString key) {
      auto* button = manager->findChild<QPushButton*>(command);
      QVERIFY2(button && button->isEnabled(), command);
      bool entered = false;
      QTimer timer;
      timer.setSingleShot(true);
      QObject::connect(&timer, &QTimer::timeout, manager, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        entered = true;
        auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
        visit(dialog, key);
        if (key == "category") {
          QTest::keyClick(dialog->findChild<QPushButton*>("moreOptions"), Qt::Key_Space);
          auto* input = dialog->findChild<QLineEdit*>("categoryName");
          QTest::keyClicks(input, "Chairs/Stools");
          QVERIFY(dialog->findChild<QLabel*>("categoryPreview")->text().endsWith(" / Chairs/Stools"));
          visit(dialog, key, "options");
          QTimer::singleShot(0, dialog, [&] {
            auto* picker = QApplication::activeModalWidget();
            visit(picker, "chooseInside");
            QTest::keyClick(picker, Qt::Key_Escape);
          });
          QTest::keyClick(dialog->findChild<QPushButton*>("chooseCategory"), Qt::Key_Space);
        } else if (key == "replaceTag") {
          auto* input = dialog->findChild<QLineEdit*>("tagDestination");
          input->setText("MAPLE");
          QTest::keyClick(input, Qt::Key_Return);
          visit(dialog, key, "same-tag");
        } else if (key == "addField") {
          auto* type = dialog->findChild<QComboBox*>("fieldType");
          type->setCurrentIndex(type->findData("decimal"));
          dialog->findChild<QLineEdit*>("fieldName")->setText("Width");
          dialog->findChild<QLineEdit*>("fieldMeasures")->setText("Length");
          dialog->findChild<QLineEdit*>("fieldUnit")->setText("mm");
          visit(dialog, key, "number");
          type->setCurrentIndex(type->findData("enum"));
          QTest::keyClick(dialog->findChild<QPushButton*>("moreOptions"), Qt::Key_Space);
          visit(dialog, key, "list");
        }
        QTest::keyClick(dialog, Qt::Key_Escape);
      });
      if (!button->isVisible()) {
        tree->setFocus();
        QTest::keyClick(tree, Qt::Key_F10, Qt::ShiftModifier);
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        QVERIFY(menu);
        for (int i = 0; i < menu->actions().size(); ++i) {
          QTest::keyClick(menu, Qt::Key_Down);
          if (menu->activeAction() && menu->activeAction()->objectName() == command) break;
        }
        QVERIFY(menu->activeAction());
        QCOMPARE(menu->activeAction()->objectName(), command);
        timer.start(0);
        QTest::keyClick(menu, Qt::Key_Return);
      } else {
        button->setFocus();
        timer.start(0);
        QTest::keyClick(button, Qt::Key_Space);
      }
      QVERIFY2(entered, command);
    };
    if (tab == "Tags") {
      form("tagDisplay", "spelling");
      form("tagUnlink", "unlink");
      form("tagRemove", "removeTag");
      form("replaceTags", "replaceTag");
      select("Timber");
      QTRY_COMPARE_WITH_TIMEOUT(show->text(), "Show 6 Assets", 90000);
      visit(manager, tab, "synonym");
      select("PLA");
      visit(manager, tab, "mixed");
      form("unifyTags", "unifySpelling");
      tree->setFocus();
      QTest::keyClick(tree, Qt::Key_Down, Qt::ShiftModifier);
      auto* title = manager->findChild<QLabel*>("managerDetails");
      QTRY_VERIFY2_WITH_TIMEOUT(title->text().contains("2 tags selected ·"), qPrintable(title->text() + status()), 90000);
      visit(manager, tab, "multiple");
      form("replaceTags", "replaceMain");
    } else if (tab == "Categories") {
      tree->expandAll();
      form("categoryAdd", "category");
      form("categoryEdit", "editCategory");
      form("categoryMove", "move");
      tree->setFocus();
      QTest::keyClick(tree, Qt::Key_Down);
      QCOMPARE(tree->currentIndex().data().toString(), "Seats");
      QTimer::singleShot(0, manager, [&] {
        auto* dialog = QApplication::activeModalWidget();
        QVERIFY(dialog);
        auto* name = dialog->findChild<QLineEdit*>("categoryName");
        name->setText("Furniture");
        dialog->findChild<QLineEdit*>("categoryInside")->setText("Top level");
        QTimer::singleShot(0, dialog, [&] {
          auto* merge = QApplication::activeModalWidget();
          QVERIFY(merge);
          visit(merge, "merge");
          QTest::keyClick(merge, Qt::Key_Escape);
        });
        QTest::keyClick(name, Qt::Key_Return);
        QTest::keyClick(dialog, Qt::Key_Escape);
      });
      QTest::keyClick(manager->findChild<QPushButton*>("categoryMove"), Qt::Key_Space);
    } else {
      form("defineField", "addField");
      form("renameField", "renameField");
      form("undefineField", "removeField");
      form("addOption", "addOption");
      menuFor(manager->findChild<QListWidget*>("fieldOptions"), "optionMenu");
      form("deprecateOption", "deprecate");
    }
  }

  void run() {
    if (qEnvironmentVariableIsSet("AM_LARGE_FONT")) {
      auto font = QApplication::font();
      font.setPointSizeF(font.pointSizeF() > 0 ? font.pointSizeF() * 1.5 : 18.);
      QApplication::setFont(font);
    }
    QTemporaryDir dir(qEnvironmentVariable("AM_SCREEN_ROOT") + "/tour-XXXXXX");
    QVERIFY(dir.isValid());
    auto lib = dir.filePath("Design studio");
    QVERIFY(managerStudio(lib));
    QSemaphore scanning, resume;
    WindowOptions options{dir.path(), dir.filePath("config"), false, {}, {}};
    options.configureImport = [&](auto& request) {
      auto observe = request.on_progress;
      request.on_progress = [&, observe, token = request.stop, once = true](const auto& progress) mutable {
        observe(progress);
        if (!std::exchange(once, false)) return;
        scanning.release();
        std::stop_callback stop(token, [&] { resume.release(); });
        resume.acquire();
      };
    };
    MainWindow w(options);
    w.resize(1280, 800);
    w.show();
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), 30000);
    auto invoke = [&](const char* id) {
      auto* action = w.findChild<QAction*>(id);
      QVERIFY2(action && action->isEnabled(), id);
      action->trigger();
    };
    invoke((reviewTheme == "dark" || album.profile.startsWith("dark")) ? "theme.dark" : "theme.light");
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), 30000);
    QCOMPARE(w.devicePixelRatioF(), qEnvironmentVariable("QT_SCALE_FACTOR", "1").toDouble());
    visit(&w, "start", "empty");
    modal(w, "file.open", "open");
    modal(w, "file.settings", "settings");
    {
      programs::Hooks hooks;
      hooks.search = [](QString, std::stop_token) { return QList<programs::Match>{{"Test","/demo",{"stl"}}}; };
      programs::Picker picker(&w,hooks);
      picker.show();
      visit(&picker,"applicationPicker");
      picker.hide();
      app::Applications apps;
      apps.programs.push_back({"test", "Slicer", "/demo/slicer"});
      apps.programs.push_back({"edit", "Editor", "/demo/editor"});
      apps.assignments["obj"] = {"edit", "test"};
      apps.assignments["stl"] = {"test"};
      programs::Types types(&w,apps,"test");
      types.show();
      visit(&types,"applicationTypes");
    }
    modal(w, "workspace.save", "saveWorkspace");
    QTRY_VERIFY_WITH_TIMEOUT(w.ready(), 30000);
    modal(w, "workspace.rename", "renameWorkspace");
    modal(w, "workspace.switch", "switch");
    modal(w, "workspace.delete", "deleteWorkspace");
    // Reuse the real widget with synthetic inputs for states that would
    // otherwise require a running job, a second library or destructive edits.
    auto sample = [&](QString key, QString title, QString question, QStringList notes, QString action,
                      QString cancel = {}, rules::Question::Default initial = rules::Question::Cancel,
                      QString other = {}) {
      rules::Question box(&w, key, title, question, notes, action, cancel, initial, other);
      box.show();
      visit(&box, key, "sample");
      box.reject();
    };
    sample("replaceFirst", "Change First Application", "Use Slicer first for OBJ instead of Editor?",
           {"Editor will still be able to open these files."}, "Replace");
    sample("disconnect", "Disconnect Library", "Disconnect library “Design studio”?",
           {"It will be removed from your library list. Its files will stay on disk."}, "Disconnect");
    sample("merge", "Merge Branches", "Merge “Chairs” into “Furniture”?",
           {"The destination contains 6 assets. Duplicate paths will be removed. You can review the changes first."}, "Merge…");
    sample("removeTag", "Remove from Dictionary", "Remove “Acacia” from the dictionary?",
           {"Its synonym links will also be removed. Asset files stay unchanged."}, "Remove");
    sample("trashConfirm", "Empty Trash", "Permanently delete 2 assets (2.00 KB, 2,000 bytes)?",
           {"Unwritten changes to 2 assets will be discarded.", "This cannot be undone."}, "Empty Trash");
    sample("unsaved", "Unsaved Changes", "Write changes to these assets?",
           {"“Oak chair”", "“Pine table”", "Write saves the changes to the assets. Discard removes the drafts."},
           "Write", "Cancel", rules::Question::Cancel, "Discard");
    sample("unwritten", "Unwritten Changes", "Write changes to 2 selected assets before continuing?",
           {"Assets whose changes cannot be written will be skipped."}, "Write and Continue");
    sample("claim", "Supporting Claim", "Replace the value in “Oak chair”?",
           {"Title · Chair", "The supporting claim will be removed."}, "Replace");
    sample("stopRestore", "Stop and Close", "Stop the current restore operation at the next safe point?",
           {"Individual assets already restored will stay in the library."}, "Stop and Close", "Stay");
    sample("bulkRetryQuestion", "Retry Failed", "Retry changes on 1 asset?",
           {"Tags · Add “Workshop” · 1 asset"}, "Retry Failed");
    sample("jobWarning", "Remove from History", "Remove 3 jobs from history?",
           {"Saved files will stay in place.", "Running the same import plan again can create duplicate assets."}, "Remove");
    sample("jobCancel", "Cancel Job", "Cancel the remaining work for “Import assets”?",
           {"2 imported assets stay in the library."}, "Cancel Job", "Keep Running");
    sample("clearHistory", "Clear Finished Jobs", "Remove 4 finished jobs from history?",
           {"Imports and jobs with errors will stay."}, "Remove");
    sample("closeJobs", "Active Jobs", "Jobs in “Design studio” — 2 running.",
           {"Paused work returns to the queue next time you open the library for writing. Changes already saved stay in place.",
            "After a pause, copying starts over from a new snapshot. Published backups stay intact."},
           "Pause and Close", "Stay", rules::Question::Primary, "Wait and Close");
    modal(w, "tools.palette", "palette");
    modal(w, "help.about", "about");
    auto show = [&](const char* command, const char* name, QString key) {
      invoke(command);
      auto* screen = w.findChild<QWidget*>(name);
      QVERIFY2(screen, command);
      if (key == "properties") {
        auto* size = screen->findChild<QLabel*>("librarySize");
        QTRY_VERIFY2_WITH_TIMEOUT(size && size->property("complete").toBool(), qPrintable(screen->windowTitle()), 90000);
      }
      visit(screen, key);
      screen->close();
    };
    show("library.new", "newLibraryDialog", "new");
    const bool writable = storageWritable(lib);
    if (writable) restore(w, dir, lib);
    else show("library.restore", "restoreDialog", "restore");
    show("help.history", "messageHistory", "history");
    w.statusBar()->showMessage("ZIP saved.");
    invoke("help.history");
    auto* history = w.findChild<QDialog*>("messageHistory");
    visit(history, "history", "messages");
    history->close();
    invoke("help.diagnostics");
    auto* diagnostics = w.findChild<QWidget*>("exportDiagnostics");
    QVERIFY(diagnostics);
    auto* files = diagnostics->findChild<QListWidget*>("diagnosticFiles");
    QTRY_VERIFY2_WITH_TIMEOUT(files && files->count(),
                              qPrintable(diagnostics->findChild<QLabel*>("diagnosticResult")->text()), 60000);
    visit(diagnostics, "diagnostics");
    diagnostics->close();
    invoke("help.guide");
    auto* guide = w.findChild<HelpWindow*>();
    QTRY_VERIFY_WITH_TIMEOUT(guide && !guide->location().isEmpty(), 30000);
    visit(guide, "help");
    if (w.devicePixelRatioF() == 1 && !qEnvironmentVariableIsSet("AM_LARGE_FONT")) offlineHelp(w, guide);
    guide->close();
    const auto emptyFolder = dir.filePath("Empty");
    QVERIFY(QDir().mkpath(emptyFolder));
    w.openLibrary(emptyFolder);
    QTRY_VERIFY_WITH_TIMEOUT(w.ready() && w.findChild<QAction*>("file.error")->isEnabled(), 30000);
    auto* problem = w.findChild<rules::Question*>("openLibraryError");
    QVERIFY(problem);
    visit(problem, "openLibraryError");
    if (!reviewTheme.isEmpty()) {
      QTimer::singleShot(0, problem, [&] {
        auto* info = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
        QVERIFY(info);
        snapshot(info, "nested-details");
        QTest::keyClick(info, Qt::Key_Escape);
      });
      QTest::mouseClick(problem->alternative, Qt::LeftButton);
    }
    problem->reject();
    visit(&w, "start", "error");
    modal(w, "file.error", "openError");
    const auto palette = QApplication::palette();
    { MainWindow safe({dir.path(), dir.filePath("safe"), true, {}, {}});
      safe.show();
      QTRY_VERIFY_WITH_TIMEOUT(safe.ready(), 30000);
      QApplication::setPalette(palette);
      rules::refreshViews();
      visit(&safe, "safe");
    }
    if (writable) QCOMPARE(QProcess::execute(QCoreApplication::applicationFilePath(), {"--question", lib}), 0);
    w.openLibrary(lib);
    auto* c = w.findChild<Catalog*>();
    QTRY_VERIFY_WITH_TIMEOUT(c->model->rowCount() == 36 && c->searchBar->navigationReady, 30000);
    {
      const auto row = c->model->row(0);
      QTRY_VERIFY_WITH_TIMEOUT(c->model->cover(0) && !c->model->cover(0)->image.isNull(), 30000);
      QCOMPARE(c->model->index(0, AssetListModel::Files).data().toString(), QLocale().toString(row.files));
      QCOMPARE(c->model->index(0, AssetListModel::Size).data().toString(), row.sizeText());
      QCOMPARE(dataSizeText(1), QString("1 B"));
      QCOMPARE(dataSizeText(1200000), QString("1.20 MB"));
      QCOMPARE(dataSizeText(1800000000, 900000000), QString("0.90 of 1.80 GB"));
      const auto local = QDateTime::fromString(row.created, Qt::ISODateWithMs).toLocalTime();
      QVERIFY(local.isValid());
      const auto added = QLocale().toString(local, QLocale::ShortFormat);
      QCOMPARE(c->model->index(0, AssetListModel::Added).data().toString(), added);
      QVERIFY(c->model->index(0, 0).data(Qt::AccessibleTextRole).toString().contains(added));
      QSignalSpy painted(c->inspector, &Inspector::frameReady);
      c->selection->setCurrentIndex(c->model->index(0, 0), QItemSelectionModel::ClearAndSelect);
      QTRY_VERIFY_WITH_TIMEOUT(!painted.isEmpty(), 30000);
      QTRY_VERIFY_WITH_TIMEOUT(c->inspector->files->topLevelItemCount(), 30000);
      QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QWidget*>("section-properties"), 30000);
      auto* details = w.findChild<QDockWidget*>("details");
      auto hasValue = [&](const QString& text) {
        for (auto* label : details->findChildren<QLabel*>()) if (label->text() == text) return true;
        return false;
      };
      QVERIFY(hasValue(localTime(row.created)));
      const auto stamp = c->model->index(0, AssetListModel::Added).data(Qt::ToolTipRole).toString();
      QVERIFY(stamp.contains(QLocale().toString(local.time(), "HH:mm:ss")));
      for (auto* label : details->findChildren<QLabel*>()) {
        if (label->text().contains(local.toString("yyyy-MM-dd HH:mm")))
          QCOMPARE(label->text(), added);
      }
      for (int i = 0; i < c->inspector->files->topLevelItemCount(); ++i) {
        const auto size = c->inspector->files->topLevelItem(i)->text(2);
        QVERIFY2(size.endsWith("B") && !size.contains("<0.01 KB"), qPrintable(size));
      }
      QVERIFY(hasValue(row.sizeText()));
    }
    auto* asset = new NewAsset(w.findChild<FileActions*>());
    asset->open();
    visit(asset, "newAsset");
    asset->title->setText("Cabinet");
    QTimer::singleShot(0, asset, [&, asset] {
      auto* box = asset->findChild<rules::Question*>("discardAsset");
      visit(box, "discardAsset");
      box->reject();
    });
    asset->reject();
    asset->title->clear();
    asset->reject();
    auto* removal = FileActions::confirmation(&w, "Remove File", "Remove “front.png” from “Cabinet”?",
                                               {"This cannot be undone."}, "Remove");
    removal->open();
    visit(removal, "fileConfirmation");
    removal->reject();
    c->cards->setFocus();
    widths(w, "cards");
    snapshot(w.findChild<QDockWidget*>("details"), "warning");
    visit(&w, "cards", "many rows and long names");
    auto* sizeMenu = w.findChild<QMenu*>("sizeMenu");
    QVERIFY(sizeMenu);
    sizeMenu->popup(w.mapToGlobal(QPoint()));
    visit(sizeMenu, "sizeMenu");
    sizeMenu->close();
    submenus(w.menuBar(), "Cards menu");
    if (writable) {
      auto* move = w.findChild<QAction*>("asset.trash");
      QTRY_VERIFY2_WITH_TIMEOUT(move->isEnabled(), qPrintable(c->status->text()), 90000);
      QTimer::singleShot(0, &w, [&] {
        auto* box = w.findChild<rules::Question*>("moveToTrash");
        QVERIFY(box);
        visit(box, "moveToTrash");
        box->reject();
      });
      move->trigger();
    } else {
      rules::Question box(&w, "moveToTrash", "Move to Trash", "Move “Cabinet” to Trash?",
                          {"You can restore it from Trash."}, "Move to Trash", {}, rules::Question::Primary);
      box.addCheckBox("Don't ask again");
      box.open();
      visit(&box, "moveToTrash");
      box.reject();
    }
    c->setTable(true);
    QTRY_COMPARE(c->table->horizontalScrollBar()->maximum(), 0);
    QTRY_COMPARE(c->table->horizontalHeader()->length(), c->table->viewport()->width());
    widths(w, "table");
    visit(&w, "table", "many rows and long names");
    submenus(w.menuBar(), "Menu");
    auto* facets = w.findChild<QMenu*>("facets");
    QVERIFY(facets);
    facets->popup(w.mapToGlobal(QPoint()));
    visit(facets, "Facets");
    submenus(facets, "Facets");
    facets->hide();
    auto* sort = w.findChild<QMenu*>("sortMenu");
    QVERIFY(sort);
    sort->popup(w.mapToGlobal(QPoint()));
    visit(sort, "sortMenu");
    sort->hide();
    contextMenus(w, c);
    for (auto* dock : w.findChildren<QDockWidget*>()) {
      dock->show();
      dock->raise();
      visit(dock, dock->objectName(), "docked");
      dock->setFloating(true);
      visit(dock, dock->objectName(), "floating");
      dock->setFloating(false);
    }
    modal(w, "search.build", "builder");
    auto* search = c->searchBar->edit;
    auto apply = [&](QString value, int count) {
      search->setText(value);
      QTest::keyClick(search, Qt::Key_Return);
      QTRY_VERIFY2_WITH_TIMEOUT(!c->model->busy() && c->model->rowCount() == count && !c->searchBar->counting,
          qPrintable(QString("query=%1 rows=%2 expected=%3 busy=%4 counting=%5").arg(search->text())
              .arg(c->model->rowCount()).arg(count).arg(c->model->busy()).arg(c->searchBar->counting)), 90000);
      QCOMPARE(search->text(), value);
    };
    apply("tag:NoSuchTag", 0);
    visit(&w, "table", "empty");
    c->setTable(false);
    visit(&w, "cards", "empty");
    search->setText("tag:\"");
    QTest::keyClick(search, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QLabel*>("queryError")->isVisible(), 30000);
    visit(&w, "cards", "error");
    c->setTable(true);
    apply("tag:Дуб", 6);
    if (writable) {
      modal(w, "search.save", "saveSearch");
      auto* tree = c->searchBar->tree;
      auto saved = [&] { return tree->findItems("Oak chairs", Qt::MatchRecursive | Qt::MatchExactly).value(0); };
      QTRY_VERIFY2_WITH_TIMEOUT(saved() && c->searchBar->navigationReady,
          qPrintable(QString("saved=%1 navigationReady=%2").arg(saved() != nullptr).arg(c->searchBar->navigationReady)), 90000);
      auto* entry = saved();
      entry->parent()->setExpanded(true);
      tree->setCurrentItem(entry);
      tree->scrollToItem(entry);
      popup(tree, tree->visualItemRect(entry).center(), "saved",
            {"search.copy", "|", "search.rename", "|", "search.set", "|", "search.remove"});
      modal(w, "search.rename", "renameSearch");
      modal(w, "search.remove", "deleteSearch");
    }
    visit(&w, "table", "filtered");

    int match = 0;
    while (match < c->model->rowCount() && c->model->row(match).title != "Дуб · 木") ++match;
    QVERIFY(match < c->model->rowCount());
    const auto idx = c->model->index(match, 0);
    QSignalSpy filteredFrame(c->inspector, &Inspector::frameReady);
    c->selection->setCurrentIndex(idx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QTRY_VERIFY_WITH_TIMEOUT(!filteredFrame.isEmpty(), 30000);
    QCOMPARE(idx.data().toString(), QString("Дуб · 木"));
    QVERIFY(idx.data(Qt::AccessibleTextRole).toString().contains("Дуб · 木"));
    QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QLabel*>("assetDetails")->text().contains("Дуб · 木"), 30000);
    c->setTable(false);
    QTRY_VERIFY_WITH_TIMEOUT(!c->cards->visualRect(idx).isEmpty(), 30000);
    const CardLayout card(c->cards->visualRect(idx), c->cards->font(), c->model->row(match),
                          c->cardFields(), c->thumbnailSize(), c->tagsVisible());
    QCOMPARE(card.titleText(c->model->row(match)), QString("Дуб · 木"));
    QTRY_VERIFY_WITH_TIMEOUT(c->inspector->files->topLevelItemCount() && c->model->cover(match), 30000);
    widths(w, "filtered");
    if (!reviewTheme.isEmpty()) {
      search->setFocus();
      QTest::keyClick(search, Qt::Key_A, Qt::ControlModifier);
      snapshot(&w, "selected-text");
      search->deselect();
      c->cards->setFocus();
    }
    visit(&w, "cards", "filtered");
    show("library.properties", "libraryProperties", "properties");
    if (writable) {
      w.findChild<QDockWidget*>("jobs")->show();
      jobMenu(w.findChild<QTreeWidget*>("activeJobs"), "jobs");
      invoke("library.jobs");
      auto* center = w.findChild<JobCenter*>();
      jobMenu(center->findChild<QTreeWidget*>("jobTable"), "jobTable");
      visit(center, "center", "question");
      auto* technical = center->findChild<QAction*>("jobtechnical");
      QVERIFY(technical);
      technical->trigger();
      auto* details = center->findChild<QDialog*>("jobTechnical");
      visit(details, "technical");
      details->close();
      center->close();
    } else show("library.jobs", "jobCenter", "center");
    JobWaitDialog wait(&w);
    wait.setActivity("Verify library");
    wait.show();
    visit(&wait, "wait");
    wait.accept();
    invoke("asset.open");
    auto* viewer = w.findChild<QWidget*>("viewer");
    visit(viewer, "viewer");
    auto* viewInspector = viewer->findChild<Inspector*>();
    QVERIFY(viewInspector);
    popup(viewInspector->preview, {}, "viewer", {"Open in New Window", "Close"});
    auto* viewerFiles = viewInspector->files;
    auto* reader = viewInspector->preview->findChild<QPlainTextEdit*>("textReader");
    auto* textMode = viewInspector->preview->findChild<QToolButton*>("modeText");
    QTRY_VERIFY2_WITH_TIMEOUT(textMode->isVisible(),qPrintable(viewInspector->heading->text()),90000);
    QTest::mouseClick(textMode,Qt::LeftButton);
    QTRY_VERIFY2_WITH_TIMEOUT(reader->toPlainText().startsWith("Oak chair"),
                              qPrintable(viewInspector->heading->text()+" "+reader->toPlainText()),90000);
    visit(viewer,"viewer","text");
    auto* picture = viewerFiles->findItems("chair.lys",Qt::MatchExactly).value(0);
    auto* emptyProject = viewerFiles->findItems("draft.lys",Qt::MatchExactly).value(0);
    QVERIFY(picture && emptyProject);
    viewerFiles->setCurrentItem(picture);
    auto* caption = viewer->findChild<QLabel*>("projectCaption");
    auto* explanation = viewer->findChild<QLabel*>("previewReason");
    QTRY_VERIFY2_WITH_TIMEOUT(caption && caption->isVisible(),qPrintable(explanation->text()),90000);
    visit(viewer,"viewer","project picture");
    c->model->configurePictures({"Seating", "Wood"});
    auto* reveal = viewer->findChild<QWidget*>("imageCanvas")->findChild<QPushButton*>("showSensitive");
    QTRY_VERIFY2_WITH_TIMEOUT(reveal->isVisible(), qPrintable(caption->accessibleName()), 90000);
    visit(viewer,"viewer","sensitive picture");
    c->model->configurePictures({});
    viewerFiles->setCurrentItem(emptyProject);
    QTRY_VERIFY2_WITH_TIMEOUT(explanation->text() == "No picture is saved in this project.",
                              qPrintable(explanation->text()),90000);
    visit(viewer,"viewer","project without picture");
    auto* pdf = viewerFiles->findItems("assembly.pdf",Qt::MatchExactly).value(0);
    QVERIFY(pdf);
    viewerFiles->setCurrentItem(pdf);
    QVERIFY(viewer->findChild<QPushButton*>("previewOpen")->isVisible());
    visit(viewer,"viewer","external file");
    viewer->close();
    QTRY_VERIFY_WITH_TIMEOUT(!w.findChild<QWidget*>("viewer"), 30000);
    show("asset.new_window", "separateViewer", "separate");
    if (writable) {
      modal(w, "library.rename", "renameLibrary");
      show("library.backup", "backupDialog", "backup");
      invoke("library.manage");
      auto* manager = w.findChild<TagManager*>();
      QVERIFY(manager);
      QTRY_VERIFY_WITH_TIMEOUT(!manager->findChild<QTreeView*>("managerList")->accessibleName().isEmpty(), 30000);
      auto* tabs = manager->findChild<QTabBar*>("managerTabs");
      for (int i = 0; i < tabs->count(); ++i) {
        tabs->setCurrentIndex(i);
        dictionary(manager, tabs->tabText(i));
      }
      manager->close();
      show("asset.edit_details", "detailsWindow", "editor");
      // Creation times may tie. The selected Unicode title can itself occupy row 1.
      QTRY_VERIFY_WITH_TIMEOUT(!c->model->busy() && c->model->rowCount() >= 2, 30000);
      const auto current = c->selection->currentIndex();
      QVERIFY(current.isValid());
      QItemSelection pair(current, current);
      const auto other = c->model->index(current.row() == 1 ? 0 : 1, 0);
      pair.select(other, other);
      c->selection->select(pair, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      QCOMPARE(c->selectionCount(), 2);
      QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QAction*>("asset.bulk")->isEnabled(), 30000);
      modal(w, "asset.bulk", "bulk");
      if (QTest::currentTestFailed()) return;
      QPushButton* start = nullptr;
      QTRY_VERIFY_WITH_TIMEOUT((start = w.findChild<QPushButton*>("startBulk")) && start->isEnabled(), 30000);
      visit(start->window(), "bulkPlan");
      start->click();
      auto* bulk = w.findChild<BulkController*>();
      QTRY_VERIFY_WITH_TIMEOUT(!bulk->busy(), 120000);
      auto* result = w.findChild<QDialog*>("bulkProgress");
      visit(result, "bulkProgress");
      result->close();
      invoke("file.import");
      auto* importing = w.findChild<ImportDialog*>();
      QVERIFY(importing);
      visit(importing, "import", "empty");
      QFile source(dir.filePath("Дуб — Érable.obj"));
      QVERIFY(source.open(QIODevice::WriteOnly));
      source.write("v 1 2 3");
      source.close();
      importing->addSources({source.fileName()});
      visit(importing, "import");
      importing->findChild<QPushButton*>("importScan")->click();
      QTRY_VERIFY_WITH_TIMEOUT(scanning.available(), 30000);
      visit(importing, "scanning");
      auto* scanCenter = w.findChild<JobCenter*>();
      scanCenter->openCenter();
      visit(scanCenter, "center", "scanning");
      scanCenter->hide();
      resume.release();
      auto* review = importing->findChild<QTabWidget*>("importTabs");
      QTRY_VERIFY_WITH_TIMEOUT(review && review->isVisible(), 30000);
      auto* sources = importing->findChild<QTreeWidget*>("sourceTree");
      QVERIFY(sources->topLevelItemCount());
      popup(sources, QPoint(), "sourceTree", {"Largest First", "|", "Make This One Asset",
            "Split into Subfolders", "Merge into Parent", "Undo"});
      auto* grouping = importing->findChild<QPushButton*>("grouping");
      grouping->menu()->popup(grouping->mapToGlobal(QPoint()));
      visit(grouping->menu(), "grouping");
      grouping->menu()->hide();
      popup(importing->findChild<QTreeWidget*>("importContents"), {}, "contents", {"Leave Out"});
      auto* item = sources->topLevelItem(0);
      QVERIFY(item->text(0).contains("Дуб — Érable"));
      QCOMPARE(item->text(2), dataSizeText(double(source.size())));
      visit(importing, "Contents");
      QTimer::singleShot(0, importing, [&] {
        auto* question = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
        QVERIFY(question);
        visit(question, "discard");
        question->reject();
      });
      importing->findChild<QPushButton*>("newScan")->click();
      auto* launch = importing->findChild<QPushButton*>("runImport");
      QTRY_VERIFY_WITH_TIMEOUT(launch->isEnabled(), 30000);
      launch->click();
      QTRY_VERIFY_WITH_TIMEOUT(importing->findChild<QPushButton*>("showImported")->isVisible(), 30000);
      visit(importing, "import", "imported");
      QTimer::singleShot(0, importing, [&] {
        auto* confirm = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
        if (confirm) confirm->primary->click();
      });
      importing->findChild<QPushButton*>("newScan")->click();
      const auto incomingFolder = dir.filePath("Incoming");
      QVERIFY(QDir().mkpath(incomingFolder));
      QVERIFY(QFile::copy(source.fileName(), incomingFolder + "/" + source.fileName().section('/', -1)));
      QFile link(incomingFolder + "/artist.url");
      QVERIFY(link.open(QIODevice::WriteOnly));
      link.write("[InternetShortcut]\r\nURL=https://example.org/oak\r\n");
      link.close();
      importing->addSources({incomingFolder});
      resume.release();
      importing->findChild<QPushButton*>("importScan")->click();
      QTRY_VERIFY2_WITH_TIMEOUT(review->isVisible() && review->isTabVisible(1) && review->isTabVisible(2),
                                qPrintable(importing->findChild<QLabel*>("importNotice")->text()), 90000);
      review->setCurrentIndex(1);
      visit(importing, "Matches");
      review->setCurrentIndex(2);
      visit(importing, "Suggestions");
      if (!reviewTheme.isEmpty()) {
        QTimer::singleShot(0, importing, [] {
          auto* discard = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
          QVERIFY(discard && discard->objectName() == "discardImport");
          QTest::keyClick(discard->primary, Qt::Key_Space);
        });
        importing->close();
        auto* jobs = w.findChild<JobCenter*>();
        QTRY_VERIFY2_WITH_TIMEOUT(!jobs->hasWork(), qPrintable(jobs->activity()), 90000);
      } else importing->hide();
    }
    if (!reviewTheme.isEmpty()) {
      w.openLibrary(emptyFolder);
      auto question = [&] { return w.findChild<rules::Question*>("openLibraryError"); };
      QTRY_VERIFY2_WITH_TIMEOUT(question(), qPrintable(c->status->text()), 90000);
      QTest::keyClick(question(), Qt::Key_Escape);
      w.activateWindow();
      QCoreApplication::processEvents();
      snapshot(&w, "start-list");
    }
    auto findings = issues.values();
    findings.sort();
    qInfo() << "Screens" << seen << "controls" << controls << "writable" << writable;
    qInfo().noquote() << findings.join('\n');
    QVERIFY(controls > 0);
    qInfo() << "DPR" << w.devicePixelRatioF() << "font" << w.font().pointSizeF()
            << "buttons" << checkedButtons << "labels" << checkedLabels;
    QVERIFY(checkedButtons && checkedLabels);
    for (const auto& item : layoutIssues) {
      qInfo().noquote() << "Layout:" << item;
      if (item.contains(" button ") || item.startsWith("diagnostics label "))
        QFAIL(qPrintable(item));
    }
    QFile inventory(QFINDTESTDATA("screens.tsv"));
    QVERIFY(inventory.open(QIODevice::ReadOnly));
    QFile exclusions(QFINDTESTDATA("screen_exceptions.tsv"));
    QVERIFY(exclusions.open(QIODevice::ReadOnly));
    QSet<QString> exempt;
    while (!exclusions.atEnd()) {
      auto row = QString::fromUtf8(exclusions.readLine()).trimmed().split('\t');
      QVERIFY(row.size() == 2 && !row.last().isEmpty());
      exempt.insert(row.first());
    }
    if (!writable)
      exempt.unite({"more-Tags", "replaceTag", "unifySpelling", "unlink", "managerMenu-Tags", "optionMenu", "context-sourceTree", "spelling", "move", "editCategory", "category", "addField", "renameField", "removeField", "addOption",
                    "deprecate", "bulkPlan", "bulkProgress", "saveSearch", "renameSearch", "deleteSearch", "scanning",
                    "context-jobTable", "context-jobs", "technical", "backup", "renameLibrary", "import", "discard", "grouping", "context-contents", "Contents", "Suggestions",
                    "Matches", "editor", "bulk", "Tags", "Categories", "Fields"});
    while (!inventory.atEnd()) {
      const auto key = QString::fromUtf8(inventory.readLine()).section('\t', 0, 0);
      QVERIFY2(seen.contains(key) || exempt.contains(key), qPrintable(key));
    }
    album.finish();
    QVERIFY2(captionIssues.isEmpty(), qPrintable(captionIssues.values().join(" | ")));
    for (const auto& issue : findings)
      QVERIFY2(!issue.endsWith(" unnamed") && !issue.endsWith(" no role") && !issue.endsWith(" absent"),
               qPrintable(issue));
  }
};
}  // namespace

void exerciseScreens() {
  // The test executable does not embed the English plural forms used by am-gui.
  QTranslator english;
  const auto file = qEnvironmentVariable("AM_EN_QM");
  QVERIFY2(!file.isEmpty() && english.load(file), qPrintable(file));
  QVERIFY(QCoreApplication::installTranslator(&english));
  Tour tour;
  tour.run();
}

void exerciseManager() {
  Tour tour;
  QTemporaryDir dir(qEnvironmentVariable("AM_SCREEN_ROOT") + "/manager-XXXXXX");
  const auto lib = dir.filePath("Studio");
  QVERIFY(managerStudio(lib));
  if (!storageWritable(lib)) return;
  MainWindow w(WindowOptions{dir.path(), dir.filePath("config"), false, {}, {}});
  w.show();
  QTRY_VERIFY_WITH_TIMEOUT(w.ready(), 90000);
  w.findChild<QAction*>(tour.album.theme == "dark" ? "theme.dark" : "theme.light")->trigger();
  w.openLibrary(lib);
  QTRY_VERIFY_WITH_TIMEOUT(w.findChild<DraftQueue*>()->editable(), 90000);
  w.findChild<QAction*>("library.manage")->trigger();
  auto* manager = w.findChild<TagManager*>();
  QVERIFY(manager);
  auto* tabs = manager->findChild<QTabBar*>();
  for (int i = 0; i < 3; ++i) {
    tabs->setFocus();
    if (i) QTest::keyClick(tabs, Qt::Key_Right);
    QCOMPARE(tabs->currentIndex(), i);
    tour.dictionary(manager, tabs->tabText(i));
    if (QTest::currentTestFailed()) return;
  }
  tour.album.finish();
  if (QTest::currentTestFailed()) return;
  manager->reveal("Maple", {});
  auto* show = manager->findChild<QPushButton*>("showAssets");
  QTRY_COMPARE_WITH_TIMEOUT(show->text(), "Show 6 Assets", 90000);
  QTest::keyClick(show, Qt::Key_Space);
  QTRY_COMPARE_WITH_TIMEOUT(w.findChild<Catalog*>()->model->total(), 6, 90000);
  auto* replace = manager->findChild<QPushButton*>("replaceTags");
  QTimer::singleShot(0, manager, [manager] {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QVERIFY(dialog);
    auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->reject(); });
    auto* input = dialog->findChild<QLineEdit*>("tagDestination");
    input->setFocus();
    QTest::keyClick(input, Qt::Key_Return);
    auto* error = dialog->findChild<QLabel*>("formError");
    QCOMPARE(error->text(), "Enter a tag.");
    QTest::keyClicks(input, "MAPLE");
    QTest::keyClick(input, Qt::Key_Return);
    QCOMPARE(error->accessibleName(), "Unify Spelling");
    QTest::keyClick(input, Qt::Key_Tab);
    QTRY_VERIFY2_WITH_TIMEOUT(error->hasFocus(), qPrintable(error->text()), 5000);
    QTimer::singleShot(0, manager, [] {
      auto* form = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(form);
      auto closeForm = qScopeGuard([form] { form->reject(); });
      QCOMPARE(form->objectName(), "unifySpelling");
      auto* field = form->findChild<QLineEdit*>("tagDestination");
      QCOMPARE(field->text(), "MAPLE");
      field->setText("Maple");
      QTest::keyClick(field, Qt::Key_Return);
      QVERIFY(form->findChild<QLabel*>("formError")->isVisible());
    });
    QTest::keyClick(error, Qt::Key_Return);
  });
  QTest::keyClick(replace, Qt::Key_Space);
  if (QTest::currentTestFailed()) return;

  auto* bulk = w.findChild<BulkController*>();
  auto* list = manager->findChild<QTreeView*>("managerList");
  auto* status = manager->findChild<QLabel*>("managerStatus");
  auto press = [manager](const char* command) {
    auto* b = manager->findChild<QPushButton*>(command);
    QVERIFY2(b && b->isEnabled() && b->isVisible(), command);
    b->setFocus();
    QTest::keyClick(b, Qt::Key_Space);
  };
  auto cancelPlan = [&] {
    QTRY_VERIFY2_WITH_TIMEOUT(w.findChild<QPushButton*>("startBulk") &&
          w.findChild<QPushButton*>("startBulk")->isEnabled(), qPrintable(status->text()), 90000);
    QTest::keyClick(w.findChild<QDialog*>("bulkPlan"), Qt::Key_Escape);
    QTRY_VERIFY2_WITH_TIMEOUT(!bulk->busy() && !w.findChild<QDialog*>("bulkPlan") && replace->isEnabled(),
                              qPrintable(status->text()), 90000);
  };
  QTimer::singleShot(0, manager, [] {
    auto* form = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QVERIFY(form);
    auto close = qScopeGuard([form] { form->reject(); });
    QCOMPARE(form->objectName(), "spelling");
    QTRY_VERIFY(form->findChild<QLineEdit*>("nameInput")->hasFocus());
    QVERIFY(form->findChild<QPushButton*>("nameAction")->isDefault());
  });
  press("tagDisplay");
  if (QTest::currentTestFailed()) return;
  manager->reveal("PLA", {});
  QTimer::singleShot(0, manager, [] {
    auto* form = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QVERIFY(form);
    auto close = qScopeGuard([form] { if (form->isVisible()) form->reject(); });
    auto* spelling = form->findChild<QLineEdit*>("tagDestination");
    spelling->setText("PLA");
    QVERIFY(!form->findChild<QCheckBox*>("keepSynonym"));
    QTest::keyClick(spelling, Qt::Key_Return);
  });
  press("unifyTags");
  cancelPlan();
  if (QTest::currentTestFailed()) return;
  press("removeTags");
  cancelPlan();
  if (QTest::currentTestFailed()) return;
  press("tagAdd");
  QTRY_VERIFY2_WITH_TIMEOUT(manager->findChild<QPushButton*>("tagDisplay")->isVisible() && replace->isEnabled(),
                            qPrintable(status->text()), 90000);
  list->setFocus();
  QTest::keyClick(list, Qt::Key_Down, Qt::ShiftModifier);
  press("linkTags");
  QTRY_VERIFY2_WITH_TIMEOUT(replace->isEnabled(), qPrintable(status->text()), 90000);
  manager->reveal("Unused", {});
  QCOMPARE(list->currentIndex().data().toString(), "Unused");
  QTimer::singleShot(0, manager, [=] {
    auto* form = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QVERIFY(form);
    auto close = qScopeGuard([form] { if (form->isVisible()) form->reject(); });
    auto* input = form->findChild<QLineEdit*>("tagDestination");
    input->setText("Maple");
    QVERIFY(bulk->editLibrary({"tag", "dict-remove", "Unused", am::metadata::Json::object(), {}, {}},
                              [](QString error) { QVERIFY2(error.isEmpty(), qPrintable(error)); }));
    QTest::keyClick(input, Qt::Key_Return);
    QVERIFY(form->isVisible());
    QTRY_VERIFY2_WITH_TIMEOUT(!bulk->busy() && list->currentIndex().data() != "Unused" && replace->isEnabled(),
                             qPrintable(status->text() + list->currentIndex().data().toString()), 90000);
    QTest::keyClick(input, Qt::Key_Return);
    QCOMPARE(input->text(), "Maple");
    QVERIFY(form->findChild<QLabel*>("formError")->text().contains("no longer available"));
    QVERIFY(!bulk->busy());
  });
  press("replaceTags");
  if (QTest::currentTestFailed()) return;

  tabs->setFocus();
  QTest::keyClick(tabs, Qt::Key_Right);
  QTimer::singleShot(0, manager, [] {
    auto* form = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QVERIFY(form);
    auto* input = form->findChild<QLineEdit*>("categoryName");
    QTest::keyClicks(input, "A/B");
    QTest::keyClick(input, Qt::Key_Return);
  });
  press("categoryAdd");
  QTRY_COMPARE_WITH_TIMEOUT(list->currentIndex().data().toString(), "A/B", 90000);
  QVERIFY(!manager->findChild<QPushButton*>("categoryMove")->isVisible());
  list->setFocus();
  QTest::keyClick(list, Qt::Key_F10, Qt::ShiftModifier);
  auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
  QVERIFY(menu);
  QTest::keyClick(menu, Qt::Key_Up);
  QVERIFY(menu->activeAction());
  QCOMPARE(menu->activeAction()->objectName(), "categoryRemove");
  QTest::keyClick(menu, Qt::Key_Return);
  QTRY_VERIFY2_WITH_TIMEOUT(list->currentIndex().data() != "A/B", qPrintable(status->text()), 90000);
  tabs->setFocus();
  QTest::keyClick(tabs, Qt::Key_Left);
  QCOMPARE(tabs->currentIndex(), 0);
  press("managerRefresh");
  QTRY_VERIFY2_WITH_TIMEOUT(replace->isEnabled(), qPrintable(status->text()), 90000);
  replace->setFocus();
  QTest::keyClick(replace, Qt::Key_F10, Qt::ShiftModifier);
  QVERIFY(!QApplication::activePopupWidget());
  auto* search = manager->findChild<QLineEdit*>("managerSearch");
  search->setFocus();
  QTest::keyClicks(search, "Handmade");
  press("newTag");
  QTRY_COMPARE_WITH_TIMEOUT(list->currentIndex().data().toString(), "Handmade", 90000);
  QVERIFY(w.close());
}

bool viewerFixture(const QString&, const QString&, bool, bool, bool, bool, bool);

bool supportTitle(const QString&, const QString&);

void exerciseAssetEdits(bool compare) {
  Album album;
  QTemporaryDir dir(qEnvironmentVariable("AM_SCREEN_ROOT") + "/edit-XXXXXX");
  const auto lib = dir.filePath("Studio");
  QVERIFY(viewerFixture(lib, qEnvironmentVariable("AM_VIEWER_IMAGES"), false, false, false, true, true));
  if (!storageWritable(lib)) return;
  QSemaphore proceed;
  WindowOptions options{dir.path(), dir.filePath("config"), false, {}, {}};
  options.beforeBulk = [&](size_t n, std::stop_token stop) {
    if (n) return;
    std::stop_callback wake(stop, [&] { proceed.release(); });
    proceed.acquire();
  };
  MainWindow w(options);
  auto release = qScopeGuard([&] { proceed.release(5); });
  w.show();
  auto state = [&] {
    auto* modal = QApplication::activeModalWidget();
    auto* totals = w.findChild<QLabel*>("planTotals");
    return QString("modal=%1 focus=%2 plan=%3").arg(modal ? modal->objectName() : "-",
      QApplication::focusWidget() ? QApplication::focusWidget()->objectName() : "-", totals ? totals->text() : "-");
  };
  QTRY_VERIFY2_WITH_TIMEOUT(w.ready(), qPrintable(state()), 90000);
  w.findChild<QAction*>(album.theme == "dark" ? "theme.dark" : "theme.light")->trigger();
  w.openLibrary(lib);
  auto* c = w.findChild<Catalog*>();
  auto* drafts = w.findChild<DraftQueue*>();
  QTRY_VERIFY2_WITH_TIMEOUT(c->model->rowCount() == 4 && drafts->definitions.size() == 11 &&
                            drafts->editable(), qPrintable(state()), 90000);
  auto select = [&](QString title) {
    for (int n = 0; n < 4; ++n)
      if (c->model->row(n).title == title)
        c->selection->setCurrentIndex(c->model->index(n, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
  };
  select("Chair 0");
  QTRY_VERIFY2_WITH_TIMEOUT(w.findChild<QWidget*>("row-title"), qPrintable(state()), 90000);
  using J = nlohmann::json;
  const auto library = c->model->row(0).library.toStdString();
  app::WindowBulk selection;
  for (int i = 0; i < 4; ++i) selection.ids.push_back(c->model->row(i).id.toStdString());
  if (compare) {
    auto check = [&](QString key, QString operation, std::string action, J args, QString type = {}) {
      auto actual = selection;
      QTimer::singleShot(0, &w, [&] {
        auto* form = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        QVERIFY(form);
        auto guard = qScopeGuard([&] { form->reject(); });
        auto* field = form->findChild<QComboBox*>("editField");
        field->setCurrentIndex(field->findData(key));
        auto* op = form->findChild<QComboBox*>("editAction");
        op->setCurrentIndex(op->findData(operation));
        auto fill = [&](QString id, QString val) { form->findChild<QLineEdit*>(id)->setText(val); };
        if (key == "tags") {
          fill("editValue", "Wood");
          if (operation == "replace_item") fill("replacement", "Oak, maple");
        } else if (key == "categories") {
          for (auto name : {"bulkCategory", "withCategory"}) {
            if (name == QString("withCategory") && operation != "replace_item") break;
            auto* group = form->findChild<QLineEdit*>(name)->parentWidget();
            QTest::keyClick(group->findChild<QPushButton*>("categoryOptions"), Qt::Key_Space);
            group->findChild<QLineEdit*>("newLevel")->setText(name == QString("bulkCategory") ? "Oak / Maple" : "Seats");
          }
        } else if (key == "authors") {
          fill("editValue", "Ada");
          fill("authorRole", "designer");
        } else if (key == "links") fill("editValue", "https://example.org/a");
        else if (key == "sources") fill("sourceUrl", "https://example.org/a");
        else if (key == "license" && operation == "set") fill("licenseName", "Studio");
        else if (!type.isEmpty() && operation == "set") {
          if (auto* line = form->findChild<QLineEdit*>("bulkValue")) fill("bulkValue", QString::fromStdString(args.at("value").get<std::string>()));
          if (type == "decimal") fill("editUnit", "mm");
          if (type == "date") form->findChild<QDateEdit*>("bulkValue")->setDate(QDate(2026, 3, 4));
          if (type == "boolean" || type == "enum") form->findChild<QComboBox*>("bulkValue")->setCurrentIndex(2);
          if (type == "multi_enum") form->findChild<QListWidget*>("bulkValue")->item(1)->setCheckState(Qt::Checked);
        }
        QTest::keyClick(form->findChild<QPushButton*>("formSubmit"), Qt::Key_Space);
        QVERIFY2(form->result(), qPrintable(key + " " + form->findChild<QLabel*>("formError")->text()));
        guard.dismiss();
      });
      QVERIFY(c->inspector->bulkForm(4)(actual));
      auto expected = selection;
      expected.action = action;
      expected.args = args;
      expected.confirmed = action.ends_with(".clear") || action.ends_with(".replace");
      QCOMPARE(actual.action, expected.action);
      QCOMPARE(actual.confirmed, expected.confirmed);
      QVERIFY2(J(actual.args) == J(expected.args), actual.args.dump().c_str());
      auto before = app::review_bulk(lib.toStdU16String(), library, expected, {});
      auto after = app::review_bulk(lib.toStdU16String(), library, actual, {});
      // Each review allocates fresh UUIDs for newly appended sources.
      if (before && after && key == "sources" && operation == "add") {
        for (auto* rows : {&before->rows, &after->rows}) {
          for (auto& row : *rows) {
            auto& source = row.at("values").at(0).at("after").back();
            const QUuid id(QString::fromStdString(source.at("id").get<std::string>()));
            QCOMPARE(id.version(), QUuid::Random);
            source.erase("id");
          }
        }
      }
      QVERIFY2(before && after && J(before->rows) == J(after->rows), qPrintable(key + " " + operation));
    };
    for (std::string op : {"add", "remove", "replace_item", "replace"}) {
      const auto name = QString::fromStdString(op);
      for (bool tag : {true, false}) {
        auto value = tag ? J("Wood") : J::array({"Oak / Maple"});
        J args{{"value", op == "replace" ? J::array({value}) : value}};
        if (op == "replace_item") args["to"] = tag ? J("Oak, maple") : J::array({"Seats"});
        check(tag ? "tags" : "categories", name, (tag ? "tag." : "category.") +
              (op == "replace_item" ? std::string("replace") : op), args);
      }
      if (op == "add" || op == "remove") {
        check("authors", name, "meta.set", {{"field", "authors"}, {op, {{"name","Ada"},{"role","designer"}}}});
        check("links", name, "meta.set", {{"field","links"},{op,{{"url","https://example.org/a"},{"rel","source"}}}});
      }
    }
    check("license", "set", "meta.set", {{"field","license"},{"value",{{"name","Studio"}}}});
    check("license", "clear", "meta.clear", {{"field","license"}});
    for (std::string op : {"confirm", "reject", "dismiss"})
      check("suggestion", QString::fromStdString(op), "suggestion." + op, J::object());
    for (std::string op : {"add","remove","confirm"})
      check("sources", QString::fromStdString(op), "meta.set", {{"field","sources"},
            {op,{{"kind","telegram_channel"},{"url","https://example.org/a"},{"name",""}}}});
    const J examples{{"string",""},{"text",""},{"integer","0"},{"decimal","8.00"},{"date","2026-03-04"},
      {"datetime","2026-03-04T12:00:00Z"},{"boolean",false},{"enum","wood"},{"multi_enum",J::array({"wood"})},
      {"url","https://example.org/a"}};
    for (const auto& def : drafts->definitions) {
      auto key = QString::fromStdString(def.value("id",""));
      const auto type = def.value("type","");
      J args{{"field",def.at("id")}};
      check(key,"clear","field.clear",args);
      if (type == "file_ref") continue;
      args["value"] = examples.at(type);
      if (type == "decimal") args["unit"] = "mm";
      check(key,"set","field.set",args,QString::fromStdString(type));
    }
    return;
  }
  auto* details = w.findChild<QDockWidget*>("details");
  w.resize(1280, 900);
  QApplication::processEvents();
  for (auto* area : details->findChildren<QScrollArea*>()) area->verticalScrollBar()->setValue(0);
  QApplication::processEvents();
  album.capture(details, "details", "title");
  QTest::keyClick(w.findChild<QPushButton*>("editDetails"), Qt::Key_Space);
  auto* editor = w.findChild<QWidget*>("detailsWindow");
  QVERIFY(editor);
  QTRY_VERIFY2_WITH_TIMEOUT(editor->findChild<QPushButton*>("suggestionMore"), qPrintable(state()), 90000);
  auto* title = editor->findChild<QLineEdit*>("inlineTitle");
  QTRY_VERIFY2_WITH_TIMEOUT(!title->visibleRegion().isEmpty(), qPrintable(state()), 90000);
  album.capture(editor, "editor", "details");
  auto* more = editor->findChild<QPushButton*>("suggestionMore");
  QTimer::singleShot(0, more, [&] {
    auto* menu = more->menu();
    QTest::keyClick(menu, Qt::Key_Down);
    album.capture(menu, "editor", "more");
    QTest::keyClick(menu, Qt::Key_Escape);
  });
  more->setFocus();
  QTest::keyClick(more, Qt::Key_Space);
  QTRY_VERIFY2_WITH_TIMEOUT(!more->menu()->isVisible(), qPrintable(state()), 90000);
  title->setFocus();
  QTest::keyClicks(title, " changed");
  QTest::keyClick(title, Qt::Key_Tab);
  auto* desc = editor->findChild<QPlainTextEdit*>("inlineDescription");
  desc->setFocus();
  QTest::keyClicks(desc, "More");
  QTest::keyClick(desc, Qt::Key_Tab);
  auto* discard = editor->findChild<QPushButton*>("editorDiscard");
  QTRY_VERIFY2_WITH_TIMEOUT(discard->isEnabled(), qPrintable(state()), 90000);
  QTimer::singleShot(0, editor, [&] {
    auto* prompt = qobject_cast<rules::Question*>(QApplication::activeModalWidget());
    QVERIFY(prompt);
    album.capture(prompt, "discard", "multiple");
    QTest::keyClick(prompt->primary, Qt::Key_Space);
  });
  QTest::keyClick(discard, Qt::Key_Space);
  QTRY_VERIFY2_WITH_TIMEOUT(!drafts->hasChanges(), qPrintable(state()), 90000);
  title = editor->findChild<QLineEdit*>("inlineTitle");
  title->setFocus();
  QTest::keyClicks(title, " one");
  QTest::keyClick(title, Qt::Key_Tab);
  QTest::keyClick(discard, Qt::Key_Space);
  QVERIFY(!drafts->hasChanges());
  QVERIFY(editor->close());
  c->selectEverything();
  auto* command = w.findChild<QAction*>("asset.bulk");
  QTRY_VERIFY2_WITH_TIMEOUT(command->isEnabled(), qPrintable(state()), 90000);
  auto input = [&](bool again) {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QVERIFY(dialog);
    auto guard = qScopeGuard([&] { dialog->reject(); });
    auto* field = dialog->findChild<QComboBox*>("editField");
    if (!again) {
      for (int i = 0; i < field->count(); ++i) {
        field->setCurrentIndex(i);
        QApplication::processEvents();
        const auto key = field->currentData().toString();
        if (key == "categories") {
          QTimer::singleShot(0, dialog, [&] {
            auto* tree = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(tree);
            album.capture(tree, "categories", "choose");
            QTest::keyClick(tree, Qt::Key_Escape);
          });
          QTest::keyClick(dialog->findChild<QPushButton*>("chooseCategory"), Qt::Key_Space);
          dialog->findChild<QLineEdit*>("bulkCategory")->setText("Furniture / Seats");
          album.capture(dialog, "bulk", "category");
          QTest::keyClick(dialog->findChild<QPushButton*>("categoryOptions"), Qt::Key_Space);
          auto* level = dialog->findChild<QLineEdit*>("newLevel");
          level->setFocus();
          QTest::keyClicks(level, "Chairs");
          QTest::keyClick(level, Qt::Key_Tab);
          QCOMPARE(dialog->focusWidget(), dialog->findChild<QPushButton*>("addLevel"));
        }
        QApplication::processEvents();
        album.capture(dialog, "bulk", field->currentText());
      }
      field->setCurrentIndex(0);
      QTRY_VERIFY2_WITH_TIMEOUT(dialog->findChild<QLineEdit*>("editValue")->isVisible(), qPrintable(state()), 90000);
      field->setFocus();
      QTest::keyClick(field, Qt::Key_Tab);
      auto* op = dialog->findChild<QComboBox*>("editAction");
      QCOMPARE(dialog->focusWidget(), op);
      QTest::keyClick(op, Qt::Key_Tab);
      auto* entry = dialog->findChild<QLineEdit*>("editValue");
      QCOMPARE(dialog->focusWidget(), entry);
      QVERIFY(!entry->accessibleName().isEmpty());
      QTest::keyClick(entry, Qt::Key_Return);
      auto* message = dialog->findChild<QLabel*>("formError");
      QTRY_VERIFY2_WITH_TIMEOUT(message->isVisible() && !message->text().isEmpty(), qPrintable(state()), 90000);
      QCOMPARE(dialog->focusWidget(), entry);
      album.capture(dialog, "bulk", "missing tag");
      entry->setFocus();
      QTest::keyClicks(entry, "Workshop");
      QTest::keyClick(entry, Qt::Key_Backtab);
      QCOMPARE(dialog->focusWidget(), op);
      QTest::keyClick(op, Qt::Key_Down);
      QTest::keyClick(op, Qt::Key_Up);
    }
    QCOMPARE(dialog->findChild<QLineEdit*>("editValue")->text(), "Workshop");
    QTest::keyClick(dialog->findChild<QPushButton*>("formSubmit"), Qt::Key_Space);
    guard.dismiss();
  };
  QTimer::singleShot(0, &w, [&] { input(false); });
  command->trigger();
  if (QTest::currentTestFailed()) return;
  auto planReady = [&] {
    auto* start = w.findChild<QPushButton*>("startBulk");
    return start && start->isVisible() && start->isEnabled();
  };
  QTRY_VERIFY2_WITH_TIMEOUT(planReady(), qPrintable(state()), 90000);
  auto* plan = w.findChild<QDialog*>("bulkPlan");
  album.capture(plan, "plan", "add");
  QVERIFY(supportTitle(lib, QString::fromStdString(selection.ids.front())));
  auto* recheck = plan->findChild<QPushButton*>("checkAgain");
  QTRY_VERIFY2_WITH_TIMEOUT(recheck->isVisible(), qPrintable(state()), 90000);
  album.capture(plan, "plan", "stale");
  QTest::keyClick(recheck, Qt::Key_Space);
  QTRY_VERIFY2_WITH_TIMEOUT(planReady(), qPrintable(state()), 90000);
  plan = w.findChild<QDialog*>("bulkPlan");
  QVERIFY(!plan->findChild<QPushButton*>("checkAgain")->isVisible());
  auto* back = plan->findChild<QPushButton*>("planBack");
  QTimer poll;
  QObject::connect(&poll, &QTimer::timeout, &w, [&] {
    if (auto* modal = QApplication::activeModalWidget(); modal && modal->objectName() == "bulkEdit") {
      poll.stop();
      input(true);
    }
  });
  poll.start(10);
  QTest::keyClick(back, Qt::Key_Space);
  QTRY_VERIFY2_WITH_TIMEOUT(!poll.isActive() && planReady(), qPrintable(state()), 90000);
  QTest::keyClick(w.findChild<QDialog*>("bulkPlan"), Qt::Key_Return);
  auto* progress = w.findChild<QDialog*>("bulkProgress");
  auto* status = progress->findChild<QLabel*>("bulkStatus");
  QTRY_VERIFY2_WITH_TIMEOUT(status->text().contains("of 4"), qPrintable(status->text() + state()), 90000);
  album.capture(progress, "progress", "running");
  proceed.release();
  auto* bulk = w.findChild<BulkController*>();
  QTRY_VERIFY2_WITH_TIMEOUT(!bulk->busy(), qPrintable(status->text() + state()), 90000);
  album.capture(progress, "results", "complete");
  QTest::keyClick(progress->findChild<QPushButton*>("bulkCancel"), Qt::Key_Space);
  for (const auto& op : {"remove", "replace_item", "replace", "clear"}) {
    std::string name = op;
    QTRY_VERIFY2_WITH_TIMEOUT(command->isEnabled(), qPrintable(state()), 90000);
    QTimer::singleShot(0, &w, [&, name] {
      auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      QVERIFY(dialog);
      if (name == "clear") dialog->findChild<QComboBox*>("editField")->setCurrentIndex(3);
      auto* pick = dialog->findChild<QComboBox*>("editAction");
      pick->setCurrentIndex(pick->findData(QString::fromStdString(name)));
      if (name != "clear") QTest::keyClicks(dialog->findChild<QLineEdit*>("editValue"), "Workshop");
      if (name == "replace_item") QTest::keyClicks(dialog->findChild<QLineEdit*>("replacement"), "Bench");
      if (name == "replace") QTest::keyClick(dialog->findChild<QPushButton*>("appendValue"), Qt::Key_Space);
      QApplication::processEvents();
      album.capture(dialog, "bulk", QString::fromStdString(name));
      QTest::keyClick(dialog->findChild<QPushButton*>("formSubmit"), Qt::Key_Space);
    });
    command->trigger();
    QTRY_VERIFY2_WITH_TIMEOUT(planReady(), qPrintable(state()), 90000);
    auto* review = w.findChild<QDialog*>("bulkPlan");
    album.capture(review, "plan", QString::fromStdString(name));
    auto* buttons = review->findChild<QDialogButtonBox*>();
    auto* submit = review->findChild<QPushButton*>("startBulk");
    review->resize(1, 1);
    QApplication::processEvents();
    QVERIFY(submit->geometry().right() < buttons->button(QDialogButtonBox::Cancel)->x());
    QVERIFY(!review->findChild<QPushButton*>("startBulk")->isDefault());
    QTest::keyClick(review, Qt::Key_Return);
    QTRY_VERIFY2_WITH_TIMEOUT(!bulk->busy() && !w.findChild<QDialog*>("bulkPlan"), qPrintable(state()), 90000);
    QVERIFY(!progress->isVisible());
  }
  QTRY_VERIFY2_WITH_TIMEOUT(command->isEnabled(), qPrintable(state()), 90000);
  QTimer::singleShot(0, &w, [&] {
    auto* form = QApplication::activeModalWidget();
    QVERIFY(form);
    QTest::keyClicks(form->findChild<QLineEdit*>("editValue"), "Workshop");
    QTest::keyClick(form->findChild<QPushButton*>("formSubmit"), Qt::Key_Space);
  });
  command->trigger();
  QTRY_VERIFY2_WITH_TIMEOUT(w.findChild<QDialog*>("bulkPlan"), qPrintable(state()), 90000);
  auto* unchanged = w.findChild<QDialog*>("bulkPlan");
  auto* disabled = unchanged->findChild<QPushButton*>("startBulk");
  QTRY_VERIFY2_WITH_TIMEOUT(!disabled->toolTip().isEmpty(), qPrintable(state()), 90000);
  QVERIFY(!disabled->isEnabled());
  QVERIFY(unchanged->findChild<QLabel*>("planTotals")->text().contains("4 already have it"));
  QVERIFY(!unchanged->findChild<QLabel*>("planTotals")->text().contains("undone"));
  album.capture(unchanged, "plan", "no changes");
  QTest::keyClick(unchanged, Qt::Key_Return);
  QTRY_VERIFY2_WITH_TIMEOUT(!bulk->busy(), qPrintable(state()), 90000);
  // Feed deterministic job outcomes to the real presentation code. No file
  // permissions, concurrent writers or damaged archives are needed here.
  const auto& ids = selection.ids;
  for (std::string outcome : {"succeeded", "cancelled", "stopped", "failed"}) {
    app::BulkResult result;
    result.state = outcome;
    auto add = [&](size_t index, std::string value, std::string reason = {}) {
      result.rows.push_back({{"asset_id", ids[index]}, {"outcome", value}, {"message_id", reason}});
    };
    add(0, "changed");
    add(0, "changed");
    add(1, "no_op");
    if (outcome == "succeeded") {
      add(0, "conflict", "am.repo.revision_conflict");
      add(2, "failed", "am.archive.corrupt");
      add(3, "skipped", "am.metadata.unwritten_changes");
    } else {
      add(2, "failed", "am.repo.locked");
      result.remaining = {ids[3]};
    }
    bulk->unsuccessful.clear();
    bulk->errors->clear();
    bulk->complete(std::move(result));
    progress->show();
    QApplication::processEvents();
    QVERIFY(bulk->bar->isHidden());
    QCOMPARE(bulk->cancelButton->text(), "Close");
    QCOMPARE(status->text(), "1 asset changed");
    auto notes = bulk->summary->text();
    QVERIFY2(notes.contains("1 needed no changes"), qPrintable(notes));
    QVERIFY2(notes.contains(outcome == "succeeded" ? "1 partially changed" : "1 remaining"), qPrintable(notes));
    QCOMPARE(bulk->errors->count(), outcome == "succeeded" ? 3 : 2);
    album.capture(progress, "results", QString::fromStdString(outcome));
    QTest::keyClick(bulk->cancelButton, Qt::Key_Space);
  }
  album.finish();
}
