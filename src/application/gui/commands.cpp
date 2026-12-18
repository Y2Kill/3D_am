#include "window.hpp"
#include <algorithm>
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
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
QString path(const Command& command) {
  return label(command.group).remove('&').replace("/", " / ") + " / " + label(command.title).remove('&');
}
Context contexts(bool connected) {
  return connected ? Context::global | Context::library : Context::global;
}
}  // namespace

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
    commandOrder.emplace_back(id);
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
  const auto tools = QT_TRANSLATE_NOOP("WindowCommands", "&Tools");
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
  add("file.exit", file, QT_TRANSLATE_NOOP("WindowCommands", "E&xit"), "Ctrl+Q", [this] { close(); });
  const auto toggle = [this](const char* name) {
    return [this, name] {
      auto* dock = findChild<QDockWidget*>(QString::fromLatin1(name));
      dock->setVisible(dock->isHidden());
    };
  };
  add("view.navigation", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "Navigation"), "", toggle("navigation"));
  add("view.details", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "Details"), "", toggle("details"));
  add("view.jobs", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "Jobs"), "", toggle("jobs"));
  add("view.toolbar", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "Main Toolbar"), "",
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
  add("tools.palette", tools, QT_TRANSLATE_NOOP("WindowCommands", "Command Palette…"), "Ctrl+Shift+P",
      [this] { paletteDialog(); });
  add("tools.shortcuts", tools, QT_TRANSLATE_NOOP("WindowCommands", "Keyboard Shortcuts…"), "",
      [this] { shortcutDialog(); });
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
  if (id.starts_with("theme.")) return config.canSave(File::ui);
  if (id.starts_with("workspace.")) {
    if (options.safe) return false;
    if (id == "workspace.reset") return true;
    if (!config.canSave(File::ui)) return false;
    if (id == "workspace.switch" || id == "workspace.default") return true;
    return config.canSave(File::workspaces) && (id == "workspace.save" || config.data.active != "Default");
  }
  return true;
}

void MainWindow::buildActions() {
  QMap<QString, QMenu*> menus;
  const auto menu = [this, &menus](const QString& group) {
    QMenu* parent = nullptr;
    QString key;
    for (const auto& item : group.split('/')) {
      key += "/" + item;
      if (!menus.contains(key))
        menus[key] = parent ? parent->addMenu(item) : menuBar()->addMenu(item);
      parent = menus.value(key);
    }
    return parent;
  };
  auto all = commands.all();
  const auto rank = [this](const Command* command) {
    return std::find(commandOrder.begin(), commandOrder.end(), command->id);
  };
  std::stable_sort(all.begin(), all.end(), [&](const auto* a, const auto* b) { return rank(a) < rank(b); });
  for (const auto* command : all) {
    auto* action = menu(label(command->group))->addAction(label(command->title));
    actions[command->id] = action;
    action->setObjectName(QString::fromStdString(command->id));
    connect(action, &QAction::triggered, this, [this, command] {
      if (actions.at(command->id)->isEnabled()) {
        auto result = commands.invoke(command->id, {});
        if (!result) warn(tr("Cannot execute the command."));
        refresh();
      }
    });
    if (command->id == "file.open" || command->id == "workspace.switch" || command->id == "tools.palette")
      toolbar->addAction(action);
    if (command->id == "view.pending") {
      action->setIcon(style()->standardIcon(QStyle::SP_MessageBoxWarning));
      indicator->setIcon(action->icon());
      connect(indicator, &QToolButton::clicked, action, &QAction::trigger);
    }
  }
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

QMenu* MainWindow::contextMenu(QWidget* parent) {
  auto* menu = new QMenu(parent);
  // Details gains the asset context with the first selectable catalog (T-071).
  for (const auto* command : commands.for_context(contexts(hasLibrary())))
    if (auto* action = actions.at(command->id); action->isEnabled()) menu->addAction(action);
  return menu;
}
QMenu* MainWindow::createPopupMenu() { return contextMenu(this); }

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
    auto* item = new QTreeWidgetItem(list, {path(*command), action->shortcut().toString(QKeySequence::NativeText)});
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

void MainWindow::shortcutDialog() {
  QDialog dialog(this);
  dialog.resize(740, 500);
  dialog.setWindowTitle(tr("Keyboard Shortcuts"));
  auto* layout = new QVBoxLayout(&dialog);
  auto* tree = new QTreeWidget(&dialog);
  tree->setRootIsDecorated(false);
  tree->setHeaderLabels({tr("Command"), tr("Shortcut"), tr("Source"), tr("Status")});
  tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
  layout->addWidget(tree);
  auto* editor = new QKeySequenceEdit(&dialog);
  auto* row = new QHBoxLayout();
  auto* assign = new QPushButton(tr("Assign"), &dialog);
  auto* reset = new QPushButton(tr("Reset"), &dialog);
  row->addWidget(editor);
  row->addWidget(assign);
  row->addWidget(reset);
  layout->addLayout(row);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  if (!config.canSave(File::keybindings)) {
    editor->setEnabled(false);
    assign->setEnabled(false);
    reset->setEnabled(false);
    buttons->button(QDialogButtonBox::Save)->setEnabled(false);
    layout->addWidget(new QLabel(tr("Keyboard shortcuts are read-only."), &dialog));
  }
  auto keys = config.data.keys;
  for (const auto* command : commands.all()) {
    auto* item = new QTreeWidgetItem(tree, {path(*command)});
    item->setData(0, Qt::UserRole, QString::fromStdString(command->id));
  }
  const auto id = [](QTreeWidgetItem* item) { return item->data(0, Qt::UserRole).toString().toStdString(); };
  const auto update = [&] {
    const auto bindings = resolveKeys(commands.all(), keys);
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
      auto* item = tree->topLevelItem(i);
      const auto& key = bindings.at(id(item));
      item->setText(1, key.effective.toString(QKeySequence::NativeText));
      item->setText(2, key.custom ? tr("User") : tr("Default"));
      item->setText(3, key.conflict ? tr("Conflict: %1").arg(key.assigned.toString()) : QString());
      item->setIcon(3, key.conflict ? style()->standardIcon(QStyle::SP_MessageBoxWarning) : QIcon());
    }
    if (auto* item = tree->currentItem()) editor->setKeySequence(bindings.at(id(item)).assigned);
  };
  connect(tree, &QTreeWidget::currentItemChanged, &dialog, update);
  connect(assign, &QPushButton::clicked, &dialog, [&] {
    keys[id(tree->currentItem())] = editor->keySequence().toString(QKeySequence::PortableText).toStdString();
    update();
  });
  connect(reset, &QPushButton::clicked, &dialog, [&] { keys.erase(id(tree->currentItem())); update(); });
  tree->setCurrentItem(tree->topLevelItem(0));
  if (dialog.exec() && config.canSave(File::keybindings)) {
    config.data.keys = std::move(keys);
    save(File::keybindings);
    refresh();
  }
}
