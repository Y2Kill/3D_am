#include "tag_manager.hpp"

#include "bulk_controller.hpp"
#include "catalog.hpp"
#include "draft_queue.hpp"
#include "search.hpp"
#include "translations.hpp"
#include "window.hpp"
#include "am/foundation/tag_key.hpp"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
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
#include <set>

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
    beginFilterChange();
    mask = 1 << n;
    endFilterChange(Direction::Rows);
  }
 private:
  int mask = 1;
  bool filterAcceptsRow(int n, const QModelIndex& parent) const override {
    return (sourceModel()->index(n, 0, parent).data(FilterMask).toInt() & mask) &&
           QSortFilterProxyModel::filterAcceptsRow(n, parent);
  }
};
}  // namespace

void MainWindow::manage(const std::string& tag, const std::vector<std::string>& path) {
  if (!hasLibrary()) return;
  if (!manager) manager = new TagManager(this);
  manager->reveal(tag, path);
  manager->show();
  manager->raise();
  manager->activateWindow();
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
  setAttribute(Qt::WA_DeleteOnClose);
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
  search->setObjectName("managerSearch");
  search->setPlaceholderText(tr("Search this list"));
  search->setAccessibleName(search->placeholderText());
  controls->addWidget(search, 1);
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
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setMinimumWidth(290);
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
    proxy->setFilterFixedString(s);
    if (!s.isEmpty() && tabs->currentIndex() == 1) tree->expandAll();
  });
  connect(filter, &QComboBox::currentIndexChanged, rows, &ManagerProxy::mode);
  connect(tree->selectionModel(), &QItemSelectionModel::selectionChanged, this, &TagManager::selection);
  connect(w->catalog->model, &AssetListModel::stale, this, &TagManager::reload);
  connect(w->drafts, &DraftQueue::committed, this, &TagManager::reload);
  connect(w->drafts, &DraftQueue::progress, this, &TagManager::updateActions);
  connect(w->drafts, &DraftQueue::changed, this, &TagManager::updateActions);
  connect(w->bulk, &BulkController::finished, this, &TagManager::reload);
  reload();
}

void TagManager::closeEvent(QCloseEvent* e) {
  loading.request_stop();
  counting.request_stop();
  selecting.request_stop();
  window->manager.clear();
  QDialog::closeEvent(e);
}

void TagManager::message(const QString& s) {
  notice->setText(s);
  notice->setVisible(!s.isEmpty());
}

bool TagManager::writable() const {
  return ready && values.writable && window->drafts->editable() && !writing && !selectingAssets;
}

void TagManager::reload() {
  if (window->manager && window->manager != this) return;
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
  tree->setFocus();
  requested.clear();
}

void TagManager::populate() {
  const int tab = tabs->currentIndex();
  int scroll = tree->verticalScrollBar()->value();
  auto previous = selected;
  QSet<QString> open;
  for (auto* item : model->findItems("*", Qt::MatchWildcard | Qt::MatchRecursive))
    if (tree->isExpanded(proxy->mapFromSource(item->index()))) open.insert(item->data(Identity).toString());
  filter->setVisible(tab == 0);
  tagActions->setVisible(tab == 0);
  tree->setRootIsDecorated(tab == 1);
  tree->setSelectionMode(tab == 0 ? QAbstractItemView::ExtendedSelection : QAbstractItemView::SingleSelection);
  tree->setAccessibleName(tabs->tabText(tab));
  QSignalBlocker guard(tree->selectionModel());
  model->clear();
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
  if (model->columnCount()) {
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i = 1; i < model->columnCount(); ++i) tree->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
  }
  for (const auto& id : open + previous) {
    auto match = proxy->match(proxy->index(0, 0), Identity, id, 1, Qt::MatchExactly | Qt::MatchRecursive);
    if (match.isEmpty()) continue;
    if (open.contains(id)) tree->expand(match.first());
    if (previous.contains(id)) tree->selectionModel()->select(match.first(), QItemSelectionModel::Select | QItemSelectionModel::Rows);
  }
  if (!tree->selectionModel()->hasSelection() && proxy->rowCount()) tree->setCurrentIndex(proxy->index(0, 0));
  tree->verticalScrollBar()->setValue(scroll);
  revealRequested();
  guard.unblock();
  selection();
  tree->setProperty("loaded", ready);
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
  if (!writable()) return;
  auto done = [self = QPointer<TagManager>(this), saved](QString error) {
    if (!self) return;
    self->writing = false;
    self->updateActions();
    if (!error.isEmpty()) { self->message(error); return; }
    self->reload();
    if (saved) saved();
  };
  if (!window->bulk->editLibrary(std::move(change), std::move(done))) {
    message(tr("Another write is in progress. Try again when it finishes."));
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
    edit({"tag", "merge", mainTag->currentData().toString().toStdString(), {{"tags", tagKeys(true)}}, {}, {}});
  });
  button(box, "tagAdd", tr("Add to Dictionary"), [this] {
    const auto key = selected.begin()->toStdString();
    edit({"tag", "dict-set", key, {{"display", values.tags.at(key).display}}, {}, {}});
  });
  button(box, "tagDisplay", tr("Set Main Spelling…"), [this] {
    const auto key = selected.begin()->toStdString();
    auto value = QInputDialog::getText(this, tr("Set Main Spelling"), tr("Display in library"),
                                       QLineEdit::Normal, text(values.tags.at(key).display));
    if (!value.trimmed().isEmpty())
      edit({"tag", "dict-set", key, {{"display", value.toStdString()}}, {}, {}});
  });
  button(box, "tagUnlink", tr("Unlink"), [this] { unlinkTag(); });
  button(box, "tagRemove", tr("Remove from Dictionary"), [this] {
    const auto key = selected.begin()->toStdString();
    if (!values.tags.at(key).links.empty() &&
        QMessageBox::question(this, tr("Remove from Dictionary"),
                              tr("Remove this entry and its synonym links? Asset files are not touched."),
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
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
    request.args = {{"value", key}};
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
  owners->clear();
  if (tabs->currentIndex() || selected.empty()) { updateActions(); return; }
  auto keys = tagKeys();
  auto current = mainTag->currentData();
  mainTag->clear();
  for (const auto& key : keys) {
    const auto& tag = values.tags.at(key);
    mainTag->addItem(tr("Main tag · %1").arg(text(tag.display)), text(key));
  }
  if (int i = mainTag->findData(current); i >= 0) mainTag->setCurrentIndex(i);
  keep->setChecked(true);
  const auto& tag = values.tags.at(keys.front());
  target->setText(keyFor(tag.display) == text(keys.front()) ? text(tag.display) : text(keys.front()));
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
