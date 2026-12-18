#include "window.hpp"
#include <algorithm>
#include <array>
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDockWidget>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QStyle>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

using am::contracts::Command;
using Context = am::contracts::CommandContext;

namespace {
QString label(const std::string& key) {
  return QCoreApplication::translate("WindowCommands", key.c_str());
}
Context contexts(bool connected) {
  return connected ? Context::global | Context::library : Context::global;
}

std::string groupKey(std::string key) {
  std::erase(key, '&');
  return key;
}

void appendSection(QMenu* menu, const QList<QAction*>& items) {
  if (items.isEmpty()) return;
  if (!menu->isEmpty()) menu->addSeparator();
  menu->addActions(items);
}

// Window commands have an explicit order and never belong to an object's menu.
constexpr auto shellCommands = std::to_array<std::string_view>({
  "file.open", "file.remember", "file.error", "file.settings", "file.exit",
  "view.navigation", "view.details", "view.jobs", "view.toolbar",
  "tools.palette", "view.pending", "theme.system", "theme.light", "theme.dark",
  "workspace.save", "workspace.switch", "workspace.rename", "workspace.delete",
  "workspace.reset", "workspace.default", "help.about", "tools.shortcuts"
});
auto menuRank(const Command* command) {
  return std::find(shellCommands.begin(), shellCommands.end(), command->id);
}
}  // namespace

QString commandPath(const Command& command) {
  return label(command.group).remove('&').replace("/", " / ") + " / " + label(command.title).remove('&');
}

Bindings resolveKeys(const std::vector<const Command*>& commands,
                     const std::map<std::string, std::string>& keys) {
  Bindings result;
  struct Counts { int custom = 0, total = 0; };
  QMap<QKeySequence, Counts> used;
  for (const auto* command : commands) {
    auto& binding = result[command->id];
    auto it = keys.find(command->id);
    binding.custom = it != keys.end();
    const auto& value = binding.custom ? it->second : command->default_shortcut;
    binding.assigned = QKeySequence::fromString(QString::fromStdString(value), QKeySequence::PortableText);
    if (!binding.assigned.isEmpty()) {
      auto& counts = used[binding.assigned];
      ++counts.total;
      if (binding.custom) ++counts.custom;
    }
  }
  for (auto& [id, binding] : result) {
    if (binding.assigned.isEmpty()) continue;
    const auto counts = used.value(binding.assigned);
    binding.conflict = counts.total > 1 && (!binding.custom || counts.custom > 1);
    if (!binding.conflict) binding.effective = binding.assigned;
  }
  return result;
}

void MainWindow::registerCommands() {
  const auto add = [this](const char* id, const char* group, const char* title, std::string shortcut,
                          std::function<void()> handler, Context context = Context::global) {
    Command command;
    command.id = id;
    command.group = group;
    command.title = title;
    command.default_shortcut = std::move(shortcut);
    command.contexts = context;
    command.scriptable = false;
    command.run = [handler = std::move(handler)](const auto&) -> am::Result<std::string> {
      handler();
      return std::string("{}");
    };
    if (!commands.add(std::move(command))) qFatal("Invalid built-in command");
  };
  const auto file = QT_TRANSLATE_NOOP("WindowCommands", "&File");
  const auto viewMenu = QT_TRANSLATE_NOOP("WindowCommands", "&View");
  const auto workspace = QT_TRANSLATE_NOOP("WindowCommands", "&Workspace");
  const auto panels = QT_TRANSLATE_NOOP("WindowCommands", "&View/Panels");
  const auto toolbars = QT_TRANSLATE_NOOP("WindowCommands", "&View/Toolbars");
  const auto theme = QT_TRANSLATE_NOOP("WindowCommands", "&View/Theme");
  add("file.open", file, QT_TRANSLATE_NOOP("WindowCommands", "&Open Library…"),
      QKeySequence(QKeySequence::Open).toString(QKeySequence::PortableText).toStdString(), [this] { chooseLibrary(); });
  add("file.remember", file, QT_TRANSLATE_NOOP("WindowCommands", "Save Current Library in Settings"), "",
      [this] { rememberLibrary(); }, Context::library);
  add("file.error", file, QT_TRANSLATE_NOOP("WindowCommands", "Error Details…"), "", [this] {
    QMessageBox box(QMessageBox::Warning, tr("Cannot open library"), errorText, QMessageBox::Ok, this);
    box.setTextFormat(Qt::PlainText);
    box.setDetailedText(errorDetails);
    box.exec();
  });
  QKeySequence preferences(QKeySequence::Preferences);
#ifdef Q_OS_WIN
  preferences = QKeySequence(Qt::CTRL | Qt::Key_Comma);
#endif
  add("file.settings", file, QT_TRANSLATE_NOOP("WindowCommands", "Settings…"),
      preferences.toString(QKeySequence::PortableText).toStdString(), [this] { settingsDialog(false); });
  add("file.exit", file, QT_TRANSLATE_NOOP("WindowCommands", "E&xit"), "Ctrl+Q", [this] { close(); });
  const auto toggle = [this](const char* name) {
    return [this, name] {
      auto* dock = findChild<QDockWidget*>(QString::fromLatin1(name));
      dock->setVisible(dock->isHidden());
    };
  };
  add("view.navigation", panels, QT_TRANSLATE_NOOP("WindowCommands", "Navigation"), "", toggle("navigation"));
  add("view.details", panels, QT_TRANSLATE_NOOP("WindowCommands", "Details"), "", toggle("details"));
  add("view.jobs", panels, QT_TRANSLATE_NOOP("WindowCommands", "Jobs"), "", toggle("jobs"));
  add("view.toolbar", toolbars, QT_TRANSLATE_NOOP("WindowCommands", "Main Toolbar"), "",
      [this] { toolbar->setVisible(toolbar->isHidden()); });
  add("view.pending", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "Show Pending Decisions"), "Ctrl+J",
      [this] { showJobs(); }, Context::library);
  const auto choose = [this](const char* value) {
    return [this, value] { config.data.theme = value; applyTheme(); save(File::ui); };
  };
  add("theme.system", theme, QT_TRANSLATE_NOOP("WindowCommands", "System"), "", choose("system"));
  add("theme.light", theme, QT_TRANSLATE_NOOP("WindowCommands", "Light"), "", choose("light"));
  add("theme.dark", theme, QT_TRANSLATE_NOOP("WindowCommands", "Dark"), "", choose("dark"));
  const auto space = [this](const char* op) { return [this, op] { changeWorkspace(op); }; };
  add("workspace.save", workspace, QT_TRANSLATE_NOOP("WindowCommands", "Save Workspace As…"), "", space("save"));
  add("workspace.switch", workspace, QT_TRANSLATE_NOOP("WindowCommands", "Switch Workspace…"), "Ctrl+Shift+W", space("switch"));
  add("workspace.rename", workspace, QT_TRANSLATE_NOOP("WindowCommands", "Rename Workspace…"), "", space("rename"));
  add("workspace.delete", workspace, QT_TRANSLATE_NOOP("WindowCommands", "Delete Workspace…"), "", space("delete"));
  add("workspace.reset", workspace, QT_TRANSLATE_NOOP("WindowCommands", "Reset"), "", space("reset"));
  add("workspace.default", workspace, QT_TRANSLATE_NOOP("WindowCommands", "Reset to Default"), "", space("default"));
  add("tools.palette", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "Command Palette…"), "Ctrl+Shift+P",
      [this] { paletteDialog(); });
  add("tools.shortcuts", QT_TRANSLATE_NOOP("WindowCommands", "&File/Settings"),
      QT_TRANSLATE_NOOP("WindowCommands", "Keyboard Shortcuts…"), "",
      [this] { settingsDialog(true); });
  add("help.about", QT_TRANSLATE_NOOP("WindowCommands", "&Help"), QT_TRANSLATE_NOOP("WindowCommands", "About…"), "",
      [this] {
        QMessageBox about(QMessageBox::Information, tr("About"), tr("Asset catalog\nSettings: %1\nSource: %2")
                          .arg(config.displayPath, config.source), QMessageBox::Ok, this);
        about.setTextFormat(Qt::PlainText);
        about.exec();
      });
}

bool MainWindow::available(std::string_view id) const {
  if (id == "file.exit") return true;
  if (!loaded) return false;
  if (id == "file.remember") return !options.safe && config.canSave(File::ui) && config.canSave(File::libraries);
  if (id == "file.error") return !errorText.isEmpty();
  if (id.starts_with("theme.")) return !options.safe && config.canSave(File::ui);
  if (id.starts_with("workspace.")) {
    if (options.safe) return false;
    if (id == "workspace.reset") return true;
    if (!config.canSave(File::ui)) return false;
    if (id == "workspace.switch" || id == "workspace.default") return true;
    return config.canSave(File::workspaces) && (id == "workspace.save" || config.data.active != "Default");
  }
  return true;
}

void MainWindow::invoke(const std::string& id) {
  if (!available(id)) return;
  if (!commands.invoke(id, {})) warn(tr("Cannot execute the command."));
  refresh();
}

void MainWindow::buildActions() {
  QMap<QString, QMenu*> menus;
  QList<QAction*> panels, commandsInView, themes;
  auto all = commands.all();
  std::stable_sort(all.begin(), all.end(), [](const auto* a, const auto* b) { return menuRank(a) < menuRank(b); });
  for (const auto* command : all) {
    auto* action = new QAction(label(command->title), this);
    actions[command->id] = action;
    action->setObjectName(QString::fromStdString(command->id));
    connect(action, &QAction::triggered, this, [this, command] { invoke(command->id); });
    if (command->id == "tools.shortcuts") {
      addAction(action);  // Keep the configurable shortcut active without a menu entry.
      continue;
    }

    // Index by untranslated paths. Mnemonics belong to the displayed label only.
    const auto parts = QString::fromStdString(groupKey(command->group)).split('/');
    const auto titles = label(command->group).split('/');
    QMenu* parent = nullptr;
    QString key;
    for (qsizetype i = 0; i < parts.size(); ++i) {
      const auto previous = key;
      key = key.isEmpty() ? parts[i] : key + "/" + parts[i];
      if (!menus.contains(key)) {
        auto* child = new QMenu(titles.value(i, parts[i]), this);
        menus.insert(key, child);
        if (!parent) menuBar()->addMenu(child);
        else if (previous != "View") parent->addMenu(child);
        else if (key == "View/Theme") themes.append(child->menuAction());
        else if (key == "View/Panels" || key == "View/Toolbars") panels.append(child->menuAction());
        else commandsInView.append(child->menuAction());
      }
      parent = menus.value(key);
    }
    if (key == "View") commandsInView.append(action);
    else parent->addAction(action);
    if (command->id.starts_with("theme.") && options.safe) {
      parent->setToolTipsVisible(true);
      action->setToolTip(tr("Safe mode: settings are read-only"));
    }
    if (command->id == "view.pending") {
      action->setIcon(style()->standardIcon(QStyle::SP_MessageBoxWarning));
      indicator->setIcon(action->icon());
      connect(indicator, &QToolButton::clicked, action, &QAction::trigger);
    }
  }
  auto* viewMenu = menus.value("View");
  appendSection(viewMenu, panels);
  appendSection(viewMenu, commandsInView);
  appendSection(viewMenu, themes);
  for (const auto* id : {"file.open", "workspace.switch", "tools.palette"})
    toolbar->addAction(actions.at(id));
  for (auto* dock : findChildren<QDockWidget*>()) {
    auto* action = actions.at("view." + dock->objectName().toStdString());
    action->setCheckable(true);
    connect(dock, &QDockWidget::visibilityChanged, action, &QAction::setChecked);
  }
  actions.at("view.toolbar")->setCheckable(true);
  connect(toolbar, &QToolBar::visibilityChanged, actions.at("view.toolbar"), &QAction::setChecked);
}

void MainWindow::refresh() {
  const auto keys = resolveKeys(commands.all(), config.data.keys);
  for (const auto* command : commands.all()) {
    auto* action = actions.at(command->id);
    action->setEnabled(available(command->id) && am::contracts::any(command->contexts, contexts(hasLibrary())));
    action->setShortcut(keys.at(command->id).effective);
    if (command->id.starts_with("theme.")) {
      action->setCheckable(true);
      action->setChecked(command->id == "theme." + config.data.theme);
    }
  }
}

void MainWindow::bindContextMenu(QWidget* target, MenuPlace place) {
  if (place.groups.empty()) {
    target->setContextMenuPolicy(Qt::PreventContextMenu);
    return;
  }
  target->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(target, &QWidget::customContextMenuRequested, this, [this, target, place = std::move(place)](QPoint point) {
    if (auto* menu = contextMenu(target, place)) {
      menu->setAttribute(Qt::WA_DeleteOnClose);
      menu->popup(target->mapToGlobal(point));
    }
  });
}

QMenu* MainWindow::contextMenu(QWidget* parent, const MenuPlace& place) {
  auto menu = std::make_unique<QMenu>(parent);
  std::vector<QList<QAction*>> sections(place.groups.size());
  for (const auto* command : commands.for_context(place.context)) {
    if (menuRank(command) != shellCommands.end() || command->contexts == Context::global) continue;
    const auto group = groupKey(command->group);
    const auto slot = std::find_if(place.groups.begin(), place.groups.end(), [&](const auto& key) {
      return key == command->id || groupKey(key) == group;
    });
    if (slot == place.groups.end()) continue;
    // The clicked object can differ from the current selection in the main window.
    auto* action = new QAction(label(command->title), menu.get());
    action->setObjectName(QString::fromStdString(command->id));
    action->setEnabled(available(command->id));
    connect(action, &QAction::triggered, this, [this, command] { invoke(command->id); });
    sections[static_cast<std::size_t>(slot - place.groups.begin())].append(action);
  }
  for (const auto& section : sections) appendSection(menu.get(), section);
  return menu->isEmpty() ? nullptr : menu.release();
}

QMenu* MainWindow::createPopupMenu() { return nullptr; }

void MainWindow::paletteDialog() {
  QDialog dialog(this);
  dialog.setWindowTitle(tr("Command Palette"));
  dialog.resize(520, 410);
  auto* layout = new QVBoxLayout(&dialog);
  auto* filter = new QLineEdit(&dialog);
  filter->setPlaceholderText(tr("Find a command or menu"));
  auto* list = new QTreeWidget(&dialog);
  list->setColumnCount(2);
  list->setHeaderHidden(true);
  list->setRootIsDecorated(false);
  list->header()->setStretchLastSection(false);
  list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  layout->addWidget(filter);
  layout->addWidget(list);
  for (const auto* command : commands.for_context(contexts(hasLibrary()))) {
    const auto* action = actions.at(command->id);
    if (!action->isEnabled()) continue;
    auto* item = new QTreeWidgetItem(list, {commandPath(*command), action->shortcut().toString(QKeySequence::NativeText)});
    item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
    item->setData(0, Qt::UserRole, QString::fromStdString(command->id));
  }
  const auto search = [list](const QString& value) {
    QTreeWidgetItem* first = nullptr;
    for (int i = 0; i < list->topLevelItemCount(); ++i) {
      auto* item = list->topLevelItem(i);
      item->setHidden(!item->text(0).contains(value, Qt::CaseInsensitive));
      if (!item->isHidden() && !first) first = item;
    }
    list->setCurrentItem(first);
  };
  connect(filter, &QLineEdit::textChanged, list, search);
  connect(filter, &QLineEdit::returnPressed, &dialog, &QDialog::accept);
  connect(list, &QTreeWidget::itemActivated, &dialog, &QDialog::accept);
  search({});
  filter->setFocus();
  if (dialog.exec() && list->currentItem())
    actions.at(list->currentItem()->data(0, Qt::UserRole).toString().toStdString())->trigger();
}
