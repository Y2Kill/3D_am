#include "window_rules.hpp"
#include "tag_manager.hpp"
#include "separate_window.hpp"
#include "asset_model.hpp"

#include "bulk_controller.hpp"
#include "catalog.hpp"
#include "draft_queue.hpp"
#include "search.hpp"
#include "translations.hpp"
#include "window.hpp"
#include "am/foundation/tag_key.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QTabBar>
#include <QTreeView>
#include <QVBoxLayout>
#include <algorithm>
#include <limits>
#include <set>
#include <utility>

namespace query = am::catalog::query;
namespace {
QString text(const std::string& s) { return QString::fromStdString(s); }
QString counts(query::Counts c) {
  return c.trash ? TagManager::tr("%1 +%2 in Trash").arg(c.active).arg(c.trash) : QString::number(c.active);
}
QString keyFor(const std::string& spelling) {
  auto key = am::unicode::tag_search_key(spelling);
  return key ? text(*key) : QString();
}
QLabel* info() {
  auto* label = new QLabel;
  label->setWordWrap(true);
  label->setTextFormat(Qt::PlainText);
  label->setTextInteractionFlags(Qt::TextSelectableByMouse);
  return label;
}
constexpr int Identity = Qt::UserRole + 1, FilterMask = Identity + 1, SearchTerms = FilterMask + 1;
class ManagerProxy final : public QSortFilterProxyModel {
 public:
  using QSortFilterProxyModel::QSortFilterProxyModel;
  void mode(int n) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    mask = 1 << n;
    endFilterChange(Direction::Rows);
#else
    mask = 1 << n;
    invalidateRowsFilter();
#endif
  }
 private:
  int mask = 1;
  bool filterAcceptsRow(int n, const QModelIndex& parent) const override {
    return (sourceModel()->index(n, 0, parent).data(FilterMask).toInt() & mask) &&
           QSortFilterProxyModel::filterAcceptsRow(n, parent);
  }
};
}  // namespace

namespace {
void dialogButtons(QDialog& dialog, QFormLayout* form) {
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
  form->addRow(buttons);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
}

bool isPlugin(const query::Json& definition) {
  return definition.value("type", "").starts_with("plugin:") || definition.value("id", "").starts_with("plugin:");
}
}  // namespace

void MainWindow::manage(const std::string& tag, const std::vector<std::string>& path) {
  if (!hasLibrary()) return;
  if (!manager) manager = new TagManager(this);
  manager->reveal(tag, path);
  bringForward(manager);
}

void MainWindow::manageMenu(QMenu* menu, const std::string& tag, const std::vector<std::string>& path) {
  if (!menu->isEmpty()) menu->addSeparator();
  auto* action = menu->addAction(path.empty() ? tr("Manage Tags…") : tr("Manage Categories…"));
  action->setObjectName("manageValue");
  connect(action, &QAction::triggered, this, [this, tag, path, epoch = generation] {
    if (epoch == generation) manage(tag, path);
  });
}

TagManager::TagManager(MainWindow* w) : QDialog(w), window(w) {
  setObjectName("tagManager");
  setWindowTitle(tr("Manage Tags & Categories"));
  resize(900, 610);
  auto* layout = new QVBoxLayout(this);
  tabs = new QTabBar;
  tabs->setObjectName("managerTabs");
  tabs->setAccessibleName(tr("Library metadata"));
  tabs->setExpanding(false);
  tabs->addTab(tr("Tags"));
  tabs->addTab(tr("Categories"));
  tabs->addTab(tr("Fields"));
  layout->addWidget(tabs);
  auto* controls = new QHBoxLayout;
  search = new QLineEdit;
  search->setClearButtonEnabled(true);
  if (auto* clearButton = search->findChild<QToolButton*>()) clearButton->setAccessibleName(tr("Clear search"));
  search->setObjectName("managerSearch");
  controls->addWidget(search, 1);
  auto* add = buttons["newTag"] = new QPushButton(tr("Add Tag"));
  add->setObjectName("newTag");
  add->setAutoDefault(false);
  add->setToolTip(tr("Add the typed tag to the library dictionary. Asset files are not touched."));
  controls->addWidget(add);
  connect(add, &QPushButton::clicked, this, &TagManager::addTag);
  filter = new QComboBox;
  filter->setObjectName("managerFilter");
  filter->setAccessibleName(tr("Tag filter"));
  filter->addItems({tr("All"), tr("Not in dictionary"), tr("Synonyms"), tr("Unused"), tr("Mixed spellings")});
  controls->addWidget(filter);
  auto* refresh = new QPushButton(tr("Refresh"));
  refresh->setAutoDefault(false);
  controls->addWidget(refresh);
  connect(refresh, &QPushButton::clicked, this, &TagManager::reload);
  layout->addLayout(controls);
  hidden = info();
  hidden->setObjectName("hiddenTag");
  layout->addWidget(hidden);
  auto* body = new QHBoxLayout;
  layout->addLayout(body, 1);
  tree = new QTreeView;
  tree->setObjectName("managerList");
  tree->setUniformRowHeights(true);
  tree->setAlternatingRowColors(true);
  tree->setSelectionBehavior(QAbstractItemView::SelectRows);
  tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
  tree->header()->setStretchLastSection(false);
  model = new QStandardItemModel(this);
  auto* rows = new ManagerProxy(this);
  proxy = rows;
  proxy->setSourceModel(model);
  proxy->setRecursiveFilteringEnabled(true);
  proxy->setFilterRole(SearchTerms);
  proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
  tree->setModel(proxy);
  body->addWidget(tree, 1);
  auto* scroll = new QScrollArea;
  scroll->setAccessibleName(tr("Selection details"));
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setMinimumWidth(scroll->fontMetrics().horizontalAdvance(tr("Keep old spelling as a synonym")) +
                          4 * scroll->fontMetrics().height());
  auto* side = new QWidget;
  auto* column = new QVBoxLayout(side);
  column->setContentsMargins(2, 0, 8, 0);
  detail = info();
  detail->setObjectName("managerDetails");
  column->addWidget(detail);
  owners = info();
  owners->setObjectName("managerOwners");
  column->addWidget(owners);
  actions = new QWidget;
  auto* groups = new QVBoxLayout(actions);
  groups->setContentsMargins(0, 0, 0, 0);
  groups->addWidget(tagActions = createTags());
  groups->addWidget(categoryActions = createCategories());
  categoryActions->hide();
  groups->addWidget(fieldActions = createFields());
  fieldActions->hide();
  column->addWidget(actions);
  column->addStretch();
  scroll->setWidget(side);
  body->addWidget(scroll);
  notice = info();
  notice->setObjectName("managerStatus");
  layout->addWidget(notice);
  connect(tabs, &QTabBar::currentChanged, this, [this] {
    selected.clear();
    search->clear();
    filter->setCurrentIndex(0);
    populate();
  });
  connect(search, &QLineEdit::textChanged, this, [this](const QString& s) {
    proxy->setFilterFixedString(s.trimmed());
    if (!s.isEmpty() && tabs->currentIndex() == 1) tree->expandAll();
    updateActions();
  });
  connect(filter, &QComboBox::currentIndexChanged, rows, &ManagerProxy::mode);
  connect(filter, &QComboBox::currentIndexChanged, this, &TagManager::updateActions);
  connect(tree->selectionModel(), &QItemSelectionModel::selectionChanged, this, &TagManager::selection);
  connect(this, &QDialog::finished, this, [this] {
    loading.request_stop();
    counting.request_stop();
    selecting.request_stop();
    if (window->manager == this) window->manager.clear();
    // A nested dialog lives on the stack of our own slot. Let it unwind first.
    auto* nested = QApplication::activeModalWidget();
    if (!nested || nested->parent() != this) { deleteLater(); return; }
    connect(nested, &QObject::destroyed, this, &QObject::deleteLater);
    nested->close();
  });
  connect(w->catalog->model, &AssetListModel::stale, this, &TagManager::reload);
  connect(w->drafts, &DraftQueue::committed, this, &TagManager::reload);
  connect(w->drafts, &DraftQueue::progress, this, &TagManager::updateActions);
  connect(w->drafts, &DraftQueue::changed, this, &TagManager::updateActions);
  connect(w->bulk, &BulkController::finished, this, &TagManager::reload);
  reload();
}

void TagManager::message(const QString& s) {
  notice->setText(s);
  notice->setVisible(!s.isEmpty());
}

bool TagManager::writable() const {
  return ready && values.writable && window->drafts->editable() && !writing && !selectingAssets;
}

void TagManager::reload() {
  if (loading.stop_requested() || (window->manager && window->manager != this)) return;
  loading.request_stop();
  loading = {};
  ready = false;
  updateActions();
  message(tr("Loading library values and counts…"));
  auto* w = window;
  w->libraryWorker.start([w, self = QPointer<TagManager>(this), token = loading.get_token(),
                          root = w->libraryPath.toStdU16String()] {
    if (token.stop_requested()) return;
    auto reader = query::Service::open(root);
    auto result = reader ? reader->manager_values({token, {}}) : am::Result<query::ManagerValues>(reader.error());
    QMetaObject::invokeMethod(w, [self, token, result = std::move(result)]() mutable {
      if (!self || token.stop_requested()) return;
      if (!result || result->library != self->window->libraryId.toStdString()) {
        self->message(guiMessage(result ? "am.library.config_invalid" : result.error().message_id));
        return;
      }
      self->values = std::move(*result);
      self->ready = true;
      self->populate();
      self->message(self->window->options.safe ? tr("Safe mode. Viewing only.") :
                    !self->values.writable || !self->window->config.writable ? tr("Read-only. Editing is disabled.") : QString());
    });
  });
}

void TagManager::reveal(const std::string& tag, const std::vector<std::string>& path) {
  if (tag.empty() && path.empty()) return;
  tabs->setCurrentIndex(path.empty() ? 0 : 1);
  requested = path.empty() ? keyFor(tag) : text(Json(path).dump());
  tree->setFocus();
  if (ready) revealRequested();
}

void TagManager::revealRequested() {
  if (requested.isEmpty()) return;
  auto find = [&] { return proxy->match(proxy->index(0, 0), Identity, requested, 1,
                                        Qt::MatchExactly | Qt::MatchRecursive); };
  if (find().isEmpty()) {
    filter->setCurrentIndex(0);
    search->clear();
  }
  auto match = find();
  if (match.isEmpty()) return;
  auto index = match.first();
  for (auto p = index.parent(); p.isValid(); p = p.parent()) tree->expand(p);
  tree->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
  tree->scrollTo(index);
  requested.clear();
}

void TagManager::populate() {
  const int tab = tabs->currentIndex();
  int scroll = tree->verticalScrollBar()->value();
  auto previous = selected;
  QSet<QString> open;
  if (tree->rootIsDecorated()) {
    for (auto* item : model->findItems("*", Qt::MatchWildcard | Qt::MatchRecursive))
      if (tree->isExpanded(proxy->mapFromSource(item->index()))) open.insert(item->data(Identity).toString());
  }
  filter->setVisible(tab == 0);
  buttons["newTag"]->setVisible(tab == 0);
  search->setPlaceholderText(tab ? tr("Search this list") : tr("Search or add a tag"));
  search->setAccessibleName(search->placeholderText());
  tagActions->setVisible(tab == 0);
  categoryActions->setVisible(tab == 1);
  fieldActions->setVisible(tab == 2);
  tree->setRootIsDecorated(tab == 1);
  tree->setSelectionMode(tab == 0 ? QAbstractItemView::ExtendedSelection : QAbstractItemView::SingleSelection);
  tree->setAccessibleName(tabs->tabText(tab));
  QSignalBlocker guard(tree->selectionModel());
  model->clear();
  QHash<QString, QStandardItem*> byId;
  auto row = [&](QStandardItem* parent, const QString& id, QStringList cells, int mask = 1, QString terms = {}) {
    QList<QStandardItem*> items;
    for (const auto& cell : cells) {
      auto* item = new QStandardItem(cell);
      item->setToolTip(cell);
      items << item;
    }
    auto* first = items.first();
    first->setData(id, Identity);
    first->setData(mask, FilterMask);
    first->setData(cells.first() + " " + terms, SearchTerms);
    byId.insert(id, first);
    parent->appendRow(items);
    return first;
  };
  auto* root = model->invisibleRootItem();
  if (!tab) {
    model->setHorizontalHeaderLabels({tr("Tag"), tr("Status"), tr("Assets")});
    for (const auto& [key, tag] : values.tags) {
      bool alias = !tag.canonical.empty();
      QString state = alias ? tr("Synonym of %1").arg(text(values.tags.at(tag.canonical).display)) :
                      tag.dictionary ? tr("In dictionary") : tr("Not in dictionary");
      const int mask = 1 | (!alias && !tag.dictionary ? 2 : 0) | (alias || !tag.links.empty() ? 4 : 0) |
                       (!tag.owners.active ? 8 : 0) | (tag.spellings.size() > 1 ? 16 : 0);
      row(root, text(key), {text(tag.display), state, counts(tag.owners)}, mask, text(key));
    }
  }
  if (tab == 1) {
    model->setHorizontalHeaderLabels({tr("Category"), tr("Status"), tr("Direct"), tr("Branch")});
    std::map<query::CategoryPath, QStandardItem*> parents;
    parents[{}] = root;
    for (const auto& [path, item] : values.categories) {
      auto prefix = path;
      prefix.pop_back();
      const auto name = item.display.empty() ? text(path.back()) : text(item.display);
      auto* first = row(parents.at(prefix), text(Json(path).dump()),
                        {name, item.dictionary ? tr("In library tree") : tr("Not in library tree"),
                         counts(item.direct), counts(item.branch)}, 1, text(path.back()));
      first->setData(qlonglong(item.position), Qt::UserRole);
      parents[path] = first;
    }
    model->setSortRole(Qt::UserRole);
    model->sort(0);
  }
  if (tab == 2) {
    model->setHorizontalHeaderLabels({tr("Name"), tr("Type"), tr("Unit"), tr("Scopes"), tr("Assets")});
    for (const auto& [id, field] : values.fields) {
      const auto& def = field.definition;
      QStringList scopes;
      for (const auto& scope : def.at("scopes")) scopes << text(scope.get<std::string>());
      row(root, text(id), {text(def.value("name", "")), fieldTypeLabel(text(def.value("type", ""))), text(def.value("unit", "")),
                            scopes.join(", "), counts(field.values)});
    }
    model->setSortRole(Qt::DisplayRole);
    model->sort(0);
  }
  if (model->columnCount()) {
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i = 1; i < model->columnCount(); ++i) tree->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
  }
  for (const auto& id : open + previous) {
    if (!byId.contains(id)) continue;
    const auto index = proxy->mapFromSource(byId.value(id)->index());
    if (!index.isValid()) continue;
    if (open.contains(id)) tree->expand(index);
    if (previous.contains(id)) {
      tree->selectionModel()->setCurrentIndex(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
  }
  if (!tree->selectionModel()->hasSelection() && proxy->rowCount()) tree->setCurrentIndex(proxy->index(0, 0));
  tree->verticalScrollBar()->setValue(scroll);
  revealRequested();
  guard.unblock();
  selection();
  if (ready) window->options.record("manager.counts");
}

QPushButton* TagManager::button(QVBoxLayout* box, QString name, QString title, std::function<void()> clicked) {
  auto* b = new QPushButton(title);
  b->setObjectName(name);
  b->setAutoDefault(false);
  box->addWidget(b);
  connect(b, &QPushButton::clicked, this, std::move(clicked));
  return buttons[name] = b;
}

void TagManager::edit(Request change, std::function<void()> saved) {
  QPointer<rules::NameDialog> dialog = rules::NameDialog::pending(this);
  if (!writable()) {
    if (dialog) dialog->complete(tr("Cannot write to the library."));
    return;
  }
  auto done = [self = QPointer<TagManager>(this), saved, dialog](QString error) {
    if (!self) return;
    if (dialog) dialog->complete(error);
    self->writing = false;
    self->updateActions();
    if (!error.isEmpty()) { self->message(error); return; }
    self->reload();
    if (saved) saved();
  };
  if (!window->bulk->editLibrary(std::move(change), std::move(done))) {
    auto error = tr("Another write is in progress. Try again when it finishes.");
    if (dialog) dialog->complete(error);
    message(error);
    return;
  }
  writing = true;
  message(tr("Saving library changes…"));
  updateActions();
}

void TagManager::lookup(std::vector<Filter> filters, std::function<void(std::vector<Assets>)> done) {
  if (window->bulk->busy()) { message(tr("A bulk operation is already open.")); return; }
  selectingAssets = true;
  updateActions();
  selecting.request_stop();
  selecting = {};
  message(tr("Finding affected assets…"));
  auto* w = window;
  w->libraryWorker.start([w, self = QPointer<TagManager>(this), token = selecting.get_token(),
                          root = w->libraryPath.toStdU16String(), library = w->libraryId.toStdString(),
                          filters = std::move(filters), done = std::move(done)] {
    auto reader = query::Service::open(root);
    QString error;
    std::vector<Assets> result;
    if (!reader) error = guiMessage(reader.error().message_id);
    else {
      auto state = reader->info({token, {}});
      if (!state || state->at("library_id") != library) error = guiMessage("am.library.config_invalid");
      for (const auto& filter : filters) {
        if (!error.isEmpty() || token.stop_requested()) break;
        auto ids = reader->manager_assets(filter, {token, {}});
        if (!ids) error = guiMessage(ids.error().message_id);
        else result.push_back(std::move(*ids));
      }
    }
    QMetaObject::invokeMethod(w, [self, token, done, error, result = std::move(result)]() mutable {
      if (!self || token.stop_requested()) return;
      self->selectingAssets = false;
      self->updateActions();
      self->message(error);
      if (error.isEmpty()) done(std::move(result));
    });
  });
}

void TagManager::plan(app::WindowBulk request, Filter selectionFilter) {
  lookup({selectionFilter}, [this, request = std::move(request)](std::vector<Assets> result) mutable {
    request.ids = std::move(result.front().active);
    request.keptInTrash = result.front().trash.size();
    request.confirmed = true;
    window->bulk->reviewManager(std::move(request));
  });
}

QWidget* TagManager::createTags() {
  auto* panel = new QWidget;
  auto* box = new QVBoxLayout(panel);
  box->setContentsMargins(0, 0, 0, 0);
  button(box, "showAssets", tr("Show Assets"), [this] {
    if (selected.size() == 1) window->catalog->searchBar->showTag(selected.begin()->toStdString());
  });
  box->addWidget(new QLabel(tr("Asset files are not touched")));
  mainTag = new QComboBox;
  mainTag->setObjectName("mainTag");
  mainTag->setAccessibleName(tr("Main tag"));
  mainTag->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  mainTag->setMinimumContentsLength(12);
  box->addWidget(mainTag);
  button(box, "linkTags", tr("Link as Synonyms"), [this] {
    const auto main = mainTag->currentData().toString();
    const auto& label = values.tags.at(main.toStdString()).display;
    edit({"tag", "merge", keyFor(label) == main ? label : main.toStdString(), {{"tags", tagKeys(true)}}, {}, {}});
  });
  button(box, "tagAdd", tr("Add to Dictionary"), [this] {
    const auto key = selected.begin()->toStdString();
    edit({"tag", "dict-set", key, {{"display", values.tags.at(key).display}}, {}, {}});
  });
  button(box, "tagDisplay", tr("Set Main Spelling…"), [this] {
    const auto key = selected.begin()->toStdString();
    QStringList taken;
    for (const auto& [other, tag] : values.tags)
      if (other != key) taken << text(tag.display).trimmed();
    const auto& tag = values.tags.at(key);
    rules::requestName(this, "spelling", tr("Set Main Spelling"), tr("Display in library"), tr("Set"),
        text(tag.display), taken, tr("Another tag has this name."), [this, key](QString value) {
          edit({"tag", "dict-set", key, {{"display", value.toStdString()}}, {}, {}});
        }, !tag.dictionary);
  });
  button(box, "tagUnlink", tr("Unlink"), [this] { unlinkTag(); });
  button(box, "tagRemove", tr("Remove from Dictionary"), [this] {
    const auto key = selected.begin()->toStdString();
    if (!values.tags.at(key).links.empty() &&
        !rules::ask(this, "removeTag", tr("Remove from Dictionary"),
                    tr("Remove “%1” from the dictionary?").arg(text(values.tags.at(key).display)),
                    tr("Its synonym links will also be removed. Asset files stay unchanged."), tr("Remove"))) return;
    edit({"tag", "dict-remove", key, Json::object(), {}, {}});
  });
  box->addSpacing(12);
  box->addWidget(new QLabel(tr("Review file changes • No undo")));
  target = new QLineEdit;
  target->setObjectName("tagDestination");
  target->setAccessibleName(tr("New tag or spelling"));
  target->setPlaceholderText(target->accessibleName());
  box->addWidget(target);
  keep = new QCheckBox(tr("Keep old spelling as a synonym"));
  keep->setChecked(true);
  keep->setObjectName("keepSynonym");
  box->addWidget(keep);
  button(box, "replaceTags", tr("Replace on Assets…"), [this] { replaceTags(false); });
  button(box, "unifyTags", tr("Unify Spelling…"), [this] { replaceTags(true); });
  button(box, "removeTags", tr("Remove from Assets…"), [this] {
    auto key = selected.begin()->toStdString();
    app::WindowBulk request;
    request.action = "tag.remove";
    request.args = {{"value", key}, {"require_value", true}};
    plan(std::move(request), {Filter::Kind::tags, {key}});
  });
  return panel;
}

std::vector<std::string> TagManager::tagKeys(bool omitMain) const {
  std::vector<std::string> keys;
  for (const auto& id : selected)
    if (!omitMain || id != mainTag->currentData().toString()) keys.push_back(id.toStdString());
  std::sort(keys.begin(), keys.end());
  return keys;
}

void TagManager::selection() {
  counting.request_stop();
  counting = {};
  selected.clear();
  for (const auto& i : tree->selectionModel()->selectedRows()) selected.insert(i.data(Identity).toString());
  detail->clear();
  detail->setToolTip({});
  owners->clear();
  if (tabs->currentIndex() == 1 && !selected.empty()) {
    const auto path = currentPath();
    QStringList parts;
    for (const auto& s : path) parts << text(s);
    detail->setText(parts.join(" › "));
    owners->setText(tr("Branch assets · %1").arg(counts(values.categories.at(path).branch)));
  }
  if (tabs->currentIndex() == 2 && !selected.empty()) {
    const auto field = currentField();
    QStringList lines{text(field.value("name", ""))}, codes;
    if (isPlugin(field)) lines << tr("Plugin field · view only");
    for (const auto& option : field.value("options", query::Json::array())) {
      auto name = text(option.value("label", ""));
      if (option.value("deprecated", false)) name = tr("%1 (deprecated)").arg(name);
      lines << name;
      codes << name + " · " + text(option.value("id", ""));
    }
    detail->setToolTip(plainTip(codes.join("\n")));
    detail->setText(lines.join("\n"));
    if (field.value("id", "") == suggestPropagation && !suggestPropagation.empty())
      owners->setText(tr("Library definition saved. Update the definitions embedded in assets?"));
  }
  if (tabs->currentIndex() || selected.empty()) { updateActions(); return; }
  auto keys = tagKeys();
  auto current = mainTag->currentData();
  mainTag->clear();
  for (const auto& key : keys) {
    const auto& tag = values.tags.at(key);
    mainTag->addItem(tr("Main tag · %1").arg(text(tag.display)), text(key));
  }
  if (int i = mainTag->findData(current); i >= 0) mainTag->setCurrentIndex(i);
  const auto& tag = values.tags.at(keys.front());
  // A background reload keeps the same rows selected and must not discard typed input.
  const bool same = std::exchange(described, selected) == selected;
  if (!same) keep->setChecked(true);
  if (!same || target->text() == suggestedTarget) {
    suggestedTarget = keyFor(tag.display) == text(keys.front()) ? text(tag.display) : text(keys.front());
    target->setText(suggestedTarget);
  }
  updateActions();
  auto* w = window;
  auto token = counting.get_token();
  if (keys.size() == 1) {
    QStringList lines{text(tag.display)};
    if (tag.spellings.size() > 1)
      for (const auto& [name, count] : tag.spellings) lines << tr("%1 · %2").arg(text(name), counts(count));
    if (!tag.links.empty()) {
      QStringList names;
      for (const auto& link : tag.links) names << text(values.tags.at(link).display);
      lines << tr("Synonyms · %1").arg(names.join(", "));
    }
    detail->setText(lines.join("\n"));
    owners->setText(tr("Direct assets · %1").arg(counts(tag.owners)));
    if (tag.links.empty() && tag.canonical.empty()) return;
  } else {
    detail->setText(tr("%1 tags selected").arg(keys.size()));
    owners->setText(tr("Counting distinct assets…"));
  }
  w->libraryWorker.start([w, self = QPointer<TagManager>(this), token, keys,
                          root = w->libraryPath.toStdU16String(), direct = tag.owners.active] {
    if (token.stop_requested()) return;
    auto reader = query::Service::open(root);
    if (!reader) return;
    QString summary;
    if (keys.size() == 1) {
      auto count = reader->count({{"v", 1}, {"where", {{"field", "tag"}, {"op", "eq"}, {"value", keys[0]}}}},
                                 {token, {}});
      if (count) summary = tr("%1 direct · %2 including synonyms").arg(direct).arg(count->at("count").get<qint64>());
    } else {
      auto ids = reader->manager_assets({Filter::Kind::tags, keys}, {token, {}});
      if (ids) summary = tr("%1 distinct assets · %2 in Trash").arg(ids->active.size()).arg(ids->trash.size());
    }
    QMetaObject::invokeMethod(w, [self, token, summary] {
      if (self && !token.stop_requested()) self->owners->setText(summary.isEmpty() ? tr("Count unavailable") : summary);
    });
  });
}

void TagManager::updateActions() {
  bool one = selected.size() == 1;
  bool many = selected.size() > 1;
  bool tags = tabs->currentIndex() == 0;
  const query::ManagedTag* tag = tags && one && values.tags.contains(selected.begin()->toStdString()) ?
                               &values.tags.at(selected.begin()->toStdString()) : nullptr;
  bool can = writable();
  // The key decides whether a tag exists. Similar rows do not block a new one.
  const auto typed = tags ? keyFor(search->text().toStdString()) : QString();
  const auto known = values.tags.find(typed.toStdString());
  buttons["newTag"]->setEnabled(can && !typed.isEmpty() && known == values.tags.end());
  const bool unseen = !typed.isEmpty() && known != values.tags.end() &&
                      proxy->match(proxy->index(0, 0), Identity, typed, 1, Qt::MatchExactly).isEmpty();
  hidden->setVisible(unseen);
  if (unseen) hidden->setText(tr("“%1” already exists. Clear the search and filter to see it.").arg(text(known->second.display)));
  const auto path = currentPath();
  const bool node = can && values.categories.contains(path);
  buttons["categoryAdd"]->setEnabled(can);
  buttons["categoryEdit"]->setEnabled(node);
  buttons["categoryRemove"]->setEnabled(node && values.categories.at(path).dictionary);
  buttons["categoryMove"]->setEnabled(node);
  buttons["defineField"]->setEnabled(can);
  const auto field = currentField();
  const bool user = can && !field.empty() && !isPlugin(field);
  const bool choices = user && field.value("type", "").ends_with("enum");
  buttons["renameField"]->setEnabled(user);
  buttons["addOption"]->setEnabled(choices);
  buttons["deprecateOption"]->setEnabled(choices && field.contains("options") && !field.at("options").empty());
  buttons["undefineField"]->setEnabled(user);
  buttons["propagateField"]->setEnabled(user);
  buttons["clearField"]->setEnabled(user && std::ranges::find(field.at("scopes"), "asset") != field.at("scopes").end());
  buttons["showAssets"]->setEnabled(tag && ready);
  mainTag->setVisible(many);
  buttons["linkTags"]->setVisible(many);
  buttons["linkTags"]->setEnabled(can && many);
  for (auto id : {"tagAdd", "tagDisplay", "tagRemove", "tagUnlink", "unifyTags", "removeTags"})
    buttons[id]->setVisible(!many);
  buttons["tagAdd"]->setEnabled(can && tag && !tag->dictionary && tag->canonical.empty());
  buttons["tagDisplay"]->setEnabled(can && tag && tag->canonical.empty());
  buttons["tagRemove"]->setEnabled(can && tag && tag->dictionary);
  buttons["tagUnlink"]->setEnabled(can && tag && (!tag->canonical.empty() || !tag->links.empty()));
  target->setVisible(!many);
  target->setEnabled(can && tag);
  keep->setEnabled(can && (tag || many));
  buttons["replaceTags"]->setEnabled(can && (many || tag));
  buttons["unifyTags"]->setEnabled(can && tag);
  buttons["removeTags"]->setEnabled(can && tag);
}

void TagManager::addTag() {
  const auto name = search->text().trimmed();
  const auto key = keyFor(name.toStdString());
  if (key.isEmpty() || values.tags.contains(key.toStdString())) return;
  edit({"tag", "dict-set", name.toStdString(), {{"display", name.toStdString()}}, {}, {}}, [this, name, key] {
    // Leave text typed during the write alone.
    if (tabs->currentIndex() != 0 || search->text().trimmed() != name) return;
    requested = key;
    search->clear();
    search->setFocus();
  });
}

void TagManager::unlinkTag() {
  auto key = selected.begin()->toStdString();
  const auto& tag = values.tags.at(key);
  if (!tag.canonical.empty()) {
    edit({"tag", "alias-remove", tag.canonical, {{"alias", key}}, {}, {}});
    return;
  }
  QStringList names;
  for (const auto& other : tag.links) names << text(other);
  auto other = names.size() == 1 ? names.front() :
               QInputDialog::getItem(this, tr("Unlink"), tr("Synonym"), names, 0, false);
  if (!other.isEmpty()) edit({"tag", "alias-remove", key, {{"alias", other.toStdString()}}, {}, {}});
}

void TagManager::replaceTags(bool unify) {
  bool multi = selected.size() > 1;
  auto keys = tagKeys(multi);
  auto main = mainTag->currentData().toString();
  auto to = multi ? values.tags.at(main.toStdString()).display : target->text().toStdString();
  if (multi && keyFor(to) != main) to = main.toStdString();
  auto key = keyFor(to);
  if (key.isEmpty() || (key == text(keys.front())) != unify) {
    message(unify ? tr("Enter a spelling of the same tag.") : tr("Enter a different tag, or use Unify Spelling."));
    return;
  }
  std::vector<Filter> filters;
  for (const auto& k : keys)
    filters.push_back({unify ? Filter::Kind::other_spellings : Filter::Kind::tags, {k}, to});
  lookup(std::move(filters), [this, keys, to, link = !unify && keep->isChecked()](std::vector<Assets> results) {
    std::set<std::string> active, trash;
    app::WindowBulk request;
    for (size_t i = 0; i < keys.size(); ++i) {
      auto& part = i ? request.additional.emplace_back() : request;
      part.action = "tag.replace";
      part.args = {{"value", keys[i]}, {"to", to}};
      part.confirmed = true;
      active.insert(results[i].active.begin(), results[i].active.end());
      trash.insert(results[i].trash.begin(), results[i].trash.end());
      part.owners = std::move(results[i].active);
    }
    request.ids.assign(active.begin(), active.end());
    request.keptInTrash = trash.size();
    if (link) request.link = Request{"tag", "merge", to, {{"tags", keys}}, {}, {}};
    window->bulk->reviewManager(std::move(request));
  });
}

namespace {
QString segments(const query::CategoryPath& path) {
  QStringList values;
  for (const auto& segment : path) values << text(segment);
  return values.join("\n");
}
query::CategoryPath pathInput(const QString& input) {
  query::CategoryPath path;
  for (const auto& part : input.split('\n')) {
    if (part.trimmed().isEmpty()) return {};
    path.push_back(part.toStdString());
  }
  return path;
}
}  // namespace

std::vector<std::string> TagManager::currentPath() const {
  if (tabs->currentIndex() != 1 || selected.isEmpty()) return {};
  auto path = Json::parse(selected.begin()->toStdString(), nullptr, false);
  return path.is_array() ? path.get<query::CategoryPath>() : query::CategoryPath{};
}

QWidget* TagManager::createCategories() {
  auto* panel = new QWidget;
  auto* box = new QVBoxLayout(panel);
  box->setContentsMargins(0, 0, 0, 0);
  box->addWidget(new QLabel(tr("Asset files are not touched")));
  button(box, "categoryAdd", tr("Add Path…"), [this] { editPath(true); });
  button(box, "categoryEdit", tr("Display Name and Order…"), [this] { editPath(false); });
  button(box, "categoryRemove", tr("Remove from Tree"), [this] {
    edit({"category", "tree-remove", {}, {{"path", currentPath()}}, {}, {}});
  });
  box->addSpacing(12);
  box->addWidget(new QLabel(tr("Review file changes • No undo")));
  button(box, "categoryMove", tr("Rename / Move Branch…"), [this] { moveBranch(); });
  return panel;
}

void TagManager::editPath(bool add) {
  auto path = currentPath();
  QDialog dialog(this);
  dialog.setWindowTitle(add ? tr("Add Path") : tr("Display Name and Order"));
  auto* form = new QFormLayout(&dialog);
  auto* input = new QPlainTextEdit(segments(path));
  input->setObjectName("categoryPath");
  input->setReadOnly(!add);
  form->addRow(tr("Path, one segment per line"), input);
  auto* display = new QLineEdit;
  display->setObjectName("categoryDisplay");
  form->addRow(tr("Display name"), display);
  auto* order = new QSpinBox;
  order->setObjectName("categoryOrder");
  order->setRange(0, std::numeric_limits<int>::max());
  form->addRow(tr("Order"), order);
  if (!add) {
    const auto& item = values.categories.at(path);
    display->setText(text(item.display));
    order->setValue(int(std::min<std::int64_t>(order->maximum(), item.position)));
  } else if (!path.empty()) {
    input->appendPlainText("");
    input->moveCursor(QTextCursor::End);
  }
  dialogButtons(dialog, form);
  if (!dialog.exec()) return;
  if (add) path = pathInput(input->toPlainText());
  if (path.empty()) { message(tr("Enter one nonempty segment per line.")); return; }
  edit({"category", "tree-set", {}, {{"path", path}, {"position", order->value()},
        {"display", display->text().isEmpty() ? path.back() : display->text().toStdString()}}, {}, {}},
       [this, path] { requested = text(Json(path).dump()); });
}

void TagManager::moveBranch() {
  auto path = currentPath();
  QInputDialog dialog(this);
  dialog.setWindowTitle(tr("Rename / Move Branch"));
  dialog.setLabelText(tr("Destination on assets, one segment per line"));
  dialog.setOption(QInputDialog::UsePlainTextEditForTextInput);
  dialog.setTextValue(segments(path));
  if (auto* edit = dialog.findChild<QPlainTextEdit*>()) edit->setAccessibleName(dialog.labelText());
  if (dialog.exec() != QDialog::Accepted) return;
  auto destination = pathInput(dialog.textValue());
  if (destination.empty()) { message(tr("Enter one nonempty segment per line.")); return; }
  if (destination.size() >= path.size() && std::equal(path.begin(), path.end(), destination.begin())) {
    message(tr("A branch cannot move into itself or a descendant."));
    return;
  }
  if (auto it = values.categories.find(destination); it != values.categories.end()) {
    if (!rules::ask(this, "merge", tr("Merge Branches"),
        tr("Merge “%1” into “%2”?").arg(segments(path).replace('\n', " / "), segments(destination).replace('\n', " / ")),
        tr("The destination contains %Ln assets. Duplicate paths will be removed. You can review the changes first.",
           nullptr, int(it->second.branch.active)) +
        (it->second.branch.trash ? tr(" Also in Trash: %Ln.", nullptr, int(it->second.branch.trash)) : QString()), tr("Merge…"))) return;
  }
  app::WindowBulk request;
  request.action = "category.replace";
  request.args = {{"value", path}, {"branch_to", destination}};
  plan(std::move(request), {Filter::Kind::branch, path});
}

QWidget* TagManager::createFields() {
  auto* panel = new QWidget;
  auto* box = new QVBoxLayout(panel);
  box->setContentsMargins(0, 0, 0, 0);
  box->addWidget(new QLabel(tr("Asset files are not touched")));
  button(box, "defineField", tr("Add Field…"), [this] { defineField(); });
  button(box, "renameField", tr("Rename Field…"), [this] {
    auto definition = currentField();
    QStringList taken;
    for (const auto& [id, field] : values.fields)
      if (id != definition.value("id", "")) taken << text(field.definition.value("name", "")).trimmed();
    rules::requestName(this, "renameField", tr("Rename Field"), tr("Field name"), tr("Rename"),
        text(definition.value("name", "")), taken, tr("Another field has this name."),
        [this, definition](QString name) mutable {
          definition["name"] = name.toStdString();
          updateField(definition);
        });
  });
  button(box, "addOption", tr("Add Option…"), [this] { changeOption(false); });
  button(box, "deprecateOption", tr("Deprecate Option…"), [this] { changeOption(true); });
  button(box, "undefineField", tr("Remove Definition…"), [this] {
    auto definition = currentField();
    if (!rules::ask(this, "removeField", tr("Remove Definition"),
        tr("Remove the definition of “%1”?").arg(text(definition.value("name", ""))),
        tr("The library definition will be removed. Values and definitions in assets will stay."), tr("Remove"))) return;
    edit({"field", "undefine", definition.value("id", ""), Json::object(), {}, {}});
  });
  box->addSpacing(12);
  box->addWidget(new QLabel(tr("Review file changes • No undo")));
  button(box, "propagateField", tr("Update Definitions on Assets…"), [this] { fieldPlan(false); });
  button(box, "clearField", tr("Clear Values on Assets…"), [this] { fieldPlan(true); });
  return panel;
}

query::Json TagManager::currentField() const {
  if (tabs->currentIndex() == 2 && !selected.empty()) {
    auto it = values.fields.find(selected.begin()->toStdString());
    if (it != values.fields.end()) return it->second.definition;
  }
  return query::Json::object();
}

void TagManager::fieldPlan(bool clear) {
  const auto definition = currentField();
  if (definition.empty() || isPlugin(definition)) return;
  const auto id = definition.value("id", "");
  app::WindowBulk request;
  request.action = clear ? "field.clear" : "field.propagate";
  request.args["field"] = id;
  // A manager selection was frozen from matching rows, unlike a mixed Details selection.
  request.args["require_value"] = true;
  plan(std::move(request), {clear ? Filter::Kind::values : Filter::Kind::definitions, {id}});
}

namespace {
QList<QPair<QString, QString>> fieldTypes() {
  return {{"string", TagManager::tr("Short text")},
      {"text", TagManager::tr("Text")},
      {"integer", TagManager::tr("Whole number")},
      {"decimal", TagManager::tr("Decimal number")},
      {"boolean", TagManager::tr("Yes / No")},
      {"date", TagManager::tr("Date")},
      {"datetime", TagManager::tr("Date and time")},
      {"enum", TagManager::tr("List")},
      {"multi_enum", TagManager::tr("List with several choices")},
      {"url", TagManager::tr("Link")},
      {"file_ref", TagManager::tr("Attached file")}};
}

bool addOption(auto& options, const QString& input, QString& error) {
  const auto label = input.trimmed();
  if (label.isEmpty()) {
    error = TagManager::tr("Enter an option label.");
    return false;
  }
  QSet<QString> used;
  for (const auto& item : options) {
    if (!item.value("deprecated", false) && text(item.value("label", "")) == label) {
      error = TagManager::tr("An active option already has this label.");
      return false;
    }
    used.insert(text(item.value("id", "")));
  }
  QString id = label;
  for (int suffix = 2; used.contains(id); ++suffix) id = label + "-" + QString::number(suffix);
  options.push_back({{"id", id.toStdString()}, {"label", label.toStdString()}});
  return true;
}
}  // namespace

QString fieldTypeLabel(const QString& code) {
  for (const auto& [key, title] : fieldTypes()) if (code == key) return title;
  return code;
}

void TagManager::defineField() {
  QDialog dialog(this);
  dialog.setWindowTitle(tr("Add Field"));
  auto* form = new QFormLayout(&dialog);
  auto* name = new QLineEdit;
  name->setObjectName("fieldName");
  form->addRow(tr("Name"), name);
  auto* type = new QComboBox;
  type->setObjectName("fieldType");
  for (const auto& [code, title] : fieldTypes()) type->addItem(title, code);
  form->addRow(tr("Type"), type);
  auto* dimension = new QLineEdit;
  form->addRow(tr("Dimension"), dimension);
  auto* unit = new QLineEdit;
  form->addRow(tr("Unit"), unit);
  auto* option = new QLineEdit;
  option->setObjectName("firstOption");
  form->addRow(tr("First option"), option);
  auto configure = [=] {
    bool number = type->currentData().toString() == "integer" || type->currentData().toString() == "decimal";
    dimension->setEnabled(number);
    unit->setEnabled(number);
    option->setEnabled(type->currentData().toString().endsWith("enum"));
  };
  connect(type, &QComboBox::currentIndexChanged, &dialog, configure);
  configure();
  auto* scopes = new QHBoxLayout;
  form->addRow(tr("Scopes"), scopes);
  auto* asset = new QCheckBox(tr("Asset"));
  asset->setChecked(true);
  auto* group = new QCheckBox(tr("Group"));
  auto* file = new QCheckBox(tr("File"));
  for (auto* scope : {asset, group, file}) scopes->addWidget(scope);
  dialogButtons(dialog, form);
  if (!dialog.exec()) return;
  Json def = {{"name", name->text().trimmed().toStdString()}, {"type", type->currentData().toString().toStdString()},
              {"scopes", Json::array()}};
  if (asset->isChecked()) def["scopes"].push_back("asset");
  if (group->isChecked()) def["scopes"].push_back("group");
  if (file->isChecked()) def["scopes"].push_back("file");
  if (dimension->isEnabled() && !dimension->text().isEmpty()) def["dimension"] = dimension->text().toStdString();
  if (unit->isEnabled() && !unit->text().isEmpty()) def["unit"] = unit->text().toStdString();
  if (option->isEnabled()) {
    QString error;
    def["options"] = Json::array();
    if (!addOption(def["options"], option->text(), error)) { message(error); return; }
  }
  edit({"field", "define", {}, {{"value", def}}, {}, {}});
}

void TagManager::updateField(query::Json definition) {
  const auto id = definition.value("id", "");
  edit({"field", "update", id, {{"value", definition}}, {}, {}}, [this, id] {
    requested = text(id);
    suggestPropagation = id;
  });
}

void TagManager::changeOption(bool deprecate) {
  auto def = currentField();
  if (!def.contains("options")) def["options"] = query::Json::array();
  if (deprecate) {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Deprecate Option"));
    auto* form = new QFormLayout(&dialog);
    auto* options = new QComboBox(&dialog);
    form->addRow(tr("Option"), options);
    for (const auto& item : def.at("options")) {
      if (item.value("deprecated", false)) continue;
      const auto code = text(item.at("id").get<std::string>());
      options->addItem(text(item.value("label", "")), code);
      options->setItemData(options->count() - 1, plainTip(code), Qt::ToolTipRole);
    }
    if (!options->count()) { message(tr("All options are already deprecated.")); return; }
    dialogButtons(dialog, form);
    if (!dialog.exec()) return;
    const auto id = options->currentData().toString();
    for (auto& item : def["options"])
      if (item.at("id") == id.toStdString()) item["deprecated"] = true;
  } else {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Add Option"));
    auto* form = new QFormLayout(&dialog);
    auto* label = new QLineEdit;
    label->setObjectName("optionLabel");
    form->addRow(tr("Label"), label);
    dialogButtons(dialog, form);
    if (!dialog.exec()) return;
    QString error;
    if (!addOption(def["options"], label->text(), error)) { message(error); return; }
  }
  updateField(def);
}
