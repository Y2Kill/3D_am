#include "icons.hpp"
#ifdef AM_GUI_CONTAINER
#include "inspector.hpp"
#include "draft_queue.hpp"
#include "bulk_controller.hpp"
#endif
#include "window.hpp"
#include "window_rules.hpp"
#include <QDir>
#include "am/foundation/version.hpp"
#include <QClipboard>
#include <QDesktopServices>
#include <QOperatingSystemVersion>
#include <QStatusBar>
#include <QUrlQuery>
#include <QDialogButtonBox>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QTextBrowser>
#include "file_actions.hpp"
#include "working_copies.hpp"
#include "job_center.hpp"
#include "backup_dialog.hpp"
#include "restore_dialog.hpp"
#include "catalog.hpp"
#include "search.hpp"
#include <algorithm>
#include <array>
#include <QAction>
#include <QActionGroup>
#include <QTableView>
#include <QListView>
#include <QApplication>
#include <QDialog>
#include <QDockWidget>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenuBar>
#include <QStyle>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

using am::contracts::Command;
using Context = am::contracts::CommandContext;

namespace {
QString feedbackSystem() {
#ifdef Q_OS_WIN
  const auto os = QOperatingSystemVersion::current();
  if (os.majorVersion() == 10 && os.microVersion() > 0) {
    const auto build = os.microVersion();
    return QStringLiteral("Windows %1 (%2)").arg(build >= 22000 ? 11 : 10).arg(build);
  }
#elif defined(Q_OS_LINUX)
  return QStringLiteral("Linux");
#endif
  return QStringLiteral("Unknown");
}

QString label(const std::string& key) {
  return QCoreApplication::translate("WindowCommands", key.c_str());
}
Context contexts(bool connected, int selected) {
  if (!connected) return Context::global;
  auto result = Context::global | Context::library;
  if (selected) result = result | Context::asset;
  if (selected > 1) result = result | Context::selection;
  return result;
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

// Original context order and shell-only filter.
constexpr auto shellCommands = std::to_array<std::string_view>({
  "file.open", "file.import", "file.remember", "file.error", "file.settings", "file.exit",
  "edit.write", "edit.discard",
  "view.navigation", "view.preview", "view.files", "view.details", "view.jobs", "view.toolbar",
  "view.toggle_catalog", "view.cards", "view.table", "view.tags",
  "card.title", "card.formats", "card.files", "card.size", "card.tooltips",
  "size.small", "size.medium", "size.large",
  "sort.title", "sort.size", "sort.files", "sort.added", "sort.modified", "sort.asc", "sort.desc",
  "tools.palette", "view.pending", "theme.system", "theme.light", "theme.dark",
  "library.new", "library.connect", "library.rename", "library.properties", "library.jobs", "library.verify", "library.backup", "library.restore", "library.manage",
  "library.show_trash", "library.empty_trash",
  "asset.new", "asset.open", "asset.new_window", "asset.edit_details", "asset.switch_edit", "asset.bulk", "asset.add_files", "asset.mark", "asset.clear_mark", "asset.copy_id", "asset.export",
  "asset.trash", "asset.restore", "asset.purge",
  "workspace.save_current", "workspace.save", "workspace.switch", "workspace.rename", "workspace.delete",
  "workspace.reset", "workspace.default", "help.guide", "tools.shortcuts", "help.changelog", "help.history", "help.diagnostics",
  "help.bug", "help.feature", "help.copyReport", "help.about"
});
auto menuRank(const Command* command) {
  return std::find(shellCommands.begin(), shellCommands.end(), command->id);
}
// Placement is independent of the registry group used by contextual menus.
std::string mainGroup(const Command& command) {
  const auto& id = command.id;
  if (id == "library.new") return QT_TRANSLATE_NOOP("WindowCommands", "&File");
  if (id == "asset.edit_details" || id == "asset.switch_edit" || id == "asset.bulk" ||
      id == "asset.mark" || id == "asset.clear_mark" || id == "asset.copy_id")
    return QT_TRANSLATE_NOOP("WindowCommands", "&Edit");
  if (id == "library.jobs" || id == "view.pending") return QT_TRANSLATE_NOOP("WindowCommands", "&Jobs");
  if (id == "tools.palette") return QT_TRANSLATE_NOOP("WindowCommands", "&Help");
  if (id == "search.formats") return QT_TRANSLATE_NOOP("WindowCommands", "&Library");
  if (id == "view.toolbar") return QT_TRANSLATE_NOOP("WindowCommands", "&View");
  if (id == "view.tags") return QT_TRANSLATE_NOOP("WindowCommands", "&View/Card &Fields");
  return command.group;
}

auto mainRank(const Command* command) {
  static constexpr auto order = std::to_array<std::string_view>({
    "library.new", "file.open", "file.import", "file.settings", "file.exit",
    "asset.edit_details", "asset.switch_edit", "asset.bulk", "asset.mark", "asset.clear_mark",
    "asset.copy_id", "edit.write", "edit.discard",
    "view.cards", "view.table", "card.title", "card.formats", "card.files", "card.size",
    "view.tags", "card.tooltips", "view.columns", "size.small", "size.medium", "size.large",
    "sort.title", "sort.size", "sort.files", "sort.added", "sort.modified", "sort.asc", "sort.desc",
    "view.blur_sensitive", "view.navigation", "view.preview", "view.files", "view.details", "view.jobs", "view.toolbar",
    "theme.system", "theme.light", "theme.dark",
    "library.connect", "library.rename", "library.properties", "library.manage", "library.verify",
    "search.formats", "library.backup", "library.restore", "library.show_trash", "library.empty_trash",
    "asset.new", "asset.open", "asset.new_window", "asset.add_files", "asset.export",
    "asset.trash", "asset.restore", "asset.purge", "library.jobs", "view.pending",
    "workspace.switch", "workspace.save_current", "workspace.save", "workspace.rename",
    "workspace.delete", "workspace.reset", "workspace.default",
    "search.focus", "search.build", "search.copy", "search.save", "search.set", "search.rename", "search.remove",
    "help.guide", "tools.shortcuts", "tools.palette", "help.changelog", "help.bug", "help.feature",
    "help.copyReport", "help.history", "help.diagnostics", "help.about"
  });
  return std::find(order.begin(), order.end(), command->id) - order.begin();
}

bool newSection(std::string_view id) {
  constexpr auto first = std::to_array<std::string_view>({
      "file.import", "file.settings", "file.exit", "asset.mark", "edit.write", "asset.open",
      "asset.add_files", "library.manage", "library.verify", "library.show_trash", "workspace.save_current",
      "workspace.reset", "search.save", "sort.asc", "help.bug", "help.history", "help.about"});
  return std::find(first.begin(), first.end(), id) != first.end();
}
bool trashAction(std::string_view id) {
  return id == "asset.trash" || id == "asset.restore" || id == "asset.purge";
}
bool bulkCommand(std::string_view id) {
  return id == "asset.bulk" || trashAction(id) || id == "library.empty_trash";
}
}  // namespace

QString commandPath(const Command& command, bool table, QString title) {
  auto parts = (title.isEmpty() ? label(command.title) : title).split("&&");
  for (auto& part : parts) part.remove('&');
  if (command.id == "file.error" || command.id == "file.remember") return parts.join('&');
  auto path = label(mainGroup(command)).remove('&').replace("/", " / ");
  if (table && command.id.starts_with("size."))
    path = path.section(" / ", 0, 0) + " / " + MainWindow::tr("&Row Height").remove('&');
  return path + " / " + parts.join('&');
}

std::vector<const Command*> menuOrder(std::vector<const Command*> commands, bool table) {
  std::stable_sort(commands.begin(), commands.end(), [table](const Command* a, const Command* b) {
    const auto left = mainRank(a), right = mainRank(b);
    if (left != right) return left < right;
    return commandPath(*a, table).compare(commandPath(*b, table), Qt::CaseInsensitive) < 0;
  });
  return commands;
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
  const auto edit = QT_TRANSLATE_NOOP("WindowCommands", "&Edit");
  add("edit.write", edit, QT_TRANSLATE_NOOP("WindowCommands", "&Write Changes"), "Ctrl+S",
      [this] { drafts->writeAll(); }, Context::library);
  add("edit.discard", edit, QT_TRANSLATE_NOOP("WindowCommands", "Di&scard Changes"), "",
      [this] { drafts->discardAll(); }, Context::library);
  const auto library = QT_TRANSLATE_NOOP("WindowCommands", "&Library");
  add("library.new", library, QT_TRANSLATE_NOOP("WindowCommands", "&New Library…"), "", [this] { newLibrary(); });
  add("library.connect", library, QT_TRANSLATE_NOOP("WindowCommands", "&Connect Library…"), "", [this] { connectLibrary(); });
  add("library.rename", library, QT_TRANSLATE_NOOP("WindowCommands", "&Rename…"), "", [this] { renameLibrary(); }, Context::library);
  add("library.properties", library, QT_TRANSLATE_NOOP("WindowCommands", "&Properties"), "",
      [this] { libraryProperties(libraryId.toStdString()); }, Context::library);
  add("library.jobs", library, QT_TRANSLATE_NOOP("WindowCommands", "&Job Center…"), "",
      [this] { jobsWindow->openCenter(); }, Context::library);
  const auto jobs = QT_TRANSLATE_NOOP("WindowCommands", "&Jobs");
  add("jobs.retry", jobs, QT_TRANSLATE_NOOP("WindowCommands", "Retry"), "",
      [this] { jobsWindow->applySelection("retry"); }, Context::library);
  add("jobs.pause", jobs, QT_TRANSLATE_NOOP("WindowCommands", "Pause"), "",
      [this] { jobsWindow->applySelection("pause"); }, Context::library);
  add("jobs.resume", jobs, QT_TRANSLATE_NOOP("WindowCommands", "Resume"), "",
      [this] { jobsWindow->applySelection("resume"); }, Context::library);
  add("jobs.cancel", jobs, QT_TRANSLATE_NOOP("WindowCommands", "Cancel"), "",
      [this] { jobsWindow->applySelection("cancel"); }, Context::library);
  add("jobs.remove", jobs, QT_TRANSLATE_NOOP("WindowCommands", "Remove from History…"), "",
      [this] { jobsWindow->applySelection("remove"); }, Context::library);
  add("library.verify", library, QT_TRANSLATE_NOOP("WindowCommands", "&Verify"), "",
      [this] { jobsWindow->verify(); }, Context::library);
  add("library.backup", library, QT_TRANSLATE_NOOP("WindowCommands", "&Back Up Library…"), "",
      [this] { (new BackupDialog(this))->open(); }, Context::library);
  add("library.restore", library, QT_TRANSLATE_NOOP("WindowCommands", "Re&store…"), "", [this] {
    if (restoringBackup && restoringBackup->isVisible()) return;
    restoringBackup = new RestoreDialog(this);
    restoringBackup->open();
  });
  add("library.manage", library, QT_TRANSLATE_NOOP("WindowCommands", "&Manage Tags && Categories…"), "",
      [this] { manage(); }, Context::library);
  add("library.show_trash", library, QT_TRANSLATE_NOOP("WindowCommands", "S&how Trash"), "",
      [this] { catalog->searchBar->showScope(true); }, Context::library);
  add("library.empty_trash", library, QT_TRANSLATE_NOOP("WindowCommands", "&Empty Trash…"), "",
      [this] { bulk->execute("library.empty_trash"); }, Context::library);
  const auto asset = QT_TRANSLATE_NOOP("WindowCommands", "&Asset");
  add("asset.new", asset, QT_TRANSLATE_NOOP("WindowCommands", "&New Asset…"), "Ctrl+N",
      [this] { fileActions->start("create"); }, Context::library);
  add("asset.add_files", asset, QT_TRANSLATE_NOOP("WindowCommands", "&Add Files…"), "Ctrl+Shift+A",
      [this] { fileActions->start("add", fileActions->activePane()); }, Context::asset);
  add("asset.replace_file", asset, QT_TRANSLATE_NOOP("WindowCommands", "Replace File…"), "",
      [this] { fileActions->start("replace", fileActions->activePane()); }, Context::file);
  add("asset.remove_file", asset, QT_TRANSLATE_NOOP("WindowCommands", "Remove from Asset…"), "",
      [this] { fileActions->start("remove", fileActions->activePane()); }, Context::file);
  add("asset.open_copy", asset, QT_TRANSLATE_NOOP("WindowCommands", "Open File"), "Ctrl+Shift+O",
      [this] { workingCopies->open(fileActions->activePane(),{}); }, Context::file);
  add("asset.check_copy", asset, QT_TRANSLATE_NOOP("WindowCommands", "Check Now"), "Ctrl+F5",
      [this] { workingCopies->check(fileActions->activePane()); }, Context::asset);
  add("asset.open", asset, QT_TRANSLATE_NOOP("WindowCommands", "&Open"), "",
      [this] { catalog->inspector->open(false); }, Context::asset);
  add("asset.new_window", asset, QT_TRANSLATE_NOOP("WindowCommands", "Open in New &Window"), "",
      [this] { catalog->inspector->open(true); }, Context::asset);
  add("asset.switch_edit", asset, QT_TRANSLATE_NOOP("WindowCommands", "Make &Library Current and Edit"), "",
      [this] { editOther(); }, Context::asset);
  add("asset.export", asset, QT_TRANSLATE_NOOP("WindowCommands", "E&xport Selected Assets…"), "",
      [this] { exportSelection(); }, Context::asset | Context::selection);
  add("asset.edit_details", asset, QT_TRANSLATE_NOOP("WindowCommands", "Edit &Details…"), "",
      [this] { catalog->inspector->openEditor(); }, Context::asset);
  const auto operation = [&](const char* id, const char* title, Context context, std::string shortcut = {}) {
    add(id, asset, title, shortcut, [this, id] { bulk->execute(id); }, context);
  };
  operation("asset.bulk", QT_TRANSLATE_NOOP("WindowCommands", "&Edit Selected Assets…"), Context::selection);
  add("asset.set_cover", asset, QT_TRANSLATE_NOOP("WindowCommands", "Set as Cover"), "",
      [this] { fileActions->activePane()->setCurrentCover(); }, Context::asset);
  add("asset.mark", asset, QT_TRANSLATE_NOOP("WindowCommands", "&Mark for Attention"), "Ctrl+M",
      [this] { changeAttention(true); }, Context::asset | Context::selection);
  add("asset.clear_mark", asset, QT_TRANSLATE_NOOP("WindowCommands", "&Clear Attention Mark"), "Ctrl+Shift+M",
      [this] { changeAttention(false); }, Context::asset | Context::selection);
  add("asset.copy_id", asset, QT_TRANSLATE_NOOP("WindowCommands", "Copy &ID"), "",
      [this] { catalog->copyIds(); }, Context::asset | Context::selection);
  operation("asset.trash", QT_TRANSLATE_NOOP("WindowCommands", "Move to &Trash"), Context::asset, "Del");
  operation("asset.restore", QT_TRANSLATE_NOOP("WindowCommands", "&Restore"), Context::asset);
  operation("asset.purge", QT_TRANSLATE_NOOP("WindowCommands", "Delete &Permanently…"), Context::asset);
  const auto file = QT_TRANSLATE_NOOP("WindowCommands", "&File");
  const auto viewMenu = QT_TRANSLATE_NOOP("WindowCommands", "&View");
  const auto searchMenu = QT_TRANSLATE_NOOP("WindowCommands", "&Search");
  const auto command = [&](const char* id, const char* title, std::string key = {}) {
    add(id, searchMenu, title, key, [this, id] { catalog->searchBar->execute(id); }, Context::library);
  };
  command("search.focus", QT_TRANSLATE_NOOP("WindowCommands", "&Find"), "Ctrl+F");
  command("search.build", QT_TRANSLATE_NOOP("WindowCommands", "&Build Query…"));
  command("search.save", QT_TRANSLATE_NOOP("WindowCommands", "&Save Search…"));
  command("search.copy", QT_TRANSLATE_NOOP("WindowCommands", "&Copy Query"));
  command("search.rename", QT_TRANSLATE_NOOP("WindowCommands", "&Rename Saved Search…"));
  command("search.set", QT_TRANSLATE_NOOP("WindowCommands", "&Update Saved Search"));
  command("search.remove", QT_TRANSLATE_NOOP("WindowCommands", "&Delete Saved Search…"));
  command("search.formats", QT_TRANSLATE_NOOP("WindowCommands", "&Update Format Data"));
  const auto workspace = QT_TRANSLATE_NOOP("WindowCommands", "&Workspace");
  const auto panels = QT_TRANSLATE_NOOP("WindowCommands", "&View/&Panels");
  const auto toolbars = QT_TRANSLATE_NOOP("WindowCommands", "&View/Toolbars");
  const auto theme = QT_TRANSLATE_NOOP("WindowCommands", "&View/Th&eme");
  add("file.open", file, QT_TRANSLATE_NOOP("WindowCommands", "&Open Library…"),
      QKeySequence(QKeySequence::Open).toString(QKeySequence::PortableText).toStdString(), [this] { chooseLibrary(); });
  add("file.import", file, QT_TRANSLATE_NOOP("WindowCommands", "&Import…"), "",
      [this] { showImport(); }, Context::library);
  add("file.remember", file, QT_TRANSLATE_NOOP("WindowCommands", "Remember Current Library"), "",
      [this] { rememberLibrary(); }, Context::library);
  add("file.error", file, QT_TRANSLATE_NOOP("WindowCommands", "Error Details…"), "", [this] {
    showErrorDetails(this);
  });
  QKeySequence preferences(QKeySequence::Preferences);
#ifdef Q_OS_WIN
  preferences = QKeySequence(Qt::CTRL | Qt::Key_Comma);
#endif
  add("file.settings", file, QT_TRANSLATE_NOOP("WindowCommands", "&Settings…"),
      preferences.toString(QKeySequence::PortableText).toStdString(), [this] { settingsDialog(false); });
  add("file.exit", file, QT_TRANSLATE_NOOP("WindowCommands", "E&xit"), "Ctrl+Q", [this] { close(); });
  const auto toggle = [this](const char* name) {
    return [this, name] {
      auto* dock = findChild<QDockWidget*>(QString::fromLatin1(name));
      dock->setVisible(dock->isHidden());
    };
  };
  add("view.navigation", panels, QT_TRANSLATE_NOOP("WindowCommands", "&Navigation"), "", toggle("navigation"));
  add("view.preview", panels, QT_TRANSLATE_NOOP("WindowCommands", "&Preview"), "", toggle("preview"));
  add("view.files", panels, QT_TRANSLATE_NOOP("WindowCommands", "&Files"), "", toggle("files"));
  add("view.details", panels, QT_TRANSLATE_NOOP("WindowCommands", "&Details"), "", toggle("details"));
  add("view.jobs", panels, QT_TRANSLATE_NOOP("WindowCommands", "&Jobs"), "", toggle("jobs"));
  add("view.toolbar", toolbars, QT_TRANSLATE_NOOP("WindowCommands", "Tool&bar"), "",
      [this] { toolbar->setVisible(toolbar->isHidden()); });
  add("view.pending", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "&Show Pending Decisions"), "Ctrl+J",
      [this] { showJobs(); }, Context::library);
  add("view.toggle_catalog", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "Cards / Table"), "Ctrl+Shift+T",
      [this] { catalog->setTable(!catalog->isTable()); }, Context::library | Context::asset);
  add("view.cards", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "&Cards"), "",
      [this] { catalog->setTable(false); }, Context::library | Context::asset);
  add("view.table", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "&Table"), "",
      [this] { catalog->setTable(true); }, Context::library | Context::asset);
  add("view.blur_sensitive", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "Bl&ur Sensitive Assets"), "", [this] {
    config.data.blur_sensitive = actions.at("view.blur_sensitive")->isChecked();
    catalog->applySensitive();
    save(File::ui);
    if (config.data.blur_sensitive && config.data.sensitive_tags.empty())
      statusBar()->showMessage(tr("No tags selected. No pictures will be blurred."), rules::instructionMs);
  });
  add("view.tags", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "Ta&gs"), "",
      [this] { catalog->showTags(actions.at("view.tags")->isChecked()); }, Context::library | Context::asset);
  const auto field = [this, &add](const char* id, const char* title, bool app::CardFields::*member) {
    add(id, QT_TRANSLATE_NOOP("WindowCommands", "&View/Card &Fields"), title, "", [this, member] {
      auto fields = catalog->cardFields();
      fields.*member = !(fields.*member);
      catalog->setCardFields(fields);
    }, Context::library);
  };
  field("card.title", QT_TRANSLATE_NOOP("WindowCommands", "&Title"), &app::CardFields::title);
  field("card.formats", QT_TRANSLATE_NOOP("WindowCommands", "&Formats"), &app::CardFields::formats);
  field("card.files", QT_TRANSLATE_NOOP("WindowCommands", "File &Count"), &app::CardFields::file_count);
  field("card.size", QT_TRANSLATE_NOOP("WindowCommands", "&Size"), &app::CardFields::size);
  field("card.tooltips", QT_TRANSLATE_NOOP("WindowCommands", "T&ooltips"), &app::CardFields::tooltips);
  add("view.columns", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "Co&lumns…"), "",
      [this] { catalog->columns(QCursor::pos()); }, Context::asset);
  const auto sizes = QT_TRANSLATE_NOOP("WindowCommands", "&View/T&humbnail Size");
  add("size.small", sizes, QT_TRANSLATE_NOOP("WindowCommands", "&Small"), "", [this] { catalog->chooseSize(0); }, Context::library);
  add("size.medium", sizes, QT_TRANSLATE_NOOP("WindowCommands", "&Medium"), "", [this] { catalog->chooseSize(1); }, Context::library);
  add("size.large", sizes, QT_TRANSLATE_NOOP("WindowCommands", "&Large"), "", [this] { catalog->chooseSize(2); }, Context::library);
  const auto sorts = QT_TRANSLATE_NOOP("WindowCommands", "&View/&Sort By");
  const auto sort = [this, &add, sorts](const char* id, const char* title, int column) {
    add(id, sorts, title, "", [this, column] { catalog->setSort(column, catalog->sortOrder()); }, Context::library);
  };
  sort("sort.title", QT_TRANSLATE_NOOP("WindowCommands", "&Title"), AssetListModel::Title);
  sort("sort.files", QT_TRANSLATE_NOOP("WindowCommands", "&Files"), AssetListModel::Files);
  sort("sort.size", QT_TRANSLATE_NOOP("WindowCommands", "&Size"), AssetListModel::Size);
  sort("sort.added", QT_TRANSLATE_NOOP("WindowCommands", "&Added"), AssetListModel::Added);
  sort("sort.modified", QT_TRANSLATE_NOOP("WindowCommands", "&Modified"), AssetListModel::Modified);
  const auto direction = [this](Qt::SortOrder order) {
    auto* bar = catalog->searchBar;
    if (bar->query.value("sort", search::Json::object()).value("key", "") == "relevance") {
      bar->sort("relevance", order == Qt::AscendingOrder ? "asc" : "desc");
      catalog->reload();
    } else {
      catalog->setSort(catalog->table->horizontalHeader()->sortIndicatorSection(), order);
    }
  };
  add("sort.asc", sorts, QT_TRANSLATE_NOOP("WindowCommands", "As&cending"), "",
      [direction] { direction(Qt::AscendingOrder); }, Context::library);
  add("sort.desc", sorts, QT_TRANSLATE_NOOP("WindowCommands", "&Descending"), "",
      [direction] { direction(Qt::DescendingOrder); }, Context::library);
  const auto choose = [this](const char* value) {
    return [this, value] { config.data.theme = value; applyTheme(); save(File::ui); };
  };
  add("theme.system", theme, QT_TRANSLATE_NOOP("WindowCommands", "&System"), "", choose("system"));
  add("theme.light", theme, QT_TRANSLATE_NOOP("WindowCommands", "&Light"), "", choose("light"));
  add("theme.dark", theme, QT_TRANSLATE_NOOP("WindowCommands", "&Dark"), "", choose("dark"));
  const auto space = [this](const char* op) { return [this, op] { changeWorkspace(op); }; };
  add("workspace.save_current", workspace, QT_TRANSLATE_NOOP("WindowCommands", "&Save Workspace"), "", space("save_current"));
  add("workspace.save", workspace, QT_TRANSLATE_NOOP("WindowCommands", "Save Workspace &As…"), "", space("save"));
  add("workspace.switch", workspace, QT_TRANSLATE_NOOP("WindowCommands", "Switch &Workspace…"), "Ctrl+Shift+W", space("switch"));
  add("workspace.rename", workspace, QT_TRANSLATE_NOOP("WindowCommands", "&Rename Workspace…"), "", space("rename"));
  add("workspace.delete", workspace, QT_TRANSLATE_NOOP("WindowCommands", "&Delete Workspace…"), "", space("delete"));
  add("workspace.reset", workspace, QT_TRANSLATE_NOOP("WindowCommands", "&Undo Layout Changes"), "", space("reset"));
  add("workspace.default", workspace, QT_TRANSLATE_NOOP("WindowCommands", "Use Default &Layout"), "", space("default"));
  add("tools.palette", viewMenu, QT_TRANSLATE_NOOP("WindowCommands", "Command &Palette…"), "Ctrl+Shift+P",
      [this] { paletteDialog(); });
  const auto helpMenu = QT_TRANSLATE_NOOP("WindowCommands", "&Help");
  add("help.guide", helpMenu, QT_TRANSLATE_NOOP("WindowCommands", "&User Guide"), "F1",
      [this] { showHelp("gui/index.md"); });
  add("help.changelog", helpMenu, QT_TRANSLATE_NOOP("WindowCommands", "&What's New"), "",
      [this] { showHelp("gui/changelog.md"); });
  add("tools.shortcuts", helpMenu,
      QT_TRANSLATE_NOOP("WindowCommands", "&Keyboard Shortcuts…"), "",
      [this] { settingsDialog(true); });
  add("help.history", helpMenu, QT_TRANSLATE_NOOP("WindowCommands", "&Message History…"), "",
      [this] { showHistory(); });
  add("help.diagnostics", helpMenu, QT_TRANSLATE_NOOP("WindowCommands", "Export &Diagnostics…"), "",
      [this] { exportDiagnostics(); });
  const auto feedback = [this](const QString& form) {
    QUrl url(QStringLiteral("https://github.com/Y2Kill/3D_am/issues/new"));
    QUrlQuery query;
    query.addQueryItem("template", form);
    query.addQueryItem("version", QString::fromLatin1(am::kAppVersion));
    query.addQueryItem("os", feedbackSystem());
    url.setQuery(query);
    if (!QDesktopServices::openUrl(url))
      statusBar()->showMessage(tr("Could not open the browser. Use Help → Copy Report Template."), rules::instructionMs);
  };
  add("help.bug", helpMenu, QT_TRANSLATE_NOOP("WindowCommands", "&Report a Bug…"), "",
      [feedback] { feedback("bug.yml"); });
  add("help.feature", helpMenu, QT_TRANSLATE_NOOP("WindowCommands", "&Suggest a Feature…"), "",
      [feedback] { feedback("feature.yml"); });
  add("help.copyReport", helpMenu, QT_TRANSLATE_NOOP("WindowCommands", "&Copy Report Template"), "", [this] {
    QApplication::clipboard()->setText(tr("AM version: %1\nOS: %2\n\nSteps:\n\nExpected:\n\nActual:\n")
                                          .arg(QString::fromLatin1(am::kAppVersion), feedbackSystem()));
    statusBar()->showMessage(tr("Report copied to the clipboard."), rules::notificationMs);
  });
  add("help.about", helpMenu, QT_TRANSLATE_NOOP("WindowCommands", "&About…"), "",
      [this] {
        QDialog about(this);
        about.setObjectName("aboutDialog");
        about.setWindowTitle(tr("About"));
        auto* layout = new QVBoxLayout(&about);
        rules::applySpacing(layout);
        auto* summary = new QLabel(&about);
        summary->setObjectName("aboutSummary");
        summary->setTextFormat(Qt::PlainText);
        summary->setWordWrap(true);
        summary->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        const auto version = QString::fromLatin1(am::kAppVersion);
        const auto qt = QString::fromLatin1(qVersion());
        summary->setText(tr("AM Asset Catalog\n%1\n\nGNU GPL version 3 only (GPL-3.0-only). "
                            "This program comes without warranty.\nQt %2\nSettings: %3")
                             .arg(version, qt, QDir::toNativeSeparators(config.displayPath)));
        summary->setToolTip(tr("Source: %1").arg(config.source));
        auto* heading = new QHBoxLayout;
        heading->addWidget(icons::label(QApplication::windowIcon(), 2 * icons::side), 0, Qt::AlignTop);
        heading->addWidget(summary, 1);
        layout->addLayout(heading);
        auto* notices = new QTextBrowser(&about);
        notices->setObjectName("aboutNotices");
        notices->setOpenLinks(false);
        notices->hide();
        layout->addWidget(notices);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &about);
        auto* licenses = buttons->addButton(tr("Third-Party Licenses"), QDialogButtonBox::ActionRole);
        auto* copy = buttons->addButton(tr("Copy"), QDialogButtonBox::ActionRole);
        copy->setObjectName("copyAbout");
        connect(copy, &QPushButton::clicked, &about, [version, qt] {
          QApplication::clipboard()->setText(tr("AM Asset Catalog %1\nQt %2\nOS: %3").arg(version, qt, feedbackSystem()));
        });
        licenses->setObjectName("aboutLicenses");
        licenses->setCheckable(true);
        connect(licenses, &QPushButton::toggled, &about, [notices, &about](bool show) {
          if (show && notices->document()->isEmpty()) {
            auto base = QCoreApplication::applicationDirPath();
#ifdef Q_OS_LINUX
            base += "/..";
#endif
            QFile file(base + "/licenses/THIRD_PARTY.md");
            if (file.open(QIODevice::ReadOnly) && file.size() > 0)
              notices->setMarkdown(QString::fromUtf8(file.readAll()));
            else
              notices->setPlainText(tr("Third-party notices are unavailable in this build."));
          }
          notices->setVisible(show);
          about.adjustSize();
        });
        connect(buttons, &QDialogButtonBox::rejected, &about, &QDialog::reject);
        layout->addWidget(buttons);
        licenses->setAutoDefault(false);
        copy->setAutoDefault(false);
        buttons->button(QDialogButtonBox::Close)->setDefault(true);
        buttons->button(QDialogButtonBox::Close)->setFocus();
        rules::sizeToContents(about);
        about.exec();
      });
}

static bool panelCommand(std::string_view id) {
  return id == "view.navigation" || id == "view.details" || id == "view.files" ||
         id == "view.preview" || id == "view.jobs";
}

bool MainWindow::available(std::string_view id) const {
  if (panelCommand(id)) return hasLibrary();
  if (id == "file.exit") return true;
  if (!loaded) return false;
  if (id == "library.connect") return !options.safe && !opening && !finishing;
  if (id == "library.rename") return hasLibrary() && jobsWindow->writable() && !options.safe;
  if (id == "library.new") return !options.safe && !opening && !finishing;
  if (id == "library.restore") return !opening && !finishing;
  if (id.starts_with("jobs.")) return jobsWindow && jobsWindow->canApply(QString::fromStdString(std::string(id.substr(5))));
  if (id == "library.verify") return jobsWindow && jobsWindow->writable();
  if (id == "edit.write") return drafts->canWrite();
  if (id == "edit.discard") return drafts->canDiscard();
  if (id == "asset.open_copy" || id == "asset.check_copy")
    return workingCopies->available(fileActions->activePane(),id == "asset.open_copy");
  if (id == "asset.new") return fileActions->reason().isEmpty();
  if ((id == "asset.replace_file" || id == "asset.remove_file") && !fileActions->activePane()->singleFileHint().isEmpty()) return false;
  if (id == "asset.add_files" || id == "asset.replace_file" || id == "asset.remove_file")
    return catalog->selectionCount() == 1 && fileActions->reason(fileActions->activePane()).isEmpty();
  if (id == "asset.switch_edit") return !switching && !options.safe && catalog->selectionCount() == 1 &&
      catalog->foreignSelection() && !catalog->model->row(catalog->selection->selection().first().top()).trashed;
  if (id == "asset.mark" || id == "asset.clear_mark") {
    if (!owner || attentionWrite || finishing || !jobsWindow->writable() || !drafts->editable() || catalog->traversing() ||
        catalog->foreignSelection()) return false;
    for (const auto& range : catalog->selection->selection())
      for (int i = range.top(); i <= range.bottom(); ++i)
        if (catalog->model->row(i).marked == (id == "asset.clear_mark")) return true;
    return false;
  }
  if (id == "asset.export") return !options.safe && catalog->selectionCount() > 0;
  if (id == "asset.edit_details") return !catalog->foreignSelection() && catalog->selectionCount() == 1 && !catalog->inspector->editedAsset().isEmpty();
  if (id == "asset.set_cover") return catalog->selectionCount() == 1 && fileActions->activePane()->canSetCover();
  if (bulkCommand(id)) return bulk && bulk->available(id);
  if (id.starts_with("search.")) return hasLibrary() && catalog->searchBar->enabled(id);
  if (id == "card.tooltips") return config.data.show_tooltips;
  if (id == "view.columns") return catalog->isTable();
  if (id == "file.remember") return !options.safe && config.canSave(File::ui) && config.canSave(File::libraries);
  if (id == "file.error") return !errorText.isEmpty();
  if (id == "view.blur_sensitive" || id.starts_with("theme.")) return !options.safe && config.canSave(File::ui);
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
  QList<QAction*> trashActions;
  auto all = commands.all();
  std::stable_sort(all.begin(), all.end(), [](const auto* a, const auto* b) { return mainRank(a) < mainRank(b); });
  for (const auto* command : all) {
    auto* action = new QAction(icons::command(command->id), label(command->title), this);
    actions[command->id] = action;
    if (command->id == "asset.trash") {
      action->setShortcutContext(Qt::WidgetShortcut);
      catalog->cards->addAction(action);
      catalog->table->addAction(action);
    }
    if (command->id == "asset.mark" || command->id == "asset.clear_mark" ||
        command->id == "asset.trash" || command->id == "asset.open_copy" || command->id == "asset.check_copy")
      action->setAutoRepeat(false);
    if (command->id.starts_with("card.")) action->setCheckable(true);
    action->setObjectName(QString::fromStdString(command->id));
    connect(action, &QAction::triggered, this, [this, command] { invoke(command->id); });
    const auto path = mainGroup(*command);
    const auto group = groupKey(path);
    const bool assetGroup = group == "Asset" || group.starts_with("Asset/");
    if ((assetGroup && command->id != "asset.new" && !am::contracts::any(command->contexts, Context::asset | Context::selection)) ||
        (command->id.starts_with("asset.") && menuRank(command) == shellCommands.end()) ||
        command->id.starts_with("jobs.") || command->id == "view.toggle_catalog" ||
        command->id == "file.remember" || command->id == "file.error") {
      addAction(action);  // Keep the configurable shortcut active without a menu entry.
      continue;
    }

    // Index by untranslated paths. Mnemonics belong to the displayed label only.
    const auto parts = QString::fromStdString(group).split('/');
    const auto titles = label(path).split('/');
    QMenu* parent = nullptr;
    QString key;
    for (qsizetype i = 0; i < parts.size(); ++i) {
      key = key.isEmpty() ? parts[i] : key + "/" + parts[i];
      if (!menus.contains(key)) {
        auto* child = new QMenu(titles.value(i, parts[i]), this);
        menus.insert(key, child);
        if (!parent) menuBar()->addMenu(child);
        else {
          if (key == "View/Card Fields" || key == "View/Panels") parent->addSeparator();
          parent->addMenu(child);
        }
      }
      parent = menus.value(key);
    }
    if (newSection(command->id)) parent->addSeparator();
    if (command->id == "asset.restore" || command->id == "asset.purge" ||
        command->id == "search.formats" || command->id.starts_with("card.") || command->id == "view.tags")
      addAction(action);
    if (trashAction(command->id)) trashActions.append(action);
    else parent->addAction(action);
    if (command->id.starts_with("theme.") && options.safe) {
      parent->setToolTipsVisible(true);
      action->setToolTip(tr("Safe mode: settings are read-only"));
    }
    if (command->id == "view.pending") {
      indicator->setIcon(action->icon());
      connect(indicator, &QToolButton::clicked, this, [this] { jobsWindow->openCenter({}, true); });
    }
  }
  // Keep extensions and their submenus ahead of the final destructive section.
  for (const auto id : shellCommands)
    if (id.starts_with("asset.") && id != "asset.new" && !trashAction(id))
      catalogActions.append(actions.at(std::string(id)));
  for (auto* item : menus.value("Asset")->actions())
    if (!item->isSeparator() && item != actions.at("asset.new") && !catalogActions.contains(item))
      catalogActions.append(item);
  catalogActions.append(menus.value("Asset")->addSeparator());
  catalogActions.append(trashActions);
  menus.value("Asset")->addActions(trashActions);
  menus.value("Jobs")->setObjectName("jobsMenu");
  menus.value("Help")->setObjectName("helpMenu");
  menus.value("Asset")->setObjectName("assetMenu");
  menus.value("Library")->setObjectName("libraryMenu");
  for (auto name : {"Edit", "Library", "Asset"}) menus.value(name)->setToolTipsVisible(true);
  auto* search = menus.value("Search");
  search->setToolTipsVisible(true);
  menus.value("View/Panels")->setToolTipsVisible(true);
  menus.value("Workspace")->setToolTipsVisible(true);
  const auto radio = [this](std::initializer_list<const char*> ids) {
    auto* group = new QActionGroup(this);
    for (auto id : ids) {
      auto* action = actions.at(id);
      action->setCheckable(true);
      group->addAction(action);
    }
  };
  radio({"theme.system", "theme.light", "theme.dark"});
  radio({"view.cards", "view.table"});
  radio({"size.small", "size.medium", "size.large"});
  radio({"sort.title", "sort.size", "sort.files", "sort.added", "sort.modified"});
  radio({"sort.asc", "sort.desc"});
  actions.at("view.tags")->setCheckable(true);
  actions.at("view.blur_sensitive")->setCheckable(true);
  toolbar->setIconSize(QSize(icons::side, icons::side));
  toolbar->addAction(actions.at("file.import"));
  toolbar->addAction(actions.at("asset.new"));
  toolbar->addSeparator();
  for (const auto* id : {"workspace.switch", "tools.palette"})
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
  const auto all = commands.all();
  const auto keys = resolveKeys(all, config.data.keys);
  auto active = contexts(hasLibrary(), catalog->selectionCount());
  if (fileActions->activePane()->files->currentItem()) active = active | Context::file;
  actions.at(catalog->isTable() ? "view.table" : "view.cards")->setChecked(true);
  auto count = catalog->selectionCount();
  const bool foreign = catalog->foreignSelection();
  const bool one = foreign && count == 1;
  bool marked = false, unmarked = false, trash = false, live = false;
  for (const auto& range : catalog->selection->selection())
    for (int i = range.top(); i <= range.bottom() && !(marked && unmarked && trash && live); ++i) {
      const auto& row = catalog->model->row(i);
      (row.marked ? marked : unmarked) = true;
      (row.trashed ? trash : live) = true;
    }
  actions.at("asset.mark")->setVisible(!one && (unmarked || !count));
  actions.at("asset.clear_mark")->setVisible(!one && marked);
  auto* change = actions.at("asset.switch_edit");
  change->setVisible(one);
  if (one) {
    const auto& row = catalog->model->row(catalog->selection->selection().first().top());
    change->setText(tr("Make &Library Current and Edit — %1").arg(QString(row.libraryName).replace("&", "&&")));
  }
  const bool bin = catalog->searchBar->query.value("trash", "exclude") == "only";
  const bool showDeleted = !one && (count ? trash : bin);
  const bool showLive = !one && (count ? live : !bin);
  actions.at("asset.edit_details")->setVisible(!one);
  actions.at("asset.bulk")->setVisible(count >= 2 && !bin && !trash);
  actions.at("asset.trash")->setVisible(showLive);
  actions.at("asset.restore")->setVisible(showDeleted);
  actions.at("asset.purge")->setVisible(showDeleted);
  for (auto id : {"asset.bulk", "asset.trash", "asset.restore", "asset.purge"}) {
    const auto reason = !count ? tr("Select an asset first.") :
                        foreign ? tr("Select assets from the current library only.") :
                        trash && !bin ? tr("Open Trash to work with deleted assets.") :
                        !available(id) ? tr("Library changes are currently unavailable.") : QString();
    actions.at(id)->setToolTip(reason);
  }
  actions.at("asset.bulk")->setText(count > 1 ? tr("&Edit %1 Assets…").arg(count) :
                                  label(commands.find("asset.bulk")->title));
  const bool rows = catalog->isTable();
  menus.value("View/Card Fields")->menuAction()->setVisible(!rows);
  actions.at("view.columns")->setVisible(rows);
  menus.value("View/Thumbnail Size")->setTitle(rows ? tr("&Row Height") : tr("T&humbnail Size"));
  // Preserve actions shared with the catalog popup and status bar when a menu entry disappears.
  auto place = [&](const char* menu, const char* id, bool show, const char* before = nullptr) {
    auto* parent = menus.value(menu);
    auto* item = actions.at(id);
    if (parent->actions().contains(item) == show) return;
    if (show) parent->insertAction(before ? actions.at(before) : nullptr, item);
    else parent->removeAction(item);
  };
  place("Asset", "asset.restore", showDeleted);
  place("Asset", "asset.purge", showDeleted);
  place("Asset", "asset.trash", showLive, showDeleted ? "asset.restore" : nullptr);
  place("Library", "search.formats", available("search.formats"), "library.backup");
  int preset = 0;
  for (auto id : {"size.small", "size.medium", "size.large"}) {
    actions.at(id)->setChecked(rows ? catalog->rowHeight() == config.data.table_row_heights[preset] :
                                     catalog->thumbnailSize() == config.data.thumbnail_sizes[preset]);
    ++preset;
  }
  const auto& fields = catalog->cardFields();
  actions.at("card.title")->setChecked(fields.title);
  actions.at("card.formats")->setChecked(fields.formats);
  actions.at("card.files")->setChecked(fields.file_count);
  actions.at("card.size")->setChecked(fields.size);
  actions.at("card.tooltips")->setChecked(fields.tooltips);
  const auto sort = catalog->searchBar->query.value("sort", search::Json::object());
  const auto key = sort.value("key", catalog->sortKey().toStdString());
  if (key == "relevance") {
    for (auto name : {"sort.title", "sort.size", "sort.files", "sort.added", "sort.modified"}) {
      auto* action = actions.at(name);
      if (action->isChecked()) {
        action->actionGroup()->setExclusive(false);
        action->setChecked(false);
        action->actionGroup()->setExclusive(true);
      }
    }
  } else
    actions.at("sort." + key)->setChecked(true);
  actions.at(sort.value("dir", "desc") == "asc" ? "sort.asc" : "sort.desc")->setChecked(true);
  for (const auto* command : all) {
    auto* action = actions.at(command->id);
    if (panelCommand(command->id)) action->setToolTip(hasLibrary() ? QString() : tr("Open a library to show panels."));
    action->setEnabled(available(command->id) && am::contracts::any(command->contexts, active));
    if (command->id == "file.import")
      action->setToolTip(hasLibrary() ? QString() : tr("Open a library first."));
    if (command->id == "asset.new") action->setToolTip(fileActions->reason());
    if (command->id == "asset.add_files") action->setToolTip(fileActions->reason(fileActions->activePane()));
    if (command->id == "asset.set_cover") action->setToolTip(fileActions->activePane()->coverHint());
    if (command->id == "asset.replace_file" || command->id == "asset.remove_file" || command->id == "asset.open_copy") {
      const auto reason = fileActions->activePane()->singleFileHint();
      action->setToolTip(!reason.isEmpty() ? reason : label(command->title));
    }
    if (command->id == "asset.edit_details")
      action->setToolTip(foreign && !one ? tr("Select assets from the current library only.") :
                                   catalog->inspector->editHint());
    if (options.safe && (command->id.starts_with("edit.") || bulkCommand(command->id)))
      action->setToolTip(tr("Safe mode: library changes are disabled."));
    if (command->id == "search.save" && !options.safe)
      action->setToolTip(catalog->searchBar->pendingText() ? tr("Waiting for the search text to be checked.") :
                         catalog->searchBar->invalidQuery() ? tr("Correct the search text first.") : QString());
    if (options.safe && command->id.starts_with("search.") && command->id != "search.copy" &&
        command->id != "search.focus" && command->id != "search.build")
      action->setToolTip(tr("Safe mode: library changes are disabled."));
    if (command->id == "view.blur_sensitive") {
      action->setChecked(config.data.blur_sensitive);
      action->setToolTip(options.safe ? tr("Safe mode: settings are read-only") :
          !config.canSave(File::ui) ? tr("Settings are read-only.") :
          config.data.sensitive_tags.empty() ? tr("No tags selected. No pictures will be blurred.") : QString());
    }
    if (command->id == "view.tags") action->setChecked(catalog->tagsVisible());
    if (command->id == "workspace.save_current")
      action->setToolTip(options.safe ? tr("Safe mode: settings are read-only") :
        config.data.active == "Default" ? tr("Default cannot be overwritten. Use Save Workspace As…") : action->text());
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
  auto candidates = commands.for_context(place.context);
  std::stable_sort(candidates.begin(), candidates.end(), [](const auto* a, const auto* b) {
    return menuRank(a) < menuRank(b);
  });
  for (const auto* command : candidates) {
    auto* action = actions.at(command->id);
    // Theme is exclusive in the main menu but is never a contextual choice.
    const bool shared = (action->actionGroup() && !command->id.starts_with("theme.")) ||
                        command->id == "view.tags" || command->id.starts_with("card.");
    if (!shared && (menuRank(command) != shellCommands.end() || command->contexts == Context::global)) continue;
    const auto group = groupKey(command->group);
    const auto slot = std::find_if(place.groups.begin(), place.groups.end(), [&](const auto& key) {
      return key == command->id || (command->id != "view.columns" && groupKey(key) == group);
    });
    if (slot == place.groups.end()) continue;
    if (!shared) {
      // The clicked object can differ from the current selection in the main window.
      action = new QAction(action->icon(), label(command->title), menu.get());
      action->setObjectName(QString::fromStdString(command->id));
      action->setEnabled(available(command->id));
      action->setToolTip(actions.at(command->id)->toolTip());
      if (command->id.starts_with("search.")) menu->setToolTipsVisible(true);
      connect(action, &QAction::triggered, this, [this, command] { invoke(command->id); });
    }
    sections[static_cast<std::size_t>(slot - place.groups.begin())].append(action);
  }
  for (std::size_t i = 0; i < sections.size(); ++i) {
    const auto& section = sections[i];
    if (section.empty()) continue;
    const auto key = QString::fromStdString(groupKey(place.groups[i]));
    const auto* source = menus.value(key);
    if (source && (key.contains('/') || key == "View")) {
      auto* child = menu->addMenu(source->title());
      for (auto* action : section) {
        if (action == actions.at("sort.asc")) child->addSeparator();
        child->addAction(action);
      }
    } else {
      appendSection(menu.get(), section);
    }
  }
  return menu->isEmpty() ? nullptr : menu.release();
}

QMenu* MainWindow::createPopupMenu() { return nullptr; }

void MainWindow::paletteDialog() {
  QDialog dialog(this);
  dialog.setObjectName("commandPalette");
  dialog.setWindowTitle(tr("Command Palette"));
  dialog.resize(520, 410);
  auto* layout = new QVBoxLayout(&dialog);
  auto* filter = new QLineEdit(&dialog);
  filter->setPlaceholderText(tr("Find a command or menu"));
  filter->setAccessibleName(filter->placeholderText());
  auto* list = new QTreeWidget(&dialog);
  list->setAccessibleName(dialog.windowTitle());
  list->setColumnCount(2);
  list->setHeaderHidden(true);
  list->setRootIsDecorated(false);
  list->header()->setStretchLastSection(false);
  list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  layout->addWidget(filter);
  layout->addWidget(list);
  auto candidates = commands.for_context(contexts(hasLibrary(), catalog->selectionCount()));
  for (const auto* command : menuOrder(std::move(candidates), catalog->isTable())) {
    const auto* action = actions.at(command->id);
    if (!action->isEnabled()) continue;
    const auto path = commandPath(*command, catalog->isTable(), action->text());
    auto* item = new QTreeWidgetItem(list, {path, action->shortcut().toString(QKeySequence::NativeText)});
    item->setIcon(0, icons::aligned(action->icon()));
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
